# Feature plan 0.10: tape stop (item 33)

Written 2026-12-17, after `docs/Feature-Plan-0.9.md` closed. `docs/Feature-Brainstorm.md`
row 33 is the one item this plan takes; rows 30, 32, 35 and 36 stay `new`, and row 38 stays
`deferred`. Row 33 is a sound item with a small gesture on the Sequencer page, and it uses
the spare space beside Echo Swing that the drift row leaves.

## Where the plugin is

The plugin holds 106 host parameters, 32 register slots, 18 factory programs, a 21-version
preset document and a `.mfxb` bank file, with both a VST3 and a standalone. The render pin is
`cf6591b260cd19ed`.

## The idea, stated as a sound

A held **Tape Stop** slows the wet echoes to a stop, and releasing it lets them spin back up.
While held, the wet return falls in pitch and level over 120 ms, then goes silent. The dry
sound keeps passing. After release, the wet return rises back to normal pitch and level over
120 ms and crossfades to the direct wet over 20 ms. When released, the sound is unchanged.

The gesture shapes the pair's wet return after the feedback tone tilt and before the dry/wet
mix. It is a pair control, so a host can automate it and a project saves it; a preset or bank
does not carry it.

## The parameter

One id is appended after `EchoSwing` (66), so every earlier id keeps its number:

| Id | Value | Name | Range | Default | Interpolation | Host id |
| --- | --- | --- | --- | --- | --- | --- |
| `TapeStop` | 67 | Tape Stop | 0 to 1 | 0 | None | `67` |

- `Count` moves from 67 to 68. `ParameterIds.txt` grows from 105 to 106 entries with
  `Tape Stop` and its hashed id `1729`.
- It is one pair control, controller-owned like Echo Swing: the morph must not write it and
  a preset or bank does not carry it. The host project stores it with the rest of its
  parameter state.
- The control is linear with no table smoothing. The engine runs its own 120 ms ramps, and a
  host value at or above 0.5 counts as pressed.

## The panel

The **Tape Stop** button sits at the right end of the Sequencer page's drift row, on the same
row as Drift Depth, Drift Speed and Echo Swing. It is a momentary button: a press writes 1
while the pointer is held, and a release or a pointer exit writes 0, so the button is the
gesture rather than a latch. The 620x768 window does not grow.

The drawn word count moves from 499 to 500. The Sequencer page tab walk moves from 20 to 21
controls, and the button sits inside the page, clear of Echo Swing, above the contrast floor.

## How the tape stop works

`CoreEngine` reads `TapeStop` once per control block and allocates one always-prepared stereo
delay line of 150 ms beside the wet return. The engine adds a state machine with a speed
from 1 to 0 and a lag in samples:

- On press, `m_tapeSpeed` falls by one 120 ms ramp step. The current wet frame goes into the
  tape line, the line is read at the lag distance, and the wet frame is scaled by the speed.
  While the speed falls, the lag grows by `1 - speed` samples each frame, so the write and
  read pointers separate and the echoed signal drops in pitch.
- At speed 0 the wet frame is silent and the tape line holds its state: the tape is stopped.
- On release, `m_tapeSpeed` rises by the same 120 ms ramp step, the line resumes, and the lag
  stops growing when the speed reaches 1.
- When the speed reaches 1, the wet return crossfades from the tape output to the direct wet
  over 20 ms, then the tape line and state reset. A fresh press during that crossfade starts a
  new gesture from a cleared line.

At most, press adds about 60 ms of lag and release adds another 60 ms, so the 150 ms line
covers the whole gesture. With `TapeStop` at 0 the engine skips the path, so the default
render stays bit-identical.

## Storage and downstream facts

- **Preset and bank:** unchanged. No schema version or bank change.
- **Programs, matrix, module sets:** unchanged. The randomiser skips the new id through
  `InterpolationPolicy::None`.
- **Engine memory:** one tape-stop line of 230,432 bytes at 192 kHz stereo (150 ms), always
  prepared. The full engine at 192 kHz stereo is 8,337,760 bytes, leaving 50,848 bytes in one
  engine and 101,696 in a transition, both inside the budget.
- **Render pin:** unchanged at `cf6591b260cd19ed`; a released gesture skips the path.
- **Host state:** one more parameter, 105 to 106. The parameter list stays in the same order.

## Slice

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 14.1 | Tape Stop parameter, wet-return tape-stop gesture and the Sequencer page button | HostCheck: the press lowers repeat pitch and level, the stop is silent and release restores them; ParamCheck: the host id; ProgramCheck: the button; DelayTest: the engine gesture; RenderCheck: golden unchanged | S |

### 14.1 checks

- `DelayTest`: the parameter table moves to 68 ids with `TapeStop` appended and the
  randomiser's controller-owned list gains it. A steady 440 Hz tone through a fully wet 80 ms
  echo gives lowered pitch and level during the press, silence when stopped, and the original
  pitch and level after release. Memory is pinned at 230,432 bytes for the tape line and
  8,337,760 bytes for the engine at 192 kHz stereo; the filter-only 384 kHz graph now counts
  only the tape line in its module bytes.
- `HostCheck`: parameter count 106 and an entry check for id 67, name **Tape Stop**, default
  `0.00`. A direct processor render with a steady 440 Hz tone, fully wet 80 ms echo and a
  0.5 s press / 0.8 s release reports lowered pitch and level, a silent stop and restored
  pitch and level.
- `ParamCheck`: the host parameter exists under its name with range 0 to 1 and default 0;
  the golden id list grows to 106 entries.
- `ProgramCheck`: the Sequencer page carries the **Tape Stop** button, inside the page and
  clear of Echo Swing; the press writes 1, the release writes 0 and a pointer exit writes 0.
  Loss of focus ends a pointer hold or a key hold. Return and space hold the parameter at 1 and
  light the button, and releasing the key writes 0 and clears the light; a host's Ctrl and
  Return leaves both alone. The contrast run reports 500 words and the tab walk reads 21 of 21
  on the Sequencer page.
- `RenderCheck`: the reference stays bit-identical at `cf6591b260cd19ed`; `PresetCheck`,
  `RegisterCheck`, `StandaloneCheck` and `VersionCheck` keep their results.

## Doc updates

- `docs/Feature-Brainstorm.md`: row 33 becomes `done 14.1`, with rows 30, 32, 35 and 36
  still `new` and row 38 `deferred`; update the 2026-12-16 note and the closing paragraph.
- `docs/User-Guide.md`: add the **Tape Stop** button to the Sequencer page text and the
  parameter list, explain the held press and release gesture, and add it to the saving
  paragraph.
- `docs/Feature-Plan.md`: update the host parameter count to 106 and name tape stop.
- `docs/Feature-Plan-0.9.md`: note that row 33 is done as 14.1.
- `docs/Feature-Plan-0.10.md`: this progress section records the measured readings.

## Risks and refusals

- **Dry sound stays:** the gesture shapes only the wet return, as a tape stop on the echoes
  should; the dry path keeps passing.
- **No latch:** the button is momentary. A host automation lane holds the value at 1 while it
  wants the stop and writes 0 to release it.
- **First press from rest:** the line starts empty and one sample of lag, so the first frames
  of a held press rise into the slowed voice rather than replaying old audio.
- **Re-press during release:** a press during the 20 ms restore crossfade starts a new
  gesture with a cleared line, so one press never inherits the previous line's tail.
- **Tempo and sync:** no tempo rule changes. Tape stop is a local gesture on the wet return.

## Not in this plan

Rows 30, 32, 35 and 36 of `docs/Feature-Brainstorm.md` stay `new` and unbuilt in this plan.
Row 36 (tone curve display) is done as 15.1 in `docs/Feature-Plan-0.11.md`. Row 38 (CLAP
build) stays deferred, and signing and the DAW render follow-up keep their existing status.

## Progress

### 14.1 - tape stop

Done on 2026-12-17.

- **Core:** `ParameterId::TapeStop` is id 67, `Count` is 68, and the controller-owned list
  includes it. `CoreEngine` adds one 150 ms tape-stop line, the 120 ms speed ramps, the 20 ms
  restore crossfade and `reset()`/`prepare()` state starts. Memory is pinned at 230,432 bytes
  for the line and 8,337,760 bytes for the engine at 192 kHz stereo, with 50,848 bytes left
  in one engine.
- **Adapter:** `TapeStop` is a pair control named `Tape Stop`, read once per block and sent
  to the engine. The editor adds a momentary **Tape Stop** button at the right of the
  Sequencer page's drift row.
- **Measured:** `DelayTest` reads `tape stop: 440 Hz base 440 Hz level 0.212135, press
  206.718 Hz level 0.100116, stopped level 0, release 440 Hz level 0.212135` and
  `resources: 192 kHz stereo is 8337760 bytes`. `HostCheck` reads `parameters: 106 (expected
  106)`, `tape stop: base 440.0 Hz level 0.2121, press 206.6 Hz level 0.1001, stopped level
  0.00000, release 440.0 Hz level 0.2121` and `tapeStop=ok`. `ParamCheck` reads
  `tape stop: 0.00`, `ids 106 compared with ParameterIds.txt` and `tapeStop=ok ids=ok`.
  `ProgramCheck` reads `contrast: 500 words`, `tab walk on sequencer: 21 of 21 controls`,
  `drift dials: depth 98x52 at 8, speed 98x52 at 106, swing 98x52 at 204` and
  `tape stop: 86x24 at 504,236 press 1 release 1 exit 1 focus 1/1 Return 1/1 space 1/1 host key 1`.
  `RenderCheck` reads `reference:
  cf6591b260cd19ed bit-identical`; `PresetCheck` reads `preset=ok`; `RegisterCheck`,
  `StandaloneCheck` and `VersionCheck` all exit 0.
