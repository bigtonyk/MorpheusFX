#include "CoreEngine.h"
#include "AllocationProbe.h"
#include "TestSupport.h"

#include <algorithm>
#include <cmath>
#include <vector>

// Defined in DelayLineTest.cpp.
void test_delay_line_silence();
void test_delay_line_impulse_timing();
void test_delay_line_set_delay();
void test_delay_line_reconfigure();
void test_filter_channel_handling();
void test_no_nan_output();

int g_testFailures = 0;

namespace {

constexpr int kSampleRate = 44100;
constexpr int kBlockSize = 256;

/// Render interleaved audio through an engine, in host-sized blocks.
std::vector<float> render(MorphFX::CoreEngine& engine,
                          const std::vector<float>& input,
                          int frames,
                          int channels) {
    std::vector<float> output(static_cast<std::size_t>(frames) * channels, 0.0f);

    int offset = 0;
    while (offset < frames) {
        const int chunk = std::min(kBlockSize, frames - offset);
        const std::size_t sampleOffset = static_cast<std::size_t>(offset) * channels;
        engine.process(input.data() + sampleOffset,
                       output.data() + sampleOffset,
                       chunk);
        offset += chunk;
    }
    return output;
}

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

double tailEnergy(const std::vector<float>& buffer, int fromFrame) {
    double energy = 0.0;
    for (std::size_t i = static_cast<std::size_t>(fromFrame); i < buffer.size(); ++i) {
        energy += static_cast<double>(buffer[i]) * static_cast<double>(buffer[i]);
    }
    return energy;
}

void test_engine_lfo_does_not_overwrite_audio() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setDelayTimeA(100.0f);
    engine.setDelayTimeB(250.0f);
    engine.setFilterCutoff(20000.0f);
    engine.setLFOFrequency(5.0f);
    engine.setModulationDepth(0.0f);

    const int frames = kBlockSize * 8;
    std::vector<float> silence(frames, 0.0f);
    const std::vector<float> output = render(engine, silence, frames, 1);

    float maxAbs = 0.0f;
    for (float value : output) {
        maxAbs = std::max(maxAbs, std::fabs(value));
    }

    // The old engine wrote the LFO waveform into the audio buffer, so silence
    // came out as a 5 Hz sine.
    CHECK(maxAbs == 0.0f);
    std::cout << "[PASS] engine: LFO leaves the audio buffer alone\n";
}

void test_engine_delay_timing() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setDelayTimeA(100.0f);
    engine.setDelayTimeB(250.0f);
    engine.setFilterCutoff(20000.0f);

    const int frames = 8192;
    std::vector<float> input(frames, 0.0f);
    input[0] = 1.0f;
    const std::vector<float> output = render(engine, input, frames, 1);

    float peak = 0.0f;
    const int peakIndex = findPeakIndex(output, peak);

    CHECK(std::abs(peakIndex - 4410) <= 1); // 100 ms at 44.1 kHz
    CHECK(peak > 0.5f);
    std::cout << "[PASS] engine: delayed impulse at " << peakIndex
              << " (expected ~4410)\n";
}

void test_engine_morph_selects_path() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setDelayTimeA(100.0f);
    engine.setDelayTimeB(50.0f);
    engine.setFilterCutoff(20000.0f);
    engine.setMorphPosition(1.0f); // path B only

    const int frames = 4096;
    std::vector<float> input(frames, 0.0f);
    input[0] = 1.0f;
    const std::vector<float> output = render(engine, input, frames, 1);

    float peak = 0.0f;
    const int peakIndex = findPeakIndex(output, peak);

    CHECK(std::abs(peakIndex - 2205) <= 1); // 50 ms at 44.1 kHz
    CHECK(peak > 0.5f);
    std::cout << "[PASS] engine: morph position 1.0 selects path B at "
              << peakIndex << "\n";
}

void test_engine_stereo_isolation() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 2));
    engine.setDelayTimeA(50.0f);
    engine.setFilterCutoff(20000.0f);

    const int frames = 4096;
    std::vector<float> input(static_cast<std::size_t>(frames) * 2, 0.0f);
    input[1] = 1.0f; // impulse on the right channel only
    const std::vector<float> output = render(engine, input, frames, 2);

    float leftMax = 0.0f;
    float rightPeak = 0.0f;
    int rightPeakIndex = 0;
    for (int i = 0; i < frames; ++i) {
        leftMax = std::max(leftMax, std::fabs(output[i * 2 + 0]));
        const float magnitude = std::fabs(output[i * 2 + 1]);
        if (magnitude > rightPeak) {
            rightPeak = magnitude;
            rightPeakIndex = i;
        }
    }

    CHECK(leftMax == 0.0f);
    CHECK(std::abs(rightPeakIndex - 2205) <= 1);
    CHECK(rightPeak > 0.5f);
    std::cout << "[PASS] engine: stereo channels stay independent\n";
}

void test_engine_feedback_is_bounded() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setDelayTimeA(20.0f);
    engine.setDelayTimeB(30.0f);
    engine.setFilterCutoff(20000.0f);

    // Absurd requests must be clamped, not honoured.
    engine.setFeedbackA(5.0f);
    engine.setFeedbackB(5.0f);
    engine.setCrossFeedback(5.0f);

    CHECK(engine.getFeedbackA() <= 0.9f + 1e-6f);
    CHECK(engine.getFeedbackB() <= 0.9f + 1e-6f);
    CHECK(engine.getCrossFeedback() <= 0.95f + 1e-6f);

    const int frames = 200000;
    std::vector<float> input(frames, 0.0f);
    input[0] = 1.0f;
    const std::vector<float> output = render(engine, input, frames, 1);

    float maxAbs = 0.0f;
    bool allFinite = true;
    for (float value : output) {
        allFinite = allFinite && std::isfinite(value);
        maxAbs = std::max(maxAbs, std::fabs(value));
    }

    CHECK(allFinite);
    CHECK(maxAbs <= 4.0f + 1e-4f);
    std::cout << "[PASS] engine: maximum feedback stays bounded (max |out| = "
              << maxAbs << ")\n";
}

void test_engine_feedback_tails() {
    const auto renderTailEnergy = [](bool selfFeedback, bool crossFeedback) {
        MorphFX::CoreEngine engine;
        engine.create(kSampleRate, kBlockSize, 1);
        engine.setDelayTimeA(20.0f);
        engine.setDelayTimeB(30.0f);
        engine.setFilterCutoff(20000.0f);
        if (selfFeedback) {
            engine.setFeedbackA(0.8f);
        }
        if (crossFeedback) {
            engine.setCrossFeedback(0.8f);
        }

        const int frames = kSampleRate; // one second
        std::vector<float> input(frames, 0.0f);
        input[0] = 1.0f;
        const std::vector<float> output = render(engine, input, frames, 1);
        return tailEnergy(output, 10000);
    };

    // No feedback: the single echo has died out before frame 10 000.
    CHECK(renderTailEnergy(false, false) < 1e-6);
    // Self-feedback recirculates the impulse inside path A.
    CHECK(renderTailEnergy(true, false) > 1e-6);
    // Cross-feedback recirculates between the two paths.
    CHECK(renderTailEnergy(false, true) > 1e-6);

    std::cout << "[PASS] engine: self and cross feedback produce decaying tails\n";
}

void test_engine_process_makes_no_allocations() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 2));
    engine.setDelayTimeA(60.0f);
    engine.setDelayTimeB(180.0f);
    engine.setFeedbackA(0.4f);
    engine.setFeedbackB(0.3f);
    engine.setCrossFeedback(0.2f);
    engine.setLFOFrequency(1.5f);
    engine.setModulationDepth(8.0f);
    engine.setFilterCutoff(12000.0f);

    // Buffers and all engine memory are prepared up front, as a host would.
    std::vector<float> input(static_cast<std::size_t>(kBlockSize) * 2, 0.0f);
    std::vector<float> output(static_cast<std::size_t>(kBlockSize) * 2, 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>(i % 97) / 97.0f - 0.5f;
    }

    // Self-check: a probe that never fires would make the real check vacuous.
    test::beginAllocationProbe();
    float* scratch = new float[64];
    delete[] scratch;
    CHECK(test::endAllocationProbe() > 0);

    test::beginAllocationProbe();
    for (int block = 0; block < 64; ++block) {
        engine.process(input.data(), output.data(), kBlockSize);
    }
    const std::size_t allocations = test::endAllocationProbe();

    CHECK(allocations == 0);
    std::cout << "[PASS] engine: process() made " << allocations
              << " allocations over 64 blocks\n";
}

} // namespace

int main() {
    std::cout << "MorphFX DSP tests\n" << std::endl;

    test_delay_line_silence();
    test_delay_line_impulse_timing();
    test_delay_line_set_delay();
    test_delay_line_reconfigure();
    test_filter_channel_handling();
    test_no_nan_output();

    test_engine_lfo_does_not_overwrite_audio();
    test_engine_delay_timing();
    test_engine_morph_selects_path();
    test_engine_stereo_isolation();
    test_engine_feedback_is_bounded();
    test_engine_feedback_tails();
    test_engine_process_makes_no_allocations();

    if (g_testFailures == 0) {
        std::cout << "\nALL TESTS PASSED" << std::endl;
        return 0;
    }

    std::cerr << "\n" << g_testFailures << " CHECK(S) FAILED" << std::endl;
    return 1;
}
