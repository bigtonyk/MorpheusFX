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

- `addAudioCallback(&m_player)` before `initialise()`, because the callback has to be registered
  before a device can call it.
- `initialise()` with the processor's main-bus channel counts as both minimum and maximum, the
  saved `audioSetup` XML as its preferred setup (a null pointer on a first run),
  `selectDefaultDeviceOnFailure` true, and no separate saved state or device object.
- `setProcessor()` only after `initialise()` returns: the player reads the sample rate and block
  size from the device, and its callback asserts that a device is current, so assigning the
  processor before the open would trip that assert.

## Options -> Audio/MIDI Settings

The window's title bar carries one `TextButton` labelled `Options`, resized with the window to
`(8, 6, 60, titleBarHeight - 8)` so it sits in the title bar strip. Clicking it opens a
`PopupMenu` with a single item, id 1, `Audio/MIDI Settings...`; the async result re-checks a
`SafePointer` and then launches the dialog.

The dialog is a `juce::AudioDeviceSelectorComponent` sized 500x450, owned by
`DialogWindow::LaunchOptions`, with a native title bar, not resizable, and Escape triggering
close. Its constructor arguments allow 0..`getMainBusNumInputChannels()` inputs and
0..`getMainBusNumOutputChannels()` outputs, with MIDI inputs shown, MIDI output chooser and
"MIDI output" section hidden, stereo-pair list shown and advanced options shown. Anything chosen
there goes through the one `AudioDeviceManager` the player is attached to, so it takes effect on
the next block and needs no restart. Tempo Source on the Sequencer page selects the clock for
the tempo in force.

## What is written, and what it is read back from

Closing the window runs the destructor, which removes the callback, calls `saveState()` and
`saveAudioSetup()`, tells the processor its editor is being deleted, then clears the content
component. `shutdown()` drops the window and calls `saveIfNeeded()` on the properties.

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

- The window appears with its editor, before the device opens; the Options button opens the menu
  and the Audio/MIDI Settings dialog, and both close.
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

Not checked: the file has no automated test - `HostCheck` drives the VST3 and never constructs
this application - and the device-open delay was observed, not timed per driver. The five-second
figure above is from the development machine's Realtek output at the time the window was
written.
