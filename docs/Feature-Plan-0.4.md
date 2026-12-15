# Feature plan 0.4: the next three slices

Written 2026-12-12, after `docs/Feature-Plan-0.3.md` closed. That plan's Phase 7 took the first
candidate from `docs/Feature-Brainstorm.md`, and 7.1 is what the wet tilt became. This plan
takes the next three, ranked below. Nothing here ships by being written: a slice is done when a
measurement in `adapter/Tests/` fails without it, and when the guide describes it the way the
window and the host show it.

This plan is closed. The counts, limits and status in "Where the plugin is" are the state when
it was written.

## Where the plugin is

0.3 is closed except 1.3, which waits on the Apple certificate. The plugin holds 93 host
parameters, 32 register slots, 18 factory programs, a 17-version preset document and a `.mfxb`
bank file, and it reads two MIDI messages: a CC a control was taught, and a program change. The
render pin is `cf6591b260cd19ed`. Nine rows of the brainstorm were open when this plan was
written, and this plan took three of them.

## Principles

The four principles of `docs/Feature-Plan-0.3.md` hold here without change. The first one
decides this plan: a slice is a sound, not a control. Each row below moves what a player hears
or can reach in one gesture, and each names the check that fails without it.

## Ranking

| # | Item | Why it matters | Size |
| --- | --- | --- | --- |
| 1 | `8.1` Morph from a note (item 14) | A key press starts the glide, so the move lands on the beat. The engine already glides; what is missing is the trigger. | M |
| 2 | `8.2` A random source in the matrix (item 5) | The matrix has three sources and a randomiser that draws inside every range. A fourth source turns a drawn value into a moving one. | S |
| 3 | `8.3` Momentary freeze and mute (item 15) | Freeze and Mute are latches. A footswitch holds while it is pressed, and a player expects that on the same four buttons. | S |

The order is what a player notices first, then what this tree can measure cheaply. 8.1 is the
largest because it touches the block's MIDI path and the glide's own start; 8.2 and 8.3 sit on
paths that already exist.

Each row passed the same four tests before it was ranked: it changes a sound, its proof fails
today, it does not wait on a definition, and it does not move every golden.

## Phase 8: from the player's hand

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 8.1 | A note starts the morph | HostCheck: a note-on starts the move and an impulse after Duration lands on the other end, and the same patch without the note stays where it was | M |
| 8.2 | A random source in the matrix | DelayTest: a drawn source stays inside its range; HostCheck: a cell aimed at the wet level moves the render | S |
| 8.3 | Momentary freeze and mute | ProgramCheck: a press holds while the button is down, a release ends the hold, and a second press still latches | S |

8.1 needs a rule the plan states before it starts, so the check has one claim to measure: a
note-on moves Position to the end the pair is not at, over the Duration the session holds -
milliseconds, or a beat length when `MorphDurationBeats` is above 0. `MorphController` already
glides a pair, so the work is the trigger and not the motion. The block reads MIDI now for a CC
and a program change; a note is a third message on the same path, and a note-on while a glide
runs retargets from where the sound has reached, as a second program change does. Velocity does
not enter: a footswitch has none, and a second meaning for it would need its own row.

`HostCheck` can measure it the way 6.3 measured the Position cell: path A at 100 ms and path B
at 550 ms, one impulse where the glide begins, and one after Duration. The first impulse must
reach A's window and the second B's. The same render with no note is the failure proof, because
the pair stays on the end it held.

8.2 adds a fourth source row. The grid is program data today: three sources of nine destinations
per end, 27 signed percent values and so 27 bytes each. A fourth source makes 36 per end, which
is a preset schema version with the reader taking every older document, and it adds one
source label and 18 cell values to the routing page, so the 444-word pin moves and is read from
the run.
The source wears the constraint the cell already carries: its weight is the range it moves
inside, so a cell at 20 percent stays inside its span and cannot jump to a value the patch did
not set. `Randomizer` supplies the draws - SplitMix64 from a seed, deterministic on every
platform - and its control-thread rule does not change, because the source reads words it drew
once and not the generator itself.

The two halves of the proof sit in the two checks that already own them. `DelayTest` holds the
range: a drawn source stays inside its span over a fixed seed, and a run of it is not constant.
`HostCheck` holds the sound: one cell aimed at the wet level moves the render, and the same
patch with the cell at 0 does not.

8.3 adds a gesture, not a parameter. `FreezeA` (47), `FreezeB` (48), `MuteA` (52) and `MuteB`
(53) are switches a host lane writes and a project saves, and that does not change. A press
closes the switch at once, so the hand hears what it pressed. A release before the hold time -
250 ms - leaves the switch as the press left it: a short press latches, and a second tap on a
latch takes it off. A longer press is a hold, and the switch opens when the button is let go. A
press the pointer leaves without lifting ends there too. The length is the mouse event's own
time, not a clock the switch keeps, so the check reads a 400 ms hold without waiting for one.

`ProgramCheck` measures the states: a press reads the switch on and the block that follows
reads the engine's own freeze on, a release past the hold time reads it off, a tap latches, a
second tap unlatches, and a press that leaves the button ends its hold. Mute carries the same
gesture. The held level is already pinned by 0.3's freeze latch line, so the new lines are
about the gesture and not about the sound. A host cannot hold a switch, and this plan does not
pretend it can: an automation lane writes 0 and 1, and the latch stays the lane's meaning.

## Phase 8 progress

8.1 is done. A note-on from the host's MIDI input starts the pair's glide: the move heads for
the end the pair is not at, over the morph Duration - milliseconds, or a beat length when the
count is above 0 - and it lands there. A second note brings it back, and a note during a move
turns the pair around from where it stands, because the glide takes the end it is heading for
as its reference. Velocity does not enter, a note-off is not a press, and a glide ends any
preview, as the window's own Morph button does. The block records the note and the message
thread starts the move, for the reason a program change waits for that thread: a start writes
controller state and a parameter.

`HostCheck` sends two notes through the host's input and reads them in the sound. Path A is
100 ms and path B is 550 ms, so an impulse says which end sounds when its echo arrives, and
each impulse sounds before its note. The run reads `note glide: A/B after each note
0.1666/0.0000, 0.0000/0.1417, 0.1541/0.0000; with no note 0.1571/0.0000, 0.1505/0.0000,
0.1608/0.0000`: A, then B after one note, then A after the second, and A three times when no
note arrives. With the note's branch removed the run reads A for both notes
(`0.1666/0.0000, 0.1624/0.0000, 0.1569/0.0000`) and the `note` token fails; nothing else in
the run moves.

The pair's blend is read at each echo rather than at the impulse, so a window that lands
during a glide hears the blend of that moment. The check spaces its notes so each impulse's
both echoes fall while the pair sits still, and its windows stop at the end of the render
rather than reading past it.

8.2 is done. The matrix holds a fourth source row, `Random`: a drawn level in -1 to 1 that
takes a new level every 10 ms of audio, so a cell there adds movement with no beat, and its
speed does not follow the host's buffer size. A cell's weight is still the range the
row moves inside, so a 20 percent cell on a base of 0.5 moves it by at most 0.2 either way.
The level is chosen from the engine's own frame count, and a cell is applied once per chunk,
so a chunk keeps the level of its first frame: a block of 10 ms or less keeps every level and
a longer block skips the levels inside it. The level is a pure function of the step:
`Randomizer::levelAt()` runs SplitMix64's finalizer over the step and one fixed seed, so the
row has no table to wrap and repeats only when the 64-bit step count wraps, about 5.8 billion
years at one level per 10 ms. The audio thread allocates nothing and two engines
agree. The first version drew 1024 levels into a table, so a patch looped every 10.24 seconds;
this change removes that loop.

`DelayTest` holds the range, the movement and the rate: `a drawn source stays inside its span
(0.362453 .. 0.613821 for a 20 percent cell on 0.5)` and `a drawn source steps at a fixed 100
levels a second (64-frame blocks: 200, 320-frame blocks: 200 in two seconds)`. The rate check
read 1379 and 276 before the change, because a level arrived per block. The period is pinned
too: `a drawn source does not repeat after 1024 levels (0.701807 at the first, 0.450906 after
10.24 s at 44100 Hz; step 2^62 reads 0.11247)`. With the table in place, the same check read
`-0.565531` at both marks, and the far-step checks failed to build because no function answered
a step. The ceiling patch's drawn cells are cleared in `test_stress_ceiling_does_not_grow`: the
row at full weight would decide which return peaks higher, and that check reads the loop's own
loss. Its returns read `1.04067` then `0.886564` once the row no longer moves them, where the
patch with the row landed read `1.89991` then `1.98442` and failed the quieter-second check.
`HostCheck` holds the sound: one cell at 100 percent on path A's level makes the 100 ms windows
of a steady tone read `53.766272..670.344222`, where the table read
`73.388110..606.962291`, and the same patch with the cell at 0 reads
`299.997825..299.997825` either way. The routing page drew 462 words before this row and 464
after it, so the old 444 pin was stale; the contrast check now pins 464, the count the run
reads.

The preset document is version 17: a cell may name source 3, and a document written before 17
that names one is refused, because no build of that version could have written it. The render
pin does not move, because a patch with no drawn cell routes nothing.

8.3 is done. The four switches are a `HoldSwitch`: a press closes the switch at once, a release
before 250 ms latches it as the press left it, a longer press opens it when the button is let
go, and a press the pointer leaves ends there. A press on a latched switch holds it on while the
finger is down, and the tap takes the latch off, so a latch stays a press that flips. Return
still latches, because a key is a press that lifts at once. The buttons keep their attachments,
so a host lane, a restored project and this surface are still one value, and the Effect switch
is unchanged.

The light still reaches a screen reader. A hold is not a click that toggles, so the switch is
made toggleable by hand: the reader hears a switch, checked while the lamp is lit, with an On
or Off value, and a click still does not flip it. `ProgramCheck` builds the handler a window
would build for a freeze and a mute switch, lit and dark, and reads the state and the value.

`ProgramCheck` reads `momentary switches: freeze press 1 tap 1 second 1 hold 1 leave 1, mute
hold 1 tap 1` and `RESULT progbox=ok`. Before the change the same lines read `freeze press 0
tap 1 second 1 hold 0 leave 0, mute hold 0 tap 0` and five checks failed, because a plain
button toggles on the release and never on the press. The guide's switch bullet and its Freeze
section state the hold.

## Not in this plan

| Item | Why it waits |
| --- | --- |
| 6 Per-end diffusion | A design pass before it is a slice: four taps per end change every repeat a patch has. |
| 8 Pitch shift in the feedback loop | Needs a stability report first, because a shifter in a loop can run away. |
| 20 Draw near this patch | "Near" is undefined for a player and for a check, so it needs a stated distance. |
| 3 Hand-picked tap divisions | Small value beside 4.3, which already reaches the sound a tempo-synced patch needs. |
| 21 Bank buttons | A library surface rather than a sound, and the browser's path is the one a check can drive. Taken by `docs/Feature-Plan-0.5.md` as 9.1. |
| 26 A "what changed" line | An aid that competes with the pinned word count, so it needs its own measurement first. |

Linux, AAX, oversampling and mobile stay out for the reasons 0.3 gives.

## How a slice lands

The four steps in `docs/Feature-Plan-0.3.md` hold without change: a measurement that fails
today, the change with the guide and this table in the same commit, the pinned numbers that
move, and a green `checks.yml` with the benchmark's table in its log.
