cmake_minimum_required(VERSION 3.22)

# C is required as well as CXX: juce_add_plugin's generated steps reference
# CMAKE_C_COMPILE_OBJECT, which is only defined when C is an enabled language.
project(MorphFXAdapter VERSION 0.4.1 LANGUAGES C CXX)

# The bundle's VERSION comes from the project version above, so a tag and the
# FileVersion a host reports cannot drift apart: both CMakeLists move together.
# v0.2.0 is the first release that carries factory programs instead of the shell.

# macOS: 11.0 is the floor the CI runner and a 2015 Intel Mac share. It is set before any
# target exists, because the bundles' deployment target is fixed when they are created. A
# universal binary is the download's shape; CI names the two architectures, so a local build
# stays native and quick.
if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Oldest macOS the plug-in runs on")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 7.3: the MSVC runtime DLLs (MSVCP140, VCRUNTIME140, ...) are not part of Windows, so a
# download that linked them would need the VC++ Redistributable on every machine. Link the
# runtime into every target instead, and a fresh Windows 10 machine runs the setup and the
# zip without another package. tools/check_windows_deps.py holds the binaries to it.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# JUCE is fetched at a pinned release, not a moving branch: the adapter has to be
# reproducible, and the licence file that ships with tag 8.0.9 is the one that
# applies. The tag's commit is used because a tag can be moved. See
# docs/Phase-2-Preflight.md.
include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG f72bad64d29715216226685810c5196bd0d79d77
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

# Row 38: JUCE 8 has no built-in CLAP target. The community extension is fetched at a
# pinned commit, with its CLAP headers, so the build stays reproducible.
FetchContent_Declare(clap_juce_extensions
    GIT_REPOSITORY https://github.com/free-audio/clap-juce-extensions.git
    GIT_TAG cacbc07d54a86f35c2c4430ab37cdb57b6b746da)
FetchContent_MakeAvailable(clap_juce_extensions)

# The core is a separate CMake project on purpose: it builds and tests without
# JUCE, and the adapter is the only target that knows JUCE exists.
add_subdirectory(../src/Core ${CMAKE_BINARY_DIR}/morphfx-core)

# The handoff's provisional preset values, embedded so a slot can be filled without reading a
# file at run time. It is not a reading: the dump in Source/PluginProcessor.cpp holds the values
# a source states, and a verified cell there wins over a seed here. Regenerate the CSV beside it
# with tools/make_preset_candidates.py.
juce_add_binary_data(MorphFXPresetSeeds SOURCES
    ../docs/vortex-preset-agent-handoff/vortex-factory-presets-provisional.json)

juce_add_plugin(MorphFX
    COMPANY_NAME "MorphFX"
    BUNDLE_ID com.bigtonyk.morphfx
    PLUGIN_MANUFACTURER_CODE Mfx1
    PLUGIN_CODE Mfx2
    PRODUCT_NAME "MorphFX"
    IS_SYNTH FALSE
    # 4.1: a CC the player taught a control moves it, so the wrapper advertises a MIDI input
    # bus. A host reads this at scan time, which is why it is the one surface change the
    # slice makes.
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    FORMATS VST3 Standalone)

clap_juce_extensions_plugin(TARGET MorphFX
    CLAP_ID "com.bigtonyk.morphfx"
    CLAP_FEATURES audio-effect stereo)

target_sources(MorphFX PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginProcessor.h
    Source/PluginEditor.cpp
    Source/PluginEditor.h
    Source/PresetSchema.cpp
    Source/PresetSchema.h
    Source/StandaloneApp.cpp
    Source/StandaloneRecorder.cpp
    Source/StandaloneRecorder.h
    Source/StandaloneSetup.cpp
    Source/StandaloneSetup.h)

target_compile_definitions(MorphFX PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    # 4.1: the wrapper's 2080 MIDI CC parameters would sit beside the 88 a host automates,
    # and the plugin has its own learn map. A CC still arrives as MIDI and moves what it was
    # taught, which is the surface this slice wants.
    JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS=0
    # The generated standalone window opens the audio device in its constructor, before
    # any window exists; Source/StandaloneApp.cpp shows the window first instead.
    JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1)

target_link_libraries(MorphFX PRIVATE
    MorphFXCore
    MorphFXPresetSeeds
    juce::juce_audio_formats
    juce::juce_audio_utils
    juce::juce_gui_basics
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Console check: loads the built VST3 the way a host does and tests instantiation,
# processing and state recall. No GUI, so it can run in one command.
juce_add_console_app(MorphFXHostCheck PRODUCT_NAME "MorphFXHostCheck")

# The processor is linked only for its parameter table and names: a hosted VST3 exposes no
# ids the check can rely on, so the expected register values are built from the same
# kProgramParameters and parameterName() the writer uses rather than a repeated list.
target_sources(MorphFXHostCheck PRIVATE
    Tests/HostCheck.cpp
    Tests/ClapHost.h
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/PresetSchema.cpp)

target_include_directories(MorphFXHostCheck PRIVATE Source)

target_link_libraries(MorphFXHostCheck PRIVATE clap)

target_compile_definitions(MorphFXHostCheck PRIVATE
    # The sixteen numbers the ends block measures, committed: the audibility bar alone cannot
    # see the layer weaken, so the table is compared on every run.
    MORPHFX_NAME_LAYER_FILE="${CMAKE_CURRENT_SOURCE_DIR}/Tests/NameLayer.txt"
    # The echo-ring scan check pauses a slot write so the audio-thread scan runs mid-overwrite.
    MORPHFX_ECHO_SCAN_TEST=1
    JUCE_PLUGINHOST_VST3=1
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

# Parameter check: changes what a host can change - Morph Position, the program list, an end's
# fill type and reverb level - on freshly loaded instances of the built VST3, and measures the
# renders. A hosted plugin is the only place these are host-facing, so it is the wrapper's
# parameter list the check drives, not the processor's.
juce_add_console_app(MorphFXParamCheck PRODUCT_NAME "MorphFXParamCheck")

target_sources(MorphFXParamCheck PRIVATE
    Tests/ParamCheck.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/PresetSchema.cpp)

target_include_directories(MorphFXParamCheck PRIVATE Source)

target_compile_definitions(MorphFXParamCheck PRIVATE
    # The ids a host stores for automation, committed: a renumbered table changes no render, so
    # the check compares against this list rather than inferring that nothing moved.
    MORPHFX_PARAMETER_IDS_FILE="${CMAKE_CURRENT_SOURCE_DIR}/Tests/ParameterIds.txt"
    JUCE_PLUGINHOST_VST3=1
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

# Program-box check: constructs the processor and its editor directly, because a hosted VST3
# can be loaded but has no editor to pick a program in. Linking the sources is what lets the
# check drive the box and read the control the parameter drives.
juce_add_console_app(MorphFXProgramCheck PRODUCT_NAME "MorphFXProgramCheck")

target_sources(MorphFXProgramCheck PRIVATE
    Tests/ProgramCheck.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/PresetSchema.cpp)

target_compile_definitions(MorphFXProgramCheck PRIVATE
    # The sixteen rows as they ship, committed: the fill assertion compares each row against
    # the table that wrote it, so only a golden list can see a row's numbers change.
    MORPHFX_PROGRAMS_FILE="${CMAKE_CURRENT_SOURCE_DIR}/Tests/Programs.txt"
    # The editor section pumps the message loop: a parameter change reaches the control
    # through an AsyncUpdater, not on the call that made it.
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

# The check includes the processor's header rather than a copy of its declarations.
target_include_directories(MorphFXProgramCheck PRIVATE Source)

# Register check: the bank is storage the processor owns, and a host can only carry the
# state it is written into, so there is no host-facing call to test through the VST3.
# Linking the processor is what makes storing and pairing testable.
juce_add_console_app(MorphFXRegisterCheck PRODUCT_NAME "MorphFXRegisterCheck")

target_sources(MorphFXRegisterCheck PRIVATE
    Tests/RegisterCheck.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/PresetSchema.cpp)

# Version check: the two project() versions, the committed golden and the built bundle's PE
# FileVersion, compared rather than one of them trusted. v0.2.0 nearly shipped a download whose
# resource still said 0.1.0, because an incremental build reused the generated .rc and nothing
# read the binary back. It links no plugin code: the bundle is a file, and the version is a
# property of that file.
juce_add_console_app(MorphFXVersionCheck PRODUCT_NAME "MorphFXVersionCheck")

target_sources(MorphFXVersionCheck PRIVATE Tests/VersionCheck.cpp)

target_compile_definitions(MorphFXVersionCheck PRIVATE
    # The golden and both CMakeLists are read from the source tree, so the check compares what
    # a reviewer sees rather than a value baked into the check at configure time.
    MORPHFX_VERSION_FILE="${CMAKE_CURRENT_SOURCE_DIR}/Tests/BundleVersion.txt"
    MORPHFX_ROOT_CMAKE_FILE="${CMAKE_CURRENT_SOURCE_DIR}/../CMakeLists.txt"
    MORPHFX_ADAPTER_CMAKE_FILE="${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(MorphFXVersionCheck PRIVATE
    juce::juce_core
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Preset check: the document is built and read by the processor, and a file round trip is the
# user-facing path, so the check drives the processor rather than a copy of the schema. Linking
# the editor is what keeps the processor's createEditor() resolvable, as in the other checks.
juce_add_console_app(MorphFXPresetCheck PRODUCT_NAME "MorphFXPresetCheck")

target_sources(MorphFXPresetCheck PRIVATE
    Tests/PresetCheck.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/PresetSchema.cpp)

target_compile_definitions(MorphFXPresetCheck PRIVATE
    # The schema document's example is a preset like any other, so the check reads it from the
    # source tree: "the example is valid" is then a measurement rather than an inspection.
    MORPHFX_DOCS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../docs"
    # The timer section pumps the message loop: the retirement timer is started by an async
    # update, so a change's collection and its latency only happen once the loop is serviced.
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_include_directories(MorphFXPresetCheck PRIVATE Source)

target_compile_definitions(MorphFXRegisterCheck PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    # Every slot's program values as they ship, committed: the fill assertion compares the
    # slots with the function that builds them, so only a golden list can see the data move.
    MORPHFX_BANK_VALUES_FILE="${CMAKE_CURRENT_SOURCE_DIR}/Tests/BankValues.txt"
    # The editor block pumps the message loop to let the chooser's asynchronous change run.
    JUCE_MODAL_LOOPS_PERMITTED=1)

target_include_directories(MorphFXRegisterCheck PRIVATE Source)

target_link_libraries(MorphFXRegisterCheck PRIVATE
    MorphFXCore
    MorphFXPresetSeeds
    juce::juce_audio_utils
    juce::juce_gui_basics
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

target_link_libraries(MorphFXProgramCheck PRIVATE
    MorphFXCore
    MorphFXPresetSeeds
    juce::juce_audio_utils
    juce::juce_gui_basics
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

target_link_libraries(MorphFXHostCheck PRIVATE
    MorphFXCore
    MorphFXPresetSeeds
    juce::juce_audio_utils
    juce::juce_gui_basics
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

target_link_libraries(MorphFXParamCheck PRIVATE
    MorphFXCore
    MorphFXPresetSeeds
    juce::juce_audio_utils
    juce::juce_gui_basics
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# The listening rig for D5's pitch comparison. That comparison is a person's job, so the target
# exists to hand them matched renders rather than to assert anything, and it is the only place
# the build touches a third-party DSP library: this option off means the plugin and every check
# fetch and compile nothing new. On, it fetches signalsmith-stretch (MIT) at a pinned tag.
option(MORPHFX_LISTENING_RIG "Build MorphFXShiftCompare, which fetches signalsmith-stretch" OFF)

if(MORPHFX_LISTENING_RIG)
    include(FetchContent)
    FetchContent_Declare(
        signalsmith_stretch
        GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git
        GIT_TAG 1.4.0
        GIT_SHALLOW ON)
    FetchContent_MakeAvailable(signalsmith_stretch)

    juce_add_console_app(MorphFXShiftCompare PRODUCT_NAME "MorphFXShiftCompare")

    target_sources(MorphFXShiftCompare PRIVATE Tools/ShiftCompare.cpp)

    # The float WAV helpers it shares with the console checks live beside them.
    target_include_directories(MorphFXShiftCompare PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Tests)

    target_compile_definitions(MorphFXShiftCompare PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0)

    if(MSVC)
        # The challenger's template instantiation is large; this is the flag its own CMake sets.
        target_compile_options(MorphFXShiftCompare PRIVATE /bigobj)
    endif()

    target_link_libraries(MorphFXShiftCompare PRIVATE
        MorphFXCore
        signalsmith-stretch
        juce::juce_audio_formats
        PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)
endif()

target_link_libraries(MorphFXPresetCheck PRIVATE
    MorphFXCore
    MorphFXPresetSeeds
    juce::juce_audio_utils
    juce::juce_gui_basics
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
# Render check (Phase 5 task 11's host-free half): renders one fixed state through the built
# VST3 with one fixed input, writes both, and can measure another renderer's output against the
# stated tolerance. It loads the plugin the way a host does, so the reference is the shipped
# binary's output rather than a linked copy of the processor's.
juce_add_console_app(MorphFXRenderCheck PRODUCT_NAME "MorphFXRenderCheck")

target_sources(MorphFXRenderCheck PRIVATE
    Tests/RenderCheck.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/PresetSchema.cpp)

target_include_directories(MorphFXRenderCheck PRIVATE Source)

target_compile_definitions(MorphFXRenderCheck PRIVATE
    JUCE_PLUGINHOST_VST3=1
    # Instantiation completes on the message thread, which a console app has to run itself.
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(MorphFXRenderCheck PRIVATE
    MorphFXCore
    MorphFXPresetSeeds
    juce::juce_audio_formats
    juce::juce_audio_utils
    juce::juce_gui_basics
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Standalone check (Phase 5 task 2): the application's audio path is AudioProcessorPlayer over
# the same PluginProcessor the VST3 wraps, and nothing drove it - the application's device is
# not something a console check can open, but the player is. It renders the render check's
# state and input through that path and measures the result against the VST3 reference.
juce_add_console_app(MorphFXStandaloneCheck PRODUCT_NAME "MorphFXStandaloneCheck")

target_sources(MorphFXStandaloneCheck PRIVATE
    Tests/StandaloneCheck.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/PresetSchema.cpp
    Source/StandaloneRecorder.cpp
    Source/StandaloneSetup.cpp)

target_include_directories(MorphFXStandaloneCheck PRIVATE Source)

target_compile_definitions(MorphFXStandaloneCheck PRIVATE
    # The MIDI wiring check pumps the message loop: Morph Position settles through an
    # AsyncUpdater after the sequencer writes it.
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(MorphFXStandaloneCheck PRIVATE
    MorphFXCore
    MorphFXPresetSeeds
    juce::juce_audio_formats
    juce::juce_audio_utils
    juce::juce_gui_basics
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Slice 7.2: the editor inside a host. The built VST3 is loaded through JUCE's host code and
# its editor is created by the hosted instance; the check drives the host/editor parameter
# path in both directions and a program pick.
juce_add_console_app(MorphFXHostedEditorCheck PRODUCT_NAME "MorphFXHostedEditorCheck")

target_sources(MorphFXHostedEditorCheck PRIVATE
    Tests/HostedEditorCheck.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/PresetSchema.cpp)

target_include_directories(MorphFXHostedEditorCheck PRIVATE Source)

target_compile_definitions(MorphFXHostedEditorCheck PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(MorphFXHostedEditorCheck PRIVATE
    MorphFXCore
    MorphFXPresetSeeds
    juce::juce_audio_formats
    juce::juce_audio_utils
    juce::juce_gui_basics
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Slice 7.2: a real DAW project render. The project, its input and the REAPER reference are
# committed; RenderProject.ps1 renders the project through REAPER and the built VST3, and
# this check measures the samples against the reference and the dry input.
juce_add_console_app(MorphFXProjectCheck PRODUCT_NAME "MorphFXProjectCheck")

target_sources(MorphFXProjectCheck PRIVATE Tests/ProjectCheck.cpp)

target_compile_definitions(MorphFXProjectCheck PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(MorphFXProjectCheck PRIVATE
    juce::juce_audio_formats
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# The console checks build a PluginProcessor on their own stack, and that frame has sat close
# to the 1 MB a console app gets: the gesture recorder's buffer tipped ProgramCheck over, and a
# slice that only adds to the core should not be able to move where a check crashes. A larger
# stack makes the room explicit rather than something each slice has to measure again.
if(MSVC)
    foreach(check
            MorphFXVersionCheck
            MorphFXRegisterCheck
            MorphFXProgramCheck
            MorphFXHostCheck
            MorphFXParamCheck
            MorphFXPresetCheck
            MorphFXRenderCheck
            MorphFXStandaloneCheck
            MorphFXHostedEditorCheck
            MorphFXProjectCheck
            MorphFXShiftCompare)
        if(TARGET ${check})
            target_link_options(${check} PRIVATE "/STACK:8388608")
        endif()
    endforeach()
endif()
