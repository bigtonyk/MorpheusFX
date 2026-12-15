# Stability report: pitch shift in the feedback loop (item 8)

Item 8 asks for a pitch shifter inside the delay loop, so a repeat comes back shifted and a
delay becomes a shimmer. The plan holds the item until this report says whether that loop can
run away. This report answers with the numbers the code already carries. It is an analysis, not
a measurement: no build has run a shifter in the loop yet, and the checks it asks for are
proposed, not run.

## What the loop is now

- The two paths write `wetIn + self * feedback + cross * feedback`, and the gains are bounded:
  a self gain is at most 0.9, and `limitCrossGain()` keeps `|self| + |cross|` at or below 0.95
  (`kMaxLoopGain`). That is a bound on magnitude, not on phase.
- The shifter sits outside the loop, on the way in, and its level blends it with its own
  delayed dry. Its magnitude gain is at most 1: two heads read the line, and their raised-cosine
  gains sum to 1 in amplitude, so `|out| <= max|in|`.
- The shifter's window is 50 ms, its reported latency is 50 ms, and its longest read is 100 ms.
  A shift is a ratio `r = 2^(semitones/12)`, from 0.5 to 2 over the ±12 semitone range.
- Every output sample passes `sanitize()`, which clamps it to ±4.0 (`kOutputCeiling`).
- The delay line holds 2000 ms (`kMaxDelayMs`).

## What changes when the shifter moves into the loop

The loop stops being a fixed delay. Each pass goes through the shifter, so:

- The pitch multiplies by `r` on every pass: `f(n+1) = r * f(n)`. Upward, the content climbs an
  octave per pass; downward, it falls.
- The loop's period grows by the shifter's latency: `T + 50 ms` per pass, where `T` is the
  delay time. The period does not multiply, because the read speed sets the pitch and the delay
  line sets the time.
- The shifter's phase jumps at each head swap. In a loop, that changes how a repeat sums with
  the loop's own content, so the loop's gain at one frequency wanders from pass to pass.

## The stability argument

The loop is a feedback loop around an operator whose magnitude gain is at most 1. The small-gain
theorem applies to a time-varying operator as well as a fixed one: if the loop's gain is below 1
at every pass, the closed loop is bounded, whatever the phase does.

- The loop's gain is `|self| + |cross| <= 0.95`, and the shifter adds no magnitude gain, so the
  product is at most 0.95 per pass. Each pass loses at least 5%.
- The closed loop's worst-case amplification is `1 / (1 - 0.95) = 20`, which is 26 dB. That is
  the ceiling at any one frequency, including DC, where the loop has no high-pass.
- `sanitize()` clamps the output at 4.0, so even a signal that reaches the 20x bound cannot
  leave the engine above that figure.

So the loop cannot grow without bound. The risks are audible, not runaway:

1. **Upward shift and aliasing.** Content climbs past Nyquist on each pass and folds back. The
   folded content is broadband, so it can land on a frequency where the loop's comb has gain.
   The level stays bounded, but the sound turns harsh and noisy rather than shimmering.
2. **Downward shift and low-frequency buildup.** Content falls toward DC on each pass, and the
   loop has no high-pass, so the 20x bound applies where it is largest. The output stays finite,
   but a DC or sub-audio component can eat headroom and make the wet dull and quiet.
3. **Comb wander.** The head swap's phase jump moves the loop's comb each pass, so a steady tone
   in the loop can pulse at the sweep's rate. That is a sound to judge, not a stability fault.

## The gates the item must meet

- **The delay time does not need to drop.** The design pass re-derived this gate: the main line
  holds `T`, and the shifter's own line holds its 50 ms, so a patch at 2000 ms reads inside
  both. The loop's period is `T + 50 ms`, but nothing reads that far from the main line.
- **The shifter's magnitude gain must stay at or below 1.** The two-head crossfade gives that
  today. A future change that sums the heads without the raised-cosine pair would break the
  argument, so a check has to pin it.
- **The loop's ceiling must include the shifter.** `limitCrossGain()` bounds the two feedback
  gains. It does not know about a module in the loop, so the item must keep the shifter's gain
  inside that bound rather than add a second gain of its own.
- **The reported latency does not change.** The design pass re-derived this gate too: the dry
  never passes the loop shifter, so the host's compensation stays what it is. The wet's first
  repeat arrives 50 ms later, which is a change in the delay's sound, not in the plugin's
  latency. No golden moves, because 0 is the bypass.

## What must be measured before it ships

- `DelayTest`: feedback 0.9 on both paths, shift +12 and -12, ten seconds of noise. Every sample
  finite, the peak at or below 4.0, and the low-frequency energy (below 20 Hz) reported, so the
  downward case's buildup is a number rather than a worry.
- `DelayTest`: the loop's period at the top of the delay range, with the shifter engaged, stays
  inside the line: the first repeat lands at `T + 50 ms` and the second at `2T + 100 ms`.
- `DelayTest`: the shifter's magnitude gain, measured as the peak of its impulse response over
  the window, is at or below 1.0 at ±12 semitones.
- `DelayTest`: a turn of the list keeps the wet. The quietest 5 ms window across the turn is
  above half the level before it, and the sharpest step a turn adds stays inside four times the
  shifted loop's own steady step. The first build failed both: the wet fell to 0.000 for the
  shifter's 50 ms, because a bypassed shifter's line was empty when it engaged. The line is fed
  every frame now and the frame crossfades over 10 ms, and the same render reads 0.601 against
  0.588, with the turn's step at 0.3048 against the shifted loop's own 0.158.
- `HostCheck`: a repeat lands an octave up at +12, which is the item's own claim.
- `RenderCheck`: the golden does not move, because 0 is the bypass and a bypassed stage reads
  and writes nothing. (This bullet first said the goldens move; the design pass re-derived it,
  and 8b measured it: `reference: cf6591b260cd19ed bit-identical`.)

## What the stage costs to run

Measured with `MorphFXBenchmark` on the Release tree, stereo, 512-frame blocks, the same
configuration for every case, 15 interleaved passes and the median. The only difference between
a row's three columns is the loop-pitch parameter.

| Run | Rate | 0 (bypass) | +12 | -12 | +12 - 0 | -12 - 0 |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | 44.1 kHz | 349.58 | 887.99 | 892.09 ns/frame | +528.89 | +533.85 |
| 1 | 96 kHz | 368.80 | 889.96 | 896.89 ns/frame | +530.55 | +532.23 |
| 2 | 44.1 kHz | 307.98 | 768.62 | 787.15 ns/frame | +461.90 | +475.25 |
| 2 | 96 kHz | 308.95 | 782.60 | 788.66 ns/frame | +473.89 | +477.81 |

Two runs a few minutes apart differ by about 12% in every absolute figure, as the benchmark's
notes say this host does; the ratio is what holds. The stage costs 1.5 times the whole engine's
cost with the stage bypassed, so a patch with the shift on spends 2.4 to 2.5 times what it spent
with it off, at both rates and in both directions: about 4% of real time at 44.1 kHz against
1.5%, and 5% at 96 kHz against 3.5%.
The "0" column is not the pre-8b engine: since a turn must find a warm line, a bypassed shifter
still takes one write per channel per frame, so part of that column is the stage's floor.

The stage's price is paid only when a player turns the list away from 0, and 0 stays byte for
byte the old render. That is the trade the item makes, and this table is what it costs.

## Verdict

The item is safe to build. The loop's existing 0.95 ceiling and the shifter's unity magnitude
gain bound it at 20x, and the output clamp holds the rest. Both gates are measured now: the
shifter reads 1.000 at +12 and -12 from a constant input, and the loop holds at 0.87 peak with
0.0869 rms below 20 Hz at +12 and 0.81 with 0.0870 at -12. It is not safe to build without the
two gates that hold - the shifter's gain at or below 1, and the loop's ceiling including it -
and the aliasing and low-frequency risks are sound questions that only a listen can settle. The
plan takes the item, with the five checks above as its evidence.
