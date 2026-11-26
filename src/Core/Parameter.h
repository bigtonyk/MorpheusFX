#pragma once

#include <cstdint>

namespace MorphFX {

/// @brief Stable parameter identifiers.
///
/// The numeric values are part of the public contract: they are written to
/// preset state, exposed over the C ABI and mapped by the plugin adapter, so an
/// existing value must never be renumbered. New parameters get the next unused
/// value and are appended before Count.
enum class ParameterId : std::uint32_t {
    DelayTimeAMs = 0,
    DelayTimeBMs = 1,
    FeedbackA = 2,
    FeedbackB = 3,
    CrossFeedback = 4,
    LfoFrequencyHz = 5,
    LfoDepthMs = 6,
    FilterCutoffHz = 7,
    FilterResonance = 8,
    MorphPosition = 9,
    MorphCurve = 10,
    MorphDurationMs = 11,
    // The Classic surface (Phase 3 task 3). Appended after the morph controls on
    // purpose: the six drive nothing yet, and their defaults are the values that
    // leave the patch sounding as it did before they existed.
    Mix = 12,
    ModFxLevel = 13,
    EchoFxLevel = 14,
    Envelope = 15,
    Lfo2FrequencyHz = 16,
    Lfo2DepthMs = 17,
    Count = 18
};

/// Number of addressable parameters (Count itself is not a parameter).
inline constexpr std::uint32_t kParameterCount =
    static_cast<std::uint32_t>(ParameterId::Count);

/// @brief How a parameter moves between two morph configurations.
enum class InterpolationPolicy : std::uint8_t {
    /// Owned by the morph controller, not an A/B program value. A morph must
    /// not write it.
    None = 0,
    /// Straight line between the endpoints.
    Linear = 1,
    /// Constant ratio between two positive endpoints (frequency, Q, time).
    Logarithmic = 2
};

/// @brief How a parameter's range is laid out across 0..1 for host automation and
///        state.
///
/// This is the mapping a host draws its automation curve in, so it decides how much
/// travel each part of the range gets. It is not the same question as how the morph
/// interpolates between two configurations, which is InterpolationPolicy.
enum class NormalisationCurve : std::uint8_t {
    /// Even steps of the parameter's unit across the travel.
    Linear = 0,
    /// Even steps of ratio, so every octave gets the same amount of travel and the
    /// midpoint is the geometric mean. Requires minValue > 0.
    Logarithmic = 1
};

/// @brief Static description of a parameter.
struct ParameterInfo {
    ParameterId id;
    const char* name;   ///< Stable machine-readable name, not a display string
    const char* unit;   ///< "ms", "Hz" or "" for a unitless value
    float minValue;
    float maxValue;
    float defaultValue;
    float smoothingMs;  ///< Ramp length applied by the engine; 0 = immediate
    InterpolationPolicy interpolation;
    NormalisationCurve normalisation;  ///< Layout of 0..1 for host and state
};

/// @return true for every id below Count
bool isValidParameterId(ParameterId id);

/// @return the description, or nullptr for an unknown id
const ParameterInfo* getParameterInfo(ParameterId id);

/// @brief Clamp a requested value into the parameter's range.
/// Non-finite requests fall back to the default so a NaN can never reach the
/// audio path.
float clampParameterValue(ParameterId id, float value);

/// @brief Map a value to 0..1 (clamped) for host automation and state.
float normaliseParameter(ParameterId id, float value);

/// @brief Map 0..1 back to the parameter's range (clamped).
float denormaliseParameter(ParameterId id, float normalised);

/// @brief Interpolate one parameter between two configuration values.
///
/// `position` is the shaped morph position in 0..1 and is clamped. The
/// endpoints are returned exactly, so a completed morph lands on the configured
/// value. Parameters with InterpolationPolicy::None return `from` unchanged.
float interpolateParameter(ParameterId id, float from, float to, float position);

} // namespace MorphFX
