# Real Omni Engine Editor — UX specification and implementation status

## Product direction
Real Omni Engine's editor is a dark, dockable desktop-style workspace inspired by the information hierarchy and interaction patterns of Unity and Unreal Editor. The viewport is the primary work surface; supporting panels stay discoverable without competing for attention.

## Workspace layout
- **Top menu and toolbar:** File/Edit/Create/Assets/Window/Help, transform modes, primitive creation, import, save, and Play/Pause/Stop.
- **Hierarchy:** searchable scene object list, selection synchronization, object count, and quick add/import access.
- **Scene viewport:** dominant 3D canvas, scene tab, perspective indicator, grid/axes, orbit/pan/zoom, transform gizmos, selection and focus.
- **Inspector:** contextual object name, transform values, and object information.
- **Project:** searchable asset browser with tile/list modes and drag-and-drop placement.
- **Console:** timestamped information, warning, and error messages.
- **AI Assistant:** a deliberately local-only placeholder panel, isolated behind a small provider interface.

## AI integration boundary (placeholder only)
The current assistant is **not an AI**. It makes no network requests, loads no model, reads no project files, and cannot operate the editor. It only echoes user input as `You typed: <message>`. The `assistantProvider.sendMessage(message)` boundary is intentionally small so a real provider can be added later without coupling chat presentation to a specific model or vendor. No real AI implementation is part of this milestone.

## Implemented editor workflows
- Import GLB, glTF and FBX using Three.js GLTFLoader and FBXLoader from the toolbar or drag-and-drop.
- Add Cube, Sphere, Plane and Empty Object.
- Select objects in the viewport or Hierarchy, rename, transform, focus, and delete.
- Resize left/right docks and the Project/Console panel with draggable splitters.
- Drag an imported Project asset into the viewport to create another scene instance.
- Project asset search, tile/list view, Console, Play/Pause/Stop preview state and scene-layout JSON export.
- Keyboard shortcuts: Q/W/E/R for select/move/rotate/scale, F to frame, Delete to remove, Ctrl/Cmd+S to export.
- AI Assistant tab provides a local echo-only UI demonstration and explicitly indicates that no model is connected.

## Automated visual evidence
The GitHub Actions workflow launches the browser editor with Playwright and uploads PNGs as the `real-omni-editor-ui-png` workflow artifact:
- `editor-workspace.png` — full desktop workspace.
- `ai-placeholder.png` — assistant panel and local echo behavior.
- `editor-compact.png` — compact desktop layout.

## Native integration boundary and limitations
The editor scene pane's primary rendering is the native embedded viewport:
Metal on macOS, a Vulkan child window on Windows/Linux-X11. When embedding
succeeds, the Three.js picture is hidden. Three.js remains as the labeled
fallback preview where embedding is unavailable (for example Linux/Wayland
or a build without the Vulkan SDK), and for model loading (GLTF/FBX
loaders) and gizmo/orbit interaction underneath the native picture. The
editor also calls the native C++ scene, importer and renderer through the
Tauri shell. Real editor screens are still unverified on every platform.
The assistant is a static local echo placeholder, not an AI feature.
