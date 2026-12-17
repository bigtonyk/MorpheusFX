#pragma once

namespace MorphFX {

/// @brief Stereo/mono resonant low-pass, high-pass or band-pass biquad (Direct Form I).
/// Real-time contract: no allocation or locking in process(); coefficients are
/// recomputed by the control-thread setters.
class Filter {
public:
    /// Maximum number of channels this filter supports.
    static constexpr int kMaxChannels = 2;

    /// @param sampleRate Sample rate in Hz
    /// @param numChannels Channel count (clamped to 1..kMaxChannels)
    void initialize(int sampleRate, int numChannels = 1);

    /// @brief Recompute coefficients for a new sample rate, keeping state.
    void reconfigure(int sampleRate);

    /// @brief Process interleaved frames in place or out of place.
    void process(const float* input, float* output, int numFrames);

    /// @param freq Cutoff in Hz (clamped to 20 Hz..min(20 kHz, 0.45 * sampleRate))
    void setCutoffFrequency(float freq);
    float getCutoffFrequency() const;

    /// @param q Resonance (clamped to 0.5..20)
    void setResonance(float q);
    float getResonance() const;

    /// @param type 0 = low-pass, 1 = high-pass, 2 = band-pass (clamped to 0..2)
    ///
    /// A type has no meaning between two values, so the filter changes type rather than
    /// blending: the coefficients are recomputed and the state is cleared, which is a click
    /// at one sample instead of a thump from carrying one type's state into another.
    void setType(int type);
    int getType() const;

    /// @param numChannels Channel count (clamped to 1..kMaxChannels)
    void setChannels(int numChannels);
    int getChannels() const;

    /// @brief Clear filter state. Does not change coefficients.
    void reset();

    /// @brief Magnitude of this filter at a frequency, in decibels (15.1).
    /// Pure arithmetic on the current coefficients, with no state change.
    float magnitudeDbAt(float frequencyHz) const;

private:
    void updateCoefficients();

    int m_sampleRate{44100};
    int m_channels{1};
    float m_cutoffFrequency{1000.0f};
    float m_resonance{1.0f};
    int m_type{0};

    // Normalised biquad coefficients (a0 divided out).
    float m_a1{0.0f}, m_a2{0.0f};
    float m_b0{1.0f}, m_b1{0.0f}, m_b2{0.0f};

    // Per-channel Direct Form I state.
    float m_x1[kMaxChannels]{};
    float m_x2[kMaxChannels]{};
    float m_y1[kMaxChannels]{};
    float m_y2[kMaxChannels]{};
};

/// @brief Magnitude of a filter setting at a frequency, in decibels (15.1).
///
/// Uses the same biquad coefficients the engine runs, so the drawn tone curve and the
/// sound agree. Pure arithmetic: no filter state and no allocation.
/// @param sampleRate the rate the coefficients are laid out for
float filterMagnitudeDb(float cutoffHz, float resonance, int type, float frequencyHz,
                        int sampleRate = 44100);

} // namespace MorphFX
