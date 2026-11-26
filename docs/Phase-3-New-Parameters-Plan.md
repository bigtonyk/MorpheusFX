# Phase 3 task 3: the six new parameters

The plan for adding ids 12-17 from `Phase-3-Control-Mapping.md` (D2) without changing the
sound, and for proving both halves of that sentence: the host really sees 35 parameters,
and the audio really is what it was. It was implemented on 2026-11-26; the measurements are
in *Result* at the end, and the sections before it are the plan as written.

## Scope and the one rule

Add six core parameters and expose them through the adapter as A/B program parameters:

| id | name | unit | range | default | smoothing | interpolation | normalisation |
|----|------|------|-------|---------|-----------|---------------|---------------|
| 12 | `mix` | "" | 0 .. 1 | 1.0 | 20 ms | Linear | Linear |
| 13 | `modFxLevel` | "" | 0 .. 1 | 1.0 | 20 ms | Linear | Linear |
| 14 | `echoFxLevel` | "" | 0 .. 1 | 1.0 | 20 ms | Linear | Linear |
| 15 | `envelope` | "" | 0 .. 1 | 0.0 | 20 ms | Linear | Linear |
| 16 | `lfo2Frequency` | Hz | 0.01 .. 20 | 0.5 | 50 ms | Logarithmic | Logarithmic |
| 17 | `lfo2Depth` | ms | 0 .. 2000 | 0.0 | 20 ms | Linear | Linear |

**The rule for this task: the six are stored, smoothed and interpolated, and they drive
nothing.** No dry path, no second LFO, no envelope follower, no module levels - those are
tasks 4 and 5. That is what makes "the sound is unchanged" achievable in task 3, and it is
also the limit of what task 3 can prove: a parameter with no DSP behind it cannot be shown
to be acoustically neutral, only to be inert. The neutral-behaviour proof arrives in task 5,
when each one is wired and the same energy comparison is repeated.

## What changes, file by file

**`src/Core/Parameter.h`** - append `Mix = 12`, `ModFxLevel = 13`, `EchoFxLevel = 14`,
`Envelope = 15`, `Lfo2FrequencyHz = 16`, `Lfo2DepthMs = 17`, then `Count = 18`. No existing
value moves; the header already states that ids are the persisted contract.

**`src/Core/Parameter.cpp`** - six table rows in id order, matching the table above. The
consteval `tableIsWellFormed()` already rejects a bad range, and rejects a logarithmic
policy or curve with a zero minimum, which is why `mix`, the two levels and `lfo2Depth` are
linear. The final `static_assert` currently pins the last id to `MorphDurationMs`; it moves
to `Lfo2DepthMs`, and that is the compile-time guard against an id being inserted rather
than appended.

Nothing else in the core needs a line: `CoreEngine`'s target and smoother arrays, its
parameter loops, `MorphConfiguration::values`, and `MorphController::publish()` are all
sized or driven by `kParameterCount`, so a new id is smoothed, published from the A/B
configs, clamped, normalised and interpolated by the existing generic code. The controller
will write the six every block from the configurations, exactly as it writes the delays.

**`adapter/Source/PluginProcessor.h`** - `kProgramParameters` grows from nine ids to
fifteen by appending 12-17 after `FilterResonance`. The arrays sized from
`kProgramParameterCount` follow.

**`adapter/Source/PluginProcessor.cpp`**
- `parameterName()` gains six display names ("Mix", "Mod FX", "Echo FX", "Envelope",
  "LFO 2 Rate", "LFO 2 Depth"); without them the layout is built with empty names.
- `defaultForSide()`: A already falls back to `getParameterInfo(id)->defaultValue`, so the
  six get their table defaults. B's switch needs explicit entries - `mix` 1.0,
  `modFxLevel` 1.0, `echoFxLevel` 1.0, `envelope` 0.0, `lfo2Frequency` 0.5,
  `lfo2Depth` 0.0 - and the point is that they are **the same as A**, deliberately: B
  differing would change the sound at B, and neutrality is the requirement here. The
  existing B values stay audibly different from A, so the prototype still has something to
  listen to.
- `buildPrograms()`: `Slapback`'s brace initialiser is positional and has 18 values today;
  it needs 30 in `kProgramParameters` order (fifteen A, then fifteen B), with the new
  twelve neutral. The comment above it says "A's nine, then B's nine" and must say fifteen.
  `Init` is generated from `defaultForSide()`, so it follows.
- The class comment on `kProgramValueCount` and the "Values in the parameter's own unit"
  comment both need the new count.

**`adapter/Source/PluginEditor.cpp` / `.h`** - the editor builds one rotary per program
parameter per side, so it goes from nine to fifteen per side automatically. The layout does
not: panels are three columns wide and three rows tall (nine cells), and fifteen cells need
five rows. Plan: keep three columns and the cell size, grow each panel by two rows
(2 x 96 = 192 px), and grow the window from 540x480 to 540x672. Panel cell width is
unchanged, so the text-box measurement that sized the boxes still holds; the taller window
is the honest cost of two more rows, and it keeps the "everything automatable is visible"
property the editor is built on. The exact window height is confirmed against
`resized()` at implementation time, the same way the program row's 480 was.

**`src/Tests/DelayTests/ParameterTest.cpp`** - `CHECK(kParameterCount == 12)` becomes 18,
and the printed line follows. This is the only place in the tests that hardcodes the count;
the loops in `ParameterTest` and `MorphTest` are count-driven and pick the new ids up.

## The test list

Split by where a failure would show, because the core and the host see different things.

### Core tests (`ParameterTest`, `MorphTest`, existing suite)

1. **Count and order.** `kParameterCount == 18`; `Mix == 12` through `Lfo2DepthMs == 17`;
   every id below 12 is unchanged. The last one is the regression guard against a
   renumber, and it is cheap because the values are compile-time constants.
2. **Table contents.** For each new id: name, unit, min, max, default, smoothing,
   interpolation and normalisation exactly as the table above. Table-driven, so a wrong
   entry fails with its id in the message.
3. **Layout round trip.** `denormaliseParameter(id, normaliseParameter(id, v)) == v` for
   both ends and three interior points, including `lfo2Frequency` where 0.5 of the travel
   is the geometric mean of 0.01 and 20 Hz (0.447 Hz, the same shape as the existing
   cutoff check).
4. **Interpolation.** `interpolateParameter(Mix, 0, 1, 0.5) == 0.5`; endpoints are exact;
   `Lfo2FrequencyHz` interpolates by ratio, so 0.1 and 10 Hz at 0.5 give 1 Hz rather than
   5.05 Hz.
5. **Robustness.** NaN and infinity clamp to the default; out-of-range values clamp; an
   unknown id still returns 0 and changes nothing. This is the existing battery, run over
   the new ids as well.

### Host check (`MorphFXHostCheck`) - the 23 -> 35 half

6. **Exact count.** `parameters: 35`. Not "at least": 23 today plus twelve new host
   parameters (six ids x two sides). A breakdown line prints it, so a failure says which
   side of the sum moved: `new parameters: 6 core -> 12 host (A/B), defaults neutral`.
7. **Presence and names.** Find each by id and name: `a12`..`a17` and `b12`..`b17` with
   "A: Mix", "B: LFO 2 Depth" and so on. Matching by id *and* name is what catches a
   name-less layout entry, which a host shows as a blank slider.
8. **Declared defaults.** Each new host parameter reports its default text via the same
   two-decimal formatter: "1.00", "1.00", "1.00", "0.00", "0.50", "0.00". This is the
   assertion that the defaults are the neutral ones - it is what would fail if someone
   "improved" B's mix to 0.5.
9. **Persistence.** Set `a12` to 0.25 and `a17` to 100 ms, save state, reset the parameter
   to its default, reload, read back both. The new entries are in the state and the state
   carries all 35; without this, a parameter could exist and never be saved.
10. **Unchanged sound.** `process: finite=yes output_energy=... difference_energy=...`
    compared against the figures recorded in `Phase-2-Preflight.md` (39.303238 and
    89.134972 for the same 1 kHz, eight-block render) within 1e-3 relative, with both
    numbers printed. This is the neutrality assertion: the same input through the same
    defaults has to come out where it did.
11. **Existing assertions unchanged.** `cutoff mapping` at 632.46, `typed text` at 0.5,
    `state record` single=yes, and the program bank line for Slapback
    (`A end 120.00 -> 0.00 ms, B end 180.00 -> 375.00 ms`) all pass as they do now. The
    bank line matters most: it proves the program table's order survived the append, which
    is exactly what a positional initialiser breaks if it is edited carelessly.

### Editor (measurement, not an assertion)

12. The editor is fixed-size and cannot be screenshotted here. Measure in the running
    standalone, as the program box was measured: fifteen rotaries per side exist, every
    control's bounds sit inside the window, and each text box still fits its widest string.
    Temporary diagnostic, removed before the final build.

## Proving the assertions bite

A check that cannot fail is not a check. Each of these is a one-line change, a rebuild and
a run, then reverted:

| Mutation | Expected failure |
|---|---|
| Insert `mix` at id 9 instead of appending | `static_assert` on the table's last id, then `bank=` and `cutoff=` fail |
| Omit one id from `kProgramParameters` | `parameters: 33`, presence check fails |
| Give B's `mix` a default of 0.5 | defaults line reads "0.50" - and, later, task 5's audio comparison moves |
| Leave `parameterName()` without the new ids | presence-by-name fails, blank names in the layout |
| Drop the six from the state's parameter tree | persistence check finds the parameter missing or unchanged after reload |
| Change an existing default (e.g. A delay 0 -> 1 ms) | `process` energies and the bank line both move |

The last two are the ones that matter for "unchanged": the energy comparison cannot catch a
parameter that is simply not wired, so its role in task 3 is to catch accidental coupling,
and task 5 repeats it with each parameter actually connected.

## Order of work

1. Core ids and table; run the core suite (count and table assertions fail first, then pass).
2. Adapter names, defaults and Slapback's initialiser; build both targets.
3. Adapter editor rows and window height; measure in the standalone.
4. Host check: rewrite the count expectation, then add checks 6-11 one at a time, running
   after each.
5. Mutation pass over the table above.
6. Record the new `parameters: 35` block in a Phase 3 document; leave
   `Phase-2-Preflight.md`'s 23-parameter record intact as the historical measurement it is.

## Result (implemented 2026-11-26)

Ids 12-17 are in the core table, the adapter exposes them as `a12`-`a17` / `b12`-`b17`,
and the editor's panels are five rows. Built Debug with `MorphFX_VST3`,
`MorphFX_Standalone`, `MorphFXHostCheck` and `DelayTest`, then:

```
parameters: 35 (expected 35)
new parameters: 6 core -> 12 host, A defaults "1.00 1.00 1.00 0.00 0.50 0.00", B defaults "1.00 1.00 1.00 0.00 0.50 0.00"
process: finite=yes output_energy=39.303238 difference_energy=89.134972
sound: output=39.303238 (recorded 39.303238) difference=89.134972 (recorded 89.134972)
state: 1719 bytes
state record: single=yes (plugin_state=1204 bytes, programs_child=absent, param_entries=present)
state recall: position=1.0000 (1.0000) curve=0.7800 (0.7800) duration=0.0083 (0.0083) A_delay=0.2000 (0.2000) A_mix=0.2500 (0.2500) A_lfo2_depth=0.0500 (0.0500)
RESULT load=ok params=ok newparams=ok process=ok sound=ok programs=ok bank=ok state=ok cutoff=ok typed=ok
```

The energy pair is bit-for-bit what `Phase-2-Preflight.md` recorded, so the neutral
defaults hold in the audio, not only in the metadata. The state grew from 1210 to 1719
bytes, as the twelve new entries require. `DelayTest` reports
`parameters: 18 stable ids with complete metadata`, `ALL TESTS PASSED`, exit 0.

Editor, measured in the running standalone the same way the program box was: `window
540x672`, `program controls=30 visible=30 maxRight=531 maxBottom=662 panelBottom=664`,
`fits=yes`. Not visually inspected - the figure is the running editor's own bounds.

The assertion was proved to bite: setting B's `mix` default to 0.5 made the host check
print `MISMATCH` and `newparams=FAILED` with exit 1; the line was then widened to print
the B defaults as well, so a one-side default error is visible rather than only counted.

`Phase-2-Preflight.md` keeps its 23-parameter record: it is the measurement of the build
the adapter had then, and the comparison above is what makes the change auditable.

## Risks and open points

- **The editor is the visible cost.** Two more rows make the window 40% taller. Alternates
  (pages, or a narrower second column with smaller text boxes) are worse for a prototype
  whose point is reachability; the plan takes the height.
- **Neutrality is asserted, not proven, for the six.** Task 3 can show the patch sounds
  unchanged; it cannot show a parameter that does nothing. The document must say so, and
  task 5 must re-run the energy comparison once each is wired.
- **The energy figures are from one machine and one compiler.** They are a regression
  baseline with a 1e-3 tolerance, not a golden sample; a different toolchain may move the
  last digits, and the printed pair is what makes that diagnosable.
- **State size grows.** The `state: N bytes` line will print a larger number; no assertion
  pins it (the existing check already learned that byte counts move with values).
- **B's defaults equal A's for the six**, so the prototype's morph has no new motion to
  hear until task 4 gives programs their own values. Deliberate.
