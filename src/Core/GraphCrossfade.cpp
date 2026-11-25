#include "GraphCrossfade.h"

#include "MathConstants.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace MorphFX {

CrossfadeGains equalPowerGains(float mix) {
    const float position = std::clamp(mix, 0.0f, 1.0f);
    // Exact endpoints: a completed transition must be the target graph alone.
    if (position <= 0.0f) {
        return {1.0f, 0.0f};
    }
    if (position >= 1.0f) {
        return {0.0f, 1.0f};
    }
    const double angle = static_cast<double>(position) * (kPiDouble * 0.5);
    return {static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle))};
}

TransitionMode chooseTransitionMode(const TransitionBudget& budget) {
    // A NaN budget fails the comparison and takes the cheaper path.
    return (budget.maxGraphEquivalents >= kDualGraphCostRatio)
               ? TransitionMode::DualGraphCrossfade
               : TransitionMode::SingleGraphSwap;
}

bool GraphCrossfade::prepare(int sampleRate, int blockSize, int numChannels) {
    if (sampleRate <= 0 || blockSize <= 0 || numChannels <= 0) {
        return false;
    }

    const int channels = std::min(numChannels, CoreEngine::kMaxChannels);
    if (!m_graphA.create(sampleRate, blockSize, channels) ||
        !m_graphB.create(sampleRate, blockSize, channels)) {
        release();
        return false;
    }

    m_blockSize = blockSize;
    m_numChannels = channels;
    m_scratchA.assign(static_cast<std::size_t>(blockSize) * channels, 0.0f);
    m_scratchB.assign(static_cast<std::size_t>(blockSize) * channels, 0.0f);
    m_prepared = true;
    return true;
}

void GraphCrossfade::release() {
    m_graphA.release();
    m_graphB.release();
    m_scratchA.clear();
    m_scratchB.clear();
    m_blockSize = 0;
    m_numChannels = 0;
    m_prepared = false;
    m_transitioning = false;
}

void GraphCrossfade::setMix(float mix) {
    m_mix = std::clamp(mix, 0.0f, 1.0f);
    m_target = m_mix;
    m_transitioning = false;
}

void GraphCrossfade::startTransition(float target, float durationMs) {
    m_target = std::clamp(target, 0.0f, 1.0f);

    if (m_target == m_mix || durationMs <= 0.0f) {
        m_mix = m_target;
        m_transitioning = false;
        return;
    }

    const double sampleRate = static_cast<double>(std::max(m_graphA.getSampleRate(), 1));
    const double durationSamples =
        std::max(1.0, static_cast<double>(durationMs) * 0.001 * sampleRate);
    m_stepPerSample = static_cast<float>(1.0 / durationSamples);
    m_transitioning = true;
}

void GraphCrossfade::startTransition(float target, float durationMs,
                                     const TransitionBudget& budget) {
    setMode(chooseTransitionMode(budget));
    startTransition(target, durationMs);
}

float GraphCrossfade::mixAfter(int frames) const {
    if (!m_transitioning || frames <= 0) {
        return m_mix;
    }
    const float travel = m_stepPerSample * static_cast<float>(frames);
    const float remaining = m_target - m_mix;
    if (std::fabs(remaining) <= travel) {
        return m_target;
    }
    return m_mix + ((remaining > 0.0f) ? travel : -travel);
}

void GraphCrossfade::advanceMix() {
    if (!m_transitioning) {
        return;
    }
    const float remaining = m_target - m_mix;
    if (std::fabs(remaining) <= m_stepPerSample) {
        m_mix = m_target;
        m_transitioning = false;
    } else {
        m_mix += (remaining > 0.0f) ? m_stepPerSample : -m_stepPerSample;
    }
}

void GraphCrossfade::process(const float* input, float* output, int numSamples) {
    if (!m_prepared || input == nullptr || output == nullptr || numSamples <= 0) {
        return;
    }

    int offset = 0;
    while (offset < numSamples) {
        const int frames = std::min(m_blockSize, numSamples - offset);
        const std::size_t blockOffset = static_cast<std::size_t>(offset) * m_numChannels;

        if (m_mode == TransitionMode::DualGraphCrossfade) {
            m_graphA.process(input + blockOffset, m_scratchA.data(), frames);
            m_graphB.process(input + blockOffset, m_scratchB.data(), frames);

            for (int frame = 0; frame < frames; ++frame) {
                // One step per sample, so a move is smooth inside the block too.
                advanceMix();

                const CrossfadeGains gains = equalPowerGains(m_mix);

                const std::size_t frameOffset =
                    static_cast<std::size_t>(frame) * m_numChannels;
                for (int channel = 0; channel < m_numChannels; ++channel) {
                    const std::size_t index =
                        frameOffset + static_cast<std::size_t>(channel);
                    output[blockOffset + index] =
                        m_scratchA[index] * gains.a + m_scratchB[index] * gains.b;
                }
            }
        } else {
            // Fallback: one graph at a time. A fades out and B fades in, both
            // through silence at the midpoint, so the cost is one graph plus the
            // envelope instead of two graphs plus the mix.
            const float mixEnd = mixAfter(frames);
            const bool needA = std::min(m_mix, mixEnd) < 0.5f;
            const bool needB = std::max(m_mix, mixEnd) >= 0.5f;
            if (needA) {
                m_graphA.process(input + blockOffset, m_scratchA.data(), frames);
            }
            if (needB) {
                m_graphB.process(input + blockOffset, m_scratchB.data(), frames);
            }

            for (int frame = 0; frame < frames; ++frame) {
                advanceMix();
                const float progress = m_mix;
                // Linear envelope: 1 -> 0 over the first half, 0 -> 1 over the
                // second, so both halves meet at silence. No trig here: the
                // fallback exists to be cheap, and a linear ramp's per-sample
                // step is 2/duration, which is far below any click threshold.
                const bool onA = progress < 0.5f;
                const std::vector<float>& source = onA ? m_scratchA : m_scratchB;
                const float gain =
                    onA ? (1.0f - 2.0f * progress) : (2.0f * progress - 1.0f);

                const std::size_t frameOffset =
                    static_cast<std::size_t>(frame) * m_numChannels;
                for (int channel = 0; channel < m_numChannels; ++channel) {
                    const std::size_t index =
                        frameOffset + static_cast<std::size_t>(channel);
                    output[blockOffset + index] = source[index] * gain;
                }
            }
        }

        offset += frames;
    }
}

} // namespace MorphFX
