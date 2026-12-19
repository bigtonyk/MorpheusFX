# Feature plan: the plugin after the check suite

Written 2026-12-04, after the checks moved to every push. It plans the work in
`docs/Plug-in-Followups.md` and the ideas that document does not carry yet, in phases small
enough that each slice lands with a check that fails without it. Nothing here ships by being
written: a slice is done when a measurement in `adapter/Tests/` proves it.

Updated 2026-12-17: the counts and the gate in "Where the plugin is" are the current tree.

## Where the plugin is

Two complete ends per patch, 118 host parameters from 80 core parameter ids, 32 register slots,
18 programs, a per-end matrix of four modulation sources over nine destinations, eight modules
per end that can be left out of the engine, presets versioned at 23, a morph drift autopilot,
an echo swing control, an echo rhythm gate, reverse echo on each path with a 1000 ms reverse
limit, a tape-stop gesture, a tone curve display on the Modern page, a five-surface working
area with the Live performance page (large Position, Freeze A/B, Mute A/B, snapshots and four
assignable knobs whose targets travel in project state), a VST3 plug-in, a CLAP plug-in and a
standalone whose live output can be recorded to a 32-bit float WAV. The gate runs
the core's `DelayTest` and benchmark, the version, register, program, preset, host (VST3 and
CLAP), parameter, fixed and sweep render and standalone checks, and pluginval.

The order below is by what a player notices first, then by what the tree can measure cheaply.

## Principles

- **A slice is a sound, not a control.** Each changes what a player hears or can reach, and
  arrives with an assertion that would fail without it.
- **The parameters stay the single copy.** A new setting is a parameter where it has to be
  automatable and morphable; program data stays behind the processor's setters, as the matrix
  and the module set already do.
- **No new parameter ids when a field will do.** Ids are the host contract (`ParameterIds.txt`
  and section 3 of the follow-ups): a new id goes at the end of its list, and the pinned list
  is extended in the same commit.
- **Program data tells the host.** Anything outside the parameters calls
  `updateHostDisplay(...withNonParameterStateChanged(true))` or a save loses it.

## Phases

| Phase | Theme | Why here |
| --- | --- | --- |
| 1 | Editing an end | The morph is only as good as how fast a second end can be built. |
| 2 | Musical time | A delay without host sync is a lab instrument. |
| 3 | The morph as the instrument | Where the product is not yet unlike anything else. |
| 4 | Engine colour | Sound-design range on machinery the engine already has. |
| 5 | Library and sessions | What a player needs once they have more than one patch. |
| 6 | Surface and performance | What the window says while the hands are busy. |
| 7 | Delivery | The gate and the package a release needs. |

### Phase 1: editing an end

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 1.1 | Copy one end onto the other | ProgramCheck: the copy renders as a hand-set end | S |
| 1.2 | Swap both ends | ProgramCheck: each end renders what the other held | S |
| 1.3 | Capture the blend into both ends | ProgramCheck: the captured pair plays the blend | M |
| 1.4 | Preview an end while editing (#5) | HostCheck: the previewed end is what sounds | M |

1.1 comes first because it is the smallest change that removes a step players take every time
they build a morph, and because it crosses every category of program data at once - parameters,
routing, module set - which makes it a test of the copy path rather than of one number.

1.3 is the "print the morph" case: the pair at Position 0.4 becomes both ends, so a sound found
in the middle can be the start of the next patch. It needs the controller's interpolation, which
is why it follows the two copies rather than leading the phase. Both ends take the values
because the engine weighs the two delay paths by Position, so one end on its own plays one path
and never the blend; that was measured before the shape was chosen, not after.

1.4 is the follow-ups' item 5 and stays last in the phase: it changes what Position means while
a preview is held, so every place that decides what sounds has to read the position that sounds
rather than the parameter - graph adoption, the editor's live-end mark and a capture.

### Phase 2: musical time

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 2.1 | Host-synced delay times | HostCheck: a tempo change moves the repeats | M |
| 2.2 | Tap tempo | ProgramCheck: taps set the tap every division resolves against; HostCheck: a tap moves the hosted repeat | S |
| 2.3 | Morph duration in beats | ProgramCheck: a glide's musical time holds at two tempos, crosses a set change, and the row's five cells fit | S |

The program rows already carry divisions at 65 bpm, so 2.1 is exposing a path the tempo code
has, not inventing one. 2.2 and 2.3 are small because 2.1 leaves them a tempo path to build on.

### Phase 3: the morph as the instrument

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 3.1 | Load a preset into one end only | PresetCheck: an .mfxp reaches one end only | M |
| 3.2 | Glide to a program | HostCheck: a program change arrives over Duration | M |
| 3.3 | Morph sequencer | HostCheck: the position follows the pattern at a stated tempo | M |

3.1 needs a schema step (10) for the one-end document and its version gate. 3.2 reuses the
morph-to-end path the buttons already take. 3.3 is the phase's payoff: Position becomes
something the instrument plays, not only something a host or a hand writes.

### Phase 4: engine colour

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 4.1 | Freeze per end | HostCheck: the frozen echo loop holds; what follows answers | M |
| 4.2 | Ducking | ParamCheck: input presence lowers the wet | S |
| 4.3 | Random source and Scramble | DelayTest + HostCheck: a scramble is valid | S |
| 4.4 | Routing modes per end | HostCheck: ping-pong exchanges the channels | S |
| 4.5 | End trim | HostCheck: two ends render at one level | S |
| 4.6 | End mutes and the effect's switch | HostCheck: an end off leaves the other | S |

4.2 uses the envelope follower the engine already runs. 4.3 exposes the constrained
randomization Phase 4 added to the core and never surfaced.

### Phase 5: library and sessions

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 5.1 | Bank file for the 32 slots | RegisterCheck: a written bank reads back | S |
| 5.2 | Slot housekeeping | RegisterCheck: a moved slot keeps its values | S |
| 5.3 | Preset browser (#7) | PresetCheck: the browser lists the folder | M |
| 5.4 | Undo and A/B compare (#8) | ProgramCheck: undo restores the value | M |

5.1 makes the library a file of its own before anything opens one: the document and its reader
land with no button, because the browser that needs a button is 5.3 and the layout that has to
hold one is settled there. 5.2 is the housekeeping a library needs the day it can be carried -
moving a slot without losing what it holds.

### Phase 6: surface and performance

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 6.1 | Morph lane display | ProgramCheck: the lane follows Position and Curve | S |
| 6.2 | Fit a 1366x768 laptop (#6) | ProgramCheck: the window is at most 768 tall | S |
| 6.3 | Accessibility and keyboard control (#9) | audit, then names and focus order | M |
| 6.4 | MIDI input and learn | HostCheck: a CC moves Position | L |

6.4 changes `NEEDS_MIDI_INPUT` and what a host may send, so it is a host-surface change rather
than a dialog, and it comes after the window work rather than instead of it.

### Phase 7: delivery

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 7.1 | Sweep render from the standalone | RenderCheck: a sweep matches its own reference | M |
| 7.2 | A DAW render in the release gate (follow-ups #10); pluginval validate and acceptance are in, plus a REAPER project render and the editor inside a host | checks.yml and release.yml: REAPER 7.48 renders the committed project through the built VST3 and `MorphFXProjectCheck` measures the samples against the committed REAPER reference and the dry input; `MorphFXHostedEditorCheck` opens the editor through JUCE's VST3 host, checks its 620x768 size, and checks both directions of the host/editor parameter path and a program pick | M |
| 7.3 | Installer layout and dependencies | `docs/Installer-Layout.md` records the setup, zip and package layouts and their dependencies; the MSVC runtime is linked statically and `tools/check_windows_deps.py` in `checks.yml` and `release.yml` fails when a binary imports a runtime DLL | M |

7.2 is M rather than L because the host contract is a downloaded binary: pluginval acceptance
renders the committed state and input against a reference, and the gate now adds a REAPER
project render and the editor inside a host.

## Sequencing

Phases 1 and 2 are independent and could swap; they are ordered by cost, not by dependency.
Phase 3 depends on 1.1's copy path for loading a document into one end. Phase 4's freeze and
routing modes touch what the engine builds, so they follow 3.1's schema step rather than racing
it. Phase 6.4 is the only slice that changes a declaration a host reads.

## Phase 1 progress

1.1 is implemented: `PluginProcessor::copyEnd()` writes the thirty parameters of an end through
the parameters, copies that end's routing grid and module set, and clears the destination's
register pairing; the editor offers it as two buttons at the title row's right; `ProgramCheck`
renders the destination end and requires it to match a processor whose end was set by hand.

1.2 is implemented on that path: `copyEnd()` and `swapEnds()` both run through one
`EndSnapshot` and one `applyEnd()`, the editor offers `A to B`, `B to A` and `Swap`, and
`ProgramCheck` measures that the ends start out different, that each end after the swap
renders exactly what a hand-written exchange produces, and that swapping twice restores
the pair. The expected render is built from values written onto the end by `setSide` and
the processor setters, so the check leans on neither `copyEnd` nor the swap path.

1.3 is implemented as `PluginProcessor::captureBlend()`: it reads Position, shapes it with
`applyMorphCurve` exactly as the controller publishes, interpolates the thirty parameters with
`interpolateParameter` and the routing with `interpolateMatrices`, takes the module set
`topologyAt()` names, and writes the result into both ends, leaving Position and the timing
where they are. The editor offers it as `Capture` at the title row's right end. `ProgramCheck`
renders the pair at 0.4, captures it, and requires a fresh captured pair to render what the
blend rendered - agreement 6.1e-7 against a blend that differs from the A end by 0.433 - plus
the values it must write (282 ms from 190 and 420, a cell from 40 to -40). Written into one
end alone, the same capture measures 0.18 away, which is why the slice changed shape. A pair
whose ends build different module sets is refused with the two sets named and nothing written,
because one set goes into both ends and either end's would drop the other graph; the editor
reports the refusal when the button is pressed. `ProgramCheck` requires the refusal, unchanged
values, routing and sets on such a pair, and the same pair to capture once its sets match.

1.4 is implemented as a host parameter rather than a window-only latch: a hosted VST3 hands a
console check its own window, not the plugin's editor, so the preview had to be reachable the
way a host reaches anything. `ParameterId::Preview` (appended at 34) is Off, A or B;
`MorphController::setPreviewPosition()` makes `publish()` write that end's values and the
engine's crossfade at that end while the pair's own position keeps its value and its timed
moves, so releasing the preview puts the sound back without anything having to be remembered.
The editor adds `Hear A` and `Hear B` under the glide buttons, writing that same parameter, and
a glide clears the preview so the two cannot fight over what sounds. `HostCheck` renders the
pair at 0.4, sets Preview to B and requires that render to match a second instance the host
itself set to B, sets it to A and requires A's, then sets it back to Off and requires the
blend again - with Position read back at 0.4 while the preview is held. The host's list grows
to 67 ids, pinned in `ParameterIds.txt`. `ProgramCheck` covers the other half, the pair whose
ends build different sets: previewing B swaps the graph mid-render, so it plays the pair at 0.4
(A's set), previews B, and requires the settled tail to be a pair whose set and position are
B's - 0.000000000 against 0.1563 for the same values through A's set.

## Phase 2 progress

2.1 is measured. The repeats already followed the host's tempo through D7's divisions - a
program carries them, the adapter resolves them against the tempo the playhead reports, and a
tempo change re-resolves them - but that was only proved against the parameters, one block at
a time. `HostCheck` now proves it as a sound, on the binary a host loads: it loads program 2
(the row whose A line divides the tap by 8), sets A fully wet with no feedback or modulation,
gives the instance a playhead reporting 65 bpm, and plays an impulse. The repeat arrives at
115.00 ms, the 923.08 / 8 the law states. The host then moves its tempo to 120 on the same
instance, the next block carries it, the row re-resolves, and the same impulse's repeat
arrives at 62.00 ms against the 62.5 the law states - a repeat that moved with the host, within
the measurement window's own millisecond. Dropping the async trigger in `processBlock` leaves
the second repeat at 115.00 ms and fails the line, so the check measures the tempo path and
not just that a program loaded. Nothing in the adapter changed: the path was D7's, and 2.1 is
its first measurement through the VST3, which is what "exposing a path the tempo code has"
meant. The guide gains the rule in the player's terms, under Programs and registers.

2.2 is implemented as `PluginProcessor::tapTempo()`, the control `Phase-3-Engine-Wiring.md`
recorded as missing: two taps are a quarter note - 60000 / the interval - and they take the same
resolve a host tempo change takes (`resolveEchoesAt()`), so a row's divisions still decide how
its lines relate and the tap only says how long the tap is.

**Which way round the tap and the divisions point.** The slice was planned as "taps set the
division the tempo path resolves", which can be read as a tap choosing a division. It was built
the other way round, and that is the reading the plan meant. A tap can only land on a division
of the host's quarter note, so while a host reports a tempo the tapped interval is not what
would sound: a 250 ms tap at 120 bpm is exactly division 2, but at the manual's 65 bpm there is
no 250 ms - the nearest are 4 at 230.77 and 2 at 461.54 - so the tap would round itself onto
the grid it was pressed to leave. It would also have to write program data: `programs()` is the
built factory table and a row's divisions are read from it on every load, so a division a tap
set would be forgotten by the next load of that row and, until then, the row would mean
something other than the sheet value it carries. The source divides a tapped interval by the
panel's numbers (`Phase-3-Control-Mapping.md`, D7: `tapMs / division`), and this build keeps
that direction: the tap is a tempo and the row's divisions divide it. Nothing about the tap is
project state any more, and that is the one promise 2.2 gives up: a host can only reach a
control as a parameter, so the tap is `ParameterId::TapTempoBpm` (35), and a parameter is saved.
What it did is still in the delay lines, and the value a project saves is the tempo they were
last resolved at - the same figure `resolvedBpm` records for the hand-edit rule.

**The host's way in.** A hosted binary hands a check its own window, not this plugin's editor
(1.4's lesson), so the tap is a parameter: the quarter note as a tempo, 2.14-1500 bpm - the
tap's own 40 ms and 28 s inverted - with the manual's 65 as its default. The block reads it
every block and hands a change to the message thread through the same pending tempo the
playhead's change uses; `publishTapTempo()` writes the tempo in force back into it, from the
resolve and from `recordTempoInForce()` - the single call a program load and a state recall
share, because the recall is the case a reader would miss: a project written before this id
existed carries no tap, and a default left in the parameter would be read as a tap by the first
block, discarding the baseline the next change compares against. The block's "already applied"
value starts from the parameter rather than a second copy of the default, so a changed default
cannot make a fresh instance resolve one way and report another.

`HostCheck` proves the whole path on the binary a host loads: a playhead at 90 bpm - a third
tempo, not 2.1's 65 and 120 - loads program 2 and settles at its 83.33 ms eighth, then a 250 ms
tap repeats at 31.00 ms and a 500 ms tap at 62.00 ms against the law's 31.25 and 62.50, inside
the same two-millisecond bar 2.1 uses, with the host's copy reading 90.00 bpm and 120.00 after
the tap. Dropping the block's capture leaves both repeats at the host's 83.00 and fails the
line. Dropping the write-back fails it three ways: the copy reads 65.00 at load and 120.00
after the host moves, and the case that gives the write-back its purpose - the tapped 120 bpm
is on the row, the host moves to 240, and 120 is tapped again - measures the repeat at the
host's 31.00 instead of back at 62.00, because a parameter left reading 120 takes that tap for
no change. That last number stands on its own: with the copy checks masked, the line still
fails on it. `ProgramCheck` loads a state with the tap removed and requires the parameter to
come back as the saved 120 bpm, which fails on the same removal. The host is still the
authority: its next change re-resolves the row, and that resolve is what writes the tap back
out of the parameter.

The host stays the authority: its next change resolves the row again, and a tap a line's owner
moved is left alone by the same rule a tempo change follows. The first tap only starts the
count; a gap under 40 ms (a double click) or past the source's 28 s tap starts a new one. The
editor offers it as `Tap` beside the copy buttons, and `ProgramCheck` proves both ends: tapping
program 2 at 120 bpm with a 250 ms interval puts all four lines at the tapped division - 31.25
ms for the 8s and 62.5 for the 4s, both ends - a 60 bpm host change replaces them, a double
click and a 28 s pause leave the row where it was, and two presses of the window's button move
the line into the band their interval lands in. Dropping the resolve call from the tap leaves
the tapped line unmoved and fails both tap checks; 2.1's 65 and 120 bpm HostCheck line is
unchanged and still reads 115.00 and 62.00 ms.

2.3 is implemented as `ParameterId::MorphDurationBeats` (36): the core's
`morphDurationMs()` answers the millisecond duration when it is 0 and `beats * 60000 / bpm`
when it is not, `MorphController` asks it every block so a host's tempo change carries a move
that is already under way, and the graph transition's fade reads the same figure so the fade
and the glide agree. 0 is the default, so a patch that never sets a beat length glides for the
time it always did. The adapter publishes the beat length and the tempo its divisions were
resolved at, which is what makes the tempo a glide uses the host's rather than a raw tap.

Measuring it found the glide did not run in the adapter at all. `publishAutomatedParameters()`
copied MorphPosition from the parameter into the engine every block, and the controller reads a
position that differs from the one it published as a host's write: its own move looked like
one, so a glide stopped on its second block. The first measurement was 21.3 ms for every
duration - 1000, 2000 and 4000 ms alike. The block now hands the controller only a parameter
value that changed since the last block saw it, and a position the controller comes to rest on
is written back into the parameter on the message thread, so a host reads the position the
morph is at. The window's glides take their Duration for the first time; nothing else about
them changed.

`ProgramCheck` measures both halves. Four beats take 4010.7 ms at 60 bpm and 2005.3 ms at 120 -
the law's 4000 and 2000 inside one block's 10.67 - and the same control at 0 beats takes
1002.7 ms at either tempo, the default 1000 ms duration. Dropping the beat length from
`morphDurationMs()` leaves the four-beat glides at 1002.7 ms and fails their line; copying the
parameter into the engine again returns all three to 21.3 ms and fails the duration's. The
host's list grows to 68 ids, pinned in `ParameterIds.txt`, and the guide says which of the two
controls a glide obeys.

The row's fifth control shipped without anyone opening the window, so `ProgramCheck` now
measures the five cells against the text they draw at the editor's default size: 96/96/96/96/100
px, the widest name `Morph Duration (ms)` filling its cell at 1.00 of its font against the 0.75
shrink floor, and every cell at least as wide as the number its slider prints. A 300 px window
squeezes the cells to 32 px and fails the fit line at 0.33; removing the Beats placement leaves
its cell 0 px and fails all three lines, placement, fit and evenness.

Reviewing 2.3 with fresh eyes found three holes its own checks could not see. A glide whose way
crosses a module-set change died at the crossover: the adopted graph is built from one end's
configuration, whose Position is that end's default, and with the block no longer publishing
Position the controller read that 0 as a host write - 510.8 ms and position 0.000 for a 1000 ms
glide. `MorphController::publishPosition()` now writes the pair's axis into the graph the
controller is about to read, every block of the graphs path, which also keeps the axis right
while a fade runs (a fade holds the values it started with, not the axis). A capture pressed
mid-glide read the parameter, which trails a move until it settles, and took the blend the move
started from - 190 ms where 230 was sounding; it reads the controller's sounding position
instead. And the settled write-back was blind: a host write landing between the settle and the
message thread was overwritten (a host's 0.375 read back as 1.000). The queued write now
carries the value it would replace, and stands only while the parameter still reads it.
`ProgramCheck` measures all three - 1004.3 ms across a set change, 230.05 ms captured at 0.174
while the parameter still reads 0, and a host's 0.375 surviving the settle - and each fails on
its own revert. The beat length keeps its shape: 0 is the millisecond duration, so a mode id
would say what 0 already says, with a state in which the mode says beats and the length is 0.
A preset carries it from schema version 10, so a pair's musical duration exports and imports
with the pair; the tempo it resolves at is the session's and stays out of the document.

## Phase 3 progress

3.1 is implemented as a schema step rather than an import option. Version 11 says what the
document is with `end` - `pair`, or `a`/`b` for one end - and a one-end document carries only
that end's values, routing and module set, with no morph block, because position and the two
durations belong to the pair. `endAsJson()` writes one and `applyPresetJson()` applies it
through `applyEnd()`, the copy path, so a grid or a set cannot travel differently from a copy:
the other end keeps its values, its routing, its set and its register pairing, and the pair
keeps its position and timing. The editor's Export offers the three shapes. `end` names where a
document was written from; `applyPresetJson()` takes the end to write as its third argument (0,
the default, keeps the document's own), and Import asks before writing a one-end file, so a B
end saved for another patch becomes this patch's A without a copy. `PresetCheck` measures an
end document carrying that end alone and no axis, an import changing only the end it writes, a
B document landing on B, an A document written into B and a B document into A, a destination
that names no end refused, and the gate refusing a version-11 document with no `end`, an `end`
that names no side, and an end document missing its own end. Dropping the field from the writer
refuses every document, because the reader requires it; dropping the one-end branch from
`applyPresetJson()` writes both ends and fails the other end's, the position's and the pairing's
lines; ignoring the chosen destination fails the cross-end lines.

3.2 is that same duration applied to the pair itself. A program change replaces both
configurations at once, so `MorphController::beginPairGlide()` keeps the pair that was
publishing as the source and the row just loaded as the destination; `publish()` blends the two
endpoints by the shaped progress and `advancePosition()` moves that progress at the per-block
rate a Position move uses, so a beat length or a tempo change carries it too. The adapter arms
the glide on the message thread and begins it in the block before
`syncProgramsFromParameters()` folds the new row in, because the controller's configurations
belong to the audio thread; an import, a copy, a capture, a reset and a state restore cancel it,
because those are explicit writes rather than a program change. `HostCheck` measures an
impulse's echo through the hosted binary: a wet 400 ms repeat at the A end before selecting
Slapback, whose A delay is 120 ms and whose row carries no morph rates, reads 402 ms before the
change, 239 ms in a 400 ms glide and 119 ms once it has landed - a step would read 120 in the
middle measurement. The same impulse with a 100 ms Duration has landed at 119 ms and with 800
ms reads 300, so the Duration sets the length and not just the fact of a glide: a glide that
took half the Duration reads 239 at 800 and fails that line while the 400 ms measurement still
passes. A second change half way through, to Cycloid's 100 ms, is measured by an impulse at the
change arriving at 188 ms - a restart from Slapback's 120 reads 114 - and by one after the new
Duration at 100 ms. Removing the start from `processBlock()` reads 120 there and fails that
line; every other suite is unchanged, and a host reset cancels a glide, which is what keeps the
existing program measurements at their rows. A selection made before the first block has run
is the patch the instance starts with, not a move from the default pair: the adapter latches
that a block has played and begins a glide only after one, so the first block lands the row.
`HostCheck` prepares an instance, selects Slapback before processing anything and puts an
impulse 50 ms in: at Position 1 the echo follows the B end's own line, so it reads Slapback's
240 ms - a glide from Init's 500 reads 287 - and removing the latch fails that line alone.

3.3 is the sequencer: eight Positions, a step length picked from note values (a sixteenth to two
bars) and a switch, all host parameters because a hosted binary hands a check its own window
(1.4's reason). The picker writes beats - the parameter keeps its 0.125 to 8 range - so a
preset and an automation lane store what they stored, and a value between two choices reads as
the nearest division. `MorphController` follows
the host's musical position when the playhead reports one - playback from the top of the
timeline sounds Step 1, and a locate sounds the step that position holds - and keeps a
sample-phase clock, resolved against the tempo the engine was given every block, as the
fallback when there is no playhead; a tempo change carries either clock. Without a playhead,
arming starts at Step 1 with no phase. While it runs the pattern owns Position: a hand or host
write is replaced in the block that would sound it, and disarming leaves Position on the step
it reached. The pattern is the pair's
like the axis, so a preset carries it from schema version 12 (the switch, the step division and
the eight steps), and a document that predates it translates to off. The editor gives it a page
of its own, because the morph row's five cells are measured and eight more would not fit; its
controls are held on the heap, because a window with its rotaries inline is 166 KB and
`ProgramCheck`'s main frame could no longer build one on the stack. `HostCheck` states 120 bpm,
plays a pattern of distinct steps one beat each and reads Position in the middle of four steps -
0.000, 0.125, 0.250, 0.375 - then halves the tempo and requires the step that started at 1.5 s
to run to 2.5 s: 0.375 at 2.25 s (120 would have moved on), 0.500 at 2.75 and 0.625 at 3.75.
Forcing the tempo to 120 fails the three 60 bpm readings and nothing else; pinning the step to
the first one fails every reading after it. `PresetCheck` round trips the pattern, translates a
version-11 document to off, and refuses a version-12 one without the block and a pattern of
seven steps.

## Phase 4 progress

4.1 is freeze per end: `FreezeA` and `FreezeB` (47 and 48) are pair controls rather than program
values, because freezing is a performance action like the preview. A frozen path stops taking
the input and the cross feed, drops its modulation and pushes its own output back at unity, so
the repeats it held sustain instead of decaying; the other path keeps running. That is one end
holding while the other is live: at Position 0 what sounds is the A path, so Freeze A holds it,
and Freeze B leaves it decaying. The editor puts the two latches under the glide buttons, and
`HostCheck` measures the hosted binary: a 100 ms line at 0.5 feedback repeats once per window,
and two 100 ms windows one pass apart read the same energy with Freeze A closed where they read
a quarter with only Freeze B closed. A burst at the input while the latch is closed leaves those
windows where they were, so a path that held its loop at unity but kept taking input fails: it
has to be deaf, not only stationary.

The hold is the echo path, not the end's whole render, and that is a decision rather than a
shortfall. The tap and the reverb are pair-level structures that sit after the crossfade: one
tap hears the raw input and one reverb is fed the wet blend that the tap is added to, so
there is no per-end tap or reverb to hold, and freezing the one that exists would stop both ends
answering - the reverse of one end holding under a live one. So the frozen echo loop is
stationary and deaf, and the chain after it is not: `HostCheck` engages both, closes Freeze A
and sees the render steady one loop apart, move at a burst through the tap and the reverb,
and come back once they ring out. A build that froze the tap and the reverb too fails there.

4.2 is ducking: `Ducking` (49) is a pair control, because there is one wet return to lower,
and 0 is its default, so a patch that never asks for it renders as it did. The engine
already ran the envelope follower's law, so the slice reads presence rather than adding a
detector: the wet's gain is `1 - Ducking * min(1, level / 0.02)`, where 0.02 is a level
ordinary playing reaches, so presence ducks by the whole amount and a quiet input ducks
proportionally. The gain is applied to the wet after the reverb and before the dry/wet mix,
so the dry is untouched and the loops keep the audio they were fed: letting go brings the
repeats back at the level they would have had. Measuring it found the engine's follower
reads the frame it has just written, because the adapter processes in place: it follows the
wet, and the wet is what ducking lowers, so a duck on it heard its own gain and the repeats
never came back - a repeat two seconds later read 22 times down. Moving that read would have
changed every program's modulation, and the pinned name-layer table caught it, so the duck
runs its own follower on the input instead: same law, same 10/150 ms times, read before the
frame is written. `ParamCheck` renders a 500 ms tap with feedback twice, amount 0 and 1: the
burst window falls from 0.264660 to 0.000000, the repeat at two seconds matches at 0.020141
against 0.020142, and the same pair at Mix 0 is identical with and without the duck
(0.000000000). A build that never engages the duck reads 0.264660 in both burst windows and
fails the first line; one that ducks the dry as well fails the third at 0.046075, with the
wet's two lines still passing. The host's list grows to 82 ids, pinned in
`ParameterIds.txt`.

The knob a player reaches it by is on the Modern page, and the page had no row to spare: the
module chooser already ran 90 px past its edge, so the slice reclaims one. The two ends'
filter-type choosers share a row again - the rows each held alone were half empty - and the
duck takes that row's right-hand cell at the width of a Modern rotary. `ProgramCheck` moves
the knob and reads the host parameter back, then measures the chooser against the page's
content box: the pair figure ends 12 px above it. A row added without one being reclaimed
leaves every chooser control collapsed at the page's edge, and that line fails.

A preset carries the depth from schema version 13: it is a value the patch is played at,
unlike Freeze and the previews, which are actions, and one wet return means one value rather
than one per end. `ducking` sits at the document's root beside the axis, a one-end document
carries none, and a document that predates it loads with no duck - the depth such a build
played at. `PresetCheck` round-trips a depth of 0.6 from a pair that does not duck, loads a
version-12 document at 0, refuses a version-13 document that omits the field, and checks a
one-end import leaves the pair's depth alone.

4.3 surfaces the randomizer S8 wrote and nothing called: `PluginProcessor::scramble(seed)`
draws a patch and writes it through the host parameters, so the draw is visible,
automatable and saved like a patch a hand dialled in. The draw is the thirty-one per-end
ids - the twenty-two Classic values and the thirteen Modern ones - and the one module set S8
defines, with the matrix cleared, and the pair's own controls - the
position, the curve, the durations, the duck, the pattern, freeze, the preview and the
tempo - keep their values, because a scramble is a new patch rather than a new
performance. The seed comes from the processor's counter, so a session's presses walk a
sequence and a bad draw can be reported as a seed. The Modern page's heading row holds
the **Scramble** press, at no cost to the page's height.

`DelayTest` proves the pair half: eight drawn pairs are read at 21 positions each and
every value is inside its range and whole where the table says stepped - the morph
between two draws is where a value no choice names would show. `HostCheck` proves the
adapter half: seed 7 writes a pair whose thirty-one ids carry the seed's draw bit for bit
on both ends, whose one set validates, whose position and duck did not move, whose render is
finite
and audible, and whose state a reload keeps; the same seed reproduces the patch and the
next seed differs. `ProgramCheck` presses the page's button and reads the same
properties through the parameters.

4.4 makes each end route its own way, as `docs/Phase-4-S14-Routing-Modes.md` scoped it:
`RoutingMode` (50) is appended to the program list, so an end carries it in a patch, a
program row, a register slot and an imported end, and it is `Stepped`, so a morph switches
whole at 0.5 rather than passing through a routing that does not exist. Stereo (0) is the
engine as shipped; PingPong (1) writes a path's return on the opposite channel, so the
repeat one delay later answers on the far side and the one after that has crossed back;
Mono (2) sums the two channels of the return after the paths, so the loops keep the stereo
content they circulate and only what leaves is centred. The exchange is on the write, not
the read: the two lines and the two gains are untouched, so the loop-gain limit still
describes the graph it was derived for. The tap and the room keep their own placement - a
mode that reached into them would be a second routing decision the plan did not ask for. A
frozen path is the one place the mode does not reach: it writes back what it holds, unswapped,
so freezing a Ping-pong end stops the crossing rather than re-routing the loop - the repeats the
mode placed stay on the channels they reached, and the first repeat written after the freeze
lifts crosses again. A swap every frame would exchange the channels' content each sample and the
hold would alternate sides instead of standing still, and a swap applied to the held content
would move it a delay later.
The Classic page gives the mode a two-cell list under the envelope pair, the shape
`EnvelopeDestination` established: the grid is three wide, so the seventeenth id already
fills six rows and the mode takes a seventh, which the panels' spare height pays for at the
window's own size.

`HostCheck` puts one burst into the left channel of a 100 ms echo with 0.5 of feedback at
Mix 1 and reads the two channels at each repeat's own delay: Stereo 20.48 then 0 on the
left, PingPong 0 then 20.48 on the right for the first repeat and 5.12 back on the left for
the second, Mono 5.12 on both. A build that returns on the channel the wet arrived on never
leaves the left; one that swaps the mix instead of the write puts the first repeat on the
wrong side and the second one with it; one that ignores the mono sum leaves the two channels
unequal. `ParamCheck` reads the three normalised values and the mode each names,
`DelayTest` morphs the nine mode pairs at 21 positions and requires each to land on one end,
and `PresetCheck` round-trips both ends' modes, loads a version-13 document as Stereo at
each end and refuses a version-14 document that omits the key. The host's list grows to 84
ids, pinned in `ParameterIds.txt`.

4.5 gives each end its own level, as `docs/Phase-4-S15-End-Trim.md` scoped it: `EndTrim` (51)
joins the program list as decibels, -24 to +24 with 0 at the centre, so two ends that were
never the same loudness can be brought together and a morph between them carries only the
difference that was wanted. It is `Linear`, so a morph interpolates the value and the two ends
stay comparable; the engine converts it once per frame - `endTrimGain`, exactly 1.0f at 0 dB -
and applies it to the wet return, both paths, the tap and the room as placed, after ducking and
before the dry/wet mix, so the dry is never trimmed. At 0 dB the multiply is skipped, which is
why the pinned Stereo render stays byte-identical to the one before the control existed. The
Classic page puts the dial in the cell the two-cell routing row leaves free, so the panels gain
a control without a row and the window keeps its height.

`HostCheck` renders one end at Mix 1 and the other at Mix 0.25, measures the distance - 6.4 dB
here - sets the quieter end's trim from that measurement rather than from the formula, and
requires the two ends to agree afterwards: 6.398 dB apart untrimmed, 0.000 dB left at the
measured trim. A build that ignores the trim leaves the gap, and one that trims something other
than the return - the dry, or both ends at once - misses in the same place. `PresetCheck`
round-trips both ends' trims, loads a version-14 document as untrimmed at each end and refuses
a version-15 document that omits the key; the host's list grows to 86 ids and the document to
version 15.

4.6 turns an end off, and the pair with it: `MuteA` (52) and `MuteB` (53) are the two switches,
and a press on both is the whole effect off, since the wet the pair returns is what the switch
takes away. They are performance actions like the freeze switches beside them, not program
values - a mute belongs to the surface rather than to the patch, so a morph must not write it
and a preset does not carry it - and 0 is the default, so an unmuted pair runs the arithmetic it
ran before the ids existed. The gain is on the way out, not the way in: an end that is off keeps
running its line, so the repeats that would have played are still there when it is turned back
on. The tap and the room are the pair's, not one end's, so one end still live keeps them and
only both ends off takes them away; the gain that decides that is the larger of the two,
applied to the room's output as the duck's is. The window puts each end's switch at its panel
heading's right end - the heading already names the end, and the row is there - and the master
in the title row's left, where a window's on/off belongs. A page takes the panels' place, so the
per-end switches go with them while the master stays: the effect's state is the pair's, and the
title row has no width left for two more switches beside the copies, the tap and the meter. The
manual says which is which, and `ProgramCheck` puts every page up and holds it to that. A
host's lane reaches either end's switch on any page, since both are parameters. The switch
takes most of an 18 px heading, so `ProgramCheck` also holds the label to the longest text it
can carry - an end, its position and a provisional slot - and to stopping before the switch
starts, rather than trusting a layout nobody measured. The master is
the two switches rather than a third value: it reads as on while either end is live and a press
puts both where that is not, so there is no state to keep in step.

`HostCheck` renders a 100 ms line at 0.85 of feedback with Mix 1 and reads the seconds either
side of a switch: each end's own switch leaves that end silent (0.000000) while the other end's
energy is unchanged to 1e-9, both switches at the middle leave nothing, and an end muted for a
second and then turned back on returns the reference tail to 0.000 dB - the line kept running,
which is the difference between a mute and a stop. `ProgramCheck` finds the three buttons, lays
them inside the window without overlapping, and presses them: an end's switch writes its own
parameter and leaves the other, and the master writes both and comes back. The master is not a
parameter, so the check also pumps the message loop and watches the timer that is the only path
a host's lane reaches it by: both ends muted through the parameters leave the switch reading
off, and putting one end back brings it on again. The host's list grows to 88 ids.

## Phase 5 progress

5.1 is the user bank as a document: `saveBankToFile()` writes all thirty-two slots to one
file, `loadBankToFile()` reads one back, and both go through
`bankAsJson()`/`applyBankJson()`, so the text is exercised without a disk. The document is
`docs/Bank-Schema.md`, version 1, and it is not the project state's `REGISTERS` element: a
state carries only the slots its user stored, because a project should follow the build's
seeds, while a bank is a library the user keeps, so every slot is named and a row says
whether it was the user's. That attribute is the rule a reader applies: a slot the writer
had stored is applied in full - its twenty-two values under the parameter ids and its panel
rate - and a slot the writer had not stored is left alone, so the reader keeps the effect
that slot ships with. Without that, one build's provisional table would freeze into the next
user's library and a later reading would never reach a slot nobody stored. A bank names no
end, so a read clears both pairings rather than pointing them at slots the file described
for somebody else's ends.

Refusals are the other half of reading a file: not JSON, a root that is not
`morphfx-user-bank` (a preset lands here first, and its first end must not be read as slot
1), a version this build does not know, and a bank naming no slots - each returns false with
a reason, and nothing changes. `RegisterCheck` writes a slot 287 ms long, reads the bank
into a second instance and plays the slot back at 287 ms; a slot the writer never stored
comes back provisional; a newer version, a preset and an absent file are each refused and
the reason printed: `bank refusals: newer bank version 9 is not one this build reads`, and
the same line goes on to name the other two. Writing every slot as `stored` fails the seed
fact, and skipping the value loop fails the play fact, so each half of the rule is held on
its own. The result line grows a field: `RESULT registers=ok audio=ok bank=ok`.

5.2 is the housekeeping a library needs the day it can be carried: `moveRegister()` takes one
slot to another, and the destination holds the values and the store, so an effect that moves
is still the user's own and still plays what it played. The source is then rebuilt from the
build's table rather than emptied, because that is what a slot the project does not own means
everywhere else - the state, a bank file and a re-read of the table all leave it playing the
preset it ships with, and a move has to leave the same. The destination's own effect is
overwritten: a move is one effect changing place, not a copy, so the bank never gains a second
copy of what it holds. Nothing else follows the slot number: neither end's parameters, the
morph timing nor the program row are written, so a move changes no sound. The pairing does
follow, because it names a slot - an end that named the source names the destination now,
and an end that named the destination is unpaired, since the effect it was selected from is
no longer in the bank. `RegisterCheck` stores 287 ms in slot 5 and 111 ms in slot 22, pairs
one end with each, moves 5 onto 22, and then plays both: the destination is 287 ms and still
the user's, the source is the effect slot 5 ships with, and the pairing moved on the one end
and cleared on the other. A move onto itself and one outside the bank are refused and change
nothing. Skipping the value copy fails the moved-slot fact and keeping the values in the
source fails the restored-source fact, so each half of the rule is held on its own.

5.3 is the browser #7 asked for, in the shape that follow-up described: the folder, previous
and next, and the current name, beside the program list rather than instead of it. The folder
is `MorpheusFX Presets` in the user's documents - `presetFolder()`, one place, so Export's
chooser starts where the browser looks and Import's browse does too. The rows are
`listPresetsIn()`, which reads each `.mfxp` document through the preset reader before it is a
row: a file this build refuses is not offered as a press that can only fail, and the folder is
a library of documents rather than of names. One level deep, sorted by name without regard to
case - a name is a name, not a byte string, so `mid` sits between `Alpha` and `Zeta` - and each
row says whether it is a pair or which end it holds, because a one-end document has to ask
where it goes. The listing is a processor method rather than a window call for 1.4's reason: a
hosted binary gives a console check its own window, so `PresetCheck` reads the rows with no
window at all. The window puts the strip under the program row, which has no width left at
620 px: two 30 px arrows with the name between them, and pressing the name loads it. A step
reads the folder again and asks `stepPresetEntry()` which row it lands on - a pure walk of the
listing, so the arrows' behaviour is measured rather than only watched - and Export starts in
the folder now and shows the file it wrote. The window grows one row (918 to 942 px) rather
than shrinking the panels, so every surface below the strip keeps the height its own check
measures.

`PresetCheck` writes one pair and one document of each end into a temporary folder, with a
valid document under another extension, a file that is not a document, and a document one
folder deeper, and requires exactly those three presets in that order with their scopes and
their files; a folder that is not there lists nothing. Listing every file fails the names
line, dropping the reader fails on the broken document, dropping the sort fails the order,
and reporting every row as a pair fails the scope line. The walk is measured too: an empty
folder has no row, the first press opens the first preset going on and the last going back,
the arrows move one row at a time, a step past either end wraps, and a file the folder no
longer holds starts the walk at the end the press points from. Returning the un-wrapped index
fails the wrap line, and treating a missing file as the first row fails the back and
disappeared lines.

5.4 is undo and A/B compare (#8), both of them the pair's program data and its axis rather
than the whole surface: a `PairSnapshot` is both ends' values, routing and module sets plus
Position, Curve and the curve family, because those are what a hand changes while shaping a
sound. The timing, the duck, the sequencer pattern and the performance switches are settings
a session keeps, and a performance gesture is not an edit. `beginUndoEdit()` pushes one, and
the processor pushes one itself before every edit it performs - a copy, a swap, a capture, an
import, a scramble and a compare swap - so a press after any of them puts the pair back. The
editor calls it from each rotary's and each routing cell's `onDragStart`, which is the burst
of moves a hand actually makes, from a chooser's `onChange` in front of its write, and from a
module toggle in front of the set it writes, so a routing mode, an envelope destination, a
curve family and a module set are edits of the same kind; a host's automation opens no
gesture, so it is not undoable, and the guide states that rather than the check pretending
otherwise. The stack holds sixteen edits, oldest dropped, and `undo()` pops one and applies
it through `applyEnd`, so routing and module sets travel with the values and the host is
told; it pushes nothing itself, so the next press steps further back rather than toggling.
A loaded project clears the stack and the compare slot, because a restore is a new starting
point rather than an edit.

A/B compare is a slot beside it: the first press stores the live pair and leaves it playing,
and every press after it swaps the two, so two presses of the same button return to where they
started. The slot is not the bank, a program row or project state - it lives as long as the
instance - and a swap is pushed like any other edit, so Undo recovers the pair a compare
replaced. The swap carries Position and Curve with the pair, because the axis names the sound
the slot holds: leaving them behind would play the stored values somewhere else on the morph.
The button's light is the slot rather than a press. It is lit while a pair is stored and dark
once a loaded project clears it, so a state load cannot leave a comparison showing that is no
longer there. Both buttons sit at the preset strip's right end, the one row with width left, and
`ProgramCheck` holds them there: the five pieces are inside the window, none touches another,
and the name keeps 424 px between the arrows. `ProgramCheck` also measures the behaviour - a
hand gesture's two moves undo one at a time and the axis comes back with the second, an undo
with nothing waiting changes nothing, a copy's replaced end comes back, the first A/B press
stores without changing the sound, the next press restores the stored pair's routing cell,
the press after it returns to the edit, and the swap it made is undone like any other. The
controls that edit program data without a rotary are pressed through the window itself: a
routing cell's drag, a routing mode, an envelope destination, a curve family and a module
toggle each come back when the same control's press is undone, the toggle's own light with
the set. The compare light is measured too: dark with no pair stored, lit after the first
press and still lit after a swap, and dark again when a saved state is loaded over it.
Dropping `applyPair` from `undo()` fails the value and the axis lines, dropping the store
from the first compare press fails the store and the swap, dropping the swap's `applyPair`
fails the restored pair, dropping the cell's `onDragStart`,
the chooser's wrapper or the toggle's snapshot fails its own line, leaving the curve family
out of the snapshot fails the family line, leaving the axis out of a swap fails both axis
lines, and latching the light on the press fails the swap's light line.

## Phase 6 progress

6.1 is the morph lane: a 20 px strip under the morph row that draws the axis the pair moves
along - A at its left end, B at its right, the straight line a curve of a half draws, the
shaped line the curve in force draws over it, and a marker where Position stands on that line.
It is a drawing rather than a control: nothing in it takes a press or writes a parameter, so it
needs no undo entry and no host notification of its own. The strip takes the 26 px the panels
had left rather than a row of its own, so the window kept the 942 px it had at the time - the
height 6.2 later cut to 768: the Classic panels' seven rows, their heading and the register
row come to the 720 px the lane leaves them, and the matrix, Modern and sequencer pages sit
inside that as they sat inside 746. The three values are
read from the parameter tree on the editor's 10 Hz timer and after any copy, swap, undo or
capture, because a hand, a glide, the sequencer and a host's lane all write those parameters
and the drawing follows whichever of them moved the pair. The curve is the controller's own
`applyMorphCurve`, so the drawing cannot disagree with what sounds.

`ProgramCheck` finds the lane by id and measures both halves: the strip sits between the morph
row and the panel headings, written 0.3 through the tree the marker stands at 0.3, a curve of a
half draws the straight line, 1 crosses the middle near B and 0 keeps it near A, and with the
curve left at a half, choosing Smooth turns that line into the S the family names - 0.1 at a
quarter of the axis where Power gives 0.25. Ignoring Position in `setValues` fails the marker
line, drawing the fraction straight fails both curve lines and the S, and forcing the family to
Power fails the S alone. The readings are taken after forty 10 ms ticks rather than by waiting
for the value: the first version waited, and a lane still showing the curve of 0 from the line
above satisfied the S check while the family was being ignored, so that mutation passed until
the ticks replaced the wait.

Those readings are the lane's own numbers, so the strip is drawn as well: a lane of the class is
painted into an offscreen image at 800x120 and the pixels are read. The white column the marker
lands in has to sit within two pixels of where 0.3 of the axis falls, and the curve's row a
quarter along is turned back into a shaped amount - read against the rows its own ends draw at,
0 at the bottom and 1 at the top - that has to be within 0.05 of `shapedAt(0.25f)` on a 116 px
axis. A curve of 1 gives 0.68 at a quarter where the fraction itself gives 0.25, so a paint that
ignored the curve is a fifth of the axis out rather than a pixel. The axis is found from the
curve's own pixels - the only blue in the strip, the marker white and the rest grey - so the
measurement carries no copy of `paint`'s insets. Drawing the marker at a fixed 0.5 fails the
marker line, and drawing the fraction straight in place of the shape fails the quarter line.

6.2 fits the window into the 1366x768 laptop the plan asks for: the editor is 620x768 where it
was 620x942, and what gave way is the cell every surface is built from - 96 px to 64, with the
dial's box at 40 and the name above and the number below at 12 rather than 14. No row could
pay for it instead. The Modern page is the tallest surface at five cell rows plus the module
chooser, and at 64 px it asks 558 of the 562 its content box has, so the pair figure keeps the
line the end figures get; a row fewer on any page would take a control off the window - the
panels' seventh row is the routing mode and the trim, the sequencer's second is its eight
steps. The six morph buttons were three rows of 26 with 8 px between them, 94 px inside a row
that was 96 and is now 64; they are three rows of 20 with 2 between, the height the register
row and the edit buttons already use. The panels' bed ends one row gap past its last row: of
the working area's 578 px the seven rows, their heading and the register row come to 496, so a
box drawn down to the area's bottom would read as a row that failed to draw. The frame adds
up: 16 px of margin, 24 px each for the title, program and preset rows, the cell-tall morph
row, the 20 px lane and three 6 px gaps are 190, and the 578 px below them is what the four
surfaces share.

`ProgramCheck` prints the size it measures and requires the window to be at most 768 tall.
Writing 942 back fails that line and nothing else, which is what says the height is a fact
rather than a by-product of the pages. Putting the 96 px cell back under the 768 window fails
five: the Modern page's module chooser no longer sits inside it, the pair figure loses the
line the end figures get, both of the panels' last rows - the routing mode and the trim - fall
outside the bed, and the bed runs to the area's bottom, so the point that should be bare page
below it is inside the bed. Every layout fact the pages already had passes at the new size
unchanged: the five morph cells against the text they draw, every Modern label against its
cell, the routing cells inside their page, the lane between the morph row and the panels.

The size was then looked at rather than only measured: the editor is painted offscreen at
620x768 into a software image, and the four pages that existed then were read from the picture. Three things
were wrong. The name painted across the title row sat behind that row's buttons, with only the
letters that fell in the two 4 px gaps showing through, so it is no longer painted; the
window's own title bar names the plugin. The sequencer page left the two Classic panel beds
behind it, because the paint's condition named the matrix and Modern pages only, so a page
that draws no surface of its own showed two empty panels. And the bed's bottom edge ended
flush on the last row's value boxes; it now closes one row gap below them. A pixel fact holds
the sequencer page's space to the window's background - inside panel A below every page's
content, against a point below the bed - and putting the paint's clause back fails that fact
and nothing else.

The dials were the other loss. V4 insets a rotary by a fixed 10 px a side, which is a tenth of
a large knob's frame but half of the 40 px a cell leaves once the name above and the number
below have theirs: the ring drew at 22 px where the 96 px cell drew 48. The editor now draws
its rotaries through a look and feel that grows the bounds by the difference, giving a 32 px
ring - the share of its space the dial had at the larger cell - and leaving the labels, the
values, the six morph buttons and every cell where they were. A picture says what the layout
facts cannot: a 22 px ring reads as a dot beside the 10 px number under it.

The standalone application had the same window and one more cost: it drew its own 26 px title
bar inside the window, so the 620x768 editor became a 796 px window; the system title bar it
moved to added 36 px outside it, 804 in all. The window now has no frame of either kind, and
what the system measures is 620x768: the editor is the whole window. The title bar's two jobs
moved to the edges: an 8 px strip along the top, or Alt-drag anywhere, moves the window, and
Ctrl+W, Alt+F4 or a cross in the title row's spare 20 px between Effect and the LFO division
list closes it - that width is the only place the row leaves free, so the close costs no
height. The strip carries the name too, small, because nothing else on the window does. The
menu the right-click opens now holds the audio settings alone, as Ctrl+, does: a second close
in it would be a fourth way to shut a window with three. It opens a named WASAPI input rather
than DirectSound's
`Primary Sound Capture Driver`, a name that stands for whatever the default recording device
is; and it writes what it opened - the device type, both names and the live input and output
channels - to MorphFX-standalone.log beside the executable, which is what answers an input that
is not the microphone.

## Phase 7 progress

7.3 records the download layouts and dependencies in `docs/Installer-Layout.md`. The Windows
binaries link the MSVC runtime statically through `CMAKE_MSVC_RUNTIME_LIBRARY` in
`adapter/CMakeLists.txt`, so `MSVCP140.dll`, `VCRUNTIME140.dll`, `VCRUNTIME140_1.dll` and the
`api-ms-win-crt-*` API sets are gone from their import tables; `dumpbin /dependents` on the
Release VST3, CLAP and standalone then reads only the 16 Windows system DLLs Windows 10 x64
carries. `tools/check_windows_deps.py` reads each PE import table and fails on a runtime
import; `checks.yml` runs it on the Debug VST3 and CLAP, and `release.yml` on the Release VST3,
CLAP and standalone before packaging. The doc also records the Windows setup, zip, macOS
package and zip layouts, the macOS system-framework linkage, the missing-DLL behaviour and
the fact that ASIO is not built. The Debug render pin `cc2ae1e4f9d1d82e` stays bit-identical
after the runtime switch.

7.2 adds two checks to the Debug push gate (`checks.yml`) and the Release tag gate
(`release.yml`).

`MorphFXProjectCheck` measures a render made by REAPER 7.48 in portable mode from the
committed project `adapter/Tests/daw/morphfx-project.rpp`, its input `morphfx-input.wav` and
the committed REAPER reference `morphfx-reference.wav`. `adapter/Tests/daw/RenderProject.ps1`
downloads the pinned installer (`reaper748_x64-install.exe`, SHA-256
`a0f25382ba47f97f8de1159c0caf62cdc2ccf7265082172d32618428c510928e`), makes a fresh portable
install, writes the fixture `reaper.ini` with the built VST3 folder, scans the plugin and runs
`reaper.exe -nosplash -newinst -renderproject`. On this tree the render is 144384 frames,
48000 Hz, stereo; its levels read peak 0.104849 (-19.6 dBFS), rms 0.015768 (-36.0 dBFS), its
difference from the dry input is peak 0.500000 (-6.0 dBFS), and its difference from the REAPER
reference is peak 0.000000 and rms 0.000000, within the stated tolerance. The result line reads
`RESULT project=ok shape=ok processed=ok compare=ok`; using the dry input as the render makes
`processed` and `compare` fail and exits 1.

`MorphFXHostedEditorCheck` loads the built VST3 through JUCE's VST3 host code and calls
`createEditor()` on the hosted instance; it reads 620x768 and records `hosted=ok editor=ok`.
A hosted VST3 editor's controls live in the plugin's native view rather than the host's
component tree, so the control path is measured on a linked `PluginProcessor` and its
`PluginEditor` - the same code the bundle wraps - through the processor's host-facing parameter
objects. It reads `controls: programChoice=yes (18 rows), Morph Position=yes`, `sync:
host->editor 0.750 (wanted 0.750), editor->host 0.600 (wanted 0.600)`, `program: box picked
Slapback=yes, host A delay 0.0000 -> 0.0600`, and `RESULT hosted=ok editor=ok controls=ok
sync=ok program=ok`.

`docs/Plug-in-Followups.md` item 10 records the closure and the evaluation-licence note:
the gate downloads and runs the official REAPER installer in evaluation mode; no licence key
is committed.

7.1 is implemented as a sweep render on both sides of the render comparison. `MorphFXRenderCheck`
renders the fixed Stereo state and input a second time with Morph Position moving one value per
block toward B (`MorphFXChecks::sweepPositionForBlock`), writes `morphfx-render-sweep.wav`, renders
it twice for determinism, and requires it to be finite, audible, latency-free and different from
the fixed render. `MorphFXStandaloneCheck` takes the same state and input through the standalone
player path with the same per-block sweep and compares its render against that VST3 sweep
reference with the stated tolerance. On the Debug build `MorphFXRenderCheck` reads `sweep: peak
0.197565 (-14.1 dBFS), rms 0.021934 (-33.2 dBFS), two loads identical, differs from the fixed
render by peak 0.250875, latency 0` and `sweep=ok`; `MorphFXStandaloneCheck` reads `sweep
compare: morphfx-render-sweep.wav peak 0.000000 (-200.0 dBFS) rms 0.000000 (-200.0 dBFS) within
tolerance` and `sweep=ok`. Dropping the sweep from `renderOnce` leaves the sweep equal to the
fixed render and fails the RenderCheck line; dropping it from the standalone leaves the
standalone at the fixed render and fails the sweep comparison.
