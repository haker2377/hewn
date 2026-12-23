#pragma once

#include <godot_cpp/classes/input_event_key.hpp>

namespace godot {
class HewnEditorPlugin;
class PopupMenu;
namespace hw_api {
void start();
void stop();
void attach(HewnEditorPlugin *p_plugin);
void process();
void selection_changed();
void context(PopupMenu *p_menu, const String &p_title);
bool shortcut(const Ref<InputEventKey> &p_key);
}
}
