# Phase 2 preflight: the VST3 adapter

The Phase 2 plan puts a preflight before the adapter tasks (11-14): confirm the JUCE
version and licensing, confirm the VST3 build requirements, and verify at least one
host to test in. This records what was checked on 2026-11-25 and what is still open.

## Licensing

**JUCE is dual-licensed: AGPLv3 or a commercial JUCE licence.** `LICENSE.md` at
JUCE 8.0.9 states that the framework modules are dual-licensed under the AGPLv3 and
the commercial JUCE licence, and the JUCE 8 EULA defines the commercial tiers
(Starter, Indie, Pro, Educational, by revenue). Under the AGPLv3, conveying a binary
to someone else carries the obligation to offer the complete corresponding source
under the AGPLv3; use inside an organisation that is not conveyed stays within the
licence. A commercial licence is what a closed-source distribution needs. From JUCE 8
the entity that owns the product holds the licence, not individual contributors.

**The VST3 SDK is MIT now.** The Steinberg SDK repository states that the MIT licence
is the current one and that GPLv3 and the Steinberg proprietary licence are no longer
available, and MIT requires only that the copyright and licence text travel with
copies - no source disclosure. Steinberg's developer-portal licensing FAQ still
describes the older GPLv3/proprietary scheme, so the SDK's own `LICENSE` at the tag
we pin is the authority; check it when vendoring rather than trusting either page.

**Corrected in Phase 5.** That check, made against the copy JUCE 8.0.9 actually ships
(`f72bad64`), does not bear the MIT reading out: the SDK is 3-clause BSD in `base/` and
`public.sdk/`, and dual Steinberg-proprietary/GPLv3 in `pluginterfaces/`. Section 4 of
`Phase-5-Preflight.md` records the files and what the split fixes for packaging.

Consequence, which the corrected reading keeps: the VST3 SDK does not force an
additional licence choice in this project - an AGPLv3 adapter takes its GPLv3 branch -
so only JUCE's licence does, and only for distribution: an open-source adapter under
AGPLv3 costs nothing, a commercial JUCE licence buys the right to ship it closed.

## Build requirements

- **JUCE 8** with the CMake API: `juce_add_plugin(... FORMATS VST3 Standalone ...)`.
  `Standalone` is worth building from the start because it gives a host-free smoke
  test of the same code path before a DAW is involved.
- **CMake 3.22 or newer** is what JUCE requires. This project declares
  `cmake_minimum_required(VERSION 3.20)`, so the adapter's own CMakeLists must require
  3.22 and the top-level minimum should be raised when the adapter lands.
- **Toolchain present:** VS 18 BuildTools with the C++20 toolset, which builds the
  core and its 60 tests today.
- **Nothing is vendored yet:** the repository contains no JUCE and no VST3 SDK, and
  `CMakeLists.txt` references neither. The proposal is an `adapter/` CMake project
  that pulls a pinned JUCE release tag (FetchContent pinned to a release, or a
  submodule - not a moving branch), links the core as a static library, and lets
  JUCE bring its own VST3 SDK copy so there is exactly one SDK and one licence text.
  The core keeps building and testing without JUCE, which is the constraint the whole
  design rests on.

## Host

**REAPER**, installed at `C:\Program Files\REAPER (x64)\reaper.exe`. Task 14 is
verified there: VST3 on Windows, no iLok, and a detailed plug-in log. The Phase 2
acceptance criterion is "VST3 loads in at least one verified host", so one host is
enough for now.

## What the adapter gets from the core

- **Automation contract:** `ParameterId` 0-11 in `Parameter.h` - delay times, feedback,
  cross-feedback, LFO frequency and depth, filter cutoff and resonance, morph position,
  curve and duration. Ids are the persisted contract; names and indices must not be.
- **Control surface:** `beginChange()`, `adoptPending()`, `collectRetired()`, and the
  retirement diagnostics from the last pass. The adapter is the caller that has to run
  the retirement timer, and `retirementStallReports()` plus the stderr line now tell it
  when it has forgotten.
- **Missing for task 13:** nothing serialises state yet. There is no parameter
  snapshot, no preset parse and no version field, so host automation recall has nothing
  to save into until that exists.

## Decisions

1. **JUCE licence path: AGPLv3.** The adapter's source is published under the AGPLv3.
   No commercial licence is bought unless the plugin is ever distributed closed-source.
2. **Test host: REAPER.** See above.

## Adapter scaffold (this step)

`adapter/` is its own CMake project (3.22 minimum, as JUCE requires) that fetches JUCE
at the pinned `8.0.9` tag and adds `src/Core` as `MorphFXCore`. Build targets are
`MorphFX_VST3` and `MorphFX_Standalone`.

What it does today: `PluginProcessor` owns a `CoreEngine` and a `MorphController`,
interleaves the host buffer into the core's contract, publishes the automated morph
controls (position, curve, duration) and runs `advance()`/`process()`; the editor is
three rotary controls and a timed morph to A or B.

The A/B programs are automatable as well: every parameter except the three morph
controls is exposed twice, as `a<id>` and `b<id>`, so a host can automate A's delay
time and B's feedback independently. Each block folds those values into the controller's
configurations and `advance()` republishes them for the current position, so editing a
program is audible without moving the morph.

The parameters are the single source of truth, and that includes the two configurations:
state is the parameter tree alone, with every value under its `a<id>` / `b<id>` id, and
both configurations are derived from it on load and rebuilt every block. A second copy
of the programs in the state was tried and removed. It was equal to the parameters by
construction at save - `getStateInformation()` wrote both from the same two configs -
and on load it could only overwrite what had just been read, while pushing it back into
the parameters told the host that eighteen parameters had been edited.
The editor shows them: three morph rotaries with the timed A/B buttons, then two panels,
one per morph end, each opening with its register chooser and store, then a labelled rotary
per program parameter bound to its `a<id>` / `b<id>` parameter. Editing a rotary is the same
path as automation - the parameter changes and the next block folds it into the configuration.

Each rotary's text box is sized from the strings its own range can produce. The
measurement calls the same `parameterText()`, scans the whole travel rather than the two
endpoints (rounding to two decimals can add a digit at the top of a range), and uses the
label font JUCE draws a text box with - 15 px, which the box's own label reports, not
the 14 px box height. Measured from the running editor, the widest string is 59.4 px
("20000.00", "30000.00") and the boxes come out 44-66 px in 86 px panel cells and
157 px morph cells, all with the text at its natural width. An earlier version measured
at 13 px, which left the widest box 2 px narrower than the string it draws - enough for
JUCE's fitted text to squeeze the digits rather than draw them at size.

Filter Cutoff, LFO Rate and Filter Resonance are laid out by ratio rather than in even
units. The core parameter table carries a `NormalisationCurve`, `normaliseParameter()`
and `denormaliseParameter()` honour it, and the adapter builds its `NormalisableRange`
from those two functions through JUCE's remap callbacks, so the host, the editor and the
core cannot disagree about what 0.5 means. Linear was the wrong layout for a frequency
or a Q: 0.5 of the travel was 10010 Hz, the top octave held half the knob and everything
below 2 kHz shared a tenth of it. It is now 632.46 Hz, and an octave costs the same
travel wherever it sits.

That leaves saved state untouched and host automation changed. The APVTS stores
denormalised values, so a preset holding `a7 = 3500` still loads 3500 Hz whatever the
curve is. A host stores automation lanes in normalised units, so the same lane point
means a different frequency now - the cost was zero only because no project has ever
held this plugin, and it will not be zero again once one does.

### Build result

Configured and built in Debug on this machine. The plugin targets and both console
checks come from the adapter's configure; DelayTest is the core project's own target in
its own build tree:

```bat
:: from the repository root, in a VS developer shell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build

cmake -S adapter -B build\adapter -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build\adapter --target MorphFX_VST3 MorphFX_Standalone MorphFXHostCheck MorphFXProgramCheck MorphFXRegisterCheck
```

- VST3 bundle: `build\adapter\MorphFX_artefacts\Debug\VST3\MorphFX.vst3`
  (`Contents\x86_64-win\MorphFX.vst3`).
- Standalone: `build\adapter\MorphFX_artefacts\Debug\Standalone\MorphFX.exe`, which is
  the host-free smoke test.
- Host check: `build\adapter\MorphFXHostCheck_artefacts\Debug\MorphFXHostCheck.exe`.
- Program check: `build\adapter\MorphFXProgramCheck_artefacts\Debug\MorphFXProgramCheck.exe`.
- Register check: `build\adapter\MorphFXRegisterCheck_artefacts\Debug\MorphFXRegisterCheck.exe`.

The checks are separate console binaries, not part of the `.vst3`.

Two problems surfaced while getting there, both fixed in the tree:

1. `CMake Error: ... Missing variable is: CMAKE_C_COMPILE_OBJECT`. `juce_add_plugin`'s
   generated steps use it, and it only exists when C is an enabled language, so the
   adapter declares `LANGUAGES C CXX` (the core alone needs only CXX).
2. `LNK2019: unresolved external symbol createPluginFilter` when linking the
   Standalone. Every JUCE plugin wrapper links that entry point; `PluginProcessor.cpp`
   now defines it.

### Test commands

```bat
:: core
build\src\Tests\DelayTests\DelayTest.exe

:: adapter, against the plugin this tree just built
build\adapter\MorphFXHostCheck_artefacts\Debug\MorphFXHostCheck.exe build\adapter\MorphFX_artefacts\Debug\VST3\MorphFX.vst3
build\adapter\MorphFXProgramCheck_artefacts\Debug\MorphFXProgramCheck.exe
build\adapter\MorphFXRegisterCheck_artefacts\Debug\MorphFXRegisterCheck.exe
```

The host check takes the built `.vst3` as its argument and loads it the way a host does;
the other commands construct what they test. Each prints its lines and exits 0 on success.

- **`DelayTest`** - The core alone: delay timing across sample rates, feedback and
  cross-feedback bounds, filter, LFOs, morph interpolation, the allocation probe and the
  graph-state handoff. No JUCE, no adapter.
- **`MorphFXHostCheck <vst3>`** - The built plugin through JUCE's VST3 hosting: instantiation,
  the 39 host parameters, processing and the sound, mix, path levels, the second LFO, the
  envelope, reset, the program list with its bank and envelope assignments, state recall
  including the program index, cutoff mapping, typed text, the destination's text, and the
  register bank's three state paths through the VST3 wrapper: no element, an unknown version,
  and a truncated slot.
- **`MorphFXProgramCheck`** - The factory program list and the editor's program box: a
  selection writes the row's values into the parameters absolutely, a pick in the box reaches
  the same call and moves the controls, no row can be renamed, and the program index survives
  the state round trip. Also the echo divisions: a program's divisions resolve against the
  tempo in force at load, a tempo change re-resolves them on an unpaired end while leaving a
  register-paired end alone, a program without divisions keeps its milliseconds, and the
  resolver treats 0 as no division and clamps to the delay range. Also the morph timing: the
  two rates' ramp law at the panel's decades and both curve clamps, a row with rates writing
  its derived duration and curve, a row without rates leaving an automated duration alone, and
  re-selecting a row writing its timing again.
- **`MorphFXRegisterCheck`** - The user bank: 32 single-effect slots holding the presets task
  4's dump fills them with, the handoff's provisional seeds in the cells the dump leaves
  unread (a verified cell winning over the seed of the same cell) with the panel heading
  naming a provisional slot and dropping the note after a store, free A/B pairing, storing
  either end into a slot, refused bad input, the versioned `REGISTERS` element round-tripping
  slots and pairing into a fresh instance, only slots the user has stored being written (a
  store of one slot writes exactly one row naming that slot, and a slot stored back unchanged
  keeps its provenance across a reload), the editor's per-side chooser and store (a pick pairs
  the slot, an edited end stores into it, a factory program clears both choosers, the list
  names each slot still holding provisional seeds, and the list's per-slot summary is rebuilt
  when it opens without touching the state), one bank read-back per transcribed preset value,
  with a coverage check that every filled dump cell has one, the echo columns resolved from
  verified cells against the tempo at fill time (an un-stored slot follows a tempo change, a
  playing end's parameters are left as they play, a stored slot keeps the milliseconds it was
  stored with, and a seed's echo value never reaches a slot), and the state paths the writer
  never produces: a missing element, an unknown version and a truncated slot. Every slot's
  seventeen values are also compared with the committed `BankValues.txt`, so a sheet edit is a
  diff rather than a number the fill re-derives, and every slot is rendered into both ends to
  check it plays: a silent end or one under -60 dB of its input fails the run.

`MorphFXProgramCheck` compiles `PluginProcessor.cpp` and `PluginEditor.cpp` into its own
console binary rather than loading the plugin, because a hosted VST3 can be loaded but has
no editor to pick a program in; `MorphFXRegisterCheck` does the same to build the editor
and drive its register controls. `MorphFXHostCheck` also compiles the processor and editor,
but only for their parameter table and names: hosted VST3 parameters carry no id it can
match, so the expected register values come from the same `kProgramParameters` and
`parameterName()` the writer uses. It needs no host and no audio device; see
`Phase-3-Classic-Mode.md` for what it measured.

Only `DelayTest` is registered with CTest (`ctest --test-dir build`). The two adapter
checks are run directly, and the host check needs the path to the bundle it should load.

### Host verification

**REAPER scan path.** REAPER had never been run on this profile, so it was launched
once to create `%APPDATA%\REAPER`, then (with REAPER closed) `vstpath64` in
`REAPER.ini` was given the artefacts folder. REAPER rewrote the key on exit and kept
it, appending its own defaults:

```
vstpath64=C:\Development\MorpheusFX\build\adapter\MorphFX_artefacts\Debug\VST3;%COMMONPROGRAMFILES%\VST3;%LOCALAPPDATA%\Programs\Common\VST3
```

**Scan result.** On the next launch REAPER scanned the new folder and wrote the plugin
into its cache (`%APPDATA%\REAPER\reaper-vstplugins64.ini`):

```
MorphFX.vst3=E0D76224357DDD01,1018394932{ABCDEF019182FAEB4D6678314D667832,MorphFX (MorphFX)
```

The class id carries the `Mfx1` / `Mfx2` manufacturer and plug-in codes from
`adapter/CMakeLists.txt`, so the binary REAPER found is the one this tree builds.

**Processing and state, through a host.** `adapter/Tests/HostCheck.cpp` (target
`MorphFXHostCheck`) loads the same `.vst3` with JUCE's VST3 hosting code and reports:

```
found: MorphFX (VST3)
load: ok
parameters: 23
  ... 3 morph controls, 18 program parameters (A: / B: ...), 1 Bypass, 1 Program
cutoff mapping: 0.5 -> "632.46" (two decimals yes, expected 632.46, geometric middle 632.46)
typed text: "632.46" -> 0.5000 normalised (expected 0.5000)
process: finite=yes output_energy=39.303238 difference_energy=89.134972
program automation: echo_energy=0.065280 pre_echo_energy=0.000000
program list: 2 programs, program 1 "Slapback": A end 120.00 -> 0.00 ms, B end 180.00 -> 375.00 ms
state: 1210 bytes
state record: single=yes (plugin_state=823 bytes, programs_child=absent, param_entries=present)
state recall: position=1.0000 (1.0000) curve=0.7800 (0.7800) duration=0.0083 (0.0083) A_delay=0.2000 (0.2000)
RESULT load=ok process=ok programs=ok bank=ok state=ok cutoff=ok typed=ok
```

`cutoff mapping` is the assertion that the host's travel is laid out logarithmically. A
hosted VST3 parameter carries no range object, so the only thing visible from outside is
the string the plugin reports for a normalised value - which is exactly what a host
displays and stores in an automation lane. Halfway along must read 632.46 Hz, the
geometric middle of 20 Hz and 20 kHz, not the 10010 Hz a linear travel gives. Building
the range flat again fails it with `0.5 -> "10010.00"` and `cutoff=FAILED`.

That string is two decimals because `PluginProcessor::parameterText()` is the text
function every parameter is built with, plus a matching string-to-value function so a
value typed into a host's field is honoured rather than rounded away on the way in. The
default for `AudioParameterFloat` is the raw float, and a host showed it in full:
`632.4555054` - more digits than a host's value column or a 14 px text box can hold.
The check therefore asserts the exact string ("632.46"), not just its numeric value.

`typed text` closes the other direction, so the parser cannot rot behind the
formatter. `getValueForText("632.46")` on the hosted parameter has to return 0.5, the
geometric middle again, and it is checked without setting the value: reading the
parameter back afterwards would only show the host's cache, which the set had just
written, and the string a value formats to is already `cutoff mapping`. The call
travels the path a host uses: host parameter -> VST3 `getParamValueByString` ->
`AudioParameterFloat`'s string-to-value function. A lost parse cannot pass as a near
miss: JUCE's fallback when a plugin does not answer strips the input to its digits and
treats 632.46 as *normalised*, which clamps to 1.0, and a parser that ignored the text
would return the default 1.0 as well. The check bites: making the parser clamp its
input the way a normalised-value reader would returns 0.0 normalised and reports
`typed=FAILED`.

`state record` is the assertion that the programs are stored once. It has to look inside
the plugin's own state rather than at the host blob: a hosted VST3 keeps its component
state in `<IComponent>` as "<length>.<base64>", so searching the host blob only ever
sees the wrapper's XML. The check decodes that level and requires the plugin's state to
contain no `MORPHFX_PROGRAMS` element; adding one back fails it
(`plugin_state=827 bytes, programs_child=present`, `state=FAILED` - the byte counts move
with the parameter values, so only the element names and the verdict are the assertion).

The state recall line covers all three morph controls and one program parameter, and
compares them at a normalised tolerance of 1e-4: a 0.01 tolerance on the duration's
0-30 s range would allow 300 ms of error, which would not tell a recalled value from
a lost one. The check bites - making `getStateInformation()` save 0.5 and 0.25 instead
of the live curve and duration produced `curve=0.5000 (0.7800)` and
`duration=0.2500 (0.0083)` and `state=FAILED`. Note that a mutation there needs a
rebuild of the `MorphFX_VST3` target: rebuilding only the host check tests the old
binary.

`program automation` is the check that automation reaches the DSP rather than just the
parameter list: with the morph at A, automating A's delay to 400 ms moves an impulse's
echo to 400 ms (energy 0.065 there, nothing before it).

Two things that check turned up: JUCE's VST3 wrapper adds a `Bypass` parameter of its
own, and a `Program` parameter for the program list that Phase 3 adds, so the count is
23 rather than 21 - and the hosted parameters do not implement
`AudioProcessorParameterWithID`, so a host-side check has to match them by name - the
ids in `Parameter.h` are the persisted contract and are not what a host surfaces here.

**Still not verified inside REAPER.** The scan proves REAPER instantiates the binary to
name it, but no REAPER project was opened, no audio was rendered through it, no
automation lane was written and no project was saved and reloaded. Those are the parts
of task 14 that still need a person at the machine.
