#include "CoreEngine.h"
#include "DelayLine.h"
#include "LFO.h"
#include "Filter.h"
#include <cmath>
#include <memory>

namespace MorphFX {

CoreEngine::CoreEngine()
    : m_delayA(std::make_unique<DelayLine>())
    , m_delayB(std::make_unique<DelayLine>())
    , m_lfo(std::make_unique<LFO>())
    , m_filter(std::make_unique<Filter>())
    , m_morphPosition(0.0f)
    , m_morphCurve(0.5f)
{
}

CoreEngine::~CoreEngine() {
    release();
}

bool CoreEngine::create(int sampleRate, int blockSize, int numChannels) {
    m_sampleRate = sampleRate;
    m_blockSize = blockSize;
    m_numChannels = numChannels;
    m_isPrepared = false;

    // Initialize delay line A with max delay of 2 seconds at current sample rate
    float maxDelayMs = 2000.0f; // 2 second max delay
    m_delayA->initialize(sampleRate, maxDelayMs);

    // Initialize delay line B with max delay of 2 seconds at current sample rate
    m_delayB->initialize(sampleRate, maxDelayMs);

    // Initialize LFO
    m_lfo->initialize(sampleRate);

    // Initialize filter
    m_filter->initialize(sampleRate);

    m_isPrepared = true;
    return true;
}

void CoreEngine::prepare(int sampleRate, int blockSize, int numChannels) {
    m_sampleRate = sampleRate;
    m_blockSize = blockSize;
    m_numChannels = numChannels;

    // Reconfigure delay line A with new sample rate
    m_delayA->reconfigure(sampleRate);

    // Reconfigure delay line B with new sample rate
    m_delayB->reconfigure(sampleRate);

    // Reconfigure LFO with new sample rate
    m_lfo->reconfigure(sampleRate);

    // Reconfigure filter with new sample rate
    m_filter->reconfigure(sampleRate);

    m_isPrepared = true;
}

void CoreEngine::process(const float* input, float* output, int numSamples) {
    // Real-time safe: no allocations, no blocking ops, no I/O, no logging

    // Process delay line A
    m_delayA->process(input, output, numSamples);

    // Process delay line B (with cross-feedback from A)
    // Apply feedback from A to B before processing B
    float feedbackB = m_feedbackB * output[m_numChannels - 1]; // simplified: use last sample
    // Note: In a full implementation, we'd have separate input for B with feedback mixed in

    // Process delay line B
    m_delayB->process(input, output, numSamples);

    // Process LFO (generate modulation)
    m_lfo->process(output, numSamples);

    // Process filter
    m_filter->process(output, numSamples);
}

void CoreEngine::reset() {
    m_delayA->reset();
    m_delayB->reset();
    m_lfo->reset();
    m_filter->reset();
    m_morphPosition = 0.0f;
}

void CoreEngine::release() {
    m_delayA->reset();
    m_delayB->reset();
    m_lfo->reset();
    m_filter->reset();
    m_isPrepared = false;
}

void CoreEngine::setDelayTimeA(float ms) {
    m_delayA->setDelayTime(ms);
}

float CoreEngine::getDelayTimeA() const {
    return m_delayA->getDelayTime();
}

void CoreEngine::setDelayTimeB(float ms) {
    m_delayB->setDelayTime(ms);
}

float CoreEngine::getDelayTimeB() const {
    return m_delayB->getDelayTime();
}

void CoreEngine::setLFOFrequency(float freq) {
    m_lfo->setFrequency(freq);
}

float CoreEngine::getLFOFrequency() const {
    return m_lfo->getFrequency();
}

void CoreEngine::setFilterCutoff(float freq) {
    m_filter->setCutoffFrequency(freq);
}

float CoreEngine::getFilterCutoff() const {
    return m_filter->getCutoffFrequency();
}

void CoreEngine::setMorphPosition(float pos) {
    m_morphPosition = std::max(0.0f, std::min(pos, 1.0f));
}

float CoreEngine::getMorphPosition() const {
    return m_morphPosition;
}

void CoreEngine::setMorphCurve(float curve) {
    m_morphCurve = std::max(0.0f, std::min(curve, 1.0f));
}

float CoreEngine::getMorphCurve() const {
    return m_morphCurve;
}

} // namespace MorphFX