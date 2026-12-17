#include "AllocationProbe.h"
#include "CoreEngine.h"
#include "Parameter.h"
#include "SmoothedValue.h"
#include "TestSupport.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int kSampleRate = 44100;
constexpr int kBlockSize = 256;

} // namespace

void test_parameter_metadata() {
    CHECK(MorphFX::kParameterCount == 80);

    for (std::uint32_t i = 0; i < MorphFX::kParameterCount; ++i) {
        const MorphFX::ParameterId id = static_cast<MorphFX::ParameterId>(i);
        const MorphFX::ParameterInfo* info = MorphFX::getParameterInfo(id);
        CHECK(info != nullptr);
        if (info == nullptr) {
            continue;
        }

        // The id must match its slot: this is what makes the value stable.
        CHECK(info->id == id);
        CHECK(info->name != nullptr && info->name[0] != '\0');
        CHECK(info->unit != nullptr);
        CHECK(info->minValue < info->maxValue);
        CHECK(info->defaultValue >= info->minValue);
        CHECK(info->defaultValue <= info->maxValue);
        // Tempo Source and the tape-stop gesture are actions with no table smoothing;
        // every other value is smoothed.
        CHECK(info->smoothingMs > 0.0f || id == MorphFX::ParameterId::TempoSource ||
              id == MorphFX::ParameterId::TapeStop);

        // Names are the stable lookup key and must not collide.
        for (std::uint32_t j = i + 1; j < MorphFX::kParameterCount; ++j) {
            const MorphFX::ParameterInfo* other =
                MorphFX::getParameterInfo(static_cast<MorphFX::ParameterId>(j));
            CHECK(other != nullptr);
            if (other != nullptr) {
                CHECK(std::strcmp(info->name, other->name) != 0);
            }
        }
    }

    // Count and out-of-range ids are not parameters.
    CHECK(!MorphFX::isValidParameterId(MorphFX::ParameterId::Count));
    CHECK(!MorphFX::isValidParameterId(static_cast<MorphFX::ParameterId>(999)));
    CHECK(MorphFX::getParameterInfo(MorphFX::ParameterId::Count) == nullptr);
    CHECK(MorphFX::getParameterInfo(static_cast<MorphFX::ParameterId>(999)) == nullptr);

    CHECK(MorphFX::isValidParameterId(MorphFX::ParameterId::DelayTimeAMs));
    CHECK(MorphFX::isValidParameterId(MorphFX::ParameterId::MorphCurve));

    // Appended, not inserted: the three morph controls keep 9-11, so a value saved
    // before the Classic surface existed still means what it meant.
    CHECK(static_cast<std::uint32_t>(MorphFX::ParameterId::MorphPosition) == 9);
    CHECK(static_cast<std::uint32_t>(MorphFX::ParameterId::MorphDurationMs) == 11);
    CHECK(static_cast<std::uint32_t>(MorphFX::ParameterId::Mix) == 12);
    CHECK(static_cast<std::uint32_t>(MorphFX::ParameterId::Lfo2DepthMs) == 17);

    // The six are neutral by default, which is what lets them exist without moving
    // the sound: fully wet, unity module levels, envelope off, second LFO quiet.
    const auto checkClassic = [](MorphFX::ParameterId id, const char* name, float expected) {
        const MorphFX::ParameterInfo* info = MorphFX::getParameterInfo(id);
        CHECK(info != nullptr);
        if (info != nullptr) {
            CHECK(std::strcmp(info->name, name) == 0);
            CHECK(std::abs(info->defaultValue - expected) < 1.0e-6f);
        }
    };
    checkClassic(MorphFX::ParameterId::Mix, "mix", 1.0f);
    checkClassic(MorphFX::ParameterId::ModFxLevel, "modFxLevel", 1.0f);
    checkClassic(MorphFX::ParameterId::EchoFxLevel, "echoFxLevel", 1.0f);
    checkClassic(MorphFX::ParameterId::Envelope, "envelope", 0.0f);
    checkClassic(MorphFX::ParameterId::Lfo2FrequencyHz, "lfo2Frequency", 0.5f);
    checkClassic(MorphFX::ParameterId::Lfo2DepthMs, "lfo2Depth", 0.0f);

    // Phase 4's first slice appends two ids rather than inserting them: 20 and 21, the
    // feedback damping, both open at the top of their range so the render they default to
    // is the one the engine produced before they existed.
    CHECK(static_cast<std::uint32_t>(MorphFX::ParameterId::FeedbackToneA) == 20);
    CHECK(static_cast<std::uint32_t>(MorphFX::ParameterId::FeedbackToneB) == 21);
    const auto checkModern = [](MorphFX::ParameterId id, const char* name) {
        const MorphFX::ParameterInfo* info = MorphFX::getParameterInfo(id);
        CHECK(info != nullptr);
        if (info != nullptr) {
            CHECK(std::strcmp(info->name, name) == 0);
            CHECK(info->defaultValue == info->maxValue);
            CHECK(std::strcmp(info->unit, "Hz") == 0);
            CHECK(info->minValue > 0.0f);
        }
    };
    checkModern(MorphFX::ParameterId::FeedbackToneA, "feedbackToneA");
    checkModern(MorphFX::ParameterId::FeedbackToneB, "feedbackToneB");

    // Phase 4's second slice appends four more, for the tap structure. Their neutral default
    // is not the top of a range but level 0, the one value at which the structure is
    // inaudible, so the check is that the level's default is its minimum and the other three
    // are inside their ranges rather than pinned anywhere.
    CHECK(static_cast<std::uint32_t>(MorphFX::ParameterId::TapDelayMs) == 22);
    CHECK(static_cast<std::uint32_t>(MorphFX::ParameterId::TapLevel) == 25);
    const auto checkTap = [](MorphFX::ParameterId id, const char* name, float minValue,
                             float maxValue, float defaultValue) {
        const MorphFX::ParameterInfo* info = MorphFX::getParameterInfo(id);
        CHECK(info != nullptr);
        if (info != nullptr) {
            CHECK(std::strcmp(info->name, name) == 0);
            CHECK(info->minValue == minValue);
            CHECK(info->maxValue == maxValue);
            CHECK(info->defaultValue == defaultValue);
        }
    };
    checkTap(MorphFX::ParameterId::TapDelayMs, "tapDelay", 1.0f, 500.0f, 250.0f);
    checkTap(MorphFX::ParameterId::TapOffsetMs, "tapOffset", 1.0f, 500.0f, 80.0f);
    checkTap(MorphFX::ParameterId::TapFeedback, "tapFeedback", -0.9f, 0.9f, 0.0f);
    checkTap(MorphFX::ParameterId::TapLevel, "tapLevel", 0.0f, 1.0f, 0.0f);
    CHECK(MorphFX::getParameterInfo(MorphFX::ParameterId::TapLevel)->defaultValue ==
          MorphFX::getParameterInfo(MorphFX::ParameterId::TapLevel)->minValue);

    // 13.1 appends echo swing at 66: linear 0..1, zero by default, controller-owned.
    CHECK(static_cast<std::uint32_t>(MorphFX::ParameterId::EchoSwing) == 66);
    const MorphFX::ParameterInfo* swing =
        MorphFX::getParameterInfo(MorphFX::ParameterId::EchoSwing);
    CHECK(swing != nullptr);
    if (swing != nullptr) {
        CHECK(std::strcmp(swing->name, "echoSwing") == 0);
        CHECK(swing->minValue == 0.0f);
        CHECK(swing->maxValue == 1.0f);
        CHECK(swing->defaultValue == 0.0f);
        CHECK(swing->interpolation == MorphFX::InterpolationPolicy::None);
        CHECK(swing->normalisation == MorphFX::NormalisationCurve::Linear);
    }

    // 14.1 appends tape stop at 67: a held action, linear 0..1, zero by default,
    // controller-owned like echo swing.
    CHECK(static_cast<std::uint32_t>(MorphFX::ParameterId::TapeStop) == 67);
    const MorphFX::ParameterInfo* tape =
        MorphFX::getParameterInfo(MorphFX::ParameterId::TapeStop);
    CHECK(tape != nullptr);
    if (tape != nullptr) {
        CHECK(std::strcmp(tape->name, "tapeStop") == 0);
        CHECK(tape->minValue == 0.0f);
        CHECK(tape->maxValue == 1.0f);
        CHECK(tape->defaultValue == 0.0f);
        CHECK(tape->interpolation == MorphFX::InterpolationPolicy::None);
        CHECK(tape->normalisation == MorphFX::NormalisationCurve::Linear);
    }

    // 16.1 appends the echo rhythm gate at 68: On, a step length and eight on/off steps,
    // controller-owned like the sequencer's pattern, with alternating defaults so arming the
    // gate changes the tail at once. On defaults off, so an untouched patch is unchanged.
    CHECK(static_cast<std::uint32_t>(MorphFX::ParameterId::EchoGateOn) == 68);
    CHECK(static_cast<std::uint32_t>(MorphFX::ParameterId::EchoGateLengthBeats) == 69);
    CHECK(static_cast<std::uint32_t>(MorphFX::ParameterId::EchoGateStep1) == 70);
    CHECK(static_cast<std::uint32_t>(MorphFX::ParameterId::EchoGateStep8) == 77);
    const MorphFX::ParameterInfo* gateOn =
        MorphFX::getParameterInfo(MorphFX::ParameterId::EchoGateOn);
    CHECK(gateOn != nullptr);
    if (gateOn != nullptr) {
        CHECK(std::strcmp(gateOn->name, "echoGateOn") == 0);
        CHECK(gateOn->minValue == 0.0f);
        CHECK(gateOn->maxValue == 1.0f);
        CHECK(gateOn->defaultValue == 0.0f);
        CHECK(gateOn->interpolation == MorphFX::InterpolationPolicy::None);
    }
    const MorphFX::ParameterInfo* gateLength =
        MorphFX::getParameterInfo(MorphFX::ParameterId::EchoGateLengthBeats);
    CHECK(gateLength != nullptr);
    if (gateLength != nullptr) {
        CHECK(std::strcmp(gateLength->name, "echoGateStep") == 0);
        CHECK(gateLength->minValue == 0.125f);
        CHECK(gateLength->maxValue == 8.0f);
        CHECK(gateLength->defaultValue == 0.5f);
        CHECK(gateLength->interpolation == MorphFX::InterpolationPolicy::None);
    }
    for (std::uint32_t i = 0; i < MorphFX::kEchoGateStepCount; ++i) {
        const auto id = static_cast<MorphFX::ParameterId>(
            static_cast<std::uint32_t>(MorphFX::ParameterId::EchoGateStep1) + i);
        const MorphFX::ParameterInfo* step = MorphFX::getParameterInfo(id);
        CHECK(step != nullptr);
        if (step != nullptr) {
            CHECK(std::strcmp(step->name, ("echoGateStep" + std::to_string(i + 1)).c_str()) == 0);
            CHECK(step->minValue == 0.0f);
            CHECK(step->maxValue == 1.0f);
            CHECK(step->defaultValue == (i % 2 == 0 ? 1.0f : 0.0f));
            CHECK(step->interpolation == MorphFX::InterpolationPolicy::None);
        }
    }

    // 17.1 appends the reverse amounts at 78 and 79: 0 forward to 1 backward, zero by
    // default, controller-owned pair controls like the gate.
    CHECK(static_cast<std::uint32_t>(MorphFX::ParameterId::ReverseA) == 78);
    CHECK(static_cast<std::uint32_t>(MorphFX::ParameterId::ReverseB) == 79);
    const MorphFX::ParameterInfo* reverseA =
        MorphFX::getParameterInfo(MorphFX::ParameterId::ReverseA);
    const MorphFX::ParameterInfo* reverseB =
        MorphFX::getParameterInfo(MorphFX::ParameterId::ReverseB);
    CHECK(reverseA != nullptr);
    if (reverseA != nullptr) {
        CHECK(std::strcmp(reverseA->name, "reverseA") == 0);
        CHECK(reverseA->minValue == 0.0f);
        CHECK(reverseA->maxValue == 1.0f);
        CHECK(reverseA->defaultValue == 0.0f);
        CHECK(reverseA->smoothingMs == 20.0f);
        CHECK(reverseA->interpolation == MorphFX::InterpolationPolicy::None);
        CHECK(reverseA->normalisation == MorphFX::NormalisationCurve::Linear);
    }
    CHECK(reverseB != nullptr);
    if (reverseB != nullptr) {
        CHECK(std::strcmp(reverseB->name, "reverseB") == 0);
        CHECK(reverseB->minValue == 0.0f);
        CHECK(reverseB->maxValue == 1.0f);
        CHECK(reverseB->defaultValue == 0.0f);
        CHECK(reverseB->smoothingMs == 20.0f);
        CHECK(reverseB->interpolation == MorphFX::InterpolationPolicy::None);
        CHECK(reverseB->normalisation == MorphFX::NormalisationCurve::Linear);
    }

    std::cout << "[PASS] parameters: " << MorphFX::kParameterCount
              << " stable ids with complete metadata\n";
}

void test_parameter_normalisation() {
    for (std::uint32_t i = 0; i < MorphFX::kParameterCount; ++i) {
        const MorphFX::ParameterId id = static_cast<MorphFX::ParameterId>(i);
        const MorphFX::ParameterInfo* info = MorphFX::getParameterInfo(id);
        if (info == nullptr) {
            continue;
        }

        const float range = info->maxValue - info->minValue;
        // A logarithmic curve spreads travel by ratio, so the midpoint is the
        // geometric mean; a linear one puts the arithmetic mean there. Either way,
        // 0.5 of the travel is 0.5 in normalised space.
        const bool logarithmic =
            info->normalisation == MorphFX::NormalisationCurve::Logarithmic;
        const float middle = logarithmic ? std::sqrt(info->minValue * info->maxValue)
                                         : info->minValue + 0.5f * range;

        CHECK_NEAR(MorphFX::normaliseParameter(id, middle), 0.5f, 1e-5f);
        CHECK_NEAR(MorphFX::denormaliseParameter(id, 0.5f), middle, range * 1e-5f);

        // Values outside the range clamp instead of wrapping.
        CHECK_NEAR(MorphFX::normaliseParameter(id, info->minValue - range), 0.0f, 1e-6f);
        CHECK_NEAR(MorphFX::normaliseParameter(id, info->maxValue + range), 1.0f, 1e-6f);

        // Round trip through normalised space.
        const float original = info->minValue + 0.25f * range;
        CHECK_NEAR(MorphFX::denormaliseParameter(
                       id, MorphFX::normaliseParameter(id, original)),
                   original, range * 1e-5f);
    }

    std::cout << "[PASS] parameters: normalise/denormalise round-trip\n";
}

void test_parameter_curves() {
    // The curve is part of the contract, so these are pinned values rather than
    // recomputed from the table: a loop that reads the curve from the metadata would
    // agree with whatever the metadata says, including a wrong curve. What a host
    // shows halfway along an automation lane has to be the geometric middle for a
    // ratio parameter and the arithmetic middle for a linear one.
    const auto midpoint = [](MorphFX::ParameterId id) {
        return MorphFX::denormaliseParameter(id, 0.5f);
    };

    // sqrt(20 * 20000) = 632.4555 - not the 10010 Hz a linear travel would give.
    CHECK_NEAR(midpoint(MorphFX::ParameterId::FilterCutoffHz), 632.4555f, 0.01f);
    // sqrt(0.01 * 20) = 0.4472 Hz - not 10.005 Hz.
    CHECK_NEAR(midpoint(MorphFX::ParameterId::LfoFrequencyHz), 0.4472f, 1e-4f);
    // sqrt(0.5 * 20) = 3.1623 - not 10.25.
    CHECK_NEAR(midpoint(MorphFX::ParameterId::FilterResonance), 3.1623f, 1e-3f);
    // Delay stays linear: half the travel is half of 2000 ms.
    CHECK_NEAR(midpoint(MorphFX::ParameterId::DelayTimeAMs), 1000.0f, 1e-3f);

    // A ratio curve gives equal travel to equal ratios: one more octave up from
    // 100 Hz must sit half an octave's worth further along than 100 Hz does.
    const float at100 = MorphFX::normaliseParameter(MorphFX::ParameterId::FilterCutoffHz, 100.0f);
    const float at200 = MorphFX::normaliseParameter(MorphFX::ParameterId::FilterCutoffHz, 200.0f);
    const float at400 = MorphFX::normaliseParameter(MorphFX::ParameterId::FilterCutoffHz, 400.0f);
    CHECK_NEAR(at200 - at100, at400 - at200, 1e-5f);

    std::cout << "[PASS] parameters: curves put the geometric middle at 0.5\n";
}

void test_parameter_clamping_and_unknown_ids() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));

    // Unknown ids are refused and change nothing.
    CHECK(!engine.setParameter(static_cast<MorphFX::ParameterId>(999), 1.0f));
    CHECK(!engine.setParameter(MorphFX::ParameterId::Count, 1.0f));
    CHECK_NEAR(engine.getParameter(MorphFX::ParameterId::Count), 0.0f, 1e-6f);

    // Requests are clamped to the documented range.
    CHECK(engine.setParameter(MorphFX::ParameterId::DelayTimeAMs, 50000.0f));
    CHECK_NEAR(engine.getParameter(MorphFX::ParameterId::DelayTimeAMs), 2000.0f, 1e-4f);
    CHECK(engine.setParameter(MorphFX::ParameterId::DelayTimeAMs, -50.0f));
    CHECK_NEAR(engine.getParameter(MorphFX::ParameterId::DelayTimeAMs), 0.0f, 1e-6f);

    // Non-finite values fall back to the default instead of poisoning the path.
    CHECK(engine.setParameter(MorphFX::ParameterId::FilterCutoffHz,
                              std::nanf("")));
    CHECK_NEAR(engine.getParameter(MorphFX::ParameterId::FilterCutoffHz), 1000.0f,
               1e-3f);

    // The combined feedback limit is enforced on the stored targets.
    engine.setFeedbackA(5.0f);
    engine.setFeedbackB(5.0f);
    engine.setCrossFeedback(5.0f);
    CHECK(engine.getFeedbackA() <= 0.9f + 1e-6f);
    CHECK(engine.getFeedbackB() <= 0.9f + 1e-6f);
    CHECK(std::fabs(engine.getFeedbackA()) + std::fabs(engine.getCrossFeedback())
          <= 0.95f + 1e-6f);
    CHECK(std::fabs(engine.getFeedbackB()) + std::fabs(engine.getCrossFeedback())
          <= 0.95f + 1e-6f);

    std::cout << "[PASS] parameters: clamping, NaN fallback and unknown ids\n";
}

void test_smoothed_value_ramp() {
    // Zero smoothing is an immediate step.
    MorphFX::SmoothedValue instant;
    instant.setSampleRate(kSampleRate);
    instant.setSmoothingTimeMs(0.0f);
    instant.reset(0.0f);
    instant.setTarget(1.0f);
    CHECK_NEAR(instant.next(), 1.0f, 1e-6f);
    CHECK(!instant.isSmoothing());

    // A ramp spans exactly the configured time and never overshoots.
    MorphFX::SmoothedValue ramp;
    ramp.setSampleRate(kSampleRate);
    ramp.setSmoothingTimeMs(10.0f); // 441 samples
    ramp.reset(0.0f);
    ramp.setTarget(1.0f);

    CHECK(ramp.getRampSamples() == 441);
    CHECK(ramp.isSmoothing());

    float previous = ramp.getCurrent();
    bool monotonic = true;
    float largestStep = 0.0f;
    for (int i = 0; i < 441; ++i) {
        const float value = ramp.next();
        monotonic = monotonic && value >= previous - 1e-6f;
        largestStep = std::max(largestStep, value - previous);
        previous = value;
    }

    CHECK(monotonic);
    CHECK_NEAR(ramp.getCurrent(), 1.0f, 1e-6f);
    CHECK(!ramp.isSmoothing());
    CHECK(largestStep <= 1.0f / 441.0f + 1e-6f);
    CHECK_NEAR(ramp.next(), 1.0f, 1e-6f); // holds the target

    // Retargeting mid-ramp continues from the current value.
    ramp.setTarget(0.0f);
    for (int i = 0; i < 200; ++i) {
        ramp.next();
    }
    const float midway = ramp.getCurrent();
    CHECK(midway > 0.0f && midway < 1.0f);
    ramp.setTarget(1.0f);
    CHECK(ramp.isSmoothing());

    std::cout << "[PASS] smoothing: linear ramp length, slew bound and retarget\n";
}

void test_parameter_smoothing_in_engine() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));

    std::vector<float> input(kBlockSize, 0.0f);
    std::vector<float> output(kBlockSize, 0.0f);

    // Prime the engine so the next change is a live one, not initial state.
    engine.setMorphPosition(0.0f);
    engine.process(input.data(), output.data(), kBlockSize);

    const MorphFX::ParameterInfo* info =
        MorphFX::getParameterInfo(MorphFX::ParameterId::MorphPosition);
    CHECK(info != nullptr);
    const int rampSamples =
        static_cast<int>(std::lround(info->smoothingMs * kSampleRate / 1000.0f));
    CHECK(rampSamples > kBlockSize);

    engine.setMorphPosition(1.0f);
    // The target is visible immediately; the audio value is not.
    CHECK_NEAR(engine.getParameter(MorphFX::ParameterId::MorphPosition), 1.0f, 1e-6f);
    CHECK_NEAR(engine.getSmoothedParameter(MorphFX::ParameterId::MorphPosition), 0.0f,
               1e-6f);

    float previous = 0.0f;
    float largestStep = 0.0f;
    bool monotonic = true;
    bool stayedInside = true;
    int processed = 0;
    while (processed < rampSamples) {
        const int frames = std::min(kBlockSize, rampSamples - processed);
        engine.process(input.data(), output.data(), frames);

        const float value =
            engine.getSmoothedParameter(MorphFX::ParameterId::MorphPosition);
        monotonic = monotonic && value >= previous - 1e-6f;
        stayedInside = stayedInside && value >= 0.0f && value <= 1.0f + 1e-6f;
        largestStep = std::max(largestStep, value - previous);
        previous = value;
        processed += frames;
    }

    CHECK(monotonic);
    CHECK(stayedInside);
    CHECK_NEAR(previous, 1.0f, 1e-5f);
    CHECK(largestStep <= static_cast<float>(kBlockSize) / rampSamples + 1e-5f);

    // Once the ramp is done the audio value holds the target.
    engine.process(input.data(), output.data(), kBlockSize);
    CHECK_NEAR(engine.getSmoothedParameter(MorphFX::ParameterId::MorphPosition), 1.0f,
               1e-6f);

    std::cout << "[PASS] smoothing: engine ramp reaches the target in "
              << rampSamples << " samples\n";
}

void test_feedback_limit_holds_during_a_ramp() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));

    std::vector<float> input(kBlockSize, 0.0f);
    std::vector<float> output(kBlockSize, 0.0f);
    input[0] = 1.0f;

    // Cross feedback alone at the ceiling, then self feedback raised to the
    // ceiling: the loop limit must hold on every sample of both ramps, not just
    // at the end points.
    engine.setCrossFeedback(0.9f);
    engine.process(input.data(), output.data(), kBlockSize); // prime
    engine.setFeedbackA(0.9f);

    bool alwaysSafe = true;
    float worstLoopGain = 0.0f;
    for (int block = 0; block < 64; ++block) {
        engine.process(input.data(), output.data(), kBlockSize);

        const float selfA = std::fabs(
            engine.getSmoothedParameter(MorphFX::ParameterId::FeedbackA));
        const float selfB = std::fabs(
            engine.getSmoothedParameter(MorphFX::ParameterId::FeedbackB));
        const float cross = std::fabs(
            engine.getSmoothedParameter(MorphFX::ParameterId::CrossFeedback));

        worstLoopGain = std::max(worstLoopGain, std::max(selfA + cross, selfB + cross));
        alwaysSafe = alwaysSafe && (selfA + cross) <= 0.95f + 1e-4f;
        alwaysSafe = alwaysSafe && (selfB + cross) <= 0.95f + 1e-4f;
        for (float value : output) {
            alwaysSafe = alwaysSafe && std::isfinite(value);
        }
    }

    CHECK(alwaysSafe);
    CHECK(worstLoopGain <= 0.95f + 1e-4f);
    std::cout << "[PASS] smoothing: loop gain stays bounded through a feedback ramp "
              << "(max |self| + |cross| = " << worstLoopGain << ")\n";
}

void test_parameters_survive_prepare_and_reset() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setDelayTimeA(123.0f);
    engine.setDelayTimeB(456.0f);
    engine.setFeedbackA(0.5f);
    engine.setFilterCutoff(8000.0f);
    engine.setMorphPosition(0.25f);

    engine.prepare(96000, 512, 2);
    CHECK_NEAR(engine.getDelayTimeA(), 123.0f, 1e-4f);
    CHECK_NEAR(engine.getDelayTimeB(), 456.0f, 1e-4f);
    CHECK_NEAR(engine.getFeedbackA(), 0.5f, 1e-6f);
    CHECK_NEAR(engine.getFilterCutoff(), 8000.0f, 1e-3f);
    CHECK_NEAR(engine.getMorphPosition(), 0.25f, 1e-6f);

    engine.reset();
    CHECK_NEAR(engine.getDelayTimeA(), 123.0f, 1e-4f);
    CHECK_NEAR(engine.getMorphPosition(), 0.25f, 1e-6f);

    // The re-prepared engine uses the stored values immediately.
    CHECK_NEAR(engine.getSmoothedParameter(MorphFX::ParameterId::DelayTimeAMs),
               123.0f, 1e-4f);

    std::cout << "[PASS] parameters: values survive prepare() and reset()\n";
}

void test_reset_clears_the_delay_tail() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 2));
    engine.setParameter(MorphFX::ParameterId::DelayTimeAMs, 100.0f);
    engine.setParameter(MorphFX::ParameterId::FeedbackA, 0.0f);

    constexpr int kChannels = 2;
    std::vector<float> input(static_cast<std::size_t>(kBlockSize) * kChannels, 0.0f);
    std::vector<float> output(input.size(), 0.0f);

    // Fill the delay line with a tone, then play silence: the line is still full, so the
    // silence comes out as the tail. This is the state a host's transport locate lands in.
    for (int block = 0; block < 20; ++block) {
        for (int i = 0; i < kBlockSize; ++i) {
            const float phase = 2.0f * 3.14159265f * 1000.0f *
                                static_cast<float>(block * kBlockSize + i) /
                                static_cast<float>(kSampleRate);
            const float value = 0.2f * std::sin(phase);
            input[static_cast<std::size_t>(i) * kChannels] = value;
            input[static_cast<std::size_t>(i) * kChannels + 1] = value;
        }
        engine.process(input.data(), output.data(), kBlockSize);
    }

    std::fill(input.begin(), input.end(), 0.0f);
    double tailEnergy = 0.0;
    for (int block = 0; block < 5; ++block) {
        engine.process(input.data(), output.data(), kBlockSize);
        for (const float value : output) {
            tailEnergy += static_cast<double>(value) * value;
        }
    }
    CHECK(tailEnergy > 1.0e-3);

    // After reset the same silence is silent, and the values are untouched: reset is about
    // what the DSP has heard, not about the patch.
    engine.reset();
    double resetEnergy = 0.0;
    for (int block = 0; block < 5; ++block) {
        engine.process(input.data(), output.data(), kBlockSize);
        for (const float value : output) {
            resetEnergy += static_cast<double>(value) * value;
        }
    }
    CHECK(resetEnergy < 1.0e-6);
    CHECK_NEAR(engine.getDelayTimeA(), 100.0f, 1.0e-4f);

    std::cout << "[PASS] reset: clears the delay tail (" << tailEnergy << " -> "
              << resetEnergy << ") and keeps the parameter values\n";
}

void test_parameter_updates_make_no_allocations() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 2));

    test::beginAllocationProbe();
    for (std::uint32_t i = 0; i < MorphFX::kParameterCount; ++i) {
        const MorphFX::ParameterInfo* info =
            MorphFX::getParameterInfo(static_cast<MorphFX::ParameterId>(i));
        const float value = (info != nullptr) ? info->defaultValue : 0.0f;
        engine.setParameter(static_cast<MorphFX::ParameterId>(i), value);
        engine.setParameter(static_cast<MorphFX::ParameterId>(i),
                            value + static_cast<float>(i));
    }
    const std::size_t allocations = test::endAllocationProbe();

    CHECK(allocations == 0);
    std::cout << "[PASS] parameters: setParameter() made " << allocations
              << " allocations\n";
}

void test_envelope_destination_plumbing() {
    // The engine half of the envelope's target, without a host or a window: the
    // destination has to move the parameter it names, the amount has to gate it, and
    // the paths it does not name have to stay put.
    MorphFX::CoreEngine engine;
    CHECK(engine.create(48000, 256, 2));

    std::vector<float> input(256 * 2, 0.0f);
    std::vector<float> output(256 * 2, 0.0f);
    for (int i = 0; i < 256; ++i) {
        const float tone =
            0.5f * std::sin(2.0f * 3.14159265f * 1000.0f * static_cast<float>(i) / 48000.0f);
        input[static_cast<std::size_t>(i) * 2] = tone;
        input[static_cast<std::size_t>(i) * 2 + 1] = tone;
    }

    engine.setParameter(MorphFX::ParameterId::Mix, 1.0f);
    engine.setParameter(MorphFX::ParameterId::MorphPosition, 0.0f);
    engine.setParameter(MorphFX::ParameterId::Envelope, 1.0f);
    engine.setParameter(MorphFX::ParameterId::EnvelopeAmount, 1.0f);

    const auto run = [&](int blocks) {
        for (int block = 0; block < blocks; ++block) {
            engine.process(input.data(), output.data(), 256);
        }
    };

    // Aimed at nothing: path A's depth stays where it was put.
    run(200);
    CHECK_NEAR(engine.getSmoothedParameter(MorphFX::ParameterId::LfoDepthMs), 0.0f, 1e-3f);

    // Aimed at path A's modulation depth: the follower drives it away from zero.
    engine.setParameter(MorphFX::ParameterId::EnvelopeDestination,
                        static_cast<float>(MorphFX::EnvelopeDestination::LfoDepth));
    run(200);
    const float driven = engine.getSmoothedParameter(MorphFX::ParameterId::LfoDepthMs);
    CHECK(driven > 20.0f);
    // Path B's depth is not the destination, so it is untouched.
    CHECK_NEAR(engine.getSmoothedParameter(MorphFX::ParameterId::Lfo2DepthMs), 0.0f, 1e-3f);

    // Amount 0 asks for nothing, whatever the destination says.
    engine.setParameter(MorphFX::ParameterId::EnvelopeAmount, 0.0f);
    run(200);
    CHECK_NEAR(engine.getSmoothedParameter(MorphFX::ParameterId::LfoDepthMs), 0.0f, 1e-3f);

    std::cout << "[PASS] parameters: envelope destination moves its own target only (driven "
              << driven << " ms)\n";
}

void test_parameter_handoff_with_concurrent_writer() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(48000, 256, 2));

    std::vector<float> input(
        static_cast<std::size_t>(256) * 2, 0.0f);
    std::vector<float> output(input.size(), 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>((i * 13) % 101) / 101.0f - 0.5f;
    }

    std::atomic<bool> stop{false};
    std::atomic<int> writeCount{0};

    // A control thread keeps changing parameters while the audio thread runs.
    // With plain floats this would be a data race; with atomic targets the
    // audio thread must stay finite and inside the output clamp.
    std::thread writer([&engine, &stop, &writeCount]() {
        std::uint32_t i = 0;
        while (!stop.load(std::memory_order_relaxed)) {
            engine.setParameter(MorphFX::ParameterId::DelayTimeAMs,
                                40.0f + static_cast<float>(i % 37));
            engine.setParameter(MorphFX::ParameterId::FeedbackA, 0.7f);
            engine.setParameter(MorphFX::ParameterId::FilterCutoffHz,
                                200.0f + static_cast<float>((i * 7) % 9000));
            engine.setParameter(MorphFX::ParameterId::MorphPosition,
                                static_cast<float>(i % 11) / 10.0f);
            engine.setParameter(MorphFX::ParameterId::LfoDepthMs,
                                static_cast<float>(i % 5));
            writeCount.fetch_add(1, std::memory_order_relaxed);
            ++i;
        }
    });

    bool allFinite = true;
    bool allInsideClamp = true;
    for (int block = 0; block < 512; ++block) {
        engine.process(input.data(), output.data(), 256);
        for (float value : output) {
            allFinite = allFinite && std::isfinite(value);
            allInsideClamp = allInsideClamp && std::fabs(value) <= 4.0f + 1e-4f;
        }
    }

    stop.store(true, std::memory_order_relaxed);
    writer.join();

    CHECK(writeCount.load() > 0);
    CHECK(allFinite);
    CHECK(allInsideClamp);

    // After the writer stops, a fresh target is honoured.
    engine.setParameter(MorphFX::ParameterId::MorphPosition, 0.25f);
    CHECK_NEAR(engine.getParameter(MorphFX::ParameterId::MorphPosition), 0.25f, 1e-6f);

    std::cout << "[PASS] parameters: concurrent writer + audio reader ("
              << writeCount.load() << " write loops) stayed finite\n";
}
