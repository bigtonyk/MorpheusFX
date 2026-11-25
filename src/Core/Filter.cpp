#include "Filter.h"
#include <cmath>
#include <algorithm>

namespace MorphFX {

void Filter::initialize(int sampleRate) {
    m_sampleRate = sampleRate;
    reconfigure(sampleRate);
}

void Filter::reconfigure(int sampleRate) {
    m_sampleRate = sampleRate;

    // Calculate filter coefficients based on cutoff frequency
    // Simple first-order RC filter for Phase 1
    float omega = 2.0f * static_cast<float>(M_PI) * m_cutoffFrequency / static_cast<float>(m_sampleRate);
    float sn = std::sin(omega);
    float cs = std::cos(omega);
    float alpha = sn / (2.0f * m_resonance);

    if (m_type == 0) { // Low-pass
        float b0 = (1.0f - cs) / 2.0f;
        float b1 = 1.0f - cs;
        float b2 = (1.0f - cs) / 2.0f;
        float a0 = 1.0f + alpha;
        float a1 = -2.0f * cs;
        float a2 = 1.0f - alpha;

        // Normalize by a0
        m_b0 = b0 / a0;
        m_b1 = b1 / a0;
        m_b2 = b2 / a0;
        m_a = a0;
        m_a1 = a1 / a0;
        m_a2 = a2 / a0;
    } else { // High-pass
        float b0 = (1.0f + cs) / 2.0f;
        float b1 = -(1.0f + cs);
        float b2 = (1.0f + cs) / 2.0f;
        float a0 = 1.0f + alpha;
        float a1 = -2.0f * cs;
        float a2 = 1.0f - alpha;

        // Normalize by a0
        m_b0 = b0 / a0;
        m_b1 = b1 / a0;
        m_b2 = b2 / a0;
        m_a = a0;
        m_a1 = a1 / a0;
        m_a2 = a2 / a0;
    }

    // Initialize state
    m_x1 = 0.0f;
    m_x2 = 0.0f;
    m_y1 = 0.0f;
    m_y2 = 0.0f;
}

void Filter::process(const float* input, float* output, int numSamples) {
    // Direct Form I IIR filter processing
    // y[n] = b0*x[n] + b1*x[n-1] + b2*x[n-2] - a1*y[n-1] - a2*y[n-2]

    for (int i = 0; i < numSamples; i++) {
        // Read current input sample (interleaved, channel 0 for now)
        float x0 = input[i * 2]; // Assuming stereo interleaved, channel 0

        // Compute filter output
        float y0 = m_b0 * x0 + m_b1 * m_x1 + m_b2 * m_x2 - m_a1 * m_y1 - m_a2 * m_y2;

        // Store state for next sample
        m_x2 = m_x1;
        m_x1 = x0;
        m_y2 = m_y1;
        m_y1 = y0;

        // Write output (channel 0)
        output[i * 2] = y0;
    }
}

void Filter::setCutoffFrequency(float freq) {
    m_cutoffFrequency = std::max(20.0f, std::min(freq, 20000.0f));
    reconfigure(m_sampleRate);
}

float Filter::getCutoffFrequency() const {
    return m_cutoffFrequency;
}

void Filter::setResonance(float q) {
    m_resonance = std::max(0.5f, std::min(q, 20.0f));
    reconfigure(m_sampleRate);
}

float Filter::getResonance() const {
    return m_resonance;
}

void Filter::setType(int type) {
    m_type = type % 2; // 0 or 1
    reconfigure(m_sampleRate);
}

int Filter::getType() const {
    return m_type;
}

void Filter::reset() {
    m_x1 = 0.0f;
    m_x2 = 0.0f;
    m_y1 = 0.0f;
    m_y2 = 0.0f;
}

} // namespace MorphFX