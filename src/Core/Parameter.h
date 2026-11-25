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
    Count = 11
};

/// Number of addressable parameters (Count itself is not a parameter).
inline constexpr std::uint32_t kParameterCount =
    static_cast<std::uint32_t>(ParameterId::Count);

/// @brief Static description of a parameter.
struct ParameterInfo {
    ParameterId id;
    const char* name;   ///< Stable machine-readable name, not a display string
    const char* unit;   ///< "ms", "Hz" or "" for a unitless value
    float minValue;
    float maxValue;
    float defaultValue;
    float smoothingMs;  ///< Ramp length applied by the engine; 0 = immediate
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

} // namespace MorphFX
