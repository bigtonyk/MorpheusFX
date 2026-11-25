# MorphFX --- Cline Operating Instructions

These instructions govern AI-assisted development of MorphFX. Read this
file and `MorphFX-Architecture.md` before making changes.

## 1. Mandatory first action: inspect, do not implement

Start with Phase 0 repository and environment assessment. Do not begin
DSP feature coding until the assessment is complete and the user
approves the updated plan.

Inspect the current working tree, repository structure, build files,
tests, installed toolchain and any existing HaloLoop source that is
available. Do not assume the current directory, branch, compiler, JUCE
version or HaloLoop architecture.

If HaloLoop source is not present or accessible, state that clearly and
request the relevant repository/path or files. Do not invent integration
details.

## 2. Phase 0 report

Create `docs/Phase-0-Assessment.md` containing: - Repository inventory
and current branch/status. - Existing project/build/test structure. -
Compiler, CMake, IDE, Windows SDK and architecture versions actually
verified. - JUCE and VST3 SDK status and licensing questions. - Existing
DSP/audio libraries and their licenses. - HaloLoop audio callback,
buffer format, sample rate, block size, channel layout and effect
insertion findings. - ASIO/device path findings. - C# interop and
parameter update findings. - Risks, unknowns and recommendations. -
Updated file map and Phase 1 task breakdown. - Exact build/test commands
run and their results.

Do not report a version or test result that was not actually checked.

## 3. General implementation rules

-   Follow the architecture and current phase scope.
-   Inspect existing code before editing it.
-   Prefer small, reviewable changes.
-   Do not rewrite unrelated code.
-   Do not add dependencies without explaining why, checking license and
    obtaining approval where material.
-   Do not duplicate DSP logic in HaloLoop or plugin adapters.
-   Do not put JUCE types in the core engine API.
-   Do not let C++ exceptions cross the C ABI.
-   Do not use managed C# processing in the native DSP hot path.
-   Preserve existing working functionality.
-   Do not invent API methods or claim integration with files/classes
    that do not exist.
-   Use the repository's actual shell and build environment. Avoid shell
    syntax incompatible with the configured terminal.
-   Do not use `tail`, `&&`, `||`, Unix paths or Bash syntax in
    PowerShell instructions unless the shell is explicitly Bash.
-   Never overwrite user changes or reset the working tree without
    explicit approval.

## 4. Real-time audio rules --- mandatory

The audio processing callback must not: - Allocate or free memory. -
Take blocking locks. - Perform file or network I/O. - Parse JSON or
XML. - Log, format strings or update UI. - Create/destroy engine or
graph objects. - Throw exceptions. - Wait on tasks, futures or events. -
Trigger garbage collection or managed allocations.

Use preallocated buffers, bounded processing and safe parameter handoff.
`volatile` alone is not thread synchronization. Prepare graph/preset
resources off-thread and publish them safely. Retire old resources away
from the audio thread.

For every changed audio-path function, explain why it is real-time safe.

## 5. Build and test discipline

At the beginning of each task: 1. Read the current phase document. 2.
Inspect relevant source and tests. 3. Identify expected files and
dependencies. 4. State a short implementation plan.

After changes: 1. Build the smallest affected target. 2. Run relevant
unit tests. 3. Run DSP/audio tests where relevant. 4. Run broader
build/tests when practical. 5. Report exact commands and outcomes. 6.
Record known failures separately from passed tests. 7. Update
documentation and phase status.

Do not claim success if a command was not run. If tooling is
unavailable, explain the blocker and provide the exact next action.

## 6. Phase boundaries

Implement only the current phase document. Do not begin future-phase
work just because it seems convenient. Small enabling changes are
acceptable only when necessary and documented.

Each phase completion report must include: - Summary. - Files
added/changed. - Architecture deviations and reasons. - Build
commands/results. - Test commands/results. - Performance measurements,
if applicable. - Real-time safety review. - Known issues. - Acceptance
checklist status. - Recommended next phase.

Wait for user approval before moving to the next phase.

## 7. Code quality

-   Use clear ownership and lifetime rules.
-   Prefer RAII for non-real-time resource management.
-   Keep audio-thread data structures bounded.
-   Use stable parameter IDs.
-   Document units and ranges.
-   Validate external input.
-   Add tests for boundary conditions.
-   Avoid premature SIMD or multithreading.
-   Keep platform-specific code in adapters.
-   Keep preset schema versioned and test migration.

## 8. Presets and user data

Never silently overwrite user presets. Use safe temporary files and
atomic replacement for disk persistence where supported. Validate
presets before activation. Provide backward-compatible migrations or
clear errors for unsupported versions.

## 9. Intellectual property and licensing

Implement DSP independently. Do not copy Lexicon firmware, source code
or proprietary assets. Treat product names, factory preset names,
screenshots and trademarks as legal review items before distribution.
Verify current JUCE, VST3 SDK and third-party dependency licenses.

## 10. Prompt template for each phase

Use this prompt with the corresponding phase file:

> Read `MorphFX-Cline-Instructions.md`, `MorphFX-Architecture.md`,
> `MorphFX-Implementation-Plan.md`, the relevant DSP/integration
> specifications, and the selected phase file. Inspect the current
> codebase before editing. Confirm the current phase, dependencies,
> affected files and tests. Implement only this phase. Preserve existing
> user changes and working functionality. Follow all real-time audio
> rules. Build and run the required tests, report exact
> commands/results, update documentation, and provide the complete phase
> completion report. Do not start the next phase without approval.
