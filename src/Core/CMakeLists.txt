# Core DSP engine library
add_library(MorphFXCore CoreEngine.h BufferLayout.h Parameter.h DelayLine.h LFO.h Filter.h)

set_target_properties(MorphFXCore PROPERTIES
    CXX_STANDARD 20
    CXX_EXTENSIONS OFF
)

# Source files for the core engine
target_sources(MorphFXCore PRIVATE
    CoreEngine.cpp
    BufferLayout.cpp
    Parameter.cpp
    DelayLine.cpp
    LFO.cpp
    Filter.cpp
)

# Include directories
target_include_directories(MorphFXCore PRIVATE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:include/MorphFX>
)