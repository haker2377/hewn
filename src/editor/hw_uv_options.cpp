#include "hw_atlas_ui.h"
#include "hw_editor_util.h"
#include <godot_cpp/classes/grid_container.hpp>

using namespace godot;
using namespace hw_editor;

void HewnUVCanvas::_pin(bool on) {
	auto n = _mesh();
	if (!n || !plugin) {
		return;
	}
	auto loops = _selected_loops(n);
	if (loops.empty()) {
		return;
	}
	std::set<uint64_t> all(loops.begin(), loops.end());
	_sticky(n, _shown_faces(n), all);
	plugin->begin_edit(on ? "Pin UVs" : "Unpin UVs");
	for (uint64_t key : all) {
		int f = int(key >> 32), i = int(uint32_t(key));
		auto &face = n->get_data().faces[f];
		face.uv_pins.resize(face.size());
		if (on) {
			_set_loop_uv(n, f, i, _loop_uv(n, f, i));
			face.uv_pins[i] |= 1 << channel;
		} else {
			face.uv_pins[i] &= ~(1 << channel);
		}
	}
	n->commit(false);
	plugin->end_edit();
	queue_redraw();
}

void HewnUVCanvas::_live_unwrap(HewnMesh3D *n) {
	const auto &m = n->get_data();
	std::set<int> moved;
	for (auto &entry : xf_start) {
		int f = int(entry.first >> 32), i = int(uint32_t(entry.first));
		if (m.faces[f].pinned(i, channel)) {
			moved.insert(f);
		}
	}
	if (moved.empty()) {
		return;
	}
	hewn::unwrap::Options options;
	options.method = hewn::unwrap::CONFORMAL;
	options.sharp = false;
	options.channel = channel;
	options.live = true;
	for (auto &is : _islands(n, _shown_faces(n))) {
		bool touched = false;
		for (int f : is) {
			touched |= moved.count(f) > 0;
		}
		if (!touched) {
			continue;
		}
		hewn::unwrap::Layout uv;
		for (int f : is) {
			for (int i = 0; i < m.faces[f].size(); ++i) {
				uv[f].push_back(_loop_uv(n, f, i));
			}
		}
		if (hewn::unwrap::atlas(m, is, options, Vector2(), uv)) {
			_write_layout(n, uv);
		}
	}
}

void HewnUVCanvas::_unwrap_options(const String &op) {
	if (op == "sync_options" && unwrap_dialog) {
		auto grid = unwrap_dialog->get_node<GridContainer>("Options");
		const bool pack = grid->get_node<CheckBox>("pack")->is_pressed();
		auto shared = grid->get_node<CheckBox>("use_pack_settings");
		shared->set_disabled(!pack);
		grid->get_node<CheckBox>("density")->set_disabled(pack && shared->is_pressed());
		grid->get_node<SpinBox>("margin")->set_editable(pack && !shared->is_pressed());
		return;
	}
	if (op == "save_options") {
		if (!unwrap_dialog) {
			return;
		}
		String target = unwrap_dialog->get_meta("operation");
		auto grid = unwrap_dialog->get_node<GridContainer>("Options");
		for (int i = 1; i < grid->get_child_count(); i += 2) {
			Node *node = grid->get_child(i);
			if (auto toggle = Object::cast_to<CheckBox>(node)) {
				plugin->set_op_param(target, node->get_name(), toggle->is_pressed());
			}
			if (auto field = Object::cast_to<SpinBox>(node)) {
				plugin->set_op_param(target, node->get_name(), field->get_value());
			}
		}
		run_uv_op(target);
		return;
	}
	if (unwrap_dialog) {
		unwrap_dialog->queue_free();
	}
	unwrap_dialog = memnew(ConfirmationDialog);
	add_child(unwrap_dialog);
	String target = op == "smart_options" ? "smart_project" : "auto_unwrap";
	unwrap_dialog->set_meta("operation", target);
	unwrap_dialog->set_title(T(op == "smart_options" ? "Smart UV Project" : "Automatic Unwrap"));
	auto grid = memnew(GridContainer);
	grid->set_name("Options");
	grid->set_columns(2);
	unwrap_dialog->add_child(grid);
	auto add = [&](String key, String label, double max = 0, double min = 0, double step = 0) {
		auto l = memnew(Label);
		l->set_text(T(label));
		grid->add_child(l);
		Variant value = plugin->op_param(target, key);
		if (max > 0) {
			auto field = memnew(SpinBox);
			field->set_name(key);
			field->set_min(min);
			field->set_max(max);
			field->set_step(step);
			field->set_value(value);
			grid->add_child(field);
		} else {
			auto toggle = memnew(CheckBox);
			toggle->set_name(key);
			toggle->set_pressed(value);
			grid->add_child(toggle);
		}
	};
	add("angle", "Angle Limit (deg)", 89, 1, 0.5);
	add("distortion", "Max Stretch Ratio", 20, 1.01, 0.05);
	add("seams", "Respect Seams");
	add("sharp", "Split at Sharp Edges");
	add("materials", "Split by Material");
	if (target == "smart_project") {
		add("merge", "Merge Small Islands");
	}
	add("density", "Keep Texel Density");
	add("pack", "Pack Islands");
	add("use_pack_settings", "Use Pack Islands Settings");
	add("margin", "Margin", 0.25, 0, 0.001);
	for (const char *key : { "pack", "use_pack_settings" }) {
		grid->get_node<CheckBox>(NodePath(key))->connect("toggled", callable_mp(this, &HewnUVCanvas::_unwrap_options).bind(String("sync_options")).unbind(1));
	}
	_unwrap_options("sync_options");
	unwrap_dialog->connect("confirmed", callable_mp(this, &HewnUVCanvas::run_uv_op).bind(String("save_options")));
	unwrap_dialog->popup_centered();
}
