# Phase 4 S14 - Routing modes per end

4.4 is one line in the Phase 4 plan - "routing modes per end", proven by "ping-pong exchanges
the channels". This document fixes that contract before any of it is written, because three
parts of the repository have to agree on it: the parameter table, the preset schema and the
engine's per-frame loop.

## 1. What a mode is

A mode describes where an end's repeats leave. Three are enough to cover what the plan asks
for and what the delay's own controls cannot say:

| Mode | The wet leaves |
|---|---|
| Stereo (0) | each channel as it arrived - the engine as shipped |
| PingPong (1) | on the other channel, so one repeat later it answers from the far side |
| Mono (2) | both channels equal, so the end sits in the middle |

A mode is a choice, not a fraction: there is no routing between two designs, and half of a
ping-pong is not a state. It is therefore `InterpolationPolicy::Stepped`, which also makes it
part of a patch - the two ends can route differently and the morph switches whole at 0.5
rather than passing through a mode that does not exist. It is per end, not pair-wide: the
plan says so, and A and B are the two sounds the pair is between.

## 2. Representation

One new `ParameterId`, appended to the enum and pinned in `ParameterIds.txt` in the same
commit: `RoutingMode`. It joins `kProgramParameters` at the end (17 -> 18), because a mode is
program data - it belongs to a patch, a program row, a register slot and an imported end -
and not to the pair's axis. `MorphConfiguration` already carries a value per id, so nothing
else changes in the morph.

The schema moves to 14: each end gains an eighteenth value, and a document older than 14
reads `Stereo` for it. That is not a default of convenience - it is the engine those documents
were written on, so an old project sounds as it did.

## 3. Where the engine applies it

The per-channel loop already reads both paths before writing either, so cross feedback is
causal. Ping-pong changes the channel a path's wet is *returned* on, not the channel it reads
from: what A returns is written to the opposite channel, so one repeat later it sounds on the
other side and the feedback that follows returns to the first. Doing it at the return rather
than at the read keeps the write of one path in the same line the other path reads, which is
what the loop-gain limit was derived for; swapping the read instead would move the content
between lines and leave the limit describing a different graph.

Mono sums the two channels of the return after the paths, not inside them: the loops keep the
stereo content they circulate, and only what leaves is centred, so switching back to Stereo
does not lose what a mono mode had been feeding back.

Nothing downstream moves: the tap, the room, the filter, ducking, the levels and the mix all
apply to what the end returns, whichever channel it returns on. In particular the mode does
not touch the tap or the room - they are separate modules with their own placement, and a
mode that reached into them would be a second routing decision the plan did not ask for.

A frozen path is the one place the mode does not reach, and that is a decision rather than an
oversight: a frozen loop writes back what it is holding, unswapped, because a swap every frame
would exchange the two channels' content each sample and the hold would alternate sides instead
of standing still. The mode decides where a *new* return lands, and a frozen path makes none,
so freezing stops the crossing rather than re-routing the loop: the repeats ping-pong already
placed stay on the channels they reached, and the first repeat written after the freeze lifts
crosses again. A frozen Ping-pong end is therefore not silently a Stereo end - it holds the
loop ping-pong wrote, in place, and `HostCheck` pins both halves: A is frozen after the first
repeat and lifted at 320 ms, the held windows at 200 and 300 ms carry the second repeat's
channel with nothing on the other, and the repeat read at 500 ms, the first one written after
the release, is on the opposite channel. A build that swaps a frozen write anyway moves that
content a delay later, so the 300 ms window swaps sides.

## 4. Editor

The Classic page draws the program ids in a three-wide grid, and a stepped id there is drawn
as a chooser rather than a rotary - `EnvelopeDestination` is the precedent and the shape to
copy, including the way its count comes from the table. Seventeen ids already spend six rows:
fifteen rotaries in the first five, and the sixth holding the two-cell destination chooser and
the amount. So the routing mode takes a seventh row - a two-cell chooser under the envelope
pair, because there is no free cell in the row the pair ends.

The window's height is what has to hold rather than the grid's row count. The panels' area is
746 px at the editor's 620 x 918, and seven rows with their heading and register row come to
720, so the page grows inside the 26 px the six-row layout left spare and the window keeps its
size. `ProgramCheck` measures both routing lists against the editor's bounds, which is the
containment the Modern page's own check is written as: a row added where no height was paid
for leaves the lists off the page.

There is no Modern-page control: that page draws `kModernParameters`, and a mode is program
data. The pair's own routing is reached through the two ends' rows, as their delays are.

## 5. Proof

`HostCheck` is where the plan puts the claim, and the claim is the sound: a burst into the
left channel only, Mix 1, on a patch with one repeat and no modulation. In `Stereo` the first
repeat is louder on the left; in `PingPong` it is louder on the right and the second repeat is
back on the left, which is the exchange the mode names. The check reads the two channels'
energy at the repeat's own delay, so a mode that only reordered the outputs, or that swapped
once and then stayed swapped, fails.

The representation has its own lines: `ParamCheck` reads three normalised values and the
choice each names, and `DelayTest` morphs each pair of the three modes at 21 positions and
requires every value to land on one end - a mode that blended would show there.

The identity a Stereo end claims is measured, not assumed: `RenderCheck` renders the fixed
state and input `docs/Phase-5-Render-Comparison.md` records, and its samples are hashed and
compared with that document's reference render, written on 2026-12-03 at `f618ff2` - the tree
before the mode existed. The current build reproduces the file byte for byte, so the routing
branch costs a Stereo patch not one sample. `reference=` in `RenderCheck`'s `RESULT` line keeps
it that way, and the routine check run builds and runs that check on every push, into the fixed
directory `build/render-check`.

Each line is proved by mutation: returning the wet on the channel it arrived on fails the
exchange, swapping the read instead of the return fails the loop's level, drawing the mode
as a rotary fails the chooser's cell and the containment check, and reading an old document
as `PingPong` fails the version gate.

## 6. Before the first line of code

`DelayLine`'s write and read are per channel; the first thing to read is whether its call
site can name the channel a frame is written to, or whether the swap belongs at the return
where the engine already holds both channels' frames. Section 3 says where it belongs
semantically, so the reading decides only the shape of the call, not the design.

The schema's version bump touches every place that pins the current version - the writer,
the reader's gate, the `static_assert` on the newest id's version and the preset checks - so
it is one edit with several assertions to update, not a table entry. That is the step 4.2's
duck took at 13 and this one repeats at 14.
