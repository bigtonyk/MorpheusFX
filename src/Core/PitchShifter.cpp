#include "PitchShifter.h"

#include "MathConstants.h"

#include <algorithm>
#include <cmath>

namespace MorphFX {

void PitchShifter::initialize(int sampleRate, int numChannels) {
    m_sampleRate = std::max(1, sampleRate);
    m_channels = std::clamp(numChannels, 1, DelayLine::kMaxChannels);

    // The line holds the whole span the heads can ask for, and nothing more.
    m_line.initialize(m_sampleRate, kMaxDelayMs, m_channels);

    updateSweep();
    reset();
}

void PitchShifter::reset() {
    m_line.reset();
    m_phase = 0.5f;
}

void PitchShifter::setSemitones(float semitones) {
    m_semitones = std::clamp(semitones, -kMaxSemitones, kMaxSemitones);
    updateSweep();
}

void PitchShifter::setLevel(float level) {
    const float clamped = std::clamp(level, 0.0f, 1.0f);

    // On the way down to 0, and only then: the line and the phase are cleared once, so a
    // module that is turned back up cannot replay anything from before the drop. The line
    // itself stays allocated - nothing is freed on the audio thread.
    if (clamped == 0.0f && m_level != 0.0f) {
        reset();
    }

    m_level = clamped;
}

void PitchShifter::updateSweep() {
    const float ratio = std::pow(2.0f, m_semitones / 12.0f);
    const float deviation = std::abs(ratio - 1.0f);

    // Full span from half a semitone outwards. Below that the span follows the deviation, so
    // the span and the distance a sweep has to cover shrink together: a ratio of exactly 1
    // leaves both heads on the centre, and the sweep's period settles at 2W / 0.0293 rather
    // than growing without bound.
    m_spanMs = kMaxDelayMs * std::min(1.0f, deviation / kFullSpanDeviation);
    m_direction = ratio >= 1.0f ? -1.0f : 1.0f;

    const double spanSamples = static_cast<double>(m_spanMs) * m_sampleRate / 1000.0;
    // The delay has to move by |r - 1| samples per frame for the head to read at the ratio,
    // and one whole phase moves it by the span. At a ratio of exactly 1 the span is 0 and
    // there is nothing to move.
    m_increment = spanSamples > 0.0 ? static_cast<double>(deviation) / spanSamples : 0.0;
}

float PitchShifter::delayMsForPhase(float phase) const {
    return kLatencyMs + m_direction * m_spanMs * (phase - 0.5f);
}

float PitchShifter::gainForPhase(float phase) {
    return 0.5f * (1.0f - std::cos(2.0f * kPi * phase));
}

void PitchShifter::pushFrame(const float* frame) {
    m_line.pushFrame(frame);
}

void PitchShifter::processFrame(const float* input, float* shifted, float* delayedDry) {
    if (m_level <= 0.0f) {
        // A true bypass: no reads and no writes, so nothing is added and nothing is buffered.
        for (int ch = 0; ch < m_channels; ++ch) {
            shifted[ch] = 0.0f;
            delayedDry[ch] = input[ch];
        }
        return;
    }

    // The pair sits half a sweep apart. Half a phase is what the sweep's own span covers in
    // that half, and the two windows sum to 1, so the second gain is one minus the first.
    const float phaseA = static_cast<float>(m_phase);
    const float phaseB = phaseA < 0.5f ? phaseA + 0.5f : phaseA - 0.5f;
    const float delayA = delayMsForPhase(phaseA);
    const float delayB = delayMsForPhase(phaseB);
    const float gainA = gainForPhase(phaseA);
    const float gainB = 1.0f - gainA;

    for (int ch = 0; ch < m_channels; ++ch) {
        // The dry leaves at the reported latency, which is where the wet's arrivals are
        // centred: the mix has to sound like one sound, not like a slapback.
        delayedDry[ch] = m_line.readSample(ch, kLatencyMs);
        const float a = m_line.readSample(ch, delayA);
        const float b = m_line.readSample(ch, delayB);
        shifted[ch] = m_level * (gainA * a + gainB * b);
    }

    // Written after every read, so all three heads see causal samples.
    m_line.pushFrame(input);

    m_phase += m_increment;
    if (m_phase >= 1.0) {
        m_phase -= 1.0;
    }
}

int PitchShifter::getLatencySamples() const {
    if (!isEngaged()) {
        return 0;
    }
    return latencyFor(m_sampleRate);
}

int PitchShifter::latencyFor(int sampleRate) {
    return static_cast<int>(
        std::lround(static_cast<double>(kLatencyMs) * std::max(1, sampleRate) / 1000.0));
}

bool PitchShifter::isEngaged() const {
    return m_level > 0.0f;
}

std::size_t PitchShifter::bytesFor(int sampleRate, int numChannels) {
    return DelayLine::bytesFor(sampleRate, kMaxDelayMs, numChannels);
}

std::size_t PitchShifter::getBufferBytes() const {
    return m_line.getBufferBytes();
}

} // namespace MorphFX
