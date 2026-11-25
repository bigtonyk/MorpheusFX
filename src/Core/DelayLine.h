#pragma once

namespace MorphFX {

/// @brief Bounded delay line with interpolation
/// Real-time safe: no allocations in process(), all allocation in prepare()
class DelayLine {
public:
    /// @brief Initialize delay line with sample rate and max delay
    /// @param sampleRate Sample rate in Hz
    /// @param maxDelayMs Maximum delay time in milliseconds
    void initialize(int sampleRate, float maxDelayMs);

    /// @brief Reconfigure delay line for new sample rate
    /// @param sampleRate New sample rate in Hz
    void reconfigure(int sampleRate);

    /// @brief Process samples through the delay line
    /// @param input Interleaved float32 input buffer
    /// @param output Interleaved float32 output buffer
    /// @param numSamples Number of samples to process
    /// @note No allocation, no locking, no I/O. Safe for audio thread.
    void process(const float* input, float* output, int numSamples);

    /// @brief Set delay time in milliseconds
    /// @param ms Delay time in milliseconds (0.0 to maxDelayMs)
    void setDelayTime(float ms);

    /// @brief Get current delay time in milliseconds
    /// @return Delay time in milliseconds
    float getDelayTime() const;

    /// @brief Reset delay line state
    void reset();

private:
    int m_sampleRate{44100};
    float m_maxDelayMs{2000.0f};
    float m_delayMs{0.0f};
    
    // Preallocated buffers (no runtime allocation)
    std::vector<float> m_buffer; // Circular buffer
    size_t m_writePos{0};
    size_t m_readPos{0};
    size_t m_bufferSize{0};
};

} // namespace MorphFX