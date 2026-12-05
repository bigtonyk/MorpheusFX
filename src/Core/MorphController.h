#pragma once

#include "GraphTopology.h"
#include "MorphConfiguration.h"

#include <cstdint>

namespace MorphFX {

class CoreEngine;

/// @brief The families a morph curve can belong to (Phase 4 S9).
enum class MorphCurveFamily : std::uint8_t {
    /// A power skew: `t^p` leaving A and `1 - (1 - t)^p` arriving at B, with the exponent
    /// spread by the curve control. The family every patch before S9 used.
    Power = 0,
    /// A symmetric slow-fast-slow curve: `t^p / (t^p + (1 - t)^p)`. The curve control sets its
    /// strength, its default 0.5 already bending and either end bending hardest.
    Smooth = 1,
    Count = 2
};

/// @brief Round a MorphCurveType value to a family.
///
/// A family is a choice, not a fraction, so the value is rounded and clamped into the enum; a
/// non-finite value is Power - the family every patch before the control existed used.
MorphCurveFamily morphCurveFamilyFromValue(float value);

/// @brief Shape a linear morph ramp with a power skew.
///
/// @param t      linear position in 0..1 (clamped)
/// @param curve  0 = slow start (ease-in), 0.5 = linear, 1 = slow end (ease-out)
/// @return shaped position in 0..1; 0 and 1 map exactly to 0 and 1
///
/// The shape is a power curve whose exponent runs from 4 at curve 0 through 1 at
/// 0.5 to 4 on the mirrored side, so the control is continuous and monotonic.
float applyMorphCurve(float t, float curve);

/// @brief Shape a linear morph ramp in one family.
///
/// Both families use one control, so `curve` keeps one meaning - how hard the curve bends - but
/// not one zero point: 0.5 is the straight line in Power and the mildest S in Smooth, so the
/// family choice changes the shape on its own. Endpoints are exact in both.
float applyMorphCurve(float t, float curve, MorphCurveFamily family);

/// @brief Owns A/B configurations and the morph position.
///
/// The controller does not process audio. It publishes parameter targets into a
/// CoreEngine, which applies its own smoothing, so a jump in position (or a
/// reversal) is a target change rather than a step in the audio signal.
///
/// Duration, curve and curve family are read from the engine's MorphDurationMs, MorphCurve
/// and MorphCurveType parameters, so host automation of those controls works without a second
/// copy of the state.
///
/// While the controller drives, the program parameters belong to it: every
/// advance() rewrites them from A, B and the position, so a direct host write to
/// one of them is replaced on the next block. Position, curve, curve family and duration are
/// the control surface; the program values are derived.
///
/// While SequencerOn is set (3.3), Position is the current step of an eight-step pattern
/// rather than a value a hand or a host writes: a step is held for a length in beats at the
/// tempo in force, and the steps follow the host's musical position when its playhead reports
/// one, with a sample clock as the fallback when it does not. A write that lands while the
/// pattern runs is replaced in the block that would sound it. Turning the sequencer off
/// leaves Position on the step it reached.
class MorphController {
public:
    MorphController() = default;

    const MorphConfiguration& getConfigA() const { return m_configA; }
    const MorphConfiguration& getConfigB() const { return m_configB; }
    void setConfigA(const MorphConfiguration& config) { m_configA = config; }
    void setConfigB(const MorphConfiguration& config) { m_configB = config; }

    // The module set each end builds (S12a). It is a property of the end, like its values, so it
    // lives here rather than in the engine, which can only hold the set it was built with.
    const GraphTopology& getTopologyA() const { return m_topologyA; }
    const GraphTopology& getTopologyB() const { return m_topologyB; }
    void setTopologyA(const GraphTopology& topology) { m_topologyA = topology; }
    void setTopologyB(const GraphTopology& topology) { m_topologyB = topology; }

    /// @brief The set the position names: the nearer end's, the rule the transition uses.
    GraphTopology topologyAt(float position) const {
        return position < 0.5f ? m_topologyA : m_topologyB;
    }

    /// @brief The configuration the position names, by the same nearer-end rule: what a graph
    ///        built for that position carries (S12b).
    const MorphConfiguration& configurationAt(float position) const {
        return position < 0.5f ? m_configA : m_configB;
    }

    /// @brief Hold one end's sound while the pair's own position keeps its value (Phase 1.4).
    ///
    /// @param position 0 for end A, 1 for end B, or -1 to stop the preview.
    ///
    /// A preview is an audition, not a position: advance() goes on tracking the pair's
    /// position and its timed moves, while publish() writes the previewed end's values and
    /// reports that end as the position the sound is at. Nothing is remembered, because the
    /// pair's position was never overwritten - stopping the preview puts the sound back.
    void setPreviewPosition(float position);
    bool isPreviewing() const { return m_previewPosition >= 0.0f; }
    /// @brief The position the sound is at: the previewed end's while one is held, else the
    ///        pair's own position.
    float soundingPosition() const { return isPreviewing() ? m_previewPosition : m_position; }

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

    /// @brief Publish the position alone, and record it as the published one.
    ///
    /// The position is the pair's, not a graph's: an adopted graph is built from one end's
    /// configuration, whose Position is that end's default, and a fade holds the values it
    /// started with. Writing the axis into the graph the controller is about to read is what
    /// keeps either case from looking like a host write. publish() calls this with the rest.
    void publishPosition(CoreEngine& engine);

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

    /// @brief Glide the pair itself to the configurations the controller now holds (3.2).
    ///
    /// A program change replaces both ends at once, and without this the sound steps to the
    /// new row. The pair that is publishing becomes the source, the configurations held here
    /// the destination, and every published value travels between them over the morph
    /// Duration - the same duration, curve and family a move of Position uses, resolved every
    /// block, so a tempo change or a new beat length carries a glide that is under way. A
    /// glide already in flight starts from where it is, so two program changes in a row are
    /// one continuous move. The configurations are not touched: they are the destination.
    ///
    /// Position is independent: the glide moves what each end plays, and Position goes on
    /// choosing between the two travelling ends.
    void beginPairGlide(CoreEngine& engine);

    /// @brief Abandon a pair glide, publishing the destination from the next block.
    void cancelPairGlide();

    /// @brief Advance the morph by `frames` and publish the new parameters.
    ///
    /// Call once per audio block. Allocation-free.
    ///
    /// A morphPosition target that differs from the last value this controller
    /// published came from a host, automation or UI, and is adopted as the
    /// manual position: it stops any timed move and the morph follows it.
    void advance(CoreEngine& engine, int frames);

    /// @brief Advance the morph by `frames` without publishing into the engine.
    ///
    /// The transition path calls this while a fade owns the output: the engine's morph
    /// parameters still drive the move, but the values a fade is between belong to the fade
    /// until it lands (S12b).
    void advancePosition(CoreEngine& engine, int frames);

    /// @brief Whether the sequencer owns Position right now (3.3).
    ///
    /// While it is on, a MorphPosition write is replaced in the same block: the pattern, not a
    /// hand or a host, is what sounds. Turning it off leaves Position on the step it reached.
    bool isSequencing() const { return m_sequenced; }

private:
    void publish(CoreEngine& engine);

    /// @brief Play the next step of the pattern when On, and make Position the current step.
    ///
    /// A step length is a count of quarter notes at the tempo the engine was given. The step
    /// follows the host's musical position when the engine has one, so starting playback from
    /// the top sounds step 1 and a locate sounds the step that position holds; otherwise a
    /// sample phase, resolved against the tempo each block, is the clock, so a tempo change
    /// carries a pattern that is already running. Without a playhead, arming starts at step 1
    /// with no phase, so the first step sounds at once rather than after a rest of unknown
    /// length; disarming leaves Position where the last step put it.
    void advanceSequencer(CoreEngine& engine, int frames);

    MorphConfiguration m_configA;
    MorphConfiguration m_configB;
    GraphTopology m_topologyA{GraphTopology::full()};
    GraphTopology m_topologyB{GraphTopology::full()};
    float m_position{0.0f};
    float m_target{0.0f};
    bool m_morphing{false};
    // Last position written to the engine, so an external write can be told
    // apart from our own publishing.
    float m_publishedPosition{0.0f};
    // The end a preview holds, or -1 when the pair's own position is what sounds.
    float m_previewPosition{-1.0f};
    // A program glide's source pair and how far along it is. The configurations above are the
    // destination; progress 1 with m_pairGliding false is the idle state.
    MorphConfiguration m_glideFromA;
    MorphConfiguration m_glideFromB;
    float m_pairProgress{1.0f};
    bool m_pairGliding{false};
    // The sequencer (3.3): whether On was set on the last advanced block, which step is
    // sounding, and how many samples of the current step have passed. The phase is kept in
    // samples rather than in beats, because it only has to be compared with a length the tempo
    // resolves anew each block.
    bool m_sequenced{false};
    int m_sequencedStep{0};
    double m_sequencePhase{0.0};
};

} // namespace MorphFX
