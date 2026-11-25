#pragma once

namespace MorphFX {

/// @brief Basic filter module (low-pass / high-pass)
/// Real-time safe: no allocations in process(), coefficients set in prepare()
class Filter {
public:
    /// @brief Initialize filter with sample rate
    /// @param sampleRate Sample rate in Hz
    void initialize(int sampleRate);

    /// @brief Reconfigure filter for new sample rate
    /// @param sampleRate New sample rate in Hz
    void reconfigure(int sampleRate);

    /// @brief Process samples through the filter
    /// @param input Interleaved float32 input buffer
    /// @param output Interleaved float32 output buffer
    /// @param numSamples Number of samples to process
    /// @note No allocation, no locking. Safe for audio thread.
    void process(const float* input, float* output, int numSamples);

    /// @brief Set filter cutoff frequency in Hz
    /// @param freq Cutoff frequency in Hz (20 Hz to 20000 Hz)
    void setCutoffFrequency(float freq);

    /// @brief Get current filter cutoff frequency in Hz
    /// @return Cutoff frequency in Hz
    float getCutoffFrequency() const;

    /// @brief Set filter resonance (Q factor)
    /// @param q Q factor (0.5 to 20.0, typical range)
    void setResonance(float q);

    /// @brief Get current filter resonance
    /// @return Q factor
    float getResonance() const;

    /// @brief Set filter type
    /// @param type 0=low-pass, 1=high-pass
    void setType(int type);

    /// @brief Get filter type
    /// @return Type index
    int getType() const;

    /// @brief Reset filter state
    void reset();

private:
    int m_sampleRate{44100};
    float m_cutoffFrequency{1000.0f}; // Hz
    float m_resonance{1.0f}; // Q factor
    int m_type{0}; // 0=low-pass, 1=high-pass

    // IIR filter coefficients (direct form I)
    float m_a{1.0f};
    float m_b0{1.0f}, m_b1{0.0f}, m_b2{0.0f};
    float m_x1{0.0f}, m_x2{0.0f};
    float m_y1{0.0f}, m_y2{0.0f};

    // State buffer for channel processing
    static constexpr int MAX_CHANNELS = 2;
    float m_state[MAX_CHANNELS]{0.0f};
};

} // namespace MorphFX