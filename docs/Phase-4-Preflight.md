# Phase 4 preflight: Modern mode

The Phase 4 plan puts a preflight before its eleven tasks: verify Phase 3 and approval,
review the CPU/memory measurements, confirm the module APIs and the graph validation
model, and select pitch and reverb algorithms only after a quality, latency, CPU and
licensing evaluation. This records what was checked on 2026-11-30 at `269c4a7`, the
decisions it makes, and what it deliberately leaves open. It writes no DSP: the first
Modern module is a later slice.

## 1. The gate

- **Phase 3 approval is still pending.** `Phase-3-Completion-Report.md` was written and
  committed for approval; tasks 4, 8 and 9 stay open because they need a unit. Nothing in
  Phase 4 consumes the Classic inventory, so Modern work can start without closing them -
  but it must not quietly change what a Classic program does, and the checks below are
  what holds that line.
- **No equivalence claim** to the original is made or implied by anything here.

## 2. What Phase 4 inherits (measured)

### 2.1 Parameters and the host surface

- **Engine parameters** - 20 (`ParameterId` 0-19, `Parameter.h`; a `static_assert` pins the
  last id).
- **Program parameters** - 17 (`PluginProcessor::kProgramParameters`, A/B per side).
- **Host parameters** - **39**: 3 morph controls, 34 program parameters, the wrapper's Bypass
  and the Program list; `MorphFXHostCheck` printed `parameters: 39 (expected 39)` today.
- **Host state** - **2012 bytes** (`state: 2012 bytes`, same run).

Since this was written, S1 and S2 appended six Modern ids (three per pair, twelve host
parameters), S5a a seventh and S5b four more: the host list was **61** and the host state
**2903 bytes** (`MorphFXHostCheck` at S5b). S6's two pitch ids (four host parameters) and
S9's single global id take it to **66** and **3095 bytes** (the S13 tree). S3's matrix adds
none of them, and S4 implemented it that way: its 24 cells are program data, so the list stayed
at 51 until S5a, and the state grows only by one element per pair when a cell exists.

The cost of a parameter is therefore fixed and worth stating before a matrix is designed:
one appended engine id is **two host parameters** and grows the host state, because every
program parameter exists twice. The eight ids Phase 3 appended - Mix, the two path levels,
the envelope, the second LFO's rate and depth, then the envelope's destination and amount -
took the host list from 23 to 39 and the host state from 1210 to 2012 bytes (the plugin's
own state inside it, 823 to 1424).

### 2.2 Modules and the graph model

`GraphTopology` is a fixed-size set: a `uint32_t` mask over `ModuleType`
(`DelayA`, `DelayB`, `CrossFeedback`, `Lfo`, `Filter`, `TapDelay`, `Reverb`, `Pitch`,
`Count` = 8). It is a set, not an ordered graph, because the engine's processing order is
fixed. `validateTopology()` returns one of three errors (`NoModules`,
`CrossFeedbackNeedsBothDelays`, `ModulationNeedsDelay`), and `decideMorph()` chooses
`ParameterMorph` or `TopologyCrossfade` from two valid sets.

The transition side already exists: `GraphCrossfade` over a two-graph
`GraphStateHandoff` pool, `TransitionBudget{maxGraphEquivalents = 2.5}`,
`kDualGraphCostRatio = 2.4` (documented from six Release runs of 2.05-2.39), and a
`SingleGraphSwap` fallback at about one graph plus two multiplies per frame.

Two hard limits fall out of the code and constrain everything Phase 4 adds:

- **The mask is 32 bits**, so the module set can never exceed 32 types. Eight are used (S2's
  tap, S5b's reverb and S6's pitch joined the five here).
- **The pool holds two graphs**, never three (`beginChange()` is refused until the
  outgoing graph is retired), so the memory ceiling of a transition is twice an engine.

### 2.3 Memory (computed from `DelayLine::initialize`)

A line allocates `ceil(sampleRate * maxDelayMs / 1000) + 4` frames per channel at
`kMaxDelayMs = 2000`, interleaved, 4 bytes per float - and it allocates for the maximum
delay, not the current one, at every `prepare()`.

| Format (stereo) | Frames per line | Bytes per line | One engine | Two-graph pool |
|-----------------|-----------------|----------------|------------|----------------|
| 48 kHz | 96,004 | 768,032 | 1,536,064 (1.46 MiB) | 3,072,128 (2.93 MiB) |
| 96 kHz | 192,004 | 1,536,032 | 3,072,064 (2.93 MiB) | 6,144,128 (5.86 MiB) |
| 192 kHz | 384,004 | 3,072,032 | 6,144,064 (5.86 MiB) | 12,288,128 (11.72 MiB) |

Per-chunk buffers add `blockSize * 4` bytes for each of the two modulation buffers - they hold
one frame per channel of LFO output, so they are mono - and `blockSize * channels * 4` for the
interleaved dry copy: 2 KiB + 2 KiB + 4 KiB, 8 KiB in all at 512 frames stereo. Nothing else in
the engine allocates.

### 2.4 CPU (measured today, Debug)

`build/src/Tests/Benchmark/MorphFXBenchmark.exe` at this tree, 4 hardware threads, 500
blocks of 512 frames after warm-up, Debug build - the same build the checks run:

| Case | ns/frame | x realtime |
|------|----------|------------|
| mono 44.1 kHz | 1387.32 | 16x |
| stereo 48 kHz | 2346.99 | 9x |
| stereo 96 kHz | 2169.68 | 5x |

Transition cost, stereo 48 kHz, median of nine interleaved runs:

| Case | Median ns/frame | x single |
|------|-----------------|----------|
| single graph | 3018.37 | 1.000 |
| two graphs, unmixed | 6831.34 | 2.263 |
| crossfade, static mix | 6296.65 | 2.086 |
| crossfade, moving | 6823.47 | 2.261 |
| swap fallback, moving | 3316.11 | 1.099 |

Three honest caveats about that table. It is Debug, so the absolute figures are not a
shipping cost. The single-graph figure here (3018) is the transition configuration, not
the 2347 of the row above, because the transition cases carry feedback, a filter and LFO
depth the first table does not. And the run printed a *negative* mix overhead
(-534.68 ns/frame, -8.5%), which cannot be true of the DSP: the static crossfade came out
cheaper than running two graphs unmixed, and its own spread was 5282-9404 ns/frame. This
host cannot resolve the mix cost in Debug, so the budget below keeps using the
`kDualGraphCostRatio = 2.4` planning figure measured in Release rather than anything from
this run. What the run does establish is the shape Phase 4 must not break: a transition
costs about two engines, and the swap fallback about one.

### 2.5 Latency

`setLatencySamples` appeared nowhere in the adapter at this preflight, so the plugin
reported **0 frames**. That was correct then - both delay paths are the effect, not
lookahead - and it is the fact that governed the pitch decision below: a module that
buffers changes the host's delay compensation, a visible change to every existing
project. Since S6 the shifter does exactly that: the plugin reports **0 frames while it
is bypassed and 50 ms while it is engaged** - 2205/2400/4800/9600 frames at
44.1/48/96/192 kHz - published by `prepareToPlay` and through the `AsyncUpdater` when
the level crosses 0.

## 3. Decisions

**D1 - The graph model stays a constrained module set.** A Modern module is a new
`ModuleType` plus appended parameters, processed in a fixed, documented position. No
dynamic edge graph and no graph compiler. Reasons: the engine's order is fixed and
real-time safe today; a compiler would need per-node persistence, a cycle policy and its
own latency model, none of which a Phase 4 acceptance criterion asks for; and the mask
already gives validation something finite to check. Consequence: "routing" in this
project means *which modules are present and how deep each modulation path is*, not
arbitrary connections, and the graph's own budget is the module count (32) and the memory
in D2.

**D2 - Resource ceilings, stated before any module is written.** One engine at 192 kHz
stereo stays **under 8 MiB** (5.86 MiB at this preflight, leaving ~2 MiB for a reverb and
a third structure), and a dual-graph transition stays **under 16 MiB** (11.72 MiB here).
**S2's budget line**, as this decision requires: the tap's own line is capped at 500 ms rather
than the paths' 2000 ms, so it adds 0.73 MiB per engine at 192 kHz stereo and 1.46 MiB to a
dual-graph transition. At S2 one engine became 6.59 MiB and a transition 13.19 MiB - both
inside the ceilings, with ~1.4 MiB of the engine's 2 MiB still unspent. The arithmetic is
in `Phase-4-S2-Tap-Delay.md` §6. **The modules that followed spent the rest:** S5b's
reverb and S6's shifter take the full set to **7,339,264 bytes (7.00 MiB)** of the
8,388,608 ceiling and a transition to **14,678,528 (14.00 MiB)** of 16,777,216, leaving
1,049,344 and 2,098,688. The measured figures are in S5b's and S6's records and the
completion report's section 6. A
module that would cross either figure must be recorded here with its own number before it
lands, and `prepare()` refuses rather than allocating past it: S7
(`Phase-4-S7-Resource-Validation.md`) checks the engine's ceiling and the pool's, and a refusal
is an answer at the call rather than silence. The host-parameter ceiling is softer but real: a
module may append up to four ids (eight host parameters) without a new measured state
figure being recorded here.

**D3 - The modulation matrix is not one parameter per entry.** Four sources by nine
destinations is 36 entries, which at two host parameters each would add 72 to a host list
of 39. The representation is the matrix's own decision record, with two candidates named
there: (a) per-entry depth parameters, rejected on that count; (b) a small fixed matrix
held in program data, versioned with the state and the preset schema, with only a depth
per source and the existing stepped destination exposed as parameters. **S3 settled this**
(`Phase-4-S3-Matrix-Representation.md`): the measured grid is 3 sources by 8 destinations
(24 cells), and the record refuses (a) on 48 host parameters and chooses a third form -
program data with no new parameters at all, because every source's depth already exists.
A cell is a signed fraction of its destination's span held per end (48 bytes a pair),
additive with each source's existing path, interpolated linearly across a morph, and
versioned as one state element and a version-4 preset block. The matrix added no host
parameters: the list stayed at 51 through S4.
What the record leaves open: per-entry automation, the Modern editor's matrix surface and a
fourth source - and it settles that the envelope's stepped pair is a cell of its row (its
weight is the amount), not a second mechanism, because folding it into stored data is blocked
while it stays an automatable parameter. **S4 shipped it** (`Phase-4-S4-Matrix-Cells.md`): the
cells, the per-chunk application, the morph interpolation, the state element and preset
version 4, with no new parameter.

**D4 - The envelope keeps its pattern and gains rows, not a rewrite.** Today one
step-`EnvelopeDestination` plus signed `EnvelopeAmount` moves one target per chunk
(`applyEnvelopeTarget()`). Task 3 generalises this to the matrix: one destination and one
signed amount per source, same stepped-plus-signed shape, same "applied to the target
once per chunk" placement, so an unassigned source still costs nothing per sample.

**D5 - Pitch is not selected, and it goes last.** The DSP specification asks for quality,
transient behaviour, stereo coherence, latency and CPU to be evaluated before a
selection, and the architecture forbids an unreviewed dependency or licence. Nothing is
chosen here. The criteria this project will judge a candidate by: a permissive licence
(MIT/BSD/Apache or in-house - the adapter is AGPLv3, so no GPL-incompatible or
proprietary DSP), reported latency that the adapter can pass to the host, bounded CPU
inside D2's ceiling, and behaviour on drums and speech rather than only on tones. Pitch
stays out of every Classic program, per the DSP specification.

**D6 - Reverb is not selected either; in-house is the default.** A Schroeder/FDN network
written here has no licence question, fits D2's remaining ~2 MiB at 192 kHz, and needs no
latency. A vendored algorithm is chosen only if it wins a listening comparison against
that, and the comparison is a person's job.

**D7 - Randomization derives its bounds; it does not carry its own table.** Task 8 will
draw from `ParameterInfo` for ranges and defaults, from the engine's existing limits
(`±0.9` feedback with `limitCrossGain()`, delays to 2000 ms, cutoff 20 Hz-20 kHz) and from
`validateTopology()` for structure; it will be deterministic from a seed and will never
write the controller-owned ids (`MorphPosition`, `MorphCurve`, `MorphDurationMs` and, since
S9, `MorphCurveType`).
A randomizer with a second copy of the ranges is the failure mode to avoid: it drifts
from the parameter table the first time a range changes. **S8 shipped it**
(`Phase-4-S8-Constrained-Randomization.md`): `Randomizer` draws a valid module set and two
ends inside every `ParameterInfo` range, skips the controller's ids through their
`InterpolationPolicy::None` marker rather than through a list, and is deterministic from its
seed.

**D8 - The curve keeps one continuous control; its family is appended beside it (S9).** A
reinterpreted or re-ranged `MorphCurve` would change every saved automation lane and every
Classic program's derived timing, so the power law keeps its exact meaning and stays the
default. S9 appended `MorphCurveType` (33, default 0 = Power) and one more family, Smooth,
whose strength the same curve control sets and whose default 0.5 is already an S rather than a
straight line, so the choice changes the shape on its own; `writeMorphTiming()` writes Power on
a program load, so a Classic program can never play through a Modern family. The arithmetic and the
rejected alternatives are in `Phase-4-S9-Curves-and-Transitions.md` sections 1-2.

**D9 - A transition is decided by structure before cost (a rule, not code yet).** A shared
structure is a one-graph parameter morph on any budget, a differing one is a crossfade in the
mode the budget allows, and an invalid set is refused. Nothing planned a topology change in
production then - the adapter did not use `GraphCrossfade` at all - so S9 first shipped this as
`planTransition()` and then removed it: the rule stays in the record, and the first slice that
changed a graph while audio ran wrote it at the call that makes the change (S12b). A partial
hybrid - morphing shared modules and fading only the difference - needs a union graph and a
per-module bypass, and not every module is level-gated, so it stays recorded as the next step
rather than promised here. Same record, section 3.

**D10 - A preset carries the curve family; `mode` keeps one value (S10).** The family shapes the
transition, which is part of the sound a pair makes, so version 8 of the preset document adds
`morph.curveFamily` - a whole family value, and the one the engine resolves to, so a fractional
host control still exports a choice. A document older than 8 translates to Power, and an import
writes it with the other morph controls, the same rule a rated program load follows. `mode`
does not gain a `modern` value: every Modern id is already required per end, so a second value
would be a label with nothing for a reader to check. The version is the gate a future
Modern-only field needs, and `mode` is what a document declares its mode with. The reasoning is
in `Phase-4-S10-Modern-Presets.md` section 1.

**D11 - The ceiling is a patch at the largest format, and the set is the other axis (S11;
amended by S12a).** S11 measured a fixed structure: every module was prepared and processed
whether or not a topology named it (D1), so the most expensive supported case was the largest
format - 192 kHz stereo - with every control at the end that costs the most: levels, depths,
rates and gains at their tops, the three cutoffs at their bottoms where each filter works
rather than bypasses, and all 24 matrix cells at +100. S12a made the set consequential, so
that case is the **full set's**: a graph that omits a module allocates less, and may take a
format the full set refuses. S8's generator supplies the second input. Timing is measured by
the benchmark tool and recorded, not asserted: this host's spread is tens of percent, so a
wall-clock threshold in a test would be a flaky assertion rather than a bound. The checks pin
the memory ceilings, finiteness, no growth once the impulse stops and zero allocations.

**D12 - A topology change is decided where the set that should be playing changes (S12).**
`decideMorph()` and `GraphCrossfade` exist and are measured, and the adapter asked neither: a
document could name two sets only from version 9 (S12a) and the adapter compared them nowhere,
so the decision would always have answered `ParameterMorph`. The slice therefore splits.
**S12a** makes a set consequential - a set per end in the next document version, and an engine
that builds it, which is what S7's per-topology budget note starts. **S12b** adds one call site
that compares the running set with the set the position names, aligns the shorter graph when
the two reported latencies differ, reports the larger figure for the fade's length, and takes
the swap only below `kDualGraphCostRatio`. The host is told the latency and nothing else; the
sets are document data for D3's reason. `Phase-4-S12-Runtime-Topology-Changes.md` carries the
contract and the six checks; S12a and S12b are both shipped, so a crossing between the ends
changes the running graph while audio plays.

**D13 - The engine builds a module set (S12a).** `GraphTopology` was validated, stored and asked
about by `decideMorph()`, and the engine never read it: every module was prepared and processed,
so the 8 MiB ceiling was a property of the format. `create()` and `prepare()` now take a set
(default `full()`), refuse an invalid one before writing anything, allocate and call only its
modules, and `moduleBytesFor()`/`fitsBudget()` answer per set - so 384 kHz stereo takes a
filter-only graph and refuses the full one. The pool records a format and each build creates its
engine for its own set. Document version 9 carries `modules.a` and `modules.b` as names; a
version-8 document loads `full()` at both ends. The adapter built the set the position names
when it created the engine, and a move or a load did not rebuild it - the gap S12b closed by
comparing the two sets at the position and fading between their graphs.
`Phase-4-S12a-Module-Sets.md` records the decisions and the six checks.

## 4. Order of work

The eleven tasks in one sequence, each with what it needs before it can be measured, and the
three rows added as the phase ran: S12 is the follow-on the completion report left open, S12a
is the module sets it needed, and S13 is the Modern page the surface decision in section 6
called for.

| # | Slice | Task | Gate or dependency |
|---|-------|------|--------------------|
| S1 | Loop damping in both feedback paths | 1 | none - specified in §5 |
| S2 | A third delay structure with a tap - **shipped**, `Phase-4-S2-Tap-Delay.md` | 1, 6 | D2's ceiling; a `ModuleType` and its budget line |
| S3 | Matrix representation decision record - **decided**, `Phase-4-S3-Matrix-Representation.md` | 2 | D3 |
| S4 | Matrix cells for the three sources - **shipped** (S4a the data path, S4b the editor page), `Phase-4-S4-Matrix-Cells.md` | 2, 3 | S3 (settled), D4 |
| S5 | Expanded filter types (LP/HP/BP) and a reverb - **shipped**, `Phase-4-S5-Filter-Types-and-Reverb.md` | 5 | D6, D2's measured figure |
| S6 | Pitch with reported latency - **record written**, `Phase-4-S6-Pitch-and-Latency.md` | 4 | D5's evaluation; a latency path in the adapter |
| S7 | Prepare-time resource validation - **shipped**, `Phase-4-S7-Resource-Validation.md` | 7 | Modules from S1-S6 to validate |
| S8 | Constrained randomization - **shipped**, `Phase-4-S8-Constrained-Randomization.md` | 8 | D7, `GraphTopology` as it stands then |
| S9 | Modern curve set and transition policy - **shipped**, `Phase-4-S9-Curves-and-Transitions.md` | 9 | a curve-parameter decision (settled by S9: a family id appended beside the curve) |
| S10 | Modern presets and schema tests - **shipped**, `Phase-4-S10-Modern-Presets.md` | 10 | the schema's `mode` field and a version bump (settled by S10: no new mode, version 8 carries the family) |
| S11 | Stress and performance cases at the ceiling - **shipped**, `Phase-4-S11-Stress-and-Performance.md` | 11 | S7's ceiling, S8's generator |
| S12 | Runtime topology changes - **S12a and S12b shipped**, `Phase-4-S12-Runtime-Topology-Changes.md` | 9 | a document and an engine that can express a differing set (settled by S12a) |
| S12a | Module sets: the engine builds them - **shipped**, `Phase-4-S12a-Module-Sets.md` | 9 | D12's gate |
| S13 | The Modern page and the set chooser - **shipped**, `Phase-4-S13-Modern-Page-and-Set-Chooser.md` | 1, 4, 5, 6 | S12a's sets; the surface decision in §6 (settled by S13) |

## 5. The first slice, specified

**S1: a one-pole low-pass in each feedback path.** The engine feeds the delay lines back
through gains and a cross matrix only (`applyFeedbackLimit()`, `limitCrossGain()`), so a
repeat is a copy of the previous repeat at full bandwidth. A damping control is the
cheapest genuine "additional feedback structure": one sample of filter state per channel
per path, no latency, no new buffer, and no change to the memory ceiling.

- **Two appended ids**, `FeedbackToneA` and `FeedbackToneB` (20, 21), Hz, geometric,
  default at the top of the range so the loop is open and the render is bit-identical to
  today's - the Phase 3 rule for every appended parameter: its default is the sound that
  existed before it.
- **Acceptance as a measurement, not a description:** `DelayTest` renders an impulse into
  a 100 ms line with a fixed feedback, eight repeats, once with the tone open and once
  damped, and asserts (a) the open render is sample-identical to the engine without the
  control, and (b) the damped tail's high-band energy at repeat eight is a stated fraction
  of the open tail's while its low-band energy is within a stated tolerance - a damping
  that acted on the whole tail rather than its high end would fail (b)'s second half.
- **What it must not do:** touch the dry path, the cross-feedback matrix, or the Classic
  programs' defaults. Whether it appears on the Classic editor at all is the open surface
  question in §6.

## 6. Open, and who has to settle it

1. **Phase 3 approval** - the user, on `Phase-3-Completion-Report.md`.
2. **The Modern surface** (S1) - **settled, and shipped as S13**: `kProgramParameters` holds
   the Classic ids only and the Modern ones are drawn from `kModernParameters`, so a Modern id
   never joined the Classic panel. The section is a page beside the matrix's, chosen by a
   three-button selector (Classic, Matrix, Modern), with the module-set chooser on it: two rows
   of four toggles per end, each end's bytes against the engine budget and the pair's against
   the transition budget, a refused press shown in the figure's place, and the end the position
   plays named beside a set change in flight (`Phase-4-S13-Modern-Page-and-Set-Chooser.md`).
   The sets stay document data (D3, D12): the chooser writes `MorphController::setTopologyA/B`,
   no parameter or schema field is added, and the state carries a set only when it differs from
   the full one. Left open by it: the selector's exact shape (three buttons is what shipped),
   the fixed window size once the strip has left the main view, and whether randomized sets per
   end, matrix cells pruned by set or a per-module bypass live on this page or in slices of
   their own. A `mode` field stays refused on D10's grounds.
3. **The matrix representation** (S3) - **settled** as program data with no new parameters;
   per-entry modulation is unautomatable now, and the record says what would have to change
   that. Still open from it: the editor's matrix surface and the fourth source. The envelope's
   stepped pair is not open: it is a cell of its row whose weight is the amount, and folding it
   into the data needs the two ids retired in a breaking version. S4 shipped the cells
   themselves, and a routed cell is block rate from an LFO row - a limitation S4 records.
4. **Pitch and reverb selection** - a listening comparison, by a person, against D5/D6's
   criteria.
5. **A named-machine Release CPU figure.** Every figure in §2.4 is Debug on this machine;
   Phase 4's acceptance asks for a maximum-graph cost, and that needs a Release build and
   a recorded machine before it means anything. S2 measured its own cost in Release
   (`Phase-4-S2-Tap-Delay.md` §6), but the maximum-graph figure is still open.
6. **The tap is neither damped nor morphed.** S2 gives the third structure its own feedback
   and level but no tone control; whether the S1 damping belongs on it too, and whether a
   Modern value should be morphed rather than held across both ends, is a design question for
   the slice that first needs either.

## 7. Verification

Docs only, twice over: this preflight's first version changed no source, and S3's record
changes none either. Nothing was rebuilt or re-run for either. The benchmark tables in §2.4
and the `parameters: 39` / `state: 2012 bytes` baseline are the measurements taken at
`269c4a7`; the S1 and S2 figures quoted beside them are the ones those slices recorded.

At the tree S5a was completed against: `all_build` exit 0, no warnings; `DelayTest` 88 PASS
(four filter-type cases), `MorphFXRegisterCheck` 109, `MorphFXProgramCheck` 57,
`MorphFXPresetCheck` 56, and `MorphFXHostCheck` `parameters: 53`, `state: 2583 bytes`, all 20
`RESULT` fields ok.

At the tree S5b was completed against: `all_build` exit 0, no warnings; `DelayTest` 100 PASS
(twelve of them reverb cases, including the four memory measurements), `MorphFXRegisterCheck`
109, `MorphFXProgramCheck` 59, `MorphFXPresetCheck` 59, and `MorphFXHostCheck`
`parameters: 61`, `state: 2903 bytes`, all 20 `RESULT` fields ok. The reverb's four lines
measure 273,536 bytes at 192 kHz stereo against the record's 325,632 prediction, leaving
1,202,976 of the engine's 8 MiB.

At the tree S4b was completed against (the page on top of S5b): `all_build` exit 0, no warnings;
`DelayTest` 100 PASS, `MorphFXRegisterCheck` 109, `MorphFXProgramCheck` 70 (eleven of them the
matrix page's own), `MorphFXPresetCheck` 59, and `MorphFXHostCheck` `parameters: 61`, `state:
2903 bytes`, all 20 `RESULT` fields ok.

At the tree S4 was completed against: `all_build` exit 0, `DelayTest` 84 PASS (eight of them
matrix cases), `MorphFXRegisterCheck` `registers=ok`, `MorphFXProgramCheck` `progbox=ok`
(54 PASS), `MorphFXPresetCheck` `preset=ok` (53 PASS), and `MorphFXHostCheck`
`parameters: 51`, `state: 2505 bytes`, all 20 `RESULT` fields ok - the state unchanged because a
project that routes nothing writes no matrix element.

At the tree S9 was completed against: `DelayTest` 133 PASS (five of them the curve family's and
the transition plan's, including a bit-for-bit check that family 0 is the power law every
earlier patch used), `MorphFXRegisterCheck` 109, `MorphFXProgramCheck` 73,
`MorphFXPresetCheck` 62, and `MorphFXHostCheck` `parameters: 66`, `state: 3095 bytes`, all 21
`RESULT` fields ok. One global parameter - added once rather than per end, so the host count
moves by one - one family and one plan; the preset schema stays at 7.

At the tree S10 was completed against: `DelayTest` 130 PASS, `MorphFXRegisterCheck` 109,
`MorphFXProgramCheck` 73, `MorphFXPresetCheck` 72 (ten of them the curve family's and the
schema document's),
`MorphFXHostCheck` `parameters: 66`, `state: 3095 bytes`, all 22 `RESULT` fields ok. No
parameter and no host state moved: version 8 is a document field, and the state already carried
the family as the parameter S9 added.

At the tree S11 was completed against: `DelayTest` 135 PASS (five of them stress cases - the
ceiling patch's own extremes read back through the engine, its plan against both budgets, the
returns of a noise burst, 32 drawn patches, and a dual-graph transition at the ceiling),
`MorphFXRegisterCheck` 109, `MorphFXProgramCheck` 73,
`MorphFXPresetCheck` 72, and `MorphFXHostCheck` `parameters: 66`, `state: 3095 bytes`, all 22
`RESULT` fields ok. No engine, parameter or state change: the slice adds tests and a benchmark
case. At 192 kHz stereo the ceiling patch costs 4.55x the default patch in Release (3.43x real
time) and 4.05x in Debug (0.71x real time).

At the tree S13 was completed against: `DelayTest` 145 PASS, `MorphFXRegisterCheck` 109,
`MorphFXProgramCheck` 95, `MorphFXPresetCheck` 112, and `MorphFXHostCheck` `parameters: 66`,
`state: 3095 bytes`, all 22 `RESULT` fields ok. No parameter moved for it: the page selector and
the chooser are editor controls over program data, and a project with the full set at both ends
still writes no module element.
