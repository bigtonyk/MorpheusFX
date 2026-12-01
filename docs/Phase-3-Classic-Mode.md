# Phase 3: the program list

Phase 3's first task is a source/verification matrix for the original program inventory.
That matrix is now in `Phase-3-Source-Matrix.md`; nothing here uses original program
names, ranges or timings, and the two working programs below are placeholders it will
replace. What this step builds is the mechanism the matrix will fill: a program list the
host can see, in which one program is a complete A/B pair.

## What a program is

One program is seventeen values for end A and seventeen for end B, in `kProgramParameters`
order: the two delays and feedbacks, cross feedback, both LFOs' rate and depth, cutoff,
resonance, the mix and effect levels, the envelope and its destination and amount. Selecting a
program writes those thirty-four values into the parameters with `setValueNotifyingHost()`, not
into a second copy of the configuration. The parameters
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
defaults change. Programs are read-only: `changeProgramName()` is a no-op, and stays one -
the user registers that exist now are numbered, not named (see the register names decision
below).

The sixteen pair rows exist to carry the envelope assignment that
`Phase-3-Envelope-Target.md` section 5 works out: ids 18 and 19 on each side, seven sides
assigned and twenty-five at `None`. They are not preset approximations - their other
fifteen values are still the neutral defaults, which is why they sound like `Init` - and
they are named by pair number rather than by the original preset names, which stay a
legal-review item.

Two rows carry working values that exercise a path rather than state a setting, because no
source has been read for them: Pair 1's echo divisions of 8 and 4 on both sides (the tempo
path) and its morph rates of 22 and 32, which make a load write a 1334.05 ms duration and a
0.266 curve (`Phase-3-Engine-Wiring.md`). Every other row sets no division and no timing, and
leaves those controls where the host or the user put them.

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
program index: saved 12 (Pair 11) in 1944 bytes, recalled 12 (Pair 11)
RESULT load=ok params=ok newparams=ok process=ok sound=ok mix=ok mixmorph=ok levels=ok lfo2=ok env=ok reset=ok programs=ok bank=ok progenv=ok state=ok progindex=ok cutoff=ok typed=ok desttext=ok regstate=ok
```

Removing the `setAttribute` call turns that into `recalled 0 (Init) MISMATCH` with
`progindex=FAILED`, while `state` stays `ok`: the parameter values still recall, which is
exactly why the older state check could not see the loss. The byte count includes the
trimmed `REGISTERS` element, empty here: the same check reported 1893 bytes before the bank
existed and 9839 while every slot was written, and the index result is unchanged throughout.

### User registers: the decision, and why the pair bank went

The source matrix settles the shape. The original's user space is **32 registers, one effect
each, paired freely** (S1 p.10: "you can set up your own pairing system in the registers"),
while its 32 presets are 16 *fixed* A/B pairs. A row saved from this build was neither: a whole
A/B pair with a name, listed after the factory rows and stored in the project state. It has
been removed rather than deprecated - `saveUserProgram()`, the editor's Save button and the
`USERPROGRAMS` state element are gone, and `changeProgramName()` is a no-op again because every
row is this build's.

Three things made that the right call rather than keeping the bank as a per-project feature:

- **Wrong shape for the target.** Task 6 is a bank of 32 single effects and a pairing, not a
  list of saved pairs. Nothing in a saved pair survives that change except its two halves,
  which have to be split out anyway; keeping the bank means writing that split as a migration.
- **Wrong home for a bank.** In the state, the bank is replaced by every project the host
  opens, rewound by host undo, and costs roughly 250 bytes per row. The original's registers
  are the unit's; a project should carry the registers it uses, not define the bank.
- **The index was already on notice.** `currentProgram` points into a list task 4 replaces, so
  a saved index will name a different program once the inventory lands. Adding saved rows to a
  list whose positions move multiplies that cost for no benefit.

The factory list, the `currentProgram` index in the state and the editor's program box all
stay; they are the pair view the source does have. `MorphFXProgramCheck` is now a program-box
check: it builds the editor off-screen, drives the box with
`setSelectedItemIndex (index, sendNotification)` - the call a pick in the popup ends in - and
reads the A delay rotary back, so the pick is checked through the window and not only through
the processor:

```
program box: 18 rows, "Init" -> "Slapback" -> "Init", A delay 0.00 / 120.00 / 0.00 ms
RESULT progbox=ok
```

Twenty-seven cases, exit 0. The ones with teeth are the absolute write (Init's 0 ms over
Slapback's 120 ms) and the box pick: the processor records the row, the box names it, and the
rotary moves.

Driving the box also exposed a race in the editor's ten-hertz poll. The box's own change
notification is delivered asynchronously, so a poll tick between the pick and the notification
saw a box naming one program and a processor on another, snapped the box back, and the pick was
lost before its handler ever ran. The poll now keeps the program the box last showed and
rewrites the selection only when the processor itself has moved - a host program change or a
restored state.

The running standalone can be driven without a mouse, because UI Automation exposes the box's
invoke action and the popup's rows as menu items. Picking Slapback from Init moved seventeen of
the thirty-five rotaries (A delay 0.00 -> 120.00 ms), and picking Init again put all thirty-five
back. Closing on Slapback and relaunching brought Slapback back with its values, so the pick
reaches the state and not only the box.

A state written by the removed bank still loads. Its `USERPROGRAMS` element is dropped because
a child the parameter tree does not know would otherwise be copied through every save; the
parameters are untouched, so the patch loads and only the saved rows are gone. Nothing shipped
used the bank, so there is nothing to migrate - but a project saved by the removed build loses
those extra rows and keeps its sound, and an index pointing past the shortened list leaves the
selection on Init. Measured on the development machine's own settings file, which still held
the removed build's row and index: the app came up on Init, the popup listed the eighteen
factory rows and no saved row, and saving after the reload dropped the element.

### The register bank

Task 6 starts with the storage the source actually has. `PluginProcessor` holds
`kNumRegisters` = 32 slots, each a `Register` - the seventeen program parameters of one
effect, in `kProgramParameters` order, plus the effect's panel MORPH rate - and the two ends
are paired freely from it. The slots
ship holding the original's 32 presets in the panel's own order: slot n holds preset nA and
slot 16+n holds nB, the two banks the front panel numbers.

The dump behind them is task 4's, `kPresetDump` in the processor: sixteen panel values per
preset - MIX, OUTPUT, MOD FX LVL, ECHO FX LVL, MORPH A/B, ENVELOPE, ECHO 1 /, ECHO 2 /,
FEEDBACK 1, FEEDBACK 2, RATE 1, DEPTH 1, RESONANCE 1, RATE 2, DEPTH 2, RESONANCE 2 - each
1-64, with 0 for a cell no source states. Ten controls have their transfer written: MIX,
MOD FX LVL, ECHO FX LVL and ENVELOPE, each panel 1 = 0 and 64 = 1, linear between; ECHO 1
and ECHO 2, each a division of the tap, (60000 / bpm) / value; RATE 1 and RATE 2, each a
geometric 0.1-100 Hz span clamped to the core's 20 Hz, so panel 22 is 1 Hz and 50-64 all play
20 Hz; and DEPTH 1 and DEPTH 2, each a geometric 0.1-2000 ms span, so panel 1 is 0.1 ms, 22 is
2.71 ms and 64 is the parameter's 2 s top - D10's endpoints are chosen, because the source
states no depth value at all. RESONANCE is a role rather than a transfer (D3): the three sides
whose source describes a filter play one of their cells as its cutoff - Shadow B's RESONANCE 2,
Cycloid A's and B's RESONANCE 1 - through `resonanceCutoffHz()`, over the cutoff parameter's own
20 Hz-20 kHz geometrically, so panel 28 is 386.14 Hz. No other side plays either cell, and
Cycloid's right-hand cutoff has no counterpart: the engine has one filter per end. A slot
playing the clamp says so: the panel has no value that
names 20 Hz (49 is 19.3 Hz), so `registerRateIsClamped()` reads the slot's two LFO frequencies
and the chooser's summary appends `(rate clamped at 20 Hz)` - `provisional (rate clamped at
20 Hz)` for a factory slot, `120/160 ms (rate clamped at 20 Hz)` for one the user stored.
FEEDBACK 1 and FEEDBACK 2 are the second pair law rather than two transfers: `feedbackGains()`
writes `FeedbackA`, `FeedbackB` and `CrossFeedback` from the slot's two cells together,
because D4 makes the second value a blend between the lines' own feedback and the cross-feed,
and one cell alone would have to guess the other half. Three cells have a value to carry: 1A
Reflexion's MIX reads 1 and its ECHO 1 reads 32 (the owner's readings, 27 November 2026; unit
and firmware not recorded), which the fill reads as 0 and as 28.85 ms at the 65 bpm the build
starts with, and the manual quotes Choir B's MIX as 17, which it reads as 16/63 = 0.254. The
other 509 cells are unread, not guessed - no document prints the presets' stored values, so
they have to be read off a front panel. The sheet for that is `Phase-3-Preset-Sheet.csv`, and
the table is one row per slot in the sheet's row order - row i is slot i, so a transcribed
sheet row lands in the row of the same number. The unread rule is enforced at build time
rather than by comment: `kPresetDump` must have one row per slot (`static_assert`), the
columns must be the enum's sixteen (`static_assert`), and every cell must be 0 or 1-64
(`static_assert` over the table), so a typo in a transcription fails the build instead of
becoming a setting.

For the cells no source states, the slots take the handoff's seeds:
`vortex-preset-agent-handoff/vortex-factory-presets-provisional.json` is embedded by the build
(`juce_add_binary_data`), parsed once at startup into a table of the same shape, and matched to
the sheet's columns by control name - the handoff lists Echo 1 first and this table lists MIX
first, so position means nothing. **A cell the dump fills wins over the seed of the same cell**:
1A plays MIX 1's 0, not the handoff's 39/63, and 10B plays MIX 17's 16/63, not the handoff's
42, so a reading is never overridden by provisional data. The seeds are never written into
`kPresetDump`, which stays the verified record: coverage sees three filled cells, and a reading
for a cell that already has a seed replaces it in the bank without editing the handoff.

The seeds reach the ten controls whose law passes one: the four levels, RATE 1 and RATE 2,
DEPTH 1 and DEPTH 2, and FEEDBACK 1 and FEEDBACK 2, because a rate, a depth or a feedback seed
is a panel value with no tempo in it and the law is the same one a reading takes, and the three
role-bound RESONANCE cells take their seeds through the cutoff law. The echo columns resolve
from the dump alone: a seed's echo value is a speculative division, and resolving it at the
tempo would retune every slot's delay, so a slot whose echo cell no source states keeps the
neutral milliseconds. The register check pins that half of the rule too: 2A's handoff row
carries ECHO 1 = 40, and the slot must play 0 ms rather than the 23.08 ms those 40 would
become. What the source describes structurally rather than quoting as a panel value still
reaches the slots: the seven sides the matrix records an envelope role for take their
destination and amount from the pair table, which is why eight of the 32 slots differ from
neutral even where a seed does not reach a parameter.

Provisional is said out loud, not implied. Each panel's heading - now a label rather than
painted text - reads `A - morph end (provisional)` while that end plays a slot still holding
its shipped values, and drops the note when the end is not from the bank or the slot has been
stored into, because the slot is then the user's effect and not factory data.
`registerIsProvisional()` is the one rule behind the heading, the chooser's per-slot text and
the checks: the slot has not been stored into and at least one mapped control takes a seed.
Storage is recorded as an act - a flag per slot, set by a store and by a state's rows - rather
than inferred by comparing a slot with the effect it ships with, so a slot stored back
unchanged stays the user's instead of reading as factory data again after a reload.

#### Transcribing a reading

A front-panel value enters the build in three places, and the third is what makes the first
two checkable:

1. the sheet cell it was read into, `Phase-3-Preset-Sheet.csv`;
2. `kPresetDump`, row = slot, column = `ControlIndex`;
3. one `kTranscribedValues` entry in `MorphFXRegisterCheck` - the slot, the parameter, and the
   engine value the control's transfer produces - which plays the slot and reads the
   parameter back, the read a user gets. A comparison against `shippedRegister()` would agree
   with whatever the fill does, so it cannot stand in for this entry.

The transfer is written before the row: MIX, MOD FX LVL, ECHO FX LVL and ENVELOPE are mapped
(1 = 0, 64 = 1, linear), ECHO 1 and ECHO 2 as divisions of the tap, RATE 1 and RATE 2 as the
geometric 0.1-100 Hz span clamped at 20 Hz (so a RATE reading needs a single-parameter entry,
like a level), and FEEDBACK 1 and FEEDBACK 2 as the pair law (so a feedback reading needs three
entries - `FeedbackA`, `FeedbackB` and `CrossFeedback` - and the coverage rule refuses a
feedback cell until all three are pinned; both of a slot's feedback cells must be read before
either can play, because the split is theirs), and three cells have readings - 1A's
front-panel MIX = 1 and ECHO 1 = 32, and Choir B's manual MIX = 17 - so the pin table holds
three entries. The 1A MIX entry is the one that exercises the precedence with a supplied
reading rather than a quote: its expected value is 0, against a seed of 39/63. The ECHO
1 entry pins a value only a tempo can produce: 28.85 ms at the 65 bpm the build starts with,
read back from the selected slot's A delay. An echo reading reaches the bank now - a slot's
cell is resolved at fill time, an un-stored slot follows a tempo change, a playing end's
parameters are not rewritten, and a stored slot keeps the milliseconds it was stored with
(`Phase-3-Engine-Wiring.md`).

The morph rate is the one panel value that is not a program parameter, and the earlier
program-level-only decision has been reversed: the source stores a rate with each effect, so a
slot carries one in its own cell (`kRegisterRateIndex`, after the seventeen values). The fill
treats it like every other cell - a reading wins over the handoff's seed - so all 32 slots ship
with a rate today (24, 32 or 48, from the seed table) while the dump's MORPH A/B column stays 0,
because no reading has been taken. D6's law is still the pair's: selecting both ends writes
`MorphDurationMs` and `MorphCurve` from the two selected slots' rates, and one end alone leaves
the timing alone, because a duration and a curve describe a pair. A program row's own rates
still write it at load, and that path is unchanged.

The seeds take part. Selecting two factory slots writes a timing from their provisional rates,
which is the rule the level seeds already follow: a slot plays what it ships with, and the
chooser calls it `provisional`. The rate differs from an ECHO seed in the one way that matters
here - the panel value is exactly what the slot stores, so no transfer stands between the seed
and the cell, while an echo seed would have to bake a tempo into milliseconds. Keeping the
rate seeds out would leave a selected pair on the previous program's timing, which neither
slot names and which `storeRegister` would then record as one slot's rate.

The dump's 512 cells are therefore all representable now, where the earlier decision left the
MORPH column outside the record and cost 32 of them. A rate reading also has a read-back shape:
the coverage rule accepts a MORPH A/B cell only through a `TranscribedRate` entry, and
`rateReadsBack()` proves it by selecting the slot as one end and a known-rate slot as the other
and comparing the resulting duration and curve with D6's law. The entry table is empty because
no rate has been read, but the read-back itself is exercised against 1A's shipped 32 beside
1B's 24 and refuses 31, so the path is not dead; filling a cell is refused until its entry is
added and that pair check passes. The store side is `morphRates()`, the inverse of D6: a store
keeps this end's rate only when the pair's current timing is exactly one a pair of panel steps
produces, and records 0 for an imported or hand-set timing off that grid, or for a pair
clamped at the asymmetry window, rather than a nearby number nobody set. The state carries the
rate as a `morphRate` attribute on a stored row; a row written before the attribute existed
reads as 0, because that build neither stored nor applied a rate.

`MorphFXRegisterCheck` pins the behaviour: a shipped slot carries its seed rate (1A 32, 1B 24);
one selected end leaves the timing where it was; the second writes D6's 1137.134220 ms and
0.665486423 for 32/24 (both slots still provisional, so the seeds are what it used); the
inverse recovers 22/32 from Pair 1's timing and returns 0 for an 800 ms/0.5 pair and for a
pair clamped at the asymmetry window; a store from Pair 1 keeps 22, and the slot selected
beside 1B's 24 writes 1803.085722 ms; the rate read-back accepts 1A's 32 beside 1B's 24 and
refuses 31; and the rate survives the state, because the same pair reloads and writes that
timing again. The clamp D9 asks to be flagged is pinned too: no shipped slot ships above 49, a
stored slot whose LFO sits at 20 Hz reads `120/160 ms (rate clamped at 20 Hz)`, the panel's
own 49 (19.3 Hz) is not flagged, and either of a slot's two LFOs can clamp it. The feedback
pair law is pinned the same way: 1 is a single pass, 64/64 is the 0.90 top across the feed,
32/1 keeps it on the lines' own feedback, and 32/32 splits it 0.224943 / 0.217914; 1B's
shipped 20 and 6 play as 0.249887 on both `FeedbackA` and `FeedbackB` with 0.021542 across,
which fails if the fill reads the two columns the wrong way round. The depth law is pinned at
both ends and at 43 - 1 is 0.1 ms, 43 is 73.68063 (a linear law would say 1333) and 64 is 2000
- and 1B's shipped 22 and 32 play 2.714418 ms and 13.073138 ms on `LfoDepthMs` and
`Lfo2DepthMs`, which fails if a column reaches the other depth's parameter; swapping the two
targets failed exactly that one check, and a linear span in the law's place failed it and the
law check. The role is pinned the same way: a RESONANCE cell plays the cutoff's own 20
Hz-20 kHz (1 is 20 Hz, 22 is 200, 43 is 2 kHz, 64 is 20 kHz); Shadow B's RESONANCE 2 = 28 and
Cycloid A's and B's RESONANCE 1 = 28 all play 386.139546 Hz, where the other cells those sides
hold - 24 and 30 - would play 249.04 and 480.82; every other slot leaves the parameter at its
1000 Hz default, so a sweep of all 32 counts exactly three that move; and swapping the two
tables' cells failed exactly that role check. Run at this tree: `MorphFXRegisterCheck`
109 PASS / 0 FAIL (`registers=ok`, exit 0), `MorphFXProgramCheck` 46 PASS (`progbox=ok`) and
`MorphFXPresetCheck` 30 PASS (`preset=ok`); `build/all_build.bat` also exits 0, recompiling
`PluginProcessor.cpp` for the VST3, standalone and host check and relinking both plugin
artefacts. A reading for a resonance on a side with no role stays on the sheet: the cell has
no target, so the fill never plays it. The coverage rule does not refuse such a reading - it
pins whatever is transcribed - so the role table is the gate, and the sweep above is what
shows the bank's cutoff has not moved.

`Phase-3-Preset-Candidates.csv` sits beside the sheet and is not a source: it holds the same 32
rows and 16 columns, in the same order, filled from
`vortex-preset-agent-handoff/vortex-factory-presets-provisional.json` with `source` =
`provisional-json` on every row. Those numbers are seeds the handoff calls speculative, not
readings, and one of them contradicts a reading: the file's 10B MIX is 42 where the manual says
17. Nothing in it is transcribed - the cells exist to be compared with a real reading when one
arrives, and the reading wins. Regenerate it with `python tools/make_preset_candidates.py`
(`tools/README.md` has the details); the script refuses a sheet column the JSON does not name, a
value outside 1-64, or a row whose label disagrees with its side or pair column, and it produces
the same bytes every run.

The coverage is enforced too: the check walks every cell of `kPresetDump` through
`presetDumpCell()` and fails, naming the slot, the column and the value, if a filled cell has no
`kTranscribedValues` entry. So a reading cannot be added to the table without a read-back, and a
cell whose control has no transfer cannot be transcribed at all, because there is no entry that
could pass.

The calls are `selectRegister(side, index)` and `storeRegister(side, index)`. A selection
writes the slot's seventeen values into that end's parameters with `setValueNotifyingHost()`,
exactly as a program writes a pair, and records the slot; a store copies the end's current
effect into a slot, overwriting it, and does not change what is playing. Registers are
recycled rather than appended, so there is no cap and nothing to refuse. Selecting a factory
program clears the pairing, because its ends no longer come from the bank - the pairing would
otherwise name a slot that is not playing.

The bank travels in the state as a versioned `REGISTERS` element:

```xml
<REGISTERS version="1" a="5" b="31">
  <REGISTER index="4" p0="250.0" p1="160.0" ... p16="0.0"/>
</REGISTERS>
```

Only the slots the user has stored are written. The store is the record: a per-slot flag, set
by `storeRegister()` and by a row the loader reads, is what the writer and the provenance ask,
not a comparison with the shipped effect. A comparison cannot say what the flag can: a slot
whose stored values happen to equal the preset it ships with looked untouched, so the store's
provenance vanished across a reload, and ownership was re-derived from a table that changes with
every reading. The loader starts every slot from the build's table, so a slot it never sees is
the preset by construction and keeps following the table across builds - a later reading, or a
changed seed, reaches every slot the project never stored into. A project that stored nothing
carries the pairing and no slot values at all, and one that stored two carries two rows. The 32
presets add nothing to a state - they are factory content, not project data - and the writer no
longer has to know anything about the table to decide what a project owns.

Values are doubles for the same reason the removed bank used them: a float widens exactly and
reads back the same. On load the element is lifted out before the parameter tree sees it; a
version this build does not know, or no element at all, leaves every slot holding its preset
rather than guessing. The restored pairing is a record, not an instruction: the state's
parameters are the patch, so loading does not write the slots over them - the same rule the
`currentProgram` index follows. A register selection leaves that index alone too, so the patch
keeps the name of the row it was last loaded from, the way an edit does.

### The editor's register controls

Each panel carries the bank at its top: a `Register` chooser listing the 32 slots in the
unit's numbering, and a `Store` button beside it. Picking a slot loads it into that end and
records the pairing - the same two calls the check drives below. The number stays after an
edit, so the end still says which register it came from while its knobs hold something else;
`Store` writes that something else back into that slot, which is how a patch is kept. With no
slot shown - a new instance, or an end loaded from a factory program - the box reads `No
register` and `Store` stays disabled, because there is nowhere to write. Slot i is
shown as Register i+1, so the box naming `Register 5` means the pairing index is 4.

The box follows the processor the way the program box does: the 10 Hz timer only rewrites
the selection when the processor's pairing moved - a factory program clearing it, a restored
state bringing it back - because the box's own change is asynchronous and snapping it back
would drop the pick before its handler ran. The register row costs 24 px at the top of each
panel, and the summary needs room beside the number, so the window is now 620x798.

This row is the standalone's only way into the bank, so the check builds the editor
off-screen and drives it, and the same sequence was run in the running standalone through UI
Automation. In the check: `Register 5` in A's chooser pairs slot 4 and makes the box read
`Register 5`, editing the A delay and invoking `Store A` puts 250 ms into the slot, and a
factory program clears both choosers and disables the stores. In the standalone, starting
from `Slapback` (A delay 120.00 ms): the chooser loaded slot 5 (A delay 0.00, the neutral
slot), the delay was set to 250.00 and stored, `Init` cleared the box and disabled the
store, and choosing `Register 5` again brought 250.00 back - which is the bank doing its job
in the app, not only in the check.

`MorphFXRegisterCheck` links the processor, because a host has no call into the bank and can
only carry the state, and drives the same calls:

```
register state: 32 slots, paired A=-1 B=-1, slot 31 A delay 180.00 ms
register bytes: 1337 with no stored slot, 2020 with 2 stored slots
RESULT registers=ok
```

That block is the register slice's own run, bytes included; the current byte figures, and the
build they were measured at, are in the state-size paragraph below. One hundred and four checks,
exit 0. A slot is read the way a user reaches it - select it into an end,
then read the parameters - so a slot the selection cannot play fails even when its bytes are
right. Every slot is also compared with the effect it ships with, so transcribing a sheet row
cannot make the check wrong about the slots it did not touch; the values sources state are read
back through the bank instead - slot 1 must play 1A's 0 and slot 26 must play Choir B's 16/63 -
so a fill that ignored the dump, or a table whose rows moved, fails there. That replaced the
check's private look into the slot array, so the accessor behind it (`getRegisterValues()`) is
gone from the processor, and the trivial `getNumRegisters()` went with it: callers use
`kNumRegisters` and the selection path. The cases that carry weight are the pairing (A and B
choose different slots, each end plays its own, a factory program clears both), the store (it
copies and does not select), the round trip (slot 5 holds Slapback's A end, slot 31 its B end,
and a fresh instance reads both plus the pairing back), the sizes (an empty bank writes no
rows, one store writes exactly one row and it names the slot that store wrote, and the two
stored slots add their values), and the editor block described above. The rest were merged or
cut where they only re-asserted a return value or repeated a claim made one line earlier.

The last three cases are the paths this build's writer never produces, which is where a
writer and a reader can disagree without anything above noticing: a state with no `REGISTERS`
element (an older project, or one from before the bank) leaves both ends unpaired, the bank
neutral and the parameters recalled; a `version="2"` element is not guessed at, its slot
values are ignored, and the next save writes this build's version-1 element with no rows, so
the unknown layout cannot leak forward; and a `REGISTER` row carrying only `p0` keeps that
value and reads the rest as neutral rather than as zero or a stale slot. The check was also
run against two deliberate breaks: pairing not recorded failed six cases and storing not
copying failed ten, the editor block among them, before both were restored.

The same three paths are driven through the host's own state handling as well, because the
check above calls `setStateInformation()` directly and a host reaches it through the VST3
wrapper. `MorphFXHostCheck` builds each path at the wrapper's level - a hosted VST3 keeps the
component's bytes base64-encoded under `<IComponent>` - and hands it to an instance's
`setStateInformation()`: no element, `version="2"` carrying a 300 ms row, and a row carrying
only `p0`. The instance's next save is the read, because a hosted plugin has no bank API. The
two ignored states are loaded over an instance that already holds a slot, so a load that
skipped the reset cannot pass by having done nothing, and their banks must come back as the
baseline's - compared as the writer emits the element, pairing attributes and rows together.
The truncated one must write back slot 5 with `p0` at 300, its other sixteen values at the
effect that slot ships with (read through `shippedRegister()`, so a preset filled in later
makes the row's missing values different without making the check wrong), and no rows beyond
the baseline's plus that one - the baseline's being none, because the presets the bank ships
with are not written. The check also moves the A delay before each load, so a state that never
applied cannot pass as recalled. `regstate=ok` is that line, and it bites: accepting
`version="2"` in the reader failed the unknown-version path, defaulting a truncated row's
missing values to zero failed the truncated one, and dropping the reset before the element is
looked up failed both ignored paths.

A project that stored nothing pays 1356 bytes for the parameters, the root's `resolvedBpm` and
the pairing element; the two stored slots add 683 bytes to it (2039), and the host check, which
stores no register, reports 2012 bytes with its last program loaded - the morph timing a row
with rates derives is a longer number in the state than the 1000 ms default, so the figure
follows the program. All three are the Debug build at this tree, measured after the
free-delay-line slice (HEAD `b8196de` plus that slice's uncommitted work), where
`MorphFXRegisterCheck` prints `register bytes:` and exits 0 and `MorphFXHostCheck`, run
against the built VST3, prints `state: 2012 bytes` and exits 0.

#### Register names: numbers, decided

The open question was whether a register gets a user name. It does not: the bank and its
chooser stay numbered, for three reasons.

- **A name is the one thing that cannot ship.** The 32 slots will hold the source's presets,
  and `Phase-3-Source-Matrix.md` item 7 is explicit: those names are Lexicon's, the review has
  not happened, and none of them may appear in shipped UI or docs until it does. A name field
  invites exactly that - the obvious thing to type into it is the preset's own name - and from
  then on that text travels in project state, screenshots and support mail. A number is a
  position, which is the bank's structure and borrowed from no one.
- **A name would be the only part of a register that is not the effect.** Everything else in a
  slot is the seventeen parameter values: copied out of an end on store, written into the
  parameters on select. A name needs a field in `REGISTERS`, a version question of its own, a
  rename path, and a rule for whether storing over a slot keeps its old name. None of that is
  in the source's use of the bank, and task 6 exists to make the presets reachable.
- **The review can still reorder the bank.** Task 4's inventory is provisional. Because a
  register is identified by its position, a reviewed inventory can replace what sits in slot
  5 without touching the chooser, the state or the check; a stored name would outlive the
  contents it named.

Nothing follows for the state: `REGISTERS` gains no attribute, `version` stays 1, and there is
no new element. `changeProgramName()` keeps ignoring renames and the host program list stays
the factory pairs, so the editor's chooser is the only place a register appears. If user names
become a requirement later, the smallest shape is a name beside the number under a new
version, with the number still the identifier and the legal review still governing what a
name may default to; nothing in this decision forecloses that.

**What the chooser shows instead of a name.** The number stays the identifier, and beside it a
short summary generated from the slot's own values, so two slots can be told apart without
selecting each one first:

- `Register 5 - 120/160 ms` - the A and B delay times, the first two program parameters and
  the pair's signature.
- `Register 5 - empty` - a stored slot holding the neutral effect.
- `Register 13 - provisional` - a slot the project has never stored into, still playing the
  handoff's seeds. The provenance is per slot and appears in the list itself, so the bank can
  be surveyed without selecting each slot to read the panel heading. `describeRegister()` is
  the one place it is decided: a provisional slot returns its provenance instead of a delay
  summary that the seeds leave at `0/0 ms`.

The summary is built when the popup opens, from the values, and is never stored: it cannot
drift from the bank, needs no migration, and says what is in the slot rather than what someone
typed. The displayed number is one-based - `Register 5` is slot index 4, the value the pairing
stores - the same offset this document and the check already use.

The suffix is built. `describeRegister(index)` on the processor returns `provisional` for a
slot the project has never stored, `empty` for a stored slot still within half a parameter step
of the neutral effect - the resolution a selection writes at - and otherwise the two echoes as
`<a>/<b> ms`, rounded from the slot's own values; an index outside the bank returns nothing.
It reads the slot each time it is called and caches nothing. The chooser is a `ComboBox` whose
`showPopup()` rebuilds its item texts first, so the bank is re-read every time the list opens,
and a store made while the list is open appears the next time it does. A box that has never
been opened holds the number alone; from the first opening on it holds its selected item's
text, number and summary. The list, opened from the check, drew thirty-two items: eight
`0/0 ms` for the sides a source fills, `empty` for the rest, and the slot the check had stored
at `250/0 ms`. The text never reaches the state, which the check verifies by comparing a save
taken before and after a refresh. Most slots still hold the neutral effect - 24 of the
32 today - so most items read `empty`; the eight a source fills read `0/0 ms` until echoes are
stored in them.

#### What remains for task 6

Built: the 32-slot bank, the presets the dump fills it with, free pairing, storing from
either end, the versioned state element with its round trip, the editor's per-side chooser,
store and summary, and the numbering decision above. Not built:

- **The values the sources do not print.** 509 of the dump's 512 cells;
  `Phase-3-Preset-Sheet.csv` is the reading sheet, and each transcribed value is one line in
  `kPresetDump`.
- **A host-list indication.** The program list stays the factory pairs; a project playing a
  register pairing has no name in it, and `changeProgramName()` still ignores renames.

## Preset import/export (task 7)

The common schema did not exist, so this task defined it: `docs/Preset-Schema.md` is version 1,
JSON under the name `morphfx-engine-preset`, extension `.mfxp`. A preset is one A/B pair - both
ends' seventeen program values in engine units and the three morph controls - and nothing else.
The register bank and pairing stay project state (a preset has to load into an instance with a
different bank), and the program index and tempo divisions stay out too: the table's divisions
are factory-row data, and a version-1 preset has no per-instance sync setting to carry them, so
its delays are absolute milliseconds and sound the same at any tempo. Parameter keys are the
adapter's stable ids (`a7`, `b12`), never display names or array positions.

The adapter is the first reader and writer (`Source/PresetSchema.{h,cpp}`,
`PluginProcessor::presetAsJson()` / `applyPresetJson()` / `savePresetToFile()` /
`loadPresetFromFile()`). The document is validated whole before anything is written, so a
refused import changes nothing; a value outside its parameter's range is refused rather than
clamped, because clamping would import a sound nobody wrote; unknown keys are ignored so a
document from a later build still opens with the fields this one knows. An import clears the
register pairing because the pair no longer comes from a slot, and leaves the host's program
index alone because the host still needs one.

The tempo path needed one new fact. A program row's divisions re-resolve when the host tempo
changes; an imported pair has none, so both imported ends are excluded from that write, or a
tempo change would overwrite the document with a row that no longer describes it. The flag is
per end (`m_importedEnd`), is cleared by a program load and by a selection of that end from the
bank, and travels in the project state as `importedA` / `importedB` on the root - missing reads
as false, which is right for every project written before it existed. Without that state the
pair would be absolute until the project was reopened and relative afterwards.

The tempo path gained a second root attribute for the same reason. A delay line a hand or a host
moved stops following its row's division, which is decided by comparing the line with the value
the last resolve wrote; the tempo that resolve used therefore has to survive a save, or a
project opened at another tempo would read every line as the user's. `resolvedBpm` carries it,
missing reads as 0, and the first tempo change then re-resolves every divided line.

The editor has **Export** and **Import** in the program row, both using an asynchronous
`FileChooser` (the message thread is never blocked, and no modal loop is enabled for the plugin
target). `MorphFXPresetCheck` is the check: document shape; the document's numbers are the
values the parameters actually hold; a full round trip of all 34 program values and the three
morph controls; the pairing cleared and the program index kept; eight refused documents each
leaving every parameter unchanged, with the version refusal naming the version; an unknown key
accepted; absolute delays surviving a tempo change and a project save/reload; and a file
round trip. Run at this tree: `MorphFXPresetCheck` 30 PASS / 0 FAIL (`preset=ok`, exit 0),
with `MorphFXRegisterCheck` passing (`registers=ok`; 81 when this slice landed) and
`MorphFXProgramCheck` still 46 PASS (`progbox=ok`). The checks construct the editor, but
nobody opened either file dialog: the chooser callbacks, the `.mfxp` extension being appended
and the refusal alert are not exercised. The same tree builds through `build/all_build.bat`
with exit 0: the plugin targets recompiled `PresetSchema.cpp`, `PluginEditor.cpp` and
`PluginProcessor.cpp` and relinked the VST3 (`MorphFX.vst3`) and the standalone
(`MorphFX.exe`), so the slice compiles outside the console checks; `DelayTest` was already
current and reported no work, as the core is not part of this change. The build is Debug only.

What it does not do: there is no preset browser, name or factory preset library - these are
files, exported and imported one at a time - and the HaloLoop reader is Phase 5, so the schema
has one implementation, not two that agree.

## Not done yet

`Phase-3-Completion-Report.md` is the record of what this phase has closed and what is still
open; this is the short form.

- **The stored preset values** (task 4): three of the 512 cells are read - 1A's MIX and
  ECHO 1 and Choir B's MIX - and the rest are the handoff's seeds, which is why the slots
  holding them read as provisional. `Phase-3-Preset-Sheet.csv` is the reading sheet. The
  inventory and the decisions are in `Phase-3-Source-Matrix.md` and
  `Phase-3-Control-Mapping.md`, and the mapping is implemented.
- **A host-list indication for a register pairing**, and **regression tests per Classic
  configuration** (task 8) and **hardware comparisons** (task 9), which need the real
  inventory and a unit.
