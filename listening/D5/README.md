# D5 - the pitch listening session

Everything needed to sit down and run D5 cold: two dry files, the seven settings rendered
through both shifters, an empty sheet with the pair numbers in it, and a key kept out of the
way. The question, the rules and what the answer commits to are in
`docs/Phase-4-S6-Listening.md`.

## What is here

| Path | What it is |
|---|---|
| `sources/drums.wav` | 6.86 s, 48 kHz mono, middle RMS -23 dBFS, peak -9.2 dBFS |
| `sources/speech.wav` | 7.85 s, 48 kHz mono, middle RMS -23 dBFS, peak -4.4 dBFS |
| `sources/PROVENANCE.md` | the two recordings, their licences and the cuts made from them |
| `drums-compare/ab/` | `inhouse_<setting>st.wav` and `signalsmith_<setting>st.wav`, labelled |
| `drums-compare/blind/` | `pairNN_A.wav` and `pairNN_B.wav`: the same renders, labels withheld |
| `speech-compare/` | the same two folders for speech |
| `keys/` | which of A or B is which, per pair. Do not open until the sheet is filled |
| `sheet.md` | §7's sheet, pair numbers in, answers blank |
| `*-render.log` | the rig's own output, including the gain it applied to each render |
| `fetch_sources.py` | downloads both recordings and writes the two sources |
| `wavfile.py` | the writer both scripts use, and the 16-bit reader `fetch_sources.py` uses |
| `make_sources.py` | an offline stand-in pair, written into `sources/standin/` |

Both sources sit at the same middle RMS, the window the rig matches renders on, so the session
stays at one level from source to source. Every file in `ab/` and `blind/` is the dry file's
length, at the same level and time origin; `ab/` differs from `blind/` in the file names only.

## Run it cold

1. Read §6 of the listening record for the listening rules, and §4 for what each setting puts
   under stress.
2. For each row of `sheet.md`: open the pair, play A, then B over the same stretch, then A
   again, and write Preferred, Confidence and the artefacts heard.
3. Only when every row is written, open `keys/drums-key.csv` and `keys/speech-key.csv`, add each
   pair's two labels, then write the two closing sentences.
4. Put the outcome in `docs/Phase-4-S6-Pitch-and-Latency.md` §5 item 1, under the
   commitment §9 names for it.

## The sources

§2 asks for a real kit or a sampled loop, and a naturally recorded voice. Both sources are real
recordings under public domain marks, fetched by `fetch_sources.py` and cited, with their
licences and the exact cuts, in `sources/PROVENANCE.md`:

- **Drums**: four bars at 140 BPM of "Drums 140 Bpm" by Flavio Concini (Public Domain Mark 1.0),
  6.86 s. Kick, snare and hats at performance density, transients and noise intact. The cut is
  faded 20 ms at the end, because the next bar's hit would otherwise be cut mid-ring.
- **Speech**: 7.85 s of the LibriVox reading of Aristotle's *Sophistical Refutations*, read by
  Geoffrey Edwards (public domain), taken between two pauses of half a second or more, so it
  begins and ends in silence rather than mid-word.

Nothing between the recordings and these files is time-stretched, pitch-shifted, gated or
compressed: they are cut, mixed to mono, resampled 44.1 kHz to 48 kHz with a 48-tap windowed
sinc and written at one level. `python listening/D5/fetch_sources.py` rebuilds both from the two
archive.org items - 3.6 MB whole plus two HTTP ranges from a 90 MB file.

`make_sources.py` remains for a machine with no network. It writes a synthesised stand-in pair
into `sources/standin/`, and nothing in the session renders from there, so running it cannot
overwrite the real sources.

After replacing a source, re-render:

```
build/adapter/MorphFXShiftCompare_artefacts/Debug/MorphFXShiftCompare.exe \
    listening/D5/sources/drums.wav --out listening/D5/drums-compare --blind
```

and the same with `speech.wav`. A re-run writes `key.csv` back into `blind/`; move it into
`keys/` again before the folder is handed on. The rig is built with
`-DMORPHFX_LISTENING_RIG=ON`; §3 of the listening record has the commands.

The renders are 32-bit float WAV, which the rig writes so the file format is never part of what
is compared. VLC, Reaper, Audacity and foobar2000 play them; Windows Media Player may not.

## Reading the logs

The render logs print the gain each file needed to reach the dry file's middle RMS: +1.08 to
+2.48 dB for the in-house renders on drums, +1.40 to +1.87 dB on speech, and never more than
0.33 dB for the challenger. §8 asks for a large gain to be written in the row rather than read
as a rig artefact; the in-house render needs it because the sweep's crossfade dips its middle
RMS, and on real drum material the gap between the two is wider than it was on the stand-in.

## Before the first row

- One set of monitors or headphones, one level, set before the first pair and left alone.
- The held-note check from §6 needs a held note, which no rig file is: play one through the §5
  patch in the plugin at ±7 and ±12 st too, and write what the waver reads as in the artefacts
  column of those rows. `docs/Phase-4-S6-Pitch-Patch-Notes.md` says where it lands and why.
