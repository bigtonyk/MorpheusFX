# Phase 4 S11 - Stress and performance at the ceiling

Task 11 asks for stress and performance tests at maximum graph complexity, and the preflight's
acceptance line is that the maximum supported graph stays inside the documented CPU and memory
budgets. S7 measured the memory ceiling and made `prepare()` enforce it; S8 built a generator
that draws valid patches. This slice uses both: one documented patch at the largest format for
the stress cases, and the generator's draws as the combination a hand-written patch cannot
cover.

## 1. The decision (D11)

**The ceiling is a patch, not a topology.** The engine's structure is fixed (D1): every module
is prepared and processed whether or not a topology names it, so no graph shape costs more than
another - what moves the cost is the format and how far the controls are pushed. The most
expensive supported case is therefore 192 kHz stereo, the largest format one engine takes (S7),
with one documented ceiling patch applied: every level, depth, rate and gain at the top of its
range, the three cutoffs at the bottom where each filter does its work instead of bypassing it,
and all 24 matrix cells at +100. S8's generator supplies the second input, because a draw finds
combinations of delay times, feedbacks and modulations that a person writing a test would not.

**Timing is measured, not asserted.** This host's per-pass spread is tens of percent - S5b and
S9 both had to interleave repeats before comparing two cases - so a wall-clock threshold in a
test would be a flaky assertion, not a bound. The checks pin what is structural: the memory
ceilings, finiteness, no growth once the excitation stops, and zero allocations. The benchmark
tool measures the cost at the same patch, and the figures are recorded in section 5. The 8 MiB
and 16 MiB ceilings stay the only hard numbers a build can fail.

**Nothing is refused for being expensive.** A patch at the ceiling is a supported patch: the
engine plays it, and the budgets are memory ceilings that `prepare()` enforces (S7), not load
shedding. A CPU refusal would need a cost model the engine does not have, and the measured
headroom in section 5 is the figure such a model would start from.

## 2. The ceiling patch

Every parameter except the morph controller's own is set from its `ParameterInfo`, so the patch
cannot drift from the table the way a second copy of the values would:

| Parameters | Value | Why that end |
|------------|-------|--------------|
| Levels, depths, rates, feedbacks, decay, semitones, width, mix | the range's top | every module is asked to contribute at full strength |
| `FeedbackToneA/B`, `ReverbDampingHz`, `FilterCutoffHz` | the range's bottom (200 Hz, 200 Hz, 200 Hz, 20 Hz) | a cutoff at its top is each filter's bypass, which is the cheap case |
| `FilterResonance` | top (20) | the most feedback inside the shared filter |
| `EnvelopeDestination`, `FilterType` | top (ModFxLevel, band-pass) | the stepped choices that route the most work |
| Matrix, all 3 sources x 8 destinations | +100 | every modulation path at full span |
| `MorphPosition` | 0.5 | both paths equally audible; the controller's own ids are otherwise left at their defaults |

The patch is not the loudest sound the engine can make by accident: every gain is a documented
range endpoint, and the loop-limit and feedback rules that have applied since Phase 3 are what
keep it finite.

## 3. What the checks do

A new `src/Tests/DelayTests/StressTest.cpp`, four checks, each one a property the budget claims:

- **The ceiling fits both budgets.** At 192 kHz stereo with the patch applied, an engine reports
  its module total under `kEngineBudgetBytes`, and two engines are under
  `kTransitionBudgetBytes`; the graph pool accepts the format and hands out a slot that reports
  the same total. This is S7's arithmetic re-stated at the patch that spends it.
- **The ceiling does not grow.** The patch is driven with a single impulse for 1.5 s and the
  peak of the last half-second is compared with the first: a stable loop decays, so a later
  window that is larger is a runaway. Every sample must be finite.
- **A drawn patch stays inside the same ceilings.** 32 seeds from `Randomizer` each apply their
  end to the prepared ceiling-format engine and render four blocks of noise: every sample
  finite, and the whole loop allocation-free. The topology is not varied because the engine's
  structure is fixed; what the draw contributes is the values.
- **A dual-graph transition at the ceiling makes no allocation.** A crossfade holding two
  192 kHz engines at the patch renders 64 blocks of a move: finite output, zero allocations, and
  the pair's planned bytes inside the transition ceiling.

The benchmark tool gains one case, the same patch at 192 kHz stereo beside the same format with
the default configuration, so the cost of the ceiling is one printed row and its ratio to the
light case in the same run.

## 4. Verification

`DelayTest` reports 134 `[PASS]` lines and `ALL TESTS PASSED` (130 before this slice). The four
new lines, as the run printed them:

- `stress: the ceiling patch at 192 kHz stereo plans 7339264 bytes, 1049344 inside one engine's`
  `ceiling and 2098688 inside the pair's`
- `stress: the ceiling patch's returns peak at 0.0742004 then 0.0586758 (seconds 3 and 5), all`
  `samples finite`
- `stress: 32 drawn patches at the ceiling made 0 allocations and stayed finite (peak 0.454245)`
- `stress: a dual-graph transition at the ceiling made 0 allocations over 64 blocks, with`
  `2098688 bytes left in the pair's ceiling`

The first check also prepares a graph pool at the format and reads the slot's own module total,
so the number a slot will hold is the number the plan predicted. The third check requires a
non-silent peak, which is what stops a finiteness assertion from passing over nothing it never
rendered. The growth check is one second of noise followed by four of silence: the ceiling
patch's delay times are two seconds, so the first return fills the third second and the second
return the fifth, and their peaks fell by 21% across the pass (0.0742 to 0.0587).

Nothing else moved. `MorphFXRegisterCheck` 109, `MorphFXProgramCheck` 73, `MorphFXPresetCheck`
72, and `MorphFXHostCheck` `parameters: 66`, `state: 3095 bytes`, all 22 `RESULT` fields ok: the
slice adds tests and a benchmark case, and no engine, parameter or state.

## 5. The measurement

`MorphFXBenchmark`, this host (4 hardware threads), one run of each build. The ceiling patch is
section 2's; the light case is the benchmark's usual configuration at the same format. Both
figures are medians of nine interleaved passes of 100 blocks, which is the shape this host can
resolve a ratio from:

| Build | Light, 192 kHz stereo | Ceiling, 192 kHz stereo | Ceiling / light |
|-------|-----------------------|-------------------------|-----------------|
| Release | 333.93 ns/frame, 15.60x realtime | 1518.21 ns/frame, 3.43x realtime | 4.55x |
| Debug | 1801.37 ns/frame, 2.89x realtime | 7300.92 ns/frame, 0.71x realtime | 4.05x |

The two builds agree on the shape: the most expensive supported patch costs about four and a
half times the default one at the largest supported format. In Release that is 3.43x real time,
so one core has roughly 70% of its time left; in Debug the same case is below real time, which
is why no timing is asserted anywhere in the checks - a threshold there would pin this machine's
Debug build rather than the engine.

The memory side needed no new measurement: the patch cannot move the module set, and the check
prints S7's 7,339,264 bytes and the same two headrooms.

Caveats, in the preflight's own terms: one host, one run per build, and the Release row is a
Release build of this tree - the core and the benchmark, no adapter and no plugin host - not a
packaging build. The Debug row is not a shipping cost.

## 6. Not in this slice

- **A CPU refusal or a cost model.** Nothing uses a measured cost to refuse a patch; the
  budgets stay memory, and the figures here are the starting point for a model if one is ever
  wanted.
- **A packaged build's figure.** Section 5's Release row is a Release build of this tree - the
  core and the benchmark, no adapter and no plugin host - rather than a packaging build.
- **Another machine.** Every figure is this host at this build, as every earlier phase record's
  numbers are.
- **A graph-shape cost.** With the structure fixed there is no topology whose cost differs;
  when a module can be left out (D1's excluded union graph), the ceiling patch becomes a
  ceiling topology and this slice's shape is what it extends.
