# Renderer 1.0 foundation

## Scope delivered

The current renderer module establishes backend-independent contracts for future Vulkan and DirectX 12 implementations:

- RenderBackend identifies the planned Vulkan and DirectX 12 backends.
- RenderResourceDesc describes buffer and 2D texture resources.
- RenderResourceRegistry owns generation-checked CPU-side resource identities and descriptors.
- RenderCommandList records clear-color and vertex-buffer draw commands, with recording-state and argument validation.

The registry is metadata and handle management only. It does not allocate GPU memory, create Vulkan/D3D objects, submit work to a GPU, open a window, or present a frame.

## Resource lifetime rules

A handle is valid only while its slot is alive and its generation and resource kind match. Destroying a resource invalidates the old handle. Reusing a slot increments its generation, preventing stale handles from accidentally referring to a new resource.

Buffer descriptors require a non-zero byte size. Texture descriptors require non-zero dimensions and a known format.

## Command recording rules

A command list must be explicitly begun and ended. Nested begin/end calls are rejected. Clear colors must be finite values in the inclusive range [0, 1]. Draw commands require a live buffer handle and a non-zero vertex count.

Commands are recorded as CPU-side data. No GPU execution backend is included in this milestone.

## Next renderer milestones

1. Window and surface abstraction.
2. Device selection and capability reporting.
3. Vulkan 1.2 backend with swapchain and frame synchronization.
4. DirectX 12 backend implementing the same resource and command contracts.
5. Shader, pipeline, mesh, and material APIs.
6. GLTF/GLB asset upload and a minimal scene draw path.

Fast Test must remain the low-cost baseline. Optional rendering effects must not be required to create a window or render a basic scene.
