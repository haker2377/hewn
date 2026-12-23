// Mesh booleans with a BSP tree (after csg.js by Evan Wallace), followed by a cleanup that welds the
// fragments, removes T-junctions and merges coplanar pieces of the same source face back into n-gons.
#include <numeric>
#include "hw_core.h"

#include <memory>

namespace hewn {
namespace csg {

namespace {

const float EPS = 1e-5f;

// Work budget: nearly coplanar input can make the BSP fragment explosively; give up instead of hanging.
const size_t WORK_LIMIT = 4000000;
thread_local size_t g_work = 0;
inline bool over_budget() {
	return g_work > WORK_LIMIT;
}

struct V {
	Vector3 p;
	Vector2 uv;
	Color c;
	Vector2 uv2;
	V lerp(const V &o, float t) const { return V{ p.lerp(o.p, t), uv.lerp(o.uv, t), c.lerp(o.c, t), uv2.lerp(o.uv2, t) }; }
};

struct Plane {
	Vector3 n;
	float w = 0.0f;
	void flip() {
		n = -n;
		w = -w;
	}
};

struct Poly {
	std::vector<V> v;
	Plane plane;
	int src = 0;
	void flip() {
		std::reverse(v.begin(), v.end());
		plane.flip();
	}
};

bool make_plane(const std::vector<V> &v, Plane &out) {
	std::vector<Vector3> pts;
	for (const V &x : v) {
		pts.push_back(x.p);
	}
	const Vector3 n = newell(pts);
	const float l = n.length();
	if (l < 1e-12f) {
		return false;
	}
	out.n = n / l;
	out.w = out.n.dot(v[0].p);
	return true;
}

enum {
	COPLANAR = 0,
	FRONT = 1,
	BACK = 2,
	SPANNING = 3,
};

void split_poly(const Plane &pl, const Poly &poly, std::vector<Poly> &cofront, std::vector<Poly> &coback, std::vector<Poly> &front, std::vector<Poly> &back) {
	g_work++;
	int ptype = 0;
	std::vector<int> types(poly.v.size());
	for (size_t i = 0; i < poly.v.size(); i++) {
		const float t = pl.n.dot(poly.v[i].p) - pl.w;
		const int type = t < -EPS ? BACK : (t > EPS ? FRONT : COPLANAR);
		ptype |= type;
		types[i] = type;
	}
	switch (ptype) {
		case COPLANAR:
			(pl.n.dot(poly.plane.n) > 0 ? cofront : coback).push_back(poly);
			break;
		case FRONT:
			front.push_back(poly);
			break;
		case BACK:
			back.push_back(poly);
			break;
		default: {
			Poly f, b;
			f.plane = b.plane = poly.plane;
			f.src = b.src = poly.src;
			const size_t n = poly.v.size();
			for (size_t i = 0; i < n; i++) {
				const size_t j = (i + 1) % n;
				const int ti = types[i], tj = types[j];
				const V &vi = poly.v[i], &vj = poly.v[j];
				if (ti != BACK) {
					f.v.push_back(vi);
				}
				if (ti != FRONT) {
					b.v.push_back(vi);
				}
				if ((ti | tj) == SPANNING) {
					const float t = (pl.w - pl.n.dot(vi.p)) / pl.n.dot(vj.p - vi.p);
					const V x = vi.lerp(vj, t);
					f.v.push_back(x);
					b.v.push_back(x);
				}
			}
			if (f.v.size() >= 3) {
				front.push_back(f);
			}
			if (b.v.size() >= 3) {
				back.push_back(b);
			}
		} break;
	}
}

struct Node {
	Plane plane;
	bool has_plane = false;
	std::unique_ptr<Node> front, back;
	std::vector<Poly> polys;

	Node() = default;
	// (freed without recursion: a deep tree from nearly coplanar input would run out of stack)
	~Node() {
		std::vector<std::unique_ptr<Node>> stack;
		if (front) {
			stack.push_back(std::move(front));
		}
		if (back) {
			stack.push_back(std::move(back));
		}
		while (!stack.empty()) {
			std::unique_ptr<Node> n = std::move(stack.back());
			stack.pop_back();
			if (n->front) {
				stack.push_back(std::move(n->front));
			}
			if (n->back) {
				stack.push_back(std::move(n->back));
			}
		}
	}

	template <typename F>
	void each(F fn) {
		std::vector<Node *> stack = { this };
		while (!stack.empty()) {
			Node *n = stack.back();
			stack.pop_back();
			fn(n);
			if (n->front) {
				stack.push_back(n->front.get());
			}
			if (n->back) {
				stack.push_back(n->back.get());
			}
		}
	}

	void invert() {
		each([](Node *n) {
			for (Poly &p : n->polys) {
				p.flip();
			}
			n->plane.flip();
			std::swap(n->front, n->back);
		});
	}

	std::vector<Poly> clip_polys(const std::vector<Poly> &in) const {
		std::vector<Poly> result;
		std::vector<std::pair<const Node *, std::vector<Poly>>> stack;
		stack.push_back({ this, in });
		while (!stack.empty() && !over_budget()) {
			const Node *n = stack.back().first;
			std::vector<Poly> list = std::move(stack.back().second);
			stack.pop_back();
			if (!n->has_plane) {
				result.insert(result.end(), list.begin(), list.end());
				continue;
			}
			std::vector<Poly> f, b;
			for (const Poly &p : list) {
				split_poly(n->plane, p, f, b, f, b);
			}
			if (n->front) {
				stack.push_back({ n->front.get(), std::move(f) });
			} else {
				result.insert(result.end(), f.begin(), f.end());
			}
			if (n->back) {
				stack.push_back({ n->back.get(), std::move(b) });
			}
		}
		return result;
	}

	void clip_to(const Node &bsp) {
		each([&](Node *n) { n->polys = bsp.clip_polys(n->polys); });
	}

	std::vector<Poly> all() {
		std::vector<Poly> out;
		each([&](Node *n) { out.insert(out.end(), n->polys.begin(), n->polys.end()); });
		return out;
	}

	void build(const std::vector<Poly> &in) {
		std::vector<std::pair<Node *, std::vector<Poly>>> stack;
		stack.push_back({ this, in });
		while (!stack.empty() && !over_budget()) {
			Node *n = stack.back().first;
			std::vector<Poly> list = std::move(stack.back().second);
			stack.pop_back();
			if (list.empty()) {
				continue;
			}
			if (!n->has_plane) {
				n->plane = list[0].plane;
				n->has_plane = true;
			}
			std::vector<Poly> f, b;
			for (const Poly &p : list) {
				split_poly(n->plane, p, n->polys, n->polys, f, b);
			}
			if (!f.empty()) {
				if (!n->front) {
					n->front = std::make_unique<Node>();
				}
				stack.push_back({ n->front.get(), std::move(f) });
			}
			if (!b.empty()) {
				if (!n->back) {
					n->back = std::make_unique<Node>();
				}
				stack.push_back({ n->back.get(), std::move(b) });
			}
		}
	}
};

void to_polys(const Mesh &m, int src_offset, std::vector<Poly> &out, const std::vector<std::vector<Vector2>> &fitted) {
	std::vector<Vector3> pts;
	std::vector<int> tris;
	for (size_t f = 0; f < m.faces.size(); f++) {
		Face F = m.faces[f];
		F.ensure_attrs();
		face_points(m, F, pts);
		tris.clear();
		triangulate(pts, newell(pts), tris);
		for (size_t k = 0; k + 2 < tris.size(); k += 3) {
			Poly p;
			for (int c = 0; c < 3; c++) {
				const int i = tris[k + c];
				const Vector2 uv = !F.manual_uv && F.uvp.fill != UV_FILL_TILE ? fitted[f][i] : F.uv[i];
				p.v.push_back(V{ pts[i], uv, F.col[i], F.uv2.empty() ? Vector2() : F.uv2[i] });
			}
			if (!make_plane(p.v, p.plane)) {
				continue;
			}
			p.src = src_offset + (int)f;
			out.push_back(p);
		}
	}
}

bool same_uvp(const UVParams &a, const UVParams &b) {
	return a.scale == b.scale && a.offset == b.offset && a.rotation == b.rotation && a.fill == b.fill && a.world == b.world &&
			a.flip_u == b.flip_u && a.flip_v == b.flip_v && a.swap == b.swap && a.axis == b.axis && a.face_aligned == b.face_aligned;
}

// Pieces of one source face always merge; pieces of different faces merge when coplanar with equal auto-UV attributes.
bool compatible(const Mesh &m, int f, int g, const std::vector<int> &src, const std::vector<char> &locked) {
	if (src[f] == src[g]) {
		return true;
	}
	auto is_locked = [&](int s) { return s >= 0 && s < (int)locked.size() && locked[s]; };
	if (is_locked(src[f]) || is_locked(src[g])) {
		return false; // (faces away from the operation keep their outlines: no merging into the neighbors)
	}
	const Face &A = m.faces[f], &B = m.faces[g];
	if (!A.uv2.empty() || !B.uv2.empty() || A.uvp.fill != UV_FILL_TILE || B.uvp.fill != UV_FILL_TILE) return false;
	if (A.hs_lock != B.hs_lock || A.hs_fixed != B.hs_fixed || A.hs_cell != B.hs_cell || A.hs_atlas != B.hs_atlas) return false;
	if (A.manual_uv || B.manual_uv || A.material != B.material || A.smooth != B.smooth || A.uv_group != B.uv_group || !same_uvp(A.uvp, B.uvp)) {
		return false;
	}
	const Vector3 na = face_normal(m, A), nb = face_normal(m, B);
	if (na.dot(nb) < 0.99999f) {
		return false;
	}
	return std::fabs(na.dot(face_center(m, B) - face_center(m, A))) < 1e-4f;
}

// Merges adjacent faces of the same source face while the union stays a simple ring.
void merge_pairs(Mesh &m, std::vector<int> &src, const std::vector<char> &locked);

void merge_fragments(Mesh &m, std::vector<int> &src, const std::vector<char> &locked) {
	std::vector<char> failed; // (faces of the groups not made one ring at once)
	HW_PROF_BEGIN(mf_groups);
	// First at once: the faces joined over the edges they may merge across (union-find), each group one face when its
	// outline is one ring. (Pair by pair, a pass at a time, a dense mesh's tens of thousands of faces took dozens of
	// passes over the whole mesh.) Groups that are not one ring are left to the passes below.
	{
		Topology t;
		t.build(m);
		const int nf = (int)m.faces.size();
		std::vector<int> parent(nf);
		std::iota(parent.begin(), parent.end(), 0);
		std::function<int(int)> find = [&](int x) {
			while (parent[x] != x) {
				x = parent[x] = parent[parent[x]];
			}
			return x;
		};
		for (size_t e = 0; e < t.edges.size(); e++) {
			const std::vector<int> &ef = t.edge_faces[e];
			if (ef.size() == 2 && ef[0] != ef[1] && compatible(m, ef[0], ef[1], src, locked)) {
				const int ra = find(ef[0]), rb = find(ef[1]);
				if (ra != rb) {
					parent[rb] = ra;
				}
			}
		}
		std::unordered_map<int, std::vector<int>> groups;
		for (int f = 0; f < nf; f++) {
			if (find(f) != f || parent[f] != f) {
				groups[find(f)].push_back(f);
			}
		}
		std::vector<char> del(nf, 0);
		bool any = false;
		failed.assign(nf, 0);
		for (auto &kv : groups) {
			std::vector<int> &fs = kv.second;
			if (std::find(fs.begin(), fs.end(), kv.first) == fs.end()) {
				fs.push_back(kv.first);
			}
			if (fs.size() < 2) {
				continue;
			}
			// the group's outline: its half-edges without their twin in it
			std::unordered_set<uint64_t> halves;
			for (int x : fs) {
				const Face &F = m.faces[x];
				for (int i = 0; i < F.size(); i++) {
					halves.insert(hkey(F.v[i], F.v[(i + 1) % F.size()]));
				}
			}
			struct H {
				int b, f, i;
			};
			std::unordered_map<int, H> next;
			bool ok = true;
			int start = -1, count = 0;
			for (int x : fs) {
				const Face &F = m.faces[x];
				for (int i = 0; i < F.size() && ok; i++) {
					const int va = F.v[i], vb = F.v[(i + 1) % F.size()];
					if (halves.count(hkey(vb, va))) {
						continue;
					}
					if (next.count(va)) {
						ok = false; // (two ways on from a corner: not one ring)
						break;
					}
					next[va] = H{ vb, x, i };
					count++;
					start = va;
				}
				if (!ok) {
					break;
				}
			}
			if (!ok || count < 3) {
				for (int x : fs) {
					failed[x] = 1;
				}
				continue;
			}
			std::sort(fs.begin(), fs.end());
			Face nf2;
			nf2.copy_attrs_from(m.faces[fs[0]]);
			nf2.copy_hotspot_from(m.faces[fs[0]]);
			nf2.manual_uv = m.faces[fs[0]].manual_uv;
			int v = start;
			for (int guard = 0; guard <= count; guard++) {
				auto it = next.find(v);
				if (it == next.end()) {
					ok = false;
					break;
				}
				const Face &F = m.faces[it->second.f];
				nf2.v.push_back(v);
				nf2.uv.push_back(F.uv[it->second.i]);
				if (!F.uv2.empty()) nf2.uv2.push_back(F.uv2[it->second.i]);
				nf2.col.push_back(F.col[it->second.i]);
				v = it->second.b;
				if (v == start) {
					break;
				}
			}
			if (!ok || v != start || nf2.size() != count) {
				for (int x : fs) {
					failed[x] = 1;
				}
				continue; // (more than one ring: a hole - the passes below)
			}
			m.faces[fs[0]] = nf2;
			for (size_t k = 1; k < fs.size(); k++) {
				del[fs[k]] = 1;
			}
			any = true;
		}
		if (any) {
			std::vector<int> nsrc;
			std::vector<char> nfailed;
			for (size_t i = 0; i < src.size(); i++) {
				if (!del[i]) {
					nsrc.push_back(src[i]);
					nfailed.push_back(failed[i]);
				}
			}
			delete_faces_mask(m, del);
			src.swap(nsrc);
			failed.swap(nfailed);
		}
	}
	HW_PROF_END(mf_groups, "csg merge groups");
	// the passes pair by pair: only over those faces, in a mesh of their own (the whole mesh's topology built again on
	// every pass was most of a boolean's time on a dense mesh)
	std::vector<int> rest_idx;
	for (int f = 0; f < (int)m.faces.size(); f++) {
		if (f < (int)failed.size() && failed[f]) {
			rest_idx.push_back(f);
		}
	}
	if (rest_idx.empty()) {
		return;
	}
	Mesh whole;
	whole.pos = m.pos;
	std::vector<int> whole_src;
	std::vector<char> in_rest(m.faces.size(), 0);
	for (int f : rest_idx) {
		in_rest[f] = 1;
	}
	Mesh sub;
	std::vector<int> sub_src;
	for (int f = 0; f < (int)m.faces.size(); f++) {
		if (in_rest[f]) {
			sub.faces.push_back(m.faces[f]);
			sub_src.push_back(src[f]);
		} else {
			whole.faces.push_back(m.faces[f]);
			whole_src.push_back(src[f]);
		}
	}
	sub.pos.swap(m.pos);
	merge_pairs(sub, sub_src, locked);
	// (back together: the faces left as they were, then the merged ones; delete_faces_mask kept the positions)
	m.pos.swap(sub.pos);
	m.faces = whole.faces;
	m.faces.insert(m.faces.end(), sub.faces.begin(), sub.faces.end());
	src = whole_src;
	src.insert(src.end(), sub_src.begin(), sub_src.end());
}

// The pairs: two neighbors merged while their union stays one ring, pass after pass.
void merge_pairs(Mesh &m, std::vector<int> &src, const std::vector<char> &locked) {
	HW_PROF_BEGIN(mf_pairs);
	for (int pass = 0; pass < 64; pass++) {
		Topology t;
		t.build(m);
		std::vector<char> touched(m.faces.size(), 0), del(m.faces.size(), 0);
		bool changed = false;
		for (size_t e = 0; e < t.edges.size(); e++) {
			const std::vector<int> &ef = t.edge_faces[e];
			if (ef.size() != 2) {
				continue;
			}
			const int f = ef[0], g = ef[1];
			if (f == g || touched[f] || touched[g] || !compatible(m, f, g, src, locked)) {
				continue;
			}
			// Union of the two rings, walking the half-edges that have no twin inside the pair.
			std::unordered_set<uint64_t> halves;
			for (int x : { f, g }) {
				const Face &F = m.faces[x];
				for (int i = 0; i < F.size(); i++) {
					halves.insert(hkey(F.v[i], F.v[(i + 1) % F.size()]));
				}
			}
			struct H {
				int b, f, i;
			};
			std::unordered_map<int, H> next;
			bool ok = true;
			int start = -1, count = 0;
			for (int x : { f, g }) {
				const Face &F = m.faces[x];
				for (int i = 0; i < F.size() && ok; i++) {
					const int a = F.v[i], b = F.v[(i + 1) % F.size()];
					if (halves.count(hkey(b, a))) {
						continue;
					}
					if (next.count(a)) {
						ok = false;
						break;
					}
					next[a] = H{ b, x, i };
					count++;
					start = a;
				}
			}
			if (!ok || count < 3) {
				continue;
			}
			Face nf;
			nf.copy_attrs_from(m.faces[f]);
			nf.copy_hotspot_from(m.faces[f]);
			nf.manual_uv = m.faces[f].manual_uv;
			int v = start;
			for (int guard = 0; guard <= count; guard++) {
				auto it = next.find(v);
				if (it == next.end()) {
					ok = false;
					break;
				}
				const Face &F = m.faces[it->second.f];
				nf.v.push_back(v);
				nf.uv.push_back(F.uv[it->second.i]);
				if (!F.uv2.empty()) nf.uv2.push_back(F.uv2[it->second.i]);
				nf.col.push_back(F.col[it->second.i]);
				v = it->second.b;
				if (v == start) {
					break;
				}
			}
			if (!ok || v != start || nf.size() != count) {
				continue;
			}
			m.faces[f] = nf;
			del[g] = 1;
			touched[f] = touched[g] = 1;
			changed = true;
		}
		if (!changed) {
			break;
		}
		std::vector<int> nsrc;
		for (size_t i = 0; i < src.size(); i++) {
			if (!del[i]) {
				nsrc.push_back(src[i]);
			}
		}
		delete_faces_mask(m, del);
		src.swap(nsrc);
	}
	HW_PROF_END(mf_pairs, "csg merge pairs");
}

} // namespace

Mesh boolean(const Mesh &a, const Mesh &b, Op op, bool *r_ok, const Transform3D &xf) {
	g_work = 0;
	if (r_ok) {
		*r_ok = false;
	}
	// A flat or empty operand has no inside: the boolean is meaningless.
	auto extent_ok = [](const Mesh &m) {
		if (m.pos.empty() || m.faces.empty()) {
			return false;
		}
		Vector3 mn = m.pos[0], mx = m.pos[0];
		for (const Vector3 &p : m.pos) {
			mn = mn.min(p);
			mx = mx.max(p);
		}
		const Vector3 e = mx - mn;
		const float size = e.length();
		return size > 1e-6f && std::min(e.x, std::min(e.y, e.z)) > size * 1e-5f;
	};
	if (!extent_ok(a) || !extent_ok(b)) {
		return a;
	}
	HW_PROF_BEGIN(cs_polys);
	std::vector<Poly> pa, pb;
	const auto fit_a = fitted_uvs(a, xf);
	const auto fit_b = fitted_uvs(b, xf);
	to_polys(a, 0, pa, fit_a);
	to_polys(b, (int)a.faces.size(), pb, fit_b);
	std::vector<const Face *> attrs;
	for (const Face &f : a.faces) {
		attrs.push_back(&f);
	}
	for (const Face &f : b.faces) {
		attrs.push_back(&f);
	}

	HW_PROF_END(cs_polys, "csg polys");
	HW_PROF_BEGIN(cs_bsp);
	Node A, B;
	A.build(pa);
	B.build(pb);
	HW_PROF_END(cs_bsp, "csg bsp build");
	HW_PROF_BEGIN(cs_clip);
	switch (op) {
		case UNION:
			A.clip_to(B);
			B.clip_to(A);
			B.invert();
			B.clip_to(A);
			B.invert();
			A.build(B.all());
			break;
		case SUBTRACT:
			A.invert();
			A.clip_to(B);
			B.clip_to(A);
			B.invert();
			B.clip_to(A);
			B.invert();
			A.build(B.all());
			A.invert();
			break;
		case INTERSECT:
			A.invert();
			B.clip_to(A);
			B.invert();
			A.clip_to(B);
			B.clip_to(A);
			A.build(B.all());
			A.invert();
			break;
	}
	HW_PROF_END(cs_clip, "csg clip");
	if (over_budget()) {
		return a;
	}
	HW_PROF_BEGIN(cs_out);
	const std::vector<Poly> result = A.all();

	// Faces of `a` away from `b` (their box misses b's): the BSP only re-splits them; they are taken from
	// `a` as they were (union / subtract keep them, intersect drops them), so the untouched part of the
	// mesh keeps its exact vertices and outlines.
	godot::AABB bb_b(b.pos.empty() ? Vector3() : b.pos[0], Vector3());
	for (const Vector3 &p : b.pos) {
		bb_b.expand_to(p);
	}
	bb_b = bb_b.grow(1e-4f);
	std::vector<char> far(a.faces.size(), 0);
	for (size_t f = 0; f < a.faces.size(); f++) {
		const Face &F = a.faces[f];
		godot::AABB fb(a.pos[F.v[0]], Vector3());
		for (int v : F.v) {
			fb.expand_to(a.pos[v]);
		}
		far[f] = !fb.intersects(bb_b);
	}

	Mesh out;
	std::vector<int> src;
	Vector3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
	if (op != INTERSECT) {
		for (size_t f = 0; f < a.faces.size(); f++) {
			if (!far[f]) {
				continue;
			}
			Face F = a.faces[f];
			F.ensure_attrs();
			Face nf = F;
			if (!F.manual_uv && F.uvp.fill != UV_FILL_TILE) nf.uv = fit_a[f];
			nf.v.clear();
			for (int v : F.v) {
				nf.v.push_back(out.add_vertex(a.pos[v]));
				mn = mn.min(a.pos[v]);
				mx = mx.max(a.pos[v]);
			}
			out.faces.push_back(nf);
			src.push_back((int)f);
		}
	}
	// Subtract / intersect: the faces `b` leaves are walls of a hole in `a` - their UVs laid out like the nearest face of
	// `a` (its world UVs, its scale), not like the cutter's, so the texture's density goes on into the hole. (Its own
	// UVs painted by hand: kept.)
	std::vector<int> near_a; // (the faces of `a` the cut reaches, with their own auto UVs)
	std::vector<Vector3> near_c;
	if (op != UNION) {
		for (size_t f = 0; f < a.faces.size(); f++) {
			if (!far[f] && !a.faces[f].manual_uv && a.faces[f].size() >= 3) {
				near_a.push_back((int)f);
				near_c.push_back(face_center(a, a.faces[f]));
			}
		}
	}
	for (const Poly &p : result) {
		if (p.src < (int)a.faces.size() && far[p.src]) {
			continue; // (taken whole above)
		}
		const Face &attr = *attrs[p.src];
		Face f;
		f.copy_attrs_from(attr);
		f.copy_hotspot_from(attr);
		f.manual_uv = attr.manual_uv;
		const bool inherit_material = f.material < 0;
		if (inherit_material) f.material = a.faces.front().material;
		const bool inherit_uv = !attr.manual_uv && attr.uvp.fill == UV_FILL_TILE;
		if (p.src >= (int)a.faces.size() && (inherit_uv || inherit_material) && !near_a.empty()) {
			Vector3 c;
			for (const V &x : p.v) {
				c += x.p;
			}
			c /= (float)p.v.size();
			int best = 0;
			float bd = 1e30f;
			for (size_t k = 0; k < near_a.size(); k++) {
				const float d = near_c[k].distance_squared_to(c);
				if (d < bd) {
					bd = d;
					best = (int)k;
				}
			}
			const Face &source = a.faces[near_a[best]];
			if (inherit_material) f.material = source.material;
			if (inherit_uv) {
				f.uvp = source.uvp;
				f.uv_group = 0;
				f.uvp.axis = -1; // project along the new wall's normal
			}
		}
		for (const V &x : p.v) {
			f.v.push_back(out.add_vertex(x.p));
			f.uv.push_back(x.uv);
			if (!attr.uv2.empty()) f.uv2.push_back(x.uv2);
			f.col.push_back(x.c);
			mn = mn.min(x.p);
			mx = mx.max(x.p);
		}
		out.faces.push_back(f);
		src.push_back(p.src);
	}
	if (out.faces.empty()) {
		if (r_ok) {
			*r_ok = true; // e.g. subtracting something that swallows everything
		}
		return out;
	}
	const float scale = std::max(1e-3f, (mx - mn).length());
	const float eps = scale * 1e-5f;
	HW_PROF_END(cs_out, "csg assemble");
	HW_PROF_BEGIN(cs_post);
	weld_by_distance(out, eps);
	std::vector<int> remap;
	cleanup(out, &remap);
	{
		std::vector<int> nsrc(out.faces.size());
		for (size_t i = 0; i < remap.size(); i++) {
			if (remap[i] >= 0) {
				nsrc[remap[i]] = src[i];
			}
		}
		src.swap(nsrc);
	}
	HW_PROF_END(cs_post, "csg weld+cleanup");
	HW_PROF_BEGIN(cs_tj);
	ops::repair_tjunctions(out, eps * 4.0f);
	HW_PROF_END(cs_tj, "csg tjunctions");
	HW_PROF_BEGIN(cs_merge);
	// faces of `a` the operation left whole (one piece of their source face): kept as they are, not merged into their
	// neighbors - a mesh subdivided on purpose keeps its subdivision away from the cut (and there is less to merge)
	std::vector<char> keep = far;
	{
		std::vector<int> pieces(a.faces.size(), 0);
		for (int sf : src) {
			if (sf >= 0 && sf < (int)a.faces.size()) {
				pieces[sf]++;
			}
		}
		for (size_t f = 0; f < a.faces.size(); f++) {
			if (pieces[f] == 1) {
				keep[f] = 1;
			}
		}
	}
	merge_fragments(out, src, keep);
	if (!fit_a.empty() || !fit_b.empty()) {
		// New walls that inherited a projection have no previous fit of their own.
		std::vector<char> skip(out.faces.size());
		for (size_t i = 0; i < src.size(); ++i) skip[i] = attrs[src[i]]->uvp.fill == UV_FILL_TILE;
		restore_fitted_uvs(out, xf, skip);
	}
	HW_PROF_END(cs_merge, "csg merge");
	HW_PROF_BEGIN(cs_clean2);
	cleanup(out);
	HW_PROF_END(cs_clean2, "csg cleanup 2");
	// the corners the splitting left on straight edges (two edges at them, in line): gone; the inputs' own stay
	{
		std::vector<Vector3> keep_at(a.pos.begin(), a.pos.end());
		keep_at.insert(keep_at.end(), b.pos.begin(), b.pos.end());
		std::sort(keep_at.begin(), keep_at.end(), [](const Vector3 &x, const Vector3 &y) { return x.x < y.x; });
		Topology t;
		t.build(out);
		std::vector<char> drop(out.pos.size(), 0);
		bool any = false;
		for (int v = 0; v < (int)out.pos.size(); v++) {
			if (v >= (int)t.vert_edges.size() || t.vert_edges[v].size() != 2) {
				continue;
			}
			const Edge &e0 = t.edges[t.vert_edges[v][0]], &e1 = t.edges[t.vert_edges[v][1]];
			const int p = e0.a == v ? e0.b : e0.a, q = e1.a == v ? e1.b : e1.a;
			const Vector3 P = out.pos[p], Q = out.pos[q], X = out.pos[v];
			const Vector3 pq = Q - P;
			const float L2 = pq.length_squared();
			if (L2 < eps * eps) {
				continue;
			}
			const float u = (X - P).dot(pq) / L2;
			if (u <= 0.0f || u >= 1.0f || (P + pq * u).distance_to(X) > eps * 4.0f) {
				continue;
			}
			bool original = false;
			auto it = std::lower_bound(keep_at.begin(), keep_at.end(), X.x - eps * 4.0f, [](const Vector3 &k, float x) { return k.x < x; });
			for (; it != keep_at.end() && it->x <= X.x + eps * 4.0f && !original; ++it) {
				original = it->distance_to(X) <= eps * 4.0f;
			}
			if (!original) {
				drop[v] = 1;
				any = true;
			}
		}
		if (any) {
			for (Face &F : out.faces) {
				Face nf = F;
				nf.v.clear();
				nf.uv.clear();
				nf.uv2.clear();
				nf.col.clear();
				F.ensure_attrs();
				for (int i = 0; i < F.size(); i++) {
					if (!drop[F.v[i]]) {
						nf.v.push_back(F.v[i]);
						nf.uv.push_back(F.uv[i]);
						if (!F.uv2.empty()) nf.uv2.push_back(F.uv2[i]);
						nf.col.push_back(F.col[i]);
					}
				}
				F = nf;
			}
			cleanup(out);
		}
	}
	remove_unused_vertices(out);
	if (r_ok) {
		*r_ok = true;
	}
	return out;
}

} // namespace csg
} // namespace hewn
