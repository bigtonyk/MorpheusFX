# Feature plan 0.12: echo rhythm pattern (item 32)

Written 2026-12-17, after `docs/Feature-Plan-0.11.md` closed. `docs/Feature-Brainstorm.md`
row 32 is the one item this plan takes; rows 30 and 35 stay `new`, and row 38 stays
`deferred`. Row 32 gates the wet return with a short on/off step pattern, like a gate on
the delay tail. It adds ten pair controls and one preset schema step.

## Where the plugin is

The plugin holds 116 host parameters, 32 register slots, 18 factory programs, a 22-version
preset document and a `.mfxb` bank file, with both a VST3 and a standalone. The Sequencer
page holds the pattern sequencer, the gesture switches, the snapshots, the drift dials,
**Echo Swing** and **Tape Stop**. The render pin is `cf6591b260cd19ed`.

## The idea, stated as a gate

The **echo gate** is a pair control that turns the wet return on and off in a repeating
pattern. It is an eight-step on/off pattern; each step lasts one **Step Division** at the
tempo in force. An on step lets the wet return pass, and an off step silences it. The dry
input is not gated and stays as it arrived.

The gate sits on the pair's wet return after **Wet Tilt** and **Tape Stop**, and before the
dry/wet mix. It acts on the whole wet return, not on one end. A 5 ms gain ramp moves the
gate between open and closed, so a step does not click. At off the gate does no work and
the sound is exactly as it was before the control existed.

The gate's clock follows the sequencer's law: a host playhead's PPQ position places the
pattern on the timeline when one is present, and without one a sample clock starts the
pattern at Step 1 when the gate is armed. The gate resets with the engine.

## Parameters

Ten pair controls are appended after `TapeStop = 67`. All are controller-owned, smoothed
over 20 ms and have no interpolation policy:

- `EchoGateOn = 68`: 0 to 1, default 0 (Off).
- `EchoGateLengthBeats = 69`: 0.125 to 8 beats, default 0.5 (1/8).
- `EchoGateStep1..8 = 70..77`: 0 or 1, default alternating 1, 0, 1, 0, 1, 0, 1, 0.

`ParameterId::Count` is 78, and the core parameter count is 78. The host parameter list
grows from 106 to 116 entries. The host names are `Echo Gate On`, `Echo Gate Step`, and
`Gate Step 1` to `Gate Step 8`. The switch and steps display `"On"` or `"Off"`; the step
length displays the nearest sequencer division name and accepts those names as text.

No engine memory is added. With the gate off its branch is skipped, so the reference render
stays `cf6591b260cd19ed`.

## The panel

The **Echo Gate** block sits below the drift row on the Sequencer page. It holds a heading,
the **Echo Gate On** switch, a **Step Division** chooser, a hint and the eight **Step 1** to
**Step 8** switches across the bottom. Each control is attached to its host parameter.

The block fits inside the page's spare height below the drift row. The heading and hint
paint new words, so the contrast run's pinned word count moves from 500 to 514, and the
eight step switches and switch add 10 controls to the Sequencer tab walk, from 21 to 31.
The window stays 620x768 and the key line keeps 4 px of daylight.

## Preset schema version 22

The preset writer moves to version 22 and writes a root `echoGate` object for pair
documents only:

```json
"echoGate": {
    "on": 0,
    "lengthBeats": 0.5,
    "steps": [1, 0, 1, 0, 1, 0, 1, 0]
}
```

- Version-21 and older documents load with the gate off, a 0.5-beat step and the default
  alternating steps.
- A version-22 document without `echoGate` is refused by name, and a `steps` array that
  does not name eight values is refused by name.
- A one-end document carries no `echoGate`, and an import of one end leaves the pair's gate
  alone.

A project save stores the ten host parameters like any other parameter, so the pattern
reopens with the project.

## Slice

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 16.1 | Echo rhythm gate: ten pair host parameters, core gating on the wet return, Sequencer page block, preset schema version 22 | DelayTest: the gate opens and closes the wet return at its steps and leaves the dry alone; HostCheck: the pattern gates the tail at the steps it names; ProgramCheck: the pattern survives save and reopen; PresetCheck: version 22 round trip and older-document defaults | M |

### 16.1 checks

- `DelayTest`: the gate opens at least 0.206351 RMS and closes at 0 RMS on an all-open and
  closed pattern; a fully dry patch is bit-identical with the gate on; an all-open pattern
  is bit-identical to the gate off; a host transport locate moves the gate to the expected
  step. The parameter count is 78 and 42 ids are controller-owned.
- `HostCheck`: the hosted binary lists 116 parameters (expected 116), and the gate entries
  read `Off`, `1/8`, `On` and `Off` by default. A 440 Hz tone at 120 bpm with a 0.5-beat
  step and the pattern `{1,0,1,0,0,1,0,1}` reads at least 0.2064 RMS in open steps and at
  most 0.00000 RMS in closed steps; at 60 bpm closed Step 2 reads 0.00000 and open Step 3
  reads 0.2068.
- `ProgramCheck`: the Echo Gate block's heading, hint, switch, chooser and eight step
  switches sit inside the page (heading 588 px, switch 130 px, chooser 116 px, steps 73 px).
  The controls write their host parameters, a project save/reopen keeps the gate and
  pattern, and a reopened editor draws the saved lights.
- `PresetCheck`: a pair writes the `echoGate` block, the pattern round-trips, a version-21
  document loads the defaults, a version-22 document without the block is refused, a short
  step array is refused, and a one-end document carries none and leaves the pair's gate
  alone.
- `ParamCheck`: the ten host parameters have the expected ranges, defaults, text and
  metadata; the golden id list has 116 entries.
- `RenderCheck`: the reference render is `cf6591b260cd19ed` bit-identical.
- `RegisterCheck`, `StandaloneCheck`, `VersionCheck`: unchanged results.

## Doc updates

- `docs/Feature-Brainstorm.md`: row 32 becomes `done 16.1`, with rows 30 and 35 still
  `new` and row 38 `deferred`; update the 2026-12-17 note and the closing paragraph.
- `docs/User-Guide.md`: describe the Echo Gate block and its behaviour on the Sequencer
  page, add its parameters to the parameter list and saving paragraph, and note that it
  travels in a preset.
- `docs/Preset-Schema.md`: version 22, the `echoGate` fields, validation, version
  translation and verification.
- `docs/Feature-Plan.md`: current-tree counts and the echo rhythm gate.
- `docs/Feature-Plan-0.11.md`: note that row 32 is done as 16.1.
- `docs/Feature-Plan-0.12.md`: this plan and its progress section.

## Risks and refusals

- **No change while off:** the gate is skipped at off, and the reference render stays the
  same.
- **No click:** every gate transition uses a 5 ms gain ramp.
- **Pair only:** the gate shapes the one wet return, so it has no per-end control and no
  one-end preset field.
- **Shared clock law:** the gate uses the sequencer's transport position, so a locate moves
  both patterns together.

## Not in this plan

Rows 30 and 35 of `docs/Feature-Brainstorm.md` stay `new` and unbuilt. Row 38 (CLAP build)
stays deferred, and signing and the DAW render follow-up keep their existing status.

## Progress

### 16.1 - echo rhythm gate

Done on 2026-12-17.

- **Core:** `ParameterId::EchoGateOn` (68), `EchoGateLengthBeats` (69) and
  `EchoGateStep1..8` (70 to 77) are appended after `TapeStop`; `Count` is 78 and the
  controller-owned list has 42 ids. `CoreEngine` gates the wet return after wet tilt and
  tape stop, before the dry/wet mix, with a 5 ms ramp. The sequencer and the gate share
  `patternStepSamples()` and `patternTransportStep()` for step length and host PPQ
  placement, so their steps stay on the same grid.
- **Adapter:** ten pair host parameters are added, with On/Off and division names in their
  text. The Sequencer page gains the Echo Gate block under the drift row. Preset schema
  version 22 writes the pair's `echoGate` block and reads older documents with its
  defaults.
- **Measured:** `DelayTest` reads `gate: open steps at least 0.206351 rms, closed steps at
  most 0 rms, dry difference 0, all-open difference 0, transport closed 0 / open 0.224624`,
  `parameters: 78 stable ids with complete metadata` and `randomizer:
  InterpolationPolicy::None marks exactly the 42 controller-owned ids`. `HostCheck` reads
  `parameters: 116 (expected 116)`, `echo gate: open at least 0.2064 rms, closed at most
  0.00000 rms, 60 bpm step 2 0.00000 / step 3 0.2068` and `RESULT ... tapeStop=ok
  echoGate=ok ... echo=ok echochange=ok`. `ProgramCheck` reads `echo gate: heading 588 px,
  on 130 px, division 116 px, steps 73 px`, `tab walk on sequencer: 31 of 31 controls`,
  `contrast: 514 words on four surfaces, lowest 5.92:1 (Classic effectOn "Effect")`,
  `key line: top 750, lowest control toneCurve at 746, daylight 4` and `RESULT
  progbox=ok`. `ParamCheck` reads `echo gate: Off / 1/8 / On/Off`,
  `ids        116 compared with ParameterIds.txt` and `echoGate=ok ids=ok`. `PresetCheck`
  reads `preset=ok`. `RenderCheck` reads `reference: cf6591b260cd19ed bit-identical`.
  `RegisterCheck` reads `RESULT registers=ok audio=ok bank=ok`, `StandaloneCheck` reads
  `RESULT state=ok processed=ok latency=ok compare=ok setup=ok wiring=ok recorder=ok`, and
  `VersionCheck` reads `RESULT golden=ok projects=ok bundle=ok tag=skipped`.

Row 30, left `new` above, is done as 17.1 and 17.2 from `docs/Feature-Plan-0.13.md`, leaving
row 35 `new` and row 38 deferred. Row 35 is now done as 18.1 from `docs/Feature-Plan-0.14.md`;
row 38 stays deferred.
