# Phase 3: the Classic control mapping

Task 2 of the Classic phase: decide how the Vortex's sixteen controls reach this engine,
using `Phase-3-Source-Matrix.md` as the evidence. **No parameter has been added to the
code and no program has been written.** This is the target the next tasks implement.

Every decision is recorded with what it buys, what it costs, and what it makes
unreachable, because a mapping that hides its deviations is worse than one that lists
them. The formulas below were evaluated before being written down; the numbers quoted
are their output, and each is recomputable from the formula beside it.

## The rule applied to every control

A control becomes a core parameter when **it has one meaning across the effects** and its
per-effect value must be automatable and saved with the patch. A control whose meaning is
a per-preset *routing role* belongs in the program description (task 4), not in the
parameter table. A control that would drive nothing is left out and recorded as a
deviation. This is the same rule that keeps programs from becoming a second copy of the
state: what a host can automate is a parameter, what a preset decides is program data.

## The decisions

### D1 - Fifteen of the sixteen controls are used; OUTPUT is left out

OUTPUT is the level of the mixed signal. A host's fader, a gain plug-in or the host's
output section already does this, per instance, without a parameter of ours. Adding it
would duplicate a facility every host has and add a second place for output level to be
wrong.

The Classic surface is therefore fifteen parameters:

| Vortex control | Parameter |
|---|---|
| MIX | `Mix` (new) |
| OUTPUT | - (host gain) |
| MOD FX LVL | `ModFxLevel` (new) |
| ECHO FX LVL | `EchoFxLevel` (new) |
| MORPH A/B | `MorphPosition` / `MorphCurve` / `MorphDurationMs` |
| ENVELOPE | `Envelope` (new) |
| ECHO 1 / | `DelayTimeAMs` |
| ECHO 2 / | `DelayTimeBMs` |
| FEEDBACK 1 | `FeedbackA` |
| FEEDBACK 2 | `FeedbackB` + `CrossFeedback` |
| RATE 1 | `LfoFrequencyHz` |
| DEPTH 1 | `LfoDepthMs` |
| RESONANCE 1 | role -> `FilterCutoffHz` or `FilterResonance` |
| RATE 2 | `Lfo2FrequencyHz` (new) |
| DEPTH 2 | `Lfo2DepthMs` (new) |
| RESONANCE 2 | role -> `FilterCutoffHz` or `FilterResonance` |

### D2 - Six new core parameters, ids 12-17, appended after `MorphDurationMs`

| id | name | unit | range | default | smoothing | interpolation | normalisation |
|----|------|------|-------|---------|-----------|---------------|---------------|
| 12 | `mix` | "" | 0 .. 1 | 1.0 | 20 ms | Linear | Linear |
| 13 | `modFxLevel` | "" | 0 .. 1 | 1.0 | 20 ms | Linear | Linear |
| 14 | `echoFxLevel` | "" | 0 .. 1 | 1.0 | 20 ms | Linear | Linear |
| 15 | `envelope` | "" | 0 .. 1 | 0.0 | 20 ms | Linear | Linear |
| 16 | `lfo2Frequency` | Hz | 0.01 .. 20 | 0.5 | 50 ms | Logarithmic | Logarithmic |
| 17 | `lfo2Depth` | ms | 0 .. 2000 | 0.0 | 20 ms | Linear | Linear |

- **The defaults are chosen so the audio does not change.** Fully wet, both module levels
  at unity, envelope off, second LFO not modulating: an engine with these six parameters
  at their defaults produces the same signal as today's, so the energies recorded in
  `Phase-2-Preflight.md` remain valid acceptance figures rather than needing
  re-baselining. `mix = 1` is the one to watch: it means a dry path exists in the engine
  but is unused until a program asks for it.
- **Ids are appended, never inserted.** `Parameter.h` says an existing value must never
  be renumbered; 9, 10 and 11 stay where they are and 12-17 go before `Count`. The table's
  final `static_assert` moves from `MorphDurationMs` to `lfo2Depth`.
- **The second LFO mirrors the first** in range, default and curve, so one law covers both
  and `RATE 2` needs no new thinking. `Lfo2DepthMs` defaults to 0, which is what makes the
  addition inaudible until a program sets it.
- **`Envelope` is a sensitivity, not a processor.** 0 = off matches the Vortex's 1 = off;
  attack, release and what it modulates stay program data (task 4).

### D3 - RESONANCE 1/2 are roles, not parameters

The matrix verified that RESONANCE means a resonance gain, a cross-resonance mix, a tuning
or a filter cutoff depending on the effect. One parameter cannot mean four things, and
adding one per meaning would invent controls the original does not have. So the
RESONANCE values live in the program description and bind to the engine's existing
`FilterCutoffHz` / `FilterResonance` for the programs that have a filter (Shadow B,
Cycloid), and to nothing for modulation-only programs.

Consequence, stated plainly: **cross-resonance and tuning are not modelled in v1.** A
program that uses RESONANCE for cross-resonance will sound different, and the program
table must say so per row rather than pretending the value was used.

Implemented as a per-side role in `kPairPrograms`: the sources name a filter on three sides -
Shadow B's RESONANCE 2 is a dynamic lo-pass used as master tone control, Cycloid A's and B's
RESONANCE 1 is the stereo lo-pass - and those cells play `FilterCutoffHz` through
`resonanceCutoffHz()`, the cutoff parameter's own 20 Hz-20 kHz over the panel's 1-64
geometrically, so 22 is 200 Hz and 43 is 2 kHz. No other side plays either of its cells, so a
seeded number there stays on the sheet. Cycloid's right-hand cutoff is the one role left out:
the engine has one filter per end, so only RESONANCE 1 is wired. A side names one cutoff at
most, and no table row names two: the second cell would silently overwrite the first.

### D4 - FEEDBACK 2's feedback/cross-feed mix becomes three parameters

Where the original's FEEDBACK 2 is a mix between the two feedback paths, the matrix
quotes 1 = all ECHO 1 feedback, 64 = all ECHO 2 feedback. Write

    m = (fb2 - 1) / 63              // 0 = all feedback, 1 = all cross-feed
    FeedbackA = FeedbackB = g * (1 - m)
    CrossFeedback = g * m

with `g` the total loop gain from D5. The numbers: fb2 = 1 gives m = 0, fb2 = 32 gives
m = 0.492, fb2 = 64 gives m = 1. Both feedback amounts fall together as cross-feed rises,
which is the original's behaviour: the two are a blend, not two independent gains.

Implemented as `PluginProcessor::feedbackGains()`: a slot's fill writes the three gains from
its two panel cells, and both must be stated - one value alone cannot say where the other half
of the loop gain goes.

### D5 - FEEDBACK 1's two meanings collapse to one loop gain

The original uses FEEDBACK 1 as a gain, a total feedback level, or an input/feedback mix
depending on the effect, and in the mix reading 64 is an infinite repeat. This engine's
topology has one feedback gain per line and no input/feedback blend, so:

    g = 0.9 * (fb1 - 1) / 63

fb1 = 1 gives 0 (a single pass, the original's "no feedback"), fb1 = 32 gives 0.44, fb1 =
64 gives 0.90. **Infinite repeat is unreachable:** 0.90 is the top of the engine's range
and below self-oscillation, deliberately - a feedback loop that runs away is not a preset,
it is a broken patch. Overdub-style programs (Deja Vu A/B) will therefore loop for a long
time and decay, not forever, and the deviations ledger records it. Implemented in the same
pair law, where D4's blend makes the two self gains and the cross-feed sum to g: a program
stays inside the engine's 0.9 per-gain limit and its 0.95 self-plus-cross room by
construction.

### D6 - Morph timing: two rates become one duration and one curve

The original stores a rate per effect: the A rate is how quickly a morph leaves A, the B
rate how quickly it arrives at B, and the two together set the total time. Each rate maps
to a ramp time by

    t(r) = 10^(1 - 3 * (r - 1) / 63)  seconds     // r = 1 -> 10 s, r = 64 -> 0.01 s

(checked: r = 1 -> 10.0000 s, r = 22 -> 1.0000 s, r = 43 -> 0.1000 s, r = 64 -> 0.0100 s).

Those two ramp times become the existing parameters, with no new ids:

    MorphDurationMs = 1000 * (t(rA) + t(rB))          // clamped to the 1-30000 ms range
    tau             = t(rA) / (t(rA) + t(rB))         // fraction of the travel spent leaving A
    curve           = skew that crosses 0.5 at tau

`MorphCurve` is a power skew with endpoints 0 and 1, exponent 4 at the ends and 1 at 0.5,
so the curve that crosses halfway at `tau` is

    tau < 0.5:  curve = 0.5 + (ln(0.5)/ln(1 - tau) - 1) / 6     // fast start, ease-out
    tau > 0.5:  curve = 0.5 - (ln(0.5)/ln(tau) - 1) / 6         // slow start, ease-in

(checked: tau = 0.25 -> curve 0.735, tau = 0.5 -> 0.500, tau = 0.75 -> 0.265, tau = 0.159
-> 1.000, tau = 0.841 -> 0.000.)

**The limit is real and worth stating:** the curve control only spans exponents 4 to 1/4, so
only tau between 0.159 and 0.841 is reproduced exactly. Beyond that the curve clamps, and a
program whose rates differ by more than about 5:1 will have its midpoint closer to the
middle than the original. Summation also means a 10 s + 10 s pair is 20 s, inside the
existing 30 s range with no clamping.

Two further deviations, both from using one duration for both directions: the original's
mirrored morph (B to A playing backwards in time) has no counterpart, and the reverse
direction reuses the same curve, so it arrives the way it left rather than the way the B
rate sets. Both are program-level facts that need a person to judge, not something the
mapping can fix without a second pair of controls.

### D7 - Tempo-relative echoes: divisions in the program, milliseconds in the parameters

The Vortex's echo times are divisions of a tapped interval, and the matrix verified the
arithmetic from the manual's example: with a whole note tapped, value 4 is a quarter note,
8 an eighth, 64 a sixty-fourth. That is

    delayMs = tapMs / division

with the tap held per program. The default tap - a quarter note at 65 bpm - is 923.08 ms,
which is exactly the manual's 923 ms maximum, so the same law explains the delay limit.
At that tap: d = 1 -> 923.08 ms, 2 -> 461.54, 4 -> 230.77, 8 -> 115.38, 16 -> 57.69,
64 -> 14.42 ms.

**Where the division lives:** in the program description, not in a parameter. The
parameters stay `DelayTimeAMs` / `DelayTimeBMs`, which stay automatable and saved; the
adapter resolves a loaded program's divisions against the host's tempo, or against 65 bpm
when the host reports none, and writes the resulting milliseconds. A host tempo change
re-resolves them.

**Editing a delay time by hand frees that line.** A tempo change rewrites only a line that
still holds the value the last resolve wrote, so a line a hand or a host moved stops following
the row's division - until the row is loaded again, which is authoritative and writes every
line it divides. Before this rule the hand edit lost to the next tempo change; that was the
cost this section used to state. A program without a division is free throughout, and a
register-paired or imported end is not rewritten at all. The tempo the lines were resolved at
travels in the project state (`resolvedBpm`), so opening a project at another tempo does not
read every line as the user's.

The alternative - two new division parameters - was rejected for v1 because it doubles the
delay surface (division *and* milliseconds per line), and the original itself does not
offer both.

### D8 - Delay ranges: ours is wider, and the extra travel is not the original's

The original reaches 923 ms per line, 1846 ms in series; the core's parameters reach
2000 ms. The parameter ranges do not change. A program's division is clamped so its time
fits the parameter, which only bites at the slowest taps with the shortest divisions; that
is a program-level clamp, not a parameter change.

### D9 - LFO rates: 20 Hz stays, the top of the original's range is not reachable

The original runs RATE from 0.1 Hz to 100 Hz and produces ring modulation near the top.
The core's LFO stops at 20 Hz. Extending the range now would reinterpret every existing
automation lane (`Phase-2-Preflight.md` records that lesson once already), so v1 keeps
20 Hz and clamps. **The clamp is said, not silent:** the panel has no value that names
20 Hz - 49 is 19.3 Hz and 50 is already the clamp - so a slot whose LFO sits at the top of
the range is playing a clamped reading, and its summary appends `(rate clamped at 20 Hz)`
(`registerRateIsClamped()`). A factory program row stores engine Hz rather than a panel
value, so it has no clamped reading to flag. Ring-mod programs are a later decision with
their own evidence, not a range edit made in passing.

### D10 - DEPTH stays in milliseconds

DEPTH is effect-specific in the original - chorus depth, pan width, detune depth, vibrato
predelay - and a morph has to interpolate it between two endpoints, which needs one unit
for both. Milliseconds is the unit the engine actually modulates (delay time), so
`LfoDepthMs` stays, and a program that means "pan width" or "detune" reinterprets the same
number as that effect's depth. This is an assumption by construction, and it is one the
listening test has to settle: an effect whose depth is not a time will land somewhere
plausible rather than exact, and the program table should say which reading it used.

Implemented as `presetControlValue()`'s depth law: both depths span the parameter's own
0.1-2000 ms geometrically, so panel 1 is 0.1 ms, 22 is 2.71 ms, 43 is 73.68 and 64 is 2 s. The
shape is the one D6 found in the source's other time control - MORPH A/B is geometric in
seconds - and a linear span would play 1A's seeded 28 as 857 ms, which is a delay sweep rather
than a chorus depth or a detune. Both endpoints are chosen: the source states no depth value
anywhere, and 0.1 ms stands in for "almost none" because a geometric law cannot start at zero.

### D11 - Precedence: a program load writes, then the host or the user owns the value

The two derived values do not sit in the same place, and the difference decides the rules:

- **Duration and curve are inputs to the controller, not outputs of it.** Both carry
  `InterpolationPolicy::None`, so `publish()` skips them; `publish()` reads `MorphCurve`
  and `advance()` reads `MorphDurationMs` every block, and nothing in the audio path
  writes either. There is no fight to arbitrate: automation of them wins from the block the
  value arrives, and keeps winning.
- **The echo milliseconds are a program value.** `DelayTimeAMs` and `DelayTimeBMs` are
  interpolated: every block the controller publishes them into the engine from the A/B
  configurations, which the adapter folds from the `a`/`b` parameters. A resolved
  millisecond value written only into the engine would be erased on the next block, so
  D7's resolution writes the *program parameters*, not the engine.

That gives one rule - the last writer in time wins - with the program load as the first
writer:

| Event | Duration / curve | Echo milliseconds |
|---|---|---|
| Program load (host program parameter, editor box) or state recall | overwritten with values derived from the program's two rates | recomputed from the divisions and the current tap, written to both sides |
| Host automation or editor edit | applies immediately, persists | applies immediately, persists |
| Tempo change | untouched (the rates are in seconds) | recomputed and rewritten on an unpaired end; a register-paired end is left alone |
| Morph in progress | not restarted; position untouched | endpoints replaced, position untouched; the 20 ms ramp takes the step |

**Loading a program** is authoritative and happens once: it writes both morph ends'
fifteen program values - with the two delay times resolved from the divisions rather than
the milliseconds in the program table - then the derived duration and curve. It does not
move the morph position, so a load during a morph re-targets the endpoints without
jumping; a state recall is the exception, since restoring the saved position is what a
recall is for. After the load the program stops writing: there is no per-block re-assert,
which is the only way host automation can work at all.

**A tempo change during a morph** re-resolves only the divisions. New delay endpoints go to
both sides, the controller publishes them at the position it has reached, and the morph
continues from there rather than restarting. The delay time steps and the engine's 20 ms
ramp covers it; the position stays continuous.

**Automating `MorphDurationMs` after a program set it** takes effect immediately and keeps
it, because the controller reads the parameter every block and nothing rewrites it. It
survives until the next program load, a re-selection of the same program, or a state
recall - each of which counts as a load and overwrites it. The same holds for
`MorphCurve`. That is the deliberate cost of keeping no second copy of the program: a load
is a load whether or not its values differ.

One consequence stays visible: a program with tempo-derived echo times overwrites an
automated delay time on the next tempo change. Free times need a program without a
division, which is task 6's business.

## The mapping table

Every row is one of the sixteen controls, with the target and the honest verdict. The
transfer function and the conditions behind each verdict are in the notes under the table,
one per row. "Verified" means the original behaviour comes from the manual; "chosen"
means this document decides it; "deviation" means the mapping knowingly differs from the
original.

| # | Original | Target | Status |
|---|----------|--------|--------|
| 1 | MIX | `Mix` | Chosen |
| 2 | OUTPUT | - | Deviation, deliberate |
| 3 | MOD FX LVL | `ModFxLevel` | Chosen |
| 4 | ECHO FX LVL | `EchoFxLevel` | Chosen |
| 5 | MORPH A/B | `MorphDurationMs`, `MorphCurve` | Chosen |
| 6 | ENVELOPE | `Envelope` | Chosen |
| 7 | ECHO 1 / | `DelayTimeAMs` | Verified arithmetic |
| 8 | ECHO 2 / | `DelayTimeBMs` | As above |
| 9 | FEEDBACK 1 | `FeedbackA`, `FeedbackB` | Chosen |
| 10 | FEEDBACK 2 | `FeedbackB`, `CrossFeedback` | Chosen |
| 11 | RATE 1 | `LfoFrequencyHz` | Verified endpoints |
| 12 | DEPTH 1 | `LfoDepthMs` | Chosen endpoints |
| 13 | RESONANCE 1 | `FilterCutoffHz` / `FilterResonance` | Assumption |
| 14 | RATE 2 | `Lfo2FrequencyHz` | Verified endpoints |
| 15 | DEPTH 2 | `Lfo2DepthMs` | Chosen endpoints |
| 16 | RESONANCE 2 | `FilterCutoffHz` / `FilterResonance` | Assumption |

- **1, MIX** - 1 -> 0 (dry), 64 -> 1 (wet); linear in between. Endpoints verified.
- **2, OUTPUT** - Host output gain.
- **3, MOD FX LVL** - 1 -> 0 (off), 64 -> 1; linear. The 64 endpoint is an assumption.
- **4, ECHO FX LVL** - 1 -> 0 (off), 64 -> 1; linear. The 64 endpoint is an assumption.
- **5, MORPH A/B** - D6. Implemented at program load and when both ends are bank slots; a slot
  carries its effect's rate, including its provisional seed; per-end asymmetry only within tau
  0.159-0.841; a rate reading pins through a selected pair's timing.
- **6, ENVELOPE** - 1 -> 0 (off), 64 -> 1 (max sensitivity), linear. The 64 endpoint is an
  assumption.
- **7, ECHO 1 /** - D7, `tapMs / d`. Tap source chosen; a hand-set line is left alone by a tempo
  change until the row reloads.
- **8, ECHO 2 /** - D7.
- **9, FEEDBACK 1** - D5, `g = 0.9*(fb1-1)/63`. Implemented with row 10 as one pair law;
  infinite repeat unreachable.
- **10, FEEDBACK 2** - D4, `m = (fb2-1)/63`. Implemented; the split is a blend, verified for
  Deja Vu.
- **11, RATE 1** - Endpoints verified 0.1-100 Hz; core 0.01-20 Hz, geometric. Implemented, the
  panel above 49 plays 20 Hz and the slot names the clamp.
- **12, DEPTH 1** - 0.1-2000 ms, geometric (D10). Implemented.
- **13, RESONANCE 1** - Role binding, D3; cutoff 20 Hz-20 kHz geometric. Implemented as a cutoff
  role on Cycloid A/B; cross-resonance, tuning and the right-hand cutoff not modelled.
- **14, RATE 2** - As RATE 1. Implemented through the same law and clamp, with the same flag.
- **15, DEPTH 2** - As DEPTH 1. Implemented through the same law.
- **16, RESONANCE 2** - D3, as row 13. Implemented as the same role on Shadow B.

Implemented so far: rows 1, 3, 4, 6, 7, 8, 11, 12, 14 and 15,
as `PluginProcessor::presetControlValue`
- the adapter's preset fill applies them to a dump reading, so a reading for those controls has
an engine value to pin through the bank; rows 9 and 10 are implemented beside it as a pair law,
and rows 13 and 16 as roles (`resonanceCutoffHz()`). Rows 7 and 8 are implemented twice:
`delayMsForDivision()` resolves a program's divisions against the host tempo (65 bpm when it
reports none) and a tempo change re-resolves them on an unpaired end; the preset fill resolves
a slot's cell the same way at fill time, a tempo change re-derives the slots the project has
not stored into, a playing end's parameters are not rewritten, and a stored slot keeps its
milliseconds. The echo transfer reads the dump only - a seed's echo value is a speculative
division. Row 5 is implemented at both ends: `morphTiming()` derives the duration and the curve
from a pair's two rates, and a program load or a selection of both bank ends writes them;
`morphRates()` is its inverse for a store, and a slot carries its effect's rate
(`Phase-3-Engine-Wiring.md`). Rows 11 and 14 are the panel's geometric 0.1-100 Hz, clamped to
the core's 20 Hz top: panel 1 is 0.1 Hz, 22 is 1 Hz, 43 is 10 Hz and 50-64 all play 20 Hz. The
clamp is flagged as D9 asks: a slot playing the top of the LFO range says `(rate clamped at
20 Hz)` in its summary, because the panel cannot name that value itself. A seed passes that
law because it is a panel value with no tempo in it, so a slot plays its preset's rate; a
reading needs only a `TranscribedValue` entry, unlike row 5's morph rate, whose read-back is a
pair's timing. Rows 12 and 15 share the panel's time-like span, 0.1-2000 ms geometrically:
1 is 0.1 ms, 22 is 2.71 ms, 43 is 73.68 and 64 is the parameter's 2 s top. A depth is a panel
value with no tempo in it, so a seed passes the law and a reading needs only a
`TranscribedValue` entry; both endpoints are chosen, because the source states no depth value.
Rows 9 and 10 are the other pair law: `feedbackGains()` turns a slot's two cells into
`FeedbackA`, `FeedbackB` and `CrossFeedback` - FEEDBACK 1 is the loop gain, FEEDBACK 2 the
blend - and a cell neither the dump nor the seed states leaves the loop neutral rather than
guessing the other half. Rows 13 and 16 are roles rather than transfers: the three sides whose
source describes a filter play one cell as the cutoff, and the rest play none. What remains
unmapped is the RESONANCE the sources describe as a tap mix or a tuning (Atmosphere B, Shimmer
B) and Cycloid's right-hand cutoff.

## Deviations ledger

Collected in one place, because each of these will be audible or visible somewhere:

1. **OUTPUT** has no parameter; the host gain covers it.
2. **Infinite feedback** is unreachable; loops decay at the 0.90 top of the range.
3. **Input/feedback blend** (FEEDBACK as "only feedback" vs "input and feedback") is not
   modelled; it becomes a loop gain.
4. **Cross-resonance and tuning** (RESONANCE roles outside the filter programs) are not
   modelled, and neither is Cycloid's right-hand cutoff: the engine has one filter per end, so
   RESONANCE 1 carries it and RESONANCE 2 is unplayed.
5. **Morph asymmetry** outside tau 0.159-0.841 is clamped; the mirrored, backwards-in-time
   morph does not exist; the reverse direction reuses the A-direction curve.
6. **Ring modulation above 20 Hz** is not reachable until the LFO range question is
decided; the panel's 50-64 all play the clamped 20 Hz.
7. **Free delay times** are per line and last until the row is loaded again: a tempo change
   leaves a line a hand or a host moved alone, and re-selecting the row re-adopts its division.
8. **Envelope attack, release and destination** are program data and unspecified by the
   manual; v1 has a sensitivity control only.
9. **DEPTH is a time.** Pan width, detune and other non-time depths are reinterpreted as
   milliseconds per program (D10), and its 0.1 ms and 2 s endpoints are chosen, because the
   source states no depth value.

## Consequences for the code (tasks 3-5, not done here)

Task 3's plan, with its test list, is `Phase-3-New-Parameters-Plan.md`. The wiring
itself is recorded slice by slice in `Phase-3-Engine-Wiring.md` (Mix first).

- **`src/Core/Parameter.h`**: append ids 12-17 before `Count`; move the table's final
  `static_assert`; no existing id moves. The consteval checks already reject a malformed
  range or a logarithmic policy with a zero minimum, so `mix`, both levels and
  `lfo2Depth` must use linear normalisation, which D2 specifies.
- **Engine**: a dry path for `Mix` (currently wet only), module output levels, a second
  LFO, an envelope follower, and a tempo/division input for the adapter to write delay
  times through. Each is DSP work with its own verification, and each must leave the
  default patch sounding as it does today.
- **Adapter**: six more program parameters become twelve more host parameters (23 -> 35),
  and the editor's program panels grow from nine rotaries per side to fifteen. The editor
  is fixed-size by design; the layout decision (taller window, second column or pages)
  belongs with the implementation, not silently inherited. The envelope's target added two
  more ids (18, 19) after this section was written, so the current figures are 23 -> 39 and
  seventeen controls per side; see `Phase-3-Envelope-Target.md`.
- **MorphController**: unchanged. Duration and curve are derived when a program loads and
  written into the two parameters the controller already reads, so the controller keeps
  one duration and one curve and the derivation stays out of the audio thread.
- **Program data (task 4)**: each program carries the seventeen values plus its echo
  divisions, tap and RESONANCE role bindings. The envelope destination and amount are
  already among those values (ids 18, 19) rather than a separate record, because the state
  is the parameter tree alone. The roles are the first of these to be written, as a per-side
  table in the processor's `kPairPrograms` (D3); the divisions and the tap are still the
  program table's to carry.

## How this will be verified

- **Now:** the formulas above are evaluated in this document and reproducible; every one of
  the sixteen controls has exactly one row in the mapping table; every new default is
  chosen to leave the audio unchanged, which is checkable against the Phase 2 energies.
- **Task 3 (parameters):** the table's static assertions pass with six new ids; the host
  reports 35 parameters; the existing host check's `process`, `state` and `cutoff` lines
  are unchanged with defaults, which is the evidence that adding parameters did not change
  the sound.
- **Task 4 (programs):** loading a program writes all seventeen values and its divisions,
  and the host check shows the expected milliseconds for a known tap (d = 4 at 923.08 ms
  -> 230.77 ms). Two checks pin D11: automating `MorphDurationMs` and running blocks must
  leave it where the automation put it, and a tempo change with a morph in flight must
  leave the position continuous while both delay endpoints move.
- **Needs a person:** whether the mapped programs sound like the original at all - D3, D5,
  D6 and D7 are judgements about sound, not arithmetic.

## Not decided here

Original program names in shipped UI (legal review, `Phase-3-Source-Matrix.md` item 7);
user registers (task 6, built as the bank; its free delay lines are D7's); the filter
topology for Shadow B and Cycloid;
envelope attack/release times; the LFO range above 20 Hz; whether Modern mode reuses these
parameters or adds its own.
