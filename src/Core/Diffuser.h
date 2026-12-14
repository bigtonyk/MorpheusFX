#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace MorphFX {

/// Which end's tap lengths a chain holds. A pair that runs two graphs prepares one chain for
/// each end, so an A/B morph widens by two textures; a single engine plays the morph, so it
/// holds one table.
enum class DiffusionTable : std::uint8_t { A = 0, B = 1 };

/// @brief The diffusion chain before an end's delay lines (6b): four all-pass stages per
///        channel, with different lengths on the two channels so a mono signal leaves them
///        apart (`docs/Design-6-Per-End-Diffusion.md`).
///
/// Real-time contract: prepare() owns all memory; processSample() and setCoefficient() never
/// allocate.
class Diffuser {
public:
    static constexpr int kTaps = 4;
    /// The steepest coefficient a stage may take, from an amount of 1.
    static constexpr float kMaxCoefficient = 0.7f;

    /// @brief Allocate the stages for a rate, channel count and end. Call from prepare().
    void prepare(int sampleRate, int numChannels, DiffusionTable table = DiffusionTable::A);

    /// @brief Clear every stage's line and its write head.
    void reset();

    /// @brief The stages' coefficient. 0 passes the input, so a patch at 0 renders as it did.
    void setCoefficient(float coefficient);

    /// @brief Run one sample of one channel through the chain, advancing it one sample.
    float processSample(int channel, float input);

    /// @brief Bytes the stages hold now (0 before prepare()).
    std::size_t getBufferBytes() const;

private:
    static constexpr int kMaxChannels = 2;

    struct Stage {
        std::vector<float> line;
        int length{0};
        int write{0};
    };

    int m_channels{0};
    float m_coefficient{0.0f};
    Stage m_stages[kMaxChannels][kTaps];
};

} // namespace MorphFX
