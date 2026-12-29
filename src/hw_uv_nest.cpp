#include "hw_atlas.h"
#include <algorithm>
#include <cmath>

namespace hewn::unwrap {
namespace {
struct Span {
	int y, left, right;
};
struct Shape {
	std::vector<Span> spans;
	int w = 0, h = 0;
	Vector2 offset;
	bool turned = false;
};
Vector2 turn(Vector2 p, bool rotate) { return rotate ? Vector2(-p.y, p.x) : p; }

// Align an actual corner, including on charts without a vertex at the bounding box minimum.
Vector2 alignment(const std::vector<int> &fs, const Layout &uv, Vector2 mn, bool rotate, float scale) {
	Vector2 anchor;
	float best = 1e30f;
	for (int f : fs) {
		for (Vector2 p : uv.at(f)) {
			Vector2 d = turn(p, rotate) - mn;
			if (d.length_squared() < best) {
				best = d.length_squared();
				anchor = d;
			}
		}
	}
	anchor *= scale;
	return (anchor - Vector2(1e-5f, 1e-5f)).ceil() - anchor;
}

// Conservative coverage: rasterize every polygon separately, including the
// portion of each edge in the row. Empty space inside a ring stays usable.
Shape raster(const std::vector<int> &fs, const Layout &uv, int n, float scale, bool rotate, bool fixed, float cell, bool snap) {
	Shape shape;
	shape.turned = rotate;
	Vector2 mn(1e30f, 1e30f), mx(-1e30f, -1e30f);
	for (int f : fs) {
		for (auto v : uv.at(f)) {
			Vector2 p = turn(v, rotate);
			mn = mn.min(p);
			mx = mx.max(p);
		}
	}
	const Vector2 shift = snap && !fixed ? alignment(fs, uv, mn, rotate, scale) : Vector2();
	shape.offset = fixed ? Vector2() : mn - shift / scale;
	scale /= cell;
	shape.w = (int)std::ceil(std::min(float(n + 1), (mx.x - mn.x) * scale + shift.x / cell - 1e-5f));
	shape.h = (int)std::ceil(std::min(float(n + 1), (mx.y - mn.y) * scale + shift.y / cell - 1e-5f));
	if (!fixed && (shape.w > n || shape.h > n)) {
		return shape;
	}
	for (int f : fs) {
		std::vector<Vector2> poly;
		int first = n, last = -1;
		for (Vector2 v : uv.at(f)) {
			Vector2 p = (turn(v, rotate) - shape.offset) * scale;
			// A boundary exactly on a cell edge occupies the cell inside the chart.
			if (!fixed) {
				p.x = std::clamp(p.x, 0.0f, std::max(0.0f, shape.w - 0.0001f));
				p.y = std::clamp(p.y, 0.0f, std::max(0.0f, shape.h - 0.0001f));
			}
			p.x = std::clamp(p.x, -1e7f, 1e7f);
			p.y = std::clamp(p.y, -1e7f, 1e7f);
			first = std::min(first, (int)std::floor(p.y));
			last = std::max(last, (int)std::floor(p.y));
			poly.push_back(p);
		}
		for (int y = std::max(0, first); y <= std::min(n - 1, last); ++y) {
			std::vector<float> hits;
			auto span = [&](float a, float b) {
				int l = std::max(0, (int)std::floor(std::min(a, b)));
				int r = std::min(n - 1, (int)std::floor(std::max(a, b)));
				if (l <= r) {
					shape.spans.push_back({y, l, r});
				}
			};
			for (size_t j = 0; j < poly.size(); ++j) {
				auto a = poly[j], b = poly[(j + 1) % poly.size()];
				if (a.y > b.y) {
					std::swap(a, b);
				}
				if (b.y < y || a.y > y + 1) {
					continue;
				}
				if (b.y == a.y) {
					span(a.x, b.x);
					continue;
				}
				auto at = [&](float h) { return a.x + (b.x - a.x) * std::clamp((h - a.y) / (b.y - a.y), 0.0f, 1.0f); };
				span(at(y), at(y + 1));
				if (a.y <= y + 0.5f && b.y > y + 0.5f) {
					hits.push_back(at(y + 0.5f));
				}
			}
			std::sort(hits.begin(), hits.end());
			for (size_t i = 1; i < hits.size(); i += 2) {
				span(hits[i - 1], hits[i]);
			}
		}
	}
	std::sort(shape.spans.begin(), shape.spans.end(), [](Span a, Span b) { return a.y == b.y ? a.left < b.left : a.y < b.y; });
	size_t k = 0;
	for (Span s : shape.spans) {
		if (k && shape.spans[k - 1].y == s.y && shape.spans[k - 1].right + 1 >= s.left) {
			shape.spans[k - 1].right = std::max(shape.spans[k - 1].right, s.right);
		} else {
			shape.spans[k++] = s;
		}
	}
	shape.spans.resize(k);
	if (!shape.spans.empty()) {
		shape.h = std::max(shape.h, shape.spans.back().y + 1);
		for (Span s : shape.spans) {
			shape.w = std::max(shape.w, s.right + 1);
		}
	}
	return shape;
}
bool nest(const Islands &islands, Layout &uv, const std::set<int> &locked, const Packing &cfg) {
	const int n = 128 << std::clamp(cfg.quality - 1, 0, 2);
	const float extent = std::max(cfg.pixels.x, cfg.pixels.y);
	// A bounded raster even for large textures. Integer strides keep all candidate origins on pixels.
	const float cell = cfg.snap ? std::ceil(extent / n) : extent / n;
	const int cols = std::min(n, int(std::floor(cfg.pixels.x / cell + 1e-5f)));
	const int rows = std::min(n, int(std::floor(cfg.pixels.y / cell + 1e-5f)));
	if (cfg.margin * 2 >= std::min(cfg.pixels.x, cfg.pixels.y)) return false;
	const int pad = int(std::ceil(cfg.margin / cell));
	using Grid = std::vector<std::vector<int>>;
	Grid initial(n, std::vector<int>(n, 0));
	auto paint = [&](Grid &grid, const Shape &shape, int x, int y) {
		for (auto s : shape.spans) {
			for (int j = std::max(0, y + s.y - pad); j <= std::min(n - 1, y + s.y + pad); ++j) {
				int right = std::min(n, x + s.right + pad + 1);
				for (int i = std::max(0, x + s.left - pad); i < right; ++i) {
					grid[j][i] = std::max(grid[j][i], right);
				}
			}
		}
	};
	std::vector<std::pair<float, int>> order;
	float largest = 0;
	for (int i = 0; i < (int)islands.size(); ++i) {
		auto &fs = islands[i];
		if (fs.empty()) {
			continue;
		}
		Vector2 mn(1e30f, 1e30f), mx(-1e30f, -1e30f);
		for (int f : fs) {
			for (auto p : uv.at(f)) {
				if (!p.is_finite()) {
					return false;
				}
				mn = mn.min(p);
				mx = mx.max(p);
			}
		}
		if (locked.count(fs.front())) {
			Layout pinned;
			for (int f : fs) for (auto p : uv.at(f)) pinned[f].push_back(p * cfg.pixels);
			paint(initial, raster(fs, pinned, n, 1, false, true, cell, false), 0, 0);
			continue;
		}
		auto size = mx - mn;
		largest = std::max(largest, std::max(size.x, size.y));
		order.emplace_back(-size.length_squared(), i);
	}
	if (order.empty()) {
		return true;
	}
	if (largest <= 1e-12f || pad * 2 >= n) {
		return false;
	}
	std::sort(order.begin(), order.end());
	float low = 0, high = extent / largest;
	Layout best;
	for (int iter = 0; iter < (cfg.density > 0 ? 1 : 11); ++iter) {
		float scale = cfg.density > 0 ? cfg.density : (low + high) * 0.5f;
		Grid grid = initial;
		Layout trial;
		bool fit = true;
		for (auto item : order) {
			auto &fs = islands[item.second];
			int bx = 0, by = 0, score = n + 1;
			Shape best_shape;
			for (int r = 0; r <= (cfg.rotate ? 1 : 0); ++r) {
				Shape shape = raster(fs, uv, n, scale, r, false, cell, cfg.snap);
				if (shape.spans.empty()) {
					continue;
				}
				for (int y = pad; y + shape.h <= rows - pad && y + shape.h < score; ++y) {
					for (int x = pad; x + shape.w <= cols - pad;) {
						int next = x;
						for (Span s : shape.spans) {
							auto &row = grid[y + s.y];
							for (int i = x + s.left; i <= x + s.right; ++i) {
								if (row[i]) {
									next = row[i] - s.left;
									break;
								}
							}
							if (next > x) {
								break;
							}
						}
						if (next == x) {
							score = y + shape.h;
							bx = x;
							by = y;
							best_shape = shape;
							break;
						}
						x = next;
					}
				}
			}
			if (best_shape.spans.empty()) {
				fit = false;
				break;
			}
			paint(grid, best_shape, bx, by);
			for (int f : fs) {
				for (auto p : uv.at(f)) {
					trial[f].push_back(((turn(p, best_shape.turned) - best_shape.offset) * scale + Vector2(bx, by) * cell) / cfg.pixels);
				}
			}
		}
		if (fit) {
			best = std::move(trial);
			low = scale;
		} else {
			high = scale;
		}
	}
	if (best.empty()) {
		return false;
	}
	for (auto &entry : best) {
		uv[entry.first] = std::move(entry.second);
	}
	return true;
}
} // namespace

bool place(const Islands &islands, Layout &uv, const std::set<int> &locked, const Packing &cfg) {
	if (!cfg.pixels.is_finite() || cfg.pixels.x <= 0 || cfg.pixels.y <= 0 || islands.empty()) return false;
	if (cfg.contour || (cfg.rotate && cfg.quarter) || !locked.empty()) return nest(islands, uv, locked, cfg);
	struct Box { Vector2 lo, size, pos; };
	std::vector<Box> boxes;
	std::vector<int> order;
	float high = 1e30f;
	for (const auto &fs : islands) {
		Vector2 lo(1e30f, 1e30f), hi(-1e30f, -1e30f);
		for (int f : fs) for (Vector2 p : uv.at(f)) {
			if (!p.is_finite()) return false;
			lo = lo.min(p);
			hi = hi.max(p);
		}
		const Vector2 size = (hi - lo).max(Vector2(1e-7f, 1e-7f));
		high = std::min(high, std::min(cfg.pixels.x / size.x, cfg.pixels.y / size.y));
		order.push_back(int(boxes.size()));
		boxes.push_back({lo, size, {}});
	}
	std::sort(order.begin(), order.end(), [&](int a, int b) { return boxes[a].size.y > boxes[b].size.y; });
	const float gap = cfg.snap ? std::ceil(cfg.margin) : cfg.margin;
	auto shelves = [&](float scale) {
		float x = gap, y = gap, row = 0;
		for (int i : order) {
			auto &b = boxes[i];
			const Vector2 shift = cfg.snap ? alignment(islands[i], uv, b.lo, false, scale) : Vector2();
			Vector2 size = b.size * scale + shift;
			if (cfg.snap) size = (size - Vector2(1e-5f, 1e-5f)).ceil();
			if (x + size.x + gap > cfg.pixels.x) {
				x = gap;
				y += row + gap;
				row = 0;
			}
			if (x + size.x + gap > cfg.pixels.x || y + size.y + gap > cfg.pixels.y) return false;
			b.pos = Vector2(x, y) + shift;
			x += size.x + gap;
			row = std::max(row, size.y);
		}
		return true;
	};
	float scale = cfg.density;
	if (scale <= 0) {
		for (int i = 0; i < 32; ++i) {
			float mid = (scale + high) * 0.5f;
			if (shelves(mid)) scale = mid;
			else high = mid;
		}
	}
	if (!(scale > 0) || !shelves(scale)) return false;
	for (int i : order) {
		const auto &b = boxes[i];
		for (int f : islands[i]) for (auto &p : uv.at(f)) p = ((p - b.lo) * scale + b.pos) / cfg.pixels;
	}
	return true;
}
} // namespace hewn::unwrap
