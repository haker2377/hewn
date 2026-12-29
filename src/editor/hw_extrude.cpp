// Interactive extrusion. The drag and the last-operation panel use the same world-space offset.
#include "hw_plugin_impl.h"

bool HewnEditorPlugin::_extrude_frame(Vector3 &center, Vector3 &axis) const {
	HewnMesh3D *n = get_edited();
	if (!n) return false;
	const auto &m = n->get_data();
	const auto &s = n->selection;
	const auto verts = mode == MODE_FACE ? hewn::sel::verts_of_faces(m, s.faces) :
			mode == MODE_EDGE ? hewn::sel::verts_of_edges(s.edges) : s.verts;
	const Transform3D g = n->get_global_transform();
	if (verts.empty() || g.basis.determinant() == 0) return false;
	Vector3 sum;
	for (int v : verts) sum += m.pos[v];
	center = g.xform(sum / (float)verts.size());
	if (dock->extrude_kind->get_selected() == EX_CURSOR) {
		axis = (cursor_pos - center).normalized();
		return !axis.is_zero_approx();
	}
	Vector3 normal;
	if (mode == MODE_FACE) {
		for (int f : s.faces) normal += hewn::face_normal_raw(m, m.faces[f]);
	} else {
		const auto normals = hewn::vertex_normals(m);
		for (int v : verts) normal += normals[v];
	}
	axis = g.basis.inverse().transposed().xform(normal).normalized();
	if (axis.is_zero_approx()) axis = Vector3(0, 1, 0);
	return true;
}

bool HewnEditorPlugin::_extrude_arrow(Camera3D *cam, Vector2 pos, Control *overlay) {
	Vector3 center, axis;
	if (drag == DRAG_EXTRUDE) {
		center = drag_pivot + extrude_direction * extrude_distance;
		axis = drag_axis_dir;
	} else if (!_extrude_frame(center, axis)) {
		return false;
	}
	if (cam->is_position_behind(center)) return false;
	const float scale = EditorInterface::get_singleton()->get_editor_scale();
	const Vector2 start = cam->unproject_position(center);
	const Vector3 forward = -cam->get_global_transform().basis.get_column(2).normalized();
	const float depth = cam->get_projection() == Camera3D::PROJECTION_PERSPECTIVE ?
			(center - cam->get_global_position()).dot(forward) : cam->get_size();
	const float step = MAX(0.001f, depth) * 0.01f;
	Vector2 dir = cam->unproject_position(center + axis * step) - start;
	dir = dir.length() < 0.5f ? Vector2(0, -1) : dir.normalized();
	const Vector2 tip = start + dir * (68 * scale);
	const float along = (pos - start).dot(dir);
	const bool hit = along > 9 * scale && along < 74 * scale && std::abs((pos - start).cross(dir)) < 8 * scale;
	if (overlay) {
		const Color color = hit || drag == DRAG_EXTRUDE ? Color(1, 1, 1) : Color(1, 0.72, 0.2);
		const Vector2 base = tip - dir * (14 * scale);
		const Vector2 side = dir.orthogonal() * (6 * scale);
		overlay->draw_line(start, base, color, 3 * scale, true);
		PackedVector2Array head;
		head.push_back(tip);
		head.push_back(base + side);
		head.push_back(base - side);
		overlay->draw_colored_polygon(head, color);
	}
	return hit;
}

bool HewnEditorPlugin::_width_handle(Camera3D *cam, Vector2 pos, Control *overlay) {
	HewnMesh3D *n = get_edited();
	if (!n) return false;
	const auto verts = _selected_verts();
	if (verts.empty()) return false;
	Vector3 center;
	for (int v : verts) center += n->get_data().pos[v];
	center = n->get_global_transform().xform(center / (float)verts.size());
	if (cam->is_position_behind(center)) return false;
	const Vector2 origin = cam->unproject_position(center);
	const float scale = EditorInterface::get_singleton()->get_editor_scale();
	const float radius = 32 * scale;
	const bool hit = std::abs(pos.distance_to(origin) - radius) < 6 * scale;
	if (overlay) {
		overlay->draw_arc(origin, radius, 0, Math::TAU, 64, hit ? Color(1, 1, 1) : Color(1, 0.72, 0.2), 3 * scale, true);
	}
	return hit;
}

bool HewnEditorPlugin::_selection_drag_hit(Camera3D *cam) {
	HewnMesh3D *n = get_edited();
	if (!n || press_alt) return false;
	if (drag_axis < 0) {
		if (press_shift || press_ctrl) return false;
		int v, f;
		hewn::Edge e;
		_pick_mode(cam, press_pos, mode, v, e, f);
		const auto &s = n->selection;
		auto selected = [](const auto &list, auto value) { return std::find(list.begin(), list.end(), value) != list.end(); };
		if (!(mode == MODE_FACE ? selected(s.faces, f) : mode == MODE_EDGE ? selected(s.edges, e) : selected(s.verts, v))) return false;
	}
	return true;
}

bool HewnEditorPlugin::_begin_extrude_drag(Camera3D *cam) {
	HewnMesh3D *n = get_edited();
	if (!_selection_drag_hit(cam) || !_extrude_frame(drag_pivot, drag_axis_dir)) return false;
	drag_extrude_kind = dock->extrude_kind->get_selected();
	extrude_even = dock->extrude_even->is_pressed();
	extrude_flip = mode != MODE_VERTEX && dock->extrude_flip->is_pressed();
	extrude_direction = drag_axis_dir;
	extrude_distance = 0;
	begin_edit("Extrude");
	_prepare_extrusion(n, drag_extrude_kind, extrude_even, extrude_flip);
	if (drag_verts.empty()) {
		cancel_edit();
		return false;
	}
	drag = DRAG_EXTRUDE;
	return true;
}

// Build the topology once per drag. Only vertex positions change on subsequent mouse events.
void HewnEditorPlugin::_prepare_extrusion(HewnMesh3D *n, int kind, bool even, bool flip) {
	auto &m = n->get_data();
	auto &s = n->selection;
	const int first = (int)m.faces.size();
	const Basis inv = n->get_global_transform().basis.inverse();
	auto &moved = drag_verts;
	moved.clear();
	drag_orig.clear();
	extrude_offsets.clear();
	if (mode == MODE_FACE) {
		s.faces = hewn::ops::extrude_faces(m, s.faces, 0, kind == EX_INDIVIDUAL, &moved);
	} else {
		if (!_extrude_edges_verts(m, s, 0)) return;
		moved = mode == MODE_EDGE ? hewn::sel::verts_of_edges(s.edges) : s.verts;
	}
	for (int v : moved) drag_orig.push_back(m.pos[v]);
	if (mode == MODE_FACE && (kind == EX_NORMALS || kind == EX_INDIVIDUAL)) {
		std::unordered_map<int, Vector3> normals;
		std::unordered_map<int, float> projection;
		for (int f : s.faces) {
			const auto &face = m.faces[f];
			const Vector3 raw = inv.transposed().xform(hewn::face_normal_raw(m, face));
			for (int v : face.v) normals[v] += even ? raw.normalized() : raw;
		}
		for (int v : moved) normals[v].normalize();
		if (even) {
			// Limit the correction at sharp corners as in extrude_faces.
			for (int v : moved) projection[v] = 1;
			for (int f : s.faces) {
				const auto &face = m.faces[f];
				const Vector3 normal = inv.transposed().xform(hewn::face_normal(m, face)).normalized();
				for (int v : face.v) projection[v] = MIN(projection[v], normal.dot(normals[v]));
			}
		}
		for (int v : moved) {
			const float factor = even ? MAX(0.34f, projection[v]) : 1.0f;
			extrude_offsets.push_back(inv.xform(normals[v] / factor));
		}
	}
	if (flip) {
		std::vector<int> faces;
		if (mode == MODE_FACE) faces = s.faces;
		for (int f = first; f < (int)m.faces.size(); ++f) faces.push_back(f);
		hewn::ops::flip_faces(m, faces);
	}
}

void HewnEditorPlugin::_move_extrusion(HewnMesh3D *n, Vector3 direction, float distance) {
	auto &m = n->get_data();
	const Vector3 axis = n->get_global_transform().basis.inverse().xform(direction);
	for (size_t i = 0; i < drag_verts.size(); ++i) {
		const Vector3 offset = extrude_offsets.empty() ? axis : extrude_offsets[i];
		m.pos[drag_verts[i]] = drag_orig[i] + offset * distance;
	}
	n->apply_mirror_clipping(drag_verts, drag_orig);
}

void HewnEditorPlugin::_update_extrude_drag(Camera3D *cam, bool snap) {
	HewnMesh3D *n = get_edited();
	if (!n) return;
	if (drag_extrude_kind == EX_FREE && drag_axis < 0) {
		Vector3 delta;
		if (!_drag_plane(cam, drag_pivot, cam->get_global_transform().basis.get_column(2), press_pos, mouse_pos, delta)) return;
		extrude_direction = delta.normalized();
		extrude_distance = delta.length();
	} else {
		extrude_distance = _drag_axis(cam, drag_pivot, drag_axis_dir, press_pos, mouse_pos);
	}
	const float step = dock->snap_move->get_value();
	if (snap && step > 0) extrude_distance = std::round(extrude_distance / step) * step;
	_move_extrusion(n, extrude_direction, extrude_distance);
	n->commit(true);
	update_overlays();
}

void HewnEditorPlugin::_finish_extrude_drag(bool confirm) {
	drag = DRAG_NONE;
	cancel_edit();
	if (confirm && get_edited() && !Math::is_zero_approx(extrude_distance)) {
		const String op = "extrude_tool";
		set_op_param(op, "kind", drag_extrude_kind);
		set_op_param(op, "direction", extrude_direction);
		set_op_param(op, "distance", extrude_distance);
		set_op_param(op, "even", extrude_even);
		set_op_param(op, "flip", extrude_flip);
		run_op(op);
	}
	update_overlays();
}
