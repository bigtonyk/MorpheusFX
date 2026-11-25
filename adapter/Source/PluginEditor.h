#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

#include "PluginProcessor.h"

/// @brief Minimal editor: the three morph controls and a timed move to either end.
///
/// Deliberately tiny for the prototype phase - no visualisation, no separate
/// look, nothing that would have to be redone once the real UI lands.
class PluginEditor final : public juce::AudioProcessorEditor
{
public:
    explicit PluginEditor(PluginProcessor& processor);
    ~PluginEditor() override = default;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void configureSlider(juce::Slider& slider, const juce::String& suffix);

    PluginProcessor& m_processor;

    juce::Slider m_position;
    juce::Slider m_curve;
    juce::Slider m_duration;
    juce::TextButton m_morphToA{"A"};
    juce::TextButton m_morphToB{"B"};

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    std::unique_ptr<SliderAttachment> m_positionAttachment;
    std::unique_ptr<SliderAttachment> m_curveAttachment;
    std::unique_ptr<SliderAttachment> m_durationAttachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
