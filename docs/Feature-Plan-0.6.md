# Feature plan 0.6: loop colour (item 29)

Written 2026-12-15, after `docs/Feature-Plan-0.5.md` closed and `v0.3.0` shipped.
`docs/Feature-Brainstorm.md` gained rows 29-38 on the same day. This plan takes
row 29, loop colour, and leaves rows 30-38 `new`. Nothing here ships by being
written: a slice is done when a measurement in `adapter/Tests/` fails without
it, and when the guide describes it the way the window and the host show it.

## Where the plugin is

The plugin holds 100 host parameters, 32 register slots, 18 factory programs, a
20-version preset document and a `.mfxb` bank file. `0.3` is closed except
signing, which waits on the Apple certificate, and 7.2 still waits on a DAW
project render and the editor-in-host check. The render pin is
`cf6591b260cd19ed`. Rows 1-28 of the brainstorm have no open work; rows 29-38
are new and unbuilt.

## Principles

The four principles of `docs/Feature-Plan.md` hold unchanged. This plan adds one
layout rule before any sound work: the window keeps its 620x768 size, so a new
control takes a cell that is already there or it does not land.

## The idea, stated as a sound

Loop colour is an end's age. At **Clean** the end plays the echo it plays now. At
**Old** the end sounds like worn tape: its repeats are softly saturated, and the
loop speed drifts slowly so the repeats waver in pitch. The control sits inside
the end's feedback loop, so the first repeat already carries the colour and each
later repeat is coloured again. A morph from a Clean end to an Old end glides
between those sounds; it does not switch at the midpoint.

Two effects make the age, driven by one value:

- **Drive** is soft saturation on the frame the loop writes. The loop is already
  bounded at `|self| + |cross| <= 0.95`; a saturator must not raise that gain.
  The stage is `x' = (1 - c) * x + c * tanh(4 * x) / 4` for `c` in `0..1`.
  Its small-signal gain is 1, it never makes a sample larger in magnitude, and
  at `c = 1` its output stays inside ±0.25. The loop ceiling therefore still
  describes the loop, and full drive stays finite.
- **Wobble** is a slow drift of the read time of each of the end's loops. Two
  fixed oscillators, 0.47 Hz at weight 0.75 and 0.13 Hz at weight 0.25, move
  the read by up to ±1.0 ms at `c = 1`. The two loops of one end use different
  phases, so they breathe out of step. The rates are fixed and have no controls:
  this is the wear the one value means, not a second modulation source.
  The read stays inside the delay line's existing range, including at a 0 ms or
  2000 ms delay setting and at 44.1, 48 and 96 kHz.

### Where the stage sits

Inside each end's own loop, on the path that writes back into the delay line:

```
read with wobble and LFO -> damping -> self and cross gains
  -> + wet input -> loop pitch -> drive -> write
```

- Wobble joins the existing LFO offset on the read, so it changes the repeat's
  pitch as tape speed does. It adds no stage and no latency.
- Drive runs after the loop pitch shifter, on the frame the loop writes, so the
  first repeat and every later pass are coloured. The input shifter does not
  move, and the dry signal never passes the loop colour stage.
- At `c = 0` the stage is an exact bypass: no drive blend, no wobble offset, no
  extra oscillator read. The existing render pin must stay bit-identical.
- The stage is always present and is not a module set entry: no new buffer, no
  module chooser change, no latency report change.

### Why one control, not two

Drive and wobble rise together from Clean to Old. Separate Drive and Wobble
controls would need four host ids and four panel controls, and the Classic
panels have no free full cell. The division row has one free cell once Tap
Division narrows to one cell, and that cell is a 40 px list cell beside Tap
Division and Loop Pitch. One Loop Colour list fits it, and one value still
gives the item's promise: a clean echo morphs to a worn tape. Splitting Drive
and Wobble into separate dials needs a layout pass of its own and is not in this
plan.

## The parameter

One id is appended after `TempoSource` (62), so every earlier id keeps its
number:

| Id | Value | Name | Range | Default | Interpolation | Host ids |
| --- | --- | --- | --- | --- | --- | --- |
| `LoopColour` | 63 | Loop Colour | 0 to 1 | 0 | Linear | `a63`, `b63` |

- `Count` moves from 63 to 64. `kProgramParameterCount` moves from 22 to 23 and
  `kProgramIdVersion` gains `21` at the end. The host's list moves from 100 to
  102 ids, named `A: Loop Colour` and `B: Loop Colour`.
- The parameter is unitless and uses the table's standing 20 ms ramp, like
  `Diffusion`. It is per end: host state, automation, morphing, presets and
  bank slots each carry both copies. A morph interpolates it linearly at any
  Position between the ends.
- `0` is Clean and the exact bypass. `1` is Old and the full stage. The panel
  offers four named stops over that range:

| Stop | Value | Drive blend | Wobble depth |
| --- | --- | --- | --- |
| Clean | 0 | 0 (bypass) | 0 ms (bypass) |
| Warm | 1/3 | light | about 0.33 ms |
| Worn | 2/3 | medium | about 0.67 ms |
| Old | 1 | full, gain 4 | ±1.0 ms |

- The list writes the stop's value. A host write or a morph between stops keeps
  the fractional parameter value for the engine, while the window list and the
  host's value column show the nearest stop name. The parameter stays Linear
  rather than Stepped, because a value between stops has a real sound: a
  Stepped parameter would jump from one end to the other at Position 0.5.
- `parameterText()` names the nearest stop and `parameterValueFromText()`
  parses the four names, so the window and the host agree. An unknown word is
  refused as the existing named choices refuse it.

## The panel

The Classic panel's division row becomes three one-cell lists in this order:

```
Tap Division | Loop Pitch | Loop Colour
```

- Tap Division shrinks from two cells to one. Its label and its longest item
  ("1/16") fit one cell; the existing check measures the box and its label.
- Loop Pitch stays in its cell; Loop Colour takes the third cell. The row keeps
  its 40 px height, so no row is added and the window stays 620x768.
- Loop Colour's label is `Loop Colour`; its items are `Clean`, `Warm`, `Worn`
  and `Old`, longest word `Clean` at the list's 16 px font. The box, its label,
  the cell and the panel's bounds are measured by `ProgramCheck`.
- The control is a list, so it uses the standing keyboard focus, screen-reader
  title/description and contrast rules. The two new labels and their displayed
  values move the drawn-word pin and the Classic tab-walk count; the checks
  record the measured counts rather than a guessed number.

## Storage and downstream facts

- **Preset:** schema `kVersion` moves from 20 to 21. Each end block gains
  `a63` or `b63` inside `parameters.a`/`parameters.b`, written as a double like
  every program value. A version-20 document reads 0 at both ends, which is the
  bypass its build played. A version-21 document without the key is refused by
  name. A one-end document carries only its own side's key.
- **Bank:** bank `version` stays 1. A stored slot writes `p63` like every other
  program value, and the slot carries one more cell: 23 program values plus the
  panel rate, so `kRegisterRateIndex` moves from 22 to 23 and `Register` grows
  from 23 to 24 floats. A bank without `p63` keeps the value the slot ships
  with, which is 0. Unstored slots are unchanged.
- **Factory programs:** every explicit row in `buildPrograms()` appends 0 for
  both ends; existing rows sound as they did. `Init` takes the table default.
- **Randomiser and near draw:** the generator walks ids in table order and
  skips `InterpolationPolicy::None`. `LoopColour` is the last Linear id after
  the skipped `TempoSource`, so every existing id draws the same value from a
  seed; only the new last value is added. A scramble and a near draw include it
  by the existing policy, not by a new list.
- **Morph and snapshots:** the controller already publishes every program id;
  adding it to `kProgramParameters` gives A/B morphing, capture, copy, swap,
  snapshots, undo, register pairing and preset round-trip through the existing
  paths. No new special case is needed.

## Slices

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 11a | The control, storage and panel list | ParamCheck: the two host ids; ProgramCheck: the panel list, label fit and morph value; PresetCheck: schema 21 round-trip; RegisterCheck: slot and bank round-trip; RenderCheck: golden unchanged | S |
| 11b | The loop stage: wobble and drive | DelayTest: harmonic rise, wobble, finite loop at full drive and maximum feedback; HostCheck: a host's unworn end stays clean and its worn end moves; RenderCheck: bypass unchanged | M |

11a is the storage and control half of row 29; it makes no sound change on its
own. 11b adds the stage and the guide's sound words. Both land before row 29 is
marked done in the brainstorm. 11a comes first because the checks can hold the
parameter and preset format before the engine reads it; 11b then proves the
sound on the same parameter.

### 11a checks

Each check has a failing first run before the change:

- `ParamCheck`: `adapter/Tests/ParameterIds.txt` grows from 100 to 102 entries
  with the two new hashed ids appended, the earlier ids are byte-for-byte
  unchanged, the names are `A: Loop Colour` and `B: Loop Colour`, and the range
  is 0 to 1 with default 0. The parameter table's text/value round trip names
  Clean, Warm, Worn and Old at the four stops and parses each name back.
- `HostCheck`: `kExpectedParameterCount` reads 102, both new host parameters
  exist by id and by name, and their default is 0 at both ends. The existing
  parameter render checks stay unchanged.
- `ProgramCheck`: both Classic panels hold a Loop Colour list of four items in
  the order Clean, Warm, Worn, Old; a pick writes `a63`/`b63`; the list, its
  label and its box sit inside the cell, inside the window and above the bank
  row; every Classic label and chooser still fits after Tap Division narrows to
  one cell; the contrast run reports every new word at or above 4.5:1 and
  updates the pinned word count from 487 to the measured count; the Classic
  tab walk includes the new control and updates its pinned count. A morph test
  writes Clean at A and Old at B and requires Position 0.5 to read 0.5, not one
  end's 0 or 1. The golden program table `Programs.txt` gains a trailing 0
  column on every line and its header says 23 program parameters; `NameLayer.txt`
  stays unchanged.
- `PresetCheck`: a pair round-trips different values of `a63` and `b63`; a
  version-20 document reads 0 at both ends; a version-21 document that lacks
  either key is refused by name; a one-end document carries only its own key
  and leaves the other end's value alone.
- `RegisterCheck`: a stored slot keeps the colour value through store and
  recall; a bank writes `p63` and reads it   back; a bank without `p63` reads the
  shipped default 0; `BankValues.txt` gains the trailing 0 column for all 32
  slots and its header says 23 program parameters.
- `RenderCheck`: the reference setting list names `LoopColour` at 0 for both
  ends (the existing static assert requires every program id), and the render
  hash stays `cf6591b260cd19ed` bit-identical.
- `StandaloneCheck` keeps its existing launch gate green; no new format is
  added for the standalone app.

### 11b checks

- `DelayTest`: add `LoopColourTest` beside the existing loop tests. A clean
  unit (`c = 0`) renders bit-identically to the engine before the stage. At
  `c = 1`, a steady tone in a loop has more third harmonic than at `c = 0`
  while its small-signal gain stays 1, and a test at the top feedback ceiling
  (`|self| + |cross| = 0.95`) holds finite output inside the engine's existing
  ceiling. Wobble at `c = 1` moves the repeat arrival slowly and does not move
  its average; `c = 0` moves neither timing nor pitch. The loop stays finite
  for both loops at 44.1, 48 and 96 kHz, at a 0 ms and a 2000 ms delay.
- `HostCheck`: render the hosted VST3 through an A-only pair with A at Clean
  and B at Old. A's clean repeat has the reference harmonic and timing profile;
  moving A to Old raises the repeat's third harmonic and shows the slow pitch
  drift while the dry signal stays unchanged and B's window stays clean. A
  morph at Position 0.5 sits between the clean and old readings and moves with
  Position. The full-stage, maximum-feedback render stays finite and below the
  existing output ceiling.
- `RenderCheck`: the golden reference stays bit-identical because the default
  is 0; a deliberate change to the stage at 0 fails the pin.
- `ProgramCheck` and `RegisterCheck`: the control, preset and bank facts from
  11a still hold; no extra control or row is added.

## Doc updates

Update these in the slice that makes the fact true:

- `docs/Feature-Brainstorm.md`: after 11a and 11b, change row 29's status from
  `new` to `done 11a and 11b`; update the 2026-12-15 note and the closing
  paragraph so row 29 is done and rows 30-38 stay `new`.
- `docs/User-Guide.md`: add **Loop Colour** to the Classic panel controls table
  with its four stops and 0 to 1 range. Add the player-facing paragraph beside
  Loop Pitch: Clean leaves the echo as it is; Old adds soft saturation and
  slow tape wobble inside the loop, heard on the first repeat and every repeat;
  the list picks the four stops, a morph glides between values, the window and
  host name the nearest stop, and the value travels in presets, bank slots and
  registers. State that `0` leaves the echo unchanged and the wet sound carries
  the colour while the dry is untouched. In 11a describe the control and its
  storage; in 11b describe what Old sounds like.
- `docs/Preset-Schema.md`: move the version line to **Version 21** and add
  version 21 to the history as each end's loop colour; document `a63`/`b63` in
  the end-block key list (or the existing per-end key convention), the older
  document default of 0, and the missing-key refusal. The document currently
  opens at Version 19 while the code writes 20; set the header to match the
  tree at 21 with this change.
- `docs/Bank-Schema.md`: update the parenthetical preset version to 21; no bank
  version change is needed because `p63` follows the existing `p<id>` rule.
- `docs/Feature-Plan.md`: update the "Where the plugin is" count from 100 to
  102 host parameters and presets versioned at 20 to 21; leave the historical
  0.3-0.5 plans alone.
- `docs/Feature-Plan-0.6.md`: fill in a progress section after each slice with
  the commands, measured readings and any pinned numbers that moved.
- `adapter/Tests/ParameterIds.txt`, `Programs.txt`, `BankValues.txt` and the
  check source files named above are test fixtures, not prose docs; update
  them in the same commits as their slices. `NameLayer.txt` stays unchanged
  unless a measurement shows otherwise.

## Progress

### 11a - the control, storage and panel list

Done 2026-12-15. The parameter, storage, panel list and checks are in; the 11b drive and
wobble stage is not started, so `LoopColour` reads in the engine table but drives no sound.

The checks were built in `build/adapter` with MSVC and run on the built VST3:

- `MorphFXParamCheck` (`build/adapter/MorphFX_artefacts/Debug/VST3/MorphFX.vst3`):
  `ids        102 compared with ParameterIds.txt`, loop colour `Clean / Warm / Worn / Old`,
  `RESULT ... colour=ok ids=ok`, exit 0.
- `MorphFXHostCheck`: `parameters: 102 (expected 102)`, `new parameters: 23 core ids -> 46
  host`, both ends' last default `Clean`, all `RESULT` fields ok, exit 0.
- `MorphFXProgramCheck`: contrast `493 words on four surfaces, lowest 5.92:1 (Classic
  effectOn "Effect")` (pin moved 487 -> 493); Classic tab walk `54 of 54 controls`; loop
  colour `box 95 px in a 99 px cell, longest 38.7 px, picks 1.000 / 0.333 / 0.667`; loop
  colour morph `A 0.000, middle 0.500, B 1.000`; `RESULT progbox=ok`, exit 0.
- `MorphFXPresetCheck`: loop colour pair round-trip, version-20 default Clean, version-21
  missing-key refusal by `a63`/`b63` and one-end own-key checks pass; `preset=ok`, exit 0.
- `MorphFXRegisterCheck`: stored-slot recall, bank `p63` write/read and missing-`p63` default 0
  pass; `RESULT registers=ok audio=ok bank=ok`, exit 0.
- `MorphFXRenderCheck`: reference `cf6591b260cd19ed bit-identical (the render before the
  routing mode existed)`; `RESULT ... reference=ok ...`, exit 0.
- `MorphFXStandaloneCheck`: `RESULT state=ok processed=ok latency=ok compare=ok setup=ok
  wiring=ok`, exit 0.
- Core `DelayTest`: `parameters: 64 stable ids with complete metadata`, `ALL TESTS PASSED`.
  `ParameterTest` moved its count pin from 63 to 64 and `StressTest` moved its driven
  parameter pin from 35 to 36 for the new linear id.

`Programs.txt` and `BankValues.txt` gained their trailing 0 column and now say 23 program
parameters; `ParameterIds.txt` grew to 102 entries; `NameLayer.txt` is unchanged. Row 29 stays
`new` in the brainstorm until 11b lands.

### 11b - the loop stage: wobble and drive

Done 2026-12-15. The drive and wobble stage is inside each loop, after the loop pitch shifter on
the write path and joined to the read time. Colour 0 skips both, so the render stays
bit-identical; the stage adds no buffer, no module set entry and no latency change. Row 29 is
now `done 11a and 11b` in the brainstorm.

The checks were built in `build/core` and `build/adapter` with MSVC and Ninja and run on the
built VST3:

- Core `DelayTest` (`ALL TESTS PASSED`): `LoopColourTest` adds four checks. Clean renders as the
  engine does when the id is never set. At Old the third harmonic is `0.001592` against
  `0.000000000` at Clean, with small-signal gain `0.99944`. Wobble at Old spreads repeat arrival
  by `4.819 ms` and keeps the mean interval shift at `0.0255 ms` (first repeat `0.518 ms`);
  Clean spreads `0.0000 ms`. Full stage at maximum feedback stays finite at 44.1/48/96 kHz and
  0/2000 ms, with max |out| between `0.141` and `0.250`.
- `MorphFXHostCheck`: `loop colour timing` dry diff `0.00e+00`, Clean spread `0.0000 ms`, Old
  spread `3.793 ms`, mean interval shift `0.0251 ms`, unselected B window `0.00e+00` against A
  `6.74e-04`; `loop colour drive` third ratio Clean `0.000000`, A Old `0.014892`, sweep
  `0.000000/0.000082/0.000120/0.000903/0.014872`; full stage finite, peak `0.272`;
  `RESULT ... loopcolour=ok`, exit 0.
- `MorphFXRenderCheck`: reference `cf6591b260cd19ed bit-identical`, exit 0.
- `MorphFXParamCheck`, `MorphFXProgramCheck` (contrast still 493 words, lowest 5.92:1),
  `MorphFXPresetCheck`, `MorphFXRegisterCheck` and `MorphFXStandaloneCheck`: all `RESULT` fields
  ok, exit 0. No pinned number moved in 11b.

The guide now describes what Old sounds like, and the brainstorm closes row 29 as `done 11a
and 11b` with rows 30-38 still `new`.

## Risks and refusals

- **Stability:** drive never increases a sample's magnitude, and wobble only
  moves the read pointer inside the line. If the full-stage maximum-feedback
  test grows instead of holding, the stage does not land; the loop ceiling is
  not relaxed to make it pass.
- **Bypass:** an explicit `c = 0` bypass protects the render pin. The drive
  blend and wobble oscillators are not evaluated at 0, so a new stage cannot
  move the old goldens.
- **Layout:** if the three one-cell lists do not fit their labels, items or
  contrast floor, do not shrink the font below the existing floor and do not
  grow the window. Return the shape to this plan before coding.
- **Choice grammar:** the parameter stays Linear even though its window control
  is a list. If a check finds that a fractional value displays as a number in a
  host, fix the text mapping rather than making the parameter Stepped, because
  a Stepped morph would jump at Position 0.5.

## Not in this plan

Rows 30-38 of `docs/Feature-Brainstorm.md` stay `new` and unbuilt. Separate
Drive and Wobble controls, a wobble rate control, a new page, a window size
change and any module set change are out. Mac signing and 7.2's DAW render and
editor-in-host checks keep their existing status.

## How a slice lands

The four steps of `docs/Feature-Plan-0.3.md` hold: a measurement that fails
today, the change with the guide and this table in the same commit, the pinned
numbers that move, and a green `checks.yml` with the benchmark's table in its
log.
