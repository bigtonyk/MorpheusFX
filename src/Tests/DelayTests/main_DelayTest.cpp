#include "DelayLine.h"
#include <iostream>
#include <cmath>
#include <cassert>

int main() {
    // Create delay line with 44100 samples max delay (1 second at 44.1kHz)
    MorphFX::DelayLine delay(44100, 44100.0f); // maxSamples, maxDelayMs
    
    // Initialize with sample rate
    delay.prepare(44100, 1, 512); // sampleRate, numChannels, blockSize
    
    // Test 1: Process silence - should produce silence
    float input[512] = {0};
    float output[512] = {0};
    delay.process(input, output);
    
    bool pass = true;
    for (int i = 0; i < 512; i++) {
        if (std::abs(output[i]) > 0.0001f) {
            pass = false;
            break;
        }
    }
    std::cout << "Test 1 - Silence processing: " << (pass ? "PASS" : "FAIL") << std::endl;
    
    // Test 2: Process a simple impulse
    for (int i = 0; i < 512; i++) input[i] = 0.0f;
    input[0] = 1.0f; // impulse at sample 0
    
    delay.process(input, output);
    
    // Check that output starts at 0 and has some response
    pass = (std::abs(output[0]) < 0.5f); // impulse shouldn't appear immediately due to delay
    std::cout << "Test 2 - Impulse response starts quiet: " << (pass ? "PASS" : "FAIL") << std::endl;
    
    // Test 3: Set delay time and verify
    delay.setDelayTime(100.0f); // 100ms delay
    delay.process(input, output);
    
    // After 100ms (441 samples at 44.1kHz), we should see the impulse
    int delaySamples = 44100 * 100 / 1000; // 441 samples
    pass = (std::abs(output[delaySamples]) > 0.1f); // Should have some output after delay
    std::cout << "Test 3 - Delay time setting: " << (pass ? "PASS" : "FAIL") << std::endl;
    
    std::cout << "\nAll tests completed." << std::endl;
    return pass ? 0 : 1;
}