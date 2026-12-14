# Feature plan 0.5: the next three slices

Written 2026-12-13, after `docs/Feature-Plan-0.4.md` closed. 0.4 took three rows of
`docs/Feature-Brainstorm.md`, and its Phase 8 is done: the note glide, the drawn row and the
momentary switches. This plan takes the next three, ranked below. Nothing here ships by being
written: a slice is done when a measurement in `adapter/Tests/` fails without it, and when the
guide describes it the way the window and the host show it.

## Where the plugin is

0.3 is closed except 1.3, which waits on the Apple certificate. The plugin holds 93 host
parameters, 32 register slots, 18 factory programs, a 17-version preset document and a `.mfxb`
bank file, and it reads three MIDI messages: a taught CC, a program change and a note. The
render pin is `cf6591b260cd19ed`. Five rows of the brainstorm are open, and this plan takes two
of them; the third row here is the aid the brainstorm lists.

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
| 9.2 | Hand-picked tap divisions | ProgramCheck: a chosen division survives save and reload; HostCheck: the hosted repeat follows it | S |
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

## Not in this plan

| Item | Why it waits |
| --- | --- |
| 6 Per-end diffusion | A design pass before it is a slice: four taps per end change every repeat a patch has. |
| 8 Pitch shift in the feedback loop | Needs a stability report first, because a shifter in a loop can run away. |
| 20 Draw near this patch | "Near" is undefined for a player and for a check, so it needs a stated distance. |

Linux, AAX, oversampling and mobile stay out for the reasons 0.3 gives.

## How a slice lands

The four steps in `docs/Feature-Plan-0.3.md` hold without change: a measurement that fails
today, the change with the guide and this table in the same commit, the pinned numbers that
move, and a green `checks.yml` with the benchmark's table in its log.
