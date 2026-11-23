# Real Omni Engine — Agent Instructions

## Project direction
- The active engine direction is native C++20. Do not add new Rust dependencies or expand `roe-rust/` unless the owner explicitly reverses this decision.
- Treat `legacy/` as the existing C++ source of reusable implementation, not as disposable sample code. Preserve it while evaluating and promoting its working parts.
- Do not rewrite the engine from scratch. Inspect existing headers, implementations, build files, and call sites before changing architecture.
- Keep the engine focused on a lightweight, capable 2D/3D game engine.

## Required engineering behavior
- Make changes in a dedicated branch and open a pull request; never push engine changes directly to `main`.
- Do not delete, rename, or overwrite existing project assets without a clear technical reason.
- Do not add generated binaries, build directories, caches, temporary files, or unrelated documentation to commits.
- Prefer complete, coherent implementations over placeholder code, fake loaders, demo-only behavior, or claims that unimplemented features work.
- Keep public API changes explicit and update all affected declarations, implementations, and tests together.
- Use CMake and C++20 for native engine code.
- Add or update tests for behavior changes. Run the relevant configure, build, and test commands when the environment permits.
- If a test cannot be run, state exactly why. Never claim an unrun test passed.
- Report verified facts separately from assumptions and proposed work.

## Current repository facts
- The root README currently describes `roe-rust/` as the formal implementation and `legacy/` as archived assets. That documentation is historical and must not be treated as proof that the C++ code is complete.
- `legacy/CMakeLists.txt` currently builds only `legacy/core/src/roe_core.cpp`.
- `legacy/core/include/roe_api.h` declares the actor/physics C API.
- `legacy/omni/` contains an early C++ Omniscript compiler/runtime prototype. It is not yet a verified production compiler.
- The C++ source must be audited before any claim of feature completeness.

## Pull request expectations
- Keep each PR focused and reviewable.
- Explain changed files, design decisions, tests run, tests not run, and known limitations.
- Do not merge PRs automatically.
