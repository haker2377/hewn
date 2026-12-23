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

## Interactive tools

- Use the [drag extrusion example](example_tool.gd) as your editor plugin script. Select faces, activate the tool on the left, then hold the left mouse button and drag vertically. Adjust the step in the header.
- Pass a `(camera, event) -> bool` handler to `register_tool()`. Return `true` for handled events. While an action is open the tool captures viewport input.
- Options include `enter` and `exit` callbacks, a `draw` callback receiving the camera and overlay, and a `parameters` Control for the header.
- Begin an action and call `track_mesh()` on press. Call `reset_preview()` before each motion edit and `commit_action()` on release.
- Escape, switching tools or disabling the plugin cancels an unfinished action.

## Modifiers

- Save the [shear example](example_modifier.gd) in your project. Add a `HewnShearExample` resource to the mesh's `Modifiers` array or call `mesh.add_modifier(HewnShearExample.new())`.
- The `_apply_mesh(mesh)` method receives a temporary copy of the geometry after preceding modifiers. Return `true` to accept changes or `false` to skip this result and prevent baking the stack.
- Never retain or parent the copy. Call `emit_changed()` after changing a parameter.
