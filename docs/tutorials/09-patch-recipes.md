# Tutorial 9: Patch recipes

These recipes combine the features from the other tutorials. They are starting points, not
fixed presets. Change a value until the sound suits your part.

**Time:** about 25 minutes for all five. **You need:** audio playing through MorpheusFX. Each
recipe starts from **Init** in the program box.

## 1. Two-ended slapback

A short echo at end A and a longer, darker ping-pong at end B, joined by a morph.

1. Set **Position** to 0.
2. On end A's Classic panel, set **Delay A** to 120 ms, **Delay B** to 180 ms, **Feedback A**
   and **Feedback B** to about 0.2, **Mix** to 0.35, and **Routing Mode** to **Stereo**.
3. Press **A to B** to copy end A onto end B.
4. Set **Position** to 1. On end B, set **Delay A** to 320 ms, **Delay B** to 480 ms,
   **Feedback A** and **Feedback B** to about 0.45, **Filter Cutoff** to about 1800 Hz, and
   **Routing Mode** to **Ping-pong**. Raise **Mix** a little if the longer echoes need it.
5. Set **Duration** to 600 ms, **Beats** to 0 and **Curve** to about 0.5. Press **Morph to A**
   and **Morph to B** to hear the two ends.
6. Try **Position** at 0.3 for a blend. Use **Hear A** and **Hear B** to check each end on its
   own.

## 2. Ducked ambient room

A long reverb and delay that step back while the dry part plays, using the sidechain key.

1. On the Classic panel, set **Delay A** to 350 ms, **Delay B** to 520 ms, **Feedback A** to
   0.55, **Feedback B** to 0.5 and **Mix** to 0.65.
2. On the Modern page, raise **Reverb Level** to about 0.35 on each end, with **Reverb Decay**
   at 4 s, **Reverb Damping** at 6000 Hz and **Reverb Width** at 0.8.
3. Set **Ducking** to 0.7. Play a loud part: the dry sound stays at full level while the wet
   return drops out of the way and returns after the note.
4. Optional: connect a sidechain key. Open the host's bus settings, switch on the **Sidechain**
   input bus, and send a kick or another rhythmic track to it. The key lowers the wet without
   being heard in the output.
5. Move **Wet Tilt** above 0 for a brighter room or below 0 for a darker one. Watch the tone
   curve on the Modern page move with it.
6. Save the patch as a preset with **Export**. The duck depth and wet tilt travel with it.

## 3. Reverse swell and gate

A backward echo shaped by the echo gate and echo swing.

1. On a Classic panel, set **Delay B** to 600 ms and **Feedback B** to about 0.5. Keep both
   delays below 1000 ms, because Reverse Echo stays forward above that limit.
2. On the Seq page, set **Reverse B** to 1. Listen to the repeat play backward. Try 0.5 for a
   crossfade between forward and backward taps.
3. Set **Echo Swing** to 0.5 to move every odd repeat later.
4. Turn **Echo Gate On**, set **Step Division** to 1/2 and edit the eight gate steps to a
   pattern with two on steps and two off steps. The gate opens and closes the wet return while
   the dry input keeps passing.
5. On the Classic panel, set **Mix** to about 0.6 and try **Diffusion** near 0.5 to widen the
   smear.
6. Store the result as snapshot A. Set **Reverse B** back to 0 and the gate off, then store
   snapshot B. Switch between A and B with the snapshot buttons.

## 4. Shimmer tail

A pitch-shifted tail with reverb. This recipe uses the shifter on end B.

1. Set **Position** to 0. On end A, set **Delay A** to 280 ms, **Delay B** to 420 ms, **Feedback
   A** to 0.4 and **Mix** to 0.4.
2. Press **A to B**. Set **Position** to 1.
3. On end B, set **Loop Pitch** to +12 semitones. On the Modern page, set **Pitch** to +12 and
   **Pitch Level** to about 0.4. Raise **Feedback A** and **Feedback B** to about 0.6 and
   **Delay A** and **Delay B** to about 360 and 540 ms.
4. Raise **Reverb Level** to about 0.3 with **Reverb Decay** at 6 s. Set **Filter Cutoff** high
   enough to let the shifted repeats through, for example 8000 Hz.
5. Listen for the octave on the repeats. **Pitch Level** at 0 turns the shifter off, and the
   plug-in then reports zero latency.
6. Set **Duration** to about 1200 ms and use **Morph to B** to bring the shimmer in gradually.

## 5. Slow moving pad

A slow, breathing morph built from the Matrix page and the drift autopilot.

1. On the Classic panel, set **Delay A** to 400 ms, **Delay B** to 600 ms, **Feedback A** and
   **Feedback B** to about 0.5, **Mix** to 0.55 and **Filter Cutoff** to about 3000 Hz.
2. On the Modern page, raise **Reverb Level** to about 0.25 on each end and set **Reverb Decay**
   to 5 s.
3. In the title row, set **LFO Division** to 1/4 so the first LFO follows the beat.
4. On the Matrix page, set end A's **LFO 1 to Filter Cutoff** cell to about +25. Set **LFO 2 to
   Feedback A** to about +15.
5. On the Seq page, set **Drift Depth** to 0.15 and **Drift Speed** to 0.08 Hz. Position now
   moves slowly around its centre.
6. Store two snapshots: one with Drift Depth at 0 and one with the slow drift, if you want a
   quick contrast.
7. Save the pair as a preset. The matrix and reverb travel with it. Drift Depth and Speed do
   not, so set them again in a new session or keep them in the host project.

## Where to go next

- For every control's range and edge cases, see the [user guide](../User-Guide.md).
- For the window's keys and accessibility, see the Keyboard section of the user guide.
- For what a preset and a host project each store, see Tutorial 3 and Tutorial 8.
- Back to the [tutorial index](README.md).
