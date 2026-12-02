# Phase 4 S12a - Module sets (decision)

S12's record decides the runtime change and gates it on a document and an engine that can
express a differing set. This is that slice's decision record: what a set means to the engine,
what the document carries, what the adapter does with the sets it is given, and what the checks
pin. The transition itself is S12b, and section 6 is the gate it waited behind.

## 1. Why the set has to reach the engine

`GraphTopology` is validated, repaired, randomized, stored on a `PreparedGraph` and asked about
by `decideMorph()`, and `CoreEngine` never saw it. `PreparedGraph::configure()` said so in its
own comment: "the topology is stored rather than interpreted". Every module was prepared and
processed whether or not a set named it, so `moduleBytesFor()` had no topology parameter and the
8 MiB ceiling was a property of the format alone.

A set that changes nothing is the label D1 left unread, so the first decision is that the engine
builds one:

- `create()` and `prepare()` take a `GraphTopology`, defaulting to `full()` so every existing
  caller keeps the engine it has.
- A set that fails `validateTopology()` is refused the way an over-budget format is refused:
  before any member is written, so a running engine keeps playing.
- `moduleBytesFor()` and `fitsBudget()` take the same set, because the ceiling is now a property
  of the graph rather than the format.
- An absent module is not prepared, not called, and contributes nothing - silence, not a bypass.
  The shifter's latency is 0 without the shifter, which is what an absent module has to mean for
  the host's PDC.

**Consequence: the pool's format check moves.** `GraphStateHandoff::prepare()` refuses a format
one engine could not take, because every slot's `prepare()` would fail later. With sets, a small
graph plays a format the full one refuses, so the pool records the format and each build answers
for its own set; `PreparedGraph::configure()` is where a set becomes a refusal.

## 2. What an absent module means for a signal

Choosing the modules that exist changes the arithmetic, so the record states the rules rather
than leaving them to the diff:

- **The delay paths.** An absent path contributes 0 to the morph, no feedback, no push. A set
  with only delay A plays A alone; the cross feedback cannot be present without both (the
  validator).
- **The LFOs.** An absent oscillator is not stepped and its modulation buffer stays zero, so a
  set's depth control is inert rather than silently modulating a path that does not exist.
- **The filter and the damping.** An absent filter is not run: the wet signal is the delay sum
  untouched. Damping is part of its path, not a module: a set that has the path keeps it.
- **The tap.** An absent tap is not read, not fed and not added, so its line is never allocated.
- **The reverb.** An absent network is not fed and not added; its four lines are not allocated.
- **The shifter.** An absent shifter is not called, the delay paths hear the input as it
  arrived, and the reported latency is 0.
- **The levels of absent modules.** `TapLevel`, `ReverbLevel` and `PitchLevel` stay parameters -
  a host list that grew and shrank with a set would be a host list that cannot be automated -
  and they are simply inert when their module is absent. The same holds for every Classic
  control of an absent path.

## 3. The document: version 9 carries a set per end

The preset document gains two fields:

- `a.modules` and `b.modules`: arrays of module names, written in `ModuleType` order, for
  example `["delayA", "delayB", "filter"]`. Names rather than a mask number, because a document
  a person reads should say which modules it means, and because a mask's bit order is an
  implementation detail the schema has never exposed.
- Required from version 9. A version-8 document loads every module at both ends, which is
  exactly what it played.
- A document is refused when it names an unknown module, repeats one, or carries a set
  `validateTopology()` rejects - the same refusal as a value outside a parameter's range, and
  for the same reason: this reader only accepts what it can reproduce exactly.
- The matrix is not pruned. A cell whose destination belongs to an absent module stays stored
  and inert, because pruning it would edit the document silently and the cell is still
  meaningful when the module returns.

## 4. What the adapter does with the sets

The adapter holds one engine and prepares the pair only when the two sets differ, so a project
whose ends share a set still pays for one graph:

- `prepareToPlay` builds the graph for the set the end `MorphPosition` names - the same "nearer
  end" rule the transition uses. With one set that graph is the single engine; with two it is
  the pair's first graph, and the single engine is released so no project pays for both.
- The sets arrive with the document (section 3) and live with the configurations, in
  `MorphController`, so a preset load sets them and a project save writes them.
- `adoptGraphFor()` is the one call site: it compares the running graph's set with the set the
  position names and asks `beginChange()` for a change only when they differ. It runs after the
  position is advanced in every block, so a host automation write and a UI move take the same
  path.
- The wanted graph is built on the message thread; the next block adopts it with the mix at 0,
  so the graph already playing stays audible, and the fade runs to 1 over the share of
  `MorphDurationMs` the crossing has left - 20 ms for a jump. A load or a program change writes
  values and sets, and the next block's comparison decides whether a graph follows; nothing
  rebuilds a graph in place.
- A change the engine cannot build is refused and the running graph stays; a set the validator
  rejects is logged once.
- The retirement timer lives in the adapter: it is started from the async update, not from a
  block, and stops itself once nothing is pending, fading or waiting to be freed.
- The host is told the pair's latency - the larger figure while both graphs sound, the incoming
  graph's own once the fade lands - through `setLatencySamples`.

## 5. What the checks pin

Six checks, in the two layers the work touches:

1. **A set is built.** `getModuleBytes()` after `prepare()` with a set equals the sum of that
   set's modules, and is less than the full set's; a set with no reverb, tap or shifter
   allocates none of their buffers.
2. **A set is heard.** A graph of one delay path renders that path alone: a set with delay A and
   no delay B produces A's repeats and no B's, where the full engine produces both.
3. **The shifter's latency follows its presence.** A set without the shifter reports 0 with
   `PitchLevel` at 1; the full set reports 50 ms there.
4. **The budget is per set.** A format the full set refuses - 384 kHz stereo, whose two path
   lines alone cross 8 MiB - is accepted for a filter-only set, and `fitsBudget()` answers for
   the set it was given.
5. **The document round-trips and translates.** Version 9 writes and reads two differing sets as
   names; a version-8 document loads `full()` at both ends; an unknown name, a repeat and an
   invalid set are refused with the field path.
6. **The prepared graph is the position's set.** A prepared adapter reports that set's bytes; a
   move does not rebuild the running graph in place, and the next `prepareToPlay` builds the set
   the new position names. Catches a rebuild smuggled into the audio path.

The existing suite is the seventh check by construction: every prior test uses the default set,
so all 139 `DelayTest` checks, the register, program, preset and host checks have to pass
unchanged.

## 6. The gate for S12b

S12b could start once checks 1-5 existed and the document read and wrote sets, because those
are what `beginChange()` needs: a graph built from a set, a budget that answers per set, and a
document whose ends can differ. Check 6 is the line the transition crosses: it keeps asserting
that the prepared graph is the position's set, and S12b adds the change itself rather than
removing the check.

D13 in the preflight records the decision; the S12 record's status line says the same.

## 7. Status

Shipped. The engine builds any valid set, the document carries one per end, and the adapter
prepares the set the position names when it creates its engine; nothing rebuilds a graph in
place. S12b is shipped too (`Phase-4-S12-Runtime-Topology-Changes.md`): a project whose ends
differ prepares the pair and fades between the graphs as the position crosses.
