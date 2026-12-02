#include "ReverbNetwork.h"

#include "MathConstants.h"

#include <algorithm>
#include <cmath>

namespace MorphFX {

namespace {

// A line's gain never reaches one: the Householder matrix has an eigenvalue of -1, so a gain
// of 1 would hold the loop forever. 0.999 is a 20 s decay on a 53 ms line.
constexpr float kMaxLineGain = 0.999f;
// Above this cutoff the damping filter is a bypass, matching the paths' tone controls.
constexpr float kDampingOpenHz = 20000.0f;
// The share of the four lines' sum that leaves the network. Averaging rather than summing
// keeps the wet level close to the input's, so a level of 1 is a usable amount of reverb.
constexpr float kOutputScale = 0.25f;

} // namespace

void ReverbNetwork::initialize(int sampleRate, int numChannels) {
    m_sampleRate = std::max(1, sampleRate);
    m_channels = std::clamp(numChannels, 1, DelayLine::kMaxChannels);

    for (int line = 0; line < kLineCount; ++line) {
        // Each line is its own maximum: the read below asks for exactly the line's length, so
        // the allocation is the sound and no line reserves another line's time.
        m_lines[static_cast<std::size_t>(line)]
            .initialize(m_sampleRate, kLineMs[line], m_channels);
    }

    setDecaySeconds(2.0f);
    setDampingCutoff(kDampingOpenHz);
    reset();
}

void ReverbNetwork::reset() {
    for (auto& line : m_lines) {
        line.reset();
    }
    for (auto& states : m_damped) {
        for (float& state : states) {
            state = 0.0f;
        }
    }
}

void ReverbNetwork::setDecaySeconds(float seconds) {
    const float decay = std::clamp(seconds, 0.2f, 20.0f);
    for (int line = 0; line < kLineCount; ++line) {
        // 60 dB of decay in `decay` seconds means the amplitude falls to 0.001 over that time;
        // a line passes its signal once per length, so its own gain is that ratio raised to
        // length / decay.
        const float gain = std::pow(10.0f, -3.0f * kLineMs[line] * 0.001f / decay);
        m_gain[static_cast<std::size_t>(line)] = std::min(gain, kMaxLineGain);
    }
}

void ReverbNetwork::setDampingCutoff(float hz) {
    const float cutoff = std::clamp(hz, 200.0f, kDampingOpenHz);
    const bool wasDamping = m_damping;
    m_damping = cutoff < kDampingOpenHz;
    m_dampingCoefficient =
        m_damping ? 1.0f - std::exp(-2.0f * kPi * cutoff / static_cast<float>(m_sampleRate))
                  : 0.0f;

    // A bypassed filter keeps no state, so re-engaging it cannot add a sample that has been
    // sitting in the tail since before the control moved. Only the block that moves the
    // control pays for it; the engine calls this once per control block.
    if (!m_damping && wasDamping) {
        for (auto& states : m_damped) {
            for (float& state : states) {
                state = 0.0f;
            }
        }
    }
}

void ReverbNetwork::processFrame(const float* input, float* wet) {
    // Each line's input for this frame, one entry per channel, written after the reads so the
    // matrix always mixes causal signals.
    float lineInput[kLineCount][DelayLine::kMaxChannels]{};

    for (int ch = 0; ch < m_channels; ++ch) {
        float damped[kLineCount];  // every entry is written below
        for (int line = 0; line < kLineCount; ++line) {
            const float read = m_lines[static_cast<std::size_t>(line)]
                                   .readSample(ch, kLineMs[line]);
            if (m_damping) {
                float& state = m_damped[line][ch];
                state += m_dampingCoefficient * (read - state);
                damped[line] = state;
            } else {
                damped[line] = read;
            }
        }

        // Householder: y = x - sum(x) / 2. One sum for the four lines, one subtraction each.
        const float sum = damped[0] + damped[1] + damped[2] + damped[3];
        const float shared = 0.5f * sum;
        for (int line = 0; line < kLineCount; ++line) {
            const float mixed = damped[line] - shared;
            lineInput[line][ch] =
                input[ch] + mixed * m_gain[static_cast<std::size_t>(line)];
        }

        wet[ch] = kOutputScale * sum;
    }

    for (int line = 0; line < kLineCount; ++line) {
        m_lines[static_cast<std::size_t>(line)].pushFrame(lineInput[line]);
    }
}

std::size_t ReverbNetwork::bytesFor(int sampleRate, int numChannels) {
    std::size_t bytes = 0;
    for (const float ms : kLineMs) {
        bytes += DelayLine::bytesFor(sampleRate, ms, numChannels);
    }
    return bytes;
}

std::size_t ReverbNetwork::getBufferBytes() const {
    std::size_t bytes = 0;
    for (const auto& line : m_lines) {
        bytes += static_cast<std::size_t>(line.getBufferFrames()) *
                 static_cast<std::size_t>(line.getChannels()) * sizeof(float);
    }
    return bytes;
}

} // namespace MorphFX
