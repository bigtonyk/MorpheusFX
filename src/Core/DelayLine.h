#pragma once

#include <cstddef>
#include <vector>

namespace MorphFX {

/// @brief Bounded, channel-aware delay line with linear interpolation.
///
/// Real-time contract: initialize()/reconfigure() own all memory.
/// readSample() and pushFrame() never allocate, lock, or throw, so they are
/// safe to call from the audio thread.
class DelayLine {
public:
    /// Maximum number of channels this line supports.
    static constexpr int kMaxChannels = 2;

    /// @brief Allocate for a sample rate, maximum delay and channel count.
    /// Call from prepare(), never from the audio callback.
    /// @param sampleRate Sample rate in Hz
    /// @param maxDelayMs Maximum delay time in milliseconds
    /// @param numChannels Channel count (clamped to 1..kMaxChannels)
    void initialize(int sampleRate, float maxDelayMs, int numChannels = 1);

    /// @brief Reallocate for a new sample rate, preserving the delay time in ms.
    /// Allocates and clears buffered audio: call from prepare() only.
    void reconfigure(int sampleRate);

    /// @brief Convenience block processing. Output is the wet (delayed) signal
    /// only; dry/wet mixing belongs to the engine.
    /// @note Reads before writing each frame, so the minimum effective delay is
    /// one sample even at a requested delay of 0 ms.
    void process(const float* input, float* output, int numFrames);

    /// @brief Read one interpolated sample `delayMs` behind the write head.
    /// Does not advance any state.
    /// @param channel Channel index (clamped to the configured channel count)
    /// @param delayMs Delay in milliseconds (clamped to 1 sample..maxDelayMs)
    float readSample(int channel, float delayMs) const;

    /// @brief Read one raw sample `framesBehind` frames behind the write head.
    /// Does not interpolate or advance any state: the reverse reader reads whole frames at
    /// unit speed.
    /// @param channel Channel index (clamped to the configured channel count)
    /// @param framesBehind Whole frames behind the write head (at least 1)
    float readFrameBehind(int channel, int framesBehind) const;

    /// @brief Write one interleaved frame and advance the write head.
    /// @param frame Pointer to numChannels consecutive samples
    void pushFrame(const float* frame);

    /// @brief Set delay time in milliseconds (clamped to 0..maxDelayMs)
    void setDelayTime(float ms);

    /// @brief Current delay time in milliseconds
    float getDelayTime() const;

    int getSampleRate() const;
    int getChannels() const;

    /// @brief Buffer length in frames
    int getBufferFrames() const;

    /// @brief Bytes the line's buffer holds now (0 before initialize()).
    std::size_t getBufferBytes() const;

    /// @brief Bytes the line would hold at a sample rate, maximum delay and channel count,
    ///        without allocating: the figure a prepare-time budget is planned from.
    ///
    /// initialize() and this share one frame count, so a planned figure and an allocated one
    /// cannot drift apart.
    static std::size_t bytesFor(int sampleRate, float maxDelayMs, int numChannels);

    /// @brief Clear buffered audio and the write position; keeps parameters.
    void reset();

private:
    int wrapIndex(int index) const;
    /// @brief Frames the line allocates for a rate and maximum delay, guards included.
    static int bufferFramesFor(int sampleRate, float maxDelayMs);

    int m_sampleRate{44100};
    float m_maxDelayMs{2000.0f};
    float m_delayMs{0.0f};
    int m_channels{1};
    int m_bufferFrames{0};
    std::size_t m_writePos{0};
    std::vector<float> m_buffer; // interleaved: m_bufferFrames * m_channels
};

} // namespace MorphFX
