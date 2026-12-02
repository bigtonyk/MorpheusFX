# Phase 4 S11 - Stress and performance at the ceiling

Task 11 asks for stress and performance tests at maximum graph complexity, and the preflight's
acceptance line is that the maximum supported graph stays inside the documented CPU and memory
budgets. S7 measured the memory ceiling and made `prepare()` enforce it; S8 built a generator
that draws valid patches. This slice uses both: one documented patch at the largest format for
the stress cases, and the generator's draws as the combination a hand-written patch cannot cover.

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
- **A dual-graph transition at the ceiling makes no allocation.** A crossfade holding two 192 kHz
  engines at the patch renders 64 blocks of a move: finite output, zero allocations, and the
  pair's planned bytes inside the transition ceiling.

The benchmark tool gains one case, the same patch at 192 kHz stereo beside the same format with
the default configuration, so the cost of the ceiling is one printed row and its ratio to the
light case in the same run.

## 4. Verification

Filled in after the run.

## 5. The measurement

Filled in after the run.

## 6. Not in this slice

- **A CPU refusal or a cost model.** Nothing uses a measured cost to refuse a patch; the
  budgets stay memory, and the figures here are the starting point for a model if one is ever
  wanted.
- **A Release-build figure.** The benchmark runs in this build tree's configuration, and the
  record says which one; a Release comparison is a separate measurement on the same tool.
- **Another machine.** Every figure is this host at this build, as every earlier phase record's
  numbers are.
- **A graph-shape cost.** With the structure fixed there is no topology whose cost differs;
  when a module can be left out (D1's excluded union graph), the ceiling patch becomes a
  ceiling topology and this slice's shape is what it extends.
