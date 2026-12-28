# Real Omni Engine

**Less Bloat. More Graphics.**

Real Omni Engine (ROE) is a lightweight, extensible 2D/3D engine developed primarily in **C++20**.

## Active codebase

- \`engine/core/\` — native API and runtime
- \`engine/scene/\` — scenes, entities, transforms, hierarchy, components
- \`engine/config/\` — runtime profiles and hardware policy
- \`engine/renderer/\` — graphics backend (next subsystem)
- \`engine/physics/\` — physics
- \`engine/assets/\` — asset pipeline
- \`engine/scripting/\` — Omni Script prototypes (not part of the active build yet)
- \`engine/tests/\` — native regression tests
- \`editor/\` — editor
- \`platform/\` — OS bridge prototypes (Apple/Android/Web/C#; not part of the active build yet)

## Hardware targets

- **Fast Test:** 4 cores / 8 threads, 8 GB RAM, Vulkan 1.2 or DX12, 4 GB VRAM, 10 GB free storage. Omni-GI is always OFF.
- **Recommended:** 6–8 cores, 16 GB RAM, Vulkan 1.3 or DX12 Ultimate, 6–8 GB VRAM, NVMe SSD target. Omni-GI can be enabled after capability validation.

See [System Requirements](docs/SYSTEM_REQUIREMENTS.md).

## Build

Requirements: CMake 3.20+, a C++20 compiler, and Ninja (optional).

\`\`\`sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
\`\`\`
