#pragma once

#include "DelayLine.h"

#include <array>
#include <cstddef>

namespace MorphFX {

/// @brief A four-line feedback delay network: the in-house reverb Phase 4 S5b ships.
///
/// Four delay lines of 37, 41, 47 and 53 ms are read, damped and mixed by a Householder
/// matrix, and each line's own decay gain feeds the result back. Householder is used rather
/// than a Hadamard matrix because it is one sum and one subtraction per line - y = x - sum/2 -
/// so the whole matrix is four adds and four subtracts per frame, and it is lossless for a
/// unit input, which keeps the loop's gain exactly the decay's.
///
/// Each line is allocated at its own maximum length, not at the longest one: the four together
/// are 273,536 bytes at 192 kHz stereo, where the design record's table predicted 325,632 for
/// four lines of 53 ms. The measured figure is what the checks print.
///
/// Real-time contract: initialize() allocates and reset() clears; processFrame() and the
/// setters only do arithmetic. The engine resolves the controls once per control block and
/// hands them over as plain floats, and owns the level and the stereo width, because both
/// belong to the mix rather than to the network.
class ReverbNetwork {
public:
    /// @brief Allocate every line and clear the network.
    /// @param numChannels Channel count (each channel is its own network, 1..kMaxChannels)
    void initialize(int sampleRate, int numChannels);

    /// @brief Clear the tail. Keeps the controls and the allocation.
    void reset();

    /// @brief The seconds a 60 dB tail takes, 0.2..20.
    ///
    /// Each line's gain comes from its own length, g = 10^(-3 L / T60), so all four decay
    /// together even though they are different lengths inside one loop.
    void setDecaySeconds(float seconds);

    /// @brief A one-pole low-pass in every line's feedback, 200 Hz..20 kHz.
    ///
    /// At the top of the range the filter is bypassed, exactly as each path's damping is:
    /// a one-pole at 20 kHz still colours a loop, and a default has to be neutral.
    void setDampingCutoff(float hz);

    /// @brief One frame: read the four heads, damp, mix by Householder, feed back.
    /// @param input The frame's input, one sample per channel (read only)
    /// @param wet Receives one sample per channel; the caller adds it, scaled and spread
    void processFrame(const float* input, float* wet);

    /// @brief Bytes of delay-line storage the network owns: the memory it really costs.
    std::size_t getBufferBytes() const;

    /// @brief Bytes the four lines would hold at a rate and channel count, without
    ///        allocating: the figure the engine's prepare-time budget plans from.
    static std::size_t bytesFor(int sampleRate, int numChannels);

private:
    /// The line lengths in milliseconds, in matrix order. Their ratios are not whole numbers,
    /// so the four echo trains do not line up into a pitch the way 40/44/48/52 would.
    static constexpr int kLineCount = 4;
    static constexpr float kLineMs[kLineCount]{37.0f, 41.0f, 47.0f, 53.0f};

    std::array<DelayLine, kLineCount> m_lines;
    /// One gain per line, from its own length and the current decay.
    std::array<float, kLineCount> m_gain{};
    /// Damping state, per line and channel. Cleared when the filter is bypassed, so
    /// re-engaging it starts from rest rather than from a stale sample.
    float m_damped[kLineCount][DelayLine::kMaxChannels]{};
    float m_dampingCoefficient{0.0f};
    bool m_damping{false};
    int m_sampleRate{44100};
    int m_channels{1};
};

} // namespace MorphFX
