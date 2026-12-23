@tool
extends EditorPlugin

var step := SpinBox.new()
var target: HewnMesh3D
var view: Camera3D
var start: Vector2
var current: Vector2

func _enter_tree() -> void:
	step.name = "ExtrudeStep"
	step.prefix = "Step"
	step.min_value = 0.001
	step.max_value = 1.0
	step.step = 0.001
	step.value = 0.01
	HewnEditor.register_tool("DragExtrude", _handle, {
		"icon": EditorInterface.get_editor_theme().get_icon("MeshInstance3D", "EditorIcons"),
		"tooltip": "Drag vertically to extrude selected faces",
		"visible": _in_face_mode,
		"parameters": step,
		"draw": _draw_guide,
		"exit": _clear,
	})

func _exit_tree() -> void:
	HewnEditor.unregister_tool("DragExtrude")
	step.queue_free()

func _in_face_mode() -> bool:
	return HewnEditor.get_mode() == "edit" and HewnEditor.get_selection_mode() == 3

func _clear() -> void:
	target = null
	view = null

func _handle(camera: Camera3D, event: InputEvent) -> bool:
	if event is InputEventMouseButton and event.button_index == MOUSE_BUTTON_LEFT:
		if event.pressed:
			var mesh := HewnEditor.get_active_mesh()
			if not mesh or mesh.get_selected_faces().is_empty():
				return false
			if not HewnEditor.begin_action("Drag Extrude"):
				return false
			if not HewnEditor.track_mesh(mesh):
				HewnEditor.cancel_action()
				return false
			start = event.position
			current = start
			target = mesh
			view = camera
		elif target:
			HewnEditor.commit_action()
			_clear()
		else:
			return false
		return true
	if target and event is InputEventMouseMotion and camera == view:
		if HewnEditor.reset_preview():
			current = event.position
			var distance := (start.y - current.y) * step.value
			if not is_zero_approx(distance):
				var caps := target.extrude_faces(target.get_selected_faces(), distance)
				target.select_faces(caps)
		return true
	return false

func _draw_guide(camera: Camera3D, overlay: Control) -> void:
	if target and camera == view:
		overlay.draw_line(start, current, EditorInterface.get_editor_theme().get_color("accent_color", "Editor"), 2.0)
