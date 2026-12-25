#pragma once

#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <cmath>

namespace hw_normal {
using godot::MAX;
using godot::CLAMP;
using godot::Color;
using godot::Vector2;
using godot::Vector3;

inline Vector3 unit(Vector3 n) {
	return n.length_squared() > 1e-8f ? n.normalized() : Vector3(0, 0, 1);
}

inline Vector3 decode(Color color) {
	auto axis = [](float c) { return std::abs(c - 0.5f) < 0.002f ? 0.f : c * 2.f - 1.f; };
	return unit(Vector3(axis(color.r), axis(color.g), MAX(0.f, axis(color.b))));
}

inline Vector3 decode(const uint8_t *p) {
	return decode(Color(p[0] / 255.f, p[1] / 255.f, p[2] / 255.f));
}

inline Color encode(Vector3 n) {
	return Color(n.x * 0.5f + 0.5f, n.y * 0.5f + 0.5f, n.z * 0.5f + 0.5f);
}

inline void write(uint8_t *p, Vector3 n) {
	const Color c = encode(unit(n));
	for (int k = 0; k < 3; ++k) {
		p[k] = (uint8_t)std::lround(CLAMP(c[k], 0.f, 1.f) * 255.f);
	}
}

inline Vector3 combine(Vector3 base, Vector3 detail) {
	return Vector3(base.x + detail.x, base.y + detail.y, base.z * detail.z);
}

// Transform screen vectors to the triangle's tangent frame, including mirrored UVs.
struct Frame {
	Vector2 x, y;
	Frame() = default;
	Frame(const Vector2 *screen, Vector2 u, Vector2 v, Vector3 a, Vector3 b) {
		const Vector2 s = screen[1] - screen[0], t = screen[2] - screen[0];
		const float sign = s.cross(t) * u.cross(v) < 0 ? -1.f : 1.f;
		x = (s * v.y - t * u.y) * sign / MAX((a * v.y - b * u.y).length(), 1e-10f);
		y = (t * u.x - s * v.x) * sign / MAX((b * u.x - a * v.x).length(), 1e-10f);
	}

	Vector3 project(Vector2 d, float magnitude, float z) const {
		const Vector2 xy = Vector2(d.cross(y), d.cross(x)).normalized() * magnitude;
		return unit(Vector3(xy.x, xy.y, z));
	}
};
} // namespace hw_normal
