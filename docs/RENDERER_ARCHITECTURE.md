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
- Host-visible vertex upload buffer and GPU draw submission.
- Explicit image layout and memory barriers.
- Image-to-host readback with pixel assertions in CI.
- Target resize with framebuffer/image resource recreation.

The automated test clears a 64x64 target, draws an RGB triangle through a Vulkan graphics pipeline, checks interpolated center-pixel color, verifies the background corner, then resizes and tests again. CI uses Mesa's Vulkan software driver; this does not claim discrete-GPU validation.

## Current limitations

- Vulkan rendering is still off-screen and triangle-only; no native window, surface, swapchain or present loop.
- Depth attachment/testing and indexed persistent GPU mesh drawing are not implemented.
- Camera matrices are not yet wired into the Vulkan shader/pipeline.
- Imported model data is CPU-side only and is not yet rendered.
- No interactive desktop editor shell, docking, viewport gizmos, asset browser or Play-mode UI yet. The intended panel layout and interaction rules are documented in EDITOR_UX.md.
- DirectX 12 backend, automatic hardware probing and Omni-GI renderer are not implemented.
- The backend-independent RenderCommandList is not yet connected to Vulkan execution.
- Scene component storage is a typed-pool foundation, not a cache-optimized production ECS.

## Next integration milestone

Connect imported indexed meshes, camera matrices and depth testing to a persistent Vulkan resource path, then present the scene in a native window. The editor shell should use the same runtime scene/asset APIs rather than a separate mock scene model.
