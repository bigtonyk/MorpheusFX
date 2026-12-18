# Tutorial 5: Modulation and movement

MorpheusFX can move its own parameters with two LFOs, an envelope follower, a Random source and
a slow drift autopilot. This tutorial connects them and shows how they add together.

**Time:** about 20 minutes. **You need:** audio playing through MorpheusFX, and the Classic and
Matrix pages open in turn.

## 1. The two LFOs

Each end has two LFOs on its Classic panel:

- **LFO Rate** and **LFO Depth** set the speed and depth of the first LFO.
- **LFO 2 Rate** and **LFO 2 Depth** set the second LFO.

Move **LFO Depth** up to hear the delay time wobble. **LFO 2 Depth** adds a second movement
that can run at a different speed.

**Follow the beat with LFO 1.** The **LFO Division** list in the title row makes the first LFO
follow the tempo instead of its own rate. Pick a note value such as 1/4 or 1/8. **Rate** is the
first choice and returns the LFO to its own rate control. The division belongs to the session:
the project saves it, and a preset does not carry it. The second LFO keeps its own rate control.

## 2. The envelope follower

The follower hears the audio input and moves one destination per end.

1. On an end panel, open **Envelope Destination**. The choices are **None**, **LFO Depth**,
   **LFO 2 Depth**, **Feedback A**, **Feedback B**, **Cross Feedback**, **Filter Cutoff**,
   **Echo FX**, **Mod FX** and **Position**.
2. Raise **Envelope** above 0. This sets how strongly the follower works.
3. Set **Envelope Amount** from -1 to 1. Positive values move the destination up as the input
   grows; negative values move it down.
4. Play a loud note, then a quiet one. The destination moves with the input. **None** leaves the
   follower running but sends it nowhere.

The follower's signal is added to matrix cells that point at the same destination. The two
forms add, so use the panel amount for a broad move and a matrix cell for a separate weight.

## 3. The Matrix page

Press **Matrix** in the program row or press Alt+2. The page has two blocks: end A above end B.
Each block is a grid with four source rows and nine destination columns.

Sources, from top to bottom: **LFO 1**, **LFO 2**, **Envelope**, **Random**.

Destinations, from left to right: **LFO Depth**, **LFO 2 Depth**, **Feedback A**,
**Feedback B**, **Cross Feedback**, **Filter Cutoff**, **Echo FX**, **Mod FX** and
**Position**.

Each cell is a bar. Drag it right for a positive weight and left for a negative one. The number
in the bar is the percent of that destination's span, from -100 to 100 in steps of one. Zero is
no routing at all.

Try these routings:

1. **LFO 1 to Filter Cutoff:** drag the first row's Filter Cutoff cell to about 30. The filter
   opens and closes with the first LFO.
2. **LFO 2 to Feedback A:** drag that cell to about 20 and listen to the repeats swell.
3. **Envelope to Mod FX or Echo FX:** raise the cell and play a loud note to hear the level
   answer the input.
4. **LFO 1 to Position:** put a small positive value in the Position cell. A slow LFO now moves
   the morph itself from end to end. Keep the value moderate unless a full sweep is wanted.
5. **Random to Filter Cutoff or Feedback:** raise a Random cell to add movement with no beat.

The **Random** source takes a new level between -1 and 1 every 10 ms. It follows the audio's
own time, not the host's buffer size. A buffer longer than 10 ms keeps its starting level for
that block. Two runs of a patch sound the same. The cell's percent still bounds the movement.

Matrix cells are per end and are program data: a morph travels from A's routing to B's. The
engine reads the cells every block, so a drag is heard while it happens. A whole drag is one
Undo edit. The matrix is saved in a preset and in the host project, but it is not a host
parameter list, so a host automation lane cannot move a cell.

## 4. The drift autopilot

On the Seq page, below the step dials, find **Drift Depth**, **Drift Speed (Hz)** and **Echo
Swing**.

1. Set **Drift Depth** above 0, for example 0.2. Position now swings slowly around the centre
   it holds, up to the depth's fraction of half the axis either side. At 0.4 it swings 0.2
   either side of the centre.
2. Set **Drift Speed** between 0.05 and 1 Hz. The default is 0.2 Hz, one slow swing every five
   seconds.
3. Move Position by hand or from the host while the drift runs to choose a new centre.
4. Return **Drift Depth** to 0. Position goes back to the centre and stays there.

The sequencer, a gesture capture or replay, and a timed glide own Position while they run. The
drift pauses for them and resumes around the Position they leave. The project saves both drift
dials; a preset does not carry them, and a host can automate them.

## What to listen for

- LFO modulation moves smoothly at the LFO's speed, and LFO Division locks it to the beat.
- The envelope follower answers your playing: loud passages move the destination, and quiet
  passages let it return.
- Matrix weights are per end. Set Position to A to hear A's routing, then to B to hear B's.

## Practice

1. On the Matrix page, route LFO 1 to Filter Cutoff at about +20 on end A and -20 on end B.
2. Route the envelope to Feedback A on one end and set the panel **Envelope Destination** to
   **None** to check that the matrix still moves it.
3. Add a small Random cell to Mod FX.
4. On the Seq page, set Drift Depth to 0.15 and Drift Speed to 0.1 Hz, and listen to the morph
   breathe around the centre.
5. Save the patch as a preset and check which controls come back when you load it again.

Next: [Tutorial 6: Modern modules, tone and ducking](06-modern-tone-ducking.md).
