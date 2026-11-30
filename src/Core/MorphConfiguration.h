#pragma once

#include "Matrix.h"
#include "Parameter.h"

#include <array>
#include <cstddef>

namespace MorphFX {

class CoreEngine;

/// @brief One complete parameter set, i.e. one end of an A/B morph.
///
/// A configuration is a value per stable ParameterId, so it survives parameter
/// additions and can be persisted by id. Values are clamped to the parameter's
/// range on the way in.
struct MorphConfiguration {
    std::array<float, static_cast<std::size_t>(kParameterCount)> values{};
    /// This end's matrix cells. Program data beside the parameter values: the morph
    /// interpolates them the same way, and nothing about them is a host parameter.
    MatrixGrid matrix{};

    /// Every parameter starts at its metadata default.
    MorphConfiguration();

    /// @brief Set one parameter, clamped to its range.
    /// @return false for an unknown id (nothing is changed)
    bool set(ParameterId id, float value);

    /// @return the stored value, or 0 for an unknown id
    float get(ParameterId id) const;

    /// @brief Snapshot every current target and matrix cell from an engine.
    void captureFrom(const CoreEngine& engine);

    /// @brief Write every stored value and matrix cell into an engine.
    /// Restoring also writes the controller-owned parameters, so a live
    /// MorphController adopts the restored position on its next advance().
    void applyTo(CoreEngine& engine) const;
};

} // namespace MorphFX
