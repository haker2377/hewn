#pragma once

#include "../hw_core.h"

namespace hw_editor {

godot::Vector2 face_push_limits(const hewn::Mesh &mesh, const hewn::Face &face, const godot::Vector3 &normal, std::vector<godot::Vector3> &dirs);

} // namespace hw_editor
