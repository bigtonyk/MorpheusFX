#pragma once

#include "GraphStateHandoff.h"

#include <atomic>
#include <cstdint>
#include <vector>

namespace MorphFX {

/// @brief A pair of equal-power crossfade gains.
struct CrossfadeGains {
    float a{1.0f}; ///< graph A
    float b{0.0f}; ///< graph B
};

/// @brief Equal-power crossfade gains for a mix in 0..1.
///
/// a = cos(mix * pi/2) and b = sin(mix * pi/2), so a^2 + b^2 = 1: two
/// uncorrelated graphs keep their combined power constant through the
/// transition. The endpoints are exact, so a finished transition is graph B
/// alone, not 6e-17 of graph A.
CrossfadeGains equalPowerGains(float mix);

/// @brief How a topology transition runs.
enum class TransitionMode : std::uint8_t {
    /// Both graphs run and are equal-power mixed: the best continuity, at about
    /// twice the cost of one graph.
    DualGraphCrossfade = 0,
    /// One graph at a time: A fades out and B fades in with a linear envelope,
    /// both through silence. Costs one graph plus two multiplies per frame, but
    /// the incoming graph starts cold (it was not being fed) and the transition
    /// has a short gap.
    SingleGraphSwap = 1
};

/// @brief Measured cost of the dual-graph crossfade, in units of one graph.
///
/// Two graph renderings plus the per-frame equal-power mix. Measured on the
/// benchmark host (Release, stereo 48 kHz, the configuration in
/// `src/Tests/Benchmark/Benchmark.cpp`): 2.05x to 2.39x across six runs, which is
/// the same host noise the rest of the CPU figures carry (report §7.1). A
/// budget is a ceiling, so the top of that range is used and a tight budget is
/// not exceeded on the noisy end. This is a planning figure, not a guarantee:
/// the ratio is dominated by running the engine twice, so a slower machine has
/// a similar one.
inline constexpr float kDualGraphCostRatio = 2.4f;

/// @brief What a transition is allowed to cost, in units of one graph.
struct TransitionBudget {
    /// Ceiling for the whole transition. 2.0 allows twice a single graph, which
    /// is not quite enough for the dual-graph crossfade; the default allows it.
    float maxGraphEquivalents{2.5f};
};

/// @brief Pick the transition mode that fits a budget.
///
/// A NaN or a budget below kDualGraphCostRatio takes the cheaper path: when the
/// cost is unknown, failing toward half the CPU is the safe direction.
TransitionMode chooseTransitionMode(const TransitionBudget& budget);

/// @brief Prototype topology transition over a pool of prepared graphs.
///
/// Both graphs the crossfade renders live in a GraphStateHandoff pool, so a
/// topology change is built, published and retired there: nothing allocates or
/// frees on the audio thread, and the caller never configures an engine by hand.
///
/// Lifecycle:
///
/// - prepare() builds the first graph off the audio thread and publishes it.
/// - beginChange() builds the next graph from a topology and a configuration and
///   publishes it. It is refused while a transition runs or while the previous
///   outgoing graph has not been retired, so the pool never has to hold three.
/// - process() adopts a published graph at the start of a block, making the graph
///   that was running the outgoing side and restarting the fade at 0 — the output
///   stays continuous on the graph that was already playing.
/// - collectRetired() frees the outgoing graph on the control thread once the
///   audio thread has finished with it.
///
/// The mix and its timed move belong to the pair, not to a graph: a fade that is
/// half way when a change is adopted is abandoned (mix returns to 0), which is why
/// beginChange is refused until the previous fade is complete.
class GraphCrossfade {
public:
    GraphCrossfade() = default;

    /// @brief Prepare the pool and build the first graph. Allocates: call off
    ///        the audio thread.
    /// @return false for an unsupported format or an invalid topology
    bool prepare(int sampleRate, int blockSize, int numChannels,
                 const GraphTopology& topology, const MorphConfiguration& configuration);

    /// @brief Release both graphs' memory. Call with the audio thread stopped.
    void release();

    /// @brief Audio thread, at a block boundary: adopt a graph published by
    ///        prepare() or beginChange(). process() calls this; it is public so a
    ///        caller can adopt outside process() and inspect the pair.
    void adoptPending();

    /// @brief Control thread: build and publish the next graph.
    /// @return false when there is no prepared pool, the topology is invalid, a
    ///         published graph is still waiting to be adopted, or the previous
    ///         outgoing graph has not been retired
    bool beginChange(const GraphTopology& topology, const MorphConfiguration& configuration);

    /// @brief Control thread: free the outgoing graph once the audio thread has
    ///        finished with it (the pair reached mix 1).
    /// @return true when a graph was retired
    bool collectRetired();

    bool hasPendingChange() const { return m_pool.hasPending(); }

    /// The graph rendered as the "in" side, or nullptr before the first adoption.
    PreparedGraph* incomingGraph() { return m_pool.active(); }
    /// The graph still rendered as the "out" side, or nullptr when there is none.
    PreparedGraph* outgoingGraph() { return m_out.load(std::memory_order_acquire); }

    /// @brief Clear both graphs' DSP state. Audio thread, or with audio stopped.
    void reset();

    /// @brief Jump to a mix position (0 = the outgoing graph, 1 = the incoming
    ///        one). Stops any move.
    void setMix(float mix);
    float getMix() const { return m_mix; }

    /// @brief Start a timed move to `target`. The mix does not jump: the move
    ///        begins from wherever it is, which makes reversal and retriggering
    ///        continuous. A duration of zero jumps immediately.
    void startTransition(float target, float durationMs);

    /// @brief Start a timed move in the mode the budget allows.
    void startTransition(float target, float durationMs, const TransitionBudget& budget);

    bool isTransitioning() const { return m_transitioning; }
    float getTarget() const { return m_target; }

    /// @brief Set the transition mode. Set it before starting a move: changing
    ///        it during one steps the output, because the two modes mix
    ///        different signals.
    void setMode(TransitionMode mode) { m_mode = mode; }
    TransitionMode getMode() const { return m_mode; }

    /// @brief Render the pair. Adopts a published graph at the block boundary
    ///        and mixes; allocation-free after prepare().
    void process(const float* input, float* output, int numSamples);

private:
    void advanceMix();

    /// @return the mix after `frames` more samples, without moving it
    float mixAfter(int frames) const;

    GraphStateHandoff m_pool;
    // Written by the audio thread on adoption, cleared by the control thread
    // after it frees the graph.
    std::atomic<PreparedGraph*> m_out{nullptr};
    // Set by the audio thread once it will never render the outgoing graph again.
    std::atomic<bool> m_outRetirable{false};

    std::vector<float> m_scratchA;
    std::vector<float> m_scratchB;
    int m_blockSize{0};
    int m_numChannels{0};
    bool m_prepared{false};

    float m_mix{1.0f};
    float m_target{1.0f};
    float m_stepPerSample{0.0f};
    bool m_transitioning{false};
    TransitionMode m_mode{TransitionMode::DualGraphCrossfade};
};

} // namespace MorphFX
