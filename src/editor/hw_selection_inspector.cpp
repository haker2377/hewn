#include "hw_editor.h"
#include "hw_editor_util.h"

#include <godot_cpp/classes/color_picker.hpp>
#include <godot_cpp/classes/color_picker_button.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_inspector.hpp>
#include <godot_cpp/classes/editor_property.hpp>
#include <godot_cpp/classes/editor_resource_picker.hpp>
#include <godot_cpp/classes/editor_settings.hpp>
#include <godot_cpp/classes/grid_container.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/tab_container.hpp>
#include <godot_cpp/classes/theme.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <unordered_set>

using namespace godot;
using namespace hw_editor;

namespace {
template <typename T> struct Common {
	T value{};
	bool present = false, mixed = false;
	void add(T v) {
		if (!present) {
			present = true;
			value = v;
		} else if (value != v) {
			mixed = true;
		}
	}
};
} // namespace

namespace godot {
// One panel belongs to one inspector instance. Keep the controls alive across
// selection changes so a drag never rebuilds the surrounding inspector.
class HewnSelectionPanel : public VBoxContainer {
	GDCLASS(HewnSelectionPanel, VBoxContainer)
	using Plugin = HewnEditorPlugin;
	uint64_t mesh_id = 0, hash = 0;
	bool syncing = false;
	double elapsed = 0;
	Button *header = nullptr;
	VBoxContainer *body = nullptr;
	GridContainer *vertices = nullptr, *edges = nullptr, *faces = nullptr;
	EditorProperty *position = nullptr;
	Vector3 selection_center;
	bool axis_dragging = false;
	HewnDragField *vcrease = nullptr, *ecrease = nullptr, *bevel = nullptr, *group = nullptr;
	CheckBox *seam = nullptr, *sharp = nullptr, *smooth = nullptr, *two_sided = nullptr;
	ColorPickerButton *color = nullptr;
	Label *color_label = nullptr;
	OptionButton *slots = nullptr;
	EditorResourcePicker *material = nullptr;

	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("get_selection_center"), &HewnSelectionPanel::get_selection_center);
		ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "selection_center", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "",
					 "get_selection_center");
	}
	void axis_grabbed() {
		if (!axis_dragging) {
			axis_dragging = true;
			HewnDragField::drag_count++;
		}
	}
	void axis_released() {
		if (axis_dragging) {
			axis_dragging = false;
			HewnDragField::drag_count--;
			hash = 0;
		}
	}
	Vector3 get_selection_center() const { return selection_center; }
	void center_changed(const StringName &, const Variant &value, const StringName &field, bool) {
		const Vector3 v = value;
		if (field == StringName("x") || field == StringName("y") || field == StringName("z")) {
			apply(v[field == StringName("x") ? 0 : field == StringName("y") ? 1 : 2], String("v") + String(field));
		} else {
			apply(v, "vposition");
		}
	}
	Plugin *active() const {
		auto *p = Plugin::singleton;
		if (!p || !p->dock || !p->show_selection_inspector || p->mode == Plugin::MODE_OBJECT || p->vpaint || p->sculpt || p->pose || p->rig ||
			p->tpaint || p->wpaint) {
			return nullptr;
		}
		auto *mesh = p->get_edited();
		if (!mesh || mesh->get_instance_id() != mesh_id) {
			return nullptr;
		}
		const auto &s = mesh->selection;
		if (s.verts.empty() && s.edges.empty() && s.faces.empty()) {
			return nullptr;
		}
		return p;
	}
	Plugin *editable() const {
		auto *p = active();
		return p && !syncing && is_visible_in_tree() && !p->editing && p->modal == Plugin::MODAL_NONE && hash == p->_ei_state_hash()
				   ? p
				   : nullptr;
	}
	void apply(const Variant &value, const String &key) {
		if (auto *p = editable()) {
			if (key == "smooth") {
				p->run_op((bool)value ? "smooth_faces" : "flat_faces");
			} else {
				p->_ei_apply(key, value);
			}
			// The detailed tab also reflects edits from this panel.
			p->ei_hash = 0;
			refresh();
		}
	}
	void set_number(double value, const String &key) { apply(value, key); }
	void set_flag(bool value, const String &key) { apply(value, key); }
	void set_color(Color value) { apply(value, "vcolor"); }
	void choose_slot(int index) {
		if (index >= 0) {
			apply(slots->get_item_id(index), "fmat");
		}
	}
	void choose_material(const Ref<Resource> &resource) {
		if (auto *p = editable()) {
			p->_ei_set_material(resource);
			hash = 0;
		}
	}
	void picker_created() { color->get_picker()->set_deferred_mode(true); }
	void details() {
		if (auto *p = active()) {
			auto *dock = p->dock;
			dock->make_visible();
			dock->tabs->set_current_tab(dock->tabs->get_tab_idx_from_control(Object::cast_to<Control>(dock->ei_tab_body->get_parent())));
			p->_ei_update(true);
		}
	}
	void fold(bool expanded) {
		body->set_visible(expanded);
		header->set_button_icon(
			EditorInterface::get_singleton()->get_editor_theme()->get_icon(expanded ? "arrow" : "arrow_collapsed", "Tree"));
		if (!syncing) {
			EditorInterface::get_singleton()->get_editor_settings()->set_project_metadata("hewn", "selection_expanded", expanded);
		}
		hash = 0;
	}
	GridContainer *grid(const String &name) {
		auto *g = memnew(GridContainer);
		g->set_name(name);
		g->set_columns(2);
		body->add_child(g);
		return g;
	}
	Label *label(GridContainer *g, const String &text) {
		auto *l = memnew(Label);
		l->set_text(T(text));
		l->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
		l->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		g->add_child(l);
		return l;
	}
	void field(GridContainer *g, Control *control, const String &key) {
		control->set_name("Selection_" + key);
		control->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		control->set_custom_minimum_size(Vector2(62, 0) * EditorInterface::get_singleton()->get_editor_scale());
		g->add_child(control);
	}
	HewnDragField *number(GridContainer *g, const String &key) {
		auto *f = memnew(HewnDragField);
		f->setup(0, key == "fsmooth" ? 1e6 : 1, 0.01, key == "fsmooth", 0);
		field(g, f, key);
		f->connect("value_changed", callable_mp(this, &HewnSelectionPanel::set_number).bind(key));
		return f;
	}
	CheckBox *flag(GridContainer *g, const String &title, const String &key) {
		label(g, title);
		auto *box = memnew(CheckBox);
		field(g, box, key);
		box->connect("toggled", callable_mp(this, &HewnSelectionPanel::set_flag).bind(key));
		return box;
	}
	void build(Plugin *p) {
		header = memnew(Button);
		header->set_name("SelectionHeader");
		header->set_toggle_mode(true);
		header->set_text_alignment(HORIZONTAL_ALIGNMENT_LEFT);
		header->set_clip_text(true);
		add_child(header);
		body = memnew(VBoxContainer);
		add_child(body);
		position = EditorInspector::instantiate_property_editor(this, Variant::VECTOR3, "selection_center", PROPERTY_HINT_RANGE,
																"-1000000,1000000,0.001,suffix:m", PROPERTY_USAGE_EDITOR);
		position->set_name("SelectionPosition");
		position->set_object_and_property(this, "selection_center");
		position->connect("property_changed", callable_mp(this, &HewnSelectionPanel::center_changed));
		body->add_child(position);
		const TypedArray<Node> axes = position->find_children("*", "EditorSpinSlider", true, false);
		for (int i = 0; i < axes.size(); ++i) {
			auto *axis = Object::cast_to<EditorSpinSlider>(axes[i]);
			axis->set_control_state(EditorSpinSlider::CONTROL_STATE_HIDE);
			// A click starts a grab too, but opening the text editor skips ungrabbed.
			// End the drag before typed values enter the undo history.
			axis->connect("value_focus_entered", callable_mp(this, &HewnSelectionPanel::axis_released));
			axis->connect("grabbed", callable_mp(this, &HewnSelectionPanel::axis_grabbed));
			axis->connect("ungrabbed", callable_mp(this, &HewnSelectionPanel::axis_released));
			axis->connect("tree_exiting", callable_mp(this, &HewnSelectionPanel::axis_released));
		}
		vertices = grid("SelectionVertices");
		color_label = label(vertices, "Color");
		color = memnew(ColorPickerButton);
		field(vertices, color, "vcolor");
		color->connect("picker_created", callable_mp(this, &HewnSelectionPanel::picker_created));
		color->connect("color_changed", callable_mp(this, &HewnSelectionPanel::set_color));
		label(vertices, "Vertex Crease");
		vcrease = number(vertices, "vcrease");
		edges = grid("SelectionEdges");
		seam = flag(edges, "Seam", "eseam");
		sharp = flag(edges, "Sharp", "esharp");
		label(edges, "Crease");
		ecrease = number(edges, "ecrease");
		label(edges, "Bevel Weight");
		bevel = number(edges, "ebevel");
		faces = grid("SelectionFaces");
		label(faces, "Material");
		auto *materials = memnew(VBoxContainer);
		field(faces, materials, "materials");
		slots = memnew(OptionButton);
		slots->set_name("Selection_fmat");
		slots->set_fit_to_longest_item(false);
		slots->set_clip_text(true);
		slots->connect("item_selected", callable_mp(this, &HewnSelectionPanel::choose_slot));
		materials->add_child(slots);
		material = memnew(EditorResourcePicker);
		material->set_name("SelectionMaterial");
		material->set_base_type("Material");
		material->connect("resource_changed", callable_mp(this, &HewnSelectionPanel::choose_material));
		material->connect("resource_selected", callable_mp(p, &Plugin::_ei_open_material));
		materials->add_child(material);
		smooth = flag(faces, "Shade Smooth", "smooth");
		two_sided = flag(faces, "Double Sided", "fdouble");
		label(faces, "Smoothing Group");
		group = number(faces, "fsmooth");
		auto *more = memnew(Button);
		more->set_name("SelectionDetails");
		more->set_text(T("More Details"));
		more->connect("pressed", callable_mp(this, &HewnSelectionPanel::details));
		body->add_child(more);
		header->connect("toggled", callable_mp(this, &HewnSelectionPanel::fold));
		const bool expanded =
			EditorInterface::get_singleton()->get_editor_settings()->get_project_metadata("hewn", "selection_expanded", true);
		header->set_pressed_no_signal(expanded);
		fold(expanded);
	}

	void show_flag(CheckBox *box, const Common<bool> &state) {
		box->set_pressed_no_signal(!state.mixed && state.value);
		box->set_text(state.mixed ? String::chr(0x2014) : String());
	}
	void show_number(HewnDragField *box, double value, bool mixed = false) {
		if (box->is_dragging()) {
			return;
		}
		box->set_value_no_signal(value);
		box->set_mixed(mixed);
	}
	void update_vertices(Plugin *p, const hewn::Mesh &mesh) {
		auto ids = p->_selected_verts();
		if (ids.empty()) {
			return;
		}
		Vector3 center;
		Common<float> crease;
		for (int id : ids) {
			center += mesh.pos[id];
			auto it = mesh.vert_crease.find(id);
			crease.add(it == mesh.vert_crease.end() ? 0.f : it->second);
		}
		center /= float(ids.size());
		selection_center = center;
		position->set_label(T(ids.size() == 1 ? "Position" : "Selection Center"));
		if (!axis_dragging) {
			position->update_property();
		}
		show_number(vcrease, crease.value, crease.mixed);
		std::unordered_set<int> selected(ids.begin(), ids.end());
		Common<Color> tint;
		for (const auto &face : mesh.faces) {
			for (int i = 0; i < face.size(); i++) {
				if (selected.count(face.v[i])) {
					tint.add(i < (int)face.col.size() ? face.col[i] : Color(1, 1, 1, 1));
				}
			}
			if (tint.mixed) {
				break;
			}
		}
		color_label->set_text(T("Color") + (tint.mixed ? String(" ") + String::chr(0x2014) : String()));
		color->set_disabled(!tint.present);
		color->set_pick_color(tint.present ? tint.value : Color(1, 1, 1, 1));
	}
	void update_edges(const hewn::Mesh &mesh, const hewn::Selection &sel) {
		Common<bool> seams, sharps;
		Common<float> creases, weights;
		for (const auto &edge : sel.edges) {
			auto it = mesh.edge_attrs.find(hewn::ekey(edge));
			const auto attr = it == mesh.edge_attrs.end() ? hewn::EdgeAttr() : it->second;
			seams.add(attr.seam);
			sharps.add(attr.sharp);
			creases.add(attr.crease);
			weights.add(attr.bevel_weight);
		}
		show_flag(seam, seams);
		show_flag(sharp, sharps);
		show_number(ecrease, creases.value, creases.mixed);
		show_number(bevel, weights.value, weights.mixed);
	}
	void update_faces(HewnMesh3D *node) {
		const auto &mesh = node->get_data();
		Common<bool> shading, sides;
		Common<int> groups, indices;
		for (int id : node->selection.faces) {
			if (id < 0 || id >= (int)mesh.faces.size()) {
				continue;
			}
			const auto &face = mesh.faces[id];
			shading.add(face.smooth != 0);
			sides.add(face.double_sided);
			groups.add(face.smooth);
			indices.add(face.material);
		}
		show_flag(smooth, shading);
		show_flag(two_sided, sides);
		show_number(group, groups.value, groups.mixed);
		const auto mats = node->get_materials();
		slots->clear();
		for (int i = 0; i < MAX(indices.value + 1, (int)mats.size()); i++) {
			Ref<Material> mat = i < mats.size() ? Ref<Material>(mats[i]) : Ref<Material>();
			String title = T("(default)");
			if (mat.is_valid()) {
				title = mat->get_name();
				if (title.is_empty()) {
					title = mat->get_path().is_empty() || mat->get_path().contains("::") ? mat->get_class() : mat->get_path().get_file();
				}
			}
			slots->add_item(vformat("%d: %s", i, title), i);
		}
		if (indices.mixed) {
			slots->select(-1);
			slots->set_text(String::chr(0x2014));
		} else {
			slots->select(slots->get_item_index(indices.value));
		}
		material->set_edited_resource(indices.mixed ? Ref<Material>() : node->get_material_for_slot(indices.value));
	}
	void refresh() {
		auto *p = active();
		if (!p) {
			hide();
			hash = 0;
			return;
		}
		auto *n = p->get_edited();
		const auto &sel = n->selection;
		const bool v = p->has_mode(Plugin::MODE_VERTEX) && !sel.verts.empty();
		const bool e = p->has_mode(Plugin::MODE_EDGE) && !sel.edges.empty();
		const bool f = p->has_mode(Plugin::MODE_FACE) && !sel.faces.empty();
		if (!v && !e && !f) {
			hide();
			hash = p->_ei_state_hash();
			return;
		}
		syncing = true;
		if (!header) {
			build(p);
		}
		const int count = (v ? sel.verts.size() : 0) + (e ? sel.edges.size() : 0) + (f ? sel.faces.size() : 0);
		const String kind = (int(v) + int(e) + int(f) == 1) ? T(v ? "Vertices" : e ? "Edges" : "Faces") : String();
		header->set_text(vformat("%s (%d)", T("Selection"), count));
		header->set_tooltip_text(kind);
		position->set_visible(v);
		vertices->set_visible(v);
		edges->set_visible(e);
		faces->set_visible(f);
		if (body->is_visible()) {
			if (v) {
				update_vertices(p, n->get_data());
			}
			if (e) {
				update_edges(n->get_data(), sel);
			}
			if (f) {
				update_faces(n);
			}
		}
		show();
		hash = p->_ei_state_hash();
		syncing = false;
	}

  public:
	void setup(HewnMesh3D *node) {
		mesh_id = node->get_instance_id();
		set_name("HewnSelection");
		hide();
		set_process(true);
	}
	void _process(double delta) override {
		auto *p = active();
		if (!p) {
			if (is_visible()) {
				hide();
			}
			hash = 0;
			return;
		}
		if (p->editing || p->modal != Plugin::MODAL_NONE || !get_parent_control() || !get_parent_control()->is_visible_in_tree()) {
			return;
		}
		elapsed += delta;
		if (hash && elapsed < 0.05) {
			return;
		}
		elapsed = 0;
		if (p->_ei_state_hash() != hash) {
			refresh();
		}
	}
};

class HewnSelectionInspector : public EditorInspectorPlugin {
	GDCLASS(HewnSelectionInspector, EditorInspectorPlugin)
	static void _bind_methods() {}

  public:
	bool _can_handle(Object *object) const override { return Object::cast_to<HewnMesh3D>(object) != nullptr; }
	void _parse_begin(Object *object) override {
		auto *node = Object::cast_to<HewnMesh3D>(object);
		if (!node) {
			return;
		}
		auto *panel = memnew(HewnSelectionPanel);
		panel->setup(node);
		add_custom_control(panel);
	}
};
} // namespace godot

void register_hewn_selection_inspector() {
	GDREGISTER_INTERNAL_CLASS(HewnSelectionPanel);
	GDREGISTER_INTERNAL_CLASS(HewnSelectionInspector);
}

void HewnEditorPlugin::install_selection_inspector() {
	selection_inspector = Ref<HewnSelectionInspector>(memnew(HewnSelectionInspector));
	add_inspector_plugin(selection_inspector);
}
