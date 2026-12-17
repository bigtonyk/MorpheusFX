# Feature plan 0.14: live performance page (item 35)

Written 2026-12-17, after `docs/Feature-Plan-0.13.md` closed. `docs/Feature-Brainstorm.md`
row 35 is the one item this plan takes; row 38 stays `deferred`. The Live page puts the
controls a player uses while playing on one surface: a large Position dial, Freeze A/B,
Mute A/B, the four snapshots and four assignable knobs.

## Where the plugin is

The plugin holds 118 host parameters from 80 core ids, 32 register slots, 18 factory programs,
a 23-version preset document and a `.mfxb` bank file, with both a VST3 and a standalone. The
working area has five surfaces: the Classic panels, the Matrix page, the Modern page, the
Sequencer page and the Live page. The render pin is `cf6591b260cd19ed`.

## The idea

The Live page is for playing rather than editing. A large **Position** dial on the left moves
the same **Morph Position** host parameter as the top-row dial, so Position can be swept while
the hands are on the performance controls. Beside it sit the two **Freeze** switches and the
two **Mute** switches, the same four host parameters as the top row's switches, with the
**Snapshots** A to D row under them. Below that block, four assignable knobs each hold a
target list and a dial; a knob can be pointed at a continuous host parameter so a player can
keep four controls they use often next to the switches.

The page is a fifth page on the selector, after **Seq**, with the **Live** button and the key
**Alt+5**. On a Mac, Option+5 types U+221E (an infinity sign), which names the same page.
The selector buttons narrow from 52 px to 48 px and the program box from 180 px to 170 px so
the five buttons, Import and Export still fit the program row. The measured least room on any
page button's text is 11.2 px.

## The page layout

The 620x768 window does not grow. The Live page uses the same working area as the other four
pages: a heading, a 190 px performance block, an assignable-knob heading and a 2x2 grid of
knob cells.

- The performance block gives 206 px to the large Position cell, with the label above and a
  206x172 dial below it; the top-row Position dial is 96x52. The right side stacks three
  36 px rows with 12 px gaps: **Freeze** with **Freeze A** and **Freeze B**, **Mute** with
  **Mute A** and **Mute B**, then **Snapshots** with **A**, **B**, **C** and **D**.
- The four assignable knobs fill two rows of two. Each cell has a **Knob N** caption, a
  target list, the chosen target's name and a rotary dial with its value box. All four start
  on **None** and disabled.
- The page leaves 4 px at its bottom empty, so the key hint line has its 2 px daylight: the
  line top is 750 and the lowest Live control's bottom is 748.
- The page has 31 direct controls. Every control is inside the page and no two controls
  overlap.

Freeze and Mute are `HoldSwitch` controls: a short press latches, and a press held for a
quarter second releases when lifted, as on the top row. The snapshots are the same four stored
pairs as the Sequencer page's slots: a press stores in an empty slot and recalls after that, a
right press stores over a slot, and both pages' buttons light together. A right press on a
Live switch or Position dial teaches the host parameter behind it as the top-row control does;
a right press on a Live snapshot stores over the slot; a right press on an assigned knob
teaches that knob's current target. The learn ring is drawn on the Live control the hand
pressed, not on a hidden parameter copy.

## Assignable knobs

Each knob's target list starts with **None** and then lists the curated continuous host
parameters: 73 targets in all. The processor owns this list; the editor, the target setter and
the state reader use the same list, so a target outside it reads as None. Discrete choices
and switches are left out, so a knob is always a rotary.

- Pair controls: Morph Position, Morph Curve, Morph Duration, Ducking, Output Trim, Wet Tilt,
  Drift Depth, Drift Speed, Echo Swing, Reverse A and Reverse B.
- Each end's Classic continuous controls: Delay A, Delay B, Feedback A, Feedback B, Cross
  Feedback, LFO Rate, LFO Depth, Filter Cutoff, Filter Resonance, Mix, Mod FX, Echo FX,
  Envelope, LFO 2 Rate, LFO 2 Depth, Envelope Amount, End Trim, Diffusion and Loop Colour.
- Each end's Modern continuous controls: Damping A, Damping B, Tap Delay, Tap Head, Tap
  Feedback, Tap Level, Reverb Decay, Reverb Damping, Reverb Width, Reverb Level, Pitch and
  Pitch Level.

The list shows each host parameter's own name, including its `A: ` or `B: ` prefix where the
parameter belongs to one end. Picking a target removes the old `SliderParameterAttachment`
and makes a fresh one for the chosen parameter, setting the dial's range, text conversion and
value box width from that parameter. The dial writes the host parameter and follows a host
write back; a drag is one undo step named for the target. Choosing **None** disables the dial
and labels it None. All four target lists are keyboard stops, and an assigned dial becomes a
stop too.

## Storage and downstream facts

- **Host parameters** - unchanged at 118. The Live page uses existing Position, Freeze, Mute
  and assignable-target parameters, and adds none.
- **Preset schema** - unchanged at version 23. The knobs are a session preference, not part
  of the sound, so no preset carries or restores them.
- **Project state** - the four target ids travel in a `LIVEKNOBS` XML element with a `KNOB`
  child per assigned slot, written only when at least one slot is assigned. A state without
  the element, or with an id outside the curated list, opens all four knobs on None.
- **Snapshots** - unchanged. The Live page shares the four stored pairs with the Sequencer
  page and adds no storage of its own.
- **Engine memory and render pin** - unchanged. No DSP code changes, the 192 kHz stereo full
  engine stays 8,337,760 bytes, and the render pin stays `cf6591b260cd19ed`.

## Slices

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 18.1 | Live page: fifth page button and Alt+5/Option+5, large Position, Freeze and Mute switches, snapshots, four assignable knobs, and `LIVEKNOBS` project state | ProgramCheck: page keys and Option+5, Tab walk, layout and overlap, Position/switch/snapshot/knob targets, full 73-target lists, knob reassignment and project round trip, host dirty notice, CC learn ring, contrast floor and pinned word count | M |

### 18.1 checks

Measured by this slice, and failing before it:

- `ProgramCheck`: the page keys read `2 -> matrixA_0_1, 3 -> scramble, 4 -> 37, 5 ->
  livePosition, 1 -> 52`; the Option forms read `0 -> 52, 1 -> matrixA_0_1, 2 -> scramble,
  3 -> 37, 4 -> livePosition`. The selector fits all five words with 11.2 px least room.
- Layout: `live page: 31 direct controls, inside=1 clear=1`; `live position: 206x172 against
  the top dial's 96x52`; the key line reads `top 750, lowest control at 748, daylight 2`.
- Behavior: the Live Position dial writes Morph Position and follows a host write; each
  Freeze and Mute switch reaches its own end's parameter and leaves the other end alone; the
  four Live snapshots store, recall and mirror the Seq page's lights, and a right press stores
  over a slot; all four knobs start on None and disabled, offer None plus 73 unique curated
  host targets, bind the chosen host target, write it, follow a host write, drop the old
  target on reassignment, and come back bound from a saved project. A right press on an
  assigned knob arms its target and draws the 1,616 px learn ring on the knob; a right press
  on Live Position arms Morph Position and rings the Live dial. A target change or snapshot
  store sends one non-parameter state change to the host; an unchanged target or an
  uncurated id sends none. A project with no assignments clears all four knobs back to None.
- Keyboard: the Live tab walk reads `13 of 13 controls` with the knobs on None (Position, four
  switches, four snapshots and four target lists); assigning a target enables its dial and
  makes it a stop. The contrast run reads `601 words on five surfaces, lowest 5.92:1`, and the
  window stays 620x768.
- `ProgramCheck` result: `538 PASS`, `0 FAIL`, `RESULT progbox=ok`.

This slice changes no DSP, parameter or preset code. The other checks are unchanged by
construction and were not rerun for this slice.

## Progress

### 18.1

Done. The **Live** page is the fifth page button with Alt+5 and the U+221E Option form. It adds
a 206x172 **Position** dial, **Freeze A/B** and **Mute A/B** `HoldSwitch` controls, a copy of
the shared **Snapshots A to D** row, and four assignable knobs in a 2x2 grid. Each knob has a
curated 73-target list plus **None**, binds through a fresh `SliderParameterAttachment`, writes
and follows its host parameter, drops its old binding on reassignment, and stays disabled on
**None**. The four target ids are stored in the project's `LIVEKNOBS` XML element, left out
of presets, and cleared to **None** by a project without assignments. The selector row fits
five 48 px buttons and the 170 px program box with 11.2 px least text room. `ProgramCheck`
reads 538 PASS, 0 FAIL, `RESULT progbox=ok`; the Live tab walk is 13 of 13 enabled controls,
the key line clears the lowest Live control by 2 px, and the contrast run reads 601 words on
five surfaces with the lowest ratio 5.92:1. No host parameter, preset version, bank format,
DSP code, engine size or render pin changes.

## Doc updates

- `docs/Feature-Brainstorm.md`: row 35 becomes `done 18.1`; update the 2026-12-17 note and
  the closing paragraph, leaving row 38 deferred.
- `docs/User-Guide.md`: describe the Live page, its controls and four assignable knobs, update
  the window list and page count, and add Alt+5/Option+5 to the Keyboard section.
- `docs/Feature-Plan.md`: the current tree names five working-area surfaces and the Live
  page with its project-stored assignments.
- `docs/Keyboard-Access.md`: K4, K9 and the key table name Alt+1 to Alt+5 and the Live page.
- `docs/Feature-Plan-0.13.md`: note that row 35 is done as 18.1 from this plan.
- `docs/Feature-Plan-0.14.md`: add the progress section as 18.1 lands.

## Risks and refusals

- **The Live page is not a second set of parameters.** Every live control drives its existing
  host parameter; there is no second Position or switch state to keep in step with the top row
  or the host's lanes.
- **Knob targets are session state, not sound.** They travel in project state and are left
  out of presets, programs and banks, so loading a sound does not replace a player's four
  knobs.
- **The target list is curated.** Only continuous host parameters are offered; adding a new
  parameter to the list is a deliberate edit rather than an automatic reflection of every
  host parameter.
- **The selector is tight.** Five page buttons at 48 px and the 170 px program box fill the
  program row; a sixth page would need another width or height change.
- **The key line is close.** The 4 px bottom margin keeps 2 px daylight above the key line;
  a taller Live layout would need a row or gap to give height back.

## Not in this plan

Row 38 (CLAP build) stays deferred in 0.14; it is done as 19.1 from
`docs/Feature-Plan-0.15.md`. No new host parameter, preset version, bank change or DSP work is
part of 18.1.
