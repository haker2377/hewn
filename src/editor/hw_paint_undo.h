#pragma once

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <vector>

namespace godot {

// Owned by the editor history. Dropping a step releases both its memory and its temporary file.
class HewnPaintUndo : public RefCounted {
	GDCLASS(HewnPaintUndo, RefCounted)
	static void _bind_methods() {}
	inline static int64_t resident = 0;
	Ref<FileAccess> spill;
	int64_t bytes = 0;

public:
	int tex = 0, width = 0, height = 0;
	uint64_t generation = 0;
	struct Tile {
		int index;
		int64_t offset;
		int64_t length;
		PackedByteArray data;
	};
	std::vector<Tile> tiles;
	void add(int index, const PackedByteArray &data);
	PackedByteArray read(const Tile &tile) const;
	~HewnPaintUndo() override { resident -= bytes; }
};

} // namespace godot
