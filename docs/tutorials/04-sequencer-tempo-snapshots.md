# Tutorial 4: Sequencer, tempo and snapshots

The **Seq** page moves Position with an eight-step pattern, and stores four full pairs as
snapshots. This tutorial also explains where the tempo comes from and how to tap it by hand.

**Time:** about 15 minutes. **You need:** audio playing through MorpheusFX, and the Seq page
open (Alt+4).

## Steps

1. **Open the Seq page.** Press **Seq** in the program row, or press Alt+4. The page holds
   **Sequencer On** and **Step Division**, **Record Gesture** and **Play Gesture**, **Tempo
   Source**, the **Snapshots** row, the eight **Step** dials, and the performance controls
   below them.
2. **Arm the pattern.** Press **Sequencer On**. The default pattern is a ramp: Step 1 is near
   end A, and the steps move toward end B.
3. **Edit the steps.** Drag the eight dials, labelled **Step 1** to **Step 8**. Each dial goes
   from 0 (end A) to 1 (end B). While the sequencer runs, it owns Position: the Position dial
   and host automation do not override the pattern. Turn **Sequencer On** off to give Position
   back to the dial; it stays on the last step it reached.
4. **Set the step length.** Open **Step Division** and choose a note value from 1/16 to 2 bars.
   The pattern loops at the tempo in force.
5. **Choose where the tempo comes from.** Open **Tempo Source**:
   - **Host** follows the host's tempo and playhead. It is the default.
   - **Clock** follows a MIDI clock. This needs the standalone with a MIDI input switched on;
     VST3 does not receive MIDI clock.
   - **Tap** follows the **Tap Tempo** value you set by hand.

   No clock for one second keeps the last tempo, so a stopped clock does not fall to zero.
6. **Tap a tempo.** Press **Tap** in the title row twice at the interval you want. The second
   press must come between 40 ms and 28 seconds after the first; anything else starts the count
   again. A 500 ms tap sets 120 bpm. Tap sets the quarter note, so an eighth-note division
   follows it.
7. **Use note divisions for the echoes.** Each Classic panel has a **Tap Division** list under
   its routing mode. Set it to **Row** to leave the program's own two divisions in charge, or
   choose 1/16, 1/8, 1/4, 1/2 or 1/1 to give both echoes that end's note value at the tempo in
   force. The title row's **LFO Division** list does the same for the first LFO. Both choices
   are saved with the project.
8. **Use beats for a morph glide.** On the morph row, set **Beats** to a value above 0 so
   **Morph to A** and **Morph to B** take that many quarter notes instead of the Duration in
   milliseconds.
9. **Store a snapshot.** On the Seq page (or the Live page), find the **Snapshots** row with
   buttons **A**, **B**, **C** and **D**. Press an empty button. It stores the pair that is
   playing: both ends' values, routing, module sets, Position, Curve and Curve Type. The button
   lights.
10. **Change the sound and store a second snapshot.** Edit a delay or move Position, then press
    another empty snapshot button. Each button holds one whole pair.
11. **Recall a snapshot.** Press a lit snapshot button to put its pair back. The recall is an
    edit, so **Undo** returns to the pair it replaced.
12. **Overwrite a snapshot.** Right-press a lit snapshot button to store the playing pair over
    it. The four snapshots travel in the host project, not in a preset, program or bank. A
    project that never stored one opens with all four dark.
13. **Start the pattern with the timeline.** In a host that reports a musical position, start
    playback at the top of the timeline: the pattern begins at Step 1, and a locate lands on
    the step that position holds. Without a playhead, turning **Sequencer On** starts at Step 1
    from that moment. In the standalone, a MIDI clock with Start, Continue and Stop can drive
    the pattern too; see Tutorial 8.

## What to listen for

- With **Sequencer On**, Position jumps or moves with the pattern at each Step Division. The
  Morph Position dial follows the pattern's step rather than your hand.
- A change of **Step Division** or **Tempo Source** changes the pattern speed while it runs.
- Snapshots answer one press. With two snapshots stored, you can switch between two full pairs
  without touching a dial.

## Practice

1. Make a two-step contrast: set Step 1 to 0 and Step 2 to 1, set Step Division to 1/4 and
   listen to the alternation.
2. Build a full eight-step ramp and store it as snapshot A.
3. Turn Sequencer On off, change end A's delay and filter, then store snapshot B.
4. Recall A, recall B, and use Undo to check that a recall is one edit.

Next: [Tutorial 5: Modulation and movement](05-modulation.md).
