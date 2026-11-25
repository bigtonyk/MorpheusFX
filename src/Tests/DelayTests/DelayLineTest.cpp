#include "DelayLine.h"
#include "Filter.h"
#include "LFO.h"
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

void test_lfo_rate_and_phase() {
    constexpr int sampleRate = 44100;
    constexpr float twoPi = 6.283185307179586f;
    const int period = sampleRate; // 1 Hz at 44.1 kHz

    // Sine and triangle are sine-aligned: zero at the start, +1 at a quarter
    // period, zero at half, -1 at three quarters.
    for (int waveform : {0, 1}) {
        MorphFX::LFO oscillator;
        oscillator.initialize(sampleRate);
        oscillator.setFrequency(1.0f);
        oscillator.setWaveform(waveform);

        std::vector<float> cycle(static_cast<std::size_t>(period), 0.0f);
        oscillator.process(cycle.data(), period);

        CHECK_NEAR(cycle[0], 0.0f, 1e-6f);
        CHECK(cycle[1] > 0.0f);
        CHECK_NEAR(cycle[period / 4], 1.0f, 1e-4f);
        CHECK_NEAR(cycle[period / 2], 0.0f, 1e-3f);
        CHECK_NEAR(cycle[3 * period / 4], -1.0f, 1e-3f);
    }

    // Square rides the sign of the sine: +1 through the positive half, -1
    // through the negative half, flipping at the sine's zero crossing. The
    // transition sample itself is not asserted, only the samples either side.
    {
        MorphFX::LFO square;
        square.initialize(sampleRate);
        square.setFrequency(1.0f);
        square.setWaveform(2);

        std::vector<float> cycle(static_cast<std::size_t>(period), 0.0f);
        square.process(cycle.data(), period);

        CHECK_NEAR(cycle[0], 1.0f, 1e-6f);
        CHECK_NEAR(cycle[period / 4], 1.0f, 1e-6f);
        CHECK_NEAR(cycle[period / 2 - 1], 1.0f, 1e-6f);
        CHECK_NEAR(cycle[period / 2 + 1], -1.0f, 1e-6f);
        CHECK_NEAR(cycle[3 * period / 4], -1.0f, 1e-6f);
    }

    // Phase offset: a quarter-cycle offset starts at the peak, and a quarter
    // period later the sine is back at zero, so the offset keeps advancing.
    {
        MorphFX::LFO offset;
        offset.initialize(sampleRate);
        offset.setFrequency(1.0f);
        offset.setWaveform(0);
        offset.setPhase(twoPi * 0.25f);

        std::vector<float> buffer(static_cast<std::size_t>(period / 4) + 1, 0.0f);
        offset.process(buffer.data(), static_cast<int>(buffer.size()));
        CHECK_NEAR(buffer[0], 1.0f, 1e-4f);
        CHECK_NEAR(buffer[period / 4], 0.0f, 1e-3f);
    }

    // Rate: one period is the interval between rising zero crossings, measured
    // between the crossings themselves so the window edges cannot bias it. With
    // the double-precision accumulator 5 Hz holds to 0.01% at every rate.
    double worstRateErrorPercent = 0.0;
    for (int rate : {44100, 48000, 88200, 96000, 192000}) {
        MorphFX::LFO oscillator;
        oscillator.initialize(rate);
        oscillator.setFrequency(5.0f);

        const int frames = rate * 4;
        std::vector<float> measured(static_cast<std::size_t>(frames), 0.0f);
        oscillator.process(measured.data(), frames);

        std::vector<int> crossings;
        for (int i = 1; i < frames; ++i) {
            if (measured[static_cast<std::size_t>(i) - 1] < 0.0f &&
                measured[static_cast<std::size_t>(i)] >= 0.0f) {
                crossings.push_back(i);
            }
        }

        // Without two crossings there is nothing to measure: fail instead of
        // silently skipping the rate assertion.
        CHECK(crossings.size() >= 2);
        if (crossings.size() >= 2) {
            const double seconds =
                static_cast<double>(crossings.back() - crossings.front()) /
                static_cast<double>(rate);
            const double cycles = static_cast<double>(crossings.size() - 1);
            const double frequency = cycles / seconds;
            worstRateErrorPercent =
                std::max(worstRateErrorPercent, std::fabs(frequency - 5.0) / 5.0 * 100.0);
            CHECK_NEAR(frequency, 5.0, 0.0005);
        }
    }

    // Both shaped waveforms flip sign twice per cycle, so the interval between
    // sign changes is half a period. Full scale and the half-period are checked
    // together.
    int worstHalfPeriodError = 0;
    for (int waveform : {1, 2}) {
        MorphFX::LFO oscillator;
        oscillator.initialize(sampleRate);
        oscillator.setFrequency(1.0f);
        oscillator.setWaveform(waveform);

        const int frames = sampleRate * 2;
        std::vector<float> shape(static_cast<std::size_t>(frames), 0.0f);
        oscillator.process(shape.data(), frames);

        float peak = std::fabs(shape[0]);
        std::vector<int> transitions;
        for (int i = 1; i < frames; ++i) {
            peak = std::max(peak, std::fabs(shape[static_cast<std::size_t>(i)]));
            const bool wasPositive = shape[static_cast<std::size_t>(i) - 1] > 0.0f;
            const bool isPositive = shape[static_cast<std::size_t>(i)] > 0.0f;
            if (wasPositive != isPositive) {
                transitions.push_back(i);
            }
        }

        CHECK_NEAR(peak, 1.0f, 1e-3f);
        CHECK(transitions.size() >= 2);
        for (std::size_t t = 1; t < transitions.size(); ++t) {
            const int halfPeriod = transitions[t] - transitions[t - 1];
            const int difference = halfPeriod - sampleRate / 2;
            worstHalfPeriodError =
                std::max(worstHalfPeriodError, std::abs(difference));
            CHECK(std::abs(difference) <= 2); // samples, not a percentage
        }
    }

    std::cout << "[PASS] LFO: sine-aligned shapes, offset and rate (worst rate "
              << worstRateErrorPercent << "%, worst half-period "
              << worstHalfPeriodError << " samples)\n";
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
