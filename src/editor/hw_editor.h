// Hewn editor: plugin, viewport gizmo, docks.
#pragma once

#include <functional>
#include <memory>
#include <unordered_map>

#include "../hewn_mesh.h"
#include "../hw_curve.h"

namespace hewn::unwrap { struct Packing; }
namespace hw_editor {
struct TriBVH;
}
void hw_gizmo_clear_cache();
// How the edited mesh is drawn (Editor Settings > Hewn > Viewport).
struct HwMeshStyle {
	godot::Color vert = godot::Color(0, 0, 0, 1);
	godot::Color vert_sel = godot::Color::hex(0xff7900ff);
	godot::Color edge = godot::Color(0, 0, 0, 1);
	godot::Color edge_sel = godot::Color::hex(0xff9900ff);
	godot::Color face_sel = godot::Color::hex(0xffa30033);
	float vert_size = 5.0f;
	godot::Color origin = godot::Color(1.0f, 0.55f, 0.1f, 1.0f); // the objects' origins (dots)
	float origin_size = 7.0f; // (diameter, pixels)
	// the Shading menu's Single Color: its color (a face turned to the view shows it a bit darker), the light
	// fixed in the world (turned about Y) instead of following the view
	godot::Color single = godot::Color::hex(0xc5c7c9ff);
	bool world_light = false;
	float world_light_angle = 0.0f;
	// Single Color's cavity: ridges lighter, valleys darker; found in the world (the depth around), on the screen
	// (the normals around) or both
	bool cavity = false;
	float cavity_ridge = 1.0f;
	float cavity_valley = 1.0f;
	int cavity_type = 1; // 0 world, 1 screen, 2 both
};
HwMeshStyle &hw_mesh_style();

#include <array>
#include <map>
#include <set>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/skin.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/animation.hpp>
#include <godot_cpp/classes/animation_player.hpp>
#include <godot_cpp/classes/skeleton3d.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/accept_dialog.hpp>
#include <godot_cpp/classes/check_box.hpp>
#include <godot_cpp/classes/curve.hpp>
#include <godot_cpp/classes/curve3d.hpp>
#include <godot_cpp/classes/path3d.hpp>
#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/color_picker_button.hpp>
#include <godot_cpp/classes/confirmation_dialog.hpp>
#include <godot_cpp/classes/editor_spin_slider.hpp>
#include <godot_cpp/classes/texture_rect.hpp>
#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/editor_dock.hpp>
#include <godot_cpp/classes/editor_file_dialog.hpp>
#include <godot_cpp/classes/editor_node3d_gizmo.hpp>
#include <godot_cpp/classes/editor_node3d_gizmo_plugin.hpp>
#include <godot_cpp/classes/editor_export_platform.hpp>
#include <godot_cpp/classes/editor_export_plugin.hpp>
#include <godot_cpp/classes/editor_plugin.hpp>
#include <godot_cpp/classes/editor_inspector_plugin.hpp>
#include <godot_cpp/classes/editor_resource_picker.hpp>
#include <godot_cpp/classes/h_flow_container.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/h_slider.hpp>
#include <godot_cpp/classes/item_list.hpp>
#include <godot_cpp/classes/h_split_container.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/text_edit.hpp>
#include <godot_cpp/classes/popup_menu.hpp>
#include <godot_cpp/classes/popup_panel.hpp>
#include <godot_cpp/classes/menu_button.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/grid_container.hpp>
#include <godot_cpp/classes/panel_container.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/spin_box.hpp>
#include <godot_cpp/classes/tab_container.hpp>
#include <godot_cpp/classes/tree.hpp>
#include <godot_cpp/classes/v_box_container.hpp>

#include <unordered_set>

namespace hw_bones {
struct BoneShape;
}

namespace godot {

class HewnScatter3D;
class HewnBuilding3D;

class HewnEditorPlugin;
class HewnTextureBrowser;
class HewnLayersDock;
class HewnPrefabBrowser;

// ------------------------------------------------------------------ gizmo

class HewnGizmoPlugin : public EditorNode3DGizmoPlugin {
	GDCLASS(HewnGizmoPlugin, EditorNode3DGizmoPlugin)

	Ref<ShaderMaterial> line_material;
	Ref<ShaderMaterial> point_material;
	Ref<ShaderMaterial> face_material;

protected:
	static void _bind_methods() {}

public:
	HewnEditorPlugin *plugin = nullptr;

	bool _has_gizmo(Node3D *p_node) const override;
	String _get_gizmo_name() const override;
	int32_t _get_priority() const override;
	void _redraw(const Ref<EditorNode3DGizmo> &p_gizmo) override;

	HewnGizmoPlugin();
};

// Outlines and click targets of overlays, entities and triggers (hw_entity_gizmo.cpp).
class HewnEntityGizmoPlugin : public EditorNode3DGizmoPlugin {
	GDCLASS(HewnEntityGizmoPlugin, EditorNode3DGizmoPlugin)

protected:
	static void _bind_methods() {}

public:
	bool _has_gizmo(Node3D *p_node) const override;
	String _get_gizmo_name() const override;
	int32_t _get_priority() const override;
	void _redraw(const Ref<EditorNode3DGizmo> &p_gizmo) override;
	// an overlay's control points
	String _get_handle_name(const Ref<EditorNode3DGizmo> &p_gizmo, int32_t p_handle_id, bool p_secondary) const override;
	Variant _get_handle_value(const Ref<EditorNode3DGizmo> &p_gizmo, int32_t p_handle_id, bool p_secondary) const override;
	void _set_handle(const Ref<EditorNode3DGizmo> &p_gizmo, int32_t p_handle_id, bool p_secondary, Camera3D *p_camera, const Vector2 &p_screen_pos) override;
	void _commit_handle(const Ref<EditorNode3DGizmo> &p_gizmo, int32_t p_handle_id, bool p_secondary, const Variant &p_restore, bool p_cancel) override;

	HewnEntityGizmoPlugin();
};

// ------------------------------------------------------------------ hotspot atlas canvas (the Hotspot tab)

class HewnCommands;
class HewnDock;

// The atlas' image with its cells (the Hotspot Atlas panel). A click in a cell cuts it across the whole image (Ctrl:
// that cell only), the cut across the way the mouse last went; a drag moves the cell, a drag on a cut moves the cut, on a
// corner resizes the cell; Shift + drag (or a drag on nothing): a new cell. The round button in a cell's middle: what
// faces it is for (any, upwards, floor, ceiling). X / Delete: the cut or the cell under the mouse away. Wheel: zoom,
// middle button: pan. As a palette (Choose Hotspot): a click picks a cell.
class HewnHotspotCanvas : public Control {
	GDCLASS(HewnHotspotCanvas, Control)

protected:
	static void _bind_methods() {}
	void _notification(int p_what);

public:
	enum HitKind {
		HIT_NONE,
		HIT_EMPTY, // in the image, in no cell
		HIT_BODY,
		HIT_BUTTON, // the round button in its middle
		HIT_CUT, // a side of a cell (a cut when cells are on both sides of it)
		HIT_CORNER,
	};
	struct Hit {
		HitKind kind = HIT_NONE;
		int cell = -1;
		bool vertical = false; // (a side / cut: the line goes down the image)
		float at = 0.0f, from = 0.0f, to = 0.0f; // (the line's place, its extent: 0..1)
		bool shared = false; // (cells on both sides: a cut)
		int corner = 0; // (0 top left, 1 top right, 2 bottom right, 3 bottom left)
	};
	HewnDock *dock = nullptr;
	int atlas_hover = -1, model_hover = -1;
	uint64_t model_control = 0;
	void set_atlas_hover(int p_cell);
	void set_model_hover(int p_cell);
	bool palette = false; // (only picking a cell: the Choose Hotspot popup)
	Vector2 mouse;
	bool hover = false;
	float zoom = 1.0f; // (screen pixels per image pixel: not the panel's size - it shows more or less of it)
	Vector2 pan;
	bool panning = false;
	uint64_t fitted = 0; // (the atlas and image fitted in last: a new one is fitted in once)
	void fit(); // the whole image in view
	void fit_if_new();
	// a press of the left button: a click, or a drag of what it was on
	Hit press;
	Vector2 press_pos;
	bool press_shift = false, press_ctrl = false;
	bool dragging = false;
	Array drag_before; // (the atlas before the drag: one undo step for it)
	Rect2 drag_cell0;
	Vector2 new_a, new_b; // (a new cell being drawn, 0..1)
	bool drawing = false;
	Rect2 image_rect() const;
	Vector2 to_uv(const Vector2 &p_pos) const;
	Vector2 to_screen(const Vector2 &p_uv) const;
	float snap(float p_uv, bool p_along_x) const; // (to the step, when snapping is on)
	Hit hit_test(const Vector2 &p_pos) const;
	bool cut_vertical(const Rect2 &p_cell) const; // (a cut a click would make goes down the image)
	void _gui_input(const Ref<InputEvent> &p_event) override;
};

// ------------------------------------------------------------------ UV canvas

struct HwProfPlace; // (hw_profile3d.cpp)
struct HwSizeHandle;

class HewnDragField;
class HewnUVCanvas : public Control {
	GDCLASS(HewnUVCanvas, Control)
	friend class HewnCommands;
	void prepare_u_menu();

public:
	enum UVMode {
		UV_VERTEX = 1,
		UV_EDGE = 2,
		UV_FACE = 3,
	};
	enum Xform {
		XF_NONE,
		XF_MOVE,
		XF_ROTATE,
		XF_SCALE,
	};

private:
	Vector2 pan = Vector2(40, 40);
	float zoom = 220.0f;
	bool panning = false;
	Vector2 drag_last;
	Vector2 mouse;
	// The UV selection: face corners, (face << 32) | corner. Dropped when the mesh
	// changes shape.
	std::set<uint64_t> sel;
	uint64_t mesh_key = 0;
	// a press: a click, a drag of the selection (tweak) or a box
	bool pressed = false;
	Vector2 press_pos;
	bool press_shift = false, press_ctrl = false;
	bool boxing = false;
	// G / R / S
	Xform xf = XF_NONE;
	bool xf_tweak = false;
	int xf_axis = -1; // -1 free, 0 U, 1 V
	Vector2 xf_mouse0, xf_pivot;
	std::vector<std::pair<uint64_t, Vector2>> xf_start;
	String xf_info;
	String xf_typed; // (a value typed while it runs: 90 after R, 0.5 after G X)
	bool xf_snapped = false; // G snapped onto a UV vertex / edge (its mark is drawn there)
	Vector2 xf_snap_uv;
	int xf_snap_kind = 0;
	Button *mode_buttons[4] = {};
	Button *snap_button = nullptr; // the viewport's snapping options, here too
	void on_snap_button();
	CheckBox *sync_check = nullptr;
	OptionButton *channel_button = nullptr;
	void _on_channel(int p_index);

	Vector2 to_screen(const Vector2 &uv) const { return pan + uv * zoom; }
	Vector2 to_uv(const Vector2 &p) const { return (p - pan) / zoom; }
	HewnMesh3D *_mesh();
	std::vector<int> _shown_faces(HewnMesh3D *p_n) const;
	Vector2 _loop_uv(HewnMesh3D *p_n, int p_face, int p_corner) const;
	void _set_loop_uv(HewnMesh3D *p_n, int p_face, int p_corner, const Vector2 &p_uv);
	void _sticky(HewnMesh3D *p_n, const std::vector<int> &p_faces, std::set<uint64_t> &r_loops) const;
	bool _pick(HewnMesh3D *p_n, const Vector2 &p_pos, std::set<uint64_t> &r_loops) const;
	bool _pick_kind(HewnMesh3D *p_n, const Vector2 &p_pos, int p_kind, std::set<uint64_t> &r_loops) const;
	void _on_uv_mode_button(int p_mode);
	void _box_select(HewnMesh3D *p_n, const Rect2 &p_rect, bool p_remove);
	std::vector<std::vector<int>> _islands(HewnMesh3D *p_n, const std::vector<int> &p_faces) const;
	void _select_linked(HewnMesh3D *p_n, bool p_under_mouse);
	bool _face_selected(HewnMesh3D *p_n, int p_face) const;
	std::vector<uint64_t> _selected_loops(HewnMesh3D *p_n) const;
	void _start_xf(Xform p_kind, bool p_tweak);
	void _update_xf(bool p_ctrl);
	void _end_xf(bool p_apply);
	void _apply_simple(int p_what); // rotate 90 / flip U / flip V / fit / weld around the selection
	void _pack(bool p_pack);
	Vector2 _grid() const;
	Vector2 _pixel_extent(HewnMesh3D *n) const;
	HewnDragField *uv_step = nullptr;
	void _step_changed(double value);
	Button *resolution_button = nullptr, *pack_resolution = nullptr;
	PopupPanel *resolution_popup = nullptr;
	CheckBox *resolution_auto = nullptr;
	SpinBox *resolution_width = nullptr, *resolution_height = nullptr;
	Vector2i manual_size = Vector2i(256, 256);
	bool auto_size = true;
	Vector2i _resolution(HewnMesh3D *n, Vector2 &tiling) const;
	void _refresh_resolution();
	void _open_resolution(Button *anchor);
	void _set_auto_size(bool enabled);
	void _size_changed(double value);
	void _resolution_changed();
	Vector2 xf_anchor;
	Ref<Texture2D> _texture(HewnMesh3D *p_n, Vector2 &r_tiling) const;
	// (hw_uv_ops.cpp)
	mutable uint64_t islands_key = 0;
	mutable std::vector<std::vector<int>> islands_all; // (all the faces' UV islands, while the mesh stays the same)
	const std::vector<std::vector<int>> &_all_islands(HewnMesh3D *p_n) const;
	std::vector<int> _op_faces(HewnMesh3D *p_n) const; // the faces an operation works on: the selected ones, else all shown
	void _write_layout(HewnMesh3D *p_n, const std::map<int, std::vector<Vector2>> &p_layout);
	std::vector<int> _similar_groups(HewnMesh3D *p_n, const std::vector<std::vector<int>> &p_islands) const; // (a group per island, -1: alone)
	void _hide(int p_how); // 0 the selected, 1 all but the selected, 2 all again
	PopupMenu *u_menu = nullptr;
	HSlider *stretch_slider = nullptr;
	CheckBox *density_check = nullptr;
	SpinBox *density_field = nullptr;
	void _on_stretch_opacity(double p_value);
	void _on_u_menu(int p_id);
	Button *sync_button = nullptr;
	void _on_sync_button(bool p_on);
	void _commit_selection(HewnMesh3D *n, const std::set<uint64_t> &before);
	void _restore_uv_selection(uint64_t id, int uv_channel, const PackedInt64Array &loops);
	void _sync_to_3d(HewnMesh3D *p_n); // (sync on: the UV selection is the viewport's, in its element mode)
	uint64_t synced_key = 0; // (the viewport's selection as the UV one last made it: not made again from it then)
	static uint64_t _sel3d_key(HewnMesh3D *p_n, int p_mode);
	uint64_t seen_key = 0; // (the mesh, its revision and selection as last drawn: changed -> drawn again)
	// Pack's options, after a pack (bottom left): changing one packs again in place of the last one
	PanelContainer *pack_panel = nullptr;
	CheckBox *pack_snap_check = nullptr;
	bool pack_snap = false;
	CheckBox *pack_rotate_check = nullptr, *pack_scale_check = nullptr;
	CheckBox *pack_contour_check = nullptr, *pack_quarter_check = nullptr, *pack_pixels_check = nullptr;
	SpinBox *pack_quality_field = nullptr;
	bool pack_contour = false, pack_quarter = false, pack_pixels = false;
	int pack_quality = 3;
	bool pack_has_pins = false;
	Label *pack_quality_label = nullptr, *pack_density_spacer = nullptr;
	float pack_pixel_margin = 4;
	void _pin(bool p_on);
	void _live_unwrap(HewnMesh3D *n);
	void _unwrap_options(const String &op);
	ConfirmationDialog *unwrap_dialog = nullptr;
	bool live_unwrap = true;
	SpinBox *pack_margin_field = nullptr;
	int64_t pack_version = -1;
	uint64_t pack_mesh = 0;
	void _show_pack_panel();
	void _on_pack_option(double p_unused);
	void _on_pack_toggle(bool p_unused);

protected:
	static void _bind_methods();

public:
	HewnEditorPlugin *plugin = nullptr;
	int uv_mode = UV_FACE;
	int uv_mask = 1 << UV_FACE; // (the modes on together: Shift+1 / 2 / 3, Shift+click on their buttons)
	Button *get_snap_button() const { return snap_button; }
	int snap_lit = -1; // (the snapping button's look: snapping on / off)
	bool transforming() const { return xf != XF_NONE; }
	bool has_uv_mode(int p_mode) const { return (uv_mask & (1 << p_mode)) != 0; }
	int channel = 0; // which UVs are edited: 0 UV, 1 UV2 (the second channel: lightmaps, masks)
	int grid_div = -1; // -1 follows the UV snap step, 0 uses texture pixels
	bool show_texture = true;
	bool sync_selection = false; // UV selection follows the 3D one (and the other way round)
	hewn::unwrap::Packing packing(HewnMesh3D *n) const;
	bool pack_rotate = true, pack_scale = true;
	float pack_margin = 0.01f;
	// what is shown: faces hidden here (H, Shift+H, Alt+H), only the islands of the viewport's selection, the texture
	// repeated or once, the stretch of the faces (angle / area) and its opacity, similar islands in colors
	std::set<int> uv_hidden;
	bool isolate_islands = true;
	bool tile_texture = true;
	int stretch_view = 0; // 0 off, 1 angle, 2 area
	float stretch_opacity = 0.6f;
	bool show_similar = false;
	// Pack: at a pixel density (px per meter of the texture) instead of filling the square
	bool pack_density_on = false;
	float pack_density = 128.0f;
	// Fit to a hotspot cell: 0 both ways, 1 its width, 2 its height; uniform: not stretched along one of them
	int fit_mode = 0;
	bool fit_uniform = true;
	void fit_to_cell(const Rect2 &p_cell_uv, const Ref<Material> &p_material);
	void run_uv_op(const String &p_op); // (hw_uv_ops.cpp) unwraps, projections, Quadrify, Relax, align, overlap, similar, fit
	const std::vector<int> *op_faces_override = nullptr; // (MCP: these faces, not the selection's)
	void open_u_menu();

	void build_header(Control *p_parent);
	void set_uv_mode(int p_mode);
	void toggle_uv_mode(int p_mode);
	void on_menu(int p_id);
	void _draw() override;
	void _gui_input(const Ref<InputEvent> &p_event) override;
	void frame_selection();
	void frame_all();
	void _process(double p_delta) override;
	void feed_input(const Ref<InputEvent> &p_event) { _gui_input(p_event); } // (the self-test)
};

// ------------------------------------------------------------------ drag field (Last Operation panel)

class HewnDragField : public LineEdit {
	GDCLASS(HewnDragField, LineEdit)

	double value = 0.0;
	double min_value = -1e9;
	double max_value = 1e9;
	double step = 0.001;
	bool is_int = false;
	bool mixed = false;
	bool pressed = false;
	bool dragging = false;
	double drag_start = 0.0;
	float drag_accum = 0.0f;
	bool typing = false; // entered by a click; until then presses start a drag
	Vector2 press_window_pos;

	void _show();
	void _assign(double p_value, bool p_emit);
	bool _evaluate(const String &p_text, double &r_value) const;

public:
	// A typed number or expression ("0,5", "1/2", "2*3", "sqrt(2)"): decimal commas are points, whole
	// numbers divide as floats.
	static bool eval_expression(const String &p_text, double &r_value);
	// Godot's SpinBox divides whole numbers as whole numbers (1/5 is 0): its typed text goes through
	// eval_expression instead
	static void hook_spinbox(SpinBox *p_spin);

private:
	void _on_submitted(const String &p_text);
	void _on_focus_exited();

protected:
	static void _bind_methods();

public:
	void setup(double p_min, double p_max, double p_step, bool p_int, double p_value);
	bool show_fraction = false;
	double drag_speed = -1.0; // per pixel (< 0: from the step)
	bool wrap_around = false; // past the max it comes back at the min (angles)
	double get_value() const { return value; }
	void set_value(double p_value) { _assign(p_value, true); } // (like a SpinBox)
	void set_value_no_signal(double p_value) { _assign(p_value, false); }
	void set_mixed(bool p_mixed) {
		mixed = p_mixed;
		set_placeholder(mixed ? String::chr(0x2014) : String());
		_show();
	}
	void _gui_input(const Ref<InputEvent> &p_event) override;
	// while dragging: every move / the release, wherever the GUI sends them (an operation run again by the change
	// can take the mouse focus away from the field)
	void _input(const Ref<InputEvent> &p_event) override;
	void _notification(int p_what);
	void _drag_motion(float dx, bool p_shift, bool p_ctrl);
	void _end_press();
	bool is_dragging() const { return dragging; }
	void reset_input() {
		if (!dragging) {
			pressed = false;
			typing = false;
		}
	}
	// fields being dragged now (the edits made meanwhile become one undo step)
	static int drag_count;
	HewnDragField();
	~HewnDragField();
};

// ------------------------------------------------------------------ export (hw_export.cpp)

class HewnExportPlugin : public EditorExportPlugin {
	GDCLASS(HewnExportPlugin, EditorExportPlugin)
	String saved_list;

protected:
	static void _bind_methods();

public:
	String _get_name() const override;
	bool _begin_customize_resources(const Ref<EditorExportPlatform> &, const PackedStringArray &) const override { return true; }
	Ref<Resource> _customize_resource(const Ref<Resource> &resource, const String &path) override;
	bool _begin_customize_scenes(const Ref<EditorExportPlatform> &p_platform, const PackedStringArray &p_features) const override;
	uint64_t _get_customization_configuration_hash() const override;
	Node *_customize_scene(Node *p_scene, const String &p_path) override;
	void _export_file(const String &p_path, const String &p_type, const PackedStringArray &p_features) override;
	void _export_begin(const PackedStringArray &p_features, bool p_is_debug, const String &p_path, uint32_t p_flags) override;
	void _export_end() override;
};

// ------------------------------------------------------------------ revert arrow (hw_revert.cpp)

class HewnRevertButton : public Button {
	GDCLASS(HewnRevertButton, Button)
	ObjectID field;
	Variant def;
	bool shown = false;
	bool field_visible = true;
	void _refresh();
	void _on_pressed();

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	static Variant field_value(Control *p_field);
	bool differs() const;
	void setup(Control *p_field, const Variant &p_default);
	HewnRevertButton();
};

// ------------------------------------------------------------------ main dock

class HewnDock : public EditorDock {
	friend class HewnEditor;
	GDCLASS(HewnDock, EditorDock)
	friend class HewnCommands;
	friend class HewnHotspotCanvas;
	friend class HewnUVCanvas;
	friend class HewnEditorPlugin;
	friend class HewnSelectionPanel;
	friend class HewnMCPServer;
	static void relax_widths(Node *p_node);

	HewnEditorPlugin *plugin = nullptr;
	TabContainer *tabs = nullptr;
	Label *status = nullptr;
	Button *mode_buttons[4] = {};
	Button *snap_target_button = nullptr;
	VBoxContainer *vertex_ops = nullptr;
	VBoxContainer *edge_ops = nullptr;
	VBoxContainer *face_ops = nullptr;
	VBoxContainer *ei_tab_body = nullptr; // the Inspector tab (after UV): the Element Inspector
	VBoxContainer *material_slots = nullptr;
	EditorResourcePicker *material_picker = nullptr;
	Label *material_hint = nullptr;
	ColorPickerButton *color_picker = nullptr;

	// the texture of the selection and its material (hw_matpanel.cpp)
	Label *tex_title = nullptr;
	TextureRect *tex_preview = nullptr;
	VBoxContainer *mat_props = nullptr;
	Button *filter_closest = nullptr;
	Button *filter_linear = nullptr;
	CheckBox *tex_alpha = nullptr;
	CheckBox *tex_vcolor = nullptr;
	// hiding the texture's repeats (hw_tiling.cpp): hexagons, their turns, a big noise
	CheckBox *tile_hex = nullptr, *tile_rot = nullptr, *tile_macro = nullptr;
	Ref<ShaderMaterial> tiling_variation; // (the shown material when it is one: the panel edits its source)
	void _on_tiling(bool p_on, int p_bit);
	void _tiling_apply(const Ref<ShaderMaterial> &p_sm, const Ref<BaseMaterial3D> &p_src, int p_flags);
	void _swap_material(const Ref<Material> &p_from, const Ref<Material> &p_to, EditorUndoRedoManager *p_ur);
	class EditorInspector *mat_inspector = nullptr;
	Button *mat_unique = nullptr;
	void _on_material_selected(const Ref<Resource> &resource, bool inspect);
	void _on_material_unique();
	void _on_material_edited(const String &property);
	void _sync_mat_inspector();
	ConfirmationDialog *bleed_dialog = nullptr;
	SpinBox *box_scale = nullptr;
	CheckBox *uv_lock_button = nullptr;
	Button *uv_lock_tool = nullptr; // (the same in the toolbar)
	Ref<BaseMaterial3D> shown_material;
	Ref<Material> shown_any; // (also a shader material)
	bool mat_expanded = false;
	HBoxContainer *mapping_row = nullptr;
	Label *mapping_label = nullptr;
	bool mat_syncing = false;
	void _on_repair_mapping();
	void _build_texture_section(VBoxContainer *p_parent);
	void _refresh_texture_section();
	Ref<BaseMaterial3D> _selected_material(bool &r_mixed, Ref<Material> &r_any) const;
	void _set_material_props(const String &p_action, const Dictionary &p_props);
	void _save_material(const Ref<Material> &p_material);
	void _restore_modes(int p_mode, int p_mask); // (undo / redo of an operation that changed the element modes)
	void _on_mat_filter(bool p_nearest);
	void _on_mat_flag(bool p_on, const String &p_which);
	void _on_fix_bleed();
	void _on_fix_bleed_confirmed();
	void _on_box_project();
	void _on_uv_box_project(); // (the UV tab's own Box Projection and scale)
	SpinBox *uv_box_scale = nullptr;
	void _on_uv_lock(bool p_on);

	// UV params
	Button *uv_scale_link = nullptr;
	Button *uv_offset_link = nullptr;
	Vector2 uv_last_scale, uv_last_offset; // (the linked pair's other value follows by these)
	void _on_uv_link_toggled(bool p_on, Button *p_button);
	void _on_uv_pair(double p_value, bool p_is_u, bool p_ratio);
	SpinBox *uv_scale_u = nullptr;
	SpinBox *uv_scale_v = nullptr;
	SpinBox *uv_offset_u = nullptr;
	SpinBox *uv_offset_v = nullptr;
	SpinBox *uv_rotation = nullptr;
	OptionButton *uv_fill = nullptr;
	CheckBox *uv_world = nullptr;
	CheckBox *uv_flip_u = nullptr;
	CheckBox *uv_flip_v = nullptr;
	CheckBox *uv_swap = nullptr;
	bool syncing = false;

	void _build_create_tab();
	void _build_place_sections(VBoxContainer *p_tab); // (hw_place_ui.cpp) entities, decals and overlays
	void _rebuild_entities();
	void _build_edit_tab();
	void _build_object_tab();
	void _build_scene_tab();
	void _object_menu_about();
	void _build_material_tab();
	void _build_uv_tab();
	// ---- the Hotspot tab (hw_hotspot_tab.cpp): the atlas of the selected meshes cut into cells, how they are hotspotted
	void _build_hotspot_tab();
	void build_hotspot_atlas_panel(Control *p_parent); // (the bottom Hotspot Atlas panel's contents)
	Label *hs_atlas_name = nullptr;
	EditorResourcePicker *hs_panel_picker = nullptr; // (the panel's atlas: the one of the mesh's list picked in the Hotspot tab)
	EditorResourcePicker *hs_material_picker = nullptr;
	Control *hs_image_row = nullptr; // (only when the material has no image of its own)
	SpinBox *hs_atlas_scale = nullptr;
	EditorFileDialog *hs_save_dialog = nullptr;
	Ref<HewnHotspotAtlas> hs_save_pending;
	void _hs_offer_save(const Ref<HewnHotspotAtlas> &p_atlas); // (a new atlas: saved as a file at once)
	void _on_hs_save_file(const String &p_path);
	void _on_hs_material_changed(const Ref<Resource> &p_res);
	void _on_hs_atlas_scale(double p_value);
	void _on_hs_inspect(const Ref<Resource> &p_res, bool p_inspect); // (a click on a field: it in the inspector)
	void _hs_list_edited_now(int p_cell, bool p_on);
	void _on_hs_edit_atlas();
	Ref<HewnHotspotAtlas> hs_panel_atlas; // (the atlas edited when no mesh with one is selected)
	EditorResourcePicker *hs_atlas_picker = nullptr;
	EditorResourcePicker *hs_texture_picker = nullptr;
	HewnHotspotCanvas *hs_canvas = nullptr;
	HewnHotspotCanvas *hs_palette = nullptr;
	PopupPanel *hs_palette_popup = nullptr;
	SpinBox *hs_snap_field = nullptr;
	CheckBox *hs_snap_check = nullptr;
	bool hs_snap_on = true;
	Tree *hs_cell_list = nullptr;
	SpinBox *hs_cell_scale = nullptr;
	void _on_hs_list_multi(Object *p_item, int p_column, bool p_selected);
	std::vector<int> hs_cells_picked() const; // (the cells picked in the list; or the one in the image)
	void _hs_cells_set(const String &p_key, const Variant &p_value);
	void _on_hs_cell_value_int(int p_value, const String &p_key);
	void _on_hs_cell_value_float(double p_value, const String &p_key);
	void _on_hs_cell_value_bool(bool p_value, const String &p_key);
	OptionButton *hs_cell_side = nullptr;
	OptionButton *hs_cell_turn = nullptr;
	OptionButton *hs_cell_half_turn = nullptr;
	CheckBox *hs_cell_mirror = nullptr;
	CheckBox *hs_cell_mirror_v = nullptr;
	CheckBox *hs_cell_radial = nullptr;
	SpinBox *hs_cell_weight = nullptr;
	SpinBox *hs_cell_min = nullptr;
	SpinBox *hs_cell_max = nullptr;
	SpinBox *hs_cell_pad = nullptr;
	ItemList *hs_atlas_list = nullptr;
	int hs_atlas_index = 0; // (the atlas of the mesh's list edited and chosen from)
	void _on_hs_atlas_list(int p_index);
	void _on_hs_remove_atlas();
	void _on_hs_hold(bool p_hold);
	void _hs_set_lists(const String &p_action, const std::function<void(TypedArray<HewnHotspotAtlas> &)> &p_change);
	void _on_hs_list_edited();
	void _on_hs_cell_scale(double p_value);
	void _on_hs_snap_field(double p_value);
	void _on_hs_snap_check(bool p_on);
	Array hs_atlas_state() const;
	void hs_atlas_commit(const String &p_action, const Array &p_before); // (a change already made: its undo step)
	void hs_remove_cell(int p_cell);
	void hs_remove_cut(bool p_vertical, float p_at, float p_from, float p_to);
	Label *hs_cell_label = nullptr;
	OptionButton *hs_cell_orient = nullptr;
	Button *hs_cell_tile = nullptr;
	CheckBox *hs_auto = nullptr;
	CheckBox *hs_combine = nullptr;
	SpinBox *hs_angle = nullptr;
	SpinBox *hs_floor_angle = nullptr;
	SpinBox *hs_weight = nullptr;
	SpinBox *hs_spread = nullptr;
	CheckBox *hs_world = nullptr;
	CheckBox *hs_show_fixed = nullptr;
	Control *hs_edit_box = nullptr; // (the edit mode's part: choose, fixed)
	Button *hs_fixed = nullptr;
	int hs_cell = -1; // the cell picked in the canvas
	int hs_snap_px = 16;
	bool hs_syncing = false;
	Ref<HewnHotspotAtlas> hs_atlas() const; // the atlas shown: the edited / selected mesh's, else the one picked here
	std::vector<HewnMesh3D *> hs_meshes() const; // the meshes the settings and Randomise go to
	float hs_ppm() const;
	void hs_refresh(); // the tab from the selection
	void hs_atlas_edit(const String &p_action, const std::function<void(HewnHotspotAtlas *)> &p_change); // an atlas change, undoable
	void hs_cut(bool p_vertical, float p_at, int p_only_cell);
	void hs_pick_cell(int p_cell);
	void hs_set_snap(int p_px);
	void _hs_atlas_restore(const Ref<HewnHotspotAtlas> &p_atlas, const Array &p_state);
	void _on_hs_atlas_changed(const Ref<Resource> &p_res);
	void _on_hs_texture_changed(const Ref<Resource> &p_res);
	void _on_hs_new_atlas();
	void _on_hs_reset();
	void _on_hs_orient(int p_index);
	void _on_hs_tile();
	void _on_hs_setting(double p_unused);
	void _on_hs_toggle(bool p_unused);
	void _on_hs_randomise();
	void _on_hs_choose();
	void _on_hs_palette_pick(int p_cell);
	bool hs_palette_for_uv = false; // (the palette opened by the UV editor's Fit to Hotspot Cell)
	void _hs_palette_closed() { callable_mp(this, &HewnDock::_hs_palette_reset).call_deferred(); }
	void _hs_palette_reset() { hs_palette_for_uv = false; }
	void _on_hs_fixed(bool p_on);
	void _on_hs_show_fixed(bool p_on);
	// a change of the meshes (each with the faces it is for: the selected ones in edit mode, none in object mode), undoable
	void _hs_mesh_action(const String &p_name, const std::function<void(HewnMesh3D *, const PackedInt32Array &)> &p_do);
	void _build_toolbar();
	void _on_toolbar_toggled(bool p_unused);
	void _on_toolbar_input(const Ref<InputEvent> &p_event);
	void _popup_under(PopupPanel *p_popup, Control *p_anchor);
	void _on_orientation(int p_id);
	void _rebuild_orient_menus();
	void _on_add_shape(int p_type);
	void _on_add_button();
	Button *add_menu = nullptr;
	std::vector<String> bar_ops; // ops of the Mesh / Object menus, by item id
	void _on_bar_op(int p_id);
	void _on_tool_button(int p_tool);
	void _on_collapse_tools();
	void _on_collapse_toolbar();
	Button *toolbar_collapse = nullptr;
	void _build_tool_column();
	void _on_add_orientation();
	void _on_pivot(int p_id);
	void _on_snap_target(int p_index);
	void _update_snap_targets();
	void _on_xray(bool p_on);
	void _on_toolbar_selected(int p_unused);
	void _on_toolbar_value(double p_unused);
	void _on_mode_button(int p_mode);
	Dictionary icon_cache;
	MenuButton *orient_menu = nullptr;
	MenuButton *pivot_menu = nullptr;
	PopupPanel *snap_popup = nullptr;
	CheckBox *uv_pixel_snap = nullptr;

	Button *snap_target_buttons[7] = {};
	void _on_uv_changed(double p_unused);
	void _on_uv_toggled(bool p_unused);
	void _on_uv_fill(int p_unused);
	void _on_material_picked(const Ref<Resource> &p_res);

protected:
	static void _bind_methods();

public:
	void compact_buttons(Node *p_node, float p_pad_x = 3.0f, float p_pad_y = 2.0f);
	std::vector<ObjectID> hover_blocks; // (blocks lit under the mouse)
	void update_block_hover();
	std::vector<std::pair<ObjectID, ObjectID>> popup_openers; // (a button, the popup it opens)
	bool add_menu_open = false;
	Color toggle_color = Color(0.329f, 0.525f, 0.82f); // #5486d1 (Editor Settings > Hewn > Interface)
	void restyle_toggles();
	void popup_opener(Button *p_button, Window *p_popup);
	std::vector<ObjectID> chevron_buttons;
	void _chevronize(Button *p_button);
	void _set_tab(Button *p_button, Control *p_block, bool p_tab, bool p_side);
	void _style_toggle(Button *p_button, bool p_first, bool p_last, float p_expand_l, float p_expand_r);
	SpinBox *cutter_sides = nullptr;
	OptionButton *cutter_shape = nullptr;
	OptionButton *cutter_op = nullptr;
	CheckBox *cutter_through = nullptr;
	SpinBox *poly_height = nullptr;
	HewnDragField *snap_move = nullptr; // (drag with the mouse, click to type)
	HewnDragField *snap_step_field = nullptr; // the same step, on the header next to the snap menu
	void _on_snap_step_field(double p_value);
	void _on_snap_move_changed(double p_value);
	HewnDragField *snap_rotate = nullptr; // (drag with the mouse, click to type)
	HewnDragField *snap_scale = nullptr; // (drag with the mouse, click to type)
	Button *snap_enabled = nullptr; // Godot's own snap (magnet) toggle, found by the plugin
	Button *snap_fallback = nullptr; // used when Godot's button can't be found
	CheckBox *gizmo_move = nullptr;
	CheckBox *gizmo_rotate = nullptr;
	CheckBox *gizmo_scale = nullptr;
	OptionButton *gizmo_orient = nullptr; // 0 = transform orientation, 1.. = ORIENT_* + 1
	Button *overlays = nullptr;
	CheckBox *ov_cursor = nullptr;
	CheckBox *ov_collision = nullptr; // the collision shapes of the Hewn objects
	CheckBox *ov_dims = nullptr; // the size of the selection along X / Y / Z, next to its outer edges
	CheckBox *ov_face_fill = nullptr;
	CheckBox *ov_face_centers = nullptr;
	CheckBox *ov_vnormals = nullptr;
	CheckBox *ov_snormals = nullptr;
	CheckBox *ov_fnormals = nullptr;
	HewnDragField *ov_normal_size = nullptr; // (drag with the mouse, click to type)
	CheckBox *ov_indices = nullptr;
	CheckBox *ov_edge_len = nullptr;
	CheckBox *ov_face_area = nullptr;
	CheckBox *ov_edge_angle = nullptr;
	CheckBox *ov_face_angles = nullptr;
	CheckBox *ov_face_grid = nullptr; // a world grid on the faces (Alt+G)
	CheckBox *ov_overlap = nullptr; // Overlapping Faces check (hw_overlap.cpp)
	CheckBox *ov_wireframe = nullptr; // Wireframe overlay (all Hewn meshes), with its opacity
	HSlider *ov_wire_opacity = nullptr;
	void _on_wireframe_changed(double p_unused);
	void update_all_gizmos();
	void _on_collision_toggled(bool p_on);
	CheckBox *ov_cutters = nullptr; // the shapes of the cutters
	CheckBox *ov_curve_normals = nullptr; // arrows along the selected curves
	HSlider *ov_curve_normals_size = nullptr;
	CheckBox *ov_nonplanar = nullptr; // faces of 4+ corners not on one plane, red
	CheckBox *ov_hs_fixed = nullptr; // faces with a fixed hotspot, slightly green
	CheckBox *ov_smooth_edges = nullptr; // the edges shaded smooth (both faces smooth, not sharp), violet
	CheckBox *ov_collision_only = nullptr; // the objects that are only collision (see-through), shown or not
	void _on_collision_only_overlay(bool p_on);
	CheckBox *ov_notes = nullptr; // the TODO notes
	bool overlay(CheckBox *p_option) const { return overlays && overlays->is_pressed() && p_option && p_option->is_pressed(); }
	enum {
		SNAP_INCREMENT = 1, // transforms in steps from where they started
		SNAP_VERTEX = 2,
		SNAP_EDGE = 4,
		SNAP_FACE = 8,
		SNAP_GRID = 16, // onto the grid (absolute)
		SNAP_EDGE_CENTER = 32,
		SNAP_FACE_CENTER = 64,
		SNAP_STEPS = SNAP_INCREMENT | SNAP_GRID,
		SNAP_GEOMETRY = SNAP_VERTEX | SNAP_EDGE | SNAP_FACE | SNAP_EDGE_CENTER | SNAP_FACE_CENTER,
		SNAP_POINTS = SNAP_VERTEX | SNAP_EDGE | SNAP_EDGE_CENTER | SNAP_FACE_CENTER, // (drawing tools: not the surface itself)
	};
	static const int SNAP_TARGET_COUNT = 7;
	static const int SNAP_ORDER[SNAP_TARGET_COUNT]; // the menu order
	int snap_targets = SNAP_INCREMENT;
	enum {
		ORIENT_GLOBAL,
		ORIENT_LOCAL,
		ORIENT_NORMAL,
		ORIENT_GIMBAL,
		ORIENT_VIEW,
		ORIENT_CURSOR,
		ORIENT_PARENT,
	};
	enum {
		PIVOT_BBOX,
		PIVOT_CURSOR,
		PIVOT_INDIVIDUAL,
		PIVOT_MEDIAN,
		PIVOT_ACTIVE,
	};
	enum {
		ORIENT_CUSTOM = 7, // custom orientations: ORIENT_CUSTOM + index
		ORIENT_ID_ADD = 900,
		ORIENT_ID_DELETE = 901,
	};
	std::vector<Basis> custom_orients; // world space
	std::vector<String> custom_names;
	String orient_name(int p_orient) const;
	void add_custom_orientation(const String &p_name, const Basis &p_basis);
	static const char *ORIENT_NAMES[7];
	static const char *ORIENT_ICONS[7];
	static const char *PIVOT_NAMES[5];
	static const char *PIVOT_ICONS[5];
	int orientation = ORIENT_GLOBAL;
	int pivot_mode = PIVOT_MEDIAN;
	Button *prop_enabled = nullptr;
	OptionButton *prop_falloff = nullptr;
	EditorResourcePicker *prop_curve_picker = nullptr; // (the falloff Custom Curve's)
	void _on_prop_falloff(int p_index);
	HewnDragField *prop_radius = nullptr; // (drag with the mouse, click to type)
	CheckBox *prop_connected = nullptr;
	CheckBox *prop_projected = nullptr; // Projected from View: distances across the view
	Button *symmetry = nullptr; // symmetric editing: the mirror twins of the moved vertices move mirrored
	CheckBox *symmetry_axis[3] = { nullptr, nullptr, nullptr };
	int symmetry_axes() const; // (bit 0 X, 1 Y, 2 Z; 0: off)
	Button *automerge = nullptr;
	HewnDragField *automerge_dist = nullptr; // (drag with the mouse, click to type)
	Ref<Texture2D> icon(const String &p_name);
	Ref<Texture2D> shape_icon(int p_type);
	void update_snap_highlight(); // the snap menu button lit (accent color) while Godot's magnet is on
	int snap_lit = -1;
	HBoxContainer *toolbar = nullptr; // the buttons
	ScrollContainer *toolbar_root = nullptr; // placed by the plugin under the 3D editor toolbar; scrolls with the wheel
	PanelContainer *toolbar_fold = nullptr; // the header's fold button, left of toolbar_root (never scrolled away)
	Button *show_gizmo = nullptr;
	// the Box Cutter's settings in the header while it is the active tool (the same as the Edit tab's)
	Control *cutter_bar = nullptr;
	Control *inset_controls = nullptr, *bevel_controls = nullptr;
	CheckBox *inset_each = nullptr, *inset_outset = nullptr, *inset_boundary = nullptr, *inset_even = nullptr;
	SpinBox *bevel_count = nullptr;
	CheckBox *bevel_clamp = nullptr, *bevel_harden = nullptr;
	Control *cut_controls = nullptr, *extrude_controls = nullptr;
	OptionButton *extrude_kind = nullptr;
	CheckBox *extrude_even = nullptr, *extrude_flip = nullptr;
	OptionButton *hdr_cut_shape = nullptr;
	OptionButton *hdr_cut_op = nullptr;
	CheckBox *hdr_cut_through = nullptr;
	Label *hdr_cut_sides_label = nullptr;
	SpinBox *hdr_cut_sides = nullptr;
	void _sync_cutter(bool p_from_header);
	void _on_cut_header_int(int p_unused);
	void _on_cut_header_bool(bool p_unused);
	void _on_cut_header_value(double p_unused);
	void _on_cut_tab_int(int p_unused);
	void _on_cut_tab_bool(bool p_unused);
	void _on_cut_tab_value(double p_unused);
	void _on_decal_kind(int p_kind);
	Control *decal_overlay_rows[2] = { nullptr, nullptr };
	Control *decal_mask_rows[2] = { nullptr, nullptr };
	VBoxContainer *decal_opts = nullptr;
	CheckBox *boolean_live = nullptr; // Object tab: booleans as modifiers
	// Create tab: entities, decals / overlays (hw_place_ui.cpp)
	HFlowContainer *entity_flow = nullptr;
	EditorResourcePicker *decal_texture = nullptr;
	OptionButton *decal_kind = nullptr; // overlay / decal
	OptionButton *decal_outline = nullptr;
	OptionButton *decal_blend = nullptr;
	GridContainer *decal_layers = nullptr; // the decal's cull mask (render layers)
	static Array entity_defs();
	void set_decal_texture(const String &p_path);
	CheckBox *keep_overlap = nullptr; // Create tab: shapes built into the edited mesh keep touching faces
	// Create tab, Texture: new objects project their textures from world space, at
	// this many pixels per meter (only new objects; the ones made keep theirs)
	CheckBox *new_uv_world = nullptr;
	SpinBox *new_uv_pixels = nullptr;
	void _on_new_uv_pixels(double p_value);
	void _on_new_uv_world(bool p_on);
	void _new_uv_scale(float p_factor);
	// texture tools: steps of the buttons, the inset in pixels, the UV rect clipboard
	SpinBox *uv_step_move = nullptr;
	SpinBox *uv_step_rotate = nullptr;
	SpinBox *uv_step_scale = nullptr;
	SpinBox *uv_inset_px = nullptr;
	Label *uv_rect_label = nullptr;
	Button *xray = nullptr;
	Button *visible_select = nullptr; // picking ignores back faces
	MenuButton *mesh_menu = nullptr; // Select / Vertex / Edge / Face functions
	MenuButton *object_menu = nullptr;
	MenuButton *curve_menu = nullptr; // (a curve selected / edited: its right click menu)
	std::vector<String> curve_ops;
	void _fill_curve_menu();
	void _on_curve_op(int p_id);
	// tool column at the left of the viewport (collapsible)
	PanelContainer *tool_column = nullptr;
	ScrollContainer *tool_scroll = nullptr;
	VBoxContainer *tool_body = nullptr;
	Button *tool_collapse = nullptr;
	Button *tool_buttons[48] = {}; // (by ToolId; which ones show depends on the mode)

	void setup(HewnEditorPlugin *p_plugin);
	void refresh(); // mode buttons, status, materials, uv params
	void apply_uv_params();
	Color get_paint_color() const;
	OptionButton *paint_channel = nullptr; // 0 the vertex color, 1..4 CUSTOM0..3
	OptionButton *paint_format = nullptr;
	OptionButton *paint_blend = nullptr;
	HewnDragField *paint_scale = nullptr;
	void _on_paint_channel(int p_index);
	void _on_paint_format(int p_index);

	// (hw_vpaint.cpp) the Vertex Paint header: shown instead of the edit blocks in Vertex Paint mode
	MenuButton *interaction_menu = nullptr; // Object Mode / Edit Mode / Vertex Paint
	ColorPickerButton *paint_color2 = nullptr;
	Button *paint_mask_buttons[4] = {}; // R G B A: off = that channel is left alone
	HewnDragField *paint_radius_field = nullptr, *paint_strength_field = nullptr;
	OptionButton *paint_falloff = nullptr; // the screen's circle / a circle on the surface
	Button *paint_view_btns[4] = {};
	VBoxContainer *collision_legend = nullptr; // (Shading: Collision)
	CheckBox *collision_only = nullptr;
	OptionButton *attr_channel = nullptr; // (Shading: Attribute Color - which one)
	void _on_attr_channel(int p_index);
	void _on_collision_only(bool p_on);
	Button *shading_menu = nullptr; // the header's Shading menu: the same views as Vertex Paint's buttons, in every mode
	PopupPanel *shading_popup = nullptr;
	Button *shading_btns[8] = {};
	OptionButton *stretch_kind = nullptr; // (Shading: UV Stretch - by angle or by area)
	void _on_stretch_kind(int p_index);
	VBoxContainer *solid_opts = nullptr; // in it with Single Color / Random: the world lighting; Single Color: the cavity
	HewnDragField *solid_angle = nullptr;
	Button *solid_world = nullptr;
	CheckBox *cavity_check = nullptr;
	Control *cavity_opts = nullptr;
	HewnDragField *cavity_ridge = nullptr;
	HewnDragField *cavity_valley = nullptr;
	OptionButton *cavity_type = nullptr;
	void _on_solid_angle(double p_value);
	void _on_solid_world(bool p_on);
	void _on_cavity(bool p_on);
	void _on_cavity_value(double p_unused);
	void _on_cavity_type(int p_index);
	void _on_view_state_changed(double p_unused);
	void _on_shading(int p_id);
	void sync_shading();
	// (hw_sculpt.cpp) Sculpt mode's blocks in the header's second row
	std::vector<Control *> sculpt_blocks;
	HewnDragField *sculpt_radius_field = nullptr, *sculpt_strength_field = nullptr, *sculpt_step_field = nullptr;
	OptionButton *sculpt_direction = nullptr, *sculpt_falloff_type = nullptr;
	EditorResourcePicker *sculpt_curve_picker = nullptr;
	Ref<Curve> sculpt_curve;
	CheckBox *sculpt_pressure_strength = nullptr, *sculpt_pressure_radius = nullptr;
	Control *sculpt_step_block = nullptr;
	CheckBox *sculpt_dyntopo = nullptr; // dynamic topology on / off
	OptionButton *sculpt_dyn_method = nullptr; // Subdivide, Collapse, both
	OptionButton *sculpt_dyn_detail = nullptr; // Relative (pixels), Constant (meters), Brush (% of the radius)
	HewnDragField *sculpt_dyn_fields[3] = {}; // (the detail in each of those)
	Control *sculpt_dyn_opts = nullptr;
	OptionButton *sculpt_cursor_mode = nullptr; // Screen, Surface
	CheckBox *sculpt_cursor_show = nullptr;
	ColorPickerButton *sculpt_cursor_color = nullptr;
	void build_sculpt_bar();
	// the Object tab's Remesh block
	OptionButton *remesh_mode = nullptr; // Voxel, Quad
	Control *remesh_voxel_box = nullptr, *remesh_quad_box = nullptr;
	HewnDragField *remesh_voxel_size = nullptr, *remesh_adaptivity = nullptr;
	CheckBox *remesh_fix_poles = nullptr, *remesh_keep_volume = nullptr, *remesh_keep_attrs = nullptr;
	CheckBox *remesh_q_symmetry = nullptr, *remesh_q_sharp = nullptr, *remesh_q_boundary = nullptr, *remesh_q_attrs = nullptr, *remesh_q_smooth = nullptr;
	OptionButton *remesh_q_by = nullptr; // Faces, Ratio, Edge Length
	HewnDragField *remesh_q_faces = nullptr, *remesh_q_ratio = nullptr, *remesh_q_edge = nullptr, *remesh_q_seed = nullptr;
	Label *remesh_q_estimate = nullptr;
	Control *remesh_q_rows[3] = {};
	void _build_remesh_block(VBoxContainer *p_parent);
	void _on_remesh_changed();
	// the Object tab's Trims block (belts at a height)
	HewnDragField *belt_height = nullptr, *belt_floors = nullptr, *belt_step = nullptr;
	void _build_trims_block(VBoxContainer *p_parent);
	void _on_sculpt_changed();
	void sync_sculpt_bar();
	Button *paint_alpha_btns[3] = {}; // (the channel view with alpha: RGBA / RGB / A)
	Control *paint_alpha_block = nullptr;
	HewnDragField *ov_square_size = nullptr; // what the mesh shows: its materials / the painted channel / the normals
	OptionButton *paint_falloff_type = nullptr; // Smooth, Sphere, Root, Sharp, Linear, Constant, Custom Curve
	EditorResourcePicker *paint_falloff_curve_picker = nullptr;
	Control *elements_block = nullptr; // (the vertex / edge / face buttons: not in object mode)
	std::vector<Control *> paint_row1_blocks; // (Vertex Paint's blocks in the first row)
	void _on_paint_mask(bool p_on, int p_k);
	Button *paint_squares_btn = nullptr, *paint_split_btn = nullptr;
	Button *paint_squares_near_btn = nullptr; // only the squares the brush reaches (shown while the squares are on)
	CheckBox *paint_pressure_check = nullptr;
	EditorResourcePicker *paint_curve_picker = nullptr;
	CheckBox *paint_circle_check = nullptr;
	CheckBox *paint_bars_check = nullptr;
	ColorPickerButton *paint_circle_picker = nullptr;
	MenuButton *paint_more = nullptr;
	HewnDragField *fill_spread[4] = {}; // (the Fill: how far each channel may go from the color, at random)
	OptionButton *fill_spread_by = nullptr; // per vertex / per face / per piece
	Button *isolate_btn = nullptr;
	std::vector<Control *> paint_blocks, edit_blocks; // (the header's blocks of each mode)
	ScrollContainer *paint_root = nullptr; // Vertex Paint's settings: a second row under the header (its own scrolling)
	HBoxContainer *paint_row = nullptr;
	void _on_paint_row_input(const Ref<InputEvent> &p_event);
	bool paint_bar_shown = false;
	bool toolbar_folded = false;
	void build_paint_bar(HBoxContainer *p_modes_block);
	void show_paint_bar(bool p_on);
	void _on_interaction(int p_id);
	void _on_interaction_about(); // (the menu filled: Pose, Rigging, Weight Paint only when something is there for them)
	void _on_paint_swap();
	void _on_paint_reset();
	void _on_paint_changed();
	void _on_paint_radius(double p_value);
	void _on_paint_strength(double p_value);
	void _on_paint_more(int p_id);
	void _on_isolate(bool p_on);
	// (hw_tpaint.cpp) Texture Paint's blocks in the header (the first row: what is painted; the second: the brush)
	std::vector<Control *> tp_row1_blocks;
	std::vector<std::pair<Control *, int>> tp_blocks;
	enum FillRegion { TP_TRIANGLE, TP_FACE, TP_ISLAND, TP_LINKED, TP_COLOR };
	OptionButton *tp_region = nullptr;
	HewnDragField *tp_padding = nullptr, *tp_threshold = nullptr;
	Control *tp_pad_box = nullptr, *tp_flood_box = nullptr;
	CheckBox *tp_contiguous = nullptr, *tp_include_alpha = nullptr, *tp_antialias = nullptr;
	OptionButton *tp_into = nullptr;
	OptionButton *tp_preview = nullptr;
	OptionButton *tp_format = nullptr;
	Button *tp_symmetry[3] = {};
	int tp_symmetry_axes() const;
	void _on_tp_format(int index);
	Button *tp_channels[4] = {};
	int tp_mask = 15;
	enum NormalMode { TN_HEIGHT, TN_DIRECTION, TN_MOTION, TN_TILT, TN_STAMP };
	OptionButton *tp_normal_mode = nullptr;
	CheckBox *tp_normal_pixel = nullptr, *tp_normal_invert = nullptr, *tp_normalize = nullptr;
	Control *tp_normal_ball = nullptr, *tp_direction_box = nullptr, *tp_colors_box = nullptr;
	HewnDragField *tp_normal_max = nullptr, *tp_normal_angle = nullptr, *tp_azimuth = nullptr;
	EditorResourcePicker *tp_normal_stamp = nullptr;
	void _tp_ball_draw();
	void _tp_ball_input(const Ref<InputEvent> &event);
	void _tp_ball_sync();
	void _tp_ball_angles(double value);
	void _tp_ball_reset();
	void _tp_set_normal(Vector3 n);
	void _on_tp_mask(bool on, int index);
	void _on_tp_preview(int index);
	void _tp_slots();
	String _tp_property() const;
	void _paint_channel_buttons(HBoxContainer *box, bool texture);
	OptionButton *tp_uv = nullptr; // UV1 / UV2 / Auto
	HewnDragField *tp_width = nullptr, *tp_height = nullptr;
	Button *tp_grid = nullptr;
	HSlider *tp_grid_width = nullptr, *tp_grid_opacity = nullptr;

	struct PaintPalette {
		String name;
		PackedColorArray colors;
		PackedStringArray labels;
	};
	std::vector<PaintPalette> palettes;
	int palette_index = 0;
	PopupPanel *palette_popup = nullptr;
	GridContainer *palette_grid = nullptr;
	OptionButton *palette_list = nullptr;
	LineEdit *palette_name = nullptr;
	EditorFileDialog *palette_file = nullptr;
	ConfirmationDialog *palette_delete = nullptr;
	void _palette_delete_confirmed();
	void palette_button(Container *p_row, const String &p_name);
	void _palette_action(int p_action);
	void _palette_select(int p_index);
	void _palette_swatch(int p_index);
	void _palette_remove(const Ref<InputEvent> &p_event, int p_index);
	void _palette_rename(const String &p_name);
	void _palette_save();
	void _palette_path(const String &p_path);
	CheckBox *tp_occlude = nullptr, *tp_backfaces = nullptr;
	ColorPickerButton *tp_color = nullptr, *tp_color2 = nullptr;
	HewnDragField *tp_radius_field = nullptr, *tp_strength_field = nullptr;
	OptionButton *tp_blend = nullptr, *tp_falloff = nullptr;
	EditorResourcePicker *tp_falloff_curve = nullptr;
	CheckBox *tp_pr_size = nullptr, *tp_pr_strength = nullptr, *tp_tilt_turn = nullptr, *tp_tilt_flat = nullptr, *tp_speed_size = nullptr,
			 *tp_speed_strength = nullptr;
	EditorResourcePicker *tp_pr_curve = nullptr;
	HewnDragField *tp_speed_full = nullptr;
	EditorResourcePicker *tp_stamp = nullptr;
	CheckBox *tp_stamp_colors = nullptr, *tp_follow = nullptr;
	HewnDragField *tp_spacing = nullptr, *tp_angle = nullptr, *tp_rand_angle = nullptr, *tp_scatter = nullptr, *tp_rand_size = nullptr,
				  *tp_rand_strength = nullptr;
	Button *tp_stencil_btn = nullptr;
	EditorResourcePicker *tp_stencil = nullptr;
	HewnDragField *tp_stencil_opacity = nullptr;
	MenuButton *tp_menu = nullptr;
	void build_tpaint_bar();
	void sync_tpaint_bar();
	void _on_tp_changed();
	void _on_tp_target(int p_unused);
	void _on_tp_menu(int p_id);
	void _on_tp_swap();
	void _on_tp_reset();
	void _on_tp_radius(double p_value);
	void _on_tp_strength(double p_value);
	// (hw_rig.cpp) Rigging's blocks in the header's second row
	std::vector<Control *> rig_blocks;
	MenuButton *rig_menu = nullptr;
	Button *rig_mirror_btn = nullptr, *rig_names_btn = nullptr;
	void build_rig_bar();
	void sync_rig_bar();
	void _on_rig_menu(int p_id);
	void _on_rig_changed();
	// (hw_wpaint.cpp) Weight Paint's blocks
	std::vector<Control *> wp_blocks;
	OptionButton *wp_bone_opt = nullptr;
	HewnDragField *wp_weight_field = nullptr, *wp_radius_field = nullptr, *wp_strength_field = nullptr;
	OptionButton *wp_falloff = nullptr;
	CheckBox *wp_normalize = nullptr, *wp_front = nullptr, *wp_pr_size = nullptr, *wp_pr_strength = nullptr;
	Button *wp_mirror_btn = nullptr;
	MenuButton *wp_menu_btn = nullptr;
	void build_wpaint_bar();
	void sync_wpaint_bar();
	void _on_wp_bone(int p_index);
	void _on_wp_value(double p_unused);
	void _on_wp_menu(int p_id);
	void _on_wp_changed();
	// (hw_pose.cpp) Pose mode's blocks in the header's second row
	std::vector<Control *> pose_blocks;
	MenuButton *pose_menu = nullptr;
	Button *pose_mirror_btn = nullptr, *pose_ik_btn = nullptr, *pose_autokey_btn = nullptr, *pose_names_btn = nullptr;
	Button *pose_onion_btn = nullptr; // (onion skin: the bones at the keys before and after)
	HewnDragField *pose_onion_field = nullptr;
	PopupMenu *pose_lib_apply = nullptr, *pose_lib_remove = nullptr; // (the library's poses: filled as the menu opens)
	void _on_pose_menu_about();
	HewnDragField *pose_chain_field = nullptr;
	OptionButton *pose_keying = nullptr; // Location, Rotation and Scale / Location / Rotation / Scale / Location and Rotation
	Label *pose_anim_label = nullptr;
	void build_pose_bar();
	void sync_pose_bar();
	void _on_pose_changed();
	void _on_pose_menu(int p_id);
};

// ------------------------------------------------------------------ plugin

std::vector<std::pair<String, String>> hw_mesh_menu_items(int p_mode);
int hw_tiling_flags(const Ref<Material> &p_mat); // (hw_tiling.cpp) a texture-repeat hiding material's choices (0: not one)
Ref<BaseMaterial3D> hw_tiling_source(const Ref<Material> &p_mat);
void hw_tiling_sync(const Ref<ShaderMaterial> &p_sm, const Ref<BaseMaterial3D> &p_src, int p_user); // (hw_menus.cpp) the functions of an element mode, as the right click menu has them
std::vector<const char *> hw_obj_props(Node *p_node, String &r_title); // (hw_obj_panel.cpp) a node's panel properties
Object *hw_obj_owner(Node *p_node, const String &p_prop); // where a panel property lives (an Area3D's size: its box)
Variant hw_obj_get(Node *p_node, const String &p_prop);
String hw_obj_picture(Node *p_node);
bool hw_obj_has_picture(Node *p_node);

// (hw_tpaint.cpp) a texture painted in Texture Paint mode: the material's own (a file), its pixels kept here
// (RGBA8) and shown through its texture's RID while painting
struct HwPaintTexture {
	String source_hash; // The on-disk revision from which edits started.
	uint64_t generation = 0; // Older undo tiles cannot be applied to an externally replaced file.
	bool layered = false;
	bool detail = false;
	Ref<Texture2D> texture; // (the file's texture: its RID shows the painting)
	String path;
	int w = 0, h = 0;
	std::vector<uint8_t> px, orig; // now, as it was loaded
	bool dirty = false; // (to be shown again)
	bool unsaved = false; // (to be written to its file)

	void release() {
		texture.unref();
		std::vector<uint8_t>().swap(px);
		std::vector<uint8_t>().swap(orig);
		w = h = 0;
		dirty = false;
	}
};
// a surface of the painted mesh: its triangles in the world, their texels
struct HwPaintSurface {
	bool uv2 = false;
	Vector2 scale = Vector2(1, 1), offset;
	mutable std::shared_ptr<hw_editor::TriBVH> tree;
	int target = -1;
	std::vector<Vector3> pos, nrm;
	std::vector<Vector2> uv; // (in texels of its texture: the material's scale and offset in)
	std::vector<int> idx;
};

class HewnMCPServer;

class HewnEditorPlugin : public EditorPlugin {
	friend class HewnEditor;
	GDCLASS(HewnEditorPlugin, EditorPlugin)
	friend class HewnMCPServer;
	HewnMCPServer *mcp = nullptr; // (Editor Settings > Hewn > MCP: on, the server)
	void _update_mcp();
	Ref<HewnExportPlugin> export_plugin; // (the game gets plain nodes)
	friend class HewnQuadView;
	friend class HewnCommands;
	friend class HewnSelectionPanel;
	friend class HewnGizmoPlugin;
	friend class HewnUVCanvas;
	friend class HewnDock;
	friend class HewnPrefabBrowser;
	friend class HewnTextureBrowser;
	friend class HewnLayersDock;

public:
	enum Mode {
		MODE_OBJECT = 0, // not editing: Godot handles the node as usual
		MODE_VERTEX = 1,
		MODE_EDGE = 2,
		MODE_FACE = 3,
	};
	enum Tool {
		TOOL_MOVE = 0,
		TOOL_ROTATE = 1,
		TOOL_SCALE = 2,
		TOOL_SELECT = 3, // no handles
	};
	// Interactive (modal) operations.
	enum Modal {
		MODAL_NONE,
		MODAL_MOVE,
		MODAL_ROTATE,
		MODAL_SCALE,
		MODAL_BEVEL,
		MODAL_INSET,
		MODAL_SNAP, // B: point-to-point move
		MODAL_KNIFE,
		MODAL_LOOPCUT,
		MODAL_CUTTER,
		MODAL_POLY,
		MODAL_SLIDE, // GG: vertices slide along their edges
		MODAL_SHAPE, // drawing a new primitive
		MODAL_PAINT, // vertex color brush
		MODAL_SCULPT, // sculpt brushes
		MODAL_EXTRUDE_AMOUNT, // Alt+E along normals / individual faces
		MODAL_BISECT,
		MODAL_CLIP,
		MODAL_PREFAB,
		MODAL_VALUE, // vertex bevel, push/pull, shrink/fatten, shear, offset edge slide
		MODAL_RULER,
		MODAL_CURSOR, // tool: clicks / drags place the 3D cursor
		MODAL_UV, // texture move / rotate / scale in the viewport
		MODAL_UVT, // Shift+T: the texture tile on the face with handles
		MODAL_TSNAP, // T: the texture against the edge under the mouse
		MODAL_SPIN, // the Spin tool: a ring around the 3D cursor to drag
		MODAL_FACECUT, // Face Cutter: lines across the selected faces from one of their border edges
	};
	enum CutterShape {
		CUTTER_RECT = 0,
		CUTTER_CIRCLE = 1,
		CUTTER_NGON = 2,
	};
	enum CutterOp {
		CUTTER_CUT = 0,
		CUTTER_SLICE = 1,
		CUTTER_JOIN = 2,
		CUTTER_INTERSECT = 3,
		CUTTER_MAKE = 4,
	};

private:
	enum Drag {
		DRAG_NONE,
		DRAG_EXTRUDE,
		DRAG_PENDING, // mouse down, not moved enough yet
		DRAG_BOX,
		DRAG_HANDLE,
		DRAG_CIRCLE, // the circle select tool: selects under the circle while held
		DRAG_LASSO, // the lasso select tool: the outline drawn, selected on release
	};

public:
	// A screen region the selection tools pick in: a box, a circle or a lasso outline.
	struct SelRegion {
		int kind = 0; // 0 box, 1 circle, 2 lasso
		Rect2 rect;
		Vector2 center;
		float radius = 0.0f;
		std::vector<Vector2> poly;
		bool has(const Vector2 &p) const;
		// the part of a segment inside (as fractions along it); false: none
		bool clip(const Vector2 &a, const Vector2 &b, float &r_t0, float &r_t1) const;
		Vector2 middle() const;
	};
	int select_kind = 0; // the Select tool: 0 box, 1 circle, 2 lasso
	float circle_radius = 25.0f; // px
	std::vector<Vector2> lasso_pts;
	void _region_select(Camera3D *p_cam, const SelRegion &p_region, bool p_shift, bool p_ctrl);
	void _draw_select_region(Control *p_overlay);

private:

	uint64_t edited_id = 0;
	PopupMenu *cursor_menu = nullptr;
	Ref<HewnGizmoPlugin> gizmo_plugin;
	Ref<HewnEntityGizmoPlugin> entity_gizmo_plugin;
	HewnDock *dock = nullptr;
	EditorDock *uv_dock = nullptr;
	EditorDock *hotspot_dock = nullptr; // the atlas editor (cells cut on the image), at the bottom
	HewnTextureBrowser *texture_dock = nullptr;
	HewnLayersDock *layers_dock = nullptr;
	bool uv_lock = false; // UV lock: moved faces keep their UVs (the Material tab)
	std::vector<std::vector<Vector3>> overlap_same, overlap_opposite; // (world polygons)
	int overlap_count = 0;
	double overlap_timer = 0.0;
	void _update_overlaps();
	void _draw_overlaps(Control *p_overlay, Camera3D *p_cam);
	HewnPrefabBrowser *prefab_dock = nullptr;
	class HewnScatterDock *scatter_dock = nullptr;
	// prefab placing (hw_prefabs.cpp)
	String prefab_path;
	uint64_t prefab_ghost = 0;
	uint64_t prefab_last = 0; // the one placed last (W: another one while it is still selected and in place)
	Transform3D prefab_last_xf;
	bool prefab_valid = false;
	Vector3 prefab_pos, prefab_n = Vector3(0, 1, 0);
	float prefab_turn = 0.0f;
	Vector3 prefab_random_rot, prefab_scale = Vector3(1, 1, 1); // (degrees per local axis, scale per axis)
	bool prefab_pressing = false; // LMB held and dragged turns the scene, the release places it
	bool prefab_turned = false;
	Vector2 prefab_press_pos;
	float prefab_press_turn = 0.0f;
	int prefab_seed = 0;
	// Placing other things the same way (entities, decals, overlays): made by `place_factory`.
	std::function<Node3D *()> place_factory;
	String place_label;
	bool place_along = false; // on the surface's normal (decals, overlays, lights), else upright
	bool place_random = false; // the prefab panel's random turn / size
	float place_size = 1.0f; // - / = while placing
	int wall_side = 0; // new walls: inside of the drawn line (the last choice in the shape panel)
	std::vector<ObjectID> sel_order; // the editor's selection in the order it was made
	Transform3D place_local; // after the placing transform (a light a bit off the wall, a spot turned out)
	Node3D *_make_place_node();
	void _make_place_ghost();
	void prefab_reroll();
	void _remove_prefab_ghost();
	Transform3D _prefab_transform() const;
	int32_t _prefab_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _place_prefab();
	void _draw_prefab(Control *p_overlay, Camera3D *p_cam);
	bool _pending_ready() const;
	// viewport UV transforms: the texture follows the mouse on the plane of the face it started on
	int uvm_kind = 0; // 0 move, 1 rotate, 2 scale
	int uvm_axis = -1; // -1 free, 0 U, 1 V
	Dictionary uvm_before;
	hewn::Mesh uvm_backup;
	PackedInt32Array uvm_faces;
	Vector3 uvm_n, uvm_p, uvm_pu, uvm_pv; // the plane (world) and its axes
	Vector2 uvm_row0, uvm_row1, uvm_t; // tiles = (row0 . x, row1 . x) + t, x = (p . pu, p . pv)
	Vector2 uvm_center, uvm_uv0; // tiles
	Vector3 uvm_center3;
	String uvm_label;
	Rect2 uv_clip = Rect2(0, 0, 1, 1); // Copy / Paste UV Rect
	// Shift+T: one texture tile drawn on the plane of the face, with handles. Raw = the planar projection
	// of the face (compute_uvs), tile = ms * (scale * R(rot) * raw + offset).
	struct UVTransformState {
		int face = -1; // the face whose plane is used
		PackedInt32Array faces; // all get the transform
		Dictionary before;
		bool world = false;
		Vector3 u, v, n; // projection axes (node local, or world when the face uses world UVs: along the world axis it is projected on)
		float nd = 0.0f; // the plane: pn . p = nd
		Vector3 pn; // the face's own normal (in the same space)
		Transform3D uvx; // world UVs: the transform they are made from (the node's, or where it was with UV lock on)
		Vector2 ms = Vector2(1, 1); // the material's tiling
		Vector2 tex = Vector2(64, 64); // texture pixels
		Ref<Texture2D> texture;
		float rot = 0.0f;
		Vector2 scale = Vector2(1, 1), offset;
		Vector2i tile; // the repetition with the handles
		int hover = -1, drag = -1; // handles: 0-3 corners, 4-7 sides, 8 move, 9 move U, 10 move V, 11 rotate, 12 scale (S)
		bool key_drag = false; // G / R / S: the drag follows the mouse until a click
		int scale_axis = -1; // S then X / Y: only along U / V
		Vector2 drag_r0;
		float rot0 = 0.0f;
		Vector2 scale0, offset0;
		bool pixel_snap = false;
		bool shift_free = false; // Shift held: no snapping
		std::vector<Vector2> raw; // the face's corners
		// what the handles snap to: the vertices and edges of all the selected faces, on the plane
		std::vector<Vector2> snap_pts;
		std::vector<std::pair<Vector2, Vector2>> snap_edges;
		std::vector<Vector3> outline; // world corners of all faces, per face
		std::vector<int> outline_sizes;
		String label;
		bool keep_aspect = false; // Alt: corners / sides scale both ways alike
		int base = -1; // B in G / R / S: the tile point that moves (G) or stays (R / S): 0-3 corners, 4-7 sides, 8 middle
		Vector2 base_tile;
		String num; // typed value of G / R / S
		struct Step {
			float rot;
			Vector2 scale, offset;
		};
		std::vector<Step> history; // its own Ctrl+Z (forgotten when it ends: one step in the editor's history)
		int hist_pos = 0;
	} uvt;
	void _uvt_push();
	void _uvt_typed(Camera3D *p_cam);
	void start_uv_transform(Camera3D *p_cam);
	void _uvt_key_drag_end(bool p_keep);
	// T: one face, or quads laid out as a grid (meters per corner), against a border edge
	struct TSnapState {
		Dictionary before;
		hewn::Mesh backup;
		PackedInt32Array faces;
		std::map<int, std::vector<Vector2>> layout;
		std::vector<std::pair<int, int>> border; // (face, corner): its edge corner -> corner + 1
		bool grid_error = false;
		int edge = -1; // in border
		int side = 2; // the image's top / left / bottom / right on the edge
		int fit = 0; // 1: the height, 2: the width
		Vector2 k = Vector2(1, 1), k_before_fit = Vector2(1, 1); // tiles per meter
		String label;
	} ts;
	void start_tsnap(Camera3D *p_cam);
	void _tsnap_update(Camera3D *p_cam);
	void _tsnap_finish(bool p_apply);
	int32_t _tsnap_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_tsnap(Control *p_overlay, Camera3D *p_cam);
	void _texture_across(HewnMesh3D *p_src, int p_sf, HewnMesh3D *p_dst, int p_df, bool p_material);
	Vector2 _uvt_tile_of(const Vector2 &p_raw) const;
	Vector2 _uvt_raw_of(const Vector2 &p_tile) const;
	Vector3 _uvt_world(const Vector2 &p_raw) const;
	bool _uvt_mouse_raw(Camera3D *p_cam, const Vector2 &p_pos, Vector2 &r_raw) const;
	void _uvt_handles(Camera3D *p_cam, std::vector<Vector2> &r_pos, std::vector<bool> &r_shown) const;
	void _uvt_apply();
	void _uvt_drag(Camera3D *p_cam, const Vector2 &p_pos);
	void _uvt_finish(bool p_apply);
	int32_t _uvt_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_uvt(Control *p_overlay, Camera3D *p_cam);
	bool _uv_targets(std::vector<HewnMesh3D *> &r_targets, PackedInt32Array &r_faces) const;
	bool _uv_at(Camera3D *p_cam, const Vector2 &p_pos, Vector2 &r_uv) const;
	void _uv_modal_update(Camera3D *p_cam, bool p_ctrl);
	int32_t _uv_modal_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_uv_modal(Control *p_overlay, Camera3D *p_cam);
	void _uv_menu(Camera3D *p_cam);
	HewnUVCanvas *uv_canvas = nullptr;
	EditorFileDialog *obj_dialog = nullptr;
	bool detached = false; // edit mode: the node is out of Godot's selection (no Godot gizmo / box)

	Drag drag = DRAG_NONE;
	Vector2 press_pos;
	Vector2 mouse_pos;
	bool press_shift = false;
	bool press_ctrl = false;
	bool press_alt = false;
	bool precise_armed = false; // Shift+drag starts an extrude; precision needs a fresh Shift press
	// Shift = precise mouse: motion is scaled down while Shift is held.
	bool prec_active = false;
	Vector2 prec_offset, prec_raw0, prec_eff0;
	Vector2 wrap_offset; // (the cursor's jumps at the viewport's edges summed: where it would be without them)
	Vector2 modal_cursor; // where the cursor really is (Shift's precision moves the value slower than it)
	float bevel_d0 = 0.0f; // the mouse's distance to the bevel's middle when it began
	int drag_axis = -1; // 0..2 axis, 3 = free / uniform
	Vector3 drag_pivot;
	Vector3 drag_axis_dir;
	float drag_t0 = 0.0f;
	Vector3 drag_hit0;
	float drag_screen0 = 1.0f;
	bool drag_extruded = false; // Shift+drag of the move arrows extruded first
	uint64_t hiding_id = 0; // the mesh whose hidden faces (H) are left out now: the one in edit mode
	void hide_faces(int p_kind); // H: the selected, Shift+H: the others, Alt+H: show them all again
	void _finish_handle_drag(); // the result goes to the Last Operation panel, like G / R / S
	std::vector<int> drag_verts;
	std::vector<Vector3> drag_orig;
	Dictionary edit_before;
	String edit_name;
	bool editing = false;

	// ---- modal state
	Modal modal = MODAL_NONE;
	Vector2 modal_mouse0;
	Vector3 modal_pivot; // world
	int modal_axis = -1; // -1 none, 0..2 axis, 3 custom direction
	bool modal_plane = false; // constraint is the plane orthogonal to the axis
	bool modal_local = false;
	Vector3 modal_custom_dir;
	String modal_num;
	bool modal_object = false; // moves the node itself (snap tool in object mode)
	Transform3D modal_object_xf;
	std::vector<int> modal_verts; // selected vertices first, then proportional-editing neighbors
	std::vector<Vector3> modal_orig; // world positions at start
	std::vector<float> modal_weights; // 1 for the selection, falloff for the neighbors
	std::vector<Vector3> modal_vpivots; // pivot per vertex (individual origins)
	size_t modal_sel_count = 0;
	Basis modal_orient; // transform orientation at the start of the operation
	void _setup_modal_set(Camera3D *p_cam, Modal p_kind);
	std::vector<float> drag_weights;
	Vector3 modal_hit0;
	bool modal_snapped = false;
	int modal_snap_kind = 0; // hw_editor::SnapKind
	Vector3 modal_snap_point;
	String modal_label;
	bool modal_keep_on_cancel = false; // extrude / duplicate / rip: cancelling keeps the new geometry in place
	hewn::Mesh modal_backup;
	hewn::Selection modal_sel_backup;
	std::vector<hewn::Edge> modal_edges;
	float modal_scale_k = 1.0f; // world units per pixel of mouse distance
	int bevel_segments = 1;
	bool width_drag = false;
	bool inset_individual = false;
	hewn::ops::InsetOptions _inset_options(float p_amount); // the Inset panel's options (the modal: its I / O / B too)
	// final values of the modal operation (replayed through run_op on confirm)
	Vector3 res_delta, res_axis, res_dir;
	float res_angle = 0.0f, res_scale = 1.0f, res_amount = 0.0f;
	int res_constraint = 0; // 0 none, 1 line, 2 plane
	int modal_origin = 0; // 0 plain, 1 extrude, 2 duplicate, 3 rip
	Mode edit_mode_before = MODE_FACE;
	int edit_mask_before = 0; // (the element modes when the edit began: undo puts them back)

	// Last Operation panel (hw_redo.cpp)
	Dictionary op_params; // op -> {key: value}
	String last_op;
	Mode last_op_mode = MODE_FACE;
	uint64_t last_op_node = 0; // (the panel's operation was done on it)
	int64_t last_op_version = -1;
	float header_h = 0.0f; // the Hewn header's height when open
	bool redo_running = false;
	int redo_check_frames = 0;
	// (hw_navmesh.cpp) Bake Navigation Mesh
	ConfirmationDialog *navmesh_dialog = nullptr;
	class EditorInspector *navmesh_inspector = nullptr;
	Label *navmesh_what = nullptr;
	CheckBox *navmesh_region = nullptr;
	EditorFileDialog *navmesh_file = nullptr;
	Ref<class NavigationMesh> navmesh_settings;
	std::vector<ObjectID> navmesh_nodes;
	void _on_navmesh_ok();
	void _on_navmesh_file(const String &p_path);
public:
	void open_navmesh_bake();
private:
	void update_overlays_v(double) { update_overlays(); }
	ObjectID hc_menu_cam;
	void _hc_menu_deferred();
	EditorFileDialog *preset_dialog = nullptr;
	bool preset_saving = false;
	void _on_preset_button(bool p_save);
	void _on_preset_file(const String &p_path);
	CheckBox *blend_scroll = nullptr;
	CheckBox *blend_noise = nullptr, *blend_lift = nullptr, *blend_ao = nullptr;
	EditorFileDialog *mesh_file_dialog = nullptr;
	ObjectID mesh_file_node;
	void _on_mesh_file(const String &p_path);
	void _draw_nonplanar(Control *p_overlay, Camera3D *p_cam);
	void _draw_hotspots(Control *p_overlay, Camera3D *p_cam, bool p_fixed, int p_cell);
	void _draw_notes(Control *p_overlay, Camera3D *p_cam);
	bool modal_trackball = false; // (R twice: turned by the mouse's way across the view)
	bool hc_detached = false; // (curve edit: the curve out of Godot's selection - no gizmo, no Path3D editor of Godot's)
	void _hc_set_edit(bool p_on);
	void _path_detach(bool p_on);
	bool _physics_wheel(const Ref<InputEventMouseButton> &p_mb);
	void _draw_physics(Control *p_overlay, Camera3D *p_cam);
	bool _scene_panel_up() const; // (an operation's panel of the scene: the shape / object panels give way)
	int last_op_extra = 0; // (steps the last operation took after its own: undone before it is run again)
	std::vector<int> bisect_sep_faces; // (Split and Fill: the faces to separate after it)
	// The states the last operation's history step sets (shared with it): a change in the Last Operation
	// panel rewrites the "after" one in place, so Ctrl+Z goes back to before the operation, whatever was
	// tried in between, and Godot's own history stays in step.
	Dictionary last_commit_before, last_commit_after;
	Dictionary last_op_before, last_op_after;
	Dictionary last_commit_after_holder, last_op_after_holder; // (the history's step of that "after", packed: changed with it)
	bool redo_inplace = false, redo_inplace_done = false;
	bool redo_collapsed = false; // the bottom-left panel (last operation and shape parameters, one state; remembered)
	void _style_panel_header(Button *p_header, Control *p_panel);
	void _on_panel_header_input(const Ref<InputEvent> &p_event, Control *p_panel);
	void _set_panels_collapsed(bool p_collapsed);
	PanelContainer *redo_panel = nullptr;
	Button *redo_header = nullptr;
	GridContainer *redo_body = nullptr;
	ScrollContainer *redo_scroll = nullptr; // (round the fields: they scroll when the panel is taller than the view)
	void _fit_redo_height(); // the fields' height: as much as the view has room for
	// the fields the panel shows now (their operation and keys) and each key's field: the same fields again (the
	// operation run anew from its own panel) are only given their values - a field being dragged is not taken away
	String redo_sig;
	bool redo_rerun = false; // (the operation run again from its own panel: its fields stay)
	std::vector<std::pair<String, ObjectID>> redo_controls;
	uint64_t last_surface = 0;
	void _record_param_op(const String &p_op, Mode p_mode);
	void _show_redo();
	void _hide_redo();
	void _toggle_redo();
	void _on_redo_value(double p_value, const String &p_key);
	void _on_redo_bool(bool p_value, const String &p_key);
	void _on_redo_color(const Color &p_value, const String &p_key);
	void _refresh_redo_fields();
	void _on_redo_option(int p_index, const String &p_key);
	void _redo_last();
	void _check_redo_valid();

	// B snap: weighted point accumulation
	struct SnapPick {
		Vector3 p;
		int weight = 1;
	};
	int snap_phase = 0; // 0 = source, 1 = target
	std::vector<SnapPick> snap_picks;
	Vector3 snap_source;
	bool snap_hover_valid = false;
	int snap_hover_kind = 0;
	bool snap_ctrl = false;
	bool snap_avg_valid = false;
	Vector3 snap_avg;
	void _change_prop_radius(Camera3D *p_cam, float p_factor);
	Vector3 prop_proj_axis; // the view direction when proportional editing is Projected (2D); zero: in 3D
	void _show_extrude_menu(Camera3D *p_cam);
	void _on_extrude_menu(int p_id);
	PopupMenu *extrude_menu = nullptr;
	PopupMenu *op_menu = nullptr;
	std::vector<String> menu_ops;
	uint64_t menu_cam_id = 0;
	String value_op;
	Vector3 value_axis_a, value_axis_b;
	uint64_t rmb_press_ms = 0;
	Vector2 rmb_press_pos;
	bool rmb_pending = false;
	float rmb_moved = 0.0f;
	void _context_menu_deferred(uint64_t p_cam_id);
	Dictionary menu_last; // menu title -> op picked last time (the menu opens with it under the cursor)
	String menu_title;
	// Select Linked (L) can be adjusted afterwards (delimit, deselect)
	hewn::Selection linked_sel_before;
	// Checker Deselect: from the selection as it was, by the steps from its first element
	hewn::Selection checker_sel_before;
	void checker_deselect();
	void _delete_selected(hewn::Mesh &m, int p_kind);
	void _apply_checker();
	int normal_reference = -1; // keep the last selected face while adjusting the angle
	void _apply_mesh_selection(const String &p_op);
	void select_by_normal();
	void knife_project(); // the active mesh cut along the outlines of the other edited meshes, seen from the view
	void align_world_uv(bool p_to_face); // the selected faces' world UVs: on their own plane, or along the nearest axis
	void _apply_by_normal();
	int linked_seed_face = -1;
	void _show_menu(Camera3D *p_cam, const String &p_title, const std::vector<std::pair<String, String>> &p_items);
	void _on_menu_id(int p_id);
	std::map<String, std::vector<std::pair<String, String>>> menu_subs; // "sub:<key>" items: their categories
	void _object_menu(Camera3D *p_cam);
	void _run_object_op(const String &p_op);
	std::vector<HewnMesh3D *> _selected_meshes() const;
	void _context_menu(Camera3D *p_cam);
	void _delete_menu(Camera3D *p_cam);
	void _run_menu_op(Camera3D *p_cam, const String &p_op);
	std::vector<std::pair<String, String>> object_menu_items(); // (the object mode's right click menu, its submenus in it)
	ObjectID op_cam; // (the view the last menu was opened in: Project from View)
	static bool is_unwrap_op(const String &p_op);
	void _unwrap_op(const String &p_op, HewnMesh3D *p_n); // (hw_unwrap_ui.cpp) seams by angle, unwraps, projections, Quadrify, Relax
	void _add_menu(Camera3D *p_cam);
	bool _menu_check(const String &p_key) const;
	void _menu_toggle(const String &p_key);
	Vector2 menu_popup_at = Vector2(-1, -1);
	uint64_t menu_hidden_msec = 0;
	void _on_menu_hidden();
	bool adding_from_menu = false; // (start_placing: at the 3D cursor at once when create_at_cursor)
	bool shape_make_area = false; // (the box drawn becomes an Area3D)
	// what the drawn shape becomes instead: "plan" (a floor plan of the rectangle), "roof" (a roof on the box),
	// "curve:<kind>" (a curve through the corners clicked, of an Add > Curve kind)
	String shape_make;
	void _make_from_drawn(HewnMesh3D *p_node, const String &p_what);
	void _box_to_roof(HewnMesh3D *p_node) const;
	HewnCurve3D *_make_floor_plan(float p_w, float p_d, const Transform3D &p_xf);
	HewnBuilding3D *_selected_building() const;
	void building_op(const String &p_op);
	// a shape drawn through points (a wall, a sweep, stairs) as a curve with it following (its points the curve's)
	HewnCurve3D *_shape_on_curve(HewnMesh3D *p_node, bool p_reparent);
	void shape_to_curve();
	bool shape_make_cutter = false; // (... or a cutter)
	bool image_add_at_cursor = true;
	bool image_making = false; // (a picture's node made for the placing)
	Node3D *image_made = nullptr;
	PackedStringArray image_place_paths;
	Node3D *_make_kind_node(const String &p_kind);

public:
	void show_add_menu_at(const Vector2 &p_screen_pos);
	bool create_at_cursor = false; // Add menu: everything at the 3D cursor with its defaults (else drawn / placed with the mouse)

private:
	// Editor Settings > Shortcuts > Hewn
	void _register_shortcuts();
	bool command_key(const Ref<InputEventKey> &key, Camera3D *camera, bool uv);
	void show_commands(Camera3D *camera, bool uv, bool favorites);
	void command_button();
	std::vector<std::pair<String, String>> add_items();
	std::vector<std::pair<String, String>> uv_items();
	int32_t _remap_key(Camera3D *p_cam, const Ref<InputEventKey> &p_key);
	bool remapping = false;
	void _start_value_modal(Camera3D *p_cam, const String &p_op);
	void _value_op_apply(const String &p_op, float p_value);
	void _store_value_params(const String &p_op);
	float _value_from_mouse(Camera3D *p_cam) const;
	void _on_extrude_menu_cam(Camera3D *p_cam, int p_id);
	void _apply_select_linked();
	void _separate(const String &p_how);
	enum ExtrudeKind { EX_NORMAL, EX_NORMALS, EX_INDIVIDUAL, EX_FREE, EX_CURSOR };
	int edit_tool = TOOLCOL_SELECT;
	bool _selection_drag_hit(Camera3D *cam);
	bool _width_handle(Camera3D *cam, Vector2 pos, Control *overlay = nullptr);
	int drag_extrude_kind = EX_NORMAL;
	bool extrude_even = false, extrude_flip = false;
	float extrude_distance = 0;
	Vector3 extrude_direction;
	bool _extrude_frame(Vector3 &center, Vector3 &axis) const;
	bool _extrude_arrow(Camera3D *cam, Vector2 pos, Control *overlay = nullptr);
	bool _begin_extrude_drag(Camera3D *cam);
	void _update_extrude_drag(Camera3D *cam, bool snap);
	void _finish_extrude_drag(bool confirm);
	std::vector<Vector3> extrude_offsets;
	void _prepare_extrusion(HewnMesh3D *n, int kind, bool even, bool flip);
	void _move_extrusion(HewnMesh3D *n, Vector3 direction, float distance);
	bool _extrude_edges_verts(hewn::Mesh &m, hewn::Selection &s, float p_dist);
	uint64_t extrude_cam_id = 0;
	int extrude_kind = 1; // 1 along normals, 2 individual faces
	Vector3 snap_hover;

	// snap candidates (world): vertices and edges of every Hewn mesh in the scene
	std::vector<Vector3> cand_points;
	std::vector<std::pair<Vector3, Vector3>> cand_edges;
	std::unordered_set<int> cand_skip_faces; // edited-mesh faces touching moving vertices
	std::unordered_map<uint64_t, std::unordered_set<int>> cand_skip_other; // (the same for the other edited meshes)
	std::vector<Vector3> cand_face_centers;
	// ... and of the other meshes (MeshInstance3D): their triangles, for the surface under the mouse
	std::vector<Vector3> cand_tris;
	void _gather_plain_meshes(bool p_skip_moving);
	bool _raycast_cand_tris(const Vector3 &p_from, const Vector3 &p_dir, Vector3 &r_hit) const;

	// knife
	struct KnifeClick {
		int face = -1; // -1: in empty space (or on a wire): moved onto the first edge the cut meets
		Vector3 local;
	};

	std::vector<KnifeClick> knife_points; // the cut being drawn
	std::vector<std::vector<KnifeClick>> knife_done; // the cuts ended with RMB
	bool knife_hover_valid = false;
	KnifeClick knife_hover;

	// loop cut
	hewn::Edge loop_edge = hewn::Edge(-1, -1);
	int loop_cuts = 1;
	float loop_t = 0.5f;
	int loop_phase = 0; // 0 choose the ring, 1 slide

	// vertex / edge slide (GG)
	std::vector<int> slide_to; // per modal vertex: the neighbor it slides towards (-1 = stays)
	bool slide_unclamped = false; // C: allow sliding past the ends (extends the edge)

	// shape drawing
	int shape_type = 1;
	int shape_state = 0; // 0 waiting, 1 base, 2 height, 3 the first side of a turned box (Shift)
	String shape_num; // the height typed from the keyboard (shape_state 2; Enter: done)
	int f2_new_vertex = -1; // F on a border vertex made this one: it is moved at once (F2's autograb)
	bool shape_fixed_side = false; // turned box: shape_b.x is the drawn side
	float shape_side_len = 0.0f;
	bool tool_alt = false; // Alt held: the drawing plane stays
	bool plane_lock_valid = false;
	Vector3 plane_lock_origin, plane_lock_n, plane_lock_u, plane_lock_v;
	// Ctrl held before the first click: the plane of the surface under the cursor stays, past the
	// face's edges, until Ctrl is let go
	bool ctrl_lock_valid = false;
	Vector3 ctrl_lock_origin, ctrl_lock_n, ctrl_lock_u, ctrl_lock_v;
	Vector3 shape_origin, shape_n, shape_u, shape_v;
	Vector2 shape_a, shape_b;
	float shape_h = 0.0f, shape_t0 = 0.0f;
	Vector2 shape_press;
	std::vector<Vector2> wall_pts; // wall corners (plane coordinates) while drawing a wall
	std::vector<float> wall_hs; // their heights along the surface normal (H while drawing)
	float wall_cur_h = 0.0f, wall_h_t0 = 0.0f; // the next corner's height
	bool wall_h_mode = false; // H: the mouse sets the next corner's height
	bool tool_ctrl = false; // Ctrl held during the creation tools (inverts snapping)
	// Snap marker of the creation tools: where the point goes (or went) when snapping is on.
	bool snap_mark_valid = false;
	bool snap_mark_geom = false; // on a vertex / edge (not just the grid)
	int snap_mark_kind = 0; // hw_editor::SnapKind
	Vector3 snap_mark;
	mutable bool last_snap_geom = false;
	mutable int last_snap_kind = 0; // what _snap_target found (hw_editor::SnapKind)
	void _draw_snap_mark(Control *p_overlay, Camera3D *p_cam);
	bool _anything_selected() const;
	void _uvt_pick_base(Camera3D *p_cam);
	int ruler_hover_kind = 3; // (hw_editor::SnapKind of the ruler's point)
	bool _snap_height(Camera3D *p_cam, const Vector3 &p_base, const Vector3 &p_n, float &r_h);
	// knife angle constraint (A): 0 off, 1 screen space, 2 surface; 30 degree steps.
	int angle_lock = 0;
	Vector2 _angle_constrain(Camera3D *p_cam, const Vector2 &p_pos, const Vector3 &p_last, const Vector3 &p_n, const Vector3 &p_ref) const;
	String _angle_lock_text() const;
	PackedVector3Array poly_edit_orig; // base points before editing a Poly Shape (restored on cancel)
	PackedInt32Array poly_edit_gaps_orig; // (a sweep's gaps before)
	std::vector<char> poly_gaps; // (a sweep's segments left out while its points are edited: per segment)
	bool poly_edit_loop = false; // (a closed sweep: its last point joined to the first)
	bool poly_edit_sweep = false;
	PackedInt32Array _poly_gaps_packed() const;
	bool grid_hover_valid = false;
	Vector3 grid_hover, grid_hover_n, grid_hover_u, grid_hover_v;
	bool _surface_frame(Camera3D *p_cam, const Vector2 &p_pos, Vector3 &r_origin, Vector3 &r_n, Vector3 &r_u, Vector3 &r_v) const;
	// Axes on a drawing plane: the X (else Z) of the transform orientation, laid onto the plane.
	void _plane_axes(const Vector3 &p_n, Vector3 &r_u, Vector3 &r_v) const;
	void _shape_footprint(Vector2 &r_min, Vector2 &r_max) const;
	void _draw_surface_grid(Control *p_overlay, Camera3D *p_cam, const Vector3 &p_center, const Vector3 &p_u, const Vector3 &p_v);
	// Shape parameters panel (hw_shape_panel.cpp): bottom left of the viewport while a parametric
	// shape is selected in object mode (until its geometry is edited).
	PanelContainer *shape_panel = nullptr;
	GridContainer *shape_body = nullptr;
	Dictionary shape_groups_open; // group title -> shown (the shape panel's foldable groups)
	void _on_shape_group(const String &p_group);
	uint64_t shape_panel_node = 0;
	Dictionary shape_panel_values; // what the panel shows (rebuilt when undo / the inspector changes them)
	int shape_panel_type = -1;
	void _update_shape_panel();
	void _hide_shape_panel();
	// (hw_obj_panel.cpp) the main properties of a selected light / entity / trigger / sound / decal / overlay / cutter
	PanelContainer *obj_panel = nullptr;
	GridContainer *obj_body = nullptr;
	uint64_t obj_panel_node = 0;
	Dictionary obj_panel_values;
	void _update_obj_panel();
	void _set_obj_prop(const Variant &p_value, const String &p_prop);
	void _on_obj_float(double p_value, const String &p_prop, int p_axis);
	void _on_obj_bool(bool p_value, const String &p_prop);
	void _on_obj_option(int p_index, const String &p_prop);
	void _on_obj_color(const Color &p_color, const String &p_prop);
	void _on_obj_text(const String &p_text, const String &p_prop);
	void _on_obj_entity_value(const String &p_text, const String &p_key);
	void _on_obj_apply_cutter();
	void edit_frame_shape(); // (the panel's object: a cutter, windows or a building - its frame's own profile)
	void cutters_to_mesh(); // the selected cutters as mesh cutters (edited as meshes, cutting by a boolean)
	bool obj_link_size = true; // a decal's / overlay's size: one factor for all sides (the chain)
	void _on_obj_link(bool p_on);
	void _on_obj_layer(bool p_on, const String &p_prop, int p_bit);
	void _on_obj_aim();
	void _on_obj_picture(const String &p_path);
	void _on_obj_picture_browse();
	EditorFileDialog *obj_pic_dialog = nullptr;
	void _on_obj_camera_to_view();
	class SubViewport *cam_preview_vp = nullptr;
	void _update_camera_preview(Camera3D *p_cam);
	ObjectID aim_light; // the spot light aimed with the next click (its panel's Aim button)
	Transform3D aim_before;
	ObjectID place_copy_from; // W: another one like it - its panel's values
	void _on_shape_value(double p_value, const String &p_name);
	void _on_shape_bool(bool p_value, const String &p_name);
	void _on_shape_option(int p_index, const String &p_name);
	// "What next" action on W after a tool: e.g. a new box turns into a room. It stays
	// armed while the mesh is not changed otherwise.
	struct PendingMesh {
		uint64_t id = 0;
		uint64_t revision = 0;
	};
	String pending_action;
	std::vector<PendingMesh> pending_meshes;
	std::vector<std::pair<int, std::vector<int>>> pending_loops; // (index in pending_meshes, a hole in cap order)
	float pending_depth = 0.5f;
	ObjectID pending_cutter; // a non-destructive cut: W lines it (a corridor / alcove mesh inside the cutter)
	Transform3D pending_cutter_xf;
	std::vector<ObjectID> pending_cut_meshes; // ... the meshes it cuts
	std::vector<Dictionary> pending_precut; // "folded": the meshes before the cut
	std::vector<std::vector<hewn::ops::CutPlane>> pending_parts; // ... and the cut volume (world)
	void _arm_pending(const String &p_action, HewnMesh3D *p_node);
	void _arm_pending_loops(const String &p_action, const std::vector<HewnMesh3D *> &p_meshes, const std::vector<std::pair<int, std::vector<int>>> &p_loops);
	void _keep_pending(HewnMesh3D *p_node); // (changed through the shape panel: still the same action)
	// Level tools (hw_level.cpp): cuts drawn like the shapes and Clip.
	int shape_cut = 0; // the shape tool draws a cut: 1 box, 2 cylinder
	bool poly_cut = false; // the poly tool draws a prism cut
	bool cut_infinite = false; // orthogonal view: through everything
	void _apply_shape_cut();
	void _apply_prism_cut(const std::vector<Vector3> &p_pts, float p_height);
	int _apply_cut_world(const std::vector<std::vector<hewn::ops::CutPlane>> &p_parts, float p_depth);
	// The last Box / Cylinder / Prism Cut, for its panel: destructive (the meshes) or a cutter node.
	struct LastCut {
		std::vector<std::vector<hewn::ops::CutPlane>> parts;
		float depth = 0.5f;
		int shape = 0; // HewnCutter3D::Shape
		Transform3D xf;
		Vector3 size;
		int sides = 16;
		PackedVector2Array points;
		int64_t history = -1, version = -1;
		int steps = 1; // undo steps it took (the cut, and its corridor / alcove)
		int64_t empty_version = -1; // (a cut that reached nothing: the scene's history then, its panel goes when it moves on)
	} last_cut;
	// (the cut's panel goes when anything else is done: the selection and the mode as the cut left them, another
	// history moving on while it is not the cut's own doing)
	std::vector<ObjectID> cut_sel;
	int cut_mode = -1;
	bool cut_running = false;
	void _cut_snapshot();
	bool _cut_left_behind();
	HewnMesh3D *last_cut_first = nullptr; // (the first mesh the last destructive cut changed)
	std::vector<std::pair<ObjectID, std::vector<int>>> last_cut_holes; // (its holes: each mesh's loops, just after it)
	int _cut_frames(); // the frames the panel asks for round those holes (sweeps on curves): one undo step, how many
	int _cut_frame_sides();
	void _run_cut(bool p_redo);
	bool _cut_panel_valid();
	std::vector<HewnMesh3D *> _level_targets(PackedInt32Array *r_faces) const;
	int clip_state = 0;
	int clip_mode = 1; // 0 split only, 1 remove the front (keep the back), 2 remove the back (keep the front)
	Vector3 clip_a, clip_b;
	std::vector<Vector3> clip_pts, clip_nrms; // the clicked points (2 or 3) and the surface normals there
	Vector3 clip_hover, clip_hover_n;
	bool clip_hover_valid = false;
	int clip_drag = -1; // (a placed point being dragged)
	bool _clip_pick(Camera3D *p_cam, const Vector2 &p_pos, Vector3 &r_point, Vector3 &r_n, bool p_free) const;
	int32_t _clip_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_clip(Control *p_overlay, Camera3D *p_cam);
	bool _clip_plane(Vector3 &r_point, Vector3 &r_normal) const;
	void _apply_clip();
	// its Last Operation panel: the meshes before and
	// after it (the "after" ones are shared with the history step, so a change rewrites it)
	std::vector<ObjectID> clip_nodes;
	std::vector<Dictionary> clip_before, clip_after;
	std::vector<Dictionary> clip_after_holder; // (the history step's packed "after" of each)
	std::vector<int> clip_faces;
	Vector3 clip_point, clip_normal;
	int64_t clip_version = -1;
	void _clip_run(bool p_redo);
	bool _clip_panel_valid();
	// texture painting: Alt+LMB from the one selected face onto others, Ctrl+Alt: UV only,
	// Alt+RMB: pick from the clicked face; T: the texture along the face edge under the mouse
	bool tex_paint = false;
	bool tex_uv_only = false;
	int tex_last = -1;
	// faces given the selected face's texture since it was selected (Alt+click or drag alike): a new one takes
	// it from one of them next to it, so clicking face by face runs on like a drag does
	std::vector<int> tex_chain;
	int tex_chain_sel = -1;
	uint64_t tex_chain_mesh = 0;
	int _tex_source(HewnMesh3D *p_node, int p_sel, int p_face);
	Dictionary tex_before;
	uint64_t tex_src_mesh = 0, tex_last_mesh = 0; // (a drag: the face painted last gives the next one its texture)
	int tex_src_face = -1;
	Dictionary tex_touched; // (the meshes painted in this drag: their states before)
	int32_t _texture_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	HewnMesh3D *_pending_target() const;
	bool _run_pending();
	void _draw_pending(Control *p_overlay);
	String _pending_text() const;
	void _set_shape_value(const String &p_name, float p_value);
	std::vector<HewnMesh3D *> _shape_targets(HewnMesh3D *p_main) const; // (it and the other selected shapes of its type)
	void _on_shape_mesh(const Ref<Resource> &p_res, const String &p_prop);
	void _on_shape_edit_base();
	Control *_main_surface() const;
	Camera3D *_viewport_camera() const;
	bool bar_shown = false; // the header was laid out since it last appeared
	bool _shape_begin(Camera3D *p_cam, const Vector2 &p_pos);
	bool _shape_plane_point(Camera3D *p_cam, const Vector2 &p_pos, Vector2 &r_uv) const;
	void _finish_shape();
	bool _configure_shape_node(HewnMesh3D *p_node, bool p_preview) const;
	void _new_object_uv(HewnMesh3D *p_node) const; // the UV tab's World UV settings on a new object
	float _world_uv_scale() const;
	int32_t _shape_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	int32_t _shape_input_impl(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	// live preview of the shape being drawn (an internal, unsaved node in the edited scene)
	uint64_t shape_preview_id = 0;
	int shape_dir = 0; // R while drawing: the direction variant (stairs, door, arch, prism)
	void _update_shape_preview();
	HashMap<String, float> shape_wheel; // (the steps / sides chosen with the wheel while a shape is drawn)
	void _remove_shape_preview();
	void _draw_shape_tool(Control *p_overlay, Camera3D *p_cam);
	void _draw_length_label(Control *p_overlay, Camera3D *p_cam, const Vector3 &p_a, const Vector3 &p_b);

	// bisect
	int bisect_state = 0;
	Vector2 bisect_a;
	// the plane of the last bisect, while its panel shows: an arrow moves it along its normal, two rings turn it
	int bisect_drag = 0; // 0 none, 1 the arrow, 2 / 3 the rings (about its two axes in the plane)
	Vector2 bisect_drag_mouse;
	Vector3 bisect_drag_p, bisect_drag_n;
	bool _bisect_widget_on() const;
	bool _bisect_frame(Vector3 &r_p, Vector3 &r_n, Vector3 &r_u, Vector3 &r_v, float &r_ext);
	int _bisect_widget_hit(Camera3D *p_cam, const Vector2 &p_pos);
	int32_t _bisect_widget_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_bisect_widget(Control *p_overlay, Camera3D *p_cam);
	int32_t _bisect_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_bisect(Control *p_overlay, Camera3D *p_cam);

	// vertex paint
	bool painting = false;
	float paint_radius = 40.0f; // px
	float paint_strength = 0.5f;
	int32_t _paint_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	// Shift + drag with the brush (Krita): the radius by the horizontal motion, the cursor kept where it was
	bool paint_resizing = false, paint_pick_pending = false;
	Vector2 paint_resize_at;
	float paint_resize_r0 = 0.0f, paint_resize_dx = 0.0f;
	bool _paint_wheel(const Ref<InputEventMouseButton> &p_mb); // Ctrl / Shift + wheel: radius / strength
	bool paint_resize_strength = false;
	float paint_resize_s0 = 0.0f;

	void _draw_paint(Control *p_overlay, Camera3D *p_cam);

	// rulers: they stay until removed (X / Del over one); 3 points = protractor
	struct RulerItem {
		std::vector<Vector3> p; // a, b  or  a, vertex (angle), b
	};
	std::vector<RulerItem> rulers;
	int ruler_state = 0; // 1: the new ruler's end follows the mouse until the next click
	bool ruler_line = false; // (Add > Mesh > Line: the ruler's two points become an edge of its own)
	bool ruler_rope = false; // (Add > Curve > Rope: between the ruler's two points a rope hangs)
	Vector3 rope_a, rope_b;
	ObjectID rope_node; // (the rope made: its panel changes it in place, no new node each time)
	std::vector<Vector3> rope_tris; // (the surfaces it may hang on, kept while its panel changes it)
	AABB rope_tris_box;
	bool _scene_rope();
	int32_t _object_rmb(Camera3D *p_camera, const Ref<InputEvent> &p_event);
	void _pieces_as_objects(HewnMesh3D *n, const hewn::Mesh &p_result, const TypedArray<HewnModifier> &p_rest);
	void add_floor_plan(); // (hw_plan.cpp)
	Vector3 poly_drag_start; // (the dragged point where the drag began: Ctrl moves it up / down from there)
	bool poly_roof = false; // (the poly tool draws a roof's outline: no height, a Roof made)
	void plan_add(const String &p_what);
	void _on_shape_text(TextEdit *p_edit);
	void _on_shape_font(const Ref<Resource> &p_res);
	// a column's / sweep's profile edited in the view (hw_profile3d.cpp)
	bool prof3d_on = false;
	uint64_t prof3d_node = 0; // (the object it was turned on for: another one selected, it is off)
	int prof3d_drag = -1; // (0 the picked point, 1000 + k a size, 2000 / 2001 the picked point's handle in / out)
	int prof3d_sel_place = -1, prof3d_sel_point = -1;
	Vector2 prof3d_press;
	bool prof3d_moved = false;
	String prof3d_size_param;
	float prof3d_size_before = 0.0f;
	Vector3 prof3d_size_at, prof3d_size_axis;
	Ref<HewnProfile> prof3d_res;
	Dictionary prof3d_before;
	// a sweep's Custom curve is fitted to its width / height: while it is edited the sizes and the offsets follow, so
	// the points not moved stay where they are (the values and the curve's box when the edit began)
	bool prof3d_fit = false;
	float prof3d_fit_v[5] = {}; // (width, height, drop, offset x, offset y)
	Vector2 prof3d_fit_mn, prof3d_fit_sz;
	Dictionary prof3d_params_before;
	void _prof3d_fit_begin(HewnMesh3D *p_node);
	void _prof3d_fit_apply(HewnMesh3D *p_node);
	void _prof3d_record(HewnMesh3D *p_node, const String &p_action);
	int _prof3d_curve_at(Camera3D *p_cam, const HwProfPlace &p_place, const Vector2 &p_mouse, Vector2 &r_point);
	void _prof3d_places(std::vector<HwProfPlace> &r_places, std::vector<HwSizeHandle> &r_sizes, HewnMesh3D **r_node);
	bool _op_prof_live();
	bool _prof3d_any();
	Ref<HewnProfile> default_shape_profile(int p_type);
	HewnMesh3D *_prof3d_target() const;
	void set_profile_in_view(bool p_on);
	void _draw_profile_in_view(Control *p_overlay, Camera3D *p_cam);
	int32_t _profile_in_view_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	// the last bridge's handles (world): drawn while its panel is up, dragged to bend it
	bool bridge_handles = false;
	Vector3 bridge_ca, bridge_cb, bridge_ha, bridge_hb;
	int bridge_drag = -1; // (0: the first handle, 1: the second)
	bool bridge_moved = false;
	// the bridge's steps (made, each handle's move): undo / redo between them keeps its panel and handles
	struct BridgeStep {
		int64_t version = -1;
		Dictionary after, params;
		Dictionary after_holder; // (its step's packed "after")
		Vector3 ca, cb, ha, hb;
	};
	std::vector<BridgeStep> bridge_steps;
	BridgeStep _bridge_step(int64_t p_version, const Dictionary &p_after);
	bool _bridge_step_restore(int64_t p_version);
	Dictionary bridge_drag_before; // (the mesh as the drag found it: the handle's move undone back to it)
	hewn::ops::BridgeShape _bridge_shape(const String &p_op);
	void _bridge_shape_made(const hewn::ops::BridgeShape &p_shape, const Transform3D &p_xf);
	bool _bridge_handles_live();
	void _draw_bridge_handles(Control *p_overlay, Camera3D *p_cam);
	int32_t _bridge_handle_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _ruler_make_line();
	void add_vertex_mesh();
	int ruler_drag = -1, ruler_drag_pt = -1; // ruler / point being dragged
	int ruler_hover_item = -1, ruler_hover_pt = -1; // under the mouse (point -1: on a segment)
	bool ruler_hover_valid = false;
	Vector3 ruler_hover;
	bool ruler_moved = false;
	Vector2 ruler_press;
	void _ruler_hit(Camera3D *p_cam, const Vector2 &p_pos, int &r_item, int &r_pt, int &r_seg) const;
	void _draw_rulers(Control *p_overlay, Camera3D *p_cam);
	void _place_cursor(Camera3D *p_cam, const Vector2 &p_pos, bool p_ctrl = false);
	void start_cursor_tool();
	bool cursor_once = false; // (Shift+X: done after one click)
	// G / R with the mouse over the 3D cursor (or Shift+S): it moves / turns like an object, X / Y / Z: an
	// axis, snapping as for objects (Ctrl: the other way), click / Enter: done, RMB / Esc: back
	int cursor_xf = 0; // 0 none, 1 move, 2 rotate
	int cursor_xf_axis = -1;
	Vector3 cursor_xf_pos0;
	Basis cursor_xf_basis0;
	Vector2 cursor_xf_mouse0;
	float cursor_xf_t0 = 0.0f;
	bool _mouse_near_cursor(Camera3D *p_cam) const;
	void _start_cursor_xf(Camera3D *p_cam, int p_kind);
	void _cursor_xf_update(Camera3D *p_cam, bool p_ctrl);

	// box cutter
	int cutter_state = 0; // 0 idle, 1 drawing, 2 ngon points, 3 depth
	Vector3 cutter_origin, cutter_n, cutter_u, cutter_v; // drawing plane (world)
	Vector2 cutter_a, cutter_b; // plane coords of the drag
	Vector2 cutter_press_at; // (where the first corner was pressed: let go there, the second corner is a click)
	bool cutter_hover_valid = false; // the grid under the mouse before the first corner
	Vector3 cutter_hover, cutter_hover_u, cutter_hover_v;
	bool cutter_square = false;
	bool cutter_centered = false;
	std::vector<Vector2> cutter_poly;
	float cutter_depth = 0.0f;
	float cutter_t0 = 0.0f;
	int cutter_material = 0;
	int cutter_op = CUTTER_CUT;

	// poly shape
	std::vector<Vector3> poly_points; // world
	Vector3 poly_origin, poly_n;
	bool poly_cursor_valid = false; // where the next point would go (live preview of a new Poly Shape)
	Vector3 poly_cursor;
	void _setup_poly_node(HewnMesh3D *p_node, const std::vector<Vector3> &p_pts, float p_height) const;
	void _update_poly_preview();
	bool poly_has_plane = false;
	int poly_phase = 0; // 0 points, 1 height
	int poly_drag_point = -1;
	bool poly_dragging = false;
	Vector2 poly_press_pos;
	float poly_height_value = 1.0f;
	float poly_t0 = 0.0f;
	Vector3 poly_hbase; // the height is measured along the normal through this point (under the mouse at the start)
	uint64_t poly_edit_id = 0; // node whose shape is being edited
	bool poly_edit_wall = false; // editing the points of a wall (an open path)
	Transform3D poly_edit_xf; // its transform before (a straight wall becomes a path wall)

	Camera3D *_camera_for_overlay(Control *p_overlay) const;
	bool _ray(Camera3D *p_cam, const Vector2 &p_pos, Vector3 &r_from, Vector3 &r_dir) const;
	int _raycast_face(const Vector3 &p_from, const Vector3 &p_dir, float *r_dist = nullptr) const;
	bool _raycast_scene(const Vector3 &p_from, const Vector3 &p_dir, Vector3 &r_hit, Vector3 &r_normal, HewnMesh3D **r_node = nullptr, int *r_face = nullptr, bool p_skip_moving = false) const;
	bool _visible(Camera3D *p_cam, const Vector3 &p_world) const;
	// (the edited mesh's triangle tree, made again when its positions / faces change; the answers of
	// _visible kept while the camera, the mesh and the view stay)
	mutable std::shared_ptr<hw_editor::TriBVH> bvh;
	mutable uint64_t bvh_node = 0, bvh_rev = ~0ull, bvh_hash = 0, bvh_frame = ~0ull;
	struct VisKey {
		uint64_t cam = 0, node = 0, geo = 0;
		Transform3D cam_xf, node_xf;
		float fov = 0, size = 0, znear = 0, zfar = 0, hoff = 0, voff = 0;
		int proj = -1;
		Vector2 vp;
		bool cull = false;
		bool operator==(const VisKey &o) const {
			return cam == o.cam && node == o.node && geo == o.geo && cam_xf == o.cam_xf && node_xf == o.node_xf && fov == o.fov && size == o.size &&
					znear == o.znear && zfar == o.zfar && hoff == o.hoff && voff == o.voff && proj == o.proj && vp == o.vp && cull == o.cull;
		}
	};
	mutable VisKey vis_key;
	mutable std::unordered_map<uint64_t, char> vis_memo;
	const hw_editor::TriBVH *_bvh_sync(HewnMesh3D *p_node) const;
	void _pick(Camera3D *p_cam, const Vector2 &p_pos, int &r_vert, hewn::Edge &r_edge, int &r_face) const;
	void _pick_mode(Camera3D *p_cam, const Vector2 &p_pos, Mode p_mode, int &r_vert, hewn::Edge &r_edge, int &r_face) const;
	void _click_select(Camera3D *p_cam, const Vector2 &p_pos, bool p_shift, bool p_ctrl, bool p_alt, bool p_double);
	void _box_select(Camera3D *p_cam, const Rect2 &p_rect, bool p_shift, bool p_ctrl);
	std::vector<int> _selected_verts() const;
	bool _pivot(Vector3 &r_world) const;
	float _handle_size(Camera3D *p_cam, const Vector3 &p_world) const;
	float _gizmo_length(Camera3D *p_cam, const Vector3 &p_world) const;
	float _world_per_pixel(Camera3D *p_cam, const Vector3 &p_world) const;
	int _handle_hit(Camera3D *p_cam, const Vector2 &p_pos) const;
	void _begin_handle_drag(Camera3D *p_cam, int p_axis, bool p_shift);
	void _update_handle_drag(Camera3D *p_cam, const Vector2 &p_pos, bool p_snap, bool p_magnet);
	float _axis_param(Camera3D *p_cam, const Vector2 &p_pos, const Vector3 &p_origin, const Vector3 &p_dir) const;
	bool _plane_hit(Camera3D *p_cam, const Vector2 &p_pos, const Vector3 &p_origin, const Vector3 &p_n, Vector3 &r_hit) const;
	// A move's way from the mouse's (from p_from to p_to on the screen), at the pivot: along an axis / in a plane. Where
	// the axis points nearly at the camera (the plane is seen nearly edge on) by the mouse's way on the screen, at most a
	// few times as fast as in the view's plane; else where the mouse ray meets the axis / the plane.
	float _drag_axis(Camera3D *p_cam, const Vector3 &p_pivot, const Vector3 &p_dir, const Vector2 &p_from, const Vector2 &p_to) const;
	bool _drag_plane(Camera3D *p_cam, const Vector3 &p_pivot, const Vector3 &p_n, const Vector2 &p_from, const Vector2 &p_to, Vector3 &r_delta) const;
	void _draw_handles(Control *p_overlay, Camera3D *p_cam);
	void _set_godot_gizmo_hidden(bool p_hidden);
	void _on_editor_selection_changed();
	void _validate_edited();
	void _on_obj_file(const String &p_path);
	EditorFileDialog *gltf_dialog = nullptr;
	void _on_gltf_file(const String &p_path);
	// Game (hw_game_ui.cpp): the level baked into a plain scene / glTF, lightmap UV2 for all meshes.
	EditorFileDialog *bake_dialog = nullptr;
	EditorFileDialog *scene_gltf_dialog = nullptr;
	void _on_bake_file(const String &p_path);
	void _on_scene_gltf_file(const String &p_path);
	Dictionary _bake_options() const;
	// the window of the bake's options (0: a level, 1: a glTF file), remembered in the project; then the file is asked for
	ConfirmationDialog *bake_opts = nullptr;
	CheckBox *bo_occl = nullptr, *bo_merge = nullptr, *bo_split = nullptr, *bo_plain = nullptr, *bo_coll = nullptr, *bo_lod = nullptr, *bo_range = nullptr, *bo_hidden = nullptr;
	SpinBox *bo_occl_min = nullptr, *bo_cell = nullptr, *bo_split_size = nullptr;
	ScrollContainer *bo_scroll = nullptr; // (a screen too low for all of it: it scrolls)
	VBoxContainer *bo_body = nullptr;
	Label *bo_warn = nullptr;
	Button *bo_fix = nullptr;
	Control *bo_occl_row = nullptr;
	int bake_kind = 0;
	void _open_bake_options(int p_kind);
	void _on_bake_options_ok();
	void _on_bake_fix_occlusion();
	void _bake_refresh_warning();
	void play_baked(); // the level baked to a temporary file and run: as the exported game will be
	Node3D *_create_parent() const;
	bool _ensure_scene_root();
	void _on_history_version();
	void _early_notice();
	void _on_into_keep_overlap(bool p_on);
	void _add_node_with_undo(Node3D *p_node, const String &p_action, Node3D *p_parent = nullptr);
	// operations on the selected objects with a panel (hw_scene_ops.cpp): the undo step to take back for a new value
	struct {
		int64_t history = -1;
		int64_t version = 0;
	} scene_op;
	std::vector<ObjectID> scene_op_targets;
	// physics placement (hw_physics_place.cpp): the selected objects as bodies of a space of their own
	struct PhysItem {
		ObjectID node;
		RID body, shape;
		Transform3D start;
		Vector3 scale;
	};
	bool phys_on = false;
	RID phys_space, phys_world;
	bool phys_world_was = false;
	std::vector<PhysItem> phys_items;
	std::vector<RID> phys_statics, phys_static_shapes;
	int phys_grab = -1;
	Vector3 phys_grab_local;
	float phys_grab_depth = 1.0f;
	ObjectID phys_cam;
	void start_physics();
	void _physics_stop(bool p_apply);
	void _phys_step();
	int32_t _physics_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	// object mode's circle select: the objects' points on the screen (taken when the drag begins)
	bool obj_circle_drag = false, obj_circle_deselect = false;
	std::vector<std::pair<ObjectID, std::vector<Vector2>>> obj_circle_items;
	int32_t _obj_circle_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _obj_circle_apply();
	static bool is_scene_op(const String &p_op);
	void start_scene_op(const String &p_op);
	void _run_scene_op(bool p_redo);
	bool _scene_op_valid();
	bool _scene_to_collision();
	bool _scene_to_floor();
	bool _ray_scene_except(const Vector3 &p_from, const Vector3 &p_dir, const std::vector<Node *> &p_except, float &r_t, Vector3 &r_n) const;
	int shape_make_body = 0; // (Add > Physics, a box drawn: 0 an Area3D, 1 a StaticBody3D, 2 a CollisionShape3D alone)
	mutable ObjectID surface_hit; // the mesh _surface_frame found (a CSG model: new shapes become its brushes)
	ObjectID shape_surface; // ... at the first click of a shape
	ObjectID shape_into; // a shape started in edit mode is built into that mesh
	int shape_into_mode = 0;
	void _build_into(HewnMesh3D *p_target, HewnMesh3D *p_shape);
	int _merge_into(HewnMesh3D *p_target, HewnMesh3D *p_shape);
	// The shape last built into the edited mesh (kept off the tree): its Add panel changes that step of
	// the history in place, until anything else happens.
	HewnMesh3D *into_shape = nullptr;
	ObjectID into_target;
	Dictionary into_before, into_after;
	Dictionary into_after_holder; // (the history step's packed "after": changed with into_after)
	int64_t into_version = -1;
	bool _into_panel_valid();
	bool _line_cutter(bool p_corridor);
	void _scene_size_report(); // (hw_level.cpp) the nodes whose saved data is biggest
	AcceptDialog *size_dialog = nullptr;
	Tree *size_tree = nullptr;
	Label *size_label = nullptr;
	void _size_item_selected();
	// multi-object editing: Tab with several meshes selected edits them all. edited_id is the
	// active one (what the tools work on); the others are here. Operations run on each, as one undo step.
	std::vector<uint64_t> multi_ids;
	bool multi_running = false; // (run_op going over them)
	bool multi_merge = false; // (the next undo steps of the run join the first)
	// A field dragged (a number field, a slider, a spin box): the edits made meanwhile are one undo step, made
	// when the drag ends (Godot's inspector does the same). Arrow moves in a row: one step (merged ends).
	bool field_drag_pending = false;
	Dictionary field_drag_before;
	String field_drag_name;
	uint64_t field_drag_node = 0;
	bool merge_ends_next = false;
	bool _field_dragging() const;
	void _flush_field_drag();
	std::vector<std::pair<uint64_t, Dictionary>> multi_before; // G / R / S: the others as they were
	std::vector<int> modal_owner; // G / R / S: whose vertex each modal one is (0: the active, k: multi_ids[k - 1])
	bool modal_multi_ok = false;
	std::vector<HewnMesh3D *> edited_meshes() const;
	bool is_edited_mesh(const HewnMesh3D *p_node) const;
	void _set_active_mesh(HewnMesh3D *p_node);
	void _clear_multi();
	void curve_op(const String &p_op); // (hw_level.cpp) curve tools on the selected Path3D nodes
	// the painted channel of a corner (the vertex color or CUSTOM0..3), made when missing
	Color &_paint_value(hewn::Face &p_face, int p_corner, int p_channel);
	Color _paint_brush_value() const; // the color picker's color (times the scale for custom channels)
	void _toggle_vertex_color_view();
	// (hw_profile_editor.cpp) the profile window: columns, sweeps, the bevel's custom profile, doors / arches / wedges
	class HewnProfileDialog *profile_dialog = nullptr;
	void open_profile(const Ref<HewnProfile> &p_profile, const String &p_title, const Rect2 &p_clip, bool p_symmetry = false);
	Ref<HewnProfile> bevel_profile; // the bevel's Custom profile (saved with the project's editor data)
	Ref<HewnProfile> _bevel_profile();
	void _on_bevel_profile_changed();
	void edit_bevel_profile();
	Ref<HewnProfile> arch_profile; // Arch Edges' Curve shape (saved with the project's editor data)
	Ref<HewnProfile> bridge_profile; // the bridges' Custom Curve profile
	Ref<HewnProfile> _bridge_profile();
	void _on_bridge_profile_changed();
	void edit_bridge_profile();
	Ref<HewnProfile> _arch_profile();
	void _on_arch_profile_changed();
	void edit_arch_profile();
	// the drawn curve of the operation just done (a bevel's, an arch's): where it lies, world space
	String op_prof_op;
	hewn::ops::ProfileFrame op_prof_frame;
	void _op_profile_made(const String &p_op, const hewn::ops::ProfileFrame &p_frame, const Transform3D &p_xf);
	void edit_shape_profile(const String &p_which); // base / shaft / top / sweep / shape on the selected mesh
	void _on_shape_profile_button(int p_index);
	Ref<ShaderMaterial> vcolor_view[5];
	void _clear_into();
	void _rebuild_into();
	std::vector<std::vector<hewn::ops::CutPlane>> _shape_cut_parts(float p_h, bool p_infinite) const;
	void _draw_cut_intersections(Control *p_overlay, Camera3D *p_cam, const std::vector<std::vector<hewn::ops::CutPlane>> &p_parts) const;
	// CSG models
	void _csg_reparent(HewnMesh3D *p_model, bool p_new, Node *p_model_parent, const std::vector<HewnMesh3D *> &p_nodes, const std::vector<int> &p_ops,
			const String &p_action);
	HewnMesh3D *_new_csg_model(const Node3D *p_like) const;
	HewnMesh3D *_brush_at(Camera3D *p_cam, const Vector2 &p_pos, HewnMesh3D *p_model) const;
	void _select_brush_deferred(uint64_t p_id);
	void _check_brush_click(HewnMesh3D *p_selected);
	void _draw_brushes(Control *p_overlay, Camera3D *p_cam);
	bool _object_keys(Key p_code, bool p_ctrl, bool p_shift, bool p_alt);
	bool _any_mode_keys(Key p_code, bool p_ctrl, bool p_shift, bool p_alt);
	// X in object mode: as Godot's Delete, asks first, one undo step
	ConfirmationDialog *delobj_dialog = nullptr;
	void delete_objects_prompt();
	void _delete_objects();
	// arrows / Page Up / Page Down: the selection a grid step along the view's nearest axis;
	// Ctrl: objects copied first, faces extruded
	bool _arrow_keys(Camera3D *p_cam, const Ref<InputEventKey> &p_key);
	bool _alt_arrow_rotate(Camera3D *p_cam, Key p_code);
	// Shift + drag on a face: it moves along its normal (hw_facepush.cpp)
	int push_state = 0; // 0 none, 1 pressed on a face, 2 moving it
	ObjectID push_node, push_hover_node;
	int push_face = -1, push_hover_face = -1;
	Vector3 push_origin, push_n;
	Vector2 push_press;
	Dictionary push_before;
	std::vector<int> push_verts;
	Vector2 push_limits; // safe interval along the local face normal
	std::vector<Vector3> push_dirs; // (local) how each corner moves when the face's plane moves one unit: along the edge
	// that leaves the face there, so the faces around keep their planes
	Vector3 push_n_local;
	bool push_block = false; // Ctrl+Shift: a new block (an object of its own) on the face instead
	bool push_snapped = false; // (the face's plane brought to a vertex / edge / center: drawn)
	Vector3 push_snap_point;
	int push_snap_kind = 0;
	void _face_push_targets(HewnMesh3D *p_mesh);
	bool push_split = false; // Ctrl+Shift dragged inward: the object cut in two, the part dragged over is the new block
	hewn::Mesh push_orig; // the mesh as it was when the drag began
	hewn::Selection push_sel; // and its selection
	int push_plane_face = -1; // the dragged face in push_source when it moves as a plane
	Ref<InputEventMouseButton> push_click; // original press held until a drag starts or the click is released
	ObjectID push_block_node;
	hewn::Mesh push_source;
	bool push_planes = false; // a convex block: the face moves as a plane, the block made again from its planes
	float push_dist = 0.0f;
	std::vector<HewnMesh3D *> _face_push_meshes() const;
	bool _face_push_pick(Camera3D *p_cam, const Vector2 &p_pos, ObjectID &r_node, int &r_face, Vector3 &r_hit) const;
	void _face_push_hover(Camera3D *p_cam, bool p_shift);
	int32_t _face_push_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_face_push(Control *p_overlay, Camera3D *p_cam);
	void _face_push_apply(HewnMesh3D *p_n, float p_t);
	// (hw_issues.cpp) Check Scene: the problems of the scene, selected / fixed from a list
	struct Issue {
		ObjectID node;
		String text;
		int fix = 0;
		std::vector<int> faces, verts;
		std::vector<hewn::Edge> edges;
	};
	std::vector<Issue> issues;
	AcceptDialog *issues_dialog = nullptr;
	Tree *issues_tree = nullptr;
	Label *issues_summary = nullptr;
	int issue_pending = -1, issue_pending_frames = 0;
	void open_issues();
	void _issues_scan();
	void _issues_refresh();
	void _issues_fix_all();
	void _on_issue_activated();
	void _on_issue_button(Object *p_item, int p_column, int p_id, int p_mouse);
	void _issue_select(int p_index);
	void _issue_apply_selection(int p_index);
	void _issue_fix(int p_index);
	// Ctrl+Z undoes the selection too. Taken before a click / key in edit mode, an undo step after it
	// when only the selection changed (a press to its release for the box / circle / lasso)
	struct SelSnap {
		ObjectID id;
		Dictionary sel;
	};
	std::vector<SelSnap> sel_undo_before;
	uint64_t sel_undo_version = 0;
	bool sel_undo_pending = false;
	std::vector<SelSnap> _sel_snapshot() const;
	uint64_t _history_version() const;
	void _sel_undo_commit();
	uint64_t brush_click_ms = 0;
	Vector2 brush_click_pos;
	ObjectID brush_click_cam;
	// Visible select in object mode: a click Godot gave to a mesh seen from behind (a room from
	// outside) goes on to what is seen through it. Checked a few frames after the click.
	int vis_click_frames = 0;
	bool plain_press = false; // the last left press went to selection (no tool took it)
	Vector2 vis_click_pos;
	ObjectID vis_click_cam;
	void _check_visible_click();
	// the objects under a click, nearest first (what is seen of them: faces turned away do not count when they are
	// not drawn), as the nodes a click selects
	std::vector<Node3D *> _objects_under(Camera3D *p_cam, const Vector2 &p_pos) const;
	Vector2 cycle_pos; // (clicking again at the same place: the next object under it, farther)
	uint64_t cycle_ms = 0;
	ObjectID cycle_node;
	std::vector<ObjectID> hidden_by_us; // H: shown again by Alt+H
	std::vector<HewnMesh3D *> _scene_meshes() const;
	void _select_linked_at(Camera3D *p_cam, const Vector2 &p_pos);
	void _click_select_single(Camera3D *p_cam, const Vector2 &p_pos, bool p_shift, bool p_ctrl, bool p_alt, bool p_double);
	void _box_select_single(Camera3D *p_cam, const SelRegion &p_region, bool p_shift, bool p_ctrl);
	void _find_godot_snap(Node *p_row);
	bool _gizmo_on(Tool p_tool) const;
	Basis _gizmo_basis(Camera3D *p_cam) const;
	void _draw_overlays(Control *p_overlay, Camera3D *p_cam);
	void _draw_dimensions(Control *p_overlay, Camera3D *p_cam);
	int32_t _input_impl(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _focus_viewport(Camera3D *p_cam);
	Control *_surface_for(Camera3D *p_cam) const;
	Vector2 _wrap_mouse(Camera3D *p_cam, const Vector2 &p_raw);
	void _grid_axes(const Vector3 &p_n, Vector3 &r_u, Vector3 &r_v) const;
	void _warp_to(Control *p_surface, const Vector2 &p_from, const Vector2 &p_to);
	bool warp_pending = false;
	Vector2 warp_jump, warp_target;
	uint64_t warp_ms = 0;
	void _place_toolbar();
	// left panels: at the viewport edge, moved aside while Godot's zoom bar shows
	uint64_t zoom_bar_until = 0;
	float zoom_bar_t = 0.0f; // 0 at the edge .. 1 right of the bar
	void _note_zoom_bar(const Ref<InputEvent> &p_event);
	float _left_offset(Control *p_surface, float p_y, float p_h, int p_motion, float p_extra) const;
	Vector2 _left_panel_pos(Control *p_surface, Control *p_panel) const;
	void _compact_panel(PanelContainer *p_panel, GridContainer *p_body);
	void _compact_label(Label *p_label, const String &p_text);
	void _place_left_panels(double p_delta);
	void _layout_toolbar();
	uint64_t view_menu_id = 0; // Godot's view menu button of the viewport the toolbar sits next to
	uint64_t toolbar_row_id = 0; // the 3D editor's toolbar row; ours floats over the viewports right under it
	void _on_cursor_menu(int p_id);
	void _draw_cursor(Control *p_overlay, Camera3D *p_cam);
	Vector2 _precise_mouse(const Vector2 &p_raw, bool p_shift);
	void _reset_precise();

	// modal (hw_modal.cpp)
	void _gather_snap_candidates(bool p_skip_moving);
	bool _magnet_target(Camera3D *p_cam, const Vector2 &p_pos, Vector3 &r_point) const;
	bool _snap_point_at(Camera3D *p_cam, const Vector2 &p_pos, Vector3 &r_point) const;
	bool _snap_point_in(const std::vector<Vector3> &p_points, Camera3D *p_cam, const Vector2 &p_pos, Vector3 &r_point) const;
	bool _snap_seen(Camera3D *p_cam, const Vector3 &p_world) const; // (not behind a surface, or X-ray)
	Vector3 _constrain(const Vector3 &p_delta) const;
	Vector3 _axis_dir(int p_axis) const;
	bool _modal_number(float &r_value) const;
	bool _start_transform(Modal p_kind, Camera3D *p_cam);
	// G / R / S in object mode: the selected nodes themselves
	std::vector<ObjectID> obj_nodes;
	std::vector<Transform3D> obj_orig; // global transforms at the start
	bool _start_object_transform(Modal p_kind, Camera3D *p_cam);
	void _apply_object_transforms();
	bool _moving_node(const Node *p_node) const;
	void _start_extrude(Camera3D *p_cam);
	void _start_duplicate(Camera3D *p_cam);
	void _start_bevel(Camera3D *p_cam, bool from_drag = false);
	void _start_inset(Camera3D *p_cam, bool from_drag = false);
	void _start_snap(Camera3D *p_cam);
	Modal snap_kind = MODAL_MOVE; // B: the transform the picked base point drives (move / rotate / scale)
	void _apply_snap_base(const Vector3 &p_target, const String &p_constraint);
	void _apply_rotation(const Vector3 &p_axis, float p_deg);
	void _apply_scaling(float p_s);
	void _start_slide(Camera3D *p_cam);
	void _start_rip(Camera3D *p_cam);
	void _update_modal(Camera3D *p_cam, bool p_snap, bool p_magnet);
	void _apply_positions(const std::vector<Vector3> &p_world);
	// Symmetric editing (the toolbar's Symmetry): the twins of p_verts (moved from p_before, local) put mirrored.
	// The twins are found once per move (the cache), not on every mouse move.
	void _apply_symmetry(HewnMesh3D *p_n, const std::vector<int> &p_verts, const std::vector<Vector3> &p_before, const std::vector<float> *p_weights, int p_axes);
	void _store_symmetry(const String &p_op);
	uint64_t sym_cache_id = 0;
	int sym_cache_axes = 0;
	int sym_cache_count = 0; // (the mesh's vertex count)
	std::vector<int> sym_cache_verts;
	std::vector<Vector3> sym_cache_before;
	hewn::ops::SymmetryLinks sym_cache;
	void _confirm_modal();
	void _cancel_modal();
	int32_t _modal_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_modal(Control *p_overlay, Camera3D *p_cam);

	// tools (hw_tools.cpp)
	bool _knife_pick(Camera3D *p_cam, const Vector2 &p_pos, bool p_midpoint, KnifeClick &r_click) const;
	bool _knife_pick_constrained(Camera3D *p_cam, const Vector2 &p_pos, bool p_midpoint, KnifeClick &r_click) const;
	std::vector<Vector3> _knife_normals(Camera3D *p_cam, const std::vector<hewn::ops::KnifePoint> &p_pts) const;
	void _apply_knife(Camera3D *p_cam);
	bool _knife_empty(Camera3D *p_cam, const Vector2 &p_pos, KnifeClick &r_click) const;
	void _knife_pieces(Camera3D *p_cam, const std::vector<KnifeClick> &p_cut, std::vector<std::vector<hewn::ops::KnifeHit>> &r_pieces, std::vector<Vector3> &r_splits) const;
	void _apply_loop_cut();
	bool _cutter_begin(Camera3D *p_cam, const Vector2 &p_pos);
	bool _cutter_plane_point(Camera3D *p_cam, const Vector2 &p_pos, Vector2 &r_uv) const;
	std::vector<Vector2> _cutter_outline() const;
	void _apply_cutter();
	bool _poly_plane_point(Camera3D *p_cam, const Vector2 &p_pos, bool p_snap, Vector3 &r_point);
	bool _poly_lifted_point(Camera3D *p_cam, const Vector2 &p_pos, bool p_snap, int p_index, Vector3 &r_point);
	void _finish_poly();
	void _poly_apply_live();
	int32_t _tool_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_tools(Control *p_overlay, Camera3D *p_cam);

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	static HewnEditorPlugin *singleton; // (the Quad screen uses the dock's icons and the undo history)
	Mode mode = MODE_OBJECT;
	Mode element_mode = MODE_FACE; // restored by Tab
	Tool tool = TOOL_MOVE;
	Vector3 cursor_pos; // the 3D cursor (world)
	Basis cursor_basis; // its orientation (Y along the surface normal it was placed on)

	// hw_transform.cpp
	Basis _orientation_basis(int p_orient, Camera3D *p_cam) const;
	Vector3 _pivot_point(int p_pivot, const std::vector<int> &p_verts) const;
	std::vector<Vector3> _individual_pivots(const std::vector<int> &p_verts, const Vector3 &p_fallback) const;
	static float falloff(int p_type, float p_t, int p_seed);
	static uint64_t prop_curve_id; // (proportional editing's Custom Curve; an id: no Ref left after the engine at exit)
	void _weighted_verts(const std::vector<int> &p_selected, bool p_prop, float p_radius, int p_falloff, bool p_connected,
			std::vector<int> &r_verts, std::vector<float> &r_weights) const;
	bool snapping_active(bool p_ctrl) const;
	bool snap_increment_on(bool p_ctrl) const; // increment or grid steps
	bool snap_grid_on() const { return dock && (dock->snap_targets & HewnDock::SNAP_GRID); }
	Vector3 _grid_point(const Vector3 &p_point, const Basis &p_axes, float p_step) const;
	bool _snap_target(Camera3D *p_cam, const Vector2 &p_pos, Vector3 &r_point) const;
	void _auto_merge(hewn::Mesh &m, const std::vector<int> &p_moved) const;
	int hover_vert = -1;
	hewn::Edge hover_edge = hewn::Edge(-1, -1);
	int hover_face = -1;
	// the active element: the one clicked last (drawn white / lighter while it stays selected)
	uint64_t active_node = 0;
	int active_vert = -1;
	hewn::Edge active_edge = hewn::Edge(-1, -1);
	int active_face = -1;

	HewnMesh3D *get_edited() const;
	static bool is_param_op(const String &p_op);
	Variant op_param(const String &p_op, const String &p_key);
	void set_op_param(const String &p_op, const String &p_key, const Variant &p_value);
	bool is_modal() const { return modal != MODAL_NONE; }
	Modal get_modal() const { return modal; }
	void set_mode(int p_mode);
	void toggle_edit_mode();
	void toggle_mode(int p_mode);
	int mode_mask = 1 << 3; // element modes shown together (bits 1..3)
	bool has_mode(int p_mode) const { return mode != MODE_OBJECT && (mode_mask & (1 << p_mode)) != 0; }
	bool face_dots_active() const;
	bool overlays_on() const { return dock && dock->overlays && dock->overlays->is_pressed(); }
	// Visible select: rays go through faces seen from behind (into rooms from outside), not in x-ray
	bool cull_back() const { return dock && dock->visible_select && dock->visible_select->is_pressed() && !(dock->xray && dock->xray->is_pressed()); }
	// the wireframe overlay: its opacity, 0 when off
	float wireframe_opacity() const { return dock && dock->overlay(dock->ov_wireframe) && dock->ov_wire_opacity ? (float)dock->ov_wire_opacity->get_value() : 0.0f; }
	bool show_face_fill() const;
	void set_tool(int p_tool);
	void selection_changed();
	void set_xray(bool p_on);
	void create_custom_orientation();
	enum ToolId {
		TOOLCOL_SELECT,
		TOOLCOL_CURSOR,
		TOOLCOL_RULER,
		TOOLCOL_KNIFE,
		TOOLCOL_LOOPCUT,
		TOOLCOL_CUTTER,
		TOOLCOL_BISECT,
		TOOLCOL_SPIN,
		TOOLCOL_SEL_CIRCLE,
		TOOLCOL_SEL_LASSO,
		TOOLCOL_BRUSH,
		TOOLCOL_PENCIL,
		TOOLCOL_FILL,
		TOOLCOL_PICKER,
		TOOLCOL_NORMALS,
		TOOLCOL_SC_DRAW, // the sculpt tools, in SculptTool's order
		TOOLCOL_SC_SMOOTH,
		TOOLCOL_SC_FLATTEN,
		TOOLCOL_SC_GRAB,
		TOOLCOL_SC_NOISE,
		TOOLCOL_SC_TERRACE,
		TOOLCOL_SC_PINCH,
		TOOLCOL_SC_INFLATE,
		TOOLCOL_SC_CREASE,
		TOOLCOL_SC_DENSITY,
		TOOLCOL_SCATTER_ADD, // the Scatter node's brushes (while one is selected)
		TOOLCOL_SCATTER_ERASE,
		TOOLCOL_SCATTER_THIN,
		TOOLCOL_CURVE_DRAW, // (a Hewn curve's edit mode: draw a spline with the mouse)
		TOOLCOL_CLIP, // (the points' plane: in both modes; Bisect is the dragged line, in edit mode)
		TOOLCOL_TP_DRAW, // Texture Paint's tools, in tp_tool's order
		TOOLCOL_TP_ERASE,
		TOOLCOL_TP_BLUR,
		TOOLCOL_TP_FILL,
		TOOLCOL_TP_PICKER,
		TOOLCOL_WP_DRAW, // Weight Paint's tools, in wp_tool's order
		TOOLCOL_WP_ADD,
		TOOLCOL_WP_SUBTRACT,
		TOOLCOL_WP_SMOOTH,
		TOOLCOL_WP_SAMPLE,
		TOOLCOL_TP_PENCIL,
		TOOLCOL_EXTRUDE,
		TOOLCOL_TP_NORMAL,
		TOOLCOL_INSET,
		TOOLCOL_BEVEL,
		TOOLCOL_COUNT,
	};
	bool tool_shown(int p_tool) const; // the tools of the mode (object / edit / vertex paint)
	void select_tool(int p_tool);
	// (hw_spin.cpp) the Spin tool
	int spin_axis = 2;
	bool spin_dragging = false, spin_started = false, spin_hover = false;
	float spin_angle = 0.0f, spin_prev = 0.0f, spin_from = 0.0f;
	void start_spin_tool();
	Vector3 _spin_axis(Camera3D *p_cam) const;
	bool _spin_mouse_angle(Camera3D *p_cam, const Vector2 &p_pos, float &r_angle) const;
	int32_t _spin_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_spin(Control *p_overlay, Camera3D *p_cam);
	// (the new faces' UVs bent along the turn: p_ring tells each new vertex's first vertex and its step)
	static void _spin_bend_uvs(hewn::Mesh &r_mesh, const std::vector<std::vector<Vector2>> &p_old_uvs, int p_first_new, const std::map<int, std::pair<int, int>> &p_ring, float p_step_length);
	// (hw_facecut.cpp) the Face Cutter
	int fc_phase = 0, fc_hover = -1, fc_edge = -1, fc_ticks = 1, fc_d45 = 0;
	float fc_angle = 0.0f; // the line's turn from straight across the edge (degrees, left: +)
	std::vector<std::pair<int, int>> fc_border; // (face, corner) of the selection's border edges
	std::vector<std::pair<Vector3, Vector3>> fc_lines; // the clicked lines: a point on the edge, a direction (local)
	bool fc_cur_valid = false;
	Vector3 fc_cur_point, fc_cur_dir;
	void start_face_cutter();
	bool _fc_edge_frame(int p_border, Vector3 &r_a, Vector3 &r_b, Vector3 &r_n, Vector3 &r_in) const;
	void _fc_update_line(Camera3D *p_cam);
	void _fc_apply();
	int32_t _facecut_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_facecut(Control *p_overlay, Camera3D *p_cam);
	int active_tool() const;
	void run_bar_op(const String &p_op); // from the Mesh / Object menus of the toolbar
	bool xray_on = false;
	uint64_t origin_dots_hash = 0;
	std::vector<ObjectID> xray_meshes; // (made see-through by it)

	void begin_edit(const String &p_name);
	void restore_modes(int p_mode, int p_mask);
	void end_edit();
	void cancel_edit(); // (back to the state at begin_edit, nothing in the history)
	void run_op(const String &p_op);
	// A material on the selected faces (edit mode) or the selected objects; the number of faces, -1 when
	// nothing is selected.
	int apply_material_to_selection(const Ref<Material> &p_material);
	void add_from_menu(const String &p_kind); // (dock buttons) as the Add menu (Shift+A) adds it
	// A texture dropped on a 3D view (screen position): the face under the mouse in edit mode (the whole
	// selection if that face is in it), else the object (the selected ones if it is one of them); -1: nothing there
	int apply_material_at_screen(const Ref<Material> &p_material, const Vector2 &p_screen);
	void _commit_material(const Ref<Material> &p_material, const std::vector<HewnMesh3D *> &p_targets, const std::vector<PackedInt32Array> &p_faces, const std::vector<HewnCurve3D *> &p_curves = {});
	void create_shape(int p_type);
	void start_poly_tool(bool p_edit_existing);
	void start_knife();
	void apply_world_uv(); // (UV tab) the selected faces / objects in world space at the Pixels of new objects
	void start_loop_cut();
	void start_cutter();
	void start_ruler();
	void start_shape_tool(int p_type);
	void start_paint();
	// (hw_vpaint.cpp) Vertex Paint mode
	bool vpaint = false;
	enum PaintTool {
		PT_BRUSH,
		PT_PENCIL, // one element, no falloff
		PT_FILL, // the selection, or what is linked to the face under the mouse
		PT_PICKER,
		PT_NORMALS, // smooth (LMB) / flat (Ctrl+LMB) shading where it goes
	};
	int paint_tool = PT_BRUSH;
	bool paint_rmb_was = false;
	float paint_pressure_now = 1.0f;
	Ref<Curve> paint_pressure_curve;
	int paint_view = 0; // 0 the materials, 1 the painted channel, 2 smooth / flat, 3 the normals as colors, 4 single color, 5 random, 6 collision
	int paint_view_frames = 0;
	Ref<ShaderMaterial> normal_view_mat;
	Ref<ShaderMaterial> solid_view_mat[2]; // the Shading menu's Single, Random
	Ref<ShaderMaterial> stretch_view_mat; // the Shading menu's UV Stretch (angle / area)
	Ref<ShaderMaterial> collision_view_mat; // the Shading menu's Collision
	uint64_t collision_view_key = 0; // (what it was made for: the objects and their collision)
	bool collision_view_shapes = true; // (Collision: the collision shapes themselves, solid, the objects hidden; off: the objects colored by kind)
	Ref<ShaderMaterial> collision_shape_mat;
	std::vector<RID> cshape_insts; // (the shapes drawn: instances of their own)
	// UV Stretch: each mesh drawn by a copy of its own with the stretch at each corner (smooth from corner to corner)
	std::vector<RID> stretch_insts;
	std::vector<Ref<ArrayMesh>> stretch_meshes;
	std::vector<ObjectID> stretch_hidden; // (the meshes not drawn while their copies are)
	int stretch_view_kind = 0; // (0 angle, 1 area)
	uint64_t stretch_key = 0;
	uint64_t _stretch_scan() const; // (the meshes, their revisions and places: changed -> made again)
	void _stretch_build();
	void _stretch_clear();
	std::vector<Ref<Resource>> cshape_meshes;
	uint64_t _collision_shapes_key() const;
	void _collision_shapes_show();
	void _collision_shapes_clear();
	static Color collision_view_color(int p_kind); // 0 none, 1 trimesh, 2 convex, 3 primitive, 4 other
	uint64_t _collision_view_scan(std::vector<std::pair<GeometryInstance3D *, int>> *r_items) const;
	void _apply_solid_params(); // their color / world lighting / cavity from the editor settings
	std::vector<HewnMesh3D *> _view_meshes() const; // the scene's meshes and the shape being drawn (the views go on them)
	void _view_new_mesh(HewnMesh3D *p_mesh); // a mesh just shown: the view on it at once (not after the next check)
	void _on_node_added(Node *p_node);
	void _view_new_mesh_id(uint64_t p_id);
	void _save_view_state(); // the gizmo on / off and the snap steps into the editor settings
	int paint_alpha_view = 0; // the channel view: 0 RGBA (the color, stripes where see-through), 1 RGB, 2 A
	std::vector<ObjectID> paint_view_ids;
	Ref<ShaderMaterial> paint_view_mat;
	int normals_group = 0; // (a smoothing stroke: the group it gives)
	AcceptDialog *replace_dialog = nullptr;
	ColorPickerButton *replace_from = nullptr, *replace_to = nullptr;
	SpinBox *replace_tol = nullptr;
	CheckBox *replace_only_sel = nullptr;
	AcceptDialog *selcol_dialog = nullptr; // Select by Color: the channel, the color, the threshold, the components compared
	OptionButton *selcol_channel = nullptr;
	ColorPickerButton *selcol_color = nullptr;
	SpinBox *selcol_tol = nullptr;
	CheckBox *selcol_k[4] = {};
	CheckBox *selcol_add = nullptr;
	void _select_by_color();
	AcceptDialog *round_dialog = nullptr;
	SpinBox *round_step = nullptr;
	CheckBox *round_only_sel = nullptr;
	void _round_colors();
	void _paint_selected_corners(HewnMesh3D *p_node, bool p_only_selection, std::vector<char> &r_on) const;
	EditorFileDialog *paint_file_dialog = nullptr;
	bool paint_file_save = false;
	bool isolated = false;
	std::vector<RID> isolate_hidden;
	void enter_vpaint();
	void exit_vpaint(); // (to object mode)
	// (hw_sculpt.cpp) Sculpt mode
	bool sculpt = false;
	enum SculptTool {
		ST_DRAW, // raise / lower (Ctrl)
		ST_SMOOTH,
		ST_FLATTEN, // to the plane under the brush (Ctrl: the one where the stroke began)
		ST_GRAB,
		ST_NOISE,
		ST_TERRACE, // heights rounded to steps
		ST_PINCH,
		ST_INFLATE,
		ST_CREASE, // a sharp groove (Ctrl: a ridge)
		ST_DENSITY, // (dynamic topology: the detail where it goes)
		ST_COUNT,
	};
	int sculpt_tool = ST_DRAW;
	bool sculpting = false; // a stroke going on
	Vector2 sculpt_last;
	float sculpt_pressure = 1.0f;
	std::vector<std::vector<int>> sculpt_adj, sculpt_vf; // per vertex: its neighbors, its faces (made at the stroke's start)
	std::vector<char> sculpt_mask; // (empty: everything)
	bool sculpt_plane_set = false;
	Vector3 sculpt_plane_c, sculpt_plane_n;
	std::vector<int> sculpt_grab_v;
	std::vector<float> sculpt_grab_w;
	std::vector<Vector3> sculpt_grab_p0;
	Vector3 sculpt_grab_start;
	// the faces' box tree of the sculpted mesh (rays, the vertices in reach): made again when the mesh changed some
	// other way than by the dabs (they refit it), or when the dynamic topology changed the faces
	mutable hewn::FaceBVH sculpt_bvh;
	mutable uint64_t sculpt_bvh_node = 0, sculpt_bvh_rev = ~0ull;
	std::vector<uint32_t> sculpt_stamp; // (vertices already taken, by dab)
	uint32_t sculpt_stamp_id = 0;
	const hewn::FaceBVH &_sculpt_tree() const;
	void _sculpt_tree_rebuild();
	void _sculpt_tree_refit(const std::vector<int> &p_verts);
	void _sculpt_tree_committed();
	void enter_sculpt();
	void exit_sculpt(); // (to object mode)
	void start_sculpt_tool(int p_tool);
	int32_t _sculpt_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _sculpt_begin(Camera3D *p_cam);
	void _sculpt_topology(); // the neighbors / faces of each vertex again (the faces changed)
	float _sculpt_detail(Camera3D *p_cam, const Vector3 &p_hit, float p_radius) const; // the edge length wanted (world)
	void _sculpt_dab(Camera3D *p_cam, const Vector2 &p_pos, bool p_first, bool p_ctrl, bool p_shift);
	void _sculpt_flush();
	bool _sculpt_hit(Camera3D *p_cam, const Vector2 &p_pos, Vector3 &r_world, Vector3 &r_normal) const;
	float _sculpt_falloff(float p_d) const;
	static float custom_falloff(const Ref<Curve> &p_curve, float p_d);
	void _draw_sculpt(Control *p_overlay, Camera3D *p_cam);
	void start_paint_tool(int p_tool);
	int _paint_comps() const; // the values of the painted channel (its format)
	bool _paint_channel_on(int p_k) const;
	void _paint_stroke(Camera3D *p_cam, const Vector2 &p_pos, bool p_first);
	void _paint_fill(Camera3D *p_cam, const Vector2 &p_pos);
	bool _paint_pick(Camera3D *p_cam, const Vector2 &p_pos, bool p_second);
	void _paint_apply_weights(HewnMesh3D *p_node, const std::vector<std::vector<float>> &p_w, float p_scale, const std::vector<std::vector<Color>> *p_colors = nullptr);
	void _paint_weights(Camera3D *p_cam, const Vector2 &p_pos, bool p_single, std::vector<std::vector<float>> &r_w);
	bool paint_no_spread = false; // (the hover highlight: only the element itself, not its whole vertices)
	void apply_paint_view();
	void _clear_paint_view();
	void _replace_colors();
	void _on_paint_file(const String &p_path);
	void paint_more_op(int p_id);
	void set_isolate(bool p_on);
	// (hw_scatter_ui.cpp) the selected Scatter node's brushes: 0 add (Ctrl: erase, Shift: thin), 1 erase, 2 thin
	ObjectID scatter_id;
	int scatter_tool = -1;
	bool scatter_tool_next = false; // (a Scatter just added: its brush ready when it gets selected)
	bool scatter_painting = false;
	Vector3 scatter_last;
	PackedFloat32Array scatter_before;
	HewnScatter3D *get_scatter() const;
	bool _scatter_ray(Camera3D *p_cam, const Vector3 &p_from, const Vector3 &p_dir, float p_max, Vector3 &r_hit, Vector3 &r_normal) const;
	bool _scatter_hit(Camera3D *p_cam, const Vector2 &p_pos, Vector3 &r_hit, Vector3 &r_normal) const;
	void _scatter_dab(Camera3D *p_cam, const Vector3 &p_hit, const Vector3 &p_normal, int p_kind);
	int _scatter_kind(bool p_ctrl, bool p_shift) const;
	void _scatter_end();
	int32_t _scatter_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_scatter(Control *p_overlay, Camera3D *p_cam);
	// (hw_curve_edit.cpp) a Path3D's points edited curves (Tab on it)
	ObjectID curve_id;
	bool curve_edit = false;
	std::vector<int> curve_sel;
	int curve_xf = 0; // 1 move, 2 turn, 3 scale
	int curve_axis = -1;
	int curve_extruded = -1;
	Vector2 curve_mouse0, curve_press;
	bool curve_pressing = false, curve_box = false;
	Vector3 curve_center;
	std::vector<Vector3> curve_start;
	Ref<Curve3D> curve_before;
	Path3D *_curve_path() const;
	void _curve_commit(const String &p_name);
	int32_t _curve_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_curve_edit(Control *p_overlay, Camera3D *p_cam);
	// (hw_curve_tools.cpp) a Hewn curve's points edited (Tab on it)
	bool hc_edit = false;
	int hc_xf = 0; // 1 move, 2 turn, 3 scale, 4 radius, 5 tilt, 6 a handle dragged, 7 bevel, 8 slide (GG)
	int hc_bevel_segs = 1;
	Vector2 hc_slide_dir; // (GG: the first selected point's piece on the screen)
	void _hc_merge();
	int hc_axis = -1;
	bool hc_local = false, hc_extruded = false, hc_snapped = false, hc_duplicated = false;
	bool hc_handle_press = false; // (pressed on a handle: a drag moves it, a click selects it)
	void _hc_duplicate(Camera3D *p_cam);
	void _bake_to_mesh_instance();
	Vector3 sculpt_topo_last; // (where the dynamic topology was last made, this stroke)
	bool sculpt_topo_any = false;
	bool sculpt_dirty = false; // (dabs moved vertices: shown once the mouse event is done)
	int hc_bpick = 0; // (B: 1 the source next, 3 the target next, 2 both picked)
	Vector3 hc_bsource, hc_btarget, hc_snap_point, hc_center;
	float hc_factor = 1.0f;
	String hc_num; // (a value typed during G / R / S / radius / tilt)
	bool hc_trackball = false; // (R twice)
	bool hc_plane = false; // (Shift+X / Y / Z: everything but that axis)
	Vector2 hc_mouse0, hc_press, hc_rmb_pos;
	bool hc_pressing = false, hc_box = false, hc_rmb = false;
	float hc_rmb_moved = 0.0f;
	int hc_hs = -1, hc_hp = -1, hc_hside = 0;
	std::vector<hewn::curves::Spline> hc_start;
	Dictionary hc_before;
	bool hc_draw = false;
	std::vector<Vector2> hc_draw_pts;
	std::vector<Vector3> hc_draw_world;
	// (the stroke as the rays it was drawn along, and the plane of the 3D cursor facing the view then: its panel puts it
	// on the surfaces or that plane again whenever it changes, whatever the view does meanwhile)
	std::vector<std::pair<Vector3, Vector3>> hc_draw_rays;
	Vector3 hc_draw_plane_p, hc_draw_plane_n;
	bool _hc_draw_point(const Vector3 &p_from, const Vector3 &p_dir, Vector3 &r_w);
	void _hc_draw_reproject();
	HewnCurve3D *_hc() const;
	void _hc_begin();
	void _hc_commit(const String &p_name);
	Vector3 _hc_center() const;
	void _hc_start_xf(int p_kind);
	void _hc_apply_xf(Camera3D *p_cam, bool p_ctrl);
	void _hc_end_xf(bool p_cancel);
	void hc_op(const String &p_op);
	void _hc_extrude(Camera3D *p_cam);
	void _hc_separate();
	bool _hc_panel_op(const String &p_op);
	void _hc_make_drawn();
	bool _hc_pick(Camera3D *p_cam, const Vector2 &p_pos, int &r_spline, int &r_point, int &r_handle) const;
	int32_t _hc_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _hc_menu(Camera3D *p_cam);
	void _draw_hc(Control *p_overlay, Camera3D *p_cam);
	void _draw_curve_lines(Control *p_overlay, Camera3D *p_cam);
	void _draw_curve_normals(Control *p_overlay, Camera3D *p_cam);
	void add_curve(int p_kind); // Add > Curve: 0 Bezier, 1 Circle, 2 NURBS curve, 3 NURBS circle
	HewnCurve3D *make_curve_kind(int p_kind);
	void curve_object_op(const String &p_op); // the object menu of a curve
	void _curve_object_menu(Camera3D *p_cam);
	void mesh_to_curve(int p_type);
	// the Blend Material window: a base and up to four layers by a painted channel's components
	AcceptDialog *blend_dialog = nullptr;
	OptionButton *blend_source = nullptr;
	EditorResourcePicker *blend_base = nullptr;
	CheckBox *blend_on[4] = {};
	EditorResourcePicker *blend_tex[4] = {};
	CheckBox *blend_height = nullptr;
	OptionButton *blend_filter = nullptr;
	CheckBox *blend_vcolor = nullptr;
	CheckBox *blend_pbr = nullptr; // metallic / roughness per texture
	CheckBox *blend_normal = nullptr; // normal maps
	CheckBox *blend_emission = nullptr;
	void open_blend_dialog();
	void _make_blend_material();
	void focus_selection(Camera3D *p_cam);
	int32_t _vpaint_keys(Camera3D *p_cam, const Ref<InputEventKey> &p_key);
	void _draw_paint_squares(Control *p_overlay, Camera3D *p_cam);
	// (hw_marks.cpp) many small marks in one draw under the overlay: slot 0 the X-ray face dots, 1 the normals
	// view's vertices, 2 the color squares
	struct Mark {
		Vector2 at;
		float half = 4.0f;
		Color color;
		float shape = 0.0f, alpha = 1.0f, border = 0.0f;
	};
	struct MarkSlot {
		RID item, mm;
		uint64_t key = 0;
		int count = -1;
		bool used = false, shown = false;
	};
	struct MarkLayer {
		ObjectID overlay;
		MarkSlot slots[3];
	};
	std::vector<MarkLayer> mark_layers;
	Ref<ShaderMaterial> mark_material;
	Ref<ArrayMesh> mark_quad;
	MarkSlot *_mark_slot(Control *p_overlay, int p_slot);
	void _marks_begin(Control *p_overlay);
	void _marks_end(Control *p_overlay);
	bool _marks_cached(Control *p_overlay, int p_slot, uint64_t p_key);
	void _marks_set(Control *p_overlay, int p_slot, uint64_t p_key, const std::vector<Mark> &p_marks);
	void _marks_free();
	uint64_t _marks_view_key(Camera3D *p_cam, HewnMesh3D *p_node) const;
	void _draw_over_viewport(Control *p_overlay, Camera3D *p_cam);
	// the edited mesh's vertices on the screen and their face corners, kept while the view and the mesh stay
	struct PaintView {
		uint64_t key = 0, counts_key = 0;
		std::vector<Vector2> sp;
		std::vector<char> front, vis; // (front: a shown face has it and it is in front of the camera)
		bool vis_done = false;
		std::vector<int> off, cf, ci; // (the corners of vertex v: off[v]..off[v + 1])
		std::vector<std::pair<int, int>> counts; // (split mode: the vertices with corners of several colors)
	};
	PaintView pview;
	const PaintView &_paint_view_cache(Camera3D *p_cam, bool p_visibility);
	void _draw_channel_bars(Control *p_overlay, const Vector2 &p_at);
	void start_bisect();
	void start_cut_tool(int p_kind); // 1 box, 2 cylinder, 3 prism
	void start_clip();
	void start_prefab(const String &p_path);
	void start_placing(const String &p_label, const std::function<Node3D *()> &p_make, bool p_along_normal, bool p_random = false, const Transform3D &p_local = Transform3D());
	void place_entity(int p_index); // HewnDock::entity_defs()[p_index]
	void place_decal(); // the Create tab's picture as an overlay or a decal
	void place_cutter(); // a HewnCutter3D placed like a prefab
	void place_kind(const String &p_kind); // a light / sound placed like a prefab
	void add_node_kind(const String &p_kind); // Shift+A: a node at the 3D cursor (or placed: lights, decals...)
	String image_add_kind; // the image picked next becomes this (sprite / anim_sprite / image_plane)
	EditorFileDialog *image_dialog = nullptr;
	void _on_images_picked(const PackedStringArray &p_paths);
	void _on_image_picked(const String &p_path);
	void place_decal_kind(bool p_overlay);
	void apply_cutters(); // the selected cutters' holes into the meshes (undoable)
	Ref<Material> tool_material(const String &p_kind); // "clip", "trigger" (made once, saved)
	void apply_tool_material(const String &p_kind);
	int select_overlapping(); // edit mode: selects faces lying on top of each other; their number
	// Grid on faces (Alt+G): a world grid drawn over the Hewn meshes (an overlay of the render
	// instances, not saved in the scene)
	bool face_grid = false;
	Ref<ShaderMaterial> face_grid_material;
	// edit mode: placed scenes (prefabs) are dimmed, they are not edited here
	uint64_t dim_key = 0;
	std::vector<ObjectID> dimmed;
	Ref<StandardMaterial3D> dim_material;
	void _update_library_dim();
	double face_grid_timer = 0.0;
	void set_face_grid(bool p_on);
	void _update_face_grid();
	void uv_tool(const String &p_kind); // "center", "fit", "random" on the selected faces / objects
	// Texture tools on the selected faces / objects, with undo: "op:arg:arg..." (HewnMesh3D::edit_uvs),
	// "step_move:du:dv", "step_rotate:sign", "step_scale:axis:sign" (times the dock steps), "inset:sign",
	// "extend", "unwrap", "grab", "transfer", "modal:kind".
	void run_uv_command(const String &p_command);
	void make_csg_model(); // the selected meshes become the brushes of a new CSG model
	void add_subdivision_modifier(); // a Subdivision Surface modifier on each selected mesh (undoable)
	// (hw_remesh_ui.cpp) the Object tab's Remesh: Voxel or Quad, on the selected meshes (undoable)
	std::vector<HewnMesh3D *> _remesh_targets() const;
	void remesh_voxel();
	void remesh_quad();
	// (hw_remesh_ui.cpp) trims: sweeps along the selected edges, belts around objects at a height
	void sweep_along_edges();
	void wall_along_edges();
	std::vector<hewn::ops::TrimPath> _edge_paths(HewnMesh3D *n);
	HewnMesh3D *_make_edge_wall(HewnMesh3D *p_source, const hewn::ops::TrimPath &p_path);
	void belt_at_height();
	HewnMesh3D *_make_trim(HewnMesh3D *p_source, const hewn::ops::TrimPath &p_path);
	float quad_remesh_edge(HewnMesh3D *p_mesh) const; // the edge length the Quad settings ask for on that mesh
	void _order_bottom_docks();
	void sweep_along_selected_path(); // a new Sweep along the selected Path3D
	void walls_around_floor(); // (hw_floorplan.cpp) closed walls along the outlines of the selected floor
	void bake_level(); // asks where to save the baked copy of the scene
	void export_scene_gltf(); // asks where to save the whole scene as glTF
	void lightmap_all(); // lightmap UV2 on for every mesh of the scene (undoable)
	void csg_set_operation(int p_op); // = - \ on the selected brushes (others join a model)
	void hide_objects(int p_kind); // 0: the selected, 1: the others, 2: show them again
	void flip_objects(int p_axis);
	void snap_selection_to_grid();
	void start_uv_modal(int p_kind);
	void cancel_tool();

	bool _handles(Object *p_object) const override;
	void _edit(Object *p_object) override;
	void _make_visible(bool p_visible) override;
	String _get_plugin_name() const override;
	int32_t _forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) override;
	// Godot's viewport zooms on Ctrl+wheel before it would reach the plugin: in Vertex Paint the wheel over a 3D
	// viewport is taken here first
	void _input(const Ref<InputEvent> &p_event) override;
	// Editor Settings > Hewn: the subdivision warning, the header and the tool column on / off
	void register_editor_settings();
	void _on_editor_settings();
	bool quad_added = false; // the Quad screen (Editor Settings > Hewn > Interface > Quad View) is a plugin of its own
	void _sync_quad();
	Node *selftest = nullptr; // (tests/editor_selftest.gd, only with HW_SELFTEST and the other probe variables)
	bool show_header = true;
	bool show_tools = true;
	int tool_column_motion = 0; // 0 smooth, 1 instant, 2 always at edge, 3 always offset
	// Selection properties in the editor inspector and the detailed Hewn tab.
	Ref<EditorInspectorPlugin> selection_inspector;
	bool show_selection_inspector = true;
	void install_selection_inspector();
	uint64_t ei_hash = 0;
	Dictionary ei_open; // section -> unfolded
	uint64_t _ei_state_hash() const;
	void _ei_update(bool p_force);
	void _ei_section_toggled(bool p_on, const String &p_name);
	void _ei_apply(const String &p_what, const Variant &p_value);
	void _ei_set_float(double p_value, const String &p_what);
	void _ei_set_bool(bool p_on, const String &p_what);
	void _ei_set_int(int p_index, const String &p_what);
	void _ei_set_color(const Color &p_color, const String &p_what);
	void _ei_set_material(const Ref<Resource> &p_res);
	void _ei_open_material(const Ref<Resource> &p_res, bool p_inspect);
	bool redo_panel_on = true; // (Editor Settings > Hewn > Interface > Last Operation Panel)
	float pick_px = 14.0f; // (Editor Settings > Hewn > Selection: how near a click picks a vertex; edges a bit nearer)
	bool wrap_cursor_on = true; // (Editor Settings > Hewn > Interface: the cursor comes back at the other edge while dragging)
	bool hotkeys_on = true; // (Editor Settings > Hewn > Interface > Hotkeys: off, no key starts a Hewn tool)
	static int64_t subdivide_limit();
	int64_t _subdiv_added(int p_cuts) const;
	int64_t _heavy_added(int p_value) const;
	String heavy_op = "subdivide_faces";
	Label *heavy_key_label = nullptr;
	bool heavy_ok = false; // (asked and confirmed: this one run goes through)
	bool heavy_redo = false; // (it came from the panel)
	bool heavy_wait = false; // (asked once the mouse is let go)
	int heavy_cuts_wanted = 1;
	int heavy_prev_cuts = 1; // (what the mesh has now)
	ConfirmationDialog *heavy_dialog = nullptr;
	// Bake Light to Vertex Colors (hw_bakelight.cpp): the scene's lights, ambient and occlusion into the colors
	ConfirmationDialog *lbake_dialog = nullptr;
	Label *lbake_info = nullptr;
	OptionButton *lbake_target = nullptr;
	ColorPickerButton *lbake_ambient = nullptr;
	bool lbake_ambient_set = false;
	SpinBox *lbake_ao_rays = nullptr;
	SpinBox *lbake_ao_dist = nullptr;
	CheckBox *lbake_shadows = nullptr;
	SpinBox *lbake_strength = nullptr;
	CheckBox *lbake_only_sel = nullptr;
	CheckBox *lbake_show = nullptr;
	CheckBox *lbake_use_ambient = nullptr;
	CheckBox *lbake_use_dir = nullptr;
	CheckBox *lbake_use_point = nullptr;
	CheckBox *lbake_refine = nullptr;
	SpinBox *lbake_threshold = nullptr;
	SpinBox *lbake_passes = nullptr;
	SpinBox *lbake_budget = nullptr;
	CheckBox *lbake_mesh_shadows = nullptr;
	SpinBox *lbake_amb_k = nullptr;
	SpinBox *lbake_dir_k = nullptr;
	SpinBox *lbake_omni_k = nullptr;
	SpinBox *lbake_spot_k = nullptr;
	CheckBox *lbake_use_spot = nullptr;
	void open_bake_light();
	void bake_light();
	SpinBox *heavy_cuts = nullptr;
	Label *heavy_label = nullptr;
	void _heavy_popup();
	// Any other operation that would make very many faces (the same limit as Subdivide): asked first. p_go runs it
	// on OK (with heavy_pass set, so it does not ask again); a value being dragged is asked about once the mouse is let go.
	ConfirmationDialog *heavy_any_dialog = nullptr;
	Callable heavy_any_go, heavy_any_cancel;
	String heavy_any_text;
	bool heavy_any_wait = false;
	bool heavy_pass = false;
	void _check_modifier_heavy();
	void _modifier_allow(uint64_t p_mesh, uint64_t p_mod, int64_t p_faces);
	void _modifier_refuse(uint64_t p_mesh);
	bool _heavy_check(const String &p_what, int64_t p_faces, const Callable &p_go, const Callable &p_cancel = Callable());
	void _heavy_any_popup();
	void _on_heavy_any_ok();
	void _on_heavy_any_cancel();
	void _shape_value_go(const String &p_name, float p_value) { heavy_pass = true; _set_shape_value(p_name, p_value); heavy_pass = false; }
	void _shape_value_back() { shape_panel_values = Dictionary(); }
	void remesh_voxel_go() { heavy_pass = true; remesh_voxel(); heavy_pass = false; }
	void remesh_quad_go() { heavy_pass = true; remesh_quad(); heavy_pass = false; }
	void _on_heavy_cuts(double p_cuts);
	void _on_heavy_ok();
	void _on_heavy_cancel();
	void _forward_3d_force_draw_over_viewport(Control *p_overlay) override;
	void _process(double p_delta) override;

	// (hw_pose.cpp) Pose mode: the bones of a Skeleton3D selected, moved, turned and scaled (G / R / S with the
	// same axes, typed values, pivots and snapping as everything else), cleared, copied, mirrored, keyed into the
	// AnimationPlayer's animation open in the Animation panel
	bool pose = false;
	bool pose_detached = false; // (the skeleton out of Godot's selection meanwhile: no gizmo of Godot's)
	ObjectID pose_skel;
	std::vector<int> pose_sel; // (the last one: the active bone)
	std::set<int> pose_hidden;
	int pose_hover = -1;
	bool pose_modal = false; // (a G / R / S of bones going on)
	std::vector<int> pose_moved; // the bones the transform sets (parents first)
	std::vector<int> pose_touched; // every bone it changes (with the IK chain and the mirrored ones)
	std::vector<Vector3> pose_orig_pos, pose_orig_scale; // (by pose_touched)
	std::vector<Quaternion> pose_orig_rot;
	std::vector<int> pose_chain; // Auto IK: the parents turned to bring the moved bone to the mouse (nearest first)
	std::vector<std::pair<int, int>> pose_mirrors; // (a changed bone, its other side)
	bool pose_box = false, pose_press = false;
	Vector2 pose_press_at;
	Dictionary pose_clipboard; // bone name: [position, rotation, scale]
	Skeleton3D *pose_skeleton() const;
	static Skeleton3D *pose_find_skeleton(Node *p_node);
	bool enter_pose();
	void exit_pose(bool p_reselect = true);
	int32_t _pose_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_pose(Control *p_overlay, Camera3D *p_cam);
	int _pose_pick(Camera3D *p_cam, const Vector2 &p_pos) const;
	bool _pose_start_transform(Modal p_kind, Camera3D *p_cam);
	void _pose_apply(const std::vector<Transform3D> &p_world);
	void _pose_confirm(Modal p_kind);
	void _pose_cancel();
	void _pose_restore();
	void pose_op(int p_id);
	void _pose_add_ik(); // two-bone IK on the active bone, its parent and theirs: a target and a pole to move
	void _pose_add_look_at(); // the active bone turned to a target in front
	void _pose_remove_constraints(); // those of the selected bones
	void _pose_lib_save(const String &p_name); // the selected bones' pose (none selected: all) kept in the skeleton
	void _pose_lib_apply(int p_index);
	void _pose_lib_remove(int p_index);
	void _on_pose_lib_ok();
	ConfirmationDialog *pose_skin_dialog = nullptr;
	SpinBox *pose_skin_fields[3] = {};
	void _pose_skin_scale(bool p_reset);
	void _pose_adjust_skin();
	ConfirmationDialog *pose_lib_dialog = nullptr;
	LineEdit *pose_lib_edit = nullptr;
	void _draw_pose_onion(Control *p_overlay, Camera3D *p_cam, const std::vector<hw_bones::BoneShape> &p_bs);
	void _pose_clear(int p_what); // 0 all, 1 location, 2 rotation, 3 scale
	void _pose_paste(bool p_flipped);
	void _pose_select(const std::vector<int> &p_bones, bool p_extend);
	bool _pose_animation(AnimationPlayer *&r_player, Ref<Animation> &r_anim, double &r_time, String &r_why) const;
	void _pose_keys(EditorUndoRedoManager *p_ur, const std::vector<int> &p_bones, bool p_delete);
	void _pose_insert_keys(bool p_delete);
	String pose_anim_text() const;
	void _pose_tracks_restore(const Ref<Animation> &p_anim, const Array &p_states);
	Basis _pose_bone_basis(int p_bone) const; // (world: Local orientation in Pose mode)

	// (hw_tpaint.cpp) Texture Paint mode: brushes on the textures of a mesh (any MeshInstance3D): its albedo
	// texture (UV1) or a Detail layer of its material (UV1 or UV2), with a stamp, a stencil over the view, a pen's
	// pressure / tilt / speed. Each stroke is one undo step (the changed tiles); the files are written on saving.
	bool tpaint = false, tp_detached = false;
	ObjectID tp_node;
	int tp_tool = 0; // 0 draw, 1 erase, 2 blur, 3 fill, 4 eyedropper, 5 pencil, 6 normal brush
	bool _tp_pixel_tool() const;
	bool _tp_brush_tool() const;
	int _tp_write_mask() const;
	Vector3 _tp_pixel_direction(Camera3D *cam, int si, int tri, Vector2 motion, const Transform3D &mirror) const;
	float tp_radius = 30.0f, tp_strength = 1.0f;
	std::vector<HwPaintTexture> tp_tex;
	std::vector<HwPaintSurface> tp_surf;
	uint64_t tp_surf_key = 0; // (the node, its mesh, the settings the surfaces were made for)
	struct TPPaintView {
		Transform3D mirror;
		Vector3 eye;
		std::vector<std::vector<Vector4>> clip;
		std::vector<float> depth;
		Rect2i bounds;
		bool ortho = false;
		Vector2 height_center;
		float height_radius = 0.f, height_strength = 0.f;
	};
	std::vector<TPPaintView> tp_views;
	int tp_zw = 0, tp_zh = 0;
	Vector2 tp_vsize;
	struct TPTile {
		int tex = 0, tile = 0;
		std::vector<uint8_t> before;
		std::vector<float> w; // (the stroke's strength so far, by texel)
		struct HeightSample {
			float radius = 0.f; // in texture pixels
			float strength = 0.f;
		};
		std::vector<HeightSample> height;
	};
	std::map<std::pair<int, int>, TPTile> tp_stroke;
	bool tp_pick_pending = false, tp_line = false, tp_has_anchor = false;
	Vector2 tp_line_from;
	Vector3 tp_anchor;
	void _tp_anchor(Camera3D *cam, const Vector2 &at);
	void _tp_pencil_segment(Camera3D *cam, const Vector2 &from, const Vector2 &to);
	void _tp_pencil_cell(int si, const Vector2 &cell, const Vector3 &direction);
	bool tp_painting = false, tp_moved = false, tp_resizing = false, tp_resize_strength = false;
	Vector2 tp_last, tp_resize_at, tp_stencil_from;
	float tp_resize_r0 = 0.0f, tp_resize_s0 = 0.0f, tp_left = 0.0f, tp_speed = 0.0f, tp_pressure = 1.0f;
	Vector2 tp_tilt, tp_dir;
	int tp_stencil_drag = 0; // 1 move, 2 scale, 3 turn (Alt+drag, Alt+Shift, Alt+Ctrl)
	Vector2 tp_stencil_pos, tp_stencil_pos0;
	float tp_stencil_scale = 1.0f, tp_stencil_angle = 0.0f, tp_stencil_scale0 = 1.0f, tp_stencil_angle0 = 0.0f;
	bool tp_stencil_placed = false;
	std::vector<uint8_t> tp_stamp_px, tp_stencil_px;
	int tp_stamp_w = 0, tp_stamp_h = 0, tp_stencil_w = 0, tp_stencil_h = 0;
	bool tp_stamp_alpha = false;
	uint64_t tp_stamp_id = 0, tp_stencil_id = 0;
	uint32_t tp_seed = 1;
	MeshInstance3D *tp_mesh() const;
	bool enter_tpaint();
	void exit_tpaint(bool p_reselect = true);
	void tp_settings_changed();
	bool tp_new_pending = false;
	int tp_first_target = -1; // keep the first stroke on the picture it just created
	int _tp_surface_at(Camera3D *p_cam, const Vector2 &p_pos) const;
	bool _tp_prepare(bool p_setup, bool p_new = false, int p_surface = -1);
	void _tp_new(int p_surface);
	RID tp_grid_instance;
	std::vector<Ref<ShaderMaterial>> tp_grid_materials;
	void _tp_grid_clear();
	void _tp_grid_update(Camera3D *p_cam);
	bool _tp_pixel(Camera3D *p_cam, const Vector2 &p_at, int &r_surface, Vector2 &r_cell) const;
	void _tp_pencil(Camera3D *p_cam, const Vector2 &p_at);
	uint64_t _tp_target_key(MeshInstance3D *p_mesh) const;
	std::vector<Transform3D> _tp_mirrors() const;
	void _tp_view(Camera3D *p_cam);
	void _tp_project_view(Camera3D *cam, TPPaintView &view);
	bool _tp_continuous_height() const;
	void _tp_dab_view(const Vector2 &pos, float pressure, const Vector2 &dir, TPPaintView &view);
	void _tp_fill_view(Camera3D *cam, const Vector2 &pos, const Transform3D &mirror);
	void _tp_pencil_view(Camera3D *cam, const Vector2 &from, const Vector2 &to, const Transform3D &mirror);
	bool _tp_screen(const Vector4 &p_clip, Vector2 &r_px) const;
	void _tp_dab(const Vector2 &p_pos, float p_pressure, const Vector2 &p_dir);
	void _tp_stroke_to(const Vector2 &p_pos, float p_pressure);
	void _tp_stroke_end();
	void _tp_fill(Camera3D *p_cam, const Vector2 &p_pos);
	bool _tp_pick(Camera3D *p_cam, const Vector2 &p_pos, bool p_second);
	bool _tp_hit(Camera3D *p_cam, const Vector2 &p_pos, int &r_surf, int &r_tri, Vector3 &r_bary, const Transform3D &mirror = Transform3D()) const;
	TPTile &_tp_tile(int p_tex, int p_tile);
	void _tp_flush();
	void _tp_show(int p_tex);
	bool _tp_save(int p_tex);
	void tp_save_all();
	void tp_menu(int p_id);
	void _tp_undo_apply(const Ref<class HewnPaintUndo> &p_step, bool p_after);
	void _tp_load_stamp();
	void _tp_wheel(const Ref<InputEventMouseButton> &mb);
	int32_t _tp_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_tpaint(Control *p_overlay, Camera3D *p_cam);
	String tp_status() const;
	void _tp_reimported(const PackedStringArray &p_files);
	void _save_external_data() override;
	void _apply_changes() override; // (before a save: the skeleton shown at rest by Rigging / Weight Paint saved as it was)
	void _rest_again();

	// (hw_rig.cpp) Rigging: a Skeleton3D's bones made and shaped at rest - their heads and tails (joined where a child
	// starts at its parent's tail) selected and moved with G / R / S, extruded, added, deleted, duplicated,
	// subdivided, parented, renamed, rolled, made symmetric; Hewn meshes bound to it (automatic weights). The meshes
	// stay where they are (the skins' binds follow the rest).
	bool rig = false, rig_detached = false, rig_rest_was = false;
	ObjectID rig_skel;
	std::vector<int> rig_sel; // points: bone * 2 (head), bone * 2 + 1 (tail); the last one: the active one
	int rig_hover = -1, rig_hover_bone = -1;
	bool rig_modal = false; // (a G / R / S of points)
	bool rig_box = false, rig_press = false, rig_rolling = false;
	Vector2 rig_press_at;
	float rig_roll_from = 0.0f, rig_roll_angle = 0.0f;
	std::vector<int> rig_points; // the points moved (with the ones joined to them, and the mirrored ones)
	Array rig_before; // the skeleton as it was before the change going on
	String rig_action;
	struct RigBase {
		std::vector<Transform3D> g, local; // the rests (in the skeleton, local)
		std::vector<Vector3> head, tail; // (in the skeleton)
		std::vector<Vector3> pp, ps;
		std::vector<Quaternion> pr;
		struct SkinBinds {
			Ref<Skin> skin;
			std::vector<Transform3D> pose;
			std::vector<int> bone;
		};
		std::vector<SkinBinds> skins;
	};
	RigBase rig_base;
	Skeleton3D *rig_skeleton() const;
	bool enter_rig();
	void exit_rig(bool p_reselect = true);
	int32_t _rig_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_rig(Control *p_overlay, Camera3D *p_cam);
	int _rig_pick_point(Camera3D *p_cam, const Vector2 &p_pos) const;
	std::vector<int> _rig_joined(int p_point) const; // the point and the ones at the same place joined to it
	void _rig_select(const std::vector<int> &p_points, bool p_extend);
	std::vector<int> _rig_selected_bones() const; // (both ends selected)
	void _rig_capture();
	void _rig_write(const std::vector<Vector3> &p_head, const std::vector<Vector3> &p_tail, const std::vector<char> &p_changed, const std::vector<float> *p_roll = nullptr);
	bool _rig_start_transform(Modal p_kind, Camera3D *p_cam);
	void _rig_apply(const std::vector<Transform3D> &p_world);
	void _rig_confirm();
	void _rig_cancel();
	void _rig_commit(const String &p_name);
	Array rig_snapshot(Skeleton3D *p_skel, bool p_meshes) const;
	void _rig_restore(Object *p_skel, const Array &p_snap);
	void _rig_mesh_set(Object *p_mesh, const Dictionary &p_state);
	void rig_op(int p_id);
	void _rig_delete();
	void _rig_extrude(Camera3D *p_cam, bool p_duplicate);
	void _rig_rename(const String &p_name);
	void _rig_bind(Skeleton3D *p_skel, const std::vector<HewnMesh3D *> &p_meshes, int p_kind);
	void rig_object_op(const String &p_op); // (the Object menu: bind / unbind the selected Hewn meshes)
	void add_skeleton(int p_kind = 0); // 0: one bone, 1: a human, 2: a four-legged animal
	ConfirmationDialog *rig_rename_dialog = nullptr;
	LineEdit *rig_rename_edit = nullptr;
	void _on_rig_rename_ok();

	// (hw_wpaint.cpp) Weight Paint: a skinned Hewn mesh's weights of one bone painted (draw toward a weight, add,
	// subtract, smooth, sample), shown as colors (blue none, red all); the other bones make room (auto normalize),
	// the other side follows (X mirror). The skeleton shows its rest meanwhile.
	bool wpaint = false, wp_detached = false, wp_rest_was = false;
	ObjectID wp_node, wp_skel;
	int wp_bone = 0, wp_tool = 0; // 0 draw, 1 add, 2 subtract, 3 smooth, 4 sample
	float wp_radius = 40.0f, wp_strength = 0.5f, wp_weight = 1.0f;
	bool wp_painting = false, wp_resizing = false, wp_resize_strength = false;
	Dictionary wp_before;
	Vector2 wp_last, wp_resize_at;
	float wp_left = 0.0f, wp_pressure = 1.0f, wp_resize_r0 = 0.0f, wp_resize_s0 = 0.0f;
	std::vector<int> wp_mirror;
	std::vector<std::vector<int>> wp_nb;
	std::vector<float> wp_reach; // (the stroke's strongest so far, by vertex: draw)
	RID wp_inst;
	Ref<ArrayMesh> wp_view_mesh;
	Ref<ShaderMaterial> wp_view_mat;
	uint64_t wp_view_key = 0;
	HewnMesh3D *wp_mesh() const;
	Skeleton3D *wp_skeleton() const;
	bool enter_wpaint();
	void exit_wpaint(bool p_reselect = true);
	int32_t _wp_input(Camera3D *p_cam, const Ref<InputEvent> &p_event);
	void _draw_wpaint(Control *p_overlay, Camera3D *p_cam);
	void _wp_dab(Camera3D *p_cam, const Vector2 &p_pos, float p_pressure);
	void _wp_stroke_end();
	void _wp_view(); // the colors of the weights on a copy of the mesh (the mesh itself hidden)
	void _wp_view_clear();
	void wp_menu(int p_id);
	void wp_set_bone(int p_bone);
};

} // namespace godot
