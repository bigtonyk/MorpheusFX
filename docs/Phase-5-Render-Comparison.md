# Phase 5 render comparison: the VST3 reference and its tolerance

Phase 5 task 11 compares VST3 and HaloLoop output for an identical engine state and input. The
HaloLoop half needs HaloLoop's source, which this repository does not contain (section 3 of
`Phase-5-Preflight.md`). This records the half that does not: a deterministic render from the
built VST3, the files a candidate needs, the conditions the comparison holds fixed, and the
tolerance a candidate is measured against. It assumes nothing about HaloLoop's callback,
buffers, block size, effect chain or interop, and it changes no engine or adapter code.

Recorded 2026-12-03 on the tree at `f618ff2` with this check added, on the same Debug build as
the other checks. The state document has since moved to schema version 11, which names its
shape and carries the morph's beat length; the state's glide is the same in that document,
since a beat count of 0 is the millisecond duration.

## 1. What was added

`adapter/Tests/RenderCheck.cpp`, built as the `MorphFXRenderCheck` console target. It loads the
built VST3 the way `MorphFXHostCheck` does, renders one fixed state with one fixed input, and
writes four files, plus a sweep reference (7.1):

| File | What it is |
| --- | --- |
| `morphfx-render-state.json` | the state, as a preset document (schema 11, beats included) |
| `morphfx-render-input.wav` | the input, float32, 48 kHz, stereo |
| `morphfx-render-vst3-state.bin` | the same state as a host stores it, the blob the VST3 applies |
| `morphfx-render-vst3.wav` | the reference output, the same format |
| `morphfx-render-sweep.wav` | the same state and input with Morph Position swept one value per block toward B (7.1) |

Slice 7.1's sweep moves Morph Position through the hosted parameter before each 512-frame
block (`MorphFXChecks::sweepPositionForBlock`: `(block + 1) / blocks`), so the sound travels
from near A to B rather than holding 0.5. `MorphFXStandaloneCheck` applies the same sweep to
the standalone player path and compares its output with `morphfx-render-sweep.wav` at the
stated tolerance. The sweep is not hash-pinned: the render check renders it twice and requires
two loads to agree, a finite and audible render with no latency, and a difference from the
fixed reference; the stored reference is the VST3 sweep the standalone is measured against.

The state blob was added by 2.3: `adapter/Tests/acceptance/` holds a copy of that blob and of
the input, and pluginval renders them against a reference WAV. pluginval's render of those two
files is bit-identical to `morphfx-render-vst3.wav` on this build, so the golden hash below and
that reference describe one sound.

2.4 added a second acceptance config, and the check writes its three files beside the four
above: `morphfx-render-modern-state.json`, `morphfx-render-modern-state.bin` and
`morphfx-render-modern.wav`. The patch is the same document with the second LFO moving a read
and the reverb network above its off level, so the second reference pins a sound the first
does not. Its `RESULT` line carries a `modern=` field beside the others.

2.5 and 2.6 pin that patch at 44.1 and 96 kHz. The check writes each rate's input
(`morphfx-render-input-44100.wav`, 132608 frames; `morphfx-render-input-96000.wav`, 288768)
and render (`morphfx-render-modern-44100.wav`, `morphfx-render-modern-96000.wav`) from the
same state blob, and the `RESULT` line carries `modern44100=` and `modern96000=`. A rate has
its own config and reference because a render at one rate is a different set of samples:
pluginval refuses a reference recorded at another rate rather than comparing it.

The command is:

```
MorphFXRenderCheck <path to MorphFX.vst3> <output directory> [candidate.wav]
```

Without a candidate the check renders, verifies itself and writes the three files. With one it
also measures that file against the render just made - a fresh render rather than a stored
reference, so a candidate is never compared with a different build's output by accident. The
exit status is 0 when every field of its `RESULT` line is ok (and a candidate is within
tolerance), 1 for a failed check, and 2 for a bad path or usage.

Four things are measured on every run, because the comparison rests on them:

- The state arrived. The plugin is given the state wrapped the way a host stores it, and the
  render with it must differ from the same binary's render at its own defaults. The default
  render is this check's guard only; a candidate is compared with the reference.
- The render is deterministic. Two independent loads of the binary, given the same state and
  input, are compared sample by sample and must be identical.
- The render is processed. The output must be finite, non-silent, and different from the input.
- The render is the reference. Its samples are hashed - FNV-1a 64 over the two channels'
  little-endian floats, one channel after the other - and compared with the pinned hash for the
  build configuration: `0xcc2ae1e4f9d1d82e` in Debug and `0xf8ac70a9954237e1` in Release. The
  original reference was `0xcf6591b260cd19ed`, the hash of
  `build/render-check/morphfx-render-vst3.wav` as this document recorded it on 2026-12-03 at
  `f618ff2`. That tree is the one before the routing mode existed, so the figure is a *Stereo*
  end's claim that it leaves every earlier patch alone, made a failing check (`reference=` in
  the `RESULT` line) rather than a note. The routine
  check run (`.github/workflows/checks.yml`) executes this check on every push, writing to the
  fixed directory `build/render-check`, so the pin cannot go stale unseen. It prints the CMake
  and compiler versions the build used beside the hash, so a mismatch is triaged from the log
  alone, and a failing run keeps that directory as the run's `render-check` artefact - the
  state, the input and the render - so the samples can be diffed rather than read as a number. The file itself is reproducible: today's build writes a byte-identical copy of it.

That hash is a fingerprint of the toolchain as much as of the sound: a float render depends on
the compiler, its version and its flags, on contraction and on how the optimiser reassociates
an expression, so a run after a compiler or flag change can differ while no engine behaviour
moved. A mismatch is therefore triaged as one of two things, in this order. If the commit under
test changed the compiler, the build flags or the CMake toolchain, or the runner's image moved,
the difference is a fingerprint change to record, not a routing regression to chase. If none of
those moved, the samples moved under the same code, and the check is reporting a behaviour
change.

The pin is therefore tied to the CI toolchain, not to the source alone. Both Windows workflows
build on `windows-2022` with the `Visual Studio 17 2022` generator and MSVC 19.44.35230.0
(toolset 14.44.35207). A local build with a newer compiler or CMake - for example Visual Studio
18 BuildTools with MSVC 19.50.35728.0 and CMake 4.2.3 - can give a different hash for the same
source with no engine change, so a mismatch from that toolchain is not a regression. CI does
not run a second render pin for local toolchains: the acceptance reference WAVs and
`NameLayer.txt` are pinned to the same CI toolchain, and a second toolchain would need its own
references. Move CI to a newer toolchain only as a deliberate reference change: keep the old
runner's reading as the baseline, then re-record the pin and acceptance references from the
baseline tree under the rule below.

For a toolchain or fingerprint change, the pin is re-recorded only from the baseline tree:
`f618ff2` for the original reference, or the reviewed sound-change commit after a deliberate
change. Never record it from the build under test; that would make the check compare a build
with itself and let a sound change pass. Re-recording means checking that tree out, building it
with the same compiler, flags and configurations as the run, rendering
`morphfx-render-state.json` with `morphfx-render-input.wav` through that build, and taking the
hash of the file it writes.

An intended sound change is the one exception, because `f618ff2` has the old sound. Use this
procedure:

1. Put the sound change in its own reviewed commit and state why the sound must change.
2. On the CI toolchain, check that the parent tree still matches the old pin and references.
3. On that same toolchain, record the new pin for both Debug and Release, the acceptance
   reference WAVs from the Debug build that `checks.yml` runs, and the `NameLayer.txt` values
   from the reviewed commit.
4. Record the old and new hashes and the reason in this document. That reviewed commit becomes
   the baseline tree for later toolchain changes. Never re-record a mismatch without a reviewed
   sound change.

The true-input envelope follower change in `4660329` was recorded this way on 2026-12-18. The
follower reads the sanitized input frame instead of the rendered left output read back from the
adapter's in-place input/output buffer. On the CI toolchain, the old pin `cf6591b260cd19ed`
became Debug `cc2ae1e4f9d1d82e` and Release `f8ac70a9954237e1`. The four acceptance reference
WAVs and the three moved `NameLayer.txt` values (Reflexion a, Sweep a, Bleen a) were recorded
from the same commit.

At this tree:

| Measurement | Value |
| --- | --- |
| state | 3864 bytes, document 2855 chars |
| latency | 0 samples |
| output | peak 0.126964 (-17.9 dBFS), rms 0.016790 (-35.5 dBFS) |
| two loads, same state and input | identical |
| the reference compared with itself | peak 0.000000, rms 0.000000, exit 0 |
| the samples, hashed, against the current Debug pin | `cc2ae1e4f9d1d82e`, identical |
| the samples, hashed, against the current Release pin | `f8ac70a9954237e1`, identical |
| the input compared as a candidate | peak 0.500000, rms 0.026254, exit 1 |

The last two rows are the comparison checked in both directions: it passes a copy of the
reference and refuses a file that is not it.

## 2. The conditions

A candidate is the same test only if it holds all of these.

| Condition | Value |
| --- | --- |
| Sample rate | 48000 Hz (the Modern patch also at 44100 and 96000 Hz) |
| Block size | 512 frames, 282 whole blocks |
| Length | 144384 frames (3.008 s), no short final block |
| Channels | 2, stereo |
| State | the document this run writes, applied to a fresh engine |
| Start | the engine cleared (the adapter's `reset()`) immediately before frame 0 |
| Latency | 0 samples; the shifter is at level 0 at both ends, so nothing is aligned |
| Tempo | the adapter's 65 bpm default: no playhead, so no division is re-resolved |
| MIDI, automation, bypass | none |
| Morph | position 0.5, curve 0.5, 500 ms, Power family, set once and never moved |

## 3. The input

One impulse of 0.5 on both channels at frame 0, then 250 ms of 0.1 sine - 1 kHz left and
1.5 kHz right, so a difference between the channels is visible - then silence to the end. The
impulse and the burst reach the delays, the feedback loop, the filter and the envelope; the
silence lets the tail and the envelope's release happen inside the render. It is written to
`morphfx-render-input.wav` rather than left as a formula, so a candidate's input is the same
file rather than the same description.

## 4. The state

The document is both what the reference plays and what a candidate applies: the reference is
not given a second, host-only state. Both ends name every Classic program parameter - the
table is `kSettings` in the check, and the JSON is the record of what the parameters actually
hold, after their own quantisation - and the Modern ids stay at their defaults, which is what
leaves the tap, the reverb and the shifter out of the signal path and the latency at zero.

The state engages both delay lines, self and cross feedback, the shared filter, the envelope
aimed at the cutoff, both LFOs, and a morph between two different ends. The document also
carries the matrix, the module sets and the morph's beat length, so a candidate needs nothing
but the file. `morph.beats` is 0, the count that means the milliseconds, so the glide here is
the 500 ms `morph.durationMs`; a candidate reading a version-9 document for this state gets the
same glide, because that is what 0 translates to. The adapter's project state also carries the
user register bank and the program index; neither reaches the signal path for a pair that comes
from no slot, so neither is part of this render.

## 5. The tolerance

A candidate passes when, over the whole render and every channel:

| Metric | Bound | In dBFS |
| --- | --- | --- |
| Peak absolute difference | 1e-5 | -100 |
| RMS difference | 1e-6 | -120 |
| Non-finite samples | none | - |

Both sides run the same core, so a difference can only come from how the same arithmetic was
evaluated - an FMA contraction, or a different association - and every gain in the reference is
below 0.9, so such a difference cannot grow without bound through the feedback. The bounds are
chosen on that reasoning rather than measured against another implementation; what this half can
measure is the floor, and two loads of one binary differ by exactly zero here. Every run prints
the figures it measured, so a near miss is visible before it becomes a failure.

## 6. What the tolerance does not cover

- The pitch shifter at level 0 is a bypass. A pitched render carries latency L and needs an
  alignment rule on both sides, so it is not part of this comparison.
- The tap and the reverb are at their off defaults, so neither is compared.
- The block cadence. Coefficient refreshes and parameter smoothing are per block, so a
  candidate rendered at another block size is a different test, not a failing one.
- Sample rate, for the comparison. Another rate rebuilds every coefficient, so a render is
  only compared with a reference recorded at its own rate: the Modern patch is pinned at 48,
  44.1 and 96 kHz, each with its own config and reference. The Stereo patch is still a floor at
  44.1 and 96 kHz: the check renders it, two loads have to agree, latency has to be 0, and peak
  and rms have to stay within 25% of the 48 kHz levels. See section 12 of
  `Plug-in-Followups.md`.
- Anything outside the plugin: host gain, resampling, dither, an integer file format, or a live
  device path. ASIO is task 12, and this render is offline.
- Automation, state recall and preset interchange, beyond the one Morph Position sweep 7.1
  adds to the render and standalone checks. The other checks own the rest; this compares one
  fixed state and that sweep.

## 7. The HaloLoop half

When HaloLoop's source is available (section 3 of `Phase-5-Preflight.md`), a candidate is:

1. apply `morphfx-render-state.json` through HaloLoop's own path into a fresh engine;
2. clear that engine the way the adapter's `reset()` does;
3. render `morphfx-render-input.wav` offline at 48 kHz stereo in 512-frame blocks;
4. write the result as a float32 48 kHz stereo WAV of the same length;
5. run `MorphFXRenderCheck` with that file as the candidate.

Nothing here fixes HaloLoop's callback, buffer ownership, threading or interop; those come from
that review.

## 8. What this settles

- The host-free half of task 11 exists and is reproducible: a state, an input, a reference and a
  tolerance, all produced by the shipped binary.
- The comparison itself has not been made. No HaloLoop render has been measured against this
  reference, so task 11 is open and its acceptance criterion - that the two outputs match within
  a defined tolerance - is not met by this document.
