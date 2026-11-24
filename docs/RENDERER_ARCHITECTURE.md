# Renderer architecture and implementation status

## Backend-independent renderer foundation

The renderer core provides validated buffer/texture descriptors, generation-checked resource handles, a resource registry, and command recording for clear and vertex-buffer draw operations. The registry remains CPU metadata; backend resource allocation is separate.

## Vulkan 1.2 graphics backend

CMake enables the optional backend only when both Vulkan development files and the `glslc` shader compiler are available. Shader source is kept in `engine/renderer/vulkan/shaders` and compiled into the build directory; generated SPIR-V is never committed.

Implemented execution path:
- Vulkan 1.2 instance, physical/logical device and graphics queue selection.
- RGBA8 image allocation with transfer and color-attachment usage.
- Image view, render pass, framebuffer and graphics pipeline.
- Runtime viewport/scissor, vertex input, triangle-list rasterization and interpolated vertex colors.
- Host-visible vertex upload buffer and GPU draw submission.
- Explicit image layout and memory barriers.
- Image-to-host readback with pixel assertions in CI.
- Target resize with framebuffer/image resource recreation.

The automated test clears a 64x64 target, draws an RGB triangle through a Vulkan graphics pipeline, checks that the center pixel contains interpolated triangle color, verifies that a corner remains the background color, then resizes and tests again. CI installs Mesa's Vulkan software driver so this can run without a discrete GPU.

This is a real off-screen rasterization milestone, not yet a complete interactive renderer. There is no native window, platform surface, swapchain, presentation loop, depth buffer, indexed mesh support, camera matrices, material system, or asset loader yet.

## Resource lifetime and command validation

Resource handles are valid only while their slot is alive and their generation and kind match. Destroying a resource invalidates its old handle. Buffer sizes and texture dimensions/formats are validated. Command lists reject invalid recording state, stale resources, zero-vertex draws, and out-of-range clear colors.

## Next milestones

1. Window/platform abstraction and Vulkan surface integration.
2. Swapchain, frame-in-flight synchronization and present loop.
3. Persistent GPU buffer management and indexed mesh drawing.
4. Depth testing, camera matrices, mesh/material integration with Scene.
5. GLTF/GLB asset import.
6. DirectX 12 backend sharing the renderer interface.

Fast Test remains the low-cost baseline. Optional effects such as Omni-GI must not be required for basic scene rendering.
