# Phase 5 --- VST3, Standalone and HaloLoop Integration

## Read first

Master Cline instructions, architecture, HaloLoop integration
specification and implementation plan.

## Goal

Deliver the shared engine through VST3, standalone and HaloLoop native
integration.

## Preflight

-   Verify prior phase gates.
-   Reinspect current HaloLoop source; do not rely solely on Phase 0 if
    it has changed.
-   Confirm callback threading, buffers, channels, sample rate, block
    size, ASIO path and effect chain.
-   Confirm target process architecture and native deployment
    requirements.
-   Verify JUCE/VST3 SDK licensing and packaging requirements.

## Tasks

1.  Complete VST3 buses, parameters, automation, MIDI and state.
2.  Build standalone app using the same engine.
3.  Finalize versioned C ABI with opaque handles and ABI query.
4.  Implement native DLL wrapper and error/status codes.
5.  Implement C# SafeHandle/PInvoke wrapper or existing project
    convention.
6.  Integrate effect into HaloLoop's actual effect chain.
7.  Implement safe parameter/event handoff.
8.  Implement off-thread preset parsing and graph preparation.
9.  Implement state/preset interchange.
10. Add deployment diagnostics and DLL version checks.
11. Compare output between VST3 and HaloLoop for identical state/input.
12. Test ASIO operation through HaloLoop's existing path.

## Constraints

-   Do not rewrite HaloLoop audio backend.
-   Do not create a VST host inside HaloLoop.
-   No managed allocations, blocking locks or interop marshalling
    surprises in the audio callback.
-   No C++ exceptions or STL types across C ABI.
-   Do not duplicate DSP code.
-   Do not load DLLs, create instances or parse presets on audio thread.

## Acceptance criteria

-   VST3 loads and recalls state in verified hosts.
-   Standalone processes audio using same engine.
-   HaloLoop creates/processes/updates/resets/destroys engine safely.
-   ABI version and error behavior are tested.
-   Audio callback safety is reviewed against actual source.
-   ASIO path works under documented test conditions.
-   Presets are portable.
-   VST3 and HaloLoop outputs match within defined tolerance for
    identical engine state and input.
-   DLL deployment and missing-dependency behavior are documented.

## Completion report

Include host versions, HaloLoop files changed, ABI version, interop
lifetime design, callback safety evidence, ASIO results, output
comparison and deployment instructions. Stop for approval.
