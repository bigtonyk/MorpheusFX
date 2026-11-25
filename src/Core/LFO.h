#pragma once

namespace MorphFX {

/// @brief Low Frequency Oscillator
/// Real-time safe: no allocations in process(), precomputed state in prepare()
class LFO {
public:
    /// @brief Initialize LFO with sample rate
    /// @param sampleRate Sample rate in Hz
    void initialize(int sampleRate);

    /// @brief Reconfigure LFO for new sample rate
    /// @param sampleRate New sample rate in Hz
    void reconfigure(int sampleRate);

    /// @brief Process samples through the LFO
    /// @param output Interleaved float32 output buffer (already filled with dry signal or zero)
    /// @param numSamples Number of samples to process
    /// @note No allocation, no locking. Safe for control thread or pre-gated audio thread.
    void process(float* output, int numSamples);

    /// @brief Set LFO frequency in Hz
    /// @param freq Frequency in Hz (0.1 Hz to 20 Hz typical)
    void setFrequency(float freq);

    /// @brief Get current LFO frequency in Hz
    /// @return Frequency in Hz
    float getFrequency() const;

    /// @brief Set LFO phase in radians
    /// @param phase Phase in [0, 2π]
    void setPhase(float phase);

    /// @brief Set LFO amplitude (modulation depth)
    /// @param amplitude Amplitude in [0.0, 1.0]
    void setAmplitude(float amplitude);

    /// @brief Get current LFO amplitude
    /// @return Amplitude in [0.0, 1.0]
    float getAmplitude() const;

    /// @brief Set LWaveform shape
    /// @param waveform 0=sine, 1=triangle, 2=square
    void setWaveform(int waveform);

    /// @brief Get current LFO waveform
    /// @return Waveform index
    int getWaveform() const;

    /// @brief Reset LFO phase
    void reset();

private:
    int m_sampleRate{44100};
    float m_frequency{0.5f}; // Hz, default LFO rate
    float m_phase{0.0f};
    float m_amplitude{1.0f};
    int m_waveform{0}; // 0=sine, 1=triangle, 2=square

    // Precomputed step per sample
    float m_step{0.0f};
};

} // namespace MorphFX