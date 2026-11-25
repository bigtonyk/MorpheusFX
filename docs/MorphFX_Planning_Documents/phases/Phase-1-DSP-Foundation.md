# Phase 1 --- DSP Foundation

## Read first

`MorphFX-Cline-Instructions.md`, `MorphFX-Architecture.md`,
`MorphFX-DSP-Specification.md`, and `MorphFX-Implementation-Plan.md`.

## Goal

Create a buildable, host-independent C++ DSP library with a minimal test
host. Prove safe real-time processing with two delay paths, feedback,
modulation and basic filtering.

## Mandatory preflight

-   Confirm Phase 0 is complete and approved.
-   Inspect current repository and preserve existing
    structure/conventions.
-   Verify compiler, CMake and test framework.
-   Confirm C++ standard and warning policy.
-   Identify any dependency/licensing issues.
-   Do not add JUCE dependency to the core library.

## Tasks

1.  Establish CMake targets for core library and tests.
2.  Define engine lifecycle: create/prepare/process/reset/release.
3.  Define audio buffer layout and channel behavior.
4.  Define stable parameter IDs and parameter metadata.
5.  Implement delay line with bounded memory and documented
    interpolation.
6.  Instantiate two independent delay paths.
7.  Implement bounded feedback and stereo cross-feedback.
8.  Implement initial LFO and basic filter module.
9.  Implement parameter smoothing utilities.
10. Add offline test host/renderer.
11. Add unit tests and a repeatable performance benchmark.
12. Document build and test commands.

## Constraints

-   No allocation/free, locks, I/O, logging or exceptions in process().
-   Allocate buffers during prepare().
-   No arbitrary graph engine in this phase.
-   Do not optimize with SIMD until baseline measurements exist.
-   Do not add pitch shifting or reverb unless required to prove a core
    abstraction.

## Acceptance criteria

-   Clean build from documented commands.
-   Unit tests pass.
-   Mono/stereo processing behaves as documented.
-   Delay impulse timing is within stated tolerance.
-   Feedback is bounded under worst-case tests.
-   LFO frequency and phase tests pass.
-   Parameter smoothing avoids discontinuities in defined tests.
-   Processing works across supported sample rates and variable blocks.
-   Allocation instrumentation demonstrates no allocations in process().
-   CPU baseline is recorded on identified hardware.

## Completion report

List changed files, exact build/test commands, results, performance
measurements, real-time safety evidence, known limitations and
recommendation for Phase 2. Stop for user approval.
