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

ROE targets **Windows, Mac, and Linux**:

- **Windows** — the obvious main platform.
- **Mac** — not abandoned; dropping the creator segment would be foolish.
- **Linux** — the development base, with the CLI.

Current reality, stated plainly: development and verification so far are centered on **Linux/Ubuntu with Vulkan**. Windows and Mac builds and display are **not yet verified**. DirectX is **not planned**: Windows uses Vulkan, so a second Windows rendering backend would only double the work. A **Metal backend is required** for Mac and is not implemented yet; until then Mac rendering is not verified. The core, scene/asset formats, and CLI are kept common across platforms; differences are confined to rendering, windowing, and export.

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
- **v0.7 audio foundation (first slice):** `engine/audio/` reads 16-bit PCM WAV (mono and stereo) referenced only through portable `Assets/` paths (absolute paths, drive prefixes, `..` traversal and symlink escapes rejected), decodes it with no external library, and plays it through an `AudioEngine` with play, stop, master volume, per-voice volume and overlapping sound effects. Oversized files (more than 32 MiB or 4,000,000 frames) and malformed, truncated, compressed or non-16-bit files are rejected with clear errors. On Linux an available ALSA library/device is opened through `dlopen`; without an audio device the engine keeps running silently (playback state, mixing and stop still work). The C ABI is in `roe_audio_c_api.h`. Real sound output on a physical device, Windows/Mac audio output, MP3/OGG and music looping are not done yet.
- **v0.7 first slice — 2D sprite foundation:** `Sprite2D` scene component (size and draw order; position and 2D rotation from the entity transform), portable `Assets/` image references decoded by the existing PNG/JPEG/BMP/PPM loader (outside references rejected with clear errors), scene-document `"sprite"` object that survives save/reload while older files keep loading, bounded values matching the existing caps, 2D overlay draws connected to the existing Vulkan entry point, native viewport sprite drawing with an orthographic camera for pure 2D scenes, C API, and `roe check` validation. Editor 2D authoring tools, animation, and Omni Script are not part of this slice.

**Not yet verified / not yet done:**

- Real on-screen display on actual hardware (development/CI environments have no display; confirmation is deferred, not claimed).
- Windows and Mac builds and display. DirectX is intentionally not planned (Windows uses Vulkan); Metal is required for Mac but not implemented yet.
- Minimum-spec hardware measurement (the specs above are targets).
- JPEG support covers 8-bit baseline/extended sequential DCT (grayscale/YCbCr, 1..4 sampling, restart intervals). Progressive JPEG, arithmetic-coded JPEG, CMYK and non-8-bit JPEG are rejected with a clear error. Real FBX embedded-image files are not yet verified.
- Rotated-box colliders are implemented and numerically tested, but real-screen Play has not been verified. Rotational motion (toppling/rolling rotation) is not implemented yet.
- Animation and Omni Script are v0.7 (below) and not current features. The 2D sprite foundation and audio foundation are in (first v0.7 slices); editor 2D authoring tools are not yet done.
- Audio playback has been tested by mixing frames and by running without a device. Real sound from a speaker/headphone output has **not** been verified, and Windows/Mac builds currently use silent output only.

## Roadmap

Version numbering follows the project spec:

- **v0.1** — basic engine structure. ✅
- **v0.2** — GPU mesh/rendering foundation. ✅
- **v0.3** — native engine connection. ✅
- **v0.4** — native Scene Editor. ✅ (real-screen verification still pending)
- **v0.5** — assets, models, materials, textures. ✅
- **v0.6** — physics and game execution. ✅ (real-screen verification remains)
- **v0.7** — 2D, animation, audio, and **Omni Script** (grammar decided in [docs/OMNI_SCRIPT.md](docs/OMNI_SCRIPT.md); 2D sprite and audio foundations started; Omni Script implementation not started yet, converter prototype only).
- **v0.8** — graphics strengthening: lighting, shadows, reflections, Omni-GI; Fast Test vs high-quality modes.
- **v0.9** — production environment: create / run / debug / export workflow.
- **v1.0** — formal release, proven by making a real game entirely with ROE and shipping that demo to many platforms, Godot-style.

See [docs/ROADMAP.md](docs/ROADMAP.md) for the detailed record.

## Scripting

**Omni Script** is ROE's own script language and the main path: English-like grammar, aiming to be simpler than GDScript. It will be **transpiled** to an existing language (C++ first) — not interpreted (too slow) and not compiled straight to machine code.

**C#** is kept as a bridge candidate to welcome people coming from Unity, the same reason Godot offers C#. Swift, Kotlin, and Web bridges also exist as prototypes.

Omni Script lands in **v0.7**, written and running in a game scene. Today all of these — Omni Script, C#, Swift/Kotlin/Web — are **prototypes: not wired into the build and not verified**. They live in `engine/scripting/` and `platform/` and stay outside the C++ core.

## Repository layout

- `engine/core/` — lifecycle, foundational runtime, stable C API
- `engine/scene/` — scenes, entities, transforms, hierarchy, components, materials, 2D sprites, scene documents
- `engine/config/` — runtime profiles and hardware policy
- `engine/renderer/` — Vulkan backend, image decoding, texture rendering
- `engine/audio/` — 16-bit PCM WAV loading and sound-effect playback
- `engine/assets/` — model import (glTF/GLB/FBX) and asset references
- `engine/scripting/` — Omni Script prototypes (not part of the active build yet)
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
