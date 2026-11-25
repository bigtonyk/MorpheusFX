#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <vector>

#include "CoreEngine.h"
#include "MorphController.h"

/// @brief Thin JUCE adapter around MorphFX::CoreEngine.
///
/// The adapter owns no DSP. It translates the host's block, channel layout and
/// parameter values into the core's contract, and the core does the processing.
///
/// Only the morph controls are exposed for automation: position, curve and
/// duration. The program parameters (delay times, feedback, LFO, filter) are
/// derived by MorphController from its A/B configurations, so they are not host
/// editable until the A/B configurations themselves are part of the state - which
/// is the next piece of work, not this one.
class PluginProcessor final : public juce::AudioProcessor
{
public:
    PluginProcessor();
    ~PluginProcessor() override = default;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    /// @brief Stable string id for an automation parameter: the numeric
    ///        ParameterId. State is persisted by id, never by name.
    static juce::String parameterId(MorphFX::ParameterId id);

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
    /// Publish the automated parameter targets into the engine. Control thread
    /// work per block: atomic stores, no allocation.
    void publishAutomatedParameters();

    MorphFX::CoreEngine m_engine;
    MorphFX::MorphController m_morph;
    juce::AudioProcessorValueTreeState m_state;

    std::atomic<float>* m_positionValue{nullptr};
    std::atomic<float>* m_curveValue{nullptr};
    std::atomic<float>* m_durationValue{nullptr};

    /// Interleaved scratch for the core's process() contract. Allocated in
    /// prepareToPlay(); processBlock() never resizes it.
    std::vector<float> m_interleaved;
    int m_numChannels{0};
};
