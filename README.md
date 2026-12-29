# Real Omni Engine

**Less Bloat. More Graphics.**

Real Omni Engine (ROE) is a lightweight, extensible 2D/3D game engine written in **C++20**. The goal is to squeeze an ordinary PC hard and be the strongest engine on it — no high-end PC required. ROE deliberately avoids the accumulated bloat and legacy weight of engines like Unity: features earn their place, and difficulty is subtracted rather than piled on.

> **Status:** in active development. v0.6 (physics and game execution) is in on the working branch; this is not yet a 1.0 release. Real on-screen display, Windows/Mac builds, and minimum-spec hardware have **not** been verified yet — see "Current state and honest limits" below.

## Hardware targets

These are **targets, not measured results**. ROE has not yet been measured on minimum-spec hardware; that verification is still ahead.

| | Minimum (target) | Recommended (target) |
|---|---|---|
| CPU | 4 cores | 6–8 cores |
| RAM | 8 GB | 16 GB |
| GPU | GTX 1060 / RX 580 class | RTX 3060 / RX 6600 class |
| VRAM | 4 GB | 6–8 GB |

The positioning target is **above Unity, below Unreal** in required specs: stronger graphics than Unity without Unreal-class hardware demands. The minimum profile ("Fast Test") must always run with Omni-GI disabled; Omni-GI is a future high-quality mode (v0.8), not something that exists today.

See [System Requirements](docs/SYSTEM_REQUIREMENTS.md) for the runtime profiles.

## Platforms

ROE targets **Mac, Windows, Linux, Android, Web, iPhone, and iPad**, in
this order:

1. **Windows, Mac, and Linux first** — Windows is the obvious main
   platform; Mac is not abandoned (dropping the creator segment would be
   foolish); Linux is the development base, with the CLI.
2. **Android and Web next.**
3. **iPhone and iPad last** — ROE does not produce a finished, signed iOS
   app; it generates an **Xcode project** that the game's author opens on a
   Mac and builds themselves. Signing and Apple Developer Program
   registration are the author's side, not ROE's job.

Current reality, stated plainly: development and verification so far are centered on **Linux/Ubuntu with Vulkan**. Windows and Mac builds and display are **not yet verified**. DirectX is **not planned**: Windows uses Vulkan, so a second Windows rendering backend would only double the work. A **Metal backend is required** for Mac and is not implemented yet; the plan is to first prove Mac runs through a translation layer, then write the native Metal backend together with the v0.8 graphics strengthening. Until then Mac rendering is not verified. The core, scene/asset formats, and CLI are kept common across platforms; differences are confined to rendering, windowing, and export.

## How you use it

- **GUI first:** the editor is the main way to build games — scene hierarchy, inspector, asset browser, drag-and-drop placement, and material editing.
- **CLI also possible:** the `roe` command shares the same core and scene format (`roe new`, `roe check`, `roe import`, `roe run`). See [docs/CLI.md](docs/CLI.md).

## Current state and honest limits

**Done through v0.6** (assets / models / materials / textures, physics and game execution):

- C++20 core with a stable C API; scene, entities, transforms, hierarchy, components.
- Native Vulkan rendering, including a real native window/swapchain path (not an image-copy preview).
- Model import (glTF/GLB and FBX via Assimp; OBJ is intentionally not supported), scene save/reload with portable `Assets/` references.
- Materials with base color and textures: PNG/JPEG/BMP/PPM decoding built in, embedded/bundled model textures connected to real rendering, missing or outside-project texture references rejected with clear errors.
- Editor: hierarchy/inspector sync with the native scene, selection and gizmos, asset browser listing the real project `Assets/` folder, drag-to-place, material editing reflected in save/reload and the native window.
- `roe` CLI sharing the editor's scene format.
- Physics: in-house rigid bodies, box/sphere and rotated-box colliders, gravity, friction and restitution; editor Play/Stop with WASD + Space input; a small proof game (`examples/pin-push/`) playable in form from the editor.
- **v0.7 2D (foundation + authoring):** `Sprite2D` scene component (size and draw order; position and 2D rotation from the entity transform), portable `Assets/` image references decoded by the existing PNG/JPEG/BMP/PPM loader (outside references rejected with clear errors), scene-document `"sprite"` object that survives save/reload while older files keep loading, bounded values matching the existing caps, 2D overlay draws connected to the existing Vulkan entry point, native viewport sprite drawing with an orthographic camera for pure 2D scenes, C API, and `roe check` validation. The editor can now place sprites (asset-card "2Dに置く" button, drop with no selection, toolbar), edit image/size/order in the Inspector, and syncs them to the native scene with readback on edit and save. Pure-2D framing accounts for width, viewport aspect and rotation, so wide or rotated sprites are not cropped. Minimal 2D physics: sprite physics (or an explicit `"plane2d": true`) constrains bodies to their authored plane (Z fixed, rotation Z only), the collider box follows the sprite size, gravity/box collisions work in the plane, and Play input for a 2D target is A/D + Space (W/S do not move it in depth), mirrored in the browser preview. Minimal text: a `"text"` component (content, size, order, color) drawn through the same overlay path from a built-in glyph table — printable ASCII letters/digits/symbols only; **Japanese text is not supported yet** and is rejected with a clear error. Omni Script is separate v0.7 work.
- **v0.7 second slice — 2D sprite flipbook animation:** `SpriteAnimation` scene component (`engine/scene/include/roe_animation.h`) holding an ordered frame list of portable `Assets/` image references, playback speed in frames per second (0 < fps <= 1000), a loop flag and a playing flag; `AdvanceSpriteAnimation` / `AdvanceSceneSpriteAnimations` advance playback (looping wraps, one-shot stops on its last frame), `PauseSpriteAnimation` / `PlaySpriteAnimation` stop and resume on the current frame. Limits match the sprite caps (at most 1000 frames, finite values only; non-finite, negative or out-of-range values are rejected with clear errors). Scene documents gain an optional per-object `"spriteAnimation"` object (`frames`, `fps`, `loop`, `playing`); the document version stays 3, old files load unchanged, unknown fields survive load -> save, and legacy v1/v2 files migrate while keeping the animation. The existing sprite renderer path draws the current frame (the collector rejects escaping frames, animations without a sprite and out-of-range frames with clear errors), the native viewport advances playback each frame and switches textures through the existing image loader, `RoeScene_SetSpriteAnimation` / `ClearSpriteAnimation` / `GetSpriteAnimation` / `GetSpriteAnimationFrame` / `PlaySpriteAnimation` / `PauseSpriteAnimation` / `AdvanceSpriteAnimations` expose it through the C ABI, and `roe check` validates every animation frame reference and decodes it with `--project`. Animation editing UI and Omni Script are not part of this slice.
- **v0.7 audio foundation (first slice):** `engine/audio/` reads 16-bit PCM WAV (mono and stereo) referenced only through portable `Assets/` paths (absolute paths, drive prefixes, `..` traversal and symlink escapes rejected), decodes it with no external library, and plays it through an `AudioEngine` with play, stop, master volume, per-voice volume and overlapping sound effects. Oversized files (more than 32 MiB or 4,000,000 frames) and malformed, truncated, compressed or non-16-bit files are rejected with clear errors. On Linux an available ALSA library/device is opened through `dlopen`; without an audio device the engine keeps running silently (playback state, mixing and stop still work). The C ABI is in `roe_audio_c_api.h`. Real sound output on a physical device, Windows/Mac audio output, MP3/OGG and music looping are not done yet.
- **v0.7 Omni Script (minimal implementation):** `.omni` scripts are transpiled to C++ (`engine/scripting/`, errors reported against the original script line), with `roe script check` / `roe script build`, a host API for object position, text, key input and hit/leave events, and the pin-push proof game rewritten in Omni Script (`examples/pin-push/Scripts/game.omni`). Editor Play does not yet transpile attached scripts on the spot, `wait` is recorded but does not pause yet, and hit detection is a center-distance approximation.

**Not yet verified / not yet done:**

- Real on-screen display on actual hardware (development/CI environments have no display; confirmation is deferred, not claimed).
- Windows and Mac builds and display. DirectX is intentionally not planned (Windows uses Vulkan); Metal is required for Mac but not implemented yet.
- Minimum-spec hardware measurement (the specs above are targets).
- JPEG support covers 8-bit baseline/extended sequential DCT (grayscale/YCbCr, 1..4 sampling, restart intervals). Progressive JPEG, arithmetic-coded JPEG, CMYK and non-8-bit JPEG are rejected with a clear error. Real FBX embedded-image files are not yet verified.
- Rotated-box colliders are implemented and numerically tested, but real-screen Play has not been verified. Rotational motion (toppling/rolling rotation) is not implemented yet.
- 2D authoring, 2D physics, ASCII text, the sprite flipbook animation foundation, the audio foundation and the minimal Omni Script implementation are in; Japanese text, 2D sprites behind 3D, animation clips/controllers beyond sprite flipbooks, animation events and the animation editing UI are not done. Editor sprite/text display and animation playback on a real screen, the Tauri build, and Windows/Mac display remain unverified. Audio playback has been tested by mixing frames and by running without a device; real sound from a speaker/headphone output has **not** been verified, and Windows/Mac builds currently use silent output only.

## Roadmap

Version numbering follows the project spec:

- **v0.1** — basic engine structure. ✅
- **v0.2** — GPU mesh/rendering foundation. ✅
- **v0.3** — native engine connection. ✅
- **v0.4** — native Scene Editor. ✅ (real-screen verification still pending)
- **v0.5** — assets, models, materials, textures. ✅
- **v0.6** — physics and game execution. ✅ (real-screen verification remains)
- **v0.7** — 2D, animation, audio, and **Omni Script** (grammar decided in [docs/OMNI_SCRIPT.md](docs/OMNI_SCRIPT.md); 2D authoring/physics/text, sprite flipbook animation and audio foundations in; minimal Omni Script implementation in, proof game rewritten in it).
- **v0.8** — graphics strengthening: lighting, shadows, reflections, Omni-GI (Fast Test / minimum-spec profile always keeps Omni-GI off); native Metal rendering for Mac (translation layer first to prove Mac runs).
- **v0.9** — production environment: create / run / debug / export workflow, for the targets in order (Windows/Mac/Linux, then Android/Web, then iPhone/iPad as generated Xcode projects).
- **v1.0** — formal release, proven by making a real game entirely with ROE. The official proof project lives in a separate repository, not mixed into the engine, and is built for each target to prove it, Godot-style.

See [docs/ROADMAP.md](docs/ROADMAP.md) for the detailed record.

## Scripting

**Omni Script** is ROE's own script language and the main path: English-like grammar, aiming to be simpler than GDScript. It will be **transpiled** to an existing language (C++ first) — not interpreted (too slow) and not compiled straight to machine code.

**C#** is kept as a bridge candidate to welcome people coming from Unity, the same reason Godot offers C#. Swift, Kotlin, and Web bridges also exist as prototypes.

Omni Script lands in **v0.7**: the minimal implementation transpiles `.omni` to C++ and runs the pin-push proof game; editor Play integration is still to come. C# and the Swift/Kotlin/Web bridges remain **prototypes: not wired into the build and not verified** (`platform/`).

## Repository layout

- `engine/core/` — lifecycle, foundational runtime, stable C API
- `engine/scene/` — scenes, entities, transforms, hierarchy, components, materials, 2D sprites, scene documents
- `engine/config/` — runtime profiles and hardware policy
- `engine/renderer/` — Vulkan backend, image decoding, texture rendering
- `engine/assets/` — model import (glTF/GLB/FBX) and asset references
- `engine/audio/` — 16-bit PCM WAV loading and sound-effect playback
- `engine/scripting/` — Omni Script transpiler (to C++) and host API
- `engine/tests/` — native regression tests
- `editor/` — the GUI editor (Tauri shell; the engine core stays C++20)
- `apps/` — `roe` CLI and the native viewport application
- `platform/` — OS bridge prototypes (Apple/Android/Web/C#; not part of the active build yet)
- `docs/` — roadmap, CLI, system requirements, and design notes

## Build

Requirements: CMake 3.20+, a C++20 compiler, and Ninja (optional). Vulkan and Assimp are optional components; without them the corresponding features are skipped with a clear message rather than silently faked.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

This path is verified on Linux/Ubuntu. Windows and Mac builds are not yet verified.

## License and terms

ROE is being prepared for public source availability under a royalty-style model: free to start, with a revenue share only after a game earns above a threshold. The numbers and the final legal text are **not decided yet**; see the draft outline in [docs/TERMS_DRAFT.md](docs/TERMS_DRAFT.md). That draft is not a finished license and grants no rights by itself. Until final terms are published, all rights are reserved by the author; please don't redistribute the code.

Third-party components keep their own licenses; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
