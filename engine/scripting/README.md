# Omni Script (prototypes)

Grammar decided 2026-12-28: see [docs/OMNI_SCRIPT.md](../../docs/OMNI_SCRIPT.md).
Not implemented yet; what is here is only the prototype set below.

Omni Script is ROE's own scripting language. Direction: English-like grammar,
transpiled to an existing language (C++ first) — not interpreted, and not
compiled straight to machine code. Aim: simpler than GDScript.

What is here is only the rescued prototype set, **not** wired into the build
and **not** verified as a finished feature:

- `examples/player.omni` — sample script (WASD movement).
- `omnic/omnic.cpp` — prototype transpiler (simple text substitution;
  a real implementation will be rewritten).
- `omni_runtime.h` — small runtime header the generated code uses.
- `runner.cpp` — prototype runner. **Linux only** (uses `dlopen`, fixed
  library path); it does not run on Windows/macOS as-is.

Generated code is expected to live under `engine/scripting/<dir>/`, so its
includes (`../omni_runtime.h`, `../../core/include/roe_api.h`) resolve.
