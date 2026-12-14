# Item 6: Per-End Diffusion - Design Pass

Item 6 is the oldest item the plan leaves out, and it waits on this pass rather than on code.
The item is one line: "Small randomised all-pass taps before the line; a short delay sounds
wide." This pass settles what those words mean, where the taps sit, what they cost, and what
each slice measures before anything is written.

## What the sound is

Each end gets its own chain of four all-pass stages, and the chain sits on the way in, between
the shifter and that end's line. The chain has one copy per channel, and the two copies have
different tap lengths, so a signal that arrives the same on both channels leaves the chain
differently on each. That difference is the width: the wet's two channels no longer agree, and
a short echo fills the image instead of sitting at its centre.

The stages are Schroeder all-passes, each one stage of a single delay and a coefficient:

    v = x + g * d        // what the line is fed
    y = d - g * v        // that stage's output
    push v

`d` is the line's output, so a stage passes every frequency at the same level and moves only
its phase. Four stages in series smear the onset over their combined length. `g` sits below 1,
so a stage is stable, and four stages cannot add gain the input did not have.

The lengths are fixed numbers, not draws at run time: a patch must sound the same twice, and a
check must be able to name the smear it measures. The numbers come from a seeded table in the
source, which is what "randomised" means here - incommensurate lengths, chosen once.

| End | Channel | Four tap lengths (ms) | Sum (ms) |
| --- | --- | --- | --- |
| A | left | 3.7, 9.1, 15.3, 21.7 | 49.8 |
| A | right | 5.3, 11.9, 18.1, 24.7 | 60.0 |
| B | left | 4.1, 10.3, 16.7, 23.3 | 54.4 |
| B | right | 6.1, 12.7, 19.3, 26.9 | 65.0 |

The two channels differ, so one end alone is wide. The two ends differ too, so a pair that runs
two graphs widens by two textures. A single engine plays the morph between the ends, so it
holds one table - the A end's - and the ends differ by depth there. Two sets in one engine
would mean both chains running and their outputs blended, and the sum of two all-pass outputs
combs.

Each stage's coefficient is the same number: `g = 0.7 * amount`. The amount is the control, 0
to 1, and 0 is a bypass - a stage with no coefficient passes its input, so the render is byte
for byte the render this build makes now. That default is the reason the item can land at all:
every golden, every pinned render and every factory slot keeps its sound.

Memory is small and it is paid at prepare time. One chain holds 21,081 frames at 192 kHz
stereo for the A end and 22,925 for B, so the ends hold 84,324 and 91,700 bytes and a pair of
graphs 176,024 - about 172 KB. That figure is the chains' alone. It does not join
`moduleBytesFor`, because that table describes a module set a player can turn off, and the
chains cannot be turned off: they are part of the delay path, and amount 0 bypasses them
without freeing their lines. The engine already reports a buffer this way, for the reverb's
four lines and the shifter's line, and the chains take the same shape:
`getDiffusionBufferBytes()`, which reads 84,324 for A and 91,700 for B at 192 kHz stereo. The
module table's figure and its pin stay where they are. The delay path's allocation is unchanged
at every other rate.

## Where the taps sit, and why

The chain is outside the loop: the end's line is written with the diffused input, and the loop
then circulates that audio. Three places were possible, and two are refused.

- **Outside the loop, on the way in** - this pass. A patch's first repeat carries the smear,
  and every repeat after it carries the same smear, because the loop recycles what it was
  given. The loop's gain is untouched, so `limitCrossGain` still describes the graph it was
  derived for.
- **Inside the loop** is refused. The chain would diffuse on every pass, so the tail would keep
  spreading, the loop's measured gain would no longer be the loop's real gain, and a patch near
  the feedback limit could grow. A delay becomes a room, rather than a wide delay.
- **On the return, after the loop** is refused. Only what leaves would smear, so the repeats
  would still be narrow; the item's claim is about the delay's sound, not its finish.

A frozen end (4.1) keeps its loop, and its diffuser keeps receiving input, as the tap's line
does: when the freeze lifts, the chain holds recent audio rather than silence. A muted end
(4.6) is muted on its return, so its chain is unaffected. A ping-pong end (4.4) swaps the
channel its frame lands on after the read, so the chain sees the input as it arrives.

## The controls

One id is appended after `TapDivision`, which is the last program value:

| Id | Value | Name | Range | Default |
| --- | --- | --- | --- | --- |
| `Diffusion` | 60 | Diffusion | 0 to 1 | 0 |

It is one value per end, like the trim and the routing mode, so the adapter gives each end its
own copy - the host sees `a60` and `b60` - a morph interpolates it, a register slot carries it
and a preset stores it. The dial shows the fraction the other levels show, `0.62`, so no new
unit enters the guide.

The panel has no row to spare - the panels end 6 px above the page's edge and the Modern page
2 px - so the dial takes a cell that is already there. Each end's routing row holds the mode
list in two cells of 97 px and the trim in the third. The list needs one cell: "Ping-pong" is
the longest of its three names, and the chooser's own measurement says whether it fits 89.
The row therefore reads, per end, mode list, trim, diffusion. The Classic surface gains two
controls and no height, and the Modern page, the page whose bottom row is 2 px above the
strip, is not touched.

`ProgramCheck` already measures every chooser against the longest name it holds, so the
narrowed list has a gate rather than a hope, and the dial's cell is the width every other panel
cell has. The keyboard's daylight pin does not move: the panels' rows do not change.

## Storage

- **Register slot** - one more cell per slot, because the slot is `kProgramParameterCount + 1`
  values. Every shipped slot reads 0, because the dump has no cell for it - the neutral value,
  as the trim and the division ship.
- **Bank file** - no version change. A bank writes one `p<id>` key per stored program value, so
  a new build writes `p60` and `p61` and a file without them keeps the shipped 0. The "a value
  key missing" rule already covers it.
- **Preset** - version 19, `parameters.a.a60` and `parameters.a.a61` inside each end, in
  engine units. A document older than 19 loads both ends at 0. A one-end document carries only
  its own end's keys. `PresetCheck` round trips one amount, translates a version-18 document to
  0, and refuses a version-19 document that omits the key.
- **Morph** - the amount is a fraction, so a move between 0 and 1 passes through the middle.
  The tap lengths never move: a morph changes how deep the smear is, not when it arrives.

## What the slice would be

The item splits into two slices. The first is the plumbing a control needs, and its checks do
not need the DSP. The second is the sound, and its measurement is the width.

### Slice 6a - the control

| Item | What lands |
| --- | --- |
| Id and host parameters | `Diffusion` at 60, `kProgramParameters` 20 to 21, the host's list 95 to 97 (`a60`, `b60`), the program-version table 19 |
| Preset | schema 19, two keys per end, a one-end document, the older-document default |
| Register slot | one more cell, shipped 0, written to a bank as `p60`/`p61` |
| Panel | the dial in each end's routing row, the mode list narrowed to one cell |
| Panels' asserts | the chooser-layout static assert now closes with the two new ids |

Measured by this slice, and failing before it:

- `ProgramCheck`: `program row: no control with id "a60"` - the dial is absent. After: `the
  diffusion dial is on A's routing row, 97 px wide`, and the host value follows the dial.
- `ProgramCheck`: the routing list's own fit line, read against a 89 px box - the gate for the
  narrowed list.
- `ProgramCheck`: the preset round trip reads `diffusion: saved 0.62, reopened 0.62`.
- `RenderCheck`: the golden re-renders byte for byte, because the default is 0. This line is
  the guard that the plumbing changed no sound.
- `RegisterCheck`: `RESULT registers=ok audio=ok bank=ok` - a stored slot keeps its amount, and
  a bank file written before the keys existed reads 0.
- `HostCheck`: `95` becomes `97`, and both names are reachable as `A: Diffusion` and
  `B: Diffusion`.
- `ProgramCheck`: the contrast count rises by the two labels and their two values only (473 to
  477), because the dial adds no height.

### Slice 6b - the diffuser

| Item | What lands |
| --- | --- |
| Engine | a `Diffuser` class, four stages a channel, prepared off the audio thread, owned once by the engine |
| Path | the chain between the shifter's wet input and the end's write, bypassed at 0 |
| Memory | `getDiffusionBufferBytes()`: 84,324 bytes for A and 91,700 for B at 192 kHz stereo, 176,024 for a pair; `moduleBytesFor` unchanged |
| Tests | `src/Tests/DelayTests/DiffusionTest.cpp`, `ParamCheck`'s width line |

Measured by this slice, and failing before it:

- `ParamCheck`: one burst, rendered twice at amount 0 and 0.7; the wet's two channels are
  compared over the repeat's window. Before: `diffusion: amount 0 reads 1.000 apart, amount 0.7
  reads 1.000 apart` and `[FAIL] a diffused end separates its two channels`, exit 1. After:
  0.467 against a bar of 0.90, and the figure is printed so a change in the chain shows in it.
- `DiffusionTest`: the render stays finite and bounded. A 10 s burst at amount 1 and feedback
  0.9: every sample finite, and the peak under a stated ceiling. Before the stages exist the
  amount changes nothing, so the line reads the same finite render - that one is a guard, not
  evidence.
- `DiffusionTest`: the first repeat still lands where it did. The echo begins at its delay at
  every amount, because a stage's own term arrives with its input, so the chain smears the
  onset without moving the loop's time.
- `DiffusionTest`: amount 0 is the golden's render, sample for sample. A chain that runs even at
  0 fails here, and so does one whose bypass costs a sample of delay.
- `DiffusionTest`: the chain's bytes read at the prepared rate and match the prediction, so the
  figure is pinned where the module table is not.
- `DiffusionTest`: the two ends' tables differ, and a graph prepared for B holds B's bytes.
  Before the end reached the graph, both ends read the same figure.
- `ProgramCheck`: a real two-set pair through the processor, A's set full and B's the two
  delays. Before the adapter's mapping, both graphs read 21,084 bytes and the check fails;
  after, A reads 21,084 and B 22,924.

The slice's own readings: `diffusion: amount 0 reads 1.000 apart, amount 0.7 reads 0.467 apart`
in `ParamCheck`, and `0.339` in the core test, whose burst is shorter. The core test also reads
`the echo begins at 4410 (expected 4410)`, `max |out| = 1.30908` at the ceiling, `0
allocations` and `84324 bytes at 192 kHz stereo`.

## What the docs gain

- `docs/Feature-Plan-0.5.md`: item 6 leaves "Not in this plan" once 6b lands, the preface
  names a 19-version preset, and each slice gets its progress paragraph with the numbers it
  reads.
- `docs/Feature-Brainstorm.md`: item 6 becomes `6a and 6b done`, and its note on the algebra
  points here.
- `docs/Preset-Schema.md`: version 19 and the two keys.
- `docs/User-Guide.md`: one paragraph - what the dial does, where it sits, and that 0 is off.
  The word budget is re-pinned after the paragraph is written.
- `docs/ParameterIds.txt` and the host's list: 97 ids.

## Refused, and why

- **A ninth module.** The chains are a few hundred KB and every end needs one, so a module
  switch would add a row to the chooser and save nothing a player would hear.
- **One amount for the pair.** The item is per end, and one amount would make the two ends
  smear alike, which is the opposite of what a morph between them can say.
- **A draw at run time.** A patch must sound the same twice, and a check must be able to name
  the smear. The lengths are a fixed table.
- **Diffusion inside the loop.** See above: it turns a delay into a room and blurs the loop's
  gain.

## Decided at build time

- The width the first render reads. This pass states the bar, 0.90, and the check keeps the
  bar rather than a pin: it prints 0.467, so a change in the chain shows in the figure while a
  small numerical shift does not fail the build.
- The exact peak ceiling for the finite render, chosen against the burst's own level.
- Whether the narrowed routing list fits. The check answers it. If "Ping-pong" does not fit
  one cell, the dial takes the tap-division row's spare cell, which is 40 px tall and holds a
  slider rather than a dial, and this pass comes back before code.
