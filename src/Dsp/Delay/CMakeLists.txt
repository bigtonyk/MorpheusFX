# Delay line DSP module
add_library(MorphFXDelay DelayLine.cpp DelayLine.h)

set_target_properties(MorphFXDelay PROPERTIES
    CXX_STANDARD 20
    CXX_EXTENSIONS OFF
)

# Source files
target_sources(MorphFXDelay PRIVATE
    DelayLine.cpp
    DelayLine.h
)

# Include directories
target_include_directories(MorphFXDelay PRIVATE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:include/MorphFX/Dsp/Delay>
)