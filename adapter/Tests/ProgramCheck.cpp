// Constructs the adapter's processor directly and checks its user program list: what saving
// a patch does to the list, what the host-facing calls report, and whether the programs come
// back from a state saved in one instance and restored in another.
//
// A hosted VST3 cannot exercise the saving half: AudioProcessor's host-facing surface has no
// "save the current patch" call, and the list belongs to the processor. That is why this
// links the processor instead of loading the built plugin - MorphFXHostCheck loads the VST3
// the way a DAW does, and would have nothing to call here.

#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <cstdio>
#include <memory>

namespace {

constexpr const char* kUserName = "Check User";
constexpr const char* kRenamed = "Renamed";
constexpr float kSavedDelayMs = 210.0f;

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

void setParameterValue(PluginProcessor& processor, MorphFX::ParameterId id, char side,
                       float value)
{
    processor.getValueTreeState()
        .getParameter(PluginProcessor::programParameterId(id, side))
        ->setValueNotifyingHost(MorphFX::normaliseParameter(id, value));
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
    const int factoryPrograms = processor.getNumFactoryPrograms();

    check(factoryPrograms == 18, "the factory list holds eighteen programs");
    check(processor.getNumPrograms() == factoryPrograms,
          "a new instance lists only factory programs");
    check(processor.getCurrentProgram() == 0, "a new instance has Init selected");

    // A patch of this check's own: program 1 with one delay changed, so a recall can be told
    // from the program it was saved out of.
    processor.setCurrentProgram(1);
    setParameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', kSavedDelayMs);
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                    kSavedDelayMs),
          "the patch to save holds the value written to it");

    const int userIndex = processor.saveUserProgram(kUserName);
    check(userIndex == factoryPrograms, "a saved program is listed after the factory rows");
    check(processor.getNumPrograms() == factoryPrograms + 1, "the list grows by one");
    check(processor.getProgramName(userIndex) == kUserName, "the row carries the name given");
    check(processor.getCurrentProgram() == userIndex, "saving selects the new row");
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                    kSavedDelayMs),
          "saving does not change the patch");

    // Selecting a factory row and back has to write the values, not inherit what is already
    // in the parameters.
    processor.setCurrentProgram(0);
    check(!sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                     kSavedDelayMs),
          "Init holds its own delay");
    processor.setCurrentProgram(userIndex);
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                    kSavedDelayMs),
          "selecting the user program writes its values back");

    // Only a user row can be renamed: the factory rows are this build's.
    processor.changeProgramName(userIndex, kRenamed);
    check(processor.getProgramName(userIndex) == kRenamed, "a user program can be renamed");
    processor.changeProgramName(0, kRenamed);
    check(processor.getProgramName(0) == "Init", "a factory row cannot be renamed");

    juce::MemoryBlock state;
    processor.getStateInformation(state);

    PluginProcessor restored;
    restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    check(restored.getNumPrograms() == factoryPrograms + 1,
          "a restored state lists the saved program");
    check(restored.getProgramName(userIndex) == kRenamed, "the restored row keeps its name");
    check(restored.getCurrentProgram() == userIndex, "the restored index names the user row");
    restored.setCurrentProgram(0);
    restored.setCurrentProgram(userIndex);
    check(sameValue(parameterValue(restored, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                    kSavedDelayMs),
          "the restored program writes the values it stored");

    // The cap refuses the next save rather than overwriting the first row.
    int extraSaves = 0;
    while (processor.saveUserProgram("Filler " + juce::String(extraSaves)) >= 0)
    {
        ++extraSaves;
    }
    check(extraSaves == static_cast<int>(PluginProcessor::kMaxUserPrograms) - 1,
          "saving stops at the register count");
    check(processor.saveUserProgram("Overflow") == -1, "one more save is refused");
    check(processor.getNumPrograms() ==
              factoryPrograms + static_cast<int>(PluginProcessor::kMaxUserPrograms),
          "the list stops growing at the cap");
    check(processor.getProgramName(factoryPrograms) == kRenamed,
          "filling the list leaves the first saved row alone");

    std::printf("user program state: %d listed from %d bytes, \"%s\" at %.4f ms\n",
                restored.getNumPrograms(), static_cast<int>(state.getSize()),
                restored.getProgramName(restored.getCurrentProgram()).toRawUTF8(),
                static_cast<double>(
                    parameterValue(restored, MorphFX::ParameterId::DelayTimeAMs, 'a')));
    std::printf("user programs: %d factory rows, %d saved, %d listed at the cap\n",
                factoryPrograms, static_cast<int>(PluginProcessor::kMaxUserPrograms),
                processor.getNumPrograms());
    std::printf("RESULT %s\n", failures == 0 ? "userprog=ok" : "userprog=FAILED");
    return failures == 0 ? 0 : 1;
}
