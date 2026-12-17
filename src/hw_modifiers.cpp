#include "hw_modifiers.h"

#include "hewn_mesh.h"
#include "hw_curve.h"

#include <godot_cpp/classes/curve3d.hpp>
#include <godot_cpp/classes/path3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>

#include <cmath>
#include <random>

using namespace godot;

int64_t HewnModifier::face_limit = 0;
ObjectID HewnModifier::pending_mesh;
ObjectID HewnModifier::pending_modifier;
int64_t HewnModifier::pending_faces = 0;

// ------------------------------------------------------------------ base

void HewnModifier::set_enabled(bool p_on) {
	enabled = p_on;
	emit_changed();
}

bool HewnModifier::is_enabled() const {
	return enabled;
}

void HewnModifier::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "on"), &HewnModifier::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &HewnModifier::is_enabled);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
}

// ------------------------------------------------------------------ mirror

void HewnMirrorModifier::set_axis(int p_axis, bool p_on) {
	if (p_axis >= 0 && p_axis < 3) {
		axes[p_axis] = p_on;
		emit_changed();
	}
}

bool HewnMirrorModifier::get_axis(int p_axis) const {
	return p_axis >= 0 && p_axis < 3 && axes[p_axis];
}

void HewnMirrorModifier::set_merge(bool p_on) {
	merge = p_on;
	emit_changed();
}

void HewnMirrorModifier::set_merge_distance(float p_dist) {
	merge_distance = MAX(0.0f, p_dist);
	emit_changed();
}

float HewnMirrorModifier::get_merge_distance() const {
	return merge_distance;
}

void HewnMirrorModifier::set_clipping(bool p_on) {
	clipping = p_on;
	emit_changed();
}

bool HewnMirrorModifier::get_clipping() const {
	return clipping;
}

void HewnMirrorModifier::set_mirror_object(const NodePath &p_path) {
	mirror_object = p_path;
	emit_changed();
}

NodePath HewnMirrorModifier::get_mirror_object() const {
	return mirror_object;
}

void HewnMirrorModifier::apply(hewn::Mesh &r_mesh, const HewnMesh3D *p_owner) const {
	// a Mirror Object: the mesh in its space (its origin and axes are the mirror's), mirrored, back
	Node3D *o = mirror_object.is_empty() || !p_owner ? nullptr : Object::cast_to<Node3D>(p_owner->resolve_path(mirror_object));
	Transform3D to;
	const bool other = o && o != (const Node3D *)p_owner && o->is_inside_tree() && p_owner->is_inside_tree();
	if (other) {
		to = o->get_global_transform().affine_inverse() * p_owner->get_global_transform();
		for (Vector3 &p : r_mesh.pos) {
			p = to.xform(p);
		}
	}
	for (int a = 0; a < 3; a++) {
		if (axes[a]) {
			hewn::ops::mirror(r_mesh, a, merge ? merge_distance : -1.0f); // (-1: the halves stay apart)
		}
	}
	if (other) {
		const Transform3D back = to.affine_inverse();
		for (Vector3 &p : r_mesh.pos) {
			p = back.xform(p); // (both halves go back alike: their faces stay turned the same way)
		}
	}
}

void HewnMirrorModifier::get_dependencies(const HewnMesh3D *p_owner, std::vector<Node *> &r_nodes) const {
	if (!mirror_object.is_empty() && p_owner) {
		if (Node *o = p_owner->resolve_path(mirror_object)) {
			r_nodes.push_back(o);
		}
	}
}

void HewnMirrorModifier::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_x", "on"), &HewnMirrorModifier::set_x);
	ClassDB::bind_method(D_METHOD("get_x"), &HewnMirrorModifier::get_x);
	ClassDB::bind_method(D_METHOD("set_y", "on"), &HewnMirrorModifier::set_y);
	ClassDB::bind_method(D_METHOD("get_y"), &HewnMirrorModifier::get_y);
	ClassDB::bind_method(D_METHOD("set_z", "on"), &HewnMirrorModifier::set_z);
	ClassDB::bind_method(D_METHOD("get_z"), &HewnMirrorModifier::get_z);
	ClassDB::bind_method(D_METHOD("set_merge", "on"), &HewnMirrorModifier::set_merge);
	ClassDB::bind_method(D_METHOD("get_merge"), &HewnMirrorModifier::get_merge);
	ClassDB::bind_method(D_METHOD("set_merge_distance", "distance"), &HewnMirrorModifier::set_merge_distance);
	ClassDB::bind_method(D_METHOD("get_merge_distance"), &HewnMirrorModifier::get_merge_distance);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "x"), "set_x", "get_x");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "y"), "set_y", "get_y");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "z"), "set_z", "get_z");
	ClassDB::bind_method(D_METHOD("set_clipping", "on"), &HewnMirrorModifier::set_clipping);
	ClassDB::bind_method(D_METHOD("get_clipping"), &HewnMirrorModifier::get_clipping);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "merge"), "set_merge", "get_merge");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "merge_distance", PROPERTY_HINT_RANGE, "0,1,0.0001,or_greater"), "set_merge_distance", "get_merge_distance");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "clipping"), "set_clipping", "get_clipping");
	ClassDB::bind_method(D_METHOD("set_mirror_object", "path"), &HewnMirrorModifier::set_mirror_object);
	ClassDB::bind_method(D_METHOD("get_mirror_object"), &HewnMirrorModifier::get_mirror_object);
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "mirror_object", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Node3D"), "set_mirror_object", "get_mirror_object");
}

// ------------------------------------------------------------------ solidify

void HewnSolidifyModifier::set_thickness(float p_value) {
	thickness = p_value;
	emit_changed();
}

float HewnSolidifyModifier::get_thickness() const {
	return thickness;
}

void HewnSolidifyModifier::set_offset(float p_value) {
	offset = CLAMP(p_value, -1.0f, 1.0f);
	emit_changed();
}

float HewnSolidifyModifier::get_offset() const {
	return offset;
}

void HewnSolidifyModifier::apply(hewn::Mesh &r_mesh, const HewnMesh3D *p_owner) const {
	if (std::fabs(thickness) > 1e-9f) {
		hewn::ops::solidify(r_mesh, thickness, offset);
	}
}

void HewnSolidifyModifier::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_thickness", "thickness"), &HewnSolidifyModifier::set_thickness);
	ClassDB::bind_method(D_METHOD("get_thickness"), &HewnSolidifyModifier::get_thickness);
	ClassDB::bind_method(D_METHOD("set_offset", "offset"), &HewnSolidifyModifier::set_offset);
	ClassDB::bind_method(D_METHOD("get_offset"), &HewnSolidifyModifier::get_offset);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "thickness", PROPERTY_HINT_RANGE, "-10,10,0.001,or_greater,or_less"), "set_thickness", "get_thickness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "offset", PROPERTY_HINT_RANGE, "-1,1,0.01"), "set_offset", "get_offset");
}

// ------------------------------------------------------------------ fracture

void HewnFractureModifier::set_pieces(int p_v) {
	pieces = CLAMP(p_v, 2, 512);
	emit_changed();
}

void HewnFractureModifier::set_seed(int p_v) {
	seed = MAX(0, p_v);
	emit_changed();
}

void HewnFractureModifier::set_gap(float p_v) {
	gap = MAX(0.0f, p_v);
	emit_changed();
}

void HewnFractureModifier::set_inner_material(int p_v) {
	inner_material = MAX(-1, p_v);
	emit_changed();
}

void HewnFractureModifier::set_game_pieces(int p_v) {
	game_pieces = CLAMP(p_v, 0, 2);
	emit_changed();
}

void HewnFractureModifier::apply(hewn::Mesh &r_mesh, const HewnMesh3D *p_owner) const {
	hewn::ops::fracture(r_mesh, pieces, seed, gap, inner_material);
}

void HewnFractureModifier::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_pieces", "pieces"), &HewnFractureModifier::set_pieces);
	ClassDB::bind_method(D_METHOD("get_pieces"), &HewnFractureModifier::get_pieces);
	ClassDB::bind_method(D_METHOD("set_seed", "seed"), &HewnFractureModifier::set_seed);
	ClassDB::bind_method(D_METHOD("get_seed"), &HewnFractureModifier::get_seed);
	ClassDB::bind_method(D_METHOD("set_gap", "gap"), &HewnFractureModifier::set_gap);
	ClassDB::bind_method(D_METHOD("get_gap"), &HewnFractureModifier::get_gap);
	ClassDB::bind_method(D_METHOD("set_inner_material", "slot"), &HewnFractureModifier::set_inner_material);
	ClassDB::bind_method(D_METHOD("get_inner_material"), &HewnFractureModifier::get_inner_material);
	ClassDB::bind_method(D_METHOD("set_game_pieces", "mode"), &HewnFractureModifier::set_game_pieces);
	ClassDB::bind_method(D_METHOD("get_game_pieces"), &HewnFractureModifier::get_game_pieces);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "pieces", PROPERTY_HINT_RANGE, "2,512,1"), "set_pieces", "get_pieces");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "seed", PROPERTY_HINT_RANGE, "0,100000,1"), "set_seed", "get_seed");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "gap", PROPERTY_HINT_RANGE, "0,1,0.001,or_greater,suffix:m"), "set_gap", "get_gap");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "inner_material", PROPERTY_HINT_RANGE, "-1,64,1"), "set_inner_material", "get_inner_material");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "game_pieces", PROPERTY_HINT_ENUM, "One Mesh,A Mesh Each,A Frozen Rigid Body Each"), "set_game_pieces", "get_game_pieces");
	BIND_ENUM_CONSTANT(GAME_ONE_MESH);
	BIND_ENUM_CONSTANT(GAME_MESHES);
	BIND_ENUM_CONSTANT(GAME_RIGID_BODIES);
}

// ------------------------------------------------------------------ subdivision surface

void HewnSubdivisionModifier::set_kind(int p_value) {
	kind = CLAMP(p_value, 0, 1);
	emit_changed();
}

void HewnSubdivisionModifier::set_levels(int p_value) {
	levels = CLAMP(p_value, 0, 6);
	emit_changed();
}

void HewnSubdivisionModifier::set_use_creases(bool p_value) {
	use_creases = p_value;
	emit_changed();
}

void HewnSubdivisionModifier::set_boundary_smooth(int p_value) {
	boundary_smooth = CLAMP(p_value, 0, 1);
	emit_changed();
}

void HewnSubdivisionModifier::set_uv_smooth(int p_value) {
	uv_smooth = CLAMP(p_value, 0, 1);
	emit_changed();
}

void HewnSubdivisionModifier::apply(hewn::Mesh &r_mesh, const HewnMesh3D *p_owner) const {
	hewn::ops::SubdivOptions o;
	o.levels = levels;
	o.simple = kind == SIMPLE;
	o.creases = use_creases;
	o.keep_corners = boundary_smooth == BOUNDARY_KEEP_CORNERS;
	o.uv_smooth = uv_smooth;
	hewn::ops::subdivide_smooth(r_mesh, o);
}

void HewnSubdivisionModifier::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_kind", "kind"), &HewnSubdivisionModifier::set_kind);
	ClassDB::bind_method(D_METHOD("get_kind"), &HewnSubdivisionModifier::get_kind);
	ClassDB::bind_method(D_METHOD("set_levels", "levels"), &HewnSubdivisionModifier::set_levels);
	ClassDB::bind_method(D_METHOD("get_levels"), &HewnSubdivisionModifier::get_levels);
	ClassDB::bind_method(D_METHOD("set_use_creases", "on"), &HewnSubdivisionModifier::set_use_creases);
	ClassDB::bind_method(D_METHOD("get_use_creases"), &HewnSubdivisionModifier::get_use_creases);
	ClassDB::bind_method(D_METHOD("set_boundary_smooth", "mode"), &HewnSubdivisionModifier::set_boundary_smooth);
	ClassDB::bind_method(D_METHOD("get_boundary_smooth"), &HewnSubdivisionModifier::get_boundary_smooth);
	ClassDB::bind_method(D_METHOD("set_uv_smooth", "mode"), &HewnSubdivisionModifier::set_uv_smooth);
	ClassDB::bind_method(D_METHOD("get_uv_smooth"), &HewnSubdivisionModifier::get_uv_smooth);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "kind", PROPERTY_HINT_ENUM, "Catmull-Clark,Simple"), "set_kind", "get_kind");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "levels", PROPERTY_HINT_RANGE, "0,6,1"), "set_levels", "get_levels");
	ADD_GROUP("Advanced", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_creases"), "set_use_creases", "get_use_creases");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "boundary_smooth", PROPERTY_HINT_ENUM, "All,Keep Corners"), "set_boundary_smooth", "get_boundary_smooth");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "uv_smooth", PROPERTY_HINT_ENUM, "None,Keep Boundaries"), "set_uv_smooth", "get_uv_smooth");
}

// ------------------------------------------------------------------ simplify

void HewnSimplifyModifier::set_mode(int p_value) {
	mode = CLAMP(p_value, 0, 1);
	notify_property_list_changed(); // (each mode its own field)
	emit_changed();
}

void HewnSimplifyModifier::set_ratio(float p_value) {
	ratio = CLAMP(p_value, 0.0f, 1.0f);
	emit_changed();
}

void HewnSimplifyModifier::set_angle_limit(float p_value) {
	angle_limit = CLAMP(p_value, 0.0f, 180.0f);
	emit_changed();
}

void HewnSimplifyModifier::apply(hewn::Mesh &r_mesh, const HewnMesh3D *p_owner) const {
	if (mode == PLANAR) {
		hewn::ops::planar_simplify(r_mesh, angle_limit);
	} else {
		hewn::ops::decimate_collapse(r_mesh, ratio);
	}
}

void HewnSimplifyModifier::_validate_property(PropertyInfo &p_property) const {
	if ((p_property.name == StringName("ratio") && mode != COLLAPSE) || (p_property.name == StringName("angle_limit") && mode != PLANAR)) {
		p_property.usage = PROPERTY_USAGE_STORAGE;
	}
}

void HewnSimplifyModifier::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_mode", "mode"), &HewnSimplifyModifier::set_mode);
	ClassDB::bind_method(D_METHOD("get_mode"), &HewnSimplifyModifier::get_mode);
	ClassDB::bind_method(D_METHOD("set_ratio", "ratio"), &HewnSimplifyModifier::set_ratio);
	ClassDB::bind_method(D_METHOD("get_ratio"), &HewnSimplifyModifier::get_ratio);
	ClassDB::bind_method(D_METHOD("set_angle_limit", "degrees"), &HewnSimplifyModifier::set_angle_limit);
	ClassDB::bind_method(D_METHOD("get_angle_limit"), &HewnSimplifyModifier::get_angle_limit);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "mode", PROPERTY_HINT_ENUM, "Collapse,Planar"), "set_mode", "get_mode");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "ratio", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_ratio", "get_ratio");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "angle_limit", PROPERTY_HINT_RANGE, "0,180,0.1,degrees"), "set_angle_limit", "get_angle_limit");
}

// ------------------------------------------------------------------ remesh

void HewnRemeshModifier::set_target_faces(int p_v) {
	target_faces = MAX(4, p_v);
	emit_changed();
}

void HewnRemeshModifier::set_keep_sharp(bool p_v) {
	keep_sharp = p_v;
	emit_changed();
}

void HewnRemeshModifier::set_mode(int p_value) {
	mode = CLAMP(p_value, 0, 5);
	notify_property_list_changed(); // (each mode its own fields)
	emit_changed();
}
void HewnRemeshModifier::set_voxel_size(float p_value) {
	voxel_size = MAX(0.0001f, p_value);
	emit_changed();
}
void HewnRemeshModifier::set_adaptivity(float p_value) {
	adaptivity = CLAMP(p_value, 0.0f, 1.0f);
	emit_changed();
}
void HewnRemeshModifier::set_octree_depth(int p_value) {
	octree_depth = CLAMP(p_value, 1, 10);
	emit_changed();
}
void HewnRemeshModifier::set_scale(float p_value) {
	scale = CLAMP(p_value, 0.01f, 0.99f);
	emit_changed();
}
void HewnRemeshModifier::set_sharpness(float p_value) {
	sharpness = MAX(0.0f, p_value);
	emit_changed();
}
void HewnRemeshModifier::set_remove_disconnected(bool p_value) {
	remove_disconnected = p_value;
	notify_property_list_changed();
	emit_changed();
}
void HewnRemeshModifier::set_threshold(float p_value) {
	threshold = CLAMP(p_value, 0.0f, 1.0f);
	emit_changed();
}
void HewnRemeshModifier::set_smooth_shading(bool p_value) {
	smooth_shading = p_value;
	emit_changed();
}

void HewnRemeshModifier::apply(hewn::Mesh &r_mesh, const HewnMesh3D *p_owner) const {
	if (mode == MODE_QUAD || mode == MODE_TRIANGLES) {
		// about the target number of faces: quads of the size that covers the surface with that many (each two
		// triangles for Triangles), on a grid, the points evened out along the surface
		float area = 0.0f;
		for (const hewn::Face &F : r_mesh.faces) {
			area += hewn::face_normal_raw(r_mesh, F).length() * 0.5f;
		}
		if (area <= 1e-9f) {
			return;
		}
		const float quads = mode == MODE_TRIANGLES ? MAX(2.0f, target_faces * 0.5f) : (float)target_faces;
		hewn::ops::RemeshOptions q;
		q.mode = keep_sharp ? hewn::ops::REMESH_SHARP : hewn::ops::REMESH_VOXEL;
		q.cell = std::sqrt(area / quads);
		q.sharpness = 1.0f;
		q.remove_disconnected = remove_disconnected;
		q.threshold = threshold;
		const hewn::Mesh src = r_mesh;
		if (!hewn::ops::remesh(r_mesh, q)) {
			return;
		}
		if (!keep_sharp) {
			hewn::ops::relax_tangential(r_mesh, 4);
		}
		if (mode == MODE_TRIANGLES) {
			std::vector<int> all;
			for (int f = 0; f < (int)r_mesh.faces.size(); f++) {
				all.push_back(f);
			}
			hewn::ops::triangulate_faces(r_mesh, all);
		}
		hewn::ops::transfer_attributes(r_mesh, src, false, false);
		for (hewn::Face &F : r_mesh.faces) {
			F.smooth = smooth_shading ? 1 : 0;
		}
		return;
	}
	hewn::ops::RemeshOptions o;
	o.mode = mode;
	o.voxel_size = voxel_size;
	o.adaptivity = adaptivity;
	o.octree_depth = octree_depth;
	o.scale = scale;
	o.sharpness = sharpness;
	o.remove_disconnected = remove_disconnected && mode != hewn::ops::REMESH_VOXEL;
	o.threshold = threshold;
	o.smooth_shading = smooth_shading;
	const hewn::Mesh src = r_mesh;
	if (hewn::ops::remesh(r_mesh, o)) {
		hewn::ops::transfer_attributes(r_mesh, src, false, false); // (the materials and texture settings)
	}
}

void HewnRemeshModifier::_validate_property(PropertyInfo &p_property) const {
	const String n = p_property.name;
	const bool voxel = mode == hewn::ops::REMESH_VOXEL;
	const bool target = mode == MODE_QUAD || mode == MODE_TRIANGLES;
	bool shown = true;
	if (n == "target_faces" || n == "keep_sharp") {
		shown = target;
	} else if (n == "voxel_size" || n == "adaptivity") {
		shown = voxel;
	} else if (n == "octree_depth" || n == "scale") {
		shown = !voxel && !target;
	} else if (n == "remove_disconnected") {
		shown = !voxel;
	} else if (n == "sharpness") {
		shown = mode == hewn::ops::REMESH_SHARP;
	} else if (n == "threshold") {
		shown = !voxel && remove_disconnected;
	}
	if (!shown) {
		p_property.usage = PROPERTY_USAGE_STORAGE;
	}
}

void HewnRemeshModifier::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_mode", "mode"), &HewnRemeshModifier::set_mode);
	ClassDB::bind_method(D_METHOD("get_mode"), &HewnRemeshModifier::get_mode);
	ClassDB::bind_method(D_METHOD("set_voxel_size", "size"), &HewnRemeshModifier::set_voxel_size);
	ClassDB::bind_method(D_METHOD("get_voxel_size"), &HewnRemeshModifier::get_voxel_size);
	ClassDB::bind_method(D_METHOD("set_adaptivity", "value"), &HewnRemeshModifier::set_adaptivity);
	ClassDB::bind_method(D_METHOD("get_adaptivity"), &HewnRemeshModifier::get_adaptivity);
	ClassDB::bind_method(D_METHOD("set_octree_depth", "depth"), &HewnRemeshModifier::set_octree_depth);
	ClassDB::bind_method(D_METHOD("get_octree_depth"), &HewnRemeshModifier::get_octree_depth);
	ClassDB::bind_method(D_METHOD("set_scale", "scale"), &HewnRemeshModifier::set_scale);
	ClassDB::bind_method(D_METHOD("get_scale"), &HewnRemeshModifier::get_scale);
	ClassDB::bind_method(D_METHOD("set_sharpness", "value"), &HewnRemeshModifier::set_sharpness);
	ClassDB::bind_method(D_METHOD("get_sharpness"), &HewnRemeshModifier::get_sharpness);
	ClassDB::bind_method(D_METHOD("set_remove_disconnected", "on"), &HewnRemeshModifier::set_remove_disconnected);
	ClassDB::bind_method(D_METHOD("get_remove_disconnected"), &HewnRemeshModifier::get_remove_disconnected);
	ClassDB::bind_method(D_METHOD("set_threshold", "value"), &HewnRemeshModifier::set_threshold);
	ClassDB::bind_method(D_METHOD("get_threshold"), &HewnRemeshModifier::get_threshold);
	ClassDB::bind_method(D_METHOD("set_smooth_shading", "on"), &HewnRemeshModifier::set_smooth_shading);
	ClassDB::bind_method(D_METHOD("get_smooth_shading"), &HewnRemeshModifier::get_smooth_shading);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "mode", PROPERTY_HINT_ENUM, "Blocks,Smooth,Sharp,Voxel,Quad,Triangles"), "set_mode", "get_mode");
	ClassDB::bind_method(D_METHOD("set_target_faces", "faces"), &HewnRemeshModifier::set_target_faces);
	ClassDB::bind_method(D_METHOD("get_target_faces"), &HewnRemeshModifier::get_target_faces);
	ClassDB::bind_method(D_METHOD("set_keep_sharp", "on"), &HewnRemeshModifier::set_keep_sharp);
	ClassDB::bind_method(D_METHOD("get_keep_sharp"), &HewnRemeshModifier::get_keep_sharp);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "target_faces", PROPERTY_HINT_RANGE, "4,1000000,1,or_greater"), "set_target_faces", "get_target_faces");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "keep_sharp"), "set_keep_sharp", "get_keep_sharp");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "voxel_size", PROPERTY_HINT_RANGE, "0.0001,10,0.001,or_greater,suffix:m"), "set_voxel_size", "get_voxel_size");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "adaptivity", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_adaptivity", "get_adaptivity");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "octree_depth", PROPERTY_HINT_RANGE, "1,10,1"), "set_octree_depth", "get_octree_depth");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "scale", PROPERTY_HINT_RANGE, "0.01,0.99,0.01"), "set_scale", "get_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sharpness", PROPERTY_HINT_RANGE, "0,10,0.01,or_greater"), "set_sharpness", "get_sharpness");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "remove_disconnected"), "set_remove_disconnected", "get_remove_disconnected");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "threshold", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_threshold", "get_threshold");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "smooth_shading"), "set_smooth_shading", "get_smooth_shading");
}

// ------------------------------------------------------------------ boolean

void HewnBooleanModifier::set_object(const NodePath &p_path) {
	object = p_path;
	emit_changed();
}

NodePath HewnBooleanModifier::get_object() const {
	return object;
}

void HewnBooleanModifier::set_operation(int p_op) {
	operation = CLAMP(p_op, 0, 2);
	emit_changed();
}

int HewnBooleanModifier::get_operation() const {
	return operation;
}

void HewnBooleanModifier::apply(hewn::Mesh &r_mesh, const HewnMesh3D *p_owner) const {
	HewnMesh3D *o = Object::cast_to<HewnMesh3D>(p_owner->resolve_path(object));
	if (o && o != p_owner) {
		p_owner->apply_boolean(r_mesh, o, operation);
	}
}

void HewnBooleanModifier::get_dependencies(const HewnMesh3D *p_owner, std::vector<Node *> &r_nodes) const {
	if (Node *o = p_owner->resolve_path(object)) {
		r_nodes.push_back(o);
	}
}

void HewnBooleanModifier::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_object", "path"), &HewnBooleanModifier::set_object);
	ClassDB::bind_method(D_METHOD("get_object"), &HewnBooleanModifier::get_object);
	ClassDB::bind_method(D_METHOD("set_operation", "op"), &HewnBooleanModifier::set_operation);
	ClassDB::bind_method(D_METHOD("get_operation"), &HewnBooleanModifier::get_operation);
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "object", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "HewnMesh3D"), "set_object", "get_object");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "operation", PROPERTY_HINT_ENUM, "Union,Difference,Intersect"), "set_operation", "get_operation");
}

// ------------------------------------------------------------------ array

#define HW_SET(m_type, m_name, m_expr, m_relist)        \
	void HewnArrayModifier::set_##m_name(m_type p_value) { \
		m_name = m_expr;                                 \
		if (m_relist) {                                  \
			notify_property_list_changed();              \
		}                                                \
		emit_changed();                                  \
	}
HW_SET(int, shape, CLAMP(p_value, 0, 2), true)
HW_SET(int, count, CLAMP(p_value, 1, 10000), false)
HW_SET(int, count_method, CLAMP(p_value, 0, 2), true)
HW_SET(int, offset_method, CLAMP(p_value, 0, 2), true)
HW_SET(Vector3, relative_offset, p_value, false)
HW_SET(Vector3, translation, p_value, false)
HW_SET(Vector3, rotation, p_value, false)
HW_SET(Vector3, scale, p_value, false)
HW_SET(int, central_axis, CLAMP(p_value, 0, 2), false)
HW_SET(float, radius, p_value, false)
HW_SET(bool, full_circle, p_value, true)
HW_SET(float, sweep_angle, p_value, false)
HW_SET(float, angular_distance, MAX(0.01f, p_value), false)
HW_SET(NodePath, path, p_value, false)
HW_SET(float, distance, MAX(0.001f, p_value), false)
HW_SET(bool, per_curve, p_value, false)
HW_SET(bool, world_uv, p_value, false)
HW_SET(NodePath, start_cap, p_value, false)
HW_SET(NodePath, end_cap, p_value, false)
HW_SET(bool, realize_instances, p_value, false)
HW_SET(bool, align_rotation, p_value, true)
HW_SET(int, forward_axis, CLAMP(p_value, 0, 5), false)
HW_SET(int, up_axis, CLAMP(p_value, 0, 2), false)
HW_SET(Vector3, random_offset, p_value, false)
HW_SET(Vector3, random_rotation, p_value, false)
HW_SET(float, random_scale, MAX(0.0f, p_value), false)
HW_SET(bool, random_scale_uniform, p_value, false)
HW_SET(bool, random_exclude_first, p_value, false)
HW_SET(int, seed, p_value, false)
HW_SET(bool, merge, p_value, true)
HW_SET(float, merge_distance, MAX(0.0f, p_value), false)
#undef HW_SET

namespace {

// Basis with the chosen forward axis along f and the up axis as close to u as possible.
Basis aligned_basis(Vector3 f, Vector3 u, int p_forward, int p_up) {
	if (f.length() < 1e-9f) {
		return Basis();
	}
	f.normalize();
	u -= f * u.dot(f);
	if (u.length() < 1e-6f) {
		u = std::fabs(f.y) < 0.9f ? Vector3(0, 1, 0) : Vector3(1, 0, 0);
		u -= f * u.dot(f);
	}
	u.normalize();
	const int fa = p_forward % 3;
	const float fs = p_forward >= 3 ? -1.0f : 1.0f;
	int ua = p_up % 3;
	if (ua == fa) {
		ua = (fa + 1) % 3;
	}
	const int ra = 3 - fa - ua;
	Vector3 cols[3];
	cols[fa] = f * fs;
	cols[ua] = u;
	cols[ra] = cols[(ra + 1) % 3].cross(cols[(ra + 2) % 3]); // right-handed
	Basis b;
	for (int i = 0; i < 3; i++) {
		b.set_column(i, cols[i]);
	}
	return b;
}

Basis euler_deg(const Vector3 &p_deg) {
	return Basis::from_euler(p_deg * ((float)Math::PI / 180.0f));
}

} // namespace

std::vector<Transform3D> HewnArrayModifier::_copies(const hewn::Mesh &p_base, const HewnMesh3D *p_owner) const {
	std::vector<Transform3D> out;
	if (shape == SHAPE_LINE) {
		int n = count;
		if (count_method == COUNT_FIT_CURVE && offset_method != OFFSET_ENDPOINT) {
			// as many as fill the curve's length (each copy one step farther)
			float L = 0.0f;
			Path3D *p = Object::cast_to<Path3D>(p_owner->resolve_path(path));
			if (HewnCurve3D *hc = Object::cast_to<HewnCurve3D>(p)) {
				for (int s = 0; s < hc->get_spline_count(); s++) {
					std::vector<hewn::curves::Sample> smp;
					hewn::curves::sample(hc->get_splines_const()[s], 16, smp);
					L = MAX(L, hewn::curves::length(smp, hc->get_splines_const()[s].cyclic));
				}
			} else if (p && p->get_curve().is_valid()) {
				L = p->get_curve()->get_baked_length();
			}
			Vector3 step = translation;
			if (offset_method == OFFSET_RELATIVE) {
				AABB box;
				for (size_t i = 0; i < p_base.pos.size(); i++) {
					box = i == 0 ? AABB(p_base.pos[0], Vector3()) : box.expand(p_base.pos[i]);
				}
				step = relative_offset * box.size;
			}
			n = step.length() > 1e-6f ? MAX(1, (int)std::floor(L / step.length() + 1e-4f)) : 1;
			n = MIN(n, 10000);
		}
		if (offset_method == OFFSET_ENDPOINT) {
			for (int i = 0; i < n; i++) {
				const float t = n > 1 ? (float)i / (float)(n - 1) : 0.0f;
				const Basis b = euler_deg(rotation * t) * Basis::from_scale(Vector3(1, 1, 1).lerp(scale, t));
				out.push_back(Transform3D(b, translation * t));
			}
		} else {
			Vector3 step = translation;
			if (offset_method == OFFSET_RELATIVE) {
				AABB box;
				for (size_t i = 0; i < p_base.pos.size(); i++) {
					if (i == 0) {
						box = AABB(p_base.pos[0], Vector3());
					} else {
						box.expand_to(p_base.pos[i]);
					}
				}
				step = relative_offset * box.size;
			}
			const Transform3D T(euler_deg(rotation) * Basis::from_scale(scale), step);
			Transform3D acc;
			for (int i = 0; i < n; i++) {
				out.push_back(acc);
				acc = acc * T; // each copy follows the previous one (rotation makes a spiral)
			}
		}
	} else if (shape == SHAPE_CIRCLE) {
		const float full = (float)Math::TAU;
		const float sweep = full_circle ? full : sweep_angle * (float)Math::PI / 180.0f;
		int n = count;
		float step;
		if (count_method == COUNT_DISTANCE) {
			step = angular_distance * (float)Math::PI / 180.0f;
			n = MAX(1, (int)std::floor(std::fabs(sweep) / step + (full_circle ? 0.0f : 1.0f) + 1e-4f));
			if (sweep < 0.0f) {
				step = -step;
			}
		} else {
			step = full_circle ? full / (float)n : (n > 1 ? sweep / (float)(n - 1) : 0.0f);
		}
		Vector3 axis, U, V;
		axis[central_axis] = 1.0f;
		U[(central_axis + 1) % 3] = 1.0f;
		V = axis.cross(U);
		for (int i = 0; i < n; i++) {
			const float a = step * (float)i;
			const Vector3 radial = U * std::cos(a) + V * std::sin(a);
			const Vector3 tangent = axis.cross(radial);
			const Basis b = align_rotation ? aligned_basis(tangent, axis, forward_axis, up_axis) : Basis();
			out.push_back(Transform3D(b, radial * radius)); // around the object's origin
		}
	} else if (HewnCurve3D *hc = Object::cast_to<HewnCurve3D>(p_owner->resolve_path(path)); hc && hc->is_inside_tree() && p_owner->is_inside_tree() && hc->get_spline_count() > 0) {
		// a Hewn curve: along each of its splines (the count for each, or shared by their lengths)
		const Transform3D rel = p_owner->get_global_transform().affine_inverse() * hc->get_global_transform();
		struct Run {
			std::vector<hewn::curves::Sample> smp;
			std::vector<Vector3> T, N;
			std::vector<float> acc;
			float L = 0.0f;
			bool cyc = false;
		};
		std::vector<Run> runs;
		float total = 0.0f;
		for (int s = 0; s < hc->get_spline_count(); s++) {
			Run r;
			hewn::curves::sample(hc->get_splines_const()[s], 16, r.smp);
			if (r.smp.size() < 2) {
				continue;
			}
			r.cyc = hc->get_splines_const()[s].cyclic && r.smp.size() > 2;
			hewn::curves::frames(r.smp, r.cyc, hc->get_is_2d(), r.T, r.N);
			r.acc.assign(r.smp.size() + 1, 0.0f);
			for (size_t i = 1; i <= r.smp.size(); i++) {
				const size_t j = i % r.smp.size();
				r.acc[i] = r.acc[i - 1] + (i < r.smp.size() || r.cyc ? r.smp[j].p.distance_to(r.smp[i - 1].p) : 0.0f);
			}
			r.L = r.cyc ? r.acc.back() : r.acc[r.smp.size() - 1];
			total += r.L;
			runs.push_back(r);
		}
		for (const Run &r : runs) {
			if (r.L <= 1e-6f) {
				continue;
			}
			int n = count;
			float step;
			if (count_method == COUNT_DISTANCE) {
				step = MAX(distance, 1e-3f);
				n = (int)MIN(std::floor(r.L / step + 1e-4f), 10000.0f) + (r.cyc ? 0 : 1);
			} else {
				if (!per_curve && total > 1e-6f) {
					n = MAX(1, (int)std::round((float)count * r.L / total));
				}
				step = r.cyc ? r.L / (float)MAX(1, n) : (n > 1 ? r.L / (float)(n - 1) : 0.0f);
			}
			n = MIN(n, 10000);
			size_t k = 0; // (the piece of the samples: the copies go along, so it only moves on)
			for (int i = 0; i < n; i++) {
				const float o = MIN(r.L, step * (float)i);
				while (k + 1 < r.acc.size() - 1 && r.acc[k + 1] < o) {
					k++;
				}
				const size_t k2 = (k + 1) % r.smp.size();
				const float span = r.acc[k + 1] - r.acc[k];
				const float t = span > 1e-9f ? CLAMP((o - r.acc[k]) / span, 0.0f, 1.0f) : 0.0f;
				const Vector3 pt = r.smp[k].p.lerp(r.smp[k2].p, t);
				const Vector3 tg = r.T[k].lerp(r.T[k2], t);
				const Vector3 up = r.N[k].lerp(r.N[k2], t);
				Basis b;
				if (align_rotation) {
					b = aligned_basis(rel.basis.xform(tg), rel.basis.xform(up), forward_axis, up_axis);
				}
				out.push_back(Transform3D(b, rel.xform(pt)));
			}
		}
		if (out.empty()) {
			out.push_back(Transform3D());
		}
	} else {
		Path3D *p = Object::cast_to<Path3D>(p_owner->resolve_path(path));
		if (!p || p->get_curve().is_null() || !p->is_inside_tree() || !p_owner->is_inside_tree()) {
			out.push_back(Transform3D());
			return out;
		}
		Ref<Curve3D> c = p->get_curve();
		const float L = c->get_baked_length();
		if (L <= 0.0f) {
			out.push_back(Transform3D());
			return out;
		}
		const Transform3D rel = p_owner->get_global_transform().affine_inverse() * p->get_global_transform();
		int n = count;
		float step;
		if (count_method == COUNT_DISTANCE) {
			step = MAX(distance, 1e-3f);
			n = (int)MIN(std::floor(L / step + 1e-4f), 10000.0f) + 1;
		} else {
			step = n > 1 ? L / (float)(n - 1) : 0.0f;
		}
		n = MIN(n, 10000);
		const float eps = MIN(0.01f, L * 0.001f);
		for (int i = 0; i < n; i++) {
			const float o = MIN(L, step * (float)i);
			const Vector3 pt = c->sample_baked(o, true);
			const Vector3 tangent = c->sample_baked(MIN(L, o + eps), true) - c->sample_baked(MAX(0.0f, o - eps), true);
			const Vector3 up = c->is_up_vector_enabled() ? c->sample_baked_up_vector(o, true) : Vector3(0, 1, 0);
			Basis b;
			if (align_rotation) {
				b = aligned_basis(rel.basis.xform(tangent), rel.basis.xform(up), forward_axis, up_axis);
			}
			out.push_back(Transform3D(b, rel.xform(pt)));
		}
	}
	// randomize (each copy around its own origin; the offset in the object's space)
	if (random_offset != Vector3() || random_rotation != Vector3() || random_scale > 0.0f) {
		for (size_t i = 0; i < out.size(); i++) {
			if (i == 0 && random_exclude_first) {
				continue;
			}
			std::mt19937 rng((uint32_t)(seed * 7919 + (int)i * 104729 + 17));
			std::uniform_real_distribution<float> u(-1.0f, 1.0f);
			const Vector3 ro(u(rng) * random_offset.x, u(rng) * random_offset.y, u(rng) * random_offset.z);
			const Vector3 rr(u(rng) * random_rotation.x, u(rng) * random_rotation.y, u(rng) * random_rotation.z);
			Vector3 rs;
			if (random_scale_uniform) {
				const float s = MAX(0.001f, 1.0f + u(rng) * random_scale);
				rs = Vector3(s, s, s);
			} else {
				rs = Vector3(MAX(0.001f, 1.0f + u(rng) * random_scale), MAX(0.001f, 1.0f + u(rng) * random_scale), MAX(0.001f, 1.0f + u(rng) * random_scale));
			}
			out[i] = Transform3D(Basis(), ro) * out[i] * Transform3D(euler_deg(rr) * Basis::from_scale(rs), Vector3());
		}
	}
	return out;
}

// The UVs as they are now kept on the faces: what the modifier does next moves them with the geometry.
static void freeze_uvs(hewn::Mesh &r_mesh, const HewnMesh3D *p_owner) {
	std::vector<std::vector<Vector2>> uvs;
	hewn::compute_uvs(r_mesh, p_owner->uv_transform(), uvs);
	for (int f = 0; f < (int)r_mesh.faces.size() && f < (int)uvs.size(); f++) {
		hewn::Face &F = r_mesh.faces[f];
		F.uv = uvs[f];
		F.manual_uv = true;
		F.uv_group = 0;
	}
}

void HewnArrayModifier::apply(hewn::Mesh &r_mesh, const HewnMesh3D *p_owner) const {
	if (shape == SHAPE_CURVE && !world_uv) {
		freeze_uvs(r_mesh, p_owner);
	}
	const hewn::Mesh base = r_mesh;
	const std::vector<Transform3D> copies = _copies(base, p_owner);
	if (copies.size() == 1 && copies[0] == Transform3D()) {
		return;
	}
	r_mesh.clear();
	for (const Transform3D &t : copies) {
		hewn::ops::append(r_mesh, base, t, 0);
	}
	// the caps: another mesh's geometry before the first copy and after the last (a line: one step farther)
	Vector3 step;
	if (shape == SHAPE_LINE && copies.size() >= 2) {
		step = copies[1].origin - copies[0].origin;
	}
	for (int k = 0; k < 2; k++) {
		const NodePath &cp = k == 0 ? start_cap : end_cap;
		const HewnMesh3D *cap = cp.is_empty() ? nullptr : Object::cast_to<HewnMesh3D>(p_owner->resolve_path(cp));
		if (!cap || cap == p_owner || copies.empty()) {
			continue;
		}
		Transform3D at = k == 0 ? copies.front() : copies.back();
		if (shape == SHAPE_LINE) {
			at.origin += k == 0 ? -step : step;
		}
		hewn::ops::append(r_mesh, cap->get_data(), at, 0);
	}
	if (merge) {
		hewn::weld_by_distance(r_mesh, MAX(1e-6f, merge_distance));
	}
}

void HewnArrayModifier::get_dependencies(const HewnMesh3D *p_owner, std::vector<Node *> &r_nodes) const {
	if (shape == SHAPE_CURVE || count_method == COUNT_FIT_CURVE) {
		if (Node *p = p_owner->resolve_path(path)) {
			r_nodes.push_back(p);
		}
	}
	for (const NodePath &cp : { start_cap, end_cap }) {
		if (Node *c = cp.is_empty() ? nullptr : p_owner->resolve_path(cp)) {
			r_nodes.push_back(c);
		}
	}
}

// ------------------------------------------------------------------ curve

void HewnCurveModifier::set_curve(const NodePath &p_v) {
	curve = p_v;
	emit_changed();
}

void HewnCurveModifier::set_world_uv(bool p_v) {
	world_uv = p_v;
	emit_changed();
}

void HewnCurveModifier::set_deform_axis(int p_v) {
	deform_axis = CLAMP(p_v, 0, 5);
	emit_changed();
}

void HewnCurveModifier::apply(hewn::Mesh &r_mesh, const HewnMesh3D *p_owner) const {
	HewnCurve3D *hc = Object::cast_to<HewnCurve3D>(p_owner->resolve_path(curve));
	if (!hc || !hc->is_inside_tree() || !p_owner->is_inside_tree() || hc->get_spline_count() == 0) {
		return;
	}
	const hewn::curves::Spline &s = hc->get_splines_const()[0];
	std::vector<hewn::curves::Sample> smp;
	hewn::curves::sample(s, MAX(8, hc->get_resolution()), smp);
	if (smp.size() < 2) {
		return;
	}
	if (!world_uv) {
		freeze_uvs(r_mesh, p_owner);
	}
	const bool cyc = s.cyclic && smp.size() > 2;
	std::vector<Vector3> T, N;
	hewn::curves::frames(smp, cyc, hc->get_is_2d(), T, N);
	std::vector<float> acc(smp.size(), 0.0f);
	for (size_t i = 1; i < smp.size(); i++) {
		acc[i] = acc[i - 1] + smp[i].p.distance_to(smp[i - 1].p);
	}
	const float L = acc.back() + (cyc ? smp.back().p.distance_to(smp.front().p) : 0.0f);
	// (the mesh in the curve's space, back after)
	const Transform3D to_curve = hc->get_global_transform().affine_inverse() * p_owner->get_global_transform();
	const Transform3D back = to_curve.affine_inverse();
	const int a = deform_axis % 3;
	const float sign = deform_axis >= 3 ? -1.0f : 1.0f;
	const int u = (a + 1) % 3, w = (a + 2) % 3;
	for (Vector3 &v : r_mesh.pos) {
		const Vector3 p = to_curve.xform(v);
		float along = p[a] * sign;
		Vector3 c, t, n;
		float radius = 1.0f;
		if (cyc && L > 1e-6f) {
			along = std::fmod(std::fmod(along, L) + L, L);
		}
		if (along <= 0.0f || (!cyc && along >= acc.back())) {
			// (past the ends: straight on along the end's direction)
			const size_t e = along <= 0.0f ? 0 : smp.size() - 1;
			t = T[e];
			n = N[e];
			radius = smp[e].radius;
			c = smp[e].p + t * (along <= 0.0f ? along : along - acc.back());
		} else {
			size_t k = 0;
			while (k + 1 < smp.size() && acc[k + 1] < along) {
				k++;
			}
			const size_t k2 = (k + 1) % smp.size();
			const float span = (k + 1 < smp.size() ? acc[k + 1] : L) - acc[k];
			const float f = span > 1e-9f ? CLAMP((along - acc[k]) / span, 0.0f, 1.0f) : 0.0f;
			c = smp[k].p.lerp(smp[k2].p, f);
			t = T[k].lerp(T[k2], f).normalized();
			n = N[k].lerp(N[k2], f).normalized();
			radius = smp[k].radius + (smp[k2].radius - smp[k].radius) * f;
		}
		// the two other axes: u along the normal side, w along the binormal (the order kept right-handed)
		const Vector3 b = t.cross(n).normalized();
		const Vector3 q = c + (n * p[u] + b * p[w] * sign) * radius;
		v = back.xform(q);
	}
}

void HewnCurveModifier::get_dependencies(const HewnMesh3D *p_owner, std::vector<Node *> &r_nodes) const {
	if (Node *c = p_owner->resolve_path(curve)) {
		r_nodes.push_back(c);
	}
}

void HewnCurveModifier::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_curve", "path"), &HewnCurveModifier::set_curve);
	ClassDB::bind_method(D_METHOD("get_curve"), &HewnCurveModifier::get_curve);
	ClassDB::bind_method(D_METHOD("set_deform_axis", "axis"), &HewnCurveModifier::set_deform_axis);
	ClassDB::bind_method(D_METHOD("get_deform_axis"), &HewnCurveModifier::get_deform_axis);
	ClassDB::bind_method(D_METHOD("set_world_uv", "on"), &HewnCurveModifier::set_world_uv);
	ClassDB::bind_method(D_METHOD("get_world_uv"), &HewnCurveModifier::get_world_uv);
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "curve", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "HewnCurve3D"), "set_curve", "get_curve");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "deform_axis", PROPERTY_HINT_ENUM, "X,Y,Z,-X,-Y,-Z"), "set_deform_axis", "get_deform_axis");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "world_uv"), "set_world_uv", "get_world_uv");
}

void HewnArrayModifier::_validate_property(PropertyInfo &p_property) const {
	const String n = p_property.name;
	bool show = true;
	if (n == "offset_method" || n == "relative_offset" || n == "translation" || n == "rotation" || n == "scale") {
		show = shape == SHAPE_LINE;
		if (n == "relative_offset") {
			show = show && offset_method == OFFSET_RELATIVE;
		} else if (n == "translation") {
			show = show && offset_method != OFFSET_RELATIVE;
		}
	} else if (n == "central_axis" || n == "radius" || n == "full_circle") {
		show = shape == SHAPE_CIRCLE;
	} else if (n == "sweep_angle") {
		show = shape == SHAPE_CIRCLE && !full_circle;
	} else if (n == "angular_distance") {
		show = shape == SHAPE_CIRCLE && count_method == COUNT_DISTANCE;
	} else if (n == "path") {
		show = shape == SHAPE_CURVE || (shape == SHAPE_LINE && count_method == COUNT_FIT_CURVE);
	} else if (n == "distance") {
		show = shape == SHAPE_CURVE && count_method == COUNT_DISTANCE;
	} else if (n == "world_uv") {
		show = shape == SHAPE_CURVE;
	} else if (n == "per_curve") {
		show = shape == SHAPE_CURVE && count_method == COUNT_COUNT;
	} else if (n == "count_method") {
		show = true;
	} else if (n == "count") {
		show = count_method == COUNT_COUNT;
	} else if (n == "align_rotation") {
		show = shape != SHAPE_LINE;
	} else if (n == "forward_axis" || n == "up_axis") {
		show = shape != SHAPE_LINE && align_rotation;
	} else if (n == "merge_distance") {
		show = merge;
	}
	if (!show) {
		p_property.usage = PROPERTY_USAGE_NO_EDITOR;
	}
}

void HewnArrayModifier::_bind_methods() {
#define HW_BIND(m_name)                                                                       \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &HewnArrayModifier::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &HewnArrayModifier::get_##m_name);
	HW_BIND(shape)
	HW_BIND(count)
	HW_BIND(count_method)
	HW_BIND(offset_method)
	HW_BIND(relative_offset)
	HW_BIND(translation)
	HW_BIND(rotation)
	HW_BIND(scale)
	HW_BIND(central_axis)
	HW_BIND(radius)
	HW_BIND(full_circle)
	HW_BIND(sweep_angle)
	HW_BIND(angular_distance)
	// Resource owns get_path/set_path. Keep the serialized property named path.
	ClassDB::bind_method(D_METHOD("set_curve_path", "value"), &HewnArrayModifier::set_path);
	ClassDB::bind_method(D_METHOD("get_curve_path"), &HewnArrayModifier::get_path);
	HW_BIND(distance)
	HW_BIND(per_curve)
	HW_BIND(world_uv)
	HW_BIND(start_cap)
	HW_BIND(end_cap)
	HW_BIND(realize_instances)
	HW_BIND(align_rotation)
	HW_BIND(forward_axis)
	HW_BIND(up_axis)
	HW_BIND(random_offset)
	HW_BIND(random_rotation)
	HW_BIND(random_scale)
	HW_BIND(random_scale_uniform)
	HW_BIND(random_exclude_first)
	HW_BIND(seed)
	HW_BIND(merge)
	HW_BIND(merge_distance)
#undef HW_BIND
	ADD_PROPERTY(PropertyInfo(Variant::INT, "shape", PROPERTY_HINT_ENUM, "Line,Circle,Curve"), "set_shape", "get_shape");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "count_method", PROPERTY_HINT_ENUM, "Count,Distance,Fit Curve Length"), "set_count_method", "get_count_method");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "count", PROPERTY_HINT_RANGE, "1,1000,1,or_greater"), "set_count", "get_count");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "offset_method", PROPERTY_HINT_ENUM, "Relative,Constant,Endpoint"), "set_offset_method", "get_offset_method");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "relative_offset"), "set_relative_offset", "get_relative_offset");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "translation", PROPERTY_HINT_NONE, "suffix:m"), "set_translation", "get_translation");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "rotation", PROPERTY_HINT_NONE, "suffix:" + String::chr(0x00B0)), "set_rotation", "get_rotation");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "scale", PROPERTY_HINT_LINK), "set_scale", "get_scale");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "central_axis", PROPERTY_HINT_ENUM, "X,Y,Z"), "set_central_axis", "get_central_axis");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "radius", PROPERTY_HINT_RANGE, "0,100,0.001,or_greater,suffix:m"), "set_radius", "get_radius");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "full_circle"), "set_full_circle", "get_full_circle");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sweep_angle", PROPERTY_HINT_RANGE, "-360,360,0.1,degrees"), "set_sweep_angle", "get_sweep_angle");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "angular_distance", PROPERTY_HINT_RANGE, "0.1,360,0.1,degrees"), "set_angular_distance", "get_angular_distance");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Path3D"), "set_curve_path", "get_curve_path");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "distance", PROPERTY_HINT_RANGE, "0.001,100,0.001,or_greater,suffix:m"), "set_distance", "get_distance");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "per_curve"), "set_per_curve", "get_per_curve");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "world_uv"), "set_world_uv", "get_world_uv");
	ADD_GROUP("Caps", "");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "start_cap", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "HewnMesh3D"), "set_start_cap", "get_start_cap");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "end_cap", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "HewnMesh3D"), "set_end_cap", "get_end_cap");
	ADD_GROUP("", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "realize_instances"), "set_realize_instances", "get_realize_instances");
	ADD_GROUP("Align Rotation", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "align_rotation"), "set_align_rotation", "get_align_rotation");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "forward_axis", PROPERTY_HINT_ENUM, "X,Y,Z,-X,-Y,-Z"), "set_forward_axis", "get_forward_axis");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "up_axis", PROPERTY_HINT_ENUM, "X,Y,Z"), "set_up_axis", "get_up_axis");
	ADD_GROUP("Randomize", "random_");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "random_offset", PROPERTY_HINT_NONE, "suffix:m"), "set_random_offset", "get_random_offset");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "random_rotation", PROPERTY_HINT_NONE, "suffix:" + String::chr(0x00B0)), "set_random_rotation", "get_random_rotation");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "random_scale", PROPERTY_HINT_RANGE, "0,1,0.01,or_greater"), "set_random_scale", "get_random_scale");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "random_scale_uniform"), "set_random_scale_uniform", "get_random_scale_uniform");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "random_exclude_first"), "set_random_exclude_first", "get_random_exclude_first");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "random_seed"), "set_seed", "get_seed"); // ("Seed" in the Randomize group)
	ADD_PROPERTY(PropertyInfo(Variant::INT, "seed", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_seed", "get_seed"); // (older scenes)
	ADD_GROUP("Merge", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "merge"), "set_merge", "get_merge");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "merge_distance", PROPERTY_HINT_RANGE, "0,1,0.0001,or_greater"), "set_merge_distance", "get_merge_distance");
}
