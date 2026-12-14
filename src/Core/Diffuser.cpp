#include "Diffuser.h"

#include <algorithm>
#include <cmath>

namespace MorphFX {

namespace {

/// The tap lengths in milliseconds, one row per end and channel: four all-pass stages, and no
/// length on one row equals one on the other, so a mono signal leaves the channels apart. The
/// two ends share no length either, so a pair of graphs widens by two textures.
constexpr float kLengthsMs[2][2][Diffuser::kTaps] = {
    {{3.7f, 9.1f, 15.3f, 21.7f}, {5.3f, 11.9f, 18.1f, 24.7f}},   // A, left and right
    {{4.1f, 10.3f, 16.7f, 23.3f}, {6.1f, 12.7f, 19.3f, 26.9f}},  // B, left and right
};

const float* lengthsFor(DiffusionTable table, int channel) {
    const int end = table == DiffusionTable::B ? 1 : 0;
    return kLengthsMs[end][channel == 1 ? 1 : 0];
}

int framesFor(float ms, int sampleRate) {
    return std::max(1, static_cast<int>(std::lround(ms * 0.001f *
                                                    static_cast<float>(sampleRate))));
}

} // namespace

void Diffuser::prepare(int sampleRate, int numChannels, DiffusionTable table) {
    const int rate = std::max(1, sampleRate);
    m_channels = std::clamp(numChannels, 1, kMaxChannels);
    for (int ch = 0; ch < kMaxChannels; ++ch) {
        const float* lengths = lengthsFor(table, ch);
        for (int tap = 0; tap < kTaps; ++tap) {
            Stage& stage = m_stages[ch][tap];
            // A channel the format does not use keeps an empty stage: its length is 0, so
            // processSample() skips it.
            stage.length = ch < m_channels ? framesFor(lengths[tap], rate) : 0;
            stage.line.assign(static_cast<std::size_t>(stage.length), 0.0f);
            stage.write = 0;
        }
    }
}

void Diffuser::reset() {
    for (auto& channel : m_stages) {
        for (auto& stage : channel) {
            std::fill(stage.line.begin(), stage.line.end(), 0.0f);
            stage.write = 0;
        }
    }
}

void Diffuser::setCoefficient(float coefficient) {
    m_coefficient = std::clamp(coefficient, 0.0f, kMaxCoefficient);
}

float Diffuser::processSample(int channel, float input) {
    if (m_coefficient <= 0.0f) {
        return input;
    }
    const float g = m_coefficient;
    float value = input;
    for (Stage& stage : m_stages[channel]) {
        if (stage.length <= 0) {
            continue;
        }
        // A Schroeder all-pass: the line holds what was written an all-pass period ago, and
        // the output is that delayed value minus the coefficient times what this sample
        // writes back. Its gain is 1 at every frequency and its first output arrives with the
        // input, so the repeat keeps its time.
        const std::size_t write = static_cast<std::size_t>(stage.write);
        const float delayed = stage.line[write];
        const float written = value + g * delayed;
        value = delayed - g * written;
        stage.line[write] = written;
        stage.write = (stage.write + 1) % stage.length;
    }
    return value;
}

std::size_t Diffuser::getBufferBytes() const {
    std::size_t bytes = 0;
    for (const auto& channel : m_stages) {
        for (const auto& stage : channel) {
            bytes += stage.line.size() * sizeof(float);
        }
    }
    return bytes;
}

} // namespace MorphFX
