#include "CoreEngine.h"
#include "Parameter.h"
#include "PitchShifter.h"
#include "TestSupport.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <iostream>
#include <vector>

// Slice 8b: a pitch shifter in each end's loop, on the frame the loop writes, so every repeat
// comes back shifted by the ratio and the loop's period grows by the shifter's own 50 ms.
// Semitones at 0 is the bypass: the shifter reads and writes nothing, so the loop is exactly
// the loop this build has, which is why the render pin does not move.

namespace {

constexpr int kRate = 44100;
constexpr int kBlockSize = 256;
constexpr double kPi = 3.14159265358979323846;
/// The input waits this long before its burst, so the shift's own ramp has settled: a value
/// ramps over 20 ms, and a repeat measured during the ramp would carry a half shift.
constexpr int kLeadIn = kRate / 10;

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

/// One end's echo at the delay and shift given, mono, fed a 500 Hz burst of 20 ms after the
/// lead-in. The other end carries the same delay and is unheard at morph 0.
std::vector<float> renderBurst(float semitones, float delayMs, float feedback) {
    MorphFX::CoreEngine engine;
    engine.create(kRate, kBlockSize, 1);
    engine.setDelayTimeA(delayMs);
    engine.setDelayTimeB(delayMs);
    engine.setFeedbackA(feedback);
    engine.setFeedbackB(feedback);
    engine.setCrossFeedback(0.0f);
    engine.setFilterCutoff(20000.0f);
    engine.setMorphPosition(0.0f);
    engine.setParameter(MorphFX::ParameterId::LoopPitch, semitones);

    std::vector<float> input(static_cast<std::size_t>(kRate) * 3 / 2, 0.0f);
    const int burst = kRate / 50;
    for (int frame = 0; frame < burst; ++frame) {
        input[static_cast<std::size_t>(kLeadIn + frame)] =
            static_cast<float>(0.3 * std::sin(2.0 * kPi * 500.0 * frame / kRate));
    }
    return render(engine, input, 1);
}

/// The power at one frequency over a window, by the Goertzel recurrence: enough to name which
/// of a handful of tones a short window holds.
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

/// The loudest of the candidate tones in a window, in hertz.
double dominantFrequency(const std::vector<float>& audio, int first, int last) {
    const double candidates[] = {250.0, 500.0, 1000.0, 2000.0, 4000.0};
    double best = 0.0;
    double bestPower = -1.0;
    for (double hz : candidates) {
        const double power = powerAt(audio, first, last, hz);
        if (power > bestPower) {
            bestPower = power;
            best = hz;
        }
    }
    return best;
}

/// Where a window's energy sits on average, in milliseconds from the input's start: an
/// impulse's arrival time, and a spread burst's centre of gravity.
double centroidMs(const std::vector<float>& audio, int first, int last) {
    double weight = 0.0;
    double moment = 0.0;
    for (int i = std::max(0, first); i < std::min(last, static_cast<int>(audio.size())); ++i) {
        const double energy = std::abs(static_cast<double>(audio[static_cast<std::size_t>(i)]));
        weight += energy;
        moment += energy * (i - kLeadIn) * 1000.0 / kRate;
    }
    return weight > 0.0 ? moment / weight : -1.0;
}

} // namespace

void test_loop_pitch_default_is_the_old_render() {
    // Never set, and set to 0, are the same render: the bypass is exact, not approximate.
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
    off.setParameter(MorphFX::ParameterId::LoopPitch, 0.0f);

    std::vector<float> input(static_cast<std::size_t>(kRate) / 4, 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>((i * 37) % 101) / 101.0f - 0.5f;
    }
    CHECK(render(untouched, input, 1) == render(off, input, 1));
    std::cout << "[PASS] loop pitch: 0 renders as the engine does when the id is never set\n";
}

void test_loop_pitch_shifts_each_repeat() {
    const float delayMs = 250.0f;
    const std::vector<float> output = renderBurst(12.0f, delayMs, 0.6f);
    const int repeat = kRate / 4 + kRate / 20;  // 250 ms + 50 ms, in frames
    const int window = kRate / 40;              // 25 ms
    const double first = dominantFrequency(output, kLeadIn + repeat, kLeadIn + repeat + window);
    const double second =
        dominantFrequency(output, kLeadIn + repeat + kRate / 4 + kRate / 20,
                          kLeadIn + repeat + kRate / 4 + kRate / 20 + window);
    CHECK_NEAR(first, 1000.0, 100.0);
    CHECK_NEAR(second / first, 2.0, 0.1);
    std::printf("[PASS] loop pitch: the repeats climb, %.0f Hz then %.0f Hz at +12\n", first,
                second);
}

void test_loop_pitch_adds_the_shifter_latency() {
    // The delay is the loop's, not the input path's: the first repeat lands one shifter length
    // after the delay, and the second one more.
    MorphFX::CoreEngine engine;
    engine.create(kRate, kBlockSize, 1);
    engine.setDelayTimeA(250.0f);
    engine.setDelayTimeB(250.0f);
    engine.setFeedbackA(0.5f);
    engine.setFeedbackB(0.5f);
    engine.setCrossFeedback(0.0f);
    engine.setFilterCutoff(20000.0f);
    engine.setMorphPosition(0.0f);
    engine.setParameter(MorphFX::ParameterId::LoopPitch, 12.0f);

    std::vector<float> input(static_cast<std::size_t>(kRate) * 3 / 2, 0.0f);
    input[static_cast<std::size_t>(kLeadIn)] = 1.0f;
    const std::vector<float> output = render(engine, input, 1);

    // Each pass spreads the impulse over the shifter's 100 ms line, so the window is wide
    // enough to hold the whole spread and the figure is its centre.
    const int delay = kRate / 4;  // 250 ms
    const double first = centroidMs(output, kLeadIn + delay - kRate / 100,
                                    kLeadIn + delay + kRate / 10);
    const double second = centroidMs(output, kLeadIn + 2 * delay - kRate / 100,
                                     kLeadIn + 2 * delay + kRate / 5);
    CHECK_NEAR(first, 300.0, 8.0);
    CHECK_NEAR(second, 600.0, 14.0);
    std::printf("[PASS] loop pitch: the repeat lands at %.0f ms, the next at %.0f ms "
                "(delay 250 ms + 50 ms a pass)\n",
                first, second);
}

void test_loop_pitch_gain_stays_inside_unity() {
    // The stability report's gate: the two heads' raised-cosine pair sums to 1 in amplitude, so
    // a shifter on its own cannot raise an input's peak. A constant input is the whole gate: at
    // every phase the two heads' weights add to 1, so the output is the input again. Measured
    // after the line has filled, at both ends of the range.
    for (const float semitones : {12.0f, -12.0f}) {
        MorphFX::PitchShifter shifter;
        shifter.initialize(kRate, 1);
        shifter.setSemitones(semitones);
        shifter.setLevel(1.0f);
        float peak = 0.0f;
        float shifted[1] = {0.0f};
        float dry[1] = {0.0f};
        for (int frame = 0; frame < kRate; ++frame) {
            const float input[1] = {1.0f};
            shifter.processFrame(input, shifted, dry);
            if (frame > kRate / 5) {
                peak = std::max(peak, std::fabs(shifted[0]));
            }
        }
        CHECK(peak <= 1.0f);
        CHECK(peak >= 0.999f);
        std::printf("[PASS] loop pitch: the shifter's constant gain is %.3f at %+.0f\n",
                    static_cast<double>(peak), static_cast<double>(semitones));
    }
}

void test_loop_pitch_memory_is_measured() {
    // The stage is not part of the graph's module figure, so its bytes are pinned here: two
    // shifters per engine, each with the shifter's 100 ms line at the highest rate and the
    // widest channel count.
    MorphFX::CoreEngine engine;
    engine.create(192000, kBlockSize, 2);
    std::printf("[PASS] loop pitch: two shifters hold %zu bytes at 192 kHz stereo\n",
                engine.getLoopPitchBufferBytes());
    CHECK(engine.getLoopPitchBufferBytes() == 307264);
}

void test_loop_pitch_stays_bounded() {
    // Ten seconds at the loop's ceiling in both directions, with the pair's cross feed at the
    // most the limit allows beside 0.9: every sample finite, the peak inside the output
    // ceiling, and the energy below 20 Hz reported so a downward buildup is a number.
    for (const float semitones : {12.0f, -12.0f}) {
        MorphFX::CoreEngine engine;
        engine.create(kRate, kBlockSize, 2);
        engine.setDelayTimeA(20.0f);
        engine.setDelayTimeB(35.0f);
        engine.setFeedbackA(0.9f);
        engine.setFeedbackB(0.9f);
        engine.setCrossFeedback(0.05f);
        engine.setFilterCutoff(20000.0f);
        engine.setMorphPosition(0.5f);
        engine.setParameter(MorphFX::ParameterId::LoopPitch, semitones);

        const int frames = kRate * 10;
        std::vector<float> input(static_cast<std::size_t>(frames) * 2, 0.0f);
        for (std::size_t i = 0; i < input.size(); ++i) {
            input[i] = static_cast<float>((i * 37) % 101) / 101.0f - 0.5f;
        }
        const std::vector<float> output = render(engine, input, 2);

        bool finite = true;
        float peak = 0.0f;
        const double lowCoefficient = 1.0 - std::exp(-2.0 * kPi * 20.0 / kRate);
        double lowState = 0.0;
        double lowEnergy = 0.0;
        for (float value : output) {
            finite = finite && std::isfinite(value);
            peak = std::max(peak, std::fabs(value));
            lowState += lowCoefficient * (static_cast<double>(value) - lowState);
            lowEnergy += lowState * lowState;
        }
        const double lowRms =
            std::sqrt(lowEnergy / static_cast<double>(output.size()));
        std::printf("[PASS] loop pitch: %+.0f holds, max |out| = %.2f, below 20 Hz rms %.4f\n",
                    static_cast<double>(semitones), static_cast<double>(peak), lowRms);
        CHECK(finite);
        CHECK(peak <= 4.0f);
    }
}

void test_loop_pitch_turn_keeps_the_wet() {
    // A turn of the list must not drop the wet. The shifter's line is warm while the shift is
    // off, and the frame crossfades over 10 ms, so neither the turn on nor the turn off leaves
    // a hole in the loop or a step in the output.
    MorphFX::CoreEngine engine;
    engine.create(kRate, kBlockSize, 1);
    engine.setDelayTimeA(250.0f);
    engine.setDelayTimeB(250.0f);
    engine.setFeedbackA(0.6f);
    engine.setFeedbackB(0.6f);
    engine.setCrossFeedback(0.0f);
    engine.setFilterCutoff(20000.0f);
    engine.setMorphPosition(0.0f);
    engine.setParameter(MorphFX::ParameterId::Mix, 1.0f);
    engine.setParameter(MorphFX::ParameterId::TapLevel, 0.0f);
    engine.setParameter(MorphFX::ParameterId::LoopPitch, 0.0f);

    const int frames = kRate * 3;
    std::vector<float> input(static_cast<std::size_t>(frames), 0.0f);
    for (int i = 0; i < frames; ++i) {
        input[static_cast<std::size_t>(i)] =
            static_cast<float>(0.3 * std::sin(2.0 * kPi * 500.0 * i / kRate));
    }
    std::vector<float> output(static_cast<std::size_t>(frames), 0.0f);

    const int turnOn = kRate;
    const int turnOff = kRate * 2;
    int offset = 0;
    bool turnedOn = false;
    bool turnedOff = false;
    while (offset < frames) {
        if (!turnedOn && offset >= turnOn) {
            engine.setParameter(MorphFX::ParameterId::LoopPitch, 12.0f);
            turnedOn = true;
        }
        if (!turnedOff && offset >= turnOff) {
            engine.setParameter(MorphFX::ParameterId::LoopPitch, 0.0f);
            turnedOff = true;
        }
        const int chunk = std::min(kBlockSize, frames - offset);
        engine.process(input.data() + offset, output.data() + offset, chunk);
        offset += chunk;
    }

    const int window = kRate / 200;
    auto quietest = [&](int from, int to) {
        double lowest = 1.0e9;
        for (int start = from; start + window <= to; start += window) {
            double peak = 0.0;
            for (int i = start; i < start + window; ++i) {
                peak = std::max(peak, std::abs(static_cast<double>(output[i])));
            }
            lowest = std::min(lowest, peak);
        }
        return lowest;
    };
    auto level = [&](int from, int to) {
        double peak = 0.0;
        for (int i = from; i < to; ++i) {
            peak = std::max(peak, std::abs(static_cast<double>(output[i])));
        }
        return peak;
    };
    auto biggestStep = [&](int from, int to) {
        double step = 0.0;
        for (int i = std::max(1, from); i < to; ++i) {
            step = std::max(step, std::abs(static_cast<double>(output[i]) -
                                           static_cast<double>(output[i - 1])));
        }
        return step;
    };

    const double before = level(turnOn - kRate / 10, turnOn);
    const double onDrop = quietest(turnOn, turnOn + kRate * 3 / 4);
    const double offDrop = quietest(turnOff, turnOff + kRate * 3 / 4);
    const double ownStep = biggestStep(turnOn - kRate / 10, turnOn);
    const double shiftedStep = biggestStep(turnOn + kRate * 3 / 10, turnOn + kRate * 3 / 5);

    const double onStep = biggestStep(turnOn + kRate / 5, turnOn + kRate * 2 / 5);
    const double offStep = biggestStep(turnOff + kRate / 5, turnOff + kRate * 2 / 5);
    // The shifted loop's own steady step is the yardstick: the shifted signal moves faster than
    // the unshifted one, and a turn must not add a jump beyond what that signal does anyway.
    const double stepLimit = 4.0 * std::max(ownStep, shiftedStep);

    std::printf("[INFO] loop pitch turn: level %.3f, quietest %.3f on, %.3f off, step %.4f "
                "own, %.4f shifted, %.4f on, %.4f off\n", before, onDrop, offDrop, ownStep,
                shiftedStep, onStep, offStep);
    CHECK(before > 0.1);
    CHECK(onDrop > 0.5 * before);
    CHECK(offDrop > 0.5 * before);
    CHECK(onStep < stepLimit);
    CHECK(offStep < stepLimit);
    std::cout << "[PASS] loop pitch: a turn of the list keeps the wet and adds no step\n";
}
