#include "LFO.h"
#include "MathConstants.h"
#include <algorithm>
#include <cmath>

namespace MorphFX {

void LFO::initialize(int sampleRate) {
    m_sampleRate = std::max(1, sampleRate);
    setFrequency(m_frequency); // This sets m_step
    m_phase = 0.0;
}

void LFO::reconfigure(int sampleRate) {
    m_sampleRate = std::max(1, sampleRate);
    setFrequency(m_frequency);
}

void LFO::setFrequency(float freq) {
    // Clamp to a musically useful range.
    m_frequency = std::max(0.01f, std::min(freq, 20.0f));
    // Phase step per sample: 2*pi * freq / sampleRate, in double so a low rate
    // does not accumulate a visible phase error over minutes of running.
    m_step = 2.0 * kPiDouble * static_cast<double>(m_frequency) /
             static_cast<double>(m_sampleRate);
}

float LFO::getFrequency() const {
    return m_frequency;
}

void LFO::setPhase(float phase) {
    m_phase = std::fmod(static_cast<double>(phase), kTwoPiDouble);
    if (m_phase < 0.0) {
        m_phase += kTwoPiDouble;
    }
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
    m_phase = 0.0;
}

void LFO::process(float* output, int numSamples) {
    if (output == nullptr || numSamples <= 0) {
        return;
    }

    for (int i = 0; i < numSamples; ++i) {
        float value = 0.0f;

        switch (m_waveform) {
            case 0: // Sine: zero at phase 0, rising.
                value = static_cast<float>(std::sin(m_phase));
                break;
            case 1: {
                // Triangle, aligned to the sine: 0 at phase 0, +1 at a quarter
                // period, 0 at half, -1 at three quarters. The distance to the
                // peak is measured around the cycle, so the shape is symmetric.
                const double turns = m_phase / kTwoPiDouble;
                const double frac = turns - std::floor(turns);
                double distance = std::fabs(frac - 0.25);
                distance = std::min(distance, 1.0 - distance);
                value = static_cast<float>(1.0 - 4.0 * distance);
                break;
            }
            case 2:
                // Square rides the sign of the sine: +1 through the positive
                // half, -1 through the negative half.
                value = (m_phase < kPiDouble) ? 1.0f : -1.0f;
                break;
            default:
                value = static_cast<float>(std::sin(m_phase));
                break;
        }

        // Apply amplitude and update phase.
        output[i] = value * m_amplitude;
        m_phase += m_step;

        // Wrap phase.
        if (m_phase >= kTwoPiDouble) {
            m_phase -= kTwoPiDouble;
        } else if (m_phase < 0.0) {
            m_phase += kTwoPiDouble;
        }
    }
}

} // namespace MorphFX
