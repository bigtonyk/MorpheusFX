# Feature plan 0.7: standalone WAV recorder (item 37)

Written 2026-12-16, after `docs/Feature-Plan-0.6.md` closed and row 29 shipped as 11a and
11b. `docs/Feature-Brainstorm.md` row 37 is the only item this plan takes; rows 30-36 and 38
stay `new`. Nothing here ships by being written: a slice is done when a measurement in
`adapter/Tests/` fails without it, and when the guide describes it the way the application and
the check show it.

## Where the plugin is

The plugin holds 102 host parameters, 32 register slots, 18 factory programs, a 21-version
preset document and a `.mfxb` bank file, with both a VST3 and a standalone. Row 29 is done as
11a and 11b; rows 30-38 of the brainstorm were new and unbuilt before this plan. The render
pin is `cf6591b260cd19ed`.

## Principles

The four principles of `docs/Feature-Plan.md` hold unchanged. This plan adds one rule for a
standalone-only feature: it touches no parameter, preset, bank or engine stage, so the render
pin, the host parameter list and the window's measured panel layouts do not move.

## The idea, stated as a sound

The standalone plays through a device, and a player who wants to keep a take has no recorder
in the window. The recorder writes the output the device actually receives - after the plugin,
the master trim and the mute - to a 32-bit float WAV. The file matches the live output sample
for sample; it is not a second render of the patch.

What the player gets:

- A right-click menu item **Record Output to WAV** starts a recording, and **Stop Recording**
  closes it. The top strip's name doubles as the status line: it shows the recording's file
  name while it runs, `MorphFX - saved <name>` for four seconds after stop, then returns to
  `MorphFX`.
- The file is `MorphFX-YYYYMMDD-HHMMSS.wav` in `MorphFX Recordings` in the user's documents
  folder, at the open device's sample rate and active output channel count.
- With no audio device open there is nothing to record: the strip says `MorphFX - no audio
  device` and no file is made.
- 32-bit float WAV keeps every sample the device got, including samples above full scale; a
  recording made before or after another recording is never appended to.

### Where the recorder sits

The standalone registers an `OutputTap` with the device in place of the player as the audio
callback, and keeps the player as the MIDI callback. The tap calls the player first - the
player processes the frame in place - and then writes the output frame into the `Recorder`.
The tap and the recorder live in `adapter/Source/StandaloneRecorder.*`, apart from the
window, so `StandaloneCheck` drives the same code the application runs.

The recorder holds one `AudioFormatWriter` under one critical section. `start()` and `stop()`
take the lock on the message thread, and `write()` takes it on the audio callback per block.
A block after `stop()` sees the null writer and returns, so a stopped recording cannot grow,
and `stop()` cannot close the file under a block in flight. Nothing is queued or buffered:
the cost of exact samples is a disk write on the audio thread, which a standalone session
can carry.

The recorder is not a module, a parameter or a preset value. It adds no id, no schema
version, no panel control, no buffer and no latency change.

## Storage and downstream facts

- **Parameter ids:** unchanged at 100 host parameters. `ParameterIds.txt` does not move.
- **Preset and bank:** unchanged. No preset schema or bank change.
- **Render pin:** unchanged; no core or plugin DSP code changes.
- **Window layout:** unchanged. The standalone's 620x768 editor is not touched; the menu and
  the existing top-strip name label carry the whole feature.
- **CMake:** `juce::juce_audio_formats` is linked explicitly into `MorphFX` and
  `MorphFXStandaloneCheck`, and `StandaloneRecorder.cpp` is added to both targets.

## Slice

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 12.1 | The standalone recorder, its output tap, menu and status line | StandaloneCheck: a recorded file matches the live output sample for sample, and stop closes it | M |

### 12.1 checks

- `StandaloneCheck`: a fresh processor with the render check's state renders the render
  check's input through `AudioProcessorPlayer` behind `OutputTap` with a `Recorder` writing
  `morphfx-standalone-recording.wav` in the render check's directory. The file is read back
  and must be 48 kHz stereo, the same frame count as the input, finite and audible, with zero
  sample mismatches against the live output and `max_diff=0.000000000`. A 512-frame block
  written after `stop()` must not append to the file. The result line gains a `recorder`
  field: `RESULT ... setup=ok wiring=ok recorder=ok`.
- Existing `StandaloneCheck`, core `DelayTest` and the hosted checks are unchanged: no
  parameter, preset, bank, panel or render fact moves.

## Doc updates

- `docs/Feature-Brainstorm.md`: row 37 becomes `done 12.1`; update the 2026-12-15 note and
  the closing paragraph so row 37 is done and the other rows stay `new`.
- `docs/Standalone-App.md`: add the menu, the file location and format, the output tap, the
  status line, and what `StandaloneCheck` measures; state that the menu press itself is not
  driven by the check.
- `docs/User-Guide.md`: add the recording line to the standalone's startup paragraph and to
  the keyboard summary for the standalone.
- `docs/Feature-Plan.md`: mention the standalone recorder in "Where the plugin is".
- `docs/Feature-Plan-0.7.md`: this progress section records the measured readings.

## Risks and refusals

- **Audio-thread I/O:** the recorder writes each block on the audio callback under a lock.
  That is the price of exact samples and is stated in the standalone notes. A buffered or
  threaded writer is out unless a measurement shows a dropout on a real device; the check
  cannot measure that.
- **File failure:** a recording that cannot create its folder or file, or cannot start the
  writer, is refused with a reason and leaves the status strip saying `record failed`; it
  never replaces state the window or the check relies on.
- **No new formats:** the standalone writes the same 32-bit float WAV the checks already read
  (`CheckSupport.h`), so no new WAV shape or reader is needed.
- **No app automation:** the check drives the shared recorder and tap, not the menu item or
  the top strip. The manual run of the app stays a person's check, as `Standalone-App.md`
  already says for the device open.

## Not in this plan

Rows 30-36 and 38 of `docs/Feature-Brainstorm.md` stay `new` and unbuilt. Recording into a
chosen folder through a file dialog, recording the input or a sidechain, multiple takes,
stereo-to-mono conversion, and a plugin-host recorder are out. Signing, the DAW render and
the editor-in-host check keep their existing status.

## Progress

### 12.1 - the standalone recorder

Done 2026-12-16. The recorder, the output tap, the right-click menu and the status line are
in; the check reads the recorded file back sample for sample.

The targets were built in `build/adapter` with MSVC and Ninja (`MorphFX_Standalone`,
`MorphFXStandaloneCheck`). `MorphFXStandaloneCheck` was run on `build/render-check`:

- `recorder: file=morphfx-standalone-recording.wav frames=144384 channels=2 rate=48000
  peak=0.127478 mismatches=0 max_diff=0.000000000` - every frame matches the live output
  sample for sample, and a 512-frame block written after `stop()` was not appended.
- `RESULT state=ok processed=ok latency=ok compare=ok setup=ok wiring=ok recorder=ok`, exit 0.
- Existing lines unchanged: `setup: saved=ok next_launch=ok no_device=ok`, `standalone MIDI
  wiring: ... 0.000/0.125/0.125/0.250`, `compare: ... within tolerance`, latency 0.

No pinned number moved: no parameter id, preset schema, bank value, panel control, core
file or render pin was changed. `Standalone-App.md` and the user guide describe the menu,
the file and what the check measures; the menu press and the top-strip status are not driven
by the check and remain a person's run.
