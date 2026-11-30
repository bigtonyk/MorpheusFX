#include "CoreEngine.h"
#include "Parameter.h"
#include "TestSupport.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <vector>

// Phase 4, slice S5a: the shared filter's type - 0 low-pass, 1 high-pass, 2 band-pass. The
// default is low-pass because that is what every render before the id used, so the first case
// is the claim that matters. The other three pin what a name does not: that a high-pass
// really rejects what the low-pass kept, that a band-pass rejects both sides of its centre,
// and that changing type clears the filter's state instead of carrying one type's history
// into another.

namespace {

constexpr int kSampleRate = 48000;
constexpr int kBlockSize = 256;
constexpr float kPi = 3.14159265358979323846f;
constexpr float kCutoffHz = 1000.0f;
constexpr int kSettleFrames = 2400;  // 50 ms: past the 1 ms line and the filter's transient

std::vector<float> tone(float hz, int frames) {
    std::vector<float> buffer(static_cast<std::size_t>(frames), 0.0f);
    const double step = 2.0 * static_cast<double>(kPi) * hz / kSampleRate;
    for (int i = 0; i < frames; ++i) {
        buffer[static_cast<std::size_t>(i)] =
            0.25f * static_cast<float>(std::sin(step * static_cast<double>(i)));
    }
    return buffer;
}

std::vector<float> render(MorphFX::CoreEngine& engine, const std::vector<float>& input) {
    std::vector<float> output(input.size(), 0.0f);
    int offset = 0;
    const int frames = static_cast<int>(input.size());
    while (offset < frames) {
        const int chunk = std::min(kBlockSize, frames - offset);
        engine.process(input.data() + offset, output.data() + offset, chunk);
        offset += chunk;
    }
    return output;
}

double rms(const std::vector<float>& buffer) {
    double sum = 0.0;
    for (std::size_t i = static_cast<std::size_t>(kSettleFrames); i < buffer.size(); ++i) {
        sum += static_cast<double>(buffer[i]) * static_cast<double>(buffer[i]);
    }
    const std::size_t count = buffer.size() - static_cast<std::size_t>(kSettleFrames);
    return std::sqrt(sum / static_cast<double>(count));
}

/// The wet path only: A's line at 1 ms, no feedback, no tap, no modulation, fully wet. The
/// filter is then the only thing between the tone and the output.
void configure(MorphFX::CoreEngine& engine) {
    engine.setParameter(MorphFX::ParameterId::DelayTimeAMs, 1.0f);
    engine.setParameter(MorphFX::ParameterId::DelayTimeBMs, 1.0f);
    engine.setParameter(MorphFX::ParameterId::FeedbackA, 0.0f);
    engine.setParameter(MorphFX::ParameterId::FeedbackB, 0.0f);
    engine.setParameter(MorphFX::ParameterId::CrossFeedback, 0.0f);
    engine.setParameter(MorphFX::ParameterId::LfoDepthMs, 0.0f);
    engine.setParameter(MorphFX::ParameterId::Lfo2DepthMs, 0.0f);
    engine.setParameter(MorphFX::ParameterId::FilterCutoffHz, kCutoffHz);
    engine.setParameter(MorphFX::ParameterId::FilterResonance, 1.0f);
    engine.setParameter(MorphFX::ParameterId::Mix, 1.0f);
    engine.setParameter(MorphFX::ParameterId::ModFxLevel, 1.0f);
    engine.setParameter(MorphFX::ParameterId::EchoFxLevel, 0.0f);
    engine.setParameter(MorphFX::ParameterId::TapLevel, 0.0f);
    engine.setParameter(MorphFX::ParameterId::TapFeedback, 0.0f);
    engine.setParameter(MorphFX::ParameterId::Envelope, 0.0f);
}

double bandLevel(float hz, float type) {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    configure(engine);
    engine.setParameter(MorphFX::ParameterId::FilterType, type);
    return rms(render(engine, tone(hz, 8192)));
}

} // namespace

void test_filter_type_default_is_low_pass() {
    MorphFX::CoreEngine untouched;
    CHECK(untouched.create(kSampleRate, kBlockSize, 1));
    configure(untouched);
    const std::vector<float> reference = render(untouched, tone(200.0f, 4096));

    MorphFX::CoreEngine explicitLowPass;
    CHECK(explicitLowPass.create(kSampleRate, kBlockSize, 1));
    configure(explicitLowPass);
    explicitLowPass.setParameter(MorphFX::ParameterId::FilterType, 0.0f);
    const std::vector<float> fromZero = render(explicitLowPass, tone(200.0f, 4096));

    double difference = 0.0;
    for (std::size_t i = 0; i < reference.size(); ++i) {
        difference = std::max(difference,
                              std::abs(static_cast<double>(reference[i]) -
                                       static_cast<double>(fromZero[i])));
    }
    CHECK(difference == 0.0);

    std::cout << "[PASS] filter type: the default renders exactly as type 0 (max difference 0)\n";
}

void test_filter_type_high_pass_rejects_low_tones() {
    const double lowPass200 = bandLevel(200.0f, 0.0f);
    const double highPass200 = bandLevel(200.0f, 1.0f);
    const double lowPass8000 = bandLevel(8000.0f, 0.0f);
    const double highPass8000 = bandLevel(8000.0f, 1.0f);

    // A high-pass at 1 kHz: 200 Hz is two octaves down, so it is rejected hard; 8 kHz is three
    // octaves up and passes roughly untouched.
    CHECK(highPass200 < 0.2 * lowPass200);
    CHECK(highPass8000 > 2.0 * lowPass8000);

    std::cout << "[PASS] filter type: high-pass rejects 200 Hz (" << highPass200 << " vs "
              << lowPass200 << ") and keeps 8 kHz (" << highPass8000 << " vs " << lowPass8000
              << ")\n";
}

void test_filter_type_band_pass_rejects_both_sides() {
    const double atCentre = bandLevel(kCutoffHz, 2.0f);
    const double below = bandLevel(200.0f, 2.0f);
    const double above = bandLevel(8000.0f, 2.0f);

    CHECK(atCentre > 2.0 * below);
    CHECK(atCentre > 2.0 * above);

    std::cout << "[PASS] filter type: band-pass keeps its centre (" << atCentre
              << ") above 200 Hz (" << below << ") and 8 kHz (" << above << ")\n";
}

void test_filter_type_change_clears_the_state() {
    // A type's state belongs to that type. Two engines fed the same delta after 100 ms of
    // silence must agree exactly if the switch cleared the state; a carried-over state would
    // show as a decaying residue from the tone the first engine heard before the switch.
    MorphFX::CoreEngine switched;
    CHECK(switched.create(kSampleRate, kBlockSize, 1));
    configure(switched);
    render(switched, tone(200.0f, 4800));
    switched.setParameter(MorphFX::ParameterId::FilterType, 1.0f);
    // Flush the 1 ms line so only the filter's state can differ.
    render(switched, std::vector<float>(4800, 0.0f));

    MorphFX::CoreEngine fresh;
    CHECK(fresh.create(kSampleRate, kBlockSize, 1));
    configure(fresh);
    fresh.setParameter(MorphFX::ParameterId::FilterType, 1.0f);
    render(fresh, std::vector<float>(4800, 0.0f));

    std::vector<float> impulse(256, 0.0f);
    impulse[0] = 1.0f;
    const std::vector<float> fromSwitched = render(switched, impulse);
    const std::vector<float> fromFresh = render(fresh, impulse);

    double difference = 0.0;
    for (std::size_t i = 0; i < fromSwitched.size(); ++i) {
        difference = std::max(difference,
                              std::abs(static_cast<double>(fromSwitched[i]) -
                                       static_cast<double>(fromFresh[i])));
    }
    // The two agree to the last denormal: the switched engine's line has carried audio, and a
    // delay read delivers it as a subnormal rather than as a clean zero. An identity rather
    // than a tolerance would be asserting float's smallest representable value is 0.
    CHECK(difference < 1.0e-40);

    // A value outside the three names is the high-pass's neighbour, not a fourth type: the
    // parameter's own range clamps it, so it renders as band-pass here.
    const double beyond = bandLevel(8000.0f, 9.0f);
    const double bandPass = bandLevel(8000.0f, 2.0f);
    CHECK(std::abs(beyond - bandPass) < 1.0e-9);

    std::cout << "[PASS] filter type: a change clears the filter's state, a value past the range "
                 "clamps (max difference "
              << difference << ")\n";
}
