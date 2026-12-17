# Feature plan 0.13: reverse echo per end (item 30)

Written 2026-12-17, after `docs/Feature-Plan-0.12.md` closed. `docs/Feature-Brainstorm.md`
row 30 is the one item this plan takes; row 35 stays `new`, and row 38 stays `deferred`.
Row 30 lets either echo end play its repeats backward and lets a morph blend the forward and
reverse tails. It is an L row, so this plan splits it into two slices: 17.1 lands the controls,
panel and stored values with no sound change, and 17.2 builds the reverse reader.

This plan keeps the 8 MiB engine ceiling. A full 2000 ms reverse block would need two delay
times of history in each main line, which doubles both 2 s lines and adds 6,144,000 bytes at
192 kHz stereo. The cheaper trade uses the existing 2 s lines and caps the reverse block at
1000 ms: the line holds the block being read and the block being written at the same time.
Forward echoes keep their full 2000 ms range; reverse applies on delays up to 1000 ms.

## Where the plugin is

The plugin holds 118 host parameters from 80 core ids, 32 register slots, 18 factory programs,
a 23-version preset document and a `.mfxb` bank file, with both a VST3 and a standalone. The
Sequencer page holds the pattern sequencer, the drift dials, **Echo Swing**, **Tape Stop**,
the **Echo Gate** block and the **Reverse Echo** block. The render pin is
`cf6591b260cd19ed`.

## The idea, stated as a sound

Each echo path gets one **Reverse** amount from 0 to 1. At 0 the path is the forward echo it
has always been. At 1 each repeat plays backward: the block the loop has just recorded is read
out in reverse order. Between 0 and 1 the path crossfades its forward read into its backward
read.

**Reverse A** belongs to the A path and **Reverse B** to the B path. They are pair controls,
one value each, like the freeze and mute switches. A morph does not move either amount: it
moves Position, which already blends the A and B returns, so a pair with A forward and B
reverse blends the forward tail into the reverse tail as Position moves. The reverse amount
can also be automated or left partway for a mix of both tails on one end.

Reverse works on a delay from 0 to 1000 ms. The block length is the delay at each block
boundary, capped at 1000 ms, so the reverse repeat keeps the time the delay control names
within that range. Above 1000 ms the path stays forward and the effective reverse amount
ramps to 0 over 20 ms. Reverse adds no gain of its own; the feedback matrix keeps its existing
bound, so the render stays finite.

## Parameters

Two core ids are appended after `EchoGateStep8` (77), so every earlier id keeps its number:

| Id | Value | Name | Range | Default | Smoothing | Interpolation | Host id |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `ReverseA` | 78 | Reverse A | 0 to 1 | 0 | 20 ms | None | `78` |
| `ReverseB` | 79 | Reverse B | 0 to 1 | 0 | 20 ms | None | `79` |

- `ParameterId::Count` moves from 78 to 80, the core parameter count moves to 80, and the
  controller-owned list moves from 42 to 44 ids. The randomiser skips the two ids through
  `InterpolationPolicy::None`.
- They are added once, not as `a<id>`/`b<id>` copies: one value belongs to each physical echo
  path, not to each morph endpoint. The host parameter list grows from 116 to 118 entries, and
  `ParameterIds.txt` grows to 118 entries with `Reverse A` and `Reverse B`.
- Both read 0.00 by default. A host project saves them with the rest of the parameter state.

## The panel

A **Reverse Echo** block sits under the **Echo Gate** block on the Sequencer page, in the spare
height the page still has. It holds a heading, a short hint and two dials, **Reverse A** and
**Reverse B**, each bound to its host parameter. The heading says what the block does, and the
hint says that 0 is forward, 1 is backward, reverse works up to a 1000 ms delay and a morph
blends the two ends.

The 620x768 window does not grow. The Sequencer page tab walk moves from 31 to 33 controls,
and the contrast run records the new drawn-word count and keeps every word above the floor.
The keyboard's daylight and the other pages' layouts do not move.

## How the reverse works

The forward read keeps the existing delay line law: write every frame in time order and read
behind the write head at the smoothed delay. The reverse read uses the same recorded history:

- The main line stays at 2000 ms; `kMaxDelayMs` stays 2000 ms and the delay control keeps its
  0 to 2000 ms range. No engine buffer grows in size.
- At a block boundary the engine takes the path's current smoothed delay in frames, clamped to
  at least 2 samples and at most 1000 ms (`kMaxReverseBlockMs`), as the next block length `N`.
- During the block, at frame `k = 0 .. N-1`, the backward reader takes the sample `2k + 1`
  frames behind the current write head, before that frame is written. The first sample is the
  newest frame of the previous block, and the last is its oldest, so the block plays backward
  at unit speed. The offset grows to at most `2N - 1`, which is under 2000 ms while the writer
  advances only `N` frames; the two ranges do not cross inside the existing line.
- The block reads integer frame offsets at unit speed, so it needs no pitch interpolation and
  adds no gain. When the delay changes, the next block takes the new length; the current block
  finishes at the length it started with.
- Each path's output is `(1 - r) * forward + r * backward`, with `r` the smoothed reverse
  amount, and `r` is 0 while the path's delay is above 1000 ms. At `r = 0` the backward reader
  does not run and the arithmetic is the forward read alone, so a patch with reverse off stays
  bit-identical.
- The block's first and last few milliseconds use a short raised-cosine edge ramp, clamped to a
  quarter of a short block, so the jump from one block to the next does not click. The middle
  of the block is the unmodified backward read.
- The backward read does not follow the delay LFO, the loop-colour wobble or Echo Swing: those
  move the forward read only, and their state still advances so a return to forward is
  continuous. Loop pitch, loop colour drive, feedback damping, diffusion, cross feedback and
  ping-pong still process the loop frame, so the reversed repeats carry the patch's other
  colour and routing.
- Freeze wins over reverse: a frozen path holds its current output and does not advance its
  backward block; releasing it starts a fresh block from recent history. Tap, reverb, wet tilt,
  tape stop, echo gate and the dry/wet mix stay where they are.

## Storage and downstream facts

- **Preset** - schema version 23 adds a root `reverse` object. A pair document writes both
  sides; a one-end document writes only that end's side and an import leaves the other end's
  reverse alone.

```json
"reverse": {
  "a": 0,
  "b": 0
}
```

- Version-22 and older documents load with both sides at 0, the forward sound they described.
  A version-23 pair document without `reverse`, or missing either side, is refused by name, and
  a value outside 0 to 1 is refused. A version-23 one-end document without its own side is
  refused by name.
- **Bank, register slots and programs** - unchanged. Reverse is a pair control, not a program
  value, so no register cell or bank key is added.
- **Modules and matrix** - unchanged. Reverse is not a module and uses no matrix cell.
- **Host state** - two more parameters, 116 to 118, in the same order with the new entries at
  the end.
- **Engine memory** - unchanged. The two main path lines stay at 2000 ms, the full engine at
  192 kHz stereo stays 8,337,760 bytes, the engine ceiling stays 8 MiB and the transition
  ceiling stays 16 MiB. `ResourceTest` keeps its recorded line figures, totals, ceilings and
  format results.
- **Render pin** - unchanged at `cf6591b260cd19ed`; both slices default to reverse 0, and the
  forward read path keeps its arithmetic.

## Slices

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 17.1 | Reverse echo controls and storage: Reverse A and Reverse B host parameters, core ids 78 and 79, Sequencer page block, preset schema version 23 | HostCheck: parameter list and names; ProgramCheck: the block, writes and project reopen; ParamCheck: ids and metadata; PresetCheck: version 23 round trip and older defaults; RenderCheck: golden unchanged | M |
| 17.2 | Reverse playback in the existing 2 s lines: capped 1000 ms backward block reader and forward/reverse crossfade, with no new memory | DelayTest: a repeat plays backward, the blend moves between forward and reverse, longer delays stay forward, and the stress render stays finite; HostCheck: a hosted repeat is backward, a morph blend moves between forward and reverse tails, and the 1000 ms limit holds; RenderCheck: golden unchanged | L |

### 17.1 checks

Measured by this slice, and failing before it:

- `DelayTest`: the parameter table moves to 80 ids with `ReverseA` and `ReverseB` appended;
  both report range 0 to 1, default 0, 20 ms smoothing and `InterpolationPolicy::None`; the
  controller-owned list has 44 ids. No engine buffer, budget or sound changes in this slice,
  so the 192 kHz stereo figure stays 8,337,760 bytes and the render stays finite.
- `HostCheck`: `parameters: 118 (expected 118)`, both entries exist by id and name as
  **Reverse A** and **Reverse B** with default `0.00`, and a host write reads back.
- `ParamCheck`: both host parameters exist with range 0 to 1 and default 0, and the golden id
  list has 118 entries.
- `ProgramCheck`: the Reverse Echo heading, hint and both dials sit inside the Sequencer page
  below the Echo Gate block, clear of its steps and inside the contrast floor. Each dial writes
  its host parameter, a project save and reopen restores both values and redraws the dials, the
  Sequencer tab walk reads 33 of 33 controls, and the contrast run reports the new word count.
  The key line keeps its daylight and the window stays 620x768.
- `PresetCheck`: a pair writes the `reverse` object and round-trips both amounts; a version-22
  document loads both as 0; a version-23 pair without the object, missing `a` or `b`, or with a
  value outside 0 to 1 is refused by name; a one-end document carries only its own side, an
  import writes that side and leaves the other end's reverse alone, and a version-23 one-end
  document without its own side is refused by name.
- `RenderCheck`: the reference stays bit-identical at `cf6591b260cd19ed`. `RegisterCheck`,
  `StandaloneCheck` and `VersionCheck` keep their results.

### 17.2 checks

Measured by the engine slice, and failing before it:

- `DelayTest`: an impulse enters a path with reverse 1 at a set delay of 500 ms or less; the
  wet repeat's sample order is the reverse of the forward repeat's, and the blend at 0.5 sits
  between them. A pair with 0 and 1 reads forward and backward peaks as expected. At a delay
  above 1000 ms the reverse path matches the forward path, and a render at maximum delay, full
  feedback, reverse 1 and both ends stays finite. Memory stays at 3,072,032 bytes per path
  line, 8,337,760 bytes for the 192 kHz stereo full engine, and 8 MiB and 16 MiB ceilings.
- `HostCheck`: the hosted binary renders a two-tone burst through a forward path and a
  reverse path below the 1000 ms limit; the forward repeat has the burst's first tone first,
  the reverse repeat has its last tone first, and sweeping Position with one end forward and
  the other reverse moves the balance between the two. At a delay above 1000 ms the reverse
  end stays forward. The hosted parameter count stays 118.
- `ResourceTest`: unchanged. The path line, engine total, ceilings and format fits and
  refusals keep their current figures because no line is reallocated.
- `RenderCheck`: the reference stays bit-identical at `cf6591b260cd19ed` because reverse 0
  skips the backward reader. `PresetCheck`, `ProgramCheck`, `ParamCheck`, `RegisterCheck`,
  `StandaloneCheck` and `VersionCheck` keep their results.

## Progress

### 17.1

Done. Core ids 78 and 79 (`ReverseA`, `ReverseB`) are appended with 0 to 1 range, 0 default,
20 ms smoothing and `InterpolationPolicy::None`; the core has 80 ids and 44 controller-owned
ids. The host lists 118 parameters, `ParameterIds.txt` has 118 entries, and both host entries
report **Reverse A** and **Reverse B** with default `0.00` and host write readback. The
**Reverse Echo** block sits below the **Echo Gate** steps on the Sequencer page with its
heading, hint and two dials, writes both host parameters, and survives a project save and
reopen. The Sequencer walk reads 33 of 33 controls, contrast reads 520 words with a lowest
ratio of 5.92:1, the key line keeps 4 px daylight and the window stays 620x768. Schema version
23 writes a root `reverse` object, a pair carries both sides, a one-end document carries only
its own side, version-22 documents load both as 0, and missing or out-of-range sides are
refused by name. `RenderCheck` stays bit-identical at `cf6591b260cd19ed`; the 192 kHz stereo
engine stays 8,337,760 bytes. 17.2 followed, and row 30 is done.

### 17.2

Done. `CoreEngine` uses the existing 2 s path lines for a capped 1000 ms reverse block:
per path, a block length of the current smoothed delay in frames (clamped to 2 samples and
1000 ms), a raw frame read `2k + 1` frames behind the write head before each write, a
raised-cosine edge ramp over 2 ms clamped to a quarter of a short block, and the
`(1 - r) * forward + r * backward` crossfade with a 20 ms gate that fades `r` to 0 above
1000 ms. At `r = 0` the backward reader is skipped, so the forward render is unchanged.
Freeze wins over reverse and releases on a fresh block.

- `DelayTest`: a 50 ms repeat at reverse 1 reads the previous block in reverse order and the
  0.5 blend sits between forward and reverse; a 40 ms pair with reverse A 0 and B 1 puts the
  forward peak at 1763 and the backward peak at 87 of 1764; at 1200 ms reverse matches
  forward with maximum difference 0; stress renders at 2000 ms and 1000 ms with maximum
  feedback, reverse 1 and both ends stay finite (peaks 0.226 and 0.393). Memory stays
  3,072,032 bytes per path line and 8,337,760 bytes for the 192 kHz stereo full engine, with
  the 8 MiB and 16 MiB ceilings unchanged.
- `HostCheck`: the hosted binary renders a 500 Hz then 2000 Hz burst at 300 ms; the forward
  repeat reads the first tone first, the reverse repeat reads the last tone first, and
  sweeping Position from 0 to 0.5 to 1 moves the balance (blend forward 43.20 / reverse
  42.53 of 172.91 / 169.89). At 1200 ms the reverse end stays forward and matches the
  reverse-off render; the hosted parameter count stays 118.
- `RenderCheck`: the reference stays bit-identical at `cf6591b260cd19ed`. `ResourceTest`
  keeps its recorded line, engine, ceiling and format figures. `PresetCheck`,
  `ProgramCheck`, `ParamCheck`, `RegisterCheck`, `StandaloneCheck` and `VersionCheck` keep
  their results.

## Doc updates

- `docs/Feature-Brainstorm.md`: when both slices land, row 30 becomes `done 17.1 and 17.2`,
  with row 35 still `new` and row 38 `deferred`; update the 2026-12-17 note and the closing
  paragraph.
- `docs/User-Guide.md`: describe the **Reverse Echo** block and its two dials, explain the
  forward/reverse blend, the morph between ends and the 1000 ms reverse limit, and add both
  controls to the parameter list. State that a preset carries them.
- `docs/Preset-Schema.md`: version 23, the `reverse` fields, validation, one-end handling,
  version translation and verification.
- `docs/Feature-Plan.md`: current-tree counts (118 host parameters, 80 core parameters, preset
  version 23), the reverse echo entry and its 1000 ms reverse limit. The 2 s path lines, the
  8 MiB ceiling and the render pin do not change.
- `docs/Feature-Plan-0.12.md`: note that row 30 is done as 17.1 and 17.2.
- `docs/Feature-Plan-0.13.md`: add the progress sections for 17.1 and 17.2 as they land.

## Risks and refusals

- **The reverse limit is the cost of the feature.** Reverse works on delays up to 1000 ms.
  A longer delay keeps the forward path and ramps the effective reverse amount to 0. Full
  2000 ms reverse with a continuous blend would need 4 s lines per path and a 16 MiB ceiling;
  this plan does not take that memory cost.
- **No click at the block reset.** The short edge ramp on each reverse block removes the step
  at the block boundary; the reverse amount's 20 ms smoothing removes the step when the
  control moves and when the delay crosses 1000 ms. A frozen path re-enters on a fresh block
  rather than resuming stale samples.
- **No extra gain.** The backward read is unit gain and the forward/reverse mix is convex, so
  the loop's existing gain bound still holds. The stress render must prove it stays finite.
- **Forward stays exact.** Reverse 0 skips the backward reader, and the forward read uses the
  same arithmetic as before. The render pin must stay `cf6591b260cd19ed`.
- **Reverse is per path, not per morph endpoint.** A morph does not write Reverse A or B; it
  blends the two returns. This is what lets one end stay forward while the other is reversed,
  and Position move between their tails.
- **Reverse does not add modulation.** LFO delay depth, loop wobble and Echo Swing move the
  forward tail; the backward read runs at unit speed from the block's delay. A patch that needs
  those movements on a reverse tail is out of this plan.

## Not in this plan

Row 35 of `docs/Feature-Brainstorm.md` stays `new` and unbuilt. Row 38 (CLAP build) stays
deferred, and signing and the DAW render follow-up keep their existing status. The next code
slice is 17.1; 17.2 starts only after 17.1's checks pass.
