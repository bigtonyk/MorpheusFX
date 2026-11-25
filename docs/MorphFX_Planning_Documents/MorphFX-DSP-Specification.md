# MorphFX --- DSP and Morphing Specification

**Status:** Initial engineering specification; numerical ranges must be
verified and finalized during implementation.

## 1. Processing contract

The engine accepts floating-point audio buffers and processes a
caller-supplied number of frames. The host prepares the engine with
sample rate, maximum block size and channel layout before processing.

Requirements: - No heap allocation in the processing function. - No
blocking synchronization. - No file I/O, logging, UI calls, JSON parsing
or exceptions in processing. - All parameters have stable IDs and
documented ranges. - Parameter updates are smoothed where abrupt changes
could click or destabilize the effect. - Feedback gain and output levels
are bounded. - Denormal handling is considered for long decays and
feedback paths. - State reset behavior is explicit.

## 2. Initial module inventory

### Delay

-   Circular buffer.
-   Fractional delay read/interpolation.
-   Configurable time.
-   Optional tempo-synchronized time.
-   Smoothing or dual-head transition for large delay-time changes.
-   Defined maximum delay duration and memory use.
-   Tests for impulse timing, interpolation and sample-rate scaling.

### Multi-tap delay

-   Multiple taps from a shared or separate delay buffer.
-   Per-tap time, gain and pan.
-   Bounded maximum tap count.
-   No dynamic allocation during processing.

### Feedback

-   Feedback gain with safe maximum.
-   Optional filtering/saturation in loop.
-   Explicit topology and delay boundary.
-   Stability tests at maximum allowed settings.
-   Output protection independent of feedback safety.

### Cross-feedback

-   Configurable left/right routing.
-   Stereo and mono fallback behavior.
-   Stable gain structure and routing validation.

### LFO

-   Sine, triangle, ramp, square and sample-and-hold as appropriate.
-   Rate, phase, depth and sync.
-   Phase-continuous rate changes where practical.
-   Deterministic reset/retrigger policy.

### Envelope follower

-   Attack/release behavior.
-   RMS or peak detection as selected.
-   Sensitivity and output range.
-   Defined stereo linking behavior.
-   Smoothing and modulation mapping.

### Filters

-   Low-pass, high-pass, band-pass and resonant types.
-   Stable coefficient updates.
-   Parameter smoothing.
-   Frequency and resonance limits appropriate to sample rate.
-   Denormal and numerical stability tests.

### Modulated delay

-   Chorus/flanger/vibrato building blocks.
-   LFO or envelope modulation.
-   Feedback where appropriate.
-   Stereo phase/spread controls.
-   Wet/dry and output gain.

### Pitch

-   Pitch shifting is a separate module with explicit latency and CPU
    budget.
-   Evaluate algorithm quality, transient behavior, stereo coherence and
    latency before selection.
-   Report latency to plugin host when nonzero.
-   Do not include pitch module in Classic presets until reference
    behavior is understood.

### Reverb

-   Begin with an independently implemented algorithmic reverb if
    required by verified Classic programs.
-   Document decay, damping, diffusion, predelay, width and modulation
    controls.
-   Keep reverb memory and CPU bounded.

### Saturation

-   Select a numerically stable nonlinear curve.
-   Oversampling is optional and must be justified by aliasing tests.
-   Report latency if oversampling introduces it.
-   Include output trim and safety tests.

## 3. Effect graph model

A graph contains: - Nodes: DSP module instances. - Audio edges: signal
routing. - Modulation edges: source-to-parameter mappings. -
Input/output ports. - Explicit feedback boundaries. - Declared channel
layout and resource budget.

Graph validation occurs off the audio thread and rejects: - Missing node
references. - Unsupported channel layouts. - Invalid parameter values. -
Unbounded node counts or buffer sizes. - Cycles without a causal
delay/state boundary. - Feedback gains or combinations outside safe
limits. - Unsupported module combinations.

The first implementation should favor a constrained graph model with
known processing order. A fully dynamic graph compiler is not required
for the prototype.

## 4. Parameter model

Each parameter includes: - Stable integer or string ID (choose one
canonical internal representation). - Name and description. - Unit. -
Minimum, maximum and default. - Normalized mapping. - Smoothing
type/time. - Interpolation policy. - Automatable flag. - Persistence
flag. - Optional discrete choices.

Do not interpolate every parameter linearly. Examples: - Frequency and
time may need logarithmic mapping. - Discrete choices require a
transition policy. - Feedback requires safe clamping and possibly
nonlinear scaling. - Delay time changes may need a dual-head or
crossfade strategy to avoid pitch jumps. - LFO rate may interpolate
logarithmically depending on musical behavior.

## 5. Morph controller

### State

-   Configuration A.
-   Configuration B.
-   Current morph position `m` in \[0, 1\].
-   Target position.
-   Duration.
-   Curve.
-   Direction/state.
-   Transition policy.
-   Optional transport/tempo synchronization.

### Modes

1.  **Timed morph:** Move from A to B or B to A over duration.
2.  **Manual morph:** External control continuously sets position.
3.  **Automated morph:** Host automation or MIDI controls position.
4.  **Reversible morph:** Direction can reverse without discontinuity.
5.  **Retriggerable morph:** New target accepted during an existing
    transition with defined continuity.

### Parameter morph

For compatible graph topology, interpolate parameters using
parameter-specific functions. Ensure endpoint accuracy and bounded
intermediate values.

### Topology morph

For incompatible graph structures: - Validate and prepare both graphs
off-thread. - Run both during transition where CPU budget permits. - Use
an equal-power or otherwise tested crossfade. - Preserve state when a
module can be matched safely. - Initialize unmatched modules
deterministically. - Retire old graph memory off the audio thread. -
Define behavior when a new morph is requested before the previous
transition completes.

### Hybrid morph

Prefer parameter morphing for shared structures and graph crossfade only
for incompatible structures. Avoid running two complete graphs when a
shared-module transition can achieve the intended result safely.

## 6. Classic mode mapping

Classic mode should reproduce the documented control workflow and
effect-pair concept. Before encoding factory programs: - Verify the
32-program inventory and 16 pairings against reliable source material. -
Verify names, control mappings, parameter ranges and morph behavior. -
Distinguish documented facts from listening-based approximations. -
Record source and confidence for each mapping. - Use original hardware
recordings if available.

Do not infer a proprietary algorithm solely from a preset name. Build
each program from the reusable module graph and document deviations.

## 7. Modern mode

Modern mode may add: - More delay taps and feedback networks. -
Additional LFOs and envelope sources. - Modulation matrix with depth,
polarity and destination scaling. - Pitch shifting. - Expanded filters
and reverb. - Spatial movement. - Constrained randomization. -
User-defined validated graphs. - Additional morph curves and longer
transitions.

Random generation must respect graph validation, CPU budgets, gain
limits and output safety.

## 8. Tempo and synchronization

Support: - Free-running time. - Host tempo where available. - Musical
subdivisions and dotted/triplet variants. - Defined fallback when host
tempo is unavailable. - Transport start/stop behavior. - Tempo changes
without buffer allocation or abrupt discontinuities.

## 9. Audio safety

-   Clamp feedback and gain parameters to validated ranges.
-   Provide output trim and optional limiter/soft protection.
-   Test sustained worst-case feedback.
-   Prevent NaN/Inf propagation; define recovery behavior.
-   Avoid DC buildup.
-   Test silence, impulses, full-scale signals and pathological input.
-   Ensure bypass and reset do not produce large discontinuities.

## 10. Required DSP tests

-   Impulse response and delay timing.
-   Frequency response for filters.
-   LFO rate and phase.
-   Envelope attack/release.
-   Feedback stability at boundaries.
-   Stereo routing and mono compatibility.
-   Parameter smoothing/click detection.
-   Morph endpoint accuracy and reversibility.
-   Topology transition continuity.
-   NaN/Inf and denormal stress.
-   Variable block sizes and sample rates.
-   Long-duration processing.
-   CPU and memory benchmark.

## 11. Reference comparison

When hardware access is available: 1. Record dry test material at
documented levels. 2. Record each reference program and pair. 3. Capture
parameter settings and morph durations. 4. Use identical sample rate and
gain staging where possible. 5. Align recordings and compare listening,
waveform, spectrum and envelope behavior. 6. Document what matches and
what remains approximate.

Do not treat waveform nulling as the only quality criterion; modulation
and nonlinear feedback may produce time-varying differences.
