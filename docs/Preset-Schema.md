# MorphFX Preset Schema

**Version 23.** Implemented by the plugin adapter (`adapter/Source/PresetSchema.{h,cpp}`); the
HaloLoop side is not implemented yet and is Phase 5 work, so this document is the contract it
will read rather than a second implementation.

Version 2 added the Modern feedback-damping ids (Phase 4 S1); version 3 the tap structure's
four ids (Phase 4 S2); version 4 the modulation matrix's cells (Phase 4 S4); version 5 the
filter type (Phase 4 S5a); version 6 the reverb's four ids (Phase 4 S5b); version 7 the
shifter's two (Phase 4 S6); version 8 the morph curve family (Phase 4 S10); version 9 the module
set per end (Phase 4 S12a); version 10 the morph's beat length (Phase 2.3); version 11 the
one-end document (Feature Plan 3.1); version 12 the morph sequencer (Feature Plan 3.3);
version 13 the pair's duck depth (Feature Plan 4.2); version 14 the per-end routing mode
(Feature Plan 4.4); version 15 each end's output trim (Feature Plan 4.5); version 16 the pair's
wet tilt (Feature Plan 7.1); version 17 the matrix's drawn source (Feature Plan 8.2);
version 18 the per-end tap division (Feature Plan 9.2), version 19 each end's diffusion
(slice 6a), version 20 each end's loop pitch (slice 8a), version 21 each end's loop colour
(slice 11a), version 22 the pair's echo rhythm gate (slice 16.1) and version 23 each echo
path's reverse amount (slice 17.1). Older files still load -
see "Versioning" - and are written no longer.

---

## What a preset is

A preset is **one A/B pair** - or, from version 11, **one end of one**. A pair is both ends'
twenty-three Classic values and thirteen Modern values (feedback damping, the tap structure, the
filter type, the reverb and the shifter), in engine units, plus the morph's five values:
position, curve, curve family, and the duration in milliseconds and in beats; from
version 12 the sequencer's pattern: its switch, a step's length in beats and eight
Positions; from version 13 the pair's duck depth: how far the wet is lowered while
the input plays; from version 16 the pair's wet tilt: the tone the wet return leaves at;
and from version 22 the pair's echo rhythm gate: its switch, a step's length in beats and
eight on/off steps; from version 23 each echo path's reverse amount: **Reverse A** and
**Reverse B**.
An end is that
end's twenty-three Classic and thirteen Modern values, its routing and its module set, with no
axis, because
position and the two durations describe the pair. That is the whole sound, and nothing else:

- it is not the host's project state, which also carries the register bank, the program index
  and the provenance flags;
- it is not the user bank: a preset names no slot and pairs no end to one;
- it is not a program row: a preset carries no name, index or tempo divisions;
- it is not a diff. Both ends are written in full, so the document does not depend on what was
  playing when it was exported.

The same JSON text is meant to be read by the plugin and by the HaloLoop bridge, which does not
link JUCE. Everything in it is therefore engine vocabulary (parameter ids and engine units),
never a display name, a widget position or a panel reading.

## The document

```json
{
    "schema": "morphfx-engine-preset",
    "version": 13,
    "mode": "classic",
    "end": "pair",
    "modules": {
        "a": [
            "delayA", "delayB", "crossFeedback", "lfo",
            "filter", "tapDelay", "reverb", "pitch"
        ],
        "b": ["delayA", "delayB", "crossFeedback", "lfo", "filter", "tapDelay"]
    },
    "morph": {
        "position": 0.35,
        "curve": 0.5,
        "durationMs": 1400.0,
        "curveFamily": 0,
        "beats": 4.0,
        "sequencer": {
            "on": 0,
            "lengthBeats": 1.0,
            "steps": [0.0, 0.142857, 0.285714, 0.428571,
                      0.571429, 0.714286, 0.857143, 1.0]
        }
    },
    "ducking": 0.35,
    "wetTilt": 0.2,
    "matrix": {
        "a": [
            {
                "source": 2,
                "destination": 6,
                "depth": 0.6
            }
        ],
        "b": []
    },
    "parameters": {
        "a": {
            "a0": 250.0,
            "a1": 320.0,
            "a2": 0.35,
            "a3": 0.25,
            "a4": 0.15,
            "a5": 0.6,
            "a6": 2.5,
            "a7": 4200.0,
            "a8": 1.2,
            "a12": 0.85,
            "a13": 0.9,
            "a14": 0.7,
            "a15": 0.4,
            "a16": 0.4,
            "a17": 0.0,
            "a18": 5.0,
            "a19": 0.3,
            "a20": 3000.0,
            "a21": 20000.0,
            "a22": 375.0,
            "a23": 120.0,
            "a24": 0.3,
            "a25": 0.4,
            "a26": 1.0,
            "a27": 3.5,
            "a28": 8000.0,
            "a29": 0.8,
            "a30": 0.25,
            "a31": 0.0,
            "a32": 0.0
        },
        "b": {
            "b0": 375.0,
            "b1": 480.0,
            "b2": 0.5,
            "b3": 0.35,
            "b4": 0.2,
            "b5": 0.25,
            "b6": 4.0,
            "b7": 3500.0,
            "b8": 1.6,
            "b12": 1.0,
            "b13": 0.75,
            "b14": 0.6,
            "b15": 0.2,
            "b16": 0.5,
            "b17": 0.0,
            "b18": 1.0,
            "b19": 0.2,
            "b20": 20000.0,
            "b21": 6000.0,
            "b22": 250.0,
            "b23": 80.0,
            "b24": 0.0,
            "b25": 0.0,
            "b26": 0.0,
            "b27": 1.5,
            "b28": 20000.0,
            "b29": 0.5,
            "b30": 0.0,
            "b31": 0.0,
            "b32": 0.0
        }
    }
}
```

The example is illustrative but valid: every value is inside its parameter's range. It is not
a factory program and carries no name, because a preset describes a pair or one end rather than
a row from the table. A one-end document is the same object with `"end": "a"` or `"b"`, one
side's blocks and no `morph`.

### Fields

- **`schema`** (string) - Always `morphfx-engine-preset`. A reader refuses any other name, so
  a random JSON file cannot be mistaken for a preset.
- **`version`** (integer) - `21` for documents this build writes; `1` to `20` are read and
  translated. See "Versioning" below.
- **`mode`** (string) - `classic`, the one mode this reader describes. A pair exported from the
  Modern surface has the same shape as a Classic one - every Modern id is already required -
  so a `modern` value would name nothing a reader could check; a document naming any other
  mode is refused rather than guessed at. The field stays because a document has always
  declared its mode, and a future Modern-only field would need a value to declare.
- **`end`** (string) - What the document is: `pair` (both ends and the axis) or `a` / `b` (that
  end alone). Required from version 11. A one-end document requires only the named side's
  `parameters`, `modules` and `matrix`, carries no `morph` block, and is applied to one end
  alone: the other end keeps its values, routing, module set and register pairing, and the pair
  keeps its position and durations. `end` names the end the document was written from; the
  importer chooses the end it is written to, so the keys keep the source side's letter and a
  sound saved from B and wanted on A is imported into A directly, with no copy step.
- **`morph.position`** (number) - The morph position, 0 (all A) to 1 (all B). A pair's only.
- **`morph.curve`** (number) - The morph curve, 0 to 1, as the engine's curve control stores
  it.
- **`morph.durationMs`** (number) - A timed move's duration in milliseconds, 1 to 30000. It
  is the glide's duration unless `morph.beats` is above 0 and the session has a tempo, which is
  the count's to say.
- **`morph.curveFamily`** (integer) - `0` power, `1` smooth: the family the curve shapes the
  morph in. Required from version 8, whole-valued - a family is a choice, so `0.5` is refused
  rather than rounded - and the writer stores the family the engine resolves to, so
  exporting a fractional host value still reopens as the shape that was playing.
- **`morph.beats`** (number) - A timed move's duration in beats, 0 to 32, where `0` is the
  millisecond one. Required from version 10. The count is the pair's musical duration; the
  tempo it resolves against is the session's and is not in the document, so a preset states
  both durations: the count is what a session with a tempo plays, and `durationMs` is what a
  tempo-less one plays. A value outside 0 to 32 is refused rather than clamped.
- **`morph.sequencer`** (object) - The sequencer's pattern, required from version 12: an
  integer `on` (0 or 1), a numeric `lengthBeats` in 0.125 to 8, and `steps`, an array of exactly
  eight numbers from 0 to 1 (the Positions, in playing order). The control offers note values
  from a sixteenth to two bars, so a `lengthBeats` between two of them is read as the nearest,
  the shorter on a tie, and is written as one of them. A pattern belongs to the pair
  like the axis, so a one-end document carries none; a document that predates the control played
  no pattern and translates to `on` 0, a one-beat step and the ramp the controls ship with.
  Freeze A and Freeze B are performance switches rather than patch values: a document does not
  carry them.
- **`ducking`** (number) - The pair's duck depth, 0 to 1: how far the wet is lowered while
  the input plays (`Ducking`, Feature Plan 4.2). Required from version 13, and one value
  for the pair, because there is one wet return to lower, so a one-end document carries
  none. A document that predates the control was written by a build that could not duck,
  and 0 - the depth such a patch plays at - is what it translates to. Where Freeze is a
  performance hold, the depth is part of the sound, which is why it is stored.
- **`wetTilt`** (number) - The pair's wet tilt, -1 to 1: where the wet return's tone sits, from
  dark to bright (`Wet Tilt`, Feature Plan 7.1). Required from version 16, and one value for
  the pair, because there is one wet return to shape, so a one-end document carries none. A
  document that predates the control was written by a build with a flat return, and 0 is what
  it translates to.
- **`echoGate`** (object) - The pair's echo rhythm gate, required from version 22: an integer
  `on` (0 or 1), a numeric `lengthBeats` in 0.125 to 8 (a step's length, read as the nearest
  step division the page offers and written as one) and `steps`, an array of exactly eight
  numbers from 0 to 1 in playing order (0 Off, 1 On). A gate belongs to the pair like the
  sequencer's pattern, so a one-end document carries none. A document older than version 22
  was written by a build with no gate, and reads with `on` 0, `lengthBeats` 0.5 (an eighth
  note) and the alternating pattern 1, 0, 1, 0, 1, 0, 1, 0.
- **`reverse`** (object) - Each echo path's reverse amount, required from version 23: a numeric
  `a` for path A and a numeric `b` for path B, each 0 to 1, where 0 is the forward echo and 1
  reads each repeat backward. Reverse works on delays up to 1000 ms; a longer delay stays
  forward. A pair document carries both sides, while a one-end document carries only the side
  its `end` names, and an import leaves the other path's reverse amount alone. A version-23
  pair without `reverse`, or missing either side, is refused by name, and a value outside 0 to
  1 is refused; a one-end document without its own side is refused too. A document older than
  version 23 was written by a build whose echoes were forward, and reads with both amounts 0.
- **`parameters.a`, `parameters.b`** (object) - One program configuration per morph end. A
  one-end document carries the side its `end` names and nothing from the other.
- **`modules.a`, `modules.b`** (array) - One end's module set, as names in `ModuleType` order:
  `delayA`, `delayB`, `crossFeedback`, `lfo`, `filter`, `tapDelay`, `reverb`, `pitch`.
  Required from version 9. The set is the graph the engine builds (Phase 4 S12a): an absent
  module is neither allocated nor processed, so the list is part of the sound rather than a
  routing hint. A document may name a different set at each end, and the adapter fades between
  the two graphs when the position crosses (Phase 4 S12b). A one-end document carries the named
  side's set alone.
- **`<side><id>`** (number) - One parameter's engine value. `<side>` is `a` or `b`; `<id>` is
  the numeric `MorphFX::ParameterId`. From version 14 that includes `a50`/`b50`, each end's
  routing mode: 0 Stereo, 1 Ping-pong, 2 Mono (Feature Plan 4.4). A mode is an end's, so it
  sits in the end's block beside its delay times, and an older document was written by a
  build with one routing, so Stereo - the mode that engine played - is what it translates to.
  From version 15 it also includes `a51`/`b51`, each end's output trim in decibels (4.5); an
  older document carried none, and 0 dB is the level its build returned at. From version 18 it
  includes `a59`/`b59`, each end's hand-picked tap division (9.2): 0 is `Row` and 1 to 5 are
  1/16, 1/8, 1/4, 1/2 and 1/1. An older document carried none, and Row - the row's own
  divisions - is the millisecond the end holds, which is what its build played. From version
  20 it includes `a61`/`b61`, each end's loop pitch in semitones (-12 to 12; 0 is off). From
  version 21 it includes `a63`/`b63`, each end's loop colour: a linear value from 0 (`Clean`)
  through 1/3 (`Warm`) and 2/3 (`Worn`) to 1 (`Old`), where 0 is the bypass. A document older
  than version 20 reads the loop pitch as 0; one older than version 21 reads the loop colour
  as 0. A document at either version that lacks the key is refused by key.
- **`matrix.a`, `matrix.b`** (array) - One end's modulation cells. Only cells that exist are
  written; an empty array is a patch that routes nothing.
- **`source`, `destination`, `depth`** (integer, integer, number) - One cell: the source's row
  (0 LFO 1, 1 LFO 2, 2 envelope, 3 the drawn row from version 17), the destination's
  `EnvelopeDestination` value (1-9), and the share of that destination's span (-1 to 1,
  signed).

### Values and ids

- **Engine units, not panel readings.** A delay is milliseconds, a cutoff is hertz, a level is
  0-1. The unit's 1-64 panel values and their transfers (`Phase-3-Control-Mapping.md`) are how
  the bank is *filled*, not what a preset stores. A document is therefore not tied to the panel
  numbering or to a tempo.
- **Ids are stable, names are not.** The key is the adapter's `programParameterId()`: the side
  letter plus the numeric `MorphFX::ParameterId` (`a7` is end A's filter cutoff). Display names
  like `"Filter Cutoff"` are deliberately absent: they are translated and renamed, and the
  project's rule is to persist state by id, never by name or array position.
- **All seventeen Classic parameters per end** are required: `DelayTimeAMs`, `DelayTimeBMs`,
  `FeedbackA`, `FeedbackB`, `CrossFeedback`, `LfoFrequencyHz`, `LfoDepthMs`, `FilterCutoffHz`,
  `FilterResonance`, `Mix`, `ModFxLevel`, `EchoFxLevel`, `Envelope`, `Lfo2FrequencyHz`,
  `Lfo2DepthMs`, `EnvelopeDestination`, `EnvelopeAmount` - ids 0-8 and 12-19. There is no
  default for a missing one, because a default would import a sound the author did not write.
- **Both Modern ids per end are required from version 2**: `FeedbackToneA` and `FeedbackToneB`,
  ids 20 and 21, each a hertz cutoff of 200-20000 where 20000 is the engine's bypass. They are
  audible, so they are part of the sound and not an optional extra.
- **The four tap ids per end are required from version 3**: `TapDelayMs` (22, 1-500 ms),
  `TapOffsetMs` (23, 1-500 ms), `TapFeedback` (24, -0.9-0.9) and `TapLevel` (25, 0-1, whose 0
  is silence). Level 0 is the default and the structure is inaudible there, but the four are
  written and required like every other value: a preset is the whole sound, and a reported
  level is a sound its author chose even when it is zero.
- **The filter type per end is required from version 5**: `FilterType` (26), a choice of
  0 low-pass, 1 high-pass and 2 band-pass. A stepped value, so a morph takes the nearer end
  rather than blending two filters that do not exist between. Low-pass is the default and the
  only type an older document can have described.
- **The reverb's four ids per end are required from version 6**: `ReverbDecayS` (27, 0.2-20 s),
  `ReverbDampingHz` (28, 200-20000 Hz, where 20000 is the network's damping bypass),
  `ReverbWidth` (29, 0-1, the stereo spread of the network's output) and `ReverbLevel` (30, 0-1,
  whose 0 is the bypass). They are written and required like every other value for the same
  reason as the tap's: a level of 0 is a level its author chose, and a preset is the whole
  sound.
- **The shifter's two ids per end are required from version 7**: `PitchSemitones` (31, -12 to
  12 semitones) and `PitchLevel` (32, 0-1, whose 0 is both the bypass and no reported
  latency). Written and required like the reverb's, for the same reason.
- **The matrix is cells, not keys (from version 4).** A cell is program data with no host
  parameter, so it is written as `{source, destination, depth}` in the end's array rather than
  as a `<side><id>` key. Only cells that exist are written, and a depth of 0 is no cell, so an
  empty array is exactly a patch that routes nothing - which is what a version-3 document
  translates to. Depth is stored to 1% of the destination's span.

## Validation

A reader accepts a document only if all of this holds:

1. it parses as JSON and its root is an object;
2. `schema` is `morphfx-engine-preset`;
3. `version` is the integer `23`, or `1` to `22` (not `23.0`, not a string);
4. `mode` is `classic`, and - from version 11 - `end` is `pair`, `a` or `b`;
5. `morph` is an object with numeric `position`, `curve` and `durationMs`, each finite and
   inside its parameter's range, - from version 8 - an integer `curveFamily` of 0 or 1,
   - from version 10 - a numeric `beats` in 0 to 32, and - from version 12 - a `sequencer`
   object with an integer `on` of 0 or 1, a numeric `lengthBeats` in 0.125 to 8 (read as the
   nearest division the page offers) and `steps`, an array of exactly eight numbers in 0 to
   1, - in a pair document, from version 13 - a numeric `ducking` in 0 to 1, - from
   version 16 - a numeric `wetTilt` in -1 to 1, - from version 22 - an `echoGate` object
   with an integer `on` of 0 or 1, a numeric `lengthBeats` in 0.125 to 8 (read as the nearest
   division the page offers) and `steps`, an array of exactly eight numbers in 0 to 1, and -
   from version 23 - a root `reverse` object with numeric `a` and `b` in 0 to 1, a pair
   stating both and a one-end document stating only its own side;
6. `parameters.a` and `parameters.b` exist - in a one-end document, only the side its `end`
   names - and each carries every `<side><id>` key listed above, numeric, finite, inside that
   parameter's range. A version-1 document is exempt from all
   thirteen Modern keys; a version-2 document from the four tap keys; a version-3 or -4 document
   from the filter-type key; a version-5 document from the reverb's four keys; a version-6
   document from the shifter's two, a document older than version 14 from `a50`/`b50`, and one
   older than version 15 from `a51`/`b51`, one older than version 20 from `a61`/`b61` and one
   older than version 21 from `a63`/`b63`.
   Those are filled from their parameter defaults instead - the bypass, the silence, low-pass, a
   reverb at level 0, no shift, Stereo, 0 dB, no loop pitch and Clean, which is what the older
   document described.
7. `modules.a` and `modules.b` - required from version 9, and only the named side in a one-end
   document - are arrays of module names, each
   name one this build knows, no name repeated, and each list a set `validateTopology()` accepts
   (something present, cross feedback only with both delays, modulation only with a delay). A
   version-8 document has no block and translates to `full()` at both ends, which is the engine
   it played.
8. `matrix`, when present, is an object whose `a` and `b` are arrays of cell objects; each cell
   has an integer `source` in 0-3, an integer `destination` in 1-9 and a finite `depth` in
   -1 to 1, and no source/destination pair may appear twice in one end. A source of 3 is the
   drawn row of version 17, so an older document that names one is refused: no build before
   that version could have written the cell. A version-3 document has no block and translates
   to no cells.

A value outside its range is **refused, not clamped**: clamping would silently import a sound
nobody wrote. A failure names the field and, for a range failure, the value and the range.

**Unknown keys are ignored.** A document written by a later build may add fields; this reader
still applies the fields it knows. That is forward compatibility, not a promise that a later
build's sound is reproduced exactly by an older one.

**The whole document is applied or none of it.** The reader validates first and returns the
complete pair; the importer writes parameters only after a successful read, so a document with
one bad value cannot leave a half-imported pair.

## What a preset deliberately does not carry

- **Register bank and the A/B pairing** - Project state, not the pair. A preset is portable
  between instances that have different banks.
- **Program name and index** - Ten factory programs share the same values, and the numbering
  is the build's. The host's program index is left alone by an import.
- **Tempo and echo divisions** - This build's divisions are factory-row data written by
  `Program::divisions`; there is no per-instance sync setting to persist. The delays a preset
  stores are absolute milliseconds, so the pair sounds the same at any tempo. A glide's beat
  length does travel (version 10), but the tempo it resolves against does not: that is the
  session's, and `durationMs` is what a session without one plays.
- **The mute switches and the freeze switches** - Performance actions, not the patch: an end
  can be turned off or held without the pair being a different sound. They are parameters a
  host automates, so a project save carries them where a preset does not.
- **UI state, window size, selected controls** - Not the sound.
- **Audio buffers, DSP state** - A preset describes configuration; a delay tail is transient.

## Import and export in the adapter

- `PluginProcessor::presetAsJson()` captures the pair: the morph's five values, the duck
  depth, the wet tilt, the echo rhythm gate, the two reverse amounts and both ends' values
  read from the live parameter tree (the same atomics
  the host and the DSP read).
  `endAsJson('a'/'b')` captures one end as a one-end document, and `applyEnd()` is the path its
  import takes, so a set or a grid cannot travel differently from a copy.
- `PluginProcessor::applyPresetJson()` validates and writes them, then clears the register
  pairing: the ends now come from the document, not a slot. The program index is untouched,
  because the host still needs one. A one-end document is written to the end the importer
  chooses - the one it names unless `applyPresetJson()`'s third argument names the other - and
  clears only that end's pairing, marking that end imported. A one-end import also writes that
  path's reverse amount and leaves the other path's reverse alone.
- `savePresetToFile()` / `loadPresetFromFile()` are the same document as UTF-8 text, extension
  `.mfxp`; `saveEndToFile()` writes one end. The editor's **Export** button offers the whole
  pair or one end, and **Import** takes either shape, both through an asynchronous file chooser,
  so the message thread is never blocked; a refusal is shown with the validator's message. A
  one-end file asks which end to import into before it is written, so the side it was saved
  from is where it came from rather than where it has to go.
- **Tempo after import.** A program row's divisions re-resolve when the host tempo changes. An
  imported pair has no divisions, so both imported ends are excluded from that write. The fact
  travels in the project state as `importedA` / `importedB` on the state root (missing reads as
  false, which is right for every older project), and a program load or a register selection
  clears it for the end it replaces.

## Versioning and migration

`version` is the compatibility gate, not a hint.

- A reader of one version refuses every other version with a message naming what it saw, except
  for the one translation listed below. It never guesses at an unknown layout.
- Adding a **required** field, changing a unit, renaming a key, or changing what an existing
  field means requires a new version and a migration path from the old one.
- Adding an **optional** field that a version-1 reader can ignore is allowed within version 1
  only if ignoring it still reproduces version 1's sound exactly; otherwise it is a new version.
  The Modern ids are why version 2 exists: a version-1 reader that ignored them would play a
  different tail under the same preset name, so it must refuse the file instead.
- A migration, when one exists, reads the old version and writes the new one; it does not read
  two layouts at once behind one version number.

**Version 1 to 2.** The only difference is the four Modern keys. A version-1 document is read
and translated: its seventeen Classic values and the three morph controls it carries load
unchanged, and the four Modern ids take their parameter default, 20000 Hz, which is the
engine's bypass. That is
not a guess about what the author meant - a version-1 document was written by a build that had
no damping, so the bypass is exactly the sound it described. The translated document is never
written back; the next export writes the current version.

**Version 2 to 3.** The only difference is the eight tap keys, four per end. A version-2
document is read and translated: every value it carries loads unchanged, and the four tap ids
take their parameter default, level 0, which is the silence a version-2 document described.
The translated document is never written back; the next export writes the current
version.

**Version 3 to 4.** The only difference is the `matrix` block. A version-3 document is read
and translated: every value it carries loads unchanged, and both ends' matrices are empty,
which is the routing a version-3 document described. Its `EnvelopeDestination` and
`EnvelopeAmount` keep working - the stepped pair is the envelope row's automatable cell, and a
document that only ever used the pair is a grid with that one cell.

**Version 4 to 5.** The only difference is the filter-type key, one per end. A version-4
document is read and translated with both ends at low-pass, which is the only filter a build
that had no type could have played. The translated document is never written back; the next
export writes the current version.

**Version 5 to 6.** The only difference is the reverb's four keys per end. A version-5
document is read and translated with both ends' reverb at level 0, the network's bypass, and
decay at the parameter's own 2 s default - which is the sound a build without the network
played. The translated document is never written back; the next export writes the current
version.

**Version 6 to 7.** The only difference is the shifter's two keys per end. A version-6
document is read and translated with both ends' pitch at level 0 and no shift, which is the
module's bypass and reports no latency - the sound a build without the shifter played. The
translated document is never written back; the next export writes the current version.

**Version 7 to 8.** The only difference is `morph.curveFamily`. A version-7 document was
written by a build whose only curve was the power law, so it is read and translated with
family 0, Power, and an import writes that value. The translated document is never written
back; the next export writes the current version.

**Version 8 to 9.** The only difference is the `modules` block. A version-8 document was
written by a build whose engine built every module, so it is read and translated with `full()`
at both ends - the graph it played. The translated document is never written back; the next
export writes the current version.

**Version 9 to 10.** The only difference is `morph.beats`. A version-9 document was written
by a build whose glide was the millisecond duration, and a beat count of 0 means exactly that,
so it is read and translated with 0 beats and its `durationMs` untouched. The translated
document is never written back; the next export writes the current version.

**Version 10 to 11.** The only difference is `end`. A version-10 document was written by a
build that had one shape, the pair, so it reads as `"end": "pair"` with nothing else changed;
the translated document is never written back, and the next export names the shape.

**Version 11 to 12.** The only addition is `morph.sequencer`. A version-11 document played no
pattern, so it reads with the switch off, a one-beat step and the ramp the controls ship with -
the state in which it played; the translated document is never written back, and the next
export carries the pattern.

**Version 12 to 13.** The only addition is the pair's `ducking`. A version-12 document was
written by a build that could not duck, and a depth of 0 is what such a patch plays at, so it
reads with no duck; the translated document is never written back, and the next export
carries the depth.

**Version 21 to 22.** The only addition is the pair's `echoGate`. A version-21 document was
written by a build with no gate, so it reads with the gate off, a half-beat (1/8) step and the
alternating pattern 1, 0, 1, 0, 1, 0, 1, 0 - the state in which it played; the translated
document is never written back, and the next export carries the gate.

**Version 22 to 23.** The only addition is each path's reverse amount in the root `reverse`
object. A version-22 document was written by a build whose echoes were forward, so both
amounts read as 0 - the forward sound it described. The translated document is never written
back, and the next export carries the reverse amounts.

The current implementation is one reader that accepts versions 1 to 23, and one writer at
version 23.

## Verification

`adapter/Tests/PresetCheck.cpp` (`MorphFXPresetCheck`) pins, by reading parameters and documents
rather than audio:

- the emitted shape: schema name, version, mode, both full ends, both Modern ids and the
  morph's five values;
- the numbers in the document are the values the parameters hold after their own resolution;
- a full round trip of all 42 Classic values, both ends' thirteen Modern values and the morph's
  five values, the beat length among them;
- the beat length: a pair with one writing it beside the milliseconds, both durations
  round-tripping, a version-9 document loading as the millisecond glide, a current document
  without the field refused by name, and a count past 32 refused rather than clamped;
- the one-end document (version 11): an end exporting as that end alone with no axis, an import
  writing the end it names while the other end keeps its values, routing, set and register
  pairing and the pair keeps its position and timing, a B document loading into B, an A document
  written into B and a B document written into A when the importer asks for the other end, a
  destination that names no end refused, a pair still loading both ends, and the gate refusing a
  current document with no `end`, an `end` that names no side, and an end document missing the
  end it names;
- the sequencer (version 12): a pair writing the switch, the step length and all eight steps, a
  round trip of the pattern and the length, a version-11 document loading with the sequencer off
  and a one-beat step, and a current document refused when its `sequencer` block is missing or
  its `steps` array does not name eight values;
- the duck depth (version 13): a pair writing it, a round trip from a pair that does not duck,
  a version-12 document loading with no duck, a current document without the field refused by
  name, and a one-end document carrying none and leaving the pair's depth alone;
- the echo rhythm gate (version 22): a pair writing the switch, step length and eight steps, a
  round trip of the pattern and the length, a version-21 document loading with the gate off
  and alternating steps, a current document refused without its `echoGate` block or with a
  `steps` array that does not name eight values, and a one-end document carrying none and
  leaving the pair's gate alone;
- the reverse amounts (version 23): a pair writing `reverse.a` and `reverse.b` and
  round-tripping both, a version-22 document loading both as 0, a version-23 pair refused
  without the object, missing a side or with a value outside 0 to 1, and a one-end document
  carrying only its own side, writing that side on import and leaving the other path alone,
  with a missing own side refused by name;
- a version-1 document loading its Classic values with the damping at the bypass and the tap at
  silence, so an existing file keeps working and keeps its sound;
- a version-2 document loading its damping with the tap at silence, so a file written before S2
  reopens as the pair it described;
- a version-3 document missing a tap key being refused by key, a version-2 document missing a
  damping key being refused by key, and a Modern value outside its range being refused rather
  than clamped;
- a version-4 document loading with both filter types at low-pass, the type round-tripping
  through both ends, and a type past band-pass being refused;
- a version-5 document loading with both reverbs off at the default decay, the reverb's values
  round-tripping through both ends, and a level past unity being refused;
- a version-6 document loading with the shifter bypassed at 0 semitones, the two values
  round-tripping through both ends, and a shift past the range being refused;
- the curve family: Power by default in the emitted document, a Smooth pair writing Smooth and
  round-tripping, a fractional control writing the family the engine resolves to, a version-7
  document loading as Power, a version-8 document without the field refused by name, and a
  fractional or third family being refused;
- this document's own example importing through the processor, read from `docs/` by the check,
  so the contract's example is measured rather than inspected;
- a refused import leaving the curve family where it was, like every other value;
- a version-4 document's cells round-tripping through the document, reaching the end the
  controller publishes, and surviving a project state save and reload;
- a version-3 document loading, from a file that has no matrix block, with no cells at all;
- cells refused rather than folded: an unknown source, destination 0, a destination past the
  last one, a depth outside -1 to 1, two cells for one source and destination, a matrix that is
  not an object - each leaving the parameters and the cells as they were;
- an import clears the register pairing and leaves the program index alone;
- refusals - an unknown version, another document name, another mode, a missing schema, a
  missing value, an out-of-range value, an out-of-range morph control, malformed JSON - each
  leaving every parameter as it was, with the version refusal naming the version;
- an unknown key being ignored;
- an imported pair's absolute delays surviving a tempo change, both directly and after the
  project state is saved and reloaded;
- a file export/import round trip and a missing file being refused with a reason.

## Not covered yet

- **HaloLoop.** The bridge, its C ABI and its own reader are Phase 5. This document is the
  shared contract; there is no second implementation to test for agreement yet.
- **A preset browser or a factory preset library.** The editor has file import/export only.
- **Tempo-synced presets.** A glide's beat count is carried, but nothing else is
  tempo-synced and the document pins no tempo. A preset that named one would be a new field and
  a new version.
