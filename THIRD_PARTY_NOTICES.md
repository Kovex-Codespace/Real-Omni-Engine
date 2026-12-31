# Third-party notices

Real Omni Engine (ROE) itself is not covered by the licenses below. This file
records the main third-party components ROE builds on, so their copyright and
license notices travel with the source and with distributed builds.

Before a binary release, generate the complete notice list from the actual
build (including transitive dependencies of the editor) and ship it with the
binary. The list below covers the direct components known at the time of
writing; it is not a substitute for that release-time check.

## Three.js

- Used by: the editor's fallback preview and interaction layer (`editor/`,
  npm dependency `three` 0.160.0): the labeled preview shown only when the
  native embedded viewport (Metal on macOS, Vulkan child window on
  Windows/Linux-X11) is unavailable, plus model loading (GLTF/FBX loaders)
  and gizmo/orbit interaction. The editor scene pane's primary rendering
  is the native embedded viewport, not Three.js.
- License: MIT License.
- Copyright (c) 2010-2024 three.js authors.
- Project: https://threejs.org/

## Tauri

- Used by: editor desktop shell (`editor/src-tauri/`, `tauri` 2,
  `tauri-plugin-dialog` 2, `tauri-build` 2; `@tauri-apps/cli` 2 for builds).
- License: MIT License or Apache License 2.0, at the user's option.
- Copyright (c) 2017 - Present Tauri Contributors.
- Project: https://tauri.app/

## Assimp (Open Asset Import Library)

- Used by: optional model importing (glTF/GLB/FBX), when found at build time.
  Assimp is not vendored in this repository.
- License: BSD 3-Clause License.
- Copyright (c) 2006-2024, assimp team.
- Project: https://github.com/assimp/assimp

## GLFW

- Used by: native viewport window. Taken from the system when installed,
  otherwise downloaded as the pinned GLFW 3.4 release at build time. GLFW is
  not vendored in this repository.
- License: zlib/libpng License.
- Copyright (c) 2002-2006 Marcus Geelnard; Copyright (c) 2006-2019 Camilla
  Löwy.
- Project: https://www.glfw.org/

## Vulkan

- Used by: native rendering backend, through the Vulkan SDK / loader found at
  build time. Vulkan headers and loader are not vendored in this repository.
- License: Apache License 2.0 (Vulkan headers/loader components).
- Project: https://www.vulkan.org/

## Editor build and test tools (not shipped in the engine)

- Vite 6 — MIT License. https://vite.dev/
- Playwright 1.56.1 — Apache License 2.0. https://playwright.dev/
- Rust crates used by the editor shell (`serde`, `serde_json`, `chrono`,
  `cc`, and Tauri's transitive dependencies) — mostly MIT or Apache 2.0;
  confirm each crate at release time.

## License texts

The MIT, Apache 2.0, BSD 3-Clause, and zlib/libpng license texts are the
standard texts published by each project above. When ROE ships binaries,
include the full texts for every component actually included in that build.
