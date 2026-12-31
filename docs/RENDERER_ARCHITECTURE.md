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

Order of operations is fog -> bloom -> ACES. Height fog runs in the scene
pass. With bloom off, ACES runs per 3D draw after fog and 2D overlay draws
pass through exact. With bloom on, the scene pass stays untonemapped and
ACES runs once in the bloom composite pass as the final output stage, with
no clamp before it (clamping first would double-crush highlights); in that
mode the composite also tonemaps the clear color and any 2D overlay already
in the scene image. The intermediate scene image is 8-bit UNORM (swapchain
format on the present path), so values above 1.0 are already clamped by
storage before bloom; a half-float scene target is future work.

Not included in this slice: Omni-GI. Volumetric fog/light shafts are covered
in the GTAO and contact shadows section below.

## Current limitations

- `RenderIndexedMeshes` records multiple indexed meshes in one render pass and shares the depth buffer across those draws. Imported UVs and metallic/roughness values are consumed by the Vulkan shader (PBR, below); imported smooth normals and texture paths are retained by the importer but not yet consumed -- shading uses face normals and the bridge uses material base color only for textures.
- The 2D sprite foundation draws sprites as alpha-blended textured quads on the overlay pipeline; there is no sprite animation, atlas/tiling, 2D physics, or editor 2D authoring UI yet.
- An off-screen Vulkan path remains for tests and screenshots, alongside the native window/swapchain presentation path.
- The editor scene pane embeds native presentation (below): Metal on macOS, Vulkan child window on Windows/Linux-X11. Wayland and builds without the Vulkan SDK still show the labeled Three.js/WebView preview.
- DirectX 12 backend and automatic hardware probing are not implemented. Omni-GI has a CPU foundation and probe measurement core; GPU renderer integration is not implemented yet.
- The backend-independent RenderCommandList is not yet connected to Vulkan execution.
- Scene component storage is a typed-pool foundation, not a cache-optimized production ECS.

## Next integration milestone

Native window presentation exists (Vulkan and Metal viewports) and the
editor pane embeds it on macOS and Windows/Linux-X11 (below). Remaining
editor integration: Wayland embedding and a real shown-pane check on
each OS.

## Tonemapping and PBR state (v0.8 first slice)

- ACES filmic tonemapping (Narkowicz fit) is the final output stage of
  `triangle.frag`, driven by push constants (`tonemapParams`: exposure +
  mode). The CPU reference curve and settings live in
  `engine/renderer/include/roe_tonemap.h`; the Vulkan pixel test checks the
  shader output against it. Curve anchors: 0 -> 0, 0.18 -> ~0.267,
  1.0 -> ~0.804, 4.0 -> ~0.973 (bright values roll off instead of clipping).
- Quality switch: `DefaultTonemapSettings(fast_test)` returns Off for the
  Fast Test / minimum-spec profile (exact passthrough, cheapest path) and
  ACES at exposure 1.0 otherwise. `VulkanBackend::SetTonemapSettings`
  rejects invalid settings (unknown mode, non-finite / non-positive /
  above-cap exposure) and keeps the previous ones. The native viewport
  enables ACES; `ROE_TONEMAP=off` and `ROE_EXPOSURE=<value>` override it.
- 2D overlay draws (sprites/text) are never tonemapped, so their authored
  colors stay exact. The clear color bypasses the shader and is not
  tonemapped either. On the swapchain the sRGB format still encodes after
  tonemapping; the off-screen UNORM target stores the tonemapped value.
- PBR shading (v0.8): metallic/roughness GGX in `triangle.frag`, with the
  CPU reference model and settings in
  `engine/renderer/include/roe_pbr.h` (GGX distribution, Schlick-GGX
  geometry, Schlick Fresnel, diffuse scaled by `1 - metallic`, F0 tinted
  by base color for metals, small constant ambient split the same way).
  One white directional light; order is shading -> fog -> bloom -> ACES.
  `MeshDraw` carries metallic/roughness (invalid values reject the batch,
  like base colors); imported model materials feed theirs through the
  native viewport. `DefaultPbrSettings(fast_test)` returns the cheap
  Lambert + Blinn-Phong path for Fast Test and full GGX otherwise; the
  backend defaults to Off (exact flat albedo) until a caller opts in, and
  the native viewport enables full GGX (`ROE_PBR=off|cheap` overrides).
  2D overlay draws are never shaded.
- PBR limits (honest state): normals are world-space face normals from
  screen-space derivatives, because the GPU vertex format still carries
  no normals -- shading is flat per face and imported smooth normals are
  not consumed yet. The scene `Material` component still has no
  metallic/roughness fields (editor/inspector exposure is separate work),
  there is no image-based lighting, so metals rely on the directional
  highlight plus the constant ambient term, and the light is a single
  white directional with no shadows. Smooth vertex normals, IBL/Omni-GI
  and shadow mapping are later v0.8 work.

## GTAO and contact shadows (v0.8)

`engine/renderer/include/roe_post_process.h` defines `BloomSettings`, `HeightFogSettings`, `VolumetricFogSettings`, `GtaoSettings` and `ContactShadowSettings` under `PostProcessSettings`, with validation, quality-profile resolution and JSON settings read/write. Defaults follow the existing runtime profile: Fast Test resolves with bloom and GTAO disabled; Recommended may enable bloom, volumetric fog, GTAO and contact shadows (height fog stays off there so the two fogs never stack). Invalid or broken settings (bad JSON, wrong types, non-integer samples, non-finite or out-of-range values, zero contact light direction) are rejected.
- GTAO is a screen-space ambient occlusion pass in the composite shader. It reads scene depth (the scene pass stores depth in a read-only layout), reconstructs world positions with the inverse view-projection, estimates a normal from screen derivatives, and attenuates pixels near closer geometry within `radius` using `intensity`, `bias` and `samples`. `ApplyGtaoToImage` is the image-space CPU reference for tests and offline passes.
- Contact shadows are a short screen-space depth march toward the key light in the same composite shader, darkening receivers near a closer surface within `length` using `strength`, `thickness` and `bias`. `ApplyContactShadowsToImage` is the CPU reference.
- Volumetric fog is a short raymarch through height-attenuated air between the camera and the scene depth in the same composite shader, with Henyey-Greenstein forward scattering toward the key light; inscatter is capped so the frame does not wash white. `EvaluateVolumetricFog` is the CPU reference with the same formula. Light shafts are occluded screen-space style: each fog sample marches toward the key light through the depth buffer and only its inscatter is reduced (default strength 0 = legacy unoccluded fog, Recommended 0.85, Fast Test forced off). Occluders outside the frame or hidden behind other surfaces cannot block; this is replaced when shadow mapping lands. When composite effects are on, 2D overlay draws render after the composite pass, so fog, bloom and ACES never touch sprites/HUD.
- The native viewport opts into the Recommended defaults; tests and the Fast Test baseline keep bloom, GTAO and contact shadows off unless requested (Fast Test also forces GTAO and volumetric fog off during resolution).
Order of operations is contact shadow -> GTAO -> volumetric fog -> bloom -> ACES,
with bloom sampling the fogged image. Height fog runs in the scene pass only
when explicitly enabled. A full light system is still later work (contact
shadows and volumetric fog use one fixed key-light direction).

## Metal backend (v0.8)

Metal is essential on Apple platforms (no native Vulkan there; Mac is not
abandoned). Decision: the shipped Mac/iPhone/iPad backend is **native
Metal**. A Vulkan translation layer (MoltenVK) may prove Mac runs in the
interim, but it is not the shipped backend and no translation-layer
dependency enters the engine.

Slices so far (`engine/renderer/include/roe_metal.h`, Apple code in
`engine/renderer/metal/src/roe_metal_device.mm`; elsewhere Metal reports
unavailable): backend selection (Apple -> Metal, everything else ->
Vulkan; DirectX is not planned), a real `MTLDevice` probe, and the first
drawn frame — `RenderMetalFirstFrame` clears offscreen, draws one
triangle through a real command queue/pipeline, and reads the pixels
back. The macOS CI job builds and runs `roe_metal_tests`, which checks
the center pixel is the triangle color and the corner is the clear
color when a device exists. Scene meshes, textures, imported GLB/FBX
meshes, text and CAMetalLayer presentation followed in the same
milestone. Post stages on Metal: contact shadow -> GTAO -> volumetric fog ->
bloom composite -> ACES (Recommended; Fast Test forces all of them
off), mirroring the Vulkan formulas and order, with 2D overlay drawn
after the composite untouched. The depth stages share one stored
single-sample depth target (MSAA is held at 1x while contact shadow,
GTAO or fog is on) and reconstruct world positions with the inverse
view-projection. Fog shadow occlusion is on Metal too (same
screen-space depth march as Vulkan, bloom taps capped at 4 fog steps /
2 shadow taps like Vulkan); a real Mac screen is still unverified.

## Editor-embedded native viewport (v0.8)

The finished editor form is embedding, not a linked second window and
not a copied frame: a native child view sits inside the editor window
exactly over the web viewport rectangle and the engine presents into
it directly (`engine/renderer/include/roe_embedded_viewport.h`,
`roe_embedded` library). macOS embeds an NSView whose layer is a
CAMetalLayer presented by `MetalPresenter`; Windows and Linux/X11
embed a native child window presented by the Vulkan swapchain path
(`roe_embedded_viewport_vulkan.cpp`). Both show the same scene as the
standalone viewport (meshes, textures, imported models when the asset
bridge is linked, text, contact shadow -> GTAO -> fog -> bloom ->
ACES) at the Recommended tier. The editor build compiles the Vulkan
embedding when the Vulkan SDK (headers, library, glslc) is found at
build time and the named-reason stub otherwise, like the Assimp
probe; nothing is downloaded.
The editor reports the pane rectangle, scale factor, camera,
selection and active tool each frame; the scene document is cached
in the bridge and rebuilt only when it changes, so camera-only
frames do not rebuild geometry or reload models (the Vulkan side
uploads scene geometry/textures once per scene generation). Pointer
events pass through the child view (AppKit hitTest, Win32
HTTRANSPARENT, empty X11 input shape), so web orbit/selection/gizmo
dragging keep working underneath, while the native picture draws
the selection outline and the active tool's gizmo handles itself as
overlay draws (`BuildEmbeddedSelectionOverlay`, pure CPU geometry
tested on every platform). The pane toolbar/hint are covered by the
native picture. Where embedding is unavailable (Linux/Wayland, or
an editor build without the Vulkan SDK) Attach fails with a named
reason, the editor logs it and keeps the Three.js picture labeled
as a preview. Real editor screens are still unverified on every
platform; CI proves compilation and the pure rectangle/overlay
logic, not a shown pane.

The macOS CI job also runs `roe_metal_screenshot`, which renders the
viewport demo scene offscreen at Recommended and uploads
`metal-screenshot.png` as the `metal-screenshot` artifact — a picture a
human can look at, still not a shown window.

Judging fog/shadow quality needs a stronger fixture than the demo:
`roe_metal_screenshot --scene fog-shadow-test --compare out.png`
renders five dark pillars and a beam against a dark back wall with
deliberately strong warm fog (light from the upper right behind the
pillars, fog starting behind the pillar plane) as one labeled
3-panel image — fog off / fog on with shadow occlusion off / fog on
with it on — so shafts being cut by geometry is visible at a glance.
The strong settings are a test fixture (`FogShadowTestQuality`), not
shipping defaults; the conservative Recommended fog remains what
games get. A CPU-reference render of the same composition exists for
machines without a Metal device, but only the macOS CI artifact is
GPU proof. On Linux the embedded
Vulkan pane additionally needs the X11 development headers at build
time; without them (headless CI) the named-reason stub is built
instead, in both CMake and the editor build.
