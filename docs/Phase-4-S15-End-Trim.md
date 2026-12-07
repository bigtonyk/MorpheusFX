# Slice 4.5: an end's own output trim

The pair's two ends can differ in level - a darker end with less feedback, an end mixed
further back - and a morph between them then moves through a level change nobody asked for.
4.5 gives each end a trim: a gain in decibels that says how loud that end returns, so two
ends can be matched and the morph becomes the difference that was wanted.

## 1. Representation

`ParameterId::EndTrim = 51`, appended after the routing mode, so the enum stays the write
order and the table stays the persisted contract. It is a program value: it belongs to the
end, so each end carries its own, the preset document stores it inside that end's block, the
register rows and the scramble carry it like the other eighteen, and a morph interpolates it.
The table makes it `Linear`/`Linear` between -24 and +24 dB with 0 dB - the default - at the
centre, so a host's 0.5 is exactly unity and a patch that never trims renders what it rendered
before the control existed.

Above the table, `MorphFX::endTrimGain(float decibels)` is the one conversion to a linear
gain, and it returns exactly `1.0f` for exactly 0 dB rather than trusting `pow(10, 0)`.

## 2. The engine

The trim is the end's own level, so it is applied to the wet return - both delay paths, the
tap and the room, as they are placed - after the room and after ducking, and before the
dry/wet mix: the dry is never trimmed, and at Mix 1 the return is exactly the end at its trim.
The gain is smoothed from the parameter like every other program value, so a morph glides.

Zero decibels skips the multiply entirely - the branch is the bit-identity, not an arithmetic
hope - so `RenderCheck`'s pinned Stereo render must stay that exact hash with the new
parameter at its default. A patch that trims costs two multiplies per frame, nothing more.

The trim is not a per-path control and does not touch the routing: it scales what the end
returns, whichever channel the mode placed it on.

## 3. Editor

The Classic grid is full: seventeen ids spend six rows, the routing mode takes a seventh row
of two cells, and that row's third cell is the one left over. The end's trim goes there, as a
dial, because a level is a fraction rather than a choice - so the page gains a control without
gaining a row, and the window keeps its height.

The Modern page draws `kModernParameters`, and a trim is program data, so there is no control
there; the pair is reached through the two panels, as their other values are.

## 4. Schema

`kVersion = 15`, with `kEndTrimVersion = 15` beside the routing mode's gate and the program id
list's own version. A version-14 document carried no trim; 0 dB is the level its build
returned at, so that is what it translates to. From 15 the value is required, and a document
that names the version without it is refused by name.

## 5. Proof

`HostCheck` owns the claim the plan states - two ends render at one level. The patch has one
end at Mix 1 and the other at Mix 0.25. Each end is rendered alone (position 0 and position 1)
and its tail measured, which puts the two 6.398 dB apart - the quarter mix is a level law, not
a raw quarter, so the gap is smaller than 12 dB. The quieter end's trim is then set to the
distance the two renders measured, not to the formula, and both ends are rendered again. The
check requires the untrimmed gap to be more than 3 dB and the trimmed residual to be under
0.05 dB; it reads 6.398 dB and 0.000 dB. A trim that is ignored leaves the whole gap, and one
applied to the dry as well misses in the same place.

Mutation proofs for this slice, as run: the trim ignored (`endTrimGain` always 1.0f) leaves
6.398 dB and `HostCheck` reports a mismatch; the dial laid out at 0 x 0 fails `ProgramCheck`'s
layout check; gating the trim as version 1 fails the schema's static assert at compile time
(the gate and the newest id are pinned to one version); and dropping the older document's fill
makes `PresetCheck`'s "a version-14 document reads each end as untrimmed" fail.
