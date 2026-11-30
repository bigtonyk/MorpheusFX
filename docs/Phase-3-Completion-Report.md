# Phase 3 completion report: Classic mode

Written 2026-11-29 at `446603f`, working tree clean, Debug build. This is the report the
phase plan asks for before approval ("Completion report: include program inventory, source
confidence, implemented modules, tests, hardware comparisons if any, legal/branding
questions and deferred items. Stop for approval."). It records what is built, what the
checks measure, and what still needs a person - not that the phase is finished: three of
its ten tasks cannot be closed from a documents-only position, and they are named as such
below.

## 1. Summary

The Classic surface is implemented end to end for everything a source states or this
project decided: sixteen panel controls with a documented law or role, seventeen program
parameters per end wired into the engine, the 32-slot register bank holding the presets,
free A/B pairing, the factory program list, versioned state, preset import/export, and the
tempo path including free delay lines.

What is not there is the original's stored data. No source prints the 512 preset values,
so 509 of them are unread and the bank plays handoff seeds in those cells, marked
provisional. Two RESONANCE roles (Atmosphere B's tap mix, Shimmer B's tuning) and Cycloid's
right-hand cutoff are recorded deviations, not omissions. No hardware comparison was made,
and no claim of equivalence to the original is made anywhere in this project's docs or UI.

## 2. What the phase set out to do

| Task | Status | Where it is recorded |
|------|--------|----------------------|
| 1. Source/verification matrix | Done for everything a document can settle; the hardware items stay open | `Phase-3-Source-Matrix.md` |
| 2. Classic control mapping | Done: sixteen rows, each with a law, a role or a recorded deviation | `Phase-3-Control-Mapping.md` |
| 3. Map DSP modules to each program | Done for the parameters the engine has; the two resonance roles and Cycloid's right cutoff are deviations | `Phase-3-Control-Mapping.md`, `Phase-3-Engine-Wiring.md` |
| 4. Verified program inventory and A/B pairings | **Not complete.** Pairings, names (mostly) and the seven envelope roles are in; the stored values are not, because no source prints them | `Phase-3-Source-Matrix.md`, `Phase-3-Classic-Mode.md` |
| 5. Classic control layout and morph behaviour | Done: seventeen controls per side in the editor, D6's timing law at load and at bank-pair selection | `Phase-3-Engine-Wiring.md` |
| 6. User registers and editable configurations | Done: 32-slot bank, free pairing, store from either end, numbered chooser with a summary, free delay lines | `Phase-3-Classic-Mode.md` |
| 7. Preset import/export on the common schema | Done: `morphfx-engine-preset` v1, `.mfxp` | `docs/Preset-Schema.md` |
| 8. Regression tests for all Classic configurations | **Not complete.** The checks cover the laws, the bank, the programs and the state paths they exercise; per-configuration regression tests need the real inventory | this report, section 5 |
| 9. Hardware comparisons | **Not done.** No unit was available | this report, section 8 |
| 10. Document approximations and unknowns | Done: the deviations ledger and the unread cells are stated in the docs, the UI summary and the check | `Phase-3-Control-Mapping.md` |

## 3. Source confidence

| Grade | What it covers |
|-------|----------------|
| Verified | The 32 presets in 16 pairs, 32 free-pairing registers, the sixteen shared parameters and their 1-64 ranges, the morph-rate law and its 10 s-0.01 s span, the 923 ms delay maximum, the echo divisions' arithmetic (via the manual's own example), the per-effect descriptions |
| Verified, one value | Choir B's MIX = 17 (the manual quotes it) and the owner's 1A readings (MIX 1, ECHO 1 32, 27 November 2026, unit and firmware unrecorded) |
| Inferred | The name-to-number mapping for pairs 1, 7 and 16 (by elimination from the manual's ordering) |
| Needs person / hardware | The 509 unread preset values; the processing-path chart on p.6; the ECHO/division chart on p.15; envelope attack/release; the parameter curves for FEEDBACK, DEPTH and RESONANCE |
| Assumption | Every law endpoint the source does not state: MOD FX LVL, ECHO FX LVL, ENVELOPE and MIX's 64, DEPTH's 0.1-2000 ms span, the cutoff's 20 Hz-20 kHz span, the feedback blend |

No source prints the stored values of the 32 presets. The unit has no MIDI port, so the
only route is a person reading PARAMETER and VALUE off the front panel: 512 numbers, of
which three are known.

## 4. What is implemented

### 4.1 The engine parameters (task 3, phase 3)

Six ids were appended in `src/Core/Parameter.h` and wired in `PluginProcessor` or
`CoreEngine`: `Mix` (dry/wet after the filter), `ModFxLevel`, `EchoFxLevel`, the second LFO
(`Lfo2FrequencyHz`, `Lfo2DepthMs`), the envelope follower (`Envelope`, plus ids 18/19 for
its destination and amount), and the tempo path that resolves program divisions into delay
milliseconds. Each slice, its measurement and its mutation are in
`Phase-3-Engine-Wiring.md`; `reset()` clears the DSP without touching parameters.

### 4.2 The sixteen controls

Every row of the mapping table is implemented (`Phase-3-Control-Mapping.md`):

- Ten transfers through `presetControlValue()`: MIX, MOD FX LVL, ECHO FX LVL, ENVELOPE,
  ECHO 1, ECHO 2 (a division of the tap), RATE 1, RATE 2 (0.1-100 Hz geometric, clamped to
  the core's 20 Hz and flagged in the slot summary), DEPTH 1 and DEPTH 2 (0.1-2000 ms
  geometric).
- FEEDBACK 1 and FEEDBACK 2 as one pair law (`feedbackGains()`): the loop gain and the
  self/cross blend become `FeedbackA`, `FeedbackB` and `CrossFeedback`.
- RESONANCE 1 and RESONANCE 2 as per-side roles, not transfers: Shadow B's RESONANCE 2 and
  Cycloid A's and B's RESONANCE 1 play `FilterCutoffHz` through `resonanceCutoffHz()`; every
  other side plays neither cell.
- MORPH A/B through `morphTiming()` at a program load and when both ends are bank slots,
  with `morphRates()` as its inverse for a store.
- OUTPUT is the host's gain, a recorded deviation.

### 4.3 The bank and the presets (task 6)

32 single-effect slots, each one side's seventeen values plus its morph rate; free A/B
pairing across the whole bank; storing from either end; a versioned `REGISTERS` element in
the state; a numbered chooser whose per-slot summary says `provisional`, `empty` or the two
echo times. The presets come from `kPresetDump`: three filled cells from readings, the rest
seeded from the handoff's provisional JSON. A slot still playing a seed reads as
provisional in the chooser and in the state; a store makes it the project's.

### 4.4 Programs and the host list

Eighteen rows: `Init`, `Slapback`, and one per pair carrying the documented envelope
assignment. `setCurrentProgram()` writes the row's thirty-four values into the parameters
and resolves its divisions; `changeProgramName()` ignores renames (register names are
numbers by decision). The current index travels in the state, because ten rows hold
identical values and cannot be named from the parameters.

### 4.5 Presets (task 7)

`docs/Preset-Schema.md` v1: JSON under `morphfx-engine-preset`, `.mfxp`, both ends'
seventeen values and the three morph controls. Validated whole before anything is written;
a refused import changes nothing; unknown keys are ignored. The imported-pair flags travel
in state so a tempo change cannot overwrite an imported document.

### 4.6 Free delay lines

A delay line a hand or a host moves stops following its row's division; a tempo change
writes only a line still holding the last resolve, and loading the row re-adopts the
division. The tempo those values were resolved at travels in the state as `resolvedBpm`,
without which a project opened at another tempo would read every line as the user's.

## 5. Verification

All figures from the Debug build at the tree named at the top, run before this report.

| Check | Result |
|-------|--------|
| `build/check_build.bat` | exit 0 (three console checks rebuilt) |
| `build/all_build.bat` | exit 0, standalone and VST3 relinked |
| `DelayTest` (core) | 63 PASS, `ALL TESTS PASSED`, exit 0 |
| `MorphFXRegisterCheck` | 109 PASS / 0 FAIL, exit 0; `register bytes: 1356` empty, `2039` with two stored slots |
| `MorphFXProgramCheck` | 46 PASS / 0 FAIL, exit 0 |
| `MorphFXPresetCheck` | 30 PASS / 0 FAIL, exit 0 |
| `MorphFXHostCheck` (VST3) | exit 0, 20 `RESULT` fields ok, `state: 2012 bytes` |

What the checks establish, per area, is recorded in the slice documents rather than
repeated here: the engine wiring (`Phase-3-Engine-Wiring.md`), the control laws and roles,
the bank and the presets (`Phase-3-Classic-Mode.md`), the schema and the import path
(`Preset-Schema.md`), the envelope (`Phase-3-Envelope-Target.md`).

What they do not establish:

- Nothing was listened to. Every measurement is a parameter read, a rendered window
  difference or an energy figure, never an ear.
- No check compares the plugin against the original, because there is nothing to compare it
  against (task 9).
- The editor's file dialogs, the refusal alert and the rotary drags are unexercised; the
  editor is built headlessly by the checks and was driven through UI Automation manually
  once, as recorded in `Phase-3-Classic-Mode.md`.
- The bank's 512 cells are checked for *coverage* (a filled cell needs a read-back), not for
  being the original's values, because 509 of them are not known.

## 6. Acceptance criteria

Against the phase plan's list:

| Criterion | Status |
|-----------|--------|
| Every included program loads and processes | Met for the eighteen rows the build ships; they are this project's working programs, not the original's settings |
| All mappings documented | Met: sixteen rows, each verified, chosen or a recorded deviation |
| All A/B pairings tested | Met for the seven documented envelope roles (rendered by the host check) and for the bank's pairing and store paths |
| Preset save/load and register behaviour pass | Met: `REGISTERS` round trip, three state paths (absent, unknown version, truncated), preset import/export round trip |
| Morph behaviour stable | Met for the measured cases: endpoint sweep, automation during a morph, tempo change mid-morph; not judged by ear |
| No audio-thread allocations | Met in the core (allocation probe); the adapter's per-block work is atomic stores and the published `MorphConfiguration` copy |
| Known differences documented | Met: the nine-item deviations ledger |
| No unsupported claim of exact hardware equivalence | Met: no equivalence claim appears in docs or UI, and no hardware comparison was made |

Two criteria are met in the letter and not in the spirit, and the difference is the
inventory: "every included program loads and processes" and "all A/B pairings are tested"
say nothing about whether the programs sound like the original, which cannot be known from
documents.

## 7. Deviations

Nine, all in `Phase-3-Control-Mapping.md`'s ledger: OUTPUT as host gain; infinite feedback
unreachable; the input/feedback blend collapsed to a loop gain; cross-resonance, tuning and
Cycloid's right-hand cutoff unmodelled; morph asymmetry clamped beyond tau 0.159-0.841 with
no mirrored morph; ring modulation above 20 Hz unreachable; free delay lines lasting only
until the row reloads; envelope attack/release unspecified; DEPTH reinterpreted as time.

## 8. Hardware comparisons and what needs a person

No unit was available. In the order that unblocks the most work
(`Phase-3-Source-Matrix.md`):

1. A unit, or a decision to proceed without one.
2. The 512 preset values, read from the front panel; `Phase-3-Preset-Sheet.csv` is the
   sheet, and one transcribed row becomes one `kPresetDump` entry with its read-back.
3. Name confirmation for pairs 1, 7 and 16, and the panel's row-to-number mapping.
4. The processing-path chart (printed p.6) and the ECHO/division chart (printed p.15), both
   scrambled by the OCR.
5. Recordings of each A/B pair for the listening comparisons.
6. Envelope follower behaviour (attack, release, what "left input" means).
7. The parameter curves for FEEDBACK, DEPTH and RESONANCE.
8. Legal review of the preset names and "Audio Morphing" - none of them appear in shipped
   UI, and the register bank is numbered rather than named for that reason.

## 9. Deferred

- **The two RESONANCE roles the engine cannot express**: Atmosphere B's tap mix and
  Shimmer B's tuning. Recording them as deviations was a decision, not an omission.
- **A host-list indication for a register pairing.** The host list stays the factory pairs,
  so a project playing two bank slots has no name in it. This needs a decision about what
  the host should be told before it is built.
- **Ring modulation above 20 Hz**, until the LFO range question is decided.
- **The unread preset values**, which is task 4's remainder and needs a person.

## 10. Recommendation

The Classic surface is ready to be used and judged as a working approximation; it is not
ready to be described as the original. The next step that would change what the plugin can
do is Phase 4's Modern mode. The next step that would change how close the Classic mode is
to the original is a single transcribed preset dump, which no amount of code can replace.

Approval is requested on that basis: Phase 3 complete for everything that does not need a
unit in hand, with tasks 4, 8 and 9 open and listed above.

## 11. Reproducing this report

```
cmd //c "$(cygpath -w build/check_build.bat)"
cmd //c "$(cygpath -w build/all_build.bat)"
build/src/Tests/DelayTests/DelayTest.exe
build/adapter/MorphFXRegisterCheck_artefacts/Debug/MorphFXRegisterCheck.exe
build/adapter/MorphFXProgramCheck_artefacts/Debug/MorphFXProgramCheck.exe
build/adapter/MorphFXPresetCheck_artefacts/Debug/MorphFXPresetCheck.exe
build/adapter/MorphFXHostCheck_artefacts/Debug/MorphFXHostCheck.exe \
    build/adapter/MorphFX_artefacts/Debug/VST3/MorphFX.vst3
```

The host check needs the built `.vst3` as its argument; the others take none. Debug only:
no optimised build was measured, so no CPU figure is quoted in this report.
