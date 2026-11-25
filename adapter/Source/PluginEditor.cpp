#include "PluginEditor.h"

PluginEditor::PluginEditor(PluginProcessor& processor)
    : juce::AudioProcessorEditor(&processor), m_processor(processor)
{
    configureSlider(m_position, "");
    configureSlider(m_curve, "");
    configureSlider(m_duration, " ms");

    auto& state = m_processor.getValueTreeState();
    m_positionAttachment = std::make_unique<SliderAttachment>(
        state, PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition), m_position);
    m_curveAttachment = std::make_unique<SliderAttachment>(
        state, PluginProcessor::parameterId(MorphFX::ParameterId::MorphCurve), m_curve);
    m_durationAttachment = std::make_unique<SliderAttachment>(
        state, PluginProcessor::parameterId(MorphFX::ParameterId::MorphDurationMs), m_duration);

    // Timed moves go through the controller, which reads the duration and curve
    // parameters from the engine: one copy of the state, automated by the host.
    m_morphToA.onClick = [this] {
        m_processor.getMorphController().morphToA(m_processor.getEngine());
    };
    m_morphToB.onClick = [this] {
        m_processor.getMorphController().morphToB(m_processor.getEngine());
    };
    addAndMakeVisible(m_morphToA);
    addAndMakeVisible(m_morphToB);

    setSize(360, 200);
}

void PluginEditor::configureSlider(juce::Slider& slider, const juce::String& suffix)
{
    slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 64, 18);
    slider.setTextValueSuffix(suffix);
    addAndMakeVisible(slider);
}

void PluginEditor::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff1a1a20));

    g.setColour(juce::Colours::white);
    g.setFont(juce::FontOptions(16.0f));
    g.drawText("MorphFX - prototype", getLocalBounds().removeFromTop(28), juce::Justification::centred);

    g.setFont(juce::FontOptions(12.0f));
    const int labelRow = getHeight() - 44;
    const int third = getWidth() / 3;
    const char* names[] = {"position", "curve", "duration"};
    for (int i = 0; i < 3; ++i)
    {
        g.drawText(names[i], i * third, labelRow, third, 16, juce::Justification::centred);
    }
}

void PluginEditor::resized()
{
    auto area = getLocalBounds();
    area.removeFromTop(28);

    auto buttons = area.removeFromBottom(28).reduced(60, 0);
    m_morphToA.setBounds(buttons.removeFromLeft(buttons.getWidth() / 2).reduced(2));
    m_morphToB.setBounds(buttons.reduced(2));

    const int third = area.getWidth() / 3;
    auto row = area;
    m_position.setBounds(row.removeFromLeft(third).reduced(6));
    m_curve.setBounds(row.removeFromLeft(third).reduced(6));
    m_duration.setBounds(row.reduced(6));
}
