# Omni Script (prototypes)

Grammar decided 2026-12-28: see [docs/OMNI_SCRIPT.md](../../docs/OMNI_SCRIPT.md).
**Implementation has not started yet**; what is here is only the
prototype set below. Omni Script is the remaining part of **v0.7 (2D,
animation, and Omni Script)**: 2D authoring, minimal 2D physics and
minimal ASCII text are in, animation is parallel work, and no Omni
Script runs in a game scene yet.

Omni Script is ROE's own scripting language and the main path.
Direction: English-like grammar, transpiled to an existing language
(C++ first) — not interpreted, and not compiled straight to machine
code. Aim: GDScript's feature reach, written more simply than
GDScript. Scripts are `*.omni` files in a project (`project.roe`,
scenes `*.rsc`).

What is here is only the rescued prototype set, **not** wired into the
build and **not** verified as a finished feature:

- `examples/player.omni` — sample written in the decided grammar
  (W to move, Space to jump). It shows the current language; the prototype
  transpiler below cannot process it yet.
- `omnic/omnic.cpp` — prototype transpiler (simple text substitution
  for the old prototype syntax; a real implementation will be
  rewritten to the decided grammar).
- `omni_runtime.h` — small runtime header the prototype generated
  code uses.
- `runner.cpp` — prototype runner. **Linux only** (uses `dlopen`, fixed
  library path); it does not run on Windows/macOS as-is.

Undecided, and left undecided here: type inference, error reporting
(errors must point at the original Omni Script line), how `show`
values bind to the editor, and the details of signal delivery
(`send` / `on`). See the end of
[docs/OMNI_SCRIPT.md](../../docs/OMNI_SCRIPT.md).

The Swift/Kotlin/HTML/C# bridges under `../../platform/` are bridge
prototypes by design and stay outside the C++20 core; C# in particular
is a bridge candidate for people coming from Unity, not the main
language.

Generated prototype code is expected to live under
`engine/scripting/<dir>/`, so its includes (`../omni_runtime.h`,
`../../core/include/roe_api.h`) resolve.
