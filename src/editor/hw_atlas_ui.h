#pragma once
#include "hw_editor.h"
#include "../hw_atlas.h"
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_toaster.hpp>

namespace godot {
SpinBox *uv_spin_box();

inline bool atlas_op(const String &op) {
	return op == "auto_unwrap" || op == "smart_project" || op == "unwrap_angle" || op == "unwrap_conformal" || op == "unwrap_minstretch";
}

inline hewn::unwrap::Options atlas_options(HewnEditorPlugin *plugin, const String &op, int channel, HewnUVCanvas *canvas, HewnMesh3D *mesh) {
	using namespace hewn::unwrap;
	Options o;
	o.channel = channel;
	o.method = op == "auto_unwrap"		   ? AUTO
			   : op == "smart_project"	   ? SMART
			   : op == "unwrap_angle"	   ? ANGLE
			   : op == "unwrap_minstretch" ? STRETCH
										   : CONFORMAL;
	if (o.method == SMART || o.method == AUTO) {
		o.angle = plugin->op_param(op, "angle");
		o.distortion = plugin->op_param(op, "distortion");
		o.materials = plugin->op_param(op, "materials");
		o.sharp = plugin->op_param(op, "sharp");
		o.seams = plugin->op_param(op, "seams");
		o.merge = o.method == SMART && (bool)plugin->op_param(op, "merge");
		o.pack = plugin->op_param(op, "pack");
		o.density = plugin->op_param(op, "density");
		o.margin = plugin->op_param(op, "margin");
		if (o.pack && canvas && (bool)plugin->op_param(op, "use_pack_settings")) {
			o.use_packing = true;
			o.packing = canvas->packing(mesh);
		}
	} else {
		o.sharp = false;
	}
	return o;
}
} // namespace godot
