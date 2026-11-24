# Real Omni Engine Editor — UX direction

This is the target layout specification, informed by Unity and Unreal workflows without copying either product.

## Default workspace
- Top menu and toolbar: project/file actions, undo/redo, select/move/rotate/scale, snapping, Play/Pause/Stop.
- Left Hierarchy: searchable scene tree, parent/child indentation, visibility and lock toggles, add-entity menu.
- Center Scene/Game viewport: largest panel; perspective and orthographic views, grid, axis gizmo, selection outline and transform handles.
- Right Inspector: context-sensitive properties. Transform appears first; Mesh Renderer, Material, Camera and Light are grouped into collapsible sections.
- Bottom Project/Assets: folder tree, asset grid/list toggle, search, file type filters, import status and drag-and-drop model import.
- Bottom Console tab: errors, warnings, import reports and runtime logs.

## Interaction rules
1. Viewport selection and Hierarchy selection always stay synchronized.
2. Dragging a model from Project into Scene creates an entity hierarchy and mesh references.
3. Dropping .gltf, .glb or .fbx into Project starts an import with visible progress and a clear error path.
4. Inspector edits apply to the selected entity; invalid values are rejected with an explanation.
5. W/E/R select Move/Rotate/Scale; Q selects. F frames the selected object.
6. Play mode is visually distinct and never silently overwrites the edit-time scene.
7. Panels can be resized and reset. Essential actions remain available from menus, not only icons.

## Visual design
- Dark neutral workspace; restrained accent for selection and active tools.
- Clear panel headers, consistent spacing, readable labels and numeric fields.
- Avoid icon-only controls without tooltips, excessive borders and nested modal dialogs.
- Keep the viewport visually dominant; panels should not compete with it.
- Use beginner-friendly labels while preserving exact technical values.

## Implementation status
This is the target design. The current native C++ branch does not yet contain the interactive desktop editor shell, docking system, viewport gizmos or Play-mode UI. Those must be implemented and tested as editor features rather than represented as complete.
