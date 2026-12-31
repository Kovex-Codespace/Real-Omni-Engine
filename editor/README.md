# Real Omni Engine Editor

## Run as a desktop app (Tauri 2)

The intended user-facing editor is a Tauri desktop application. It uses the operating system's native WebView instead of shipping a bundled Chromium browser. On Windows, the WebView is WebView2 (Chromium-based); on macOS it is WKWebView; on Linux it is WebKitGTK.

Requirements:
- Node.js 20.19+ (Node 22 recommended)
- Rust stable toolchain
- Tauri 2 platform prerequisites: https://v2.tauri.app/start/prerequisites/

From this directory:

```sh
npm install
npm run tauri:dev
```

Create a production desktop bundle:

```sh
npm run tauri:build
```

Vite bundles the frontend and the local Three.js dependency into `dist/`; Tauri loads that optimized local bundle. The running desktop app does not fetch Three.js from a CDN. Three.js is the labeled fallback preview (shown only when the native embedded viewport is unavailable) plus model loading and gizmo/orbit interaction; the scene pane's primary rendering is the native embedded viewport (Metal on macOS, Vulkan child window on Windows/Linux-X11). The GitHub Actions browser screenshot job uses Chromium only in CI to render deterministic PNG artifacts; Chromium is not packaged into the desktop app.

## Home / Project Manager

The app starts at `index.html`, not the scene editor. Home currently provides:
- Recent project list, search and sorting
- New project dialog with 2D Game, 3D Game and Empty templates
- Open existing project folder (native Tauri folder picker)
- Browser-only preview mode for the CI screenshot and static web preview

In the Tauri desktop build, creating a project creates a real folder containing:
- `project.roe`
- `Assets/`
- `Scenes/`
- `Scripts/`
- `Scenes/Main.rsc` for the 2D and 3D starter templates

The Empty template intentionally omits a start scene. Project records are kept in the WebView's local storage for the current desktop profile.

The browser-only preview cannot write arbitrary project folders. It stores preview project entries in browser local storage and clearly labels that behavior. The folder chooser and real project creation require the Tauri desktop app.

## Current project template status

The project manifest and scene starter are created for each template. The engine now has a native 2D sprite foundation (scene component, save/reload, Vulkan sprite drawing); the 2D template is still a project/scene format starter and editor 2D authoring tools are not implemented yet. The 3D scene editor's primary rendering is the native embedded viewport (Metal on macOS, Vulkan child window on Windows/Linux-X11), connected to the C++ scene and renderer; Three.js remains only as the labeled fallback preview plus model loading and gizmo/orbit interaction. In the Tauri desktop app, Save Scene writes the current supported scene layout to `Scenes/Main.rsc`, and reopening the project restores primitive objects and transforms. Imported model files are not copied into `Assets/` yet; their references are saved, but the user must re-import those files after reopening. Browser preview exports a JSON file instead of writing into arbitrary folders.

## Native shell boundary

The Tauri Rust layer is intentionally small: it owns filesystem operations, project-folder dialogs and command dispatch. Engine/runtime behavior remains in C++20. Future engine and AI connections should use narrow command/provider interfaces rather than embedding engine logic in the frontend or Rust shell.

## CI screenshots

GitHub Actions builds the Vite frontend, launches a headless browser for visual regression evidence, and uploads the following PNGs as the `real-omni-editor-ui-png` artifact:
- `home-project-manager.png`
- `new-project-dialog.png`
- `editor-workspace.png`
- `ai-placeholder.png`

The AI Assistant remains an offline echo-only placeholder: it responds with `You typed: <message>`. No model, network request, project access, or automation is connected.
