// Constructs the adapter's processor and editor directly and checks the host program list
// through them: that a program is written into the parameters absolutely, and that a pick in
// the editor's program box reaches the same call and moves the control the parameter drives.
//
// The editor half needs this binary for the same reason the box exists: a hosted VST3 can be
// loaded (MorphFXHostCheck does that) but there is no editor to pick in. The list itself is
// also covered there, through the wrapper a host actually talks to.

#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <cstdio>

namespace {

constexpr float kInitDelayMs = 0.0f;
constexpr float kInitBEndDelayMs = 375.0f;
constexpr float kSlapbackDelayMs = 120.0f;
constexpr float kSlapbackBEndDelayMs = 180.0f;

bool sameValue(float a, float b)
{
    return std::abs(a - b) < 1.0e-4f;
}

float parameterValue(PluginProcessor& processor, MorphFX::ParameterId id, char side)
{
    return processor.getValueTreeState()
        .getRawParameterValue(PluginProcessor::programParameterId(id, side))
        ->load();
}

} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;

    int failures = 0;
    const auto check = [&failures](bool condition, const char* what) {
        std::printf("[%s] %s\n", condition ? "PASS" : "FAIL", what);
        if (!condition)
        {
            ++failures;
        }
    };

    PluginProcessor processor;
    const int programCount = processor.getNumFactoryPrograms();

    check(programCount == 18, "the list holds eighteen programs");
    check(processor.getNumPrograms() == programCount, "an instance lists every program");
    check(processor.getCurrentProgram() == 0, "a new instance has Init selected");
    check(processor.getProgramName(0) == "Init", "the first row is named Init");
    check(processor.getProgramName(1) == "Slapback", "the second row is named Slapback");
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                    kInitDelayMs),
          "Init holds its own A delay");
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'b'),
                    kInitBEndDelayMs),
          "Init holds its own B-end delay");

    // Slapback writes both ends of the pair: 120 ms on A, 180 ms on B. Selecting Init again
    // has to write 0 ms, not leave the 120 there - that is what shows a selection is
    // absolute rather than additive.
    processor.setCurrentProgram(1);
    check(processor.getCurrentProgram() == 1, "selecting a program records it");
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                    kSlapbackDelayMs),
          "Slapback writes its A-end delay");
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'b'),
                    kSlapbackBEndDelayMs),
          "Slapback writes its B-end delay");

    processor.setCurrentProgram(0);
    check(processor.getCurrentProgram() == 0, "selecting Init records it");
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                    kInitDelayMs),
          "selecting Init writes 0 ms over Slapback's 120");

    // The rows are this build's, so a host's rename is ignored rather than stored.
    processor.changeProgramName(1, "Renamed");
    check(processor.getProgramName(1) == "Slapback", "a program row cannot be renamed");

    // The same selection through the editor. A pick in the popup ends in
    // setSelectedItemIndex (index, sendNotification), so driving the box that way walks the
    // editor's own handler and the processor call behind it; the value is read off the
    // rotary the parameter drives, and the loop is pumped because a parameter reaches a
    // control through an AsyncUpdater.
    {
        juce::MessageManager& messages = *juce::MessageManager::getInstance();
        PluginEditor editor(processor);

        auto* const box = dynamic_cast<juce::ComboBox*>(editor.findChildWithID("programChoice"));
        auto* const delay = dynamic_cast<juce::Slider*>(editor.findChildWithID(
            PluginProcessor::programParameterId(MorphFX::ParameterId::DelayTimeAMs, 'a')));
        check(box != nullptr, "the editor has a program box");
        check(delay != nullptr, "the editor has the A delay control");

        if (box != nullptr && delay != nullptr)
        {
            check(box->getNumItems() == programCount, "the box lists every program");
            check(box->getText() == "Init", "the box names the program that is loaded");
            check(sameValue(static_cast<float>(delay->getValue()), kInitDelayMs),
                  "the delay control shows Init's value");

            // The change is asynchronous. Wait for the handler rather than for a fixed time:
            // a fixed 20 ms was seen to run the check before the handler on a loaded machine,
            // and a longer fixed wait only moves the window.
            box->setSelectedItemIndex(1, juce::sendNotification);
            for (int attempt = 0; attempt < 100 && processor.getCurrentProgram() != 1; ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
            messages.runDispatchLoopUntil(100);
            check(processor.getCurrentProgram() == 1, "picking Slapback selects it");
            check(box->getText() == "Slapback", "the box shows Slapback after the pick");
            check(sameValue(static_cast<float>(delay->getValue()), kSlapbackDelayMs),
                  "the delay control follows the pick");

            box->setSelectedItemIndex(0, juce::sendNotification);
            for (int attempt = 0; attempt < 100 && processor.getCurrentProgram() != 0; ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
            messages.runDispatchLoopUntil(100);
            check(processor.getCurrentProgram() == 0, "picking Init selects it again");
            check(box->getText() == "Init", "the box names Init again");
            check(sameValue(static_cast<float>(delay->getValue()), kInitDelayMs),
                  "the delay control shows Init's value again");
        }
    }

    // The program index is part of the state, because ten of the eighteen rows store the
    // same parameter values as Init and no comparison can name them.
    juce::MemoryBlock state;
    processor.getStateInformation(state);
    PluginProcessor restored;
    restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    check(restored.getNumPrograms() == programCount, "a restored state lists the same rows");
    check(restored.getCurrentProgram() == 0, "the restored index names Init");
    check(sameValue(parameterValue(restored, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                    kInitDelayMs),
          "the restored state carries the values");

    std::printf("program box: %d rows, \"Init\" -> \"Slapback\" -> \"Init\", A delay %.2f / "
                "%.2f / %.2f ms\n",
                programCount, static_cast<double>(kInitDelayMs),
                static_cast<double>(kSlapbackDelayMs), static_cast<double>(kInitDelayMs));
    std::printf("RESULT %s\n", failures == 0 ? "progbox=ok" : "progbox=FAILED");
    return failures == 0 ? 0 : 1;
}
