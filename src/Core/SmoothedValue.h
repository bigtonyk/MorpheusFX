#pragma once

#include <algorithm>
#include <cmath>

namespace MorphFX {

/// @brief Linear parameter ramp.
///
/// The control thread sets targets; the audio thread owns the current value and
/// advances the ramp. next() performs no allocation, locking or I/O, so it is
/// real-time safe.
///
/// A ramp always spans the configured number of samples, so a large jump is
/// spread over the smoothing time instead of producing a discontinuity. A
/// target change during a ramp restarts the ramp from the current value, which
/// keeps the slope continuous.
class SmoothedValue {
public:
    /// @brief Jump to a value without ramping (prepare, reset, initial state).
    void reset(float value) {
        m_current = value;
        m_target = value;
        m_increment = 0.0f;
        m_remaining = 0;
    }

    void setSampleRate(int sampleRate) {
        m_sampleRate = std::max(1, sampleRate);
        updateRampLength();
    }

    void setSmoothingTimeMs(float smoothingMs) {
        m_smoothingMs = std::max(0.0f, smoothingMs);
        updateRampLength();
    }

    /// @brief Start a ramp towards a new value. Audio thread only.
    void setTarget(float value) {
        if (value == m_target) {
            return;
        }
        m_target = value;

        if (m_rampSamples <= 0) {
            m_current = value;
            m_increment = 0.0f;
            m_remaining = 0;
            return;
        }

        m_increment = (value - m_current) / static_cast<float>(m_rampSamples);
        if (m_increment == 0.0f) {
            m_remaining = 0;
            return;
        }
        m_remaining = m_rampSamples;
    }

    /// @brief Advance one sample and return the current value.
    float next() {
        if (m_remaining > 0) {
            m_current += m_increment;
            --m_remaining;
            if (m_remaining == 0) {
                m_current = m_target;
                m_increment = 0.0f;
            }
        }
        return m_current;
    }

    /// @brief Advance `samples` samples and return the resulting value.
    float advance(int samples) {
        for (int i = 0; i < samples; ++i) {
            next();
        }
        return m_current;
    }

    /// @brief Jump to the current target, abandoning any ramp.
    float snapToTarget() {
        m_current = m_target;
        m_increment = 0.0f;
        m_remaining = 0;
        return m_current;
    }

    float getCurrent() const { return m_current; }
    float getTarget() const { return m_target; }
    bool isSmoothing() const { return m_remaining > 0; }
    int getRampSamples() const { return m_rampSamples; }

private:
    void updateRampLength() {
        const float samples =
            m_smoothingMs * static_cast<float>(m_sampleRate) / 1000.0f;
        m_rampSamples = static_cast<int>(std::lround(samples));
        if (m_rampSamples < 0) {
            m_rampSamples = 0;
        }
        // A ramp already in flight keeps its increment; the new length applies
        // to the next target change.
    }

    int m_sampleRate{44100};
    float m_smoothingMs{0.0f};
    int m_rampSamples{0};
    float m_current{0.0f};
    float m_target{0.0f};
    float m_increment{0.0f};
    int m_remaining{0};
};

} // namespace MorphFX
