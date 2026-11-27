# Phase 3: the program list

Phase 3's first task is a source/verification matrix for the original program inventory.
That matrix is now in `Phase-3-Source-Matrix.md`; nothing here uses original program
names, ranges or timings, and the two working programs below are placeholders it will
replace. What this step builds is the mechanism the matrix will fill: a program list the
host can see, in which one program is a complete A/B pair.

## What a program is

One program is nine values for end A and nine for end B, in `kProgramParameters` order:
delay A, delay B, feedback A, feedback B, cross feedback, LFO rate, LFO depth, cutoff,
resonance. Selecting a program writes those eighteen values into the parameters with
`setValueNotifyingHost()`, not into a second copy of the configuration. The parameters
stay the single source of truth, so the editor, host automation, saved state and the DSP
all see the switch - a program adds no state of its own.

`getNumPrograms()`, `getProgramName()`, `getCurrentProgram()` and `setCurrentProgram()`
are the host-facing surface. JUCE's VST3 wrapper adds a `Program` parameter once the list
holds more than one entry (hence 23 parameters, not 22) and routes a host's program
change through it.

Where that call arrives was measured, not assumed. With a temporary print in
`setCurrentProgram()` reporting `MessageManager::existsAndIsCurrentThread()` and whether a
block was in progress, selecting program 1 in `HostCheck` produced exactly one call:
`messageThread=1 inProcessBlock=0`. It comes from the edit controller's program
parameter, on the message thread, outside `processParameterChanges()` - and the thread
name was unavailable, because `Thread::getCurrentThread()` is null on the host's main
thread, which is not a JUCE `Thread`. A host that automates the `Program` parameter
rather than selecting a program would deliver the change from the processing block, so
the method only stores an atomic and writes parameters.

Those writes are JUCE's ordinary parameter write: each takes that parameter's listener
lock and notifies its listeners, which is the call the VST3 wrapper already makes for
every automation event while a block is being processed. This code adds no lock or
allocation of its own, but it is not lock-free either, and a program change arriving from
the processing thread fans eighteen of those notifications into one block. The parameter
pointers are held from construction, so a selection does not build an id string or
search the state's table per write.

The measurement removed something too. The check used to process a silent block after
`setCurrentProgram()` so that the change would "land"; with that block deleted the same
values are already in the parameters when the call returns, so the block was unnecessary
and is gone.

The current selection is part of saved state, and the reason is measurable: ten of the
eighteen programs store the same all-default values. Pairs 2-8, 10, 11 and 16 differ from
Init in nothing but an envelope assignment they do not have, so a state loaded from one of
them cannot be named from its parameters - a match against the table reports Init whichever
pair was loaded. `getStateInformation()` therefore writes `currentProgram` beside the
parameter tree and `setStateInformation()` reads it back verbatim.

The earlier version of this page argued the other way: an index is a second piece of state
that can disagree with the parameters it names. The disagreement it feared is a name that
would otherwise be wrong for ten of the eighteen programs, and the index is the only thing
that can name them; a program edited after loading keeps the name of the program it came
from, the way a host treats any patch edited from a preset. A state written before the
attribute existed leaves the index where it was and picks one up on its next save.

One cost is accepted rather than solved: the index points into a list whose contents task 4
replaces, so a project saved today will name a different program once the inventory lands.
The sound is unaffected - the parameters are the sound - but the name is only as stable as
the list.

The editor shows the list too. A `Program` box sits above the morph controls, filled from
`getNumPrograms()` and `getProgramName()`, and selecting an entry calls
`setCurrentProgram()` - the same path a host uses - so a program can be chosen in the
standalone, which has no host list of its own. A 10 Hz timer copies the processor's
current program back into the box, so a program change made from the host does not leave
the box showing the wrong name. The window grew from 470 to 480 px to give the row its own
24 px instead of squeezing it into an existing gap.

## The program list

Eighteen and provisional: every row is exercised by the host check, and a row no check
touches would only be invented data. The names are neutral working names, not original
ones - the original inventory and its naming are a legal-review item.

| Program  | End A delay | End B delay | Character                                    |
|----------|-------------|-------------|----------------------------------------------|
| Init     | 0 ms        | 375 ms      | the parameter defaults, i.e. a fresh instance |
| Slapback | 120 ms      | 180 ms      | short delay, light feedback, bright filter    |
| Pair 1-16 | 0 ms       | 375 ms      | neutral values, carrying that pair's envelope assignment |

Program 0 is built from the same `defaultForSide()` values the parameters are created
with, so a fresh instance reports what program 0 holds and nothing drifts if those
defaults change. Programs are read-only: `changeProgramName()` is a no-op until user
registers exist to give it something writable.

The sixteen pair rows exist to carry the envelope assignment that
`Phase-3-Envelope-Target.md` section 5 works out: ids 18 and 19 on each side, seven sides
assigned and twenty-five at `None`. They are not preset approximations - their other
fifteen values are still the neutral defaults, which is why they sound like `Init` - and
they are named by pair number rather than by the original preset names, which stay a
legal-review item.

## Verification

`adapter/Tests/HostCheck.cpp` loads the built `.vst3`, asks the host wrapper for the
program list, selects program 1 and then program 0, and checks the values that arrive in
the parameters both times:

```
program list: 18 programs, program 1 "Slapback": A end 120.00 -> 0.00 ms, B end 180.00 -> 375.00 ms
program envelope: 18 programs, 7 assigned sides [1A depth+1.00 9A modFx-1.00 9B feedbackA+1.00 12A depth-1.00 13B cutoff+1.00 14A cutoff+1.00 15A depth+1.00], 29 none
program envelope audio: 1A=1.623028 9A=0.006809 9B=0.101188 13B=0.130794 14A=0.233668 15A=1.675085 move, 12A=0.000000 still
RESULT load=ok params=ok newparams=ok process=ok sound=ok mix=ok mixmorph=ok levels=ok lfo2=ok env=ok reset=ok programs=ok bank=ok progenv=ok state=ok cutoff=ok typed=ok
```

The assertion needs the list (eighteen entries), the name the host reports, and the same
control at both ends of the pair: program 1 at 120 ms for end A and 180 ms for end B,
then program 0 at 0 ms and 375 ms. Selecting program 0 again is what shows a selection
is absolute - the values come from the table, not from what the parameters happened to
hold - so a no-op, a one-ended or an additive write fails. The other thirty-three values per
program go through the same loop; one control at both ends is the sample. The pair rows
carry the envelope assignment as well, and that has its own case in the same check - see
`Phase-3-Envelope-Target.md` section 5 for what it measures. The DSP needs
no separate check here: a program writes the parameters that automation writes, and
`program automation` already proves those reach the audio.

The mutation is easy: making `setCurrentProgram()` record the index and skip the
parameter writes leaves the previous test's values in place, and the line reads
`A end 400.00 -> 400.00 ms, B end 375.00 -> 375.00 ms MISMATCH` with `bank=FAILED`.

The editor box was measured in the running standalone, because the native window cannot be
captured here. A temporary diagnostic in the editor's constructor reported
`window 540x480`, `combo items=2 selected=0 bounds=72 32 180 24`, and, after selecting item
1, `current=1 A delay=120.00 ms` - the second program's A-end delay, written through the
same `setCurrentProgram()` the host check drives. The diagnostic was removed before the
final build; the layout figure is what the running editor reported, not a screenshot.

### The program index in the state

Pair 11 is the case worth pinning: its values are Init's, so a recalled name can only come
from the index. The host check selects it, saves, loads that state into a fresh instance and
reads the list back:

```
program index: saved 12 (Pair 11) in 1893 bytes, recalled 12 (Pair 11)
RESULT load=ok params=ok newparams=ok process=ok sound=ok mix=ok mixmorph=ok levels=ok lfo2=ok env=ok reset=ok programs=ok bank=ok progenv=ok state=ok progindex=ok cutoff=ok typed=ok desttext=ok
```

Removing the `setAttribute` call turns that into `recalled 0 (Init) MISMATCH` with
`progindex=FAILED`, while `state` stays `ok`: the parameter values still recall, which is
exactly why the older state check could not see the loss.

### User programs

The factory rows are this build's; a saved patch becomes a user program of its own.
`saveUserProgram()` reads the seventeen values of both ends straight out of the parameters -
the patch already is those values, so nothing is written - and stores the row under the name
given. The list the host sees is factory rows first, then user programs in the order they
were saved, capped at 32, the register count the source matrix records. A rename through
`changeProgramName()` is kept for a user row and ignored for a factory one.

The programs travel in the state, as a `USERPROGRAMS` child of the parameter tree: one
`PROGRAM` element per row, carrying `name` and the 34 values as `p0`..`p33`. Values go out as
doubles because a float widens exactly and is cast back the same way, so a restored program
recalls the values it stored rather than a rounded copy. The reader lifts the element out of
the XML before the state tree sees it; a child the tree does not know would otherwise be
carried through every `copyState()` from then on.

A hosted VST3 cannot test the saving half: `AudioProcessor`'s host-facing surface has no
"save the current patch" call, and the list belongs to the processor. `MorphFXProgramCheck`
therefore links the processor rather than loading the VST3, and drives the same calls the
editor's Save button does:

```
user program state: 19 listed from 1936 bytes, "Renamed" at 210.0000 ms
user programs: 18 factory rows, 32 saved, 50 listed at the cap
RESULT userprog=ok
```

Thirty-two cases, exit 0. The ones with teeth are the recall and the cap: a delay of 210 ms
is written, saved, and then has to come back - after switching to Init and back, and again
in a fresh instance that loads the state, which also lists the same row under the same name.
The 33rd save is refused rather than overwriting the first row, which still carries its
rename. Saving does not touch the parameters - the case checks the delay is still 210 ms
immediately afterwards - so saving a patch cannot change its sound.

The editor's program box is checked in the same binary. `PluginEditor` is built off-screen over
the same processor, the box is found by its component id and driven with
`setSelectedItemIndex (index, sendNotification)` - the call a pick in the popup ends in - and the
A delay rotary is read back through its attachment, with the message loop pumped between steps
because a parameter reaches a control through an `AsyncUpdater`. Picking Init moves that rotary
off 210 ms; picking the saved row puts it back.

Driving it exposed a race in the editor's ten-hertz poll. The box's own change notification is
delivered asynchronously, so a poll tick between the pick and the notification saw a box naming
one program and a processor on another, snapped the box back, and the pick was lost before its
handler ever ran. The poll now keeps the program the box last showed and rewrites the selection
only when the processor itself has moved - a host program change or a restored state.

The running standalone can be driven without a mouse, because UI Automation exposes the box's
invoke action and the popup's rows as menu items; invoking a row is a pick. From the saved
program, choosing Slapback changed eighteen of the thirty-five displayed values (the two delays
from 0.00 to 120.00 and 0.00 to 160.00 ms among them) and choosing the saved program again put
all thirty-five back to the values they held, with only the box's own name different. A pick
also survives a restart: closed on Init, the app came back up on Init.

A pick between two rows that hold the same values moves only the name. The saved row in that
run is one of the ten factory programs whose values equal Init's, which is why switching between
those two shows no numeric change at all - the Slapback pick is what makes the recall visible.

Two limits are deliberate. A row is a whole A/B pair, because that is what a program is in
this build: the source's 32 registers hold one effect each and may be paired freely, which
is a different model and is not implemented. And the cap refuses rather than recycles.

## Not done yet

- The verified original inventory, pairings and ranges (tasks 1-4); the contents above are
  placeholders the matrix replaces. The inventory and ranges are in
  `Phase-3-Source-Matrix.md` and the control mapping is decided in
  `Phase-3-Control-Mapping.md`; neither is implemented.
- User registers (task 6): a patch can be saved as a user program and carried in the state
  (see above), but the source's model - 32 registers holding one effect, paired freely - is
  not implemented; a saved row here is a whole A/B pair and the list is capped, not
  recycled. The selection is persisted as an index (see above).
- Preset import/export on the versioned common schema (task 7).
- Regression tests per Classic configuration (task 8), which need the real inventory.
