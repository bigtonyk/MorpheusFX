#include "Filter.h"

#include "MathConstants.h"

#include <algorithm>
#include <cmath>

namespace MorphFX {

namespace {

struct BiquadCoefficients {
    float a1{0.0f};
    float a2{0.0f};
    float b0{1.0f};
    float b1{0.0f};
    float b2{0.0f};
};

/// @brief Coefficients for one cutoff, resonance and type at a rate.
BiquadCoefficients coefficientsFor(float cutoffHz, float resonance, int type, int sampleRate) {
    const int rate = std::max(1, sampleRate);
    const float nyquistLimit = 0.45f * static_cast<float>(rate);
    const float cutoff = std::clamp(cutoffHz, 20.0f, std::min(20000.0f, nyquistLimit));
    const float q = std::clamp(resonance, 0.5f, 20.0f);
    const int shape = std::clamp(type, 0, 2);
    const float omega = 2.0f * kPi * cutoff / static_cast<float>(rate);
    const float sn = std::sin(omega);
    const float cs = std::cos(omega);
    const float alpha = sn / (2.0f * q);
    const float a0 = 1.0f + alpha;

    BiquadCoefficients c;
    c.a1 = (-2.0f * cs) / a0;
    c.a2 = (1.0f - alpha) / a0;
    if (shape == 0) { // low-pass
        c.b0 = ((1.0f - cs) * 0.5f) / a0;
        c.b1 = (1.0f - cs) / a0;
        c.b2 = ((1.0f - cs) * 0.5f) / a0;
    } else if (shape == 1) { // high-pass
        c.b0 = ((1.0f + cs) * 0.5f) / a0;
        c.b1 = (-(1.0f + cs)) / a0;
        c.b2 = ((1.0f + cs) * 0.5f) / a0;
    } else { // band-pass, RBJ's constant-peak form: 0 dB at the centre
        c.b0 = alpha / a0;
        c.b1 = 0.0f;
        c.b2 = -alpha / a0;
    }
    return c;
}

float magnitudeDbOf(const BiquadCoefficients& c, float frequencyHz, int sampleRate) {
    const float rate = static_cast<float>(std::max(1, sampleRate));
    const float f = std::clamp(frequencyHz, 1.0f, 0.49f * rate);
    const float omega = 2.0f * kPi * f / rate;
    const float cos1 = std::cos(omega);
    const float sin1 = std::sin(omega);
    const float cos2 = std::cos(2.0f * omega);
    const float sin2 = std::sin(2.0f * omega);
    const float numRe = c.b0 + c.b1 * cos1 + c.b2 * cos2;
    const float numIm = -(c.b1 * sin1 + c.b2 * sin2);
    const float denRe = 1.0f + c.a1 * cos1 + c.a2 * cos2;
    const float denIm = -(c.a1 * sin1 + c.a2 * sin2);
    const float num = numRe * numRe + numIm * numIm;
    const float den = denRe * denRe + denIm * denIm;
    if (den <= 0.0f) {
        return -120.0f;
    }
    return 10.0f * std::log10(std::max(num / den, 1.0e-12f));
}

} // namespace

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
    const BiquadCoefficients c =
        coefficientsFor(m_cutoffFrequency, m_resonance, m_type, m_sampleRate);
    m_a1 = c.a1;
    m_a2 = c.a2;
    m_b0 = c.b0;
    m_b1 = c.b1;
    m_b2 = c.b2;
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

float Filter::magnitudeDbAt(float frequencyHz) const {
    const BiquadCoefficients c{m_a1, m_a2, m_b0, m_b1, m_b2};
    return magnitudeDbOf(c, frequencyHz, m_sampleRate);
}

float filterMagnitudeDb(float cutoffHz, float resonance, int type, float frequencyHz,
                        int sampleRate) {
    const BiquadCoefficients c = coefficientsFor(cutoffHz, resonance, type, sampleRate);
    return magnitudeDbOf(c, frequencyHz, sampleRate);
}

} // namespace MorphFX
