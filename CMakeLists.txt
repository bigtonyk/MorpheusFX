cmake_minimum_required(VERSION 3.20)

project(MorphFX VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Default to a Debug build for single-config generators (Ninja, Makefiles).
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

enable_testing()

# Core DSP engine (host-independent, no audio-framework dependency)
add_subdirectory(src/Core)

# Unit tests
add_subdirectory(src/Tests)

# Install targets
install(TARGETS MorphFXCore DESTINATION lib)
install(DIRECTORY src/Core/ DESTINATION include/MorphFX FILES_MATCHING PATTERN "*.h")
