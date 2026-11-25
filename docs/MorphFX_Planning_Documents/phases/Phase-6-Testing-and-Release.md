# Phase 6 --- Verification, Optimization and Release

## Read first

Master Cline instructions, architecture, DSP specification, integration
specification and implementation plan.

## Goal

Prepare a stable, documented and distributable release.

## Preflight

-   Verify Phase 5 acceptance and approval.
-   Freeze feature scope.
-   Identify target Windows versions, DAW hosts and test hardware.
-   Review open bugs, licensing and trademark questions.

## Tasks

1.  Run full unit, DSP, graph, morph and audio regression suites.
2.  Run variable block-size and sample-rate matrix.
3.  Run long-duration feedback and stability tests.
4.  Run NaN/Inf, denormal, silence, impulse and full-scale tests.
5.  Instrument audio-thread allocations and blocking operations.
6.  Profile CPU and memory on named hardware.
7.  Optimize only measured bottlenecks.
8.  Test VST3 hosts and HaloLoop/ASIO configurations.
9.  Test preset migration and corrupted/unsupported preset handling.
10. Test device changes, sample-rate changes, bypass and shutdown.
11. Audit dependencies and licenses.
12. Review names, trademarks, artwork and factory preset references.
13. Create installer/package and release documentation.
14. Verify clean-machine installation where practical.

## Constraints

-   Do not hide failing tests.
-   Do not change sound behavior through optimization without regression
    comparison.
-   Do not ship unreviewed dependencies or assets.
-   Do not claim compatibility with untested hosts or systems.

## Acceptance criteria

-   All release-blocking tests pass.
-   No known audio-thread allocation or blocking defects.
-   Stress tests complete without crash or runaway output.
-   CPU/memory results are recorded with hardware and settings.
-   VST3 validation/host tests pass for declared hosts.
-   HaloLoop/ASIO tests pass for declared configurations.
-   Preset migration and error handling pass.
-   License/IP review is complete.
-   Installer and clean installation instructions are verified.
-   Release notes and known limitations are published.

## Completion report

Provide test matrix, hardware/software versions, results, performance
data, unresolved issues, dependency/license audit, packaging artifact
paths and release recommendation.
