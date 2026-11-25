# MorphFX --- Implementation Plan

**Status:** Proposed phased plan; Phase 0 review is mandatory.

## 1. Delivery strategy

Build a single C++ DSP engine and expose it through: - VST3 plugin and
standalone application using JUCE. - Native Windows DLL and C ABI for
HaloLoop.

Deliver a small functioning plugin early. Do not postpone host
integration until all effects are implemented.

## 2. Phase 0 --- Repository and environment assessment (mandatory)

This is a review phase, not a feature implementation phase.

Inspect: - Current MorphFX repository contents and build system. -
Existing HaloLoop solution, audio engine, callback, buffer format,
sample-rate and block-size behavior. - Existing ASIO/device abstractions
and effect insertion model. - Current C# interop conventions, if any. -
Existing tests, CI, formatting and compiler toolchains. - Installed
Visual Studio, MSVC, CMake, Windows SDK and Git versions. - JUCE
availability, version, licensing choice and plugin build requirements. -
VST3 SDK/toolchain requirements. - Target Windows versions and
architecture (x64 initially unless evidence requires otherwise).

Deliver: 1. Repository inventory. 2. HaloLoop audio-pipeline diagram and
integration findings. 3. Build-environment report with verified
versions. 4. Dependency/licensing report. 5. Proposed repository
structure mapped to actual code. 6. Risks, unknowns and recommended
changes to this plan. 7. Phase 1 implementation checklist.

Acceptance: - No assumptions about HaloLoop internals remain
unverified. - A clean baseline build is demonstrated where applicable. -
No production code is changed unless required to establish a minimal
build/test harness and explicitly approved.

## 3. Phase 1 --- DSP foundation

Scope: - CMake C++20 library skeleton. - Engine lifecycle and processing
API. - Audio buffer/channel conventions. - Parameter IDs and smoothing
foundation. - Delay line with safe interpolation. - Two delay
instances. - Feedback and cross-feedback. - Basic LFO. - Basic
filters. - Minimal DSP test host or offline renderer. - Unit tests and
performance baseline.

Acceptance: - Builds from a clean checkout using documented commands. -
Processes mono/stereo buffers without allocations in process(). - Delay
timing is within a documented tolerance. - Feedback remains bounded
under defined stress tests. - LFO frequency/depth tests pass. -
Sample-rate and block-size changes are handled safely. - No
audio-framework dependency in the core library.

## 4. Phase 2 --- Morphing engine and first VST3

Scope: - A/B engine configurations. - Stable parameter identifiers. -
Parameter interpolation with per-parameter policies. - Morph duration,
curve and manual position. - Reversal/retrigger behavior. - Topology
transition prototype for different graphs. - Minimal JUCE VST3
adapter. - Basic plugin UI with A/B selection, morph position, time and
mix. - Host automation and state save/restore.

Acceptance: - A-to-B, B-to-A and manual morph work. - Shared topology
changes are smooth and parameter-accurate. - Different topologies
transition without clicks or unbounded output. - Plugin loads in at
least one verified VST3 host. - Host automation and project recall
work. - Engine processing remains allocation-free. - CPU cost is
measured for single-graph and dual-graph morph.

## 5. Phase 3 --- Classic mode

Scope: - Verify original control model, preset/pair inventory and
parameter behavior from reliable documentation and hardware
references. - Implement Classic control mapping. - Implement the
required classic DSP combinations. - Build the 16 A/B pair structure and
32 program configurations, subject to verified source material. -
Implement classic-style morph timing and user registers. -
Capture/organize reference recordings if original hardware is
available. - Document deviations and uncertain behavior.

Acceptance: - All implemented Classic programs load and process. -
Control ranges and mappings are documented. - A/B transitions behave
consistently. - Presets survive save/reload. - No unsupported claim of
exact hardware equivalence. - Reference comparisons and known
differences are documented.

## 6. Phase 4 --- Modern mode

Scope: - Expanded delay/feedback structures. - Additional modulation
sources. - Modulation matrix. - Pitch processing. - Expanded filters and
reverb. - Modern graph configuration. - Randomization with
constraints. - Additional morph curves and transition policies. - Preset
authoring and validation.

Acceptance: - Modern graph configurations validate before activation. -
CPU/memory limits are enforced. - Randomization cannot create invalid or
unsafe configurations. - Modulation routing is deterministic and
testable. - Presets are versioned and portable between plugin and
HaloLoop. - No audio-thread allocations during graph transitions.

## 7. Phase 5 --- Plugin, standalone and HaloLoop integration

Scope: - Complete VST3 parameter, state, MIDI and UI integration. -
Standalone app using same engine. - Native DLL exposing C ABI. - C#
P/Invoke wrapper or existing interop pattern. - HaloLoop effect adapter
and UI. - Preset interchange. - Error/status reporting outside audio
callback. - Installation and deployment layout.

Acceptance: - VST3 and HaloLoop produce matching output for identical
engine state and input. - HaloLoop can create, process, update, reset
and destroy engine instances safely. - No managed allocations or
blocking calls in HaloLoop audio callback attributable to bridge. - DLL
deployment and architecture match HaloLoop process architecture. -
Plugin host state recall and HaloLoop preset recall work. - No
duplicated DSP implementation.

## 8. Phase 6 --- Verification, optimization and release

Scope: - Automated DSP regression suite. - Long-duration and stress
testing. - Host compatibility testing. - CPU profiling and
optimization. - Feedback/output safety review. - UI/accessibility
polish. - Installer/package creation. - Documentation and release
notes. - Dependency and license audit.

Acceptance: - All release-blocking tests pass. - No known audio-thread
allocation/blocking defects. - No crashes in defined stress tests. - CPU
benchmark results are recorded on named hardware. - Plugin validation
and host tests pass. - Preset compatibility/migration tests pass. -
Third-party and trademark/legal review is complete. - Reproducible build
instructions are published.

## 9. Cross-phase engineering gates

Every phase must include: - Code review against architecture. - Build
from a clean state. - Unit and integration tests relevant to changed
code. - Audio-thread safety review. - Performance measurement where
processing changes. - Updated documentation. - Known limitations and
deferred work. - A concise completion report with file list and test
evidence.

Do not silently skip failing tests. Do not claim a test passed unless it
was run and its result recorded.

## 10. Risk register

  -----------------------------------------------------------------------
  Risk                                Mitigation
  ----------------------------------- -----------------------------------
  Original algorithms undocumented    Use manuals, hardware recordings
                                      and independent listening tests;
                                      document approximations

  Morph topology transitions consume  Limit graph size; benchmark
  too much CPU                        dual-graph operation; graceful
                                      fallback

  Feedback instability                Bound gains, test worst cases,
                                      provide output protection

  C#/native interop glitches          Keep ABI small; preallocate; test
                                      callback behavior and lifetime

  JUCE/VST3 licensing or              Verify before implementation and
  compatibility changes               release

  Preset format changes               Version schema and provide
                                      migration tests

  Scope expands excessively           Keep Classic and Modern milestones
                                      separate; defer optional modules

  Host differences                    Test multiple hosts and use JUCE
                                      abstractions appropriately
  -----------------------------------------------------------------------

## 11. Release milestones

-   **Prototype:** Engine, two delays, feedback, modulation and basic
    morph.
-   **Alpha:** VST3 loads in a verified host; parameter morphing works.
-   **Classic beta:** Classic program inventory and controls
    implemented.
-   **Modern beta:** Expanded graph/modulation features implemented.
-   **Integration beta:** HaloLoop DLL integration works.
-   **Release candidate:** Regression, compatibility, licensing and
    packaging gates pass.
