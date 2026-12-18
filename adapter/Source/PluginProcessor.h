#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <vector>

#if defined(MORPHFX_ECHO_SCAN_TEST)
#include <functional>
#endif

#include "CoreEngine.h"
#include "GraphCrossfade.h"
#include "MorphController.h"

/// @brief Thin JUCE adapter around MorphFX::CoreEngine.
///
/// The adapter owns no DSP. It translates the host's block, channel layout and
/// parameter values into the core's contract, and the core does the processing.
///
/// Parameters are in three groups:
///
/// - The morph controls (position, curve, duration), exposed with their numeric
///   ParameterId as the id.
/// - The program parameters of both morph ends: every Classic parameter except the three
///   morph controls, once for A and once for B, with ids "a<id>" and "b<id>". They
///   are automatable like any other parameter, and the controller republishes the
///   pair whenever one changes, so editing a program is audible without moving the
///   morph position.
/// - The Modern parameters (`kModernParameters`), the same A/B shape but a separate list:
///   they belong to no Classic program row, register slot or preset document, and the
///   Classic panel is drawn from `kProgramParameters`, so a Modern control gets its own
///   section in the editor rather than appearing among the Classic ones.
///
/// The parameters are the single source of truth, and that includes the two
/// configurations: state is the parameter tree alone (each value under its id), and
/// both configurations are derived from it on load and rebuilt every block. There is
/// deliberately no second copy of a program in the state - a duplicate would be equal by
/// construction at save and could only disagree with the parameters at load. The one
/// duplicate is the user register bank, which is user data rather than a copy of what is
/// playing: it is written beside the tree and restored without being applied over it. Only the
/// slots the user has stored are written: every other slot is the preset it ships with, and
/// that preset is rebuilt from the build's own table on load, so a later reading or a changed
/// seed still reaches a slot the project never touched.
class PluginProcessor final : public juce::AudioProcessor,
                              private juce::AsyncUpdater,
                              private juce::Timer,
                              private juce::AudioProcessorValueTreeState::Listener
{
public:
    PluginProcessor();
    ~PluginProcessor() override;

    /// Program parameters are every id except this group; they are the ones the
    /// controller owns and the ones that are not part of a morph end.
    /// Appended in id order, never reordered: the editor and the program tables use
    /// this order positionally.
    /// The longest name a row keeps (3.1). A host's program list and the window's box show a
    /// name on one line, so a longer one is cut rather than wrapped. One number, because the
    /// processor stores the name and the window types it.
    static constexpr int kProgramNameLength = 48;

    static constexpr std::size_t kProgramParameterCount = 23;
    static constexpr std::array<MorphFX::ParameterId, kProgramParameterCount>
        kProgramParameters{
            MorphFX::ParameterId::DelayTimeAMs,
            MorphFX::ParameterId::DelayTimeBMs,
            MorphFX::ParameterId::FeedbackA,
            MorphFX::ParameterId::FeedbackB,
            MorphFX::ParameterId::CrossFeedback,
            MorphFX::ParameterId::LfoFrequencyHz,
            MorphFX::ParameterId::LfoDepthMs,
            MorphFX::ParameterId::FilterCutoffHz,
            MorphFX::ParameterId::FilterResonance,
            MorphFX::ParameterId::Mix,
            MorphFX::ParameterId::ModFxLevel,
            MorphFX::ParameterId::EchoFxLevel,
            MorphFX::ParameterId::Envelope,
            MorphFX::ParameterId::Lfo2FrequencyHz,
            MorphFX::ParameterId::Lfo2DepthMs,
            MorphFX::ParameterId::EnvelopeDestination,
            MorphFX::ParameterId::EnvelopeAmount,
            MorphFX::ParameterId::RoutingMode,
            MorphFX::ParameterId::EndTrim,
            MorphFX::ParameterId::TapDivision,
            MorphFX::ParameterId::Diffusion,
            MorphFX::ParameterId::LoopPitch,
            MorphFX::ParameterId::LoopColour};
    static_assert(kProgramParameters.back() == MorphFX::ParameterId::LoopColour,
                  "the program list is appended to, never reordered");
    /// The preset version each program id arrived in, in kProgramParameters order: every id a
    /// version-1 document carried is 1, the routing mode (4.4) joined in 14, the end trim
    /// (4.5) in 15, the tap division (9.2) in 18, the diffusion (6a) in 19, the loop pitch
    /// (8a) in 20 and the loop colour (11a) in 21. A document older than an id's version did
    /// not carry it, and that id's default is the sound it described.
    /// The reader gate is PresetSchema's, beside the version it translates.
    static constexpr std::array<int, kProgramParameterCount> kProgramIdVersion{
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 14, 15, 18, 19, 20, 21};

    /// @brief Modern-mode parameters: engine ids that are not part of a Classic program row,
    ///        preset document or register slot. They are exposed to the host as the same A/B
    ///        pair every program parameter uses, so host state, automation and morphing work,
    ///        but the list is the boundary: the Classic editor draws kProgramParameters and a
    ///        Modern control is drawn from this one, in its own section (Phase 4 S1).
    static constexpr std::size_t kModernParameterCount = 13;
    static constexpr std::array<MorphFX::ParameterId, kModernParameterCount> kModernParameters{
        MorphFX::ParameterId::FeedbackToneA,
        MorphFX::ParameterId::FeedbackToneB,
        MorphFX::ParameterId::TapDelayMs,
        MorphFX::ParameterId::TapOffsetMs,
        MorphFX::ParameterId::TapFeedback,
        MorphFX::ParameterId::TapLevel,
        MorphFX::ParameterId::FilterType,
        MorphFX::ParameterId::ReverbDecayS,
        MorphFX::ParameterId::ReverbDampingHz,
        MorphFX::ParameterId::ReverbWidth,
        MorphFX::ParameterId::ReverbLevel,
        MorphFX::ParameterId::PitchSemitones,
        MorphFX::ParameterId::PitchLevel};
    /// The preset version each Modern id arrived in, in kModernParameters order: the two damping
    /// ids in 2, the four tap ids in 3, the filter type in 5, the reverb's four in 6 and the
    /// shifter's two in 7. A document older than an id's version did not carry it, and the
    /// default is what it translates to.
    static constexpr std::array<int, kModernParameterCount> kModernIdVersion{
        2, 2, 3, 3, 3, 3, 5, 6, 6, 6, 6, 7, 7};
    static_assert(kModernIdVersion.back() == 7,
                  "the newest Modern id arrived in the version this build writes");
    static_assert(kModernParameters.back() == MorphFX::ParameterId::PitchLevel,
                  "the Modern list is appended to, never reordered");

    /// @brief The morph sequencer's ten controls (3.3), beside the morph's own in the host's
    ///        list: On, the step length in beats, then the eight steps. They are pair controls
    ///        like the curve rather than one end's program values, so they are added once, and
    ///        the block publishes them into the engine before the controller advances.
    static constexpr std::size_t kSequencerStepCount =
        static_cast<std::size_t>(MorphFX::kSequencerStepCount);
    static constexpr std::size_t kSequencerParameterCount = kSequencerStepCount + 2;
    static constexpr std::array<MorphFX::ParameterId, kSequencerParameterCount>
        kSequencerParameters{
            MorphFX::ParameterId::SequencerOn,
            MorphFX::ParameterId::SequencerLengthBeats,
            MorphFX::ParameterId::SequencerStep1,
            MorphFX::ParameterId::SequencerStep2,
            MorphFX::ParameterId::SequencerStep3,
            MorphFX::ParameterId::SequencerStep4,
            MorphFX::ParameterId::SequencerStep5,
            MorphFX::ParameterId::SequencerStep6,
            MorphFX::ParameterId::SequencerStep7,
            MorphFX::ParameterId::SequencerStep8};
    static_assert(kSequencerParameters.back() == MorphFX::ParameterId::SequencerStep8,
                  "the sequencer list ends on the last step");

    /// @brief The echo rhythm gate's ten controls (16.1), pair controls beside the sequencer's:
    ///        On, the step length in beats, then the eight on/off steps. The block publishes
    ///        them into the engine before the controller advances, and the engine gates the
    ///        wet return at the tempo in force.
    static constexpr std::size_t kEchoGateStepCount =
        static_cast<std::size_t>(MorphFX::kEchoGateStepCount);
    static constexpr std::size_t kEchoGateParameterCount = kEchoGateStepCount + 2;
    static constexpr std::array<MorphFX::ParameterId, kEchoGateParameterCount>
        kEchoGateParameters{
            MorphFX::ParameterId::EchoGateOn,
            MorphFX::ParameterId::EchoGateLengthBeats,
            MorphFX::ParameterId::EchoGateStep1,
            MorphFX::ParameterId::EchoGateStep2,
            MorphFX::ParameterId::EchoGateStep3,
            MorphFX::ParameterId::EchoGateStep4,
            MorphFX::ParameterId::EchoGateStep5,
            MorphFX::ParameterId::EchoGateStep6,
            MorphFX::ParameterId::EchoGateStep7,
            MorphFX::ParameterId::EchoGateStep8};
    static_assert(kEchoGateParameters.back() == MorphFX::ParameterId::EchoGateStep8,
                  "the echo gate list ends on the last step");

    /// @brief The two reverse amounts (17.1), pair controls beside the gate: one for each
    ///        physical echo path, from 0 forward to 1 backward. They are added once and belong
    ///        to neither end's program row.
    static constexpr std::array<MorphFX::ParameterId, 2> kReverseParameters{
        MorphFX::ParameterId::ReverseA, MorphFX::ParameterId::ReverseB};

    /// @brief The two freeze switches (4.1), pair controls like the pattern's: each holds one
    ///        end's echo path, so a patch can sustain one end while the other stays live.
    static constexpr std::array<MorphFX::ParameterId, 2> kFreezeParameters{
        MorphFX::ParameterId::FreezeA, MorphFX::ParameterId::FreezeB};

    /// @brief The two mute switches (4.6): each turns one end's return off, so the other end -
    ///        and the tap and the room the pair shares - can be heard on its own. Pair
    ///        controls like the freeze switches, so they are added once and belong to neither
    ///        end's program row.
    static constexpr std::array<MorphFX::ParameterId, 2> kMuteParameters{
        MorphFX::ParameterId::MuteA, MorphFX::ParameterId::MuteB};

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    /// @brief Stable string id for a morph control: its numeric ParameterId.
    static juce::String parameterId(MorphFX::ParameterId id);

    /// @brief Stable string id for one side's copy of a program parameter:
    ///        "a<id>" or "b<id>".
    static juce::String programParameterId(MorphFX::ParameterId id, char side);

    /// @brief Host-facing name for a parameter, without its unit: "Delay A".
    static juce::String parameterName(MorphFX::ParameterId id);

    /// @brief Editor label: the name with the unit appended when it has one, so a
    ///        small rotary needs no separate legend ("Delay A (ms)").
    static juce::String parameterLabel(MorphFX::ParameterId id);

    /// @brief Display name of one MorphFX::EnvelopeDestination value: "Filter Cutoff".
    ///        The parameter's text and the editor's chooser both read this list, so a
    ///        destination cannot be called one thing in the popup and another in the host.
    static juce::String envelopeDestinationName(int destination);

    /// @brief Name of one `ParameterId::RoutingMode` value: 0 "Stereo", 1 "Ping-pong",
    ///        2 "Mono". A value outside the three is Stereo, which is what the engine clamps
    ///        to and the routing every patch before the id used.
    static juce::String routingModeName(int mode);

    /// @brief Name of one `ParameterId::TapDivision` choice (9.2), in
    ///        `MorphFX::kTapDivisions` order: 0 "Row", then the note values. A value outside
    ///        the table names Row, which is the direction the core clamps in.
    static juce::String tapDivisionName(int choice);

    /// @brief Name of one `ParameterId::LoopPitch` value (8a): its whole semitones, with a sign
    ///        on the upward ones.
    static juce::String loopPitchName(int step);
    /// The values `loopPitchName` names: -12 to +12 whole semitones.
    static constexpr int kLoopPitchCount = 25;

    /// @brief Name of one filter type, in `ParameterId::FilterType` order: 0 low-pass,
    ///        1 high-pass, 2 band-pass. A value outside the three names is low-pass, which is
    ///        what the engine clamps to.
    static juce::String filterTypeName(int type);

    /// @brief Display name of one `ParameterId::Preview` value: 0 "Off", 1 "A", 2 "B". A value
    ///        outside the three reads as Off, which is the value the parameter ships at and the
    ///        one that changes no sound.
    static juce::String previewEndName(int value);

    /// @brief Name of one curve family, in `MorphCurveFamily` order: 0 power, 1 smooth. A
    ///        value outside the two names is power, which is what the core clamps to.
    static juce::String morphCurveFamilyName(int family);

    /// @brief The editor's name for one module: "Delay A", "Cross feedback". `moduleName()`
    ///        is the document's spelling (`delayA`), an id rather than text a button or a
    ///        message should show. The chooser's toggles and a refused capture both read this,
    ///        so a module cannot be called one thing in the page and another in the reason.
    static juce::String moduleLabel(MorphFX::ModuleType module);

    /// @brief Text for a value, as a host and the editor display it. Most parameters show
    ///        two decimals; the envelope destination shows the destination's name, because
    ///        "6.00" says nothing about what is being chosen.
    static juce::String parameterText(MorphFX::ParameterId id, float value);

    /// @brief The inverse of parameterText(): the value a host or a text box entered.
    ///        A destination accepts its name or its number, so text a host displayed can
    ///        always be typed back in.
    static float parameterValueFromText(MorphFX::ParameterId id, const juce::String& text);

    /// @brief Two-decimal text, for the parameters whose value is a number.
    static juce::String parameterText(float value);

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return m_state; }
    /// @brief The engine the position names: the one engine when both ends share a set, the
    ///        incoming graph's when a project names two (S12b).
    MorphFX::CoreEngine& renderEngine() noexcept
    {
        return m_graphs.isPrepared() ? m_graphs.incomingGraph()->engine() : m_engine;
    }
    MorphFX::CoreEngine& getEngine() noexcept { return renderEngine(); }
    MorphFX::MorphController& getMorphController() noexcept { return m_morph; }
    /// @brief Start a timed move to an end (0 = A, 1 = B).
    ///        A prepared instance runs the move on the audio thread; before prepare the
    ///        message thread is the only user of the controller.
    void requestMorphTo(char side);

    /// @brief The transition pair: empty unless the prepared project names two sets (S12b).
    ///        The checks read its alignment, latency and retirement counters from here.
    MorphFX::GraphCrossfade& getCrossfade() noexcept { return m_graphs; }

    /// @brief Changes refused because a finished outgoing graph was waiting for the timer.
    ///        Zero when retirement is serviced, which is what the adapter's timer is for.
    std::uint64_t retirementStallReports() const { return m_graphs.retirementStallReports(); }

    /// @brief The largest output magnitude each channel wrote since the last call, and the
    ///        read clears it. The editor's meter is the only caller: the figure is a display
    ///        and nothing in the audio path reads it back.
    struct OutputPeak
    {
        float left{0.0f};
        float right{0.0f};
    };

    /// A value of 1 or more is full scale, which is what lights the meter's clip lamp.
    OutputPeak takeOutputPeak();

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    /// @brief Clear the DSP state. A host calls this on transport locate or an offline
    ///        render; without it a delay line plays its old tail into the new position.
    ///        Parameters are not state and are left untouched.
    void reset() override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "MorphFX"; }
    /// A CC a player taught moves a parameter (4.1), a program change names the row the pair
    /// plays (4.2) and a note-on starts its glide (8.1), so the plugin listens to the host's
    /// MIDI input. Nothing else in a message is read.
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 4.0; }

    /// @brief Host program list. A program is one complete A/B pair, written into the
    ///        parameters, which stay the single source of truth. These rows are this
    ///        build's working programs until the verified classic inventory replaces
    ///        them. The source's user storage is a bank of 32 single-effect registers
    ///        paired freely; that is a different shape from a pair row, so it is a bank of
    ///        its own beside this list rather than extra rows in it.
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    /// The rows this build ships. The source's user registers are not part of this list:
    /// they are a bank of their own, not extra program rows.
    int getNumFactoryPrograms() const;

    /// @brief Bind a CC to a parameter (4.1), as the window's right press does once a player
    ///        moves a knob. False for a CC outside 0 to 127 or an id this build does not have.
    bool bindCc(int cc, const juce::String& parameterId, bool notifyHost = true);

    /// @return the parameter a CC moves, or an empty string when no CC is bound to one
    juce::String parameterForCc(int cc) const;

    /// @return the CC that moves this parameter, or -1 when it has none
    int ccForParameter(const juce::String& parameterId) const;

    /// Take away a parameter's CC, and stop a learn that was waiting for one for it.
    void clearCcFor(const juce::String& parameterId);

    /// @brief Teach a parameter the next CC a host sends (4.1), which is what a right press on
    ///        a control does. Nothing happens for an id this build does not have.
    void armLearn(const juce::String& parameterId);

    /// @return the parameter waiting for a CC, or an empty string when none is waiting
    juce::String learnTarget() const;

    /// @return how many CCs a parameter answers to
    int learnedCcs() const;

    /// @return the parameter a hosted instance calls this id, or nullptr
    juce::AudioProcessorParameter* parameterForId(const juce::String& id) const;

    /// A count that moves whenever the list's content moves and no program does (3.1): a row's
    /// name, or the user row the window adds. The window compares it with the one it last
    /// drew, so a change reaches the list on the next tick without a comparison of every name.
    int listVersion() const;

    /// @brief The source's user bank: 32 registers, each one effect - the twenty-two program
    ///        parameters in kProgramParameters order, then the effect's panel MORPH rate at
    ///        kRegisterRateIndex - with the two ends paired freely from it. The slots ship
    ///        holding the 32 presets in panel order (slot n is nA, slot 16+n is nB), filled
    ///        from task 4's dump wherever a source states a value and, for the cells it does
    ///        not, from the handoff's provisional seeds.
    ///
    ///        The rate is the one slot value that is not an engine parameter. The source
    ///        stores it with the effect, so it belongs here rather than in a pair row; it
    ///        reaches MorphDurationMs and MorphCurve only when both ends are slots that carry
    ///        one, because the timing is the pair's. 0 means the slot states no rate.
    static constexpr std::size_t kNumRegisters = 32;
    static constexpr std::size_t kRegisterRateIndex = kProgramParameterCount;
    using Register = std::array<float, kProgramParameterCount + 1>;

    /// @brief The slot one end is playing, or -1 when that end does not come from the bank:
    ///        a new instance, or a factory program selected since.
    int getRegisterForSide(char side) const;

    /// @brief Whether a slot still plays the provisional factory data it ships with: the
    ///        handoff's seeds, unedited. Storage is recorded as the act, not inferred from the
    ///        values, so a slot stored back unchanged stays the user's; a slot whose mapped
    ///        cells all come from verified readings is not provisional. Every slot is
    ///        provisional today, because only one cell has a reading.
    bool registerIsProvisional(std::size_t slot) const;

    /// @brief The effect a slot ships with, as the dump fills it against `bpm`. The tempo is
    ///        required rather than defaulted: a slot's echo reading is a division, so a
    ///        difference from the tempo the caller means would be silent. A selection plays
    ///        the same values through the parameters; this is for callers that need the slot's
    ///        own contents, and out-of-range slots return the neutral effect.
    static Register shippedRegister(std::size_t slot, double bpm);

    /// @brief Task 4's preset sheet: the panel's sixteen controls, in the sheet's column
    ///        order. The bank is built from these cells.
    enum class PresetControl : std::size_t
    {
        Mix = 0,
        Output,
        ModFxLevel,
        EchoFxLevel,
        MorphRate,
        Envelope,
        Echo1,
        Echo2,
        Feedback1,
        Feedback2,
        Rate1,
        Depth1,
        Resonance1,
        Rate2,
        Depth2,
        Resonance2,
        Count
    };

    /// @brief One cell of the dump: the panel value a source states, or 0 where no source
    ///        states one. Out-of-range slots return 0. Read by the register check, which pairs
    ///        every filled cell with a read-back through the bank.
    static int presetDumpCell(std::size_t slot, PresetControl control);

    /// @brief The engine value one panel reading becomes through its control's transfer, or
    ///        -1 for a control whose transfer this build does not have yet. The level controls
    ///        (1 -> 0, 64 -> 1) are MIX, MOD FX LVL, ECHO FX LVL and ENVELOPE; ECHO 1 and ECHO 2
    ///        are divisions of the tap and resolve as (60000 / bpm) / value, so the same
    ///        reading is a different number of milliseconds at a different tempo; RATE 1 and
    ///        RATE 2 span 0.1-100 Hz geometrically, so the core's 20 Hz top clamps the panel
    ///        above 49; DEPTH 1 and DEPTH 2 span 0.1-2000 ms geometrically, the parameter's own
    ///        range, because a depth is a time and the panel's time-like controls are
    ///        ratio-like (D10). The preset fill takes every reading through this, so the law a
    ///        check pins is the one the bank plays. FEEDBACK 1 and FEEDBACK 2 have no transfer
    ///        for the same reason MORPH A/B has none - one value cannot name what they become -
    ///        so the two together are a pair law (`feedbackGains`). The resonances have no
    ///        transfer either: their meaning is the program's role (D3), so a side whose source
    ///        describes a filter plays one of its cells through `resonanceCutoffHz`. A morph
    ///        rate has no transfer either,
    ///        because it names no engine parameter: it is a panel value stored in the slot's
    ///        own cell, and a pair's two rates become MorphDurationMs and MorphCurve when both
    ///        ends are selected (`morphTiming`).
    static float presetControlValue(PresetControl control, int panelValue, double bpm);

    /// @brief The three loop gains FEEDBACK 1 and FEEDBACK 2 name (`Phase-3-Control-Mapping.md`
    ///        D4 and D5), which no single panel value can: FEEDBACK 1 is the total loop gain
    ///        g - 0 at the panel's 1, the engine's 0.90 top at 64 - and FEEDBACK 2 blends the
    ///        two lines' own feedback against the cross-feed, 1 being all self and 64 all
    ///        cross. D4 makes both self gains the same number, so they are one value here
    ///        rather than two copies that could drift.
    ///
    ///        `self` lands in FeedbackA and FeedbackB, `cross` in CrossFeedback. The pair sums
    ///        to g, so it stays inside the engine's 0.90 per-gain limit and its 0.95
    ///        self-plus-cross room without a clamp of its own. A value off the panel reads as
    ///        the nearest end, as a rate does.
    struct FeedbackGains
    {
        float self;
        float cross;
    };
    static FeedbackGains feedbackGains(int feedback1, int feedback2);

    /// @brief The cutoff a RESONANCE cell plays where its side's source names the filter (D3):
    ///        the cutoff parameter's own 20 Hz-20 kHz over the panel's 1-64, geometrically, so
    ///        22 is 200 Hz and 43 is 2 kHz. Both ends are the parameter's, so nothing is
    ///        invented but the reading's place on that span. The panel is clamped as the other
    ///        panel laws clamp it.
    static float resonanceCutoffHz(int panelValue);

    /// @brief The morph timing a pair's two panel rates name (`Phase-3-Control-Mapping.md`
    ///        D6): the summed ramp time and the curve that crosses halfway at the fraction of
    ///        the travel the A rate spends leaving A. Rates are the panel's 1-64 and are
    ///        clamped to it, so a rate off the panel reads as 1. The curve is clamped to 0-1,
    ///        because the control only spans exponents 4 to 1/4; the duration needs no clamp,
    ///        since two ramps sum to 20 ms-20 s, inside the parameter's 1-30000 ms.
    struct MorphTiming
    {
        float durationMs;
        float curve;
    };
    static MorphTiming morphTiming(int rateA, int rateB);

    /// @brief One end's name-derived settings: the six numbers a preset's name argues for -
    ///        its two echo times, its feedback pair, its modulation depth and its cutoff. A
    ///        preset has one for each of its two versions, so a row's ends differ. Everything
    ///        else in a row - mix, path levels, resonance, rates, envelope - is the sheet's.
    struct NamedSideSettings
    {
        float delayAMs{0.0f};
        float delayBMs{0.0f};
        int feedback1{1};
        int feedback2{1};
        float depthMs{0.0f};
        float cutoffHz{0.0f};
    };

    /// @brief Both versions of the row called `programName`, A first, or false when no row
    ///        carries that name. Matched by name rather than by index on purpose: the check
    ///        that reads this back then proves the row named "Maze" plays Maze's numbers, not
    ///        that the table's first row plays the table's first row.
    static bool namedProgramSides(const juce::String& programName,
                                  std::array<NamedSideSettings, 2>& sides);

    /// @brief The pair of panel rates a timing came from, or {0, 0} when there is none.
    ///
    /// The inverse of `morphTiming()`: D6 makes the curve the fraction of the travel spent
    /// leaving A and the duration the sum of the two ramp times, so both rates are
    /// recoverable. Only on the panel's 1-64 grid, though: a timing that a pair of rate steps
    /// does not reproduce exactly (an imported document, a hand-set control, a pair clamped
    /// at the asymmetry window) has no rate pair and reports 0 rather than a nearby number.
    struct MorphRates
    {
        int a{0};
        int b{0};
    };
    static MorphRates morphRates(float durationMs, float curve);

    /// @brief Record the tempo divisions resolve against and re-resolve the current program's
    ///        echoes when it changed. processBlock feeds it from the playhead (through
    ///        handleAsyncUpdate, so no parameter is written on the audio thread); it is public
    ///        because a console check has no playhead to drive.
    void setHostTempo(double bpm);

    /// @brief One tap of the tap tempo (2.2): two taps set the tap the current row's divisions
    ///        resolve against, so a hand can find the tempo a host would otherwise supply.
    ///
    ///        A tap pair is a tempo - 60000 / the interval - and it takes the same path a host
    ///        tempo change takes, so the row's divisions still decide how the lines relate and
    ///        the tap only says how long a quarter note is. The host stays the authority: its
    ///        next change resolves the row again. The first tap starts the count; an interval
    ///        shorter than 40 ms (a double click) or longer than the source's 28 s tap starts a
    ///        new one instead of resolving. Message thread only, for the same reason as
    ///        `setHostTempo()`: it writes parameters.
    void tapTempo();

    /// @brief The same tap with the caller's clock, so a console check can tap without
    ///        waiting. `timeMs` is any monotonic figure in milliseconds; only differences are
    ///        read.
    void tapTempo(double timeMs);

    /// @brief Write one end's two echoes from its hand-picked tap division (9.2) at the tempo
    ///        in force: one division of the tap, in both lines, because the row says the two
    ///        lines relate by one number. Row - the choice's 0 - writes nothing, because the
    ///        row's own divisions are then in charge. Message thread only, for the tap's
    ///        reason: it writes parameters.
    void resolveTapDivision(char side);

    /// @brief This pair as a portable preset document (`docs/Preset-Schema.md`): both ends'
    ///        twenty-two Classic and thirteen Modern values in engine units and the three morph
    ///        controls, under the
    ///        document's version. No host state, no program or register name and nothing from
    ///        the user bank: the document is the sound, and the same one is read by a bridge
    ///        that never links JUCE.
    juce::String presetAsJson() const;

    /// @brief Apply a portable preset document. The whole document is validated first, so a
    ///        refused import changes nothing. The preset is a pair rather than a bank slot, so
    ///        the register pairing is cleared; the bank, the program index and the state are
    ///        otherwise untouched. The two ends now hold an imported pair, so a later tempo
    ///        change does not re-resolve their delays from the program row that was playing.
    ///
    ///        A one-end document (schema version 11) is applied to one end and only that end:
    ///        its values, routing and module set are written through the copy path, while the
    ///        other end, the position and the morph timing keep what they held, and the other
    ///        end keeps the register pairing it had. `end` says which end the document was
    ///        written from; `into` says which end it is written to, so a B end saved for
    ///        another patch can land on A without a copy step. A pair document writes both
    ///        ends and has no destination for `into` to name, so it ignores it.
    /// @param into 'a' or 'b' for a one-end document's destination; 0 (the default) writes
    ///        the end the document names.
    /// @param documentName the name of the file the document came from, empty for text with
    ///        no file behind it. A whole document names the pair's user row after this name
    ///        (3.1); one end's document ends the row, because the pair is then not the
    ///        document's.
    /// @return false and sets `error` for a document this build cannot reproduce exactly, or
    ///         for an `into` that names no end.
    bool applyPresetJson(const juce::String& json, juce::String& error, char into = 0,
                         const juce::String& documentName = {});

    /// @brief Load two preset documents as the two ends (3.3): the first into A and the second
    ///        into B, each as the sound it plays. A pair document is taken at the position it
    ///        was saved with, by the law a capture uses, and a one-end document as that end, so
    ///        a preset saved at B contributes B's sound rather than its A end. The pair's own
    ///        axis - Position, Curve, the two durations and the sequencer - belongs to the
    ///        session and keeps its values, so the pair goes on playing where the player left
    ///        it and a running pattern is not stopped by a load.
    ///
    ///        Both documents are validated before either end is written, so a second file this
    ///        build refuses leaves the pair as it was. An accepted load is an edit: it pushes
    ///        one undo entry, clears the register pairing and marks both ends imported, so a
    ///        later tempo change does not re-resolve their delays from the program row.
    ///        Message thread only, like applyPresetJson().
    /// @return false and sets `error`, prefixed with the end the document was for, when either
    ///         document is refused.
    bool applyPresetPair(const juce::String& aJson, const juce::String& bJson,
                         juce::String& error);

    /// @brief Whether both ends came from two preset files (3.3) rather than from a program
    ///        row. The program list has no row for such a pair, so the window says so instead
    ///        of naming a row that is not what plays. Not a parameter and not saved: it says
    ///        where the pair came from, and a program change or a document clears it.
    bool pairIsFromFiles() const { return m_pairFromFiles; }

    /// The name of the row a document gave the pair (3.1), empty when no document names it. A
    /// user row sits beside the 18 this build ships; the document writes the sound, the state
    /// carries both, and a reopen returns the row and its pair.
    const juce::String& userRowName() const { return m_userRowName; }

    /// Name the row a document gave the pair, as the window's rename box does (3.1). The
    /// document still owns the row, so an empty name leaves the row as it was: a player ends
    /// the row with endUserRow().
    void renameUserRow(const juce::String& name);

    /// End the row a document named, as the window's Delete does (3.1). The pair keeps playing:
    /// the row is a name for the sound, not part of it.
    void endUserRow() { setUserRowName({}); }

    /// @brief One end as a document of its own (schema version 11): its twenty-two Classic
    ///        values, its thirteen Modern values, its routing and its module set, under
    ///        `"end": "a"` or `"b"` and with no morph block, because the axis and the two
    ///        durations belong to the pair. `end` records where it was written from; importing
    ///        it writes one end alone, chosen at import time.
    juce::String endAsJson(char side) const;

    /// @brief Write one end to a file, as endAsJson() builds it.
    bool saveEndToFile(const juce::File& file, char side, juce::String& error) const;

    /// @brief Write the current pair to a file, or apply a file written by this or another
    ///        build. The file is the document's UTF-8 JSON; reading validates it exactly as
    ///        applyPresetJson() does, including the chosen destination for a one-end document.
    ///        Both are message-thread calls, like the state hooks.
    bool savePresetToFile(const juce::File& file, juce::String& error);
    bool loadPresetFromFile(const juce::File& file, juce::String& error, char into = 0);

    /// @brief The folder a preset browser opens: "MorpheusFX Presets" in the user's documents.
    ///        Export's chooser starts here and Import lists it, so a preset written with one
    ///        button is a row the other shows and a session's recall is a press rather than a
    ///        dialog.
    static juce::File presetFolder();

    /// @brief One row of the preset browser (5.3): a document in the folder, as the window
    ///        shows it.
    struct PresetEntry
    {
        juce::File file;
        /// The file's name without its extension, which is what the row shows.
        juce::String name;
        /// Whether the document is a pair, and which end it carries when it is not. A one-end
        /// document asks which end to write it to when it is opened, so a browser that lists
        /// one has to know that before it can offer it.
        bool pair{true};
        char end{0};
        /// The player's own word about the document (3.2), and whether it is a favourite. Both
        /// live in the folder's index, not in the document: a document is the sound, and a tag
        /// is what a player calls it.
        juce::String tag;
        bool favourite{false};
    };

    /// @brief The folder's presets, in the order a browser shows them: the .mfxp documents this
    ///        build can open, one level deep, sorted by name without regard to case.
    ///
    /// A file the reader refuses is not a row: a browser that listed it would offer a press
    /// that can only fail, and the folder is a library of documents this build opens rather
    /// than of file names. Nothing here reads or changes the processor, so a console check can
    /// measure the listing without a window - a hosted binary gives that check its own.
    static std::vector<PresetEntry> listPresetsIn(const juce::File& folder);

    /// @brief The row a browser shows after a step (5.3): `step` rows from the row holding
    ///        `current`, wrapping at either end, or -1 when the folder is empty. A file the
    ///        folder no longer holds has no row, so it reads as no current: a step forward
    ///        opens the first row and a step back the last. Pure, so a console check can walk
    ///        a folder without a window.
    static int stepPresetEntry(const std::vector<PresetEntry>& entries,
                               const juce::File& current, int step);

    /// @brief The folder's index (3.2): the tags and favourites, one line per document, beside
    ///        the documents rather than in them.
    ///
    /// A line is `file name<TAB>tag<TAB>1`; a line whose tag is empty still carries the star.
    /// The file is read leniently - a missing index is a library with no tags - so a player who
    /// edits it by hand cannot break the browser.
    static juce::File presetIndexFile(const juce::File& folder);

    /// @brief Give one document a tag, or take its tag away with an empty one. The favourite
    ///        stays as it was, and a row with neither leaves the index.
    static void setPresetTag(const juce::File& folder, const juce::File& file,
                             const juce::String& tag);

    /// @brief Mark one document as a favourite, or clear the mark. The tag stays as it was.
    static void setPresetFavourite(const juce::File& folder, const juce::File& file,
                                   bool favourite);

    /// @brief The rows whose every word matches (3.2), in the order they arrived.
    ///
    /// One rule: the query is words, and every word must match. `*` is a favourite, `#word`
    /// matches the tag only, and any other word matches the name or the tag, without regard to
    /// case. No words keeps every row. Pure, so a console check can filter a folder without a
    /// window and the browser walks the same rows the check did.
    static std::vector<PresetEntry> filterPresetEntries(const std::vector<PresetEntry>& entries,
                                                        const juce::String& query);

    /// @brief Write the user bank to a file: all thirty-two slots under their own document and
    ///        version (`docs/Bank-Schema.md`), rather than the project state's element, so a
    ///        library can travel to another instance on its own. A bank is the slots: the
    ///        pairing and where each end stands stay with the instance, so the file names no
    ///        end and carries no parameter values beyond the slots.
    bool saveBankToFile(const juce::File& file, juce::String& error) const;

    /// @brief Read a bank document into this instance, replacing the whole bank. A slot the
    ///        writer had not stored is not applied - the reader keeps the effect that slot
    ///        ships with - so a bank written now cannot freeze one build's table into a later
    ///        user's library, and a later reading still reaches every slot nobody stored. On a
    ///        refusal nothing changes: not a slot, not a pairing. A read clears the pairing,
    ///        because a bank names no end. Message-thread call, like the state hooks.
    bool loadBankToFile(const juce::File& file, juce::String& error);

    /// @brief The folder a bank is written to: "MorpheusFX Banks" in the user's documents,
    ///        beside the presets a browser reads and for the browser's reason - a press writes
    ///        a path a check can drive. A name changes the file inside the folder, not the
    ///        folder, so the row needs no dialog and the list has one place to look.
    static juce::File bankFolder();

    /// @brief The name a bank has before a player gives it one (9.1b): the file a new window
    ///        writes, and what a name with no letters left becomes. One spelling, because the
    ///        window shows it and `bankFileNamed()` makes the file from it.
    static constexpr const char* kStandingBankName = "MorpheusFX Bank";

    /// @brief The file one named bank is written to (9.1b): `<name>.mfxb` in `folder`, or the
    ///        standing bank's file when `name` is empty.
    ///
    /// A name is a file name, so the text a file system refuses is taken out, a name that ends
    /// in `.mfxb` is not doubled, and a name with no letters left is the standing bank's. The
    /// result always sits in `folder`, so a name cannot reach another directory.
    static juce::File bankFileNamed(const juce::File& folder, const juce::String& name = {});

    /// @brief The names of the banks in `folder` (9.1b): the `.mfxb` files one level deep,
    ///        sorted without regard to case. That is the list a player picks a bank from, and
    ///        the folder is made only when a press writes there, so a missing folder is an
    ///        empty list. Nothing here reads or changes the processor, so a console check can
    ///        list a folder it wrote.
    static juce::StringArray bankNamesIn(const juce::File& folder);

    /// @brief Set one cell of one end's routing.
    ///
    /// A cell is program data rather than a parameter, so this is the only path an edit takes
    /// to the sound: it writes the end's grid, folds both grids into the configurations the
    /// controller publishes from, and tells the host that state outside its parameters has
    /// changed - the call that makes a project save keep the routing. The grid clamps the
    /// percent to -100..100, so a value from a control can never be out of range.
    /// @param side 'a' or 'b'
    /// @param source MatrixSource value, 0 .. kMatrixSourceCount-1
    /// @param destination EnvelopeDestination value, 1 .. kMatrixDestinationCount
    /// @return false for a side other than 'a'/'b', or a slot outside the grid (nothing changes)
    bool setMatrixCell(char side, std::uint32_t source, std::uint32_t destination, int percent);

    /// @return one end's cell in percent; 0 for a side or slot outside the grid
    int getMatrixCell(char side, std::uint32_t source, std::uint32_t destination) const;

    /// @brief Choose one end's module set: the modules the engine builds for that end (S13).
    ///
    /// A set is program data rather than a parameter, like the matrix, so this is the path an
    /// edit takes and the call that makes a project save keep it. The caller validates first:
    /// the editor asks the validator and the budget so it can show the reason, and this writes
    /// what it is given, so the page and the sound cannot disagree about why a set was refused.
    /// @param side 'a' or 'b'
    /// @return false for a side other than 'a'/'b' (nothing changes)
    bool setModuleSet(char side, const MorphFX::GraphTopology& set);

    /// @brief Draw a random patch from `seed` and make it the pair (4.3): both ends'
    ///        Classic and Modern values and the module set they share, written through the
    ///        host parameters so the host and the editor both see the draw. The patch
    ///        routes nothing (S8), so both grids are cleared. The pair's own controls -
    ///        position, curve, the two durations, the duck, the pattern, freeze, the
    ///        preview and the tempo - keep their values, because a scramble is a new patch
    ///        rather than a new performance. The register pairing is cleared and both ends
    ///        are marked imported, so a later tempo change cannot re-resolve the drawn
    ///        delays from the program row that was playing. Deterministic: one seed draws
    ///        one patch on every platform (S8).
    void scramble(std::uint32_t seed);

    /// @brief The distance a near draw travels (item 20): one quarter of the way from the
    ///        patch that is playing toward a fresh draw, in the travel the parameter table
    ///        defines - the law interpolateParameter() states. A stepped control keeps its
    ///        choice below one half, and a routing cell moves a quarter toward the draw's
    ///        empty grid, rounded to whole percent.
    static constexpr float kNearDrawDistance = 0.25f;

    /// @brief Draw a variation near the patch that is playing (item 20): a fresh draw from
    ///        `seed` blended kNearDrawDistance into the current pair, through the same
    ///        interpolation a morph publishes. Each end keeps its own module set, so a draw
    ///        stays near in structure and a pair whose ends build different sets is not
    ///        refused as a capture is. The pair's own controls keep their values, and the
    ///        draw is an edit the undo stack puts back. Deterministic: the same seed on the
    ///        same pair makes the same variation on every platform.
    void nearDraw(std::uint32_t seed);

    /// @brief The seed the next press draws from: the processor's random source (4.3), a
    ///        counter, so a session's scrambles and near draws form a sequence rather than
    ///        repeating one patch and a report of a bad draw can name the seed it came from.
    ///        Message thread only.
    std::uint32_t nextScrambleSeed() { return ++m_scrambleCounter; }

    /// @brief Text for one slot, built from its values when it is asked for: "120/160 ms"
    ///        for the pair's two echoes, "empty" for a slot still holding the neutral
    ///        effect, and "provisional" for a slot still playing the handoff's seeds. A slot
    ///        playing a clamped RATE says so too - "120/160 ms (rate clamped at 20 Hz)" -
    ///        because `registerRateIsClamped()` is the only place the clamp becomes visible.
    ///        Nothing is cached or stored, so the text cannot drift from the bank. An
    ///        out-of-range index returns an empty string.
    juce::String describeRegister(int index) const;

    /// @brief Whether a slot plays a RATE the panel cannot reach: one of its two LFO
    ///        frequencies sits at the top of the parameter's range, which is what RATE 1 and
    ///        RATE 2 above the panel's 49 become (`Phase-3-Control-Mapping.md` D9 - the clamp
    ///        stays, and it has to be visible). The panel has no value that names that top: 49
    ///        is 19.3 Hz and 50 is already the clamp, so a slot at 20 Hz cannot be read as one
    ///        whose own panel value is 20 Hz. Derived from the two stored frequencies whenever
    ///        it is asked, so a reading later filled into the table needs no flag of its own,
    ///        and a stored slot is flagged the same way a shipped one is. An out-of-range slot
    ///        answers false.
    bool registerRateIsClamped(std::size_t slot) const;

    /// @brief Pair one end freely: write that register's twenty-two values into the side's
    ///        parameters and record the slot. The parameters stay what the host, the editor
    ///        and the DSP read, so the bank adds storage and no second copy of the patch.
    ///        When the other end is also a slot and both carry a rate, the pair's morph timing
    ///        is written too; a single selection leaves the timing alone, because the curve
    ///        and duration describe the pair, not one end of it. A rate the slot ships with is
    ///        its provisional seed, not a reading, and it takes part: the slot plays the seed,
    ///        and nothing else would set a factory pair's timing.
    /// @return false for a side other than 'a'/'b' or a slot outside the bank.
    bool selectRegister(char side, int index);

    /// @brief Store one end's current effect into a slot, overwriting it. Registers are
    ///        recycled, not appended, so there is no cap to hit. The end keeps playing what
    ///        it played; the slot is a copy, not a selection. The slot also keeps the pair's
    ///        morph rate for this end when the current timing is exactly a pair of panel rates
    ///        (`morphRates`), and records 0 when it is not.
    /// @return false for a side other than 'a'/'b' or a slot outside the bank.
    bool storeRegister(char side, int index);

    /// @brief Move one slot onto another: the destination holds the effect and the store the
    ///        source held, and the source becomes a slot the project never stored into, so it
    ///        plays the preset it ships with again. A move is one effect changing place rather
    ///        than a copy, so the destination's own effect is overwritten and the bank still
    ///        has exactly one copy of what moved.
    ///
    ///        The two ends follow: an end paired with the source names the destination now,
    ///        so what it plays is still the slot it says. An end paired with the destination
    ///        is unpaired, because the effect it was selected from is no longer in the bank -
    ///        it goes on playing that effect, but no slot describes it. The parameters, the
    ///        morph timing and the program row are untouched, so a move changes no sound.
    /// @return false for a slot outside the bank, or for a move onto itself (nothing changes)
    bool moveRegister(int from, int to);

    /// @brief Copy one end's whole setting onto the other: its twenty-two Classic values, its
    ///        thirteen Modern values, its routing grid and its module set. The morph controls
    ///        are the pair's rather than a side's, so Position and the timing stay where they
    ///        are. The destination is the source's effect now, not the register or imported
    ///        pair it named, so its pairing is cleared as a program load clears both. Message
    ///        thread only, like selectRegister().
    /// @return false for a side other than 'a'/'b', or for a copy onto its own side.
    bool copyEnd(char from, char to);

    /// @brief Swap the two ends: each plays the other's whole setting. Two copies through one
    ///        snapshot, so neither end is lost, and both ends lose the register or imported
    ///        pairing they named. Position and the morph timing belong to the pair and stay.
    ///        Message thread only, like copyEnd().
    void swapEnds();

    /// @brief Capture the blend at the current Morph Position into both ends: each end takes
    ///        the pair's own interpolated values, the routing interpolated cell by cell, and
    ///        the module set the position names. Position stays where it is, so the pair goes
    ///        on playing what it played; both ends stop being a register or an imported pair.
    ///        Both ends receive it because the engine crossfades two delay paths by Position:
    ///        one end carries one path, which is never the blend.
    ///
    ///        A pair whose ends build different module sets is refused: one set goes into both
    ///        ends, so either end's would drop the other graph and the sound would change with
    ///        no control moved. Nothing is written on a refusal, so the pair goes on playing
    ///        what it played.
    ///        Message thread only, like copyEnd().
    /// @return false and fills `refusal` with the reason when the pair was not captured
    bool captureBlend(juce::String& refusal);

    /// @brief Put the pair on the undo stack (5.4): the editor calls it when a rotary's drag
    ///        starts, which is the burst of moves a hand makes, and the processor calls it
    ///        before each edit it performs. The step carries the name of the control or the
    ///        press that made it, because the history is a list a player reads (5.4). Message
    ///        thread only, like the edits themselves.
    void beginUndoEdit(const juce::String& step);

    /// @brief Remove the last undo step when it is `step`, for a press that changed nothing.
    void dropUndoEdit(const juce::String& step);

    /// @return whether an edit is waiting to be undone.
    bool canUndo() const;

    /// @brief Put the pair back as it was before the last edit and drop that edit from the
    ///        stack. Nothing is pushed, so an undo is not itself an edit and the next press
    ///        steps further back; restoreUndoStep() reaches any step the history names. A pair
    ///        put back is a copy rather than a bank selection, so
    ///        both ends lose the register pairing they named, as a copy leaves them.
    /// @return false when nothing is waiting; the pair is unchanged then.
    bool undo();

    /// @brief How many steps the history holds (5.4): the edits a player can still step back
    ///        through, oldest first.
    int undoStepCount() const;

    /// @return the name of step `index`, counting from the oldest, or an empty string when
    ///         the history has no such step
    juce::String undoStepName(int index) const;

    /// @brief Put the pair back as it was before step `index` and drop that step and every
    ///        step after it: those edits were made to a pair this one replaces, so the list
    ///        keeps only the steps the pair can still be at.
    /// @return false when the history has no such step; the pair is unchanged then
    bool restoreUndoStep(int index);

    /// @brief A/B compare (5.4): swap the live pair with the one the compare slot holds, so an
    ///        edit can be heard against the pair it replaced. The first press stores the live
    ///        pair and leaves it playing, because there is nothing to swap with yet; every
    ///        press after it swaps the two, so two of them return to where they started. The
    ///        slot is not the bank, a program row or project state: it lives as long as the
    ///        instance, and a swap is pushed onto the undo stack.
    void comparePair();

    /// @return whether the compare slot holds a pair.
    bool hasComparePair() const;

    /// @brief The four stored pairs (3.4): slots 0 to 3 each hold the pair and the axis a
    ///        press put there, so a player can set one idea aside, try another and come back.
    ///        A slot holds the compare slot's data, but unlike that slot the four travel in the
    ///        project's state, under a `SNAPSHOTS` element written only when a slot holds a
    ///        pair, so a reopened project brings them back. A recall is an edit the undo stack
    ///        puts back; a store is not an edit, because it changes what can be recalled
    ///        rather than what is heard.
    static constexpr int kSnapshotCount = 4;

    /// @return whether the slot holds a pair. A slot outside 0 to 3 holds nothing.
    bool hasSnapshot(int slot) const;

    /// @brief Write the live pair into the slot, over whatever it held.
    void storeSnapshot(int slot);

    /// @brief Put the slot's pair back, over the live one, and push the live pair onto the undo
    ///        stack first, so a recall can be undone like any other edit.
    /// @return false when the slot is empty; the pair is unchanged then.
    bool recallSnapshot(int slot);

    /// @brief The four assignable knobs on the Live page: each holds either the id of a host
    ///        parameter or an empty string for None. The assignment is a session preference,
    ///        not a parameter or program value, so it travels in a `LIVEKNOBS` element of the
    ///        project state and no preset carries it.
    static constexpr int kLiveKnobCount = 4;

    /// @brief The curated host parameters a Live knob may drive, in list order: continuous
    ///        pair controls first, then each end's Classic and Modern dials. The editor, the
    ///        setter and the state reader share this one list, so a knob target has one rule.
    static const std::vector<juce::String>& liveKnobTargets();

    /// @return whether `parameterId` is one of the curated Live knob targets.
    static bool isLiveKnobTarget(const juce::String& parameterId);

    /// @return the host parameter id a knob drives, or empty for None. A slot outside 0 to 3
    ///         reads as None.
    juce::String liveKnobTarget(int slot) const;

    /// @brief Point one knob at a curated host parameter, or None with an empty id. An id
    ///        outside the curated list is stored as None rather than leaving a knob bound to
    ///        nothing. A real change tells the host its non-parameter state moved.
    void setLiveKnobTarget(int slot, const juce::String& parameterId);

    /// @brief The end `ParameterId::Preview` names: 'a', 'b', or 0 for the pair.
    ///
    /// A preview is an audition rather than a setting the processor keeps: the value lives in
    /// the parameter, so the editor's buttons and a host's automation write the same thing and
    /// the sound cannot be one end while the control says another.
    char previewedEnd() const;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

private:
    void handleAsyncUpdate() override;

    /// Rewrite the current program's delay parameters if the tempo moved since the last
    /// resolve. Message thread only: it calls setValueNotifyingHost().
    void refreshTempo();

    /// Start the pair's glide from a note-on (8.1): the end it is not at, over the Duration.
    /// Message thread only, for the reason the program change waits for it.
    void startNoteGlide();

    /// Write the current row's divided lines - and the bank's readings - against `bpm`, leaving
    /// the lines a tempo change may not claim alone. The one place a tempo becomes delay times,
    /// so a host change, a tap and a project's opening tempo cannot resolve differently.
    void resolveEchoesAt(double bpm);

    /// Resolve the current row's divided lines into the configurations at the tempo the block
    /// has handed over - a playhead's change or a tap - by the rule `resolveEchoesAt()` uses.
    /// The message thread writes the parameters a block later, so without this the first block
    /// after a host's change repeats at the tempo the host left. Audio thread: atomics and the
    /// program table only, no allocation.
    void resolveBlockTempo(double bpm);

    /// Write the tempo in force into `ParameterId::TapTempoBpm`, the host's copy of the tap, so
    /// the value a host reads is the tempo the divisions were resolved at.
    void publishTapTempo(double bpm);

    /// The tempo the lines were resolved at, recorded beside its host copy. Every writer of
    /// `m_resolvedBpm` goes through here, so a load or a recall cannot leave the parameter
    /// reading a tempo the lines are not at - which the block would take for a tap.
    void recordTempoInForce(double bpm);

    /// Write the four delay lines a program's divisions name, leaving a line at 0 alone so a
    /// program without divisions keeps the milliseconds its row stores. With `isTempoChange`
    /// this is a tempo change rather than a load, and only the lines a change may claim are
    /// written: not an end the user paired to a register or one an imported preset supplied, and
    /// not a line that no longer holds what `resolvedBpm` gave it, because a hand or a host wrote
    /// it since. A load passes false and 0, and writes every line it divides.
    void writeDelayDivisions(const std::array<int, 4>& divisions, double bpm,
                             bool isTempoChange, double resolvedBpm);

    /// @brief The divisor one end picked (9.2): 0 for Row, else the note value's number. One
    ///        reader, so a load, a tempo change and a resolve cannot disagree about it.
    int pickedDivision(std::size_t side) const;

    /// Write a pair's morph timing from its two panel rates: the duration and the curve the
    /// controller reads. One place for the write, so a program load and a register selection
    /// cannot derive the timing differently.
    void writeMorphTiming(int rateA, int rateB);

    /// Publish the automated morph targets into the engine. Control thread work per
    /// block: atomic stores, no allocation.
    void publishAutomatedParameters();

    /// @brief Hand the block's host position to the engine the sequencer reads (3.3).
    void applyTransport(MorphFX::CoreEngine& engine) noexcept;

    /// @brief The position the sound is at: the previewed end's (A 0, B 1) while one is held,
    ///        otherwise the MorphPosition parameter. The one place the preview is turned into a
    ///        position, so prepareToPlay, processBlock and a capture cannot map it differently.
    ///
    /// The parameter rather than the controller's position, which is stale until the first
    /// block: preparing the patch, capturing before any render and the first block all have to
    /// read the value the control shows and a state save records, and the position the pair is
    /// heading for even while a move runs.
    float soundingPosition() const;

    /// Which end a graph's set belongs to. The pair exists only while the two ends name
    /// different sets, so a set that is not A's is B's; each graph then takes its own end's
    /// diffusion tap lengths (6b).
    MorphFX::DiffusionTable endOf(const MorphFX::GraphTopology& topology) const;

    /// Pick up host automation of the A/B program parameters. Values that have not
    /// changed are left alone, so the common case is a compare per parameter.
    void syncRunningConfigurationsFromParameters();
    /// @brief Fold the host parameters into the message-thread configurations.
    void refreshConfigurationsFromParameters();
    /// @brief Refresh the message-thread configurations from the parameters and publish them.
    void publishConfigurationsFromParameters();
    /// @brief Copy the matrix into the two configurations the controller publishes from.
    void pushMatrixIntoConfigurations();
    /// @brief The learn slot that holds a parameter, reusing an existing slot or a free one.
    ///        Message thread only; returns 0 when the table is full.
    int learnSlotFor(juce::AudioProcessorParameter* parameter);
    /// @brief Clear slots that no CC and no pending learn uses any more. Message thread only.
    void releaseUnusedLearnSlots();

    /// One end's program data: the thirty-one values in engine units, the routing grid and the
    /// module set. A copy and a swap move exactly this, in one place so neither can miss a
    /// category.
    struct EndSnapshot
    {
        std::array<float, kProgramParameterCount> classic{};
        std::array<float, kModernParameterCount> modern{};
        MorphFX::MatrixGrid matrix;
        MorphFX::GraphTopology modules;
    };

    /// @return one end's program data, read from the parameters and the bank-free sources the
    ///         host and the DSP share. A side that is not 'a'/'b' answers an empty snapshot.
    EndSnapshot snapshotEnd(char side) const;

    /// @brief Write a snapshot into one end: the parameters through their own parameters, the
    ///        routing and the module set through the processor's paths, one host notification
    ///        for both, and the end no longer paired to a register or an imported pair.
    void applyEnd(char side, const EndSnapshot& snapshot);

    /// A whole pair's program data and the morph axis: what undo and the compare slot put
    /// back. The curve family travels with the curve, because the two shape the axis together.
    /// The timing, the duck, the pattern and the performance switches are settings a session
    /// keeps rather than edits a hand undoes, so they stay out.
    ///
    /// Where the pair came from travels with it: an undo or a compare swap back to a program
    /// pair has to put the program list's row back, and a swap the other way has to name the
    /// two files the pair came from.
    struct PairSnapshot
    {
        EndSnapshot a;
        EndSnapshot b;
        float position{0.0f};
        float curve{0.0f};
        float curveFamily{0.0f};
        bool fromFiles{};
        /// The edit's name (5.4), so the window's list can say what a press would put back.
        /// Carried by the snapshot rather than kept beside it, so a step cannot arrive with
        /// another step's name.
        juce::String step;
    };

    /// @return the live pair's snapshot, read from the parameters and the two configurations.
    PairSnapshot snapshotPair() const;

    /// @brief Write a snapshot into both ends and the axis. Both ends go through applyEnd, so
    ///        the routing and the module set travel with the values.
    void applyPair(const PairSnapshot& snapshot);

    /// @brief Put the live pair on the undo stack under `step`, dropping the oldest entry past
    ///        kUndoDepth.
    void pushUndo(const juce::String& step);

    /// 0 for 'a', 1 for 'b', -1 for anything else.
    static int sideIndex(char side);

    /// Every slot back to the effect its preset ships with. Called at construction, and on
    /// load before a state's registers are read, so a state without them leaves the bank as
    /// the unit ships rather than keeping whatever the instance was playing.
    void fillRegistersFromPresetDump();

    /// The bank document (`docs/Bank-Schema.md`): what saveBankToFile() writes and
    /// applyBankJson() reads, split out so the check can exercise the text without a disk.
    juce::String bankAsJson() const;
    bool applyBankJson(const juce::String& text, juce::String& error);

    /// Re-derive every slot the project does not own at `bpm`, leaving the stored ones as the
    /// user stored them. The bank's echo readings are divisions, so this follows a tempo change.
    void refillShippedRegisters(double bpm);

    /// @brief The one call site of the transition (S12b): compare the set the running graph
    ///        was built with against the one the position names, and begin a change when they
    ///        differ.
    ///
    /// A change starts a fade to 1 in the pair, so the graph already playing stays audible
    /// while the new one is adopted at mix 0. Everything it refuses - a fade already running, a
    /// graph waiting for the retirement timer, a set the engine cannot build - leaves the
    /// output as it was, and the next block decides again.
    void adoptGraphFor(float position);

    /// @brief Collect a freed outgoing graph on the message thread while one is due (S12b).
    void timerCallback() override;

    /// @brief One log line for a refused prepare: the host chose the rate, so a trace is all
    ///        the adapter can offer.
    void reportRefusedPrepare(double sampleRate);

    /// Both ends back to "not from the bank": a factory program, or a state being loaded.
    void clearRegisterPairing();

    /// The single engine, used while both ends share a set. A project that names two sets
    /// prepares the pair instead, and this one stays unprepared (S12b).
    MorphFX::CoreEngine m_engine;
    MorphFX::GraphCrossfade m_graphs;
    MorphFX::MorphController m_morph;
    /// One log line per refusal episode, rather than one per block. A change the engine can
    /// build clears it, so a later refusal is a new trace.
    bool m_refusedSetLogged{false};
    juce::AudioProcessorValueTreeState m_state;

    std::atomic<float>* m_positionValue{nullptr};
    /// The position the last block read from the parameter: a different one came from a hand,
    /// a host or automation, where the controller's own publishing never writes it mid-move.
    float m_positionParameterSeen{0.0f};
    /// One pending Position write: the replaced value in the upper 32 bits and the settled
    /// value in the lower 32 bits. Both are 0..1 floats, so all ones marks no pending write.
    static constexpr std::uint64_t kNoPendingPosition = ~std::uint64_t{0};
    std::atomic<std::uint64_t> m_pendingPosition{kNoPendingPosition};
    /// The last few Position write-back steps: the value replaced and the value written, with
    /// the frame count when it was written. A host parameter change that repeats a whole
    /// recent step is the plugin's own echo arriving late, not a hand or host write; treating
    /// it as one would recentre a running drift or abort a move. A hand or host write of an
    /// old drifted value alone does not match a step and still moves the centre. Steps older
    /// than the window are forgotten. A written value of -1 marks an unused slot, because a
    /// real value is 0 to 1. Each slot has a sequence count: odd while the message thread
    /// writes it, so the audio thread can reject a torn read.
    static constexpr int kPositionEchoCount = 16;
    static constexpr long long kPositionEchoWindowFrames = 16384;
    std::array<std::atomic<float>, kPositionEchoCount> m_positionEchoFrom{};
    std::array<std::atomic<float>, kPositionEchoCount> m_positionEchoes{};
    std::array<std::atomic<long long>, kPositionEchoCount> m_positionEchoFrames{};
    std::array<std::atomic<std::uint32_t>, kPositionEchoCount> m_positionEchoSequence{};
    /// Message thread only, like rememberPositionEcho().
    int m_positionEchoNext{0};
    std::atomic<long long> m_positionFrame{0};
    void rememberPositionEcho(float replaced, float written);
    bool isPositionEcho(float replaced, float written) const;
#if defined(MORPHFX_ECHO_SCAN_TEST)
    /// HostCheck only: pauses the writer after it marks a slot odd, or the reader after
    /// it reads a slot before it checks the sequence again.
    friend struct PositionEchoTestAccess;
    std::function<void(int)> m_positionEchoTestPause;
    std::function<void(int)> m_positionEchoScanTestPause;
#endif
    std::atomic<float>* m_curveValue{nullptr};
    std::atomic<float>* m_curveTypeValue{nullptr};
    std::atomic<float>* m_durationValue{nullptr};
    /// The morph's duration in beats, or 0 for the millisecond one (2.3). Published with the
    /// duration and the tempo, because the core resolves the three into a duration.
    std::atomic<float>* m_durationBeatsValue{nullptr};
    /// The end a preview holds, or off: read every block, so the controller sounds the end the
    /// parameter names without the pair's position ever being written.
    std::atomic<float>* m_previewValue{nullptr};

    // The A/B configurations on the message thread. The audio thread reads its own copies
    // inside the controller's running configurations, so no block reads these fields.
    MorphFX::MorphConfiguration m_configA;
    MorphFX::MorphConfiguration m_configB;
    /// Each end's matrix cells: program data, not parameters, because a cell would cost a host
    /// parameter per entry (Phase-4-S3). Held here so a preset and a project carry them, and
    /// pushed into the configurations the controller reads.
    MorphFX::MatrixGrid m_matrixA;
    MorphFX::MatrixGrid m_matrixB;
    std::array<std::atomic<float>*, kProgramParameterCount> m_programA{};
    std::array<std::atomic<float>*, kProgramParameterCount> m_programB{};

    /// The Modern parameters' two ends, held by pointer for the same reason as the program
    /// ones: the block folds them into the morph configurations without building an id.
    std::array<std::atomic<float>*, kModernParameterCount> m_modernA{};
    std::array<std::atomic<float>*, kModernParameterCount> m_modernB{};

    /// The sequencer's ten atomics in kSequencerParameters order, read every block so the
    /// controller's step reads see host automation of the pattern without a state lookup.
    std::array<std::atomic<float>*, kSequencerParameterCount> m_sequencer{};

    /// The echo gate's ten atomics in kEchoGateParameters order, read every block so the
    /// engine sees host automation of the pattern without a state lookup.
    std::array<std::atomic<float>*, kEchoGateParameterCount> m_echoGate{};

    /// The two reverse amounts in kReverseParameters order, held for the preset reader and
    /// writer; the engine reads them from 17.2.
    std::array<std::atomic<float>*, kReverseParameters.size()> m_reverse{};

    /// The freeze switches in kFreezeParameters order, read every block so host automation
    /// reaches the engine on the block it is made.
    std::array<std::atomic<float>*, kFreezeParameters.size()> m_freeze{};

    /// The mute switches in kMuteParameters order, read every block for the freeze switches'
    /// reason: a host's write is the state the next block plays.
    std::array<std::atomic<float>*, kMuteParameters.size()> m_mute{};

    /// The ducking amount (4.2), read every block for the same reason: a host's write is the
    /// depth the next block ducks by.
    std::atomic<float>* m_ducking{};

    /// The pair's output trim (6.2), read every block: it is the last multiply, so a host's
    /// write is the level the next block leaves at.
    std::atomic<float>* m_outputTrim{};

    /// The wet return's tone tilt (7.1), read every block: the engine shapes the wet with it,
    /// and a host's write is the tilt the next block plays.
    std::atomic<float>* m_wetTilt{};

    /// The LFO's division (4.3), read every block: the engine resolves it against the tempo
    /// in force, and a host's write is the rate the next block modulates at. The morph does
    /// not write it (its policy is None), so this is the only path from the parameter to the
    /// engine.
    std::atomic<float>* m_lfoDivision{};

    /// The gesture switches (4.4), read every block for the same reason: a host's write is
    /// the capture or the replay the next block runs.
    std::atomic<float>* m_gestureRecord{};
    std::atomic<float>* m_gesturePlay{};

    /// The drift autopilot (12.2), read every block: the controller moves Position around
    /// the held centre with them, and a host's write is the drift the next block plays.
    std::atomic<float>* m_driftDepth{};
    std::atomic<float>* m_driftSpeed{};

    /// Echo swing (13.1), read every block: the engine moves every odd echo repeat later by
    /// it, and a host's write is the swing the next block plays.
    std::atomic<float>* m_echoSwing{};
    std::atomic<float>* m_tapeStop{};

    /// The same parameters by id, held so a program change writes them without
    /// rebuilding an id string and searching the state's table on every write.
    std::array<std::array<juce::RangedAudioParameter*, kProgramParameterCount>, 2>
        m_programParameters{};

    /// The block's largest output magnitude per bar, written by processBlock() and read and
    /// cleared by the editor's meter. Atomics because the two are different threads; 0 is
    /// silence, so an empty bar is the plugin passing nothing rather than a failed read.
    std::array<std::atomic<float>, 2> m_outputPeak{};

    /// Interleaved scratch for the core's process() contract. Allocated in
    /// prepareToPlay(); processBlock() never resizes it.
    std::vector<float> m_interleaved;
    /// The sidechain key (6.1), interleaved at the same channel count as the main bus, so the
    /// engine reads one stride for both. Sized with m_interleaved; empty until the first
    /// prepare, which is why a key is only handed over when the buffer holds its channels.
    std::vector<float> m_interleavedKey;
    int m_numChannels{0};

    /// Index of the program last written into the parameters. Read by the host and by
    /// the VST3 wrapper's program-change parameter, which can arrive on any thread.
    std::atomic<int> m_currentProgram{0};

    /// What the next block does with the controller's program glide (3.2). A program change
    /// arms a start and an explicit write - an import, a copy, a state restore, a reset -
    /// cancels one; the block performs either where the controller's configurations are read,
    /// because those belong to the audio thread.
    enum class ProgramGlide { none, start, cancel };
    std::atomic<ProgramGlide> m_programGlide{ProgramGlide::none};

    /// Whether a block has rendered. A selection made before that is the patch the instance
    /// starts with - there is no sound to glide from - so the first block lands the row
    /// instead of sweeping in from the default pair. The end of a rendered block sets it, and
    /// nothing clears it: a host that re-prepares has still played, so later selections glide.
    std::atomic<bool> m_hasPlayed{false};

    /// The user bank. Fixed storage, like the program table it sits beside: a store on the
    /// message thread and a read from a block must not race on a reallocation.
    std::array<Register, kNumRegisters> m_registers{};

    /// Which slots hold the user's own effect: set by a store and by a state's rows, cleared
    /// whenever the bank is rebuilt from the build's table. This is what the writer and the
    /// provenance read instead of comparing values with the shipped effect - a comparison
    /// cannot tell a slot stored back unchanged from one the project never touched, so the
    /// store's provenance was lost across a reload. Plain
    /// bools: every read and write is on the message thread, because the block reads parameters
    /// rather than the bank.
    std::array<bool, kNumRegisters> m_registerStored{};

    /// The slot each end was last selected from, or -1. Atomic for the same reason as the
    /// program index: a selection can arrive while a block is running.
    std::array<std::atomic<int>, 2> m_registerForSide{};

    /// Whether each end's values came from an imported preset rather than the current program
    /// row. A tempo change must not re-resolve an imported pair's delays from a row that no
    /// longer describes it, so both the write of the delays and the state's record of this
    /// flag are needed. Atomic: written from the message thread, and read by the block that
    /// resolves its own tempo.
    std::array<std::atomic<bool>, 2> m_importedEnd{};

    /// Whether the live pair came from two preset files (3.3): the editor's program list has
    /// one row of its own for it, because no program names that pair. Written and read on the
    /// message thread, like the bank, so a plain bool.
    bool m_pairFromFiles{false};

    /// The document that names a user row (3.1), empty when none does. Written and read on the
    /// message thread, like the pair's provenance beside it, so a plain string.
    juce::String m_userRowName;

    /// Name or end the user row, and tell the host and the window that the list moved.
    void setUserRowName(const juce::String& name);

    /// The names a player gave rows (3.1), empty where a row keeps the name this build ships.
    /// A host writes one through changeProgramName(), the window reads them for its list, and
    /// the state carries them, so a project opens on the names it was saved with. Guarded
    /// because a host may ask for a name while the window draws one.
    juce::StringArray m_programNames;
    juce::CriticalSection m_programNameLock;

    /// What the window's list was last drawn from: a rename or a user row moves it, and the
    /// window rebuilds when it differs (3.1).
    std::atomic<int> m_listVersion{0};

    /// The MIDI learn map (4.1): a CC to a slot that holds one parameter. The audio thread
    /// reads the CC's slot and that slot's parameter without a lock, and a cleared CC points
    /// at nothing. Slots are reused per parameter and freed on clear, so the table never runs
    /// out from rebinding.
    static constexpr int kCcCount = 128;
    static constexpr int kLearnSlots = 128;
    /// On the heap, not in the object: a check that puts this processor on the stack is close
    /// to the stack's limit, and the map is not worth pushing it over.
    std::unique_ptr<std::atomic<int>[]> m_ccSlot;
    /// The value a block heard, -1 when none is waiting: the block records it and the message
    /// thread writes the parameter, because setValueNotifyingHost() is not for the block.
    std::unique_ptr<std::atomic<int>[]> m_ccPendingValue;
    std::unique_ptr<juce::AudioProcessorParameter*[]> m_learnSlots;
    std::atomic<int> m_learnTarget{0};
    /// The row a program change named (4.2), waiting for the message thread; -1 when nothing
    /// is waiting. A row is written into parameters, which that thread may do.
    std::atomic<int> m_pendingProgram{-1};
    /// Whether a note-on is waiting for the message thread (8.1). The note starts the pair's
    /// glide, which writes controller state and a parameter, so the block only records it. Two
    /// notes in one block are one press: a chord is a chord, not a run of turns.
    std::atomic<bool> m_noteGlide{false};
    /// A glide reversal the message thread asked for. The next block reverses the controller
    /// on the audio thread, so the message thread never writes its state.
    std::atomic<bool> m_reverseRequested{false};
    /// A timed move the editor asked for, as the end index (0 = A, 1 = B), or -1 when none.
    std::atomic<int> m_morphRequested{-1};
    /// The saved gesture rate when a state loaded before prepareToPlay(), so the span can be
    /// scaled once the real sample rate is known. Message thread only.
    double m_gestureRatePending{0.0};

    /// How many edits an undo can reach: the last few moves of a session rather than its whole
    /// history, so a long session cannot grow without bound.
    static constexpr std::size_t kUndoDepth = 16;
    /// The edits an undo puts back, oldest first.
    std::vector<PairSnapshot> m_undoStack;
    /// The pair A/B compare holds, or empty before the first press.
    std::optional<PairSnapshot> m_comparePair;
    /// The four stored pairs (3.4), empty until a press stores one; the pairs travel in the
    /// project's state.
    std::array<std::optional<PairSnapshot>, static_cast<std::size_t>(kSnapshotCount)>
        m_snapshots;
    /// The Live page's four assignable knob targets: a host parameter id or empty for None.
    /// Message thread only, like the snapshots' store and recall and the state hooks that
    /// carry them.
    std::array<juce::String, static_cast<std::size_t>(kLiveKnobCount)> m_liveKnobTargets{};
    /// The seed of the last scramble and the one the next press takes (4.3): a counter,
    /// so a session's sequence is reproducible and a bad draw can be reported as a seed.
    std::uint32_t m_scrambleCounter{0};

    /// The last tap's clock, or -1 while no tap is pending. Message thread only.
    double m_lastTapMs{-1.0};

    /// The host's copy of the tap (2.2), read every block so a host's write resolves through
    /// the same hop the playhead's tempo takes.
    std::atomic<float>* m_tapTempoValue{nullptr};

    /// The tempo source (M3), read every block: 0 Host, 1 Clock, 2 Tap.
    std::atomic<float>* m_tempoSourceValue{nullptr};
    /// The source the block last applied, so a switch resolves the new source's tempo.
    MorphFX::TempoSource m_appliedTempoSource{MorphFX::TempoSource::Host};

    /// The tap value the block last saw, so a resolve that writes it back is not read as a new
    /// tap. Set from the parameter in the constructor - the table's default is the only copy -
    /// and written by the block alone.
    double m_appliedTapBpm{0.0};

    /// An end whose hand-picked division was written (9.2), for the message thread to resolve:
    /// the pick writes that end's two delay lines, and parameters are not the audio thread's.
    std::array<std::atomic<bool>, 2> m_pendingTapDivision{};

    /// A write of one end's pick, from the window's list, a host, a preset or a program load.
    /// The listener only marks the end: the resolve follows on the message thread.
    void parameterChanged(const juce::String& parameterId, float newValue) override;

    /// The tempo to resolve at, handed from the block to the message thread: a playhead change
    /// or a tap, whichever wrote last. 0 means nothing is pending.
    std::atomic<double> m_pendingBpm{0.0};

    /// The host tempo, or the manual's 65 bpm default when the playhead reports none.
    /// Written from the block, read by the message-thread resolve.
    std::atomic<double> m_hostBpm{65.0};

    /// The host's musical position this block, for the sequencer (3.3): quarter notes when
    /// the playhead reports one, and whether the transport is rolling. Written by the block
    /// and read later in the same block, so a plain double is enough.
    double m_hostPpq{0.0};
    bool m_hostPlaying{false};
    bool m_hasHostPpq{false};

    /// The tempo the current program's delays were last resolved at, so a block that sees the
    /// same tempo does not queue work every time.
    std::atomic<double> m_resolvedBpm{65.0};

    /// MIDI clock (M1): the frames between two clocks, measured by the block, and the mean of
    /// the last 24 intervals - one beat - which the message thread turns into a tempo when a
    /// clock has arrived and the playhead gives none. `m_clockPending` is raised by a new
    /// interval, so another message's async update cannot apply a stale tempo.
    std::int64_t m_lastClockFrame{-1};
    std::int64_t m_clockFrame{0};
    std::array<std::int64_t, 24> m_clockIntervals{};
    std::size_t m_clockIntervalCount{0};
    std::size_t m_clockIntervalIndex{0};
    std::atomic<double> m_clockIntervalFrames{0.0};
    std::atomic<bool> m_clockPending{false};
    /// The rate prepareToPlay was given. The clock's frames are only a tempo at a rate, and
    /// getSampleRate() is the host's to set: a caller that prepares without it reads 0.
    double m_clockSampleRate{0.0};
    /// Set when the block's playhead names a positive tempo; read on the message thread.
    std::atomic<bool> m_hasHostTempo{false};
    /// The plugin's own transport (M2): a count of clocks from the last Start, so the ppq is
    /// exact at 1/24 beat per clock. Stop freezes the count; Continue resumes it. The engine
    /// takes it only while the host's playhead has no position.
    std::int64_t m_clockTicks{0};
    bool m_clockPlaying{false};
    bool m_hasClockTransport{false};

    /// The tempo the block that is about to render plays at, which is the host's from the
    /// block's own playhead rather than the resolved figure the message thread reaches a block
    /// later. A host's first block then renders the LFO's division and the sequencer's steps
    /// at the host's tempo, not at the fallback one block of a 3 s render would pin. Written
    /// by the block from the playhead, and by a tap or `setHostTempo()` (a check has none).
    std::atomic<double> m_blockBpm{65.0};

    /// The tempo this block handed to the message thread, from the playhead's change or a tap,
    /// and has not seen resolved yet. The block resolves the divided delay lines at it before
    /// the host's parameter copy lands, so an echo does not wait a block for the new tempo.
    /// Written and read on the audio thread in one block's walk, so a plain double.
    double m_blockResolveBpm{0.0};

    /// The shifter's latency as the block last saw it, and the figure the host has been told.
    /// processBlock() may not call setLatencySamples(), so it records the figure here and hands
    /// the message thread the job; the pending one is written by the block, the applied one only
    /// from the message thread.
    std::atomic<int> m_pendingLatency{0};
    int m_appliedLatency{0};
};
