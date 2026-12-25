#pragma once

#include "hw_checked_write.h"
#include <godot_cpp/classes/image.hpp>

namespace hw_editor {
using godot::Image;
using godot::PackedByteArray;
using godot::Ref;
using godot::String;

inline String picture_extension(int format) {
	return format == 1 ? ".png" : ".webp";
}

// Only standalone files can be written back.
inline bool writable_picture(const String &p_path) {
	if (p_path.is_empty() || p_path.contains("::")) {
		return false;
	}
	const String e = p_path.get_extension().to_lower();
	return e == "png" || e == "jpg" || e == "jpeg" || e == "webp";
}

inline bool lossless_picture(const String &path) {
	const String ext = path.get_extension().to_lower();
	return ext == "png" || ext == "webp";
}

// Channel masks need lossless RGBA, including RGB under transparent pixels.
inline bool paint_in_place(const String &path, int mask) {
	return writable_picture(path) && (mask == 15 || lossless_picture(path));
}

// Leave the original intact until its replacement has been written and verified.
inline bool save_picture(const Ref<Image> &img, const String &path, const String &expected = String(), String *new_hash = nullptr) {
	const String ext = path.get_extension().to_lower();
	const PackedByteArray bytes = (ext == "jpg" || ext == "jpeg") ? img->save_jpg_to_buffer(0.92f)
			: ext == "webp" ? img->save_webp_to_buffer(false) : img->save_png_to_buffer();
	if (bytes.is_empty()) {
		return false;
	}
	return hw_editor::write_checked(path, bytes, expected, new_hash);
}

} // namespace hw_editor
