#include "DelayLine.h"
#include <cmath>
#include <algorithm>

namespace MorphFX {

void DelayLine::initialize(int sampleRate, float maxDelayMs) {
    m_sampleRate = sampleRate;
    m_maxDelayMs = maxDelayMs;

    // Calculate buffer size: sampleRate * maxDelayMs / 1000 samples
    // Add some overhead for interpolation
    int numSamples = static_cast<int>(std::ceil(sampleRate * maxDelayMs / 1000.0f));
    numSamples += 64; // interpolation overhead

    // Align to block size for real-time safety
    m_bufferSize = static_cast<size_t>(numSamples);
    m_buffer.resize(m_bufferSize);

    // Reset positions
    m_writePos = 0;
    m_readPos = 0;
    m_delayMs = 0.0f;
}

void DelayLine::reconfigure(int sampleRate) {
    m_sampleRate = sampleRate;
    // Recalculate but keep same buffer size for stability
    // In a full implementation, we might resize, but for Phase 1 we keep fixed buffer
    (void)sampleRate; // Use current buffer size
}

void DelayLine::process(const float* input, float* output, int numSamples) {
    // Real-time safe processing:
    // - No allocation
    // - No blocking locks
    // - No file/network I/O
    // - No JSON/XML parsing
    // - No string formatting/logging
    // - No UI updates
    // - No engine/graph object creation/destruction
    // - No exceptions
    // - No garbage collection / managed allocations

    // For this phase, we implement a simple through/dry signal with delay
    // The delay line adds the delayed signal to the output

    // Clamp delay time to valid range
    float clampedDelay = std::max(0.0f, std::min(m_delayMs, m_maxDelayMs));

    // Calculate read position based on delay time
    // readPos = writePos - (delayMs * sampleRate / 1000)
    // We need to handle circular buffer wrapping
    float sampleDelay = clampedDelay * m_sampleRate / 1000.0f;

    for (int i = 0; i < numSamples; i++) {
        // Calculate fractional read position
        float readFract = m_writePos - sampleDelay - static_cast<float>(i);

        // Wrap around buffer
        int writeInt = static_cast<int>(m_writePos) % static_cast<int>(m_bufferSize);
        if (writeInt < 0) writeInt += m_bufferSize;

        int readInt = static_cast<int>(readFract) % static_cast<int>(m_bufferSize);
        if (readInt < 0) readInt += m_bufferSize;

        // Get fractional parts for interpolation
        float frac = readFract - static_cast<float>(readInt);

        // Clamp fractional part to [0, 1]
        if (frac < 0.0f) frac = 0.0f;
        if (frac > 1.0f) frac = 1.0f;

        // Linear interpolation
        float sampleRead = m_buffer[readInt];
        if (readInt + 1 < static_cast<int>(m_bufferSize)) {
            sampleRead += (m_buffer[readInt + 1] - sampleRead) * frac;
        }

        // Dry signal (input) + wet (delayed) signal
        // For now, just pass through with delay mix
        // Mix ratio could be a parameter; default 50/50
        float mixRatio = 0.5f; // 50% delayed

        output[i] = input[i] * (1.0f - mixRatio) + sampleRead * mixRatio;
    }

    // Advance write position
    for (int i = 0; i < numSamples; i++) {
        m_buffer[m_writePos % m_bufferSize] = input[i];
        m_writePos++;
    }
}

void DelayLine::setDelayTime(float ms) {
    m_delayMs = ms;
}

float DelayLine::getDelayTime() const {
    return m_delayMs;
}

void DelayLine::reset() {
    std::fill(m_buffer.begin(), m_buffer.end(), 0.0f);
    m_writePos = 0;
    m_readPos = 0;
    m_delayMs = 0.0f;
}

} // namespace MorphFX