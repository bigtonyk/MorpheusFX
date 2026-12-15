# Design: a draw near this patch (item 20)

The brainstorm row is one line: "`scramble(seed)` exists; a near draw uses the blend machinery";
the proof it asks for is "ProgramCheck: a near draw stays inside a stated distance". The item
waited on the definition of "near": what distance a player can hear and a check can measure.
This pass states that distance before the work, then scopes the slice.

## What is already there

`PluginProcessor::scramble(seed)` draws a fresh patch from `Randomizer` and writes it through
the host parameters: both ends' twenty-two Classic and thirteen Modern values, one module set
shared by both ends, and both routing grids cleared. It leaves the pair's own controls -
position, curve, both durations, the duck, the pattern, freeze, the preview and the tempo -
where they are. It is an edit on the undo stack, it takes the user row away, and it marks
both ends imported so a later tempo change does not re-resolve the drawn delays.

The morph's interpolation is already one law for a value between two patches:
`interpolateParameter()` for a parameter - linear or logarithmic travel, and `Stepped` takes
the nearer endpoint - and `interpolateMatrices()` for the routing cells, rounded to whole
percent. `captureBlend()` uses that law to turn the pair's own blend into both ends.

## The stated distance

A near draw blends the patch that is playing one quarter of the way toward a fresh draw:

- **Values.** Each end's twenty-two Classic and thirteen Modern values are
  `interpolateParameter(id, current, drawn, 0.25)`. A continuous value therefore moves at most
  a quarter of its own travel toward the fresh draw - a quarter of the range on a linear
  control, and the same quarter in logarithmic travel on a frequency control. A stepped
  control keeps its value, because the morph law takes the nearer endpoint below one half.
- **Routing.** Each cell is `interpolateMatrices(current, drawn, 0.25)`. The fresh draw's grid
  is empty, so a cell moves a quarter of its weight toward zero, rounded to the nearest whole
  percent: 40 becomes 30 and -20 becomes -15.
- **Module set.** Each end keeps its own module set unchanged. A set is a choice rather than a
  value, and keeping it is what makes the variation near in structure as well as in numbers;
  it also means a pair whose ends build different sets is not refused the way a capture is.
- **Pair controls.** Position, Curve, Curve Type, both durations, the duck, the pattern,
  freeze, the preview and the tempo keep their values, as they do for a scramble.

The quarter is `PluginProcessor::kNearDrawDistance` (0.25). It is the one number the guide
states to a player and the check measures, with its own 0.25 beside the constant so the bar
cannot move with the build. One seed on one starting pair draws the same variation on every
platform, through the same deterministic `Randomizer`.

## The slice

The press is **Near**, beside **Scramble** on the Modern page's heading row, at the right end
and Scramble to its left so the reading order is the tab order. The heading still fits at its
own size beside both buttons. The press takes the next seed from the processor's counter, the
same counter a scramble uses, so a session's draws walk one sequence and a report of a bad
draw names one seed.

`PluginProcessor::nearDraw(seed)` does the work: it pushes an undo step named "Near draw",
snapshots both ends, blends each toward the drawn end at `kNearDrawDistance`, and writes the
result through `applyEnd()` - so routing, sets and the register pairing travel with the
values and the host is told. It then marks both ends imported and ends any two-file pair or
user row, the same bookkeeping a scramble runs.

`ProgramCheck` measures the press on a pair set by hand, with different values, routing cells
of 40 and -20, and two different module sets:

- The button exists, sits inside the Modern page beside Scramble without overlapping it, and
  the heading still fits.
- Every continuous value is the quarter blend the generator names for seed 1 and moves at
  most 0.25 of its travel; every stepped value stays where it was; at least one value moved.
- The routing cells read 30 and -15; both module sets are unchanged; the pair's controls are
  unchanged.
- Undo puts every value, both cells, both sets and Position back.
- Seed 7 on the same starting pair repeats the same variation, and seed 8 differs.

## Not in this slice

- **A host parameter.** Like Scramble, the near draw is a press on the window. The values it
  writes are host parameters, so a saved project carries the result.
- **A field in a preset or a bank.** A near draw changes the pair; it does not add data.
- **A second distance control.** The brainstorm asks for one stated distance; a dial for it
  would be a second control with its own checks.
