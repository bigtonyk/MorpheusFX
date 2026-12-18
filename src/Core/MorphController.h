#pragma once

#include "GraphTopology.h"
#include "MorphConfiguration.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <thread>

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
/// Threads: the configuration, topology and gesture setters, the getters and the gesture copy
/// are for the message thread. The configuration, topology and recorded gesture data are
/// published through a small mailbox that the audio thread adopts at the start of a block, so
/// the audio thread never reads a field the message thread is writing. Position, target and
/// preview are atomics. The running-configuration accessors and adoptPublishedState() are for
/// the audio thread.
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
    MorphController()
        // The gesture's two arrays are on the heap: a console check builds a processor on its
        // own stack, and six more kilobytes of buffer took that frame past what it has.
        : m_gesturePositions(std::make_unique<GesturePositions>()),
          m_gestureOffsets(std::make_unique<GestureOffsets>()),
          m_publishedPositions(std::make_unique<GesturePositions>()),
          m_publishedOffsets(std::make_unique<GestureOffsets>()),
          m_snapshotPositions(std::make_unique<GesturePositions>()),
          m_snapshotOffsets(std::make_unique<GestureOffsets>()) {
        m_audioThreadHash.store(std::hash<std::thread::id>{}(std::this_thread::get_id()),
                                std::memory_order_relaxed);
    }

    MorphController(const MorphController&) = delete;
    MorphController& operator=(const MorphController&) = delete;

    // Message thread: the configurations the editor, a preset export and prepareToPlay read.
    // The audio thread reads its own copy, published by these setters through the mailbox.
    const MorphConfiguration& getConfigA() const { return m_configA; }
    const MorphConfiguration& getConfigB() const { return m_configB; }
    void setConfigA(const MorphConfiguration& config);
    void setConfigB(const MorphConfiguration& config);

    // The module set each end builds (S12a). It is a property of the end, like its values, so it
    // lives here rather than in the engine, which can only hold the set it was built with.
    const GraphTopology& getTopologyA() const { return m_topologyA; }
    const GraphTopology& getTopologyB() const { return m_topologyB; }
    void setTopologyA(const GraphTopology& topology);
    void setTopologyB(const GraphTopology& topology);

    /// @brief The set the position names: the nearer end's, the rule the transition uses.
    GraphTopology topologyAt(float position) const {
        return position < 0.5f ? m_topologyA : m_topologyB;
    }

    /// @brief The configuration the position names, by the same nearer-end rule: what a graph
    ///        built for that position carries (S12b).
    const MorphConfiguration& configurationAt(float position) const {
        return position < 0.5f ? m_configA : m_configB;
    }

    // Audio thread: the adopted copies the block publishes from and builds graphs with.
    MorphConfiguration& runningConfigA() { return m_audioConfigA; }
    MorphConfiguration& runningConfigB() { return m_audioConfigB; }
    const MorphConfiguration& runningConfigA() const { return m_audioConfigA; }
    const MorphConfiguration& runningConfigB() const { return m_audioConfigB; }
    const GraphTopology& runningTopologyA() const { return m_audioTopologyA; }
    const GraphTopology& runningTopologyB() const { return m_audioTopologyB; }
    GraphTopology runningTopologyAt(float position) const {
        return position < 0.5f ? m_audioTopologyA : m_audioTopologyB;
    }
    const MorphConfiguration& runningConfigurationAt(float position) const {
        return position < 0.5f ? m_audioConfigA : m_audioConfigB;
    }

    /// @brief Adopt the configurations, topologies and gesture the message thread published.
    ///
    /// Called by the audio-thread entry points and at the start of processBlock(). It never
    /// blocks: if the message thread is in the middle of publishing, the block keeps the last
    /// adopted copy and the next block picks the new one up.
    void adoptPublishedState();

    /// @brief Hold one end's sound while the pair's own position keeps its value (Phase 1.4).
    ///
    /// @param position 0 for end A, 1 for end B, or -1 to stop the preview.
    ///
    /// A preview is an audition, not a position: advance() goes on tracking the pair's
    /// position and its timed moves, while publish() writes the previewed end's values and
    /// reports that end as the position the sound is at. Nothing is remembered, because the
    /// pair's position was never overwritten - stopping the preview puts the sound back.
    void setPreviewPosition(float position);
    bool isPreviewing() const { return m_previewPosition.load(std::memory_order_relaxed) >= 0.0f; }
    /// @brief The position the sound is at: the previewed end's while one is held, else the
    ///        pair's own position.
    float soundingPosition() const {
        const float preview = m_previewPosition.load(std::memory_order_relaxed);
        return preview >= 0.0f ? preview : m_position.load(std::memory_order_relaxed);
    }

    /// Current position in 0..1 (0 = A, 1 = B).
    float getPosition() const { return m_position.load(std::memory_order_relaxed); }
    /// Position the controller is heading for; equals getPosition() when idle.
    float getTarget() const { return m_target.load(std::memory_order_relaxed); }
    bool isMorphing() const { return m_morphing.load(std::memory_order_relaxed); }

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

    //==============================================================================
    // A recorded gesture (Feature Plan 4.4): a sweep of Position, kept as one position per
    // block and the span in samples it took, then replayed over that same span. The buffer is
    // fixed and written in place, so recording and replay allocate nothing.

    /// The most positions one gesture holds. A block per point covers about 2.7 s at 256
    /// frames and 48 kHz, which is longer than a hand sweep a player would record.
    static constexpr int kGesturePointCount = 512;

    /// @brief Whether a gesture has enough points to replay (a press and a release).
    bool hasGesture() const { return getGesturePointCount() >= 2; }

    int getGesturePointCount() const;
    double getGestureSpanSamples() const;
    const std::array<float, kGesturePointCount>& getGesturePositions() const {
        return *m_snapshotPositions;
    }
    const std::array<double, kGesturePointCount>& getGestureOffsets() const {
        return *m_snapshotOffsets;
    }

    /// @brief Copy a consistent view of the gesture for the message thread.
    ///
    /// The audio thread records into its own buffers; the copy reads either the not-yet-
    /// adopted pending gesture or the audio thread's last published snapshot, never a buffer
    /// the audio thread is writing.
    void copyGesture(int& count, double& spanSamples, float* positions,
                     double* offsets) const;

    /// @brief Give the controller a gesture to play, the call a state load makes.
    ///
    /// A count under two, or a span of no samples, leaves the buffer empty: a load that names
    /// no sweep is a session with nothing recorded, not a gesture of one point. The audio
    /// thread adopts it on its next entry point.
    void setGesture(int count, double spanSamples, const float* positions,
                    const double* offsets);

    /// @brief Scale the pending gesture's span and offsets, for a saved rate that differs
    ///        from the rate the session opened at.
    void rescaleGesture(double factor);

private:
    void publish(CoreEngine& engine);

    /// @brief Record or replay a gesture (4.4), and make Position what it holds while it runs.
    ///
    /// A rising edge on GestureRecord starts a capture and stops any replay; each block then
    /// holds the position the hand or the host put there, with the span it was taken at. A
    /// rising edge on GesturePlay replays those positions over the same span, taking Position
    /// for itself the way the sequencer does - and after it, so a sweep wins over a pattern
    /// that is running. The sweep ends on its last point and stays there until the next edge.
    /// @return true while a capture or replay owns Position.
    bool advanceGesture(CoreEngine& engine, int frames);

    /// @brief The recorded position at `samples` into the sweep, interpolated between points.
    float gesturePositionAt(double samples) const;

    /// @brief Play the next step of the pattern when On, and make Position the current step.
    ///
    /// A step length is a count of quarter notes at the tempo the engine was given. The step
    /// follows the host's musical position when the engine has one, so starting playback from
    /// the top sounds step 1 and a locate sounds the step that position holds; otherwise a
    /// sample phase, resolved against the tempo each block, is the clock, so a tempo change
    /// carries a pattern that is already running. Without a playhead, arming starts at step 1
    /// with no phase, so the first step sounds at once rather than after a rest of unknown
    /// length; disarming leaves Position where the last step put it.
    /// @return true while the pattern owns Position.
    bool advanceSequencer(CoreEngine& engine, int frames);

    // Message-thread publication into the mailbox the audio thread adopts.
    void lockPublished() const;
    void unlockPublished(bool publish) const;
    void publishGestureSnapshot();
    /// @brief Whether the caller is the thread that last entered an audio entry point.
    ///        A message-thread publish then reads the message configurations rather than the
    ///        audio thread's running copies.
    bool isAudioThread() const {
        return m_audioThreadHash.load(std::memory_order_relaxed) ==
               std::hash<std::thread::id>{}(std::this_thread::get_id());
    }

    MorphConfiguration m_configA;
    MorphConfiguration m_configB;
    GraphTopology m_topologyA{GraphTopology::full()};
    GraphTopology m_topologyB{GraphTopology::full()};
    std::atomic<float> m_position{0.0f};
    std::atomic<float> m_target{0.0f};
    std::atomic<bool> m_morphing{false};
    // Last position written to the engine, so an external write can be told
    // apart from our own publishing.
    std::atomic<float> m_publishedPosition{0.0f};
    // The end a preview holds, or -1 when the pair's own position is what sounds.
    std::atomic<float> m_previewPosition{-1.0f};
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
    // The recorded gesture (4.4): the positions, when each was taken, and the state of the two
    // switches as the last block read them, so an edge rather than a level starts a capture or
    // a replay.
    using GesturePositions = std::array<float, kGesturePointCount>;
    using GestureOffsets = std::array<double, kGesturePointCount>;
    std::unique_ptr<GesturePositions> m_gesturePositions;
    std::unique_ptr<GestureOffsets> m_gestureOffsets;
    int m_gesturePointCount{0};
    double m_gestureSpanSamples{0.0};
    bool m_gestureRecording{false};
    bool m_gestureRecordArmed{false};
    bool m_gesturePlayArmed{false};
    bool m_gesturePlaying{false};
    double m_gesturePlayed{0.0};

    // Audio-thread copies the processing paths read and write.
    MorphConfiguration m_audioConfigA;
    MorphConfiguration m_audioConfigB;
    GraphTopology m_audioTopologyA{GraphTopology::full()};
    GraphTopology m_audioTopologyB{GraphTopology::full()};

    // Message-to-audio mailbox: written by the setters under m_publishFlag, adopted by the
    // audio thread with a try-acquire so the block never waits for the message thread.
    MorphConfiguration m_publishedConfigA;
    MorphConfiguration m_publishedConfigB;
    GraphTopology m_publishedTopologyA{GraphTopology::full()};
    GraphTopology m_publishedTopologyB{GraphTopology::full()};
    int m_publishedGestureCount{0};
    double m_publishedGestureSpan{0.0};
    std::unique_ptr<GesturePositions> m_publishedPositions;
    std::unique_ptr<GestureOffsets> m_publishedOffsets;
    std::atomic<std::uint64_t> m_publishedGestureSerial{0};
    mutable std::atomic<std::uint64_t> m_publishedGeneration{0};
    mutable std::atomic_flag m_publishFlag = ATOMIC_FLAG_INIT;
    std::uint64_t m_adoptedGeneration{0};
    std::uint64_t m_audioGestureSerial{0};
    std::atomic<std::size_t> m_audioThreadHash{0};
    std::atomic<std::uint64_t> m_adoptedGestureSerial{0};
    std::atomic<int> m_pendingCount{0};
    std::atomic<double> m_pendingSpan{0.0};

    // Audio-to-message gesture snapshot: written by the audio thread only when the gesture
    // changes, read by copyGesture() under m_snapshotFlag.
    std::unique_ptr<GesturePositions> m_snapshotPositions;
    std::unique_ptr<GestureOffsets> m_snapshotOffsets;
    std::atomic<int> m_snapshotCount{0};
    std::atomic<double> m_snapshotSpan{0.0};
    bool m_gestureSnapshotDirty{false};
    mutable std::atomic_flag m_snapshotFlag = ATOMIC_FLAG_INIT;

    /// @brief The drift autopilot (12.2): a slow sine around the held Position while Depth
    ///        is above 0. The centre is the position the hand, host or another Position
    ///        driver last set, kept apart from the drifted value so returning Depth to 0 puts
    ///        Position back on it. While `positionOwned` is true the sequencer, gesture or a
    ///        timed morph is driving Position, so the drift pauses and takes the position
    ///        they leave as its new centre.
    void advanceDrift(CoreEngine& engine, int frames, bool positionOwned);
    /// @brief Make `position` the centre of the swing and start a cycle there.
    void recentreDrift(float position);
    float m_driftCentre{0.0f};
    double m_driftPhase{0.0};
    bool m_driftActive{false};
};

} // namespace MorphFX
