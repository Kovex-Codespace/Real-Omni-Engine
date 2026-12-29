# Platform build verification

ROE targets **Mac, Windows, Linux, Android, Web, iPhone and iPad**.
Support is proven by building for each platform, not claimed. On every
engine change (pull request, push to `main`/`agent/cpp-engine-revival`)
the proof project `examples/pin-push` is generated/built per target.

## `roe build`

```sh
roe build --target <linux|windows|mac|android|web|iphone|ipad> \
  --project <dir> [--out <dir>]
```

Writes `<out>/<target>/` with the game files, target files and
`roe-build-manifest.json` carrying an honest status:

| Target | Status | What generation gives you |
| --- | --- | --- |
| Linux | verified-in-ci | CMake build plan; engine+tests green in CI |
| Windows | ci-matrix | CMake build plan; CLI/core built on Windows runner |
| Mac | ci-matrix | CMake build plan; CLI/core built on macOS runner. Metal not yet |
| Android | skeleton | Gradle + manifest + JNI CMake; native libs cross-compile with NDK. No finished APK yet |
| Web | skeleton | HTML + Emscripten CMake; core compiles to WASM. Canvas rendering/input not wired |
| iPhone | generate-only | Xcode project. Open on a Mac, set signing, build there |
| iPad | generate-only | Xcode project (iPad device family). Same signing rule |

iPhone/iPad signing and developer registration are the game maker's
job; ROE never produces a finished signed Apple app directly.

## CI

`.github/workflows/cpp-build.yml` runs the full Linux build/test job.
The target-proof jobs (desktop matrix, Android NDK cross-compile, Web
Emscripten compile, iPhone/iPad Xcode generation + `xcodebuild -list`)
are in the paste-ready workflow handed to the maintainer, because the
automation account cannot edit workflow files. Until that paste lands,
only Linux is proven on every change; the other jobs are prepared, not
running.

Desktop/Android/Web proof builds configure with Vulkan/Assimp/native
viewport OFF: they prove the portable core + CLI + generation, not the
renderer on that platform. Strict full-feature verification
(`ROE_REQUIRE_VULKAN/ASSIMP/NATIVE_VIEWPORT`) remains the later step.

## Honest limits

- A green build does not prove on-screen display, input feel, sound or
  performance on real Windows/Mac/Android/Web/iPhone/iPad hardware.
- Android APK packaging/signing, Web canvas rendering, Apple Metal
  rendering and editor packaging are not done.
- Fast Test must never enable Omni-GI, on any target.
