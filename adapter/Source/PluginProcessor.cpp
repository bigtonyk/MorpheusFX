#include "PluginProcessor.h"

#include "PluginEditor.h"

#include <array>
#include <cstddef>

PluginProcessor::PluginProcessor()
    : juce::AudioProcessor(BusesProperties()
                               .withInput("Input", juce::AudioChannelSet::stereo(), true)
                               .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      m_state(*this, nullptr, "PARAMETERS", createParameterLayout())
{
    m_positionValue = m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::MorphPosition));
    m_curveValue = m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::MorphCurve));
    m_durationValue = m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::MorphDurationMs));

    // Two configurations that differ audibly, so a morph is worth listening to in
    // the prototype. A is the engine defaults; B is a longer, darker, larger space.
    MorphFX::MorphConfiguration a;
    MorphFX::MorphConfiguration b;
    b.set(MorphFX::ParameterId::DelayTimeAMs, 375.0f);
    b.set(MorphFX::ParameterId::DelayTimeBMs, 500.0f);
    b.set(MorphFX::ParameterId::FeedbackA, 0.55f);
    b.set(MorphFX::ParameterId::FeedbackB, 0.40f);
    b.set(MorphFX::ParameterId::CrossFeedback, 0.20f);
    b.set(MorphFX::ParameterId::LfoFrequencyHz, 0.30f);
    b.set(MorphFX::ParameterId::LfoDepthMs, 4.0f);
    b.set(MorphFX::ParameterId::FilterCutoffHz, 3500.0f);
    b.set(MorphFX::ParameterId::FilterResonance, 0.35f);

    m_morph.setConfigA(a);
    m_morph.setConfigB(b);
}

juce::String PluginProcessor::parameterId(MorphFX::ParameterId id)
{
    return juce::String(static_cast<int>(id));
}

juce::AudioProcessorValueTreeState::ParameterLayout PluginProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    const auto add = [&layout](MorphFX::ParameterId id, const char* name, const char* unit) {
        const MorphFX::ParameterInfo* const info = MorphFX::getParameterInfo(id);
        jassert(info != nullptr);
        layout.add(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{parameterId(id), 1}, name,
            juce::NormalisableRange<float>(info->minValue, info->maxValue),
            info->defaultValue, juce::AudioParameterFloatAttributes().withLabel(unit)));
    };

    add(MorphFX::ParameterId::MorphPosition, "Morph Position", "");
    add(MorphFX::ParameterId::MorphCurve, "Morph Curve", "");
    add(MorphFX::ParameterId::MorphDurationMs, "Morph Duration", "ms");
    return layout;
}

void PluginProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    m_numChannels = juce::jmax(1, getTotalNumOutputChannels());
    m_interleaved.assign(static_cast<std::size_t>(juce::jmax(1, samplesPerBlock)) *
                             static_cast<std::size_t>(m_numChannels),
                         0.0f);
    // create() allocates; it is the only place in the adapter that does, and it
    // runs on the host's prepare, never in processBlock().
    m_engine.create(static_cast<int>(sampleRate), samplesPerBlock, m_numChannels);
    m_morph.apply(m_engine);
}

void PluginProcessor::releaseResources()
{
    m_engine.release();
    m_interleaved.clear();
    m_numChannels = 0;
}

bool PluginProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
    {
        return false;
    }
    return layouts.getMainInputChannelSet() == out;
}

void PluginProcessor::publishAutomatedParameters()
{
    m_engine.setParameter(MorphFX::ParameterId::MorphPosition, m_positionValue->load());
    m_engine.setParameter(MorphFX::ParameterId::MorphCurve, m_curveValue->load());
    m_engine.setParameter(MorphFX::ParameterId::MorphDurationMs, m_durationValue->load());
}

void PluginProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    const juce::ScopedNoDenormals noDenormals;

    const int channels = buffer.getNumChannels();
    const int frames = buffer.getNumSamples();
    if (channels < 1 || frames < 1 || !m_engine.isPrepared())
    {
        return;
    }
    // Never allocate on the audio thread: a block larger than the prepared one
    // leaves the output as it is rather than resizing scratch under the host.
    if (static_cast<std::size_t>(channels * frames) > m_interleaved.size())
    {
        jassertfalse;
        return;
    }

    publishAutomatedParameters();
    // The controller adopts a host-written MorphPosition as a manual position and
    // otherwise advances any timed morph, then publishes the program parameters.
    m_morph.advance(m_engine, frames);

    for (int channel = 0; channel < channels; ++channel)
    {
        const float* const source = buffer.getReadPointer(channel);
        for (int frame = 0; frame < frames; ++frame)
        {
            m_interleaved[static_cast<std::size_t>(frame) * channels + channel] = source[frame];
        }
    }

    m_engine.process(m_interleaved.data(), m_interleaved.data(), frames);

    for (int channel = 0; channel < channels; ++channel)
    {
        float* const destination = buffer.getWritePointer(channel);
        for (int frame = 0; frame < frames; ++frame)
        {
            destination[frame] = m_interleaved[static_cast<std::size_t>(frame) * channels + channel];
        }
    }
}

juce::AudioProcessorEditor* PluginProcessor::createEditor()
{
    return new PluginEditor(*this);
}

void PluginProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    if (auto state = m_state.copyState().createXml())
    {
        copyXmlToBinary(*state, destData);
    }
}

void PluginProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    if (auto state = getXmlFromBinary(data, sizeInBytes))
    {
        m_state.replaceState(juce::ValueTree::fromXml(*state));
    }
}

// Entry point every JUCE plugin wrapper (VST3 and Standalone) links against.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new PluginProcessor();
}
