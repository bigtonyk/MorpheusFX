#include "LFO.h"
#include <cmath>

namespace MorphFX {

void LFO::initialize(int sampleRate) {
    m_sampleRate = sampleRate;
    setFrequency(m_frequency); // This sets m_step
    m_phase = 0.0f;
}

void LFO::reconfigure(int sampleRate) {
    m_sampleRate = sampleRate;
    setFrequency(m_frequency);
}

void LFO::setFrequency(float freq) {
    m_frequency = std::max(0.01f, std::min(freq, 20.0f)); // Clamp to reasonable range
    // Phase step per sample: 2π * freq / sampleRate
    m_step = 2.0f * static_cast<float>(M_PI) * m_frequency / static_cast<float>(m_sampleRate);
}

float LFO::getFrequency() const {
    return m_frequency;
}

void LFO::setPhase(float phase) {
    m_phase = std::fmod(phase, 2.0f * static_cast<float>(M_PI));
    if (m_phase < 0.0f) m_phase += 2.0f * static_cast<float>(M_PI);
    // Recalculate step based on new phase position
    // (step remains the same, just phase offset changes)
    (void)phase;
}

void LFO::setAmplitude(float amplitude) {
    m_amplitude = std::max(0.0f, std::min(amplitude, 1.0f));
}

float LFO::getAmplitude() const {
    return m_amplitude;
}

void LFO::setWaveform(int waveform) {
    m_waveform = std::max(0, std::min(waveform, 2));
}

int LFO::getWaveform() const {
    return m_waveform;
}

void LFO::reset() {
    m_phase = 0.0f;
}

void LFO::process(float* output, int numSamples) {
    // Generate LFO waveform and output to buffer
    // This is control-rate friendly; could be gated by audio thread

    for (int i = 0; i < numSamples; i++) {
        float value = 0.0f;

        switch (m_waveform) {
            case 0: // Sine wave
                value = std::sin(m_phase);
                break;
            case 1: // Triangle wave
                // Simple triangle: |2 * (frac - 0.5)| - 1
                float frac = std::fmod(m_phase / (2.0f * static_cast<float>(M_PI)), 1.0f);
                if (frac < 0.0f) frac += 1.0f;
                if (frac > 1.0f) frac -= 1.0f;
                value = 2.0f * std::abs(2.0f * frac - 1.0f) - 1.0f;
                break;
            case 2: // Square wave
                value = (m_phase < static_cast<float>(M_PI)) ? 1.0f : -1.0f;
                break;
            default:
                value = std::sin(m_phase); // Default to sine
                break;
        }

        // Apply amplitude and update phase
        output[i] = value * m_amplitude;
        m_phase += m_step;

        // Wrap phase
        if (m_phase >= 2.0f * static_cast<float>(M_PI)) {
            m_phase -= 2.0f * static_cast<float>(M_PI);
        } else if (m_phase < 0.0f) {
            m_phase += 2.0f * static_cast<float>(M_PI);
        }
    }
}

} // namespace MorphFX