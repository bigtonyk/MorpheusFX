# Phase 4, slice S1: feedback damping

The first Modern module. `Phase-4-Preflight.md` §5 specifies it: a one-pole low-pass in each
delay line's feedback path, two appended ids defaulting open so today's renders are unchanged.
This records the UI decision the slice needed first, what was built, and the measurements.

## 1. Where a Modern parameter lives

The adapter enumerates program parameters positionally over `kProgramParameters`: the Classic
panel, the program rows, the register bank and the preset document all read that one list. A
Modern id added to it would appear among the Classic rotaries, change the register slot size
and change the preset schema - three things the preflight says Phase 4 must not do quietly.

So Modern parameters are their own list, `PluginProcessor::kModernParameters`, and their own
surface:

- **Host**: the same A/B pair every program parameter uses (`a<id>`/`b<id>`, names "A: Damping
  A" / "B: Damping A"), so host state, automation and morphing need no special case. The host
  parameter list is 43 (was 39) and the plugin state 2188 bytes (was 2012) at this build.
- **Editor**: a labelled strip, "Modern - feedback damping (open at 20 kHz)", between the morph
  controls and the two Classic panels, with four rotaries - A's two ids, then B's. The Classic
  panels are unchanged: they still draw `kProgramParameters` only.
- **Not** in a Classic program row or a register slot. A program load therefore leaves the
  damping where the player set it, and its default is the sound that existed before it. The
  preset document does carry it from schema version 2 on (see §6), because a preset is meant
  to be the whole sound.

`kModernParameters` is where a later Modern slice appends; nothing else in the adapter has to
learn about a new one except its editor control.

## 2. The parameters

| Id | Name | Unit | Range | Default | Interpolation |
|----|------|------|-------|---------|---------------|
| 20 | `feedbackToneA` | Hz | 200-20000 | 20000 | logarithmic |
| 21 | `feedbackToneB` | Hz | 200-20000 | 20000 | logarithmic |

The default is the top of the range because that is the bypass: a one-pole at 20 kHz still
colours the loop, and the render has to be the one the engine produced before the control
existed. Both morph ends default open, so a default morph does not move the damping.

## 3. The DSP

Each delay line's output is filtered once, before the feedback matrix reads it:

```
feedbackA = lowPassA(outA)      // one sample of state per channel per path
feedbackB = lowPassB(outB)
frameA = dry + selfA * feedbackA + cross * feedbackB
frameB = dry + selfB * feedbackB + cross * feedbackA
```

So the damped signal is what feeds its own line and the cross path alike: the control is a
filter on the loop, not a pair of gains. `y += a * (x - y)` with `a = 1 - exp(-2*pi*fc/fs)`,
resolved once per 32-frame control block like the biquad, because it needs an `exp()`. At the
top of the range the coefficient is never computed and the sample passes through: the
bypass is a branch, not a coefficient that happens to be nearly transparent. A bypassed path
keeps no state at all: it is cleared once per control block, so engaging the control starts
the one-pole from rest rather than from a sample that could be seconds old, and the default
path pays two stores per 32 frames instead of two per frame. Nothing audible is lost by that:
the filter touches only the feedback, converges within a millisecond, and is fed a cutoff
that is itself ramping over 20 ms. No latency, no new buffer, no change to the memory ceiling.

There is no new `ModuleType`: damping belongs to the feedback path that already exists, like
the cross-feedback gain, rather than being a module the topology can include or exclude.

## 4. Measurements

`DelayTest` (68 checks, all passing) adds five cases in `FeedbackToneTest.cpp`:

- **The default is the old render.** An impulse into a 100 ms line at 0.85 feedback renders
  sample-identically whether the control is left at its default or set explicitly to 20 kHz
  (max difference exactly 0), with a guard that the tail is not silent. The same case checks
  the range clamps (`100000 -> 20000`, `1 -> 200`) and that one step below the top (19999 Hz)
  changes the tail by 23.7% - equality alone cannot tell a bypass from a filter both renders
  happen to share, and that boundary check can.
- **The damped tail against the open one.** Same impulse, damping at 800 Hz. Band energies
  (500 Hz split, measured on the render):

  | Repeat 8 | Open | Damped | Ratio |
  |----------|------|--------|-------|
  | high band | 0.0902674 | 0.00017826 | 0.00197 |
  | low band | 0.00365889 | 0.00113073 | 0.309 |

  The assertions are the measured shape: high band below 0.25x of open, low band above 0.25x
  (an 800 Hz one-pole applied eight times keeps about a third of a 500 Hz band's energy), the
  damped repeat darker than the open one, the renders actually different, and the suppression
  **compounding across repeats** (repeat 8 below 0.2x of repeat 1's ratio). A plain gain
  reduction passes the level bounds and fails the band-ratio one; a damping on the output
  rather than in the loop passes every other ratio and fails the compounding one, because an
  output filter attenuates the first and the eighth repeat by the same factor.
- **Each path's control acts on its own loop.** Morph at 1, cross-feedback off: damping B
  changes the repeat and damping A leaves it untouched, which fails if the two paths share a
  coefficient or a state array.
- **Damping reaches the cross path.** Self-feedback zero on both lines, cross at 0.85, morph
  on B, measured from 100 ms (the first arrival is the impulse itself, tapped before any
  feedback term): the high band of what circulates falls to 0.0146x of open while the low band
  keeps 0.459x. Because the self terms are zero, a damping that filtered each line's own
  feedback but fed the matrix the raw line output leaves this render identical to the open
  one - mutating the engine to do exactly that fails this case and nothing else.
- **Per-channel state.** A right-channel impulse with the loop damped leaves the left channel
  at exactly zero and a right tail of 0.0217.

`MorphFXProgramCheck` adds five adapter cases: the Modern strip is its own row (its heading's
bounds intersect neither panel heading); every Modern id has a rotary on both ends; no Modern
id is also a Classic program parameter (the separation is the lists, not the layout); and a
Modern value survives a processed block - the A end reaches the engine at morph 0, the B
end's is what the morph selects at 1. The last two are the ones with teeth:
`MorphController::publish()` rewrites every interpolated id each block, so a Modern id
missing from `syncProgramsFromParameters()` is reset to 20000 on the first block, and an id
added to `kProgramParameters` would appear in the panel, a program row, a register slot and
the preset document at once.

## 5. Checks run

| Check | Result |
|-------|--------|
| `build/all_build.bat` | exit 0 |
| `DelayTest` | 68 PASS, exit 0 |
| `MorphFXRegisterCheck` | exit 0, `registers=ok`, bytes 1488 empty / 2171 with two stored slots |
| `MorphFXProgramCheck` | exit 0, `progbox=ok` |
| `MorphFXPresetCheck` | exit 0, `preset=ok` |
| `MorphFXHostCheck` | exit 0, `parameters: 43 (expected 43)`, `state: 2188 bytes`, all 20 `RESULT` fields ok |
| `MorphFXBenchmark` (Release) | exit 0; damping cost recorded in §6 |

The register bytes moved by 132 because the state now carries four more parameters; the
host check's recorded output energy is unchanged, which is the external evidence that the
default render did not move.

## 6. What it costs

Release (MSVC `/O2`), stereo 48 kHz, 512-frame blocks, on the benchmark host named in
`Phase-1-Completion-Report.md` §2. This host drifts by tens of percent between and within
sessions, so nothing here is a comparison of two long runs: every figure is a paired
alternation, and the reference build is the pre-S1 commit (`269c4a7`) checked out into a
worktree and built the same way.

### 6.1 The default (bypassed) path against the pre-S1 build

One probe pass is 32 warm-up blocks plus 500 measured blocks; each figure below is nine such
passes inside one process, and the two binaries alternate run by run.

| Session | Pre-S1 median | S1 median | Paired difference, median | S1 slower in |
|---------|---------------|-----------|---------------------------|--------------|
| 11 pairs, throttled | 365.32 ns/frame | 383.33 | +10.1 ns/frame | 7 of 11 |
| 21 pairs, throttled | 377.37 | 358.92 | −14.87 ns/frame | 7 of 21 |
| 21 pairs, unthrottled | 182.94 | 169.24 | −13.70 ns/frame | 1 of 21 |

The third session is the one to read carefully: the S1 binary measured *faster*, consistently
(20 of 21 pairs), which cannot be the work the change adds and is code layout and register
allocation. Across the sessions the sign is unstable and the magnitude about ±14 ns/frame, so
the bypass path's cost is not resolvable here; what it adds is two compares per sample and,
since the simplification, two stores per 32 frames rather than per frame. The audio side is
exact independently of the timing: the bit-identical render and the 19999 Hz boundary in §4,
plus `MorphFXHostCheck`'s recorded output energy, which was measured before S1 existed.

### 6.2 A damped line against the bypass, same build

The same engine configuration twice, differing only in the tone parameter (20000 = bypass,
800 Hz = filtering), alternated pass by pass inside one process - the comparison this host
can resolve best, because both engines see the same thermal and scheduling state.

| Session (31 paired passes) | Bypass | Damped | Paired difference, median | Damped slower in |
|----------------------------|--------|--------|---------------------------|------------------|
| throttled 1 | 387.07 | 393.68 | +3.40 ns/frame (+0.9%) | 16 of 31 |
| throttled 2 | 399.95 | 443.34 | +10.10 ns/frame (+2.5%) | 20 of 31 |
| throttled 3 | 531.05 | 518.00 | −14.93 ns/frame (−2.8%) | 11 of 31 |
| throttled 4 | 383.54 | 376.59 | +1.86 ns/frame (+0.5%) | 18 of 31 |
| unthrottled 1 | 164.19 | 174.22 | +7.49 ns/frame (+4.6%) | 24 of 31 |
| unthrottled 2 | 166.65 | 171.42 | +2.48 ns/frame (+1.5%) | 19 of 31 |
| unthrottled 3 | 164.75 | 175.26 | +10.52 ns/frame (+6.4%) | 27 of 31 |
| unthrottled 4 | 165.85 | 173.63 | +6.95 ns/frame (+4.2%) | 26 of 31 |

When the host is throttled (390-530 ns/frame) the effect cannot be separated from the drift,
which is why those four sessions disagree in sign. In the four sessions where the host ran at
its unthrottled speed (about 165-175 ns/frame for the bypass) the sign was positive every
time, and 96 of 124 individual passes were slower with damping engaged (77%). That is
resolvable: **engaged damping costs roughly 7 ns/frame, about 4% of one stereo graph at 48
kHz** - at ~175 ns/frame that is ~118x realtime against ~113x. Per-session medians still
range from +2.5 to +10.5 ns/frame, so quote the ~4% and the 96/124 sign count, not a single
run.

The remaining figure to note from the same run: the dual-graph cases keep their documented
shape (static crossfade 2.25x one graph, two graphs 2.03x, swap 1.03x), inside the 2.4
planning ceiling. The suite no longer prints single-pass damping rows - one timed pass per
case is context, not a measurement on this host.

### 6.3 Reproducing

```bat
rem the pre-S1 reference, once
rem git worktree add build\s1-baseline 269c4a7
rem then build both Release binaries (cmake -S ... -B ... -G Ninja -DCMAKE_BUILD_TYPE=Release)

rem 21 alternating pairs of the default path, stereo 48 kHz
rem MorphFXBenchmark --engine 48000 2      (each binary, alternating)

rem and the in-process paired comparison, which the suite prints as "paired passes"
build\release\src\Tests\Benchmark\MorphFXBenchmark.exe
```

The `--engine` probe mode and the 31-pass paired block were added to the benchmark for this
measurement; the pre-S1 worktree received the same probe mode so both sides measure
identically.

## 7. What the checks do not prove

- **The bypass equality on its own is not evidence of a bypass.** Two renders that both
  filtered by the same one-pole would also be bit-identical; what separates the two is the
  19999 Hz boundary case in §4 and `MorphFXHostCheck`'s recorded output energy, which was
  captured before the control existed. Neither test alone closes the question.
- **Nothing here listens.** Every acoustic claim is a parameter, a band energy or a timing.
- **The cross-path case pins one configuration.** It proves the cross term reads the damped
  signal; it does not sweep cross gain against the joint loop-gain limit, where the crossing
  gain itself is clamped per sample.
- **A duplicated control widget would not be caught.** The Modern/Classic separation is pinned
  on the data side (disjoint id lists, preset property count, register bytes); a widget added
  to the Classic panel that reused a Modern id would be found by `findChildWithID` as one of
  two and pass.
- **The band thresholds are onset-energy ratios** on one impulse, not a listening test; they
  pin the shape (darker, compounding, still audible), not a subjective character.

## 8. Not in this slice

- **Preset documents carry the Modern values since schema version 2** (decided here rather
  than deferred to S10, because a preset that lost the damping would reopen as a sound its
  author never wrote). A version bump, not optional keys: `Preset-Schema.md`'s own rule allows
  an optional field within version 1 only if ignoring it reproduces version 1's sound exactly,
  and ignoring a damping control does not - an old reader must refuse the file rather than play
  a different tail. Version-1 files still load: their Classic values apply and the four Modern
  ids take the default, 20000 Hz, which is the bypass a version-1 document described. S10 keeps
  the rest of its schema work (the `mode` field and Modern preset examples).
- **Nothing else.** The CPU cost is measured in §6: not separable from this host's noise on
  either the bypass or the damped path, bounded at about ±15 ns/frame.
- **The memory ceiling line in the preflight (D2)** needs no change: no buffer was added.
