#pragma once
#include "hw_unwrap.h"
#include <set>

namespace hewn::unwrap {
using Islands = std::vector<std::vector<int>>;
enum Method { CONFORMAL, ANGLE, STRETCH, AUTO, SMART };
struct Options {
	Method method = AUTO;
	int channel = 0;
	float angle = 66, distortion = 1.6f;
	bool seams = true, materials = false, sharp = true, merge = true;
	bool pack = true, density = false, live = false;
	float margin = 0.01f;
};
// Existing UVs in, result out. Pinned islands keep their absolute coordinates.
bool atlas(const Mesh &mesh, const std::vector<int> &faces, const Options &options, Vector2 origin, Layout &uv);
std::set<int> problems(const Mesh &mesh, const std::vector<int> &faces, const Layout &uv, float distortion);
bool nest(const Islands &islands, Layout &uv, const std::set<int> &locked, float margin, int quality, bool rotate, float fixed_scale);
void fit_angles(const Mesh &tri, Constraints &constraints);
void minimize_stretch(const Mesh &tri, std::vector<Vector2> &uv, const Constraints &constraints);
} // namespace hewn::unwrap
