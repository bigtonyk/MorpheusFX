#include "CoreEngine.h"
#include "Parameter.h"
#include "TestSupport.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <iostream>
#include <vector>

// Slice 11b: the loop colour stage, inside each end's loop. Drive softly saturates the frame
// the loop writes after the loop pitch shifter; wobble joins the read time with two fixed
// oscillators. Colour 0 is the exact bypass, so the render pin does not move.

namespace {

constexpr int kRate = 44100;
constexpr int kBlockSize = 256;
constexpr double kPi = 3.14159265358979323846;

std::vector<float> render(MorphFX::CoreEngine& engine, const std::vector<float>& input,
                          int channels) {
    std::vector<float> output(input.size(), 0.0f);
    int offset = 0;
    const int frames = static_cast<int>(input.size()) / channels;
    while (offset < frames) {
        const int chunk = std::min(kBlockSize, frames - offset);
        engine.process(input.data() + static_cast<std::size_t>(offset) * channels,
                       output.data() + static_cast<std::size_t>(offset) * channels, chunk);
        offset += chunk;
    }
    return output;
}

/// A mono engine at one end's path A: colour 0 is Clean, 1 is Old. Both loops are set to the
/// same delay except where a test names one; the other path is unheard at morph 0.
void configure(MorphFX::CoreEngine& engine, float delayMs, float feedback, float loopColour) {
    engine.create(kRate, kBlockSize, 1);
    engine.setDelayTimeA(delayMs);
    engine.setDelayTimeB(delayMs + 400.0f);
    engine.setFeedbackA(feedback);
    engine.setFeedbackB(0.0f);
    engine.setCrossFeedback(0.0f);
    engine.setFilterCutoff(20000.0f);
    engine.setMorphPosition(0.0f);
    engine.setParameter(MorphFX::ParameterId::Mix, 1.0f);
    engine.setParameter(MorphFX::ParameterId::ModFxLevel, 1.0f);
    engine.setParameter(MorphFX::ParameterId::EchoFxLevel, 1.0f);
    engine.setParameter(MorphFX::ParameterId::LfoDepthMs, 0.0f);
    engine.setParameter(MorphFX::ParameterId::Lfo2DepthMs, 0.0f);
    engine.setParameter(MorphFX::ParameterId::TapLevel, 0.0f);
    engine.setParameter(MorphFX::ParameterId::ReverbLevel, 0.0f);
    engine.setParameter(MorphFX::ParameterId::PitchLevel, 0.0f);
    engine.setParameter(MorphFX::ParameterId::LoopPitch, 0.0f);
    engine.setParameter(MorphFX::ParameterId::LoopColour, loopColour);
}

double powerAt(const std::vector<float>& audio, int first, int last, double hz) {
    const double coeff = 2.0 * std::cos(2.0 * kPi * hz / kRate);
    double s1 = 0.0;
    double s2 = 0.0;
    for (int i = std::max(0, first); i < std::min(last, static_cast<int>(audio.size())); ++i) {
        const double sample = static_cast<double>(audio[static_cast<std::size_t>(i)]);
        const double s0 = sample + coeff * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return s1 * s1 + s2 * s2 - coeff * s1 * s2;
}

/// The energy-weighted centre of a repeat around an expected frame, in frames from the
/// impulse. Returns -1 when the window holds nothing measurable.
double repeatCentroid(const std::vector<float>& audio, int expected, int halfWindow) {
    const int first = std::max(0, expected - halfWindow);
    const int last = std::min(static_cast<int>(audio.size()), expected + halfWindow);
    double weight = 0.0;
    double moment = 0.0;
    for (int i = first; i < last; ++i) {
        const double energy = std::abs(static_cast<double>(audio[static_cast<std::size_t>(i)]));
        weight += energy;
        moment += energy * static_cast<double>(i);
    }
    return weight > 0.0 ? moment / weight : -1.0;
}

} // namespace

void test_loop_colour_default_is_the_old_render() {
    // Never set, and set to 0, are the same render: Clean is an exact bypass, not approximate.
    MorphFX::CoreEngine untouched;
    untouched.create(kRate, kBlockSize, 1);
    untouched.setDelayTimeA(20.0f);
    untouched.setFeedbackA(0.8f);
    untouched.setFilterCutoff(20000.0f);
    MorphFX::CoreEngine off;
    off.create(kRate, kBlockSize, 1);
    off.setDelayTimeA(20.0f);
    off.setFeedbackA(0.8f);
    off.setFilterCutoff(20000.0f);
    off.setParameter(MorphFX::ParameterId::LoopColour, 0.0f);

    std::vector<float> input(static_cast<std::size_t>(kRate) / 4, 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>((i * 37) % 101) / 101.0f - 0.5f;
    }
    CHECK(render(untouched, input, 1) == render(off, input, 1));
    std::cout << "[PASS] loop colour: 0 renders as the engine does when the id is never set\n";
}

void test_loop_colour_drive_adds_harmonics_and_keeps_gain() {
    // A 500 Hz tone in the loop: at Old the drive raises the third harmonic over Clean. A
    // small-signal tone passes at unity gain, so the saturator does not lift the loop.
    const auto steadyThird = [](float colour, float amplitude, float feedback) {
        MorphFX::CoreEngine engine;
        configure(engine, 100.0f, feedback, colour);
        const int frames = kRate * 3 / 2;
        std::vector<float> input(static_cast<std::size_t>(frames), 0.0f);
        for (int i = 0; i < frames; ++i) {
            input[static_cast<std::size_t>(i)] =
                amplitude * static_cast<float>(std::sin(2.0 * kPi * 500.0 * i / kRate));
        }
        const std::vector<float> output = render(engine, input, 1);
        const double fundamental = powerAt(output, kRate, frames, 500.0);
        const double third = powerAt(output, kRate, frames, 1500.0);
        return fundamental > 0.0 ? third / fundamental : 0.0;
    };
    const double cleanThird = steadyThird(0.0f, 0.3f, 0.6f);
    const double oldThird = steadyThird(1.0f, 0.3f, 0.6f);
    CHECK(oldThird > 10.0 * cleanThird);
    CHECK(oldThird > 1.0e-3);

    const auto smallSignalPeak = [](float colour) {
        MorphFX::CoreEngine engine;
        configure(engine, 100.0f, 0.0f, colour);
        const int frames = kRate;
        std::vector<float> input(static_cast<std::size_t>(frames), 0.0f);
        for (int i = 0; i < frames; ++i) {
            input[static_cast<std::size_t>(i)] =
                0.01f * static_cast<float>(std::sin(2.0 * kPi * 500.0 * i / kRate));
        }
        const std::vector<float> output = render(engine, input, 1);
        double peak = 0.0;
        for (int i = kRate / 2; i < frames; ++i) {
            peak = std::max(peak, std::abs(static_cast<double>(output[static_cast<std::size_t>(i)])));
        }
        return peak;
    };
    const double cleanPeak = smallSignalPeak(0.0f);
    const double oldPeak = smallSignalPeak(1.0f);
    const double gain = cleanPeak > 0.0 ? oldPeak / cleanPeak : 0.0;
    CHECK_NEAR(gain, 1.0, 0.002);
    std::printf("[PASS] loop colour drive: third harmonic %.6f at Old vs %.9f at Clean, "
                "small-signal gain %.5f\n",
                oldThird, cleanThird, gain);
}

void test_loop_colour_wobble_moves_the_repeat() {
    // An impulse in a long loop: at Clean every repeat lands on its delay; at Old the wobble
    // drifts the arrival slowly around the same average and never at Clean.
    const float delayMs = 200.0f;
    const int delayFrames = static_cast<int>(delayMs * kRate / 1000.0f);
    const int seconds = 8;
    const int frames = kRate * seconds;
    const int halfWindow = kRate / 100;  // +/- 10 ms

    const auto offsets = [&](float colour) {
        MorphFX::CoreEngine engine;
        configure(engine, delayMs, 0.9f, colour);
        std::vector<float> input(static_cast<std::size_t>(frames), 0.0f);
        input[0] = 0.05f;
        const std::vector<float> output = render(engine, input, 1);
        std::vector<double> result;
        for (int n = 1; n * delayFrames + halfWindow < frames; ++n) {
            const int expected = n * delayFrames;
            const double centroid = repeatCentroid(output, expected, halfWindow);
            if (centroid < 0.0) {
                continue;
            }
            result.push_back((centroid - static_cast<double>(expected)) * 1000.0 / kRate);
        }
        return result;
    };
    const auto clean = offsets(0.0f);
    const auto old = offsets(1.0f);
    const auto spread = [](const std::vector<double>& values) {
        const auto bounds = std::minmax_element(values.begin(), values.end());
        return *bounds.second - *bounds.first;
    };
    const double cleanSpread = spread(clean);
    const double oldSpread = spread(old);
    // The average interval stays at the delay: the wobble oscillators are zero-mean, so the
    // repeat speed drifts around the delay rather than shifting it.
    const double oldMeanInterval =
        old.size() > 1 ? (old.back() - old.front()) / static_cast<double>(old.size() - 1)
                       : 1.0e9;
    // A first repeat cannot move more than the wobble's +/- 1 ms.
    const double firstRepeatMs = old.empty() ? 1.0e9 : std::abs(old.front());
    CHECK(!clean.empty());
    CHECK(!old.empty());
    CHECK(cleanSpread < 0.05);
    CHECK(oldSpread > 1.0);
    CHECK(std::abs(oldMeanInterval) < 0.1);
    CHECK(firstRepeatMs < 1.1);
    std::printf("[PASS] loop colour wobble: Clean spread %.4f ms, Old spread %.3f ms, "
                "mean interval shift %.4f ms, first repeat %.3f ms over %zu repeats\n",
                cleanSpread, oldSpread, oldMeanInterval, firstRepeatMs, old.size());
}

void test_loop_colour_full_stage_stays_bounded() {
    // Full stage and maximum feedback, both loops, the sample rates and delay ends the plan
    // names: every sample finite and inside the engine's output ceiling.
    for (const int rate : {44100, 48000, 96000}) {
        for (const float delayMs : {0.0f, 2000.0f}) {
            MorphFX::CoreEngine engine;
            engine.create(rate, kBlockSize, 2);
            engine.setDelayTimeA(delayMs);
            engine.setDelayTimeB(delayMs);
            engine.setFeedbackA(0.9f);
            engine.setFeedbackB(0.9f);
            engine.setCrossFeedback(0.05f);
            engine.setFilterCutoff(20000.0f);
            engine.setMorphPosition(0.5f);
            engine.setParameter(MorphFX::ParameterId::Mix, 1.0f);
            engine.setParameter(MorphFX::ParameterId::ModFxLevel, 1.0f);
            engine.setParameter(MorphFX::ParameterId::EchoFxLevel, 1.0f);
            engine.setParameter(MorphFX::ParameterId::LfoDepthMs, 0.0f);
            engine.setParameter(MorphFX::ParameterId::Lfo2DepthMs, 0.0f);
            engine.setParameter(MorphFX::ParameterId::TapLevel, 0.0f);
            engine.setParameter(MorphFX::ParameterId::ReverbLevel, 0.0f);
            engine.setParameter(MorphFX::ParameterId::PitchLevel, 0.0f);
            engine.setParameter(MorphFX::ParameterId::LoopPitch, 0.0f);
            engine.setParameter(MorphFX::ParameterId::LoopColour, 1.0f);

            const int frames = rate * (delayMs > 0.0f ? 3 : 1);
            std::vector<float> input(static_cast<std::size_t>(frames) * 2, 0.0f);
            for (std::size_t i = 0; i < input.size(); ++i) {
                input[i] = 0.5f * static_cast<float>((i * 37) % 101) / 101.0f - 0.25f;
            }
            const std::vector<float> output = render(engine, input, 2);
            bool finite = true;
            float peak = 0.0f;
            for (float value : output) {
                finite = finite && std::isfinite(value);
                peak = std::max(peak, std::fabs(value));
            }
            CHECK(finite);
            CHECK(peak <= 4.0f);
            CHECK(peak > 1.0e-4f);
            std::printf("[PASS] loop colour: %d Hz, %.0f ms holds, max |out| = %.3f\n", rate,
                        static_cast<double>(delayMs), static_cast<double>(peak));
        }
    }
}
