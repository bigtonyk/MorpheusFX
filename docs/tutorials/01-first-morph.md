# Tutorial 1: Start and morph between two ends

MorphFX holds two complete sounds, end A and end B. **Morph Position** moves between them.
This tutorial shows where those controls are and how to make a first smooth move.

**Time:** about 10 minutes. **You need:** MorpheusFX in a host track with audio, or the
standalone with an audio device open.

## Steps

1. **Open the window and load Init.** In the program box on the program row, pick `Init`.
   `Init` is the first program row. It gives a simple starting pair, so changes are easy to
   hear.
2. **Find the five pages.** The buttons beside the program box are Classic, Matrix, Modern,
   Seq and Live. Press **Classic** so both end panels show, with A on the left and B on the
   right. You can also press Alt+1 for Classic.
3. **Set Position to end A.** Drag the **Position** dial in the morph row to 0. The value reads
   0, and the morph lane below the row shows the marker at its left end, A.
4. **Change end A.** On the left panel, try these controls:
   - **Delay A** and **Delay B:** the two delay lengths in milliseconds.
   - **Feedback A** and **Feedback B:** how much each echo returns to itself.
   - **Filter Cutoff** and **Filter Resonance:** the tone of the wet sound.
   - **Mix:** from dry at 0 to fully wet at 1.

   Move a dial while audio plays. Both panels are live, so the change is audible even when
   Position does not sit on that end.
5. **Move to end B and change it.** Drag **Position** to 1. The lane marker is at the right end,
   B. On the right panel, move **Delay A**, **Delay B** or **Mix** to a different value.
6. **Hear the blend.** Drag **Position** slowly from 0 to 1 and back. The delay times, feedback,
   filters and levels travel between the two ends instead of jumping.
7. **Shape the move.** Leave Position near 0.5 and change **Curve**. The lane draws how the move
   is bent. Open **Curve Type** and compare **Power** with **Smooth**.
8. **Use a timed glide.** Set **Duration** to about 800 ms. Make sure **Beats** is 0 so the
   duration is in milliseconds. Press **Morph to B**. Position glides to 1 over 800 ms. Press
   **Morph to A** to glide back.
9. **Use beats for the glide.** Set **Beats** to 4. Start playback in the host at its tempo, or
   set **Tempo Source** on the Seq page to **Tap** and tap a tempo with the **Tap** button.
   Press **Morph to B**. The glide now takes four quarter notes at the tempo in force.
   Set **Beats** back to 0 to use milliseconds again.
10. **Listen to one end alone.** Press **Hear A**. The window plays end A's sound while Position
    keeps its value. Press **Hear A** again to return to the pair. Try **Hear B** the same way.
    Pressing **Morph to A** or **Morph to B** releases a preview.
11. **Try a note from the host.** Send a MIDI note to the plug-in or standalone track. A note-on
    starts a glide to the end the pair is not on, over the current Duration and Beats. Send a
    second note to bring it back. Note velocity does not change the move, and another note
    during the move turns it around from where it stands.

## What to listen for

- Position at 0 sounds only like end A, and Position at 1 sounds only like end B.
- A slow move changes echo times and feedback together; it does not switch between two fixed
  sounds at the halfway point.
- **Hear A** and **Hear B** do not move the Position value. They hold one end for listening.

## What is saved

The host project stores Position, Curve, Curve Type, Duration, Beats and Preview, so it opens
again at the same place. A preset does not store Preview, because Preview is something you
listen to rather than part of the pair. See Tutorial 3 for what a preset carries.

## Practice

Make two ends that sound clearly different: end A short, dark and quiet, end B long, bright and
wet. Then use **Morph to B** and **Morph to A** to move between them, and park Position at 0.35
to hear the blend.

Next: [Tutorial 2: Build, copy and compare a patch](02-build-and-compare.md).
