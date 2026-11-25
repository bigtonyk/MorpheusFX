# Unit tests for Delay line
add_executable(DelayTest main_DelayTest.cpp DelayLineTest.cpp)

target_link_libraries(DelayTest PRIVATE
    MorphFXCore
    MorphFXDelay
)

target_include_directories(DelayTest PRIVATE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/..>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:include>
)

add_test(NAME DelayTest COMMAND DelayTest)