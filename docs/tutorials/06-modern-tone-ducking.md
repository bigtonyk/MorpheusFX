# Tutorial 6: Modern modules, tone and ducking

The **Modern** page adds reverb, a tap delay, a pitch shifter, damping, filter types and the
module chooser. It also holds the pair controls **Ducking**, **Wet Tilt** and **Output Trim**.
This tutorial turns those modules on and shows how they shape the sound.

**Time:** about 20 minutes. **You need:** audio playing through MorpheusFX, and the Modern page
open (Alt+3).

## 1. The per-end controls

Each end has a block of twelve dials in two rows, plus a **Filter Type** list below. The end
letter is in each dial's label, for example `A: Damping A (Hz)`.

- **Damping A** and **Damping B** (200 to 20000 Hz) set how much high end each of that end's
  two delay lines loses on every repeat. Lower the value for darker, older repeats.
- **Tap Delay** (1 to 500 ms), **Tap Head** (1 to 500 ms), **Tap Feedback** (-0.9 to 0.9) and
  **Tap Level** (0 to 1) control the tap head. **Tap Delay** sets the interval of the tap head,
  and **Tap Head** sets its offset from the main delay. Raise **Tap Level** to hear it, then try
  a short **Tap Delay** with a little feedback.
- **Reverb Decay** (0.2 to 20 s), **Reverb Damping** (200 to 20000 Hz), **Reverb Width**
  (0 to 1) and **Reverb Level** (0 to 1) control that end's reverb. Set **Reverb Level** above
  0 to hear it. A longer decay and a higher damping frequency make a longer, brighter room; a
  higher width spreads it wider in stereo.
- **Pitch** (-12 to +12 semitones) and **Pitch Level** (0 to 1) set the transposition applied
  to the echoes. **Pitch Level** at 0 bypasses the shifter. Above 0 the plug-in reports 50 ms of
  latency so the host can compensate; when the shifter is idle it reports none.
- **Filter Type** chooses **Low-pass**, **High-pass** or **Band-pass** for that end's filter.
  **Filter Cutoff** and **Filter Resonance** stay on the Classic panel; this list picks which
  filter shape they drive.

## 2. The tone curve

At the foot of the Modern page is the **tone curve**. It draws two curves: blue for end A and
orange for end B. Each curve shows that end's filter response together with the pair's **Wet
Tilt**. The plot runs from 20 Hz to 20 kHz across and from -24 dB to +24 dB up and down, with a
line at 0 dB and at each 12 dB step. The curve follows edits, host automation and loaded
presets, so it always shows the tone in force. It has no controls of its own.

Change **Filter Type** and **Filter Cutoff**, then move **Wet Tilt** and watch the curves move.

## 3. The module chooser and the engine budget

Under the controls is the **module chooser**: one switch for each module, for each end. The
modules are **Delay A**, **Delay B**, **Cross Feedback**, **LFO**, **Filter**, **Tap Delay**,
**Reverb** and **Pitch**.

1. Switch off modules you do not use. A module that is off is not allocated, so a patch without
   reverb or pitch does not pay for it.
2. The figure line below the switches shows the bytes that end's set takes and the ceiling it
   is measured against at the current format. The pair's figure below shows both ends against
   the budget a change of set may use.
3. A switch that would break a rule is refused, and the figure line says why in place of the
   memory. The rules are: a set needs at least one module; **Cross Feedback** needs both delay
   lines; **LFO** needs a delay to modulate; and a set must fit the budget at the format in
   force.
4. The line above the switches names what the engine runs: `Playing A and B` while both ends
   share a set, `Playing A` or `Playing B` while they differ, and `Changing to B` during the
   short crossfade a set change makes.

A module switch is an edit, so **Undo** puts the set back. The module sets travel with a preset
and the host project, but they are not host parameters, so an automation lane cannot change
them. Both ends must share the same set for **Capture** to succeed.

## 4. The pair controls

The row below the end blocks holds three knobs that belong to the pair.

### Ducking

**Ducking** lowers the wet return while the input is present. At 0 the wet is untouched. At 1
the wet steps fully out of the way as sound arrives. The dry signal is never lowered.

The duck follows the envelope follower's own times: it opens in about a hundredth of a second
and returns over about a third of a second after the last sound. The delay lines keep the
audio they were fed while the wet is down, so the repeats come back at their normal level.

**Use a sidechain key in a host:**

1. Open the plug-in's bus or I/O settings in the host. Some hosts show this in the plug-in
   window, some on the track's routing page, and some at the insert.
2. Switch on the second input bus, named **Sidechain**. It is off when the plug-in loads.
3. Send the key track to that bus, for example with a sidechain send from a kick track. A mono
   or stereo key both work.
4. Play both parts. The key lowers the wet return, and the key track is not heard in the
   plug-in's output.

The plug-in's own input still ducks the wet: the duck follows whichever is louder. If a host
offers no sidechain input or no way to switch one on, the bus stays off and the duck follows
the plug-in's own input.

### Wet Tilt

**Wet Tilt** runs from -1 to 1 and shapes the wet return from dark to bright. It splits the
return at 3 kHz and moves the two bands by up to 6 dB in opposite directions. At 1 the lows go
6 dB down and the highs 6 dB up; at -1 the reverse. It never touches the dry input, and at 0 it
does nothing at all. It is a pair control: a morph does not move it. Both a preset and a project
carry it.

### Output Trim

**Output Trim** sets the level the whole pair leaves at, from -24 to +24 dB. It moves both ends
and the dry input together. At 0 dB it does nothing. It is a session control: the host project
saves it, and a preset does not carry it. Use it to match the level of a performance, not to
change the sound of a patch.

## 5. Scramble and Near

The two buttons at the top right of the Modern page are **Scramble** and **Near**.

- **Scramble** draws a new patch: both ends' Classic and Modern values and the shared module
  set, with the routing cleared. Position, Curve, durations, Ducking, the sequencer pattern,
  Freeze and Preview keep their values. The draw is constrained to valid values and to a module
  set the engine can build at the current format. The first Scramble of every session is the
  same patch, and each press takes the next seed, so the same seed gives the same patch on any
  computer. The project saves the patch, not the seed.
- **Near** draws a variation near the playing patch: a fresh draw blended one quarter of the
  way into the pair. Continuous values move at most a quarter of their travel, stepped choices
  keep their values, routing cells move a quarter of the way toward zero, and both ends keep
  their module sets. The pair's own controls keep their values. **Near** is an edit, so **Undo**
  puts the pair back.

## Practice

1. On the Modern page, set **Reverb Level** to about 0.3 and **Reverb Decay** to 3 s on each end.
2. Raise **Tap Level** a little on end A.
3. For end B, set **Pitch Level** to 0.3 and **Pitch** to +7; listen to the fifth above.
4. Lower **Damping** on one delay line until the repeats sound darker.
5. Switch off **Pitch** on both ends and watch the figures line change.
6. Set **Ducking** to 0.7 and play a loud part, then configure a sidechain key if your host can.

Next: [Tutorial 7: Live controls and gestures](07-live-and-gestures.md).
