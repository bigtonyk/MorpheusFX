#pragma once

#include <memory>
#include <vector>

namespace MorphFX {

// Defined in their own translation units; held incomplete here so the engine
// header stays lightweight. The destructor is out-of-line in CoreEngine.cpp.
class DelayLine;
class LFO;
class Filter;

/// @brief Host-independent morphing DSP engine.
///
/// Real-time contract: prepare() owns all memory; process() performs no
/// allocation, locking, I/O or exception handling. Internally the audio is
/// chunked to the prepared block size so any host block size is accepted.
class CoreEngine {
public:
    /// Maximum supported channel count.
    static constexpr int kMaxChannels = 2;
    /// Maximum delay time for either path, in milliseconds.
    static constexpr float kMaxDelayMs = 2000.0f;

    CoreEngine();
    ~CoreEngine();

    /// @brief Initialise the engine. Allocates: call from prepare, not process.
    /// @return true when the engine is ready to process
    bool create(int sampleRate, int blockSize, int numChannels);

    /// @brief (Re)allocate for a new sample rate, block size or channel count.
    void prepare(int sampleRate, int blockSize, int numChannels);

    /// @brief Process interleaved float32 audio, in place or out of place.
    /// @param input Interleaved input (numSamples frames * channel count)
    /// @param output Interleaved output
    /// @param numSamples Frame count (any size; chunked internally)
    void process(const float* input, float* output, int numSamples);

    /// @brief Clear all DSP state. Parameter values are preserved.
    void reset();

    /// @brief Release prepared resources.
    void release();

    // Delay paths
    void setDelayTimeA(float ms);
    void setDelayTimeB(float ms);
    float getDelayTimeA() const;
    float getDelayTimeB() const;

    // Bounded feedback
    void setFeedbackA(float gain);
    void setFeedbackB(float gain);
    void setCrossFeedback(float gain);
    float getFeedbackA() const;
    float getFeedbackB() const;
    float getCrossFeedback() const;

    // Modulation
    void setLFOFrequency(float freq);
    float getLFOFrequency() const;
    /// @brief LFO to delay-A time depth in milliseconds (0 = no modulation).
    void setModulationDepth(float ms);
    float getModulationDepth() const;

    // Filter
    void setFilterCutoff(float freq);
    float getFilterCutoff() const;

    // Morph
    /// @param pos 0 = path A, 1 = path B
    void setMorphPosition(float pos);
    float getMorphPosition() const;
    void setMorphCurve(float curve);
    float getMorphCurve() const;

private:
    void allocateBuffers(int blockSize);
    void processChunk(const float* input, float* output, int numFrames);

    int m_sampleRate{44100};
    int m_blockSize{512};
    int m_numChannels{1};
    bool m_isPrepared{false};

    std::unique_ptr<DelayLine> m_delayA;
    std::unique_ptr<DelayLine> m_delayB;
    std::unique_ptr<LFO> m_lfo;
    std::unique_ptr<Filter> m_filter;

    float m_selfFeedbackA{0.0f};
    float m_selfFeedbackB{0.0f};
    float m_crossFeedback{0.0f};
    float m_modulationDepthMs{0.0f};

    std::vector<float> m_modBuffer; // LFO output for one chunk, never audio

    float m_morphPosition{0.0f};
    float m_morphCurve{0.5f};
};

} // namespace MorphFX
