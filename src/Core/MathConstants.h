#pragma once

namespace MorphFX {

/// @brief Pi in single precision.
/// MSVC does not expose the non-standard M_PI macro from <cmath> without
/// _USE_MATH_DEFINES, and it should not be relied on for portability.
inline constexpr float kPi = 3.14159265358979323846f;

/// @brief Pi in double precision, for long-running accumulators where the
/// single-precision constant would drift (the LFO phase, for example).
inline constexpr double kPiDouble = 3.141592653589793238462643383279502884;
inline constexpr double kTwoPiDouble = 2.0 * kPiDouble;

} // namespace MorphFX
