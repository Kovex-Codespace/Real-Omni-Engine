# Real Omni Engine — Agent Instructions

## Direction
- Active engine: native C++20. Do not reintroduce Rust.
- Source of truth: root CMake build and \`engine/\`.
- Fast Test is the minimum-hardware baseline and must always run with Omni-GI disabled.

## Structure
- \`engine/core/\`: lifecycle and foundational runtime
- \`engine/scene/\`: scenes, entities, transforms, hierarchy, components
- \`engine/config/\`: runtime profiles and capability requirements
- \`engine/ecs/\`: future optimized ECS storage and scheduling
- \`engine/renderer/\`: graphics abstraction and backends
- \`engine/physics/\`: collision and simulation
- \`engine/assets/\`: import and resource management
- \`engine/scripting/\`: Omni Script prototypes (transpiler/runtime samples; not wired into the build yet)
- \`engine/tests/\`: native tests
- \`editor/\`: editor application
- \`platform/\`: OS bridge prototypes (Apple/Android/Web/C#; not wired into the build yet). Bridges stay outside the C++ core.

Create module directories when real source is added; avoid empty placeholders.

## Performance targets
- Fast Test: 4 cores / 8 threads, 8 GB RAM, 4 GB VRAM, Vulkan 1.2 or DX12, 10 GB free storage.
- Fast Test must never enable Omni-GI.
- Recommended: 6+ cores, 16 GB RAM, 6+ GB VRAM, Vulkan 1.3 or DX12 Ultimate.
- Avoid mandatory allocations, caches, or renderer features that exclude the minimum target.

## Engineering rules
- Work on the agent branch; never push directly to \`main\`.
- Do not delete or overwrite existing assets without clear technical reason.
- Do not commit generated binaries, build directories, caches, or temporary files.
- Update APIs, implementations, and tests together.
- Run CMake configure, build, and CTest when possible; report exactly what was verified.
- Do not describe planned systems as implemented.
