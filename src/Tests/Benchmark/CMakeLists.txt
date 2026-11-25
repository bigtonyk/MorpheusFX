# Offline CPU benchmark for the core engine (not part of the test suite)
add_executable(MorphFXBenchmark Benchmark.cpp)

target_link_libraries(MorphFXBenchmark PRIVATE MorphFXCore)
