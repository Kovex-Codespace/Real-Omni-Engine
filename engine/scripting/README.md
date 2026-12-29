# Omni Script

Grammar decided 2026-12-28, additions 2026-12-29: see
[docs/OMNI_SCRIPT.md](../../docs/OMNI_SCRIPT.md).

**Minimal implementation landed (v0.7 slice):** `.omni` scripts are
transpiled to C++ by `roe_omnic` (or `roe script build`), and the
generated C++ runs against the host in `include/roe_omni.h`. Errors
point at the original `.omni` line. The proof game
(`examples/pin-push/Scripts/game.omni`) is transpiled at build time
and runs in `roe_omni_pin_game_tests`: hold D, pins fall, the script
counts them and shows WIN.

Not yet: editor/native Play does not compile and run attached scripts
dynamically yet, `show` values are exposed to the host but not bound
to the editor UI, `wait` is recorded rather than blocking, and hit
detection is an approximate centre-distance check. Real-screen play
and Windows/Mac remain unverified.

- `include/roe_omni.h` — Value, Host, Script base, transpiler API.
  Generated code includes only this header.
- `src/roe_omni_transpiler.cpp` — parser + C++ code generation.
- `src/roe_omni_host.cpp` — object table, input, events, hit/leave.
- `src/roe_omnic_main.cpp` — `roe_omnic <in.omni> <out.cpp> [Stem]`.
- `examples/player.omni` — small sample in the decided grammar.

The older prototype set (`omnic/`, `omni_runtime.h`, `runner.cpp`)
predates the decided grammar and is kept as a rescued prototype; it
is not wired into the build and the new transpiler replaces it.

The Swift/Kotlin/HTML/C# bridges under `../../platform/` are bridge
prototypes by design and stay outside the C++20 core; C# in particular
is a bridge candidate for people coming from Unity, not the main
language.
