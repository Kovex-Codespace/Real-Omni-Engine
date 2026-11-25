# Renderer and asset pipeline architecture

## Camera

The camera module provides validated look-at view matrices and perspective/orthographic projection matrices using Vulkan's zero-to-one depth convention and framebuffer Y orientation. It is math infrastructure; the current Vulkan off-screen triangle path has not yet consumed camera matrices.

## Model import

When Assimp is available, the optional ROE::Assets target imports .gltf, .glb and .fbx files into CPU-side ModelAsset data:
- triangle mesh positions, normals, UV0 and indexed triangle faces;
- material base color, metallic/roughness factors and base-color texture path;
- node names, local transforms, parent indices and references to imported meshes;
- validation of finite vertex data, triangle indices, parent ordering and mesh references.

CMake option ROE_ENABLE_ASSIMP controls discovery. Without Assimp the core engine still builds, but the model importer target is omitted. CI installs libassimp-dev and runs a real embedded-buffer glTF triangle import test.

Imported node trees can also be instantiated into the runtime Scene. Each mesh entity retains a shared reference to the source ModelAsset and its mesh index, so CPU-side geometry stays alive while the scene instance exists. This is scene integration only; GPU upload/rendering and external texture copying remain separate unfinished steps.

## Vulkan 1.2 graphics backend

CMake enables the optional backend when both Vulkan development files and glslc are available. Shader source is compiled into the build directory; generated SPIR-V is never committed.

Implemented execution path:
- Vulkan instance, physical/logical device and graphics queue selection.
- RGBA8 image allocation with transfer and color-attachment usage.
- Image view, render pass, framebuffer and graphics pipeline.
- Runtime viewport/scissor, vertex input, triangle-list rasterization and interpolated vertex colors.
- Persistent indexed GPU vertex/index buffers uploaded through host-visible staging buffers into device-local memory.
- Generation-safe GPU mesh handles, explicit destruction and stale-handle rejection.
- Imported Assimp mesh upload bridge (`UploadImportedMesh`), mapping imported positions and material base color into the current GPU vertex format.
- Indexed Vulkan rendering consumes view-projection and model matrices through vertex-stage push constants.
- Explicit image layout and memory barriers.
- Image-to-host readback with pixel assertions in CI.
- Target resize with framebuffer/image resource recreation.

The automated tests clear a 64x64 target, draw indexed meshes, verify transformed pixels and background pixels, reject stale handles, and exercise resize/readback. A separate integration test imports an embedded-buffer GLTF, uploads its imported geometry to Vulkan, renders it, and verifies the resulting framebuffer pixel. CI uses Mesa's Vulkan software driver; this does not claim discrete-GPU validation.

## Current limitations

- Vulkan rendering is still off-screen and triangle-only; no native window, surface, swapchain or present loop.
- Each `RenderIndexedMesh` call currently records its own render pass and clears depth; there is not yet a frame/batch API for correct depth occlusion between multiple objects drawn in separate calls.
- Imported normals, UVs, metallic/roughness values and texture paths are retained by the importer but are not yet consumed by the Vulkan shader. The current bridge uses material base color only.
- Vulkan remains off-screen; there is no native window, surface, swapchain or presentation loop.
- No interactive desktop editor shell, docking, viewport gizmos, asset browser or Play-mode UI yet. The intended panel layout and interaction rules are documented in EDITOR_UX.md.
- DirectX 12 backend, automatic hardware probing and Omni-GI renderer are not implemented.
- The backend-independent RenderCommandList is not yet connected to Vulkan execution.
- Scene component storage is a typed-pool foundation, not a cache-optimized production ECS.

## Next integration milestone

Add a frame/batch submission API so multiple objects share one depth buffer, then add native window/surface/swapchain presentation. The editor shell should use the same runtime scene/asset APIs rather than a separate mock scene model.
