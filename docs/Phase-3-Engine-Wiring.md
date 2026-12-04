# Phase 3: wiring the Classic surface into the engine

Task 4/5 work, one parameter at a time, in the order `Phase-3-Control-Mapping.md`
(D2) lists them. This records the slices as they land, with what was measured and
what is still inert. Slice 1: **Mix**.

## Mix (id 12): a dry/wet path, default fully wet

**The engine.** `CoreEngine` keeps a copy of the input for the chunk
(`m_dryBuffer`) and crossfades after the filter:

```
output = mix >= 1 ? wet : (mix <= 0 ? dry : dry + (wet - dry) * mix)
```

Three details are the design, not the plumbing:

- **The dry copy exists because the adapter processes in place.** Input and output are
  the same buffer, so by the time the filter has run the input is gone. The copy is made
  before anything writes, sized in `allocateBuffers`, and never allocates afterwards.
- **The crossfade is after the filter.** Mixing before it would filter the dry signal,
  which is not what a mix control means; 1 has to be the wet path this engine already
  had, including its filter.
- **`mix >= 1` skips the write entirely.** `dry + (wet - dry) * 1` is not bit-identical
  to `wet` in floating point, and "the default sounds exactly as it did" is a claim that
  should not rest on an arithmetic identity. Mix 0 writes the dry sample, so it is the
  input untouched.

The parameter already existed (task 3) as an ordinary program parameter, so nothing in
the adapter changed: `MorphController::publish()` writes the interpolated value every
block from the A/B configurations, which is exactly what makes the morph move it. A host
automating `a12` moves the mix the same way it moves a delay time.

## Verification

The host check gained two blocks and two `RESULT` fields (`mix=`, `mixmorph=`). The mix
block compares six renders, and they needed the measurement itself fixed first, which is
worth recording because the first attempts produced plausible but wrong numbers:

1. **Window alignment.** At 48 kHz a 512-sample block holds 10 2/3 cycles of the 1 kHz
   test tone, so the energy of a window depends on where in the cycle it starts - summing
   the same signal from a different block offset moved it by about 0.2%. Three blocks are
   a whole number of cycles, so every measured window is twelve blocks (64 cycles)
   starting at a block index that is a multiple of three. The same signal then sums to the
   same number wherever it sits.
2. **Static patch.** B's default LFO depth is 4 ms, so at mid-morph the delay is modulated
   by a 0.5 Hz LFO and a short window measures the LFO's phase instead of the mix. Both
   ends' depth are set to 0 for these renders. The default 0.35 feedback also has to go:
   see the note under "Unified measurement" below.
3. **Reset instead of a silence flush.** The renders above fill the delay lines with the
test tone, and the existing impulse test reads 400 ms of history - it started measuring
the previous renders' sine as "pre-echo". The first fix was sixty silent blocks; that is
gone, replaced by the reset case below.

With those in place:

```
mix: dry=0.000000 wet=58.824165 (untouched 58.824165) half=17.541208 (expected 17.541208) const_law=17.541208
```

- **0 is dry:** the difference from the input is exactly 0.
- **1 is unchanged:** the wet render matches an untouched render in the same instance
  exactly - same output and difference energies to every printed digit, and the original
  `sound:` line against the Phase 2 figures is still 39.303238 / 89.134972.
- **The law is the square:** with A at 0 and B at 1, halfway gives 17.541208 against a
  quarter of the wet difference energy, and a constant 0.5 mix at the same position
  (both ends equal) gives the same number. All three agree to every printed digit.

### Unified measurement

A review of these numbers after a reorder had them agreeing once more, but only because
the order changed: the mix block was still settling for 33 blocks on the default 0.35
feedback, so each render carried a little of the previous position's tone - 1.6% of energy
at the halfway stop, and the "constant law is exact" comparison only held when the render
before it happened to leave the right residue. Both mix blocks now share one patch (both
LFO depths and all six feedbacks at zero) and one settle (`kSettleBlocks = 80`, 853 ms,
past B's 500 ms delay), and both compare against a wet render of the same patch. With the
tail gone, every stop is exact, so one tolerance covers the lot: `kMixTolerance = 0.5%`,
twenty times the 0.2% window-to-window error the alignment cannot remove.

**What the fixed-end cases cannot see.** The dry, wet and constant-law measurements keep
both A and B at the same value, so an interpolator broken to always return one end would
still pass all three. They are path checks. The interpolation itself is only asserted by
the halfway render (A 0, B 1) and by the sweep and automation below - and the automation
case is the only one that changes a value while the morph is in motion, which no static
endpoint sweep can express.

**The assertion bites:** making the mix stage a no-op (`mix >= 0` skips every sample)
turns `dry=` into 133.680481 and prints `mix=FAILED`, exit 1. Reverted.

```
RESULT load=ok params=ok newparams=ok process=ok sound=ok mix=ok mixmorph=ok reset=ok
       programs=ok bank=ok state=ok cutoff=ok typed=ok
```

`DelayTest` passes unchanged (`ALL TESTS PASSED`, exit 0), which is the core-side
statement that the default path is still the old path.

## Host interpolation of the appended ids (`a12` while morphing)

A separate case proves the appended ids interpolate A/B through the host path, not only in
the core's `interpolateParameter` test. It runs on the shared still patch described above,
which this case needed first: B's 0.35 loop gain still leaves ~9% of the previous
position's audio in the line after 853 ms of settle, which read as a mix of 0.91 instead of
1.0 at the B end, and an earlier 33-block settle read 0.60 instead of 0.56 at position
0.75 because 352 ms is shorter than B's 500 ms delay. Both were the measurement, not the
DSP.

**Sweep.** A's Mix at 0, B's at 1, position stepped to 0, 0.25, 0.5, 0.75, 1. At each
position the mixed render is compared with a fully wet render of the same position (the
morph moves every other parameter too, so the wet signal is not the same at each stop).
The check reports the five difference energies as fractions of each position's wet energy,
in one line:

```
mix morph: sweep=ok ratios=0.0000/0.0625/0.2500/0.5625/1.0000 (p^2) worst_error=0.00% automation=53.719440 (expected 53.719952)
```

Every stop lands on position squared: the interpolated mix is the position, exactly.
Both blocks measure through one path - `settleAndMeasure()` aligns the window, settles and
measures twelve blocks, and `render()` writes a mix/morph triple and calls it - so the two
checks cannot drift apart in how they measure. Nothing is passed by out-parameter any more:
the energies come back as an `Energies` value.

**Automation mid-ride.** The host writes the position in 0.05 steps to 0.5, and `a12` is
automated to 0.75 halfway through. The applied mix is then 0.75 interpolated against 1 at
0.5 = 0.875 of the travel, and the measured difference is 53.719440 against an expected
53.719952 - 0.001% out, which is float noise across 12k samples. That is the appended id
arriving from a host while the morph is in motion and taking effect at the position
reached, which is what the schedule in `Phase-3-Control-Mapping.md` (D11) says should
happen.

**It bites:** skipping every id at or above `Mix` in `MorphController::publish()` turns the
sweep into `worst_error=100.00%` and prints `mix=FAILED mixmorph=FAILED`, exit 1. Reverted.

## Path levels (ids 13, 14)

MOD FX LVL and ECHO FX LVL are the levels of the effect's modulation portion and its echo
portion. This engine's two delay paths are exactly that split: path A is the delay the LFO
moves, path B is the unmodulated one. So `modFxLevel` is a gain on what path A puts into the
output, `echoFxLevel` the same for path B, and both are applied after the reads and before
the morph crossfade.

Neither level touches what its path feeds back. That is deliberate: a level is a mix
control, not a bypass, so muting a path leaves its tail running and unmuting it does not
start from a hole, and the cross-feedback matrix stays independent of output levels.

At unity the multiply is exact, so both defaults leave the render bit-identical. The host
check renders the patch untouched, then with the levels written to 1, and compares:

```
levels: unity=58.824139 (untouched 58.824139) mod_zero=0.000000 echo_zero=0.000000 other_end=58.824139/52.078476
```

At position 0 only path A is heard, so a zero Mod FX level silences the output while a zero
echo level changes nothing (58.824139, the first of the two `other_end` figures). At position
1 only path B is heard, at 52.078476: zero echo silences, zero mod changes nothing. Every
render in these cases writes both ends to the same value, so the morph cannot be what moves
a level; the sweep below is the case that does move one.

That orthogonality is the point of the case. A level wired to both paths, or applied after
the crossfade, still silences the end it is supposed to silence - but it fails
`other_end`, which is why the check measures the path that should be unaffected as well.

### The level interpolates

Every render above holds both ends equal, so it inherits the interpolation of ids 13/14 from
the shared table rather than measuring it. One loop sweeps both levels through the same six
stops: each level runs 1 -> 0 across the morph with the other path muted, so the output is one
path's signal scaled by the interpolated level and by the crossfade weight. Compared with a
reference where the same level is unity at both ends, the ratio of the output energies is the
square of the interpolated level:

```
levels morph: mod=1.0000/0.5625/0.3600/0.2500/0.0625/- ((1-p)^2)
              echo=-/0.0625/0.1600/0.2500/0.5625/1.0000 (p^2) zero_at_full=0.000000/0.000000
```

Mod FX sweeps `1 - p` and echo FX sweeps `p`, because the echo sweep puts A at 0 and B at 1
instead of the other way round. The `-` is the stop where the crossfade has already removed
the swept path, so there is no reference energy to divide by: it is printed rather than
silently dropped, and not asserted. The first version of the sweep asserted `1 - p` and `p`
themselves and failed on every stop - energy is the square of the amplitude, so the
expectation belonged to the check's arithmetic, not to the wiring.

**The off-grid stop.** 0.4 is deliberately not on the quarter grid. A law can pass through 0,
0.25, 0.5, 0.75 and 1 and still bend between them: any curve of the form
`p(p-0.25)(p-0.5)(p-0.75)(p-1)` vanishes at all five. Adding twenty times that term to ids
13/14 leaves every grid stop exact and moves only 0.4 - 0.3477 against 0.3600 for Mod FX,
0.1478 against 0.1600 for echo FX - with `levels=FAILED`, exit 1. Reverted.

**Reaching zero.** The sweep cannot see a zero level with its path audible: a level reaches 0
at the morph end where that path's crossfade weight is 0, and the fixed-end silences have both
ends at 0, so nothing exercised a level that arrives at zero by interpolation. Swapping the
ends moves the zero to the near end - A at 0, B at 1, position 0 leaves path A at full weight
with the level at 0 - so the output has to be silent. That is `zero_at_full`, measured for both
levels. Forcing a 0.05 floor on the interpolated level breaks it (0.147057 and 0.130194) along
with the other zero assertions, `levels=FAILED`, exit 1. Reverted.

**What the fixed-end cases cannot see.** Unity, both silences and `other_end` all keep A and B
equal, so they pass under any interpolation that respects those two endpoints - including one
that always returns A: every figure on the `levels:` line stays correct and only the sweep
fails. They are gain and orthogonality checks; the sweep and `zero_at_full` are the
interpolation checks, and between them they pin the law at six stops and at both ends of the
level's travel, not everywhere.

**It bites:** publishing A's value for ids 13 and 14 instead of interpolating them makes every
measured Mod FX ratio 1.0000 and every measured echo ratio 0.0000, with the `levels:` figures
unchanged, `levels=FAILED`, exit 1. Reverted.

**It bites:** dropping `outA * modLevel` back to `outA` turns `mod_zero` into 58.824139 and
prints `levels=FAILED`, exit 1. Reverted.

## Second LFO (ids 16, 17)

`lfo2Frequency` and `lfo2Depth` drive a second oscillator that moves the echo path's delay -
path B - the way the first LFO moves path A. It has its own phase, its own rate parameter and
its own modulation buffer; neither oscillator reads the other's.

`lfo2Depth` defaults to 0 and the sample loop adds `modBuffer2[i] * depth2` with no branch.
Multiplying by zero and adding the result is exact, so a render that never asks for the second
LFO is bit-identical to the one this engine produced before it existed. That is asserted on
samples, not energies: the test tone is periodic, so a delay that merely shifts it keeps its
energy, and an energy comparison would see nothing.

The host check renders at the B end of the morph, with both ends of every parameter equal:

```
lfo2: depth0=0.000000 mod_b=2.384414 path_a=0.000000 period=0.000000 half=2.045418
```

- **depth 0:** two consecutive twelve-block windows are the same samples - `depth0=0.000000`.
- **depth 50 ms at 2 Hz:** the window after the change differs from the window before it by
  238% of its energy, which is a delay that has moved.
- **the same depth with the morph at A:** the output is unchanged sample for sample
  (`path_a=0.000000`), because path B carries no weight there.

**It bites:** moving the second LFO's term from `delayB` to `delayA` gives `mod_b=0.000000`
and `path_a=1.371578`, `lfo2=FAILED`, exit 1. Reverted.

**Rate.** Two settled renders at different rates differ by phase whether the rate is wired or
not, so that shape proves nothing. This case measures the period instead: with one path heard,
no feedback and a periodic input, the output depends only on path B's delay, so it repeats at
the LFO's own period. It compares one contiguous stream with itself at the lag the rate
predicts and at half of it - `period` and `half` above. `period=0.000000` means the signal
repeats exactly there; `half=2.045418` that half a period later it does not, so the repetition
is the modulation's and not the input's.

The rate has to be chosen against the *input's* period, not the tone's nominal 1 kHz: the test
signal is one 512-sample block repeated, so 3.125 Hz (15360 samples, exactly 30 blocks) is the
one that lines up. The first attempt used 5 Hz, whose period is 9600 samples = 18.75 blocks,
and read 2.32 - the output was not periodic at the predicted lag for a reason that had nothing
to do with the LFO.

**It bites:** leaving the oscillator at its prepared 0.5 Hz instead of applying
`lfo2Frequency` gives `period=2.026960`, `lfo2=FAILED`, exit 1, with every other figure in the
line unchanged. Reverted.

## Envelope destination (ids 15, 18, 19)

`envelope` is the Vortex's dynamic sensitivity: an envelope follower on the left input plus a
parameter for how much that follower may do. The follower has fixed times here - 10 ms up,
150 ms down - because the times are not specified anywhere (source matrix, item 8). The
parameter defaults to 0, which is the original's "off".

The parameter it moves is now program data instead of a hard-wired filter:

- `EnvelopeDestination` (18) selects one of `None`, `LfoDepth`, `Lfo2Depth`, `FeedbackA`,
  `FeedbackB`, `CrossFeedback`, `FilterCutoff`, `EchoFxLevel`, `ModFxLevel`.
- `EnvelopeAmount` (19) is signed, so "decreasing glide depth" is representable.

The destination is a `Stepped` parameter: a morph takes the nearer endpoint rather than
averaging two behaviours into one that does not exist. The law is

```
offset  = envelope * follower * amount * span(destination)
target  = clamp(the destination parameter's own target + offset, its range)
```

and it is applied **to the destination's target, once per chunk**, not to the per-sample
values: `applyEnvelopeTarget()` runs after the targets are synced and points that one
parameter's ramp at the offset value, so the audio loop is exactly the code the engine had
before the parameter existed and an unselected destination costs nothing per sample. Clamping
there is also what keeps the ramps inside the parameter's range, which is why the feedback
sum below still starts from a legal gain.

Programs now carry the assignment: `EnvelopeDestination` and `EnvelopeAmount` are program
parameters (ids 18, 19), so each pair row in the adapter's list names what its side points the
envelope at, and `Phase-3-Envelope-Target.md` section 5 records the seven sides that have
evidence and the one that still measures as inert.

The spans are 4 octaves for the cutoff (a positive amount closes it, the direction the
placeholder used), 1.8 of gain for the three feedback destinations - the parameter's own
range is ±0.9 and `limitCrossGain()` bounds the cross gain but cannot rescue a self gain, so
the clamp is what makes a feedback target safe - 2000 ms for either depth, and 1.0 for
either path's level. At amount 0, or with no destination, the follower is multiplied by nothing
and the sound figures still match the Phase 2 recording to the last digit.

The host check compares samples, not energies, because a filter move is not a level change an
energy comparison would catch:

```
envelope: none=0.000000 amount0=0.000000 cutoff=0.233668 depth_a=4.036726/still depth_b=0.000000
```

- **Armed but aimless changes nothing:** full sensitivity and full amount with destination
  `None` are the same samples as sensitivity 0. This is the case that proves the old
  hard-wired cutoff binding is gone; before the destination existed that render moved.
- **Amount 0 changes nothing:** the cutoff destination selected, sensitivity 1, amount 0.
  Without this line an implementation that ignores `EnvelopeAmount` passes every other case.
- **The cutoff destination moves the signal:** 23% of the window's own energy, the follower
  closing the filter on the test tone.
- **The destination decides which path:** aimed at `LfoDepth` (path A's modulation depth), the
  A end's consecutive windows move (`/still` is the same measurement with the envelope at 0,
  which has to be still for the comparison to mean anything) and the B end's do not.

**Why depth is measured as movement.** A depth is a delay change, and this test signal is a
1 kHz tone at 48 kHz: one millisecond is exactly one cycle, so *any* whole-millisecond delay
leaves the waveform identical. An earlier version of this case compared the depth render
against another patch's window and printed `depth_a=2.33` while measuring nothing - the two
windows came from different morph positions, which was the whole difference. Consecutive
windows of the same render cannot be fooled that way: a non-zero depth makes the LFO move the
delay, and a zero depth leaves the input's 48-sample period repeating exactly.

**It bites, three ways.** Ignoring the destination - always moving the cutoff - gives
`none=0.233668`, `depth_a=0.000000/still` and fails the core plumbing check as well. Swapping
the two depths - `LfoDepth` driving B's oscillator and `Lfo2Depth` driving A's - gives
`depth_a=0.000000/still depth_b=1.439328`: each end fails its own claim. Both reverted.

**The engine half has its own check.** `tests/delay/ParameterTest` points the engine at
`LfoDepth` with a tone and asks the smoothed depth: it reaches 903.562 ms, path B's depth
stays 0, and amount 0 brings it back to 0. That is the plumbing without a host, a window or a
crossfade in the way.

**Not asserted:** that a louder input moves the target further than a quiet one - the case
holds the input level fixed - and the attack and release times. Programs assign destinations
now: seven sides carry one, with the evidence table in `Phase-3-Envelope-Target.md`, and
each of the seven is rendered by the host check.

## What this slice does not do

- **Twenty-five sides leave the envelope neutral.** Seven of the thirty-two sides carry an
  assignment and the rest stay at `None`, amount 0, because the sources name no destination
  for them - silence is not evidence of a setting. The host check renders each of the seven
  and asserts that Sweep A's negative amount, offsetting a depth of 0, stays still.
- **One destination per morph position.** Because the controller publishes one value per
  parameter, a morph between two different destinations steps at the nearer endpoint; a pair
  whose two sides drive different targets (Blean A detune, B ring-modulated feedback) is only
  half representable.
- **The destination is a number underneath and a chooser on the surface.** The parameter is
  still 0..7, so state, program rows and automation are unchanged, but its text is the
  destination's name and the editor shows the eight names in a `ComboBox` bound to it.
- **Not listened to.** Every number here is a rendered window difference, not an ear.

## Host reset

`PluginProcessor` now overrides `AudioProcessor::reset()` and calls `m_engine.reset()`,
which clears both delay lines, the LFO, the filter and the modulation buffer, and snaps the
smoothed parameters so the next block does not glide from the old state. Parameter values
are not state and are untouched: a reset is about what the DSP has heard, not what the
patch says.

The host check exercises it where the silence flush used to be: the mix renders have filled
the delay lines with the tone, so ten blocks of silence come back as tail, then
`plugin->reset()`, then the same silence must be silent, and the delay setting must be
unchanged.

```
reset: tail_before=38.974812 tail_after=0.000000 delay_setting_kept=yes
```

That replaces the sixty-block flush, and it is what a transport locate gets in a host.

**What it does not prove, and why it matters.** Making the override a no-op still passes
this case. JUCE's VST3 host wrapper implements `AudioProcessor::reset()` as
`setActive(false); setActive(true);` (`juce_VST3PluginFormat.cpp`), which re-runs the
plugin's prepare and clears its buffers - so through a VST3 host the state is cleared by
the wrapper's reactivation, not by our override. The host case therefore pins the
host-visible behaviour, which is the thing a DAW relies on, but it cannot isolate the
override.

The override's substance is pinned in the core suite instead:

```
[PASS] reset: clears the delay tail (51.2133 -> 0) and keeps the parameter values
```

A tone fills a 100 ms line, silence plays through it (tail energy 51.2), `reset()` runs,
the same silence is silent (0), and the delay value is still 100 ms. Skipping the delay
resets inside `CoreEngine::reset()` leaves 50.79 and fails the check with exit 1.

The override is still worth having: a standalone or in-process host can call reset without
doing a setActive cycle, and relying on a re-prepare - which reallocates the engine - is a
side effect no host promises.

## Echo divisions and the host tempo (ids 0, 1)

D7's law is now in the adapter: a program may carry four divisions - A's two lines, then B's -
and a load resolves them against the host's tempo. The tap is a quarter note, so

    delayMs = (60000 / bpm) / division

clamped to the delay parameter's 0-2000 ms. At the manual's default 65 bpm that is 923.08 ms for
division 1, the documented maximum; at 120 bpm the same division is 500 ms.

**Where the tempo comes from.** `processBlock()` reads `AudioPlayHead::getPosition()->getBpm()`
into an atomic and does nothing else with it. A changed tempo triggers an `AsyncUpdater`, and
the resolve runs on the message thread, because writing a delay parameter needs
`setValueNotifyingHost()`, which is not an audio-thread call. The playhead is only valid
inside a block, which is why the value is captured there and acted on elsewhere. No playhead,
or no BPM, leaves the manual's 65 bpm in place.

**What a program carries.** `Program` gained four integers. 0 means the line keeps the
milliseconds the row stores - the free mode D7 leaves open - so a program without a division is
untouched by a tempo change. Pair 1 carries 8 and 4 on both sides as working values, not a
reading: the sheet's ECHO columns are unread and a seed is not program data.

**A line the user moves is the user's.** D7 used to state the cost plainly: a hand edit of a
delay was overwritten by the next tempo change, because the row's division was the source of
truth. A tempo change now writes only a line that still holds what the last resolve put there.
The check is the value itself, not a flag: the parameter converts through its normalised range,
so the resolved value comes back within a hair of the law's answer, and anything further off was
written by a hand or by host automation. Such a line is left alone - on this tempo change and on
every later one, because the answer it is compared with is recomputed at the tempo the last
resolve used - until the row is loaded again, which writes every line it divides and is the
load's authority. A register-paired end and an imported pair are still skipped whole; a row
without a division still never writes anything. The rule keeps no list of free lines; what it
needs is the tempo the values were resolved at, so that a project opened at another tempo does
not read every line as the user's. That one number travels in the state as `resolvedBpm` on the
root, and a state written before it existed reads as 0: the first tempo change then re-resolves
every divided line, which is what that build did on every change anyway.

**What is verified.** `MorphFXProgramCheck` sets the tempo directly with `setHostTempo()`, and
drives the playhead path for one block with a `FixedPlayHead`:

```
[PASS] a program's divisions resolve against the tempo in force at load
[PASS] a tempo change re-resolves them
[PASS] a program without divisions keeps its milliseconds
[PASS] no division is -1, and the resolver clamps to the delay range
[PASS] a playhead's tempo reaches the resolve through the message thread
[PASS] a tempo change leaves a register-paired end alone
[PASS] a hand-set delay is not overwritten by a tempo change
[PASS] the hand-set delay stays put across a second tempo change
[PASS] loading the row again re-adopts its division
[PASS] a hand-set delay survives a project reload and the tempo change after it
[PASS] a state without resolvedBpm re-resolves its lines on the next tempo change
```

The first loads Pair 1 at 120 bpm and reads 62.50 and 125.00 ms on both sides; the second moves
the tempo to 65 bpm and reads 115.38 and 230.77; the third moves Slapback to 90 bpm and finds
its 120 and 240 ms untouched; the fourth pins division 0 as -1 and a 20 bpm tap (3000 ms)
clamped to 2000. The fifth gives the processor a playhead reporting 120 bpm, runs one prepared
block and pumps the message loop, then reads 62.50 - the whole hop, capture in the block and
the parameter write outside it, not only the resolver. The sixth pairs slot 1 into A while
Pair 1 is current, moves the tempo from 120 to 65 and finds A's 0/0 untouched while B
re-resolves to 115.38/230.77, which is what makes the skip per end rather than per change. The
last three set A's first line to 300 ms by hand while Pair 1 is current, move the tempo to 120
and find A at 300 and the other three lines at 62.50/125.00, move it again to 90 and find A
still at 300 with A's second line at 166.67, then load Pair 1 again and find A back at the
row's 83.33. The last saves that project to a fresh instance and moves it to 120 bpm: A's
first line is still 300 and its second is 125, which fails if `resolvedBpm` is not carried
(the reload would compare the saved values against this instance's 65 bpm default and call
them all the user's). The last removes the attribute from a state this build wrote and loads
it into a fresh instance: with no baseline the next tempo change resolves every divided line
instead of leaving the project stale, so a state written before the attribute existed still
follows the host. `registers=ok`, `progbox=ok` and every host line are unchanged, and the
check count went from 41 to 46.

**What this slice does not do.**

- **Echo readings reach the bank through a tempo, and the slots have a rule.** A slot's ECHO 1/2
  cell is a division resolved at fill time against the tempo in force: 1A's 32 is 28.85 ms at
  65 bpm and 15.63 ms at 120. A tempo change re-derives every slot the project has not stored
  into, but a playing end's parameters are left alone - a register-paired end is not rewritten -
  so the new value is heard on the next selection. A stored slot keeps the milliseconds it was
  stored with, whatever the tempo does. The echo transfer reads the dump only: a seed's echo
  value is a speculative division and does not reach a slot.
- **A tempo change follows the program only on an end that is not paired to a register, and
  only on a line that still holds the last resolve.** A register is a stored effect in
  milliseconds, so the paired end is left exactly as the user selected it while the other end
  re-resolves; a line a hand or a host moved is likewise left alone. A program load is
  unaffected: it clears the pairing and writes every line it divides.
- **The tap is a control now (Phase 2.2).** It was the host's quarter note with 65 bpm as the
  fallback; it is `ParameterId::TapTempoBpm` (35), which the `Tap` button writes through this
  same resolve and a host can write directly, and the host's next tempo change takes it back.
- **Nothing is listened to.** These are parameter reads, not renders.

## Morph timing (ids 10, 11)

D6 turns the original's two morph rates into one duration and one curve, and a program load is
what writes them. The law, from `Phase-3-Control-Mapping.md`:

    t(r)       = 10^(1 - 3*(r - 1)/63) seconds   // 1 -> 10 s, 22 -> 1 s, 43 -> 0.1 s, 64 -> 0.01 s
    durationMs = 1000 * (t(rA) + t(rB))
    tau        = t(rA) / (t(rA) + t(rB))
    curve      = tau < 0.5 ? 0.5 + (ln(0.5)/ln(1 - tau) - 1)/6
                           : 0.5 - (ln(0.5)/ln(tau) - 1)/6

The curve is clamped to 0-1, which is what happens beyond tau 0.159-0.841, where the control's
4-to-1/4 span runs out. The duration is not clamped and does not need to be: two ramps sum to at
least 20 ms and at most 20 s, inside the parameter's own 1-30000 ms.
`PluginProcessor::morphTiming()` is the one place the law lives; a load calls it once and writes
the two parameters.

**What a row carries.** `Program` gained the pair's two rates, A's then B's: the panel's
MORPH A/B values, 0 meaning the row sets no timing. A slot also carries its own effect's rate
now (`Register`'s eighteenth value, filled from the sheet cell or the seed), so selecting both
ends derives the same duration and curve from the two slots' rates; the timing stays the pair's
and one selection alone leaves it alone. Pair 1 carries 22 and 32 as working values, not a
reading - the sheet's MORPH A/B column is unread - so a load writes 1334.0485 ms and the curve
0.265844. `morphRates()` inverts the law for a store: it recovers both rates from the timing
only when a pair of panel steps reproduces that timing, and reports 0 otherwise.

**Precedence (D11).** Duration and curve are inputs to the controller, not values it publishes,
so the load's write is the last writer and automation afterwards wins, until the next load of
any row - including the same row again. A row without rates writes neither, which is the free
case and leaves a host's or a user's values in place. A state recall re-derives nothing: the
saved parameters are the patch, and the program index is a record.

**What is verified.** `MorphFXProgramCheck` pins the law at the panel's decades (1/1 -> 20 s,
22/22 -> 2 s, 43/43 -> 200 ms, 64/64 -> 20 ms), at an asymmetry inside the span (32/22 ->
1334.0485 ms and curve 0.734156, its mirror 0.265844) and at both clamps (1/64 -> 0, 64/1 -> 1),
then the load itself: Pair 1 writes 1334.0485 ms and 0.265844, an automated 750 ms survives a
load of a row without rates, and re-selecting Pair 1 writes its timing again. The curve's
expected values are written to more digits than four decimals because a rounded 0.7342 sits
4.4e-5 from the law's answer - most of a 1e-4 tolerance - so a differing last digit in `pow`
or `log` could flip the comparison; those checks now state a 1e-6 tolerance, far below the
0.16-0.84 span the two curves have to tell apart. `progbox=ok`, `registers=ok` and every host
line are unchanged.

**What this slice does not do.**

- **The pair table's rates are placeholders.** Only Pair 1 carries them; the other rows set no
  timing and leave the control where it is.
- **The mirrored morph and the reverse direction** (D6's two deviations) are unchanged: the
  reverse direction reuses the same curve, and a rate pair beyond about 5:1 clamps.
- **Nothing is listened to.** Whether a derived timing matches the original is a judgement about
  sound, not arithmetic.
