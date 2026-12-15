#pragma once

#include "DelayLine.h"

#include <cstddef>

namespace MorphFX {

/// @brief Two read heads on one delay line: the in-house pitch shifter Phase 4 S6 ships.
///
/// A head reads the line at a delay that moves at the shift ratio `r = 2^(semitones/12)` - the
/// rate the read position walks through the input - so the delay has to travel the whole span
/// and start again. One head would run out of line at that point, so two share the work: they
/// sit half a sweep apart, and a raised-cosine gain pair that sums to 1 across the swap hides
/// the jump. Both channels read the same positions with the same gains, so a stereo pair stays
/// coherent to the last bit.
///
/// The head's delay runs from `L - W` to `L + W`, and its gain is 1 where the delay is `L`.
/// The window is therefore symmetric about `L`: the delay a steady signal lives at averages to
/// `L` and never strays more than `W` from it. `L = W = 50 ms`, and `L` is what the module
/// reports - the delayed dry leaves at exactly those frames, so the mix of dry and shifted has
/// no reason to pull apart, and the adapter has one number to hand the host.
///
/// The sweep's span is `2W` from half a semitone up. Below that it shrinks with the deviation
/// from unity, which makes a ratio of exactly 1 put both heads on the centre: the module is
/// then a plain `L` delay instead of a comb of two copies `W` apart, with no second code path
/// in processFrame(). The same schedule stops the sweep's period growing without bound as the
/// shift approaches nothing.
///
/// Real-time contract: initialize() allocates and reset() clears; processFrame() and the two
/// setters only do arithmetic. Reaching a level of 0 clears the line and the head phase once,
/// as the reverb clears its tail, and the line stays allocated and prepared. A bypassed module
/// reads and writes nothing, renders nothing stale, and reports 0 frames.
class PitchShifter {
public:
    /// @brief The window: half the sweep's span, and the module's reported latency.
    static constexpr float kWindowMs = 50.0f;

    /// @brief The latency the module reports and its delayed dry leaves at, `L`.
    static constexpr float kLatencyMs = kWindowMs;

    /// @brief The longest delay the heads ask for, `L + W`. The line is no longer than this.
    static constexpr float kMaxDelayMs = 2.0f * kWindowMs;

    /// @brief Allocate the line, prepare the sweep and clear the module.
    /// @param sampleRate Sample rate in Hz
    /// @param numChannels Channel count (each channel reads the same positions, 1..kMaxChannels)
    void initialize(int sampleRate, int numChannels);

    /// @brief Clear the line and the head phase. Keeps the controls and the allocation.
    void reset();

    /// @brief The shift in semitones, -12..+12, 0 by default.
    ///
    /// The setter is where the sweep is prepared: the span, its direction and the phase
    /// advance per frame all come from the ratio, so processFrame() only adds and multiplies.
    void setSemitones(float semitones);

    /// @brief The blend against the module's own delayed dry, 0..1. 0 is the bypass.
    ///
    /// Reaching 0 clears the line and the head phase, and that is the only place the clearing
    /// happens: a module that was bypassed cannot replay audio from before the drop.
    void setLevel(float level);

    /// @brief Write one frame to the line without reading it.
    ///
    /// A bypassed module reads nothing, so its line would be empty at the moment it engages
    /// and its first 50 ms would be silence. A caller that keeps the line warm with this call
    /// has recent audio to read on the first engaged frame.
    void pushFrame(const float* frame);

    /// @brief One frame: read both heads, blend them, read the delayed dry, then write.
    /// @param input The frame's input, one sample per channel (read only)
    /// @param shifted Receives the shifted signal, already scaled by the level
    /// @param delayedDry Receives the input delayed by the reported latency, or the input
    ///                   itself while the module is bypassed
    void processFrame(const float* input, float* shifted, float* delayedDry);

    /// @brief Frames of latency to report: `L` while engaged, 0 while bypassed.
    int getLatencySamples() const;

    /// @brief The frames an engaged shifter reports at a rate, without a module to ask.
    ///
    /// The worst case a graph can report, which is the alignment buffer a transition between
    /// two graphs has to size for (S12b).
    static int latencyFor(int sampleRate);

    /// @brief Whether a level above 0 has the module running.
    bool isEngaged() const;

    /// @brief Bytes of delay-line storage the module owns: the memory it really costs.
    std::size_t getBufferBytes() const;

    /// @brief Bytes the line would hold at a rate and channel count, without allocating:
    ///        the figure the engine's prepare-time budget plans from.
    static std::size_t bytesFor(int sampleRate, int numChannels);

private:
    /// @brief The delay one head reads at, for a phase in 0..1.
    ///
    /// The span is centred on the latency, so the two ends of a sweep are `L - span/2` and
    /// `L + span/2`, and a zero span puts every phase on `L`.
    float delayMsForPhase(float phase) const;

    /// @brief The raised-cosine window at a phase in 0..1: 1 in the middle, 0 at both ends.
    static float gainForPhase(float phase);

    /// @brief Recompute the span, its direction and the phase advance from the shift.
    void updateSweep();

    /// The shift's range. The sweep's span assumes a deviation of at most 1, a ratio of 2.
    static constexpr float kMaxSemitones = 12.0f;

    /// The deviation from unity at which the sweep takes its full span: half a semitone,
    /// 2^(0.5/12) - 1. Below it the span shrinks in proportion, which is what makes unity
    /// exact rather than a slow chorus.
    static constexpr float kFullSpanDeviation = 0.029302237f;

    DelayLine m_line;
    float m_semitones{0.0f};
    float m_level{0.0f};
    /// Where the pair is in its sweep, 0..1. Half is both heads at the centre when the span is
    /// 0, so the module starts where a ratio of 1 would leave it.
    ///
    /// Double precision, as the LFO's phase is: a sweep is thousands of additions of a small
    /// number, and in single precision the phase had drifted far enough after a single 0.4 s
    /// sweep to put the window's peak two samples off `L`.
    double m_phase{0.5};
    /// The span the heads sweep, in milliseconds: `2W` at half a semitone and beyond.
    float m_spanMs{0.0f};
    /// How far the phase advances per frame, so the delay moves by `|r - 1|` samples.
    double m_increment{0.0};
    /// Which way the delay moves: -1 for a shift up, +1 for a shift down.
    float m_direction{-1.0f};
    int m_sampleRate{44100};
    int m_channels{1};
};

} // namespace MorphFX
