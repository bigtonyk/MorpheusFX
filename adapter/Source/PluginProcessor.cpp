#include "PluginProcessor.h"

#include "PluginEditor.h"

#include <array>
#include <cstddef>

namespace {

/// Default for one side's copy of a program parameter. A starts at the parameter
/// metadata defaults; B starts somewhere audibly different so a morph is worth
/// listening to in the prototype.
float defaultForSide(MorphFX::ParameterId id, char side)
{
    if (side == 'a')
    {
        return MorphFX::getParameterInfo(id)->defaultValue;
    }

    switch (id)
    {
    case MorphFX::ParameterId::DelayTimeAMs: return 375.0f;
    case MorphFX::ParameterId::DelayTimeBMs: return 500.0f;
    case MorphFX::ParameterId::FeedbackA: return 0.55f;
    case MorphFX::ParameterId::FeedbackB: return 0.40f;
    case MorphFX::ParameterId::CrossFeedback: return 0.20f;
    case MorphFX::ParameterId::LfoFrequencyHz: return 0.30f;
    case MorphFX::ParameterId::LfoDepthMs: return 4.0f;
    case MorphFX::ParameterId::FilterCutoffHz: return 3500.0f;
    case MorphFX::ParameterId::FilterResonance: return 0.35f;
    default: break;
    }
    return MorphFX::getParameterInfo(id)->defaultValue;
}

} // namespace

PluginProcessor::PluginProcessor()
    : juce::AudioProcessor(BusesProperties()
                               .withInput("Input", juce::AudioChannelSet::stereo(), true)
                               .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      m_state(*this, nullptr, "PARAMETERS", createParameterLayout())
{
    m_positionValue = m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::MorphPosition));
    m_curveValue = m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::MorphCurve));
    m_durationValue = m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::MorphDurationMs));

    for (std::size_t i = 0; i < kProgramParameterCount; ++i)
    {
        m_programA[i] = m_state.getRawParameterValue(programParameterId(kProgramParameters[i], 'a'));
        m_programB[i] = m_state.getRawParameterValue(programParameterId(kProgramParameters[i], 'b'));
        jassert(m_programA[i] != nullptr && m_programB[i] != nullptr);
    }

    // The parameters are the source of truth for both ends: fold their values into
    // the controller's configurations once, so the plugin starts from the state it
    // reports.
    syncProgramsFromParameters();
}

juce::String PluginProcessor::parameterId(MorphFX::ParameterId id)
{
    return juce::String(static_cast<int>(id));
}

juce::String PluginProcessor::programParameterId(MorphFX::ParameterId id, char side)
{
    return juce::String::charToString(static_cast<juce::juce_wchar>(side)) +
           juce::String(static_cast<int>(id));
}

juce::String PluginProcessor::parameterName(MorphFX::ParameterId id)
{
    // ParameterInfo::name is the stable machine name, so the names a host and the
    // editor show live here, in the layer that talks to them.
    switch (id)
    {
    case MorphFX::ParameterId::DelayTimeAMs: return "Delay A";
    case MorphFX::ParameterId::DelayTimeBMs: return "Delay B";
    case MorphFX::ParameterId::FeedbackA: return "Feedback A";
    case MorphFX::ParameterId::FeedbackB: return "Feedback B";
    case MorphFX::ParameterId::CrossFeedback: return "Cross Feedback";
    case MorphFX::ParameterId::LfoFrequencyHz: return "LFO Rate";
    case MorphFX::ParameterId::LfoDepthMs: return "LFO Depth";
    case MorphFX::ParameterId::FilterCutoffHz: return "Filter Cutoff";
    case MorphFX::ParameterId::FilterResonance: return "Filter Resonance";
    case MorphFX::ParameterId::MorphPosition: return "Morph Position";
    case MorphFX::ParameterId::MorphCurve: return "Morph Curve";
    case MorphFX::ParameterId::MorphDurationMs: return "Morph Duration";
    case MorphFX::ParameterId::Count: break;
    }
    return {};
}

juce::String PluginProcessor::parameterLabel(MorphFX::ParameterId id)
{
    juce::String label = parameterName(id);
    if (const MorphFX::ParameterInfo* const info = MorphFX::getParameterInfo(id))
    {
        if (juce::String(info->unit).isNotEmpty())
        {
            label << " (" << info->unit << ")";
        }
    }
    return label;
}

juce::String PluginProcessor::parameterText(float value)
{
    // The default formatting for an AudioParameterFloat is the raw float, which a
    // host showed as "632.4555054" - more digits than a text box or a value column
    // can hold. Two decimals is what the range widths warrant, and the unit is on
    // the parameter's label, so the number alone is the text.
    return juce::String(value, 2);
}

juce::AudioProcessorValueTreeState::ParameterLayout PluginProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    const auto add = [&layout](const juce::String& id, const juce::String& name,
                               MorphFX::ParameterId parameter, float defaultValue) {
        const MorphFX::ParameterInfo* const info = MorphFX::getParameterInfo(parameter);
        jassert(info != nullptr);
        jassert(defaultValue >= info->minValue && defaultValue <= info->maxValue);

        // The host's 0..1 travel comes from the core's own mapping, not from a range
        // built here: the curve a host draws an automation lane on has to be the one
        // normaliseParameter() reports, or the two disagree about what 0.5 means.
        const juce::NormalisableRange<float> range(
            info->minValue, info->maxValue,
            [parameter](float, float, float unit) {
                return MorphFX::denormaliseParameter(parameter, unit);
            },
            [parameter](float, float, float value) {
                return MorphFX::normaliseParameter(parameter, value);
            });
        layout.add(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{id, 1}, name, range, defaultValue,
            juce::AudioParameterFloatAttributes()
                .withLabel(info->unit)
                // Now that the text is rounded, a string typed back in has to be
                // honoured too, or a host's value entry would set something the
                // text cannot display.
                .withStringFromValueFunction(
                    [](float value, int) { return PluginProcessor::parameterText(value); })
                .withValueFromStringFunction(
                    [](const juce::String& text) { return text.getFloatValue(); })));
    };

    for (const MorphFX::ParameterId id : {MorphFX::ParameterId::MorphPosition,
                                          MorphFX::ParameterId::MorphCurve,
                                          MorphFX::ParameterId::MorphDurationMs})
    {
        add(parameterId(id), parameterName(id), id, MorphFX::getParameterInfo(id)->defaultValue);
    }

    for (const MorphFX::ParameterId id : kProgramParameters)
    {
        for (const char side : {'a', 'b'})
        {
            const juce::String prefix(side == 'a' ? "A: " : "B: ");
            add(programParameterId(id, side), prefix + parameterName(id), id,
                defaultForSide(id, side));
        }
    }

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

void PluginProcessor::syncProgramsFromParameters()
{
    for (std::size_t i = 0; i < kProgramParameterCount; ++i)
    {
        const MorphFX::ParameterId id = kProgramParameters[i];
        const float a = m_programA[i]->load(std::memory_order_relaxed);
        if (a != m_configA.get(id))
        {
            m_configA.set(id, a);
        }
        const float b = m_programB[i]->load(std::memory_order_relaxed);
        if (b != m_configB.get(id))
        {
            m_configB.set(id, b);
        }
    }
    // Copies of two twelve-float configurations: no allocation, once per block.
    m_morph.setConfigA(m_configA);
    m_morph.setConfigB(m_configB);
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

    // Host automation of a program parameter lands in the configuration it belongs
    // to; advance() then publishes the pair for the current morph position, so an
    // edited program is audible without the position moving.
    syncProgramsFromParameters();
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
    // The parameters are the state. copyState() flushes the live values into the tree
    // first, and the two configurations are folded back out of them on load, so there
    // is no second copy to keep in step.
    if (auto xml = m_state.copyState().createXml())
    {
        copyXmlToBinary(*xml, destData);
    }
}

void PluginProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary(data, sizeInBytes);
    if (xml == nullptr)
    {
        return;
    }

    const juce::ValueTree state = juce::ValueTree::fromXml(*xml);
    if (!state.isValid())
    {
        return;
    }

    // The restored parameters are the only record, so the configurations are derived
    // from them rather than read from anywhere else.
    m_state.replaceState(state);
    syncProgramsFromParameters();

    if (m_engine.isPrepared())
    {
        m_morph.apply(m_engine);
    }
}

// Entry point every JUCE plugin wrapper (VST3 and Standalone) links against.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new PluginProcessor();
}
