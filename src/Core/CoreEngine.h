#pragma once

#include <memory>

namespace MorphFX {

/// @brief Core DSP engine with real-time safe processing
class CoreEngine {
public:
    /// @brief Create engine instance
    CoreEngine();

    /// @brief Release engine resources
    ~CoreEngine();

    /// @brief Initialize engine with sample rate, block size, and channel count
    /// @return true if initialization succeeded
    bool create(int sampleRate, int blockSize, int numChannels);

    /// @brief Allocate buffers and prepare for processing
    /// No allocation occurs in process()
    void prepare(int sampleRate, int blockSize, int numChannels);

    /// @brief Main audio processing - real-time safe
    /// @param input Interleaved float32 input buffer (numSamples * numChannels)
    /// @param output Interleaved float32 output buffer
    /// @param numSamples Number of samples to process
    void process(const float* input, float* output, int numSamples);

    /// @brief Reset all module states (filters, LFO phase, delay memory)
    void reset();

    /// @ Release all allocated resources
    void release();

    /// @ Set delay time in milliseconds for delay path A
    /// @param ms Delay time in milliseconds (0.0 to maxDelayMs)
    void setDelayTimeA(float ms);

    /// @ Set delay time in milliseconds for delay path B
    /// @param ms Delay time in milliseconds (0.0 to maxDelayMs)
    void setDelayTimeB(float ms);

    /// @ Get current delay time for path A in milliseconds
    /// @return Delay time in milliseconds
    float getDelayTimeA() const;

    /// @ Get current delay time for path B in milliseconds
    /// @return Delay time in milliseconds
    float getDelayTimeB() const;

    /// @ Set LFO frequency in Hz
    /// @param freq Frequency in Hz
    void setLFOFrequency(float freq);

    /// @ Get current LFO frequency in Hz
    /// @return Frequency in Hz
    float getLFOFrequency() const;

    /// @ Set filter cutoff frequency in Hz
    /// @param freq Cutoff frequency in Hz
    void setFilterCutoff(float freq);

    /// @ Get current filter cutoff frequency in Hz
    /// @return Cutoff frequency in Hz
    float getFilterCutoff() const;

    /// @ Set morph position (0.0 = A only, 1.0 = B only, 0..1 = morph blend)
    /// @param pos Normalized morph position
    void setMorphPosition(float pos);

    /// @ Get current morph position
    /// @return Normalized morph position 0.0..1.0
    float getMorphPosition() const;

    /// @ Set morph curve/shape (linear, exponential, etc.)
    /// @param curve Normalized curve parameter (0.0=B-only, 1.0=A-only, 0.5=linear mix)
    void setMorphCurve(float curve);

    /// @ Get current morph curve
    /// @return Normalized curve parameter
    float getMorphCurve() const;

private:
    int m_sampleRate{44100};
    int m_blockSize{512};
    int m_numChannels{1};
    bool m_isPrepared{false};

    // Two delay lines for A/B morphing
    class DelayLine;
    std::unique_ptr<DelayLine> m_delayA;
    std::unique_ptr<DelayLine> m_delayB;

    // Cross-feedback coefficients (bounded to prevent runaway)
    float m_feedbackA{0.0f};  // Feedback from B to A (affects A's output)
    float m_feedbackB{0.0f};  // Feedback from A to B (affects B's output)

    // LFO module
    class LFO;
    std::unique_ptr<LFO> m_lfo;

    // Filter module
    class Filter;
    std::unique_ptr<Filter> m_filter;

    // Morph position and curve (for crossfade between A and B configurations)
    float m_morphPosition{0.0f};
    float m_morphCurve{0.5f}; // 0.5 = linear crossfade between A and B
};

} // namespace MorphFX
