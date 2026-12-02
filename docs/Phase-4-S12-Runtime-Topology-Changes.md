# Phase 4 S12 - Runtime topology changes (decision)

The completion report leaves one task half open: `GraphCrossfade` is measured and tested, and
the adapter never uses it, so no graph change happens while audio runs. This record decides what
that slice is - the trigger, what the host is told and what the checks pin - before any code. It
ends with the gate the implementation has to pass first, and it changes no source.

## 1. What is already there, and why it has no caller

Three pieces exist and are measured:

- `decideMorph(a, b)` answers `ParameterMorph` when both sets are valid and equal, and
  `TopologyCrossfade` otherwise (`MorphDecision::valid` says whether the answer is a real choice
  or the safe fallback). `TopologyTest` pins equal, different and invalid.
- `GraphCrossfade` runs two engines from a two-graph pool: `prepare()`, `beginChange()`,
  `adoptPending()`, a timed or positional mix, `collectRetired()` and the stall reporting around
  it. `CrossfadeTest` pins the modes, the equal-power curve, endpoint exactness and the
  allocation-free block.
- The cost is known: `kDualGraphCostRatio = 2.4` from six Release runs (2.05-2.39), a
  `SingleGraphSwap` at about one graph, and S11's pair at 192 kHz stereo inside the 16 MiB
  ceiling with 2,098,688 bytes to spare.

The adapter asks none of it, and two facts say why:

1. **The engine's structure is fixed (D1).** Every module is prepared and processed whether or
   not a topology names it, and `CoreEngine` never reads the mask; `ModuleType` now has eight
   entries (delay A and B, cross feedback, LFO, filter, tap, reverb, pitch) and a set only says
   which of them a description claims. Two graphs whose sets differ therefore sound different
   only through their configurations, so a crossfade between them would be a label changing.
2. **Every end in every existing project is the same set.** The preset document (version 8) has
   no topology, S8 draws one set for both ends, and the adapter holds one `MorphController` with
   two configurations. `decideMorph` would answer `ParameterMorph` on every project that exists.

So the gap is not wiring: it is a document and an engine that can express a difference.

## 2. The decision (D12)

**A graph change is a change of the set that should be playing, and it is decided at one call
site.** The adapter gains one function - call it `adoptGraphFor(position)` - that

1. computes the set the position names (`a.modules` at 0, `b.modules` at 1, and the nearer end's
   set between them),
2. compares it with the running graph's set and asks `decideMorph(running, wanted)`,
3. takes today's path on `ParameterMorph`, and on `TopologyCrossfade` builds the wanted graph,
   publishes it, and fades to it.

The call site is reached from every path that can change which set should be playing: a timed
morph, a positional jump, a host automation write to `MorphPosition`, and a state or preset load
that lands on a different set. That is one rule rather than four cases, and it makes the load
case consistent instead of special: a load whose values change and whose set does not is the
parameter write it is today; a load that lands on a different set fades once, at the load.

**A program load, a preset import and a bank recall are not triggers by themselves.** They
replace both ends' values and keep one structure, so D9's rule already selects the parameter
morph the adapter performs, and they stay parameter writes.

**The host is told one thing: latency, and only when it changes** (section 5). The sets are
document and project state, not host parameters, for D3's reason: a routing choice belongs with
the program, and exposing it would cost two host parameters per module - sixteen for a pair of
sets - before either could be named. The parameter count, the program list and the state's
layout do not move for a transition.

**Who owns the parameters while a fade runs.** The `MorphController` must stop publishing into
the outgoing engine for the duration (it would ramp the old graph's values while the crossfade
mixes them), and its position *is* the crossfade's mix. On completion the controller's
configuration is the incoming graph's, and publishing resumes at the position that ended the
fade. A retarget mid-fade is the existing `startTransition` behaviour: continuous, from wherever
the mix is.

**Timing.** A timed morph fades over `MorphDurationMs`, because the user asked for that morph. A
positional jump fades over the engine's shortest control ramp, 20 ms, so a jump is a short fade
rather than a click; with a single structure it stays the jump it is today.

## 3. Latency: align, neither swap nor refuse

The only latency the engine reports is the shifter's: 0 when bypassed, 50 ms when engaged
(2205/2400/4800/9600 frames at 44.1/48/96/192 kHz). Two graphs can therefore differ by up to
9600 frames, and a dual crossfade between them cannot be mixed as it stands: one graph's output
is late by the difference, and the sum is a comb.

**Decision: align the shorter graph with a delay equal to the difference, prepared inside the
crossfade, and report the larger figure from the start of the fade, then the incoming graph's
own at its end.**

- The alignment buffer is at most 9600 frames x 2 channels x 4 bytes = 76,800 bytes at 192 kHz
  stereo. It is charged to the transition, not to an engine: the pair has 2,098,688 bytes spare
  under the 16 MiB ceiling, so it fits with room.
- The figure the host sees during the fade is the larger of the two, because that is what the
  output actually is: the longer graph's signal, and the shorter one delayed to meet it. At the
  end the outgoing graph is released and the figure is the incoming graph's own, which is the
  larger one when the fade went the other way.
- Refused: **swapping when the latencies differ** (a gap plus a PDC change, two artefacts where
  one is needed), **refusing the change** (the user asked for it and both sets are valid),
  **reporting only the incoming figure** (the dry alignment the shifter guarantees would be
  wrong for the whole fade), and **aligning at the mix** (a per-sample fractional delay would
  smear both graphs, including the one that did not move).

## 4. Mode: the budget decides, after latency

| Reported latencies | Budget allows 2.4x | Budget below 2.4x |
|---|---|---|
| equal | dual-graph crossfade | swap; the figure does not move |
| differ | dual-graph crossfade, shorter graph aligned | swap; no alignment, because the graphs never sound together, and the figure switches at the swap's silence |

The budget is `TransitionBudget`'s, as it is for the existing modes; latency decides whether an
alignment buffer is needed, not whether the crossfade runs. A budget below the ratio is the only
case that takes the swap, and there the alignment is pointless rather than optional.

## 5. What the host is told

- **The latency**, through the path that exists: the adapter notices the engine's published
  figure changed, hands it to an `AsyncUpdater`, and the message thread calls
  `setLatencySamples` and `updateHostDisplay(...withLatencyChanged(true))`. `prepareToPlay`
  publishes at setup as it does now.
- **Nothing else.** No parameter is added or removed, no program name changes, no automation
  lane appears, and the state's layout is unchanged except for the per-end sets the document
  gains. A project that opens with differing sets starts on the set the position names, and its
  latency is that graph's from the first block.
- **A refused change writes one log line**, the precedent S7 set for a refused format: the host
  has no channel for it, the running graph keeps playing, and a silent refusal would leave a
  document that cannot be applied with no trace.

## 6. What the checks pin

Eight checks, each with the failure it exists to catch. None of them needs an ear.

1. **Equal ends never crossfade.** A morph between two ends with the same set renders through
   the one-graph path and equals today's render sample for sample. Catches: a call site that
   crossfades on every morph because it compared configurations rather than sets.
2. **Different ends crossfade on the morph's own shape.** Mix 0 and 1 are graph A and graph B
   alone to the last bit; the midpoint is equal power; the mix follows `applyMorphCurve` in the
   family S9 added, not a second linear ramp. Catches: a crossfade with its own timing curve.
3. **Alignment.** A fade from a 0-latency graph to an engaged one reports the engaged figure
   throughout, the aligned graph's output equals the plain engine's output delayed by the
   difference, and the incoming figure is published at the end. Catches: alignment that delays
   the wrong graph, or a reported figure that jumps at the end of the fade.
4. **The audio thread allocates nothing** across build, adopt, mix, retire and the alignment
   buffer, probed over the whole sequence. Catches: a buffer allocated on first use.
5. **Retirement is serviced.** 32 changes in a row with a message-thread `collectRetired()`
   leave `retirementStallReports() == 0` and the pool holding two graphs, and the render has no
   silent block beyond a swap's designed gap. Catches: a fade that ends without freeing the
   outgoing graph, which the class reports rather than hides.
6. **A refused change keeps the old graph.** A set that fails `validateTopology()` (cross
   feedback without both delays) is refused, logged once, and the next block is bit-identical to
   the previous one. Catches: a half-built graph published over a playing one.
7. **The host surface does not move.** The parameter count, the program list and the state size
   are what they were except for the document's per-end sets, and the only host call a
   transition makes is the latency one. Catches: a topology smuggled in as a parameter.
8. **The budget chooses the mode**, and a dual fade at 192 kHz stereo fits the pair ceiling with
   the alignment buffer. Catches: an alignment buffer charged to an engine, which would refuse
   the largest format.

## 7. The gate: what S12a has to add

A set is decorative until the engine can build one, so this record splits the work:

- **S12a - the set becomes consequential.** The document gains `a.modules` and `b.modules`
  (schema version 9 in `docs/Preset-Schema.md`, written as module names rather than a mask
  number so a document is readable), a version-8 document loads `full()` at both ends, which is
  what every existing project plays; and `CoreEngine` builds the set - modules outside it are
  neither prepared nor processed, and the memory plan becomes topological. S7's per-topology
  budget note names that work as the place this starts, and D1 records why it was not done then:
  not every module is level-gated today, so a set that omits one is a different engine rather
  than a muted module.
- **S12b - the transition.** The call site, the alignment buffer, the host contract and the
  eight checks above.

Until S12a exists, the adapter keeps one graph, and this record is the contract rather than the
code.

## 8. Not in this slice

- **Per-module bypass inside a running graph.** A set that omits a module is not a bypass of one
  that is running; the two would have different CPU and different tails, and calling them one
  thing would be the label D1 left unread.
- **A UI for choosing a set.** The Modern surface's shape is still the preflight's open item 2;
  a chooser needs to show what a set means before it can edit one.
- **Randomized topologies per end.** S8 draws one set for both ends on purpose, and drawing two
  needs the UI above to show what a crossfade would do.
- **Pruning matrix cells by set.** A cell whose destination belongs to an absent module is
  harmless - the destination has no effect - and pruning it would silently edit the document.

## 9. Status

Decided, unstarted: S12a and S12b are named and gated, no source changed, and the completion
report's task-9 caveat stands until S12b's checks exist. The first commit of either slice cites
this record and its section, the way S9's rule did before its call site existed.
