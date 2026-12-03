# Phase 4 S5 - Expanded filter types and a reverb

S5 is the preflight's task 5: low-pass, high-pass and band-pass filter types, and a
reverb. Its gate is D6 (an in-house network is the default; nothing is vendored without a
listening comparison by a person) and D2's measured memory figure. This record fixes the
surface both halves will use, so the implementation slices are mechanical.

## 1. What exists already

`Filter` is a Direct Form I biquad with `setType()`: **0 is low-pass and 1 is high-pass**,
both real and both reachable only from code, because no parameter names the type. Every
engine instance runs one shared `Filter` after the morph crossfade and the tap's output add,
and before the dry/wet mix, so a patch's filter shapes both paths and the tap.

Cutoff and resonance are Classic program values: `FilterCutoffHz` and `FilterResonance` are
in `kProgramParameters`, so each end carries its own and the morph interpolates them
(logarithmically). A type that only one end carries follows from that, and a type that
neither end carries would contradict it.

Memory at 192 kHz stereo, one engine: A and B at 2000 ms are 3,072,032 bytes each, the tap
at 500 ms is 768,032, a total of 6,912,096 bytes (6.59 MiB). The ceiling is 8 MiB per
engine and 16 MiB for the two-graph pool, so **1,476,512 bytes (1.41 MiB) are unspent in one
engine and 2.82 MiB across a transition.**

## 2. Decision A - the filter type is a Modern id per end, stepped

`ParameterId::FilterType`, appended after `TapLevel` as id 26, in
`PluginProcessor::kModernParameters`. Its range is 0..2 with a step of 1 and a default of
0 (low-pass), and its `InterpolationPolicy` is `Stepped`: a type has no meaning between two
values, so a morph takes the nearer end, exactly as `EnvelopeDestination` does.

Refused: **a Classic program row.** The seventeen rows are the ported reference panel, the
factory table and the register bank; an eighteenth value would change all three to add a
control the reference device never had. Refused: **an engine-global type with no parameter.**
Cutoff and resonance are per end and morphed, so a global type would let A be a low-pass
while its cutoff is morphed toward B's band-pass - a filter that is neither.

The cost is the one D2 measured for every appended id: **two host parameters** (both ends),
state growth in `PluginFXState`, and a preset key per round. The host list goes from 51 to
53 and the host state from 2505 bytes; `MorphFXHostCheck` prints both, and the slice's
commit records the new numbers rather than predicting them.

Default low-pass must render **bit-identically** to today's build: the engine sets the
filter's type only when the stepped value changes, and the default value is 0, so an
untouched patch takes the same code path it always did. A check compares a render against
the same patch with the id absent, the way S1's and S2's defaults were pinned.

### 2.1 Band-pass coefficients

RBJ's constant-peak-gain form, in the same normalised shape the other two use
(`a0 = 1 + alpha`, `alpha = sin(omega) / (2Q)`):

```
b0 =  alpha / a0
b1 =  0
b2 = -alpha / a0
```

That is the 0 dB peak version, not the constant-skirt one, so a type change at a fixed
cutoff and Q keeps the passband's level instead of halving it. The coefficients replace
`b0..b2` in `updateCoefficients()`; `a1`, `a2` and the Direct Form I state are untouched,
which is what keeps the low-pass and high-pass renders unchanged.

A type change **resets the filter state** and leaves the coefficients recomputed. A
stepped value changes once, by user or morph choice, and carrying a high-pass's state into
a band-pass produces a thump where a reset produces a click at one sample. The reset is
recorded here because it is a behaviour, not an implementation detail.

### 2.2 What Decision A ships (shipped)

Engine: the coefficients, the type read at chunk boundaries, the id and its metadata.
Adapter: the pair in `kModernParameters`, the editor's Modern strip (its two type controls
are choosers, not rotaries: three names, not a number), preset schema **version 5** with
`a26`/`b26`, and a version-4 document loading low-pass, which is the silence-to-by-pass
translation the damping ids used.

Checks: low-pass bit-identical at the default, high-pass and band-pass attenuating on the
opposite side of the cutoff from their passband, a type change resetting state rather than
thumping, the type reaching the engine at both morph ends, schema round trip, a version-4
document loading low-pass, refusal of a value of 3, and `MorphFXHostCheck` reporting the new
parameter count and state size.

### 2.3 What that came to

Built as recorded, with four things settled while building:

- **The state is 2583 bytes**, up 78 from 2505 for the two host parameters, and the host list is
  53. `MorphFXHostCheck` prints both and all 20 of its fields stayed ok.
- **The editor's choosers are a third Modern row.** A's six rotaries, then B's, then one row
  with A's and B's filter-type choosers side by side; the window grows by one cell's height. A
  rotary showing 0, 1 or 2 would have been a number where three names belong.
- **Which version introduced which Modern id moved beside the list**
  (`PluginProcessor::kModernIdVersion`). S2 had two ad-hoc constants (`kDampingVersion`,
  `kDampingIdCount`) that a third family of ids would have turned into a chain of conditions;
  one table in the list's own order cannot drift from the list, and `PresetSchema.cpp` asserts
  its last entry is the version this build writes.
- **The type is read, not smoothed**, even though the parameter table requires a positive
  smoothing time for every id (20 ms, matching the other choices). `applyModulationTargets`
  and the filter both compare the rounded value against what is applied, so the smoother is
  never consulted: a 20 ms fade between 0 and 2 would be a filter that is briefly neither.

The reset on a type change is pinned by rendering the same impulse into a switched engine and
one that started at the new type: they agree to the last denormal (7e-45), where a carried
state would leave a decaying residue. Bypassing the reset fails that check.

## 3. Decision B - the reverb is an in-house feedback delay network

Per D6: no vendored algorithm, so no licence question and no listening comparison to wait
for. `ModuleType::Reverb` is id 6 (`Count` becomes 7), the mask is 32 bits and seven types
are used, so the set has room.

**Buffers.** Four delay lines in a Householder feedback matrix, 37, 41, 47 and 53 ms, all
read at their maximum length and allocated at `prepare()`, like the existing lines:

| Sample rate | Frames per line (53 ms) | Bytes per line, stereo | Four lines | One engine after | Dual graph after |
|---|---|---|---|---|---|
| 48 kHz | 2,544 | 20,352 | 81,408 | 1.73 MiB | 3.45 MiB |
| 96 kHz | 5,088 | 40,704 | 162,816 | 3.45 MiB | 6.90 MiB |
| 192 kHz | 10,176 | 81,408 | 325,632 | 6.90 MiB | 13.80 MiB |

At 192 kHz that is 325,632 bytes (0.31 MiB) of new buffer, leaving 1,150,880 bytes (1.10 MiB)
of the engine's 8 MiB and 2.20 MiB of a transition's 16. The longest line is the allocation; the
other three are shorter, which is why the measured figure will be under the table's four
equal columns and `MorphFXHostCheck` and the allocation probe are what the commit records.

**Surface.** Four Modern ids, appended after `FilterType`: decay (0.2-20 s, logarithmic),
damping (200 Hz-20 kHz, logarithmic, one-pole in each line's feedback), width (0-1) and
level (0-1, default 0). Level 0 is the bypass and the default, so a patch that never
touches the reverb renders as it did before it existed - the rule S1, S2 and S4 all
followed. Four ids are eight host parameters (53 to 61) and preset schema **version 6**;
the two bumps are separate because the surfaces ship separately.

**Placement.** After the shared filter, before the dry/wet mix, with its own level: the
filter is the patch's tone and a reverb after it is the room that tone is in. The reverb is
a `ModuleType`, so `validateTopology()` learns the rule it already implies - a reverb needs
no delay line, so it may stand alone.

**Refused for now**, and recorded as such rather than built: diffusion (all-pass chains),
predelay and modulation of the line lengths. Each costs memory or per-sample work that
would have to come out of the figures above, and the DSP specification asks for them to be
*documented*; the first shipped network is the one that fits D2's ceiling with room left.

### 3.1 What that came to (shipped)

Built as recorded, with four things settled while building:

- **The four lines measure 273,536 bytes at 192 kHz stereo**, not the 325,632 the table above
  charged. The table was the worst case - four copies of the 53 ms line - and each line is
  allocated at its own length: 7,108 + 7,876 + 9,028 + 10,180 frames (each with the delay
  line's four guard frames) times two channels times four bytes. At 48 kHz the four are 68,480
  and at 96 kHz 136,832; mono at 192 kHz is 136,768. The engine goes from 6,912,096 to
  7,185,632 bytes (6.85 MiB of the 8 MiB ceiling), leaving **1,202,976 bytes (1.15 MiB)**, and
  a transition to 14,371,264 (13.71 MiB of 16, 2.29 MiB left). `MorphFXDelayTest` asserts the
  four figures and prints the comparison with the prediction.
- **The network is skipped entirely at level 0**, rather than fed with its output muted: no
  reads, no writes, no adds, so a patch that never touches the reverb does the work it did
  before the module existed, and the level-0 render is bit-identical to the same patch with
  the other reverb controls at their extremes. Reaching 0 clears the tail once, so turning it
  back up cannot replay a tail from before the mute.
- **Width is the engine's, not the network's.** Each channel runs its own four lines, so the
  network returns two wet samples; width is mid/side on them (`mid ± width · side`), 0 being
  the mono sum and 1 the two channels as produced. That is why S5b adds destinations to no
  matrix row and no parameter to the network itself.
- **Damping is bypassed at 20 kHz**, like each path's tone control, and each line's decay gain
  comes from its own length (`10^(-3 L / T60)`), so four different lengths decay together. The
  Householder matrix is one sum and one subtraction per line, so a 4×4 mix is four adds and
  four multiplies per frame.

The adapter surface came to: host list **53 → 61** (eight parameters, 3 + 34 + 22 + 2), host
state **2583 → 2903 bytes** (+320, 40 a parameter), preset schema **version 6** with a
version-5 document loading at level 0 and the 2 s default decay, and the editor's Modern strip
split into two rows of five per end (ten rotaries each) with the filter-type row kept below
them; the window grew two rows rather than one, because a ten-control row would put a
62-pixel rotary on "Reverb Damping".

**The checks** at this tree: `all_build` exit 0, no warnings; `DelayTest` **100 PASS** (twelve
reverb cases: the level-0 bypass, a tail outliving its input, the level's square law, decay
length, damping's high end, width mono/spread, the network hearing the filtered signal, reset,
no allocations, the four memory figures, the module standing alone in a topology, and the
longest decay falling rather than sustaining); `MorphFXPresetCheck` **59 PASS**; 
`MorphFXProgramCheck` **59 PASS** (the reverb reaching the engine at both morph ends); the
`MorphFXRegisterCheck` bank unchanged at 109; `MorphFXHostCheck` `parameters: 61`,
`state: 2903 bytes`, all 20 `RESULT` fields ok.

## 4. Order of work

| Step | What ships | Why it comes first |
|---|---|---|
| S5a | Filter types: band-pass, the id, the adapter surface, schema v5 - **shipped** | Small, no new buffers, and it pins the pattern the reverb's parameters will copy |
| S5b | The reverb: module, buffers, four ids, schema v6 - **shipped** | Needs S5a's parameter and schema pattern, and its own memory measurement |

Each step ends with its own checks and its own paragraph in the preflight's verification
note; neither is committed with a predicted number.

## 5. Open

- A listening comparison against a vendored reverb, by a person, per D6. Nothing here
  forecloses it: the module type, buffers and parameters are the shape any implementation
  needs.
- Diffusion, predelay and modulation, refused above on cost rather than on quality.
- Whether the filter type belongs in the Classic reference after all - the ported device's
  panel is the constraint, not the DSP. S5a put it in the Modern strip, as recorded.
- The band-pass is one biquad, so its skirts are 12 dB/octave and a resonance above ~10 starts
  to narrow the passband audibly. That is the constant-peak form working as specified, not a
  defect, but a steeper band-pass would be a different filter rather than a different setting.
- Pitch (S6) still needs D5's evaluation before anything is chosen; that is a different
  slice and this record does not touch it.
