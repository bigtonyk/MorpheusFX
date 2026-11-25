# Unit tests for the delay line, filter and engine signal flow
add_executable(DelayTest
    main_DelayTest.cpp
    DelayLineTest.cpp
    AllocationProbe.cpp
    TestSupport.h
    AllocationProbe.h
)

target_link_libraries(DelayTest PRIVATE MorphFXCore)

add_test(NAME DelayTest COMMAND DelayTest)
