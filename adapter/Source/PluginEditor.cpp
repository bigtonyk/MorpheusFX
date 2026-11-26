#include "PluginEditor.h"

namespace {

constexpr int kLabelHeight = 14;
constexpr int kTextBoxHeight = 14;
constexpr int kRowGap = 6;
constexpr int kSliderHeight = 62;
constexpr int kCellHeight = kLabelHeight + kSliderHeight + kTextBoxHeight + kRowGap;
constexpr int kPanelHeading = 18;
constexpr int kColumns = 3;

} // namespace

PluginEditor::PluginEditor(PluginProcessor& processor)
    : juce::AudioProcessorEditor(&processor), m_processor(processor)
{
    auto& state = m_processor.getValueTreeState();

    prepareControl(m_position,
                   PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition), state,
                   PluginProcessor::parameterLabel(MorphFX::ParameterId::MorphPosition));
    prepareControl(m_curve,
                   PluginProcessor::parameterId(MorphFX::ParameterId::MorphCurve), state,
                   PluginProcessor::parameterLabel(MorphFX::ParameterId::MorphCurve));
    prepareControl(m_duration,
                   PluginProcessor::parameterId(MorphFX::ParameterId::MorphDurationMs), state,
                   PluginProcessor::parameterLabel(MorphFX::ParameterId::MorphDurationMs));

    for (std::size_t side = 0; side < 2; ++side)
    {
        const char letter = (side == 0) ? 'a' : 'b';
        for (std::size_t i = 0; i < kProgramCount; ++i)
        {
            const MorphFX::ParameterId id = PluginProcessor::kProgramParameters[i];
            prepareControl(m_programs[side * kProgramCount + i],
                           PluginProcessor::programParameterId(id, letter), state,
                           PluginProcessor::parameterLabel(id));
        }
    }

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

    setSize(540, 470);
}

void PluginEditor::prepareControl(Control& control, const juce::String& parameterId,
                                  juce::AudioProcessorValueTreeState& state,
                                  const juce::String& text)
{
    control.label.setText(text, juce::dontSendNotification);
    control.label.setJustificationType(juce::Justification::centred);
    control.label.setFont(juce::FontOptions(11.0f));
    control.label.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    addAndMakeVisible(control.label);

    control.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    control.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 62, kTextBoxHeight);
    addAndMakeVisible(control.slider);

    control.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        state, parameterId, control.slider);
}

void PluginEditor::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff1a1a20));

    g.setColour(juce::Colours::white);
    g.setFont(juce::FontOptions(15.0f));
    g.drawText("MorphFX - prototype", getLocalBounds().removeFromTop(30),
               juce::Justification::centred);

    g.setColour(juce::Colour(0xff23232e));
    g.fillRoundedRectangle(m_panelA.expanded(2).toFloat(), 4.0f);
    g.fillRoundedRectangle(m_panelB.expanded(2).toFloat(), 4.0f);

    g.setColour(juce::Colours::lightgrey);
    g.setFont(juce::FontOptions(12.0f));
    g.drawText("A - morph end", m_panelA.getX(), m_panelA.getY(), m_panelA.getWidth(),
               kPanelHeading, juce::Justification::centred);
    g.drawText("B - morph end", m_panelB.getX(), m_panelB.getY(), m_panelB.getWidth(),
               kPanelHeading, juce::Justification::centred);
}

void PluginEditor::resized()
{
    auto area = getLocalBounds().reduced(8);
    area.removeFromTop(24); // title, drawn in paint

    auto morphRow = area.removeFromTop(kCellHeight);
    auto buttons = morphRow.removeFromRight(52).reduced(0, kCellHeight / 2 - 30);
    m_morphToA.setBounds(buttons.removeFromTop(26));
    buttons.removeFromTop(8);
    m_morphToB.setBounds(buttons.removeFromTop(26));

    const int morphWidth = morphRow.getWidth() / 3;
    Control* const morphControls[] = {&m_position, &m_curve, &m_duration};
    for (Control* const control : morphControls)
    {
        auto cell = morphRow.removeFromLeft(morphWidth);
        control->label.setBounds(cell.removeFromTop(kLabelHeight));
        control->slider.setBounds(cell);
    }

    area.removeFromTop(kRowGap);
    const int panelWidth = (area.getWidth() - kRowGap) / 2;
    m_panelA = area.removeFromLeft(panelWidth);
    area.removeFromLeft(kRowGap);
    m_panelB = area;

    const auto layOutPrograms = [this](std::size_t side, juce::Rectangle<int> panel) {
        panel.removeFromTop(kPanelHeading);
        const int cellWidth = panel.getWidth() / kColumns;
        for (std::size_t i = 0; i < kProgramCount; ++i)
        {
            const int column = static_cast<int>(i % kColumns);
            const int row = static_cast<int>(i / kColumns);
            auto cell = juce::Rectangle<int>(panel.getX() + column * cellWidth,
                                             panel.getY() + row * kCellHeight, cellWidth,
                                             kCellHeight);
            Control& control = m_programs[side * kProgramCount + i];
            control.label.setBounds(cell.removeFromTop(kLabelHeight));
            control.slider.setBounds(cell);
        }
    };

    layOutPrograms(0, m_panelA);
    layOutPrograms(1, m_panelB);
}
