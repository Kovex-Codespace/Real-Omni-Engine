# Omni Script — grammar

Omni Script is Real Omni Engine's main scripting language.

- English-like grammar. The aim is GDScript's feature reach, written more
  simply than GDScript: same reach, less difficulty.
- Transpiled to an existing language (C++ first). It is not interpreted,
  and it is not compiled straight to machine code.
- C# is not the main path. It is a bridge candidate for attracting people
  from Unity; Omni Script stays the main language.

**Status: minimal implementation landed in this slice.** The grammar
below was decided on 2026-12-28, with the additions of 2026-12-29
further down, and is part of **v0.7 (2D, animation, and Omni Script)**.
What now exists: a transpiler from Omni Script to C++
(`engine/scripting/`), the host it talks to (object table, fields, text,
input, events, hit/leave), CLI check/build (`roe script check
<file.omni>`, `roe script build <file.omni>`), and a proof game script
(`examples/pin-push/Scripts/game.omni`) that runs the pin-push score
and win rule through the host. Pressing Play in the editor now
transpiles each attached `.omni` script to C++, compiles it with the
system C++ compiler, loads it, and runs it against the play physics;
script errors show the original `.omni` line, script `log` lines reach
the editor console, and Stop destroys the scripts and stops all sound.
Dynamic Play compilation needs a POSIX host (Linux/macOS) with a C++
compiler and the engine scripting header reachable
(`ROE_OMNI_INCLUDE`); Windows Play scripts are not wired yet and fail
with a clear error instead of silently doing nothing. A script running
on a real game screen and real speakers are still unverified.
Two honest limits of this slice are written where they belong below:
`wait` is recorded but does not block, and hit detection is a centre
distance approximation, not physics contact.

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
    else:
        fall()
```

The fallback word is `else:` everywhere — in `when` and after `if`
alike. (`otherwise:` was the earlier word; it was unified to `else:` on
2026-12-29 and is no longer part of the grammar.)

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

- `wait 1 second` — wait, in words. **Limitation in this slice:** the
  wait is recorded but does not block or pause the script; the lines
  after it run in the same frame. Real pausing needs the script to be
  able to suspend and resume, which is later work.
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

## Additions decided 2026-12-29

These were decided the day after the grammar above and are part of the
same minimal implementation. The `else:` unification above is one of
them.

### Add and take

```
add 1 to score
take 1 from health
add position of pin to starts
```

`add N to X` / `take N from X` change a number in place. When the
target is a list, `add Y to list` appends Y to it instead.

### Remainder, and dividing by zero

```
left = remainder of score divided by 10
```

Dividing by zero — including the remainder of a division by zero — is
an error, and the error names the Omni Script line it happened on,
never a generated C++ line.

### Position, moving to a place, turning, distance

```
pos = position of Player
x = pos.x
move Player to x 1, y 2, z 3
turn Player by 90 degrees
gap = distance from Player to Door
```

`position of X` answers named values with `x`, `y`, and `z`, read by
dot name like any other named values. `distance from A to B` is the
straight centre-to-centre distance.

### Hit and leave

```
on hit other:
    log "hit"

on leave other:
    log "left"
```

`on hit other:` fires when another object starts touching this
script's object; `on leave other:` fires when it stops. **Approximation
in this slice:** touching means the two centres are closer than 1.2
metres. That is not real physics contact — shapes and colliders are
not consulted yet — so a large object can be touching before it
reports, and a small one can report before it looks touching.

### Text, animation, pushing, visibility, log

```
ScoreText.text = "Score {score} / 6"
play animation "run" on Player
play sound "hit.wav"
push Player forward by speed * time passed
make Player visible
make Player invisible
log "hit"
```

Assigning to an object's `.text` changes the text it shows. `push X
forward by N` moves X along the way it faces. `log` writes a line to
the log. `play sound "hit.wav"` plays a WAV from the project `Assets/`
folder (added with the v0.7 Play wiring, pending the author's review
of the wording); a missing or broken file is an error at that script
line, and a machine with no audio device stays silent instead of
crashing.

### Leaving a loop early

```
repeat:
    if health is 0 or less:
        stop repeating
    if stunned:
        skip this time
    chase()
```

`stop repeating` leaves the loop; `skip this time` jumps to the next
turn of it. Both work in every loop form.

### Sending a value with an event

```
send "scored" with 10

on scored(amount):
    score = score + amount
```

`send "name" with value` delivers the value to every `on name(arg):`
handler. `send "name"` with no value still works, as before.

### Where values live (scope)

Variables made inside a `do` function belong to that function; they
are gone when it returns, and another function cannot see them.
Top-level variables belong to the script. State that other scripts or
the whole game must share goes on a scene object:

```
Game.score = count
```

`Game.score` can then be read from any script as `Game.score`. The
pin-push proof game keeps its score exactly there.

### Finding objects and groups

```
door = find "Door"
pins = group "pins"

for each pin in group "pins":
    log "a pin"
```

`find "Name"` answers the object with that editor name, or `nothing`
when there is no such object. `group "name"` answers the list of
objects in that group, in the order they were added; an object joins a
group by its group setting in the scene.

## Not decided yet (transpiler-side work)

These are not grammar questions and are left to the transpiler and
editor implementation:

- How types are decided (inference rules).
- How `show` values bind to the editor (the host records them; the
  editor side is not wired yet).
- Reserved-word list, beyond the decisions above.
- Real `wait` (suspend and resume), real physics contact for
  `on hit` / `on leave`, and Windows dynamic Play compilation.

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
        else:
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
