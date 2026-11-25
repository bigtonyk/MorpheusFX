cmake_minimum_required(VERSION 3.20)
project(MorphFX CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Build type
option(CMAKE_BUILD_TYPE "Build type" Debug)

# Core library
add_subdirectory(src/Core)
add_subdirectory(src/Dsp)
add_subdirectory(src/Tests)

# Install targets
install(TARGETS MorphFXCore DESTINATION lib)
install(TARGETS MorphFXTests DESTINATION bin)