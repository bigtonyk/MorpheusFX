# Phase 4 --- Modern Mode and Extensibility

## Read first

Master Cline instructions, architecture, DSP specification and
implementation plan.

## Goal

Expand the engine with modern modulation, pitch, graph and generative
capabilities while preserving bounded real-time behavior.

## Preflight

-   Verify Phase 3 and approval.
-   Review CPU/memory measurements.
-   Confirm module APIs and graph validation model.
-   Select pitch/reverb algorithms only after quality, latency, CPU and
    licensing evaluation.

## Tasks

1.  Add additional delay and feedback structures.
2.  Add modulation sources and routing matrix.
3.  Add envelope-to-parameter mapping.
4.  Add pitch processing with explicit latency reporting.
5.  Expand filters and reverb as approved.
6.  Add spatial movement and stereo controls.
7.  Add graph validation and resource budgets.
8.  Add constrained randomization.
9.  Add modern morph curves and hybrid topology transitions.
10. Add modern preset examples and schema tests.
11. Add performance and stress tests for maximum graph complexity.

## Constraints

-   Graph compilation and allocation occur off audio thread.
-   Randomization cannot bypass validation or safety bounds.
-   No uncontrolled feedback.
-   No unreviewed dependency or license.
-   Avoid multithreading until profiling justifies it.

## Acceptance criteria

-   Modern graphs validate before activation.
-   Invalid graphs fail safely with useful diagnostics.
-   Modulation matrix routing is deterministic and tested.
-   Pitch/reverb latency is correctly reported.
-   Maximum supported graph remains within documented CPU/memory budget.
-   Randomized presets remain valid and safe.
-   Preset schema is versioned and portable.
-   Audio-thread allocation tests pass.

## Completion report

List added modules, algorithm choices, latency, CPU/memory benchmarks,
test outcomes, licensing and known limitations. Stop for approval.
