# Phase 5 task 2: the standalone's audio path

Task 2 asks for a standalone application on the same engine, and its acceptance criterion is
that the standalone processes audio with it. The application exists (`Source/StandaloneApp.cpp`)
and no check exercised it: the other checks either load the built VST3 or link the processor
sources, and the application's own way to a device - a window that opens one - is not something
a console check can do. `MorphFXStandaloneCheck` covers the rest of that path.

## What it drives

The application's audio is `juce::AudioProcessorPlayer` over the same `PluginProcessor` the VST3
wraps, attached in the order `StandaloneWindow::openAudioDevice()` uses: the callback goes on,
the device starts, and only then is the processor handed over, so the player prepares it at the
device's rate and block size rather than at defaults of its own. The check substitutes a
`LoopbackDevice` for the driver - it answers the player's questions (48000 Hz, 512-frame blocks,
stereo) and never opens anything - and makes the callback itself, one block at a time. The
player cannot be driven without a device, so those one-line overrides are the price of
exercising the application's own plumbing rather than calling `processBlock()` directly.

## What it measures

It consumes the render check's artefacts from one directory, written by a run of
`MorphFXRenderCheck`:

- `morphfx-render-state.json`, applied through `PluginProcessor::applyPresetJson()`, the same
  message-thread path the editor's preset load uses;
- `morphfx-render-input.wav`, the input the reference was rendered from;
- `morphfx-render-vst3.wav`, the VST3's own render of that state and input;
- `morphfx-render-sweep.wav`, the VST3's render of that state and input with Morph Position
  swept one value per block toward B (7.1).

The standalone path's render is measured against the reference with the tolerance in
`Phase-5-Render-Comparison.md` (peak 1e-5, RMS 1e-6), through the same
`MorphFXChecks::levelsOf()` the render check uses, so the two cannot disagree about what
matching means. The render's own level and its difference from the input are checked as well:
a silent path would otherwise match nothing and still read as a passing comparison. Slice 7.1
adds the sweep render: a fresh processor and player take the same state and input while Morph
Position moves on `MorphFXChecks::sweepPositionForBlock`, and the output is compared with
`morphfx-render-sweep.wav`. Its result line adds `sweep=ok`.

The same check drives `StandaloneSetup` and the player's MIDI callback. It saves a selected
MIDI input as a `MIDIINPUT` child of `audioSetup`, reads it back through a `PropertySet`,
rebuilds the WASAPI fallback without losing it, and restores it by identifier or name on the
next launch; a save with no audio device keeps the audio fields. It also sends clock, Start,
Stop and Continue through the player's MIDI callback and reads the sequencer at 0.000, 0.125,
0.125 and 0.250. The result line adds `setup=ok wiring=ok`; removing the saved `MIDIINPUT`
children and the wildcard MIDI registration fails both tokens and exits 1.

```
build/adapter/MorphFXStandaloneCheck_artefacts/Debug/MorphFXStandaloneCheck.exe \
    build/render-check
```

The directory has to be one `MorphFXRenderCheck` has already written; the check names the file
that is missing when it has not.

## What it measured

On this tree, Debug, MSVC: the render's own level is peak 0.126964 (-17.9 dBFS) and RMS
0.016790 (-35.5 dBFS), its latency 0 samples, and its difference from the VST3 reference is
peak 0.000000 and RMS 0.000000. The sweep render's level is peak 0.197565 (-14.1 dBFS) and RMS
0.021934 (-33.2 dBFS), its latency 0 samples, and its difference from the VST3 sweep reference
is peak 0.000000 and RMS 0.000000. The result line reads `RESULT state=ok processed=ok
latency=ok compare=ok sweep=ok setup=ok wiring=ok recorder=ok`. Zero at six decimals means the
player path and the VST3 reproduce the same samples; the tolerance is the bound a rebuild is
held to, not the measurement. Both refusals were exercised too: a directory that does not exist
exits 2, and a directory whose "reference" is the input file reports a peak difference of
0.500000, `OUTSIDE TOLERANCE`, and exits 1. A missing `morphfx-render-sweep.wav` is refused
the same way.

## What it does not cover

- **The window.** `StandaloneApp.cpp` draws it and a console check does not run it. The editor
  is covered by `MorphFXProgramCheck`; the window's layout and its options menu are not.
- **A device.** Device selection, the audio settings dialog, sample-rate negotiation and a real
  MIDI input opening need a driver and a person. A loopback device answers the player's
  questions and the saved `audioSetup` element is checked as XML; a real driver may answer
  differently.
- **The ASIO path.** Phase 5 task 12, and it is blocked with the HaloLoop half of the phase:
  that application is deferred until it is complete.
- **A device's timing.** The check calls the callback as fast as it can, so it measures samples,
  not real-time behaviour or dropouts.

## Where this leaves task 2

The engine half is covered: the same processor, fed in the application's own block cadence,
produces the VST3's render within the stated tolerance, and the document reaches the DSP
through the preset path. The application half - window, device, ASIO - remains a run by a
person, which is what "the standalone processes audio" ultimately needs, and it is not claimed
here.
