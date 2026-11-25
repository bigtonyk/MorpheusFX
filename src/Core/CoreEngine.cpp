#include "CoreEngine.h"

#include "DelayLine.h"
#include "Filter.h"
#include "LFO.h"

#include <algorithm>
#include <cmath>

namespace MorphFX {

namespace {

// Ceiling for a single feedback gain.
constexpr float kMaxFeedbackGain = 0.9f;
// Ceiling for the combined loop gain, |self| + |cross|. Keeping it below one
// bounds the coupled feedback matrix even in the worst case.
constexpr float kMaxLoopGain = 0.95f;
// Hard output safety clamp, independent of the feedback limits.
constexpr float kOutputCeiling = 4.0f;

/// @brief Limit a cross-feedback gain so |self| + |cross| stays inside the loop
/// ceiling for both paths.
float limitCrossGain(float selfA, float selfB, float cross) {
    const float limited = std::clamp(cross, -kMaxFeedbackGain, kMaxFeedbackGain);
    const float roomA = kMaxLoopGain - std::fabs(selfA);
    const float roomB = kMaxLoopGain - std::fabs(selfB);
    const float room = std::max(0.0f, std::min(roomA, roomB));
    return std::clamp(limited, -room, room);
}

float sanitize(float value) {
    if (!std::isfinite(value)) {
        return 0.0f;
    }
    return std::clamp(value, -kOutputCeiling, kOutputCeiling);
}

} // namespace

CoreEngine::CoreEngine()
    : m_delayA(std::make_unique<DelayLine>())
    , m_delayB(std::make_unique<DelayLine>())
    , m_lfo(std::make_unique<LFO>())
    , m_filter(std::make_unique<Filter>())
{
}

CoreEngine::~CoreEngine() {
    release();
}

bool CoreEngine::create(int sampleRate, int blockSize, int numChannels) {
    prepare(sampleRate, blockSize, numChannels);
    return m_isPrepared;
}

void CoreEngine::prepare(int sampleRate, int blockSize, int numChannels) {
    m_sampleRate = std::max(1, sampleRate);
    m_blockSize = std::max(1, blockSize);
    m_numChannels = std::clamp(numChannels, 1, kMaxChannels);

    // Delay times are configured in milliseconds, so they survive a prepare().
    const float keptDelayA = m_delayA->getDelayTime();
    const float keptDelayB = m_delayB->getDelayTime();

    m_delayA->initialize(m_sampleRate, kMaxDelayMs, m_numChannels);
    m_delayB->initialize(m_sampleRate, kMaxDelayMs, m_numChannels);
    m_delayA->setDelayTime(keptDelayA);
    m_delayB->setDelayTime(keptDelayB);

    m_lfo->initialize(m_sampleRate);
    m_filter->initialize(m_sampleRate, m_numChannels);

    allocateBuffers(m_blockSize);
    m_isPrepared = true;
}

void CoreEngine::allocateBuffers(int blockSize) {
    m_modBuffer.assign(static_cast<std::size_t>(std::max(1, blockSize)), 0.0f);
}

void CoreEngine::process(const float* input, float* output, int numSamples) {
    if (!m_isPrepared || input == nullptr || output == nullptr || numSamples <= 0) {
        return;
    }

    int remaining = numSamples;
    while (remaining > 0) {
        const int chunk = std::min(remaining, m_blockSize);
        processChunk(input, output, chunk);

        const std::size_t advance = static_cast<std::size_t>(chunk) * m_numChannels;
        input += advance;
        output += advance;
        remaining -= chunk;
    }
}

void CoreEngine::processChunk(const float* input, float* output, int numFrames) {
    // The LFO writes only into its own modulation buffer: it must never touch
    // the audio buffer.
    m_lfo->process(m_modBuffer.data(), numFrames);

    const float baseDelayA = m_delayA->getDelayTime();
    const float baseDelayB = m_delayB->getDelayTime();

    float frameA[DelayLine::kMaxChannels] = {0.0f, 0.0f};
    float frameB[DelayLine::kMaxChannels] = {0.0f, 0.0f};

    for (int i = 0; i < numFrames; ++i) {
        const float modulatedDelayA = baseDelayA +
            m_modBuffer[static_cast<std::size_t>(i)] * m_modulationDepthMs;

        for (int ch = 0; ch < m_numChannels; ++ch) {
            const int index = i * m_numChannels + ch;
            const float dry = input[index];

            // Read both paths before writing either, so the cross-feedback
            // always uses the delayed (causal) signals.
            const float outA = m_delayA->readSample(ch, modulatedDelayA);
            const float outB = m_delayB->readSample(ch, baseDelayB);

            frameA[ch] = dry + m_selfFeedbackA * outA + m_crossFeedback * outB;
            frameB[ch] = dry + m_selfFeedbackB * outB + m_crossFeedback * outA;

            // Morph crossfade between the two paths (0 = A, 1 = B).
            output[index] = outA + (outB - outA) * m_morphPosition;
        }

        m_delayA->pushFrame(frameA);
        m_delayB->pushFrame(frameB);
    }

    m_filter->process(output, output, numFrames);

    const int samples = numFrames * m_numChannels;
    for (int i = 0; i < samples; ++i) {
        output[i] = sanitize(output[i]);
    }
}

void CoreEngine::reset() {
    if (m_delayA) {
        m_delayA->reset();
    }
    if (m_delayB) {
        m_delayB->reset();
    }
    if (m_lfo) {
        m_lfo->reset();
    }
    if (m_filter) {
        m_filter->reset();
    }
    std::fill(m_modBuffer.begin(), m_modBuffer.end(), 0.0f);
}

void CoreEngine::release() {
    m_modBuffer.clear();
    m_isPrepared = false;
}

void CoreEngine::setDelayTimeA(float ms) {
    m_delayA->setDelayTime(std::clamp(ms, 0.0f, kMaxDelayMs));
}

void CoreEngine::setDelayTimeB(float ms) {
    m_delayB->setDelayTime(std::clamp(ms, 0.0f, kMaxDelayMs));
}

float CoreEngine::getDelayTimeA() const {
    return m_delayA->getDelayTime();
}

float CoreEngine::getDelayTimeB() const {
    return m_delayB->getDelayTime();
}

void CoreEngine::setFeedbackA(float gain) {
    m_selfFeedbackA = std::clamp(gain, -kMaxFeedbackGain, kMaxFeedbackGain);
    m_crossFeedback = limitCrossGain(m_selfFeedbackA, m_selfFeedbackB, m_crossFeedback);
}

void CoreEngine::setFeedbackB(float gain) {
    m_selfFeedbackB = std::clamp(gain, -kMaxFeedbackGain, kMaxFeedbackGain);
    m_crossFeedback = limitCrossGain(m_selfFeedbackA, m_selfFeedbackB, m_crossFeedback);
}

void CoreEngine::setCrossFeedback(float gain) {
    m_crossFeedback = limitCrossGain(m_selfFeedbackA, m_selfFeedbackB, gain);
}

float CoreEngine::getFeedbackA() const {
    return m_selfFeedbackA;
}

float CoreEngine::getFeedbackB() const {
    return m_selfFeedbackB;
}

float CoreEngine::getCrossFeedback() const {
    return m_crossFeedback;
}

void CoreEngine::setLFOFrequency(float freq) {
    m_lfo->setFrequency(freq);
}

float CoreEngine::getLFOFrequency() const {
    return m_lfo->getFrequency();
}

void CoreEngine::setModulationDepth(float ms) {
    m_modulationDepthMs = std::clamp(ms, 0.0f, kMaxDelayMs);
}

float CoreEngine::getModulationDepth() const {
    return m_modulationDepthMs;
}

void CoreEngine::setFilterCutoff(float freq) {
    m_filter->setCutoffFrequency(freq);
}

float CoreEngine::getFilterCutoff() const {
    return m_filter->getCutoffFrequency();
}

void CoreEngine::setMorphPosition(float pos) {
    m_morphPosition = std::clamp(pos, 0.0f, 1.0f);
}

float CoreEngine::getMorphPosition() const {
    return m_morphPosition;
}

void CoreEngine::setMorphCurve(float curve) {
    m_morphCurve = std::clamp(curve, 0.0f, 1.0f);
}

float CoreEngine::getMorphCurve() const {
    return m_morphCurve;
}

} // namespace MorphFX
