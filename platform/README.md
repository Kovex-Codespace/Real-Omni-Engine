# Platform bridges (prototypes)

These are bridge prototypes rescued from the old `legacy/` folder. They are
**not** part of the build, **not** verified on real devices, and do not mean
the platform is supported yet.

- `apple/` — Swift bridge prototype. Key input only; `update` does not call
  `Roe_Tick` yet.
- `android/` — Kotlin + JNI bridge prototype. Key input only; `nativeUpdate`
  does not call `Roe_Tick` yet.
- `web/` — static HTML face only. Nothing runs yet.
- `csharp/` — C# bridge candidate (for people coming from Unity). The main
  scripting language is Omni Script, not C#.

Bridges talk to the engine only through the C API
(`engine/core/include/roe_api.h`) and stay outside the C++20 core.
Key numbers follow `RoeKey` in that header:
W=0, S=1, A=2, D=3, Space=4, Shift=5, Ctrl=6, E=7, Q=8, Escape=9.
