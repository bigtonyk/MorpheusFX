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

bool GraphCrossfade::prepare(int sampleRate, int blockSize, int numChannels,
                             const GraphTopology& topology,
                             const MorphConfiguration& configuration) {
    release();
    if (sampleRate <= 0 || blockSize <= 0 || numChannels <= 0) {
        return false;
    }
    if (!m_pool.prepare(sampleRate, blockSize, numChannels)) {
        return false;
    }

    const int channels = std::min(numChannels, CoreEngine::kMaxChannels);
    m_blockSize = blockSize;
    m_numChannels = channels;
    m_scratchA.assign(static_cast<std::size_t>(blockSize) * channels, 0.0f);
    m_scratchB.assign(static_cast<std::size_t>(blockSize) * channels, 0.0f);

    PreparedGraph* const first = m_pool.beginBuild();
    if (first == nullptr || !first->configure(topology, configuration) ||
        !m_pool.publish(first)) {
        release();
        return false;
    }

    m_mix = 1.0f;
    m_target = 1.0f;
    m_stepPerSample = 0.0f;
    m_transitioning = false;
    m_prepared = true;
    return true;
}

void GraphCrossfade::release() {
    m_pool.release();
    m_out.store(nullptr, std::memory_order_relaxed);
    m_outRetirable.store(false, std::memory_order_relaxed);
    m_scratchA.clear();
    m_scratchB.clear();
    m_blockSize = 0;
    m_numChannels = 0;
    m_prepared = false;
    m_transitioning = false;
}

void GraphCrossfade::adoptPending() {
    PreparedGraph* const previous = m_pool.active();
    PreparedGraph* const adopted = m_pool.acquire();
    if (adopted == nullptr) {
        return;
    }

    m_out.store(previous, std::memory_order_release);
    m_outRetirable.store(false, std::memory_order_relaxed);

    // The fade belongs to the pair: a new incoming graph restarts it at 0, so the
    // output stays on the graph that was already rendering. With nothing to fade
    // from, the first graph plays alone.
    m_mix = (previous == nullptr) ? 1.0f : 0.0f;
    m_target = m_mix;
    m_stepPerSample = 0.0f;
    m_transitioning = false;
}

bool GraphCrossfade::beginChange(const GraphTopology& topology,
                                 const MorphConfiguration& configuration) {
    if (!m_prepared) {
        return false;
    }
    // A change is only meaningful when the previous one is finished and retired:
    // the pool has two slots, and a third state would need a third.
    if (m_out.load(std::memory_order_acquire) != nullptr) {
        return false;
    }
    if (m_pool.hasPending()) {
        return false;
    }
    // Checked here so the build slot is never left reserved by a refused
    // configuration: configure() only fails for an invalid topology or an
    // unprepared engine, and the engine comes from beginBuild().
    if (validateTopology(topology) != GraphError::None) {
        return false;
    }

    PreparedGraph* const graph = m_pool.beginBuild();
    if (graph == nullptr) {
        return false;
    }

    if (!graph->configure(topology, configuration) || !m_pool.publish(graph)) {
        m_pool.abandonBuild();
        return false;
    }
    return true;
}

bool GraphCrossfade::collectRetired() {
    if (m_out.load(std::memory_order_acquire) == nullptr) {
        return false;
    }
    if (!m_outRetirable.load(std::memory_order_acquire)) {
        return false;
    }

    // Frees the graph the audio thread replaced; it was recorded as replaced by
    // the same adoption that made the incoming graph current.
    if (m_pool.reclaim() == nullptr) {
        return false;
    }

    m_out.store(nullptr, std::memory_order_release);
    m_outRetirable.store(false, std::memory_order_relaxed);
    return true;
}

void GraphCrossfade::reset() {
    if (PreparedGraph* const incoming = m_pool.active()) {
        incoming->engine().reset();
    }
    if (PreparedGraph* const outgoing = m_out.load(std::memory_order_acquire)) {
        outgoing->engine().reset();
    }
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

    PreparedGraph* const incoming = m_pool.active();
    const int sampleRate = (incoming != nullptr) ? incoming->engine().getSampleRate() : 44100;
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

    // Adoption happens between blocks, never inside one.
    adoptPending();

    PreparedGraph* const incoming = m_pool.active();
    if (incoming == nullptr) {
        return;
    }
    PreparedGraph* const outgoing = m_out.load(std::memory_order_acquire);

    int offset = 0;
    while (offset < numSamples) {
        const int frames = std::min(m_blockSize, numSamples - offset);
        const std::size_t blockOffset = static_cast<std::size_t>(offset) * m_numChannels;

        if (m_mode == TransitionMode::DualGraphCrossfade) {
            incoming->engine().process(input + blockOffset, m_scratchB.data(), frames);
            if (outgoing != nullptr) {
                outgoing->engine().process(input + blockOffset, m_scratchA.data(), frames);
            }

            for (int frame = 0; frame < frames; ++frame) {
                // One step per sample, so a move is smooth inside the block too.
                advanceMix();

                const std::size_t frameOffset =
                    static_cast<std::size_t>(frame) * m_numChannels;

                if (outgoing == nullptr) {
                    for (int channel = 0; channel < m_numChannels; ++channel) {
                        const std::size_t index =
                            frameOffset + static_cast<std::size_t>(channel);
                        output[blockOffset + index] = m_scratchB[index];
                    }
                    continue;
                }

                const CrossfadeGains gains = equalPowerGains(m_mix);
                for (int channel = 0; channel < m_numChannels; ++channel) {
                    const std::size_t index =
                        frameOffset + static_cast<std::size_t>(channel);
                    output[blockOffset + index] =
                        m_scratchA[index] * gains.a + m_scratchB[index] * gains.b;
                }
            }
        } else {
            // Fallback: one graph at a time. The outgoing graph fades out and the
            // incoming one fades in, both through silence at the midpoint, so the
            // cost is one graph plus the envelope instead of two graphs plus the
            // mix.
            const float mixEnd = mixAfter(frames);
            const bool needA =
                outgoing != nullptr && std::min(m_mix, mixEnd) < 0.5f;
            const bool needB = (outgoing == nullptr) || std::max(m_mix, mixEnd) >= 0.5f;
            if (needA) {
                outgoing->engine().process(input + blockOffset, m_scratchA.data(), frames);
            }
            if (needB) {
                incoming->engine().process(input + blockOffset, m_scratchB.data(), frames);
            }

            for (int frame = 0; frame < frames; ++frame) {
                advanceMix();
                const float progress = m_mix;

                const std::size_t frameOffset =
                    static_cast<std::size_t>(frame) * m_numChannels;

                if (outgoing == nullptr) {
                    for (int channel = 0; channel < m_numChannels; ++channel) {
                        const std::size_t index =
                            frameOffset + static_cast<std::size_t>(channel);
                        output[blockOffset + index] = m_scratchB[index];
                    }
                    continue;
                }

                // Linear envelope: 1 -> 0 over the first half, 0 -> 1 over the
                // second, so both halves meet at silence. No trig here: the
                // fallback exists to be cheap, and a linear ramp's per-sample
                // step is 2/duration, which is far below any click threshold.
                const bool onA = progress < 0.5f;
                const std::vector<float>& source = onA ? m_scratchA : m_scratchB;
                const float gain =
                    onA ? (1.0f - 2.0f * progress) : (2.0f * progress - 1.0f);
                for (int channel = 0; channel < m_numChannels; ++channel) {
                    const std::size_t index =
                        frameOffset + static_cast<std::size_t>(channel);
                    output[blockOffset + index] = source[index] * gain;
                }
            }
        }

        offset += frames;
    }

    // The outgoing graph is finished once the pair sits on the incoming one: the
    // control thread may now free it.
    if (outgoing != nullptr && !m_transitioning && m_mix >= 1.0f) {
        m_outRetirable.store(true, std::memory_order_release);
    }
}

} // namespace MorphFX
