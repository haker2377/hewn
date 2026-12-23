@tool
extends EditorPlugin

func _enter_tree() -> void:
	var options := {
		"visible": _in_face_mode,
		"enabled": _has_faces,
		"icon": EditorInterface.get_editor_theme().get_icon("MeshInstance3D", "EditorIcons"),
		"tooltip": "Extrude selected faces by 0.25",
	}
	HewnEditor.add_menu_item("Face/Examples", "Extrude 0.25", _extrude, options)
	HewnEditor.add_menu_item("Context", "Extrude 0.25", _extrude, options)
	HewnEditor.add_tool_button("Extrude 0.25", _extrude, options)
	HewnEditor.register_action("example/extrude", "Extrude 0.25", _extrude, KEY_MASK_ALT | KEY_F9, options)

func _in_face_mode() -> bool:
	return HewnEditor.get_mode() == "edit" and HewnEditor.get_selection_mode() == 3

func _has_faces() -> bool:
	var mesh := HewnEditor.get_active_mesh()
	return mesh != null and not mesh.get_selected_faces().is_empty()

func _extrude() -> void:
	var mesh := HewnEditor.get_active_mesh()
	if not _has_faces() or not HewnEditor.begin_action("Extrude Faces"):
		return
	if not HewnEditor.track_mesh(mesh):
		HewnEditor.cancel_action()
		return
	var caps := mesh.extrude_faces(mesh.get_selected_faces(), 0.25)
	if caps.is_empty():
		HewnEditor.cancel_action()
		return
	mesh.select_faces(caps)
	HewnEditor.commit_action()
