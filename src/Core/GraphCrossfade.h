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

    bool isTransitioning() const { return m_transitioning; }
    float getTarget() const { return m_target; }

    /// @brief Run both graphs on the same input and mix them.
    /// Allocation-free after prepare().
    void process(const float* input, float* output, int numSamples);

private:
    void advanceMix();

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
};

} // namespace MorphFX
