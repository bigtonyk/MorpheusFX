# Unit tests for the delay line, filter, engine signal flow and parameters
add_executable(DelayTest
    main_DelayTest.cpp
    DelayLineTest.cpp
    ParameterTest.cpp
    MorphTest.cpp
    TopologyTest.cpp
    CrossfadeTest.cpp
    GraphStateTest.cpp
    FeedbackToneTest.cpp
    TapDelayTest.cpp
    MatrixTest.cpp
    FilterTypeTest.cpp
    ReverbTest.cpp
    PitchShiftTest.cpp
    RandomTest.cpp
    ResourceTest.cpp
    TransitionTest.cpp
    AllocationProbe.cpp
    TestSupport.h
    AllocationProbe.h
)

target_link_libraries(DelayTest PRIVATE MorphFXCore)

add_test(NAME DelayTest COMMAND DelayTest)
