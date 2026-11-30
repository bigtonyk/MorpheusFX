#pragma once

#include "Parameter.h"
#include "SmoothedValue.h"

#include <atomic>
#include <cstdint>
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
///
/// Parameter contract: parameter targets are atomic, so a control thread may
/// call setParameter() (or any named setter) while the audio thread runs
/// process(). The audio thread takes one acquire load per parameter per block
/// and moves towards the target through a per-parameter linear ramp, so no
/// unsynchronised float is ever shared between the threads.
class CoreEngine {
public:
    /// Maximum supported channel count.
    static constexpr int kMaxChannels = 2;
    /// Maximum delay time for either path, in milliseconds.
    static constexpr float kMaxDelayMs = 2000.0f;
    /// Maximum delay of the tap structure's line, in milliseconds. Shorter than the two main
    /// paths on purpose: the preflight's memory ceiling (D2) leaves about 2 MiB at 192 kHz
    /// stereo for everything Phase 4 adds, and a 500 ms line is 0.73 MiB of it, where a
    /// second 2000 ms line would be 5.86 MiB and cross the ceiling on its own.
    static constexpr float kMaxTapDelayMs = 500.0f;
    /// Frames between coefficient refreshes inside process().
    static constexpr int kControlBlockFrames = 32;

    CoreEngine();
    ~CoreEngine();

    /// @brief Initialise the engine. Allocates: call from prepare, not process.
    /// @return true when the engine is ready to process
    bool create(int sampleRate, int blockSize, int numChannels);

    /// @brief (Re)allocate for a new sample rate, block size or channel count.
    /// Parameter values are preserved and take effect without an initial ramp.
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

    // Parameter system -------------------------------------------------------

    /// @brief Set a parameter from any thread while audio is running.
    /// The value is clamped to the parameter's range; non-finite input falls
    /// back to the default. The audio thread ramps towards it.
    /// @return false for an unknown id (nothing is changed)
    bool setParameter(ParameterId id, float value);

    /// @brief Current target value of a parameter (control-thread view).
    float getParameter(ParameterId id) const;

    /// @brief Value the audio thread is using right now (diagnostics/tests).
    float getSmoothedParameter(ParameterId id) const;

    /// @brief Sample rate the engine was prepared with (44100 before create()).
    int getSampleRate() const { return m_sampleRate; }

    /// @brief Whether the engine holds prepared buffers.
    ///
    /// A released engine owns no buffers and process() intentionally leaves the
    /// output alone, so this is the engine's own answer to "may I be used?" - as
    /// distinct from a wrapper's bookkeeping about the engine.
    bool isPrepared() const { return m_isPrepared; }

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
    void syncParameterTargets();
    void snapParameters();
    /// @brief Point the envelope at its destination by offsetting that parameter's target.
    ///        Called once per chunk, after the targets are synced.
    void applyEnvelopeTarget(int frames);
    void applyFilterCoefficients(float cutoff, float resonance);
    void applyFeedbackLimit();
    void followEnvelope(float sample);

    int m_sampleRate{44100};
    int m_blockSize{512};
    int m_numChannels{1};
    bool m_isPrepared{false};

    std::unique_ptr<DelayLine> m_delayA;
    std::unique_ptr<DelayLine> m_delayB;
    /// The Modern tap structure's own line (S2): a third structure, not a third read of A or
    /// B, fed by the dry input and output through its own level.
    std::unique_ptr<DelayLine> m_tapDelay;
    std::unique_ptr<LFO> m_lfo;
    // The second oscillator modulates the echo path's delay, not the first one's.
    std::unique_ptr<LFO> m_lfo2;
    std::unique_ptr<Filter> m_filter;

    // Written by the control thread, read once per block by the audio thread.
    std::atomic<float> m_parameterTargets[kParameterCount];
    // Owned entirely by the audio thread.
    SmoothedValue m_smoothers[kParameterCount];
    std::uint64_t m_processedFrames{0};

    float m_appliedCutoff{-1.0f};
    float m_appliedResonance{-1.0f};

    // One-pole damping state for each path's feedback, per channel. Each path's delayed
    // output passes through its filter before the feedback matrix reads it, so a damped
    // repeat loses high end on every pass; with the cutoff at the top of its range the
    // filter is bypassed and the state simply follows the signal, which is what makes
    // engaging it continuous. Cleared by prepare() and reset().
    float m_toneStateA[kMaxChannels]{};
    float m_toneStateB[kMaxChannels]{};

    // Envelope follower on the input's left channel, with the coefficients that set how
    // fast it rises and falls. Its sensitivity is a parameter; the follower runs either
    // way and a sensitivity of 0 leaves the filter where it was.
    float m_envelope{0.0f};
    float m_envelopeAttack{0.0f};
    float m_envelopeRelease{0.0f};

    std::vector<float> m_modBuffer;  // LFO output for one chunk, never audio
    std::vector<float> m_modBuffer2; // second LFO, same contract
    // The input as it arrived, so the dry/wet mix can be applied after the filter
    // without assuming input and output are different buffers.
    std::vector<float> m_dryBuffer;
};

} // namespace MorphFX
