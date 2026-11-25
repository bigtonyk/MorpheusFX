# MorphFX --- Software Architecture

**Document status:** Proposed baseline\
**Working product name:** MorphFX\
**Primary target:** Windows\
**Primary plugin format:** VST3\
**Secondary integration:** HaloLoop native effect\
**Proposed language/build:** C++20 / CMake

## 1. Product vision

Create a real-time audio effect inspired by the Lexicon Vortex Audio
Morphing Processor, with two complementary operating modes:

-   **Classic:** Recreate the original processor's broad operating
    concept, control model, effect-pair workflow and evolving/morphing
    character. Use independently implemented DSP. Do not claim
    bit-for-bit or exact hardware emulation without evidence.
-   **Modern:** Expand the concept with additional effect structures,
    modulation sources, flexible routing, generative tools and more
    advanced morphing.

Deliver the same DSP engine through: 1. A VST3 plugin for compatible
DAWs. 2. A standalone application for development, auditioning and
potential live use. 3. A native Windows DLL called by HaloLoop's
existing C# WPF application.

The defining product capability is morphing between two effect
configurations over time, including meaningful parameter changes and,
where necessary, transitions between different processing topologies.

## 2. Non-goals for the initial release

-   Rewriting HaloLoop.
-   Replacing HaloLoop's audio backend or ASIO integration.
-   Building a general-purpose VST host inside HaloLoop.
-   Exact reproduction of undocumented proprietary Lexicon algorithms.
-   Loading original hardware firmware or copying proprietary code.
-   Implementing every possible effect before the morphing foundation is
    proven.
-   Introducing audio-thread multithreading before profiling
    demonstrates a need.
-   Requiring network access, cloud services or accounts for audio
    processing.

## 3. Architectural principles

1.  **One DSP implementation:** Plugin, standalone and HaloLoop use the
    same engine.
2.  **Host independence:** Core DSP has no dependency on JUCE, WPF, DAW
    APIs or device APIs.
3.  **Real-time safety:** No heap allocation, blocking locks, file I/O,
    logging, JSON parsing or UI calls in the audio processing path.
4.  **Explicit ownership:** Buffer, graph, preset and engine lifetimes
    are documented.
5.  **Bounded processing:** Every graph has known maximum resource
    requirements and safe feedback limits.
6.  **Deterministic configuration:** A preset fully describes the sound
    state needed to reproduce it, subject to documented
    randomization/state exceptions.
7.  **Versioned persistence:** Preset schema changes are versioned and
    migrated.
8.  **Testability:** DSP modules and morph behavior can be tested
    without a plugin host or audio device.
9.  **Incremental delivery:** Build and test after each phase; keep a
    working VST3 prototype early.
10. **Evidence-based optimization:** Profile before adding complexity or
    SIMD-specific code.

## 4. High-level architecture

``` text
DAW / VST3 host
    |
JUCE plugin adapter -----------------------+
                                            |
Standalone application / JUCE adapter ------+--> MorphFX public engine API
                                            |           |
HaloLoop C# WPF                              |       Core / DSP / Graph
    |                                       |           |
Native C ABI bridge ------------------------+       Morph / Presets
                                                        |
                                                Audio processing
```

The engine is a platform-neutral C++ library. The C ABI bridge is a thin
Windows integration layer, not a second DSP implementation.

## 5. Proposed repository layout

``` text
MorphFX/
  CMakeLists.txt
  CMakePresets.json
  README.md
  docs/
  src/
    Core/
    Parameters/
    Presets/
    Graph/
    Morph/
    DSP/
      Delay/
      Modulation/
      Filters/
      Dynamics/
      Pitch/
      Reverb/
      Saturation/
      Spatial/
    Interfaces/
      CAPI/
  plugins/
    VST3/
  apps/
    Standalone/
    DspTestHost/
  integrations/
    HaloLoop/
      NativeBridge/
      CSharp/
      docs/
  presets/
    Factory/
    UserExamples/
  tests/
    Unit/
    DSP/
    Graph/
    Morph/
    AudioRegression/
    Performance/
  third_party/
```

Adjust this layout to fit existing repository conventions after
inspection. Do not create duplicate or competing project structures if a
suitable structure already exists.

## 6. Core subsystems

### 6.1 Core engine

Responsibilities: - Initialize at a sample rate, maximum block size and
channel configuration. - Prepare and release resources outside
processing. - Process non-interleaved or explicitly documented audio
buffers. - Expose stable parameter and state APIs. - Report latency and
tail length where applicable. - Provide reset and safe bypass behavior.

The public C++ API should be small and independent of the plugin
framework.

### 6.2 DSP modules

Reusable modules include: - Delay lines and interpolation. - Multi-tap
delay. - Feedback and cross-feedback routing. - LFOs and modulation
sources. - Modulated delay / chorus / flanging / vibrato building
blocks. - Filters and resonant structures. - Envelope follower. - Pitch
processing. - Reverb. - Saturation/soft limiting. - Stereo width,
panning and routing utilities.

Implement only what is required by the current phase. Each module must
document parameter units, ranges, smoothing, state behavior, CPU cost
and test coverage.

### 6.3 Effect graph

An effect configuration is a validated graph of processing nodes and
connections. Support serial and parallel paths, explicit feedback paths,
stereo routing and modulation connections.

Do not permit arbitrary zero-delay cycles. Feedback paths must contain
an explicit delay/state boundary or another proven causal element.
Validate graph topology and resource limits before activation.

The first implementation may use a constrained graph representation
rather than a fully dynamic general-purpose graph. Favor predictable
real-time execution over maximum theoretical flexibility.

### 6.4 Morph subsystem

Owns: - A and B configuration states. - Morph position in normalized
range 0..1. - Morph duration and curve. - Parameter interpolation
policies. - Topology-transition policy. - Retrigger/reversal behavior. -
State and resource preparation.

Morphing is not merely a dry crossfade. Shared-topology graphs should
morph parameters. Different topologies may run concurrently and use a
controlled equal-power transition, subject to CPU budget and state
continuity.

### 6.5 Parameter system

Every automatable parameter requires: - Stable identifier. - Display
name and unit. - Valid range and default. -
Normalization/denormalization rules. - Smoothing policy. - Host
automation metadata where applicable. - Thread-safe update mechanism.

Do not use display names as persistent identifiers.

### 6.6 Preset system

Use a versioned, documented schema. JSON is suitable for user-facing
preset files, but parsing and validation must occur off the audio
thread. Plugin host state may use the plugin framework's state mechanism
while preserving compatibility with the common engine state model.

Presets should represent mode, A/B configurations, graph descriptions,
parameter values, modulation routes, morph settings, tempo behavior and
schema version. Do not persist transient audio buffers unless a specific
feature requires it.

## 7. Plugin and application adapters

### JUCE adapter

Responsibilities: - VST3 lifecycle and bus layout. - Host sample
rate/block-size negotiation. - Parameter/automation mapping. - State
serialization. - MIDI input mapping where supported. - UI and preset
browser. - Safe bypass and latency reporting.

The adapter translates host events to engine calls. It must not contain
effect algorithms.

### Standalone adapter

Use the same engine and UI components where practical. Device selection
and audio I/O are application responsibilities, not engine
responsibilities.

### HaloLoop adapter

Expose a stable C ABI from a Windows DLL. HaloLoop calls the DLL through
P/Invoke or an existing native interop abstraction discovered during
repository review. The bridge owns engine instances and translates
control/state operations. The audio callback passes preallocated buffers
directly to the engine.

Do not assume HaloLoop's current audio callback shape, threading model,
buffer layout or plugin/effect interface. Inspect the code before
finalizing the bridge.

## 8. Real-time safety and thread model

Audio thread: - Process audio. - Read pre-published parameter
values/events. - Use preallocated buffers. - Perform bounded DSP work. -
Avoid allocation, blocking locks, file/network access, logging, UI
access and exceptions.

Control/UI thread: - Edit parameters. - Parse and validate presets. -
Prepare graph changes and memory. - Publish immutable or safely
transferred state to the audio thread. - Display meters and status.

Use atomics or bounded lock-free queues only where justified. Document
memory ordering and ownership. Do not assume that marking a variable
`volatile` makes it thread-safe.

Graph changes must be prepared off-thread and activated through a safe
handoff. Retire old graph resources away from the audio thread.

## 9. Performance and audio requirements

Initial requirements: - Sample rates: 44.1, 48, 88.2, 96 and 192 kHz
where host/device supports them. - Float32 audio path initially. - Mono
and stereo support; define behavior for unsupported layouts. - Variable
block sizes, within negotiated limits. - No added latency for initial
delay/modulation algorithms beyond their designed effect behavior. -
Explicit reported latency for any future algorithm that introduces
lookahead or buffering. - Stable behavior during transport changes and
sample-rate reconfiguration. - Bounded feedback and output safety
controls.

Do not promise a specific CPU percentage until benchmark hardware and
test conditions are defined.

## 10. Classic and Modern modes

### Classic

-   Classic control layout and A/B workflow.
-   Factory-style program pairs based on verified references.
-   Classic parameter ranges and timing behavior where documented.
-   Original-style morph duration range where verified.
-   User registers and user-editable configurations.
-   Hardware comparison recordings used as reference when available.

Treat original preset names, artwork and trademarks as legal review
items. During development, use neutral internal identifiers if rights
are unclear.

### Modern

-   Expanded delay and feedback structures.
-   Additional LFOs and modulation sources.
-   Modulation matrix.
-   Additional pitch, filter, reverb and spatial options.
-   Randomization constrained by safety and CPU limits.
-   User-defined graphs within validated limits.
-   Longer/shorter morph times and advanced transition curves.

## 11. Dependencies and licensing

Before selecting exact versions: - Verify current JUCE licensing and
distribution obligations. - Verify VST3 SDK terms and current Steinberg
requirements. - Verify compiler and CMake versions supported by target
systems. - Review every third-party DSP dependency and its license. -
Prefer a small dependency footprint. - Record dependency versions and
licenses in the repository.

Do not copy Lexicon source, firmware, protected factory content or
branding. Reimplement algorithms independently and obtain appropriate
rights or use descriptive, non-infringing internal names where needed.

## 12. Architecture decision records

Create an ADR for any material change to: - DSP graph model. - Morph
strategy. - Threading model. - Preset schema. - Plugin framework or
format. - HaloLoop bridge API. - Third-party DSP dependencies.

Each ADR records context, options, decision, consequences and date.

## 13. Definition of architecture readiness

Architecture is ready for implementation only after: - Repository and
HaloLoop integration review is complete. - Compiler, build tools and
JUCE licensing are verified. - Existing audio pipeline and callback
model are documented. - Plugin and DLL boundaries are agreed. -
Real-time safety model is documented. - Initial DSP scope and measurable
acceptance tests are approved.
