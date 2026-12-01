#include "AllocationProbe.h"
#include "CoreEngine.h"
#include "PitchShifter.h"
#include "TestSupport.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <vector>

// Phase 4, slice S6, first step: the two-head pitch shifter on its own, before the engine runs
// it. The cases below pin the record's claims one at a time - the reported latency is the
// delay the module really has and 0 while it is bypassed, a ratio of 1 is that delay exactly,
// the shift ratio is measured on a tone, the arrivals stay inside the span, the two channels
// agree to the last bit, a bypassed module renders nothing stale, and the memory it allocates
// is one line of the span it sweeps.

namespace {

constexpr int kSampleRate = 48000;
constexpr double kPiDouble = 3.141592653589793238462643383279502884;

/// What the module writes for a render: the shifted signal, and its own delayed dry.
struct Render
{
    std::vector<float> shifted;
    std::vector<float> dry;
};

Render render(MorphFX::PitchShifter& shifter, const std::vector<float>& input, int channels) {
    const int frames = static_cast<int>(input.size()) / channels;
    Render out;
    out.shifted.assign(input.size(), 0.0f);
    out.dry.assign(input.size(), 0.0f);
    for (int frame = 0; frame < frames; ++frame) {
        const std::size_t at = static_cast<std::size_t>(frame) * channels;
        shifter.processFrame(input.data() + at, out.shifted.data() + at, out.dry.data() + at);
    }
    return out;
}

std::vector<float> tone(int frames, double hz, double amplitude = 0.5) {
    std::vector<float> buffer(static_cast<std::size_t>(frames), 0.0f);
    for (int frame = 0; frame < frames; ++frame) {
        buffer[static_cast<std::size_t>(frame)] = static_cast<float>(
            amplitude * std::sin(2.0 * kPiDouble * hz * frame / kSampleRate));
    }
    return buffer;
}

int firstNonZeroIndex(const std::vector<float>& buffer, float threshold = 1.0e-7f) {
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        if (std::fabs(buffer[i]) > threshold) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

double energy(const std::vector<float>& buffer, int fromFrame, int toFrame, int channels = 1) {
    double sum = 0.0;
    for (int frame = fromFrame; frame < toFrame; ++frame) {
        const double value = buffer[static_cast<std::size_t>(frame) * channels];
        sum += value * value;
    }
    return sum;
}

/// Goertzel: the power at one frequency, one multiply-add a sample and no trig in the loop.
/// A search over a wide band is then cheap enough to be independent of what it expects.
double powerAt(const std::vector<float>& buffer, int fromFrame, int toFrame, int sampleRate,
               double hz) {
    const double omega = 2.0 * kPiDouble * hz / sampleRate;
    const double coefficient = 2.0 * std::cos(omega);
    double previous = 0.0;
    double beforeThat = 0.0;
    for (int frame = fromFrame; frame < toFrame; ++frame) {
        const double current =
            buffer[static_cast<std::size_t>(frame)] + coefficient * previous - beforeThat;
        beforeThat = previous;
        previous = current;
    }
    return previous * previous + beforeThat * beforeThat - coefficient * previous * beforeThat;
}

/// The strongest frequency in a window: coarse over the whole audio band, then refined. The
/// coarse pass never looks at the ratio it is measuring, so a shifter that removed the shift
/// would read 441 Hz rather than the expected octave.
double dominantFrequency(const std::vector<float>& buffer, int fromFrame, int toFrame,
                         int sampleRate, double lowHz, double highHz) {
    double bestHz = lowHz;
    double bestPower = -1.0;
    for (double hz = lowHz; hz <= highHz; hz += 1.0) {
        const double power = powerAt(buffer, fromFrame, toFrame, sampleRate, hz);
        if (power > bestPower) {
            bestPower = power;
            bestHz = hz;
        }
    }
    for (double hz = bestHz - 1.0; hz <= bestHz + 1.0; hz += 0.02) {
        const double power = powerAt(buffer, fromFrame, toFrame, sampleRate, hz);
        if (power > bestPower) {
            bestPower = power;
            bestHz = hz;
        }
    }
    return bestHz;
}

/// Render interleaved audio through an engine, in host-sized blocks.
std::vector<float> renderEngine(MorphFX::CoreEngine& engine, const std::vector<float>& input,
                                int channels) {
    constexpr int kBlockSize = 256;
    const int frames = static_cast<int>(input.size()) / channels;
    std::vector<float> output(input.size(), 0.0f);
    int offset = 0;
    while (offset < frames) {
        const int chunk = std::min(kBlockSize, frames - offset);
        const std::size_t at = static_cast<std::size_t>(offset) * channels;
        engine.process(input.data() + at, output.data() + at, chunk);
        offset += chunk;
    }
    return output;
}

/// The wet path only: one 1 ms head, no feedback and no modulation, the tap and the reverb
/// off. What leaves the engine is what the delay paths were fed, a millisecond later.
void configurePitchEngine(MorphFX::CoreEngine& engine, int channels,
                          int sampleRate = kSampleRate) {
    CHECK(engine.create(sampleRate, 256, channels));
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

} // namespace

void test_pitch_reports_the_engaged_latency() {
    // 50 ms, in frames, at the four rates the design record quotes. A bypassed module reports
    // nothing, because it buffers nothing.
    struct Case
    {
        int sampleRate;
        int expectedFrames;
    };
    const std::array<Case, 4> cases{{
        {44100, 2205},
        {48000, 2400},
        {96000, 4800},
        {192000, 9600},
    }};

    bool allMatch = true;
    for (const Case& one : cases) {
        MorphFX::PitchShifter shifter;
        shifter.initialize(one.sampleRate, 1);
        shifter.setSemitones(12.0f);
        shifter.setLevel(1.0f);
        const bool engaged = shifter.isEngaged();
        allMatch = allMatch && engaged && shifter.getLatencySamples() == one.expectedFrames;

        shifter.setLevel(0.0f);
        allMatch = allMatch && !shifter.isEngaged() && shifter.getLatencySamples() == 0;
    }
    CHECK(allMatch);

    // And the dry the module hands the mix really leaves at that many frames: an impulse at
    // 44.1 and 96 kHz, both exact integer delays, so the reading is the module's timing rather
    // than an interpolation's.
    const std::array<Case, 2> impulses{{{44100, 2205}, {96000, 4800}}};
    for (const Case& one : impulses) {
        MorphFX::PitchShifter shifter;
        shifter.initialize(one.sampleRate, 1);
        shifter.setSemitones(-12.0f);
        shifter.setLevel(1.0f);

        std::vector<float> input(static_cast<std::size_t>(one.expectedFrames) + 128, 0.0f);
        input[0] = 1.0f;
        const Render out = render(shifter, input, 1);

        CHECK(firstNonZeroIndex(out.dry) == one.expectedFrames);
        CHECK_NEAR(out.dry[static_cast<std::size_t>(one.expectedFrames)], 1.0, 1.0e-6);
    }

    std::cout << "[PASS] pitch: the engaged latency is 2205/2400/4800/9600 frames at "
              << "44.1/48/96/192 kHz, 0 bypassed, and the delayed dry arrives there\n";
}

void test_pitch_shift_ratio_is_measured() {
    // A 441 Hz tone through one interval up, one down and one odd one. The search is the whole
    // band, so these read the shifter rather than the number written in the test.
    constexpr double kInputHz = 441.0;
    constexpr int kFrames = 72000;  // 1.5 s
    constexpr int kFrom = 24000;    // 1 s of window, after the line has filled
    constexpr int kTo = 72000;

    struct Case
    {
        float semitones;
        double ratio;
    };
    const std::array<Case, 3> cases{{
        {12.0f, 2.0},
        {-12.0f, 0.5},
        {7.0f, 1.4983070768766815},
    }};

    bool allMatch = true;
    for (const Case& one : cases) {
        MorphFX::PitchShifter shifter;
        shifter.initialize(kSampleRate, 1);
        shifter.setSemitones(one.semitones);
        shifter.setLevel(1.0f);

        const std::vector<float> input = tone(kFrames, kInputHz);
        CHECK(energy(input, 0, kFrames) > 1.0);
        const Render out = render(shifter, input, 1);

        const double measuredHz =
            dominantFrequency(out.shifted, kFrom, kTo, kSampleRate, 80.0, 1400.0);
        const double measuredRatio = measuredHz / kInputHz;
        CHECK(std::fabs(measuredRatio - one.ratio) <= one.ratio * 0.005);

        allMatch = allMatch && std::fabs(measuredRatio - one.ratio) <= one.ratio * 0.005;
        std::cout << "       " << one.semitones << " semitones: " << measuredHz
                  << " Hz, ratio " << measuredRatio << " (expected " << one.ratio << ")\n";
    }
    CHECK(allMatch);

    std::cout << "[PASS] pitch: the ratio is measured on the tone at +12, -12 and +7\n";
}

void test_pitch_unity_is_the_reported_delay() {
    // At a ratio of 1 the sweep's span collapses, both heads read the centre, and the two
    // windows sum to 1: the module is a plain delay of the figure it reports. That is what
    // keeps a pitch control at 0 from turning into a comb of two copies 50 ms apart.
    MorphFX::PitchShifter shifter;
    shifter.initialize(kSampleRate, 1);
    shifter.setSemitones(0.0f);
    shifter.setLevel(1.0f);

    const int latency = shifter.getLatencySamples();
    CHECK(latency == 2400);

    std::vector<float> input(static_cast<std::size_t>(kSampleRate), 0.0f);
    std::uint32_t state = 987654321u;
    for (std::size_t i = 0; i < input.size(); ++i) {
        state = state * 1664525u + 1013904223u;
        // Zero mean and inside +/-0.5, so the comparison below is about the delay and not
        // about a DC offset the line would shift too.
        input[i] = static_cast<float>(state >> 8) / 16777216.0f - 0.5f;
    }

    const Render out = render(shifter, input, 1);
    CHECK(energy(input, 0, kSampleRate) > 1.0);

    double shiftedError = 0.0;
    double dryError = 0.0;
    for (int frame = latency; frame < kSampleRate; ++frame) {
        const double expected = input[static_cast<std::size_t>(frame - latency)];
        shiftedError = std::max(
            shiftedError,
            std::fabs(static_cast<double>(out.shifted[static_cast<std::size_t>(frame)]) -
                      expected));
        dryError = std::max(
            dryError,
            std::fabs(static_cast<double>(out.dry[static_cast<std::size_t>(frame)]) - expected));
    }

    // The delay is an exact number of frames, so the only difference left is the two gains'
    // rounding: a float's last bit, not an audible one.
    CHECK(shiftedError <= 1.0e-6);
    CHECK(dryError <= 1.0e-6);

    std::cout << "[PASS] pitch: at 0 semitones the module is the reported " << latency
              << "-frame delay (max difference " << shiftedError << " shifted, " << dryError
              << " dry)\n";
}

void test_pitch_peak_of_the_window_is_the_reported_delay() {
    // The window is 1 exactly where a head's delay is L, and 0 at both ends of its sweep, so at
    // the peak the module's output is the input from L ago and nothing else. That is the
    // reported figure measured on the signal: a head sitting anywhere else would read a
    // different sample. The sweep starts at its midpoint, so its peaks are whole periods.
    //
    // A tone's phase is not a probe for this. The output is a mix of two copies whose delays
    // move, so the phase of the mix is not the mean of the two delays; the check below reads
    // one instant, where exactly one copy has gain 1.
    constexpr int kPeriodFrames = 19200;  // 0.4 s, the sweep at a ratio of 1.25
    constexpr int kPeaks = 4;
    constexpr int kFrames = kPeriodFrames * (kPeaks + 1);
    constexpr double kToneHz = 97.0;
    const double semitones = 12.0 * std::log2(1.25);

    MorphFX::PitchShifter shifter;
    shifter.initialize(kSampleRate, 1);
    shifter.setSemitones(static_cast<float>(semitones));
    shifter.setLevel(1.0f);

    const std::vector<float> input = tone(kFrames, kToneHz, 1.0);
    const Render out = render(shifter, input, 1);
    const int latency = shifter.getLatencySamples();
    CHECK(latency == 2400);

    // Compared against the input itself, so the tolerance is the discriminator: five
    // milliseconds of delay error would show as 0.53 of full scale on a 97 Hz tone.
    double worst = 0.0;
    for (int peak = 1; peak <= kPeaks; ++peak) {
        const int frame = peak * kPeriodFrames;
        const double expected = input[static_cast<std::size_t>(frame - latency)];
        const double actual = out.shifted[static_cast<std::size_t>(frame)];
        worst = std::max(worst, std::fabs(actual - expected));
    }
    CHECK(worst <= 1.0e-3);

    std::cout << "[PASS] pitch: at the window's peak the module is the reported " << latency
              << "-frame delay (worst difference " << worst << " of full scale)\n";
}

void test_pitch_stereo_is_coherent() {
    // One head pair for both channels: the same read positions and the same gains, so the two
    // channels cannot drift apart. The peak is the guard that a silent pair is not mistaken
    // for a coherent one.
    constexpr int kFrames = 24000;
    const std::vector<float> mono = tone(kFrames, 220.0);
    std::vector<float> stereo(static_cast<std::size_t>(kFrames) * 2, 0.0f);
    for (int frame = 0; frame < kFrames; ++frame) {
        stereo[static_cast<std::size_t>(frame) * 2] = mono[static_cast<std::size_t>(frame)];
        stereo[static_cast<std::size_t>(frame) * 2 + 1] = mono[static_cast<std::size_t>(frame)];
    }

    MorphFX::PitchShifter shifter;
    shifter.initialize(kSampleRate, 2);
    shifter.setSemitones(12.0f);
    shifter.setLevel(1.0f);
    const Render out = render(shifter, stereo, 2);

    double separation = 0.0;
    double peak = 0.0;
    for (int frame = 0; frame < kFrames; ++frame) {
        const std::size_t at = static_cast<std::size_t>(frame) * 2;
        separation = std::max(
            separation,
            std::fabs(static_cast<double>(out.shifted[at]) - out.shifted[at + 1]));
        peak = std::max(peak, std::fabs(static_cast<double>(out.shifted[at])));
    }

    CHECK(peak > 0.05);
    CHECK(separation == 0.0);

    std::cout << "[PASS] pitch: the two channels agree to the bit (separation " << separation
              << ", peak " << peak << ")\n";
}

void test_pitch_impulse_stays_inside_the_span() {
    // The arrivals are the sweep's geometry: an impulse entering at any phase is read when a
    // head reaches it, and a head's delay never leaves `L - W .. L + W`. Anything outside that
    // window would be a delay schedule that is not the one the record describes.
    constexpr int kSpanMs = 100;  // 2W, at a shift of 12
    constexpr int kSpanFrames = kSampleRate * kSpanMs / 1000;
    constexpr int kFrames = 24000;  // 0.5 s

    bool allInside = true;
    for (const float semitones : {12.0f, -12.0f}) {
        int earliest = kFrames;
        int latest = -1;
        for (const int start : {0, 600, 1200, 1800, 2400, 3000, 3600, 4200}) {
            MorphFX::PitchShifter shifter;
            shifter.initialize(kSampleRate, 1);
            shifter.setSemitones(semitones);
            shifter.setLevel(1.0f);

            std::vector<float> input(static_cast<std::size_t>(kFrames), 0.0f);
            input[static_cast<std::size_t>(start)] = 1.0f;
            const Render out = render(shifter, input, 1);

            for (int frame = 0; frame < kFrames; ++frame) {
                const float value = out.shifted[static_cast<std::size_t>(frame)];
                const bool inside = frame >= start && frame <= start + kSpanFrames + 8;
                if (!inside) {
                    // One flag rather than a CHECK a sample: a broken schedule would
                    // otherwise print a line for every frame of the render.
                    allInside = allInside && std::fabs(value) <= 1.0e-7f;
                } else if (std::fabs(value) > 1.0e-6f) {
                    earliest = std::min(earliest, frame - start);
                    latest = std::max(latest, frame - start);
                }
            }
        }

        // The impulse is not simply unheard: the arrivals cover real ground inside the span.
        CHECK(latest > 0);
        CHECK(earliest >= 0);
        CHECK(latest <= kSpanFrames + 8);
        CHECK(static_cast<double>(latest - earliest) > 0.25 * kSpanFrames);

        std::cout << "       " << semitones << " semitones: arrivals from " << earliest
                  << " to " << latest << " frames of a " << kSpanFrames << "-frame span\n";
    }

    CHECK(allInside);

    std::cout << "[PASS] pitch: an impulse's arrivals stay inside the " << kSpanMs
              << " ms span and cover it\n";
}

void test_pitch_level_blends_and_bypasses() {
    MorphFX::PitchShifter shifter;
    shifter.initialize(kSampleRate, 1);
    shifter.setSemitones(7.0f);
    shifter.setLevel(1.0f);

    // Fill the line, so a bypass that kept writing or reading would have something to replay.
    render(shifter, tone(4800, 330.0), 1);
    CHECK(shifter.getLatencySamples() == 2400);

    shifter.setLevel(0.0f);
    CHECK(shifter.getLatencySamples() == 0);

    // While bypassed the dry is the input itself, bit for bit, and nothing is added.
    const std::vector<float> through = tone(4800, 330.0);
    const Render bypassed = render(shifter, through, 1);
    double shiftedPeak = 0.0;
    double dryDifference = 0.0;
    for (std::size_t i = 0; i < through.size(); ++i) {
        shiftedPeak = std::max(shiftedPeak, std::fabs(static_cast<double>(bypassed.shifted[i])));
        dryDifference = std::max(
            dryDifference,
            std::fabs(static_cast<double>(bypassed.dry[i]) - static_cast<double>(through[i])));
    }
    CHECK(shiftedPeak == 0.0);
    CHECK(dryDifference == 0.0);

    // Back up again on silence: the clearing on the way down is what makes this silent. A
    // module that had kept its line would replay the 330 Hz tone it was holding.
    shifter.setLevel(1.0f);
    CHECK(shifter.getLatencySamples() == 2400);
    const std::vector<float> silence(4800, 0.0f);
    const Render reengaged = render(shifter, silence, 1);
    double stalePeak = 0.0;
    for (float value : reengaged.shifted) {
        stalePeak = std::max(stalePeak, std::fabs(static_cast<double>(value)));
    }
    CHECK(stalePeak == 0.0);

    // And a level between the two is a blend, not a switch: the engine's crossfade against the
    // dry rests on the shifted path being scaled by exactly the level.
    const auto shiftedEnergyAt = [](float level) {
        MorphFX::PitchShifter one;
        one.initialize(kSampleRate, 1);
        one.setSemitones(7.0f);
        one.setLevel(level);
        return energy(render(one, tone(9600, 330.0), 1).shifted, 4800, 9600);
    };
    const double fullLevel = shiftedEnergyAt(1.0f);
    const double halfLevel = shiftedEnergyAt(0.5f);
    CHECK(fullLevel > 1.0e-4);
    // A gain applies to amplitude, so half the level is a quarter of the energy.
    CHECK_NEAR(halfLevel / fullLevel, 0.25, 0.005);

    std::cout << "[PASS] pitch: level 0 is the bypass (nothing added, dry untouched, latency "
              << "0), re-engaging replays nothing (peak " << stalePeak << "), and half the "
              << "level is " << halfLevel / fullLevel << " of the shifted energy\n";
}

void test_pitch_process_makes_no_allocations() {
    MorphFX::PitchShifter shifter;
    shifter.initialize(kSampleRate, 2);
    shifter.setSemitones(-5.0f);
    shifter.setLevel(0.8f);

    constexpr int kBlockSize = 256;
    std::vector<float> input(static_cast<std::size_t>(kBlockSize) * 2, 0.0f);
    std::vector<float> shifted(input.size(), 0.0f);
    std::vector<float> dry(input.size(), 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>((i * 37) % 101) / 101.0f - 0.5f;
    }

    test::beginAllocationProbe();
    for (int block = 0; block < 64; ++block) {
        for (int frame = 0; frame < kBlockSize; ++frame) {
            const std::size_t at = static_cast<std::size_t>(frame) * 2;
            shifter.processFrame(input.data() + at, shifted.data() + at, dry.data() + at);
        }
    }
    const std::size_t allocations = test::endAllocationProbe();

    CHECK(allocations == 0);
    CHECK(energy(shifted, 0, kBlockSize, 2) > 0.0);

    std::cout << "[PASS] pitch: processFrame() made " << allocations
              << " allocations over 64 blocks\n";
}

void test_pitch_memory_matches_the_measurement() {
    // One line of the span the heads sweep, `L + W` = 100 ms, plus the delay line's four guard
    // frames. The record's prediction was 153,600 bytes at 192 kHz stereo; the guards are what
    // the measurement adds.
    struct Case
    {
        int sampleRate;
        int channels;
        std::size_t expectedBytes;
    };
    const std::array<Case, 3> cases{{
        {48000, 2, 38432},
        {192000, 2, 153632},
        {192000, 1, 76816},
    }};

    bool allMatch = true;
    std::size_t at192 = 0;
    for (const Case& one : cases) {
        MorphFX::PitchShifter shifter;
        shifter.initialize(one.sampleRate, one.channels);
        const std::size_t bytes = shifter.getBufferBytes();
        if (one.sampleRate == 192000 && one.channels == 2) {
            at192 = bytes;
        }
        allMatch = allMatch && bytes == one.expectedBytes;
    }
    CHECK(allMatch);

    // The engine's 8 MiB ceiling with S5b's measured total already in it.
    constexpr std::size_t kEngineBeforePitch = 7185632;
    constexpr std::size_t kEngineCeiling = 8u * 1024u * 1024u;
    const std::size_t headroom = kEngineCeiling - kEngineBeforePitch - at192;
    CHECK(kEngineBeforePitch + at192 < kEngineCeiling);

    std::cout << "[PASS] pitch: one line measures " << at192
              << " bytes at 192 kHz stereo (predicted 153600, the guards account for the "
              << "rest); the engine leaves " << headroom << " of its " << kEngineCeiling
              << "-byte ceiling\n";
}

void test_pitch_stays_bounded() {
    // Full-scale noise at both ends of the shift range: two heads summing with gains that add
    // to 1 is a convex mix, so the output cannot run away, and nothing may go non-finite.
    constexpr int kFrames = 96000;  // 2 s
    for (const float semitones : {12.0f, -12.0f}) {
        MorphFX::PitchShifter shifter;
        shifter.initialize(kSampleRate, 2);
        shifter.setSemitones(semitones);
        shifter.setLevel(1.0f);

        std::vector<float> input(static_cast<std::size_t>(kFrames) * 2, 0.0f);
        std::uint32_t state = 24681357u;
        for (std::size_t i = 0; i < input.size(); ++i) {
            state = state * 1664525u + 1013904223u;
            input[i] = 2.0f * (static_cast<float>(state >> 8) / 16777216.0f - 0.5f);
        }

        const Render out = render(shifter, input, 2);
        double peak = 0.0;
        bool finite = true;
        for (float value : out.shifted) {
            finite = finite && std::isfinite(value);
            peak = std::max(peak, std::fabs(static_cast<double>(value)));
        }

        // Each head reads an interpolated sample of its own line, so a read cannot leave
        // +/-1, and two of them mixed with gains that sum to 1 cannot either: the bound is the
        // input's own, not a margin around it.
        CHECK(finite);
        CHECK(peak <= 1.0 + 1.0e-3);
        CHECK(energy(out.shifted, 2400, kFrames, 2) > 1.0);

        std::cout << "       " << semitones << " semitones: peak " << peak << "\n";
    }

    std::cout << "[PASS] pitch: the shifted output stays bounded and finite on noise\n";
}

/// A patch's pitch setting, through the two ids rather than around them: the path a host
/// parameter, a preset and the morph controller all reach the module by.
void setPitch(MorphFX::CoreEngine& engine, float semitones, float level) {
    engine.setParameter(MorphFX::ParameterId::PitchSemitones, semitones);
    engine.setParameter(MorphFX::ParameterId::PitchLevel, level);
}

void test_pitch_engine_untouched_patch_is_the_old_render() {
    // Level 0 is the module's bypass, so the shifter is never called and the engine renders
    // what it rendered before the module existed, whatever the semitones say. The engaged
    // render is the guard that the equality is not two dead paths.
    constexpr int kFrames = 24000;
    std::vector<float> input(static_cast<std::size_t>(kFrames) * 2, 0.0f);
    for (int frame = 0; frame < kFrames; ++frame) {
        const double time = static_cast<double>(frame) / kSampleRate;
        const float value = static_cast<float>(
            0.3 * (std::sin(2.0 * kPiDouble * 220.0 * time) +
                   std::sin(2.0 * kPiDouble * 1370.0 * time)) /
            2.0);
        input[static_cast<std::size_t>(frame) * 2] = value;
        input[static_cast<std::size_t>(frame) * 2 + 1] = 0.5f * value;
    }

    MorphFX::CoreEngine down;
    configurePitchEngine(down, 2);
    setPitch(down, -12.0f, 0.0f);
    const std::vector<float> bypassed = renderEngine(down, input, 2);

    MorphFX::CoreEngine up;
    configurePitchEngine(up, 2);
    setPitch(up, 12.0f, 0.0f);
    const std::vector<float> other = renderEngine(up, input, 2);

    double difference = 0.0;
    for (std::size_t i = 0; i < bypassed.size(); ++i) {
        difference = std::max(
            difference, std::fabs(static_cast<double>(bypassed[i]) - other[i]));
    }
    CHECK(difference == 0.0);
    CHECK(down.getParameter(MorphFX::ParameterId::PitchLevel) == 0.0f);
    CHECK(down.getLatencySamples() == 0);
    CHECK(down.getPitchBufferBytes() == 38432);  // prepared, and never read or written

    MorphFX::CoreEngine engaged;
    configurePitchEngine(engaged, 2);
    setPitch(engaged, 12.0f, 1.0f);
    const std::vector<float> shifted = renderEngine(engaged, input, 2);

    double engagedDifference = 0.0;
    for (std::size_t i = 0; i < bypassed.size(); ++i) {
        engagedDifference = std::max(
            engagedDifference, std::fabs(static_cast<double>(shifted[i]) - bypassed[i]));
    }
    CHECK(engagedDifference > 0.05);
    CHECK(engaged.getLatencySamples() == 2400);

    std::cout << "[PASS] pitch engine: an untouched patch renders identically (max difference "
              << difference << ") and reports 0 frames; engaged it differs by "
              << engagedDifference << " and reports 2400\n";
}

void test_pitch_engine_delays_the_dry_by_the_reported_latency() {
    // The dry the mix uses is the module's delayed dry, so an impulse at mix 0 arrives exactly
    // at the figure the engine reports - and the figure is 0 again once the level is down.
    struct Case
    {
        int sampleRate;
        int frames;
    };
    const std::array<Case, 3> cases{{{44100, 2205}, {48000, 2400}, {96000, 4800}}};

    bool allMatch = true;
    for (const Case& one : cases) {
        MorphFX::CoreEngine engine;
        configurePitchEngine(engine, 1, one.sampleRate);
        engine.setParameter(MorphFX::ParameterId::Mix, 0.0f);  // the dry path alone
        setPitch(engine, -7.0f, 1.0f);

        std::vector<float> input(static_cast<std::size_t>(one.frames) + 256, 0.0f);
        input[0] = 1.0f;
        const std::vector<float> output = renderEngine(engine, input, 1);

        CHECK(engine.getLatencySamples() == one.frames);
        allMatch = allMatch && firstNonZeroIndex(output) == one.frames;
        allMatch = allMatch &&
                   std::fabs(output[static_cast<std::size_t>(one.frames)] - 1.0f) <= 1.0e-6f;

        // Back down: the level ramps out over its 20 ms, so the module stays engaged while it
        // does, and the engine reports 0 once the ramp has arrived.
        setPitch(engine, -7.0f, 0.0f);
        const std::vector<float> silence(2048, 0.0f);
        renderEngine(engine, silence, 1);
        allMatch = allMatch && engine.getLatencySamples() == 0;
    }
    CHECK(allMatch);

    std::cout << "[PASS] pitch engine: the dry leaves at the reported 2205/2400/4800 frames, "
              << "and the engine reports 0 again once the level is down\n";
}

void test_pitch_engine_feeds_the_shifter_to_the_delay_paths() {
    // Mix 1, a 1 ms head and no feedback: the output is what the delay paths were fed. At +12
    // that tone is an octave up, which nothing but the shifter could have put there; at level
    // 0 the same patch reads the input's own frequency.
    constexpr int kFrames = 72000;
    const std::vector<float> input = tone(kFrames, 441.0);

    const auto measure = [&input](float level) {
        MorphFX::CoreEngine engine;
        configurePitchEngine(engine, 1);
        setPitch(engine, 12.0f, level);
        const std::vector<float> output = renderEngine(engine, input, 1);
        return dominantFrequency(output, 24000, kFrames, kSampleRate, 80.0, 1400.0);
    };

    const double shifted = measure(1.0f);
    const double bypassed = measure(0.0f);

    CHECK(std::fabs(shifted - 882.0) <= 4.4);  // half a percent
    CHECK(std::fabs(bypassed - 441.0) <= 2.2);

    std::cout << "[PASS] pitch engine: the delay paths hear the shifter (" << shifted
              << " Hz at +12 against " << bypassed << " Hz bypassed)\n";
}

void test_pitch_engine_blends_the_dry_into_the_wet_input() {
    // The delay paths are fed `(1 - level) * delayed dry + shifted`. At a shift of 0 the module
    // returns that same delayed dry, so the two weights have to add to 1 and every level must
    // produce the same wet path. A weight of `level` on the dry, or an unscaled dry added to
    // the shifted signal, would show here as a difference of half.
    constexpr int kFrames = 24000;
    const std::vector<float> input = tone(kFrames, 441.0);

    const auto renderAt = [&input](float level) {
        MorphFX::CoreEngine engine;
        configurePitchEngine(engine, 1);
        setPitch(engine, 0.0f, level);
        return renderEngine(engine, input, 1);
    };

    const std::vector<float> full = renderAt(1.0f);
    const std::vector<float> half = renderAt(0.5f);

    double peak = 0.0;
    double difference = 0.0;
    for (std::size_t i = 0; i < full.size(); ++i) {
        peak = std::max(peak, std::fabs(static_cast<double>(full[i])));
        difference =
            std::max(difference, std::fabs(static_cast<double>(full[i]) - half[i]));
    }
    CHECK(peak > 0.05);
    CHECK(difference <= 1.0e-6);

    std::cout << "[PASS] pitch engine: half the level is the same wet path at a shift of 0 "
              << "(max difference " << difference << ", peak " << peak << ")\n";
}

void test_pitch_engine_process_makes_no_allocations_with_pitch() {
    MorphFX::CoreEngine engine;
    configurePitchEngine(engine, 2);
    setPitch(engine, 12.0f, 1.0f);
    engine.setParameter(MorphFX::ParameterId::ReverbLevel, 0.3f);

    constexpr int kBlockSize = 256;
    std::vector<float> input(static_cast<std::size_t>(kBlockSize) * 2, 0.0f);
    std::vector<float> output(input.size(), 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>((i * 31) % 89) / 89.0f - 0.5f;
    }

    test::beginAllocationProbe();
    for (int block = 0; block < 64; ++block) {
        engine.process(input.data(), output.data(), kBlockSize);
    }
    const std::size_t allocations = test::endAllocationProbe();

    CHECK(allocations == 0);
    CHECK(energy(output, 0, kBlockSize, 2) > 0.0);

    std::cout << "[PASS] pitch engine: process() made " << allocations
              << " allocations over 64 blocks with the shifter engaged\n";
}

void test_pitch_engine_pitch_survives_prepare_and_reset() {
    MorphFX::CoreEngine engine;
    configurePitchEngine(engine, 1);
    setPitch(engine, 7.0f, 0.5f);

    // A new rate re-allocates the line and keeps the settings, so the figure the engine reports
    // follows the rate rather than the setting.
    engine.prepare(96000, 512, 1);
    CHECK_NEAR(engine.getParameter(MorphFX::ParameterId::PitchLevel), 0.5f, 1.0e-6);
    CHECK_NEAR(engine.getParameter(MorphFX::ParameterId::PitchSemitones), 7.0f, 1.0e-6);
    CHECK(engine.getLatencySamples() == 4800);

    // Reset clears the line: a tone into the engaged module, then silence, leaves silence.
    renderEngine(engine, tone(24000, 330.0), 1);
    engine.reset();
    CHECK(engine.getLatencySamples() == 4800);

    const std::vector<float> silence(24000, 0.0f);
    const std::vector<float> output = renderEngine(engine, silence, 1);
    double peak = 0.0;
    for (float value : output) {
        peak = std::max(peak, std::fabs(static_cast<double>(value)));
    }
    CHECK(peak == 0.0);

    std::cout << "[PASS] pitch engine: the settings survive prepare (0.5 level, 7 semitones, "
              << "4800 frames at 96 kHz) and reset clears the line (peak " << peak << ")\n";
}
