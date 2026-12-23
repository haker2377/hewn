#pragma once

#include "hewn_mesh.h"
#include <godot_cpp/core/gdvirtual.gen.inc>

namespace godot {

class HewnScriptModifier : public HewnModifier {
	GDCLASS(HewnScriptModifier, HewnModifier)

	mutable bool running = false;

protected:
	static void _bind_methods();
	GDVIRTUAL1RC(bool, _apply_mesh, HewnMesh3D *);

public:
	bool is_heavy() const override { return true; }
	void apply(hewn::Mesh &r_mesh, const HewnMesh3D *) const override { try_apply(r_mesh); }
	bool try_apply(hewn::Mesh &r_mesh) const;
	String display_name() const;
};

} // namespace godot
