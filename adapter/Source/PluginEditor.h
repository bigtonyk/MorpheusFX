#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

#include "PluginProcessor.h"

/// @brief Minimal editor: a program selector, the three morph controls with timed moves,
///        plus a rotary for every program parameter of both morph ends.
///
/// The point is reachability, not presentation: everything that is automatable is
/// also visible and editable here, so a patch can be dialled in without dropping to
/// the host's generic parameter list. The program list is the host's, shown here so the
/// standalone can choose a program too.
///
/// Fixed size on purpose. The rotaries have pixel dimensions, and a stretched window
/// would only add empty space between them; a responsive layout is a different job.
class PluginEditor final : public juce::AudioProcessorEditor,
                          private juce::Timer
{
public:
    explicit PluginEditor(PluginProcessor& processor);
    ~PluginEditor() override = default;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    /// Keeps the program box in step with a program change made anywhere else, such as
    /// the host's program parameter.
    void timerCallback() override;
    /// One labelled rotary bound to a parameter.
    struct Control
    {
        juce::Label label;
        juce::Slider slider;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    void prepareControl(Control& control, const juce::String& parameterId,
                        const juce::String& text);

    /// Label on top, rotary filling the rest of the cell.
    static void placeControl(Control& control, juce::Rectangle<int> cell);

    PluginProcessor& m_processor;

    juce::Label m_programLabel;
    juce::ComboBox m_programChoice;

    Control m_position;
    Control m_curve;
    Control m_duration;

    juce::TextButton m_morphToA{"A"};
    juce::TextButton m_morphToB{"B"};

    static constexpr std::size_t kProgramCount = PluginProcessor::kProgramParameterCount;
    /// A's controls first, then B's, in kProgramParameters order.
    std::array<Control, 2 * kProgramCount> m_programs{};

    juce::Rectangle<int> m_panelA;
    juce::Rectangle<int> m_panelB;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
