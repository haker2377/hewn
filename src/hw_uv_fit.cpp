#include "hw_atlas.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace hewn::unwrap {

// Angle-based flattening. Eliminate each triangle's angle sum analytically.
// The remaining Schur system has two rows per interior vertex: planar angle
// sum and closure of the lengths around the vertex (log sine law).
void fit_angles(const Mesh &tri, Constraints &constraints) {
	const double pi = 3.141592653589793;
	Topology topology;
	topology.build(tri);
	std::vector<int> row(tri.pos.size(), -1);
	int count = 0;
	for (size_t i = 0; i < row.size(); ++i) {
		bool interior = !topology.vert_edges[i].empty();
		for (int e : topology.vert_edges[i]) {
			interior &= topology.edge_faces[e].size() == 2;
		}
		if (interior) {
			row[i] = count;
			count += 2;
		}
	}
	if (!count) {
		return;
	}
	using Vec = std::vector<double>;
	int n = (int)tri.faces.size() * 3;
	Vec target(n), weight(n);
	for (int i = 0; i < n; i += 3) {
		const auto &v = tri.faces[i / 3].v;
		for (int j = 0; j < 3; ++j) {
			const auto a = tri.pos[v[(j + 1) % 3]] - tri.pos[v[j]];
			const auto b = tri.pos[v[(j + 2) % 3]] - tri.pos[v[j]];
			target[i + j] = std::atan2(a.cross(b).length(), a.dot(b));
			if (target[i + j] < 1e-6) {
				return;
			}
			weight[i + j] = target[i + j] * target[i + j];
		}
	}
	Vec angle = target;
	struct Term {
		int col;
		double value;
	};
	auto dot = [](const Vec &a, const Vec &b) { return std::inner_product(a.begin(), a.end(), b.begin(), 0.0); };
	for (int step = 0; step < 12; ++step) {
		std::vector<std::vector<Term>> jac(count);
		Vec error(count), base(n);
		for (int r = 0; r < count; r += 2) {
			error[r] = -2 * pi;
		}
		for (int i = 0; i < n; i += 3) {
			double sum = weight[i] + weight[i + 1] + weight[i + 2];
			double correction = (pi - target[i] - target[i + 1] - target[i + 2]) / sum;
			for (int j = 0; j < 3; ++j) {
				base[i + j] = target[i + j] - angle[i + j] + weight[i + j] * correction;
				int r = row[tri.faces[i / 3].v[j]];
				if (r < 0) {
					continue;
				}
				error[r] += angle[i + j];
				jac[r].push_back({i + j, 1});
				for (int k : {1, 2}) {
					int c = i + (j + k) % 3;
					double sign = k == 1 ? 1 : -1;
					error[r + 1] += sign * std::log(std::sin(angle[c]));
					jac[r + 1].push_back({c, sign / std::tan(angle[c])});
				}
			}
		}
		if (dot(error, error) < 1e-13 * count) {
			break;
		}
		auto transpose = [&](const Vec &in, Vec &out) {
			std::fill(out.begin(), out.end(), 0);
			for (int r = 0; r < count; ++r) {
				for (auto t : jac[r]) {
					out[t.col] += t.value * in[r];
				}
			}
			for (int i = 0; i < n; i += 3) {
				double avg =
					(weight[i] * out[i] + weight[i + 1] * out[i + 1] + weight[i + 2] * out[i + 2]) / (weight[i] + weight[i + 1] + weight[i + 2]);
				for (int j = i; j < i + 3; ++j) {
					out[j] = weight[j] * (out[j] - avg);
				}
			}
		};
		Vec res = error, diag(count), dir(count), z(count), solution(count), buf(n), product(count);
		for (int r = 0; r < count; ++r) {
			for (auto t : jac[r]) {
				res[r] += t.value * base[t.col];
				diag[r] += t.value * t.value * weight[t.col];
			}
			dir[r] = z[r] = res[r] / std::max(1e-16, diag[r]);
		}
		double rho = dot(res, z), tol = rho * 1e-12;
		for (int it = 0; it < std::min(count, 160) && rho > tol; ++it) {
			transpose(dir, buf);
			for (int r = 0; r < count; ++r) {
				product[r] = 1e-12 * dir[r];
				for (auto t : jac[r]) {
					product[r] += t.value * buf[t.col];
				}
			}
			double alpha = rho / std::max(1e-30, dot(dir, product));
			for (int r = 0; r < count; ++r) {
				solution[r] += alpha * dir[r];
				res[r] -= alpha * product[r];
				z[r] = res[r] / std::max(1e-16, diag[r]);
			}
			double next = dot(res, z);
			for (int r = 0; r < count; ++r) {
				dir[r] = z[r] + (next / rho) * dir[r];
			}
			rho = next;
		}
		transpose(solution, buf);
		double fraction = 1;
		for (int i = 0; i < n; ++i) {
			base[i] -= buf[i];
			if (base[i] < 0) {
				fraction = std::min(fraction, -0.9 * angle[i] / base[i]);
			}
			if (base[i] > 0) {
				fraction = std::min(fraction, 0.9 * (pi - angle[i]) / base[i]);
			}
		}
		for (int i = 0; i < n; ++i) {
			angle[i] += fraction * base[i];
		}
	}
	for (int i = 0; i < n; i += 3) {
		double len = std::sin(angle[i + 1]) / std::sin(angle[i + 2]);
		const Vector2 p(len * std::cos(angle[i]), len * std::sin(angle[i]));
		if (!p.is_finite() || p.y <= 1e-8f) {
			constraints.intrinsic.clear();
			return;
		}
		constraints.intrinsic.push_back(p);
	}
}

// Minimize area-weighted symmetric Dirichlet distortion. Backtracking
// refuses inversions and steps which would increase the distortion.
void minimize_stretch(const Mesh &tri, std::vector<Vector2> &uv, const Constraints &constraints) {
	struct Element {
		int a, b, c;
		float x, y, z, area;
	};
	std::vector<Element> elems;
	std::vector<float> diag(uv.size(), 0);
	for (auto &face : tri.faces) {
		int a = face.v[0], b = face.v[1], c = face.v[2];
		auto ab = tri.pos[b] - tri.pos[a], ac = tri.pos[c] - tri.pos[a];
		float area = ab.cross(ac).length();
		if (area < 1e-12f) {
			continue;
		}
		float x = 1 / ab.length(), y = -ab.dot(ac) * x / area, z = ab.length() / area;
		elems.push_back({a, b, c, x, y, z, area});
		diag[a] += area * (x * x + (y + z) * (y + z));
		diag[b] += area * (x * x + y * y);
		diag[c] += area * z * z;
	}
	std::vector<Vector2> grad(uv.size()), trial(uv.size());
	auto energy = [&](const std::vector<Vector2> &p, bool derivative) {
		double sum = 0;
		if (derivative) {
			std::fill(grad.begin(), grad.end(), Vector2());
		}
		for (auto t : elems) {
			Vector2 u = (p[t.b] - p[t.a]) * t.x, v = (p[t.b] - p[t.a]) * t.y + (p[t.c] - p[t.a]) * t.z;
			float det = u.cross(v);
			if (!(det < -1e-9f)) {
				return 1e100;
			}
			float norm = u.length_squared() + v.length_squared(), k = 1 + 1 / (det * det);
			sum += t.area * norm * k;
			if (derivative) {
				float w = norm / (det * det * det);
				Vector2 du = (u * k - Vector2(v.y, -v.x) * w) * t.area;
				Vector2 dv = (v * k - Vector2(-u.y, u.x) * w) * t.area;
				grad[t.b] += du * t.x + dv * t.y;
				grad[t.c] += dv * t.z;
				grad[t.a] -= du * t.x + dv * (t.y + t.z);
			}
		}
		return sum;
	};
	for (int iter = 0; iter < 50; ++iter) {
		double old = energy(uv, true);
		if (old >= 1e100) {
			break;
		}
		for (auto &p : constraints.pins) {
			grad[p.first] = Vector2();
		}
		bool improved = false;
		for (float step = 0.5f; step > 1e-7f; step *= 0.5f) {
			for (size_t i = 0; i < uv.size(); ++i) {
				trial[i] = uv[i] - grad[i] * (step / std::max(1e-12f, diag[i]));
			}
			if (energy(trial, false) < old * (1 - 1e-8)) {
				uv.swap(trial);
				improved = true;
				break;
			}
		}
		if (!improved) {
			break;
		}
	}
}
} // namespace hewn::unwrap
