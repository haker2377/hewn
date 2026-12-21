#pragma once

#include "hw_generated_files.h"
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/hashing_context.hpp>
#include <filesystem>

namespace hw_editor {

// Commit a complete file in the same directory, only if the previous revision is still current.
// An empty expected hash means the destination must be new.
inline bool write_checked(const godot::String &path, const godot::PackedByteArray &bytes, const godot::String &expected, godot::String *new_hash = nullptr) {
	using namespace godot;
	auto native = [](const String &p) {
		return std::filesystem::u8path(ProjectSettings::get_singleton()->globalize_path(p).utf8().get_data());
	};
	std::error_code err;
	const auto dest = native(path);
	const auto status = std::filesystem::symlink_status(dest, err);
	if (std::filesystem::is_symlink(status)) {
		return false;
	}
	if (!expected.is_empty()) {
		if (err || !std::filesystem::is_regular_file(status)) {
			return false;
		}
		Ref<FileAccess> access = FileAccess::open(path, FileAccess::READ_WRITE);
		if (access.is_null()) {
			return false;
		}
	}
	const String tmp = unused_path(path.get_base_dir().path_join(".hewn_" + itos(Time::get_singleton()->get_ticks_usec()) + ".tmp"));
	Ref<FileAccess> file = FileAccess::open(tmp, FileAccess::WRITE);
	if (file.is_null()) {
		return false;
	}
	const bool written = bytes.is_empty() || file->store_buffer(bytes);
	file->flush();
	file->close();
	// Verify large pictures without allocating another full image-sized buffer.
	Ref<HashingContext> hash;
	hash.instantiate();
	bool verified = written && hash->start(HashingContext::HASH_SHA256) == OK;
	if (verified && !bytes.is_empty()) {
		verified = hash->update(bytes) == OK;
	}
	const String digest = verified ? hash->finish().hex_encode() : String();
	const auto staged = native(tmp);
	err.clear();
#ifndef _WIN32
	if (!expected.is_empty()) {
		std::filesystem::permissions(staged, status.permissions(), err);
	}
#endif
	if (!err && !digest.is_empty() && FileAccess::get_sha256(tmp) == digest &&
			(expected.is_empty() ? !FileAccess::file_exists(path) : FileAccess::get_sha256(path) == expected)) {
		std::filesystem::rename(staged, dest, err);
		if (!err) {
			if (new_hash) {
				*new_hash = digest;
			}
			return true;
		}
	}
	DirAccess::remove_absolute(tmp);
	return false;
}

} // namespace hw_editor
