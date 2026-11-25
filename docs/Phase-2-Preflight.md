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

Consequence: the VST3 SDK no longer forces a licence choice in this project. Only
JUCE's does, and only for distribution: an open-source adapter under AGPLv3 costs
nothing, a commercial JUCE licence buys the right to ship it closed.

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
three rotary controls and a timed morph to A or B. Program parameters are derived
from the A/B configurations and are not automatable yet - that, and persisting those
configurations in state, is the next piece.

### Build result

Configured and built in Debug on this machine, both targets:

```bat
cmake -S adapter -B build\adapter -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build\adapter --target MorphFX_VST3 MorphFX_Standalone
```

- VST3 bundle: `build\adapter\MorphFX_artefacts\Debug\VST3\MorphFX.vst3`
  (`Contents\x86_64-win\MorphFX.vst3`).
- Standalone: `build\adapter\MorphFX_artefacts\Debug\Standalone\MorphFX.exe`, which is
  the host-free smoke test.

Two problems surfaced while getting there, both fixed in the tree:

1. `CMake Error: ... Missing variable is: CMAKE_C_COMPILE_OBJECT`. `juce_add_plugin`'s
   generated steps use it, and it only exists when C is an enabled language, so the
   adapter declares `LANGUAGES C CXX` (the core alone needs only CXX).
2. `LNK2019: unresolved external symbol createPluginFilter` when linking the
   Standalone. Every JUCE plugin wrapper links that entry point; `PluginProcessor.cpp`
   now defines it.

**Not yet done:** loading the VST3 in REAPER. The bundle has to be offered to REAPER's
VST scan (Options > Preferences > Plug-ins > VST > add
`build\adapter\MorphFX_artefacts\Debug\VST3`, then "Re-scan"), which is task 14 and the
next step after this one. Nothing in the plugin has been exercised inside a host yet:
build success is not load success.
