# Phase 4 S12 - Runtime topology changes (decision)

The completion report leaves one task half open: `GraphCrossfade` is tested and measured and the
adapter never uses it, so no graph change happens while audio runs. This record decides what
that slice is - the trigger, what the host is told, what the checks pin - and nothing else. It
changes no source.

## 1. Why there was no caller

Everything the transition needs exists. `decideMorph()` returns `ParameterMorph` for two valid
equal sets and `TopologyCrossfade` for everything else, with `valid` saying whether the answer
is a real choice. `GraphCrossfade` builds, adopts, mixes and retires two graphs through a
two-slot pool without allocating on the audio thread. The dual mode measures 2.05-2.39 times one
graph across six Release runs, which is where `kDualGraphCostRatio`'s 2.4 comes from.

The adapter asked none of it then, for two reasons in the code:

- `PreparedGraph::configure()` stored the topology rather than interpreting it, and `CoreEngine`
  never read the mask: every module was prepared and processed. Two graphs with different sets
  therefore differed only through their configurations, so a crossfade would have been a label
  changing.
- Every end in every project was the same set, and until version 9 the preset document carried
no topology at all. S8's `RandomizedPatch` still draws one set for both ends, and the adapter
holds one `MorphController` with two configurations, so `decideMorph` would answer
`ParameterMorph` on any project that has not set two ends apart. S12a is what made that
expressible.

The gap was a document and an engine that could express a difference, not wiring.

## 2. The decision (D12)

**A graph change is a change of the set that should be playing, decided at one call site.** The
adapter gains `adoptGraphFor(position)`: compute the set the position names, compare it with the
running graph's, and ask the crossfade for a change when they differ. When the sets are equal
nothing changes - today's path writes values into the one graph. When they differ the adapter
calls `beginChange()`, which builds and publishes the wanted graph off the audio thread;
the next block adopts it with the mix at 0, so the graph already playing stays audible; the
fade is the timed move to 1.

The call site is reached wherever the position is set - `setPosition`, `morphTo`/`morphToA`/
`morphToB`, and a state or preset load - and, for a host automation write, from the per-block
`advance()` that adopts it. A program load, preset import or bank recall on its own is not a
trigger: it replaces values in one structure, so D9's rule already selects the parameter write
the adapter performs.

Three consequences of the class's protocol, which the call site honours rather than works
around:

- `beginChange()` refuses while a fade runs or while the outgoing graph has not been collected,
  so a change requested during a fade waits for it. The pool never holds three graphs, and a
  delay of up to one fade is the contract.
- A published graph that is adopted while the position has gone back to the running set stays
  silent, because the mix is at 0 and the incoming side is the new graph. The next call decides
  again.
- A timed morph fades over `MorphDurationMs`; a jump fades over 20 ms, the shortest ramp any
  control uses, so a jump is a short fade rather than a click.

The retirement timer is started from the async update the block already uses for latency, not
from the block itself: `startTimer()` takes a lock and can allocate, so the audio thread only
raises a flag and the message thread starts the timer.

**The host is told one thing: latency, and only when it changes** (section 4). A set is document
data, not a host parameter, for D3's reason: exposing it would cost two host parameters per
module before either could be named, and a routing choice the host cannot automate or name is
not an automation lane. The parameter count, the program list and the state's layout do not move
for a transition.

**Who owns the parameters during a fade.** The `MorphController` stops publishing into the
outgoing engine for the fade's length, and its position becomes the crossfade's mix; on
completion its configuration is the incoming graph's and publishing resumes. The fade's shape is
the crossfade's own - `startTransition()` moves the mix linearly and `equalPowerGains()` holds
the sum's power constant - and the curve family stays what S9 made it, a shape for parameter
interpolation. A structural morph therefore takes the fade's timing, not the curve control's.

## 3. Latency: align, rather than swap or refuse

The engine's only latency is the shifter's: `getLatencySamples()` returns 0 when the shifter is
bypassed and 50 ms when it is engaged, which is 2205/2400/4800/9600 frames at 44.1/48/96/192
kHz. Two graphs can therefore differ by up to 9600 frames, and an equal-power sum of them is a
comb: one graph's output is late by the difference.

**Decision: align the shorter graph with a delay equal to the difference, prepared inside the
crossfade, and report the larger figure from the start of the fade, then the incoming graph's
own at its end.** The buffer is at most 9600 x 2 x 4 = 76,800 bytes at 192 kHz stereo, charged
to the transition (2,098,688 bytes spare under the pair's 16 MiB ceiling), and prepared with the
rest, so the sequence still allocates nothing on the audio thread.

The alternatives are each worse: a swap adds a gap to a latency change, refusing a valid change
ignores the user, and reporting only the incoming figure makes the dry alignment wrong for the
whole fade.

## 4. Mode and host

The budget chooses the mode, as it does for the existing transitions: at or above
`kDualGraphCostRatio` the dual crossfade runs, and below it `SingleGraphSwap`, where the graphs
never sound together, so no alignment is needed and the figure moves at the swap's silence.

The host sees `setLatencySamples` and `updateHostDisplay(...withLatencyChanged(true))` through
the `AsyncUpdater` path that already carries the figure, and nothing else: no parameter, no
program name, no automation lane, and a state layout that changes only by the sets the document
gains. A project whose ends differ starts on the set the position names. A refused change writes
one log line - S7's precedent for a refused format - because the host has no channel for it and
a silent refusal would leave a document that cannot be applied with no trace.

## 5. What the checks pin

Six checks, each with the failure it catches; none needs an ear.

1. **Equal ends never crossfade.** A morph between ends with the same set renders through the
   one-graph path and equals today's render sample for sample. Catches a site that compares
   configurations rather than sets.
2. **Different ends crossfade to the endpoints exactly.** Mix 0 is the outgoing graph alone and
   mix 1 is the incoming one, both to the last bit; the pair is equal-power through the middle;
   and the fade takes the timing section 2 names. Catches a fade that starts from somewhere
   other than the running graph, and a jump that switches without one.
3. **Alignment.** A fade from a 0-latency graph to an engaged one reports the engaged figure
   throughout, its aligned output equals the plain engine's output delayed by the difference,
   and the incoming figure is published at the end. Catches an alignment that delays the wrong
   graph, a figure that jumps at the end, or a buffer allocated on first use.
4. **Retirement is serviced.** Repeated changes with a `collectRetired()` on the adapter's timer
   leave `retirementStallReports()` at zero and the render continuous. Catches a fade that ends
   without freeing the outgoing graph, which the class reports rather than hides.
5. **A refused change keeps the old graph.** A set that fails `validateTopology()` (cross
   feedback without both delays) is refused, logged once, and the next block is bit-identical.
   Catches a half-built graph published over a playing one.
6. **The host surface does not move.** The parameter count and the program list are what they
   were, and the only host call a transition makes is the latency one. Catches a topology
   smuggled in as a parameter.

Five pins close what those six leave open: four in the same test file, and one in the preset
check, where a message loop can be pumped:

- **An aligned change allocates nothing on the audio thread.** The probe covers the block that
  adopts the published graph, the ring fill, the hold at mix 0 and the whole fade, on a stereo
  pair. Catches a ring or a scratch buffer sized on first use rather than in `prepare()`.
- **The sum holds its power during the fade.** Noise, two graphs whose copies are uncorrelated,
  and the pair's power measured window by window through a real timed move. Catches a mix that
  is equal-power at sampled static positions but not per sample.
- **A timed request to the mix already current jumps.** The adapter now always passes a
  duration, so this pins that the claim still jumps when the mix it finds is the target: no
  move, no blend, and no fade held open where none was wanted.
- **A second change inside an alignment length stays unaligned.** The first change keeps the
  latency, so the graph it lands on owns the ring with 512 of the 2205 frames the next change
  would need; the outgoing side then has no history to delay, and the fade is left unaligned.
  The echo stays where the outgoing side puts it and the incoming one lands at the difference.
  Catches a delay taken from an unfilled ring - the clear this slice removed is only safe
  because that path never reads the ring at all.
- **The timer is started where it may be, and only the loop frees the graph.** A crossing
  between ends that differ in latency leaves the replaced graph retirable and the host on the
  old figure until the message loop is serviced; then the timer frees it and the pair's figure
  (2400 frames at 48 kHz) reaches the host. Catches a start that never happens: the fade
  lands, the graph stays retirable and the host keeps the old figure.

## 6. The gate: S12a, which has shipped

A set is decorative until the engine can build one, so the slice splits.

- **S12a makes a set consequential.** The document gains a set per end in the next schema
  version, with a version-8 document loading every module at both ends - which is what every
  existing project plays - and `CoreEngine` builds the set: modules outside it are neither
  prepared nor processed, and the memory plan becomes topological. S7's per-topology note names
  that work as the place it starts, and D1 records why Phase 4 did not do it: not every module
  is level-gated, so a set that omits one is a different engine rather than a muted module.
- **S12b is the transition.** The call site, the alignment buffer, the host contract and the six
  checks above.

S12a is shipped (`Phase-4-S12a-Module-Sets.md`): the engine builds a set, the document carries
one per end (version 9), and the adapter builds the position's set when it creates the engine.
S12b, also shipped, adds the call site between two sets, the alignment buffer and the host
contract above.

## 7. Not in this slice

- **Per-module bypass inside a running graph.** A set that omits a module is not a bypass of one
  that runs; the two differ in CPU and in tails, which is the label D1 left unread.
- **A UI for choosing a set.** Not in this slice: a chooser has to show what a set means before
  it can edit one. S13 shipped it on the Modern page, the surface the preflight left open
  (`Phase-4-S13-Modern-Page-and-Set-Chooser.md`): two rows of four toggles per end, each end's
  bytes against the engine budget and the pair's against the transition budget, and a refused
  press shown in the figure's place.
- **Randomized sets per end.** S8 draws one set for both ends on purpose, and drawing two needs
  that UI.
- **Pruning matrix cells by set.** A cell whose destination belongs to an absent module is
  harmless, and pruning it would edit the document silently.

## 8. Status

Shipped: S12a and S12b both landed with their own six checks. The call site is
`PluginProcessor::adoptGraphFor()`, which compares the running graph's set with the set the
position names and asks the crossfade for a change only when they differ; `GraphCrossfade`
carries the alignment ring and reports the pair's figure for the fade's length; the host sees
`setLatencySamples` and nothing else.

The checks in section 5 live where they are cheapest to read: the pair's timing, alignment,
allocation, power and serviced retirement in `src/Tests/DelayTests/CrossfadeTest.cpp`, and the
call site - equal ends, a crossing, a refused set with its single log line and a bit-identical
render, the unchanged host surface, and the timer's first tick with the loop pumped - in
`adapter/Tests/PresetCheck.cpp`.
The completion report's second limitation is retired with them but for the ear on the
transition, which that report still records as untested.
