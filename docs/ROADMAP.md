# Real Omni Engine — Release Roadmap

This roadmap defines observable completion gates. A feature is not considered complete merely because its source file exists; it must be integrated into the intended workflow and covered by a repeatable test or documented manual acceptance test.

## Targets

ROE's targets are **Mac, Windows, Linux, Android, Web, iPhone, and iPad**,
in this order:

1. **Windows, Mac, and Linux first** — Windows is the main platform, Mac
   keeps the creator segment, and Linux is the development base with the CLI.
2. **Android and Web next.**
3. **iPhone and iPad last.** ROE does not produce a finished, signed iOS
   app; it generates an **Xcode project** that the game's author opens on a
   Mac and builds themselves. Signing and Apple Developer Program
   registration are the author's side, not ROE's job.

**Metal is required** for Mac (there is no Vulkan substitute there). The
plan is to first prove Mac runs through a translation layer, then write the
native Metal rendering backend together with the v0.8 graphics
strengthening. DirectX is not planned; Windows uses Vulkan.

## v0.1.0 — Foundation

**Goal:** establish a buildable C++20 engine foundation and a usable editor/project-manager preview.

- C++20 core library and stable C API for lifecycle, actors, basic compatibility physics, and input state.
- Scene / Entity / Transform / hierarchy / typed component storage.
- Runtime hardware profiles and explicit Fast Test / Recommended validation.
- Renderer resource registry and backend-independent command recording.
- Camera view and projection math.
- Optional Assimp import of GLTF, GLB, and FBX into CPU-side mesh/material/node data.
- Imported model instantiation into the Scene, retaining shared asset ownership and node transforms.
- Optional Vulkan 1.2 off-screen triangle pipeline with automated pixel readback test.
- Editor Home / Project Manager, project templates, browser/WebView scene preview, hierarchy, inspector, asset browser and console.
- Minimal Tauri shell for native folder selection and project creation.
- CI build, unit tests, frontend build, Tauri check and UI screenshot capture.

**Explicit exclusions:** native Vulkan window/swapchain presentation, Vulkan model rendering, PBR material rendering, native editor-to-engine viewport integration, game runtime, 2D renderer, Omniscript, production physics, animation, DirectX 12, Metal, hardware auto-detection, Omni-GI and a connected AI assistant.

**Release gate:** all CI jobs pass; core/scene/runtime/renderer/camera/importer tests pass; Vulkan test passes when a Vulkan device is available (otherwise reports a supported skip); frontend production build and Tauri shell check pass; documentation accurately describes preview-only and off-screen limitations.

## v0.2 — Native 3D Rendering

**Implementation status (2026-11-25):** the v0.2 off-screen rendering release gate is implemented on `agent/cpp-engine-revival`. The Vulkan path now has persistent indexed GPU meshes, depth testing, camera/model matrices, shared-depth multi-mesh submission, and an Assimp-to-Vulkan upload bridge. CI imports an embedded-buffer GLTF, uploads it and verifies rendered pixels. Native window presentation and PBR texture/normal mapping remain later milestones.

- Persistent GPU vertex/index buffers and indexed mesh draws.
- Depth attachment and depth testing.
- Camera view/projection matrices consumed by Vulkan shaders.
- Multiple mesh draws and resource lifetime management.
- Upload imported GLTF/GLB/FBX mesh data to Vulkan and render it off-screen.

**Release gate:** a test imports a model and verifies its rendered pixels through Vulkan.

## v0.3 — Native Editor Integration

**Numbering (2026-12-10):** the user-facing spec numbers this scope as **v0.4 (Native Scene Editor)**; the repo's former v0.3 scope is the same work. Other versions are NOT renumbered.

**Implementation status (2026-12-10):** hierarchy C ABI (SetParent/GetParent/GetChildren) added on `agent/cpp-engine-revival` with CTest coverage (slice 1); a persistent native scene session in the Tauri shell followed (slice 2) — live create/destroy/transform/parent commands, editor-id ↔ native-id mapping stable across save/load, hierarchy/inspector sync with parents persisted in scene documents. Native viewport, selection sync, and gizmos remain open.

**Implementation status, slice 3 (2026-12-10):** imported-model save/reload — scene documents now store portable `Assets/<name>` references (bare names from older documents still resolve under `Assets/`); the Tauri shell copies an imported file into the project `Assets/` folder (`save_asset_file`, identical files reused, name clashes get a numbered suffix) and reads it back as base64 (`read_asset_file`, no new crates), and the editor reloads the model into the viewport on reopen instead of an empty group (the warning + empty group remain only as the fallback when the file cannot be resolved). C++ side: `InstantiateModelFromSource` validates/resolves portable references and instantiates the model into the native scene, covered by CTest in `asset_importer_tests.cpp` (traversal/absolute-path/unsupported/missing references rejected). Native viewport deferred: the Vulkan backend has no surface, swapchain, or windowing library, and CI is headless with no display, so a real present loop cannot be verified in this environment; it needs a windowing layer plus Xvfb in CI. The Tauri shell still links only `roe_scene`, so the native scene holds a plain entity per imported model — wiring the C++ import bridge into the shell is a later slice. Spec v0.4 is NOT complete.

**Implementation status, slice 4 (2026-12-26):** selection + transform gizmo sync — viewport click, hierarchy click, and asset click already shared one selection model, but gizmo drags only re-rendered the inspector and never pushed the transform to the native session, inspector fields only applied on change (blur/Enter), clicking a gizmo handle could raycast through it and deselect, deleting a parent left its editor children orphaned (the native scene destroys recursively), the inspector's native entity id went stale after entity creation, and stopping Play restored transforms without re-syncing the native scene or re-attaching the gizmo. Slice 4 fixes those paths: pure helpers in `editor/src/selection-sync.js` (selection-root resolution, viewport-click guard, subtree collection, coalesced transform pusher) covered by `node --test` (`editor/scripts/selection-sync.test.mjs`, `npm test` in `editor/`; the workflow file could not be updated from this integration, so CI does not run it yet), gizmo drag and inspector typing now queue coalesced `native_set_transform` pushes flushed on drag end / field change, inspector fields apply on `input`, Delete removes the whole subtree in the editor matching the native recursive destroy, Escape deselects, and a loaded scene selects its first object. The viewport is still the Three.js preview — native viewport/window/swapchain and the Tauri C++ import bridge remain open. Spec v0.4 is NOT complete.

**Implementation status, slice 5 (2026-12-26):** real native window presentation — rintaro rejected presenting native rendering as an image and chose GLFW for a real window. The Vulkan backend gained a presentation path sharing the existing device/mesh store: instance extensions supplied by the windowing layer, surface attach, graphics+present queue selection (same family preferred), `VK_KHR_swapchain`, sRGB-preferring format selection, FIFO (vsync) present mode, per-image framebuffers with per-image depth and render-finished semaphores, 2 frames in flight, and swapchain recreation on resize/out-of-date/suboptimal (pure selection logic in `roe_swapchain_selection.h`, covered by `roe_swapchain_selection_tests` in CTest). `apps/roe_native_viewport` opens a GLFW window and presents a rotating cube over a ground plane through the engine camera; Escape or window close exits, `--frames N` exits after N presented frames. GLFW 3.4 comes from the system or a pinned, hash-checked FetchContent download (`ROE_ENABLE_NATIVE_VIEWPORT`); on Linux without the X11 development libraries (as in headless CI, whose workflow cannot be edited from this integration) the viewport target is skipped with a CMake status reason instead of failing the build, while the backend presentation code still compiles and the selection tests still run. NOT verified: actually displaying on a real screen — neither the local environment nor CI has a display, so real-display verification is pending on rintaro's machine. To run it: configure with `-DROE_ENABLE_VULKAN=ON` (Vulkan SDK + glslc required; on Linux also `libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxext-dev`), build, then run `roe_native_viewport` (optionally `--frames 120`). The editor viewport is still the Three.js preview; embedding/launching the native viewport from the editor and the Tauri C++ import bridge remain open. Spec v0.4 is NOT complete.


**Implementation status, slice 6 (2026-12-26):** Tauri C++ import bridge — the asset importer now has a C ABI (`engine/assets/include/roe_assets_c_api.h`: `RoeAssets_IsAvailable`, `RoeAssets_InstantiateModelFromSource`) that instantiates a portable `Assets/<name>` reference into a bridge scene and registers the root/node/mesh entities in the same bridge-id space `RoeScene_*` queries resolve (shared internal layout in `engine/scene/src/roe_scene_bridge_internal.h`), covered by CTest in `asset_importer_tests.cpp` (hierarchy, transforms, capacity truncation, traversal/missing/null rejection creating nothing). The Tauri shell's `build.rs` probes Assimp (`ROE_ASSIMP_DIR`/`ASSIMP_DIR`, pkg-config, common system locations) and compiles the real importer when found; without Assimp it compiles a same-symbols stub that reports unavailable with a visible cargo warning, so builds without Assimp keep working. The editor calls the new `native_import_model` command on import (plain-entity fallback with the reason logged when unavailable), and scene save/load sync instantiates model hierarchies for document objects with a `source` reference, so the persistent native scene holds the model's real node/mesh hierarchy under the editor object instead of one plain entity; the editor hierarchy tree still shows the model as one object. NOT verified locally: Assimp-enabled compile/link and `cargo check` (no Assimp or Rust toolchain in the local environment; CI installs `libassimp-dev` before `cargo check`, so CI is the verifier — `cargo check` compiles the native importer via the build script but does not link the final binary). The editor viewport is still the Three.js preview; embedding/launching the native viewport from the editor and the deferred real-display verification remain open. Spec v0.4 is NOT complete.



**Implementation status, slice 7 (2026-12-26, NOT pushed yet):** editor <-> native viewport integration. The editor toolbar gained a Native Viewport button: the Tauri shell writes the current scene document (including unsaved edits) to a temp file and launches `roe_native_viewport --scene <file> --project <dir>`, locating the executable via `ROE_NATIVE_VIEWPORT`, build outputs near the editor binary/working directory, or PATH, with a clear actionable error when it is missing (browser preview reports it cannot launch instead of silently falling back to Three.js). The native viewport parses the editor scene document with a new engine parser (`engine/scene/include/roe_scene_document.h`, `roe_scene_document_tests` in CTest: hierarchy, radian-to-degree rotation, camera, rejection cases), instantiates it into a native Scene, and presents primitives (cube/sphere/plane at editor sizes) at their world transforms; imported models render their real node/mesh hierarchy through the asset bridge when it is linked (`ROE_VIEWPORT_HAS_ASSETS`), otherwise a placeholder cube is drawn and the reason printed. Camera comes from the document viewport when present, else frames the scene. Demo cube mode and `--frames N` are unchanged; zero draws now presents the clear color (empty scene). NOT verified: real display (deferred by rintaro), `cargo check`/rustfmt (no Rust toolchain locally), Assimp-linked viewport build, CI. Spec v0.4 is NOT complete.


**Implementation status, slice 8 (2026-12-27):** CLI entry point. GUI editor stays main; a real C++20 `roe` executable (`apps/roe_cli/`, docs in `docs/CLI.md`) shares the engine core and editor scene format: `roe version`, `roe new <dir>` (editor-openable project: `project.roe.json`, `Assets/`/`Scenes/`/`Scripts/`, starter scene; refuses non-empty dirs), `roe check <scene> [--project <dir>]` (engine parser + native instantiation, hierarchy summary, missing/escaping model sources fail), `roe import <model> --project <dir>` (copies `.glb`/`.gltf`/`.fbx` into `Assets/` with portable reference, collision suffixes; validated through the Assimp importer when linked, explicit copy-only note when not), and `roe run <scene> [--project <dir>] [--frames N]` (validates, then launches `roe_native_viewport` located via `ROE_NATIVE_VIEWPORT`/sibling/`./build`/PATH, clear build-instructions error when missing — never fake success). Exit codes 0/1/2. Covered by `roe_cli_tests` in CTest (new/check/import/run error cases, help/version, spawn exit-code plumbing). NOT verified: real display (deferred), Assimp-linked import validation locally (no Assimp in local env; CI has `libassimp-dev`), Windows spawn path. Spec v0.5 is NOT complete; assets/materials work is next.

**Implementation status, v0.5 slice 1 (2026-12-27):** material component & real texture rendering (no asset browser UI yet). Added `roe::Material` (`engine/scene/include/roe_material.h`: `base_color` RGBA `[0, 1]`, portable `base_color_texture` reference under `Assets/`) with safe containment validation (rejects absolute paths, `..` traversal, symlinks escaping `Assets/`, unsupported extensions, missing files). `roe_scene_document` parses/serializes `"material"` in `roe-scene-preview` v2 documents (`SerializeSceneDocument`/`SaveSceneDocumentFile`) and attaches `roe::Material` components on `InstantiateSceneDocument`. Added a zero-dependency C++20 image decoder (`engine/renderer/include/roe_image.h`) for binary PPM (P6) and uncompressed BMP (24/32-bit BI_RGB) — no new external libraries added. Connected texture descriptors (`CreateTexture`/`DestroyTexture`, built-in 1×1 white fallback), vertex UVs (also preserved in `UploadImportedMesh`), and 80-byte push constants (`mvp` + `baseColor`) to the Vulkan 1.2 pipeline (`triangle.vert`/`triangle.frag`) and `apps/roe_native_viewport`. `roe check` validates material texture references and clearly reports missing vs outside-project vs unsupported format. Verified on `llvmpipe (LLVM 20.1.2, 256 bits)`: 10/10 CTest tests pass including color-only vs PPM-textured vs tint-modulated vs reloaded-BMP pixel readback. NOT verified / NOT implemented yet: real-display swapchain window presentation of textured scenes, link/run of `roe_native_viewport` (syntax-checked only; X11/GLFW 3.4 dev libs not installed in VM), PNG/JPEG/compressed texture decoding, automatic loading of textures embedded inside imported GLTF/GLB/FBX files, editor Material inspector UI, asset browser UI, PBR lighting/metallic/roughness.


**Implementation status, v0.5 completion slice (2026-12-27, local, not pushed yet):** PNG textures, embedded/bundled model textures, asset browser, drag-to-place and material editing. The zero-dependency image decoder now reads PNG (own DEFLATE inflate bounded by the exact expected raw size; color types 0/2/3/4/6, bit depths 1/2/4/8/16, Adam7, PLTE/tRNS, CRC/Adler checks) next to BMP/PPM; JPEG is still unsupported. Model import carries embedded images (`ModelAsset::textures`, material `embedded_texture_index`) and mesh entities receive the model's material; external texture references resolve to portable `Assets/...` references only when they stay inside the project (`ResolveModelTextureReference`). The native viewport draws each imported mesh with its own material (embedded decode or bundled file), with an editor material override winning; imported vertex colors are white so overrides do not double-multiply. `roe check` imports models and validates embedded/bundled textures. The editor lists the real project `Assets/` folder grouped by kind (Models/Textures/Other, empty stays empty), drags models into the scene and textures onto the selected object, imports texture files into `Assets/`, and edits material base color/alpha/texture in the Inspector with native-session sync (`native_set_material`) and save/native-viewport round-trip. OBJ is excluded from the v0.5 gate by decision (FBX/glTF are the supported model formats; `.obj` is rejected by the importer). NOT verified: real display, Windows/Mac builds, Tauri `cargo check` (no Rust toolchain locally), Assimp-linked compile/tests locally (no Assimp locally; CI has it), editor screenshot in a real browser.


- Connect the editor's scene/asset model to native engine APIs.
- Native scene viewport, selection, hierarchy and inspector synchronization.
- Transform gizmos and scene save/reload with portable asset references.

**Release gate:** import, place, select, transform, save and reopen a model using the native scene.

## v0.4 — Materials and Lighting

- PBR material pipeline, texture upload/cache, metallic/roughness and base color.
- Directional/point/spot lights, shadows and environment lighting.
- Material editor and imported material mapping.

**Release gate:** a model displays its imported textures/materials under real-time lighting.

## v0.5 — Assets, Models, Materials, Textures

- Model import (glTF/GLB and FBX), asset browser, drag-to-place.
- Materials with base color and textures, embedded/bundled model textures,
  material editing reflected in save/reload and the native window.

**Release gate:** import, place, texture, save and reopen a model. ✅ Complete
on the working branch (real-display and Windows/Mac verification still pending).

## v0.6 — Physics and Game Execution

**Implementation status, physics core slice 1 (2026-12-28, spec v0.6):** in-house rigid-body core in `engine/physics/` (`roe::PhysicsWorld`, no external dependency): static/dynamic bodies, gravity, box and sphere colliders, push-out split by inverse mass, restitution with a rest threshold, Coulomb-clamped friction, substepping against tunneling, and input range validation (tiny mass / huge velocity / non-finite values rejected). Scene documents carry an optional per-object `"physics"` object (version stays 3; older files load unchanged and older readers preserve it as an unknown field); `BuildPhysicsWorldFromDocument` / `SyncPhysicsWorldToDocument` convert between document and world. Covered by `roe_physics_tests` in CTest (fall and rest, bounce, no tunneling at 60 m/s into a thin floor, friction stop, momentum push, invalid-input rejection, document round-trip, old-document load). Slice 2 (2026-12-28): editor Play/Stop runs the native `roe::PlaySession` through Tauri (browser preview uses a JS mirror with the same document/input rules), WASD + Space drive the selected dynamic body (else the first dynamic body) via RoeKey states, stopping restores the authored document, the Inspector edits physics fields, and the native viewport plays physics with the same keys. Slice 3 (2026-12-28): rotated box colliders — `PhysicsBody::rotation` (Euler radians, same order as the scene transform) orients boxes, and `BuildPhysicsWorldFromDocument` copies the document object's `rotation` onto the body. In-house collision tests without external libraries: 15-axis SAT OBB vs OBB (also covers OBB vs axis-aligned box), box local-space test for OBB vs sphere, and the existing sphere/sphere path; push-out, restitution and friction use the same solver entrance as before. `kMaxRotation = 10000` radians validates rotation alongside the existing mass/speed/size/position caps; non-finite or out-of-range rotation is rejected, contact normals/penetrations are checked and bounded, and non-finite state still resets. Verified with CMake build + CTest (9/9 tests pass; `roe_physics_tests` exit 0): box dropped on a 0.4 rad ramp settles at normal gap 0.90524 (expected 0.905), 45-degree cube rests at y 0.707107 (expected 0.707107), sphere on a 0.4 rad slab rests at normal gap 0.65 (expected 0.65), two 45-degree cubes colliding head-on have max SAT overlap 0 (never interpenetrate), large bounded rotation + max speed stays finite, and the existing fall/bounce/tunneling/friction/push/document/Play tests still pass. NOT yet: angular motion/torque, broadphase (pair checks are O(n^2)), parent rotation applied to hierarchy position chains, real-screen verification.

**Implementation status, proof game and JPEG (2026-12-28):** the sample game
`examples/pin-push/` (floor, walls, player box, six stacked balls) is playable
in form by opening it in the editor and pressing Play (WASD + Space); its test
confirms all 6/6 pins fall and the authored scene is unchanged after Stop. No
on-screen win display yet — that waits for Omni Script (v0.7).

**Implementation status, image-loading slice (2026-12-28):** native JPEG texture loading. Added an own zero-dependency baseline JPEG decoder to `engine/renderer/src/roe_image.cpp` (`DecodeImageBytes`/`LoadImageFile`, same entry point as PNG/BMP/PPM): SOF0/SOF1 8-bit sequential DCT, Huffman coding, quantization tables (8/16-bit), grayscale and YCbCr (1/3 components), 1x1..4x4 sampling factors with nearest-neighbor chroma upsampling, restart intervals, and the existing `ValidateDimensions` caps (8192 px per side, 256 MiB decoded memory) applied before pixel allocation. Progressive (SOF2), arithmetic coding, CMYK and non-8-bit precision are rejected with clear errors; malformed markers, truncated streams, bad Huffman/DC/AC data and checks on decode produce explicit errors. Texture extension allow-list now includes `.jpg`/`.jpeg` (`IsSupportedTextureExtension`, `ResolveTextureAssetPath`, `roe check`), matching the editor already accepting JPG. `roe_image.h` doc comment and README updated. Verified via CMake configure/build/CTest: `roe_renderer_tests` decodes real 16x16 baseline JPEG fixtures (4:4:4 and 4:2:0) with quadrant color checks, rejects truncated/corrupt/malformed JPEGs and rejects a 16384x16384 header through the existing dimension cap; `roe_cli_tests` accepts a real `.jpg` material texture and rejects a broken `.jpg`.

- Rigid bodies, colliders, collision and physics simulation. ✅
- Editor Play/Stop and keyboard input driving a dynamic body. ✅
- A small proof game made with ROE alone. ✅

**Remaining in v0.6:** rotated colliders (axis-aligned only today) and
real-screen verification (editor Play look/feel, Windows, Mac).

**Release gate:** a small game can be authored, played with physics and input,
and stopped without destroying the authored scene.

## v0.7 — 2D, Audio, Animation, and Omni Script

**Implementation status, audio foundation slice (2026-12-29):** minimal sound foundation in `engine/audio/` with no new external library. `roe::DecodeWavBytes`/`LoadWavFile` read uncompressed 16-bit PCM WAV (mono and stereo, 4-192 kHz); files over 32 MiB or 4,000,000 frames, truncated/corrupt chunks, compressed encodings, 8/24/32-bit depth and more than two channels are rejected with clear errors. References resolve only inside the project `Assets/` folder (`ResolveAudioAssetPath`: absolute paths, drive prefixes, `..` traversal, symlinks escaping `Assets/`, non-`.wav` and missing files rejected; `Assets/<name>.wav` and bare names resolved under `Assets/`). `roe::AudioEngine` loads sounds, plays overlapping voices (up to 64), stops a voice or all voices, sets master volume and per-voice volume, and mixes stereo float frames at 48 kHz; the C ABI is in `roe_audio_c_api.h`. On Linux ALSA is loaded with `dlopen` (`libasound.so.2`) so no build dependency is needed; if the library or device is missing (or the device is lost) the engine stays silent and playback state keeps running. Partial device writes are completed by writing the remainder (`WriteAllAudioFrames`); recovery runs only on negative errors. Added `roe_audio_tests` to CTest (WAV decode, rejection cases, `Assets/` reference rules, volume, overlapping voices, stop, partial-write/recover). NOT verified: real sound on a physical audio device, Windows/Mac audio output (silent fallback only), MP3/OGG and music looping (explicitly out of scope). Editor/Omni Script connection is a later slice.

**Implementation status, 2D foundation slice 1 (2026-12-28):** native 2D sprite foundation. `roe::Sprite2D` (`engine/scene/include/roe_sprite.h`) stores a portable `Assets/` image reference, width/height and `sort_order` (ascending draws back to front); position and 2D rotation come from the entity `Transform` (rotation.z, degrees, matching the scene convention). Scene documents gain an optional per-object `"sprite"` object (`texture`, `size`, `order`); document version stays 3, old files without it load unchanged, unknown sprite fields survive load -> save, and legacy v1/v2 world-space transforms still migrate. References outside the project `Assets/` folder (absolute paths, drive prefixes, `..`, symlinks escaping `Assets/`) and unsupported formats are rejected with clear errors in the parser, serializer, C API and `roe check`; actual decoding reuses the existing PNG/JPEG/BMP/PPM loader (`LoadSpriteImage` / `LoadSpriteTexture`). Broken values are rejected using the existing cap style: size in (0, 1000], position <= 1e6, scale <= 1000, rotation <= 10000 radians, whole-number order within +/-1e6, plus finite checks. Drawing is connected to the existing Vulkan entry: `MeshDraw::overlay2d` selects an overlay pipeline (depth test/write off, alpha blending), `RenderIndexedMeshes`/`PresentMeshes` accept sprite draws in the same render pass, `roe_sprite_renderer.h` collects and sorts sprites, and `roe_sprite_vulkan.h` builds them from the existing quad/texture upload path (no new third-party library). The native viewport draws scene sprites and uses an orthographic camera for pure-2D scenes; `RoeScene_SetSprite`/`ClearSprite`/`GetSprite` expose sprites through the C ABI. Verified locally (CMake build + CTest, 9/9 non-Vulkan tests; `roe_vulkan_tests` on Mesa llvmpipe including pixel checks that higher order covers lower order and size/position map to pixels; `roe_native_viewport` compiled with Vulkan + GLFW/X11 from a local prefix). NOT done in this slice: editor 2D authoring UI/tools, animation, Omni Script, and real-screen viewport display (no display in this environment, so the viewport was compiled, not run).

**Implementation status, 2D authoring slice 2 (2026-12-28):** editor 2D authoring, framing fix, minimal 2D physics and minimal text. Editor: `editor/src/sprite-sync.js` (normalization, document conversion, defaults, `Assets/`-only reference validation with the native caps), asset-card "2Dに置く" button (existing click-to-apply-material kept), drop with no selection places a sprite, toolbar 2D Sprite/Text buttons, Inspector sprite section (enabled, image, width, height, order; rotation stays Transform rotation Z) and text section (enabled, content, size, order, color), flat viewport previews, load restores sprite/text objects, save writes `"sprite"`/`"text"` explicitly with unknown inner fields preserved, Tauri `native_set_sprite`/`native_set_text` with readback plus save-time sync. Framing: pure `SpriteBounds2D`/`OrthographicHeightForBounds` in `roe_sprite_renderer.h` (rotated half-extents, union bounds, aspect-aware height) used by the native viewport, so wide/rotated sprites and text are not cropped. 2D physics: `PhysicsBody::plane2d` (Z position/velocity fixed, rotation Z only) applied automatically to sprite physics and via document `"plane2d": true`; collider box derived from sprite size; gravity rest and box-box stacking tested; Play input for a 2D target is A/D + Space, W/S ignored for depth, in both native play and the browser-preview mirror; enabling physics on a sprite in the editor uses sprite-sized defaults. Text: `Text2D` component and document `"text"` object (content, size, order, RGBA color), C API `RoeScene_SetText`/`ClearText`/`GetText`, glyphs generated from an in-house 3x5 table (no new external component) and drawn through the same sorted overlay path with a content-keyed texture cache. Printable ASCII only — Japanese text is not supported yet and is rejected with a clear error in the document parser, C API, editor and Tauri. Verified locally: CMake build + CTest 9/9 (new framing/text/physics/document cases inside the existing suites), editor JS tests 29/29, `rustfmt` clean. NOT verified: real-screen editor/native display, Tauri build (no GTK in this environment), Windows/Mac builds and display, Vulkan text upload on a real GPU.

**Implementation status, animation foundation slice 2 (2026-12-28):** 2D sprite flipbook animation. `roe::SpriteAnimation` (`engine/scene/include/roe_animation.h`, `engine/scene/src/roe_animation.cpp`, linked into `roe_scene`) is an optional ECS component next to `Sprite2D`: it holds an ordered list of portable `Assets/` image references (`frames`), playback speed (`fps`), a `loop` flag and a `playing` flag, plus runtime `current_frame` / `elapsed_seconds`. `AdvanceSpriteAnimation` advances frames by delta seconds (looping wraps, non-looping holds the last frame and stops), `AdvanceSceneSpriteAnimations` advances every animated entity after validating all of them first, and `PlaySpriteAnimation` / `PauseSpriteAnimation` / `ResetSpriteAnimation` / `SetSpriteAnimationFrame` control playback. Limits follow the existing sprite caps: at most 1000 frames, fps finite in (0, 1000], delta finite in [0, 1000] s, every frame checked with `IsPortableSpriteTextureReference` (absolute paths, drive prefixes, `..`, control characters and unsupported extensions rejected with clear errors, naming the frame index). Scene documents gain an optional per-object `"spriteAnimation"` object (`frames`, `fps`, `loop`, `playing`); the document version stays 3, old files without it load unchanged and do not gain the key on save, unknown animation fields survive load -> save, legacy v1/v2 world-space documents migrate while keeping the animation, and the animation requires a `sprite` object on the same object. `InstantiateSceneDocument` adds the component and the renderer entry point already used for sprites (`CollectSpriteDraws` / `AppendSceneSpriteDraws`) now draws the current frame instead of the base texture; the collector rejects escaping frames, zero/NaN fps and animations without a sprite. The native viewport advances playback each frame and switches the sprite draw's texture through `LoadSpriteTexture` (existing PNG/JPEG/BMP/PPM decoder, cached per path). C ABI: `RoeScene_SetSpriteAnimation`, `ClearSpriteAnimation`, `GetSpriteAnimation`, `GetSpriteAnimationFrame`, `PlaySpriteAnimation`, `PauseSpriteAnimation`, `AdvanceSpriteAnimations`. `roe check` validates and decodes every animation frame with `--project` and prints the frame count/fps in the hierarchy. Verified locally: CMake configure/build (Vulkan/Assimp disabled in this environment) and CTest 10/10 including the new `roe_sprite_animation_tests` (frame advancing, looping, one-shot stop, pause/resume, scene advance, collector frame selection and error cases, multi-frame PPM decoding, document round-trip and legacy load, rejection of broken values/references, C ABI). NOT verified in this slice: compiling/running `roe_native_viewport` (no Vulkan SDK/glslc in this environment, so the viewport target was not built), real-screen animation playback, Vulkan pixel readback of animated frames, animation editing UI (not done yet), animation clips/controllers, animation events.

- 2D renderer, sprites and 2D authoring.
- Animation clips and controller.
- **Omni Script:** ROE's own script language, written and running in a game
  scene. The grammar is decided and specified in
  [OMNI_SCRIPT.md](OMNI_SCRIPT.md). The minimal implementation is in:
  `.omni` is **transpiled** to C++ (not interpreted, not compiled straight
  to machine code), errors are reported against the original Omni Script
  line, `roe script check` / `roe script build` exist, and the pin-push
  proof game is rewritten in Omni Script. Still to come: editor Play
  transpiling attached scripts on the spot, `wait` actually pausing
  (recorded only for now), exact hit detection (center-distance
  approximation for now), and real-screen play verification.

**Release gate:** a user-authored Omni Script controls a running game scene
(start/update events, input, moving objects), and a small 2D scene can be
authored and played.

## v0.8 — Graphics Strengthening

- Lighting, shadows, reflections and Omni-GI.
- Fast Test vs high-quality modes; Fast Test (the minimum-spec profile)
  always keeps Omni-GI off, so weak machines can still author games.
  Omni-GI may only turn on in the recommended-spec profile.
- **Native Metal rendering for Mac.** Metal is required, not optional:
  first prove Mac runs through a translation layer, then land the real
  Metal backend here, alongside the rest of the graphics work. Windows
  stays on Vulkan; DirectX is not planned.

**Release gate:** the recommended-spec profile shows the high-quality mode
while the minimum-spec profile still authors and plays smoothly.

## v0.9 — Production Environment

- Create / run / debug / export workflow.
- Packaging, sample projects and user documentation.
- Export targets in the decided order: Windows, Mac and Linux first;
  Android and Web next; iPhone and iPad last, as generated Xcode projects
  (the author builds and signs on their own Mac — ROE does not produce a
  finished signed iOS app).

**Release gate:** a project can be exported as a distributable build for
Windows, Mac and Linux, verified by building for each platform, with the
remaining targets (Android, Web, iPhone/iPad Xcode project generation)
following the same build-it-to-prove-it rule.

## v1.0 — First Stable Release

A complete and documented 2D/3D creation workflow: author scenes, import
assets, configure materials, write scripts, run and debug games, and package
distributable builds — proven by making a real game entirely with ROE and
shipping that demo to many platforms, Godot-style. The release must have
reproducible CI, installer/build artifacts, sample projects and clear hardware
requirements.

The proof game lives in an **official project in a separate repository**,
not mixed into the engine repository: "this game was made with ROE" should
be visible on its own, and the proof is building that project for each
target — Mac, Windows, Linux, Android, Web, and iPhone/iPad (Xcode project
generation) — rather than claiming support.
