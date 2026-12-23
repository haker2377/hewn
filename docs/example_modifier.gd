@tool
class_name HewnShearExample
extends HewnScriptModifier

@export_range(-2.0, 2.0, 0.01) var amount := 0.5:
	set(value):
		amount = value
		emit_changed()

func _apply_mesh(mesh: HewnMesh3D) -> bool:
	var vertices := mesh.get_vertices()
	for i in vertices.size():
		vertices[i].x += vertices[i].y * amount
	mesh.set_vertices(vertices)
	return true
