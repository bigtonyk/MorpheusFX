# Phase 4 S13 - The Modern page and the module-set chooser

This slice gives the Modern parameters their own page, and on it the chooser a module set
needs: the eight modules per end, each end's bytes against the ceiling, and the refusals a set
can get.
The preflight's section 6 settled the surface as a page beside the matrix's and recommended it,
and S12's record leaves the chooser open there because it "has to show what a set means before
it can edit one" (section 7); this slice is both. Nothing here changes the engine, the host
surface or the document.

## 1. What ships

- A page selector over the area the matrix page already swaps with the Classic panels:
  Classic, Matrix, Modern. The matrix page's toggle becomes the selector's second item.
- The Modern section becomes a page: the same controls, bound to the same ids, drawn from
  `kModernParameters` as they are today, moved off the strip above the Classic panels.
- The module-set chooser on that page: two columns, A and B, eight modules each, with each
  end's figure and the refusal for a set the format cannot take.
- No parameter, no program, no schema field and no engine change.

Shipped: the selector, the page, the chooser's toggles and figures, the end the position plays
and a set change in flight.

## 2. The page selector

The editor already swaps one page for the Classic panels: `showMatrixPage(bool)` shows
`m_matrixPage` and hides `m_classicControls`, and `m_matrixButton` is its toggle. A third page
makes that a one-of-three decision, so the slice replaces the toggle with a selector - three
toggle buttons in one row, the selected one down - that calls the same swap with the chosen
page. Keeping the swap is the point: one visible page among three, one set of bounds to lay
out, and the Classic panels keep drawing from the editor's own members rather than moving into
a container of their own.

The page is editor state, not document state. Which page is open is not part of a preset or a
project, so nothing is written to the state and nothing is versioned. That is also why the
slice does not add a `mode` field: D10 keeps `mode` single-valued because every Modern id is
required per end, and a mode would be presentation state inside a sound document.

The selector is a visible control with a component id per button, so a check can press one and
read which page is visible.

## 3. The window

The editor is fixed size on purpose - "a stretched window would only add empty space between
them", says the class comment - and today `setSize(620, 918 + 4 * (kCellHeight + kRowGap))`,
620 by 1326 pixels. This slice keeps that size. The Modern page is laid out in the area the
matrix page uses, which is the two Classic panels' area, so the page's height is the panels'
height rather than the window's.

The Classic view keeps its height too: the strip's space becomes a gap rather than being
reclaimed, so nothing else in the layout moves and the matrix page's measurements stay valid.
Reclaiming it would shorten the editor by the strip's height and buy the Modern page nothing
the panel area does not already give it, so it is left to a later slice if the window ever
needs the room.

The Modern page is laid out as: the two ends' Modern controls, A's block then B's, in
`kModernParameters` order with the filter-type chooser in its row as it is today; then the set
chooser beneath them. Both fit the panels' width at the current cell size; if the chooser's
width is tight at 620, the modules go in two rows of four per end rather than one row of eight.

## 4. The chooser: what each end shows

Per end, in `ModuleType` order, named by `moduleName()`: eight toggles. A toggle is on when the
set has the module, and pressing it adds or removes one module. There is no ordering choice to
offer, because the engine's processing order is fixed and a set is exactly which modules exist.

Beneath each column, three figures read from the engine rather than computed in the editor:

- **The set's bytes** for the format the processor is prepared for - `moduleBytesFor(rate,
  channels, set)` - against `kEngineBudgetBytes`, 8 MiB. The page names the format beside the
  figure, so a 48 kHz figure is not mistaken for a universal one; before the first
  `prepareToPlay()` it says 44.1 kHz stereo, the processor's default.
- **The pair's total**, A plus B, against `kTransitionBudgetBytes`, 16 MiB, because a change
  holds both graphs at once. A full set at 192 kHz stereo is 7,339,264 bytes of the 8,388,608
  ceiling, so the pair figure is the one that binds at the largest format.
- **The refusal**, if the set cannot ship: the validator's own rule for an invalid set (nothing
  present, cross feedback without both delays, modulation without a delay), or the ceiling for a
  format the set cannot take. The figure turns to the reason in the same place the figure was,
  and the previous set stays.

The chooser writes the sets through `MorphController::setTopologyA()` and `setTopologyB()`:
that is what the document writes and what `adoptGraphFor()` compares on the next block. A set
edit made while audio runs therefore begins a real change (S12b) rather than taking effect on
the click. The page marks the end the position is playing (`topologyAt(position)`) and shows
the change in flight until the fade lands, and a change the engine refuses keeps the log line
the adapter already writes rather than a second message of its own.

Shipped: the toggles, the figures, the refusals, and the live end with its change in flight.

## 5. What it does not change

- The host surface: 66 parameters, the program list, and the 3095-byte state are what they were.
  Sets are document data (D3, D12) and stay so; a set is not automatable, and the page says as
  much by writing the document rather than a parameter.
- The document: version 9 already carries `modules.a` and `modules.b` as names, and the chooser
  edits what is there.
- The engine, the crossfade and the call site: nothing in `src/Core` moves for this slice.

## 6. The checks

Seven, in `ProgramCheck` (the editor page) and `PresetCheck` (the processor and the document),
each with the failure it catches. Checks 1 to 6 run now, beside the label-width check; check 7
is the host suite's.

1. **A page is swapped, and only one shows.** Pressing Modern shows the Modern page and hides
   the Classic panels and the matrix page; pressing Classic and Matrix swap back. Catches a page
   that is built but never given bounds, or one whose controls are visible over another page's.
2. **The Modern controls moved, they did not copy.** Every id the strip drew is on the page, in
   `kModernParameters` order, and no Modern id is among the Classic panel's controls. Catches a
   move that left one control behind or attached it twice.
3. **A toggle writes the processor, not the page.** Toggling a module for end B changes
   `getMorphController().getTopologyB()` and survives a state save and reload; end A's set does
   not move, and a page built over the loaded project draws the set back. Catches a chooser
   bound to a private copy of the sets, or one that draws the document once and then trusts its
   own toggles.
4. **The figure is the engine's arithmetic.** Each end's label equals
   `moduleBytesFor(rate, channels, set)` for the prepared format, and the pair's equals their
   sum; the ceilings shown are `kEngineBudgetBytes` and `kTransitionBudgetBytes`. Catches a
   second arithmetic in the editor that agrees at one format and drifts at another.
5. **A refusal is shown and the set does not move.** An empty set, cross feedback without both
   delays and a 384 kHz format where even a nearly full set is over the budget each show their
   reason in the figure's place, and the running set is unchanged. Catches a chooser that reverts
   silently or keeps the click. A full set still fits 192 kHz stereo at 7,339,264 bytes, so the
   budget case needs the larger format.
6. **The live end is named, and a change is in flight when it is.** With the position at A the
   page marks A; a set edit that begins a change shows it until the fade lands, and the label
   settles on the end the position plays. Catches a page that claims an instant switch over a
   graph the audio thread has not adopted.
7. **The host surface does not move.** The parameter count, the program list and the state size
   are what they were before the page existed. Catches a chooser implemented as parameters,
   which is the shape D12 refused.

The matrix page's check is the precedent for 1 and 2: it already builds the editor offline,
presses the page's control and reads the processor, so neither check needs a screen.

## 7. What the checks would still pass with broken

- **A page that is never shown.** If its controls have bounds and attachments, checks 2 and 3
  pass while nothing is on screen; check 1 is what fails.
- **A figure computed twice.** A label that recomputes bytes in the editor can agree with the
  engine at 44.1 kHz stereo and disagree at 192 kHz; check 4 reads the figure at both formats
  for that reason.
- **A chooser that writes the sets but never reads them back.** Check 3's reload is what catches
  a page that draws the document once at construction and then trusts its own toggles.
- **A refusal that only removes the click.** Check 5 compares the running set rather than the
  toggle's paint.
- **A mark that reads the position and not the pair.** A label naming `topologyAt(position)`
  alone says "Playing A" through a change the audio thread has not adopted; check 6 reads the
  pair's pending and transitioning states and the running graph's set beside it.

## 8. What stays open

- **The page selector's shape.** Three buttons are the recommendation here; a tab row is the
  same swap with a different control, and the checks read component ids rather than appearance.
- **The window size.** Kept at 620 by 1326; reclaiming the strip's height is a layout decision
  for whoever needs the room.
- **Randomized sets per end, per-module bypass, pruning matrix cells by set.** All are edits of
  this page or slices of their own; S12's record lists them as out of that slice, not as out of
  the product.
- **A `mode` field.** Refused on D10's grounds, as above.
- **Set automation.** Refused: a set is document data, so a host cannot automate it, and the
  page writing the document is what keeps that true.

## 9. Status

The selector, the Modern page and the set chooser are in `adapter/Source/PluginEditor.cpp`:
eight module toggles per end in `ModuleType` order, each end's `moduleBytesFor()` figure against
`kEngineBudgetBytes` with the format named, the pair's against `kTransitionBudgetBytes`, and a
refused press shown in the figure's place with the set left where it was.
`PluginProcessor::setModuleSet()` is what writes it, so a set edit tells the host that state
outside its parameters changed. Checks 1 and 2 were pinned with the page, 3 to 5 with the
chooser, and 6 with the mark and the pair: the line above the toggles names the end the position
plays, reads the running graph's set and the pair's pending and transitioning states, and shows
a set edit as a change from the click until the fade lands.
