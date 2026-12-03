# Phase 4 S11 - Stress and performance at the ceiling

Task 11 asks for stress and performance tests at maximum graph complexity, and the preflight's
acceptance line is that the maximum supported graph stays inside the documented CPU and memory
budgets. S7 measured the memory ceiling and made `prepare()` enforce it; S8 built a generator
that draws valid patches. This slice uses both: one documented patch at the largest format for
the stress cases, and the generator's draws as the combination a hand-written patch cannot
cover.

## 1. The decision (D11)

**The ceiling is a patch at the largest format; the set is the other axis (S11, amended by
S12a).** When S11 measured, the engine's structure was fixed (D1): every module was prepared
and processed whether or not a topology named it, so no graph shape cost more than another and
what moved the cost was the format and how far the controls were pushed. S12a made the set
consequential, so the figures below are the **full set's** and a graph that omits a module
allocates less. The most expensive case is still 192 kHz stereo, the largest format one engine
takes (S7), with one documented ceiling patch applied: every level, depth, rate and gain at
the top of its range, the three cutoffs at the bottom where each filter does its work instead
of bypassing it, and all 24 matrix cells at +100. S8's generator supplies the second input,
because a draw finds combinations of delay times, feedbacks and modulations that a person
writing a test would not.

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
keep it finite. One of those rules answers the patch rather than obeying it: with both path
feedbacks at 0.9 the cross gain has 0.05 of room left in the loop, so the render uses 0.05 where
the patch asks for 0.9. That is the bounded-feedback rule at the value it exists for, and the
check that reads the patch back states both numbers rather than pretending they match.

## 3. What the checks do

A new `src/Tests/DelayTests/StressTest.cpp`, five checks. The first pins the fixture; the other
four are properties the budget claims:

- **The patch is the ceiling.** The patch is applied to an engine and read back through it:
  all 30 parameters the morph controller does not own sit at the top of their range (the four
  cutoffs at the bottom), all 24 matrix cells read +100, and the position is 0.5. The count is
  pinned, so a new parameter fails this until someone decides what its ceiling end is. This is
  the check
  that stops the other four from passing over a patch that had quietly become the defaults, and
  it is the one that surfaced the limiter's 0.05 in section 2.
- **The ceiling fits both budgets.** At 192 kHz stereo with the patch applied, an engine reports
  its module total under `kEngineBudgetBytes`, and two engines are under
  `kTransitionBudgetBytes`; the graph pool accepts the format and hands out a slot that reports
  the same total. This is S7's arithmetic re-stated at the patch that spends it.
- **The ceiling does not grow.** One second of noise, then four of silence: the patch's delays
  are two seconds, so its first return fills the third second and its second the fifth. The
  return has to exist before its size means anything, so it must peak above 0.01; the second
  return must then be strictly quieter than the first, because the loop has 0.9 of feedback and
  a 200 Hz damper in it - equal peaks would mean the loop had lost its loss. Every sample must
  be finite.
- **A drawn patch renders finite and allocation-free.** 32 seeds from `Randomizer` each apply
  their end to the prepared ceiling-format engine and render four blocks of noise: a non-silent
  peak, every sample finite, and the whole loop allocation-free. The set is held at `full()`
  because these checks are about what a draw of values costs; the set's own effect is pinned in
  `TopologyTest` (S12a).
- **A dual-graph transition at the ceiling makes no allocation.** A crossfade holding two
  192 kHz engines at the patch renders 217 blocks of a move: past the tap's first head at
  500 ms, because before it the pair is correctly silent and a silent pair would satisfy the
  allocation count and finiteness while proving nothing. Non-silent output, zero allocations,
  and the pair's planned bytes inside the transition ceiling.

The benchmark tool measures the patch rather than tabulating it: a paired section at 192 kHz
stereo renders the patch and the default configuration alternately, nine passes each, and prints
both medians and their ratio. The single-pass table keeps its three common rates; a single
192 kHz pass read 0.65x realtime against the paired section's 0.71x, which is this host's spread
rather than a second figure.

## 4. Verification

`DelayTest` reports 135 `[PASS]` lines and `ALL TESTS PASSED` (130 before this slice). The five
new lines, as the run printed them:

- `stress: the ceiling patch drives 30 parameters to their hard end through the engine, all 24`
  `matrix cells at +100`
- `stress: the ceiling patch at 192 kHz stereo plans 7339264 bytes, 1049344 inside one engine's`
  `ceiling and 2098688 inside the pair's`
- `stress: the ceiling patch's returns peak at 0.0742004 then 0.0586758 (seconds 3 and 5), all`
  `samples finite`
- `stress: 32 drawn patches at the ceiling made 0 allocations and stayed finite (peak 0.454245)`
- `stress: a dual-graph transition at the ceiling made 0 allocations over 217 blocks (peak`
  `0.00973184), with 2098688 bytes left in the pair's ceiling`

The budget check also prepares a graph pool at the format and reads the slot's own module total,
so the number a slot will hold is the number the plan predicted. The growth check's returns fell
by 21% across one pass (0.0742 to 0.0587), and its floor is what stops a silent patch from
passing it. The transition check's peak is small because the patch's band-pass sits at 20 Hz;
the floor there is an order of magnitude lower for the same reason, and its job is only to
separate a quiet pair from a silent one.

Nothing else moved. `MorphFXRegisterCheck` 109, `MorphFXProgramCheck` 73, `MorphFXPresetCheck`
72, and `MorphFXHostCheck` `parameters: 66`, `state: 3095 bytes`, all 22 `RESULT` fields ok: the
slice adds tests and a benchmark case, and no engine, parameter or state.

## 5. The measurement

`MorphFXBenchmark`, this host (4 hardware threads), one run of each build plus two re-runs of
the Debug pair while this slice was reviewed. The ceiling patch is section 2's; the light case
is the benchmark's usual configuration at the same format. Both figures are medians of nine
interleaved passes of 100 blocks, which is the shape this host can resolve a ratio from:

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

The re-runs read 3.80x, 3.73x and 3.78x, and across the four runs the ceiling's Debug realtime
factor moved from 0.71x to 0.96x while the ratio stayed between 3.73x and 4.05x. That is about
15% of spread on the realtime figure, which is the reason nothing here is asserted. The Release
row was measured once.

Caveats, in the preflight's own terms: one host, and the Release row is a Release build of this
tree - the core and the benchmark, no adapter and no plugin host - not a packaging build. The
Debug row is not a shipping cost.

## 6. Not in this slice

- **A CPU refusal or a cost model.** Nothing uses a measured cost to refuse a patch; the
  budgets stay memory, and the figures here are the starting point for a model if one is ever
  wanted.
- **Another machine.** Every figure is this host at this build, as every earlier phase record's
  numbers are.
- **A graph-shape cost.** S11 measured a fixed structure, so no topology's cost differed;
  S12a made a set consequential, so a smaller set allocates less and the ceiling patch is the
  full set's. A cost that varies with the graph's shape, rather than with the format and the
  controls, is still not modelled.
