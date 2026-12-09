# Feature brainstorm: candidate slices after 0.2.1

Written 2026-12-09. This file holds every idea raised in the 0.2.1 review, so none of them is
lost. It is not a plan and nothing here ships by being written: a slice is done when a
measurement in `adapter/Tests/` fails without it, and the guide describes it the way the window
and the host show it. The ordered plan stays in `docs/Feature-Plan-0.3.md`; this file is the
wider list it draws from.

Each row says what the player gets, what proves it, what it costs, and whether it is already
planned. `planned` names the slice in `docs/Feature-Plan-0.3.md`. `new` means this file is the
only place it is written down. An effort of S is roughly a day, M a week, L more.

## Sound

| # | Change | What it does | Proven by | Size | Status |
| --- | --- | --- | --- | --- | --- |
| 1 | Morph any two presets | Two `.mfxp` files become the A and B ends; today only a program row can be the pair | PresetCheck: two files become the pair and the blend renders their middle | M | planned 3.3 |
| 2 | LFO rates as divisions | A tempo change moves the modulation, as it already moves the echoes | HostCheck: the same move at two tempos keeps its musical length | S | planned 4.3 |
| 3 | Hand-picked tap divisions | A player picks a division per end and the patch keeps it | ProgramCheck: a chosen division survives save and reload | S | new |
| 4 | Position as a matrix destination | An LFO or an envelope moves the morph itself | HostCheck: a source moves Position and the ends cross | M | planned 6.3 |
| 5 | Random source in the matrix | Expose the constrained randomiser S8 wrote as a per-cell source | DelayTest: a drawn source stays inside its range; HostCheck: the render moves | S | new |
| 6 | Per-end diffusion | Small randomised all-pass taps before the line; a short delay sounds wide | HostCheck: the tails decorrelate; DelayTest: the render stays finite | M | new |
| 7 | Tone tilt on the wet return | One control from dark to bright, after the loop | ParamCheck: the tilt changes the wet and leaves the dry | S | new |
| 8 | Pitch shift in the feedback loop | Plus or minus twelve semitones, stepped; a delay becomes a shimmer | HostCheck: a repeat lands an octave up; DelayTest: the loop stays stable | L | new |
| 9 | Freeze with a crossfade | The hold fades in and out, so the latch does not click | HostCheck: the transition has no step; the held level matches | S | new |
| 10 | A sidechain key for the duck | The duck follows a second bus, as a host's key does | HostCheck: a key signal lowers the wet and never reaches the output | M | planned 6.1 |

Notes on the larger items. Item 8 needs a new engine stage, so it moves every golden. It is the
largest sound change on this list. Item 10 adds a second bus, which is a host-surface change
after MIDI. Item 9 is small because the freeze path and its check already exist.

## Play

| # | Change | What it does | Proven by | Size | Status |
| --- | --- | --- | --- | --- | --- |
| 11 | MIDI CC learn | A controller moves any parameter it was taught | HostCheck: a CC moves the parameter through the host's MIDI input | L | planned 4.1 |
| 12 | Program change selects a row | A live set changes sounds from the keyboard | HostCheck: a program change arrives at the row it names | S | planned 4.2 |
| 13 | Record a morph gesture | A hand sweep of Position plays back at its recorded tempo | HostCheck: a recorded sweep sounds when it was recorded | M | planned 4.4 |
| 14 | Morph from a note | A key press starts the glide, so the move lands on the beat | HostCheck: a note starts the move and the echo follows the Duration | M | new |
| 15 | Momentary freeze and mute | A press holds while held, as a footswitch does | ProgramCheck: press, hold and release each do what the switch says | S | new |
| 16 | Snapshots A, B, C and D | Four stored pairs, not one | ProgramCheck: each of the four returns the sound it stored | S | planned 3.4 |
| 17 | An undo list you can see | The sixteen steps exist; the window names them | ProgramCheck: the history names each step and restores any of them | S | planned 5.4 |

Item 11 changes `NEEDS_MIDI_INPUT`, which a host reads at scan time. It is a surface change,
not a dialog. The learned map belongs to the state, or a project sounds different on another
machine. Item 14 depends on the glide path 3.2 of the 0.2.0 work left in place.

## Library

| # | Change | What it does | Proven by | Size | Status |
| --- | --- | --- | --- | --- | --- |
| 18 | Programs a player can own | A row gets a name the player chooses | ProgramCheck: a renamed row survives save and reopen | M | planned 3.1 |
| 19 | Tag, search and favourite | The browser finds a file the arrows would not show first | PresetCheck: a tag filters and a search finds | M | planned 3.2 |
| 20 | Draw near this patch | `scramble(seed)` exists; a near draw uses the blend machinery | ProgramCheck: a near draw stays inside a stated distance | S | new |
| 21 | Bank buttons | The `.mfxb` file exists and no button opens it | RegisterCheck: a saved bank reads back from the window's path | S | new |

Item 18 must land before 19 and 20, because all three write to the same folder and the same
document. Item 20 has one open question: what distance means. The 0.3 plan should state it in
the player's terms before the slice starts.

## Surface

| # | Change | What it does | Proven by | Size | Status |
| --- | --- | --- | --- | --- | --- |
| 22 | Scale the editor | 100, 125 and 150 percent, all inside 768 px | ProgramCheck: every cell moves together and still fits | M | planned 5.2 |
| 23 | The tail, drawn | The window shows how long the repeats last, not only how loud | ProgramCheck: the drawn length follows the delay and the feedback | S | planned 5.3 |
| 24 | Master output trim | The pair as a whole can be levelled | HostCheck: the pair's level moves and both ends keep their balance | S | planned 6.2 |
| 25 | A contrast floor and a focus ring | The second half of accessibility, after the keys | ProgramCheck: each control meets the floor and draws a ring | S | new |
| 26 | A "what changed" line | Two lines after a program load: the new tap times, the new mix | ProgramCheck: the line names the two values that moved | S | new |

Item 25 follows item 26 of the keyboard work, which is done. Item 26 is an aid, not a feature:
it must never take height from a page that a check measures.

## Delivery

| # | Change | What it does | Proven by | Size | Status |
| --- | --- | --- | --- | --- | --- |
| 27 | An AU on macOS | Many Mac hosts open AU before VST3 | a load through the AU wrapper restores the same state | M | planned 1.2 |
| 28 | An installer | A fresh machine installs and a host finds the plugin | a fresh install finds the plugin with no hand copy | M | planned 1.4 |

Both wait on the signing path. `docs/Mac-Signing.md` holds the six secrets and the run that
proves them; no signed build exists yet.

## If three are chosen

1. **Morph any two presets** (1). It is the product's promise, and the copy and import paths
   already exist. It unlocks the library work behind it.
2. **Program change selects a row** (12). It is small, and it makes the instrument playable in
   a set.
3. **LFO rates as divisions** (2). It is small, and it uses the tempo path the echoes already
   prove at 44.1, 48 and 96 kHz.

The order is by what a player notices first, then by what the tree can measure cheaply.

## What is still open

- Item 8 needs a stability report before it is a slice. A pitch shifter in a loop can run away.
- Item 10 and item 11 change what a host reads at scan time. Each needs a pluginval run before
  it merges, not after.
- Item 20 needs a definition of "near" that a player can hear and a check can measure.
- Items 22 and 25 compete for the same pixels. Do 22 first, then measure 25 against the scaled
  window, not the 100 percent one.
