# Phase 3 task 1: source and verification matrix

The Classic inventory cannot be implemented from memory or from program names. This
matrix records what the sources actually establish about the original Lexicon Vortex -
its 32 presets in 16 A/B pairs, its 16 shared parameters and their ranges - and marks
every entry with how it is known. The pairs and the seven envelope roles reach the plugin
through the register bank and the pair programs; the 512 stored values below are not in the
plugin, because no source prints them, and the two working programs in
`docs/Phase-3-Classic-Mode.md` are still placeholders.

Accessed 2026-11-26. "Original" below means the Lexicon Vortex, not this project.

## How entries are graded

- **Verified** - Stated in the primary manual (S1) and, where noted, corroborated by a
  second source.
- **Reported** - Stated only by a contemporaneous review (S3/S4), not the manual.
- **Inferred** - Follows from verified facts by elimination or ordering, with the
  reasoning given.
- **Assumption** - This project's choice, with no source support. Must be resolved or
  recorded as a deviation before a preset based on it ships.
- **Needs person / hardware** - Cannot be settled from documents; a person with the unit
  (or the printed manual page) has to answer.

## Sources

- **S1** (*Lexicon Vortex User Guide*, Lexicon part 070-10646, © 1995; full text at
  `https://manuzoid.com/manuals/YGr4r-Lexicon%20VORTEX%20Owner's%20manual`, partial at
  `https://manualzilla.com/doc/6910189/vortex-user-guide`) - Preset/register structure, 16
  parameters and their documented behaviour, echo-division rules, morph rates, maximum delay,
  per-preset effect descriptions.
- **S2** (*Vortex Basic Op* quick guide,
  `https://lexiconpro.com/en-US/product_documents/vortex_basic_oppdf`) - Preset/register
  structure, 1-64 ranges, morph duration 10 s to .01 s.
- **S3** (Sound On Sound review, `https://www.soundonsound.com/reviews/lexicon-vortex`) - Two
  banks of 16 presets, A/B pairing, morph up to 10 s, tap tempo.
- **S4** (Music Technology, July 1994, "Pan Handler",
  `https://www.muzines.co.uk/articles/pan-handler/8081`) - Two banks of 16 presets and two of
  16 registers, morph speed independent, pedal control of one of 14 parameters.
- **S5** (Loopers-Delight spec page,
  `https://loopers-delight.com/tools/vortex/vortexspecs.html`) - 32 effects in 16 A/B pairs,
  parameter list, I/O.
- **S6** (Tape Op review, `https://tapeop.com/reviews/gear/24/vortex-effects-processor`) -
  Qualitative only; used for nothing load-bearing.

No source prints the **stored parameter values** of the 32 presets. The manual describes
each effect's structure and how its controls are wired, and occasionally quotes a value
(Choir B MIX = 17), but a full dump is not in any document found.

## Structure and pairings

- **32 presets, in two banks, numbered 1A-16A and 1B-16B** (Verified) - S1 p.10 - "32
  permanent presets, arranged in two banks, and numbered 1A-16A and 1B-16B".
- **16 A/B pairs; A and B versions are matched into fixed pairs in the presets** (Verified) -
  S1 p.10, S3, S4.
- **32 user registers, shipped holding a duplicate set of the presets; registers may be paired
  freely** (Verified) - S1 p.10 - "you can set up your own pairing system in the registers".
- **All 32 effects share the same 16 parameters** (Verified) - S1 p.1, p.11, S2.
- **The A/B button morphs between the two effects rather than switching banks** (Verified) -
  S1 p.16, S2.
- **Morph rate is stored per effect; A and B rates are independent and combine to set the
  total duration** (Verified) - S1 p.16-17 - "The combined morph rates set for A and B
  determine the total length of time a morph will take".
- **Total morph duration spans 10 s (rate 1) to 0.01 s (rate 64)** (Verified) - S1 p.12, p.17;
  S2; S3.
- **Maximum delay: 923 ms on one echo, 1846 ms when the two delay lines run in series**
  (Verified) - S1 p.15.
- **The unit has no MIDI port** (rear panel lists inputs, outputs, footpedal, footswitches,
  A/B relay, power) (Verified as an absence in S1 p.4 and S5; **Needs person / hardware** to
  confirm on a unit) - Absence claims are the weakest kind of verification.

The absence of a digital dump path matters: preset values cannot be extracted by sysex,
so task 4 depends on a person reading values from the front panel or on the owner
accepting a listening-based approximation.

## Control matrix: the 16 original parameters

"Ours" is the parameter in `src/Core/Parameter.h` that would carry the control, with its
documented range; a dash means this project has no counterpart. What the manual says
the control does, and the verdict on the mapping, are in the notes under the table, one
per row.

| # | Original control | Ours |
|---|------------------|------|
| 1 | MIX | - |
| 2 | OUTPUT | - |
| 3 | MOD FX LVL | - |
| 4 | ECHO FX LVL | - |
| 5 | MORPH A/B | `MorphDurationMs` (1-30000 ms) + `MorphCurve` |
| 6 | ENVELOPE | - |
| 7 | ECHO 1 / | `DelayTimeAMs` (0-2000 ms) |
| 8 | ECHO 2 / | `DelayTimeBMs` (0-2000 ms) |
| 9 | FEEDBACK 1 | `FeedbackA` (-0.9 to 0.9) |
| 10 | FEEDBACK 2 | `FeedbackB`, `CrossFeedback` |
| 11 | RATE 1 | `LfoFrequencyHz` (0.01-20 Hz) |
| 12 | DEPTH 1 | `LfoDepthMs` (0-2000 ms) |
| 13 | RESONANCE 1 | `FilterCutoffHz` / `FilterResonance` |
| 14 | RATE 2 | `Lfo2FrequencyHz` (0.01-20 Hz) |
| 15 | DEPTH 2 | `Lfo2DepthMs` (0-2000 ms) |
| 16 | RESONANCE 2 | `FilterCutoffHz` |

- **1, MIX** - Balance between the effect (ECHO FX LVL + MOD FX LVL) and dry. 1 = 100% dry,
  64 = 100% wet; stored per effect. Verified behaviour; **no counterpart**.
- **2, OUTPUT** - Output level of the mix signal. Verified behaviour; no counterpart (host
  output gain covers it).
- **3, MOD FX LVL** - Level of the modulation portion; 1 = off. Verified behaviour;
  **no counterpart**.
- **4, ECHO FX LVL** - Level of the echo portion; 1 = off. Verified behaviour;
  **no counterpart**.
- **5, MORPH A/B** - Morph rate, 1 = 10 s, 64 = 0.01 s; independent per effect and
  stored. Verified behaviour; duration mapping is an **Assumption**; a slot carries its
  effect's rate and a pair's two rates are applied.
- **6, ENVELOPE** - Dynamic sensitivity, 1 = off, 64 = max, derived from the left input
  when both are used. Verified behaviour; **no counterpart** (no envelope follower in the
  core).
- **7, ECHO 1 /** - Rhythmic division of the tapped interval: with a whole-note tap, 4 =
  quarters, 8 = eighths, ... 64 = sixty-fourths; default tap is a quarter note at 65 bpm;
  tap up to 28 s. Verified source behaviour; **Assumption**: free-running ms, no tempo sync.
- **8, ECHO 2 /** - Same, for the second delay line. As above.
- **9, FEEDBACK 1** - Feedback to ECHO 1; per effect it is a gain, a total feedback level,
  or an input/feedback mix (1 = no feedback, 64 = only feedback, i.e. infinite repeat).
  Verified semantics; **Assumption**: one numeric mapping across effects whose meanings
  differ; implemented as the loop gain, with row 10 as the blend.
- **10, FEEDBACK 2** - Feedback to ECHO 2; in several effects a feedback/cross-feed *mix*
  (1 = all ECHO 1 feedback, 64 = all ECHO 2 feedback) or a cross-feed gain. Verified
  semantics; **Assumption**: splitting one control into two; implemented as a blend between
  self and cross feedback.
- **11, RATE 1** - Speed of modulation 1: 1 = 0.1 Hz, 64 = 100 Hz; high rates produce
  ring modulation. Verified endpoints; **range mismatch** (core stops at 20 Hz); implemented
  with the panel above 49 clamped to 20 Hz, and a slot playing the clamp saying so.
- **12, DEPTH 1** - Amount of modulation; effect-specific (chorus depth, pan width, detune
  depth, vibrato predelay). Verified as effect-specific; **Assumption**: ms depth;
  implemented as a geometric 0.1-2000 ms span, whose endpoints are chosen.
- **13, RESONANCE 1** - Effect-specific: resonance gain, cross-resonance mix, tuning, or a
  filter cutoff (Shadow B, Cycloid). Verified as effect-specific; **Assumption**: mapped to
  filter cutoff/Q where the effect has a filter; implemented as a cutoff role on Cycloid
  A/B, with cross-resonance, tuning and the right-hand cutoff unmodelled.
- **14, RATE 2** - Speed of modulation 2. Verified endpoints; implemented through the same
  law and clamp as RATE 1, with the same flag.
- **15, DEPTH 2** - Amount of modulation 2. Verified as effect-specific; **Assumption**: ms
  depth; implemented through the same law as DEPTH 1.
- **16, RESONANCE 2** - Effect-specific, second modulator. Verified as effect-specific;
  **Assumption**: mapped to filter cutoff where the effect has a filter; implemented as the
  same role on Shadow B, unplayed elsewhere.

### Ranges at a glance

Every parameter is displayed as an integer from 1 to 64 (S1 p.11: "Each parameter has a
range of control which is displayed as 1-64"). What sits between the endpoints is mostly
not documented, so the curve column is where assumptions would begin.

| Control | Scale | Documented endpoints | Curve between them |
|---------|-------|----------------------|--------------------|
| MIX | 1-64 | 1 = 100% dry, 64 = 100% wet | Undocumented |
| OUTPUT | 1-64 | none stated | Undocumented |
| MOD FX LVL | 1-64 | 1 = off; 64 not stated | Undocumented |
| ECHO FX LVL | 1-64 | 1 = off; 64 not stated | Undocumented |
| MORPH A/B | 1-64 | 1 = 10 s, 64 = 0.01 s | Undocumented (rate-like, so not linear in time) |
| ENVELOPE | 1-64 | 1 = off, 64 = maximum sensitivity | Undocumented |
| ECHO 1 /, ECHO 2 / | 1-64 | divisions of the tap interval: with a whole-note tap, 4 = quarters, 8 = eighths, ... 64 = sixty-fourths; default tap = quarter note at 65 bpm, up to 28 s | Division chart only partly extracted (p.15) |
| FEEDBACK 1, FEEDBACK 2 | 1-64 | effect-specific: 1 = no feedback / 64 = only feedback (infinite repeat) where the control is an input/feedback mix; elsewhere a gain with no stated endpoints | Undocumented per effect |
| RATE 1, RATE 2 | 1-64 | 1 = 0.1 Hz, 64 = 100 Hz; high rates ring-modulate | Undocumented (ratio-like, so not linear in Hz) |
| DEPTH 1, DEPTH 2 | 1-64 | effect-specific amount (chorus depth, pan width, detune depth, vibrato predelay); no endpoints stated | Undocumented per effect |
| RESONANCE 1, RESONANCE 2 | 1-64 | effect-specific (resonance gain, cross-resonance mix, tuning, filter cutoff); no endpoints stated | Undocumented per effect |

### What this exposes

- **The original has 16 controls; the core had 11 parameters when this matrix was written.**
  Eight original controls then had no counterpart at all (MIX, OUTPUT, MOD FX LVL, ECHO FX
  LVL, ENVELOPE, RATE 2, DEPTH 2, RESONANCE 2), and the two ECHO / controls differ in kind:
  tempo-relative divisions against free-running milliseconds.
- **Two LFOs, not one.** Several presets give the two sets different jobs - left and
  right, glide and stationary tap, feedback and cross-feed amplitude - and each side's
  description names RATE, DEPTH and RESONANCE 1 *and* 2. A single `LfoFrequencyHz` cannot
  represent that; `RATE 2`, `DEPTH 2` and `RESONANCE 2` are the most load-bearing missing
  controls after ENVELOPE.
- **Cross-feedback is not a separate original control.** Where the original needs
  cross-feed, FEEDBACK 2 becomes a feedback/cross-feed mix (verified in both Deja Vu
  descriptions). `CrossFeedback` is this project's decomposition, and every preset that
  uses FEEDBACK 2 as a mix will need a mapping rule.
- **The filter is an effect, not a global control.** Lo-pass filtering appears in Shadow B
  (RESONANCE 2 = cutoff) and Cycloid (RESONANCE 1/2 = left/right cutoff), modulated by
  RATE/DEPTH. `FilterCutoffHz` and `FilterResonance` exist for those effects; they are not
  a global tone control in the original.
- **The morph model differs.** The original stores one morph *rate* per effect, and the
  pair of rates sets the duration; this project has one duration, one curve and a manual
  position. `MorphCurve` has no original counterpart.
- **Delay range.** Original maximum is 923 ms per line (1846 ms in series); our range is
  0-2000 ms per line, so the parameter range is wider than the original and cannot be
  mapped one-to-one.

## Program matrix: the 16 pairs

A/B content is quoted from the manual's effect descriptions where it was readable. "A/B
content" is about *structure*, not stored values - the description says how the controls
are wired, not what the preset sets them to. The content and the verdict for each pair
are in the notes under the table.

| # | Name |
|---|------|
| 1 | Reflexion |
| 2 | Atmosphere |
| 3 | Orbits |
| 4 | Centrifuge |
| 5 | Aerosol |
| 6 | Mosaic |
| 7 | Maze |
| 8 | Duo |
| 9 | Deja Vu |
| 10 | Choir |
| 11 | Shimmer |
| 12 | Sweep |
| 13 | Shadow |
| 14 | Cycloid |
| 15 | Bleen |
| 16 | Fractal |

- **1, Reflexion** - A: stereo envelope detune into dual echoes, each feeding an
  independent auto-panner; A is a moderate doubling on loud attacks with alternating
  eighth/eighth-triplet echoes. Name **Inferred** (manual ordering, see below) -
  **Needs person / hardware**; A verified, B not read.
- **2, Atmosphere** - B: two modulators, each with a gliding tap and a stationary tap;
  RESONANCE 1 mixes the taps, RESONANCE 2 tunes the stationary taps. Name verified (in-text
  "2 ATMOSPHERE B"); B verified, A not read.
- **3, Orbits** - A has faster orbits, B slow orbital paths - same effect, different
  settings. Name verified ("Preset 3 ORBITS"); both sides verified.
- **4, Centrifuge** - Two rotary effects, one per input, into stereo echoes; A and B differ
  in settings (B cross-feeds and FM-modulates RATE 1). Name verified; both sides verified.
- **5, Aerosol** - A: two interacting modulators into a cascade looper; B: same modulators
  into a bounce echo. Name verified; both sides verified.
- **6, Mosaic** - B: four modules in series, modulation and echo accumulating. Name
  verified; B verified, A not read.
- **7, Maze** - A: a panner sprays the mono mix into a stereo modulator and a stereo echo
  pair. Name **Inferred** - **Needs person / hardware**; A verified, B not read.
- **8, Duo** - B is a dual-echo configuration (used as the manual's tap example). Name
  verified; B partly verified, A not read.
- **9, Deja Vu** - A: cascade looper with envelope-controlled output into a panner and
  stereo glide (panner/glide off in the preset); B: envelope controls the input/feedback mix
  instead - an overdub looper. Name verified; both sides verified.
- **10, Choir** - A: Haas effect + multi-chorus + cascaded echoes; B re-orders them, MIX =
  17 (nearly dry). Name verified; both sides verified, one value quoted.
- **11, Shimmer** - B: amplitude modulation combined with echo auto-panning, resonator
  tuning on RESONANCE 2. Name verified; B verified, A not read.
- **12, Sweep** - A: stereo glide into cross-feed echoes, envelope decreasing glide depth.
  Name verified; A verified, B not read.
- **13, Shadow** - A: cross-resonance modulator in parallel with cross-mix echoes with
  high-cut filters in the feedback paths; B: a dynamic lo-pass filter as master tone
  control. Name verified; both sides verified.
- **14, Cycloid** - A: dynamic stereo lo-pass filter across the outputs; B: the cross-mix
  echoes feed the filter instead. Name verified; both sides verified.
- **15, Bleen** - A: envelope detune; B: ring-modulated echo feedback - completely
  different structures. Name verified ("Preset 15 BLEEN"); both sides verified.
- **16, Fractal** - Not read; the description page (p.56-57) was not in the extracted
  text. Name **Inferred** - **Needs person / hardware**; content unverified.

Name numbering: the manual's descriptions run in the order Reflexion, Atmosphere, Orbits,
Centrifuge, Aerosol, Mosaic, Maze, Duo, Deja Vu, Choir, Shimmer, Sweep, Shadow, Cycloid,
Bleen, Fractal, and the in-text numbers confirm positions 2-6 and 8-15. Positions 1, 7 and
16 follow by elimination; that is strong but it is inference, so it is graded that way
until someone reads the printed page 2 or 10, or looks at a unit's panel.

What the front-panel label block in the OCR does *not* establish: it lists the names in
two rows over the digits 1-16, and the extraction lost the row break, so it cannot be used
to number the names.

Also unread: the processing-path chart on p.6 (stereo in/out, dual stereo, dual mono to
stereo, dual mono to dual mono, mono to stereo) assigns a path per preset. The names and
path labels survived as two lists with the association lost.

## What needs a person or hardware

Ordered by what blocks most work:

1. **A unit in hand, or a decision to proceed without one.** Without it the preset dumps
   (2), the name confirmation (3), the recordings (6), the envelope measurement (8) and the
   curves (9) are out of reach, and task 4 can only be an approximation. Items 4 and 5 need
   only the printed manual; item 7 needs a reviewer.
2. **Preset parameter dumps.** Read all 16 values for each of the 32 presets from the front
   panel (PARAMETER knob + VALUE display, values 1-64). There is no MIDI port, so this is
   manual and slow: 512 numbers. Only a person at a unit can do it. The reading sheet is
   `Phase-3-Preset-Sheet.csv`; one transcribed row becomes one entry in the adapter's
   `kPresetDump`.
3. **Number-to-name confirmation for pairs 1, 7 and 16**, plus the panel's row-to-number
   mapping - from the printed manual (p.2, p.10) or the unit.
4. **The processing path per preset** - from the printed p.6 chart, which the extraction
   scrambled.
5. **The ECHO / division chart** (p.15) - the OCR shows the table's cells out of order; the
   mapping of 1-64 to note divisions per tap interval needs the printed page.
6. **Audio references.** Recordings of each A/B pair, ideally direct, for the listening
   comparisons the plan asks for. Also the owner's judgement on how close an
   approximation is - a document cannot decide that.
7. **Legal review.** The 16 preset names and "Audio Morphing" are Lexicon's; the planning
   README requires review before public distribution and working names until then. None
   of the names should appear in shipped UI or docs before that review.
8. **Envelope follower behaviour** (attack/release, what "left input" means in dual-mono
   modes) is not specified in the manual beyond the control's purpose. Measuring it needs
   a unit and a signal generator.
9. **Parameter curves.** The manual gives endpoints for MIX, RATE, MORPH A/B and ENVELOPE
   and none for FEEDBACK, DEPTH or RESONANCE. Whether RATE is logarithmic in Hz, how MIX
   pans, and what a FEEDBACK value means in gain terms are all assumptions until measured
   against a unit.

## Decisions this matrix forces before task 2 (control mapping)

All five are now decided in `Phase-3-Control-Mapping.md`, with the reasoning and the
numbers; recorded here as pointers so the decision stays next to its evidence:

1. **Classic adds six parameters** - MIX, MOD FX LVL, ECHO FX LVL, ENVELOPE, and a second
   LFO's rate and depth (ids 12-17) - and **omits OUTPUT**, which the host's gain covers.
   RESONANCE 1/2 become per-program roles bound to the filter parameters. D1-D3.
2. **FEEDBACK 2's mix** becomes `FeedbackA = FeedbackB = g*(1-m)` and
   `CrossFeedback = g*m`, with `m = (fb2-1)/63` and `g` the loop gain from FEEDBACK 1. D4.
3. **`LfoDepthMs` stays the unit.** A morph interpolates between two endpoints and needs
   one unit; a program that means pan width or detune reinterprets the same number. D10.
4. **Morph timing keeps one duration and one curve**, derived from the two stored rates:
   duration is the sum of the ramp times, the curve places the midpoint at A's share. D6.
5. **Echo times become tempo-relative** divisions held in the program and resolved to
   milliseconds by the adapter, against host tempo or 65 bpm. D7.
