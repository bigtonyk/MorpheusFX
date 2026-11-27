#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <vector>

#include "CoreEngine.h"
#include "MorphController.h"

/// @brief Thin JUCE adapter around MorphFX::CoreEngine.
///
/// The adapter owns no DSP. It translates the host's block, channel layout and
/// parameter values into the core's contract, and the core does the processing.
///
/// Parameters are in two groups:
///
/// - The morph controls (position, curve, duration), exposed with their numeric
///   ParameterId as the id.
/// - The program parameters of both morph ends: every parameter except the three
///   morph controls, once for A and once for B, with ids "a<id>" and "b<id>". They
///   are automatable like any other parameter, and the controller republishes the
///   pair whenever one changes, so editing a program is audible without moving the
///   morph position.
///
/// The parameters are the single source of truth, and that includes the two
/// configurations: state is the parameter tree alone (each value under its id), and
/// both configurations are derived from it on load and rebuilt every block. There is
/// deliberately no second copy of the programs in the state - a duplicate would be
/// equal by construction at save and could only disagree with the parameters at load.
class PluginProcessor final : public juce::AudioProcessor
{
public:
    PluginProcessor();
    ~PluginProcessor() override = default;

    /// Program parameters are every id except this group; they are the ones the
    /// controller owns and the ones that are not part of a morph end.
    /// Appended in id order, never reordered: the editor and the program tables use
    /// this order positionally.
    static constexpr std::size_t kProgramParameterCount = 17;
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
            MorphFX::ParameterId::EnvelopeAmount};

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
    MorphFX::CoreEngine& getEngine() noexcept { return m_engine; }
    MorphFX::MorphController& getMorphController() noexcept { return m_morph; }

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
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 4.0; }

    /// @brief Host program list. A program is one complete A/B pair, written into the
    ///        parameters, which stay the single source of truth. These rows are this
    ///        build's working programs until the verified classic inventory replaces
    ///        them. The source's user storage is a bank of 32 single-effect registers
    ///        paired freely; that is a different shape from a pair row and is not built.
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    /// The rows this build ships. The source's user registers are not part of this list:
    /// they are a bank of their own, not extra program rows.
    int getNumFactoryPrograms() const;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

private:
    /// Publish the automated morph targets into the engine. Control thread work per
    /// block: atomic stores, no allocation.
    void publishAutomatedParameters();

    /// Pick up host automation of the A/B program parameters. Values that have not
    /// changed are left alone, so the common case is a compare per parameter.
    void syncProgramsFromParameters();

    MorphFX::CoreEngine m_engine;
    MorphFX::MorphController m_morph;
    juce::AudioProcessorValueTreeState m_state;

    std::atomic<float>* m_positionValue{nullptr};
    std::atomic<float>* m_curveValue{nullptr};
    std::atomic<float>* m_durationValue{nullptr};

    // The A/B configurations the controller publishes from, kept here so host
    // automation of a program parameter can be folded in without allocating.
    MorphFX::MorphConfiguration m_configA;
    MorphFX::MorphConfiguration m_configB;
    std::array<std::atomic<float>*, kProgramParameterCount> m_programA{};
    std::array<std::atomic<float>*, kProgramParameterCount> m_programB{};

    /// The same parameters by id, held so a program change writes them without
    /// rebuilding an id string and searching the state's table on every write.
    std::array<std::array<juce::RangedAudioParameter*, kProgramParameterCount>, 2>
        m_programParameters{};

    /// Interleaved scratch for the core's process() contract. Allocated in
    /// prepareToPlay(); processBlock() never resizes it.
    std::vector<float> m_interleaved;
    int m_numChannels{0};

    /// Index of the program last written into the parameters. Read by the host and by
    /// the VST3 wrapper's program-change parameter, which can arrive on any thread.
    std::atomic<int> m_currentProgram{0};
};
