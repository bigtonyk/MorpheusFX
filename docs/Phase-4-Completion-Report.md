# Phase 4 completion report: Modern mode

Written 2026-12-02 at `447b7ce`, working tree clean, Debug build. This is the report the phase
plan asks for before approval ("List added modules, algorithm choices, latency, CPU/memory
benchmarks, test outcomes, licensing and known limitations. Stop for approval."). It records
what is built, what the checks measure and what still needs a person, and it ends at the stop.

## 1. Summary

Modern mode is implemented in the core, with its modules and their controls exposed through the
adapter: feedback damping in both paths, a third delay structure with a tap, a three-source
modulation matrix, a band-pass filter type, a four-line reverb, a two-head pitch shifter with
reported latency, two morph curve families, a version-9 preset document, a constrained
randomizer and the stress cases that measure the ceiling, on a Modern page beside the Classic
panels and the matrix page, with a module-set chooser built from the engine's own budget
arithmetic (S13). The host list grew from 39 parameters before S1 to 66; the state from 2012
bytes to 3095.

Nothing was vendored. Every module is this project's own code, the only dependency is the JUCE
the adapter already used, and the MIT pitch challenger is present only as an off-by-default
listening rig. Two items cannot be closed from a documents-only position and are named rather
than glossed: D5's listening comparison has a prepared session but no verdict, and nobody has
heard the graph transition S12b now makes.

## 2. What the phase set out to do

- **1. Additional delay and feedback structures** (Done: one-pole damping per path, S1; a third
  delay line with two heads, S2) - `Phase-4-S1-Feedback-Damping.md`,
  `Phase-4-S2-Tap-Delay.md`.
- **2. Modulation sources and routing matrix** (Done: three sources x eight destinations as
  program data, S3/S4) - `Phase-4-S3-Matrix-Representation.md`, `Phase-4-S4-Matrix-Cells.md`.
- **3. Envelope-to-parameter mapping** (Done: the envelope is the matrix's third row, and its
  stepped destination shares that row) - `Phase-4-S4-Matrix-Cells.md`.
- **4. Pitch processing with explicit latency** (Done: an in-house two-head shifter, 50 ms when
  engaged, 0 bypassed, reported to the host) - `Phase-4-S6-Pitch-and-Latency.md`.
- **5. Expanded filters and reverb** (Done: low-pass, high-pass and band-pass; an in-house
  four-line feedback delay network) - `Phase-4-S5-Filter-Types-and-Reverb.md`.
- **6. Spatial movement and stereo controls** (Done: the reverb's mid/side width, the shifter's
  shared heads keeping stereo coherence, and the tap structure) - S5, S6, S2 records.
- **7. Graph validation and resource budgets** (Done: `prepare()` plans the module set and
  refuses a format over the ceiling, one engine and the pair) -
  `Phase-4-S7-Resource-Validation.md`.
- **8. Constrained randomization** (Done in the core: deterministic from a seed, drawn from
  `ParameterInfo`, no second table) - `Phase-4-S8-Constrained-Randomization.md`.
- **9. Modern morph curves and hybrid topology transitions** (Curves done: a Smooth family
  beside the Power law. Transitions: the rule is decided, the mode is measured, and since S12b
  the adapter compares the two sets and crossfades between them) -
  `Phase-4-S9-Curves-and-Transitions.md`, `Phase-4-S12-Runtime-Topology-Changes.md`.
- **10. Modern preset examples and schema tests** (Done: schema version 8 carries the family and
  the document's own example is imported by the check) - `Phase-4-S10-Modern-Presets.md`,
  `docs/Preset-Schema.md`.
- **11. Performance and stress tests for maximum graph complexity** (Done: one ceiling patch,
  four budget checks plus a fifth that pins the patch, and a benchmark pair at 192 kHz) -
  `Phase-4-S11-Stress-and-Performance.md`.

## 3. The modules added

All figures at 192 kHz stereo, the largest format one engine takes.

| Module | Ids | Where it sits | Neutral state | Bytes |
|---|---|---|---|---|
| Feedback damping, per path | 20, 21 | in each loop, before the feedback matrix | 20 kHz = bypass | 0 (one sample of state) |
| Tap structure | 22-25 | wet, after the A/B crossfade, before the filter | level 0: no read, no write, no add | 768,032 |
| Filter types | 26 | the shared filter after the crossfade | low-pass, as before | 0 |
| Reverb network | 27-30 | after the filter, before the dry/wet mix | level 0: the whole module is skipped | 273,536 |
| Pitch shifter | 31, 32 | before the delay paths | level 0: true bypass, 0 latency | 153,632 |
| Curve family | 33 | the morph controller, not the audio path | Power, the law that existed | 0 |
| Matrix cells | program data | applied once per chunk to the targets | no cell set routes nothing | 24 bytes per end |

The modulation matrix is not an id: 3 sources (LFO 1, LFO 2, envelope) x 8 destinations, one
signed percent per cell, stored per morph end and interpolated like the values beside it. A
parameter per cell would have cost 24 ids and 48 host parameters (S3's decision).

Two engine-level additions are not modules: `prepare()` now plans the module set before
allocating and refuses a format over the ceiling (S7), and `ModuleType` gained the tap (5), the
reverb (6) and the pitch shifter (7), so its count is 8 and the topology mask's 32 bits have
room.

## 4. Algorithm choices

- **Damping (S1).** A one-pole low-pass at 200 Hz-20 kHz in each path's feedback, one sample of
  state per channel. At the top of the range the coefficient is never computed and the sample
  passes through: the bypass is a branch, not a coefficient that happens to be nearly
  transparent. No new buffer and no latency.
- **Tap (S2).** One 500 ms line, two read heads at `tapDelay` and `min(tapOffset, tapDelay)`,
  its own feedback and one output level. The line is capped at 500 ms because a 2000 ms line
  would be 3,072,032 bytes at 192 kHz, three times the 1,049,344 the full set's ceiling leaves
  free. It is not cross-coupled, so it needs no joint loop limit.
- **Matrix (S3/S4).** Weights are whole percents in `std::int8_t`, interpolated linearly and
  rounded; a cell is read once per chunk into an offset added to the destination's target, so
  an LFO row is block-rate modulation while the LFO's own depth stays per frame. Cells are
  program data, never host parameters.
- **Filter types (S5a).** RBJ's constant-peak-gain band-pass in the same normalised biquad the
  low-pass and high-pass already used, so a type change keeps the passband's level rather than
  halving it. A type change resets the state - a click at one sample rather than a thump where
  a high-pass's residue meets a band-pass. The type is read, not smoothed: a 20 ms fade between
  two types would be a filter that is briefly neither.
- **Reverb (S5b).** Four delay lines of 37, 41, 47 and 53 ms in a Householder matrix, each line
  decaying by `10^(-3 L / T60)` from its own length so four lengths share one decay, with a
  one-pole damper per line and a mid/side width in the engine. Diffusion, predelay and
  modulation are refused on cost and recorded as refused, not forgotten.
- **Pitch (S6).** Two read heads on one 100 ms line, both at ratio `2^(semitones/12)`, offset by
  a 50 ms window and crossfaded with a raised cosine. The window's weighted mean is exactly the
  reported 50 ms, the span is centred on it, and both channels read the same heads, so stereo
  coherence is exact by construction. At ratio 1 the span is 0 and the module is an exact
  2400-frame delay at 48 kHz.
- **Curves (S9).** The existing power skew stays family 0 and unchanged; family 1 is an S whose
  strength the same curve control sets (p = 2 at 0.5, 4 at the ends). A family is a whole
  choice, controller-owned, and a Classic program load writes Power.
- **Randomizer (S8).** SplitMix64 over 64-bit integers, no library distribution, so the same
  seed draws the same patches on every platform. Bounds come from `ParameterInfo`, stepped
  values are drawn as whole values, the topology is repaired until `validateTopology()` accepts
  it, and the controller-owned ids are skipped by their `InterpolationPolicy`, not by a list.
- **Resource plan (S7).** Each module answers for its own buffers without allocating, and the
  engine sums the allocations of the set it builds - five groups for the full set; a plan before
  allocation and the figure a prepared engine reports are the same number by construction.

## 5. Reported latency

- **Pitch bypassed (level 0): 0 frames.** True bypass - no reads, no writes, nothing added - and
  that is what an untouched patch reports, so every project saved before Phase 4 keeps its
  delay compensation.
- **Pitch engaged: 50 ms**, which is 2205 frames at 44.1 kHz, 2400 at 48, 4800 at 96 and 9600 at
  192. The dry is delayed by the same figure, so the mix is centred on the wet rather than a
  slapback. The wet still arrives up to 50 ms either side of the dry; that is the module's
  sound, not an error in the figure.
- **Everything else is 0 frames.** The reverb, the tap, the matrix and the damping are all
  effects in the existing path.
- **How it is published.** `processBlock` never calls `setLatencySamples`: the adapter notices
  the engine's figure changed, hands it to an `AsyncUpdater`, and the message thread calls
  `setLatencySamples` and `updateHostDisplay(...withLatencyChanged(true))`. `prepareToPlay`
  publishes it directly. Engaging or dropping pitch therefore changes the host's delay
  compensation, which is the one user-visible cost of the module and is recorded here rather
  than hidden.

## 6. CPU and memory

Memory, from S7 and restated by the S11 check:

| Item | Bytes at 192 kHz stereo |
|---|---|
| Path lines A and B, 2000 ms each | 3,072,032 each |
| Tap line, 500 ms | 768,032 |
| Reverb, four lines | 273,536 |
| Pitch shifter, one 100 ms line | 153,632 |
| **Module set of one engine (full set)** | **7,339,264** of an 8,388,608 ceiling |
| **A dual-graph transition** | **14,678,528** of a 16,777,216 ceiling |

That leaves 1,049,344 bytes in one engine and 2,098,688 in a transition, for the full set. The
work buffers (two LFO buffers, the dry copy, the adapter's interleaved buffer) are outside the
count; the engine's three are 8,192 bytes at 512 frames stereo - two mono LFO buffers of 2,048
each and the interleaved dry copy of 4,096. The format moves the figure, and since S12a the set
does too: 384 kHz mono fits the full set, 384 kHz stereo and 220.5 kHz stereo are refused before
anything is allocated, and a smaller graph's bytes and headroom are its own. A refused prepare
leaves a running engine playing its old format sample for sample.

CPU, from S11's benchmark (this host, four hardware threads, medians of nine interleaved passes
of 100 blocks at 192 kHz stereo). "Ceiling" is one documented patch: every level, depth, rate
and gain at the top of its range, the cutoffs at the bottom where the filters work, all 24
matrix cells at +100.

| Build | Default patch | Ceiling patch | Ceiling / default |
|---|---|---|---|
| Release | 333.93 ns/frame, 15.60x realtime | 1518.21 ns/frame, 3.43x realtime | 4.55x |
| Debug | 1801.37 ns/frame, 2.89x realtime | 7300.92 ns/frame, 0.71x realtime | 4.05x |

The Debug pair was re-run three times and moved between 0.71x and 0.96x real time on the
ceiling. Nothing about timing is asserted anywhere: the checks hold the memory ceilings,
finiteness, no growth once the excitation stops and zero allocations, and the benchmark
carries the cost. The Release row is a Release build of the core and the benchmark, not a
packaging build.

## 7. Test outcomes

At `447b7ce`, all passing:

| Check | Result |
|---|---|
| `DelayTest` (core) | 135 PASS, `ALL TESTS PASSED`, exit 0 |
| `MorphFXRegisterCheck` | 109 PASS, exit 0 |
| `MorphFXProgramCheck` | 73 PASS, exit 0 |
| `MorphFXPresetCheck` | 72 PASS, exit 0; the schema document's own example is imported |
| `MorphFXHostCheck` (VST3) | `parameters: 66`, `state: 3095 bytes`, all 22 `RESULT` fields ok |

S13 landed after that table and its tree runs `DelayTest` 145 PASS, `MorphFXRegisterCheck` 109,
`MorphFXProgramCheck` 95, `MorphFXPresetCheck` 112, and `MorphFXHostCheck` `parameters: 66`,
`state: 3095 bytes`, all 22 `RESULT` fields ok. The page adds no parameter and no state of its
own: the sets are document data and every figure is the engine's arithmetic read back.

`DelayTest` was 63 PASS when Phase 3 closed and 121 at S7; the 72 added in Phase 4 are the
modules' own cases, the matrix's, the randomizer's, the schema's and the stress cases. Each
slice's record names what its commit added; the preflight's verification section carries the
per-slice counts.

What the checks establish, by area: the damping's bit-identical default and its spectral
measurement (S1); the tap's heads, clamping and silence at level 0 (S2); the matrix's
determinism, summing, clamping and morph fade (S4); the three filter types' skirts and the state
reset (S5a); the reverb's bypass, tail, decay, damping, width and four measured byte figures
(S5b); the shifter's latency, ratio, stereo coherence, bypass and blend (S6); the budget's
figures, refusals and the pool's (S7); the randomizer's determinism, bounds and zero allocations
(S8); the two families and the bit-identical Power default (S9); the version-8 document, its
refusals and its example (S10); version 9's sets (S12a); and the ceiling's memory,
stability, allocation-freedom and patch (S11).

What they do not establish:

- **Nothing was listened to.** Every figure is a rendered window, an energy, a parameter read or
  a byte count. D5's comparison of the shifter against the MIT challenger has a prepared session
  and no verdict.
- **No hardware comparison was made**, in this phase or the last.
- **No graph transition was heard.** The crossfade's checks drive `src/Core` directly and the
  preset check drives the adapter's call site, but nothing listens to a fade: whether its
  length is right is a person's judgement.
- **The Modern pages were not driven by hand.** The checks build the window and drive its
  controls by component id: the matrix page's check moves one cell through the control into the
  grid, the engine, the state and the dirty flag, and S13's drive the page selector, a module
  toggle, a refusal, a reloaded set and the live end. No drawing or pixel layout was inspected,
  and no record has a person clicking through the pages.

## 8. Licensing and dependencies

- **No new dependency in Phase 4.** The core is this project's code; the adapter's only fetch is
  JUCE, which was already there. `grep` for `FetchContent` finds one aside from JUCE: the
  listening rig's pinned `signalsmith-stretch` 1.4.0 (MIT) and its `signalsmith-linear`
  dependency, both behind an off-by-default option, and nothing from either reaches the plugin.
- **The shifter is in-house**, chosen over Rubber Band (GPLv2-or-later / commercial, refused on
  licence), SoundTouch (LGPL, refused on relinking obligations), zplane élastique and Dirac
  (proprietary, refused) and `signalsmith-stretch` (MIT, allowed and kept as the challenger).
- **The reverb is in-house** per D6: no licence question and no vendored sound to judge.
- **The randomizer is in-house**: SplitMix64 is an algorithm, not copied code.
- **Existing obligations are unchanged**: JUCE's dual licence (AGPLv3 or commercial) and the
  VST3 SDK's MIT terms, both recorded in `Phase-2-Preflight.md`. Nothing Phase 4 added changes
  them.
- **No preset name or reference-device mark is shipped in the UI**; the Phase 3 report's legal
  note stands.

## 9. Known limitations

1. **D5's listening verdict is missing.** The rig, sources and sheet are in `listening/D5` and
   `Phase-4-S6-Listening.md`; the answer is a person's, and the record says what each answer
   commits to.
2. **A topology change needs two sets to be worth it, and now it has them.** Since S12a the
   engine builds the set a document names, so a graph's cost is its own and D11's figures are
   the full set's; since S12b the adapter compares the running set with the set the position
   names and fades between their graphs, aligning the shorter one when the reported latencies differ
   (`Phase-4-S12-Runtime-Topology-Changes.md`). What is still untested is a person's ear on the
   transition: the checks pin timing, endpoints, alignment and the host surface, not whether the
   fade is the right length.
3. **Randomization has no UI.** `Randomizer` is core-only; a user cannot draw a patch from the
   plugin yet.
4. **Matrix rows are block-rate.** A cell is applied once per chunk, so an LFO row is block-rate
   modulation even though the LFO itself runs per frame.
5. **The reverb has no diffusion, predelay or modulation**, refused on cost. Separately, the
   band-pass filter type is one biquad, so its skirts are 12 dB/octave and a resonance above 10
   narrows the passband audibly.
6. **The shifter's latency is engaged, not constant**: 0 or 50 ms, so engaging it changes the
   host's delay compensation, and the wet arrives up to 50 ms either side of the dry.
7. **The memory budget is the only refusal.** A format inside the ceiling whose allocation still
   throws has no failure channel beyond the adapter's assert, and no measured cost refuses a
   patch; S11's figures are what a cost model would start from.
8. **The preset document still has one mode.** `mode` gained no `modern` value (D10), so the
   version is what gates a future Modern-only field.
9. **Classic mode's Phase 3 limitations are unchanged**: 509 unread preset values, nine
   deviations and no hardware comparison (`Phase-3-Completion-Report.md`).

## 10. Acceptance criteria

Against the phase plan's list:

- **Modern graphs validate before activation** - Met for every graph the code publishes: the
  pool's build and publish paths and `validateTopology()` refuse an invalid set. A document's
  set reaches the graph at creation (S12a), and since S12b the adapter activates a new graph
  while audio plays when the position crosses between ends whose sets differ.
- **Invalid graphs fail safely with useful diagnostics** - Met: `validateTopology()` returns a
  `GraphError` naming the rule - nothing present, cross feedback without two delays, modulation
  without a delay - and a refused publish leaves the running graph in place.
- **Modulation matrix routing is deterministic and tested** - Met: one cell, sums, clamps,
  morph fade, and a configuration carrying cells (S4).
- **Pitch/reverb latency is correctly reported** - Met: 0 or 50 ms from the engine, published on
  the right thread; the reverb adds none.
- **The maximum supported graph stays within the documented CPU and memory budget** - Met on
  memory (inside both ceilings with 1.0 and 2.0 MiB left) and measured on CPU (3.43x real time
  in Release at 192 kHz stereo); timing is recorded, not asserted, because this host's spread is
  15%.
- **Randomized presets remain valid and safe** - Met: draws are inside every range, topologies
  are valid, loop limits hold, and 32 drawn patches at the ceiling stay finite and
  allocation-free.
- **The preset schema is versioned and portable** - Met: version 9, whole-document validation,
  migrations from every earlier version as a value or a default.
- **Audio-thread allocation tests pass** - Met: engine, morph, crossfade (an aligned change
  through its ring included), matrix and the stress cases report zero allocations after
  `prepare()`.

## 11. What needs a person

1. **Approval of this phase**, on the basis below.
2. **D5's listening comparison**, by running `listening/D5/README.md` and writing the verdict;
   either answer is a small commit.
3. **A listening judgement of the reverb** if one is wanted, per D6 - not blocking, since the
   network was chosen in-house.
4. **A decision on whether randomization belongs in the UI.** A graph transition's does now:
   S13's chooser edits the sets S12b fades between, so editing the end the position plays starts
   one; no control draws a randomized patch yet.
5. **Phase 3's open items**, unchanged: the 512 preset values, a unit, and the hardware
   comparisons.

## 12. Recommendation

Modern mode is ready to be used and measured: every task is implemented or decided, the
budgets hold, the state and schema are versioned, and the cost at the ceiling is known. It is
not yet ready to be described as sonically judged, and two things are named rather than
implied - the shifter's listening verdict and the ear on the graph transition. Neither is
missing code: the transition is wired and checked, and what remains is someone saying whether
it sounds right.

Approval is requested on that basis: **Phase 4 complete for everything a document and a check
can settle, with the shifter's verdict and the transition's ear open and listed above.**

## 13. Reproducing this report

```
cmd //c "$(cygpath -w build/check_build.bat)"
cmd //c "$(cygpath -w build/all_build.bat)"
build/src/Tests/DelayTests/DelayTest.exe
build/adapter/MorphFXRegisterCheck_artefacts/Debug/MorphFXRegisterCheck.exe
build/adapter/MorphFXProgramCheck_artefacts/Debug/MorphFXProgramCheck.exe
build/adapter/MorphFXPresetCheck_artefacts/Debug/MorphFXPresetCheck.exe
build/adapter/MorphFXHostCheck_artefacts/Debug/MorphFXHostCheck.exe \
    build/adapter/MorphFX_artefacts/Debug/VST3/MorphFX.vst3
build/src/Tests/Benchmark/MorphFXBenchmark.exe
```

The host check needs the built `.vst3` as its argument; the others take none. The CPU table's
Release row needs a Release configure of the same tree
(`cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release`), and the Debug figures come
from the build the checks run in. Every figure here is machine- and build-specific, as each
slice record says.
