# Phase 4 S6 - The pitch listening comparison

S6's last open item, D5, asks whether the in-house two-head shifter holds up on drums and speech
against the MIT challenger, `signalsmith-stretch`. No check this project can run answers it:
every number the suite reports is about the signal's frequency, latency or level, and the
question is whether it sounds acceptable in a patch. That is a person's job, and §5 item 1 says
so.

A prepared session is already in `listening/D5`: the two sources, the seven settings rendered
through both shifters, an empty copy of §7's sheet with the pair numbers filled in, and the key
kept aside for after the rows are written. `listening/D5/README.md` is the run order, and
`listening/D5/sources/PROVENANCE.md` cites the public-domain recordings behind the material.

This record is the setup for that job and nothing else. It fixes the material to bring, the
settings worth comparing, one frozen patch, a rig that renders both shifters for the same
material at the same setting and level, and a sheet to write the answer on. It does not prefer
either shifter, and no figure below is an argument for one of them. The verdict is the next
commit's, in the person's words, with its own measured figures.

## 1. The question being asked

- **What counts as holding up.** A patch that uses the shifter has to be one a player would
  leave switched on: no artefact that reads as a defect at the settings a patch uses, on drums
  or on speech, in either direction.
- **What the comparison is not.** It is not a null test, a spectral difference or a preference
  score against a fixed scale. Those say how different two outputs are; D5 asks whether either
  one is good enough to ship, which is a judgement about musical material.
- **The decision rule, stated without a verdict.** If the in-house shifter is preferred, or is
  indistinguishable, on both sources across the settings below, it ships as D6's in-house reverb
  did and §5 item 1 closes with the person's notes. If the challenger is preferred on drums or
  speech at a setting a patch uses, the module is replaced behind the same two parameters and
  this slice's latency and memory figures are re-measured for the vendor's implementation. §9
  says what each outcome commits to.

## 2. The material

Two sources, both short:

| Source | What it has to have | What it should not be |
|---|---|---|
| Drums | A real kit or a sampled loop, 5-15 s | A single one-shot or a synth sequence |
| Speech | One or two spoken sentences, 5-15 s | Time-stretched or pitch-corrected |

- **Drums.** Kick, snare and hi-hats, their transients intact and no noise stripped out;
  nothing already pitch-processed.
- **Speech.** A natural pace and some sustained vowels; not heavily compressed, not a whisper.

48 kHz, mono or stereo, at an ordinary level with no clipping. The rig copies the dry file into
its output folder, so a render can always be traced back to what went into it. A pure tone is
not material here: it answers a different question, the one §3 records having asked once.

## 3. The rig

`MorphFXShiftCompare` does the mechanical part: one dry file, both shifters, the same settings,
matched level and a common time origin. It is a listening tool rather than a check, so it is not
part of `all_build.bat` and it is off by default - with the option off, the plugin and every
check fetch and compile nothing third-party.

```
cmake -S adapter -B build/adapter -DMORPHFX_LISTENING_RIG=ON
cmake --build build/adapter --target MorphFXShiftCompare
```

Turning it on fetches `signalsmith-stretch` 1.4.0 (MIT) at a pinned tag and its
`signalsmith-linear` dependency; nothing from either reaches the plugin. Then:

```
build/adapter/MorphFXShiftCompare_artefacts/Debug/MorphFXShiftCompare.exe <dry.wav> \
    --out <dir> [--blind]
```

It writes:

| Path | What it holds |
|---|---|
| `input.wav` | The dry file as the rig read it |
| `ab/inhouse_<setting>st.wav` | The in-house module alone |
| `ab/signalsmith_<setting>st.wav` | The challenger alone |
| `blind/` | The same pairs with the labels withheld |

- **In the `ab/` pair.** The in-house module at level 1, wet only; the challenger at the same
  transposition, with no tonality limit.
- **In `blind/`.** `pairNN_A.wav` and `pairNN_B.wav` for each pair, and `key.csv`, their key.

**What it matches.** The semitone setting; the level, by a static gain from each render's middle
RMS, printed in dB; the file length, both the dry file's; and the time origin - the in-house
render is trimmed by its 2400-frame `L`, the challenger is aligned by the library's own output
seek and is not trimmed at all.

**What it does not.** It does not match loudness by a model, only level by RMS. It does not
render the patch: the A/B files are the shifter alone, so nothing in them masks or exaggerates
what is being judged, and the in-context listen is played from §5 in the plugin or the
standalone. It uses the first two channels of a multichannel file and does not resample.

**How it was checked, once.** When the rig was written it rendered a 441 Hz tone through both
shifters and read the strongest frequency off each render, which is how a transpose is told from
a time-stretch or from a dry copy passed through. That check is not in the tool - it is the
author's verification rather than something the comparison needs - but its numbers are why the
files below can be trusted. Measured on the tone alone at 48 kHz, a Hann window over two seconds
and a 0.05 Hz grid, so a peak sits where it really is:

| Setting | In-house peak | Challenger peak | Ratio says |
|---|---|---|---|
| 0 st | 441.00 (+0.0 ct) | 441.00 (+0.0 ct) | 441.000 |
| +3 st | 524.24 (-0.7 ct) | 525.74 (+4.3 ct) | 524.440 |
| +7 st | 660.25 (-1.3 ct) | 660.80 (+0.1 ct) | 660.753 |
| +12 st | 881.00 (-2.0 ct) | 883.00 (+2.0 ct) | 882.000 |
| -3 st | 370.99 (+0.7 ct) | 370.74 (-0.5 ct) | 370.835 |
| -7 st | 294.68 (+2.1 ct) | 294.23 (-0.6 ct) | 294.332 |
| -12 st | 221.00 (+3.9 ct) | 221.55 (+8.2 ct) | 220.500 |

Every row is a tone, not a verdict. Both columns land within 9 cents of the ratio, and neither
shifter puts anything above -30 dB of its peak within 20 Hz of the carrier - with one honest
exception, the challenger at -12 st, where ten bins reach -29.2 dB, which is the skirt of the
window itself (a Hann window's own first sidelobe is -31.5 dB).

**Why the numbers changed.** An earlier version of this section read the in-house `-7` peak as
288 Hz and explained it as the two-head crossfade spreading a steady tone into sidebands. That
was the instrument, not the shifter. The check rendered a click train beside the tone, and a
click train puts a line at every multiple of 2 Hz; an un-windowed 1 Hz Goertzel grid then ranks
one of those lines above the shifted tone, because the tone sits between bins and loses to
scalloping while the comb line lands on one. Measured again on the tone alone, the peak is
294.68 Hz, and measured again on the rig's own `-7` file with a window, it is 294.83 with 288
32.6 dB down. Sweeping the setting in half-semitone steps puts the peak back on the ratio at
every point (-8: 278.16 against 277.81, -7.5: 286.30 against 285.95, -6.5: 303.26 against
302.96, -6: 312.13 against 311.83), which is what a transpose does and what a fixed mistuning
would not. The 288 Hz was the measurement's, not the shifter's. The tone is at 294.68, and
the paragraph below says what its +2.0 cents is; the check is no longer in the tool.

**What a fine sweep found.** Seven rows cannot separate a mistuned ratio from a tone-dependent
artefact, so the same check was run in quarter-semitone steps, 97 settings from -12 to +12 st,
on the same tone and in the same window. Every one of them follows a single rule: the realised
deviation from unity is 0.99773 of the requested deviation - +3.92 ct at -12 st, +2.30 at -8,
+1.95 at -7, +1.02 at -4, 0.00 at unity, -1.15 at +6, -1.96 at +12. It is one number rather than
a scatter, it is the same at 48 and at 96 kHz and for a second tone an octave up, and a
double-precision reference of the same delay schedule reproduces it exactly, so neither the
module's float path nor the instrument accounts for it.

What the fraction is not is an error in the ratio. Feed tones that are whole multiples of 20 Hz,
the spacing the heads' 50 ms offset creates, and the deviation is zero at every setting: 60,
200, 500 and 1000 Hz all measure the ratio to within 0.03 ct. A 441 Hz tone sits 18 degrees
off a comb tooth and gets the shortfall above. Tones at half a tooth (330, 510 Hz) put the two
copies in antiphase where the crossfade blends them, and there the blend cancels and the
measurement degenerates rather than the shifter. What is left is the crossfade itself: two
copies 50 ms apart, blended by gains that sum to one, so the blend's phase walks across that
50 ms difference once per sweep.

At -12 st that walk is several cents deep. The tone's period inside a sweep wandered between
216.91 and 217.63 samples against the ratio's own 217.69 - a swing of about six cents at the
sweep's rate, five times a second there. A held note is therefore the material that shows this:
the ratio is exact, and what a listener hears is a slow waver whose depth depends on where the
note's partials sit against the comb. §6 asks for that listen; which frequencies it lands on
and how to place a patch around them are in `Phase-4-S6-Pitch-Patch-Notes.md`.

## 4. The settings worth comparing

- **0 st**: Transparency. Both should come back as the dry file; the in-house module is a plain
  `L` delay at unity, so anything audible is colour the patch did not ask for.
- **+3 / -3 st**: The everyday range. Formants and sibilants on speech, detune and chorus
  character on drums.
- **+7 / -7 st**: A fifth - the widest shift a musical patch is likely to use. The sweep's
  crossfade rate becomes audible on sustained material.
- **+12 / -12 st**: The octave, the least forgiving. On drums, transients split into two
  arrivals; on speech, strong formant shift and robotisation.

Work both directions. A shifter can be right upward and wrong downward, because the sweep runs
the other way and reads the line from the other end.

## 5. The patch

One frozen patch, the wet path alone, so what leaves the plugin is what the shifter gave the
delay paths with nothing there to mask or exaggerate it:

| Control | Setting |
|---|---|
| A: Pitch (st) | the setting under test |
| A: Pitch Level | 1.00 |
| Mix | 1.00 |
| Delay A, Delay B | 1.00 ms |
| Feedback A, Feedback B, Cross Feedback | 0 |
| LFO Depth, LFO 2 Depth | 0 |
| Filter Cutoff | 20 kHz |
| Tap Level, Reverb Level | 0 |
| Morph Position | 0 (the A end) |

Everything else stays at its default. This table is the patch: it is set by hand in the plugin
or the standalone, and it is the one sound the in-context listen judges. The rig's files hold
the shifter alone at each setting in §4, which is what the A/B decides.

## 6. How to listen

- One setting at a time. Play A, then B over the same stretch of material, then A again. Use the
  blind pairs for the settings that matter and keep `key.csv` closed until the row is written.
- Set the monitor level once and leave it. The files are matched by RMS, not by a loudness
  model, so a file that sounds louder is telling you something about the shifter, not the rig.
- On drums: listen for a kick that arrives twice, a snare whose body splits, hats that turn into
  hiss or ring metallically, and level pumping at the sweep rate.
- On speech: listen for the formants moving with the pitch (chipmunk, giant), doubling or
  flanging on vowels, roughness on sibilants, and a pitch that wavers on a sustained vowel.
- On both: whether the pitch is the one that was asked for, and whether anything clicks when the
  sweep wraps. Listen across at least two sweep periods - a single second can fall on the clean
  part of a sweep - and on material with and without transients.
- On a held note: a sustained vowel, a single held synth note, or a drone, at +/-7 and +/-12 st.
  §3's fine sweep found a slow waver on sustained tones - up to about six cents, at the sweep's
  own rate of a few times a second - because the crossfade blends two copies 50 ms apart. Judge
  whether it reads as chorus, as roughness, or as nothing on the material a patch would use, and
  write it in the artefacts column. The worst case is a note sitting against the comb (§3), so
  try more than one pitch rather than one held note.
- If a file sounds late, say so rather than compensating: the alignment is by each
  implementation's own reported latency, so a fixed offset is a finding about that report.

## 7. The sheet

| Source | Setting | Preferred | Confidence | Artefacts heard |
|---|---|---|---|---|
| Drums | 0 / ±3 / ±7 / ±12 | | | |
| Speech | 0 / ±3 / ±7 / ±12 | | | |

"Preferred" is in-house, challenger, or neither; "confidence" is sure, leaning or a guess. Then
two sentences, written by the person, not a number: would this be a patch you would leave
switched on, and on drums and speech separately, is the challenger's difference worth a
dependency?

## 8. What the rig does not settle

- The level match is RMS, so a large printed gain means the two needed different amounts of it,
  which is worth noting in the row rather than reading as a rig artefact.
- The shared time origin is each implementation's own latency report, not a cross-correlation. A
  wrong report stays wrong in the files.
- The challenger's final 30 ms is computed from a zero-padded input by its own recipe; the
  in-house render's final 2400 frames are silence, because its aligned output is `L` shorter and
  padded back to the dry length.
- The patch is heard by playing it, not from a file, and only the in-house shifter is in the
  plugin: auditioning the challenger in context would mean wiring it in first, which is the
  decision this record is meant to inform.

## 9. What each answer commits to

- **The in-house shifter holds.** §5 item 1 closes with the sources, settings and notes;
  nothing is vendored; the module, its parameters, its reported latency and its memory figure
  all stay as they are.
- **The challenger wins on drums or speech.** `signalsmith-stretch` (MIT, reviewed as allowed)
  takes the module's place behind the same `PitchSemitones` and `PitchLevel` ids, the latency it
  reports becomes the figure the adapter publishes - which changes §2.2's `L` and the prepared
  case - and its memory is measured and recorded before anything is committed. The listening rig
  stays in the tree as the evidence, off by default as it is now.
