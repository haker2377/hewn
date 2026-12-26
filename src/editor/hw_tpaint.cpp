// Texture Paint: a material texture or a shader's 2D sampler. Each texel under the brush is found from
// the surface brought to the screen, inside the brush (a round falloff or a stamp picture, turned, scattered), not
// behind the mesh itself; a stencil picture over the view gives the colors. The pen's pressure, tilt and speed
// change the size and the strength. A stroke is one undo step (the 64x64 tiles it changed); the files are written
// when the scene is saved and when the mode is left.
#include "hw_editor.h"
#include "hw_layers.h"
#include "hw_normal_brush.h"
#include "hw_generated_files.h"
#include "hw_picture_file.h"
#include "hw_paint_undo.h"
#include "hw_textures.h"
#include "hw_bvh.h"
#include <godot_cpp/classes/geometry3d.hpp>
#include "../hw_undo_state.h"
#include "hw_editor_util.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/curve.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/editor_file_system.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/editor_inspector.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_selection.hpp>
#include <godot_cpp/classes/editor_toaster.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <algorithm>
#include <cmath>
#include <map>

using namespace godot;
using namespace hw_editor;

namespace {

const int TILE = 64;

void toast(const String &p_text, bool p_warn = false) {
	if (EditorToaster *t = EditorInterface::get_singleton()->get_editor_toaster()) {
		t->push_toast(p_text, p_warn ? EditorToaster::SEVERITY_WARNING : EditorToaster::SEVERITY_INFO);
	}
}

float falloff_of(int p_type, const Ref<Curve> &p_curve, float d) {
	if (d >= 1.0f) {
		return 0.0f;
	}
	const float k = 1.0f - d;
	switch (p_type) {
		case 1:
			return std::sqrt(MAX(0.0f, 1.0f - d * d));
		case 2:
			return std::sqrt(k);
		case 3:
			return k * k;
		case 4:
			return k;
		case 5:
			return 1.0f;
		case 6:
			return HewnEditorPlugin::custom_falloff(p_curve, d);
		default:
			return k * k * (3.0f - 2.0f * k);
	}
}

uint32_t hash32(uint32_t x) {
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

float rnd(uint32_t &r_seed) {
	r_seed = hash32(r_seed + 0x9e3779b9u);
	return (float)(r_seed & 0xffffff) / (float)0xffffff; // 0..1
}

// A picture's RGBA8 pixels (decompressed, without mipmaps).
bool image_pixels(const Ref<Image> &p_img, std::vector<uint8_t> &r_px, int &r_w, int &r_h) {
	if (p_img.is_null() || p_img->is_empty()) {
		return false;
	}
	Ref<Image> img = p_img->duplicate();
	if (img->is_compressed() && img->decompress() != OK) {
		return false;
	}
	if (img->has_mipmaps()) {
		img->clear_mipmaps();
	}
	if (img->get_format() != Image::FORMAT_RGBA8) {
		img->convert(Image::FORMAT_RGBA8);
	}
	r_w = img->get_width();
	r_h = img->get_height();
	const PackedByteArray d = img->get_data();
	r_px.assign(d.ptr(), d.ptr() + d.size());
	return (int)r_px.size() == r_w * r_h * 4;
}

Ref<Image> make_image(const std::vector<uint8_t> &p_px, int p_w, int p_h) {
	PackedByteArray d;
	d.resize((int64_t)p_px.size());
	memcpy(d.ptrw(), p_px.data(), p_px.size());
	return Image::create_from_data(p_w, p_h, false, Image::FORMAT_RGBA8, d);
}

// A bilinear sample of RGBA8 pixels at (u, v) in 0..1 (outside: nothing).
Color sample(const std::vector<uint8_t> &p_px, int p_w, int p_h, float u, float v) {
	if (p_w <= 0 || p_h <= 0 || u < 0.0f || v < 0.0f || u > 1.0f || v > 1.0f) {
		return Color(0, 0, 0, 0);
	}
	const float x = u * p_w - 0.5f, y = v * p_h - 0.5f;
	const int x0 = (int)std::floor(x), y0 = (int)std::floor(y);
	const float fx = x - x0, fy = y - y0;
	auto at = [&](int xx, int yy) {
		xx = CLAMP(xx, 0, p_w - 1);
		yy = CLAMP(yy, 0, p_h - 1);
		const uint8_t *p = &p_px[((size_t)yy * p_w + xx) * 4];
		return Color(p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, p[3] / 255.0f);
	};
	return at(x0, y0).lerp(at(x0 + 1, y0), fx).lerp(at(x0, y0 + 1).lerp(at(x0 + 1, y0 + 1), fx), fy);
}

bool triangle_surface(const Ref<Mesh> &p_mesh, int p_surface) {
	Ref<ArrayMesh> array_mesh = p_mesh;
	return array_mesh.is_null() || array_mesh->surface_get_primitive_type(p_surface) == Mesh::PRIMITIVE_TRIANGLES;
}

// A material changed in place: one in the scene, or a material file of its own (not one an imported model holds).
bool editable_material(const Ref<Material> &p_mat) {
	const String p = p_mat->get_path();
	if (p.is_empty()) {
		return true;
	}
	if (p.contains("::")) {
		const String owner = p.get_slice("::", 0).get_extension().to_lower();
		return owner == "tscn" || owner == "scn" || owner == "tres" || owner == "res";
	}
	const String e = p.get_extension().to_lower();
	return e == "tres" || e == "res" || e == "material";
}

// Is this material on any other node of the scene than p_self?
bool material_shared(const Ref<Material> &p_mat, Node *p_self) {
	Node *root = EditorInterface::get_singleton()->get_edited_scene_root();
	if (!root) {
		return false;
	}
	if (!p_mat->get_path().is_empty() && !p_mat->get_path().contains("::")) {
		return true; // (a file of its own: other scenes may use it)
	}
	std::vector<Node *> stack = { root };
	while (!stack.empty()) {
		Node *x = stack.back();
		stack.pop_back();
		for (int i = 0; i < x->get_child_count(); i++) {
			stack.push_back(x->get_child(i));
		}
		MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(x);
		if (!mi || mi == p_self || mi->get_mesh().is_null()) {
			continue;
		}
		for (int s = 0; s < mi->get_mesh()->get_surface_count(); s++) {
			if (mi->get_active_material(s) == p_mat) {
				return true;
			}
		}
	}
	return false;
}

// A new picture's file: next to the scene, named after the node and what it holds.
String new_picture_path(Node *p_node, const String &p_what, int format) {
	Node *root = EditorInterface::get_singleton()->get_edited_scene_root();
	String dir = root && !root->get_scene_file_path().is_empty() ? root->get_scene_file_path().get_base_dir() : String("res://");
	if (!dir.ends_with("/")) {
		dir += "/";
	}
	const String base = String(p_node->get_name()).to_snake_case().validate_filename() + "_" + p_what;
	return unused_path(dir + base + picture_extension(format));
}

// Source pixels keep the exact source colors even when the imported texture uses lossy compression.
bool read_picture(HwPaintTexture &t) {
	if (writable_picture(t.path) && FileAccess::file_exists(t.path)) {
		const String path = ProjectSettings::get_singleton()->globalize_path(t.path);
		if (image_pixels(Image::load_from_file(path), t.px, t.w, t.h)) {
			return true;
		}
	}
	return t.texture.is_valid() && image_pixels(t.texture->get_image(), t.px, t.w, t.h);
}

// A new picture written and imported: its texture (null when that failed).
Ref<Texture2D> new_picture(const Ref<Image> &p_img, const String &p_path) {
	if (!save_picture(p_img, p_path)) {
		return Ref<Texture2D>();
	}
	EditorFileSystem *fs = EditorInterface::get_singleton()->get_resource_filesystem();
	fs->update_file(p_path);
	PackedStringArray files;
	files.push_back(p_path);
	fs->reimport_files(files);
	return ResourceLoader::get_singleton()->load(p_path, "Texture2D", ResourceLoader::CACHE_MODE_REPLACE);
}

// The property name, not the translated label or menu position, identifies the destination.
struct PaintSlot {
	const char *prop;
	const char *title;
	const char *feature = "";
};
constexpr PaintSlot slots[] = {
	{"albedo_texture", "Albedo"},
	{"detail_albedo", "Detail Layer", "detail_enabled"},
	{"detail_normal", "Detail Normal", "detail_enabled"},
	{"detail_mask", "Detail Mask", "detail_enabled"},
	{"metallic_texture", "Metallic"},
	{"roughness_texture", "Roughness"},
	{"orm_texture", "ORM"},
	{"normal_texture", "Normal Map", "normal_enabled"},
	{"bent_normal_texture", "Bent Normal", "bent_normal_enabled"},
	{"emission_texture", "Emission", "emission_enabled"},
	{"ao_texture", "Ambient Occlusion", "ao_enabled"},
	{"heightmap_texture", "Height Map", "heightmap_enabled"},
	{"rim_texture", "Rim", "rim_enabled"},
	{"clearcoat_texture", "Clearcoat", "clearcoat_enabled"},
	{"anisotropy_flowmap", "Anisotropy", "anisotropy_enabled"},
	{"subsurf_scatter_texture", "Subsurface Scattering", "subsurf_scatter_enabled"},
	{"subsurf_scatter_transmittance_texture", "Transmittance", "subsurf_scatter_transmittance_enabled"},
	{"backlight_texture", "Backlight", "backlight_enabled"},
	{"refraction_texture", "Refraction", "refraction_enabled"},
};

bool slot_supported(const String &prop, bool standard, bool orm) {
	if (prop == "orm_texture") {
		return orm;
	}
	if (prop == "ao_texture" || prop == "metallic_texture" || prop == "roughness_texture") {
		return standard;
	}
	return standard || orm;
}

PackedStringArray shader_slots(const Ref<ShaderMaterial> &sm) {
	PackedStringArray result;
	if (sm.is_valid() && sm->get_shader().is_valid()) {
		const Array uniforms = sm->get_shader()->get_shader_uniform_list();
		for (int i = 0; i < uniforms.size(); ++i) {
			const Dictionary u = uniforms[i];
			if ((int)u.get("type", 0) == Variant::OBJECT && String(u.get("hint_string", "")) == "Texture2D") {
				result.push_back(String("shader_parameter/") + String(u["name"]));
			}
		}
	}
	return result;
}

bool accepts_slot(const Ref<Material> &mat, const String &prop) {
	if (prop.begins_with("shader_parameter/")) {
		return shader_slots(mat).has(prop);
	}
	const bool orm = mat.is_valid() && mat->is_class("ORMMaterial3D");
	return !prop.is_empty() && slot_supported(prop, mat.is_null() || (!orm && Ref<BaseMaterial3D>(mat).is_valid()), orm);
}

bool detail_uv(const String &prop) {
	return prop == "detail_albedo" || prop == "detail_normal";
}

bool second_uv(const Ref<BaseMaterial3D> &bm, const String &prop, int choice) {
	if (detail_uv(prop)) {
		return choice == 2 ? bm.is_valid() && bm->get_detail_uv() == BaseMaterial3D::DETAIL_UV_2 : choice == 1;
	}
	if (bm.is_valid()) {
		return (prop == "ao_texture" && bm->get_flag(BaseMaterial3D::FLAG_AO_ON_UV2)) ||
				(prop == "emission_texture" && bm->get_flag(BaseMaterial3D::FLAG_EMISSION_ON_UV2));
	}
	return prop.begins_with("shader_parameter/") && choice == 1;
}

Color initial_color(const Ref<BaseMaterial3D> &bm, const String &prop) {
	if (prop == "albedo_texture") {
		const Color c = bm->get_albedo();
		return Color(c.r, c.g, c.b);
	}
	if (prop == "detail_albedo") {
		return Color(0, 0, 0, 0);
	}
	if (prop == "normal_texture" || prop == "bent_normal_texture" || prop == "detail_normal") {
		return Color(128.f / 255, 128.f / 255, 1);
	}
	if (prop == "orm_texture") {
		return Color(1, 1, 0);
	}
	if (prop == "roughness_texture" || prop == "ao_texture" || prop == "detail_mask") {
		return Color(1, 1, 1);
	}
	if (prop == "heightmap_texture") {
		return Color(0.5f, 0.5f, 0.5f);
	}
	return Color(0, 0, 0);
}

} // namespace

String HewnDock::_tp_property() const {
	return tp_into->get_selected() >= 0 ? String(tp_into->get_selected_metadata()) : String();
}

void HewnDock::_tp_slots() {
	MeshInstance3D *mi = plugin ? plugin->tp_mesh() : nullptr;
	if (!mi || mi->get_mesh().is_null()) {
		return;
	}
	const String old = _tp_property();
	bool standard = false, orm = false;
	PackedStringArray uniforms;
	for (int i = 0; i < mi->get_mesh()->get_surface_count(); ++i) {
		const Ref<Material> mat = mi->get_active_material(i);
		if (mat.is_null() || Ref<StandardMaterial3D>(mat).is_valid()) {
			standard = true;
		} else if (mat->is_class("ORMMaterial3D")) {
			orm = true;
		} else {
			const PackedStringArray names = shader_slots(mat);
			for (int j = 0; j < names.size(); ++j) {
				if (!uniforms.has(names[j])) {
					uniforms.push_back(names[j]);
				}
			}
		}
	}
	tp_into->clear();
	auto add = [&](const String &prop, const String &label) {
		const int i = tp_into->get_item_count();
		tp_into->add_item(label);
		tp_into->set_item_metadata(i, prop);
		if (prop == old) {
			tp_into->select(i);
		}
	};
	for (const PaintSlot &slot : slots) {
		if (slot_supported(slot.prop, standard, orm)) {
			add(slot.prop, T(slot.title));
		}
	}
	for (int i = 0; i < uniforms.size(); ++i) {
		add(uniforms[i], uniforms[i].get_slice("/", 1));
	}
	if (old.begins_with("@custom/")) add(old,old.get_file());
	if (tp_into->get_item_count() == 0) {
		add("", T("No 2D textures"));
	}
	tp_into->set_disabled(_tp_property().is_empty());
	sync_tpaint_bar();
}

// ------------------------------------------------------------------ the mode

MeshInstance3D *HewnEditorPlugin::tp_mesh() const {
	MeshInstance3D *mi = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(tp_node));
	return mi && mi->is_inside_tree() && mi->get_mesh().is_valid() ? mi : nullptr;
}

bool HewnEditorPlugin::enter_tpaint() {
	MeshInstance3D *mi = get_edited();
	if (!mi) {
		const TypedArray<Node> sel = EditorInterface::get_singleton()->get_selection()->get_top_selected_nodes();
		for (int64_t i = 0; i < sel.size() && !mi; i++) {
			mi = Object::cast_to<MeshInstance3D>(sel[i].operator Object *());
		}
	}
	if (!mi && tp_mesh()) {
		mi = tp_mesh();
	}
	if (!mi || mi->get_mesh().is_null()) {
		toast(T("Texture Paint: select a mesh"));
		return false;
	}
	if (vpaint) {
		exit_vpaint();
	}
	if (sculpt) {
		exit_sculpt();
	}
	if (pose) {
		exit_pose(false);
	}
	if (rig) {
		exit_rig(false);
	}
	if (wpaint) {
		exit_wpaint(false);
	}
	if (modal != MODAL_NONE) {
		cancel_tool();
	}
	if (mode != MODE_OBJECT) {
		set_mode(MODE_OBJECT);
	}
	tp_node = ObjectID(mi->get_instance_id());
	tpaint = true;
	tp_pick_pending = tp_line = tp_has_anchor = false;
	tp_painting = tp_resizing = false;
	tp_stencil_drag = 0;
	tp_surf.clear();
	// out of Godot's selection meanwhile (no gizmo, no box): the inspector keeps showing it
	tp_detached = true;
	EditorInterface::get_singleton()->get_selection()->clear();
	EditorInterface::get_singleton()->get_inspector()->call_deferred("edit", mi);
	EditorFileSystem *fs = EditorInterface::get_singleton()->get_resource_filesystem();
	const Callable re = callable_mp(this, &HewnEditorPlugin::_tp_reimported);
	if (!fs->is_connected("resources_reimported", re)) {
		fs->connect("resources_reimported", re);
	}
	if (dock) {
		dock->tp_uv->select(2);
		dock->_tp_slots();
		dock->show_paint_bar(true);
		dock->refresh();
		layers_dock->open();
		layers_dock->make_visible();
	}
	_tp_prepare(false);
	update_overlays();
	return true;
}

void HewnEditorPlugin::exit_tpaint(bool p_reselect) {
	if (!tpaint) {
		return;
	}
	if (tp_painting) {
		_tp_stroke_end();
	}
	_tp_grid_clear();
	tpaint = false;
	tp_new_pending = false;
	tp_resizing = false;
	tp_stencil_drag = 0;
	if (Input::get_singleton()->get_mouse_mode() == Input::MOUSE_MODE_HIDDEN) {
		Input::get_singleton()->set_mouse_mode(Input::MOUSE_MODE_VISIBLE);
	}
	// the pictures written; the files' own textures shown again (with their mipmaps)
	tp_save_all();
	if (layers_dock) layers_dock->leave();
	PackedStringArray shown;
	for (HwPaintTexture &t : tp_tex) {
		if (t.texture.is_valid() && !t.path.is_empty() && FileAccess::file_exists(t.path)) {
			shown.push_back(t.path);
		}
	}
	if (!shown.is_empty()) {
		EditorInterface::get_singleton()->get_resource_filesystem()->reimport_files(shown);
	}
	for (HwPaintTexture &t : tp_tex) {
		if (!t.unsaved) {
			t.release();
		}
	}
	EditorFileSystem *fs = EditorInterface::get_singleton()->get_resource_filesystem();
	const Callable re = callable_mp(this, &HewnEditorPlugin::_tp_reimported);
	if (fs->is_connected("resources_reimported", re)) {
		fs->disconnect("resources_reimported", re);
	}
	MeshInstance3D *mi = tp_mesh();
	if (tp_detached) {
		tp_detached = false;
		if (p_reselect && mi) {
			EditorSelection *es = EditorInterface::get_singleton()->get_selection();
			es->clear();
			es->add_node(mi);
		}
	}
	tp_surf.clear();
	tp_views.clear();
	if (dock) {
		dock->show_paint_bar(false);
		dock->refresh();
	}
	update_overlays();
}

// A texture of ours imported again (saved, or the file changed): its painting shown again over it.
void HewnEditorPlugin::_tp_reimported(const PackedStringArray &p_files) {
	if (!tpaint) {
		return;
	}
	for (HwPaintTexture &t : tp_tex) {
		if (!t.px.empty() && p_files.has(t.path)) {
			t.dirty = true;
		}
	}
}

void HewnEditorPlugin::tp_settings_changed() {
	if (tp_painting) {
		_tp_stroke_end();
	}
	tp_has_anchor = tp_line = false;
	tp_new_pending = false;
	tp_surf.clear();
	if (tpaint) {
		_tp_prepare(false);
	}
	update_overlays();
}

// ------------------------------------------------------------------ what is painted

// Detect material changes, including undo/redo of New, without reloading images or rebuilding the grid on every click.
uint64_t HewnEditorPlugin::_tp_target_key(MeshInstance3D *p_mesh) const {
	const String prop = dock->_tp_property();
	const int choice = dock->tp_uv->get_selected();
	const Ref<Mesh> mesh = p_mesh->get_mesh();
	uint64_t h = mesh->get_instance_id();
	auto mix = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
	mix(Variant(p_mesh->get_global_transform()).hash());
	mix(prop.hash());
	if (layers_dock && layers_dock->active.is_valid()) mix(layers_dock->active->version);
	mix(choice);
	for (int s = 0; s < mesh->get_surface_count(); s++) {
		const Ref<Material> mat = p_mesh->get_active_material(s);
		if (mat.is_null()) {
			mix(0);
			continue;
		}
		mix(mat->get_instance_id());
		Ref<BaseMaterial3D> bm = mat;
		Ref<ShaderMaterial> sm = mat;
		if (sm.is_valid() && sm->get_shader().is_valid()) {
			mix(sm->get_shader()->get_instance_id());
		}
		if (prop.is_empty() || prop.begins_with("@custom/") || prop.begins_with("shader_parameter/") != sm.is_valid()) {
			continue;
		}
		const Variant value = mat->get(prop);
		Ref<Texture2D> tex = value.get_type() == Variant::OBJECT ? Ref<Texture2D>(value) : Ref<Texture2D>();
		mix(tex.is_valid() ? tex->get_instance_id() : 0);
		if (bm.is_valid()) {
			const bool second = second_uv(bm, prop, choice);
			mix(second);
			mix(bm->get_flag(second ? BaseMaterial3D::FLAG_UV2_USE_TRIPLANAR : BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR));
			mix(Variant(second ? bm->get_uv2_scale() : bm->get_uv1_scale()).hash());
			mix(Variant(second ? bm->get_uv2_offset() : bm->get_uv1_offset()).hash());
		}
	}
	return h;
}

// The surfaces of the painted mesh and their textures. With p_setup what is missing is made first (one undo step):
// a material, the picture (a new file next to the scene, or a copy of one that cannot be written), the Detail
// layer, a copy of the material when it must be this mesh's own (UV2), Hewn's UV2.
bool HewnEditorPlugin::_tp_prepare(bool p_setup, bool p_new, int p_surface) {
	MeshInstance3D *mi = tp_mesh();
	if (!mi) {
		return false;
	}
	HewnMesh3D *hn = Object::cast_to<HewnMesh3D>(mi);
	layers_dock->sync();
	const String prop = dock->_tp_property();
	const int choice = dock->tp_uv->get_selected();
	const bool albedo = prop == "albedo_texture";
	const bool shader_slot = prop.begins_with("shader_parameter/");
	const int width = dock && dock->tp_width ? CLAMP((int)dock->tp_width->get_value(), 1, 8192) : 1024;
	const int height = dock && dock->tp_height ? CLAMP((int)dock->tp_height->get_value(), 1, 8192) : 1024;
	bool created = false;
	Ref<Material> prepared;
	tp_first_target = -1;
	const bool layered = layers_dock->active.is_valid();
	if (layered && p_setup && (p_new || !layers_dock->writable() || (p_surface >= 0 && !layers_dock->matches(p_surface)))) {
		toast(T("Select an unlocked paint layer or a mask on this material"), true);
		return false;
	}
	if (p_setup && !layered) {
		Ref<Mesh> mesh = mi->get_mesh();
		if (p_surface >= mesh->get_surface_count()) {
			return false;
		}
		const Ref<Material> selected = p_surface >= 0 ? mi->get_active_material(p_surface) : Ref<Material>();
		if (p_surface >= 0 && !accepts_slot(selected, prop)) {
			return false;
		}
		EditorUndoRedoManager *ur = get_undo_redo();
		bool any = false;
		auto begin = [&]() {
			if (!any) {
				any = true;
				ur->create_action("Texture Paint: Set Up", UndoRedo::MERGE_DISABLE, mi);
			}
		};
		PackedStringArray made;
		bool needs_uv2 = false;
		TypedArray<Material> hn_mats = hn ? hn->get_materials() : TypedArray<Material>();
		bool hn_mats_changed = false;
		std::vector<std::pair<int, Ref<Material>>> slot_uses;
		Dictionary hn_state_before;
		std::vector<Ref<Material>> assigned;
		for (int s = 0; s < mesh->get_surface_count(); s++) {
			Ref<Material> m = mi->get_active_material(s);
			if ((p_surface >= 0 && m != selected) || !triangle_surface(mesh, s)) {
				continue;
			}
			Ref<BaseMaterial3D> bm = m;
			if (!accepts_slot(m, prop)) {
				continue;
			}
			const int uvch = second_uv(bm, prop, choice) ? 1 : 0;
			if (bm.is_valid() && bm->get_flag(uvch ? BaseMaterial3D::FLAG_UV2_USE_TRIPLANAR : BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR)) {
				toast(T("Texture Paint: triplanar projection has no fixed UV mapping"), true);
				continue;
			}
			if (uvch == 1 && !hn) {
				const Array arr = mesh->surface_get_arrays(s);
				if (arr.size() <= Mesh::ARRAY_TEX_UV2 || PackedVector2Array(arr[Mesh::ARRAY_TEX_UV2]).is_empty()) {
					toast(T("Texture Paint: this mesh has no UV2 (Godot's Mesh menu: Unwrap UV2 for Lightmap/AO)"), true);
					continue;
				}
			}
			if (uvch == 0) {
				const Array arr = mesh->surface_get_arrays(s);
				if (arr.size() <= Mesh::ARRAY_TEX_UV || PackedVector2Array(arr[Mesh::ARRAY_TEX_UV]).is_empty()) {
					continue;
				}
			}
			if (m.is_valid() && std::find(assigned.begin(), assigned.end(), m) != assigned.end()) {
				continue;
			}
			// Several surfaces of an imported mesh may share a single source material.
			if (p_surface >= 0 && prepared.is_valid()) {
				if ((!hn || mi->get_surface_override_material(s).is_valid()) && prepared != m && mi->get_material_override().is_null()) {
					const String sp = vformat("surface_material_override/%d", s);
					ur->add_do_property(mi, sp, prepared);
					ur->add_undo_property(mi, sp, mi->get_surface_override_material(s));
				}
				continue;
			}
			const bool hewn_default = hn && m.is_valid() && m == HewnMesh3D::get_default_material();
			Ref<Texture2D> tex;
			if (m.is_valid() && !hewn_default) {
				tex = m->get(prop);
			}
			if (Ref<HewnLayeredTexture>(tex).is_valid()) {
				continue;
			}
			const bool replace = p_new || tex.is_null() || !paint_in_place(tex->get_path(), _tp_write_mask());
			String feature;
			for (const PaintSlot &slot : slots) {
				if (prop == slot.prop) {
					feature = slot.feature;
					break;
				}
			}
			const bool enable = bm.is_valid() && !feature.is_empty() && !(bool)bm->get(feature);
			const bool change_uv = bm.is_valid() && detail_uv(prop) && (int)bm->get_detail_uv() != uvch;
			Ref<Material> use = m;
			if (m.is_null() || hewn_default) {
				Ref<StandardMaterial3D> nm;
				nm.instantiate();
				if (texture_dock && texture_dock->get_default_nearest()) {
					nm->set_texture_filter(BaseMaterial3D::TEXTURE_FILTER_NEAREST_WITH_MIPMAPS);
				}
				if (bm.is_valid()) {
					nm->set_albedo(bm->get_albedo());
				}
				use = nm;
			} else if (!editable_material(m) || ((replace || enable || change_uv) && material_shared(m, mi))) {
				use = m->duplicate();
			}
			Ref<BaseMaterial3D> base = use;
			if (replace) {
				Ref<Image> img;
				if (!p_new && tex.is_valid()) {
					// Prefer a pending stroke to the imported version of the file.
					for (const auto &t : tp_tex) {
						if (t.texture == tex && !t.px.empty()) {
							img = make_image(t.px, t.w, t.h);
							break;
						}
					}
					if (img.is_null() && writable_picture(tex->get_path())) {
						img = Image::load_from_file(ProjectSettings::get_singleton()->globalize_path(tex->get_path()));
					}
					if (img.is_null()) {
						img = tex->get_image();
					}
					if (img.is_null() || img->is_empty() || (img->is_compressed() && img->decompress() != OK)) {
						toast(T("Texture Paint: cannot read this texture"), true);
						continue;
					}
					img->clear_mipmaps();
					img->convert(Image::FORMAT_RGBA8);
				} else {
					img = Image::create_empty(width, height, false, Image::FORMAT_RGBA8);
					img->fill(tp_tool == 6 ? hw_normal::encode(Vector3(0, 0, 1)) : initial_color(base, prop));
				}
				String suffix = shader_slot ? prop.get_slice("/", 1).validate_filename() : prop.trim_suffix("_texture");
				if (prop == "detail_albedo") {
					suffix = uvch == 1 ? "detail_uv2" : "detail";
				}
				const String path = new_picture_path(mi, suffix, dock->tp_format->get_selected());
				Ref<Texture2D> nt = new_picture(img, path);
				if (nt.is_null()) {
					toast(vformat(T("Texture Paint: could not write %s"), path), true);
					continue;
				}
				made.push_back(path);
				created = true;
				if (use == m) {
					assigned.push_back(m);
					begin();
					ur->add_do_property(m.ptr(), prop, nt);
					ur->add_undo_property(m.ptr(), prop, tex);
					if (albedo && (p_new || tex.is_null()) && bm->get_albedo() != Color(1, 1, 1)) {
						ur->add_do_property(bm.ptr(), "albedo_color", Color(1, 1, 1, bm->get_albedo().a)); // (the picture holds the color now)
						ur->add_undo_property(bm.ptr(), "albedo_color", bm->get_albedo());
					}
				} else {
					use->set(prop, nt);
					if (albedo && (p_new || tex.is_null())) {
						base->set_albedo(Color(1, 1, 1, base->get_albedo().a));
					}
				}
			}
			needs_uv2 |= uvch == 1;
			if (base.is_valid()) {
				auto configure = [&](const String &key, const Variant &value) {
					const Variant old = base->get(key);
					if (old == value) {
						return;
					}
					if (use == m) {
						begin();
						ur->add_do_property(base.ptr(), key, value);
						ur->add_undo_property(base.ptr(), key, old);
					} else {
						base->set(key, value);
					}
				};
				if (detail_uv(prop)) {
					configure("detail_uv_layer", uvch);
					if (!base->get_feature(BaseMaterial3D::FEATURE_DETAIL)) {
						configure("detail_blend_mode", (int)BaseMaterial3D::BLEND_MODE_MIX);
					}
				}
				if (!feature.is_empty()) {
					configure(feature, true);
				}
			}
			if (p_surface >= 0) {
				prepared = use;
			}
			if (use == m) {
				continue;
			}
			// the new / copied material on this surface: a Hewn mesh's slot (its faces with the built-in one get
			// it), a plain mesh's surface override
			begin();
			if (m.is_valid() && mi->get_material_override() == m) {
				ur->add_do_property(mi, "material_override", use);
				ur->add_undo_property(mi, "material_override", m);
				assigned.push_back(m);
			} else if (hn && mi->get_surface_override_material(s).is_null()) {
				bool found = false;
				for (int64_t i = 0; i < hn_mats.size(); i++) {
					if (Ref<Material>(hn_mats[i]) == m && m.is_valid() && !hewn_default) {
						hn_mats[i] = use;
						slot_uses.push_back({ (int)i, use });
						found = true;
						hn_mats_changed = true;
					}
				}
				if (!found) {
					if (hn_state_before.is_empty()) {
						hn_state_before = hn->get_state();
					}
					PackedInt32Array faces;
					for (int f = 0; f < hn->get_face_count(); f++) {
						if (hn->get_material_for_slot(hn->get_face_material(f)) == HewnMesh3D::get_default_material()) {
							faces.push_back(f);
						}
					}
					if (faces.is_empty()) {
						continue;
					}
					hn->apply_material(use, faces);
					hn_mats = hn->get_materials();
					for (const auto &su : slot_uses) {
						if (su.first < hn_mats.size()) {
							hn_mats[su.first] = su.second; // (the copies made before: kept)
						}
					}
				}
			} else {
				const String sp = vformat("surface_material_override/%d", s);
				ur->add_do_property(mi, sp, use);
				ur->add_undo_property(mi, sp, mi->get_surface_override_material(s));
			}
		}
		if (needs_uv2 && hn && !hn->get_lightmap_uv2()) {
			begin();
			ur->add_do_property(hn, "lightmap_uv2", true);
			ur->add_undo_property(hn, "lightmap_uv2", false);
		}
		if (hn && !hn_state_before.is_empty()) {
			const Dictionary after = hn->get_state();
			hn->set_state(hn_state_before);
			hw_undo_state(ur, true, hn, after);
			hw_undo_state(ur, false, hn, hn_state_before);
		}
		if (hn && hn_mats_changed) {
			ur->add_do_property(hn, "materials", hn_mats);
			ur->add_undo_property(hn, "materials", hn->get_materials());
		}
		if (any) {
			ur->commit_action();
		}
		if (!made.is_empty()) {
			toast(T("Texture Paint: new pictures ") + String(", ").join(made));
		}
	}
	// the surfaces as the mesh is now
	const uint64_t key = _tp_target_key(mi);
	if (key == tp_surf_key && !tp_surf.empty() && !p_new) {
		if (p_surface >= 0) {
			return p_surface < (int)tp_surf.size() && (!p_setup || layered || prepared.is_valid()) && tp_surf[p_surface].target >= 0;
		}
		return std::any_of(tp_surf.begin(), tp_surf.end(), [](const HwPaintSurface &ps) { return ps.target >= 0; });
	}
	tp_surf_key = key;
	_tp_grid_clear();
	tp_surf.clear();
	int layer_index = -1;
	for (int i = 0; i < (int)tp_tex.size(); ++i) {
		if (tp_tex[i].layered) {
			layer_index = i;
			tp_tex[i].release();
			break;
		}
	}
	if (layered) {
		if (layer_index < 0) {
			layer_index = (int)tp_tex.size();
			tp_tex.emplace_back();
			tp_tex.back().layered = true;
		}
		if (!layers_dock->load(tp_tex[layer_index])) return false;
	}
	Ref<Mesh> mesh = mi->get_mesh();
	const Transform3D g = mi->get_global_transform();
	const Basis nb = g.basis.inverse().transposed();
	bool any_target = false;
	for (int s = 0; s < mesh->get_surface_count(); s++) {
		HwPaintSurface ps;
		// Picking must also hit untextured surfaces, including those without a material yet.
		if (!triangle_surface(mesh, s)) {
			tp_surf.push_back(std::move(ps));
			continue;
		}
		const Array arr = mesh->surface_get_arrays(s);
		const PackedVector3Array v = arr[Mesh::ARRAY_VERTEX];
		const PackedInt32Array idx = arr[Mesh::ARRAY_INDEX];
		ps.pos.resize(v.size());
		for (int64_t i = 0; i < v.size(); i++) {
			ps.pos[i] = g.xform(v[i]);
		}
		if (idx.is_empty()) {
			for (int64_t i = 0; i + 2 < v.size(); i += 3) {
				ps.idx.push_back((int)i);
				ps.idx.push_back((int)i + 1);
				ps.idx.push_back((int)i + 2);
			}
		} else {
			ps.idx.assign(idx.ptr(), idx.ptr() + idx.size());
		}
		const Ref<Material> material = mi->get_active_material(s);
		Ref<BaseMaterial3D> bm = material;
		const bool uvch = second_uv(bm, prop, choice);
		ps.uv2 = uvch;
		if (material.is_null() || (layered ? !layers_dock->matches(s) : !accepts_slot(material, prop)) ||
				(bm.is_valid() && bm->get_flag(uvch ? BaseMaterial3D::FLAG_UV2_USE_TRIPLANAR : BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR))) {
			tp_surf.push_back(std::move(ps));
			continue;
		}
		int ti = layered ? layer_index : -1;
		if (!layered) {
			Ref<Texture2D> tex = material->get(prop);
			if (tex.is_null() || Ref<HewnLayeredTexture>(tex).is_valid()) {
				tp_surf.push_back(std::move(ps));
				continue;
			}
			// One pixel buffer per file, including when multiple materials or slots share it.
			const String path = tex->get_path();
			const bool writable = writable_picture(path);
			ti = 0;
			for (; ti < (int)tp_tex.size(); ++ti) {
				if (tp_tex[ti].texture == tex || (writable && tp_tex[ti].path == path)) {
					break;
				}
			}
			if (ti == (int)tp_tex.size()) {
				tp_tex.emplace_back();
			}
			HwPaintTexture &t = tp_tex[ti];
			t.texture = tex;
			t.detail = prop == "detail_albedo";
			if (t.unsaved) {
				t.dirty = true;
			}
			if (t.px.empty()) {
				t.path = path;
				const String hash = writable && FileAccess::file_exists(path) ? FileAccess::get_sha256(path) : String();
				if (hash != t.source_hash) {
					++t.generation;
					t.source_hash = hash;
				}
				if (!read_picture(t)) {
					t.px.clear();
					tp_surf.push_back(std::move(ps));
					continue;
				}
				t.orig = t.px;
			}
		}
		HwPaintTexture &t = tp_tex[ti];
		ps.target = ti;
		const PackedVector3Array n = arr.size() > Mesh::ARRAY_NORMAL ? PackedVector3Array(arr[Mesh::ARRAY_NORMAL]) : PackedVector3Array();
		const PackedVector2Array uv = arr[uvch == 1 ? Mesh::ARRAY_TEX_UV2 : Mesh::ARRAY_TEX_UV];
		if (uv.size() != v.size()) {
			ps.target = -1;
			tp_surf.push_back(std::move(ps));
			continue;
		}
		const Vector3 sc = bm.is_null() ? Vector3(1, 1, 1) : uvch ? bm->get_uv2_scale() : bm->get_uv1_scale();
		const Vector3 of = bm.is_null() ? Vector3() : uvch ? bm->get_uv2_offset() : bm->get_uv1_offset();
		ps.scale = Vector2(sc.x, sc.y);
		ps.offset = Vector2(of.x, of.y);
		ps.nrm.resize(v.size());
		ps.uv.resize(v.size());
		for (int64_t i = 0; i < v.size(); i++) {
			ps.nrm[i] = n.size() == v.size() ? nb.xform(n[i]).normalized() : Vector3();
			ps.uv[i] = Vector2((uv[i].x * sc.x + of.x) * t.w, (uv[i].y * sc.y + of.y) * t.h);
		}
		if (p_surface < 0 || (!p_setup || layered ? s == p_surface : material == prepared)) {
			any_target = true;
			if (created && !p_new && p_surface >= 0) {
				tp_first_target = ti;
			}
		}
		tp_surf.push_back(std::move(ps));
	}
	// A replacement keeps its own undo entry. Saved pictures no longer on the mesh can release their CPU copies.
	for (int i = 0; i < (int)tp_tex.size(); i++) {
		HwPaintTexture &t = tp_tex[i];
		if (t.unsaved || t.dirty) {
			continue;
		}
		if (std::none_of(tp_surf.begin(), tp_surf.end(), [i](const HwPaintSurface &ps) { return ps.target == i; })) {
			t.release();
		}
	}
	return any_target && (!p_new || created);
}

// ------------------------------------------------------------------ the view

bool HewnEditorPlugin::_tp_screen(const Vector4 &p_clip, Vector2 &r_px) const {
	if (p_clip.w <= 1e-6f) {
		return false;
	}
	r_px.x = (p_clip.x / p_clip.w * 0.5f + 0.5f) * tp_vsize.x;
	r_px.y = (0.5f - p_clip.y / p_clip.w * 0.5f) * tp_vsize.y;
	return true;
}

std::vector<Transform3D> HewnEditorPlugin::_tp_mirrors() const {
	std::vector<Transform3D> result(1);
	const int axes = dock->tp_symmetry_axes();
	MeshInstance3D *mesh = tp_mesh();
	if (!axes || !mesh) {
		return result;
	}
	const Transform3D object = mesh->get_global_transform();
	if (object.basis.determinant() == 0) {
		return result;
	}
	const Transform3D inverse = object.affine_inverse();
	for (int mask = 1; mask <= axes; ++mask) {
		if ((mask & axes) == mask) {
			const Vector3 signs(mask & 1 ? -1 : 1, mask & 2 ? -1 : 1, mask & 4 ? -1 : 1);
			result.push_back(object * Transform3D().scaled(signs) * inverse);
		}
	}
	return result;
}

// Capture the axes at press for the entire stroke.
void HewnEditorPlugin::_tp_view(Camera3D *p_cam) {
	tp_views.clear();
	tp_vsize = p_cam->get_viewport() ? p_cam->get_viewport()->get_visible_rect().size : Vector2(1, 1);
	tp_zw = MAX(1, (int)tp_vsize.x);
	tp_zh = MAX(1, (int)tp_vsize.y);
	for (const Transform3D &mirror : _tp_mirrors()) {
		auto &view = tp_views.emplace_back();
		view.mirror = mirror;
		if (_tp_brush_tool()) {
			_tp_project_view(p_cam, view);
		}
	}
}

// Reflect the camera rays in object space. Each side uses its own UVs and visibility.
void HewnEditorPlugin::_tp_project_view(Camera3D *cam, TPPaintView &view) {
	const Projection proj = cam->get_camera_projection() * Projection(cam->get_camera_transform().affine_inverse() * view.mirror);
	view.eye = view.mirror.xform(cam->get_global_transform().origin);
	view.ortho = cam->get_projection() == Camera3D::PROJECTION_ORTHOGONAL;
	view.clip.resize(tp_surf.size());
	int left = tp_zw, right = 0, top = tp_zh, bottom = 0;
	for (size_t s = 0; s < tp_surf.size(); ++s) {
		const auto &pos = tp_surf[s].pos;
		auto &clip = view.clip[s];
		clip.resize(pos.size());
		for (size_t i = 0; i < pos.size(); i++) {
			clip[i] = proj.xform(Vector4(pos[i].x, pos[i].y, pos[i].z, 1.0f));
			Vector2 p;
			if (_tp_screen(clip[i], p)) {
				const int x = (int)CLAMP(p.x, 0.f, (float)tp_zw);
				const int y = (int)CLAMP(p.y, 0.f, (float)tp_zh);
				left = MIN(left, x);
				top = MIN(top, y);
				right = MAX(right, x + 1);
				bottom = MAX(bottom, y + 1);
			}
		}
	}
	if (left >= right || top >= bottom || (dock->tp_occlude && !dock->tp_occlude->is_pressed())) {
		return;
	}
	// Keep a depth buffer only over the projected mesh for each reflection.
	view.bounds = Rect2i(left, top, right - left, bottom - top);
	view.depth.assign((size_t)view.bounds.size.x * view.bounds.size.y, 1e30f);
	// the depth: every triangle in front of the camera, by its pixels (1/w goes straight across the screen)
	for (size_t s = 0; s < tp_surf.size(); ++s) {
		const auto &ps = tp_surf[s];
		const auto &clip = view.clip[s];
		for (size_t t = 0; t + 2 < ps.idx.size(); t += 3) {
			Vector2 p[3];
			float iw[3];
			bool ok = true;
			for (int k = 0; k < 3; k++) {
				const Vector4 &c = clip[ps.idx[t + k]];
				ok = ok && _tp_screen(c, p[k]);
				iw[k] = c.w > 1e-6f ? 1.0f / c.w : 0.0f;
			}
			if (!ok) {
				continue;
			}
			const float area = (p[1] - p[0]).cross(p[2] - p[0]);
			if (std::fabs(area) < 1e-9f) {
				continue;
			}
			const int x0 = MAX(left, (int)std::floor(MIN(p[0].x, MIN(p[1].x, p[2].x)))), x1 = MIN(right - 1, (int)std::ceil(MAX(p[0].x, MAX(p[1].x, p[2].x))));
			const int y0 = MAX(top, (int)std::floor(MIN(p[0].y, MIN(p[1].y, p[2].y)))), y1 = MIN(bottom - 1, (int)std::ceil(MAX(p[0].y, MAX(p[1].y, p[2].y))));
			if (x0 > x1 || y0 > y1 || (int64_t)(x1 - x0 + 1) * (y1 - y0 + 1) > (int64_t)tp_zw * tp_zh) {
				continue;
			}
			for (int y = y0; y <= y1; y++) {
				for (int x = x0; x <= x1; x++) {
					const Vector2 q(x + 0.5f, y + 0.5f);
					const float l0 = (p[1] - q).cross(p[2] - q) / area, l1 = (p[2] - q).cross(p[0] - q) / area;
					const float l2 = 1.0f - l0 - l1;
					if (l0 < 0.0f || l1 < 0.0f || l2 < 0.0f) {
						continue;
					}
					const float s = l0 * iw[0] + l1 * iw[1] + l2 * iw[2];
					if (s <= 0.0f) {
						continue;
					}
					float &z = view.depth[(size_t)(y - top) * view.bounds.size.x + x - left];
					const float depth = view.ortho ? l0 * clip[ps.idx[t]].z + l1 * clip[ps.idx[t + 1]].z + l2 * clip[ps.idx[t + 2]].z : 1.f / s;
					z = MIN(z, depth);
				}
			}
		}
	}
}

int HewnEditorPlugin::_tp_surface_at(Camera3D *p_cam, const Vector2 &p_pos) const {
	int si, tri;
	Vector3 bary;
	return _tp_hit(p_cam, p_pos, si, tri, bary) ? si : -1;
}

// The mesh's triangle under a point of the screen (the nearest), with the point's place in it.
bool HewnEditorPlugin::_tp_hit(Camera3D *p_cam, const Vector2 &p_pos, int &r_surf, int &r_tri, Vector3 &r_bary, const Transform3D &mirror) const {
	const Vector3 origin = mirror.xform(p_cam->project_ray_origin(p_pos));
	const Vector3 dir = mirror.basis.xform(p_cam->project_ray_normal(p_pos)).normalized();
	float best = 1e30f;
	r_surf = r_tri = -1;
	for (int si = 0; si < (int)tp_surf.size(); si++) {
		const HwPaintSurface &ps = tp_surf[si];
		// Dragging a pencil samples every screen pixel. Reuse the triangle tree for the whole surface.
		if (!ps.tree) {
			ps.tree = std::make_shared<TriBVH>();
			ps.tree->tris.reserve(ps.idx.size() / 3);
			for (size_t t = 0; t + 2 < ps.idx.size(); t += 3) {
				ps.tree->tris.push_back({ ps.pos[ps.idx[t]], ps.pos[ps.idx[t + 1]], ps.pos[ps.idx[t + 2]], (int)(t / 3) });
			}
			ps.tree->index_triangles();
		}
		float distance;
		const int tri = ps.tree->raycast(origin, dir, distance, false);
		if (tri >= 0 && distance < best) {
			best = distance;
			r_surf = si;
			r_tri = tri;
		}
	}
	if (r_surf >= 0) {
		const TriBVH::Tri &tri = tp_surf[r_surf].tree->tris[r_tri];
		r_bary = Geometry3D::get_singleton()->get_triangle_barycentric_coords(origin + dir * best, tri.a, tri.b, tri.c);
	}
	return r_surf >= 0;
}

// ------------------------------------------------------------------ painting

HewnEditorPlugin::TPTile &HewnEditorPlugin::_tp_tile(int p_tex, int p_tile) {
	auto it = tp_stroke.find({ p_tex, p_tile });
	if (it != tp_stroke.end()) {
		return it->second;
	}
	TPTile &tl = tp_stroke[{ p_tex, p_tile }];
	tl.tex = p_tex;
	tl.tile = p_tile;
	const HwPaintTexture &t = tp_tex[p_tex];
	const int tx = (t.w + TILE - 1) / TILE;
	const int x0 = (p_tile % tx) * TILE, y0 = (p_tile / tx) * TILE;
	const int w = MIN(TILE, t.w - x0), h = MIN(TILE, t.h - y0);
	tl.before.resize((size_t)w * h * 4);
	for (int y = 0; y < h; y++) {
		memcpy(&tl.before[(size_t)y * w * 4], &t.px[((size_t)(y0 + y) * t.w + x0) * 4], (size_t)w * 4);
	}
	if (tp_tool <= 1 || tp_tool == 6) {
		tl.w.assign((size_t)w * h, 0.0f);
	}
	return tl;
}

bool HewnEditorPlugin::_tp_pixel_tool() const {
	if (tp_tool != 6) {
		return tp_tool == 5;
	}
	const int mode = dock->tp_normal_mode->get_selected();
	return mode != HewnDock::TN_HEIGHT && mode != HewnDock::TN_STAMP && dock->tp_normal_pixel->is_pressed();
}

bool HewnEditorPlugin::_tp_brush_tool() const {
	return tp_tool <= 2 || (tp_tool == 6 && !_tp_pixel_tool());
}

int HewnEditorPlugin::_tp_write_mask() const {
	return tp_tool == 6 || (tp_tool == 2 && dock->tp_normalize->is_pressed()) ? 7 : dock->tp_mask;
}

static Vector3 normal_direction(HewnDock *d, const hw_normal::Frame &frame, Vector2 motion, Vector2 tilt) {
	const int mode = d->tp_normal_mode->get_selected();
	if (mode == HewnDock::TN_DIRECTION) {
		return hw_normal::decode(d->tp_color->get_pick_color());
	}
	const bool pen = mode == HewnDock::TN_TILT;
	const float a = Math::deg_to_rad(d->tp_normal_max->get_value()) * (pen ? MIN(tilt.length(), 1.f) : 1.f);
	return frame.project(pen ? tilt : motion, Math::sin(a), Math::cos(a));
}

Vector3 HewnEditorPlugin::_tp_pixel_direction(Camera3D *cam, int si, int tri, Vector2 motion, const Transform3D &mirror) const {
	if (tp_tool != 6) {
		return Vector3();
	}
	const auto &s = tp_surf[si];
	const int i = s.idx[tri * 3], j = s.idx[tri * 3 + 1], k = s.idx[tri * 3 + 2];
	Vector2 p[] = { cam->unproject_position(mirror.xform(s.pos[i])), cam->unproject_position(mirror.xform(s.pos[j])),
		cam->unproject_position(mirror.xform(s.pos[k])) };
	const hw_normal::Frame frame(p, s.uv[j] - s.uv[i], s.uv[k] - s.uv[i], s.pos[j] - s.pos[i], s.pos[k] - s.pos[i]);
	return normal_direction(dock, frame, motion, tp_tilt);
}

static void blur_texel(const HwPaintTexture &tx, int X, int Y, float wgt, int channels, bool normalize_blur, uint8_t *out) {
	const int W = tx.w, H = tx.h;
	const uint8_t *dst = &tx.px[((size_t)Y * W + X) * 4];
	// blur: toward the mean of the texels around (it goes on adding up)
	float sum[4] = { 0, 0, 0, 0 };
	for (int oy = -1; oy <= 1; oy++) {
		for (int ox = -1; ox <= 1; ox++) {
			const int xx = ((X + ox) % W + W) % W, yy = ((Y + oy) % H + H) % H;
			const uint8_t *s = &tx.px[((size_t)yy * W + xx) * 4];
			for (int k = 0; k < 4; k++) {
				sum[k] += s[k];
			}
		}
	}
	const float a = wgt * 0.5f;
	for (int k = 0; k < 4; k++) {
		if (channels & (1 << k)) {
			out[k] = (uint8_t)CLAMP((int)std::lround(dst[k] + (sum[k] / 9.0f - dst[k]) * a), 0, 255);
		}
	}
	if (normalize_blur) {
		hw_normal::write(out, hw_normal::decode(out));
	}
}

// One dab of the brush at a point of the screen.
void HewnEditorPlugin::_tp_dab(const Vector2 &p_pos, float p_pressure, const Vector2 &p_dir) {
	const uint32_t seed = tp_seed;
	for (auto &view : tp_views) {
		tp_seed = seed; // identical scatter, rotation and strength on all sides
		_tp_dab_view(p_pos, p_pressure, p_dir, view);
	}
	if (tp_tool != 2 || tp_views.size() <= 1) {
		return;
	}
	// A texel covered by multiple reflections is blurred once. Read all
	// neighborhoods before writing so the mirrored halves stay symmetric.
	struct Result {
		uint8_t *dst;
		uint8_t color[4];
	};
	std::vector<Result> results;
	const int mask = _tp_write_mask();
	const bool normalize = dock->tp_normalize->is_pressed();
	for (auto &entry : tp_stroke) {
		auto &tl = entry.second;
		if (tl.w.empty()) {
			continue;
		}
		auto &tx = tp_tex[tl.tex];
		const int columns = (tx.w + TILE - 1) / TILE;
		const int x0 = tl.tile % columns * TILE, y0 = tl.tile / columns * TILE;
		const int width = MIN(TILE, tx.w - x0);
		for (int i = 0; i < (int)tl.w.size(); ++i) {
			if (tl.w[i] > 0) {
				const int x = x0 + i % width, y = y0 + i / width;
				auto &r = results.emplace_back();
				r.dst = &tx.px[((size_t)y * tx.w + x) * 4];
				memcpy(r.color, r.dst, 4);
				blur_texel(tx, x, y, tl.w[i], mask, normalize, r.color);
			}
		}
		tl.w.clear();
		tx.dirty = tx.unsaved = true;
	}
	for (const auto &r : results) {
		memcpy(r.dst, r.color, 4);
	}
}

// Separate stamps and randomized tips intentionally leave individual marks.
bool HewnEditorPlugin::_tp_continuous_height() const {
	return tp_tool == 6 && dock && dock->tp_normal_mode->get_selected() == HewnDock::TN_HEIGHT &&
			tp_stamp_w == 0 && dock->tp_scatter->get_value() == 0 && dock->tp_rand_size->get_value() == 0 &&
			dock->tp_rand_strength->get_value() == 0 && dock->tp_spacing->get_value() <= 100;
}

void HewnEditorPlugin::_tp_dab_view(const Vector2 &p_pos, float p_pressure, const Vector2 &p_dir, TPPaintView &view) {
	if (!dock) {
		return;
	}
	HewnDock *d = dock;
	// the brush now: its size, strength, turn and flattening from the settings, the pen and chance
	float radius = tp_radius;
	float strength = tp_strength;
	float pr = CLAMP(p_pressure, 0.0f, 1.0f);
	if (d->tp_pr_curve) {
		Ref<Curve> pc = d->tp_pr_curve->get_edited_resource();
		if (pc.is_valid() && pc->get_point_count() > 0) {
			pr = CLAMP(pc->sample(pr), 0.0f, 1.0f);
		}
	}
	if (d->tp_pr_size && d->tp_pr_size->is_pressed()) {
		radius *= MAX(0.05f, pr);
	}
	if (d->tp_pr_strength && d->tp_pr_strength->is_pressed()) {
		strength *= pr;
	}
	const float full = d->tp_speed_full ? MAX(1.0f, (float)d->tp_speed_full->get_value()) : 2000.0f;
	const float sp = 1.0f - 0.75f * CLAMP(tp_speed / full, 0.0f, 1.0f); // (faster: less)
	if (d->tp_speed_size && d->tp_speed_size->is_pressed()) {
		radius *= sp;
	}
	if (d->tp_speed_strength && d->tp_speed_strength->is_pressed()) {
		strength *= sp;
	}
	float angle = d->tp_angle ? (float)d->tp_angle->get_value() * (float)Math::PI / 180.0f : 0.0f;
	if (d->tp_follow && d->tp_follow->is_pressed() && p_dir.length() > 1e-3f) {
		angle += p_dir.angle();
	}
	float flat = 1.0f;
	const float tilt = MIN(1.0f, tp_tilt.length());
	if (tilt > 0.02f) {
		if (d->tp_tilt_turn && d->tp_tilt_turn->is_pressed()) {
			angle += tp_tilt.angle();
		}
		if (d->tp_tilt_flat && d->tp_tilt_flat->is_pressed()) {
			flat = 1.0f - 0.7f * tilt; // (laid down: the stamp squashed across)
		}
	}
	Vector2 center = p_pos;
	if (d->tp_rand_angle) {
		angle += (rnd(tp_seed) * 2.0f - 1.0f) * (float)d->tp_rand_angle->get_value() * (float)Math::PI / 180.0f;
	}
	if (d->tp_scatter && d->tp_scatter->get_value() > 0.0) {
		const float a = rnd(tp_seed) * (float)Math::TAU, r = rnd(tp_seed) * (float)d->tp_scatter->get_value() * 0.01f * radius;
		center += Vector2(std::cos(a), std::sin(a)) * r;
	}
	if (d->tp_rand_size && d->tp_rand_size->get_value() > 0.0) {
		radius *= 1.0f - rnd(tp_seed) * (float)d->tp_rand_size->get_value() * 0.01f;
	}
	if (d->tp_rand_strength && d->tp_rand_strength->get_value() > 0.0) {
		strength *= 1.0f - rnd(tp_seed) * (float)d->tp_rand_strength->get_value() * 0.01f;
	}
	if (radius < 0.5f || strength <= 0.0f) {
		return;
	}
	_tp_load_stamp();
	const bool stamped = tp_stamp_w > 0;
	const int normal = tp_tool == 6 && !layers_dock->editing_mask() ? d->tp_normal_mode->get_selected() : -1;
	if ((normal == HewnDock::TN_MOTION && p_dir.is_zero_approx()) || (normal == HewnDock::TN_STAMP && !stamped)) {
		return;
	}
	const bool stamp_colors = stamped && (normal == HewnDock::TN_STAMP || (normal < 0 && d->tp_stamp_colors->is_pressed()));
	const bool normalize_blur = tp_tool == 2 && d->tp_normalize->is_pressed();
	const int channels = _tp_write_mask();
	std::map<std::pair<int, int>, Rect2i> changed;
	const bool stencil = tp_stencil_w > 0 && d->tp_stencil_btn && d->tp_stencil_btn->is_pressed();
	const int ftype = d->tp_falloff ? d->tp_falloff->get_selected() : 0;
	const Ref<Curve> fcurve = d->tp_falloff_curve ? Ref<Curve>(d->tp_falloff_curve->get_edited_resource()) : Ref<Curve>();
	const bool occlude = !d->tp_occlude || d->tp_occlude->is_pressed();
	const bool backfaces = d->tp_backfaces && d->tp_backfaces->is_pressed();
	const int blend = d->tp_blend ? d->tp_blend->get_selected() : 0; // Mix, Add, Subtract, Multiply, Lighten, Darken
	const Color brush = d->tp_color ? d->tp_color->get_pick_color() : Color(0, 0, 0);
	const float ca = std::cos(-angle), sa = std::sin(-angle);
	const float reach = stamped ? radius * 1.4143f : radius; // (a turned square stamp: its corners)
	// Differentiate a continuous height field. Taking the maximum of isolated
	// round dabs would leave a change of slope at every step along the stroke.
	const bool continuous = _tp_continuous_height();
	const bool sweep = continuous && view.height_radius > 0.f && !center.is_equal_approx(view.height_center);
	const float start_radius = sweep ? view.height_radius : radius;
	const float start_strength = sweep ? view.height_strength : strength;
	auto local = [&](Vector2 v) {
		return Vector2(v.x * ca - v.y * sa, (v.x * sa + v.y * ca) / flat);
	};
	const Vector2 segment = sweep ? local(center - view.height_center) : Vector2();
	const float length_sq = segment.length_squared();
	Rect2 box(center - Vector2(reach, reach), Vector2(reach, reach) * 2.f);
	if (sweep) {
		const Vector2 r(start_radius, start_radius);
		box = box.merge(Rect2(view.height_center - r, r * 2.f));
	}
	view.height_center = center;
	view.height_radius = continuous ? radius : 0.f;
	view.height_strength = strength;
	const Vector3 eye = view.eye;
	// the stencil: where a point of the screen is in its picture
	const float st_sc = MAX(1e-4f, tp_stencil_scale);
	const float st_c = std::cos(-tp_stencil_angle), st_s = std::sin(-tp_stencil_angle);
	for (size_t surface = 0; surface < tp_surf.size(); ++surface) {
		const auto &ps = tp_surf[surface];
		if (surface >= view.clip.size()) {
			break;
		}
		const auto &clip = view.clip[surface];
		if (ps.target < 0 || (tp_first_target >= 0 && ps.target != tp_first_target) || clip.size() != ps.pos.size()) {
			continue;
		}
		HwPaintTexture &tx = tp_tex[ps.target];
		if (tx.px.empty() || (!tx.layered && !paint_in_place(tx.path, channels))) {
			continue;
		}
		const int W = tx.w, H = tx.h;
		const int tiles_x = (W + TILE - 1) / TILE;
		for (size_t t = 0; t + 2 < ps.idx.size(); t += 3) {
			const int i0 = ps.idx[t], i1 = ps.idx[t + 1], i2 = ps.idx[t + 2];
			Vector2 p[3];
			if (!_tp_screen(clip[i0], p[0]) || !_tp_screen(clip[i1], p[1]) || !_tp_screen(clip[i2], p[2])) {
				continue;
			}
			const Rect2 sb = Rect2(p[0], Vector2()).expand(p[1]).expand(p[2]);
			if (!sb.intersects(box, true)) {
				continue;
			}
			if (!backfaces) {
				const Vector3 c3 = (ps.pos[i0] + ps.pos[i1] + ps.pos[i2]) / 3.0f;
				Vector3 nn = ps.nrm[i0] + ps.nrm[i1] + ps.nrm[i2];
				if (nn.length_squared() < 1e-12f) {
					nn = -(ps.pos[i1] - ps.pos[i0]).cross(ps.pos[i2] - ps.pos[i0]); // (Godot's front faces: clockwise)
				}
				if (nn.dot(eye - c3) <= 0.0f) {
					continue;
				}
			}
			const Vector2 t0 = ps.uv[i0], t1 = ps.uv[i1], t2 = ps.uv[i2];
			hw_normal::Frame frame;
			Vector3 direction;
			if (normal > HewnDock::TN_HEIGHT) {
				frame = hw_normal::Frame(p, t1 - t0, t2 - t0, ps.pos[i1] - ps.pos[i0], ps.pos[i2] - ps.pos[i0]);
				direction = normal_direction(d, frame, p_dir, tp_tilt);
			}
			const float det = (t1 - t0).cross(t2 - t0);
			if (std::fabs(det) < 1e-9f) {
				continue;
			}
			// the texels to look at: the part of the triangle in the brush's square, brought back into the picture
			const float sarea = (p[1] - p[0]).cross(p[2] - p[0]);
			if (std::fabs(sarea) < 1e-9f) {
				continue;
			}
			const float iw[3] = { 1.0f / clip[i0].w, 1.0f / clip[i1].w, 1.0f / clip[i2].w };
			// UVs are in texels. The local area ratio also includes the
			// perspective factor w^3 / (w0 w1 w2) at the sampled point.
			const float texel_area = normal == HewnDock::TN_HEIGHT ? Math::abs(det / sarea * iw[0] * iw[1] * iw[2]) : 0.f;
			std::vector<Vector2> poly = { p[0], p[1], p[2] };
			for (int side = 0; side < 4 && !poly.empty(); side++) {
				std::vector<Vector2> out;
				auto inside = [&](const Vector2 &q) {
					switch (side) {
						case 0:
							return q.x >= box.position.x;
						case 1:
							return q.x <= box.get_end().x;
						case 2:
							return q.y >= box.position.y;
						default:
							return q.y <= box.get_end().y;
					}
				};
				auto cut = [&](const Vector2 &a, const Vector2 &b) {
					const float ta = side == 0 ? box.position.x - a.x : side == 1 ? box.get_end().x - a.x : side == 2 ? box.position.y - a.y : box.get_end().y - a.y;
					const float db = side < 2 ? b.x - a.x : b.y - a.y;
					return std::fabs(db) < 1e-12f ? a : a + (b - a) * (ta / db);
				};
				for (size_t k = 0; k < poly.size(); k++) {
					const Vector2 &a = poly[k], &b = poly[(k + 1) % poly.size()];
					const bool ia = inside(a), ib = inside(b);
					if (ia) {
						out.push_back(a);
					}
					if (ia != ib) {
						out.push_back(cut(a, b));
					}
				}
				poly = out;
			}
			if (poly.empty()) {
				continue;
			}
			Vector2 umin(1e30f, 1e30f), umax(-1e30f, -1e30f);
			for (const Vector2 &q : poly) {
				const float l0 = (p[1] - q).cross(p[2] - q) / sarea, l1 = (p[2] - q).cross(p[0] - q) / sarea;
				const float l2 = 1.0f - l0 - l1;
				const float s = l0 * iw[0] + l1 * iw[1] + l2 * iw[2];
				if (std::fabs(s) < 1e-12f) {
					continue;
				}
				const Vector2 u = t0 * (l0 * iw[0] / s) + t1 * (l1 * iw[1] / s) + t2 * (l2 * iw[2] / s);
				umin = umin.min(u);
				umax = umax.max(u);
			}
			if (umin.x > umax.x) {
				continue;
			}
			const int x0 = (int)std::floor(umin.x) - 2, x1 = (int)std::ceil(umax.x) + 2;
			const int y0 = (int)std::floor(umin.y) - 2, y1 = (int)std::ceil(umax.y) + 2;
			if ((int64_t)(x1 - x0) * (y1 - y0) > 4000000) {
				continue; // (seen edge on: too many texels for a dab)
			}
			// a texel's margin beyond the triangle's edges (no seams where islands meet)
			const float e0 = 1.0f / MAX(1e-6f, std::fabs(det) / MAX(1e-6f, (t2 - t1).length()));
			const float e1 = 1.0f / MAX(1e-6f, std::fabs(det) / MAX(1e-6f, (t0 - t2).length()));
			const float e2 = 1.0f / MAX(1e-6f, std::fabs(det) / MAX(1e-6f, (t1 - t0).length()));
			for (int y = y0; y <= y1; y++) {
				for (int x = x0; x <= x1; x++) {
					const Vector2 q(x + 0.5f, y + 0.5f);
					const float b1 = (q - t0).cross(t2 - t0) / det, b2 = (t1 - t0).cross(q - t0) / det;
					const float b0 = 1.0f - b1 - b2;
					if (b0 < -e0 || b1 < -e1 || b2 < -e2) {
						continue;
					}
					const Vector4 c = clip[i0] * b0 + clip[i1] * b1 + clip[i2] * b2;
					Vector2 sp2;
					if (!_tp_screen(c, sp2)) {
						continue;
					}
					const Vector2 l = sp2 - center;
					if (!sweep && (std::fabs(l.x) > reach || std::fabs(l.y) > reach)) {
						continue;
					}
					Vector2 ls = local(l);
					float tip_radius = radius, tip_strength = strength;
					if (sweep && length_sq > 1e-10f) {
						// Project in the pen's flattened frame and interpolate pressure.
						const float t = CLAMP(-ls.dot(segment) / length_sq, 0.f, 1.f);
						ls += segment * t;
						tip_radius += (start_radius - radius) * t;
						tip_strength += (start_strength - strength) * t;
					}
					float mask;
					Color col = brush;
					if (stamped) {
						const Vector2 su = ls / (radius * 2.0f) + Vector2(0.5f, 0.5f);
						const Color sc = sample(tp_stamp_px, tp_stamp_w, tp_stamp_h, su.x, su.y);
						if (stamp_colors) {
							if (normal == HewnDock::TN_STAMP && Math::abs(sc.r - 0.5f) < 0.002f && Math::abs(sc.g - 0.5f) < 0.002f) {
								continue;
							}
							mask = sc.a;
							col = Color(sc.r, sc.g, sc.b, 1.0f);
						} else {
							mask = tp_stamp_alpha ? sc.a : 1.0f - (sc.r * 0.3f + sc.g * 0.59f + sc.b * 0.11f) * sc.a - (1.0f - sc.a);
						}
					} else {
						const float dd = ls.length() / tip_radius;
						mask = falloff_of(ftype, fcurve, dd);
					}
					if (mask <= 0.0f) {
						continue;
					}
					if (stencil) {
						Vector2 o = sp2 - tp_stencil_pos;
						o = Vector2(o.x * st_c - o.y * st_s, o.x * st_s + o.y * st_c) / st_sc;
						const Color sc = sample(tp_stencil_px, tp_stencil_w, tp_stencil_h, o.x / tp_stencil_w + 0.5f, o.y / tp_stencil_h + 0.5f);
						if (sc.a <= 0.0f) {
							continue;
						}
						mask *= sc.a;
						if (normal < 0) {
							col = Color(sc.r, sc.g, sc.b, 1.0f);
						}
					}
					if (occlude && !view.depth.empty()) {
						const int px = (int)sp2.x, py = (int)sp2.y;
						if (view.bounds.has_point(Vector2i(px, py))) {
							const Vector2i qpx = Vector2i(px, py) - view.bounds.position;
							const float z = view.depth[(size_t)qpx.y * view.bounds.size.x + qpx.x];
							if (view.ortho ? c.z > z + 1e-5f : c.w > z * 1.01f + 1e-3f) {
								continue; // (behind the mesh itself)
							}
						}
					}
					const float wgt = CLAMP(mask * tip_strength, 0.0f, 1.0f);
					// the texel (the picture repeats: wrapped)
					const int X = ((x % W) + W) % W, Y = ((y % H) + H) % H;
					const int tile = (Y / TILE) * tiles_x + X / TILE;
					TPTile &tl = _tp_tile(ps.target, tile);
					const int tw = MIN(TILE, W - (X / TILE) * TILE);
					const size_t li = (size_t)(Y % TILE) * tw + (X % TILE);
					uint8_t *dst = &tx.px[((size_t)Y * W + X) * 4];
					if (tp_tool == 2) {
						if (tp_views.size() > 1) {
							if (tl.w.empty()) {
								tl.w.resize(tl.before.size() / 4);
							}
							tl.w[li] = MAX(tl.w[li], wgt);
							continue;
						}
						blur_texel(tx, X, Y, wgt, channels, normalize_blur, dst);
						tx.dirty = tx.unsaved = true;
						continue;
					}
					// draw / erase: toward the stroke's strongest so far over what was there when it began
					float &acc = tl.w[li];
					if (wgt <= acc) {
						continue;
					}
					acc = wgt;
					const uint8_t *base = &tl.before[li * 4];
					if (normal == HewnDock::TN_HEIGHT) {
						if (tl.height.empty()) {
							tl.height.resize(tl.w.size());
						}
						tl.height[li] = { tip_radius * Math::sqrt(texel_area * c.w * c.w * c.w), tip_strength };
						auto &rect = changed[{ ps.target, tile }];
						const Rect2i pixel(X, Y, 1, 1);
						rect = rect.has_area() ? rect.merge(pixel) : pixel;
						continue;
					}
					if (normal >= 0) {
						const Vector3 n = hw_normal::decode(base);
						Vector3 goal = direction;
						if (normal == HewnDock::TN_STAMP) {
							const Vector3 stamp = hw_normal::decode(col);
							const Vector2 xy(stamp.x, -stamp.y);
							goal = hw_normal::unit(hw_normal::combine(n, frame.project(xy.rotated(angle), xy.length(), stamp.z)));
						}
						hw_normal::write(dst, n.lerp(goal, acc));
						if (tx.layered && tx.detail) dst[3] = MAX(base[3], (uint8_t)std::lround(255.f * acc));
						tx.dirty = tx.unsaved = true;
						continue;
					}
					float bc[4] = { base[0] / 255.0f, base[1] / 255.0f, base[2] / 255.0f, base[3] / 255.0f };
					float out[4];
					if (tp_tool == 1) {
						const bool detail = tx.detail;
						if (detail) {
							out[0] = bc[0];
							out[1] = bc[1];
							out[2] = bc[2];
							out[3] = bc[3] * (1.0f - acc); // (the layer see-through again)
						} else {
							const uint8_t *o = &tx.orig[((size_t)Y * W + X) * 4];
							for (int k = 0; k < 4; k++) {
								out[k] = bc[k] + ((tx.layered ? 0.f : o[k] / 255.0f) - bc[k]) * acc; // (back to the picture as it was loaded)
							}
						}
					} else {
						const float cc[3] = { col.r, col.g, col.b };
						for (int k = 0; k < 3; k++) {
							float r;
							switch (blend) {
								case 1:
									r = bc[k] + cc[k];
									break;
								case 2:
									r = bc[k] - cc[k];
									break;
								case 3:
									r = bc[k] * cc[k];
									break;
								case 4:
									r = MAX(bc[k], cc[k]);
									break;
								case 5:
									r = MIN(bc[k], cc[k]);
									break;
								default:
									r = cc[k];
									break;
							}
							out[k] = bc[k] + (CLAMP(r, 0.0f, 1.0f) - bc[k]) * acc;
						}
						const float ta = blend == 0 ? col.a : MAX(bc[3], col.a); // (a Detail layer: the paint makes it seen)
						out[3] = bc[3] + (ta - bc[3]) * acc;
					}
					for (int k = 0; k < 4; k++) {
						if (dock->tp_mask & (1 << k)) {
							dst[k] = (uint8_t)CLAMP((int)std::lround(out[k] * 255.0f), 0, 255);
						}
					}
					tx.dirty = tx.unsaved = true;
				}
			}
		}
	}
	// Recompute the slope of the stroke's maximum coverage, including earlier
	// dabs bordering a changed texel. Only write inside the painted footprint.
	if (changed.empty()) {
		return;
	}
	const float max_angle = Math::deg_to_rad((float)d->tp_normal_max->get_value()) * (d->tp_normal_invert->is_pressed() ? -1.f : 1.f);
	// Central differences span two texels. Smoothstep's peak derivative is 1.5.
	const float slope_scale = 0.5f / (ftype == 0 && !stamped ? 1.5f : 1.f);
	for (const auto &entry : changed) {
		const int id = entry.first.first;
		auto &tx = tp_tex[id];
		const int columns = (tx.w + TILE - 1) / TILE;
		TPTile::HeightSample sample;
		auto sample_height = [&](int x, int y, const uint8_t **before = nullptr) {
			x = (x + tx.w) % tx.w;
			y = (y + tx.h) % tx.h;
			const auto it = tp_stroke.find({ id, y / TILE * columns + x / TILE });
			if (it == tp_stroke.end() || it->second.height.empty()) {
				return 0.f;
			}
			const int index = (y % TILE) * MIN(TILE, tx.w - x / TILE * TILE) + x % TILE;
			if (before) {
				*before = &it->second.before[index * 4];
				sample = it->second.height[index];
			}
			return it->second.w[index];
		};
		const Rect2i box = entry.second.grow(1);
		for (int y = box.position.y; y < box.get_end().y; ++y) {
			for (int x = box.position.x; x < box.get_end().x; ++x) {
				const uint8_t *base = nullptr;
				if (sample_height(x, y, &base) <= 0.f) {
					continue;
				}
				const float dx = sample_height(x - 1, y) - sample_height(x + 1, y);
				const float dy = sample_height(x, y + 1) - sample_height(x, y - 1);
				uint8_t *dst = &tx.px[(((y + tx.h) % tx.h) * tx.w + (x + tx.w) % tx.w) * 4];
				const float gradient = Math::sqrt(dx * dx + dy * dy);
				const float angle = max_angle * MIN(gradient * sample.radius * slope_scale, MIN(sample.strength, 1.f));
				if (angle == 0.f || gradient == 0.f) {
					memcpy(dst, base, tx.layered ? 4 : 3);
				} else {
					const float scale = Math::sin(angle) / gradient;
					const Vector3 delta(scale * dx, scale * dy, Math::cos(angle));
					hw_normal::write(dst, hw_normal::combine(hw_normal::decode(base), delta));
					if (tx.layered && tx.detail) dst[3] = 255;
				}
			}
		}
		tx.dirty = tx.unsaved = true;
	}
}

// The stroke from where it was to p_pos: dabs at the brush's spacing.
void HewnEditorPlugin::_tp_stroke_to(const Vector2 &p_pos, float p_pressure) {
	const float spacing = dock && dock->tp_spacing ? MAX(1.0f, (float)dock->tp_spacing->get_value()) : 15.0f;
	const float step = MAX(1.0f, tp_radius * spacing * 0.01f);
	const Vector2 d = p_pos - tp_last;
	float len = d.length();
	if (len < 1e-4f) {
		return;
	}
	const Vector2 dir = d / len;
	tp_dir = dir;
	if (tp_tool == 6) {
		_tp_load_stamp();
		if (_tp_continuous_height()) {
			// Include both endpoints of Alt lines. Bound the work rectangle on long diagonals.
			if (tp_left == 0.f) {
				_tp_dab(tp_last, p_pressure, dir);
			}
			const int parts = CLAMP((int)Math::ceil(len / MAX(32.f, tp_radius)), 1, 32768);
			for (int i = 1; i <= parts; ++i) {
				_tp_dab(tp_last.lerp(p_pos, (float)i / parts), p_pressure, dir);
			}
			tp_last = p_pos;
			tp_left = step;
			return;
		}
	}
	Vector2 at = tp_last;
	float left = tp_left;
	while (len >= left) {
		at += dir * left;
		len -= left;
		_tp_dab(at, p_pressure, dir);
		left = step;
	}
	tp_left = left - len;
	tp_last = p_pos;
}

void HewnPaintUndo::add(int index, const PackedByteArray &data) {
	constexpr int64_t limit = 256LL << 20;
	if (resident + data.size() > limit) {
		if (spill.is_null()) {
			spill = FileAccess::create_temp(FileAccess::WRITE_READ, "hewn_paint");
		}
		if (spill.is_valid()) {
			const int64_t offset = spill->get_position();
			if (spill->store_buffer(data)) {
				tiles.push_back({ index, offset, data.size(), {} });
				return;
			}
		}
		// Keep undo working in memory if temporary storage is unavailable.
	}
	bytes += data.size();
	resident += data.size();
	tiles.push_back({ index, 0, data.size(), data });
}

PackedByteArray HewnPaintUndo::read(const Tile &tile) const {
	if (!tile.data.is_empty()) {
		return tile.data;
	}
	spill->seek(tile.offset);
	return spill->get_buffer(tile.length);
}

// Save the changed tiles directly in the history. Compress each pair before advancing
// so a large fill never needs uncompressed copies of the entire result.
void HewnEditorPlugin::_tp_stroke_end() {
	if (tp_painting && !tp_moved && _tp_brush_tool()) {
		_tp_dab(tp_last, 1.0f, Vector2()); // a click uses the view captured at press
	}
	tp_painting = false;
	tp_views.clear();
	if (tp_stroke.empty()) {
		return;
	}
	auto &target = tp_tex[tp_stroke.begin()->first.first];
	if (target.layered) {
		layers_dock->update_paint(target, true);
		tp_stroke.clear();
		return;
	}
	std::map<int, Ref<HewnPaintUndo>> by_tex;
	for (auto &it : tp_stroke) {
		TPTile &tl = it.second;
		const HwPaintTexture &t = tp_tex[tl.tex];
		const int tx = (t.w + TILE - 1) / TILE;
		const int x0 = (tl.tile % tx) * TILE, y0 = (tl.tile / tx) * TILE;
		const int w = MIN(TILE, t.w - x0), h = MIN(TILE, t.h - y0);
		const size_t size = (size_t)w * h * 4;
		PackedByteArray pair;
		pair.resize(2 * size);
		uint8_t *raw = pair.ptrw();
		memcpy(raw, tl.before.data(), size);
		for (int y = 0; y < h; y++) {
			memcpy(raw + size + (size_t)y * w * 4, &t.px[((size_t)(y0 + y) * t.w + x0) * 4], (size_t)w * 4);
		}
		std::vector<uint8_t>().swap(tl.before);
		std::vector<float>().swap(tl.w);
		if (memcmp(raw, raw + size, size) == 0) {
			continue;
		}
		Ref<HewnPaintUndo> &u = by_tex[tl.tex];
		if (u.is_null()) {
			u.instantiate();
			u->tex = tl.tex;
			u->generation = t.generation;
			u->width = t.w;
			u->height = t.h;
		}
		u->add(tl.tile, pair.compress(FileAccess::COMPRESSION_ZSTD));
	}
	tp_stroke.clear();
	if (by_tex.empty()) {
		return;
	}
	static const char *names[7] = { "Texture Paint: Draw", "Texture Paint: Erase", "Texture Paint: Blur", "Texture Paint: Fill", "Texture Paint: Draw", "Texture Paint: Pencil", "Texture Paint: Normal Brush" };
	EditorUndoRedoManager *ur = get_undo_redo();
	MeshInstance3D *mi = tp_mesh();
	ur->create_action(names[CLAMP(tp_tool, 0, 6)], UndoRedo::MERGE_DISABLE, mi ? (Object *)mi : (Object *)this);
	for (auto &bt : by_tex) {
		ur->add_do_method(this, "_tp_undo_apply", bt.second.ptr(), true);
		ur->add_undo_method(this, "_tp_undo_apply", bt.second.ptr(), false);
	}
	ur->commit_action(false);
}

void HewnEditorPlugin::_tp_undo_apply(const Ref<HewnPaintUndo> &p_step, bool p_after) {
	if (p_step.is_null() || p_step->tex < 0 || p_step->tex >= (int)tp_tex.size()) {
		return;
	}
	HwPaintTexture &t = tp_tex[p_step->tex];
	if (p_step->generation != t.generation || (t.px.empty() && (t.source_hash.is_empty() || !FileAccess::file_exists(t.path) || FileAccess::get_sha256(t.path) != t.source_hash))) {
		toast(T("Texture changed on disk. Cannot apply this stroke."), true);
		return;
	}
	if (t.px.empty()) {
		t.texture = ResourceLoader::get_singleton()->load(t.path, "Texture2D");
		if (!read_picture(t)) {
			return;
		}
		t.orig = t.px;
	}
	ERR_FAIL_COND_MSG(t.w != p_step->width || t.h != p_step->height, "Texture size changed since this stroke");
	const int tx = (t.w + TILE - 1) / TILE;
	for (const auto &tile : p_step->tiles) {
		const int x0 = (tile.index % tx) * TILE, y0 = (tile.index / tx) * TILE;
		const int w = MIN(TILE, t.w - x0), h = MIN(TILE, t.h - y0);
		const int size = w * h * 4;
		const PackedByteArray pair = p_step->read(tile).decompress(2 * size, FileAccess::COMPRESSION_ZSTD);
		ERR_FAIL_COND_MSG(pair.size() != 2 * size, "Failed to read texture paint history");
		const uint8_t *src = pair.ptr() + (p_after ? size : 0);
		for (int y = 0; y < h; y++) {
			memcpy(&t.px[((size_t)(y0 + y) * t.w + x0) * 4], src + (size_t)y * w * 4, (size_t)w * 4);
		}
	}
	t.dirty = t.unsaved = true;
	if (!tpaint) {
		_tp_show(p_step->tex); // (and written when the scene is saved)
	}
	update_overlays();
}

// Render vertices can split at hard normals and UV seams. Use source topology when available.
static std::vector<char> fill_region(const HwPaintSurface &ps, HewnMesh3D *mesh, int surface, int seed, int mode) {
	const int count = (int)ps.idx.size() / 3;
	std::vector<char> in(count, 0);
	in[seed] = 1;
	if (mode == HewnDock::TP_TRIANGLE) {
		return in;
	}
	const hewn::SurfaceOut *src = nullptr;
	if (mesh) {
		for (const auto &s : mesh->get_shown_build().surfaces) {
			if (s.indices.empty()) {
				continue;
			}
			if (surface > 0) {
				--surface;
				continue;
			}
			if (s.src_face.size() == ps.pos.size() && s.src_corner.size() == ps.pos.size() && s.indices == ps.idx) {
				src = &s;
			}
			break;
		}
	}
	if (mode == HewnDock::TP_FACE) {
		if (!src) {
			return in; // A triangle mesh carries no larger source face.
		}
		const int face = src->src_face[ps.idx[3 * seed]];
		for (int t = 0; t < count; ++t) {
			in[t] = src->src_face[ps.idx[3 * t]] == face;
		}
		return in;
	}

	std::vector<int> vertex(ps.pos.size());
	std::map<Vector3, int> positions;
	for (int i = 0; i < (int)vertex.size(); ++i) {
		if (src) {
			vertex[i] = mesh->get_shown_data().faces[src->src_face[i]].v[src->src_corner[i]];
		} else {
			vertex[i] = positions.emplace(ps.pos[i], (int)positions.size()).first->second;
		}
	}
	struct Side {
		int a, b, tri;
	};
	auto side = [&](int t, int k) {
		int a = ps.idx[t * 3 + k], b = ps.idx[t * 3 + (k + 1) % 3];
		if (vertex[a] > vertex[b]) {
			std::swap(a, b);
		}
		return Side{ a, b, t };
	};
	std::map<std::pair<int, int>, std::vector<Side>> edges;
	for (int t = 0; t < count; ++t) {
		for (int k = 0; k < 3; ++k) {
			const Side e = side(t, k);
			edges[{ vertex[e.a], vertex[e.b] }].push_back(e);
		}
	}
	std::vector<int> stack = { seed };
	while (!stack.empty()) {
		const int t = stack.back();
		stack.pop_back();
		for (int k = 0; k < 3; ++k) {
			const Side e = side(t, k);
			for (const Side &o : edges[{ vertex[e.a], vertex[e.b] }]) {
				if (in[o.tri]) {
					continue;
				}
				if (mode == HewnDock::TP_ISLAND && (ps.uv[e.a].distance_squared_to(ps.uv[o.a]) > 1e-6f ||
						ps.uv[e.b].distance_squared_to(ps.uv[o.b]) > 1e-6f)) {
					continue;
				}
				in[o.tri] = 1;
				stack.push_back(o.tri);
			}
		}
	}
	return in;
}

void HewnEditorPlugin::_tp_fill(Camera3D *p_cam, const Vector2 &p_pos) {
	tp_stroke.clear();
	for (const auto &view : tp_views) {
		_tp_fill_view(p_cam, p_pos, view.mirror);
	}
	_tp_stroke_end();
}

void HewnEditorPlugin::_tp_fill_view(Camera3D *p_cam, const Vector2 &p_pos, const Transform3D &mirror) {
	int si, tri;
	Vector3 bary;
	if (!_tp_hit(p_cam, p_pos, si, tri, bary, mirror) || tp_surf[si].target < 0 ||
			(tp_first_target >= 0 && tp_surf[si].target != tp_first_target)) {
		return;
	}
	const HwPaintSurface &ps = tp_surf[si];
	HwPaintTexture &tx = tp_tex[ps.target];
	if (!tx.layered && !paint_in_place(tx.path, dock->tp_mask)) {
		return;
	}
	const int nt = (int)ps.idx.size() / 3;
	const int mode = dock->tp_region->get_selected();
	const int pad = (int)dock->tp_padding->get_value();
	const Color col = dock && dock->tp_color ? dock->tp_color->get_pick_color() : Color(0, 0, 0);
	const float a = CLAMP(tp_strength, 0.0f, 1.0f);
	const int W = tx.w, H = tx.h, tiles_x = (W + TILE - 1) / TILE;
	auto paint = [&](int X, int Y, float weight) {
		TPTile &tl = _tp_tile(ps.target, (Y / TILE) * tiles_x + X / TILE);
		const int tw = MIN(TILE, W - (X / TILE) * TILE);
		// Repeated coverage uses the same original texel and weight.
		const uint8_t *base = &tl.before[((size_t)(Y % TILE) * tw + (X % TILE)) * 4];
		uint8_t *dst = &tx.px[((size_t)Y * W + X) * 4];
		const float cc[4] = { col.r, col.g, col.b, col.a };
		for (int k = 0; k < 4; k++) {
			if (dock->tp_mask & (1 << k)) {
				dst[k] = (uint8_t)CLAMP((int)std::lround((base[k] / 255.0f + (cc[k] - base[k] / 255.0f) * weight) * 255.0f), 0, 255);
			}
		}
	};
	if (mode == HewnDock::TP_COLOR) {
		const Vector2 uv = ps.uv[ps.idx[tri * 3]] * bary.x + ps.uv[ps.idx[tri * 3 + 1]] * bary.y + ps.uv[ps.idx[tri * 3 + 2]] * bary.z;
		if (!uv.is_finite()) {
			return;
		}
		const int seed = (int)Math::fposmod(Math::floor(uv.y), (float)H) * W + (int)Math::fposmod(Math::floor(uv.x), (float)W);
		// With alpha alone enabled, RGB cannot provide a flood boundary.
		const int channels = (dock->tp_mask == 8 || dock->tp_include_alpha->is_pressed()) ? 4 : 3;
		const int tolerance = (int)dock->tp_threshold->get_value();
		// Later reflected seeds must see the image before any of the fills.
		std::vector<const uint8_t *> originals;
		if (!tp_stroke.empty()) {
			originals.resize(tiles_x * ((H + TILE - 1) / TILE));
			for (const auto &entry : tp_stroke) {
				if (entry.second.tex == ps.target) {
					originals[entry.second.tile] = entry.second.before.data();
				}
			}
		}
		auto original = [&](int i) -> const uint8_t * {
			if (!originals.empty()) {
				const int x = i % W, y = i / W;
				const uint8_t *tile = originals[y / TILE * tiles_x + x / TILE];
				if (tile) {
					const int tw = MIN(TILE, W - x / TILE * TILE);
					return tile + 4 * (y % TILE * tw + x % TILE);
				}
			}
			return &tx.px[i * 4];
		};
		const uint8_t *sample = original(seed);
		// Build the mask before painting so every comparison uses the original image.
		std::vector<uint8_t> mask(W * H);
		for (int i = 0; i < W * H; ++i) {
			mask[i] = 1;
			const uint8_t *pixel = original(i);
			for (int k = 0; k < channels; ++k) {
				if ((dock->tp_mask & (1 << k)) && std::abs(pixel[k] - sample[k]) > tolerance) {
					mask[i] = 0;
					break;
				}
			}
		}
		const bool contiguous = dock->tp_contiguous->is_pressed();
		if (contiguous) {
			// Queue one seed per horizontal run on the neighboring rows. No wrapping at image edges.
			std::vector<int> pending = { seed };
			while (!pending.empty()) {
				const int i = pending.back();
				pending.pop_back();
				if (mask[i] != 1) {
					continue;
				}
				const int row = i - i % W;
				int start = i;
				while (start > row && mask[start - 1] == 1) {
					--start;
				}
				for (int j = start; j < row + W && mask[j] == 1; ++j) {
					mask[j] = 2;
					for (int next : { j - W, j + W }) {
						if (next >= 0 && next < W * H && mask[next] == 1 && (j == start || mask[next - 1] != 1)) {
							pending.push_back(next);
						}
					}
				}
			}
		}
		const bool aa = dock->tp_antialias->is_pressed();
		const int selected = contiguous ? 2 : 1;
		for (int i = 0; i < W * H; ++i) {
			const int x = i % W, y = i / W;
			const bool inside = mask[i] == selected;
			float coverage = inside ? 1.0f : 0.0f;
			if (aa) {
				const int neighbors = (mask[x ? i - 1 : i] == selected) + (mask[x + 1 < W ? i + 1 : i] == selected) +
						(mask[y ? i - W : i] == selected) + (mask[y + 1 < H ? i + W : i] == selected);
				coverage = coverage * 0.5f + neighbors * 0.125f;
			}
			if (coverage > 0) {
				paint(x, y, a * coverage);
			}
		}
		tx.dirty = tx.unsaved = true;
		return;
	}
	const auto in = fill_region(ps, Object::cast_to<HewnMesh3D>(tp_mesh()), si, tri, mode);
	for (int t = 0; t < nt; t++) {
		if (!in[t]) {
			continue;
		}
		const Vector2 t0 = ps.uv[ps.idx[t * 3]], t1 = ps.uv[ps.idx[t * 3 + 1]], t2 = ps.uv[ps.idx[t * 3 + 2]];
		const float det = (t1 - t0).cross(t2 - t0);
		if (std::fabs(det) < 1e-9f) {
			continue;
		}
		const Vector2 mn = t0.min(t1).min(t2), mx = t0.max(t1).max(t2);
		// Intersect each row of pixel centers with the three inward half-planes.
		// A repeated UV triangle can span several tiles. Only a single row span may wrap early.
		const Vector2 points[] = { t0, t1, t2 };
		Vector2 normals[3];
		for (int i = 0; i < 3; ++i) {
			Vector2 d = points[(i + 1) % 3] - points[i];
			normals[i] = Vector2(-d.y, d.x).normalized() * (det > 0 ? 1 : -1);
		}
		const int y0 = (int)std::floor(mn.y) - pad, y1 = (int)std::ceil(mx.y) + pad;
		for (int y = y0; y < y1; ++y) {
			float left = mn.x - pad, right = mx.x + pad;
			for (int i = 0; i < 3; ++i) {
				const Vector2 n = normals[i];
				const float offset = (y + 0.5f - points[i].y) * n.y + pad;
				if (n.x > 0) {
					left = MAX(left, points[i].x - offset / n.x);
				} else if (n.x < 0) {
					right = MIN(right, points[i].x - offset / n.x);
				} else if (offset < 0) {
					right = left - 1;
					break;
				}
			}
			if (right < left) {
				continue;
			}
			const int x0 = (int)std::ceil(left - 0.5f);
			const int x1 = MIN((int)std::floor(right - 0.5f), x0 + W - 1);
			for (int x = x0; x <= x1; ++x) {
				const int X = ((x % W) + W) % W, Y = ((y % H) + H) % H;
				paint(X, Y, a);
			}
		}
	}
	tx.dirty = tx.unsaved = true;
}

// The eyedropper: the picture's color under the mouse (p_second: into the second color).
bool HewnEditorPlugin::_tp_pixel(Camera3D *p_cam, const Vector2 &p_pos, int &r_surface, Vector2 &r_cell) const {
	int si, tri;
	Vector3 b;
	if (!_tp_hit(p_cam, p_pos, si, tri, b) || tp_surf[si].target < 0 || !dock) {
		return false;
	}
	const HwPaintSurface &ps = tp_surf[si];
	r_surface = si;
	r_cell = (ps.uv[ps.idx[tri * 3]] * b.x + ps.uv[ps.idx[tri * 3 + 1]] * b.y + ps.uv[ps.idx[tri * 3 + 2]] * b.z).floor();
	return r_cell.is_finite();
}

void HewnEditorPlugin::_tp_anchor(Camera3D *cam, const Vector2 &at) {
	int si, tri;
	Vector3 b;
	if (_tp_hit(cam, at, si, tri, b) && tp_surf[si].target >= 0) {
		const auto &s = tp_surf[si];
		tp_anchor = s.pos[s.idx[3 * tri]] * b.x + s.pos[s.idx[3 * tri + 1]] * b.y + s.pos[s.idx[3 * tri + 2]] * b.z;
		tp_has_anchor = true;
	}
}

// A screen pixel can cover many texels. Join the endpoints of each visible UV segment
// on the integer pixel grid, splitting at gaps and UV seams.
void HewnEditorPlugin::_tp_pencil_segment(Camera3D *cam, const Vector2 &from, const Vector2 &to) {
	for (const auto &view : tp_views) {
		_tp_pencil_view(cam, from, to, view.mirror);
	}
}

void HewnEditorPlugin::_tp_pencil_view(Camera3D *cam, const Vector2 &from, const Vector2 &to, const Transform3D &mirror) {
	const int steps = CLAMP((int)Math::ceil(from.distance_to(to)), 0, 32768);
	int prev = -1, prev_tri = -1;
	Vector2 first, last;
	auto flush = [&]() {
		if (prev < 0) {
			return;
		}
		const Vector2 d = last - first;
		const int n = (int)MIN(65536.0f, MAX(Math::abs(d.x), Math::abs(d.y)));
		if (tp_tool == 6 && dock->tp_normal_mode->get_selected() == HewnDock::TN_MOTION && from == to) {
			return;
		}
		const Vector3 direction = _tp_pixel_direction(cam, prev, prev_tri, to - from, mirror);
		_tp_pencil_cell(prev, first, direction);
		for (int j = 1; j <= n; ++j) {
			_tp_pencil_cell(prev, first.lerp(last, (float)j / n).round(), direction);
		}
	};
	for (int i = 0; i <= steps; ++i) {
		int si, tri;
		Vector3 b;
		if (!_tp_hit(cam, from.lerp(to, (float)i / MAX(steps, 1)), si, tri, b, mirror) || tp_surf[si].target < 0) {
			flush();
			prev = -1;
			continue;
		}
		const auto &s = tp_surf[si];
		const Vector2 cell = (s.uv[s.idx[tri * 3]] * b.x + s.uv[s.idx[tri * 3 + 1]] * b.y + s.uv[s.idx[tri * 3 + 2]] * b.z).floor();
		if (!cell.is_finite()) {
			flush();
			prev = -1;
			continue;
		}
		if (si != prev || tri != prev_tri) {
			int shared = 0;
			if (si == prev) {
				for (int k = 0; k < 3; ++k) {
					const int a = s.idx[tri * 3 + k];
					for (int j = 0; j < 3; ++j) {
						const int o = s.idx[prev_tri * 3 + j];
						if (s.pos[a] == s.pos[o] && s.uv[a].distance_squared_to(s.uv[o]) <= 1e-6f) {
							++shared;
							break;
						}
					}
				}
			}
			flush();
			first = shared >= 2 ? last : cell;
		}
		prev = si;
		prev_tri = tri;
		last = cell;
	}
	flush();
}

void HewnEditorPlugin::_tp_pencil(Camera3D *p_cam, const Vector2 &p_at) {
	_tp_pencil_segment(p_cam, p_at, p_at);
}

void HewnEditorPlugin::_tp_pencil_cell(int si, const Vector2 &cell, const Vector3 &direction) {
	const int id = tp_surf[si].target;
	if ((tp_first_target >= 0 && id != tp_first_target) || (!tp_tex[id].layered && !paint_in_place(tp_tex[id].path, _tp_write_mask()))) {
		return;
	}
	HwPaintTexture &t = tp_tex[id];
	const int x = (int)Math::fposmod(cell.x, (float)t.w), y = (int)Math::fposmod(cell.y, (float)t.h);
	const Color color = dock->tp_color->get_pick_color();
	uint8_t *pixel = &t.px[((size_t)y * t.w + x) * 4];
	_tp_tile(id, (y / TILE) * ((t.w + TILE - 1) / TILE) + x / TILE);
	if (tp_tool == 6) {
		hw_normal::write(pixel, direction);
		if (t.layered && t.detail) pixel[3] = 255;
		t.dirty = t.unsaved = true;
		return;
	}
	for (int k = 0; k < 4; k++) {
		if (dock->tp_mask & (1 << k)) {
			pixel[k] = (uint8_t)CLAMP((int)std::lround(color[k] * 255.0f), 0, 255);
		}
	}
	t.dirty = t.unsaved = true;
}

bool HewnEditorPlugin::_tp_pick(Camera3D *p_cam, const Vector2 &p_pos, bool p_second) {
	int si;
	Vector2 cell;
	if (!_tp_pixel(p_cam, p_pos, si, cell)) {
		return false;
	}
	const HwPaintTexture &tx = tp_tex[tp_surf[si].target];
	const int X = (int)Math::fposmod(cell.x, (float)tx.w), Y = (int)Math::fposmod(cell.y, (float)tx.h);
	const uint8_t *p = &tx.px[((size_t)Y * tx.w + X) * 4];
	const Color c(p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, 1.0f);
	ColorPickerButton *to = p_second ? dock->tp_color2 : dock->tp_color;
	if (to) {
		to->set_pick_color(c);
	}
	return true;
}

// ------------------------------------------------------------------ showing, writing

void HewnEditorPlugin::_tp_show(int p_tex) {
	HwPaintTexture &t = tp_tex[p_tex];
	t.dirty = false;
	if (t.layered) {
		if (tp_painting) layers_dock->update_paint(t, false);
		return;
	}
	if (t.texture.is_null() || t.px.empty()) {
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	const RID nt = rs->texture_2d_create(make_image(t.px, t.w, t.h));
	rs->texture_replace(t.texture->get_rid(), nt); // (the material keeps its texture; what it shows is the painting)
}

void HewnEditorPlugin::_tp_flush() {
	MeshInstance3D *mi = tp_mesh();
	if (mi && !tp_painting && tp_surf_key != _tp_target_key(mi)) {
		dock->_tp_slots();
		tp_has_anchor = false;
		_tp_prepare(false);
		update_overlays();
	}
	for (int i = 0; i < (int)tp_tex.size(); i++) {
		if (tp_tex[i].dirty) {
			_tp_show(i);
		}
	}
}

bool HewnEditorPlugin::_tp_save(int p_tex) {
	HwPaintTexture &t = tp_tex[p_tex];
	if (t.layered || !t.unsaved || t.px.empty()) {
		return true;
	}
	if (!writable_picture(t.path)) {
		return false;
	}
	const Ref<Image> img = make_image(t.px, t.w, t.h);
	String saved_hash;
	if (t.source_hash.is_empty() || !save_picture(img, t.path, t.source_hash, &saved_hash)) {
		const bool conflict = t.source_hash.is_empty() || !FileAccess::file_exists(t.path) || FileAccess::get_sha256(t.path) != t.source_hash;
		if (conflict || !tpaint) {
			const String name = t.path.get_file().get_basename() + "_recovered.png";
			String copy = unused_path(t.path.get_base_dir().path_join(name));
			if (!save_picture(img, copy)) {
				copy = unused_path(String("user://").path_join(name));
				if (!save_picture(img, copy)) {
					copy = String();
				}
			}
			if (!copy.is_empty()) {
				const String message = vformat(T("Could not replace %s. Painted copy saved to %s"), t.path, ProjectSettings::get_singleton()->globalize_path(copy));
				toast(message, true);
				UtilityFunctions::push_warning(message);
				t.unsaved = false;
				return false;
			}
		}
		toast(vformat(T("Texture Paint: could not write %s"), t.path), true);
		return false;
	}
	t.source_hash = saved_hash;
	t.unsaved = false;
	PackedStringArray files;
	files.push_back(t.path);
	EditorInterface::get_singleton()->get_resource_filesystem()->reimport_files(files);
	t.dirty = tpaint; // (the import shows the file: the painting over it again)
	return true;
}

void HewnEditorPlugin::tp_save_all() {
	for (int i = 0; i < (int)tp_tex.size(); i++) {
		_tp_save(i);
		if (!tpaint && tp_surf.empty() && !tp_tex[i].unsaved) {
			tp_tex[i].release();
		}
	}
}

void HewnEditorPlugin::_save_external_data() {
	tp_save_all();
}

// A save: Rigging / Weight Paint show the skeleton at rest (show_rest_only) - the scene gets it as it was, the rest shown
// again after the save.
void HewnEditorPlugin::_apply_changes() {
	bool any = false;
	if (rig) {
		if (Skeleton3D *s = rig_skeleton()) {
			s->set_show_rest_only(rig_rest_was);
			any = true;
		}
	}
	if (wpaint) {
		if (Skeleton3D *s = wp_skeleton()) {
			s->set_show_rest_only(wp_rest_was);
			any = true;
		}
	}
	if (any) {
		callable_mp(this, &HewnEditorPlugin::_rest_again).call_deferred();
	}
}

void HewnEditorPlugin::_rest_again() {
	if (rig) {
		if (Skeleton3D *s = rig_skeleton()) {
			s->set_show_rest_only(true);
		}
	}
	if (wpaint) {
		if (Skeleton3D *s = wp_skeleton()) {
			s->set_show_rest_only(true);
		}
	}
}

// ------------------------------------------------------------------ the stamp and the stencil

void HewnEditorPlugin::_tp_load_stamp() {
	if (!dock) {
		return;
	}
	const bool normal_stamp = tp_tool == 6 && dock->tp_normal_mode->get_selected() == HewnDock::TN_STAMP;
	auto *picker = normal_stamp ? dock->tp_normal_stamp : dock->tp_stamp;
	Ref<Texture2D> st = picker ? Ref<Texture2D>(picker->get_edited_resource()) : Ref<Texture2D>();
	const uint64_t sid = st.is_valid() ? (st->get_instance_id() << 1) | uint64_t(normal_stamp) : 0;
	if (sid != tp_stamp_id) {
		tp_stamp_id = sid;
		tp_stamp_w = tp_stamp_h = 0;
		tp_stamp_px.clear();
		// Imported normal maps can lose the blue and alpha channels.
		Ref<Image> img;
		if (st.is_valid()) {
			if (normal_stamp && writable_picture(st->get_path())) {
				img = Image::load_from_file(ProjectSettings::get_singleton()->globalize_path(st->get_path()));
			}
			if (img.is_null()) {
				img = st->get_image();
			}
		}
		if (image_pixels(img, tp_stamp_px, tp_stamp_w, tp_stamp_h)) {
			tp_stamp_alpha = false;
			for (size_t i = 3; i < tp_stamp_px.size(); i += 4) {
				if (tp_stamp_px[i] < 250) {
					tp_stamp_alpha = true; // (a picture with see-through parts: its alpha is the shape)
					break;
				}
			}
		} else {
			tp_stamp_w = tp_stamp_h = 0;
		}
	}
	Ref<Texture2D> sc = dock->tp_stencil ? Ref<Texture2D>(dock->tp_stencil->get_edited_resource()) : Ref<Texture2D>();
	const uint64_t cid = sc.is_valid() ? sc->get_instance_id() : 0;
	if (cid != tp_stencil_id) {
		tp_stencil_id = cid;
		tp_stencil_px.clear();
		if (!(sc.is_valid() && image_pixels(sc->get_image(), tp_stencil_px, tp_stencil_w, tp_stencil_h))) {
			tp_stencil_w = tp_stencil_h = 0;
		}
		tp_stencil_placed = false;
	}
}

String HewnEditorPlugin::tp_status() const {
	if (dock->_tp_property().is_empty()) {
		return T("No 2D textures");
	}
	if (tp_new_pending) {
		return T("Click a material to create a texture (Esc or RMB to cancel)");
	}
	String s = T("Texture Paint") + ": " + dock->tp_into->get_text();
	bool uv1 = false, uv2 = false;
	for (const auto &ps : tp_surf) {
		if (ps.target >= 0) {
			(ps.uv2 ? uv2 : uv1) = true;
		}
	}
	s += uv1 && uv2 ? " (UV1/UV2)" : uv2 ? " (UV2)" : uv1 ? " (UV1)" : "";
	std::vector<int> seen;
	for (const HwPaintSurface &ps : tp_surf) {
		if (ps.target >= 0 && std::find(seen.begin(), seen.end(), ps.target) == seen.end()) {
			seen.push_back(ps.target);
		}
	}
	if (seen.empty()) {
		s += String("  ") + T("New or paint to create a texture");
	} else {
		const HwPaintTexture &t = tp_tex[seen[0]];
		if (t.layered) return s + "  " + (layers_dock->editing_mask() ? T("Mask") : T("Layers"));
		s += vformat("  %s %dx%d", t.path.get_file(), t.w, t.h);
		if (seen.size() > 1) {
			s += vformat(T(" (+%d more)"), (int)seen.size() - 1);
		}
	}
	return s;
}
