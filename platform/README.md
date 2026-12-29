# Platform bridges (prototypes)

These are bridge prototypes rescued from the old `legacy/` folder. They
are **not** part of the build, **not** verified on real devices, and do
not mean the platform is supported yet. They stay by design: bridges
are how other languages and platforms talk to the engine, while
**Omni Script (`*.omni`) is the main scripting language** — grammar
decided, implementation not started yet; see
[docs/OMNI_SCRIPT.md](../docs/OMNI_SCRIPT.md).

ROE's targets are **Mac, Windows, Linux, Android, Web, iPhone, and
iPad**, worked on in this order: Windows/Mac/Linux first, then
Android/Web, then iPhone/iPad. For iPhone and iPad ROE will only
**generate an Xcode project**; the person who made the game opens it on
a Mac and builds, signs, and ships it there. Signing and developer
registration are not ROE's job, and no finished iPhone/iPad app comes
out of ROE directly.

- `apple/` — Swift bridge prototype (Mac/iPhone/iPad side). Key input
  only; `update` does not call `Roe_Tick` yet. A Metal backend is
  required for Mac and is not implemented yet.
- `android/` — Kotlin + JNI bridge prototype. Key input only;
  `nativeUpdate` does not call `Roe_Tick` yet.
- `web/` — static HTML face only. Nothing runs yet.
- `csharp/` — C# bridge candidate (for people coming from Unity). The
  main scripting language is Omni Script, not C#.

Bridges talk to the engine only through the C API
(`engine/core/include/roe_api.h`) and stay outside the C++20 core.
Key numbers follow `RoeKey` in that header:
W=0, S=1, A=2, D=3, Space=4, Shift=5, Ctrl=6, E=7, Q=8, Escape=9.
