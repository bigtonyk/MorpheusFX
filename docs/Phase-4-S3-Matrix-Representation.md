# Phase 4 S3: the modulation matrix's representation

Phase 4 task 2 is "add modulation sources and routing matrix"; its gate is D3 in
`Phase-4-Preflight.md`, which refused to pick a representation before a record existed. D3's
number: four sources by nine destinations is 36 entries, and 36 entries at two host parameters
each would add 72 parameters to a host list of 39. This record settles what the matrix is,
what it costs, and what it refuses. It writes no DSP and changes no parameter, state or preset
byte; S4 is the slice that implements it.

## 1. The surface it has to cover

**Sources.** Three exist, each already applied somewhere in the chunk (`CoreEngine.cpp`):

| Source | Id | Control | Applied |
|--------|----|---------|---------|
| LFO 1 | 6 | `lfoDepth`, 0-2000 ms | per frame, into path A's delay time |
| LFO 2 | 17 | `lfo2Depth`, 0-2000 ms | per frame, into path B's delay time |
| Envelope | 15 | `envelope` (sensitivity), 0-1 | per chunk, through one destination and a signed amount |

**Destinations.** The stepped `EnvelopeDestination` enum's eight real values, each with the
span that one unit of amount moves and the direction it moves it (the constants are
`CoreEngine.cpp` 30-32 and the `move()` calls):

| Destination | Parameter | Span of one unit | Direction |
|-------------|-----------|------------------|-----------|
| `LfoDepth` | `lfoDepth` | 2000 ms | positive adds depth |
| `Lfo2Depth` | `lfo2Depth` | 2000 ms | positive adds depth |
| `FeedbackA` | `feedbackA` | 1.8 | positive raises feedback |
| `FeedbackB` | `feedbackB` | 1.8 | positive raises feedback |
| `CrossFeedback` | `crossFeedback` | 1.8 | positive raises the cross gain |
| `FilterCutoff` | `filterCutoff` | 4 octaves | positive closes the filter |
| `EchoFxLevel` | `echoFxLevel` | 1.0 (the range's width) | positive raises the level |
| `ModFxLevel` | `modFxLevel` | 1.0 (the range's width) | positive raises the level |

So the grid is **3 sources by 8 destinations = 24 cells**, not the 36 D3 sketched: that figure
assumed a fourth source the plan's task 2 leaves to a later slice, and counted `None` as one
of the nine destinations. `None` is the absence of a cell, not a cell.

## 2. The candidates, and what each costs

**C1 - one depth parameter per entry.** A real cross-product, automatable per cell. 24 cells =
24 appended engine ids (26 -> 50) and **48 host parameters** (51 -> 99), because every program
value exists twice. State grows by about 53 bytes per id - S1 and S2 together added six ids,
twelve host parameters and 317 bytes of host state, which is 26 bytes a parameter - so about
**1.3 KB**, and the parameter list nearly doubles for a matrix a user may fill with three
cells.

**C2 - a grid in program data, one depth parameter per source.** D3's preferred candidate. It
keeps per-source automation and moves routing into data. Cost: two ids per new source (depth
and stepped destination), so a fourth source would be 4 host parameters.

**C3 - a grid in program data and no new parameters.** What this record settles. Every source's
depth already exists: `lfoDepth` and `lfo2Depth` are the LFOs' amplitude in milliseconds, and
`envelopeAmount` is the envelope's signed depth. A cell does not need its own control; it needs
a share of the destination's span, which is data.

| | C1 | C2 | C3 |
|---|---|---|---|
| New engine ids | 24 | 0 now, 2 per new source | 0 |
| Host parameters | 51 -> 99 | 51 (+4 per new source) | **51** |
| Host state added | ~1.3 KB | one element per source row | **one element per pair** |
| Per-entry automation | yes | no | no |
| Per-source automation | yes | yes | yes (the existing depths) |

## 3. The decision

**M1 - No parameter per entry.** C1 is refused on its host-parameter count. That count is the
same ceiling D2 states: a module may append four ids without a new measured figure, and this
one would append twenty-four. Automation granularity belongs to the sources, which already
have it.

**M2 - The matrix is a fixed 3x8 grid of signed fractions in program data.** One `int8` per
cell in RAM (24 bytes a configuration, 48 for a pair), holding -100..100: the share of the
destination's span, with the sign as polarity. A cell is a *quantity*, like `envelopeAmount`,
not a choice, so it is compared and clamped like one. The grid is per morph end, because a
matrix that could not differ between A and B would not be worth persisting.

**M3 - The stepped pair is a virtual cell of the envelope's row.** The envelope's
`EnvelopeDestination` and `EnvelopeAmount` stay parameters, and the engine reads them as one
more cell of the envelope's row: a cell whose destination comes from the parameter and whose
weight is `envelopeAmount` - sign and size both. So the row is a set of cells, one of which is
automatable and the rest of which are data - not two mechanisms that happen to meet. That is
why a version-3 document needs no translation: its pair *is* the row, evaluated per chunk
instead of stored. A grid cell at the same weight must render identically to the pair, and S4
tests that identity (`Phase-4-S4-Matrix-Cells.md` §4), because it is the fold done early.

The weight is the amount rather than a fixed 1 with the amount as a row depth, and that is
deliberate: a row depth would make a cell inaudible until the Classic amount was raised, which
would tie Modern routing to a control the cell is supposed not to need.

A destination reached by two cells sums, so it is louder rather than ambiguous, and the sum is
clamped by `clampParameterValue()`, the one place that already guarantees a target stays inside
its range. The editor should refuse to create a cell duplicating the pair's destination rather
than let a user discover the sum. Nothing that exists changes meaning, so every stored program,
register and v3 preset plays as it did.

**Why the pair is not folded into the grid at version 4.** It is the tidier end state, and it
is not available at this version. Ids 18 and 19 are host parameters, so hosts automate them,
and the morph writes the stepped destination through `interpolateParameter()`. An engine that
read only stored cells would make both a no-op - automation of a Classic control would silently
stop working. An engine that mirrored the parameters into cells instead would have any
automation pass or morph crossing overwrite the row's Modern cells with the pair's single
destination, just as silently. Folding needs the two ids *retired*, which removes the Classic
destination chooser and every project's automation for it: a breaking version, and a
Classic-surface change this phase's approval does not cover. The virtual cell is that fold,
costing one expression per chunk instead of a schema break.

**M4 - Weights interpolate across a morph.** The destination *set* is the union of both ends
with zero weight past an end, so a cell that exists only at B fades in over the transition
rather than switching on at the midpoint. Rationale: a fraction of a span is a continuous
quantity, which is `InterpolationPolicy::Linear`; the stepped policy belongs to choosing among
destinations, which is what `EnvelopeDestination` is for. This rule is settled here because
storing a grid per end forces the question.

**M5 - It is versioned in both places it is stored.** Host state gains one `<MATRIX
version="1">` element with a sparse set of cells per side, so a project written before it
reads as an empty matrix. The preset document moves to **version 4** with a sparse `matrix`
block - cells as `{source, destination, depth}`, only non-zero cells written - so a preset
that never routes anything is the document it was. A version-3 document loads with an empty
matrix, which is what it described; the reader's all-or-none rule covers a cell with an
unknown destination, an unknown source, a depth outside -1..1 or a non-finite value.

## 4. What it costs

- **Parameters:** none. The host list stays at 51, the engine at 26 ids, and the state grows by
  one element rather than by a parameter block.
- **Memory:** 48 bytes per A/B pair in RAM. No buffer, no latency, nothing per sample.
- **CPU:** an empty row is one test per source per chunk, not per frame, so a patch that does
  not use the matrix costs what it costs today. A full grid is at most 24 target writes per
  chunk - the same `setTarget()+clamp` the envelope already does once - and still nothing per
  sample. That keeps the plan's "an unassigned source still costs nothing per sample" rule.
- **Resolution:** 1% of a span per step. A 4-octave cutoff destination therefore moves in
  steps of about 0.04 octave, which is finer than the parameter's own automation curve.

## 5. What S4 must not change, and how it proves it

- **The default render.** An empty grid on both ends renders sample-identically to the engine
  before the matrix - the same check S1 and S2 use for their defaults, over a render with every
  source active.
- **A routed cell is deterministic.** The same document loaded twice renders identically, and a
  cell's effect is the span it claims: a full-weight envelope cell at `FilterCutoff` moves the
  cutoff by the same 4 octaves the stepped pair moves it by.
- **Sums clamp.** A cell and the stepped pair aimed at the same destination stay inside the
  parameter's range.
- **The pair is a cell.** A render with `envelopeDestination` = D and amount x is
  sample-identical to the same render with the destination at None and a single grid cell at D
  of weight x. That identity is what would let a later version fold the pair into the data
  without changing a sound, and it is the assertion that keeps M3 honest.
- **Older documents are unchanged.** A version-3 preset with `envelopeDestination` and
  `envelopeAmount` set loads with an empty matrix and renders as it did at S2.
- **Bad data is refused, not folded.** An unknown destination, an unknown source, a duplicate
  cell or a non-finite depth fails the load with the reader's error, and nothing is applied.

## 6. Open, and who has to settle it

1. **Per-entry automation.** Refused here (M1), not forbidden forever. If a workflow needs one
   cell automated independently of its source's depth, the next representation is C2's
   per-source pair per row, not 24 ids.
2. **The Modern editor's matrix surface.** A grid of 24 cells needs a page, not the Classic
   panel; whether it is a grid, a list of active cells, or a per-source menu is a design
   question for the slice that draws it.
3. **A fourth source.** The DSP specification asks for "additional LFOs and envelope sources";
   a source with an existing depth costs 8 cells, one that needs a depth costs two ids. The
   grid's width is fixed at construction, so the source count is the number that must be chosen
   before S4 writes the struct.
4. **Folding the envelope's stepped pair into the data.** Blocked, not merely deferred: while
   ids 18 and 19 stay host parameters the pair cannot become stored data without either killing
   their automation or having every automation pass and morph crossing overwrite the row (M3).
   The condition that would unblock it is retiring both ids in a breaking version, which is a
   Classic-surface change, not a UI improvement.
5. **The HaloLoop bridge.** It reads the same document (Phase 5); the matrix block is written
   in engine vocabulary for that reason, but no second implementation exists to check it
   against yet.

## 7. Verification

Docs only: no source, parameter table, state layout or preset writer changed, so nothing was
rebuilt or re-run for this record. The figures it quotes come from the trees named beside them:
the parameter and state counts from `MorphFXHostCheck` at S2 (`51`, `2505 bytes`), the spans
from `CoreEngine.cpp` at the same tree, and the test counts from the S2 run (`DelayTest` 76
PASS, `MorphFXProgramCheck` 54, `MorphFXPresetCheck` 37, `MorphFXRegisterCheck` ok,
`MorphFXHostCheck` all 20 `RESULT` fields ok).
