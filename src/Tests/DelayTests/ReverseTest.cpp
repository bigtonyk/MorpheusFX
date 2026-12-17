#include "CoreEngine.h"
#include "GraphTopology.h"
#include "TestSupport.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <utility>
#include <vector>

// Slice 17.2: the reverse echo reader. Each path reads the block the loop has just recorded
// backward from its existing 2 s line, capped at 1000 ms, and crossfades that read with the
// forward read. At reverse 0 the reader does not run, so the forward render stays exact.

namespace {

constexpr int kRate = 44100;
constexpr int kBlock = 256;

std::vector<float> render(MorphFX::CoreEngine& engine, const std::vector<float>& input,
                          int channels) {
    std::vector<float> output(input.size(), 0.0f);
    const int frames = static_cast<int>(input.size()) / channels;
    int offset = 0;
    while (offset < frames) {
        const int chunk = std::min(kBlock, frames - offset);
        engine.process(input.data() + static_cast<std::size_t>(offset) * channels,
                       output.data() + static_cast<std::size_t>(offset) * channels, chunk);
        offset += chunk;
    }
    return output;
}

void setNeutral(MorphFX::CoreEngine& engine) {
    engine.setParameter(MorphFX::ParameterId::FeedbackA, 0.0f);
    engine.setParameter(MorphFX::ParameterId::FeedbackB, 0.0f);
    engine.setParameter(MorphFX::ParameterId::CrossFeedback, 0.0f);
    engine.setParameter(MorphFX::ParameterId::FilterCutoffHz, 20000.0f);
    engine.setParameter(MorphFX::ParameterId::FeedbackToneA, 20000.0f);
    engine.setParameter(MorphFX::ParameterId::FeedbackToneB, 20000.0f);
    engine.setParameter(MorphFX::ParameterId::Mix, 1.0f);
    engine.setParameter(MorphFX::ParameterId::ModFxLevel, 1.0f);
    engine.setParameter(MorphFX::ParameterId::EchoFxLevel, 1.0f);
    engine.setParameter(MorphFX::ParameterId::Envelope, 0.0f);
    engine.setParameter(MorphFX::ParameterId::LfoDepthMs, 0.0f);
    engine.setParameter(MorphFX::ParameterId::Lfo2DepthMs, 0.0f);
    engine.setParameter(MorphFX::ParameterId::Diffusion, 0.0f);
    engine.setParameter(MorphFX::ParameterId::LoopPitch, 0.0f);
    engine.setParameter(MorphFX::ParameterId::LoopColour, 0.0f);
    engine.setParameter(MorphFX::ParameterId::TapLevel, 0.0f);
    engine.setParameter(MorphFX::ParameterId::ReverbLevel, 0.0f);
    engine.setParameter(MorphFX::ParameterId::PitchLevel, 0.0f);
    engine.setParameter(MorphFX::ParameterId::EndTrim, 0.0f);
    engine.setParameter(MorphFX::ParameterId::Ducking, 0.0f);
    engine.setParameter(MorphFX::ParameterId::OutputTrim, 0.0f);
    engine.setParameter(MorphFX::ParameterId::WetTilt, 0.0f);
    engine.setParameter(MorphFX::ParameterId::MuteA, 0.0f);
    engine.setParameter(MorphFX::ParameterId::MuteB, 0.0f);
    engine.setParameter(MorphFX::ParameterId::EchoSwing, 0.0f);
    engine.setParameter(MorphFX::ParameterId::TapeStop, 0.0f);
    engine.setParameter(MorphFX::ParameterId::EchoGateOn, 0.0f);
    engine.setParameter(MorphFX::ParameterId::FreezeA, 0.0f);
    engine.setParameter(MorphFX::ParameterId::FreezeB, 0.0f);
}

MorphFX::GraphTopology pathATopology() {
    MorphFX::GraphTopology topology;
    topology.add(MorphFX::ModuleType::DelayA);
    return topology;
}

MorphFX::GraphTopology bothPathsTopology() {
    MorphFX::GraphTopology topology;
    topology.add(MorphFX::ModuleType::DelayA);
    topology.add(MorphFX::ModuleType::DelayB);
    return topology;
}

} // namespace

void test_reverse_reader_reverses_the_repeat_and_blends() {
    constexpr float kDelayMs = 50.0f;
    constexpr int kDelayFrames = 2205;  // 50 ms at 44.1 kHz
    const int frames = 2 * kDelayFrames;
    std::vector<float> input(static_cast<std::size_t>(frames), 0.0f);
    for (int i = 0; i < kDelayFrames; ++i) {
        input[static_cast<std::size_t>(i)] =
            0.0001f * static_cast<float>(i + 1);  // a rising ramp, not symmetric
    }

    const auto renderWith = [&input](float reverse) {
        MorphFX::CoreEngine engine;
        CHECK(engine.create(kRate, kBlock, 1, pathATopology()));
        engine.setParameter(MorphFX::ParameterId::DelayTimeAMs, kDelayMs);
        engine.setParameter(MorphFX::ParameterId::DelayTimeBMs, kDelayMs);
        engine.setParameter(MorphFX::ParameterId::MorphPosition, 0.0f);
        setNeutral(engine);
        engine.setParameter(MorphFX::ParameterId::ReverseA, reverse);
        engine.setParameter(MorphFX::ParameterId::ReverseB, reverse);
        return render(engine, input, 1);
    };

    const std::vector<float> forward = renderWith(0.0f);
    const std::vector<float> reverse = renderWith(1.0f);
    const std::vector<float> blend = renderWith(0.5f);

    const int margin = kDelayFrames / 10;  // past the raised-cosine block edges
    bool forwardRight = true;
    bool reverseRight = true;
    bool blendRight = true;
    bool blockZeroSilent = true;
    for (int i = 0; i < kDelayFrames; ++i) {
        blockZeroSilent = blockZeroSilent && std::fabs(forward[static_cast<std::size_t>(i)]) < 1.0e-6f;
    }
    for (int k = margin; k < kDelayFrames - margin; ++k) {
        const std::size_t at = static_cast<std::size_t>(kDelayFrames + k);
        const float xForward = input[static_cast<std::size_t>(k)];
        const float xReverse = input[static_cast<std::size_t>(kDelayFrames - 1 - k)];
        forwardRight = forwardRight && std::fabs(forward[at] - xForward) < 1.0e-6f;
        reverseRight = reverseRight && std::fabs(reverse[at] - xReverse) < 1.0e-6f;
        blendRight = blendRight &&
                     std::fabs(blend[at] - 0.5f * (xForward + xReverse)) < 1.0e-6f;
    }
    const float orderDifference =
        input[static_cast<std::size_t>(margin)] -
        input[static_cast<std::size_t>(kDelayFrames - 1 - margin)];
    CHECK(std::fabs(orderDifference) > 0.05f);
    CHECK(blockZeroSilent);
    CHECK(forwardRight);
    CHECK(reverseRight);
    CHECK(blendRight);
    std::printf("[PASS] reverse: repeat plays backward in order, blend 0.5 sits between "
                "forward and reverse (first-vs-last ramp difference %.4f)\n",
                static_cast<double>(orderDifference));
}

void test_reverse_paths_read_forward_and_backward_peaks() {
    constexpr float kDelayMs = 40.0f;
    constexpr int kDelayFrames = 1764;  // 40 ms at 44.1 kHz
    const int frames = 2 * kDelayFrames;
    std::vector<float> input(static_cast<std::size_t>(frames), 0.0f);
    for (int i = 0; i < kDelayFrames; ++i) {
        input[static_cast<std::size_t>(i)] =
            0.0001f * static_cast<float>(i + 1);
    }

    const auto renderAt = [&input](float position, float reverseA, float reverseB) {
        MorphFX::CoreEngine engine;
        CHECK(engine.create(kRate, kBlock, 1, bothPathsTopology()));
        engine.setParameter(MorphFX::ParameterId::DelayTimeAMs, kDelayMs);
        engine.setParameter(MorphFX::ParameterId::DelayTimeBMs, kDelayMs);
        engine.setParameter(MorphFX::ParameterId::MorphPosition, position);
        setNeutral(engine);
        engine.setParameter(MorphFX::ParameterId::ReverseA, reverseA);
        engine.setParameter(MorphFX::ParameterId::ReverseB, reverseB);
        return render(engine, input, 1);
    };

    const std::vector<float> forward = renderAt(0.0f, 0.0f, 1.0f);
    const std::vector<float> backward = renderAt(1.0f, 0.0f, 1.0f);
    const auto peakIndexInRepeat = [](const std::vector<float>& audio) {
        int best = kDelayFrames;
        float peak = 0.0f;
        for (int i = kDelayFrames; i < 2 * kDelayFrames; ++i) {
            const float magnitude = std::fabs(audio[static_cast<std::size_t>(i)]);
            if (magnitude > peak) {
                peak = magnitude;
                best = i;
            }
        }
        return std::pair<int, float>{best - kDelayFrames, peak};
    };
    const auto [forwardPeakAt, forwardPeak] = peakIndexInRepeat(forward);
    const auto [backwardPeakAt, backwardPeak] = peakIndexInRepeat(backward);
    const bool forwardRight = forwardPeak > 0.05f && forwardPeakAt > kDelayFrames / 2;
    const bool backwardRight = backwardPeak > 0.05f && backwardPeakAt < kDelayFrames / 2;
    CHECK(forwardRight);
    CHECK(backwardRight);
    std::printf("[PASS] reverse paths: forward peak at %d, backward peak at %d of %d "
                "(peaks %.3f / %.3f)\n",
                forwardPeakAt, backwardPeakAt, kDelayFrames,
                static_cast<double>(forwardPeak), static_cast<double>(backwardPeak));
}

void test_reverse_above_1000_ms_stays_forward() {
    constexpr float kDelayMs = 1200.0f;
    const int frames = kRate * 3 / 2;
    std::vector<float> input(static_cast<std::size_t>(frames), 0.0f);
    for (int i = 0; i < frames; ++i) {
        input[static_cast<std::size_t>(i)] =
            0.4f * static_cast<float>((i * 37) % 101) / 101.0f - 0.2f;
    }

    const auto renderWith = [&input](float reverse) {
        MorphFX::CoreEngine engine;
        CHECK(engine.create(kRate, kBlock, 1, pathATopology()));
        engine.setParameter(MorphFX::ParameterId::DelayTimeAMs, kDelayMs);
        engine.setParameter(MorphFX::ParameterId::DelayTimeBMs, kDelayMs);
        engine.setParameter(MorphFX::ParameterId::MorphPosition, 0.0f);
        setNeutral(engine);
        engine.setParameter(MorphFX::ParameterId::ReverseA, reverse);
        engine.setParameter(MorphFX::ParameterId::ReverseB, reverse);
        return render(engine, input, 1);
    };
    const std::vector<float> forward = renderWith(0.0f);
    const std::vector<float> reverse = renderWith(1.0f);
    float maxDifference = 0.0f;
    float peak = 0.0f;
    for (std::size_t i = 0; i < forward.size(); ++i) {
        maxDifference = std::max(maxDifference, std::fabs(forward[i] - reverse[i]));
        peak = std::max(peak, std::fabs(forward[i]));
    }
    CHECK(peak > 1.0e-3f);
    CHECK(maxDifference == 0.0f);
    std::printf("[PASS] reverse: at %.0f ms the reverse path matches forward "
                "(peak %.4f, max difference %.6f)\n",
                static_cast<double>(kDelayMs), static_cast<double>(peak),
                static_cast<double>(maxDifference));
}

void test_reverse_stress_stays_finite() {
    for (const float delayMs : {2000.0f, 1000.0f}) {
        MorphFX::CoreEngine engine;
        CHECK(engine.create(kRate, kBlock, 2));
        engine.setParameter(MorphFX::ParameterId::DelayTimeAMs, delayMs);
        engine.setParameter(MorphFX::ParameterId::DelayTimeBMs, delayMs);
        engine.setParameter(MorphFX::ParameterId::FeedbackA, 0.9f);
        engine.setParameter(MorphFX::ParameterId::FeedbackB, 0.9f);
        engine.setParameter(MorphFX::ParameterId::CrossFeedback, 0.9f);
        engine.setParameter(MorphFX::ParameterId::MorphPosition, 0.5f);
        setNeutral(engine);
        // Restore the full-feedback stress values cleared by setNeutral().
        engine.setParameter(MorphFX::ParameterId::FeedbackA, 0.9f);
        engine.setParameter(MorphFX::ParameterId::FeedbackB, 0.9f);
        engine.setParameter(MorphFX::ParameterId::CrossFeedback, 0.9f);
        engine.setParameter(MorphFX::ParameterId::ReverseA, 1.0f);
        engine.setParameter(MorphFX::ParameterId::ReverseB, 1.0f);

        const int frames = kRate * 3;
        std::vector<float> input(static_cast<std::size_t>(frames) * 2, 0.0f);
        for (std::size_t i = 0; i < input.size(); ++i) {
            input[i] = 0.5f * static_cast<float>((i * 37) % 101) / 101.0f - 0.25f;
        }
        const std::vector<float> output = render(engine, input, 2);
        bool finite = true;
        float peak = 0.0f;
        for (const float value : output) {
            finite = finite && std::isfinite(value) && std::fabs(value) <= 4.0001f;
            peak = std::max(peak, std::fabs(value));
        }
        CHECK(finite);
        CHECK(peak > 0.001f);
        std::printf("[PASS] reverse stress: %.0f ms, maximum feedback, reverse 1, both "
                    "ends finite (peak %.3f)\n",
                    static_cast<double>(delayMs), static_cast<double>(peak));
    }
}
