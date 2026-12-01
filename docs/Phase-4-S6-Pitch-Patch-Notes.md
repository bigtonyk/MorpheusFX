# Phase 4 S6 - What the pitch module does to a held note

For whoever sets patches. The fine sweep in `Phase-4-S6-Listening.md` §3 found two effects on
steady tones, and both come from how the module is built rather than from a fault in it: two
read heads 50 ms apart on one delay line, crossfaded by a raised-cosine pair of gains that sum
to one. This note says where those effects land in Hz, what a player hears, and how to place a
patch around them. It is not a listening verdict - the held-note item in §6 of that record is
still what says how much any of it matters.

## 1. The comb belongs to the note, not to the shift

Both heads read the same line at the same rate, 50 ms apart, so the two copies of a partial at
`f` Hz reach the crossfade `2*pi*f*0.05` radians apart. The shift does not enter that: the
lattice is set by the frequencies going in. Where the two gains meet - twice in every sweep -
that partial is at `|cos(pi*f*0.05)|` of its full level:

| Input partial | Phase between the copies | Level where the gains meet |
|---|---|---|
| `20k` Hz (20, 40, ... 220, 440, ...) | in phase | 1.0 - untouched |
| `20k + 5` Hz (a quarter tooth) | 90 degrees | 0.707, about -3 dB |
| `20k + 10` Hz (a half tooth: 10, 30, ... 110, 330, ...) | antiphase | 0 - cancelled |

Measured on tones at every setting in §4 of that record: a 441 Hz tone sits 18 degrees off a
tooth and reads up to +3.9 cents from the ratio at -12 st, with a waver of about six cents;
tones at 60, 200, 500 and 1000 Hz - all whole multiples of 20 Hz - read the ratio to within 0.03
cents at every setting; and tones at 330 and 510 Hz, both half a tooth, degenerate, which is
what a partial going away and coming back does to anything that expects a steady tone.

## 2. What a player hears

- **A waver, on partials between the teeth.** Up to a handful of cents, at the rate the sweep
  runs. The note is not the wrong note; it moves under itself, which is what a chorus does.
- **A drop-out, on partials at a half tooth.** Twice per sweep, by the gain law in §1, that
  partial goes and comes back. On a fundamental it reads as a hole in the note; on a high
  partial, as roughness or a metallic edge.
- **The rate.** One sweep is `0.1 s / |r - 1|`, so it is faster the wider the shift, and a
  little faster upward than downward at the same setting:

| Shift | Down | Up |
|---|---|---|
| 1 st | 0.56 Hz | 0.60 Hz |
| 3 st | 1.6 Hz | 1.9 Hz |
| 5 st | 2.5 Hz | 3.4 Hz |
| 7 st | 3.3 Hz | 5.0 Hz |
| 12 st | 5.0 Hz | 10.0 Hz |

  Below half a semitone the span shrinks with the shift, so the rate stops falling and settles
  at about 0.29 Hz - one sweep every 3.4 s, a slow chorus rather than a tremolo.
- **On transients, mostly not.** A drum hit or a pluck is over inside a sweep, so a patch built
  from transient material carries the comb as a slight metallic edge at most.

## 3. Where it lands musically

The teeth are 20 Hz apart whatever the note, which is most of an octave at 30 Hz and a third of
a semitone at 1 kHz.

- **Bass and low held notes are the exposed register.** 30, 50, 70, 90, 110 and 130 Hz are half
  teeth; 110 Hz is A2 exactly, so a held A2 has its fundamental cancelled twice a sweep. 20, 40,
  60, 80, 100 and 120 Hz are teeth and come through untouched.
- **Above about 500 Hz every sustained note has partials near half teeth**, because 20 Hz is
  then narrower than a semitone. There the result is shimmer and a metallic edge rather than a
  lost fundamental, which makes held pads and sustained strings as awkward as bass.
- **The shift cannot dodge it.** The lattice is on the input, so transposing a note does not
  move its partials off the teeth; only the material's own frequencies do.

## 4. Placing a patch around it

- Small shifts are safer: at 1-3 st the waver runs at 0.6-1.9 Hz and reads as chorus, and at
  12 st it runs at 5-10 Hz and reads as tremolo or roughness.
- Put pitch where transients dominate - drums, plucks, breath, speech - and be careful with
  drones, held bass, organ and long pad notes.
- Keep `Pitch Level` below 1 on sustained material: the note then arrives through the dry and
  delayed paths too, and the combed copy sits under it.
- Check a patch whose core is a held note against the held-note item in §6 of the listening
  record before keeping it. A waver that reads as chorus is a keeper; a hole in an A2 is not.

## 5. What this note does not say

- Nobody has listened to these files yet. The numbers are measurements of tones; the held-note
  listen is what turns them into a verdict, and it may find that the waver is inaudible on the
  material a patch actually uses.
- The dip depth in §1 is arithmetic from the gain law, not a measured envelope:
  `|cos(pi*f*0.05)|` follows from gains that sum to one and meet at mid-sweep.
- A note is not one partial. A mix behaves additively, but which dip a listener notices depends
  on the material and on the mask around it.
