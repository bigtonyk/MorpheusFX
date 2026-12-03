# Phase 4 S8 - Constrained randomization

Task 8 is one line in the Phase 4 plan - "add constrained randomization" - and the DSP
specification says what it must respect: graph validation, CPU budgets, gain limits and output
safety. D7 fixed the shape before any of it was written: bounds from `ParameterInfo`, the
engine's own limits and `validateTopology()`, deterministic from a seed, and never writing the
three controller-owned ids. `Randomizer` is that generator; its first consumers are the checks
in section 5, and S11's stress cases are the next.

## 1. The bounds are the table's, not a copy

A draw reads `ParameterInfo` and nothing else, and maps the unit draw through
`denormaliseParameter()` - the same travel the host's knob uses. `minValue`/`maxValue` are the
range, and `normalisation` decides how that range is travelled. A linear parameter is uniform
across its values; a logarithmic one is uniform in ratio, so a cutoff lands as often near 200 Hz
as near 2 kHz rather than crowding at the top. A `Stepped` parameter is drawn as one of its
whole values - `FilterType` is 0, 1 or 2 and never 1.7 - because there is no filter between two
designs.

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
| Skipped, controller-owned | 4 (three at S8; S9's curve family is the fourth) |
| Stepped | 2 (`EnvelopeDestination`, `FilterType`) |

## 2. Determinism

`Randomizer(seed)` runs SplitMix64 over unsigned 64-bit arithmetic: no `std::` distribution, no
floating point in the state, no dependence on the platform's library. One seed draws one
sequence of patches everywhere, which is what lets a check assert whole patches rather than a
statistical property of many, and what lets a report of a bad draw carry the seed alone. The
unit draw takes the top 24 bits of a word, which a float represents exactly.

## 3. The module set

The generator draws each of the eight `ModuleType`s at even odds and then repairs the set rather
than drawing again: `repairTopology()` switches on the refusal `validateTopology()` just
returned and adds the modules that refusal names - `DelayA` for an empty set or a modulating
LFO, both delays for cross feedback. The repair sits beside the validator in
`GraphTopology.cpp` and reads its error codes, so a rule added to validation is a case added to
the repair and the two cannot drift. There is no second statement of the rules, and no set the
draw never produced.

The repair is total over its input space rather than plausible for a sample:
`test_graph_repair_finds_a_valid_set()` sweeps all 256 module subsets, checks every repaired set
validates, and checks a second repair changes nothing.

## 4. What a patch is

`RandomizedPatch` is a topology and two `MorphConfiguration`s, and both ends share the topology:
a randomized patch therefore always morphs parameters rather than crossfading two graphs, which
is the cheaper path the transition budget already covers. The two ends' values are drawn
independently, so a morph between them moves every drawn id.

The controller ids are skipped through `InterpolationPolicy::None`, which is what the table
already says about them - owned by the morph controller, not an A/B program value - so the
generator holds no list of the three. A parameter that becomes controller-owned is skipped
without an edit here, and a check pins that the marker covers exactly the controller's ids:
`MorphPosition`, `MorphCurve` and `MorphDurationMs`, plus the curve family S9 appended.

A patch carries no matrix cells: they stay empty, which routes nothing.

## 5. Verification

`src/Tests/DelayTests/RandomTest.cpp`, six checks:

- **Determinism.** Two generators from seed 20260802 draw sixteen identical patches, and the
  next seed up draws a different one.
- **The table's bounds.** Over 200 patches every drawn value lies inside its `ParameterInfo`
  range and every stepped value is whole. Thirty ids are drawn in all.
- **The policy, not a list.** `InterpolationPolicy::None` marks exactly the ids the controller
  owns - the check compares the marked set with the named one, id by id - and 64 patches leave
  them all at their defaults.
- **The topologies.** 500 draws all pass `validateTopology()` and reach at least 16 distinct
  sets; the repair they go through is swept over all 256 subsets in `TopologyTest`, so validity
  is proven rather than sampled.
- **Safety on the engine.** Eight patches are applied to a prepared stereo engine, alternating
  which end is heard so both are rendered, and given a second of a deterministic input each:
  every sample is finite, the renders are audible, and the worst |out| stays below the engine's
  own 4.0 clamp rather than being saved by it - a patch that reached the clamp would be one
  whose gain limits had not held.
- **No allocation.** 512 patches are drawn inside the allocation probe, which counts zero.

Every check here can fail: none asserts something the code guarantees by construction, so each
one names a way the generator could go wrong - a seed that is ignored, a value outside its
range, a controller id written, a draw that collapses to one set, a patch that clips, a draw
that allocates.

`DelayTest` reports 128 `[PASS]` lines and `ALL TESTS PASSED`. Nothing else moved: no parameter
id was added (the host list stays at 65), no state element changed (3057 bytes), and the preset
schema stays at version 7.

## 6. Not in this slice

- **An adapter surface.** No button, program or host action draws a patch. The Modern page and
  its set chooser exist since S13, but no control on them asks the generator for one, so S11's
  stress cases are still the generator's caller.
- **Matrix randomization.** A patch leaves the 24 cells empty. Drawing them needs a policy for
  how many rows to set and at what depth, which is a musical decision rather than a bound.
- **A topology per end.** Both ends share a set, so a patch never crossfades. Two sets per patch
  is representable and cheap to add now that S13's page shows the live end and a change in
  flight; the generator still draws one set.
- **A budget in the draw.** The draw repairs the set but never varies it, so no draw can raise
  the engine's memory; cost follows what is audible, which S11 measured at the full set. S12a
  made a smaller set cost less, so a draw of two sets would need a per-set figure.
- **Musical weighting.** Levels, mix and decays are uniform in their ranges - in ratio where the
  table says so - not weighted towards usable sounds. Narrowing a range is a later decision and
  belongs beside the range it narrows.
