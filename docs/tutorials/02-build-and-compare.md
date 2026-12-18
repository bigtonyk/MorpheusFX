# Tutorial 2: Build, copy and compare a patch

This tutorial builds both ends of one sound, uses the copy and Capture buttons, and compares an
edit with the sound it replaced.

**Time:** about 15 minutes. **You need:** audio playing through MorpheusFX, and the Classic
page open (Alt+1).

## Steps

1. **Start from Init on end A.** Pick `Init` in the program box and set **Position** to 0.
2. **Set the delay lines.** On the left panel, set **Delay A** to 120 ms and **Delay B** to
   240 ms. Raise **Feedback A** to 0.3 and **Feedback B** to 0.25. Try **Cross Feedback** at a
   small value such as 0.1 to let each line feed the other. Negative feedback values invert the
   repeats, which is useful for hollow sounds.
3. **Shape the wet sound.** Set **Mix** to 0.4. Move **Filter Cutoff** down to darken the
   echoes, or raise **Filter Resonance** to hear an emphasis at the cutoff. **Mod FX** sets the
   level of path A's output and **Echo FX** sets the level of path B's output for that end.
4. **Add modulation and movement.** Move **LFO Rate** and **LFO Depth** to hear the first
   delay line move. **LFO 2 Rate** and **LFO 2 Depth** are the second modulator. For an
   envelope-driven change, choose a destination in **Envelope Destination**, set **Envelope**
   above 0 and set **Envelope Amount** to a positive or negative value. The destination choices
   include LFO Depth, LFO 2 Depth, Feedback A, Feedback B, Cross Feedback, Filter Cutoff, Echo
   FX, Mod FX and Position.
5. **Shape the echo character.** Under the envelope pair, open **Routing Mode**:
   - **Stereo** keeps each channel as it arrived.
   - **Ping-pong** returns the repeat on the other channel.
   - **Mono** sums the return to the middle.

   Beside it, **End Trim** sets that end's own output level in dB, from -24 to +24. Keep it at
   0 dB unless one end needs a level match. Under the panel, **Diffusion** widens the echo,
   **Loop Pitch** shifts every repeat by up to an octave up or down, and **Loop Colour** moves
   the loop from **Clean** through **Warm** and **Worn** to **Old**. A **Tap Division** list
   gives that end a note division instead of the row's own delay times.
6. **Copy end A to end B.** Press **A to B** at the right end of the title row. A to B copies
   every setting of end A onto end B: Classic values, Modern values, routing and module set.
   This is a quick way to start end B from a sound you already like.
7. **Edit end B.** Set **Position** to 1. On the right panel, make a clear change: for
   example, raise both delay times, lower **Filter Cutoff** and raise **Feedback A** a little.
   Press **Hear A** and **Hear B** to check that the two ends are distinct.
8. **Capture the blend.** Put **Position** at a value you like, such as 0.4, and press
   **Capture** at the title row. Capture writes the blend at that Position into both ends, so
   both ends now hold that sound and you can edit it further. Position does not move.
   Capture needs both ends to use the same module set. If they differ, the window shows a
   message naming the two sets and changes nothing; match the sets on the Modern page first.
9. **Swap the ends.** Press **Swap** to exchange end A and end B in one press. Position and
   Duration describe the pair, so Swap does not move them. Press **B to A** or **A to B** to
   copy one whole end onto the other; use **A to B** when A has the sound you want to keep.
10. **Use Undo.** Make a change to a dial, then press **Undo**. A whole drag is one edit, so the
    dial goes back to where the drag began. Press Undo again to step further back, up to sixteen
    edits. A right-click on **Undo** lists the edits it can reach, newest first; pick a line to
    go back to that pair. A copy, swap, Capture, import, Scramble, Near or A/B swap is also one
    edit. A value written by host automation is not an edit Undo can put back.
11. **Compare before and after.** Press **A/B** at the preset strip. The first press stores the
    pair and leaves the current sound playing. Edit the sound, for example change **Delay A** or
    **Mix**. Press **A/B** again to swap: the old pair returns and the edited pair waits in the
    slot. Press again to return to the edit. The button is lit while a pair is stored. Loading
    a project clears the slot.

## What to listen for

- Editing end A is still audible when Position is at B, because both panels are live.
- **Capture** keeps the sound playing where it is and gives both ends the same new starting
  point.
- **A/B** brings back the stored pair at the Position and Curve where it was stored.

## Practice

Build a short slapback at end A. Copy A to B, move Position to B, and turn B into a long
ping-pong echo with a darker filter. Compare the two ends with Hear A and Hear B. Try a few
Position values, then use Capture and Undo to explore.

Next: [Tutorial 3: Programs, presets and banks](03-programs-presets-banks.md).
