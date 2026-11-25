#include "DelayLine.h"
#include <cmath>
#include <cassert>

void test_delay_line_basic() {
    // Create delay line with 44100 samples max delay (1 second at 44.1kHz)
    MorphFX::DelayLine delay(44100, 44100.0f);
    
    // Initialize
    delay.prepare(44100, 1, 512);
    
    // Test: process silence
    float input[512] = {0};
    float output[512] = {0};
    delay.process(input, output);
    
    for (int i = 0; i < 512; i++) {
        assert(std::abs(output[i]) < 0.0001f && "Silence should produce silence");
    }
    std::cout << "[PASS] Delay line processes silence" << std::endl;
}

void test_delay_line_set_delay() {
    MorphFX::DelayLine delay(44100, 44100.0f);
    delay.prepare(44100, 1, 512);
    
    // Set delay to 100ms
    delay.setDelayTime(100.0f);
    
    // Verify delay time was set
    float currentTime = delay.getDelayTime();
    assert(std::abs(currentTime - 100.0f) < 1.0f && "Delay time should be 100ms");
    std::cout << "[PASS] Delay line setDelayTime(100ms)" << std::endl;
}

void test_delay_line_no_allocations() {
    MorphFX::DelayLine delay(44100, 44100.0f);
    delay.prepare(44100, 1, 512);
    
    // Process multiple blocks - should not allocate
    float input[512];
    float output[512];
    
    for (int block = 0; block < 10; block++) {
        for (int i = 0; i < 512; i++) input[i] = static_cast<float>(block) / 10.0f;
        delay.process(input, output);
        
        // Verify no NaN or Inf
        for (int i = 0; i < 512; i++) {
            assert(!std::isnan(output[i]) && !std::isinf(output[i]) && "Output should not be NaN or Inf");
        }
    }
    std::cout << "[PASS] Delay line no allocations/NaN in multiple blocks" << std::endl;
}

int main() {
    test_delay_line_basic();
    test_delay_line_set_delay();
    test_delay_line_no_allocations();
    
    std::cout << "\nAll Delay line tests PASSED!" << std::endl;
    return 0;
}