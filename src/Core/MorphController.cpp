#include "MorphController.h"

#include "CoreEngine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace MorphFX {

namespace {

constexpr float kCurveMin = 0.0f;
constexpr float kCurveMax = 1.0f;
constexpr float kCurveLinear = 0.5f;
// Exponent spread at the ends of the curve control: 4 at 0 and at 1.
constexpr float kCurveExponentSpread = 6.0f;
// The Smooth family's exponent at the middle of the control and at its ends. The middle is a
// real S rather than a straight line, because choosing the family has to change the shape by
// itself; the ends keep the strength the power law reaches there.
constexpr float kSmoothMinExponent = 2.0f;
constexpr float kSmoothMaxExponent = 1.0f + kCurveLinear * kCurveExponentSpread;

} // namespace

float applyMorphCurve(float t, float curve) {
    const float position = std::clamp(t, 0.0f, 1.0f);
    // Endpoints are exact regardless of curve or rounding.
    if (position <= 0.0f || position >= 1.0f) {
        return position;
    }
    const float shape = std::clamp(curve, kCurveMin, kCurveMax);
    if (shape == kCurveLinear) {
        return position;
    }
    if (shape < kCurveLinear) {
        const float exponent = 1.0f + (kCurveLinear - shape) * kCurveExponentSpread;
        return std::pow(position, exponent);
    }
    const float exponent = 1.0f + (shape - kCurveLinear) * kCurveExponentSpread;
    return 1.0f - std::pow(1.0f - position, exponent);
}

MorphCurveFamily morphCurveFamilyFromValue(float value) {
    if (!std::isfinite(value)) {
        return MorphCurveFamily::Power;
    }
    // Rounded rather than truncated, so a value halfway to the S reads as the S, then clamped
    // into the enum: an out-of-range value is the nearest family, not a silent wrap, and the
    // bound comes from the enum so a third family only has to be added there.
    const int index = static_cast<int>(std::lround(value));
    const int last = static_cast<int>(MorphCurveFamily::Count) - 1;
    return static_cast<MorphCurveFamily>(std::clamp(index, 0, last));
}

namespace {

/// One endpoint of a pair glide: `to`, with every value that takes part in the morph moved
/// `amount` of the way from `from`. A parameter the engine does not interpolate keeps the
/// destination's value, and the matrix travels like the values beside it.
MorphConfiguration blendedConfig(const MorphConfiguration& from, const MorphConfiguration& to,
                                 float amount) {
    MorphConfiguration blended = to;
    for (std::uint32_t i = 0; i < kParameterCount; ++i) {
        const ParameterId id = static_cast<ParameterId>(i);
        const ParameterInfo* info = getParameterInfo(id);
        if (info == nullptr || info->interpolation == InterpolationPolicy::None) {
            continue;
        }
        blended.values[i] = interpolateParameter(id, from.values[i], to.values[i], amount);
    }
    blended.matrix = interpolateMatrices(from.matrix, to.matrix, amount);
    return blended;
}

} // namespace

float applyMorphCurve(float t, float curve, MorphCurveFamily family) {
    if (family != MorphCurveFamily::Smooth) {
        return applyMorphCurve(t, curve);
    }

    const float position = std::clamp(t, 0.0f, 1.0f);
    // Endpoints are exact regardless of curve or rounding, as in the power law.
    if (position <= 0.0f || position >= 1.0f) {
        return position;
    }
    // The control still means "how hard the curve bends", but this family never passes through
    // the straight line: the default 0.5 is already an S, or the chooser would do nothing until
    // the curve was moved as well. A linear ramp is the power family at 0.5.
    const float strength = std::clamp(curve, kCurveMin, kCurveMax);
    const float bend = std::fabs(strength - kCurveLinear) / kCurveLinear; // 0 at 0.5, 1 at the ends
    const float exponent = kSmoothMinExponent + (kSmoothMaxExponent - kSmoothMinExponent) * bend;
    // A symmetric slow-fast-slow curve: f(t) + f(1 - t) = 1 for every strength, and the slope
    // is zero at both ends rather than at one, which is the shape a power law cannot make.
    const float rising = std::pow(position, exponent);
    const float falling = std::pow(1.0f - position, exponent);
    return rising / (rising + falling);
}

void MorphController::apply(CoreEngine& engine) {
    publish(engine);
}

void MorphController::publish(CoreEngine& engine) {
    const float curve = engine.getParameter(ParameterId::MorphCurve);
    const MorphCurveFamily family = morphCurveFamilyFromValue(
        engine.getParameter(ParameterId::MorphCurveType));
    // What sounds is the previewed end while one is held, and the pair's position otherwise:
    // the preview is published, never written back, so releasing it needs no memory.
    const float sounding = soundingPosition();
    const float shaped = applyMorphCurve(sounding, curve, family);

    // A pair glide moves the endpoints themselves: what they play travels from the pair that
    // was sounding to the one now held, and Position is still what selects between them. With
    // no glide the pair is published as it stands, so neither configuration is copied.
    std::optional<MorphConfiguration> glidedA;
    std::optional<MorphConfiguration> glidedB;
    if (m_pairGliding) {
        const float amount = applyMorphCurve(m_pairProgress, curve, family);
        glidedA = blendedConfig(m_glideFromA, m_configA, amount);
        glidedB = blendedConfig(m_glideFromB, m_configB, amount);
    }
    const MorphConfiguration& glideA = glidedA ? *glidedA : m_configA;
    const MorphConfiguration& glideB = glidedB ? *glidedB : m_configB;

    for (std::uint32_t i = 0; i < kParameterCount; ++i) {
        const ParameterId id = static_cast<ParameterId>(i);
        const ParameterInfo* info = getParameterInfo(id);
        if (info == nullptr || info->interpolation == InterpolationPolicy::None) {
            continue;
        }
        engine.setParameter(
            id, interpolateParameter(id, glideA.values[i], glideB.values[i], shaped));
    }

    // The matrix travels the same way as the parameters: each cell's weight is interpolated
    // from the two ends, so a cell that exists only at B fades in over the transition rather
    // than switching on. Every cell is written, zeros included, which is what clears one the
    // morph has moved away from.
    const MatrixGrid grid = interpolateMatrices(glideA.matrix, glideB.matrix, shaped);
    for (std::uint32_t source = 0; source < kMatrixSourceCount; ++source) {
        for (std::uint32_t destination = 1; destination <= kMatrixDestinationCount;
             ++destination) {
            engine.setMatrixCell(source, destination, grid.get(source, destination));
        }
    }

    // The controller owns the position; it is published so hosts, meters and
    // state save can read where the morph actually is.
    publishPosition(engine);
}

void MorphController::publishPosition(CoreEngine& engine) {
    // Recording what we wrote is what makes the next external write detectable.
    const float sounding = soundingPosition();
    engine.setParameter(ParameterId::MorphPosition, sounding);
    m_publishedPosition = sounding;
}

void MorphController::setPreviewPosition(float position) {
    m_previewPosition = position < 0.0f ? -1.0f : std::clamp(position, 0.0f, 1.0f);
}

void MorphController::setPosition(CoreEngine& engine, float position) {
    m_position = std::clamp(position, 0.0f, 1.0f);
    m_target = m_position;
    m_morphing = false;
    apply(engine);
}

void MorphController::morphTo(CoreEngine& engine, float target) {
    m_target = std::clamp(target, 0.0f, 1.0f);
    m_morphing = (m_target != m_position);
    apply(engine);
}

void MorphController::morphToA(CoreEngine& engine) {
    morphTo(engine, 0.0f);
}

void MorphController::morphToB(CoreEngine& engine) {
    morphTo(engine, 1.0f);
}

void MorphController::reverse(CoreEngine& engine) {
    // Before a move starts the current position is the reference, so reversing
    // from a settled endpoint heads for the other one.
    const float reference = m_morphing ? m_target : m_position;
    m_target = (reference >= 0.5f) ? 0.0f : 1.0f;
    m_morphing = (m_target != m_position);
    apply(engine);
}

void MorphController::beginPairGlide(CoreEngine& engine) {
    if (m_pairGliding) {
        // A glide already under way: what is publishing now is the source of the new one, so
        // the destination change is continuous rather than a step back to the pair it left.
        const float curve = engine.getParameter(ParameterId::MorphCurve);
        const MorphCurveFamily family =
            morphCurveFamilyFromValue(engine.getParameter(ParameterId::MorphCurveType));
        const float amount = applyMorphCurve(m_pairProgress, curve, family);
        m_glideFromA = blendedConfig(m_glideFromA, m_configA, amount);
        m_glideFromB = blendedConfig(m_glideFromB, m_configB, amount);
    } else {
        m_glideFromA = m_configA;
        m_glideFromB = m_configB;
    }
    m_pairProgress = 0.0f;
    m_pairGliding = true;
}

void MorphController::cancelPairGlide() {
    m_pairGliding = false;
    m_pairProgress = 1.0f;
}

void MorphController::advance(CoreEngine& engine, int frames) {
    advancePosition(engine, frames);
    publish(engine);
}

void MorphController::advancePosition(CoreEngine& engine, int frames) {
    // A target that no longer matches what we published was written by someone
    // else. Adopt it as the manual position instead of overwriting it, and stop
    // any timed move: the external control is now driving.
    const float requested = engine.getParameter(ParameterId::MorphPosition);
    if (requested != m_publishedPosition) {
        m_position = std::clamp(requested, 0.0f, 1.0f);
        m_target = m_position;
        m_morphing = false;
    }

    if (frames > 0 && (m_morphing || m_pairGliding)) {
        const double sampleRate = static_cast<double>(std::max(engine.getSampleRate(), 1));
        // Milliseconds, or the beat length at the tempo in force (2.3). Resolved every block,
        // so a host's tempo change carries a move that is already under way.
        const double durationSamples =
            std::max(1.0, static_cast<double>(engine.morphDurationMs()) * 0.001 * sampleRate);
        const float step = static_cast<float>(static_cast<double>(frames) / durationSamples);

        if (m_morphing) {
            const float remaining = m_target - m_position;
            if (std::fabs(remaining) <= step) {
                m_position = m_target;
                m_morphing = false;
            } else {
                m_position += (remaining > 0.0f) ? step : -step;
            }
            m_position = std::clamp(m_position, 0.0f, 1.0f);
        }

        // A program glide takes the same Duration and the same per-block resolution.
        if (m_pairGliding) {
            m_pairProgress += step;
            if (m_pairProgress >= 1.0f) {
                m_pairProgress = 1.0f;
                m_pairGliding = false;
            }
        }
    }
}

} // namespace MorphFX
