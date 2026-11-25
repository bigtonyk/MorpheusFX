# Filter DSP module
add_library(MorphFXFilter Filter.cpp Filter.h)

set_target_properties(MorphFXFilter PROPERTIES
    CXX_STANDARD 20
    CXX_EXTENSIONS OFF
)

# Source files
target_sources(MorphFXFilter PRIVATE
    Filter.cpp
    Filter.h
)

# Include directories
target_include_directories(MorphFXFilter PRIVATE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:include/MorphFX/Dsp/Filters>
)