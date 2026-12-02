#include "AllocationProbe.h"
#include "CoreEngine.h"
#include "MorphConfiguration.h"
#include "MorphController.h"
#include "Parameter.h"
#include "TestSupport.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <vector>

namespace {

constexpr int kSampleRate = 48000;
constexpr int kBlockSize = 256;

/// A/B pair: A is short and dark, B is long and bright.
struct ProgramPair {
    MorphFX::MorphConfiguration a;
    MorphFX::MorphConfiguration b;

    ProgramPair() {
        a.set(MorphFX::ParameterId::DelayTimeAMs, 10.0f);
        b.set(MorphFX::ParameterId::DelayTimeAMs, 210.0f);
        a.set(MorphFX::ParameterId::FilterCutoffHz, 200.0f);
        b.set(MorphFX::ParameterId::FilterCutoffHz, 20000.0f);
        a.set(MorphFX::ParameterId::FeedbackA, 0.1f);
        b.set(MorphFX::ParameterId::FeedbackA, 0.7f);
    }
};

/// Run a timed morph to completion, with a cap so a bug cannot hang the suite.
void finishMorph(MorphFX::MorphController& morph, MorphFX::CoreEngine& engine) {
    for (int i = 0; i < 2000 && morph.isMorphing(); ++i) {
        morph.advance(engine, kBlockSize);
    }
}

} // namespace

void test_morph_configuration() {
    // A fresh configuration holds the metadata defaults.
    MorphFX::MorphConfiguration config;
    for (std::uint32_t i = 0; i < MorphFX::kParameterCount; ++i) {
        const MorphFX::ParameterId id = static_cast<MorphFX::ParameterId>(i);
        const MorphFX::ParameterInfo* info = MorphFX::getParameterInfo(id);
        CHECK(info != nullptr);
        CHECK_NEAR(config.get(id), info->defaultValue, 1e-6f);
    }

    // Unknown ids are rejected, and values are clamped on the way in.
    CHECK(!config.set(static_cast<MorphFX::ParameterId>(999), 1.0f));
    CHECK(config.set(MorphFX::ParameterId::DelayTimeAMs, 5000.0f));
    CHECK_NEAR(config.get(MorphFX::ParameterId::DelayTimeAMs), 2000.0f, 1e-6f);
    CHECK(config.set(MorphFX::ParameterId::DelayTimeAMs, -50.0f));
    CHECK_NEAR(config.get(MorphFX::ParameterId::DelayTimeAMs), 0.0f, 1e-6f);
    CHECK(config.set(MorphFX::ParameterId::FilterCutoffHz,
                     std::numeric_limits<float>::quiet_NaN()));
    CHECK_NEAR(config.get(MorphFX::ParameterId::FilterCutoffHz), 1000.0f, 1e-6f);

    // Two configurations hold independent values.
    MorphFX::MorphConfiguration other;
    config.set(MorphFX::ParameterId::DelayTimeBMs, 123.0f);
    CHECK_NEAR(other.get(MorphFX::ParameterId::DelayTimeBMs), 0.0f, 1e-6f);

    // Snapshot from a live engine and restore into a second one.
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 2));
    engine.setDelayTimeA(123.0f);
    engine.setFilterCutoff(5000.0f);
    engine.setFeedbackA(0.4f);

    MorphFX::MorphConfiguration captured;
    captured.captureFrom(engine);
    CHECK_NEAR(captured.get(MorphFX::ParameterId::DelayTimeAMs), 123.0f, 1e-4f);
    CHECK_NEAR(captured.get(MorphFX::ParameterId::FilterCutoffHz), 5000.0f, 1e-3f);
    CHECK_NEAR(captured.get(MorphFX::ParameterId::FeedbackA), 0.4f, 1e-6f);

    MorphFX::CoreEngine restored;
    CHECK(restored.create(kSampleRate, kBlockSize, 2));
    captured.applyTo(restored);
    CHECK_NEAR(restored.getDelayTimeA(), 123.0f, 1e-4f);
    CHECK_NEAR(restored.getFilterCutoff(), 5000.0f, 1e-3f);
    CHECK_NEAR(restored.getFeedbackA(), 0.4f, 1e-6f);

    std::cout << "[PASS] morph: configuration defaults, clamping and snapshot "
                 "round-trip\n";
}

void test_parameter_interpolation_policies() {
    using MorphFX::ParameterId;

    // Linear policies interpolate the arithmetic mean at the midpoint.
    CHECK_NEAR(MorphFX::interpolateParameter(ParameterId::DelayTimeAMs, 100.0f, 300.0f, 0.5f),
               200.0f, 1e-4f);
    CHECK_NEAR(MorphFX::interpolateParameter(ParameterId::FeedbackA, -0.5f, 0.5f, 0.5f), 0.0f,
               1e-6f);

    // Logarithmic policies interpolate the geometric mean.
    CHECK_NEAR(
        MorphFX::interpolateParameter(ParameterId::FilterCutoffHz, 1000.0f, 16000.0f, 0.5f),
        4000.0f, 1e-2f);
    CHECK_NEAR(MorphFX::interpolateParameter(ParameterId::LfoFrequencyHz, 1.0f, 16.0f, 0.5f),
               4.0f, 1e-5f);

    // A zero endpoint cannot be a ratio, so the policy falls back to linear.
    CHECK_NEAR(MorphFX::interpolateParameter(ParameterId::DelayTimeAMs, 0.0f, 200.0f, 0.5f),
               100.0f, 1e-4f);

    // Endpoints are exact for every morphable parameter, even past the range.
    for (std::uint32_t i = 0; i < MorphFX::kParameterCount; ++i) {
        const ParameterId id = static_cast<ParameterId>(i);
        const MorphFX::ParameterInfo* info = MorphFX::getParameterInfo(id);
        CHECK(info != nullptr);
        if (info->interpolation == MorphFX::InterpolationPolicy::None) {
            continue;
        }
        const float from = info->minValue;
        const float to = info->maxValue;
        CHECK(MorphFX::interpolateParameter(id, from, to, 0.0f) == from);
        CHECK(MorphFX::interpolateParameter(id, from, to, 1.0f) == to);
        CHECK(MorphFX::interpolateParameter(id, from, to, -0.5f) == from);
        CHECK(MorphFX::interpolateParameter(id, from, to, 1.5f) == to);
        // Intermediate values stay inside the endpoint bracket.
        const float mid = MorphFX::interpolateParameter(id, from, to, 0.5f);
        CHECK(mid >= from && mid <= to);
    }

    // A stepped parameter takes the nearer endpoint: a morph between two destinations
    // cannot average them into a third behaviour.
    CHECK(MorphFX::interpolateParameter(ParameterId::EnvelopeDestination, 0.0f, 7.0f, 0.49f) ==
          0.0f);
    CHECK(MorphFX::interpolateParameter(ParameterId::EnvelopeDestination, 0.0f, 7.0f, 0.5f) ==
          7.0f);
    CHECK(MorphFX::interpolateParameter(ParameterId::EnvelopeDestination, 6.0f, 2.0f, 0.2f) ==
          6.0f);

    // Controller-owned parameters are never interpolated by an A/B morph.
    CHECK(MorphFX::interpolateParameter(ParameterId::MorphPosition, 0.2f, 0.8f, 0.5f) == 0.2f);
    CHECK(MorphFX::interpolateParameter(ParameterId::MorphCurve, 0.2f, 0.8f, 0.5f) == 0.2f);
    CHECK(MorphFX::interpolateParameter(ParameterId::MorphDurationMs, 100.0f, 900.0f, 0.5f) ==
          100.0f);

    std::cout << "[PASS] morph: linear and logarithmic policies, exact endpoints, "
                 "controller parameters untouched\n";
}

void test_morph_curve_shaping() {
    using MorphFX::applyMorphCurve;

    // The endpoints hold for every curve, so a finished morph is exact.
    for (float curve : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        CHECK_NEAR(applyMorphCurve(0.0f, curve), 0.0f, 1e-7f);
        CHECK_NEAR(applyMorphCurve(1.0f, curve), 1.0f, 1e-7f);
    }

    // 0.5 is the straight line.
    CHECK_NEAR(applyMorphCurve(0.5f, 0.5f), 0.5f, 1e-6f);
    CHECK_NEAR(applyMorphCurve(0.25f, 0.5f), 0.25f, 1e-6f);

    // Below 0.5 the ramp lags (ease-in), above it leads (ease-out).
    CHECK(applyMorphCurve(0.5f, 0.0f) < 0.1f);
    CHECK(applyMorphCurve(0.5f, 1.0f) > 0.9f);

    // Every curve is monotonic and stays inside 0..1.
    for (float curve : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        float previous = -1.0f;
        for (int i = 0; i <= 100; ++i) {
            const float value = applyMorphCurve(static_cast<float>(i) / 100.0f, curve);
            CHECK(value >= previous - 1e-6f);
            CHECK(value >= 0.0f && value <= 1.0f);
            previous = value;
        }
    }

    // The control is clamped rather than extrapolated.
    CHECK_NEAR(applyMorphCurve(0.5f, -1.0f), applyMorphCurve(0.5f, 0.0f), 1e-7f);
    CHECK_NEAR(applyMorphCurve(0.5f, 2.0f), applyMorphCurve(0.5f, 1.0f), 1e-7f);

    std::cout << "[PASS] morph: curve shaping is exact at the ends and monotonic "
                 "in between\n";
}

void test_morph_curve_families() {
    using MorphFX::applyMorphCurve;
    using MorphFX::MorphCurveFamily;

    // Family 0 is the power law exactly: every project that existed before the family control
    // reads its curve value through this path, so a difference here would move a render that
    // was never asked to change.
    bool powerIsUnchanged = true;
    for (float curve : {0.0f, 0.1f, 0.25f, 0.5f, 0.75f, 0.9f, 1.0f}) {
        for (int i = 0; i <= 100; ++i) {
            const float t = static_cast<float>(i) / 100.0f;
            powerIsUnchanged = powerIsUnchanged &&
                               applyMorphCurve(t, curve, MorphCurveFamily::Power) ==
                                   applyMorphCurve(t, curve);
        }
    }
    CHECK(powerIsUnchanged);

    // The table says the family is controller-owned and defaults to the power law, which is
    // what leaves every existing patch unchanged.
    const MorphFX::ParameterInfo* const familyInfo =
        MorphFX::getParameterInfo(MorphFX::ParameterId::MorphCurveType);
    CHECK(familyInfo != nullptr);
    CHECK(familyInfo->interpolation == MorphFX::InterpolationPolicy::None);
    CHECK(familyInfo->defaultValue == 0.0f);

    // Endpoints are exact in both families, so a finished morph lands on the configured value.
    for (const MorphCurveFamily family : {MorphCurveFamily::Power, MorphCurveFamily::Smooth}) {
        for (float curve : {0.0f, 0.5f, 1.0f}) {
            CHECK(applyMorphCurve(0.0f, curve, family) == 0.0f);
            CHECK(applyMorphCurve(1.0f, curve, family) == 1.0f);
        }
    }

    // Choosing Smooth at the default curve is a real S: p = 2, so a quarter of the travel is a
    // tenth of the way and three quarters are nine tenths. Power at the same 0.5 stays exactly
    // linear, so the chooser changes the shape on its own instead of waiting for the curve to
    // be moved too.
    CHECK_NEAR(applyMorphCurve(0.25f, 0.5f, MorphCurveFamily::Smooth), 0.1f, 1e-6f);
    CHECK_NEAR(applyMorphCurve(0.75f, 0.5f, MorphCurveFamily::Smooth), 0.9f, 1e-6f);
    CHECK_NEAR(applyMorphCurve(0.25f, 0.5f, MorphCurveFamily::Power), 0.25f, 1e-6f);

    // The control still sets the strength, and 0.5 is its mildest setting: at a quarter of the
    // travel, bending the curve further from the middle moves the shaped position further.
    CHECK(applyMorphCurve(0.25f, 0.0f, MorphCurveFamily::Smooth) <
          applyMorphCurve(0.25f, 0.25f, MorphCurveFamily::Smooth));
    CHECK(applyMorphCurve(0.25f, 0.25f, MorphCurveFamily::Smooth) <
          applyMorphCurve(0.25f, 0.5f, MorphCurveFamily::Smooth));

    // The S is symmetric and slow at both ends: f(t) + f(1 - t) = 1 for every strength, which
    // the power law's one-ended skew cannot report, and half way is always half way.
    bool symmetric = true;
    bool slowAtBothEnds = true;
    for (float curve : {0.0f, 0.25f, 0.5f, 1.0f}) {
        for (int i = 0; i <= 50; ++i) {
            const float t = static_cast<float>(i) / 100.0f;
            const float forward = applyMorphCurve(t, curve, MorphCurveFamily::Smooth);
            const float mirrored = applyMorphCurve(1.0f - t, curve, MorphCurveFamily::Smooth);
            symmetric = symmetric && std::fabs(forward + mirrored - 1.0f) < 1e-5f;
        }
        CHECK_NEAR(applyMorphCurve(0.5f, curve, MorphCurveFamily::Smooth), 0.5f, 1e-6f);
        // One percent of the travel moves the shaped position by less than that percent, at
        // either end; the power law at curve 0 is steep at its far end and fails the same test.
        slowAtBothEnds =
            slowAtBothEnds &&
            applyMorphCurve(0.01f, curve, MorphCurveFamily::Smooth) < 0.01f &&
            applyMorphCurve(0.99f, curve, MorphCurveFamily::Smooth) > 0.99f;
    }
    CHECK(symmetric);
    CHECK(slowAtBothEnds);
    // The shape the set earns its place on: the power law leaves slowly and arrives fast, so
    // it cannot be slow at both ends for the same control value.
    CHECK(applyMorphCurve(0.99f, 0.0f, MorphCurveFamily::Power) < 0.99f);

    // Both families are monotonic and inside 0..1 for every strength.
    bool monotonic = true;
    for (const MorphCurveFamily family : {MorphCurveFamily::Power, MorphCurveFamily::Smooth}) {
        for (float curve : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
            float previous = -1.0f;
            for (int i = 0; i <= 100; ++i) {
                const float value =
                    applyMorphCurve(static_cast<float>(i) / 100.0f, curve, family);
                monotonic =
                    monotonic && value >= previous - 1e-6f && value >= 0.0f && value <= 1.0f;
                previous = value;
            }
        }
    }
    CHECK(monotonic);

    // A family value is a choice: rounded, clamped, and Power for anything unknown.
    using MorphFX::morphCurveFamilyFromValue;
    CHECK(morphCurveFamilyFromValue(0.0f) == MorphCurveFamily::Power);
    CHECK(morphCurveFamilyFromValue(0.24f) == MorphCurveFamily::Power);
    CHECK(morphCurveFamilyFromValue(0.5f) == MorphCurveFamily::Smooth);
    CHECK(morphCurveFamilyFromValue(1.0f) == MorphCurveFamily::Smooth);
    CHECK(morphCurveFamilyFromValue(7.0f) == MorphCurveFamily::Smooth);
    CHECK(morphCurveFamilyFromValue(-1.0f) == MorphCurveFamily::Power);
    CHECK(morphCurveFamilyFromValue(std::numeric_limits<float>::quiet_NaN()) ==
          MorphCurveFamily::Power);

    std::cout << "[PASS] morph: family 0 is the power law unchanged, the S is symmetric and "
                 "slow at both ends, and a family value rounds to a choice\n";
}

void test_morph_family_comes_from_the_parameter() {
    using MorphFX::ParameterId;

    // At curve 0 the power law has travelled 0.75^4 = 0.316 of the way while the S at the same
    // strength has travelled 0.988, so the one family parameter decides which shape the same
    // curve value names.
    const auto delayAtThreeQuarters = [](float family, float curve) {
        MorphFX::CoreEngine engine;
        CHECK(engine.create(kSampleRate, kBlockSize, 1));
        engine.setParameter(ParameterId::MorphDurationMs, 1000.0f);
        engine.setParameter(ParameterId::MorphCurve, curve);
        engine.setParameter(ParameterId::MorphCurveType, family);

        MorphFX::MorphConfiguration a;
        MorphFX::MorphConfiguration b;
        a.set(ParameterId::DelayTimeAMs, 0.0f);
        b.set(ParameterId::DelayTimeAMs, 1000.0f);
        MorphFX::MorphController morph;
        morph.setConfigA(a);
        morph.setConfigB(b);
        morph.setPosition(engine, 0.0f);
        morph.morphToB(engine);
        morph.advance(engine, 36000); // three quarters of the 48000 frames the move takes
        return engine.getParameter(ParameterId::DelayTimeAMs);
    };

    const float power = delayAtThreeQuarters(0.0f, 0.0f);
    const float smooth = delayAtThreeQuarters(1.0f, 0.0f);
    CHECK_NEAR(power, 316.4f, 1.0f);
    CHECK_NEAR(smooth, 987.8f, 1.0f);
    CHECK(smooth > power + 500.0f);

    // The choice also tells at the curve's default, where the power law is the straight line:
    // three quarters of the travel is 750 ms of the 1000 ms move, while the default S has
    // already reached 900 ms.
    const float powerDefault = delayAtThreeQuarters(0.0f, 0.5f);
    const float smoothDefault = delayAtThreeQuarters(1.0f, 0.5f);
    CHECK_NEAR(powerDefault, 750.0f, 0.5f);
    CHECK_NEAR(smoothDefault, 900.0f, 0.5f);
    CHECK(smoothDefault > powerDefault + 100.0f);

    // The controller reads the family and never writes it, like the curve it refines.
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setParameter(ParameterId::MorphCurveType, 1.0f);
    MorphFX::MorphController morph;
    morph.setPosition(engine, 0.75f);
    CHECK_NEAR(engine.getParameter(ParameterId::MorphCurveType), 1.0f, 1e-7f);

    std::cout << "[PASS] morph: the curve family parameter selects the shape (" << power
              << " ms power, " << smooth << " ms smooth at three quarters, " << powerDefault
              << " ms against " << smoothDefault << " ms at the default curve)\n";
}

void test_manual_morph() {
    using MorphFX::ParameterId;

    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setParameter(ParameterId::MorphCurve, 0.5f);

    MorphFX::MorphController morph;
    MorphFX::MorphConfiguration a;
    MorphFX::MorphConfiguration b;
    a.set(ParameterId::DelayTimeAMs, 20.0f);
    b.set(ParameterId::DelayTimeAMs, 120.0f);
    a.set(ParameterId::FilterCutoffHz, 1000.0f);
    b.set(ParameterId::FilterCutoffHz, 16000.0f);
    morph.setConfigA(a);
    morph.setConfigB(b);

    morph.setPosition(engine, 0.0f);
    CHECK(!morph.isMorphing());
    CHECK(engine.getParameter(ParameterId::DelayTimeAMs) == 20.0f);
    CHECK(engine.getParameter(ParameterId::FilterCutoffHz) == 1000.0f);

    morph.setPosition(engine, 0.5f);
    CHECK_NEAR(engine.getParameter(ParameterId::DelayTimeAMs), 70.0f, 1e-4f);
    // Geometric mean of 1 kHz and 16 kHz.
    CHECK_NEAR(engine.getParameter(ParameterId::FilterCutoffHz), 4000.0f, 1e-2f);

    morph.setPosition(engine, 1.0f);
    CHECK(engine.getParameter(ParameterId::DelayTimeAMs) == 120.0f);
    CHECK(engine.getParameter(ParameterId::FilterCutoffHz) == 16000.0f);
    CHECK_NEAR(engine.getParameter(ParameterId::MorphPosition), 1.0f, 1e-7f);

    // Out-of-range positions are clamped.
    morph.setPosition(engine, 2.0f);
    CHECK_NEAR(morph.getPosition(), 1.0f, 1e-7f);

    // The controller publishes the position but does not adopt its own controls
    // as program values.
    CHECK_NEAR(engine.getParameter(ParameterId::MorphCurve), 0.5f, 1e-6f);
    CHECK_NEAR(engine.getParameter(ParameterId::MorphDurationMs), 1000.0f, 1e-3f);

    std::cout << "[PASS] morph: manual position interpolates A/B with per-parameter "
                 "policy\n";
}

void test_timed_morph_a_to_b_and_back() {
    using MorphFX::ParameterId;

    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setParameter(ParameterId::MorphDurationMs, 500.0f);
    engine.setParameter(ParameterId::MorphCurve, 0.5f);

    const ProgramPair pair;
    MorphFX::MorphController morph;
    morph.setConfigA(pair.a);
    morph.setConfigB(pair.b);
    morph.setPosition(engine, 0.0f);

    morph.morphToB(engine);
    CHECK(morph.isMorphing());
    CHECK_NEAR(morph.getTarget(), 1.0f, 1e-7f);

    // 500 ms at 48 kHz is 24000 frames; half of it is 12000 frames.
    const int halfBlocks = 12000 / kBlockSize; // 46 blocks = 11776 frames
    for (int i = 0; i < halfBlocks; ++i) {
        morph.advance(engine, kBlockSize);
    }
    CHECK_NEAR(morph.getPosition(), 0.5f, 0.01f);
    CHECK_NEAR(engine.getParameter(ParameterId::DelayTimeAMs), 110.0f, 3.0f);

    finishMorph(morph, engine);
    CHECK_NEAR(morph.getPosition(), 1.0f, 1e-7f);
    CHECK(!morph.isMorphing());
    // Endpoints land exactly on the configured values.
    CHECK(engine.getParameter(ParameterId::DelayTimeAMs) == 210.0f);
    CHECK(engine.getParameter(ParameterId::FilterCutoffHz) == 20000.0f);
    CHECK(engine.getParameter(ParameterId::FeedbackA) == 0.7f);

    // And back to A.
    morph.morphToA(engine);
    CHECK(morph.isMorphing());
    finishMorph(morph, engine);
    CHECK_NEAR(morph.getPosition(), 0.0f, 1e-7f);
    CHECK(engine.getParameter(ParameterId::DelayTimeAMs) == 10.0f);
    CHECK(engine.getParameter(ParameterId::FilterCutoffHz) == 200.0f);
    CHECK(engine.getParameter(ParameterId::FeedbackA) == 0.1f);

    // Overshooting the remaining distance snaps to the target, not past it.
    morph.setPosition(engine, 0.98f);
    morph.morphToB(engine);
    morph.advance(engine, kSampleRate); // one second: far more than 500 ms
    CHECK_NEAR(morph.getPosition(), 1.0f, 1e-7f);
    CHECK(!morph.isMorphing());

    std::cout << "[PASS] morph: timed A-to-B and B-to-A reach the exact endpoints\n";
}

void test_morph_reversal_and_retrigger() {
    using MorphFX::ParameterId;

    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setParameter(ParameterId::MorphDurationMs, 1000.0f);
    engine.setParameter(ParameterId::MorphCurve, 0.5f);

    const ProgramPair pair;
    MorphFX::MorphController morph;
    morph.setConfigA(pair.a);
    morph.setConfigB(pair.b);
    morph.setPosition(engine, 0.0f);

    morph.morphToB(engine);
    // 1000 ms at 48 kHz is 48000 frames; 19200 frames is 0.4.
    const int blocksToForty = 19200 / kBlockSize; // 75 blocks, exact
    for (int i = 0; i < blocksToForty; ++i) {
        morph.advance(engine, kBlockSize);
    }
    const float beforeReverse = morph.getPosition();
    CHECK_NEAR(beforeReverse, 0.4f, 1e-4f);

    // Reversal changes direction without moving the position.
    morph.reverse(engine);
    CHECK(morph.isMorphing());
    CHECK_NEAR(morph.getTarget(), 0.0f, 1e-7f);
    CHECK_NEAR(morph.getPosition(), beforeReverse, 1e-7f);

    float previous = beforeReverse;
    bool monotonic = true;
    for (int i = 0; i < 10; ++i) {
        morph.advance(engine, kBlockSize);
        monotonic = monotonic && (morph.getPosition() <= previous + 1e-7f);
        previous = morph.getPosition();
    }
    CHECK(monotonic);

    // Retrigger: a new target mid-move continues from the current position.
    const float beforeRetarget = morph.getPosition();
    morph.morphTo(engine, 0.7f);
    CHECK_NEAR(morph.getPosition(), beforeRetarget, 1e-7f);
    CHECK_NEAR(morph.getTarget(), 0.7f, 1e-7f);
    CHECK(morph.isMorphing());

    finishMorph(morph, engine);
    CHECK_NEAR(morph.getPosition(), 0.7f, 1e-7f);
    CHECK_NEAR(engine.getParameter(ParameterId::DelayTimeAMs), 150.0f, 1e-3f);

    // The same sequence run again gives the same result (deterministic).
    MorphFX::CoreEngine replayEngine;
    CHECK(replayEngine.create(kSampleRate, kBlockSize, 1));
    replayEngine.setParameter(ParameterId::MorphDurationMs, 1000.0f);
    replayEngine.setParameter(ParameterId::MorphCurve, 0.5f);
    MorphFX::MorphController replay;
    replay.setConfigA(pair.a);
    replay.setConfigB(pair.b);
    replay.setPosition(replayEngine, 0.0f);
    replay.morphToB(replayEngine);
    for (int i = 0; i < blocksToForty; ++i) {
        replay.advance(replayEngine, kBlockSize);
    }
    replay.reverse(replayEngine);
    for (int i = 0; i < 10; ++i) {
        replay.advance(replayEngine, kBlockSize);
    }
    replay.morphTo(replayEngine, 0.7f);
    finishMorph(replay, replayEngine);
    CHECK(replay.getPosition() == morph.getPosition());

    std::cout << "[PASS] morph: reversal and retrigger continue without a jump, "
                 "and replay identically\n";
}

void test_morph_adopts_external_position_writes() {
    using MorphFX::ParameterId;

    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setParameter(ParameterId::MorphDurationMs, 1000.0f);
    engine.setParameter(ParameterId::MorphCurve, 0.5f);

    const ProgramPair pair;
    MorphFX::MorphController morph;
    morph.setConfigA(pair.a);
    morph.setConfigB(pair.b);
    morph.setPosition(engine, 0.0f);

    // Publishing our own position must not look like an external write.
    for (int i = 0; i < 4; ++i) {
        morph.advance(engine, kBlockSize);
    }
    CHECK_NEAR(morph.getPosition(), 0.0f, 1e-7f);
    CHECK(!morph.isMorphing());

    // A host or automation write to morphPosition is a manual move: 0.75 of the
    // way from the 10 ms A delay to the 210 ms B delay is 160 ms.
    CHECK(engine.setParameter(ParameterId::MorphPosition, 0.75f));
    morph.advance(engine, kBlockSize);

    CHECK_NEAR(morph.getPosition(), 0.75f, 1e-7f);
    CHECK_NEAR(morph.getTarget(), 0.75f, 1e-7f);
    CHECK(!morph.isMorphing());
    CHECK_NEAR(engine.getParameter(ParameterId::MorphPosition), 0.75f, 1e-7f);
    CHECK_NEAR(engine.getParameter(ParameterId::DelayTimeAMs), 160.0f, 1e-4f);

    // The adopted position is held, and our own publish does not retrigger it.
    for (int i = 0; i < 4; ++i) {
        morph.advance(engine, kBlockSize);
    }
    CHECK_NEAR(morph.getPosition(), 0.75f, 1e-7f);

    // An external write during a timed morph stops the timed move and takes
    // over, rather than the controller overwriting it on the next block.
    morph.morphToB(engine);
    CHECK(morph.isMorphing());
    const int blocks = 20; // 5120 of the 48000 frames the 1000 ms move takes
    for (int i = 0; i < blocks; ++i) {
        morph.advance(engine, kBlockSize);
    }
    const float timedPosition =
        0.75f + static_cast<float>(blocks * kBlockSize) / 48000.0f;
    CHECK_NEAR(morph.getPosition(), timedPosition, 1e-4f);

    engine.setParameter(ParameterId::MorphPosition, 0.25f);
    morph.advance(engine, kBlockSize);
    CHECK_NEAR(morph.getPosition(), 0.25f, 1e-7f);
    CHECK_NEAR(morph.getTarget(), 0.25f, 1e-7f);
    CHECK(!morph.isMorphing());
    CHECK_NEAR(engine.getParameter(ParameterId::DelayTimeAMs), 60.0f, 1e-4f);

    // The interrupted move is not resumed afterwards.
    for (int i = 0; i < 50; ++i) {
        morph.advance(engine, kBlockSize);
    }
    CHECK_NEAR(morph.getPosition(), 0.25f, 1e-7f);
    CHECK_NEAR(engine.getParameter(ParameterId::MorphPosition), 0.25f, 1e-7f);

    std::cout << "[PASS] morph: external morphPosition writes are adopted as the "
                 "manual position\n";
}

void test_morph_curve_comes_from_the_parameter() {
    using MorphFX::ParameterId;

    const ProgramPair pair;

    // Half way through the same duration, the curve control decides how far the
    // program values have travelled.
    const auto delayAtHalf = [&pair](float curve) {
        MorphFX::CoreEngine engine;
        engine.create(kSampleRate, kBlockSize, 1);
        engine.setParameter(ParameterId::MorphDurationMs, 500.0f);
        engine.setParameter(ParameterId::MorphCurve, curve);

        MorphFX::MorphController morph;
        morph.setConfigA(pair.a);
        morph.setConfigB(pair.b);
        morph.setPosition(engine, 0.0f);
        morph.morphToB(engine);
        morph.advance(engine, 12000); // exactly half of 24000 frames
        return engine.getParameter(ParameterId::DelayTimeAMs);
    };

    const float linear = delayAtHalf(0.5f);
    const float easeIn = delayAtHalf(0.0f);
    const float easeOut = delayAtHalf(1.0f);

    CHECK_NEAR(linear, 110.0f, 0.01f);
    CHECK(easeIn < linear - 50.0f);
    CHECK(easeOut > linear + 50.0f);

    std::cout << "[PASS] morph: curve control shapes the ramp (ease-in " << easeIn
              << " ms, linear " << linear << " ms, ease-out " << easeOut << " ms)\n";
}

void test_morph_advance_makes_no_allocations() {
    using MorphFX::ParameterId;

    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 2));
    engine.setParameter(ParameterId::MorphDurationMs, 2000.0f);

    const ProgramPair pair;
    MorphFX::MorphController morph;
    morph.setConfigA(pair.a);
    morph.setConfigB(pair.b);
    morph.setPosition(engine, 0.0f);
    morph.morphToB(engine);

    test::beginAllocationProbe();
    for (int i = 0; i < 128; ++i) {
        morph.advance(engine, kBlockSize);
    }
    const std::size_t allocations = test::endAllocationProbe();

    CHECK(allocations == 0);
    std::cout << "[PASS] morph: advance() made " << allocations
              << " allocations over 128 blocks\n";
}

void test_morph_endpoints_reach_the_audio_path() {
    using MorphFX::ParameterId;

    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setParameter(ParameterId::MorphDurationMs, 100.0f);

    const ProgramPair pair;
    MorphFX::MorphController morph;
    morph.setConfigA(pair.a);
    morph.setConfigB(pair.b);
    morph.setPosition(engine, 0.0f);

    morph.morphToB(engine);
    finishMorph(morph, engine);
    CHECK(engine.getParameter(ParameterId::DelayTimeAMs) == 210.0f);

    std::vector<float> input(kBlockSize, 0.0f);
    std::vector<float> output(kBlockSize, 0.0f);
    for (int block = 0; block < 8; ++block) { // 2048 frames = 42 ms at 48 kHz
        engine.process(input.data(), output.data(), kBlockSize);
    }

    CHECK_NEAR(engine.getSmoothedParameter(ParameterId::DelayTimeAMs), 210.0f, 1e-2f);
    CHECK_NEAR(engine.getSmoothedParameter(ParameterId::FilterCutoffHz), 20000.0f, 1.0f);

    std::cout << "[PASS] morph: completed morph reaches the smoothed audio values\n";
}
