#pragma once

#include "MorphConfiguration.h"

namespace MorphFX {

class CoreEngine;

/// @brief Shape a linear morph ramp.
///
/// @param t      linear position in 0..1 (clamped)
/// @param curve  0 = slow start (ease-in), 0.5 = linear, 1 = slow end (ease-out)
/// @return shaped position in 0..1; 0 and 1 map exactly to 0 and 1
///
/// The shape is a power curve whose exponent runs from 4 at curve 0 through 1 at
/// 0.5 to 4 on the mirrored side, so the control is continuous and monotonic.
float applyMorphCurve(float t, float curve);

/// @brief Owns A/B configurations and the morph position.
///
/// The controller does not process audio. It publishes parameter targets into a
/// CoreEngine, which applies its own smoothing, so a jump in position (or a
/// reversal) is a target change rather than a step in the audio signal.
///
/// Duration and curve are read from the engine's MorphDurationMs and MorphCurve
/// parameters, so host automation of those controls works without a second copy
/// of the state.
///
/// While the controller drives, the program parameters belong to it: every
/// advance() rewrites them from A, B and the position, so a direct host write to
/// one of them is replaced on the next block. Position, curve and duration are
/// the control surface; the program values are derived.
class MorphController {
public:
    MorphController() = default;

    const MorphConfiguration& getConfigA() const { return m_configA; }
    const MorphConfiguration& getConfigB() const { return m_configB; }
    void setConfigA(const MorphConfiguration& config) { m_configA = config; }
    void setConfigB(const MorphConfiguration& config) { m_configB = config; }

    /// Current position in 0..1 (0 = A, 1 = B).
    float getPosition() const { return m_position; }
    /// Position the controller is heading for; equals getPosition() when idle.
    float getTarget() const { return m_target; }
    bool isMorphing() const { return m_morphing; }

    /// @brief Publish the parameters for the current position.
    ///
    /// Idempotent, and needed after changing a configuration without moving.
    /// This only writes; an external write to the morph position is picked up by
    /// advance(), which is the per-block entry point.
    void apply(CoreEngine& engine);

    /// @brief Manual mode: set the position directly and stop any timed move.
    void setPosition(CoreEngine& engine, float position);

    /// @brief Timed mode: head for `target` at 1/duration per second.
    ///
    /// Called during an existing move it retargets without moving the current
    /// position, so reversal and retrigger are continuous.
    void morphTo(CoreEngine& engine, float target);

    void morphToA(CoreEngine& engine);
    void morphToB(CoreEngine& engine);

    /// @brief Timed mode toward the opposite end from where it is heading.
    /// The current position does not move, so the change of direction is
    /// continuous.
    void reverse(CoreEngine& engine);

    /// @brief Advance the morph by `frames` and publish the new parameters.
    ///
    /// Call once per audio block. Allocation-free.
    ///
    /// A morphPosition target that differs from the last value this controller
    /// published came from a host, automation or UI, and is adopted as the
    /// manual position: it stops any timed move and the morph follows it.
    void advance(CoreEngine& engine, int frames);

private:
    void publish(CoreEngine& engine);

    MorphConfiguration m_configA;
    MorphConfiguration m_configB;
    float m_position{0.0f};
    float m_target{0.0f};
    bool m_morphing{false};
    // Last position written to the engine, so an external write can be told
    // apart from our own publishing.
    float m_publishedPosition{0.0f};
};

} // namespace MorphFX
