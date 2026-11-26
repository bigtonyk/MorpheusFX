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

## Envelope (id 15)

`envelope` is the Vortex's dynamic sensitivity: an envelope follower on the left input plus a
parameter for how much that follower may do. The follower has fixed times here - 10 ms up,
150 ms down - because the original's times are program data that does not exist yet. The
parameter defaults to 0, which is the original's "off".

What it drives is program data too (task 4), so this slice binds it to the one thing the engine
already has that a dynamic sensitivity conventionally moves: the filter cutoff. At sensitivity
`s` and follower value `e` the cutoff becomes `cutoff * 2^(-4*s*e)`, clamped to 20 Hz - 20 kHz.
That is a placeholder, recorded as one, not a claim that the Vortex darkens with loud input.

At 0 the exponent is exactly 0, `exp2(0)` is exactly 1, and the cutoff is the number the engine
computed before the parameter existed - the sound figures still match the Phase 2 recording to
the last digit. The host check renders at the A end of the morph with samples, not energies,
because a filter move is not a level change:

```
envelope: off=0.000000 on=0.233799
```

- **0 changes nothing:** writing 0 produces the same samples as the untouched render, difference
  exactly 0.
- **1 changes the signal:** full sensitivity moves the window by 23% of its own energy, which is
  the follower closing the filter on the test tone.

**It bites, in two directions.** Ignoring sensitivity - using `2^(-1*e*4)` - makes `sound` fail
against the recorded figures and makes the envelope case print `off=0.000000 on=0.000000`: an
effect that is on regardless of the parameter looks the same at 0 and at 1, and only the
recorded baseline sees it. That is worth knowing about the case: `offIsUnchanged` compares two
renders from the same engine, so it cannot detect an always-on effect by itself. Removing the
effect instead (`shapedCutoff = cutoff`) leaves `sound`, `levels` and `lfo2` passing and turns
the case into `on=0.000000`, `env=FAILED`, exit 1. Both mutations reverted.

**Not asserted:** that a louder input moves the filter further than a quiet one - the case
holds the input level fixed - and the attack and release times, which are fixed in code.

## What this slice does not do

- **Every parameter now drives something, but one is only placeheld.** Envelope drives the
  filter cutoff, which is not what the Vortex's ENVELOPE drives per program; that binding is
  task 4. Until then its neutrality claim is "0 is exactly a factor of 1", not "measured
  against the original".
- **Not listened to.** Every number here is a rendered energy, not an ear.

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
