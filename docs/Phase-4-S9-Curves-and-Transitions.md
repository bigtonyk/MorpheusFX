# Phase 4 S9 - Modern morph curves and hybrid transitions

Task 9 is one line in the Phase 4 plan - "add modern morph curves and hybrid topology
transitions" - and the preflight gates it on a curve-parameter decision, because the curve
control is one continuous power law. That decision is section 1 and it comes before any code:
the curve is the one control this slice could break for every project that already exists.

## 1. The curve-parameter decision (D8)

`MorphCurve` is 0..1, 0.5 is the straight line, and the shape is a power skew whose exponent is
`1 + 6 * |curve - 0.5|` - 4 at either end, 1 in the middle. Three things depend on that value
being a continuous shape:

- **Classic** derives it from a pair's two panel rates (`morphTiming`, D6) and writes the result
  into the parameter, so a Classic program's morph timing *is* that number.
- **Every automation lane** a host holds for `morphCurve` means a shape on that continuum.
- **The preset document** carries it as `morph.curve`.

So there were three ways to add a curve set, and two are refused:

- **Reinterpret `MorphCurve` as a selector** - refused. Every saved lane and every Classic
  program would change meaning, which is the Phase 2 lesson about widening a range applied to a
  control that is written by the adapter itself.
- **Widen or re-range the control** - refused for the same reason.
- **Append a family id and keep the old law as its default** - chosen.

`MorphCurveType` is id 33: 0..1, default 0, `InterpolationPolicy::None`. Family 0 is the power
skew, bit for bit, so every patch, project, lane and Classic preset plays what it played. The
marker also means a morph never writes it, and S8's randomizer skips it by that same policy
rather than by a new list.

What the id costs and where it lives:

| | |
|---|---|
| Host parameters | one, 65 -> 66: it is a global control, not an A/B pair |
| Host state | one parameter entry (measured in section 5) |
| Preset document | nothing - S10 owns the version bump a preset-carried family needs |
| Editor | the morph row, beside the curve it refines - it shapes a transition, not an end |

A program load writes family 0 (`writeMorphTiming`), so a Classic program can never play
through a Modern family, however the family was set before the load. That is D11's existing
rule - a load is authoritative for duration and curve - applied to the family beside them. A
Modern choice then survives state save and recall, and host automation, until the next load.

## 2. The curve set

Two families, each a continuum, rather than a catalogue of fixed names:

| Value | Family | Shape |
|---|---|---|
| 0 | Power | the existing skew: `t^p` leaving A, `1 - (1 - t)^p` arriving |
| 1 | Smooth | `t^p / (t^p + (1 - t)^p)` |

`p = 1 + 6 * abs(curve - 0.5)` in Power - the spread the power law already uses - and
`p = 2 + 4 * abs(curve - 0.5)` in Smooth.

One control, then, but not one zero point. Power's 0.5 is the straight line, which is what every
existing lane, patch and derived Classic timing reads. Smooth's 0.5 is already an S: a quarter of
the travel is a tenth of the way, and the ends reach `p = 4` - exactly the strength the first
version of this family gave them. That first version shared Power's zero point, so selecting
Smooth at the default curve changed nothing until the curve was moved as well; a chooser that
inert at its own default reads as broken, so the family changes the shape by itself and a linear
ramp stays available as Power at 0.5. Smooth is the shape the power law cannot make: it is symmetric
(`f(t) + f(1 - t) = 1`), it has zero slope at *both* ends, and it crosses 0.5 at 0.5 for every
strength. The power law has zero slope at one end only, and only when that end is the slow one.

No third family: the power family already spans ease-in through linear to ease-out
continuously, and a steeper S is the Smooth strength control, so a third name would either
duplicate a setting or differ only by steepness. A family is added when there is a shape
neither of these can make.

## 3. The transition policy (D9)

Two decisions exist today and nothing composes them: `decideMorph()` says parameter morph iff
both sets are valid and equal, and `chooseTransitionMode()` says dual-graph crossfade iff the
budget affords `kDualGraphCostRatio`. `GraphCrossfade` defaults to the dual graph whatever the
topology says, and nothing in production calls `decideMorph()` at all.

`planTransition(from, to, budget)` is that composition, in that order:

1. Either set invalid: `valid = false`. Nothing runs; the strategy and mode are the safe
   fallback, not a choice.
2. Both valid and equal: `ParameterMorph` - one graph - **whatever the budget**. The mode is
   `SingleGraphSwap`, because one graph is what runs; nothing mixes.
3. Both valid and different: `TopologyCrossfade` in the mode the budget allows.

The order is the policy: structure is decided before cost, so a starved budget cannot turn a
transition that needs one graph into a crossfade, and a generous budget cannot make a
shared-structure change pay for two.

This is "hybrid" in the DSP specification's sense (section 5): parameter morphing for shared
structure, a crossfade only for incompatible structure. It is **not** a partial hybrid that
morphs the shared modules' parameters while fading only the modules that differ. That needs a
union graph and a per-module bypass, and not every module is level-gated - the feedback gains,
the LFO depth and the filter have no level of their own - so it is the next step, not
something to guess at here.

## 4. What changed in the code

- **`Parameter.h` / `Parameter.cpp`**: id 33 appended, `Count` 34, and the table's final
  `static_assert` moved to the new last id.
- **`MorphController.h` / `.cpp`**: `MorphCurveFamily`, and `morphCurveFamilyFromValue()`,
  which rounds and clamps into the enum and reads a non-finite value as Power. The shaping
  overload `applyMorphCurve(t, curve, family)` sits beside the two-argument one, which stays
  and is family 0, so no existing call site changed. `publish()` reads the family from the
  engine beside the curve.
- **`TransitionPlan.h` / `.cpp`**: `TransitionPlan` and `planTransition()`, built from
  `decideMorph()` and `chooseTransitionMode()` rather than re-deriving either rule.
- **Adapter**: the id in the global parameter list, its name and its two texts ("Power",
  "Smooth"), the morph-row chooser, and `writeMorphTiming()` writing family 0 beside duration
  and curve.
- **`RandomTest`**: the `InterpolationPolicy::None` marker now covers four ids, and the check
  names all four - the three D7 names plus the family this slice appended.

## 5. Verification

`DelayTest` reports 133 `[PASS]` lines and `ALL TESTS PASSED`; five are new. The randomizer's
policy check now prints four controller-owned ids and still thirty drawn ones - the same table,
read through the new marker.

- **Family 0 is the old law.** Seven curve values by 101 positions compare the family-0 path
  with the two-argument function bit for bit, so nothing saved before S9 can move through this
  code. The table row is controller-owned and defaults to 0.
- **The S.** Endpoints exact in both families; `f(t) + f(1 - t) = 1` at four strengths, the
  default among them; half way always 0.5; and one percent of travel moves the shaped position
  by less than one percent at *both* ends. The power law at curve 0 fails that last one -
  0.99^4 is 0.9606 - and that is the shape the family earns its place on.
- **The default selection is an S.** At curve 0.5, Smooth maps a quarter of the travel to 0.1
  and three quarters to 0.9, Power maps them to 0.25 and 0.75, and bending the control further
  from the middle moves the shaped position further. Through the controller, three quarters into
  a 1000 ms move at the default curve, the delay is 750 ms in Power and 900 ms in Smooth.
- **Monotonic and inside 0..1** for both families at five strengths.
- **The choice.** 0.5 rounds to Smooth, 7 clamps to Smooth, -1 clamps to Power, and NaN is
  Power.
- **The controller reads it.** At curve 0, three quarters into a 1000 ms move, the delay is
  316.406 ms in Power and 987.805 ms in Smooth, and the family parameter is still where the
  host put it afterwards.

`TransitionTest` adds three:

- **A shared structure stays on one graph** on the default budget, on a budget below
  `kDualGraphCostRatio` and on a NaN budget, and the plan reports SingleGraphSwap every time.
- **A differing structure** is a dual-graph crossfade on the default budget and a single-graph
  swap on a tight one, and that answer is `chooseTransitionMode()`'s for the same budget.
- **An invalid set is refused** from either side, and two identical invalid sets are refused
  too: equality is not validity.

The adapter, at the tree this record describes:

- `MorphFXHostCheck`: `parameters: 66 (expected 66)`, `state: 3095 bytes` - 38 more than S8's
  3057, one parameter entry - and 21 `RESULT` fields ok, including
  `curve family: default "Power", 1 -> "Smooth"`.
- `MorphFXRegisterCheck` 109 PASS (`registers=ok`), `MorphFXProgramCheck` 73 PASS
  (`progbox=ok`), `MorphFXPresetCheck` 62 PASS (`preset=ok`), unchanged: the family is in
  neither a program row, a register slot nor a preset document.
- The plugin target builds with no warning from project code - the vendored shifter headers
  keep their own - and the preset schema stays at version 7.

## 6. Not in this slice

- **A partial hybrid transition.** Morphing the shared modules while fading only the ones that
  differ needs a union graph and a per-module bypass, and feedback, the LFO and the filter have
  no level to fade. D9 records it as the next step.
- **A caller in production.** Nothing changes topology yet, so `planTransition()` has the checks
  as its only consumer - the position `decideMorph()` was in. Wiring it into `GraphCrossfade`
  belongs to the first slice that changes a graph while audio runs.
- **The family in a preset.** A preset is a Classic document on schema version 7; carrying the
  family needs the version bump S10 owns. A preset load leaves the family alone, a program load
  writes Power.
- **A curve per end.** The curve and its family are global. A different departure and arrival
  shape is representable - `morphRates()` already recovers two rates from one curve - but it is
  a second surface, and the S is what the curve set needed.
- **The chooser in the Modern strip.** The strip is A/B parameters; the family is global, so it
  sits in the morph row. Moving it is part of the editor question the preflight still lists.
- **A third family.** Section 2 says what one would have to be able to draw.
