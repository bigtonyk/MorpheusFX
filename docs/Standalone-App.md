# The standalone application

Status: implemented and checked on the running app. `adapter/Source/StandaloneApp.cpp` replaces
the application JUCE's plugin wrapper generates; `adapter/CMakeLists.txt` sets
`JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1` and compiles the file into the `MorphFX` target,
alongside the VST3 and Standalone formats. Everything below describes the file as it is
committed, and separates what was measured from what the code only implies.

## Why there is a window of its own

The generated application is a `juce::StandaloneFilterWindow`, and its `StandalonePluginHolder`
opens the audio device in the holder's constructor - before any window exists. A device can take
seconds to open; the Realtek output on the development machine needed about five. Until the
driver returns there is no window at all, so a launch reads as a hung program: the editor and
the device come up together, and the editor is only shown once both have. That is the whole
complaint this file answers.

The custom application keeps the same parts and reorders them. The frame is built, filled with
the processor's editor and made visible first; the device opens from a `Timer::callAfterDelay`
callback afterwards, so the window is on screen for the seconds the driver spends blocking the
message thread.

What it does not keep: the state file chooser, "reset to default state", the input mute button
and the remembered window position. None of them is needed to open the editor or make sound, and
each would add ownership the app otherwise does not have - `moreThanOneInstanceAllowed()`
returns true and `anotherInstanceStarted()` does nothing, so there is no second instance to
hand state to.

## How a launch goes

`initialise()` creates the `ApplicationProperties` before anything else, with application name
`MorphFX`, suffix `.settings` and an empty `folderName`. JUCE falls back to the application name
for the folder, so on Windows the file is `%APPDATA%\MorphFX\MorphFX.settings` - the same one
the generated application wrote, which is what lets an existing settings file carry over.

Then, in order:

1. The window is constructed. Its constructor restores the processor state from the
   `filterState` key and, if `createEditorIfNeeded()` returns one, owns it as content,
   resizes to it and centres the window.
2. `setVisible(true)`.
3. `openAudioDeviceSoon()` posts the open 100 ms later through a `SafePointer`, so a window that
   is gone before the timer fires does nothing.

`openAudioDevice()` does three things in an order that matters:

- `StandaloneSetup::attachCallbacks(m_deviceManager, m_player, m_outputTap)` before
  `initialise()`, because the callbacks have to be registered before a device can call them.
  It adds the `OutputTap` as the audio callback - the tap hands each block to the player and
  then writes the processed output into the recorder (row 37) - and adds the player as the
  MIDI callback with the empty identifier, which registers it for every MIDI input; the
  device manager calls it only for the inputs switched on in the settings. This is how clock,
  Start, Continue and Stop reach the processor (M2).
- `initialise()` with the processor's main-bus channel counts as both minimum and maximum, the
  saved `audioSetup` XML as its preferred setup (a null pointer on a first run),
  `selectDefaultDeviceOnFailure` true, and no separate saved state or device object.
- `setProcessor()` only after `initialise()` returns: the player reads the sample rate and block
  size from the device, and its callback asserts that a device is current, so assigning the
  processor before the open would trip that assert.

## Right-click menu -> Audio/MIDI Settings

The window has no title bar (6.2); a right-click anywhere in the window opens a `PopupMenu` at
the pointer. Its items are `Audio/MIDI Settings...` (id 1), a separator, and the recorder item
`Record Output to WAV` or `Stop Recording` (ids 2 and 3, row 37). Choosing the settings item
re-checks a `SafePointer` and then launches the dialog; Ctrl+, opens the same dialog from the
keyboard.

The dialog is a `juce::AudioDeviceSelectorComponent` sized 500x450, owned by
`DialogWindow::LaunchOptions`, with a native title bar, not resizable, and Escape triggering
close. Its constructor arguments allow 0..`getMainBusNumInputChannels()` inputs and
0..`getMainBusNumOutputChannels()` outputs, with MIDI inputs shown, MIDI output chooser and
"MIDI output" section hidden, stereo-pair list shown and advanced options shown. Anything chosen
there goes through the one `AudioDeviceManager` the audio tap and the player are attached to,
so it takes effect on the next block and needs no restart. A MIDI input switched on in the dialog sends its messages
to the player, including the plugin's learned CCs, program change, notes, MIDI clock and the
Start, Continue and Stop transport messages. Tempo Source on the Sequencer page selects the
clock for the tempo in force.

## Right-click menu -> Record Output to WAV

The right-click menu's recorder item is **Record Output to WAV**, which changes to **Stop
Recording** while a recording runs (row 37). Starting opens a 32-bit float WAV named
`MorphFX-YYYYMMDD-HHMMSS.wav` in `MorphFX Recordings` in the user's documents folder, at
the open device's sample rate and active output channel count; stopping closes it. If that
name is already taken - by a take from the same second or by another running instance - the
new file gets `-2`, `-3` and so on. Each name is reserved with an exclusive create, and
`Recorder::start()` never deletes or replaces an existing file. With no audio device open
there is nothing to record and the top strip says `MorphFX - no audio device`.

The window registers an `OutputTap` (`Source/StandaloneRecorder.h`) with the device in place
of the player as the audio callback and keeps the player as the MIDI callback. The tap calls
the player, which processes the frame in place, and then writes the output frame into the
recorder. The top strip's name doubles as the status line: it shows the recording's file name
while recording, shows `MorphFX - saved <name>` for four seconds after stop, and returns to
`MorphFX`. Closing the window stops a running recording and closes the file before the
processor is deleted.

The recorder buffers nothing: each block is written to the file on the audio callback under
one lock, and `stop()` takes the same lock. That keeps the recorded samples exactly the ones
the device received, at the cost of a disk write on the audio thread. A block after `stop()`
is ignored, so a stopped recording cannot grow.

A device change, device stop or write failure ends an active take instead of leaving it
mislabeled or silently empty. `OutputTap::audioDeviceStopped()` and `audioDeviceError()`
mark the recording stopped, a device that starts with a different sample rate or channel
count fails `matchesFormat()` and stops it in `audioDeviceAboutToStart()`, and `write()` stops
it rather than dropping a block whose channel count no longer matches the file. Each fault
closes the file, keeps the frames already written and records a stop reason (`deviceChanged`,
`deviceStopped`, `deviceError` or `writeFailed`). While a recording runs the window polls
the recorder every 200 ms; when it sees a reason it puts
`MorphFX - recording stopped: <reason>` in the top strip for four seconds. A block the file
refuses, such as on a full disk, ends the recording the same way with `write failed`.

## What is written, and what it is read back from

Closing the window runs the destructor, which stops the status timer, removes the callbacks,
stops any running recording, calls `saveState()` and `saveAudioSetup()`, tells the processor
its editor is being deleted, then clears the content component. `shutdown()` drops the window and calls `saveIfNeeded()` on the properties.

`filterState` is the processor's own `getStateInformation()` block, base64-encoded with
`toBase64Encoding()`. On restore, `fromBase64Encoding()` is checked for success and a non-empty
block before `setStateInformation()` is called, so an absent or damaged value leaves the
processor at its defaults. Because the value is base64, nothing inside it - including the
`currentProgram` attribute - is greppable in the file.

`audioSetup` is a `DEVICESETUP` element built by hand from the device that is actually open:

| Attribute | Source |
|-----------|--------|
| `deviceType` | `getCurrentAudioDeviceType()` |
| `audioOutputDeviceName` | `getAudioDeviceSetup().outputDeviceName` |
| `audioInputDeviceName` | `getAudioDeviceSetup().inputDeviceName` |
| `audioDeviceRate` | `getCurrentAudioDevice()->getCurrentSampleRate()` |
| `audioDeviceBufferSize` | `getCurrentAudioDevice()->getCurrentBufferSizeSamples()` |
| `audioDeviceInChans` | `setup.inputChannels.toString(2)` |
| `audioDeviceOutChans` | `setup.outputChannels.toString(2)` |

The element also carries one `MIDIINPUT` child for each available MIDI input that is enabled:

| Attribute | Source |
|-----------|--------|
| `name` | `MidiDeviceInfo::name` |
| `identifier` | `MidiDeviceInfo::identifier` |

The children come from `MidiInput::getAvailableDevices()` and
`AudioDeviceManager::isMidiInputDeviceEnabled()`. An input that is switched off, or not present
at the time of the save, gets no child. The children are written even when no audio device is
open: the previous `audioSetup` element is copied, its `MIDIINPUT` children are removed, and
the enabled inputs are written again, so a run with no device keeps the MIDI choice. When
`preferredSetup()` rebuilds a setup - on Windows when the saved setup does not name a WASAPI
input - it copies the saved `MIDIINPUT` children into the new element, so the fallback clears
no MIDI choice. `AudioDeviceManager::initialise()` reads these children back and switches the
same inputs on at the next launch. The destructor removes the MIDI input callback before it
removes the audio callback and calls `saveAudioSetup()`.

The hand-built element is the point of the slice. `AudioDeviceManager::createStateXml()` returns
nothing until a setup has been chosen explicitly, and `initialise()` never sets one - it opens
the default device. A first run therefore has no XML to save from that call and wrote an empty
`audioSetup`, which the next launch then read as "no preference" and ignored: the device was
never remembered until someone opened the dialog. Reading the live device instead means the
default device of a first run is saved like any other, and only a launch where
`getCurrentAudioDevice()` is null leaves the previous value untouched - a run with no device
open has nothing better to say than the last one that did.

## What was checked

On the running application, not in a test:

- The window appears with its editor, before the device opens; the right-click menu opens and
  its `Audio/MIDI Settings...` item opens the Audio/MIDI Settings dialog, and both close.
- Selecting DirectSound in the dialog, closing the app and relaunching brought DirectSound back
  with 44100 Hz and 2560 samples - read from the dialog after the relaunch, and matching what
  was chosen before it.
- The settings file then carried a `DEVICESETUP` element with the attributes above rather than
  an empty value. The machine was returned to Windows Audio at 48000 Hz and 480 samples
  afterwards, so the saved setup is now that device; a later launch restores it.
- The program box can be driven without a mouse. UI Automation exposes the box's invoke action
  and the popup's rows as menu items, and invoking a row is a pick. From Init, choosing
  Slapback changed seventeen of the thirty-five rotaries; choosing Init again put all
  thirty-five back. The app was closed on Slapback and came back up on Slapback with its
  values, so the pick had reached the processor and the saved state, not only the box.
- A settings file written before the saved-pair bank was removed still loads: the app came up
  on Init, the popup listed the eighteen factory rows and no saved row, and the next save
  dropped the old `USERPROGRAMS` element. Only the extra rows are lost; the parameters load.

`MorphFXStandaloneCheck` drives the shared `StandaloneSetup` code and the player callback
path, without opening a device: an enabled MIDI input is saved as a `MIDIINPUT` child with its
name and identifier, the WASAPI fallback keeps it, the restore switches it on again at the
next launch by identifier or name, and a save with no audio device keeps the audio fields. The
same check sends clock, Start, Stop and Continue through the player's MIDI callback and reads
the sequencer move from 0.000 to 0.125, hold at 0.125 on Stop and reach 0.250 on Continue.
Its audio blocks go through the `attachCallbacks(manager, player, tap)` wiring the application
uses: the manager's audio callback is the `OutputTap`, which forwards each block to the
player, and its MIDI callback is the player. It prints `standalone MIDI wiring:
callbacks=tap+midi wildcard=yes clock/start/stop/continue 0.000/0.125/0.125/0.250`.
It prints `RESULT ... setup=ok wiring=ok recorder=ok`. With the `MIDIINPUT` children removed
and the wildcard callback left out, the check prints `setup=FAILED wiring=FAILED` and exits 1.
A real MIDI input device is still not opened by the check; the open itself and its driver
remain a person's run.
A callback behind the tap checks that the tap forwards `audioDeviceAboutToStart`,
`audioDeviceStopped` and `audioDeviceError` unchanged; it prints
`standalone tap: about_to_start=ok stopped=ok error=ok`.

The recorder is measured the same way: `StandaloneCheck` renders the render check's state and
input through `PluginProcessor` and `AudioProcessorPlayer` behind the shared `OutputTap` with a
`Recorder` writing `morphfx-standalone-recording.wav` into the render check's directory, then
reads the file back and requires every frame to match the live output exactly at 48 kHz
stereo, with 512 frames written after `stop()` not appended to the file. The tap's output
buffer is also the render compared against the VST3 reference, so the compare line covers the
tap path. `getFramesWritten()` must equal the frame count while recording, after `stop()` and
after the post-stop block. It prints `recorder: file=... frames=... channels=2 rate=48000
peak=... mismatches=0 max_diff=0.000000000 frames_counted=ok`.
The same check drives the fault paths: a changed device format stops with `deviceChanged`,
`audioDeviceStopped()` with `deviceStopped`, `audioDeviceError()` with `deviceError`, a block
with the wrong channel count with `deviceChanged`, a block with a null channel with
`writeFailed`, a normal stop clears the reason, and each fault keeps the file and
`getFramesWritten()` at the frames written before it and makes the next `start()` work. It
prints `recorder faults: format=ok stop=ok error=ok channels=ok write=ok normal=ok text=ok`.
The file names are checked too: the timestamped base name and its `-2`/`-3` suffixes for a
fixed time, two recorders started in the same second in one folder getting separate files,
and `start()` on an existing file refused without changing it. It prints
`recorder names: format=ok same_second=ok existing=ok`.
Start refusals are checked as well: a zero or negative rate, a non-finite rate (NaN and both
infinities), a zero or negative channel count, a second start while recording (both name
forms) and a path whose folder is a file are refused with a reason, create no file and leave a
running recording intact. The folder/time form is exercised for each bad rate and channel
count too, and a writer that cannot be created removes the file reserved for it. A refused
start keeps `getFramesWritten()` and `getStopReason()` as they were, both after a normal stop
and after a fault stop. On Windows, a reserved file that cannot be deleted (a read-only file)
still refuses the start with a reason. The check fails if its own test folders cannot be
created. It prints
`recorder starts: rate=ok channels=ok nonfinite=ok folder=ok running=ok path=ok state=ok
writer=ok delete=ok`.

Not checked: the window's menu item, status text and a real audio device are not driven by
the check - `HostCheck` drives the VST3 and never constructs this application - and the
device-open delay was observed, not timed per driver. The five-second figure above is from the
development machine's Realtek output at the time the window was written.
