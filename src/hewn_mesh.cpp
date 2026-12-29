#include "hw_script_modifier.h"
#include "hewn_mesh.h"
#include "hw_skin.h"
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/text_mesh.hpp>
#include "hw_hotspot.h"
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/scene_tree_timer.hpp>
#include "hw_modifiers.h"

#include <cstring>
#include <godot_cpp/classes/static_body3d.hpp>
#include <godot_cpp/classes/mesh_convex_decomposition_settings.hpp>
#include <godot_cpp/classes/capsule_shape3d.hpp>
#include <godot_cpp/classes/cylinder_shape3d.hpp>
#include <godot_cpp/classes/sphere_shape3d.hpp>
#include <godot_cpp/classes/box_shape3d.hpp>
#include <unordered_set>
#include <map>

#include <godot_cpp/classes/resource_loader.hpp>

#include "hw_curve.h"
#include "hw_cutter.h"

#include <godot_cpp/classes/base_material3d.hpp>

#include <algorithm>
#include <unordered_map>

#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/concave_polygon_shape3d.hpp>
#include <godot_cpp/classes/convex_polygon_shape3d.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/path3d.hpp>
#include <godot_cpp/classes/curve3d.hpp>
#include <godot_cpp/classes/gltf_document.hpp>
#include <godot_cpp/classes/skin.hpp>
#include <godot_cpp/classes/animation.hpp>
#include <godot_cpp/classes/animation_library.hpp>
#include <godot_cpp/classes/animation_player.hpp>
#include <godot_cpp/classes/skeleton3d.hpp>
#include <godot_cpp/classes/gltf_state.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/core/class_db.hpp>

using namespace godot;

Ref<StandardMaterial3D> HewnMesh3D::default_material;
std::vector<HewnMesh3D *> HewnMesh3D::all_meshes;

namespace {

std::vector<hewn::Edge> to_edges(const PackedInt32Array &p) {
	std::vector<hewn::Edge> out;
	for (int64_t i = 0; i + 1 < p.size(); i += 2) {
		out.push_back(hewn::Edge(p[i], p[i + 1]));
	}
	return out;
}

std::vector<int> to_vec(const PackedInt32Array &p) {
	std::vector<int> out(p.size());
	for (int64_t i = 0; i < p.size(); i++) {
		out[i] = p[i];
	}
	return out;
}

PackedInt32Array to_packed(const std::vector<int> &v) {
	PackedInt32Array out;
	out.resize(v.size());
	for (size_t i = 0; i < v.size(); i++) {
		out.set(i, v[i]);
	}
	return out;
}

PackedInt32Array edges_to_packed(const std::vector<hewn::Edge> &v) {
	PackedInt32Array out;
	for (const hewn::Edge &e : v) {
		out.push_back(e.a);
		out.push_back(e.b);
	}
	return out;
}

const char *SHAPE_ENUM = "Custom,Cube,Plane,Cylinder,Cone,Sphere,Icosphere,Torus,Pipe,Prism,Stairs,Curved Stairs,Arch,Door,Capsule,Disc,Wedge,Polygon,Poly Shape,Wall,Sweep,Column,Path Stairs,Text,Roof,Rock";

} // namespace

// ------------------------------------------------------------------ static resources

Ref<Material> HewnMesh3D::get_default_material() {
	if (default_material.is_null()) {
		const int S = 64;
		Ref<Image> img = Image::create_empty(S, S, false, Image::FORMAT_RGBA8);
		for (int y = 0; y < S; y++) {
			for (int x = 0; x < S; x++) {
				const bool cell = ((x / (S / 2)) + (y / (S / 2))) % 2 == 0;
				const bool line = (x % (S / 2)) == 0 || (y % (S / 2)) == 0;
				float v = cell ? 0.62f : 0.52f;
				if (line) {
					v = 0.40f;
				}
				img->set_pixel(x, y, Color(v, v, v, 1));
			}
		}
		img->generate_mipmaps();
		Ref<ImageTexture> tex = ImageTexture::create_from_image(img);
		default_material.instantiate();
		default_material->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, tex);
		default_material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
		default_material->set_texture_filter(BaseMaterial3D::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC);
		default_material->set_roughness(0.85f);
	}
	return default_material;
}

void HewnMesh3D::free_static_resources() {
	default_material.unref();
}

// ------------------------------------------------------------------ lifecycle

HewnMesh3D::HewnMesh3D() {
	_regenerate_shape();
}

HewnMesh3D::~HewnMesh3D() {
	all_meshes.erase(std::remove(all_meshes.begin(), all_meshes.end(), this), all_meshes.end());
	if (mesh_cutter) {
		mesh_cutter_count--;
	}
}

void HewnMesh3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (std::find(all_meshes.begin(), all_meshes.end(), this) == all_meshes.end()) {
				all_meshes.push_back(this);
			}
			if (!uv_anchored) {
				uv_last_xf = get_global_transform();
			}
			uv_enter_frame = Engine::get_singleton()->get_process_frames();
			if (!HewnCutter3D::all.empty() || mesh_cutter_count > 0) {
				set_notify_transform(true);
				_cuts_changed(); // (cutters already there)
			}
			if (mesh_cutter) {
				set_notify_transform(true);
				_update_cut_edges();
				_mesh_cut_schedule();
			}
			if (get_mesh().is_null()) {
				rebuild();
			} else if (has_world_uv) {
				// (only the world projected UVs follow where it is: the mesh itself did not change, its revision stays)
				const uint64_t r = revision;
				rebuild();
				revision = r;
			}
			_update_collision();
			_apply_cutter_display();
		} break;
		case NOTIFICATION_EXIT_TREE: {
			all_meshes.erase(std::remove(all_meshes.begin(), all_meshes.end(), this), all_meshes.end());
			if (mesh_cutter) {
				// the meshes it cut get their surface back
				for (const ObjectID &id : mesh_cut_reached) {
					if (HewnMesh3D *m = Object::cast_to<HewnMesh3D>(ObjectDB::get_instance(id))) {
						m->_cuts_changed();
					}
				}
				mesh_cut_reached.clear();
			}
		} break;
		case NOTIFICATION_VISIBILITY_CHANGED: {
			if (collision_only || is_boolean_cutter() || is_brush()) {
				_apply_cutter_display(); // (after Godot's own: shown / hidden as it should be)
			}
			if (mesh_cutter) {
				_mesh_cut_schedule();
			}
		} break;
		case NOTIFICATION_READY: {
			if (has_modifiers()) {
				_on_operand_changed(); // the operands / paths (later siblings too) exist now
			}
		} break;
		case NOTIFICATION_TRANSFORM_CHANGED: {
			if (has_world_uv && !uv_anchored) {
				if (Engine::get_singleton()->get_process_frames() == uv_enter_frame) {
					uv_last_xf = get_global_transform(); // (just made and put in its place)
				} else {
					uv_anchor = uv_last_xf; // (moved: the world UVs stay as they were)
					uv_anchored = true;
				}
			}
			if (has_world_uv) {
				const uint64_t r = revision; // (see ENTER_TREE)
				rebuild();
				revision = r;
			} else if (!bool_watched.empty()) {
				_on_operand_changed(); // the operands moved relative to us
			}
			if (!HewnCutter3D::all.empty() || mesh_cutter_count > 0 || !cut_signature.empty()) {
				_cuts_changed(); // (moved into / out of a cutter)
			}
			if (mesh_cutter) {
				_mesh_cut_schedule();
			}
			if (!follow_curve.is_empty()) {
				follow_changed(); // (the curve's points in its space again)
			}
			emit_signal("geometry_moved");
		} break;
		case NOTIFICATION_CHILD_ORDER_CHANGED: {
			if (csg_model && is_inside_tree()) {
				bool_force = true; // brushes added, removed or reordered
				_on_operand_changed();
			}
		} break;
		case NOTIFICATION_PROCESS: {
			if (mesh_cut_pending && Time::get_singleton()->get_ticks_msec() - mesh_cut_ticks > 250) {
				_mesh_cut_notify();
				if (path_watched.empty()) {
					set_process(false);
				}
			}
			if (path_watched.empty()) {
				break;
			}
			const Transform3D inv = get_global_transform().affine_inverse();
			for (const std::pair<ObjectID, Transform3D> &w : path_watched) {
				Node3D *p = Object::cast_to<Node3D>(ObjectDB::get_instance(w.first));
				if (!p || !p->is_inside_tree() || !(inv * p->get_global_transform()).is_equal_approx(w.second)) {
					_on_operand_changed(); // a path moved (or went away)
					break;
				}
			}
		} break;
		default:
			break;
	}
}

// ------------------------------------------------------------------ shape

std::vector<float> HewnMesh3D::_shape_values() const {
	const std::vector<hewn::shapes::Param> &ps = hewn::shapes::params((hewn::shapes::Type)shape);
	std::vector<float> v;
	for (const hewn::shapes::Param &p : ps) {
		v.push_back(get_shape_param(p.name));
	}
	return v;
}

// Stairs with a cutter (tsitski): over every tread a prism as high as the headroom, so a floor above the
// stairs gets its opening (and moves with them).
void HewnMesh3D::_update_stairs_cutter() {
	const bool want = (shape == hewn::shapes::STAIRS || shape == hewn::shapes::PATH_STAIRS) && get_shape_param("generate_cutter") > 0.5f;
	HewnCutter3D *c = Object::cast_to<HewnCutter3D>(stairs_cutter);
	if (!want) {
		if (c) {
			remove_child(c);
			memdelete(c);
			stairs_cutter = nullptr;
		}
		return;
	}
	if (!c) {
		c = memnew(HewnCutter3D);
		c->set_name("_StairsCutter");
		add_child(c, false, INTERNAL_MODE_BACK);
		stairs_cutter = c;
	}
	const float head = get_shape_param("cutter_headroom");
	std::vector<std::vector<hewn::ops::CutPlane>> parts;
	for (const hewn::Face &F : data.faces) {
		if (F.role != hewn::ROLE_TREAD || F.size() < 3) {
			continue;
		}
		std::vector<Vector2> poly;
		float y = -1e30f;
		for (int v : F.v) {
			poly.push_back(Vector2(data.pos[v].x, data.pos[v].z));
			y = MAX(y, data.pos[v].y);
		}
		float area = 0.0f;
		for (size_t i = 0; i < poly.size(); i++) {
			area += poly[i].cross(poly[(i + 1) % poly.size()]);
		}
		if (std::fabs(area) < 1e-8f) {
			continue;
		}
		if (area < 0.0f) {
			std::reverse(poly.begin(), poly.end());
		}
		std::vector<hewn::ops::CutPlane> planes;
		for (size_t i = 0; i < poly.size(); i++) {
			const Vector2 e = poly[(i + 1) % poly.size()] - poly[i];
			if (e.length() < 1e-7f) {
				continue;
			}
			const Vector3 n = Vector3(e.y, 0.0f, -e.x).normalized();
			planes.push_back({ n, n.dot(Vector3(poly[i].x, 0.0f, poly[i].y)), false });
		}
		planes.push_back({ Vector3(0, 1, 0), y + head, false });
		planes.push_back({ Vector3(0, -1, 0), -(y + 0.01f), false }); // (from just above the tread)
		parts.push_back(planes);
	}
	c->set_custom_parts(parts);
}

void HewnMesh3D::_regenerate_shape() {
	if (shape == hewn::shapes::CUSTOM) {
		return;
	}
	// The faces are rebuilt: each role keeps the material and UV settings its faces had (the most used
	// material of the role); new roles get the most used material of the mesh.
	std::vector<std::unordered_map<int, int>> role_count(hewn::ROLE_COUNT);
	std::vector<hewn::UVParams> role_uvp(hewn::ROLE_COUNT);
	std::unordered_map<int, int> all_count;
	for (const hewn::Face &f : data.faces) {
		all_count[f.material]++;
		if (f.role > 0 && f.role < hewn::ROLE_COUNT) {
			if (role_count[f.role].empty()) {
				role_uvp[f.role] = f.uvp;
			}
			role_count[f.role][f.material]++;
		}
	}
	auto most = [](const std::unordered_map<int, int> &p_count) {
		int best = -1, n = 0;
		for (const std::pair<const int, int> &kv : p_count) {
			if (kv.second > n || (kv.second == n && kv.first < best)) {
				best = kv.first;
				n = kv.second;
			}
		}
		return best;
	};
	const int common = most(all_count);
	// (each face as it was: where it was, which way it faced, its material and UV settings; a new face takes them from
	// the nearest old one of its role facing its way, so each piece keeps its own, not just its role's)
	struct Old {
		Vector3 c, n;
		int material;
		hewn::UVParams uvp;
	};
	std::vector<std::vector<Old>> olds(hewn::ROLE_COUNT);
	AABB extent;
	for (const hewn::Face &f : data.faces) {
		if (f.role > 0 && f.role < hewn::ROLE_COUNT && f.role != hewn::ROLE_PLACED && f.size() >= 3) {
			const Vector3 c = hewn::face_center(data, f);
			olds[f.role].push_back({ c, hewn::face_normal(data, f), f.material, f.uvp });
			extent.expand_to(c);
		}
	}
	_build_shape();
	_update_stairs_cutter();
	for (hewn::Face &f : data.faces) {
		if (f.role == hewn::ROLE_PLACED && f.material < 0) {
			f.material = common >= 0 ? common : 0; // (a surface without a material: the sweep's)
		}
	}
	if (common < 0) {
		selection.clear();
		center_auto_textures();
		return;
	}
	const float span = MAX(1e-3f, extent.size.length());
	const bool by_place = (double)data.faces.size() * (double)MAX((size_t)1, data.faces.size()) < 4e6; // (not for thousands of faces)
	for (hewn::Face &f : data.faces) {
		if (f.role == hewn::ROLE_PLACED && f.material >= 0) {
			continue; // (a placed mesh's own material)
		}
		const bool known = f.role > 0 && f.role != hewn::ROLE_PLACED && f.role < hewn::ROLE_COUNT && !role_count[f.role].empty();
		f.material = known ? most(role_count[f.role]) : common;
		if (known) {
			f.uvp = role_uvp[f.role];
		}
		if (known && by_place && f.size() >= 3) {
			const Vector3 c = hewn::face_center(data, f), nn = hewn::face_normal(data, f);
			const Old *best = nullptr;
			float bd = 1e30f;
			for (const Old &o : olds[f.role]) {
				const float d = c.distance_to(o.c) + (1.0f - nn.dot(o.n)) * span;
				if (d < bd) {
					bd = d;
					best = &o;
				}
			}
			if (best) {
				f.material = best->material;
				f.uvp = best->uvp;
			}
		}
	}
	selection.clear();
	center_auto_textures();
}

// A parametric shape's tiled textures: the middle of the texture on the middle of the faces (Center), the faces
// of one plane together (a staircase's treads: one texture running over them). Only the offset changes, by
// less than a tile; faces with manual or world UVs, stretched / fitted ones are left alone.
void HewnMesh3D::set_world_uv_all(float p_scale) {
	const float sc = p_scale > 1e-6f ? p_scale : 1.0f;
	for (hewn::Face &F : data.faces) {
		if (F.manual_uv) {
			continue;
		}
		F.uvp.world = true;
		F.uvp.fill = hewn::UV_FILL_TILE;
		F.uvp.scale = Vector2(sc, sc);
		F.uvp.offset = Vector2();
		F.uvp.rotation = 0.0f;
	}
	rebuild();
}

namespace {
// Only materials made with automatic UV density opt in. Older materials already
// carry their tiling in UV1 Scale, which also affects their manual UVs.
Ref<Material> density_source(const Ref<Material> &mat) {
	if (mat.is_valid() && mat->has_meta("hewn_tiling_source")) {
		return mat->get_meta("hewn_tiling_source");
	}
	return mat;
}

void update_density(hewn::Mesh &mesh, const TypedArray<Material> &materials, const std::vector<Ref<Material>> &extra = {}) {
	mesh.uv_density.clear();
	auto add = [&](int slot, const Ref<Material> &mat) {
		const Ref<Material> source = density_source(mat);
		if (source.is_null() || !source->has_meta("hw_auto_uv_scale")) return;
		const Variant value = source->get_meta("hw_auto_uv_scale");
		if (value.get_type() != Variant::VECTOR2) return;
		const Vector2 scale = value;
		if (!scale.is_finite() || scale.x <= 0 || scale.y <= 0) return;
		mesh.uv_density.resize(slot + 1, Vector2(1, 1));
		mesh.uv_density[slot] = scale;
	};
	for (int i = 0; i < materials.size(); ++i) add(i, materials[i]);
	for (int i = 0; i < (int)extra.size(); ++i) add(materials.size() + i, extra[i]);
}
} // namespace

void HewnMesh3D::center_auto_textures() {
	if (shape == hewn::shapes::CUSTOM || data.faces.empty()) {
		return;
	}
	std::vector<std::vector<Vector2>> uvs;
	update_density(data, materials);
	hewn::compute_uvs(data, Transform3D(), uvs);
	struct G {
		Vector2 mn = Vector2(1e30f, 1e30f), mx = Vector2(-1e30f, -1e30f);
		Vector2 ms = Vector2(1, 1);
		std::vector<int> faces;
	};
	std::map<std::vector<int64_t>, G> groups;
	for (int f = 0; f < (int)data.faces.size(); f++) {
		const hewn::Face &F = data.faces[f];
		if (F.manual_uv || F.uvp.world || F.uvp.fill != hewn::UV_FILL_TILE || F.size() < 3 || f >= (int)uvs.size()) {
			continue;
		}
		const Vector3 n = hewn::face_normal(data, F).normalized();
		const hewn::UVParams &P = F.uvp;
		const std::vector<int64_t> key = { F.material, F.uv_group, (int64_t)std::llround(n.x * 1000.0f), (int64_t)std::llround(n.y * 1000.0f),
			(int64_t)std::llround(n.z * 1000.0f), (int64_t)std::llround(P.rotation * 100.0f), (int64_t)std::llround(P.scale.x * 10000.0f),
			(int64_t)std::llround(P.scale.y * 10000.0f), (int64_t)std::llround(P.offset.x * 10000.0f), (int64_t)std::llround(P.offset.y * 10000.0f),
			P.flip_u ? 1 : 0, P.flip_v ? 1 : 0, P.swap ? 1 : 0 };
		G &g = groups[key];
		for (const Vector2 &q : uvs[f]) {
			g.mn = g.mn.min(q);
			g.mx = g.mx.max(q);
		}
		Ref<BaseMaterial3D> bm = get_material_for_slot(F.material);
		if (bm.is_valid()) {
			g.ms = Vector2(MAX(1e-6f, bm->get_uv1_scale().x), MAX(1e-6f, bm->get_uv1_scale().y));
		}
		g.faces.push_back(f);
	}
	for (const auto &kv : groups) {
		const G &g = kv.second;
		const Vector2 c = (g.mn + g.mx) * 0.5f * g.ms; // (in tiles)
		const Vector2 frac(c.x - std::floor(c.x), c.y - std::floor(c.y));
		const Vector2 d((0.5f - frac.x) / g.ms.x, (0.5f - frac.y) / g.ms.y);
		for (int f : g.faces) {
			data.faces[f].uvp.offset += d;
		}
	}
}

void HewnMesh3D::_build_shape() {
	_pull_follow_points();
	if (shape == hewn::shapes::POLY_SHAPE) {
		std::vector<Vector3> pts;
		for (int64_t i = 0; i < poly_points.size(); i++) {
			pts.push_back(poly_points[i]);
		}
		const std::vector<float> v = _shape_values();
		hewn::shapes::build_poly(pts, v[0], v[1] > 0.5f, data);
		if (!follow_curve.is_empty() && !pts.empty()) {
			// (following a plan: at the plan's height, raised as it is lifted)
			float y = 0.0f;
			for (const Vector3 &q : pts) {
				y += q.y / (float)pts.size();
			}
			for (Vector3 &q : data.pos) {
				q.y += y;
			}
		}
	} else if (shape == hewn::shapes::WALL && poly_points.size() >= 2) {
		// a wall through its points (drawn with corners, or edited); without points: the plain `length` wall
		std::vector<Vector3> pts;
		for (int64_t i = 0; i < poly_points.size(); i++) {
			pts.push_back(poly_points[i]);
		}
		const std::vector<float> v = _shape_values();
		hewn::shapes::build_wall(pts, v[7] > 0.5f ? -v[1] : v[1], v[2], v[5] > 0.5f, data, (int)v[6]); // (Downward: below the points)
	} else if (shape == hewn::shapes::SWEEP && poly_points.size() >= 2) {
		std::vector<Vector3> pts;
		for (int64_t i = 0; i < poly_points.size(); i++) {
			pts.push_back(poly_points[i]);
		}
		std::vector<Vector2> custom = sweep_profile.is_valid() ? sweep_profile->to_vector() : std::vector<Vector2>();
		hewn::Mesh place, accent;
		if (sweep_mesh.is_valid() && (int)get_shape_param("profile") == 7) {
			_place_mesh(sweep_mesh, place);
		}
		if ((int)get_shape_param("accent_shape") == 8) {
			if (accent_preset.is_valid()) {
				_column_from_preset(accent_preset, accent); // (a column of a preset file: its settings and curves)
			} else if (accent_mesh.is_valid()) {
				_place_mesh(accent_mesh, accent);
			}
		}
		std::vector<int> gaps;
		for (int64_t i = 0; i < path_gaps.size(); i++) {
			gaps.push_back(path_gaps[i]);
		}
		const std::vector<Vector2> accent_custom = shape_profile.is_valid() ? shape_profile->to_vector() : std::vector<Vector2>(); // (the accents' Custom shape)
		hewn::shapes::build_sweep(pts, _shape_values(), data, &custom, &place, &accent, &gaps, &accent_custom, &profile_frame);
	} else if (shape == hewn::shapes::PATH_STAIRS && poly_points.size() >= 2) {
		std::vector<Vector3> pts;
		for (int64_t i = 0; i < poly_points.size(); i++) {
			pts.push_back(poly_points[i]);
		}
		hewn::shapes::build_path_stairs(pts, _shape_values(), data); // (flights and landings: closed pieces of their own)
	} else if (shape == hewn::shapes::COLUMN) {
		std::vector<float> v = _shape_values();
		const bool flip = v.back() > 0.5f;
		hewn::shapes::build_column(v, base_profile.is_valid() ? base_profile->to_vector() : std::vector<Vector2>(),
				shaft_profile.is_valid() ? shaft_profile->to_vector() : std::vector<Vector2>(), top_profile.is_valid() ? top_profile->to_vector() : std::vector<Vector2>(), data);
		// (centered like the other shapes: on its bounding box)
		Vector3 mn, mx;
		for (size_t i = 0; i < data.pos.size(); i++) {
			mn = i ? mn.min(data.pos[i]) : data.pos[i];
			mx = i ? mx.max(data.pos[i]) : data.pos[i];
		}
		const Vector3 c = (mn + mx) * 0.5f;
		column_center = c;
		for (Vector3 &p : data.pos) {
			p -= c;
		}
		if (flip) {
			for (hewn::Face &f : data.faces) {
				f.reverse();
			}
		}
		hewn::weld_by_distance(data, 1e-5f);
	} else if (shape == hewn::shapes::TEXT) {
		_build_text();
	} else if (shape == hewn::shapes::ROOF) {
		std::vector<Vector3> pts;
		for (int64_t i = 0; i < poly_points.size(); i++) {
			pts.push_back(poly_points[i]);
		}
		if (pts.size() < 3) {
			pts = { Vector3(-3, 0, -2), Vector3(3, 0, -2), Vector3(3, 0, 2), Vector3(-3, 0, 2) }; // (no outline: a plain one)
		}
		const std::vector<Vector2> rp = shape_profile.is_valid() ? shape_profile->to_vector() : std::vector<Vector2>();
		hewn::ops::ProfileFrame fr;
		std::vector<int> sides;
		for (int64_t i = 0; i < roof_sides.size(); i++) {
			sides.push_back(roof_sides[i]);
		}
		hewn::shapes::build_roof(pts, _shape_values(), data, rp.empty() ? nullptr : &rp, &fr, &sides, &roof_gables);
		profile_frame = fr;
	} else if (shape_profile.is_valid() && (shape == hewn::shapes::DOOR || shape == hewn::shapes::ARCH || shape == hewn::shapes::WEDGE)) {
		hewn::shapes::build_with_profile((hewn::shapes::Type)shape, _shape_values(), shape_profile->to_vector(), data);
		hewn::shapes::shape_profile_frame((hewn::shapes::Type)shape, _shape_values(), shape_profile->to_vector(), profile_frame);
	} else {
		hewn::shapes::build((hewn::shapes::Type)shape, _shape_values(), data);
	}
}

void HewnMesh3D::set_shape(int p_shape) {
	p_shape = CLAMP(p_shape, 0, (int)hewn::shapes::TYPE_MAX - 1);
	if (p_shape == shape) {
		return;
	}
	shape = p_shape;
	if (shape != hewn::shapes::CUSTOM) {
		_regenerate_shape();
		rebuild();
	}
	notify_property_list_changed();
}

int HewnMesh3D::get_shape() const {
	return shape;
}

void HewnMesh3D::set_shape_params(const Dictionary &p_params) {
	shape_params = p_params.duplicate();
	if (shape != hewn::shapes::CUSTOM) {
		_regenerate_shape();
		rebuild();
	}
}

Dictionary HewnMesh3D::get_shape_params() const {
	return shape_params;
}

void HewnMesh3D::_on_profile_changed() {
	if (shape == hewn::shapes::COLUMN || shape == hewn::shapes::SWEEP || shape == hewn::shapes::DOOR || shape == hewn::shapes::ARCH || shape == hewn::shapes::WEDGE || shape == hewn::shapes::ROOF) {
		_regenerate_shape();
		rebuild();
	}
}

#define HW_PROFILE_SETTER(m_name)                                                          \
	void HewnMesh3D::set_##m_name(const Ref<HewnProfile> &p_profile) {                  \
		const Callable c = callable_mp(this, &HewnMesh3D::_on_profile_changed);       \
		if (m_name.is_valid() && m_name->is_connected("changed", c)) {                     \
			m_name->disconnect("changed", c);                                              \
		}                                                                                  \
		m_name = p_profile;                                                                \
		if (m_name.is_valid()) {                                                           \
			m_name->connect("changed", c);                                                 \
		}                                                                                  \
		_on_profile_changed();                                                             \
	}
HW_PROFILE_SETTER(base_profile)
HW_PROFILE_SETTER(shaft_profile)
HW_PROFILE_SETTER(top_profile)
HW_PROFILE_SETTER(sweep_profile)
HW_PROFILE_SETTER(shape_profile)

void HewnMesh3D::make_profiles_editable() {
	if (shape == hewn::shapes::COLUMN) {
		if (base_profile.is_null()) {
			set_base_profile(HewnProfile::make_preset("base", (int)get_shape_param("base_style")));
		}
		if (shaft_profile.is_null()) {
			set_shaft_profile(HewnProfile::make_preset("shaft", (int)get_shape_param("shaft_style")));
		}
		if (top_profile.is_null()) {
			set_top_profile(HewnProfile::make_preset("top", (int)get_shape_param("top_style")));
		}
	} else if (shape == hewn::shapes::SWEEP && sweep_profile.is_null()) {
		Ref<HewnProfile> p;
		p.instantiate();
		p->set_points(PackedVector2Array({ Vector2(0, 0), Vector2(1, 0), Vector2(1, 0.6f), Vector2(0.6f, 1), Vector2(0, 1) }));
		set_sweep_profile(p);
		set_shape_param("profile", 6);
	}
	notify_property_list_changed();
}

// The followed curve's first spline (a Hewn curve's samples, a Path3D's baked points) in this mesh's space, as its
// points. False: it follows none (or it is not there).
bool HewnMesh3D::_pull_follow_points() {
	if (follow_curve.is_empty() || !is_inside_tree() ||
			(shape != hewn::shapes::WALL && shape != hewn::shapes::SWEEP && shape != hewn::shapes::PATH_STAIRS && shape != hewn::shapes::POLY_SHAPE && shape != hewn::shapes::ROOF)) {
		return false;
	}
	Path3D *p = Object::cast_to<Path3D>(get_node_or_null(follow_curve));
	if (!p || !p->is_inside_tree()) {
		return false;
	}
	const Transform3D to_me = get_global_transform().affine_inverse() * p->get_global_transform() * Transform3D(Basis(), Vector3(0, follow_lift, 0));
	PackedVector3Array pts;
	bool cyclic = false;
	if (HewnCurve3D *hc = Object::cast_to<HewnCurve3D>(p)) {
		for (const Vector3 &q : hc->sampled_points(0)) {
			pts.push_back(to_me.xform(q));
		}
		cyclic = !hc->get_splines_const().empty() && hc->get_splines_const()[0].cyclic;
	} else if (p->get_curve().is_valid()) {
		const PackedVector3Array b = p->get_curve()->get_baked_points();
		for (int64_t i = 0; i < b.size(); i++) {
			pts.push_back(to_me.xform(b[i]));
		}
		cyclic = p->get_curve()->is_closed();
	}
	const bool outline = shape == hewn::shapes::POLY_SHAPE || shape == hewn::shapes::ROOF; // (a closed outline of its own)
	if (cyclic && pts.size() >= 3 && !outline) {
		pts.push_back(pts[0]); // (a loop: back to its start, as a wall ring drawn round)
	}
	if (outline && pts.size() >= 3 && pts[0].distance_to(pts[pts.size() - 1]) < 1e-4f) {
		pts.remove_at(pts.size() - 1);
	}
	if (pts.size() < 2) {
		return false;
	}
	poly_points = pts;
	return true;
}

void HewnMesh3D::set_follow_curve(const NodePath &p_path) {
	follow_curve = p_path;
	if (is_inside_tree()) {
		follow_changed();
	}
}

void HewnMesh3D::follow_changed() {
	if (_pull_follow_points()) {
		_regenerate_shape();
		rebuild();
	}
}

void HewnMesh3D::set_poly_points(const PackedVector3Array &p_points) {
	poly_points = p_points;
	if (shape == hewn::shapes::POLY_SHAPE || shape == hewn::shapes::WALL || shape == hewn::shapes::SWEEP || shape == hewn::shapes::PATH_STAIRS || shape == hewn::shapes::ROOF) {
		_regenerate_shape();
		rebuild();
	}
}

PackedVector3Array HewnMesh3D::get_poly_points() const {
	return poly_points;
}

void HewnMesh3D::set_roof_sides(const PackedInt32Array &p_sides) {
	roof_sides = p_sides;
	if (shape == hewn::shapes::ROOF) {
		_regenerate_shape();
		rebuild();
	}
}

PackedInt32Array HewnMesh3D::get_roof_gable_sides() const {
	PackedInt32Array out;
	for (int i : roof_gables) {
		out.push_back(i);
	}
	return out;
}

void HewnMesh3D::set_shape_param(const String &p_name, float p_value) {
	if (shape == hewn::shapes::COLUMN && (p_name == "base_style" || p_name == "shaft_style" || p_name == "top_style") &&
			(int)get_shape_param(p_name) != (int)p_value) {
		// a part's style chosen: its curve (when it has one of its own) becomes that style's
		const String part = p_name.get_slicec('_', 0);
		const Ref<HewnProfile> cur = part == "base" ? base_profile : part == "shaft" ? shaft_profile : top_profile;
		if (cur.is_valid()) {
			const Ref<HewnProfile> np = HewnProfile::make_preset(part, (int)p_value);
			if (part == "base") {
				set_base_profile(np);
			} else if (part == "shaft") {
				set_shaft_profile(np);
			} else {
				set_top_profile(np);
			}
		}
	}
	shape_params[p_name] = p_value;
	if (shape != hewn::shapes::CUSTOM) {
		_regenerate_shape();
		rebuild();
		for (const hewn::shapes::Param &p : hewn::shapes::params((hewn::shapes::Type)shape)) {
			if (p_name == p.name && (p.is_int && (p.options || p.is_toggle()))) {
				notify_property_list_changed(); // (other parameters may show / hide)
			}
		}
	}
}

float HewnMesh3D::get_shape_param(const String &p_name) const {
	for (const hewn::shapes::Param &p : hewn::shapes::params((hewn::shapes::Type)shape)) {
		if (p_name == p.name) {
			const char *old = hewn::shapes::param_fallback((hewn::shapes::Type)shape, p.name);
			if (!shape_params.has(p_name) && old && shape_params.has(old)) {
				return (float)(double)shape_params[old];
			}
			return (float)(double)shape_params.get(p_name, p.def);
		}
	}
	return (float)(double)shape_params.get(p_name, 0.0);
}

bool HewnMesh3D::_set(const StringName &p_name, const Variant &p_value) {
	const String n = p_name;
	if (n.begins_with("surface_material_override/")) {
		// a material dropped on it in the 3D view (or set there in the Inspector): into its material list, in the
		// slot of that surface's faces
		const int s = n.get_slicec('/', 1).to_int();
		const hewn::BuildOut &b = get_shown_build();
		if (s >= 0 && s < (int)b.surfaces.size()) {
			const int slot = b.surfaces[s].material;
			TypedArray<Material> mats = materials.duplicate();
			while (mats.size() <= slot) {
				mats.push_back(Ref<Material>());
			}
			mats[slot] = p_value;
			set_materials(mats);
			return true;
		}
	}
	if (n.begins_with("shape_") && n != "shape_params" && n != "shape_profile" && n != "shape_text" && n != "shape_font") {
		set_shape_param(n.substr(6), p_value.get_type() == Variant::BOOL ? ((bool)p_value ? 1.0f : 0.0f) : (float)(double)p_value);
		return true;
	}
	return false;
}

bool HewnMesh3D::_get(const StringName &p_name, Variant &r_ret) const {
	const String n = p_name;
	if (n.begins_with("surface_material_override/")) {
		const int s = n.get_slicec('/', 1).to_int();
		const hewn::BuildOut &b = get_shown_build();
		if (s >= 0 && s < (int)b.surfaces.size()) {
			const int slot = b.surfaces[s].material;
			r_ret = slot < materials.size() ? materials[slot] : Variant(Ref<Material>());
			return true;
		}
	}
	if (n.begins_with("shape_") && n != "shape_params" && n != "shape_profile" && n != "shape_text" && n != "shape_font") {
		const String key = n.substr(6);
		for (const hewn::shapes::Param &p : hewn::shapes::params((hewn::shapes::Type)shape)) {
			if (key == p.name) {
				const float v = get_shape_param(key);
				r_ret = p.is_toggle() ? Variant(v > 0.5f) : p.is_int ? Variant((int64_t)std::lround(v)) : Variant(v);
				return true;
			}
		}
	}
	return false;
}

void HewnMesh3D::_get_property_list(List<PropertyInfo> *p_list) const {
	const std::vector<hewn::shapes::Param> &ps = hewn::shapes::params((hewn::shapes::Type)shape);
	if (ps.empty()) {
		return;
	}
	p_list->push_back(PropertyInfo(Variant::NIL, "Shape Parameters", PROPERTY_HINT_NONE, "shape_", PROPERTY_USAGE_GROUP));
	const std::vector<float> values = _shape_values();
	for (const hewn::shapes::Param &p : ps) {
		if (!hewn::shapes::param_shown((hewn::shapes::Type)shape, values, p.name)) {
			continue;
		}
		if (p.options) {
			p_list->push_back(PropertyInfo(Variant::INT, String("shape_") + p.name, PROPERTY_HINT_ENUM, p.options, PROPERTY_USAGE_EDITOR));
			continue;
		}
		if (p.is_toggle()) {
			p_list->push_back(PropertyInfo(Variant::BOOL, String("shape_") + p.name, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_EDITOR));
			continue;
		}
		const String range = String::num(p.min) + "," + String::num(p.max) + "," + (p.is_int ? "1" : "0.001") + ",or_greater";
		p_list->push_back(PropertyInfo(p.is_int ? Variant::INT : Variant::FLOAT, String("shape_") + p.name, PROPERTY_HINT_RANGE, range, PROPERTY_USAGE_EDITOR));
	}
}

void HewnMesh3D::_validate_property(PropertyInfo &p_property) const {
	// The mesh is rebuilt from mesh_data; materials come from the `materials` slots.
	if (p_property.name == StringName("mesh") || String(p_property.name).begins_with("surface_material_override/")) {
		p_property.usage = PROPERTY_USAGE_NONE;
	}
	// the profiles of the shape it is (others are still saved, but not shown)
	const String pn = p_property.name;
	if ((pn == "base_profile" || pn == "shaft_profile" || pn == "top_profile") && shape != hewn::shapes::COLUMN) {
		p_property.usage = PROPERTY_USAGE_STORAGE;
	}
	if (pn == "shape_profile" && shape != hewn::shapes::DOOR && shape != hewn::shapes::ARCH && shape != hewn::shapes::WEDGE && shape != hewn::shapes::SWEEP && shape != hewn::shapes::ROOF) {
		p_property.usage = PROPERTY_USAGE_STORAGE;
	}
	if ((pn == "shape_text" || pn == "shape_font") && shape != hewn::shapes::TEXT) {
		p_property.usage = PROPERTY_USAGE_STORAGE;
	}
	if ((pn == "sweep_profile" || pn == "sweep_mesh" || pn == "accent_mesh" || pn == "accent_preset") && shape != hewn::shapes::SWEEP) {
		p_property.usage = PROPERTY_USAGE_STORAGE;
	}
	if ((pn == "follow_curve" || pn == "follow_lift") && shape != hewn::shapes::WALL && shape != hewn::shapes::SWEEP && shape != hewn::shapes::PATH_STAIRS && shape != hewn::shapes::POLY_SHAPE && shape != hewn::shapes::ROOF) {
		p_property.usage = PROPERTY_USAGE_STORAGE;
	}
	if (pn == "collision_mode") {
		// (Primitive only for a parametric box / cylinder / sphere / capsule)
		p_property.hint_string = String("None:0,Trimesh:1,Convex:2,Simplified Convex:3,Multiple Convex:4,Box:5,Capsule:6,Cylinder:7,Sphere:8,") +
				(can_primitive_collision() || collision_mode == COLLISION_PRIMITIVE ? "Primitive:9," : "") + "Simplified Trimesh:10";
	}
	if ((pn == "collision_ratio" && collision_mode != COLLISION_SIMPLIFIED_TRIMESH) || (pn == "collision_max_pieces" && collision_mode != COLLISION_MULTIPLE_CONVEX) ||
			(pn == "collision_axis" && collision_mode != COLLISION_CAPSULE && collision_mode != COLLISION_CYLINDER)) {
		p_property.usage = PROPERTY_USAGE_STORAGE;
	}
}

// ------------------------------------------------------------------ build

void HewnMesh3D::commit(bool p_geometry_edit, bool p_notify_shape) {
	HW_PROF("commit");
	if (p_geometry_edit && shape != hewn::shapes::CUSTOM) {
		shape = hewn::shapes::CUSTOM;
		_shape_lost();
		if (p_notify_shape) {
			notify_property_list_changed();
		}
	}
	if (p_geometry_edit) {
		_uv_lock_apply();
	}
	rebuild();
}

void HewnMesh3D::commit_positions() {
	HW_PROF("commit_positions");
	size_t corners = 0;
	for (const hewn::Face &F : data.faces) {
		corners += F.v.size() * (F.double_sided ? 2 : 1);
	}
	size_t built = 0;
	for (const hewn::SurfaceOut &S : last_build.surfaces) {
		built += S.src_face.size();
	}
	if (has_eval && has_heavy_modifiers()) {
		commit_interactive(); // (the modifiers again, but not the heavy ones until the change ends)
		return;
	}
	// (the faces as they were built, nothing else changing with the positions)
	if (has_eval || uv_lock_on || last_build.face_tris.size() != data.faces.size() || built != corners || shown_array_mesh.is_null() ||
			get_mesh() != shown_array_mesh) {
		if (HwProfScope::on()) {
			std::printf("PROF fallback eval=%d lock=%d hide=%d tris=%d built=%d/%d mesh=%d\n", (int)has_eval, (int)uv_lock_on, (int)hiding_faces,
					(int)(last_build.face_tris.size() == data.faces.size()), (int)built, (int)corners, (int)(get_mesh() == shown_array_mesh));
			std::fflush(stdout);
		}
		commit(true);
		positions_pending = false;
		return;
	}
	if (shape != hewn::shapes::CUSTOM) {
		shape = hewn::shapes::CUSTOM;
		_shape_lost();
		notify_property_list_changed();
	}
	revision++;
	HW_PROF_BEGIN(cp_pos);
	hewn::build_positions_only(data, uv_transform(), last_build);
	HW_PROF_END(cp_pos, "cp positions");
	HW_PROF_BEGIN(cp_fill);
	shown_array_mesh->clear_surfaces();
	_fill_array_mesh(shown_array_mesh, last_build, !Engine::get_singleton()->is_editor_hint(), &data);
	HW_PROF_END(cp_fill, "cp fill");
	update_gizmos();
	positions_pending = true;
	if (hotspot_auto && !hs_running) {
		_hotspot_auto_check(); // (a drag of its points: hotspotted when it ends, not only at the next whole rebuild)
	}
}

bool HewnMesh3D::dyntopo_refine(const Vector3 &p_center, float p_radius, float p_max_len, bool p_subdivide, bool p_collapse) {
	const bool changed = hewn::ops::dyntopo_refine(data, p_center, p_radius, p_max_len, p_subdivide, p_collapse);
	if (changed) {
		hewn::remove_unused_vertices(data, &selection);
		commit(true);
	}
	return changed;
}

void HewnMesh3D::finish_positions() {
	if (positions_pending) {
		positions_pending = false;
		interactive_light = false;
		commit(true);
	}
}

bool HewnMesh3D::has_heavy_modifiers() const {
	for (int64_t i = 0; i < modifiers.size(); i++) {
		Ref<HewnModifier> m = modifiers[i];
		if (m.is_valid() && m->is_enabled() && m->is_heavy()) {
			return true;
		}
	}
	return false;
}

void HewnMesh3D::commit_interactive() {
	if (!has_heavy_modifiers()) {
		commit(true);
		return;
	}
	interactive_light = true;
	commit(true);
	positions_pending = true; // (rebuild() cleared it: finish_positions() applies them all)
}

void HewnMesh3D::uv_lock_begin() {
	uv_lock_on = true;
	uv_lock_originals.clear();
	uv_lock_pos = data.pos;
	uv_lock_faces.clear();
	for (const hewn::Face &F : data.faces) {
		uv_lock_faces.push_back(F.v);
	}
	hewn::compute_uvs(data, uv_transform(), uv_lock_uvs);
}

void HewnMesh3D::uv_lock_end() {
	uv_lock_on = false;
	uv_lock_originals.clear();
	uv_lock_pos.clear();
	uv_lock_faces.clear();
	uv_lock_uvs.clear();
}

void HewnMesh3D::_uv_lock_apply() {
	if (!uv_lock_on || data.faces.size() != uv_lock_faces.size()) {
		return; // (other faces now: an extrusion, a cut...)
	}
	const Transform3D xf = uv_transform();
	for (int f = 0; f < (int)data.faces.size(); f++) {
		hewn::Face &F = data.faces[f];
		if (F.v != uv_lock_faces[f] || f >= (int)uv_lock_uvs.size()) {
			continue;
		}
		bool moved = false;
		for (int v : F.v) {
			moved = moved || v >= (int)uv_lock_pos.size() || !data.pos[v].is_equal_approx(uv_lock_pos[v]);
		}
		// A drag can return to zero before release. Undo the previous preview's UV fit
		// exactly, including manual mapping and projection groups.
		if (moved) {
			auto entry = uv_lock_originals.try_emplace(f);
			if (entry.second) {
				entry.first->second = { F.uvp, F.uv_group, F.manual_uv, F.uv };
			}
			hewn::set_face_uvs(data, f, xf, uv_lock_uvs[f]);
		} else if (auto it = uv_lock_originals.find(f); it != uv_lock_originals.end()) {
			F.uvp = it->second.params;
			F.uv_group = it->second.group;
			F.manual_uv = it->second.manual;
			F.uv = std::move(it->second.uv);
			uv_lock_originals.erase(it);
		}
	}
}

void HewnMesh3D::set_faces_hidden(const PackedInt32Array &p_faces, bool p_hidden) {
	for (int f : to_vec(p_faces)) {
		if (f >= 0 && f < (int)data.faces.size()) {
			data.faces[f].hidden = p_hidden;
		}
	}
	rebuild();
}

void HewnMesh3D::set_faces_double_sided(const PackedInt32Array &p_faces, bool p_on) {
	for (int f : to_vec(p_faces)) {
		if (f >= 0 && f < (int)data.faces.size()) {
			data.faces[f].double_sided = p_on;
		}
	}
	rebuild();
}

bool HewnMesh3D::is_face_double_sided(int p_face) const {
	return p_face >= 0 && p_face < (int)data.faces.size() && data.faces[p_face].double_sided;
}

bool HewnMesh3D::is_face_hidden(int p_face) const {
	return p_face >= 0 && p_face < (int)data.faces.size() && data.faces[p_face].hidden;
}

void HewnMesh3D::set_hiding_faces(bool p_on) {
	if (hiding_faces == p_on) {
		return;
	}
	hiding_faces = p_on;
	bool any = false;
	for (const hewn::Face &F : data.faces) {
		any = any || F.hidden;
	}
	if (any) {
		rebuild();
	}
}

// Automatic projection uses tiles per meter. World UV recentering also needs the
// period of the material transform, independently of the projection density.
void HewnMesh3D::_update_uv_periods() {
	const Callable cb = callable_mp(this, &HewnMesh3D::_on_period_material_changed);
	for (const Ref<Material> &m : period_materials) {
		if (m.is_valid() && m->is_connected("changed", cb)) {
			m->disconnect("changed", cb);
		}
	}
	period_materials.clear();
	data.uv_period.clear();
	update_density(data, materials);
	if (!has_world_uv && data.uv_density.empty()) {
		return;
	}
	int slots = materials.size();
	if (has_world_uv) {
		for (const hewn::Face &f : data.faces) {
			slots = MAX(slots, f.material + 1);
		}
		data.uv_period.resize(slots, Vector2(1, 1));
	}
	auto watch = [&](const Ref<Material> &m) {
		if (m.is_valid() && !m->is_connected("changed", cb)) {
			m->connect("changed", cb);
			period_materials.push_back(m);
		}
	};
	for (int s = 0; s < slots; s++) {
		Ref<Material> m = get_material_for_slot(s);
		const Ref<Material> source = density_source(m);
		if (source.is_valid() && source->has_meta("hw_auto_uv_scale")) {
			watch(source);
		}
		if (!has_world_uv) {
			continue;
		}
		watch(m);
		Ref<BaseMaterial3D> bm = m;
		if (bm.is_valid()) {
			const Vector3 sc = bm->get_uv1_scale();
			data.uv_period[s] = bm->get_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR) || std::fabs(sc.x) < 1e-6f || std::fabs(sc.y) < 1e-6f
					? Vector2()
					: Vector2(1.0f / std::fabs(sc.x), 1.0f / std::fabs(sc.y));
		} else if (m.is_valid()) {
			data.uv_period[s] = Vector2(); // (a shader of its own: its scale is unknown, nothing moved)
		}
	}
}

void HewnMesh3D::_on_period_material_changed() {
	const auto old = data.uv_period;
	const auto old_density = data.uv_density;
	_update_uv_periods();
	if (data.uv_period != old || data.uv_density != old_density) {
		rebuild();
	}
}

void HewnMesh3D::rebuild() {
	HW_PROF("rebuild");
	if (hotspot_auto && !hs_running) {
		_hotspot_auto_check();
	}
	positions_pending = false;
	revision++;
	HW_PROF_BEGIN(rb_val);
	hewn::validate(data);
	hewn::clean_wires(data);
	_weights_keep();
	HW_PROF_END(rb_val, "rb validate");
	has_world_uv = false;
	for (const hewn::Face &f : data.faces) {
		if (f.uvp.world && !f.manual_uv) {
			has_world_uv = true;
			break;
		}
	}
	if (has_world_uv) {
		set_notify_transform(true); // (never turned off: VisualInstance3D needs it to move the render instance)
	}
	if (is_inside_tree() && !uv_anchored) {
		uv_last_xf = get_global_transform();
	}
	const Transform3D xf = uv_transform();
	if (has_world_uv) {
		hewn::update_paraxial_axes(data, xf);
	}
	_update_uv_periods();
	has_eval = has_modifiers();
	HW_PROF_BEGIN(rb_build);
	hewn::build_mesh(data, xf, last_build, hiding_faces, has_eval ? nullptr : _lightmap_uvs(data));
	HW_PROF_END(rb_build, "rb build_mesh");
	// Editing (picking, UVs) works on `data`; what is shown includes the modifiers.
	const hewn::BuildOut *shown = &last_build;
	const hewn::Mesh *shown_mesh = &data;
	if (has_eval) {
		eval_mesh = evaluated_mesh();
		hewn::build_mesh(eval_mesh, xf, eval_build, hiding_faces, _lightmap_uvs(eval_mesh));
		shown = &eval_build;
		shown_mesh = &eval_mesh;
	} else {
		eval_mesh = hewn::Mesh();
		eval_build = hewn::BuildOut();
	}

	// The same ArrayMesh is refilled: a new one (set_mesh) would make the inspector rebuild itself and
	// fold the sub-resource being edited (a modifier field changed -> its section closed).
	Ref<ArrayMesh> am = shown_array_mesh;
	const bool reuse = am.is_valid() && get_mesh() == am;
	const int surfaces_before = reuse ? am->get_surface_count() : -1;
	if (reuse) {
		am->clear_surfaces();
	} else {
		am.instantiate();
		shown_array_mesh = am;
	}
	HW_PROF_BEGIN(rb_fill);
	_fill_array_mesh(am, *shown, !Engine::get_singleton()->is_editor_hint(), shown_mesh); // (tool faces are seen in the editor only)
	HW_PROF_END(rb_fill, "rb fill array mesh");
	if (!reuse) {
		set_mesh(am);
	} else if (am->get_surface_count() != surfaces_before) {
		notify_property_list_changed(); // (the surface material override slots)
	}
	HW_PROF_BEGIN(rb_col);
	_update_collision(shown, shown_mesh);
	HW_PROF_END(rb_col, "rb collision");
	update_gizmos();
	if (mesh_cutter) {
		std::unordered_map<uint64_t, int> uses;
		for (const hewn::Face &F : data.faces) {
			for (int i = 0; i < F.size(); i++) {
				uses[hewn::ekey(F.v[i], F.v[(i + 1) % F.size()])]++;
			}
		}
		bool closed = !data.faces.empty();
		for (const auto &kv : uses) {
			closed = closed && kv.second == 2;
		}
		if (closed != mesh_cut_closed) {
			mesh_cut_closed = closed;
			update_configuration_warnings(); // (the warning in the scene tree)
		}
		_update_cut_edges();
		_mesh_cut_schedule();
	}
	emit_signal("mesh_changed");
}

const std::vector<std::vector<Vector2>> *HewnMesh3D::_lightmap_uvs(const hewn::Mesh &p_mesh) {
	bool manual = false;
	for (const hewn::Face &F : p_mesh.faces) {
		if (!F.uv2.empty() && F.uv2.size() == F.v.size()) {
			manual = true;
			break;
		}
	}
	if (manual) {
		// the UV2 made by hand (the UV editor): those faces keep it, the others the lightmap's (or none)
		const std::vector<std::vector<Vector2>> *aut = nullptr;
		if (lightmap_uv2) {
			hewn::Mesh plain = p_mesh;
			for (hewn::Face &F : plain.faces) {
				F.uv2.clear();
			}
			const uint64_t h = hewn::lightmap_hash(plain, lightmap_texel);
			if (h != uv2_hash || uv2_faces.size() != plain.faces.size()) {
				std::vector<char> skip(plain.faces.size(), 0);
				uv2_size = hewn::lightmap_unwrap(plain, lightmap_texel, skip, uv2_faces);
				uv2_hash = h;
			}
			aut = &uv2_faces;
		}
		manual_uv2.resize(p_mesh.faces.size());
		for (size_t f = 0; f < p_mesh.faces.size(); f++) {
			const hewn::Face &F = p_mesh.faces[f];
			if (!F.uv2.empty() && F.uv2.size() == F.v.size()) {
				manual_uv2[f] = F.uv2;
			} else if (aut && f < aut->size() && (*aut)[f].size() == F.v.size()) {
				manual_uv2[f] = (*aut)[f];
			} else {
				manual_uv2[f].assign(F.v.size(), Vector2());
			}
		}
		return &manual_uv2;
	}
	if (!lightmap_uv2) {
		return nullptr;
	}
	const uint64_t h = hewn::lightmap_hash(p_mesh, lightmap_texel);
	if (h != uv2_hash || uv2_faces.size() != p_mesh.faces.size()) {
		std::vector<char> skip(p_mesh.faces.size(), 0);
		for (size_t f = 0; f < skip.size(); f++) {
			skip[f] = !tool_of(get_material_for_slot(p_mesh.faces[f].material)).is_empty(); // (not drawn in the game)
		}
		uv2_size = hewn::lightmap_unwrap(p_mesh, lightmap_texel, skip, uv2_faces);
		uv2_hash = h;
	}
	return &uv2_faces;
}

namespace {
// float -> IEEE half (the custom channels' half formats)
uint16_t hw_half(float p_v) {
	uint32_t x;
	memcpy(&x, &p_v, 4);
	const uint32_t sign = (x >> 16) & 0x8000u;
	int32_t e = (int32_t)((x >> 23) & 0xff) - 127 + 15;
	uint32_t mant = x & 0x7fffffu;
	if (e <= 0) {
		return (uint16_t)sign; // (too small: zero)
	}
	if (e >= 31) {
		return (uint16_t)(sign | 0x7c00u); // (too big: infinity)
	}
	return (uint16_t)(sign | ((uint32_t)e << 10) | (mant >> 13));
}
} // namespace

void HewnMesh3D::set_custom_formats(const PackedInt32Array &p_formats) {
	for (int i = 0; i < 4; i++) {
		custom_formats[i] = i < p_formats.size() ? CLAMP(p_formats[i], -1, 7) : -1;
	}
	rebuild();
}

PackedInt32Array HewnMesh3D::get_custom_formats() const {
	PackedInt32Array out;
	for (int i = 0; i < 4; i++) {
		out.push_back(custom_formats[i]);
	}
	return out;
}

// Paints CUSTOM<channel> of the corners of the given vertices (all faces: empty) with the value.
void HewnMesh3D::set_custom_value(int p_channel, const PackedInt32Array &p_verts, const Color &p_value) {
	ERR_FAIL_INDEX(p_channel, 4);
	std::vector<char> on(data.pos.size(), p_verts.is_empty() ? 1 : 0);
	for (int64_t i = 0; i < p_verts.size(); i++) {
		if (p_verts[i] >= 0 && p_verts[i] < (int)on.size()) {
			on[p_verts[i]] = 1;
		}
	}
	for (hewn::Face &F : data.faces) {
		for (int i = 0; i < F.size(); i++) {
			if (!on[F.v[i]]) {
				continue;
			}
			if (F.cust.size() != F.v.size() * 4) {
				F.cust.assign(F.v.size() * 4, Color(0, 0, 0, 0));
			}
			F.cust[i * 4 + p_channel] = p_value;
		}
	}
	if (custom_formats[p_channel] < 0) {
		custom_formats[p_channel] = 7; // (RGBA float until another one is chosen)
	}
	commit(false);
}

void HewnMesh3D::_fill_array_mesh(const Ref<ArrayMesh> &am, const hewn::BuildOut &p_build, bool p_skip_tools, const hewn::Mesh *p_src) const {
	bool any_uv2 = false;
	const bool skinned = p_src && !p_src->weights.empty() && p_src->weights.size() == p_src->pos.size();
	for (const hewn::SurfaceOut &s : p_build.surfaces) {
		if (s.indices.empty()) {
			continue;
		}
		if (p_skip_tools && !tool_of(get_material_for_slot(s.material)).is_empty()) {
			continue;
		}
		PackedVector3Array v, n;
		PackedFloat32Array t;
		PackedVector2Array uv;
		PackedColorArray c;
		PackedInt32Array idx;
		// (the curves painting near it: their paint over the colors, shown and baked, not stored in the mesh)
		std::vector<Color> s_colors = s.colors, s_customs = s.customs;
		int curve_channels = 0;
		if (!HewnCurve3D::all.empty() && is_inside_tree() && !has_meta("_hw_curve_mesh")) {
			HewnCurve3D::paint_vertices(get_global_transform(), s.verts, s_colors, s_customs, curve_channels);
		}
		v.resize(s.verts.size());
		n.resize(s.normals.size());
		uv.resize(s.uvs.size());
		c.resize(s_colors.size());
		t.resize(s.tangents.size());
		idx.resize(s.indices.size());
		memcpy(v.ptrw(), s.verts.data(), sizeof(Vector3) * s.verts.size());
		memcpy(n.ptrw(), s.normals.data(), sizeof(Vector3) * s.normals.size());
		memcpy(uv.ptrw(), s.uvs.data(), sizeof(Vector2) * s.uvs.size());
		memcpy(c.ptrw(), s_colors.data(), sizeof(Color) * s_colors.size());
		memcpy(t.ptrw(), s.tangents.data(), sizeof(float) * s.tangents.size());
		memcpy(idx.ptrw(), s.indices.data(), sizeof(int) * s.indices.size());
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = v;
		arrays[Mesh::ARRAY_NORMAL] = n;
		arrays[Mesh::ARRAY_TANGENT] = t;
		arrays[Mesh::ARRAY_TEX_UV] = uv;
		// (no colors painted: no color array at all - shaders read white, as with it)
		bool painted = false;
		for (const Color &col : s_colors) {
			if (col.r != 1.0f || col.g != 1.0f || col.b != 1.0f || col.a != 1.0f) {
				painted = true;
				break;
			}
		}
		if (painted) {
			arrays[Mesh::ARRAY_COLOR] = c;
		}
		arrays[Mesh::ARRAY_INDEX] = idx;
		if (skinned && s.src_face.size() == s.verts.size()) {
			// the bones and weights of each vertex (the four strongest)
			PackedInt32Array bones;
			PackedFloat32Array weights;
			bones.resize(s.verts.size() * 4);
			weights.resize(s.verts.size() * 4);
			int32_t *bw = bones.ptrw();
			float *ww = weights.ptrw();
			for (size_t i = 0; i < s.verts.size(); i++) {
				const int f = s.src_face[i], c = s.src_corner[i];
				const int v = f >= 0 && f < (int)p_src->faces.size() && c >= 0 && c < p_src->faces[f].size() ? p_src->faces[f].v[c] : -1;
				int b4[4];
				float w4[4];
				if (v >= 0) {
					hewn::skin::top4(p_src->weights[v], b4, w4);
				} else {
					b4[0] = b4[1] = b4[2] = b4[3] = 0;
					w4[0] = w4[1] = w4[2] = w4[3] = 0.0f;
				}
				for (int k = 0; k < 4; k++) {
					bw[i * 4 + k] = b4[k];
					ww[i * 4 + k] = w4[k];
				}
			}
			arrays[Mesh::ARRAY_BONES] = bones;
			arrays[Mesh::ARRAY_WEIGHTS] = weights;
		}
		if (s.uv2s.size() == s.verts.size() && !s.uv2s.empty()) {
			PackedVector2Array uv2;
			uv2.resize(s.uv2s.size());
			memcpy(uv2.ptrw(), s.uv2s.data(), sizeof(Vector2) * s.uv2s.size());
			arrays[Mesh::ARRAY_TEX_UV2] = uv2;
			any_uv2 = true;
		}
		// CUSTOM0..3 in the formats chosen for the node (painted values; zero where none)
		int64_t flags = 0;
		for (int ch = 0; ch < 4; ch++) {
			int fmt = custom_formats[ch];
			if ((fmt < 0 || fmt > 7) && (curve_channels & (1 << (ch + 1)))) {
				fmt = 7; // (a channel only a curve paints: RGBA float)
			}
			if (fmt < 0 || fmt > 7) {
				continue;
			}
			const size_t nv = s.verts.size();
			auto val = [&](size_t i) { return s_customs.size() >= (i + 1) * 4 ? s_customs[i * 4 + ch] : Color(0, 0, 0, 0); };
			if (fmt <= 3) {
				PackedByteArray b;
				const int per = fmt == 3 ? 8 : 4;
				b.resize(nv * per);
				uint8_t *w = b.ptrw();
				for (size_t i = 0; i < nv; i++) {
					const Color c = val(i);
					const float comp[4] = { c.r, c.g, c.b, c.a };
					if (fmt == 0) {
						for (int k = 0; k < 4; k++) {
							w[i * 4 + k] = (uint8_t)CLAMP((int)std::lround(comp[k] * 255.0f), 0, 255);
						}
					} else if (fmt == 1) {
						for (int k = 0; k < 4; k++) {
							w[i * 4 + k] = (uint8_t)(int8_t)CLAMP((int)std::lround(comp[k] * 127.0f), -127, 127);
						}
					} else {
						const int count = fmt == 2 ? 2 : 4;
						for (int k = 0; k < count; k++) {
							const uint16_t h = hw_half(comp[k]);
							w[i * per + k * 2] = (uint8_t)(h & 0xff);
							w[i * per + k * 2 + 1] = (uint8_t)(h >> 8);
						}
					}
				}
				arrays[Mesh::ARRAY_CUSTOM0 + ch] = b;
			} else {
				const int count = fmt - 3; // R, RG, RGB, RGBA float
				PackedFloat32Array f;
				f.resize(nv * count);
				float *w = f.ptrw();
				for (size_t i = 0; i < nv; i++) {
					const Color c = val(i);
					const float comp[4] = { c.r, c.g, c.b, c.a };
					for (int k = 0; k < count; k++) {
						w[i * count + k] = comp[k];
					}
				}
				arrays[Mesh::ARRAY_CUSTOM0 + ch] = f;
			}
			flags |= (int64_t)fmt << (Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT + ch * Mesh::ARRAY_FORMAT_CUSTOM_BITS);
		}
		am->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays, Array(), Dictionary(), BitField<Mesh::ArrayFormat>(flags));
		am->surface_set_material(am->get_surface_count() - 1, get_material_for_slot(s.material));
	}
	am->set_lightmap_size_hint(any_uv2 ? uv2_size : Vector2i());
}

Transform3D HewnMesh3D::uv_transform() const {
	if (uv_anchored) {
		return uv_anchor;
	}
	return is_inside_tree() ? get_global_transform() : get_transform();
}

void HewnMesh3D::set_uv_anchored(bool p_on) {
	uv_anchored = p_on;
	if (p_on && is_inside_tree()) {
		uv_anchor = get_global_transform();
	}
	if (has_world_uv) {
		rebuild();
	}
}

Ref<ArrayMesh> HewnMesh3D::get_game_mesh() {
	const Transform3D xf = uv_transform();
	const hewn::Mesh shown = evaluated_mesh();
	hewn::BuildOut b;
	hewn::build_mesh(shown, xf, b, false, _lightmap_uvs(shown));
	Ref<ArrayMesh> am;
	am.instantiate();
	_fill_array_mesh(am, b, true);
	for (int s = 0; s < am->get_surface_count(); s++) {
		Ref<Material> m = am->surface_get_material(s);
		if (m.is_valid() && m == default_material) {
			am->surface_set_material(s, m->duplicate()); // (the built-in one is not saved with scenes)
		}
	}
	return am;
}

Ref<ArrayMesh> HewnMesh3D::game_mesh_of(const hewn::Mesh &p_mesh) {
	hewn::BuildOut b;
	hewn::build_mesh(p_mesh, uv_transform(), b, false, nullptr);
	Ref<ArrayMesh> am;
	am.instantiate();
	_fill_array_mesh(am, b, true);
	for (int s = 0; s < am->get_surface_count(); s++) {
		Ref<Material> m = am->surface_get_material(s);
		if (m.is_valid() && m == default_material) {
			am->surface_set_material(s, m->duplicate());
		}
	}
	return am;
}

void HewnMesh3D::prepare_bake() {
	if (cuts_dirty) {
		_cuts_refresh();
	}
	_update_collision();
}

Ref<Shape3D> HewnMesh3D::get_collision_shape() const {
	return collision_parts.empty() ? Ref<Shape3D>() : collision_parts[0].shape;
}

Ref<Shape3D> HewnMesh3D::get_trigger_shape() const {
	return Ref<Shape3D>(); // (trigger faces are gone: Hewn -> Area3D makes a trigger)
}

void HewnMesh3D::set_lightmap_uv2(bool p_on) {
	if (lightmap_uv2 == p_on) {
		return;
	}
	lightmap_uv2 = p_on;
	rebuild();
}

bool HewnMesh3D::get_lightmap_uv2() const {
	return lightmap_uv2;
}

void HewnMesh3D::set_lightmap_texel_size(float p_size) {
	p_size = MAX(0.001f, p_size);
	if (lightmap_texel == p_size) {
		return;
	}
	lightmap_texel = p_size;
	if (lightmap_uv2) {
		rebuild();
	}
}

float HewnMesh3D::get_lightmap_texel_size() const {
	return lightmap_texel;
}

void HewnMesh3D::_update_collision() {
	if (has_modifiers()) {
		rebuild(); // collision follows the evaluated mesh
		return;
	}
	_update_collision(&last_build, &data);
}

String HewnMesh3D::tool_of(const Ref<Material> &p_material) {
	return p_material.is_valid() && p_material->has_meta("hw_tool") ? String(p_material->get_meta("hw_tool")) : String();
}

void HewnMesh3D::_update_collision(const hewn::BuildOut *p_build, const hewn::Mesh *p_mesh) {
	// Stairs with "smooth collision": a ramp instead of the steps (also turns the collision on).
	hewn::Mesh ramp;
	hewn::BuildOut ramp_build;
	CollisionMode mode = collision_mode;
	bool ramped = false;
	if (shape == hewn::shapes::PATH_STAIRS && poly_points.size() >= 2 && get_shape_param("smooth_collision") > 0.5f) {
		std::vector<Vector3> pts;
		for (int64_t i = 0; i < poly_points.size(); i++) {
			pts.push_back(poly_points[i]);
		}
		hewn::shapes::build_path_stairs(pts, _shape_values(), ramp, true);
		ramped = !ramp.faces.empty();
	} else if (shape != hewn::shapes::CUSTOM && hewn::shapes::build_collision((hewn::shapes::Type)shape, _shape_values(), ramp)) {
		ramped = true;
	}
	if (ramped) {
		hewn::build_mesh(ramp, Transform3D(), ramp_build);
		p_build = &ramp_build;
		p_mesh = &ramp;
		if (mode == COLLISION_NONE) {
			mode = COLLISION_TRIMESH;
		}
	}
	if (is_boolean_cutter() || is_brush()) {
		mode = COLLISION_NONE; // a boolean operand / brush is not part of the level (the model collides)
	}
	if (mode == COLLISION_NONE) {
		if (body) {
			body->queue_free();
			body = nullptr;
			update_gizmos(); // (the collision overlay)
		}
		collision_parts.clear();
		collision_key = 0;
		return;
	}
	// the triangles that collide (not the triggers' faces)
	PackedVector3Array faces;
	for (const hewn::SurfaceOut &s : p_build->surfaces) {
		if (tool_of(get_material_for_slot(s.material)) == "trigger") {
			continue; // (an area, not a wall)
		}
		for (int i : s.indices) {
			faces.push_back(s.verts[i]);
		}
	}
	// (kept while the triangles and the settings stay: some of the shapes take a while to make)
	uint64_t key = 1469598103934665603ull;
	auto mix = [&](uint64_t x) { key = (key ^ x) * 1099511628211ull; };
	mix((uint64_t)mode);
	mix((uint64_t)collision_max_pieces);
	mix((uint64_t)collision_axis);
	mix((uint64_t)std::llround(collision_ratio * 1000.0f));
	mix((uint64_t)shape);
	mix((uint64_t)faces.size());
	{
		const uint8_t *bytes = (const uint8_t *)faces.ptr();
		const size_t nb = (size_t)faces.size() * sizeof(Vector3);
		for (size_t i = 0; i < nb; i += 4) {
			uint32_t w = 0;
			std::memcpy(&w, bytes + i, MIN((size_t)4, nb - i));
			mix(w);
		}
	}
	if (mode == COLLISION_PRIMITIVE) {
		const Dictionary sp = shape_params;
		mix((uint64_t)sp.hash());
	}
	// (the slow ones wait while a change goes on: made when it ends)
	const bool slow = mode == COLLISION_MULTIPLE_CONVEX || mode == COLLISION_SIMPLIFIED_TRIMESH;
	if (key != collision_key && !(slow && interactive_light && !collision_parts.empty())) {
		collision_key = key;
		callable_mp((Node3D *)this, &Node3D::update_gizmos).call_deferred(); // (the collision overlay: the new shapes)
		collision_parts.clear();
		AABB box;
		for (int64_t i = 0; i < faces.size(); i++) {
			box = i ? box.expand(faces[i]) : AABB(faces[i], Vector3());
		}
		const Vector3 sz = box.size, mid = box.get_center();
		// the axis of a capsule / cylinder: the one asked for, or the longest
		int ax = collision_axis - 1;
		if (ax < 0) {
			ax = sz.x >= sz.y && sz.x >= sz.z ? 0 : sz.y >= sz.z ? 1 : 2;
		}
		const float length = sz[ax];
		const float radius = MAX(sz[(ax + 1) % 3], sz[(ax + 2) % 3]) * 0.5f;
		// (Godot's capsules / cylinders stand along Y: turned onto the axis)
		const Basis turn = ax == 0 ? Basis(Vector3(0, 0, 1), (float)Math::PI * 0.5f) : ax == 2 ? Basis(Vector3(1, 0, 0), (float)Math::PI * 0.5f) : Basis();
		Ref<ArrayMesh> am;
		auto mesh_of_faces = [&]() {
			if (am.is_null()) {
				am.instantiate();
				Array arr;
				arr.resize(Mesh::ARRAY_MAX);
				arr[Mesh::ARRAY_VERTEX] = faces;
				if (!faces.is_empty()) {
					am->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arr);
				}
			}
			return am;
		};
		switch (mode) {
			case COLLISION_TRIMESH: {
				Ref<ConcavePolygonShape3D> sh;
				sh.instantiate();
				sh->set_faces(faces);
				collision_parts.push_back({ sh, Transform3D() });
			} break;
			case COLLISION_SIMPLIFIED_TRIMESH: {
				hewn::Mesh simple = *p_mesh;
				hewn::ops::decimate_collapse(simple, collision_ratio);
				hewn::BuildOut sb;
				hewn::build_mesh(simple, Transform3D(), sb);
				PackedVector3Array sf;
				for (const hewn::SurfaceOut &s : sb.surfaces) {
					if (tool_of(get_material_for_slot(s.material)) == "trigger") {
						continue;
					}
					for (int i : s.indices) {
						sf.push_back(s.verts[i]);
					}
				}
				Ref<ConcavePolygonShape3D> sh;
				sh.instantiate();
				sh->set_faces(sf);
				collision_parts.push_back({ sh, Transform3D() });
			} break;
			case COLLISION_SIMPLIFIED_CONVEX:
				if (!faces.is_empty()) {
					collision_parts.push_back({ mesh_of_faces()->create_convex_shape(true, true), Transform3D() });
				}
				break;
			case COLLISION_MULTIPLE_CONVEX: {
				// (pieces of boxes on a voxel grid, the mesh cut by each: their hulls)
				for (const std::vector<Vector3> &pts : hewn::ops::convex_pieces(*p_mesh, collision_max_pieces)) {
					Ref<ConvexPolygonShape3D> sh;
					sh.instantiate();
					PackedVector3Array pp;
					for (const Vector3 &p : pts) {
						pp.push_back(p);
					}
					sh->set_points(pp);
					collision_parts.push_back({ sh, Transform3D() });
				}
			} break;
			case COLLISION_BOX: {
				Ref<BoxShape3D> b;
				b.instantiate();
				b->set_size(sz.max(Vector3(0.001f, 0.001f, 0.001f)));
				collision_parts.push_back({ b, Transform3D(Basis(), mid) });
			} break;
			case COLLISION_CAPSULE: {
				Ref<CapsuleShape3D> c;
				c.instantiate();
				c->set_radius(MAX(0.001f, radius));
				c->set_height(MAX(length, radius * 2.0f));
				collision_parts.push_back({ c, Transform3D(turn, mid) });
			} break;
			case COLLISION_CYLINDER: {
				Ref<CylinderShape3D> c;
				c.instantiate();
				c->set_radius(MAX(0.001f, radius));
				c->set_height(MAX(0.001f, length));
				collision_parts.push_back({ c, Transform3D(turn, mid) });
			} break;
			case COLLISION_SPHERE: {
				Ref<SphereShape3D> sp;
				sp.instantiate();
				sp->set_radius(MAX(0.001f, MAX(sz.x, MAX(sz.y, sz.z)) * 0.5f));
				collision_parts.push_back({ sp, Transform3D(Basis(), mid) });
			} break;
			case COLLISION_PRIMITIVE:
				if (_primitive_collision(collision_parts, mid)) {
					break;
				}
				[[fallthrough]]; // (not a primitive any more: its hull)
			default: {
				Ref<ConvexPolygonShape3D> sh;
				sh.instantiate();
				PackedVector3Array pts;
				for (const Vector3 &p : p_mesh->pos) {
					pts.push_back(p);
				}
				sh->set_points(pts);
				collision_parts.push_back({ sh, Transform3D() });
			} break;
		}
	}
	if (!body) {
		body = memnew(StaticBody3D);
		body->set_name("_HewnCollision");
		add_child(body, false, INTERNAL_MODE_BACK);
	}
	// one CollisionShape3D for each part
	while (body->get_child_count() > (int)collision_parts.size()) {
		Node *c = body->get_child(body->get_child_count() - 1);
		body->remove_child(c);
		memdelete(c);
	}
	while (body->get_child_count() < (int)collision_parts.size()) {
		body->add_child(memnew(CollisionShape3D));
	}
	for (int i = 0; i < (int)collision_parts.size(); i++) {
		if (CollisionShape3D *cs = Object::cast_to<CollisionShape3D>(body->get_child(i))) {
			if (cs->get_shape() != collision_parts[i].shape) {
				cs->set_shape(collision_parts[i].shape);
			}
			cs->set_transform(collision_parts[i].xf);
		}
	}
	apply_collision_tags(body);
}

// ------------------------------------------------------------------ modifiers

void HewnMesh3D::_cuts_changed() {
	if (cuts_dirty) {
		return;
	}
	cuts_dirty = true;
	callable_mp(this, &HewnMesh3D::_cuts_refresh).call_deferred(); // once per frame at most
}

void HewnMesh3D::_cuts_refresh() {
	cuts_dirty = false;
	if (!is_inside_tree()) {
		return;
	}
	std::vector<std::pair<uint64_t, Transform3D>> sig;
	const Transform3D inv = get_global_transform().affine_inverse();
	for (HewnCutter3D *c : HewnCutter3D::all) {
		if (c->cuts(this)) {
			sig.push_back({ c->get_instance_id() * 1000003ull + c->get_revision(), inv * c->get_global_transform() });
		}
	}
	if (mesh_cutter_count > 0) {
		for (HewnMesh3D *mc : all_meshes) {
			if (mc->mesh_cut_reaches(this)) {
				sig.push_back({ mc->get_instance_id() * 1000003ull + mc->mesh_cut_rev, inv * mc->get_global_transform() });
			}
		}
	}
	bool same = sig.size() == cut_signature.size();
	for (size_t i = 0; same && i < sig.size(); i++) {
		same = sig[i].first == cut_signature[i].first && sig[i].second.is_equal_approx(cut_signature[i].second);
	}
	if (!same) {
		cut_signature = sig;
		rebuild();
	}
}

bool HewnMesh3D::_has_cutters() const {
	for (const HewnCutter3D *c : HewnCutter3D::all) {
		if (c->cuts(this)) {
			return true;
		}
	}
	if (mesh_cutter_count > 0) {
		for (const HewnMesh3D *mc : all_meshes) {
			if (mc->mesh_cut_reaches(this)) {
				return true;
			}
		}
	}
	return false;
}

void HewnMesh3D::_apply_cutters(hewn::Mesh &r_mesh) const {
	const Transform3D inv = get_global_transform().affine_inverse();
	const Basis nb = get_global_transform().basis.transposed();
	const bool lining = has_meta("_hw_lining");
	for (HewnCutter3D *c : HewnCutter3D::all) {
		if (!c->cuts(this)) {
			continue;
		}
		if (!lining && (c->get_lining() != HewnCutter3D::LINING_NONE || c->get_frame())) {
			c->queue_lining(); // (its corridor / frame follows this mesh)
		}
		std::vector<std::vector<hewn::ops::CutPlane>> parts = c->world_parts();
		for (std::vector<hewn::ops::CutPlane> &part : parts) {
			for (hewn::ops::CutPlane &p : part) {
				const Vector3 pt = inv.xform(p.n * p.d);
				p.n = nb.xform(p.n).normalized();
				p.d = p.n.dot(pt);
			}
		}
		hewn::ops::cut_volumes(r_mesh, {}, parts, uv_transform());
	}
	if (mesh_cutter_count <= 0) {
		return;
	}
	for (HewnMesh3D *mc : all_meshes) {
		if (!mc->mesh_cut_reaches(this)) {
			continue;
		}
		const Transform3D to_us = inv * mc->get_global_transform();
		hewn::Mesh op;
		op.pos.reserve(mc->data.pos.size());
		for (const Vector3 &p : mc->data.pos) {
			op.pos.push_back(to_us.xform(p));
		}
		for (const hewn::Face &F : mc->data.faces) {
			hewn::Face nf;
			nf.v = F.v;
			nf.material = -1; // inherit the wall material
			op.faces.push_back(nf);
		}
		bool ok = false;
		hewn::Mesh cut = hewn::csg::boolean(r_mesh, op, hewn::csg::SUBTRACT, &ok, uv_transform());
		if (ok) {
			r_mesh = cut;
		}
	}
}

AABB HewnMesh3D::get_data_aabb() const {
	AABB b;
	for (size_t i = 0; i < data.pos.size(); i++) {
		if (i == 0) {
			b = AABB(data.pos[0], Vector3());
		} else {
			b.expand_to(data.pos[i]);
		}
	}
	return b;
}

bool HewnMesh3D::has_modifiers() const {
	if (csg_model) {
		return true;
	}
	if (is_inside_tree() && (!HewnCutter3D::all.empty() || mesh_cutter_count > 0) && _has_cutters()) {
		return true;
	}
	for (int64_t i = 0; i < modifiers.size(); i++) {
		Ref<HewnModifier> m = modifiers[i];
		if (m.is_valid() && m->is_enabled()) {
			return true;
		}
	}
	return false;
}

hewn::Mesh HewnMesh3D::evaluated_mesh(bool *r_complete) const {
	if (r_complete) *r_complete = true;
	csg_materials.clear();
	hewn::Mesh m = data;
	if (csg_model) {
		_apply_brushes(m);
		update_density(m, materials, csg_materials);
	}
	for (int64_t i = 0; i < modifiers.size(); i++) {
		Ref<HewnModifier> mod = modifiers[i];
		if (mod.is_valid() && mod->is_enabled() && (r_complete || !(interactive_light && mod->is_heavy()))) {
			if (HewnModifier::face_limit > 0) {
				// (very many faces: left out until the editor has asked and been told yes)
				const int64_t est = mod->estimate_faces((int64_t)m.faces.size(), m, this);
				const int64_t allowed = mod->has_meta("hw_allowed_faces") ? (int64_t)mod->get_meta("hw_allowed_faces") : 0;
				if (est >= HewnModifier::face_limit && est > allowed) {
					HewnModifier::pending_mesh = get_instance_id();
					HewnModifier::pending_modifier = mod->get_instance_id();
					HewnModifier::pending_faces = est;
					if (r_complete) *r_complete = false;
					continue;
				}
			}
			if (auto script = Object::cast_to<HewnScriptModifier>(mod.ptr())) {
				if (!script->try_apply(m) && r_complete) *r_complete = false;
			} else {
				mod->apply(m, this);
			}
		}
	}
	update_density(m, materials, csg_materials);
	if (is_inside_tree() && (!HewnCutter3D::all.empty() || mesh_cutter_count > 0)) {
		_apply_cutters(m); // (the non-destructive cuts last)
		update_density(m, materials, csg_materials);
	}
	if (!data.weights.empty() && data.weights.size() == data.pos.size() && m.weights.size() != m.pos.size()) {
		hewn::skin::fill_weights(m, data.pos, data.weights);
	}
	return m;
}

// Every vertex with its weights: the ones an edit made (or all, when it made a new mesh) take the nearest of the
// last whole weights; then these are the last whole ones.
void HewnMesh3D::_weights_keep() {
	if (data.weights.empty() && wref_w.empty()) {
		return;
	}
	if (data.weights.size() != data.pos.size()) {
		hewn::skin::fill_weights(data, wref_pos, wref_w);
	}
	if (data.weights.size() == data.pos.size()) {
		wref_pos = data.pos;
		wref_w = data.weights;
	}
}

void HewnMesh3D::clear_weights() {
	data.weights.clear();
	wref_pos.clear();
	wref_w.clear();
	rebuild();
}

Dictionary HewnMesh3D::get_vertex_weights(int p_vertex) const {
	Dictionary d;
	if (p_vertex >= 0 && p_vertex < (int)data.weights.size()) {
		for (const auto &p : data.weights[p_vertex]) {
			d[p.first] = p.second;
		}
	}
	return d;
}

Node *HewnMesh3D::resolve_path(const NodePath &p_path) const {
	if (p_path.is_empty() || !is_inside_tree()) {
		return nullptr;
	}
	if (Node *n = get_node_or_null(p_path)) {
		return n;
	}
	Node *root = get_owner();
	return root ? root->get_node_or_null(p_path) : nullptr;
}

static void rebase_merge_uvs(hewn::Mesh &part, const Transform3D &xf, const hewn::Mesh &src, const Transform3D &src_xf, bool flip);

// Plain, untextured blocks share the destination tiling so flush sides can merge.
static bool has_boolean_mapping(const hewn::Mesh &m, const TypedArray<Material> &slots) {
	for (const hewn::Face &f : m.faces) {
		const auto &p = f.uvp;
		if (f.manual_uv) continue;
		if (f.material >= 0 && f.material < slots.size() && Ref<Material>(slots[f.material]).is_valid()) return true;
		if (p.world || p.fill != hewn::UV_FILL_TILE || f.uv_group || p.scale != Vector2(1, 1) ||
				p.rotation != 0 || p.swap || p.flip_u || p.flip_v) return true;
	}
	return false;
}

// Both operands number their slots and projection groups locally. Keep live slots
// separate from serialized materials until the modifier is applied.
void HewnMesh3D::_map_boolean_materials(hewn::Mesh &operand, const HewnMesh3D *other, const hewn::Mesh &base) const {
	std::unordered_set<int> used;
	for (const hewn::Face &f : base.faces) {
		if (f.uv_group > 0) used.insert(f.uv_group);
		if (f.material >= materials.size() + (int)csg_materials.size()) {
			csg_materials.resize(f.material - materials.size() + 1);
		}
	}
	std::unordered_map<int, int> remap, groups;
	int next = 1;
	// Atlas indices, like material slots, are local to the source mesh.
	auto atlas_index = [&](int slot) -> int {
		if (slot < 0 || slot >= other->hotspot_atlases.size()) return -1;
		const Ref<HewnHotspotAtlas> atlas = other->hotspot_atlases[slot];
		return atlas.is_valid() ? (int)hotspot_atlases.find(atlas) : -1;
	};
	for (hewn::Face &f : operand.faces) {
		if (f.hs_lock >= 0) f.hs_lock = atlas_index(f.hs_lock);
		if (f.hs_cell >= 0 || f.hs_fixed) {
			const int slot = atlas_index(f.hs_atlas);
			f.hs_atlas = std::max(slot, 0);
			if (slot < 0) {
				f.hs_cell = -1;
				f.hs_fixed = false;
			}
		}
		if (f.uv_group > 0) {
			int &id = groups[f.uv_group];
			if (!id) {
				while (used.count(next)) ++next;
				id = next++;
			}
			f.uv_group = id;
		}
		auto it = remap.find(f.material);
		if (it == remap.end()) {
			Ref<Material> mat;
			const int extra = f.material - other->materials.size();
			if (f.material >= 0 && extra < 0) mat = other->materials[f.material];
			else if (extra >= 0 && extra < (int)other->csg_materials.size()) mat = other->csg_materials[extra];
			int slot = materials.find(mat);
			if (slot < 0) {
				auto pos = std::find(csg_materials.begin(), csg_materials.end(), mat);
				slot = materials.size() + (int)(pos - csg_materials.begin());
				if (pos == csg_materials.end()) csg_materials.push_back(mat);
			}
			it = remap.emplace(f.material, slot).first;
		}
		f.material = it->second;
	}
}

void HewnMesh3D::_bake_boolean_materials() {
	if (csg_materials.empty()) return;
	if (materials.is_empty() && csg_materials.size() == 1 && csg_materials.front().is_null()) {
		csg_materials.clear();
		return;
	}
	const int base = materials.size();
	materials = materials.duplicate();
	std::unordered_map<int, int> remap;
	for (hewn::Face &f : data.faces) {
		const int i = f.material - base;
		if (i < 0 || i >= (int)csg_materials.size()) continue;
		auto it = remap.find(i);
		if (it == remap.end()) it = remap.emplace(i, add_material_slot(csg_materials[i])).first;
		f.material = it->second;
	}
	csg_materials.clear();
}

// One boolean step with another mesh as it is now (its own modifiers included; nesting is limited).
void HewnMesh3D::apply_boolean(hewn::Mesh &m, HewnMesh3D *o, int op) const {
	static thread_local int depth = 0;
	if (!o || o == this || !o->is_inside_tree() || !is_inside_tree() || depth >= 4) {
		return;
	}
	depth++;
	hewn::Mesh om = o->evaluated_mesh();
	depth--;
	const Transform3D rel = get_global_transform().affine_inverse() * o->get_global_transform();
	if (op == BOOLEAN_UNION && has_boolean_mapping(om, o->materials)) {
		hewn::Mesh part;
		hewn::ops::append(part, om, rel, 0);
		rebase_merge_uvs(part, uv_transform(), om, o->uv_transform(), rel.basis.determinant() < 0);
		om = std::move(part);
	} else {
		hewn::ops::transform(om, rel);
	}
	_map_boolean_materials(om, o, m);
	if (op != BOOLEAN_UNION && o->materials.is_empty() && o->csg_materials.empty()) {
		for (auto &f : om.faces) f.material = -1; // untextured tool: use the cut surface
	}
	boolean_step(m, om, op, uv_transform());
}

bool HewnMesh3D::boolean_step(hewn::Mesh &m, const hewn::Mesh &om, int op, const Transform3D &xf) {
	if (m.faces.empty() || om.faces.empty()) {
		if (op == BOOLEAN_UNION) {
			hewn::ops::append(m, om, Transform3D(), 0);
		} else if (op == BOOLEAN_INTERSECT) {
			m.clear();
		}
		return true;
	}
	// Operands that do not touch: no BSP (it would only re-split the faces).
	AABB ba(m.pos[0], Vector3()), bb(om.pos[0], Vector3());
	for (const Vector3 &p : m.pos) {
		ba.expand_to(p);
	}
	for (const Vector3 &p : om.pos) {
		bb.expand_to(p);
	}
	if (!ba.grow(1e-4f).intersects(bb)) {
		if (op == BOOLEAN_UNION) {
			hewn::ops::append(m, om, Transform3D(), 0);
		} else if (op == BOOLEAN_INTERSECT) {
			m.clear();
		}
		return true;
	}
	bool ok = false;
	hewn::Mesh r = hewn::csg::boolean(m, om, (hewn::csg::Op)CLAMP(op, 0, 2), &ok, xf);
	if (ok) {
		m = r;
	}
	return ok;
}

// ------------------------------------------------------------------ CSG model

HewnMesh3D *HewnMesh3D::get_csg_model() const {
	HewnMesh3D *p = Object::cast_to<HewnMesh3D>(get_parent());
	return p && p->csg_model ? p : nullptr;
}

std::vector<HewnMesh3D *> HewnMesh3D::get_brushes() const {
	std::vector<HewnMesh3D *> out;
	if (!csg_model) {
		return out;
	}
	for (int i = 0; i < get_child_count(); i++) {
		HewnMesh3D *b = Object::cast_to<HewnMesh3D>(get_child(i));
		if (b && b->is_visible()) {
			out.push_back(b);
		}
	}
	return out;
}

TypedArray<Node> HewnMesh3D::get_brush_nodes() const {
	TypedArray<Node> a;
	for (HewnMesh3D *b : get_brushes()) {
		a.push_back(b);
	}
	return a;
}

void HewnMesh3D::_apply_brushes(hewn::Mesh &m) const {
	static thread_local int depth = 0;
	if (!is_inside_tree() || depth >= 8) {
		return;
	}
	const Transform3D inv = get_global_transform().affine_inverse();
	hewn::Mesh own;
	if (csg_inverted) {
		own = m; // (our own geometry stays solid: added at the end)
		m.clear();
	}
	for (HewnMesh3D *b : get_brushes()) {
		depth++;
		hewn::Mesh bm = b->evaluated_mesh();
		depth--;
		// (a model entering the tree is before its brushes: their global transform is not ready yet)
		const Transform3D b_global = b->is_inside_tree() ? b->get_global_transform() : get_global_transform() * b->get_transform();
		hewn::ops::transform(bm, inv * b_global);
		_map_boolean_materials(bm, b, m);
		int op = b->brush_operation;
		if (csg_inverted && op != BOOLEAN_INTERSECT) {
			op = op == BOOLEAN_UNION ? BOOLEAN_SUBTRACT : BOOLEAN_UNION; // (we build the empty space)
		}
		boolean_step(m, bm, op, uv_transform());
	}
	if (csg_inverted) {
		for (hewn::Face &F : m.faces) {
			F.reverse(); // the inside of the empty space
		}
		if (!own.faces.empty()) {
			hewn::ops::append(m, own, Transform3D(), 0);
		}
	}
}

void HewnMesh3D::set_csg_model(bool p_on) {
	if (csg_model == p_on) {
		return;
	}
	csg_model = p_on;
	for (int i = 0; i < get_child_count(); i++) {
		if (HewnMesh3D *b = Object::cast_to<HewnMesh3D>(get_child(i))) {
			b->_update_brush_display();
		}
	}
	bool_force = true;
	if (is_inside_tree()) {
		_watch_operands();
		rebuild();
	}
	notify_property_list_changed();
}

bool HewnMesh3D::is_csg_model() const {
	return csg_model;
}

void HewnMesh3D::set_csg_inverted(bool p_on) {
	csg_inverted = p_on;
	if (is_inside_tree() && csg_model) {
		rebuild();
	}
}

bool HewnMesh3D::is_csg_inverted() const {
	return csg_inverted;
}

void HewnMesh3D::set_brush_operation(int p_op) {
	brush_operation = CLAMP(p_op, 0, 2);
	_apply_cutter_display();
	if (HewnMesh3D *model = get_csg_model()) {
		model->bool_force = true;
		model->_on_operand_changed();
	}
}

int HewnMesh3D::get_brush_operation() const {
	return brush_operation;
}

void HewnMesh3D::_update_brush_display() {
	_apply_cutter_display();
	_update_collision();
}

void HewnMesh3D::set_modifiers(const TypedArray<HewnModifier> &p_modifiers) {
	const Callable cb = callable_mp(this, &HewnMesh3D::_on_modifier_changed);
	for (int64_t i = 0; i < modifiers.size(); i++) {
		Ref<HewnModifier> m = modifiers[i];
		if (m.is_valid() && m->is_connected("changed", cb)) {
			m->disconnect("changed", cb);
		}
	}
	modifiers = p_modifiers.duplicate(); // (the array; the modifiers themselves are shared)
	for (int64_t i = 0; i < modifiers.size(); i++) {
		Ref<HewnModifier> m = modifiers[i];
		if (m.is_valid() && !m->is_connected("changed", cb)) {
			m->connect("changed", cb);
		}
	}
	_on_modifier_changed();
}

TypedArray<HewnModifier> HewnMesh3D::get_modifiers() const {
	return modifiers;
}

void HewnMesh3D::add_modifier(const Ref<HewnModifier> &p_modifier) {
	TypedArray<HewnModifier> a = modifiers.duplicate();
	a.push_back(p_modifier);
	set_modifiers(a);
}

void HewnMesh3D::apply_mirror_clipping(const std::vector<int> &p_verts, const std::vector<Vector3> &p_before) {
	for (int64_t i = 0; i < modifiers.size(); i++) {
		Ref<HewnModifier> mod = modifiers[i];
		HewnMirrorModifier *mm = Object::cast_to<HewnMirrorModifier>(mod.ptr());
		if (!mm || !mm->is_enabled() || !mm->get_clipping()) {
			continue;
		}
		const float eps = MAX(1e-6f, mm->get_merge_distance());
		for (int a = 0; a < 3; a++) {
			if (!mm->get_axis(a)) {
				continue;
			}
			for (size_t k = 0; k < p_verts.size() && k < p_before.size(); k++) {
				Vector3 &p = data.pos[p_verts[k]];
				const float b = p_before[k][a];
				if (std::fabs(b) <= eps || (b > 0.0f) != (p[a] > 0.0f)) {
					p[a] = 0.0f;
				}
			}
		}
	}
}

void HewnMesh3D::_on_modifier_changed() {
	if (is_inside_tree()) {
		_watch_operands();
		rebuild();
	}
}

template <typename T>
T *HewnMesh3D::_first_modifier() const {
	for (int64_t i = 0; i < modifiers.size(); i++) {
		Ref<HewnModifier> m = modifiers[i];
		if (T *t = Object::cast_to<T>(m.ptr())) {
			return t;
		}
	}
	return nullptr;
}

template <typename T>
T *HewnMesh3D::_ensure_modifier() {
	if (T *t = _first_modifier<T>()) {
		return t;
	}
	Ref<T> t;
	t.instantiate();
	add_modifier(t);
	return t.ptr();
}

void HewnMesh3D::_remove_modifier(const Ref<HewnModifier> &p_mod) {
	TypedArray<HewnModifier> a;
	for (int64_t i = 0; i < modifiers.size(); i++) {
		Ref<HewnModifier> m = modifiers[i];
		if (m != p_mod) {
			a.push_back(m);
		}
	}
	set_modifiers(a);
}

// ---- the old modifier properties (scripts, scenes saved before the stack): they edit the stack

void HewnMesh3D::set_boolean_targets(const TypedArray<NodePath> &p_targets) {
	TypedArray<HewnModifier> a;
	int k = 0;
	for (int64_t i = 0; i < modifiers.size(); i++) {
		Ref<HewnModifier> m = modifiers[i];
		if (!Object::cast_to<HewnBooleanModifier>(m.ptr())) {
			a.push_back(m);
		}
	}
	for (int64_t i = 0; i < p_targets.size(); i++, k++) {
		Ref<HewnBooleanModifier> b;
		b.instantiate();
		b->set_object(p_targets[i]);
		b->set_operation(k < legacy_bool_ops.size() ? legacy_bool_ops[k] : (int)BOOLEAN_SUBTRACT);
		a.push_back(b);
	}
	set_modifiers(a);
}

TypedArray<NodePath> HewnMesh3D::get_boolean_targets() const {
	TypedArray<NodePath> t;
	for (int64_t i = 0; i < modifiers.size(); i++) {
		Ref<HewnModifier> m = modifiers[i];
		if (HewnBooleanModifier *b = Object::cast_to<HewnBooleanModifier>(m.ptr())) {
			t.push_back(b->get_object());
		}
	}
	return t;
}

void HewnMesh3D::set_boolean_ops(const PackedInt32Array &p_ops) {
	legacy_bool_ops = p_ops;
	int k = 0;
	for (int64_t i = 0; i < modifiers.size(); i++) {
		Ref<HewnModifier> m = modifiers[i];
		if (HewnBooleanModifier *b = Object::cast_to<HewnBooleanModifier>(m.ptr())) {
			if (k < p_ops.size()) {
				b->set_operation(p_ops[k]);
			}
			k++;
		}
	}
}

PackedInt32Array HewnMesh3D::get_boolean_ops() const {
	PackedInt32Array o;
	for (int64_t i = 0; i < modifiers.size(); i++) {
		Ref<HewnModifier> m = modifiers[i];
		if (HewnBooleanModifier *b = Object::cast_to<HewnBooleanModifier>(m.ptr())) {
			o.push_back(b->get_operation());
		}
	}
	return o;
}

void HewnMesh3D::add_boolean(HewnMesh3D *p_other, int p_op) {
	if (!p_other || p_other == this || !is_inside_tree() || !p_other->is_inside_tree()) {
		return;
	}
	Ref<HewnBooleanModifier> b;
	b.instantiate();
	b->set_object(get_path_to(p_other));
	b->set_operation(p_op);
	add_modifier(b);
}

// Follows the operands and paths: their geometry or their place changes our result.
void HewnMesh3D::_watch_operands() {
	const Callable cb = callable_mp(this, &HewnMesh3D::_on_operand_changed);
	for (ObjectID id : bool_watched) {
		Object *o = ObjectDB::get_instance(id);
		for (const char *sig : { "mesh_changed", "geometry_moved", "curve_changed", "visibility_changed" }) {
			if (o && o->has_signal(sig) && o->is_connected(sig, cb)) {
				o->disconnect(sig, cb);
			}
		}
	}
	bool_watched.clear();
	path_watched.clear();
	if (!is_inside_tree()) {
		set_process(false);
		return;
	}
	std::vector<Node *> deps;
	for (int64_t i = 0; i < modifiers.size(); i++) {
		Ref<HewnModifier> m = modifiers[i];
		if (m.is_valid() && m->is_enabled()) {
			m->get_dependencies(this, deps);
		}
	}
	if (csg_model) {
		for (int i = 0; i < get_child_count(); i++) {
			if (HewnMesh3D *b = Object::cast_to<HewnMesh3D>(get_child(i))) {
				b->connect("visibility_changed", cb); // (a hidden brush is left out)
				if (b->is_visible()) {
					deps.push_back(b);
				} else {
					bool_watched.push_back(ObjectID(b->get_instance_id()));
				}
			}
		}
	}
	const Transform3D inv = get_global_transform().affine_inverse();
	for (Node *d : deps) {
		if (HewnMesh3D *o = Object::cast_to<HewnMesh3D>(d)) {
			if (o == this || o->get_boolean_targets().has(o->get_path_to(this))) {
				continue; // (two meshes cutting each other would update forever)
			}
			o->set_notify_transform(true);
			o->connect("mesh_changed", cb);
			o->connect("geometry_moved", cb);
			bool_watched.push_back(ObjectID(o->get_instance_id()));
		} else if (Node3D *p = Object::cast_to<Node3D>(d)) {
			// a path, a mirror object...: moved without a signal, checked every frame
			if (Path3D *path = Object::cast_to<Path3D>(d)) {
				path->connect("curve_changed", cb);
			}
			bool_watched.push_back(ObjectID(p->get_instance_id()));
			path_watched.push_back({ ObjectID(p->get_instance_id()), inv * p->get_global_transform() });
		}
	}
	set_process(!path_watched.empty()); // a moved Path3D sends no signal: checked every frame
}

void HewnMesh3D::_on_operand_changed() {
	if (bool_dirty) {
		return;
	}
	bool_dirty = true;
	callable_mp(this, &HewnMesh3D::_bool_refresh).call_deferred(); // once per frame at most
}

void HewnMesh3D::_bool_refresh() {
	bool_dirty = false;
	if (!is_inside_tree()) {
		return;
	}
	_watch_operands();
	// The operands as they are now: when none changed or moved relative to us (the whole model was
	// moved), there is nothing to rebuild.
	std::vector<std::pair<ObjectID, std::pair<uint64_t, Transform3D>>> sig;
	bool comparable = path_watched.empty();
	const Transform3D inv = get_global_transform().affine_inverse();
	for (ObjectID id : bool_watched) {
		HewnMesh3D *o = Object::cast_to<HewnMesh3D>(ObjectDB::get_instance(id));
		if (!o) {
			comparable = false;
			continue;
		}
		sig.push_back({ id, { o->revision + (o->is_visible() ? 0 : (1ull << 62)), inv * o->get_global_transform() } });
	}
	bool same = comparable && !bool_force && sig.size() == bool_signature.size();
	for (size_t i = 0; same && i < sig.size(); i++) {
		same = sig[i].first == bool_signature[i].first && sig[i].second.first == bool_signature[i].second.first &&
				sig[i].second.second.is_equal_approx(bool_signature[i].second.second);
	}
	bool_signature = sig;
	bool_force = false;
	if (!same) {
		rebuild();
	}
}

void HewnMesh3D::set_boolean_cutter(bool p_on) {
	boolean_cutter = p_on;
	_apply_cutter_display();
	_update_collision();
}

bool HewnMesh3D::is_boolean_cutter() const {
	return boolean_cutter || mesh_cutter;
}

int HewnMesh3D::mesh_cutter_count = 0;

void HewnMesh3D::set_mesh_cutter(bool p_on) {
	if (mesh_cutter == p_on) {
		return;
	}
	mesh_cutter = p_on;
	mesh_cutter_count += p_on ? 1 : -1;
	if (p_on) {
		// (closed or not: the warning at once, not at the next edit)
		std::unordered_map<uint64_t, int> uses;
		for (const hewn::Face &F : data.faces) {
			for (int i = 0; i < F.size(); i++) {
				uses[hewn::ekey(F.v[i], F.v[(i + 1) % F.size()])]++;
			}
		}
		bool closed = !data.faces.empty();
		for (const auto &kv : uses) {
			closed = closed && kv.second == 2;
		}
		mesh_cut_closed = closed;
	}
	if (p_on) {
		for (HewnMesh3D *m : all_meshes) {
			if (m != this) {
				m->set_notify_transform(true); // (moved into / out of it: cut again)
			}
		}
	}
	_apply_cutter_display();
	_update_collision();
	_update_cut_edges();
	update_configuration_warnings();
	notify_property_list_changed();
	if (is_inside_tree()) {
		_mesh_cut_notify(); // (on / off: now)
	}
}

// Like a cutter's reach: a mesh in the same world whose box meets ours, not a cutter or a brush itself, not what holds
// it (a mesh it is under) nor under it.
bool HewnMesh3D::mesh_cut_reaches(const HewnMesh3D *p_mesh) const {
	if (!mesh_cutter || !mesh_cut_closed || !is_inside_tree() || !is_visible_in_tree() || !p_mesh || p_mesh == this || !p_mesh->is_inside_tree() ||
			p_mesh->is_boolean_cutter() || p_mesh->is_brush() || p_mesh->get_world_3d() != get_world_3d()) {
		return false;
	}
	if (is_ancestor_of(const_cast<HewnMesh3D *>(p_mesh)) || p_mesh->is_ancestor_of(const_cast<HewnMesh3D *>(this))) {
		return false;
	}
	const AABB mb = p_mesh->get_global_transform().xform(p_mesh->get_data_aabb());
	const AABB cb = get_global_transform().xform(get_data_aabb());
	return mb.intersects(cb);
}

// A change of the mesh cutter: the meshes cut again once it has been still for a quarter second (not at every step of
// a drag or a stroke).
void HewnMesh3D::_mesh_cut_schedule() {
	if (!mesh_cutter || !is_inside_tree()) {
		return;
	}
	mesh_cut_ticks = Time::get_singleton()->get_ticks_msec();
	mesh_cut_pending = true;
	set_process(true);
}

void HewnMesh3D::_mesh_cut_notify() {
	mesh_cut_pending = false;
	mesh_cut_rev++;
	std::vector<ObjectID> now;
	for (HewnMesh3D *m : all_meshes) {
		if (m == this) {
			continue;
		}
		const bool hit = mesh_cut_reaches(m);
		bool before = false;
		for (const ObjectID &id : mesh_cut_reached) {
			before = before || id == ObjectID(m->get_instance_id());
		}
		if (hit) {
			now.push_back(ObjectID(m->get_instance_id()));
		}
		if (hit || before) {
			m->_cuts_changed();
		}
	}
	mesh_cut_reached = now;
}

// Its edges drawn in the editor (the faces almost see-through): a cutter's look.
void HewnMesh3D::_update_cut_edges() {
	if (!mesh_cutter || !Engine::get_singleton()->is_editor_hint() || !is_inside_tree()) {
		if (cut_edges) {
			cut_edges->queue_free();
			cut_edges = nullptr;
		}
		return;
	}
	if (!cut_edges) {
		cut_edges = memnew(MeshInstance3D);
		cut_edges->set_name("_CutterEdges");
		cut_edges->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		Ref<StandardMaterial3D> mat;
		mat.instantiate();
		mat->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		mat->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
		mat->set_albedo(Color(1.0f, 0.3f, 0.2f, 0.85f));
		cut_edges->set_material_override(mat);
		add_child(cut_edges, false, INTERNAL_MODE_BACK);
	}
	PackedVector3Array lines;
	std::unordered_set<uint64_t> seen;
	for (const hewn::Face &F : data.faces) {
		for (int i = 0; i < F.size(); i++) {
			const int a = F.v[i], b = F.v[(i + 1) % F.size()];
			if (seen.insert(hewn::ekey(a, b)).second) {
				lines.push_back(data.pos[a]);
				lines.push_back(data.pos[b]);
			}
		}
	}
	Ref<ArrayMesh> am;
	am.instantiate();
	if (!lines.is_empty()) {
		Array arr;
		arr.resize(Mesh::ARRAY_MAX);
		arr[Mesh::ARRAY_VERTEX] = lines;
		am->add_surface_from_arrays(Mesh::PRIMITIVE_LINES, arr);
	}
	cut_edges->set_mesh(am);
}

PackedStringArray HewnMesh3D::_get_configuration_warnings() const {
	PackedStringArray w = MeshInstance3D::_get_configuration_warnings();
	if (mesh_cutter && !mesh_cut_closed) {
		w.push_back("This mesh cutter is not closed (some edges have one face, or more than two): it cuts nothing until it is.");
	}
	return w;
}

// A boolean operand is drawn see-through in the editor and not at all in the game (like the cutter
// objects, shown as wire / bounds).
bool HewnMesh3D::show_collision_only = true;

void HewnMesh3D::refresh_collision_only() {
	for (HewnMesh3D *m : all_meshes) {
		if (m->collision_only) {
			m->_apply_cutter_display();
		}
	}
}

void HewnMesh3D::set_collision_only(bool p_on) {
	collision_only = p_on;
	_apply_cutter_display();
}

void HewnMesh3D::_apply_cutter_display() {
	if (!is_inside_tree() || !get_instance().is_valid()) {
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	const bool brush = is_brush();
	const bool ghost = boolean_cutter || mesh_cutter || brush;
	if (Engine::get_singleton()->is_editor_hint()) {
		// an adding brush is what the model shows already: invisible (still picked by clicks), the
		// others see-through; a collision-only object see-through too (or hidden by the overlays)
		const float t = brush && brush_operation == BOOLEAN_UNION ? 1.0f : mesh_cutter ? 0.97f : 0.75f;
		rs->instance_geometry_set_transparency(get_instance(), ghost ? t : collision_only ? 0.6f : get_transparency());
		rs->instance_geometry_set_cast_shadows_setting(get_instance(),
				ghost || collision_only ? RenderingServer::SHADOW_CASTING_SETTING_OFF : (RenderingServer::ShadowCastingSetting)get_cast_shadows_setting());
		rs->instance_set_visible(get_instance(), is_visible_in_tree() && (!collision_only || show_collision_only));
	} else {
		rs->instance_set_visible(get_instance(), !ghost && !collision_only && is_visible_in_tree());
	}
}

#define HW_MOD_BOOL(m_name, m_index)                                                \
	void HewnMesh3D::set_##m_name(bool p_on) {                                 \
		HewnMirrorModifier *mm = p_on ? _ensure_modifier<HewnMirrorModifier>() : _first_modifier<HewnMirrorModifier>(); \
		if (mm) {                                                                   \
			mm->set_axis(m_index, p_on);                                            \
			if (!mm->get_x() && !mm->get_y() && !mm->get_z()) {                    \
				_remove_modifier(Ref<HewnModifier>(mm));                              \
			}                                                                       \
		}                                                                           \
	}                                                                               \
	bool HewnMesh3D::get_##m_name() const {                                    \
		HewnMirrorModifier *mm = _first_modifier<HewnMirrorModifier>();                \
		return mm && mm->get_axis(m_index);                                         \
	}
HW_MOD_BOOL(mirror_x, 0)
HW_MOD_BOOL(mirror_y, 1)
HW_MOD_BOOL(mirror_z, 2)
#undef HW_MOD_BOOL

void HewnMesh3D::set_mirror_merge(float p_dist) {
	if (HewnMirrorModifier *mm = _first_modifier<HewnMirrorModifier>()) {
		mm->set_merge_distance(p_dist);
	}
}

float HewnMesh3D::get_mirror_merge() const {
	HewnMirrorModifier *mm = _first_modifier<HewnMirrorModifier>();
	return mm ? mm->get_merge_distance() : 0.001f;
}

void HewnMesh3D::set_solidify_thickness(float p_thickness) {
	const bool on = std::fabs(p_thickness) > 1e-9f;
	HewnSolidifyModifier *sm = on ? _ensure_modifier<HewnSolidifyModifier>() : _first_modifier<HewnSolidifyModifier>();
	if (sm && on) {
		sm->set_thickness(p_thickness);
	} else if (sm) {
		_remove_modifier(Ref<HewnModifier>(sm));
	}
}

float HewnMesh3D::get_solidify_thickness() const {
	HewnSolidifyModifier *sm = _first_modifier<HewnSolidifyModifier>();
	return sm ? sm->get_thickness() : 0.0f;
}

void HewnMesh3D::set_solidify_offset(float p_offset) {
	if (HewnSolidifyModifier *sm = _first_modifier<HewnSolidifyModifier>()) {
		sm->set_offset(p_offset);
	}
}

float HewnMesh3D::get_solidify_offset() const {
	HewnSolidifyModifier *sm = _first_modifier<HewnSolidifyModifier>();
	return sm ? sm->get_offset() : -1.0f;
}

void HewnMesh3D::apply_modifier(int p_index) {
	if (p_index < 0 || p_index >= modifiers.size()) {
		return;
	}
	const Ref<HewnModifier> mod = modifiers[p_index];
	if (mod.is_valid()) {
		hewn::Mesh m = data;
		csg_materials.clear();
		if (auto script = Object::cast_to<HewnScriptModifier>(mod.ptr())) {
			if (!script->try_apply(m)) return;
		} else {
			mod->apply(m, this);
		}
		data = m;
		_bake_boolean_materials();
	}
	TypedArray<HewnModifier> rest = modifiers.duplicate();
	rest.remove_at(p_index);
	set_modifiers(rest);
	selection.clear();
	commit(true);
	notify_property_list_changed();
}

void HewnMesh3D::apply_modifiers() {
	if (!has_modifiers()) {
		return;
	}
	bool complete;
	hewn::Mesh result = evaluated_mesh(&complete);
	if (!complete) return;
	data = std::move(result);
	_bake_boolean_materials();
	set_modifiers(TypedArray<HewnModifier>());
	selection.clear();
	commit(true);
	notify_property_list_changed();
}

// ------------------------------------------------------------------ serialization

namespace {
template <typename P, typename T>
P hw_packed(const std::vector<T> &p_src) {
	P out;
	out.resize((int64_t)p_src.size());
	if (!p_src.empty()) {
		std::memcpy(out.ptrw(), p_src.data(), p_src.size() * sizeof(T));
	}
	return out;
}
} // namespace

Dictionary HewnMesh3D::get_mesh_data() const {
	// (built in std::vector and copied over at once: a Packed array's push_back goes through the engine each time)
	std::vector<Vector3> positions(data.pos.begin(), data.pos.end());
	std::vector<int32_t> sizes, indices, mats, roles, smooth, uv_group, flags, hs_cells, hs_atlas_of, hs_locks;
	bool any_hs = false;
	std::vector<Vector2> uvs;
	std::vector<Color> colors, customs;
	std::vector<float> uvp;
	size_t corners = 0;
	for (const hewn::Face &f : data.faces) {
		corners += f.v.size();
	}
	indices.reserve(corners);
	uvs.reserve(corners);
	colors.reserve(corners);
	sizes.reserve(data.faces.size());
	uvp.reserve(data.faces.size() * 5);
	bool any_custom = false, any_uv2 = false;
	for (const hewn::Face &f : data.faces) {
		any_custom = any_custom || !f.cust.empty();
		any_uv2 = any_uv2 || (!f.uv2.empty() && f.uv2.size() == f.v.size());
	}
	PackedVector2Array uv2s;
	PackedInt32Array pins;
	for (const hewn::Face &f : data.faces) {
		sizes.push_back(f.size());
		for (int i = 0; i < f.size(); i++) {
			if (f.uv_pins.size() == f.v.size() && f.uv_pins[i]) {
				pins.push_back((int)indices.size());
				pins.push_back(f.uv_pins[i]);
			}
			indices.push_back(f.v[i]);
			uvs.push_back(i < (int)f.uv.size() ? f.uv[i] : Vector2());
			colors.push_back(i < (int)f.col.size() ? f.col[i] : Color(1, 1, 1, 1));
			if (any_uv2) {
				uv2s.push_back(f.uv2.size() == f.v.size() ? f.uv2[i] : Vector2());
			}
			for (int c = 0; any_custom && c < 4; c++) {
				customs.push_back(f.cust.size() >= (size_t)(i + 1) * 4 ? f.cust[i * 4 + c] : Color(0, 0, 0, 0));
			}
		}
		mats.push_back(f.material);
		roles.push_back(f.role);
		smooth.push_back(f.smooth);
		uv_group.push_back(f.uv_group);
		int fl = (f.manual_uv ? 1 : 0) | (f.uvp.world ? 2 : 0) | (f.uvp.flip_u ? 4 : 0) | (f.uvp.flip_v ? 8 : 0) | (f.uvp.swap ? 16 : 0) | (f.hidden ? 64 : 0);
		fl |= (f.double_sided ? 1 : 0) << 25;
		fl |= (f.hs_fixed ? 1 : 0) << 26;
		hs_cells.push_back(f.hs_cell);
		hs_atlas_of.push_back(f.hs_atlas);
		hs_locks.push_back(f.hs_lock);
		any_hs = any_hs || f.hs_lock >= 0;
		any_hs = any_hs || f.hs_cell >= 0;
		fl |= (f.uvp.axis >= 0 && f.uvp.axis < 6 ? f.uvp.axis + 1 : 0) << 20; // (world UVs: the axis it is projected along)
		fl |= f.uvp.fill << 8;
		fl |= (f.strength == 2 ? 1 : f.strength == 0 ? 2 : 0) << 16;
		fl |= (f.uvp.face_aligned ? 1 : 0) << 23;
		fl |= (f.uv2.size() == f.v.size() && !f.uv2.empty() ? 1 : 0) << 24;
		flags.push_back(fl);
		uvp.push_back(f.uvp.scale.x);
		uvp.push_back(f.uvp.scale.y);
		uvp.push_back(f.uvp.offset.x);
		uvp.push_back(f.uvp.offset.y);
		uvp.push_back(f.uvp.rotation);
	}
	Dictionary d;
	d["positions"] = hw_packed<PackedVector3Array>(positions);
	d["face_sizes"] = hw_packed<PackedInt32Array>(sizes);
	d["face_indices"] = hw_packed<PackedInt32Array>(indices);
	if (!pins.is_empty()) d["uv_pins"] = pins;
	d["face_uvs"] = hw_packed<PackedVector2Array>(uvs);
	bool any_color = false; // (nothing painted: no colors saved, they load as white)
	for (int64_t i = 0; i < colors.size() && !any_color; i++) {
		any_color = colors[i] != Color(1, 1, 1, 1);
	}
	if (any_color) {
		d["face_colors"] = hw_packed<PackedColorArray>(colors);
	}
	if (any_custom) {
		d["face_custom"] = hw_packed<PackedColorArray>(customs); // (CUSTOM0..3, 4 per corner)
	}
	if (any_uv2) {
		d["face_uv2"] = uv2s; // (the hand made UV2, per corner: only the faces with the flag)
	}
	d["face_materials"] = hw_packed<PackedInt32Array>(mats);
	d["face_roles"] = hw_packed<PackedInt32Array>(roles);
	d["face_smooth"] = hw_packed<PackedInt32Array>(smooth);
	d["face_uv_groups"] = hw_packed<PackedInt32Array>(uv_group);
	d["face_flags"] = hw_packed<PackedInt32Array>(flags);
	if (any_hs) {
		d["face_hotspots"] = hw_packed<PackedInt32Array>(hs_cells); // (the hotspot cell of each face)
		d["face_hotspot_atlases"] = hw_packed<PackedInt32Array>(hs_atlas_of); // (which atlas of the mesh's it is of)
		d["face_hotspot_locks"] = hw_packed<PackedInt32Array>(hs_locks); // (held to that atlas by hand, -1: not)
	}
	// edge / vertex attributes (only edges that still exist)
	{
		// (the edges of the faces: only looked up when there are marks to keep)
		std::unordered_set<uint64_t> exist;
		if (!data.edge_attrs.empty()) {
			for (const hewn::Face &F : data.faces) {
				for (int i = 0; i < F.size(); i++) {
					exist.insert(hewn::ekey(F.v[i], F.v[(i + 1) % F.size()]));
				}
			}
		}
		PackedInt32Array pairs, eflags, vids;
		PackedFloat32Array crease, bevel, vcrease;
		for (const auto &kv : data.edge_attrs) {
			const int a = (int)(kv.first >> 32), b = (int)(kv.first & 0xffffffffu);
			if (kv.second.empty() || !exist.count(hewn::ekey(a, b))) {
				continue;
			}
			pairs.push_back(a);
			pairs.push_back(b);
			eflags.push_back((kv.second.seam ? 1 : 0) | (kv.second.sharp ? 2 : 0));
			crease.push_back(kv.second.crease);
			bevel.push_back(kv.second.bevel_weight);
		}
		for (const auto &kv : data.vert_crease) {
			if (kv.second > 0.0f && kv.first < (int)data.pos.size()) {
				vids.push_back(kv.first);
				vcrease.push_back(kv.second);
			}
		}
		if (!pairs.is_empty()) {
			d["edge_attr_pairs"] = pairs;
			d["edge_attr_flags"] = eflags;
			d["edge_attr_crease"] = crease;
			d["edge_attr_bevel"] = bevel;
		}
		if (!vids.is_empty()) {
			d["vert_crease_ids"] = vids;
			d["vert_crease_values"] = vcrease;
		}
	}
	if (!data.weights.empty() && data.weights.size() == data.pos.size()) {
		// skinning: per vertex where its pairs start, then the pairs (bone, weight)
		PackedInt32Array off, bones;
		PackedFloat32Array vals;
		for (const auto &w : data.weights) {
			off.push_back((int)bones.size());
			for (const auto &p : w) {
				bones.push_back(p.first);
				vals.push_back(p.second);
			}
		}
		off.push_back((int)bones.size());
		d["weight_offsets"] = off;
		d["weight_bones"] = bones;
		d["weight_values"] = vals;
	}
	if (!data.wires.empty()) {
		PackedInt32Array wires;
		for (const std::pair<int, int> &w : data.wires) {
			wires.push_back(w.first);
			wires.push_back(w.second);
		}
		d["wires"] = wires;
	}
	if (!data.points.empty()) {
		PackedInt32Array pts;
		for (int v : data.points) {
			pts.push_back(v);
		}
		d["points"] = pts;
	}
	d["face_uv_params"] = hw_packed<PackedFloat32Array>(uvp);
	if (lightmap_uv2 && !uv2_faces.empty()) {
		PackedVector2Array uv2;
		for (const std::vector<Vector2> &fu : uv2_faces) {
			for (const Vector2 &q : fu) {
				uv2.push_back(q);
			}
		}
		d["lightmap_uv2"] = uv2;
		d["lightmap_hash"] = (int64_t)uv2_hash;
		d["lightmap_size"] = uv2_size;
	}
	return d;
}

void HewnMesh3D::set_mesh_data(const Dictionary &d) {
	HW_PROF("set_mesh_data");
	const PackedVector3Array positions = d.get("positions", PackedVector3Array());
	const PackedInt32Array sizes = d.get("face_sizes", PackedInt32Array());
	const PackedInt32Array indices = d.get("face_indices", PackedInt32Array());
	const PackedVector2Array uvs = d.get("face_uvs", PackedVector2Array());
	const PackedColorArray colors = d.get("face_colors", PackedColorArray());
	const PackedColorArray customs = d.get("face_custom", PackedColorArray());
	const PackedVector2Array uv2s = d.get("face_uv2", PackedVector2Array());
	const PackedInt32Array mats = d.get("face_materials", PackedInt32Array());
	const PackedInt32Array roles = d.get("face_roles", PackedInt32Array());
	const PackedInt32Array smooth = d.get("face_smooth", PackedInt32Array());
	const PackedInt32Array uv_group = d.get("face_uv_groups", PackedInt32Array());
	const PackedInt32Array flags = d.get("face_flags", PackedInt32Array());
	const PackedInt32Array hs_cells = d.get("face_hotspots", PackedInt32Array());
	const PackedInt32Array hs_atlas_of = d.get("face_hotspot_atlases", PackedInt32Array());
	const PackedInt32Array hs_locks = d.get("face_hotspot_locks", PackedInt32Array());
	const PackedFloat32Array uvp = d.get("face_uv_params", PackedFloat32Array());
	// (read through raw pointers: operator[] goes through the engine for every element)
	const auto *positions_p = positions.ptr();
	const auto *sizes_p = sizes.ptr();
	const auto *indices_p = indices.ptr();
	const PackedInt32Array pins = d.get("uv_pins", PackedInt32Array());
	int pin = 0;
	const auto *uvs_p = uvs.ptr();
	const auto *colors_p = colors.ptr();
	const auto *customs_p = customs.ptr();
	const auto *mats_p = mats.ptr();
	const auto *roles_p = roles.ptr();
	const auto *smooth_p = smooth.ptr();
	const auto *uv_group_p = uv_group.ptr();
	const auto *flags_p = flags.ptr();
	const auto *uvp_p = uvp.ptr();
	const int32_t *hs_cells_p = hs_cells.ptr(), *hs_atlas_p = hs_atlas_of.ptr(), *hs_locks_p = hs_locks.ptr();
	const int64_t hs_cells_n = hs_cells.size(), hs_atlas_n = hs_atlas_of.size(), hs_locks_n = hs_locks.size();
	const int64_t positions_n = positions.size();
	const int64_t sizes_n = sizes.size();
	const int64_t indices_n = indices.size();
	const int64_t uvs_n = uvs.size();
	const int64_t colors_n = colors.size();
	const int64_t customs_n = customs.size();
	const int64_t mats_n = mats.size();
	const int64_t roles_n = roles.size();
	const int64_t smooth_n = smooth.size();
	const int64_t uv_group_n = uv_group.size();
	const int64_t flags_n = flags.size();
	const int64_t uvp_n = uvp.size();
	data.clear();
	data.pos.reserve(positions_n);
	data.faces.reserve(sizes_n);
	for (int64_t i = 0; i < positions_n; i++) {
		data.pos.push_back(positions_p[i]);
	}
	int64_t k = 0;
	for (int64_t f = 0; f < sizes_n; f++) {
		const int n = sizes_p[f];
		if (n < 0 || k + n > indices_n) {
			break;
		}
		hewn::Face F;
		F.v.reserve(n);
		F.uv.reserve(n);
		F.col.reserve(n);
		for (int i = 0; i < n; i++, k++) {
			F.v.push_back(indices_p[k]);
			if (pin + 1 < pins.size() && pins[pin] == k) {
				F.uv_pins.resize(n);
				F.uv_pins[i] = pins[pin + 1] & 3;
				pin += 2;
			}
			F.uv.push_back(k < uvs_n ? uvs_p[k] : Vector2());
			F.col.push_back(k < colors_n ? colors_p[k] : Color(1, 1, 1, 1));
			if ((k + 1) * 4 <= customs_n) {
				for (int c = 0; c < 4; c++) {
					F.cust.push_back(customs_p[k * 4 + c]);
				}
			}
		}
		F.material = f < mats_n ? mats_p[f] : 0;
		F.role = f < roles_n ? roles_p[f] : 0;
		F.smooth = f < smooth_n ? smooth_p[f] : 0;
		F.uv_group = f < uv_group_n ? uv_group_p[f] : 0;
		const int fl = f < flags_n ? flags_p[f] : 0;
		F.manual_uv = fl & 1;
		F.uvp.world = fl & 2;
		F.uvp.flip_u = fl & 4;
		F.uvp.flip_v = fl & 8;
		F.uvp.swap = fl & 16;
		F.hidden = fl & 64;
		F.double_sided = (fl >> 25) & 1;
		F.hs_fixed = (fl >> 26) & 1;
		F.hs_cell = f < hs_cells_n ? hs_cells_p[f] : -1;
		F.hs_atlas = f < hs_atlas_n ? hs_atlas_p[f] : 0;
		F.hs_lock = f < hs_locks_n ? hs_locks_p[f] : -1;
		F.uvp.fill = (fl >> 8) & 0xff;
		F.strength = ((fl >> 16) & 3) == 1 ? 2 : ((fl >> 16) & 3) == 2 ? 0 : 1;
		F.uvp.axis = ((fl >> 20) & 7) - 1;
		F.uvp.face_aligned = (fl >> 23) & 1;
		if (((fl >> 24) & 1) && k <= uv2s.size()) {
			for (int i = 0; i < n; i++) {
				F.uv2.push_back(uv2s[k - n + i]);
			}
		}
		if ((f + 1) * 5 <= uvp_n) {
			F.uvp.scale = Vector2(uvp_p[f * 5], uvp_p[f * 5 + 1]);
			F.uvp.offset = Vector2(uvp_p[f * 5 + 2], uvp_p[f * 5 + 3]);
			F.uvp.rotation = uvp_p[f * 5 + 4];
		}
		data.faces.push_back(std::move(F));
	}
	const PackedInt32Array pairs = d.get("edge_attr_pairs", PackedInt32Array());
	const PackedInt32Array eflags = d.get("edge_attr_flags", PackedInt32Array());
	const PackedFloat32Array crease = d.get("edge_attr_crease", PackedFloat32Array());
	const PackedFloat32Array bevel = d.get("edge_attr_bevel", PackedFloat32Array());
	for (int64_t i = 0; i + 1 < pairs.size(); i += 2) {
		const int64_t k = i / 2;
		hewn::EdgeAttr ea;
		const int fl = k < eflags.size() ? eflags[k] : 0;
		ea.seam = fl & 1;
		ea.sharp = fl & 2;
		ea.crease = k < crease.size() ? crease[k] : 0.0f;
		ea.bevel_weight = k < bevel.size() ? bevel[k] : 0.0f;
		data.edge_attrs[hewn::ekey(pairs[i], pairs[i + 1])] = ea;
	}
	{
		const PackedInt32Array off = d.get("weight_offsets", PackedInt32Array());
		const PackedInt32Array bones = d.get("weight_bones", PackedInt32Array());
		const PackedFloat32Array vals = d.get("weight_values", PackedFloat32Array());
		wref_pos.clear();
		wref_w.clear(); // (the weights are these, or none: not taken from before)
		if (off.size() == (int64_t)data.pos.size() + 1 && bones.size() == vals.size()) {
			data.weights.resize(data.pos.size());
			for (size_t v = 0; v < data.pos.size(); v++) {
				for (int k = off[v]; k < off[v + 1] && k < bones.size(); k++) {
					data.weights[v].push_back({ bones[k], vals[k] });
				}
			}
		}
	}
	const PackedInt32Array vids = d.get("vert_crease_ids", PackedInt32Array());
	const PackedFloat32Array vcrease = d.get("vert_crease_values", PackedFloat32Array());
	for (int64_t i = 0; i < vids.size() && i < vcrease.size(); i++) {
		data.vert_crease[vids[i]] = vcrease[i];
	}
	const PackedInt32Array wires = d.get("wires", PackedInt32Array());
	for (int64_t i = 0; i + 1 < wires.size(); i += 2) {
		data.wires.push_back({ wires[i], wires[i + 1] });
	}
	const PackedInt32Array pts = d.get("points", PackedInt32Array());
	for (int64_t i = 0; i < pts.size(); i++) {
		data.points.push_back(pts[i]);
	}
	hewn::clean_wires(data);
	// lightmap UVs as saved (kept while the geometry they were made for is the same)
	const PackedVector2Array luv = d.get("lightmap_uv2", PackedVector2Array());
	if (!luv.is_empty()) {
		uv2_hash = (uint64_t)(int64_t)d.get("lightmap_hash", 0);
		uv2_size = d.get("lightmap_size", Vector2i());
		uv2_faces.clear();
		int64_t q = 0;
		for (int64_t f = 0; f < sizes.size(); f++) {
			std::vector<Vector2> fu;
			for (int i = 0; i < sizes[f]; i++) {
				fu.push_back(q < luv.size() ? luv[q] : Vector2());
				q++;
			}
			uv2_faces.push_back(fu);
		}
	}
	selection.clear();
	rebuild();
}

Dictionary HewnMesh3D::get_state() const {
	HW_PROF("get_state");
	Dictionary d = get_mesh_data();
	d["shape"] = shape;
	d["shape_params"] = shape_params.duplicate();
	d["poly_points"] = poly_points;
	d["roof_sides"] = roof_sides;
	d["sel_verts"] = to_packed(selection.verts);
	d["sel_edges"] = edges_to_packed(selection.edges);
	d["sel_faces"] = to_packed(selection.faces);
	d["collision_mode"] = (int)collision_mode; // (an edit can change it: a box no longer a box)
	return d;
}

// The shape made by its parameters is gone (its geometry edited): a collision that was its primitive (a box, a ball, a
// cylinder, a capsule as its parameters or bounds made it) becomes its triangles.
void HewnMesh3D::_shape_lost() {
	switch (collision_mode) {
		case COLLISION_BOX:
		case COLLISION_CAPSULE:
		case COLLISION_CYLINDER:
		case COLLISION_SPHERE:
		case COLLISION_PRIMITIVE:
			collision_mode = COLLISION_TRIMESH;
			collision_key = 0;
			break;
		default:
			break;
	}
}

PackedByteArray HewnMesh3D::pack_state(const Dictionary &p_state) {
	const PackedByteArray raw = UtilityFunctions::var_to_bytes(p_state);
	PackedByteArray out;
	out.resize(8);
	out.encode_u64(0, (uint64_t)raw.size()); // (its size first: to unpack it)
	out.append_array(raw.compress(FileAccess::COMPRESSION_ZSTD));
	return out;
}

void HewnMesh3D::set_state_packed(const PackedByteArray &p_packed) {
	if (p_packed.size() < 8) {
		return;
	}
	const int64_t size = (int64_t)p_packed.decode_u64(0);
	const PackedByteArray raw = p_packed.slice(8).decompress(size, FileAccess::COMPRESSION_ZSTD);
	const Variant v = UtilityFunctions::bytes_to_var(raw);
	if (v.get_type() == Variant::DICTIONARY) {
		set_state(v);
	}
}

void HewnMesh3D::set_state(const Dictionary &p_state) {
	HW_PROF("set_state");
	const int old_shape = shape;
	shape = p_state.get("shape", shape);
	shape_params = Dictionary(p_state.get("shape_params", shape_params)).duplicate();
	poly_points = p_state.get("poly_points", poly_points);
	roof_sides = p_state.get("roof_sides", roof_sides);
	if (p_state.has("collision_mode") && (int)p_state["collision_mode"] != (int)collision_mode) {
		collision_mode = (CollisionMode)(int)p_state["collision_mode"];
		collision_key = 0;
		notify_property_list_changed();
	}
	set_mesh_data(p_state);
	const int nv = (int)data.pos.size(), nf = (int)data.faces.size();
	for (int v : to_vec(p_state.get("sel_verts", PackedInt32Array()))) {
		if (v >= 0 && v < nv) {
			selection.verts.push_back(v);
		}
	}
	for (const hewn::Edge &e : to_edges(p_state.get("sel_edges", PackedInt32Array()))) {
		if (e.a >= 0 && e.b < nv) {
			selection.edges.push_back(e);
		}
	}
	for (int f : to_vec(p_state.get("sel_faces", PackedInt32Array()))) {
		if (f >= 0 && f < nf) {
			selection.faces.push_back(f);
		}
	}
	if (old_shape != shape) {
		notify_property_list_changed();
	}
	update_gizmos();
}

PackedInt32Array HewnMesh3D::get_selected_vertices() const { return to_packed(selection.verts); }
PackedInt32Array HewnMesh3D::get_selected_edges() const { return edges_to_packed(selection.edges); }
PackedInt32Array HewnMesh3D::get_selected_faces() const { return to_packed(selection.faces); }

static PackedInt32Array unique_indices(const PackedInt32Array &p_indices, int p_limit) {
	PackedInt32Array result;
	std::unordered_set<int> seen;
	for (int i : p_indices) {
		if (i >= 0 && i < p_limit && seen.insert(i).second) {
			result.push_back(i);
		}
	}
	return result;
}

void HewnMesh3D::select_vertices(const PackedInt32Array &p_indices) {
	Dictionary state;
	state["sel_verts"] = unique_indices(p_indices, (int)data.pos.size());
	set_selection_state(state);
}

void HewnMesh3D::select_faces(const PackedInt32Array &p_indices) {
	Dictionary state;
	state["sel_faces"] = unique_indices(p_indices, (int)data.faces.size());
	set_selection_state(state);
}

void HewnMesh3D::select_edges(const PackedInt32Array &p_indices) {
	hewn::Topology t;
	t.build(data);
	std::unordered_set<int> seen;
	std::vector<hewn::Edge> edges;
	for (int i = 1; i < p_indices.size(); i += 2) {
		int id = t.find_edge(p_indices[i - 1], p_indices[i]);
		if (id >= 0 && seen.insert(id).second) {
			edges.push_back(t.edges[id]);
		}
	}
	Dictionary state;
	state["sel_edges"] = edges_to_packed(edges);
	set_selection_state(state);
}

void HewnMesh3D::select_all() {
	hewn::Topology t;
	t.build(data);
	selection.verts = hewn::sel::all_verts(data);
	selection.edges = hewn::sel::all_edges(data, t);
	selection.faces = hewn::sel::all_faces(data);
	update_gizmos();
	emit_signal("selection_restored");
}

void HewnMesh3D::invert_selection() {
	hewn::Topology t;
	t.build(data);
	selection.verts = hewn::sel::invert_verts(data, selection.verts);
	selection.edges = hewn::sel::invert_edges(data, t, selection.edges);
	selection.faces = hewn::sel::invert_faces(data, selection.faces);
	update_gizmos();
	emit_signal("selection_restored");
}

void HewnMesh3D::deselect_all() {
	set_selection_state(Dictionary());
}

bool HewnMesh3D::set_vertex_positions(const PackedInt32Array &p_indices, const PackedVector3Array &p_positions) {
	if (p_indices.size() != p_positions.size()) {
		return false;
	}
	for (int i = 0; i < p_indices.size(); i++) {
		if (p_indices[i] < 0 || p_indices[i] >= (int)data.pos.size() || !p_positions[i].is_finite()) {
			return false;
		}
	}
	for (int i = 0; i < p_indices.size(); i++) {
		data.pos[p_indices[i]] = p_positions[i];
	}
	if (!p_indices.is_empty()) {
		commit();
	}
	return true;
}

Dictionary HewnMesh3D::get_selection_state() const {
	Dictionary d;
	d["sel_verts"] = to_packed(selection.verts);
	d["sel_edges"] = edges_to_packed(selection.edges);
	d["sel_faces"] = to_packed(selection.faces);
	return d;
}

void HewnMesh3D::set_selection_state(const Dictionary &p_state) {
	selection.clear();
	const int nv = (int)data.pos.size(), nf = (int)data.faces.size();
	for (int v : to_vec(p_state.get("sel_verts", PackedInt32Array()))) {
		if (v >= 0 && v < nv) {
			selection.verts.push_back(v);
		}
	}
	for (const hewn::Edge &e : to_edges(p_state.get("sel_edges", PackedInt32Array()))) {
		if (e.a >= 0 && e.a < nv && e.b >= 0 && e.b < nv) {
			selection.edges.push_back(e);
		}
	}
	for (int f : to_vec(p_state.get("sel_faces", PackedInt32Array()))) {
		if (f >= 0 && f < nf) {
			selection.faces.push_back(f);
		}
	}
	update_gizmos();
	emit_signal("selection_restored");
}

// ------------------------------------------------------------------ selection queries

PackedInt32Array HewnMesh3D::get_edge_loop(int p_a, int p_b) const {
	hewn::Topology t;
	t.build(data);
	return edges_to_packed(hewn::sel::edge_loop(data, t, hewn::Edge(p_a, p_b)));
}

PackedInt32Array HewnMesh3D::get_edge_ring(int p_a, int p_b) const {
	hewn::Topology t;
	t.build(data);
	return edges_to_packed(hewn::sel::edge_ring(data, t, hewn::Edge(p_a, p_b)));
}

PackedInt32Array HewnMesh3D::get_face_loop(int p_face, int p_a, int p_b) const {
	hewn::Topology t;
	t.build(data);
	return to_packed(hewn::sel::face_loop(data, t, p_face, hewn::Edge(p_a, p_b)));
}

PackedInt32Array HewnMesh3D::grow_faces(const PackedInt32Array &p_faces, float p_max_angle) const {
	hewn::Topology t;
	t.build(data);
	return to_packed(hewn::sel::grow_faces(data, t, to_vec(p_faces), p_max_angle));
}

PackedInt32Array HewnMesh3D::get_linked_faces(const PackedInt32Array &p_faces) const {
	hewn::Topology t;
	t.build(data);
	return to_packed(hewn::sel::linked_faces(data, t, to_vec(p_faces)));
}

// ------------------------------------------------------------------ materials & collision

void HewnMesh3D::set_materials(const TypedArray<Material> &p_materials) {
	materials = p_materials;
	rebuild();
}

TypedArray<Material> HewnMesh3D::get_materials() const {
	return materials;
}

Ref<Material> HewnMesh3D::get_material_for_slot(int p_slot) const {
	if (p_slot >= 0 && p_slot < materials.size()) {
		Ref<Material> m = materials[p_slot];
		if (m.is_valid()) {
			return m;
		}
	} else if (p_slot >= materials.size() && p_slot - materials.size() < (int64_t)csg_materials.size()) {
		Ref<Material> m = csg_materials[p_slot - materials.size()]; // a brush's material
		if (m.is_valid()) {
			return m;
		}
	}
	return get_default_material();
}

int HewnMesh3D::add_material_slot(const Ref<Material> &p_material) {
	for (int i = 0; i < materials.size(); i++) {
		if (Ref<Material>(materials[i]) == p_material) {
			return i;
		}
	}
	materials.push_back(p_material);
	return materials.size() - 1;
}

void HewnMesh3D::set_collision_mode(CollisionMode p_mode) {
	collision_mode = (CollisionMode)CLAMP((int)p_mode, 0, (int)COLLISION_SIMPLIFIED_TRIMESH);
	notify_property_list_changed(); // (each mode its own fields)
	if (is_inside_tree()) {
		_update_collision();
	}
}

void HewnMesh3D::set_collision_ratio(float p_value) {
	collision_ratio = CLAMP(p_value, 0.01f, 1.0f);
	if (is_inside_tree()) {
		_update_collision();
	}
}

void HewnMesh3D::set_collision_max_pieces(int p_value) {
	collision_max_pieces = CLAMP(p_value, 1, 64);
	if (is_inside_tree()) {
		_update_collision();
	}
}

void HewnMesh3D::set_collision_axis(int p_value) {
	collision_axis = CLAMP(p_value, 0, 3);
	if (is_inside_tree()) {
		_update_collision();
	}
}

void HewnMesh3D::set_collision_metadata(const Dictionary &p_value) {
	collision_metadata = p_value;
	if (body) {
		apply_collision_tags(body);
	}
}

void HewnMesh3D::set_collision_layer(uint32_t p_value) {
	collision_layer = p_value;
	if (body) {
		apply_collision_tags(body);
	}
}

void HewnMesh3D::set_collision_mask(uint32_t p_value) {
	collision_mask = p_value;
	if (body) {
		apply_collision_tags(body);
	}
}

void HewnMesh3D::set_collision_groups(const PackedStringArray &p_value) {
	collision_groups = p_value;
	if (body) {
		apply_collision_tags(body);
	}
}

void HewnMesh3D::apply_collision_tags(Node *p_body) const {
	if (!p_body) {
		return;
	}
	if (StaticBody3D *sb = Object::cast_to<StaticBody3D>(p_body)) {
		sb->set_collision_layer(collision_layer);
		sb->set_collision_mask(collision_mask);
	}
	const Array keys = collision_metadata.keys();
	for (int64_t i = 0; i < keys.size(); i++) {
		p_body->set_meta(StringName(String(keys[i])), collision_metadata[keys[i]]);
	}
	for (int64_t i = 0; i < collision_groups.size(); i++) {
		if (!collision_groups[i].strip_edges().is_empty()) {
			p_body->add_to_group(StringName(collision_groups[i].strip_edges()), true);
		}
	}
	if (collision_script.is_valid() && !Engine::get_singleton()->is_editor_hint() && Object::cast_to<StaticBody3D>(p_body)) {
		p_body->set_script(collision_script); // (running in place of the baked level)
	}
}

bool HewnMesh3D::can_primitive_collision() const {
	return shape == hewn::shapes::CUBE || shape == hewn::shapes::CYLINDER || shape == hewn::shapes::SPHERE || shape == hewn::shapes::CAPSULE;
}

// A parametric shape's own collision: its parameters exactly (an oval cylinder / capsule: no).
bool HewnMesh3D::_primitive_collision(std::vector<CollisionPart> &r_parts, const Vector3 &p_mid) const {
	const Transform3D at(Basis(), p_mid); // (the shape centered on its triangles)
	if (shape == hewn::shapes::CUBE) {
		Ref<BoxShape3D> b;
		b.instantiate();
		b->set_size(Vector3(get_shape_param("width"), get_shape_param("height"), get_shape_param("depth")));
		r_parts.push_back({ b, at });
		return true;
	}
	if (shape == hewn::shapes::SPHERE) {
		Ref<SphereShape3D> sp;
		sp.instantiate();
		sp->set_radius(get_shape_param("radius"));
		r_parts.push_back({ sp, at });
		return true;
	}
	const float rz = get_shape_param("radius_z");
	if (shape == hewn::shapes::CYLINDER && (rz <= 0.0f || std::fabs(rz - get_shape_param("radius")) < 1e-5f)) {
		Ref<CylinderShape3D> c;
		c.instantiate();
		c->set_radius(get_shape_param("radius"));
		c->set_height(get_shape_param("height"));
		r_parts.push_back({ c, at });
		return true;
	}
	if (shape == hewn::shapes::CAPSULE && (rz <= 0.0f || std::fabs(rz - get_shape_param("radius")) < 1e-5f)) {
		Ref<CapsuleShape3D> c;
		c.instantiate();
		c->set_radius(get_shape_param("radius"));
		c->set_height(MAX(get_shape_param("height"), get_shape_param("radius") * 2.0f));
		r_parts.push_back({ c, at });
		return true;
	}
	return false;
}

Array HewnMesh3D::get_collision_shapes() const {
	Array out;
	for (const CollisionPart &p : collision_parts) {
		Dictionary d;
		d["shape"] = p.shape;
		d["transform"] = p.xf;
		out.push_back(d);
	}
	return out;
}

HewnMesh3D::CollisionMode HewnMesh3D::get_collision_mode() const {
	return collision_mode;
}

// ------------------------------------------------------------------ script API: elements

int HewnMesh3D::get_vertex_count() const {
	return (int)data.pos.size();
}

int HewnMesh3D::get_face_count() const {
	return (int)data.faces.size();
}

PackedVector3Array HewnMesh3D::get_vertices() const {
	PackedVector3Array out;
	for (const Vector3 &p : data.pos) {
		out.push_back(p);
	}
	return out;
}

void HewnMesh3D::set_vertices(const PackedVector3Array &p_vertices, bool p_positions_only) {
	for (int64_t i = 0; i < p_vertices.size() && i < (int64_t)data.pos.size(); i++) {
		data.pos[i] = p_vertices[i];
	}
	if (p_positions_only) {
		commit_positions(); // (finish_positions() later makes the whole of it)
	} else {
		commit();
	}
}

Vector3 HewnMesh3D::get_vertex(int p_index) const {
	ERR_FAIL_INDEX_V(p_index, (int)data.pos.size(), Vector3());
	return data.pos[p_index];
}

void HewnMesh3D::set_vertex(int p_index, const Vector3 &p_pos) {
	ERR_FAIL_INDEX(p_index, (int)data.pos.size());
	data.pos[p_index] = p_pos;
	commit();
}

PackedInt32Array HewnMesh3D::get_face(int p_face) const {
	ERR_FAIL_INDEX_V(p_face, (int)data.faces.size(), PackedInt32Array());
	return to_packed(data.faces[p_face].v);
}

int HewnMesh3D::add_vertex(const Vector3 &p_pos) {
	return data.add_vertex(p_pos);
}

int HewnMesh3D::add_face(const PackedInt32Array &p_indices, int p_material) {
	ERR_FAIL_COND_V(p_indices.size() < 3, -1);
	hewn::Face f = hewn::make_face(to_vec(p_indices));
	f.material = p_material;
	for (int v : f.v) {
		ERR_FAIL_INDEX_V(v, (int)data.pos.size(), -1);
	}
	data.faces.push_back(f);
	commit();
	return (int)data.faces.size() - 1;
}

void HewnMesh3D::clear_mesh() {
	data.clear();
	selection.clear();
	commit();
}

int HewnMesh3D::get_face_role(int p_face) const {
	ERR_FAIL_INDEX_V(p_face, (int)data.faces.size(), 0);
	return data.faces[p_face].role;
}

// A material on faces (all of them when p_faces is empty), like painting a texture: the slots are
// bookkeeping (found or added here, the unused ones dropped).
void HewnMesh3D::apply_material(const Ref<Material> &p_material, const PackedInt32Array &p_faces) {
	int used = (int)materials.size();
	for (const hewn::Face &f : data.faces) {
		used = MAX(used, f.material + 1);
	}
	while (materials.size() < used) {
		materials.push_back(Ref<Material>()); // slots the faces use without a material (the default one)
	}
	int slot = -1;
	for (int i = 0; i < materials.size(); i++) {
		if (Ref<Material>(materials[i]) == p_material) {
			slot = i;
			break;
		}
	}
	if (slot < 0) {
		materials.push_back(p_material);
		slot = materials.size() - 1;
	}
	if (p_faces.is_empty()) {
		for (hewn::Face &f : data.faces) {
			f.material = slot;
		}
		center_auto_textures(); // (a parametric shape: its new texture's middle on the faces' middle)
	} else {
		for (int64_t i = 0; i < p_faces.size(); i++) {
			if (p_faces[i] >= 0 && p_faces[i] < (int)data.faces.size()) {
				data.faces[p_faces[i]].material = slot;
			}
		}
	}
	compact_materials();
}

// Drops the slots no face uses; equal materials share one slot.
void HewnMesh3D::compact_materials() {
	int count = MAX(1, (int)materials.size());
	for (const hewn::Face &f : data.faces) {
		count = MAX(count, f.material + 1);
	}
	std::vector<int> remap(count, -1);
	TypedArray<Material> kept;
	std::vector<char> used(remap.size(), 0);
	for (const hewn::Face &f : data.faces) {
		if (f.material >= 0 && f.material < (int)used.size()) {
			used[f.material] = 1;
		}
	}
	for (int i = 0; i < (int)remap.size(); i++) {
		if (!used[i]) {
			continue;
		}
		const Ref<Material> m = i < materials.size() ? Ref<Material>(materials[i]) : Ref<Material>();
		for (int j = 0; j < kept.size(); j++) {
			if (Ref<Material>(kept[j]) == m) {
				remap[i] = j;
				break;
			}
		}
		if (remap[i] < 0) {
			kept.push_back(m);
			remap[i] = kept.size() - 1;
		}
	}
	for (hewn::Face &f : data.faces) {
		f.material = f.material >= 0 && f.material < (int)remap.size() && remap[f.material] >= 0 ? remap[f.material] : 0;
	}
	materials = kept;
	rebuild();
}

int HewnMesh3D::get_face_material(int p_face) const {
	ERR_FAIL_INDEX_V(p_face, (int)data.faces.size(), 0);
	return data.faces[p_face].material;
}

void HewnMesh3D::set_face_material(int p_face, int p_material) {
	ERR_FAIL_INDEX(p_face, (int)data.faces.size());
	data.faces[p_face].material = MAX(0, p_material);
	commit(false);
}

int HewnMesh3D::get_face_smoothing(int p_face) const {
	ERR_FAIL_INDEX_V(p_face, (int)data.faces.size(), 0);
	return data.faces[p_face].smooth;
}

void HewnMesh3D::set_face_smoothing(int p_face, int p_group) {
	ERR_FAIL_INDEX(p_face, (int)data.faces.size());
	data.faces[p_face].smooth = MAX(0, p_group);
	commit(false);
}

void HewnMesh3D::set_face_color(int p_face, const Color &p_color) {
	ERR_FAIL_INDEX(p_face, (int)data.faces.size());
	hewn::Face &f = data.faces[p_face];
	f.ensure_attrs();
	for (Color &c : f.col) {
		c = p_color;
	}
	commit(false);
}

Vector3 HewnMesh3D::get_face_normal(int p_face) const {
	ERR_FAIL_INDEX_V(p_face, (int)data.faces.size(), Vector3());
	return hewn::face_normal(data, data.faces[p_face]);
}

Vector3 HewnMesh3D::get_face_center(int p_face) const {
	ERR_FAIL_INDEX_V(p_face, (int)data.faces.size(), Vector3());
	return hewn::face_center(data, data.faces[p_face]);
}

// ------------------------------------------------------------------ script API: operations

#define HW_FINISH()                                \
	hewn::remove_unused_vertices(data, &selection); \
	commit()

PackedInt32Array HewnMesh3D::extrude_faces(const PackedInt32Array &p_faces, float p_distance, bool p_individual, bool p_dissolve_orthogonal) {
	const int nf0 = (int)data.faces.size();
	std::vector<int> r = hewn::ops::extrude_faces(data, to_vec(p_faces), p_distance, p_individual);
	if (p_dissolve_orthogonal && !p_individual) {
		hewn::ops::dissolve_orthogonal(data, nf0, r);
	}
	HW_FINISH();
	return to_packed(r);
}

PackedInt32Array HewnMesh3D::inset_faces(const PackedInt32Array &p_faces, float p_amount, bool p_individual) {
	std::vector<int> r = hewn::ops::inset_faces(data, to_vec(p_faces), p_amount, p_individual);
	HW_FINISH();
	return to_packed(r);
}

void HewnMesh3D::delete_faces(const PackedInt32Array &p_faces) {
	hewn::ops::delete_faces(data, to_vec(p_faces));
	selection.faces.clear();
	HW_FINISH();
}

void HewnMesh3D::flip_faces(const PackedInt32Array &p_faces) {
	hewn::ops::flip_faces(data, to_vec(p_faces));
	commit();
}

PackedInt32Array HewnMesh3D::subdivide_faces(const PackedInt32Array &p_faces) {
	std::vector<int> r = hewn::ops::subdivide_faces(data, to_vec(p_faces));
	HW_FINISH();
	return to_packed(r);
}

PackedInt32Array HewnMesh3D::subdivide_faces_ex(const PackedInt32Array &p_faces, int p_cuts, float p_smoothness, bool p_ngons, float p_fractal, float p_along_normal, int p_seed) {
	std::vector<int> r = hewn::ops::subdivide_faces_ex(data, to_vec(p_faces), p_cuts, p_smoothness, p_ngons, p_fractal, p_along_normal, p_seed);
	HW_FINISH();
	return to_packed(r);
}

PackedInt32Array HewnMesh3D::triangulate_faces(const PackedInt32Array &p_faces) {
	std::vector<int> r = hewn::ops::triangulate_faces(data, to_vec(p_faces));
	HW_FINISH();
	return to_packed(r);
}

PackedInt32Array HewnMesh3D::merge_faces(const PackedInt32Array &p_faces) {
	std::vector<int> r = hewn::ops::merge_faces(data, to_vec(p_faces));
	HW_FINISH();
	return to_packed(r);
}

PackedInt32Array HewnMesh3D::detach_faces(const PackedInt32Array &p_faces) {
	std::vector<int> r = hewn::ops::detach_faces(data, to_vec(p_faces));
	HW_FINISH();
	return to_packed(r);
}

void HewnMesh3D::conform_normals() {
	hewn::ops::conform_normals(data, {});
	commit();
}

void HewnMesh3D::recalculate_normals(bool p_inside) {
	hewn::ops::recalc_normals(data, {}, p_inside);
	commit();
}

PackedInt32Array HewnMesh3D::bisect(const Vector3 &p_point, const Vector3 &p_normal, bool p_clear_inner, bool p_clear_outer, bool p_fill) {
	std::vector<hewn::Edge> r = hewn::ops::bisect(data, {}, p_point, p_normal, p_clear_inner, p_clear_outer, p_fill);
	HW_FINISH();
	return edges_to_packed(r);
}

bool HewnMesh3D::move_face_plane(int p_face, float p_delta, bool p_collapse) {
	hewn::Mesh planes, out;
	int pf = -1;
	if (!hewn::ops::convex_plane_mesh(data, p_face, planes, pf) || !hewn::ops::move_face_plane(planes, pf, p_delta, out, p_collapse)) {
		return false;
	}
	const bool same = out.faces.size() == data.faces.size();
	data = out;
	selection.verts.clear();
	selection.edges.clear();
	if (!same) {
		selection.faces.clear();
	}
	HW_FINISH();
	return true;
}

// ------------------------------------------------------------------ level design

std::vector<std::vector<int>> HewnMesh3D::unpack_loops(const PackedInt32Array &p_packed) {
	std::vector<std::vector<int>> out;
	for (int64_t i = 0; i < p_packed.size();) {
		const int n = p_packed[i++];
		std::vector<int> loop;
		for (int k = 0; k < n && i < p_packed.size(); k++) {
			loop.push_back(p_packed[i++]);
		}
		out.push_back(loop);
	}
	return out;
}

PackedInt32Array HewnMesh3D::cut_parts(const std::vector<std::vector<hewn::ops::CutPlane>> &p_parts, const PackedInt32Array &p_faces) {
	const std::vector<std::vector<int>> loops = hewn::ops::cut_volumes(data, to_vec(p_faces), p_parts, uv_transform());
	// unused vertices go: the hole loops follow the new indices
	std::vector<char> used(data.pos.size(), 0);
	for (const hewn::Face &f : data.faces) {
		for (int v : f.v) {
			used[v] = 1;
		}
	}
	for (const std::pair<int, int> &w : data.wires) {
		used[w.first] = used[w.second] = 1;
	}
	for (int v : data.points) {
		used[v] = 1;
	}
	std::vector<int> map(data.pos.size(), -1);
	int k = 0;
	for (size_t i = 0; i < used.size(); i++) {
		map[i] = used[i] ? k++ : -1;
	}
	PackedInt32Array out;
	for (const std::vector<int> &loop : loops) {
		out.push_back((int)loop.size());
		for (int v : loop) {
			out.push_back(map[v]);
		}
	}
	selection.clear();
	HW_FINISH();
	return out;
}

PackedInt32Array HewnMesh3D::cut_box(const AABB &p_box, const PackedInt32Array &p_faces) {
	// flush sides: faces lying on them (a floor under a door) stay
	const Vector3 lo = p_box.position, hi = p_box.get_end();
	std::vector<hewn::ops::CutPlane> planes;
	for (int a = 0; a < 3; a++) {
		Vector3 n;
		n[a] = 1.0f;
		planes.push_back({ n, hi[a] });
		planes.push_back({ -n, -lo[a] });
	}
	return cut_parts({ planes }, p_faces);
}

PackedInt32Array HewnMesh3D::bridge_holes(const PackedInt32Array &p_a, const PackedInt32Array &p_b) {
	const std::vector<int> r = hewn::ops::bridge_loops(data, to_vec(p_a), to_vec(p_b));
	commit();
	return to_packed(r);
}

PackedInt32Array HewnMesh3D::make_alcove(const PackedInt32Array &p_loop, float p_depth) {
	const std::vector<int> r = hewn::ops::alcove(data, to_vec(p_loop), p_depth);
	commit();
	return to_packed(r);
}

bool HewnMesh3D::wrap_texture(int p_from, int p_to, bool p_material) {
	const bool ok = hewn::wrap_uv(data, p_from, p_to, uv_transform(), p_material);
	rebuild();
	return ok;
}

PackedVector2Array HewnMesh3D::get_face_uvs(int p_face) const {
	PackedVector2Array out;
	std::vector<std::vector<Vector2>> uvs;
	hewn::compute_uvs(data, uv_transform(), uvs);
	if (p_face >= 0 && p_face < (int)uvs.size()) {
		for (const Vector2 &v : uvs[p_face]) {
			out.push_back(v);
		}
	}
	return out;
}

namespace {
// The optional material transform applies after projection, including on manual UVs.
Vector2 tile_of(const Ref<Material> &p_material) {
	Ref<BaseMaterial3D> bm = p_material;
	return bm.is_valid() ? Vector2(MAX(1e-6f, bm->get_uv1_scale().x), MAX(1e-6f, bm->get_uv1_scale().y)) : Vector2(1, 1);
}
} // namespace

Rect2 HewnMesh3D::get_uv_bounds(const PackedInt32Array &p_faces) const {
	std::vector<std::vector<Vector2>> uvs;
	hewn::compute_uvs(data, uv_transform(), uvs);
	std::vector<int> fs = to_vec(p_faces);
	if (fs.empty()) {
		for (int f = 0; f < (int)data.faces.size(); f++) {
			fs.push_back(f);
		}
	}
	Vector2 mn(1e30f, 1e30f), mx(-1e30f, -1e30f);
	for (int f : fs) {
		if (f < 0 || f >= (int)uvs.size()) {
			continue;
		}
		const Vector2 ms = tile_of(get_material_for_slot(data.faces[f].material));
		for (const Vector2 &q : uvs[f]) {
			mn = mn.min(q * ms);
			mx = mx.max(q * ms);
		}
	}
	return mn.x > mx.x ? Rect2() : Rect2(mn, mx - mn);
}

void HewnMesh3D::keep_uvs_by_hand(const PackedInt32Array &p_faces) {
	if (!hotspot_auto) {
		return;
	}
	for (int f : to_vec(p_faces)) {
		if (f >= 0 && f < (int)data.faces.size() && data.faces[f].hs_cell >= 0) {
			data.faces[f].hs_fixed = true; // (hotspotted, then edited by hand: Auto Hotspot leaves it as it is now)
		}
	}
}

bool HewnMesh3D::edit_uvs(const PackedInt32Array &p_faces, const String &p_op, const Array &p_args) {
	const Transform3D xf = uv_transform();
	std::vector<int> fs;
	for (int f : to_vec(p_faces)) {
		if (f >= 0 && f < (int)data.faces.size()) {
			fs.push_back(f);
		}
	}
	if (p_faces.is_empty()) {
		for (int f = 0; f < (int)data.faces.size(); f++) {
			fs.push_back(f);
		}
	}
	{
		PackedInt32Array kept;
		for (int f : fs) {
			kept.push_back(f);
		}
		keep_uvs_by_hand(kept);
	}
	if (fs.empty()) {
		return false;
	}
	auto arg = [&](int i, float def) { return i < p_args.size() ? (float)(double)p_args[i] : def; };
	std::vector<std::vector<Vector2>> uvs;
	hewn::compute_uvs(data, xf, uvs);
	// in tiles
	std::vector<Vector2> ms(fs.size());
	Vector2 mn(1e30f, 1e30f), mx(-1e30f, -1e30f);
	for (size_t i = 0; i < fs.size(); i++) {
		ms[i] = tile_of(get_material_for_slot(data.faces[fs[i]].material));
		for (Vector2 &q : uvs[fs[i]]) {
			q *= ms[i];
			mn = mn.min(q);
			mx = mx.max(q);
		}
	}
	const Vector2 size = mx - mn;
	Vector2 c = (mn + mx) * 0.5f;
	const bool rotate_like = p_op == "rotate" || p_op == "cycle";
	if ((rotate_like && p_args.size() >= 3) || ((p_op == "scale") && p_args.size() >= 4)) {
		c = rotate_like ? Vector2(arg(1, c.x), arg(2, c.y)) : Vector2(arg(2, c.x), arg(3, c.y));
	} else if ((p_op == "mirror_u" || p_op == "mirror_v") && p_args.size() >= 2) {
		c = Vector2(arg(0, c.x), arg(1, c.y));
	}
	auto rot = [&](const Vector2 &q, float deg) {
		const float a = deg * (float)(Math::PI / 180.0);
		const Vector2 d = q - c;
		return c + Vector2(d.x * std::cos(a) - d.y * std::sin(a), d.x * std::sin(a) + d.y * std::cos(a));
	};
	auto tile_edge = [](float lo, float hi, float h, bool center) {
		const float t = std::floor((lo + hi) * 0.5f); // the tile the middle is in
		if (h < 0.0f) {
			return t - lo;
		}
		if (h > 0.0f) {
			return t + 1.0f - hi;
		}
		return center ? t + 0.5f - (lo + hi) * 0.5f : 0.0f;
	};
	for (size_t i = 0; i < fs.size(); i++) {
		std::vector<Vector2> &u = uvs[fs[i]];
		if (p_op == "rotate") {
			// the texture turns on the face: its parameters, so a scale that differs per
			// axis does not shear it and it keeps following the geometry
			std::vector<Vector2> fu = u;
			for (Vector2 &q : fu) {
				q /= ms[i];
			}
			hewn::set_face_uvs(data, fs[i], xf, fu);
			hewn::Face &F = data.faces[fs[i]];
			if (!F.manual_uv) {
				const Vector2 cf = c / ms[i];
				const float a = F.uvp.rotation * (float)(Math::PI / 180.0), phi = arg(0, 90) * (float)(Math::PI / 180.0);
				auto r2 = [](const Vector2 &p, float ang) { return Vector2(p.x * std::cos(ang) - p.y * std::sin(ang), p.x * std::sin(ang) + p.y * std::cos(ang)); };
				const Vector2 s = F.uvp.scale * data.tile_density(F.material);
				const Vector2 d = cf - F.uvp.offset;
				const Vector2 raw_c = r2(Vector2(std::fabs(s.x) > 1e-9f ? d.x / s.x : 0.0f, std::fabs(s.y) > 1e-9f ? d.y / s.y : 0.0f), -a);
				const Vector2 q = r2(raw_c, a + phi);
				F.uvp.rotation += arg(0, 90);
				F.uvp.offset = cf - Vector2(q.x * s.x, q.y * s.y);
				continue;
			}
		}
		Vector2 fmn(1e30f, 1e30f), fmx(-1e30f, -1e30f);
		for (const Vector2 &q : u) {
			fmn = fmn.min(q);
			fmx = fmx.max(q);
		}
		const Vector2 fsz = fmx - fmn;
		for (Vector2 &q : u) {
			if (p_op == "move") {
				q += Vector2(arg(0, 0), arg(1, 0));
			} else if (p_op == "rotate") {
				q = rot(q, arg(0, 90));
			} else if (p_op == "scale") {
				q = c + (q - c) * Vector2(arg(0, 1), arg(1, arg(0, 1)));
			} else if (p_op == "mirror_u") {
				q.x = 2.0f * c.x - q.x;
			} else if (p_op == "mirror_v") {
				q.y = 2.0f * c.y - q.y;
			} else if (p_op == "cycle") {
				// a quarter turn that stays inside the same bounds
				q = rot(q, arg(0, 90));
				const Vector2 s(size.y > 1e-9f ? size.x / size.y : 1.0f, size.x > 1e-9f ? size.y / size.x : 1.0f);
				q = c + (q - c) * s;
			} else if (p_op == "edge") {
				q += Vector2(tile_edge(mn.x, mx.x, arg(0, 0), false), tile_edge(mn.y, mx.y, arg(1, 0), false));
			} else if (p_op == "justify") {
				q += Vector2(tile_edge(fmn.x, fmx.x, arg(0, 0), true), tile_edge(fmn.y, fmx.y, arg(1, 0), true));
			} else if (p_op == "fit") {
				const bool fu = arg(0, 1) != 0.0f, fv = arg(1, 1) != 0.0f;
				if (fu && fsz.x > 1e-9f) {
					q.x = std::floor(fmn.x) + (q.x - fmn.x) / fsz.x;
				}
				if (fv && fsz.y > 1e-9f) {
					q.y = std::floor(fmn.y) + (q.y - fmn.y) / fsz.y;
				}
			} else if (p_op == "inset") {
				// pixels of the face's texture on each side
				Vector2 tex(1024, 1024);
				Ref<BaseMaterial3D> bm = get_material_for_slot(data.faces[fs[i]].material);
				if (bm.is_valid() && bm->get_texture(BaseMaterial3D::TEXTURE_ALBEDO).is_valid()) {
					tex = bm->get_texture(BaseMaterial3D::TEXTURE_ALBEDO)->get_size();
				}
				const Vector2 d = Vector2(arg(0, 1), arg(0, 1)) / tex.max(Vector2(1, 1));
				const Vector2 s((size.x > 1e-9f) ? (size.x - 2.0f * d.x) / size.x : 1.0f, (size.y > 1e-9f) ? (size.y - 2.0f * d.y) / size.y : 1.0f);
				q = c + (q - c) * s;
			} else if (p_op == "transfer") {
				const Vector2 r0(arg(0, 0), arg(1, 0)), r1(arg(2, 1), arg(3, 1));
				q = r0 + Vector2(size.x > 1e-9f ? (q.x - mn.x) / size.x : 0.0f, size.y > 1e-9f ? (q.y - mn.y) / size.y : 0.0f) * (r1 - r0);
			} else {
				return false;
			}
		}
		for (Vector2 &q : u) {
			q /= ms[i];
		}
		hewn::set_face_uvs(data, fs[i], xf, u);
	}
	rebuild();
	return true;
}


int HewnMesh3D::join_mesh(HewnMesh3D *p_other, bool p_keep_overlap) {
	if (!p_other || p_other == this) {
		return -1;
	}
	hewn::Mesh add = p_other->get_data();
	const Transform3D mine = is_inside_tree() ? get_global_transform() : get_transform();
	const Transform3D theirs = p_other->is_inside_tree() ? p_other->get_global_transform() : p_other->get_transform();
	hewn::ops::transform(add, mine.affine_inverse() * theirs);
	for (hewn::Face &F : add.faces) {
		F.material = add_material_slot(p_other->get_material_for_slot(F.material));
	}
	if (!p_keep_overlap) {
		hewn::ops::merge_touching(data, add, 1e-3f);
	}
	const int first = (int)data.faces.size();
	hewn::ops::append(data, add, Transform3D(), 0);
	hewn::weld_by_distance(data, 1e-4f);
	hewn::remove_unused_vertices(data);
	selection.clear();
	commit(true);
	return first;
}

PackedInt32Array HewnMesh3D::fill_hole(const PackedInt32Array &p_loop) {
	const std::vector<int> r = hewn::ops::fill_loop(data, to_vec(p_loop));
	commit();
	return to_packed(r);
}

PackedInt32Array HewnMesh3D::poke_faces(const PackedInt32Array &p_faces) {
	std::vector<int> r = hewn::ops::poke_faces(data, to_vec(p_faces));
	HW_FINISH();
	return to_packed(r);
}

PackedInt32Array HewnMesh3D::thicken_faces(const PackedInt32Array &p_faces, float p_thickness, float p_offset) {
	std::vector<int> r = hewn::ops::thicken_faces(data, to_vec(p_faces), p_thickness, p_offset);
	selection.clear();
	commit();
	return to_packed(r);
}

void HewnMesh3D::reshape_uvs(const PackedInt32Array &p_faces, int p_iterations) {
	hewn::reshape_uvs(data, to_vec(p_faces), p_iterations);
	commit(false);
}

// ------------------------------------------------------------------ hotspots (with an atlas)

int HewnMesh3D::_hotspot_slot(int p_atlas) {
	const Ref<HewnHotspotAtlas> at = p_atlas >= 0 && p_atlas < hotspot_atlases.size() ? Ref<HewnHotspotAtlas>(hotspot_atlases[p_atlas]) : Ref<HewnHotspotAtlas>();
	const Ref<Material> mat = at.is_valid() ? at->get_or_make_material() : Ref<Material>();
	if (mat.is_null()) {
		return -1;
	}
	for (int i = 0; i < materials.size(); i++) {
		if (Ref<Material>(materials[i]) == mat) {
			return i;
		}
	}
	// (a slot of its own: after the ones there are, the first empty one when there is one)
	TypedArray<Material> ms = materials;
	int slot = -1;
	for (int i = 0; i < ms.size(); i++) {
		if (Ref<Material>(ms[i]).is_null() && i > 0) {
			slot = i;
			break;
		}
	}
	if (slot < 0) {
		int used = 0;
		for (const hewn::Face &F : data.faces) {
			used = MAX(used, F.material + 1);
		}
		slot = MAX((int)ms.size(), used);
		ms.resize(slot + 1);
	}
	ms[slot] = mat;
	set_materials(ms);
	return slot;
}

// The atlas a face's material is of (-1: none of them).
int HewnMesh3D::_hotspot_atlas_of_material(int p_slot) const {
	const Ref<Material> mat = get_material_for_slot(p_slot);
	for (int k = 0; mat.is_valid() && k < hotspot_atlases.size(); k++) {
		const Ref<HewnHotspotAtlas> at = hotspot_atlases[k];
		if (at.is_valid() && at->get_material() == mat) {
			return k;
		}
	}
	return -1;
}

int HewnMesh3D::_hotspot_apply(const std::vector<int> &p_faces, int p_force_atlas, int p_force_cell, float p_ppm) {
	if (hotspot_atlases.is_empty() || p_faces.empty()) {
		return 0;
	}
	if (p_ppm > 0.0f) {
		hotspot_ppm = p_ppm;
	}
	// every atlas' cells in one list (each with its atlas, its own number, its size in meters), each atlas' slot
	std::vector<hewn::HotspotRect> rs;
	hewn::HotspotOptions o;
	o.starts = &hs_starts;
	int force = -1;
	for (int k = 0; k < hotspot_atlases.size(); k++) {
		const Ref<HewnHotspotAtlas> at = hotspot_atlases[k];
		if (at.is_null()) {
			o.atlas_slots.push_back(-1);
			continue;
		}
		const int slot = _hotspot_slot(k);
		o.atlas_slots.push_back(slot);
		const float ppm = hotspot_ppm > 0.0f ? hotspot_ppm : 128.0f; // (the project's: World UV's pixels per meter)
		const Vector2 img = at->get_image_size();
		// (the material's UV scale: a cell of the image is that much smaller in the face's UVs)
		const Ref<BaseMaterial3D> bm = get_material_for_slot(slot);
		const Vector2 sc = bm.is_valid() ? Vector2(MAX(1e-4f, bm->get_uv1_scale().x), MAX(1e-4f, bm->get_uv1_scale().y)) : Vector2(1, 1);
		std::vector<hewn::HotspotRect> own = at->get_rects();
		for (int i = 0; i < (int)own.size(); i++) {
			hewn::HotspotRect h = own[i];
			h.atlas = k;
			h.local = i;
			h.meters = h.r.size * img / ppm;
			h.r = Rect2(h.r.position / sc, h.r.size / sc);
			h.padding /= sc;
			if (k == p_force_atlas && i == p_force_cell) {
				force = (int)rs.size();
			}
			rs.push_back(h);
		}
	}
	o.islands = hotspot_combine;
	o.angle = hotspot_angle;
	o.floor_angle = hotspot_floor_angle;
	o.weight = hotspot_weight;
	o.spread = hotspot_spread;
	o.world_size = hotspot_world_size;
	o.seed = (uint32_t)hotspot_seed;
	o.skip_fixed = force < 0;
	o.force_cell = force;
	if (force >= 0) {
		// (chosen by hand: the faces held to that atlas)
		for (int f : p_faces) {
			if (f >= 0 && f < (int)data.faces.size()) {
				data.faces[f].hs_lock = p_force_atlas;
			}
		}
	}
	hs_running = true;
	const int got = hewn::apply_hotspots(data, p_faces, [&rs](int) { return &rs; }, o, is_inside_tree() ? get_global_transform() : get_transform());
	commit(false);
	hs_running = false;
	hs_shape_hash = _hs_hash();
	return got;
}

int HewnMesh3D::randomize_hotspots(const PackedInt32Array &p_faces, bool p_new_seed, float p_ppm) {
	if (hotspot_atlases.is_empty()) {
		return 0;
	}
	if (p_new_seed) {
		hotspot_seed = (int)(((uint32_t)hotspot_seed * 1103515245u + 12345u) & 0x7fffffff);
	}
	std::vector<int> fs = to_vec(p_faces);
	if (fs.empty()) {
		// (the whole object: the faces with an atlas' material or none at all - new ones -, all of them when none has one
		// yet; a face given another material by hand is left as it is)
		for (int f = 0; f < (int)data.faces.size(); f++) {
			if (_hotspot_atlas_of_material(data.faces[f].material) >= 0 || data.faces[f].hs_lock >= 0 || (data.faces[f].material < materials.size() ? Ref<Material>(materials[data.faces[f].material]).is_null() : data.faces[f].material - materials.size() >= (int64_t)csg_materials.size())) {
				fs.push_back(f);
			}
		}
		if (fs.empty()) {
			for (int f = 0; f < (int)data.faces.size(); f++) {
				fs.push_back(f);
			}
		}
	}
	return _hotspot_apply(fs, -1, -1, p_ppm);
}

int HewnMesh3D::choose_hotspot(const PackedInt32Array &p_faces, int p_cell, float p_ppm, int p_atlas) {
	const Ref<HewnHotspotAtlas> at = p_atlas >= 0 && p_atlas < hotspot_atlases.size() ? Ref<HewnHotspotAtlas>(hotspot_atlases[p_atlas]) : Ref<HewnHotspotAtlas>();
	if (at.is_null() || p_cell < 0 || p_cell >= at->get_cell_count()) {
		return 0;
	}
	return _hotspot_apply(to_vec(p_faces), p_atlas, p_cell, p_ppm);
}

void HewnMesh3D::set_faces_hotspot_atlas(const PackedInt32Array &p_faces, int p_atlas) {
	for (int f : to_vec(p_faces)) {
		if (f >= 0 && f < (int)data.faces.size()) {
			data.faces[f].hs_lock = p_atlas < 0 || p_atlas >= hotspot_atlases.size() ? -1 : p_atlas;
		}
	}
	rebuild();
}

int HewnMesh3D::get_face_hotspot_atlas(int p_face) const {
	return p_face >= 0 && p_face < (int)data.faces.size() ? data.faces[p_face].hs_atlas : -1;
}

int HewnMesh3D::get_face_hotspot_lock(int p_face) const {
	return p_face >= 0 && p_face < (int)data.faces.size() ? data.faces[p_face].hs_lock : -1;
}

void HewnMesh3D::set_hotspot_atlases(const TypedArray<HewnHotspotAtlas> &p_atlases) {
	hotspot_atlases = p_atlases;
	if (hotspot_atlases.is_empty()) hs_starts.clear();
}

void HewnMesh3D::set_hotspot_atlas(const Ref<HewnHotspotAtlas> &p_atlas) {
	// (the first of the list)
	if (p_atlas.is_null()) {
		if (!hotspot_atlases.is_empty()) {
			hotspot_atlases.remove_at(0);
			if (hotspot_atlases.is_empty()) hs_starts.clear();
		}
		return;
	}
	if (hotspot_atlases.is_empty()) {
		hotspot_atlases.push_back(p_atlas);
	} else {
		hotspot_atlases[0] = p_atlas;
	}
}

Ref<HewnHotspotAtlas> HewnMesh3D::get_hotspot_atlas() const {
	return hotspot_atlases.is_empty() ? Ref<HewnHotspotAtlas>() : Ref<HewnHotspotAtlas>(hotspot_atlases[0]);
}

void HewnMesh3D::set_faces_hotspot_fixed(const PackedInt32Array &p_faces, bool p_fixed) {
	for (int f : to_vec(p_faces)) {
		if (f >= 0 && f < (int)data.faces.size()) {
			data.faces[f].hs_fixed = p_fixed;
		}
	}
	rebuild();
}

bool HewnMesh3D::is_face_hotspot_fixed(int p_face) const {
	return p_face >= 0 && p_face < (int)data.faces.size() && data.faces[p_face].hs_fixed;
}

int HewnMesh3D::get_face_hotspot(int p_face) const {
	return p_face >= 0 && p_face < (int)data.faces.size() ? data.faces[p_face].hs_cell : -1;
}


void HewnMesh3D::set_hotspot_auto(bool p_on) {
	hotspot_auto = p_on;
	if (p_on) {
		hs_shape_hash = 0; // (made again once now)
		_hotspot_auto_check();
	}
}

// The shape (positions, faces, seams): changed since the hotspots were made?
uint64_t HewnMesh3D::_hs_hash() const {
	uint64_t h = 1469598103934665603ull;
	auto mix = [&](uint64_t x) { h = (h ^ x) * 1099511628211ull; };
	for (const Vector3 &p : data.pos) {
		mix((uint64_t)(int64_t)std::llround(p.x * 1000.0) * 31 + (uint64_t)(int64_t)std::llround(p.y * 1000.0) * 17 + (uint64_t)(int64_t)std::llround(p.z * 1000.0));
	}
	for (const hewn::Face &F : data.faces) {
		// (also whether it has its cell: a state put back without them - an operation's end, an undo - is hotspotted again)
		mix(F.v.size() * 7 + (F.hs_fixed ? 1 : 0) + (uint64_t)(F.hs_lock + 1) * 131 + (uint64_t)(F.hs_cell + 1) * 7919 + (F.manual_uv ? 3 : 0));
		for (int v : F.v) {
			mix((uint64_t)v);
		}
		// (and its UVs: whatever laid them again - UV Lock, an operation's end - is hotspotted again; faces whose UVs are
		// edited by hand become fixed first: keep_uvs_by_hand)
		for (const Vector2 &q : F.uv) {
			mix((uint64_t)(int64_t)std::llround(q.x * 10000.0) * 31 + (uint64_t)(int64_t)std::llround(q.y * 10000.0));
		}
	}
	for (const auto &kv : data.edge_attrs) {
		if (kv.second.seam) {
			mix(kv.first);
		}
	}
	return h;
}

// After a change: hotspotted again a moment later (once for a run of changes), when it is on and the shape changed.
void HewnMesh3D::_hotspot_auto_check() {
	if (!hotspot_auto || hotspot_atlases.is_empty() || hs_running || hs_pending || !is_inside_tree()) {
		return;
	}
	if (_hs_hash() == hs_shape_hash) {
		return;
	}
	hs_pending = true;
	Ref<SceneTreeTimer> t = get_tree()->create_timer(0.25);
	t->connect("timeout", callable_mp(this, &HewnMesh3D::_hotspot_auto_run));
}

void HewnMesh3D::_hotspot_auto_run() {
	hs_pending = false;
	if (!hotspot_auto || hotspot_atlases.is_empty() || _hs_hash() == hs_shape_hash || !is_inside_tree()) {
		return;
	}
	if (positions_pending && Input::get_singleton()->is_mouse_button_pressed(MOUSE_BUTTON_LEFT)) {
		// (its points still dragged: again a moment later, once they are let go)
		hs_pending = true;
		get_tree()->create_timer(0.25)->connect("timeout", callable_mp(this, &HewnMesh3D::_hotspot_auto_run));
		return;
	}
	const uint64_t r = revision;
	randomize_hotspots(PackedInt32Array(), false);
	hs_auto_revs += revision - r; // (W after a cut still sees the mesh it cut)
}

void HewnMesh3D::set_face_uv2(int p_face, const PackedVector2Array &p_uv2) {
	ERR_FAIL_INDEX(p_face, (int)data.faces.size());
	hewn::Face &F = data.faces[p_face];
	F.uv2.clear();
	for (int64_t i = 0; i < p_uv2.size() && i < F.size(); i++) {
		F.uv2.push_back(p_uv2[i]);
	}
	if ((int)F.uv2.size() != F.size()) {
		F.uv2.clear();
	}
	commit(false);
}

PackedVector2Array HewnMesh3D::get_face_uv2(int p_face) const {
	PackedVector2Array out;
	ERR_FAIL_INDEX_V(p_face, (int)data.faces.size(), out);
	for (const Vector2 &q : data.faces[p_face].uv2) {
		out.push_back(q);
	}
	return out;
}

PackedInt32Array HewnMesh3D::bridge_faces(const PackedInt32Array &p_faces, int p_segments, float p_smooth, float p_twist) {
	hewn::ops::BridgeShape sh;
	sh.segments = p_segments;
	sh.smooth = p_smooth;
	sh.twist = p_twist;
	std::vector<int> r = hewn::ops::bridge_faces(data, to_vec(p_faces), &sh);
	HW_FINISH();
	return to_packed(r);
}

PackedInt32Array HewnMesh3D::split_edges(const PackedInt32Array &p_edge_pairs) {
	std::vector<int> r = hewn::ops::split_edges(data, to_edges(p_edge_pairs));
	HW_FINISH();
	return to_packed(r);
}

PackedInt32Array HewnMesh3D::bevel_vertices(const PackedInt32Array &p_vertices, float p_amount) {
	std::vector<int> r = hewn::ops::bevel_vertices(data, to_vec(p_vertices), p_amount);
	HW_FINISH();
	return to_packed(r);
}

void HewnMesh3D::set_edge_attributes(int p_a, int p_b, bool p_seam, bool p_sharp, float p_crease, float p_bevel_weight) {
	hewn::EdgeAttr ea;
	ea.seam = p_seam;
	ea.sharp = p_sharp;
	ea.crease = CLAMP(p_crease, 0.0f, 1.0f);
	ea.bevel_weight = CLAMP(p_bevel_weight, 0.0f, 1.0f);
	if (ea.empty()) {
		data.edge_attrs.erase(hewn::ekey(p_a, p_b));
	} else {
		data.edge_attrs[hewn::ekey(p_a, p_b)] = ea;
	}
	commit(false);
}

Dictionary HewnMesh3D::get_edge_attributes(int p_a, int p_b) const {
	Dictionary d;
	const hewn::EdgeAttr *ea = data.edge_attr(p_a, p_b);
	d["seam"] = ea ? ea->seam : false;
	d["sharp"] = ea ? ea->sharp : false;
	d["crease"] = ea ? ea->crease : 0.0f;
	d["bevel_weight"] = ea ? ea->bevel_weight : 0.0f;
	return d;
}

int HewnMesh3D::limited_dissolve(float p_angle) {
	const int r = hewn::ops::limited_dissolve(data, {}, p_angle);
	HW_FINISH();
	return r;
}

int HewnMesh3D::make_face(const PackedInt32Array &p_vertices) {
	const int f = hewn::ops::make_face_from(data, to_vec(p_vertices));
	commit();
	return f;
}

PackedInt32Array HewnMesh3D::bevel_edges(const PackedInt32Array &p_edge_pairs, float p_amount, int p_segments, const PackedVector2Array &p_profile, bool p_clamp) {
	std::vector<Vector2> prof;
	for (const Vector2 &p : p_profile) {
		prof.push_back(p);
	}
	std::vector<int> r = hewn::ops::bevel_edges(data, to_edges(p_edge_pairs), p_amount, p_segments, false, prof.size() >= 2 ? &prof : nullptr, false, nullptr, false,
			p_clamp);
	selection.edges.clear();
	HW_FINISH();
	return to_packed(r);
}

// Offset Edge Slide: a new edge loop on both sides of the edges (they stay); connect ends: around an open chain's ends.
PackedInt32Array HewnMesh3D::offset_edge_slide(const PackedInt32Array &p_edge_pairs, float p_amount, bool p_connect_ends) {
	std::vector<int> r = hewn::ops::bevel_edges(data, to_edges(p_edge_pairs), p_amount, 2, true, nullptr, false, nullptr, p_connect_ends);
	selection.edges.clear();
	HW_FINISH();
	return to_packed(r);
}

PackedInt32Array HewnMesh3D::bridge_edge_loops(const PackedInt32Array &p_edge_pairs, int p_segments, float p_smooth, float p_twist) {
	hewn::ops::BridgeShape sh;
	sh.segments = p_segments;
	sh.smooth = p_smooth;
	sh.twist = p_twist;
	std::vector<int> r = hewn::ops::bridge_edge_loops(data, to_edges(p_edge_pairs), &sh);
	selection.clear();
	HW_FINISH();
	return to_packed(r);
}

int HewnMesh3D::rotate_edges(const PackedInt32Array &p_edge_pairs) {
	const int n = hewn::ops::flip_edges(data, to_edges(p_edge_pairs));
	selection.clear();
	commit();
	return n;
}

void HewnMesh3D::split_faces(const PackedInt32Array &p_faces) {
	std::vector<int> fs;
	for (int64_t i = 0; i < p_faces.size(); i++) {
		fs.push_back(p_faces[i]);
	}
	hewn::ops::detach_faces(data, fs);
	selection.clear();
	commit();
}

PackedInt32Array HewnMesh3D::duplicate_vertices(const PackedInt32Array &p_verts) {
	std::vector<int> vs;
	for (int64_t i = 0; i < p_verts.size(); i++) {
		vs.push_back(p_verts[i]);
	}
	const hewn::Selection s = hewn::ops::duplicate_geometry(data, vs, nullptr);
	selection.clear();
	commit();
	return to_packed(s.verts);
}

PackedInt32Array HewnMesh3D::arch_edges(const PackedInt32Array &p_edge_pairs, int p_segments, float p_rise) {
	const std::vector<hewn::Edge> r = hewn::ops::arch_edges(data, to_edges(p_edge_pairs), p_segments, p_rise);
	selection.clear();
	commit();
	return edges_to_packed(r);
}

void HewnMesh3D::sweep_along(Node3D *p_path) {
	Path3D *path = Object::cast_to<Path3D>(p_path);
	ERR_FAIL_COND_MSG(!path || path->get_curve().is_null(), "sweep_along needs a Path3D with a curve");
	const PackedVector3Array pts = path->get_curve()->tessellate(5, 3.0);
	const Transform3D rel = (is_inside_tree() && path->is_inside_tree()) ? get_global_transform().affine_inverse() * path->get_global_transform() : Transform3D();
	PackedVector3Array local;
	for (int64_t i = 0; i < pts.size(); i++) {
		local.push_back(rel.xform(pts[i]));
	}
	poly_points = local;
	shape = hewn::shapes::SWEEP;
	_regenerate_shape();
	rebuild();
	notify_property_list_changed();
}

PackedInt32Array HewnMesh3D::loop_cut(int p_a, int p_b, int p_cuts, float p_t) {
	std::vector<hewn::Edge> r = hewn::ops::loop_cut(data, hewn::Edge(p_a, p_b), p_cuts, p_a < p_b ? p_t : 1.0f - p_t);
	HW_FINISH();
	return edges_to_packed(r);
}

PackedInt32Array HewnMesh3D::knife_cut(const PackedVector3Array &p_points, const PackedInt32Array &p_faces, const Vector3 &p_view_dir) {
	std::vector<hewn::ops::KnifePoint> pts;
	for (int64_t i = 0; i < p_points.size() && i < p_faces.size(); i++) {
		pts.push_back(hewn::ops::KnifePoint{ p_faces[i], p_points[i] });
	}
	std::vector<Vector3> normals;
	for (size_t i = 0; i + 1 < pts.size(); i++) {
		normals.push_back((pts[i + 1].pos - pts[i].pos).cross(p_view_dir));
	}
	std::vector<hewn::Edge> r = hewn::ops::knife(data, pts, normals);
	HW_FINISH();
	return edges_to_packed(r);
}

bool HewnMesh3D::boolean_with(HewnMesh3D *p_other, int p_op) {
	ERR_FAIL_NULL_V(p_other, false);
	hewn::Mesh other;
	const Transform3D rel = get_global_transform().affine_inverse() * p_other->get_global_transform();
	hewn::ops::append(other, p_other->get_data(), rel, 0);
	if (p_op == BOOLEAN_UNION && has_boolean_mapping(other, p_other->materials)) {
		rebase_merge_uvs(other, uv_transform(), p_other->get_data(), p_other->uv_transform(), rel.basis.determinant() < 0);
	}
	auto previous = std::move(csg_materials);
	csg_materials.clear();
	_map_boolean_materials(other, p_other, data);
	if (p_op != BOOLEAN_UNION && p_other->materials.is_empty()) {
		for (auto &f : other.faces) f.material = -1;
	}
	bool ok = false;
	hewn::Mesh r = hewn::csg::boolean(data, other, (hewn::csg::Op)CLAMP(p_op, 0, 2), &ok, uv_transform());
	if (!ok) {
		csg_materials = std::move(previous);
		return false;
	}
	data = std::move(r);
	_bake_boolean_materials();
	selection.clear();
	commit();
	return true;
}

PackedInt32Array HewnMesh3D::extrude_edges(const PackedInt32Array &p_edge_pairs, float p_distance) {
	std::vector<hewn::Edge> r = hewn::ops::extrude_edges(data, to_edges(p_edge_pairs), p_distance, false);
	HW_FINISH();
	return edges_to_packed(r);
}

PackedInt32Array HewnMesh3D::connect_edges(const PackedInt32Array &p_edge_pairs) {
	std::vector<hewn::Edge> r = hewn::ops::connect_edges(data, to_edges(p_edge_pairs));
	HW_FINISH();
	return edges_to_packed(r);
}

PackedInt32Array HewnMesh3D::insert_edge_loops(const PackedInt32Array &p_edge_pairs) {
	std::vector<hewn::Edge> r = hewn::ops::insert_edge_loops(data, to_edges(p_edge_pairs));
	HW_FINISH();
	return edges_to_packed(r);
}

PackedInt32Array HewnMesh3D::subdivide_edges(const PackedInt32Array &p_edge_pairs, int p_cuts, bool p_ngons) {
	std::vector<hewn::Edge> r = hewn::ops::subdivide_edges(data, to_edges(p_edge_pairs), p_cuts, p_ngons);
	HW_FINISH();
	return edges_to_packed(r);
}

PackedInt32Array HewnMesh3D::bridge_edges(const PackedInt32Array &p_edge_pairs) {
	std::vector<hewn::Edge> e = to_edges(p_edge_pairs);
	ERR_FAIL_COND_V(e.size() != 2, PackedInt32Array());
	std::vector<int> r = hewn::ops::bridge_edges(data, e[0], e[1]);
	commit();
	return to_packed(r);
}

Vector3 HewnMesh3D::get_shape_anchor() const {
	return shape == hewn::shapes::CUSTOM ? Vector3() : hewn::shapes::anchor_point((hewn::shapes::Type)shape, _shape_values());
}

PackedInt32Array HewnMesh3D::get_face_triangles(int p_face) const {
	PackedInt32Array out;
	if (p_face >= 0 && p_face < (int)last_build.face_tris.size() && p_face < (int)data.faces.size()) {
		for (int c : last_build.face_tris[p_face]) {
			out.push_back(data.faces[p_face].v[c]);
		}
	}
	return out;
}

void HewnMesh3D::dissolve_vertices(const PackedInt32Array &p_vertices) {
	hewn::ops::dissolve_vertices(data, to_vec(p_vertices));
	hewn::remove_unused_vertices(data);
	selection.clear();
	HW_FINISH();
}

int HewnMesh3D::to_circle(const PackedInt32Array &p_vertices, const PackedInt32Array &p_faces, bool p_regular, float p_influence) {
	const int r = hewn::ops::to_circle(data, to_vec(p_vertices), to_vec(p_faces), p_regular, p_influence);
	HW_FINISH();
	return r;
}

PackedInt32Array HewnMesh3D::dissolve_edges(const PackedInt32Array &p_edge_pairs) {
	std::vector<int> r = hewn::ops::dissolve_edges(data, to_edges(p_edge_pairs));
	selection.edges.clear();
	HW_FINISH();
	return to_packed(r);
}

PackedInt32Array HewnMesh3D::weld_vertices(const PackedInt32Array &p_vertices, float p_distance) {
	std::vector<int> r = hewn::ops::weld_vertices(data, to_vec(p_vertices), p_distance);
	hewn::Selection s;
	s.verts = r;
	hewn::remove_unused_vertices(data, &s);
	selection.clear();
	commit();
	return to_packed(s.verts);
}

PackedInt32Array HewnMesh3D::collapse_vertices(const PackedInt32Array &p_vertices) {
	std::vector<int> r = hewn::ops::collapse_groups(data, { to_vec(p_vertices) });
	hewn::Selection s;
	s.verts = r;
	hewn::remove_unused_vertices(data, &s);
	selection.clear();
	commit();
	return to_packed(s.verts);
}

PackedInt32Array HewnMesh3D::split_vertices(const PackedInt32Array &p_vertices) {
	std::vector<int> r = hewn::ops::split_vertices(data, to_vec(p_vertices));
	commit();
	return to_packed(r);
}

PackedInt32Array HewnMesh3D::connect_vertices(const PackedInt32Array &p_vertices) {
	std::vector<hewn::Edge> r = hewn::ops::connect_vertices(data, to_vec(p_vertices));
	HW_FINISH();
	return edges_to_packed(r);
}

PackedInt32Array HewnMesh3D::fill_holes() {
	std::vector<int> r = hewn::ops::fill_holes(data, {});
	commit();
	return to_packed(r);
}

void HewnMesh3D::subdivide_smooth() {
	hewn::ops::subdivide_smooth(data);
	selection.clear();
	commit();
}

void HewnMesh3D::auto_smooth(float p_angle) {
	hewn::ops::auto_smooth(data, p_angle, {});
	commit(false);
}

int HewnMesh3D::quadify(float p_angle) {
	const int r = hewn::ops::quadify(data, p_angle);
	selection.clear();
	commit();
	return r;
}

#undef HW_FINISH

// ------------------------------------------------------------------ object operations

void HewnMesh3D::freeze_transform() {
	const Transform3D xf = get_transform();
	hewn::ops::transform(data, Transform3D(xf.basis, xf.origin));
	set_transform(Transform3D());
	commit();
}

void HewnMesh3D::set_pivot(const Vector3 &p_local_point) {
	for (Vector3 &p : data.pos) {
		p -= p_local_point;
	}
	Transform3D xf = get_transform();
	xf.origin += xf.basis.xform(p_local_point);
	set_transform(xf);
	commit(false);
}

void HewnMesh3D::center_pivot() {
	if (data.pos.empty()) {
		return;
	}
	Vector3 mn = data.pos[0], mx = data.pos[0];
	for (const Vector3 &p : data.pos) {
		mn = mn.min(p);
		mx = mx.max(p);
	}
	set_pivot((mn + mx) * 0.5f);
}

// Match each corner to its original UV while the incoming faces still have
// their own projection groups and material periods.
static void rebase_merge_uvs(hewn::Mesh &part, const Transform3D &xf, const hewn::Mesh &src, const Transform3D &src_xf, bool flip) {
	part.uv_period = src.uv_period;
	part.uv_density = src.uv_density;
	std::vector<std::vector<Vector2>> before, projected;
	hewn::compute_uvs(src, src_xf, before);
	hewn::compute_uvs(part, xf, projected);
	std::unordered_set<int> refit_groups;
	for (size_t f = 0; f < part.faces.size(); f++) {
		hewn::Face &face = part.faces[f];
		if (face.manual_uv || face.size() < 3) {
			continue;
		}
		auto &uv = before[f];
		if (flip) {
			std::reverse(uv.begin(), uv.end());
		}
		const auto &now = projected[f];
		const Vector2 shift = uv[0] - now[0];
		bool offset_only = true;
		for (int i = 1; i < face.size(); i++) {
			if ((now[i] + shift).distance_squared_to(uv[i]) > 1e-10f) {
				offset_only = false;
				break;
			}
		}
		// Keep editable projection settings whenever only the offset changed.
		if (offset_only) {
			face.uvp.offset += shift;
		} else if (face.uv_group > 0) {
			refit_groups.insert(face.uv_group);
		} else {
			hewn::set_face_uvs(part, (int)f, xf, uv);
		}
	}
	// Removing only part of a group would change the remaining projection.
	if (!refit_groups.empty()) {
		for (size_t f = 0; f < part.faces.size(); f++) {
			hewn::Face &face = part.faces[f];
			if (!face.manual_uv && refit_groups.count(face.uv_group)) {
				face.uv_group = 0;
				hewn::set_face_uvs(part, (int)f, xf, before[f]);
			}
		}
	}
}

void HewnMesh3D::merge_from(HewnMesh3D *p_other) {
	ERR_FAIL_NULL(p_other);
	ERR_FAIL_COND(p_other == this);
	Transform3D rel;
	if (is_inside_tree() && p_other->is_inside_tree()) {
		rel = get_global_transform().affine_inverse() * p_other->get_global_transform();
	} else {
		rel = get_transform().affine_inverse() * p_other->get_transform();
	}
	const hewn::Mesh &src = p_other->get_data();
	hewn::Mesh part;
	hewn::ops::append(part, src, rel, 0);
	rebase_merge_uvs(part, uv_transform(), src, p_other->uv_transform(), rel.basis.determinant() < 0.0f);

	// Undo retains the old array. Reserve any implicit default slots before
	// adding materials, or an incoming texture can replace the original one.
	materials = materials.duplicate();
	std::unordered_set<int> used;
	for (const hewn::Face &face : data.faces) {
		if (face.uv_group > 0) {
			used.insert(face.uv_group);
		}
		if (face.material >= materials.size()) {
			materials.resize(face.material + 1);
		}
	}
	std::vector<int> slot_map;
	int max_slot = 0;
	for (const hewn::Face &f : src.faces) {
		max_slot = MAX(max_slot, f.material);
	}
	for (int i = 0; i <= max_slot; i++) {
		Ref<Material> m;
		if (i < p_other->materials.size()) {
			m = p_other->materials[i];
		}
		slot_map.push_back(add_material_slot(m));
	}

	// Group IDs are local to an object. A collision would change the
	// projection normal and bounds of faces already in the destination.
	std::unordered_map<int, int> groups;
	int next = 1;
	const int base = (int)data.pos.size();
	data.pos.insert(data.pos.end(), part.pos.begin(), part.pos.end());
	for (const auto &edge : src.wires) {
		data.wires.emplace_back(base + edge.first, base + edge.second);
	}
	for (int point : src.points) {
		data.points.push_back(base + point);
	}
	for (hewn::Face &face : part.faces) {
		for (int &v : face.v) {
			v += base;
		}
		int &m = face.material;
		m = (m >= 0 && m < (int)slot_map.size()) ? slot_map[m] : 0;
		if (face.uv_group > 0) {
			int &id = groups[face.uv_group];
			if (!id) {
				while (used.count(next)) {
					next++;
				}
				id = next++;
			}
			face.uv_group = id;
		}
		data.faces.push_back(std::move(face));
	}
	commit();
}

Ref<ArrayMesh> HewnMesh3D::to_array_mesh() const {
	Ref<ArrayMesh> src = get_mesh();
	Ref<ArrayMesh> out;
	out.instantiate();
	if (src.is_null()) {
		return out;
	}
	for (int s = 0; s < src->get_surface_count(); s++) {
		out->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, src->surface_get_arrays(s));
		Ref<Material> m = src->surface_get_material(s);
		if (m == default_material) {
			m = m->duplicate();
		}
		out->surface_set_material(s, m);
	}
	return out;
}

String HewnMesh3D::to_obj() const {
	const hewn::Mesh data = evaluated_mesh(); // shadows the member: export what is shown
	hewn::BuildOut last_build;
	hewn::build_mesh(data, uv_transform(), last_build);
	String s = "# Hewn OBJ export\n";
	for (const Vector3 &p : data.pos) {
		s += vformat("v %f %f %f\n", p.x, p.y, p.z);
	}
	const std::vector<std::vector<Vector2>> &uvs = last_build.face_uvs;
	for (size_t f = 0; f < data.faces.size(); f++) {
		for (int i = 0; i < data.faces[f].size(); i++) {
			const Vector2 uv = f < uvs.size() && i < (int)uvs[f].size() ? uvs[f][i] : Vector2();
			s += vformat("vt %f %f\n", uv.x, 1.0 - uv.y);
		}
	}
	int vt = 1;
	int cur_mat = -1;
	for (const hewn::Face &f : data.faces) {
		if (f.material != cur_mat) {
			cur_mat = f.material;
			s += vformat("usemtl material_%d\n", cur_mat);
		}
		s += "f";
		for (int i = 0; i < f.size(); i++) {
			s += vformat(" %d/%d", f.v[i] + 1, vt++);
		}
		s += "\n";
	}
	return s;
}

// glTF 2.0 (.gltf with its .bin, or a single .glb): the mesh as shown (modifiers applied), with its
// materials and vertex colors, at the origin.
Error HewnMesh3D::export_gltf(const String &p_path) const {
	Ref<ArrayMesh> mesh = get_mesh();
	if (mesh.is_null() || mesh->get_surface_count() == 0) {
		return ERR_UNCONFIGURED;
	}
	Ref<ArrayMesh> copy = mesh->duplicate();
	if (get_material_override().is_valid()) {
		for (int i = 0; i < copy->get_surface_count(); i++) {
			copy->surface_set_material(i, get_material_override());
		}
	}
	Node3D *root = memnew(Node3D);
	root->set_name(String(get_name()).is_empty() ? String("Hewn") : String(get_name()));
	MeshInstance3D *mi = memnew(MeshInstance3D);
	mi->set_name(root->get_name());
	mi->set_mesh(copy);
	// skinned: its skeleton (bones, rests, the pose as it is), its skin, and the animations of the player above the
	// skeleton (their tracks of its bones), the mesh under it as in the scene
	HewnMesh3D *self = const_cast<HewnMesh3D *>(this); // (godot-cpp's getters are not const)
	Skeleton3D *src = has_weights() && !self->get_skeleton_path().is_empty() && is_inside_tree() ? Object::cast_to<Skeleton3D>(self->get_node_or_null(self->get_skeleton_path())) : nullptr;
	if (src) {
		Skeleton3D *sk = memnew(Skeleton3D);
		sk->set_name(src->get_name());
		for (int b = 0; b < src->get_bone_count(); b++) {
			sk->add_bone(src->get_bone_name(b));
		}
		for (int b = 0; b < src->get_bone_count(); b++) {
			sk->set_bone_parent(b, src->get_bone_parent(b));
			sk->set_bone_rest(b, src->get_bone_rest(b));
			sk->set_bone_pose_position(b, src->get_bone_pose_position(b));
			sk->set_bone_pose_rotation(b, src->get_bone_pose_rotation(b));
			sk->set_bone_pose_scale(b, src->get_bone_pose_scale(b));
		}
		root->add_child(sk);
		sk->set_owner(root);
		sk->add_child(mi);
		mi->set_owner(root);
		mi->set_skeleton_path(NodePath(".."));
		mi->set_skin(self->get_skin().is_valid() ? Ref<Skin>(self->get_skin()->duplicate()) : src->create_skin_from_rest_transforms());
		// the animations
		Node *scene = self->get_tree()->get_edited_scene_root() ? self->get_tree()->get_edited_scene_root() : self->get_tree()->get_current_scene();
		std::vector<Node *> stack;
		if (scene) {
			stack.push_back(scene);
		}
		AnimationPlayer *ap = nullptr;
		while (!stack.empty() && !ap) {
			Node *x = stack.back();
			stack.pop_back();
			for (int i = 0; i < x->get_child_count(); i++) {
				stack.push_back(x->get_child(i));
			}
			AnimationPlayer *p = Object::cast_to<AnimationPlayer>(x);
			Node *pr = p ? p->get_node_or_null(p->get_root_node()) : nullptr;
			if (pr && (pr == src || pr->is_ancestor_of(src))) {
				ap = p;
			}
		}
		if (ap) {
			const String from = String(ap->get_node_or_null(ap->get_root_node())->get_path_to(src)) + ":";
			const String to = String(sk->get_name()) + ":";
			AnimationPlayer *np = memnew(AnimationPlayer);
			np->set_name("AnimationPlayer");
			root->add_child(np);
			np->set_owner(root);
			Ref<AnimationLibrary> lib;
			lib.instantiate();
			const PackedStringArray names = ap->get_animation_list();
			for (const String &an : names) {
				Ref<Animation> a = ap->get_animation(an);
				if (a.is_null()) {
					continue;
				}
				Ref<Animation> c = a->duplicate();
				for (int t = c->get_track_count() - 1; t >= 0; t--) {
					const String tp = c->track_get_path(t);
					if (tp.begins_with(from)) {
						c->track_set_path(t, NodePath(to + tp.substr(from.length())));
					} else {
						c->remove_track(t); // (not of these bones)
					}
				}
				if (c->get_track_count() > 0) {
					lib->add_animation(StringName(an.replace("/", "_")), c);
				}
			}
			np->add_animation_library("", lib);
		}
	} else {
		root->add_child(mi);
		mi->set_owner(root);
	}
	Ref<GLTFDocument> doc;
	doc.instantiate();
	Ref<GLTFState> state;
	state.instantiate();
	Error err = doc->append_from_scene(root, state);
	if (err == OK) {
		err = doc->write_to_filesystem(state, p_path);
	}
	memdelete(root);
	return err;
}

Error HewnMesh3D::export_obj(const String &p_path) const {
	Ref<FileAccess> fa = FileAccess::open(p_path, FileAccess::WRITE);
	if (fa.is_null()) {
		return FileAccess::get_open_error();
	}
	fa->store_string(to_obj());
	return OK;
}

// A Godot mesh's triangles as Hewn faces (counter-clockwise), welded; its UVs kept, every face on the first
// material.
void HewnMesh3D::mesh_to_hewn(const Ref<Mesh> &p_mesh, hewn::Mesh &r_out) {
	r_out.clear();
	if (p_mesh.is_null()) {
		return;
	}
	for (int s = 0; s < p_mesh->get_surface_count(); s++) {
		const Array arrays = p_mesh->surface_get_arrays(s);
		const PackedVector3Array v = arrays[Mesh::ARRAY_VERTEX];
		const PackedInt32Array idx = arrays[Mesh::ARRAY_INDEX];
		const PackedVector2Array uv = arrays[Mesh::ARRAY_TEX_UV];
		const int base = (int)r_out.pos.size();
		for (int64_t i = 0; i < v.size(); i++) {
			r_out.pos.push_back(v[i]);
		}
		const int64_t n = idx.size() > 0 ? idx.size() : v.size();
		for (int64_t t = 0; t + 2 < n; t += 3) {
			int c[3];
			for (int k = 0; k < 3; k++) {
				c[k] = idx.size() > 0 ? idx[t + k] : (int)(t + k);
			}
			const int order[3] = { c[0], c[2], c[1] };
			hewn::Face f;
			for (int k = 0; k < 3; k++) {
				f.v.push_back(base + order[k]);
				f.uv.push_back(order[k] < uv.size() ? uv[order[k]] : Vector2());
				f.col.push_back(Color(1, 1, 1, 1));
			}
			f.manual_uv = uv.size() > 0;
			f.smooth = 1;
			f.material = s; // (its surface)
			r_out.faces.push_back(f);
		}
	}
	hewn::weld_by_distance(r_out, 1e-5f);
	hewn::ops::quadify(r_out, 1.0f);
}

// A mesh to set along a sweep: each face's material the slot of its surface's material (-1: none, the sweep's).
void HewnMesh3D::_place_mesh(const Ref<Mesh> &p_mesh, hewn::Mesh &r_out) {
	mesh_to_hewn(p_mesh, r_out);
	std::vector<int> slot;
	for (int s = 0; p_mesh.is_valid() && s < p_mesh->get_surface_count(); s++) {
		const Ref<Material> m = p_mesh->surface_get_material(s);
		slot.push_back(m.is_valid() ? add_material_slot(m) : -1);
	}
	for (hewn::Face &f : r_out.faces) {
		f.material = f.material >= 0 && f.material < (int)slot.size() ? slot[f.material] : -1;
	}
}

PackedInt32Array HewnMesh3D::get_inner_faces() const {
	PackedInt32Array out;
	for (int f : hewn::ops::inner_faces(data)) {
		out.push_back(f);
	}
	return out;
}

// A column built from a preset file saved from a column (the shape panel's Save): -1 material (the sweep's own).
bool HewnMesh3D::_column_from_preset(const Ref<Resource> &p_preset, hewn::Mesh &r_out) const {
	r_out.clear();
	if (p_preset.is_null() || !p_preset->has_meta("hw_preset_shape") || (int)p_preset->get_meta("hw_preset_shape") != hewn::shapes::COLUMN) {
		return false;
	}
	const Dictionary vals = p_preset->get_meta("hw_preset_values", Dictionary());
	std::vector<float> v;
	for (const hewn::shapes::Param &p : hewn::shapes::params(hewn::shapes::COLUMN)) {
		v.push_back((float)vals.get(p.name, p.def));
	}
	auto prof = [&](const char *p_key) {
		const Ref<HewnProfile> pr = p_preset->has_meta(p_key) ? Ref<HewnProfile>(p_preset->get_meta(p_key)) : Ref<HewnProfile>();
		return pr.is_valid() ? pr->to_vector() : std::vector<Vector2>();
	};
	hewn::shapes::build_column(v, prof("hw_preset_base_profile"), prof("hw_preset_shaft_profile"), prof("hw_preset_top_profile"), r_out);
	if (!v.empty() && v.back() > 0.5f) {
		for (hewn::Face &f : r_out.faces) {
			f.reverse();
		}
	}
	// (standing on its base at the origin: as an accent mesh is placed)
	float lo = 1e30f;
	Vector3 c;
	for (const Vector3 &q : r_out.pos) {
		lo = MIN(lo, q.y);
		c += q;
	}
	if (!r_out.pos.empty()) {
		c /= (float)r_out.pos.size();
		for (Vector3 &q : r_out.pos) {
			q -= Vector3(c.x, lo, c.z);
		}
	}
	for (hewn::Face &f : r_out.faces) {
		f.material = -1;
	}
	hewn::weld_by_distance(r_out, 1e-5f);
	return !r_out.faces.empty();
}

// The Text shape: Godot's text mesh of the letters (front, back, sides), welded, its flat triangles joined into
// faces, standing on the ground (its base line at y 0), centered as aligned.
namespace {

// The letters' triangles in one plane and touching joined into one face each, where they make one outline (with
// holes, as in "o": left as they are). Fast: the faces walked once, not dissolved edge by edge.
void join_flat_triangles(hewn::Mesh &m) {
	const int nf = (int)m.faces.size();
	std::unordered_map<uint64_t, int> owner; // (directed edge a -> b: its face)
	auto key = [](int a, int b) { return ((uint64_t)(uint32_t)a << 32) | (uint32_t)b; };
	std::vector<Vector3> nrm(nf);
	for (int f = 0; f < nf; f++) {
		const hewn::Face &F = m.faces[f];
		nrm[f] = hewn::face_normal(m, F);
		for (int i = 0; i < F.size(); i++) {
			owner[key(F.v[i], F.v[(i + 1) % F.size()])] = f;
		}
	}
	std::vector<int> group(nf, -1);
	std::vector<hewn::Face> out;
	std::vector<int> stack, members;
	for (int f0 = 0; f0 < nf; f0++) {
		if (group[f0] >= 0) {
			continue;
		}
		members.clear();
		stack = { f0 };
		group[f0] = f0;
		const Vector3 n0 = nrm[f0];
		const float d0 = n0.dot(m.pos[m.faces[f0].v[0]]);
		while (!stack.empty()) {
			const int f = stack.back();
			stack.pop_back();
			members.push_back(f);
			const hewn::Face &F = m.faces[f];
			for (int i = 0; i < F.size(); i++) {
				auto it = owner.find(key(F.v[(i + 1) % F.size()], F.v[i]));
				if (it == owner.end() || group[it->second] >= 0) {
					continue;
				}
				const int g = it->second;
				if (nrm[g].dot(n0) > 0.99999f && std::fabs(n0.dot(m.pos[m.faces[g].v[0]]) - d0) < 1e-5f) {
					group[g] = f0;
					stack.push_back(g);
				}
			}
		}
		if (members.size() == 1) {
			out.push_back(m.faces[f0]);
			continue;
		}
		// its outline: the edges whose other side is not in it, chained
		std::unordered_map<int, int> next;
		bool ok = true;
		for (int f : members) {
			const hewn::Face &F = m.faces[f];
			for (int i = 0; i < F.size() && ok; i++) {
				const int a = F.v[i], b = F.v[(i + 1) % F.size()];
				auto it = owner.find(key(b, a));
				if (it != owner.end() && group[it->second] == f0) {
					continue;
				}
				ok = next.emplace(a, b).second; // (a corner touched twice: left as it is)
			}
		}
		std::vector<int> loop;
		if (next.empty()) {
			ok = false;
		}
		if (ok) {
			const int start = next.begin()->first;
			int v = start;
			do {
				loop.push_back(v);
				auto it = next.find(v);
				if (it == next.end() || loop.size() > next.size()) {
					ok = false;
					break;
				}
				v = it->second;
			} while (v != start);
			ok = ok && loop.size() == next.size() && loop.size() >= 3; // (one outline, no holes)
		}
		if (!ok) {
			for (int f : members) {
				out.push_back(m.faces[f]);
			}
			continue;
		}
		hewn::Face nf2 = hewn::make_face(loop, &m.faces[f0]);
		out.push_back(nf2);
	}
	m.faces = out;
}

} // namespace

void HewnMesh3D::_build_text() {
	data.clear();
	if (shape_text.strip_edges().is_empty()) {
		return;
	}
	Ref<TextMesh> tm;
	tm.instantiate();
	tm->set_text(shape_text);
	if (shape_font.is_valid()) {
		tm->set_font(shape_font);
	}
	const int px = 64;
	tm->set_font_size(px);
	tm->set_pixel_size(MAX(1e-5f, get_shape_param("size")) / (float)px);
	tm->set_depth(MAX(0.0f, get_shape_param("depth")));
	tm->set_curve_step(get_shape_param("curve_step"));
	tm->set_horizontal_alignment((HorizontalAlignment)CLAMP((int)get_shape_param("align"), 0, 2));
	tm->set_line_spacing(get_shape_param("line_spacing") * (float)px);
	const Array arrays = tm->get_mesh_arrays();
	if (arrays.size() <= Mesh::ARRAY_VERTEX || PackedVector3Array(arrays[Mesh::ARRAY_VERTEX]).is_empty()) {
		return;
	}
	Ref<ArrayMesh> am;
	am.instantiate();
	Array a2;
	a2.resize(Mesh::ARRAY_MAX);
	a2[Mesh::ARRAY_VERTEX] = arrays[Mesh::ARRAY_VERTEX];
	a2[Mesh::ARRAY_INDEX] = arrays[Mesh::ARRAY_INDEX];
	am->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, a2);
	mesh_to_hewn(am, data);
	hewn::weld_by_distance(data, 1e-5f);
	for (hewn::Face &f : data.faces) {
		f.material = 0;
		f.smooth = 0;
		f.manual_uv = false;
		f.uvp.world = true;
	}
	join_flat_triangles(data);
	// (the letters standing on the ground: their lowest point at 0, their depth behind)
	float lo = 1e30f;
	for (const Vector3 &q : data.pos) {
		lo = MIN(lo, q.y);
	}
	for (Vector3 &q : data.pos) {
		q.y -= lo;
	}
	if (get_shape_param("flip_normals") > 0.5f) {
		for (hewn::Face &f : data.faces) {
			f.reverse();
		}
	}
}

void HewnMesh3D::set_follow_lift(float p_lift) {
	follow_lift = p_lift;
	if (is_inside_tree()) {
		follow_changed();
	}
}

void HewnMesh3D::set_shape_text(const String &p_text) {
	if (shape_text == p_text) {
		return;
	}
	shape_text = p_text;
	if (shape == hewn::shapes::TEXT) {
		_regenerate_shape();
		// Picking and drawing need triangle indices for the new glyphs immediately.
		rebuild();
	}
}

void HewnMesh3D::set_shape_font(const Ref<Font> &p_font) {
	shape_font = p_font;
	if (shape == hewn::shapes::TEXT) {
		_regenerate_shape();
		rebuild();
	}
}

void HewnMesh3D::set_accent_preset(const Ref<Resource> &p_preset) {
	accent_preset = p_preset;
	if (accent_preset.is_valid() && shape == hewn::shapes::SWEEP && (int)get_shape_param("accent_shape") != 8) {
		set_shape_param("accent_shape", 8);
	}
	_on_profile_changed();
}

void HewnMesh3D::set_accent_mesh(const Ref<Mesh> &p_mesh) {
	const Callable c = callable_mp(this, &HewnMesh3D::_on_profile_changed);
	if (accent_mesh.is_valid() && accent_mesh->is_connected("changed", c)) {
		accent_mesh->disconnect("changed", c);
	}
	accent_mesh = p_mesh;
	if (accent_mesh.is_valid()) {
		accent_mesh->connect("changed", c);
		if (shape == hewn::shapes::SWEEP && (int)get_shape_param("accent_shape") != 8) {
			set_shape_param("accent_shape", 8);
		}
	}
	_on_profile_changed();
}

void HewnMesh3D::set_path_gaps(const PackedInt32Array &p_gaps) {
	path_gaps = p_gaps;
	if (shape == hewn::shapes::SWEEP) {
		_regenerate_shape();
		rebuild();
	}
}

void HewnMesh3D::set_sweep_mesh(const Ref<Mesh> &p_mesh) {
	if (sweep_mesh.is_valid() && sweep_mesh->is_connected("changed", callable_mp(this, &HewnMesh3D::_on_profile_changed))) {
		sweep_mesh->disconnect("changed", callable_mp(this, &HewnMesh3D::_on_profile_changed));
	}
	sweep_mesh = p_mesh;
	if (sweep_mesh.is_valid()) {
		sweep_mesh->connect("changed", callable_mp(this, &HewnMesh3D::_on_profile_changed));
		if (shape == hewn::shapes::SWEEP) {
			set_shape_param("profile", 7);
		}
	}
	_on_profile_changed();
}

void HewnMesh3D::create_from_mesh(const Ref<Mesh> &p_mesh, bool p_quadify) {
	ERR_FAIL_COND(p_mesh.is_null());
	data.clear();
	materials.clear();
	for (int s = 0; s < p_mesh->get_surface_count(); s++) {
		const Array arrays = p_mesh->surface_get_arrays(s);
		const PackedVector3Array v = arrays[Mesh::ARRAY_VERTEX];
		const PackedInt32Array idx = arrays[Mesh::ARRAY_INDEX];
		const PackedVector2Array uv = arrays[Mesh::ARRAY_TEX_UV];
		const PackedColorArray col = arrays[Mesh::ARRAY_COLOR];
		materials.push_back(p_mesh->surface_get_material(s));
		const int base = (int)data.pos.size();
		for (int64_t i = 0; i < v.size(); i++) {
			data.pos.push_back(v[i]);
		}
		const int64_t n = idx.size() > 0 ? idx.size() : v.size();
		for (int64_t t = 0; t + 2 < n; t += 3) {
			int c[3];
			for (int k = 0; k < 3; k++) {
				c[k] = idx.size() > 0 ? idx[t + k] : (int)(t + k);
			}
			// Godot fronts are clockwise; store counter-clockwise.
			const int order[3] = { c[0], c[2], c[1] };
			hewn::Face f;
			for (int k = 0; k < 3; k++) {
				f.v.push_back(base + order[k]);
				f.uv.push_back(order[k] < uv.size() ? uv[order[k]] : Vector2());
				f.col.push_back(order[k] < col.size() ? col[order[k]] : Color(1, 1, 1, 1));
			}
			f.manual_uv = uv.size() > 0;
			f.material = s;
			data.faces.push_back(f);
		}
	}
	hewn::weld_by_distance(data, 1e-5f);
	if (p_quadify) {
		hewn::ops::quadify(data, 1.0f);
	}
	// UVs that are the faces' own projection turned / scaled / moved (a baked Hewn mesh) become that
	// projection again: moved faces keep tiling instead of stretching
	for (int f = 0; f < (int)data.faces.size(); f++) {
		if (data.faces[f].manual_uv && data.faces[f].uv.size() == data.faces[f].v.size()) {
			const std::vector<Vector2> uv = data.faces[f].uv;
			hewn::set_face_uvs(data, f, Transform3D(), uv);
		}
	}
	selection.clear();
	if (shape != hewn::shapes::CUSTOM) {
		shape = hewn::shapes::CUSTOM;
		_shape_lost();
	}
	notify_property_list_changed();
	rebuild();
}

String HewnMesh3D::get_info() const {
	int tris = 0;
	for (const hewn::Face &f : data.faces) {
		tris += MAX(0, f.size() - 2);
	}
	return vformat("%d vertices, %d faces, %d triangles", (int)data.pos.size(), (int)data.faces.size(), tris);
}

// ------------------------------------------------------------------ bindings

void HewnMesh3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_shape", "shape"), &HewnMesh3D::set_shape);
	ClassDB::bind_method(D_METHOD("get_shape"), &HewnMesh3D::get_shape);
	ClassDB::bind_method(D_METHOD("set_shape_params", "params"), &HewnMesh3D::set_shape_params);
	ClassDB::bind_method(D_METHOD("get_shape_params"), &HewnMesh3D::get_shape_params);
	ClassDB::bind_method(D_METHOD("set_poly_points", "points"), &HewnMesh3D::set_poly_points);
	ClassDB::bind_method(D_METHOD("set_roof_sides", "sides"), &HewnMesh3D::set_roof_sides);
	ClassDB::bind_method(D_METHOD("get_roof_sides"), &HewnMesh3D::get_roof_sides);
	ClassDB::bind_method(D_METHOD("get_roof_gable_sides"), &HewnMesh3D::get_roof_gable_sides);
	ClassDB::bind_method(D_METHOD("set_follow_curve", "path"), &HewnMesh3D::set_follow_curve);
	ClassDB::bind_method(D_METHOD("get_follow_curve"), &HewnMesh3D::get_follow_curve);
	ClassDB::bind_method(D_METHOD("get_poly_points"), &HewnMesh3D::get_poly_points);
	ClassDB::bind_method(D_METHOD("set_shape_param", "name", "value"), &HewnMesh3D::set_shape_param);
	ClassDB::bind_method(D_METHOD("get_shape_param", "name"), &HewnMesh3D::get_shape_param);
	ClassDB::bind_method(D_METHOD("set_mesh_data", "data"), &HewnMesh3D::set_mesh_data);
	ClassDB::bind_method(D_METHOD("get_mesh_data"), &HewnMesh3D::get_mesh_data);
	ClassDB::bind_method(D_METHOD("set_materials", "materials"), &HewnMesh3D::set_materials);
	ClassDB::bind_method(D_METHOD("get_materials"), &HewnMesh3D::get_materials);
	ClassDB::bind_method(D_METHOD("set_collision_mode", "mode"), &HewnMesh3D::set_collision_mode);
	ClassDB::bind_method(D_METHOD("get_collision_mode"), &HewnMesh3D::get_collision_mode);
	ClassDB::bind_method(D_METHOD("get_state"), &HewnMesh3D::get_state);
	ClassDB::bind_method(D_METHOD("has_weights"), &HewnMesh3D::has_weights);
	ClassDB::bind_method(D_METHOD("get_vertex_weights", "vertex"), &HewnMesh3D::get_vertex_weights);
	ClassDB::bind_method(D_METHOD("clear_weights"), &HewnMesh3D::clear_weights);
	ClassDB::bind_method(D_METHOD("set_state", "state"), &HewnMesh3D::set_state);
	ClassDB::bind_method(D_METHOD("set_state_packed", "packed"), &HewnMesh3D::set_state_packed);
	ClassDB::bind_method(D_METHOD("set_state_holder", "holder"), &HewnMesh3D::set_state_holder);
	ClassDB::bind_method(D_METHOD("get_state_packed"), &HewnMesh3D::get_state_packed);
	ClassDB::bind_method(D_METHOD("get_selected_vertices"), &HewnMesh3D::get_selected_vertices);
	ClassDB::bind_method(D_METHOD("get_selected_edges"), &HewnMesh3D::get_selected_edges);
	ClassDB::bind_method(D_METHOD("get_selected_faces"), &HewnMesh3D::get_selected_faces);
	ClassDB::bind_method(D_METHOD("select_vertices", "indices"), &HewnMesh3D::select_vertices);
	ClassDB::bind_method(D_METHOD("select_edges", "indices"), &HewnMesh3D::select_edges);
	ClassDB::bind_method(D_METHOD("select_faces", "indices"), &HewnMesh3D::select_faces);
	ClassDB::bind_method(D_METHOD("select_all"), &HewnMesh3D::select_all);
	ClassDB::bind_method(D_METHOD("invert_selection"), &HewnMesh3D::invert_selection);
	ClassDB::bind_method(D_METHOD("deselect_all"), &HewnMesh3D::deselect_all);
	ClassDB::bind_method(D_METHOD("set_vertex_positions", "indices", "positions"), &HewnMesh3D::set_vertex_positions);
	ClassDB::bind_method(D_METHOD("get_selection_state"), &HewnMesh3D::get_selection_state);
	ClassDB::bind_method(D_METHOD("set_selection_state", "state"), &HewnMesh3D::set_selection_state);
	ADD_SIGNAL(MethodInfo("selection_restored"));
	ClassDB::bind_method(D_METHOD("rebuild"), &HewnMesh3D::rebuild);
	ClassDB::bind_method(D_METHOD("commit_positions"), &HewnMesh3D::commit_positions);
	ClassDB::bind_method(D_METHOD("dyntopo_refine", "center", "radius", "max_length", "subdivide", "collapse"), &HewnMesh3D::dyntopo_refine, DEFVAL(true), DEFVAL(true));
	ClassDB::bind_method(D_METHOD("finish_positions"), &HewnMesh3D::finish_positions);
	ClassDB::bind_method(D_METHOD("get_edge_loop", "a", "b"), &HewnMesh3D::get_edge_loop);
	ClassDB::bind_method(D_METHOD("get_edge_ring", "a", "b"), &HewnMesh3D::get_edge_ring);
	ClassDB::bind_method(D_METHOD("get_face_loop", "face", "a", "b"), &HewnMesh3D::get_face_loop);
	ClassDB::bind_method(D_METHOD("grow_faces", "faces", "max_angle"), &HewnMesh3D::grow_faces, DEFVAL(181.0));
	ClassDB::bind_method(D_METHOD("get_linked_faces", "faces"), &HewnMesh3D::get_linked_faces);

	ClassDB::bind_method(D_METHOD("get_vertex_count"), &HewnMesh3D::get_vertex_count);
	ClassDB::bind_method(D_METHOD("get_face_count"), &HewnMesh3D::get_face_count);
	ClassDB::bind_method(D_METHOD("get_vertices"), &HewnMesh3D::get_vertices);
	ClassDB::bind_method(D_METHOD("set_vertices", "vertices", "positions_only"), &HewnMesh3D::set_vertices, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("get_vertex", "index"), &HewnMesh3D::get_vertex);
	ClassDB::bind_method(D_METHOD("set_vertex", "index", "position"), &HewnMesh3D::set_vertex);
	ClassDB::bind_method(D_METHOD("get_face", "face"), &HewnMesh3D::get_face);
	ClassDB::bind_method(D_METHOD("add_vertex", "position"), &HewnMesh3D::add_vertex);
	ClassDB::bind_method(D_METHOD("add_face", "indices", "material"), &HewnMesh3D::add_face, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("clear_mesh"), &HewnMesh3D::clear_mesh);
	ClassDB::bind_method(D_METHOD("get_face_material", "face"), &HewnMesh3D::get_face_material);
	ClassDB::bind_method(D_METHOD("get_face_role", "face"), &HewnMesh3D::get_face_role);
	ClassDB::bind_method(D_METHOD("apply_material", "material", "faces"), &HewnMesh3D::apply_material, DEFVAL(PackedInt32Array()));
	ClassDB::bind_method(D_METHOD("compact_materials"), &HewnMesh3D::compact_materials);
	ClassDB::bind_method(D_METHOD("uv_lock_begin"), &HewnMesh3D::uv_lock_begin);
	ClassDB::bind_method(D_METHOD("uv_lock_end"), &HewnMesh3D::uv_lock_end);
	ClassDB::bind_method(D_METHOD("set_face_material", "face", "material"), &HewnMesh3D::set_face_material);
	ClassDB::bind_method(D_METHOD("get_face_smoothing", "face"), &HewnMesh3D::get_face_smoothing);
	ClassDB::bind_method(D_METHOD("set_face_smoothing", "face", "group"), &HewnMesh3D::set_face_smoothing);
	ClassDB::bind_method(D_METHOD("set_face_color", "face", "color"), &HewnMesh3D::set_face_color);
	ClassDB::bind_method(D_METHOD("get_face_normal", "face"), &HewnMesh3D::get_face_normal);
	ClassDB::bind_method(D_METHOD("get_face_center", "face"), &HewnMesh3D::get_face_center);

	ClassDB::bind_method(D_METHOD("extrude_faces", "faces", "distance", "individual", "dissolve_orthogonal"), &HewnMesh3D::extrude_faces, DEFVAL(false), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("inset_faces", "faces", "amount", "individual"), &HewnMesh3D::inset_faces, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("delete_faces", "faces"), &HewnMesh3D::delete_faces);
	ClassDB::bind_method(D_METHOD("flip_faces", "faces"), &HewnMesh3D::flip_faces);
	ClassDB::bind_method(D_METHOD("subdivide_faces", "faces"), &HewnMesh3D::subdivide_faces);
	ClassDB::bind_method(D_METHOD("subdivide_faces_ex", "faces", "cuts", "smoothness", "ngons", "fractal", "along_normal", "seed"), &HewnMesh3D::subdivide_faces_ex,
			DEFVAL(1), DEFVAL(0.0f), DEFVAL(true), DEFVAL(0.0f), DEFVAL(0.0f), DEFVAL(0));
	ClassDB::bind_method(D_METHOD("triangulate_faces", "faces"), &HewnMesh3D::triangulate_faces);
	ClassDB::bind_method(D_METHOD("merge_faces", "faces"), &HewnMesh3D::merge_faces);
	ClassDB::bind_method(D_METHOD("detach_faces", "faces"), &HewnMesh3D::detach_faces);
	ClassDB::bind_method(D_METHOD("conform_normals"), &HewnMesh3D::conform_normals);
	ClassDB::bind_method(D_METHOD("bevel_edges", "edge_pairs", "amount", "segments", "profile", "clamp"), &HewnMesh3D::bevel_edges, DEFVAL(1), DEFVAL(PackedVector2Array()),
			DEFVAL(true));
	ClassDB::bind_method(D_METHOD("offset_edge_slide", "edge_pairs", "amount", "connect_ends"), &HewnMesh3D::offset_edge_slide, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("bridge_edge_loops", "edge_pairs", "segments", "smoothness", "twist"), &HewnMesh3D::bridge_edge_loops, DEFVAL(1), DEFVAL(1.0f), DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("thicken_faces", "faces", "thickness", "offset"), &HewnMesh3D::thicken_faces, DEFVAL(-1.0f));
	ClassDB::bind_method(D_METHOD("reshape_uvs", "faces", "iterations"), &HewnMesh3D::reshape_uvs, DEFVAL(60));
	ClassDB::bind_method(D_METHOD("randomize_hotspots", "faces", "new_seed", "ppm"), &HewnMesh3D::randomize_hotspots, DEFVAL(PackedInt32Array()), DEFVAL(true), DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("choose_hotspot", "faces", "cell", "ppm", "atlas"), &HewnMesh3D::choose_hotspot, DEFVAL(0.0f), DEFVAL(0));
	ClassDB::bind_method(D_METHOD("set_faces_hotspot_atlas", "faces", "atlas"), &HewnMesh3D::set_faces_hotspot_atlas);
	ClassDB::bind_method(D_METHOD("get_face_hotspot_atlas", "face"), &HewnMesh3D::get_face_hotspot_atlas);
	ClassDB::bind_method(D_METHOD("get_face_hotspot_lock", "face"), &HewnMesh3D::get_face_hotspot_lock);
	ClassDB::bind_method(D_METHOD("set_hotspot_atlases", "atlases"), &HewnMesh3D::set_hotspot_atlases);
	ClassDB::bind_method(D_METHOD("get_hotspot_atlases"), &HewnMesh3D::get_hotspot_atlases);
	ClassDB::bind_method(D_METHOD("set_faces_hotspot_fixed", "faces", "fixed"), &HewnMesh3D::set_faces_hotspot_fixed);
	ClassDB::bind_method(D_METHOD("is_face_hotspot_fixed", "face"), &HewnMesh3D::is_face_hotspot_fixed);
	ClassDB::bind_method(D_METHOD("get_face_hotspot", "face"), &HewnMesh3D::get_face_hotspot);
	ClassDB::bind_method(D_METHOD("set_hotspot_atlas", "atlas"), &HewnMesh3D::set_hotspot_atlas);
	ClassDB::bind_method(D_METHOD("get_hotspot_atlas"), &HewnMesh3D::get_hotspot_atlas);
	ClassDB::bind_method(D_METHOD("set_hotspot_auto", "on"), &HewnMesh3D::set_hotspot_auto);
	ClassDB::bind_method(D_METHOD("get_hotspot_auto"), &HewnMesh3D::get_hotspot_auto);
	ClassDB::bind_method(D_METHOD("set_hotspot_combine", "on"), &HewnMesh3D::set_hotspot_combine);
	ClassDB::bind_method(D_METHOD("get_hotspot_combine"), &HewnMesh3D::get_hotspot_combine);
	ClassDB::bind_method(D_METHOD("set_hotspot_angle", "degrees"), &HewnMesh3D::set_hotspot_angle);
	ClassDB::bind_method(D_METHOD("set_hotspot_floor_angle", "degrees"), &HewnMesh3D::set_hotspot_floor_angle);
	ClassDB::bind_method(D_METHOD("get_hotspot_angle"), &HewnMesh3D::get_hotspot_angle);
	ClassDB::bind_method(D_METHOD("get_hotspot_floor_angle"), &HewnMesh3D::get_hotspot_floor_angle);
	ClassDB::bind_method(D_METHOD("set_hotspot_weight", "value"), &HewnMesh3D::set_hotspot_weight);
	ClassDB::bind_method(D_METHOD("get_hotspot_weight"), &HewnMesh3D::get_hotspot_weight);
	ClassDB::bind_method(D_METHOD("set_hotspot_spread", "value"), &HewnMesh3D::set_hotspot_spread);
	ClassDB::bind_method(D_METHOD("get_hotspot_spread"), &HewnMesh3D::get_hotspot_spread);
	ClassDB::bind_method(D_METHOD("set_hotspot_world_size", "on"), &HewnMesh3D::set_hotspot_world_size);
	ClassDB::bind_method(D_METHOD("get_hotspot_world_size"), &HewnMesh3D::get_hotspot_world_size);
	ClassDB::bind_method(D_METHOD("set_hotspot_seed", "seed"), &HewnMesh3D::set_hotspot_seed);
	ClassDB::bind_method(D_METHOD("get_hotspot_seed"), &HewnMesh3D::get_hotspot_seed);
	ClassDB::bind_method(D_METHOD("set_hotspot_ppm", "ppm"), &HewnMesh3D::set_hotspot_ppm);
	ClassDB::bind_method(D_METHOD("get_hotspot_ppm"), &HewnMesh3D::get_hotspot_ppm);
	ClassDB::bind_method(D_METHOD("set_face_uv2", "face", "uv2"), &HewnMesh3D::set_face_uv2);
	ClassDB::bind_method(D_METHOD("get_face_uv2", "face"), &HewnMesh3D::get_face_uv2);
	ClassDB::bind_method(D_METHOD("rotate_edges", "edge_pairs"), &HewnMesh3D::rotate_edges);
	ClassDB::bind_method(D_METHOD("split_faces", "faces"), &HewnMesh3D::split_faces);
	ClassDB::bind_method(D_METHOD("duplicate_vertices", "vertices"), &HewnMesh3D::duplicate_vertices);
	ClassDB::bind_method(D_METHOD("recalculate_normals", "inside"), &HewnMesh3D::recalculate_normals, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("make_face", "vertices"), &HewnMesh3D::make_face);
	ClassDB::bind_method(D_METHOD("bisect", "point", "normal", "clear_inner", "clear_outer", "fill"), &HewnMesh3D::bisect, DEFVAL(false), DEFVAL(false), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("move_face_plane", "face", "delta", "collapse"), &HewnMesh3D::move_face_plane, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("cut_box", "box", "faces"), &HewnMesh3D::cut_box, DEFVAL(PackedInt32Array()));
	ClassDB::bind_method(D_METHOD("bridge_holes", "a", "b"), &HewnMesh3D::bridge_holes);
	ClassDB::bind_method(D_METHOD("make_alcove", "loop", "depth"), &HewnMesh3D::make_alcove);
	ClassDB::bind_method(D_METHOD("fill_hole", "loop"), &HewnMesh3D::fill_hole);
	ClassDB::bind_method(D_METHOD("wrap_texture", "from_face", "to_face", "material"), &HewnMesh3D::wrap_texture, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("get_face_uvs", "face"), &HewnMesh3D::get_face_uvs);
	ClassDB::bind_method(D_METHOD("edit_uvs", "faces", "op", "args"), &HewnMesh3D::edit_uvs, DEFVAL(Array()));
	ClassDB::bind_method(D_METHOD("set_faces_hidden", "faces", "hidden"), &HewnMesh3D::set_faces_hidden);
	ClassDB::bind_method(D_METHOD("is_face_hidden", "face"), &HewnMesh3D::is_face_hidden);
	ClassDB::bind_method(D_METHOD("set_faces_double_sided", "faces", "on"), &HewnMesh3D::set_faces_double_sided);
	ClassDB::bind_method(D_METHOD("is_face_double_sided", "face"), &HewnMesh3D::is_face_double_sided);
	ClassDB::bind_method(D_METHOD("join_mesh", "other", "keep_overlap"), &HewnMesh3D::join_mesh, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("get_uv_bounds", "faces"), &HewnMesh3D::get_uv_bounds);
	ClassDB::bind_method(D_METHOD("poke_faces", "faces"), &HewnMesh3D::poke_faces);
	ClassDB::bind_method(D_METHOD("bridge_faces", "faces", "segments", "smoothness", "twist"), &HewnMesh3D::bridge_faces, DEFVAL(1), DEFVAL(1.0f), DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("split_edges", "edge_pairs"), &HewnMesh3D::split_edges);
	ClassDB::bind_method(D_METHOD("bevel_vertices", "vertices", "amount"), &HewnMesh3D::bevel_vertices);
	ClassDB::bind_method(D_METHOD("set_edge_attributes", "a", "b", "seam", "sharp", "crease", "bevel_weight"), &HewnMesh3D::set_edge_attributes);
	ClassDB::bind_method(D_METHOD("get_edge_attributes", "a", "b"), &HewnMesh3D::get_edge_attributes);
	ClassDB::bind_method(D_METHOD("limited_dissolve", "angle"), &HewnMesh3D::limited_dissolve, DEFVAL(5.0f));
	ClassDB::bind_method(D_METHOD("loop_cut", "a", "b", "cuts", "t"), &HewnMesh3D::loop_cut, DEFVAL(1), DEFVAL(0.5f));
	ClassDB::bind_method(D_METHOD("knife_cut", "points", "faces", "view_direction"), &HewnMesh3D::knife_cut);
	ClassDB::bind_method(D_METHOD("set_world_uv_all", "scale"), &HewnMesh3D::set_world_uv_all);
	ClassDB::bind_method(D_METHOD("boolean_with", "other", "operation"), &HewnMesh3D::boolean_with);
	BIND_ENUM_CONSTANT(BOOLEAN_UNION);
	BIND_ENUM_CONSTANT(BOOLEAN_SUBTRACT);
	BIND_ENUM_CONSTANT(BOOLEAN_INTERSECT);
	ClassDB::bind_method(D_METHOD("extrude_edges", "edge_pairs", "distance"), &HewnMesh3D::extrude_edges);
	ClassDB::bind_method(D_METHOD("connect_edges", "edge_pairs"), &HewnMesh3D::connect_edges);
	ClassDB::bind_method(D_METHOD("insert_edge_loops", "edge_pairs"), &HewnMesh3D::insert_edge_loops);
	ClassDB::bind_method(D_METHOD("subdivide_edges", "edge_pairs", "cuts", "ngons"), &HewnMesh3D::subdivide_edges, DEFVAL(1), DEFVAL(true));
	ClassDB::bind_method(D_METHOD("bridge_edges", "edge_pairs"), &HewnMesh3D::bridge_edges);
	ClassDB::bind_method(D_METHOD("dissolve_edges", "edge_pairs"), &HewnMesh3D::dissolve_edges);
	ClassDB::bind_method(D_METHOD("dissolve_vertices", "vertices"), &HewnMesh3D::dissolve_vertices);
	ClassDB::bind_method(D_METHOD("to_circle", "vertices", "faces", "regular", "influence"), &HewnMesh3D::to_circle, DEFVAL(true), DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("get_face_triangles", "face"), &HewnMesh3D::get_face_triangles);
	ClassDB::bind_method(D_METHOD("get_shape_anchor"), &HewnMesh3D::get_shape_anchor);
	ClassDB::bind_method(D_METHOD("weld_vertices", "vertices", "distance"), &HewnMesh3D::weld_vertices);
	ClassDB::bind_method(D_METHOD("collapse_vertices", "vertices"), &HewnMesh3D::collapse_vertices);
	ClassDB::bind_method(D_METHOD("split_vertices", "vertices"), &HewnMesh3D::split_vertices);
	ClassDB::bind_method(D_METHOD("connect_vertices", "vertices"), &HewnMesh3D::connect_vertices);
	ClassDB::bind_method(D_METHOD("fill_holes"), &HewnMesh3D::fill_holes);
	ClassDB::bind_method(D_METHOD("subdivide_smooth"), &HewnMesh3D::subdivide_smooth);
	ClassDB::bind_method(D_METHOD("auto_smooth", "angle"), &HewnMesh3D::auto_smooth, DEFVAL(30.0));
	ClassDB::bind_method(D_METHOD("quadify", "angle"), &HewnMesh3D::quadify, DEFVAL(1.0));

	ClassDB::bind_method(D_METHOD("freeze_transform"), &HewnMesh3D::freeze_transform);
	ClassDB::bind_method(D_METHOD("set_pivot", "local_point"), &HewnMesh3D::set_pivot);
	ClassDB::bind_method(D_METHOD("center_pivot"), &HewnMesh3D::center_pivot);
	ClassDB::bind_method(D_METHOD("merge_from", "other"), &HewnMesh3D::merge_from);
	ClassDB::bind_method(D_METHOD("get_inner_faces"), &HewnMesh3D::get_inner_faces);
	ClassDB::bind_method(D_METHOD("update_cuts"), &HewnMesh3D::_cuts_refresh);
	ClassDB::bind_method(D_METHOD("is_cut"), &HewnMesh3D::is_cut);
	ClassDB::bind_method(D_METHOD("arch_edges", "edge_pairs", "segments", "rise"), &HewnMesh3D::arch_edges, DEFVAL(8), DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("sweep_along", "path"), &HewnMesh3D::sweep_along);
	ClassDB::bind_method(D_METHOD("to_array_mesh"), &HewnMesh3D::to_array_mesh);
	ClassDB::bind_method(D_METHOD("to_obj"), &HewnMesh3D::to_obj);
	ClassDB::bind_method(D_METHOD("export_obj", "path"), &HewnMesh3D::export_obj);
	ClassDB::bind_method(D_METHOD("export_gltf", "path"), &HewnMesh3D::export_gltf);
	ClassDB::bind_method(D_METHOD("create_from_mesh", "mesh", "quadify"), &HewnMesh3D::create_from_mesh, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("set_custom_formats", "formats"), &HewnMesh3D::set_custom_formats);
	ClassDB::bind_method(D_METHOD("get_custom_formats"), &HewnMesh3D::get_custom_formats);
	ClassDB::bind_method(D_METHOD("set_custom_value", "channel", "vertices", "value"), &HewnMesh3D::set_custom_value);
	ClassDB::bind_method(D_METHOD("get_info"), &HewnMesh3D::get_info);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "shape", PROPERTY_HINT_ENUM, SHAPE_ENUM), "set_shape", "get_shape");
	// the formats of CUSTOM0..3 in the built mesh (Mesh.ArrayCustomFormat; -1: not written)
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_INT32_ARRAY, "custom_formats", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_custom_formats", "get_custom_formats");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "shape_params", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_shape_params", "get_shape_params");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_VECTOR3_ARRAY, "poly_points", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_poly_points", "get_poly_points");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_INT32_ARRAY, "roof_sides", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_roof_sides", "get_roof_sides");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "follow_curve", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Path3D"), "set_follow_curve", "get_follow_curve");
	ClassDB::bind_method(D_METHOD("set_path_gaps", "gaps"), &HewnMesh3D::set_path_gaps);
	ClassDB::bind_method(D_METHOD("get_path_gaps"), &HewnMesh3D::get_path_gaps);
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_INT32_ARRAY, "path_gaps", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_path_gaps", "get_path_gaps");
	// (the slots are resource pickers: a click opens the material, as for Array[Material] in a script)
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "materials", PROPERTY_HINT_ARRAY_TYPE,
						 String::num_int64(Variant::OBJECT) + "/" + String::num_int64(PROPERTY_HINT_RESOURCE_TYPE) + ":Material"),
			"set_materials", "get_materials");
	ClassDB::bind_method(D_METHOD("set_collision_ratio", "ratio"), &HewnMesh3D::set_collision_ratio);
	ClassDB::bind_method(D_METHOD("get_collision_ratio"), &HewnMesh3D::get_collision_ratio);
	ClassDB::bind_method(D_METHOD("set_collision_max_pieces", "count"), &HewnMesh3D::set_collision_max_pieces);
	ClassDB::bind_method(D_METHOD("get_collision_max_pieces"), &HewnMesh3D::get_collision_max_pieces);
	ClassDB::bind_method(D_METHOD("set_collision_axis", "axis"), &HewnMesh3D::set_collision_axis);
	ClassDB::bind_method(D_METHOD("get_collision_axis"), &HewnMesh3D::get_collision_axis);
	ClassDB::bind_method(D_METHOD("set_collision_metadata", "metadata"), &HewnMesh3D::set_collision_metadata);
	ClassDB::bind_method(D_METHOD("get_collision_metadata"), &HewnMesh3D::get_collision_metadata);
	ClassDB::bind_method(D_METHOD("set_collision_groups", "groups"), &HewnMesh3D::set_collision_groups);
	ClassDB::bind_method(D_METHOD("get_collision_groups"), &HewnMesh3D::get_collision_groups);
	ClassDB::bind_method(D_METHOD("get_collision_shapes"), &HewnMesh3D::get_collision_shapes);
	ClassDB::bind_method(D_METHOD("set_collision_layer", "layer"), &HewnMesh3D::set_collision_layer);
	ClassDB::bind_method(D_METHOD("get_collision_layer"), &HewnMesh3D::get_collision_layer);
	ClassDB::bind_method(D_METHOD("set_collision_mask", "mask"), &HewnMesh3D::set_collision_mask);
	ClassDB::bind_method(D_METHOD("get_collision_mask"), &HewnMesh3D::get_collision_mask);
	ClassDB::bind_method(D_METHOD("can_primitive_collision"), &HewnMesh3D::can_primitive_collision);
	ADD_GROUP("Hotspot", "hotspot_");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "hotspot_atlases", PROPERTY_HINT_ARRAY_TYPE, "HewnHotspotAtlas"), "set_hotspot_atlases", "get_hotspot_atlases");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "hotspot_atlas", PROPERTY_HINT_RESOURCE_TYPE, "HewnHotspotAtlas", PROPERTY_USAGE_NONE), "set_hotspot_atlas", "get_hotspot_atlas");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "hotspot_auto"), "set_hotspot_auto", "get_hotspot_auto");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "hotspot_combine"), "set_hotspot_combine", "get_hotspot_combine");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hotspot_angle", PROPERTY_HINT_RANGE, "0,180,0.5,degrees"), "set_hotspot_angle", "get_hotspot_angle");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hotspot_floor_angle", PROPERTY_HINT_RANGE, "0,90,0.5,degrees"), "set_hotspot_floor_angle", "get_hotspot_floor_angle");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hotspot_weight", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_hotspot_weight", "get_hotspot_weight");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hotspot_spread", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_hotspot_spread", "get_hotspot_spread");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "hotspot_world_size"), "set_hotspot_world_size", "get_hotspot_world_size");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "hotspot_seed", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_hotspot_seed", "get_hotspot_seed");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hotspot_ppm", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_hotspot_ppm", "get_hotspot_ppm");
	ADD_GROUP("Collision", "collision_");
	ClassDB::bind_method(D_METHOD("set_collision_only", "on"), &HewnMesh3D::set_collision_only);
	ClassDB::bind_method(D_METHOD("get_collision_only"), &HewnMesh3D::get_collision_only);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "collision_only"), "set_collision_only", "get_collision_only");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "collision_mode", PROPERTY_HINT_ENUM, "None:0,Trimesh:1,Convex:2,Simplified Convex:3,Multiple Convex:4,Box:5,Capsule:6,Cylinder:7,Sphere:8,Primitive:9,Simplified Trimesh:10"), "set_collision_mode", "get_collision_mode");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "collision_ratio", PROPERTY_HINT_RANGE, "0.01,1,0.01"), "set_collision_ratio", "get_collision_ratio");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "collision_max_pieces", PROPERTY_HINT_RANGE, "1,64,1"), "set_collision_max_pieces", "get_collision_max_pieces");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "collision_axis", PROPERTY_HINT_ENUM, "Longest,X,Y,Z"), "set_collision_axis", "get_collision_axis");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "collision_layer", PROPERTY_HINT_LAYERS_3D_PHYSICS), "set_collision_layer", "get_collision_layer");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "collision_mask", PROPERTY_HINT_LAYERS_3D_PHYSICS), "set_collision_mask", "get_collision_mask");
	// (the names these had first: read from older scenes, not shown nor saved)
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "collision_metadata", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_collision_metadata", "get_collision_metadata");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "collision_groups", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_collision_groups", "get_collision_groups");
	// the game's nodes made of it (the mesh and its collision body) get these metadata and groups
	ADD_GROUP("Game Node", "game_");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "game_metadata"), "set_collision_metadata", "get_collision_metadata");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "game_groups"), "set_collision_groups", "get_collision_groups");
	ClassDB::bind_method(D_METHOD("set_game_script", "script"), &HewnMesh3D::set_game_script);
	ClassDB::bind_method(D_METHOD("get_game_script"), &HewnMesh3D::get_game_script);
	ClassDB::bind_method(D_METHOD("set_collision_script", "script"), &HewnMesh3D::set_collision_script);
	ClassDB::bind_method(D_METHOD("get_collision_script"), &HewnMesh3D::get_collision_script);
	ClassDB::bind_method(D_METHOD("set_merge_at_bake", "on"), &HewnMesh3D::set_merge_at_bake);
	ClassDB::bind_method(D_METHOD("get_merge_at_bake"), &HewnMesh3D::get_merge_at_bake);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "game_script", PROPERTY_HINT_RESOURCE_TYPE, "Script", PROPERTY_USAGE_EDITOR), "set_game_script", "get_game_script");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "game_collision_script", PROPERTY_HINT_RESOURCE_TYPE, "Script"), "set_collision_script", "get_collision_script");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "merge_at_bake"), "set_merge_at_bake", "get_merge_at_bake");
	ADD_GROUP("", "");
	ClassDB::bind_method(D_METHOD("set_lightmap_uv2", "on"), &HewnMesh3D::set_lightmap_uv2);
	ClassDB::bind_method(D_METHOD("get_lightmap_uv2"), &HewnMesh3D::get_lightmap_uv2);
	ClassDB::bind_method(D_METHOD("set_lightmap_texel_size", "size"), &HewnMesh3D::set_lightmap_texel_size);
	ClassDB::bind_method(D_METHOD("get_lightmap_texel_size"), &HewnMesh3D::get_lightmap_texel_size);
	ClassDB::bind_method(D_METHOD("get_lightmap_size"), &HewnMesh3D::get_lightmap_size);
	ClassDB::bind_method(D_METHOD("get_game_mesh"), &HewnMesh3D::get_game_mesh);
	ClassDB::bind_method(D_METHOD("get_collision_shape"), &HewnMesh3D::get_collision_shape);
	ClassDB::bind_method(D_METHOD("get_trigger_shape"), &HewnMesh3D::get_trigger_shape);
	// Lightmap UVs (UV2) for LightmapGI, saved with the scene.
	ADD_GROUP("Lightmap", "lightmap_");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "lightmap_uv2"), "set_lightmap_uv2", "get_lightmap_uv2");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "lightmap_texel_size", PROPERTY_HINT_RANGE, "0.001,10,0.001,or_greater,suffix:m"), "set_lightmap_texel_size", "get_lightmap_texel_size");
	ADD_GROUP("", "");
	ClassDB::bind_method(D_METHOD("set_base_profile", "profile"), &HewnMesh3D::set_base_profile);
	ClassDB::bind_method(D_METHOD("get_base_profile"), &HewnMesh3D::get_base_profile);
	ClassDB::bind_method(D_METHOD("set_shaft_profile", "profile"), &HewnMesh3D::set_shaft_profile);
	ClassDB::bind_method(D_METHOD("get_shaft_profile"), &HewnMesh3D::get_shaft_profile);
	ClassDB::bind_method(D_METHOD("set_top_profile", "profile"), &HewnMesh3D::set_top_profile);
	ClassDB::bind_method(D_METHOD("get_top_profile"), &HewnMesh3D::get_top_profile);
	ClassDB::bind_method(D_METHOD("set_shape_profile", "profile"), &HewnMesh3D::set_shape_profile);
	ClassDB::bind_method(D_METHOD("get_shape_profile"), &HewnMesh3D::get_shape_profile);
	ClassDB::bind_method(D_METHOD("set_sweep_profile", "profile"), &HewnMesh3D::set_sweep_profile);
	ClassDB::bind_method(D_METHOD("get_sweep_profile"), &HewnMesh3D::get_sweep_profile);
	ClassDB::bind_method(D_METHOD("make_profiles_editable"), &HewnMesh3D::make_profiles_editable);
	ClassDB::bind_method(D_METHOD("get_column_center"), &HewnMesh3D::get_column_center);
	ClassDB::bind_method(D_METHOD("apply_modifier", "index"), &HewnMesh3D::apply_modifier);
	ClassDB::bind_method(D_METHOD("set_follow_lift", "lift"), &HewnMesh3D::set_follow_lift);
	ClassDB::bind_method(D_METHOD("get_follow_lift"), &HewnMesh3D::get_follow_lift);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "follow_lift", PROPERTY_HINT_RANGE, "-1000,1000,0.01,or_less,or_greater,suffix:m"), "set_follow_lift", "get_follow_lift");
	ClassDB::bind_method(D_METHOD("set_shape_text", "text"), &HewnMesh3D::set_shape_text);
	ClassDB::bind_method(D_METHOD("get_shape_text"), &HewnMesh3D::get_shape_text);
	ClassDB::bind_method(D_METHOD("set_shape_font", "font"), &HewnMesh3D::set_shape_font);
	ClassDB::bind_method(D_METHOD("get_shape_font"), &HewnMesh3D::get_shape_font);
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "shape_text", PROPERTY_HINT_MULTILINE_TEXT), "set_shape_text", "get_shape_text");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "shape_font", PROPERTY_HINT_RESOURCE_TYPE, "Font"), "set_shape_font", "get_shape_font");
	ClassDB::bind_method(D_METHOD("_on_profile_changed"), &HewnMesh3D::_on_profile_changed);
	ADD_GROUP("Profiles", "");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "base_profile", PROPERTY_HINT_RESOURCE_TYPE, "HewnProfile"), "set_base_profile", "get_base_profile");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "shaft_profile", PROPERTY_HINT_RESOURCE_TYPE, "HewnProfile"), "set_shaft_profile", "get_shaft_profile");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "top_profile", PROPERTY_HINT_RESOURCE_TYPE, "HewnProfile"), "set_top_profile", "get_top_profile");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "sweep_profile", PROPERTY_HINT_RESOURCE_TYPE, "HewnProfile"), "set_sweep_profile", "get_sweep_profile");
	ClassDB::bind_method(D_METHOD("set_sweep_mesh", "mesh"), &HewnMesh3D::set_sweep_mesh);
	ClassDB::bind_method(D_METHOD("get_sweep_mesh"), &HewnMesh3D::get_sweep_mesh);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "sweep_mesh", PROPERTY_HINT_RESOURCE_TYPE, "Mesh"), "set_sweep_mesh", "get_sweep_mesh");
	ClassDB::bind_method(D_METHOD("set_accent_mesh", "mesh"), &HewnMesh3D::set_accent_mesh);
	ClassDB::bind_method(D_METHOD("get_accent_mesh"), &HewnMesh3D::get_accent_mesh);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "accent_mesh", PROPERTY_HINT_RESOURCE_TYPE, "Mesh"), "set_accent_mesh", "get_accent_mesh");
	ClassDB::bind_method(D_METHOD("set_accent_preset", "preset"), &HewnMesh3D::set_accent_preset);
	ClassDB::bind_method(D_METHOD("get_accent_preset"), &HewnMesh3D::get_accent_preset);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "accent_preset", PROPERTY_HINT_RESOURCE_TYPE, "Resource"), "set_accent_preset", "get_accent_preset");
	// the door's opening / the arch's inner line / the wedge's slope, drawn (empty: the parameters')
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "shape_profile", PROPERTY_HINT_RESOURCE_TYPE, "HewnProfile"), "set_shape_profile", "get_shape_profile");
	ADD_GROUP("", "");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "mesh_data", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_mesh_data", "get_mesh_data");

	ClassDB::bind_method(D_METHOD("set_mirror_x", "on"), &HewnMesh3D::set_mirror_x);
	ClassDB::bind_method(D_METHOD("get_mirror_x"), &HewnMesh3D::get_mirror_x);
	ClassDB::bind_method(D_METHOD("set_mirror_y", "on"), &HewnMesh3D::set_mirror_y);
	ClassDB::bind_method(D_METHOD("get_mirror_y"), &HewnMesh3D::get_mirror_y);
	ClassDB::bind_method(D_METHOD("set_mirror_z", "on"), &HewnMesh3D::set_mirror_z);
	ClassDB::bind_method(D_METHOD("get_mirror_z"), &HewnMesh3D::get_mirror_z);
	ClassDB::bind_method(D_METHOD("set_mirror_merge", "distance"), &HewnMesh3D::set_mirror_merge);
	ClassDB::bind_method(D_METHOD("get_mirror_merge"), &HewnMesh3D::get_mirror_merge);
	ClassDB::bind_method(D_METHOD("set_solidify_thickness", "thickness"), &HewnMesh3D::set_solidify_thickness);
	ClassDB::bind_method(D_METHOD("get_solidify_thickness"), &HewnMesh3D::get_solidify_thickness);
	ClassDB::bind_method(D_METHOD("set_solidify_offset", "offset"), &HewnMesh3D::set_solidify_offset);
	ClassDB::bind_method(D_METHOD("get_solidify_offset"), &HewnMesh3D::get_solidify_offset);
	ClassDB::bind_method(D_METHOD("apply_modifiers"), &HewnMesh3D::apply_modifiers);
	ClassDB::bind_method(D_METHOD("set_modifiers", "modifiers"), &HewnMesh3D::set_modifiers);
	ClassDB::bind_method(D_METHOD("get_modifiers"), &HewnMesh3D::get_modifiers);
	ClassDB::bind_method(D_METHOD("add_modifier", "modifier"), &HewnMesh3D::add_modifier);
	ClassDB::bind_method(D_METHOD("has_modifiers"), &HewnMesh3D::has_modifiers);
	// The stack: Add Element, then New HewnArrayModifier / HewnMirrorModifier / ...; applied top to bottom.
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "modifiers", PROPERTY_HINT_ARRAY_TYPE,
						 String::num_int64(Variant::OBJECT) + "/" + String::num_int64(PROPERTY_HINT_RESOURCE_TYPE) + ":HewnModifier"),
			"set_modifiers", "get_modifiers");
	// old modifier properties: still settable (scripts, older scenes), they edit the stack
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "mirror_x", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_mirror_x", "get_mirror_x");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "mirror_y", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_mirror_y", "get_mirror_y");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "mirror_z", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_mirror_z", "get_mirror_z");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "mirror_merge", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_mirror_merge", "get_mirror_merge");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "solidify_thickness", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_solidify_thickness", "get_solidify_thickness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "solidify_offset", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_solidify_offset", "get_solidify_offset");

	ClassDB::bind_method(D_METHOD("set_boolean_targets", "targets"), &HewnMesh3D::set_boolean_targets);
	ClassDB::bind_method(D_METHOD("get_boolean_targets"), &HewnMesh3D::get_boolean_targets);
	ClassDB::bind_method(D_METHOD("set_boolean_ops", "ops"), &HewnMesh3D::set_boolean_ops);
	ClassDB::bind_method(D_METHOD("get_boolean_ops"), &HewnMesh3D::get_boolean_ops);
	ClassDB::bind_method(D_METHOD("set_boolean_cutter", "on"), &HewnMesh3D::set_boolean_cutter);
	ClassDB::bind_method(D_METHOD("set_mesh_cutter", "on"), &HewnMesh3D::set_mesh_cutter);
	ClassDB::bind_method(D_METHOD("is_mesh_cutter"), &HewnMesh3D::is_mesh_cutter);
	ClassDB::bind_method(D_METHOD("is_mesh_cut_closed"), &HewnMesh3D::is_mesh_cut_closed);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "mesh_cutter"), "set_mesh_cutter", "is_mesh_cutter");
	ClassDB::bind_method(D_METHOD("is_boolean_cutter"), &HewnMesh3D::is_boolean_cutter);
	ClassDB::bind_method(D_METHOD("add_boolean", "other", "op"), &HewnMesh3D::add_boolean);
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "boolean_targets", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_boolean_targets", "get_boolean_targets");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_INT32_ARRAY, "boolean_ops", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_boolean_ops", "get_boolean_ops");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "boolean_cutter", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_boolean_cutter", "is_boolean_cutter"); // (set by the boolean operations themselves)
	ClassDB::bind_method(D_METHOD("set_csg_model", "on"), &HewnMesh3D::set_csg_model);
	ClassDB::bind_method(D_METHOD("is_csg_model"), &HewnMesh3D::is_csg_model);
	ClassDB::bind_method(D_METHOD("set_csg_inverted", "on"), &HewnMesh3D::set_csg_inverted);
	ClassDB::bind_method(D_METHOD("is_csg_inverted"), &HewnMesh3D::is_csg_inverted);
	ClassDB::bind_method(D_METHOD("set_brush_operation", "operation"), &HewnMesh3D::set_brush_operation);
	ClassDB::bind_method(D_METHOD("get_brush_operation"), &HewnMesh3D::get_brush_operation);
	ClassDB::bind_method(D_METHOD("get_brush_nodes"), &HewnMesh3D::get_brush_nodes);
	ClassDB::bind_method(D_METHOD("is_brush"), &HewnMesh3D::is_brush);
	// (CSG models have no UI any more: kept in the file only, so older scenes still load)
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "csg_model", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_csg_model", "is_csg_model");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "csg_inverted", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_csg_inverted", "is_csg_inverted");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "brush_operation", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_brush_operation", "get_brush_operation");

	ClassDB::bind_method(D_METHOD("set_uv_anchor", "transform"), &HewnMesh3D::set_uv_anchor);
	ClassDB::bind_method(D_METHOD("get_uv_anchor"), &HewnMesh3D::get_uv_anchor);
	ClassDB::bind_method(D_METHOD("set_uv_anchored", "on"), &HewnMesh3D::set_uv_anchored);
	ClassDB::bind_method(D_METHOD("is_uv_anchored"), &HewnMesh3D::is_uv_anchored);
	ADD_PROPERTY(PropertyInfo(Variant::TRANSFORM3D, "uv_anchor", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_uv_anchor", "get_uv_anchor");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "uv_anchored", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_uv_anchored", "is_uv_anchored");
	ADD_SIGNAL(MethodInfo("mesh_changed"));
	ADD_SIGNAL(MethodInfo("geometry_moved"));

	BIND_ENUM_CONSTANT(COLLISION_NONE);
	BIND_ENUM_CONSTANT(COLLISION_TRIMESH);
	BIND_ENUM_CONSTANT(COLLISION_CONVEX);
	BIND_ENUM_CONSTANT(COLLISION_SIMPLIFIED_CONVEX);
	BIND_ENUM_CONSTANT(COLLISION_MULTIPLE_CONVEX);
	BIND_ENUM_CONSTANT(COLLISION_BOX);
	BIND_ENUM_CONSTANT(COLLISION_CAPSULE);
	BIND_ENUM_CONSTANT(COLLISION_CYLINDER);
	BIND_ENUM_CONSTANT(COLLISION_SPHERE);
	BIND_ENUM_CONSTANT(COLLISION_PRIMITIVE);
	BIND_ENUM_CONSTANT(COLLISION_SIMPLIFIED_TRIMESH);
}
