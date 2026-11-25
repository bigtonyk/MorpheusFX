# MorphFX --- HaloLoop Native Integration Specification

**Status:** Proposed design; must be reconciled with actual HaloLoop
source before implementation.

## 1. Goal

Integrate MorphFX into HaloLoop while keeping HaloLoop's existing C# WPF
application and audio infrastructure. The DSP implementation remains a
shared C++ engine used by both HaloLoop and the VST3 plugin.

Do not rewrite HaloLoop's audio backend or introduce VST hosting as a
prerequisite.

## 2. Proposed boundary

``` text
HaloLoop C# WPF
  - Effect UI
  - Preset selection and editing
  - MIDI mapping
  - Control/event preparation
        |
        | P/Invoke / existing interop layer
        v
MorphFX Native DLL (C ABI)
  - Instance lifecycle
  - Parameter/state interface
  - Audio process entry point
        |
        v
MorphFX C++ Engine
  - DSP graph
  - Morph controller
  - Effects and presets
```

The C ABI is intentionally narrow and versioned. Do not expose C++
classes, STL types, exceptions, JUCE types or compiler-specific object
layouts across the DLL boundary.

## 3. Mandatory HaloLoop code review

Before coding, inspect and document: - Audio callback entry point and
thread. - Buffer ownership and layout. - Interleaved versus planar
samples. - Channel count and supported layouts. - Sample-rate
negotiation and changes. - Block-size behavior, including variable
blocks. - Current effect chain API and ordering. - Bypass and wet/dry
conventions. - Latency reporting/compensation. - ASIO integration and
device lifecycle. - MIDI/control event path. - UI-to-audio parameter
communication. - Plugin/effect persistence and preset conventions. -
Existing native interop, if any. - Error handling and shutdown sequence.

Do not assume these details from old notes or architecture proposals.
Confirm against current source.

## 4. C ABI design principles

-   Use opaque engine handles.
-   Use fixed-width integer types for IDs/status codes.
-   Use plain C-compatible structs with explicit size/version fields
    when needed.
-   Use caller-owned audio buffers with documented layout.
-   Never pass managed object references into the processing function.
-   Never allow C++ exceptions to cross the ABI.
-   Validate all pointers and sizes at API boundaries outside the
    real-time path where possible.
-   Provide explicit create, prepare, process, reset, set/get state and
    destroy operations.
-   Define ABI version and capability query.
-   Define ownership and lifetime for every returned buffer/string.
-   Avoid string-based parameter updates in the audio callback.

Illustrative API (not final until HaloLoop review):

``` c
typedef struct MorphFX_Handle MorphFX_Handle;

typedef struct MorphFX_Config {
    uint32_t struct_size;
    uint32_t abi_version;
    double sample_rate;
    uint32_t max_block_size;
    uint32_t input_channels;
    uint32_t output_channels;
} MorphFX_Config;

int32_t morphfx_get_abi_version(void);
int32_t morphfx_create(const MorphFX_Config*, MorphFX_Handle**);
int32_t morphfx_prepare(MorphFX_Handle*, const MorphFX_Config*);
int32_t morphfx_process_f32(
    MorphFX_Handle*,
    const float* const* inputs,
    float* const* outputs,
    uint32_t frames);
int32_t morphfx_set_parameter(
    MorphFX_Handle*, uint32_t parameter_id, float value);
int32_t morphfx_reset(MorphFX_Handle*);
void morphfx_destroy(MorphFX_Handle*);
```

Add preset/state functions only after deciding how state is safely
prepared and transferred. JSON must not be parsed in the process
function.

## 5. Audio callback requirements

The callback should: - Pass preallocated audio buffers to MorphFX. -
Make no managed allocations. - Avoid locks that can block. - Avoid
string formatting, logging and UI dispatch. - Avoid file I/O and JSON
parsing. - Avoid creating/destroying engine instances. - Avoid loading
presets or compiling graphs. - Handle bypass and error fallback without
blocking.

Parameter updates should use atomic scalar values or a bounded lock-free
event queue, chosen based on actual HaloLoop architecture. Do not use
`volatile` as a substitute for synchronization.

If the current HaloLoop audio callback cannot safely call a native
library, document the required host-side changes and obtain approval
before modifying it.

## 6. C# wrapper

Create a small managed wrapper responsible for: - Native library loading
and ABI validation. - SafeHandle or equivalent lifetime management. -
Instance creation/disposal off the audio thread. - Parameter ID
mapping. - Preset/state preparation off-thread. - Error/status
translation. - UI binding and notifications outside the audio callback.

The wrapper must not copy audio buffers unnecessarily. Confirm whether
the existing audio pipeline can supply pinned or unmanaged buffers
directly and choose the safest practical approach. Do not pin managed
arrays indefinitely without a documented lifetime strategy.

## 7. State and preset interchange

Use the same versioned engine preset schema for plugin and HaloLoop. The
host-specific state container may differ, but the engine configuration
must be portable.

Preset loading sequence: 1. Read file/state off-thread. 2. Parse and
validate. 3. Allocate/prepare required graph resources. 4. Publish
prepared state safely. 5. Activate at a defined audio-block boundary. 6.
Retire old resources away from audio thread.

## 8. Sample rate, block size and latency

-   Support the rates and block sizes negotiated by HaloLoop.
-   Prepare/reconfigure off-thread where possible.
-   Define behavior for unexpected block sizes.
-   Report engine latency to HaloLoop if the host supports compensation.
-   Keep initial algorithms zero-added-latency where practical.
-   Ensure wet/dry alignment if future modules introduce latency.

## 9. Deployment

-   Match DLL architecture to HaloLoop process architecture (initially
    likely Windows x64, verify).
-   Define DLL search/load strategy.
-   Include required runtime dependencies.
-   Version the native ABI.
-   Ensure upgrades do not break existing presets.
-   Provide a diagnostic for missing DLL or ABI mismatch.
-   Do not silently fall back to a different DSP implementation.

## 10. Integration acceptance criteria

-   HaloLoop can create and destroy an engine instance repeatedly
    without leaks.
-   Audio processing is stable under the actual HaloLoop callback model.
-   No managed allocations or blocking operations are introduced in the
    audio callback.
-   Parameter changes are click-free or have documented behavior.
-   Preset load/save works.
-   VST3 and HaloLoop output match for identical input, sample rate,
    engine state and parameter values within defined numerical
    tolerance.
-   ASIO operation is verified using HaloLoop's actual device path.
-   Shutdown and device reconfiguration are tested.
