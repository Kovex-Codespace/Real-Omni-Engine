# Omni Script — grammar

Omni Script is Real Omni Engine's main scripting language.

- English-like grammar. The aim is GDScript's feature reach, written more
  simply than GDScript: same reach, less difficulty.
- Transpiled to an existing language (C++ first). It is not interpreted,
  and it is not compiled straight to machine code.
- C# is not the main path. It is a bridge candidate for attracting people
  from Unity; Omni Script stays the main language.

**Status: grammar decided, implementation not started yet.** The grammar
below was decided on 2026-12-28 and is part of **v0.7 (2D, animation,
and Omni Script)**. The 2D work has landed (editor sprite placement,
minimal 2D physics, minimal ASCII text); animation is parallel work.
Omni Script itself is still only this specification plus the rescued
prototype under `engine/scripting/` (simple text substitution), which
does not implement this grammar and will be rewritten. Nothing here runs
in a game scene yet.

Files: a project is `project.roe`, a scene is `*.rsc` (for example
`Scenes/Main.rsc`), and a script is `*.omni`. Older project/scene names
(`project.roe.json`, `*.roe.scene.json`) still open; scripts have always
been `.omni`.

Targets are **Mac, Windows, Linux, Android, Web, iPhone, and iPad**, in
that order of work: Windows/Mac/Linux first, then Android/Web, then
iPhone/iPad. For iPhone and iPad ROE will only **generate an Xcode
project**; the person who made the game opens it on a Mac and builds,
signs, and ships it there. Signing and developer registration are not
ROE's job. The Swift/Kotlin/HTML/C# files under `platform/` are bridge
prototypes by design — they stay, they are not the main scripting path,
and they are not verified on real devices yet.

## Blocks and variables

Blocks are decided by indentation. No braces, no closing word.

Variables need no declaration; assignment alone creates them.

```
speed = 5
health = 100
```

Because a typo would silently create a new variable, the transpiler is
expected to warn when a new name looks like a misspelling of an existing
one. (Transpiler-side work, not grammar.)

## Functions

Defined with `do`, called with parentheses, answer with `return`.

```
do jump:
    move up by jump_power

do damage(amount):
    health = health - amount
    return health

damage(10)
```

`return` stays `return` — a word many people already know — rather than
`give back`.

## Conditions: words only

Comparisons are words, never symbols. Arithmetic symbols stay.

```
if health is 0:
    delete self

if state is not "jump" and not dead:
    jump()

if health is below 0:
    delete self

if score is above 100:
    win()

if score is 100 or more:
    win()

if health is 0 or less:
    delete self
```

- `is` / `is not` — equal / not equal
- `is below` / `is above` — strictly less / strictly greater
- `is N or more` / `is N or less` — at least / at most
- `and` / `or` / `not`

## Loops

All three forms exist, word-based.

```
repeat 3 times:
    create enemy at door

for each enemy in enemies:
    enemy.chase()

while health is above 0:
    wait 1 second
```

## Case branching

```
when state is:
    "idle":
        stand()
    "jump":
        rise()
    otherwise:
        fall()
```

## Objects, self, parent, children

Scene objects are referenced by their editor name as-is.

```
Player.health = 100
```

Self, parent, and children are `self`, `parent`, `children`.

```
if health is 0 or less:
    delete self

parent.health = 100

for each child in children:
    child.hide()
```

## Editor values and fixed values

Only values marked `show` appear in the editor.

```
show speed = 5
```

Values that must not change use `fixed`; reassigning them is an error.

```
fixed max_health = 100
```

## Waiting and events

```
on start:
    wait 1 second
    create enemy at door

on update:
    move forward by speed * time passed

on died:
    send "game over"
```

- `wait 1 second` — wait, in words.
- `on start:` / `on update:` / `on died:` — receive an event with `on`.
- `send "died"` — emit a signal with `send`.

## Lists and named values

Lists are written with `list of`. Items are counted from 1.

```
items = list of "sword", "shield", "potion"
first = item 1 in items
```

Named values are written with `values of` and read by dot name.

```
stats = values of health = 100, speed = 5
hp = stats.health
```

## Kinds and inheritance

```
kind Enemy:
    health = 10

kind Boss is Enemy:
    health = 100
```

## Input

Input is written in words.

```
on update:
    if key W is down:
        move forward by speed * time passed
    if key Space is pressed:
        jump()
    if key Space is released:
        fall()
```

- `is down` — held
- `is pressed` — the moment it goes down
- `is released` — the moment it comes up

## Basic verbs

Sentence-form verbs, no parentheses.

```
create enemy at door
delete self
move forward by speed
```

`create` / `delete`, not `spawn` / `destroy`.

## Time, nothing, true and false

- `time passed` — seconds since the previous frame.
- `nothing` — the absence of a value.
- `true` / `false` — truth values.

```
target = nothing

if target is nothing:
    wait 1 second

alive = true
```

`yes` / `no` are deliberately not reserved: in a game they are likely
names for dialogue choices ("did the player choose yes"), so they must
stay usable as ordinary names. `note` is not used either, for the same
reason — a game about writing notes would collide with it.

## Comments and colors

A comment is `//` at the head of its own line, and nothing else.

```
// turn white
color = #fff
color = #3a7bd5
```

- A comment line contains no statement.
- A statement line contains no comment; there are no trailing comments.
  Put the note on the line above.
- `#` is for colors only. One symbol, one job: `//` is always a comment,
  `#` is always a color, so nobody has to tell them apart by position.

## Text with values inside

```
label = "score is {score}"
```

## Using another script

```
import "enemy.omni"
```

`import`, not `use` or `using`.

## Not decided yet (transpiler-side work)

These are not grammar questions and are left to the transpiler and
editor implementation:

- How types are decided (inference rules).
- How mistakes are reported. Errors must point at the original Omni
  Script line, not at the transpiled line.
- How `show` values bind to the editor.
- The details of signal delivery (`send` / `on`).
- Reserved-word list, beyond the decisions above.
- Exact argument forms for `create ... at ...` and friends.

## Sample

Written only with the grammar decided above.

```
// player movement and a small fight
import "enemy.omni"

show speed = 5
fixed max_health = 100

health = max_health
score = 0
state = "idle"
color = #3a7bd5
items = list of "sword", "shield"

on start:
    wait 1 second
    create enemy at door

on update:
    if key W is down:
        move forward by speed * time passed
        state = "run"
    if key Space is pressed:
        jump()

    when state is:
        "idle":
            stand()
        "run":
            label = "score is {score}"
        otherwise:
            fall()

do damage(amount):
    health = health - amount
    if health is 0 or less:
        send "died"
        delete self
    return health

on died:
    repeat 3 times:
        create enemy at door
```
