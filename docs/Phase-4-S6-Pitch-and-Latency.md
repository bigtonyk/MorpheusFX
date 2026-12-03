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

- **In-house two-head shifter** (the project's own, AGPLv3) - Chosen. No dependency, latency
  is a constant of its own design, and it fits D2 with room to spare. Its quality is the one
  thing a listening comparison has to judge - see §5.
- **Rubber Band** (GPLv2-or-later / commercial) - Refused. The only route this project would
  take for a shipping plugin is the commercial licence, and resting the build on a reading of
  AGPLv3 §13 is not a licence decision a module should force.
- **SoundTouch** (LGPL v2.1) - Refused. Vendoring it adds the relinking obligations LGPL puts
  on a distributed binary, and its time-domain approach is the one this record can write
  itself.
- **signalsmith-stretch** (MIT) - Allowed, not chosen. It is the challenger: the only
  candidate whose licence and reported-latency model both pass, and the one to compare against
  in the listening test if the in-house shifter disappoints.
- **zplane élastique, Dirac** (proprietary) - Refused. No unreviewed dependency or licence
  (Phase 4's constraints), and a per-module fee for a morphing delay.

**The module.** Two read heads on one delay line, both advancing at the shift ratio
`r = 2^(semitones/12)`, offset by a window `W`, crossfaded with a raised cosine over their
overlap so the wrap is masked. One head pair shared by both channels: the same samples are read
at the same positions, so stereo coherence is exact by construction. That is deliberate - the
alternative, an independent head per channel, buys detune nobody asked for and costs the
coherence the DSP specification lists as a criterion.

At the default semitones of 0 the ratio is 1, the heads hold still at the centre of their span
(§2.2), and the path is a plain delay, which is why the module's own bypass can be exact
arithmetic rather than an approximation.

### 2.2 The latency model - the part this slice is really about

- **Latency `L = W = 50 ms`, and the sweep is centred on it.** A head's delay runs from
  `L - W` to `L + W`, 0 to 100 ms, and its window is a raised cosine whose period is
  `2W / |r - 1|` of output time. The gain is largest halfway through a head's sweep and 0 at
  both of its ends, so the delay the shifted signal really lives at is the centre of the span,
  not either of its edges: the window-weighted mean is exactly `L`, for a shift up and for a
  shift down alike. The span is `2W` from half a semitone outwards and shrinks in proportion to
  the deviation below that, which is what puts both heads on the centre at a ratio of exactly
  1: unity is an exact delay rather than a comb of two copies `W` apart, and the sweep's period
  settles at `2W / 0.0293` rather than growing without bound as the shift approaches nothing.
  Measured in frames, `L` is 2205 at 44.1 kHz, 2400 at 48, 4800 at 96 and 9600 at 192, and 50
  ms is a whole number of frames at every one of those rates, so the unity case is an exact
  delay with no interpolation between it and the dry.
- **The line is `L + W = 100 ms`.** At `+12` the ratio is 2, so a head takes in `2W` of input
  per `W` of output and its delay falls by `W`; a whole window moves it `2W`, which is the span
  it needs, and that span is all the line has to hold. The low edge is delay 0, reached only at
  the instant that head's gain is 0, so the line's own one-sample clamp is never used.
- **Why the earlier draft of this paragraph was wrong, and why the fix is the span rather than
  the figure.** The draft hung the span off `L` and upwards, `L` to `L + 2W`, and reported `L`.
  That number was the earliest arrival, while the window weighted the signal to a mean of
  `L + W`; the dry it delayed by `L` therefore sat a whole `W` ahead of the wet's centre, the
  slapback the next bullet refuses, only in the other direction. Reporting `L + W` instead
  would put the dry where the wet is, but describes the same geometry at twice the delay and
  one and a half times the buffer. Centring the span on `L` costs neither: the mean is the
  reported figure, the dry sits at the centre of the wet's arrivals, and the line is shorter
  than the draft's. The wet does still arrive up to `W` either side of the dry. That is the
  module's dry/wet sound rather than an error in the number - at a small shift it is a slow
  chorus around the dry, and at a large one the two are different pitches and their offset is
  not a comb.
- **At ratio 1 the span is 0 and both heads read `L`.** The two windows still sum to 1, so the
  module is an exact `L` delay - the check measures a difference of 0 against the input delayed
  by 2400 frames - and the reported latency is `L` at every engaged setting, whichever way
  semitones crosses 0.
- **Latency is engaged, not constant.** Level 0 is a true bypass: no reads, no writes, nothing
  added, and 0 frames reported. Level above 0 is `L`, and the dry signal the final mix uses is
  delayed by the same `L`, which is where the wet's arrivals are centred - a mix of dry against
  a wet whose mean is 50 ms later would be a slapback, not a mix. Both of those are the
  module's outputs: shifted, and delayed dry.
- **The delay paths hear a blend, not the raw input.** What they read is
  `(1 - level) * delayed dry + shifted`, so 0 hands them the input exactly as it arrived - which
  is what keeps an untouched patch bit-identical - and 1 hands them the shifted signal alone.
  The module's own output is already scaled by the level, so the two weights sum to 1 and a
  level of 0.5 at a shift of 0 is the same signal as a level of 1: the crossfade decides how
  much of the shift the echoes hear, not whether they hear anything. It is equal-gain rather
  than equal-power, so a partial level over decorrelated content sits about 3 dB down; that is
  the shape an amount control wants, and it is a property of the signal rather than a figure a
  check reads.
- **Returning to 0 clears the state once and disengages the latency.** The line and the head
  phases are cleared on the way down, as the reverb clears its tail, so turning pitch back up
  cannot replay a tail from before the drop: a bypassed module renders nothing stale and adds
  nothing. The line stays allocated and prepared - nothing is freed on the audio thread - and
  only its contents are dropped. The reported latency returns to 0 by the same `AsyncUpdater`
  path, one ramp later: the level is an id like any other, so its 20 ms ramp has to reach 0
  before the module is bypassed. A patch that drops the level therefore keeps exactly the 0
  frames an untouched patch reports, 20 ms and one block after the drop.
- **The adapter reports `L`, and only when it changes.** `processBlock` is not allowed to call
  `setLatencySamples`; the adapter notices the engine's figure changed, hands it to an
  `AsyncUpdater`, and the message thread calls `setLatencySamples` and
  `updateHostDisplay(...withLatencyChanged(true))`. A block late is the cost of the correct
  thread. `prepareToPlay` publishes the figure directly, since it is already the host's setup
  call, and it runs the configurations into the engine before `create()`: a project that opens
  with pitch engaged is prepared at its own level, so the figure published there is the
  patch's. The old order prepared the targets the engine happened to hold, which after a state
  load are still the defaults - the state writes the parameters and the configurations and
  leaves the engine for the next block.
- **The cost, stated.** The first time a project engages pitch, the host shifts its track by
  `L`; a project that never engages it keeps the 0 frames it has today. The alternative -
  report `L` permanently as soon as the module exists - is refused because the preflight called
  that a visible change to every existing project, and because it would make the plugin lie
  about a patch that is not using the module.
- **Morphing the pitch level is a parameter curve.** Level is a per-end parameter, so a
  morph from an end without pitch to one with it ramps the level off 0, and the module becomes
  engaged on the first block the ramped level is above it. Within one graph the reported latency
  changes once, at the start of that morph, not per block. A topology crossfade can now disagree
  with itself here: since S12a a set gates the chain, so one graph may carry the shifter and the
  other not. S12b aligns the shorter graph and reports the larger figure for the fade's length
  (`Phase-4-S12-Runtime-Topology-Changes.md`), so the pair sounds with one compensation and
  the incoming figure is published at the end.

### 2.3 What it costs

- **Ids.** `PitchSemitones` (per end, -12 .. +12 semitones, default 0) and `PitchLevel` (per
  end, 0 .. 1, default 0 = bypass). Two ids, so **four host parameters: 61 to 65**, and the
  state grows by **154** bytes to **3057** - 38.5 a parameter rather than the 160 bytes and
  3063 this paragraph predicted from S5b's average of 40, because that average was four ids of
  different ranges and not a per-id constant.
- **Schema.** Version 7, with a version-6 document loading at level 0 - the only pitch a build
  without the ids could have played.
- **Module.** `ModuleType::Pitch = 7`, `Count = 8`. `validateTopology` gains no rule: the
  shifter needs no delay path and no cross-feed, so a graph may consist of it alone.
- **Editor.**   The Modern strip's two rows of five per end become two rows of **six**, because
  twelve rotaries across 620 pixels are about 100 pixels each, still wide enough for a label
  and a value. The window does not grow - still four rotary rows and the type row below them.
- **Memory, measured.** 153,632 bytes at 192 kHz stereo and 38,432 at 48 kHz stereo: one line
  of the span, `L + W` = 100 ms, plus the delay line's four guard frames, which the prediction
  of 153,600 and 38,400 did not count. One engine goes from 7,185,632 to 7,339,264 bytes of its
  8 MiB, leaving **1,049,344**; a transition from 14,371,264 to 14,678,528 of 16 MiB, leaving
  2,098,688. The prediction was under by exactly the guards' 32 bytes; S5b's missed the other
  way, charging four lines of the longest length.
- **CPU.** Two interpolated reads and one crossfade add per frame per channel, about 20
  operations; measured with the rest rather than estimated here.

## 3. What S6 must not change, and how it proves it

- **An untouched patch stays bit-identical and reports 0.** A render at level 0 is compared
  with the same patch's render before the ids existed, and the adapter's reported latency is
  read back as 0. A bypassed module that still buffered would fail both.
- **The other modules keep their placement and their numbers.** The existing delay, tap,
  filter and reverb checks all run unchanged; the state figure moves by exactly the two ids'
  154 bytes and nothing else.
- **The shifter's latency is measured, not asserted.** Three things are read off the signal:
  the delayed dry's impulse arrives at exactly the reported frames (2205 and 4800 at 44.1 and
  96 kHz); at the peak of its window the module's output is the input from `L` ago, which the
  check compares against a tone delayed by 2400 frames at 48 kHz and finds a difference of 0;
  and an impulse's arrivals stay inside the span, so the wet never leaves `L +/- W`. A tone's
  *phase* is not a probe for the mean, which this slice learned by trying it: the output is two
  copies at delays either side of `L`, and their phases add as vectors rather than as numbers,
  so the phase of the mix is not the mean of the two delays. The mean is `L` because the window
  weights the span symmetrically, and that is a property of the schedule the checks above pin
  down rather than a figure to be read off a tone.
- **The ratio is measured on the signal.** A sine at a known frequency through a known interval
  reads the shifted frequency, for one interval up and one down, and a stereo pair of identical
  sines stays coherent (the two channels' outputs agree to the last denormal).

## 4. Order of work

1. **Core - done.** `PitchShifter` next to `ReverbNetwork`: its own line, `setSemitones`,
   `setLevel`, `processFrame`, a prepared latency query and a buffer-bytes query, with the
   engine owning nothing of it but the call.
2. **Engine pass - done.** The module runs first, over the block, before the delay paths read
   their input; its delayed dry replaces the engine's dry copy for the final mix; its latency
   is the engine's latency. §6 carries both steps' figures.
3. **Ids, module type, schema - done.** Two parameter ids, `ModuleType::Pitch`, preset version
   7 with the version-6 translation.
4. **Adapter - done.** The `AsyncUpdater` latency path, `setLatencySamples` in `prepareToPlay`
   for the prepared case, the two Modern rotaries per end and the strip's six-per-row layout -
   the editor half arrived early, with step 3's ids.
5. **Checks and numbers - done.** `DelayTest` cases, `HostCheck`'s parameter/state/latency
   readout, `PresetCheck`'s version-6 load, `ProgramCheck`'s two controls and the engine's
   latency, and the measured memory figure, which §2.3 carries.

## 5. Open

1. **The listening comparison is a person's job, and its setup is written down.**
   `Phase-4-S6-Listening.md` holds it: the sources to bring (§2), the seven settings worth
   comparing (§4), one frozen patch to play them through (§5), the rig that renders both
   shifters at the same setting, level and time origin (§3), and the sheet the answer is
   written on (§7), with §9 saying what each answer commits to. D5 asks for behaviour on drums
   and speech, and no check this project can run answers it. The in-house shifter ships as D6's
   reverb did: in-house by default, with the MIT candidate (`signalsmith-stretch`) recorded as
   the challenger if the comparison goes against it.
2. **Engaging pitch mid-stream moves the host's compensation by `L`.** A project that toggles it
   on and off sees the track move each time. That is the price of not imposing latency on
   everyone; if it turns out to be the wrong trade, the alternative is in §2.2 and costs every
   project the same `L`. It also costs the dry: a bypassed module never writes its line and
   clears it on the way down, so for the first `L` after engaging there is nothing under the
   read and the delayed dry is silence until the input reaches it. That follows from those two
   facts rather than from a measurement, and it is the thing to listen for under a morph, whose
   ramp leaves 0 while the line is still filling. A dry that faded across the engage would hide
   it, at the cost of the alignment §2.2 chose. The host learns of the move a ramp and a block
   after the level moves - the level's 20 ms and the `AsyncUpdater`'s block - so for those 20 ms
   the track is compensated for the figure it is leaving or joining rather than the one the
   audio has. A project loaded with pitch engaged does not go through that: `prepareToPlay`
   reports the patch's figure before the first block.
3. **Out of scope for this slice:** formant preservation, per-channel detune or a third head,
   and reversal. Each is a different module rather than another setting.
4. **No Classic program carries pitch**, per the DSP specification, so the factory table, the
   register bank and the Classic panel are untouched.

## 6. Verification

Writing this record changed no source, so nothing was rebuilt or re-run for it. The figures it
quoted then for the engine, the transition and the state were S5b's measurements, and the
memory and latency figures for the shifter were predictions - §2.3 now carries the measured
ones.

The latency model in §2.2 was re-derived on paper before any shifter code existed, and the
figures above are that derivation: `L` is the weighted mean of a centred span, which is 2205,
2400, 4800 and 9600 frames at the four rates.

The core module then landed: `src/Core/PitchShifter.{h,cpp}` and
`src/Tests/DelayTests/PitchShiftTest.cpp`, with `build/all_build.bat` clean and `DelayTest`
passing all 110 checks. At 48 kHz it measured: the ratio 1.9977 at +12, 0.5011 at -12 and
1.4972 at +7 on a 441 Hz tone, the 0.1 % shortfall at +12 being inside the estimator's
one-hertz bin; the delayed dry's impulse exactly at the reported frames at 44.1 and 96 kHz; the
module at the peak of its window matching the input delayed by 2400 frames with a difference of
0; an impulse's arrivals running 300..4500 frames of the 4800-frame span at +12 and 599..4201
at -12; the channels identical to the bit; level 0 adding nothing and leaving the input
untouched, with no stale tail on re-engagement, and half the level a quarter of the shifted
energy; the buffer 153,632 bytes at 192 kHz stereo; and
0 allocations over 64 blocks of processFrame(). The peak check found two things worth keeping:
the head phase has to accumulate in double - in single precision it landed about two samples
off `L` after one sweep - and a mix of two interpolated reads stays inside the input's own
range, measured at 0.9995 of full scale on noise at both ends of the shift.

The engine pass landed next: `src/Core/CoreEngine.{h,cpp}`, with five cases added to
`PitchShiftTest.cpp` and a sixth when the pass was reviewed, `build/all_build.bat` clean and
`DelayTest` passing all 116 checks. It measured: an untouched patch renders identically -
maximum difference 0 between the same patch shifted one way and the other, both at level 0,
which is the only comparison left once the module is in the tree - and reports 0 frames;
engaged, the same patch differs by 0.527 and reports 2400; the delayed dry leaves at exactly
2205, 2400 and 4800 frames at 44.1, 48 and 96 kHz; a 1 ms head reads 881 Hz from a 441 Hz tone
at +12 and 441 Hz at level 0, so the echoes are fed by the shifter rather than by the input;
half the level at a shift of 0 renders the same wet path, difference 0; 0 allocations over 64
blocks with the reverb running too; and `prepare(96000)` keeps 0.5 level and 7 semitones and
reports 4800, with `reset()` leaving a peak of 0. `ProgramCheck`, `PresetCheck`,
`RegisterCheck` and `HostCheck` are unchanged at 70, 59, 109 and 61 parameters / 2903 bytes.

Two things the pass settled. The latency figure is published rather than read out of the
module, because the module's level is the audio thread's state and the adapter's message
thread is the one that compares the figure: the engine stores it once per control block and
once in `prepare()`, which also gives `prepareToPlay` the prepared case before any block runs.
And the dry copy stayed where it was, once per chunk: an engaged module overwrites those
entries frame by frame with its delayed dry, so copying per control block just to skip the copy
while engaged bought a branch and five lines and changed nothing the checks could see.

The ids, the module type and the schema landed after that: `PitchSemitones` and `PitchLevel` as
ordinary parameters, `ModuleType::Pitch = 7`, preset version 7, `build/all_build.bat` clean and
`DelayTest` passing all 116 checks. It measured: 33 stable ids with complete metadata;
`HostCheck` at **65 parameters** with both new ids present on both ends at "0.00", and the
state at **3057 bytes** - 154 above 2903, correcting the 3063 §2.3 predicted, which is what
38.5 bytes a parameter looks like rather than S5b's average of 40; `PresetCheck` at 62 checks,
with a version-6 document loading the shifter at 0 semitones and level 0, both values
round-tripping through a current document, and a shift past 12 refused; `ProgramCheck`
unchanged at 70, every Modern id still having a control on both ends, now twelve rotaries a
side; and `RegisterCheck` at 109.

The step came out as a subtraction. Both ids are ordinary parameters, so the engine reads them
from the smoothers once per control block and the two atomics and four setters the engine pass
added are gone: the table's clamp and its 20 ms ramp are the whole contract, and `prepare()`
keeps playing the patch it reports through the same `getParameter`. That is also where the ramp
the engine pass promised came from - it could not have come from a bare atomic. Nothing in the
adapter had to carry the values either: `MorphController::publish` already writes every
parameter with an interpolation policy, so a morph between an end with pitch and one without
reaches the module on its own, and the version-6 translation is one line of `kModernIdVersion`
per id, because an absent id falls out at its default and both defaults are the bypass.

The strip's six-per-row layout came forward with the ids, because two ids a side would otherwise
have made three rows of five and squeezed the Classic panels out of the window, so step 4's
editor half was already done when its adapter half began.

The label fit is measured now, rather than left to a look. `ProgramCheck` finds each of the
twenty-four Modern labels through the strip's controls, measures its text in the font it is
drawn with and compares it to the cell, and the tightest is `B: Reverb Damping (Hz)` at 0.89 of
its font width against the 0.75 floor `prepareControl` sets. The floor is the threshold and not
full size, because shrinking is what the layout is built to do - the minimum scale exists so a
long name compresses instead of clipping - and the check reads it off the label, so raising it
or dropping it moves the threshold with it. What it catches is a cell about 19 % narrower or a
name about 19 % longer; setting `kModernPerRow` to 8 makes the same label read 0.71 and fails
the run. Not measured: whether 0.89 of its font width still reads well, which is a look at the
window and not a width.

The adapter's latency path and the end-to-end checks landed last: the `AsyncUpdater` in
`processBlock`, `setLatencySamples` from `prepareToPlay`, and one new check in each of
`HostCheck` and `ProgramCheck`. `HostCheck` measured `latency: 0 untouched, 2400 engaged, 0
released, 2400 prepared` - an untouched patch reports the 0 frames every project has today, an
engagement in flight reaches the host through the message thread, and a project that opens with
pitch engaged is told before the first block. `ProgramCheck` measured `A's Pitch at +12 reads
881.00 Hz and level 0 reads 441.00 Hz` against a 441 Hz input, with a Goertzel search over
80-1400 Hz that does not know which answer to expect, so a parameter that never reached the
module would read the input's own frequency. Neither the host figure nor the octave is a
parameter read-back: both come out of the two paths a player's sound takes.

One claim the record made a step earlier was wrong and is replaced. It said a project opening
with pitch engaged reports 0 frames through `prepareToPlay` and `L` one ramp later, on the
reasoning that the adapter writes its configurations after `prepare()` has snapped the
smoothers. That was true of the order then in the tree, and it is the bug the prepared case
existed to fix: the configurations now go in before `create()`, so `prepare()` reads the patch.
Restoring the old order makes `HostCheck` print `0 prepared MISMATCH`, so the check pins the
order rather than the state path that also has to work.

Still unmeasured: the block by which a running engagement is late. The check reads the settled
figure, not the gap between the level moving and the host hearing it.
