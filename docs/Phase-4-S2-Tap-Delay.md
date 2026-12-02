# Phase 4, slice S2: the tap structure

The second Modern module. `Phase-4-Preflight.md` §4 names it: "a third delay structure with a
tap" (tasks 1 and 6), gated by D2's memory ceiling and requiring a `ModuleType` and its own
budget line. This records what was built, the budget line that gate asks for, the measurements,
and what the slice deliberately leaves open.

## 1. What ships

A third delay line, separate from paths A and B: its own feedback, two read heads on that one
line, and one output level. The line is capped at **500 ms** rather than the main paths'
2000 ms, which is what fits it under D2 (see §6).

- **`ModuleType::TapDelay`** (5 of 6). It stands alone: `validateTopology()` accepts a graph of
  it alone, because it needs neither main delay and no cross-feed.
- **Four appended ids**, 22-25, in the Modern list rather than the Classic one
  (`PluginProcessor::kModernParameters`, as S1 established), so the Classic panel, program rows,
  register bank and preset shape are untouched except that the preset document gains the ids
  (§5).
- **Neutral by default.** `TapLevel` is 0 and gates the structure: at 0 no head is read and
  nothing is added to the output, so a patch that never touches the structure renders exactly as
  it did before it existed. `MorphFXHostCheck`'s recorded output energy, captured before S1,
  still matches.
- **Where it joins the chain.** The structure is wet signal: its output is added after the A/B
  morph crossfade, before the shared filter and the dry/wet mix. So Mix at 0 is the dry input
  untouched, tap included, and a patch's filter shapes the tap like the rest of the wet path.
- **Editor.** The Modern strip is now two rows - A's six controls, then B's - because six
  rotaries do not fit one row at this width. The heading names both Modern surfaces.

## 2. The parameters

| Id | Name | Unit | Range | Default | Interpolation |
|----|------|------|-------|---------|---------------|
| 22 | `tapDelay` | ms | 1-500 | 250 | linear |
| 23 | `tapOffset` | ms | 1-500 | 80 | linear |
| 24 | `tapFeedback` | | -0.9-0.9 | 0 | linear |
| 25 | `tapLevel` | | 0-1 | 0 | linear |

The tap head reads at `min(tapOffset, tapDelay)`, so it always sits at or before the main head
and the two reads cannot cross; an offset beyond the delay makes the heads coincide rather than
reading into the future.

## 3. The DSP

```
main = line.read(tapDelay)
head = line.read(min(tapOffset, tapDelay))
output += tapLevel * 0.5 * (main + head)      // wet, after the morph crossfade
line.push(dry + tapFeedback * main)
```

- **One level for two heads.** The 0.5 keeps a level of 1 at unity when both heads land
  together; the two arrivals are equal in amplitude otherwise, which is what the first test
  pins.
- **Its own feedback loop.** `tapFeedback` is a per-gain magnitude below 1 and the structure is
  not cross-coupled, so it needs no `limitCrossGain()` treatment; the parameter's own range
  clamps it at 0.9.
- **Gated, not attenuated.** At level 0 the engine skips both reads and the output add and
  pushes the dry input into the line instead. That is why the default costs almost nothing and
  why switching the structure on starts from recent audio rather than a tail a patch left
  behind seconds ago.
- **No new buffer** beyond the line itself: the two heads are reads, not copies.

## 4. Measurements

`DelayTest` (76 checks, all passing) adds eight cases in `TapDelayTest.cpp`:

- **Silent at level 0.** The module's standalone validation, and a render at the defaults
  against the same engine with the delay at its top, the heads crossed and the feedback at its
  ceiling: bit-identical (max difference exactly 0), so nothing the structure's other controls
  do can be heard while the level is 0. (The ids' metadata and ranges are pinned once, in
  `ParameterTest`, rather than twice.)
- **Two heads.** A 200 ms line with the tap at 50 ms, level 1, no feedback: arrivals at 50 ms
  and 200 ms with equal energy (0.244701 / 0.244701), nothing before the first and nothing
  between them.
- **Feedback repeats the main head.** 100 ms line, feedback 0.5: repeat energies 0.244701 ->
  0.0611752 -> 0.0152938, a factor of 4 per repeat (a half in amplitude), and the tap head
  repeats 20 ms behind each main arrival.
- **One level for both heads, and a head is half a path.** Level 0.5 against level 1: energy
  0.489402 -> 0.12235, a quarter, so halving the level halves amplitude and not only the
  dry/wet balance. The same case measures the gain absolutely, against a path's echo of the
  same impulse at the same delay (0.978804): each head at level 1 is 0.244701, a quarter of it,
  which is the `0.5` in `output += tapLevel * 0.5f * (main + head)` and what makes two
  coincident heads unity. Replacing `0.5` with `1.0` was measured to leave every ratio-based
  tap check passing and fail exactly these two.
- **The tap clamps to the main head.** At level 1 with the offset past the delay (300 ms
  against 100 ms) the two reads coincide: the arrival's energy is four times a single head's
  (0.244701 -> 0.978804, a doubled amplitude) and there is nothing at 300 ms. Removing the
  `std::min` guard fails both assertions - the energy stays at one head's and the offset gains
  an arrival.
- **The shared filter shapes the tap.** The same render at 20 kHz and at 200 Hz: the tap
  head's energy falls from 0.244701 to 0.0025869 (about 1%), so an add placed after the
  filter - which would render both cutoffs identically - fails.
- **The tap is not scaled by a path's level or the morph.** Muting path A at morph 0, and
  path B at morph 1, leaves the tap head at exactly the same energy as the normal render
  (0.244701 in all three), which fails for a tap added to each path before the crossfade.
- **Wet signal.** Mix 0 leaves the dry input bit-identical, tap included.

`MorphFXProgramCheck` (54 PASS) gains two: the A end's tap level reaches the engine at morph 0
and the B end's is what the morph selects at 1, through the same fold every Modern id takes.

`MorphFXPresetCheck` (37 PASS) covers the document side: the four keys per end in the export,
a round trip through them, a version-2 document loading its damping with the tap at silence, a
version-3 document missing a tap key refused by key, and the existing v1 translation and
range refusals.

## 5. Checks run

- **`build/all_build.bat`** - exit 0.
- **`DelayTest`** - 76 PASS, exit 0.
- **`MorphFXRegisterCheck`** - exit 0, `registers=ok`.
- **`MorphFXProgramCheck`** - exit 0, `progbox=ok`, 54 PASS.
- **`MorphFXPresetCheck`** - exit 0, `preset=ok`, 37 PASS.
- **`MorphFXHostCheck`** - exit 0, `parameters: 51 (expected 51)`, `state: 2505 bytes`, all 20
  `RESULT` fields ok, `sound=ok`.
- **`MorphFXBenchmark` (Release)** - exit 0; cost recorded in §6.

The host list grew by eight (four ids, two ends) and the state by 317 bytes. `sound=ok` is the
host check's recorded output energy, measured before S1 existed: the default render has not
moved through either Modern slice.

## 6. What it costs

### 6.1 Memory (the D2 budget line)

The line allocates `ceil(sampleRate * 0.5) + 4` frames per channel, interleaved, 4 bytes a
float:

| Format (stereo) | Frames per line | Bytes per line | One engine | Dual-graph pool |
|-----------------|-----------------|----------------|------------|-----------------|
| 48 kHz | 24,004 | 192,032 (0.18 MiB) | 1,728,096 (1.65 MiB) | 3,456,192 (3.30 MiB) |
| 96 kHz | 48,004 | 384,032 (0.37 MiB) | 3,456,096 (3.30 MiB) | 6,912,192 (6.59 MiB) |
| 192 kHz | 96,004 | 768,032 (0.73 MiB) | 6,912,096 (6.59 MiB) | 13,824,192 (13.19 MiB) |

Against D2's ceilings: one engine at 192 kHz stays under 8 MiB (6.59), and a dual-graph
transition under 16 MiB (13.19). The preflight left ~2 MiB for Phase 4 after the two 2000 ms
lines; this spends 0.73 of it, leaving ~1.4. A full-length line - 2000 ms at 192 kHz stereo is
3,072,032 bytes, 2.93 MiB - would have crossed the ceiling on its own, which is why the cap is
500 ms.

### 6.2 CPU when engaged

Release (`/O2`), stereo 48 kHz, 512-frame blocks, the same engine configuration twice, differing
only in `tapLevel` (0 vs 1), 31 paired passes inside one process:

| Session | Level 0 | Level 1 | Paired difference, median | Level 1 slower in |
|---------|---------|---------|---------------------------|-------------------|
| 1 | 334.12 | 533.85 | +196.50 ns/frame (+58.8%) | 30 of 31 |
| 2 | 293.34 | 460.31 | +155.87 ns/frame (+53.1%) | 29 of 31 |
| 3 | 270.57 | 430.10 | +155.10 ns/frame (+57.3%) | 28 of 31 |

Unlike S1's damping, this is well above the host's noise: **engaging the structure costs about
half a graph again** (+155 to +197 ns/frame, roughly +55%), because the two heads are
interpolated reads from a buffer that the cache does not hold - up to 500 ms back. At these
rates that is about 40-58x realtime against 62-73x idle on this host, so a patch that uses the
tap still has a wide margin.

### 6.3 CPU at the default

The idle path adds one push per frame (the line has to keep receiving the dry input) and no
reads. Measured against the S1 build (`bcf2251`) in a worktree, 21 alternating pairs each way at
48 kHz stereo: with S1 first, S2 measured 35.76 ns/frame *faster* (17 of 21); with S2 first, S2
measured 87.49 ns/frame *slower* (20 of 21). The difference is order, not the change: the first
process in a pair pays a warm-up penalty that swamps a push per frame. **The idle cost is not
resolvable on this host**, which is the same conclusion S1 reached; the audio side is exact
independently of timing, and §5's `sound=ok` is the evidence.

### 6.4 Reproducing

```bat
rem the pre-S2 reference, once
rem git worktree add build\s2-baseline bcf2251
rem then build both Release benchmarks (cmake -S ... -B ... -G Ninja -DCMAKE_BUILD_TYPE=Release)

rem 21 alternating pairs, one binary then the other, then the reverse order
rem MorphFXBenchmark --engine 48000 2 20000 0

rem and the in-process paired comparison, which the suite prints as "tap structure"
build\release\src\Tests\Benchmark\MorphFXBenchmark.exe
```

The probe's fifth argument is `tapLevel`; the pre-S2 binary ignores it, so both sides measure
with the same command.

## 7. What the checks do not prove

- **Nothing here listens.** Every claim is a parameter, an energy or a timing.
- **The tap is not damped and not morphed.** There is no tone control on the third line (S1's
  damping covers A and B only), and a Modern value is held the same at both morph ends rather
  than interpolated. Both are open in the preflight's §6.
- **The clamp is pinned at one pair.** The offset-beyond-delay case uses 300 ms against
  100 ms; equality (offset == delay) is covered by the same clamp but not separately asserted.
- **The level's gate is not distinguishable from a multiply.** The silence case compares two
  renders that are both at level 0, so an implementation that always reads the heads and adds
  `0 * signal` passes it exactly as the gate does. What separates the two is cost, not output:
  only the benchmark's level-0 figures differ, and no test asserts the dry push that keeps the
  line warm. A regression to "always read, multiply by level" would be measured, not caught.
- **The filter case pins attenuation, not a response.** One cutoff (200 Hz) against 20 kHz
  shows the tap passes through the filter - 0.0106 of the open energy. It reads total energy at
  one arrival, so it cannot tell filtering from a cutoff-dependent gain, and it would pass if
  the structure filtered its output through a private copy of the same biquad rather than the
  shared one; nothing compares the tap's filtering against a path's sample for sample.
- **The crossfade case pins the add's position at two endpoints, to 2%.** Muting either path at
  its own end leaves the tap untouched. A placement that scaled the tap by a crossfade gain
  elsewhere (a partial morph, a level between 0 and 1) is not swept, and a scale error under
  2% passes at both ends.
- **The gain is pinned as a net value, at one setting.** The path reference and both heads use
  level 1, one head at a time, with the tap's feedback at 0; an error under 2% passes, and no
  check compares the feedback path's gain against a path's. What it does pin absolutely is the
  number that a ratio cannot: removing the `0.5` doubles every arrival and fails it.
- **The tap head does not recirculate separately.** `tapFeedback` feeds the line from the main
  head only; a design where each head had its own feedback path would fail the "repeat energy
  falls by four" check, but no check names that choice.
- **The cost figure is one host, engaged only.** It is a paired median from three sessions on
  this machine; it is not a cross-platform claim, and it says nothing about 96 or 192 kHz.

## 8. Not in this slice

- **Damping the tap** (S1's control is per main path) and **morphing a Modern value** - both
  named in the preflight's open items.
- **Spatial and stereo use of the tap** (task 6 beyond the structure itself). The slice adds
  the structure; panning, width and cross-path spatial controls are a later slice and a
  separate design record.
- **The preset `mode` field and Modern preset examples** (S10). The schema moved to version 3
  here because the values have to travel, exactly as S1 moved it to 2; S10 keeps the rest of
  its schema work.
- **Prepare-time resource validation** (S7). The memory figures above are recorded so that a
  later `prepare()` refusal can be written against them, but nothing refuses yet.
