# Phase 3 --- Classic Vortex-Inspired Mode

## Read first

Master Cline instructions, architecture, DSP specification and
implementation plan.

## Goal

Implement the Classic mode's control model, factory-style program
configurations and A/B workflow using independent DSP algorithms.

## Preflight and research

-   Verify Phase 2 and obtain approval.
-   Verify original program inventory, pairings, control names/ranges
    and timing against reliable documentation.
-   Separate verified facts from assumptions.
-   Determine whether original hardware recordings are available.
-   Review legal/branding constraints before including original names or
    artwork.

## Tasks

1.  Create a source/verification matrix for each original program and
    parameter.
2.  Define Classic mode parameter mapping.
3.  Map reusable DSP modules to each program configuration.
4.  Implement the verified program inventory and A/B pairings.
5.  Implement Classic control layout and morph behavior.
6.  Implement user registers and editable configurations.
7.  Implement preset import/export using the common versioned schema.
8.  Add regression tests for all Classic configurations.
9.  Capture hardware comparisons if hardware access is available.
10. Document approximations and unknowns.

## Constraints

-   Do not infer algorithms solely from program names.
-   Do not copy firmware, source code or protected assets.
-   Do not advertise exact hardware equivalence without evidence.
-   Keep Classic control semantics separate from Modern extensions.

## Acceptance criteria

-   Every included program loads and processes.
-   All mappings have documented sources or are explicitly labeled
    approximations.
-   All A/B pairings are tested.
-   Preset save/load and register behavior pass.
-   Morph behavior is stable.
-   No audio-thread allocations.
-   Known differences from original hardware are documented.

## Completion report

Include program inventory, source confidence, implemented modules,
tests, hardware comparisons if any, legal/branding questions and
deferred items. Stop for approval.
