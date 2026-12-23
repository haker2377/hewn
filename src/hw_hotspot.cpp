#include "hw_hotspot.h"
#include "hw_unwrap.h"

#include <godot_cpp/variant/dictionary.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>

using namespace godot;

namespace hewn {

namespace {

int find_root(std::vector<int> &p, int x) {
	while (p[x] != x) {
		p[x] = p[p[x]];
		x = p[x];
	}
	return x;
}

bool nearly_square(float w, float h) {
	return w >= 0.9f * h && w <= 1.1f * h;
}

bool turn_strip(int tile, float w, float h) {
	return tile == 1 ? h > w : w > h;
}

bool may_rotate(const HotspotRect &cell, const HotspotOptions &options) {
	return cell.turn == 2 || (cell.turn == 0 && options.turn && cell.orient != 1);
}

// Automatic picks require a matching orientation. Prefer a matching side
// (outer, inner, opening) when one is available on the requested atlas.
int pick(const std::vector<HotspotRect> &p_rects, float w, float h, int kind, int side, int p_atlas, float p_meters, const HotspotOptions &o,
		const std::vector<Vector2> &p_sizes, uint32_t p_seed, bool &r_turned, bool p_round, bool p_band = false) {
	r_turned = false;
	w = std::max(1e-4f, w);
	h = std::max(1e-4f, h);
	const float k = std::min(1.0f, std::max(0.0f, o.weight));
	auto usable_any = [&](const HotspotRect &R) {
		if (!R.enabled || R.weight <= 0.0f || (R.orient != 0 && R.orient != kind) || R.r.size.x < 1e-6f || R.r.size.y < 1e-6f || (p_atlas >= 0 && R.atlas != p_atlas)) {
			return false;
		}
		if ((R.min_size > 0.0f && p_meters < R.min_size) || (R.max_size > 0.0f && p_meters > R.max_size)) {
			return false;
		}
		return true;
	};
	// (round cells: a round piece gets one when there is one; any other piece never)
	bool round_cells = false;
	for (const HotspotRect &R : p_rects) {
		round_cells = round_cells || (R.radial && usable_any(R));
	}
	const bool want_round = p_round && round_cells;
	auto usable = [&](const HotspotRect &R) { return usable_any(R) && R.radial == want_round; };
	auto side_matches = [&](const HotspotRect &R) { return R.side == 0 || R.side == side; };
	const bool prefer_side = std::any_of(p_rects.begin(), p_rects.end(), [&](const HotspotRect &R) {
		return usable(R) && side_matches(R);
	});
	struct Cand {
		int cell;
		bool turned;
		float score;
		float weight;
	};
	std::vector<Cand> cands;
	float best = 1e30f;
	for (int c = 0; c < (int)p_rects.size(); c++) {
		const HotspotRect &R = p_rects[c];
		if (!usable(R) || (prefer_side && !side_matches(R))) {
			continue;
		}
		const float ks = 1.0f / std::max(1e-3f, R.scale);
		// Only the usable part contributes pixels. A repeat spans its full axis.
		const Vector2 pad = R.padding.min(R.r.size * 0.45f);
		const float cw = std::max(1e-6f, p_sizes[c].x * ks * (R.tile == 1 ? 1 : 1 - 2 * pad.x / R.r.size.x));
		const float ch = std::max(1e-6f, p_sizes[c].y * ks * (R.tile == 2 ? 1 : 1 - 2 * pad.y / R.r.size.y));
		// (upwards: kept upright unless it may turn; the others at any quarter turn unless they may not)
		const bool may_turn = may_rotate(R, o);
		// Each cell gets one chance, even when both rotations fit equally well.
		Cand candidate{ c, false, 1e30f, R.weight };
		const bool along = R.tile && may_turn && !nearly_square(w, h);
		for (int turn = 0; turn < (may_turn ? 2 : 1); turn++) {
			if ((along && bool(turn) != turn_strip(R.tile, w, h)) || (turn && p_band && !R.tile)) {
				continue;
			}
			const float fw = turn ? h : w, fh = turn ? w : h;
			float shape, size;
			// A strip can grow along the repeat axis. Below one tile, prefer
			// the aspect that leaves less of the original detail cropped.
			if (R.tile == 1) {
				shape = std::max(0.0f, std::log((cw / ch) / (fw / fh)));
				// Effective tile area includes repeats, so the fixed axis enters twice.
				size = 2.0f * std::fabs(std::log(fh / ch));
			} else if (R.tile == 2) {
				shape = std::max(0.0f, std::log((fw / fh) / (cw / ch)));
				size = 2.0f * std::fabs(std::log(fw / cw));
			} else {
				shape = std::fabs(std::log((fw / fh) / (cw / ch)));
				size = std::fabs(std::log((fw * fh) / (cw * ch)));
			}
			const float score = shape * (1.0f - k) + size * k;
			if (score < candidate.score) {
				candidate.score = score;
				candidate.turned = turn != 0;
			}
		}
		cands.push_back(candidate);
		best = std::min(best, candidate.score);
	}
	std::vector<Cand> top;
	float total = 0.0f;
	const float range = std::max(0.0f, o.spread) * 1.5f;
	for (Cand c : cands) {
		const float gap = c.score - best;
		if (gap > 1e-6f) {
			if (gap >= range) {
				continue;
			}
			// Fade linearly to zero at the outer edge of the spread.
			c.weight *= 1.0f - gap / range;
		}
		top.push_back(c);
		total += c.weight;
	}
	if (top.empty()) {
		return -1;
	}
	std::sort(top.begin(), top.end(), [](const Cand &a, const Cand &b) { return a.score < b.score || (a.score == b.score && a.cell < b.cell); });
	// (by chance, the heavier ones more often; another variant: the next)
	const uint32_t r = (p_seed + (uint32_t)std::max(0, o.variant) * 2654435761u) * 2246822519u;
	float at = (float)((r >> 8) & 0xffff) / 65536.0f * total;
	size_t pick_i = 0;
	for (size_t i = 0; i < top.size(); i++) {
		at -= top[i].weight;
		if (at < 0.0f) {
			pick_i = i;
			break;
		}
		pick_i = i;
	}
	r_turned = top[pick_i].turned;
	return top[pick_i].cell;
}

struct Piece {
	std::vector<int> faces;
	Vector3 u_ax, v_ax;
	Vector2 mn;
	float w = 0.0f, h = 0.0f;
	float density_scale = 1.0f;
	int kind = 1;
	int side = 0;
	int lock = -1;
	uint32_t seed = 0;
	bool round = false; // (its outline a circle / an oval: for the round cells)
	bool strip = false; // (a strip of quads: laid out along it, not projected)
	std::vector<std::vector<Vector2>> flat; // (a strip's: each face's corners laid out, meters; as P.faces)
};

// Validate the actual render triangles in one island, before any atlas
// transform. Different islands are allowed to reuse the same cell.
struct ChartTriangle {
	Vector2 p[3];
	Vector2 lo, hi;

	// Both triangles are counterclockwise. Shared vertices and edges are OK.
	bool separates(const ChartTriangle &other) const {
		for (int i = 0; i < 3; i++) {
			const Vector2 d = p[(i + 1) % 3] - p[i];
			const float tol = 1e-6f * (std::fabs(d.x) + std::fabs(d.y));
			if (d.cross(other.p[0] - p[i]) <= tol && d.cross(other.p[1] - p[i]) <= tol &&
					d.cross(other.p[2] - p[i]) <= tol) {
				return true;
			}
		}
		return false;
	}
};

bool valid_chart(const Mesh &m, Piece &piece, const Transform3D &xf) {
	if (!(piece.w > 1e-8f && piece.h > 1e-8f)) {
		return false;
	}
	std::vector<ChartTriangle> triangles;
	triangles.reserve(piece.faces.size() * 2);
	std::vector<Vector3> pts;
	std::vector<int> indices;
	const Vector2 size(piece.w, piece.h);
	double surface = 0, mapped = 0;
	int winding = 0;
	for (size_t i = 0; i < piece.faces.size(); i++) {
		const Face &face = m.faces[piece.faces[i]];
		face_points(m, face, pts);
		indices.clear();
		triangulate(pts, face_normal(m, face), indices);
		if (indices.empty()) {
			return false;
		}
		for (size_t t = 0; t + 2 < indices.size(); t += 3) {
			ChartTriangle tri;
			for (int j = 0; j < 3; j++) {
				const int k = indices[t + j];
				Vector2 q;
				if (piece.flat.empty()) {
					const Vector3 w = xf.xform(pts[k]);
					q = Vector2(piece.u_ax.dot(w), -piece.v_ax.dot(w));
				} else {
					q = piece.flat[i][k];
				}
				tri.p[j] = (q - piece.mn) / size;
			}
			const float area = (tri.p[1] - tri.p[0]).cross(tri.p[2] - tri.p[0]);
			if (!std::isfinite(area) || std::fabs(area) < 1e-12f || area * winding < 0) {
				return false;
			}
			// A nearly edge-on triangle may retain its sign yet lose almost
			// all its area. Compare before stretching the chart into a cell.
			const Vector3 ab = xf.basis.xform(pts[indices[t + 1]] - pts[indices[t]]);
			const Vector3 ac = xf.basis.xform(pts[indices[t + 2]] - pts[indices[t]]);
			const float world_area = ab.cross(ac).length();
			surface += world_area;
			mapped += std::fabs(area);
			if (std::fabs(area) * size.x * size.y < 0.05f * world_area) {
				return false;
			}
			winding = area > 0 ? 1 : -1;
			if (winding < 0) {
				std::swap(tri.p[1], tri.p[2]);
			}
			tri.lo = tri.p[0].min(tri.p[1]).min(tri.p[2]);
			tri.hi = tri.p[0].max(tri.p[1]).max(tri.p[2]);
			triangles.push_back(tri);
		}
	}
	std::sort(triangles.begin(), triangles.end(), [](const ChartTriangle &a, const ChartTriangle &b) { return a.lo.x < b.lo.x; });
	for (size_t i = 0; i < triangles.size(); i++) {
		const ChartTriangle &a = triangles[i];
		for (size_t j = i + 1; j < triangles.size() && triangles[j].lo.x < a.hi.x; j++) {
			const ChartTriangle &b = triangles[j];
			if (a.lo.y < b.hi.y && b.lo.y < a.hi.y && !a.separates(b) && !b.separates(a)) {
				return false;
			}
		}
	}
	// Preserve the chart aspect. The required cell area is the surface
	// area divided by the occupied fraction of the UV rectangle.
	if (!(surface > 0) || !std::isfinite(surface)) {
		return false;
	}
	piece.density_scale = std::sqrt(surface / (mapped * size.x * size.y));
	return true;
}

// A closed surface cannot be projected as a single chart. Group connected
// faces facing the same side of a box, respecting the original seams.
void split_chart(const Mesh &m, const std::vector<int> &faces, const std::vector<Vector3> &normals,
		bool seams, std::vector<int> &parent, std::vector<std::vector<int>> &pending) {
	auto side = [&](int f) {
		const int axis = normals[f].abs().max_axis_index();
		return 2 * axis + (normals[f][axis] < 0);
	};
	std::unordered_map<uint64_t, int> first;
	for (int f : faces) {
		parent[f] = f;
		const Face &face = m.faces[f];
		for (int i = 0; i < face.size(); i++) {
			const uint64_t edge = ekey(face.v[i], face.v[(i + 1) % face.size()]);
			const auto attr = m.edge_attrs.find(edge);
			if (seams && attr != m.edge_attrs.end() && attr->second.seam) {
				continue;
			}
			auto entry = first.emplace(edge, f);
			if (!entry.second && side(f) == side(entry.first->second)) {
				parent[find_root(parent, f)] = find_root(parent, entry.first->second);
			}
		}
	}
	std::unordered_map<int, std::vector<int>> parts;
	for (int f : faces) {
		parts[find_root(parent, f)].push_back(f);
	}
	if (parts.size() == 1) {
		for (int f : faces) {
			pending.push_back({ f });
		}
	} else {
		for (auto &part : parts) {
			pending.push_back(std::move(part.second));
		}
	}
}

// Irregular bent patches: solve in world units on a compact triangulation.
// Keep the original projection if the solve collapses or flips a triangle.
void lay_conformal(const Mesh &m, Piece &piece, const Basis &basis, HotspotStarts *previous, HotspotStarts &next) {
	Mesh patch;
	std::unordered_map<int, int> index;
	const Vector3 origin = m.pos[m.faces[piece.faces.front()].v.front()];
	for (int f : piece.faces) {
		std::vector<Vector3> corners;
		const Face &face = m.faces[f];
		for (int v : face.v) {
			auto entry = index.emplace(v, (int)patch.pos.size());
			if (entry.second) {
				patch.pos.push_back(basis.xform(m.pos[v] - origin));
			}
			corners.push_back(patch.pos[entry.first->second]);
		}
		std::vector<int> tris;
		triangulate(corners, Vector3(), tris);
		if (tris.empty()) {
			return;
		}
		for (size_t t = 0; t + 2 < tris.size(); t += 3) {
			Face tri;
			for (int j = 0; j < 3; j++) {
				tri.v.push_back(index.at(face.v[tris[t + j]]));
			}
			patch.faces.push_back(std::move(tri));
		}
	}
	std::vector<int> ids(patch.faces.size());
	std::iota(ids.begin(), ids.end(), 0);
	unwrap::Layout layout;
	std::vector<double> *start = nullptr;
	if (previous && patch.pos.size() >= 256) {
		uint64_t key = (uint64_t)piece.faces.front();
		for (const Face &tri : patch.faces) {
			for (int v : tri.v) {
				key = (key ^ (uint64_t)v) * 1099511628211ull;
			}
		}
		start = &next[key];
		auto it = previous->find(key);
		if (it != previous->end()) {
			*start = std::move(it->second);
		}
	}
	if (!unwrap::lscm(patch, ids, layout, true, start)) {
		return;
	}
	// Align the solver's arbitrary rotation with the projected surface.
	// Sum the area-weighted gradients so a grid's diagonals do not bias it.
	Vector2 rotation;
	std::vector<Vector2> coords(patch.pos.size());
	std::vector<char> mapped(patch.pos.size());
	for (int f : ids) {
		const auto &uv = layout.at(f);
		const Face &tri = patch.faces[f];
		const float area = -(uv[1] - uv[0]).cross(uv[2] - uv[0]);
		if (!std::isfinite(area) || area <= 1e-6f * face_normal_raw(patch, tri).length()) {
			return;
		}
		for (int i = 0; i < 3; i++) {
			coords[tri.v[i]] = uv[i];
			mapped[tri.v[i]] = true;
		}
		auto project = [&](int i) {
			const Vector3 d = patch.pos[tri.v[i]] - patch.pos[tri.v[0]];
			return Vector2(d.dot(piece.u_ax), -d.dot(piece.v_ax));
		};
		const Vector2 a = uv[1] - uv[0], b = uv[2] - uv[0];
		const Vector2 p = project(1), q = project(2);
		// Inverse UV basis times unsigned double area (V points down).
		const Vector2 du = q * a.y - p * b.y;
		const Vector2 dv = p * b.x - q * a.x;
		rotation += Vector2(du.x + dv.y, du.y - dv.x);
	}
	if (std::find(mapped.begin(), mapped.end(), 0) != mapped.end()) {
		return; // triangulation omitted a collinear corner
	}
	const float angle = rotation.angle();
	Vector2 lo(1e30f, 1e30f), hi(-1e30f, -1e30f);
	std::vector<std::vector<Vector2>> flat;
	for (int f : piece.faces) {
		flat.emplace_back();
		for (int v : m.faces[f].v) {
			const Vector2 q = coords[index.at(v)].rotated(angle);
			if (!q.is_finite()) {
				return;
			}
			flat.back().push_back(q);
			lo = lo.min(q);
			hi = hi.max(q);
		}
	}
	piece.flat = std::move(flat);
	piece.mn = lo;
	piece.w = hi.x - lo.x;
	piece.h = hi.y - lo.y;
}

// A band: faces one after another (each joined to at most two of them, by sides that do not touch - a beam's top bent
// any way, a spun wall, a cylinder's sides), laid out along it: the sides between them (rungs) across, U the way
// along their middles, V across them; every face a straight piece of the band. Each face's corners in `r_flat`
// (meters, unmirrored as a plain projection; a wall's V down). False: not a band.
bool lay_band(const Mesh &m, const std::vector<int> &p_faces, const Transform3D &p_xf, int p_kind, std::vector<std::vector<Vector2>> &r_flat) {
	const int n = (int)p_faces.size();
	if (n < 2) {
		return false;
	}
	// the rungs: sides shared by two of the faces
	struct Rung {
		int a, b; // (its vertices)
		int f0, f1; // (the faces, as indices of p_faces)
	};
	std::unordered_map<uint64_t, std::vector<std::pair<int, int>>> at; // (face index, corner)
	for (int k = 0; k < n; k++) {
		const Face &F = m.faces[p_faces[k]];
		for (int i = 0; i < F.size(); i++) {
			at[ekey(F.v[i], F.v[(i + 1) % F.size()])].push_back({ k, i });
		}
	}
	std::vector<Rung> rungs;
	std::vector<std::vector<int>> of_face(n);
	for (const auto &kv : at) {
		if (kv.second.size() != 2 || kv.second[0].first == kv.second[1].first) {
			continue;
		}
		const Face &F = m.faces[p_faces[kv.second[0].first]];
		const int i = kv.second[0].second;
		Rung r{ F.v[i], F.v[(i + 1) % F.size()], kv.second[0].first, kv.second[1].first };
		of_face[r.f0].push_back((int)rungs.size());
		of_face[r.f1].push_back((int)rungs.size());
		rungs.push_back(r);
	}
	int ends = 0;
	for (int k = 0; k < n; k++) {
		if (of_face[k].empty() || of_face[k].size() > 2) {
			return false;
		}
		if (of_face[k].size() == 2) {
			const Rung &x = rungs[of_face[k][0]], &y = rungs[of_face[k][1]];
			if (x.a == y.a || x.a == y.b || x.b == y.a || x.b == y.b) {
				return false; // (its two rungs meet: a fan, a grid's corner - not a band)
			}
		} else {
			ends++;
		}
	}
	if (ends != 0 && ends != 2) {
		return false;
	}
	// the faces in their order along it, the rung before / after each
	std::vector<int> order, before(n, -1), after(n, -1);
	int start = 0;
	for (int k = 0; k < n; k++) {
		if (of_face[k].size() == 1) {
			start = k;
			break;
		}
	}
	{
		int k = start, came = ends ? -1 : of_face[start][0];
		std::vector<char> seen(n, 0);
		while (k >= 0 && !seen[k]) {
			seen[k] = 1;
			order.push_back(k);
			before[k] = came;
			int go = -1;
			for (int r : of_face[k]) {
				if (r != came) {
					go = r;
				}
			}
			after[k] = go;
			if (go < 0) {
				break;
			}
			const int next = rungs[go].f0 == k ? rungs[go].f1 : rungs[go].f0;
			came = go;
			k = next;
		}
		if ((int)order.size() != n) {
			return false;
		}
	}
	auto W = [&](int v) { return p_xf.xform(m.pos[v]); };
	const Basis nb = p_xf.basis.inverse().transposed();
	// each rung: its middle, its U (the way along the middles), the face side's across
	std::vector<Vector3> mid(rungs.size());
	for (size_t r = 0; r < rungs.size(); r++) {
		mid[r] = (W(rungs[r].a) + W(rungs[r].b)) * 0.5f;
	}
	std::vector<float> u_in(n, 0.0f), u_out(n, 0.0f); // (U at the rung before / after each face)
	float u = 0.0f;
	for (int j = 0; j < n; j++) {
		const int k = order[j];
		u_in[k] = u;
		if (before[k] >= 0 && after[k] >= 0) {
			u += mid[before[k]].distance_to(mid[after[k]]);
		}
		u_out[k] = u;
	}
	auto frame = [&](int k, Vector3 &r_t, Vector3 &r_v, Vector3 &r_o, float &r_u) {
		// along (from the rung before to the one after; an end: from / to its middle), across (t x n), its origin
		const Face &F = m.faces[p_faces[k]];
		Vector3 c;
		for (int v : F.v) {
			c += W(v) / (float)F.size();
		}
		const Vector3 nn = nb.xform(face_normal(m, F)).normalized();
		if (before[k] >= 0 && after[k] >= 0) {
			r_t = mid[after[k]] - mid[before[k]];
			r_o = mid[before[k]];
			r_u = u_in[k];
		} else if (after[k] >= 0) {
			r_t = mid[after[k]] - c;
			r_o = mid[after[k]];
			r_u = u_out[k];
		} else {
			r_t = c - mid[before[k]];
			r_o = mid[before[k]];
			r_u = u_in[k];
		}
		r_t = (r_t - nn * nn.dot(r_t)).normalized();
		r_v = r_t.cross(nn).normalized(); // (t, v as a plain projection turns: not mirrored)
	};
	// each rung's across: its two faces' together (its corners the same in both)
	std::vector<Vector3> rung_v(rungs.size());
	for (int k = 0; k < n; k++) {
		Vector3 t, v, o;
		float uu;
		frame(k, t, v, o, uu);
		for (int r : of_face[k]) {
			rung_v[r] += v;
		}
	}
	// a wall: V down it (the whole band turned half round when it would go up)
	float up = 0.0f;
	for (size_t r = 0; r < rungs.size(); r++) {
		// (the rung itself, turned as its faces' across)
		Vector3 rd = W(rungs[r].a) - W(rungs[r].b);
		rd = rd.length() > 1e-9f ? rd.normalized() : rung_v[r].normalized();
		rung_v[r] = rd.dot(rung_v[r]) >= 0.0f ? rd : -rd;
		up += rung_v[r].y;
	}
	const float sign = p_kind == 1 && up > 0.0f ? -1.0f : 1.0f;
	r_flat.assign(n, std::vector<Vector2>());
	for (int k = 0; k < n; k++) {
		const Face &F = m.faces[p_faces[k]];
		Vector3 t, v, o;
		float u0;
		frame(k, t, v, o, u0);
		for (int i = 0; i < F.size(); i++) {
			const int vi = F.v[i];
			Vector2 q;
			int on = -1;
			for (int r : of_face[k]) {
				if (rungs[r].a == vi || rungs[r].b == vi) {
					on = r;
				}
			}
			if (on >= 0) {
				// (a rung's corner: the rung's U, across it as the rung lies - the same in both its faces)
				q = Vector2(on == before[k] ? u_in[k] : u_out[k], (W(vi) - mid[on]).dot(rung_v[on]));
			} else {
				q = Vector2(u0 + (W(vi) - o).dot(t), (W(vi) - o).dot(v));
			}
			r_flat[k].push_back(q * sign);
		}
	}
	return true;
}

// A grid of quads (a cylinder's sides of many rows, bent or spun, a bent wall of many rows): each face a cell, the rows
// one way, the columns the other; closed round one way (a tube: the seam along it, once). Laid out on a grid of the
// columns' and rows' mean sizes, U round the closed way. False: not such a grid.
bool lay_grid(const Mesh &m, const std::vector<int> &p_faces, const Transform3D &p_xf, int p_kind, std::vector<std::vector<Vector2>> &r_flat) {
	const int n = (int)p_faces.size();
	if (n < 4) {
		return false;
	}
	for (int f : p_faces) {
		if (m.faces[f].size() != 4) {
			return false;
		}
	}
	std::unordered_map<uint64_t, std::vector<std::pair<int, int>>> at;
	for (int k = 0; k < n; k++) {
		const Face &F = m.faces[p_faces[k]];
		for (int i = 0; i < 4; i++) {
			at[ekey(F.v[i], F.v[(i + 1) % 4])].push_back({ k, i });
		}
	}
	// across a face's side: the face there and that side's index in it (-1: none)
	auto across = [&](int k, int e, int &r_e2) {
		const Face &F = m.faces[p_faces[k]];
		auto it = at.find(ekey(F.v[e], F.v[(e + 1) % 4]));
		if (it == at.end() || it->second.size() != 2) {
			return -1;
		}
		const std::pair<int, int> o = it->second[0].first == k ? it->second[1] : it->second[0];
		r_e2 = o.second;
		return o.first == k ? -1 : o.first;
	};
	// a walk across opposite sides: d is the side the walk leaves by; in the next face it comes in by e2, leaves by e2 + 2
	auto walk = [&](int k0, int e0, std::vector<int> &r_faces, std::vector<int> &r_out, bool &r_closed) {
		r_faces.clear();
		r_out.clear();
		r_closed = false;
		int k = k0, e = e0;
		for (int guard = 0; guard <= n; guard++) {
			r_faces.push_back(k);
			r_out.push_back(e);
			int e2;
			const int nk = across(k, e, e2);
			if (nk < 0) {
				return;
			}
			if (nk == k0) {
				r_closed = true;
				return;
			}
			k = nk;
			e = (e2 + 2) % 4;
		}
	};
	// the way round: from the first face, the one of its two ways that comes back (else the first)
	int k0 = 0, ei = 0;
	std::vector<int> row, row_out;
	bool closed = false;
	walk(k0, 0, row, row_out, closed);
	if (!closed) {
		std::vector<int> r2, o2;
		bool c2 = false;
		walk(k0, 1, r2, o2, c2);
		if (c2) {
			ei = 1;
			row = r2;
			row_out = o2;
			closed = true;
		}
	}
	if (!closed) {
		// (open both ways: the row from its start - back from the first face as far as it goes)
		std::vector<int> back, bo;
		bool cb = false;
		walk(k0, 2, back, bo, cb);
		const int s = back.back();
		const int se = (bo.back() + 2) % 4;
		walk(s, se, row, row_out, closed);
	}
	const int cols = (int)row.size();
	if (cols < 2 && !closed) {
		return false;
	}
	// each face: its column, row and the side its column goes on by (i+); the rows from the first row on (j+ is the side
	// after i+ round the face), first back to the first row then on
	std::vector<int> col_of(n, -1), row_of(n, -1), off(n, -1);
	// the first row's j- / j+ walks for each of its faces
	int rows_before = 0;
	{
		// how far back (j-) the first row's first face goes: the grid's first row
		std::vector<int> wf, wo;
		bool c = false;
		walk(row[0], (row_out[0] + 3) % 4, wf, wo, c);
		if (c) {
			return false; // (closed both ways: a torus)
		}
		rows_before = (int)wf.size() - 1;
	}
	int rows = -1;
	for (int i = 0; i < cols; i++) {
		std::vector<int> wf, wo;
		bool c = false;
		walk(row[i], (row_out[i] + 3) % 4, wf, wo, c); // j- from the first row
		if (c || (int)wf.size() - 1 != rows_before) {
			return false;
		}
		const int base = wf.back();
		const int base_jp = (wo.back() + 2) % 4; // (the way back up: j+ in that face)
		std::vector<int> up, uo;
		walk(base, base_jp, up, uo, c);
		if (c) {
			return false;
		}
		if (rows < 0) {
			rows = (int)up.size();
		} else if (rows != (int)up.size()) {
			return false; // (not a regular grid)
		}
		for (int j = 0; j < (int)up.size(); j++) {
			const int k = up[j];
			if (col_of[k] >= 0) {
				return false;
			}
			col_of[k] = i;
			row_of[k] = j;
			off[k] = (uo[j] + 3) % 4; // (i+ is the side before j+ round the face)
		}
	}
	if (rows < 1 || cols * rows != n) {
		return false;
	}
	// the grid's points: (I, J), I up to cols (closed: the last is the first again), J up to rows; their places
	const int NI = cols + 1, NJ = rows + 1;
	std::vector<int> grid(NI * NJ, -1);
	for (int k = 0; k < n; k++) {
		const Face &F = m.faces[p_faces[k]];
		const int i = col_of[k], j = row_of[k], o = off[k];
		grid[(i + 1) * NJ + j] = F.v[o];
		grid[(i + 1) * NJ + j + 1] = F.v[(o + 1) % 4];
		grid[i * NJ + j + 1] = F.v[(o + 2) % 4];
		grid[i * NJ + j] = F.v[(o + 3) % 4];
	}
	for (int g : grid) {
		if (g < 0) {
			return false;
		}
	}
	auto W = [&](int v) { return p_xf.xform(m.pos[v]); };
	std::vector<float> U(NI, 0.0f), V(NJ, 0.0f);
	for (int I = 1; I < NI; I++) {
		float sum = 0.0f;
		for (int J = 0; J < NJ; J++) {
			sum += W(grid[I * NJ + J]).distance_to(W(grid[(I - 1) * NJ + J]));
		}
		U[I] = U[I - 1] + sum / NJ;
	}
	for (int J = 1; J < NJ; J++) {
		float sum = 0.0f;
		for (int I = 0; I < NI; I++) {
			sum += W(grid[I * NJ + J]).distance_to(W(grid[I * NJ + J - 1]));
		}
		V[J] = V[J - 1] + sum / NI;
	}
	r_flat.assign(n, std::vector<Vector2>());
	float area = 0.0f;
	float up_way = 0.0f;
	for (int k = 0; k < n; k++) {
		const int i = col_of[k], j = row_of[k], o = off[k];
		std::vector<Vector2> q(4);
		q[o] = Vector2(U[i + 1], V[j]);
		q[(o + 1) % 4] = Vector2(U[i + 1], V[j + 1]);
		q[(o + 2) % 4] = Vector2(U[i], V[j + 1]);
		q[(o + 3) % 4] = Vector2(U[i], V[j]);
		for (int c = 0; c < 4; c++) {
			area += q[c].cross(q[(c + 1) % 4]);
		}
		const Face &F = m.faces[p_faces[k]];
		up_way += W(F.v[(o + 1) % 4]).y - W(F.v[o]).y; // (V's way up the world)
		r_flat[k] = q;
	}
	// unmirrored (the faces' corners round the same way as a plain projection turns them); a wall's V down
	const bool flip_u = area > 0.0f;
	const float total_u = U[NI - 1];
	float vsign = 1.0f, usign = 1.0f;
	if (p_kind == 1 && up_way > 0.0f) {
		vsign = -1.0f;
		usign = -1.0f;
	}
	for (std::vector<Vector2> &q : r_flat) {
		for (Vector2 &p : q) {
			if (flip_u) {
				p.x = total_u - p.x;
			}
			p = Vector2(p.x * usign, p.y * vsign);
		}
	}
	(void)ei;
	return true;
}

// A ribbon in one face: its outline two long sides of as many points each, one along the other (a wall's top along its
// points, a curved beam's), and two short ends. Laid out as a band: each point with the one across from it a rung, U
// along the rungs' middles, V across. Each corner's place in `r_flat` (meters, unmirrored; a wall's V down).
bool lay_ribbon(const Mesh &m, int p_face, const Transform3D &p_xf, int p_kind, std::vector<Vector2> &r_flat) {
	const Face &F = m.faces[p_face];
	const int k2 = F.size();
	if (k2 < 6 || (k2 % 2) != 0) {
		return false;
	}
	const int n = k2 / 2; // (points on each long side)
	std::vector<Vector3> P(k2);
	for (int i = 0; i < k2; i++) {
		P[i] = p_xf.xform(m.pos[F.v[i]]);
	}
	// where the sides split: the start whose rungs (i-th with the one across) are the most alike
	int best = -1;
	float best_score = 1e30f;
	for (int s = 0; s < n; s++) {
		float lo = 1e30f, hi = 0.0f, sum = 0.0f, len_a = 0.0f;
		for (int i = 0; i < n; i++) {
			const float d = P[(s + i) % k2].distance_to(P[(s + k2 - 1 - i) % k2]);
			lo = std::min(lo, d);
			hi = std::max(hi, d);
			sum += d;
			if (i > 0) {
				len_a += P[(s + i) % k2].distance_to(P[(s + i - 1) % k2]);
			}
		}
		const float mean = sum / (float)n;
		if (lo < 1e-5f || hi > lo * 2.5f || len_a < mean * 1.5f) {
			continue; // (rungs not alike, or the sides no longer than across: not a ribbon this way)
		}
		const float score = (hi - lo) / mean;
		if (score < best_score) {
			best_score = score;
			best = s;
		}
	}
	if (best < 0) {
		return false;
	}
	// the rungs: the i-th point of side A and its partner on side B
	std::vector<int> ra(n), rb(n);
	std::vector<Vector3> mid(n);
	for (int i = 0; i < n; i++) {
		ra[i] = (best + i) % k2;
		rb[i] = (best + k2 - 1 - i) % k2;
		mid[i] = (P[ra[i]] + P[rb[i]]) * 0.5f;
	}
	const Vector3 nn = p_xf.basis.inverse().transposed().xform(face_normal(m, F)).normalized();
	std::vector<float> u(n, 0.0f);
	for (int i = 1; i < n; i++) {
		u[i] = u[i - 1] + mid[i].distance_to(mid[i - 1]);
	}
	r_flat.assign(k2, Vector2());
	float up = 0.0f;
	std::vector<Vector3> across(n);
	for (int i = 0; i < n; i++) {
		Vector3 t = mid[std::min(n - 1, i + 1)] - mid[std::max(0, i - 1)];
		t = (t - nn * nn.dot(t)).normalized();
		// (across: the rung itself, turned as t x n - as a plain projection turns, not mirrored)
		const Vector3 tv = t.cross(nn);
		Vector3 rd = P[ra[i]] - P[rb[i]];
		rd = rd.length() > 1e-9f ? rd.normalized() : tv.normalized();
		across[i] = rd.dot(tv) >= 0.0f ? rd : -rd;
		up += across[i].y;
	}
	const float sign = p_kind == 1 && up > 0.0f ? -1.0f : 1.0f; // (a wall: V down it)
	for (int i = 0; i < n; i++) {
		r_flat[ra[i]] = Vector2(u[i], (P[ra[i]] - mid[i]).dot(across[i])) * sign;
		r_flat[rb[i]] = Vector2(u[i], (P[rb[i]] - mid[i]).dot(across[i])) * sign;
	}
	return true;
}

// A planar patch with steps or holes cannot fill one rectangular cell.
// Keep complete rectangles intact even when their internal edges are irregular.
bool split_steps(const Mesh &m, const std::vector<int> &faces, const Basis &basis, const std::vector<Vector3> &wn,
		bool seams, std::vector<int> &parent) {
	if (faces.size() < 2) {
		return false;
	}
	const Vector3 n = wn[faces.front()];
	struct Edge {
		int a, b;
		float length;
	};
	std::unordered_map<uint64_t, int> owner;
	std::vector<Edge> joins;
	Vector3 axis;
	for (int f : faces) {
		if (wn[f].dot(n) < 0.999999f) {
			return false; // curved strips and grids have their own layout
		}
		const Face &F = m.faces[f];
		for (int i = 0; i < F.size(); i++) {
			const int a = F.v[i], b = F.v[(i + 1) % F.size()];
			const uint64_t k = ekey(a, b);
			auto it = owner.emplace(k, f);
			if (!it.second) {
				auto attr = m.edge_attrs.find(k);
				if (!seams || attr == m.edge_attrs.end() || !attr->second.seam) {
					joins.push_back({ it.first->second, f, basis.xform(m.pos[b] - m.pos[a]).length_squared() });
				}
				it.first->second = -1;
			}
		}
	}
	// Only subdivide outlines made of perpendicular runs. Preserve discs and ribbons.
	for (int f : faces) {
		const Face &F = m.faces[f];
		for (int i = 0; i < F.size(); i++) {
			const int a = F.v[i], b = F.v[(i + 1) % F.size()];
			if (owner[ekey(a, b)] < 0) {
				continue;
			}
			const Vector3 d = basis.xform(m.pos[b] - m.pos[a]).normalized();
			if (axis.is_zero_approx()) {
				axis = d;
			}
			const float dot = std::fabs(axis.dot(d));
			if (dot > 0.0001f && dot < 0.999999f) {
				return false;
			}
		}
	}
	const Vector3 across = n.cross(axis);
	const Vector3 origin = m.pos[m.faces[faces.front()].v[0]];
	struct Patch {
		Vector2 lo, hi;
		double area;
		Patch joined(const Patch &other) const {
			return { lo.min(other.lo), hi.max(other.hi), area + other.area };
		}
		bool full() const {
			const Vector2 size = hi - lo;
			return area >= (double)size.x * size.y * 0.99999;
		}
	};
	std::unordered_map<int, Patch> patches;
	for (int f : faces) {
		const Face &F = m.faces[f];
		auto project = [&](int v) {
			const Vector3 d = basis.xform(m.pos[v] - origin);
			return Vector2(axis.dot(d), across.dot(d));
		};
		const Vector2 start = project(F.v[0]);
		Patch patch{ start, start, 0 };
		Vector2 prev;
		for (int v : F.v) {
			const Vector2 q = project(v);
			patch.lo = patch.lo.min(q);
			patch.hi = patch.hi.max(q);
			patch.area += prev.cross(q - start);
			prev = q - start;
		}
		patch.area = std::fabs(patch.area) * 0.5;
		patches.emplace(f, patch);
	}
	Patch all = patches.at(faces.front());
	for (size_t i = 1; i < faces.size(); i++) {
		all = all.joined(patches.at(faces[i]));
	}
	if (all.full()) {
		return false;
	}
	// Compare longest shared sides first, rows first and columns first.
	// Prefer fewer pieces, then less total seam length.
	std::stable_sort(joins.begin(), joins.end(), [](const Edge &a, const Edge &b) { return a.length > b.length; });
	int best_count = (int)faces.size() + 1;
	double best_seam = 0;
	std::vector<int> roots;
	for (int order = 0; order < 3; order++) {
		if (order > 0) {
			std::stable_partition(joins.begin(), joins.end(), [&](const Edge &e) {
				const Patch &a = patches.at(e.a), &b = patches.at(e.b);
				const Vector2 overlap = a.hi.min(b.hi) - a.lo.max(b.lo);
				return (overlap.x > overlap.y) == (order == 1);
			});
		}
		for (int f : faces) {
			parent[f] = f;
		}
		auto groups = patches;
		int count = (int)faces.size();
		bool merged;
		do {
			merged = false;
			for (const Edge &edge : joins) {
				const int a = find_root(parent, edge.a), b = find_root(parent, edge.b);
				if (a == b) {
					continue;
				}
				const Patch both = groups.at(a).joined(groups.at(b));
				if (both.full()) {
					parent[b] = a;
					groups.at(a) = both;
					merged = true;
					count--;
				}
			}
		} while (merged);
		double seam = 0;
		for (const Edge &e : joins) {
			if (find_root(parent, e.a) != find_root(parent, e.b)) {
				seam += std::sqrt(e.length);
			}
		}
		if (count < best_count || (count == best_count && seam < best_seam)) {
			best_count = count;
			best_seam = seam;
			roots.clear();
			for (int f : faces) {
				roots.push_back(find_root(parent, f));
			}
		}
	}
	for (size_t i = 0; i < faces.size(); i++) {
		parent[faces[i]] = roots[i];
	}
	return true;
}

// Axis bits are in texture space, after the optional quarter turn.
enum CellFlip { FLIP_U = 1, FLIP_V = 2, HALF_TURN = FLIP_U | FLIP_V };

int cell_flip(const HotspotRect &cell, uint32_t seed, bool strip, bool run) {
	const uint32_t hash = (seed ^ 0x9E3779B9u) * 2654435761u;
	const bool auto_half = cell.orient != 1 && cell.turn != 1 && !cell.tile && !strip;
	if (cell.half_turn < 0 && !cell.mirror_v) {
		// Keep the exact seeded assignments of existing atlases.
		const bool mirror = cell.mirror && ((seed >> 13) & 1u) && !run;
		const bool half = auto_half && !run && ((hash >> 17) & 1u);
		return (mirror ? FLIP_U : 0) ^ (half ? HALF_TURN : 0);
	}
	// Choose one permitted transform. Two independent reflections could
	// otherwise produce a half turn even when it is explicitly disabled.
	int choices[4] = {};
	int count = 1;
	if (cell.mirror) {
		choices[count++] = FLIP_U;
	}
	if (cell.mirror_v) {
		choices[count++] = FLIP_V;
	}
	if (cell.half_turn == 2 || (cell.half_turn <= 0 && auto_half)) {
		choices[count++] = HALF_TURN;
	}
	return choices[(uint64_t(hash) * count) >> 32];
}

// Match the ends of tiling pieces after their rotations are known.
// Keep the scale and only change orientation when the cell permits it.
struct Tile {
	int axis = 0;
	float center = 0;
	bool mirror = false;
	bool rotate = false;
	bool upright = false;
	int initial = 0;
	bool mirror_v = false;
	int half_turn = 0;

	bool legacy() const { return half_turn < 0 && !mirror_v; }

	bool allows(int sign, bool flip) const {
		if (legacy()) {
			return !flip || sign > 0 || rotate;
		}
		// Check the resulting orientation, including earlier joins in the chain.
		const int along = axis == 1 ? FLIP_U : FLIP_V;
		const int final_flip = initial ^ (sign < 0 ? along : 0) ^ (flip ? HALF_TURN ^ along : 0);
		switch (final_flip) {
			case FLIP_U: return mirror;
			case FLIP_V: return mirror_v;
			case HALF_TURN: return half_turn == 2 || (half_turn <= 0 && rotate && !upright);
			default: return true;
		}
	}
};

void stitch_tiles(Mesh &m, const std::vector<Piece> &pieces, const std::vector<Tile> &tiles, bool seams) {
	struct End {
		int piece;
		Vector2 a, b;
		float interior;
	};
	struct Link {
		int to;
		float shift;
		int sign;
		bool flip;
	};
	std::unordered_map<uint64_t, End> ends;
	std::vector<std::vector<Link>> links(pieces.size());
	const float eps = 1e-5f;
	for (int i = 0; i < (int)pieces.size(); i++) {
		if (!tiles[i].axis) {
			continue;
		}
		const Tile &tile = tiles[i];
		const int axis = tile.axis - 1;
		for (int f : pieces[i].faces) {
			const Face &face = m.faces[f];
			float center = 0;
			for (int k = 0; k < face.size(); k++) {
				center += face.uv[k][axis];
			}
			center /= face.size();
			for (int k = 0; k < face.size(); k++) {
				const int j = (k + 1) % face.size();
				Vector2 a = face.uv[k], b = face.uv[j];
				if (std::fabs(a[axis] - b[axis]) > eps || std::fabs(a[1 - axis] - b[1 - axis]) <= eps) {
					continue;
				}
				const uint64_t key = ekey(face.v[k], face.v[j]);
				auto attr = m.edge_attrs.find(key);
				if (seams && attr != m.edge_attrs.end() && attr->second.seam) {
					continue;
				}
				if (face.v[k] > face.v[j]) {
					std::swap(a, b);
				}
				const float inside = center - a[axis];
				auto entry = ends.emplace(key, End{ i, a, b, inside });
				if (entry.second) {
					continue;
				}
				const End &other = entry.first->second;
				const int t = other.piece;
				const Face &prev = m.faces[pieces[t].faces.front()];
				if (t == i || tiles[t].axis != tile.axis || std::fabs(inside) <= eps || std::fabs(other.interior) <= eps ||
						face.material != prev.material || face.hs_atlas != prev.hs_atlas || face.hs_cell != prev.hs_cell) {
					continue;
				}
				const int fixed = 1 - axis;
				const bool flip = std::fabs(a[fixed] - other.a[fixed]) > eps || std::fabs(b[fixed] - other.b[fixed]) > eps;
				if (flip && (std::fabs(a[fixed] + other.a[fixed] - 2 * tile.center) > eps ||
						std::fabs(b[fixed] + other.b[fixed] - 2 * tile.center) > eps)) {
					continue;
				}
				const bool reverse = inside * other.interior > 0;
				// Flipping both axes is a half turn. A single flip mirrors the artwork.
				if (tile.legacy() && ((tile.upright && (axis == 0 ? flip : reverse)) ||
						(flip != reverse ? !tile.mirror : flip && !tile.rotate))) {
					continue;
				}
				const int sign = reverse ? -1 : 1;
				const float shift = a[axis] - sign * other.a[axis];
				links[i].push_back({ t, shift, sign, flip });
				links[t].push_back({ i, -sign * shift, sign, flip });
			}
		}
	}
	std::vector<char> visited(pieces.size());
	std::vector<float> offset(pieces.size());
	std::vector<int> sign(pieces.size(), 1);
	std::vector<char> flip(pieces.size());
	for (int start = 0; start < (int)pieces.size(); start++) {
		if (visited[start] || links[start].empty()) {
			continue;
		}
		// Prefer existing joins to keep a closed loop's original seam.
		std::vector<int> queue{ start };
		std::vector<std::pair<int, Link>> pending;
		visited[start] = true;
		size_t j = 0;
		auto join = [&](int from, const Link &link) {
			if (!visited[link.to]) {
				const bool next_flip = bool(flip[from]) != link.flip;
				const int next_sign = sign[from] * link.sign;
				if (!tiles[link.to].allows(next_sign, next_flip)) {
					return;
				}
				visited[link.to] = true;
				offset[link.to] = offset[from] + sign[from] * link.shift;
				sign[link.to] = next_sign;
				flip[link.to] = next_flip;
				queue.push_back(link.to);
			}
		};
		do {
			while (j < queue.size()) {
				const int from = queue[j++];
				for (const Link &link : links[from]) {
					if (link.sign == 1 && !link.flip && std::fabs(link.shift) <= eps) {
						join(from, link);
					} else if (!visited[link.to]) {
						pending.emplace_back(from, link);
					}
				}
			}
			if (pending.empty()) {
				break;
			}
			join(pending.back().first, pending.back().second);
			pending.pop_back();
		} while (true);
		for (int i : queue) {
			if (sign[i] == 1 && !flip[i] && std::fabs(offset[i]) <= eps) {
				continue;
			}
			for (int f : pieces[i].faces) {
				for (Vector2 &uv : m.faces[f].uv) {
					const int axis = tiles[i].axis - 1;
					uv[axis] = sign[i] * uv[axis] + offset[i];
					if (flip[i]) {
						uv[1 - axis] = 2 * tiles[i].center - uv[1 - axis];
					}
				}
			}
		}
	}
}

// (a cell that may lie a quarter turned: its own setting, else not an upwards one; not a repeating one)
bool R_may_turn_any(const std::vector<HotspotRect> &p_rects, int p_c, const HotspotOptions &o) {
	if (p_c < 0 || p_c >= (int)p_rects.size()) {
		return false;
	}
	const HotspotRect &R = p_rects[p_c];
	return R.tile == 0 && (R.turn == 2 || (R.turn == 0 && o.turn && R.orient != 1));
}

} // namespace

int apply_hotspots(Mesh &m, const std::vector<int> &p_faces, const std::function<const std::vector<HotspotRect> *(int)> &p_rects_of,
		const HotspotOptions &o, const Transform3D &p_xf) {
	std::vector<int> faces;
	for (int f : p_faces) {
		if (f >= 0 && f < (int)m.faces.size() && m.faces[f].size() >= 3 && !(o.skip_fixed && m.faces[f].hs_fixed)) {
			faces.push_back(f);
		}
	}
	if (faces.empty()) {
		return 0;
	}
	const bool atlases = !o.atlas_slots.empty();
	const Basis nb = p_xf.basis.inverse().transposed();
	std::vector<Vector3> wn(m.faces.size()); // (world normals)
	for (int f : faces) {
		wn[f] = nb.xform(face_normal(m, m.faces[f])).normalized();
	}
	// the object's middle (in the world): which way is out for a wall without a role
	Vector3 mid;
	{
		Vector3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
		for (const Vector3 &p : m.pos) {
			const Vector3 w = p_xf.xform(p);
			mn = mn.min(w);
			mx = mx.max(w);
		}
		mid = (mn + mx) * 0.5f;
	}
	// the pieces: faces joined over an edge (not a seam), of one material (one atlas held), bent less than the angle
	std::vector<int> parent(m.faces.size());
	std::iota(parent.begin(), parent.end(), 0);
	if (o.islands) {
		const float cos_lim = std::cos(o.angle * 3.14159265f / 180.0f);
		std::unordered_map<uint64_t, int> first;
		for (int f : faces) {
			const Face &F = m.faces[f];
			for (int i = 0; i < F.size(); i++) {
				const uint64_t k = ekey(F.v[i], F.v[(i + 1) % F.size()]);
				if (o.seams) {
					auto ea = m.edge_attrs.find(k);
					if (ea != m.edge_attrs.end() && ea->second.seam) {
						continue;
					}
				}
				auto it = first.find(k);
				if (it == first.end()) {
					first[k] = f;
				} else {
					const int g = it->second;
					const bool same = atlases ? m.faces[g].hs_lock == F.hs_lock && m.faces[g].role == F.role : m.faces[g].material == F.material;
					if (same && wn[g].dot(wn[f]) >= cos_lim) {
						parent[find_root(parent, f)] = find_root(parent, g);
					}
				}
			}
		}
	}
	std::unordered_map<int, std::vector<int>> by_root;
	for (int f : faces) {
		by_root[find_root(parent, f)].push_back(f);
	}
	bool split = false;
	for (auto &kv : by_root) {
		std::sort(kv.second.begin(), kv.second.end());
		split |= split_steps(m, kv.second, p_xf.basis, wn, o.seams, parent);
	}
	if (split) {
		by_root.clear();
		for (int f : faces) {
			by_root[find_root(parent, f)].push_back(f);
		}
	}
	const float vertical = std::cos(o.floor_angle * 3.14159265f / 180.0f);
	auto kind_of = [&](float y) {
		return std::fabs(y) < 1e-7f || std::fabs(y) + 1e-7f < vertical ? 1 : (y > 0 ? 2 : 3);
	};
	HotspotStarts new_starts;
	std::vector<Piece> pieces;
	std::vector<std::vector<int>> pending;
	for (auto &kv : by_root) {
		pending.push_back(std::move(kv.second));
	}
	for (size_t next = 0; next < pending.size(); next++) {
		Piece P;
		P.faces = std::move(pending[next]);
		if (split) {
			std::sort(P.faces.begin(), P.faces.end());
		}
		// (the same piece the same look however it was found: seeded by its first face and the object's seed)
		P.seed = (uint32_t)P.faces[0] * 2654435761u + o.seed * 40503u;
		P.lock = atlases ? m.faces[P.faces[0]].hs_lock : -1;
		// its plane: the area-weighted normal, world up for the walls, the longest outer edge for floors
		Vector3 n;
		Vector3 c;
		int roles[4] = { 0, 0, 0, 0 };
		for (int f : P.faces) {
			n += nb.xform(face_normal_raw(m, m.faces[f]));
			c += p_xf.xform(face_center(m, m.faces[f]));
			const int r = m.faces[f].role;
			roles[r == ROLE_OUTER ? 1 : r == ROLE_INNER ? 2 : r == ROLE_OPENING ? 3 : 0]++;
		}
		c /= (float)P.faces.size();
		float area = 0.0f;
		float kinds[4] = { 0, 0, 0, 0 };
		for (int f : P.faces) {
			const Vector3 fn = nb.xform(face_normal_raw(m, m.faces[f]));
			area += fn.length();
			const Vector3 un = fn.length() > 1e-12f ? fn.normalized() : Vector3(0, 1, 0);
			kinds[kind_of(un.y)] += fn.length();
		}
		const float flatness = area > 1e-12f ? n.length() / area : 1.0f;
		const bool bent = n.length() < area * 0.5f; // (a ring of faces: its normals cancel out)
		n = n.length() > 1e-9f ? n.normalized() : Vector3(0, 1, 0);
		P.kind = kind_of(n.y);
		if (bent) {
			P.kind = kinds[1] >= kinds[2] && kinds[1] >= kinds[3] ? 1 : kinds[2] >= kinds[3] ? 2 : 3; // (most of its faces')
		}
		// which side: the faces' roles; a wall without one: out of the object's middle or into it
		for (int s = 1; s <= 3; s++) {
			if (roles[s] > roles[P.side] && roles[s] * 2 >= (int)P.faces.size()) {
				P.side = s;
			}
		}
		if (P.side == 0 && P.kind == 1) {
			const Vector3 hn(n.x, 0, n.z), away(c.x - mid.x, 0, c.z - mid.z);
			if (hn.length() > 1e-4f && away.length() > 1e-4f) {
				P.side = hn.dot(away) > 0.0f ? 1 : 2;
			}
		}
		Vector3 v_ax;
		if (P.kind == 1) {
			v_ax = Vector3(0, 1, 0) - n * n.y;
		} else {
			std::unordered_map<uint64_t, int> cnt;
			for (int f : P.faces) {
				const Face &F = m.faces[f];
				for (int i = 0; i < F.size(); i++) {
					cnt[ekey(F.v[i], F.v[(i + 1) % F.size()])]++;
				}
			}
			float best = -1.0f;
			for (int f : P.faces) {
				const Face &F = m.faces[f];
				for (int i = 0; i < F.size(); i++) {
					const int a = F.v[i], b = F.v[(i + 1) % F.size()];
					if (cnt[ekey(a, b)] != 1) {
						continue;
					}
					const Vector3 e = p_xf.basis.xform(m.pos[b] - m.pos[a]);
					if (e.length() > best) {
						best = e.length();
						v_ax = e.cross(n); // (across the longest edge: the rectangle's length along it)
					}
				}
			}
		}
		P.v_ax = v_ax.length() > 1e-6f ? v_ax.normalized() : (std::fabs(n.x) < 0.9f ? Vector3(1, 0, 0) : Vector3(0, 0, 1)).cross(n).normalized();
		P.u_ax = P.v_ax.cross(n).normalized();
		Vector2 mn(1e30f, 1e30f), mx(-1e30f, -1e30f);
		for (int f : P.faces) {
			for (int v : m.faces[f].v) {
				const Vector3 w = p_xf.xform(m.pos[v]);
				const Vector2 q(P.u_ax.dot(w), -P.v_ax.dot(w)); // (V down the texture as it goes down the wall)
				mn = Vector2(std::min(mn.x, q.x), std::min(mn.y, q.y));
				mx = Vector2(std::max(mx.x, q.x), std::max(mx.y, q.y));
			}
		}
		P.mn = mn;
		P.w = mx.x - mn.x;
		P.h = mx.y - mn.y;
		bool open = false;
		{
			// round: its outline's points (on one edge of the piece only) all on the oval in its rectangle
			std::unordered_map<uint64_t, int> cnt;
			for (int f : P.faces) {
				const Face &F = m.faces[f];
				for (int i = 0; i < F.size(); i++) {
					cnt[ekey(F.v[i], F.v[(i + 1) % F.size()])]++;
				}
			}
			std::unordered_map<int, char> outline;
			for (int f : P.faces) {
				const Face &F = m.faces[f];
				for (int i = 0; i < F.size(); i++) {
					if (cnt[ekey(F.v[i], F.v[(i + 1) % F.size()])] == 1) {
						outline[F.v[i]] = 1;
					}
				}
			}
			open = !outline.empty();
			bool round = outline.size() >= 8 && P.w > 1e-5f && P.h > 1e-5f;
			const Vector2 cen = mn + Vector2(P.w, P.h) * 0.5f;
			for (const auto &kv : outline) {
				if (!round) {
					break;
				}
				const Vector3 w = p_xf.xform(m.pos[kv.first]);
				const Vector2 q((P.u_ax.dot(w) - cen.x) / (P.w * 0.5f), (-P.v_ax.dot(w) - cen.y) / (P.h * 0.5f));
				round = std::fabs(q.length() - 1.0f) < 0.08f;
			}
			P.round = round;
		}
		if (!open && P.faces.size() > 1) {
			split_chart(m, P.faces, wn, o.seams, parent, pending);
			continue;
		}
		if (P.faces.size() >= 2 && lay_band(m, P.faces, p_xf, P.kind, P.flat)) {
			// a band (faces one after another): laid out along it, each face a straight piece of it
			Vector2 fmn(1e30f, 1e30f), fmx(-1e30f, -1e30f);
			for (const std::vector<Vector2> &fl : P.flat) {
				for (const Vector2 &q : fl) {
					fmn = fmn.min(q);
					fmx = fmx.max(q);
				}
			}
			P.strip = true;
			P.round = false;
			P.mn = fmn;
			P.w = fmx.x - fmn.x;
			P.h = fmx.y - fmn.y;
		}
		if (!P.strip && !P.round && flatness < 0.995f && P.faces.size() >= 4 && lay_grid(m, P.faces, p_xf, P.kind, P.flat)) {
			// a grid of quads (a tube of many rows, a bent wall of many rows): laid out on it, round a tube once
			Vector2 fmn(1e30f, 1e30f), fmx(-1e30f, -1e30f);
			for (const std::vector<Vector2> &fl : P.flat) {
				for (const Vector2 &q : fl) {
					fmn = fmn.min(q);
					fmx = fmx.max(q);
				}
			}
			P.strip = true;
			P.round = false;
			P.mn = fmn;
			P.w = fmx.x - fmn.x;
			P.h = fmx.y - fmn.y;
		}
		if (P.faces.size() == 1 && !P.round) {
			// one face a ribbon (two long sides one along the other): laid out along it the same way
			std::vector<Vector2> fl;
			if (lay_ribbon(m, P.faces[0], p_xf, P.kind, fl)) {
				Vector2 fmn(1e30f, 1e30f), fmx(-1e30f, -1e30f);
				for (const Vector2 &q : fl) {
					fmn = fmn.min(q);
					fmx = fmx.max(q);
				}
				P.flat = { fl };
				P.strip = true;
				P.mn = fmn;
				P.w = fmx.x - fmn.x;
				P.h = fmx.y - fmn.y;
			}
		}
		if (!P.strip && !P.round && flatness >= 0.99999f) {
			// bent round a middle: its outline's points on two circles with one middle (a ring's piece, a curved floor,
			// one face or many), at least a little of the arc: laid out round it, U along the arc, V across
			std::unordered_map<uint64_t, int> cnt;
			for (int f : P.faces) {
				const Face &F = m.faces[f];
				for (int i = 0; i < F.size(); i++) {
					cnt[ekey(F.v[i], F.v[(i + 1) % F.size()])]++;
				}
			}
			// the outline in its order (each boundary side once, as the faces go round)
			std::unordered_map<int, int> next_v;
			for (int f : P.faces) {
				const Face &F = m.faces[f];
				for (int i = 0; i < F.size(); i++) {
					if (cnt[ekey(F.v[i], F.v[(i + 1) % F.size()])] == 1) {
						next_v[F.v[i]] = F.v[(i + 1) % F.size()];
					}
				}
			}
			std::vector<Vector2> q;
			if (!next_v.empty()) {
				const int start = next_v.begin()->first;
				int v = start;
				for (size_t guard = 0; guard <= next_v.size(); guard++) {
					const Vector3 w = p_xf.xform(m.pos[v]);
					q.push_back(Vector2(P.u_ax.dot(w), -P.v_ax.dot(w)));
					auto it = next_v.find(v);
					if (it == next_v.end() || it->second == start) {
						break;
					}
					v = it->second;
				}
				if (q.size() != next_v.size()) {
					q.clear(); // (more than one loop round it: a hole in it - not this)
				}
			}
			// the middle: where the circles through each three points after another meet (the arcs' all the same one)
			std::vector<float> cxs, cys;
			for (size_t i = 0; q.size() >= 6 && i < q.size(); i++) {
				const Vector2 a = q[i], b = q[(i + 1) % q.size()], d = q[(i + 2) % q.size()];
				const float den = 2.0f * (a.x * (b.y - d.y) + b.x * (d.y - a.y) + d.x * (a.y - b.y));
				if (std::fabs(den) < 1e-6f * std::max(1e-6f, (b - a).length() * (d - b).length())) {
					continue; // (on a straight side)
				}
				const float a2 = a.length_squared(), b2 = b.length_squared(), d2 = d.length_squared();
				cxs.push_back((a2 * (b.y - d.y) + b2 * (d.y - a.y) + d2 * (a.y - b.y)) / den);
				cys.push_back((a2 * (d.x - b.x) + b2 * (a.x - d.x) + d2 * (b.x - a.x)) / den);
			}
			if (cxs.size() >= 4) {
				std::nth_element(cxs.begin(), cxs.begin() + cxs.size() / 2, cxs.end());
				std::nth_element(cys.begin(), cys.begin() + cys.size() / 2, cys.end());
				const Vector2 c(cxs[cxs.size() / 2], cys[cys.size() / 2]);
				float r2 = 0.0f, r1 = 1e30f;
				for (const Vector2 &p : q) {
					r2 = std::max(r2, p.distance_to(c));
					r1 = std::min(r1, p.distance_to(c));
				}
				const float tol = 0.02f * r2 + 1e-4f;
				bool on = r2 - r1 > 3.0f * tol && r1 > 0.05f * r2 && r2 < 1e4f;
				for (const Vector2 &p : q) {
					const float d = p.distance_to(c);
					on = on && (std::fabs(d - r1) < tol || std::fabs(d - r2) < tol);
				}
				// (how far round: angles from the piece's middle's)
				Vector2 mid;
				for (const Vector2 &p : q) {
					mid += p / (float)q.size();
				}
				const float a0 = (mid - c).angle();
				auto ang = [&](const Vector2 &p) {
					float t = (p - c).angle() - a0;
					while (t > 3.14159265f) {
						t -= 2.0f * 3.14159265f;
					}
					while (t <= -3.14159265f) {
						t += 2.0f * 3.14159265f;
					}
					return t;
				};
				float tmin = 1e30f, tmax = -1e30f;
				for (const Vector2 &p : q) {
					tmin = std::min(tmin, ang(p));
					tmax = std::max(tmax, ang(p));
				}
				on = on && tmax - tmin > 0.3f && tmax - tmin < 2.0f * 3.14159265f - 0.2f;
				if (on) {
					// U along the arc (at the middle radius; turned the way that keeps it unmirrored), V out from the middle
					const float rm = (r1 + r2) * 0.5f;
					P.flat.clear();
					Vector2 fmn(1e30f, 1e30f), fmx(-1e30f, -1e30f);
					for (int f : P.faces) {
						std::vector<Vector2> fl;
						for (int v : m.faces[f].v) {
							const Vector3 w = p_xf.xform(m.pos[v]);
							const Vector2 p(P.u_ax.dot(w), -P.v_ax.dot(w));
							const Vector2 r(-ang(p) * rm, p.distance_to(c) - r1);
							fl.push_back(r);
							fmn = fmn.min(r);
							fmx = fmx.max(r);
						}
						P.flat.push_back(fl);
					}
					P.strip = true;
					P.mn = fmn;
					P.w = fmx.x - fmn.x;
					P.h = fmx.y - fmn.y;
				}
			}
		}
		if (P.strip && !valid_chart(m, P, p_xf)) {
			// A concave cutout can resemble a ribbon. Try the surface itself.
			P.flat.clear();
			P.strip = false;
			P.mn = mn;
			P.w = mx.x - mn.x;
			P.h = mx.y - mn.y;
		}
		if (!P.strip) {
			if (!P.round && flatness < 0.99999f) {
				lay_conformal(m, P, p_xf.basis, o.starts, new_starts);
			}
			if (!valid_chart(m, P, p_xf)) {
				if (P.faces.size() > 1) {
					split_chart(m, P.faces, wn, o.seams, parent, pending);
				}
				continue; // leave a degenerate source face unchanged
			}
		}
		pieces.push_back(std::move(P));
	}
	if (o.starts) {
		*o.starts = std::move(new_starts);
	}
	// sizes: in meters (the texture's size in the world), or each piece against the largest one and each rectangle
	// against the largest rectangle (the same look at any scale)
	float largest_piece = 1e-6f;
	for (const Piece &P : pieces) {
		largest_piece = std::max(largest_piece, std::sqrt(std::max(0.0f, P.w * P.h)));
	}
	// Around the corners (Combine Faces): walls of one height side by side (one's right side the next one's left, an
	// upright edge between them) one run; a strip repeating along the run picked for the run's whole length goes on round
	// the corners, each piece from where the one before it ended.
	std::vector<int> run_of(pieces.size(), -1);
	std::vector<float> run_at(pieces.size(), 0.0f); // (meters along the run where the piece starts)
	std::vector<std::vector<int>> runs;
	if (o.islands && pieces.size() > 1) {
		std::vector<int> piece_of(m.faces.size(), -1);
		for (int i = 0; i < (int)pieces.size(); i++) {
			for (int f : pieces[i].faces) {
				piece_of[f] = i;
			}
		}
		std::vector<int> right(pieces.size(), -1), left(pieces.size(), -1);
		std::unordered_map<uint64_t, int> seen;
		const Vector3 up(0, 1, 0);
		for (int i = 0; i < (int)pieces.size(); i++) {
			for (int f : pieces[i].faces) {
				const Face &F = m.faces[f];
				for (int k = 0; k < F.size(); k++) {
					const int a = F.v[k], b = F.v[(k + 1) % F.size()];
					const uint64_t key = ekey(a, b);
					auto attr = m.edge_attrs.find(key);
					if (o.seams && attr != m.edge_attrs.end() && attr->second.seam) {
						continue;
					}
					auto it = seen.find(key);
					if (it == seen.end()) {
						seen[key] = i;
						continue;
					}
					const int j = it->second;
					if (j == i || pieces[i].kind != 1 || pieces[j].kind != 1) {
						continue;
					}
					const Piece &A = pieces[i], &B = pieces[j];
					const Face &G = m.faces[B.faces[0]];
					const bool same = atlases ? F.hs_lock == G.hs_lock && A.side == B.side : F.material == G.material; // (a box's walls: roles of their own)
					if (!same || std::fabs(A.mn.y - B.mn.y) > 0.01f || std::fabs(A.h - B.h) > 0.01f) {
						continue;
					}
					const Vector3 wa = p_xf.xform(m.pos[a]), wb = p_xf.xform(m.pos[b]);
					if ((wb - wa).length() < 1e-5f || std::fabs((wb - wa).normalized().dot(up)) < 0.95f) {
						continue; // (only an upright edge: the corner of two walls)
					}
					const Vector3 mid = (wa + wb) * 0.5f;
					const float ua = A.u_ax.dot(mid), ub = B.u_ax.dot(mid);
					const bool a_right = std::fabs(ua - (A.mn.x + A.w)) < 1e-3f, a_left = std::fabs(ua - A.mn.x) < 1e-3f;
					const bool b_right = std::fabs(ub - (B.mn.x + B.w)) < 1e-3f, b_left = std::fabs(ub - B.mn.x) < 1e-3f;
					if (a_right && b_left && right[i] < 0 && left[j] < 0) {
						right[i] = j;
						left[j] = i;
					} else if (b_right && a_left && right[j] < 0 && left[i] < 0) {
						right[j] = i;
						left[i] = j;
					}
				}
			}
		}
		std::vector<char> used(pieces.size(), 0);
		auto follow = [&](int p_start) {
			std::vector<int> r;
			for (int i = p_start; i >= 0 && !used[i]; i = right[i]) {
				used[i] = 1;
				r.push_back(i);
			}
			if (r.size() >= 2) {
				runs.push_back(r);
			}
		};
		for (int i = 0; i < (int)pieces.size(); i++) {
			if (left[i] < 0 && right[i] >= 0) {
				follow(i); // (from a run's start)
			}
		}
		for (int i = 0; i < (int)pieces.size(); i++) {
			if (!used[i] && right[i] >= 0) {
				follow(i); // (round and back: a ring of walls)
			}
		}
		for (int r = 0; r < (int)runs.size(); r++) {
			float at = 0.0f;
			for (int i : runs[r]) {
				run_of[i] = r;
				run_at[i] = at;
				at += pieces[i].w;
			}
		}
	}
	std::vector<int> run_cell(runs.size(), -2); // (-2: not picked yet; -1: none goes round, each piece its own)
	std::vector<Tile> tiles(pieces.size());
	int done = 0;
	for (int pi = 0; pi < (int)pieces.size(); pi++) {
		Piece &P = pieces[pi];
		const std::vector<HotspotRect> *rects = p_rects_of(m.faces[P.faces[0]].material);
		if (!rects || rects->empty()) {
			continue;
		}
		// each rectangle's size: in meters (its atlas', or the texture size given), or against the largest one
		const float asp = std::max(1e-4f, o.aspect);
		std::vector<Vector2> sizes(rects->size());
		float largest_cell = 1e-6f;
		for (size_t i = 0; i < rects->size(); i++) {
			const HotspotRect &R = (*rects)[i];
			sizes[i] = R.meters.x > 0.0f ? R.meters : Vector2(R.r.size.x * std::max(1e-4f, o.texture_size), R.r.size.y * std::max(1e-4f, o.texture_size) / asp);
			largest_cell = std::max(largest_cell, std::sqrt(sizes[i].x * sizes[i].y));
		}
		float pw = P.w, ph = P.h;
		if (o.world_size) {
			pw *= P.density_scale;
			ph *= P.density_scale;
		} else {
			for (Vector2 &q : sizes) {
				q /= largest_cell;
			}
			pw /= largest_piece;
			ph /= largest_piece;
		}
		bool turned = false;
		int c = -1;
		if (o.force_cell >= 0 && o.force_cell < (int)rects->size()) {
			c = o.force_cell;
			// (chosen by hand: turned when that fits its shape better, an upright one never)
			const HotspotRect &R = (*rects)[c];
			const bool may_turn = may_rotate(R, o);
			if (may_turn && R.tile) {
				turned = !nearly_square(pw, ph) && turn_strip(R.tile, pw, ph);
			} else if (may_turn) {
				const float cr = sizes[c].x / std::max(1e-6f, sizes[c].y);
				const float a0 = std::fabs(std::log((pw / std::max(1e-6f, ph)) / cr));
				const float a1 = std::fabs(std::log((ph / std::max(1e-6f, pw)) / cr));
				turned = a1 < a0;
			}
		} else {
			c = pick(*rects, pw, ph, P.kind, P.side, P.lock, std::max(P.w, P.h), o, sizes, P.seed, turned, P.round, P.strip && P.w >= P.h);
			if (!P.strip && R_may_turn_any(*rects, c, o) && nearly_square(P.w, P.h)) {
				turned = ((((P.seed ^ 0x85EBCA6Bu) * 2246822519u) >> 19) & 1u) != 0; // (near square: either way, by chance)
			}
		}
		// a run round corners: the cell picked for its whole length (by its first piece), when that is a strip repeating
		// along it
		const int run = run_of[pi];
		float run_from = -1.0f;
		if (run >= 0) {
			if (run_cell[run] == -2) {
				const Piece &P0 = pieces[runs[run][0]];
				float total = 0.0f;
				double area = 0;
				for (int i : runs[run]) {
					const Piece &part = pieces[i];
					total += part.w;
					area += part.w * part.h * part.density_scale * part.density_scale;
				}
				const float scale = o.world_size ? std::sqrt(area / (total * P0.h)) : 1.0f / largest_piece;
				bool t_run = false;
				int rc = o.force_cell >= 0 && o.force_cell < (int)rects->size() ? o.force_cell :
						pick(*rects, total * scale, P0.h * scale, P0.kind, P0.side, P0.lock, std::max(total, P0.h), o, sizes, P0.seed, t_run, false);
				if (rc >= 0 && (*rects)[rc].tile) {
					const HotspotRect &cell = (*rects)[rc];
					if (nearly_square(total, P0.h)) {
						// No dominant axis. Prefer continuity around the corners.
						t_run = may_rotate(cell, o) && cell.tile == 2;
					} else if (o.force_cell >= 0) {
						t_run = may_rotate(cell, o) && turn_strip(cell.tile, total, P0.h);
					}
					run_cell[run] = cell.tile == (t_run ? 2 : 1) ? rc : -1;
				} else {
					run_cell[run] = -1;
				}
			}
			if (run_cell[run] >= 0) {
				c = run_cell[run];
				turned = (*rects)[c].tile == 2;
				run_from = run_at[pi];
			}
		}
		if (c < 0) {
			continue;
		}
		const HotspotRect &R = (*rects)[c];
		const uint32_t seed = run_from >= 0 ? pieces[runs[run][0]].seed : P.seed;
		const int flip = cell_flip(R, seed, P.strip, run_from >= 0);
		if (R.tile == 1 || R.tile == 2) {
			tiles[pi] = { R.tile, R.r.get_center()[2 - R.tile], R.mirror,
				may_rotate(R, o), R.orient == 1, flip, R.mirror_v, R.half_turn };
		}
		// (kept off the cell's edges by its padding)
		Rect2 rr = R.r;
		const Vector2 pad = R.padding.min(rr.size * 0.45f);
		rr.position += pad;
		rr.size -= pad * 2.0f;
		// UV units per pixel differ between axes on a rectangular image or
		// with non-uniform material UV scale. Sizes include the image aspect.
		const float uv_ratio = R.tile && sizes[c].x > 0 && sizes[c].y > 0 && R.r.size.x > 0 && R.r.size.y > 0 ?
				(R.r.size.x / R.r.size.y) * (sizes[c].y / sizes[c].x) : 1.0f;
		const float w = P.w, h = P.h;
		for (int fk = 0; fk < (int)P.faces.size(); fk++) {
			const int f = P.faces[fk];
			Face &F = m.faces[f];
			F.ensure_attrs();
			for (int i = 0; i < F.size(); i++) {
				const Vector3 wp = p_xf.xform(m.pos[F.v[i]]);
				// (a strip: where it was laid out along itself; else projected on the piece's plane)
				const Vector2 at = !P.flat.empty() ? P.flat[fk][i] : Vector2(P.u_ax.dot(wp), -P.v_ax.dot(wp));
				Vector2 s((at.x - P.mn.x) / std::max(1e-6f, w), (at.y - P.mn.y) / std::max(1e-6f, h));
				float lu = w, lv = h; // (meters along the rectangle's U / V)
				if (turned) {
					s = Vector2(s.y, 1.0f - s.x);
					std::swap(lu, lv);
				}
				if (flip & FLIP_U) {
					s.x = 1.0f - s.x;
				}
				if (flip & FLIP_V) {
					s.y = 1.0f - s.y;
				}
				Vector2 uv = rr.position + s * rr.size;
				if (R.tile == 1) {
					// repeats along U: the height fills the strip, the length goes on at the same scale
					const float k = rr.size.y * uv_ratio / std::max(1e-6f, lv);
					const float offset = run_from < 0 ? 0 : (flip & FLIP_U) ? -run_from - lu : run_from;
					uv.x = rr.position.x + (s.x * lu + offset) * k; // (in a run: from where the last piece ended)
				} else if (R.tile == 2) {
					const float k = rr.size.x / (uv_ratio * std::max(1e-6f, lu));
					// A quarter turn maps increasing wall distance to decreasing V.
					const float offset = run_from < 0 ? 0 : (flip & FLIP_V) ? run_from : -run_from - lv;
					uv.y = rr.position.y + (s.y * lv + offset) * k;
				}
				F.uv[i] = uv;
			}
			F.manual_uv = true;
			F.hs_cell = atlases ? R.local : c;
			F.hs_atlas = atlases ? R.atlas : 0;
			if (atlases && R.atlas >= 0 && R.atlas < (int)o.atlas_slots.size() && o.atlas_slots[R.atlas] >= 0) {
				F.material = o.atlas_slots[R.atlas];
			}
			if (o.force_cell >= 0) {
				F.hs_fixed = true;
			}
			done++;
		}
	}
	if (o.islands && std::count_if(tiles.begin(), tiles.end(), [](const Tile &tile) { return tile.axis != 0; }) > 1) {
		stitch_tiles(m, pieces, tiles, o.seams);
	}
	return done;
}

} // namespace hewn
