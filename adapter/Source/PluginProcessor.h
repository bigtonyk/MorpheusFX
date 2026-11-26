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
/// Both morph configurations are also written into the plugin state by id, so a
/// saved project carries the pair independently of whatever automation happened to
/// be running. See getStateInformation().
class PluginProcessor final : public juce::AudioProcessor
{
public:
    PluginProcessor();
    ~PluginProcessor() override = default;

    /// Program parameters are every id except this group; they are the ones the
    /// controller owns and the ones that are not part of a morph end.
    static constexpr std::size_t kProgramParameterCount = 9;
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
            MorphFX::ParameterId::FilterResonance};

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    /// @brief Stable string id for a morph control: its numeric ParameterId.
    static juce::String parameterId(MorphFX::ParameterId id);

    /// @brief Stable string id for one side's copy of a program parameter:
    ///        "a<id>" or "b<id>".
    static juce::String programParameterId(MorphFX::ParameterId id, char side);

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return m_state; }
    MorphFX::CoreEngine& getEngine() noexcept { return m_engine; }
    MorphFX::MorphController& getMorphController() noexcept { return m_morph; }

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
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

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return "MorphFX"; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

private:
    /// Publish the automated morph targets into the engine. Control thread work per
    /// block: atomic stores, no allocation.
    void publishAutomatedParameters();

    /// Pick up host automation of the A/B program parameters. Values that have not
    /// changed are left alone, so the common case is a compare per parameter.
    void syncProgramsFromParameters();

    /// Write the two configurations into the state, by parameter id.
    static void writePrograms(juce::ValueTree& parent, const MorphFX::MorphConfiguration& a,
                             const MorphFX::MorphConfiguration& b);

    /// Read them back, and push them into the parameters so both agree.
    void readPrograms(const juce::ValueTree& parent);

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

    /// Interleaved scratch for the core's process() contract. Allocated in
    /// prepareToPlay(); processBlock() never resizes it.
    std::vector<float> m_interleaved;
    int m_numChannels{0};
};
