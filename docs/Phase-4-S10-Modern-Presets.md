# Phase 4 S10 - Modern presets and schema tests

Task 10 in the Phase 4 plan is "Modern presets and schema tests", and the preflight gates it on
the schema's `mode` field and a version bump. Both are decisions rather than work: one adds a
field, the other declines to add a value. They come first, because the version number is the
compatibility gate every document written after this build depends on.

## 1. The two decisions (D10)

### A preset carries the curve family

The document has one rule from its first version: a preset is the whole sound of a pair, and a
reader refuses what it cannot reproduce exactly. Since S9 a morph's shape is part of that sound
in a way the document did not record: the same curve and duration played through Power and
through Smooth are two different transitions, and a file without the family reopens a pair that
moves differently from the one that was exported.

So version 8 adds `morph.curveFamily`, required from that version, and a document older than it
translates to 0, Power - the only curve a build before S9 had.

- **In `morph`, not `parameters`.** The family is a morph control like the curve and duration
  beside it, not an A/B program value: it has no `InterpolationPolicy` that would let a morph
  write it, and the document's `parameters` blocks are exactly the ids a morph does write.
- **The choice, not the control's value.** The writer stores the family the engine resolves to
  (`morphCurveFamilyFromValue()`), so a host value of 0.5 exports 1 and reopens as Smooth
  rather than as a rounded copy of the automation. The reader takes a whole family value and
  refuses 0.5 or a third family: a document describes a sound, and half of a family names none.
- **Not per end.** The family is global, like the curve it refines.
- **Power on import for an older document.** `applyPresetJson()` writes the family with the
  other three morph controls, so a version-7 file forces Power. That is the same rule a rated
  program load already follows: a document that names a timing names the shape of that timing.

### `mode` keeps one value

"Modern presets" is not a second document shape. Every Modern id is required from the version
that added it and is already carried per end, and the adapter's Modern surface writes the same
parameters the Classic one does - so a pair exported from either is the same document with the
same fields. A `modern` value would be a label with nothing for a reader to check, which is the
machinery this project cuts: the reader would have to accept it and then do exactly what it does
for `classic`.

The field stays, and stays required. The version is the gate a future Modern-only field needs,
and the field is what a document declares its mode with; the check that another mode is refused
still holds. What would earn a second value is a field with content. S12a has since stored a
module set at each end of a version-9 document, and the sets travel with any document regardless
of mode, so a `modern` value would still describe nothing a reader would check.

## 2. Version 8

| | |
|---|---|
| Writer | version 8, with `morph.curveFamily` |
| Reader | versions 1 to 8 |
| Before 8 | family 0, Power - what a build without the family control played |
| Missing in a version-8 document | refused by name, like every other required field |
| Fractional or out-of-enum | refused, not clamped |

One assert had to change rather than be kept: `PresetSchema.cpp` asserted that the newest Modern
id's version equalled the document version. That was true while every version added ids;
version 8 adds a morph field, so the assert now says the id list's newest version is at or below
the document version. The list itself is still pinned to 7 beside the ids in `PluginProcessor`,
where a new id has to be written.

## 3. What changed in the code

- **`PresetSchema.h` / `.cpp`**: `kVersion` 8, `kCurveFamilyVersion` 8, `Preset::curveFamily`,
  the writer's `curveFamily` property, and the reader's whole-value check.
- **`PluginProcessor.cpp`**: `presetAsJson()` writes the family the engine resolves to;
  `applyPresetJson()` writes it with the three morph controls, so the import is still all or
  nothing and an older document forces Power.
- **`PresetCheck.cpp`**: the family's checks (section 4), and the refusal harness now holds the
  family away from the documents' Power, so a reader that wrote it before validating would show.

## 4. Verification

`MorphFXPresetCheck` reports 72 `[PASS]` lines (was 62) and `preset=ok`. The ten new ones:

- the emitted document names `curveFamily` and it is 0 by default;
- a Smooth pair writes 1;
- the family round trips through export and import;
- a fractional control (0.5) writes the family the engine plays (1);
- a version-7 document, with the key removed, loads as Power;
- a version-8 document without the key is refused by name;
- a fractional family and a family past Smooth are refused;
- the schema document's example imports - twice, because the check first proves it found one.

The refusal harness gained the family beside the parameters and the matrix, so each of its
sixteen rejected documents now also proves it left the family alone.

The rest of the suite at this tree: `DelayTest` 130 `[PASS]` with `ALL TESTS PASSED`,
`MorphFXHostCheck` 22 `RESULT` fields ok at `parameters: 66` and `state: 3095 bytes`,
`MorphFXRegisterCheck` 109 and `MorphFXProgramCheck` 73. Nothing there moved, and nothing should
have: the version bump is a document field, and the host state already carried the family as the
parameter S9 appended.

`docs/Preset-Schema.md` is brought to version 8. It had still said version 6 since the shifter
bumped the code to 7, and its illustrative document had no `a31`/`a32`/`b31`/`b32` keys - which,
since version 7, made the example an invalid document. Both are fixed, and the shifter's own
migration paragraph is written. That is the "schema tests" half of the task: the contract, the
reader and the checks now agree at one version.

## 5. Not in this slice

- **A `modern` mode value.** Section 1 says what would have to exist first.
- **A module set or graph description.** This slice's version 8 had none, because D1 kept the
  structure fixed; S12a made it per-end data, so version 9 carries `a.modules` and `b.modules`
  (`Phase-4-S12a-Module-Sets.md`).
- **The HaloLoop reader.** Phase 5; this document is the contract it will read.
- **A preset browser or factory library.** File import and export only, unchanged.
- **Tempo-synced presets.** Still not expressible; the delays a document stores are absolute.

## 6. What the review changed

- **The example is now measured, not inspected.** The rewritten schema document's example was
  checked by reading it, which is how the previous one came to be invalid for a year. The check
  reads the fenced JSON out of `docs/Preset-Schema.md` (the docs directory is compiled in) and
  imports it, so the example is a document the reader has to accept; it does.
- **Three copies of the whole-number read became one.** The version, the matrix cells and the
  family each tested `isInt()/isInt64()` and reported by path; `readWhole()` does it once, so
  the family inherits the same message shape as the fields it sits beside.
- **Two refusals moved into the harness.** A fractional and a third family were checked for a
  message alone; as harness entries they also prove the import left every parameter, both
  matrices and the family as they were. A missing field at version 8 joined them, since the
  version gate is not a licence to omit the field.
- **The mode field's doc sentence was wrong.** It said the field was "the gate" a future
  Modern-only field would need; the gate is the version. The field is what a document has
  always used to declare its mode, and that is what section 1 and the schema now say.
