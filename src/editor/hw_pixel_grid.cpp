// Editor-only overlay. The depth test keeps the grid on the visible surface.
#include "hw_editor.h"

#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/classes/viewport.hpp>

using namespace godot;

void HewnEditorPlugin::_tp_grid_clear() {
	if (tp_grid_instance.is_valid()) {
		RenderingServer::get_singleton()->free_rid(tp_grid_instance);
		tp_grid_instance = RID();
	}
	tp_grid_materials.clear();
}

void HewnEditorPlugin::_tp_grid_update(Camera3D *p_cam) {
	MeshInstance3D *mi = tp_mesh();
	const int preview = dock->tp_preview->get_selected();
	if (!mi || !mi->is_visible_in_tree() || !dock->tp_grid || (!tp_new_pending && !dock->tp_grid->is_pressed() && !preview) ||
			tp_surf.empty() || mi->get_mesh().is_null() || mi->get_world_3d().is_null() ||
			(int)tp_surf.size() != mi->get_mesh()->get_surface_count()) {
		_tp_grid_clear();
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (!tp_grid_instance.is_valid()) {
		Ref<Shader> shader;
		shader.instantiate();
		shader->set_code(R"(
shader_type spatial;
render_mode unshaded, depth_draw_never, shadows_disabled, fog_disabled;
uniform bool uv2_layer;
uniform sampler2D picture : filter_nearest, repeat_enable;
uniform vec2 picture_size;
uniform int preview;
uniform vec2 scale_px;
uniform vec2 offset_px;
uniform float grid_width;
uniform float grid_opacity;
uniform bool choosing;
uniform bool highlight;
uniform vec2 cell;
uniform vec2 pointer_uv;
varying float clip_w;

void vertex() {
	clip_w = (PROJECTION_MATRIX * MODELVIEW_MATRIX * vec4(VERTEX, 1.0)).w;
}

void fragment() {
	vec2 pixel = (uv2_layer ? UV2 : UV) * scale_px + offset_px;
	vec2 step_px = max(fwidth(pixel), vec2(0.000001));
	vec2 edge = abs(fract(pixel + 0.5) - 0.5) / step_px;
	// Fade each direction independently on distant or foreshortened surfaces.
	// Coverage of a one-pixel sample keeps fractional lines visible between pixel centers.
	vec2 grid = clamp(0.5 * (grid_width + 1.0) - edge, vec2(0.0), vec2(min(grid_width, 1.0)))
			* (1.0 - smoothstep(vec2(0.14), vec2(0.30), step_px));
	vec2 box = (abs(pixel - cell - 0.5) - 0.5) / step_px;
	// Project the pointer onto this triangle's UV plane. On a different face
	// with overlapping UVs the same cell can be far from the pointer.
	vec2 delta = (pointer_uv - SCREEN_UV) / vec2(dFdx(SCREEN_UV.x), dFdy(SCREEN_UV.y));
	vec3 plane = vec3(pixel - cell, 1.0) / clip_w;
	vec3 at = plane + dFdx(plane) * delta.x + dFdy(plane) * delta.y;
	bool hovered = highlight && at.z > 0.0 && all(lessThanEqual(abs(at.xy / at.z - 0.5), vec2(0.501)));
	float border_width = grid_width + 0.55;
	float border = hovered ? clamp(0.5 * (border_width + 1.0) - abs(max(box.x, box.y)), 0.0, min(border_width, 1.0)) : 0.0;
	float gray = grid_opacity * max(grid.x, grid.y) * (1.0 - border);
	ALPHA = gray + border;
	ALBEDO = vec3((0.32 * gray + border) / max(gray + border, 0.00001));
	if (preview > 0) {
		vec4 raw = texture(picture, pixel / picture_size);
		vec3 rgb = raw.rgb;
		if (preview == 6) {
			vec2 xy = raw.rg * 2.0 - 1.0;
			vec3 n = normalize(vec3(xy, sqrt(max(0.0, 1.0 - dot(xy, xy)))));
			rgb = vec3(0.15 + 0.85 * max(0.0, dot(n, normalize(vec3(-0.55, 0.5, 0.7)))));
		} else if (preview > 1) {
			rgb = vec3(raw[preview - 2]);
		}
		if (!OUTPUT_IS_SRGB) {
			rgb = mix(rgb / 12.92, pow((rgb + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), rgb));
		}
		ALBEDO = mix(rgb, ALBEDO, ALPHA);
		ALPHA = 1.0;
	}
	if (choosing) {
		ALBEDO = vec3(0.16, 0.56, 1.0);
		ALPHA = highlight ? 0.42 : 0.0;
	}
}
)");
		tp_grid_instance = rs->instance_create2(mi->get_mesh()->get_rid(), mi->get_world_3d()->get_scenario());
		rs->instance_set_transform(tp_grid_instance, mi->get_global_transform());
		rs->instance_geometry_set_cast_shadows_setting(tp_grid_instance, RenderingServer::SHADOW_CASTING_SETTING_OFF);
		for (int i = 0; i < mi->get_mesh()->get_surface_count(); i++) {
			Ref<ShaderMaterial> mat;
			mat.instantiate();
			mat->set_shader(shader);
			if (i < (int)tp_surf.size() && tp_surf[i].target >= 0) {
				const HwPaintSurface &ps = tp_surf[i];
				const HwPaintTexture &t = tp_tex[ps.target];
				const Vector2 size(t.w, t.h);
				mat->set_shader_parameter("picture", t.texture);
				mat->set_shader_parameter("picture_size", size);
				mat->set_shader_parameter("uv2_layer", ps.uv2);
				mat->set_shader_parameter("scale_px", size * ps.scale);
				mat->set_shader_parameter("offset_px", size * ps.offset);
			} else {
				mat->set_shader_parameter("offset_px", Vector2(0.5, 0.5));
			}
			rs->instance_set_surface_override_material(tp_grid_instance, i, mat->get_rid());
			tp_grid_materials.push_back(mat);
		}
	}
	int hit = -1;
	Vector2 cell;
	const Vector2 view_size = p_cam->get_viewport()->get_visible_rect().size;
	const bool inside = Rect2(Vector2(), view_size).has_point(mouse_pos);
	if (tp_new_pending && inside) {
		hit = _tp_surface_at(p_cam, mouse_pos);
	} else if (_tp_pixel_tool() && inside && dock->tp_grid->is_pressed()) {
		if (!_tp_pixel(p_cam, mouse_pos, hit, cell)) {
			hit = -1;
		}
	}
	const float width = dock->tp_grid_width->get_value();
	const float opacity = dock->tp_grid->is_pressed() ? dock->tp_grid_opacity->get_value() * 0.01f : 0.0f;
	for (int i = 0; i < (int)tp_grid_materials.size(); i++) {
		const bool active = i < (int)tp_surf.size() && tp_surf[i].target >= 0;
		tp_grid_materials[i]->set_shader_parameter("preview", active ? preview : 0);
		tp_grid_materials[i]->set_shader_parameter("grid_width", width);
		tp_grid_materials[i]->set_shader_parameter("grid_opacity", opacity);
		tp_grid_materials[i]->set_shader_parameter("choosing", tp_new_pending);
		const bool selected = tp_new_pending && hit >= 0 && mi->get_active_material(i) == mi->get_active_material(hit);
		tp_grid_materials[i]->set_shader_parameter("highlight", tp_new_pending ? selected : i == hit);
		if (!tp_new_pending && i == hit) {
			tp_grid_materials[i]->set_shader_parameter("cell", cell);
			tp_grid_materials[i]->set_shader_parameter("pointer_uv", mouse_pos / view_size);
		}
	}
}
