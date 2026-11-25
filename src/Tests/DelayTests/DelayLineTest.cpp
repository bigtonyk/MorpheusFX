#include "DelayLine.h"
#include "Filter.h"
#include "TestSupport.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

constexpr int kSampleRate = 44100;

int findPeakIndex(const std::vector<float>& buffer, float& peakMagnitude) {
    int peakIndex = 0;
    float peak = 0.0f;
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        const float magnitude = std::fabs(buffer[i]);
        if (magnitude > peak) {
            peak = magnitude;
            peakIndex = static_cast<int>(i);
        }
    }
    peakMagnitude = peak;
    return peakIndex;
}

} // namespace

void test_delay_line_silence() {
    MorphFX::DelayLine delay;
    delay.initialize(kSampleRate, 1000.0f);

    std::vector<float> input(512, 0.0f);
    std::vector<float> output(512, 0.0f);
    delay.process(input.data(), output.data(), 512);

    float maxAbs = 0.0f;
    for (float value : output) {
        maxAbs = std::max(maxAbs, std::fabs(value));
    }
    CHECK(maxAbs == 0.0f);
    std::cout << "[PASS] delay line: silence in, silence out\n";
}

void test_delay_line_impulse_timing() {
    MorphFX::DelayLine delay;
    delay.initialize(kSampleRate, 1000.0f);
    delay.setDelayTime(100.0f);

    const int frames = 8192;
    std::vector<float> input(frames, 0.0f);
    std::vector<float> output(frames, 0.0f);
    input[0] = 1.0f;

    delay.process(input.data(), output.data(), frames);

    float peak = 0.0f;
    const int peakIndex = findPeakIndex(output, peak);
    const int expected = 4410; // 100 ms at 44.1 kHz

    CHECK(peakIndex == expected);
    CHECK_NEAR(peak, 1.0f, 1e-6f);
    CHECK_NEAR(output[expected - 1], 0.0f, 1e-6f);
    CHECK_NEAR(output[expected + 1], 0.0f, 1e-6f);
    std::cout << "[PASS] delay line: impulse peak at " << peakIndex
              << " (expected " << expected << ")\n";
}

void test_delay_line_set_delay() {
    MorphFX::DelayLine delay;
    delay.initialize(kSampleRate, 1000.0f);

    delay.setDelayTime(100.0f);
    CHECK_NEAR(delay.getDelayTime(), 100.0f, 1e-6f);

    // Requests beyond the configured maximum are clamped.
    delay.setDelayTime(5000.0f);
    CHECK_NEAR(delay.getDelayTime(), 1000.0f, 1e-6f);
    std::cout << "[PASS] delay line: delay time set and clamped\n";
}

void test_delay_line_reconfigure() {
    MorphFX::DelayLine delay;
    delay.initialize(kSampleRate, 1000.0f);
    delay.setDelayTime(100.0f);

    delay.reconfigure(96000);
    CHECK(delay.getSampleRate() == 96000);
    CHECK_NEAR(delay.getDelayTime(), 100.0f, 1e-6f);

    const int frames = 16384;
    std::vector<float> input(frames, 0.0f);
    std::vector<float> output(frames, 0.0f);
    input[0] = 1.0f;

    delay.process(input.data(), output.data(), frames);

    float peak = 0.0f;
    const int peakIndex = findPeakIndex(output, peak);
    const int expected = 9600; // 100 ms at 96 kHz

    CHECK(peakIndex == expected);
    CHECK_NEAR(peak, 1.0f, 1e-6f);
    std::cout << "[PASS] delay line: reconfigure to 96 kHz -> peak at "
              << peakIndex << " (expected " << expected << ")\n";
}

void test_filter_channel_handling() {
    // Stereo: each channel has independent state.
    MorphFX::Filter filter;
    filter.initialize(kSampleRate, 2);
    filter.setCutoffFrequency(20000.0f);

    const int frames = 512;
    std::vector<float> input(frames * 2, 0.0f);
    std::vector<float> output(frames * 2, 0.0f);
    for (int i = 0; i < frames; ++i) {
        input[i * 2 + 0] = 1.0f; // DC on the left, silence on the right
    }

    filter.process(input.data(), output.data(), frames);

    float rightMax = 0.0f;
    for (int i = 0; i < frames; ++i) {
        rightMax = std::max(rightMax, std::fabs(output[i * 2 + 1]));
    }

    CHECK_NEAR(output[(frames - 1) * 2], 1.0f, 0.01f); // low-pass DC gain
    CHECK(rightMax == 0.0f);                            // no state bleed
    std::cout << "[PASS] filter: stereo channels keep independent state\n";

    // Mono: must not read past the end of the interleaved buffer.
    MorphFX::Filter mono;
    mono.initialize(kSampleRate, 1);
    mono.setCutoffFrequency(20000.0f);

    std::vector<float> monoInput(frames, 1.0f);
    std::vector<float> monoOutput(frames, 0.0f);
    mono.process(monoInput.data(), monoOutput.data(), frames);

    CHECK_NEAR(monoOutput[frames - 1], 1.0f, 0.01f);
    std::cout << "[PASS] filter: mono processing in bounds\n";
}

void test_no_nan_output() {
    MorphFX::DelayLine delay;
    delay.initialize(kSampleRate, 500.0f, 2);
    delay.setDelayTime(37.5f);

    const int frames = 2048;
    std::vector<float> input(frames * 2, 0.0f);
    std::vector<float> output(frames * 2, 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = (i % 32 == 0) ? 1.0f : -1.0f;
    }

    bool allFinite = true;
    for (int block = 0; block < 8; ++block) {
        delay.process(input.data(), output.data(), frames);
        for (float value : output) {
            allFinite = allFinite && std::isfinite(value);
        }
    }

    CHECK(allFinite);
    std::cout << "[PASS] delay line: 8 blocks of full-scale input stay finite\n";
}
