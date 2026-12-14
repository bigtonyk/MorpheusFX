# Feature brainstorm: candidate slices after 0.2.1

Written 2026-12-09. This file holds every idea raised in the 0.2.1 review, so none of them is
lost. It is not a plan and nothing here ships by being written: a slice is done when a
measurement in `adapter/Tests/` fails without it, and the guide describes it the way the window
and the host show it. The ordered plan stays in `docs/Feature-Plan-0.3.md`; this file is the
wider list it draws from.

Re-read 2026-12-12, when 0.3 closed: every row it borrowed is done, so the status column names
the slice that did it. What is left is here, and the "chosen next" section names the first one.

Each row says what the player gets, what proves it, what it costs, and whether it is already
planned. `planned` names the slice in `docs/Feature-Plan-0.3.md`. `new` means this file is the
only place it is written down. An effort of S is roughly a day, M a week, L more.

## Sound

| # | Change | What it does | Proven by | Size | Status |
| --- | --- | --- | --- | --- | --- |
| 1 | Morph any two presets | Two `.mfxp` files become the A and B ends, from the window's **Two files** button | ProgramCheck: two files become the pair and the blend renders their middle | M | done 3.3 |
| 2 | LFO rates as divisions | A tempo change moves the modulation, as it already moves the echoes | HostCheck: the same move at two tempos keeps its musical length | S | done 4.3 |
| 3 | Hand-picked tap divisions | A player picks a division per end and the patch keeps it | ProgramCheck: a chosen division survives save and reload | S | done 9.2 |
| 4 | Position as a matrix destination | An LFO or an envelope moves the morph itself | HostCheck: a source moves Position and the ends cross | M | done 6.3 |
| 5 | Random source in the matrix | Expose the constrained randomiser S8 wrote as a per-cell source | DelayTest: a drawn source stays inside its range; HostCheck: the render moves | S | open |
| 6 | Per-end diffusion | Small randomised all-pass taps before the line; a short delay sounds wide | HostCheck: the tails decorrelate; DelayTest: the render stays finite | M | 6a and 6b done |
| 7 | Tone tilt on the wet return | One control from dark to bright, after the loop | HostCheck: the tilt moves the wet at 1 kHz and 8 kHz and leaves the dry | S | done 7.1 |
| 8 | Pitch shift in the feedback loop | Plus or minus twelve semitones, stepped; a delay becomes a shimmer | HostCheck: a repeat lands an octave up; DelayTest: the loop stays stable | L | design pass written |
| 9 | Freeze with a crossfade | The hold fades in and out, so the latch does not click | HostCheck: the transition has no step; the held level matches | S | dropped, measured |
| 10 | A sidechain key for the duck | The duck follows a second bus, as a host's key does | HostCheck: a key signal lowers the wet and never reaches the output | M | done 6.1 |

Notes on the larger items. Item 8 needs a new engine stage, and it is the largest sound change
on this list. Its stability report is `docs/Stability-8-Pitch-In-Loop.md` and its design pass is
`docs/Design-8-Pitch-In-Loop.md`. The stage is bypassed at 0, so the render pin does not move.
Item 6 is small in controls and large in algebra: four all-pass taps per end change every repeat
a patch already has. Its design pass is
`docs/Design-6-Per-End-Diffusion.md`: 6a lands the depth as a program value and the dial that
sets it, and 6b is the taps themselves. Item 9 was dropped on
2026-12-12 by measurement, not by taste: `HostCheck` reads the largest sample step either side
of the latch at `0.000433 -> 0.000216` closing and `0.000216 -> 0.000216` opening, so the
switch moves the render less than the decay it stops, and the line is pinned there now.

## Play

| # | Change | What it does | Proven by | Size | Status |
| --- | --- | --- | --- | --- | --- |
| 11 | MIDI CC learn | A controller moves any parameter it was taught | HostCheck: a CC moves the parameter through the host's MIDI input | L | done 4.1 |
| 12 | Program change selects a row | A live set changes sounds from the keyboard | HostCheck: a program change arrives at the row it names | S | done 4.2 |
| 13 | Record a morph gesture | A hand sweep of Position plays back at its recorded tempo | HostCheck: a recorded sweep sounds when it was recorded | M | done 4.4 |
| 14 | Morph from a note | A key press starts the glide, so the move lands on the beat | HostCheck: a note starts the move and the echo follows the Duration | M | open |
| 15 | Momentary freeze and mute | A press holds while held, as a footswitch does | ProgramCheck: press, hold and release each do what the switch says | S | open |
| 16 | Snapshots A, B, C and D | Four stored pairs, not one | ProgramCheck: each of the four returns the sound it stored | S | done 3.4 |
| 17 | An undo list you can see | The sixteen steps exist; the window names them | ProgramCheck: the history names each step and restores any of them | S | done 5.4 |

Item 14 depends on the glide path 3.2 of the 0.2.0 work left in place. Item 15 changes what a
latch does, so it has to keep the latch too: a press that holds and a press that stays are two
different gestures on one button.

## Library

| # | Change | What it does | Proven by | Size | Status |
| --- | --- | --- | --- | --- | --- |
| 18 | Programs a player can own | A row gets a name the player chooses | ProgramCheck: a renamed row survives save and reopen | M | done 3.1 |
| 19 | Tag, search and favourite | The browser finds a file the arrows would not show first | PresetCheck: a tag filters and a search finds | M | done 3.2 |
| 20 | Draw near this patch | `scramble(seed)` exists; a near draw uses the blend machinery | ProgramCheck: a near draw stays inside a stated distance | S | open |
| 21 | Bank buttons | A press writes the `.mfxb` bank and a press reads it back | RegisterCheck: a saved bank reads back from the window's path | S | done 9.1, 9.1b, 9.1c |

Item 20 has one open question: what distance means. The plan should state it in the player's
terms before the slice starts. Item 21 needs a path a console check can drive, which is why the
preset browser uses a folder rather than a dialog.

## Surface

| # | Change | What it does | Proven by | Size | Status |
| --- | --- | --- | --- | --- | --- |
| 22 | Scale the editor | 100, 125 and 150 percent, all inside 768 px | ProgramCheck: every cell moves together and still fits | M | done 5.2 |
| 23 | The tail, drawn | The window shows how long the repeats last, not only how loud | ProgramCheck: the drawn length follows the delay and the feedback | S | done 5.3 |
| 24 | Master output trim | The pair as a whole can be levelled | HostCheck: the pair's level moves and both ends keep their balance | S | done 6.2 |
| 25 | A contrast floor and a focus ring | The second half of accessibility, after the keys | ProgramCheck: each control meets the floor and draws a ring | S | done 5.1 |
| 26 | A "what changed" line | Two lines after a program load: the new tap times, the new mix | ProgramCheck: the line names the two values that moved | S | done 9.3 |

Item 26 is an aid, not a feature: it must never take height from a page that a check measures.

## Delivery

| # | Change | What it does | Proven by | Size | Status |
| --- | --- | --- | --- | --- | --- |
| 27 | An AU on macOS | Many Mac hosts open AU before VST3 | a load through the AU wrapper restores the same state | M | done 1.2 |
| 28 | An installer | A fresh machine installs and a host finds the plugin | a fresh install finds the plugin with no hand copy | M | done 1.4 |

Signing is the one slice of 0.3 still open, and it waits on the Apple certificate rather than on
this file. `docs/Mac-Signing.md` holds the six secrets and the run that proves them.

## What is chosen next

Item 7, the wet return's tone tilt, is done as 7.1: `HostCheck` reads `wet tilt: 1 kHz -2.81
dB, 8 kHz 4.22 dB, dry 0.000/0.000 dB`. `docs/Feature-Plan-0.4.md` ranked item 14 as 8.1, item
5 as 8.2 and item 15 as 8.3, and all three are done. `docs/Feature-Plan-0.5.md` ranks the next
three: item 21 as 9.1, which is done, item 3 as 9.2 and item 26 as 9.3, also done. The list
above stays the field it draws from.

The rules for the others stay as they were:

- Item 8 needs a stability report before it is a slice. A pitch shifter in a loop can run away.
- Item 20 needs a definition of "near" that a player can hear and a check can measure.
- Item 26 must be measured against the pages it sits on, because the word count is pinned.
