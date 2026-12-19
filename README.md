# MorpheusFX

MorpheusFX (the CMake project is `MorphFX`) is a morphing delay: a delay graph that travels
between two configurations instead of switching between fixed effects. A program carries a
complete A/B pair - the two delays and feedbacks, cross feedback, both LFOs, the filter and the
Modern modules - and the engine morphs across it. It builds as a VST3 and CLAP plug-in and as
a standalone application.

The [user guide](docs/User-Guide.md) covers installing it, the morph row, every control with its
range, programs and registers, presets, and what to check when there is no sound. Step-by-step
lessons for each feature group are in the [tutorials](docs/tutorials/README.md).

The DSP is this project's own code: nothing is vendored, and JUCE and clap-juce-extensions
are fetched for the adapter alone, so the core builds and tests without an audio framework.

## Requirements

- CMake 3.22 or newer and a C++20 compiler; the build is developed on Windows with MSVC.
- On Windows the CMake and CTest that come with Visual Studio Build Tools are not on PATH.
  Run the commands below from a Developer Command Prompt, or put
  `<BuildTools>\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin` on PATH the way
  `build/all_build.bat` does; the copy there is CMake 4.2.3 and drives the default Visual
  Studio generator.
- Network access on the first adapter configure: JUCE 8.0.9 and clap-juce-extensions are
  fetched at pinned revisions, not vendored.

## Build

The core engine and its tests, without JUCE:

    cmake -S . -B build/core
    cmake --build build/core
    ctest --test-dir build/core -C Debug --output-on-failure

`-C Debug` is not optional: the default generator is Visual Studio, which is
multi-configuration, so CTest has to be told which configuration to run. `cmake --build`
picks Debug on its own.
The plug-in, the standalone application and the console checks (fetches JUCE):

    cmake -S adapter -B build/adapter
    cmake --build build/adapter --config Debug

## Layout

| Path | What lives there |
| --- | --- |
| `src/Core` | Engine: delays, filters, LFOs, the morph matrix, presets. No JUCE. |
| `src/Tests` | Core tests and the CPU and allocation benchmarks. |
| `adapter` | JUCE wrapper and editor for VST3, CLAP and standalone, plus the console checks. |
| `listening` | Material for the listening comparisons the checks ask a person to make. |
| `tools` | Small scripts, such as the preset-candidate generator. |
| `docs` | Phase records, preflights, the preset schema, the artwork and the licence texts. |

The phase records in `docs` are the project's own account of what was built, what was measured
and what is still open; `docs/Feature-Plan-0.15.md` is the current one. The download layouts
and their runtime dependencies are in `docs/Installer-Layout.md`.

## Licence

The project is AGPLv3 - see `docs/LICENSE-AGPL-3.0.txt`. The notices a binary has to carry,
covering JUCE, the VST 3 SDK and the CLAP libraries, are in `docs/Distribution-Credits.txt`.
