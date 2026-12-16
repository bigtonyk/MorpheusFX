# MorphFX User Bank Schema

**Version 1.** Implemented by the plugin adapter (`PluginProcessor::saveBankToFile`,
`loadBankToFile`, `bankAsJson` and `applyBankJson`). The HaloLoop side will read it in Phase
5; the preset browser (Feature Plan 5.3) is the first caller with a button. Until that
button exists, a bank file is written and read through those two calls.

---

## What a bank is

A bank is the **user register bank**: thirty-two slots, each one effect - the twenty-three
program values in `kProgramParameters` order plus the panel MORPH rate that effect was
played at - with the two ends paired freely from it. It is:

- **not a preset.** A preset (schema version 21, `docs/Preset-Schema.md`) is one A/B pair's
sound; a bank is a library of single effects and names no end, no position and no morph
axis. - **not project state.** The state's `REGISTERS` element carries only the slots its
user stored, so a project follows the build's seeds wherever it has not been edited. A bank
is the whole library as the writer stood, including which slots were the user's. - **not a
program row.** A slot is one effect, a row is this build's working version of a preset, with
the four name-chosen settings.

Nothing in the document is a display name, a widget position or a panel reading: slot values
are engine units under the adapter's stable parameter ids, and the rate is the panel integer
the editor shows.

## The document

UTF-8 JSON. One object:

```json
{
  "document": "morphfx-user-bank",
  "version": 1,
  "slots": [
    { "index": 0, "stored": false },
    { "index": 11, "stored": true, "p13": 1.0, "...": 0.0, "morphRate": 0 }
  ]
}
```

- `document` - always `"morphfx-user-bank"`. It is how a reader tells this file from a
preset. - `version` - `1`. A reader refuses a version it does not know rather than guess. -
`slots` - the slots, in any order; `index` says which. A writer names all thirty-two, a
reader accepts a subset.

Each row:

- `index` - the slot, 0 to 31. An index outside that range is ignored. - `stored` - whether
the slot was the writer's own effect when the bank was written. - `p<id>` - one key per
program value, where `<id>` is the adapter's parameter id (the same ids a preset writes as
`a<id>`/`b<id>`), and the value is the number the slot holds. Written only when `stored` is
true. - `morphRate` - the slot's panel MORPH rate as an integer. Written only when `stored`
is true. 0 means the slot states no rate, exactly as in project state.

Floats are written as doubles: a slot's float widens exactly, so a slot reads back as the
values it stored rather than a rounded copy.

## What a reader applies

A read starts the bank as the build ships, then applies the rows:

| Row says | The reader |
| --- | --- |
| `stored: true` | writes the values it carries, and the slot becomes the user's |
| `stored: false` | leaves the slot alone: the reader keeps its own effect |
| a value key missing | keeps the value the slot ships with, as state reads it |
| an index it does not know | ignores the row |

The seed rule is the point of the file. A slot the writer had not stored is not a copy of
that writer's build: applying it would freeze one build's provisional table into the next
user's library, and a later reading would never reach a slot nobody stored into. A bank
therefore carries the **act** of storing, not only the values.

A read also clears both ends' pairing, because a bank names no end: pointing an end at a
slot would claim the file described where that end should be, which it never did.

## Refusals

A read returns false and a reason, and changes nothing - not a slot, not a pairing - when:

- the file does not exist, or its text is not JSON; - `document` is not
`"morphfx-user-bank"` (a preset lands here first; its first end must not be read as slot 1);
- `version` is not one this build reads; - `slots` is absent, not an array, or empty - a
file that names no slot is not a bank.

## Versioning

Each version adds fields without moving or renaming the ones before it. An older reader
refuses a newer file: a slot dropped on read is an effect silently lost under the name of a
library. A newer reader translates an older file by the rule its absence implies - a row
written before a key existed holds the value that slot ships with, which is what its writer
played.

## Who writes it

`saveBankToFile` writes every slot of the instance it is called on, whether stored or not.
Two instances that save the same bank produce the same document up to key order; the file is
not opinionated about formatting, and a reader does not diff it.