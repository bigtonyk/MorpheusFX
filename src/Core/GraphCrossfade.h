#pragma once

#include "CoreEngine.h"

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

/// @brief Prototype topology transition: two prepared graphs, equal-power mixed.
///
/// Both graphs are created in prepare(), off the audio thread, and are never
/// allocated or destroyed afterwards. process() runs both on the same input and
/// mixes them, so a transition between different topologies does not depend on
/// the two graphs sharing structure.
///
/// The mix advances inside process(), one step per sample, so a timed move is
/// smooth within a block as well as across blocks. Duration is taken when the
/// transition starts; changing it mid-flight is not supported by this prototype.
class GraphCrossfade {
public:
    GraphCrossfade() = default;

    /// @brief Prepare both graphs. Allocates: call off the audio thread.
    /// @return true when both graphs are ready to process
    bool prepare(int sampleRate, int blockSize, int numChannels);

    /// @brief Release both graphs' memory.
    void release();

    /// Graph A, configured by the caller before the transition starts.
    CoreEngine& graphA() { return m_graphA; }
    /// Graph B, configured by the caller before the transition starts.
    CoreEngine& graphB() { return m_graphB; }

    /// @brief Jump to a mix position (0 = A only, 1 = B only). Stops any move.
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

    /// @brief Run both graphs on the same input and mix them.
    /// Allocation-free after prepare().
    void process(const float* input, float* output, int numSamples);

private:
    void advanceMix();

    /// @return the mix after `frames` more samples, without moving it
    float mixAfter(int frames) const;

    CoreEngine m_graphA;
    CoreEngine m_graphB;
    std::vector<float> m_scratchA;
    std::vector<float> m_scratchB;
    int m_blockSize{0};
    int m_numChannels{0};
    bool m_prepared{false};
    float m_mix{0.0f};
    float m_target{0.0f};
    float m_stepPerSample{0.0f};
    bool m_transitioning{false};
    TransitionMode m_mode{TransitionMode::DualGraphCrossfade};
};

} // namespace MorphFX
