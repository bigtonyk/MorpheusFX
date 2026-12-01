# Where the two dry files come from

Two recordings made by other people, both under public domain marks on archive.org, cut here and
not altered in any other way. `fetch_sources.py` downloads them; `sources/raw/` keeps the
downloads and is git-ignored, so deleting it forces a fresh fetch.

## Drums - `sources/drums.wav`

- **"Drums 140 Bpm" by Flavio Concini**, 20.58 s, 44.1 kHz stereo, uploaded 2024-09-18.
- Item: <https://archive.org/details/drums-140-bpm_20240918>, file `Drums 140 bpm.wav`.
- Licence: **Public Domain Mark 1.0** - <https://creativecommons.org/publicdomain/mark/1.0/> -
  as set in the item's licence field. The mark states the work is free of known copyright
  restrictions; the uploader is credited as the creator.
- Cut: four bars at 140 BPM from the first hit (1.714 s a bar, 6.857 s), then a 20 ms
  raised-cosine fade at the end, because the fifth bar's hit would otherwise be cut mid-ring.
- Content: a band-energy count over the full take finds 24 kicks, 16 snares and 59 hats, so
  every element §2 asks for is in the excerpt, at the density of a played or sequenced beat.

## Speech - `sources/speech.wav`

- **Aristotle, *Sophistical Refutations***, W.A. Pickard-Cambridge's translation, read by
  **Geoffrey Edwards** for LibriVox; chapter 1 of the uncompressed version.
- Item: <https://archive.org/details/desophisticiselenchis>, file
  `desophisticiselenchis_01_aristotle_pdf557.wav`, 16-bit 44.1 kHz mono, 1043.6 s.
- Licence: **public domain** - LibriVox releases its recordings into the public domain, and this
  item carries the Public Domain Mark 1.0.
- Cut: 302.21 s to 310.06 s of the chapter, 7.85 s, bounded on both sides by pauses of 0.5 s or
  longer, with 20 ms of head pad and 100 ms of tail pad. The cut is a sentence boundary: the
  excerpt starts and ends in silence, never mid-word.

## What happens between the recording and the file

Mixed to mono, resampled 44.1 kHz -> 48 kHz with a 48-tap Kaiser-windowed sinc (measured on
tones: error against the ideal -83 dB at 1 kHz, -55 dB at 15 kHz, -35 dB at 19 kHz), and written
as 16-bit PCM at middle RMS -23 dBFS with a -1 dBFS ceiling. Nothing is time-stretched,
pitch-shifted, gated, compressed or denoised.

## What is not claimed

The drum item's metadata does not say whether a person played the take or a machine sequenced
it, and nothing here settles that. What is established is that it is drum audio with kick,
snare and hats, from another person's recording with its transients and noise intact, and that
it is not material this project synthesised. The speech is a person reading at a natural pace,
with the pauses, breaths and irregularity a recording has and a synthesiser does not.
