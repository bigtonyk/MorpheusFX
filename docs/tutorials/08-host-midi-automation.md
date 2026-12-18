# Tutorial 8: Host, MIDI and automation

MorpheusFX is a VST3 or CLAP plug-in with one main input and output, a sidechain input and a
MIDI input, and it also runs as a standalone application. This tutorial covers host automation,
MIDI control and the standalone's extra features.

**Time:** about 20 minutes. **You need:** MorpheusFX open in a host track, and optionally the
standalone application.

## 1. Loading it in a host

The plug-in appears as an audio effect with one main bus in and one main bus out, mono or
stereo with the two matching.

- A mono track plays the same patch as a stereo one at the same level.
- A second input bus is named **Sidechain**. It is off until the host switches it on; see
  Tutorial 6.
- The plug-in asks the host for a MIDI input so a learned CC, a program change and a note-on
  can reach it. A MIDI track must send MIDI to the plug-in for these to arrive.
- It reports no latency while the pitch shifter is idle, and 50 ms while **Pitch Level** above
  0 engages it. The host uses this value for delay compensation.

## 2. Parameters and automation

Nearly every dial and switch in the window is a host parameter with the same name. The seven
value lists are also parameters: **Curve Type**, **Filter Type**, **Routing Mode**, the
envelope's destination, **Step Division**, **Echo Gate Step** and **Tempo Source**. A control
for one end has that end's letter in front, such as `A: Delay A`, `B: Filter Cutoff` or
`A: Pitch Level`. Pair controls have no prefix: Morph Position, Morph Curve, Morph Curve Type,
Morph Duration, Morph Beats, Preview, Tap Tempo, Tempo Source, Sequencer On, Step Division,
Steps 1 to 8, Freeze A and B, Mute A and B, Ducking, Wet Tilt, Output Trim, Record Gesture,
Play Gesture, Drift Depth, Drift Speed, Echo Swing, Tape Stop, Echo Gate On, Echo Gate Step,
Gate Steps 1 to 8, Reverse A and Reverse B.

Two things are not host parameters: the matrix cells and the module sets. A preset or the host
project carries them.

1. Open the automation lane for the plug-in in your host and pick a parameter, for example
   **Morph Position** or **A: Feedback A**.
2. Draw a lane or record automation while audio plays. A stepped parameter takes the nearer
   choice rather than passing through the values between.
3. A value written by the host is not an edit that **Undo** can put back. Move the control in
   the window or reload the project to change it by hand.

## 3. Programs and MIDI program change

- In a VST3 host, the 18 factory programs appear in the host's program list. Picking a program
  in the host and picking one in the window change the same thing. CLAP has no host program
  list, so use the window's program box.
- A **program change** message selects the row it names on any MIDI channel. The number counts
  from 0 in the order the program list shows: 0 is the first row, and a number past the last row
  does nothing. The new row arrives over the morph Duration and Curve, and the host's program
  display names the same row.
- A saved whole-pair document adds a row after the 18 factory rows in the window only. The host
  keeps the 18 rows it read when it loaded the plug-in.

## 4. MIDI learn

You can teach any control to follow a MIDI controller.

1. Point at a control in the window and press the right mouse button. The window waits for the
   next CC. A line at the foot of the window says `Waiting for a CC: Delay A` (with that
   control's name), and a ring marks the control.
2. Move a knob or fader on your MIDI controller. The first CC that arrives belongs to that
   control from then on. The line briefly names the CC, for example `CC 23: Delay A`.
3. Right-press the control again to remove the CC; the line goes with it.
4. Learned CCs travel with the host project, so a reopened project moves the same controls. A
   CC that nobody taught does nothing.

The Live page's four assignable knobs also accept a right press, which teaches the current MIDI
target of that knob. See Tutorial 7 for choosing their targets.

## 5. Notes and morphing

A **note-on** from the host's MIDI input sends the pair to the end it is not at, over the
morph Duration. A second note-on brings it back. Velocity does not change the move, a note
during a move turns it around from where it stands, and note-off does nothing. This is the same
move as pressing **Morph to A** or **Morph to B**.

## 6. Tempo, tap and clock

**Tempo Source** on the Seq page chooses the tempo in force: **Host**, **Clock** or **Tap**.

- **Host** follows the host's playhead and tempo, and ignores MIDI clock.
- **Clock** follows a MIDI clock and ignores the host's tempo.
- **Tap** follows the **Tap Tempo** value. Press **Tap** twice between 40 ms and 28 s apart to
  set it. A tap holds until the next update from the chosen source.

A steady MIDI clock sends 24 messages per quarter note and moves beat-based durations, every
division, LFO Division and the sequencer. No clock for one second holds the last tempo.
**Start** sets the plug-in's own position to 0 and plays; **Continue** resumes from where
**Stop** paused it; **Stop** holds the sequencer on its step. The host's playhead with a
position still wins when it has one.

VST3 has no event for MIDI clock or these transport messages, so in a VST3 host the plug-in
uses the host's tempo and transport. The standalone passes clock and transport from every MIDI
input switched on in its settings. Switch on the MIDI input that carries the clock in the
standalone settings, and choose **Clock** in Tempo Source if you want the clock's tempo.

**Tap Division** on each Classic panel and **LFO Division** in the title row pick musical note
values for the echoes and the first LFO. Both follow the tempo in force. See Tutorial 4.

## 7. The standalone application

In the standalone, open the device settings with Ctrl+comma or a right-click on the window.
Choose the device type, input, output, sample rate and buffer size. The standalone saves these
for the next launch, and it saves the MIDI inputs you switch on by name and identifier.

The right-click menu also carries **Record Output to WAV**. Choose it to write the live output
to a 32-bit float WAV in `MorphFX Recordings` in your documents folder, and choose **Stop
Recording** to close the file. The top strip names the file while it records. If the audio
device stops, changes format or is unplugged, the recording stops and the strip says why.

The standalone writes what it opened to `MorphFX-standalone.log` in the user's application data
folder (`%APPDATA%\MorphFX\logs` on Windows, `~/Library/MorphFX/logs` on macOS). This is useful
when the input is not the microphone you expected.

## 8. Saving, bypass and the host project

- The host project stores the whole pair, the Modern controls, the matrix, the sequencer, the
  Echo Gate, Reverse A and B, the module sets, Tempo Source, the drift autopilot, Echo Swing,
  Tape Stop, the performance switch state, the snapshots, learned CCs and the Live knob targets.
- A preset stores the sound, not the session; see Tutorial 3 for the full list.
- Loading a project clears the Undo history and the A/B compare slot.
- A VST3 host's bypass takes the plug-in out of the chain. The **Effect** switch inside the
  window is the softer version: it mutes both ends and keeps the delay lines running.

## Practice

1. Right-click **Morph Position**, move a controller knob, and check that the Position dial
   follows.
2. Draw automation for **A: Filter Cutoff** and **Morph Curve**, then play it back.
3. Send a program change for program 2 and listen to the glide.
4. Send a note-on and then a second note-on to move the pair and bring it back.
5. In the standalone, open the audio settings and switch on a MIDI input. Send clock and Start
   and Stop, and set Tempo Source to **Clock**.

Next: [Tutorial 9: Patch recipes](09-patch-recipes.md).
