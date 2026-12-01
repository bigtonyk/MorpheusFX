# MorphFX — Phase 1 Completion Report

**Phase:** 1 — DSP Foundation
**Status:** Complete, including the Phase 1.5 follow-up (parameter system, smoothing,
thread-safe handoff — §14) and the two former test gaps (§15). Awaiting approval
before Phase 2.
**Date:** 2026-11-25
**Commits:** `c80ec42..d5549eb` (4 commits) on `master`, not pushed, plus the
uncommitted Phase 1.5 work in §14.

---

## 1. Summary

Phase 1 delivers a host-independent C++20 DSP library (`MorphFXCore`), a unit-test
binary (`DelayTest`) and an offline CPU benchmark (`MorphFXBenchmark`).

At the start of the work the Phase 1 sources did not compile, the CMake graph
referenced files and targets that did not exist, and the test target contained two
`main()` functions calling an API that had never been written. The phase now ends
with a clean configure, a clean Debug and Release build, 14 passing checks, a
measured zero-allocation audio path, and a recorded CPU baseline.

The engine processes interleaved float32 audio through two delay paths with bounded
self and cross feedback, a per-channel resonant biquad, a linearly interpolating
delay read, and an LFO that modulates delay time from its own buffer.

---

## 2. Build environment (verified)

| Item | Value |
| --- | --- |
| OS | Microsoft Windows 10 Pro, build 19045 (x64) |
| CPU | Intel Core i7-6600U @ 2.60 GHz, 4 logical processors |
| Compiler | MSVC 19.50.35728.0 (toolset 14.50.35717) |
| CMake | 4.2.3-msvc3 (shipped with Visual Studio 18 BuildTools) |
| Generator | Ninja |
| C++ standard | C++20, extensions off |
| Repository | `C:\Development\MorpheusFX`, branch `master` |

CMake is **not on `PATH`** on this machine; it lives under the VS BuildTools
installation. The commands in §4 assume `cmake` resolves, which requires either
adding that directory to `PATH` or invoking it by full path.

---

## 3. Files added and changed

22 files changed, +1603 / −517 across four commits.

| Commit | Scope |
| --- | --- |
| `ccd31aa` build: repair the CMake graph and Phase 1 compile errors | Root/`src/Core`/`src/Tests` `CMakeLists.txt`, removal of the orphan `src/Dsp/*` stubs, `.gitignore`, `src/Core/MathConstants.h`, compile fixes in `LFO.cpp` |
| `169b68e` core: give the engine a real delay signal path | `DelayLine.{h,cpp}`, `Filter.{h,cpp}`, `CoreEngine.{h,cpp}` rewritten |
| `c05af90` tests: replace the stale delay tests with behavioural coverage | `src/Tests/DelayTests/*` rewritten, new `TestSupport.h` |
| `d5549eb` tests: add allocation instrumentation and a CPU benchmark | `AllocationProbe.{h,cpp}`, `src/Tests/Benchmark/*`, test-probe wiring |

---

## 4. Build commands and results

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
```

Configure result (exit 0):

```text
-- The CXX compiler identification is MSVC 19.50.35728.0
-- Check for working CXX compiler: .../MSVC/14.50.35717/bin/Hostx64/x64/cl.exe - skipped
-- Detecting CXX compile features - done
-- Configuring done (3.0s)
-- Generating done (0.1s)
-- Build files have been written to: C:/Development/MorpheusFX/build
configure_exit=0
```

Build result (exit 0, no warnings emitted):

```text
[1/11] Building CXX object src\Core\CMakeFiles\MorphFXCore.dir\DelayLine.cpp.obj
...
[6/11] Linking CXX static library src\Core\MorphFXCore.lib
...
[9/11] Linking CXX executable src\Tests\DelayTests\DelayTest.exe
...
[11/11] Linking CXX executable src\Tests\Benchmark\MorphFXBenchmark.exe
build_exit=0
```

Release configuration, which is what the CPU figures in §7 use:

```bat
cmake -S . -B build\release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build\release
```

Result: configure exit 0, build exit 0, 11/11 steps.

Artifacts: `build\src\Core\MorphFXCore.lib`,
`build\src\Tests\DelayTests\DelayTest.exe`,
`build\src\Tests\Benchmark\MorphFXBenchmark.exe`.

`build/` is gitignored.

---

## 5. Test commands and results

```bat
build\src\Tests\DelayTests\DelayTest.exe
```

Exit code 0. Verbatim output:

```text
MorphFX DSP tests

[PASS] delay line: silence in, silence out
[PASS] delay line: impulse peak at 4410 (expected 4410)
[PASS] delay line: delay time set and clamped
[PASS] delay line: reconfigure to 96 kHz -> peak at 9600 (expected 9600)
[PASS] filter: stereo channels keep independent state
[PASS] filter: mono processing in bounds
[PASS] delay line: 8 blocks of full-scale input stay finite
[PASS] engine: LFO leaves the audio buffer alone
[PASS] engine: delayed impulse at 4410 (expected ~4410)
[PASS] engine: morph position 1.0 selects path B at 2205
[PASS] engine: stereo channels stay independent
[PASS] engine: maximum feedback stays bounded (max |out| = 0.844973)
[PASS] engine: self and cross feedback produce decaying tails
[PASS] engine: process() made 0 allocations over 64 blocks

ALL TESTS PASSED
test_exit=0
```

This is the Phase 1 gate run. The suite has since grown to 60 checks (§14, §15, the
Phase 2 morph and topology tests and the graph state handoff tests);
these 14 are unchanged and still pass.

The target is also registered with CTest (`add_test(NAME DelayTest ...)`), so
`ctest --test-dir build` runs the same binary.

What each check establishes:

| Check | Proves |
| --- | --- |
| Silence in / silence out | No DC offset or self-oscillation from a zero input |
| Impulse peak at 4410 | 100 ms at 44.1 kHz lands on the correct sample, ±0 |
| Delay clamped | Requests outside 0…maxDelayMs are bounded, not accepted verbatim |
| Reconfigure to 96 kHz | Sample-rate change reallocates and preserves 100 ms (peak at 9600) |
| Filter stereo state | Per-channel state; no bleed between channels |
| Filter mono in bounds | Mono buffers are not read as interleaved stereo |
| Full-scale stays finite | No NaN/Inf over 8 blocks of alternating ±1.0 |
| LFO leaves audio alone | The LFO writes its own buffer, not the output (old bug) |
| Engine impulse at 4410 | End-to-end path A timing through mixing and filtering |
| Morph 1.0 selects path B | Morph crossfade actually routes to path B (2205 at 50 ms) |
| Stereo independent | An impulse on the right leaves the left channel at exactly zero |
| Feedback bounded | Gains clamped; 200 000 frames of maximal feedback stay finite and ≤ 4.0 |
| Feedback tails | Self feedback and cross feedback both recirculate; no feedback does not |
| Zero allocations | No heap traffic inside `process()` (§6) |

The tests use a `CHECK`/`CHECK_NEAR` harness rather than `assert`, so they still
evaluate and report in a Release build.

---

## 6. Real-time safety evidence

### 6.1 Allocation instrumentation

`src/Tests/DelayTests/AllocationProbe.cpp` replaces the global `operator new`,
`operator new[]`, `operator delete` and `operator delete[]` with counting wrappers
that only count while the probe is armed. The library's nothrow and sized forms
forward to these, so no extra overloads are needed. Over-aligned allocation
(`align_val_t`) is not tracked; nothing in the engine is over-aligned today.

The test arms the probe twice:

1. Around a deliberate `new float[64] / delete[]` — this must report at least one
   allocation, otherwise the probe itself is broken and the zero result is vacuous.
2. Around 64 consecutive `process()` calls on a stereo engine running 60 ms / 180 ms
   delays, self feedback 0.4/0.3, cross feedback 0.2, LFO at 1.5 Hz with 8 ms depth,
   and a 12 kHz filter.

Result: **0 allocations over 64 blocks** (32 768 frames). Buffers and all engine
memory are prepared by `create()`/`prepare()` before the probe is armed.

### 6.2 Why `process()` is allocation-free by construction

- `prepare()` sizes `m_modBuffer` and both delay buffers; `process()` only reads and
  writes them.
- `process()` chunks the host block into `min(remaining, m_blockSize)` slices, so no
  scratch buffer ever needs to grow.
- Frame scratch inside the loop is a fixed `float[2]` on the stack, not a container.
- No locks, no I/O, no logging, no string formatting, no exceptions, no graph
  creation.
- Per-sample work is bounded: two interpolated reads, two writes, one biquad, one
  clamp.

Gaps in this evidence: the probe measures allocation only, not blocking locks or
syscalls, and it covers one configuration. See §11.

---

## 7. CPU baseline

```bat
build\release\src\Tests\Benchmark\MorphFXBenchmark.exe
```

Each case runs 32 warm-up blocks then 500 blocks of 512 frames; buffers are
allocated outside the timed region. The engine configuration is 120 ms / 340 ms
delays, self feedback 0.6/0.5, cross feedback 0.2, 18 kHz filter, 2 Hz LFO at 5 ms
depth, morph position 0.5.

Intel Core i7-6600U @ 2.60 GHz, 4 logical processors, Release (MSVC 19.50, `/O2`):

| Case | frames/s | ns/frame | × realtime |
| --- | --- | --- | --- |
| mono 44.1 kHz | 6 156 836 | 162.42 | 140× |
| stereo 48 kHz | 4 482 884 | 223.07 | 93× |
| stereo 96 kHz | 4 720 312 | 211.85 | 49× |

**Variance warning.** These figures are not stable to better than roughly 25% on
this machine. An identical earlier run of the same configuration measured
8 016 082 frames/s for mono 44.1 kHz (182×), against 6 156 836 (140×) above; the
stereo cases moved by < 6%. The host is a 15 W mobile CPU, so thermal state and
background load dominate. Treat any single run as indicative only; a release
baseline should be a median of at least five runs at a fixed power plan.

For reference, the Debug configuration (`/Od`, checked build) measured 1 648 617
frames/s mono (37×) and 970 366 frames/s stereo 96 kHz (10×). Debug numbers are not
a performance statement.

Interpretation: cost is dominated by fixed per-sample work (two interpolated delay
reads, two writes, one biquad), so throughput in frames/s is roughly flat across
cases and the realtime factor scales inversely with sample rate — 140× at 44.1 kHz
against 49× at 96 kHz is the same work per frame. There is no evidence of a
bottleneck requiring optimisation, and per the architecture no SIMD work is
justified yet.

### 7.1 Dual-graph topology transition (Phase 2)

The benchmark also measures the topology transition: the same engine
configuration, stereo 48 kHz, 512-frame blocks, nine interleaved passes of 500
blocks per case, median reported. Cases are interleaved because sequential runs
attribute this host's drift to whichever case ran last; each case also prints
its slowest and fastest pass.

| Case | ns/frame (median) | min–max | × single graph |
| --- | --- | --- | --- |
| single graph | 219.66 | 201.99–304.01 | 1.00 |
| two graphs, unmixed | 444.67 | 404.84–505.01 | 2.02 |
| crossfade, static mix | 467.99 | 442.52–497.04 | 2.13 |
| crossfade, moving | 475.74 | 449.07–923.23 | 2.17 |
| swap fallback, moving | 232.25 | 195.98–319.17 | 1.06 |

`equalPowerGains()` — one `cos` and one `sin` at a mid-range mix — measured
44.9 ns per call, median of nine passes.

Interpretation:

- Running two graphs costs 2.02× one graph, as expected when the same per-frame
  work is done twice.
- The equal-power mix adds 23.32 ns/frame, 5.0% of the crossfade. That figure
  moved between 23 and 50 ns/frame across runs, which brackets the standalone
  cost of the `cos`/`sin` pair (42–49 ns): the mix is the trig plus one multiply
  and one add per channel, and on this host the trig is not separable from the
  rest of the per-frame loop noise.
- A move is not measurably more expensive than a static mix (+7.76 ns/frame, well
  inside the noise). Gains are evaluated per sample either way, so the per-sample
  `advanceMix()` is a compare and an add on top of work already being done.
- The swap fallback now uses a linear envelope instead of a per-frame `cos`, and
  costs 1.06× one graph: 232 ns/frame against 219, down from 247–250 ns/frame
  (1.14–1.19×) with the trig. The saving is ~15 ns/frame, which is about what one
  `cos` call costs. The remaining ~13 ns/frame is the per-sample envelope loop
  itself (advance, compare, multiply), not trig.

The dual/single ratio varied across six runs: 2.05×, 2.25×, 2.39×, 2.26×, 2.28×,
2.13×. A budget is a ceiling, so `kDualGraphCostRatio` uses the top of that
range, 2.40.

**Re-measured after the atomic move handoff.** The mix, target and step became
atomic in `3dac1c2`, so the transition cases were measured again. Comparing runs
from different sessions is not enough here — the single-graph case alone moved
between 219 and 338 ns/frame across sessions with no change to its code — so the
pre-atomic commit (`5006611`) was built in a worktree and the two binaries were
run alternately in one session, three pairs, medians of nine interleaved passes
each:

| Case (× single graph) | 5006611, pre-atomic | 3dac1c2, post-atomic |
| --- | --- | --- |
| two graphs, unmixed | 2.048 | 2.025 |
| crossfade, static mix | 2.158 | 2.198 |
| crossfade, moving | 2.131 | 2.262 |
| swap fallback, moving | 1.046 | 1.028 |

The per-pair deltas do not keep their sign: the static mix moved +1.9%, −7.3% and
+4.9% across the three pairs, the moving case +8.1%, −10.7% and +7.5%, and the
swap −1.7% on the medians while its individual pairs went either way. The
single-graph case, which this change cannot affect, came out 5% *faster* between
the two medians. The crossfade-over-two-graphs overhead went negative in one
post-change run (26.6, 55.9, 22.8 ns/frame before; −27.1, 47.5, 61.4 after),
which is only reachable if that difference is smaller than the noise it is
measured against.

So the honest reading is that **the change is too small to resolve on this host.**
That is the expected outcome — the dual path gains one relaxed load and one
relaxed store per sample, which are plain `mov`s on x86, plus one load and an
exchange per block — and it is not a claim that the atomics are free, only that
they sit under this benchmark's resolution. No figure in the table above needed
changing, and the dual/single ratio stayed inside the 2.05–2.37 band that
`kDualGraphCostRatio` is set from (2.40), so the budget note stands as written.

**Budget policy** (`GraphCrossfade.h`). `TransitionBudget::maxGraphEquivalents`
states what a transition may cost in units of one graph, default 2.5, which
allows the crossfade. `chooseTransitionMode()` returns the crossfade when the
budget covers `kDualGraphCostRatio` and the swap otherwise; a NaN or zero budget
takes the swap, because failing toward half the CPU is the safe direction.
`startTransition(target, ms, budget)` applies that choice. The fallback is cheaper
but not free: the incoming graph starts cold, having not been fed, and the
transition passes through silence at the midpoint. That dip is the documented
trade for halving the cost.

---

## 8. Acceptance criteria

| Criterion (Phase-1 doc) | Status | Evidence |
| --- | --- | --- |
| Clean build from documented commands | Pass | §4, configure and build exit 0 in Debug and Release |
| Unit tests pass | Pass | §5 and §15, 26/26, exit 0 in Debug and Release |
| Mono/stereo processing behaves as documented | Pass | Filter stereo/mono checks, engine stereo isolation |
| Delay impulse timing within stated tolerance | Pass | Peak at sample 4410 (44.1 kHz) and 9600 (96 kHz), exact |
| Feedback bounded under worst-case tests | Pass | 200 000 frames, max &#124;out&#124; 0.845, finite, clamped |
| LFO frequency and phase tests pass | Pass | All three shapes sine-aligned and checked at the quarter points; rate within 0.01% at 44.1/48/88.2/96/192 kHz (§15) |
| Parameter smoothing avoids discontinuities | Pass | Per-parameter linear ramps; ramp length, slew bound and retarget are tested (§14) |
| Works across supported sample rates and variable blocks | Pass | 100 ms echo onset exact at 44.1/48/88.2/96/192 kHz, including a re-prepare to 192 kHz, plus variable blocks in one call and in slices (§15) |
| Allocation instrumentation shows none in `process()` | Pass | §6, 0 over 64 blocks with a probe self-check |
| CPU baseline recorded on identified hardware | Pass | §7, with the variance caveat |
| No audio-framework dependency in the core library | Pass | `MorphFXCore` links no JUCE/VST3/host code |

---

## 9. Phase 1 task coverage

Against the twelve tasks in `phases/Phase-1-DSP-Foundation.md`:

| # | Task | Status |
| --- | --- | --- |
| 1 | CMake targets for core library and tests | Done |
| 2 | Engine lifecycle create/prepare/process/reset/release | Done |
| 3 | Audio buffer layout and channel behaviour | Partial — interleaved float32 documented in headers; no `BufferLayout` module |
| 4 | Stable parameter IDs and parameter metadata | Done — 11 stable ids, metadata table, normalisation (§14) |
| 5 | Delay line with bounded memory and documented interpolation | Done — linear interpolation, 2 s maximum |
| 6 | Two independent delay paths | Done |
| 7 | Bounded feedback and stereo cross-feedback | Done — self and cross, clamped |
| 8 | Initial LFO and basic filter module | Done — LFO drives delay-A time; one biquad |
| 9 | Parameter smoothing utilities | Done — per-parameter linear ramps (§14) |
| 10 | Offline test host/renderer | **Not done** — verification is in-memory, no file I/O |
| 11 | Unit tests and repeatable performance benchmark | Done |
| 12 | Document build and test commands | Done — this report |

Tasks 4 and 9 were the prerequisites for Phase 2 work (automation, state, click-free
morphing); they were closed in the Phase 1.5 pass (§14).

---

## 10. Architecture deviations

| Deviation | Reason |
| --- | --- |
| Core modules live in `src/Core/` rather than `src/DSP/<Module>/` (`Architecture.md` §5) | The Phase 1 tree had the real sources in `src/Core` and duplicate, unbuildable stubs under `src/Dsp`. One home per module was required, so the stubs were deleted. Splitting into `src/DSP` is a mechanical move to do when modules multiply. |
| No effect graph; the two paths are hard-wired in the engine | Phase 1 explicitly forbids an arbitrary graph engine ("Do not add an arbitrary graph engine in this phase"). |
| `DelayLine` outputs the wet signal only; dry/wet mixing lives in the engine | Separating the module from the mix policy is what makes the delay timing testable to the sample, and it keeps the module reusable for multi-tap and modulated use in later phases. |
| `DelayLine` enforces a one-sample minimum delay | A frame cannot be read in the same sample it is written; this keeps the read causal without a special case at 0 ms. |
| Feedback ceilings hard-coded (0.9 per gain, &#124;self&#124;+&#124;cross&#124; ≤ 0.95, output clamp 4.0) | The Phase 1 spec requires bounded feedback and output protection; making them parameters belongs with the parameter system (task 4). |
| Test executable is `DelayTest`, not `DspTestHost`; no `Benchmark --report=csv` | The Phase 0 document's command list described targets that were never created. The names here match what exists; `docs/Phase-0-Assessment.md` was corrected against the tree in the Phase 1.5 pass (§14). |
| New public API: `setFeedbackA/B`, `setCrossFeedback`, `setModulationDepth`, `Filter::setChannels`, channel-count arguments on `initialize()` | Required by the acceptance criteria (bounded feedback, channel handling, LFO routed to something); no API existed for them. |
| `src/Core/MathConstants.h` added | MSVC does not expose `M_PI` from `<cmath>` without `_USE_MATH_DEFINES`; a `constexpr` constant is portable and keeps the formulas unchanged. |

---

## 11. Known limitations

1. **The filter is always in the chain.** There is no bypass; the default cutoff is
   1 kHz, so tests set it explicitly.
2. **Linear interpolation only, no dual-head delay transition.** Delay time is now
   ramped, which bounds the artefact, but a fast change sweeps (Doppler) rather than
   crossfading between two read heads.
3. **No denormal handling** on long decaying tails or feedback paths.
4. **`DelayLine::reconfigure()` allocates.** It is a prepare-time call only and is
   documented as such; calling it from the audio thread would be a defect.
5. **Channel count is capped at 2** (`kMaxChannels`). Surround layouts are
   unsupported and silently clamped.
6. **No offline audio-file test host.** Verification is in-memory; no reference
   recordings are processed.
7. **CPU figures are noisy on this host** (§7).

---

## 12. Recommendation for Phase 2

The Phase 2 document requires "verify Phase 1 acceptance and approval" before
starting. The two items that were prerequisites rather than nice-to-haves — the
parameter system with smoothing (tasks 4 and 9) and a safe control/audio handoff —
were closed in the Phase 1.5 pass (§14). Phase 2 automation and morph interpolation
can therefore be built on `ParameterId` and `setParameter()` instead of named setters,
and no automation write shares a plain `float` with the audio thread.

The two remaining test gaps from the Phase 1 gate — LFO rate/phase and block-size
chunking — were closed afterwards (§15).

Phase 2 can then proceed as planned: A/B configuration representation, timed and
manual morph with curves and reversal, topology-transition prototype, and the thin
JUCE VST3 adapter with host automation and state recall. The Phase 2 preflight still
requires verifying JUCE licensing and VST3 SDK availability and naming one host to
test in, none of which has been checked yet.

**Recommendation:** approve Phase 1 including Phase 1.5, then begin Phase 2 with the
VST3 preflight. Note that the parameter ids are now a public contract: state files,
presets and automation must be persisted by id, never by name or array index.

---

## 13. Reproducing this report

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
build\src\Tests\DelayTests\DelayTest.exe

cmake -S . -B build\release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build\release
build\release\src\Tests\Benchmark\MorphFXBenchmark.exe
```

Expected: configure and build exit 0; `ALL TESTS PASSED` with `test_exit=0`; a
three-case benchmark table. Figures will differ from §7 on other hardware.

---

## 14. Phase 1.5: parameters, smoothing and thread-safe handoff

Uncommitted work that closes Phase 1 tasks 4 and 9 and the original limitation 3
(unsynchronised control/audio handoff).

### 14.1 New sources

| File | Role |
| --- | --- |
| `src/Core/Parameter.h` | `ParameterId`, `ParameterInfo`, clamping and normalisation declarations |
| `src/Core/Parameter.cpp` | Metadata table with compile-time validation of ids, names and ranges |
| `src/Core/SmoothedValue.h` | Real-time-safe linear ramp (`setTarget`, `next`, `advance`, `snapToTarget`) |
| `src/Core/CoreEngine.*` | Atomic parameter targets, per-parameter smoothers, parameter API |
| `src/Tests/DelayTests/ParameterTest.cpp` | The nine focused tests in §14.5 |

### 14.2 Parameter table

Twelve parameters, addressed by explicit numeric id. The ids are a public contract:
state, presets and automation persist them, so they are never renumbered; id 11 was
appended for the Phase 2 morph duration.

| Id | Name | Unit | Range | Default | Smoothing | Morph interpolation |
| --- | --- | --- | --- | --- | --- | --- |
| 0 | `delayTimeA` | ms | 0…2000 | 0 | 20 ms | linear |
| 1 | `delayTimeB` | ms | 0…2000 | 0 | 20 ms | linear |
| 2 | `feedbackA` | — | −0.9…0.9 | 0 | 20 ms | linear |
| 3 | `feedbackB` | — | −0.9…0.9 | 0 | 20 ms | linear |
| 4 | `crossFeedback` | — | −0.9…0.9 | 0 | 20 ms | linear |
| 5 | `lfoFrequency` | Hz | 0.01…20 | 0.5 | 50 ms | logarithmic |
| 6 | `lfoDepth` | ms | 0…2000 | 0 | 20 ms | linear |
| 7 | `filterCutoff` | Hz | 20…20000 | 1000 | 20 ms | logarithmic |
| 8 | `filterResonance` | — | 0.5…20 | 1 | 20 ms | logarithmic |
| 9 | `morphPosition` | — | 0…1 | 0 | 30 ms | none (controller-owned) |
| 10 | `morphCurve` | — | 0…1 | 0.5 | 20 ms | none (controller-owned) |
| 11 | `morphDuration` | ms | 1…30000 | 1000 | 20 ms | none (controller-owned) |

The table is validated at compile time (`consteval` checks plus `static_assert`): every
entry's id must equal its slot, names must be unique and non-empty, ranges must be
well-formed, defaults must sit inside their range, and a logarithmic policy requires a
positive minimum (a ratio cannot interpolate from zero).

### 14.3 Threading model

- **Control thread:** `setParameter(id, value)` clamps to the range (non-finite input
  falls back to the default) and performs one `std::atomic<float>` store with
  `memory_order_release`. It allocates nothing.
- **Audio thread:** `process()` takes one `memory_order_acquire` load per parameter per
  block, then moves towards the target through that parameter's ramp. All smoother
  state is owned by the audio thread; no plain `float` is shared between threads.
- **Ramp:** linear, one step per sample, spanning `smoothingMs` (from the metadata).
  Retargeting mid-ramp restarts from the current value, so the slope stays continuous.
  Delay, feedback, morph and LFO depth are applied per sample; cutoff and resonance
  refresh biquad coefficients every `kControlBlockFrames` (32) frames; the LFO rate is
  a phase step and is applied once per block.
- **Feedback safety:** the joint limit `|self| + |cross| ≤ 0.95` is applied when a
  feedback target is stored *and* re-applied per sample on the smoothed values, so no
  point on a ramp can pass through an unsafe gain combination. The tests confirm the
  loop gain peaks at exactly 0.95 during a simultaneous ramp.
- **Initial state:** values set before the first block are configuration, not live
  changes, so they are snapped rather than ramped. This is what keeps the impulse
  timing tests exact (peak at 4410 / 9600). `prepare()` and `reset()` also re-arm the
  ramps at the current targets.

### 14.4 API

```cpp
engine.setParameter(ParameterId::MorphPosition, 0.75f); // any thread, lock-free
engine.getParameter(ParameterId::MorphPosition);        // target (control view)
engine.getSmoothedParameter(ParameterId::MorphPosition); // audio value (diagnostics)

const ParameterInfo* info = getParameterInfo(ParameterId::FilterCutoffHz);
float unit = normaliseParameter(ParameterId::FilterCutoffHz, 8000.0f);
```

The existing named setters and getters (`setDelayTimeA`, `setMorphPosition`, …) are now
thin wrappers over this layer, so existing callers keep exact behaviour.

### 14.5 Tests added

| Test | Proves |
| --- | --- |
| Metadata | 11 ids, id equals slot, unique non-empty names, well-formed ranges, `Count` rejected |
| Normalisation | Normalised mid-point is 0.5 and the round trip returns the original |
| Clamping / NaN / unknown ids | Range clamping, NaN falls back to the default, unknown id returns false |
| `SmoothedValue` ramp | Zero smoothing steps, 441-sample ramp is monotonic, bounded slew, no overshoot, retarget mid-ramp |
| Engine ramp | A live morph change ramps over 1323 samples and lands exactly on the target |
| Feedback ramp | `|self| + |cross|` never exceeds 0.95 while both gains ramp |
| Prepare / reset | Parameter values survive `prepare()` and `reset()` and are used immediately |
| `setParameter` allocations | 22 parameter updates allocate nothing |
| Concurrent writer | 512 blocks processed while a writer thread made ~300 000 parameter updates: output finite and inside the clamp |

### 14.6 Results

```text
Debug:   ALL TESTS PASSED, test_exit=0
Release: ALL TESTS PASSED, release_test_exit=0
23 checks (14 from Phase 1, 9 from Phase 1.5)
```

Release benchmark after the parameter layer, two consecutive runs:

| Case | Run 1 frames/s | Run 1 ×RT | Run 2 frames/s | Run 2 ×RT |
| --- | --- | --- | --- | --- |
| mono 44.1 kHz | 7 087 722 | 161× | 7 997 776 | 181× |
| stereo 48 kHz | 4 571 306 | 95× | 4 998 438 | 104× |
| stereo 96 kHz | 4 998 702 | 52× | 4 930 349 | 51× |

These sit inside the run-to-run spread of the §7 figures (140–182× mono), so the
per-sample smoothing and control-block coefficient refreshes show no measurable cost at
this measurement resolution. The §7 caveat still applies: a real baseline needs a
median of five runs at a fixed power plan.

### 14.7 Remaining gaps in this area

- The concurrent-writer test is a stress and invariant test, not a race detector. It
  cannot prove the absence of a race; running the suite under ThreadSanitizer (or
  Helgrind) on a POSIX build is still worth doing before host integration.
- LFO rate smoothing resolves once per block because the rate is part of the phase
  step, so a rate ramp is coarser than the per-sample ramps. The tested trajectories
  cover the per-sample parameters.
- Parameter smoothing is applied to the engine's own parameters only; there is no
  smoothing for morph-curve interpolation, which does not affect the signal yet.

---

## 15. Test gaps closed

The two coverage gaps the Phase 1 gate left open are now tested.

| Test | Location | What it establishes |
| --- | --- | --- |
| `test_lfo_rate_and_phase` | `DelayLineTest.cpp` | Sine and triangle both hit 0, +1, 0 and −1 at the start and quarter points; the square is +1 through the sine's positive half and flips at the half period; `setPhase` starts the sine at its peak and reaches zero a quarter period later; 5 Hz measures within 0.01% from crossing intervals at 44.1, 48, 88.2, 96 and 192 kHz; triangle and square reach full scale with half-period intervals within 2 samples |
| `test_engine_processes_blocks_larger_than_prepared` | `main_DelayTest.cpp` | A 1000-frame call on a 256-frame prepared size is bit-identical to the same audio in 97-frame slices (max difference 0), with delays short enough that the window contains echoes and a guard that the reference output is not silent; an impulse through one 8192-frame call peaks at sample 4410; the chunked call allocates nothing |
| `test_engine_timing_across_supported_sample_rates` | `main_DelayTest.cpp` | A 100 ms echo starts on exactly sample rate/10 at 44.1, 48, 88.2, 96 and 192 kHz; an engine re-prepared from 44.1 to 192 kHz keeps the delay and lands at 19200; block splitting at 192 kHz (128-frame prepared size, 1000-frame call) is bit-identical to 61-frame slices |

An earlier revision of this section recorded the triangle and square as inverted
relative to the sine. Only the triangle was: it started at +1, a quarter cycle ahead of
the sine. The square was already riding the sine's sign (+1 through the first half), so
it kept its shape and gained an explicit phase assertion instead. The triangle is now
sine-aligned in `LFO.cpp`, and the phase accumulator is double precision, which removed
the measured 3 mrad per second drift.

Review of these tests found one that was vacuous: the block-splitting test originally
used 30 ms and 70 ms delays, but its window is only 1000 frames (22.7 ms), so neither
engine could emit an echo and the "max difference 0" comparison was silence against
silence. It now uses 5 ms and 10 ms delays and asserts the reference output has signal
before comparing, and the engine configuration lambda checks `create()`.

Results: **26 checks pass in Debug and Release** (`test_exit=0`, `release_test_exit=0`).

Notes on the tolerances, all measured rather than assumed:

- Rate is measured from crossing *intervals* rather than by counting crossings in a
  fixed window, because the window edges can cost a whole crossing (a 4 s window at
  5 Hz reported 4.75 Hz that way).
- With the double-precision accumulator the drift is gone: the measured worst case over
  the five rates is under 0.001% on frequency and 1 sample on the triangle/square
  half-period. The tests allow 0.01% and 2 samples, which now sits close to the
  measurement's own sampling quantisation (one sample per crossing interval) rather than
  to any oscillator error.
- A quarter-cycle phase offset is verified after 1024 samples rather than at sample 1,
  because `sin(π/2 + one step)` rounds to exactly 1.0 in float32.
- The delay timing is measured from the **echo onset** (the first non-zero sample),
  which is exact at every rate. The peak is allowed ±2 samples because the 20 kHz
  low-pass sits lower relative to Nyquist at high rates, so its impulse-response peak
  can land a sample or two after the onset: at 88.2, 96 and 192 kHz the peak lags while
  the onset stays on sample rate/10. That is filter group delay, not delay-line error,
  and the two are now measured separately.

---

## 16. Phase 2: graph state initialisation and retirement

Task 9. A graph change is three separate acts, and only the middle one touches the
audio thread:

1. **Build**, on the control thread. `GraphStateHandoff::beginBuild()` hands out a
   slot that is not active, published or already being built, and allocates its
   engine for the pool's format. `PreparedGraph::configure()` validates the
   topology (an invalid description writes nothing) and writes a
   `MorphConfiguration` into it. Everything that allocates happens here.
2. **Publish and adopt.** `publish()` offers the finished graph through a
   single-entry mailbox; `acquire()` is the audio thread's one call, made at a
   block boundary, and returns the graph to use for that block. If nothing was
   published it does no work beyond one atomic load and returns `nullptr`, so an
   unchanged block pays nothing.
3. **Retire**, on the control thread. `reclaim()` takes the graph the audio thread
   stopped using, frees its memory, clears its configuration and hands the empty
   slot back to `beginBuild()`.

`GraphStateHandoff` holds two slots — the graph being run and the graph being
built — so a swap never needs a third, and a publish queued behind an unretired
graph is refused rather than allowed to grow the pool. Only one build is in
flight at a time: `beginBuild()` refuses while a slot is unpublished, and
`publish()` accepts only the slot `beginBuild()` handed out, so "a slot is handed
out once" and "only pool slots are published" are rules of the API rather than
state to track.

Handoff state is one atomic word holding three 2-bit slot indexes: running,
waiting to be adopted, waiting to be freed. Every transition is a
compare-exchange on the whole word, so no thread can act on a mixture of an old
and a new value:

- `publish()` exchanges the pending field from "none" to the built slot, with
  release ordering, so everything `configure()` wrote is visible before the graph
  is used.
- `acquire()` makes one exchange that sets the new running slot, clears the
  mailbox and records the replaced graph in the same store. There is no instant at
  which a slot is owned by neither side, and the replaced graph is out of the
  audio path the moment the exchange lands.
- `reclaim()` exchanges the replaced field back to "none" and only then frees the
  graph, so the free is ordered after the audio thread's last use.
- `beginBuild()` is one acquire load of that word. It cannot see a stale running
  index, because there is only one index to see.
- The audio thread's per-block fast path is that one load: an unchanged block
  never looks at a pointer it does not already hold.

An earlier revision kept four separate atomics (running, pending, replaced, plus
an epoch bumped on adoption) and had `beginBuild()` re-read a snapshot until the
epoch stopped moving. That was a patch over a real bug: with separate atomics a
reader could see a stale running pointer beside an already cleared mailbox and
conclude that the graph being adopted was free to rebuild. Packing the state
removes that class of bug instead of detecting it, and removes the retry loop,
the fail-closed branch and the epoch with it.

Coverage, and what each test does not prove:

- Adoption is checked for the exact graph and for happening only once (test 1).
  The spare slot after adoption must not be the running one, which is what catches
  a running index recorded against the wrong slot.
- Retirement is checked for identity and emptiness (test 3), for leaving no
  residue (test 4, sample-for-sample rebuild), under concurrency by counting every
  `reclaim()` that handed back a slot which was still prepared, and — the strongest
  of them — by rendering: a retired graph must be inert. That last test feeds the
  same input that produced signal through the engine before retirement, then
  requires the retired engine to leave the output buffer untouched, and checks
  `CoreEngine::isPrepared()` rather than the wrapper's flag. It exists because the
  weaker checks are satisfied by a "fake" retirement that clears the graph's
  prepared flag without calling `CoreEngine::release()`: that mutation passes
  every flag-only check and fails exactly the three engine-level ones, which is
  what makes the distinction worth testing.
- Only the concurrency test's silence check would notice a graph freed while the
  audio thread still holds it, and only when the timing hits.

Mutations confirm which checks carry the protocol: dropping the replaced slot from
the adoption exchange fails 4 checks (tests 3 and 4, plus the concurrency test's
retirement count); leaving the mailbox occupied after adoption fails 15; skipping
the free fails 9; clearing the graph's flag without releasing its engine fails 3;
clearing the crossfade's outgoing graph without freeing it fails 3. All of them
report as failures rather than crashing, after the tests were changed to stop
dereferencing a pointer whose check had just failed.

Measured on the benchmark host: 60 checks pass in Debug and Release. The
concurrency test runs the audio thread until 100 graphs have been published,
failing if any block sees an unprepared slot, an invalid topology or more than 16
consecutive silent blocks (a cold graph is silent while its delay line fills; a
graph freed under the audio thread is silent for ever). It reports 100
publications and 99-100 retirements per run (the graph still active at the end is
never retired) with a longest silent run of 4-8 blocks. The loop is driven by the
publication count rather than a fixed block count, because a fixed count finishes
before the control thread starts in a Release build — a vacuous test that did in
fact pass before the loop was changed.

Determinism: a slot is prepared with `create()` and then `reset()`, and its
configuration is cleared on retirement, so rebuilding a slot with the same
configuration reproduces the earlier render sample for sample. That is asserted
directly rather than assumed — it is the "initialise unmatched modules
deterministically" requirement as far as this engine can express it today.

Tests (7, `GraphStateTest.cpp`): publishes at a block boundary and runs the
configured graph (echo onset at 4410, i.e. the config reached the engine);
invalid, foreign and double publishes refused; the replaced graph is retired and
reused empty; rebuild reproducibility; a retired graph is inert; `acquire()` plus
`process()` make zero allocations; and the concurrent publish/retire run above.

### Wiring the crossfade to the pool

`GraphCrossfade` no longer owns engines or hands them out. Both graphs it renders
are pool slots: `prepare()` builds and publishes the first from a topology and a
`MorphConfiguration`, `beginChange()` builds and publishes the next,
`process()` adopts it at a block boundary, and `collectRetired()` frees the graph
that was faded out. A caller never touches a `CoreEngine`, so the
"hand-configure graphB()" path is gone.

The pool's own rules do most of the sequencing: because it holds two slots,
`beginChange()` is refused until the previous outgoing graph has been retired,
which also means a change can never be adopted in the middle of a fade. Adoption
restarts the fade at 0 — the new graph starts silent and the output stays on the
graph that was already rendering — and the audio thread marks the outgoing graph
free once the pair sits on the incoming one, which is what `collectRetired()`
waits for before calling `reclaim()`.

The new test renders an impulse across a change from a 100 ms path-A graph to a
50 ms path-B graph: the echo sits at 4410 at mix 0 and at 2205 at mix 1 with the
old echo gone, the pool reports the two topologies that were published, a second
change is refused while the first is outstanding, and retirement frees the old
graph and makes its slot reusable. With `reclaim()` emptying that slot, three of
its checks fail — including the one that would otherwise look like a leak.

### The block gate

The audio thread loads the outgoing graph once at the start of a block and writes
through that pointer for the whole block, while `collectRetired()` runs on the
control thread. With only the retirement flag between them, the control thread
could free - and `beginChange()` rebuild - that slot while the block was still
writing into it: silent corruption of a graph that otherwise looks healthy, and
the one gap the concurrency test could only catch by timing luck.

The fix makes the block in flight observable. One word, three states (idle, block
in flight, reclaim running), is the gate:

- `process()` claims it with a single CAS before reading the outgoing pointer and
  releases it at the end of the block. There is nothing to protect when no
  outgoing graph exists, so the steady state touches no atomic at all.
- `collectRetired()` must claim the same word before it frees. When a block holds
  it the call returns false and the graph stays alive, so a caller on a timer
  simply retires on a later callback - at most one block of deferral (about 6 ms
  at 256 frames, 44.1 kHz). Once claimed, the free itself happens while the gate
  is still held, and the outgoing pointer is cleared before the gate is released,
  so a block that starts afterwards finds no graph instead of a freed one. Two
  things follow from freeing under the gate rather than after it: the free does
  not depend on `beginBuild()` refusing to hand out a slot while the replaced one
  is occupied - which would otherwise be the only thing keeping a publish and its
  adoption out of that window - and a `reclaim()` that finds nothing recorded
  leaves the pointer intact instead of losing the graph with nothing pointing at
  it.
- A block that cannot take the gate because a reclaim is running renders the
  incoming graph alone and pins the mix to 1, dropping any pending retarget. That
  is the same output: a reclaim is only permitted once the pair already sits fully
  on the incoming graph. The pin is what stops a concurrent `setMix()` from fading
  toward a graph that is being destroyed.

Cost: one CAS and one release-store per block while an outgoing graph exists, and
nothing on the per-sample path.

`test_crossfade_reclaim_defers_while_a_block_is_in_flight` (14th in
`CrossfadeTest.cpp`) parks a block deliberately with `enterAudioBlock()` instead of
waiting for the timing to line up, then requires: `collectRetired()` returns false;
the graph is still the outgoing one and still prepared; the slot is not reusable
for the next change; an impulse rendered through the parked block with a half mix
requested comes out as the incoming path alone (echo at 2205, nothing at 4410) with
the mix pinned to 1; and, once the gate is released, the same call succeeds, the
graph is unprepared and the slot is reusable. Mutations: dropping the gate claim in
`collectRetired()` fails 6 of its checks; letting `process()` use the outgoing graph
without the gate fails the two blend checks.

A forgotten `collectRetired()` used to have no symptom beyond "changes stop being
accepted": `beginChange()` returns false for several reasons and the caller could
not tell which. `hasRetirableGraph()` says a retirement is due (the outgoing graph
is finished and waiting), and `retirableBlocks()` counts the blocks spent in that
state - a number that keeps climbing is a caller that never runs its timer. The
audio thread increments it on the same rare branch that raises the flag, so the
steady state is untouched.

Nothing in the tree polls either signal, though. `GraphCrossfade` has no caller
outside its tests at this point, and the only trace a forgotten timer left was
`beginChange()` returning false - the same value it returns while a fade is still
running. So the refusal reports itself now: when `beginChange()` declines because a
finished outgoing graph is waiting, it increments `retirementStallReports()` and the
first refusal of a stall writes one line to stderr. The count keeps climbing for as
long as the stall lasts and is reset when the graph is collected, so it carries the
duration a repeated line would have to spell out; the line exists for the caller
that never looks at the counter, and one per episode is enough to be noticed. A refusal while
the fade is still running is not counted, which is what keeps the number meaningful. All of it
is control-thread work: the counter is a plain member written only by `beginChange()`, and the
audio thread neither writes nor reads it - the audio path is unchanged.

The two are not interchangeable. The flag is exact: it asks for a live outgoing
pointer and the finished flag together, and the pointer load is what makes the
answer exact under concurrency. `collectRetired()` and `release()` clear the pointer
before the flag, so a reader between those two stores would otherwise be told a
graph is retirable after it has been freed; requiring a live pointer makes that
leftover read as no. Both terms are load-bearing only in that window, which a
single-threaded caller never reaches: dropping the pointer load leaves the whole
suite passing, so it is documented in the header and at the clear sites rather than
left to look like a check that can be simplified away. A yes/no answer belongs
there rather than on retirableBlocks(). The counter is a diagnostic of duration and is
approximate by construction - the audio thread increments it while the control
thread clears it, so a collect that lands mid-block can leave it at one rather
than zero. It saturates instead of wrapping (a compare-exchange loop on the rare
branch), because a stall that lasts longer than 2^32 blocks should keep reading as
a stall rather than as a retirement that has only just come due. Saturation itself
is not exercised by a test - reaching the cap would take days of audio, and a seam
to force it would put test-only state in the production class. It was spot-checked
once by temporarily lowering the cap to 3: after eight blocks the counter read 3,
not 7, and restoring the cap left the suite passing.

The test drives the rest: nothing is due right after a change, and four blocks
rendered while the pair is still at mix 0 leave the counter at zero. That phase is
there because every other check renders at mix 1, where a count of waiting blocks
and a count of rendered blocks agree - the phase is the only thing that
distinguishes them. Eight blocks at mix 1 later the flag is up and the counter reads
eight, four more blocks and four more refusals take it to twelve, and collecting
clears both and lets the change through. The same refusals count in
`retirementStallReports()`: one after the first stall refusal, five after the four
more, unchanged by the successful publish that follows, and six in the `release()`
episode - while the mid-fade refusal at mix 0 is not counted, which is what
separates a stall from a normal refusal. It also covers the other two reset sites,
though they are not equally strong. `release()`
is a real test: after eight more blocks of waiting the counter is eight and the flag
is up, and releasing must clear both - mutations that drop the counter reset, or the
pointer-and-flag reset, fail 1 and 2 checks. Adoption is not: a change can only be
published while nothing is retirable, so both values are already clear when
`adoptPending()` runs. Its reset is defensive, and removing it leaves the whole
suite passing. The reset is kept - it guards a future publish rule - and both the
reset and the test say so in place: the comment at the reset says the lines are
unreachable today and uncovered, and the test makes no adoption check rather than
one that would pass with the reset deleted. Two such checks used to sit there and
were dropped for that reason. That is recorded here rather than counted as
coverage.

Mutations: removing the increment fails the two count checks; incrementing on every
rendered block instead of only while the retirement is due fails the mix-0 check
(and passed the whole suite before that phase existed); making the flag always
false fails two checks and making it always true fails the other two; dropping the
pointer load from `hasRetirableGraph()` passes everything, because that window needs
a second thread polling during a collect. 60 tests pass in Debug and Release.

### The move handoff

Making the crossfade pool-backed also made it real-time code, and its move state
was still plain floats written by the control thread (`setMix()`, `startTransition()`)
and read per sample by the audio thread. The fix is ownership rather than a lock:
the audio thread owns the position, and the control thread publishes what it wants
as a request.

- `m_mix` is an atomic float with exactly one writer, the audio thread.
  `getMix()` is one relaxed load (a plain `mov` on x86).
- A retarget is `(target, stepPerSample)` packed into one `std::atomic<std::uint64_t>`
  by bit-casting the two floats. Target and step are therefore published and read
  as a single 8-byte value, so a retarget is visible either wholly or not at all —
  mixed pairs are structurally impossible instead of merely unlikely. A step of
  zero is how "jump" is encoded, so there is no separate flag to disagree with.
- The audio thread *claims* the request with `exchange(kNoMove)` at the block
  boundary, which is what makes a request consumable per publication: the same
  target and duration posted twice (the same fade asked for again after another
  change) is two words, whereas comparing against the last applied value would
  silently drop the second. An exchange also leaves nothing stale behind to be
  re-applied after adoption.
- `m_target`, `m_stepPerSample` and `m_moving` are audio-thread only, plain.
  `m_transitioning` (the control view used by `isTransitioning()`) and `m_mode`
  are relaxed atomics, because both are cross-thread by nature.

Cost on the audio path: one relaxed load and one relaxed store per sample (the
same memory traffic as before), one load per block, and the exchange only on a
block that actually has a request. No lock, no fence on the per-sample path, one
`acquire`/`release` pair per retarget.

One behaviour follows from the ownership and is documented on the header:
`setMix()` now takes effect at the next block boundary instead of inside the
current block, because the control thread no longer writes the position the audio
thread advances. A retarget that lands mid-fade is still continuous — the move
resumes from wherever the mix is.

`test_crossfade_retarget_is_never_torn` (13th of 15 tests in `CrossfadeTest.cpp`) renders
1200 blocks while a control thread retargets every 16 blocks, alternating
direction and 300/400/500 ms durations. It requires the mix to stay in [0, 1], to
stay finite, to travel no more than one block's worth per block (0.0193 for the
slowest fade here, checked against 0.03 — a jumped or incoherent pair moves the
whole distance, 1.0), to actually travel more than 0.2 so the bound is not the
bound on a stuck value, and then to land exactly on 1.0 with `isTransitioning()`
false after a final 100 ms move. It records 75 retargets and a largest block step
of 0.0193 (exactly the expected 256/13230), in both build types.

Mutations: forcing the claimed step to zero, which turns every timed move into a
jump, fails 8 checks including the new 0.03 bound. Making the step lag one request
behind its target fails 6 of the deterministic crossfade tests but *not* the new
magnitude bound (0.029 against 0.03): a wrong rate stays inside any per-block
travel bound, so the stress test catches jump-shaped incoherence and the
single-threaded tests catch a wrong rate. The packed word is what removes the
split in the first place; the tests are the evidence that the consequence is
visible if the packing is ever undone.

### What still depends on the real graph loader

- **Topology is a validated module set, not a graph.** `GraphTopology` says which
  of the five fixed modules exist; it has no nodes, no edges and no per-node
  state. So "preserve state when a module can be matched safely" cannot be
  implemented here: the loader has to say what a matched module is and own the
  state transfer. Today an unmatched module simply starts from silence.
- **A prepared graph is one `CoreEngine`.** The pool cannot size itself by a
  topology's real cost, because the cost is always one engine; a future node graph
  would need `PreparedGraph` to own a different object behind the same interface.
- **Only one build is in flight per slot, and none is time-sliced.** A large graph
  would block the control thread for however long `create()` takes. That is safe
  (nothing on the audio side waits for it) but it is not a progress-reporting
  loader.
- **Retirement is the caller's job, and now visible if it is forgotten.**
  `reclaim()` frees memory where it is called, so the adapter must call it on a
  timer or message thread, and keep calling it or the pool stops accepting
  publishes. `hasRetirableGraph()` and `retirableBlocks()` report that state, so a
  stalled change can be diagnosed instead of guessed at; acting on it - a timer,
  or retiring as part of the change request - is still the adapter's job.
- **Format changes are not coordinated.** `prepare()` and `release()` require the
  audio thread to be stopped; a sample-rate change mid-session needs the host's
  suspend or a second handoff.
- **Nothing parses a preset.** Validation today is `validateTopology()` on an
  in-memory description; reading, parsing and rejecting a file off-thread is still
  on the loader side.
