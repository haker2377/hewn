#pragma once

#include <godot_cpp/classes/input_event_key.hpp>

namespace godot {
class HewnEditorPlugin;
class PopupMenu;
class Camera3D;
class Control;
namespace hw_api {
void start();
Array commands(const String &mode);
void stop();
void attach(HewnEditorPlugin *p_plugin);
void process();
bool active();
void deactivate();
bool input(Camera3D *camera, const Ref<InputEvent> &event);
void draw(Camera3D *camera, Control *overlay);
void selection_changed();
void context(PopupMenu *p_menu, const String &p_title);
bool shortcut(const Ref<InputEventKey> &p_key);
}
}
