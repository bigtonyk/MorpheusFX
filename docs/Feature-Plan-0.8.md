# Feature plan 0.8: morph drift autopilot (item 34)

Written 2026-12-16, after `docs/Feature-Plan-0.7.md` closed. `docs/Feature-Brainstorm.md`
row 34 is the only item this plan takes; rows 30-33, 35 and 36 stay `new`, and row 38 is
`deferred`.

## Where the plugin is

The plugin holds 104 host parameters - 102 before this slice and two added here - 32
register slots, 18 factory programs, a 21-version preset document and a `.mfxb` bank file,
with both a VST3 and a standalone. The render pin is `cf6591b260cd19ed`.

## The idea, stated as a sound

A held patch can breathe by itself. **Drift Depth** sets how far Position moves either side
of the centre it holds, and **Drift Speed** sets how fast it moves there. At depth 0 the
autopilot is off and the sound is unchanged; the player hears the same static blend as before
the control existed.

The swing is a sine around the centre. Depth is a fraction of half the axis: depth 0.4 moves
Position 0.2 either side of the centre, so depth 1 at centre 0.5 reaches both ends. The
speed is 0.05 to 1 Hz, with 0.2 Hz as the default. Moving Position by hand or from the host
while the drift runs moves the centre and starts the swing again there. Returning Depth to 0
puts Position back on the centre and holds it there. The sequencer, a gesture capture or
replay, and a timed glide own Position while they run; the autopilot pauses and takes the
Position they leave as its new centre when they stop. The engine's own smoothing carries the
motion.

## The parameters

Two ids are appended after `LoopColour` (63), so every earlier id keeps its number:

| Id | Value | Name | Range | Default | Interpolation | Host ids |
| --- | --- | --- | --- | --- | --- | --- |
| `DriftDepth` | 64 | Drift Depth | 0 to 1 | 0 | None | `64` |
| `DriftSpeed` | 65 | Drift Speed | 0.05 to 1 Hz | 0.2 | None | `65` |

- `Count` moves from 64 to 66. `ParameterIds.txt` grows from 102 to 104 entries with
  `1726  Drift Depth` and `1727  Drift Speed`.
- Both are pair controls, added once beside the gesture switches, and controller-owned like
  the sequencer and the gesture: a morph must not write them and a preset does not carry
  them. The host project stores them with the rest of its parameter state.
- Speed is heard as a ratio, so its normalisation is logarithmic. Depth is linear. Both use
  the table's 20 ms ramp.

## The panel

The two dials sit on the Sequencer page in a row under the eight Step dials, a Modern cell's
width each. The Sequencer page already owns the other controls that move Position, and its
spare height takes the row without growing the 620x768 window. Each dial has its label,
**Drift Depth** and **Drift Speed (Hz)**, and is a parameter so a host lane and this surface
are one value. The drawn word count moves from 493 to 497.

## Storage and downstream facts

- **Preset and bank:** unchanged. No schema version or bank change.
- **Programs, matrix, module sets:** unchanged. The randomiser skips both ids through
  `InterpolationPolicy::None`.
- **Render pin:** unchanged at `cf6591b260cd19ed`; depth 0 skips the drift.

## Slice

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 12.2 | The drift autopilot: parameters, controller swing and the two Sequencer page dials | HostCheck: Position moves around the centre at the set speed and stops at zero depth; ParamCheck: the two host ids; ProgramCheck: the two dials; RenderCheck: golden unchanged | S |

### 12.2 checks

- `DelayTest`: the parameter table moves to 66 ids with the two ids appended;
  the randomiser's controller-owned list gains both and the stress ceiling skips them.
- `HostCheck`: `kExpectedParameterCount` reads 104; the two pair parameters exist by id and
  name with defaults `0.00` and `0.20`. The drift block sets Position to 0.5, depth 0.4 and
  speed 1 Hz, and samples Position each block: the high and low are 0.700 and 0.300 at 0.25 s
  and 0.75 s, returning depth to 0 holds 0.500, and a fresh run at 0.5 Hz peaks at 0.50 s.
  It also turns the sequencer on while the drift runs: Position holds Step 1 at 0.000, and
  after the sequencer stops the drift resumes around a fresh 0.5 centre. It prints `drift:
  centre 0.500, depth high 0.700 at 0.25 s, low 0.300 at 0.75 s, zero 0.500, 0.5 Hz peak
  0.700 at 0.50 s, sequencer 0.000, resumed 0.700`, `drift=ok`.
- `ParamCheck`: the two host parameters exist under their names with the stated ranges and
  defaults, and the golden id list grows by the two hashed ids. It prints
  `drift: 0.00 | 0.20`, `ids 104 compared with ParameterIds.txt`, `drift=ok ids=ok`.
- `ProgramCheck`: the Sequencer page carries both dials and their labels inside the page,
  apart from each other; the contrast run reports 497 words and the tab walk includes both
  dials (19 of 19 on the Sequencer page); it prints
  `drift dials: depth 98x52 at 8, speed 98x52 at 106`.
- `RenderCheck`: the reference stays bit-identical; `PresetCheck`, `RegisterCheck`,
  `StandaloneCheck` and `VersionCheck` keep their results.

## Doc updates

- `docs/Feature-Brainstorm.md`: row 34 becomes `done 12.2`, with rows 30-33, 35 and 36 still
  `new` and row 38 `deferred`; update the 2026-12-16 note and the closing paragraph.
- `docs/User-Guide.md`: add the **Morph drift autopilot** section, the two dials to the
  Sequencer page text and the parameter list, and the autopilot to the saving paragraph.
- `docs/Feature-Plan.md`: update the host parameter count to 104 and name the autopilot.
- `docs/Feature-Plan-0.8.md`: this progress section records the measured readings.

## Progress

### 12.2 - the morph drift autopilot

Done 2026-12-16. The two parameters, the controller swing and the two Sequencer page dials
are in; the checks read the swing through the hosted VST3 and the controls in the window.

The checks were built in `build/adapter` and `build/core` with MSVC and Ninja:

- `DelayTest` (`ALL TESTS PASSED`): `parameters: 66 stable ids with complete metadata`;
  the randomiser skips exactly the 30 controller-owned ids and the stress ceiling still
  drives 36 parameters.
- `MorphFXHostCheck`: `parameters: 104 (expected 104)`, `drift: centre 0.500, depth high
  0.700 at 0.25 s, low 0.300 at 0.75 s, zero 0.500, 0.5 Hz peak 0.700 at 0.50 s, sequencer
  0.000, resumed 0.700`, all `RESULT` fields ok, `drift=ok`, exit 0.
- `MorphFXParamCheck`: `drift: 0.00 | 0.20`, `ids 104 compared with ParameterIds.txt`,
  `RESULT ... colour=ok drift=ok ids=ok`, exit 0.
- `MorphFXProgramCheck`: `contrast: 497 words on four surfaces, lowest 5.92:1`,
  `drift dials: depth 98x52 at 8, speed 98x52 at 106`, tab walk on sequencer `19 of 19
  controls`, `RESULT progbox=ok`, exit 0.
- `MorphFXRenderCheck`: `reference: cf6591b260cd19ed bit-identical`, exit 0.
  `MorphFXPresetCheck` `preset=ok`; `MorphFXRegisterCheck`
  `RESULT registers=ok audio=ok bank=ok`; `MorphFXStandaloneCheck` all `RESULT` fields ok;
  `MorphFXVersionCheck` `RESULT golden=ok projects=ok bundle=ok tag=skipped`; all exit 0.

Row 34 is now `done 12.2` in the brainstorm; rows 30-33, 35 and 36 stay `new`, and row 38
is `deferred`.
