# Renderer architecture and implementation status

## Backend-independent renderer foundation

The core renderer module provides:
- Buffer and 2D texture descriptors.
- Generation-checked CPU-side resource identities.
- Command recording for clear-color and vertex-buffer draw operations.
- Validation of resource lifetime, command-list state, vertex count, and color range.

The resource registry is metadata only. GPU allocation and command execution are backend responsibilities.

## Vulkan 1.2 off-screen backend

When the Vulkan SDK is found and ROE_ENABLE_VULKAN is enabled, CMake builds the optional Vulkan backend.

The first backend milestone:
- Requests a Vulkan 1.2 instance.
- Selects a physical device exposing a graphics queue and Vulkan 1.2 support.
- Creates a logical device and transient command pool.
- Creates an RGBA8 off-screen image and host-visible readback buffer.
- Records and submits image layout transitions and a GPU clear operation.
- Copies the rendered image to host memory and exposes individual pixel readback.
- Releases Vulkan resources in dependency-safe order.

This is a real GPU command submission path, but it is deliberately an off-screen milestone. It does not yet create a native window, surface, swapchain, graphics pipeline, shaders, vertex rasterization, or present frames. A clear operation validates image execution and readback, not the complete mesh-rendering pipeline.

The Vulkan test returns CTest skip code 77 only when no compatible Vulkan 1.2 graphics device is available. CI installs Mesa's Vulkan software driver so this path can be exercised without a discrete GPU.

## Resource lifetime rules

A resource handle is valid only while its slot is alive and its generation and kind match. Destroying a resource invalidates the old handle. Reusing a slot increments its generation.

Buffer descriptors require a non-zero byte size. Texture descriptors require non-zero dimensions and a known format.

## Command recording rules

A command list must be explicitly begun and ended. Nested begin/end calls are rejected. Clear colors must be finite values in [0, 1]. Draw commands require a live buffer handle and a non-zero vertex count.

## Next renderer milestones

1. Native window and surface abstraction.
2. Swapchain creation and frame synchronization.
3. Graphics pipeline and shader compilation.
4. Vertex/index buffer upload and actual triangle rasterization.
5. Camera, mesh, and material integration with the Scene system.
6. GLTF/GLB asset upload.
7. DirectX 12 backend implementing the same renderer contract.

Fast Test remains the low-cost baseline. Optional rendering effects must not be required for a basic scene.
