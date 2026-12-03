# Phase 5 preflight: VST3, standalone and HaloLoop integration

The Phase 5 plan puts a preflight before its tasks: verify the Phase 4 gate, reinspect the
current HaloLoop source, confirm the callback and device path, confirm the target architecture
and deployment, and verify JUCE/VST3 licensing. This records what was checked on 2026-12-03 at
`2280924` and what this repository cannot answer. It changes no source.

## 1. The Phase 4 gate

`docs/Phase-4-Completion-Report.md` is the gate record. The checks pass at this tree:
`MorphFXProgramCheck` 95, `MorphFXPresetCheck` 112, `MorphFXRegisterCheck` 109, `DelayTest`
145, and `MorphFXHostCheck` exits 0 with `parameters: 66`, `state: 3095 bytes` and all 22
`RESULT` fields ok. The report asks for approval; this instruction is read as approval to
begin the preflight, not as approval of an ABI shape or of a HaloLoop change.

## 2. What the tree already provides

- **VST3 and Standalone.** `adapter/CMakeLists.txt` builds both from one `juce_add_plugin`
  target, and `Source/StandaloneApp.cpp` supplies the standalone's own window.
  `MorphFXHostCheck` loads the built VST3 the way a host does; the other checks link the
  processor sources directly. `MorphFXStandaloneCheck` drives the application's player path
  (`Phase-5-Standalone-Check.md`), but no check draws its window or opens a device.
- **Parameters and state.** 66 host parameters and preset schema version 9
  (`PresetSchema.h`). The host check reports the same 66 parameters and 3095-byte state the
  completion report records.
- **Buses.** `isBusesLayoutSupported()` accepts mono or stereo and requires the input set to
  match the output set. No sidechain or multi-output layout is claimed.
- **MIDI.** The plugin declares `NEEDS_MIDI_INPUT FALSE`, and `acceptsMidi()` and
  `producesMidi()` both return false. MorphFX is an effect; whether HaloLoop needs a MIDI path
  is a Phase 5 question, not something this tree can decide.
- **No native boundary.** There is no `extern "C"` implementation and no `morphfx_*` symbol
  outside the planning document's illustrative API. There is no P/Invoke wrapper and no
  HaloLoop reader.

## 3. The mandatory HaloLoop review is blocked

The repository contains no HaloLoop source. `Phase-0-Assessment.md` records the callback,
buffer format, block size, channel layout and insertion model as not inspected, and that is
still true. The Phase 5 plan and `MorphFX-HaloLoop-Integration.md` require confirming, from
current source:

- the audio callback entry point and thread, buffer ownership, interleaved or planar layout,
  channel count, sample-rate negotiation and block-size behavior;
- the effect-chain API and ordering, bypass and wet/dry conventions, latency reporting, and
  the ASIO/device lifecycle;
- the MIDI/control event path, UI-to-audio parameter handoff, persistence and preset
  conventions, existing native interop, and error/shutdown behavior;
- the target process architecture and deployment layout.

None of these can be answered from this tree. The illustrative C API in the integration
specification is explicitly not final until that review. **The missing input is the HaloLoop
repository or the relevant files, plus permission to inspect them.**

## 4. Licensing, toolchain and packaging

- **Licensing is already recorded.** `Phase-2-Preflight.md` holds the JUCE 8.0.9 dual licence,
  the AGPLv3 decision and the VST3 SDK's MIT terms; nothing in Phase 5 changes them. The work
  left is the check that document defers to packaging: read the `LICENSE` in the SDK copy that
  actually ships, at the pinned JUCE tag, rather than trusting either Steinberg page.
- **Toolchain.** The adapter requires CMake 3.22 and C++20; the Debug checks above were built
  and run with the installed MSVC toolchain.
- **Packaging is not designed.** Installer layout, DLL architecture and side-by-side
  dependencies, missing-DLL behaviour and the ASIO test matrix are Phase 5's deployment work
  and depend on the HaloLoop review.

## 5. What this preflight settles

- The VST3 and standalone both build, and 66 parameters, schema 9 and mono/stereo buses already
  exist. Phase 5 task 1 is therefore not greenfield for parameters, automation and state, but
  it is not closed either: MIDI is declared off, the standalone's window and device are
  unexercised (`Phase-5-Standalone-Check.md` covers its player path), and the only DAW
  verification on record is Phase 2's REAPER run, which predates the Phase 4 surface.
- The host-free half of task 11 is built: `MorphFXRenderCheck` renders one fixed state
  through the built VST3 and measures another renderer's file against a stated tolerance
  (`Phase-5-Render-Comparison.md`). No HaloLoop render has been compared, and the
  HaloLoop half is still blocked at section 3.
- No ABI version, handle representation, buffer ownership rule, threading contract or
  deployment layout is fixed here. Fixing one before the review would be inventing the host.
- The next implementable slice is the native boundary, and it starts only after section 3 is
  answered.

## 6. Next input

Provide the HaloLoop repository/path (or the callback, effect-chain and interop files) and
permission to inspect it. Then the review can be completed, the ABI shape decided against the
actual callback, and the first Phase 5 implementation slice can start. Until then Phase 5 is
blocked at its mandatory review, not at a code choice.
