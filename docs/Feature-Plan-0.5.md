# Feature plan 0.5: the next three slices

Written 2026-12-13, after `docs/Feature-Plan-0.4.md` closed. 0.4 took three rows of
`docs/Feature-Brainstorm.md`, and its Phase 8 is done: the note glide, the drawn row and the
momentary switches. This plan takes the next three, ranked below. Nothing here ships by being
written: a slice is done when a measurement in `adapter/Tests/` fails without it, and when the
guide describes it the way the window and the host show it.

## Where the plugin is

0.3 is closed except 1.3, which waits on the Apple certificate. The plugin holds 97 host
parameters, 32 register slots, 18 factory programs, a 19-version preset document and a `.mfxb`
bank file, and it reads three MIDI messages: a taught CC, a program change and a note. The
render pin is `cf6591b260cd19ed`. Six rows of the brainstorm are open, and this plan takes
three of them; the fourth row here is the aid the brainstorm lists. Item 8 joins the ranking on
the strength of its stability report.

## Principles

The four principles of `docs/Feature-Plan.md` hold here without change. The first one decides
this plan: a slice is a sound, not a control. 9.1 is the one exception this plan allows, and it
says why in its own paragraph: the sound is already there, and what it lacks is a way out.

## Ranking

| # | Item | Why it matters | Size |
| --- | --- | --- | --- |
| 9.1 | Bank presses (item 21) | The `.mfxb` document shipped in 5.1 and no press opened it, so a library could not travel from the window. | S |
| 9.1b | A named bank (item 21) | 9.1 wrote one standing file, so a player kept one library at a time; a name and a list let a second bank sit beside it. | S |
| 9.1c | A save that says it replaced (item 21) | A save under a name the folder held replaced that bank in silence, so a name typed in error read as a new library. | S |
| 9.2 | Hand-picked tap divisions (item 3) | A player picks a division per end, so a patch can be tuned to a tempo without editing a row. | S |
| 9.3 | A "what changed" line (item 26) | A program load names the two values that moved, so a recall is not a guess. | S |
| 8 | Pitch in the loop (item 8) | A repeat comes back shifted, so a delay becomes a shimmer. | L |

9.1 leads because the document and its reader already exist, so the slice is the path a player
reaches rather than new data. 9.2 is the only open row that changes a sound and needs no
definition or report, and it costs a parameter and a schema step. 9.3 is an aid, so it lands
after the surfaces it would compete with and needs its own word budget.

## Phase 9: what a player can carry

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 9.1 | The bank's two presses | RegisterCheck: a press writes the window's file, a second instance reads it, a press reads it back over the bank, and a missing file says why | S |
| 9.1b | The bank's name and list | RegisterCheck: two names make two files, each reads back on its own, the list names both, and a pick reads one | S |
| 9.1c | A save that says it replaced | RegisterCheck: a second save under a name in use says `Replaced`, and the file holds what the second press wrote | S |
| 9.2 | Hand-picked tap divisions | ProgramCheck: a pick writes both echoes, a tempo change re-resolves them, the choice survives a save and a reload, Row leaves the row's divisions, and a host's write of the pick writes both echoes. HostCheck: a host's pick plays at the host's tempo | S |
| 9.3 | A "what changed" line | ProgramCheck: the line names the two values that moved and the drawn word count does not grow | S |

9.2 needs a rule the plan states before it starts, so the check has one claim to measure: an
end's chosen division divides a quarter note at the tempo in force, exactly as a program row's
division does today, and `Row` is the default, which leaves the row in charge. Both of an end's
echoes take that one division, because the row says the two lines relate by one number and a
per-line choice would be a second row's worth of controls. The choice is a stepped program
parameter, so a morph switches it whole like the routing mode, and it travels from preset
schema version 18. A patch that never picks one resolves as it did.

9.3 needs a budget before it is work: the word count `ProgramCheck` pins is a fact of the
window, and a line that appears after a load is words on the window. The slice lands only with
a measurement that says where its words sit and what they take, and the line never takes height
from a page.

The budget, set before the work. The window is 620 wide and full on every row, so the line gets
no width of its own. The foot row goes with the panels while a page is up, so the line cannot
live there: it takes the right end of the keyboard's strip, which every surface leaves at the
working area's foot, in the slot the learn line already owns. That strip is placed over the
pages' blank bottom, so the line costs no page a pixel of height. One slot holds one message:
while a control waits for a CC the learn line keeps it, because a waiting window must not read
as a press that missed, and the recall's line comes back when the wait's message has gone. The
line names the echo time and the mix of the row that now plays, in the units the panels use:
`Echo 115.4 ms, Mix 0.62` is five words, so the budget is seven. The window's open count stays
473, because the slot is empty until a load writes it.

## Phase 9 progress

9.1 is done. `PluginProcessor::bankFolder()` names `MorpheusFX Banks` in the user's documents,
and `bankFileNamed()` makes one file in it, so a press writes one path and a check can drive the
same one. The window puts **Save bank** and **Load bank** on a row under the panels,
above the keyboard's line: the bank is the 32 registers the panels name, and the panels' spare
height pays for the row. The line beside the presses names the file a press wrote, or the
reason a read was refused, so a press that failed cannot look like one that worked. The row goes
with the panels while a page is up, for the register row's reason. A save makes its folder
first, so a first press needs no hand-made folder. A load replaces every slot, clears both
pairings, and puts the two choosers and the headings in step with what the file held.

`RegisterCheck` presses both. A stored 287 ms slot is written and the run reads `bank presses:
saved "Saved MorphFXRegisterCheck.mfxb"`; a second instance reads the same file and plays 287
ms, so the file is a bank rather than only a file. The instance's slot is then overwritten at
111 ms, and the load press puts 287 back over it and clears the pairing:
`bank presses: loaded "Loaded MorphFXRegisterCheck.mfxb"`. With the file deleted, a press reads
`bank presses: refused "no file at ...\MorphFXRegisterCheck.mfxb"` and leaves the value where
it was. The two presses and their words are measured inside the window and apart from each
other. The window's drawn words go from 464 to 466, which `ProgramCheck` now pins: `contrast:
466 words on four surfaces, lowest 6.15:1`. The check's first run, before the presses
existed, failed on the line that asks for them: `RESULT registers=FAILED`, exit 1. The run
after it reads `RESULT registers=ok audio=ok bank=ok` and exit 0, and `RESULT progbox=ok` with
exit 0 is unchanged.

9.1b follows at once, because one standing file is one bank: a player who wants two libraries
had no way to say so. The name is the file. `bankFileNamed()` takes the words a player types,
takes out what a file system refuses and returns `<name>.mfxb` in the folder, so a name cannot
reach another directory and a new name makes a file rather than writing over the last one.
`bankNamesIn()` lists the folder's `.mfxb` files, sorted without regard to case, and the row's
list is that. On the window the name is a press: it opens a box over itself, as the preset name
does, and Return takes the words. A pick from the list names the bank and does not read it, so
**Load bank** stays the one read. `ProgramCheck` pins the window's words at 467, one more than
9.1's 466, and the name's box takes its bounds only when it opens, as the rename box does, so
no hidden field sits over the keyboard's line.

`RegisterCheck` writes a bank called `First` with 287 ms in slot 12 and one called `Second`
with 111 ms, then reads each one back in a second instance, so a name is a library and not a
label: the run reads `bank names: Saved First.mfxb, then "Saved Second.mfxb"` and `bank names:
the list holds First, Second`. A pick of `First` from the list and a press on **Load bank** put
287 ms back. Before the window held the row, the same line failed: `RESULT registers=FAILED`,
exit 1. The run after it reads `RESULT registers=ok audio=ok bank=ok` and `RESULT progbox=ok`,
both exit 0, from one block that drives one window through both slices.

9.1c closes the gap the two slices left. A save under a name the folder already holds used to
replace that bank in silence: the row said `Saved`, which a player reads as a new library. The
press now looks whether the file is there before it writes, and the line says `Replaced
<name>.mfxb` when it was and `Saved <name>.mfxb` when it was not. `RegisterCheck` presses
**Save bank** twice under `First`, at 287 ms and then at 168 ms. The run reads
`bank replaces: "Replaced First.mfxb"`, and a second instance reads 168 ms from the file, so
the press replaces the bank and not only the word. The first run, before the press looked,
failed on the line that asks for the word: `bank replaces: "Saved First.mfxb"` and
`RESULT registers=FAILED`, exit 1. The run after it reads `RESULT registers=ok audio=ok
bank=ok` and exit 0, and the window's drawn words stay at 467, because the line is empty
until a press writes it.

9.2 is done. Each panel has a **Tap Division** list under its routing mode: **Row** is the
first choice and leaves the row's two divisions in charge, and 1/16, 1/8, 1/4, 1/2 or 1/1
gives that end one division, so both of its echoes land on the same note value at the tempo in
force. The choice is one program id - 59, the one after the end trim - so the adapter gives
each end its own copy, as it does for every program id: a preset stores it from schema version
18, a bank slot carries it, and a morph takes the nearer end like the routing mode. A pick
writes the end's two lines at once, a tempo change re-resolves them, and **Row** writes
nothing, so the row's own divisions play as they did. `ProgramCheck` pins the window's words
at 473, six more than 9.1b's 467: two labels and two lists on the panels.

`RegisterCheck` reads `RESULT registers=ok audio=ok bank=ok`, `PresetCheck` exits 0 with the
document at version 18, and the goldens carry the new id at 0 (Row), so no row's sound moved.
`ProgramCheck` reads `tap division: A Row, B Row`, then a pick of 1/8 at 120 bpm:
`tap division: 1/8 at 120 bpm, A echoes 62.50 and 62.50 ms, B 375.00 ms`, so both of A's lines
moved and the other end stayed. At 60 bpm the same eighth reads `tap division: 1/8 at 60 bpm, A
echoes 125.00 and 125.00 ms`; a save and a reload of that patch read `tap division: reopened
"1/8", A echoes 125.00 ms`; and **Row** with row 2 loaded reads `tap division: Row leaves row
2's 125.00 and 250.00 ms`. The contrast run reads `contrast: 473 words on four surfaces,
lowest 6.15:1` and `RESULT progbox=ok`, exit 0. Before the lists existed the same line failed:
`tap division: A none, B none` and `RESULT progbox=FAILED`, exit 1.

The hosted repeat the ranking row names is measured too. A host reaches the pick as a
parameter rather than through the panel, so `HostCheck` writes A's id 59, silences B and loads
program 2, whose A lines are an eighth and a quarter. At the playhead's 65 bpm a sixteenth is
57.69 ms: `tap division: hosted pick 1/16 at 65 bpm repeat 57.00 ms (want 57.69), host at 120
at 31.00 ms (want 31.25), the copy "1/16"`. Before the adapter honoured a hosted pick the same
line read the row's division, `repeat 115.00 ms` and then `62.00 ms`, and the run failed with
`pick=FAILED`, exit 1.

The resolve follows the parameter itself, not the window's list. The adapter listens to each
end's copy of the pick id, so a write from the list, a host, a preset or a program load resolves
both of that end's echoes, and the message thread does the writing, because automation may
arrive on the audio thread. A morph writes no parameter, so it needs no resolve of its own: each
end's lines follow that end's choice, and the morph plays the pair it sits between.
`ProgramCheck` pins the write the list does not make: `setSide` writes A's id 59 as a host does,
and at 60 bpm the run reads `tap division: a host's pick 1/2 at 60 bpm, A echoes 500.00 and
500.00 ms`. Before the listener the same line read the row's `125.00 and 250.00 ms`, and the run
failed with `[FAIL] a host's write of the pick writes both of that end's echoes` and `RESULT
progbox=FAILED`, exit 1. The hosted parameter count, which 9.2 left at the old 93, was caught
by the same run:
the pick is one id per end, so the count is 95, and `parameters: 95 (expected 93) MISMATCH` was
the first failure. `ParameterIds.txt` gains the two ids as well: `ParamCheck` read `id count:
golden 93, plugin 95` before they were added, and now reads `ids 95 compared with
ParameterIds.txt`. The render check was re-run with the pick id in place, and its figure did not
move: `reference: cf6591b260cd19ed bit-identical`, `reference=ok`, exit 0, because the patch it
plays holds Row, which writes no delay. It plays one patch rather than a row each, so the
sixteen rows' audio has no pin of its own: their golden carries 0 in the new column, and a 0
writes no delay.

9.3 is done. A program load writes a line that names A's echo time and A's mix in the units the
panels use, so a recall is not a guess. The line takes a slot the window already has, so it
gains no width and no height, and it is hidden until a load writes it. The budget was seven
words and the line is five.
`ProgramCheck` reads `what changed: "Echo 115.4 ms, Mix 0.62"` after a host's load of row 2,
and `what changed: at open ""`, so the slot stays empty until a load writes it and
the contrast run still counts 473 words on four surfaces. Before the line existed the same block
read `what changed: ""` and `[FAIL] a program load names the echo time and the mix of the row
that now plays`, `RESULT progbox=FAILED`, exit 1. The run after it reads `RESULT progbox=ok`,
exit 0. The timer is what hears a host's change: it compares the processor's row with the row
the tick began on, because a list rebuild inside the tick has already moved the box.

The line's first home was wrong. It took the foot row's status slot beside the bank's presses,
and that row goes with the panels while a page is up, so a host's load on the Modern or the
routing page said nothing. The line now takes the right end of the keyboard's strip, the slot
the learn line owns: the strip is on every surface and sits over the pages' blank bottom, so
the line gains no height and takes none from a page. The slot holds one message, and a wait for
a CC outranks a load, because the wait is a state a right press left behind. `ProgramCheck`
presses each page's button, loads row 2 from the host, and reads `what changed: on the Modern
page "Echo 115.4 ms, Mix 0.62", visible 1`, the same on the routing page and the same on the
sequencer page. Before the move
the block read `what changed: on the Modern page "", visible 0` and failed with `[FAIL] a load
on a page still names the echo time and the mix`, and its placement pin read `[FAIL] the line
takes the keyboard strip's slot and no height from a page`; `RESULT progbox=FAILED`, exit 1.
The keyboard's daylight pin now leaves the strip's third line out of its walk, as it already
left the learn line out, and still reads `key line: top 750, lowest control moduleFigurePair at
748, daylight 2`. The run after it reads `RESULT progbox=ok` and `RESULT registers=ok audio=ok
bank=ok`, both exit 0, and the contrast run still counts 473 words, because the line is hidden
until a load writes it.

A sound can arrive by another route, and the line then named values that no longer played: a
register's pick and a preset's load left the row's words standing. The line now goes with the
sound it described. A register's pick clears it, from the list or from a host; so do a preset's
load, a bank's read, an undo, a compare, a snapshot's recall, a copy, a swap and a capture. The
timer clears it for a host's register too, but not in the tick that wrote the line, because a
program load clears the pairing as well. `ProgramCheck` picks register A, then loads a preset
over row 2, and reads `what changed: after a register pick ""` and `what changed: after a
preset load ""`. Before the lines went, the block read `what changed: after a register pick
"Echo 115.4 ms, Mix 0.62"` and `[FAIL] a register's pick clears the line it described`,
`RESULT progbox=FAILED`, exit 1. The run after it reads `RESULT progbox=ok` and `RESULT
registers=ok audio=ok bank=ok`, both exit 0, and the contrast run still counts 473 words.

6a is item 6's control, and it lands before the sound it will describe: the design pass
(`docs/Design-6-Per-End-Diffusion.md`) decided the taps, and the dial that sets their depth is a
program value the row, the bank and the preset all carry. The first measurement is the panel it
needs. `ProgramCheck` read `diffusion: dial absent, routing box 194 px in a 198 px cell,
"Ping-pong" needs 66.8 px` and `[FAIL] the routing list keeps its longest name in one cell,
beside the trim and the diffusion dial`, `RESULT progbox=FAILED`, exit 1. A cell is 99 px, which
leaves a 95 px box, and the longest name needs 66.8 px, so the mode list narrows to one cell and
the dial takes the third, with the trim between them. The run after it reads `diffusion: dial
both ends, routing box 95 px in a 99 px cell, "Ping-pong" needs 66.8 px, host reads 0.62`,
because the dial writes the parameter a host reads, and the row takes no height from the
panels.

The value is a program parameter appended at 60, so a bank slot holds it and a preset stores it
from schema version 19: a version-18 document reads 0 at both ends, which is the bypass its
build played, and a version-19 document without the value is refused by name. `PresetCheck`
reads `each end's diffusion round trips through the document`, `a version-18 document reads each
end's diffusion as off` and `a version-19 document without a diffusion depth is refused by
name`. Two pinned lists moved with the new column, and that is the whole diff: `Programs.txt`
and `BankValues.txt` gained a 0 at the end of every end's values, and the runs read `program
values: 32 ends, 32 of 32 covered with Programs.txt, 0 mismatched` and `RESULT registers=ok
audio=ok bank=ok`. The host's list grows to 97 ids, pinned in `ParameterIds.txt` as `94939  A:
Diffusion` and `95900  B: Diffusion`, and `ParamCheck` reads `ids        97 compared with
ParameterIds.txt`. The render pin does not move: `RenderCheck` reads `reference=ok` with the
dial at 0, which is what the bypass is for. The drawn word count is 477 - the 473 plus two
labels and their two values - and the keyboard's daylight stays at 750, with the panels' last
row where it was. The core's stress patch counts the parameters the controller does not own
and drives each to its hard end, so the new value makes that pin read 34, and `DelayTest` reads
`parameters: 61 stable ids with complete metadata`. Both of the core's pins were one behind
before this slice - 9.2 added the tap division and left them at 59 and 32 while the table held
60 and the patch already drove 33 - so `DelayTest` was failing at the commit 6a started from,
and 6a moves the two to 61 and 34.

6b is the sound 6a's dial describes. `Diffuser` holds four all-pass stages a channel at fixed
lengths, on the way in and outside the loop, so the first repeat carries the smear and every
repeat recycles it. An amount of 0 passes the input, so the render pin does not move. A pair
that runs two graphs gives each graph its own end's lengths, so an A/B morph widens by two
textures; a single engine plays the morph, so it holds the A end's table and the ends differ by
depth there. Two sets in one engine would mean both chains running and a blend of two all-pass
outputs, and that sum combs. The end travels from the adapter through the pool to the graph's
engine, so a graph costs one table: 84,324 bytes for A and 91,700 for B at 192 kHz stereo, and
176,024 for a pair.

The first measurement is the width. `ParamCheck` writes the wet alone, renders one mono burst
twice - at 0 and at 0.7 - and correlates the two channels over the burst. It read `diffusion:
amount 0 reads 1.000 apart, amount 0.7 reads 1.000 apart` and `[FAIL] a diffused end separates
its two channels`, exit 1. The run after it reads `amount 0.7 reads 0.467 apart`, against a bar
of 0.90. `src/Tests/DelayTests/DiffusionTest.cpp` pins the rest: `84324 bytes at 192 kHz
stereo`, the echo begins at 4410 at every amount, the ceiling render peaks at 1.309 and stays
finite, and process() makes no allocation. The chain is not counted in `moduleBytesFor`: it is
part of the delay path and cannot be turned off, so `getDiffusionBufferBytes()` reports it. The
per-end tables read `the ends take different lengths (max diff 0.416701)`, `84324 bytes for one
end at 192 kHz stereo, 91700 for the other` and `a graph prepared for B holds B's lengths`.
`ProgramCheck` builds a real pair through the processor - A's set full, B's the two delays -
and reads `diffusion: A graph 21084 bytes, B graph 22924 bytes`. With the end
mapping forced to A it reads `21084` twice and `[FAIL] each graph of a two-set pair takes its
own end's diffusion lengths`, `RESULT progbox=FAILED`, exit 1. The render pin still reads
`reference=ok`, because a single engine keeps the A table.

## Item 8: pitch in the loop

Item 8 is the largest sound change on the brainstorm, and the plan holds it no longer. The
stability report (`docs/Stability-8-Pitch-In-Loop.md`) finds the loop bounded: the 0.95 ceiling
and the shifter's unity gain hold it at 20x, and the output clamp holds the rest. The design
pass (`docs/Design-8-Pitch-In-Loop.md`) takes the item into the plan and corrects two of the
report's four gates. The delay range does not need to drop, because the main line holds `T` and
the shifter's own line holds its 50 ms. The reported latency does not change, because the dry
never passes the loop shifter. The two gates that hold are the shifter's gain at or below 1 and
the loop's ceiling including it. The item lands in two slices: 8a is the control, 8b is the
shifter in the loop, and the render pin stays where it is because 0 is the bypass.

8a is the control. `LoopPitch` is a program value at 61, so the host's list grows to 99 - `a61`
94940 and `b61` 95901 - the preset is version 20 and the bank key is `p61`. The first
measurement is the panel cell. With the list absent, `ProgramCheck` read `loop pitch: absent,
box 0 px in a 0 px cell, longest name 0.0 px, shows "" at a host's 0, writes -100 at the top
item and -100 at the bottom` and `[FAIL] the loop pitch list sits in the tap-division row's
spare cell and writes its parameter`, `RESULT progbox=FAILED`, exit 1.

The design pass said a stepped slider. The cell holds a labelled list beside the division, so
the control is a list of whole semitones, and it reads `loop pitch: on A's tap-division row, box
97 px in a 101 px cell, longest name 27.5 px, shows "0" at a host's 0, writes 12 at the top
item and -12 at the bottom`. The check's own first run found a fault in the shared list helper:
it wrote the item's index, so the item named `0` wrote +12 semitones, and the display named the
bypass `-12`. The helper now offsets by the parameter's own lowest value, which is -12 for the
shift and 0 for the destination, the routing mode and the tap division, so those three keep
their bounds. The drawn word count moves from 477 to 483 - the two labels and their two values -
and the other checks read `each end's loop pitch round trips through the document`, `a
version-19 document reads each end's loop pitch as off`, `a version-20 document without a loop
pitch is refused by name`, `parameters: 99 (expected 99)` and `ids 99 compared with
ParameterIds.txt`. The render pin does not move: `RenderCheck` reads `reference=ok` with the
shift at 0.

8b is the shifter. Two `PitchShifter` stages, one per path, run on the frame the loop writes -
the smeared input and both gains - so every repeat comes back by the ratio and the first one
is already shifted and one shifter length late. The evidence came from
`src/Tests/DelayTests/LoopPitchTest.cpp` before the engine changed:

```
[FAIL] loop pitch: first = 500, expected 1000 +/- 100
[FAIL] loop pitch: second / first = 1, expected 2 +/- 0.1
[FAIL] loop pitch: first = 250.089, expected 300 +/- 8
[FAIL] loop pitch: second = 500.089, expected 600 +/- 14
```

After it:

```
[PASS] loop pitch: the repeats climb, 1000 Hz then 2000 Hz at +12
[PASS] loop pitch: the repeat lands at 300 ms, the next at 600 ms (delay 250 ms + 50 ms a pass)
[PASS] loop pitch: the shifter's constant gain is 1.000 at +12
[PASS] loop pitch: the shifter's constant gain is 1.000 at -12
[PASS] loop pitch: two shifters hold 307264 bytes at 192 kHz stereo
[PASS] loop pitch: +12 holds, max |out| = 0.87, below 20 Hz rms 0.0869
[PASS] loop pitch: -12 holds, max |out| = 0.81, below 20 Hz rms 0.0870
```

Four things changed on the way. A turn of the list dropped the wet for the shifter's 50 ms,
because a bypassed shifter's line was empty when it engaged: the line is fed every frame now,
and the frame crossfades over 10 ms, so the quietest 5 ms window across a turn reads 0.601
against a level of 0.588, and a turn adds no step beyond four times the shifted loop's own. The
shifter takes the whole frame the loop writes, not the feedback alone: the slice's own check
asks the first repeat to be shifted, and a shifter on the feedback would leave it clean. The
gain gate measures a constant input, not an impulse: a downward sweep never carries an impulse
back at full weight, so an impulse reads 0 and says
nothing about the pair's weights, while a constant reads 1.000 at both ends. And the host's
check runs on its own instance, with A at 250 ms and B at 700 ms, so its window names the end
it read. Its first version ran on the shared instance and wrote only end A. The writes landed
and the position held 0, but that instance was still playing the program the checks before it
had loaded, with that program's mix and module set: the burst came back dry, one input-shifter
length late, and no echo at A's 250 ms. The check was measuring the program, not the end, and
setting both ends alike hid it. It now reads A's repeat at 0.5 kHz with B's window empty, and
the position it wrote is read back: `loop pitch: A's repeat 1 kHz 4855.0562 at 0.5 kHz 0.1048,
B's 0.0000, position 0.00` and `looppitch=ok`. The bypass is exact: `RenderCheck` still reads
`reference: cf6591b260cd19ed bit-identical`, so a patch at 0 sounds as it did.

## Item 20: a draw near this patch

Item 20 is the last open row of `docs/Feature-Brainstorm.md`. It waited because "near" was
undefined for a player and for a check. `docs/Design-20-Draw-Near.md` states the distance
before the work: a near draw blends the patch that is playing one quarter of the way toward
a fresh draw, through the interpolation a morph already publishes.

10.1 is the slice. `PluginProcessor::nearDraw(seed)` snapshots both ends, blends each toward
the drawn end at `kNearDrawDistance` (0.25) with `interpolateParameter()` and
`interpolateMatrices()`, and writes the result through `applyEnd()`, so routing and module
sets travel with the values and the host is told. A continuous value moves at most a quarter
of its travel; a stepped choice keeps its value below one half; a routing cell moves a
quarter toward zero (40 -> 30, -20 -> -15); each end keeps its own module set, so a pair whose
ends build different sets is not refused as a capture is; the pair's own controls keep their
values. It is an edit on the undo stack under "Near draw", clears the register pairing and
the user row, and marks both ends imported like a scramble. The seed comes from the same
counter a scramble uses, so a session's draws walk one sequence.

The window puts **Near** beside **Scramble** on the Modern page's heading row, at the right
end with Scramble to its left so the reading order matches the tab order. `ProgramCheck`
measures the press on a pair set by hand, with different values, routing cells of 40 and -20
and two different module sets. It reads `near draw: button Near 56x20 at 540,8, scramble at
460, heading 1.09 of its font` and `near draw: travel 0.243 of range at most, moved 1,
stepped kept 1, cells 30/-15, sets kept 1, pair kept 1`, and requires every value to be the
quarter blend the generator names for seed 1, the travel to stay inside 0.25, stepped
choices to stay, both cells to move, both sets and the pair's controls to stay, undo to put
the pair back, and seed 7 to repeat while seed 8 differs. Before the change there is no Near
button and no `nearDraw`, so the block fails at its first line; with the distance set to 1
the same block reads `travel 1.000 of range at most, moved 1, stepped kept 0, cells 0/0,
sets kept 1, pair kept 1 MISMATCH` and fails `a near draw's distance is the stated quarter`,
`a near draw is the current pair blended a quarter of the way toward the draw`, `a near draw
stays inside a quarter of each control's travel and keeps stepped choices`, `a near draw
moves each routing cell a quarter toward zero` and `RESULT progbox=FAILED`, exit 1. With the
distance at 0.25 the run reads `RESULT progbox=ok`, exit 0. The drawn word count moves from 486 to 487 for the Near button,
the Modern page's tab walk reads 47 of 47 controls, and no parameter id, preset field or
core render path changed.

## Not in this plan

Every row of `docs/Feature-Brainstorm.md` that was open when this plan was written is done.
Linux, AAX, oversampling and mobile stay out for the reasons 0.3 gives.

## How a slice lands

The four steps in `docs/Feature-Plan-0.3.md` hold without change: a measurement that fails
today, the change with the guide and this table in the same commit, the pinned numbers that
move, and a green `checks.yml` with the benchmark's table in its log.
