# Renderer and asset pipeline architecture

## Camera

The camera module provides validated look-at view matrices and perspective/orthographic projection matrices using Vulkan's zero-to-one depth convention and framebuffer Y orientation. The Vulkan off-screen indexed-mesh path consumes view-projection and model matrices through vertex-stage push constants.

## Model import

When Assimp is available, the optional ROE::Assets target imports .gltf, .glb and .fbx files into CPU-side ModelAsset data:
- triangle mesh positions, normals, UV0 and indexed triangle faces;
- material base color, metallic/roughness factors and base-color texture path;
- node names, local transforms, parent indices and references to imported meshes;
- validation of finite vertex data, triangle indices, parent ordering and mesh references.

CMake option ROE_ENABLE_ASSIMP controls discovery. Without Assimp the core engine still builds, but the model importer target is omitted. CI installs libassimp-dev and runs a real embedded-buffer glTF triangle import test.

Imported node trees can also be instantiated into the runtime Scene. Each mesh entity retains a shared reference to the source ModelAsset and its mesh index, so CPU-side geometry stays alive while the scene instance exists. Scene instantiation retains CPU asset ownership. The v0.2 Vulkan asset bridge uploads an individual imported mesh and uses its material base color as vertex color; texture upload and full material shading remain later work.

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

## 2D sprites

`Sprite2D` entities reuse the existing renderer entry instead of adding a second drawing subsystem:
- `roe_sprite_renderer.h` validates sprites, computes the quad model matrix (entity world transform including position/2D rotation/scale, times sprite width/height), and collects sprites sorted back-to-front by `sort_order` (ties keep scene order).
- Sprite geometry is a textured unit quad; textures are decoded by the existing image loader (`LoadImageFile`: PNG/JPEG/BMP/PPM) after `ResolveTextureAssetPath` confirms the reference is inside `<project>/Assets/`.
- `MeshDraw::overlay2d` marks a draw for the backend's overlay pipeline (depth test/write off, straight alpha blending). `RenderIndexedMeshes` and `PresentMeshes` bind that pipeline per draw in the same render pass, so later draws in the sorted list paint over earlier ones while existing 3D draws keep depth testing.
- `roe_sprite_vulkan.h` is a header-only bridge (no new third-party dependency, no build-file change): it uploads the shared sprite quad, caches sprite textures, and appends sorted sprite draws to a scene's `MeshDraw` list. The native viewport uses it and switches to an orthographic camera for pure-2D scenes.

## Post-processing (v0.8 slice)

`engine/renderer/include/roe_post_process.h` defines `BloomSettings` and `HeightFogSettings` under `PostProcessSettings`, with validation, quality-profile resolution and JSON settings read/write. Defaults follow the existing runtime profile: Fast Test resolves with bloom disabled; Recommended may enable bloom and height fog. Invalid or broken settings (bad JSON, wrong types, non-finite or out-of-range values) are rejected.

- Height fog is evaluated per fragment in the existing mesh pipeline. Set 1 of the pipeline layout is a small uniform buffer with the inverse view-projection (to reconstruct world height) and fog parameters; the fog density falls exponentially with height above `base_height` and grows with distance past `start_distance`, clamped by `max_opacity`. The fog color and density are configurable and 2D overlay draws skip fog.
- Bloom is a full-screen composite pass that samples the rendered scene color and adds a small rotated-tap glow of pixels above `threshold`. The Vulkan backend renders into an intermediate scene color image and composites into the target only when bloom is enabled; when disabled the original direct render path runs unchanged. `ApplyBloomToImage` is a CPU reference for tests and offline image passes.
- The native viewport opts into the Recommended defaults; tests and the Fast Test baseline keep both effects off unless requested.

Not included here: volumetric fog/light shafts, ACES tone mapping, PBR shading, GTAO, contact shadows and Omni-GI.

## Current limitations

- Vulkan rendering is off-screen; no native window, surface, swapchain or present loop.
- `RenderIndexedMeshes` records multiple indexed meshes in one render pass and shares the depth buffer across those draws. Imported normals, UVs, metallic/roughness values and texture paths are retained by the importer but are not yet consumed by the Vulkan shader; the current bridge uses material base color only.
- The 2D sprite foundation draws sprites as alpha-blended textured quads on the overlay pipeline; there is no sprite animation, atlas/tiling, 2D physics, or editor 2D authoring UI yet.
- Vulkan remains off-screen; there is no native window, surface, swapchain or presentation loop.
- The editor viewport is a separate Three.js/WebView preview, not yet connected to native Vulkan. Play/Pause/Stop are preview UI state only.
- DirectX 12 backend, automatic hardware probing and Omni-GI renderer are not implemented.
- The backend-independent RenderCommandList is not yet connected to Vulkan execution.
- Scene component storage is a typed-pool foundation, not a cache-optimized production ECS.

## Next integration milestone

Add native window/surface/swapchain presentation, then connect the editor viewport to the native renderer. The editor shell should use the same runtime scene/asset APIs rather than a separate mock scene model.
