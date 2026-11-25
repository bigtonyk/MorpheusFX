# Phase 2 --- Morphing Engine and First VST3

## Read first

Master Cline instructions, architecture, implementation plan and DSP
specification.

## Goal

Morph between two configurations and deliver an early, minimal VST3
prototype.

## Preflight

-   Verify Phase 1 acceptance and approval.
-   Inspect current engine and tests.
-   Confirm JUCE version/licensing and VST3 build requirements.
-   Verify at least one target VST3 host is available for testing.

## Tasks

1.  Define A/B configuration representation.
2.  Implement normalized morph position and target.
3.  Implement timed and manual morph modes.
4.  Implement configurable transition curves.
5.  Implement parameter-specific interpolation policies.
6.  Handle reversal and retriggering without discontinuity.
7.  Implement graph compatibility checks.
8.  Prototype topology transition using two prepared graphs and tested
    crossfade.
9.  Define state initialization and retirement off the audio thread.
10. Add CPU/resource budget and safe fallback for expensive transitions.
11. Create thin JUCE VST3 adapter.
12. Add minimal UI: A/B selection, morph position, duration, mix and
    output.
13. Implement host automation and state save/restore.
14. Test in a verified host.

## Constraints

-   Core DSP remains JUCE-independent.
-   No graph creation/destruction or allocation in process().
-   No host/UI calls from DSP.
-   Do not claim a complete Classic recreation yet.
-   Do not add complex visualizations in this phase.

## Acceptance criteria

-   A-to-B, B-to-A and manual morph pass.
-   Parameter endpoints exactly match configured endpoints within
    defined tolerance.
-   Parameter transitions are smooth and bounded.
-   Topology changes do not click or produce unsafe output in tests.
-   Retrigger/reversal behavior is deterministic.
-   VST3 loads in at least one verified host.
-   Automation and project recall work.
-   Audio-thread allocation test passes.
-   CPU cost is measured for one and two active graphs.

## Completion report

Provide host/version, plugin build details, exact test results, audio
examples or capture references if available, CPU measurements,
deviations and known limitations. Stop for approval.
