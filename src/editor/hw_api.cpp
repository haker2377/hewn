#include "hw_api.h"
#include "hw_editor.h"

#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_settings.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/shortcut.hpp>
#include <godot_cpp/classes/undo_redo.hpp>
#include <map>

namespace godot {

class HewnEditor : public Object {
	GDCLASS(HewnEditor, Object)

	using Plugin = HewnEditorPlugin;
	Plugin *plugin = nullptr;
	enum Kind { MENU, BUTTON, KEY_BINDING, TAB, TOOL };
	int tool_id = 0;
	uint64_t tool_mesh = 0;
	String tool_mode;
	bool switching = false;
	struct Entry {
		Kind kind;
		String path, title;
		Callable callback;
		Dictionary options;
		uint64_t control = 0;
		uint64_t owner = 0;
		Ref<Shortcut> shortcut;
		uint64_t parameters = 0;
	};
	std::map<int, Entry> entries;
	int serial = 1000000;
	String action;
	std::map<uint64_t, PackedByteArray> before;
	// During a drag, restore the same snapshot repeatedly without decompressing
	// the undo payload on each mouse motion.
	std::map<uint64_t, Dictionary> preview;
	uint64_t last_mesh = 0;
	int last_tool = -1;
	String last_mode;
	Vector3 last_cursor;
	std::map<uint64_t, uint64_t> revisions;

	static Object *resolve(uint64_t id) {
		return id ? ObjectDB::get_instance(ObjectID(id)) : nullptr;
	}

	bool matches(const Entry &e, const String &key) const {
		Variant condition = e.options.get(key, true);
		if (condition.get_type() != Variant::CALLABLE) {
			return (bool)condition;
		}
		Callable test = condition;
		return test.is_valid() && (bool)test.call();
	}

	void invoke(int id) {
		auto it = entries.find(id);
		if (it != entries.end() && it->second.kind == TOOL) {
			if (tool_id == id) deactivate_tool();
			else activate_tool(it->second.title);
			return;
		}
		run(id);
	}

	bool run(int id) {
		auto it = entries.find(id);
		if (!plugin || it == entries.end() || !action.is_empty()) {
			return false;
		}
		Entry e = it->second;
		if (matches(e, "visible") && matches(e, "enabled") && entries.count(id) && e.callback.is_valid()) {
			int previous_tool = tool_id;
			e.callback.call();
			// A script error can return early. Never leave a partial edit for the next command.
			if (!action.is_empty() && (!tool_id || previous_tool == tool_id)) {
				cancel_action();
			}
			return true;
		}
		return false;
	}

	void unmount(const Entry &e) {
		Control *c = Object::cast_to<Control>(resolve(e.control));
		if (c && (c->get_parent() == plugin->dock->tabs || c->get_parent() == plugin->dock->tool_body)) {
			c->get_parent()->remove_child(c);
		}
		if (c && (e.kind == BUTTON || e.kind == TOOL)) {
			c->queue_free();
		}
	}

	void owner_exiting(int64_t owner) {
		std::vector<int> ids;
		for (const auto &[id, e] : entries) {
			if (e.owner == (uint64_t)owner) ids.push_back(id);
		}
		for (int id : ids) remove(id);
	}

	void remove(int id) {
		if (id && id == tool_id) deactivate_tool();
		auto it = entries.find(id);
		if (it == entries.end()) {
			return;
		}
		Entry e = it->second;
		entries.erase(it);
		if (e.shortcut.is_valid() && e.shortcut->get_events() == Array(e.shortcut->get_meta("original"))) {
			// Leave a user's remapping in settings so it survives re-enabling the add-on.
			EditorInterface::get_singleton()->get_editor_settings()->remove_shortcut("hewn/extensions/" + e.path);
		}
		if (plugin) unmount(e);
		if (Node *owner = Object::cast_to<Node>(resolve(e.owner))) {
			for (const auto &[other, entry] : entries) {
				if (entry.owner == e.owner) {
					return;
				}
			}
			Callable cleanup = callable_mp(this, &HewnEditor::owner_exiting).bind((int64_t)e.owner);
			if (owner->is_connected("tree_exiting", cleanup)) {
				owner->disconnect("tree_exiting", cleanup);
			}
		}
	}

	void mount(int id) {
		Entry &e = entries.at(id);
		auto dock = plugin->dock;
		if (e.kind == TAB) {
			Control *c = Object::cast_to<Control>(resolve(e.control));
			if (c && !c->get_parent()) {
				String title = e.title;
				dock->tabs->add_child(c);
				dock->tabs->set_tab_title(dock->tabs->get_tab_idx_from_control(c), title);
			}
		} else if (e.kind == BUTTON || e.kind == TOOL) {
			Button *b = memnew(Button);
			b->set_toggle_mode(e.kind == TOOL);
			e.control = b->get_instance_id();
			b->set_name(e.title);
			Ref<Texture2D> icon = e.options.get("icon", Variant());
			if (icon.is_valid()) {
				b->set_button_icon(icon);
				b->set_expand_icon(true);
				b->set_custom_minimum_size(Vector2(30, 30) * EditorInterface::get_singleton()->get_editor_scale());
			} else {
				b->set_text(e.title);
			}
			b->set_tooltip_text(e.options.get("tooltip", e.title));
			b->connect("pressed", callable_mp(this, &HewnEditor::invoke).bind(id));
			dock->tool_body->add_child(b);
		}
	}

	int find(Kind kind, const String &path, const String &title) const {
		for (const auto &[id, e] : entries) {
			if (e.kind == kind && e.path == path && (title.is_empty() || title == e.title)) {
				return id;
			}
		}
		return 0;
	}

	bool add(Entry e) {
		if (e.title.is_empty() || (e.kind != TAB && !e.callback.is_valid()) ||
				find(e.kind, e.path, e.kind == KEY_BINDING ? String() : e.title)) {
			return false;
		}
		Node *owner = Object::cast_to<Node>(e.options.get("owner", resolve(e.callback.get_object_id())));
		const int id = ++serial;
		if (owner) {
			e.owner = owner->get_instance_id();
			Callable cleanup = callable_mp(this, &HewnEditor::owner_exiting).bind((int64_t)e.owner);
			if (!owner->is_connected("tree_exiting", cleanup)) {
				owner->connect("tree_exiting", cleanup);
			}
		}
		e.options = e.options.duplicate();
		if (e.kind == TOOL) {
			if (auto panel = Object::cast_to<Control>(e.options.get("parameters", Variant()))) {
				e.parameters = panel->get_instance_id();
			}
			e.options.erase("parameters");
		}
		entries.emplace(id, e);
		if (plugin) {
			mount(id);
		}
		return true;
	}

	void watch(PopupMenu *menu, const String &root) {
		menu->connect("about_to_popup", callable_mp(this, &HewnEditor::populate).bind(menu, root));
		menu->connect("id_pressed", callable_mp(this, &HewnEditor::invoke));
	}

	void populate(PopupMenu *menu, const String &root) {
		// Header menus persist. Remove only our own tail, including nested popups.
		for (int i = menu->get_item_count() - 1; i >= 0; --i) {
			if (menu->get_item_id(i) < 1000000) {
				continue;
			}
			PopupMenu *sub = menu->get_item_submenu_node(i);
			menu->remove_item(i);
			if (sub) {
				sub->queue_free();
			}
		}
		std::map<String, PopupMenu *> groups;
		const auto snapshot = entries;
		for (const auto &[id, e] : snapshot) {
			if (e.kind != MENU || e.path.get_slice("/", 0) != root || !matches(e, "visible")) {
				continue;
			}
			PopupMenu *at = menu;
			String path;
			PackedStringArray parts = e.path.split("/");
			for (int i = 1; i < parts.size(); ++i) {
				path += "/" + parts[i];
				auto &child = groups[path];
				if (!child) {
					child = memnew(PopupMenu);
					at->add_child(child);
					at->add_submenu_node_item(parts[i], child, 1000000);
					child->connect("id_pressed", callable_mp(this, &HewnEditor::invoke));
				}
				at = child;
			}
			at->add_item(e.title, id);
			int index = at->get_item_count() - 1;
			at->set_item_disabled(index, !matches(e, "enabled"));
			at->set_item_tooltip(index, e.options.get("tooltip", String()));
			Ref<Texture2D> icon = e.options.get("icon", Variant());
			if (icon.is_valid()) {
				at->set_item_icon(index, icon);
			}
		}
	}

public:
	Array commands(const String &mode) {
		Array result;
		const auto snapshot = entries;
		for (const auto &[id, entry] : snapshot) {
			if (entry.kind == TAB || !entry.callback.is_valid()) continue;
			if (entry.kind == MENU) {
				const String root = entry.path.get_slice("/", 0);
				bool available = mode == "edit";
				if (root == "Object") available = mode == "object";
				if (root == "Curve" || root == "Set Handle Type") available = mode == "curve";
				if (root == "UV") available = mode == "uv" || mode == "edit";
				if (root == "Add" || root == "Context") available = mode == "edit" || mode == "object";
				if (!available) continue;
			} else if (mode == "uv") {
				continue;
			}
			if (!matches(entry, "visible") || !matches(entry, "enabled") || !entries.count(id)) continue;
			const String key = "api:" + String::num_int64(entry.kind) + ":" + entry.path + ":" + entry.title;
			const String keys = entry.shortcut.is_valid() ? entry.shortcut->get_as_text() : String();
			result.push_back(Array::make(key, entry.title, entry.path, keys, callable_mp(this, &HewnEditor::invoke).bind(id)));
		}
		return result;
	}

	bool dirty = true;
	bool refresh_pending = false;

	void attach(Plugin *p) {
		if (plugin) {
			deactivate_tool();
			if (auto old = resolve(last_mesh)) {
				old->disconnect("selection_restored", callable_mp(this, &HewnEditor::restored));
			}
			last_mesh = 0;
			refresh_pending = false;
			plugin->get_undo_redo()->disconnect("history_changed", callable_mp(this, &HewnEditor::history_changed));
			cancel_action();
			const auto snapshot = entries;
			for (const auto &[id, e] : snapshot) {
				unmount(e);
			}
		}
		plugin = p;
		revisions.clear();
		dirty = true;
		if (!plugin) {
			return;
		}
		auto dock = plugin->dock;
		plugin->get_undo_redo()->connect("history_changed", callable_mp(this, &HewnEditor::history_changed));
		auto mesh = dock->mesh_menu->get_popup();
		watch(mesh, "Mesh");
		for (String name : { "Select", "Vertex", "Edge", "Face" }) {
			watch(mesh->get_node<PopupMenu>(NodePath(name)), name);
		}
		watch(dock->object_menu->get_popup(), "Object");
		const auto snapshot = entries;
		for (const auto &[id, e] : snapshot) {
			if (entries.count(id)) {
				mount(id);
			}
		}
	}

	void context(PopupMenu *menu, const String &title) {
		Callable handler = callable_mp(this, &HewnEditor::invoke);
		if (!menu->is_connected("id_pressed", handler)) {
			menu->connect("id_pressed", handler);
		}
		populate(menu, title.ends_with(" Context Menu") ? String("Context") : title);
	}

	bool register_tool(String title, Callable input, Dictionary options) {
		Control *panel = Object::cast_to<Control>(options.get("parameters", Variant()));
		if (panel && panel->get_parent()) return false;
		for (const char *name : { "enter", "exit", "draw" }) {
			if (options.has(name) && options[name].get_type() != Variant::CALLABLE) return false;
		}
		return add({ TOOL, String(), title, input, options });
	}

	void unregister_tool(String title) { remove(find(TOOL, String(), title)); }
	String get_active_tool() const { return tool_id ? entries.at(tool_id).title : String(); }
	bool active() const { return tool_id != 0; }

	void deactivate_tool() {
		if (!tool_id) return;
		const bool was_switching = switching;
		switching = true;
		Entry e = entries.at(tool_id);
		tool_id = 0;
		cancel_action();
		if (auto button = Object::cast_to<Button>(resolve(e.control))) {
			button->set_pressed_no_signal(false);
		}
		if (auto panel = Object::cast_to<Control>(resolve(e.parameters))) {
			if (panel->get_parent() == plugin->dock->toolbar) {
				plugin->dock->toolbar->remove_child(panel);
			}
		}
		Callable exit = e.options.get("exit", Callable());
		if (exit.is_valid()) exit.call();
		if (plugin) plugin->update_overlays();
		emit_signal("active_tool_changed", get_active_tool());
		switching = was_switching;
	}

	bool activate_tool(String title) {
		int id = find(TOOL, String(), title);
		if (!plugin || !id || title.is_empty() || switching || (!tool_id && !action.is_empty())) return false;
		if (id == tool_id) return true;
		Entry e = entries.at(id);
		if (!matches(e, "visible") || !matches(e, "enabled") || !e.callback.is_valid()) return false;
		switching = true;
		deactivate_tool();
		if (plugin && action.is_empty()) plugin->select_tool(Plugin::TOOLCOL_SELECT);
		switching = false;
		if (!plugin || !action.is_empty() || !entries.count(id) || plugin->modal != Plugin::MODAL_NONE) return false;
		tool_id = id;
		tool_mesh = get_active_mesh() ? get_active_mesh()->get_instance_id() : 0;
		tool_mode = get_mode();
		if (auto button = Object::cast_to<Button>(resolve(e.control))) {
			button->set_pressed_no_signal(true);
		}
		if (auto panel = Object::cast_to<Control>(resolve(e.parameters))) {
			if (!panel->get_parent()) plugin->dock->toolbar->add_child(panel);
		}
		Callable enter = e.options.get("enter", Callable());
		if (tool_id == id && enter.is_valid()) enter.call();
		if (tool_id != id) return false;
		plugin->update_overlays();
		emit_signal("active_tool_changed", title);
		return true;
	}

	bool check_tool() {
		if (!tool_id) return false;
		auto mesh = get_active_mesh();
		if (!plugin || plugin->modal != Plugin::MODAL_NONE || tool_mode != get_mode() ||
				tool_mesh != (mesh ? mesh->get_instance_id() : 0) || !entries.at(tool_id).callback.is_valid()) {
			deactivate_tool();
			return false;
		}
		return true;
	}

	bool input(Camera3D *camera, const Ref<InputEvent> &event) {
		if (!check_tool()) return false;
		Ref<InputEventKey> key = event;
		if (key.is_valid() && key->is_pressed() &&
				(key->get_keycode() == KEY_ESCAPE || key->get_physical_keycode() == KEY_ESCAPE)) {
			deactivate_tool();
			return true;
		}
		Callable handler = entries.at(tool_id).callback;
		bool handled = handler.call(camera, event);
		if (plugin) plugin->update_overlays();
		// During a preview the native tools must not edit the temporary geometry.
		return handled || (tool_id && !action.is_empty());
	}

	void draw(Camera3D *camera, Control *overlay) {
		if (!tool_id) return;
		Callable draw = entries.at(tool_id).options.get("draw", Callable());
		if (draw.is_valid()) draw.call(camera, overlay);
	}

	void redraw() {
		if (plugin) plugin->update_overlays();
	}

	bool reset_preview() {
		if (!check_tool() || action.is_empty() || preview.empty()) return false;
		const auto saved = preview;
		for (const auto &[id, state] : saved) {
			auto mesh = Object::cast_to<HewnMesh3D>(resolve(id));
			if (!mesh || !in_scene(mesh)) {
				deactivate_tool();
				return false;
			}
			mesh->set_state(state);
		}
		return true;
	}

	bool add_menu_item(String path, String title, Callable callback, Dictionary options) {
		if (path.ends_with("/") || path.contains("//")) return false;
		String root = path.get_slice("/", 0);
		for (const char *name : { "Mesh", "Select", "Vertex", "Edge", "Face", "Object", "Context",
				"Add", "UV", "Delete", "Merge", "Separate", "Normals", "Mirror", "Curve", "Set Handle Type" }) {
			if (root == name) return add({ MENU, path, title, callback, options });
		}
		return false;
	}
	void remove_menu_item(String path, String title) { remove(find(MENU, path, title)); }
	bool add_tool_button(String title, Callable callback, Dictionary options) {
		return add({ BUTTON, String(), title, callback, options });
	}
	void remove_tool_button(String title) { remove(find(BUTTON, String(), title)); }
	bool add_tab(String title, Control *control, Node *owner) {
		if (!control || control->get_parent()) {
			return false;
		}
		for (const auto &[id, e] : entries) {
			if (e.kind == TAB && e.control == control->get_instance_id()) return false;
		}
		Dictionary options;
		options["owner"] = owner;
		return add({ TAB, String(), title, Callable(), options, control->get_instance_id() });
	}
	void remove_tab(String title) { remove(find(TAB, String(), title)); }

	bool register_action(String path, String title, Callable callback, int64_t key, Dictionary options) {
		if (path.is_empty() || !add({ KEY_BINDING, path, title, callback, options })) {
			return false;
		}
		Array events;
		if (key) {
			Ref<InputEventKey> event;
			event.instantiate();
			event->set_physical_keycode(Key(key & KEY_CODE_MASK));
			event->set_alt_pressed(key & KEY_MASK_ALT);
			event->set_shift_pressed(key & KEY_MASK_SHIFT);
			event->set_ctrl_pressed(key & KEY_MASK_CTRL);
			event->set_meta_pressed(key & KEY_MASK_META);
			event->set_command_or_control_autoremap(key & KEY_MASK_CMD_OR_CTRL);
			events.push_back(event);
		}
		Ref<EditorSettings> settings = EditorInterface::get_singleton()->get_editor_settings();
		String name = "hewn/extensions/" + path;
		Ref<Shortcut> &sc = entries.at(serial).shortcut;
		if (settings->has_shortcut(name)) {
			sc = settings->get_shortcut(name);
		} else {
			sc.instantiate();
			sc->set_events(events);
			settings->add_shortcut(name, sc);
		}
		sc->set_name("Hewn: " + title);
		sc->set_meta("original", events);
		return true;
	}
	void unregister_action(String path) { remove(find(KEY_BINDING, path, String())); }

	bool shortcut(const Ref<InputEventKey> &key) {
		if (!key->is_pressed() || key->is_echo()) {
			return false;
		}
		for (const auto &[id, e] : entries) {
			if (e.shortcut.is_valid() && e.shortcut->matches_event(key)) {
				return run(id);
			}
		}
		return false;
	}

	String get_mode() const {
		if (!plugin) return "disabled";
		if (plugin->rig) return "rig";
		if (plugin->pose) return "pose";
		if (plugin->wpaint) return "weight_paint";
		if (plugin->tpaint) return "texture_paint";
		if (plugin->vpaint) return "vertex_paint";
		if (plugin->sculpt) return "sculpt";
		if (plugin->hc_edit || plugin->curve_edit) return "curve";
		return plugin->mode == Plugin::MODE_OBJECT ? "object" : "edit";
	}
	int get_selection_mode() const { return plugin ? int(plugin->mode) : 0; }
	int get_tool() const { return tool_id ? tool_id : (plugin ? plugin->active_tool() : -1); }
	HewnMesh3D *get_active_mesh() const { return plugin ? plugin->get_edited() : nullptr; }
	TypedArray<HewnMesh3D> get_selected_meshes() const {
		TypedArray<HewnMesh3D> meshes;
		if (plugin) {
			for (auto m : plugin->mode == Plugin::MODE_OBJECT ? plugin->_selected_meshes() : plugin->edited_meshes()) {
				meshes.push_back(m);
			}
		}
		return meshes;
	}
	Vector3 get_cursor_position() const { return plugin ? plugin->cursor_pos : Vector3(); }
	void set_cursor_position(Vector3 position) {
		if (plugin && position.is_finite()) {
			plugin->cursor_pos = position;
			plugin->update_overlays();
		}
	}
	double get_grid_size() const { return plugin ? plugin->dock->snap_move->get_value() : 0; }
	void set_grid_size(double size) {
		if (plugin && size > 0 && Math::is_finite(size)) {
			plugin->dock->snap_move->set_value(size);
		}
	}
	bool is_snap_enabled() const { return plugin && plugin->dock->snap_enabled->is_pressed(); }
	void set_snap_enabled(bool on) {
		if (plugin) plugin->dock->snap_enabled->set_pressed(on);
	}
	bool is_uv_locked() const { return plugin && plugin->uv_lock; }
	void set_uv_locked(bool on) {
		if (plugin) plugin->dock->_on_uv_lock(on);
	}

	bool begin_action(String name) {
		if (!plugin || switching || !action.is_empty() || name.is_empty() || plugin->modal != Plugin::MODAL_NONE) {
			return false;
		}
		action = name;
		return true;
	}
	bool in_scene(HewnMesh3D *mesh) const {
		Node *root = EditorInterface::get_singleton()->get_edited_scene_root();
		return root && (root == mesh || root->is_ancestor_of(mesh));
	}
	bool track_mesh(HewnMesh3D *mesh) {
		if (action.is_empty() || !mesh || !in_scene(mesh)) {
			return false;
		}
		uint64_t id = mesh->get_instance_id();
		if (!before.count(id)) {
			if (tool_id) {
				preview[id] = mesh->get_state();
				before[id] = HewnMesh3D::pack_state(preview.at(id));
			} else {
				before[id] = mesh->get_state_packed();
			}
		}
		return true;
	}
	void cancel_action() {
		if (action.is_empty()) return;
		preview.clear();
		auto saved = std::move(before);
		before.clear();
		action = String();
		for (const auto &[id, state] : saved) {
			if (auto mesh = Object::cast_to<HewnMesh3D>(resolve(id))) {
				mesh->set_state_packed(state);
			}
		}
		plugin->selection_changed();
	}
	bool commit_action() {
		if (action.is_empty()) return false;
		auto ur = plugin->get_undo_redo();
		std::map<uint64_t, PackedByteArray> after;
		for (const auto &[id, state] : before) {
			auto mesh = Object::cast_to<HewnMesh3D>(resolve(id));
			if (!mesh || !mesh->is_inside_tree() || !in_scene(mesh)) {
				cancel_action();
				return false;
			}
			auto packed = mesh->get_state_packed();
			if (packed != state) after[id] = packed;
		}
		preview.clear();
		String name = action;
		action = String();
		if (after.empty()) {
			before.clear();
			return false;
		}
		ur->create_action(name, UndoRedo::MERGE_DISABLE, resolve(after.begin()->first));
		for (const auto &[id, state] : after) {
			ur->add_undo_method(resolve(id), "set_state_packed", before.at(id));
			ur->add_do_method(resolve(id), "set_state_packed", state);
		}
		before.clear();
		ur->commit_action(false);
		plugin->selection_changed();
		return true;
	}

	void restored() {
		dirty = true;
		refresh_pending = true;
	}

	void history_changed() {
		if (!plugin || !has_connections("operation_finished")) return;
		auto root = EditorInterface::get_singleton()->get_edited_scene_root();
		if (!root) return;
		auto ur = plugin->get_undo_redo();
		auto history = ur->get_history_undo_redo(ur->get_object_history_id(root));
		if (history && history->has_undo()) {
			emit_signal("operation_finished", history->get_current_action_name());
		}
	}

	void process() {
		if (!plugin) return;
		if (refresh_pending) {
			refresh_pending = false;
			plugin->selection_changed();
		}
		check_tool();
		if (!entries.empty()) {
			std::vector<int> buttons, stale;
			for (const auto &[id, e] : entries) {
				if (e.kind == TAB ? !resolve(e.control) : !e.callback.is_valid()) {
					stale.push_back(id);
				} else if (e.kind == BUTTON || e.kind == TOOL) {
					buttons.push_back(id);
				}
			}
			for (int id : stale) remove(id);
			for (int id : buttons) {
				if (!entries.count(id)) continue;
				Entry e = entries.at(id);
				bool visible = matches(e, "visible");
				bool enabled = visible && matches(e, "enabled");
				if (tool_id == id && !enabled) deactivate_tool();
				if (auto b = Object::cast_to<Button>(resolve(e.control))) {
					if (e.kind == TOOL) b->set_pressed_no_signal(tool_id == id);
					b->set_visible(visible);
					b->set_disabled(!enabled);
				}
			}
		}
		if (!plugin) return;
		if (has_connections("mode_changed")) {
			String mode = get_mode() + String::num_int64(get_selection_mode());
			if (mode != last_mode) {
				last_mode = mode;
				emit_signal("mode_changed", get_mode(), get_selection_mode());
			}
		}
		if (has_connections("tool_changed") && last_tool != get_tool()) {
			last_tool = get_tool();
			emit_signal("tool_changed", last_tool);
		}
		if (has_connections("cursor_changed") && last_cursor != get_cursor_position()) {
			last_cursor = get_cursor_position();
			emit_signal("cursor_changed", last_cursor);
		}
		auto mesh = get_active_mesh();
		uint64_t active = mesh ? mesh->get_instance_id() : 0;
		if (active != last_mesh) {
			Callable refresh = callable_mp(this, &HewnEditor::restored);
			auto old = resolve(last_mesh);
			if (old && old->is_connected("selection_restored", refresh)) {
				old->disconnect("selection_restored", refresh);
			}
			if (mesh) mesh->connect("selection_restored", refresh);
			last_mesh = active;
			dirty = true;
			emit_signal("active_mesh_changed", mesh);
		}
		if (dirty) {
			dirty = false;
			emit_signal("selection_changed");
		}
		if (plugin && has_connections("mesh_changed")) {
			std::map<uint64_t, uint64_t> next;
			for (auto m : plugin->edited_meshes()) {
				next[m->get_instance_id()] = m->get_revision();
			}
			next.swap(revisions);
			const auto current = revisions;
			for (const auto &[id, rev] : current) {
				if (next.count(id) && next.at(id) != rev && resolve(id)) {
					emit_signal("mesh_changed", resolve(id));
				}
			}
		}
	}

	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("register_tool", "title", "input", "options"), &HewnEditor::register_tool, DEFVAL(Dictionary()));
		ClassDB::bind_method(D_METHOD("unregister_tool", "title"), &HewnEditor::unregister_tool);
		ClassDB::bind_method(D_METHOD("activate_tool", "title"), &HewnEditor::activate_tool);
		ClassDB::bind_method(D_METHOD("deactivate_tool"), &HewnEditor::deactivate_tool);
		ClassDB::bind_method(D_METHOD("get_active_tool"), &HewnEditor::get_active_tool);
		ClassDB::bind_method(D_METHOD("redraw"), &HewnEditor::redraw);
		ClassDB::bind_method(D_METHOD("reset_preview"), &HewnEditor::reset_preview);
		ADD_SIGNAL(MethodInfo("active_tool_changed", PropertyInfo(Variant::STRING, "title")));
		ClassDB::bind_method(D_METHOD("add_menu_item", "path", "title", "callback", "options"), &HewnEditor::add_menu_item, DEFVAL(Dictionary()));
		ClassDB::bind_method(D_METHOD("remove_menu_item", "path", "title"), &HewnEditor::remove_menu_item);
		ClassDB::bind_method(D_METHOD("add_tool_button", "title", "callback", "options"), &HewnEditor::add_tool_button, DEFVAL(Dictionary()));
		ClassDB::bind_method(D_METHOD("remove_tool_button", "title"), &HewnEditor::remove_tool_button);
		ClassDB::bind_method(D_METHOD("add_tab", "title", "control", "owner"), &HewnEditor::add_tab, DEFVAL(nullptr));
		ClassDB::bind_method(D_METHOD("remove_tab", "title"), &HewnEditor::remove_tab);
		ClassDB::bind_method(D_METHOD("register_action", "path", "title", "callback", "key", "options"), &HewnEditor::register_action, DEFVAL(0), DEFVAL(Dictionary()));
		ClassDB::bind_method(D_METHOD("unregister_action", "path"), &HewnEditor::unregister_action);
		ClassDB::bind_method(D_METHOD("get_mode"), &HewnEditor::get_mode);
		ClassDB::bind_method(D_METHOD("get_selection_mode"), &HewnEditor::get_selection_mode);
		ClassDB::bind_method(D_METHOD("get_tool"), &HewnEditor::get_tool);
		ClassDB::bind_method(D_METHOD("get_active_mesh"), &HewnEditor::get_active_mesh);
		ClassDB::bind_method(D_METHOD("get_selected_meshes"), &HewnEditor::get_selected_meshes);
		ClassDB::bind_method(D_METHOD("get_cursor_position"), &HewnEditor::get_cursor_position);
		ClassDB::bind_method(D_METHOD("set_cursor_position", "position"), &HewnEditor::set_cursor_position);
		ClassDB::bind_method(D_METHOD("get_grid_size"), &HewnEditor::get_grid_size);
		ClassDB::bind_method(D_METHOD("set_grid_size", "size"), &HewnEditor::set_grid_size);
		ClassDB::bind_method(D_METHOD("is_snap_enabled"), &HewnEditor::is_snap_enabled);
		ClassDB::bind_method(D_METHOD("set_snap_enabled", "enabled"), &HewnEditor::set_snap_enabled);
		ClassDB::bind_method(D_METHOD("is_uv_locked"), &HewnEditor::is_uv_locked);
		ClassDB::bind_method(D_METHOD("set_uv_locked", "locked"), &HewnEditor::set_uv_locked);
		ClassDB::bind_method(D_METHOD("begin_action", "name"), &HewnEditor::begin_action);
		ClassDB::bind_method(D_METHOD("track_mesh", "mesh"), &HewnEditor::track_mesh);
		ClassDB::bind_method(D_METHOD("cancel_action"), &HewnEditor::cancel_action);
		ClassDB::bind_method(D_METHOD("commit_action"), &HewnEditor::commit_action);
		ADD_SIGNAL(MethodInfo("mode_changed", PropertyInfo(Variant::STRING, "mode"), PropertyInfo(Variant::INT, "selection_mode")));
		ADD_SIGNAL(MethodInfo("selection_changed"));
		ADD_SIGNAL(MethodInfo("active_mesh_changed", PropertyInfo(Variant::OBJECT, "mesh", PROPERTY_HINT_NODE_TYPE, "HewnMesh3D")));
		ADD_SIGNAL(MethodInfo("mesh_changed", PropertyInfo(Variant::OBJECT, "mesh", PROPERTY_HINT_NODE_TYPE, "HewnMesh3D")));
		ADD_SIGNAL(MethodInfo("tool_changed", PropertyInfo(Variant::INT, "tool")));
		ADD_SIGNAL(MethodInfo("operation_finished", PropertyInfo(Variant::STRING, "name")));
		ADD_SIGNAL(MethodInfo("cursor_changed", PropertyInfo(Variant::VECTOR3, "position")));
	}
};

namespace hw_api {
static HewnEditor *api = nullptr;
void start() {
	GDREGISTER_ABSTRACT_CLASS(HewnEditor);
	api = memnew(HewnEditor);
	Engine::get_singleton()->register_singleton("HewnEditor", api);
}
void stop() {
	Engine::get_singleton()->unregister_singleton("HewnEditor");
	memdelete(api);
	api = nullptr;
}
void attach(HewnEditorPlugin *p) { api->attach(p); }
void process() { api->process(); }
Array commands(const String &mode) { return api ? api->commands(mode) : Array(); }
bool active() { return api && api->active(); }
void deactivate() { if (api) api->deactivate_tool(); }
bool input(Camera3D *camera, const Ref<InputEvent> &event) { return api && api->input(camera, event); }
void draw(Camera3D *camera, Control *overlay) { if (api) api->draw(camera, overlay); }
void selection_changed() { if (api) api->dirty = true; }
void context(PopupMenu *menu, const String &title) { api->context(menu, title); }
bool shortcut(const Ref<InputEventKey> &key) { return api->shortcut(key); }
}
} // namespace godot
