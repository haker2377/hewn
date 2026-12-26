// Hewn is an editor tool: exported games do not need it. While a project is exported every scene's Hewn nodes
// become plain Godot nodes (meshes, collision, groups and metadata), and Hewn's own files stay out of the export.
#include "hw_editor.h"
#include "hw_layers.h"
#include <godot_cpp/classes/portable_compressed_texture2d.hpp>
#include "hw_checked_write.h"

#include "../hw_level_bake.h"

#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

using namespace godot;

void HewnExportPlugin::_bind_methods() {}

String HewnExportPlugin::_get_name() const {
	return "Hewn";
}

Ref<Resource> HewnExportPlugin::_customize_resource(const Ref<Resource> &resource, const String &) {
	Ref<HewnLayeredTexture> output = resource;
	if (output.is_null()) {
		return {};
	}
	Ref<Image> image = output->_get_image();
	if (image.is_null()) {
		return {};
	}
	image->generate_mipmaps();
	Ref<PortableCompressedTexture2D> texture;
	texture.instantiate();
	texture->set_keep_compressed_buffer(true);
	texture->create_from_image(image, PortableCompressedTexture2D::COMPRESSION_MODE_LOSSLESS);
	return texture;
}

bool HewnExportPlugin::_begin_customize_scenes(const Ref<EditorExportPlatform> &p_platform, const PackedStringArray &p_features) const {
	return true;
}

uint64_t HewnExportPlugin::_get_customization_configuration_hash() const {
	return 0x4865776e04ull ^ (uint64_t)UtilityFunctions::var_to_str(HewnLevel::project_bake_options()).hash(); // (changes when what the conversion does changes)
}

// Only scenes that have Hewn nodes change. The scene is put in a world of its own for a moment: the cutters cut
// and the collision is made in world space.
Node *HewnExportPlugin::_customize_scene(Node *p_scene, const String &p_path) {
	if (!p_scene) {
		return nullptr;
	}
	bool any = false;
	std::vector<Node *> stack = { p_scene };
	while (!stack.empty() && !any) {
		Node *x = stack.back();
		stack.pop_back();
		any = x->get_class().begins_with("Hewn");
		for (int i = 0; i < x->get_child_count(); i++) {
			stack.push_back(x->get_child(i));
		}
	}
	if (!any) {
		return nullptr;
	}
	SubViewport *world = memnew(SubViewport);
	world->set_use_own_world_3d(true);
	world->set_update_mode(SubViewport::UPDATE_DISABLED);
	world->set_size(Vector2i(2, 2));
	EditorInterface::get_singleton()->get_base_control()->add_child(world);
	world->add_child(p_scene);
	bool changed = false;
	Node *out = HewnLevel::to_game_nodes(p_scene, changed);
	world->remove_child(out);
	world->get_parent()->remove_child(world);
	memdelete(world);
	return changed ? out : nullptr;
}

// The editor rebuilds this cache on a scan. Keep a complete, readable version on disk
// even if the export is interrupted between the two callbacks.
namespace {
String filter_list(const String &original, String &hewn) {
	String keep;
	for (const String &line : original.split(String::chr(10), false)) {
		String &out = line.strip_edges().begins_with("res://addons/hewn/") ? hewn : keep;
		out += line + String::chr(10);
	}
	return keep;
}
} // namespace

void HewnExportPlugin::_export_begin(const PackedStringArray &p_features, bool p_is_debug, const String &p_path, uint32_t p_flags) {
	const String list = "res://.godot/extension_list.cfg";
	saved_list = String();
	if (!FileAccess::file_exists(list)) {
		return;
	}
	const String hash = FileAccess::get_sha256(list);
	const String original = FileAccess::get_file_as_string(list);
	String hewn;
	const String keep = filter_list(original, hewn);
	if (!hewn.is_empty() && !hash.is_empty()) {
		if (hw_editor::write_checked(list, keep.to_utf8_buffer(), hash)) {
			saved_list = original;
		} else {
			ERR_PRINT("Hewn: could not filter the extension list for export.");
		}
	}
}

void HewnExportPlugin::_export_end() {
	if (saved_list.is_empty()) {
		return;
	}
	const String list = "res://.godot/extension_list.cfg";
	const String hash = FileAccess::get_sha256(list);
	const String current = FileAccess::get_file_as_string(list);
	String hewn;
	const String keep = filter_list(saved_list, hewn);
	// A scan or another plugin may have changed the other extensions while exporting.
	if (current != keep) {
		saved_list = current.contains("res://addons/hewn/") ? current : current.strip_edges() + "\n" + hewn;
	}
	if (current != saved_list && !hw_editor::write_checked(list, saved_list.to_utf8_buffer(), hash)) {
		ERR_PRINT("Hewn: could not restore the extension list. Rescan the project.");
	}
	saved_list = String();
}

// Hewn's extension file, its libraries and its own scripts are not part of the game.
void HewnExportPlugin::_export_file(const String &p_path, const String &p_type, const PackedStringArray &p_features) {
	if (p_path.begins_with("res://addons/hewn/")) {
		skip();
	}
}
