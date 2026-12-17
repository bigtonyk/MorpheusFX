// Drives the built VST3 through the plugin-host API, the way a host's automation and program
// list do, and measures what the audio does. HostCheck answers whether the bundle loads, plays
// and recalls state; this answers whether the surface a host can touch reaches the sound:
// Morph Position between its two ends, the program list, and one end's own controls.
//
// Every case renders a fresh instance, so a setting cannot leak from one case into the next.
// The input is one impulse plus a 250 ms stereo sine, so a change of delay end shows in the
// render's envelope and not only in its level.

#include "CheckSupport.h"
#include "Parameter.h"
#include "PluginProcessor.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <utility>
#include <vector>

namespace {

constexpr double kRate = 48000.0;
constexpr int kBlock = 512;
constexpr int kBlocks = 282;
constexpr int kFrames = kBlock * kBlocks;
constexpr int kChannels = 2;

// A difference below this could be rounding in a re-render rather than a setting arriving:
// the two renders differ by a whole delay end or a whole filter type, which is far above it.
constexpr double kAudibleDifference = 1.0e-3;

// The shortest render that counts as sound. The quietest program still prints an echo well
// above this, so a zero here means a program that produced nothing.
constexpr double kSilentRms = 1.0e-5;

struct Render
{
    juce::AudioBuffer<float> audio;
    int latency{0};
    double rms{0.0};
    // What the instance that made this render listed, so a caller can walk the program list
    // without loading the bundle again.
    int programs{0};
    // The ids that instance reported, in its own order: what a host stores for automation.
    juce::StringArray ids;
};

/// The parameters a case sets, by the name the host lists. The VST3 wrapper the plugin is
/// loaded through exposes no ids a name can be resolved against, so a name is what a host has.
using Settings = std::vector<std::pair<juce::String, float>>;

juce::AudioProcessorParameter* parameter(juce::AudioProcessor& processor,
                                         const juce::String& name)
{
    return MorphFXChecks::findParameter(processor, name, name);
}

/// The id a host would store for automation. A hosted wrapper reports it through
/// HostedAudioProcessorParameter; the plugin-side type answers through paramID, which is what
/// the editor and the other checks see.
juce::String parameterId(juce::AudioProcessorParameter& entry)
{
    if (auto* hosted = dynamic_cast<juce::HostedAudioProcessorParameter*>(&entry))
    {
        return hosted->getParameterID();
    }
    if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*>(&entry))
    {
        return withId->paramID;
    }
    return "-";
}

juce::AudioBuffer<float> makeInput()
{
    juce::AudioBuffer<float> input(kChannels, kFrames);
    input.clear();

    const int burst = static_cast<int>(0.25 * kRate);
    for (int channel = 0; channel < kChannels; ++channel)
    {
        auto* samples = input.getWritePointer(channel);
        samples[0] = 0.5f;
        const double frequency = channel == 0 ? 1000.0 : 1500.0;
        const double amplitude = channel == 0 ? 0.25 : 0.2;
        for (int frame = 0; frame < burst; ++frame)
        {
            samples[frame] += static_cast<float>(
                amplitude *
                std::sin(2.0 * juce::MathConstants<double>::pi * frequency * frame / kRate));
        }
    }
    return input;
}

/// Render `bundle` with `settings` written and, when `programIndex` is at least zero, that
/// program picked first. The program pick comes before the settings, so a case that picks a
/// program and changes one control tests the change on top of the program.
bool render(const juce::File& bundle, const Settings& settings, int programIndex,
            const juce::AudioBuffer<float>& input, Render& out)
{
    juce::AudioPluginFormatManager formats;
    formats.addDefaultFormats();

    juce::String error;
    auto plugin = MorphFXChecks::instantiate(formats, bundle, kRate, kBlock, error);
    if (plugin == nullptr)
    {
        std::printf("load failed: %s\n", error.toRawUTF8());
        return false;
    }
    MorphFXChecks::enableMainBuses(*plugin);

    for (auto* entry : plugin->getParameters())
    {
        out.ids.add(parameterId(*entry));
    }

    if (programIndex >= 0)
    {
        if (programIndex >= plugin->getNumPrograms())
        {
            std::printf("no program %d (plugin has %d)\n", programIndex,
                        plugin->getNumPrograms());
            return false;
        }
        plugin->setCurrentProgram(programIndex);
    }

    for (const auto& [name, value] : settings)
    {
        auto* target = parameter(*plugin, name);
        if (target == nullptr)
        {
            std::printf("no parameter %s (plugin has %d)\n", name.toRawUTF8(),
                        static_cast<int>(plugin->getParameters().size()));
            return false;
        }
        target->setValueNotifyingHost(value);
    }

    plugin->prepareToPlay(kRate, kBlock);
    plugin->reset();

    out.programs = plugin->getNumPrograms();
    out.audio.setSize(kChannels, kFrames);
    out.audio.clear();
    out.latency = plugin->getLatencySamples();

    juce::MidiBuffer midi;
    for (int offset = 0; offset < kFrames; offset += kBlock)
    {
        const int frames = juce::jmin(kBlock, kFrames - offset);
        juce::AudioBuffer<float> block(out.audio.getArrayOfWritePointers(), kChannels, offset,
                                       frames);
        for (int channel = 0; channel < kChannels; ++channel)
        {
            std::copy_n(input.getReadPointer(channel, offset), frames,
                        block.getWritePointer(channel));
        }
        plugin->processBlock(block, midi);
    }

    out.rms = MorphFXChecks::levelsOf(out.audio).rms;
    plugin->releaseResources();
    return true;
}

/// The delay spacing, measured on the envelope rather than on the samples: a 1 kHz carrier
/// repeats every millisecond, so correlating the samples reports 1 ms for any echo. The
/// envelope is mean energy per 1 ms block and its cross-correlation is a mean too, or the
/// shortest lag would win by having the most overlapping blocks.
constexpr int kEnvelopeBlock = 48;

std::vector<double> envelopeOf(const juce::AudioBuffer<float>& audio)
{
    const int blocks = audio.getNumSamples() / kEnvelopeBlock;
    std::vector<double> envelope(static_cast<std::size_t>(blocks), 0.0);
    for (int block = 0; block < blocks; ++block)
    {
        double energy = 0.0;
        for (int frame = 0; frame < kEnvelopeBlock; ++frame)
        {
            const double value = audio.getSample(0, block * kEnvelopeBlock + frame);
            energy += value * value;
        }
        envelope[static_cast<std::size_t>(block)] = energy / kEnvelopeBlock;
    }
    return envelope;
}

/// The echo delay: where the output's envelope best matches the input's, so the burst's own
/// length is not mistaken for a repeat. Started past the direct path's own correlation tail,
/// which would otherwise sit at the lower bound and be read as the echo.
double echoLagMs(const juce::AudioBuffer<float>& output, const juce::AudioBuffer<float>& input)
{
    const std::vector<double> out = envelopeOf(output);
    const std::vector<double> in = envelopeOf(input);
    const int blocks = static_cast<int>(out.size());
    const double blockMs = 1000.0 * kEnvelopeBlock / kRate;

    int bestLag = 0;
    double best = 0.0;
    const int firstLag = static_cast<int>(0.05 * kRate / kEnvelopeBlock);
    for (int lag = firstLag; lag < blocks / 2; ++lag)
    {
        double product = 0.0;
        int terms = 0;
        for (int block = lag; block < blocks; ++block)
        {
            product += out[static_cast<std::size_t>(block)] *
                       in[static_cast<std::size_t>(block - lag)];
            ++terms;
        }
        const double mean = product / juce::jmax(1, terms);
        if (mean > best)
        {
            best = mean;
            bestLag = lag;
        }
    }
    return blockMs * bestLag;
}

/// The RMS of `audio`'s left channel between two times, in seconds: a duck is a change in what
/// a stretch of the render carries, so it is measured where the effect is rather than over the
/// whole file, whose silent tail would flatten every difference.
double windowRms(const juce::AudioBuffer<float>& audio, double from, double to)
{
    const int first = juce::jlimit(0, audio.getNumSamples(), static_cast<int>(from * kRate));
    const int last = juce::jlimit(first, audio.getNumSamples(), static_cast<int>(to * kRate));
    double energy = 0.0;
    for (int frame = first; frame < last; ++frame)
    {
        const double value = audio.getSample(0, frame);
        energy += value * value;
    }
    return std::sqrt(energy / juce::jmax(1, last - first));
}

/// The golden list: one id per non-comment line, the id being the first word. Names follow
/// for a reader and are not compared, because a name may change without changing what a host
/// recalls.
bool readGoldenIds(const juce::File& file, juce::StringArray& ids, juce::String& error)
{
    if (!file.existsAsFile())
    {
        error = "no golden id list at " + file.getFullPathName();
        return false;
    }

    ids.clear();
    for (const auto& line : juce::StringArray::fromLines(file.loadFileAsString()))
    {
        const auto trimmed = line.trim();
        if (trimmed.isEmpty() || trimmed.startsWithChar('#'))
        {
            continue;
        }
        ids.add(trimmed.upToFirstOccurrenceOf(" ", false, false));
    }
    return true;
}

int failures = 0;

bool passes(const char* what, bool condition)
{
    std::printf("[%s] %s\n", condition ? "PASS" : "FAIL", what);
    if (!condition)
    {
        ++failures;
    }
    return condition;
}

} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI initialiser;

    if (argc < 2)
    {
        std::printf("usage: MorphFXParamCheck <path to MorphFX.vst3>\n");
        return 2;
    }

    const juce::File bundle{juce::String::fromUTF8(argv[1])};
    if (!bundle.exists())
    {
        std::printf("bundle not found: %s\n", bundle.getFullPathName().toRawUTF8());
        return 2;
    }

    // Prints what a host can address: position, the id the wrapper reports, and the name. A
    // hosted parameter is a HostedAudioProcessorParameter, not the
    // AudioProcessorParameterWithID a plugin's own parameters are, so the id comes from that
    // class's getParameterID(); casting to the plugin-side type always fails and reports every
    // id as missing.
    if (argc > 2 && juce::String(argv[2]) == "-list")
    {
        juce::AudioPluginFormatManager formats;
        formats.addDefaultFormats();
        juce::String error;
        auto plugin = MorphFXChecks::instantiate(formats, bundle, kRate, kBlock, error);
        if (plugin == nullptr)
        {
            std::printf("load failed: %s\n", error.toRawUTF8());
            return 1;
        }
        int index = 0;
        for (auto* entry : plugin->getParameters())
        {
            std::printf("%3d id=%s name=%s\n", index++, parameterId(*entry).toRawUTF8(),
                        entry->getName(64).toRawUTF8());
        }
        return 0;
    }

    const juce::AudioBuffer<float> input = makeInput();

    Render byDefault, morphA, morphB, programOne, highPass, reverbA;
    bool loaded = true;
    loaded = render(bundle, {}, -1, input, byDefault) && loaded;
    loaded = render(bundle, {{"Morph Position", 0.0f}}, -1, input, morphA) && loaded;
    loaded = render(bundle, {{"Morph Position", 1.0f}}, -1, input, morphB) && loaded;
    loaded = render(bundle, {}, 1, input, programOne) && loaded;
    loaded = render(bundle, {{"A: Filter Type", 0.5f}}, -1, input, highPass) && loaded;
    loaded = render(bundle, {{"A: Reverb Level", 1.0f}}, -1, input, reverbA) && loaded;
    if (!loaded)
    {
        std::printf("RESULT driver=failed\n");
        return 1;
    }

    const double defaultLag = echoLagMs(byDefault.audio, input);
    const double bEndLag = echoLagMs(morphB.audio, input);

    std::printf("default    rms %.6f echo %.1f ms latency %d\n", byDefault.rms, defaultLag,
                byDefault.latency);
    std::printf("morph 0    rms %.6f echo %.1f ms, difference from default %.6f\n", morphA.rms,
                echoLagMs(morphA.audio, input),
                MorphFXChecks::levelsOf(morphA.audio, &byDefault.audio).rms);
    std::printf("morph 1    rms %.6f echo %.1f ms, difference from default %.6f\n", morphB.rms,
                bEndLag, MorphFXChecks::levelsOf(morphB.audio, &byDefault.audio).rms);
    std::printf("program 1  rms %.6f, difference from default %.6f\n", programOne.rms,
                MorphFXChecks::levelsOf(programOne.audio, &byDefault.audio).rms);
    std::printf("high-pass  rms %.6f, difference from default %.6f\n", highPass.rms,
                MorphFXChecks::levelsOf(highPass.audio, &byDefault.audio).rms);
    std::printf("reverb     rms %.6f, difference from default %.6f\n", reverbA.rms,
                MorphFXChecks::levelsOf(reverbA.audio, &byDefault.audio).rms);

    const bool morph = MorphFXChecks::levelsOf(morphB.audio, &byDefault.audio).rms >
                           kAudibleDifference &&
                       std::abs(bEndLag - defaultLag) > 20.0;
    const bool program =
        MorphFXChecks::levelsOf(programOne.audio, &byDefault.audio).rms > kAudibleDifference;
    const bool fills =
        MorphFXChecks::levelsOf(highPass.audio, &byDefault.audio).rms > kAudibleDifference;
    const bool reverb =
        MorphFXChecks::levelsOf(reverbA.audio, &byDefault.audio).rms > kAudibleDifference;

    passes("the morph position moves the audio to the other end", morph);
    passes("a program pick changes the pair the default renders", program);
    passes("an end's fill type changes the audio", fills);
    passes("an end's reverb level changes the audio", reverb);

    // Ducking (4.2): the input's presence lowers the wet. A tap with feedback makes the wet
    // outlast the input, so the same pair rendered with the amount at 0 is a reference for
    // both halves: the burst window measures the duck, and the repeat two seconds later
    // measures that it lets go. Mix at 0 renders the dry alone, where the duck must not reach.
    const Settings tapped{{"A: Tap Delay", 500.0f},
                          {"A: Tap Feedback", 0.8f},
                          {"A: Tap Level", 1.0f}};
    Settings tappedDucking = tapped;
    tappedDucking.emplace_back("Ducking", 1.0f);

    Render wetPlain, wetDucked, dryPlain, dryDucked;
    loaded = render(bundle, tapped, -1, input, wetPlain) && loaded;
    loaded = render(bundle, tappedDucking, -1, input, wetDucked) && loaded;
    loaded = render(bundle, {{"A: Mix", 0.0f}}, -1, input, dryPlain) && loaded;
    loaded = render(bundle, {{"A: Mix", 0.0f}, {"Ducking", 1.0f}}, -1, input, dryDucked) &&
             loaded;
    if (!loaded)
    {
        std::printf("RESULT driver=failed\n");
        return 1;
    }

    const double duringPlain = windowRms(wetPlain.audio, 0.10, 0.20);
    const double duringDucked = windowRms(wetDucked.audio, 0.10, 0.20);
    const double afterPlain = windowRms(wetPlain.audio, 2.05, 2.20);
    const double afterDucked = windowRms(wetDucked.audio, 2.05, 2.20);
    const double dryDifference = MorphFXChecks::levelsOf(dryDucked.audio, &dryPlain.audio).rms;

    std::printf("ducking    wet %.6f -> %.6f while playing, %.6f -> %.6f after\n", duringPlain,
                duringDucked, afterPlain, afterDucked);
    std::printf("ducking    dry difference %.9f\n", dryDifference);

    // The duck is a shutter at full amount, not a trim: what is being played has to take the
    // wet far down, and the repeat after the release must be the render the unducked instance
    // made - the same loop, the same level.
    const bool ducked = duringPlain > kSilentRms && duringDucked < duringPlain * 0.1;
    const bool released =
        afterPlain > kSilentRms && std::abs(afterDucked - afterPlain) <= afterPlain * 0.02;
    const bool dryHeld =
        dryDifference <= 1.0e-9 && MorphFXChecks::levelsOf(dryPlain.audio).rms > kSilentRms;
    passes("the input's presence lowers the wet", ducked);
    passes("the wet returns once the input stops", released);
    passes("ducking leaves the dry signal untouched", dryHeld);

    // Every program is rendered, because a program whose row is entirely neutral still has to
    // reach the parameters: a silent one would mean the pick never arrived. The count comes
    // from the instance the default render already asked, so the loop adds no load of its own.
    const int listed = byDefault.programs;
    int rendered = 0;
    int silent = 0;
    for (int index = 0; index < listed; ++index)
    {
        Render picked;
        if (!render(bundle, {}, index, input, picked))
        {
            break;
        }
        ++rendered;
        if (picked.rms < kSilentRms)
        {
            ++silent;
            std::printf("program %d is silent (rms %.6f)\n", index, picked.rms);
        }
    }
    std::printf("programs   %d listed, %d rendered, %d silent\n", listed, rendered, silent);
    const bool audible = listed > 0 && rendered == listed && silent == 0;
    passes("every program renders sound", audible);

    // 4.4's routing mode is a choice, and the surface a host shows has to name the choice each
    // value is: a column reading "1.00" says nothing about where the repeats leave. The three
    // normalised values are the whole travel, so each one names its mode.
    bool routingNames = false;
    juce::String routingTexts("(no parameter)");
    {
        // A load of its own: the text a host reads is the parameter's, and the renders above
        // kept only their audio and their ids.
        juce::AudioPluginFormatManager formats;
        formats.addDefaultFormats();
        juce::String routingError;
        auto modePlugin =
            MorphFXChecks::instantiate(formats, bundle, kRate, kBlock, routingError);
        if (modePlugin != nullptr)
        {
            if (auto* const mode = parameter(*modePlugin, "A: Routing Mode"))
            {
                const char* const wanted[] = {"Stereo", "Ping-pong", "Mono"};
                routingTexts = {};
                bool named = true;
                for (int i = 0; i < 3; ++i)
                {
                    const juce::String text = mode->getText(static_cast<float>(i) / 2.0f, 32);
                    named = named && text == wanted[i];
                    routingTexts << (i == 0 ? "" : " / ") << text;
                }
                routingNames = named && mode->getText(mode->getDefaultValue(), 32) == "Stereo";
            }
        }
    }
    std::printf("routing    0, 0.5 and 1 name %s%s\n", routingTexts.toRawUTF8(),
                routingNames ? "" : " MISMATCH");
    passes("the routing mode names the choice each value is", routingNames);

    // M3: the tempo source switch names Host, Clock or Tap; a value between two choices names
    // the nearer one, and the project state keeps the choice across a save.
    bool tempoSourceStepped = false;
    bool tempoSourceSaved = false;
    juce::String tempoSourceTexts("(no parameter)");
    {
        juce::AudioPluginFormatManager formats;
        formats.addDefaultFormats();
        juce::String sourceError;
        auto sourcePlugin =
            MorphFXChecks::instantiate(formats, bundle, kRate, kBlock, sourceError);
        if (sourcePlugin != nullptr)
        {
            if (auto* const source = parameter(*sourcePlugin, "Tempo Source"))
            {
                const auto sourceText = [source](float choice) {
                    return source->getText(
                        MorphFX::normaliseParameter(MorphFX::ParameterId::TempoSource, choice),
                        32);
                };
                const juce::String host = sourceText(0.0f);
                const juce::String clock = sourceText(1.0f);
                const juce::String tap = sourceText(2.0f);
                const juce::String between = sourceText(1.6f);
                tempoSourceTexts = host + " / " + clock + " / " + tap + " / between " + between;
                tempoSourceStepped = source->getText(source->getDefaultValue(), 32) == "Host" &&
                                     host == "Host" && clock == "Clock" && tap == "Tap" &&
                                     between == "Tap";
                source->setValueNotifyingHost(
                    MorphFX::normaliseParameter(MorphFX::ParameterId::TempoSource, 2.0f));
                juce::MemoryBlock saved;
                sourcePlugin->getStateInformation(saved);
                auto reopened =
                    MorphFXChecks::instantiate(formats, bundle, kRate, kBlock, sourceError);
                if (reopened != nullptr)
                {
                    reopened->setStateInformation(saved.getData(),
                                                  static_cast<int>(saved.getSize()));
                    juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
                    if (auto* const reopenedSource = parameter(*reopened, "Tempo Source"))
                    {
                        const juce::String after =
                            reopenedSource->getText(reopenedSource->getValue(), 32);
                        tempoSourceSaved = after == "Tap";
                    }
                }
            }
        }
    }
    std::printf("tempo source: %s%s\n", tempoSourceTexts.toRawUTF8(),
                (tempoSourceStepped && tempoSourceSaved) ? "" : " MISMATCH");
    passes("the tempo source names Host, Clock and Tap and rounds between them",
           tempoSourceStepped);
    passes("the tempo source survives save and reopen", tempoSourceSaved);

    // 11a's loop colour: the host parameter is named on both ends, defaults to 0 and names
    // the nearest stop while the core value stays linear; the table text round-trips.
    bool loopColourStops = false;
    bool loopColourHost = false;
    juce::String loopColourTexts("(no parameter)");
    {
        const MorphFX::ParameterInfo* const info =
            MorphFX::getParameterInfo(MorphFX::ParameterId::LoopColour);
        const bool range = info != nullptr && info->minValue == 0.0f &&
                           info->maxValue == 1.0f && info->defaultValue == 0.0f &&
                           info->interpolation == MorphFX::InterpolationPolicy::Linear;
        juce::AudioPluginFormatManager formats;
        formats.addDefaultFormats();
        juce::String colourError;
        auto colourPlugin =
            MorphFXChecks::instantiate(formats, bundle, kRate, kBlock, colourError);
        if (colourPlugin != nullptr)
        {
            auto* const colourA = parameter(*colourPlugin, "A: Loop Colour");
            auto* const colourB = parameter(*colourPlugin, "B: Loop Colour");
            const char* const names[] = {"Clean", "Warm", "Worn", "Old"};
            const float values[] = {0.0f, 1.0f / 3.0f, 2.0f / 3.0f, 1.0f};
            bool named = colourA != nullptr && colourB != nullptr;
            bool roundTrip = named;
            loopColourTexts = {};
            for (int i = 0; i < MorphFX::kLoopColourCount; ++i)
            {
                const juce::String expected = names[i];
                const float normalised = MorphFX::normaliseParameter(
                    MorphFX::ParameterId::LoopColour, values[i]);
                if (colourA != nullptr)
                {
                    const juce::String text = colourA->getText(normalised, 32);
                    named = named && text == expected;
                    loopColourTexts << (i == 0 ? "" : " / ") << text;
                }
                roundTrip = roundTrip &&
                            PluginProcessor::parameterText(MorphFX::ParameterId::LoopColour,
                                                           values[i]) == expected &&
                            std::abs(PluginProcessor::parameterValueFromText(
                                         MorphFX::ParameterId::LoopColour, expected) -
                                     values[i]) < 1.0e-5f;
            }
            loopColourHost = range && colourA != nullptr && colourB != nullptr &&
                             colourA->getText(colourA->getDefaultValue(), 32) == "Clean" &&
                             colourB->getText(colourB->getDefaultValue(), 32) == "Clean";
            loopColourStops = named && roundTrip;
        }
    }
    std::printf("loop colour: %s\n", loopColourTexts.toRawUTF8());
    passes("the loop colour host parameter names Clean, Warm, Worn and Old and parses them",
           loopColourStops);
    passes("the loop colour host parameter is on both ends, 0 to 1, default Clean",
           loopColourHost);

    // 12.2's drift autopilot: two pair controls, depth 0 to 1 with 0 the bypass and speed
    // 0.05 to 1 Hz with 0.2 Hz the default. A host lists each once under its own name.
    bool driftHost = false;
    juce::String driftTexts("(no parameter)");
    {
        const MorphFX::ParameterInfo* const depthInfo =
            MorphFX::getParameterInfo(MorphFX::ParameterId::DriftDepth);
        const MorphFX::ParameterInfo* const speedInfo =
            MorphFX::getParameterInfo(MorphFX::ParameterId::DriftSpeed);
        const bool range =
            depthInfo != nullptr && depthInfo->minValue == 0.0f &&
            depthInfo->maxValue == 1.0f && depthInfo->defaultValue == 0.0f &&
            depthInfo->interpolation == MorphFX::InterpolationPolicy::None &&
            speedInfo != nullptr && speedInfo->minValue == 0.05f &&
            speedInfo->maxValue == 1.0f && speedInfo->defaultValue == 0.2f &&
            speedInfo->interpolation == MorphFX::InterpolationPolicy::None;
        juce::AudioPluginFormatManager formats;
        formats.addDefaultFormats();
        juce::String driftError;
        auto driftPlugin =
            MorphFXChecks::instantiate(formats, bundle, kRate, kBlock, driftError);
        if (driftPlugin != nullptr)
        {
            auto* const depth = parameter(*driftPlugin, "Drift Depth");
            auto* const speed = parameter(*driftPlugin, "Drift Speed");
            if (depth != nullptr && speed != nullptr)
            {
                driftTexts = depth->getText(depth->getDefaultValue(), 32) + " | " +
                             speed->getText(speed->getDefaultValue(), 32);
                driftHost = range && driftTexts == "0.00 | 0.20";
            }
        }
    }
    std::printf("drift: %s\n", driftTexts.toRawUTF8());
    passes("the drift depth and speed host parameters name their defaults and ranges",
           driftHost);

    // 13.1's echo swing: one pair control, 0 to 1 with 0 the bypass. A host lists it once under
    // its own name and default.
    bool echoSwingHost = false;
    juce::String echoSwingText("(no parameter)");
    {
        const MorphFX::ParameterInfo* const swingInfo =
            MorphFX::getParameterInfo(MorphFX::ParameterId::EchoSwing);
        const bool range =
            swingInfo != nullptr && swingInfo->minValue == 0.0f &&
            swingInfo->maxValue == 1.0f && swingInfo->defaultValue == 0.0f &&
            swingInfo->interpolation == MorphFX::InterpolationPolicy::None;
        juce::AudioPluginFormatManager formats;
        formats.addDefaultFormats();
        juce::String swingError;
        auto swingPlugin =
            MorphFXChecks::instantiate(formats, bundle, kRate, kBlock, swingError);
        if (swingPlugin != nullptr)
        {
            if (auto* const swing = parameter(*swingPlugin, "Echo Swing"))
            {
                echoSwingText = swing->getText(swing->getDefaultValue(), 32);
                echoSwingHost = range && echoSwingText == "0.00";
            }
        }
    }
    std::printf("echo swing: %s\n", echoSwingText.toRawUTF8());
    passes("the echo swing host parameter names its default and range", echoSwingHost);

    // 14.1's tape stop: one pair control, 0 to 1 with 0 released. A host lists it once under
    // its own name and default.
    bool tapeStopHost = false;
    juce::String tapeStopText("(no parameter)");
    {
        const MorphFX::ParameterInfo* const tapeInfo =
            MorphFX::getParameterInfo(MorphFX::ParameterId::TapeStop);
        const bool range =
            tapeInfo != nullptr && tapeInfo->minValue == 0.0f &&
            tapeInfo->maxValue == 1.0f && tapeInfo->defaultValue == 0.0f &&
            tapeInfo->interpolation == MorphFX::InterpolationPolicy::None;
        juce::AudioPluginFormatManager formats;
        formats.addDefaultFormats();
        juce::String tapeError;
        auto tapePlugin =
            MorphFXChecks::instantiate(formats, bundle, kRate, kBlock, tapeError);
        if (tapePlugin != nullptr)
        {
            if (auto* const tape = parameter(*tapePlugin, "Tape Stop"))
            {
                tapeStopText = tape->getText(tape->getDefaultValue(), 32);
                tapeStopHost = range && tapeStopText == "0.00";
            }
        }
    }
    std::printf("tape stop: %s\n", tapeStopText.toRawUTF8());
    passes("the tape stop host parameter names its default and range", tapeStopHost);

    // 16.1's echo rhythm gate: ten pair controls, controller-owned, with the switch Off by
    // default, the step at an eighth and the steps reading On/Off. A host lists each once.
    bool echoGateHost = false;
    juce::String echoGateText("(no parameter)");
    {
        const MorphFX::ParameterInfo* const onInfo =
            MorphFX::getParameterInfo(MorphFX::ParameterId::EchoGateOn);
        const MorphFX::ParameterInfo* const lengthInfo =
            MorphFX::getParameterInfo(MorphFX::ParameterId::EchoGateLengthBeats);
        const MorphFX::ParameterInfo* const stepInfo =
            MorphFX::getParameterInfo(MorphFX::ParameterId::EchoGateStep1);
        const bool range =
            onInfo != nullptr && onInfo->minValue == 0.0f && onInfo->maxValue == 1.0f &&
            onInfo->defaultValue == 0.0f &&
            onInfo->interpolation == MorphFX::InterpolationPolicy::None &&
            lengthInfo != nullptr && lengthInfo->minValue == 0.125f &&
            lengthInfo->maxValue == 8.0f && lengthInfo->defaultValue == 0.5f &&
            lengthInfo->interpolation == MorphFX::InterpolationPolicy::None &&
            stepInfo != nullptr && stepInfo->minValue == 0.0f && stepInfo->maxValue == 1.0f &&
            stepInfo->defaultValue == 1.0f &&
            stepInfo->interpolation == MorphFX::InterpolationPolicy::None;
        juce::AudioPluginFormatManager formats;
        formats.addDefaultFormats();
        juce::String gateError;
        auto gatePlugin =
            MorphFXChecks::instantiate(formats, bundle, kRate, kBlock, gateError);
        if (gatePlugin != nullptr)
        {
            if (auto* const on = parameter(*gatePlugin, "Echo Gate On"))
            {
                if (auto* const length = parameter(*gatePlugin, "Echo Gate Step"))
                {
                    if (auto* const stepOne = parameter(*gatePlugin, "Gate Step 1"))
                    {
                        if (auto* const stepTwo = parameter(*gatePlugin, "Gate Step 2"))
                        {
                            echoGateText = on->getText(on->getDefaultValue(), 32) + " / " +
                                           length->getText(length->getDefaultValue(), 32) +
                                           " / " +
                                           stepOne->getText(stepOne->getDefaultValue(), 32) +
                                           "/" +
                                           stepTwo->getText(stepTwo->getDefaultValue(), 32);
                            echoGateHost = range && echoGateText == "Off / 1/8 / On/Off";
                        }
                    }
                }
            }
        }
    }
    std::printf("echo gate: %s\n", echoGateText.toRawUTF8());
    passes("the echo gate host parameters name their defaults and ranges", echoGateHost);

    // 17.1's reverse amounts: two pair controls, controller-owned, from 0 to 1 and 0.00 by
    // default. A host lists each once.
    bool reverseHost = false;
    juce::String reverseText("(no parameter)");
    {
        const MorphFX::ParameterInfo* const infoA =
            MorphFX::getParameterInfo(MorphFX::ParameterId::ReverseA);
        const MorphFX::ParameterInfo* const infoB =
            MorphFX::getParameterInfo(MorphFX::ParameterId::ReverseB);
        const auto valid = [](const MorphFX::ParameterInfo* info) {
            return info != nullptr && info->minValue == 0.0f && info->maxValue == 1.0f &&
                   info->defaultValue == 0.0f && info->smoothingMs == 20.0f &&
                   info->interpolation == MorphFX::InterpolationPolicy::None;
        };
        const bool range = valid(infoA) && valid(infoB);
        juce::AudioPluginFormatManager formats;
        formats.addDefaultFormats();
        juce::String reverseError;
        auto reversePlugin =
            MorphFXChecks::instantiate(formats, bundle, kRate, kBlock, reverseError);
        if (reversePlugin != nullptr)
        {
            if (auto* const hostA = parameter(*reversePlugin, "Reverse A"))
            {
                if (auto* const hostB = parameter(*reversePlugin, "Reverse B"))
                {
                    reverseText = hostA->getText(hostA->getDefaultValue(), 32) + " / " +
                                  hostB->getText(hostB->getDefaultValue(), 32);
                    reverseHost = range && reverseText == "0.00 / 0.00";
                }
            }
        }
    }
    std::printf("reverse echo: %s\n", reverseText.toRawUTF8());
    passes("the reverse echo host parameters name their defaults and ranges", reverseHost);

    // 6b's diffusion: four all-pass taps a channel smear the signal before the end's line, and
    // the channels take different lengths, so a mono burst leaves them apart. The measure is
    // their correlation over the burst: 1.000 with no diffusion, below 0.90 at 0.7.
    {
        // One signal on both channels, so a render the chain leaves alone stays together.
        juce::AudioBuffer<float> mono(kChannels, kFrames);
        mono.clear();
        const int burst = static_cast<int>(0.25 * kRate);
        for (int frame = 0; frame < burst; ++frame)
        {
            const float value = static_cast<float>(
                0.25 * std::sin(2.0 * juce::MathConstants<double>::pi * 1000.0 * frame /
                                kRate));
            mono.setSample(0, frame, value);
            mono.setSample(1, frame, value);
        }
        const auto correlation = [](const juce::AudioBuffer<float>& audio) {
            const int first = static_cast<int>(0.05 * kRate);
            const int last = static_cast<int>(0.24 * kRate);
            double cross = 0.0;
            double left = 0.0;
            double right = 0.0;
            for (int frame = first; frame < last; ++frame)
            {
                const double l = audio.getSample(0, frame);
                const double r = audio.getSample(1, frame);
                cross += l * r;
                left += l * l;
                right += r * r;
            }
            return (left > 0.0 && right > 0.0) ? cross / std::sqrt(left * right) : 0.0;
        };
        // The wet alone, so the two channels are what the diffuser made of one signal. The
        // settings are host values, and Mix 1 is fully wet.
        Render plain;
        Render spread;
        const bool measured =
            render(bundle, {{"A: Mix", 1.0f}}, -1, mono, plain) &&
            render(bundle, {{"A: Mix", 1.0f}, {"A: Diffusion", 0.7f}}, -1, mono, spread);
        if (!measured)
        {
            std::printf("RESULT driver=failed\n");
            return 1;
        }
        const double flat = correlation(plain.audio);
        const double apart = correlation(spread.audio);
        std::printf("diffusion: amount 0 reads %.3f apart, amount 0.7 reads %.3f apart\n",
                    flat, apart);
        passes("a diffused end separates its two channels", flat > 0.99 && apart < 0.90);
    }

    // A renumbered parameter table keeps every figure above intact - the plugin still plays -
    // and breaks automation and saved presets instead, which no render can show. The ids are
    // the only evidence, so they are compared against a committed list.
    const juce::File golden{MORPHFX_PARAMETER_IDS_FILE};
    juce::StringArray expected;
    juce::String goldenError;
    bool ids = readGoldenIds(golden, expected, goldenError);
    if (!ids)
    {
        std::printf("%s\n", goldenError.toRawUTF8());
    }
    else if (expected.size() != byDefault.ids.size())
    {
        std::printf("id count: golden %d, plugin %d\n", expected.size(),
                    byDefault.ids.size());
        ids = false;
    }
    else
    {
        int reported = 0;
        for (int index = 0; index < expected.size(); ++index)
        {
            if (expected[index] == byDefault.ids[index])
            {
                continue;
            }
            ids = false;
            if (reported++ < 5)
            {
                std::printf("id %d: golden %s, plugin %s\n", index,
                            expected[index].toRawUTF8(), byDefault.ids[index].toRawUTF8());
            }
        }
        if (reported > 5)
        {
            std::printf("%d ids differ, first five shown\n", reported);
        }
    }
    std::printf("ids        %d compared with %s\n", byDefault.ids.size(),
                golden.getFileName().toRawUTF8());
    passes("the host parameter ids match the golden list", ids);

    std::printf("RESULT morph=%s programs=%s fills=%s reverb=%s audible=%s duck=%s "
                "dry=%s routing=%s source=%s colour=%s drift=%s echoSwing=%s tapeStop=%s "
                "echoGate=%s reverse=%s ids=%s\n",
                morph ? "ok" : "failed", program ? "ok" : "failed",
                fills ? "ok" : "failed", reverb ? "ok" : "failed",
                audible ? "ok" : "failed", (ducked && released) ? "ok" : "failed",
                dryHeld ? "ok" : "failed", routingNames ? "ok" : "failed",
                (tempoSourceStepped && tempoSourceSaved) ? "ok" : "failed",
                (loopColourStops && loopColourHost) ? "ok" : "failed",
                driftHost ? "ok" : "failed", echoSwingHost ? "ok" : "failed",
                tapeStopHost ? "ok" : "failed", echoGateHost ? "ok" : "failed",
                reverseHost ? "ok" : "failed", ids ? "ok" : "failed");
    return failures == 0 ? 0 : 1;
}
