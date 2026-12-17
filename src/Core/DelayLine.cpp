#include "DelayLine.h"

#include <algorithm>
#include <cmath>

namespace MorphFX {

namespace {
// Guard frames so linear interpolation and the one-sample minimum delay always
// land inside the allocated buffer.
constexpr int kInterpolationMargin = 4;
constexpr int kMinimumBufferFrames = 8;
} // namespace

void DelayLine::initialize(int sampleRate, float maxDelayMs, int numChannels) {
    m_sampleRate = std::max(1, sampleRate);
    m_maxDelayMs = std::max(1.0f, maxDelayMs);
    m_channels = std::clamp(numChannels, 1, kMaxChannels);

    m_bufferFrames = bufferFramesFor(m_sampleRate, m_maxDelayMs);

    m_buffer.assign(static_cast<std::size_t>(m_bufferFrames) *
                        static_cast<std::size_t>(m_channels),
                    0.0f);
    m_writePos = 0;
    m_delayMs = 0.0f;
}

void DelayLine::reconfigure(int sampleRate) {
    // Delay time is stored in milliseconds, so only the allocation changes when
    // the sample rate does. Buffered audio cannot survive a reallocation.
    const float keptDelayMs = m_delayMs;
    const float keptMaxDelayMs = m_maxDelayMs;
    const int keptChannels = m_channels;

    initialize(sampleRate, keptMaxDelayMs, keptChannels);
    m_delayMs = keptDelayMs;
}

int DelayLine::wrapIndex(int index) const {
    if (m_bufferFrames <= 0) {
        return 0;
    }
    int wrapped = index % m_bufferFrames;
    if (wrapped < 0) {
        wrapped += m_bufferFrames;
    }
    return wrapped;
}

float DelayLine::readSample(int channel, float delayMs) const {
    if (m_buffer.empty() || m_bufferFrames <= 0) {
        return 0.0f;
    }

    const int ch = std::clamp(channel, 0, m_channels - 1);

    // One sample of minimum delay: this frame is written after it is read.
    float delaySamples = delayMs * static_cast<float>(m_sampleRate) / 1000.0f;
    const float maxSamples = static_cast<float>(m_bufferFrames - kInterpolationMargin);
    delaySamples = std::clamp(delaySamples, 1.0f, std::max(1.0f, maxSamples));

    const float readPos = static_cast<float>(m_writePos) - delaySamples;
    const int integerPart = static_cast<int>(std::floor(readPos));
    const float fraction = readPos - static_cast<float>(integerPart);

    const int i0 = wrapIndex(integerPart);
    const int i1 = wrapIndex(integerPart + 1);

    const float s0 = m_buffer[static_cast<std::size_t>(i0) * m_channels + ch];
    const float s1 = m_buffer[static_cast<std::size_t>(i1) * m_channels + ch];
    return s0 + (s1 - s0) * fraction;
}

float DelayLine::readFrameBehind(int channel, int framesBehind) const {
    if (m_buffer.empty() || m_bufferFrames <= 0) {
        return 0.0f;
    }

    const int ch = std::clamp(channel, 0, m_channels - 1);
    const int index = wrapIndex(static_cast<int>(m_writePos) - framesBehind);
    return m_buffer[static_cast<std::size_t>(index) * m_channels + ch];
}

void DelayLine::pushFrame(const float* frame) {
    if (frame == nullptr || m_buffer.empty()) {
        return;
    }

    const std::size_t base = m_writePos * static_cast<std::size_t>(m_channels);
    for (int ch = 0; ch < m_channels; ++ch) {
        m_buffer[base + static_cast<std::size_t>(ch)] = frame[ch];
    }

    m_writePos = static_cast<std::size_t>(
        wrapIndex(static_cast<int>(m_writePos) + 1));
}

void DelayLine::process(const float* input, float* output, int numFrames) {
    if (input == nullptr || output == nullptr || numFrames <= 0) {
        return;
    }

    float frame[kMaxChannels] = {0.0f, 0.0f};
    for (int i = 0; i < numFrames; ++i) {
        for (int ch = 0; ch < m_channels; ++ch) {
            const std::size_t index =
                static_cast<std::size_t>(i) * m_channels + ch;
            output[index] = readSample(ch, m_delayMs);
            frame[ch] = input[index];
        }
        pushFrame(frame);
    }
}

int DelayLine::bufferFramesFor(int sampleRate, float maxDelayMs) {
    const double frames = static_cast<double>(std::max(1, sampleRate)) *
                          static_cast<double>(std::max(1.0f, maxDelayMs)) / 1000.0;
    return std::max(static_cast<int>(std::ceil(frames)) + kInterpolationMargin,
                    kMinimumBufferFrames);
}

std::size_t DelayLine::bytesFor(int sampleRate, float maxDelayMs, int numChannels) {
    const int channels = std::clamp(numChannels, 1, kMaxChannels);
    return static_cast<std::size_t>(bufferFramesFor(sampleRate, maxDelayMs)) *
           static_cast<std::size_t>(channels) * sizeof(float);
}

std::size_t DelayLine::getBufferBytes() const {
    return static_cast<std::size_t>(m_bufferFrames) *
           static_cast<std::size_t>(m_channels) * sizeof(float);
}

void DelayLine::setDelayTime(float ms) {
    m_delayMs = std::clamp(ms, 0.0f, m_maxDelayMs);
}

float DelayLine::getDelayTime() const {
    return m_delayMs;
}

int DelayLine::getSampleRate() const {
    return m_sampleRate;
}

int DelayLine::getChannels() const {
    return m_channels;
}

int DelayLine::getBufferFrames() const {
    return m_bufferFrames;
}

void DelayLine::reset() {
    std::fill(m_buffer.begin(), m_buffer.end(), 0.0f);
    m_writePos = 0;
}

} // namespace MorphFX
