#include "hw_layers.h"
#include <godot_cpp/classes/color_picker.hpp>
#include "hw_editor.h"
#include "hw_editor_util.h"
#include "hw_picture_file.h"
#include "../hw_undo_state.h"
#include <godot_cpp/classes/atlas_texture.hpp>
#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/check_box.hpp>
#include <godot_cpp/classes/color_picker_button.hpp>
#include <godot_cpp/classes/confirmation_dialog.hpp>
#include <godot_cpp/classes/editor_file_dialog.hpp>
#include <godot_cpp/classes/editor_file_system.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_resource_picker.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/resource_saver.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/spin_box.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/tree.hpp>
#include <godot_cpp/classes/tree_item.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

using namespace godot;
using namespace hw_editor;

namespace {
enum Action { PAINT, FILL, GROUP, BLACK, WHITE, UNMASK, COPY, REMOVE, UP, DOWN, LOCK, SAVE, MERGE, PACK };
template<class C>
C *child(Node *parent, const String &name = "") {
	C *c = memnew(C);
	if (!name.is_empty()) c->set_name(name);
	parent->add_child(c);
	return c;
}
void clear_box(Node *box) {
	while (box->get_child_count()) {
		Node *c = box->get_child(0);
		box->remove_child(c);
		c->queue_free();
	}
}
Label *label(Node *p, const String &s) {
	auto *l = child<Label>(p);
	l->set_text(s);
	return l;
}
Button *button(Node *p, const String &name, const String &text, Callable fn) {
	auto *b = child<Button>(p, name);
	b->set_text(T(text));
	b->connect("pressed", fn);
	b->set_focus_mode(Control::FOCUS_NONE);
	return b;
}
CheckBox *check(Node *p, const String &text, bool on) {
	auto *b = child<CheckBox>(p);
	b->set_text(text);
	b->set_pressed(on);
	return b;
}
SpinBox *number(Node *p, double lo, double hi, double step, double value) {
	auto *n = child<SpinBox>(p);
	n->set_min(lo);
	n->set_max(hi);
	n->set_step(step);
	n->set_value(value);
	n->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	return n;
}
int depth_at(const Array &a, int i) { return Dictionary(a[i]).get("depth", 0); }
int after(const Array &a, int i) {
	const int depth = depth_at(a, i++);
	while (i < a.size() && depth_at(a, i) > depth) ++i;
	return i;
}
String title(const String &key) {
	if (key.begins_with("shader_parameter/") || key.begins_with("@custom/")) return key.get_slice("/", 1);
	if (key == "ao_texture") return T("Ambient Occlusion");
	if (key == "normal_texture") return T("Normal Map");
	if (key == "orm_texture") return "ORM";
	return T(key.trim_suffix("_texture").capitalize());
}
String feature(const String &s) {
	if (s == "normal_texture" || s == "ao_texture" || s == "heightmap_texture" || s == "emission_texture") return s.trim_suffix("_texture") + "_enabled";
	return "";
}
bool has_uniform(const Ref<ShaderMaterial> &mat, const String &key) {
	if (mat.is_null() || mat->get_shader().is_null()) return false;
	const Array uniforms = mat->get_shader()->get_shader_uniform_list();
	for (int i = 0; i < uniforms.size(); ++i) {
		const Dictionary u = uniforms[i];
		if (String(u["name"]) == key.get_file() && String(u.get("hint_string", "")) == "Texture2D") return true;
	}
	return false;
}
bool scalar(const String &s) {
	return s == "metallic_texture" || s == "roughness_texture" || s == "ao_texture" || s == "heightmap_texture";
}
Ref<Texture2D> thumb(const Dictionary &f, Vector2i size, bool mask) {
	if (f.is_empty()) return {};
	Ref<Texture2D> tex = f.get("texture", Variant());
	if (tex.is_valid() && !f.has("tiles")) return tex;
	const Dictionary blocks = f.get("tiles", Dictionary());
	Ref<Image> preview = Image::create_empty(32, 32, false, Image::FORMAT_RGBA8);
	preview->fill(f.get("color", Color()));
	if (!blocks.is_empty()) {
		const int cols = (size.x + 63) / 64;
		int last = -1;
		PackedByteArray pixels;
		for (int y = 0; y < 32; y++) {
			for (int x = 0; x < 32; x++) {
				const int u = x * size.x / 32, v = y * size.y / 32, id = (v / 64) * cols + u / 64;
				const int w = MIN(64, size.x - u / 64 * 64), h = MIN(64, size.y - v / 64 * 64);
				if (!blocks.has(id)) continue;
				if (last != id) {
					last = id;
					pixels = PackedByteArray(blocks[id]).decompress(w * h * (mask ? 1 : 4), FileAccess::COMPRESSION_ZSTD);
				}
				if (pixels.size() != w * h * (mask ? 1 : 4)) continue;
				const int i = v % 64 * w + u % 64;
				const float c = pixels[i] / 255.f;
				preview->set_pixel(x, y, mask ? Color(c,c,c) : Color(pixels[i*4]/255.f, pixels[i*4+1]/255.f, pixels[i*4+2]/255.f, pixels[i*4+3]/255.f));
			}
		}
	}
	return ImageTexture::create_from_image(preview);
}
} // namespace

void HewnLayersDock::_bind_methods() {}

void HewnLayersDock::setup(HewnEditorPlugin *p) {
	plugin = p;
	set_name("HewnLayers");
	set_title(T("Layers"));
	set_default_slot(EditorDock::DOCK_SLOT_RIGHT_UL);
	set_available_layouts(EditorDock::DOCK_LAYOUT_ALL);
	set_transient(true);
	const float es = EditorInterface::get_singleton()->get_editor_scale();
	auto *root = child<VBoxContainer>(this, "LayerRoot");
	materials = child<OptionButton>(root, "LayerMaterial");
	materials->set_fit_to_longest_item(false);
	materials->set_clip_text(true);
	materials->connect("item_selected", callable_mp(this, &HewnLayersDock::select_material));
	info = label(root, "");
	info->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	auto *empty = child<VBoxContainer>(root, "LayerStart");
	button(empty, "CreateLayers", "Create Layers", callable_mp(this, &HewnLayersDock::create_dialog));
	auto *picker = child<EditorResourcePicker>(empty, "LayerSetPicker");
	picker->set_base_type("HewnTextureSet");
	picker->connect("resource_changed", callable_mp(this, &HewnLayersDock::load_set));
	body = child<VBoxContainer>(root);
	body->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	tree = child<Tree>(body, "LayerTree");
	tree->set_custom_minimum_size(Vector2(0, 100 * es));
	tree->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	tree->set_columns(3);
	tree->set_hide_root(true);
	tree->set_column_expand(0, false);
	tree->set_column_expand(2, false);
	tree->set_column_custom_minimum_width(0, 28 * es);
	tree->set_column_custom_minimum_width(2, 42 * es);
	tree->connect("cell_selected", callable_mp(this, &HewnLayersDock::select_layer));
	tree->connect("item_edited", callable_mp(this, &HewnLayersDock::visibility));
	tree->set_drag_forwarding(callable_mp(this, &HewnLayersDock::drag), callable_mp(this, &HewnLayersDock::can_drop), callable_mp(this, &HewnLayersDock::drop));
	auto add = [&](Node *row, const String &name, const String &tip, const String &icon, int id) {
		auto *b = button(row, name, "", callable_mp(this, &HewnLayersDock::action).bind(id));
		b->set_button_icon(plugin->dock->icon(icon));
		b->set_tooltip_text(T(tip));
		b->set_flat(true);
	};
	auto *bar = child<HBoxContainer>(body);
	add(bar, "LayerPaint", "Paint Layer", "Add", PAINT);
	add(bar, "LayerFill", "Fill Layer", "tool_fill", FILL);
	add(bar, "LayerGroup", "Layer Group", "Folder", GROUP);
	add(bar, "LayerCopy", "Duplicate", "Duplicate", COPY);
	add(bar, "LayerUp", "Move Up", "MoveUp", UP);
	add(bar, "LayerDown", "Move Down", "MoveDown", DOWN);
	add(bar, "LayerMerge", "Merge Down", "automerge", MERGE);
	add(bar, "LayerDelete", "Delete", "Remove", REMOVE);
	bar = child<HBoxContainer>(body);
	button(bar, "LayerBlack", "Black Mask", callable_mp(this, &HewnLayersDock::action).bind(BLACK));
	button(bar, "LayerWhite", "White Mask", callable_mp(this, &HewnLayersDock::action).bind(WHITE));
	add(bar, "LayerUnmask", "Remove Mask", "Remove", UNMASK);
	auto *scroll = child<ScrollContainer>(body);
	scroll->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
	scroll->set_stretch_ratio(1.6f);
	params = child<VBoxContainer>(scroll);
	params->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	bar = child<HBoxContainer>(body);
	button(bar, "LayerSave", "Save Set", callable_mp(this, &HewnLayersDock::save_set));
	button(bar, "LayerExport", "Export Channel", callable_mp(this, &HewnLayersDock::action).bind(SAVE));
	add(bar, "LayerPack", "Export ORM", "Save", PACK);
	dialog = child<ConfirmationDialog>(this, "LayerDialog");
	dialog->set_title(T("Create Layers"));
	auto *v = child<VBoxContainer>(dialog);
	bar = child<HBoxContainer>(v);
	width = number(bar, 1, 8192, 1, 1024);
	width->set_name("LayerWidth");
	label(bar, String::chr(215));
	height = number(bar, 1, 8192, 1, 1024);
	height->set_name("LayerHeight");
	options = child<VBoxContainer>(v);
	bar = child<HBoxContainer>(v);
	extra = child<LineEdit>(bar, "LayerExtra");
	extra->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	extra->set_placeholder(T("Channel name"));
	button(bar, "LayerAddChannel", "Add Channel", callable_mp(this, &HewnLayersDock::add_channel));
	keep = check(v, T("Use current textures"), true);
	assign = check(v, T("Assign to material"), true);
	dialog->connect("confirmed", callable_mp(this, &HewnLayersDock::create_set));
	file_dialog = child<EditorFileDialog>(this);
	file_dialog->connect("canceled", callable_mp(this, &HewnLayersDock::cancel_save));
	file_dialog->set_file_mode(EditorFileDialog::FILE_MODE_SAVE_FILE);
	file_dialog->set_access(EditorFileDialog::ACCESS_RESOURCES);
	file_dialog->connect("file_selected", callable_mp(this, &HewnLayersDock::export_channel));
}

void HewnLayersDock::leave() {
	close();
	active.unref();
	material.unref();
	current_mesh = 0;
	pending.unref();
	clear_box(params);
	tree->clear();
}

void HewnLayersDock::select_material(int index) {
	surface = materials->get_item_id(index);
	material.unref();
	plugin->tp_settings_changed();
}

void HewnLayersDock::set_channel(const String &key) {
	OptionButton *into = plugin->dock->tp_into;
	for (int i = 0; i < into->get_item_count(); ++i) {
		if (String(into->get_item_metadata(i)) == key) {
			into->select(i);
			return;
		}
	}
}

void HewnLayersDock::sync() {
	MeshInstance3D *mi = plugin->tp_mesh();
	if (!mi || mi->get_mesh().is_null()) return;
	const int count = mi->get_mesh()->get_surface_count();
	if (!count) return;
	const bool fresh = current_mesh != mi->get_instance_id();
	current_mesh = mi->get_instance_id();
	if (fresh || surface >= count) surface = 0;
	String key = plugin->dock->_tp_property();
	Ref<Material> next = mi->get_active_material(surface);
	const bool switched = fresh || next != material;
	if (!switched && slot == key && (!active.is_valid() || revision == active->version) && materials->get_item_count() == count) return;
	material = next;
	materials->clear();
	for (int i = 0; i < count; ++i) {
		Ref<Material> mat = mi->get_active_material(i);
		String name = mat.is_valid() ? mat->get_name() : String();
		if (name.is_empty() && mat.is_valid()) name = mat->get_path().get_file();
		if (name.is_empty()) name = T("Material");
		materials->add_item(itos(i + 1) + "  " + name, i);
	}
	materials->select(surface);
	auto *into = plugin->dock->tp_into;
	Ref<HewnTextureSet> found;
	String first;
	bool matched = false;
	for (int i = into->get_item_count() - 1; i >= 0; --i) {
		const String prop = into->get_item_metadata(i);
		if (prop.begins_with("@custom/")) {
			into->remove_item(i);
			continue;
		}
		if (material.is_null() || prop.begins_with("shader_parameter/") != material->is_class("ShaderMaterial")) continue;
		Ref<HewnLayeredTexture> tex = material->get(prop);
		if (!matched && tex.is_valid() && tex->get_texture_set().is_valid()) {
			found = tex->get_texture_set();
			first = prop;
			matched = prop == key;
		}
	}
	if (found.is_valid()) {
		const auto channels = found->channels();
		for (int i = 0; i < channels.size(); ++i) {
			if (!channels[i].begins_with("@custom/")) continue;
			into->add_item(title(channels[i]));
			into->set_item_metadata(into->get_item_count()-1, channels[i]);
		}
		if (!channels.has(key)) key = first;
		set_channel(key);
	} else if (key.begins_with("@custom/")) {
		into->select(0);
		key = plugin->dock->_tp_property();
	}
	if (active != found) {
		selected = 0;
		mask = false;
	}
	active = found;
	slot = key;
	revision = active.is_valid() ? active->version : 0;
	body->set_visible(active.is_valid());
	get_node<Control>("LayerRoot/LayerStart")->set_visible(active.is_null());
	info->set_text(active.is_valid() ? title(slot) : T("Paint directly or create layers for this material"));
	if (active.is_valid()) rebuild();
	else { tree->clear(); clear_box(params); }
}

void HewnLayersDock::create_dialog() {
	clear_box(options);
	props.clear();
	choices.clear();
	extra->clear();
	width->set_value(plugin->dock->tp_width->get_value());
	height->set_value(plugin->dock->tp_height->get_value());
	const bool shader = Ref<ShaderMaterial>(material).is_valid();
	const bool orm = material.is_valid() && material->is_class("ORMMaterial3D");
	auto *into = plugin->dock->tp_into;
	for (int i = 0; i < into->get_item_count(); ++i) {
		const String key = into->get_item_metadata(i);
		if (shader != key.begins_with("shader_parameter/")) continue;
		if (shader && !has_uniform(material, key)) continue;
		if (!shader && key != "albedo_texture" && key != "normal_texture" && key != "emission_texture" &&
				key != "heightmap_texture" && !(orm ? key == "orm_texture" : scalar(key))) continue;
		const Ref<Texture2D> tex = material.is_valid() ? Ref<Texture2D>(material->get(key)) : Ref<Texture2D>();
		auto *cb = check(options, title(key), key == slot || key == "albedo_texture" || tex.is_valid());
		cb->set_name("Channel" + itos(props.size()));
		choices.push_back(cb);
		props.append(key);
	}
	dialog->popup_centered();
}

void HewnLayersDock::add_channel() {
	const String name = extra->get_text().strip_edges();
	if (name.is_empty() || name.contains("/") || props.has("@custom/" + name)) return;
	props.append("@custom/" + name);
	choices.push_back(check(options, name, true));
	extra->clear();
	dialog->reset_size();
}

void HewnLayersDock::create_set() {
	if (!plugin->tp_mesh()) return;
	PackedStringArray channels;
	for (int i = 0; i < props.size(); ++i) {
		if (choices[i]->is_pressed()) channels.append(props[i]);
	}
	if (channels.is_empty()) {
		info->set_text(T("Select at least one channel"));
		return;
	}
	plugin->tp_save_all();
	Dictionary base = HewnTextureSet::make_layer(T("Base Layer"), "fill", channels);
	const Ref<BaseMaterial3D> bm = material;
	for (int i = 0; i < channels.size(); ++i) {
		const String key = channels[i];
		if (!keep->is_pressed() || material.is_null() || key.begins_with("@custom/")) continue;
		Dictionary f = base[key];
		Ref<Texture2D> source = material->get(key);
		if (source.is_valid() && material != HewnMesh3D::get_default_material()) {
			if (Ref<ViewportTexture>(source).is_valid() || Ref<HewnLayeredTexture>(source).is_valid()) {
				info->set_text(T("Choose a static texture"));
				return;
			}
			f["texture"] = source;
		} else if (bm.is_valid()) {
			if (key == "albedo_texture") f["color"] = bm->get_albedo();
			if (key == "emission_texture") f["color"] = bm->get_emission();
			if (key == "metallic_texture" || key == "roughness_texture") {
				const float c = key == "metallic_texture" ? bm->get_metallic() : bm->get_roughness();
				f["color"] = Color(c,c,c);
			}
		}
	}
	Dictionary data;
	data["size"] = Vector2i(width->get_value(), height->get_value());
	data["channels"] = channels;
	Array stack;
	stack.append(HewnTextureSet::make_layer(T("Paint Layer"), "paint", channels));
	stack.append(base);
	data["layers"] = stack;
	Ref<HewnTextureSet> created;
	created.instantiate();
	created->set_data(data);
	if (assign->is_pressed()) apply_set(created);
	else {
		pending = created;
		save_set();
	}
}

void HewnLayersDock::load_set(const Ref<Resource> &resource) {
	Ref<HewnTextureSet> value = resource;
	if (value.is_valid() && !value->channels().is_empty()) apply_set(value);
}

void HewnLayersDock::apply_set(const Ref<HewnTextureSet> &value) {
	MeshInstance3D *mi = plugin->tp_mesh();
	if (!mi || mi->get_mesh().is_null() || surface >= mi->get_mesh()->get_surface_count() || mi->get_active_material(surface) != material) return;
	Ref<Material> copy;
	if (material.is_null() || material == HewnMesh3D::get_default_material()) {
		Ref<StandardMaterial3D> bm;
		bm.instantiate();
		copy = bm;
	} else copy = material->duplicate();
	if (copy.is_null()) return;
	const auto channels = value->channels();
	String first;
	for (int i = 0; i < channels.size(); ++i) {
		const String key = channels[i];
		if (key.begins_with("@custom/")) continue;
		bool valid = false;
		for (int k = 0; k < plugin->dock->tp_into->get_item_count(); ++k) {
			if (String(plugin->dock->tp_into->get_item_metadata(k)) == key) valid = true;
		}
		if (!valid || copy->is_class("ShaderMaterial") != key.begins_with("shader_parameter/") ||
				(key.begins_with("shader_parameter/") && !has_uniform(copy, key)) ||
				(key == "orm_texture" && !copy->is_class("ORMMaterial3D")) ||
				(copy->is_class("ORMMaterial3D") && scalar(key) && key != "heightmap_texture")) {
			info->set_text(T("Incompatible texture channels"));
			return;
		}
		if (first.is_empty()) first = key;
		Ref<HewnLayeredTexture> output;
		output.instantiate();
		output->set_channel(key);
		output->set_texture_set(value);
		copy->set(key, output);
		const String flag = feature(key);
		if (!flag.is_empty()) copy->set(flag, true);
		if (key == "metallic_texture") copy->set("metallic", 1.f);
		if (key == "roughness_texture") copy->set("roughness", 1.f);
		if (key == "albedo_texture") copy->set("albedo_color", Color(1,1,1));
	}
	if (first.is_empty()) {
		info->set_text(T("Select at least one material channel"));
		return;
	}
	auto *hn = Object::cast_to<HewnMesh3D>(mi);
	auto *ur = plugin->get_undo_redo();
	PackedInt32Array faces;
	const bool override_mat = material.is_valid() && mi->get_material_override() == material;
	if (hn && !override_mat) {
		for (int i = 0; i < hn->get_face_count(); ++i) {
			if (hn->get_material_for_slot(hn->get_face_material(i)) == material) faces.push_back(i);
		}
		if (faces.is_empty()) {
			info->set_text(T("Choose a material on editable faces"));
			return;
		}
	}
	ur->create_action("Create Texture Layers", UndoRedo::MERGE_DISABLE, mi);
	if (hn && !override_mat) {
		const Dictionary before = hn->get_state();
		hn->apply_material(copy, faces);
		const Dictionary applied = hn->get_state();
		hn->set_state(before);
		hw_undo_state(ur, true, hn, applied);
		hw_undo_state(ur, false, hn, before);
	} else {
		const String key = override_mat ? String("material_override") : "surface_material_override/" + itos(surface);
		Ref<Material> old = override_mat ? material : mi->get_surface_override_material(surface);
		ur->add_do_property(mi, key, copy);
		ur->add_undo_property(mi, key, old);
	}
	ur->commit_action();
	for (int i = 0; i < mi->get_mesh()->get_surface_count(); ++i) {
		if (mi->get_active_material(i) == copy) { surface = i; break; }
	}
	set_channel(channels.has(slot) ? slot : first);
	plugin->tp_settings_changed();
}

void HewnLayersDock::history(const Dictionary &next, const String &name) {
	if (active.is_null() || !plugin->tp_mesh()) return;
	auto *ur = plugin->get_undo_redo();
	ur->create_action(name, UndoRedo::MERGE_DISABLE, plugin->tp_mesh());
	ur->add_do_property(active.ptr(), "data", next);
	ur->add_undo_property(active.ptr(), "data", active->get_data());
	ur->commit_action();
	plugin->update_overlays();
}

bool HewnLayersDock::matches(int s) const {
	auto *mi = plugin->tp_mesh();
	return mi && mi->get_active_material(s) == material;
}

String HewnLayersDock::paint_channel() const {
	return mask ? String("@mask") : slot;
}

bool HewnLayersDock::writable() const {
	if (active.is_null() || selected < 0 || selected >= active->layers().size()) return false;
	const Array rows = active->layers();
	const Dictionary row = rows[selected];
	if (!row.has(paint_channel()) || (bool)row.get("locked", false)) return false;
	int depth = depth_at(rows, selected);
	for (int i = selected - 1; i >= 0 && depth; --i) {
		if (depth_at(rows, i) < depth) {
			depth = depth_at(rows, i);
			if ((bool)Dictionary(rows[i]).get("locked", false)) return false;
		}
	}
	return mask || (String(row["kind"]) == "paint" && (bool)Dictionary(row[slot]).get("enabled", true));
}

bool HewnLayersDock::load(HwPaintTexture &paint) {
	if (active.is_null() || active->layers().is_empty()) return false;
	const Vector2i size = active->size();
	paint.w = size.x;
	paint.h = size.y;
	Ref<Image> src = writable() ? active->render(paint_channel(), selected) : active->render(slot);
	if (src.is_null()) return false;
	const PackedByteArray bytes = src->get_data();
	paint.px.assign(bytes.ptr(), bytes.ptr() + bytes.size());
	paint.orig = paint.px;
	paint.detail = !mask;
	paint.unsaved = paint.dirty = false;
	if (slot.begins_with("@custom/") || mask) {
		paint.texture = ImageTexture::create_from_image(mask ? src : active->render(slot));
	} else {
		paint.texture = material->get(slot);
	}
	return true;
}

void HewnLayersDock::update_paint(HwPaintTexture &paint, bool commit) {
	paint.unsaved = paint.dirty = false;
	if (!writable() || active->version != revision) return;
	PackedInt32Array tiles;
	for (const auto &it : plugin->tp_stroke) tiles.append(it.second.tile);
	if (!commit) {
		active->preview(selected, paint_channel(), &paint, tiles);
		Ref<ImageTexture> preview = paint.texture;
		if (preview.is_valid()) {
			if (mask) {
				PackedByteArray pixels;
				pixels.resize(paint.px.size());
				memcpy(pixels.ptrw(), paint.px.data(), paint.px.size());
				preview->update(Image::create_from_data(paint.w, paint.h, false, Image::FORMAT_RGBA8, pixels));
			} else preview->update(active->render(slot));
		}
		return;
	}
	Dictionary data = active->get_data().duplicate(true);
	Array rows = data["layers"];
	Dictionary row = rows[selected];
	const String key = paint_channel();
	row[key] = HewnTextureSet::store_tiles(row[key], paint, tiles, mask);
	active->live_tiles = tiles;
	active->live_channel = key;
	history(data, mask ? "Paint Layer Mask" : "Paint Texture Layer");
	active->live_tiles.clear();
	if (!mask && !key.begins_with("@custom/") && plugin->tp_mesh()) {
		revision = active->version;
		plugin->tp_surf_key = plugin->_tp_target_key(plugin->tp_mesh());
		if (tree->get_selected()) tree->get_selected()->set_icon(1, thumb(row[key], active->size(), false));
	}
}

void HewnLayersDock::rebuild() {
	updating = true;
	tree->clear();
	TreeItem *parents[17] = { tree->create_item() };
	const Array rows = active->layers();
	selected = CLAMP(selected, 0, MAX(0, (int)rows.size() - 1));
	for (int i = 0; i < rows.size(); ++i) {
		const Dictionary row = rows[i];
		const int d = CLAMP(depth_at(rows, i), 0, 15);
		TreeItem *item = tree->create_item(parents[d]);
		parents[d+1] = item;
		item->set_metadata(0, i);
		item->set_cell_mode(0, TreeItem::CELL_MODE_CHECK);
		item->set_selectable(0, false);
		item->set_editable(0, true);
		item->set_checked(0, row.get("visible", true));
		item->set_text(1, row.get("name", ""));
		if (String(row["kind"]) != "group" && row.has(slot)) item->set_icon(1, thumb(row[slot], active->size(), false));
		else item->set_icon(1, tree->get_theme_icon("Folder", "EditorIcons"));
		if (row.has("@mask")) item->set_icon(2, thumb(row["@mask"], active->size(), true));
		else item->set_selectable(2, false);
		for (int j : {1,2}) item->set_icon_max_width(j, 32 * EditorInterface::get_singleton()->get_editor_scale());
		if (selected == i) {
			mask = mask && row.has("@mask");
			item->select(mask ? 2 : 1);
		}
	}
	properties();
	updating = false;
}

void HewnLayersDock::select_layer() {
	if (updating || !tree->get_selected() || active.is_null()) return;
	selected = tree->get_selected()->get_metadata(0);
	mask = tree->get_selected_column() == 2;
	properties();
	plugin->tp_settings_changed();
}

void HewnLayersDock::visibility() {
	TreeItem *item = tree->get_edited();
	if (updating || !item || active.is_null()) return;
	Dictionary data = active->get_data().duplicate(true);
	Array rows = data["layers"];
	const int i = item->get_metadata(0);
	if (i < 0 || i >= rows.size()) return;
	Dictionary row = rows[i];
	row["visible"] = item->is_checked(0);
	history(data, "Toggle Layer Visibility");
}

void HewnLayersDock::properties() {
	updating = true;
	clear_box(params);
	updating = false;
	if (active.is_null() || selected >= active->layers().size()) return;
	const Dictionary row = active->layers()[selected];
	const bool locked = row.get("locked", false);
	auto *bar = child<HBoxContainer>(params);
	auto *name = child<LineEdit>(bar, "LayerName");
	name->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	name->set_text(row.get("name", ""));
	name->set_editable(!locked);
	name->connect("text_submitted", callable_mp(this, &HewnLayersDock::rename).unbind(1));
	name->connect("focus_exited", callable_mp(this, &HewnLayersDock::rename));
	button(bar, "LayerLock", locked ? "Unlock" : "Lock", callable_mp(this, &HewnLayersDock::action).bind(LOCK));
	if (locked) return;
	auto controls = [&](Dictionary values, String channel) {
		auto *line = child<HBoxContainer>(params);
		auto *mode = child<OptionButton>(line);
		if (!channel.is_empty()) mode->add_item(T("Inherit"));
		for (String s : {"Mix","Add","Multiply","Screen","Subtract"}) mode->add_item(T(s));
		mode->select(channel.is_empty() ? int(values.get("blend", 0)) : int(values.get("blend", -1)) + 1);
		mode->connect("item_selected", callable_mp(this, &HewnLayersDock::edit_value).bind(String("blend"), channel));
		auto *opacity = number(line, 0, 100, 1, double(values.get("opacity", 1.0))*100);
		opacity->set_suffix("%");
		opacity->set_tooltip_text(T("Opacity"));
		opacity->connect("value_changed", callable_mp(this, &HewnLayersDock::edit_value).bind(String("opacity"), channel));
	};
	controls(row, "");
	const String key = paint_channel();
	const String kind = row["kind"];
	if (!row.has(key) || (!mask && kind == "group")) return;
	const Dictionary f = row[key];
	if (mask) label(params, T("Mask"));
	else {
		auto *cb = check(params, title(slot), f.get("enabled", true));
		cb->connect("toggled", callable_mp(this, &HewnLayersDock::toggle_channel).bind(key));
		if (!cb->is_pressed()) return;
		controls(f, key);
	}
	if (!mask && kind != "fill") return;
	auto *picker = child<EditorResourcePicker>(params, "LayerSource");
	picker->set_base_type("Texture2D");
	picker->set_edited_resource(f.get("texture", Variant()));
	picker->connect("resource_changed", callable_mp(this, &HewnLayersDock::choose_source).bind(key));
	if (picker->get_edited_resource().is_valid()) {
		for (String prop : {"scale","offset"}) {
			bar = child<HBoxContainer>(params);
			label(bar, T(prop.capitalize()));
			const Vector2 v = row.get(prop, prop == "scale" ? Vector2(1,1) : Vector2());
			for (int i : {0,1}) number(bar,-100,100,0.01,v[i])->connect("value_changed", callable_mp(this, &HewnLayersDock::adjust_uv).bind(prop,i));
		}
		bar = child<HBoxContainer>(params);
		label(bar, T("Rotation"));
		number(bar,-360,360,1,row.get("rotation",0))->connect("value_changed", callable_mp(this, &HewnLayersDock::edit_value).bind(String("rotation"),String()));
	} else if (!mask) {
		const Color c = f.get("color", Color());
		if (scalar(key)) {
			auto *n = number(params,0,1,0.001,c.r);
			n->set_name("LayerScalar");
			n->connect("value_changed", callable_mp(this, &HewnLayersDock::edit_value).bind(String("scalar"),key));
		} else {
			auto *color = child<ColorPickerButton>(params, "LayerColor");
			color->set_pick_color(c);
			color->get_picker()->set_deferred_mode(true);
			color->connect("color_changed", callable_mp(this, &HewnLayersDock::edit_value).bind(String("color"),key));
		}
	}
}

void HewnLayersDock::rename() {
	if (updating || active.is_null() || selected >= active->layers().size()) return;
	auto *name = Object::cast_to<LineEdit>(params->find_child("LayerName",true,false));
	if (!name) return;
	String value = name->get_text().strip_edges();
	if (!value.is_empty() && value != String(Dictionary(active->layers()[selected])["name"])) edit_value(value,"name","");
}

void HewnLayersDock::edit_value(const Variant &value, String field, String channel) {
	if (updating || active.is_null() || selected >= active->layers().size()) return;
	Dictionary data = active->get_data().duplicate(true);
	Dictionary row = Array(data["layers"])[selected];
	if (bool(row.get("locked",false))) return;
	Dictionary target = channel.is_empty() ? row : Dictionary(row[channel]);
	if (field == "opacity") target[field] = double(value)/100.;
	else if (field == "scalar") target["color"] = Color(float(value),float(value),float(value));
	else if (field == "blend" && !channel.is_empty()) {
		if (int(value) == 0) target.erase(field);
		else target[field] = int(value)-1;
	} else if (field == "texture") {
		target.erase("tiles");
		target[field] = value;
	} else target[field] = value;
	history(data, "Edit Texture Layer");
	if (field != "texture" && field != "enabled" && field != "name") {
		// Keep the live spin box or color picker while it is being dragged.
		revision = active->version;
		if (tree->get_selected() && field == "color") tree->get_selected()->set_icon(1, thumb(target, active->size(), false));
	}
}

void HewnLayersDock::adjust_uv(double value, String key, int index) {
	if (active.is_null() || selected >= active->layers().size()) return;
	Vector2 v = Dictionary(active->layers()[selected]).get(key, key == "scale" ? Vector2(1,1) : Vector2());
	v[index] = value;
	edit_value(v, key, "");
}

void HewnLayersDock::toggle_channel(bool on, String key) {
	edit_value(on, "enabled", key);
}

void HewnLayersDock::choose_source(const Ref<Resource> &resource, String channel) {
	Ref<Texture2D> tex = resource;
	for (int i = 0; tex.is_valid(); ++i) {
		Ref<AtlasTexture> atlas = tex;
		if (atlas.is_valid() && i < 16) { tex = atlas->get_atlas(); continue; }
		if (atlas.is_valid() || Ref<ViewportTexture>(tex).is_valid() || Ref<HewnLayeredTexture>(tex).is_valid() || tex->get_image().is_null()) {
			info->set_text(T("Choose a static texture"));
			revision = 0;
			callable_mp(this, &HewnLayersDock::sync).call_deferred();
			return;
		}
		break;
	}
	edit_value(resource, "texture", channel);
}

namespace {
bool move_rows(Array rows, int from, int to, int depth) {
	const int end = after(rows, from), delta = depth - depth_at(rows,from);
	if (to > from && to < end) return false;
	if ((to == from || to == end) && !delta) return false;
	Array block = rows.slice(from,end);
	for (int i = 0; i < block.size(); ++i) {
		const int d = depth_at(block,i) + delta;
		if (d < 0 || d > 15) return false;
		Dictionary item = block[i];
		item["depth"] = d;
	}
	if (to >= end) to -= block.size();
	for (int i = from; i < end; i++) rows.remove_at(from);
	for (int i = 0; i < block.size(); i++) rows.insert(to+i,block[i]);
	return true;
}
}

void HewnLayersDock::action(int id) {
	if (active.is_null() || selected >= active->layers().size()) return;
	if (id == SAVE || id == PACK) {
		save_kind = id == PACK ? "orm" : slot;
		PackedStringArray filters;
		filters.append("*.webp ; WebP");
		filters.append("*.png ; PNG");
		file_dialog->set_filters(filters);
		file_dialog->set_current_file(save_kind.get_file().validate_filename()+".webp");
		file_dialog->popup_centered_ratio();
		return;
	}
	Dictionary data = active->get_data().duplicate(true);
	Array rows = data["layers"];
	Dictionary row = rows[selected];
	const int end = after(rows,selected);
	const int d = depth_at(rows,selected);
	const bool group = String(row["kind"]) == "group";
	const auto keys = active->channels();
	if (bool(row.get("locked",false)) && id != LOCK && id != COPY && id != PAINT && id != FILL && id != GROUP) return;
	switch (id) {
		case PAINT: case FILL: case GROUP: {
			const bool inside = group && d < 15 && !bool(row.get("locked",false));
			Dictionary r = HewnTextureSet::make_layer(T(id == GROUP ? "Layer Group" : id == FILL ? "Fill Layer" : "Paint Layer"),
					id == GROUP ? "group" : id == FILL ? "fill" : "paint", keys);
			r["depth"] = d + int(inside);
			if (inside) selected++;
			rows.insert(selected,r);
			mask = false;
		} break;
		case COPY: {
			Array copy = rows.slice(selected,end,1,true);
			for (int i = 0; i < copy.size(); i++) rows.insert(selected+i,copy[i]);
		} break;
		case REMOVE:
			if (end - selected == rows.size()) return;
			for (int i = selected; i < end; i++) rows.remove_at(selected);
			selected = MIN(selected, int(rows.size())-1);
			mask = false;
			break;
		case BLACK: case WHITE: {
			Dictionary field;
			const float c = id == WHITE ? 1.f : 0.f;
			field["color"] = Color(c,c,c);
			row["@mask"] = field;
			mask = true;
		} break;
		case UNMASK:
			if (!row.has("@mask")) return;
			row.erase("@mask");
			mask = false;
			break;
		case LOCK: row["locked"] = !bool(row.get("locked",false)); break;
		case UP: {
			int to = selected-1;
			while (to >= 0 && depth_at(rows,to) > d) --to;
			if (to < 0 || depth_at(rows,to) != d || !move_rows(rows,selected,to,d)) return;
			selected = to;
		} break;
		case DOWN: {
			if (end >= rows.size() || depth_at(rows,end) != d) return;
			const int to = after(rows,end);
			if (!move_rows(rows,selected,to,d)) return;
			selected += to-end;
		} break;
		case MERGE: {
			if (group || end >= rows.size() || depth_at(rows,end) != d) return;
			Dictionary below = rows[end];
			if (String(below["kind"]) == "group" || bool(below.get("locked",false))) return;
			for (Dictionary r : {row,below}) {
				bool mix = bool(r.get("visible",true)) && !int(r.get("blend",0));
				for (int k = 0; k < keys.size(); ++k) if (int(Dictionary(r[keys[k]]).get("blend",0))) mix = false;
				if (!mix) {
					info->set_text(T("Only visible layers in Mix mode can be merged"));
					return;
				}
			}
			Ref<HewnTextureSet> pair;
			pair.instantiate();
			Dictionary part = data.duplicate(false);
			row["depth"] = below["depth"] = 0;
			part["layers"] = rows.slice(selected,end+1);
			pair->set_data(part);
			Dictionary merged = HewnTextureSet::make_layer(below["name"],"paint",keys);
			merged["depth"] = d;
			HwPaintTexture buf;
			buf.w = active->size().x;
			buf.h = active->size().y;
			PackedInt32Array ids;
			for (int i = 0; i < ((buf.w+63)/64)*((buf.h+63)/64); i++) ids.append(i);
			for (int k = 0; k < keys.size(); ++k) {
				const String key = keys[k];
				PackedByteArray pixels = pair->render(key, -2)->get_data();
				buf.px.assign(pixels.ptr(),pixels.ptr()+pixels.size());
				merged[key] = HewnTextureSet::store_tiles(merged[key],buf,ids,false);
			}
			rows.remove_at(end);
			rows[selected] = merged;
			mask = false;
		} break;
		default: return;
	}
	history(data, "Edit Texture Layers");
}

Variant HewnLayersDock::drag(Vector2 pos) {
	TreeItem *item = tree->get_item_at_position(pos);
	if (!item || active.is_null()) return Variant();
	tree->set_drop_mode_flags(Tree::DROP_MODE_ON_ITEM | Tree::DROP_MODE_INBETWEEN);
	Dictionary payload;
	payload["tree"] = tree->get_instance_id();
	payload["index"] = item->get_metadata(0);
	return payload;
}

bool HewnLayersDock::can_drop(Vector2 pos, Variant payload) {
	TreeItem *item = tree->get_item_at_position(pos);
	if (!item || active.is_null() || payload.get_type() != Variant::DICTIONARY) return false;
	const Dictionary data = payload;
	if (uint64_t(data.get("tree",0)) != tree->get_instance_id()) return false;
	const Array rows = active->layers();
	const int to = item->get_metadata(0), from = data.get("index",-1);
	if (from < 0 || from >= rows.size() || to >= rows.size() || (to >= from && to < after(rows,from))) return false;
	if (bool(Dictionary(rows[from]).get("locked",false))) return false;
	return tree->get_drop_section_at_position(pos) != 0 ||
			(String(Dictionary(rows[to])["kind"]) == "group" && !bool(Dictionary(rows[to]).get("locked",false)));
}

void HewnLayersDock::drop(Vector2 pos, Variant payload) {
	if (!can_drop(pos,payload)) return;
	Dictionary data = active->get_data().duplicate(true);
	Array rows = data["layers"];
	const int from = Dictionary(payload)["index"], index = tree->get_item_at_position(pos)->get_metadata(0);
	const int section = tree->get_drop_section_at_position(pos);
	const int to = section > 0 ? after(rows,index) : index + int(!section);
	const int count = after(rows,from)-from;
	if (!move_rows(rows,from,to,depth_at(rows,index)+int(!section))) return;
	selected = to > from ? to-count : to;
	mask = false;
	history(data,"Move Texture Layer");
}

void HewnLayersDock::cancel_save() { pending.unref(); }

void HewnLayersDock::save_set() {
	if (pending.is_null()) pending = active;
	if (pending.is_null()) return;
	save_kind = "set";
	PackedStringArray filters;
	filters.append("*.res ; Resource");
	file_dialog->set_filters(filters);
	file_dialog->set_current_file("layers.res");
	file_dialog->popup_centered_ratio();
}

void HewnLayersDock::export_channel(const String &path) {
	bool ok = false;
	if (save_kind == "set" && pending.is_valid()) {
		ok = ResourceSaver::get_singleton()->save(pending,path,ResourceSaver::FLAG_COMPRESS) == OK;
		pending.unref();
	} else if (active.is_valid() && save_kind != "set") {
		Ref<Image> img;
		if (save_kind == "orm") {
			const Vector2i s = active->size();
			PackedByteArray rgba;
			rgba.resize(s.x*s.y*4);
			rgba.fill(255);
			uint8_t *out = rgba.ptrw();
			int c = 0;
			for (String key : {"ao_texture","roughness_texture","metallic_texture"}) {
				PackedByteArray pixels;
				if (active->channels().has(key)) pixels = active->render(key)->get_data();
				for (int i = 0; i < s.x*s.y; ++i) out[i*4+c] = pixels.is_empty() ? (c == 2 ? 0 : 255) : pixels[i*4];
				++c;
			}
			img = Image::create_from_data(s.x,s.y,false,Image::FORMAT_RGBA8,rgba);
		} else img = active->render(save_kind);
		ok = hw_editor::save_picture(img,path);
	}
	if (ok) EditorInterface::get_singleton()->get_resource_filesystem()->update_file(path);
	else info->set_text(T("Could not save texture"));
}
