// A corner follows a straight line as the face moves. Find the first contact in
// either direction once per drag, including contacts between two mouse events.
#include "hw_push_limits.h"

#include <algorithm>
#include <cmath>

namespace hw_editor {
namespace {
using godot::Vector2;
using godot::Vector3;
using hewn::Edge;

struct Motion {
	Vector3 p, v;

	Vector3 at(double t) const { return p + v * t; }
	Motion operator-(const Motion &b) const { return { p - b.p, v - b.v }; }
};

// Real roots of a + b*t + c*t^2 + d*t^3. Most pairs have only one
// moving corner or translate rigidly, so the equation is linear.
template <class Test>
void roots(double a, double b, double c, double d, Test test) {
	if (d == 0) {
		if (c == 0) {
			if (b != 0) {
				test(-a / b);
			}
			return;
		}
		const double disc = b * b - 4 * a * c;
		if (disc >= 0) {
			const double q = -0.5 * (b + std::copysign(std::sqrt(disc), b));
			if (q != 0) {
				test(q / c);
				test(a / q);
			}
		}
		return;
	}
	const double shift = c / (3 * d);
	const double p = b / (3 * d) - shift * shift;
	const double q = (shift * b - a) / (2 * d) - shift * shift * shift;
	const double disc = q * q + p * p * p;
	if (disc > 0) {
		const double u = std::cbrt(q + std::copysign(std::sqrt(disc), q));
		test(u - p / u - shift);
	} else if (p < 0) {
		const double r = std::sqrt(-p);
		const double angle = std::acos(std::clamp(q / (r * r * r), -1.0, 1.0)) / 3;
		for (int i = 0; i < 3; ++i) {
			test(2 * r * std::cos(angle + i * 2.09439510239319549) - shift);
		}
	} else {
		test(-shift);
	}
}

struct Sweep {
	Vector2 limits = Vector2(-1e30f, 1e30f);
	float eps;

	bool closer(double t) const {
		return std::abs(t) > 1e-8 && t > limits.x && t < limits.y;
	}

	void stop(double t) {
		// Leave a small gap so the mesh has no coincident corners or zero-area faces.
		const float safe = std::max(0.0f, (float)std::abs(t) - eps);
		if (t < 0) {
			limits.x = std::max((float)limits.x, -safe);
		} else {
			limits.y = std::min((float)limits.y, safe);
		}
	}

	// At contact the four points lie in a plane. x and y span the two
	// edges (or a triangle), z joins their origins (or points to a vertex).
	void contact(Motion x, Motion y, Motion z, bool triangle) {
		const Vector3 n0 = x.p.cross(y.p);
		const Vector3 n1 = x.v.cross(y.p) + x.p.cross(y.v);
		const Vector3 n2 = x.v.cross(y.v);
		roots(n0.dot(z.p), n0.dot(z.v) + n1.dot(z.p), n1.dot(z.v) + n2.dot(z.p), n2.dot(z.v), [&](double t) {
			if (!closer(t)) {
				return;
			}
			const Vector3 a = x.at(t), b = y.at(t), c = z.at(t), n = a.cross(b);
			const float nn = n.length_squared();
			if (nn <= 1e-12f * a.length_squared() * b.length_squared()) {
				return;
			}
			const float u = c.cross(b).dot(n) / nn, v = a.cross(c).dot(n) / nn;
			if (u >= -1e-5f && v >= -1e-5f && u <= 1.00001f && (triangle ? u + v : v) <= 1.00001f &&
					(c - a * u - b * v).length_squared() <= eps * eps) {
				stop(t);
			}
		});
	}

	void meet(Motion relative) {
		const double speed2 = relative.v.length_squared();
		if (speed2 > 0) {
			const double t = -relative.p.dot(relative.v) / speed2;
			if (closer(t) && relative.at(t).length_squared() <= eps * eps) {
				stop(t);
			}
		}
	}

	// Permanently coplanar edges first touch at an endpoint. When the
	// point stays on the line, check both ends of the segment.
	void point_edge(Motion x, Motion z) {
		const Vector3 a = x.p.cross(z.p);
		const Vector3 b = x.v.cross(z.p) + x.p.cross(z.v);
		const Vector3 c = x.v.cross(z.v);
		const int axis = (b.abs() + c.abs()).max_axis_index();
		if (b[axis] == 0 && c[axis] == 0) {
			if (a.length_squared() <= eps * eps * x.p.length_squared()) {
				meet(z);
				meet(z - x);
			}
			return;
		}
		roots(a[axis], b[axis], c[axis], 0, [&](double t) {
			if (!closer(t)) {
				return;
			}
			const Vector3 edge = x.at(t), p = z.at(t);
			const float len2 = edge.length_squared();
			const float u = len2 > 0 ? std::clamp((float)p.dot(edge) / len2, 0.0f, 1.0f) : 0;
			if ((p - edge * u).length_squared() <= eps * eps) {
				stop(t);
			}
		});
	}
};
} // namespace

Vector2 face_push_limits(const hewn::Mesh &m, const hewn::Face &face, const Vector3 &normal, std::vector<Vector3> &dirs) {
	hewn::Topology tp;
	tp.build(m);
	std::vector<Motion> motion(m.pos.size());
	std::vector<bool> moving(m.pos.size());
	for (int v : face.v) {
		moving[v] = true;
	}
	Sweep sweep;
	float scale = 0;
	dirs.clear();
	for (int v : face.v) {
		// Keep the planes of the sides by following the single outgoing edge, if any.
		int away = -1;
		for (int i : tp.vert_edges[v]) {
			const Edge &e = tp.edges[i];
			const int w = e.a == v ? e.b : e.a;
			if (!moving[w]) {
				if (away >= 0) {
					away = -1;
					break;
				}
				away = w;
			}
		}
		Vector3 dir = normal;
		if (away >= 0) {
			const Vector3 e = (m.pos[away] - m.pos[v]).normalized();
			const float dot = e.dot(normal);
			if (std::abs(dot) > 0.2f) {
				dir = e / dot;
			}
		}
		dirs.push_back(dir);
		motion[v].v = dir;
		scale = std::max(scale, (float)m.pos[v].distance_to(m.pos[face.v[0]]));
	}
	sweep.eps = std::clamp(scale * 1e-5f, 1e-6f, 1e-3f);
	std::vector<int> used;
	for (int i = 0; i < (int)m.pos.size(); ++i) {
		motion[i].p = m.pos[i];
		if (!tp.vert_faces[i].empty()) {
			used.push_back(i);
		}
	}

	std::vector<Vector3> points;
	std::vector<int> tris;
	// Fixed triangles only need the dragged corners. Moving sides must also
	// stop at stationary vertices, including ones inside the swept face.
	for (const hewn::Face &f : m.faces) {
		if (f.size() < 3) {
			continue;
		}
		tris.clear();
		hewn::face_points(m, f, points);
		hewn::triangulate(points, hewn::face_normal(m, f), tris);
		for (size_t i = 0; i + 2 < tris.size(); i += 3) {
			const int a = f.v[tris[i]], b = f.v[tris[i + 1]], c = f.v[tris[i + 2]];
			const bool active = moving[a] || moving[b] || moving[c];
			for (int v : active ? used : face.v) {
				if (v != a && v != b && v != c) {
					sweep.contact(motion[b] - motion[a], motion[c] - motion[a], motion[v] - motion[a], true);
				}
			}
		}
	}
	// Test boundary edges independently: two narrow faces can cross
	// without a corner of either one ever entering the other.
	for (int i = 0; i < (int)tp.edges.size(); ++i) {
		const Edge &e = tp.edges[i];
		const bool active = moving[e.a] || moving[e.b];
		const Motion x = motion[e.b] - motion[e.a];
		for (int v : active ? used : face.v) {
			if (v != e.a && v != e.b) {
				sweep.point_edge(x, motion[v] - motion[e.a]);
			}
		}
		if (!active) {
			continue;
		}
		sweep.meet(x);
		for (int j = 0; j < (int)tp.edges.size(); ++j) {
			const Edge &other = tp.edges[j];
			if ((j <= i && (moving[other.a] || moving[other.b])) ||
					e.a == other.a || e.a == other.b || e.b == other.a || e.b == other.b) {
				continue;
			}
			sweep.contact(x, motion[other.a] - motion[other.b], motion[other.a] - motion[e.a], false);
		}
	}
	return sweep.limits;
}

} // namespace hw_editor
