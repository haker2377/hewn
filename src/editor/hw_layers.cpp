#include "hw_layers.h"
#include "hw_editor.h"
#include "hw_normal_brush.h"
#include <godot_cpp/classes/atlas_texture.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

using namespace godot;

void HewnTextureSet::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_data", "data"), &HewnTextureSet::set_data);
	ClassDB::bind_method(D_METHOD("get_data"), &HewnTextureSet::get_data);
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "data", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_data", "get_data");
}

void HewnLayeredTexture::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_texture_set", "texture_set"), &HewnLayeredTexture::set_texture_set);
	ClassDB::bind_method(D_METHOD("get_texture_set"), &HewnLayeredTexture::get_texture_set);
	ClassDB::bind_method(D_METHOD("set_channel", "channel"), &HewnLayeredTexture::set_channel);
	ClassDB::bind_method(D_METHOD("get_channel"), &HewnLayeredTexture::get_channel);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "texture_set", PROPERTY_HINT_RESOURCE_TYPE, "HewnTextureSet"), "set_texture_set", "get_texture_set");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "channel", PROPERTY_HINT_ENUM_SUGGESTION,
			"albedo_texture,normal_texture,metallic_texture,roughness_texture,ao_texture,emission_texture,heightmap_texture,orm_texture"), "set_channel", "get_channel");
}

Vector2i HewnTextureSet::size() const {
	Vector2i s = data.get("size", Vector2i(1, 1));
	return s.clamp(Vector2i(1, 1), Vector2i(8192, 8192));
}

Color HewnTextureSet::neutral(const String &key) {
	if (key == "normal_texture" || key == "detail_normal") return Color(0.5f, 0.5f, 1);
	if (key == "metallic_texture" || key == "emission_texture") return Color(0, 0, 0);
	if (key == "heightmap_texture") return Color(0.5f, 0.5f, 0.5f);
	if (key == "orm_texture") return Color(1, 1, 0);
	return Color(1, 1, 1);
}

Dictionary HewnTextureSet::make_layer(const String &name, const String &kind, const PackedStringArray &channels) {
	Dictionary layer;
	layer["name"] = name;
	layer["kind"] = kind;
	if (kind == "group") return layer;
	for (int i = 0; i < channels.size(); ++i) {
		Dictionary field;
		Color color = neutral(channels[i]);
		if (kind == "paint") color.a = 0;
		field["color"] = color;
		layer[channels[i]] = field;
	}
	return layer;
}

void HewnTextureSet::watch(bool connect_sources) {
	const Array stack = layers();
	auto keys = channels();
	keys.append("@mask");
	const Callable cb = callable_mp(this, &HewnTextureSet::source_changed);
	for (int i = 0; i < stack.size(); ++i) {
		const Dictionary row = stack[i];
		for (int j = 0; j < keys.size(); ++j) {
			const Dictionary f = row.get(keys[j], Dictionary());
			Ref<Texture2D> t = f.get("texture", Variant());
			if (t.is_null()) continue;
			if (connect_sources && !t->is_connected("changed", cb)) t->connect("changed", cb);
			if (!connect_sources && t->is_connected("changed", cb)) t->disconnect("changed", cb);
		}
	}
}

void HewnTextureSet::source_changed() {
	if (rendering) return;
	sources.clear();
	version++;
	emit_changed();
}

void HewnTextureSet::set_data(const Dictionary &value) {
	watch(false);
	data = value;
	watch(true);
	live = nullptr;
	if (live_tiles.is_empty()) source_changed();
	else {
		++version;
		emit_changed();
	}
}

Ref<Image> HewnTextureSet::source(const Ref<Texture2D> &texture) {
	if (texture.is_null() || Object::cast_to<ViewportTexture>(texture.ptr()) || Object::cast_to<HewnLayeredTexture>(texture.ptr())) return {};
	auto &img = sources[texture->get_instance_id()];
	if (img.is_valid()) return img;
	const String path = texture->get_path();
	const String ext = path.get_extension().to_lower();
	if ((ext == "png" || ext == "webp" || ext == "jpg" || ext == "jpeg") && FileAccess::file_exists(path)) {
		img = Image::load_from_file(ProjectSettings::get_singleton()->globalize_path(path));
	}
	if (img.is_null()) img = texture->get_image();
	if (img.is_null() || img->is_empty()) return {};
	if (img->get_format() != Image::FORMAT_RGBA8) {
		img = img->duplicate();
		if (img->is_compressed() && img->decompress() != OK) {
			img.unref();
			return {};
		}
		img->convert(Image::FORMAT_RGBA8);
	}
	return img;
}

Dictionary HewnTextureSet::store_tiles(Dictionary field, const HwPaintTexture &paint, const PackedInt32Array &tiles, bool mask) {
	const int cols = (paint.w + TILE - 1) / TILE;
	Dictionary blocks = field.get("tiles", Dictionary());
	for (int k = 0; k < tiles.size(); ++k) {
		const int i = tiles[k], x = i % cols * TILE, y = i / cols * TILE;
		const int w = MIN(TILE, paint.w - x), h = MIN(TILE, paint.h - y);
		PackedByteArray pixels;
		pixels.resize(w * h * (mask ? 1 : 4));
		uint8_t *dst = pixels.ptrw();
		for (int j = 0; j < h; ++j) {
			const uint8_t *src = &paint.px[((y + j) * paint.w + x) * 4];
			if (mask) {
				for (int u = 0; u < w; ++u) dst[j * w + u] = (299 * src[u*4] + 587 * src[u*4+1] + 114 * src[u*4+2] + 500) / 1000;
			} else {
				memcpy(dst + j * w * 4, src, w * 4);
			}
		}
		blocks[i] = pixels.compress(FileAccess::COMPRESSION_ZSTD);
	}
	field["tiles"] = blocks;
	return field;
}

namespace {
struct Field {
	Color constant;
	Dictionary tiles;
	PackedByteArray source, decoded;
	int w = 0, h = 0;
	bool mask = false;
	Vector2 scale, offset;
	float cosine = 1, sine = 0;
	const HwPaintTexture *live = nullptr;

	void init(HewnTextureSet *set, const Dictionary &row, const String &key, int index) {
		mask = key == "@mask";
		const Dictionary f = row.get(key, Dictionary());
		constant = f.get("color", Color(1, 1, 1));
		tiles = f.get("tiles", Dictionary());
		if (set->live && set->live_layer == index && set->live_channel == key) live = set->live;
		Ref<Image> img = set->source(f.get("texture", Variant()));
		if (img.is_valid()) {
			source = img->get_data();
			w = img->get_width();
			h = img->get_height();
			scale = row.get("scale", Vector2(1, 1));
			offset = row.get("offset", Vector2());
			const float angle = Math::deg_to_rad((float)row.get("rotation", 0.f));
			cosine = Math::cos(angle);
			sine = Math::sin(angle);
		}
	}

	void block(int id, int count) {
		if (live || tiles.is_empty()) return;
		const PackedByteArray bytes = tiles.get(id, PackedByteArray());
		const int size = count * (mask ? 1 : 4);
		decoded = bytes.is_empty() ? PackedByteArray() : bytes.decompress(size, FileAccess::COMPRESSION_ZSTD);
		if (decoded.size() != size) decoded.clear();
	}

	Color at(int i, int pixel, Vector2 uv) const {
		const uint8_t *p = nullptr;
		if (live) {
			p = &live->px[pixel * 4];
		} else if (!decoded.is_empty()) {
			if (mask) {
				const float f = decoded[i] / 255.f;
				return Color(f, f, f);
			}
			p = decoded.ptr() + i * 4;
		} else if (!source.is_empty()) {
			const Vector2 q = (uv - Vector2(0.5f, 0.5f)) * scale;
			const float u = q.x * cosine - q.y * sine + 0.5f + offset.x;
			const float v = q.x * sine + q.y * cosine + 0.5f + offset.y;
			const int x = CLAMP((int)((u - Math::floor(u)) * w), 0, w - 1);
			const int y = CLAMP((int)((v - Math::floor(v)) * h), 0, h - 1);
			p = source.ptr() + (y * w + x) * 4;
		}
		if (!p) return constant;
		if (mask) {
			const float f = (p[0] * 0.299f + p[1] * 0.587f + p[2] * 0.114f) / 255.f;
			return Color(f, f, f);
		}
		return Color(p[0] / 255.f, p[1] / 255.f, p[2] / 255.f, p[3] / 255.f);
	}
};

struct Layer {
	Field value, mask;
	int depth = 0, mode = 0;
	bool group = false;
	float opacity = 1;
};

Color blend(Color base, Color top, float opacity, int mode, bool normal) {
	const float weight = top.a * opacity;
	if (weight <= 0.f) return base;
	if (normal && base.a > 0) {
		const Vector3 a = hw_normal::decode(base), b = hw_normal::decode(top);
		const Vector3 n = mode == 1 ? hw_normal::unit(hw_normal::combine(a, b)) : b;
		Color result = hw_normal::encode(hw_normal::unit(a.lerp(n, weight)));
		result.a = base.a + weight * (1.f - base.a);
		return result;
	}
	if (base.a > 0) {
		for (int c = 0; c < 3; ++c) {
			const float a = base[c], b = top[c];
			switch (mode) {
				case 1: top[c] = MIN(1.f, a + b); break;
				case 2: top[c] = a * b; break;
				case 3: top[c] = 1.f - (1.f - a) * (1.f - b); break;
				case 4: top[c] = MAX(0.f, a - b); break;
			}
		}
	}
	top.a = weight;
	return base.blend(top);
}
} // namespace

Ref<Image> HewnTextureSet::render(const String &channel, int layer, const Ref<Image> &previous) {
	if (rendering) return {};
	rendering = true;
	const Vector2i s = size();
	const bool partial = !live_tiles.is_empty() && layer < 0 && previous.is_valid() && previous->get_size() == s;
	PackedByteArray pixels;
	if (partial) pixels = previous->get_data();
	else pixels.resize(s.x * s.y * 4);
	uint8_t *dst = pixels.ptrw();
	const bool normal = channel == "normal_texture" || channel == "detail_normal";
	std::vector<Layer> plan;
	const Array rows = layers();
	int depth = 0;
	for (int i = rows.size() - 1; i >= 0; --i) {
		if (layer >= 0 && i != layer) continue;
		const Dictionary row = rows[i];
		const bool group = layer < 0 && String(row.get("kind", "")) == "group";
		if (!group && !row.has(channel)) continue;
		const Dictionary f = row.get(channel, Dictionary());
		if (layer < 0 && !group && (!(bool)row.get("visible", true) || !(bool)f.get("enabled", true))) continue;
		auto &item = plan.emplace_back();
		item.group = group;
		item.value.init(this, row, channel, i);
		if (layer < 0) {
			item.depth = CLAMP((int)row.get("depth", 0), 0, 15);
			depth = MAX(depth, item.depth);
			item.mask.init(this, row, "@mask", i);
			item.opacity = (bool)row.get("visible", true) ? (float)row.get("opacity", 1.f) * (float)f.get("opacity", 1.f) : 0.f;
			item.mode = f.get("blend", row.get("blend", 0));
		}
	}
	const int cols = (s.x + TILE - 1) / TILE;
	const int count = cols * ((s.y + TILE - 1) / TILE);
	const Vector2 step(1.f / s.x, 1.f / s.y);
	for (int k = 0; k < (partial ? live_tiles.size() : count); k++) {
		const int id = partial ? live_tiles[k] : k;
		if (id < 0 || id >= count) continue;
		const int x0 = id % cols * TILE, y0 = id / cols * TILE;
		const int w = MIN(TILE, s.x - x0), h = MIN(TILE, s.y - y0);
		for (auto &item : plan) {
			item.value.block(id, w * h);
			item.mask.block(id, w * h);
		}
		for (int y = 0; y < h; ++y) {
			for (int x = 0; x < w; ++x) {
				const int i = y * w + x, pixel = (y0 + y) * s.x + x0 + x;
				const Vector2 uv = Vector2(x0 + x + 0.5f, y0 + y + 0.5f) * step;
				Color levels[17];
				for (int j = 0; j <= depth + 1; ++j) levels[j] = Color(0, 0, 0, 0);
				for (const auto &item : plan) {
					const int d = item.depth;
					const Color src = item.group ? levels[d + 1] : item.value.at(i, pixel, uv);
					if (item.group) levels[d + 1] = Color(0, 0, 0, 0);
					if (layer >= 0) levels[0] = src;
					else levels[d] = blend(levels[d], src, item.opacity * item.mask.at(i, pixel, uv).r, item.mode, normal);
				}
				if (normal && layer == -1 && levels[0].a == 0) levels[0] = neutral(channel);
				for (int c = 0; c < 4; ++c) dst[pixel * 4 + c] = (uint8_t)CLAMP((int)(levels[0][c] * 255.f + 0.5f), 0, 255);
			}
		}
	}
	rendering = false;
	return Image::create_from_data(s.x, s.y, false, Image::FORMAT_RGBA8, pixels);
}

void HewnTextureSet::preview(int layer, const String &channel, const HwPaintTexture *paint, const PackedInt32Array &tiles) {
	live_layer = layer;
	live_channel = channel;
	live_tiles = tiles;
	live = paint;
	emit_changed();
	live = nullptr;
	live_tiles.clear();
}

void HewnLayeredTexture::set_texture_set(const Ref<HewnTextureSet> &value) {
	if (set == value) return;
	const Callable cb = callable_mp(this, &HewnLayeredTexture::changed);
	if (set.is_valid() && set->is_connected("changed", cb)) set->disconnect("changed", cb);
	set = value;
	if (set.is_valid()) set->connect("changed", cb);
	changed();
}

void HewnLayeredTexture::set_channel(const String &value) {
	if (channel != value) {
		channel = value;
		changed();
	}
}

void HewnLayeredTexture::changed() {
	if (set.is_valid() && !set->live_tiles.is_empty() && set->live_channel != "@mask" && channel != set->live_channel) return;
	if (image.is_valid() || output.is_valid()) refresh();
	emit_changed();
}

void HewnLayeredTexture::refresh() const {
	image = set.is_valid() ? set->render(channel, -1, image) : Ref<Image>();
	if (image.is_null()) image = Image::create_empty(1, 1, false, Image::FORMAT_RGBA8);
	if (output.is_null()) output = ImageTexture::create_from_image(image);
	else if (output->get_size() != Vector2(image->get_size())) output->set_image(image);
	else output->update(image);
}

RID HewnLayeredTexture::_get_rid() const {
	if (output.is_null()) refresh();
	return output->get_rid();
}

Ref<Image> HewnLayeredTexture::_get_image() const {
	if (image.is_null()) refresh();
	return image->duplicate();
}

int32_t HewnLayeredTexture::_get_width() const { return set.is_valid() ? set->size().x : 1; }
int32_t HewnLayeredTexture::_get_height() const { return set.is_valid() ? set->size().y : 1; }
