#pragma once

namespace MorphFX {

/// @brief Pi in single precision.
/// MSVC does not expose the non-standard M_PI macro from <cmath> without
/// _USE_MATH_DEFINES, and it should not be relied on for portability.
inline constexpr float kPi = 3.14159265358979323846f;

} // namespace MorphFX
