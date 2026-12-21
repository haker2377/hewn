#pragma once

#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/file_access.hpp>

namespace hw_editor {

// Generated assets must never claim a name already used by another resource.
template <class Matches>
godot::String generated_path(const godot::String &path, Matches matches) {
	using namespace godot;
	String candidate = path;
	for (int64_t n = 2; ; ++n) {
		if (!DirAccess::dir_exists_absolute(candidate) && (!FileAccess::file_exists(candidate) || matches(candidate))) {
			return candidate;
		}
		candidate = path.get_basename() + "_" + String::num_int64(n) + "." + path.get_extension();
	}
}

inline godot::String unused_path(const godot::String &path) {
	return generated_path(path, [](const godot::String &) { return false; });
}

} // namespace hw_editor
