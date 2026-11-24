# Real Omni Engine Editor — UX and implementation

The editor preview is a browser-based interaction prototype, kept separate from the native C++ runtime.

## Workspace
- Top toolbar: selection and transform tools, primitive creation, Play/Stop, save and import.
- Left Hierarchy: searchable scene object list with synchronized selection.
- Center Scene viewport: dominant 3D view with orbit/pan/zoom, grid, axis helper and transform gizmos.
- Right Inspector: editable object name and position/rotation/scale fields.
- Bottom Project: imported asset cards and search; Console: timestamped import and editor messages.

## Implemented preview workflows
- Import GLB, glTF and FBX using Three.js GLTFLoader and FBXLoader from the toolbar or drag-and-drop.
- Add Cube, Sphere, Plane and Empty Object.
- Select objects in the viewport or Hierarchy, rename, transform, focus, and delete.
- Resize the left/right docks and the Project/Console panel with draggable splitters.
- Drag an imported Project asset into the viewport to create another scene instance.
- Project asset search, Console, Play/Pause/Stop preview state and scene-layout JSON export.
- Keyboard shortcuts: Q/W/E/R for select/move/rotate/scale, F to frame, Delete to remove, Ctrl/Cmd+S to export.

## Integration boundary
This preview renders through Three.js WebGL and does not yet call the C++ Assimp importer or Vulkan renderer. The scene JSON export stores object names and transforms, not mesh payloads or portable asset paths. Play mode is a UI preview state, not native game execution. The browser preview is a functional UX and asset-import prototype, not the native editor.

The native C++ engine still needs indexed mesh/depth rendering, a window/swapchain, a native editor shell and a bridge between imported assets and GPU resources. The native editor should retain this interaction model while using the C++ scene, camera, importer and renderer APIs.
