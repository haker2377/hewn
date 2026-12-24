#include "hw_editor.h"
#include "hw_api.h"
#include "hw_editor_util.h"

#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_settings.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/popup_panel.hpp>
#include <godot_cpp/classes/shortcut.hpp>
#include <godot_cpp/classes/tree.hpp>
#include <godot_cpp/classes/tree_item.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <algorithm>

using namespace godot;
using namespace hw_editor;

namespace godot {
class HewnCommands : public PopupPanel {
	GDCLASS(HewnCommands, PopupPanel)
	struct Command {
		String id, name, section, keys, terms;
		Callable action;
	};
	std::vector<Command> entries;
	std::set<String> ids;
	HewnEditorPlugin *plugin = nullptr;
	uint64_t camera_id = 0;
	String context;
	LineEdit *query = nullptr;
	Tree *results = nullptr;
	Button *filter = nullptr;
	Label *hint = nullptr;
	PackedStringArray favorites, recent;
	bool only_favorites = false;

	static void _bind_methods() {}
	String mode() const {
		if (plugin->rig) {
			return "rig";
		}
		if (plugin->pose) {
			return "pose";
		}
		if (plugin->wpaint) {
			return "weight_paint";
		}
		if (plugin->tpaint) {
			return "texture_paint";
		}
		if (plugin->vpaint) {
			return "vertex_paint";
		}
		if (plugin->sculpt) {
			return "sculpt";
		}
		if (plugin->hc_edit || plugin->curve_edit || plugin->curve_id.is_valid()) {
			return "curve";
		}
		return plugin->mode == HewnEditorPlugin::MODE_OBJECT ? "object" : "edit";
	}
	static String fold(const String &value) { return value.to_lower().replace(String::chr(0x451), String::chr(0x435)).replace("_", " "); }
	void add(String id, String label, String section, const Callable &action, String keys = String()) {
		if (id.is_empty() || label.is_empty() || !ids.insert(id).second) {
			return;
		}
		String alias = command_alias(label);
		String localized = T(label);
		const int split = label.find("  ");
		if (split >= 0) {
			if (keys.is_empty()) {
				keys = label.substr(split).strip_edges();
			}
			label = label.left(split);
		}
		if (context != "uv") {
			String op = id.trim_prefix("op:").trim_prefix("modal:");
			if (op == "connect_vertices") {
				op = "connect";
			}
			if (op == "obj:edit") {
				op = "edit_mode";
			}
			Ref<EditorSettings> settings = EditorInterface::get_singleton()->get_editor_settings();
			if (id.begins_with("op:") && settings->has_shortcut("hewn/" + op)) {
				Ref<Shortcut> binding = settings->get_shortcut("hewn/" + op);
				keys = binding->get_events().is_empty() ? String() : binding->get_as_text().replace(" (Physical)", "");
			}
		}
		String name = split < 0 ? localized : localized.get_slice("  ", 0);
		if (name == label) {
			name = T(label);
		}
		keys = keys.replace(" - Physical", "");
		String terms =
			name + " " + label + " " + alias + " " + command_alias(label) + " " + section + " " + command_alias(section) + " " + keys;
		entries.push_back({id, name, T(section), keys, fold(terms), action});
	}
	void menu(PopupMenu *pm, const String &section, const String &prefix, bool bar = false) {
		for (int i = 0; i < pm->get_item_count(); ++i) {
			const int id = pm->get_item_id(i);
			if (pm->is_item_separator(i) || pm->is_item_disabled(i) || id >= 1000000) {
				continue;
			}
			String text = pm->get_item_text(i);
			if (PopupMenu *sub = pm->get_item_submenu_node(i)) {
				menu(sub, text, prefix + String("/") + String(sub->get_name()), bar);
				continue;
			}
			String key = prefix + String(":") + String::num_int64(id);
			if (bar && id >= 0 && id < (int)plugin->dock->bar_ops.size()) {
				key = "op:" + plugin->dock->bar_ops[id];
			}
			if (prefix.begins_with("Curve") && id >= 0 && id < (int)plugin->dock->curve_ops.size()) {
				key = "curve:" + plugin->dock->curve_ops[id];
			}
			if (prefix == "unwrap") {
				key = "uv:" + String(pm->get_item_metadata(i));
				if (key == "uv:pack" || key == "uv:quadrify" || key == "uv:relax" || key == "uv:align_h" || key == "uv:align_v" ||
					key == "uv:distribute" || key == "uv:stack_similar" || key.begins_with("uv:fit_cell")) {
					continue;
				}
			}
			add(key, text, section, Callable(pm, "emit_signal").bind("id_pressed", id));
		}
	}
	void items(Camera3D *cam, const String &section, const std::vector<std::pair<String, String>> &list) {
		for (const auto &[title, op] : list) {
			// A modifier index belongs to the selected mesh, not a persistent command.
			if (op.is_empty() || op.begins_with("apply_modifier:")) {
				continue;
			}
			if (op.begins_with("sub:")) {
				auto it = plugin->menu_subs.find(op.substr(4));
				if (it != plugin->menu_subs.end()) {
					items(cam, title, it->second);
				}
			} else if (op.begins_with("check:")) {
				add("op:" + op, title, section, callable_mp(plugin, &HewnEditorPlugin::_menu_toggle).bind(op.substr(6)));
			} else {
				add("op:" + op, title, section, callable_mp(plugin, &HewnEditorPlugin::_run_menu_op).bind(cam, op));
			}
		}
	}
	void dock_actions(HewnDock *dock) {
		for (int i = 0; i < dock->tabs->get_tab_count(); ++i) {
			auto *page = dock->tabs->get_tab_control(i);
			const String section = page->get_meta("_hewn_tab", String());
			if (section.is_empty() ||
				(context == "edit" ? section != "Edit" && section != "Material" && section != "UV"
								   : section != "Object" && section != "Scene" && section != "Create" && section != "Material")) {
				continue;
			}
			auto buttons = page->find_children("*", "Button", true, false);
			for (int j = 0; j < buttons.size(); ++j) {
				Button *button = Object::cast_to<Button>(buttons[j]);
				if (!button || !button->has_meta("_hewn_op") || button->is_disabled()) {
					continue;
				}
				const String op = button->get_meta("_hewn_op");
				if (op.begins_with("curve:")) {
					continue;
				}
				add("op:" + op, button->get_text(), section, Callable(button, "emit_signal").bind("pressed"));
			}
		}
	}
	void transform(int index) {
		if (context == "uv") {
			const HewnUVCanvas::Xform modes[] = {HewnUVCanvas::XF_MOVE, HewnUVCanvas::XF_ROTATE, HewnUVCanvas::XF_SCALE};
			plugin->uv_canvas->_start_xf(modes[index], false);
			return;
		}
		auto *cam = Object::cast_to<Camera3D>(ObjectDB::get_instance(camera_id));
		if (!cam) {
			return;
		}
		using P = HewnEditorPlugin;
		const P::Modal modes[] = {P::MODAL_MOVE, P::MODAL_ROTATE, P::MODAL_SCALE};
		if (context == "object") {
			plugin->_start_object_transform(modes[index], cam);
		} else if (context == "pose") {
			plugin->_pose_start_transform(modes[index], cam);
		} else if (context == "rig") {
			plugin->_rig_start_transform(modes[index], cam);
		} else {
			plugin->_start_transform(modes[index], cam);
		}
	}
	void collect(Camera3D *cam) {
		HewnDock *d = plugin->dock;
		if (context == "uv") {
			auto *canvas = plugin->uv_canvas;
			Node *header = canvas->get_parent()->find_child("HewnUVHeader", false, false);
			for (int i = 0; header && i < header->get_child_count(); ++i) {
				if (auto *mb = Object::cast_to<MenuButton>(header->get_child(i))) {
					menu(mb->get_popup(), mb->get_text(), "uv_menu");
				}
			}
			canvas->prepare_u_menu();
			menu(canvas->u_menu, "UV", "unwrap");
		} else {
			auto header = [&](MenuButton *button, const String &section, bool bar = false) {
				if (!button) {
					return;
				}
				PopupMenu *pm = button->get_popup();
				pm->emit_signal("about_to_popup");
				menu(pm, section, section, bar);
			};
			auto saved = plugin->menu_subs;
			if (context == "edit") {
				// Shared commands (e.g. Extrude) take the active element's name.
				auto *mesh = d->mesh_menu->get_popup();
				String active = plugin->mode == HewnEditorPlugin::MODE_FACE	  ? "Face"
								: plugin->mode == HewnEditorPlugin::MODE_EDGE ? "Edge"
																			  : "Vertex";
				if (auto *sub = Object::cast_to<PopupMenu>(mesh->get_node_or_null(NodePath(active)))) {
					menu(sub, active, active, true);
				}
				header(d->mesh_menu, "Mesh", true);
				add("op:delete", "Delete Menu", "Mesh", callable_mp(plugin, &HewnEditorPlugin::_delete_menu).bind(cam));
				add("op:extrude_menu", "Extrude Menu", "Mesh", callable_mp(plugin, &HewnEditorPlugin::_show_extrude_menu).bind(cam));
				items(cam, "UV", plugin->uv_items());
			} else if (context == "object") {
				header(d->object_menu, "Object", true);
				if (!plugin->_selected_meshes().empty()) {
					items(cam, "Object", plugin->object_menu_items());
				}
			} else if (context == "curve") {
				header(d->curve_menu, "Curve");
			} else if (plugin->tpaint) {
				header(d->tp_menu, "Texture Paint");
			} else if (plugin->vpaint) {
				header(d->paint_more, "Vertex Paint");
			} else if (plugin->wpaint) {
				header(d->wp_menu_btn, "Weight Paint");
			} else if (plugin->pose) {
				header(d->pose_menu, "Pose");
			} else if (plugin->rig) {
				header(d->rig_menu, "Rigging");
			}
			if (context == "object" || context == "edit") {
				items(cam, "Add", plugin->add_items());
				dock_actions(d);
			}
			header(d->interaction_menu, "Mode");
			plugin->menu_subs = std::move(saved);
			for (int i = 0; i < HewnEditorPlugin::TOOLCOL_COUNT; ++i) {
				Button *b = d->tool_buttons[i];
				if (!b || b->is_disabled() || !plugin->tool_shown(i)) {
					continue;
				}
				add("tool:" + String::num_int64(i), b->get_tooltip_text().get_slice("\n", 0), "Tools",
					callable_mp(plugin, &HewnEditorPlugin::select_tool).bind(i));
			}
		}
		if (context == "object" || context == "edit" || context == "uv" || context == "pose" || context == "rig") {
			const char *ids[] = {"op:move", "op:rotate", "op:scale"};
			const char *labels[] = {"Move  G", "Rotate  R", "Scale  S"};
			for (int i = 0; i < 3; i++) {
				add(ids[i], labels[i], "Transform", callable_mp(this, &HewnCommands::transform).bind(i));
			}
		}
		Array extensions = hw_api::commands(context);
		for (int i = 0; i < extensions.size(); ++i) {
			Array row = extensions[i];
			String path = row[2];
			add(row[0], row[1], path.is_empty() ? String("GDScript") : path, row[4], row[3]);
		}
	}

	String store_key(const String &kind) const { return "commands_" + context + "_" + kind; }
	void refresh(const String &text) {
		results->clear();
		TreeItem *root = results->create_item();
		const auto words = fold(text.strip_edges()).split(" ", false);
		std::vector<std::pair<int, int>> ranked;
		for (int i = 0; i < (int)entries.size(); i++) {
			const auto &e = entries[i];
			const int fav = favorites.find(e.id), last = recent.find(e.id);
			if (only_favorites && fav < 0) {
				continue;
			}
			int score = 0;
			for (int w = 0; w < words.size(); ++w) {
				int at = e.terms.find(words[w]);
				if (at < 0) {
					score = -1;
					break;
				}
				score += at == 0 ? 0 : at < e.name.length() ? 1 : 2;
			}
			if (score < 0) {
				continue;
			}
			ranked.emplace_back(score * 10000 + (only_favorites ? fav : last >= 0 ? last : 20), i);
		}
		std::sort(ranked.begin(), ranked.end());
		for (const auto &[rank, index] : ranked) {
			const auto &e = entries[index];
			TreeItem *row = results->create_item(root);
			row->set_metadata(0, index);
			row->set_text(0, String::chr(favorites.has(e.id) ? 0x2605 : 0x2606));
			row->set_text(1, e.name);
			row->set_text(2, !only_favorites && words.is_empty() && recent.has(e.id) ? T("Recent") : e.section);
			row->set_text(3, e.keys);
			row->set_text_alignment(3, HORIZONTAL_ALIGNMENT_RIGHT);
			for (int c = 0; c < 4; ++c) {
				row->set_tooltip_text(c, e.section + String(" / ") + e.name + String("   ") + e.keys);
			}
		}
		if (root->get_first_child()) {
			root->get_first_child()->select(1);
		}
		hint->set_text(ranked.empty() ? (only_favorites && text.is_empty() ? T("No favorites yet. Switch to search to add commands.")
																		   : T("No matching commands"))
									  : T("Enter to run   |   Right-click or click the star to toggle favorites"));
	}
	void toggle_filter(bool value) {
		only_favorites = value;
		refresh(query->get_text());
		query->grab_focus();
	}
	void favorite(int index) {
		const String id = entries[index].id;
		int pos = favorites.find(id);
		if (pos < 0) {
			favorites.push_back(id);
		} else {
			favorites.remove_at(pos);
		}
		EditorInterface::get_singleton()->get_editor_settings()->set_project_metadata("hewn", store_key("favorites"), favorites);
		refresh(query->get_text());
		query->grab_focus();
	}
	void run(int index) {
		if (!is_visible() || index < 0 || index >= (int)entries.size()) {
			return;
		}
		const Command e = entries[index];
		auto *camera = camera_id ? Object::cast_to<Camera3D>(ObjectDB::get_instance(camera_id)) : nullptr;
		hide();
		if (!e.action.is_valid() || !plugin->dock || (context != "uv" && (!camera || mode() != context))) {
			return;
		}
		int at = recent.find(e.id);
		if (at >= 0) {
			recent.remove_at(at);
		}
		recent.insert(0, e.id);
		if (recent.size() > 8) {
			recent.resize(8);
		}
		EditorInterface::get_singleton()->get_editor_settings()->set_project_metadata("hewn", store_key("recent"), recent);
		if (context == "uv") {
			plugin->uv_canvas->grab_focus();
		} else {
			plugin->_focus_viewport(camera);
		}
		if (e.action.get_object_id() == get_instance_id()) {
			e.action.call();
		} else {
			e.action.call_deferred();
		}
	}
	void submit(const String &) {
		if (TreeItem *row = results->get_selected()) {
			run(row->get_metadata(0));
		}
	}
	void keys(const Ref<InputEvent> &event) {
		Ref<InputEventKey> key = event;
		if (key.is_null() || !key->is_pressed()) {
			return;
		}
		Key code = key_code(key);
		if (code == KEY_ESCAPE) {
			query->accept_event();
			hide();
		} else if (code == KEY_DOWN || code == KEY_UP) {
			query->accept_event();
			TreeItem *row = results->get_selected();
			if (!row) {
				return;
			}
			TreeItem *next = code == KEY_DOWN ? row->get_next() : row->get_prev();
			if (next) {
				next->select(1);
				results->scroll_to_item(next);
			}
		}
	}
	void mouse(const Ref<InputEvent> &event) {
		Ref<InputEventMouseButton> b = event;
		if (b.is_null() || !b->is_pressed() || (b->get_button_index() != MOUSE_BUTTON_LEFT && b->get_button_index() != MOUSE_BUTTON_RIGHT)) {
			return;
		}
		TreeItem *row = results->get_item_at_position(b->get_position());
		if (!row) {
			return;
		}
		results->accept_event();
		const int index = row->get_metadata(0);
		if (b->get_button_index() == MOUSE_BUTTON_RIGHT || results->get_column_at_position(b->get_position()) == 0) {
			callable_mp(this, &HewnCommands::favorite).call_deferred(index);
		} else {
			run(index);
		}
	}

  public:
	void open(HewnEditorPlugin *owner, Camera3D *camera, bool uv, bool fav) {
		plugin = owner;
		context = uv ? String("uv") : mode();
		camera_id = camera ? camera->get_instance_id() : 0;
		owner->connect("tree_exiting", Callable(this, "queue_free"));
		auto *ei = EditorInterface::get_singleton();
		Ref<EditorSettings> settings = ei->get_editor_settings();
		favorites = settings->get_project_metadata("hewn", store_key("favorites"), PackedStringArray());
		recent = settings->get_project_metadata("hewn", store_key("recent"), PackedStringArray());
		collect(camera);
		set_name("HewnCommands");
		auto *body = memnew(VBoxContainer);
		add_child(body);
		auto *top = memnew(HBoxContainer);
		body->add_child(top);
		query = memnew(LineEdit);
		query->set_name("CommandQuery");
		query->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		query->set_placeholder(T("Search Commands"));
		query->set_clear_button_enabled(true);
		top->add_child(query);
		filter = memnew(Button);
		filter->set_text(T("Favorites"));
		filter->set_toggle_mode(true);
		filter->set_pressed_no_signal(fav);
		filter->set_focus_mode(Control::FOCUS_NONE);
		top->add_child(filter);
		results = memnew(Tree);
		results->set_name("CommandResults");
		results->set_hide_root(true);
		results->set_focus_mode(Control::FOCUS_NONE);
		results->set_select_mode(Tree::SELECT_ROW);
		results->set_columns(4);
		results->set_column_expand(0, false);
		results->set_column_custom_minimum_width(0, 30 * ei->get_editor_scale());
		results->set_column_expand_ratio(1, 3);
		results->set_v_size_flags(Control::SIZE_EXPAND_FILL);
		body->add_child(results);
		hint = memnew(Label);
		hint->set_clip_text(true);
		body->add_child(hint);
		filter->connect("toggled", callable_mp(this, &HewnCommands::toggle_filter));
		results->connect("gui_input", callable_mp(this, &HewnCommands::mouse));
		query->connect("gui_input", callable_mp(this, &HewnCommands::keys));
		query->connect("text_changed", callable_mp(this, &HewnCommands::refresh));
		query->connect("text_submitted", callable_mp(this, &HewnCommands::submit));
		connect("popup_hide", Callable(this, "queue_free"));
		only_favorites = fav;
		refresh("");
		const int rows = results->get_root()->get_child_count();
		const int height = fav ? CLAMP(96 + rows * 30, 150, 360) : 360;
		Vector2i size = Vector2(560, height) * ei->get_editor_scale();
		if (fav) {
			auto *host = get_parent()->get_window();
			const Vector2i origin = host->is_embedding_subwindows() ? Vector2i() : host->get_position();
			const Vector2i area = host->get_size();
			size = size.min(area);
			const Vector2i at = Vector2i(host->get_mouse_position()).min(area - size).max(Vector2i());
			popup(Rect2i(origin + at, size));
		} else {
			popup_centered_clamped(size);
		}
		query->call_deferred("grab_focus");
	}
};
} // namespace godot

void register_hewn_commands() { GDREGISTER_INTERNAL_CLASS(HewnCommands); }

void HewnEditorPlugin::show_commands(Camera3D *camera, bool uv, bool favorites) {
	if (!dock || (uv ? !uv_canvas : !camera)) {
		return;
	}
	auto *panel = memnew(HewnCommands);
	Node *host = uv ? static_cast<Node *>(uv_canvas) : static_cast<Node *>(EditorInterface::get_singleton()->get_base_control());
	host->add_child(panel);
	panel->open(this, camera, uv, favorites);
}

void HewnEditorPlugin::command_button() {
	if (modal == MODAL_NONE || modal == MODAL_SCULPT || modal == MODAL_PAINT) {
		show_commands(_viewport_camera(), false, false);
	}
}
