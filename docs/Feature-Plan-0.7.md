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
  folder, at the open device's sample rate and active output channel count. A name already
  taken gets a `-2`, `-3` and so on suffix, reserved with an exclusive create, so a second
  take in the same second or another running instance never replaces a file.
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

- **Parameter ids:** unchanged at 102 host parameters. `ParameterIds.txt` does not move.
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

- `StandaloneCheck`: the render check's state is rendered through `PluginProcessor` and
  `AudioProcessorPlayer` behind `OutputTap` with a `Recorder` writing
  `morphfx-standalone-recording.wav` in the render check's directory. The tap's output is also
  the render compared against the VST3 reference with the compare tolerance. The file is read
  back and must be 48 kHz stereo, the same frame count as the input, finite and audible, with
  zero sample mismatches against the live output, `max_diff=0.000000000` and
  `getFramesWritten()` equal to the frame count. A 512-frame block written after `stop()` must
  not append to the file or the count. The result line gains a `recorder` field:
  `RESULT ... setup=ok wiring=ok recorder=ok`.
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
  peak=0.127478 mismatches=0 max_diff=0.000000000 frames_counted=ok` - every frame matches
  the live output sample for sample, `getFramesWritten()` matches the frame count, and a
  512-frame block written after `stop()` was not appended.
- `RESULT state=ok processed=ok latency=ok compare=ok setup=ok wiring=ok recorder=ok`, exit 0.
- `setup: saved=ok next_launch=ok no_device=ok`; `standalone MIDI wiring: callbacks=tap+midi
  wildcard=yes clock/start/stop/continue 0.000/0.125/0.125/0.250`; `compare: ... within
  tolerance` on the tap's output; latency 0.

No pinned number moved: no parameter id, preset schema, bank value, panel control, core
file or render pin was changed. `Standalone-App.md` and the user guide describe the menu,
the file and what the check measures; the menu press and the top-strip status are not driven
by the check and remain a person's run.

### 12.1 follow-up - recorder faults

Done 2026-12-16. A recording now ends instead of staying open with the wrong format when the
device changes, stops, fails or is unplugged: `OutputTap` stops the recorder with
`deviceChanged`, `deviceStopped` or `deviceError`, and `Recorder::write()` stops it with
`deviceChanged` when the callback's channel count no longer matches the file or `writeFailed`
when the file refuses a block. The recorder closes the file and keeps the frames already
written; the window polls the stop reason every 200 ms while recording and shows
`MorphFX - recording stopped: <reason>` in the top strip for four seconds. `StandaloneCheck`
covers each fault and the stop-reason texts, printing
`recorder faults: format=ok stop=ok error=ok channels=ok write=ok normal=ok text=ok` with
`RESULT ... recorder=ok`. The window's timer and status text are not driven by the check.

### 12.1 follow-up - unique recording names

Done 2026-12-16. A recording name is reserved with an exclusive create (`CreateFileW` with
`CREATE_NEW` on Windows, `open` with `O_CREAT | O_EXCL` on other platforms), trying
`MorphFX-YYYYMMDD-HHMMSS.wav`, then `-2.wav`, `-3.wav` and so on when a take holds the name.
`Recorder::start()` no longer deletes an existing file: it refuses the path instead. Two
instances starting in the same second therefore get separate files and neither can replace
an existing take. `StandaloneCheck` checks the base and suffix names, two recorders started
at the same timestamp in one folder, and a refused start that leaves the existing file
unchanged; it prints `recorder names: format=ok same_second=ok existing=ok` inside
`RESULT ... recorder=ok`.

### 12.1 follow-up - stronger recorder check

Done 2026-12-16. `checkMidiWiring()` now drives the callback wiring the application uses -
`attachCallbacks(manager, player, tap)` and its detach - with the `OutputTap` as the
manager's audio callback and the player as its MIDI callback; the sequence transport moves
still pass through the player. The unused two-argument overloads are removed. The main
render now runs once through `OutputTap` and uses the tap's output as
the render compared against the VST3 reference; `renderThroughPlayer()` is removed.
`getFramesWritten()` is checked while recording, after `stop()` and after the post-stop
block, and in every fault stage. A new `checkRecorderStarts()` checks a zero rate, a zero
channel count, a second start while recording in both name forms, and a path whose folder is
a file; each is refused with a reason, creates no file and leaves a running recording
intact. Readings: `standalone MIDI wiring: callbacks=tap+midi wildcard=yes
clock/start/stop/continue 0.000/0.125/0.125/0.250`,
`recorder: ... mismatches=0 max_diff=0.000000000 frames_counted=ok`,
`recorder starts: rate=ok channels=ok running=ok path=ok`, `compare: ... within tolerance`
and `RESULT ... recorder=ok`, exit 0. The peak and RMS figures are unchanged because the tap
forwards the player's output without changing it.

### 12.1 follow-up - start validation and writer cleanup

Done 2026-12-16. `Recorder::start()` now rejects a non-finite sample rate as well as a rate of
0 or less, and both overloads share one validation helper (`validateStartLocked`) instead of
repeating the running, format and stop-reason reset code. `StandaloneCheck`'s
`checkRecorderStarts()` covers zero, negative, NaN and infinite rates and zero or negative
channel counts through both the file and folder/time forms, confirms the folder/time form
leaves no file behind, and uses a `Recorder::WriterFactory` that returns no writer to check
that the reserved file is deleted when writer creation fails. It prints
`recorder starts: rate=ok channels=ok nonfinite=ok folder=ok running=ok path=ok writer=ok`
inside `RESULT ... recorder=ok`.

### 12.1 follow-up - tap forwarding and refused-start state

Done 2026-12-16. `StandaloneCheck` now uses a counting callback behind `OutputTap` to check
that `audioDeviceAboutToStart`, `audioDeviceStopped` and `audioDeviceError` reach the next
callback with the same device and message; it prints
`standalone tap: about_to_start=ok stopped=ok error=ok` and is part of `wiring=ok`.
`Recorder` clears the stop reason only when a new recording opens its file, so a refused start
keeps the frame count and stop reason of the last take. `checkRecorderStarts()` checks
`getFramesWritten()` and `getStopReason()` after every refused start: on a fresh recorder they
stay at 0 and `none`, after a running take they stay at the frames written and `none`, and
after a fault stop they keep the fault reason and the frame count. It prints
`recorder starts: rate=ok channels=ok nonfinite=ok folder=ok running=ok path=ok state=ok
writer=ok` inside `RESULT ... recorder=ok`.

### 12.1 follow-up - start check setup and delete failure

Done 2026-12-16. `checkRecorderStarts()` now checks that each test folder it creates exists,
and fails with the folder path when it does not, so a failed setup cannot pass by accident. On
Windows, a writer factory that marks the reserved file read-only before it fails checks that
the start is still refused with a reason and leaves the recorder stopped with no frames and no
stop reason when the reserved file cannot be deleted; it prints
`recorder starts: rate=ok channels=ok nonfinite=ok folder=ok running=ok path=ok state=ok
writer=ok delete=ok`. Other systems skip that subcheck because a read-only file can be
deleted there.
