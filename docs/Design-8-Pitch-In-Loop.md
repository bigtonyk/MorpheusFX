# Design: pitch shift in the feedback loop (item 8)

The item is one line: "Plus or minus twelve semitones, stepped; a delay becomes a shimmer." This
pass settles what that means, where the shifter sits, what it costs, and what the checks
measure. It takes the item into the plan, on the strength of
`docs/Stability-8-Pitch-In-Loop.md`.

## What the loop is now

- Each path writes `wetIn + self * feedback + cross * feedback`, and the gains are bounded: a
  self gain is at most 0.9, and `limitCrossGain()` keeps `|self| + |cross|` at or below 0.95.
- The shifter (S6) sits outside the loop, on the way in. Its window is 50 ms, its reported
  latency is 50 ms, and its level blends it with its own delayed dry.
- The dry is the input, or the input delayed by the shifter's latency while that shifter is
  engaged. The host's delay compensation is that figure.
- Every output sample passes `sanitize()`, which clamps it to ±4.0.

## The four gates, and the two this pass corrects

The stability report named four gates. Two hold as written, and two do not survive the design.

- **The shifter's gain stays at or below 1.** Holds. The two heads use raised-cosine gains that
  sum to 1 in amplitude, so `|out| <= max|in|`. The item must not add a gain of its own, and a
  check pins the figure.
- **The loop's ceiling includes the shifter.** Holds. The shifter adds no magnitude gain, so the
  existing 0.95 bound still describes the loop. The item adds no second gain.
- **The delay range drops to 1950 ms.** Corrected: it does not. The main line holds `T`, and the
  shifter's own line holds its 50 ms. The loop's period is `T + 50 ms`, but nothing reads that
  far from the main line, so a patch at 2000 ms stays inside both lines.
- **The reported latency counts the shifter once.** Corrected: it does not change. The dry never
  passes the loop shifter, so the host's compensation stays what it is. The wet's first repeat
  arrives 50 ms later, which is a change in the delay's sound, not in the plugin's latency. The
  render pin does not move, because 0 is the bypass.

## Where the shifter sits

On the frame the loop writes, after the gains and the smeared input:

```
read -> damp -> self and cross gains -> + wetIn -> shifter -> write
```

- The sum, not the feedback alone. The build corrected this pass here: the slice's own check
  asks the first repeat to land an octave up and one shifter length after the delay, which only
  holds if the new input passes the shifter too. A shifter on the feedback alone would leave
  the first repeat unshifted, and the diagram above first read that way.
- One shifter per path, because the two writes differ: a shared shifter would mix the paths'
  feedback and break the cross-feed's shape.
- The input shifter stays where it is. The two are separate stages with separate controls.
- A frozen path (4.1) keeps its loop, and its shifter keeps running, as the diffuser does, so
  unfreezing starts from recent audio.
- The shifter is bypassed at 0 semitones: it reads and writes nothing, reports no latency, and
  the loop is exactly the loop this build has.

## The stage

- Always present, not a module. No set names it, so it does not join the module chooser, the
  module table or `moduleBytesFor`. The diffuser (6b) is the precedent.
- Two shifters per engine, one per path, each with the shifter's 100 ms line.
- Memory: 153,632 bytes a shifter at 192 kHz stereo, which is what the input shifter already
  measures, so 307,264 an engine and 614,528 for a pair, about 600 KB. The full module set holds
  7,339,264 of the 8 MiB budget, so a graph still fits with about 725 KB to spare.
  `getLoopPitchBufferBytes()` reports the stage's own bytes, as the diffuser's accessor does.

## The control

- `LoopPitch` at 61, stepped, -12 to +12 semitones, 0 by default and 0 is the bypass. One value
  per end, like the trim and the diffusion, so the adapter gives each end a copy, a morph
  interpolates it and a preset stores it.
- Host ids: 99 (97 plus the two copies), pinned in `ParameterIds.txt`.
- Preset: version 20, `a61` and `b61` inside each end. A version-19 document reads 0 at both
  ends, which is the bypass its build played.
- Bank: `p61`, no version change. A file without the key keeps the value the slot ships with.
- Register slot: one more cell, 23 values (22 program values and the panel rate), shipped 0.
- Panel: the tap-division row's third cell, which is free and about 40 px tall. 8a's check
  found the cell holds a labelled list beside the division - box 97 px in a 101 px cell, longest
  name 27.5 px - so the stepped value is a list of whole semitones rather than the slider this
  pass first named. The row takes no height from the panels.

## What the sound does

- Each pass shifts the content by the ratio `r = 2^(semitones/12)`, so the repeats climb or fall
  by that ratio every time. The loop's period grows by the shifter's 50 ms.
- Upward, the content crosses Nyquist and folds back: the level stays bounded, but the sound
  turns harsh at the top of the range.
- Downward, the content collects near DC, where the loop has no high-pass. The output stays
  finite, but a low-frequency component can eat headroom.
- The head swap's phase jump moves the loop's comb each pass, so a steady tone can pulse.

## The slices

### Slice 8a - the control

| Item | What lands |
| --- | --- |
| Id and host parameters | `LoopPitch` at 61, `kProgramParameters` 21 to 22, the host's list 97 to 99 (`a61`, `b61`), the program-version table 20 |
| Preset | schema 20, two keys per end, the older-document default |
| Register slot | one more cell, shipped 0, written to a bank as `p61` |
| Panel | the stepped slider in the tap-division row's spare cell |
| Panels' asserts | the chooser-layout static assert now closes with the new id |

Measured by this slice, and failing before it:

- `ProgramCheck`: the control is absent, then it is on the panel, writes the parameter a host
  reads, and its cell holds its longest name.
- `PresetCheck`: the round trip, a version-19 document reading 0, and a version-20 document
  without the key refused by name.
- `HostCheck`: 97 becomes 99, and both names are reachable as `A: Loop Pitch` and
  `B: Loop Pitch`.
- `RenderCheck`: the golden re-renders byte for byte, because the default is 0.
- `RegisterCheck`: a stored slot keeps its value, and a bank written before the key reads 0.

### Slice 8b - the shifter in the loop

| Item | What lands |
| --- | --- |
| Engine | two `PitchShifter` stages, one per path, prepared off the audio thread, bypassed at 0 |
| Path | the feedback sum, between the gains and the write |
| Memory | `getLoopPitchBufferBytes()`, 307,264 bytes an engine at 192 kHz stereo; `moduleBytesFor` unchanged |
| Tests | `src/Tests/DelayTests/LoopPitchTest.cpp`, `HostCheck`'s octave repeat |

Measured by this slice, and failing before it:

- `DelayTest`: a repeat lands an octave up at +12. The second repeat's peak frequency is twice
  the first's, within a stated tolerance.
- `DelayTest`: the loop's period is `T + 50 ms` at +12, and `T` at 0.
- `DelayTest`: the shifter's magnitude gain, measured from its impulse response, is at or below
  1.0 at +12 and -12.
- `DelayTest`: the stability run. Feedback 0.9 on both paths, +12 and -12, ten seconds of noise:
  every sample finite, the peak at or below 4.0, and the energy below 20 Hz reported.
- `HostCheck`: a repeat lands an octave up, which is the item's own claim.
- `RenderCheck`: the golden re-renders byte for byte at 0, so the bypass is exact.

## Refused, and why

- **Reusing the input shifter.** It would move the existing feature and every golden, and the
  input shifter's place is the input. The item is about the loop.
- **A module in the set.** A stage that is always present would add a row to the chooser and a
  module to every preset for no choice a player would make. The diffuser's shape is the
  precedent.
- **Delaying the dry by the loop shifter's latency.** The dry does not pass the loop, so the
  host's compensation does not change. Delaying it would add 50 ms for nothing.
- **A continuous semitone control.** The item says stepped, and a stepped value is a table a
  check can name.
- **One shifter for both paths.** The two writes differ, so a shared shifter would mix the
  paths' feedback and break the cross-feed's shape.

## Decided at build time

- Whether the tap-division row's spare cell holds the control and its longest name. 8a
  answered it: the cell holds a labelled list, and the slider this pass named became that list.
- What the list's items write. The shared helper wrote an item's index, which is right for the
  three lists whose range starts at 0; 8a's starts at -12, so the helper now offsets by the
  parameter's own lowest value.
- The peak and low-frequency figures for the stability run, which the first render names:
  +12 holds at 0.87 peak with 0.0869 rms below 20 Hz, and -12 at 0.81 and 0.0870.
- How the gain gate is measured. A downward sweep never carries an impulse back at full
  weight, so an impulse reads 0 at -12 and says nothing about the pair; a constant input reads
  the pair's weights, which sum to 1, and reads 1.000 at both ends.
- What the host check starts from. Its first version ran on the shared instance and wrote only
  end A. The position held 0, but that instance was still playing the program the checks before
  it had loaded, with that program's mix and module set, so the burst came back dry one input
  shifter length late and no echo landed at A's delay. It now loads its own instance, gives the
  two ends different delays so its window names the end it read, and reads the position it
  wrote back.
- How a turn of the list joins the loop. A bypassed shifter read nothing, so its line was
  empty when it engaged and the wet dropped out for its 50 ms; the frame also jumped between
  the shifted and unshifted signal. The line is now fed every frame, and the frame crossfades
  over 10 ms, with the level held until the fade reaches 0 so the fade has a signal to read.
  Measured: the quietest 5 ms window across a turn is 0.601 against a level of 0.588 (it was
  0.000), and the sharpest step a turn adds, 0.3048, stays inside four times the shifted loop's
  own steady step, 0.158. The shifted loop rings near Nyquist on its own, because the sweep's
  delay reaches 0 for part of each pass; that is the shifter's character, not the turn's.
- What the stage costs to run. Measured on the Release tree, stereo, at 44.1 and 96 kHz: about
  530 ns per frame with the shift engaged, at both rates and in both directions, which is 1.5
  times the engine's cost with the stage bypassed. The table is in the stability report. A
  bypassed shifter still takes one write per frame, so a turn finds a warm line.
- Whether +12 is worth its aliasing. That is a listen, not a check.
