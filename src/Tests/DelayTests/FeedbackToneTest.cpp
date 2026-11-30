#include "CoreEngine.h"
#include "Parameter.h"
#include "TestSupport.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <string>
#include <vector>

// Phase 4, slice S1: one-pole damping at each delay line's feedback output. The control is
// open by default and bypassed at the top of its range, so the first test is the claim that
// matters - a patch that never touches it renders as it did before the control existed - and
// the second measures the damped tail against the open one band by band. The last two pin
// what the ratios cannot: that the top of the range really is a bypass and that each path's
// control acts on its own loop.

namespace {

constexpr int kSampleRate = 44100;
constexpr int kBlockSize = 256;
constexpr int kDelayFrames = kSampleRate / 10;  // 100 ms, the tests' usual echo
constexpr float kPi = 3.14159265358979323846f;

std::vector<float> render(MorphFX::CoreEngine& engine, const std::vector<float>& input,
                          int channels) {
    std::vector<float> output(input.size(), 0.0f);
    int offset = 0;
    const int frames = static_cast<int>(input.size()) / channels;
    while (offset < frames) {
        const int chunk = std::min(kBlockSize, frames - offset);
        // Interleaved: the pointer moves by frames * channels, not by frames.
        const std::size_t at = static_cast<std::size_t>(offset) * channels;
        engine.process(input.data() + at, output.data() + at, chunk);
        offset += chunk;
    }
    return output;
}

double energy(const std::vector<float>& buffer, int from, int to) {
    double sum = 0.0;
    const int begin = std::max(0, from);
    const int end = std::min(to, static_cast<int>(buffer.size()));
    for (int i = begin; i < end; ++i) {
        sum += static_cast<double>(buffer[i]) * static_cast<double>(buffer[i]);
    }
    return sum;
}

/// Split a rendered buffer below and above `cutoffHz` with the same one-pole the engine's
/// damping uses. This is measurement code, not part of the signal path.
void splitBands(const std::vector<float>& buffer, float cutoffHz, std::vector<float>& low,
                std::vector<float>& high) {
    const float coefficient =
        1.0f - std::exp(-2.0f * kPi * cutoffHz / static_cast<float>(kSampleRate));
    low.assign(buffer.size(), 0.0f);
    high.assign(buffer.size(), 0.0f);
    float state = 0.0f;
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        state += coefficient * (buffer[i] - state);
        low[i] = state;
        high[i] = buffer[i] - state;
    }
}

/// One path-A render: a single impulse into a 100 ms line at 0.85 feedback, damping open.
std::vector<float> renderPathA(float toneHz, int frames) {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setDelayTimeA(static_cast<float>(kDelayFrames) * 1000.0f / kSampleRate);
    engine.setFeedbackA(0.85f);
    engine.setFilterCutoff(20000.0f);
    engine.setParameter(MorphFX::ParameterId::FeedbackToneA, toneHz);
    engine.setParameter(MorphFX::ParameterId::FeedbackToneB, toneHz);

    std::vector<float> input(static_cast<std::size_t>(frames), 0.0f);
    input[0] = 1.0f;
    return render(engine, input, 1);
}

}  // namespace

void test_feedback_tone_default_is_the_old_render() {
    // The parameter exists at 20 kHz and means "bypassed": a one-pole at 20 kHz is not
    // transparent, so running it at the default would change every render.
    const MorphFX::ParameterInfo* const info =
        MorphFX::getParameterInfo(MorphFX::ParameterId::FeedbackToneA);
    CHECK(info != nullptr);
    if (info != nullptr) {
        CHECK(info->defaultValue == 20000.0f);
        CHECK(info->maxValue == 20000.0f);
        CHECK(std::string(info->unit) == "Hz");
    }

    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    CHECK(engine.getParameter(MorphFX::ParameterId::FeedbackToneA) == 20000.0f);

    // A range is a range: the engine clamps into it rather than accepting a value the
    // parameter table would never show.
    engine.setParameter(MorphFX::ParameterId::FeedbackToneA, 100000.0f);
    CHECK(engine.getParameter(MorphFX::ParameterId::FeedbackToneA) == 20000.0f);
    engine.setParameter(MorphFX::ParameterId::FeedbackToneA, 1.0f);
    CHECK(engine.getParameter(MorphFX::ParameterId::FeedbackToneA) == 200.0f);

    // Two renders of the same configuration: one leaves the control at its default, the
    // other sets it to the top of its range explicitly. Both are the pre-S1 signal, and
    // they agree to the bit.
    const int frames = kSampleRate;  // one second, ~9 repeats
    const std::vector<float> defaults = renderPathA(20000.0f, frames);

    MorphFX::CoreEngine reference;
    CHECK(reference.create(kSampleRate, kBlockSize, 1));
    reference.setDelayTimeA(static_cast<float>(kDelayFrames) * 1000.0f / kSampleRate);
    reference.setFeedbackA(0.85f);
    reference.setFilterCutoff(20000.0f);
    std::vector<float> input(static_cast<std::size_t>(frames), 0.0f);
    input[0] = 1.0f;
    const std::vector<float> untouched = render(reference, input, 1);

    float maxDifference = 0.0f;
    for (std::size_t i = 0; i < defaults.size(); ++i) {
        maxDifference = std::max(maxDifference, std::fabs(defaults[i] - untouched[i]));
    }

    // Silence would also differ by zero, so require a tail first.
    CHECK(energy(untouched, 10000, frames) > 1.0e-3);
    CHECK(maxDifference == 0.0f);

    // What the equality above cannot show is that the 20 kHz value is a bypass rather than
    // simply the gentlest filter: two renders that both filter would also agree. One step
    // below the top puts the filter in the loop and has to change the tail, which fails if
    // the comparison is inverted, the threshold is wrong, or the filter is never engaged.
    const std::vector<float> almostOpen = renderPathA(19999.0f, frames);
    double change = 0.0;
    double signal = 0.0;
    for (std::size_t i = 0; i < defaults.size(); ++i) {
        change += std::fabs(static_cast<double>(almostOpen[i]) - defaults[i]);
        signal += std::fabs(static_cast<double>(defaults[i]));
    }
    CHECK(change > 0.005 * signal);

    std::cout << "[PASS] feedback tone: default 20 kHz is a bypass (one step below changes "
                 "the tail by "
              << 100.0 * change / signal << "%), default render bit-identical to the "
                 "engine without the control\n";
}

void test_feedback_tone_damps_a_repeat() {
    const int frames = kSampleRate;  // 1 s: eight repeats plus tails
    const std::vector<float> open = renderPathA(20000.0f, frames);
    const std::vector<float> damped = renderPathA(800.0f, frames);

    // Repeat k arrives at k * 4410 samples. The eighth is the one the slice specifies.
    const int first = kDelayFrames;
    const int last = 8 * kDelayFrames;
    const int window = kDelayFrames / 4;

    std::vector<float> openLow;
    std::vector<float> openHigh;
    std::vector<float> dampedLow;
    std::vector<float> dampedHigh;
    splitBands(open, 500.0f, openLow, openHigh);
    splitBands(damped, 500.0f, dampedLow, dampedHigh);

    const double openHighFirst = energy(openHigh, first, first + window);
    const double dampedHighFirst = energy(dampedHigh, first, first + window);
    const double openHighLast = energy(openHigh, last, last + window);
    const double dampedHighLast = energy(dampedHigh, last, last + window);
    const double openLowLast = energy(openLow, last, last + window);
    const double dampedLowLast = energy(dampedLow, last, last + window);

    // The comparison has to be of signal: an open high band that is already empty would
    // make every ratio below meaningless.
    CHECK(openHighLast > 1.0e-6);
    CHECK(openLowLast > 1.0e-6);
    CHECK(openHighFirst > 1.0e-6);

    // High end: each pass through the damping removes more of it, so the eighth repeat's
    // high band is a small fraction of the open one's.
    CHECK(dampedHighLast < 0.25 * openHighLast);

    // Low end: a low-pass that acted on the whole tail would take this with it. The band
    // survives, which is what separates damping from a plain gain reduction. The bound is
    // measured, not chosen: an 800 Hz one-pole applied on every one of the eight passes has
    // a gain of about 0.94 at 300 Hz, so this band keeps roughly a third of its energy.
    CHECK(dampedLowLast > 0.25 * openLowLast);

    // And the shape, not only the level: the damped repeat is darker than the open one.
    CHECK(dampedHighLast / dampedLowLast < 0.5 * (openHighLast / openLowLast));

    // It compounds with the repeats, which is what makes it feedback damping rather than a
    // filter on the output: the first echo is undamped (the filter acts on what is fed back),
    // and by the eighth the high band is far below the first repeat's. A one-pole on the
    // output would attenuate both repeats by the same factor, and the ratios below would be
    // equal instead of deepening.
    CHECK(dampedHighLast / openHighLast < 0.2 * (dampedHighFirst / openHighFirst));

    // The control has to reach the audio at all - the guard against a no-op that passes
    // every ratio above by leaving the render untouched.
    double difference = 0.0;
    for (std::size_t i = 0; i < open.size(); ++i) {
        difference += std::fabs(static_cast<double>(open[i]) - damped[i]);
    }
    CHECK(difference > 1.0e-3);

    std::cout << "[PASS] feedback tone: repeat 8 high band " << openHighLast << " -> "
              << dampedHighLast << " (" << dampedHighLast / openHighLast
              << "x), low band " << openLowLast << " -> " << dampedLowLast << " ("
              << dampedLowLast / openLowLast << "x); repeat 1 high "
              << dampedHighFirst / openHighFirst << "x\n";
}

void test_feedback_tone_paths_are_independent() {
    // Morph at 1 is path B only and cross-feedback is off, so path B's damping must be the
    // one that changes the repeat and path A's must not reach it. This is the check that
    // fails if the two paths share a coefficient or a state array.
    const auto renderPathB = [](float toneA, float toneB) {
        MorphFX::CoreEngine engine;
        CHECK(engine.create(kSampleRate, kBlockSize, 1));
        engine.setDelayTimeB(100.0f);
        engine.setFeedbackB(0.85f);
        engine.setFilterCutoff(20000.0f);
        engine.setMorphPosition(1.0f);
        engine.setParameter(MorphFX::ParameterId::FeedbackToneA, toneA);
        engine.setParameter(MorphFX::ParameterId::FeedbackToneB, toneB);

        std::vector<float> input(static_cast<std::size_t>(kSampleRate), 0.0f);
        input[0] = 1.0f;
        return render(engine, input, 1);
    };

    const std::vector<float> open = renderPathB(20000.0f, 20000.0f);
    const std::vector<float> dampedB = renderPathB(20000.0f, 800.0f);
    const std::vector<float> dampedA = renderPathB(800.0f, 20000.0f);

    double differenceB = 0.0;
    double differenceA = 0.0;
    for (std::size_t i = 0; i < open.size(); ++i) {
        differenceB += std::fabs(static_cast<double>(open[i]) - dampedB[i]);
        differenceA += std::fabs(static_cast<double>(open[i]) - dampedA[i]);
    }

    CHECK(differenceB > 1.0e-3);
    // Not exactly zero: at position 1 the crossfade is `levelA + (levelB - levelA)`, which
    // can round by an ulp when path A's level changes. Anything larger is path A leaking
    // into a loop it is not part of.
    CHECK(differenceA < 1.0e-5);

    std::cout << "[PASS] feedback tone: each path's damping acts on that path only (B "
              << differenceB << ", A " << differenceA << ")\n";
}

void test_feedback_tone_reaches_the_cross_path() {
    // Feedback is zero on both lines and everything that circulates moves through the cross
    // gain, so the only way damping can change this render is by reaching the cross
    // contribution. A damping that filtered each line's own feedback term but fed the matrix
    // the raw output would leave it untouched, and every other case (cross at zero) would
    // still pass. Both lines are damped so every hop through the loop is filtered: one damped
    // path would only darken every second hop, and the tail would be dominated by its undamped
    // passes.
    const auto renderCross = [](float tone) {
        MorphFX::CoreEngine engine;
        CHECK(engine.create(kSampleRate, kBlockSize, 1));
        engine.setDelayTimeA(50.0f);
        engine.setDelayTimeB(50.0f);
        engine.setFeedbackA(0.0f);
        engine.setFeedbackB(0.0f);
        engine.setCrossFeedback(0.85f);
        engine.setMorphPosition(1.0f);  // the output is path B: what B receives is heard
        engine.setFilterCutoff(20000.0f);
        engine.setParameter(MorphFX::ParameterId::FeedbackToneA, tone);
        engine.setParameter(MorphFX::ParameterId::FeedbackToneB, tone);

        std::vector<float> input(static_cast<std::size_t>(kSampleRate), 0.0f);
        input[0] = 1.0f;
        return render(engine, input, 1);
    };

    const std::vector<float> open = renderCross(20000.0f);
    const std::vector<float> damped = renderCross(800.0f);

    double difference = 0.0;
    for (std::size_t i = 0; i < open.size(); ++i) {
        difference += std::fabs(static_cast<double>(open[i]) - damped[i]);
    }
    CHECK(difference > 1.0e-3);

    // And it has to be damping, not a gain: below the split the circulating signal survives,
    // above it the repeated trips through A's filter remove it.
    std::vector<float> openLow;
    std::vector<float> openHigh;
    std::vector<float> dampedLow;
    std::vector<float> dampedHigh;
    splitBands(open, 500.0f, openLow, openHigh);
    splitBands(damped, 500.0f, dampedLow, dampedHigh);

    // The output taps the line outputs, so the first arrival at 50 ms is the impulse itself,
    // untouched by any feedback term; it would swamp the comparison. Everything from 100 ms on
    // has travelled through the cross gain at least once.
    const int from = kDelayFrames;
    const int to = kSampleRate;
    const double openHighTail = energy(openHigh, from, to);
    const double dampedHighTail = energy(dampedHigh, from, to);
    const double openLowTail = energy(openLow, from, to);
    const double dampedLowTail = energy(dampedLow, from, to);

    CHECK(openHighTail > 1.0e-6);
    CHECK(openLowTail > 1.0e-6);
    CHECK(dampedHighTail < 0.25 * openHighTail);
    CHECK(dampedLowTail > 0.25 * openLowTail);

    std::cout << "[PASS] feedback tone: damping reaches the cross path (high " << openHighTail
              << " -> " << dampedHighTail << ", " << dampedHighTail / openHighTail
              << "x; low " << openLowTail << " -> " << dampedLowTail << ", "
              << dampedLowTail / openLowTail << "x)\n";
}

void test_feedback_tone_state_is_per_channel() {
    // The damping state is per channel per path, like every other filter state here: an
    // impulse on the right must not leak into the left while the loop is damped.
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 2));
    engine.setDelayTimeA(50.0f);
    engine.setFeedbackA(0.7f);
    engine.setFilterCutoff(20000.0f);
    engine.setParameter(MorphFX::ParameterId::FeedbackToneA, 500.0f);

    const int frames = 8192;
    std::vector<float> input(static_cast<std::size_t>(frames) * 2, 0.0f);
    input[1] = 1.0f;  // right channel only
    const std::vector<float> output = render(engine, input, 2);

    float leftMax = 0.0f;
    double rightTail = 0.0;
    for (int i = 0; i < frames; ++i) {
        leftMax = std::max(leftMax, std::fabs(output[static_cast<std::size_t>(i) * 2]));
        if (i >= 4410) {
            const double value = output[static_cast<std::size_t>(i) * 2 + 1];
            rightTail += value * value;
        }
    }

    CHECK(leftMax == 0.0f);
    CHECK(rightTail > 1.0e-3);

    std::cout << "[PASS] feedback tone: damping state stays per channel (left "
              << leftMax << ", right tail " << rightTail << ")\n";
}
