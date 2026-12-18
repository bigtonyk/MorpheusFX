# Tutorial 7: Live controls and gestures

This tutorial covers the controls used while playing: the Live page, Freeze, Mute, gesture
recording, Echo Swing, Tape Stop, Echo Gate and Reverse Echo.

**Time:** about 20 minutes. **You need:** audio playing through MorpheusFX, and the Live and Seq
pages open in turn.

## 1. The Live page

Press **Live** in the program row or press Alt+5. The page puts the controls used while playing
on one surface:

- The large **Position** dial on the left moves the same Morph Position parameter as the top-row
  dial.
- **Freeze A** and **Freeze B** sit in a **Freeze** row, and **Mute A** and **Mute B** sit in a
  **Mute** row. They are the same switches as the panel and title-row switches.
- The **Snapshots** row holds the same four pairs as the Seq page's snapshots A to D: press an
  empty slot to store, press a lit slot to recall, right-press to store over it.
- Four assignable knobs sit in a two-by-two grid. Each has a target list and a dial.

### Assignable knobs

1. Open a knob's target list and choose a continuous host parameter. The list offers **None**,
   the pair controls (Morph Position, Morph Curve, Morph Duration, Ducking, Output Trim, Wet
   Tilt, Drift Depth, Drift Speed, Echo Swing, Reverse A and Reverse B) and each end's
   continuous Classic and Modern controls, such as delay times, feedback, filter cutoff, mix,
   diffusion, reverb decay and level, and pitch. Switches and lists are not offered, so a knob
   is always a dial.
2. Turn the knob to move that parameter. A host write to the parameter moves the knob back.
3. Choose **None** to disable the knob again.
4. A knob target is saved with the host project, not with a preset, program or bank, so loading
   a sound does not replace your four knobs. With no saved targets, all four start on **None**.

## 2. Freeze and Mute

**Freeze A** and **Freeze B** hold one echo path each. A frozen path stops taking input and
keeps repeating what it held. Its read head stops too, so the held texture does not drift with
the LFO. The other path keeps running.

- A short press latches Freeze on.
- Press and hold for a quarter second to freeze only while the button is down; let go to hear
  the echo run again.
- The tap and the reverb sit after the two echo paths, so they keep answering the input while
  an echo path is frozen.
- Freeze is a performance action: a preset does not carry it and a morph does not move it.

**Mute A** and **Mute B** turn one end's return off while the other end keeps playing. They
work like Freeze: a short press latches, and a press held for a quarter second lets go when you
lift your finger. The **Effect** switch at the top left presses both ends' Mute switches at
once, so the dry input passes through untouched. An end that is off keeps running its delay
line, so switching it back on brings back the repeats that were playing. The tap and the room
belong to the pair; only both ends off removes them. The Effect switch is on every page, while
each end's Mute switch sits on that end's panel and goes with the Classic page. At a Position
between A and B, muting one end removes only that end's share of the wet.

## 3. Record and play a gesture

The two gesture switches are on the Seq page and in the host's parameter list.

1. Press **Record Gesture** to start capturing Position.
2. Move Position by hand, or let the host automation move it. The plug-in stores the position
   of each block, so the sweep is kept as played.
3. Press **Record Gesture** again to end the capture.
4. Press **Play Gesture**. The plug-in plays those positions back over the time the capture
   took, at any tempo, and ends on the last point. The switch stays where you put it. Press
   **Play Gesture** again to release it, and again to play the sweep a second time.
5. A new capture replaces the old one.

While a gesture plays, it owns Position and wins over the sequencer. The project stores the
gesture, so a reopened project can play it again. A preset does not carry it, because the
gesture is a performance rather than part of the sound.

## 4. Echo Swing, Tape Stop, Echo Gate and Reverse Echo

These four controls are on the Seq page, below the step dials or under the gate and reverse
headings.

### Echo Swing

Set **Echo Swing** from 0 to 1. At 0 the echo is straight. Above 0 every odd repeat moves later
while the even repeats stay on the delay grid. At 1 each odd repeat moves later by half the
delay, up to 125 ms. For a 250 ms delay at swing 1, odd repeats land at 375 and 875 ms and even
repeats stay at 500 and 1000 ms. A longer delay stops its odd repeats at the 125 ms cap.

Swing shapes the two main echo paths A and B; the tap and reverb do not swing. A frozen path
holds its read head still, so freeze wins over swing. A host can automate swing, and the
project saves it, but a preset does not carry it.

### Tape Stop

Hold **Tape Stop** to slow the wet echoes to a stop. While held, the echoes fall in pitch and
level over 120 ms and then go silent. The dry sound keeps passing. Release the button and the
echoes spin back up over 120 ms to their normal pitch and level. Moving the pointer off the
button or losing window focus also ends the hold. From the keyboard, hold Return or Space while
Tape Stop has the focus ring.

Tape Stop shapes the pair's wet return after the tone tilt and before the dry/wet mix. A host
can automate it, and the project saves it, but a preset does not carry it. When released, the
sound is unchanged.

### Echo Gate

The **Echo Gate** block has an **Echo Gate On** switch, a **Step Division** list and eight
switches, **Step 1** to **Step 8**.

1. Set **Echo Gate On** to gate the wet return. The dry input keeps passing.
2. Choose a **Step Division** from a sixteenth to two bars.
3. Switch each step on or off. An on step lets the wet through; an off step silences it. Each
   change takes 5 ms, so the gate does not click.
4. The pattern loops at the tempo in force and follows the same musical position as the
   sequencer. The default pattern is on, off, on, off, on, off, on, off with an eighth note per
   step.

The gate sits after Wet Tilt and Tape Stop and before the dry/wet mix. It acts on the pair's
wet return, not on one end. The switch, step length and eight steps are saved with the project
and in a preset, and a host can automate them.

### Reverse Echo

The **Reverse A** and **Reverse B** dials on the Seq page set how much of each echo path plays
backward, from 0 to 1.

1. At 0 the path is the forward echo.
2. At 1 each repeat plays the block it has just recorded in reverse order, at the length the
   delay control names.
3. Between 0 and 1 the path crossfades its forward read into its backward read, so one end can
   hold a mix of both tails.
4. Reverse works on delays up to 1000 ms. Above that limit the path stays forward, and crossing
   the limit fades the reverse amount out over 20 ms so the change does not click. A short edge
   fade keeps block boundaries from clicking.

A morph does not write either Reverse dial. It blends the two returns, so a pair with path A
forward and path B reversed moves from the forward tail to the reverse tail as Position moves.
Both dials are host parameters, saved with the project and in a preset. A preset written before
these controls existed loads with both at 0.

## Practice

1. On the Live page, assign knob 1 to Morph Position and knob 2 to Filter Cutoff.
2. Set Drift Depth to 0.2 on the Seq page and watch Position breathe while you move the Live
   Position dial.
3. Record a two-second gesture moving Position from 0 to 1, then press Play Gesture.
4. Set Reverse B to 0.6 and Echo Swing to 0.5. Hold Tape Stop and release it while the echoes
   ring.
5. Turn Echo Gate on and change its pattern to two on steps and two off steps.

Next: [Tutorial 8: Host, MIDI and automation](08-host-midi-automation.md).
