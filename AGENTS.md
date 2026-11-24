# Real Omni Engine — Agent Instructions

## Project direction
- The active engine is native C++20. Do not reintroduce Rust or create another Rust engine tree.
- The active source of truth is the repository-root `CMakeLists.txt` and the `engine/` tree.
- `legacy/` contains historical prototypes. Preserve useful material there until its replacement is implemented and verified.
- Keep the engine lightweight while building a capable 2D/3D runtime.

## Structure
- `engine/core/`: lifecycle, public API, foundational runtime
- `engine/scene/`: scenes, transforms, hierarchy
- `engine/ecs/`: entities and components
- `engine/renderer/`: graphics abstraction and rendering backends
- `engine/physics/`: collision and simulation
- `engine/assets/`: import, resource ownership, and asset metadata
- `engine/scripting/`: Omniscript runtime and engine bindings
- `engine/tests/`: native tests
- `editor/`: editor application
- `platform/`: OS and window/input backends

Create module directories when real source is added; do not fill the repository with empty placeholders.

## Required engineering behavior
- Make changes in a dedicated branch and open a pull request; never push engine changes directly to `main`.
- Do not delete, rename, or overwrite existing project assets without a clear technical reason.
- Do not commit generated binaries, build directories, caches, temporary files, or unrelated documentation.
- Prefer coherent implementations over placeholders, fake loaders, or demo-only behavior.
- Update public APIs, implementations, and tests together.
- Use CMake and C++20 for native engine code.
- Run configure, build, and tests when possible. State exactly what was and was not verified.
- Separate verified facts from assumptions and planned work.

## Pull request expectations
- Keep changes reviewable.
- Explain changed files, design decisions, tests, limitations, and any unverified behavior.
- Do not merge pull requests automatically.
