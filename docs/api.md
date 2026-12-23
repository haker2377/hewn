# Extending Hewn

- Create an editor plugin in Godot's Project Settings and replace its script with the [example](example_plugin.gd).
- Enable Hewn and your plugin. Select a face and press Alt+F9 to extrude it by 0.25. The same command appears in the Face menu, the right-click menu and the left toolbar.
- Search for `HewnEditor` and `HewnMesh3D` in Godot's class reference for methods and signals.

## Interface

- Menu paths use English names in every locale. For example, `Face/Examples` creates a submenu and `Context` targets the right-click menu.
- Options include `icon`, `tooltip`, `visible`, `enabled` and `owner`. Conditions accept a boolean or a zero-argument callable.
- Commands bound to plugin methods are removed automatically. Pass `{"owner": self}` for anonymous callbacks.
- Attach a tab with `HewnEditor.add_tab("Example", panel, self)`. Hewn detaches it when the plugin exits. Call `panel.queue_free()` in `_exit_tree()`.

## Mesh edits

- Call `begin_action()` and then `track_mesh()` for each mesh before editing it. Finish with `commit_action()` or `cancel_action()` without awaiting.
- History includes mesh data and selection. Use Godot's undo manager for scene tree changes.
- `select_faces()`, `select_vertices()` and `select_edges()` replace the selection. Edges use a flat array of vertex index pairs.
- `set_vertex_positions(indices, positions)` changes local positions in a single rebuild.
