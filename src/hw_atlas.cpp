#include "hw_atlas.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <queue>
#include <unordered_map>
#include <unordered_set>

namespace hewn::unwrap {
namespace {
struct Sets {
	std::vector<int> p;
	Sets(int n) : p(n) { std::iota(p.begin(), p.end(), 0); }
	int root(int a) {
		while (a != p[a]) {
			p[a] = p[p[a]];
			a = p[a];
		}
		return a;
	}
	void join(int a, int b) { p[root(a)] = root(b); }
};

struct Side {
	int f, i;
};
struct Link {
	int to;
	uint64_t edge;
	float bend;
};
using Graph = std::unordered_map<int, std::vector<Link>>;
using Cuts = std::unordered_set<uint64_t>;

std::vector<int> triangles(const Mesh &m, int f) {
	std::vector<Vector3> pts;
	std::vector<int> indices;
	face_points(m, m.faces[f], pts);
	triangulate(pts, face_normal(m, m.faces[f]), indices);
	return indices;
}

// Align long straight boundaries before nesting. Limit the number of
// orientations tested on dense, curved charts.
void align_chart(const std::vector<int> &fs, Layout &uv) {
	std::map<int, float> lengths;
	for (int f : fs) {
		const auto &q = uv[f];
		for (size_t i = 0; i < q.size(); ++i) {
			auto d = q[(i + 1) % q.size()] - q[i];
			int bin = (int)std::round(std::remainder(d.angle(), 1.57079632679f) * 10000);
			lengths[bin] += d.length();
		}
	}
	std::vector<std::pair<float, int>> order;
	for (auto [bin, len] : lengths) {
		order.emplace_back(-len, bin);
	}
	std::sort(order.begin(), order.end());
	float best = 1e30f, angle = 0;
	for (int i = -1; i < std::min(32, (int)order.size()); ++i) {
		float a = i < 0 ? 0 : -order[i].second * 0.0001f;
		Vector2 mn(1e30f, 1e30f), mx(-1e30f, -1e30f);
		for (int f : fs) {
			for (auto v : uv[f]) {
				auto p = v.rotated(a);
				mn = mn.min(p);
				mx = mx.max(p);
			}
		}
		auto size = mx - mn;
		float area = size.x * size.y;
		if (area < best * 0.99999f) {
			best = area;
			angle = a;
		}
	}
	for (int f : fs) {
		for (auto &p : uv[f]) {
			p = p.rotated(angle);
		}
	}
}

struct Triangle {
	int f;
	Vector2 p[3], mn, mx;
};
bool intersects(const Triangle &a, const Triangle &b) {
	if (a.mx.y <= b.mn.y || b.mx.y <= a.mn.y) {
		return false;
	}
	for (auto t : {&a, &b}) {
		for (int j = 0; j < 3; ++j) {
			Vector2 e = t->p[(j + 1) % 3] - t->p[j];
			float lo = 1e30f, hi = -1e30f;
			for (auto p : (t == &a ? b : a).p) {
				float s = e.cross(p - t->p[j]);
				lo = std::min(lo, s);
				hi = std::max(hi, s);
			}
			float eps = e.length_squared() * 1e-6f;
			if (e.cross(t->p[(j + 2) % 3] - t->p[j]) > 0 ? hi <= eps : lo >= -eps) {
				return false;
			}
		}
	}
	return true;
}

// The patch has its own vertex indices. Two corners share a UV unknown
// only if a fan of uncut edges connects them at the same endpoint.
struct Patch {
	Mesh tri;
	std::map<int, std::vector<int>> corners;
	std::vector<int> original;
	Constraints constraints;
	bool conflict = false;
	Patch(const Mesh &m, const std::vector<int> &fs, const Cuts &cuts, const Layout &src, int channel) {
		int n = 0;
		std::unordered_map<uint64_t, Side> sides;
		for (int f : fs) {
			auto &ids = corners[f];
			for (int i = 0; i < m.faces[f].size(); ++i) {
				ids.push_back(n++);
			}
		}
		Sets sets(n);
		for (int f : fs) {
			const auto &face = m.faces[f];
			for (int i = 0; i < face.size(); ++i) {
				int j = (i + 1) % face.size();
				auto key = ekey(face.v[i], face.v[j]);
				if (cuts.count(key)) {
					continue;
				}
				auto pair = sides.emplace(key, Side{f, i});
				if (pair.second) {
					continue;
				}
				auto s = pair.first->second;
				const auto &other = m.faces[s.f];
				int k = (s.i + 1) % other.size();
				if (face.v[i] == other.v[s.i]) {
					std::swap(k, s.i);
				}
				sets.join(corners[f][i], corners[s.f][k]);
				sets.join(corners[f][j], corners[s.f][s.i]);
			}
		}
		std::vector<int> remap(n, -1);
		for (int f : fs) {
			auto &ids = corners[f];
			const auto &face = m.faces[f];
			for (int i = 0; i < face.size(); ++i) {
				int &v = remap[sets.root(ids[i])];
				if (v < 0) {
					v = (int)tri.pos.size();
					tri.pos.push_back(m.pos[face.v[i]]);
					original.push_back(face.v[i]);
				}
				ids[i] = v;
				if (face.pinned(i, channel) && src.count(f)) {
					Vector2 p = src.at(f)[i];
					auto inserted = constraints.pins.emplace(v, p);
					if (!inserted.second && !inserted.first->second.is_equal_approx(p)) {
						conflict = true;
					}
				}
			}
			auto t = triangles(m, f);
			for (size_t i = 2; i < t.size(); i += 3) {
				Face face_tri;
				face_tri.v = {ids[t[i - 2]], ids[t[i - 1]], ids[t[i]]};
				tri.faces.push_back(std::move(face_tri));
			}
		}
	}

	// Join two distinct boundary loops by a shortest path on original edges.
	bool open_tube(Cuts &cuts) const {
		std::unordered_map<uint64_t, int> count;
		for (auto &item : corners) {
			auto &v = item.second;
			for (size_t j = 0; j < v.size(); ++j) {
				++count[ekey(v[j], v[(j + 1) % v.size()])];
			}
		}
		int n = (int)tri.pos.size();
		Sets loops(n);
		std::vector<bool> boundary(n);
		std::vector<std::vector<int>> graph(n);
		for (auto &item : corners) {
			auto &v = item.second;
			for (size_t j = 0; j < v.size(); ++j) {
				int a = v[j], b = v[(j + 1) % v.size()];
				if (count.at(ekey(a, b)) == 1) {
					boundary[a] = boundary[b] = true;
					loops.join(a, b);
				}
				graph[a].push_back(b);
				graph[b].push_back(a);
			}
		}
		std::set<int> roots;
		for (int i = 0; i < n; ++i) {
			if (boundary[i]) {
				roots.insert(loops.root(i));
			}
		}
		if (roots.size() != 2) {
			return false;
		}
		using Step = std::pair<float, int>;
		std::priority_queue<Step, std::vector<Step>, std::greater<Step>> q;
		std::vector<int> prev(n, -1);
		std::vector<float> dist(n, 1e30f);
		for (int i = 0; i < n; ++i) {
			if (boundary[i] && loops.root(i) == *roots.begin()) {
				dist[i] = 0;
				q.emplace(0.f, i);
			}
		}
		while (!q.empty()) {
			auto [d, a] = q.top();
			q.pop();
			if (d > dist[a]) {
				continue;
			}
			if (boundary[a] && prev[a] >= 0) {
				for (; prev[a] >= 0; a = prev[a]) {
					cuts.insert(ekey(original[a], original[prev[a]]));
				}
				return true;
			}
			for (int b : graph[a]) {
				float cost = d + tri.pos[a].distance_to(tri.pos[b]);
				if (cost < dist[b]) {
					dist[b] = cost;
					prev[b] = a;
					q.emplace(cost, b);
				}
			}
		}
		return false;
	}

	bool solve(Method method, Layout &out, const Layout &src) {
		if (tri.faces.empty() || conflict) {
			return false;
		}
		if (method == ANGLE || method == AUTO) {
			fit_angles(tri, constraints);
		}
		std::vector<int> ids(tri.faces.size());
		std::iota(ids.begin(), ids.end(), 0);
		Layout result;
		if (!lscm(tri, ids, result, false, nullptr, &constraints)) {
			return false;
		}
		std::vector<Vector2> uv(tri.pos.size());
		for (int f : ids) {
			for (int j = 0; j < 3; ++j) {
				uv[tri.faces[f].v[j]] = result.at(f)[j];
			}
		}
		if (constraints.pins.size() == 1) {
			auto [id, p] = *constraints.pins.begin();
			// A single pin fixes translation only. Keep the previous orientation
			// and scale using the remaining corners, even during a drag.
			Vector2 from, to;
			int count = 0;
			for (auto &item : corners) {
				for (size_t j = 0; j < item.second.size(); ++j) {
					int v = item.second[j];
					if (v == id) {
						continue;
					}
					from += uv[v];
					to += src.at(item.first)[j];
					++count;
				}
			}
			if (count) {
				from /= count;
				to /= count;
			}
			double norm = 0;
			Vector2 coeff;
			for (auto &item : corners) {
				for (size_t j = 0; j < item.second.size(); ++j) {
					int v = item.second[j];
					if (v == id) {
						continue;
					}
					Vector2 a = uv[v] - from, b = src.at(item.first)[j] - to;
					coeff += Vector2(a.dot(b), a.cross(b));
					norm += a.length_squared();
				}
			}
			if (norm > 1e-14 && coeff.length_squared() > 1e-20f) {
				coeff /= (float)norm;
			} else {
				coeff = Vector2(1, 0);
			}
			Vector2 center = uv[id];
			for (auto &u : uv) {
				auto d = u - center;
				u = p + Vector2(coeff.x * d.x - coeff.y * d.y, coeff.y * d.x + coeff.x * d.y);
			}
		}
		for (auto &pin : constraints.pins) {
			uv[pin.first] = pin.second;
		}
		if (method == STRETCH || method == AUTO) {
			minimize_stretch(tri, uv, constraints);
		}
		for (auto &item : corners) {
			auto &points = out[item.first];
			points.clear();
			for (int v : item.second) {
				if (!uv[v].is_finite()) {
					return false;
				}
				points.push_back(uv[v]);
			}
		}
		return true;
	}
};
} // namespace

std::set<int> problems(const Mesh &m, const std::vector<int> &fs, const Layout &uv, float limit) {
	std::vector<Triangle> tris;
	std::set<int> bad;
	std::vector<std::pair<int, float>> scales;
	double total2 = 0, total3 = 0;
	for (int f : fs) {
		const auto &face = m.faces[f];
		if (!uv.count(f) || uv.at(f).size() != face.v.size()) {
			bad.insert(f);
			continue;
		}
		const auto &q = uv.at(f);
		auto idx = triangles(m, f);
		for (size_t i = 2; i < idx.size(); i += 3) {
			int a = idx[i - 2], b = idx[i - 1], c = idx[i];
			Vector3 x = m.pos[face.v[b]] - m.pos[face.v[a]], y = m.pos[face.v[c]] - m.pos[face.v[a]];
			Vector2 u = q[b] - q[a], v = q[c] - q[a];
			float area = x.cross(y).length(), det = -u.cross(v);
			if (!(det > 1e-14f && area > 1e-14f) || !std::isfinite(det)) {
				bad.insert(f);
				continue;
			}
			// Sum of the singular value ratio and its reciprocal.
			float ratio =
				(u.length_squared() * y.length_squared() + v.length_squared() * x.length_squared() - 2 * u.dot(v) * x.dot(y)) / (det * area);
			if (ratio > limit + 1 / limit + 1e-4f) {
				bad.insert(f);
			}
			total2 += det;
			total3 += area;
			scales.emplace_back(f, det / area);
			tris.push_back({f, {q[a], q[b], q[c]}, q[a].min(q[b]).min(q[c]), q[a].max(q[b]).max(q[c])});
		}
	}
	for (auto [f, k] : scales) {
		if (k * total3 > total2 * limit * limit || k * total3 * limit * limit < total2) {
			bad.insert(f);
		}
	}
	std::sort(tris.begin(), tris.end(), [](auto &a, auto &b) { return a.mn.x < b.mn.x; });
	for (size_t i = 0; i < tris.size(); ++i) {
		for (size_t j = i + 1; j < tris.size() && tris[j].mn.x < tris[i].mx.x; ++j) {
			if (intersects(tris[i], tris[j])) {
				bad.insert(tris[i].f);
				bad.insert(tris[j].f);
			}
		}
	}
	return bad;
}

bool atlas(const Mesh &m, const std::vector<int> &faces, const Options &o, Vector2 origin, Layout &uv) {
	if (faces.empty()) {
		return false;
	}
	const bool automatic = o.method == SMART || o.method == AUTO;
	const float threshold = std::cos(o.angle * 0.01745329252f);
	std::unordered_map<uint64_t, std::vector<Side>> edges;
	std::vector<Vector3> normals(m.faces.size());
	Cuts cuts;
	Graph graph;
	for (int f : faces) {
		const auto &face = m.faces[f];
		normals[f] = face_normal(m, face);
		graph[f];
		for (int i = 0; i < face.size(); ++i) {
			edges[ekey(face.v[i], face.v[(i + 1) % face.size()])].push_back({f, i});
		}
	}
	for (auto &[key, sides] : edges) {
		if (sides.size() != 2) {
			cuts.insert(key);
			continue;
		}
		int a = sides[0].f, b = sides[1].f;
		auto attr = m.edge_attrs.find(key);
		float cosine = normals[a].dot(normals[b]);
		bool split = attr != m.edge_attrs.end() && ((o.seams && attr->second.seam) || (o.sharp && attr->second.sharp));
		split |= o.materials && m.faces[a].material != m.faces[b].material;
		if (o.live) {
			auto &va = m.faces[a].v;
			auto &vb = m.faces[b].v;
			int i = sides[0].i, j = sides[1].i;
			int ia = (i + 1) % va.size(), jb = (j + 1) % vb.size();
			if (va[i] == vb[j]) {
				std::swap(j, jb);
			}
			split |= !uv.at(a)[i].is_equal_approx(uv.at(b)[jb]) || !uv.at(a)[ia].is_equal_approx(uv.at(b)[j]);
		}
		if (split || (automatic && cosine < threshold)) {
			cuts.insert(key);
			continue;
		}
		// Prefer cutting concave folds over equally bent exposed ridges.
		auto axis = (m.pos[m.faces[a].v[(sides[0].i + 1) % m.faces[a].size()]] - m.pos[m.faces[a].v[sides[0].i]]).normalized();
		bool inside = normals[a].cross(normals[b]).dot(axis) < 0;
		float bend = std::max(0.0f, 1 - cosine) * (inside ? 1.5f : 1.f);
		graph[a].push_back({b, key, bend});
		graph[b].push_back({a, key, bend});
	}
	for (auto &entry : graph) {
		std::sort(entry.second.begin(), entry.second.end(), [](Link a, Link b) { return a.bend == b.bend ? a.to < b.to : a.bend < b.bend; });
	}
	Islands groups;
	std::unordered_set<int> seen;
	auto order = faces;
	std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
		return face_normal_raw(m, m.faces[a]).length_squared() > face_normal_raw(m, m.faces[b]).length_squared();
	});
	for (int seed : order) {
		if (!seen.insert(seed).second) {
			continue;
		}
		std::vector<int> part{seed};
		for (size_t i = 0; i < part.size(); ++i) {
			for (auto e : graph[part[i]]) {
				if (o.method == SMART && normals[e.to].dot(normals[seed]) < threshold) {
					continue;
				}
				if (seen.insert(e.to).second) {
					part.push_back(e.to);
				}
			}
		}
		groups.push_back(std::move(part));
	}
	if (o.merge && o.method == SMART) {
		std::map<int, int> owner;
		for (int i = 0; i < (int)groups.size(); ++i) {
			for (int f : groups[i]) {
				owner[f] = i;
			}
		}
		for (int i = 0; i < (int)groups.size(); ++i) {
			auto &part = groups[i];
			if (part.empty() || part.size() > 2) {
				continue;
			}
			int best = -1;
			float cost = 2;
			for (int f : part) {
				for (auto e : graph[f]) {
					int j = owner[e.to];
					if (i != j && groups[j].size() >= part.size() && e.bend < cost) {
						cost = e.bend;
						best = j;
					}
				}
			}
			if (best >= 0) {
				for (int f : part) {
					groups[best].push_back(f);
					owner[f] = best;
				}
				part.clear();
			}
		}
	}

	Islands islands;
	std::set<int> locked;
	Layout out;
	while (!groups.empty()) {
		auto fs = std::move(groups.back());
		groups.pop_back();
		if (fs.empty()) {
			continue;
		}
		Patch patch(m, fs, cuts, uv, o.channel);
		bool pinned = !patch.constraints.pins.empty();
		if (o.live && !pinned) {
			continue;
		}
		bool ok = false;
		if (o.method == SMART && !pinned) {
			Vector3 normal;
			for (int f : fs) {
				normal += face_normal_raw(m, m.faces[f]);
			}
			planar(m, fs, normal, out);
			ok = true;
		} else {
			if (o.method == AUTO && !pinned &&
				std::any_of(fs.begin(), fs.end(), [&](int f) { return normals[fs.front()].dot(normals[f]) < 0.9f; }) && patch.open_tube(cuts)) {
				patch = Patch(m, fs, cuts, uv, o.channel);
			}
			ok = patch.solve(o.method, out, uv);
		}
		if (automatic && ok && !pinned) {
			ok = problems(m, fs, out, o.distortion).empty();
		}
		if (!ok && o.live) {
			for (int f : fs) {
				out.erase(f);
			}
			continue;
		}
		if (!ok && pinned) {
			return false;
		}
		if (!ok && fs.size() > 1 && automatic) {
			// Bisect using geodesic distance in the dual graph. Crossing a
			// crease costs more, so a chart tends to end at a crease.
			std::unordered_set<int> inside(fs.begin(), fs.end());
			auto distances = [&](int start) {
				std::map<int, float> d;
				for (int f : fs) {
					d[f] = 1e30f;
				}
				using Step = std::pair<float, int>;
				std::priority_queue<Step, std::vector<Step>, std::greater<Step>> q;
				d[start] = 0;
				q.emplace(0.f, start);
				while (!q.empty()) {
					auto [w, f] = q.top();
					q.pop();
					if (w > d[f]) {
						continue;
					}
					for (auto e : graph[f]) {
						if (inside.count(e.to)) {
							float next = w + 1 + 8 * e.bend;
							if (next < d[e.to]) {
								d[e.to] = next;
								q.emplace(next, e.to);
							}
						}
					}
				}
				return d;
			};
			auto far = [&](const std::map<int, float> &d) {
				return *std::max_element(fs.begin(), fs.end(), [&](int a, int b) { return d.at(a) < d.at(b); });
			};
			auto d = distances(far(distances(fs.front())));
			auto other = distances(far(d));
			std::vector<int> left, right;
			for (int f : fs) {
				(d[f] < other[f] ? left : right).push_back(f);
			}
			if (left.empty() || right.empty()) {
				return false;
			}
			groups.push_back(std::move(left));
			groups.push_back(std::move(right));
			continue;
		}
		if (!ok) {
			if (!automatic && fs.size() > 1) {
				return false;
			}
			planar(m, fs, normals[fs.front()], out);
		}
		if (pinned) {
			locked.insert(fs.begin(), fs.end());
		}
		if (automatic && !pinned) {
			double area = 0, mapped = 0, previous = 0;
			for (int f : fs) {
				auto polygon_area = [](const std::vector<Vector2> &q) {
					double a = 0;
					for (size_t j = 2; j < q.size(); ++j) {
						a += (q[j - 1] - q[0]).cross(q[j] - q[0]);
					}
					return std::abs(a);
				};
				area += face_normal_raw(m, m.faces[f]).length();
				mapped += polygon_area(out[f]);
				if (uv.count(f)) {
					previous += polygon_area(uv.at(f));
				}
			}
			if (!(mapped > 1e-14 && area > 1e-14)) {
				return false;
			}
			const bool keep = o.use_packing ? !o.packing.equalize && !o.packing.density : o.density;
			float scale = std::sqrt((keep && previous > 1e-14 ? previous : area) / mapped);
			for (int f : fs) {
				for (auto &p : out[f]) {
					p *= scale;
				}
			}
			if (o.use_packing ? o.packing.rotate && !o.packing.quarter : o.pack || o.method == AUTO) {
				align_chart(fs, out);
			}
		}
		islands.push_back(std::move(fs));
	}
	if (!o.live) {
		if (automatic && o.pack) {
			Packing settings = o.packing;
			if (!o.use_packing) {
				settings.contour = true;
				settings.margin = o.margin;
				settings.density = o.density ? 1 : 0;
			}
			if (!place(islands, out, locked, settings)) {
				return false;
			}
		} else {
			Islands free;
			for (int f : locked) {
				for (auto p : out[f]) {
					origin.x = std::max(origin.x, p.x + 0.1f);
				}
			}
			for (auto &is : islands) {
				if (!locked.count(is.front())) {
					free.push_back(is);
				}
			}
			row(free, out, origin, 0.1f);
		}
	}
	uv = std::move(out);
	return !uv.empty();
}
} // namespace hewn::unwrap
