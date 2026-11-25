# MorphFX Planning Package

**Working name:** MorphFX\
**Status:** Planning baseline; implementation must not begin until the
codebase/environment review gates are completed.

## Package contents

### Core planning documents

1.  `MorphFX-Architecture.md` --- system architecture, boundaries,
    technology decisions and design constraints.
2.  `MorphFX-Implementation-Plan.md` --- phased delivery plan,
    dependencies, milestones and acceptance criteria.
3.  `MorphFX-DSP-Specification.md` --- DSP modules, effect graphs,
    morphing behavior, real-time safety and validation.
4.  `MorphFX-HaloLoop-Integration.md` --- native C ABI, C# interop and
    HaloLoop integration strategy.
5.  `MorphFX-Cline-Instructions.md` --- operating instructions for Cline
    and mandatory repository review process.

### Phase implementation instructions

-   `phases/Phase-1-DSP-Foundation.md`
-   `phases/Phase-2-Morphing-Engine.md`
-   `phases/Phase-3-Classic-Mode.md`
-   `phases/Phase-4-Modern-Mode.md`
-   `phases/Phase-5-Plugin-and-HaloLoop-Integration.md`
-   `phases/Phase-6-Testing-and-Release.md`

## Important project assumptions

-   MorphFX is an independent C++ DSP engine with separate adapters for
    JUCE plugin/standalone hosting and HaloLoop.
-   C++20 and CMake are the proposed baseline, subject to verification
    against available compilers, JUCE version/licensing, target Windows
    versions and the actual HaloLoop repository.
-   VST3 is the initial plugin format. CLAP is optional and must not
    delay the first release.
-   HaloLoop remains a C# WPF application. Integration is through a
    native Windows DLL with a carefully designed C ABI.
-   The DSP engine must not depend on JUCE, WPF, a DAW, an audio device
    API or HaloLoop.
-   The Classic mode aims to recreate the original Lexicon Vortex's
    user-facing behavior and sonic character using independently
    implemented algorithms. Exact equivalence is not assumed without
    hardware references and measurements.
-   Lexicon names, factory preset names, manuals, firmware, trademarks
    and other intellectual property must be reviewed before public
    distribution. Use working names and independently authored presets
    until rights and branding are reviewed.

## How to use this package

1.  Open the MorphFX repository (or create an empty repository).
2.  Ask Cline to read `MorphFX-Cline-Instructions.md` and
    `MorphFX-Architecture.md`.
3.  Require the Phase 0 repository/environment assessment described in
    the Cline instructions before implementation.
4.  Resolve the review findings and update the plans.
5.  Execute one phase instruction file at a time. Do not ask Cline to
    implement all phases in one prompt.
6.  Require build/test evidence and a written completion report at every
    phase gate.

These documents are a proposed baseline, not a claim that the existing
HaloLoop code or development environment has already been inspected.
