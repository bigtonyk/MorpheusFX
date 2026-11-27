// Constructs the adapter's processor directly and checks the user bank: 32 single-effect
// slots, the free A/B pairing, storing one end's effect into a slot, and the versioned state
// element the bank travels in.
//
// The bank belongs to the processor and has no host-facing call - a VST3 host can only carry
// the state it is written into - so this links the processor, like ProgramCheck does. Task 4
// provides the original preset values; until then every slot holds the neutral effect, and
// what is checked is the mechanism, not the contents. The last block drives the editor's
// chooser and store, because that is the only way a standalone user reaches the bank.

#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <cstdio>

namespace {

constexpr float kSlapbackDelayMs = 120.0f;
constexpr float kSlapbackDelayBMs = 160.0f;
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

void readSide(PluginProcessor& processor, char side, PluginProcessor::Register& values)
{
    for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
    {
        values[i] = parameterValue(processor, PluginProcessor::kProgramParameters[i], side);
    }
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
    check(processor.getNumRegisters() == 32, "the bank holds thirty-two slots");
    check(processor.getRegisterForSide('a') == -1 &&
              processor.getRegisterForSide('b') == -1,
          "a new instance is paired to no register");

    // Neutral: Init's A end, which is what the parameters are built with. Read it off the
    // parameters rather than repeating the defaults here.
    PluginProcessor::Register neutral{};
    processor.setCurrentProgram(0);
    readSide(processor, 'a', neutral);

    bool allNeutral = true;
    for (int slot = 0; slot < processor.getNumRegisters(); ++slot)
    {
        const auto& values = processor.getRegisterValues(slot);
        for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
        {
            if (!sameValue(values[i], neutral[i]))
            {
                allNeutral = false;
            }
        }
    }
    check(allNeutral, "every slot starts at the neutral effect");

    // A bank nobody has stored into carries the pairing and no slot values: the loader starts
    // every slot neutral, so writing them would only repeat the default effect.
    juce::MemoryBlock neutralState;
    processor.getStateInformation(neutralState);
    check(processor.storeRegister('a', 3), "the neutral effect can be stored into a slot");
    juce::MemoryBlock neutralStoredState;
    processor.getStateInformation(neutralStoredState);
    check(neutralStoredState.getSize() == neutralState.getSize(),
          "a slot holding the neutral effect is not written");
    check(neutralState.getSize() < 4096, "a bank nobody stored into stays near the size of the parameters");

    // The source's free pairing: each end chooses its own slot, and choosing one for A does
    // not touch B.
    check(processor.selectRegister('a', 5), "a register can be chosen for end A");
    check(processor.getRegisterForSide('a') == 5, "end A records its slot");
    check(processor.getRegisterForSide('b') == -1, "end B is untouched by A's choice");
    check(processor.selectRegister('b', 9), "end B can choose a different register");
    check(processor.getRegisterForSide('a') == 5 && processor.getRegisterForSide('b') == 9,
          "the two ends pair freely");
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                    neutral[0]),
          "A plays the slot's values");

    // Storing takes one end's current effect into a slot. A factory program is not from the
    // bank, so selecting one clears the pairing; storing is a copy and does not select.
    processor.setCurrentProgram(1);
    check(processor.getRegisterForSide('a') == -1 &&
              processor.getRegisterForSide('b') == -1,
          "a factory program clears the pairing");
    check(processor.storeRegister('a', 5), "the current effect stores into a slot");
    check(sameValue(processor.getRegisterValues(5)[0], kSlapbackDelayMs),
          "the slot holds the stored A delay");
    check(sameValue(processor.getRegisterValues(5)[1], kSlapbackDelayBMs),
          "the slot holds both stored delay values");
    check(processor.getRegisterForSide('a') == -1, "storing does not select the slot");

    check(processor.selectRegister('a', 5), "the stored slot can be selected again");
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                    kSlapbackDelayMs),
          "the A end plays the stored effect");
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeBMs, 'a'),
                    kSlapbackDelayBMs),
          "both stored delay values come back");

    // B's values are its own end of the pair; storing them into slot 31 does not copy A's.
    check(processor.storeRegister('b', 31), "end B stores into its own slot");
    check(sameValue(processor.getRegisterValues(31)[0], kSlapbackBEndDelayMs),
          "the B slot holds the B end's delay");

    // Bad input is refused and changes nothing.
    check(!processor.selectRegister('a', 32), "a slot past the bank is refused");
    check(!processor.selectRegister('c', 0), "an unknown side is refused");
    check(!processor.storeRegister('b', -1), "a negative slot is refused");
    check(processor.getRegisterForSide('a') == 5, "a refused choice leaves the pairing alone");

    // The editor's per-side chooser and store.
    {
        PluginProcessor uiProcessor;
        juce::MessageManager& messages = *juce::MessageManager::getInstance();
        PluginEditor editor(uiProcessor);

        auto* const boxA = dynamic_cast<juce::ComboBox*>(editor.findChildWithID("registerA"));
        auto* const boxB = dynamic_cast<juce::ComboBox*>(editor.findChildWithID("registerB"));
        auto* const storeA = dynamic_cast<juce::Button*>(editor.findChildWithID("storeA"));
        auto* const storeB = dynamic_cast<juce::Button*>(editor.findChildWithID("storeB"));
        check(boxA != nullptr && boxB != nullptr && storeA != nullptr && storeB != nullptr,
              "the editor has a register chooser and a store for each end");

        if (boxA != nullptr && boxB != nullptr && storeA != nullptr && storeB != nullptr)
        {
            check(boxA->getNumItems() == uiProcessor.getNumRegisters(),
                  "A's chooser lists the whole bank");
            check(boxA->getSelectedItemIndex() == -1 && boxB->getSelectedItemIndex() == -1,
                  "neither end names a register before one is chosen");
            check(!storeA->isEnabled() && !storeB->isEnabled(),
                  "there is nothing to store into until a register is named");

            boxA->setSelectedItemIndex(4, juce::sendNotification);
            messages.runDispatchLoopUntil(30);
            check(uiProcessor.getRegisterForSide('a') == 4,
                  "a pick in A's chooser pairs that slot");
            check(boxA->getText() == "Register 5", "A's chooser names the slot it is playing");
            check(uiProcessor.getRegisterForSide('b') == -1, "B is untouched by A's pick");
            check(storeA->isEnabled(), "a named register can be stored into");

            // Edit the end, then store: the chooser keeps naming the slot, and the slot takes
            // what the end holds now rather than what was loaded into it.
            auto* const delay = uiProcessor.getValueTreeState().getParameter(
                PluginProcessor::programParameterId(MorphFX::ParameterId::DelayTimeAMs, 'a'));
            delay->setValueNotifyingHost(delay->convertTo0to1(250.0f));
            storeA->triggerClick();
            messages.runDispatchLoopUntil(30);
            check(sameValue(uiProcessor.getRegisterValues(4)[0], 250.0f),
                  "Store writes the end's edited effect into the chosen slot");
            check(uiProcessor.getRegisterForSide('a') == 4, "storing keeps the end paired");

            uiProcessor.setCurrentProgram(0);
            messages.runDispatchLoopUntil(150);
            check(boxA->getSelectedItemIndex() == -1 && boxB->getSelectedItemIndex() == -1,
                  "a factory program clears both choosers");
            check(!storeA->isEnabled(), "and disables the store again");
        }
    }

    // The bank and the pairing travel in the state, under a version.
    check(processor.selectRegister('b', 31), "B pairs with the slot it stored");
    juce::MemoryBlock state;
    processor.getStateInformation(state);

    PluginProcessor restored;
    restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    check(restored.getRegisterForSide('a') == 5, "the restored pairing names A's slot");
    check(restored.getRegisterForSide('b') == 31, "the restored pairing names B's slot");
    check(sameValue(restored.getRegisterValues(5)[0], kSlapbackDelayMs),
          "slot 5 keeps its delay");
    check(sameValue(restored.getRegisterValues(31)[0], kSlapbackBEndDelayMs),
          "slot 31 keeps its delay");
    check(sameValue(restored.getRegisterValues(0)[0], neutral[0]),
          "a slot nobody stored into is still neutral");
    check(state.getSize() > neutralState.getSize() + 300,
          "the two stored slots add their values to the state");
    check(sameValue(parameterValue(restored, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                    kSlapbackDelayMs),
          "the restored state plays the bank's effect");

    std::printf("register state: %d slots, paired A=%d B=%d, slot 31 A delay %.2f ms\n",
                restored.getNumRegisters(), restored.getRegisterForSide('a'),
                restored.getRegisterForSide('b'),
                static_cast<double>(restored.getRegisterValues(31)[0]));
    std::printf("register bytes: %d with no stored slot, %d with two\n",
                static_cast<int>(neutralState.getSize()),
                static_cast<int>(state.getSize()));
    std::printf("RESULT %s\n", failures == 0 ? "registers=ok" : "registers=FAILED");
    return failures == 0 ? 0 : 1;
}
