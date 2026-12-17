# Feature plan 0.9: echo swing (item 31)

Written 2026-12-16, after `docs/Feature-Plan-0.8.md` closed. `docs/Feature-Brainstorm.md`
row 31 is the only item this plan takes; rows 30, 32, 33, 35 and 36 stay `new`, and row 38
stays `deferred`. Row 31 is the smallest open sound item, and it uses the tempo path and the
Sequencer page's spare row that the drift autopilot already left in place.

## Where the plugin is

The plugin holds 105 host parameters, 32 register slots, 18 factory programs, a 21-version
preset document and a `.mfxb` bank file, with both a VST3 and a standalone. Tempo-synced echoes
already resolve from the row's divisions against the host or tap tempo. The render pin is
`cf6591b260cd19ed`.

## The idea, stated as a sound

A synced echo can swing. **Echo Swing** moves the odd repeats later, while the even repeats
stay on the grid the echo already follows. At 0 the echo is straight and the sound is
unchanged. At 1 each odd repeat moves later by half a delay, up to a cap of 125 ms.

For a delay time `D` and swing amount `s`, the odd-repeat shift is:

`shift = min(s * D / 2, 125 ms)`

The echo arrives at:

- odd repeats (1, 3, 5 ...): `k * D + shift`
- even repeats (2, 4, 6 ...): `k * D`

The intervals alternate between `D + shift` and `D - shift`, so a pair of repeats still fills
`2 * D`. The host's tempo does not move: a tempo change moves `D`, and the swing follows it.
For a 250 ms delay at swing 1 the odd repeats are at 375 and 875 ms and the even repeats at
500 and 1000 ms. For a 500 ms delay the 125 ms cap holds the odd repeats at 625 and 1625 ms,
with the even repeats at 1000 and 2000 ms. A hosted VST3 check on program 2's 62.5 ms
division at 120 bpm reads straight repeats at 62.5, 125, 187.5 and 250 ms, and swing 1
repeats at 93.75, 125, 218.75 and 250 ms.

Swing applies to the two main echo paths, A and B. The tap delay and the reverb are out. A
frozen path holds its read head still, so freeze wins over swing. Swing 0 is the exact bypass.

## The parameter

One id is appended after `DriftSpeed` (65), so every earlier id keeps its number:

| Id | Value | Name | Range | Default | Interpolation | Host id |
| --- | --- | --- | --- | --- | --- | --- |
| `EchoSwing` | 66 | Echo Swing | 0 to 1 | 0 | None | `66` |

- `Count` moves from 66 to 67. `ParameterIds.txt` grows from 104 to 105 entries with
  `Echo Swing` and its hashed id `1728`.
- It is one pair control, controller-owned like the drift, the tilt and the output trim: the
  morph must not write it and a preset or bank does not carry it. The host project stores it
  with the rest of its parameter state.
- The control is linear, with the table's 20 ms ramp. The panel shows the amount from 0 to 1
  as the other fractional dials do.

## The panel

The dial sits on the Sequencer page in the row under the eight Step dials, beside Drift Depth
and Drift Speed. The page already carries the tempo source and the other shared timing
controls, and the drift row has four spare cell widths. Echo Swing takes the third one-cell
width, with the label **Echo Swing**, so the 620x768 window does not grow.

The drawn word count moves from 497 to 499. The Sequencer page tab walk moves from 19 to 20
controls, and the dial sits inside the page, apart from the two drift dials, above the
contrast floor.

## How the swing works

`CoreEngine` reads `EchoSwing` once per control block through its normal parameter targets
and smoother, so the audio thread never calls back to the adapter and allocates nothing.

Each main echo path keeps a small route line of 250 ms beside its main delay line. For a delay
`D` and swing `s`, the engine takes `delta = min(s * D / 2, 125 ms)` and splits the path:

- the main read distance is `D - delta`
- the small route line reads `2 * delta`

Each path keeps a two-step phase that advances once per frame. The long step lasts
`D + delta` and takes the route line, so the odd repeat arrives at `D + delta`. The short
step lasts `D - delta` and takes the direct path, so the next repeat arrives at `2 * D`.
The long step is active at `reset()` and `prepare()`, so the first repeat after a reset is
the moved one. A delay change does not restart the phase; it only changes the phase lengths
from that frame on.

The route weight crossfades over 5 ms at each step boundary, so the switch does not click.
The route line is fed by the current weighted loop frame, so a short step leaves no stale
copy to re-enter later. At swing 0 the route stays silent and the direct path is unchanged;
a frozen path sets `delta` to 0 and also takes the direct path. The feedback matrix, the tap
path and every other module keep their existing code.

## Storage and downstream facts

- **Preset and bank:** unchanged. No schema version or bank change.
- **Programs, matrix, module sets:** unchanged. The randomiser skips the new id through
  `InterpolationPolicy::None`.
- **Engine memory:** two swing route lines, each 384,032 bytes at 192 kHz stereo (250 ms),
  add 768,064 bytes. The full engine at 192 kHz stereo is 8,107,328 bytes, leaving 281,280
  bytes in one engine and 562,560 in a transition, both inside the budget.
- **Render pin:** unchanged at `cf6591b260cd19ed`; swing 0 skips the route.
- **Host state:** one more parameter, 104 to 105. The parameter list stays in the same order.

## Slice

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 13.1 | Echo Swing parameter, swung repeat timing and the Sequencer page dial | HostCheck: odd repeats move while even repeats stay on the grid at the host tempo; ParamCheck: the host id; ProgramCheck: the dial; DelayTest: finite at full swing; RenderCheck: golden unchanged | S |

### 13.1 checks

- `DelayTest`: the parameter table moves to 67 ids with `EchoSwing` appended and the
  randomiser's controller-owned list gains it; the stress ceiling still drives 36 parameters.
  An impulse through the engine at 250 ms reads straight arrivals at 250, 500, 750 and 1000
  ms, swing 1 at 375, 500, 875 and 1000 ms, and swing 0.5 at 312.5, 500, 812.5 and 1000 ms.
  At 500 ms, swing 1 reads 625, 1000, 1625 and 2000 ms, which shows the 125 ms cap. A render
  at full swing and maximum delay stays finite. It prints `[PASS] swing: ...`.
- `HostCheck`: `kExpectedParameterCount` reads 105; Echo Swing exists by id and name with
  default `0.00`. The hosted VST3 loads program 2 with playhead tempo 120 bpm and renders an
  impulse with a longer tail for the swing case. The swing smoother and tempo settle first,
  then `reset()` starts the phase and the impulse enters at once. With swing 0 the repeats
  read 62, 125, 187 and 251 ms. With swing 1 the odd repeats read 95 and 219 ms, the even
  repeats stay at 126 and 252 ms. At 60 bpm the delay is 125 ms and the repeats read 187, 251,
  437 and 502 ms. It prints `echo swing: straight 62.0/125.0/187.0/251.0, swing
  95.0/126.0/219.0/252.0, 60 bpm 187.0/251.0/437.0/502.0`, `echoSwing=ok`.
- `ParamCheck`: the host parameter exists under its name with range 0 to 1 and default 0;
  the golden id list grows to 105 entries. It prints `echo swing: 0.00`, `ids 105 compared
  with ParameterIds.txt`, `echoSwing=ok ids=ok`.
- `ProgramCheck`: the Sequencer page carries the Echo Swing dial and label inside the page,
  apart from Drift Depth and Drift Speed; the contrast run reports 499 words and the tab walk
  reads 20 of 20 on the Sequencer page. It prints `drift dials: depth 98x52 at 8, speed 98x52
  at 106, swing 98x52 at 204`.
- `RenderCheck`: the reference stays bit-identical at `cf6591b260cd19ed`; `PresetCheck`,
  `RegisterCheck`, `StandaloneCheck` and `VersionCheck` keep their results.

## Doc updates

- `docs/Feature-Brainstorm.md`: row 31 becomes `done 13.1`, with rows 30, 32, 33, 35 and 36
  still `new` and row 38 `deferred`; update the 2026-12-16 note and the closing paragraph.
- `docs/User-Guide.md`: add the **Echo Swing** control to the Sequencer page text and the
  parameter list, explain which repeats move and the 125 ms cap, and add it to the saving
  paragraph.
- `docs/Feature-Plan.md`: update the host parameter count to 105 and name echo swing.
- `docs/Feature-Plan-0.9.md`: this progress section records the measured readings.

## Risks and refusals

- **Odd-repeat cap:** the odd shift stops at 125 ms, so long delays do not move the full half
  delay. The two 250 ms route lines are what fit the remaining 8 MiB engine budget; the cap
  is documented in the guide and measured in DelayTest.
- **First repeat moves:** swing 1 delays the first repeat too, because the odd repeats are
  the moved ones. That is the stated shape; a player who wants the first repeat on the grid
  can leave swing at 0.
- **Phase steps:** changing the route between phases can click if done as a jump. The 5 ms
  crossfade prevents the step, and the check reads the repeat arrivals within tolerance.
- **No extra sync path:** swing follows the tempo path that already resolves divisions. It
  adds no MIDI clock rule, no transport feature and no second tempo source.
- **Frozen and bypassed paths:** a frozen path holds its unmodulated read, and swing 0 skips
  the route entirely.

## Not in this plan

Rows 30, 32, 35 and 36 of `docs/Feature-Brainstorm.md` stay `new` and unbuilt. Row 33 (tape
stop) is done as 14.1 in `docs/Feature-Plan-0.10.md`. Swing for the tap delay or reverb, a
separate swing amount per end, swing patterns that change over bars, and odd/even reversal are
out. Row 38 (CLAP build) stays deferred, and signing and the DAW render follow-up keep their
existing status.

## Progress

### 13.1 - echo swing

Done on 2026-12-16.

- **Core:** `ParameterId::EchoSwing` is id 66, `Count` is 67, and the controller-owned list
  and randomiser test include it. `CoreEngine` adds two 250 ms route lines, the per-path
  two-step phase, the 5 ms weight crossfade and `reset()`/`prepare()` phase starts. Memory is
  pinned at 8,107,328 bytes at 192 kHz stereo, with 281,280 bytes left in one engine.
- **Adapter:** `EchoSwing` is a pair control named `Echo Swing`, read once per block and sent
  to the engine. The editor adds the third dial to the Sequencer page's drift row.
- **Measured:** `DelayTest` reads straight 250/500/750/1000 ms, swing 1 at
  375/500/875/1000 ms, swing 0.5 at 312.5/500/812.5/1000 ms, the capped 500 ms case at
  625/1000/1625/2000 ms, and a finite full-swing maximum-delay render. `HostCheck` reads
  `echo swing: straight 62.0/125.0/187.0/251.0, swing 95.0/126.0/219.0/252.0, 60 bpm
  187.0/251.0/437.0/502.0`, `parameters: 105 (expected 105)` and `echoSwing=ok`. `ParamCheck`
  reads `echo swing: 0.00`, `ids 105 compared with ParameterIds.txt` and
  `echoSwing=ok ids=ok`. `ProgramCheck` reads `contrast: 499 words`, `tab walk on sequencer:
  20 of 20 controls` and `drift dials: depth 98x52 at 8, speed 98x52 at 106, swing 98x52 at
  204`. `RenderCheck` reads `reference: cf6591b260cd19ed bit-identical`; `PresetCheck`,
  `RegisterCheck`, `StandaloneCheck` and `VersionCheck` all exit 0.
