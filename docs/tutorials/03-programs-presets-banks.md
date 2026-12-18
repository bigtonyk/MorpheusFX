# Tutorial 3: Programs, presets and banks

MorpheusFX stores sounds in four places: factory programs, per-end registers, a bank file and
preset files. This tutorial explains what each one is for and how to save and load your own
sounds.

**Time:** about 15 minutes. **You need:** a patch you want to keep. If you do not have one, use
the result of Tutorial 2.

## 1. Programs

The program box at the top left holds 18 factory rows: `Init`, `Slapback` and one row for each
of the sixteen factory presets. A row is one complete A/B pair.

1. Open the program box and pick a row. The sound glides from the current pair to the new pair
   over the morph Duration and Curve. If no audio has played yet, the row lands at once.
2. To rename a row, press the program box a second time. A name box opens with the current name
   selected. Type a new name and press Return, or press Escape to keep the old one. An empty
   name gives the row back its factory name.
3. If a saved document added a row after the 18 factory rows, put the keyboard focus on the
   program box and press Delete to end that extra row. The sound keeps playing; the row is
   only its name.

The window's program list can hold an extra document row. A VST3 host reads the 18 factory
rows once when it loads the plug-in, so the host's own preset menu does not show the extra row.
Pick the extra row in the MorpheusFX window.

## 2. Registers and the bank

Each end panel has its own **register** chooser and a **Store** button. A register slot holds
one complete end effect. There are 32 slots.

1. Open an end's register list. A slot that still holds the build's seed says `provisional`, an
   empty slot says `empty`, and a stored slot shows its two echo times.
2. Pick a slot to load it into that end at once.
3. Press **Store** to write the current end into the chosen slot and mark it as yours. **Store**
   is live only after a slot is chosen. A slot you never store keeps the preset it shipped with.
4. The whole bank is a file of its own, with the extension `.mfxb`. Press the bank name to type
   another name; a new name starts a new file. **Save bank** writes all 32 slots to
   `MorpheusFX Banks/<name>.mfxb` in your documents folder. **Load bank** reads it back. Pressing
   **Save bank** over an existing name replaces that bank and says `Replaced <name>.mfxb`.
5. The bank list beside the name shows banks you already saved. Pick a bank name to select it;
   press **Load bank** to read it.

A bank is not a preset. A bank holds 32 register slots with no end named. A preset is one A/B
pair. A register slot is also not a factory program row: the factory rows are this build's
working versions of the named presets, while the slots hold the sheet's effects, so they can
sound different on purpose.

## 3. Presets

A preset is a file with the extension `.mfxp`. It describes one A/B pair.

1. Press **Export** on the program row. Choose **Whole pair**, **End A only** or **End B only**.
   The dialog starts in `MorpheusFX Presets` in your documents folder with a matching name.
   Press Return to save. A name typed without `.mfxp` gets the extension.
2. Press **Import** to read a preset. A whole-pair file loads both ends. A one-end file asks
   which end to write it into; only that end changes, and the other end, Position and both
   durations stay as they were.
3. The **preset browser** sits under the program row. Its two arrows step through the presets
   in `MorpheusFX Presets` and wrap at either end. Press the preset name to load what it shows.
   The folder is read again on each step and after an export, so new files appear without a
   restart. Files the plug-in cannot read are left out.
4. **Search the library.** Press the preset name a second time. A box opens over it with the
   current search words. Type words and press Return to keep only presets whose name or tag
   holds every word. Use `#word` to match tags only, and `*` to show favourites only. No words
   show the whole folder again. While a search is on, the strip shows the words before the row
   name. Escape leaves the search as it was.
5. **Favourite a preset.** Press the preset name with the right mouse button to mark it with a
   star, and right-press it again to clear the mark. Tags and stars live in `Preset-Index.txt`
   beside the presets, so the preset file itself does not change.
6. **Two files** sits beside the browser. It loads two presets as the pair: the first file
   becomes end A and the second becomes end B. Each file plays the end that matches its saved
   position. Position, Curve, both durations, the sequencer and the Echo Gate stay as they are.
   While such a pair plays, the program box shows `Two files` instead of a row.
7. A whole-pair preset you save or import adds a row of its own to the window's program list,
   named after the file, after the 18 factory rows. Loading a factory program, using Two files,
   importing one end, Scrambling, using Near or loading another preset ends that row. Deletion
   works as described in section 1.

There is no delete button for presets. A preset is a file, so remove it in Explorer or Finder.

## What a preset carries, and what it does not

A preset carries the sound of the pair: both ends' Classic controls, the Modern controls, the
module sets, the matrix cells, routing and end trim, diffusion and loop settings, the Tap
Division, both morph durations, the sequencer's Step Division and pattern, the Echo Gate,
Reverse A and B, Ducking and Wet Tilt.

Some controls belong to the session or the performance, so a preset does not carry them:

- LFO Division, Tempo Source, Output Trim, Drift Depth and Drift Speed, Echo Swing, Tape Stop
  and the recorded gesture.
- Preview, Freeze, Mute, the snapshots A to D and the Live page's four assignable knobs.

The host project saves these session controls, learned MIDI CCs, the tempo and the saved
document row. The 32 register slots are not part of the host project: **Save bank** writes them
to a `.mfxb` file. The A/B compare slot is not saved in a project either, and loading a project
clears it. A project is the full session; a preset is the sound.

## Practice

1. Load a factory program and edit its end A.
2. Press **Store** into an empty register slot.
3. Save the bank with **Save bank**.
4. Export the pair as a whole preset.
5. Search the browser for the preset's first word, then mark it as a favourite.
6. Load the preset with **Two files** against a second preset and listen to the new pair.

Next: [Tutorial 4: Sequencer, tempo and snapshots](04-sequencer-tempo-snapshots.md).
