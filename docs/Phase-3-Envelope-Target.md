# Phase 3 - what ENVELOPE should drive, and how a program carries that

Status: design and implementation. Ids 18/19, the `Stepped` policy and the engine-side
plumbing are committed, and the seven evidenced sides are carried by pair programs and
measured by the host check; section 5 records what that measurement changed. The document was
checked against `src/Core/Parameter.{h,cpp}`, `src/Core/CoreEngine.cpp`,
`src/Core/MorphController.cpp` and `adapter/Source/PluginProcessor.{h,cpp}`; where an earlier
draft contradicted the code, the code won and the draft was cut.

## 1. What the original actually does

`Phase-3-Source-Matrix.md` establishes the control's kind, not one destination:

> ENVELOPE - Dynamic sensitivity, 1 = off, 64 = max, derived from the left input when both
> are used.

Its effect is named per program, and only where the manual's description was read:

| Pair | Side | What the envelope moves | Grade |
|------|------|-------------------------|-------|
| 1 Reflexion | A | "stereo envelope detune", a moderate doubling on loud attacks | A verified, B unread |
| 9 Deja Vu | A | envelope-controlled output into a panner and stereo glide | both verified |
| 9 Deja Vu | B | envelope controls the input/feedback mix | both verified |
| 12 Sweep | A | envelope **decreasing** glide depth | A verified |
| 13 Shadow | B | a dynamic lo-pass filter used as master tone control | both verified |
| 14 Cycloid | A | dynamic stereo lo-pass filter across the outputs | both verified |
| 15 Blean | A | envelope detune | both verified |

Three consequences:

1. **The destination is structural, not a value.** Two programs with identical numbers can
   differ in what the envelope does, so a destination has to travel with the program.
2. **Sign matters.** Sweep decreases its depth as the envelope rises.
3. **Attack, release and destination are not in the manual.** The matrix lists them under
   "needs a person or hardware" (item 8). Any numbers here are assumptions and are labelled
   as such.

Nine of the sixteen pairs say nothing about the envelope (2, 3, 4, 5, 6, 8, 10, 11, 16), and
that silence is not evidence of "off". They ship with no destination.

## 2. Which destinations this engine can host

Only parameters the engine already moves, with the range each one really has in
`Parameter.cpp`:

| Destination | Parameter | Its range | Bears on |
|-------------|-----------|-----------|--------|
| `LfoDepth` | `LfoDepthMs` | 0 .. 2000 ms | Reflexion A, Blean A, Sweep A (glide read as modulation depth) |
| `Lfo2Depth` | `Lfo2DepthMs` | 0 .. 2000 ms | a detune on the echo side |
| `FeedbackA` | `FeedbackA` | -0.9 .. 0.9 | Deja Vu B (input/feedback mix) |
| `FeedbackB` | `FeedbackB` | -0.9 .. 0.9 | the same, cross-feed variants |
| `CrossFeedback` | `CrossFeedback` | -0.9 .. 0.9 | the same where FEEDBACK 2 is a mix (D4) |
| `FilterCutoff` | `FilterCutoffHz` | 20 .. 20000 Hz | Shadow B, Cycloid A |
| `ModFxLevel` | `ModFxLevel` | 0 .. 1 | Deja Vu A ("envelope-controlled output"): path A's level, which is the one heard at the A end |
| `EchoFxLevel` | `EchoFxLevel` | 0 .. 1 | path B's level; Deja Vu A used it first and measured exactly zero |
| `None` | - | - | the default, and every program with no evidence |

The offset law is one line, applied to the destination's value before the engine consumes it:

```
offset   = envelope * follow * amount * span(destination)
applied  = clamp(destinationValue + offset, itsRange)
```

`envelope` (id 15, 0..1) stays the player-facing sensitivity, so 0 makes the feature inert
whatever a program asks for. `span` is the parameter's own range, except for
`FilterCutoff` where it is ±4 octaves - the placeholder's existing interval in
`CoreEngine.cpp`, kept because a cutoff is heard in ratios, not hertz. That exception is a
choice, not a measurement.

`follow` is the existing one-pole peak follower (10 ms up, 150 ms down, left input). Those
times stay engine constants: nothing in the evidence says they are per program, and making
them program data without a measurement or a specification would be inventing a value.

Deliberately **not** destinations:

- **Panner width** (Reflexion A, Deja Vu A, Shimmer B): there is no panner in the engine.
- **Pitch glide** (Sweep A, Deja Vu A): the engine's morph duration is not pitch glide. Sweep
  is mapped to `LfoDepth` with a negative amount and that substitution is recorded in its
  row, not hidden.
- **Tuning detune** (Reflexion A, Blean A): a modulated delay's depth in milliseconds is
  what produces detune here, so the depth parameter is the target; the program table does
  not claim to detune.
- **Ring modulation** (Blean B): the envelope is not named there and there is no ring
  modulator.

## 3. The data model: two more program parameters

The processor's contract, from `PluginProcessor.h`, is explicit:

> The parameters are the single source of truth ... state is the parameter tree alone ...
> There is deliberately no second copy of the programs in the state.

An earlier draft put destinations in a `<envelope>` child of the state tree and a bespoke
`setEnvelopeTarget()` on the processor. Both contradict that contract, and the host check
asserts it (`state record: single=yes (..., programs_child=absent, ...)`). Cut. The target
travels as parameters, which the existing machinery already saves, restores, automates,
writes from a program and morphs:

- `ParameterId::EnvelopeDestination = 18`, range 0 .. 8 (one per entry in §2's table), linear
  normalisation, **stepped** interpolation. The range grew from 0 .. 7 when `ModFxLevel` was
  added, so a normalised position means a different destination than it did before that;
  nothing outside this tree has carried one. Still a numeric parameter rather than an
  `AudioParameterChoice`, so the saved state, the program rows and an automation lane keep the
  same 0 .. 8 contract, but it no longer reads as a number: its text is the destination's name
  ("Filter Cutoff", "Echo FX") and a name typed back in parses to its value, so what a host
  displays can always be entered again. The editor draws it as a chooser - a `ComboBox` of
  those nine names bound to the same parameter through `ComboBoxAttachment`, which maps the
  selected index to a normalised value by `index / (items - 1)`; the range is linear, so item
  *i* is destination *i*.
- `ParameterId::EnvelopeAmount = 19`, range -1 .. 1, linear, linear interpolation.

Both go into `kProgramParameters` in id order, which makes them program values with no new
machinery: `Program::values` is sized from `kProgramParameterCount`, `setCurrentProgram()`
writes them, `syncProgramsFromParameters()` picks them up, the editor's per-side grid grows
and the state tree carries them as ordinary entries. `Program` itself gains no fields.

What this costs, all of it visible in code:

- **InterpolationPolicy gains `Stepped`.** `MorphController::apply()` publishes one value per
  parameter from the two endpoints, and `interpolateParameter()` switches on the policy.
  `None` cannot be reused - the controller skips those ids entirely (line 50), so the value
  would never reach the engine. `Stepped` takes the nearer endpoint, which is what a
  non-interpolable choice means.
- **The engine has to understand a destination.** A `MorphFX::EnvelopeDestination` enum in
  `src/Core`, with `setParameter()` rounding id 18 to an enum and clamping it, so the engine
  stays JUCE-free and the conversion happens once per block, not per sample.
- **One destination per morph position, not one per side.** Because the controller publishes
  a single value per parameter, a morph that crosses two different destinations steps at the
  nearest endpoint. In the original each effect carries its own destination, so a pair whose
  two sides differ (Blean A detune, B ring-mod) is only half representable: the envelope
  follows the nearer side. This is a limitation of the morph model, recorded here rather
  than papered over.

The alternative - adapter-only parameters outside `ParameterId` - was rejected because the
processor's own docs define program parameters as every id except the morph group; a third
kind of parameter would need its own save, restore, program and editor paths, which is more
code for a weaker guarantee.

## 4. How the engine applies it

Paths today (`CoreEngine::processChunk`): `LfoDepthMs` and `FeedbackA` are consumed only on
path A, `Lfo2DepthMs` and `FeedbackB` only on path B, `ModFxLevel` scales A's output and
`EchoFxLevel` B's, `CrossFeedback` is the shared loop gain, and the filter runs once after the
crossfade. So:

- Path-local destinations are applied to their own parameter's target once per chunk
  (`CoreEngine::applyEnvelopeTarget`), so the per-sample loop is unchanged and no destination
  needs a new signal path.
- `EchoFxLevel` is path B's level and `ModFxLevel` path A's. Deja Vu A's "envelope-controlled
  output" points at `ModFxLevel` for that reason: its side is heard where the other path is
  faded out, and the echo level measured exactly 0.000000 there. `EchoFxLevel` stays a
  destination for a side with a B-end level to duck, but no program row uses it now.
- **`CrossFeedback` and both feedback gains.** The offset is clamped to ±0.9 (the
  parameter's range) *before* use. `limitCrossGain()` caps `cross` at 0.9 and at
  `0.95 - max(|selfA|, |selfB|)` per sample, so it bounds cross while self gains stay inside
  their range: a self gain driven to 0.9 leaves at most 0.05 of cross and the loop stays at
  0.95. What it cannot do is rescue a self gain pushed past 0.9, which is exactly why the
  clamp above is the safety measure and the limiter is not.
- The cutoff offset is folded into the cutoff parameter's target (clamped to 20 Hz ..
  20 kHz) rather than applied at `applyFilterCoefficients()`, so the coefficient update sees a
  normal smoothed cutoff. It resolves once per chunk from the previous chunk's follower, so
  the cutoff lags the level by up to a chunk - the placeholder's existing behaviour.
- `destination == None` means the follower is computed and multiplied by nothing; the
  placeholder stops being what the parameter means.

## 5. Program assignments

Implemented as one program per pair, `Pair 1` .. `Pair 16` (host indices 2-17, after `Init`
and `Slapback`). A side the manual does not name ships with `None` at amount 0 - twenty-five
of the thirty-two - which is the documented silence of the manual, not evidence that the
original switches the envelope off there. The names stay neutral because the original preset
names are a legal-review item; the pair-number-to-matrix-row mapping is in the
`kPairPrograms` comments.

| Pair | A | B | Evidence |
|------|---|---|----------|
| 1 Reflexion | `LfoDepth` +1 | `None` | "stereo envelope detune"; B unread |
| 9 Deja Vu | `ModFxLevel` -1 | `FeedbackA` +1 | "envelope-controlled output"; "input/feedback mix" |
| 12 Sweep | `LfoDepth` **-1** | `None` | "envelope decreasing glide depth" |
| 13 Shadow | `None` | `FilterCutoff` +1 | "dynamic lo-pass ... master tone control" |
| 14 Cycloid | `FilterCutoff` +1 | `None` | "dynamic stereo lo-pass across the outputs" |
| 15 Blean | `LfoDepth` +1 | `None` | "envelope detune" |

Every other pair - 2, 3, 4, 5, 6, 7, 8, 10, 11, 16 - is `None` on both sides. The pair rows
carry nothing else yet: their remaining fifteen values are the neutral defaults, because the
preset dumps (task 4) are what would supply them, so a pair row sounds like `Init` today.

Three decisions the table needed, all assumptions, because the manual supplies no values:

- **Magnitude is full travel (1.0), not a measured number.** The matrix states no magnitude
  for any of the seven and the sensitivity (id 15) is the player's control, so a program
  that guessed a fraction would be inventing a value only the dumps can supply. The programs
  therefore leave `Envelope` at 0, and an assignment acts only once the player raises it -
  which is what "1 = off" means for that control on the original.
- **Sign is stated only for Sweep.** The other six take the engine's own direction: a positive
  cutoff amount closes the filter, a positive feedback amount adds feedback, a positive depth
  amount adds modulation. Deja Vu A is negative for a mechanical reason - its destination,
  `ModFxLevel`, already sits at 1, so a positive amount would clamp there and never act.
- **Deja Vu B's "input/feedback mix" is `FeedbackA`**, the feedback gain the control matrix
  binds that side's FEEDBACK 1 to.

### What the check measured

Each row is a program selected through the host's list, that side's sensitivity raised from
0 to 1, and two twelve-block windows compared as relative difference energy
(`HostCheck.cpp`, `program envelope audio`):

| Side | Destination | Measured | Reading |
|------|-------------|----------|---------|
| 1 A | depth +1 | 1.623 | the delay moves: this is the detune |
| 9 A | Mod FX level -1 | 0.0068 | path A's level drops about 8%: audible, and small because the 0.1-amplitude test tone keeps the follower near the bottom of its range |
| 9 B | feedback A +1 | 0.101 | audible: path B's output carries 0.05 of path A through the cross-feed |
| 12 A | depth -1 | **0.000000** | inert: offsetting a depth of 0 downwards clamps at the parameter's floor |
| 13 B | cutoff +1 | 0.131 | a filter move against a 1 kHz tone, from B's 3500 Hz base |
| 14 A | cutoff +1 | 0.234 | the same move from A's 1 kHz base cutoff |
| 15 A | depth +1 | 1.675 | as 1 A |

The prediction for 9 B was zero - its own side fades path A out - and the measurement said
otherwise, because the cross-feed is a path, not a level. The comment in `HostCheck.cpp`
records that rather than quietly widening a threshold.

The one remaining zero is asserted, not tolerated: it is what the placeholder values predict,
so a change has to edit the check deliberately. Deja Vu A is the opposite story - pointed at
`EchoFxLevel` it measured 0.000000, and pointed at `ModFxLevel` (destination 8, added for
exactly this) it measures 0.0068. That is a level move of about 8% rather than a dramatic one,
because a 0.1-amplitude test tone drives the follower near the bottom of its range; the point
is that it is no longer nothing.

- **Sweep A needs a glide to decrease.** A negative amount on a depth of 0 is a no-op by
  construction. The glide is program data the dumps would supply; a non-zero depth on that
  row would be an invented number, which is why it is not there.

Twenty-five sides carry no destination, and the check reads every one of them - a program is
not allowed to guess.

## 6. What the current checks have to become

- `HostCheck.cpp:217` expects 35 parameters, with a comment explaining 23 + 12. Four new
  parameters (two ids × two sides) make it 39 and 23 + 16.
- The `state` case asserts `plugin_state` bytes and `param_entries=present`; the byte count
  moves with four more entries, and line 1069's "all 35" comment moves with it. Its
  structural claim - `single=yes`, `programs_child=absent` - stays true, because this design
  adds no child. That assertion is the reason it must not be relaxed.
- The `envelope` case sets the sensitivity and expects the render to move. It now has to set
  a destination as well, like any other parameter; there is no processor API to bypass.
- `Slapback` in `buildPrograms()` is brace-initialised with thirty numbers and needs four
  more per side (two ids), and the editor's fifteen rotaries per side become seventeen, one
  of which is a choice rather than a rotary. The layout decision stays with the
  implementation, as `Phase-3-Control-Mapping.md` says.

## 7. Verification plan

- **Core:** follower attack/release against closed-form one-pole values; the offset law per
  destination with its clamp; a feedback offset at the clamp leaves the loop limiter intact;
  a stepped parameter takes the nearer endpoint across a morph.
- **Programs:** loading a program writes eighteen values per side; save and reload in a fresh
  instance restores destination and amount; an old state with no ids 18/19 loads with
  `EnvelopeDestination = 0` and amount 0, which is inert.
- **Host check:** three envelope cases - `None` with sensitivity 1 is sample-identical to
  sensitivity 0; `FilterCutoff` with sensitivity 1 reproduces today's 23% window change;
  `LfoDepth` with sensitivity 1 moves path A's modulation and not path B's (the per-path
  claim that the destination table makes).
- **Mutations:** ignore the destination (the cutoff case passes, the depth case fails); drop
  the amount sign (the Sweep-style negative case fails); ignore `envelope` (only the
  sensitivity assertions fail).

## 8. Open questions, all of which need the unit

1. The direction of "dynamic lo-pass": does a louder input open or close Shadow B?
2. The millisecond magnitude of "detune" for Reflexion A and Blean A.
3. Whether Deja Vu A's "envelope-controlled output" is the effect level, the echo level or
   the dry/wet mix.
4. Attack and release times, and whether the original stores them per effect.
5. Whether a program whose two sides use the same effect has one envelope or two - the morph
   model above can only express one destination at a time, so this decides whether the
   limitation matters in practice.

## 9. Not in scope here

The implementation; the program inventory (task 4's preset dumps); names in shipped UI (legal
review, matrix item 7); a panner, a pitch glide, or ring modulation, which would be new DSP
rather than a destination for the envelope.
