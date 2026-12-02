# Core DSP engine library
add_library(MorphFXCore
    CoreEngine.h
    CoreEngine.cpp
    DelayLine.h
    DelayLine.cpp
    Filter.h
    Filter.cpp
    GraphCrossfade.h
    GraphCrossfade.cpp
    GraphStateHandoff.h
    GraphStateHandoff.cpp
    GraphTopology.h
    GraphTopology.cpp
    LFO.h
    LFO.cpp
    MathConstants.h
    Matrix.h
    Matrix.cpp
    MorphConfiguration.h
    MorphConfiguration.cpp
    MorphController.h
    MorphController.cpp
    Parameter.h
    Parameter.cpp
    PitchShifter.h
    PitchShifter.cpp
    Randomizer.h
    Randomizer.cpp
    ReverbNetwork.h
    ReverbNetwork.cpp
    SmoothedValue.h
    TransitionPlan.h
    TransitionPlan.cpp
)

set_target_properties(MorphFXCore PROPERTIES
    CXX_STANDARD 20
    CXX_EXTENSIONS OFF
)

# PUBLIC so consumers (tests, future plugin adapters) inherit the headers.
target_include_directories(MorphFXCore PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:include/MorphFX>
)
