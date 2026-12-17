#pragma once

#include "Diffuser.h"
#include "GraphTopology.h"
#include "Matrix.h"
#include "Parameter.h"
#include "SmoothedValue.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace MorphFX {

// Defined in their own translation units; held incomplete here so the engine
// header stays lightweight. The destructor is out-of-line in CoreEngine.cpp.
class DelayLine;
class LFO;
class Filter;
class PitchShifter;
class ReverbNetwork;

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
    /// The reverse echo reader (17.2) uses the existing 2 s lines, so the block it reads
    /// backward is capped at 1000 ms. Longer delays keep the forward path.
    static constexpr float kMaxReverseBlockMs = 1000.0f;
    /// Maximum delay of the tap structure's line, in milliseconds. Shorter than the two main
    /// paths on purpose: the preflight's memory ceiling (D2) leaves about 2 MiB at 192 kHz
    /// stereo for everything Phase 4 adds, and a 500 ms line is 0.73 MiB of it, where a
    /// 2000 ms line would be 2.93 MiB and cross the ceiling on its own.
    static constexpr float kMaxTapDelayMs = 500.0f;
    /// Largest distance swing moves an odd repeat, in milliseconds. The two small swing
    /// lines are twice this (250 ms each), so they fit the remaining 8 MiB budget headroom.
    static constexpr float kMaxSwingShiftMs = 125.0f;
    static constexpr float kMaxSwingRouteMs = 2.0f * kMaxSwingShiftMs;
    /// The tape-stop line's maximum lag: a full press ramp and a full release ramp add
    /// 120 ms between them, and the extra 30 ms keeps the line inside the 8 MiB budget.
    static constexpr float kMaxTapeStopMs = 150.0f;
    /// How long a full press takes to reach a stop, and a release to spin back up.
    static constexpr float kTapeStopRampMs = 120.0f;
    /// Frames between coefficient refreshes inside process().
    static constexpr int kControlBlockFrames = 32;
    /// The wet tilt's split frequency and the dB each band moves at full travel (7.1).
    /// Shared with the tone curve display (15.1) so the drawing and the sound agree.
    static constexpr float kWetTiltPivotHz = 3000.0f;
    static constexpr float kWetTiltRangeDb = 6.0f;

    /// The engine's ceiling for module buffers, from Phase 4's preflight (D2): 8 MiB, which the
    /// module set comes close to spending at 192 kHz stereo, the largest format one engine
    /// takes. A format that would cross it is refused rather than allocated (S7).
    static constexpr std::size_t kEngineBudgetBytes = 8u * 1024u * 1024u;
    /// The pair ceiling for a dual-graph transition: two engines, which is what a crossfade
    /// holds. The two figures are one decision, so changing either moves both.
    static constexpr std::size_t kTransitionBudgetBytes = 2u * kEngineBudgetBytes;

    CoreEngine();
    ~CoreEngine();

    /// @brief Initialise the engine. Allocates: call from prepare, not process.
    ///
    /// @param topology the modules the engine builds; `full()` (the default) is every module,
    ///        which is what every caller before module sets had.
    /// @return true when the engine is ready to process
    bool create(int sampleRate, int blockSize, int numChannels,
                const GraphTopology& topology = GraphTopology::full());

    /// @brief (Re)allocate for a new sample rate, block size, channel count or module set.
    /// Parameter values are preserved and take effect without an initial ramp.
    ///
    /// A format whose module buffers would cross kEngineBudgetBytes, or a set that fails
    /// validateTopology(), is refused before anything is written: no allocation is made and the
    /// engine keeps the format and the set it already had, so a running engine survives a
    /// refused prepare instead of being left half-prepared.
    /// @return false when the format is over the memory budget or the set is invalid
    bool prepare(int sampleRate, int blockSize, int numChannels,
                 const GraphTopology& topology = GraphTopology::full());

    /// @brief Process interleaved float32 audio, in place or out of place.
    /// @param input Interleaved input (numSamples frames * channel count)
    /// @param output Interleaved output
    /// @param numSamples Frame count (any size; chunked internally)
    /// @param key Interleaved sidechain key (6.1), or nullptr. It has this engine's channel
    ///        count and covers the same frames as `input`. Ducking follows it and the input, so
    ///        a key that is louder than the input is what lowers the wet, and a caller that
    ///        passes none ducks on the input exactly as it did before the bus existed.
    void process(const float* input, float* output, int numSamples, const float* key = nullptr);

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

    /// @brief The rate the first LFO ran at in the last chunk (4.3), in hertz.
    ///
    /// It is the value the block fed the oscillator: `LfoFrequencyHz`, or the division's rate
    /// when `LfoDivision` names one, resolved against `TapTempoBpm`. A check reads it to prove
    /// a tempo change moves the modulation.
    float lfoRateHz() const { return m_appliedLfoRateHz.load(std::memory_order_relaxed); }

    /// @brief The drawn row's level in the last chunk (8.2), in -1 to 1. A check reads it to
    ///        count how often the row moves.
    float randomLevel() const { return m_randomValue.load(std::memory_order_relaxed); }

    /// @brief The drawn row's level at a step (8.2), in -1 to 1: the function the audio thread
    ///        calls once per chunk.
    ///
    /// A check reads a far step through it, because the row cannot be played that far. The
    /// step is the engine's frame count over kRandomStepMs, so the sequence repeats only when
    /// that 64-bit count wraps.
    static float randomLevelAt(std::uint64_t step);

    /// @brief The morph's duration in milliseconds: `MorphDurationMs`, or the beat length at
    ///        the tempo in force when `MorphDurationBeats` is above zero (2.3).
    ///
    /// A beat is a quarter note, so 4 beats are 4000 ms at 60 bpm and 2000 at 120: a glide is
    /// musical time. The tempo is `TapTempoBpm`, which the adapter keeps at the tempo its
    /// divisions were resolved at. 0 beats is the millisecond duration, so a patch that never
    /// sets one glides exactly as it did before the beat length existed.
    float morphDurationMs() const;

    // Host transport ---------------------------------------------------------

    /// @brief Tell the engine where the host's transport is, for the sequencer (3.3).
    ///
    /// The sequencer follows the host's musical position when there is one: playback that
    /// starts at the top of the timeline sounds Step 1, and a locate sounds the step its
    /// position holds, rather than whatever a free-running clock reached. This is not a
    /// parameter - a host supplies the position, it never automates it - so it is handed over
    /// once per block, before process(), and read by the audio thread in that block.
    /// @param ppqPosition quarter notes from the start of the timeline
    /// @param playing whether the transport is rolling
    void setTransport(double ppqPosition, bool playing);

    /// @brief Forget the host's position: the sequencer falls back to its sample clock.
    void clearTransport();

    /// @brief Whether a host position is in force (3.3).
    bool hasTransport() const { return m_hasTransport; }
    /// @brief Whether the host's transport is rolling.
    bool isTransportPlaying() const { return m_transportPlaying; }
    /// @brief The host's position in quarter notes.
    double getTransportPpq() const { return m_transportPpq; }

    // Modulation matrix ------------------------------------------------------

    /// @brief Set one matrix cell from any thread while audio is running.
    ///
    /// A cell is program data, not a parameter: it is the routing a preset and a project
    /// carry, so a host never automates it. The audio thread takes one acquire load per
    /// cell per chunk and applies it with the envelope's row, once per chunk.
    /// @param source MatrixSource value, 0 .. kMatrixSourceCount-1
    /// @param destination EnvelopeDestination value, 1 .. kMatrixDestinationCount
    /// @param percent the share of the destination's modulation span, -100 .. 100
    /// @return false for a source or destination out of range (nothing is changed)
    bool setMatrixCell(std::uint32_t source, std::uint32_t destination, int percent);

    /// @brief Remove every cell: the routing an untouched engine has.
    void clearMatrixCells();

    /// @return a cell's weight in percent; 0 when unset or out of range
    int getMatrixCell(std::uint32_t source, std::uint32_t destination) const;

    /// @brief Sample rate the engine was prepared with (44100 before create()).
    int getSampleRate() const { return m_sampleRate; }

    /// @brief Whether the engine holds prepared buffers.
    ///
    /// A released engine owns no buffers and process() intentionally leaves the
    /// output alone, so this is the engine's own answer to "may I be used?" - as
    /// distinct from a wrapper's bookkeeping about the engine.
    bool isPrepared() const { return m_isPrepared; }

    /// @brief Bytes a module set allocates at a rate and channel count, without allocating.
    ///
    /// The set is the graph the engine builds (S12a): an absent module is not allocated, so the
    /// module bytes - and the 8 MiB ceiling they are measured against - belong to the set rather
    /// than to the format alone. The default is `full()`, the set every earlier figure used.
    static std::size_t moduleBytesFor(int sampleRate, int numChannels,
                                      const GraphTopology& topology = GraphTopology::full());

    /// @brief Whether a format fits kEngineBudgetBytes for a set.
    static bool fitsBudget(int sampleRate, int numChannels,
                           const GraphTopology& topology = GraphTopology::full());

    /// @brief Bytes the prepared modules hold now (0 before create()/prepare()).
    std::size_t getModuleBytes() const;

    /// @brief The set the engine was prepared with (`full()` before create()/prepare()).
    const GraphTopology& getTopology() const { return m_topology; }

    /// @brief Whether the prepared set holds a module. A set naming no module at all is still a
    ///        set: this answers about one module.
    bool hasModule(ModuleType module) const { return m_topology.has(module); }

    /// @brief Bytes the reverb network's four lines hold at the prepared rate and channel
    ///        count (0 before create()/prepare()).
    ///
    /// The measurement S5b records, in place of the design table's prediction for four lines of
    /// the longest length.
    std::size_t getReverbBufferBytes() const;

    /// @brief Bytes the shifter's line holds at the prepared rate and channel count (0 before
    ///        create()/prepare()).
    std::size_t getPitchBufferBytes() const;

    /// @brief Bytes the diffusion chain holds (0 before create()/prepare()). It is not part of
    ///        the module figure: no set names it.
    std::size_t getDiffusionBufferBytes() const;

    /// @brief Bytes the two loop shifters hold (0 before create()/prepare()), both paths
    ///        together. Not part of the module figure: no set names them.
    std::size_t getLoopPitchBufferBytes() const;

    /// @brief Which end's tap lengths the next prepare() gives the chain. A pair of graphs sets
    ///        its own end; a single engine keeps the default, because it plays the morph.
    void setDiffusionTable(DiffusionTable table);

    /// @brief Republish the prepared latency from the prepared modules and the current targets.
    ///
    /// configure() writes a graph's configuration after prepare() has read its targets, so the
    /// figure the host reads at prepareToPlay has to follow it without waiting for a block
    /// (S12b). A set without the shifter, or one whose level is 0, reports none.
    void refreshPreparedLatency();

    /// @brief Frames of latency the plugin has to report: the shifter's `L` while it is
    ///        engaged, and 0 while it is bypassed - the 0 an untouched patch reports.
    ///
    /// The audio thread publishes it once per control block and prepare() publishes it for the
    /// prepared case, so this may be read from any thread: the adapter's processBlock notices
    /// when it changes, hands it to the message thread, and prepareToPlay reads it before the
    /// first block.
    int getLatencySamples() const;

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
    void processChunk(const float* input, float* output, int numFrames, const float* key);
    void syncParameterTargets();
    void snapParameters();
    /// @brief Reset the reverse block state and gate for both paths from current targets.
    void resetReverseState();
    /// @brief Length in frames of the next reverse block for a path's smoothed delay.
    int reverseBlockFrames(float delayMs) const;
    /// @brief Raised-cosine edge weight for one frame of a reverse block.
    float reverseEdgeWindow(int index, int length) const;
    /// @brief Apply the envelope's stepped pair and every matrix cell to their destinations,
    ///        once per chunk, by offsetting the parameter targets. A cell and the pair aimed
    ///        at the same destination add before the target is clamped.
    void applyModulationTargets(int frames);
    void applyFilterCoefficients(float cutoff, float resonance);
    void applyFeedbackLimit();
    void followEnvelope(float sample);

    int m_sampleRate{44100};
    int m_blockSize{512};
    int m_numChannels{1};
    bool m_isPrepared{false};
    /// The modules this engine builds: absent ones are neither allocated nor processed (S12a).
    GraphTopology m_topology{GraphTopology::full()};

    std::unique_ptr<DelayLine> m_delayA;
    std::unique_ptr<DelayLine> m_delayB;
    /// The small route lines swing uses (13.1): one per main path, each up to
    /// kMaxSwingRouteMs. They carry only the odd-repeat route; swing 0 pushes zeros.
    std::unique_ptr<DelayLine> m_swingA;
    std::unique_ptr<DelayLine> m_swingB;
    /// The swing phase per path, A then B: which route is active and how far it has run.
    bool m_swingLongPhase[2]{true, true};
    double m_swingElapsedMs[2]{0.0, 0.0};
    /// The reverse echo reader (17.2): per path, the frame index within the current
    /// backward block and the block's length in frames. It adds no memory; the block reads
    /// the existing path line. The gate fades the reverse amount over 20 ms when the path's
    /// delay crosses above kMaxReverseBlockMs.
    int m_reverseBlockIndex[2]{0, 0};
    int m_reverseBlockLength[2]{0, 0};
    int m_reverseEdgeFrames{0};
    SmoothedValue m_reverseGate[2];
    static constexpr float kReverseLimitFadeMs = 20.0f;
    static constexpr float kReverseEdgeMs = 2.0f;
    float advanceSwing(std::size_t path, float delayMs, float swing, bool frozen,
                       float frameMs, float& baseDelayMs, float& routeDelayMs);
    /// The pair's tape-stop line (14.1): one small line after the wet blend, read at a
    /// speed that ramps down to zero while TapeStop is held and back up on release.
    std::unique_ptr<DelayLine> m_tapeStop;
    float m_tapeSpeed{1.0f};
    float m_tapeLagSamples{1.0f};
    float m_tapeRampStep{0.0f};
    float m_tapeRestoreStep{0.0f};
    float m_tapeRestoreMix{0.0f};
    bool m_tapeEngaged{false};
    bool m_tapeRestoring{false};
    static constexpr float kTapeRestoreMs = 20.0f;
    /// The echo rhythm gate (16.1): eight on/off steps at the tempo in force gate the pair's
    /// wet return. Its clock follows the sequencer's - host transport when present, sample
    /// clock otherwise - and the gain ramps over kEchoGateFadeMs so a step edge does not click.
    bool m_echoGateActive{false};
    int m_echoGateStep{0};
    double m_echoGatePhase{0.0};
    float m_echoGateGain{1.0f};
    float m_echoGateRampStep{0.0f};
    static constexpr float kEchoGateFadeMs = 5.0f;
    /// Put the tape-stop line and its ramp back at rest: used by prepare(), reset() and
    /// the end of a release's crossfade.
    void resetTapeStop();
    /// Start a held gesture from rest: clears the line and starts at full speed.
    void beginTapeStop();
    /// Process one wet frame in place while the tape-stop gesture is engaged.
    void applyTapeStop(float* frame, bool pressed, float frameMs);
    /// The Modern tap structure's own line (S2): a third structure, not a third read of A or
    /// B, fed by the dry input and output through its own level.
    std::unique_ptr<DelayLine> m_tapDelay;
    std::unique_ptr<LFO> m_lfo;
    // The second oscillator modulates the echo path's delay, not the first one's.
    std::unique_ptr<LFO> m_lfo2;
    std::unique_ptr<Filter> m_filter;
    /// The reverb's four lines (S5b). Owned like the delays: prepared off the audio thread.
    std::unique_ptr<ReverbNetwork> m_reverb;
    /// The shifter (S6). Runs first, over the frame, before the delay paths read their input.
    std::unique_ptr<PitchShifter> m_pitch;
    /// The diffusion chain before both lines (6b). Always prepared: 0 is the bypass.
    std::unique_ptr<Diffuser> m_diffuser;
    DiffusionTable m_diffusionTable{DiffusionTable::A};
    /// The loop's own shifters (8b), A then B: one per path, on the sum that path writes.
    /// Always prepared: 0 is the bypass.
    std::unique_ptr<PitchShifter> m_loopPitch[2];
    /// How much of each path's shifted frame the loop writes, 0..1, one per path. A turn of the
    /// list moves it over `kLoopPitchBlendMs`, so the frame crossfades instead of jumping.
    float m_loopPitchBlend[2] = {0.0f, 0.0f};
    /// The blend's step per frame, from the sample rate in prepare().
    float m_loopPitchBlendStep{0.0f};
    /// How long a turn of the loop pitch takes to crossfade, in milliseconds.
    static constexpr float kLoopPitchBlendMs = 10.0f;
    /// How long the route crossfades between the direct and swung paths at each phase step.
    static constexpr float kSwingBlendMs = 5.0f;
    /// The loop colour wobble's two fixed phases (11b), in radians. The second loop of one
    /// end reads the same oscillators half a cycle away, so the two breathe out of step.
    double m_wobblePhase1{0.0};
    double m_wobblePhase2{0.0};
    /// The phases' steps per sample, resolved by prepare() from the rate in force.
    double m_wobbleStep1{0.0};
    double m_wobbleStep2{0.0};

    // The host's musical position, for the sequencer (3.3). Plain members, not atomics: the
    // audio thread writes them at the start of a block and reads them later in the same one,
    // and no other thread reads them while audio runs.
    bool m_hasTransport{false};
    bool m_transportPlaying{false};
    double m_transportPpq{0.0};

    // Written by the control thread, read once per block by the audio thread.
    std::atomic<float> m_parameterTargets[kParameterCount];
    /// The latency above, as the audio thread last applied it: stored rather than read out of
    /// the module, so no plain float is shared between the threads.
    std::atomic<int> m_latencySamples{0};
    // The matrix, same contract: program data written off the audio thread and read once per
    // chunk. Zero is an absent cell, so a default engine routes nothing.
    std::atomic<std::int8_t> m_matrixCells[kMatrixCellCount];
    /// The drawn row (8.2): a level in [-1, 1] every kRandomStepMs of audio, chosen by the
    /// engine's own frame count, so its speed is fixed in time and does not follow the host's
    /// block size. A chunk keeps the level of its first frame, because a cell is applied once
    /// per chunk, so a block longer than one step loses the levels inside it. The level is a
    /// pure function of the step, so the row has no table to wrap: its sequence repeats only
    /// when the 64-bit frame count wraps, about 5.8 billion years at this step.
    static constexpr float kRandomStepMs = 10.0f;
    /// The step in frames, resolved by prepare() from kRandomStepMs and the rate in force.
    int m_randomStepFrames{480};
    /// The level the row took in the last chunk: the routing reads it and a check counts its
    /// changes. Atomic because the check is not the audio thread.
    std::atomic<float> m_randomValue{0.0f};
    // The LFOs' most recent outputs. A cell is applied once per chunk like the envelope's row,
    // so an LFO row is block-rate modulation while the LFO's own depth stays per frame.
    float m_lfoValue{0.0f};
    /// The rate fed to the first LFO in the last chunk (4.3), for the check's readout.
    std::atomic<float> m_appliedLfoRateHz{0.0f};
    float m_lfo2Value{0.0f};
    // Owned entirely by the audio thread.
    SmoothedValue m_smoothers[kParameterCount];
    std::uint64_t m_processedFrames{0};

    /// The filter type last applied, so a stepped choice is compared rather than re-applied
    /// every control block (a type change clears the filter's state, so it must not happen
    /// when the value has not moved).
    int m_appliedFilterType{-1};
    float m_appliedCutoff{-1.0f};
    float m_appliedResonance{-1.0f};

    /// Whether the reverb was fed on the previous control block. A level that reaches 0 mutes
    /// it and clears its tail once, rather than leaving a tail to resume seconds later.
    bool m_reverbWasActive{false};

    // One-pole damping state for each path's feedback, per channel. Each path's delayed
    // output passes through its filter before the feedback matrix reads it, so a damped
    // repeat loses high end on every pass; with the cutoff at the top of its range the
    // filter is bypassed and the state simply follows the signal, which is what makes
    // engaging it continuous. Cleared by prepare() and reset().
    float m_toneStateA[kMaxChannels]{};
    float m_toneStateB[kMaxChannels]{};

    // The wet return's tilt (7.1): a one-pole split per channel, so the control can move the
    // low and the high band's gains in opposite directions. `m_tiltSplit` is that split's
    // coefficient, resolved by prepare() from the rate in force. Cleared by prepare() and
    // reset().
    float m_tiltState[kMaxChannels]{};
    float m_tiltSplit{0.0f};

    // Ducking (4.2): the wet's gain for every frame of a control block, from the follower's
    // level. A buffer rather than a scalar because the follower runs per frame and the wet is
    // scaled at the end of the block, after the reverb.
    std::vector<float> m_duckGain;

    // The pair's mute gain (4.6) for every frame: 1 while an end is live, 0 when both are off.
    // A buffer for the ducking buffer's reason - the tap and the room are the pair's and are
    // scaled after the reverb, so the gain the blend used has to reach that far.
    std::vector<float> m_muteGain;

    // Envelope follower on the input's left channel, with the coefficients that set how
    // fast it rises and falls. Its sensitivity is a parameter; the follower runs either
    // way and a sensitivity of 0 leaves the filter where it was.
    float m_envelope{0.0f};
    float m_envelopeAttack{0.0f};
    float m_envelopeRelease{0.0f};
    /// Ducking's own follower (4.2), on the input as it arrives. The follower above is read
    /// after a frame has been written, so in place it follows the wet - the signal ducking
    /// lowers - and a duck on it would hear its own gain. Same law, same times, input source.
    float m_duckEnvelope{0.0f};
    /// The key's follower (6.1): the same law and times on the sidechain bus. It has its own
    /// state because the two signals are different, and the duck takes whichever is louder - a
    /// key that is plugged in does not stop the plugin's own input from ducking the wet.
    float m_duckKeyEnvelope{0.0f};

    std::vector<float> m_modBuffer;  // LFO output for one chunk, never audio
    std::vector<float> m_modBuffer2; // second LFO, same contract
    // The input as it arrived, so the dry/wet mix can be applied after the filter
    // without assuming input and output are different buffers.
    std::vector<float> m_dryBuffer;
};

/// @brief Magnitude of the wet return's tone tilt at a frequency, in decibels (15.1).
///
/// The same one-pole split the engine runs at the pivot: the low band and the high band
/// leave at gains that move in opposite directions by `tilt * range` decibels, so 0 is
/// flat. Pure arithmetic, no allocation.
/// @param sampleRate the rate the one-pole split is laid out for
float wetTiltMagnitudeDb(float tilt, float frequencyHz, int sampleRate = 44100);

/// @brief Length of one step of a tempo-synced pattern, in samples (sequencer and echo gate).
/// @param bpm tempo in quarter notes per minute; 0 uses one second per step
/// @param beats the step length in quarter notes
/// @param sampleRate the rate in samples per second
///
/// Both patterns use this one law, so their steps stay on the same grid.
double patternStepSamples(double bpm, double beats, double sampleRate);

/// @brief The step and phase a host transport's PPQ position names in a pattern.
/// @param ppq the host transport position in quarter notes
/// @param beats the step length in quarter notes
/// @param stepSamples the length of one step from patternStepSamples()
/// @param count the number of steps in the pattern
/// @param phase receives the sample offset within the step
/// @return the step index, 0 to count - 1
int patternTransportStep(double ppq, double beats, double stepSamples, int count,
                         double& phase);

} // namespace MorphFX
