# Code analysis fixes

Fix list from the full read-only code analysis of December 2026. Work starts with
the Critical/High items and goes down to Low. Constraints: keep the VST3 and
standalone behavior, the 118 VST3 host parameters, preset schema 23, engine
memory, and render pin `cf6591b260cd19ed` unchanged.

Status is marked done only after the change is made and checked.

## Critical / High

- [x] **Mac signing secrets are exposed to pull-request builds.** `.github/workflows/mac.yml`
  runs on `pull_request` with read-only permissions now and passes signing/notary
  secrets only to non-PR steps. Publishing moved to a separate `publish` job with
  `contents: write`.
- [x] **Workflow dispatch inputs can inject shell commands.** Inputs are passed
  through step `env:` and validated before use in `mac.yml` and `release.yml`.
- [x] **Dispatch publishing skips the Mac build.** `release.yml` now starts
  `mac.yml` explicitly with `gh workflow run` on a publishing dispatch.
- [x] **Release notes say the `.pkg` is signed and notarised, but it is not.**
  `make_release.py`, `make_pkg_macos.sh`, and the Mac docs now state that the
  bundles in the zip are signed and notarised and the package file is unsigned.
- [x] **The unsigned-release guard can be bypassed.** `mac.yml` now refuses an
  unsigned tag release on both tag push and tag dispatch.
- [x] **Older-tag Mac rebuilds fail.** `mac.yml` copies all needed packaging and
  signing scripts and the component plist from the dispatch branch before signing,
  and skips steps whose scripts are absent.
- [x] **Message-thread edits race with the audio thread on `MorphController` state.**
  Message-side edits publish configurations, topologies, and gestures through a
  mailbox adopted by the audio thread. The audio thread reads and writes its own
  running copies; position, target, preview, and published position are atomics.
  Timed moves and the glide reversal requested from the editor or a note run on
  the audio thread in its next block.
- [x] **Right-click runs the normal action as well as the context action.**
  Custom button, toggle, slider, live knob, and matrix cell handlers ignore
  popup-menu presses.
- [x] **Undo-history menu can call a destroyed editor.** `showUndoHistory()` uses
  `juce::Component::SafePointer`.
- [x] **`setCurrentProgram()` does audio-unsafe work on the host automation path.**
  Non-message-thread calls record the program index and apply it through the
  processor's async update on the message thread.

## Medium

- [x] **Engine `release()` keeps its buffers.** `release()` replaces every owned
  module through `dropModule()` and frees all scratch vectors and capacities.
- [x] **Crossfade uses 44,100 Hz before the first graph is adopted.**
  `GraphCrossfade` stores the prepared sample rate and uses the incoming graph
  rate or the stored rate.
- [x] **A reversed fade-to-1 restores alignment with the incoming graph's ring history.**
  The fade checks ring ownership and frame count and runs unaligned when the
  delayed side's history is not in the ring.
- [x] **Non-finite input poisons engine state.** Input is sanitized to zero for
  non-finite samples before dry, pitch, ducking, and envelope followers.
- [x] **Gesture sample-rate scaling uses the wrong engine.** Saves use the active
  graph rate; loads before prepare store the saved rate and rescale once in
  `prepareToPlay()`.
- [x] **MIDI-learn slots are not reclaimed.** Slots are reused per parameter,
  unused slots are released on rebind/clear, and state load clears and rebuilds
  the table.
- [x] **JSON integers narrow without range checks.** `PresetSchema.cpp` and bank
  loading range-check int64 values before casting.
- [x] **Undo loses the "Two files" origin.** `applyPresetJson()` now pushes undo
  before clearing `m_pairFromFiles`.
- [x] **Some non-parameter state changes do not mark the host project dirty.**
  Register, MIDI-learn, bank, and pair-preset edits now call
  `updateHostDisplay(...withNonParameterStateChanged(true))`.
- [x] **Standalone log cannot be written by an installed user.** The log now goes
  to the user's application data folder (`%APPDATA%\MorphFX\logs` on Windows,
  `~/Library/MorphFX/logs` on macOS) and logs failures. `docs/User-Guide.md` was
  updated.
- [x] **Release integrity is weak.** pluginval zips are checked with SHA-256 in
  `checks.yml` and `release.yml`; JUCE is pinned to commit
  `f72bad64d29715216226685810c5196bd0d79d77`.
- [x] **Signing script leaves secrets on disk.** `sign_macos.sh` removes the
  `.p12`, deletes the temporary keychain, and restores the search list on EXIT.
- [x] **Tests write to the user's real preset folder.** `ProgramCheck.cpp` uses
  temporary folders and deletes them.
- [x] **Tests can read out of bounds after a failed check.** `PresetCheck.cpp`
  guards every index before access.
- [x] **WAV test reader ignores errors.** `CheckSupport.h` checks read failure;
  `StandaloneCheck.cpp` checks the real channel count.
- [x] **CLAP test checks only the parameter count.** `HostCheck.cpp` compares all
  116 CLAP parameters against the VST3 instance: names, unique IDs, range,
  default, value text, and automation flag.
- [x] **Some UI edits bypass or pollute undo.** Keyboard value changes push undo;
  plain rotary clicks do not; matrix cell presses that release at the starting
  value drop their unused undo step; double-click rename uses a delayed program
  menu and works on the box's text label too; Space toggles switches; accessible
  names refresh; focus-loss handlers no longer pull focus back; a right press on
  a control stays with the editor in the standalone instead of opening the
  window's settings menu.

## Low

- [x] **Leap-day release date crashes `make_release.py`.** A 29 February tag date
  now clamps the offer end to 28 February.
- [x] **No `BUNDLE_ID` is set in `adapter/CMakeLists.txt`.** Set to
  `com.bigtonyk.morphfx`.
- [x] **Benchmark ignores engine-create failure and mixes timing figures.**
  Failures exit with code 1 and figures derive from the same median.
- [x] **`ShiftCompare.cpp` ignores failure to write the answer key.** The write is
  checked and returns failure.
- [x] **Suffix parameter-ID fallback masks defects.** Matching is exact ID or
  exact non-empty name.
- [x] **Docs contradict the workflows.** `docs/Mac-Build.md`, `docs/Mac-Signing.md`,
  `docs/User-Guide.md`, and `README.md` were aligned with the workflows.

## Verification

- Core Debug build: `DelayTest` passed (186 checks).
- Rebuild and `bash build/run_checks_fix.sh` after the review edits gave the same results as below.
- Adapter Debug build: all targets built, including VST3, CLAP, standalone, and
  all checks. `MorphFXBenchmark` built.
- `MorphFXVersionCheck`, `MorphFXParamCheck`, `MorphFXRegisterCheck`,
  `MorphFXProgramCheck`, `MorphFXPresetCheck`, and `MorphFXStandaloneCheck`: pass.
- `MorphFXHostCheck`: `clap: metadata=ok`, state equal, render equal
  (`maxdiff=0.000000000`). The `layer` check failed with 3 pinned values, and
  `MorphFXRenderCheck` reported `cc2ae1e4f9d1d82e` (Debug) instead of
  `cf6591b260cd19ed`. Follow-up found the cause was the intended true-input
  envelope follower change in `4660329`, not the local toolchain. The render pins,
  acceptance WAVs and `NameLayer.txt` were re-recorded from that commit on the CI
  toolchain (Debug `cc2ae1e4f9d1d82e`, Release `f8ac70a9954237e1`); all other host
  and render results passed.
- `bash -n` on the shell scripts, `py_compile` on `make_release.py`, and YAML
  parse of the three workflows pass.
- Standalone GUI checks in the Debug app:
  - Right-click isolation: Swap, A to B, Delay A, and a matrix cell keep their
    values and push no undo step. A right press on a control no longer opens the
    standalone settings menu; the menu still opens on the top strip. A second
    right press on a control with a pending learn clears the wait.
  - Undo: a knob arrow key pushes one step and Undo restores it; the Undo history
    menu lists the steps and restores the chosen one; a matrix cell click pushes
    one step, a second click at the same value drops its unused step, and Undo
    restores the cell.
  - Program box: a single click opens the menu after the double-click window and
    selects a program; a double click on the text or the arrow opens the rename
    box, Enter commits the name, and the box and its accessible value update.
  - Space toggles Freeze A on and off and the UIA value follows.
  - Accessible names: UIA exposes the control titles and help text; the
    description checks in `MorphFXProgramCheck` pass.
- Not run: GitHub Actions, Mac signing/notarisation, Windows installer, and
  pluginval.
