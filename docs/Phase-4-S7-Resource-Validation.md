# Phase 4 S7 - Prepare-time resource validation

The preflight's D2 set two ceilings and asked for something that would hold them: 8 MiB of
module buffers in one engine at 192 kHz stereo, 16 MiB across the two engines a dual-graph
transition holds. S2 and S5b recorded the figures each slice added, and S6 added the last one.
With modules from S1 to S6 in place, task 7's budget half can be written: `prepare()` now plans
the module set before it allocates anything and refuses a format the ceiling cannot hold.

## 1. The model

Every module used to be prepared whether or not a topology named it, so the figures here are the
**full set's** and the format is what moved them when S7 measured. S12a made the set
consequential - the engine builds and processes only the modules a graph names - so
`moduleBytesFor()` and `fitsBudget()` now take the set, and a graph that leaves a module out
costs its own modules' bytes rather than this total. That is also the per-topology budget this
record listed as open: S12a is where it starts. Each module answers for its own buffers without
allocating (`DelayLine::bytesFor`, `ReverbNetwork::bytesFor`, `PitchShifter::bytesFor`), and
`DelayLine`'s frame count is the one `initialize()` allocates, so a planned figure and an
allocated one cannot drift apart. `CoreEngine::moduleBytesFor()` sums the set's allocations: the
two path lines, the tap's line, the reverb's four, and the shifter's one.

| Module | Bytes at 192 kHz stereo (full set) |
|--------|-------------------------|
| Path lines A and B, 2000 ms each | 3,072,032 each |
| Tap line, 500 ms | 768,032 |
| Reverb, four lines | 273,536 |
| Pitch shifter, one 100 ms line | 153,632 |
| **Total** | **7,339,264** |

That is S6's figure for the full set, and the checks pin the four module numbers against the
records rather than against a second copy of the formula; a set's figure is its own modules'
sum, which is what `moduleBytesFor(rate, channels, set)` answers. The work buffers - the two
LFO buffers, the dry buffer and the adapter's interleaved buffer - are outside the count, as
they were in every figure D2 quotes: they scale with the host's block size rather than the
module set, and the engine's three are 8,192 bytes at 512 frames stereo: two mono LFO buffers
of 2,048 each and the interleaved dry copy of 4,096.

## 2. The ceilings

`CoreEngine::kEngineBudgetBytes` is the preflight's 8 MiB and `kTransitionBudgetBytes` is `2 *
kEngineBudgetBytes`, because the pair a crossfade holds is exactly two engines. The two figures
are one decision, so the second is derived rather than written - and two engines that each fit
cannot cross the pair, so the doubling needs no check of its own.

- **One engine at 192 kHz stereo** leaves **1,049,344** of its 8,388,608 unspent.
- **A transition at the same format** leaves **2,098,688** of 16,777,216.

Mono at twice the rate is the case that shows the format is what moves: 384 kHz mono is
7,339,136 bytes and fits, while 384 kHz stereo is **14,678,272** and is refused. The stereo
figure is the doubled one less 256 bytes, because the four guard frames a delay line reserves do
not double with the sample rate. The ceiling is crossed somewhere between 192 kHz and 220.5 kHz
stereo; at 220,500 Hz the plan is 8,428,664 bytes, 40,056 over.

## 3. What a refusal is

`prepare()` returns `bool` now (it was `void`) and checks the budget before its first member
write. A refused prepare allocates nothing and changes nothing: an engine that was already
playing keeps its buffers, its sample rate and its sound, and a fresh engine stays unprepared.
`create()` returns that answer, so `create()` has been failing for a format it never accepted,
rather than reporting success over an engine that plays silence.

The adapter says it once, where the refusal happens. `prepareToPlay()` has nothing downstream
that could report an over-budget format or set - the host has already decided the rate - so a
refusal writes one line with `juce::Logger::writeToLog` and leaves the engine as it was: a
plugin that had already prepared keeps that format and its latency, a fresh one stays silent.
No parameter, warning dialog or editor state was added.

## 4. The graph pool

S7 had the pool refuse the format too, so that `beginBuild()` would not hand out a slot that
could never hold a graph, with `GraphCrossfade::prepare()` passing the answer through. S12a
moved that check: the ceiling belongs to a set, so `GraphStateHandoff::prepare()` records the
format and each slot's `configure()` builds its own set and answers for it. The refusal is
visible at the call that asked for the format all the same, because `GraphCrossfade::prepare()`
configures its first graph before it reports success.

## 5. Verification

`src/Tests/DelayTests/ResourceTest.cpp`, five checks:

- **The figures.** The four module byte counts and their total equal the table in section 1 -
  the values S5b and S6 recorded at 192 kHz stereo - and a prepared engine reports the same
  total from its live modules as the plan reports before allocation.
- **The budget.** 44.1, 48 and 192 kHz stereo fit; 384 kHz mono fits; 384 kHz stereo and 220.5
  kHz stereo are refused. The check pins the two ceilings and their doubling, and prints the
  headroom section 2 states rather than carrying it as a second constant.
- **A refused prepare keeps the engine.** At 48 kHz the engine renders an impulse, is reset, is
  refused 384 kHz stereo, and renders the same impulse sample for sample, still reporting 48000
  Hz and its own module total. That is the check a "release and rebuild" refusal would fail.
- **A refused create stays unprepared.** A fresh engine refused 384 kHz stereo reports
  `isPrepared() == false`, zero module bytes, its 44100 default rate, and `process()` leaves the
  caller's buffer untouched.
- **The pool builds each graph's own set (S12a).** 384 kHz stereo is recorded by
  `GraphStateHandoff::prepare()`, where the full set's `configure()` is refused while a
  filter-only graph is built and reports no module bytes; 192 kHz accepts the full set and its
  first slot prepares to the engine's figure.

`DelayTest` reports 121 `[PASS]` lines and `ALL TESTS PASSED`. Nothing else moved: no parameter
ids were added (the host list stays at 65), no state element changed (3057 bytes), and the
preset schema stays at version 7.

## 6. Not in this slice

- **A CPU budget.** The ceilings here are bytes. S11 is the slice that measures the cost at the
  maximum graph complexity, and `kDualGraphCostRatio` is the figure a CPU refusal would use.
- **A refused allocation.** A format inside the ceiling whose `std::vector` allocation still
  throws is unchanged: `prepare()` has no failure channel for that today beyond the adapter's
  `jassert`.
- **A host-facing warning for a refused format or set.** The log line is still the only report
  for the rate the host chose: there is no editor message for it, and the plugin does not refuse
  to load. A set the page refuses is different since S13: the chooser shows the reason in its
  figure's place (`Phase-4-S13-Modern-Page-and-Set-Chooser.md`), because there the user made
  the choice. A set that arrives from a document and is refused at prepare still only logs.
- **Any figure for another machine or another rate family.** All of it is arithmetic on this
  project's frame counts, not a measurement of another host's memory accounting.
