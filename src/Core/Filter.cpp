#include "Filter.h"

#include "MathConstants.h"

#include <algorithm>
#include <cmath>

namespace MorphFX {

void Filter::initialize(int sampleRate, int numChannels) {
    m_sampleRate = std::max(1, sampleRate);
    m_channels = std::clamp(numChannels, 1, kMaxChannels);
    updateCoefficients();
    reset();
}

void Filter::reconfigure(int sampleRate) {
    m_sampleRate = std::max(1, sampleRate);
    // Coefficients follow the new rate; state is preserved so a sample-rate
    // change does not produce a discontinuity.
    updateCoefficients();
}

void Filter::updateCoefficients() {
    const float nyquistLimit = 0.45f * static_cast<float>(m_sampleRate);
    const float cutoff = std::clamp(m_cutoffFrequency, 20.0f,
                                    std::min(20000.0f, nyquistLimit));
    const float omega = 2.0f * kPi * cutoff / static_cast<float>(m_sampleRate);
    const float sn = std::sin(omega);
    const float cs = std::cos(omega);
    const float alpha = sn / (2.0f * m_resonance);

    const float a0 = 1.0f + alpha;
    m_a1 = (-2.0f * cs) / a0;
    m_a2 = (1.0f - alpha) / a0;

    if (m_type == 0) { // low-pass
        m_b0 = ((1.0f - cs) * 0.5f) / a0;
        m_b1 = (1.0f - cs) / a0;
        m_b2 = ((1.0f - cs) * 0.5f) / a0;
    } else if (m_type == 1) { // high-pass
        m_b0 = ((1.0f + cs) * 0.5f) / a0;
        m_b1 = (-(1.0f + cs)) / a0;
        m_b2 = ((1.0f + cs) * 0.5f) / a0;
    } else { // band-pass, RBJ's constant-peak form: 0 dB at the centre
        m_b0 = alpha / a0;
        m_b1 = 0.0f;
        m_b2 = -alpha / a0;
    }
}

void Filter::process(const float* input, float* output, int numFrames) {
    if (input == nullptr || output == nullptr || numFrames <= 0) {
        return;
    }

    for (int i = 0; i < numFrames; ++i) {
        for (int ch = 0; ch < m_channels; ++ch) {
            const int index = i * m_channels + ch;
            const float x0 = input[index];

            const float y0 = m_b0 * x0
                           + m_b1 * m_x1[ch]
                           + m_b2 * m_x2[ch]
                           - m_a1 * m_y1[ch]
                           - m_a2 * m_y2[ch];

            m_x2[ch] = m_x1[ch];
            m_x1[ch] = x0;
            m_y2[ch] = m_y1[ch];
            m_y1[ch] = y0;

            output[index] = y0;
        }
    }
}

void Filter::setCutoffFrequency(float freq) {
    m_cutoffFrequency = std::clamp(freq, 20.0f, 20000.0f);
    // No state reset: changing the cutoff must not click.
    updateCoefficients();
}

float Filter::getCutoffFrequency() const {
    return m_cutoffFrequency;
}

void Filter::setResonance(float q) {
    m_resonance = std::clamp(q, 0.5f, 20.0f);
    updateCoefficients();
}

float Filter::getResonance() const {
    return m_resonance;
}

void Filter::setType(int type) {
    const int clamped = std::clamp(type, 0, 2);
    if (clamped == m_type) {
        return;
    }
    m_type = clamped;
    updateCoefficients();
    // The state belongs to the type that produced it: a high-pass's history fed into a
    // band-pass is a thump, where a cleared state is one sample's click.
    reset();
}

int Filter::getType() const {
    return m_type;
}

void Filter::setChannels(int numChannels) {
    m_channels = std::clamp(numChannels, 1, kMaxChannels);
}

int Filter::getChannels() const {
    return m_channels;
}

void Filter::reset() {
    for (int ch = 0; ch < kMaxChannels; ++ch) {
        m_x1[ch] = 0.0f;
        m_x2[ch] = 0.0f;
        m_y1[ch] = 0.0f;
        m_y2[ch] = 0.0f;
    }
}

} // namespace MorphFX
