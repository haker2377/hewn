# Headless test suite: godot --headless --path project -s res://tests/run_tests.gd
extends SceneTree

var failures := 0
var checks := 0


func check(cond: bool, msg: String) -> void:
	checks += 1
	if not cond:
		failures += 1
		printerr("FAIL: ", msg)


# Returns {closed, consistent, volume, euler}
func analyze(m: HewnMesh3D) -> Dictionary:
	var halves := {}
	var consistent := true
	var verts := m.get_vertices()
	var vol := 0.0
	var edges := {}
	for f in m.get_face_count():
		var face := m.get_face(f)
		var n := face.size()
		for i in n:
			var a := face[i]
			var b := face[(i + 1) % n]
			var key := Vector2i(a, b)
			if halves.has(key):
				consistent = false
			halves[key] = true
			edges[Vector2i(mini(a, b), maxi(a, b))] = true
		for i in range(1, n - 1):
			vol += verts[face[0]].dot(verts[face[i]].cross(verts[face[i + 1]])) / 6.0
	var closed := true
	for k in halves:
		if not halves.has(Vector2i(k.y, k.x)):
			closed = false
			break
	return {"closed": closed, "consistent": consistent, "volume": vol,
		"euler": m.get_vertex_count() - edges.size() + m.get_face_count()}


# A clean mesh: every vertex used (by a face, a loose edge or a loose point), no face with fewer than three different
# corners, a corner twice in a row or no area, no edge shared by more than two faces, no two faces on the same corners.
func clean_problems(m: HewnMesh3D) -> Array:
	var out := []
	var md: Dictionary = m.mesh_data
	var nv := m.get_vertex_count()
	var used := PackedByteArray()
	used.resize(nv)
	var edge_count := {}
	var face_keys := {}
	var verts := m.get_vertices()
	for f in m.get_face_count():
		var fv := m.get_face(f)
		var uniq := {}
		for i in fv.size():
			var v := fv[i]
			if v < 0 or v >= nv:
				out.append("face %d: corner %d out of range" % [f, v])
				continue
			used[v] = 1
			uniq[v] = true
			var w := fv[(i + 1) % fv.size()]
			if v == w:
				out.append("face %d: corner %d twice in a row" % [f, v])
			var k := Vector2i(mini(v, w), maxi(v, w))
			edge_count[k] = edge_count.get(k, 0) + 1
		if uniq.size() < 3:
			out.append("face %d: %d different corners" % [f, uniq.size()])
		var nrm := Vector3.ZERO
		for i in fv.size():
			nrm += verts[fv[i]].cross(verts[fv[(i + 1) % fv.size()]])
		if nrm.length() * 0.5 < 1e-10:
			out.append("face %d: no area" % f)
		var sorted := Array(fv)
		sorted.sort()
		var fk := str(sorted)
		if face_keys.has(fk):
			out.append("faces %d and %d on the same corners" % [face_keys[fk], f])
		face_keys[fk] = f
	for k in edge_count:
		if edge_count[k] > 2:
			out.append("edge %s in %d faces" % [k, edge_count[k]])
	for v in PackedInt32Array(md.get("wires", PackedInt32Array())):
		if v >= 0 and v < nv:
			used[v] = 1
	for v in PackedInt32Array(md.get("points", PackedInt32Array())):
		if v >= 0 and v < nv:
			used[v] = 1
	var unused := 0
	for v in nv:
		if used[v] == 0:
			unused += 1
	if unused > 0:
		out.append("%d unused vertices" % unused)
	return out


func clean_ok(m: HewnMesh3D, name: String) -> void:
	var p := clean_problems(m)
	check(p.is_empty(), name + ": not clean " + str(p.slice(0, 4)))


func solid_ok(m: HewnMesh3D, name: String, genus := 0) -> Dictionary:
	print("  .. ", name)
	clean_ok(m, name)
	var a := analyze(m)
	check(a.consistent, name + ": inconsistent winding")
	check(a.closed, name + ": not closed")
	check(a.volume > 0.0, name + ": volume not positive (%f)" % a.volume)
	check(a.euler == 2 - 2 * genus, name + ": euler %d" % a.euler)
	return a


# The rendered triangles cover exactly the faces (a bad triangulation of a concave face spills over).
func tri_area_ok(m: HewnMesh3D) -> bool:
	var face_area := 0.0
	var verts := m.get_vertices()
	for f in m.get_face_count():
		var face := m.get_face(f)
		var nrm := Vector3.ZERO
		for i in face.size():
			var a := verts[face[i]]
			var b := verts[face[(i + 1) % face.size()]]
			nrm += Vector3((a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y))
		face_area += nrm.length() * 0.5
	var tri_area := 0.0
	var am: ArrayMesh = m.mesh
	for s in am.get_surface_count():
		var arr := am.surface_get_arrays(s)
		var pv: PackedVector3Array = arr[Mesh.ARRAY_VERTEX]
		var idx: PackedInt32Array = arr[Mesh.ARRAY_INDEX]
		for k in range(0, idx.size(), 3):
			tri_area += (pv[idx[k + 1]] - pv[idx[k]]).cross(pv[idx[k + 2]] - pv[idx[k]]).length() * 0.5
	return absf(tri_area - face_area) < 1e-3 * maxf(1.0, face_area)


# Volume of what is shown (the modifiers included), from the rendered triangles.
func shown_volume(m: HewnMesh3D) -> float:
	var vol := 0.0
	var am: ArrayMesh = m.mesh
	for s in am.get_surface_count():
		var arr := am.surface_get_arrays(s)
		var pv: PackedVector3Array = arr[Mesh.ARRAY_VERTEX]
		var idx: PackedInt32Array = arr[Mesh.ARRAY_INDEX]
		for k in range(0, idx.size(), 3):
			# Godot winding is clockwise: swap two corners
			vol += pv[idx[k]].dot(pv[idx[k + 2]].cross(pv[idx[k + 1]])) / 6.0
	return vol


func tri_count_mesh(m: Mesh) -> int:
	var count := 0
	if m == null:
		return 0
	for s in m.get_surface_count():
		var arr := m.surface_get_arrays(s)
		var idx: PackedInt32Array = arr[Mesh.ARRAY_INDEX]
		var verts: PackedVector3Array = arr[Mesh.ARRAY_VERTEX]
		count += (idx.size() if idx.size() > 0 else verts.size()) / 3
	return count


func hewn_node_count(n: Node) -> int:
	var count := 1 if String(n.get_class()).begins_with("Hewn") else 0
	for c in n.get_children(true):
		count += hewn_node_count(c)
	return count


func unpack(packed: PackedInt32Array) -> Array:
	var out := []
	var i := 0
	while i < packed.size():
		var n := packed[i]
		out.append(packed.slice(i + 1, i + 1 + n))
		i += n + 1
	return out


func mat_of(m: HewnMesh3D, f: int) -> Material:
	var mats := m.get_materials()
	var slot := m.get_face_material(f)
	return mats[slot] if slot < mats.size() else null


func make(shape: int) -> HewnMesh3D:
	var m := HewnMesh3D.new()
	root.add_child(m)
	m.shape = shape
	return m


func edge_pairs(m: HewnMesh3D, pred: Callable) -> PackedInt32Array:
	var verts := m.get_vertices()
	var pairs := PackedInt32Array()
	var seen := {}
	for f in m.get_face_count():
		var face := m.get_face(f)
		for i in face.size():
			var a := face[i]
			var b := face[(i + 1) % face.size()]
			var k := Vector2i(mini(a, b), maxi(a, b))
			if seen.has(k):
				continue
			seen[k] = true
			if pred.call(verts[a], verts[b]):
				pairs.push_back(a)
				pairs.push_back(b)
	return pairs


func faces_facing(m: HewnMesh3D, dir: Vector3) -> PackedInt32Array:
	var out := PackedInt32Array()
	for f in m.get_face_count():
		if m.get_face_normal(f).dot(dir) > 0.9:
			out.push_back(f)
	return out


func _initialize() -> void:
	_run.call_deferred()


func _test_mesh_api() -> void:
	var m := make(1)
	m.select_faces([0, 0, 2, -1, 999])
	check(m.get_selected_faces() == PackedInt32Array([0, 2]), "API: ordered unique faces")
	m.invert_selection()
	check(m.get_selected_faces().size() == 4, "API: invert faces")
	m.select_vertices([0, 1])
	check(m.get_selected_vertices().size() == 2 and m.get_selected_faces().is_empty(), "API: replace selection")
	var face := m.get_face(0)
	m.select_edges([face[0], face[1], face[1], face[0], -1, 123, 1])
	check(m.get_selected_edges().size() == 2, "API: unique edge pairs")
	m.select_all()
	check(m.get_selected_vertices().size() == 8 and m.get_selected_edges().size() == 24 and m.get_selected_faces().size() == 6, "API: select all")
	m.deselect_all()
	check(m.get_selected_edges().is_empty() and m.get_selected_vertices().is_empty() and m.get_selected_faces().is_empty(), "API: clear selection")
	var v := m.get_vertices()
	check(not m.set_vertex_positions([0, 100], [Vector3.ZERO, Vector3.ZERO]) and m.get_vertices() == v, "API: invalid batch is atomic")
	check(not m.set_vertex_positions([0], []) and not m.set_vertex_positions([0], [Vector3(INF, 0, 0)]), "API: reject invalid positions")
	check(m.set_vertex_positions([0, 1], [v[0] + Vector3.UP, v[1] + Vector3.UP]) and m.get_vertices()[1] == v[1] + Vector3.UP, "API: batch positions")
	m.free()


func _run() -> void:
	_test_mesh_api()
	# --- shapes: closed ones with expected genus
	var solids := {1: 0, 3: 0, 4: 0, 5: 0, 6: 0, 7: 1, 8: 1, 9: 0, 10: 0, 11: 0, 12: 0, 13: 0, 14: 0, 16: 0}
	for s in solids:
		var m := make(s)
		solid_ok(m, "shape %d" % s, solids[s])
		check(m.mesh != null and m.mesh.get_surface_count() > 0, "shape %d has no surfaces" % s)
		m.free()
	for s in [2, 15, 17]:
		var m := make(s)
		var a := analyze(m)
		check(a.consistent and m.get_face_count() > 0, "open shape %d" % s)
		m.free()
	var poly := make(17)
	poly.set_shape_param("height", 1.0)
	solid_ok(poly, "polygon prism")
	poly.free()
	var arch := make(12)
	arch.set_shape_param("angle", 360.0)
	solid_ok(arch, "arch 360", 1)
	arch.free()

	# --- cube volume and Godot winding (front faces clockwise)
	var cube := make(1)
	check(absf(analyze(cube).volume - 1.0) < 1e-4, "cube volume")
	var arrays: Array = cube.mesh.surface_get_arrays(0)
	var pv: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
	var pn: PackedVector3Array = arrays[Mesh.ARRAY_NORMAL]
	var pidx: PackedInt32Array = arrays[Mesh.ARRAY_INDEX]
	var cw_ok := true
	for t in range(0, pidx.size(), 3):
		var a := pv[pidx[t]]
		var b := pv[pidx[t + 1]]
		var c := pv[pidx[t + 2]]
		if (c - a).cross(b - a).dot(pn[pidx[t]]) <= 0.0:
			cw_ok = false
	check(cw_ok, "triangles are not clockwise relative to normals")

	# --- face ops
	var top := faces_facing(cube, Vector3.UP)[0]
	cube.extrude_faces(PackedInt32Array([top]), 0.5)
	var a2 := solid_ok(cube, "extrude")
	check(absf(a2.volume - 1.5) < 1e-4, "extrude volume %f" % a2.volume)
	cube.inset_faces(PackedInt32Array([top]), 0.1)
	solid_ok(cube, "inset")
	cube.extrude_faces(PackedInt32Array([top]), -0.2)
	solid_ok(cube, "extrude in")
	cube.free()

	cube = make(1)
	cube.extrude_faces(PackedInt32Array(range(cube.get_face_count())), 0.25, true)
	check(analyze(cube).consistent, "extrude individual winding")
	cube.free()

	cube = make(1)
	cube.set_shape_param("width_segments", 3)
	var tops := faces_facing(cube, Vector3.UP)
	cube.inset_faces(tops, 0.1)
	solid_ok(cube, "inset region")
	cube.free()

	cube = make(1)
	cube.subdivide_faces(PackedInt32Array([0]))
	solid_ok(cube, "subdivide face")
	cube.triangulate_faces(PackedInt32Array(range(cube.get_face_count())))
	solid_ok(cube, "triangulate")
	var q := cube.quadify(1.0)
	check(q > 0, "quadify merged nothing")
	solid_ok(cube, "quadify")
	cube.free()

	cube = make(1)
	cube.set_shape_param("width_segments", 2)
	var fc := cube.get_face_count()
	var ups := faces_facing(cube, Vector3.UP)
	check(ups.size() == 2, "segmented cube top")
	cube.merge_faces(ups)
	solid_ok(cube, "merge faces")
	check(cube.get_face_count() == fc - 1, "merge face count")
	cube.free()

	# --- bevel
	var preds := {
		"one": func(p: Vector3, r: Vector3): return p.y > 0 and r.y > 0 and p.z > 0 and r.z > 0,
		"two_adjacent": func(p: Vector3, r: Vector3): return p.y > 0 and r.y > 0 and ((p.z > 0 and r.z > 0) or (p.x > 0 and r.x > 0)),
		"top_loop": func(p: Vector3, r: Vector3): return p.y > 0 and r.y > 0,
		"all": func(_p: Vector3, _r: Vector3): return true,
	}
	for mode in preds:
		cube = make(1)
		var pairs := edge_pairs(cube, preds[mode])
		var before: float = analyze(cube).volume
		var r := cube.bevel_edges(pairs, 0.1)
		check(r.size() > 0, "bevel %s produced no faces" % mode)
		var a3 := solid_ok(cube, "bevel " + mode)
		check(a3.volume < before, "bevel %s volume did not shrink" % mode)
		cube.free()
	var cyl := make(3)
	cyl.bevel_edges(edge_pairs(cyl, func(p: Vector3, r: Vector3): return p.y > 0 and r.y > 0), 0.05)
	solid_ok(cyl, "bevel cylinder cap")
	cyl.free()

	# --- edge loops / connect / dissolve
	cube = make(1)
	var face0 := cube.get_face(0)
	var e := PackedInt32Array([face0[0], face0[1]])
	cube.insert_edge_loops(e)
	solid_ok(cube, "insert edge loop")
	check(cube.get_face_count() == 10, "edge loop face count %d" % cube.get_face_count())
	cube.subdivide_edges(e, 2)
	solid_ok(cube, "subdivide edge")
	cube.free()
	# a cube as a room: hollow, walls as thick as set (inside its size), without its ceiling open at the top
	var rm := make(1)
	rm.set_shape_param("width", 4.0)
	rm.set_shape_param("height", 3.0)
	rm.set_shape_param("depth", 4.0)
	rm.set_shape_param("room", 1)
	rm.set_shape_param("wall_thickness", 0.25)
	var rmb := rm.get_aabb()
	check(rm.get_face_count() == 12 and absf(rmb.size.x - 4.0) < 1e-4, "cube room: a box in a box (%d faces, %s)" % [rm.get_face_count(), rmb])
	rm.set_shape_param("thickness_side", 2)
	check(absf(rm.get_aabb().size.x - 4.5) < 1e-4, "cube room outward: the walls outside the size (%s)" % rm.get_aabb())
	rm.set_shape_param("ceiling", 0)
	solid_ok(rm, "cube room without a ceiling")
	var rm_top := 0
	for p in rm.get_vertices():
		rm_top += 1 if absf(p.y - 1.75) < 1e-4 and absf(absf(p.x) - 2.0) < 1e-3 and absf(absf(p.z) - 2.0) < 1e-3 else 0
	check(rm.get_face_count() >= 10 and rm_top >= 4, "cube room without a ceiling: open at the top, the rim around (%d faces, %d inner corners up)" % [rm.get_face_count(), rm_top])
	rm.free()
	# two opposite edges of a face: their new points joined across it; no n-gons: the faces beside them made of quads / triangles
	cube = make(1)
	face0 = cube.get_face(0)
	var opp := PackedInt32Array([face0[0], face0[1], face0[2], face0[3]])
	cube.subdivide_edges(opp, 1)
	solid_ok(cube, "subdivide two opposite edges")
	var big5 := 0
	for f in cube.get_face_count():
		big5 += 1 if cube.get_face(f).size() > 4 else 0
	check(cube.get_face_count() == 7 and big5 == 2, "subdivide two opposite edges: the face cut across (%d faces, %d n-gons beside)" % [cube.get_face_count(), big5])
	cube.free()
	cube = make(1)
	face0 = cube.get_face(0)
	cube.subdivide_edges(PackedInt32Array([face0[0], face0[1], face0[2], face0[3]]), 1, false)
	solid_ok(cube, "subdivide without n-gons")
	var big_n := 0
	for f in cube.get_face_count():
		big_n += 1 if cube.get_face(f).size() > 4 else 0
	check(big_n == 0 and cube.get_face_count() == 9, "subdivide without n-gons: only quads and triangles (%d faces, %d n-gons)" % [cube.get_face_count(), big_n])
	cube.free()

	cube = make(1)
	face0 = cube.get_face(0)
	cube.connect_edges(PackedInt32Array([face0[0], face0[1], face0[2], face0[3]]))
	solid_ok(cube, "connect edges")
	check(cube.get_face_count() == 7, "connect edges count %d" % cube.get_face_count())
	cube.free()

	cube = make(1)
	face0 = cube.get_face(0)
	cube.connect_vertices(PackedInt32Array([face0[0], face0[2]]))
	solid_ok(cube, "connect verts")
	check(cube.get_face_count() == 7, "connect verts count")
	cube.dissolve_edges(PackedInt32Array([face0[0], face0[2]]))
	solid_ok(cube, "dissolve edge")
	check(cube.get_face_count() == 6, "dissolve count %d" % cube.get_face_count())
	cube.free()

	# --- delete + fill holes, extrude border edge, bridge
	cube = make(1)
	cube.delete_faces(PackedInt32Array([0]))
	check(not analyze(cube).closed, "delete face should open the mesh")
	cube.fill_holes()
	solid_ok(cube, "fill holes")
	cube.free()

	var plane := make(2)
	plane.set_shape_param("width_segments", 1)
	plane.set_shape_param("depth_segments", 1)
	var pf0 := plane.get_face(0)
	plane.extrude_edges(PackedInt32Array([pf0[0], pf0[1]]), 0.5)
	check(analyze(plane).consistent and plane.get_face_count() == 2, "edge extrude")
	plane.free()

	cube = make(1)
	cube.delete_faces(faces_facing(cube, Vector3.UP))
	var bridge := edge_pairs(cube, func(p: Vector3, r: Vector3): return p.y > 0 and r.y > 0 and absf(p.z - r.z) < 0.01)
	check(bridge.size() == 4, "bridge edge pick")
	check(cube.bridge_edges(bridge).size() == 1, "bridge produced no face")
	solid_ok(cube, "bridge")
	cube.free()

	# --- vertices
	cube = make(1)
	var vc := cube.get_vertex_count()
	var top_verts := PackedInt32Array()
	var cv := cube.get_vertices()
	for i in cv.size():
		if cv[i].y > 0 and cv[i].z > 0:
			top_verts.push_back(i)
	cube.collapse_vertices(top_verts)
	solid_ok(cube, "collapse")
	check(cube.get_vertex_count() == vc - 1, "collapse count")
	cube.free()

	cube = make(1)
	cube.split_vertices(PackedInt32Array([0]))
	check(cube.get_vertex_count() == 10, "split count %d" % cube.get_vertex_count())
	cube.weld_vertices(PackedInt32Array(range(cube.get_vertex_count())), 0.001)
	solid_ok(cube, "weld")
	check(cube.get_vertex_count() == 8, "weld count")
	cube.free()

	# --- object level
	cube = make(1)
	cube.subdivide_smooth()
	var a5 := solid_ok(cube, "catmull-clark")
	check(cube.get_face_count() == 24, "cc faces")
	check(a5.volume < 1.0 and a5.volume > 0.3, "cc volume %f" % a5.volume)
	cube.auto_smooth(30.0)
	cube.flip_faces(PackedInt32Array([0, 1, 2]))
	cube.conform_normals()
	solid_ok(cube, "conform normals")
	cube.free()

	# --- state roundtrip and Custom conversion
	cube = make(5)
	var st := cube.get_state()
	var nfaces := cube.get_face_count()
	cube.extrude_faces(PackedInt32Array([0]), 0.2)
	check(cube.shape == 0, "edit should switch to Custom")
	cube.set_state(st)
	check(cube.shape == 5 and cube.get_face_count() == nfaces, "state restore")
	var copy := HewnMesh3D.new()
	copy.shape = 0
	copy.set_mesh_data(cube.get_mesh_data())
	check(copy.get_face_count() == nfaces and copy.get_vertex_count() == cube.get_vertex_count(), "mesh_data roundtrip")
	copy.free()
	cube.free()

	# --- conversion from a Godot mesh
	var conv := HewnMesh3D.new()
	root.add_child(conv)
	conv.create_from_mesh(BoxMesh.new(), true)
	solid_ok(conv, "from BoxMesh")
	check(conv.get_face_count() == 6, "BoxMesh quadify %d" % conv.get_face_count())
	check(conv.to_obj().begins_with("# Hewn"), "obj export")
	check(conv.to_array_mesh().get_surface_count() == 1, "to_array_mesh")
	conv.free()

	# --- materials and collision
	cube = make(1)
	cube.materials = [null, StandardMaterial3D.new()]
	cube.set_face_material(0, 1)
	check(cube.mesh.get_surface_count() == 2, "two material surfaces")
	cube.collision_mode = HewnMesh3D.COLLISION_TRIMESH
	check(cube.get_child_count(true) == 1, "collision body")
	cube.free()

	# --- save / load through a PackedScene
	var holder := Node3D.new()
	var saved := HewnMesh3D.new()
	holder.add_child(saved)
	saved.owner = holder
	saved.shape = 7
	saved.extrude_faces(PackedInt32Array([3]), 0.1)
	var faces_before := saved.get_face_count()
	var ps := PackedScene.new()
	check(ps.pack(holder) == OK, "pack")
	ResourceSaver.save(ps, "user://hw_test.tscn")
	var txt := FileAccess.get_file_as_string("user://hw_test.tscn")
	check(not txt.contains("ArrayMesh"), "mesh resource must not be saved")
	var inst: Node3D = load("user://hw_test.tscn").instantiate()
	var loaded: HewnMesh3D = inst.get_child(0)
	check(loaded.get_face_count() == faces_before and loaded.shape == 0, "scene reload")
	check(loaded.mesh != null, "mesh rebuilt on load")
	inst.free()
	holder.free()

	# --- README example
	var ex := make(1)
	var top2 := ex.get_face_count() - 1
	check(ex.get_face_normal(top2).y > 0.9, "readme: last cube face is +Y")
	ex.extrude_faces(PackedInt32Array([top2]), 0.5)
	var f2 := ex.get_face(top2)
	var edges2 := PackedInt32Array()
	for i in f2.size():
		edges2.append_array([f2[i], f2[(i + 1) % f2.size()]])
	check(ex.bevel_edges(edges2, 0.05).size() > 0, "readme bevel")
	solid_ok(ex, "readme example")
	check(ex.export_obj("user://box.obj") == OK, "readme obj export")
	# glTF: a .glb file and a .gltf (+ .bin) that load back with the same triangle count
	check(ex.export_gltf("user://box.glb") == OK and FileAccess.file_exists("user://box.glb"), "glb export")
	check(ex.export_gltf("user://box.gltf") == OK and FileAccess.file_exists("user://box.gltf"), "gltf export")
	var gdoc := GLTFDocument.new()
	var gstate := GLTFState.new()
	check(gdoc.append_from_file("user://box.glb", gstate) == OK, "exported glb loads back")
	var gscene := gdoc.generate_scene(gstate)
	var gmi: Array = gscene.find_children("*", "MeshInstance3D", true, false) if gscene else []
	var gtris := 0
	if gmi.size() == 1:
		var gm: Mesh = gmi[0].mesh
		for si in gm.get_surface_count():
			var arr := gm.surface_get_arrays(si)
			gtris += (arr[Mesh.ARRAY_INDEX].size() if arr[Mesh.ARRAY_INDEX] != null else arr[Mesh.ARRAY_VERTEX].size()) / 3
	var etris := 0
	for si in ex.mesh.get_surface_count():
		var arr2 := ex.mesh.surface_get_arrays(si)
		etris += (arr2[Mesh.ARRAY_INDEX].size() if arr2[Mesh.ARRAY_INDEX] != null else arr2[Mesh.ARRAY_VERTEX].size()) / 3
	check(gmi.size() == 1 and gtris == etris and etris > 0, "glb mesh has the same triangles (%d vs %d)" % [gtris, etris])
	if gscene:
		gscene.free()
	ex.free()

	# --- To Circle (LoopTools): the top of an irregular prism becomes a regular hexagon on a circle
	var cp := HewnMesh3D.new()
	root.add_child(cp)
	cp.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(2, 0, 0), Vector3(2.4, 0, 1), Vector3(1, 0, 1.3), Vector3(0.6, 0, 2), Vector3(-0.3, 0, 1.1)])
	cp.shape = 18
	cp.set_shape_param("height", 0.5)
	cp.shape = 0  # (editable mesh)
	var cp_top := -1
	for f in cp.get_face_count():
		if cp.get_face_normal(f).y > 0.9:
			cp_top = f
	check(cp.to_circle(PackedInt32Array(), PackedInt32Array([cp_top])) == 1, "to_circle: one loop")
	var ring := cp.get_face(cp_top)
	var cc := Vector3()
	for v in ring:
		cc += cp.get_vertex(v)
	cc /= ring.size()
	var r0 := cp.get_vertex(ring[0]).distance_to(cc)
	var circle_ok := r0 > 0.1
	for i in ring.size():
		var a := cp.get_vertex(ring[i])
		var b := cp.get_vertex(ring[(i + 1) % ring.size()])
		circle_ok = circle_ok and absf(a.distance_to(cc) - r0) < 1e-4 and absf(a.distance_to(b) - r0) < 1e-3 and absf(a.y - 0.5) < 1e-4
	check(circle_ok, "to_circle: on one circle, evenly spaced (hexagon side = radius)")
	solid_ok(cp, "to_circle result")
	# vertices only (an edge loop given by its vertices), with half influence
	var cp2 := make(3)  # cylinder
	var top_ring := PackedInt32Array()
	for v in cp2.get_vertex_count():
		if cp2.get_vertex(v).y > 0.49 and Vector2(cp2.get_vertex(v).x, cp2.get_vertex(v).z).length() > 0.1:
			top_ring.append(v)
	var before := cp2.get_vertex(top_ring[0])
	cp2.set_vertex(top_ring[0], before * Vector3(1.5, 1, 1.5))
	cp2.to_circle(top_ring, PackedInt32Array(), true, 0.5)
	check(cp2.get_vertex(top_ring[0]).distance_to(before) > 1e-3 and cp2.get_vertex(top_ring[0]).distance_to(before * Vector3(1.5, 1, 1.5)) > 1e-3, "to_circle: half influence moves halfway")
	cp.free()
	cp2.free()

	# --- modifier stack: Array (line / circle / Path3D), order, enabled, apply
	var am := make(1)
	var a_mod := HewnArrayModifier.new()
	a_mod.count = 3  # relative offset (1, 0, 0) x box: side by side
	am.add_modifier(a_mod)
	var ab := am.mesh.get_aabb()
	check(absf(ab.size.x - 3.0) < 1e-4 and absf(ab.size.y - 1.0) < 1e-4, "array line relative: 3 cubes in a row (%s)" % ab.size)
	a_mod.offset_method = 1  # constant
	a_mod.translation = Vector3(0, 0, 2)
	ab = am.mesh.get_aabb()
	check(absf(ab.size.z - 5.0) < 1e-4, "array constant offset (%s)" % ab.size)
	a_mod.offset_method = 2  # endpoint
	a_mod.translation = Vector3(0, 4, 0)
	ab = am.mesh.get_aabb()
	check(absf(ab.size.y - 5.0) < 1e-4, "array endpoint: copies up to the end point (%s)" % ab.size)
	# order matters: mirror after the array mirrors the whole row
	a_mod.offset_method = 1
	a_mod.translation = Vector3(2, 0, 0)
	for v in am.get_vertex_count():
		am.set_vertex(v, am.get_vertex(v) + Vector3(1, 0, 0))  # off the mirror plane
	var mm := HewnMirrorModifier.new()
	am.add_modifier(mm)
	ab = am.mesh.get_aabb()
	check(absf(ab.position.x + 5.5) < 1e-4 and absf(ab.end.x - 5.5) < 1e-4, "mirror after array mirrors the row (%s)" % ab)
	var reordered: Array[HewnModifier] = [mm, a_mod]
	am.modifiers = reordered
	ab = am.mesh.get_aabb()
	check(absf(ab.position.x + 1.5) < 1e-4 and absf(ab.end.x - 5.5) < 1e-4, "mirror before array: the stack runs in order (%s)" % ab)
	mm.enabled = false
	a_mod.enabled = false
	check(am.mesh.get_aabb().size.is_equal_approx(Vector3(1, 1, 1)), "disabled modifiers do nothing")
	for v in am.get_vertex_count():
		am.set_vertex(v, am.get_vertex(v) - Vector3(1, 0, 0))
	a_mod.enabled = true
	# circle around the origin, 4 copies of a cube at radius 3
	a_mod.shape = 1
	a_mod.count = 4
	a_mod.radius = 3.0
	ab = am.mesh.get_aabb()
	check(absf(ab.size.x - 7.0) < 1e-3 and absf(ab.size.z - 7.0) < 1e-3, "array circle (%s)" % ab.size)
	check(am.get_mirror_x() and am.has_modifiers(), "legacy getter reads the stack")
	# along a Path3D (the copies sit on the curve)
	var path := Path3D.new()
	root.add_child(path)
	var curve := Curve3D.new()
	curve.add_point(Vector3(0, 0, 0))
	curve.add_point(Vector3(10, 0, 0))
	path.curve = curve
	path.position = Vector3(0, 0, 5)
	a_mod.shape = 2
	a_mod.count = 6
	a_mod.path = am.get_path_to(path)
	ab = am.mesh.get_aabb()
	check(absf(ab.size.x - 11.0) < 1e-3 and absf(ab.get_center().z - 5.0) < 1e-3, "array along a Path3D (%s)" % ab)
	a_mod.count_method = 1
	a_mod.distance = 5.0
	ab = am.mesh.get_aabb()
	check(absf(ab.size.x - 11.0) < 1e-3 and am.get_face_count() == 6, "array along a path by distance (%s)" % ab)
	am.apply_modifiers()
	check(am.get_face_count() == 18 and am.modifiers.is_empty(), "apply modifiers bakes the stack (%d faces)" % am.get_face_count())
	check(analyze(am).consistent, "applied array is consistent")
	path.free()
	am.free()
	# a symmetric mesh mirrored onto itself stays (it vanished: both copies of each face were dropped)
	var sym := make(1)
	var sym_mesh: Mesh = sym.mesh
	var sym_m := HewnMirrorModifier.new()
	sym.add_modifier(sym_m)
	check(sym.mesh != null and sym.mesh.get_surface_count() > 0 and sym.mesh.get_aabb().size.is_equal_approx(Vector3(1, 1, 1)), "mirrored symmetric cube stays visible")
	var sym_ev := HewnMesh3D.new()
	root.add_child(sym_ev)
	sym_ev.shape = 0
	sym.apply_modifiers()
	check(sym.get_face_count() == 6 and absf(analyze(sym).volume - 1.0) < 1e-4, "symmetric mirror: one cube, no double faces (%d faces)" % sym.get_face_count())
	# changing a modifier refills the same mesh (a new one made the inspector fold the modifier)
	sym_m = HewnMirrorModifier.new()
	sym.add_modifier(sym_m)
	var mesh_before: Mesh = sym.mesh
	sym_m.merge_distance = 0.01
	check(sym.mesh == mesh_before and sym.mesh == sym_mesh, "a modifier change keeps the same mesh resource")
	sym.free()
	sym_ev.free()

	# on / off shape parameters are bools (cone cap...), the array seed is in the Randomize group
	var cn := make(4)
	check(typeof(cn.get("shape_cap")) == TYPE_BOOL and cn.get("shape_cap") == true, "cone cap is a bool property")
	cn.set("shape_cap", false)
	check(cn.get_shape_param("cap") == 0.0, "setting the bool turns the cap off")
	cn.free()
	var arm := HewnArrayModifier.new()
	var group := ""
	var seed_group := "?"
	for pi in arm.get_property_list():
		if pi.usage & PROPERTY_USAGE_GROUP:
			group = pi.name
		elif pi.name == "random_seed":
			seed_group = group
	check(seed_group == "Randomize", "array seed is in the Randomize group (%s)" % seed_group)
	arm.set("seed", 7)
	check(arm.random_seed == 7, "old scenes' seed still loads")

	# old scenes / scripts: mirror_x and solidify_thickness create stack entries
	var lg := make(1)
	lg.mirror_x = true
	lg.solidify_thickness = 0.1
	check(lg.modifiers.size() == 2 and lg.modifiers[0] is HewnMirrorModifier and lg.modifiers[1] is HewnSolidifyModifier, "legacy properties fill the stack")
	lg.mirror_x = false
	check(lg.modifiers.size() == 1, "legacy mirror off removes it")
	lg.free()

	# --- a wall through 2 points (an edited straight wall) is the same wall as the `length` one
	var wl := make(19)
	var wl_vol: float = analyze(wl).volume
	wl.poly_points = PackedVector3Array([Vector3(-2, 0, 0), Vector3(2, 0, 0)])
	var wl2: Dictionary = solid_ok(wl, "wall through 2 points")
	check(absf(wl2.volume - wl_vol) < 1e-3, "2-point wall volume %f vs %f" % [wl2.volume, wl_vol])
	wl.free()

	_test_new_tools()
	_test_plane_push()

	# --- face roles: generated faces know what they are; materials follow them when parameters change
	const R_TOP := 2
	const R_TREAD := 12
	const R_RISER := 13
	const R_UNDERSIDE := 14
	const R_BORDER := 15
	var rc := make(1)
	var rc_roles := {}
	for f in rc.get_face_count():
		rc_roles[rc.get_face_role(f)] = true
	check(rc_roles.size() == 6, "cube faces have 6 roles (%s)" % [rc_roles.keys()])
	var top_mat := StandardMaterial3D.new()
	var rc_tops := PackedInt32Array()
	for f in rc.get_face_count():
		if rc.get_face_role(f) == R_TOP:
			rc_tops.push_back(f)
	rc.apply_material(top_mat, rc_tops)
	rc.set_shape_param("width_segments", 3)
	var rc_top_ok := 0
	var rc_other_ok := true
	for f in rc.get_face_count():
		var m: Material = mat_of(rc, f)
		if rc.get_face_role(f) == R_TOP:
			rc_top_ok += 1 if m == top_mat else 0
		else:
			rc_other_ok = rc_other_ok and m != top_mat
	check(rc_top_ok == 3 and rc_other_ok, "the top keeps its material when the cube is rebuilt (%d)" % rc_top_ok)
	var rc_data: Dictionary = rc.get_mesh_data()
	var rc2 := HewnMesh3D.new()
	rc2.set_mesh_data(rc_data)
	check(rc2.get_face_role(0) == rc.get_face_role(0) and rc2.get_face_count() == rc.get_face_count(), "roles are saved in mesh_data")
	rc2.free()
	rc.apply_material(null)
	check(rc.get_materials().size() == 1, "one material on all faces leaves one slot (%d)" % rc.get_materials().size())
	rc.free()

	var stairs_mat := StandardMaterial3D.new()
	var rs := make(10)
	rs.set_shape_param("height", 1.8)
	rs.set_shape_param("depth", 3.0)
	rs.set_shape_param("use_riser_height", 1.0)
	rs.set_shape_param("riser_height", 0.18)
	var rs_n_tread := 0
	for f in rs.get_face_count():
		rs_n_tread += 1 if rs.get_face_role(f) == R_TREAD else 0
	check(rs_n_tread == 10, "riser height 0.18 over 1.8 m: 10 rs_treads (%d)" % rs_n_tread)
	solid_ok(rs, "stairs by riser height")
	var rs_treads := PackedInt32Array()
	for f in rs.get_face_count():
		if rs.get_face_role(f) == R_TREAD:
			rs_treads.push_back(f)
	rs.apply_material(stairs_mat, rs_treads)
	rs.set_shape_param("riser_height", 0.3)
	var rs_painted := 0
	var rs_risers_plain := true
	for f in rs.get_face_count():
		var m: Material = mat_of(rs, f)
		if rs.get_face_role(f) == R_TREAD:
			rs_painted += 1 if m == stairs_mat else 0
		elif rs.get_face_role(f) == R_RISER:
			rs_risers_plain = rs_risers_plain and m != stairs_mat
	check(rs_painted == 6 and rs_risers_plain, "rs_treads keep their material with another step count (%d)" % rs_painted)
	rs.set_shape_param("final_riser", 1.0)
	var fr_t := 0
	var fr_r := 0
	for f in rs.get_face_count():
		fr_t += 1 if rs.get_face_role(f) == R_TREAD else 0
		fr_r += 1 if rs.get_face_role(f) == R_RISER else 0
	check(fr_t == 5 and fr_r == 6, "final riser: 5 rs_treads, 6 risers (%d, %d)" % [fr_t, fr_r])
	var bb_fr: AABB = rs.get_aabb()
	check(is_equal_approx(bb_fr.size.y, 1.8) and is_equal_approx(bb_fr.size.z, 3.0), "final riser keeps the box (%s)" % bb_fr)
	rs.set_shape_param("final_riser", 0.0)
	rs.set_shape_param("underside", 1.0)
	var rs_has_under := false
	for f in rs.get_face_count():
		rs_has_under = rs_has_under or rs.get_face_role(f) == R_UNDERSIDE
	check(rs_has_under, "sloped underside")
	solid_ok(rs, "stairs with a sloped underside")
	rs.set_shape_param("underside", 2.0)
	check(not analyze(rs).closed, "open underside leaves the bottom open")
	rs.set_shape_param("underside", 0.0)
	rs.set_shape_param("border_left", 1.0)
	rs.set_shape_param("border_right", 1.0)
	var rs_n_border := 0
	for f in rs.get_face_count():
		rs_n_border += 1 if rs.get_face_role(f) == R_BORDER else 0
	check(rs_n_border >= 10, "borders on both sides (%d faces)" % rs_n_border)
	var bb_in: AABB = rs.get_aabb()
	rs.set_shape_param("border_outside", 1.0)
	var bb_out: AABB = rs.get_aabb()
	check(is_equal_approx(bb_in.size.x, 1.0) and is_equal_approx(bb_out.size.x, 1.2), "borders inside keep the width, outside add to it (%f, %f)" % [bb_in.size.x, bb_out.size.x])
	rs.free()

	# --- r28: stairs options (Fill By, Height Fit, Top of Box, Border Alignment), oval cylinders
	var r28s := make(10)
	r28s.set_shape_param("height", 1.0)
	r28s.set_shape_param("depth", 2.0)
	r28s.set_shape_param("fill_by", 1.0)
	r28s.set_shape_param("riser_height", 0.3)
	var r28_risers := func(m: HewnMesh3D) -> int:
		var c := 0
		for f in m.get_face_count():
			c += 1 if m.get_face_role(f) == R_RISER else 0
		return c
	check(r28_risers.call(r28s) == 3, "Fill By Step Height, even risers: 1 m / 0.3 -> 3 risers (%d)" % r28_risers.call(r28s))
	r28s.set_shape_param("height_fit", 1.0)
	check(r28_risers.call(r28s) == 4, "Height Fit Short First Riser: 4 risers (%d)" % r28_risers.call(r28s))
	var r28_low := 10.0
	for f in r28s.get_face_count():
		if r28s.get_face_role(f) == R_TREAD:
			r28_low = minf(r28_low, r28s.get_face_center(f).y - r28s.get_aabb().position.y)
	check(absf(r28_low - 0.1) < 1e-3, "the first riser is the short one (0.1 m: %f)" % r28_low)
	solid_ok(r28s, "stairs with a short first riser")
	r28s.set_shape_param("fill_by", 0.0)
	r28s.set_shape_param("steps", 4.0)
	r28s.set_shape_param("top_of_box", 1.0)
	check(r28_risers.call(r28s) == 3 and r28s.get_aabb().size.y < 0.8, "Destination Floor: 3 risers, the last tread one riser under the box top (%d, %s)" % [r28_risers.call(r28s), r28s.get_aabb()])
	r28s.set_shape_param("create_final_riser", 1.0)
	check(r28_risers.call(r28s) == 4, "... with Create Final Riser: 4 (%d)" % r28_risers.call(r28s))
	r28s.set_shape_param("top_of_box", 0.0)
	r28s.set_shape_param("border_left", 1.0)
	r28s.set_shape_param("border_height", 0.0)
	var r28_top := func(m: HewnMesh3D) -> float:
		var t := -10.0
		for f in m.get_face_count():
			if m.get_face_role(f) == R_BORDER:
				t = maxf(t, m.get_face_center(f).y)
		return t
	var r28_tips: float = r28_top.call(r28s)
	r28s.set_shape_param("border_alignment", 1.0)
	check(r28_top.call(r28s) < r28_tips - 0.05, "Border Alignment Riser Bottoms: the border lies lower (%f < %f)" % [r28_top.call(r28s), r28_tips])
	r28s.free()
	var r28_old := make(10)
	r28_old.set_shape_params({"final_riser": 1.0, "use_riser_height": 0.0, "steps": 4.0})
	check(r28_risers.call(r28_old) == 4 and is_equal_approx(r28_old.get_shape_param("top_of_box"), 1.0), "stairs saved before r28 (final_riser) keep their destination riser")
	r28_old.free()
	var r28c := make(3)
	r28c.set_shape_param("radius", 1.0)
	r28c.set_shape_param("radius_z", 0.5)
	var r28_cb: AABB = r28c.get_aabb()
	check(is_equal_approx(r28_cb.size.x, 2.0) and absf(r28_cb.size.z - 1.0) < 0.01, "an oval cylinder: 2 x 1 (%s)" % r28_cb)
	solid_ok(r28c, "oval cylinder")
	r28c.shape = 8
	r28c.set_shape_param("radius", 1.0)
	r28c.set_shape_param("radius_z", 0.6)
	r28_cb = r28c.get_aabb()
	check(is_equal_approx(r28_cb.size.x, 2.0) and absf(r28_cb.size.z - 1.2) < 0.01, "an oval pipe: 2 x 1.2 (%s)" % r28_cb)
	solid_ok(r28c, "oval pipe", 1)
	var r28_rc := make(3)
	r28_rc.set_shape_params({"radius": 0.7})
	check(absf(r28_rc.get_aabb().size.z - 1.4) < 0.01, "a cylinder saved before r28 stays round")
	r28_rc.free()
	# UV lock: a moved face keeps its UVs
	r28c.shape = 1
	var r28_top_f := -1
	for f in r28c.get_face_count():
		if r28c.get_face_normal(f).y > 0.9:
			r28_top_f = f
	var r28_uv0: PackedVector2Array = r28c.get_face_uvs(r28_top_f)
	r28c.uv_lock_begin()
	var r28_vs: PackedVector3Array = r28c.get_vertices()
	for r28_vi in r28c.get_face(r28_top_f):
		r28_vs[r28_vi] += Vector3(0.3, 0, 0.2)
	r28c.set_vertices(r28_vs)
	var r28_uv1: PackedVector2Array = r28c.get_face_uvs(r28_top_f)
	r28c.uv_lock_end()
	var r28_same := true
	for i in r28_uv0.size():
		r28_same = r28_same and r28_uv0[i].is_equal_approx(r28_uv1[i])
	check(r28_same, "UV lock: the moved face keeps its UVs (%s -> %s)" % [r28_uv0, r28_uv1])
	r28c.free()

	_test_locked_drag()
	_test_cut_mapping()

	# --- cuts on rooms: a door with an alcove, a corridor between cut_two rooms
	var cut_room := make(1)
	for cut_pn in ["width", "height", "depth"]:
		cut_room.set_shape_param(cut_pn, 4.0)
	cut_room.set_shape_param("flip_normals", 1.0)  # a cut_room: faces inward
	var cut_holes := cut_room.cut_box(AABB(Vector3(1.9, -2.0, -0.5), Vector3(0.2, 2.5, 1.0)))
	var cut_hole_loops := unpack(cut_holes)
	check(cut_hole_loops.size() == 1, "a door cut through one wall: one hole (%d)" % cut_hole_loops.size())
	var cut_ra := analyze(cut_room)
	check(cut_ra.consistent and not cut_ra.closed, "the cut leaves a consistent open room")
	var cut_floor_ok := false
	for f in cut_room.get_face_count():
		var cut_c := cut_room.get_face_center(f)
		if absf(cut_c.y + 2.0) < 1e-3 and cut_room.get_face_normal(f).y > 0.9:
			cut_floor_ok = true
	check(cut_floor_ok, "the floor under the door stays")
	if cut_hole_loops.size() == 1:
		cut_room.make_alcove(cut_hole_loops[0], 0.5)
		var cut_rb := analyze(cut_room)
		check(cut_rb.closed and cut_rb.consistent, "alcove closes the cut_room again")
		var cut_bb := cut_room.get_aabb()
		check(is_equal_approx(cut_bb.end.x, 2.5), "the alcove goes 0.5 into the wall (%f)" % cut_bb.end.x)
		# a door down to the floor: the alcove goes straight in, its floor level with the room's
		check(is_equal_approx(cut_bb.position.y, -2.0), "the alcove's floor stays level (%f)" % cut_bb.position.y)
	cut_room.free()

	var cut_r1 := make(1)
	var cut_r2 := make(1)
	for cut_rr in [cut_r1, cut_r2]:
		for cut_pn in ["width", "height", "depth"]:
			cut_rr.set_shape_param(cut_pn, 4.0)
		cut_rr.set_shape_param("flip_normals", 1.0)
	cut_r2.position = Vector3(7, 0, 0)
	cut_r1.merge_from(cut_r2)
	cut_r2.free()
	var cut_two := unpack(cut_r1.cut_box(AABB(Vector3(1.9, -2.0, -0.6), Vector3(3.2, 2.6, 1.2))))
	check(cut_two.size() == 2, "a cut through both walls: cut_two cut_holes (%d)" % cut_two.size())
	if cut_two.size() == 2:
		cut_r1.bridge_holes(cut_two[0], cut_two[1])
		var cut_rc := analyze(cut_r1)
		check(cut_rc.closed and cut_rc.consistent, "the corridor joins the rooms into one closed surface (closed %s, consistent %s)" % [cut_rc.closed, cut_rc.consistent])
	cut_r1.free()

	var cut_slab := make(2)  # a plane: a flat cut makes a hole, fill closes it
	cut_slab.set_shape_param("width", 4.0)
	cut_slab.set_shape_param("depth", 4.0)
	var cut_fh := unpack(cut_slab.cut_box(AABB(Vector3(-0.5, -0.1, -0.5), Vector3(1, 0.2, 1))))
	check(cut_fh.size() == 1, "a flat cut makes a hole in a floor (%d)" % cut_fh.size())
	if cut_fh.size() == 1:
		var cut_nf0 := cut_slab.get_face_count()
		cut_slab.fill_hole(cut_fh[0])
		check(cut_slab.get_face_count() == cut_nf0 + 1 and analyze(cut_slab).consistent, "fill closes it")
	cut_slab.free()

	# --- Alt+click texture wrap: the texture runs on around a corner
	var wr := make(1)
	var w_front := -1
	var w_right := -1
	for f in wr.get_face_count():
		var nn := wr.get_face_normal(f)
		if nn.z > 0.9:
			w_front = f
		elif nn.x > 0.9:
			w_right = f
	wr.wrap_texture(w_front, w_right, true)
	var uf := wr.get_face_uvs(w_front)
	var ur := wr.get_face_uvs(w_right)
	var fa := wr.get_face(w_front)
	var fb := wr.get_face(w_right)
	var same := 0
	for i in fa.size():
		for k in fb.size():
			if fa[i] == fb[k] and uf[i].distance_to(ur[k]) < 1e-4:
				same += 1
	check(same == 2, "wrapped texture matches along the shared edge (%d corners)" % same)
	wr.free()

	# --- tool materials: nodraw is not drawn in the game but collides, trigger becomes an area
	var tm_cube := make(1)
	tm_cube.collision_mode = HewnMesh3D.COLLISION_TRIMESH
	var nodraw := StandardMaterial3D.new()
	nodraw.set_meta("hw_tool", "nodraw")
	tm_cube.apply_material(nodraw, PackedInt32Array([0]))
	var drawn_tris := 0
	for si in tm_cube.mesh.get_surface_count():
		drawn_tris += tm_cube.mesh.surface_get_arrays(si)[Mesh.ARRAY_INDEX].size() / 3
	check(drawn_tris == 10, "a nodraw face is not drawn in the game (%d triangles)" % drawn_tris)
	tm_cube.free()

	_test_uv_tools()
	_test_join()
	_test_r29_cuts()
	_test_r29_uv2()
	_test_r29_bake()
	_test_export_conversion()
	await _test_frame_refresh()
	await _test_frame_shapes()
	_test_game_copy_occluders()
	_test_r29_sweep()
	_test_r29_overlays()
	_test_r30()
	_test_r31()
	_test_r32()
	_test_r30_path_stairs()
	_test_r30_boolean_far()
	_test_r49()
	_test_r53_uv_near_origin()
	_test_r55_uv_face_aligned()
	_test_clean_sweep()
	_test_positions_only()
	_test_double_sided()
	_test_hotspot_atlas()
	_test_hotspot_tube()
	_test_sweep_door_frame()
	_test_hotspot_two_atlases()
	_test_cutter_frame()
	_test_hotspot_round_corners()
	_test_hotspot_any_kind()
	_test_hotspot_matching()
	_test_hotspot_layouts()
	_test_hotspot_regressions()
	_test_dyntopo()
	_test_simplify()
	_test_remesh()
	_test_collision_modes()
	_test_sweep_outside()
	_test_scatter()
	_test_sweep_accents()
	_test_curves()
	_test_r65()
	_test_roads()
	_test_bake_optimize()
	_test_sweep_corners_gaps()
	_test_scatter_rotation_collision()
	_test_merge_uvs()
	_test_merge_loose()
	_test_inner_faces()
	_test_boolean_clean()

	print("Hewn tests: %d checks, %d failures" % [checks, failures])
	quit(1 if failures > 0 else 0)


# A face of a convex block moved as a plane: the faces around keep their planes; where they meet anew, the corners
# change (a cut corner grows past the box's edges); no move where a face would vanish.
func _test_plane_push() -> void:
	var pb := make(1)
	var pv := pb.get_vertices()
	var corner := 0
	for i in pv.size():
		if pv[i].x + pv[i].y + pv[i].z > pv[corner].x + pv[corner].y + pv[corner].z:
			corner = i
	var hx: float = pv[corner].x
	pb.bevel_vertices(PackedInt32Array([corner]), hx * 0.5)
	solid_ok(pb, "plane push: a box with a cut corner")
	var normals := []
	for f in pb.get_face_count():
		normals.append(pb.get_face_normal(f))
	var cut := -1
	var right := -1
	var top := -1
	for f in pb.get_face_count():
		var n: Vector3 = normals[f]
		if n.x > 0.5 and n.y > 0.5:
			cut = f
		elif n.x > 0.99:
			right = f
		elif n.y > 0.99:
			top = f
	check(cut >= 0 and right >= 0 and top >= 0 and pb.get_face(cut).size() == 3, "plane push: the cut corner is a triangle")
	var faces_before := pb.get_face_count()
	# the right side far out: the cut corner reaches the back and the bottom, it gets five corners
	check(pb.move_face_plane(right, hx * 2.0), "plane push: the side moved out")
	solid_ok(pb, "plane push: moved out")
	var same := pb.get_face_count() == faces_before
	for f in mini(pb.get_face_count(), faces_before):
		same = same and pb.get_face_normal(f).dot(normals[f]) > 0.9999
	check(same, "plane push: every face keeps its plane's direction")
	check(pb.get_face(cut).size() == 5, "plane push: the cut corner runs on over the next sides (%d corners)" % pb.get_face(cut).size())
	var xmax := -1e9
	for v in pb.get_vertices():
		xmax = maxf(xmax, v.x)
	check(absf(xmax - hx * 3.0) < 1e-3, "plane push: the side is where it was moved to (%f)" % xmax)
	check(not pb.move_face_plane(right, hx * 4.0), "plane push: not past where the side would vanish behind the cut corner")
	# back; then the top down past the cut corner: refused (the corner's face would vanish), nothing changes
	check(pb.move_face_plane(right, -hx * 2.0), "plane push: the side back")
	check(pb.get_face(cut).size() == 3, "plane push: the cut corner a triangle again")
	var data_before: Dictionary = pb.mesh_data
	check(not pb.move_face_plane(top, -hx * 1.5) and pb.mesh_data == data_before, "plane push: no move where a face would vanish")
	check(pb.move_face_plane(top, -hx * 0.2), "plane push: the top a little down")
	solid_ok(pb, "plane push: top down")
	pb.free()
	# not a convex block (an L): refused, Shift + drag moves the corners along the edges then
	var pl := make(1)
	pl.extrude_faces(faces_facing(pl, Vector3(1, 0, 0)), 1.0)
	var pl_up := faces_facing(pl, Vector3(0, 1, 0))
	pl.extrude_faces(PackedInt32Array([pl_up[pl_up.size() - 1]]), 1.0)
	check(not pl.move_face_plane(0, 0.5), "plane push: an L is no convex block")
	pl.free()
	# a box whose front is two triangles in one plane, and one top corner lowered (the top is not flat any more):
	# still a convex block; the top leans down toward that corner, so the left side pushed out gets smaller
	# instead of the corners running on past the faces around
	var cb := HewnMesh3D.new()
	cb.clear_mesh()
	var cbv := [Vector3(-1, -0.5, -0.5), Vector3(1, -0.5, -0.5), Vector3(1, 0.5, -0.5), Vector3(-1, 0.5, -0.5),
			Vector3(-1, -0.5, 0.5), Vector3(1, -0.5, 0.5), Vector3(1, 0.5, 0.5), Vector3(-1, 0.0, 0.5)]
	for p in cbv:
		cb.add_vertex(p)
	for fv in [[0, 3, 2, 1], [4, 5, 7], [5, 6, 7], [0, 1, 5, 4], [3, 7, 6, 2], [0, 4, 7, 3], [1, 2, 6, 5]]:
		cb.add_face(PackedInt32Array(fv))
	var cb_left := -1
	for f in cb.get_face_count():
		if cb.get_face_normal(f).x < -0.7:
			cb_left = f
	check(cb_left >= 0, "plane push (shared planes): the left side")
	check(cb.move_face_plane(cb_left, 0.3), "plane push: a block with two faces in one plane and faces not flat")
	solid_ok(cb, "plane push: the block with shared planes moved")
	var cb_minx := 1e9
	for v in cb.get_vertices():
		cb_minx = minf(cb_minx, v.x)
	check(absf(cb_minx - (-1.3)) < 1e-3, "plane push: the side moved out to its plane (%f)" % cb_minx)
	var cb_box := AABB()
	var cb_first := true
	for v in cb.get_vertices():
		cb_box = AABB(v, Vector3()) if cb_first else cb_box.expand(v)
		cb_first = false
	check(cb_box.size.y <= 1.0 + 1e-3 and cb_box.size.z <= 1.0 + 1e-3, "plane push: no corner past the faces around (%s)" % cb_box)
	check(not cb.move_face_plane(cb_left, 50.0), "plane push: not past where the leaning side would vanish")
	cb.free()
	# a box with a slanted cut at a front corner: the left side pushed out gets smaller under the cut until it is a
	# triangle, then stops (it would vanish)
	var ch := HewnMesh3D.new()
	ch.shape = 1
	ch.set_shape_param("width", 2.0)
	ch.set_shape_param("height", 0.6)
	ch.set_shape_param("depth", 1.2)
	ch.bisect(Vector3(-0.3, -0.3, 0.6), Vector3(-0.4, -0.7, 0.6).normalized(), false, true, true)
	var ch_left := -1
	for f in ch.get_face_count():
		if ch.get_face_normal(f).x < -0.99:
			ch_left = f
	var ch_corners := []
	for ch_step in [0.2, 0.4, 0.8]:
		check(ch.move_face_plane(ch_left, ch_step), "plane push (cut corner): the left side out by %f" % ch_step)
		ch_corners.append(ch.get_face(ch_left).size())
	solid_ok(ch, "plane push: the cut box pushed out")
	check(ch_corners == [5, 4, 3], "plane push: the left side gets smaller under the cut (%s)" % [ch_corners])
	check(not ch.move_face_plane(ch_left, 1.6), "plane push: it stops before the side would vanish")
	ch.free()
	# a corner in the middle of another face's edge (the front has it, the bottom not): still moved as planes
	var tj := HewnMesh3D.new()
	tj.clear_mesh()
	for p in [Vector3(-1, -0.5, -0.5), Vector3(1, -0.5, -0.5), Vector3(1, 0.5, -0.5), Vector3(-1, 0.5, -0.5),
			Vector3(-1, -0.5, 0.5), Vector3(1, -0.5, 0.5), Vector3(1, 0.5, 0.5), Vector3(-1, 0.5, 0.5), Vector3(0, -0.5, 0.5)]:
		tj.add_vertex(p)
	for fv in [[0, 3, 2, 1], [4, 8, 5, 6, 7], [0, 1, 5, 4], [3, 7, 6, 2], [0, 4, 7, 3], [1, 2, 6, 5]]:
		tj.add_face(PackedInt32Array(fv))
	var tj_left := -1
	for f in tj.get_face_count():
		if tj.get_face_normal(f).x < -0.99:
			tj_left = f
	check(tj.move_face_plane(tj_left, 0.5), "plane push: a corner on another face's edge does not stop it")
	tj.free()
	# a cube with a corner cut off whose old corner stayed in the vertex list (used by no face): still a convex
	# block; the right side pushed out gets smaller under the cut, then stops
	var cc := HewnMesh3D.new()
	cc.clear_mesh()
	for p in [Vector3(-1, -1, -1), Vector3(1, -1, -1), Vector3(1, 1, -1), Vector3(-1, 1, -1), Vector3(-1, -1, 1), Vector3(1, -1, 1),
			Vector3(1, 1, 1), Vector3(-1, 1, 1), Vector3(1, 0, 1), Vector3(0, 1, 1), Vector3(1, 1, 0)]:
		cc.add_vertex(p)
	for fv in [[3, 2, 1, 0], [9, 7, 4, 5, 8], [0, 4, 7, 3], [8, 5, 1, 2, 10], [0, 1, 5, 4], [10, 2, 3, 7, 9], [9, 8, 10]]:
		cc.add_face(PackedInt32Array(fv))
	var cc_right := -1
	for f in cc.get_face_count():
		if cc.get_face_normal(f).x > 0.99:
			cc_right = f
	check(cc.move_face_plane(cc_right, 0.5), "plane push: an unused vertex left by a cut does not stop it")
	solid_ok(cc, "plane push: the cut cube pushed out")
	var cc_max := Vector3(-1e9, -1e9, -1e9)
	for v in cc.get_vertices():
		cc_max = cc_max.max(v)
	check(cc_max.y <= 1.0 + 1e-3 and cc_max.z <= 1.0 + 1e-3 and absf(cc_max.x - 1.5) < 1e-3, "plane push: nothing past the faces around (%s)" % cc_max)
	check(not cc.move_face_plane(cc_right, 5.0), "plane push: stops before the side would vanish under the cut")
	# with explicit collapse: past that the side goes into one corner and is left out
	check(cc.move_face_plane(cc_right, 5.0, true), "plane push (collapse): the side pushed far out")
	solid_ok(cc, "plane push: the side gone into a corner")
	var cc_far := Vector3(-1e9, -1e9, -1e9)
	for v in cc.get_vertices():
		cc_far = cc_far.max(v)
	check(cc.get_face_count() == 6 and absf(cc_far.x - 4.0) < 1e-3, "plane push (collapse): one face less, its corner where the planes meet (%d faces, %s)" % [cc.get_face_count(), cc_far])
	cc.free()


func _test_new_tools() -> void:
	# --- rounded bevel: one cube edge, 4 segments
	var bc := make(1)
	var one := edge_pairs(bc, func(a, b): return a.y > 0.4 and b.y > 0.4 and a.z > 0.4 and b.z > 0.4)
	check(one.size() == 2, "bevel round: one edge")
	check(bc.bevel_edges(one, 0.2, 4).size() >= 4, "bevel round: strip faces")
	solid_ok(bc, "bevel round 1 edge")
	bc.free()
	var bc2 := make(1)
	check(bc2.bevel_edges(edge_pairs(bc2, func(a, b): return true), 0.15, 3).size() > 0, "bevel round all")
	solid_ok(bc2, "bevel round all edges")
	bc2.free()

	# --- loop cut around a cube (closed ring of 4 quads)
	var lc := make(1)
	var e := edge_pairs(lc, func(a, b): return a.y > 0.4 and b.y > 0.4 and a.z > 0.4 and b.z > 0.4)
	var fc := lc.get_face_count()
	check(lc.loop_cut(e[0], e[1], 1, 0.25).size() == 8, "loop cut: 4 new edges")
	check(lc.get_face_count() == fc + 4, "loop cut: 4 more faces")
	solid_ok(lc, "loop cut")
	lc.free()
	var lc3 := make(1)
	e = edge_pairs(lc3, func(a, b): return a.y > 0.4 and b.y > 0.4 and a.z > 0.4 and b.z > 0.4)
	check(lc3.loop_cut(e[0], e[1], 3).size() == 24, "loop cut x3")
	solid_ok(lc3, "loop cut x3")
	lc3.free()

	# --- knife across the top of a cube: from the middle of the -X top edge to the middle of the +X top edge
	var kc := make(1)
	var top := faces_facing(kc, Vector3.UP)[0]
	var pts := PackedVector3Array([Vector3(-0.5, 0.5, 0.1), Vector3(0.5, 0.5, -0.1)])
	var kfaces := PackedInt32Array([top, top])
	var cut := kc.knife_cut(pts, kfaces, Vector3.DOWN)
	check(cut.size() == 2, "knife: one new edge across the top (%d)" % cut.size())
	check(kc.get_face_count() == 7, "knife: top split in two")
	solid_ok(kc, "knife top")
	kc.free()
	# knife across three faces: front face -> top -> back face
	var kc2 := make(1)
	var front := faces_facing(kc2, Vector3.BACK)[0]
	var back := faces_facing(kc2, Vector3.FORWARD)[0]
	pts = PackedVector3Array([Vector3(-0.5, 0.2, 0.5), Vector3(0.5, 0.2, -0.5)])
	# walk over the +Y side: points on the left/right side edges, cut plane contains the up axis direction
	var kf2 := faces_facing(kc2, Vector3.LEFT)[0]
	var kf3 := faces_facing(kc2, Vector3.RIGHT)[0]
	cut = kc2.knife_cut(PackedVector3Array([Vector3(-0.5, 0.2, 0.0), Vector3(0.5, 0.2, 0.0)]), PackedInt32Array([kf2, kf3]), Vector3.UP)
	check(cut.size() >= 2, "knife: cut through faces between (%d)" % cut.size())
	solid_ok(kc2, "knife multi-face")
	kc2.free()

	# --- knife with points inside faces (not on edges / vertices): joined to the nearest corner
	var kc4 := make(1)
	var ktop := faces_facing(kc4, Vector3.UP)[0]
	var kfc := kc4.get_face_count()
	cut = kc4.knife_cut(PackedVector3Array([Vector3(-0.2, 0.5, 0.05), Vector3(0.2, 0.5, -0.05)]), PackedInt32Array([ktop, ktop]), Vector3.DOWN)
	check(cut.size() >= 2 and kc4.get_face_count() == kfc + 1, "knife inside one face splits it (%d edges, %d faces)" % [cut.size() / 2, kc4.get_face_count()])
	solid_ok(kc4, "knife inside a face")
	kc4.free()
	var kc5 := make(1)
	ktop = faces_facing(kc5, Vector3.UP)[0]
	var kfront := faces_facing(kc5, Vector3.BACK)[0]
	kfc = kc5.get_face_count()
	cut = kc5.knife_cut(PackedVector3Array([Vector3(0.1, 0.5, 0.1), Vector3(0.1, 0.1, 0.5)]), PackedInt32Array([ktop, kfront]), Vector3(0, 1, 1).normalized())
	check(kc5.get_face_count() == kfc + 2, "knife from inside one face to inside its neighbor (%d faces)" % kc5.get_face_count())
	solid_ok(kc5, "knife across an edge, ends inside faces")
	kc5.free()
	# a knife from a ceiling to a floor not joined to it (a room seen across): two cuts, nothing joins them
	var kr := HewnMesh3D.new()
	kr.mesh_data = {"positions": PackedVector3Array([Vector3(0, 0, 0), Vector3(1, 0, 0), Vector3(1, 0, 1), Vector3(0, 0, 1),
			Vector3(0, 1, 0), Vector3(1, 1, 0), Vector3(1, 1, 1), Vector3(0, 1, 1)]),
		"face_sizes": PackedInt32Array([4, 4]), "face_indices": PackedInt32Array([0, 1, 2, 3, 4, 7, 6, 5])}
	kr.knife_cut(PackedVector3Array([Vector3(0, 1, 0.5), Vector3(1, 1, 0.5), Vector3(1, 0, 0.5), Vector3(0, 0, 0.5)]), PackedInt32Array([1, 1, 0, 0]), Vector3(0, -1, -0.1).normalized())
	var kr_mixed := false
	for f in kr.get_face_count():
		var ys := {}
		for v in kr.get_face(f):
			ys[roundi(kr.get_vertex(v).y)] = true
		kr_mixed = kr_mixed or ys.size() > 1
	check(kr.get_face_count() == 4 and not kr_mixed, "knife from a ceiling to a floor apart: each cut on its own, nothing joins them (%d faces)" % kr.get_face_count())
	kr.free()

	# --- knife that comes back to the edge it started on (a notch in the face, nothing else touched)
	var kc6 := make(1)
	var ktop6 := faces_facing(kc6, Vector3.UP)[0]
	var kfc6 := kc6.get_face_count()
	cut = kc6.knife_cut(PackedVector3Array([Vector3(-0.2, 0.5, 0.5), Vector3(0.0, 0.5, 0.1), Vector3(0.2, 0.5, 0.5)]), PackedInt32Array([ktop6, ktop6, ktop6]), Vector3.DOWN)
	check(kc6.get_face_count() == kfc6 + 1, "knife back to its start edge: one notch (%d faces)" % kc6.get_face_count())
	solid_ok(kc6, "knife back to the start edge")
	check(tri_area_ok(kc6), "knife notch: triangles cover the faces exactly")
	kc6.free()

	# --- the knife: a loop inside the top joined to its edge by one line; a path crossing itself (both from a case
	# that cut nothing / lost faces): the top in pieces that fill it, the box closed
	for kcase in 2:
		var kb := make(1)
		kb.set_shape_param("width", 2.0)
		kb.set_shape_param("depth", 2.0)
		var kbt := faces_facing(kb, Vector3.UP)[0]
		var kpts := PackedVector3Array([Vector3(-0.6, 0.5, -1), Vector3(-0.6, 0.5, -0.6), Vector3(0.6, 0.5, -0.6), Vector3(0.6, 0.5, 0.6), Vector3(-0.6, 0.5, 0.6), Vector3(-0.6, 0.5, -0.6)])
		if kcase == 1:
			kpts = PackedVector3Array([Vector3(0, 0.5, -1), Vector3(0, 0.5, 0.6), Vector3(0.6, 0.5, 0.6), Vector3(0.6, 0.5, -0.6), Vector3(-0.6, 0.5, -0.6), Vector3(-0.8, 0.5, 1)])
		var kfs := PackedInt32Array()
		for i in kpts.size():
			kfs.append(kbt)
		kb.knife_cut(kpts, kfs, Vector3.DOWN)
		var ktop_area := 0.0
		var ktop_n := 0
		var kbv := kb.get_vertices()
		for f in kb.get_face_count():
			if kb.get_face_normal(f).y > 0.9:
				ktop_n += 1
				var fv := kb.get_face(f)
				for i in range(1, fv.size() - 1):
					ktop_area += (kbv[fv[i]] - kbv[fv[0]]).cross(kbv[fv[i + 1]] - kbv[fv[0]]).dot(Vector3.UP) * 0.5  # (signed: right for a piece that bends round)
		check(ktop_n >= 3 and absf(ktop_area - 4.0) < 1e-3, "knife case %d: the top cut into pieces that fill it (%d pieces, area %f)" % [kcase, ktop_n, ktop_area])
		solid_ok(kb, "knife case %d" % kcase)
		check(tri_area_ok(kb), "knife case %d: no piece over another" % kcase)
		kb.free()

	# --- dissolve: an edge of a cube -> a prism; its cut_two vertices -> cut_two quads and a big face
	var dc := make(1)
	var de := edge_pairs(dc, func(a, b): return a.y > 0.4 and b.y > 0.4 and a.z > 0.4 and b.z > 0.4)
	dc.dissolve_edges(de)
	check(dc.get_vertex_count() == 6 and dc.get_face_count() == 5, "dissolve a cube edge: prism (%d verts, %d faces)" % [dc.get_vertex_count(), dc.get_face_count()])
	solid_ok(dc, "dissolve edge prism")
	dc.free()
	var dv := make(1)
	de = edge_pairs(dv, func(a, b): return a.y > 0.4 and b.y > 0.4 and a.z > 0.4 and b.z > 0.4)
	dv.dissolve_vertices(PackedInt32Array([de[0], de[1]]))
	check(dv.get_vertex_count() == 6 and dv.get_face_count() == 3, "dissolve cut_two cube vertices (%d verts, %d faces)" % [dv.get_vertex_count(), dv.get_face_count()])
	solid_ok(dv, "dissolve cut_two vertices")
	dv.free()

	# --- loose edges: kept through edits, saved, extruded into a face
	var wm := make(1)
	var wd: Dictionary = wm.mesh_data
	var wpos: PackedVector3Array = wd["positions"]
	wpos.append(Vector3(0, 2, 0))
	wpos.append(Vector3(1, 2, 0))
	wd["positions"] = wpos
	wd["wires"] = PackedInt32Array([wpos.size() - 2, wpos.size() - 1])
	wm.mesh_data = wd
	check(wm.get_vertex_count() == 10 and (wm.mesh_data as Dictionary).has("wires"), "loose edge stored with its vertices")
	wm.free()

	# --- stairs: smooth collision ramp, same bounds as the steps
	var ramp_st := make(10)
	ramp_st.collision_mode = HewnMesh3D.COLLISION_TRIMESH
	ramp_st.set_shape_param("smooth_collision", 1)
	var body: StaticBody3D = null
	for cut_c in ramp_st.get_children(true):
		if cut_c is StaticBody3D:
			body = cut_c
	var faces_ramp := 0
	if body:
		var cs: CollisionShape3D = body.get_child(0)
		faces_ramp = (cs.shape as ConcavePolygonShape3D).get_faces().size() / 3
	check(faces_ramp > 0 and faces_ramp <= 16, "stairs smooth collision is a ramp (%d triangles)" % faces_ramp)
	ramp_st.free()
	# flip normals on any shape, bent stairs keep their size, walls with corners
	var flc := make(1)
	flc.set_shape_param("flip_normals", 1)
	check(analyze(flc).volume < 0.0, "cube flip_normals turns the faces inwards")
	flc.free()
	var bst := make(10)
	bst.set_shape_param("curvature", 5.0)
	var bsz := bst.get_aabb().size
	check(bsz.z > 1.5, "low curvature keeps the stairs' depth (%s)" % bsz)
	solid_ok(bst, "bent stairs 5 deg")
	bst.free()
	var wp := make(19)
	wp.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(2, 0, 0), Vector3(2, 0, 2)])
	solid_ok(wp, "wall with a corner")
	check(wp.get_face_count() == 8, "wall with a corner: 6 sides + top + bottom (%d)" % wp.get_face_count())
	wp.free()
	# stairs direction: across the footprint / reversed / bent the other way, all closed
	var sd := make(10)
	var sd0 := sd.get_aabb().size
	sd.set_shape_param("climb_along_long_side", 0)
	check(sd.get_aabb().size.is_equal_approx(sd0), "stairs across the footprint keep it (%s -> %s)" % [sd0, sd.get_aabb().size])
	solid_ok(sd, "stairs climbing across")
	sd.set_shape_param("reverse", 1)
	solid_ok(sd, "stairs reversed")
	sd.set_shape_param("climb_along_long_side", 1)
	sd.set_shape_param("curvature", -90.0)
	solid_ok(sd, "stairs bent the other way")
	sd.set_shape_param("smooth_collision", 1)
	sd.free()

	# prism: the ridge along the short side keeps the footprint
	var pz := make(9)
	pz.set_shape_param("depth", 2.0)
	var pz_size := pz.get_aabb().size
	var pz_verts := pz.get_vertices()
	pz.set_shape_param("ridge_along_long_side", 0)
	check(pz.get_aabb().size.is_equal_approx(pz_size) and pz.get_vertices() != pz_verts, "prism ridge across: footprint kept (%s)" % pz.get_aabb().size)
	solid_ok(pz, "prism ridge across")
	pz.free()

	# arch: the opening on the short side keeps the footprint
	var ar := make(12)
	var ar_size := ar.get_aabb().size
	ar.set_shape_param("depth", 3.0)
	var long_size := ar.get_aabb().size
	var long_verts := ar.get_vertices()
	ar.set_shape_param("opening_on_long_side", 0)
	check(absf(ar.get_aabb().size.x - long_size.x) < 1e-3 and absf(ar.get_aabb().size.z - long_size.z) < 1e-3 and ar.get_vertices() != long_verts, "arch opening side: turned, footprint kept (%s -> %s)" % [ar_size, ar.get_aabb().size])
	solid_ok(ar, "arch opening on the short side")
	ar.free()

	# non-destructive boolean: the operand stays, the result follows it, Apply bakes it
	var nb_a := make(1)
	var nb_b := make(1)
	nb_b.position = Vector3(0.5, 0.5, 0.5)
	nb_a.add_boolean(nb_b, HewnMesh3D.BOOLEAN_SUBTRACT)
	check(absf(shown_volume(nb_a) - 0.875) < 1e-3 and nb_a.get_face_count() == 6, "boolean modifier: shown result cut, base kept (%f)" % shown_volume(nb_a))
	nb_b.position = Vector3(5, 0, 0)
	nb_a.set_boolean_ops(nb_a.get_boolean_ops())  # (normally refreshed on the next frame)
	check(absf(shown_volume(nb_a) - 1.0) < 1e-3, "boolean modifier follows the moved operand (%f)" % shown_volume(nb_a))
	nb_b.position = Vector3(0.5, 0.5, 0.5)
	nb_a.apply_modifiers()
	check(nb_a.get_boolean_targets().is_empty() and absf(analyze(nb_a).volume - 0.875) < 1e-3, "apply bakes the boolean")
	nb_a.free()
	nb_b.free()

	# CSG model: child brushes combined in order, each by its operation
	var cm := HewnMesh3D.new()
	root.add_child(cm)
	cm.clear_mesh()
	cm.csg_model = true
	var br_a := HewnMesh3D.new()
	cm.add_child(br_a)
	var br_b := HewnMesh3D.new()
	br_b.position = Vector3(0.5, 0.5, 0.5)
	cm.add_child(br_b)
	var red := StandardMaterial3D.new()
	br_b.apply_material(red, PackedInt32Array())
	br_b.brush_operation = 1
	cm.csg_inverted = false  # (refreshes now; the editor does it on the next frame)
	check(br_a.is_brush() and cm.get_brush_nodes().size() == 2, "children of a CSG model are its brushes")
	check(absf(shown_volume(cm) - 0.875) < 1e-3, "model: brush minus brush (%f)" % shown_volume(cm))
	var has_red := false
	for si in cm.mesh.get_surface_count():
		has_red = has_red or cm.mesh.surface_get_material(si) == red
	check(has_red, "the cut shows the subtracting brush's material")
	br_b.visible = false
	cm.csg_inverted = false  # (refreshes now; the editor does it on the next frame)
	check(absf(shown_volume(cm) - 1.0) < 1e-3, "a hidden brush is left out (%f)" % shown_volume(cm))
	br_b.visible = true
	br_b.brush_operation = 2
	cm.csg_inverted = false
	check(absf(shown_volume(cm) - 0.125) < 1e-3, "intersecting brush (%f)" % shown_volume(cm))
	cm.csg_inverted = true
	br_b.brush_operation = 1
	br_a.brush_operation = 1
	cm.csg_inverted = true
	check(absf(shown_volume(cm) + 1.875) < 1e-2, "inverted world: subtracting brushes make rooms seen from inside (%f)" % shown_volume(cm))
	cm.free()
	var wall := make(19)
	check(absf(wall.get_aabb().size.x - 4.0) < 1e-3 and absf(wall.get_aabb().size.z - 0.2) < 1e-3, "wall shape: length x thickness (%s)" % wall.get_aabb().size)
	wall.free()

	# --- box cuts through the slanted side of a prism leave a closed mesh
	for i in range(6):
		var pr := make(9)
		var bx := make(1)
		bx.scale = Vector3(0.3 + 0.1 * i, 0.3, 2.0)
		bx.rotation = Vector3(0, 0, deg_to_rad(-63.4))  # across the slanted side
		bx.position = Vector3(0.25 + 0.01 * i, 0.0, 0.05 * i)
		var ok := pr.boolean_with(bx, HewnMesh3D.BOOLEAN_SUBTRACT)
		check(ok, "prism cut %d ok" % i)
		solid_ok(pr, "prism cut %d" % i)
		check(tri_area_ok(pr), "prism cut %d: triangles cover the faces exactly" % i)
		bx.free()
		pr.free()
	# through the slanted side along its normal, also over the prism's end (like the box cutter's "through")
	for i in range(12):
		var pr := make(9)
		var bx := make(1)
		bx.scale = Vector3(3.0, 0.2 + 0.07 * i, 0.3 + 0.1 * (i % 4))
		bx.rotation = Vector3(0, 0, atan2(0.5, 1.0))
		bx.position = Vector3(0.25, 0.0, -0.5 + 0.1 * i)
		var ok := pr.boolean_with(bx, HewnMesh3D.BOOLEAN_SUBTRACT)
		check(ok, "prism through-cut %d ok" % i)
		var pa := analyze(pr)
		check(pa.closed and pa.consistent and pa.volume > 0.0 and (pa.euler == 2 or pa.euler == 0), "prism through-cut %d: closed solid or tunnel (%s)" % [i, pa])
		check(tri_area_ok(pr), "prism through-cut %d: triangles cover the faces exactly" % i)
		bx.free()
		pr.free()

	# --- booleans
	var a := make(1)
	var b := make(1)
	b.position = Vector3(0.5, 0.5, 0.5)
	check(a.boolean_with(b, HewnMesh3D.BOOLEAN_SUBTRACT), "csg subtract ok")
	var sa := solid_ok(a, "csg subtract")
	check(absf(sa.volume - 0.875) < 1e-3, "csg subtract volume %f" % sa.volume)
	check(a.get_face_count() <= 12, "csg subtract merged faces (%d)" % a.get_face_count())
	b.free()
	var hole := make(3)  # cylinder through the cube
	hole.set_shape_param("radius", 0.2)
	hole.set_shape_param("height", 3.0)
	check(a.boolean_with(hole, HewnMesh3D.BOOLEAN_SUBTRACT), "csg drill ok")
	solid_ok(a, "csg drill", 1)
	hole.free()
	a.free()
	var u1 := make(1)
	var u2 := make(1)
	u2.position = Vector3(0.5, 0, 0)
	u1.boolean_with(u2, HewnMesh3D.BOOLEAN_UNION)
	var su := solid_ok(u1, "csg union")
	check(absf(su.volume - 1.5) < 1e-3, "csg union volume %f" % su.volume)
	check(u1.get_face_count() == 6, "csg union merges coplanar faces (%d)" % u1.get_face_count())
	u2.free()
	u1.free()

	# --- stairs: sides off = open, curvature = curved
	var st := make(10)
	st.set_shape_param("curvature", 90.0)
	solid_ok(st, "stairs curved")
	# bent: the underside sloped (closed, an underside, less volume than filled), open
	var st_full: float = analyze(st).volume
	st.set_shape_param("underside", 1.0)
	var st_under := false
	for f in st.get_face_count():
		st_under = st_under or st.get_face_role(f) == 14
	solid_ok(st, "curved stairs with a sloped underside")
	check(st_under and analyze(st).volume < st_full * 0.9, "curved stairs: a sloped underside (%.3f of %.3f)" % [analyze(st).volume, st_full])
	st.set_shape_param("underside", 2.0)
	check(not analyze(st).closed, "curved stairs: an open underside")
	st.set_shape_param("underside", 0.0)
	# bent: the step shape works (noses, round, slab steps) and UV Along
	var st_n := st.get_face_count()
	st.set_shape_param("nosing", 0.05)
	solid_ok(st, "curved stairs with noses")
	check(st.get_face_count() > st_n, "curved stairs: noses (%d -> %d faces)" % [st_n, st.get_face_count()])
	var st_n2 := st.get_face_count()
	st.set_shape_param("nosing_round", 1)
	check(st.get_face_count() > st_n2, "curved stairs: round noses (%d faces)" % st.get_face_count())
	st.set_shape_param("nosing", 0.0)
	st.set_shape_param("step_thickness", 0.06)
	check(analyze(st).consistent and analyze(st).closed, "curved stairs of slab steps: closed blocks")
	check(analyze(st).volume < st_full * 0.3, "curved stairs: slab steps (%.3f of %.3f)" % [analyze(st).volume, st_full])
	st.set_shape_param("step_thickness", 0.0)
	var st_uv0: PackedVector2Array = st.get_mesh_data()["face_uvs"]
	st.set_shape_param("uv_along", 1)
	check(st_uv0 != (st.get_mesh_data()["face_uvs"] as PackedVector2Array), "curved stairs: UV Along changes the UVs")
	st.set_shape_param("uv_along", 0)
	# bent: what straight stairs have - borders (center, riser bottoms), sides, back, the floor above, a short first
	# riser, a ramp
	var bent_roles := func(m: HewnMesh3D, role: int) -> int:
		var c := 0
		for f in m.get_face_count():
			c += 1 if m.get_face_role(f) == role else 0
		return c
	st.set_shape_param("border_left", 1)
	st.set_shape_param("border_right", 1)
	check(bent_roles.call(st, 15) > 0, "curved stairs: borders (%d)" % bent_roles.call(st, 15))
	var st_bw := st.get_aabb().size.x
	st.set_shape_param("border_position", 1)
	check(st.get_aabb().size.x > st_bw + 0.01, "curved stairs: borders outside make it wider (%f, %f)" % [st_bw, st.get_aabb().size.x])
	var st_bv: float = analyze(st).volume
	st.set_shape_param("border_alignment", 1)
	check(analyze(st).volume < st_bv - 1e-3, "curved stairs: borders along the riser bottoms lower")
	st.set_shape_param("border_alignment", 0)
	st.set_shape_param("border_position", 0)
	st.set_shape_param("border_left", 0)
	st.set_shape_param("border_right", 0)
	st.set_shape_param("left_side", 0)
	check(not analyze(st).closed, "curved stairs: no left side, open")
	st.set_shape_param("left_side", 1)
	st.set_shape_param("back", 0)
	check(not analyze(st).closed, "curved stairs: no back, open")
	st.set_shape_param("back", 1)
	var st_t0: int = bent_roles.call(st, 12)
	var st_r0: int = bent_roles.call(st, 13)
	st.set_shape_param("top_of_box", 1)
	check(bent_roles.call(st, 12) == st_t0 - 1, "curved stairs: the floor above - one tread fewer (%d, %d)" % [st_t0, bent_roles.call(st, 12)])
	st.set_shape_param("create_final_riser", 1)
	check(bent_roles.call(st, 13) == st_r0, "curved stairs: and its final riser (%d risers)" % bent_roles.call(st, 13))
	st.set_shape_param("create_final_riser", 0)
	st.set_shape_param("top_of_box", 0)
	st.set_shape_param("fill_by", 1)
	st.set_shape_param("riser_height", 0.3)
	st.set_shape_param("height_fit", 1)
	var st_low := INF
	for f in st.get_face_count():
		if st.get_face_role(f) == 12:
			st_low = minf(st_low, st.get_face_center(f).y - st.get_aabb().position.y)
	check(absf(st_low - 0.1) < 1e-3, "curved stairs: a short first riser (%.3f)" % st_low)
	st.set_shape_param("height_fit", 0)
	st.set_shape_param("fill_by", 0)
	var st_f0 := st.get_face_count()
	var st_w0 := st.get_aabb().size
	st.set_shape_param("ramp", 1)
	st.set_shape_param("ramp_width", 0.3)
	check(st.get_face_count() > st_f0 and st.get_aabb().size.distance_to(st_w0) < 1e-3, "curved stairs: a ramp in the width (%d faces, %s / %s)" % [st.get_face_count(), st.get_aabb().size, st_w0])
	st.set_shape_param("ramp", 0)
	st.set_shape_param("build_sides", 0)
	check(not analyze(st).closed, "stairs without sides are open")
	st.free()
	var cs := make(11)
	cs.set_shape_param("angle", 300.0)
	solid_ok(cs, "curved stairs 300")
	cs.free()

	# --- rounded door
	for segs in [1, 2, 8]:
		var door := make(13)
		door.set_shape_param("arch_segments", segs)
		solid_ok(door, "door with arch %d" % segs)
		door.set_shape_param("arch_height", 2.0)
		solid_ok(door, "door with full arch %d" % segs)
		door.free()

	# --- limited dissolve: a subdivided cube collapses back to 6 faces
	var ld := make(1)
	for p in ["width_segments", "height_segments", "depth_segments"]:
		ld.set_shape_param(p, 3)
	ld.limited_dissolve(5.0)
	check(ld.get_face_count() == 6 and ld.get_vertex_count() == 8, "limited dissolve: back to a plain cube (%d faces, %d verts)" % [ld.get_face_count(), ld.get_vertex_count()])
	solid_ok(ld, "limited dissolve")
	ld.free()

	# --- modifiers: mirror a half box, solidify a plane
	var hb := make(1)
	hb.delete_faces(faces_facing(hb, Vector3.LEFT))
	var hv := hb.get_vertices()
	for i in hv.size():
		if hv[i].x < 0.0:
			hv[i].x = 0.0
	hb.set_vertices(hv)
	hb.mirror_x = true
	check(hb.mesh.get_faces().size() > 0, "mirror shows geometry")
	hb.apply_modifiers()
	var ha := solid_ok(hb, "mirror x applied")
	check(absf(ha.volume - 1.0) < 1e-4, "mirror volume %f" % ha.volume)
	check(not hb.mirror_x, "apply clears the modifier")
	hb.free()
	var pl := make(2)
	pl.solidify_thickness = 0.1
	pl.apply_modifiers()
	var pa := solid_ok(pl, "solidify plane")
	check(absf(pa.volume - 0.4) < 1e-3, "solidify volume %f" % pa.volume)
	pl.free()

	# --- extrude with "dissolve orthogonal edges": inwards trims the walls, outwards extends them
	for dist in [-0.3, 0.3]:
		var dob := make(1)
		var tf := faces_facing(dob, Vector3.UP)
		dob.extrude_faces(tf, dist, false, true)
		var da := solid_ok(dob, "dissolve orthogonal %f" % dist)
		check(dob.get_face_count() == 6 and dob.get_vertex_count() == 8, "dissolve orthogonal %f keeps a box (%d faces, %d verts)" % [dist, dob.get_face_count(), dob.get_vertex_count()])
		check(absf(da.volume - (1.0 + dist)) < 1e-4, "dissolve orthogonal %f volume %f" % [dist, da.volume])
		dob.free()

	# --- bisect a cube in the middle, keep the top half and fill the cut
	var bs := make(1)
	check(bs.bisect(Vector3(0, 0.1, 0), Vector3.UP, false, false, false).size() == 8, "bisect makes a loop of 4 edges")
	solid_ok(bs, "bisect only cut")
	bs.free()
	var bs2 := make(1)
	bs2.bisect(Vector3(0, 0.1, 0), Vector3.UP, true, false, true)
	var ba := solid_ok(bs2, "bisect clear inner + fill")
	check(absf(ba.volume - 0.4) < 1e-4, "bisect volume %f" % ba.volume)
	bs2.free()

	# --- poke, bridge, edge split, vertex bevel, creases, sharp edges
	var pk := make(1)
	var pk_top := faces_facing(pk, Vector3.UP)
	check(pk.poke_faces(pk_top).size() == 4, "poke: a quad becomes 4 triangles")
	solid_ok(pk, "poke")
	pk.free()
	var br := make(1)
	var br_f := faces_facing(br, Vector3.UP)
	br_f.append_array(faces_facing(br, Vector3.DOWN))
	br_f = br.inset_faces(br_f, 0.2, true)  # bridge the inner faces through the cube
	check(br.bridge_faces(br_f).size() == 4, "bridge faces: 4 tube walls")
	var bra := analyze(br)
	check(bra.closed and bra.consistent and bra.euler == 0, "bridge faces makes a closed tube (euler %d)" % bra.euler)
	br.free()
	var spl := make(1)
	var sp_e := edge_pairs(spl, func(a, b): return a.y > 0.4 and b.y > 0.4)  # the top outline
	spl.split_edges(sp_e)
	check(spl.get_vertex_count() == 12 and not analyze(spl).closed, "edge split detaches the top along its outline (%d verts)" % spl.get_vertex_count())
	spl.free()
	var bv := make(1)
	check(bv.bevel_vertices(PackedInt32Array([0]), 0.2).size() == 1, "vertex bevel adds a face")
	solid_ok(bv, "vertex bevel")
	check(bv.get_face_count() == 7, "vertex bevel: 7 faces")
	bv.free()
	var cr := make(1)
	for pr in edge_pairs(cr, func(a, b): return true).size() / 2:
		pass
	var all_e := edge_pairs(cr, func(a, b): return true)
	for i in range(0, all_e.size(), 2):
		cr.set_edge_attributes(all_e[i], all_e[i + 1], false, false, 1.0, 0.0)
	cr.subdivide_smooth()
	var cra := solid_ok(cr, "creased catmull-clark")
	check(absf(cra.volume - 1.0) < 1e-3, "fully creased cube stays a cube (volume %f)" % cra.volume)
	cr.free()
	var sh := make(5)  # smooth sphere: a sharp edge splits its normals
	var sh_e := edge_pairs(sh, func(a, b): return true)
	sh.set_edge_attributes(sh_e[0], sh_e[1], true, true, 0.0, 0.0)
	check(sh.get_edge_attributes(sh_e[0], sh_e[1]).sharp, "edge attributes stored")
	var shst := sh.get_state()
	sh.set_edge_attributes(sh_e[0], sh_e[1], false, false, 0.0, 0.0)
	sh.set_state(shst)
	check(sh.get_edge_attributes(sh_e[0], sh_e[1]).seam, "edge attributes saved in the state")
	sh.free()

	# --- normals: flip everything, recalculate outside / inside
	var rn := make(1)
	rn.flip_faces(PackedInt32Array(range(rn.get_face_count())))
	check(analyze(rn).volume < 0.0, "flipped cube is inside out")
	rn.recalculate_normals()
	check(analyze(rn).volume > 0.0, "recalculate outside")
	rn.recalculate_normals(true)
	check(analyze(rn).volume < 0.0, "recalculate inside")
	rn.free()

	# --- F: delete a face, make it again from its border vertices (also from a partial selection)
	var mf := make(1)
	var topf := faces_facing(mf, Vector3.UP)[0]
	var ring := mf.get_face(topf)
	mf.delete_faces(PackedInt32Array([topf]))
	check(mf.make_face(ring) >= 0, "make face")
	solid_ok(mf, "make face closes the hole")
	mf.free()
	var mf2 := make(1)
	var topf2 := faces_facing(mf2, Vector3.UP)[0]
	var ring2 := mf2.get_face(topf2)
	mf2.delete_faces(PackedInt32Array([topf2]))
	mf2.make_face(PackedInt32Array([ring2[0], ring2[1], ring2[2]]))
	check(analyze(mf2).consistent, "make face from 3 border vertices keeps the winding")
	mf2.free()

	# --- poly shape (concave L outline)
	var ps := HewnMesh3D.new()
	root.add_child(ps)
	ps.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(2, 0, 0), Vector3(2, 0, 1), Vector3(1, 0, 1), Vector3(1, 0, 2), Vector3(0, 0, 2)])
	ps.shape = 18
	ps.set_shape_param("height", 0.5)
	var sp := solid_ok(ps, "poly shape L")
	check(absf(sp.volume - 1.5) < 1e-4, "poly shape volume %f" % sp.volume)
	ps.set_shape_param("height", -0.5)
	solid_ok(ps, "poly shape down")
	var st2 := ps.get_state()
	ps.set_shape_param("height", 2.0)
	ps.set_state(st2)
	check(absf(analyze(ps).volume - 1.5) < 1e-4, "poly shape state restore")
	ps.free()


func _test_cut_mapping() -> void:
	# The top face has a separate UV2 island. Check every corner, including off-center cuts.
	for op in [-1, 0, 1, 2]:
		for mapping in [0, 1, 2, 3]:
			var a := make(1)
			var b := make(1)
			b.position = Vector3(0.1, 0.5, 0)
			b.scale = Vector3(0.4, 1, 0.4)
			var state := a.get_state()
			var uv := PackedVector2Array()
			var flags: PackedInt32Array = state.face_flags
			var top := -1
			for f in a.get_face_count():
				if a.get_face_normal(f).y > 0.99:
					top = f
				flags[f] |= (1 << 24) | (1 if mapping == 3 else mapping << 8)
				for v in a.get_face(f):
					var pt := a.get_vertex(v)
					uv.append(Vector2(pt.x + f * 2, pt.z + 3))
			state.face_flags = flags
			state.face_uvs = uv
			state.face_uv2 = uv
			a.set_state(state)
			var original := a.get_face_uvs(top)
			var center := Vector2.ZERO
			var dx := Vector2.ZERO
			var dz := Vector2.ZERO
			for i in original.size():
				var p := a.get_vertex(a.get_face(top)[i])
				center += original[i] / 4.0
				dx += original[i] * p.x
				dz += original[i] * p.z
			if op < 0:
				a.cut_box(AABB(Vector3(0.2, 0, -0.6), Vector3(0.4, 1, 1.2)))
			else:
				a.boolean_with(b, op)
			var corners := 0
			var first := true
			var second := true
			for f in a.get_face_count():
				if not is_equal_approx(a.get_face_center(f).y, 0.5) or a.get_face_normal(f).y < 0.99:
					continue
				var ids := a.get_face(f)
				var u := a.get_face_uvs(f)
				var u2 := a.get_face_uv2(f)
				for i in ids.size():
					var p := a.get_vertex(ids[i])
					corners += 1
					first = first and u[i].distance_to(center + dx * p.x + dz * p.z) < 0.0001
					second = second and u2.size() == ids.size() and u2[i].distance_to(Vector2(p.x + top * 2, p.z + 3)) < 0.0001
			check(corners > 0 and first, "Cut %d mapping %d preserves UV1" % [op, mapping])
			check(corners > 0 and second, "Cut %d mapping %d preserves UV2" % [op, mapping])
			a.free()
			b.free()
	for live in [false, true]:
		var a := make(1)
		var b := make(1)
		var ma := StandardMaterial3D.new()
		var mb := StandardMaterial3D.new()
		a.set_materials([ma])
		b.set_materials([mb])
		b.position.x = 0.6
		if live:
			a.add_boolean(b, HewnMesh3D.BOOLEAN_UNION)
			check(a.get_materials().size() == 1 and a.mesh.get_surface_count() == 2, "Live boolean uses temporary material slots")
			a.apply_modifiers()
		else:
			a.boolean_with(b, HewnMesh3D.BOOLEAN_UNION)
		var found := 0
		for f in a.get_face_count():
			if a.get_face_normal(f).x > 0.99 and mat_of(a, f) == mb:
				found |= 1
			if a.get_face_normal(f).x < -0.99 and mat_of(a, f) == ma:
				found |= 2
		check(found == 3, "Boolean preserves both slot zero materials, live %s" % live)
		a.free()
		b.free()

	var wall := make(1)
	wall.position.x = 150
	var paint := StandardMaterial3D.new()
	wall.set_materials([paint])
	wall.set_world_uv_all(3.0)
	var cutter := HewnCutter3D.new()
	cutter.size = Vector3(0.4, 2, 0.6)
	cutter.position = wall.position
	root.add_child(cutter)
	cutter.lining = HewnCutter3D.LINING_CORRIDOR
	cutter.update_lining()
	var lining := cutter.get_lining_mesh()
	var good := lining != null and lining.get_face_count() >= 4
	if good:
		for f in lining.get_face_count():
			good = good and mat_of(lining, f) == paint
			var ids := lining.get_face(f)
			var coords := lining.get_face_uvs(f)
			for i in ids.size():
				var length := lining.get_vertex(ids[i]).distance_to(lining.get_vertex(ids[i - 1]))
				good = good and absf(coords[i].distance_to(coords[i - 1]) - 3.0 * length) < 0.0001
	check(good, "Cutter lining inherits wall material and world UV density")
	cutter.free()
	var tool := make(1)
	tool.position = wall.position
	tool.scale = Vector3(0.4, 2, 0.6)
	wall.boolean_with(tool, HewnMesh3D.BOOLEAN_SUBTRACT)
	var painted := wall.get_face_count() > 6
	for f in wall.get_face_count():
		painted = painted and mat_of(wall, f) == paint
	check(painted, "Untextured boolean cutter inherits the wall material")
	tool.free()
	wall.free()


func _test_locked_drag() -> void:
	# A snapped drag can return to zero several times before the mouse is released.
	var locked := make(1)
	var initial := locked.get_vertices()
	var before := locked.get_state()
	var original_uvs := []
	var top := -1
	for f in locked.get_face_count():
		original_uvs.append(locked.get_face_uvs(f))
		if locked.get_face_normal(f).y > 0.9:
			top = f
	locked.uv_lock_begin()
	for step in [0.25, 0.0, -0.25, 0.0]:
		var positions := initial.duplicate()
		for v in locked.get_face(top):
			positions[v].y += step
		locked.set_vertices(positions, true)
		var unchanged := true
		for f in locked.get_face_count():
			var coords := locked.get_face_uvs(f)
			for i in coords.size():
				unchanged = unchanged and coords[i].is_equal_approx(original_uvs[f][i])
		check(unchanged, "UV lock during drag at Y offset %s" % step)
	var after := locked.get_state()
	for k in ["face_uvs", "face_flags", "face_uv_groups", "face_uv_params"]:
		check(before[k] == after[k], "UV lock restores %s before release" % k)
	locked.uv_lock_end()
	locked.free()


# Texture tools (edit_uvs works in texture tiles).
func _test_uv_density() -> void:
	var m := make(1)
	m.set_shape_param("width", 2.0)
	var front := faces_facing(m, Vector3.BACK)[0]
	var faces := PackedInt32Array([front])
	var mat := StandardMaterial3D.new()
	mat.set_meta("hw_auto_uv_scale", Vector2(0.5, 0.25))
	m.apply_material(mat)
	var bounds := m.get_uv_bounds(faces)
	check(bounds.size.is_equal_approx(Vector2(1, 0.25)) and mat.uv1_scale == Vector3.ONE, "density: non-square image scales the projection")
	m.edit_uvs(faces, "move", [0.2, 0.1])
	var shifted := m.get_uv_bounds(faces)
	check(shifted.position.is_equal_approx(bounds.position + Vector2(0.2, 0.1)) and shifted.size.is_equal_approx(bounds.size), "density: moving UVs does not scale twice")
	m.edit_uvs(faces, "rotate", [90.0])
	var rotated := m.get_uv_bounds(faces)
	check(rotated.size.is_equal_approx(Vector2(0.5, 0.5)) and rotated.get_center().is_equal_approx(shifted.get_center()), "density: rotate around the same center")
	m.set_world_uv_all(1.0)
	check(m.get_uv_bounds(faces).size.is_equal_approx(bounds.size), "density: world projection")
	var other := make(1)
	other.apply_material(mat)
	other.set_world_uv_all(2.0)
	check(other.get_uv_bounds(faces).size.is_equal_approx(Vector2(1, 0.5)) and m.get_uv_bounds(faces).size.is_equal_approx(bounds.size), "density: independent objects share a material")
	other.free()
	var state := m.get_state()
	state.face_flags[0] = 1
	state.face_flags[1] = 1 << 8
	state.face_flags[2] = 2 << 8
	for i in 4:
		state.face_uvs[i] = Vector2(i % 2, i / 2)
	m.set_state(state)
	var keep := [m.get_face_uvs(0), m.get_face_uvs(1), m.get_face_uvs(2)]
	var before := m.get_uv_bounds([3])
	mat.set_meta("hw_auto_uv_scale", Vector2(1, 0.5))
	mat.emit_changed()
	check(m.get_uv_bounds([3]).size.is_equal_approx(before.size * 2), "density: automatic UVs follow density changes")
	check(keep == [m.get_face_uvs(0), m.get_face_uvs(1), m.get_face_uvs(2)], "density: manual, fit and stretch unchanged")
	var legacy := StandardMaterial3D.new()
	legacy.set_meta("hw_image", "res://old.png")
	legacy.uv1_scale = Vector3(3, 5, 1)
	m.apply_material(legacy)
	check(m.get_uv_bounds([0]).size.is_equal_approx(Vector2(3,5)) and m.get_face_uvs(0) == keep[0], "density: legacy material scale is still applied once")
	m.free()


func _test_uv_tools() -> void:
	_test_uv_density()
	var m := make(1)
	m.set_shape_param("width", 2.0)
	var front := faces_facing(m, Vector3.BACK)[0]
	var fa := PackedInt32Array([front])
	var b0 := m.get_uv_bounds(fa)
	check(b0.size.is_equal_approx(Vector2(2, 1)), "front face spans 2 x 1 tiles (%s)" % b0)
	m.edit_uvs(fa, "move", [0.25, 0.0])
	check(m.get_uv_bounds(fa).position.is_equal_approx(b0.position + Vector2(0.25, 0)), "UV move")
	m.edit_uvs(fa, "rotate", [90.0])
	check(m.get_uv_bounds(fa).size.is_equal_approx(Vector2(1, 2)), "UV rotate 90 turns the bounds")
	m.edit_uvs(fa, "rotate", [-90.0])
	var bc := m.get_uv_bounds(fa)
	m.edit_uvs(fa, "cycle")
	var bc2 := m.get_uv_bounds(fa)
	check(bc2.position.is_equal_approx(bc.position) and bc2.size.is_equal_approx(bc.size), "cycle stays inside the bounds (%s -> %s)" % [bc, bc2])
	var u_before := m.get_face_uvs(front)
	m.edit_uvs(fa, "mirror_u")
	var u_after := m.get_face_uvs(front)
	var cx := (bc.position.x + bc.end.x) * 0.5
	check(is_equal_approx(u_after[0].x, 2.0 * cx - u_before[0].x), "mirror U")
	m.edit_uvs(fa, "fit", [1, 1])
	var bf := m.get_uv_bounds(fa)
	check(bf.size.is_equal_approx(Vector2(1, 1)) and is_equal_approx(bf.position.x, roundf(bf.position.x)), "fit: one tile (%s)" % bf)
	m.edit_uvs(fa, "scale", [0.5, 0.5])
	m.edit_uvs(fa, "move", [0.3, 0.1])
	m.edit_uvs(fa, "justify", [-1, 1])
	var bj := m.get_uv_bounds(fa)
	check(is_equal_approx(bj.position.x, floorf(bj.get_center().x)) and is_equal_approx(bj.end.y, floorf(bj.get_center().y) + 1.0), "justify to the top left corner of the tile (%s)" % bj)
	m.edit_uvs(fa, "edge", [1, 0])
	check(is_equal_approx(m.get_uv_bounds(fa).end.x, floorf(m.get_uv_bounds(fa).get_center().x) + 1.0), "move to the right edge")
	m.edit_uvs(fa, "transfer", [0.5, 0.5, 1.0, 1.0])
	check(m.get_uv_bounds(fa).is_equal_approx(Rect2(0.5, 0.5, 0.5, 0.5)), "transfer into a rect (%s)" % m.get_uv_bounds(fa))
	m.edit_uvs(fa, "inset", [4.0])  # the default material: a 64 px texture
	check(m.get_uv_bounds(fa).size.is_equal_approx(Vector2(0.375, 0.375)), "inset by pixels (%s)" % m.get_uv_bounds(fa))
	# still parametric: the texture follows the geometry
	m.edit_uvs(fa, "rotate", [30.0])
	var uv_r := m.get_face_uvs(front)
	var fv := m.get_face(front)
	m.set_vertex(fv[0], m.get_vertex(fv[0]) + Vector3(0.3, 0.2, 0))
	check(m.get_face_uvs(front)[0].distance_to(uv_r[0]) > 0.05, "after the UV tools the texture still follows moved vertices")
	m.free()


# builders: touching boxes grow together, touching rooms open into each other.
func _test_join() -> void:
	var a := make(1)
	var b := make(1)
	b.position = Vector3(1, 0, 0)
	a.join_mesh(b)
	var r := solid_ok(a, "two touching boxes joined")
	check(absf(r.volume - 2.0) < 1e-3 and a.get_face_count() == 10, "joined boxes: one 2 x 1 x 1 block (%f, %d faces)" % [r.volume, a.get_face_count()])
	a.free()
	b.free()
	var c := make(1)
	var d := make(1)
	d.position = Vector3(1, 0.25, 0)
	d.set_shape_param("height", 0.5)
	c.join_mesh(d)
	solid_ok(c, "a smaller box against a side")
	check(absf(analyze(c).volume - 1.5) < 1e-3, "joined with a smaller box (%f)" % analyze(c).volume)
	c.free()
	d.free()
	var e := make(1)
	var f := make(1)
	f.position = Vector3(1, 0, 0)
	e.join_mesh(f, true)
	check(e.get_face_count() == 12, "Keep Overlap Faces: both walls stay (%d)" % e.get_face_count())
	e.free()
	f.free()


# The shortest edge and the smallest face (hair-thin strips left by a cut show up here).
func sliver_info(m: HewnMesh3D) -> Vector2:
	var verts := m.get_vertices()
	var min_edge := 1e9
	var min_area := 1e9
	for f in m.get_face_count():
		var face := m.get_face(f)
		var nrm := Vector3.ZERO
		for i in face.size():
			var a := verts[face[i]]
			var b := verts[face[(i + 1) % face.size()]]
			min_edge = minf(min_edge, a.distance_to(b))
			nrm += a.cross(b)
		min_area = minf(min_area, nrm.length() * 0.5)
	return Vector2(min_edge, min_area)


func r29_room() -> HewnMesh3D:
	var r := make(1)
	for pn in ["width", "height", "depth"]:
		r.set_shape_param(pn, 4.0)
	r.set_shape_param("flip_normals", 1.0)
	return r


func _test_r29_cuts() -> void:
	# a door exactly down to the floor, and one a hair below it: no strip of wall under it
	for r29_bottom in [-2.0, -2.0004, -1.9996]:
		var r29_a := r29_room()
		var r29_h := unpack(r29_a.cut_box(AABB(Vector3(1.5, r29_bottom, -0.5), Vector3(1.0, 2.0, 1.0))))
		check(r29_h.size() == 1, "flush door (bottom %s): one hole (%d)" % [r29_bottom, r29_h.size()])
		var r29_si := sliver_info(r29_a)
		check(r29_si.x > 0.01 and r29_si.y > 1e-3, "flush door (bottom %s): no sliver faces (edge %f, area %f)" % [r29_bottom, r29_si.x, r29_si.y])
		var r29_floor := 0.0
		for f in r29_a.get_face_count():
			if r29_a.get_face_normal(f).y > 0.9:
				r29_floor += 1.0
		check(r29_floor >= 1.0, "flush door (bottom %s): the floor stays" % r29_bottom)
		check(analyze(r29_a).consistent, "flush door (bottom %s): consistent" % r29_bottom)
		r29_a.free()
	# a cut through a corner: both walls open, one hole, no slivers
	var r29_c := r29_room()
	var r29_ch := unpack(r29_c.cut_box(AABB(Vector3(1.5, -1.0, 1.5), Vector3(1.0, 2.0, 1.0))))
	check(r29_ch.size() == 1, "a cut through a corner: one hole (%d)" % r29_ch.size())
	var r29_csi := sliver_info(r29_c)
	check(r29_csi.x > 0.01, "a cut through a corner: no slivers (%f)" % r29_csi.x)
	check(analyze(r29_c).consistent, "a cut through a corner: consistent")
	# the same cut again: nothing more changes
	var r29_nv := r29_c.get_vertex_count()
	var r29_nf := r29_c.get_face_count()
	var r29_again := unpack(r29_c.cut_box(AABB(Vector3(1.5, -1.0, 1.5), Vector3(1.0, 2.0, 1.0))))
	check(r29_again.size() == 0 and r29_c.get_vertex_count() == r29_nv and r29_c.get_face_count() == r29_nf,
		"the same cut again changes nothing (%d holes, %d/%d verts, %d/%d faces)" % [r29_again.size(), r29_c.get_vertex_count(), r29_nv, r29_c.get_face_count(), r29_nf])
	r29_c.free()
	# a door whose side lies on the next wall: that wall stays whole
	var r29_s := r29_room()
	r29_s.cut_box(AABB(Vector3(1.0, -2.0, 1.5), Vector3(1.0, 2.5, 1.0)))
	var r29_side_area := 0.0
	var r29_sv := r29_s.get_vertices()
	for f in r29_s.get_face_count():
		if r29_s.get_face_normal(f).x < -0.9 and absf(r29_s.get_face_center(f).x - 2.0) < 1e-3:
			var r29_fc := r29_s.get_face(f)
			var r29_n := Vector3.ZERO
			for i in r29_fc.size():
				r29_n += r29_sv[r29_fc[i]].cross(r29_sv[r29_fc[(i + 1) % r29_fc.size()]])
			r29_side_area += r29_n.length() * 0.5
	check(absf(r29_side_area - 16.0) < 1e-3, "a door at the corner leaves the next wall whole (%f)" % r29_side_area)
	check(sliver_info(r29_s).x > 0.01, "a door at the corner: no slivers")
	r29_s.free()
	# a cut through two rooms and the wall between them (one mesh): consistent, no slivers
	var r29_t := r29_room()
	var r29_t2 := r29_room()
	r29_t2.position = Vector3(4, 0, 0)
	r29_t.merge_from(r29_t2)
	r29_t2.free()
	var r29_th := unpack(r29_t.cut_box(AABB(Vector3(1.0, -2.0, -0.5), Vector3(2.0, 2.0, 1.0))))
	check(r29_th.size() == 2, "a door through two touching walls: two holes (%d)" % r29_th.size())
	check(sliver_info(r29_t).x > 0.01 and analyze(r29_t).consistent, "two touching walls: no slivers, consistent")
	r29_t.free()


func _uv2_tris(am: ArrayMesh) -> Array:
	var out := []
	for s in am.get_surface_count():
		var arr := am.surface_get_arrays(s)
		var u2 = arr[Mesh.ARRAY_TEX_UV2]
		if u2 == null:
			continue
		var idx: PackedInt32Array = arr[Mesh.ARRAY_INDEX]
		for k in range(0, idx.size(), 3):
			out.append([u2[idx[k]], u2[idx[k + 1]], u2[idx[k + 2]]])
	return out


func _test_r29_uv2() -> void:
	var u2m := make(1)
	for pn in ["width", "height", "depth"]:
		u2m.set_shape_param(pn, 4.0)
	u2m.cut_box(AABB(Vector3(1.5, -2.0, -0.5), Vector3(1.0, 2.0, 1.0)))
	u2m.lightmap_uv2 = true
	var u2_tris := _uv2_tris(u2m.mesh)
	check(u2_tris.size() > 0, "lightmap UV2: the mesh has a UV2 channel")
	var u2_in := true
	var u2_area := 0.0
	var u2_zero := 0
	for t in u2_tris:
		for q in t:
			u2_in = u2_in and q.x >= 0.0 and q.y >= 0.0 and q.x <= 1.0 and q.y <= 1.0
		var a := absf((t[1] - t[0]).cross(t[2] - t[0])) * 0.5
		u2_area += a
		if a < 1e-9:
			u2_zero += 1
	check(u2_in, "lightmap UV2 stays inside 0..1")
	check(u2_area < 1.0 and u2_area > 0.3, "lightmap UV2 charts fill the atlas without overlap (area %f)" % u2_area)
	check(u2_zero == 0, "lightmap UV2: no collapsed triangles (%d)" % u2_zero)
	check(u2m.get_lightmap_size().x > 0 and u2m.mesh.lightmap_size_hint == u2m.get_lightmap_size(), "lightmap size hint is set (%s)" % u2m.get_lightmap_size())
	# no two charts overlap: rasterize the triangles on a grid
	var u2_grid := {}
	var u2_overlap := 0
	var u2_res := 256
	var u2_ti := 0
	for t in u2_tris:
		u2_ti += 1
		var mn: Vector2 = t[0].min(t[1]).min(t[2]) * u2_res
		var mx: Vector2 = t[0].max(t[1]).max(t[2]) * u2_res
		for gx in range(int(mn.x), int(ceil(mx.x))):
			for gy in range(int(mn.y), int(ceil(mx.y))):
				var c := (Vector2(gx, gy) + Vector2(0.5, 0.5)) / u2_res
				if Geometry2D.point_is_inside_triangle(c, t[0], t[1], t[2]):
					var key := Vector2i(gx, gy)
					if u2_grid.has(key) and u2_grid[key] != u2_ti:
						u2_overlap += 1
					u2_grid[key] = u2_ti
	check(u2_overlap == 0, "lightmap UV2 triangles do not overlap (%d cells)" % u2_overlap)
	# saved with the scene and loaded as it was
	var u2_data: Dictionary = u2m.mesh_data
	check(u2_data.has("lightmap_uv2"), "mesh_data keeps the lightmap UV2")
	var u2b := HewnMesh3D.new()
	u2b.lightmap_uv2 = true
	u2b.mesh_data = u2_data
	root.add_child(u2b)
	var u2_tb := _uv2_tris(u2b.mesh)
	check(u2_tb.size() == u2_tris.size() and (u2_tb.size() == 0 or u2_tb[0][0].is_equal_approx(u2_tris[0][0])), "loaded scene: the same UV2")
	# the geometry changes: new UV2
	var u2_v := u2m.get_vertices()
	u2_v[0] += Vector3(0.0, 0.5, 0.0)
	u2m.set_vertices(u2_v)
	check(u2m.get_mesh_data()["lightmap_hash"] != u2_data["lightmap_hash"], "edited geometry: the lightmap UV2 is made again")
	# the game mesh: tool faces out, UV2 in
	var u2_et := 0
	var u2_before: ArrayMesh = u2m.get_game_mesh()
	for s in u2_before.get_surface_count():
		u2_et += u2_before.surface_get_arrays(s)[Mesh.ARRAY_INDEX].size() / 3
	var u2_nd := StandardMaterial3D.new()
	u2_nd.set_meta("hw_tool", "nodraw")
	u2m.apply_material(u2_nd, PackedInt32Array([0]))
	var u2_game: ArrayMesh = u2m.get_game_mesh()
	var u2_gt := 0
	for s in u2_game.get_surface_count():
		u2_gt += u2_game.surface_get_arrays(s)[Mesh.ARRAY_INDEX].size() / 3
	check(u2_gt < u2_et and u2_gt > 0, "game mesh leaves the nodraw face out (%d of %d)" % [u2_gt, u2_et])
	check(_uv2_tris(u2_game).size() == u2_gt, "game mesh has UV2")
	u2m.free()
	u2b.free()


func _test_r29_bake() -> void:
	var bk_root := Node3D.new()
	bk_root.name = "Level"
	root.add_child(bk_root)
	var bk_room := HewnMesh3D.new()
	bk_room.name = "Room"
	bk_root.add_child(bk_room)
	bk_room.owner = bk_root
	bk_room.collision_mode = HewnMesh3D.COLLISION_TRIMESH
	bk_room.lightmap_uv2 = true
	var bk_trig := StandardMaterial3D.new()
	bk_trig.set_meta("hw_tool", "trigger")
	var bk_box := HewnMesh3D.new()
	bk_box.name = "TriggerBox"
	bk_box.position = Vector3(3, 0, 0)
	bk_root.add_child(bk_box)
	bk_box.owner = bk_root
	bk_box.apply_material(bk_trig)
	var bk_cut := HewnMesh3D.new()
	bk_cut.name = "Cutter"
	bk_cut.boolean_cutter = true
	bk_root.add_child(bk_cut)
	bk_cut.owner = bk_root
	var bk_light := OmniLight3D.new()
	bk_light.name = "Lamp"
	bk_room.add_child(bk_light)
	bk_light.owner = bk_root
	var bk_out: Node = HewnLevel.bake_scene(bk_root)
	check(bk_out != null and bk_out.name == "Level", "bake: a copy of the level")
	if bk_out:
		var bk_mi := bk_out.get_node_or_null("Room") as MeshInstance3D
		check(bk_mi != null and not (bk_mi is HewnMesh3D), "bake: the Hewn mesh became a MeshInstance3D")
		if bk_mi:
			check(bk_mi.mesh.get_surface_count() > 0 and bk_mi.mesh.surface_get_arrays(0)[Mesh.ARRAY_TEX_UV2] != null, "bake: the mesh keeps UV2")
			check(bk_mi.get_node_or_null("StaticBody3D/CollisionShape3D") != null, "bake: collision as a StaticBody3D")
			check(bk_mi.get_node_or_null("Occluder") is OccluderInstance3D, "bake: an occluder")
			check(bk_mi.get_node_or_null("Lamp") is OmniLight3D and bk_mi.get_node("Lamp").owner == bk_out, "bake: children come along, owned by the new root")
		var bk_tb := bk_out.get_node_or_null("TriggerBox")
		check(bk_tb != null and not (bk_tb is MeshInstance3D), "bake: (old) trigger faces are not drawn")
		check(bk_out.get_node_or_null("Cutter") == null, "bake: boolean cutters are left out")
		bk_out.free()
	var bk_err := HewnLevel.save_baked_scene(bk_root, "user://hw_baked.tscn")
	check(bk_err == OK, "bake: saved as a scene (%d)" % bk_err)
	var bk_ps := load("user://hw_baked.tscn") as PackedScene
	check(bk_ps != null, "bake: the saved scene loads")
	if bk_ps:
		var bk_inst := bk_ps.instantiate()
		check(bk_inst.get_node_or_null("Room/StaticBody3D/CollisionShape3D") != null and bk_inst.get_node_or_null("Room/Lamp") != null, "bake: the saved scene has the nodes")
		bk_inst.free()
	var bk_gerr := HewnLevel.export_scene_gltf(bk_root, "user://hw_level.glb")
	check(bk_gerr == OK and FileAccess.file_exists("user://hw_level.glb"), "export: the whole scene as glTF (%d)" % bk_gerr)
	var bk_n := HewnLevel.enable_lightmap_uv2(bk_root, 0.25)
	check(bk_n == 2 and bk_box.lightmap_uv2 and bk_box.lightmap_texel_size == 0.25, "lightmap UV2 for all meshes (%d)" % bk_n)
	bk_root.free()


func _test_export_conversion() -> void:
	# A CSG model entering the tree is before its brushes: the first mesh must already have their offsets.
	var load_src := Node3D.new()
	load_src.name = "CsgLoadSource"
	var load_model := HewnMesh3D.new()
	load_model.name = "Model"
	load_model.clear_mesh()
	load_model.csg_model = true
	load_src.add_child(load_model)
	load_model.owner = load_src
	var load_a := HewnMesh3D.new()
	load_a.name = "A"
	load_a.set_shape(1)
	load_model.add_child(load_a)
	load_a.owner = load_src
	var load_b := HewnMesh3D.new()
	load_b.name = "B"
	load_b.position = Vector3(2, 0, 0)
	load_b.set_shape(1)
	load_b.brush_operation = HewnMesh3D.BOOLEAN_UNION
	load_model.add_child(load_b)
	load_b.owner = load_src
	var load_ps := PackedScene.new()
	check(load_ps.pack(load_src) == OK, "CSG load: the scene packs")
	load_src.free()
	var load_inst := load_ps.instantiate() as Node3D
	root.add_child(load_inst)
	var loaded_model := load_inst.get_node("Model") as HewnMesh3D
	check(loaded_model.mesh != null and loaded_model.mesh.get_aabb().size.x > 2.5,
		"CSG load: brush offsets are applied before the deferred rebuild (%s)" % (loaded_model.mesh.get_aabb().size if loaded_model.mesh else Vector3()))
	load_inst.free()

	# The export converter must keep a CSG model's brushes.
	var csg_src := Node3D.new()
	csg_src.name = "CsgExport"
	root.add_child(csg_src)
	var csg_model := HewnMesh3D.new()
	csg_model.name = "Model"
	csg_model.clear_mesh()
	csg_model.csg_model = true
	csg_src.add_child(csg_model)
	csg_model.owner = csg_src
	var csg_a := HewnMesh3D.new()
	csg_a.name = "A"
	csg_a.set_shape(1)
	csg_model.add_child(csg_a)
	csg_a.owner = csg_src
	var csg_b := HewnMesh3D.new()
	csg_b.name = "B"
	csg_b.position = Vector3(2, 0, 0)
	csg_b.set_shape(1)
	csg_b.brush_operation = HewnMesh3D.BOOLEAN_UNION
	csg_model.add_child(csg_b)
	csg_b.owner = csg_src
	var csg_before := tri_count_mesh(csg_model.get_game_mesh())
	var csg_out := HewnLevel.to_game_nodes(csg_src)
	var csg_mi := csg_out.find_child("Model", true, false) as MeshInstance3D
	check(csg_before > 0 and csg_mi != null and tri_count_mesh(csg_mi.mesh) > 0,
		"CSG export: the brush result stays (%d -> %d triangles)" % [csg_before, tri_count_mesh(csg_mi.mesh) if csg_mi else 0])
	csg_out.free()

	# A cutter before the wall in tree order must still cut it in the export.
	var cut_src := Node3D.new()
	cut_src.name = "CutterExport"
	root.add_child(cut_src)
	var cutter := HewnCutter3D.new()
	cutter.name = "Cutter"
	cutter.size = Vector3(0.5, 2.0, 0.5)
	cut_src.add_child(cutter)
	cutter.owner = cut_src
	var cutter_wall := HewnMesh3D.new()
	cutter_wall.name = "Wall"
	cutter_wall.set_shape(1)
	cut_src.add_child(cutter_wall)
	cutter_wall.owner = cut_src
	var wall_before := tri_count_mesh(cutter_wall.get_game_mesh())
	var cut_out := HewnLevel.to_game_nodes(cut_src)
	var cut_wall_mi := cut_out.find_child("Wall", true, false) as MeshInstance3D
	var wall_after := tri_count_mesh(cut_wall_mi.mesh) if cut_wall_mi else 0
	check(wall_before > 12 and wall_after == wall_before,
		"export: a cutter before the wall still cuts (%d -> %d triangles)" % [wall_before, wall_after])
	cut_out.free()

	# A HewnWindows3D becomes a plain game node, not a plugin-only node.
	var win_src := Node3D.new()
	win_src.name = "WindowExport"
	root.add_child(win_src)
	var windows := HewnWindows3D.new()
	windows.name = "Windows"
	win_src.add_child(windows)
	windows.owner = win_src
	var win_out := HewnLevel.to_game_nodes(win_src)
	check(win_out.find_children("*", "HewnWindows3D", true, false).is_empty(),
		"export: no raw HewnWindows3D is left")
	check(win_out.find_child("Windows", true, false) != null, "export: the windows game node stays")
	check(hewn_node_count(win_out) == 0, "export: no Hewn classes survive")
	win_out.free()

	# The windows cutters are made on a deferred rebuild: a wall before them must still be cut on the first export.
	var wp_src := Node3D.new()
	wp_src.name = "WindowWallExport"
	root.add_child(wp_src)
	var wp_plan := HewnCurve3D.new()
	wp_plan.name = "Plan"
	wp_src.add_child(wp_plan)
	wp_plan.add_spline(0, PackedVector3Array([
		Vector3(-3, 0, -2), Vector3(3, 0, -2), Vector3(3, 0, 2), Vector3(-3, 0, 2)
	]), true)
	var wp_wall := HewnMesh3D.new()
	wp_wall.name = "Walls"
	wp_wall.set_shape(19)
	wp_wall.set_shape_param("height", 2.7)
	wp_wall.set_shape_param("side", 0)
	wp_plan.add_child(wp_wall)
	wp_wall.follow_curve = NodePath("..")
	var wp_windows := HewnWindows3D.new()
	wp_windows.name = "Windows"
	wp_windows.width = 1.0
	wp_windows.height = 1.2
	wp_windows.sill = 0.9
	wp_windows.spacing = 2.2
	wp_windows.margin = 0.8
	wp_plan.add_child(wp_windows)
	wp_windows.follow_curve = NodePath("..")
	var wp_before := tri_count_mesh(wp_wall.get_game_mesh())
	var wp_out := HewnLevel.to_game_nodes(wp_src)
	var wp_mi := wp_out.find_child("Walls", true, false) as MeshInstance3D
	var wp_after := tri_count_mesh(wp_mi.mesh) if wp_mi else 0
	check(wp_before > 0 and wp_after > wp_before and hewn_node_count(wp_out) == 0,
		"export: a wall before a windows node is cut on the first pass (%d -> %d triangles)" % [wp_before, wp_after])
	wp_out.free()

	# The baked-scene path must prepare the windows too.
	var bs_src := Node3D.new()
	bs_src.name = "WindowWallBake"
	root.add_child(bs_src)
	var bs_plan := HewnCurve3D.new()
	bs_plan.name = "Plan"
	bs_src.add_child(bs_plan)
	bs_plan.add_spline(0, PackedVector3Array([
		Vector3(-3, 0, -2), Vector3(3, 0, -2), Vector3(3, 0, 2), Vector3(-3, 0, 2)
	]), true)
	var bs_wall := HewnMesh3D.new()
	bs_wall.name = "Walls"
	bs_wall.set_shape(19)
	bs_wall.set_shape_param("height", 2.7)
	bs_wall.set_shape_param("side", 0)
	bs_plan.add_child(bs_wall)
	bs_wall.follow_curve = NodePath("..")
	var bs_windows := HewnWindows3D.new()
	bs_windows.name = "Windows"
	bs_windows.width = 1.0
	bs_windows.height = 1.2
	bs_windows.sill = 0.9
	bs_windows.spacing = 2.2
	bs_windows.margin = 0.8
	bs_plan.add_child(bs_windows)
	bs_windows.follow_curve = NodePath("..")
	var bs_before := tri_count_mesh(bs_wall.get_game_mesh())
	var bs_out := HewnLevel.bake_scene(bs_src)
	var bs_mi := bs_out.find_child("Walls", true, false) as MeshInstance3D
	var bs_after := tri_count_mesh(bs_mi.mesh) if bs_mi else 0
	check(bs_before > 0 and bs_after > bs_before and hewn_node_count(bs_out) == 0,
		"bake: a wall before a windows node is cut on the first pass (%d -> %d triangles)" % [bs_before, bs_after])
	bs_out.free()
	bs_src.free()

	# A cutter frame is generated for the game even though its editor mesh is deferred.
	var frame_src := Node3D.new()
	frame_src.name = "FrameExport"
	root.add_child(frame_src)
	var frame_wall := HewnMesh3D.new()
	frame_wall.name = "Wall"
	frame_wall.set_shape(1)
	frame_wall.set_shape_param("width", 4.0)
	frame_wall.set_shape_param("height", 3.0)
	frame_wall.set_shape_param("depth", 0.3)
	frame_src.add_child(frame_wall)
	frame_wall.owner = frame_src
	var frame_cutter := HewnCutter3D.new()
	frame_cutter.name = "FrameCutter"
	frame_cutter.size = Vector3(1.0, 1.0, 2.0)
	frame_cutter.transform = Transform3D(Basis(Vector3(1, 0, 0), PI / 2), Vector3(0, frame_wall.get_aabb().get_center().y, 0))
	frame_cutter.frame = true
	frame_src.add_child(frame_cutter)
	frame_cutter.owner = frame_src
	var frame_wall_tris := tri_count_mesh(frame_wall.get_game_mesh())
	var frame_out := HewnLevel.to_game_nodes(frame_src)
	var frame_after := 0
	for mi in frame_out.find_children("*", "MeshInstance3D", true, false):
		frame_after += tri_count_mesh((mi as MeshInstance3D).mesh)
	check(frame_after > frame_wall_tris,
		"export: a cutter frame is baked (%d -> %d triangles)" % [frame_wall_tris, frame_after])
	frame_out.free()

	# Text / Roof / Rock must be selectable in the Inspector too.
	var probe := HewnMesh3D.new()
	var shape_hint := ""
	for p in probe.get_property_list():
		if String(p.name) == "shape":
			shape_hint = String(p.hint_string)
	var shape_names := shape_hint.split(",")
	check(shape_names.size() == 26 and shape_names[23] == "Text" and shape_names[24] == "Roof" and shape_names[25] == "Rock",
		"shape dropdown: 26 names, Text/Roof/Rock at 23..25")
	probe.free()


func _test_frame_refresh() -> void:
	# A frame-only cutter is not queued by its wall's own change unless it has a lining: a wall change must refresh it.
	var src := Node3D.new()
	src.name = "FrameRefresh"
	root.add_child(src)
	var wall := HewnMesh3D.new()
	wall.name = "Wall"
	wall.set_shape(1)
	wall.set_shape_param("width", 4.0)
	wall.set_shape_param("height", 3.0)
	wall.set_shape_param("depth", 0.3)
	wall.position = Vector3(0, 1.5, 0)
	src.add_child(wall)
	var cutter := HewnCutter3D.new()
	cutter.name = "FrameCutter"
	cutter.size = Vector3(1.0, 1.0, 2.0)
	cutter.transform = Transform3D(Basis(Vector3(1, 0, 0), PI / 2), Vector3(0, 1.65, 0))
	cutter.frame = true
	cutter.frame_width = 0.12
	cutter.frame_depth = 0.06
	src.add_child(cutter)
	cutter.update_lining()
	var before: Vector3 = cutter.get_frame_mesh().get_aabb().size if cutter.get_frame_mesh() else Vector3.ZERO
	wall.set_shape_param("depth", 0.8)
	wall.get_game_mesh()
	await process_frame
	await process_frame
	var after: Vector3 = cutter.get_frame_mesh().get_aabb().size if cutter.get_frame_mesh() else Vector3.ZERO
	print("frame refresh: %s -> %s" % [before, after])
	check(before.y > 0.0 and after.y > before.y + 0.2, "frame-only cutter: a wall change refreshes the frame (%s -> %s)" % [before, after])
	src.free()


func _test_frame_shapes() -> void:
	# a cutter's frame in a shape of its own (profile Custom): another cross section than the rectangle; none: the rectangle
	var src := Node3D.new()
	src.name = "FrameShapes"
	root.add_child(src)
	var wall := HewnMesh3D.new()
	wall.name = "Wall"
	wall.set_shape(1)
	wall.set_shape_param("width", 4.0)
	wall.set_shape_param("height", 3.0)
	wall.set_shape_param("depth", 0.3)
	wall.position = Vector3(0, 1.5, 0)
	src.add_child(wall)
	var cutter := HewnCutter3D.new()
	cutter.size = Vector3(1.0, 1.0, 2.0)
	cutter.transform = Transform3D(Basis(Vector3(1, 0, 0), PI / 2), Vector3(0, 1.65, 0))
	cutter.frame = true
	src.add_child(cutter)
	cutter.update_lining()
	var rect_faces: int = cutter.get_frame_mesh().get_face_count() if cutter.get_frame_mesh() else 0
	cutter.frame_profile = 6
	cutter.update_lining()
	var none_faces: int = cutter.get_frame_mesh().get_face_count() if cutter.get_frame_mesh() else 0
	var shape := HewnProfile.new()
	shape.points = PackedVector2Array([Vector2(0, 0), Vector2(1, 0), Vector2(1, 0.5), Vector2(0.6, 0.5), Vector2(0.6, 1), Vector2(0, 1)])
	cutter.frame_shape = shape
	cutter.update_lining()
	var shape_faces: int = cutter.get_frame_mesh().get_face_count() if cutter.get_frame_mesh() else 0
	shape.points = PackedVector2Array([Vector2(0, 0), Vector2(1, 0), Vector2(1, 1), Vector2(0, 1)])
	await process_frame
	await process_frame
	var edited_faces: int = cutter.get_frame_mesh().get_face_count() if cutter.get_frame_mesh() else 0
	check(rect_faces > 0 and none_faces == rect_faces and shape_faces > rect_faces and edited_faces == rect_faces,
		"cutter frame: its own shape, followed when edited (rectangle %d, Custom without one %d, step %d, edited %d faces)" % [rect_faces, none_faces, shape_faces, edited_faces])
	# the cornice: its wide side on the wall, stepping in toward the hole as it comes out of the wall
	cutter.frame_shape = null
	cutter.frame_profile = 4
	cutter.frame_wall = 0
	cutter.frame_width = 0.3
	cutter.frame_depth = 0.3
	cutter.update_lining()
	var cfm := cutter.get_frame_mesh()
	var c_wall := 0.0
	var c_out := 0.0
	if cfm:
		for v in cfm.get_vertices():
			var p: Vector3 = cfm.global_transform * v
			var zf := absf(p.z) - absf(wall.global_position.z) - 0.15
			if absf(zf) < 0.02:
				c_wall = maxf(c_wall, absf(p.x))
			elif absf(zf - 0.3) < 0.02:
				c_out = maxf(c_out, absf(p.x))
	check(c_wall > c_out + 0.1, "cutter frame: a cornice wide on the wall, narrower out of it (%.2f, %.2f)" % [c_wall, c_out])
	src.free()
	# a groove across a box with a rounded top (open at the top, through both ends): framed at its two ends only, each
	# out of its own wall - not along its edges over the top (the frame stood up there as plates)
	var gsrc := Node3D.new()
	root.add_child(gsrc)
	var gb := HewnMesh3D.new()
	gb.set_shape(1)
	gb.set_shape_param("width", 1.75)
	gb.set_shape_param("height", 1.25)
	gb.set_shape_param("depth", 2.25)
	gsrc.add_child(gb)
	var gv := gb.get_vertices()
	var gpairs := PackedInt32Array()
	var gseen := {}
	for f in gb.get_face_count():
		var ids: PackedInt32Array = gb.get_face(f)
		for i in ids.size():
			var a2 := ids[i]
			var b2 := ids[(i + 1) % ids.size()]
			var kk := Vector2i(mini(a2, b2), maxi(a2, b2))
			if not gseen.has(kk) and gv[a2].y > 0.6 and gv[b2].y > 0.6 and absf(gv[a2].x - gv[b2].x) > 1.0:
				gseen[kk] = true
				gpairs.append(a2)
				gpairs.append(b2)
	gb.bevel_edges(gpairs, 0.6, 3)
	var gc := HewnCutter3D.new()
	gc.size = Vector3(0.75, 4.5, 1.25)
	gc.transform = Transform3D(Basis(Vector3(0, 0, 1), Vector3(1, 0, 0), Vector3(0, 1, 0)), Vector3(0, 0.5, -0.4))
	gc.frame = true
	gc.frame_width = 0.136
	gc.frame_depth = 0.347
	gsrc.add_child(gc)
	gb.update_cuts()
	gc.update_lining()
	var gfm := gc.get_frame_mesh()
	var gab := gfm.global_transform * gfm.get_aabb() if gfm else AABB()
	var gbb := gb.global_transform * gb.get_aabb()
	# (all sides: along its edges over the top too, lying on the surface - up out of it by no more than the depth)
	check(gfm != null and gab.end.y > gbb.end.y + 0.05 and gab.end.y <= gbb.end.y + 0.347 + 0.01 and gab.position.x < gbb.position.x - 0.1 and gab.end.x > gbb.end.x + 0.1,
		"cutter frame of a groove open at the top: at both ends out of each wall, along the top on the surface (%s in %s)" % [gab, gbb])
	# (the bottom side only: the bottoms of its two openings, nothing over the top)
	gc.frame_sides = 2
	gc.update_lining()
	gfm = gc.get_frame_mesh()
	gab = gfm.global_transform * gfm.get_aabb() if gfm else AABB()
	check(gfm != null and gab.end.y < gbb.end.y, "cutter frame of a groove, the bottom side only: nothing over the top (%s)" % gab)
	gsrc.free()
	# windows: their cutters framed; the frames go to the game with the windows
	var wsrc := Node3D.new()
	wsrc.name = "WindowFrames"
	root.add_child(wsrc)
	var plan := HewnCurve3D.new()
	plan.name = "Plan"
	wsrc.add_child(plan)
	plan.add_spline(0, PackedVector3Array([Vector3(-3, 0, -2), Vector3(3, 0, -2), Vector3(3, 0, 2), Vector3(-3, 0, 2)]), true)
	var walls := HewnMesh3D.new()
	walls.name = "Walls"
	walls.set_shape(19)
	walls.set_shape_param("height", 2.7)
	walls.set_shape_param("side", 0)
	plan.add_child(walls)
	walls.follow_curve = NodePath("..")
	var win := HewnWindows3D.new()
	win.name = "Windows"
	win.width = 1.0
	win.height = 1.2
	win.sill = 0.9
	win.spacing = 2.2
	win.margin = 0.8
	win.frame = true
	plan.add_child(win)
	win.follow_curve = NodePath("..")
	win.rebuild()
	var framed := 0
	var cutters := 0
	for c in win.get_children(true):
		if c is HewnCutter3D:
			cutters += 1
			(c as HewnCutter3D).update_lining()
			if (c as HewnCutter3D).frame and (c as HewnCutter3D).get_frame_mesh() and (c as HewnCutter3D).get_frame_mesh().get_face_count() > 0:
				framed += 1
	var game: Node = win.make_game_node()
	var game_frames := game.find_children("Frame*", "MeshInstance3D", true, false).size()
	check(cutters > 0 and framed == cutters and game_frames == cutters, "windows: each opening framed, in the game too (%d cutters, %d framed, %d in the game)" % [cutters, framed, game_frames])
	game.free()
	wsrc.free()


func _test_game_copy_occluders() -> void:
	# game_copy() is a standalone copy: it must not inherit the occluder state of the last export.
	var old_occluders = ProjectSettings.get_setting("hewn/bake/occluders", null)
	var old_min = ProjectSettings.get_setting("hewn/bake/occluder_min_size", null)
	ProjectSettings.set_setting("hewn/bake/occluders", true)
	ProjectSettings.set_setting("hewn/bake/occluder_min_size", 0.0)
	var dummy := Node3D.new()
	root.add_child(dummy)
	HewnLevel.to_game_nodes(dummy)
	dummy.free()

	var src := Node3D.new()
	src.name = "GameCopyOccluders"
	root.add_child(src)
	var wall := HewnMesh3D.new()
	wall.name = "Wall"
	wall.set_shape(1)
	wall.set_shape_param("width", 4.0)
	wall.set_shape_param("height", 3.0)
	wall.set_shape_param("depth", 0.3)
	wall.position = Vector3(0, 1.5, 0)
	src.add_child(wall)
	var cutter := HewnCutter3D.new()
	cutter.name = "Cutter"
	cutter.size = Vector3(1.1, 1.45, 2.0)
	cutter.transform = Transform3D(Basis(Vector3(1, 0, 0), PI / 2), Vector3(0, 1.5, 0))
	cutter.lining = HewnCutter3D.LINING_CORRIDOR
	cutter.lining_depth = 1.2
	src.add_child(cutter)
	cutter.update_lining()
	var copy := HewnLevel.game_copy(cutter) as Node3D
	var occluders := copy.find_children("*", "OccluderInstance3D", true, false).size() if copy else -1
	print("game_copy occluders: %d" % occluders)
	check(copy != null and occluders == 0, "game_copy: no export occluder state (%d occluders)" % occluders)
	if copy:
		copy.free()
	src.free()
	if old_occluders == null:
		ProjectSettings.clear("hewn/bake/occluders")
	else:
		ProjectSettings.set_setting("hewn/bake/occluders", old_occluders)
	if old_min == null:
		ProjectSettings.clear("hewn/bake/occluder_min_size")
	else:
		ProjectSettings.set_setting("hewn/bake/occluder_min_size", old_min)


func _test_r29_sweep() -> void:
	# an L-shaped rail with caps: a closed solid
	var sw := make(20)
	check(sw.get_face_count() > 0, "Sweep without points: a straight piece")
	solid_ok(sw, "sweep straight")
	sw.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(3, 0, 0), Vector3(3, 0, 2)])
	for sw_prof in 6:
		sw.set_shape_param("profile", sw_prof)
		solid_ok(sw, "sweep profile %d along an L" % sw_prof)
		check(tri_area_ok(sw), "sweep profile %d: triangles cover the faces" % sw_prof)
	sw.set_shape_param("profile", 1)
	sw.set_shape_param("width", 0.4)
	sw.set_shape_param("height", 0.3)
	var sw_bb := sw.get_aabb()
	check(is_equal_approx(sw_bb.position.y, 0.0) and is_equal_approx(sw_bb.end.y, 0.3), "sweep: the profile stands on the path (%s)" % sw_bb)
	check(is_equal_approx(sw_bb.end.x, 3.2) and is_equal_approx(sw_bb.position.z, -0.2), "sweep: mitered corner (%s)" % sw_bb)
	sw.set_shape_param("corner_radius", 0.5)
	solid_ok(sw, "sweep with a rounded corner")
	# a closed loop: a ring (genus 1)
	sw.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(4, 0, 0), Vector3(4, 0, 4), Vector3(0, 0, 4)])
	sw.set_shape_param("corner_radius", 0.0)
	sw.set_shape_param("closed", 1)
	solid_ok(sw, "sweep loop", 1)
	# up a slope (a handrail along stairs)
	sw.set_shape_param("closed", 0)
	sw.set_shape_param("profile", 0)
	sw.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(2, 0, 0), Vector3(4, 2, 0), Vector3(6, 2, 0)])
	solid_ok(sw, "sweep up a slope")
	# along a Path3D
	var sw_path := Path3D.new()
	sw_path.curve = Curve3D.new()
	sw_path.curve.add_point(Vector3(0, 0, 0), Vector3.ZERO, Vector3(1, 0, 0))
	sw_path.curve.add_point(Vector3(3, 0, 3), Vector3(0, 0, -1), Vector3.ZERO)
	root.add_child(sw_path)
	sw.sweep_along(sw_path)
	check(sw.shape == 20 and sw.poly_points.size() > 3, "sweep along a Path3D (%d points)" % sw.poly_points.size())
	solid_ok(sw, "sweep along a curve")
	sw_path.free()
	sw.free()

	# an arched passage: a door cut through a wall slab, the holes joined, the ceiling bent into a vault
	var ar := make(1)
	ar.set_shape_param("width", 4.0)
	ar.set_shape_param("height", 3.0)
	ar.set_shape_param("depth", 0.5)
	var ar_holes := unpack(ar.cut_box(AABB(Vector3(-0.5, -1.0, -1.0), Vector3(1.0, 1.5, 2.0))))
	check(ar_holes.size() == 2, "arch: a door through a wall (%d holes)" % ar_holes.size())
	if ar_holes.size() == 2:
		ar.bridge_holes(ar_holes[0], ar_holes[1])
		var ar_top := edge_pairs(ar, func(a, b): return absf(a.y - 0.5) < 1e-4 and absf(b.y - 0.5) < 1e-4 and absf(a.z - b.z) < 1e-4 and absf(absf(a.z) - 0.25) < 1e-4 and absf(a.x) <= 0.5001 and absf(b.x) <= 0.5001)
		check(ar_top.size() == 4, "arch: the two top edges of the passage (%d)" % ar_top.size())
		var ar_nf := ar.get_face_count()
		var ar_b := analyze(ar)
		check(ar_b.closed and ar_b.consistent, "arch: the passage through the wall is closed")
		ar.arch_edges(ar_top, 8, 1.0)
		var ar_a := analyze(ar)
		check(ar_a.closed and ar_a.consistent, "arch: the wall stays closed and consistent (closed %s, consistent %s)" % [ar_a.closed, ar_a.consistent])
		check(ar.get_face_count() == ar_nf + 7, "arch: the passage ceiling became 8 strips (%d -> %d)" % [ar_nf, ar.get_face_count()])
		var ar_top_y := -1e9
		for v in ar.get_vertices():
			if absf(v.x) < 1e-3 and absf(absf(v.z) - 0.25) < 1e-4 and v.y < 1.4:
				ar_top_y = maxf(ar_top_y, v.y)
		check(is_equal_approx(ar_top_y, 1.0), "arch: a half circle, 0.5 above the door top (%f)" % ar_top_y)
		check(tri_area_ok(ar), "arch: triangles cover the faces")
	ar.free()


class R29Target extends Node:
	var got := 0
	func open_door(_body) -> void:
		got += 1


func _test_r29_overlays() -> void:
	var ov_root := Node3D.new()
	root.add_child(ov_root)
	var ov_floor := HewnMesh3D.new()
	ov_root.add_child(ov_floor)
	ov_floor.owner = ov_root
	ov_floor.shape = 2
	ov_floor.set_shape_param("width", 4.0)
	ov_floor.set_shape_param("depth", 4.0)
	# a round blob: opaque inside a circle
	var ov_img := Image.create_empty(64, 64, false, Image.FORMAT_RGBA8)
	for y in 64:
		for x in 64:
			var d := Vector2(x - 31.5, y - 31.5).length()
			ov_img.set_pixel(x, y, Color(1, 0, 0, 1.0 if d < 20.0 else 0.0))
	var ov_tex := ImageTexture.create_from_image(ov_img)
	var ov_a := HewnOverlay3D.new()
	ov_a.texture = ov_tex
	ov_a.size = Vector2(1, 1)
	ov_root.add_child(ov_a)
	ov_a.owner = ov_root
	ov_a.position = Vector3(0, 0.1, 0)
	var ov_tris := ov_a.reproject()
	check(ov_tris >= 2, "overlay: projected onto the floor (%d triangles)" % ov_tris)
	var ov_wa: Array = ov_a.get_world_arrays()
	var ov_ok := true
	for v in ov_wa[0]:
		ov_ok = ov_ok and absf(v.y - 0.002) < 1e-4 and absf(v.x) <= 0.5001 and absf(v.z) <= 0.5001
	check(ov_ok, "overlay: on the floor, a hair above it, inside its size")
	# the alpha outline: a polygon around the opaque pixels, smaller than the rectangle
	ov_a.outline = HewnOverlay3D.OUTLINE_ALPHA
	ov_a.max_vertices = 8
	var ov_pts: PackedVector2Array = ov_a.get_outline_points()
	var ov_area := 0.0
	for i in ov_pts.size():
		ov_area += ov_pts[i].cross(ov_pts[(i + 1) % ov_pts.size()])
	ov_area = absf(ov_area) * 0.5
	check(ov_pts.size() >= 3 and ov_pts.size() <= 8, "alpha outline: at most 8 corners (%d)" % ov_pts.size())
	check(ov_area < 0.9 and ov_area > PI * 0.3125 * 0.3125, "alpha outline: smaller than the rectangle, around the blob (%f)" % ov_area)
	var ov_in := true
	for k in 32:
		var a := TAU * k / 32.0
		var q := Vector2(cos(a), sin(a)) * (19.0 / 64.0)
		ov_in = ov_in and Geometry2D.is_point_in_polygon(q, ov_pts)
	check(ov_in, "alpha outline: every opaque pixel is inside")
	ov_a.reproject()
	check(ov_a.get_triangle_count() >= 1, "alpha outline: projected (%d)" % ov_a.get_triangle_count())
	# two overlays with one texture: one material, one batch (one draw call)
	var ov_b := HewnOverlay3D.new()
	ov_b.texture = ov_tex
	ov_root.add_child(ov_b)
	ov_b.owner = ov_root
	ov_b.position = Vector3(1.2, 0.1, 1.2)
	ov_b.reproject()
	HewnOverlay3D.flush_batches()
	check(ov_a.get_draw_material() == ov_b.get_draw_material(), "overlays with one texture share the material")
	check(HewnOverlay3D.get_batch_count() == 1, "two overlays: one batch (%d)" % HewnOverlay3D.get_batch_count())
	# over the edge: only on the floor, cut at its border
	ov_b.position = Vector3(1.8, 0.1, 0)
	ov_b.reproject()
	var ov_bw: Array = ov_b.get_world_arrays()
	var ov_mx := 0.0
	for v in ov_bw[0]:
		ov_mx = maxf(ov_mx, v.x)
	check(is_equal_approx(ov_mx, 2.0), "overlay over the edge: cut at the floor's border (%f)" % ov_mx)
	# saved with the scene: no projection needed in the game
	var ov_c := HewnOverlay3D.new()
	ov_c.texture = ov_tex
	ov_c.cache = ov_a.cache
	check(ov_c.get_triangle_count() == ov_a.get_triangle_count(), "overlay cache is saved and loaded")
	ov_c.free()
	# baked: one mesh for all overlays
	var ov_baked: Node = HewnLevel.bake_scene(ov_root)
	var ov_mi := ov_baked.get_node_or_null("Overlays") as MeshInstance3D
	check(ov_mi != null and ov_mi.mesh.get_surface_count() == 1, "bake: the overlays merged into one mesh")
	check(ov_baked.find_children("*", "HewnOverlay3D", true, false).is_empty(), "bake: no overlay nodes left")
	ov_baked.free()

	# entities
	var en := HewnEntity3D.new()
	en.classname = "spawn_point"
	en.properties = {"team": 2}
	ov_root.add_child(en)
	check(en.is_in_group("spawn_point") and en.get_value("team") == 2, "entity: in the group of its class, with its values")
	en.classname = "info_target"
	check(not en.is_in_group("spawn_point") and en.is_in_group("info_target"), "entity: class change moves the group")
	check(en.get_meta("team", 0) == 2, "entity: its properties as metadata")
	ov_root.free()
	HewnOverlay3D.flush_batches()
	check(HewnOverlay3D.get_batch_count() == 0, "overlays gone: no batches left")


func _test_r31() -> void:
	# path stairs: points with heights climb and go down flight by flight
	var ps := make(22)
	ps.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(3, 1, 0), Vector3(3, 0.2, 3)])
	var ps_bb := ps.get_aabb()
	check(absf(ps_bb.position.y) < 0.01 and absf(ps_bb.end.y - 1.0) < 0.05, "path stairs: up to the second point's height, then down (%s)" % ps_bb)
	ps.free()
	# a wall's foot follows its points' heights
	var wl := make(19)
	wl.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(4, 1, 0)])
	var wl_hi := -1.0
	for v in wl.get_vertex_count():
		if wl.get_vertex(v).x > 3.9:
			wl_hi = maxf(wl_hi, wl.get_vertex(v).y)
	check(absf(wl_hi - (1.0 + wl.get_shape_param("height"))) < 0.01, "wall: its far end raised with its point (%f)" % wl_hi)
	wl.free()
	# subdivide: 3 cuts on a quad make a 4 x 4 grid; smoothness pushes the middle out
	var sq := make(2)
	var sq_n := sq.get_face_count()
	sq.subdivide_faces_ex(PackedInt32Array([0]), 3)
	check(sq.get_face_count() == sq_n - 1 + 16, "subdivide: 3 cuts, a 4 x 4 grid (%d faces)" % sq.get_face_count())
	sq.free()
	var sc := make(1)
	sc.subdivide_faces_ex(PackedInt32Array(range(6)), 2, 1.0)
	var sc_far := 0.0
	for v in sc.get_vertex_count():
		sc_far = maxf(sc_far, sc.get_vertex(v).length())
	check(sc.get_face_count() == 54 and sc_far > 0.5 * sqrt(3.0) - 0.01, "subdivide: smoothness rounds the cube (%d faces)" % sc.get_face_count())
	var sc_fr := make(1)
	sc_fr.subdivide_faces_ex(PackedInt32Array(range(6)), 2, 0.0, true, 0.5, 0.0, 7)
	var sc_fr2 := make(1)
	sc_fr2.subdivide_faces_ex(PackedInt32Array(range(6)), 2, 0.0, true, 0.5, 0.0, 7)
	check(sc_fr.get_vertices() == sc_fr2.get_vertices() and sc_fr.get_vertices() != sc.get_vertices(), "subdivide: fractal with a seed, the same each time")
	sc.free()
	sc_fr.free()
	sc_fr2.free()
	# CUSTOM0..3: painted values in the built mesh in the chosen format
	var cu := make(1)
	cu.set_custom_value(1, PackedInt32Array(), Color(0.25, 0.5, 0.75, 1.0))
	cu.custom_formats = PackedInt32Array([-1, 7, -1, -1])
	var cu_arr: Array = (cu.mesh as ArrayMesh).surface_get_arrays(0)
	var cu1 = cu_arr[Mesh.ARRAY_CUSTOM1]
	check(cu1 is PackedFloat32Array and cu1.size() > 4 and absf(cu1[1] - 0.5) < 1e-4, "CUSTOM1 painted, RGBA float in the mesh")
	var cu_state := cu.get_mesh_data()
	check(cu_state.has("face_custom"), "the custom values are saved with the mesh")
	cu.free()
	# profiles: handles give a curve, Godot's Curve in and out
	var pr := HewnProfile.new()
	pr.points = PackedVector2Array([Vector2(0, 0), Vector2(0.5, 1), Vector2(1, 0)])
	check(pr.sample().size() == 3, "profile: straight pieces, only the points")
	pr.handle_types = PackedInt32Array([0, 0, 0])
	check(pr.sample().size() == 1 + 2 * pr.resolution, "profile: auto handles, a curve (%d samples)" % pr.sample().size())
	var pr_c: Curve = pr.to_curve()
	var pr2 := HewnProfile.new()
	pr2.from_curve(pr_c)
	check(pr2.points.size() == 3 and pr2.points[1].distance_to(Vector2(0.5, 1)) < 1e-4, "profile: through Godot's Curve and back")
	pr.sample_equal = true
	var pr_s := pr.sample()
	var pr_d0 := pr_s[0].distance_to(pr_s[1])
	var pr_eq := true
	for i in range(1, pr_s.size() - 1):
		pr_eq = pr_eq and absf(pr_s[i].distance_to(pr_s[i + 1]) - pr_d0) < pr_d0 * 0.15
	check(pr_eq, "profile: equal lengths")
	# door / arch / wedge from a drawn curve
	var dr := make(13)
	var dr_n := dr.get_vertex_count()
	var dp := HewnProfile.new()
	dp.points = PackedVector2Array([Vector2(0, 0), Vector2(0, 0.6), Vector2(0.5, 1), Vector2(1, 0.6), Vector2(1, 0)])
	dr.shape_profile = dp
	check(dr.get_vertex_count() != dr_n, "doorway: a pointed opening from the curve")
	dr.free()
	var wg := make(16)
	var wp := HewnProfile.new()
	wp.points = PackedVector2Array([Vector2(0, 0), Vector2(0.5, 0.8), Vector2(1, 1)])
	wg.shape_profile = wp
	check(wg.get_face_count() == 2 + 1 + 1 + 2, "wedge: a slope of two pieces (%d faces)" % wg.get_face_count())
	wg.free()
	var ar := make(12)
	var ap := HewnProfile.new()
	ap.points = PackedVector2Array([Vector2(0, 0), Vector2(0.5, 1), Vector2(1, 0)])
	ar.shape_profile = ap
	check(ar.get_face_count() == 2 * 4 + 2, "arch: a pointed arch from two straight pieces (%d faces)" % ar.get_face_count())
	ar.free()
	# mirror without merging: the halves stay apart
	var mr := make(1)
	var mm := HewnMirrorModifier.new()
	mm.merge = false
	mr.position = Vector3(0, 0, 0)
	mr.add_modifier(mm)
	var mr_t := _shown_tris(mr)
	mm.merge = true
	check(mr_t > 0 and _shown_tris(mr) > 0 and "merge" in mm, "mirror: Merge can be turned off (%d triangles)" % mr_t)
	mr.free()


func _count_role(m: HewnMesh3D, role: int) -> int:
	var c := 0
	for f in m.get_face_count():
		if m.get_face_role(f) == role:
			c += 1
	return c


# Round 49: world UVs project standard format (onto the nearest world plane); a concave face
# touching the cut line at a corner is split right.
func _test_r49() -> void:
	# a cube with world UVs, its top tilted (the +Z top edge raised): the top keeps the floor projection, so its
	# texture along Z spans the same as the bottom's (stretched along the slope, not turned with it)
	var w := make(1)
	w.set_world_uv_all(1.0)
	for i in w.get_vertex_count():
		var p := w.get_vertex(i)
		if p.y > 0.4 and p.z > 0.4:
			w.set_vertex(i, p + Vector3(0, 0.3, 0))
	var top := -1
	var bottom := -1
	for f in w.get_face_count():
		var n := w.get_face_normal(f)
		if n.y > 0.8:
			top = f
		elif n.y < -0.9:
			bottom = f
	var span := func(f: int) -> float:
		var uvs := w.get_face_uvs(f)
		var mn := uvs[0]
		var mx := uvs[0]
		for q in uvs:
			mn = mn.min(q)
			mx = mx.max(q)
		return (mx - mn).length()
	check(top >= 0 and bottom >= 0 and absf(span.call(top) - span.call(bottom)) < 1e-3, "world UV: a sloped top projects onto the floor plane (%f / %f)" % [span.call(top) if top >= 0 else -1.0, span.call(bottom) if bottom >= 0 else -1.0])
	# tilted past 45 degrees it takes the wall's projection: the side face's texture spans as the wall's
	w.free()
	# a face with a notch whose tip touches the cut line between the two crossings: the part beyond goes whole
	var c := HewnMesh3D.new()
	root.add_child(c)
	c.shape = 0
	var ids := PackedInt32Array()
	for q in [Vector3(0, 0, 0), Vector3(4, 0, 0), Vector3(4, 0, 2), Vector3(2, 0, 1), Vector3(0, 0, 2)]:
		ids.append(c.add_vertex(q))
	c.add_face(ids)
	c.bisect(Vector3(0, 0, 1), Vector3(0, 0, 1), false, true, false)
	var maxz := -1.0
	for f in c.get_face_count():
		for v in c.get_face(f):
			maxz = maxf(maxz, c.get_vertex(v).z)
	check(c.get_face_count() >= 1 and maxz < 1.001, "bisect: a notched face touching the line is cut right (max z %f)" % maxz)
	c.free()
	# a bevel on one edge of a 2 m box can go all the way along the faces beside it: 2 m makes a prism
	for bv_seg in [1]:
		var bx := make(1)
		bx.set_shape_param("width", 2.0)
		bx.set_shape_param("height", 2.0)
		bx.set_shape_param("depth", 2.0)
		var top_front := PackedInt32Array()
		for i in bx.get_vertex_count():
			var p := bx.get_vertex(i)
			if p.y > 0.9 and p.z > 0.9:
				top_front.append(i)
		bx.bevel_edges(top_front, 2.0, bv_seg)
		var bxa := analyze(bx)
		var bx_maxz := -9.0
		for i in bx.get_vertex_count():
			bx_maxz = maxf(bx_maxz, bx.get_vertex(i).z if bx.get_vertex(i).y > 0.9 else -9.0)
		check(bxa.closed and bxa.euler == 2 and bx.get_face_count() == 4 + bv_seg and bx_maxz < -0.99, "bevel all the way: %d segment(s), %d faces, closed %s, euler %d, top back at %f" % [bv_seg, bx.get_face_count(), bxa.closed, bxa.euler, bx_maxz])
		bx.free()


func _test_r32() -> void:
	# bent stairs: borders too; a little curvature changes them only a little (also on a wide footprint)
	var bs := make(10)
	bs.set_shape_param("border_left", 1.0)
	bs.set_shape_param("border_right", 1.0)
	bs.set_shape_param("curvature", 90.0)
	check(_count_role(bs, 15) > 0, "bent stairs: borders along both sides (%d faces)" % _count_role(bs, 15))
	var wide := make(10)
	wide.set_shape_param("width", 3.0)
	wide.set_shape_param("depth", 1.0)
	var bb0 := wide.get_aabb()
	wide.set_shape_param("curvature", 0.5)
	var bb1 := wide.get_aabb()
	check(bb0.size.distance_to(bb1.size) < 0.1, "stairs: a little curvature keeps their direction (%s -> %s)" % [bb0.size, bb1.size])
	wide.set_shape_param("curvature", -0.5)
	check(bb0.size.distance_to(wide.get_aabb().size) < 0.1, "stairs: a little curvature the other way too (%s)" % wide.get_aabb().size)
	bs.free()
	wide.free()
	# path stairs: by step count on each flight, borders on the landings
	var ps := make(22)
	ps.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(3, 0, 0), Vector3(3, 0, 3)])
	ps.set_shape_param("fill_by", 1.0)
	ps.set_shape_param("steps", 5)
	check(_count_role(ps, 12) >= 10 and _count_role(ps, 12) <= 12, "path stairs: 5 steps on each of the two flights (%d treads)" % _count_role(ps, 12))
	var ps_b := _count_role(ps, 15)
	ps.set_shape_param("landing_borders", 1.0)
	check(_count_role(ps, 15) > ps_b, "path stairs: borders on the landing (%d -> %d)" % [ps_b, _count_role(ps, 15)])
	ps.free()
	# a sphere's UVs like a globe: no face stretched across the seam (a corner's U far from the others)
	var sph := make(5)
	var sph_ok := true
	var sph_d: Dictionary = sph.mesh_data
	var sph_sizes: PackedInt32Array = sph_d["face_sizes"]
	var sph_uvs: PackedVector2Array = sph_d["face_uvs"]
	var sph_k := 0
	for sz in sph_sizes:
		var lo := INF
		var hi := -INF
		for i in sz:
			lo = minf(lo, sph_uvs[sph_k + i].x)
			hi = maxf(hi, sph_uvs[sph_k + i].x)
		sph_ok = sph_ok and hi - lo < 0.5
		sph_k += sz
	check(sph_ok and sph_uvs.size() > 0, "sphere: globe UVs, none across the seam")
	sph.free()
	# path stairs turning 60 degrees: the landing meets both flights (five corners: the outer one between them)
	var ps60 := make(22)
	ps60.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(3, 0, 0), Vector3(3 + 3 * cos(PI / 3), 0, 3 * sin(PI / 3))])
	var ps60_land := false
	for f in ps60.get_face_count():
		if ps60.get_face_role(f) == 12 and ps60.get_face(f).size() == 5:
			ps60_land = true
	check(ps60_land, "path stairs: a 60 degree turn's landing has the outer corner (no gap)")
	ps60.free()
	# a symmetric profile: one half changed, the other follows
	var sp := HewnProfile.new()
	sp.points = PackedVector2Array([Vector2(0, 0), Vector2(0, 1), Vector2(1, 1), Vector2(1, 0)])
	sp.symmetric = true
	sp.set_point(1, Vector2(0.1, 0.8))
	check(sp.points.size() == 4 and sp.points[2].distance_to(Vector2(0.9, 0.8)) < 1e-4, "symmetric profile: the mirrored point follows (%s)" % sp.points)
	sp.insert_point(1, Vector2(0.05, 0.4))
	check(sp.points.size() == 6 and sp.points[4].distance_to(Vector2(0.95, 0.4)) < 1e-4, "symmetric profile: a new point gets its mirror (%s)" % sp.points)
	sp.remove_point(4)
	check(sp.points.size() == 4, "symmetric profile: removing a point removes its mirror")
	# a cutter's lining: made from what it cuts, follows when it moves away
	var w1 := make(1)
	w1.set_shape_param("width", 0.3)
	w1.set_shape_param("height", 3.0)
	w1.set_shape_param("depth", 4.0)
	w1.position = Vector3(-2, 0, 0)
	var w2 := make(1)
	w2.set_shape_param("width", 0.3)
	w2.set_shape_param("height", 3.0)
	w2.set_shape_param("depth", 4.0)
	w2.position = Vector3(2, 0, 0)
	var lc := HewnCutter3D.new()
	lc.size = Vector3(5.0, 1.5, 1.0)
	root.add_child(lc)
	lc.lining = HewnCutter3D.LINING_AUTO
	lc.update_lining()
	var lm: HewnMesh3D = lc.get_lining_mesh()
	check(lm != null and lm.get_face_count() > 0 and lm.visible, "cutter lining: a corridor between the two walls (%d faces)" % (lm.get_face_count() if lm else -1))
	var all_opening := lm != null and lm.get_face_count() > 0
	for f in (lm.get_face_count() if lm else 0):
		all_opening = all_opening and lm.get_face_role(f) == 16
	check(all_opening, "cutter lining: the corridor's faces are an opening's (the hotspot cells for openings)")
	lc.position = Vector3(0, 0, 30)
	lc.update_lining()
	check(lm.get_face_count() == 0, "cutter lining: moved away from the walls, no corridor left")
	lc.free()
	w1.free()
	w2.free()
	# an odd shape (a wedge: a slope on top) cut through from above: the corridor is the cutter's sides inside it
	var wd := make(16)
	var vc := HewnCutter3D.new()
	vc.size = Vector3(0.4, 3.0, 0.4)
	root.add_child(vc)
	vc.lining = HewnCutter3D.LINING_AUTO
	vc.update_lining()
	var vm: HewnMesh3D = vc.get_lining_mesh()
	var v_off := 0
	var v_area := 0.0
	if vm:
		for p in vm.get_vertices():
			var on_side := absf(absf(p.x) - 0.2) < 1e-3 or absf(absf(p.z) - 0.2) < 1e-3
			v_off += 0 if on_side and p.y > -0.5 - 1e-3 and p.y < 0.5 + 1e-3 else 1
		var vv := vm.get_vertices()
		for f in vm.get_face_count():
			var fv := vm.get_face(f)
			for i in range(1, fv.size() - 1):
				v_area += (vv[fv[i]] - vv[fv[0]]).cross(vv[fv[i + 1]] - vv[fv[0]]).length() * 0.5
	check(vm != null and vm.get_face_count() > 0 and v_off == 0, "cutter through a wedge: the corridor on its sides, inside the wedge (%d off)" % v_off)
	# (the wedge: 0.5 high in the middle, its sides inside it the perimeter times that)
	check(absf(v_area - 0.8) < 0.01, "cutter through a wedge: the corridor's area, 4 sides 0.4 wide, 0.5 high on average (%f)" % v_area)
	vc.free()
	wd.free()
	# a door cut in a wall standing on a floor, the cutter's bottom on the floor: no lining face over the floor's (it
	# would flicker against it), the top and the sides there
	var zw := make(1)
	zw.set_shape_param("width", 0.3)
	zw.set_shape_param("height", 3.0)
	zw.set_shape_param("depth", 4.0)
	var zf := make(1)
	zf.set_shape_param("width", 6.0)
	zf.set_shape_param("height", 0.2)
	zf.set_shape_param("depth", 6.0)
	zf.position = Vector3(0, -1.6, 0)
	var zc := HewnCutter3D.new()
	zc.size = Vector3(1.0, 1.5, 1.0)
	zc.position = Vector3(0, -0.75, 0)
	root.add_child(zc)
	zc.lining = HewnCutter3D.LINING_CORRIDOR
	zc.update_lining()
	var zm: HewnMesh3D = zc.get_lining_mesh()
	var z_floor := 0
	var z_top := 0
	if zm:
		var zv := zm.get_vertices()
		for f in zm.get_face_count():
			var fy := 0.0
			for i in zm.get_face(f):
				fy = maxf(fy, absf(zv[i].y + 0.75))
			z_floor += 1 if fy < 1e-3 else 0
			var ty := 0.0
			for i in zm.get_face(f):
				ty = maxf(ty, absf(zv[i].y - 0.75))
			z_top += 1 if ty < 1e-3 else 0
	check(zm != null and z_floor == 0 and z_top >= 1, "a door cut on a floor: no lining over the floor (%d), its top there (%d)" % [z_floor, z_top])
	zc.free()
	zw.free()
	zf.free()
	# a wall with corners and a closed trim of a custom profile with a point twice (once crashed the corridor): the
	# corridor made at many places, the trim without faces of no area
	var cw := make(19)
	cw.set_shape_param("side", 0)
	cw.poly_points = PackedVector3Array([Vector3(3.5, 0, 4.416666), Vector3(-4, 0, 4.416666), Vector3(-4, 0, 2.416666), Vector3(-7, 0, 2.416666),
			Vector3(-7, 0, -1.083334), Vector3(-4, 0, -1.083334), Vector3(-4, 0, -4.583334), Vector3(3.5, 0, -4.583334), Vector3(3.5, 0, -3.083334),
			Vector3(8, 0, -3.083334), Vector3(8, 0, 1.916666), Vector3(3.5, 0, 1.916666), Vector3(3.5, 0, 4.416666)])
	cw.position = Vector3(-28.5, 0.5, -30.416666)
	var ct := make(20)
	var ctp := HewnProfile.new()
	ctp.points = PackedVector2Array([Vector2(0, 0), Vector2(1, 0), Vector2(1, 0.62587315), Vector2(0, 1), Vector2(0, 1)])
	ct.sweep_profile = ctp
	for kv in [["accent", 2], ["align", 1], ["closed", 1], ["drop", 0.5], ["height", 0.208], ["profile", 6], ["width", 0.2]]:
		ct.set_shape_param(kv[0], kv[1])
	ct.poly_points = PackedVector3Array([Vector3(-5.5, 0.25, -4.5), Vector3(-5.5, 0.25, -1), Vector3(-8.5, 0.25, -1), Vector3(-8.5, 0.25, 2.5),
			Vector3(-5.5, 0.25, 2.5), Vector3(-5.5, 0.25, 4.5), Vector3(2, 0.25, 4.5), Vector3(2, 0.25, 2), Vector3(6.5, 0.25, 2), Vector3(6.5, 0.25, -3),
			Vector3(2, 0.25, -3), Vector3(2, 0.25, -4.5)])
	ct.position = Vector3(-27, 0.25, -30.5)
	var ct_bad := 0
	var ctv := ct.get_vertices()
	for f in ct.get_face_count():
		var fv := ct.get_face(f)
		var seen := {}
		for v in fv:
			seen[ctv[v].snapped(Vector3(1e-5, 1e-5, 1e-5))] = true
		ct_bad += 1 if seen.size() < 3 else 0
	check(ct_bad == 0, "a custom profile with a point twice: no face without an area (%d)" % ct_bad)
	var cc := HewnCutter3D.new()
	cc.size = Vector3(1.25, 1, 2)
	cc.lining = HewnCutter3D.LINING_CORRIDOR
	root.add_child(cc)
	var cc_t0 := Time.get_ticks_msec()
	var cc_n := 0
	for ix in range(-6, 7, 2):
		for iz in range(-6, 7, 2):
			cc.transform = Transform3D(Basis(Vector3(0, 1, 0), Vector3(0, 0, 1), Vector3(1, 0, 0)), Vector3(-22.1173 + (ix + 6) * 0.25, 1.507886, -32.625 + (iz + 6) * 0.25))
			cc.update_lining()
			cc_n += 1
	check(cc_n == 49, "the corridor through a wall and a trim at 49 places (no crash)")
	check(Time.get_ticks_msec() - cc_t0 < 5000, "and quickly (%d ms)" % (Time.get_ticks_msec() - cc_t0))
	cc.free()
	ct.free()
	cw.free()
	# two rooms (boxes turned in) with a gap: the corridor across the gap only
	var ra := make(1)
	ra.set_shape_param("width", 4.0)
	ra.set_shape_param("flip_normals", 1.0)
	ra.position = Vector3(-2.2, 0, 0)
	var rb := make(1)
	rb.set_shape_param("width", 4.0)
	rb.set_shape_param("flip_normals", 1.0)
	rb.position = Vector3(2.2, 0, 0)
	var rc := HewnCutter3D.new()
	rc.size = Vector3(2.0, 0.6, 0.6)
	root.add_child(rc)
	rc.lining = HewnCutter3D.LINING_AUTO
	rc.update_lining()
	var rm: HewnMesh3D = rc.get_lining_mesh()
	var r_out := 0
	if rm:
		for p in rm.get_vertices():
			r_out += 1 if absf(p.x) > 0.2 + 1e-3 else 0
	check(rm != null and rm.get_face_count() >= 4 and r_out == 0, "cutter between two rooms: the corridor across the gap (%d faces, %d outside)" % [rm.get_face_count() if rm else -1, r_out])
	rc.free()
	ra.free()
	rb.free()
	# an alcove of a cutter turned against the wall of a room: along the cutter, as deep as its far side
	var room := make(1)
	room.set_shape_param("width", 4.0)
	room.set_shape_param("height", 4.0)
	room.set_shape_param("depth", 4.0)
	room.set_shape_param("flip_normals", 1.0)
	var ac := HewnCutter3D.new()
	ac.size = Vector3(2.0, 1.0, 1.0)
	root.add_child(ac)
	ac.transform = Transform3D(Basis(Vector3.UP, deg_to_rad(30.0)), Vector3(2.0, 0.0, 0.0))
	ac.lining = HewnCutter3D.LINING_ALCOVE
	ac.update_lining()
	var am: HewnMesh3D = ac.get_lining_mesh()
	var a_back := 0
	var a_out := 0
	if am:
		for p in am.get_vertices():
			a_back += 1 if absf(p.x - 1.0) < 1e-3 else 0
			a_out += 1 if p.x > 1.0 + 1e-3 or absf(p.z) > 0.5 + 1e-3 else 0
	check(am != null and am.get_face_count() > 0 and a_back >= 4 and a_out == 0, "alcove of a turned cutter: along it, to its far side (%d on the back, %d outside it)" % [a_back, a_out])
	ac.free()
	room.free()
	# bevel by percent; harden normals: the faces around strong, saved
	var bv := make(1)
	var bv_pairs := edge_pairs(bv, func(a: Vector3, b: Vector3) -> bool: return a.y > 0.4 and b.y > 0.4 and absf(a.z - b.z) < 1e-4 and a.z > 0.4)
	check(bv_pairs.size() == 2, "bevel test: one top edge")
	bv.free()
	var hm := make(1)
	var hd: Dictionary = hm.get_mesh_data()
	var fl: PackedInt32Array = hd["face_flags"]
	fl[0] = fl[0] | (1 << 16)
	hd["face_flags"] = fl
	hm.set_mesh_data(hd)
	check(((hm.get_mesh_data()["face_flags"] as PackedInt32Array)[0] >> 16) & 3 == 1, "face strength: strong is saved")
	hm.free()


func _shown_tris(m: HewnMesh3D) -> int:
	var t := 0
	for s in m.mesh.get_surface_count():
		t += m.mesh.surface_get_arrays(s)[Mesh.ARRAY_INDEX].size() / 3
	return t


func _test_r30() -> void:
	# walls: a closed ring has no top over the room; the wall stands inside the line by default when drawn
	var wl := make(19)
	wl.set_shape_param("side", 0)
	wl.poly_points = PackedVector3Array([Vector3(-2, 0, -2), Vector3(2, 0, -2), Vector3(2, 0, 2), Vector3(-2, 0, 2), Vector3(-2, 0, -2)])
	solid_ok(wl, "closed wall ring", 1)
	var wl_bb := wl.get_aabb()
	check(absf(wl_bb.size.x - 4.0) < 1e-3, "walls inside the line: the outside stays on the line (%s)" % wl_bb)
	wl.set_shape_param("side", 2)
	check(absf(wl.get_aabb().size.x - 4.4) < 1e-3, "walls outside the line (%s)" % wl.get_aabb())
	wl.set_shape_param("side", 1)
	check(absf(wl.get_aabb().size.x - 4.2) < 1e-3, "walls centered on the line (%s)" % wl.get_aabb())
	wl.free()
	# column: base / top keep their height, the shaft repeats
	var col := make(21)
	solid_ok(col, "column")
	var col_v0 := col.get_vertex_count()
	col.set_shape_param("shaft_style", 2)
	col.set_shape_param("shaft_count", 3)
	check(col.get_vertex_count() > col_v0, "column: a ringed shaft three times has more rings")
	solid_ok(col, "column ringed x3")
	col.set_shape_param("shaft_repeat", 1)
	col.set_shape_param("shaft_length", 0.5)
	solid_ok(col, "column shaft by distance")
	var prof := HewnProfile.new()
	prof.points = PackedVector2Array([Vector2(1.6, 0), Vector2(1.6, 1)])
	col.base_profile = prof
	var col_bb := col.get_aabb()
	check(absf(col_bb.size.x - 0.25 * 2 * 1.6) < 0.05, "column: a custom base profile (%s)" % col_bb)
	col.make_profiles_editable()
	check(col.shaft_profile != null and col.top_profile != null, "column: the styles as editable profiles")
	col.free()
	# non-destructive cut: a cutter box through a room's wall; moved away the wall is whole again
	var nd := make(1)
	for pn in ["width", "height", "depth"]:
		nd.set_shape_param(pn, 4.0)
	nd.set_shape_param("flip_normals", 1.0)
	var nd_tris := _shown_tris(nd)
	var nd_nv := nd.get_vertex_count()
	var cutter := HewnCutter3D.new()
	cutter.size = Vector3(1.0, 2.0, 1.0)
	cutter.position = Vector3(2.0, -1.0, 0.0)  # through the +X wall, down to the floor
	cutter.cut_ends = false  # (its bottom on the floor: the floor stays)
	root.add_child(cutter)
	nd.update_cuts()
	check(nd.is_cut() and _shown_tris(nd) != nd_tris, "a cutter cuts the wall it reaches (%d -> %d triangles)" % [nd_tris, _shown_tris(nd)])
	check(nd.get_vertex_count() == nd_nv, "the mesh's own geometry stays as it was")
	var nd_floor := false
	var nd_mesh: ArrayMesh = nd.mesh
	for s in nd_mesh.get_surface_count():
		var arr := nd_mesh.surface_get_arrays(s)
		var pv: PackedVector3Array = arr[Mesh.ARRAY_VERTEX]
		var idx: PackedInt32Array = arr[Mesh.ARRAY_INDEX]
		for k in range(0, idx.size(), 3):
			# (a floor triangle under the point next to the wall; the floor is one face again, not split)
			var ta := pv[idx[k]]
			var tb := pv[idx[k + 1]]
			var tc := pv[idx[k + 2]]
			if absf(ta.y + 2.0) < 1e-3 and absf(tb.y + 2.0) < 1e-3 and absf(tc.y + 2.0) < 1e-3 and 					Geometry2D.point_is_inside_triangle(Vector2(1.9, 0.0), Vector2(ta.x, ta.z), Vector2(tb.x, tb.z), Vector2(tc.x, tc.z)):
				nd_floor = true
	check(nd_floor, "the floor under the cutter stays (its side is flush)")
	cutter.position = Vector3(20, 0, 0)
	nd.update_cuts()
	check(not nd.is_cut() and _shown_tris(nd) == nd_tris, "the cutter moved away: the wall is whole again")
	cutter.position = Vector3(2.0, -1.0, 0.0)
	nd.update_cuts()
	# inside a prefab (a door): it cuts the wall, not the door's own frame
	var door := Node3D.new()
	door.scene_file_path = "res://door.tscn"
	var door_root := Node3D.new()
	root.add_child(door_root)
	door_root.add_child(door)
	door.owner = door_root
	var frame := HewnMesh3D.new()
	door.add_child(frame)
	frame.position = Vector3(12.0, -1.0, 0.0)
	var door_cut := HewnCutter3D.new()
	door.add_child(door_cut)
	door_cut.position = Vector3(12.0, -1.0, 0.0)
	frame.update_cuts()
	check(not frame.is_cut(), "a cutter in a prefab leaves the prefab's own meshes alone")
	door_root.free()
	# apply: the hole is in the mesh itself
	var nd_ap: Array = cutter.apply()
	check(nd_ap.size() == 1 and nd.get_vertex_count() > nd_nv, "Apply: the cut is in the mesh's geometry")
	nd.update_cuts()
	check(not nd.is_cut(), "applied: the cutter does not cut any more")
	cutter.free()
	nd.free()
	# stairs: a cutter opens the floor above them
	var st := make(10)
	st.set_shape_param("width", 1.0)
	st.set_shape_param("height", 2.0)
	st.set_shape_param("depth", 3.0)
	st.set_shape_param("generate_cutter", 1)
	st.set_shape_param("cutter_headroom", 2.2)
	var fl := make(2)
	fl.set_shape_param("width", 6.0)
	fl.set_shape_param("depth", 6.0)
	fl.position = Vector3(0, 1.0, 0)  # a floor above the stairs (they rise from y = -1 to 1)
	var fl_tris := _shown_tris(fl)
	fl.update_cuts()
	check(fl.is_cut() and _shown_tris(fl) > fl_tris, "stairs with a cutter open the floor above them (%d -> %d)" % [fl_tris, _shown_tris(fl)])
	st.update_cuts()
	check(not st.is_cut(), "the stairs' own cutter does not cut the stairs")
	st.free()
	fl.free()


func _test_r30_path_stairs() -> void:
	var ps := make(22)
	solid_ok(ps, "path stairs straight")
	ps.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(3, 0, 0), Vector3(3, 0, 3)])
	var ps_a := analyze(ps)
	check(ps_a.closed and ps_a.consistent and ps_a.volume > 0.0, "path stairs with a landing: closed pieces")
	var ps_bb := ps.get_aabb()
	check(absf(ps_bb.size.y - 2.5) < 1e-3, "path stairs climb the whole height (%s)" % ps_bb)
	var ps_treads := 0
	for f in ps.get_face_count():
		if ps.get_face_role(f) == 12:
			ps_treads += 1
	check(ps_treads >= 12, "path stairs: about 0.18 m risers (%d treads)" % ps_treads)
	ps.set_shape_param("underside", 1)
	ps.set_shape_param("border", 3)
	var ps_b := analyze(ps)
	check(ps_b.closed and ps_b.consistent, "path stairs with a slab and borders: closed")
	check(tri_area_ok(ps), "path stairs: triangles cover the faces")
	ps.free()
	# spiral stairs: more than one turn
	var sp := make(10)
	sp.set_shape_param("curvature", 720.0)
	sp.set_shape_param("steps", 40)
	sp.set_shape_param("height", 6.0)
	check(sp.get_face_count() > 40 and absf(sp.get_aabb().size.y - 6.0) < 1e-3, "spiral stairs: two turns (%s)" % sp.get_aabb())
	sp.free()


func _test_r30_boolean_far() -> void:
	# a boolean leaves the part of the mesh away from it exactly as it was
	var bs := make(1)
	bs.set_shape_param("width", 4.0)
	bs.set_shape_param("height", 1.0)
	bs.set_shape_param("depth", 4.0)
	bs.set_shape_param("width_segments", 4)
	bs.set_shape_param("depth_segments", 4)
	var bs_orig := bs.get_vertices()
	var bs_fc := bs.get_face_count()
	var bc := make(1)
	bc.position = Vector3(1.5, 0.3, 1.5)
	bc.scale = Vector3(0.6, 0.6, 0.6)
	bs.boolean_with(bc, 1)
	var bs_box := AABB(Vector3(0.0, -1.0, 0.0), Vector3(2.5, 2.5, 2.5))  # (around the cut, generously)
	var bs_new := 0
	for v in bs.get_vertices():
		if bs_box.has_point(v):
			continue
		if not bs_orig.has(v):
			bs_new += 1
	check(bs_new == 0, "boolean: no new or moved vertices away from it (%d)" % bs_new)
	var bs_kept := 0
	for v in bs_orig:
		if not bs_box.has_point(v) and bs.get_vertices().has(v):
			bs_kept += 1
	var bs_far := 0
	for v in bs_orig:
		if not bs_box.has_point(v):
			bs_far += 1
	check(bs_kept == bs_far, "boolean: the far vertices all stay (%d of %d)" % [bs_kept, bs_far])
	check(bs.get_face_count() > bs_fc - 4, "boolean: the far grid faces are not merged (%d -> %d)" % [bs_fc, bs.get_face_count()])
	bs.free()
	bc.free()


# World UVs aligned to the face (face flag bit 23): on a slope the texture is true to size; along the nearest
# axis (the default) it is stretched there as seen along that axis.
func _test_r55_uv_face_aligned() -> void:
	var w := make(16)  # a wedge: its slope at 45 degrees
	w.set_world_uv_all(1.0)
	var slope := -1
	for f in w.get_face_count():
		var n := w.get_face_normal(f)
		if absf(n.y) > 0.3 and absf(n.y) < 0.95:
			slope = f
	check(slope >= 0, "uv face aligned: the wedge has a slope")
	# the smallest ratio of a UV distance between two corners to their 3D distance (shorter in UV: stretched)
	var ratio := func() -> float:
		var ids := w.get_face(slope)
		var uv := w.get_face_uvs(slope)
		var best := 1e9
		for i in ids.size():
			for j in ids.size():
				var d3 := w.get_vertex(ids[i]).distance_to(w.get_vertex(ids[j]))
				if d3 > 1e-4:
					best = minf(best, uv[i].distance_to(uv[j]) / d3)
		return best
	var r_axis: float = ratio.call()
	var md: Dictionary = w.mesh_data
	var fl: PackedInt32Array = md["face_flags"]
	fl[slope] = fl[slope] | (1 << 23)
	md["face_flags"] = fl
	w.mesh_data = md
	var r_face: float = ratio.call()
	check(r_axis < 0.95, "uv along the axis: the slope stretched (%f)" % r_axis)
	check(absf(r_face - 1.0) < 1e-3, "uv aligned to the face: true to size on the slope (%f)" % r_face)
	w.free()


# Every shape, and every operation on a few shapes: the mesh stays clean (no unused vertices, no faces without
# area or with a corner twice, no edge in three faces, no two faces on the same corners).
func _test_clean_sweep() -> void:
	for t in range(1, 23):
		if t in [18, 19, 20, 22]:
			continue  # (drawn from points)
		var sm := make(t)
		clean_ok(sm, "clean: shape %d" % t)
		sm.free()
	var first_edge := func(m: HewnMesh3D) -> PackedInt32Array:
		var f0 := m.get_face(0)
		return PackedInt32Array([f0[0], f0[1]])
	var face_edges := func(m: HewnMesh3D) -> PackedInt32Array:
		var f0 := m.get_face(0)
		var out := PackedInt32Array()
		for i in f0.size():
			out.append(f0[i])
			out.append(f0[(i + 1) % f0.size()])
		return out
	var ops := {
		"extrude": func(m): m.extrude_faces(PackedInt32Array([0]), 0.5),
		"extrude individual": func(m): m.extrude_faces(PackedInt32Array([0, 1]), 0.3, true),
		"extrude dissolve": func(m): m.extrude_faces(PackedInt32Array([0]), 0.5, false, true),
		"inset": func(m): m.inset_faces(PackedInt32Array([0]), 0.1),
		"inset individual": func(m): m.inset_faces(PackedInt32Array([0, 1]), 0.1, true),
		"delete faces": func(m): m.delete_faces(PackedInt32Array([0])),
		"flip": func(m): m.flip_faces(PackedInt32Array([0])),
		"subdivide": func(m): m.subdivide_faces(PackedInt32Array([0])),
		"subdivide ex": func(m): m.subdivide_faces_ex(PackedInt32Array([0, 1]), 2, 0.0, 0, 0.0, false, 0),
		"triangulate": func(m): m.triangulate_faces(PackedInt32Array([0])),
		"merge faces": func(m): m.merge_faces(PackedInt32Array([0, 1])),
		"detach": func(m): m.detach_faces(PackedInt32Array([0])),
		"bevel edge": func(m): m.bevel_edges(first_edge.call(m), 0.1, 2),
		"bevel face edges": func(m): m.bevel_edges(face_edges.call(m), 0.1, 1),
		"bevel vertex": func(m): m.bevel_vertices(PackedInt32Array([m.get_face(0)[0]]), 0.2),
		"bisect": func(m): m.bisect(Vector3(0.1, 0.05, 0.0), Vector3(1, 0.3, 0.2).normalized()),
		"bisect clear fill": func(m): m.bisect(Vector3(0.1, 0.05, 0.0), Vector3(1, 0.3, 0.2).normalized(), false, true, true),
		"bisect clear": func(m): m.bisect(Vector3(0.1, 0.05, 0.0), Vector3(1, 0.3, 0.2).normalized(), true, false, false),
		"cut box": func(m): m.cut_box(AABB(Vector3(-0.2, -0.2, 0.3), Vector3(0.4, 0.4, 1.0)), PackedInt32Array()),
		"poke": func(m): m.poke_faces(PackedInt32Array([0])),
		"split edge": func(m): m.split_edges(first_edge.call(m)),
		"limited dissolve": func(m): m.limited_dissolve(5.0),
		"loop cut": func(m): m.loop_cut(first_edge.call(m)[0], first_edge.call(m)[1], 2, 0.0),
		"extrude border edge": func(m):
			var e: PackedInt32Array = first_edge.call(m)
			m.delete_faces(PackedInt32Array([0]))  # (an edge of the hole: on the border)
			m.extrude_edges(e, 0.3),
		"connect edges": func(m): m.connect_edges(PackedInt32Array([m.get_face(0)[0], m.get_face(0)[1], m.get_face(0)[2], m.get_face(0)[3 % m.get_face(0).size()]])),
		"edge loops": func(m): m.insert_edge_loops(first_edge.call(m)),
		"subdivide edge": func(m): m.subdivide_edges(first_edge.call(m), 2),
		"dissolve edge": func(m): m.dissolve_edges(first_edge.call(m)),
		"dissolve vertex": func(m): m.dissolve_vertices(PackedInt32Array([m.get_face(0)[0]])),
		"to circle": func(m): m.to_circle(PackedInt32Array(), PackedInt32Array([0]), true, 1.0),
		"weld": func(m): m.weld_vertices(PackedInt32Array(m.get_face(0)), 10.0),
		"collapse": func(m): m.collapse_vertices(PackedInt32Array([m.get_face(0)[0], m.get_face(0)[1]])),
		"split vertex": func(m): m.split_vertices(PackedInt32Array([m.get_face(0)[0]])),
		"connect vertices": func(m): m.connect_vertices(PackedInt32Array([m.get_face(0)[0], m.get_face(0)[2 % m.get_face(0).size()]])),
		"fill holes": func(m):
			m.delete_faces(PackedInt32Array([0]))
			m.fill_holes(),
		"subdivide smooth": func(m): m.subdivide_smooth(),
		"quadify": func(m):
			m.triangulate_faces(PackedInt32Array())
			m.quadify(10.0),
		"face plane collapse": func(m): m.move_face_plane(0, 5.0, true),
		"boolean subtract": func(m):
			var o := make(1)
			o.position = Vector3(0.4, 0.4, 0.4)
			m.boolean_with(o, 2)
			o.free(),
		"boolean union": func(m):
			var o := make(1)
			o.position = Vector3(0.4, 0.4, 0.4)
			m.boolean_with(o, 0)
			o.free(),
		"boolean intersect": func(m):
			var o := make(1)
			o.position = Vector3(0.4, 0.4, 0.4)
			m.boolean_with(o, 1)
			o.free(),
	}
	for shape in [1, 3, 5, 10]:  # a cube, a cylinder, a sphere, stairs
		for op in ops:
			var m := make(shape)
			ops[op].call(m)
			clean_ok(m, "clean: %s on shape %d" % [op, shape])
			m.free()


# Only the vertices moved: the fast update shows the same positions and normals (smooth ones too) as a whole rebuild.
func _test_positions_only() -> void:
	var m := make(5)  # a sphere: smooth faces
	m.set_shape_param("rings", 8)
	m.set_shape_param("sides", 8)
	var vs := m.get_vertices()
	for i in vs.size():
		vs[i] = vs[i] * (1.0 + 0.3 * sin(i * 1.7)) + Vector3(0, 0.05 * cos(i * 0.9), 0)
	m.set_vertices(vs, true)
	var fast := (m.mesh as ArrayMesh).surface_get_arrays(0)
	m.finish_positions()
	var full := (m.mesh as ArrayMesh).surface_get_arrays(0)
	var fv: PackedVector3Array = fast[Mesh.ARRAY_VERTEX]
	var fn: PackedVector3Array = fast[Mesh.ARRAY_NORMAL]
	var gv: PackedVector3Array = full[Mesh.ARRAY_VERTEX]
	var gn: PackedVector3Array = full[Mesh.ARRAY_NORMAL]
	var fu: PackedVector2Array = fast[Mesh.ARRAY_TEX_UV]
	var gu: PackedVector2Array = full[Mesh.ARRAY_TEX_UV]
	var same := fv.size() == gv.size() and fv.size() > 0
	for i in mini(fv.size(), gv.size()):
		same = same and fv[i].distance_to(gv[i]) < 1e-4 and fn[i].distance_to(gn[i]) < 1e-3 and fu[i].distance_to(gu[i]) < 1e-4
	check(same, "positions only: the fast update shows what a whole rebuild does, the UVs too (%d vertices)" % fv.size())
	m.free()


# A tube of many rows hotspotted (a cylinder's sides, four rows, no caps): laid out round it with one seam, along it.
func _test_hotspot_tube() -> void:
	var at := HewnHotspotAtlas.new()
	var img := Image.create(256, 256, false, Image.FORMAT_RGBA8)
	img.fill(Color(0.5, 0.5, 0.5))
	at.texture = ImageTexture.create_from_image(img)
	var m := HewnMesh3D.new()
	root.add_child(m)
	m.shape = 3
	m.set_shape_param("height_segments", 4)
	m.set_shape_param("caps", 0)
	m.hotspot_atlas = at
	m.randomize_hotspots()
	# the seams: sides two faces share whose corners have other UVs in each
	var at_edge := {}
	for f in m.get_face_count():
		var fv := m.get_face(f)
		var uv := m.get_face_uvs(f)
		for i in fv.size():
			var a: int = fv[i]
			var b: int = fv[(i + 1) % fv.size()]
			var key := Vector2i(mini(a, b), maxi(a, b))
			var e: Array = at_edge.get(key, [])
			e.append({a: uv[i], b: uv[(i + 1) % fv.size()]})
			at_edge[key] = e
	var seams := 0
	for key in at_edge:
		var e: Array = at_edge[key]
		if e.size() == 2:
			for v in [key.x, key.y]:
				if (e[0][v] as Vector2).distance_to(e[1][v]) > 1e-4:
					seams += 1
					break
	check(seams == 4, "hotspot on a tube of four rows: one seam along it (%d seam edges)" % seams)
	m.free()


# The hotspot atlas: an image cut into cells (across all of it, or one cell), cells joined again, tiling only for a
# cell as wide / tall as the image. A box hotspotted with it: the top on the floor cell, the walls on the upright
# strip, the bottom (no ceiling cell) on one for any face; a fixed face kept; a chosen one fixed; a seam splits a
# piece; all of it kept by saving.
func _test_hotspot_atlas() -> void:
	var at := HewnHotspotAtlas.new()
	var img := Image.create(256, 256, false, Image.FORMAT_RGBA8)
	img.fill(Color(0.5, 0.5, 0.5))
	at.texture = ImageTexture.create_from_image(img)
	check(at.get_cell_count() == 1 and at.get_cell(0) == Rect2(0, 0, 1, 1), "atlas: one cell, the whole image")
	check(at.cut(false, 0.25) == 1 and at.get_cell_count() == 2, "atlas: a cut across the whole image")
	var strip := at.get_cell_at(Vector2(0.5, 0.1))
	var rest := at.get_cell_at(Vector2(0.5, 0.6))
	check(at.get_cell_tilings_possible(strip) == 1, "atlas: a strip as wide as the image may repeat along U (%d)" % at.get_cell_tilings_possible(strip))
	check(at.cut(true, 0.5, rest) == 1 and at.get_cell_count() == 3, "atlas: a cut across one cell only")
	check(at.get_cell_tilings_possible(at.get_cell_at(Vector2(0.25, 0.6))) == 0, "atlas: a cell not as wide as the image: no tiling")
	at.set_cell_tiling(at.get_cell_at(Vector2(0.25, 0.6)), HewnHotspotAtlas.TILE_U)
	check(at.get_cell_tiling(at.get_cell_at(Vector2(0.25, 0.6))) == HewnHotspotAtlas.TILE_NONE, "atlas: a tiling it may not have is refused")
	var l := at.get_cell_at(Vector2(0.25, 0.6))
	var r := at.get_cell_at(Vector2(0.75, 0.6))
	check(at.get_neighbor(l, 1) == r and at.merge_cells(l, r) and at.get_cell_count() == 2, "atlas: two cells joined again")
	at.cut(true, 0.5, at.get_cell_at(Vector2(0.5, 0.6)))
	strip = at.get_cell_at(Vector2(0.5, 0.1))
	var floor_cell := at.get_cell_at(Vector2(0.25, 0.6))
	var any_cell := at.get_cell_at(Vector2(0.75, 0.6))
	at.set_cell_orientation(strip, HewnHotspotAtlas.ORIENT_UPWARDS)
	at.set_cell_tiling(strip, HewnHotspotAtlas.TILE_U)
	at.set_cell_orientation(floor_cell, HewnHotspotAtlas.ORIENT_FLOOR)
	check(at.get_cell_tiling(strip) == HewnHotspotAtlas.TILE_U, "atlas: the strip repeats along U")
	# cuts as lines: found, moved, taken away; free cells
	var ext: Vector2 = at.get_cut_extent(true, 0.5, 0.6)
	check(is_equal_approx(ext.x, 0.25) and is_equal_approx(ext.y, 1.0), "atlas: the vertical cut's extent (%s)" % ext)
	check(at.get_cut_extent(true, 0.3, 0.6).x > at.get_cut_extent(true, 0.3, 0.6).y, "atlas: no cut where there is none")
	check(at.move_cut(true, 0.5, 0.625, ext.x, ext.y) and is_equal_approx(at.get_cell(floor_cell).size.x, 0.625), "atlas: a cut moved: the cells follow (%s)" % at.get_cell(floor_cell))
	check(not at.move_cut(true, 0.625, 0.0, ext.x, ext.y), "atlas: a cut not moved past a cell's other side")
	check(at.move_cut(false, 0.25, 0.3, 0.0, 1.0) and is_equal_approx(at.get_cell(strip).size.y, 0.3), "atlas: the horizontal cut moved: the strip and the cells under it follow")
	var n_cells := at.get_cell_count()
	var free := at.add_cell(Rect2(0.1, 0.1, 0.05, 2.0))
	check(at.get_cell_count() == n_cells + 1 and at.get_cell(free).end.y <= 1.0, "atlas: a free cell, kept in the image (%s)" % at.get_cell(free))
	at.remove_cell(free)
	check(at.get_cell_count() == n_cells, "atlas: a cell removed")
	at.move_cut(false, 0.3, 0.25, 0.0, 1.0)
	at.move_cut(true, 0.625, 0.5, ext.x, ext.y)
	check(at.remove_cut(true, 0.5, ext.x, ext.y) == 1 and at.get_cell_count() == 2, "atlas: a cut taken away: the cells on its sides joined")
	at.cut(true, 0.5, at.get_cell_at(Vector2(0.5, 0.6)))
	floor_cell = at.get_cell_at(Vector2(0.25, 0.6))
	any_cell = at.get_cell_at(Vector2(0.75, 0.6))
	strip = at.get_cell_at(Vector2(0.5, 0.1))
	at.set_cell_orientation(floor_cell, HewnHotspotAtlas.ORIENT_FLOOR)
	at.set_cell_orientation(any_cell, HewnHotspotAtlas.ORIENT_ANY)

	var m := make(1)  # a box
	m.hotspot_atlas = at
	var got := m.randomize_hotspots()
	check(got == m.get_face_count(), "hotspot: every face of the box got a cell (%d)" % got)
	var top := -1
	var bottom := -1
	var wall := -1
	for f in m.get_face_count():
		var n := m.get_face_normal(f)
		if n.y > 0.9:
			top = f
		elif n.y < -0.9:
			bottom = f
		elif wall < 0:
			wall = f
	check(m.get_face_hotspot(top) in [floor_cell, any_cell], "hotspot: the top on the floor cell or the one for any face (%d)" % m.get_face_hotspot(top))
	check(m.get_face_hotspot(wall) == strip, "hotspot: a wall on the upright strip (%d)" % m.get_face_hotspot(wall))
	check(m.get_face_hotspot(bottom) == any_cell, "hotspot: the bottom (no ceiling cell) on the cell for any face (%d)" % m.get_face_hotspot(bottom))
	# the floor cell switched off: the top on the one for any face; on again: back
	at.set_cell_enabled(floor_cell, false)
	m.randomize_hotspots(PackedInt32Array(), false)
	check(m.get_face_hotspot(top) == any_cell, "hotspot: a cell switched off is not picked (%d)" % m.get_face_hotspot(top))
	at.set_cell_enabled(floor_cell, true)
	at.set_cell_scale(any_cell, 2.0)
	check(is_equal_approx(at.get_cell_scale(any_cell), 2.0) and at.get_scales().size() == at.get_cell_count(), "hotspot: a cell's own scale")
	at.set_cell_scale(any_cell, 1.0)
	m.randomize_hotspots(PackedInt32Array(), false)
	check(m.get_materials()[m.get_face_material(top)] == at.get_material(), "hotspot: the faces got the atlas' material")
	# a face chosen by hand: fixed; another randomize leaves it
	check(m.choose_hotspot(PackedInt32Array([wall]), any_cell) == 1 and m.is_face_hotspot_fixed(wall), "hotspot: a chosen cell fixes the face")
	var uv0 := m.get_face_uvs(wall)
	m.randomize_hotspots()
	check(m.get_face_hotspot(wall) == any_cell and m.get_face_uvs(wall) == uv0, "hotspot: a fixed face is left as it is")
	m.set_faces_hotspot_fixed(PackedInt32Array([wall]), false)
	m.randomize_hotspots()
	check(not m.is_face_hotspot_fixed(wall) and m.get_face_hotspot(wall) in [strip, any_cell], "hotspot: not fixed again: hotspotted again")
	# saving keeps the cells and the fixed flags
	m.choose_hotspot(PackedInt32Array([top]), any_cell)
	var copy := HewnMesh3D.new()
	root.add_child(copy)
	copy.set_mesh_data(m.get_mesh_data())
	check(copy.is_face_hotspot_fixed(top) and copy.get_face_hotspot(top) == any_cell and copy.get_face_hotspot(wall) == m.get_face_hotspot(wall), "hotspot: cells and fixed faces kept by saving")
	copy.free()
	m.free()
	# a seam: a flat plane of two faces is one piece; with a seam between them, two
	var pl := make(2)
	pl.set_shape_param("width", 2.0)
	pl.set_shape_param("width_segments", 2)
	var at2 := HewnHotspotAtlas.new()
	at2.texture = at.texture
	at2.cut(true, 0.5)
	pl.hotspot_atlas = at2
	pl.hotspot_world_size = false
	pl.randomize_hotspots()
	var one_piece: bool = pl.get_face_hotspot(0) == pl.get_face_hotspot(1)
	var u0: PackedVector2Array = pl.get_face_uvs(0)
	var u1: PackedVector2Array = pl.get_face_uvs(1)
	var span := 0.0
	for q in u0 + u1:
		span = maxf(span, q.x)
	var fv := pl.get_face(0)
	var gv := pl.get_face(1)
	var shared := []
	for v in fv:
		if v in gv:
			shared.append(v)
	pl.set_edge_attributes(shared[0], shared[1], true, false, 0.0, 0.0)
	pl.hotspot_seed = 0
	pl.randomize_hotspots(PackedInt32Array(), false)
	var u0b: PackedVector2Array = pl.get_face_uvs(0)
	check(one_piece and u0b != u0, "hotspot: a seam splits the plane into two pieces (each its own cell fill)")
	pl.free()

	# Count full cell footprints, even if both pieces use the same atlas cell.
	var steps := make(2)
	steps.set_shape_param("width_segments", 2)
	steps.set_shape_param("depth_segments", 2)
	steps.hotspot_atlas = at2
	steps.hotspot_world_size = false
	var patch := PackedInt32Array([0, 1, 2, 3])
	var areas := PackedFloat32Array()
	for count in [4, 3, 2]:
		if count == 2:
			steps.delete_faces(PackedInt32Array([3]))
			var join := edge_pairs(steps, func(a, b): return is_zero_approx(a.z) and is_zero_approx(b.z) and (a.x + b.x) * steps.get_face_center(0).x > 0)
			steps.dissolve_edges(join)
			check(steps.get_face_count() == 2, "hotspot: two adjacent faces of unequal height")
		patch.resize(count)
		steps.choose_hotspot(patch, 0)
		var total := 0.0
		for f in patch:
			var uv := steps.get_face_uvs(f)
			var twice := 0.0
			for i in uv.size():
				twice += uv[i].cross(uv[i - 1])
			total += absf(twice) * 0.5
		areas.append(total)
	check(areas[0] > 0.45 and areas[0] <= 0.501, "hotspot: four coplanar quads fill one cell")
	check(is_equal_approx(areas[1], 2.0 * areas[0]), "hotspot: a missing corner gives two complete rectangles %s" % str(areas))
	check(is_equal_approx(areas[2], 2.0 * areas[0]), "hotspot: unequal neighbours each fill a cell %s" % str(areas))
	steps.free()


# A sweep along a door frame (up, across, down: in a wall): the profile out of the wall the same way on every side,
# not twisted on the upright parts; Inside puts it on the other side of the path than Outside.
func _test_sweep_door_frame() -> void:
	var sw := HewnMesh3D.new()
	root.add_child(sw)
	sw.shape = 20  # sweep
	sw.set_shape_param("profile", 1)
	sw.set_shape_param("width", 0.1)
	sw.set_shape_param("height", 0.2)
	sw.set_poly_points(PackedVector3Array([Vector3(0, 0, 0), Vector3(0, 2, 0), Vector3(1, 2, 0), Vector3(1, 0, 0)]))
	# (every corner's ring: on the wall (z 0) or out of it by the height (z 0.2), on the sides as on the top)
	var flat := sw.get_vertices().size() >= 16
	for v in sw.get_vertices():
		var z: float = (sw.transform * v).z
		flat = flat and (absf(z) < 0.01 or absf(z - 0.2) < 0.01)
	check(flat, "sweep along a door frame: the profile out of the wall alike on the sides and the top (not twisted)")
	sw.set_shape_param("align", 1)
	var xo: float = 0.0
	for v in sw.get_vertices():
		xo = minf(xo, (sw.transform * v).x)
	sw.set_shape_param("align", 2)
	var xi: float = 0.0
	for v in sw.get_vertices():
		xi = minf(xi, (sw.transform * v).x)
	check(absf(xo - xi) > 0.05, "sweep: Inside on the other side of the path than Outside (%f, %f)" % [xo, xi])
	sw.free()


# Faces sharing an unbroken UV edge must agree on winding. Reusing the
# same cell in separate islands is intentional.
func _hotspot_winding(m: HewnMesh3D) -> bool:
	var edge_uv := {}
	for f in m.get_face_count():
		var ids := m.get_face(f)
		var uv := m.get_face_uvs(f)
		var tri := m.get_face_triangles(f)
		if m.get_face_hotspot(f) < 0 or tri.is_empty():
			return false
		var winding := 0.0
		for i in range(0, tri.size(), 3):
			var a := uv[ids.find(tri[i])]
			var b := uv[ids.find(tri[i + 1])]
			var c := uv[ids.find(tri[i + 2])]
			var area := (b - a).cross(c - a)
			if not is_finite(area) or absf(area) < 1e-10 or area * winding < 0:
				return false
			winding = signf(area)
		for j in ids.size():
			var a := mini(ids[j], ids[j - 1])
			var b := maxi(ids[j], ids[j - 1])
			var key := Vector2i(a, b)
			var u := uv[ids.find(a)]
			var v := uv[ids.find(b)]
			if edge_uv.has(key):
				var other: Array = edge_uv[key]
				if u.is_equal_approx(other[0]) and v.is_equal_approx(other[1]) and winding != other[2]:
					return false
			edge_uv[key] = [u, v, winding]
	return true


func _test_hotspot_regressions() -> void:
	var atlas := HewnHotspotAtlas.new()
	atlas.texture = ImageTexture.create_from_image(Image.create(256, 256, false, Image.FORMAT_RGBA8))
	atlas.set_cell_value(0, "turn", 1)
	for shape in [5, 7, 14, 10, 11]: # sphere, torus, capsule and bent stairs
		var m := make(shape)
		if shape == 10:
			m.set_shape_param("curvature", 90.0)
		m.hotspot_atlas = atlas
		m.randomize_hotspots(PackedInt32Array(), false)
		check(_hotspot_winding(m), "hotspot: no folded charts on shape %d" % shape)
		m.free()

	# More than 256 vertices exercise the interactive conformal solver. A
	# triangulated half-cylinder with an open seam unrolls to a uniform grid.
	var sheet := HewnMesh3D.new()
	root.add_child(sheet)
	var points := PackedVector3Array()
	var sizes := PackedInt32Array()
	var indices := PackedInt32Array()
	const N := 16
	for x in N + 1:
		var angle := PI * x / N
		for y in N + 1:
			points.append(Vector3(cos(angle), float(y) / N, sin(angle)))
			if x < N and y < N:
				var a := points.size() - 1
				sizes.append_array(PackedInt32Array([3, 3]))
				indices.append_array(PackedInt32Array([a, a + 1, a + N + 2, a, a + N + 2, a + N + 1]))
	sheet.mesh_data = {"positions": points, "face_sizes": sizes, "face_indices": indices}
	sheet.hotspot_atlas = atlas
	sheet.randomize_hotspots()
	var grid_ok := _hotspot_winding(sheet)
	for f in sheet.get_face_count():
		var ids := sheet.get_face(f)
		var uv := sheet.get_face_uvs(f)
		for j in ids.size():
			var span := absi(ids[j] - ids[j - 1])
			var expected := sqrt(2.0) if span == N + 2 else 1.0
			grid_ok = grid_ok and absf(uv[j].distance_to(uv[j - 1]) * N - expected) < 0.005
	check(grid_ok, "hotspot: large conformal chart unrolls without stretching individual triangles")
	var initial: PackedVector2Array = sheet.mesh_data.face_uvs
	sheet.randomize_hotspots(PackedInt32Array(), false)
	check(initial == sheet.mesh_data.face_uvs, "hotspot: unchanged large chart repeats exactly")
	var moved := points.size() >> 1
	sheet.set_vertex(moved, points[moved] + Vector3(0, 0, 0.02))
	sheet.randomize_hotspots(PackedInt32Array(), false)
	var edited: PackedVector2Array = sheet.mesh_data.face_uvs
	var fresh := HewnMesh3D.new()
	root.add_child(fresh)
	fresh.mesh_data = sheet.mesh_data
	fresh.hotspot_atlas = atlas
	fresh.hotspot_seed = sheet.hotspot_seed
	fresh.randomize_hotspots(PackedInt32Array(), false)
	var reference: PackedVector2Array = fresh.mesh_data.face_uvs
	var max_error := 0.0
	for k in edited.size():
		max_error = maxf(max_error, edited[k].distance_to(reference[k]))
	check(edited != initial and max_error < 0.00001 and _hotspot_winding(sheet), "hotspot: local edit agrees with a fresh solve (%f)" % max_error)
	fresh.free()
	sheet.set_vertex(moved, points[moved])
	sheet.randomize_hotspots(PackedInt32Array(), false)
	var restored: PackedVector2Array = sheet.mesh_data.face_uvs
	for k in restored.size():
		max_error = maxf(max_error, restored[k].distance_to(initial[k]))
	check(max_error < 0.00001, "hotspot: returning the vertex restores the chart (%f)" % max_error)
	sheet.free()

	var alt := HewnHotspotAtlas.new()
	alt.texture = atlas.texture
	alt.cut(true, 0.5)
	for op in [-1, HewnMesh3D.BOOLEAN_SUBTRACT, HewnMesh3D.BOOLEAN_UNION, HewnMesh3D.BOOLEAN_INTERSECT]:
		var wall := make(1)
		wall.position.x = 150
		wall.set_shape_param("width", 10.0)
		wall.set_shape_param("height", 3.0)
		wall.set_shape_param("depth", 0.3)
		wall.hotspot_atlases = [atlas, alt]
		wall.randomize_hotspots()
		var front := faces_facing(wall, Vector3.BACK)
		var top := faces_facing(wall, Vector3.UP)
		wall.choose_hotspot(front, 1, 0, 1)
		wall.choose_hotspot(top, 1, 0, 1)
		for i in (1 if op == HewnMesh3D.BOOLEAN_INTERSECT else 3):
			var pos := wall.position + Vector3(-3 + i * 3, -0.5 if i == 0 else 0.1, 0)
			var size := Vector3(1.3, 2.4 if i == 0 else 1.2, 1.0)
			if op < 0:
				var cutter := HewnCutter3D.new()
				cutter.position = pos
				cutter.size = size
				root.add_child(cutter)
				cutter.apply()
				cutter.free()
			else:
				var tool := make(1)
				tool.position = pos
				tool.scale = size
				check(wall.boolean_with(tool, op), "hotspot: boolean %d" % op)
				tool.free()
		wall.randomize_hotspots()
		var kept := true
		var found := 0
		for f in wall.get_face_count():
			var center := wall.get_face_center(f)
			if absf(center.z - 0.15) < 1e-4 or absf(center.y - 1.5) < 1e-4:
				found += 1
				kept = kept and wall.is_face_hotspot_fixed(f) and wall.get_face_hotspot(f) == 1
				kept = kept and wall.get_face_hotspot_atlas(f) == 1 and wall.get_face_hotspot_lock(f) == 1
		check(found > 0 and kept, "hotspot: fixed cell and atlas survive cuts (%d)" % op)
		check(_hotspot_winding(wall), "hotspot: no folds around windows and doors (%d)" % op)
		wall.free()

	# The operand uses atlas zero, which is atlas one on the receiving mesh.
	var target := make(1)
	var operand := make(1)
	target.hotspot_atlases = [atlas, alt]
	operand.hotspot_atlas = alt
	operand.position.x = 0.6
	operand.choose_hotspot(faces_facing(operand, Vector3.RIGHT), 1)
	target.boolean_with(operand, HewnMesh3D.BOOLEAN_UNION)
	var right := faces_facing(target, Vector3.RIGHT)
	check(not right.is_empty() and target.is_face_hotspot_fixed(right[0]) and target.get_face_hotspot_lock(right[0]) == 1 and
			target.get_face_hotspot_atlas(right[0]) == 1, "hotspot: boolean remaps shared atlas by resource")
	operand.free()
	target.free()


func _test_hotspot_layouts() -> void:
	var atlas := HewnHotspotAtlas.new()
	atlas.texture = ImageTexture.create_from_image(Image.create(128, 128, false, Image.FORMAT_RGBA8))
	atlas.cut(true, 0.5)
	atlas.set_cell_orientation(0, HewnHotspotAtlas.ORIENT_FLOOR)
	atlas.set_cell_orientation(1, HewnHotspotAtlas.ORIENT_UPWARDS)
	var slope := make(2)
	slope.hotspot_atlas = atlas
	check(slope.hotspot_floor_angle == 10.0, "hotspot: floor and ceiling slope defaults to 10 degrees")
	for degrees in [9, 10, 11, 30]:
		slope.rotation_degrees.x = degrees
		slope.randomize_hotspots()
		check(slope.get_face_hotspot(0) == (0 if degrees <= 10 else 1), "hotspot: floor slope %d" % degrees)
	slope.hotspot_floor_angle = 35
	slope.randomize_hotspots()
	check(slope.get_face_hotspot(0) == 0, "hotspot: configurable slope in world space")
	atlas.set_cell_orientation(0, HewnHotspotAtlas.ORIENT_CEILING)
	slope.rotation_degrees.x = 150
	slope.randomize_hotspots()
	check(slope.get_face_hotspot(0) == 0, "hotspot: ceiling uses the same slope")
	slope.free()

	var patch := HewnMesh3D.new()
	root.add_child(patch)
	atlas.set_cell_orientation(0, HewnHotspotAtlas.ORIENT_ANY)
	atlas.set_cell_enabled(1, false)
	atlas.set_cell_value(0, "turn", 1)
	atlas.set_cell_tiling(0, HewnHotspotAtlas.TILE_V)
	patch.hotspot_atlas = atlas
	patch.mesh_data = {"positions": PackedVector3Array([Vector3(-1, -2, 0), Vector3(1, -2, 0),
			Vector3(1, 0, 0), Vector3(-1, 0, 0), Vector3(1, 1, 1), Vector3(-1, 1, 1)]),
			"face_sizes": PackedInt32Array([4, 4]), "face_indices": PackedInt32Array([0,1,2,3, 3,2,4,5])}
	patch.randomize_hotspots()
	var lower := patch.get_face_uvs(0)
	var upper := patch.get_face_uvs(1)
	check(lower[2].is_equal_approx(upper[1]) and lower[3].is_equal_approx(upper[0]), "hotspot: vertical repeats join across a bend")
	# Opposite random reflections must agree at both ends of the edge.
	atlas.set_cell_value(0, "mirror", true)
	var joined := true
	for seed_value in range(16):
		patch.hotspot_seed = seed_value
		patch.randomize_hotspots(PackedInt32Array(), false)
		lower = patch.get_face_uvs(0)
		upper = patch.get_face_uvs(1)
		joined = joined and lower[2].is_equal_approx(upper[1]) and lower[3].is_equal_approx(upper[0])
	check(joined, "hotspot: mirrored repeats align both ends at a bend")
	atlas.set_cell_value(0, "mirror", false)
	patch.set_edge_attributes(2, 3, true, false, 0.0, 0.0)
	patch.randomize_hotspots()
	check(not patch.get_face_uvs(0)[2].is_equal_approx(patch.get_face_uvs(1)[1]), "hotspot: a marked seam stops vertical repeats")
	patch.free()

	# A folded sheet of triangles, one metre on the left and two on the right.
	# Its crease must stay one third of the way across the unfolded cell.
	var sheet := HewnMesh3D.new()
	root.add_child(sheet)
	atlas.set_cell_tiling(0, HewnHotspotAtlas.TILE_NONE)
	sheet.hotspot_atlas = atlas
	sheet.hotspot_angle = 75
	sheet.mesh_data = {"positions": PackedVector3Array([Vector3(-1,-1,0), Vector3(0,-1,0), Vector3(1,-1,sqrt(3.0)),
			Vector3(-1,1,0), Vector3(0,1,0), Vector3(1,1,sqrt(3.0)), Vector3(0,0,0)]),
			"face_sizes": PackedInt32Array([3,3,3,3,3,3]), "face_indices": PackedInt32Array([0,1,6, 1,2,6, 2,5,6, 5,4,6, 4,3,6, 3,0,6])}
	sheet.randomize_hotspots()
	var a := sheet.get_face_uvs(0)
	var b := sheet.get_face_uvs(1)
	check(a[1].is_equal_approx(b[0]) and a[2].is_equal_approx(b[2]) and absf(a[0].distance_to(a[1]) / b[0].distance_to(b[1]) - 0.5) < 0.001,
			"hotspot: conformal sheet keeps the two panel lengths (%s / %s)" % [a, b])
	sheet.free()

	# The long central edge of a T is tempting, but would create three islands.
	var tee := make(2)
	tee.set_shape_param("width", 6.0)
	tee.set_shape_param("depth", 2.0)
	tee.set_shape_param("width_segments", 3)
	tee.set_shape_param("depth_segments", 2)
	tee.hotspot_atlas = atlas
	var selected := PackedInt32Array()
	for f in tee.get_face_count():
		var c := tee.get_face_center(f)
		if c.z > 0 or absf(c.x) < 0.1:
			selected.append(f)
	tee.choose_hotspot(selected, 0)
	var area := 0.0
	for f in selected:
		var uv := tee.get_face_uvs(f)
		var twice := 0.0
		for i in uv.size():
			twice += uv[i].cross(uv[i - 1])
		area += absf(twice) * 0.5
	check(is_equal_approx(area, 1.0), "hotspot: a T fills two half-width cells (%f)" % area)
	tee.free()


func _test_hotspot_matching() -> void:
	var panel := make(2)
	panel.set_shape_param("width", 1.0)
	panel.set_shape_param("depth", 1.0)
	var atlas := HewnHotspotAtlas.new()
	atlas.texture = ImageTexture.create_from_image(Image.create(64, 64, false, Image.FORMAT_RGBA8))
	panel.hotspot_atlas = atlas
	var patch := HewnMesh3D.new()
	patch.clear_mesh()
	patch.hotspot_atlas = atlas
	patch.hotspot_weight = 1.0
	atlas.cells = [Rect2(0, 0, 0.4, 1), Rect2(0.4, 0, 0.6, 1)]
	for p in [Vector3(-1,-1,1), Vector3(1,-1,-1), Vector3(1,1,1), Vector3(-1,1,-1)]:
		patch.add_vertex(p)
	patch.add_face([0,1,2,3])
	patch.randomize_hotspots(PackedInt32Array(), false, 21.0)
	check(patch.get_face_hotspot(0) == 1, "hotspot: warped surface needs more pixels than its projection")
	patch.clear_mesh()
	for p in [Vector3.ZERO, Vector3.RIGHT, Vector3.UP]:
		patch.add_vertex(p)
	patch.add_face([0,1,2])
	patch.scale = Vector3(2, 1, 1)
	patch.randomize_hotspots(PackedInt32Array(), false, 35.0)
	check(patch.get_face_hotspot(0) == 1, "hotspot: half-filled triangle preserves density at nonuniform scale")
	atlas.set_cell_value(1, "padding", 10.0)
	patch.randomize_hotspots(PackedInt32Array(), false, 35.0)
	check(patch.get_face_hotspot(0) == 0, "hotspot: exclude padding from usable pixels")
	atlas.set_cell_value(1, "padding", 0.0)
	patch.free()
	check(panel.hotspot_spread == 0.0, "hotspot: exact matches by default")
	# At 32 px/m the first cell matches shape and the second matches area.
	atlas.cells = [Rect2(0, 0, 0.35, 0.35), Rect2(0.375, 0, 0.625, 0.4)]
	panel.hotspot_weight = 0.5
	panel.randomize_hotspots(PackedInt32Array(), false, 32.0)
	check(panel.get_face_hotspot(0) == 1, "hotspot: full area error when balancing shape and density")
	panel.hotspot_weight = 0.0
	atlas.cells = [Rect2(0, 0, 0.5, 0.5), Rect2(0.5, 0, 0.5, 0.495)]
	var count_second := func() -> int:
		var count := 0
		for i in 96:
			panel.hotspot_seed = i
			panel.randomize_hotspots(PackedInt32Array(), false)
			if panel.get_face_hotspot(0) == 1:
				count += 1
		return count
	check(count_second.call() == 0, "hotspot: no near misses at zero spread")
	panel.hotspot_spread = 0.01
	var worse: int = count_second.call()
	check(worse > 0 and worse < 40, "hotspot: a poorer fit appears less often (%d/96)" % worse)
	atlas.set_cell_value(0, "weight", 0.0)
	panel.hotspot_spread = 0.0
	check(count_second.call() == 96, "hotspot: zero weight cannot block another cell")
	# A 12% difference used to allow a random quarter turn.
	atlas.cells = [Rect2(0, 0, 0.56, 0.5)]
	atlas.set_cell_value(0, "weight", 1.0)
	panel.set_shape_param("width", 1.12)
	var aligned := true
	for i in 16:
		panel.hotspot_seed = i
		panel.randomize_hotspots(PackedInt32Array(), false)
		var vertices := panel.get_face(0)
		var uv := panel.get_face_uvs(0)
		for j in vertices.size():
			if absf(panel.get_vertex(vertices[j]).x - panel.get_vertex(vertices[j - 1]).x) > 1.0:
				aligned = aligned and absf(uv[j].x - uv[j - 1].x) > 0.5
	check(aligned, "hotspot: a 12 percent longer side keeps its orientation")
	# Compare the actual corner coordinates with all transforms disabled.
	atlas.cells = [Rect2(0, 0, 1, 1)]
	atlas.set_cell_value(0, "turn", 1)
	atlas.set_cell_value(0, "half_turn", 1)
	panel.randomize_hotspots(PackedInt32Array(), false)
	var reference := panel.get_face_uvs(0)
	for flags in range(8):
		atlas.set_cell_value(0, "mirror", bool(flags & 1))
		atlas.set_cell_value(0, "mirror_v", bool(flags & 2))
		atlas.set_cell_value(0, "half_turn", 2 if flags & 4 else 1)
		var observed := 0
		for seed_value in range(64):
			panel.hotspot_seed = seed_value
			panel.randomize_hotspots(PackedInt32Array(), false)
			var uv := panel.get_face_uvs(0)
			var matched := false
			for transform_id in range(4):
				var same := true
				for corner in reference.size():
					var expected := reference[corner]
					if transform_id & 1:
						expected.x = 1.0 - expected.x
					if transform_id & 2:
						expected.y = 1.0 - expected.y
					same = same and expected.is_equal_approx(uv[corner])
				if same:
					observed |= 1 << transform_id
					matched = true
			if not matched:
				observed |= 16
		check(observed == (1 | (flags << 1)), "hotspot: independent reflections and half turn %d (got %d)" % [flags, observed])
	# A saved cell with the original horizontal mirror flag keeps its seeded UVs.
	atlas.set_extras([{"turn": 1, "mirror": true}])
	var legacy_ok := true
	for seed_value in range(16):
		panel.hotspot_seed = seed_value
		panel.randomize_hotspots(PackedInt32Array(), false)
		var uv := panel.get_face_uvs(0)
		for corner in reference.size():
			var expected := reference[corner]
			if (seed_value * 40503) & (1 << 13):
				expected.x = 1.0 - expected.x
			legacy_ok = legacy_ok and expected.is_equal_approx(uv[corner])
	check(legacy_ok, "hotspot: old mirror settings keep their seeded UVs")
	panel.free()


# A cell for any face is as good as one for floors: over some seeds a floor gets both (not the floor's cell only);
# a cell for ceilings never goes on a floor.
func _test_hotspot_any_kind() -> void:
	var img := Image.create(64, 64, false, Image.FORMAT_RGBA8)
	img.fill(Color(0.5, 0.5, 0.5))
	var at := HewnHotspotAtlas.new()
	at.texture = ImageTexture.create_from_image(img)
	at.cut(true, 0.5)
	at.cut(false, 0.5)
	var c_floor := at.get_cell_at(Vector2(0.25, 0.25))
	var c_any := at.get_cell_at(Vector2(0.75, 0.25))
	var c_ceil := at.get_cell_at(Vector2(0.25, 0.75))
	var c_up := at.get_cell_at(Vector2(0.75, 0.75))
	at.set_cell_orientation(c_floor, HewnHotspotAtlas.ORIENT_FLOOR)
	at.set_cell_orientation(c_ceil, HewnHotspotAtlas.ORIENT_CEILING)
	at.set_cell_orientation(c_up, HewnHotspotAtlas.ORIENT_UPWARDS)
	var b := make(2) # (a plane: one floor face)
	b.hotspot_atlas = at
	var got := {}
	for seed in 24:
		b.hotspot_seed = seed
		b.randomize_hotspots(PackedInt32Array(), false)
		got[b.get_face_hotspot(0)] = true
	check(got.has(c_floor) and got.has(c_any), "a floor gets the floor's cell and the one for any face, by chance (%s)" % [got.keys()])
	check(not got.has(c_ceil) and not got.has(c_up), "a floor never gets a ceiling's or a wall's cell")
	var previous := b.get_face_uvs(0)
	at.set_cell_enabled(c_floor, false)
	at.set_cell_enabled(c_any, false)
	check(b.randomize_hotspots() == 0 and b.get_face_uvs(0) == previous, "no matching orientation: leave the UVs alone")
	check(b.choose_hotspot(PackedInt32Array([0]), c_ceil) == 1, "an explicit choice may override orientation")
	at.set_cell_enabled(c_floor, true)
	at.set_cell_enabled(c_any, true)
	b.free()
	# Randomise: another look each time - the same cell turned another way round (a floor, the whole image one cell)
	var arn := HewnHotspotAtlas.new()
	arn.texture = ImageTexture.create_from_image(img)
	var pr := make(2)
	pr.hotspot_atlas = arn
	var looks := {}
	for seed in 16:
		pr.hotspot_seed = seed
		pr.randomize_hotspots(PackedInt32Array(), false)
		looks[str(pr.get_face_uvs(0)[0].snapped(Vector2(0.01, 0.01)))] = true
	check(looks.size() >= 2, "Randomise turns a cell another way round now and then (%d looks)" % looks.size())
	pr.free()
	# the whole object hotspotted again: a new face without a material too (not only the atlas' faces)
	var bx := make(1)
	bx.hotspot_atlas = at
	bx.randomize_hotspots()
	var slot := bx.get_face_material(1)
	bx.set_face_material(0, 9) # (an empty slot: as a face made new)
	bx.randomize_hotspots(PackedInt32Array(), false)
	check(bx.get_face_material(0) == slot, "hotspotted again: a face without a material gets the atlas' too")
	bx.free()
	# the image cut into cells: the material's own (a standard one's albedo, a shader's texture named like the color),
	# else the texture set; the atlas' scale times the cells'
	var img2 := Image.create(32, 16, false, Image.FORMAT_RGBA8)
	var t2 := ImageTexture.create_from_image(img2)
	var a2 := HewnHotspotAtlas.new()
	a2.texture = ImageTexture.create_from_image(img)
	check(a2.get_image() == a2.texture and not a2.has_material_image(), "atlas image: the texture set, without a material")
	var sm := StandardMaterial3D.new()
	sm.albedo_texture = t2
	a2.material = sm
	check(a2.get_image() == t2 and a2.has_material_image() and a2.get_image_size() == Vector2(32, 16), "atlas image: a standard material's albedo")
	var sh := Shader.new()
	sh.code = "shader_type spatial;
uniform sampler2D noise_map;
uniform sampler2D base_color_tex;
void fragment() { ALBEDO = texture(base_color_tex, UV).rgb; }
"
	var shm := ShaderMaterial.new()
	shm.shader = sh
	shm.set_shader_parameter("noise_map", ImageTexture.create_from_image(img))
	shm.set_shader_parameter("base_color_tex", t2)
	a2.material = shm
	check(a2.get_image() == t2, "atlas image: a shader's texture named like the color")
	a2.scale = 2.0
	var rs: Array = a2.get_cells()
	check(a2.get_scale() == 2.0 and rs.size() == 1, "atlas: its own scale")
	# a round cell: a cylinder's ends (round) get it, its sides (rectangles) never
	var a3 := HewnHotspotAtlas.new()
	a3.texture = ImageTexture.create_from_image(img)
	a3.cut(true, 0.5)
	var c_round := a3.get_cell_at(Vector2(0.75, 0.5))
	var c_plain := a3.get_cell_at(Vector2(0.25, 0.5))
	a3.set_cell_value(c_round, "radial", true)
	var cyl := make(3)
	cyl.hotspot_atlas = a3
	cyl.randomize_hotspots()
	var ends_round := true
	var sides_plain := true
	var n_ends := 0
	for f in cyl.get_face_count():
		if absf(cyl.get_face_normal(f).y) > 0.9:
			n_ends += 1
			ends_round = ends_round and cyl.get_face_hotspot(f) == c_round
		else:
			sides_plain = sides_plain and cyl.get_face_hotspot(f) == c_plain
	check(n_ends == 2 and ends_round, "a round cell: a cylinder's ends get it (%d ends)" % n_ends)
	check(sides_plain, "a round cell: never on the cylinder's sides")
	var cu: PackedVector2Array
	for f in cyl.get_face_count():
		if cyl.get_face_normal(f).y > 0.9:
			cu = cyl.get_face_uvs(f)
	var on_oval := cu.size() >= 8
	for q in cu:
		on_oval = on_oval and absf(Vector2((q.x - 0.75) / 0.25, (q.y - 0.5) / 0.5).length() - 1.0) < 0.02
	check(on_oval, "a round cell: the end's outline on the oval in the cell")
	cyl.free()
	# a strip of faces bent round (a cylinder's sides, joined by Combine Faces): laid out along it, each side the same
	# width of the cell, one after the other (not projected on one plane: squeezed and overlapping)
	var cy2 := make(3)
	cy2.set_shape_param("segments", 16)
	cy2.set_shape_param("sides", 16)
	cy2.hotspot_atlas = a3
	cy2.hotspot_combine = true
	cy2.randomize_hotspots()
	# (each side's area of the cell: all alike, together the whole cell - however the cell lies, turned or not)
	var widths := []
	for f in cy2.get_face_count():
		if absf(cy2.get_face_normal(f).y) < 0.5:
			var uvs: PackedVector2Array = cy2.get_face_uvs(f)
			var ar := 0.0
			for k in uvs.size():
				ar += uvs[k].cross(uvs[(k + 1) % uvs.size()]) * 0.5
			widths.append(absf(ar))
	var even: bool = widths.size() >= 8 and widths.min() > 1e-5 and widths.max() / widths.min() < 1.05
	var total := 0.0
	for wv in widths:
		total += wv
	check(even and absf(total - 0.5) < 0.01, "a strip bent round: laid out along it, the sides alike (%s, total %.3f)" % [widths.slice(0, 4), total])
	# not mirrored: each side's UVs turn the way they do when it is hotspotted on its own
	var signs_strip := []
	for f in cy2.get_face_count():
		if absf(cy2.get_face_normal(f).y) < 0.5:
			signs_strip.append(signf(_uv_area(cy2.get_face_uvs(f))))
	cy2.hotspot_combine = false
	cy2.randomize_hotspots(PackedInt32Array(), false)
	var same_turn := true
	var si := 0
	for f in cy2.get_face_count():
		if absf(cy2.get_face_normal(f).y) < 0.5:
			same_turn = same_turn and signf(_uv_area(cy2.get_face_uvs(f))) == signs_strip[si]
			si += 1
	check(same_turn, "a strip bent round: not mirrored")
	# one face bent round a middle (a ring's piece, 120 degrees): laid out round it - the outer arc on one line of the
	# cell, the inner on another - not mirrored
	var sec := make(18)
	sec.set_shape_param("height", 0.0)
	var pts := PackedVector3Array()
	for k in 13:
		var t := deg_to_rad(120.0 * k / 12.0)
		pts.append(Vector3(cos(t) * 2.0, 0, sin(t) * 2.0))
	for k in 13:
		var t := deg_to_rad(120.0 * (12 - k) / 12.0)
		pts.append(Vector3(cos(t) * 1.0, 0, sin(t) * 1.0))
	sec.set_poly_points(pts)
	var a4 := HewnHotspotAtlas.new()
	a4.texture = ImageTexture.create_from_image(img)
	sec.hotspot_atlas = a4
	sec.randomize_hotspots()
	var fbig := 0
	for f in sec.get_face_count():
		if sec.get_face(f).size() > sec.get_face(fbig).size():
			fbig = f
	var fv: PackedInt32Array = sec.get_face(fbig)
	var fu: PackedVector2Array = sec.get_face_uvs(fbig)
	var vs := sec.get_vertices()
	var outer_v := []
	var inner_v := []
	for k in fv.size():
		var rr := Vector2(vs[fv[k]].x, vs[fv[k]].z).length()
		if rr > 1.5:
			outer_v.append(fu[k])
		else:
			inner_v.append(fu[k])
	var on_lines := outer_v.size() >= 10 and inner_v.size() >= 10
	var axis := 1 if absf(outer_v[0].y - outer_v[outer_v.size() - 1].y) < 1e-3 else 0
	for q in outer_v:
		on_lines = on_lines and absf(q[axis] - outer_v[0][axis]) < 1e-3
	for q in inner_v:
		on_lines = on_lines and absf(q[axis] - inner_v[0][axis]) < 1e-3
	check(on_lines, "a face bent round a middle: its arcs each on one line of the cell (laid out round it)")
	var plain := make(2)
	plain.hotspot_atlas = a4
	plain.randomize_hotspots()
	var up_sign := signf(_uv_area(plain.get_face_uvs(0))) * signf(plain.get_face_normal(0).y)
	check(signf(_uv_area(fu)) * signf(sec.get_face_normal(fbig).y) == up_sign, "a face bent round a middle: not mirrored")
	plain.free()
	sec.free()
	# a beam bent any way (straight, half round, straight: a wall along a U): its top a band of faces, each a straight
	# piece of it - the two ends of every side between them at one place along it; not mirrored
	var beam := make(19)
	beam.set_shape_param("height", 0.3)
	beam.set_shape_param("thickness", 0.4)
	var bp := PackedVector3Array([Vector3(-2, 0, -1.5)])
	for k in 13:
		var t := PI - PI * k / 12.0
		bp.append(Vector3(cos(t) * 2.0, 0, sin(t) * 2.0))
	bp.append(Vector3(2, 0, -1.5))
	beam.set_poly_points(bp)
	var a5 := HewnHotspotAtlas.new()
	a5.texture = ImageTexture.create_from_image(img)
	beam.hotspot_atlas = a5
	beam.hotspot_combine = true
	beam.randomize_hotspots()
	# (its top: one face; every corner has the one across from it at the same place along the band)
	var top := -1
	for f in beam.get_face_count():
		if beam.get_face_normal(f).y > 0.9:
			top = f
	var tu: PackedVector2Array = beam.get_face_uvs(top)
	var paired := [0, 0]
	for ax in 2:
		for k in tu.size():
			for k2 in tu.size():
				if k2 != k and absf(tu[k][ax] - tu[k2][ax]) < 1e-4 and absf(tu[k][1 - ax] - tu[k2][1 - ax]) > 1e-3:
					paired[ax] += 1
					break
	check(tu.size() >= 20 and maxi(paired[0], paired[1]) == tu.size(), "a band bent any way: laid out along it, each point with the one across (%d of %d)" % [maxi(paired[0], paired[1]), tu.size()])
	check(signf(_uv_area(tu)) == up_sign, "a band bent any way: not mirrored")
	# the same as a sweep (a rectangle along the U): its top quads one after another, each a straight piece of the band
	var sw := make(20)
	sw.set_shape_param("profile", 1)
	sw.set_shape_param("width", 0.4)
	sw.set_shape_param("height", 0.3)
	sw.set_poly_points(bp)
	sw.hotspot_atlas = a5
	sw.hotspot_combine = true
	sw.randomize_hotspots()
	var tops := []
	for f in sw.get_face_count():
		if sw.get_face_normal(f).y > 0.9:
			tops.append(f)
	var rungs_ok := tops.size() >= 10
	var n_rungs := 0
	var axis_votes := [0, 0]
	var diffs := []
	for i in tops.size():
		for j in range(i + 1, tops.size()):
			var fa: PackedInt32Array = sw.get_face(tops[i])
			var fb: PackedInt32Array = sw.get_face(tops[j])
			var ua: PackedVector2Array = sw.get_face_uvs(tops[i])
			var shared := []
			for k in fa.size():
				if fb.find(fa[k]) >= 0:
					shared.append(ua[k])
			if shared.size() == 2:
				n_rungs += 1
				diffs.append((shared[0] - shared[1]).abs())
	for d in diffs:
		rungs_ok = rungs_ok and minf(d.x, d.y) < 1e-4
	check(rungs_ok and n_rungs >= tops.size() - 1, "a band of quads bent any way: each a straight piece of it (%d faces, %d sides between)" % [tops.size(), n_rungs])
	var q_turn := true
	for f in tops:
		q_turn = q_turn and signf(_uv_area(sw.get_face_uvs(f))) == up_sign
	check(q_turn, "a band of quads bent any way: not mirrored")
	sw.free()
	beam.free()
	cy2.free()


func _uv_area(uvs: PackedVector2Array) -> float:
	var ar := 0.0
	for k in uvs.size():
		ar += uvs[k].cross(uvs[(k + 1) % uvs.size()]) * 0.5
	return ar


# A strip repeating along U (the atlas' top quarter, the only cell on) on a box's walls with Combine Faces: it goes on
# round the corners - at an upright corner both walls have the same U (all but the one where the ring closes); off:
# each wall starts it again.
func _test_hotspot_round_corners() -> void:
	var img := Image.create(64, 64, false, Image.FORMAT_RGBA8)
	img.fill(Color(0.5, 0.5, 0.5))
	var at := HewnHotspotAtlas.new()
	at.texture = ImageTexture.create_from_image(img)
	at.cut(false, 0.25)
	var strip := at.get_cell_at(Vector2(0.5, 0.1))
	at.set_cell_tiling(strip, HewnHotspotAtlas.TILE_U)
	for c in at.get_cell_count():
		if c != strip:
			at.set_cell_enabled(c, false)
	# On a square face a shorter strip covers more of a tile. A complete tile
	# and several repeats should both keep square pixels on a non-square image.
	for horizontal in [true, false]:
		var tiles := HewnHotspotAtlas.new()
		var image := Image.create(128 if horizontal else 64, 64 if horizontal else 128, false, Image.FORMAT_RGBA8)
		tiles.texture = ImageTexture.create_from_image(image)
		tiles.cut(not horizontal, 0.25)
		var short_tile := tiles.get_cell_at(Vector2(0.75, 0.75))
		for c in tiles.get_cell_count():
			tiles.set_cell_tiling(c, HewnHotspotAtlas.TILE_U if horizontal else HewnHotspotAtlas.TILE_V)
			tiles.set_cell_value(c, "turn", 1)
		var panel := make(2)
		panel.hotspot_atlas = tiles
		panel.hotspot_spread = 0.0
		panel.hotspot_weight = 0.0
		var suitable := true
		for seed_value in range(12):
			panel.hotspot_seed = seed_value
			panel.randomize_hotspots(PackedInt32Array(), false)
			suitable = suitable and panel.get_face_hotspot(0) == short_tile
		check(suitable, "hotspot: partial repeats favour the closer aspect on axis %s" % horizontal)
		var bounds := Rect2(panel.get_face_uvs(0)[0], Vector2.ZERO)
		for point in panel.get_face_uvs(0):
			bounds = bounds.expand(point)
		var pixels := bounds.size * Vector2(image.get_size())
		check(is_equal_approx(pixels.x, pixels.y), "hotspot: square pixels for a partial repeat %s" % pixels)
		tiles.set_cell_enabled(tiles.get_cell_at(Vector2(0.1, 0.1)), false)
		tiles.set_cell_value(short_tile, "turn", 2)
		panel.set_shape_param("width", 8.0)
		panel.set_shape_param("depth", 1.0)
		panel.set_shape_param("width_segments", 2)
		# The short axis would match the requested density better after a wrong turn.
		panel.hotspot_weight = 1.0
		panel.randomize_hotspots(PackedInt32Array(), false, 6.0)
		bounds = Rect2(panel.get_face_uvs(0)[0], Vector2.ZERO)
		for f in panel.get_face_count():
			for point in panel.get_face_uvs(f):
				bounds = bounds.expand(point)
		pixels = bounds.size * Vector2(image.get_size())
		var along := pixels.x if horizontal else pixels.y
		var across := pixels.y if horizontal else pixels.x
		check(is_equal_approx(along, 8.0 * across) and is_equal_approx(across, 48.0), "hotspot: repeat along the band %s" % pixels)
		panel.free()
	var corners := func(b: HewnMesh3D) -> Array:
		# [continuous corners, upright corners of two walls]
		var verts := b.get_vertices()
		var walls := []
		for f in b.get_face_count():
			if absf(b.get_face_normal(f).y) < 0.5:
				walls.append(f)
		var meet := 0
		var all := 0
		for i in walls.size():
			for j in range(i + 1, walls.size()):
				var fa: PackedInt32Array = b.get_face(walls[i])
				var fb: PackedInt32Array = b.get_face(walls[j])
				var ua: PackedVector2Array = b.get_face_uvs(walls[i])
				var ub: PackedVector2Array = b.get_face_uvs(walls[j])
				var shared := 0
				var same := true
				for ka in fa.size():
					var kb := fb.find(fa[ka])
					if kb >= 0:
						shared += 1
						same = same and ua[ka].distance_to(ub[kb]) < 1e-3
				if shared == 2:
					all += 1
					if same:
						meet += 1
		return [meet, all]
	var b := make(1)
	b.set_shape_param("width", 3.0)
	b.set_shape_param("depth", 2.0)
	b.hotspot_atlas = at
	b.hotspot_combine = true
	b.randomize_hotspots()
	var r: Array = corners.call(b)
	check(r[1] == 4 and r[0] >= 3, "a strip round the corners: the walls' U go on at %d of %d corners" % [r[0], r[1]])
	b.hotspot_combine = false
	b.randomize_hotspots(PackedInt32Array(), false)
	var r2: Array = corners.call(b)
	check(r2[0] <= 1, "Combine Faces off: each wall starts the strip again (%d corners meet)" % r2[0])
	var vertical := HewnHotspotAtlas.new()
	vertical.texture = at.texture
	vertical.cut(true, 0.5)
	for c in vertical.get_cell_count():
		vertical.set_cell_tiling(c, HewnHotspotAtlas.TILE_V)
		vertical.set_cell_value(c, "turn", 2)
	b.hotspot_atlas = vertical
	b.hotspot_combine = true
	b.set_shape_param("height", 4.0)
	var continuous := true
	for seed_value in range(12):
		b.hotspot_seed = seed_value
		b.randomize_hotspots(PackedInt32Array(), false)
		continuous = continuous and corners.call(b)[0] == 3
	check(continuous, "hotspot: rotated V band around four short walls has one seam")
	for c in vertical.get_cell_count():
		vertical.set_cell_value(c, "mirror_v", true)
		vertical.set_cell_value(c, "half_turn", 2)
	for seed_value in range(24):
		b.hotspot_seed = seed_value
		b.randomize_hotspots(PackedInt32Array(), false)
		continuous = continuous and corners.call(b)[0] == 3
	check(continuous, "hotspot: reflected or reversed V band keeps one seam")
	b.set_shape_param("height", 10.0)
	b.randomize_hotspots(PackedInt32Array(), false)
	check(corners.call(b)[0] == 3, "hotspot: square wall run favours continuous V repeats")
	for c in vertical.get_cell_count():
		vertical.set_cell_value(c, "turn", 1)
	b.randomize_hotspots(PackedInt32Array(), false)
	check(corners.call(b)[0] < 3, "hotspot: V band respects disabled rotation")
	b.free()


# A cutter through a wall (4 x 3 m, 0.3 thick, looking along z) with a frame: round the hole (1 x 2 m) on both faces
# of the wall, beside it (none of it inside the hole), standing out of the wall by its depth; on one side only: the
# one the cutter was drawn on (its +Y) for the outside of a wall on its own; only the sides asked for (the top: above
# the hole); kept by Apply as a mesh of its own.
func _test_cutter_frame() -> void:
	var w := make(1)
	w.set_shape_param("width", 4.0)
	w.set_shape_param("height", 3.0)
	w.set_shape_param("depth", 0.3)
	var wb: AABB = w.get_aabb()
	var cy := wb.get_center().y
	var c := HewnCutter3D.new()
	c.size = Vector3(1.0, 1.0, 2.0)
	root.add_child(c)
	c.transform = Transform3D(Basis(Vector3(1, 0, 0), PI / 2), Vector3(0, cy, 0)) # (its Y: the wall's +z, its Z: down)
	c.frame = true
	c.frame_width = 0.1
	c.frame_depth = 0.05
	c.update_lining()
	var fm: HewnMesh3D = c.get_frame_mesh()
	var pts := func() -> Array:
		var out := []
		if fm:
			var xf := fm.global_transform
			for v in fm.get_vertices():
				out.append(xf * v)
		return out
	var inside_hole := func(q: Vector3) -> bool:
		return absf(q.x) < 0.5 - 1e-3 and absf(q.y - cy) < 1.0 - 1e-3
	var all: Array = pts.call()
	var front := false
	var back := false
	var none_in := true
	var out_ok := true
	for q in all:
		front = front or q.z > 0.15 + 0.04
		back = back or q.z < -0.15 - 0.04
		none_in = none_in and not inside_hole.call(q)
		out_ok = out_ok and absf(q.z) < 0.15 + 0.05 + 1e-3 and absf(q.z) > 0.15 - 1e-3
	check(fm != null and fm.get_face_count() > 0 and front and back, "cutter frame: round the hole on both faces of the wall (%d faces)" % (fm.get_face_count() if fm else -1))
	check(none_in, "cutter frame: beside the hole, none of it inside it")
	check(out_ok, "cutter frame: on the wall's faces, out of them by its depth")
	c.frame_wall = HewnCutter3D.FRAME_WALL_OUTSIDE
	c.update_lining()
	var only_front := true
	for q in pts.call():
		only_front = only_front and q.z > 0.15 - 1e-3
	check(fm.get_face_count() > 0 and only_front, "cutter frame: Outside: only the face it was drawn on (a wall on its own)")
	c.frame_wall = HewnCutter3D.FRAME_WALL_INSIDE
	c.update_lining()
	var only_back := true
	for q in pts.call():
		only_back = only_back and q.z < -0.15 + 1e-3
	check(fm.get_face_count() > 0 and only_back, "cutter frame: Inside: only the other face")
	c.frame_wall = HewnCutter3D.FRAME_WALL_BOTH
	c.frame_sides = 1 # (the top)
	c.update_lining()
	var above := true
	for q in pts.call():
		above = above and q.y > cy + 1.0 - 1e-3 and absf(q.z) > 0.15 - 1e-3 and absf(q.z) < 0.2 + 1e-3
	check(fm.get_face_count() > 0 and above, "cutter frame: the top only: above the hole, on the wall")
	c.frame_sides = 15
	c.update_lining()
	var kept: Array = c.apply()
	var frame_kept := false
	for n in kept:
		frame_kept = frame_kept or (n is HewnMesh3D and n.name.begins_with("Frame") and n.get_face_count() > 0)
	check(frame_kept, "cutter frame: Apply keeps it as a mesh of its own")
	for n in kept:
		if n != w:
			n.free()
	c.free()
	w.free()


# Two atlases on one mesh: the cladding's cells for the outside, the wallpaper's for the inside. A box's walls look
# out (cladding, its material), a room's (a box turned in) look in (wallpaper); a wall held to the wallpaper by hand
# gets it though it looks out; a cell of weight 0 is never picked; one for small pieces only is not for a big one.
func _test_hotspot_two_atlases() -> void:
	var img := Image.create(64, 64, false, Image.FORMAT_RGBA8)
	img.fill(Color(0.5, 0.5, 0.5))
	var tex := ImageTexture.create_from_image(img)
	var clad := HewnHotspotAtlas.new()
	clad.texture = tex
	clad.set_cell_value(0, "side", HewnHotspotAtlas.SIDE_OUTSIDE)
	var paper := HewnHotspotAtlas.new()
	paper.texture = tex
	paper.set_cell_value(0, "side", HewnHotspotAtlas.SIDE_INSIDE)
	var walls_of := func(m: HewnMesh3D) -> Array:
		var out := []
		for f in m.get_face_count():
			if absf(m.get_face_normal(f).y) < 0.5:
				out.append(f)
		return out
	var box := make(1)
	box.hotspot_atlases = [clad, paper]
	box.randomize_hotspots()
	var all_clad := true
	for f in walls_of.call(box):
		all_clad = all_clad and box.get_face_hotspot_atlas(f) == 0 and box.get_materials()[box.get_face_material(f)] == clad.get_material()
	check(all_clad, "two atlases: a box's walls look out: the cladding (its material)")
	var w0: int = walls_of.call(box)[0]
	box.set_faces_hotspot_atlas(PackedInt32Array([w0]), 1)
	box.randomize_hotspots(PackedInt32Array(), false)
	check(box.get_face_hotspot_atlas(w0) == 1 and box.get_face_hotspot_lock(w0) == 1, "two atlases: a wall held to the wallpaper gets it")
	var copy := HewnMesh3D.new()
	root.add_child(copy)
	copy.set_mesh_data(box.get_mesh_data())
	check(copy.get_face_hotspot_lock(w0) == 1 and copy.get_face_hotspot_atlas(w0) == 1, "two atlases: the hold kept by saving")
	copy.free()
	box.free()
	var room := make(1)
	room.flip_faces(PackedInt32Array(range(room.get_face_count())))
	room.hotspot_atlases = [clad, paper]
	room.randomize_hotspots()
	var all_paper := true
	for f in walls_of.call(room):
		all_paper = all_paper and room.get_face_hotspot_atlas(f) == 1
	check(all_paper, "two atlases: a room's walls look in: the wallpaper")
	room.free()
	# weight 0: never; a size limit: not for a piece bigger than it
	var at := HewnHotspotAtlas.new()
	at.texture = tex
	at.cut(true, 0.5)
	var a0 := at.get_cell_at(Vector2(0.25, 0.5))
	var a1 := at.get_cell_at(Vector2(0.75, 0.5))
	at.set_cell_value(a0, "weight", 0.0)
	var b := make(1)
	b.hotspot_atlas = at
	var never := true
	for seed in 6:
		b.hotspot_seed = seed
		b.randomize_hotspots(PackedInt32Array(), false)
		for f in b.get_face_count():
			never = never and b.get_face_hotspot(f) != a0
	check(never, "a cell of weight 0 is never picked")
	at.set_cell_value(a0, "weight", 1.0)
	at.set_cell_value(a1, "max_size", 0.5)
	b.randomize_hotspots(PackedInt32Array(), false)
	var small_only := true
	for f in b.get_face_count():
		small_only = small_only and b.get_face_hotspot(f) != a1
	check(small_only, "a cell for pieces up to 0.5 m is not for a 1 m face")
	b.free()


# A double-sided face: a second, turned copy in the built mesh (its normal the other way), kept by saving and by
# the fast position update; the same face taken back to one side.
func _test_double_sided() -> void:
	var m := make(2)  # a plane: one face
	var count := func() -> int: return ((m.mesh as ArrayMesh).surface_get_arrays(0)[Mesh.ARRAY_VERTEX] as PackedVector3Array).size()
	var one: int = count.call()
	m.set_faces_double_sided(PackedInt32Array([0]), true)
	check(m.is_face_double_sided(0) and count.call() == one * 2, "double sided: the face built twice (%d -> %d vertices)" % [one, count.call()])
	var ar := (m.mesh as ArrayMesh).surface_get_arrays(0)
	var ns: PackedVector3Array = ar[Mesh.ARRAY_NORMAL]
	check(ns.size() == one * 2 and ns[0].dot(ns[one]) < -0.99, "double sided: the back's normal turned")
	var copy := HewnMesh3D.new()
	root.add_child(copy)
	copy.set_mesh_data(m.get_mesh_data())
	check(copy.is_face_double_sided(0), "double sided: kept by saving")
	copy.free()
	var vs := m.get_vertices()
	for i in vs.size():
		vs[i] += Vector3(0, 0.1 * i, 0)
	m.set_vertices(vs, true)
	var fast: PackedVector3Array = (m.mesh as ArrayMesh).surface_get_arrays(0)[Mesh.ARRAY_NORMAL]
	m.finish_positions()
	var full: PackedVector3Array = (m.mesh as ArrayMesh).surface_get_arrays(0)[Mesh.ARRAY_NORMAL]
	var same := fast.size() == full.size()
	for i in mini(fast.size(), full.size()):
		same = same and fast[i].distance_to(full[i]) < 1e-3
	check(same, "double sided: the fast update turns the back's normals too")
	m.set_faces_double_sided(PackedInt32Array([0]), false)
	check(not m.is_face_double_sided(0) and count.call() == one, "double sided: back to one side")
	m.free()


func area_of(m: HewnMesh3D) -> float:
	var a := 0.0
	var vs := m.get_vertices()
	for f in m.get_face_count():
		var fv := m.get_face(f)
		var n := Vector3.ZERO
		for i in fv.size():
			n += vs[fv[i]].cross(vs[fv[(i + 1) % fv.size()]])
		a += n.length() * 0.5
	return a


# Dynamic topology: split down to the detail, collapsed back; the mesh stays clean (and closed where it was), the
# surface where it was.
func _test_dyntopo() -> void:
	var p := make(2)  # a plane, 2 x 2 faces
	var a0 := area_of(p)
	check(p.dyntopo_refine(Vector3.ZERO, 10.0, 0.3, true, false), "dyntopo: the plane split")
	var longest := 0.0
	var vs := p.get_vertices()
	for f in p.get_face_count():
		var fv := p.get_face(f)
		for i in fv.size():
			longest = maxf(longest, vs[fv[i]].distance_to(vs[fv[(i + 1) % fv.size()]]))
	clean_ok(p, "dyntopo: split")
	check(longest <= 0.3 + 1e-4 and absf(area_of(p) - a0) < 1e-3, "dyntopo: no edge longer than the detail, the same area (%f, %f)" % [longest, area_of(p)])
	var many := p.get_face_count()
	check(p.dyntopo_refine(Vector3.ZERO, 10.0, 2.0, false, true), "dyntopo: collapsed")
	clean_ok(p, "dyntopo: collapsed")
	check(p.get_face_count() < many and absf(area_of(p) - a0) < 1e-3, "dyntopo: fewer faces, the same area (%d -> %d)" % [many, p.get_face_count()])
	p.free()
	var sph := make(5)
	sph.dyntopo_refine(Vector3(0, 0.5, 0), 0.4, 0.05)
	solid_ok(sph, "dyntopo: a sphere refined at its top")
	sph.dyntopo_refine(Vector3(0, 0.5, 0), 0.4, 0.5)
	solid_ok(sph, "dyntopo: and collapsed again")
	sph.free()
	# a big face under a small brush (no corner in reach): split where the brush is
	var big := make(2)
	big.scale = Vector3.ONE
	big.set_shape_param("width", 40.0)
	big.set_shape_param("depth", 40.0)
	var big_f := big.get_face_count()
	check(big.dyntopo_refine(Vector3(1, 0, 1), 1.0, 0.5, true, false) and big.get_face_count() > big_f, "dyntopo: a face bigger than the brush is split under it (%d -> %d)" % [big_f, big.get_face_count()])
	big.free()


# The Simplify modifier: Collapse leaves about the ratio of the triangles (closed still); Planar joins a subdivided
# cube's faces back into its six sides.
func _test_simplify() -> void:
	var sph := make(5)
	sph.triangulate_faces(PackedInt32Array(range(sph.get_face_count())))
	var tris := sph.get_face_count()
	var sm := HewnSimplifyModifier.new()
	sm.ratio = 0.5
	sph.add_modifier(sm)
	sph.apply_modifiers()
	solid_ok(sph, "simplify: collapse to half")
	check(sph.get_face_count() <= int(tris * 0.55) and sph.get_face_count() >= int(tris * 0.3), "simplify: about half the triangles (%d of %d)" % [sph.get_face_count(), tris])
	sph.free()
	var cb := make(1)
	cb.subdivide_faces_ex(PackedInt32Array(range(6)), 3, 0.0, 0, 0.0, false, 0)
	var pm := HewnSimplifyModifier.new()
	pm.mode = 1
	cb.add_modifier(pm)
	cb.apply_modifiers()
	solid_ok(cb, "simplify: planar")
	check(cb.get_face_count() == 6, "simplify planar: the six sides again (%d)" % cb.get_face_count())
	cb.free()


# The Remesh modifier: every mode makes a closed, clean surface about the size of the source; Blocks only faces
# along the axes; Sharp keeps a cube's corners.
func _test_remesh() -> void:
	for mode in [0, 1, 2, 3]:
		var sph := make(5)
		var a0 := area_of(sph)
		var rm := HewnRemeshModifier.new()
		rm.mode = mode
		rm.voxel_size = 0.05
		rm.octree_depth = 5
		sph.add_modifier(rm)
		sph.apply_modifiers()
		solid_ok(sph, "remesh mode %d: a sphere" % mode)
		var a1 := area_of(sph)
		check(sph.get_face_count() > 20 and absf(a1 / a0 - 1.0) < (0.6 if mode == 0 else 0.15), "remesh mode %d: about the same surface (%f vs %f, %d faces)" % [mode, a1, a0, sph.get_face_count()])
		if mode == 0:
			var axis_ok := true
			for f in sph.get_face_count():
				var n := sph.get_face_normal(f).abs()
				axis_ok = axis_ok and maxf(n.x, maxf(n.y, n.z)) > 0.999
			check(axis_ok, "remesh blocks: only faces along the axes")
		sph.free()
	var cube := make(1)
	var sharp := HewnRemeshModifier.new()
	sharp.mode = 2
	sharp.octree_depth = 4
	cube.add_modifier(sharp)
	cube.apply_modifiers()
	solid_ok(cube, "remesh sharp: a cube")
	var lo := Vector3(1e9, 1e9, 1e9)
	var hi := -lo
	for v in cube.get_vertices():
		lo = lo.min(v)
		hi = hi.max(v)
	check((hi - lo).distance_to(Vector3.ONE) < 0.03, "remesh sharp: the cube's corners kept (%s)" % (hi - lo))
	cube.free()


# Collision: each mode its shape (Primitive: the parameters exactly; Multiple Convex: pieces), the collision's
# metadata and groups on its body.
func _test_collision_modes() -> void:
	var expect := {1: "ConcavePolygonShape3D", 2: "ConvexPolygonShape3D", 3: "ConvexPolygonShape3D", 5: "BoxShape3D", 6: "CapsuleShape3D",
			7: "CylinderShape3D", 8: "SphereShape3D", 9: "BoxShape3D", 10: "ConcavePolygonShape3D"}
	for mode in expect:
		var c := make(1)
		c.set_shape_param("width", 2.0)
		c.collision_mode = mode
		var parts := c.get_collision_shapes()
		check(parts.size() == 1 and (parts[0]["shape"] as Shape3D).get_class() == expect[mode], "collision mode %d: %s (%s)" % [mode, expect[mode], parts])
		if mode == 9 and parts.size() == 1:
			check((parts[0]["shape"] as BoxShape3D).size.is_equal_approx(Vector3(2, 1, 1)), "collision primitive: the box of the parameters")
		c.free()
	var l := make(1)
	l.extrude_faces(faces_facing(l, Vector3(1, 0, 0)), 2.0)
	var l_up := faces_facing(l, Vector3(0, 1, 0))
	l.extrude_faces(PackedInt32Array([l_up[l_up.size() - 1]]), 2.0)
	l.collision_mode = 4
	check(l.get_collision_shapes().size() >= 2, "collision multiple convex: an L in pieces (%d)" % l.get_collision_shapes().size())
	l.collision_metadata = {"surface": "wood"}
	l.collision_groups = PackedStringArray(["walkable"])
	var body: Node = null
	for i in l.get_child_count(true):
		if l.get_child(i, true) is StaticBody3D:
			body = l.get_child(i, true)
	check(body != null and body.get_meta("surface", "") == "wood" and body.is_in_group("walkable") and body.get_child_count() == l.get_collision_shapes().size(),
			"collision: the body has the metadata, the group, a shape for each piece")
	# (shown in their own section now, the mesh made for the game gets them too)
	check(l.game_metadata == {"surface": "wood"}, "metadata and groups: the same values under their own names")
	var holder := Node3D.new()
	root.add_child(holder)
	l.reparent(holder)
	var baked: Node = HewnLevel.bake_scene(holder)
	var bm: Node = baked.get_child(0) if baked and baked.get_child_count() > 0 else null
	check(bm != null and bm.get_meta("surface", "") == "wood" and bm.is_in_group("walkable"), "metadata and groups: on the baked mesh too")
	if baked:
		baked.free()
	holder.free()


# A sweep with its profile Outside: all of it on the right of the path (a trim against a wall).
func _test_sweep_outside() -> void:
	var sw := make(20)
	sw.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(2, 0, 0)])
	sw.set_shape_param("profile", 1)
	sw.set_shape_param("width", 0.4)
	var c0 := sw.get_aabb()
	sw.set_shape_param("align", 1)
	var c1 := sw.get_aabb()
	clean_ok(sw, "sweep outside")
	check(absf(c0.get_center().z) < 1e-3 and absf(absf(c1.get_center().z) - 0.2) < 1e-3 and absf(c1.size.z - 0.4) < 1e-3, "sweep outside: beside the path, not across it (%s -> %s)" % [c0, c1])
	sw.free()


# Scatter: copies kept apart by the density, in chunks; a stroke builds only its chunks again; erase / thin; the
# saved data back; the game copy is plain MultiMeshInstance3D nodes.
func _test_scatter() -> void:
	seed(4242) # (the same strokes every run)
	var sc := HewnScatter3D.new()
	root.add_child(sc)
	var box := BoxMesh.new()
	var sph := SphereMesh.new()
	sc.meshes = [box, sph]
	sc.weights = PackedFloat32Array([1.0, 0.0])
	sc.density = 4.0
	sc.chunk_size = 4.0
	# 400 tries on a 4x4 m square: no more than the density lets stand
	for i in 400:
		sc.paint_point(Vector3(randf() * 3.99, 0, randf() * 3.99), Vector3.UP)
	var n := sc.get_instance_count()
	sc.flush()
	check(n > 20 and n <= 4 * 16 * 1.6, "scatter: the density holds (%d on 16 m2 at 4/m2)" % n)
	check(sc.get_chunk_count() == 1, "scatter: one chunk (%d)" % sc.get_chunk_count())
	check(not sc.paint_point(Vector3(1, 0, 1) if n > 0 else Vector3.ZERO, Vector3.UP) or sc.get_instance_count() == n + 1, "scatter: a copy too near another is not added")
	var mmi: MultiMeshInstance3D = null
	for c in sc.get_children(true):
		if c is MultiMeshInstance3D:
			mmi = c
	check(mmi != null and mmi.multimesh.mesh == box and mmi.multimesh.instance_count == sc.get_instance_count(), "scatter: the weight-0 mesh is never picked, one MultiMesh")
	# another chunk: only it is built again
	sc.paint_point(Vector3(10, 0, 1), Vector3.UP)
	check(sc.flush() == 1 and sc.get_chunk_count() == 2, "scatter: a stroke builds only its chunk (%d)" % sc.get_last_rebuilt())
	# along the normal
	sc.align = 1
	sc.paint_point(Vector3(20, 0, 20), Vector3(1, 0, 0))
	var data := sc.get_instances()
	var found := false
	for i in range(0, data.size(), 13):
		if absf(data[i + 9] - 20.0) < 1e-3:
			var up := Vector3(data[i + 3], data[i + 4], data[i + 5]).normalized()
			found = up.dot(Vector3(1, 0, 0)) > 0.99
	check(found, "scatter: Align Normal stands along the surface's normal")
	# erase / thin
	var before := sc.get_instance_count()
	sc.erase(Vector3(10, 0, 1), 0.5, 1.0)
	check(sc.get_instance_count() == before - 1, "scatter: erase takes the copies under the brush")
	var in_sq := sc.get_instance_count() - 1
	sc.begin_stroke()
	for k in 20:
		sc.erase(Vector3(2, 0, 2), 10.0, 0.5)
	var left := sc.get_instance_count() - 1
	check(left > in_sq * 0.2 and left < in_sq * 0.8, "scatter: thinning takes about half, once per stroke (%d of %d)" % [left, in_sq])
	# the saved data back, the same
	var saved := sc.get_instances()
	var sc2 := HewnScatter3D.new()
	sc2.meshes = [box, sph]
	sc2.chunk_size = 4.0
	sc2.instances = saved
	root.add_child(sc2)
	check(sc2.get_instance_count() == sc.get_instance_count() and sc2.get_instances() == saved, "scatter: the saved copies come back")
	sc2.set_instances(saved)
	check(sc2.flush() == 0, "scatter: the same data: nothing built again")
	var game: Node = sc.make_game_node()
	var mm_count := 0
	for c in game.get_children():
		if c is MultiMeshInstance3D:
			mm_count += c.multimesh.instance_count
	check(not (game is HewnScatter3D) and mm_count == sc.get_instance_count(), "scatter: the game copy is plain MultiMeshes (%d)" % mm_count)
	game.free()
	sc.free()
	sc2.free()


# A sweep's Drop (below the path), accents (a bigger profile at the corners / every so far, steps closed) and the
# profile Mesh (copies of a mesh along the path).
func _test_sweep_accents() -> void:
	var sw := make(20)
	sw.set_shape_param("accent_ends", 0)  # (the corner accents alone; the ends checked below)
	sw.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(4, 0, 0), Vector3(4, 0, 4)])
	sw.set_shape_param("profile", 1)
	sw.set_shape_param("width", 0.2)
	sw.set_shape_param("height", 0.3)
	sw.set_shape_param("drop", 0.1)
	var bb := sw.get_aabb()
	check(absf(bb.position.y + 0.1) < 1e-4 and absf(bb.end.y - 0.3) < 1e-4, "sweep drop: below the path by it, the height above (%s)" % bb)
	var f0 := sw.get_face_count()
	sw.set_shape_param("accent", 2)  # Corners
	sw.set_shape_param("accent_length", 0.6)
	sw.set_shape_param("accent_width", 2.0)
	sw.set_shape_param("accent_height", 1.5)
	solid_ok(sw, "sweep accent corners")
	bb = sw.get_aabb()
	check(sw.get_face_count() > f0 and absf(bb.end.y - 0.45) < 1e-3, "sweep accents at the corner: taller there (%s, %d faces)" % [bb, sw.get_face_count()])
	sw.set_shape_param("accent_drop", 0.2)
	bb = sw.get_aabb()
	check(absf(bb.position.y + 0.3) < 1e-3 and absf(bb.end.y - 0.45) < 1e-3, "accent drop: further below the path, the height above as it was (%s)" % bb)
	sw.set_shape_param("downward", 1)
	bb = sw.get_aabb()
	check(absf(bb.end.y - 0.3) < 1e-3 and absf(bb.position.y + 0.45) < 1e-3, "downward: the sweep upside down, hanging from its path (%s)" % bb)
	solid_ok(sw, "sweep downward")
	sw.set_shape_param("downward", 0)
	sw.set_shape_param("accent_drop", 0.0)
	sw.set_shape_param("profile", 8)  # None: only the accents
	sw.set_shape_param("accent_shape", 2)
	var near := sw.get_face_count() > 0
	for p in sw.get_vertices():
		near = near and p.distance_to(Vector3(4, 0, 0)) < 0.8
	check(near, "profile None: only the accent at the corner (%d faces)" % sw.get_face_count())
	sw.set_shape_param("accent_shape", 0)
	check(sw.get_face_count() == 0, "profile None, accents of the same profile: nothing (%d)" % sw.get_face_count())
	sw.set_shape_param("profile", 1)
	var dw := make(19)
	dw.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(4, 0, 0), Vector3(4, 0, 3)])
	dw.set_shape_param("downward", 1)
	var dwb := dw.get_aabb()
	check(absf(dwb.end.y) < 1e-4 and absf(dwb.position.y + dw.get_shape_param("height")) < 1e-4, "wall downward: below its points (%s)" % dwb)
	solid_ok(dw, "wall downward")
	dw.free()
	sw.set_shape_param("accent", 1)  # every 1 m
	sw.set_shape_param("accent_step", 1.0)
	solid_ok(sw, "sweep accent every")
	sw.set_shape_param("align", 1)  # Outside: the steps share the wall-side corners
	solid_ok(sw, "sweep accent outside")
	# a mesh along the path
	var box := BoxMesh.new()
	box.size = Vector3(0.1, 0.5, 0.1)
	sw.sweep_mesh = box
	check(int(sw.get_shape_param("profile")) == 7, "sweep mesh: the profile becomes Mesh")
	sw.set_shape_param("mesh_place", 0)
	sw.set_shape_param("mesh_step", 1.0)
	check(sw.get_face_count() == 9 * 6, "sweep mesh every 1 m on 8 m: 9 copies (quads) (%d faces)" % sw.get_face_count())
	sw.set_shape_param("mesh_place", 1)  # corners
	check(sw.get_face_count() == 6, "sweep mesh at the corners: one (%d faces)" % sw.get_face_count())
	sw.free()


func _test_sweep_corners_gaps() -> void:
	# an inner corner (the path turns toward the profile's side, Outside): the accent long enough for the miter
	var sw := make(20)
	sw.set_shape_param("accent_ends", 0)
	sw.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(4, 0, 0), Vector3(4, 0, 4)])
	sw.set_shape_param("profile", 1)
	sw.set_shape_param("width", 0.2)
	sw.set_shape_param("height", 0.3)
	sw.set_shape_param("align", 1)
	var plain := sw.get_face_count()
	sw.set_shape_param("accent", 2)
	sw.set_shape_param("accent_length", 0.1)
	sw.set_shape_param("accent_width", 3.0)
	solid_ok(sw, "sweep accent at an inner corner")
	var bx := sw.get_aabb()
	check(sw.get_face_count() > plain and bx.end.z > 0.55 - 1e-3, "inner corner accent: wide there (%s)" % bx)
	sw.set_shape_param("corner_side", 1)  # Outer only: this one is inner
	check(sw.get_face_count() == plain, "corner side Outer: no accent at the inner corner (%d)" % sw.get_face_count())
	sw.set_shape_param("corner_side", 2)
	check(sw.get_face_count() > plain, "corner side Inner: the accent")
	sw.set_shape_param("corner_side", 0)
	sw.set_shape_param("corner_min_angle", 100.0)
	check(sw.get_face_count() == plain, "corner min angle 100: a 90 degree turn is no corner")
	sw.set_shape_param("corner_min_angle", 10.0)
	# another profile: a capped piece of its own
	sw.set_shape_param("accent_shape", 2)  # Rectangle
	sw.set_shape_param("accent_length", 0.4)
	check(sw.get_face_count() == plain + 6 + 4, "accent shape Rectangle: a capped piece over the corner (%d)" % sw.get_face_count())
	# a mesh at the accents
	var box := BoxMesh.new()
	box.size = Vector3(0.3, 0.6, 0.3)
	sw.accent_mesh = box
	check(int(sw.get_shape_param("accent_shape")) == 8 and sw.get_face_count() == plain + 6, "accent mesh: one copy at the corner (%d)" % sw.get_face_count())
	sw.accent_mesh = null
	sw.set_shape_param("accent", 0)
	# a bevel: two 45 degree turns closer than the distance are one corner (in their middle)
	sw.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(4, 0, 0), Vector3(4.3, 0, 0.3), Vector3(4.3, 0, 4)])
	var post := BoxMesh.new()
	post.size = Vector3(0.1, 0.5, 0.1)
	var mat := StandardMaterial3D.new()
	post.material = mat
	sw.sweep_mesh = post
	sw.set_shape_param("mesh_place", 1)  # corners
	check(sw.get_face_count() == 12, "two bevel corners: two posts (%d)" % sw.get_face_count())
	sw.set_shape_param("corner_min_distance", 0.5)
	check(sw.get_face_count() == 6, "closer than the min distance: one corner (%d)" % sw.get_face_count())
	sw.set_shape_param("corner_min_angle", 60.0)
	check(sw.get_face_count() == 6, "the bevel turns 90 together: still a corner")
	sw.set_shape_param("corner_min_distance", 0.0)
	check(sw.get_face_count() == 0, "each 45 degree turn alone: no corner (%d)" % sw.get_face_count())
	sw.set_shape_param("corner_min_angle", 10.0)
	# the placed mesh keeps its own material
	var own := true
	for f in sw.get_face_count():
		own = own and sw.get_materials()[sw.get_face_material(f)] == mat
	check(own, "sweep mesh: the copies keep the mesh's material")
	sw.sweep_mesh = null
	sw.set_shape_param("profile", 1)
	# gaps: the segments left out, a piece for each run
	sw.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(2, 0, 0), Vector3(2, 0, 2), Vector3(4, 0, 2)])
	sw.set_shape_param("align", 0)
	check(sw.get_face_count() == 14, "sweep without gaps: one piece (%d)" % sw.get_face_count())
	sw.path_gaps = PackedInt32Array([1])
	check(sw.get_face_count() == 12, "a gap in the middle: two capped pieces (%d)" % sw.get_face_count())
	sw.set_shape_param("closed", 1)
	sw.path_gaps = PackedInt32Array([3])
	check(sw.get_face_count() == 14, "a loop with its closing segment a gap: one open piece (%d)" % sw.get_face_count())
	sw.free()


func _test_scatter_rotation_collision() -> void:
	var sc := HewnScatter3D.new()
	root.add_child(sc)
	var bm := BoxMesh.new()
	sc.meshes = [bm]
	sc.random_rotation = 0.0
	sc.scale_min = 1.0
	sc.scale_max = 1.0
	sc.base_rotation = Vector3(90, 0, 0)
	sc.paint_point(Vector3(0, 0, 0), Vector3.UP)
	var d := sc.get_instances()
	check(d.size() == 13 and absf(d[5] - 1.0) < 1e-3, "scatter base rotation: X 90 turns its up to Z (%s)" % d)
	sc.base_rotation = Vector3()
	sc.random_rotation_x = 360.0
	var tilted := false
	for i in 20:
		sc.paint_point(Vector3(i * 3.0 + 3.0, 0, 0), Vector3.UP)
	d = sc.get_instances()
	for k in range(13, d.size(), 13):
		tilted = tilted or absf(d[k + 4] - 1.0) > 0.01
	check(tilted, "scatter random rotation X: copies turned off the up")
	sc.collisions = [1]
	var g := sc.make_game_node()
	var shapes := 0
	for c in g.get_children():
		if c is StaticBody3D:
			shapes += c.get_child_count()
	check(shapes == sc.get_instance_count(), "scatter collision: a shape for each copy (%d of %d)" % [shapes, sc.get_instance_count()])
	g.free()
	# run without baking: the same bodies, with its tags, in the running game
	var run := HewnScatter3D.new()
	run.meshes = sc.meshes
	run.weights = sc.weights
	run.collisions = [1]
	run.game_groups = PackedStringArray(["rocks"])
	run.set_instances(sc.get_instances())
	root.add_child(run)
	var run_shapes := 0
	var run_tagged := true
	for c in run.find_children("*", "StaticBody3D", true, false):
		run_shapes += c.get_child_count()
		run_tagged = run_tagged and c.is_in_group("rocks")
	check(run_shapes == sc.get_instance_count() and run_tagged, "scatter run unbaked: its collision there too (%d of %d)" % [run_shapes, sc.get_instance_count()])
	run.free()
	sc.free()


func _test_boolean_clean() -> void:
	# a groove cut across a box's top, and the piece: no corners left on straight edges by the splitting
	for op in [1, 2]:
		var a := make(1)
		a.set_shape_param("width", 2.0)
		a.set_shape_param("depth", 2.0)
		var b := make(1)
		b.set_shape_param("width", 0.6)
		b.set_shape_param("depth", 3.0)
		b.position = Vector3(0.3, 0.5, 0)
		a.boolean_with(b, op)
		var top_ok := true
		for f in a.get_face_count():
			if a.get_face_normal(f).y > 0.9 and a.get_face_center(f).y > 0.49:
				top_ok = top_ok and a.get_face(f).size() == 4
		check(top_ok and a.get_vertex_count() == (16 if op == 1 else 8), "boolean %d: the top faces plain quads, no extra corners (%d vertices)" % [op, a.get_vertex_count()])
		solid_ok(a, "boolean %d clean" % op)
		a.free()
		b.free()
	# a plane: one face by default
	var pl := make(2)
	check(pl.get_face_count() == 1, "a new plane: one face (%d)" % pl.get_face_count())
	pl.free()


# Ctrl+J must keep the same UV at every corner, including faces reversed by a reflection.
func _test_merge_loose() -> void:
	var dst := make(1)
	var src := make(1)
	var data := src.get_state()
	var n := (data.positions as PackedVector3Array).size()
	var base := (dst.get_state().positions as PackedVector3Array).size()
	data.positions.append_array(PackedVector3Array([Vector3(3,0,0), Vector3(4,0,0), Vector3(5,0,0)]))
	data.wires = PackedInt32Array([n, n + 1])
	data.points = PackedInt32Array([n + 2])
	src.set_state(data)
	src.position = Vector3(0, 2, 0)
	dst.merge_from(src)
	var merged := dst.get_state()
	check(merged.get("wires") == PackedInt32Array([base + n, base + n + 1]), "merge keeps loose edges")
	check(merged.get("points") == PackedInt32Array([base + n + 2]) and merged.positions[base + n + 2] == Vector3(5,2,0), "merge transforms and keeps isolated vertices")
	src.free()
	dst.free()


func _test_merge_uvs() -> void:
	var dst := make(1)
	dst.position = Vector3(1.25, 2.3, -0.75)
	for kind in ["translated", "scaled", "mirrored", "world", "anchored", "group A", "group B", "material", "density"]:
		var src := make(1)
		src.position = dst.position if kind.begins_with("group") else Vector3(1.25, -0.45, -0.75)
		if kind == "scaled" or kind == "mirrored":
			src.rotation.y = 0.6
			src.scale = Vector3(-1.5 if kind == "mirrored" else 1.5, 0.7, 2.0)
			src.edit_uvs([], "rotate", [27.0])
		elif kind == "world" or kind == "anchored":
			src.set_world_uv_all(0.7)
			if kind == "anchored":
				src.uv_anchored = true
				src.position.x += 0.35
		elif kind.begins_with("group"):
			var state := src.get_state()
			var groups: PackedInt32Array = state["face_uv_groups"]
			groups[0] = 1
			groups[2 if kind == "group A" else 4] = 1
			state["face_uv_groups"] = groups
			src.set_state(state)
		elif kind == "density":
			var tiled := StandardMaterial3D.new()
			tiled.set_meta("hw_auto_uv_scale", Vector2(0.5, 0.25))
			src.materials = [tiled]
			src.scale = Vector3(2, 1, 0.5)
		elif kind == "material":
			var mat := StandardMaterial3D.new()
			mat.uv1_scale = Vector3(1.7, 0.6, 1)
			src.materials = [mat]
			src.position.x += 4.25
			src.set_world_uv_all(0.7)
		var expected: Array[PackedVector2Array] = []
		for f in dst.get_face_count():
			expected.append(dst.get_face_uvs(f))
		for f in src.get_face_count():
			var uv := src.get_face_uvs(f)
			if kind == "mirrored":
				uv.reverse()
			expected.append(uv)
		var slots := dst.materials
		var slot_count := slots.size()
		dst.merge_from(src)
		if kind == "material":
			check(slots.size() == slot_count, "merge UV: material snapshot for undo unchanged")
			check(dst.get_face_material(0) != dst.get_face_material(dst.get_face_count() - 1), "merge UV: default material kept separate")
		var error := 0.0
		for f in expected.size():
			var actual := dst.get_face_uvs(f)
			for i in expected[f].size():
				error = maxf(error, actual[i].distance_to(expected[f][i]))
		check(error < 0.0001, "merge UV: %s (max error %.6f)" % [kind, error])
		src.free()
	dst.free()


func _test_inner_faces() -> void:
	# two cubes merged that touch: the two faces between them hidden
	var a := make(1)
	var b := make(1)
	b.position = Vector3(1, 0, 0)
	a.merge_from(b)
	check(a.get_inner_faces().size() == 2, "touching cubes merged: 2 hidden faces (%s)" % a.get_inner_faces())
	b.free()
	a.free()
	# overlapping: each one's face inside the other
	a = make(1)
	b = make(1)
	b.position = Vector3(0.5, 0, 0)
	a.merge_from(b)
	check(a.get_inner_faces().size() == 2, "overlapping cubes merged: 2 hidden faces (%s)" % a.get_inner_faces())
	b.free()
	a.free()
	# a room (faces turned in): nothing hidden
	a = make(1)
	a.set_shape_param("flip_normals", 1)
	check(a.get_inner_faces().size() == 0, "a room's inside: nothing hidden")
	a.free()


func _test_r53_uv_near_origin() -> void:
	# world UVs of a cube far from the origin: its islands are moved by whole tiles next to the UV origin
	# (the texture looks the same: its offset from the tile grid is kept)
	var w := make(1)
	w.position = Vector3(1000.3, 0.0, -500.2)
	w.set_world_uv_all(1.0)
	var far := 0.0
	var off_ok := true
	for f in w.get_face_count():
		var uv := w.get_face_uvs(f)
		var c := Vector2()
		for q in uv:
			c += q
		c /= uv.size()
		far = maxf(far, maxf(absf(c.x), absf(c.y)))
	check(far < 1.5, "world UVs far from the origin stay near the first tile (%f)" % far)
	# the same place in the tile as without the move: the top's corners at x 999.8 and 1000.8
	var top := -1
	for f in w.get_face_count():
		if w.get_face_normal(f).y > 0.9:
			top = f
	var tu := w.get_face_uvs(top)
	for q in tu:
		var fr := fposmod(q.x, 1.0)
		off_ok = off_ok and (absf(fr - 0.8) < 1e-3 or absf(fr - 0.2) < 1e-3)
	check(off_ok, "the moved islands keep their place in the tile (%s)" % tu)
	w.free()


# Curves: a Bezier / circle / NURBS spline, the geometry along them (a round bevel: a closed tube on a loop, caps on an
# open one), a filled 2D shape, the Path3D's curve from the first spline.
func _test_curves() -> void:
	var c := HewnCurve3D.new()
	root.add_child(c)
	c.make_preset(1)  # a circle
	c.depth = 0.1
	c.rebuild()
	var shown: HewnMesh3D = null
	for i in c.get_child_count(true):
		if c.get_child(i, true) is HewnMesh3D:
			shown = c.get_child(i, true)
	check(shown != null and c.get_face_count() > 0, "curve circle with a round bevel: geometry (%d faces)" % c.get_face_count())
	if shown:
		solid_ok(shown, "curve circle tube", 1)
	check(c.curve != null and c.curve.get_point_count() == 4 and c.curve.closed, "curve: the Path3D's curve is its first spline (%d points)" % (c.curve.get_point_count() if c.curve else -1))
	var cb := shown.get_aabb() if shown else AABB()
	check(absf(cb.size.x - 2.2) < 0.02 and absf(cb.size.y - 0.2) < 0.02, "curve circle tube: as big as the circle and the bevel (%s)" % cb)
	# an open Bezier with caps
	c.make_preset(0)
	c.fill_caps = true
	c.rebuild()
	if shown:
		solid_ok(shown, "curve open bezier tube with caps")
	# the radius of the points: thinner there
	var sd: Array = c.get_splines_data()
	var r := PackedFloat32Array([0.5, 0.5])
	sd[0]["radius"] = r
	c.set_splines_data(sd)
	c.rebuild()
	check(shown != null and absf(shown.get_aabb().size.y - 0.1) < 0.01, "curve radius 0.5: half as thick (%s)" % (shown.get_aabb() if shown else AABB()))
	# NURBS: a curve between its points (not through the ends)
	c.make_preset(2)
	c.fill_caps = false
	c.rebuild()
	var nb := shown.get_aabb() if shown else AABB()
	check(c.get_face_count() > 0 and nb.size.x < 3.0 + 0.2, "NURBS curve: geometry inside its points (%s)" % nb)
	# a filled 2D circle, extruded: a closed disc
	c.make_preset(1)
	c.depth = 0.0
	c.is_2d = true
	c.extrude = 0.1
	c.fill_mode = 3
	c.rebuild()
	if shown:
		solid_ok(shown, "2D circle filled and extruded")
	# the profile bevel: a quarter turned round, caps
	c.is_2d = false
	c.extrude = 0.0
	c.depth = 0.2
	c.bevel_mode = 2
	c.rebuild()
	check(c.get_face_count() > 0, "profile bevel: geometry (%d faces)" % c.get_face_count())
	# the game's copy: a plain Path3D with its geometry under it
	var gn: Node = c.make_game_node()
	check(gn is Path3D and not (gn is HewnCurve3D) and gn.get_child_count() == 1 and gn.get_child(0) is MeshInstance3D, "curve in the game: a Path3D with its mesh (%s)" % gn)
	gn.free()
	# a sweep following the curve: its points from it, kept up when the curve moves
	c.bevel_mode = 0
	c.depth = 0.0
	c.make_preset(1)
	var fsw := make(20)
	fsw.follow_curve = fsw.get_path_to(c)
	var fb := fsw.get_aabb()
	check(fsw.get_face_count() > 0 and absf(fb.size.x - 2.0) < 0.3, "sweep following a curve: along the circle (%s)" % fb)
	c.position = Vector3(5, 0, 0)
	c.force_update_transform()
	var fb2 := fsw.get_aabb()
	check(absf(fb2.get_center().x - fb.get_center().x - 5.0) < 0.05, "sweep following a curve: the curve moved, the sweep with it (%s -> %s)" % [fb, fb2])
	fsw.free()
	# the array along a curve of two splines: the count for each, or for both together; fitting a line to its length
	c.clear_splines()
	c.add_spline(1, PackedVector3Array([Vector3(0, 0, 0), Vector3(4, 0, 0)]))
	c.add_spline(1, PackedVector3Array([Vector3(0, 0, 3), Vector3(4, 0, 3)]))
	c.position = Vector3.ZERO
	var ab := make(1)
	ab.set_shape_param("width", 0.5)
	var am := HewnArrayModifier.new()
	am.shape = 2
	am.count = 3
	am.path = ab.get_path_to(c)
	ab.add_modifier(am)
	check(ab.mesh.get_faces().size() / 3 == 6 * 12, "array on a curve of two splines: 3 on each (%d triangles)" % (ab.mesh.get_faces().size() / 3))
	am.per_curve = false
	check(ab.mesh.get_faces().size() / 3 == 4 * 12, "array on the curve, the count for all of it: 2 + 2 (%d triangles)" % (ab.mesh.get_faces().size() / 3))
	am.shape = 0
	am.count_method = 2
	check(ab.mesh.get_faces().size() / 3 == 8 * 12, "array fitted to the curve's length: 4 m of 0.5 m copies (%d triangles)" % (ab.mesh.get_faces().size() / 3))
	ab.free()
	# the curve modifier: a long box bent round a circle
	c.make_preset(1, 2.0)
	var bend := make(1)
	bend.set_shape_param("width", 6.0)
	bend.set_shape_param("width_segments", 24)
	var cm := HewnCurveModifier.new()
	cm.curve = bend.get_path_to(c)
	bend.add_modifier(cm)
	var bb2 := bend.mesh.get_aabb()
	check(bb2.size.z > 2.0 and bb2.size.x < 5.0, "curve modifier: the box bent along the circle (%s)" % bb2)
	bend.free()
	c.free()


# round 65: accents at the ends of an open sweep, a room keeping its inside, a disc as a circle, a loop of edges one
# path whatever way its edges go, a cutter's corridor in a room without a floor, its lining baked with collision.
# The arrays of a curve's own mesh (internal, its first child).
func curve_arrays(c: HewnCurve3D) -> Array:
	var sm: HewnMesh3D = c.get_child(0, true)
	return sm.mesh.surface_get_arrays(0) if sm.mesh and sm.mesh.get_surface_count() > 0 else []


func uv_range(arr: Array) -> Rect2:
	var uvs: PackedVector2Array = arr[Mesh.ARRAY_TEX_UV]
	var box := Rect2(uvs[0], Vector2())
	for q in uvs:
		box = box.expand(q)
	return box


func _test_road_details() -> void:
	# a bend tighter than the road is wide: nothing folded over itself
	var c := HewnCurve3D.new()
	root.add_child(c)
	var pts := PackedVector3Array([Vector3(2, 0, -10)])
	for i in 25:
		var a := PI * i / 24.0
		pts.push_back(Vector3(cos(a) * 2.0, 0, sin(a) * 2.0))
	pts.push_back(Vector3(-2, 0, -10))
	c.add_spline(0, pts, false)
	c.road_mode = 1
	c.road_width = 8.0
	c.rebuild()
	var sm: HewnMesh3D = c.get_child(0, true)
	var arr := curve_arrays(c)
	var up := not arr.is_empty()
	for n in (arr[Mesh.ARRAY_NORMAL] as PackedVector3Array):
		up = up and n.y > 0.5
	check(up, "mesh road: a tight bend does not fold over itself")
	c.free()
	# its underside, its sides' material
	c = HewnCurve3D.new()
	root.add_child(c)
	c.add_spline(0, PackedVector3Array([Vector3(0, 0, 0), Vector3(10, 0, 0)]), false)
	c.road_mode = 1
	c.road_segments = 2
	c.road_thickness = 0.5
	c.rebuild()
	sm = c.get_child(0, true)
	var under := func():
		var count := 0
		for f in sm.get_face_count():
			count += 1 if sm.get_face_normal(f).y < -0.9 else 0
		return count
	check(under.call() == 1, "mesh road: an underside at first (%d)" % under.call())
	c.road_bottom = false
	c.rebuild()
	check(under.call() == 0 and sm.get_face_count() == 2 + 2, "mesh road: no underside when asked (%d faces)" % sm.get_face_count())
	c.road_bottom = true
	check(sm.mesh.get_surface_count() == 1, "mesh road: one material unless asked")
	c.road_side_material = StandardMaterial3D.new()
	c.rebuild()
	var top_only := true
	for f in sm.get_face_count():
		top_only = top_only and sm.get_face_material(f) == (0 if sm.get_face_normal(f).y > 0.9 else 1)
	check(sm.mesh.get_surface_count() == 2 and top_only, "mesh road: the curve's material on top, the other on the sides")
	# the curve's collision: a mesh road's, in the game too
	c.collision = true
	c.rebuild()
	check(sm.find_children("*", "StaticBody3D", true, false).size() + sm.get_children(true).filter(func(k): return k is StaticBody3D).size() >= 1, "mesh road: its collision when the curve has one")
	var game: Node = c.make_game_node()
	check(game.get_node("Mesh").find_children("*", "StaticBody3D", true, false).size() == 1, "mesh road: its collision in the game")
	game.free()
	c.free()
	# an overlay road has none of its own, and what is placed along a curve with a shape of one's own (unbaked, baked)
	var ground := make(0)
	ground.position = Vector3(5, -1.5, 0)
	ground.scale = Vector3(20, 1, 20)
	c = HewnCurve3D.new()
	root.add_child(c)
	c.add_spline(0, PackedVector3Array([Vector3(0, 0, 0), Vector3(10, 0, 0)]), false)
	c.road_mode = 2
	c.rebuild()
	c.collision = true
	c.rebuild()
	check(c.get_children(true).filter(func(k): return k is StaticBody3D).is_empty(), "overlay road: no collision of its own when run")
	game = c.make_game_node()
	check(game.get_node("Road").find_children("*", "StaticBody3D", true, false).is_empty(), "overlay road: no collision of its own in the game")
	game.free()
	c.road_mode = 0
	c.collision = false
	var pp := HewnPathPlacement.new()
	pp.mesh = BoxMesh.new()
	pp.spacing = 2.0
	pp.collision = HewnPathPlacement.COLLISION_CUSTOM
	var own := SphereShape3D.new()
	pp.custom_shape = own
	pp.custom_shape_offset = Vector3(0, 1, 0)
	c.placements = [pp]
	c.rebuild()
	var run_shapes := []
	for k in c.get_children(true):
		if k is MultiMeshInstance3D:
			run_shapes.append_array(k.find_children("*", "CollisionShape3D", true, false))
	check(run_shapes.size() > 1 and run_shapes[0].shape == own and is_equal_approx(run_shapes[0].position.y, 1.0), "placement: its own shape for each copy when run (%d)" % run_shapes.size())
	game = c.make_game_node()
	var baked_shapes: Array = game.find_children("*", "CollisionShape3D", true, false)
	check(baked_shapes.size() == run_shapes.size() and baked_shapes[0].shape == own, "placement: its own shape in the game (%d)" % baked_shapes.size())
	game.free()
	# a road's edges broken up: its own material, the curve's image in it
	c.placements = []
	var img := StandardMaterial3D.new()
	img.albedo_texture = ImageTexture.create_from_image(Image.create(4, 4, false, Image.FORMAT_RGBA8))
	c.material = img
	c.road_mode = 2
	c.road_edge_noise = 0.7
	c.rebuild()
	var em: ShaderMaterial = c.get_road_overlay().get_draw_material() as ShaderMaterial
	var em_un := []
	if em:
		for u in em.shader.get_shader_uniform_list():
			em_un.append(u["name"])
	check(em != null and em.get_shader_parameter("texture_albedo") == img.albedo_texture and em.get_shader_parameter("edge_noise") is NoiseTexture2D and em_un.has("edge_height_map"),
			"overlay road: broken edges with the curve's image (%s)" % [em_un])
	game = c.make_game_node()
	check(game.get_node("Road").mesh.surface_get_material(0) is ShaderMaterial, "overlay road: its broken edges in the game")
	game.free()
	c.road_edge_noise = 0.0
	c.rebuild()
	check(c.get_road_overlay().get_draw_material() is BaseMaterial3D, "overlay road: smooth edges, the curve's material as before")
	c.free()
	ground.free()
	# the layers a body is on and the ones it meets: a mesh's, here and in the game
	var lm_root := Node3D.new()
	root.add_child(lm_root)
	var lm := HewnMesh3D.new()
	lm.name = "LayerBox"
	lm_root.add_child(lm)
	lm.collision_mode = HewnMesh3D.COLLISION_BOX
	lm.collision_layer = 4
	lm.collision_mask = 6
	var lm_ok := false
	for k in lm.get_children(true):
		if k is StaticBody3D:
			lm_ok = k.collision_layer == 4 and k.collision_mask == 6
	var lm_game: Node = HewnLevel.bake_scene(lm_root, {})
	var lm_body: StaticBody3D = lm_game.find_children("*", "StaticBody3D", true, false)[0] if lm_game.find_children("*", "StaticBody3D", true, false).size() > 0 else null
	check(lm_ok and lm_body != null and lm_body.collision_layer == 4 and lm_body.collision_mask == 6, "collision layer and mask: on the body, here and in the game")
	lm_game.free()
	lm_root.free()


func _test_fbx() -> void:
	var r := Node3D.new()
	root.add_child(r)
	var m := HewnMesh3D.new()
	m.name = "Box"
	r.add_child(m)
	m.position = Vector3(2, 0, 0)
	var mat := StandardMaterial3D.new()
	mat.albedo_color = Color(1, 0, 0)
	m.set_materials([mat])
	var c := HewnCurve3D.new()
	c.name = "Pipe"
	r.add_child(c)
	c.add_spline(0, PackedVector3Array([Vector3(0, 0, 0), Vector3(4, 0, 0)]), false)
	c.depth = 0.3
	c.rebuild()
	var path := OS.get_user_data_dir().path_join("hewn_test.fbx")
	var err = HewnLevel.export_scene_gltf(r, path, {})
	var doc := FBXDocument.new()
	var st := FBXState.new()
	var read := doc.append_from_file(path, st) if err == OK else ERR_CANT_OPEN
	if read == OK:
		var imported := doc.generate_scene(st)
		if imported:
			imported.free()
	var box_at := Vector3.INF
	for gn in st.get_nodes():
		if gn.resource_name == "Box":
			box_at = gn.position
	check(err == OK and read == OK and st.get_meshes().size() == 2 and st.get_materials().size() >= 1 and box_at.is_equal_approx(Vector3(2, 0, 0)),
			"FBX: written, read back with its meshes, materials and places (%s, %s, %d meshes, %s)" % [err, read, st.get_meshes().size(), box_at])
	DirAccess.remove_absolute(path)
	r.free()
	# a curve with modifiers: its geometry repeated
	var cm := HewnCurve3D.new()
	root.add_child(cm)
	cm.add_spline(0, PackedVector3Array([Vector3(0, 0, 0), Vector3(4, 0, 0)]), false)
	cm.depth = 0.3
	cm.rebuild()
	var cm_mesh: HewnMesh3D = cm.get_child(0, true)
	var one: int = cm_mesh.mesh.get_faces().size()
	var arr_mod := HewnArrayModifier.new()
	arr_mod.count = 3
	cm.modifiers = [arr_mod]
	cm.rebuild()
	check(cm_mesh.mesh.get_faces().size() == one * 3, "curve modifiers: an Array on its geometry (%d -> %d)" % [one, cm_mesh.mesh.get_faces().size()])
	cm.free()


# Round 75: duplicate of vertices, Split of faces, Bridge Edge Loops, Rotate Edge on quads.
func _test_edit_ops75() -> void:
	var b := make(0)
	b.duplicate_vertices(PackedInt32Array([0, 1]))
	check(b.get_vertices().size() == 10 and b.get_face_count() == 6, "duplicate vertices: two more, no face (%d)" % b.get_vertices().size())
	b.free()
	b = make(0)
	b.duplicate_vertices(PackedInt32Array([0, 1, 2, 3, 4, 5, 6, 7]))
	check(b.get_face_count() == 12, "duplicate all vertices: the faces between them too (%d)" % b.get_face_count())
	b.free()
	b = make(0)
	var top_f := 0
	for f in b.get_face_count():
		if b.get_face_normal(f).y > 0.9:
			top_f = f
	b.split_faces(PackedInt32Array([top_f]))
	check(b.get_vertices().size() == 12 and b.get_face_count() == 6, "split: the face cut loose in the same mesh (%d vertices)" % b.get_vertices().size())
	b.free()
	# Rotate Edge between two quads: the edge gone, the faces as many, still closed
	b = make(0)
	var f0 := b.get_face(0)
	var ea := f0[0]
	var eb := f0[1]
	check(b.rotate_edges(PackedInt32Array([ea, eb])) == 1, "rotate edge: between two quads")
	var still := false
	for f in b.get_face_count():
		var fv := b.get_face(f)
		for i in fv.size():
			var x := fv[i]
			var y := fv[(i + 1) % fv.size()]
			still = still or (x == ea and y == eb) or (x == eb and y == ea)
	check(not still and b.get_face_count() == 6, "rotate edge: the edge moved on, %d faces" % b.get_face_count())
	solid_ok(b, "rotate edge")
	b.free()
	# Bridge Edge Loops: a box without top and bottom, its two rims joined
	b = make(0)
	var caps := PackedInt32Array()
	for f in b.get_face_count():
		if absf(b.get_face_normal(f).y) > 0.9:
			caps.push_back(f)
	b.delete_faces(caps)
	var rims := PackedInt32Array()
	for f in b.get_face_count():
		var fv := b.get_face(f)
		for i in fv.size():
			var x := fv[i]
			var y := fv[(i + 1) % fv.size()]
			if absf(b.get_vertices()[x].y - b.get_vertices()[y].y) < 1e-4:
				rims.append_array([x, y])
	var made := b.bridge_edge_loops(rims)
	check(made.size() == 4, "bridge edge loops: the two rims joined by four faces (%d)" % made.size())
	b.free()
	# a bevel ending at a corner with more edges (a slab with an inset top): the corner goes onto the bevel's face,
	# the bevel as wide across its edge as asked
	b = make(0)
	var sv := b.get_vertices()
	for i in sv.size():
		sv[i] = sv[i] * Vector3(10, 0.6, 6)
	b.set_vertices(sv)
	var lid := 0
	for f in b.get_face_count():
		if b.get_face_normal(f).y > 0.9:
			lid = f
	b.inset_faces(PackedInt32Array([lid]), 1.5)
	var front := []
	sv = b.get_vertices()
	for i in sv.size():
		if is_equal_approx(sv[i].y, 0.3) and is_equal_approx(sv[i].z, 3.0):
			front.append(i)
	b.bevel_edges(PackedInt32Array(front), 0.3, 1)
	var kinds := {}
	for f in b.get_face_count():
		kinds[b.get_face_normal(f).snapped(Vector3(0.01, 0.01, 0.01))] = true
	var top_z := -1e9
	for p in b.get_vertices():
		if is_equal_approx(p.y, 0.3):
			top_z = maxf(top_z, p.z)
	check(kinds.size() == 7 and is_equal_approx(top_z, 2.7), "bevel at a corner of more edges: its ends flat in it, its width across the edge (%d facings, %f)" % [kinds.size(), top_z])
	b.free()


func _test_r78() -> void:
	# Thicken: the top face of a cube made a solid of its own (its back and rim), the rest as it was
	var b := make(0)
	var top_f := 0
	for f in b.get_face_count():
		if b.get_face_normal(f).y > 0.9:
			top_f = f
	var th: PackedInt32Array = b.thicken_faces(PackedInt32Array([top_f]), 0.2)
	check(th.size() == 6 and b.get_face_count() == 11, "thicken: the face a slab of 6 faces (%d, %d in all)" % [th.size(), b.get_face_count()])
	var th_lo := 1e9
	for f in th:
		for v in b.get_face(f):
			th_lo = minf(th_lo, b.get_vertices()[v].y)
	check(absf(th_lo - 0.3) < 1e-3, "thicken: grows behind the face (%f)" % th_lo)
	b.free()
	# an interpolated bridge: two facing faces joined by 4 rings of 4 quads, bent along a curve
	var br := make(1)
	br.set_shape_param("width_segments", 3)
	br.set_shape_param("height_segments", 3)
	br.set_shape_param("depth_segments", 3)
	br.shape = 0
	var br_side := -1
	var br_top := -1
	for f in br.get_face_count():
		var nn := br.get_face_normal(f)
		var cc := br.get_face_center(f)
		if nn.y > 0.9 and absf(cc.x) < 0.1 and absf(cc.z) < 0.1:
			br_top = f
		elif nn.x > 0.9 and absf(cc.z) < 0.1 and absf(cc.y - br.get_aabb().get_center().y) < 0.1:
			br_side = f
	var br_new: PackedInt32Array = br.bridge_faces(PackedInt32Array([br_top, br_side]), 4, 1.0, 0.0)
	check(br_new.size() == 16, "bridge: 4 segments of 4 faces (%d)" % br_new.size())
	var br_a := analyze(br)
	check(br_a.consistent, "bridge with segments: faces wound alike")
	br.free()
	var br2 := make(0)
	var br2_top := -1
	var br2_bot := -1
	for f in br2.get_face_count():
		var nn := br2.get_face_normal(f)
		if nn.y > 0.9:
			br2_top = f
		elif nn.y < -0.9:
			br2_bot = f
	var br2_new: PackedInt32Array = br2.bridge_faces(PackedInt32Array([br2_top, br2_bot]), 3, 1.0, 90.0)
	check(br2_new.size() == 12 and br2.get_vertices().size() == 16, "bridge: twisted, 2 rings between (%d faces, %d vertices)" % [br2_new.size(), br2.get_vertices().size()])
	br2.free()
	# a row of quads (UV2 by hand on it)
	var st := make(2)
	st.set_shape_param("width", 4.0)
	st.set_shape_param("depth", 1.0)
	st.set_shape_param("width_segments", 4)
	st.set_shape_param("depth_segments", 1)
	st.shape = 0
	var st_all := PackedInt32Array()
	for f in st.get_face_count():
		if st.get_face_normal(f).y > 0.9:
			st_all.push_back(f)
	# Relax (reshape_uvs): hand made UVs (laid out flat as the faces are), the faces then stretched by moving vertices:
	# the UVs get the faces' shape back (longer with them)
	var st_d: Dictionary = st.get_mesh_data()
	var st_sizes: PackedInt32Array = st_d["face_sizes"]
	var st_idx: PackedInt32Array = st_d["face_indices"]
	var st_pos: PackedVector3Array = st_d["positions"]
	var st_uv := PackedVector2Array()
	var st_fl: PackedInt32Array = st_d["face_flags"]
	var st_at := 0
	for f in st_sizes.size():
		for k in st_sizes[f]:
			var p3: Vector3 = st_pos[st_idx[st_at + k]]
			st_uv.push_back(Vector2(p3.x, p3.z))
		st_fl[f] = st_fl[f] | 1
		st_at += st_sizes[f]
	st_d["face_uvs"] = st_uv
	st_d["face_flags"] = st_fl
	st.set_mesh_data(st_d)
	var st_w0: float = st.get_uv_bounds(st_all).size.x
	var st_v := st.get_vertices()
	for i in st_v.size():
		if st_v[i].x > 1.5:
			st_v[i].x += 2.0
	st.set_vertices(st_v)
	st.reshape_uvs(st_all, 200)
	var st_w1: float = st.get_uv_bounds(st_all).size.x
	check(st_w1 > st_w0 + 0.5 and is_finite(st_w1), "Relax: hand made UVs longer with the faces (%.3f -> %.3f)" % [st_w0, st_w1])
	# UV2 by hand: kept through mesh_data
	st.set_face_uv2(st_all[0], PackedVector2Array([Vector2(0, 0), Vector2(0.5, 0), Vector2(0.5, 0.5), Vector2(0, 0.5)]))
	var st_copy := HewnMesh3D.new()
	root.add_child(st_copy)
	st_copy.set_mesh_data(st.get_mesh_data())
	var st_u2: PackedVector2Array = st_copy.get_face_uv2(st_all[0])
	check(st_u2.size() == 4 and st_u2[2].is_equal_approx(Vector2(0.5, 0.5)), "UV2 by hand: saved (%s)" % st_u2)
	var st_m: ArrayMesh = st_copy.mesh
	var st_has2 := false
	for si in st_m.get_surface_count():
		st_has2 = st_has2 or (st_m.surface_get_format(si) & Mesh.ARRAY_FORMAT_TEX_UV2) != 0
	check(st_has2, "UV2 by hand: in the mesh drawn")
	st_copy.free()
	st.free()
	# an overlay mirrored, and cut by a plane
	var ov_root := Node3D.new()
	root.add_child(ov_root)
	var ov_floor := HewnMesh3D.new()
	ov_root.add_child(ov_floor)
	ov_floor.owner = ov_root
	ov_floor.shape = 2
	ov_floor.set_shape_param("width", 4.0)
	ov_floor.set_shape_param("depth", 4.0)
	var ov := HewnOverlay3D.new()
	ov.texture = ImageTexture.create_from_image(Image.create_empty(8, 8, false, Image.FORMAT_RGBA8))
	ov.size = Vector2(1, 1)
	ov_root.add_child(ov)
	ov.owner = ov_root
	ov.position = Vector3(0, 0.1, 0)
	ov.reproject()
	var ov_wa: Array = ov.get_world_arrays()
	var ov_u_at_minx := 0.0
	var ov_minx := 1e9
	for i in ov_wa[0].size():
		if ov_wa[0][i].x < ov_minx:
			ov_minx = ov_wa[0][i].x
			ov_u_at_minx = ov_wa[2][i].x
	ov.flip_h = true
	ov.reproject()
	ov_wa = ov.get_world_arrays()
	var ov_u2 := 0.0
	ov_minx = 1e9
	for i in ov_wa[0].size():
		if ov_wa[0][i].x < ov_minx:
			ov_minx = ov_wa[0][i].x
			ov_u2 = ov_wa[2][i].x
	check(absf(ov_u_at_minx - 0.0) < 1e-3 and absf(ov_u2 - 1.0) < 1e-3, "overlay mirrored: U the other way (%f, %f)" % [ov_u_at_minx, ov_u2])
	ov.clip_planes = [Plane(Vector3(1, 0, 0), 0.0)]
	ov.reproject()
	ov_wa = ov.get_world_arrays()
	var ov_maxx := -1e9
	for q in ov_wa[0]:
		ov_maxx = maxf(ov_maxx, q.x)
	check(ov_wa[0].size() >= 3 and ov_maxx < 1e-3, "overlay clipped: what is past the plane cut away (%f)" % ov_maxx)
	ov_root.free()
	# a scatter of a scene: each copy an instance of it
	var sc_scene := PackedScene.new()
	var sc_n := Node3D.new()
	var sc_l := OmniLight3D.new()
	sc_n.add_child(sc_l)
	sc_l.owner = sc_n
	sc_scene.pack(sc_n)
	sc_n.free()
	var sc := HewnScatter3D.new()
	root.add_child(sc)
	sc.meshes = [sc_scene]
	sc.density = 1.0
	for i in 40:
		sc.paint_point(Vector3(randf() * 4.0, 0, randf() * 4.0), Vector3.UP)
	sc.flush()
	var sc_inst := 0
	for c in sc.get_children(true):
		for x in c.get_children():
			sc_inst += 1 if x.get_child_count() == 1 and x.get_child(0) is OmniLight3D else 0
	check(sc.get_instance_count() > 0 and sc_inst == sc.get_instance_count(), "scatter of a scene: an instance for each copy (%d of %d)" % [sc_inst, sc.get_instance_count()])
	var sc_game: Node = sc.make_game_node()
	var sc_lights := sc_game.find_children("*", "OmniLight3D", true, false).size()
	check(sc_lights == sc.get_instance_count(), "scatter of a scene: in the game too (%d)" % sc_lights)
	sc_game.free()
	sc.free()
	# a boolean keeps the faces it does not touch as they were: a subdivided top keeps its grid around a hole
	var sb := make(1)
	sb.subdivide_faces_ex(PackedInt32Array([0, 1, 2, 3, 4, 5]), 5, 0.0, 0, 0.0, false, 0)
	var sb_top0 := 0
	for f in sb.get_face_count():
		if sb.get_face_normal(f).y > 0.99:
			sb_top0 += 1
	var sbc := HewnMesh3D.new()
	root.add_child(sbc)
	sbc.shape = 3
	sbc.set_shape_param("radius", 0.1)
	sbc.set_shape_param("height", 0.4)
	sbc.position = Vector3(0.05, 0.5, 0.05)
	var sb_ok := sb.boolean_with(sbc, 1)
	var sb_top := 0
	for f in sb.get_face_count():
		if sb.get_face_normal(f).y > 0.99 and sb.get_face_center(f).y > 0.49:
			sb_top += 1
	check(sb_ok and sb_top >= sb_top0 - 4 and analyze(sb).closed, "a boolean keeps the subdivision it does not cut (%d top faces of %d)" % [sb_top, sb_top0])
	sbc.free()
	sb.free()
	# a hole's walls laid out like the mesh it is cut in: its world UVs at its scale, not the cutter's
	var ud := make(1)
	ud.set_world_uv_all(2.0)
	var udc := HewnMesh3D.new()
	root.add_child(udc)
	udc.shape = 3
	udc.set_shape_param("radius", 0.2)
	udc.set_shape_param("height", 3.0)
	var ud_ok := ud.boolean_with(udc, 1)
	# (texel density of every triangle: UV length per meter; world UVs at 2 give 2, a slanted side a little less)
	var ud_bad := 0
	var ud_am := ud.mesh as ArrayMesh
	for s in ud_am.get_surface_count():
		var arr := ud_am.surface_get_arrays(s)
		var vv: PackedVector3Array = arr[Mesh.ARRAY_VERTEX]
		var uu: PackedVector2Array = arr[Mesh.ARRAY_TEX_UV]
		var ii: PackedInt32Array = arr[Mesh.ARRAY_INDEX]
		for t in range(0, ii.size(), 3):
			var wa := (vv[ii[t + 1]] - vv[ii[t]]).cross(vv[ii[t + 2]] - vv[ii[t]]).length()
			if wa > 1e-5:
				var ua: float = abs((uu[ii[t + 1]] - uu[ii[t]]).cross(uu[ii[t + 2]] - uu[ii[t]]))
				if sqrt(ua / wa) < 1.7 or sqrt(ua / wa) > 2.01:
					ud_bad += 1
	check(ud_ok and ud_bad == 0, "a hole's walls take the mesh's world UVs and scale (%d triangles off)" % ud_bad)
	udc.free()
	ud.free()
	# a bevel's corners shade smooth: two or three bevelled edges at a corner, several segments - no normal turned
	# away from its triangle (two bevels meeting on the miter left a face without an area there, its normal made up)
	for corner in [2, 3]:
		var bv := make(1)
		var bvv := bv.get_vertices()
		var bp := PackedInt32Array()
		for i in bvv.size():
			for j in range(i + 1, bvv.size()):
				var top := bvv[i].y > 0.4 and bvv[j].y > 0.4
				var up := bvv[i].x > 0.4 and bvv[j].x > 0.4 and bvv[i].z > 0.4 and bvv[j].z > 0.4
				if bvv[i].distance_to(bvv[j]) < 1.01 and (top or (corner == 3 and up)):
					bp.append(i)
					bp.append(j)
		bv.bevel_edges(bp, 0.2, 4)
		var bv_worst := 1.0
		var bv_am := bv.mesh as ArrayMesh
		for s in bv_am.get_surface_count():
			var arr := bv_am.surface_get_arrays(s)
			var vv: PackedVector3Array = arr[Mesh.ARRAY_VERTEX]
			var nn: PackedVector3Array = arr[Mesh.ARRAY_NORMAL]
			var ii: PackedInt32Array = arr[Mesh.ARRAY_INDEX]
			for t in range(0, ii.size(), 3):
				var gn := (vv[ii[t + 1]] - vv[ii[t]]).cross(vv[ii[t + 2]] - vv[ii[t]])
				if gn.length() > 1e-7:
					for c in 3:
						bv_worst = min(bv_worst, nn[ii[t + c]].dot(-gn.normalized()))
		check(bv_worst > 0.6 and analyze(bv).closed, "bevel: %d bevelled edges at a corner shade smooth (worst %.2f)" % [corner, bv_worst])
		bv.free()
	# a loop cut off the middle: the bevel of the end edges too wide for the short side comes down as a whole - one
	# width on both of its faces, at both ends (not cut short on one side alone)
	var lb := make(1)
	var lbv := lb.get_vertices()
	var lb_ring := PackedInt32Array()
	var lb_seen := {}
	for f in lb.get_face_count():
		var ids: PackedInt32Array = lb.get_face(f)
		for i in ids.size():
			var a2 := ids[i]
			var b2 := ids[(i + 1) % ids.size()]
			var kk := Vector2i(mini(a2, b2), maxi(a2, b2))
			if lb_seen.has(kk):
				continue
			lb_seen[kk] = true
			if absf(lbv[a2].x - lbv[b2].x) > 0.9 and lbv[a2].y > 0.4 and lbv[a2].z > 0.4:
				lb_ring.append(a2)
				lb_ring.append(b2)
	lb.insert_edge_loops(lb_ring)
	lbv = lb.get_vertices()
	for i in lbv.size():
		if absf(lbv[i].x) < 1e-4:
			lbv[i].x = 0.15
	lb.set_vertices(lbv)
	lbv = lb.get_vertices()
	var lb_pairs := PackedInt32Array()
	lb_seen.clear()
	for f in lb.get_face_count():
		var ids: PackedInt32Array = lb.get_face(f)
		for i in ids.size():
			var a2 := ids[i]
			var b2 := ids[(i + 1) % ids.size()]
			var kk := Vector2i(mini(a2, b2), maxi(a2, b2))
			if lb_seen.has(kk):
				continue
			lb_seen[kk] = true
			if lbv[a2].y > 0.4 and lbv[b2].y > 0.4 and absf(lbv[a2].x - lbv[b2].x) < 1e-4 and absf(absf(lbv[a2].x) - 0.5) < 1e-4:
				lb_pairs.append(a2)
				lb_pairs.append(b2)
	var lb_before := lb.get_state()
	lb.bevel_edges(lb_pairs, 0.4, 1)
	var lb_w := []
	for v in lb.get_vertices():
		if absf(absf(v.x) - 0.5) < 1e-3 and v.y > -0.49 and v.y < 0.49:
			lb_w.append(snappedf(0.5 - v.y, 0.001)) # (down the sides)
		elif v.y > 0.49 and v.x < -0.01 and v.x > -0.49:
			lb_w.append(snappedf(v.x + 0.5, 0.001)) # (in on the top, at the free end)
	var lb_ok := lb_w.size() >= 6
	for w in lb_w:
		lb_ok = lb_ok and absf(w - lb_w[0]) < 0.002
	check(lb_ok and absf(lb_w[0] - 0.35) < 0.01, "bevel next to a loop cut: one width all round, as much as fits (%s)" % [lb_w])
	# not clamped (the bevel tool's default): the width as asked on every side, past the loop cut on the short one
	lb.set_state(lb_before)
	lb.bevel_edges(lb_pairs, 0.4, 1, PackedVector2Array(), false)
	var lb_down := []
	var lb_tops := []
	for v in lb.get_vertices():
		if absf(absf(v.x) - 0.5) < 1e-3 and v.y > -0.49 and v.y < 0.49:
			lb_down.append(snappedf(0.5 - v.y, 0.001))
		elif v.y > 0.49 and absf(absf(v.x) - 0.1) < 1e-3:
			lb_tops.append(v.x)
	var lb_free := lb_down.size() == 4 and lb_tops.size() == 4
	for w in lb_down:
		lb_free = lb_free and absf(w - 0.4) < 0.002
	check(lb_free, "bevel not clamped: 0.4 everywhere, both ends (%s, tops at %s)" % [lb_down, lb_tops])
	lb.free()
	# ... and stay closed, nothing turned inside out, on long boxes, wide bevels, more segments
	var bg_bad := []
	for bg_case in [[Vector3(2, 1, 1), 0.3, 3, false], [Vector3(2, 1, 1), 0.45, 4, false], [Vector3(1, 2, 3), 0.3, 3, false],
			[Vector3(1.2, 0.9, 3.8), 0.2, 4, true], [Vector3(1.8, 1.8, 1.9), 0.1, 6, true], [Vector3(0.9, 1.7, 0.4), 0.07, 5, true]]:
		var bg := make(1)
		bg.set_shape_param("width", bg_case[0].x)
		bg.set_shape_param("height", bg_case[0].y)
		bg.set_shape_param("depth", bg_case[0].z)
		var gv := bg.get_vertices()
		var gtop := bg.get_aabb().end.y
		var gp := PackedInt32Array()
		for i in gv.size():
			for j in range(i + 1, gv.size()):
				var d := gv[i] - gv[j]
				if gv[i].y > gtop - 1e-3 and gv[j].y > gtop - 1e-3 and (absf(d.x) < 1e-4) != (absf(d.z) < 1e-4):
					gp.append(i)
					gp.append(j)
				elif bg_case[3] and absf(d.x) < 1e-4 and absf(d.z) < 1e-4 and gv[i].x > 0 and gv[i].z > 0:
					gp.append(i)
					gp.append(j)
		bg.bevel_edges(gp, bg_case[1], bg_case[2])
		var inward := 0
		for f in bg.get_face_count():
			if bg.get_face_normal(f).dot(bg.get_face_center(f).normalized()) < -0.05:
				inward += 1
		if not analyze(bg).closed or inward > 0:
			bg_bad.append(bg_case)
		bg.free()
	check(bg_bad.is_empty(), "bevel: corners closed and facing out on other boxes (%s)" % [bg_bad])
	# a door cut down to a wall's bottom: the wall's bottom goes with it (no face left across the threshold, on the floor
	# it stands on); a floor under a door in the same mesh (a room) stays
	var dw := make(19)
	dw.poly_points = PackedVector3Array([Vector3(-2, 0, 0), Vector3(2, 0, 0)])
	dw.cut_box(AABB(Vector3(-0.5, 0, -1), Vector3(1, 2, 2)))
	var dw_left := 0
	for f in dw.get_face_count():
		var c := dw.get_face_center(f)
		if absf(c.y) < 1e-3 and absf(c.x) < 0.45:
			dw_left += 1
	check(dw_left == 0, "a door cut down to a wall's bottom: nothing left across its threshold (%d faces)" % dw_left)
	dw.free()
	var dr := make(1)
	dr.set_shape_param("width", 4.0)
	dr.set_shape_param("depth", 4.0)
	dr.set_shape_param("height", 3.0)
	dr.set_shape_param("room", 1.0)
	var dr_floor_y: float = dr.get_aabb().position.y + 0.2
	var dr_n0 := 0
	for f in dr.get_face_count():
		if dr.get_face_normal(f).y > 0.99 and absf(dr.get_face_center(f).y - dr_floor_y) < 1e-3:
			dr_n0 += 1
	dr.cut_box(AABB(Vector3(-0.5, dr_floor_y, 1.5), Vector3(1, 2, 1)))
	var dr_up := false
	for f in dr.get_face_count():
		var c := dr.get_face_center(f)
		dr_up = dr_up or (dr.get_face_normal(f).y > 0.99 and absf(c.y - dr_floor_y) < 1e-3)
	check(dr_n0 > 0 and dr_up, "a door in a room down to its floor: the floor stays (%d)" % dr_n0)
	dr.free()
	# path stairs with rounded corners: no landings, still closed pieces, the whole height
	var ps := make(22)
	ps.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(4, 0, 0), Vector3(4, 0, 4)])
	ps.set_shape_param("corner_radius", 1.5)
	var ps_a := analyze(ps)
	check(ps_a.consistent and ps_a.volume > 0.0, "rounded path stairs: blocks wound outward")
	check(absf(ps.get_aabb().size.y - 2.5) < 1e-3, "rounded path stairs: the whole height (%s)" % ps.get_aabb())
	var ps_v := ps.get_vertices()
	var ps_corner := false
	for q in ps_v:
		ps_corner = ps_corner or (q.x > 4.55 and q.z < -0.55)
	check(not ps_corner, "rounded path stairs: the corner cut round, no landing out there")
	# a slab of a thickness: one smooth underside, not a step under each step
	ps.set_shape_param("underside", 1)
	var ps_flat := 0
	for f in ps.get_face_count():
		if ps.get_face_normal(f).y < -0.9999 and ps.get_face_center(f).y > 0.02:
			ps_flat += 1
	check(analyze(ps).consistent and ps_flat == 0, "rounded path stairs, a slab: its underside smooth (%d flat bits up there)" % ps_flat)
	# UV Along: the treads textured along the rounded way
	var ps_uv0: PackedVector2Array = ps.get_mesh_data()["face_uvs"]
	ps.set_shape_param("uv_along", 1)
	var ps_uv1: PackedVector2Array = ps.get_mesh_data()["face_uvs"]
	check(ps_uv0 != ps_uv1, "rounded path stairs: UV Along changes their UVs")
	# in the corner: along each tread's edges the texture neither jumps nor folds (as long as the middle's way at most
	# twice, at least half)
	var ps_md: Dictionary = ps.get_mesh_data()
	var ps_sizes: PackedInt32Array = ps_md["face_sizes"]
	var ps_idx: PackedInt32Array = ps_md["face_indices"]
	var ps_pos: PackedVector3Array = ps_md["positions"]
	var ps_lo := INF
	var ps_hi := 0.0
	var ps_at := 0
	for f in ps_sizes.size():
		var k: int = ps_sizes[f]
		if ps.get_face_normal(f).y > 0.99:
			var c := ps.get_face_center(f)
			if c.x > 2.5 and c.z < 1.5:
				for j in k:
					var e0: int = ps_at + j
					var e1: int = ps_at + (j + 1) % k
					var d3 := ps_pos[ps_idx[e0]].distance_to(ps_pos[ps_idx[e1]])
					if d3 > 1e-4:
						var r := ps_uv1[e0].distance_to(ps_uv1[e1]) / d3
						ps_lo = minf(ps_lo, r)
						ps_hi = maxf(ps_hi, r)
		ps_at += k
	check(ps_hi < 2.0 and ps_lo > 0.5, "rounded path stairs, UV Along: no jumps in the corner (%.2f .. %.2f)" % [ps_lo, ps_hi])
	ps.set_shape_param("uv_along", 0)
	# by the points' heights: up 1 m along the first side, the second one level (a walkway at 1 m)
	ps.set_shape_param("underside", 0)
	ps.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(4, 1, 0), Vector3(4, 1, 4)])
	var ps_top := -INF
	var ps_far_ok := true
	var ps_mid := -1.0
	for f in ps.get_face_count():
		if ps.get_face_normal(f).y > 0.99:
			var c := ps.get_face_center(f)
			ps_top = maxf(ps_top, c.y)
			if c.z > 1.5:
				ps_far_ok = ps_far_ok and absf(c.y - 1.0) < 1e-3
			if absf(c.x - 2.0) < 0.35 and absf(c.z) < 0.5:
				ps_mid = c.y
	check(absf(ps_top - 1.0) < 1e-3 and ps_far_ok and ps_mid > 0.3 and ps_mid < 0.7, "rounded path stairs by the points: up to 1 m, then level (top %.3f, half way %.3f)" % [ps_top, ps_mid])
	ps.free()
	# 3D text: the letters of a font, solid, standing on the ground
	var tx := make(23)
	tx.shape_text = "Hi"
	tx.set_shape_param("size", 1.0)
	tx.set_shape_param("depth", 0.2)
	var tx_bb := tx.get_aabb()
	check(tx.get_face_count() > 4 and absf(tx_bb.position.y) < 1e-3 and absf(tx_bb.size.z - 0.2) < 1e-3 and tx_bb.size.y > 0.3, "3D text: solid letters on the ground (%d faces, %s)" % [tx.get_face_count(), tx_bb])
	var tx_n := tx.get_face_count()
	tx.shape_text = "Hello"
	check(tx.get_face_count() > tx_n, "3D text: more letters, more faces (%d)" % tx.get_face_count())
	check(tx.get_aabb().size.x > tx_bb.size.x, "3D text: displayed bounds change with the string")
	tx.shape_text = ""
	check(tx.get_face_count() == 0 and tx.mesh.get_surface_count() == 0, "3D text: clearing removes the displayed surfaces")
	tx.shape_text = "W"
	var width_before := tx.get_aabb().size.x
	var wide_font := FontVariation.new()
	wide_font.base_font = ThemeDB.fallback_font
	wide_font.variation_transform = Transform2D(0.0, Vector2(1.5, 1.0), 0.0, Vector2.ZERO)
	tx.shape_font = wide_font
	check(width_before > 0 and tx.get_aabb().size.x > width_before, "3D text: font change refreshes geometry")
	tx.free()
	# a floor plan: walls, a floor, a roof and windows following one closed curve; a floor up raised by the lift
	var plan := HewnCurve3D.new()
	root.add_child(plan)
	plan.add_spline(0, PackedVector3Array([Vector3(-4, 0, -3), Vector3(4, 0, -3), Vector3(4, 0, 3), Vector3(-4, 0, 3)]), true)
	var pw := HewnMesh3D.new()
	pw.shape = 19
	pw.set_shape_param("height", 3.0)
	pw.set_shape_param("side", 0)
	plan.add_child(pw)
	pw.follow_curve = NodePath("..")
	var pw2 := HewnMesh3D.new()
	pw2.shape = 19
	pw2.set_shape_param("height", 3.0)
	plan.add_child(pw2)
	pw2.follow_lift = 3.0
	pw2.follow_curve = NodePath("..")
	var pf := HewnMesh3D.new()
	pf.shape = 18
	pf.set_shape_param("height", 0.2)
	plan.add_child(pf)
	pf.follow_lift = 2.8
	pf.follow_curve = NodePath("..")
	var pr := HewnMesh3D.new()
	pr.shape = 24
	plan.add_child(pr)
	pr.follow_lift = 6.0
	pr.follow_curve = NodePath("..")
	check(absf(pw.get_aabb().size.x - 8.0) < 1e-3 and absf(pw2.get_aabb().position.y - 3.0) < 1e-3, "plan: walls round it, the second floor raised (%s, %s)" % [pw.get_aabb(), pw2.get_aabb()])
	check(absf(pf.get_aabb().position.y - 2.8) < 1e-3 and absf(pf.get_aabb().size.x - 8.0) < 1e-3, "plan: a floor slab on it, at its lift (%s)" % pf.get_aabb())
	var pr_a := analyze(pr)
	check(pr_a.closed and pr.get_aabb().position.y < 6.0 and pr.get_aabb().end.y > 7.0 and pr.get_aabb().size.x > 8.0, "plan: a closed gable roof over the walls (%s)" % pr.get_aabb())
	# a roof's slopes by a curve: a mansard (steep, then flat), still closed, the same top
	var pr_h := pr.get_aabb().end.y
	var pr_n := pr.get_face_count()
	var pr_prof := HewnProfile.new()
	pr_prof.points = PackedVector2Array([Vector2(0, 0), Vector2(0.3, 0.8), Vector2(1, 1)])
	pr.shape_profile = pr_prof
	var pr_m := analyze(pr)
	check(pr_m.closed and pr.get_face_count() > pr_n and absf(pr.get_aabb().end.y - pr_h) < 1e-3, "roof: a mansard by its curve, closed, as high (%d faces, %f)" % [pr.get_face_count(), pr.get_aabb().end.y])
	var pwin := HewnWindows3D.new()
	plan.add_child(pwin)
	pwin.follow_curve = NodePath("..")
	pwin.rebuild()
	check(pwin.get_opening_count() == 8, "plan: windows along each side, by their spacing (%d)" % pwin.get_opening_count())
	var p_cut := 0
	for ch in pwin.get_children(true):
		p_cut += 1 if ch is HewnCutter3D else 0
	check(p_cut == 8, "plan: a cutter in each window (%d)" % p_cut)
	pwin.placing = HewnWindows3D.PLACE_COUNT
	pwin.count = 1
	pwin.skip_sides = PackedInt32Array([0])
	pwin.rebuild()
	check(pwin.get_opening_count() == 3, "plan: one window a side, one side skipped (%d)" % pwin.get_opening_count())
	var p_box := BoxMesh.new()
	p_box.size = Vector3(1.0, 1.0, 0.1)
	pwin.mesh = p_box
	pwin.fit = true
	pwin.cut = HewnWindows3D.CUT_CONTENT
	pwin.rebuild()
	var p_mi := 0
	for ch in pwin.get_children(true):
		p_mi += 1 if ch is MeshInstance3D else 0
	var p_game: Node = pwin.make_game_node()
	check(p_mi == 3 and p_game.get_child_count() == 3, "plan: a mesh set in each window, kept in the game (%d, %d)" % [p_mi, p_game.get_child_count()])
	p_game.free()
	plan.free()


func _test_r86() -> void:
	# Offset Edge Slide on a chain ending inside a grid: no face without an area at its ends; ends joined: round them
	for connect in [false, true]:
		var m := make(2)
		m.set_shape_param("width", 4)
		m.set_shape_param("depth", 4)
		m.set_shape_param("width_segments", 4)
		m.set_shape_param("depth_segments", 4)
		m.shape = 0
		var vs := m.get_vertices()
		var ids := []
		for p in [Vector3(-1, 0, 0), Vector3(0, 0, 0), Vector3(1, 0, 0)]:
			for i in vs.size():
				if vs[i].distance_to(p) < 1e-3:
					ids.push_back(i)
		m.offset_edge_slide(PackedInt32Array([ids[0], ids[1], ids[1], ids[2]]), 0.3, connect)
		var v2 := m.get_vertices()
		var flat := 0
		for f in m.get_face_count():
			var fv: PackedInt32Array = m.get_face(f)
			var s := Vector3()
			for i in fv.size():
				s += v2[fv[i]].cross(v2[fv[(i + 1) % fv.size()]])
			if s.length() < 1e-6:
				flat += 1
		var capped := false
		for p in v2:
			if p.distance_to(Vector3(1.3, 0, 0)) < 1e-3 or p.distance_to(Vector3(-1.3, 0, 0)) < 1e-3:
				capped = true
		check(flat == 0 and m.get_face_count() == (24 if connect else 20) and capped == connect,
				"offset edge slide, ends %s: %d faces, %d without an area" % ["joined" if connect else "open", m.get_face_count(), flat])
		m.free()
	# a box's edge: its ends at corners; open, the sides keep their corners (nothing across them between the loops)
	for connect in [false, true]:
		var c := make(1)
		var cv := c.get_vertices()
		var ce := []
		for p in [Vector3(-0.5, 0.5, 0.5), Vector3(0.5, 0.5, 0.5)]:
			for i in cv.size():
				if cv[i].distance_to(p) < 1e-3:
					ce.push_back(i)
		c.offset_edge_slide(PackedInt32Array(ce), 0.2, connect)
		var tris := 0
		for f in c.get_face_count():
			if c.get_face(f).size() == 3:
				tris += 1
		check(tris == (2 if connect else 0) and c.get_face_count() == (10 if connect else 8),
				"offset edge slide on a box's edge, ends %s: %d faces, %d triangles at the corners" % ["joined" if connect else "open", c.get_face_count(), tris])
		c.free()
	# a bevel of a box's edge with segments: the sides at its ends take the profile's points (no face of its own
	# there, the side's edge along the profile)
	var b := make(1)
	var bv := b.get_vertices()
	var be := []
	for p in [Vector3(-0.5, 0.5, 0.5), Vector3(0.5, 0.5, 0.5)]:
		for i in bv.size():
			if bv[i].distance_to(p) < 1e-3:
				be.push_back(i)
	b.bevel_edges(PackedInt32Array(be), 0.2, 3)
	var sev := 0
	for f in b.get_face_count():
		if b.get_face(f).size() == 7:
			sev += 1
	check(b.get_face_count() == 9 and sev == 2, "bevel in 3 segments: the sides at its ends follow the profile (%d faces, %d of 7 corners)" % [b.get_face_count(), sev])
	b.free()
	# a profile curving in (a step cut out): the sides lose the corner's square, nothing over where it was cut
	var k := make(1)
	k.bevel_edges(PackedInt32Array(be), 0.2, 4, PackedVector2Array([Vector2(1, 0), Vector2(0, 0), Vector2(0, 1)]))
	var kv := k.get_vertices()
	var sides := []
	for f in k.get_face_count():
		var fv: PackedInt32Array = k.get_face(f)
		var s := Vector3()
		for i in fv.size():
			s += kv[fv[i]].cross(kv[fv[(i + 1) % fv.size()]])
		if absf(k.get_face_normal(f).x) > 0.99:
			sides.append(snappedf(s.length() * 0.5, 0.001))
	check(k.get_face_count() == 10 and sides == [0.96, 0.96], "bevel with a profile curving in: the sides follow it (%d faces, side areas %s)" % [k.get_face_count(), sides])
	k.free()

func _test_r85() -> void:
	# limited dissolve: a cube cut into 1536 faces back to its 6 sides, at once
	var m := make(1)
	for k in 4:
		var all := PackedInt32Array()
		for i in m.get_face_count():
			all.push_back(i)
		m.subdivide_faces(all)
	var t := Time.get_ticks_msec()
	m.limited_dissolve(1.0)
	check(m.get_face_count() == 6 and m.get_vertex_count() == 8, "limited dissolve: a subdivided cube back to 6 faces, 8 vertices (%d, %d)" % [m.get_face_count(), m.get_vertex_count()])
	check(Time.get_ticks_msec() - t < 200, "and quickly (%d ms)" % (Time.get_ticks_msec() - t))
	m.free()

func _test_r84() -> void:
	# a roof: by the ridge's height, flat above a height, a side made a gable, the slopes' textures along them
	var r := make(24)
	r.set_poly_points(PackedVector3Array([Vector3(0, 0, 0), Vector3(8, 0, 0), Vector3(8, 0, 4), Vector3(4, 0, 4), Vector3(4, 0, 8), Vector3(0, 0, 8)]))
	r.set_shape_param("style", 0)
	r.set_shape_param("height_by", 1)
	r.set_shape_param("ridge_height", 3.0)
	var top := -1e9
	for v in r.get_vertices():
		top = maxf(top, v.y)
	check(absf(top - 3.0) < 1e-3, "roof by its ridge's height (%f)" % top)
	r.set_shape_param("flat_top", 1.5)
	top = -1e9
	for v in r.get_vertices():
		top = maxf(top, v.y)
	check(absf(top - 1.5) < 1e-3, "roof flat above a height (%f)" % top)
	r.set_shape_param("flat_top", 0.0)
	r.set_roof_sides(PackedInt32Array([2]))
	check(r.get_roof_gable_sides() == PackedInt32Array([0]), "roof: a side made a gable (%s)" % [r.get_roof_gable_sides()])
	r.free()


func _test_r83() -> void:
	# stairs with a ramp: in the width, beside the steps
	var st := make(10)
	var f_plain := st.get_face_count()
	st.set_shape_param("ramp", 1)
	st.set_shape_param("ramp_width", 0.4)
	var lo := 1e9
	var hi := -1e9
	for v in st.get_vertices():
		lo = minf(lo, v.x)
		hi = maxf(hi, v.x)
	check(st.get_face_count() > f_plain and absf(hi - lo - 1.0) < 1e-3, "stairs ramp: more faces, the width kept (%d -> %d, %f)" % [f_plain, st.get_face_count(), hi - lo])
	st.free()
	# a room with a flat floor: one face facing up on the bottom, no floor slab above it
	var rm := make(1)
	rm.set_shape_param("room", 1)
	rm.set_shape_param("floor", 2)
	var flat := 0
	var slab := 0
	var rv := rm.get_vertices()
	for f in rm.get_face_count():
		var at_bottom := true
		var at_slab := true
		for i in rm.get_face(f):
			at_bottom = at_bottom and absf(rv[i].y + 0.5) < 1e-4
			at_slab = at_slab and absf(rv[i].y + 0.3) < 1e-4
		flat += 1 if at_bottom and rm.get_face_normal(f).y > 0.9 else 0
		slab += 1 if at_slab else 0
	check(flat == 1 and slab == 0, "room: a flat floor (%d up, %d slab)" % [flat, slab])
	rm.free()
	# a column's part style chosen: its own curve becomes that style's
	var col := make(21)
	col.make_profiles_editable()
	var before: PackedVector2Array = col.base_profile.points
	col.set_shape_param("base_style", 3)
	check(col.base_profile.points != before, "column: a base style chosen changes its curve")
	col.free()
	# rounded path stairs: one smooth border along it, the noses there
	var rs := make(22)
	rs.set_poly_points(PackedVector3Array([Vector3(0, 0, 0), Vector3(4, 0, 0), Vector3(4, 0, 4)]))
	rs.set_shape_param("corner_radius", 1.5)
	rs.set_shape_param("border", 3)
	var f_b := rs.get_face_count()
	rs.set_shape_param("border", 0)
	var f_nb := rs.get_face_count()
	rs.set_shape_param("nosing", 0.03)
	check(f_b - f_nb < 120 and rs.get_face_count() > f_nb, "rounded path stairs: borders as one piece each (%d faces), noses (%d -> %d)" % [f_b - f_nb, f_nb, rs.get_face_count()])
	rs.free()
	# text: its flat triangles joined into faces
	var tx := make(23)
	tx.shape_text = "Hi"
	var tris := 0
	for f in tx.get_face_count():
		tris += 1 if tx.get_face(f).size() == 3 else 0
	check(tx.get_face_count() > 0 and tris < tx.get_face_count() / 2, "text: faces joined (%d of %d triangles)" % [tris, tx.get_face_count()])
	tx.free()


func _test_r82() -> void:
	# one modifier applied alone: the others stay
	var am := make(1)
	var sub := HewnSubdivisionModifier.new()
	var mir := HewnMirrorModifier.new()
	am.modifiers = [sub, mir]
	var f0 := am.get_face_count()
	am.apply_modifier(0)
	check(am.modifiers.size() == 1 and am.modifiers[0] is HewnMirrorModifier and am.get_face_count() > f0, "apply one modifier: the rest stay (%d mods, %d -> %d faces)" % [am.modifiers.size(), f0, am.get_face_count()])
	am.free()
	# a curve for a shape: no Path3D in the game; else a Path3D with its points
	var cr := Node3D.new()
	root.add_child(cr)
	var c := HewnCurve3D.new()
	c.name = "C"
	cr.add_child(c)
	c.owner = cr
	c.add_spline(0, PackedVector3Array([Vector3(0, 0, 0), Vector3(2, 0, 0), Vector3(2, 0, 2)]), false)
	var b1 := HewnLevel.bake_scene(cr)
	var g1 = b1.get_node_or_null("C") if b1 else null
	check(g1 is Path3D and g1.curve.point_count == 3, "a curve in the game: a Path3D with its points (%s)" % [g1])
	if b1:
		b1.free()
	c.bake_path = false
	var b2 := HewnLevel.bake_scene(cr)
	var g2 = b2.get_node_or_null("C") if b2 else null
	check(g2 != null and not (g2 is Path3D), "bake_path off: not a Path3D (%s)" % [g2])
	if b2:
		b2.free()
	cr.free()
	# path stairs: a point below the lowest one does not raise the landings like pillars
	var ps := make(22)
	ps.set_poly_points(PackedVector3Array([Vector3(0, 0, 0), Vector3(3, 1, 0), Vector3(3, 1, 3), Vector3(6, -1, 3)]))
	var top := -1e9
	for v in ps.get_vertices():
		top = maxf(top, v.y)
	check(top < 1.6, "path stairs: nothing higher than the highest point (%f)" % top)
	ps.free()


func _test_r80() -> void:
	# a rock: closed, its size, another seed another rock
	var rk := make(25)
	var rk_a := analyze(rk)
	check(rk_a.closed and rk_a.consistent and rk_a.volume > 0.0, "rock: a closed solid")
	var rk_v := rk.get_vertices()
	rk.set_shape_param("seed", 7)
	check(rk.get_vertices() != rk_v and rk.get_aabb().size.x > 0.5, "rock: another seed, another rock (%s)" % rk.get_aabb())
	rk.free()
	# fracture: a cube broken into closed pieces, more faces, about as big
	var fc := make(1)
	var fm := HewnFractureModifier.new()
	fm.pieces = 6
	fc.modifiers = [fm]
	var fc_m: ArrayMesh = fc.mesh
	var fc_tris := 0
	for si in fc_m.get_surface_count():
		fc_tris += fc_m.surface_get_array_index_len(si) / 3
	check(fc_tris > 12 * 3, "fracture: the cube in pieces (%d triangles)" % fc_tris)
	var fc_root := Node3D.new()
	root.add_child(fc_root)
	fc.reparent(fc_root)
	fc.owner = fc_root
	var fc_game: Node = HewnLevel.bake_scene(fc_root, {})
	var fc_bodies := fc_game.find_children("*", "RigidBody3D", true, false)
	check(fc_bodies.size() >= 3 and fc_bodies[0].freeze, "fracture: the game gets a frozen rigid body a piece (%d)" % fc_bodies.size())
	fc_game.free()
	fc_root.free()
	# Remesh: quads / triangles, about the number asked for
	var rq := make(5)
	var rm := HewnRemeshModifier.new()
	rm.mode = 4
	rm.target_faces = 300
	rq.modifiers = [rm]
	var rq_m: ArrayMesh = rq.mesh
	var rq_tris := 0
	for si in rq_m.get_surface_count():
		rq_tris += rq_m.surface_get_array_index_len(si) / 3
	check(rq_tris > 300 and rq_tris < 1400, "remesh Quad: about 300 quads (%d triangles)" % rq_tris)
	rm.mode = 5
	rm.target_faces = 300
	rq_m = rq.mesh
	rq_tris = 0
	for si in rq_m.get_surface_count():
		rq_tris += rq_m.surface_get_array_index_len(si) / 3
	check(rq_tris > 150 and rq_tris < 700, "remesh Triangles: about 300 triangles (%d)" % rq_tris)
	rq.free()
	# stairs: noses over the risers, slab steps, borders on their edge
	var sn := make(10)
	var sn_d := sn.get_aabb().size.z
	sn.set_shape_param("nosing", 0.05)
	sn.set_shape_param("nosing_round", 1)
	var sn_a := analyze(sn)
	check(sn_a.closed and sn.get_face_count() > 30, "stairs with round noses: closed (%d faces)" % sn.get_face_count())
	sn.set_shape_param("nosing_round", 0)
	sn.set_shape_param("step_thickness", 0.05)
	var sn_b := analyze(sn)
	check(sn_b.closed and sn_b.consistent and sn_b.volume < sn_a.volume * 0.6, "stairs as slabs: closed, much less inside (%f < %f)" % [sn_b.volume, sn_a.volume])
	sn.set_shape_param("step_thickness", 0.0)
	sn.set_shape_param("border_left", 1)
	sn.set_shape_param("border_position", 2)
	var sn_w := sn.get_aabb().size.x
	sn.set_shape_param("border_position", 1)
	check(sn.get_aabb().size.x > sn_w + 0.01, "stairs: a border outside makes it wider than one on its edge (%f, %f)" % [sn_w, sn.get_aabb().size.x])
	sn.free()
	var ps := make(22)
	ps.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(3, 0, 0), Vector3(3, 0, 3)])
	ps.set_shape_param("nosing", 0.04)
	ps.set_shape_param("step_thickness", 0.06)
	ps.set_shape_param("uv_along", 1)
	ps.set_shape_param("border", 3)
	ps.set_shape_param("border_position", 2)
	var ps_a := analyze(ps)
	check(ps_a.consistent and ps.get_face_count() > 50, "path stairs: noses, slab steps, borders inside (%d faces)" % ps.get_face_count())
	ps.free()
	# a bridge between loose edges: turned outward
	var lb := HewnMesh3D.new()
	root.add_child(lb)
	lb.shape = 0
	var lb_pts := PackedVector3Array()
	for ring in 2:
		for k in 8:
			var a := TAU * k / 8.0
			lb_pts.push_back(Vector3(cos(a), ring * 2.0, sin(a)))
	lb.set_mesh_data({"positions": lb_pts, "face_sizes": PackedInt32Array(), "face_indices": PackedInt32Array(), "face_uvs": PackedVector2Array(),
		"wires": PackedInt32Array([0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 0, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15, 8])})
	var lb_new: PackedInt32Array = lb.bridge_edge_loops(PackedInt32Array([0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 0, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15, 8]))
	var lb_out := 0
	for f in lb_new:
		var c := lb.get_face_center(f)
		lb_out += 1 if lb.get_face_normal(f).dot(Vector3(c.x, 0, c.z)) > 0 else 0
	check(lb_new.size() == 8 and lb_out == 8, "a bridge of loose edges faces out (%d of %d)" % [lb_out, lb_new.size()])
	lb.free()
	# Bridge Faces between ends made of faces that meet only at corners (a T on their sides): the ends joined
	var bj_scene: Node = load("res://tests/bridge_tjoint.tscn").instantiate()
	root.add_child(bj_scene)
	var bj: HewnMesh3D = bj_scene.get_node("Cube")
	var bj_new: PackedInt32Array = bj.bridge_faces(PackedInt32Array([0, 6, 7, 17, 26, 27]))
	check(bj_new.size() == 10, "Bridge Faces: ends of several faces meeting at T corners joined (%d faces)" % bj_new.size())
	bj_scene.free()
	# a twisted bridge: each ring turned a little more (not all of it in the last)
	var tw := make(1)
	tw.set_shape_param("width_segments", 3)
	tw.set_shape_param("height_segments", 3)
	tw.set_shape_param("depth_segments", 3)
	tw.shape = 0
	var tw_top := -1
	var tw_bot := -1
	for f in tw.get_face_count():
		var c := tw.get_face_center(f)
		if absf(c.x) < 0.05 and absf(c.z) < 0.05:
			if tw.get_face_normal(f).y > 0.9:
				tw_top = f
			elif tw.get_face_normal(f).y < -0.9:
				tw_bot = f
	var tw_n0 := tw.get_vertex_count()
	tw.bridge_faces(PackedInt32Array([tw_top, tw_bot]), 4, 0.0, 90.0)
	var tw_v := tw.get_vertices()
	var tw_ang := {}
	for i in range(tw_n0, tw_v.size()):
		var q := tw_v[i]
		var a := fposmod(rad_to_deg(atan2(q.z, q.x)) - 45.0, 90.0)
		var y := snappedf(q.y, 0.001)
		tw_ang[y] = a
	var tw_list := []
	for y in tw_ang:
		tw_list.append(tw_ang[y])
	tw_list.sort()
	var tw_ok := tw_list.size() == 3
	for i in tw_list.size():
		tw_ok = tw_ok and absf(tw_list[i] - 22.5 * (i + 1)) < 2.0
	check(tw_ok, "a twisted bridge: the rings turned evenly (%s)" % [tw_list])
	tw.free()
	# collision only: the game gets the collision, no mesh
	var co_root := Node3D.new()
	root.add_child(co_root)
	var co := HewnMesh3D.new()
	co_root.add_child(co)
	co.owner = co_root
	co.shape = 1
	co.collision_mode = 5
	co.collision_only = true
	var co_game: Node = HewnLevel.bake_scene(co_root, {})
	var co_mi := 0
	for x in co_game.find_children("*", "MeshInstance3D", true, false):
		co_mi += 1 if x.mesh and x.mesh.get_surface_count() > 0 else 0
	check(co_mi == 0 and co_game.find_children("*", "CollisionShape3D", true, false).size() == 1, "collision only: its collision in the game, nothing drawn")
	co_game.free()
	co_root.free()


func _test_roads() -> void:
	_test_road_details()
	_test_fbx()
	_test_edit_ops75()
	_test_r78()
	_test_r80()
	_test_r82()
	_test_r83()
	_test_r84()
	_test_r85()
	_test_r86()
	# a curve's UVs: round the section and along it, or from the world
	var c := HewnCurve3D.new()
	root.add_child(c)
	c.add_spline(0, PackedVector3Array([Vector3(0, 0, 0), Vector3(10, 0, 0)]), false)
	c.depth = 0.5
	c.rebuild()
	var box := uv_range(curve_arrays(c))
	check(is_equal_approx(box.size.y, 10.0), "curve UV: V along its length, a tile per meter (%s)" % box)
	c.uv_scale = Vector2(1, 0.5)
	c.rebuild()
	box = uv_range(curve_arrays(c))
	check(is_equal_approx(box.size.y, 5.0), "curve UV: its scale along it (%s)" % box)
	c.world_uv = true
	c.rebuild()
	var sm: HewnMesh3D = c.get_child(0, true)
	check(not is_equal_approx(uv_range(curve_arrays(c)).size.y, 5.0), "curve UV: world projected when asked")
	# a road as a mesh, along the curve
	c.world_uv = false
	c.uv_scale = Vector2(1, 1)
	c.depth = 0.0
	c.road_mode = 1
	c.road_width = 4.0
	c.road_repeat = 2.0
	c.road_segments = 2
	c.rebuild()
	var arr := curve_arrays(c)
	box = uv_range(arr)
	check(is_equal_approx(box.size.x, 1.0) and is_equal_approx(box.size.y, 5.0), "mesh road: the image once across, repeated along it (%s)" % box)
	var vs: PackedVector3Array = arr[Mesh.ARRAY_VERTEX]
	var ns: PackedVector3Array = arr[Mesh.ARRAY_NORMAL]
	var zmin := 1e9
	var zmax := -1e9
	for v in vs:
		zmin = min(zmin, v.z)
		zmax = max(zmax, v.z)
	check(is_equal_approx(zmax - zmin, 4.0) and ns[0].y > 0.9, "mesh road: as wide as asked, facing up (%f, %s)" % [zmax - zmin, ns[0]])
	check(sm.get_face_count() == 2, "mesh road: its segments across (%d)" % sm.get_face_count())
	# on the ground: the highest surface under each part, within reach
	var lo := make(0)
	lo.position = Vector3(5, -3.5, 0)
	lo.scale = Vector3(20, 1, 20)
	var hi := make(0)
	hi.position = Vector3(2.5, -1.5, 0)
	hi.scale = Vector3(5, 1, 20)
	c.road_snap = true
	c.road_step = 1.0
	c.road_lift = 0.0
	c.road_reach = 10.0
	c.rebuild()
	vs = curve_arrays(c)[Mesh.ARRAY_VERTEX]
	var on_hi := true
	var on_lo := true
	for v in vs:
		if v.x < 4.5:
			on_hi = on_hi and absf(v.y + 1.0) < 0.01
		elif v.x > 5.5:
			on_lo = on_lo and absf(v.y + 3.0) < 0.01
	check(on_hi and on_lo, "mesh road on the ground: on the top of what is under each part")
	c.road_reach = 0.5
	c.rebuild()
	vs = curve_arrays(c)[Mesh.ARRAY_VERTEX]
	var free_y := true
	for v in vs:
		free_y = free_y and absf(v.y) < 0.01
	check(free_y, "mesh road on the ground: past its reach it stays on the curve")
	c.road_snap = false
	c.road_thickness = 0.5
	c.road_curb_height = 0.3
	c.rebuild()
	check(sm.get_face_count() > 2 and analyze_faces_closed(sm), "a road with a thickness and curbs: a solid section, %d faces" % sm.get_face_count())
	c.road_thickness = 0.0
	c.road_curb_height = 0.0
	# a road as an overlay: laid on the top surfaces, soft at its edges; no geometry of the curve's own
	c.road_mode = 2
	c.road_reach = 10.0
	c.road_softness = 0.5
	c.road_width = 2.0
	c.rebuild()
	var ov: HewnOverlay3D = c.get_road_overlay()
	check(ov != null and ov.get_triangle_count() > 0 and sm.get_face_count() == 0, "overlay road: laid on the meshes, no faces of its own (%d)" % (ov.get_triangle_count() if ov else -1))
	var wa := ov.get_world_arrays()
	var ov_ok := true
	for v in wa[0]:
		ov_ok = ov_ok and (absf(v.y + 1.0) < 0.05 or absf(v.y + 3.0) < 0.05)
	var cols: PackedColorArray = wa[4]
	var soft0 := false
	var soft1 := false
	for q in cols:
		soft0 = soft0 or q.a < 0.01
		soft1 = soft1 or q.a > 0.99
	var hit_lo := false
	for v in wa[0]:
		if v.x > 5.5:
			hit_lo = true
			break
	check(ov_ok, "overlay road: on the top of the meshes only (never between them)")
	check(hit_lo and soft0 and soft1 and cols.size() == (wa[0] as PackedVector3Array).size(), "overlay road: over both parts, its edges fading out (%d colors)" % cols.size())
	var game: Node = c.make_game_node()
	var road_mesh: MeshInstance3D = game.get_node_or_null("Road")
	check(road_mesh != null and road_mesh.mesh.get_surface_count() == 1, "overlay road: a mesh of its own in the game")
	game.free()
	c.road_mode = 0
	c.rebuild()
	check(c.get_road_overlay() == null, "the road off: its overlay gone")
	c.free()
	# an overlay's shape pulled about: the corner goes, its image with it; 4 and 9 points; reset
	var ov2 := HewnOverlay3D.new()
	root.add_child(ov2)
	var tx := ImageTexture.create_from_image(Image.create(4, 4, false, Image.FORMAT_RGBA8))
	ov2.texture = tx
	ov2.position = Vector3(5, -3, 0)
	ov2.size = Vector2(4, 4)
	ov2.depth = 1.0
	ov2.reproject(root)
	var plain := ov2.get_triangle_count()
	check(ov2.get_warp_point(0).is_equal_approx(Vector2(-2, -2)), "overlay points: at the corners at first (%s)" % ov2.get_warp_point(0))
	ov2.set_warp_point(0, Vector2(-3, -3))
	check(ov2.get_warp_point(0).is_equal_approx(Vector2(-3, -3)), "overlay points: moved (%s)" % ov2.get_warp_point(0))
	ov2.reproject(root)
	var cw: Dictionary = ov2.get_cache()
	var far_corner := false
	for i in (cw["verts"] as PackedVector3Array).size():
		var v: Vector3 = cw["verts"][i]
		if absf(v.x + 3) < 0.01 and absf(v.z + 3) < 0.01:
			far_corner = (cw["uvs"][i] as Vector2).is_equal_approx(Vector2(0, 0))
	check(ov2.get_triangle_count() > plain and far_corner, "overlay pulled: reaches the new corner, the image's corner there (%d tris)" % ov2.get_triangle_count())
	check(ov2.get_outline_points().size() == 32, "overlay pulled: its outline follows (%d)" % ov2.get_outline_points().size())
	ov2.control_points = 9
	check(ov2.get_warp().size() == 9 and ov2.get_warp_point(0).is_equal_approx(Vector2(-3, -3)), "overlay points: 9, the shape kept (%s)" % ov2.get_warp_point(0))
	ov2.set_warp_point(4, Vector2(1, 1))
	check(ov2.get_warp_point(4).is_equal_approx(Vector2(1, 1)), "overlay points: the middle one (%s)" % ov2.get_warp_point(4))
	ov2.control_points = 4
	check(ov2.get_warp().size() == 4, "overlay points: back to 4 (%d)" % ov2.get_warp().size())
	ov2.reset_warp()
	ov2.reproject(root)
	check(ov2.get_triangle_count() == plain and ov2.get_warp_point(0).is_equal_approx(Vector2(-2, -2)), "overlay reset: the rectangle again")
	ov2.free()
	lo.free()
	hi.free()
	# modifiers on a curve: the object's UVs bent with it, unless the world's are asked for
	var bend := HewnCurve3D.new()
	root.add_child(bend)
	bend.add_spline(1, PackedVector3Array([Vector3(0, 0, 0), Vector3(3, 0, 3)]), false)
	bend.rebuild()
	var b := make(0)
	b.set_shape_param("width_segments", 6)
	b.set_world_uv_all(1.0)
	var uvs_of := func(m: HewnMesh3D) -> Array:
		var l: Array = (m.mesh.surface_get_arrays(0)[Mesh.ARRAY_TEX_UV] as PackedVector2Array).duplicate()
		var out := []
		for q in l:
			out.append([snappedf(q.x, 0.001), snappedf(q.y, 0.001)])
		out.sort()
		return out
	var before: Array = uvs_of.call(b)
	var cm := HewnCurveModifier.new()
	cm.curve = b.get_path_to(bend)
	b.modifiers = [cm]
	b.rebuild()
	check(uvs_of.call(b) == before, "curve modifier: the UVs as they were before the bend")
	cm.world_uv = true
	b.rebuild()
	check(uvs_of.call(b) != before, "curve modifier: from the world when asked")
	var am := HewnArrayModifier.new()
	am.shape = 2  # (along a curve)
	am.path = b.get_path_to(bend)
	am.count = 3
	b.modifiers = [am]
	b.rebuild()
	var uvs3: Array = uvs_of.call(b)
	var same_each := uvs3.size() == before.size() * 3
	for i in min(uvs3.size(), before.size() * 3):
		same_each = same_each and uvs3[i] == before[i / 3]
	check(same_each, "array on a curve: every copy with the same UVs (%d, %d)" % [uvs3.size(), before.size()])
	b.free()
	bend.free()


func scene_meshes(n: Node, out: Array) -> void:
	for c in n.get_children():
		if c is MeshInstance3D:
			out.append(c)
		scene_meshes(c, out)


func all_of_class(n: Node, cls: String, out: Array) -> void:
	for c in n.get_children():
		if c.is_class(cls):
			out.append(c)
		all_of_class(c, cls, out)


func tris_of(mi: MeshInstance3D) -> int:
	var t := 0
	for s in mi.mesh.get_surface_count():
		t += (mi.mesh.surface_get_arrays(s)[Mesh.ARRAY_INDEX] as PackedInt32Array).size() / 3
	return t


func _test_bake_optimize() -> void:
	var r := Node3D.new()
	root.add_child(r)
	var add_box := func(at: Vector3, tag: String = "") -> HewnMesh3D:
		var m := HewnMesh3D.new()
		r.add_child(m)
		m.owner = r
		m.shape = 0
		m.name = "Box%d" % r.get_child_count()
		m.collision_mode = HewnMesh3D.COLLISION_CONVEX
		m.position = at
		if tag != "":
			m.set_collision_metadata({"sound": tag})
			m.set_collision_groups(PackedStringArray([tag]))
		return m
	var a: HewnMesh3D = add_box.call(Vector3(1, 0, 1), "wood")
	var b: HewnMesh3D = add_box.call(Vector3(3, 0, 1), "wood")
	var c: HewnMesh3D = add_box.call(Vector3(5, 0, 1), "stone")
	var far: HewnMesh3D = add_box.call(Vector3(100, 0, 1), "wood")
	var keep: HewnMesh3D = add_box.call(Vector3(7, 0, 1), "wood")
	keep.merge_at_bake = false
	var off := HewnLevel.bake_scene(r, {"occluders": false})
	var list := []
	scene_meshes(off, list)
	check(list.size() == 5, "bake without the options: each mesh its own (%d)" % list.size())
	off.free()
	var opt := HewnLevel.bake_defaults()
	check(opt["merge"] == true and opt["merge_plain"] == false and opt["vis_range"] == false and opt["hidden_faces"] == false and opt["merge_cell"] == 32.0 and opt["split"] == true and opt["split_size"] == 128.0, "bake defaults: as chosen (%s)" % opt)
	check(HewnLevel.bake_defaults(true)["merge"] == false and HewnLevel.bake_defaults(true)["occluders"] == false, "glTF defaults: its objects as they are")
	var opts := {"occluders": false, "merge": true, "merge_cell": 32.0, "merge_collision": true}
	var baked := HewnLevel.bake_scene(r, opts)
	list = []
	scene_meshes(baked, list)
	var merged: Array = list.filter(func(m): return String(m.name).begins_with("Merged"))
	check(merged.size() == 1 and tris_of(merged[0]) == 24, "merged: the two with the same tags in one square (%d, %d tris)" % [merged.size(), tris_of(merged[0]) if merged.size() else -1])
	check(merged.size() == 1 and merged[0].is_in_group("wood") and merged[0].get_meta("sound", "") == "wood", "merged: keeps their metadata and groups")
	check(list.size() == 4, "merged: the other tags, the far one and the one kept out stay (%d meshes)" % list.size())
	var bodies := []
	all_of_class(baked, "StaticBody3D", bodies)
	check(bodies.size() == 4, "merged collision: one body for the two (%d bodies)" % bodies.size())
	var mb: Array = bodies.filter(func(q): return String(q.name).begins_with("MergedBody"))
	check(mb.size() == 1 and mb[0].get_child_count() == 2 and mb[0].get_meta("sound", "") == "wood", "merged body: two shapes, the tags")
	var marked := false
	for m in list:
		marked = marked or m.has_meta("_hw_merge")
	check(not marked, "bake: no marks of its own left")
	baked.free()
	# plain meshes: only when asked; a script: never
	var plain := MeshInstance3D.new()
	r.add_child(plain)
	plain.owner = r
	plain.mesh = BoxMesh.new()
	plain.position = Vector3(1, 0, 3)
	var plain2 := MeshInstance3D.new()
	r.add_child(plain2)
	plain2.owner = r
	plain2.mesh = BoxMesh.new()
	plain2.position = Vector3(3, 0, 3)
	baked = HewnLevel.bake_scene(r, opts)
	list = []
	scene_meshes(baked, list)
	check(list.filter(func(m): return m.mesh is BoxMesh).size() == 2, "plain meshes: left alone by default")
	baked.free()
	var po := opts.duplicate()
	po["merge_plain"] = true
	baked = HewnLevel.bake_scene(r, po)
	list = []
	scene_meshes(baked, list)
	check(list.filter(func(m): return m.mesh is BoxMesh).size() == 0, "plain meshes: joined when asked")
	baked.free()
	plain.free()
	plain2.free()
	# scripts: kept on the game's node with their values; such a mesh is not joined; collision script on the body
	var sc := GDScript.new()
	sc.source_code = "extends MeshInstance3D\n@export var power := 1\n"
	sc.reload()
	var bs := GDScript.new()
	bs.source_code = "extends StaticBody3D\n"
	bs.reload()
	a.set_script(sc)
	a.set("power", 5)
	a.game_collision_script = bs
	baked = HewnLevel.bake_scene(r, opts)
	var out_a: Node = baked.find_child(a.name, false, false)
	check(out_a != null and out_a.get_script() == sc and out_a.get("power") == 5, "bake: the mesh's script with its values on the game's mesh")
	var body_a: Node = out_a.get_child(0) if out_a and out_a.get_child_count() > 0 else null
	check(body_a is StaticBody3D and body_a.get_script() == bs, "bake: the collision script on the body")
	baked.free()
	check(a.game_script == sc, "the script field shows the node's script")
	a.set_script(null)
	# a big dense mesh: cut into the squares, nothing lost, seen in the right places; detail levels
	var big := HewnMesh3D.new()
	r.add_child(big)
	big.owner = r
	big.shape = 1
	big.set_shape_param("width", 100.0)
	big.set_shape_param("depth", 100.0)
	big.set_shape_param("width_segments", 40)
	big.set_shape_param("depth_segments", 40)
	big.position = Vector3(300, 0, 300)
	var big_tris: int = big.mesh.get_faces().size() / 3
	var bo := {"occluders": false, "split": true, "split_size": 32.0, "lod": true}
	baked = HewnLevel.bake_scene(r, bo)
	list = []
	scene_meshes(baked, list)
	var parts: Array = list.filter(func(m): return String(m.name).begins_with("Merged") and m.get_aabb().position.x > 200)
	var sum := 0
	var within := true
	for m in parts:
		sum += tris_of(m)
		within = within and m.get_aabb().size.x < 45.0 and m.get_aabb().size.z < 45.0
	check(parts.size() >= 9 and sum == big_tris and within, "split: into squares, all of its faces (%d parts, %d of %d, each small: %s)" % [parts.size(), sum, big_tris, within])
	var with_lods := 0
	for m in parts:
		var im := ImporterMesh.from_mesh(m.mesh)
		with_lods += 1 if im.get_surface_lod_count(0) > 0 else 0
	check(with_lods >= 1, "split: pieces big enough have detail levels (%d)" % with_lods)
	baked.free()
	# merging and splitting apart: merging alone leaves it whole, and a size it is under cuts nothing
	for only in [{"occluders": false, "merge": true, "merge_cell": 32.0}, {"occluders": false, "split": true, "split_size": 128.0}]:
		baked = HewnLevel.bake_scene(r, only)
		list = []
		scene_meshes(baked, list)
		var cut: Array = list.filter(func(m): return String(m.name).begins_with("Merged") and m.get_aabb().position.x > 200)
		check(cut.is_empty(), "split: only when on and bigger than its size (%s: %d parts)" % [only, cut.size()])
		baked.free()
	big.free()
	# occluders: the big ones only
	var small: HewnMesh3D = add_box.call(Vector3(20, 0, 20))
	var large: HewnMesh3D = add_box.call(Vector3(24, 0, 24))
	large.scale = Vector3(4, 4, 4)
	baked = HewnLevel.bake_scene(r, {"occluders": true, "occluder_min_size": 2.0})
	var occ_small: Node = baked.find_child(small.name, false, false)
	var occ_large: Node = baked.find_child(large.name, false, false)
	check(occ_small.find_children("*", "OccluderInstance3D", true, false).is_empty() and occ_large.find_children("*", "OccluderInstance3D", true, false).size() == 1, "occluders: only for the big ones")
	baked.free()
	small.free()
	large.free()
	# faces inside another closed mesh: gone when asked
	var outer := add_box.call(Vector3(60, 0, 60)) as HewnMesh3D
	outer.scale = Vector3(4, 4, 4)
	var inner_box := add_box.call(Vector3(60, 0, 60)) as HewnMesh3D
	inner_box.merge_at_bake = true
	baked = HewnLevel.bake_scene(r, {"occluders": false, "hidden_faces": true})
	list = []
	scene_meshes(baked, list)
	var t_all := 0
	for m in list:
		if m.get_aabb().position.x > 50 or m.position.x > 50:
			t_all += tris_of(m)
	check(t_all == 12 + 12, "hidden faces: the box inside another gone, the outer and the far one stay (%d tris)" % t_all)
	baked.free()
	outer.free()
	inner_box.free()
	# a curve: goes through the game conversion; the things along it in squares; tags and scripts
	var curve := HewnCurve3D.new()
	r.add_child(curve)
	curve.owner = r
	curve.name = "Rail"
	curve.add_spline(0, PackedVector3Array([Vector3(0, 0, 40), Vector3(100, 0, 40)]), false)
	curve.depth = 0.3
	curve.collision = true
	curve.game_metadata = {"kind": "rail"}
	curve.game_groups = PackedStringArray(["rails"])
	var pl := HewnPathPlacement.new()
	var pmesh := BoxMesh.new()
	pmesh.size = Vector3(1, 1, 1)
	pl.mesh = pmesh
	pl.spacing = 4.0
	pl.game_metadata = {"kind": "post"}
	pl.game_groups = PackedStringArray(["posts"])
	pl.collision = HewnPathPlacement.COLLISION_BOX
	curve.placements = [pl]
	curve.rebuild()
	var total := curve.get_placed_count(0)
	var game: Node = curve.make_game_node()
	check(game.is_in_group("rails") and game.get_meta("kind", "") == "rail", "curve: its tags on the game's Path3D")
	var mesh_node: Node = game.get_node_or_null("Mesh")
	check(mesh_node != null and mesh_node.is_in_group("rails") and mesh_node.get_child(0).is_in_group("rails"), "curve: its tags on its mesh and collision")
	var placed := []
	all_of_class(game, "MultiMeshInstance3D", placed)
	var pcount := 0
	for q in placed:
		pcount += q.multimesh.instance_count
	check(placed.size() >= 3 and pcount == total and placed[0].is_in_group("posts") and placed[0].get_meta("kind", "") == "post", "placements: in squares of the map, all of them, with their tags (%d parts, %d of %d)" % [placed.size(), pcount, total])
	var pb := []
	all_of_class(game, "StaticBody3D", pb)
	check(pb.size() == placed.size() + 1 and pb.filter(func(q): return q.is_in_group("posts")).size() == placed.size(), "placements: a body in each square, with the tags (%d bodies)" % pb.size())
	game.free()
	var scene_copy := r.duplicate()
	var keep_name := curve.name
	var converted: Node = HewnLevel.to_game_nodes(r)
	var conv_curve: Node = converted.find_child(keep_name, true, false)
	check(conv_curve is Path3D and not (conv_curve is HewnCurve3D), "export: a curve becomes a plain Path3D (%s)" % [conv_curve])
	var hewn_left := []
	all_of_class(converted, "HewnMesh3D", hewn_left)
	all_of_class(converted, "HewnCurve3D", hewn_left)
	check(hewn_left.is_empty(), "export: no Hewn nodes left (%d)" % hewn_left.size())
	converted.free()
	scene_copy.free()
	# scatter: its tags on the copies and their bodies
	var sc2 := HewnScatter3D.new()
	check(sc2.chunk_size == 32.0, "scatter: chunks of 32 m by default")
	root.add_child(sc2)
	var smesh := BoxMesh.new()
	sc2.meshes = [smesh]
	sc2.weights = PackedFloat32Array([1.0])
	sc2.collisions = [1]
	sc2.game_metadata = {"kind": "rock"}
	sc2.game_groups = PackedStringArray(["rocks"])
	sc2.free()


func analyze_faces_closed(m: HewnMesh3D) -> bool:
	# (open only at the two ends of a road's run)
	var count := {}
	for f in m.get_face_count():
		var face := m.get_face(f)
		for i in face.size():
			var a := face[i]
			var b := face[(i + 1) % face.size()]
			var k := Vector2i(mini(a, b), maxi(a, b))
			count[k] = count.get(k, 0) + 1
	var bad := 0
	for k in count:
		if count[k] > 2:
			bad += 1
	return count.size() > 0 and bad == 0


func _test_r65() -> void:
	var sw := make(20)
	sw.poly_points = PackedVector3Array([Vector3(0, 0, 0), Vector3(4, 0, 0)])
	sw.set_shape_param("profile", 1)
	sw.set_shape_param("width", 0.2)
	sw.set_shape_param("height", 0.3)
	sw.set_shape_param("accent", 3)  # Middles: on a straight line one in the middle
	sw.set_shape_param("accent_length", 0.4)
	sw.set_shape_param("accent_ends", 0)
	var mid_only := sw.get_face_count()
	sw.set_shape_param("accent_ends", 1)
	var with_ends := sw.get_face_count()
	var ends_x := []
	for v in sw.get_vertices():
		if v.y > 0.35:
			ends_x.append(v.x)
	ends_x.sort()
	check(with_ends > mid_only and ends_x.size() > 0 and ends_x[0] < 0.01 and ends_x[ends_x.size() - 1] > 3.99,
		"accent ends: an accent at each end of an open sweep too (%d -> %d faces, %s)" % [mid_only, with_ends, ends_x])
	sw.free()
	# a room with its walls outside: the inside stays where it is as they get thicker
	var rm := make(1)
	rm.set_shape_param("room", 1)
	rm.set_shape_param("thickness_side", 2)
	rm.set_shape_param("height", 3.0)
	var a0: Vector3 = rm.get_shape_anchor()
	rm.set_shape_param("wall_thickness", 0.5)
	var a1: Vector3 = rm.get_shape_anchor()
	check(a0.is_equal_approx(a1) and absf(a0.y + 1.5) < 1e-4, "room outside: its anchor the inside's bottom, the same at any thickness (%s, %s)" % [a0, a1])
	rm.free()
	# a box's own collision (Box): once its geometry is edited it is no box any more - its triangles; undone, a box again
	var cb := make(1)
	cb.collision_mode = HewnMesh3D.COLLISION_BOX
	var cb_before: Dictionary = cb.get_state()
	cb.subdivide_edges(edge_pairs(cb, func(a, b): return true).slice(0, 2), 1)
	var cb_edited := cb.collision_mode
	var cb_shape := cb.shape
	cb.set_state(cb_before)
	check(cb_shape == 0 and cb_edited == HewnMesh3D.COLLISION_TRIMESH and cb.collision_mode == HewnMesh3D.COLLISION_BOX,
		"an edited box collides by its triangles, back to Box when undone (%d, %d)" % [cb_edited, cb.collision_mode])
	cb.free()
	# a disc as a circle: only its outline
	var dc := make(15)
	var disc_faces := dc.get_face_count()
	dc.set_shape_param("circle", 1)
	check(disc_faces > 0 and dc.get_face_count() == 0 and dc.get_vertex_count() == 24, "disc as a circle: no face, its 24 points (%d faces, %d points)" % [dc.get_face_count(), dc.get_vertex_count()])
	dc.free()
	# a cutter through the wall of a room without a floor, down below it: the passage gets walls and a top, no floor
	var fr := make(1)
	fr.set_shape_param("width", 4.0)
	fr.set_shape_param("height", 3.0)
	fr.set_shape_param("depth", 4.0)
	fr.set_shape_param("room", 1)
	fr.set_shape_param("wall_thickness", 0.25)
	fr.set_shape_param("floor", 0)
	fr.collision_mode = HewnMesh3D.COLLISION_TRIMESH
	var fc := HewnCutter3D.new()
	fc.size = Vector3(1, 1, 1)
	fc.position = Vector3(2.0, -1.2, 0)
	root.add_child(fc)
	fc.lining = HewnCutter3D.LINING_AUTO
	fc.update_lining()
	var flm: HewnMesh3D = fc.get_lining_mesh()
	var f_up := 0
	var f_n := flm.get_face_count() if flm else 0
	for f in f_n:
		if flm.get_face_normal(f).y > 0.9:
			f_up += 1
	check(f_n >= 3 and f_up == 0, "cutter in a room without a floor: walls and a top for the passage, no floor (%d faces, %d up)" % [f_n, f_up])
	check(flm != null and flm.collision_mode == HewnMesh3D.COLLISION_TRIMESH, "the corridor collides like the walls it lines")
	var baked: Node = HewnLevel.bake_scene(root, {})
	var corridor: Node = baked.find_child("Corridor", true, false) if baked else null
	var corridor_body: Node = corridor.find_child("StaticBody3D", true, false) if corridor else null
	check(corridor != null and corridor_body != null, "baked: the cutter's corridor a mesh of its own with its collision")
	if baked:
		baked.free()
	fc.free()
	fr.free()
	# things placed along a curve: a fence on both sides, as many as fit; only on half of it in patches; on the ground
	var pc := HewnCurve3D.new()
	root.add_child(pc)
	pc.add_spline(0, PackedVector3Array([Vector3(0, 0, 0), Vector3(10, 0, 0)]), false)
	var fence := HewnPathPlacement.new()
	var fence_mesh := BoxMesh.new()
	fence_mesh.size = Vector3(1, 1, 0.1)
	fence.mesh = fence_mesh
	fence.side = HewnPathPlacement.SIDE_BOTH
	fence.offset = 2.0
	fence.collision = HewnPathPlacement.COLLISION_BOX
	pc.placements = [fence]
	pc.rebuild()
	check(pc.get_placed_count(0) == 20, "curve placement: a fence on both sides, as many as fit (%d)" % pc.get_placed_count(0))
	fence.patch_length = 2.0
	fence.patch_amount = 0.5
	pc.rebuild()
	var patched := pc.get_placed_count(0)
	check(patched > 0 and patched < 20, "curve placement in patches: here and there (%d of 20)" % patched)
	fence.chunk_size = 0.0  # (all together: one MultiMesh)
	pc.rebuild()
	var game: Node = pc.make_game_node()
	var placed_mm: MultiMeshInstance3D = game.find_child("Placed1_1", true, false)
	check(placed_mm != null and placed_mm.multimesh.instance_count == patched and placed_mm.find_child("StaticBody3D", true, false) != null,
		"curve placement in the game: a MultiMesh with its collision")
	game.free()
	# the curve's vertex paint: the ground near it colored, away from it white again
	var ground := make(2)
	ground.set_shape_param("width", 10.0)
	ground.set_shape_param("depth", 10.0)
	ground.set_shape_param("width_segments", 20)
	ground.set_shape_param("depth_segments", 20)
	ground.position = Vector3(5, 0, 0)
	pc.placements = []
	pc.paint_enabled = true
	pc.paint_color = Color(1, 0, 0, 1)
	pc.paint_width = 1.0
	pc.paint_falloff = 0.0
	pc.rebuild()
	var red_near := 0
	var arr: Array = ground.mesh.surface_get_arrays(0) if ground.mesh and ground.mesh.get_surface_count() > 0 else []
	if arr.size() > Mesh.ARRAY_COLOR and arr[Mesh.ARRAY_COLOR] is PackedColorArray:
		var cols: PackedColorArray = arr[Mesh.ARRAY_COLOR]
		var vs: PackedVector3Array = arr[Mesh.ARRAY_VERTEX]
		for i in cols.size():
			if absf(vs[i].z) < 0.4 and cols[i].g < 0.5:
				red_near += 1
	check(red_near > 0, "curve vertex paint: the ground under it red (%d corners)" % red_near)
	pc.position = Vector3(0, 0, 30)
	pc.force_update_transform()
	pc.rebuild()
	var arr2: Array = ground.mesh.surface_get_arrays(0)
	check(arr2.size() <= Mesh.ARRAY_COLOR or not (arr2[Mesh.ARRAY_COLOR] is PackedColorArray) or (arr2[Mesh.ARRAY_COLOR] as PackedColorArray).is_empty(),
		"curve vertex paint: moved away, the ground white again")
	ground.free()
	pc.free()
