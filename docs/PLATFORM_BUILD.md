# Platform build verification

ROE targets **Windows, Mac and Linux**. Support is proven by building for
each platform (Godot-style), not claimed.

## What CI checks

`.github/workflows/cpp-build.yml` should have two jobs. The full updated
workflow text is kept in `docs/cpp-build-workflow.yml.txt` until it is
pasted into `.github/workflows/cpp-build.yml` (the automation account
cannot edit workflow files).

- `build-and-test` (Ubuntu): full engine build + tests, Tauri shell check,
  editor frontend build and UI screenshots. Runs on push to `agent/**`,
  pull requests and manual dispatch.
- `platform-build` (Ubuntu / Windows / macOS matrix): engine + CLI +
  native viewport build, tests, and Tauri shell `cargo check` on each OS.
  Runs on pull requests and manual dispatch only, to keep private-repo
  Actions minutes (especially macOS) under control. Each job uploads the
  `roe` CLI and `roe_native_viewport` binaries as artifacts.

The matrix configures with strict options so a green run cannot hide a
silently dropped feature:

```text
-DROE_REQUIRE_VULKAN=ON
-DROE_REQUIRE_ASSIMP=ON
-DROE_REQUIRE_NATIVE_VIEWPORT=ON
```

With these ON, a missing Vulkan SDK / glslc, Assimp, or GLFW viewport
fails the configure step. Local builds keep the lenient default (features
turn off with a visible message when dependencies are absent).

## Per-platform notes

- **Windows**: Vulkan (DirectX is intentionally not used; Vulkan covers
  Windows, and a second renderer would double the maintenance). Assimp
  comes from vcpkg in CI. MSVC builds use `/utf-8` so Japanese text in
  sources cannot break or garble the build.
- **Mac**: Vulkan runs through MoltenVK for now. **Metal is required**
  long-term (Mac has no native Vulkan), but the Metal renderer itself is
  not built yet; this verification only proves the code builds and tests
  pass on macOS. Native Metal is planned with the v0.8 graphics work if
  MoltenVK performance is not enough.
- **Linux**: development base, CLI included. The native viewport needs
  X11 development libraries to build GLFW.

## Honest limits

- A green matrix proves configure + build + tests + editor shell check on
  each OS. It does **not** prove on-screen display, input feel, or
  performance on real Windows/Mac hardware.
- Editor packaging (installer/app bundle) and code signing are not part
  of this yet.
- iPhone/iPad are last; Android comes before them.
