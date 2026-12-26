#pragma once

#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/editor_dock.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <map>
#include <vector>

namespace godot {
class HewnEditorPlugin;
struct HwPaintTexture;
class OptionButton;
class VBoxContainer;
class Label;
class ConfirmationDialog;
class CheckBox;
class SpinBox;
class LineEdit;
class Tree;
class TreeItem;
class EditorFileDialog;

// One embedded set can back several material slots. Painted tiles are compressed
// separately, so undo snapshots share the unchanged PackedByteArrays.
class HewnTextureSet : public Resource {
	GDCLASS(HewnTextureSet, Resource)
	Dictionary data;
	bool rendering = false;
	std::map<uint64_t, Ref<Image>> sources;
	void source_changed();
	void watch(bool connect_sources);
	static void _bind_methods();

public:
	static constexpr int TILE = 64;
	uint64_t version = 1;
	int live_layer = -1;
	String live_channel;
	const HwPaintTexture *live = nullptr;
	PackedInt32Array live_tiles;
	void set_data(const Dictionary &value);
	Dictionary get_data() const { return data; }
	Array layers() const { return data.get("layers", Array()); }
	PackedStringArray channels() const { return data.get("channels", PackedStringArray()); }
	Vector2i size() const;
	Ref<Image> source(const Ref<Texture2D> &texture);
	Ref<Image> render(const String &channel, int layer = -1, const Ref<Image> &previous = {});
	void preview(int layer, const String &channel, const HwPaintTexture *paint, const PackedInt32Array &tiles);
	static Dictionary make_layer(const String &name, const String &kind, const PackedStringArray &channels);
	static Color neutral(const String &channel);
	static Dictionary store_tiles(Dictionary field, const HwPaintTexture &paint, const PackedInt32Array &tiles, bool mask);
};

class HewnLayeredTexture : public Texture2D {
	GDCLASS(HewnLayeredTexture, Texture2D)
	Ref<HewnTextureSet> set;
	String channel = "albedo_texture";
	mutable Ref<ImageTexture> output;
	mutable Ref<Image> image;
	void changed();
	void refresh() const;
	static void _bind_methods();

public:
	void set_texture_set(const Ref<HewnTextureSet> &value);
	Ref<HewnTextureSet> get_texture_set() const { return set; }
	void set_channel(const String &value);
	String get_channel() const { return channel; }
	RID _get_rid() const override;
	Ref<Image> _get_image() const override;
	int32_t _get_width() const override;
	int32_t _get_height() const override;
	bool _has_alpha() const override { return true; }
	Image::Format _get_format() const override { return Image::FORMAT_RGBA8; }
};

class HewnLayersDock : public EditorDock {
	GDCLASS(HewnLayersDock, EditorDock)
	static void _bind_methods();
	HewnEditorPlugin *plugin = nullptr;
	OptionButton *materials = nullptr;
	VBoxContainer *body = nullptr, *params = nullptr, *options = nullptr;
	ConfirmationDialog *dialog = nullptr;
	EditorFileDialog *file_dialog = nullptr;
	Tree *tree = nullptr;
	Label *info = nullptr;
	SpinBox *width = nullptr, *height = nullptr;
	CheckBox *keep = nullptr, *assign = nullptr;
	std::vector<CheckBox *> choices;
	PackedStringArray props;
	Ref<Material> material;
	int surface = 0, selected = 0;
	String slot;
	bool mask = false, updating = false;
	uint64_t revision = 0;
	void select_material(int index);
	void create_dialog();
	void create_set();
	void apply_set(const Ref<HewnTextureSet> &value);
	void rebuild();
	void properties();
	void select_layer();
	Variant drag(Vector2 pos);
	bool can_drop(Vector2 pos, Variant payload);
	void drop(Vector2 pos, Variant payload);
	void visibility();
	void rename();
	void save_set();
	void load_set(const Ref<Resource> &resource);
	Ref<HewnTextureSet> pending;
	String save_kind;
	uint64_t current_mesh = 0;
	void cancel_save();
	void toggle_channel(bool on, String key);
	void adjust_uv(double value, String key, int index);
	void action(int id);
	void edit_value(const Variant &value, String field, String channel);
	void choose_source(const Ref<Resource> &resource, String channel);
	void history(const Dictionary &next, const String &name);
	void export_channel(const String &path);
	void add_channel();
	LineEdit *extra = nullptr;
	void set_channel(const String &channel);

public:
	Ref<HewnTextureSet> active;
	void setup(HewnEditorPlugin *p);
	void sync();
	void leave();
	bool editing_mask() const { return active.is_valid() && mask; }
	bool writable() const;
	bool matches(int s) const;
	String paint_channel() const;
	bool load(HwPaintTexture &paint);
	void update_paint(HwPaintTexture &paint, bool commit);
};
} // namespace godot
