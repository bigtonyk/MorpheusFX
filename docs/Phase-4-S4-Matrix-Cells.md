# Phase 4 S4: the modulation matrix's cells

Phase 4 task 2 is "add modulation sources and routing matrix". S3 decided the representation
(`Phase-4-S3-Matrix-Representation.md`); S4a implemented the data path: the cells exist, the
engine applies them, the morph interpolates them, and a project and a preset carry them. S4b
(section 8) then added the surface that edits them - an editor page and a processor setter -
without adding a parameter or a module.

## 1. What ships

- **A grid of cells.** Three source rows (LFO 1, LFO 2, envelope) against the eight real
  `EnvelopeDestination` values, one signed percent of the destination's span per cell, held per
  morph end. 24 bytes an end, 48 bytes a pair, in RAM and in the files. A cell of 0 is absent.
- **An engine that applies them once per chunk**, together with the envelope's stepped pair,
  accumulating one displacement per destination so cells add and are clamped together.
- **A morph that interpolates them**: each cell's weight moves linearly from A's to B's, so a
  cell that exists only at one end fades in rather than switching on at the midpoint.
- **Persistence**: one `<MATRIX version="1">` element in the project state, written only when a
  cell exists, and a `matrix` block in preset schema version 4, written only cells that exist.
- **A surface, in S4b** (section 8): a `Matrix` button swaps the two Classic panels for a grid
  of 24 cells per end, and `PluginProcessor::setMatrixCell()` writes a cell into the grid, the
  configurations and the host's dirty state.
- **Nothing else.** S4a added no host parameter and no `ModuleType`, and the page added neither:
  the host list stays at 51 at this slice's tree (61 after S5) and the host state at 2505 bytes
  for a patch that routes nothing.

## 2. How a cell moves its destination

A destination's displacement is the sum, over its cells, of

```
sourceLevel × (weight / 100) × span
```

where `sourceLevel` is the envelope follower's level (times the `Envelope` sensitivity) for row
2, or the LFO's own output for rows 0 and 1, and `span` is the span the stepped pair already
uses for that destination: 2000 ms of depth, 1.8 of feedback gain, 1.0 of a level's width, and
for the cutoff 4 octaves, applied as a ratio (`cutoff × 2^(-displacement × 4)`) so a cell moves
a cutoff the way a pair always has. The sum is applied to the parameter's *target*, which is
clamped into its range, so the rest of the engine keeps its one clamp.

The stepped pair is the envelope row's automatable cell: its destination comes from
`EnvelopeDestination`, its sign and weight from `EnvelopeAmount`. So a cell of weight 0.6 at
`FilterCutoff` and a pair at amount 0.6 are the same routing - the identity `DelayTest` checks
by rendering both and comparing samples. `EnvelopeAmount` is not a row depth: a cell does not
have to raise a Classic control to be audible, which is also why a cell at the pair's
destination adds rather than being shadowed by it.

LFO rows are **block rate**: the row is applied once per chunk from the LFO's last output, the
same placement the envelope already had. The LFO's own depth control remains per frame into its
path's delay time, so an LFO can modulate a delay per sample and another destination per chunk
at once. That is the one place this slice is less than a per-sample matrix, and it is the cost
of keeping "an unassigned source costs nothing per sample" (D4).

## 3. Where the cells live, and how they travel

`MorphConfiguration` gained a `MatrixGrid` beside its parameter values, so an end is still one
object: `captureFrom()`/`applyTo()` carry cells as well as ids. `MorphController::publish()`
interpolates the two ends' grids with the same shaped position it uses for parameters and
writes all 24 cells to the engine each block - zeros included, which is what clears a cell the
morph has moved away from.

The adapter holds the two grids as the source of truth (`m_matrixA`, `m_matrixB`), because
there is no parameter to read them back from. A preset import or a project load copies them
into `m_configA`/`m_configB`; the block's existing configuration sync then carries them into the
controller with everything else, and the next block publishes them.

**A program change and a register selection leave the routing alone.** A program row carries
seventeen Classic values per end and a register slot the same seventeen plus a rate; neither
carries Modern values or cells, and both selections write only `kProgramParameters`. Cells
therefore behave like the Modern ids: choosing a program changes the Classic sound and leaves
the Modern layer - damping, tap and routing - as it was. `MorphFXPresetCheck` pins that, because
the alternative (silently clearing a user's routing on a program change) is a sound the user did
not ask for.

## 4. The checks

`DelayTest` (84 checks, all passing) adds eight in `MatrixTest.cpp`:

- **A cleared cell routes nothing.** An engine whose cell was set and then cleared renders a
  full patch - every source running - bit-identically to one nobody set a cell on (max
  difference 0).
- **A cell is what the pair is.** A cell of weight 0.6 at `FilterCutoff` renders identically to
  `EnvelopeDestination` = cutoff with `EnvelopeAmount` = 0.6 - and both differ from the same
  patch with the pair at `None`, so the equality cannot be silence matching silence.
- **Deterministic.** A routed patch renders identically on a reset engine and on a second engine
  built the same way.
- **Cells sum, then clamp.** A pair at amount 0.25 plus a cell at 25 moves the 2000 ms depth
  span by 1000 ms; a pair at amount 1 plus a cell at 100 would be 4000 ms and stops at the
  parameter's 2000 ms ceiling instead.
- **An LFO row moves its destination, by its weight.** With the envelope off, LFO 1 through a
  cell at 10 moves feedback between -0.176 and +0.176 over half a second at 2 Hz: 10% of the
  1.8 gain span, so the swing is the weight's and not merely movement.
- **A slot out of range is refused, a weight is clamped.** An unknown source or destination
  returns false and changes nothing; a weight of 400 stores 100.
- **A cell that exists only at B fades in.** With the sensitivity equal at both ends so only
  the matrix differs, a 50% cell at B moved by the envelope drives the 2000 ms depth span to
  0 -> 260 -> 500 -> 760 -> 1000 ms across positions 0, 1/4, 1/2, 3/4 and 1. A switch would
  read 0, 0, 1000, 1000, 1000: replacing the interpolation with one was measured to fail
  exactly these four assertions, which is the rule the rest of S4 left untested.
- **A configuration carries its routing.** `captureFrom()` takes the two cells an engine holds,
  and `applyTo()` writes them back into a fresh engine *and* clears a cell that engine had and
  the configuration does not - so a morph end is still one object, values and cells together.

`MorphFXPresetCheck` (53 PASS) adds: a version-4 document carrying a cell, the cell reaching the
end the controller publishes at 60%, the cell round-tripping through the document, a project
state reloading it, an imported cell actually moving its destination - 64 blocks of a constant
input against the envelope's attack, which settles the 60% cutoff row at 2.4 octaves, 20000 Hz
down to 3789.4 - a program change and a register selection leaving it alone, a version-3
document loading with no cells at all, and six refusals - an unknown source, destination 0,
destination 9, a depth of 1.5, two cells for one source and destination, and a matrix that is
not an object - each leaving the parameters and both ends' cells as they were.

## 5. Cost

- **Parameters:** none. The host list stays at 51, the engine at 26 ids, and no automation
  surface grows with the grid - the count S3 refused.
- **Memory:** 48 bytes a pair in RAM; nothing per sample, no buffer, no latency.
- **CPU:** a chunk with no cells is three source checks and no destination write. A full grid is
  at most 24 loads and up to eight destination writes per chunk, the same target-and-clamp the
  envelope already did once; nothing is added to the per-sample loop.
- **State:** one element written only when a cell exists, so a project that never routes is the
  size it was (2505 bytes at S2's figures, unchanged in `MorphFXHostCheck`).

## 6. Limits and what stays open

1. **A cell is edited on its own.** S4a's "no editor surface" was closed in section 8, but the
   page edits one cell at a time and nothing else: no copying a row or an end, no clearing the
   whole grid, no typed entry outside the cell's own bar. Setting a cell to 0 is how one is
   cleared. The two ends are stacked vertically rather than shown side by side, so comparing
   them means reading down instead of across.
2. **Block-rate LFO rows.** A cell from an LFO moves its destination once per chunk, so a fast
   LFO on a cell steps at the block rate rather than gliding. Fine for feedback and depth, less
   so for a cutoff at audio-adjacent rates; a per-frame matrix target would need a smoother per
   destination and is not in this slice.
3. **Per-entry automation.** Still refused, as S3 recorded: the palette is per source, not per
   cell.
4. **A fourth source.** The grid is fixed at three rows; adding a source with an existing depth
   costs eight cells and a row constant.
5. **The pair and a cell at one destination sum.** The engine clamps, so it is safe. The page
   shows both ends, so a duplicate is visible, but nothing guards against it: a user can still
   route the envelope pair and an envelope cell to the same destination and hear both.

## 7. What the checks would still pass with broken

- **Cells could be dead and the cleared-cell check would pass.** It compares an untouched engine
  with one whose cell was set and then cleared; if both calls were no-ops the renders still
  match. What proves a cell works is the pair identity, the sum and the LFO row.
- **The identity proves equality, not correctness.** Pair and cell could share one arithmetic
  error - a doubled span, a sign - and still render identically. The absolute numbers are pinned
  next door: 0.25 + 25 = 1000 ms of the 2000 ms span, and a cell at 10 swinging a 1.8 gain by
  0.36.
- **The clamped half of the sum check cannot see addition.** At `FeedbackA` the pair alone and
  the pair plus a cell both reach the 0.9 ceiling, so an implementation where the later cell
  overwrote the pair would still read 0.9001. Addition is pinned only by the unclamped depth
  case; the clamp is pinned by the rail, not by the two together.
- **An LFO row is pinned by weight, not by row identity.** A swap between LFO 1 and LFO 2 would
  pass: LFO 2 is idle in the case, and the swing is the same either way.
- **The adapter's publish path is observed through one destination only.** `MorphFXPresetCheck`
  now runs 64 real blocks after importing the cell and reads the cutoff the engine ended on,
  so "an imported cell moves its destination" is a measured number rather than a configuration
  read. It is one cell on one destination: a routing bug that missed the other seven rows, or
  the B end, would still pass it, and the engine's own arithmetic is only covered by
  `DelayTest`'s direct API calls.
- **A refused import is compared on the parameters and both grids**, not on the engine: a
  refusal that wrote the engine and left the configurations alone would pass that comparison,
  because only a published block writes the engine's cells.
- **The fade-in pins the interpolation, not the source.** It moves an envelope row; a build that
  routed every row with the envelope's level would pass it.
- **The page's check drives one cell and reads the processor, not the picture.** It writes
  `matrixA_2_6` through the control and compares the grid, the engine after one block, the saved
  state and the host-dirty flag; a page whose columns were labelled with the wrong destination
  while writing the right cell would pass it, and the drawing itself was not inspected. The
  toggle is driven through the button's own state, so a layout that left the page hidden shows
  up as the panels failing to return, but the pixel layout is not measured.

## 8. The surface (S4b)

A cell could only arrive from a document, which is not a surface. S4b adds both ends of the
path, in the adapter only; the core is untouched.

- **`PluginProcessor::setMatrixCell(char side, source, destination, percent)`** validates the
  side and hands the cell to the end's `MatrixGrid`, which is where the slot check and the
  -100..100 clamp live - the processor adds only what the core cannot know, that an end is
  'a' or 'b'. A refused side or slot changes nothing and returns false; a written cell calls
  `pushMatrixIntoConfigurations()` so the configurations the controller publishes from carry the
  edit, and then `updateHostDisplay(...withNonParameterStateChanged(true))`. That flag is the
  whole dirty-state answer: a cell is not a parameter, so no parameter notification tells the
  host to re-save. `getMatrixCell()` is the read side the page and the checks use.
- **The page.** A `Matrix` toggle button in the program row swaps the two Classic panels for one
  `Component` holding, per end, a heading, eight destination columns, three source rows and 24
  `Slider::LinearBar` cells (-100..100, step 1), each bar carrying its percent in the middle and
  a line below the grid saying that a cell is a signed percent of its destination's span. The
  panels are hidden through a list of their components rather than by moving them into a
  container, so no `prepare*` helper changed and the window stayed 620 x 1326. The page is read
  back from the processor at the timer's 10 Hz while it is up, which is what draws a preset
  import or a reloaded project; a read calls `setValue` only when the cell differs, so it cannot
  re-enter the setter.
- **What did not change.** No parameter, no host id, no preset key, no state byte: an edit
  changes the values inside the existing `<MATRIX>` element. `MorphFXHostCheck` still reports 61
  parameters and 2903 bytes at this tree, both from S5.
- **What the check covers.** `MorphFXProgramCheck` opens the page through its button, edits
  `matrixA_2_6` to 60, and reads back: the processor's grid, one `audioProcessorChanged` with
  `nonParameterStateChanged`, the engine's cell after a block, the restored state reporting 60
  while the neighbouring cell stays 0, a side or slot outside the grid refused, the page's cells
  laid out inside it rather than only built, and the panels returning when the button is pressed
  again.

Since S13 the `Matrix` toggle is the second button of a three-page selector (Classic, Matrix,
Modern), so the page is one of three rather than a swap with the Classic panels alone
(`Phase-4-S13-Modern-Page-and-Set-Chooser.md`).

## 9. Verification

At this tree: `all_build` exit 0; `DelayTest` 84 PASS, 0 FAIL; `MorphFXRegisterCheck`
`registers=ok`; `MorphFXProgramCheck` `progbox=ok` (54 PASS); `MorphFXPresetCheck` `preset=ok`
(53 PASS); `MorphFXHostCheck` `parameters: 51`, `state: 2505 bytes`, all 20 `RESULT` fields ok.

At S4b's tree (the page on top of S5b): `all_build` exit 0, no warnings; `DelayTest` 100 PASS;
`MorphFXPresetCheck` 59; `MorphFXRegisterCheck` 109; `MorphFXProgramCheck` 70 PASS, eleven of
them the matrix page's; `MorphFXHostCheck` `parameters: 61`, `state: 2903 bytes`, all 20
`RESULT` fields ok.

One note on the build environment: the adapter's CMake cache held a `GIT_EXECUTABLE` path that
no longer exists (the desktop's bundled git moved), so reconfiguring the JUCE fetch failed
until the cache was pointed at `C:/Program Files/Git/cmd/git.exe`. That is a local build-cache
repair, not a project change, and it is why the first build after the core edit failed.
