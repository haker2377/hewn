// Color swatches shared by vertex and texture painting.
#include "hw_editor.h"
#include "hw_editor_util.h"

#include <godot_cpp/classes/color_picker_button.hpp>
#include <godot_cpp/classes/config_file.hpp>
#include <godot_cpp/classes/editor_file_dialog.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_toaster.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/grid_container.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>

using namespace godot;
using namespace hw_editor;

namespace {
const char *cache_path = "res://.godot/hewn_palettes.cfg";

bool testing() {
	return !OS::get_singleton()->get_environment("HW_SELFTEST").is_empty();
}

void warn_palette(const String &p_text) {
	if (EditorToaster *t = EditorInterface::get_singleton()->get_editor_toaster()) {
		t->push_toast(p_text, EditorToaster::SEVERITY_WARNING);
	}
}
} // namespace

void HewnDock::palette_button(Container *p_row, const String &p_name) {
	if (!palette_popup) {
		palette_popup = memnew(PopupPanel);
		palette_popup->set_name("PaintPalette");
		add_child(palette_popup);
		VBoxContainer *box = memnew(VBoxContainer);
		palette_popup->add_child(box);
		HBoxContainer *bar = memnew(HBoxContainer);
		box->add_child(bar);
		palette_list = memnew(OptionButton);
		palette_list->set_fit_to_longest_item(false);
		palette_list->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		palette_list->connect("item_selected", callable_mp(this, &HewnDock::_palette_select));
		bar->add_child(palette_list);
		auto action = [&](const String &p_text, int p_id) {
			Button *b = memnew(Button);
			b->set_text(p_text);
			b->set_name("PaletteAction" + itos(p_id));
			b->connect("pressed", callable_mp(this, &HewnDock::_palette_action).bind(p_id));
			bar->add_child(b);
		};
		action(T("New"), 0);
		action(T("Add Color"), 1);
		palette_name = memnew(LineEdit);
		palette_name->set_placeholder(T("Palette name"));
		palette_name->connect("text_changed", callable_mp(this, &HewnDock::_palette_rename));
		box->add_child(palette_name);
		ScrollContainer *scroll = memnew(ScrollContainer);
		scroll->set_custom_minimum_size(Vector2(312, 156) * EditorInterface::get_singleton()->get_editor_scale());
		box->add_child(scroll);
		palette_grid = memnew(GridContainer);
		palette_grid->set_columns(10);
		palette_grid->add_theme_constant_override("h_separation", 0);
		palette_grid->add_theme_constant_override("v_separation", 0);
		scroll->add_child(palette_grid);
		bar = memnew(HBoxContainer);
		box->add_child(bar);
		action(T("Import GPL"), 2);
		action(T("Export GPL"), 3);
		action(T("Delete Palette"), 4);
		palette_file = memnew(EditorFileDialog);
		palette_file->set_name("PaletteFile");
		palette_file->set_access(EditorFileDialog::ACCESS_FILESYSTEM);
		palette_file->add_filter("*.gpl", "GPL");
		palette_file->connect("file_selected", callable_mp(this, &HewnDock::_palette_path));
		add_child(palette_file);
		Ref<ConfigFile> cfg;
		cfg.instantiate();
		if (!testing() && cfg->load(cache_path) == OK) {
			for (const String &section : cfg->get_sections()) {
				PaintPalette p;
				p.name = cfg->get_value(section, "name", T("Palette"));
				p.colors = cfg->get_value(section, "colors", PackedColorArray());
				p.labels = cfg->get_value(section, "labels", PackedStringArray());
				p.labels.resize(p.colors.size());
				palettes.push_back(p);
				if ((bool)cfg->get_value(section, "current", false)) {
					palette_index = (int)palettes.size() - 1;
				}
			}
		}
		if (palettes.empty()) {
			palettes.push_back({ T("Palette"), {}, {} });
		}
		_palette_select(palette_index);
	}
	Button *button = memnew(Button);
	button->set_name(p_name);
	button->set_flat(true);
	button->set_text(T("Palette") + " " + String::chr(0x25BE));
	button->connect("pressed", callable_mp(this, &HewnDock::_popup_under).bind(palette_popup, button));
	p_row->add_child(button);
	popup_opener(button, palette_popup);
}

void HewnDock::_palette_save() {
	if (testing()) {
		return;
	}
	Ref<ConfigFile> cfg;
	cfg.instantiate();
	for (int i = 0; i < (int)palettes.size(); i++) {
		const String key = itos(i);
		cfg->set_value(key, "name", palettes[i].name);
		cfg->set_value(key, "colors", palettes[i].colors);
		cfg->set_value(key, "labels", palettes[i].labels);
		cfg->set_value(key, "current", i == palette_index);
	}
	if (cfg->save(cache_path) != OK) {
		warn_palette(T("Could not save palette"));
	}
}

void HewnDock::_palette_rename(const String &p_name) {
	String name = p_name.strip_edges();
	if (name.is_empty()) {
		name = T("Palette");
	}
	palettes[palette_index].name = name;
	palette_list->set_item_text(palette_index, name);
	_palette_save();
}

void HewnDock::_palette_select(int p_index) {
	if (p_index < 0 || p_index >= (int)palettes.size()) {
		return;
	}
	const bool changed = palette_index != p_index;
	palette_index = p_index;
	palette_list->clear();
	for (const PaintPalette &p : palettes) {
		palette_list->add_item(p.name);
	}
	palette_list->select(p_index);
	const PaintPalette &p = palettes[p_index];
	palette_name->set_text(p.name);
	while (palette_grid->get_child_count()) {
		Node *child = palette_grid->get_child(0);
		palette_grid->remove_child(child);
		child->queue_free();
	}
	for (int i = 0; i < p.colors.size(); i++) {
		Button *b = memnew(Button);
		b->set_custom_minimum_size(Vector2(24, 24) * EditorInterface::get_singleton()->get_editor_scale());
		b->set_tooltip_text(p.labels[i] + String(" #") + p.colors[i].to_html(false) + String("\n") + T("Right-click to remove"));
		Ref<StyleBoxFlat> style;
		style.instantiate();
		style->set_bg_color(p.colors[i]);
		for (const char *state : { "normal", "pressed", "hover" }) {
			b->add_theme_stylebox_override(state, style);
		}
		b->connect("pressed", callable_mp(this, &HewnDock::_palette_swatch).bind(i));
		b->connect("gui_input", callable_mp(this, &HewnDock::_palette_remove).bind(i));
		palette_grid->add_child(b);
	}
	if (changed) {
		_palette_save();
	}
}

void HewnDock::_palette_swatch(int p_index) {
	const Color color = palettes[palette_index].colors[p_index];
	if (plugin->tpaint) {
		tp_color->set_pick_color(color);
		_on_tp_changed();
	} else {
		color_picker->set_pick_color(color);
		_on_paint_changed();
	}
	palette_popup->hide();
}

void HewnDock::_palette_remove(const Ref<InputEvent> &p_event, int p_index) {
	Ref<InputEventMouseButton> mb = p_event;
	if (mb.is_valid() && mb->is_pressed() && mb->get_button_index() == MOUSE_BUTTON_RIGHT) {
		palettes[palette_index].colors.remove_at(p_index);
		palettes[palette_index].labels.remove_at(p_index);
		_palette_save();
		callable_mp(this, &HewnDock::_palette_select).bind(palette_index).call_deferred();
	}
}

void HewnDock::_palette_action(int p_action) {
	if (p_action == 0) {
		palettes.push_back({ T("Palette") + " " + itos(palettes.size() + 1), {}, {} });
		_palette_select((int)palettes.size() - 1);
		palette_name->grab_focus();
		palette_name->select_all();
	} else if (p_action == 1) {
		PaintPalette &p = palettes[palette_index];
		p.colors.push_back((plugin->tpaint ? tp_color : color_picker)->get_pick_color());
		p.labels.push_back("");
		_palette_save();
		_palette_select(palette_index);
	} else if (p_action == 4) {
		palette_popup->hide();
		if (!palette_delete) {
			palette_delete = memnew(ConfirmationDialog);
			palette_delete->set_name("DeletePaintPalette");
			palette_delete->set_title(T("Delete Palette"));
			palette_delete->set_ok_button_text(T("Delete"));
			palette_delete->connect("confirmed", callable_mp(this, &HewnDock::_palette_delete_confirmed));
			add_child(palette_delete);
		}
		palette_delete->set_text(vformat(T("Delete palette '%s'?"), palettes[palette_index].name));
		palette_delete->popup_centered();
	} else {
		const bool save = p_action == 3;
		if (save && palettes[palette_index].colors.is_empty()) {
			warn_palette(T("Add a color first"));
			return;
		}
		palette_popup->hide();
		palette_file->set_file_mode(save ? EditorFileDialog::FILE_MODE_SAVE_FILE : EditorFileDialog::FILE_MODE_OPEN_FILE);
		palette_file->set_current_file(save ? palettes[palette_index].name.validate_filename() + String(".gpl") : String());
		palette_file->popup_file_dialog();
	}
}

void HewnDock::_palette_delete_confirmed() {
	palettes.erase(palettes.begin() + palette_index);
	if (palettes.empty()) {
		palettes.push_back({ T("Palette"), {}, {} });
	}
	// The next palette can occupy the same index. Force a save even in that case.
	const int next = MIN(palette_index, (int)palettes.size() - 1);
	palette_index = -1;
	_palette_select(next);
}

void HewnDock::_palette_path(const String &p_path) {
	if (palette_file->get_file_mode() == EditorFileDialog::FILE_MODE_SAVE_FILE) {
		const PaintPalette &p = palettes[palette_index];
		const String path = p_path.get_extension().to_lower() == "gpl" ? p_path : p_path + String(".gpl");
		Ref<FileAccess> f = FileAccess::open(path, FileAccess::WRITE);
		if (f.is_null()) {
			warn_palette(T("Could not save palette"));
			return;
		}
		f->store_line("GIMP Palette");
		f->store_line("Name: " + p.name);
		f->store_line("Columns: 10");
		f->store_line("#");
		for (int i = 0; i < p.colors.size(); i++) {
			const Color c = p.colors[i].clamp();
			f->store_line(vformat("%d %d %d\t%s", (int)Math::round(c.r * 255), (int)Math::round(c.g * 255),
					(int)Math::round(c.b * 255), p.labels[i]));
		}
		f->flush();
		if (f->get_error() != OK) {
			warn_palette(T("Could not save palette"));
		}
		return;
	}
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::READ);
	if (f.is_null() || f->get_line().strip_edges().trim_prefix(String::chr(0xfeff)) != "GIMP Palette") {
		warn_palette(T("Invalid GPL palette"));
		return;
	}
	PaintPalette p;
	p.name = p_path.get_file().get_basename();
	while (f->get_position() < f->get_length()) {
		String line = f->get_line().strip_edges();
		if (line.is_empty() || line.begins_with("#") || line.begins_with("Columns:")) {
			continue;
		}
		if (line.begins_with("Name:")) {
			const String name = line.substr(5).strip_edges();
			if (!name.is_empty()) {
				p.name = name;
			}
			continue;
		}
		Color c(0, 0, 0, 1);
		line = line.replace("\t", " ");
		for (int k = 0; k < 3; k++) {
			const int end = line.find(" ");
			const String channel = end < 0 ? line : line.left(end);
			if (!channel.is_valid_int() || channel.to_int() < 0 || channel.to_int() > 255) {
				warn_palette(T("Invalid GPL palette"));
				return;
			}
			c[k] = channel.to_int() / 255.0f;
			line = end < 0 ? String() : line.substr(end).strip_edges();
		}
		p.colors.push_back(c);
		p.labels.push_back(line);
	}
	if (p.colors.is_empty()) {
		warn_palette(T("Invalid GPL palette"));
		return;
	}
	palettes.push_back(p);
	_palette_select((int)palettes.size() - 1);
}
