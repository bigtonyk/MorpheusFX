# Phase 4 S6 - Pitch processing and reported latency

S6 is task 4, "add pitch processing with explicit latency reporting". D5 leaves the algorithm
unchosen on purpose and names the criteria a candidate has to meet; this record is that
evaluation and the decision that follows it. Two things ship: an in-house shifter as
`ModuleType::Pitch`, and the adapter's first latency path, because a plugin that reports 0
frames today and starts buffering must tell the host.

## 1. What exists already

- **The chain has a place for it.** Per sample the engine copies the input to its dry buffer,
  runs the two delay paths with cross-feedback and the tap structure, filters the wet signal,
  sends it through the reverb, and mixes dry against wet at the end. The input is the only
  point before any of that, and the only point where a shifter's output can feed the echoes.
- **`ModuleType` has seven entries**, `DelayA` to `Reverb`. Pitch would be the eighth.
- **Latency is 0 and reported nowhere.** `setLatencySamples` appears in no adapter file, which
  the preflight's §2.5 records as correct today and as the fact that governs this decision: a
  module that buffers changes the host's delay compensation, and that is a visible change to
  every project that uses the plugin.
- **Every slice so far has kept an untouched patch identical.** S1's damping, S2's tap and
  S5b's reverb each default to a bypass that renders the sound the engine produced before the
  module existed. Pitch has to hold that line too, and latency is where it is hardest: a
  bypassed module that still buffers is not a bypass.

## 2. Decision A - the shifter is in-house: two heads on one delay line

### 2.1 The candidates, against D5's criteria

D5 asks for a permissive licence, latency the adapter can report, CPU inside D2, and behaviour
on drums and speech rather than on tones.

| Candidate | Licence | Why it is or is not taken |
|-----------|---------|---------------------------|
| In-house two-head shifter | project's own (AGPLv3) | Chosen. No dependency, latency is a constant of its own design, and it fits D2 with room to spare. Its quality is the one thing a listening comparison has to judge - see §5. |
| Rubber Band | GPLv2-or-later / commercial | Refused. The only route this project would take for a shipping plugin is the commercial licence, and resting the build on a reading of AGPLv3 §13 is not a licence decision a module should force. |
| SoundTouch | LGPL v2.1 | Refused. Vendoring it adds the relinking obligations LGPL puts on a distributed binary, and its time-domain approach is the one this record can write itself. |
| signalsmith-stretch | MIT | Allowed, not chosen. It is the challenger: the only candidate whose licence and reported-latency model both pass, and the one to compare against in the listening test if the in-house shifter disappoints. |
| zplane élastique, Dirac | proprietary | Refused. No unreviewed dependency or licence (Phase 4's constraints), and a per-module fee for a morphing delay. |

**The module.** Two read heads on one delay line, both advancing at the shift ratio
`r = 2^(semitones/12)`, offset by a window `W`, crossfaded with a raised cosine over their
overlap so the wrap is masked. One head pair shared by both channels: the same samples are read
at the same positions, so stereo coherence is exact by construction. That is deliberate - the
alternative, an independent head per channel, buys detune nobody asked for and costs the
coherence the DSP specification lists as a criterion.

At the default semitones of 0 the ratio is 1 and the heads move at unity, which is why the
module's own bypass can be exact arithmetic rather than an approximation (§2.2).

### 2.2 The latency model - the part this slice is really about

- **Latency `L = W = 50 ms`**, and the line is `L + 2W = 150 ms` long: at `+12` the ratio is
  2, so a head sweeps `2W` of input in `W` of output, and the buffer has to hold that beyond
  the minimum delay. Measured in frames, `L` is 2205 at 44.1 kHz, 2400 at 48, 4800 at 96 and
  9600 at 192.
- **Latency is engaged, not constant.** Level 0 is a true bypass: no reads, no writes, nothing
  added, and 0 frames reported. Level above 0 is `L`, and the dry signal the final mix uses is
  delayed by the same `L` - a mix of dry against 50 ms-late wet would be a slapback, not a mix.
  Both of those are the module's outputs: shifted, and delayed dry.
- **Returning to 0 clears the state once and disengages the latency.** The line and the head
  phases are cleared on the way down, as the reverb clears its tail, so turning pitch back up
  cannot replay a tail from before the drop: a bypassed module renders nothing stale and adds
  nothing. The line stays allocated and prepared - nothing is freed on the audio thread - and
  only its contents are dropped. The reported latency returns to 0 by the same `AsyncUpdater`
  path, one block later, so a patch that drops the level keeps exactly the 0 frames an
  untouched patch reports.
- **The adapter reports `L`, and only when it changes.** `processBlock` is not allowed to call
  `setLatencySamples`; the adapter notices the engine's figure changed, hands it to an
  `AsyncUpdater`, and the message thread calls `setLatencySamples` and
  `updateHostDisplay(...withLatencyChanged(true))`. A block late is the cost of the correct
  thread.
- **The cost, stated.** The first time a project engages pitch, the host shifts its track by
  `L`; a project that never engages it keeps the 0 frames it has today. The alternative -
  report `L` permanently as soon as the module exists - is refused because the preflight called
  that a visible change to every existing project, and because it would make the plugin lie
  about a patch that is not using the module.
- **Morphing is a parameter curve, not a graph change.** Level is a per-end parameter, so a
  morph from an end without pitch to one with it ramps the level off 0, and the module becomes
  engaged on the first block the ramped level is above it. The reported latency changes once,
  at the start of that morph, not per block. A topology crossfade cannot disagree with itself
  here: topology does not gate the chain today, so both engines of a transition are
  structurally identical.

### 2.3 What it costs

- **Ids.** `PitchSemitones` (per end, -12 .. +12 semitones, default 0) and `PitchLevel` (per
  end, 0 .. 1, default 0 = bypass). Two ids, so **four host parameters: 61 to 65**, and the
  state grows by 160 bytes to **3063**, on S5b's measured 40 bytes a parameter.
- **Schema.** Version 7, with a version-6 document loading at level 0 - the only pitch a build
  without the ids could have played.
- **Module.** `ModuleType::Pitch = 7`, `Count = 8`. `validateTopology` gains no rule: the
  shifter needs no delay path and no cross-feed, so a graph may consist of it alone.
- **Editor.**   The Modern strip's two rows of five per end become two rows of **six**, because
  twelve rotaries across 620 pixels are about 100 pixels each, still wide enough for a label
  and a value. The window does not grow - still four rotary rows and the type row below them.
- **Memory, predicted.** 150 ms at 192 kHz stereo is 230,400 bytes (28,800 frames x 2 x 4), and
  57,600 at 48 kHz. One engine goes from 7,185,632 to 7,416,032 bytes of its 8 MiB, leaving
  **972,576**; a transition from 14,371,264 to 14,832,064 of 16 MiB, leaving 1,945,152. The
  measured figure replaces this in §3.1 when the module is built, the way S5b's 273,536
  replaced its 325,632 prediction.
- **CPU.** Two interpolated reads and one crossfade add per frame per channel, about 20
  operations; measured with the rest rather than estimated here.

## 3. What S6 must not change, and how it proves it

- **An untouched patch stays bit-identical and reports 0.** A render at level 0 is compared
  with the same patch's render before the ids existed, and the adapter's reported latency is
  read back as 0. A bypassed module that still buffered would fail both.
- **The other modules keep their placement and their numbers.** The existing delay, tap,
  filter and reverb checks all run unchanged; the state figure moves by exactly the two ids'
  160 bytes and nothing else.
- **The shifter's latency is measured, not asserted.** An impulse through the engaged module
  at two sample rates reads the delay in frames, and the same impulse at level 0 reads 0.
- **The ratio is measured on the signal.** A sine at a known frequency through a known interval
  reads the shifted frequency, for one interval up and one down, and a stereo pair of identical
  sines stays coherent (the two channels' outputs agree to the last denormal).

## 4. Order of work

1. **Core.** `PitchShifter` next to `ReverbNetwork`: its own line, `setSemitones`, `setLevel`,
   `processFrame`, a prepared latency query and a buffer-bytes query, with the engine owning
   nothing of it but the call.
2. **Engine pass.** The module runs first, over the block, before the delay paths read their
   input; its delayed dry replaces the engine's dry copy for the final mix; its latency is the
   engine's latency.
3. **Ids, module type, schema.** Two parameter ids, `ModuleType::Pitch`, preset version 7 with
   the version-6 translation.
4. **Adapter.** The `AsyncUpdater` latency path, `setLatencySamples` in `prepareToPlay` for the
   prepared case, the two Modern rotaries per end and the strip's six-per-row layout.
5. **Checks and numbers.** `DelayTest` cases, `HostCheck`'s parameter/state/latency readout,
   `PresetCheck`'s version-6 load, `ProgramCheck`'s two controls and the engine's latency, then
   the measured memory figure into §3.1 and the completion notes.

## 5. Open

1. **The listening comparison is a person's job.** D5 asks for behaviour on drums and speech,
   and no check this project can run answers it. The in-house shifter ships as D6's reverb did:
   in-house by default, with the MIT candidate (`signalsmith-stretch`) recorded as the challenger
   if the comparison goes against it.
2. **Engaging pitch mid-stream moves the host's compensation by `L`.** A project that toggles it
   on and off sees the track move each time. That is the price of not imposing latency on
   everyone; if it turns out to be the wrong trade, the alternative is in §2.2 and costs every
   project the same `L`.
3. **Out of scope for this slice:** formant preservation, per-channel detune or a third head,
   and reversal. Each is a different module rather than another setting.
4. **No Classic program carries pitch**, per the DSP specification, so the factory table, the
   register bank and the Classic panel are untouched.

## 6. Verification

Nothing was built for this record: it changes no source, so nothing was rebuilt or re-run. The
figures it quotes for the engine, the transition and the state are S5b's measurements, and the
memory, latency and CPU figures for the shifter are predictions the slice replaces with
measurements when it lands.
