# Real Omni Engine

**Less Bloat. More Graphics.**

Real Omni Engine (ROE) is a lightweight, extensible 2D/3D engine developed primarily in **C++20**.

## Active codebase

- `engine/core/` — native engine API and core runtime
- `engine/scene/` — scene and transform system (being built)
- `engine/ecs/` — entity/component architecture (being built)
- `engine/renderer/` — rendering backend (planned)
- `engine/physics/` — physics systems (planned)
- `engine/assets/` — asset pipeline (planned)
- `engine/scripting/` — Omniscript integration (planned)
- `engine/tests/` — native regression tests
- `editor/` — editor application (planned)
- `platform/` — platform backends (planned)
- `legacy/` — preserved prototypes and historical experiments; not the active build target

## Build

Requirements: CMake 3.20+, a C++20 compiler, and Ninja (optional).

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

## Development rules

- Native engine development is C++20.
- Work on feature branches and submit pull requests; do not push directly to `main`.
- Keep generated build output and binaries out of version control.
- Preserve useful historical prototypes under `legacy/` until their replacements are verified.
