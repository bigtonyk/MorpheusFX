// Loads the built MorphFX VST3 the way a host does, then checks the things a host
// cares about: that it instantiates, that processBlock() changes the audio it is
// given, that automating a program parameter reaches the DSP, and that state saved
// from one instance is recalled by another - including the A/B configurations.
//
// This is not a substitute for loading it in a DAW: it uses the same VST3 hosting code
// (JUCE's AudioPluginFormatManager), so it proves the binary loads and behaves outside
// the build tree, not that a particular host wires it up.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>

#include "Parameter.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

namespace {

constexpr double kSampleRate = 48000.0;
constexpr int kBlockSize = 512;

std::unique_ptr<juce::AudioPluginInstance> instantiate(juce::AudioPluginFormatManager& formats,
                                                       const juce::File& bundle,
                                                       juce::String& error)
{
    juce::VST3PluginFormat vst3;
    juce::OwnedArray<juce::PluginDescription> types;
    vst3.findAllTypesForFile(types, bundle.getFullPathName());

    if (types.isEmpty())
    {
        error = "no plugin types found in " + bundle.getFullPathName();
        return nullptr;
    }

    std::printf("found: %s (%s)\n", types[0]->name.toRawUTF8(),
                types[0]->pluginFormatName.toRawUTF8());

    std::unique_ptr<juce::AudioPluginInstance> instance;
    juce::WaitableEvent finished;

    formats.createPluginInstanceAsync(
        *types[0], kSampleRate, kBlockSize,
        [&instance, &error, &finished](std::unique_ptr<juce::AudioPluginInstance> created,
                                       const juce::String& failure) {
            instance = std::move(created);
            error = failure;
            finished.signal();
        });

    // The async instantiation posts its callback to the message thread, so the
    // message loop has to run while waiting - a console app has no event loop of
    // its own.
    bool completed = false;
    for (int waited = 0; waited < 30000 && !completed; waited += 10)
    {
        completed = finished.wait(10);
        if (!completed)
        {
            juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
        }
    }

    if (!completed)
    {
        error = "instantiation timed out";
        return nullptr;
    }

    return instance;
}

void dumpParameters(juce::AudioProcessor& processor)
{
    for (auto* parameter : processor.getParameters())
    {
        if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*>(parameter))
        {
            std::printf("  parameter id=\"%s\" name=\"%s\"\n", withId->paramID.toRawUTF8(),
                        withId->getName(64).toRawUTF8());
        }
        else
        {
            std::printf("  parameter (no id) name=\"%s\"\n",
                        parameter->getName(64).toRawUTF8());
        }
    }
}

// Hosted parameters are matched by id first and by name second: a host wrapper is
// allowed to rewrite ids, and the point of the check is the value round trip.
juce::AudioProcessorParameter* findParameter(juce::AudioProcessor& processor,
                                             const juce::String& id,
                                             const juce::String& name)
{
    juce::AudioProcessorParameter* byName = nullptr;
    for (auto* parameter : processor.getParameters())
    {
        if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*>(parameter))
        {
            if (withId->paramID == id)
            {
                return parameter;
            }
            if (byName == nullptr && withId->paramID.endsWith(id))
            {
                byName = parameter;
            }
        }
        if (byName == nullptr && parameter->getName(64) == name)
        {
            byName = parameter;
        }
    }
    return byName;
}

/// The plugin's own state, unwrapped from the VST3 host envelope. A hosted VST3 stores
/// its component state inside <IComponent> as "<length>.<base64>" (MemoryBlock's text
/// encoding), so a search of the host blob itself would only ever see the wrapper's
/// XML, never the plugin's element names.
juce::MemoryBlock componentStateBytes(const juce::MemoryBlock& hostState)
{
    auto head = juce::AudioProcessor::getXmlFromBinary(hostState.getData(),
                                                      static_cast<int>(hostState.getSize()));
    if (head == nullptr)
    {
        return {};
    }
    auto* const component = head->getChildByName("IComponent");
    if (component == nullptr)
    {
        return {};
    }

    juce::MemoryBlock decoded;
    if (!decoded.fromBase64Encoding(component->getAllSubText().trim()))
    {
        return {};
    }
    return decoded;
}

double energyIn(const juce::AudioBuffer<float>& buffer, int startFrame, int numFrames)
{
    double energy = 0.0;
    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
    {
        for (int frame = startFrame; frame < startFrame + numFrames; ++frame)
        {
            const double value = buffer.getSample(channel, frame);
            energy += value * value;
        }
    }
    return energy;
}

/// Process `buffer` in place, in host-sized blocks, with a short final block.
void processAll(juce::AudioProcessor& plugin, juce::AudioBuffer<float>& buffer)
{
    for (int offset = 0; offset < buffer.getNumSamples();)
    {
        const int frames = juce::jmin(kBlockSize, buffer.getNumSamples() - offset);
        juce::AudioBuffer<float> block(buffer.getArrayOfWritePointers(),
                                       buffer.getNumChannels(), offset, frames);
        juce::MidiBuffer midi;
        plugin.processBlock(block, midi);
        offset += frames;
    }
}

} // namespace

int main(int argc, char** argv)
{
    // Unbuffered: if a check crashes, the lines before it are still worth reading.
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    const juce::ScopedJuceInitialiser_GUI juceInit;

    if (argc < 2)
    {
        std::printf("usage: MorphFXHostCheck <path to MorphFX.vst3>\n");
        return 2;
    }

    const juce::File bundle{juce::String::fromUTF8(argv[1])};
    if (!bundle.exists())
    {
        std::printf("bundle not found: %s\n", bundle.getFullPathName().toRawUTF8());
        return 2;
    }

    juce::AudioPluginFormatManager formats;
    formats.addDefaultFormats();

    juce::String error;
    std::unique_ptr<juce::AudioPluginInstance> plugin = instantiate(formats, bundle, error);
    if (plugin == nullptr)
    {
        std::printf("LOAD FAILED: %s\n", error.toRawUTF8());
        return 1;
    }
    std::printf("load: ok\n");

    plugin->enableAllBuses();
    plugin->prepareToPlay(kSampleRate, kBlockSize);
    // 23 before the Classic surface: three morph controls, nine program parameters
    // twice, plus the wrapper's Bypass and Program. The six new core ids are program
    // parameters too, so they arrive twice: 23 + 12 = 35.
    constexpr int kExpectedParameterCount = 35;
    const int parameterCount = plugin->getParameters().size();
    const bool parameterCountMatches = parameterCount == kExpectedParameterCount;
    std::printf("parameters: %d (expected %d)%s\n", parameterCount, kExpectedParameterCount,
                parameterCountMatches ? "" : " MISMATCH");
    dumpParameters(*plugin);

    // The count is the arithmetic; this is the content. Each new id must exist on both
    // sides - found by id and by name, so a name-less layout entry fails - and report
    // the neutral default the core table declares. B matches A on purpose: a different
    // B default would make a parameter that drives nothing audible through the morph.
    struct NewParameter
    {
        int id;
        const char* name;
        const char* defaultText;
    };
    constexpr NewParameter kNewParameters[] = {
        {12, "Mix", "1.00"},       {13, "Mod FX", "1.00"},     {14, "Echo FX", "1.00"},
        {15, "Envelope", "0.00"},  {16, "LFO 2 Rate", "0.50"}, {17, "LFO 2 Depth", "0.00"},
    };
    bool newParametersComplete = true;
    juce::String newDefaultsA;
    juce::String newDefaultsB;
    for (const NewParameter& expected : kNewParameters)
    {
        for (const char side : {'a', 'b'})
        {
            const juce::String id =
                juce::String::charToString(static_cast<juce::juce_wchar>(side)) +
                juce::String(expected.id);
            const juce::String name = juce::String(side == 'a' ? "A: " : "B: ") + expected.name;
            auto* const parameter = findParameter(*plugin, id, name);
            if (parameter == nullptr)
            {
                newParametersComplete = false;
                continue;
            }
            const juce::String text = parameter->getText(parameter->getDefaultValue(), 32);
            juce::String& defaults = (side == 'a') ? newDefaultsA : newDefaultsB;
            if (!defaults.isEmpty())
            {
                defaults += " ";
            }
            defaults += text;
            if (text != expected.defaultText)
            {
                newParametersComplete = false;
            }
        }
    }
    std::printf("new parameters: 6 core -> 12 host, A defaults \"%s\", B defaults \"%s\"%s\n",
                newDefaultsA.toRawUTF8(), newDefaultsB.toRawUTF8(),
                newParametersComplete ? "" : " MISMATCH");

    // The cutoff is laid out logarithmically in the core parameter table, so the middle
    // of the host's travel must be the geometric mean of 20 Hz and 20 kHz rather than
    // the arithmetic mean of 10010 Hz. This is the mapping a host draws its automation
    // lane on, so the check goes through the parameter the host holds, not the core.
    //
    // A hosted VST3 parameter carries no range object, so the value at a normalised
    // position is only visible as the string the plugin reports for it - which is
    // exactly what a host displays and stores in an automation lane. The plugin
    // formats two decimals, so the exact string is part of the contract: it has to be
    // short enough to read in a value column and in the editor's text box.
    bool cutoffIsLogarithmic = false;
    bool typedTextParses = false;
    if (auto* const cutoff = findParameter(*plugin, "a7", "A: Filter Cutoff"))
    {
        constexpr float kMiddle = 0.5f;
        constexpr float kExpectedMiddleHz = 632.4555f;
        const juce::String expected = "632.46";
        const juce::String text = cutoff->getText(kMiddle, 32);
        const float middle = text.getFloatValue();
        const bool twoDecimals = text == expected;
        cutoffIsLogarithmic = twoDecimals && std::abs(middle - kExpectedMiddleHz) < 0.5f;
        std::printf("cutoff mapping: 0.5 -> \"%s\" (two decimals %s, expected %s,"
                    " geometric middle %.2f)%s\n",
                    text.toRawUTF8(), twoDecimals ? "yes" : "no", expected.toRawUTF8(),
                    static_cast<double>(kExpectedMiddleHz),
                    cutoffIsLogarithmic ? "" : " MISMATCH");

        // Text typed into a host's value field - or into the editor's text box - has
        // to come back as a value, not only as a label: a formatter without a working
        // parser shows a number the user cannot enter. This is the host's own call:
        // getValueForText() -> VST3 getParamValueByString() -> the parameter's
        // string-to-value function. Checked without setting the value: getValue()
        // afterwards would only read back the host's cache, which setValueNotifyingHost
        // had just written, and the string a value formats to is the mapping check
        // above.
        //
        // A lost parse cannot pass as a near miss: JUCE's fallback strips the string to
        // its digits and reads 632.46 as *normalised* (clamped to 1.0), and a parser
        // that ignored the text would return the default 1.0 too.
        const float typedValue = cutoff->getValueForText("632.46");
        typedTextParses = std::abs(typedValue - kMiddle) < 1.0e-4f;
        std::printf("typed text: \"632.46\" -> %.4f normalised (expected %.4f)%s\n",
                    static_cast<double>(typedValue), static_cast<double>(kMiddle),
                    typedTextParses ? "" : " MISMATCH");
    }
    else
    {
        std::printf("cutoff mapping: A: Filter Cutoff not found\n");
        std::printf("typed text: A: Filter Cutoff not found\n");
    }

    // A block of 1 kHz sine, processed in place: the graph has to change it for the
    // processing check to mean anything.
    juce::AudioBuffer<float> buffer(2, kBlockSize);
    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
    {
        for (int frame = 0; frame < kBlockSize; ++frame)
        {
            const double phase = 2.0 * juce::MathConstants<double>::pi * 1000.0 *
                                 static_cast<double>(frame) / kSampleRate;
            buffer.setSample(channel, frame, 0.1f * static_cast<float>(std::sin(phase)));
        }
    }

    juce::AudioBuffer<float> input(buffer);
    juce::MidiBuffer midi;
    bool finite = true;
    float outputEnergy = 0.0f;
    float differenceEnergy = 0.0f;

    for (int block = 0; block < 8; ++block)
    {
        buffer.makeCopyOf(input);
        plugin->processBlock(buffer, midi);
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            for (int frame = 0; frame < kBlockSize; ++frame)
            {
                const float out = buffer.getSample(channel, frame);
                finite = finite && std::isfinite(out);
                outputEnergy += out * out;
                const float delta = out - input.getSample(channel, frame);
                differenceEnergy += delta * delta;
            }
        }
    }

    std::printf("process: finite=%s output_energy=%.6f difference_energy=%.6f\n",
                finite ? "yes" : "no", static_cast<double>(outputEnergy),
                static_cast<double>(differenceEnergy));
    const bool processes = finite && outputEnergy > 1e-6f && differenceEnergy > 1e-6f;

    // Neutral by numbers, not by intention. These are the figures the same render
    // produced before ids 12-17 existed (Phase-2-Preflight.md); a neutral addition
    // must leave them where they were, and the pair is printed so a toolchain that
    // moves the last digits is diagnosable rather than mysterious.
    constexpr float kRecordedOutputEnergy = 39.303238f;
    constexpr float kRecordedDifferenceEnergy = 89.134972f;
    const bool soundUnchanged =
        std::abs(outputEnergy - kRecordedOutputEnergy) < 1.0e-3f * kRecordedOutputEnergy &&
        std::abs(differenceEnergy - kRecordedDifferenceEnergy) <
            1.0e-3f * kRecordedDifferenceEnergy;
    std::printf("sound: output=%.6f (recorded %.6f) difference=%.6f (recorded %.6f)%s\n",
                static_cast<double>(outputEnergy),
                static_cast<double>(kRecordedOutputEnergy),
                static_cast<double>(differenceEnergy),
                static_cast<double>(kRecordedDifferenceEnergy),
                soundUnchanged ? "" : " CHANGED");

    // Program automation has to reach the DSP, not just the parameter list: with the
    // morph at A, automating A's delay to 400 ms has to move an impulse's echo to
    // 400 ms. The impulse lands at frame 4800 after the smoothing has settled.
    constexpr int kLeadIn = 4800;
    constexpr int kTail = 20000;
    constexpr int kDelayMs = 400;
    constexpr int kEchoFrame = kLeadIn + (kDelayMs * 48); // 48 frames per ms at 48 kHz

    bool programsAffectAudio = false;
    juce::AudioProcessorParameter* const position = findParameter(*plugin, "9", "Morph Position");
    juce::AudioProcessorParameter* const delayA = findParameter(*plugin, "a0", "A: Delay A");
    if (position != nullptr && delayA != nullptr)
    {
        position->setValueNotifyingHost(0.0f);
        delayA->setValueNotifyingHost(MorphFX::normaliseParameter(
            MorphFX::ParameterId::DelayTimeAMs, static_cast<float>(kDelayMs)));

        juce::AudioBuffer<float> impulse(2, kLeadIn + kTail);
        impulse.clear();
        impulse.setSample(0, kLeadIn, 1.0f);
        processAll(*plugin, impulse);

        const double echoEnergy = energyIn(impulse, kEchoFrame - 200, 600);
        const double preEchoEnergy = energyIn(impulse, kLeadIn, 4000);
        std::printf("program automation: echo_energy=%.6f pre_echo_energy=%.6f\n",
                    echoEnergy, preEchoEnergy);
        programsAffectAudio = echoEnergy > 1e-5 && echoEnergy > preEchoEnergy * 4.0;
    }
    else
    {
        std::printf("program automation: Morph Position or A: Delay A not found\n");
    }

    // Programs: the host's own list. One program is a complete A/B pair, so selecting
    // one loads both ends into the parameters, not just a name. Both working programs -
    // Init (the defaults) and Slapback - are exercised, so no row of the table goes
    // untested. The DSP needs no separate proof: a program writes the parameters
    // automation writes, and the check above already takes those to the audio.
    bool programsLoad = false;
    juce::AudioProcessorParameter* const delayAtEndB =
        findParameter(*plugin, "b0", "B: Delay A");
    {
        const auto normalised = [](float milliseconds) {
            return MorphFX::normaliseParameter(MorphFX::ParameterId::DelayTimeAMs,
                                               milliseconds);
        };
        const auto milliseconds = [](float normalisedValue) {
            return static_cast<double>(MorphFX::denormaliseParameter(
                MorphFX::ParameterId::DelayTimeAMs, normalisedValue));
        };
        const auto near = [](float value, float expected) {
            return std::abs(value - expected) < 1.0e-4f;
        };

        const int programCount = plugin->getNumPrograms();
        const juce::String programName = plugin->getProgramName(1);

        // Measured through this host path, a selection is applied before the call
        // returns - it arrives on the message thread, outside processBlock() - so the
        // parameters can be read straight away.
        plugin->setCurrentProgram(1);
        const float slapbackA = delayA != nullptr ? delayA->getValue() : -1.0f;
        const float slapbackB = delayAtEndB != nullptr ? delayAtEndB->getValue() : -1.0f;

        // And back to the first program: the values come from the table, not from
        // whatever the parameters happened to hold, so a selection is absolute.
        plugin->setCurrentProgram(0);
        const float initA = delayA != nullptr ? delayA->getValue() : -1.0f;
        const float initB = delayAtEndB != nullptr ? delayAtEndB->getValue() : -1.0f;

        programsLoad = programCount == 2 && programName == "Slapback" &&
                       near(slapbackA, normalised(120.0f)) &&
                       near(slapbackB, normalised(180.0f)) &&
                       near(initA, normalised(0.0f)) && near(initB, normalised(375.0f));
        std::printf("program list: %d programs, program 1 \"%s\": A end %.2f -> %.2f ms,"
                    " B end %.2f -> %.2f ms%s\n",
                    programCount, programName.toRawUTF8(), milliseconds(slapbackA),
                    milliseconds(initA), milliseconds(slapbackB), milliseconds(initB),
                    programsLoad ? "" : " MISMATCH");
    }

    // State: every automated control that is set here - all three morph controls and
    // one program parameter - saved from this instance and restored into a fresh one.
    bool recallsState = false;
    juce::AudioProcessorParameter* const curve = findParameter(*plugin, "10", "Morph Curve");
    juce::AudioProcessorParameter* const duration =
        findParameter(*plugin, "11", "Morph Duration");
    // Two of the Classic surface go in as well: a parameter that exists and is never
    // saved would be a lie about the state carrying all 35.
    juce::AudioProcessorParameter* const mix = findParameter(*plugin, "a12", "A: Mix");
    juce::AudioProcessorParameter* const lfo2Depth =
        findParameter(*plugin, "a17", "A: LFO 2 Depth");
    if (position != nullptr && curve != nullptr && duration != nullptr && delayA != nullptr &&
        mix != nullptr && lfo2Depth != nullptr)
    {
        constexpr float kCurveNormalised = 0.78f;
        constexpr float kDurationMs = 250.0f;
        constexpr float kMix = 0.25f;
        constexpr float kLfo2DepthMs = 100.0f;
        position->setValueNotifyingHost(1.0f);
        curve->setValueNotifyingHost(kCurveNormalised);
        const float durationNormalised = MorphFX::normaliseParameter(
            MorphFX::ParameterId::MorphDurationMs, kDurationMs);
        duration->setValueNotifyingHost(durationNormalised);
        const float delayNormalised = MorphFX::normaliseParameter(
            MorphFX::ParameterId::DelayTimeAMs, static_cast<float>(kDelayMs));
        delayA->setValueNotifyingHost(delayNormalised);
        const float mixNormalised = MorphFX::normaliseParameter(MorphFX::ParameterId::Mix, kMix);
        mix->setValueNotifyingHost(mixNormalised);
        const float lfo2DepthNormalised =
            MorphFX::normaliseParameter(MorphFX::ParameterId::Lfo2DepthMs, kLfo2DepthMs);
        lfo2Depth->setValueNotifyingHost(lfo2DepthNormalised);

        juce::MemoryBlock state;
        plugin->getStateInformation(state);
        std::printf("state: %d bytes\n", static_cast<int>(state.getSize()));

        // One record: the parameter tree. A second copy of the A/B programs in the
        // state would be equal to these values at save and could only disagree with
        // them at load, so its absence is part of the contract, not a detail.
        const juce::MemoryBlock pluginState = componentStateBytes(state);
        const std::string pluginText(static_cast<const char*>(pluginState.getData()),
                                     pluginState.getSize());
        const bool hasProgramsChild = pluginText.find("MORPHFX_PROGRAMS") != std::string::npos;
        const bool hasParamEntries = pluginText.find("PARAM") != std::string::npos;
        const bool singleRecord = !hasProgramsChild && hasParamEntries;
        std::printf("state record: single=%s (plugin_state=%d bytes, programs_child=%s,"
                    " param_entries=%s)\n",
                    singleRecord ? "yes" : "no", static_cast<int>(pluginState.getSize()),
                    hasProgramsChild ? "present" : "absent",
                    hasParamEntries ? "present" : "absent");

        juce::String secondError;
        if (std::unique_ptr<juce::AudioPluginInstance> second =
                instantiate(formats, bundle, secondError))
        {
            second->enableAllBuses();
            second->setStateInformation(state.getData(), static_cast<int>(state.getSize()));

            const auto recalled = [&second](const juce::String& id, const juce::String& name) {
                auto* parameter = findParameter(*second, id, name);
                return parameter != nullptr ? parameter->getValue() : -1.0f;
            };
            const float positionValue = recalled("9", "Morph Position");
            const float curveValue = recalled("10", "Morph Curve");
            const float durationValue = recalled("11", "Morph Duration");
            const float delayValue = recalled("a0", "A: Delay A");
            const float mixValue = recalled("a12", "A: Mix");
            const float lfo2DepthValue = recalled("a17", "A: LFO 2 Depth");

            std::printf("state recall: position=%.4f (1.0000) curve=%.4f (%.4f)"
                        " duration=%.4f (%.4f) A_delay=%.4f (%.4f)"
                        " A_mix=%.4f (%.4f) A_lfo2_depth=%.4f (%.4f)\n",
                        static_cast<double>(positionValue),
                        static_cast<double>(curveValue), static_cast<double>(kCurveNormalised),
                        static_cast<double>(durationValue), static_cast<double>(durationNormalised),
                        static_cast<double>(delayValue), static_cast<double>(delayNormalised),
                        static_cast<double>(mixValue), static_cast<double>(mixNormalised),
                        static_cast<double>(lfo2DepthValue),
                        static_cast<double>(lfo2DepthNormalised));

            // Normalised tolerance, deliberately tight: 0.01 of the duration range
            // would allow 300 ms of error on a 30 s parameter, which would not
            // distinguish a recalled value from a lost one.
            constexpr float kTolerance = 1.0e-4f;
            recallsState = singleRecord &&
                           std::abs(positionValue - 1.0f) < kTolerance &&
                           std::abs(curveValue - kCurveNormalised) < kTolerance &&
                           std::abs(durationValue - durationNormalised) < kTolerance &&
                           std::abs(delayValue - delayNormalised) < kTolerance &&
                           std::abs(mixValue - mixNormalised) < kTolerance &&
                           std::abs(lfo2DepthValue - lfo2DepthNormalised) < kTolerance;
        }
        else
        {
            std::printf("state recall: fresh instance failed to load: %s\n",
                        secondError.toRawUTF8());
        }
    }
    else
    {
        std::printf("state recall: a morph control, A: Delay A, A: Mix or A: LFO 2 Depth"
                    " not found\n");
    }

    plugin->releaseResources();

    std::printf("RESULT load=ok params=%s newparams=%s process=%s sound=%s programs=%s"
                " bank=%s state=%s cutoff=%s typed=%s\n",
                parameterCountMatches ? "ok" : "FAILED",
                newParametersComplete ? "ok" : "FAILED", processes ? "ok" : "FAILED",
                soundUnchanged ? "ok" : "FAILED", programsAffectAudio ? "ok" : "FAILED",
                programsLoad ? "ok" : "FAILED", recallsState ? "ok" : "FAILED",
                cutoffIsLogarithmic ? "ok" : "FAILED", typedTextParses ? "ok" : "FAILED");
    return (parameterCountMatches && newParametersComplete && processes && soundUnchanged &&
            programsAffectAudio && programsLoad && recallsState && cutoffIsLogarithmic &&
            typedTextParses)
               ? 0
               : 1;
}
