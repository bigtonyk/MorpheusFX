# MorphFX tutorials

These tutorials teach MorpheusFX one feature group at a time. They use the same 620 x 768
window in the VST3 and CLAP plug-ins and in the standalone application. Control names are the
same as in the [user guide](../User-Guide.md), which remains the full reference for ranges and
edge cases.

Start with Tutorial 1 if MorpheusFX is new. After that, use the table to pick a topic, or follow
the numbers in order. Each release download also carries these tutorials as PDF files in its
`Tutorials` folder.

| # | Tutorial | What you learn |
| --- | --- | --- |
| 1 | [Start and morph between two ends](01-first-morph.md) | The window, end A and end B, Position, Curve, Duration, Beats, the morph buttons and note-on morphing |
| 2 | [Build, copy and compare a patch](02-build-and-compare.md) | Classic panel controls, copy and swap, Capture, Hear A/B, Undo, A/B compare, routing and end trim |
| 3 | [Programs, presets and banks](03-programs-presets-banks.md) | Factory programs, registers, `.mfxb` banks, `.mfxp` presets, the browser, tags, favourites and Two files |
| 4 | [Sequencer, tempo and snapshots](04-sequencer-tempo-snapshots.md) | The eight-step pattern, Step Division, tempo sources, Tap, Tap Division and snapshots A to D |
| 5 | [Modulation and movement](05-modulation.md) | LFO Division, the Matrix page, the envelope follower, Random and the drift autopilot |
| 6 | [Modern modules, tone and ducking](06-modern-tone-ducking.md) | Reverb, tap, pitch, dampings, the module chooser, the tone curve, Wet Tilt, Output Trim, Ducking and sidechain |
| 7 | [Live controls and gestures](07-live-and-gestures.md) | The Live page, assignable knobs, Freeze and Mute, gesture recording, Echo Swing, Tape Stop, Echo Gate and Reverse Echo |
| 8 | [Host, MIDI and automation](08-host-midi-automation.md) | Automation, MIDI program change, MIDI learn, note-on morph, clock and transport, and the standalone audio settings |
| 9 | [Patch recipes](09-patch-recipes.md) | Five short recipes that combine the features into playable patches |

## Before you start

- Install MorpheusFX from the
  [releases page](https://github.com/bigtonyk/MorpheusFX/releases), or build it from source.
  The [user guide](../User-Guide.md) has the installation steps for Windows and Mac.
- For a plug-in tutorial, open MorpheusFX in a host track and send audio into the track. For the
  standalone, open `MorphFX.exe` or `MorphFX.app` and choose an audio input and output first
  with Ctrl+comma or a right-click on the window.
- A MIDI controller is optional. Tutorials 1 and 8 use it where a MIDI feature is the point.

## Controls you will meet in every tutorial

- **Dials:** drag up or down, or use the mouse wheel. Click the number under a dial to type a
  value, then press Enter. Escape leaves the value as it was.
- **Lists:** click to open, then pick one row.
- **Switches:** a short press latches the switch. Freeze and Mute also hold while the button is
  down, and let go when you lift a finger after a quarter second.
- **Tabs and keys:** use the five page buttons or Alt+1 to Alt+5 (Option+1 to Option+5 on a
  Mac) for Classic, Matrix, Modern, Seq and Live. Tab moves the keyboard focus, and a ring
  shows the control that has it.
- **Undo:** one whole gesture is one edit. A right-click on Undo lists the recent edits.

If a window or control seems to do nothing, check the
[troubleshooting section](../User-Guide.md#troubleshooting) of the user guide.
