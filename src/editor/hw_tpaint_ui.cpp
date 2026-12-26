// Texture Paint mode: its input (the brush, the eyedropper, the fill, the stencil moved / scaled / turned with Alt),
// what it draws over the view (the stencil, the brush), its header (what is painted, the brush, the pen, the
// stamp, the stencil) and its menu.
#include "hw_editor.h"
#include "hw_layers.h"
#include "hw_normal_brush.h"
#include "hw_picture_file.h"
#include <godot_cpp/classes/editor_settings.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/texture_rect.hpp>
#include "hw_editor_util.h"

#include <godot_cpp/classes/check_box.hpp>
#include <godot_cpp/classes/color_picker_button.hpp>
#include <godot_cpp/classes/curve.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/editor_inspector.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_resource_picker.hpp>
#include <godot_cpp/classes/editor_toaster.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/grid_container.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/panel_container.hpp>
#include <godot_cpp/classes/popup_menu.hpp>
#include <godot_cpp/classes/popup_panel.hpp>
#include <godot_cpp/classes/style_box_empty.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/theme.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/viewport.hpp>

#include <cmath>

using namespace godot;
using namespace hw_editor;

// ------------------------------------------------------------------ input

// After camera navigation the previous hit may project far outside the viewport.
static Vector2 line_origin(Camera3D *cam, Vector2 press, Vector2 cursor, bool has_anchor, Vector3 anchor) {
	if (press.distance_squared_to(cursor) >= 16 || !has_anchor || cam->is_position_behind(anchor)) {
		return press;
	}
	const Vector2 projected = cam->unproject_position(anchor);
	return cam->get_viewport()->get_visible_rect().has_point(projected) ? projected : press;
}

void HewnEditorPlugin::_tp_wheel(const Ref<InputEventMouseButton> &mb) {
	const float f = mb->get_button_index() == MOUSE_BUTTON_WHEEL_UP ? 1.1f : 1.0f / 1.1f;
	if ((mb->is_ctrl_pressed() || mb->is_meta_pressed()) && (_tp_brush_tool() || tp_tool == 3)) {
		tp_strength = CLAMP(tp_strength * f, 0.01f, 1.0f);
	} else if (_tp_brush_tool()) {
		tp_radius = CLAMP(tp_radius * f, 1.0f, 2000.0f);
	} else {
		return;
	}
	if (dock) {
		dock->sync_tpaint_bar();
	}
	update_overlays();
}

int32_t HewnEditorPlugin::_tp_input(Camera3D *p_cam, const Ref<InputEvent> &p_event) {
	MeshInstance3D *mi = tp_mesh();
	if (!mi) {
		exit_tpaint(false);
		return -1;
	}
	Ref<InputEventKey> k = p_event;
	Ref<InputEventMouseButton> mb = p_event;
	Ref<InputEventMouseMotion> mm = p_event;
	if (tp_line && ((k.is_valid() && k->is_pressed() && key_code(k) == KEY_ESCAPE) ||
			(mb.is_valid() && mb->is_pressed() && mb->get_button_index() == MOUSE_BUTTON_RIGHT))) {
		tp_line = false;
		update_overlays();
		return AFTER_GUI_INPUT_STOP;
	}
	if (tp_line && k.is_valid()) {
		return AFTER_GUI_INPUT_STOP;
	}
	if (tp_new_pending) {
		if ((k.is_valid() && k->is_pressed() && key_code(k) == KEY_ESCAPE) ||
				(mb.is_valid() && mb->is_pressed() && mb->get_button_index() == MOUSE_BUTTON_RIGHT)) {
			tp_new_pending = false;
			update_overlays();
			return AFTER_GUI_INPUT_STOP;
		}
		if (mm.is_valid()) {
			mouse_pos = mm->get_position();
			update_overlays();
			return AFTER_GUI_INPUT_PASS;
		}
		if (mb.is_valid() && mb->get_button_index() == MOUSE_BUTTON_LEFT) {
			if (mb->is_pressed()) {
				mouse_pos = mb->get_position();
				const int surface = _tp_surface_at(p_cam, mouse_pos);
				if (surface >= 0) {
					_tp_new(surface);
				}
				update_overlays();
			}
			return AFTER_GUI_INPUT_STOP;
		}
	}
	auto sync_fields = [&]() {
		if (dock && dock->tp_radius_field) {
			dock->tp_radius_field->set_value_no_signal(tp_radius);
			dock->tp_strength_field->set_value_no_signal(tp_strength);
		}
	};
	if (k.is_valid()) {
		if (!k->is_pressed() || k->is_echo()) {
			return AFTER_GUI_INPUT_PASS;
		}
		const Key code = key_code(k);
		const bool ctrl = k->is_ctrl_pressed() || k->is_meta_pressed(), shift = k->is_shift_pressed(), alt = k->is_alt_pressed();
		const bool plain = !ctrl && !shift && !alt;
		if (code == KEY_TAB && !shift && !alt && !ctrl) {
			exit_tpaint();
			return AFTER_GUI_INPUT_STOP;
		}
		if (plain && code == KEY_X && dock) {
			dock->_on_tp_swap();
			return AFTER_GUI_INPUT_STOP;
		}
		if (plain && code == KEY_D && dock) {
			dock->_on_tp_reset();
			return AFTER_GUI_INPUT_STOP;
		}
		if ((_tp_brush_tool() || (tp_tool == 3 && shift)) && (code == KEY_BRACKETLEFT || code == KEY_BRACKETRIGHT) && !ctrl && !alt) {
			const float f = code == KEY_BRACKETRIGHT ? 1.15f : 1.0f / 1.15f;
			if (shift) {
				tp_strength = CLAMP(tp_strength * f, 0.01f, 1.0f);
			} else {
				tp_radius = CLAMP(tp_radius * f, 1.0f, 2000.0f);
			}
			sync_fields();
			update_overlays();
			return AFTER_GUI_INPUT_STOP;
		}
		if (plain && (code == KEY_B || code == KEY_E)) {
			if (tp_painting) {
				_tp_stroke_end();
			}
			tp_tool = code == KEY_B ? 0 : 1;
			if (dock) {
				dock->refresh();
			}
			update_overlays();
			return AFTER_GUI_INPUT_STOP;
		}
		// (the other modes' tools would start on the scene)
		if (plain && (code == KEY_C || code == KEY_W || code == KEY_G || code == KEY_R || code == KEY_S || code == KEY_K || code == KEY_DELETE)) {
			return AFTER_GUI_INPUT_STOP;
		}
		if (shift && !ctrl && !alt && (code == KEY_A || code == KEY_D || code == KEY_X)) {
			return AFTER_GUI_INPUT_STOP;
		}
		return AFTER_GUI_INPUT_PASS;
	}
	if (mb.is_valid() && (mb->is_ctrl_pressed() || mb->is_meta_pressed() || mb->is_shift_pressed()) && !mb->is_alt_pressed() &&
			(mb->get_button_index() == MOUSE_BUTTON_WHEEL_UP || mb->get_button_index() == MOUSE_BUTTON_WHEEL_DOWN)) {
		if (mb->is_pressed()) {
			_tp_wheel(mb);
		}
		return AFTER_GUI_INPUT_STOP;
	}
	const bool stencil_on = _tp_brush_tool() && dock && dock->tp_stencil_btn && dock->tp_stencil_btn->is_pressed() && tp_stencil_w > 0;
	if (mm.is_valid()) {
		const float pr = mm->get_pressure();
		tp_pressure = pr > 0.0f ? pr : 1.0f; // (a mouse has no pressure: full)
		tp_tilt = mm->get_tilt();
		tp_speed = mm->get_velocity().length();
	}
	// the stencil moved (Alt+RMB), scaled (Alt+Shift+RMB), turned (Alt+Ctrl+RMB)
	if (tp_stencil_drag) {
		if (mm.is_valid()) {
			mouse_pos = mm->get_position();
			if (tp_stencil_drag == 1) {
				tp_stencil_pos = tp_stencil_pos0 + (mouse_pos - tp_stencil_from);
			} else if (tp_stencil_drag == 2) {
				const float d0 = MAX(1.0f, tp_stencil_from.distance_to(tp_stencil_pos0));
				tp_stencil_scale = MAX(0.01f, tp_stencil_scale0 * mouse_pos.distance_to(tp_stencil_pos0) / d0);
			} else {
				tp_stencil_angle = tp_stencil_angle0 + (mouse_pos - tp_stencil_pos0).angle() - (tp_stencil_from - tp_stencil_pos0).angle();
			}
			update_overlays();
			return AFTER_GUI_INPUT_STOP;
		}
		if (mb.is_valid() && mb->get_button_index() == MOUSE_BUTTON_RIGHT && !mb->is_pressed()) {
			tp_stencil_drag = 0;
			update_overlays();
		}
		return AFTER_GUI_INPUT_STOP;
	}
	// Keep the ring at the start of the drag. Ctrl without movement samples the color.
	if (tp_resizing) {
		if (mm.is_valid()) {
			if (tp_pick_pending && mm->get_position().distance_squared_to(tp_resize_at) < 16) {
				return AFTER_GUI_INPUT_STOP;
			}
			tp_pick_pending = false;
			const float dx = mm->get_position().x - tp_resize_at.x;
			if (tp_resize_strength) {
				tp_strength = CLAMP(tp_resize_s0 + dx / 300.0f, 0.01f, 1.0f);
			} else {
				tp_radius = CLAMP(tp_resize_r0 + dx, 1.0f, 2000.0f);
			}
			sync_fields();
			mouse_pos = tp_resize_at;
			update_overlays();
			return AFTER_GUI_INPUT_STOP;
		}
		if (mb.is_valid() && mb->get_button_index() == MOUSE_BUTTON_LEFT && !mb->is_pressed()) {
			tp_resizing = false;
			if (tp_pick_pending && _tp_prepare(false)) {
				_tp_pick(p_cam, tp_resize_at, false);
			}
			tp_pick_pending = false;
			Input::get_singleton()->set_mouse_mode(Input::MOUSE_MODE_VISIBLE);
			if (Control *surface = _surface_for(p_cam)) {
				Input::get_singleton()->warp_mouse(surface->get_global_rect().position + tp_resize_at);
			}
			mouse_pos = tp_resize_at;
			update_overlays();
		}
		return AFTER_GUI_INPUT_STOP;
	}
	if (mb.is_valid() && mb->get_button_index() == MOUSE_BUTTON_RIGHT && mb->is_pressed() && mb->is_alt_pressed() && stencil_on) {
		tp_stencil_drag = mb->is_shift_pressed() ? 2 : (mb->is_ctrl_pressed() || mb->is_meta_pressed()) ? 3 : 1;
		tp_stencil_from = mb->get_position();
		tp_stencil_pos0 = tp_stencil_pos;
		tp_stencil_scale0 = tp_stencil_scale;
		tp_stencil_angle0 = tp_stencil_angle;
		return AFTER_GUI_INPUT_STOP;
	}
	if (mb.is_valid() && mb->get_button_index() == MOUSE_BUTTON_RIGHT) {
		update_overlays();
		return AFTER_GUI_INPUT_PASS;
	}
	bool line_commit = false;
	Vector2 start;
	if (tp_line) {
		if (mm.is_valid()) {
			mouse_pos = mm->get_position();
			update_overlays();
		}
		if (mb.is_null() || mb->get_button_index() != MOUSE_BUTTON_LEFT || mb->is_pressed()) {
			return AFTER_GUI_INPUT_STOP;
		}
		tp_line = false;
		line_commit = true;
		start = line_origin(p_cam, tp_line_from, mb->get_position(), tp_has_anchor, tp_anchor);
		update_overlays();
	}
	if (mb.is_valid() && mb->get_button_index() == MOUSE_BUTTON_LEFT && (mb->is_pressed() || line_commit)) {
		mouse_pos = mb->get_position();
		const bool ctrl = !line_commit && (mb->is_ctrl_pressed() || mb->is_meta_pressed()), shift = !line_commit && mb->is_shift_pressed();
		if (!line_commit && mb->is_alt_pressed()) {
			if (_tp_brush_tool() || _tp_pixel_tool()) {
				tp_line = true;
				tp_line_from = mouse_pos;
			}
			return AFTER_GUI_INPUT_STOP;
		}
		if (((shift || ctrl) && _tp_brush_tool()) || (ctrl && tp_tool == 3)) {
			tp_pick_pending = ctrl && !shift;
			tp_resize_strength = ctrl;
			tp_resizing = true;
			tp_resize_at = mouse_pos;
			tp_resize_r0 = tp_radius;
			tp_resize_s0 = tp_strength;
			if (DisplayServer::get_singleton()->get_name() != "headless") {
				Input::get_singleton()->set_mouse_mode(Input::MOUSE_MODE_HIDDEN);
			}
			update_overlays();
			return AFTER_GUI_INPUT_STOP;
		}
		const bool paint = tp_tool != 4 && !ctrl;
		if (paint && tp_tool == 6 && layers_dock->editing_mask()) {
			EditorInterface::get_singleton()->get_editor_toaster()->push_toast(T("Use the color brush to paint a mask"));
			return AFTER_GUI_INPUT_STOP;
		}
		if (paint && tp_tool == 6 && dock->tp_normal_mode->get_selected() == HewnDock::TN_STAMP) {
			_tp_load_stamp();
			if (!tp_stamp_w) {
				EditorInterface::get_singleton()->get_editor_toaster()->push_toast(T("Choose a normal map in Stamp"), EditorToaster::SEVERITY_WARNING);
				return AFTER_GUI_INPUT_STOP;
			}
		}
		if (paint && !_tp_write_mask()) {
			return AFTER_GUI_INPUT_STOP;
		}
		int surface = _tp_surface_at(p_cam, mouse_pos);
		if (line_commit && surface < 0) {
			surface = _tp_surface_at(p_cam, start);
		}
		if (surface < 0 && (!_tp_brush_tool() || !paint)) {
			return AFTER_GUI_INPUT_STOP;
		}
		if (!_tp_prepare(paint && surface >= 0, false, surface)) {
			EditorToaster *t = EditorInterface::get_singleton()->get_editor_toaster();
			if (t) {
				t->push_toast(T("Texture Paint: check the selected texture slot and UVs on this surface"), EditorToaster::SEVERITY_WARNING);
			}
			return AFTER_GUI_INPUT_STOP;
		}
		if (paint) {
			_tp_view(p_cam);
		}
		if (tp_tool == 4 || ctrl) {
			_tp_pick(p_cam, mouse_pos, shift); // (Ctrl+click: a quick eyedropper)
			update_overlays();
			return AFTER_GUI_INPUT_STOP;
		}
		if (tp_tool == 3) {
			_tp_fill(p_cam, mouse_pos);
			update_overlays();
			return AFTER_GUI_INPUT_STOP;
		}
		tp_painting = true;
		tp_moved = false;
		tp_stroke.clear();
		tp_last = line_commit ? start : mouse_pos;
		tp_left = 0.0f;
		tp_seed = (uint32_t)Time::get_singleton()->get_ticks_usec();
		if (line_commit) {
			tp_moved = true;
			if (_tp_pixel_tool()) {
				_tp_pencil_segment(p_cam, start, mouse_pos);
			} else if (start.distance_squared_to(mouse_pos) < 1e-6f) {
				_tp_dab(start, 1.0f, Vector2());
			} else {
				// A straight line is committed on release. Use the same pressure as a single click.
				_tp_stroke_to(mouse_pos, 1.0f);
			}
			_tp_anchor(p_cam, mouse_pos);
			_tp_stroke_end();
			update_overlays();
			return AFTER_GUI_INPUT_STOP;
		}
		if (_tp_pixel_tool()) {
			_tp_pencil(p_cam, mouse_pos);
			tp_moved = true;
			update_overlays();
		}
		return AFTER_GUI_INPUT_STOP;
	}
	if (mb.is_valid() && mb->get_button_index() == MOUSE_BUTTON_LEFT && !mb->is_pressed()) {
		if (tp_painting) {
			_tp_anchor(p_cam, tp_last);
			_tp_stroke_end();
			update_overlays();
		}
		return AFTER_GUI_INPUT_STOP;
	}
	if (mm.is_valid()) {
		mouse_pos = mm->get_position();
		if (tp_painting && _tp_pixel_tool()) {
			_tp_pencil_segment(p_cam, tp_last, mouse_pos);
			tp_last = mouse_pos;
		} else if (tp_painting) {
			if (!tp_moved) {
				tp_moved = true;
				_tp_dab(tp_last, tp_pressure, mouse_pos - tp_last); // (the first dab: with the pen's pressure now)
				const float spacing = dock && dock->tp_spacing ? MAX(1.0f, (float)dock->tp_spacing->get_value()) : 15.0f;
				tp_left = MAX(1.0f, tp_radius * spacing * 0.01f);
			}
			_tp_stroke_to(mouse_pos, tp_pressure);
		}
		update_overlays();
		return tp_painting ? AFTER_GUI_INPUT_STOP : AFTER_GUI_INPUT_PASS;
	}
	return AFTER_GUI_INPUT_PASS;
}

// ------------------------------------------------------------------ drawing

void HewnEditorPlugin::_draw_tpaint(Control *p_overlay, Camera3D *p_cam) {
	if (!dock) {
		return;
	}
	const float es = EditorInterface::get_singleton()->get_editor_scale();
	_tp_grid_update(p_cam);
	if (tp_new_pending) {
		draw_header(p_overlay, p_overlay->get_theme_default_font(), tp_status());
		return;
	}
	_tp_load_stamp();
	// the stencil: its picture where it lies, see-through
	if (_tp_brush_tool() && dock->tp_stencil_btn && dock->tp_stencil_btn->is_pressed() && tp_stencil_w > 0) {
		Ref<Texture2D> st = dock->tp_stencil->get_edited_resource();
		if (!tp_stencil_placed) {
			const Vector2 sz = p_overlay->get_size();
			tp_stencil_pos = sz * 0.5f;
			tp_stencil_scale = MIN(sz.x * 0.6f / tp_stencil_w, sz.y * 0.6f / tp_stencil_h);
			tp_stencil_angle = 0.0f;
			tp_stencil_placed = true;
		}
		if (st.is_valid()) {
			const float op = dock->tp_stencil_opacity ? (float)dock->tp_stencil_opacity->get_value() : 0.5f;
			p_overlay->draw_set_transform(tp_stencil_pos, tp_stencil_angle, Vector2(tp_stencil_scale, tp_stencil_scale));
			const Vector2 half(tp_stencil_w * 0.5f, tp_stencil_h * 0.5f);
			p_overlay->draw_texture_rect(st, Rect2(-half, half * 2.0f), false, Color(1, 1, 1, op));
			p_overlay->draw_rect(Rect2(-half, half * 2.0f), Color(1, 1, 1, 0.35f), false, 1.0f / tp_stencil_scale);
			p_overlay->draw_set_transform(Vector2(), 0.0f, Vector2(1, 1));
		}
	}
	// the brush
	if (tp_line) {
		const Vector2 from = line_origin(p_cam, tp_line_from, mouse_pos, tp_has_anchor, tp_anchor);
		p_overlay->draw_line(from, mouse_pos, Color(0, 0, 0, 0.7f), 3 * es, true);
		p_overlay->draw_line(from, mouse_pos, Color(1, 1, 1, 0.95f), es, true);
	}
	const bool show_cursor = !tp_stencil_drag && !Input::get_singleton()->is_mouse_button_pressed(MOUSE_BUTTON_RIGHT) &&
			Input::get_singleton()->get_mouse_mode() != Input::MOUSE_MODE_CAPTURED;
	if (show_cursor && tp_tool != 4 && dock->tp_symmetry_axes()) {
		const Vector2 at = tp_resizing ? tp_resize_at : mouse_pos;
		const auto mirrors = _tp_mirrors();
		for (size_t i = 1; i < mirrors.size(); ++i) {
			int si, tri;
			Vector3 b;
			if (!_tp_hit(p_cam, at, si, tri, b, mirrors[i])) {
				continue;
			}
			const auto &s = tp_surf[si];
			const Vector3 hit = s.pos[s.idx[tri * 3]] * b.x + s.pos[s.idx[tri * 3 + 1]] * b.y + s.pos[s.idx[tri * 3 + 2]] * b.z;
			if (p_cam->is_position_behind(hit)) {
				continue;
			}
			const Vector2 point = p_cam->unproject_position(hit);
			if (!point.is_finite() || point.distance_squared_to(at) < 4.f) {
				continue;
			}
			p_overlay->draw_arc(point, 4.f * es, 0.f, (float)Math::TAU, 24, Color(0, 0, 0, 0.6f), 3.f * es, true);
			p_overlay->draw_arc(point, 4.f * es, 0.f, (float)Math::TAU, 24, Color(1, 1, 1, 0.85f), es, true);
		}
	}
	if (_tp_brush_tool() && show_cursor) {
		const Vector2 at = tp_resizing ? tp_resize_at : mouse_pos;
		const Color ring = tp_tool == 1 ? Color(1.0f, 0.55f, 0.55f, 0.9f) : tp_tool == 2 ? Color(0.6f, 0.85f, 1.0f, 0.9f) : Color(1, 1, 1, 0.9f);
		p_overlay->draw_arc(at, tp_radius + 1.0f, 0.0f, (float)Math::TAU, 64, Color(0, 0, 0, 0.6f), 1.0f, true);
		p_overlay->draw_arc(at, tp_radius, 0.0f, (float)Math::TAU, 64, ring, 1.0f, true);
		const float inner = tp_radius * tp_strength;
		if (inner > 2.0f && inner < tp_radius - 1.0f) {
			p_overlay->draw_arc(at, inner, 0.0f, (float)Math::TAU, 48, Color(ring.r, ring.g, ring.b, 0.35f), 1.0f, true);
		}
		if (tp_stamp_w > 0) {
			const float a = dock->tp_angle ? (float)dock->tp_angle->get_value() * (float)Math::PI / 180.0f : 0.0f;
			const Vector2 c[4] = { Vector2(-1, -1), Vector2(1, -1), Vector2(1, 1), Vector2(-1, 1) };
			for (int i = 0; i < 4; i++) {
				p_overlay->draw_line(at + (c[i] * tp_radius).rotated(a), at + (c[(i + 1) % 4] * tp_radius).rotated(a), Color(ring.r, ring.g, ring.b, 0.4f), 1.0f, true);
			}
		}
		if (tp_resizing) {
			Ref<Font> font = p_overlay->get_theme_default_font();
			const String txt = tp_resize_strength ? vformat(T("Strength %.2f"), tp_strength) : vformat(T("Radius %d px"), (int)tp_radius);
			p_overlay->draw_string(font, at + Vector2(tp_radius + 8.0f * es, 4.0f * es), txt, HORIZONTAL_ALIGNMENT_LEFT, -1, p_overlay->get_theme_default_font_size(), Color(1, 1, 1));
		}
	}
	draw_header(p_overlay, p_overlay->get_theme_default_font(), tp_status());
}

// ------------------------------------------------------------------ the menu

void HewnEditorPlugin::_tp_new(int p_surface) {
	if (p_surface < 0 || p_surface >= (int)tp_surf.size()) {
		return;
	}
	const int previous = tp_surf[p_surface].target;
	if (previous >= 0 && !_tp_save(previous)) {
		return;
	}
	if (_tp_prepare(true, true, p_surface)) {
		tp_new_pending = false;
	} else if (EditorToaster *t = EditorInterface::get_singleton()->get_editor_toaster()) {
		t->push_toast(T("Texture Paint: check the selected texture slot and UVs on this surface"), EditorToaster::SEVERITY_WARNING);
	}
}

void HewnEditorPlugin::tp_menu(int p_id) {
	tp_new_pending = false;
	switch (p_id) {
		case 0:
			tp_save_all();
			break;
		case 1:
		case 2: {
			// the whole picture: filled with the color / cleared (a Detail layer see-through, the albedo as loaded)
			if (!dock->tp_mask || !_tp_prepare(true)) {
				return;
			}
			std::vector<int> done;
			const Color col = dock && dock->tp_color ? dock->tp_color->get_pick_color() : Color(0, 0, 0);
			tp_stroke.clear();
			for (const HwPaintSurface &ps : tp_surf) {
				if (ps.target < 0 || std::find(done.begin(), done.end(), ps.target) != done.end()) {
					continue;
				}
				done.push_back(ps.target);
				HwPaintTexture &t = tp_tex[ps.target];
				if (!t.layered && (t.source_hash.is_empty() || !paint_in_place(t.path, dock->tp_mask))) {
					continue;
				}
				const int tx = (t.w + 63) / 64, ty = (t.h + 63) / 64;
				for (int i = 0; i < tx * ty; i++) {
					_tp_tile(ps.target, i);
				}
				const bool detail = t.detail;
				for (size_t i = 0; i < t.px.size(); i += 4) {
					for (int k = 0; k < 4; ++k) {
						if (!(dock->tp_mask & (1 << k))) {
							continue;
						}
						if (p_id == 1) {
							t.px[i + k] = (uint8_t)CLAMP((int)std::lround(col[k] * 255.0f), 0, 255);
						} else if (!detail) {
							t.px[i + k] = t.layered ? 0 : t.orig[i + k];
						} else if (k == 3) {
							t.px[i + k] = 0;
						}
					}
				}
				t.dirty = t.unsaved = true;
			}
			const int was = tp_tool;
			tp_tool = 3;
			_tp_stroke_end();
			tp_tool = was;
		} break;
		case 3:
			for (const HwPaintSurface &ps : tp_surf) {
				if (ps.target >= 0 && tp_tex[ps.target].texture.is_valid()) {
					EditorInterface::get_singleton()->get_inspector()->call_deferred("edit", tp_tex[ps.target].texture);
					break;
				}
			}
			break;
		case 5: {
			_tp_stroke_end();
			MeshInstance3D *mi = tp_mesh();
			if (!mi || mi->get_mesh().is_null() || dock->_tp_property().is_empty() || mi->get_mesh()->get_surface_count() == 0) {
				break;
			}
			const Ref<Material> first = mi->get_active_material(0);
			for (int i = 1; i < mi->get_mesh()->get_surface_count(); i++) {
				if (mi->get_active_material(i) != first) {
					tp_new_pending = true;
					break;
				}
			}
			if (!tp_new_pending) {
				_tp_new(0);
			}
		} break;
		case 4:
			tp_stencil_placed = false;
			break;
		default:
			break;
	}
	update_overlays();
}

// ------------------------------------------------------------------ the header

void HewnDock::build_tpaint_bar() {
	Ref<Theme> et = EditorInterface::get_singleton()->get_editor_theme();
	const float es = EditorInterface::get_singleton()->get_editor_scale();
	const Color base = et->has_color("dark_color_1", "Editor") ? et->get_color("dark_color_1", "Editor") : Color(0.1f, 0.11f, 0.13f);
	auto styled = [&](PanelContainer *p) {
		Ref<StyleBoxFlat> sb;
		sb.instantiate();
		sb->set_bg_color(base);
		sb->set_corner_radius_all(4);
		sb->set_content_margin(SIDE_LEFT, 2);
		sb->set_content_margin(SIDE_RIGHT, 2);
		p->add_theme_stylebox_override("panel", sb);
		HBoxContainer *h = memnew(HBoxContainer);
		h->add_theme_constant_override("separation", 2);
		p->add_child(h);
		p->hide();
		return h;
	};
	int at = elements_block ? elements_block->get_index() + 1 : 1;
	auto row1 = [&]() {
		PanelContainer *p = memnew(PanelContainer);
		HBoxContainer *h = styled(p);
		toolbar->add_child(p);
		toolbar->move_child(p, at++);
		tp_row1_blocks.push_back(p);
		return h;
	};
	// Bits follow tp_tool's order.
	constexpr int draw = 1 << 0, normal = 1 << 6, brush = normal | draw | (1 << 1) | (1 << 2), fill = 1 << 3, eyedropper = 1 << 4, pencil = 1 << 5;
	auto row2 = [&](int tools) {
		PanelContainer *p = memnew(PanelContainer);
		HBoxContainer *h = styled(p);
		paint_row->add_child(p);
		tp_blocks.emplace_back(p, tools);
		return h;
	};
	auto label = [&](Container *p_box, const String &p_text) {
		Label *l = memnew(Label);
		l->set_text(p_text);
		l->add_theme_color_override("font_color", Color(0.75f, 0.75f, 0.75f));
		p_box->add_child(l);
		return l;
	};
	auto field = [&](Container *p_box, double p_min, double p_max, double p_step, double p_value, const String &p_tip, bool p_int = false) {
		HewnDragField *f = memnew(HewnDragField);
		f->setup(p_min, p_max, p_step, p_int, p_value);
		f->set_custom_minimum_size(Vector2(52 * es, 0));
		f->set_tooltip_text(p_tip);
		p_box->add_child(f);
		return f;
	};
	auto option = [&](Container *p_box, const std::vector<String> &p_items, const String &p_tip) {
		OptionButton *o = memnew(OptionButton);
		for (const String &it : p_items) {
			o->add_item(it);
		}
		o->set_flat(true);
		o->set_fit_to_longest_item(false);
		o->set_tooltip_text(p_tip);
		p_box->add_child(o);
		return o;
	};
	auto check = [&](Container *p_box, const String &p_text, bool p_on) {
		CheckBox *c = memnew(CheckBox);
		c->set_text(p_text);
		c->set_pressed(p_on);
		c->connect("toggled", callable_mp(this, &HewnDock::_on_tp_changed).unbind(1));
		p_box->add_child(c);
		return c;
	};
	auto popup = [&](HBoxContainer *p_block, const String &p_text, const String &p_tip, const String &p_name) {
		PopupPanel *pp = memnew(PopupPanel);
		VBoxContainer *box = memnew(VBoxContainer);
		pp->add_child(box);
		paint_row->add_child(pp);
		Button *b = memnew(Button);
		b->set_text(T(p_text) + String(" ") + String::chr(0x25BE));
		b->set_flat(true);
		b->set_tooltip_text(p_tip);
		b->set_name(p_name);
		b->connect("pressed", callable_mp(this, &HewnDock::_popup_under).bind(pp, b));
		p_block->add_child(b);
		popup_opener(b, pp);
		return box;
	};
	auto picker = [&](Container *p_box, const String &p_type, const String &p_tip) {
		EditorResourcePicker *rp = memnew(EditorResourcePicker);
		rp->set_base_type(p_type);
		rp->set_custom_minimum_size(Vector2(180 * es, 0));
		rp->set_tooltip_text(p_tip);
		rp->connect("resource_changed", callable_mp(this, &HewnDock::_on_tp_changed).unbind(1));
		p_box->add_child(rp);
		return rp;
	};
	// the first row: what is painted
	HBoxContainer *wb = row1();
	tp_into = option(wb, {}, "Texture to paint on the material under the brush");
	tp_into->set_auto_translate_mode(Node::AUTO_TRANSLATE_MODE_DISABLED);
	tp_into->set_clip_text(true);
	tp_into->set_custom_minimum_size(Vector2(134 * es, 0));
	tp_into->set_name("TPInto");
	tp_into->connect("item_selected", callable_mp(this, &HewnDock::_on_tp_target).bind(-1).unbind(1));
	tp_uv = option(wb, { "UV1", "UV2", "Auto" }, "Auto follows the material. For shaders select the UV used by the sampler.");
	tp_uv->select(2);
	tp_uv->set_name("TPUV");
	tp_uv->connect("item_selected", callable_mp(this, &HewnDock::_on_tp_target));
	_paint_channel_buttons(row1(), true);
	tp_preview = option(row1(), { "Material", "Texture", "R", "G", "B", "A", "Relief" }, "Preview the material, texture, channel or relief");
	tp_preview->set_name("TPPreview");
	tp_preview->connect("item_selected", callable_mp(this, &HewnDock::_on_tp_preview));
	HBoxContainer *sb2 = row1();
	Button *create = memnew(Button);
	create->set_name("TPNew");
	create->set_text(T("New"));
	create->set_tooltip_text(T("Create a new texture for the active layer"));
	create->connect("pressed", callable_mp(this, &HewnDock::_on_tp_menu).bind(5));
	sb2->add_child(create);
	tp_width = field(sb2, 1, 8192, 1, 1024, T("Width"), true);
	tp_width->set_name("TPWidth");
	label(sb2, String::chr(0xD7));
	tp_height = field(sb2, 1, 8192, 1, 1024, T("Height"), true);
	tp_height->set_name("TPHeight");
	tp_format = option(sb2, { "WebP", "PNG" }, "New textures use lossless compression");
	tp_format->set_name("TPFormat");
	const Ref<EditorSettings> settings = EditorInterface::get_singleton()->get_editor_settings();
	if (settings.is_valid() && String(settings->get_project_metadata("hewn", "texture_format", ".webp")) == ".png") {
		tp_format->select(1);
	}
	tp_format->connect("item_selected", callable_mp(this, &HewnDock::_on_tp_format));
	tp_grid = memnew(Button);
	tp_grid->set_name("TPGrid");
	tp_grid->set_text(T("Pixel Grid"));
	tp_grid->set_toggle_mode(true);
	tp_grid->set_pressed(true);
	tp_grid->connect("pressed", callable_mp(this, &HewnDock::_on_tp_changed));
	row1()->add_child(tp_grid);
	HBoxContainer *sym = row1();
	TextureRect *mirror = memnew(TextureRect);
	mirror->set_texture(icon("symmetry"));
	mirror->set_stretch_mode(TextureRect::STRETCH_KEEP_CENTERED);
	mirror->set_tooltip_text(T("Mirror strokes across the local axes through the object origin"));
	sym->add_child(mirror);
	for (int axis = 0; axis < 3; ++axis) {
		Button *b = memnew(Button);
		const String letter = String::chr('X' + axis);
		b->set_name("TPSymmetry" + letter);
		b->set_text(letter);
		b->set_toggle_mode(true);
		b->set_flat(true);
		b->set_focus_mode(Control::FOCUS_NONE);
		b->set_tooltip_text(T("Symmetry " + letter));
		b->connect("toggled", callable_mp(this, &HewnDock::_on_tp_changed).unbind(1));
		sym->add_child(b);
		tp_symmetry[axis] = b;
	}
	HBoxContainer *ob = row1();
	VBoxContainer *ov = popup(ob, "Options", "", "TPOptions");
	tp_occlude = check(ov, T("Only what is seen (not through the mesh)"), true);
	tp_backfaces = check(ov, T("Faces turned away too"), false);
	GridContainer *grid_settings = memnew(GridContainer);
	grid_settings->set_columns(3);
	ov->add_child(grid_settings);
	auto grid_slider = [&](const String &p_name, const String &p_text, double p_min, double p_max, double p_step, double p_default, const String &p_suffix) {
		label(grid_settings, p_text);
		HSlider *slider = memnew(HSlider);
		slider->set_name(p_name);
		slider->set_min(p_min);
		slider->set_max(p_max);
		slider->set_step(p_step);
		slider->set_value(p_default);
		slider->set_custom_minimum_size(Vector2(110 * es, 0));
		slider->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		grid_settings->add_child(slider);
		SpinBox *number = memnew(SpinBox);
		number->set_suffix(p_suffix);
		number->set_custom_minimum_size(Vector2(96 * es, 0));
		grid_settings->add_child(number);
		slider->share(number);
		slider->connect("value_changed", callable_mp(this, &HewnDock::_on_tp_changed).unbind(1));
		return slider;
	};
	tp_grid_width = grid_slider("TPGridWidth", T("Grid line width"), 0.1, 2.0, 0.05, 0.65, "px");
	tp_grid_opacity = grid_slider("TPGridOpacity", T("Grid opacity"), 0, 100, 1, 50, "%");
	HBoxContainer *mb = row1();
	tp_menu = memnew(MenuButton);
	tp_menu->set_name("TPMenu");
	tp_menu->set_text(T("Texture") + String(" ") + String::chr(0x25BE));
	tp_menu->set_flat(true);
	PopupMenu *pm = tp_menu->get_popup();
	pm->add_item("Save the Pictures", 0);
	pm->add_separator();
	pm->add_item("Fill the Picture", 1);
	pm->add_item("Clear the Picture", 2);
	pm->add_separator();
	pm->add_item("Show the Texture", 3);
	pm->add_item("Stencil to the Middle", 4);
	pm->connect("id_pressed", callable_mp(this, &HewnDock::_on_tp_menu));
	mb->add_child(tp_menu);
	// the second row: the brush
	tp_normalize = check(row2(1 << 2), T("Normalize"), false);
	tp_normalize->set_name("TPNormalize");
	HBoxContainer *nb = row2(normal);
	tp_normal_mode = option(nb, { "Height", "Direction", "Stroke Direction", "Pen Tilt", "Normal Stamp" }, "Normal Brush");
	tp_normal_mode->set_name("TPNormalMode");
	tp_normal_mode->connect("item_selected", callable_mp(this, &HewnDock::_on_tp_changed).unbind(1));
	tp_normal_invert = check(nb, T("Invert"), false);
	tp_normal_invert->set_name("TPNormalInvert");
	HBoxContainer *max_box = memnew(HBoxContainer);
	nb->add_child(max_box);
	label(max_box, T("Max Angle"));
	tp_normal_max = field(max_box, 0, 90, 1, 45, T("Max Angle"), true);
	tp_normal_max->set_name("TPNormalMax");
	tp_normal_pixel = check(nb, T("1 Pixel"), false);
	tp_normal_pixel->set_name("TPNormalPixel");
	HBoxContainer *dir = row2(normal);
	tp_direction_box = Object::cast_to<Control>(dir->get_parent());
	VBoxContainer *ball = popup(dir, "Sphere", "Normal direction", "TPNormalBallMenu");
	ball->get_parent()->connect("about_to_popup", callable_mp(this, &HewnDock::_tp_ball_sync));
	TextureRect *disk = memnew(TextureRect);
	disk->set_expand_mode(TextureRect::EXPAND_IGNORE_SIZE);
	disk->set_custom_minimum_size(Vector2(190, 190) * es);
	disk->set_h_size_flags(Control::SIZE_SHRINK_CENTER);
	Ref<Image> img = Image::create_empty(256, 256, false, Image::FORMAT_RGBA8);
	for (int y = 0; y < 256; ++y) {
		for (int x = 0; x < 256; ++x) {
			const Vector2 xy = Vector2(x - 127.5f, 127.5f - y) / 127.5f;
			if (xy.length_squared() <= 1) {
				img->set_pixel(x, y, hw_normal::encode(Vector3(xy.x, xy.y, Math::sqrt(1.f - xy.length_squared()))));
			}
		}
	}
	disk->set_texture(ImageTexture::create_from_image(img));
	ball->add_child(disk);
	tp_normal_ball = memnew(Control);
	tp_normal_ball->set_name("TPNormalBall");
	disk->add_child(tp_normal_ball);
	tp_normal_ball->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
	tp_normal_ball->connect("draw", callable_mp(this, &HewnDock::_tp_ball_draw));
	tp_normal_ball->connect("gui_input", callable_mp(this, &HewnDock::_tp_ball_input));
	HBoxContainer *angles = memnew(HBoxContainer);
	ball->add_child(angles);
	label(angles, T("Angle"));
	tp_normal_angle = field(angles, 0, 90, 1, 0, T("Angle"));
	label(angles, T("Azimuth"));
	tp_azimuth = field(angles, -180, 180, 1, 0, T("Azimuth"));
	for (auto *f : { tp_normal_angle, tp_azimuth }) {
		f->connect("value_changed", callable_mp(this, &HewnDock::_tp_ball_angles));
	}
	Button *reset = memnew(Button);
	reset->set_text(T("Flat Normal"));
	reset->connect("pressed", callable_mp(this, &HewnDock::_tp_ball_reset));
	ball->add_child(reset);
	HBoxContainer *cb = row2(draw | fill | pencil | eyedropper | normal);
	tp_colors_box = Object::cast_to<Control>(cb->get_parent());
	PanelContainer *pair = memnew(PanelContainer);
	{
		Ref<StyleBoxEmpty> ps;
		ps.instantiate();
		ps->set_content_margin_all(0);
		pair->add_theme_stylebox_override("panel", ps);
	}
	pair->set_v_size_flags(Control::SIZE_SHRINK_CENTER);
	HBoxContainer *ph = memnew(HBoxContainer);
	ph->add_theme_constant_override("separation", 0);
	pair->add_child(ph);
	cb->add_child(pair);
	auto swatch = [&](const String &p_name, const Color &p_color, const String &p_tip) {
		ColorPickerButton *c = memnew(ColorPickerButton);
		c->set_name(p_name);
		c->set_pick_color(p_color);
		c->set_flat(true);
		Ref<StyleBoxEmpty> none;
		none.instantiate();
		none->set_content_margin_all(0);
		for (const char *st : { "normal", "hover", "pressed", "focus", "disabled", "hover_pressed" }) {
			c->add_theme_stylebox_override(st, none);
		}
		c->set_custom_minimum_size(Vector2(26 * es, 18 * es));
		c->set_tooltip_text(p_tip);
		ph->add_child(c);
		return c;
	};
	tp_color = swatch("TPColor", Color(0, 0, 0), "Color (X: swap)");
	tp_color->connect("color_changed", callable_mp(this, &HewnDock::_tp_ball_sync).unbind(1));
	tp_color2 = swatch("TPColor2", Color(1, 1, 1), "Second color (X: swap)");
	Button *rs = memnew(Button);
	rs->set_flat(true);
	rs->set_button_icon(icon("Reload"));
	rs->set_tooltip_text("Black and white (D)");
	rs->set_theme_type_variation("FlatMenuButton");
	rs->connect("pressed", callable_mp(this, &HewnDock::_on_tp_reset));
	cb->add_child(rs);
	palette_button(cb, "TPPalette");
	HBoxContainer *br = row2(brush);
	label(br, T("Radius"));
	tp_radius_field = field(br, 1, 2000, 1, 30, "Brush radius (pixels)", true);
	tp_radius_field->set_name("TPRadius");
	tp_radius_field->connect("value_changed", callable_mp(this, &HewnDock::_on_tp_radius));
	br = row2(brush | fill);
	label(br, T("Strength"));
	tp_strength_field = field(br, 0.01, 1, 0.01, 1.0, "");
	tp_strength_field->set_name("TPStrength");
	tp_strength_field->connect("value_changed", callable_mp(this, &HewnDock::_on_tp_strength));
	br = row2(brush);
	VBoxContainer *fv = popup(br, "Falloff", "", "TPFalloffMenu");
	label(fv, T("Falloff"));
	tp_falloff = option(fv, { "Smooth", "Sphere", "Root", "Sharp", "Linear", "Constant", "Custom Curve" }, "");
	tp_falloff->connect("item_selected", callable_mp(this, &HewnDock::_on_tp_changed).unbind(1));
	tp_falloff_curve = picker(fv, "Curve", "Custom falloff: x the distance from the middle (0) to the edge (1), y the strength");
	tp_falloff_curve->hide();
	// the pen
	VBoxContainer *pv = popup(br, "Pen", "The pen's pressure, tilt and speed", "TPPen");
	label(pv, T("Pressure"));
	tp_pr_size = check(pv, T("Size"), false);
	tp_pr_strength = check(pv, T("Strength"), true);
	label(pv, T("Pressure curve (empty: straight)"));
	tp_pr_curve = picker(pv, "Curve", "");
	label(pv, T("Tilt"));
	tp_tilt_turn = check(pv, T("Turns the stamp"), false);
	tp_tilt_flat = check(pv, T("Flattens the stamp"), false);
	label(pv, T("Speed (faster: less)"));
	tp_speed_size = check(pv, T("Size"), false);
	tp_speed_strength = check(pv, T("Strength"), false);
	HBoxContainer *sfr = memnew(HBoxContainer);
	pv->add_child(sfr);
	label(sfr, T("Fastest (px/s)"));
	tp_speed_full = field(sfr, 50, 20000, 10, 2000, "");
	// the stamp
	VBoxContainer *sv = popup(br, "Stamp", "A picture as the brush's tip, its spacing and its chance", "TPStamp");
	label(sv, T("Stamp picture"));
	tp_stamp = picker(sv, "Texture2D", "");
	tp_stamp->set_name("TPStampPicture");
	tp_normal_stamp = picker(sv, "Texture2D", T("Normal Stamp"));
	tp_normal_stamp->set_name("TPNormalStamp");
	tp_stamp_colors = check(sv, T("Its own colors"), false);
	tp_follow = check(sv, T("Turns along the stroke"), false);
	GridContainer *sg = memnew(GridContainer);
	sg->set_columns(2);
	sv->add_child(sg);
	label(sg, T("Spacing (%)"));
	tp_spacing = field(sg, 1, 500, 1, 15, "", true);
	label(sg, T("Angle"));
	tp_angle = field(sg, -360, 360, 1, 0, "");
	label(sg, T("Random angle"));
	tp_rand_angle = field(sg, 0, 180, 1, 0, "");
	label(sg, T("Scatter (%)"));
	tp_scatter = field(sg, 0, 300, 1, 0, "", true);
	label(sg, T("Random size (%)"));
	tp_rand_size = field(sg, 0, 100, 1, 0, "", true);
	label(sg, T("Random strength (%)"));
	tp_rand_strength = field(sg, 0, 100, 1, 0, "", true);
	HBoxContainer *region = row2(fill);
	tp_region = option(region, { T("Triangle"), T("Face"), T("UV Island"), T("Linked Geometry"), T("By Color") }, "");
	tp_region->set_name("TPRegion");
	tp_region->select(TP_ISLAND);
	tp_region->connect("item_selected", callable_mp(this, &HewnDock::_on_tp_changed).unbind(1));
	region = row2(fill);
	tp_pad_box = Object::cast_to<Control>(region->get_parent());
	label(region, T("Padding"));
	tp_padding = field(region, 0, 16, 1, 0, T("Extend fill beyond the UV boundary (pixels)"), true);
	tp_padding->set_name("TPPadding");
	HBoxContainer *flood = row2(fill);
	tp_flood_box = Object::cast_to<Control>(flood->get_parent());
	label(flood, T("Threshold"));
	tp_threshold = field(flood, 0, 255, 1, 0, T("Maximum difference per channel (0-255)"), true);
	tp_threshold->set_name("TPThreshold");
	tp_contiguous = check(flood, T("Contiguous"), true);
	tp_contiguous->set_name("TPContiguous");
	tp_include_alpha = check(flood, T("Include Alpha"), true);
	tp_antialias = check(flood, T("Anti-aliasing"), false);
	HBoxContainer *bb = row2(draw);
	tp_blend = option(bb, { "Mix", "Add", "Subtract", "Multiply", "Lighten", "Darken" }, "");
	tp_blend->set_name("TPBlend");
	// the stencil
	HBoxContainer *stb = row2(brush);
	tp_stencil_btn = memnew(Button);
	tp_stencil_btn->set_flat(true);
	tp_stencil_btn->set_toggle_mode(true);
	tp_stencil_btn->set_button_icon(icon("tp_stencil"));
	tp_stencil_btn->set_tooltip_text("Stencil: a picture over the view, painted onto the mesh where the brush goes (Alt+RMB: move, Alt+Shift+RMB: scale, Alt+Ctrl+RMB: turn)");
	tp_stencil_btn->set_name("TPStencilOn");
	tp_stencil_btn->set_theme_type_variation("FlatMenuButton");
	tp_stencil_btn->connect("toggled", callable_mp(this, &HewnDock::_on_tp_changed).unbind(1));
	stb->add_child(tp_stencil_btn);
	VBoxContainer *stv = popup(stb, "Stencil", "", "TPStencilMenu");
	label(stv, T("Stencil picture"));
	tp_stencil = picker(stv, "Texture2D", "");
	tp_stencil->set_name("TPStencilPicture");
	HBoxContainer *sor = memnew(HBoxContainer);
	stv->add_child(sor);
	label(sor, T("Opacity"));
	tp_stencil_opacity = field(sor, 0, 1, 0.01, 0.5, "How see-through it is drawn (not how it paints)");
	tp_stencil_opacity->connect("value_changed", callable_mp(this, &HewnDock::_on_tp_changed).unbind(1));
}

void HewnDock::sync_tpaint_bar() {
	const bool on = plugin && plugin->tpaint && paint_bar_shown && !toolbar_folded;
	for (Control *c : tp_row1_blocks) {
		c->set_visible(on);
	}
	for (const auto &block : tp_blocks) {
		block.first->set_visible(on && (block.second & (1 << plugin->tp_tool)));
	}
	if (on && tp_normal_mode) {
		const int mode = tp_normal_mode->get_selected();
		const bool normal = plugin->tp_tool == 6;
		const bool stamp = normal && mode == TN_STAMP;
		tp_normal_pixel->set_visible(mode != TN_HEIGHT && mode != TN_STAMP);
		Object::cast_to<Control>(tp_normal_max->get_parent())->set_visible(mode == TN_HEIGHT || mode == TN_MOTION || mode == TN_TILT);
		tp_normal_invert->set_visible(mode == TN_HEIGHT);
		tp_stamp->set_visible(!stamp);
		tp_normal_stamp->set_visible(stamp);
		tp_stamp_colors->set_visible(!normal);
		if (normal) {
			tp_direction_box->set_visible(mode == TN_DIRECTION);
			tp_colors_box->set_visible(mode == TN_DIRECTION);
			if (plugin->_tp_pixel_tool()) {
				for (const auto &block : tp_blocks) {
					if (block.second & 1 && block.first != tp_colors_box) {
						block.first->hide();
					}
				}
			}
		}
		Object::cast_to<Control>(tp_channels[0]->get_parent()->get_parent())->set_visible(!normal && !(plugin->tp_tool == 2 && tp_normalize->is_pressed()));
	}
	if (on && plugin->tp_tool == 3 && tp_region) {
		const bool by_color = tp_region->get_selected() == TP_COLOR;
		tp_flood_box->set_visible(by_color);
		tp_pad_box->set_visible(!by_color);
	}
	if (tp_uv && tp_into) {
		const String prop = _tp_property();
		const bool shader = prop.begins_with("shader_parameter/");
		tp_uv->set_visible(shader || prop == "detail_albedo" || prop == "detail_normal");
		tp_uv->set_item_disabled(2, shader);
		if (shader && tp_uv->get_selected() == 2) {
			tp_uv->select(0);
		}
	}
	if (tp_falloff_curve && tp_falloff) {
		tp_falloff_curve->set_visible(tp_falloff->get_selected() == 6);
	}
	if (tp_radius_field && plugin) {
		tp_radius_field->set_value_no_signal(plugin->tp_radius);
		tp_strength_field->set_value_no_signal(plugin->tp_strength);
	}
}

void HewnDock::_tp_ball_draw() {
	const Vector3 n = hw_normal::decode(tp_color->get_pick_color());
	const Vector2 r = tp_normal_ball->get_size() * 0.5f;
	const Vector2 p = r + Vector2(n.x, -n.y) * r;
	tp_normal_ball->draw_circle(p, r.x * 0.06f, Color(0, 0, 0), false, 4.f, true);
	tp_normal_ball->draw_circle(p, r.x * 0.06f, Color(1, 1, 1), false, 2.f, true);
}

void HewnDock::_tp_ball_input(const Ref<InputEvent> &event) {
	Ref<InputEventMouseButton> mb = event;
	Ref<InputEventMouseMotion> mm = event;
	Vector2 p;
	if (mb.is_valid() && mb->is_pressed() && mb->get_button_index() == MOUSE_BUTTON_LEFT) {
		p = mb->get_position();
	} else if (mm.is_valid() && mm->get_button_mask().has_flag(MOUSE_BUTTON_MASK_LEFT)) {
		p = mm->get_position();
	} else {
		return;
	}
	const Vector2 xy = (p * 2.f / tp_normal_ball->get_size() - Vector2(1, 1)).limit_length();
	_tp_set_normal(Vector3(xy.x, -xy.y, Math::sqrt(MAX(0.f, 1.f - xy.length_squared()))));
	_tp_ball_sync();
}

void HewnDock::_tp_set_normal(Vector3 n) {
	Color c = hw_normal::encode(n);
	c.a = tp_color->get_pick_color().a;
	tp_color->set_pick_color(c);
	tp_normal_ball->queue_redraw();
}

void HewnDock::_tp_ball_sync() {
	const Vector3 n = hw_normal::decode(tp_color->get_pick_color());
	tp_normal_angle->set_value_no_signal(Math::rad_to_deg(Math::acos(n.z)));
	tp_azimuth->set_value_no_signal(Math::rad_to_deg(Vector2(n.x, n.y).angle()));
	tp_normal_ball->queue_redraw();
}

void HewnDock::_tp_ball_angles(double) {
	const float a = Math::deg_to_rad(tp_normal_angle->get_value());
	const float b = Math::deg_to_rad(tp_azimuth->get_value());
	_tp_set_normal(Vector3(Math::cos(b) * Math::sin(a), Math::sin(b) * Math::sin(a), Math::cos(a)));
}

void HewnDock::_tp_ball_reset() {
	_tp_set_normal(Vector3(0, 0, 1));
	_tp_ball_sync();
}

int HewnDock::tp_symmetry_axes() const {
	int axes = 0;
	for (int axis = 0; axis < 3; ++axis) {
		if (tp_symmetry[axis] && tp_symmetry[axis]->is_pressed()) {
			axes |= 1 << axis;
		}
	}
	return axes;
}

void HewnDock::_on_tp_format(int index) {
	tp_format->select(index);
	const Ref<EditorSettings> settings = EditorInterface::get_singleton()->get_editor_settings();
	if (settings.is_valid()) {
		settings->set_project_metadata("hewn", "texture_format", picture_extension(index));
	}
}

void HewnDock::_on_tp_changed() {
	sync_tpaint_bar();
	if (tp_falloff_curve && tp_falloff && tp_falloff->get_selected() == 6 && Ref<Curve>(tp_falloff_curve->get_edited_resource()).is_null()) {
		Ref<Curve> c;
		c.instantiate();
		c->add_point(Vector2(0, 1));
		c->add_point(Vector2(1, 0));
		tp_falloff_curve->set_edited_resource(c);
	}
	if (plugin) {
		plugin->update_overlays();
	}
}

void HewnDock::_on_tp_mask(bool, int index) {
	const bool solo = Input::get_singleton()->is_key_pressed(KEY_CTRL) || Input::get_singleton()->is_key_pressed(KEY_META);
	const int previous = tp_mask;
	tp_mask = 0;
	for (int k = 0; k < 4; ++k) {
		if (solo) {
			tp_channels[k]->set_pressed_no_signal(previous == (1 << index) || k == index);
		}
		if (tp_channels[k]->is_pressed()) {
			tp_mask |= 1 << k;
		}
	}
	plugin->update_overlays();
}

void HewnDock::_on_tp_preview(int) {
	plugin->update_overlays();
}

void HewnDock::_on_tp_target(int p_unused) {
	if (p_unused == -1 && !_tp_property().begins_with("shader_parameter/")) {
		tp_uv->select(2);
	}
	sync_tpaint_bar();
	if (plugin) {
		plugin->tp_settings_changed();
	}
}

void HewnDock::_on_tp_menu(int p_id) {
	if (plugin) {
		plugin->tp_menu(p_id);
	}
}

void HewnDock::_on_tp_swap() {
	const Color a = tp_color->get_pick_color();
	tp_color->set_pick_color(tp_color2->get_pick_color());
	tp_color2->set_pick_color(a);
}

void HewnDock::_on_tp_reset() {
	tp_color->set_pick_color(Color(0, 0, 0));
	tp_color2->set_pick_color(Color(1, 1, 1));
}

void HewnDock::_on_tp_radius(double p_value) {
	if (plugin) {
		plugin->tp_radius = (float)p_value;
		plugin->update_overlays();
	}
}

void HewnDock::_on_tp_strength(double p_value) {
	if (plugin) {
		plugin->tp_strength = (float)p_value;
		plugin->update_overlays();
	}
}
