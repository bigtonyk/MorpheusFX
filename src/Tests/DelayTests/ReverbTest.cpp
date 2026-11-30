#include "AllocationProbe.h"
#include "CoreEngine.h"
#include "GraphTopology.h"
#include "Parameter.h"
#include "TestSupport.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <vector>

// Phase 4, slice S5b: the four-line feedback delay network. The cases below pin the record's
// claims one at a time - a level of 0 is the bypass, a tail outlives its input, the level
// scales it, the decay sets its length, the damping takes its high end, the width decides
// whether the channels hear one room or two, the network sits after the shared filter, and
// the memory it really allocates is the four lines it reads rather than four copies of the
// longest one.

namespace {

constexpr int kSampleRate = 48000;
constexpr int kBlockSize = 256;
constexpr float kPi = 3.14159265358979323846f;

std::vector<float> render(MorphFX::CoreEngine& engine, const std::vector<float>& input,
                          int channels) {
    const int frames = static_cast<int>(input.size()) / channels;
    std::vector<float> output(input.size(), 0.0f);
    int offset = 0;
    while (offset < frames) {
        const int chunk = std::min(kBlockSize, frames - offset);
        const std::size_t sampleOffset = static_cast<std::size_t>(offset) * channels;
        engine.process(input.data() + sampleOffset, output.data() + sampleOffset, chunk);
        offset += chunk;
    }
    return output;
}

double energy(const std::vector<float>& buffer, int fromFrame, int toFrame, int channels) {
    double sum = 0.0;
    for (int frame = fromFrame; frame < toFrame; ++frame) {
        for (int ch = 0; ch < channels; ++ch) {
            const double value = buffer[static_cast<std::size_t>(frame) * channels + ch];
            sum += value * value;
        }
    }
    return sum;
}

/// Energy of the sample-to-sample difference: a crude high-pass, so a damped tail shows a
/// smaller share of it than an open one without an FFT.
double differenceEnergy(const std::vector<float>& buffer, int fromFrame, int toFrame,
                        int channels) {
    double sum = 0.0;
    for (int frame = fromFrame + 1; frame < toFrame; ++frame) {
        for (int ch = 0; ch < channels; ++ch) {
            const std::size_t at = static_cast<std::size_t>(frame) * channels + ch;
            const double delta = static_cast<double>(buffer[at]) -
                                 static_cast<double>(buffer[at - channels]);
            sum += delta * delta;
        }
    }
    return sum;
}

/// A short broadband burst followed by silence: a tail has to outlive its input, and a
/// broadband one lets a damping filter's effect be seen.
std::vector<float> burst(int frames, int channels = 1, double amplitude = 0.3) {
    std::vector<float> input(static_cast<std::size_t>(frames) * channels, 0.0f);
    const int burstFrames = static_cast<int>(0.1 * kSampleRate);  // 100 ms
    for (int frame = 0; frame < burstFrames; ++frame) {
        const double time = static_cast<double>(frame) / kSampleRate;
        const double value = amplitude * (std::sin(2.0 * kPi * 220.0 * time) +
                                          std::sin(2.0 * kPi * 3100.0 * time) +
                                          std::sin(2.0 * kPi * 9000.0 * time)) /
                             3.0;
        for (int ch = 0; ch < channels; ++ch) {
            input[static_cast<std::size_t>(frame) * channels + ch] =
                static_cast<float>(value);
        }
    }
    return input;
}

/// The wet path only, no feedback, no modulation, and the reverb off unless a case asks for
/// it: then the network is the only thing that can leave a tail.
void configure(MorphFX::CoreEngine& engine, int channels = 1) {
    CHECK(engine.create(kSampleRate, kBlockSize, channels));
    engine.setParameter(MorphFX::ParameterId::DelayTimeAMs, 1.0f);
    engine.setParameter(MorphFX::ParameterId::DelayTimeBMs, 1.0f);
    engine.setParameter(MorphFX::ParameterId::FeedbackA, 0.0f);
    engine.setParameter(MorphFX::ParameterId::FeedbackB, 0.0f);
    engine.setParameter(MorphFX::ParameterId::CrossFeedback, 0.0f);
    engine.setParameter(MorphFX::ParameterId::LfoDepthMs, 0.0f);
    engine.setParameter(MorphFX::ParameterId::Lfo2DepthMs, 0.0f);
    engine.setParameter(MorphFX::ParameterId::FilterCutoffHz, 20000.0f);
    engine.setParameter(MorphFX::ParameterId::FilterResonance, 0.7071f);
    engine.setParameter(MorphFX::ParameterId::Mix, 1.0f);
    engine.setParameter(MorphFX::ParameterId::ModFxLevel, 1.0f);
    engine.setParameter(MorphFX::ParameterId::EchoFxLevel, 1.0f);
    engine.setParameter(MorphFX::ParameterId::TapLevel, 0.0f);
    engine.setParameter(MorphFX::ParameterId::Envelope, 0.0f);
    engine.setParameter(MorphFX::ParameterId::ReverbLevel, 0.0f);
}

void setReverb(MorphFX::CoreEngine& engine, float decay, float damping, float width,
               float level) {
    engine.setParameter(MorphFX::ParameterId::ReverbDecayS, decay);
    engine.setParameter(MorphFX::ParameterId::ReverbDampingHz, damping);
    engine.setParameter(MorphFX::ParameterId::ReverbWidth, width);
    engine.setParameter(MorphFX::ParameterId::ReverbLevel, level);
}

} // namespace

void test_reverb_is_silent_until_its_level() {
    // Level 0 must make every other reverb control inert: a network that were still running
    // would let a 20 s decay and a 200 Hz damping change the render.
    MorphFX::CoreEngine neutral;
    configure(neutral);
    setReverb(neutral, 2.0f, 20000.0f, 1.0f, 0.0f);
    const std::vector<float> neutralOutput = render(neutral, burst(24000), 1);

    MorphFX::CoreEngine extreme;
    configure(extreme);
    setReverb(extreme, 20.0f, 200.0f, 0.0f, 0.0f);
    const std::vector<float> extremeOutput = render(extreme, burst(24000), 1);

    double difference = 0.0;
    for (std::size_t i = 0; i < neutralOutput.size(); ++i) {
        difference = std::max(difference, std::abs(static_cast<double>(neutralOutput[i]) -
                                                   static_cast<double>(extremeOutput[i])));
    }
    CHECK(difference == 0.0);

    // A level above 0 has to change the render, or the equality above is two dead networks.
    MorphFX::CoreEngine wet;
    configure(wet);
    setReverb(wet, 2.0f, 20000.0f, 1.0f, 1.0f);
    const std::vector<float> wetOutput = render(wet, burst(24000), 1);
    const double tail = energy(wetOutput, 12000, 24000, 1);
    CHECK(tail > 1.0e-4);

    const MorphFX::ParameterInfo* const level =
        MorphFX::getParameterInfo(MorphFX::ParameterId::ReverbLevel);
    CHECK(level != nullptr && level->defaultValue == level->minValue);

    std::cout << "[PASS] reverb: level 0 is the bypass (max difference " << difference
              << "), a level above it is audible (tail energy " << tail << ")\n";
}

void test_reverb_tail_outlives_the_input() {
    constexpr int kFrames = 57600;  // 1.2 s
    MorphFX::CoreEngine wet;
    configure(wet);
    setReverb(wet, 2.0f, 20000.0f, 1.0f, 1.0f);
    const double wetTail = energy(render(wet, burst(kFrames), 1), 28800, kFrames, 1);

    MorphFX::CoreEngine dry;
    configure(dry);
    setReverb(dry, 2.0f, 20000.0f, 1.0f, 0.0f);
    const double dryTail = energy(render(dry, burst(kFrames), 1), 28800, kFrames, 1);

    // 0.6 s after a 0.1 s burst, the delay path has been silent for 0.6 s; only a network can
    // still be sounding.
    CHECK(wetTail > 1.0e-5);
    CHECK(wetTail > 100.0 * dryTail);

    std::cout << "[PASS] reverb: the tail outlives its input (" << wetTail << " vs "
              << dryTail << ")\n";
}

void test_reverb_level_scales_the_tail() {
    constexpr int kFrames = 48000;
    const auto tailAt = [](float level) {
        MorphFX::CoreEngine engine;
        configure(engine);
        setReverb(engine, 2.0f, 20000.0f, 1.0f, level);
        return energy(render(engine, burst(kFrames), 1), 14400, kFrames, 1);
    };

    const double full = tailAt(1.0f);
    const double quarter = tailAt(0.25f);
    CHECK(full > 1.0e-6);
    // A gain applies to amplitude, so a quarter of the level is a sixteenth of the energy.
    CHECK_NEAR(quarter / full, 0.0625, 0.0625 * 0.05);

    std::cout << "[PASS] reverb: the level scales the tail (" << quarter / full
              << " of full at a quarter level, expected 0.0625)\n";
}

void test_reverb_decay_changes_the_tail() {
    constexpr int kFrames = 57600;
    const auto lateTail = [](float decay) {
        MorphFX::CoreEngine engine;
        configure(engine);
        setReverb(engine, decay, 20000.0f, 1.0f, 1.0f);
        return energy(render(engine, burst(kFrames), 1), 38400, 48000, 1);
    };

    const double shortDecay = lateTail(0.5f);
    const double longDecay = lateTail(8.0f);

    // 0.8-1.0 s after the burst: a 0.5 s decay is 60 dB down and a 8 s one is a few dB down.
    CHECK(longDecay > 5.0 * shortDecay);

    std::cout << "[PASS] reverb: decay sets the tail's length (" << longDecay << " at 8 s vs "
              << shortDecay << " at 0.5 s)\n";
}

void test_reverb_damping_darkens_the_tail() {
    constexpr int kFrames = 48000;
    struct Bands
    {
        double total;
        double high;
    };
    const auto bands = [](float damping) {
        MorphFX::CoreEngine engine;
        configure(engine);
        setReverb(engine, 4.0f, damping, 1.0f, 1.0f);
        const std::vector<float> output = render(engine, burst(kFrames), 1);
        const double total = energy(output, 9600, 24000, 1);
        const double high = differenceEnergy(output, 9600, 24000, 1);
        return Bands{total, high};
    };

    const Bands open = bands(20000.0f);
    const Bands damped = bands(600.0f);

    CHECK(open.total > 1.0e-6);
    CHECK(damped.total > 1.0e-8);
    // The high end of the damped tail, relative to its own energy, is a small fraction of the
    // open tail's: damping that acted on the whole tail rather than its top would fail here.
    const double openRatio = open.high / open.total;
    const double dampedRatio = damped.high / damped.total;
    CHECK(dampedRatio < 0.5 * openRatio);

    std::cout << "[PASS] reverb: damping takes the tail's high end (high share " << dampedRatio
              << " damped vs " << openRatio << " open)\n";
}

void test_reverb_width_spreads_the_channels() {
    // Two different bursts, one per channel, so both networks carry energy and a width of 1
    // has something to separate: one channel alone would make the wide case read as "the
    // right channel is silent" rather than as decorrelation.
    constexpr int kFrames = 48000;
    std::vector<float> input(static_cast<std::size_t>(kFrames) * 2, 0.0f);
    for (int frame = 0; frame < 4800; ++frame) {
        const double time = static_cast<double>(frame) / kSampleRate;
        const std::size_t at = static_cast<std::size_t>(frame) * 2;
        input[at] = static_cast<float>(0.3 * std::sin(2.0 * kPi * 220.0 * time));
        input[at + 1] = static_cast<float>(
            0.25 * (std::sin(2.0 * kPi * 1470.0 * time) +
                    std::sin(2.0 * kPi * 5300.0 * time)) / 2.0);
    }

    const auto renderAt = [&input](float width, float level) {
        MorphFX::CoreEngine engine;
        configure(engine, 2);
        setReverb(engine, 3.0f, 20000.0f, width, level);
        return render(engine, input, 2);
    };

    // What the network added, not the whole output: the two channels' dry paths differ by
    // construction, and width acts on the reverb alone.
    const std::vector<float> dry = renderAt(0.0f, 0.0f);
    const auto added = [&dry](const std::vector<float>& wet, std::size_t at) {
        return static_cast<double>(wet[at]) - static_cast<double>(dry[at]);
    };

    const std::vector<float> mono = renderAt(0.0f, 1.0f);
    const std::vector<float> wide = renderAt(1.0f, 1.0f);

    double monoSeparation = 0.0;
    double monoPeak = 0.0;
    double wideSeparation = 0.0;
    double wideTotal = 0.0;
    for (int frame = 480; frame < kFrames; ++frame) {
        const std::size_t at = static_cast<std::size_t>(frame) * 2;
        monoPeak = std::max(monoPeak, std::abs(added(mono, at)));
        monoSeparation = std::max(monoSeparation,
                                  std::abs(added(mono, at) - added(mono, at + 1)));
        const double left = added(wide, at);
        const double right = added(wide, at + 1);
        wideSeparation += (left - right) * (left - right);
        wideTotal += left * left + right * right;
    }

    // Width 0 is the mono sum of the network's two outputs, so both channels' reverb is the
    // same number. The two additions still round differently against two different dry
    // samples, which is the few-ULP figure asserted here, not a difference in the signal.
    CHECK(monoPeak > 1.0e-3);
    CHECK(monoSeparation <= 1.0e-6 * monoPeak);
    CHECK(wideTotal > 1.0e-6);
    CHECK(wideSeparation > 0.1 * wideTotal);

    std::cout << "[PASS] reverb: width 0 is mono (separation " << monoSeparation
              << "), width 1 spreads (" << wideSeparation / wideTotal << " of the energy)\n";
}

void test_reverb_follows_the_filter() {
    constexpr int kFrames = 36000;
    // A burst entirely above the filter's corner: with 220 Hz in it, a 300 Hz filter would
    // pass the fundamental and the test would measure that instead of the filter's action.
    std::vector<float> input(kFrames, 0.0f);
    for (int frame = 0; frame < 4800; ++frame) {
        const double time = static_cast<double>(frame) / kSampleRate;
        input[static_cast<std::size_t>(frame)] = static_cast<float>(
            0.3 * (std::sin(2.0 * kPi * 1000.0 * time) +
                   std::sin(2.0 * kPi * 3100.0 * time) +
                   std::sin(2.0 * kPi * 9000.0 * time)) /
            3.0);
    }
    const auto tailAfter = [&input](float cutoff) {
        MorphFX::CoreEngine engine;
        configure(engine);
        engine.setParameter(MorphFX::ParameterId::FilterCutoffHz, cutoff);
        setReverb(engine, 3.0f, 20000.0f, 1.0f, 1.0f);
        return energy(render(engine, input, 1), 14400, 24000, 1);
    };

    const double open = tailAfter(20000.0f);
    const double filtered = tailAfter(300.0f);

    CHECK(open > 1.0e-6);
    CHECK(filtered < 0.1 * open);

    std::cout << "[PASS] reverb: the network hears the filtered signal (" << filtered
              << " behind a 300 Hz filter vs " << open << ")\n";
}

void test_reverb_reset_clears_the_tail() {
    MorphFX::CoreEngine engine;
    configure(engine);
    setReverb(engine, 8.0f, 20000.0f, 1.0f, 1.0f);
    render(engine, burst(24000), 1);

    engine.reset();
    const std::vector<float> silence(24000, 0.0f);
    const std::vector<float> output = render(engine, silence, 1);

    double peak = 0.0;
    for (float value : output) {
        peak = std::max(peak, std::abs(static_cast<double>(value)));
    }
    CHECK(peak == 0.0);

    std::cout << "[PASS] reverb: reset clears the tail (peak " << peak << ")\n";
}

void test_reverb_process_makes_no_allocations() {
    MorphFX::CoreEngine engine;
    configure(engine, 2);
    setReverb(engine, 6.0f, 4000.0f, 0.6f, 1.0f);

    std::vector<float> input(static_cast<std::size_t>(kBlockSize) * 2, 0.0f);
    std::vector<float> output(input.size(), 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>((i * 29) % 97) / 97.0f - 0.5f;
    }

    test::beginAllocationProbe();
    for (int block = 0; block < 64; ++block) {
        engine.process(input.data(), output.data(), kBlockSize);
    }
    const std::size_t allocations = test::endAllocationProbe();

    CHECK(allocations == 0);
    std::cout << "[PASS] reverb: process() made " << allocations
              << " allocations over 64 blocks with the network running\n";
}

void test_reverb_memory_matches_the_measurement() {
    // Four lines at 37, 41, 47 and 53 ms, each allocated with the delay line's four guard
    // frames. The record predicted 325,632 bytes at 192 kHz stereo by charging four lines of
    // the longest length; the measurement is what the four lines actually take.
    struct Case
    {
        int sampleRate;
        int channels;
        std::size_t expectedBytes;
    };
    const std::array<Case, 4> cases{{
        {48000, 2, 68480},
        {96000, 2, 136832},
        {192000, 2, 273536},
        {192000, 1, 136768},
    }};

    bool allMatch = true;
    std::size_t at192 = 0;
    for (const Case& one : cases) {
        MorphFX::CoreEngine engine;
        CHECK(engine.create(one.sampleRate, kBlockSize, one.channels));
        const std::size_t bytes = engine.getReverbBufferBytes();
        if (one.sampleRate == 192000 && one.channels == 2) {
            at192 = bytes;
        }
        allMatch = allMatch && bytes == one.expectedBytes;
    }
    CHECK(allMatch);

    // The engine's 8 MiB ceiling with the two 2 s lines and the tap already in it.
    constexpr std::size_t kEngineBeforeReverb = 6912096;
    constexpr std::size_t kEngineCeiling = 8u * 1024u * 1024u;
    const std::size_t headroom = kEngineCeiling - kEngineBeforeReverb - at192;
    CHECK(kEngineBeforeReverb + at192 < kEngineCeiling);

    std::cout << "[PASS] reverb: four lines measure " << at192
              << " bytes at 192 kHz stereo (predicted 325632, "
              << (static_cast<long long>(325632) - static_cast<long long>(at192))
              << " under); the engine leaves " << headroom << " of its " << kEngineCeiling
              << "-byte ceiling\n";
}

void test_reverb_may_stand_alone() {
    MorphFX::GraphTopology reverbOnly;
    CHECK(reverbOnly.add(MorphFX::ModuleType::Reverb));
    CHECK(MorphFX::validateTopology(reverbOnly) == MorphFX::GraphError::None);

    MorphFX::GraphTopology reverbAndCross;
    CHECK(reverbAndCross.add(MorphFX::ModuleType::Reverb));
    CHECK(reverbAndCross.add(MorphFX::ModuleType::CrossFeedback));
    CHECK(MorphFX::validateTopology(reverbAndCross) ==
          MorphFX::GraphError::CrossFeedbackNeedsBothDelays);

    std::cout << "[PASS] reverb: the module adds no rule, so it may stand alone\n";
}

void test_reverb_stays_bounded() {
    // The longest decay, fed a loud burst and then silence: the loop's gain is below one, so
    // the tail has to fall rather than sustain, and the output has to stay finite.
    MorphFX::CoreEngine engine;
    configure(engine, 2);
    setReverb(engine, 20.0f, 20000.0f, 1.0f, 1.0f);

    constexpr int kFrames = 168000;  // 3.5 s
    std::vector<float> input(static_cast<std::size_t>(kFrames) * 2, 0.0f);
    std::uint32_t state = 12345u;
    const int burstFrames = kSampleRate / 2;  // 0.5 s
    for (int frame = 0; frame < burstFrames; ++frame) {
        for (int ch = 0; ch < 2; ++ch) {
            state = state * 1664525u + 1013904223u;
            input[static_cast<std::size_t>(frame) * 2 + ch] =
                0.5f * (static_cast<float>(state >> 8) / 8388608.0f - 1.0f);
        }
    }
    const std::vector<float> output = render(engine, input, 2);

    double peak = 0.0;
    bool finite = true;
    for (float value : output) {
        finite = finite && std::isfinite(value);
        peak = std::max(peak, std::abs(static_cast<double>(value)));
    }

    // Two windows after the burst: 0.6-1.1 s and 3.0-3.5 s.
    const double early = energy(output, 28800, 52800, 2);
    const double late = energy(output, 144000, 168000, 2);
    CHECK(finite);
    CHECK(peak <= 4.0 + 1.0e-4);
    CHECK(early > 1.0e-6);
    CHECK(late < 0.5 * early);

    std::cout << "[PASS] reverb: the longest decay falls rather than sustains (" << late
              << " late vs " << early << " early, peak " << peak << ")\n";
}
