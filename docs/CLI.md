# Real Omni Engine CLI (`roe`)

The GUI editor is the main way to build a game. The CLI is a second,
first-class entry point sharing the same engine core and scene format:
a project created here opens in the editor, and vice versa. It is also
the surface an AI assistant can drive (writing scripts, placing
objects) without a display.

Build it with the rest of the engine:

```sh
cmake -S . -B build -DROE_ENABLE_VULKAN=ON
cmake --build build --target roe roe_native_viewport
```

## Commands

```text
roe version
roe new <dir>
roe check <scene-file> [--project <dir>]
roe run <scene-file> [--project <dir>] [--frames N]
roe import <model-file> --project <dir>
roe script check <file.omni>
roe script build <file.omni> [-o <out.cpp>]
roe build --target <linux|windows|mac|android|web|iphone|ipad> --project <dir> [--out <dir>]
roe --help
```

Exit codes: `0` success, `1` runtime/validation failure, `2` usage error.

- `roe new <dir>` creates `project.roe`, `Assets/`, `Scenes/`,
  `Scripts/` and a starter `Scenes/Main.rsc`
  (ground, cube, ball) in the editor's scene format. It refuses to
  overwrite a non-empty directory.
- `roe check <scene-file> [--project <dir>]` validates the scene with
  the engine parser, instantiates it into a native scene, and prints
  the object count, hierarchy, and any material summary. Escaping
  references (`..` or absolute paths) always fail. With `--project`,
  portable model references (`Assets/<name>`) and material texture
  references (`material.baseColorTexture`, `.png`/`.bmp`/`.ppm`)
  must resolve inside `<project>/Assets/` (symlinks escaping the
  project are rejected), exist as regular files, and decode as images.
  Models are imported and their embedded/bundled material textures are
  validated the same way. 2D sprite textures (`sprite.texture`,
  `.png`/`.jpg`/`.jpeg`/`.bmp`/`.ppm`) must also resolve inside
  `<project>/Assets/` and decode; escaping references always fail.
  The same applies to every frame of a `spriteAnimation` (`frames`,
  `fps`, `loop`, `playing`): each frame reference must stay inside
  `<project>/Assets/` and decode, and the hierarchy printout shows
  the animation's frame count, fps, loop mode and stopped state.
- `roe import <model-file> --project <dir>` copies a `.glb`, `.gltf`
  or `.fbx` model into `<project>/Assets/` (identical bytes are
  reused, name collisions get a `-2`, `-3`, ... suffix) and prints
  the portable reference to use as a scene object's `"source"`. When
  the build has the Assimp importer, the model is validated by
  instantiating it; a model that fails is removed again. Without
  Assimp the copy still happens and the output says plainly that it
  was not validated.
- `roe run <scene-file> [--project <dir>] [--frames N]` validates the
  scene, then launches `roe_native_viewport` rendering it in a real
  GLFW/Vulkan window. The viewport executable is located via
  `ROE_NATIVE_VIEWPORT` (authoritative when set), next to the `roe`
  executable, in `./build`, or on `PATH`. When it cannot be found,
  `roe run` fails with build instructions instead of pretending.

## Example loop

```sh
roe new MyGame
roe import ~/models/robot.glb --project MyGame
roe check MyGame/Scenes/Main.rsc --project MyGame
roe run MyGame/Scenes/Main.rsc --project MyGame
```

Older projects using `project.roe.json` and `Scenes/MainScene.roe.scene.json` still open and check; new projects use `project.roe` and `Scenes/Main.rsc`. Scripts keep the `.omni` extension.

- `roe build --target ...` generates the per-target build tree (see docs/PLATFORM_BUILD.md for honest per-target status: Linux verified, Windows/Mac CI matrix, Android/Web skeleton, iPhone/iPad Xcode generation only).
