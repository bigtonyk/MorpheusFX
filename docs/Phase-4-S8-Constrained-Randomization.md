# Phase 4 S8 - Constrained randomization

Task 8 is one line in the Phase 4 plan - "add constrained randomization" - and the DSP
specification says what it must respect: graph validation, CPU budgets, gain limits and output
safety. D7 fixed the shape before any of it was written: bounds from `ParameterInfo`, the
engine's own limits and `validateTopology()`, deterministic from a seed, and never writing the
three controller-owned ids. `Randomizer` is that generator; its first consumers are the checks
in section 5, and S11's stress cases are the next.

## 1. The bounds are the table's, not a copy

A draw reads `ParameterInfo` and nothing else: `minValue`/`maxValue` are the range, and
`normalisation` decides how that range is travelled. A linear parameter is uniform across its
values; a logarithmic one is uniform in ratio, which is the travel the host draws for it, so a
cutoff lands as often near 200 Hz as near 2 kHz rather than crowding at the top. A `Stepped`
parameter is drawn as one of its whole values - `FilterType` is 0, 1 or 2 and never 1.7 -
because there is no filter between two designs.

The three limits D7 names are already in the table, so there is nothing to restate: feedback
spans -0.9..0.9, both delay times 0..2000 ms, cutoff 20 Hz..20 kHz. A range change in
`Parameter.cpp` is a bounds change in the generator, with no second table to update. Where the
engine is stricter than the table, the engine still wins where the value is used:
`limitCrossGain()` caps the coupled loop at 0.95 whatever the two self gains are, and
`sanitize()` clamps the output at 4.0.

| | Count |
|---|---|
| `ParameterId`s | 33 |
| Drawn | 30 |
| Skipped, controller-owned | 3 |
| Stepped | 2 (`EnvelopeDestination`, `FilterType`) |

## 2. Determinism

`Randomizer(seed)` runs SplitMix64 over unsigned 64-bit arithmetic: no `std::` distribution, no
floating point in the state, no dependence on the platform's library. One seed draws one
sequence of patches everywhere, which is what lets a check assert whole patches rather than a
statistical property of many, and what lets a report of a bad draw carry the seed alone. The
unit draw takes the top 24 bits of a word, which a float represents exactly.

## 3. The module set

The generator draws each of the eight `ModuleType`s at even odds and then repairs the set
against `validateTopology()` rather than drawing again: an empty set gets `DelayA`, cross
feedback gets both delays, and an LFO with no delay gets `DelayA`. Each repair is a rule the
validator states, and the answer is validated afterwards rather than assumed - a rule the repair
does not know about falls back to `GraphTopology::full()`, which the checks confirm is accepted.

That fallback is the one path that can hand back a set the generator did not draw. It exists so
that a future validation rule cannot make the generator return something invalid while the
validator is being changed in the same commit.

## 4. What a patch is

`RandomizedPatch` is a topology and two `MorphConfiguration`s, and both ends share the topology:
a randomized patch therefore always morphs parameters rather than crossfading two graphs, which
is the cheaper path the transition budget already covers. The two ends' values are drawn
independently, so a morph between them moves every drawn id.

The controller ids are skipped through `InterpolationPolicy::None`, which is what the table
already says about them - owned by the morph controller, not an A/B program value - so the
generator holds no list of the three. A parameter that becomes controller-owned is skipped
without an edit here, and a check pins that the marker covers exactly `MorphPosition`,
`MorphCurve` and `MorphDurationMs` today.

A patch carries no matrix cells: they stay empty, which routes nothing.

## 5. Verification

`src/Tests/DelayTests/RandomTest.cpp`, six checks:

- **Determinism.** Two generators from seed 20260802 draw sixteen identical patches, and the
  next seed up draws a different one.
- **The table's bounds.** Over 200 patches every drawn value lies inside its `ParameterInfo`
  range, every stepped value is whole, and every controller id still holds its default. Thirty
  ids are drawn in all.
- **The policy, not a list.** `InterpolationPolicy::None` marks exactly the three ids D7 names,
  and 64 patches leave all three at their defaults.
- **The topologies.** 500 draws all pass `validateTopology()` and honour the two structural
  rules directly - cross feedback implies both delays, an LFO implies a delay - reaching at
  least 16 distinct sets with a widest of four modules or more.
- **Safety on the engine.** Eight patches are applied to a prepared stereo engine and given a
  second of a deterministic input each: every sample is finite, the renders are audible, and the
  worst |out| stays below the engine's own 4.0 clamp rather than being saved by it - a patch
  that reached the clamp would be one whose gain limits had not held.
- **No allocation.** 512 patches are drawn inside the allocation probe, which counts zero.

`DelayTest` reports 127 `[PASS]` lines and `ALL TESTS PASSED`. Nothing else moved: no parameter
id was added (the host list stays at 65), no state element changed (3057 bytes), and the preset
schema stays at version 7.

## 6. Not in this slice

- **An adapter surface.** No button, program or host action draws a patch. The Modern editor's
  surface is still the preflight's open item 2, so S11's stress cases are the generator's caller
  until that decision exists.
- **Matrix randomization.** A patch leaves the 24 cells empty. Drawing them needs a policy for
  how many rows to set and at what depth, which is a musical decision rather than a bound.
- **A topology per end.** Both ends share a set, so a patch never crossfades. Two sets per patch
  is representable and cheap to add once a Modern editor can show what a crossfade means.
- **A budget in the draw.** Every module is prepared whether or not a topology uses it, so a
  draw cannot raise the engine's memory or its allocation; cost follows what is audible, which
  S11 measures.
- **Musical weighting.** Levels, mix and decays are uniform in their ranges - in ratio where the
  table says so - not weighted towards usable sounds. Narrowing a range is a later decision and
  belongs beside the range it narrows.
