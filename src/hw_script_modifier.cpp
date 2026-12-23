#include "hw_script_modifier.h"

#include <godot_cpp/classes/script.hpp>

namespace godot {

void HewnScriptModifier::_bind_methods() {
	GDVIRTUAL_BIND(_apply_mesh, "mesh");
}

String HewnScriptModifier::display_name() const {
	if (!get_name().is_empty()) return get_name();
	Ref<Script> script = get_script();
	if (script.is_valid()) {
		String name = script->get_global_name();
		if (!name.is_empty()) return name;
		return script->get_path().get_file().get_basename().capitalize();
	}
	return get_kind_name();
}

bool HewnScriptModifier::try_apply(hewn::Mesh &r_mesh) const {
	bool succeeded = false;
	if (running || !GDVIRTUAL_IS_OVERRIDDEN(_apply_mesh)) return false;

	// Give the script the same geometry API as the editor, isolated from the
	// original node, its selection, and the rest of the modifier stack.
	running = true;
	HewnMesh3D *work = memnew(HewnMesh3D);
	const ObjectID id(work->get_instance_id());
	work->get_data() = r_mesh;
	work->commit();
	bool accept = false;
	const bool called = GDVIRTUAL_CALL(_apply_mesh, work, accept);
	if (ObjectDB::get_instance(id) && !work->get_parent()) {
		auto &result = work->get_data();
		if (called && accept && hewn::validate(result)) {
			bool finite = true;
			for (const Vector3 &v : result.pos) {
				if (!v.is_finite()) {
					finite = false;
					break;
				}
			}
			if (finite) {
				r_mesh = std::move(result);
				succeeded = true;
			}
		}
		memdelete(work);
	}
	running = false;
	return succeeded;
}

} // namespace godot
