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

#include "CheckSupport.h"
#include "ClapHost.h"
#include "Parameter.h"
#include "PluginProcessor.h"
#include "Randomizer.h"

#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(MORPHFX_ECHO_SCAN_TEST)
/// Test-only access to the private echo-ring path, compiled into HostCheck only.
struct PositionEchoTestAccess
{
    static constexpr int echoSlotCount = PluginProcessor::kPositionEchoCount;

    static void setPause(PluginProcessor& processor, std::function<void(int)> pause)
    {
        processor.m_positionEchoTestPause = std::move(pause);
    }

    static void setScanPause(PluginProcessor& processor, std::function<void(int)> pause)
    {
        processor.m_positionEchoScanTestPause = std::move(pause);
    }

    static void remember(PluginProcessor& processor, float replaced, float written)
    {
        processor.rememberPositionEcho(replaced, written);
    }

    static bool isEcho(const PluginProcessor& processor, float replaced, float written)
    {
        return processor.isPositionEcho(replaced, written);
    }
};
#endif

namespace {

constexpr double kSampleRate = 48000.0;
constexpr int kBlockSize = 512;

/// The shared loader, plus the line this check has always printed: which type it found.
std::unique_ptr<juce::AudioPluginInstance> instantiate(juce::AudioPluginFormatManager& formats,
                                                       const juce::File& bundle,
                                                       juce::String& error)
{
    std::unique_ptr<juce::AudioPluginInstance> instance =
        MorphFXChecks::instantiate(formats, bundle, kSampleRate, kBlockSize, error);
    if (instance != nullptr)
    {
        const juce::PluginDescription description = instance->getPluginDescription();
        std::printf("found: %s (%s)\n", description.name.toRawUTF8(),
                    description.pluginFormatName.toRawUTF8());
    }
    return instance;
}

// Hosted parameters are matched by id first and by name second: a host wrapper is
// allowed to rewrite ids, and the point of the check is the value round trip.
juce::AudioProcessorParameter* findParameter(juce::AudioProcessor& processor,
                                             const juce::String& id,
                                             const juce::String& name)
{
    for (auto* parameter : processor.getParameters())
    {
        if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*>(parameter))
        {
            if (withId->paramID == id)
            {
                return parameter;
            }
        }
        if (name.isNotEmpty() && parameter->getName(64) == name)
        {
            return parameter;
        }
    }
    return nullptr;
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

/// The plugin's state put back inside the host's envelope at <IComponent>: what a host reads
/// when it opens a project, and the only level at which a path can be built that the plugin
/// itself would never write.
juce::MemoryBlock hostStateWithPluginState(const juce::XmlElement& hostXml,
                                           const juce::XmlElement& pluginXml)
{
    auto modified = std::make_unique<juce::XmlElement>(hostXml);
    auto* const component = modified->getChildByName("IComponent");
    if (component == nullptr)
    {
        return {};
    }

    juce::MemoryBlock pluginBytes;
    juce::AudioProcessor::copyXmlToBinary(pluginXml, pluginBytes);
    // setText() only works on text elements, so the old text child is removed and the new one
    // added; the wrapper reads the element's sub-text, which is exactly that child.
    component->deleteAllTextElements();
    component->addTextElement(pluginBytes.toBase64Encoding());

    juce::MemoryBlock state;
    juce::AudioProcessor::copyXmlToBinary(*modified, state);
    return state;
}

/// The REGISTERS element of a plugin state, or nullptr when the state has none.
const juce::XmlElement* bankOf(const juce::XmlElement* pluginXml)
{
    return pluginXml != nullptr ? pluginXml->getChildByName("REGISTERS") : nullptr;
}

/// Two states writing the same bank: the element as the writer emits it, pairing attributes
/// and rows together. Nothing is re-listed here, so a field the writer adds cannot be missed
/// by a comparison that only names the fields it knew about.
bool sameBank(const juce::XmlElement* first, const juce::XmlElement* second)
{
    const juce::XmlElement* const a = bankOf(first);
    const juce::XmlElement* const b = bankOf(second);
    return a != nullptr && b != nullptr && a->isEquivalentTo(b, true);
}

/// One channel's energy in a window, for a check whose claim is which channel carries a
/// repeat rather than whether the repeat exists.
double channelEnergy(const juce::AudioBuffer<float>& buffer, int channel, int startFrame,
                     int numFrames)
{
    double energy = 0.0;
    const int first = juce::jmax(0, startFrame);
    const int last = juce::jmin(buffer.getNumSamples(), startFrame + numFrames);
    for (int frame = first; frame < last; ++frame)
    {
        const double value = buffer.getSample(channel, frame);
        energy += value * value;
    }
    return energy;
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

const char* destinationName(MorphFX::EnvelopeDestination destination)
{
    switch (destination)
    {
    case MorphFX::EnvelopeDestination::None: return "none";
    case MorphFX::EnvelopeDestination::LfoDepth: return "depth";
    case MorphFX::EnvelopeDestination::Lfo2Depth: return "depth2";
    case MorphFX::EnvelopeDestination::FeedbackA: return "feedbackA";
    case MorphFX::EnvelopeDestination::FeedbackB: return "feedbackB";
    case MorphFX::EnvelopeDestination::CrossFeedback: return "cross";
    case MorphFX::EnvelopeDestination::FilterCutoff: return "cutoff";
    case MorphFX::EnvelopeDestination::EchoFxLevel: return "echoLevel";
    case MorphFX::EnvelopeDestination::ModFxLevel: return "modFx";
    }
    return "?";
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

/// End A's first echo time, in milliseconds, as a host reads it back.
double echoTimeA(juce::AudioProcessor& host)
{
    auto* const parameter = findParameter(
        host, PluginProcessor::programParameterId(MorphFX::ParameterId::DelayTimeAMs, 'a'),
        juce::String("A: ") +
            PluginProcessor::parameterName(MorphFX::ParameterId::DelayTimeAMs));
    if (parameter == nullptr)
    {
        return -1.0;
    }
    return std::atof(parameter->getCurrentValueAsText().toRawUTF8());
}

/// Send `seconds` of MIDI clock at `bpm` into the plugin, 24 clocks to the quarter note, in
/// host-sized blocks: the frames between two clocks are what the plugin measures.
void sendClock(juce::AudioProcessor& host, double bpm, double seconds)
{
    const int frames = static_cast<int>(kSampleRate * seconds);
    const double framesPerClock = kSampleRate * 60.0 / (bpm * 24.0);
    juce::AudioBuffer<float> buffer(2, kBlockSize);
    int nextClock = 0;
    for (int offset = 0; offset < frames; offset += kBlockSize)
    {
        const int count = juce::jmin(kBlockSize, frames - offset);
        buffer.clear();
        juce::MidiBuffer midi;
        while (nextClock < offset + count)
        {
            midi.addEvent(juce::MidiMessage::midiClock(), nextClock - offset);
            nextClock += static_cast<int>(std::lround(framesPerClock));
        }
        juce::AudioBuffer<float> block(buffer.getArrayOfWritePointers(), 2, 0, count);
        host.processBlock(block, midi);
    }
}

/// Writes one side's program parameter the way a host does, by its parameter id.
void setSideParameter(juce::AudioProcessor& host, char side, MorphFX::ParameterId id,
                      float value)
{
    const juce::String idText = PluginProcessor::programParameterId(id, side);
    const juce::String name = juce::String(side == 'a' ? "A: " : "B: ") +
                              PluginProcessor::parameterName(id);
    if (auto* parameter = findParameter(host, idText, name))
    {
        parameter->setValueNotifyingHost(MorphFX::normaliseParameter(id, value));
    }
}

/// Writes a global control (the morph pair's own), by its host id and name.
void setGlobalParameter(juce::AudioProcessor& host, const juce::String& id,
                        const juce::String& name, MorphFX::ParameterId parameter, float value)
{
    if (auto* found = findParameter(host, id, name))
    {
        found->setValueNotifyingHost(MorphFX::normaliseParameter(parameter, value));
    }
}

/// A single wet repeat at the A end with no feedback or modulation, at Position 0: the patch
/// the program glide and the tempo repeat are both measured through.
void prepareWetPatch(juce::AudioProcessor& host)
{
    for (const char side : {'a', 'b'})
    {
        setSideParameter(host, side, MorphFX::ParameterId::Mix, 1.0f);
        setSideParameter(host, side, MorphFX::ParameterId::EchoFxLevel, 1.0f);
        setSideParameter(host, side, MorphFX::ParameterId::ModFxLevel, 1.0f);
        setSideParameter(host, side, MorphFX::ParameterId::FeedbackA, 0.0f);
        setSideParameter(host, side, MorphFX::ParameterId::FeedbackB, 0.0f);
        setSideParameter(host, side, MorphFX::ParameterId::CrossFeedback, 0.0f);
        setSideParameter(host, side, MorphFX::ParameterId::LfoDepthMs, 0.0f);
        setSideParameter(host, side, MorphFX::ParameterId::Lfo2DepthMs, 0.0f);
    }
    setGlobalParameter(host, "9", "Morph Position", MorphFX::ParameterId::MorphPosition,
                       0.0f);
}

/// Puts one impulse at `frame` in every channel.
void addImpulse(juce::AudioBuffer<float>& audio, int frame)
{
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
    {
        audio.setSample(channel, frame, 0.5f);
    }
}

/// Row 38: loads the built CLAP in the small host, takes a fresh VST3 instance's state into
/// it, and requires the parsed state XML and stereo render to match.
bool checkClapHost(const juce::File& vst3Bundle, const juce::File& clapFile,
                   juce::AudioPluginFormatManager& formats)
{
    MorphFXClap::Instance clap;
    juce::String error;
    if (!clap.open(clapFile, error))
    {
        std::printf("clap: load failed: %s\n", error.toRawUTF8());
        return false;
    }

    const clap_plugin_descriptor_t* const descriptor = clap.descriptor();
    const bool identity = descriptor != nullptr &&
                          juce::String(descriptor->id) == "com.bigtonyk.morphfx" &&
                          juce::String(descriptor->name) == "MorphFX" &&
                          clap.hasFeature("audio-effect") && clap.hasFeature("stereo");
    const uint32_t clapParameterCount = clap.parameterCount();

    std::unique_ptr<juce::AudioPluginInstance> vst = instantiate(formats, vst3Bundle, error);
    if (vst == nullptr)
    {
        std::printf("clap: VST3 reference failed to load: %s\n", error.toRawUTF8());
        return false;
    }
    MorphFXChecks::enableMainBuses(*vst);
    vst->prepareToPlay(kSampleRate, kBlockSize);

    // Parameter metadata: every CLAP parameter must name exactly one VST3 parameter and report
    // the same range, default and automation flag, with a unique, usable id. The count alone
    // cannot see a wrapper that exposes the right number of wrong controls.
    std::vector<juce::AudioProcessorParameter*> vstParameters;
    std::vector<juce::String> vstNames;
    for (auto* parameter : vst->getParameters())
    {
        vstParameters.push_back(parameter);
        vstNames.push_back(parameter->getName(64));
    }

    int metadataMismatches = 0;
    std::vector<clap_id> clapIds;
    const auto metadataFailure = [&metadataMismatches](const juce::String& message) {
        ++metadataMismatches;
        std::printf("clap: metadata mismatch: %s\n", message.toRawUTF8());
    };
    for (uint32_t index = 0; index < clapParameterCount; ++index)
    {
        clap_param_info_t info{};
        if (!clap.parameterInfo(index, info))
        {
            metadataFailure("parameter " + juce::String(index) + " has no info");
            continue;
        }
        if (std::find(clapIds.begin(), clapIds.end(), info.id) != clapIds.end())
        {
            metadataFailure("parameter " + juce::String(index) + " repeats id " +
                            juce::String(static_cast<juce::uint32>(info.id)));
        }
        clapIds.push_back(info.id);

        const juce::String clapName(info.name);
        int match = -1;
        int matches = 0;
        for (std::size_t candidate = 0; candidate < vstNames.size(); ++candidate)
        {
            if (vstNames[candidate] == clapName)
            {
                match = static_cast<int>(candidate);
                ++matches;
            }
        }
        if (matches != 1)
        {
            metadataFailure("parameter \"" + clapName + "\" matches " + juce::String(matches) +
                            " VST3 parameters by name");
            continue;
        }
        juce::AudioProcessorParameter* const vstParameter =
            vstParameters[static_cast<std::size_t>(match)];
        if (!(info.max_value > info.min_value))
        {
            metadataFailure("parameter \"" + clapName + "\" has an empty range");
            continue;
        }
        const double span = info.max_value - info.min_value;
        const double defaultNormalised = (info.default_value - info.min_value) / span;
        if (std::abs(defaultNormalised - vstParameter->getDefaultValue()) > 1.0e-4)
        {
            metadataFailure("parameter \"" + clapName + "\" default differs from VST3");
        }
        for (const double normalised : {0.0, 0.5, 1.0})
        {
            const double clapValue = info.min_value + normalised * span;
            juce::String clapText;
            if (!clap.parameterText(info.id, clapValue, clapText))
            {
                metadataFailure("parameter \"" + clapName + "\" has no text at " +
                                juce::String(normalised, 2));
                continue;
            }
            const juce::String vstText =
                vstParameter->getText(static_cast<float>(normalised), 64).trim();
            if (clapText.trim() != vstText)
            {
                metadataFailure("parameter \"" + clapName + "\" text at " +
                                juce::String(normalised, 2) + " is \"" + clapText.trim() +
                                "\", VST3 says \"" + vstText + "\"");
            }
        }
        const bool clapAutomatable = (info.flags & CLAP_PARAM_IS_AUTOMATABLE) != 0;
        if (clapAutomatable != vstParameter->isAutomatable())
        {
            metadataFailure("parameter \"" + clapName + "\" automation flag differs from VST3");
        }
        double current = 0.0;
        if (!clap.parameterValue(info.id, current) || current < info.min_value ||
            current > info.max_value)
        {
            metadataFailure("parameter \"" + clapName + "\" id does not read a value in range");
        }
    }
    const bool metadataMatches = metadataMismatches == 0;
    std::printf("clap: metadata=%s (%u params: ids, names, ranges, defaults, automation)\n",
                metadataMatches ? "ok" : "FAILED", clapParameterCount);

    prepareWetPatch(*vst);
    setSideParameter(*vst, 'a', MorphFX::ParameterId::DelayTimeAMs, 120.0f);
    setSideParameter(*vst, 'a', MorphFX::ParameterId::DelayTimeBMs, 180.0f);
    setSideParameter(*vst, 'b', MorphFX::ParameterId::DelayTimeAMs, 90.0f);
    setGlobalParameter(*vst, PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition),
                       "Morph Position", MorphFX::ParameterId::MorphPosition, 0.35f);

    juce::MemoryBlock hostState;
    vst->getStateInformation(hostState);
    const juce::MemoryBlock rawState = componentStateBytes(hostState);
    const bool loaded = rawState.getSize() > 0 && clap.loadState(rawState);
    juce::MemoryBlock clapState;
    const bool saved = clap.saveState(clapState);
    // The VST3 wrapper appends its own private bytes (Bypass) after the processor's XML
    // state; the plugin's state is the XML, so compare the parsed documents.
    auto rawXml = juce::AudioProcessor::getXmlFromBinary(rawState.getData(),
                                                         static_cast<int>(rawState.getSize()));
    auto clapXml = juce::AudioProcessor::getXmlFromBinary(clapState.getData(),
                                                          static_cast<int>(clapState.getSize()));
    const bool sameState = loaded && saved && rawXml != nullptr && clapXml != nullptr &&
                           rawXml->isEquivalentTo(clapXml.get(), true);

    constexpr int kClapBlocks = 32;
    constexpr int kClapFrames = kClapBlocks * kBlockSize;
    juce::AudioBuffer<float> input(2, kClapFrames);
    for (int channel = 0; channel < 2; ++channel)
    {
        const double frequency = channel == 0 ? 1000.0 : 1500.0;
        for (int frame = 0; frame < kClapFrames; ++frame)
        {
            const double phase = 2.0 * juce::MathConstants<double>::pi * frequency *
                                 static_cast<double>(frame) / kSampleRate;
            input.setSample(channel, frame, 0.1f * static_cast<float>(std::sin(phase)));
        }
    }
    addImpulse(input, 0);

    juce::AudioBuffer<float> vstOutput(2, kClapFrames);
    juce::AudioBuffer<float> vstBlock(2, kBlockSize);
    for (int block = 0; block < kClapBlocks; ++block)
    {
        const int offset = block * kBlockSize;
        for (int channel = 0; channel < 2; ++channel)
        {
            std::copy_n(input.getReadPointer(channel, offset), kBlockSize,
                        vstBlock.getWritePointer(channel));
        }
        juce::MidiBuffer midi;
        vst->processBlock(vstBlock, midi);
        for (int channel = 0; channel < 2; ++channel)
        {
            std::copy_n(vstBlock.getReadPointer(channel), kBlockSize,
                        vstOutput.getWritePointer(channel, offset));
        }
    }

    const bool activated = clap.activate(kSampleRate, kBlockSize);
    juce::AudioBuffer<float> clapOutput(2, kClapFrames);
    juce::AudioBuffer<float> clapInput(2, kBlockSize);
    juce::AudioBuffer<float> clapBlock;
    bool rendered = activated;
    for (int block = 0; block < kClapBlocks && rendered; ++block)
    {
        const int offset = block * kBlockSize;
        for (int channel = 0; channel < 2; ++channel)
        {
            std::copy_n(input.getReadPointer(channel, offset), kBlockSize,
                        clapInput.getWritePointer(channel));
        }
        rendered = clap.renderBlock(clapInput, clapBlock);
        if (rendered)
        {
            for (int channel = 0; channel < 2; ++channel)
            {
                std::copy_n(clapBlock.getReadPointer(channel), kBlockSize,
                            clapOutput.getWritePointer(channel, offset));
            }
        }
    }

    float maxDifference = 0.0f;
    double vstEnergy = 0.0;
    double clapEnergy = 0.0;
    if (rendered)
    {
        for (int channel = 0; channel < 2; ++channel)
        {
            for (int frame = 0; frame < kClapFrames; ++frame)
            {
                const float a = vstOutput.getSample(channel, frame);
                const float b = clapOutput.getSample(channel, frame);
                maxDifference = juce::jmax(maxDifference, std::abs(a - b));
                vstEnergy += static_cast<double>(a) * a;
                clapEnergy += static_cast<double>(b) * b;
            }
        }
    }
    const bool sameRender = rendered && maxDifference == 0.0f && vstEnergy > 0.0 &&
                            clapEnergy > 0.0;

    // The VST3 wrapper adds Bypass and Program to the processor's 116 parameters; the CLAP
    // wrapper exposes the processor's own list.
    std::printf("clap: id=\"%s\" name=\"%s\" identity=%d params=%u state=%s (%d/%d bytes) "
                "render=%s maxdiff=%.9f energy %.6f/%.6f\n",
                descriptor != nullptr ? descriptor->id : "",
                descriptor != nullptr ? descriptor->name : "", identity ? 1 : 0,
                clapParameterCount, sameState ? "equal" : "FAILED",
                static_cast<int>(rawState.getSize()), static_cast<int>(clapState.getSize()),
                sameRender ? "match" : "FAILED", static_cast<double>(maxDifference), vstEnergy,
                clapEnergy);
    vst->releaseResources();
    return identity && clapParameterCount == 116 && metadataMatches && sameState && sameRender;
}

/// The echo's arrival: the 4 ms window with the most energy between `earliestMs` and
/// `latestMs` after `impulseFrame`, reported at its centre. A delay that is falling is heard
/// at the moment its read pointer sweeps past the impulse, not at the delay it started from.
double echoArrivalMs(const juce::AudioBuffer<float>& audio, int impulseFrame, double earliestMs,
                     double latestMs)
{
    constexpr int kWindow = 192;  // 4 ms at 48 kHz
    const int first = impulseFrame + static_cast<int>(earliestMs * 48.0);
    const int last = impulseFrame + static_cast<int>(latestMs * 48.0);
    double best = 0.0;
    int bestStart = first;
    for (int start = first;
         start + kWindow <= last && start + kWindow <= audio.getNumSamples();
         start += 48)
    {
        const double energy = energyIn(audio, start, kWindow);
        if (energy > best)
        {
            best = energy;
            bestStart = start;
        }
    }
    const double fromImpulse = static_cast<double>(bestStart - impulseFrame) + kWindow / 2.0;
    return 1000.0 * fromImpulse / kSampleRate;
}

/// All echo peaks above 0.2% of the loudest energy between two times after the impulse, in
/// order (amplitude about 4.5% under). A 4 ms energy window and a 25 ms separation keep one
/// echo from counting twice.
std::vector<double> echoPeakTimesMs(const juce::AudioBuffer<float>& audio, int impulseFrame,
                                    double earliestMs, double latestMs)
{
    constexpr int kWindow = 192;
    constexpr int kHop = 48;
    constexpr double kSeparationMs = 25.0;
    const int first = impulseFrame + static_cast<int>(earliestMs * 48.0);
    const int last = impulseFrame + static_cast<int>(latestMs * 48.0);
    struct Candidate
    {
        double timeMs;
        double energy;
    };
    std::vector<Candidate> candidates;
    double loudest = 0.0;
    for (int start = first;
         start + kWindow <= last && start + kWindow <= audio.getNumSamples(); start += kHop)
    {
        const double energy = energyIn(audio, start, kWindow);
        const double timeMs =
            1000.0 * (static_cast<double>(start - impulseFrame) + kWindow / 2.0) /
            kSampleRate;
        candidates.push_back({timeMs, energy});
        loudest = std::max(loudest, energy);
    }
    std::vector<Candidate> kept;
    if (loudest <= 0.0)
    {
        return {};
    }
    std::vector<Candidate> ordered = candidates;
    std::sort(ordered.begin(), ordered.end(), [](const Candidate& a, const Candidate& b) {
        return a.energy > b.energy;
    });
    for (const Candidate& candidate : ordered)
    {
        if (candidate.energy < 0.002 * loudest)
        {
            continue;
        }
        bool clear = true;
        for (const Candidate& accepted : kept)
        {
            if (std::abs(candidate.timeMs - accepted.timeMs) < kSeparationMs)
            {
                clear = false;
                break;
            }
        }
        if (clear)
        {
            kept.push_back(candidate);
        }
    }
    std::sort(kept.begin(), kept.end(), [](const Candidate& a, const Candidate& b) {
        return a.timeMs < b.timeMs;
    });
    std::vector<double> times;
    for (const Candidate& peak : kept)
    {
        times.push_back(peak.timeMs);
    }
    return times;
}

/// A playhead the check can move, the way a host moves one: the tempo is what the adapter
/// reads, and a project time travels with it, because JUCE's VST3 host asserts one is there
/// and every DAW supplies one. `ppq` is set only where a musical position is the point;
/// unset, the adapter has no position to give the sequencer and its sample clock runs.
class TempoPlayHead final : public juce::AudioPlayHead
{
public:
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setBpm(bpm);
        info.setTimeInSamples(timeInSamples);
        info.setIsPlaying(true);
        if (ppq.hasValue())
        {
            info.setPpqPosition(*ppq);
        }
        return info;
    }

    double bpm = 65.0;
    juce::int64 timeInSamples = 0;
    juce::Optional<double> ppq;
};

} // namespace

int main(int argc, char** argv)
{
    // Unbuffered: if a check crashes, the lines before it are still worth reading.
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    const juce::ScopedJuceInitialiser_GUI juceInit;

    if (argc < 2)
    {
        std::printf("usage: MorphFXHostCheck <path to MorphFX.vst3> [path to MorphFX.clap]\n");
        return 2;
    }

    const juce::File bundle{juce::String::fromUTF8(argv[1])};
    const juce::File clapFile = argc >= 3 ? juce::File{juce::String::fromUTF8(argv[2])}
                                         : juce::File{};
    if (!bundle.exists())
    {
        std::printf("bundle not found: %s\n", bundle.getFullPathName().toRawUTF8());
        return 2;
    }

    juce::AudioPluginFormatManager formats;
    formats.addDefaultFormats();

    juce::String error;
    std::unique_ptr<juce::AudioPluginInstance> plugin =
        instantiate(formats, bundle, error);
    if (plugin == nullptr)
    {
        std::printf("LOAD FAILED: %s\n", error.toRawUTF8());
        return 1;
    }
    std::printf("load: ok\n");

    MorphFXChecks::enableMainBuses(*plugin);
    plugin->prepareToPlay(kSampleRate, kBlockSize);
    // The single controls: Position, Curve, Curve Type, Duration and Beats, the preview and
    // the tap tempo, the sequencer's ten (3.3), the two freeze switches (4.1), the ducking
    // depth (4.2), the two mute switches (4.6), the LFO's division (4.3), the wet tilt (7.1),
    // the tempo source (M3), echo swing (13.1), tape stop (14.1) and the echo rhythm gate's
    // ten (16.1) - 37. Then 20 program parameters twice (the routing mode is
    // 4.4's, the trim 4.5's and the tap division 9.2's) and the 13 Modern ids twice (Phase 4
    // S1's damping, S2's tap, S5a's filter type, S5b's four reverb ids and S6's two pitch
    // ids), the drift autopilot's two controls (12.2), plus the wrapper's Bypass and Program.
    // A Modern id is exposed to the host like any other A/B parameter; only the editor and the
    // preset document keep it out of the Classic surface. The beat length, the curve family,
    // the preview and the tap tempo are added once rather than per end: one says how long a
    // glide takes, one shapes a transition, one says which end sounds, and one is the tempo the
    // echoes resolve at.
    constexpr int kExpectedParameterCount = 118;
    const int parameterCount = plugin->getParameters().size();
    const bool parameterCountMatches = parameterCount == kExpectedParameterCount;
    std::printf("parameters: %d (expected %d)%s\n", parameterCount, kExpectedParameterCount,
                parameterCountMatches ? "" : " MISMATCH");
    // Read here, before anything has engaged the shifter: an untouched patch reports nothing.
    const int idleLatency = plugin->getLatencySamples();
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
        {18, "Envelope Destination", "None"}, {19, "Envelope Amount", "0.00"},
        {20, "Damping A", "20000.00"},          {21, "Damping B", "20000.00"},
        {22, "Tap Delay", "250.00"},            {23, "Tap Head", "80.00"},
        {24, "Tap Feedback", "0.00"},           {25, "Tap Level", "0.00"},
        {26, "Filter Type", "Low-pass"},
        {27, "Reverb Decay", "2.00"},           {28, "Reverb Damping", "20000.00"},
        {29, "Reverb Width", "1.00"},           {30, "Reverb Level", "0.00"},
        {31, "Pitch", "0.00"},                 {32, "Pitch Level", "0.00"},
        {50, "Routing Mode", "Stereo"}, {51, "End Trim", "0.00"},
        {63, "Loop Colour", "Clean"},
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
            if (text != expected.defaultText ||
                (expected.id == 63 && parameter->getDefaultValue() != 0.0f))
            {
                newParametersComplete = false;
            }
        }
    }
    std::printf("new parameters: 23 core ids -> 46 host, A defaults \"%s\", B defaults \"%s\"%s\n",
                newDefaultsA.toRawUTF8(), newDefaultsB.toRawUTF8(),
                newParametersComplete ? "" : " MISMATCH");
    // The pair's output trim (6.2) is a pair control like the duck: one id in the host's list,
    // named once and defaulting to unity. The level fact is measured further down, where the
    // patch renders; this is the entry a host automates.
    bool outputTrimEntry = false;
    if (auto* const trimEntry = findParameter(
            *plugin, PluginProcessor::parameterId(MorphFX::ParameterId::OutputTrim),
            "Output Trim"))
    {
        outputTrimEntry = trimEntry->getText(trimEntry->getDefaultValue(), 32) == "0.00";
    }
    // The wet return's tone tilt (7.1) is a pair control like the trim: one id, named once and
    // flat by default. The sound fact is measured further down; this is the entry a host
    // automates.
    bool wetTiltEntry = false;
    if (auto* const tiltEntry =
            findParameter(*plugin, PluginProcessor::parameterId(MorphFX::ParameterId::WetTilt),
                          "Wet Tilt"))
    {
        wetTiltEntry = tiltEntry->getText(tiltEntry->getDefaultValue(), 32) == "0.00";
    }
    // The drift autopilot's two controls (12.2) are pair controls: each appears once in the
    // host's list, zero depth by default and the default speed of 0.2 Hz.
    bool driftEntries = false;
    if (auto* const depthEntry =
            findParameter(*plugin, "64", "Drift Depth");
        depthEntry != nullptr)
    {
        if (auto* const speedEntry = findParameter(*plugin, "65", "Drift Speed"))
        {
            driftEntries =
                depthEntry->getText(depthEntry->getDefaultValue(), 32) == "0.00" &&
                speedEntry->getText(speedEntry->getDefaultValue(), 32) == "0.20";
        }
    }
    // Echo swing (13.1) is one pair control: id 66, named once and straight by default.
    bool echoSwingEntries = false;
    if (auto* const swingEntry = findParameter(*plugin, "66", "Echo Swing"))
    {
        echoSwingEntries = swingEntry->getText(swingEntry->getDefaultValue(), 32) == "0.00";
    }
    // Tape stop (14.1) is one pair control: id 67, named once and released by default.
    bool tapeStopEntries = false;
    if (auto* const tapeEntry = findParameter(*plugin, "67", "Tape Stop"))
    {
        tapeStopEntries = tapeEntry->getText(tapeEntry->getDefaultValue(), 32) == "0.00";
    }
    // The echo rhythm gate (16.1) is ten pair controls: switch 68, division 69 and the eight
    // gate steps 70 to 77. Their names and words are what a host lists.
    const auto defaultText = [&plugin](const char* id, const char* name) {
        auto* const parameter = findParameter(*plugin, id, name);
        return parameter != nullptr
                   ? parameter->getText(parameter->getDefaultValue(), 32)
                   : juce::String();
    };
    const bool echoGateEntries = defaultText("68", "Echo Gate On") == "Off" &&
                                 defaultText("69", "Echo Gate Step") == "1/8" &&
                                 defaultText("70", "Gate Step 1") == "On" &&
                                 defaultText("71", "Gate Step 2") == "Off";
    // The reverse amounts (17.1) are two pair controls beside the gate: each appears once by
    // id and name, defaults to 0.00, and a host write reads back.
    const bool reverseEntries = defaultText("78", "Reverse A") == "0.00" &&
                                defaultText("79", "Reverse B") == "0.00";
    bool reverseWorks = false;
    if (auto* const reverseA = findParameter(*plugin, "78", "Reverse A"))
    {
        if (auto* const reverseB = findParameter(*plugin, "79", "Reverse B"))
        {
            reverseA->setValueNotifyingHost(0.75f);
            reverseB->setValueNotifyingHost(0.25f);
            reverseWorks = std::abs(reverseA->getValue() - 0.75f) < 1.0e-4f &&
                           std::abs(reverseB->getValue() - 0.25f) < 1.0e-4f;
            reverseA->setValueNotifyingHost(0.0f);
            reverseB->setValueNotifyingHost(0.0f);
        }
    }
    std::printf("reverse echo: entries %s, host write readback %s\n",
                reverseEntries ? "ok" : "FAILED", reverseWorks ? "ok" : "FAILED");

    // The LFO's division (4.3) is a pair control, so the host's list holds one of it: the
    // value column names the choice, and a value set from the host reads back as its name.
    bool lfoDivisionWorks = false;
    if (auto* const division =
            findParameter(*plugin,
                          PluginProcessor::parameterId(MorphFX::ParameterId::LfoDivision),
                          "LFO Division"))
    {
        const juce::String asRate = division->getText(division->getDefaultValue(), 32);
        const float quarter =
            MorphFX::normaliseParameter(MorphFX::ParameterId::LfoDivision, 3.0f);
        division->setValueNotifyingHost(quarter);
        const juce::String asQuarter = division->getText(quarter, 32);
        lfoDivisionWorks = asRate == "Rate" && asQuarter == "1/4";
        std::printf("lfo division: default \"%s\", set \"%s\"\n", asRate.toRawUTF8(),
                    asQuarter.toRawUTF8());
        // Put the choice back: the division is the session's, so it survives in the plugin,
        // and the checks below measure patches whose LFO runs at the Hz control. A division
        // left set would move their sound and the goldens they compare against.
        division->setValueNotifyingHost(division->getDefaultValue());
    }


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

    // The envelope destination is a chooser in the editor, so the parameter has to speak the
    // same language: a host shows and stores its text, and "6.00" would put a number where
    // the chooser shows a word. Both directions are exercised, because a formatter with no
    // parser shows text that cannot be typed back in - the rule the cutoff's typed-text case
    // follows above.
    bool destinationTextWorks = false;
    if (auto* const destination = findParameter(*plugin, "a18", "A: Envelope Destination"))
    {
        const float normalised = MorphFX::normaliseParameter(
            MorphFX::ParameterId::EnvelopeDestination, 6.0f);
        const juce::String text = destination->getText(normalised, 32);
        const float typed = destination->getValueForText("Filter Cutoff");
        destinationTextWorks =
            text == "Filter Cutoff" && std::abs(typed - normalised) < 1.0e-4f;
        std::printf("destination text: \"Filter Cutoff\" at %.4f -> \"%s\", typed back ->"
                    " %.4f%s\n",
                    static_cast<double>(normalised), text.toRawUTF8(),
                    static_cast<double>(typed), destinationTextWorks ? "" : " MISMATCH");
    }
    else
    {
        std::printf("destination text: A: Envelope Destination not found\n");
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

    // Mix: 0 is the input untouched, 1 is the wet path this engine had before the
    // parameter existed, and the morph interpolates because Mix is an ordinary program
    // parameter. Each render settles for four blocks first, so the 20 ms mix ramp and
    // the 30 ms position ramp are out of the way.
    auto* const mixA = findParameter(*plugin, "a12", "A: Mix");
    auto* const mixB = findParameter(*plugin, "b12", "B: Mix");
    auto* const mixPosition = findParameter(*plugin, "9", "Morph Position");

    // One measurement path for both mix blocks. A 512-sample block holds 10 2/3 cycles of
    // the 1 kHz tone, so a window's energy depends on where in the cycle it starts (about
    // 0.2% between offsets). Three blocks are a whole number of cycles, so every settle
    // ends and every twelve-block window begins on a block index divisible by three.
    struct Energies
    {
        float out = 0.0f;
        float diff = 0.0f;
    };
    int renderBlock = 0;
    const auto processBlocks = [&](int count) {
        for (int i = 0; i < count; ++i)
        {
            buffer.makeCopyOf(input);
            plugin->processBlock(buffer, midi);
            ++renderBlock;
        }
    };
    const auto measure = [&]() {
        while (renderBlock % 3 != 0)
        {
            processBlocks(1);
        }
        Energies energies;
        for (int block = 0; block < 12; ++block)
        {
            buffer.makeCopyOf(input);
            plugin->processBlock(buffer, midi);
            ++renderBlock;
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            {
                for (int frame = 0; frame < kBlockSize; ++frame)
                {
                    const float out = buffer.getSample(channel, frame);
                    energies.out += out * out;
                    const float delta = out - input.getSample(channel, frame);
                    energies.diff += delta * delta;
                }
            }
        }
        return energies;
    };
    // Settle, then measure. `settleBlocks` is the caller's: 33 for the mix block, 80 for
    // the sweep, past B's 500 ms delay and its feedback tail.
    const auto settleAndMeasure = [&](int settleBlocks) {
        while (renderBlock % 3 != 0)
        {
            processBlocks(1);
        }
        processBlocks(settleBlocks);
        return measure();
    };
    const auto render = [&](float a, float b, float morph, int settleBlocks) {
        mixA->setValueNotifyingHost(MorphFX::normaliseParameter(MorphFX::ParameterId::Mix, a));
        mixB->setValueNotifyingHost(MorphFX::normaliseParameter(MorphFX::ParameterId::Mix, b));
        mixPosition->setValueNotifyingHost(morph);
        return settleAndMeasure(settleBlocks);
    };
    // Twelve blocks of output kept as samples. A steady 1 kHz tone has the same energy
    // wherever a delay places it, so a delay that moves is only visible in the samples.
    const auto captureWindow = [&](std::vector<float>& into) {
        auto& output = buffer;
        while (renderBlock % 3 != 0)
        {
            processBlocks(1);
        }
        into.assign(static_cast<std::size_t>(12 * kBlockSize * output.getNumChannels()), 0.0f);
        std::size_t at = 0;
        for (int block = 0; block < 12; ++block)
        {
            output.makeCopyOf(input);
            plugin->processBlock(output, midi);
            ++renderBlock;
            for (int channel = 0; channel < output.getNumChannels(); ++channel)
            {
                const float* const samples = output.getReadPointer(channel);
                for (int frame = 0; frame < kBlockSize; ++frame)
                {
                    into[at++] = samples[frame];
                }
            }
        }
    };
    // A contiguous stream of one channel, for measurements that need consecutive samples
    // rather than aligned windows.
    const auto captureStream = [&](std::vector<float>& into, int blocks) {
        into.assign(static_cast<std::size_t>(blocks) * kBlockSize, 0.0f);
        std::size_t at = 0;
        for (int block = 0; block < blocks; ++block)
        {
            buffer.makeCopyOf(input);
            plugin->processBlock(buffer, midi);
            ++renderBlock;
            const float* const samples = buffer.getReadPointer(0);
            for (int frame = 0; frame < kBlockSize; ++frame)
            {
                into[at++] = samples[frame];
            }
        }
    };
    // How different the signal is from itself `lag` samples later, relative to its own
    // energy: 0 when the signal repeats exactly at that lag.
    const auto lagDifference = [](const std::vector<float>& samples, std::size_t lag,
                                  std::size_t from, std::size_t count) {
        if (from + count + lag > samples.size())
        {
            return 1.0f;
        }
        double base = 0.0;
        double delta = 0.0;
        for (std::size_t i = from; i < from + count; ++i)
        {
            base += static_cast<double>(samples[i]) * samples[i];
            const double diff = static_cast<double>(samples[i + lag]) - samples[i];
            delta += diff * diff;
        }
        return base > 0.0 ? static_cast<float>(delta / base) : 0.0f;
    };
    // Difference energy relative to the reference window: 0 for identical samples.
    const auto waveformDifference = [](const std::vector<float>& reference,
                                       const std::vector<float>& other) {
        if (reference.size() != other.size() || reference.empty())
        {
            return 1.0f;
        }
        double base = 0.0;
        double delta = 0.0;
        for (std::size_t i = 0; i < reference.size(); ++i)
        {
            base += static_cast<double>(reference[i]) * reference[i];
            const double diff = static_cast<double>(other[i]) - reference[i];
            delta += diff * diff;
        }
        return base > 0.0 ? static_cast<float>(delta / base) : 0.0f;
    };

    // Both mix blocks need the same still patch. B's default LFO depth would modulate the
    // delay, and the default 0.35 feedback still held about 9% of the previous position's
    // tone after 853 ms, which read as a mix of 0.91 where 1.0 belonged. With neither, the
    // patch settles in one delay time and the window measures the mix alone; 80 blocks is
    // 853 ms, past B's 500 ms delay.
    constexpr int kSettleBlocks = 80;
    if (auto* const depthA = findParameter(*plugin, "a6", "A: LFO Depth"))
    {
        depthA->setValueNotifyingHost(
            MorphFX::normaliseParameter(MorphFX::ParameterId::LfoDepthMs, 0.0f));
    }
    if (auto* const depthB = findParameter(*plugin, "b6", "B: LFO Depth"))
    {
        depthB->setValueNotifyingHost(
            MorphFX::normaliseParameter(MorphFX::ParameterId::LfoDepthMs, 0.0f));
    }
    const char* const feedbackIds[] = {"a2", "a3", "a4", "b2", "b3", "b4"};
    const char* const feedbackNames[] = {"A: Feedback A", "A: Feedback B", "A: Cross Feedback",
                                         "B: Feedback A", "B: Feedback B", "B: Cross Feedback"};
    for (int i = 0; i < 6; ++i)
    {
        if (auto* const feedback = findParameter(*plugin, feedbackIds[i], feedbackNames[i]))
        {
            feedback->setValueNotifyingHost(
                MorphFX::normaliseParameter(MorphFX::ParameterId::FeedbackA, 0.0f));
        }
    }

    // Both blocks compare against a wet render of the same patch, so the only error left
    // is the 0.2% window-to-window difference the alignment above cannot remove; 0.5% is
    // twenty times the headroom under that, and the measured error is 0.00%.
    constexpr float kMixTolerance = 5.0e-3f;

    bool mixPathWorks = false;
    if (mixA != nullptr && mixB != nullptr && mixPosition != nullptr)
    {
        const Energies baseline = settleAndMeasure(kSettleBlocks);
        const Energies wet = render(1.0f, 1.0f, 0.0f, kSettleBlocks);
        const Energies wetHalf = render(1.0f, 1.0f, 0.5f, kSettleBlocks);
        const Energies half = render(0.0f, 1.0f, 0.5f, kSettleBlocks);
        const Energies constLaw = render(0.5f, 0.5f, 0.5f, kSettleBlocks);
        const Energies dry = render(0.0f, 0.0f, 0.0f, kSettleBlocks);

        // Fixed ends: these three test the path, not the interpolation. An interpolator
        // broken to always return one end would still pass all of them.
        const bool mixIsDry = dry.diff <= 1.0e-4f * (dry.out + 1.0f);
        const bool mixIsWet = std::abs(wet.out - baseline.out) <= 1.0e-5f * baseline.out &&
                              std::abs(wet.diff - baseline.diff) <= 1.0e-5f * baseline.diff;
        const float expectedHalf = 0.25f * wetHalf.diff;
        const bool mixLawAtMidPosition =
            wetHalf.diff > 1.0f && std::abs(constLaw.diff - expectedHalf) <= kMixTolerance * expectedHalf;
        // The interpolation assertion: A at 0, B at 1, halfway must be a quarter of the wet
        // difference energy.
        const bool mixInterpolates = wetHalf.diff > 1.0f &&
                                     std::abs(half.diff - expectedHalf) < kMixTolerance * expectedHalf;
        mixPathWorks = mixIsDry && mixIsWet && mixLawAtMidPosition && mixInterpolates;
        std::printf("mix: dry=%.6f wet=%.6f (untouched %.6f) half=%.6f (expected %.6f)"
                    " const_law=%.6f%s\n",
                    dry.diff, wet.out, baseline.out, half.diff, expectedHalf, constLaw.diff,
                    mixPathWorks ? "" : " MISMATCH");

        // Leave the patch wet at A for the checks that follow.
        mixA->setValueNotifyingHost(1.0f);
        mixB->setValueNotifyingHost(1.0f);
        mixPosition->setValueNotifyingHost(0.0f);
    }
    else
    {
        std::printf("mix: A: Mix, B: Mix or Morph Position not found\n");
    }

    // The appended ids have to interpolate A/B through the host, not only in the core's
    // own interpolation test. This sweeps the morph position with A's Mix at 0 and B's at
    // 1, then rides the position to the middle while automating A's Mix to 0.75 mid-ride:
    // at that moment the applied mix has to be that automated value interpolated against
    // B at the position reached - 0.875 - not either end and not the pre-automation 0.
    bool mixMorphWorks = false;
    if (mixA != nullptr && mixB != nullptr && mixPosition != nullptr)
    {
        // LFO depth is already zero at both ends from the mix block above. No feedback
        // either: with B's 0.35 loop gain the tail of the previous position's
        // audio is still 9% of the signal after 853 ms of settle, which read as a mix of
        // 0.91 instead of 1.0 at the B end. A non-recursive patch settles in one delay
        // time and the window then measures the mix alone.
        // A shorter settle left the delay line reading the previous position's audio,
        // which showed up as a mix of 0.60 instead of 0.56 at position 0.75.
        bool sweepOk = true;
        float worstError = 0.0f;
        juce::String ratios;
        for (const float morph : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
        {
            const Energies mixed = render(0.0f, 1.0f, morph, kSettleBlocks);
            // Wet at the same position, rendered rather than assumed: the morph moves every
            // other parameter too, so the wet signal is not the same at 0 and 1.
            const Energies wetAt = render(1.0f, 1.0f, morph, kSettleBlocks);
            const float expected = morph * morph * wetAt.diff;
            const float sweepError = std::abs(mixed.diff - expected);
            ratios << (ratios.isEmpty() ? "" : "/")
                   << juce::String(wetAt.diff > 0.0f ? mixed.diff / wetAt.diff : 0.0f, 4);
            if (wetAt.diff > 1.0f)
            {
                worstError = std::max(worstError, sweepError / wetAt.diff);
            }
            sweepOk = sweepOk && wetAt.diff > 1.0f && sweepError <= kMixTolerance * expected + 1.0e-4f;
        }
        sweepOk = sweepOk && worstError <= kMixTolerance;

        // Ride to the middle in host writes, changing A's Mix halfway through: this is
        // automation of an appended id arriving while the morph is in motion.
        mixA->setValueNotifyingHost(0.0f);
        mixB->setValueNotifyingHost(1.0f);
        for (int step = 0; step <= 10; ++step)
        {
            mixPosition->setValueNotifyingHost(static_cast<float>(step) * 0.05f);
            if (step == 5)
            {
                mixA->setValueNotifyingHost(
                    MorphFX::normaliseParameter(MorphFX::ParameterId::Mix, 0.75f));
            }
            processBlocks(2);
        }
        const Energies automated = settleAndMeasure(kSettleBlocks);
        const Energies wetHalf = render(1.0f, 1.0f, 0.5f, kSettleBlocks);

        // A at 0.75, B at 1, position 0.5 -> 0.875 of the travel. This is the stop that tells
        // interpolating the A/B values apart from following the position, which alone would
        // sit at 0.5 here - a 3x error, well outside the tolerance.
        constexpr float kAutomatedMix = 0.875f;
        const float expectedAutomated = kAutomatedMix * kAutomatedMix * wetHalf.diff;
        const bool automationOk =
            wetHalf.diff > 1.0f &&
            std::abs(automated.diff - expectedAutomated) <= kMixTolerance * expectedAutomated;
        mixMorphWorks = sweepOk && automationOk;
        // The four ratios are the measured travel against position squared, then the ride.
        std::printf("mix morph: sweep=%s ratios=%s (p^2) worst_error=%.2f%% automation=%.6f"
                    " (expected %.6f)%s\n",
                    sweepOk ? "ok" : "FAILED", ratios.toRawUTF8(), worstError * 100.0f,
                    automated.diff, expectedAutomated, mixMorphWorks ? "" : " MISMATCH");

        // Leave the patch wet at A for the checks that follow.
        mixA->setValueNotifyingHost(1.0f);
        mixB->setValueNotifyingHost(1.0f);
        mixPosition->setValueNotifyingHost(0.0f);
    }
    else
    {
        std::printf("mix morph: A: Mix, B: Mix or Morph Position not found\n");
    }

    // The Classic surface splits the effect into a modulation portion (path A, the delay the
    // LFO moves) and an echo portion (path B, unmodulated). Each level is a gain on what its
    // path puts into the output: 1 leaves the render untouched, 0 removes that path, and
    // neither changes what the path feeds back.
    bool pathLevelsWork = false;
    juce::AudioProcessorParameter* const modFxA = findParameter(*plugin, "a13", "A: Mod FX");
    juce::AudioProcessorParameter* const echoFxA = findParameter(*plugin, "a14", "A: Echo FX");
    juce::AudioProcessorParameter* const modFxB = findParameter(*plugin, "b13", "B: Mod FX");
    juce::AudioProcessorParameter* const echoFxB = findParameter(*plugin, "b14", "B: Echo FX");
    if (mixA != nullptr && mixB != nullptr && mixPosition != nullptr && modFxA != nullptr &&
        echoFxA != nullptr && modFxB != nullptr && echoFxB != nullptr)
    {
        // Per-end levels: the cases below hold both ends equal so the morph cannot be what
        // moves a level, and the sweeps put them at opposite ends to measure the morph.
        const auto renderEnds = [&](float modA, float modB, float echoA, float echoB,
                                    float morph) {
            mixA->setValueNotifyingHost(1.0f);
            mixB->setValueNotifyingHost(1.0f);
            modFxA->setValueNotifyingHost(
                MorphFX::normaliseParameter(MorphFX::ParameterId::ModFxLevel, modA));
            modFxB->setValueNotifyingHost(
                MorphFX::normaliseParameter(MorphFX::ParameterId::ModFxLevel, modB));
            echoFxA->setValueNotifyingHost(
                MorphFX::normaliseParameter(MorphFX::ParameterId::EchoFxLevel, echoA));
            echoFxB->setValueNotifyingHost(
                MorphFX::normaliseParameter(MorphFX::ParameterId::EchoFxLevel, echoB));
            mixPosition->setValueNotifyingHost(morph);
            return settleAndMeasure(kSettleBlocks);
        };
        const auto renderLevels = [&](float mod, float echo, float morph) {
            return renderEnds(mod, mod, echo, echo, morph);
        };

        // The mix sweep left both levels at their default, so this is the untouched render
        // the unity case has to reproduce.
        const Energies untouched = settleAndMeasure(kSettleBlocks);
        const Energies unityAtA = renderLevels(1.0f, 1.0f, 0.0f);
        const Energies modOffAtA = renderLevels(0.0f, 1.0f, 0.0f);
        const Energies echoOffAtA = renderLevels(1.0f, 0.0f, 0.0f);
        const Energies unityAtB = renderLevels(1.0f, 1.0f, 1.0f);
        const Energies echoOffAtB = renderLevels(1.0f, 0.0f, 1.0f);
        const Energies modOffAtB = renderLevels(0.0f, 1.0f, 1.0f);

        const bool unityIsUnchanged =
            std::abs(unityAtA.out - untouched.out) <= 1.0e-5f * untouched.out &&
            std::abs(unityAtA.diff - untouched.diff) <= 1.0e-5f * untouched.diff;
        const bool modPathSilences = modOffAtA.out <= 1.0e-6f;
        const bool echoPathSilences = echoOffAtB.out <= 1.0e-6f;
        // Each level belongs to its own path: muting the path that carries nothing at this
        // end has to change nothing. A level wired to both paths, or applied after the
        // crossfade, fails here even though it silences the right end.
        const bool levelsArePerPath =
            std::abs(echoOffAtA.out - unityAtA.out) <= 1.0e-5f * unityAtA.out &&
            std::abs(modOffAtB.out - unityAtB.out) <= 1.0e-5f * unityAtB.out;

        // Ids 13/14 interpolate through the morph like every other parameter, and the cases
        // above inherit that rather than measuring it. One sweep per level measures it: the
        // level runs 1 -> 0 across the morph with the other path muted, so the output is one
        // path's signal scaled by that level alone. Against a reference where the same level
        // is unity at both ends, the energy ratio is the square of the interpolated level -
        // energy, not amplitude - so 1 - p and p arrive squared. At the stop where the
        // crossfade has already removed the swept path there is no reference energy to divide
        // by, so the ratio is printed as "-" and not asserted.
        const auto ratio = [](const Energies& at, const Energies& ref) {
            return ref.out > 0.0f ? at.out / ref.out : 0.0f;
        };
        const auto matches = [](float measured, float expected) {
            return std::abs(measured - expected) <= kMixTolerance * expected + 1.0e-4f;
        };
        const auto appendRatio = [](juce::String& list, bool heard, float value) {
            list << (list.isEmpty() ? "" : "/")
                 << (heard ? juce::String(value, 4) : juce::String("-"));
        };
        bool levelSweepOk = true;
        juce::String modRatios;
        juce::String echoRatios;
        // 0.4 sits off the quarter grid on purpose: a law that passes through 0, 0.25, 0.5,
        // 0.75 and 1 can still kink between them, and only an off-grid stop sees it.
        for (const float morph : {0.0f, 0.25f, 0.4f, 0.5f, 0.75f, 1.0f})
        {
            // Mod FX: A at 1, B at 0 -> 1 - p, heard through path A with echo muted.
            const Energies modRef = renderEnds(1.0f, 1.0f, 0.0f, 0.0f, morph);
            const Energies modAt = renderEnds(1.0f, 0.0f, 0.0f, 0.0f, morph);
            // Echo FX: A at 0, B at 1 -> p, heard through path B with mod muted.
            const Energies echoRef = renderEnds(0.0f, 0.0f, 1.0f, 1.0f, morph);
            const Energies echoAt = renderEnds(0.0f, 0.0f, 0.0f, 1.0f, morph);

            const bool modHeard = modRef.out > 1.0f;
            const bool echoHeard = echoRef.out > 1.0f;
            const float modRatio = ratio(modAt, modRef);
            const float echoRatio = ratio(echoAt, echoRef);
            appendRatio(modRatios, modHeard, modRatio);
            appendRatio(echoRatios, echoHeard, echoRatio);
            levelSweepOk = levelSweepOk &&
                           (!modHeard || matches(modRatio, (1.0f - morph) * (1.0f - morph))) &&
                           (!echoHeard || matches(echoRatio, morph * morph));
        }

        // The sweep cannot reach a zero level with that path still audible: a level reaching 0
        // does so at the morph end where its path's crossfade weight is 0. Swapping the ends
        // moves the zero to the near end, so the path is at full weight while the interpolated
        // level is 0 and the output has to be silent.
        const Energies modZeroAtFull = renderEnds(0.0f, 1.0f, 1.0f, 1.0f, 0.0f);
        const Energies echoZeroAtFull = renderEnds(1.0f, 1.0f, 1.0f, 0.0f, 1.0f);
        const bool interpolatedZeroSilences =
            modZeroAtFull.out <= 1.0e-6f && echoZeroAtFull.out <= 1.0e-6f;

        pathLevelsWork = unityIsUnchanged && modPathSilences && echoPathSilences &&
                         levelsArePerPath && levelSweepOk && interpolatedZeroSilences;
        std::printf("levels: unity=%.6f (untouched %.6f) mod_zero=%.6f echo_zero=%.6f"
                    " other_end=%.6f/%.6f%s\n",
                    unityAtA.out, untouched.out, modOffAtA.out, echoOffAtB.out,
                    echoOffAtA.out, modOffAtB.out, pathLevelsWork ? "" : " MISMATCH");
        std::printf("levels morph: mod=%s ((1-p)^2) echo=%s (p^2) zero_at_full=%.6f/%.6f%s\n",
                    modRatios.toRawUTF8(), echoRatios.toRawUTF8(), modZeroAtFull.out,
                    echoZeroAtFull.out, pathLevelsWork ? "" : " MISMATCH");

        // Leave both paths at unity for the checks that follow.
        modFxA->setValueNotifyingHost(1.0f);
        modFxB->setValueNotifyingHost(1.0f);
        echoFxA->setValueNotifyingHost(1.0f);
        echoFxB->setValueNotifyingHost(1.0f);
        mixPosition->setValueNotifyingHost(0.0f);
    }
    else
    {
        std::printf("levels: Mod FX or Echo FX not found\n");
    }

    // The second LFO is the echo path's modulation: it moves path B's delay and nothing on
    // path A. Energies cannot see that - the test tone is periodic, so a delay that only
    // shifts it keeps its energy - so this case compares output samples instead.
    bool secondLfoWorks = false;
    juce::AudioProcessorParameter* const depth2A = findParameter(*plugin, "a17", "A: LFO 2 Depth");
    juce::AudioProcessorParameter* const depth2B = findParameter(*plugin, "b17", "B: LFO 2 Depth");
    juce::AudioProcessorParameter* const rate2A = findParameter(*plugin, "a16", "A: LFO 2 Rate");
    juce::AudioProcessorParameter* const rate2B = findParameter(*plugin, "b16", "B: LFO 2 Rate");
    if (mixA != nullptr && mixB != nullptr && mixPosition != nullptr && modFxA != nullptr &&
        modFxB != nullptr && echoFxA != nullptr && echoFxB != nullptr && depth2A != nullptr &&
        depth2B != nullptr && rate2A != nullptr && rate2B != nullptr)
    {
        // Both ends the same, so the morph cannot be what changes the second LFO.
        const auto setSecondLfo = [&](float depthMs, float rateHz) {
            const float depthNorm =
                MorphFX::normaliseParameter(MorphFX::ParameterId::Lfo2DepthMs, depthMs);
            const float rateNorm = MorphFX::normaliseParameter(
                MorphFX::ParameterId::Lfo2FrequencyHz, rateHz);
            mixA->setValueNotifyingHost(1.0f);
            mixB->setValueNotifyingHost(1.0f);
            modFxA->setValueNotifyingHost(1.0f);
            modFxB->setValueNotifyingHost(1.0f);
            echoFxA->setValueNotifyingHost(1.0f);
            echoFxB->setValueNotifyingHost(1.0f);
            depth2A->setValueNotifyingHost(depthNorm);
            depth2B->setValueNotifyingHost(depthNorm);
            rate2A->setValueNotifyingHost(rateNorm);
            rate2B->setValueNotifyingHost(rateNorm);
        };

        // Depth 0 at the B end: the tone is steady, so two consecutive aligned windows are
        // the same samples. That is the bit-identical claim, asserted sample for sample.
        setSecondLfo(0.0f, 2.0f);
        mixPosition->setValueNotifyingHost(1.0f);
        processBlocks(kSettleBlocks);
        std::vector<float> steadyOne;
        captureWindow(steadyOne);
        std::vector<float> steadyTwo;
        captureWindow(steadyTwo);
        const float steadyDifference = waveformDifference(steadyOne, steadyTwo);

        // 50 ms at 2 Hz moves path B's delay, so the window after this one is not the same
        // signal as the window before it.
        setSecondLfo(50.0f, 2.0f);
        processBlocks(kSettleBlocks);
        std::vector<float> wobbleOne;
        captureWindow(wobbleOne);
        std::vector<float> wobbleTwo;
        captureWindow(wobbleTwo);
        const float wobbleDifference = waveformDifference(wobbleOne, wobbleTwo);

        // The same depth with the morph at A: path B has no weight, so its delay moving has
        // to leave the output alone, sample for sample.
        mixPosition->setValueNotifyingHost(0.0f);
        processBlocks(kSettleBlocks);
        std::vector<float> pathAOne;
        captureWindow(pathAOne);
        std::vector<float> pathATwo;
        captureWindow(pathATwo);
        const float pathADifference = waveformDifference(pathAOne, pathATwo);

        // Rate. With one path heard, no feedback and a periodic input, the output depends
        // only on path B's delay, so it repeats at the LFO's own period. The input is one
        // 512-sample block repeated, so its period is the block: 3.125 Hz is 15360 samples,
        // exactly 30 blocks, and the prediction holds only on a period that lines the two up.
        // Comparing two settled renders at different rates would differ by phase whether the
        // rate were wired or not; comparing one render with itself at the lag the rate
        // predicts cannot pass on a wrong or ignored rate.
        constexpr float kRateHz = 3.125f;
        constexpr float kRateDepthMs = 50.0f;
        const std::size_t period = static_cast<std::size_t>(kSampleRate / kRateHz);
        mixPosition->setValueNotifyingHost(1.0f);
        setSecondLfo(kRateDepthMs, kRateHz);
        processBlocks(kSettleBlocks);
        std::vector<float> stream;
        captureStream(stream, 120);
        constexpr std::size_t kMeasureFrom = 20000;
        constexpr std::size_t kMeasureCount = 20000;
        const float periodDifference = lagDifference(stream, period, kMeasureFrom, kMeasureCount);
        const float halfPeriodDifference =
            lagDifference(stream, period / 2, kMeasureFrom, kMeasureCount);
        const bool rateIsWired = periodDifference <= 1.0e-4f && halfPeriodDifference > 5.0e-2f;

        const bool depthZeroIsUnchanged = steadyDifference <= 0.0f;
        const bool modulatesPathB = wobbleDifference > 5.0e-2f;
        const bool leavesPathAAlone = pathADifference <= 0.0f;
        secondLfoWorks =
            depthZeroIsUnchanged && modulatesPathB && leavesPathAAlone && rateIsWired;
        std::printf("lfo2: depth0=%.6f mod_b=%.6f path_a=%.6f period=%.6f half=%.6f%s\n",
                    steadyDifference, wobbleDifference, pathADifference, periodDifference,
                    halfPeriodDifference, secondLfoWorks ? "" : " MISMATCH");

        // Leave the second LFO off for the checks that follow.
        setSecondLfo(0.0f, 2.0f);
        mixPosition->setValueNotifyingHost(0.0f);
    }
    else
    {
        std::printf("lfo2: LFO 2 Depth or Rate not found\n");
    }

    // Envelope is a sensitivity, 0 = off, and what it moves is now a program parameter
    // rather than a hard-wired filter. Three renders pin that: sensitivity 0 is the
    // untouched samples; full sensitivity and full amount with no destination selected are
    // the same samples, which is what proves the old cutoff binding is gone; and the cutoff
    // destination moves the signal. Samples, not energies: a filter move is not a level
    // change an energy comparison would necessarily catch.
    bool envelopeWorks = false;
    juce::AudioProcessorParameter* const envA = findParameter(*plugin, "a15", "A: Envelope");
    juce::AudioProcessorParameter* const envB = findParameter(*plugin, "b15", "B: Envelope");
    juce::AudioProcessorParameter* const envDestA =
        findParameter(*plugin, "a18", "A: Envelope Destination");
    juce::AudioProcessorParameter* const envDestB =
        findParameter(*plugin, "b18", "B: Envelope Destination");
    juce::AudioProcessorParameter* const envAmountA =
        findParameter(*plugin, "a19", "A: Envelope Amount");
    juce::AudioProcessorParameter* const envAmountB =
        findParameter(*plugin, "b19", "B: Envelope Amount");
    if (mixA != nullptr && mixB != nullptr && mixPosition != nullptr && modFxA != nullptr &&
        modFxB != nullptr && echoFxA != nullptr && echoFxB != nullptr && envA != nullptr &&
        envB != nullptr && envDestA != nullptr && envDestB != nullptr &&
        envAmountA != nullptr && envAmountB != nullptr)
    {
        const auto setEnvelope = [&](float sensitivity, MorphFX::EnvelopeDestination destination,
                                     float amount, float position = 0.0f) {
            const float destNorm = MorphFX::normaliseParameter(
                MorphFX::ParameterId::EnvelopeDestination,
                static_cast<float>(destination));
            const float amountNorm =
                MorphFX::normaliseParameter(MorphFX::ParameterId::EnvelopeAmount, amount);
            const float sensitivityNorm =
                MorphFX::normaliseParameter(MorphFX::ParameterId::Envelope, sensitivity);
            mixA->setValueNotifyingHost(1.0f);
            mixB->setValueNotifyingHost(1.0f);
            modFxA->setValueNotifyingHost(1.0f);
            modFxB->setValueNotifyingHost(1.0f);
            echoFxA->setValueNotifyingHost(1.0f);
            echoFxB->setValueNotifyingHost(1.0f);
            mixPosition->setValueNotifyingHost(position);
            envA->setValueNotifyingHost(sensitivityNorm);
            envB->setValueNotifyingHost(sensitivityNorm);
            envDestA->setValueNotifyingHost(destNorm);
            envDestB->setValueNotifyingHost(destNorm);
            envAmountA->setValueNotifyingHost(amountNorm);
            envAmountB->setValueNotifyingHost(amountNorm);
        };

        // Each comparison is against a render of the same patch with the sensitivity at 0,
        // captured here rather than inherited from an earlier case: the previous version of
        // this check compared against a baseline the preceding case had left at a different
        // morph position, and the depth case passed while measuring nothing.
        const auto capture = [&](float sensitivity,
                                 MorphFX::EnvelopeDestination destination, float amount,
                                 float position) {
            setEnvelope(sensitivity, destination, amount, position);
            processBlocks(kSettleBlocks);
            std::vector<float> window;
            captureWindow(window);
            return window;
        };

        const std::vector<float> aOff =
            capture(0.0f, MorphFX::EnvelopeDestination::None, 0.0f, 0.0f);
        // Armed but aimed at nothing: still the same samples.
        const std::vector<float> aNone =
            capture(1.0f, MorphFX::EnvelopeDestination::None, 1.0f, 0.0f);
        // Selected but asked for nothing: amount 0 has to leave the samples alone. Without
        // this line an implementation that ignores EnvelopeAmount passes every other case.
        const std::vector<float> aAmountZero =
            capture(1.0f, MorphFX::EnvelopeDestination::FilterCutoff, 0.0f, 0.0f);
        // Full sensitivity at the cutoff destination: the follower closes the filter on the
        // input's own level.
        const std::vector<float> aCutoff =
            capture(1.0f, MorphFX::EnvelopeDestination::FilterCutoff, 1.0f, 0.0f);
        // Depth is a time, and this signal is a 1 kHz tone: at 48 kHz every whole
        // millisecond of delay is a whole number of cycles, so a delay change is invisible
        // to a window-to-window comparison against another patch. What sees it is movement:
        // with the LFO running, a non-zero depth makes consecutive windows differ, and a
        // zero depth leaves them identical because the input repeats every 48 samples and a
        // window is a whole number of cycles.
        const auto capturePair = [&](std::vector<float>& first, std::vector<float>& second,
                                     float sensitivity,
                                     MorphFX::EnvelopeDestination destination, float amount,
                                     float position) {
            setEnvelope(sensitivity, destination, amount, position);
            processBlocks(kSettleBlocks);
            captureWindow(first);
            captureWindow(second);
        };
        std::vector<float> aSteadyOne, aSteadyTwo, aDrivenOne, aDrivenTwo, bDrivenOne,
            bDrivenTwo;
        capturePair(aSteadyOne, aSteadyTwo, 0.0f, MorphFX::EnvelopeDestination::None, 0.0f,
                    0.0f);
        capturePair(aDrivenOne, aDrivenTwo, 1.0f, MorphFX::EnvelopeDestination::LfoDepth,
                    1.0f, 0.0f);
        capturePair(bDrivenOne, bDrivenTwo, 1.0f, MorphFX::EnvelopeDestination::LfoDepth,
                    1.0f, 1.0f);

        const float noneDifference = waveformDifference(aOff, aNone);
        const float amountZeroDifference = waveformDifference(aOff, aAmountZero);
        const float cutoffDifference = waveformDifference(aOff, aCutoff);
        const float steadyMovement = waveformDifference(aSteadyOne, aSteadyTwo);
        const float depthMovement = waveformDifference(aDrivenOne, aDrivenTwo);
        const float depthAtB = waveformDifference(bDrivenOne, bDrivenTwo);

        const bool noneIsUnchanged = noneDifference <= 0.0f;
        const bool amountZeroIsUnchanged = amountZeroDifference <= 0.0f;
        const bool cutoffChangesTheSignal = cutoffDifference > 5.0e-2f;
        const bool depthMovesPathA = steadyMovement <= 0.0f && depthMovement > 5.0e-2f;
        // A crossfade of 1 still evaluates `a + (b - a) * 1`, so the untouched end can
        // round in the last bits once the other path moved. Below tolerance is the claim.
        const bool depthSparesPathB = depthAtB <= 1.0e-4f;
        envelopeWorks = noneIsUnchanged && amountZeroIsUnchanged && cutoffChangesTheSignal &&
                        depthMovesPathA && depthSparesPathB;
        std::printf("envelope: none=%.6f amount0=%.6f cutoff=%.6f depth_a=%.6f/%s "
                    "depth_b=%.6f%s\n",
                    noneDifference, amountZeroDifference, cutoffDifference, depthMovement,
                    steadyMovement <= 0.0f ? "still" : "MOVING", depthAtB,
                    envelopeWorks ? "" : " MISMATCH");
        if (!envelopeWorks) {
            std::printf("envelope flags: none=%d amount0=%d cutoff=%d depthA=%d depthB=%d\n",
                        noneIsUnchanged, amountZeroIsUnchanged, cutoffChangesTheSignal,
                        depthMovesPathA, depthSparesPathB);
        }

        // Leave it off, and back at the A end, for the checks that follow.
        setEnvelope(0.0f, MorphFX::EnvelopeDestination::None, 0.0f, 0.0f);
    }
    else
    {
        std::printf("envelope: Envelope not found\n");
    }

    // Program automation has to reach the DSP, not just the parameter list: with the
    // morph at A, automating A's delay to 400 ms has to move an impulse's echo to
    // 400 ms. The impulse lands at frame 4800 after the smoothing has settled.
    constexpr int kLeadIn = 4800;
    constexpr int kTail = 20000;
    constexpr int kDelayMs = 400;
    constexpr int kEchoFrame = kLeadIn + (kDelayMs * 48); // 48 frames per ms at 48 kHz

    bool programsAffectAudio = false;
    bool resetClearsTail = false;
    juce::AudioProcessorParameter* const position = findParameter(*plugin, "9", "Morph Position");
    juce::AudioProcessorParameter* const delayA = findParameter(*plugin, "a0", "A: Delay A");
    if (position != nullptr && delayA != nullptr)
    {
        position->setValueNotifyingHost(0.0f);
        delayA->setValueNotifyingHost(MorphFX::normaliseParameter(
            MorphFX::ParameterId::DelayTimeAMs, static_cast<float>(kDelayMs)));

        // A host reset has to clear the tail. The mix renders above filled the delay lines
        // with the test tone, so silence played now still reads back 400 ms of it; after
        // reset() the same silence must be silent. Parameters are not state: the delay
        // setting has to survive.
        const float delaySettingBefore = delayA->getValue();
        juce::AudioBuffer<float> tail(2, kBlockSize * 10);
        tail.clear();
        processAll(*plugin, tail);
        const double tailBeforeReset = energyIn(tail, 0, tail.getNumSamples());
        plugin->reset();
        tail.clear();
        processAll(*plugin, tail);
        const double tailAfterReset = energyIn(tail, 0, tail.getNumSamples());
        resetClearsTail = tailBeforeReset > 1.0e-3 &&
                          tailAfterReset < 1.0e-4 * tailBeforeReset &&
                          std::abs(delayA->getValue() - delaySettingBefore) < 1.0e-6f;
        std::printf("reset: tail_before=%.6f tail_after=%.6f delay_setting_kept=%s%s\n",
                    tailBeforeReset, tailAfterReset,
                    std::abs(delayA->getValue() - delaySettingBefore) < 1.0e-6f ? "yes" : "no",
                    resetClearsTail ? "" : " MISMATCH");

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
    // one loads both ends into the parameters, not just a name. The list is Init (the
    // defaults), the Slapback working program, then one row per pair from the source
    // matrix. This case reads Init and Slapback; the program-envelope case below reads the
    // sixteen pair rows. The DSP needs no separate proof: a program writes the parameters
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

        programsLoad = programCount == 18 && programName == "Slapback" &&
                       near(slapbackA, normalised(120.0f)) &&
                       near(slapbackB, normalised(180.0f)) &&
                       near(initA, normalised(0.0f)) && near(initB, normalised(375.0f));
        std::printf("program list: %d programs, program 1 \"%s\": A end %.2f -> %.2f ms,"
                    " B end %.2f -> %.2f ms%s\n",
                    programCount, programName.toRawUTF8(), milliseconds(slapbackA),
                    milliseconds(initA), milliseconds(slapbackB), milliseconds(initB),
                    programsLoad ? "" : " MISMATCH");
    }

    // A program row can be renamed (3.1), and this measures where a name can come from through
    // a host. JUCE's VST3 host wrapper makes AudioPluginInstance::changeProgramName a no-op
    // and caches the program list when it loads the plugin, so a host's rename never reaches
    // the plugin and a reloaded instance lists the names this build ships. The fact is pinned
    // so the limit stays known: if a host wrapper ever forwards a rename, this line fails and
    // the guide and the plan get the news. The window's press is where a player names a row,
    // because it calls the plugin's own rename, which ProgramCheck holds.
    bool programNamesSurvive = false;
    {
        constexpr int kRenamed = 3;
        const juce::String ownName = plugin->getProgramName(kRenamed);
        plugin->changeProgramName(kRenamed, "  Host Row  ");
        const juce::String givenName = plugin->getProgramName(kRenamed);
        const juce::String otherName = plugin->getProgramName(kRenamed + 1);

        juce::MemoryBlock namedState;
        plugin->getStateInformation(namedState);

        juce::String namesError;
        juce::String reloadedName;
        juce::String reloadedOther;
        juce::String freshName;
        if (std::unique_ptr<juce::AudioPluginInstance> named =
                instantiate(formats, bundle, namesError))
        {
            MorphFXChecks::enableMainBuses(*named);
            named->setStateInformation(namedState.getData(),
                                       static_cast<int>(namedState.getSize()));
            reloadedName = named->getProgramName(kRenamed);
            reloadedOther = named->getProgramName(kRenamed + 1);
        }

        // An instance that never saw the rename keeps the name this build ships, so the name
        // above came from the state and not from the process the rename happened in.
        juce::String freshError;
        if (std::unique_ptr<juce::AudioPluginInstance> fresh =
                instantiate(formats, bundle, freshError))
        {
            freshName = fresh->getProgramName(kRenamed);
        }

        // The host's rename is dropped before the plugin sees it, the row keeps this build's
        // name, and the reloaded instance lists the same name: the list reads the build, not
        // the call. A wrapper that started forwarding renames would fail here.
        programNamesSurvive = givenName == ownName && reloadedName == ownName &&
                              reloadedOther == otherName && freshName == ownName &&
                              ownName.isNotEmpty();
        std::printf("program names: a host rename of row %d \"%s\" leaves \"%s\" (the host"
                    " wrapper drops it), reloaded \"%s\", next row \"%s\", a fresh instance"
                    " \"%s\"%s\n",
                    kRenamed, ownName.toRawUTF8(), givenName.toRawUTF8(),
                    reloadedName.toRawUTF8(), reloadedOther.toRawUTF8(),
                    freshName.toRawUTF8(), programNamesSurvive ? "" : " MISMATCH");

        // The row's own name is set again, so the checks after this one read the list as it
        // ships.
        plugin->changeProgramName(kRenamed, {});
    }

    // A program change is heard over the morph Duration (3.2), not as a step: the pair glides
    // from the sound that was playing to the row's. The patch is a wet repeat at the A end of a
    // fresh instance with no feedback or modulation, so an impulse's echo measures the delay in
    // force: 400 ms before the change, about 240 after, because a delay that is still falling
    // catches the impulse early. The same probe arrives later at 800 ms of Duration and at the
    // landed 120 at 100, so a glide that took much less than the Duration - or ignored it -
    // would read the same at every setting and fail. A second change half way through starts
    // from the reach, not from either end, so an impulse at that change finds the delay then in
    // force.
    bool programGlides = false;
    {
        juce::String glideError;
        std::unique_ptr<juce::AudioPluginInstance> gliding =
            instantiate(formats, bundle, glideError);
        if (gliding != nullptr)
        {
            MorphFXChecks::enableMainBuses(*gliding);
            gliding->prepareToPlay(kSampleRate, kBlockSize);
            // The shared wet patch with this instance's A delay and Duration. Selecting Init
            // arms a glide of its own, so reset() abandons it and clears the lines: every
            // scenario below starts from this patch and not from a pair on its way in.
            const auto prepareGlider = [&](juce::AudioPluginInstance& host, float delayAMs,
                                           float durationMs) {
                host.setCurrentProgram(0);
                prepareWetPatch(host);
                setSideParameter(host, 'a', MorphFX::ParameterId::DelayTimeAMs, delayAMs);
                setGlobalParameter(host, "11", "Morph Duration",
                                   MorphFX::ParameterId::MorphDurationMs, durationMs);
                setGlobalParameter(host, "12", "Morph Beats",
                                   MorphFX::ParameterId::MorphDurationBeats, 0.0f);

                // A silent pair of blocks folds the patch into the controller before the
                // change; reset then starts the measurement from a still engine.
                juce::AudioBuffer<float> settle(2, 2 * kBlockSize);
                settle.clear();
                processAll(host, settle);
                host.reset();
            };
            const auto freshGlider = [&](float delayAMs, float durationMs) {
                juce::String instanceError;
                std::unique_ptr<juce::AudioPluginInstance> instance =
                    instantiate(formats, bundle, instanceError);
                if (instance == nullptr)
                {
                    std::printf("program glide: an instance failed to load: %s\n",
                                instanceError.toRawUTF8());
                    return instance;
                }
                MorphFXChecks::enableMainBuses(*instance);
                instance->prepareToPlay(kSampleRate, kBlockSize);
                prepareGlider(*instance, delayAMs, durationMs);
                return instance;
            };
            prepareGlider(*gliding, 400.0f, 400.0f);

            constexpr int kLead = 4800;  // 100 ms, past the delay's smoothing
            juce::AudioBuffer<float> before(2, kLead + 20000);
            before.clear();
            addImpulse(before, kLead);
            gliding->reset();
            processAll(*gliding, before);
            const double beforeMs = echoArrivalMs(before, kLead, 30.0, 600.0);

            gliding->setCurrentProgram(1);  // Slapback: A delay 120 ms, wet, no morph rates
            // The row brings its own feedback; zeroed again so a repeat of the first echo
            // cannot land in a later probe's window.
            for (const char side : {'a', 'b'})
            {
                setSideParameter(*gliding, side, MorphFX::ParameterId::FeedbackA, 0.0f);
                setSideParameter(*gliding, side, MorphFX::ParameterId::FeedbackB, 0.0f);
                setSideParameter(*gliding, side, MorphFX::ParameterId::CrossFeedback, 0.0f);
            }
            constexpr int kLandedFrame = 48 * 900;  // an impulse after the glide has landed
            juce::AudioBuffer<float> glide(2, kLandedFrame + 48 * 300);
            glide.clear();
            addImpulse(glide, 0);
            addImpulse(glide, kLandedFrame);
            processAll(*gliding, glide);
            const double duringMs = echoArrivalMs(glide, 0, 30.0, 320.0);
            const double afterMs = echoArrivalMs(glide, kLandedFrame, 30.0, 300.0);

            // The same impulse at the change, with the Duration halved and doubled. The fall
            // holds the impulse 400 / (1 + 280 / Duration) ms - 296 at 800 - so a glide that
            // took much less than the set Duration lands the impulse early even though the
            // reading still grows with the setting; 100 has landed by 120.
            const auto glideArrival = [&](float durationMs) {
                double arrivalMs = 0.0;
                if (auto instance = freshGlider(400.0f, durationMs))
                {
                    instance->setCurrentProgram(1);  // Slapback: A delay 120 ms
                    for (const char side : {'a', 'b'})
                    {
                        setSideParameter(*instance, side, MorphFX::ParameterId::FeedbackA,
                                         0.0f);
                        setSideParameter(*instance, side, MorphFX::ParameterId::FeedbackB,
                                         0.0f);
                        setSideParameter(*instance, side, MorphFX::ParameterId::CrossFeedback,
                                         0.0f);
                    }
                    juce::AudioBuffer<float> run(2, 48 * 700);
                    run.clear();
                    addImpulse(run, 0);
                    processAll(*instance, run);
                    arrivalMs = echoArrivalMs(run, 0, 30.0, 600.0);
                }
                return arrivalMs;
            };
            const double shortMs = glideArrival(100.0f);
            const double longMs = glideArrival(800.0f);

            // A second program change half way through starts the new glide from where the
            // sound has reached, not from the pair the first glide left (Slapback's 120) and
            // not from where it set out (400). Cycloid's A end is 100 ms, so an impulse at the
            // change finds the reach, and one after the new Duration finds the new target.
            double retargetMs = 0.0;
            double retargetLandedMs = 0.0;
            if (auto retargeting = freshGlider(400.0f, 400.0f))
            {
                retargeting->setCurrentProgram(1);
                juce::AudioBuffer<float> firstHalf(2, 48 * 200);
                firstHalf.clear();
                processAll(*retargeting, firstHalf);

                retargeting->setCurrentProgram(15);  // Cycloid: A delay 100 ms
                for (const char side : {'a', 'b'})
                {
                    setSideParameter(*retargeting, side, MorphFX::ParameterId::FeedbackA, 0.0f);
                    setSideParameter(*retargeting, side, MorphFX::ParameterId::FeedbackB, 0.0f);
                    setSideParameter(*retargeting, side,
                                     MorphFX::ParameterId::CrossFeedback, 0.0f);
                    setSideParameter(*retargeting, side, MorphFX::ParameterId::LfoDepthMs,
                                     0.0f);
                    setSideParameter(*retargeting, side, MorphFX::ParameterId::Lfo2DepthMs,
                                     0.0f);
                }
                juce::AudioBuffer<float> atChange(2, 48 * 300);
                atChange.clear();
                addImpulse(atChange, 0);
                processAll(*retargeting, atChange);
                retargetMs = echoArrivalMs(atChange, 0, 30.0, 400.0);

                constexpr int kAfterFrame = 48 * 450;
                juce::AudioBuffer<float> afterChange(2, kAfterFrame + 48 * 200);
                afterChange.clear();
                addImpulse(afterChange, kAfterFrame);
                processAll(*retargeting, afterChange);
                retargetLandedMs = echoArrivalMs(afterChange, kAfterFrame, 30.0, 200.0);
            }

            // A selection made before any block has run is the patch the instance starts
            // with, not a move from the default pair. The probe sits at Position 1, where the
            // echo follows the B end's own line: Init's 500 ms is what a glide would set out
            // from, and an impulse 50 ms in must already find Slapback's 240.
            bool freshLands = false;
            {
                juce::String freshError;
                if (auto fresh = instantiate(formats, bundle, freshError))
                {
                    MorphFXChecks::enableMainBuses(*fresh);
                    fresh->prepareToPlay(kSampleRate, kBlockSize);
                    prepareWetPatch(*fresh);
                    setGlobalParameter(*fresh, "9", "Morph Position",
                                       MorphFX::ParameterId::MorphPosition, 1.0f);
                    setGlobalParameter(*fresh, "11", "Morph Duration",
                                       MorphFX::ParameterId::MorphDurationMs, 400.0f);
                    setGlobalParameter(*fresh, "12", "Morph Beats",
                                       MorphFX::ParameterId::MorphDurationBeats, 0.0f);
                    fresh->setCurrentProgram(1);  // nothing has played: this lands
                    for (const char side : {'a', 'b'})
                    {
                        setSideParameter(*fresh, side, MorphFX::ParameterId::FeedbackA,
                                         0.0f);
                        setSideParameter(*fresh, side, MorphFX::ParameterId::FeedbackB,
                                         0.0f);
                        setSideParameter(*fresh, side,
                                         MorphFX::ParameterId::CrossFeedback, 0.0f);
                    }

                    constexpr int kFirstImpulse = 48 * 50;  // past the 20 ms smoothing
                    juce::AudioBuffer<float> firstBlock(2, 48 * 550);
                    firstBlock.clear();
                    addImpulse(firstBlock, kFirstImpulse);
                    processAll(*fresh, firstBlock);
                    const double firstMs =
                        echoArrivalMs(firstBlock, kFirstImpulse, 30.0, 400.0);
                    freshLands = std::abs(firstMs - 240.0) <= 15.0;
                    std::printf("program first block: a selection before audio echoes at"
                                " %.1f ms (want 240; a glide from Init's 500 would read"
                                " ~283)%s\n",
                                firstMs, freshLands ? "" : " MISMATCH");
                }
                else
                {
                    std::printf("program first block: an instance failed to load: %s\n",
                                freshError.toRawUTF8());
                }
            }

            const bool startedAt400 = std::abs(beforeMs - 400.0) <= 15.0;
            const bool travelled = duringMs > 150.0 && duringMs < 300.0 &&
                                   duringMs > afterMs + 40.0;
            const bool landed = std::abs(afterMs - 120.0) <= 15.0;
            const bool shortLands = std::abs(shortMs - 120.0) <= 15.0;
            const bool longDurationArrival = std::abs(longMs - 296.0) <= 30.0;
            const bool retargetsFromReach = retargetMs > 145.0 && retargetMs < 210.0;
            const bool retargetLands = std::abs(retargetLandedMs - 100.0) <= 15.0;
            programGlides = startedAt400 && travelled && landed && shortLands &&
                            longDurationArrival && retargetsFromReach && retargetLands &&
                            freshLands;
            std::printf("program glide: before %.1f ms (want 400), during %.1f ms (want ~240,"
                        " a step would be 120), after %.1f ms (want 120)%s\n",
                        beforeMs, duringMs, afterMs, programGlides ? "" : " MISMATCH");
            std::printf("program glide duration: the same impulse arrives at %.1f ms for a"
                        " 100 ms Duration (want 120) and %.1f ms for 800 (want ~296)%s\n",
                        shortMs, longMs, shortLands && longDurationArrival ? "" : " MISMATCH");
            std::printf("program glide retarget: %.1f ms at the change (want ~185, a restart"
                        " would be ~115), %.1f ms after (want 100)%s\n",
                        retargetMs, retargetLandedMs,
                        retargetsFromReach && retargetLands ? "" : " MISMATCH");
        }
        else
        {
            std::printf("program glide: an instance failed to load: %s\n",
                        glideError.toRawUTF8());
        }
    }

    // State: every automated control that is set here - all three morph controls and
    // one program parameter - saved from this instance and restored into a fresh one.
    bool recallsState = false;
    juce::AudioProcessorParameter* const curve = findParameter(*plugin, "10", "Morph Curve");
    juce::AudioProcessorParameter* const duration =
        findParameter(*plugin, "11", "Morph Duration");
    // Two of the Classic surface go in as well: a parameter that exists and is never
    // saved would be a lie about the state carrying all 43.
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
            MorphFXChecks::enableMainBuses(*second);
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

    // Programs carry the envelope assignment. The source matrix names seven of the
    // thirty-two sides (Phase-3-Envelope-Target.md, section 5) and says nothing about the
    // other twenty-five, so those have to read None at amount 0: a program is not allowed to
    // guess. Selecting each program in turn is also the only path a player has, because the
    // parameters are the whole interface - there is no processor API that sets a destination.
    bool programEnvelopeWorks = false;
    if (mixPosition != nullptr && envA != nullptr && envB != nullptr)
    {
        struct Assignment
        {
            int program; ///< index in the host's list: 0 Init, 1 Slapback, 1 + pair number
            char side;
            MorphFX::EnvelopeDestination destination;
            float amount;
        };
        constexpr Assignment kAssignments[] = {
            {2, 'a', MorphFX::EnvelopeDestination::LfoDepth, 1.0f},      // 1 A  Reflexion
            {10, 'a', MorphFX::EnvelopeDestination::ModFxLevel, -1.0f},  // 9 A  Deja Vu
            {10, 'b', MorphFX::EnvelopeDestination::FeedbackA, 1.0f},    // 9 B  Deja Vu
            {13, 'a', MorphFX::EnvelopeDestination::LfoDepth, -1.0f},    // 12 A Sweep
            {14, 'b', MorphFX::EnvelopeDestination::FilterCutoff, 1.0f}, // 13 B Shadow
            {15, 'a', MorphFX::EnvelopeDestination::FilterCutoff, 1.0f}, // 14 A Cycloid
            {16, 'a', MorphFX::EnvelopeDestination::LfoDepth, 1.0f},     // 15 A Blean
        };

        int programsSeen = 0;
        int sidesAssigned = 0;
        int sidesNone = 0;
        bool valuesMatch = true;
        juce::String assignedText;

        for (int program = 0; program < plugin->getNumPrograms(); ++program)
        {
            plugin->setCurrentProgram(program);
            ++programsSeen;

            for (const char side : {'a', 'b'})
            {
                const juce::String prefix =
                    juce::String::charToString(static_cast<juce::juce_wchar>(side));
                const juce::String namePrefix(side == 'a' ? "A: " : "B: ");
                auto* const destination =
                    findParameter(*plugin, prefix + "18", namePrefix + "Envelope Destination");
                auto* const amount =
                    findParameter(*plugin, prefix + "19", namePrefix + "Envelope Amount");
                if (destination == nullptr || amount == nullptr)
                {
                    valuesMatch = false;
                    continue;
                }

                const Assignment* expected = nullptr;
                for (const Assignment& candidate : kAssignments)
                {
                    if (candidate.program == program && candidate.side == side)
                    {
                        expected = &candidate;
                    }
                }
                const float wantedDestination =
                    expected != nullptr ? static_cast<float>(expected->destination) : 0.0f;
                const float wantedAmount = expected != nullptr ? expected->amount : 0.0f;
                const float actualDestination = MorphFX::denormaliseParameter(
                    MorphFX::ParameterId::EnvelopeDestination, destination->getValue());
                const float actualAmount = MorphFX::denormaliseParameter(
                    MorphFX::ParameterId::EnvelopeAmount, amount->getValue());
                if (std::abs(actualDestination - wantedDestination) > 1.0e-3f ||
                    std::abs(actualAmount - wantedAmount) > 1.0e-3f)
                {
                    valuesMatch = false;
                    std::printf("program envelope: program %d side %c reads %.2f/%.2f,"
                                " expected %.2f/%.2f\n",
                                program, side, static_cast<double>(actualDestination),
                                static_cast<double>(actualAmount),
                                static_cast<double>(wantedDestination),
                                static_cast<double>(wantedAmount));
                }

                if (expected != nullptr)
                {
                    ++sidesAssigned;
                    assignedText << (assignedText.isEmpty() ? "" : " ") << (program - 1)
                                 << (side == 'a' ? "A " : "B ")
                                 << destinationName(expected->destination)
                                 << (expected->amount < 0.0f ? "-" : "+")
                                 << juce::String(
                                        static_cast<double>(std::abs(expected->amount)), 2);
                }
                else
                {
                    ++sidesNone;
                }
            }
        }

        // What an assignment is worth at the audio, measured through the program rather than
        // through the parameters: select the row, raise that side's sensitivity, capture the
        // same twelve blocks. A program that named a destination nothing acts on would pass
        // the value sweep above, so this is the half with teeth.
        const auto programWindows = [&](int program, float position, char side,
                                        std::vector<float>& off, std::vector<float>& on) {
            plugin->setCurrentProgram(program);
            mixPosition->setValueNotifyingHost(position);
            juce::AudioProcessorParameter* const sensitivity = (side == 'a') ? envA : envB;
            sensitivity->setValueNotifyingHost(0.0f);
            processBlocks(kSettleBlocks);
            captureWindow(off);
            sensitivity->setValueNotifyingHost(
                MorphFX::normaliseParameter(MorphFX::ParameterId::Envelope, 1.0f));
            processBlocks(kSettleBlocks);
            captureWindow(on);
            sensitivity->setValueNotifyingHost(0.0f);
        };
        std::vector<float> reflexionOff, reflexionOn, cycloidOff, cycloidOn, bleanOff, bleanOn,
            sweepOff, sweepOn, dejaVuAOff, dejaVuAOn, dejaVuBOff, dejaVuBOn;
        programWindows(2, 0.0f, 'a', reflexionOff, reflexionOn);  // 1 A  depth, positive
        programWindows(15, 0.0f, 'a', cycloidOff, cycloidOn);     // 14 A cutoff
        programWindows(16, 0.0f, 'a', bleanOff, bleanOn);         // 15 A depth, positive
        programWindows(13, 0.0f, 'a', sweepOff, sweepOn);         // 12 A depth, negative
        programWindows(10, 0.0f, 'a', dejaVuAOff, dejaVuAOn);     // 9 A  Mod FX level, path A
        programWindows(10, 1.0f, 'b', dejaVuBOff, dejaVuBOn);     // 9 B  feedback A, path A

        const float reflexionMoved = waveformDifference(reflexionOff, reflexionOn);
        const float cycloidMoved = waveformDifference(cycloidOff, cycloidOn);
        const float bleanMoved = waveformDifference(bleanOff, bleanOn);
        const float sweepMoved = waveformDifference(sweepOff, sweepOn);
        const float dejaVuAMoved = waveformDifference(dejaVuAOff, dejaVuAOn);
        const float dejaVuBMoved = waveformDifference(dejaVuBOff, dejaVuBOn);
        // Shadow B names the cutoff, and its filter sits at 400 Hz, so the 1 kHz probe hears
        // a change of a few percent from an envelope that in a depth case would move the whole
        // wet signal. Its own LFOs also move that probe: with them running the same case read
        // 0.018 in one run and 0.116 in another, which is their phase, not the envelope. This
        // case therefore silences both ends' LFO depths after selecting the row and takes four
        // windows: envelope off twice, which must be identical, then on twice. Whatever
        // separates off from on is then the envelope, and the repeat has to agree with it.
        std::vector<float> shadowOff, shadowOn, shadowNull, shadowOnAgain;
        // Shadow's loop holds about 0.64 per 375 ms pass, so the row takes seconds to settle
        // where the other cases take one delay time. This pair is the one that proves its own
        // convergence, so here the settle is long enough for the off pair to be identical.
        constexpr int kShadowSettleBlocks = 1280;
        const auto shadowWindow = [&](bool envelope, std::vector<float>& into) {
            envB->setValueNotifyingHost(
                envelope ? MorphFX::normaliseParameter(MorphFX::ParameterId::Envelope, 1.0f)
                         : 0.0f);
            processBlocks(kShadowSettleBlocks);
            captureWindow(into);
        };
        // The harness plays a 0.1 sine, and at that level the follower stays nearly shut: this
        // row's envelope then moves the audio by 0.0007. Ten times that - a hot but legal 1.0,
        // still well below full scale here - opens it, and the movement follows the probe:
        // 0.0007 at 1x, 0.0133 at 8x, 0.0150 at 10x, with null and repeat at 0 throughout.
        // That is the signature of a follower and of nothing else, so the case measures at 1x
        // and 10x and asserts both the movement and its growth.
        float shadowQuiet = 0.0f;
        float shadowMoved = 0.0f;
        float shadowNullDrift = 0.0f;
        float shadowRepeat = 0.0f;
        for (const float gain : {1.0f, 10.0f})
        {
            juce::AudioBuffer<float> held(input);
            input.applyGain(gain);
            plugin->setCurrentProgram(14);
            mixPosition->setValueNotifyingHost(1.0f);
            for (const char* const name : {"A: LFO Depth", "B: LFO Depth", "A: LFO 2 Depth",
                                           "B: LFO 2 Depth"})
            {
                if (auto* const depth = findParameter(*plugin, "no-id", name))
                {
                    depth->setValueNotifyingHost(0.0f);
                }
            }
            shadowWindow(false, shadowOff);
            shadowWindow(false, shadowNull);
            shadowWindow(true, shadowOn);
            shadowWindow(true, shadowOnAgain);
            envB->setValueNotifyingHost(0.0f);
            mixPosition->setValueNotifyingHost(0.0f);
            const float moved = waveformDifference(shadowOff, shadowOn);
            if (gain > 1.0f)
            {
                shadowMoved = moved;
            }
            else
            {
                shadowQuiet = moved;
            }
            shadowNullDrift = juce::jmax(shadowNullDrift,
                                         waveformDifference(shadowOff, shadowNull));
            shadowRepeat =
                juce::jmax(shadowRepeat, waveformDifference(shadowOn, shadowOnAgain));
            input = held;
        }

        // Deja Vu B is audible even though its own side fades path A out, because path B's
        // output carries 0.05 of path A through the cross-feed - measured, not assumed: the
        // first version of this check predicted 0 and read 0.101.
        //
        // Deja Vu A is a level, and a level change is a gain: its difference energy is the
        // square of the amplitude it moved, so the 5% amplitude the other cases are held to
        // is 2.5e-3 here.
        // Shadow B is a filter moving inside a feedback loop, not a whole wet path appearing
        // or disappearing, so 5% was never its scale. With the LFOs still the windows are
        // bit-identical, which is what makes the number the envelope rather than drift: the
        // null pair reads 0 and the repeat reads 0. The bar is 1e-2 at the 5x probe, and the
        // movement must also grow with the probe level - a threshold that a stuck parameter
        // could not creep past.
        const bool shadowStable = shadowNullDrift <= 1.0e-6f && shadowRepeat <= 1.0e-4f &&
                                  shadowMoved > 3.0f * shadowQuiet;
        const bool liveSidesMove = reflexionMoved > 5.0e-2f && cycloidMoved > 5.0e-2f &&
                                   shadowMoved > 1.0e-2f && bleanMoved > 5.0e-2f &&
                                   dejaVuBMoved > 5.0e-2f && dejaVuAMoved > 2.5e-3f;
        // Sweep A used to be inert: its negative amount offset a depth of 0 downwards, which
        // clamped at the parameter's floor, because the glide it decreases had not arrived. The
        // preset sheet now gives it a depth, so the side moves; asserted, so losing that depth
        // again cannot pass unseen.
        const bool sweepSideMoves = sweepMoved > 5.0e-2f;
        const bool tableComplete = programsSeen == 18 && sidesAssigned == 7 && sidesNone == 29;

        std::printf("program envelope: %d programs, %d assigned sides [%s], %d none%s\n",
                    programsSeen, sidesAssigned, assignedText.toRawUTF8(), sidesNone,
                    (valuesMatch && tableComplete) ? "" : " MISMATCH");
        std::printf("program envelope audio: 1A=%.6f 9A=%.6f 9B=%.6f 13B=%.6f (1x=%.6f,"
                    " null=%.6f repeat=%.6f) 14A=%.6f 15A=%.6f 12A=%.6f move%s\n",
                    reflexionMoved, dejaVuAMoved, dejaVuBMoved, shadowMoved, shadowQuiet,
                    shadowNullDrift, shadowRepeat, cycloidMoved, bleanMoved, sweepMoved,
                    (liveSidesMove && sweepSideMoves && shadowStable) ? "" : " MISMATCH");

        programEnvelopeWorks =
            valuesMatch && tableComplete && liveSidesMove && sweepSideMoves && shadowStable;

        // Leave Init selected and the envelope off.
        plugin->setCurrentProgram(0);
        envA->setValueNotifyingHost(0.0f);
        envB->setValueNotifyingHost(0.0f);
        mixPosition->setValueNotifyingHost(0.0f);
    }
    else
    {
        std::printf("program envelope: Morph Position or Envelope not found\n");
    }

    // The sixteen rows' name layer, heard rather than read. Comparing the two ends as loaded
    // would not do: the sheet states different values per side too - mix, levels, resonance,
    // even which modules the graph holds - so a flattened row still differed by 0.064. Each end
    // is therefore played through one click twice, once with its own seven name values and once
    // with the other end's written onto it, at the same position. Nothing else moves between
    // the two: same graph, same sheet, same matrix. What the audio does is the name layer's
    // own change, and a row whose two entries agree writes nothing and reads 0. Each end is
    // also played with its own values written back - a write that changes nothing, so it must
    // read 0. That pair is the metric's zero point taken every run instead of once by hand,
    // and it is the repeat the captures need: every capture starts from a host reset, so LFO
    // phase or drift would show here rather than in a setting. The click makes each capture
    // that end's impulse response, 176 blocks of it, 1.88 s, past Fractal's 900 ms echo.
    bool programEndsAudible = false;
    bool sampleRatesMatch = false;
    bool monoHostWorks = false;
    bool programRowsDistinct = false;
    bool nameLayerPinned = false;
    if (mixPosition != nullptr)
    {
        constexpr int kImpulseBlocks = 176;
        // Difference energy relative to the response: 2e-2 is about 14% of the whole
        // response's amplitude - far past a level a listener could mistake for the same sound.
        constexpr float kEndsApartBar = 2.0e-2f;
        // The seven ids the name layer owns, by the suffix each side's parameter carries.
        const juce::StringArray kNameSettings{"Delay A", "Delay B", "Feedback A",
                                              "Feedback B", "Cross Feedback", "LFO Depth",
                                              "Filter Cutoff"};
        juce::AudioBuffer<float> click(input.getNumChannels(), kBlockSize);
        click.clear();
        for (int channel = 0; channel < click.getNumChannels(); ++channel)
        {
            click.setSample(channel, 0, 0.5f);
        }

        // The seven ids, each with its two sides.
        struct NamePair
        {
            juce::AudioProcessorParameter* a = nullptr;
            juce::AudioProcessorParameter* b = nullptr;
        };
        std::vector<NamePair> nameParameters;
        for (const juce::String& suffix : kNameSettings)
        {
            NamePair pair;
            pair.a = findParameter(*plugin, "A: " + suffix, "A: " + suffix);
            pair.b = findParameter(*plugin, "B: " + suffix, "B: " + suffix);
            if (pair.a != nullptr && pair.b != nullptr)
            {
                nameParameters.push_back(pair);
            }
        }

        // The A delay is the value the pre-pick is checked against: Init holds 0 ms and every
        // row holds something else, so a pre-pick that did not land shows here.
        juce::AudioProcessorParameter* const delayProbe =
            nameParameters.empty() ? nullptr : nameParameters.front().a;

        // A hosted program change and each host parameter write are queued for the next block,
        // so one silent block after the selection and one after the writes delivers them in
        // order.
        // Without that, a capture could play the previous capture's values.
        const auto deliver = [&]() {
            buffer.clear();
            plugin->processBlock(buffer, midi);
        };
        // Which seven values a capture writes onto the end it plays, after the row is loaded:
        // none, that end's own (a write that changes nothing, so anything it reads is the write
        // path itself), or the other end's (the name layer's own change, which is what the
        // check measures). Own-versus-own is the metric's zero point, taken every run instead
        // of once by hand: flattening a row was only ever evidence for one row, on one build.
        enum class Written { None, Own, OtherEnd };
        // `before` is the row the capture starts from. It is 0 - Init - for every measurement
        // above, because a hosted program change is delivered only when the index moves, so a
        // row reselected without it would keep the previous capture's values. The direct pass
        // at the end of this block names another row there instead, and reads the A delay the
        // instance holds once that pre-pick has landed: a bypassed pre-pick would leave Init's
        // 0 ms and be visible.
        const auto response = [&](int before, int program, float position, Written written,
                                  std::vector<float>& into) {
            plugin->setCurrentProgram(before);
            deliver();
            const float heldDelay = delayProbe != nullptr ? delayProbe->getValue() : 0.0f;
            plugin->setCurrentProgram(program);
            deliver();
            if (written != Written::None)
            {
                for (const NamePair& pair : nameParameters)
                {
                    juce::AudioProcessorParameter* const active =
                        position < 0.5f ? pair.a : pair.b;
                    juce::AudioProcessorParameter* const source =
                        written == Written::Own ? active : (position < 0.5f ? pair.b : pair.a);
                    active->setValueNotifyingHost(source->getValue());
                }
            }
            mixPosition->setValueNotifyingHost(position);
            deliver();
            plugin->reset();
            into.assign(static_cast<std::size_t>(kImpulseBlocks) * kBlockSize, 0.0f);
            for (int block = 0; block < kImpulseBlocks; ++block)
            {
                buffer.clear();
                if (block == 0)
                {
                    buffer.makeCopyOf(click);
                }
                plugin->processBlock(buffer, midi);
                const float* const samples = buffer.getReadPointer(0);
                for (int frame = 0; frame < kBlockSize; ++frame)
                {
                    into[static_cast<std::size_t>(block) * kBlockSize +
                         static_cast<std::size_t>(frame)] = samples[frame];
                }
            }
            return heldDelay;
        };

        // Rows collapsing together is the defect this table exists to fix, and the two checks
        // above only ask within a row. Each row's two ends are therefore kept and compared
        // with every other row's, reusing the captures the loop already makes: sixteen rows
        // with sixteen different A ends and one shared B end would still put the same sound
        // behind every morph's B travel, and a listener picking rows by their far end would
        // hear one preset. The pair's larger end cannot stand for the other here any more than
        // it could in the pin below. The bar is the ends' own: the same metric over the same
        // patch, asking the same question - are these two settings far enough apart to be
        // heard as different sounds? A pair must clear it in both orderings, the lower being
        // the conservative reading, because the metric divides by the reference's energy and
        // so counts a level difference as well as a shape one.
        constexpr float kRowsApartBar = kEndsApartBar;
        std::vector<std::vector<float>> rowResponses;
        std::vector<std::vector<float>> rowResponsesB;
        std::vector<float> rowMoved;
        std::vector<float> rowMovedA;
        std::vector<float> rowMovedB;
        juce::StringArray rowNames;
        // Each row's own A delay, as the instance holds it: what a direct pick must be holding
        // before the next row is selected.
        std::vector<float> rowDelayA(static_cast<std::size_t>(plugin->getNumPrograms()), 0.0f);

        int rowsHeard = 0;
        int quietEnds = 0;
        float worstA = 1.0f;
        float worstB = 1.0f;
        float worstNull = 0.0f;
        float worstMiddle = 1.0f;
        int collapsedRows = 0;
        juce::String collapsedNames;
        juce::String rowText;
        juce::String quietNames;
        int silentEnds = 0;
        juce::String silentNames;
        auto* const rowMixA = findParameter(*plugin, "A: Mix", "A: Mix");
        auto* const rowMixB = findParameter(*plugin, "B: Mix", "B: Mix");
        auto* const rowEchoA = findParameter(*plugin, "A: Echo FX", "A: Echo FX");
        auto* const rowEchoB = findParameter(*plugin, "B: Echo FX", "B: Echo FX");
        for (int program = 2; program < plugin->getNumPrograms(); ++program)
        {
            std::vector<float> aOwn, aOther, aOwnWritten, bOwn, bOther, bOwnWritten;
            response(0, program, 0.0f, Written::None, aOwn);
            rowDelayA[static_cast<std::size_t>(program)] =
                delayProbe != nullptr ? delayProbe->getValue() : 0.0f;
            response(0, program, 0.0f, Written::Own, aOwnWritten);
            response(0, program, 0.0f, Written::OtherEnd, aOther);
            response(0, program, 1.0f, Written::None, bOwn);
            response(0, program, 1.0f, Written::Own, bOwnWritten);
            response(0, program, 1.0f, Written::OtherEnd, bOther);
            // The middle of the row's own morph: a pair that meets in the middle - or a
            // position that snaps to an end - leaves the travel the name layer exists for with
            // nothing to hear. It must differ from both ends, so the nearer end is the one
            // measured, at the same bar as the ends themselves. The middle is the reference for
            // both differences on purpose: waveformDifference() divides by its first argument's
            // energy, so an end that renders silence would read 0 - "identical" - from the
            // other side, while a silent middle reads 0 this way round, which is a collapse.
            std::vector<float> middle;
            response(0, program, 0.5f, Written::None, middle);
            const float middleNearest = juce::jmin(waveformDifference(middle, aOwn),
                                                   waveformDifference(middle, bOwn));
            worstMiddle = juce::jmin(worstMiddle, middleNearest);
            if (!(middleNearest >= kEndsApartBar))
            {
                ++collapsedRows;
                collapsedNames << (collapsedNames.isEmpty() ? "" : " ")
                               << plugin->getProgramName(program);
            }
            // Each end is measured on its own. The row's number was the larger of the two, so
            // an end whose name values changed nothing hid behind the other: Orbits' B end is
            // silent and stays silent, and two more sat below a fifth of the bar. The bar is
            // the one the ends already used, and it is not lowered for them.
            const float movedA = waveformDifference(aOwn, aOther);
            const float movedB = waveformDifference(bOwn, bOther);
            const float moved = juce::jmax(movedA, movedB);
            worstA = juce::jmin(worstA, movedA);
            worstB = juce::jmin(worstB, movedB);
            worstNull = juce::jmax(worstNull,
                                   waveformDifference(aOwn, aOwnWritten),
                                   waveformDifference(bOwn, bOwnWritten));
            rowResponses.push_back(aOwn);
            rowResponsesB.push_back(bOwn);
            rowMoved.push_back(moved);
            rowMovedA.push_back(movedA);
            rowMovedB.push_back(movedB);
            rowNames.add(plugin->getProgramName(program));
            ++rowsHeard;
            rowText << (rowText.isEmpty() ? "" : " ") << plugin->getProgramName(program)
                    << "=" << juce::String(static_cast<double>(moved), 3);
            if (!(movedA >= kEndsApartBar))
            {
                ++quietEnds;
                quietNames << (quietNames.isEmpty() ? "" : " ")
                           << plugin->getProgramName(program) << " A="
                           << juce::String(static_cast<double>(movedA), 3);
            }
            if (!(movedB >= kEndsApartBar))
            {
                ++quietEnds;
                quietNames << (quietNames.isEmpty() ? "" : " ")
                           << plugin->getProgramName(program) << " B="
                           << juce::String(static_cast<double>(movedB), 3);
            }
            // A silent end passes every difference above for free: waveformDifference()
            // divides by its reference's energy and answers 0 for a silent one, so no
            // difference can tell a dead end from an unchanged one. Energy can. Orbits' B
            // end is the case: its sheet states Echo FX 1, which the level law takes to 0.0
            // under a fully wet mix, and the engine's morph multiplies the echo path by
            // exactly that level.
            const auto sumSquares = [](const std::vector<float>& samples) {
                double total = 0.0;
                for (const float sample : samples)
                {
                    total += static_cast<double>(sample) * sample;
                }
                return total;
            };
            const auto readingOf = [](juce::AudioProcessorParameter* parameter) {
                return parameter != nullptr
                           ? parameter->getText(parameter->getValue(), 6)
                           : juce::String("?");
            };
            if (sumSquares(aOwn) <= 0.0)
            {
                ++silentEnds;
                silentNames << (silentNames.isEmpty() ? "" : " ")
                            << plugin->getProgramName(program) << " A (mix "
                            << readingOf(rowMixA) << ", echo " << readingOf(rowEchoA)
                            << ")";
            }
            if (sumSquares(bOwn) <= 0.0)
            {
                ++silentEnds;
                silentNames << (silentNames.isEmpty() ? "" : " ")
                            << plugin->getProgramName(program) << " B (mix "
                            << readingOf(rowMixB) << ", echo " << readingOf(rowEchoB)
                            << ")";
            }
        }

        // A relative difference cannot say whether an end is audible at all: an end a
        // thousandth of its sibling sits under the bar and is caught, but an end that is
        // nearly silent against a nearly silent sheet-only version differs by almost nothing
        // and reads as identical. Energy is the absolute measure, so every end is held to a
        // floor too, and every end's rms is printed as the evidence. -74 dBFS sits between the
        // two cases this table has already shown: Orbits' B end at its provisional seed was
        // 0.000109, inaudible against its own A end, and the quietest end the factory has now
        // is Centrifuge B at 0.000259.
        constexpr float kEndEnergyFloor = 2.0e-4f;
        const auto rmsOf = [](const std::vector<float>& samples) {
            double total = 0.0;
            for (const float sample : samples)
            {
                total += static_cast<double>(sample) * sample;
            }
            return samples.empty() ? 0.0f
                                   : static_cast<float>(std::sqrt(total / samples.size()));
        };
        // The 48 kHz reading of every end, in the order the loop below walks them - row by
        // row, A then B - so the two other rates can be held to it rather than to a number
        // copied out of a log.
        std::vector<float> endRms48;
        float quietestRms = 1.0e9f;
        juce::String quietestEnd;
        int deadEnds = 0;
        juce::String deadNames;
        juce::String endRmsText;
        for (std::size_t row = 0; row < rowResponses.size() && row < rowResponsesB.size();
             ++row)
        {
            for (std::size_t side = 0; side < 2; ++side)
            {
                const std::vector<float>& samples =
                    side == 0 ? rowResponses[row] : rowResponsesB[row];
                const juce::String end =
                    rowNames[static_cast<int>(row)] + (side == 0 ? " A" : " B");
                const float rms = rmsOf(samples);
                endRms48.push_back(rms);
                endRmsText << (endRmsText.isEmpty() ? "" : " ") << end << "="
                           << juce::String(static_cast<double>(rms), 5);
                if (rms < quietestRms)
                {
                    quietestRms = rms;
                    quietestEnd = end;
                }
                if (!(rms >= kEndEnergyFloor))
                {
                    ++deadEnds;
                    deadNames << (deadNames.isEmpty() ? "" : " ") << end << "="
                              << juce::String(static_cast<double>(rms), 5);
                }
            }
        }
        if (!rowNames.isEmpty())
        {
            juce::String deadDetail;
            if (!deadNames.isEmpty())
            {
                deadDetail = " - " + deadNames;
            }
            std::printf("program ends energy: quietest %s %.6f (%.1f dBFS), %d under the"
                        " floor%s\n",
                        quietestEnd.toRawUTF8(), static_cast<double>(quietestRms),
                        20.0 * std::log10(juce::jmax(1.0e-9f, quietestRms)), deadEnds,
                        deadDetail.toRawUTF8());
            std::printf("program ends rms: %s\n", endRmsText.toRawUTF8());
        }

        // A host's program list picks a row while another is loaded, and every capture above
        // starts from Init instead. Each row is therefore picked straight from a different row,
        // after checking that the pre-pick landed by the A delay the instance then holds. The
        // direct pick must play the same impulse response as the Init-first one: a program row
        // is absolute, and a host selecting a row should not depend on what was loaded before.
        float worstDirect = 0.0f;
        bool directStartedElsewhere = true;
        for (int program = 2; program < plugin->getNumPrograms(); ++program)
        {
            const int before = program == 2 ? plugin->getNumPrograms() - 1 : program - 1;
            std::vector<float> direct;
            const float held =
                response(before, program, 0.0f, Written::None, direct);
            const std::size_t row = static_cast<std::size_t>(program - 2);
            worstDirect = juce::jmax(worstDirect,
                                     waveformDifference(rowResponses[row], direct));
            if (std::abs(held - rowDelayA[static_cast<std::size_t>(before)]) > 1.0e-6f)
            {
                directStartedElsewhere = false;
            }
        }
        std::printf("program ends direct: worst %.6f, pre-pick %s (a row picked while another"
                    " was loaded)\n",
                    static_cast<double>(worstDirect),
                    directStartedElsewhere ? "held" : "missed");

        juce::String quietDetail;
        if (!quietNames.isEmpty())
        {
            quietDetail = " - " + quietNames;
        }
        std::printf("program ends audio: %d rows, A quietest %.6f, B quietest %.6f,"
                    " null %.6f, %d ends under the bar%s\n",
                    rowsHeard, static_cast<double>(worstA), static_cast<double>(worstB),
                    static_cast<double>(worstNull), quietEnds, quietDetail.toRawUTF8());
        juce::String silentDetail;
        if (!silentNames.isEmpty())
        {
            silentDetail = " - " + silentNames;
        }
        std::printf("program ends silent: %d end%s%s\n", silentEnds,
                    silentEnds == 1 ? "" : "s", silentDetail.toRawUTF8());
        std::printf("program ends name layer: %s\n", rowText.toRawUTF8());
        juce::String collapsedDetail;
        if (!collapsedNames.isEmpty())
        {
            collapsedDetail = " below it: " + collapsedNames;
        }
        std::printf("program ends middle: worst %.6f, %d below the bar%s\n",
                    static_cast<double>(worstMiddle), collapsedRows,
                    collapsedDetail.toRawUTF8());
        programEndsAudible = rowsHeard == 16 && quietEnds == 0 && silentEnds == 0 &&
                             deadEnds == 0 && worstNull <= 1.0e-6f &&
                             worstDirect <= 1.0e-6f && directStartedElsewhere &&
                             worstMiddle >= kEndsApartBar &&
                             nameParameters.size() == kNameSettings.size();

        // One end's rows against each other: every pair in both orderings, the lower kept so a
        // level difference cannot hide a pair that one direction reads as identical. A passing
        // end's line is the evidence - its closest pair and how far apart that is - and the
        // answer is whether every pair cleared the bar.
        const auto rowsApart = [&rowNames, &waveformDifference](
                                   const char* end,
                                   const std::vector<std::vector<float>>& responses) {
            const std::size_t rows = responses.size();
            float closest = 1.0e9f;
            juce::String closestText;
            int closePairs = 0;
            juce::String closeText;
            for (std::size_t first = 0; first < rows; ++first)
            {
                for (std::size_t second = first + 1; second < rows; ++second)
                {
                    const float apart = juce::jmin(
                        waveformDifference(responses[first], responses[second]),
                        waveformDifference(responses[second], responses[first]));
                    if (apart < closest)
                    {
                        closest = apart;
                        closestText = rowNames[static_cast<int>(first)] + " / " +
                                      rowNames[static_cast<int>(second)];
                    }
                    if (!(apart >= kRowsApartBar))
                    {
                        ++closePairs;
                        closeText << (closeText.isEmpty() ? "" : " ")
                                  << rowNames[static_cast<int>(first)] << "/"
                                  << rowNames[static_cast<int>(second)] << "="
                                  << juce::String(static_cast<double>(apart), 3);
                    }
                }
            }

            juce::String detail;
            if (!closeText.isEmpty())
            {
                detail = " under the bar: " + closeText;
            }
            std::printf("program rows apart %s: %d pairs, closest %s=%.6f,"
                        " %d too close%s\n",
                        end, static_cast<int>(rows * (rows - 1) / 2),
                        closestText.toRawUTF8(), static_cast<double>(closest), closePairs,
                        detail.toRawUTF8());
            return closePairs == 0;
        };

        const bool apartA = rowsApart("A", rowResponses);
        const bool apartB = rowsApart("B", rowResponsesB);
        programRowsDistinct = rowResponses.size() == 16 && rowResponsesB.size() == 16 &&
                              apartA && apartB;

        // The bar above only asks that each row's layer be audible, and pinning the pair's
        // larger end hid the other half: Orbits' B end was covered by its A end's 2.013 while
        // it rendered nothing, so a regression in either half would not have appeared here as
        // a diff at all. Both ends of every row are committed and compared, as the parameter
        // ids and the row values are. The measurement is deterministic - the repeat reads 0
        // every run - so the tolerance covers float accumulation in one sum, not a real change,
        // and 1e-3 is 0.2% of the quietest end in the table.
        constexpr float kPinnedTolerance = 1.0e-3f;
        const juce::File golden{MORPHFX_NAME_LAYER_FILE};
        if (golden.existsAsFile())
        {
            struct Pinned
            {
                juce::String name;
                char side{'a'};
                float value{0.0f};
            };

            std::vector<Pinned> pinned;
            juce::String readError;
            for (const auto& line : juce::StringArray::fromLines(golden.loadFileAsString()))
            {
                const juce::String trimmed = line.trim();
                if (trimmed.isEmpty() || trimmed.startsWithChar('#'))
                {
                    continue;
                }

                // A line is "<row> <end> <value>": the value comes last and the end is the
                // token before it, so a row name carrying a space would still parse.
                const int split = trimmed.lastIndexOfChar(' ');
                if (split <= 0)
                {
                    readError = "a pinned line carries no value: " + trimmed;
                    break;
                }
                const juce::String heading = trimmed.substring(0, split).trim();
                const int endSplit = heading.lastIndexOfChar(' ');
                if (endSplit <= 0)
                {
                    readError = "a pinned line names no end: " + trimmed;
                    break;
                }
                const juce::String end = heading.substring(endSplit + 1).trim();
                if (end != "a" && end != "b")
                {
                    readError = "a pinned line's end is not a or b: " + trimmed;
                    break;
                }
                Pinned entry;
                entry.name = heading.substring(0, endSplit).trim();
                entry.side = static_cast<char>(end[0]);
                entry.value = trimmed.substring(split + 1).trim().getFloatValue();
                pinned.push_back(entry);
            }

            // Which end each line accounts for, so a repeated line cannot stand in for a
            // missing one and one half of a row cannot cover the other: 32 entries with one
            // end twice would still read as 32.
            std::vector<bool> covered(static_cast<std::size_t>(rowNames.size()) * 2, false);
            int mismatched = 0;
            juce::String mismatchText;
            if (readError.isNotEmpty())
            {
                ++mismatched;
                mismatchText << " " << readError;
            }

            for (const Pinned& entry : pinned)
            {
                const int index = rowNames.indexOf(entry.name);
                if (index < 0)
                {
                    ++mismatched;
                    mismatchText << " " << entry.name << " is not a row";
                    continue;
                }
                const std::size_t slot =
                    static_cast<std::size_t>(index) * 2 + (entry.side == 'b' ? 1 : 0);
                if (covered[slot])
                {
                    ++mismatched;
                    mismatchText << " " << entry.name << " " << entry.side << " is repeated";
                    continue;
                }
                covered[slot] = true;

                const std::vector<float>& movedEnds =
                    entry.side == 'b' ? rowMovedB : rowMovedA;
                const float played = movedEnds[static_cast<std::size_t>(index)];
                if (std::abs(played - entry.value) > kPinnedTolerance)
                {
                    ++mismatched;
                    if (mismatched <= 5)
                    {
                        mismatchText << " " << entry.name << " " << entry.side << " pinned "
                                     << juce::String(static_cast<double>(entry.value), 6)
                                     << " plays "
                                     << juce::String(static_cast<double>(played), 6);
                    }
                }
            }

            int endsCovered = 0;
            juce::String missingText;
            for (std::size_t slot = 0; slot < covered.size(); ++slot)
            {
                if (covered[slot])
                {
                    ++endsCovered;
                    continue;
                }
                missingText << (missingText.isEmpty() ? "" : " ")
                            << rowNames[static_cast<int>(slot / 2)] << " "
                            << (slot % 2 == 0 ? "a" : "b");
            }
            juce::String missingDetail;
            if (!missingText.isEmpty())
            {
                missingDetail = " - missing " + missingText;
            }
            nameLayerPinned =
                endsCovered == static_cast<int>(covered.size()) && mismatched == 0;
            std::printf("program ends pinned: %d entries, %d of %d ends covered with %s,"
                        " %d mismatched%s%s\n",
                        static_cast<int>(pinned.size()), endsCovered,
                        static_cast<int>(covered.size()), golden.getFileName().toRawUTF8(),
                        mismatched, mismatchText.toRawUTF8(), missingDetail.toRawUTF8());
        }
        else
        {
            std::printf("no pinned name-layer table at %s\n",
                        golden.getFullPathName().toRawUTF8());
        }

        // Every audio measurement above holds the rate at 48 kHz, and the engine sizes its
        // delay lines, module memory and LFO periods from the rate a host prepares it with.
        // Two more rates are therefore loaded and each of the 32 factory ends played again: the
        // same input, the same 512-frame blocks, and the same length in seconds, because the
        // tail of a fixed patch is fixed in time and not in samples. The input is a steady 1 kHz
        // tone and not the one-sample click above: a single sample carries half the energy per
        // second at twice the rate, so against a 48 kHz click every end read 1/sqrt(2) = 0.71
        // at 96 kHz before the engine was asked. A tone has the same power per second at every
        // rate, so the reading compares the patch. The 48 kHz pass is the reference of its tone,
        // and each other rate is held to it within 1 dB; an end that a wrongly sized delay or a
        // misplaced read pointer collapses reads 0 at any rate, and the end that is quietest
        // must stay the same end at every rate.
        {
            struct RateCase
            {
                double rate;
            };
            constexpr RateCase kRates[] = {{48000.0}, {44100.0}, {96000.0}};
            // The tone carries the same power per second at every rate, so a patch whose level
            // law, damping and module memory follow the rate reads the same number at each. The
            // band is 1 dB either way, which is the bar this slice sets.
            constexpr float kRateBandLow = 0.891f;
            constexpr float kRateBandHigh = 1.122f;
            constexpr int kRateCount = static_cast<int>(sizeof(kRates) / sizeof(kRates[0]));
            int ratesPlayed = 0;
            int endsMoved = 0;
            juce::String movedText;
            // The 48 kHz readings of the tone, in the order the two loops below walk the ends,
            // and the end that is quietest there: the others must leave the same end quietest.
            std::vector<float> toneRms48;
            juce::String quietestAtReference;

            for (const RateCase& test : kRates)
            {
                juce::String loadError;
                std::unique_ptr<juce::AudioPluginInstance> atRate =
                    MorphFXChecks::instantiate(formats, bundle, test.rate, kBlockSize,
                                               loadError);
                if (atRate == nullptr)
                {
                    ++endsMoved;
                    movedText << (movedText.isEmpty() ? "" : " ") << juce::String(test.rate, 0)
                              << " Hz: " << loadError;
                    continue;
                }

                MorphFXChecks::enableMainBuses(*atRate);
                atRate->prepareToPlay(test.rate, kBlockSize);
                auto* const ratePosition =
                    MorphFXChecks::findParameter(*atRate, "9", "Morph Position");
                if (ratePosition == nullptr)
                {
                    ++endsMoved;
                    movedText << (movedText.isEmpty() ? "" : " ") << juce::String(test.rate, 0)
                              << " Hz: no Morph Position";
                    continue;
                }

                // The 1.88 s the 48 kHz capture covers, in whole blocks of the same size, so
                // both readings average over the same span of the tail.
                const int blocks = static_cast<int>(std::lround(
                    static_cast<double>(kImpulseBlocks) * test.rate / kSampleRate));
                juce::AudioBuffer<float> rateBuffer(click.getNumChannels(), kBlockSize);
                // The tone's phase is carried across blocks, so it is continuous at every rate
                // and its level is the level a player hears.
                constexpr double kRateToneHz = 1000.0;
                constexpr float kRateToneAmplitude = 0.25f;
                juce::MidiBuffer rateMidi;
                const auto rateDeliver = [&]() {
                    rateBuffer.clear();
                    atRate->processBlock(rateBuffer, rateMidi);
                };

                float lowest = 1.0e9f;
                float highest = 0.0f;
                float quietestAtRate = 1.0e9f;
                juce::String quietestName;
                int dead = 0;
                juce::String rateDead;
                std::size_t index = 0;
                for (int program = 2; program < atRate->getNumPrograms(); ++program)
                {
                    for (int side = 0; side < 2; ++side)
                    {
                        // The same reset and delivery the 48 kHz capture makes: a program
                        // change and a parameter write are queued for the next block, and a
                        // reset starts the tail from nothing.
                        atRate->setCurrentProgram(0);
                        rateDeliver();
                        atRate->setCurrentProgram(program);
                        rateDeliver();
                        // The end keeps the depth its program stores: the sweep asks whether
                        // the delay, the feedback, the damping, the room, the shifter and the
                        // moving read all leave the same level at every rate. Holding the depth
                        // at 0 was a narrower question, and an experiment that changed how often
                        // the modulation was resolved moved the end named Sweep A to 0.35x at
                        // 96 kHz without this sweep noticing.
                        ratePosition->setValueNotifyingHost(side == 0 ? 0.0f : 1.0f);
                        rateDeliver();
                        atRate->reset();

                        double total = 0.0;
                        std::size_t count = 0;
                        long long toneFrame = 0;
                        for (int block = 0; block < blocks; ++block)
                        {
                            rateBuffer.clear();
                            for (int frame = 0; frame < kBlockSize; ++frame, ++toneFrame)
                            {
                                const double phase = 2.0 * juce::MathConstants<double>::pi *
                                                     kRateToneHz *
                                                     static_cast<double>(toneFrame) / test.rate;
                                const float tone =
                                    kRateToneAmplitude * static_cast<float>(std::sin(phase));
                                for (int ch = 0; ch < rateBuffer.getNumChannels(); ++ch)
                                {
                                    rateBuffer.setSample(ch, frame, tone);
                                }
                            }
                            atRate->processBlock(rateBuffer, rateMidi);
                            const float* const samples = rateBuffer.getReadPointer(0);
                            for (int frame = 0; frame < kBlockSize; ++frame)
                            {
                                total += static_cast<double>(samples[frame]) * samples[frame];
                                ++count;
                            }
                        }

                        const float rms =
                            static_cast<float>(std::sqrt(total / static_cast<double>(count)));
                        const juce::String end =
                            atRate->getProgramName(program) + (side == 0 ? " A" : " B");
                        if (rms < quietestAtRate)
                        {
                            quietestAtRate = rms;
                            quietestName = end;
                        }
                        if (test.rate == 48000.0)
                        {
                            // The first rate is the reading the others are held to, and the same
                            // tone is its input: a level that moves between rates is the
                            // engine's, because the signal carries the same power per second.
                            if (index < toneRms48.size())
                            {
                                toneRms48[index] = rms;
                            }
                            else
                            {
                                toneRms48.push_back(rms);
                            }
                        }
                        else if (index < toneRms48.size())
                        {
                            const float reference = toneRms48[index];
                            const float ratio = rms / juce::jmax(1.0e-9f, reference);
                            lowest = juce::jmin(lowest, ratio);
                            highest = juce::jmax(highest, ratio);
                            if (ratio < kRateBandLow || ratio > kRateBandHigh)
                            {
                                ++endsMoved;
                                movedText << (movedText.isEmpty() ? "" : " ")
                                          << juce::String(test.rate, 0) << " Hz " << end << "="
                                          << juce::String(static_cast<double>(rms), 6)
                                          << " against "
                                          << juce::String(static_cast<double>(reference), 6)
                                          << " (" << juce::String(ratio, 2) << "x)";
                            }
                        }
                        else
                        {
                            ++endsMoved;
                            movedText << (movedText.isEmpty() ? "" : " ")
                                      << juce::String(test.rate, 0) << " Hz " << end
                                      << " has no 48 kHz tone reading";
                        }
                        if (rms <= 0.0f)
                        {
                            ++dead;
                            rateDead << (rateDead.isEmpty() ? "" : " ") << end;
                        }
                        ++index;
                    }
                }

                juce::String deadDetail;
                if (!rateDead.isEmpty())
                {
                    deadDetail = " - " + rateDead;
                }
                if (test.rate == 48000.0)
                {
                    quietestAtReference = quietestName;
                    std::printf("sample rate 48000 (reference): %d ends, the tone readings"
                                " every other rate is held to, quietest %s, %d silent%s\n",
                                static_cast<int>(index), quietestName.toRawUTF8(), dead,
                                deadDetail.toRawUTF8());
                }
                else
                {
                    std::printf("sample rate %.0f: %d ends, levels %.2fx to %.2fx of the 48 kHz"
                                " reading, quietest %s, %d silent%s\n",
                                test.rate, static_cast<int>(index),
                                static_cast<double>(lowest), static_cast<double>(highest),
                                quietestName.toRawUTF8(), dead, deadDetail.toRawUTF8());
                    if (quietestName != quietestAtReference)
                    {
                        ++endsMoved;
                        movedText << (movedText.isEmpty() ? "" : " ")
                                  << juce::String(test.rate, 0) << " Hz quietest is "
                                  << quietestName << ", not " << quietestAtReference;
                    }
                }
                ++ratesPlayed;
                atRate->releaseResources();
            }

            sampleRatesMatch =
                ratesPlayed == kRateCount && endsMoved == 0;
            juce::String movedDetail;
            if (!movedText.isEmpty())
            {
                movedDetail = " - " + movedText;
            }
            std::printf("sample rates: 48 kHz and %d more played, %d ends outside the band%s\n",
                        ratesPlayed, endsMoved, movedDetail.toRawUTF8());
        }

        // A host can put the plugin on a mono track, and the patch must still be heard. The
        // same program at A plays the same 1 kHz tone for the same time through an instance
        // configured for one channel and one configured for two, and the mono reading is held
        // to one channel of the stereo reading: a mono track has one speaker to carry it.
        {
            constexpr float kMonoBarLow = 0.891f;
            constexpr float kMonoBarHigh = 1.122f;
            constexpr double kMonoToneHz = 1000.0;
            constexpr float kMonoToneAmplitude = 0.25f;
            constexpr int kMonoBlocks = 176;

            const auto playOneChannel = [&](bool mono, float& level, int& channels,
                                            juce::String& why) {
                level = 0.0f;
                channels = 0;
                juce::String loadError;
                std::unique_ptr<juce::AudioPluginInstance> instance =
                    MorphFXChecks::instantiate(formats, bundle, kSampleRate, kBlockSize,
                                               loadError);
                if (instance == nullptr)
                {
                    why = loadError;
                    return;
                }
                MorphFXChecks::enableMainBuses(*instance);
                if (mono)
                {
                    instance->setPlayConfigDetails(1, 1, kSampleRate, kBlockSize);
                }
                instance->prepareToPlay(kSampleRate, kBlockSize);
                channels = instance->getTotalNumOutputChannels();
                auto* const position =
                    MorphFXChecks::findParameter(*instance, "9", "Morph Position");
                int presetIndex = -1;
                for (int program = 0; program < instance->getNumPrograms(); ++program)
                {
                    if (instance->getProgramName(program) == "Reflexion")
                    {
                        presetIndex = program;
                        break;
                    }
                }
                if (position == nullptr || presetIndex < 0 || channels < 1)
                {
                    why = position == nullptr ? "no Morph Position"
                                              : (presetIndex < 0 ? "no program"
                                                                 : "no output channel");
                    return;
                }

                juce::AudioBuffer<float> buffer(channels, kBlockSize);
                juce::MidiBuffer midi;
                const auto deliver = [&]() {
                    buffer.clear();
                    instance->processBlock(buffer, midi);
                };
                instance->setCurrentProgram(0);
                deliver();
                instance->setCurrentProgram(presetIndex);
                deliver();
                position->setValueNotifyingHost(0.0f);
                deliver();
                instance->reset();

                double total = 0.0;
                long long toneFrame = 0;
                for (int block = 0; block < kMonoBlocks; ++block)
                {
                    buffer.clear();
                    for (int frame = 0; frame < kBlockSize; ++frame, ++toneFrame)
                    {
                        const double phase = 2.0 * juce::MathConstants<double>::pi *
                                             kMonoToneHz *
                                             static_cast<double>(toneFrame) / kSampleRate;
                        const float tone =
                            kMonoToneAmplitude * static_cast<float>(std::sin(phase));
                        for (int ch = 0; ch < channels; ++ch)
                        {
                            buffer.setSample(ch, frame, tone);
                        }
                    }
                    instance->processBlock(buffer, midi);
                    const float* const samples = buffer.getReadPointer(0);
                    for (int frame = 0; frame < kBlockSize; ++frame)
                    {
                        total += static_cast<double>(samples[frame]) * samples[frame];
                    }
                }
                instance->releaseResources();
                why.clear();
                level = static_cast<float>(
                    std::sqrt(total / static_cast<double>(kMonoBlocks * kBlockSize)));
            };

            int monoChannels = 0;
            int stereoChannels = 0;
            float monoLevel = 0.0f;
            float stereoLevel = 0.0f;
            juce::String monoWhy, stereoWhy;
            playOneChannel(true, monoLevel, monoChannels, monoWhy);
            playOneChannel(false, stereoLevel, stereoChannels, stereoWhy);
            const float monoRatio = stereoLevel > 0.0f ? monoLevel / stereoLevel : 0.0f;
            const bool monoWorks =
                monoWhy.isEmpty() && stereoWhy.isEmpty() && monoChannels == 1 &&
                stereoChannels >= 2 && monoRatio >= kMonoBarLow && monoRatio <= kMonoBarHigh;
            juce::String monoDetail;
            if (!monoWorks)
            {
                if (monoWhy.isNotEmpty() || stereoWhy.isNotEmpty())
                {
                    monoDetail = " - " + (monoWhy.isNotEmpty() ? monoWhy : stereoWhy);
                }
                else if (monoChannels != 1)
                {
                    monoDetail = " - the mono instance has " + juce::String(monoChannels) +
                                 " outputs";
                }
            }
            std::printf("mono host: %d out reads %.3fx of the stereo left, %.4f against %.4f,"
                        " bar %.2f to %.2f%s%s\n",
                        monoChannels, static_cast<double>(monoRatio),
                        static_cast<double>(monoLevel), static_cast<double>(stereoLevel),
                        static_cast<double>(kMonoBarLow), static_cast<double>(kMonoBarHigh),
                        monoWorks ? "" : " MISMATCH", monoDetail.toRawUTF8());
            monoHostWorks = monoWorks;
        }

        // The level sweep above cannot say whether a delay line was sized for the rate: with
        // the plugin prepared at 48 kHz while the host says 96 kHz, the ends read 0.71x to
        // 0.73x of their 48 kHz level, and prepared at 96 kHz they read 0.45x to 0.70x, so a
        // band wide enough for one passes the other. Time can say it. One end is set by hand to
        // a patch with a 120 ms echo, no feedback, no modulation and a fully wet mix, and the
        // first echo is timed at each rate: 120 ms is 120 ms at any rate, and a delay length in
        // samples that ignored the rate lands at 60 ms or 240 ms.
        {
            constexpr double kProbeDelayMs = 120.0;
            constexpr double kProbeToleranceMs = 1.0;
            constexpr double kProbeThreshold = 1.0e-4;  // the first echo is far above this
            int probeFailed = 0;
            juce::String probeText;
            for (const double rate : {48000.0, 44100.0, 96000.0})
            {
                juce::String loadError;
                std::unique_ptr<juce::AudioPluginInstance> probe =
                    MorphFXChecks::instantiate(formats, bundle, rate, kBlockSize, loadError);
                if (probe == nullptr)
                {
                    ++probeFailed;
                    probeText << (probeText.isEmpty() ? "" : ", ") << juce::String(rate, 0)
                              << " Hz: " << loadError;
                    continue;
                }

                MorphFXChecks::enableMainBuses(*probe);
                probe->prepareToPlay(rate, kBlockSize);
                probe->setCurrentProgram(0);

                // The program change is queued for the next block and would land on top of the
                // writes below, so it is delivered first: Init is loaded, then the patch is
                // written over it, then delivered in turn.
                juce::AudioBuffer<float> probeBuffer(click.getNumChannels(), kBlockSize);
                juce::MidiBuffer probeMidi;
                probeBuffer.clear();
                probe->processBlock(probeBuffer, probeMidi);

                // The recipe the mix and tempo checks already use for one wet repeat with no
                // feedback or modulation, Position at the A end: it writes both ends and the
                // morph pair's own controls, which is more than a delay probe needs, but it is
                // the patch those checks have measured, so a failure here is the rate's.
                prepareWetPatch(*probe);
                setSideParameter(*probe, 'a', MorphFX::ParameterId::DelayTimeAMs,
                                 static_cast<float>(kProbeDelayMs));

                probeBuffer.clear();
                probe->processBlock(probeBuffer, probeMidi);  // hand the writes over
                probe->reset();

                const int probeBlocks =
                    static_cast<int>(std::lround(0.35 * rate / kBlockSize)) + 2;
                double probePeak = 0.0;
                int found = -1;
                for (int block = 0; block < probeBlocks && found < 0; ++block)
                {
                    probeBuffer.clear();
                    if (block == 0)
                    {
                        probeBuffer.makeCopyOf(click);
                    }
                    probe->processBlock(probeBuffer, probeMidi);
                    for (int frame = 0; frame < kBlockSize; ++frame)
                    {
                        const double sample = probeBuffer.getSample(0, frame);
                        probePeak = juce::jmax(probePeak, std::abs(sample));
                        if (found < 0 && std::abs(sample) > kProbeThreshold)
                        {
                            found = block * kBlockSize + frame;
                        }
                    }
                }

                const double timeMs = found < 0 ? -1.0 : 1000.0 * found / rate;
                const bool heard =
                    found >= 0 && std::abs(timeMs - kProbeDelayMs) <= kProbeToleranceMs;
                if (!heard)
                {
                    ++probeFailed;
                    probeText << (probeText.isEmpty() ? "" : ", ") << juce::String(rate, 0)
                              << " Hz: "
                              << (found < 0 ? juce::String("no echo")
                                            : juce::String(timeMs, 2) + " ms");
                }
                const auto textOf = [&probe](const char* name) {
                    auto* const parameter = MorphFXChecks::findParameter(*probe, name, name);
                    return parameter != nullptr
                               ? parameter->getText(parameter->getValue(), 32)
                               : juce::String("?");
                };
                std::printf("delay time %.0f Hz: %.2f ms%s - delay %s, echo %s, mix %s,"
                            " position %s, peak %.6f\n",
                            rate, timeMs, heard ? "" : " MISMATCH",
                            textOf("A: Delay A").toRawUTF8(),
                            textOf("A: Echo FX").toRawUTF8(), textOf("A: Mix").toRawUTF8(),
                            textOf("Morph Position").toRawUTF8(), probePeak);
                probe->releaseResources();
            }

            sampleRatesMatch = sampleRatesMatch && probeFailed == 0;
            juce::String probeDetail;
            if (!probeText.isEmpty())
            {
                probeDetail = " - " + probeText;
            }
            std::printf("delay time: %.0f ms at 48, 44.1 and 96 kHz, %d wrong%s\n",
                        kProbeDelayMs, probeFailed, probeDetail.toRawUTF8());
        }

        plugin->setCurrentProgram(0);
        mixPosition->setValueNotifyingHost(0.0f);
    }

    // The program index travels with the state: saving Pair 11 and reopening the project must
    // report Pair 11 again, which is the index written beside the parameters rather than
    // anything inferred from the values.
    bool programIndexSurvives = false;
    {
        constexpr int kSavedProgram = 12; // 0 Init, 1 Slapback, then 1 + the pair number
        plugin->setCurrentProgram(kSavedProgram);
        const juce::String savedName = plugin->getProgramName(kSavedProgram);

        juce::MemoryBlock programState;
        plugin->getStateInformation(programState);

        juce::String programError;
        if (std::unique_ptr<juce::AudioPluginInstance> second =
                instantiate(formats, bundle, programError))
        {
            MorphFXChecks::enableMainBuses(*second);
            second->setStateInformation(programState.getData(),
                                        static_cast<int>(programState.getSize()));
            const int recalledProgram = second->getCurrentProgram();
            const juce::String recalledName = second->getProgramName(recalledProgram);
            programIndexSurvives = recalledProgram == kSavedProgram && recalledName == savedName;

            std::printf("program index: saved %d (%s) in %d bytes, recalled %d (%s)%s\n",
                        kSavedProgram, savedName.toRawUTF8(),
                        static_cast<int>(programState.getSize()), recalledProgram,
                        recalledName.toRawUTF8(), programIndexSurvives ? "" : " MISMATCH");
        }
        else
        {
            std::printf("program index: fresh instance failed to load: %s\n",
                        programError.toRawUTF8());
        }

        plugin->setCurrentProgram(0);
    }

    // The bank's three state paths, through the host's state handling rather than the
    // processor's: a hosted VST3 keeps the component's bytes base64-encoded under
    // <IComponent>, so each path is built by editing the plugin state and putting it back into
    // the wrapper, then handed to a fresh instance's setStateInformation() - the call a host
    // makes when it opens a project. What comes back is read from that instance's next save,
    // because a hosted plugin exposes no bank of its own.
    bool registerStatePaths = false;
    {
        juce::String baselineError, missingError, futureError, truncatedError;
        auto baseline = instantiate(formats, bundle, baselineError);
        auto missing = instantiate(formats, bundle, missingError);
        auto future = instantiate(formats, bundle, futureError);
        auto truncated = instantiate(formats, bundle, truncatedError);

        if (baseline != nullptr && missing != nullptr && future != nullptr && truncated != nullptr)
        {
            for (juce::AudioProcessor* const instance :
                 {baseline.get(), missing.get(), future.get(), truncated.get()})
            {
                MorphFXChecks::enableMainBuses(*instance);
            }

            // A value the load must overwrite: if it survives, setStateInformation() never
            // reached the instance and nothing else below says anything about the bank.
            auto* const missingProbe = findParameter(*missing, "a0", "A: Delay A");
            if (missingProbe != nullptr)
            {
                missingProbe->setValueNotifyingHost(0.9f);
            }

            // A truncated row's missing attributes fall back to the effect its slot ships
            // with, and the dump is where that effect comes from: the expectation is read
            // through the same function that builds the bank, not re-derived here. Slot 5 is
            // preset 6A, which no source fills today, so it currently equals the neutral
            // effect - the check must not depend on that staying true.
            // The tempo is the one a hosted instance starts with: no playhead has moved it.
            constexpr int kTruncatedSlot = 5;
            const PluginProcessor::Register shipped =
                PluginProcessor::shippedRegister(kTruncatedSlot, 65.0);

            juce::MemoryBlock baseState;
            baseline->getStateInformation(baseState);
            const juce::MemoryBlock basePlugin = componentStateBytes(baseState);
            const std::unique_ptr<juce::XmlElement> baseXml =
                juce::AudioProcessor::getXmlFromBinary(basePlugin.getData(),
                                                       static_cast<int>(basePlugin.getSize()));
            const std::unique_ptr<juce::XmlElement> baseHostXml =
                juce::AudioProcessor::getXmlFromBinary(baseState.getData(),
                                                       static_cast<int>(baseState.getSize()));

            const auto savedPluginXml = [](const juce::MemoryBlock& hostState) {
                const juce::MemoryBlock pluginBytes = componentStateBytes(hostState);
                return juce::AudioProcessor::getXmlFromBinary(
                    pluginBytes.getData(), static_cast<int>(pluginBytes.getSize()));
            };

            const auto buildPath = [&baseHostXml, &baseXml](auto&& edit, juce::MemoryBlock& out) {
                if (baseXml == nullptr || baseHostXml == nullptr)
                {
                    return false;
                }
                auto modified = std::make_unique<juce::XmlElement>(*baseXml);
                edit(*modified);
                out = hostStateWithPluginState(*baseHostXml, *modified);
                return out.getSize() > 0;
            };

            juce::MemoryBlock missingState, futureState, truncatedState;
            const bool built =
                buildPath(
                    [](juce::XmlElement& xml) {
                        if (auto* registers = xml.getChildByName("REGISTERS"))
                        {
                            xml.removeChildElement(registers, true);
                        }
                    },
                    missingState) &&
                buildPath(
                    [](juce::XmlElement& xml) {
                        if (auto* registers = xml.getChildByName("REGISTERS"))
                        {
                            registers->setAttribute("version", 2);
                            registers->deleteAllChildElements();
                            auto* row = registers->createNewChildElement("REGISTER");
                            row->setAttribute("index", kTruncatedSlot);
                            row->setAttribute("p0", 300.0);
                        }
                    },
                    futureState) &&
                buildPath(
                    [](juce::XmlElement& xml) {
                        if (auto* registers = xml.getChildByName("REGISTERS"))
                        {
                            registers->deleteAllChildElements();
                            auto* row = registers->createNewChildElement("REGISTER");
                            row->setAttribute("index", kTruncatedSlot);
                            row->setAttribute("p0", 300.0);
                        }
                    },
                    truncatedState);

            const auto roundTrip = [&savedPluginXml](juce::AudioProcessor& instance,
                                                     const juce::MemoryBlock& state) {
                instance.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
                juce::MemoryBlock resaved;
                instance.getStateInformation(resaved);
                return savedPluginXml(resaved);
            };

            // A fresh instance holds the same defaults as the baseline, so "the parameters
            // recalled" cannot tell a load from a no-op. One value is moved away from its
            // default before each load and has to come back, which is what says the state
            // reached the component; the bank rows then say what the reader did with it.
            const juce::String probeName("A: Delay A");
            const float probeTarget = [&baseline, &probeName] {
                auto* const parameter = findParameter(*baseline, "a0", probeName);
                return parameter != nullptr ? parameter->getValue() : -1.0f;
            }();
            const float probeValue = probeTarget > 0.5f ? 0.1f : 0.9f;
            const auto probe = [&probeName](juce::AudioProcessor& instance, float value) {
                if (auto* parameter = findParameter(instance, "a0", probeName))
                {
                    parameter->setValueNotifyingHost(value);
                }
            };
            const auto probeRecalled = [&probeName, probeTarget](juce::AudioProcessor& instance) {
                auto* const parameter = findParameter(instance, "a0", probeName);
                return parameter != nullptr &&
                       std::abs(parameter->getValue() - probeTarget) < 1.0e-4f;
            };
            // The two ignored paths are loaded over an instance that already holds a slot, so
            // "the bank is unchanged" cannot be satisfied by a reader that never touched the
            // bank: a load that skipped the reset would keep this row.
            const auto seed = [](juce::AudioProcessor& instance, const juce::MemoryBlock& state) {
                instance.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
            };
            seed(*missing, truncatedState);
            seed(*future, truncatedState);

            probe(*missing, probeValue);
            probe(*future, probeValue);
            probe(*truncated, probeValue);

            const std::unique_ptr<juce::XmlElement> missingXml =
                roundTrip(*missing, missingState);
            const std::unique_ptr<juce::XmlElement> futureXml = roundTrip(*future, futureState);
            const std::unique_ptr<juce::XmlElement> truncatedXml =
                roundTrip(*truncated, truncatedState);

            // No element, and a version this build does not know: both must leave the bank as
            // the instance started, so the next save matches the baseline's bank exactly. That
            // is also what proves the unknown version's row was not adopted.
            const bool missingPath =
                probeRecalled(*missing) && sameBank(baseXml.get(), missingXml.get());
            const bool futurePath =
                probeRecalled(*future) && sameBank(baseXml.get(), futureXml.get());

            bool truncatedPath = probeRecalled(*truncated);
            bool keepsValue = false;
            bool fillsNeutral = true;
            int truncatedRows = 0;
            if (truncatedXml != nullptr)
            {
                if (auto* registers = truncatedXml->getChildByName("REGISTERS"))
                {
                    truncatedRows = registers->getNumChildElements();
                    for (int i = 0; i < registers->getNumChildElements(); ++i)
                    {
                        auto* const row = registers->getChildElement(i);
                        if (row->getIntAttribute("index", -1) != kTruncatedSlot)
                        {
                            continue;
                        }
                        keepsValue =
                            std::abs(row->getDoubleAttribute("p0", -1.0) - 300.0) < 1.0e-3;
                        for (std::size_t p = 1; p < PluginProcessor::kProgramParameterCount; ++p)
                        {
                            const juce::String key = "p" + juce::String(static_cast<int>(p));
                            if (!row->hasAttribute(key) ||
                                std::abs(row->getDoubleAttribute(key, -1.0e9) -
                                         static_cast<double>(shipped[p])) > 1.0e-3)
                            {
                                fillsNeutral = false;
                            }
                        }
                    }
                }
            }
            // The row the truncated state named is the only one the starting bank did not
            // have; every other row must still be there.
            int baseRows = 0;
            int baseHasSlot5 = 0;
            if (auto* const registers = bankOf(baseXml.get()))
            {
                baseRows = registers->getNumChildElements();
                for (int i = 0; i < registers->getNumChildElements(); ++i)
                {
                    if (registers->getChildElement(i)->getIntAttribute("index", -1) == 5)
                    {
                        baseHasSlot5 = 1;
                    }
                }
            }
            const bool rowsMatch = truncatedRows == baseRows + (baseHasSlot5 == 0 ? 1 : 0);

            truncatedPath = truncatedPath && keepsValue && fillsNeutral && rowsMatch;

            registerStatePaths =
                built && missingPath && futurePath && truncatedPath;
            std::printf("register state: missing=%s unknown_version=%s truncated=%s"
                        " (kept=%s, filled=%s, rows %d of %d+1)\n",
                        missingPath ? "ok" : "FAILED", futurePath ? "ok" : "FAILED",
                        truncatedPath ? "ok" : "FAILED", keepsValue ? "yes" : "no",
                        fillsNeutral ? "yes" : "no", truncatedRows, baseRows);
        }
        else
        {
            std::printf("register state: an instance failed to load: %s %s %s %s\n",
                        baselineError.toRawUTF8(), missingError.toRawUTF8(),
                        futureError.toRawUTF8(), truncatedError.toRawUTF8());
        }
    }

    // Latency (Phase 4 S6). The shifter is the only module that buffers, and it reports its L
    // only while it is engaged - 2400 frames at 48 kHz. An untouched patch is the 0 frames every
    // project has today; a change while running reaches the host through the message thread,
    // because processBlock() may not call setLatencySamples(); and a project that opens with
    // pitch engaged is told from prepareToPlay(), before the host runs a block.
    const auto setPitchLevel = [](juce::AudioProcessor& instance, float level) {
        if (auto* parameter = findParameter(instance, "a32", "A: Pitch Level"))
        {
            parameter->setValueNotifyingHost(
                MorphFX::normaliseParameter(MorphFX::ParameterId::PitchLevel, level));
        }
    };
    const auto pumpMessages = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil(20); };

    juce::AudioBuffer<float> latencyBuffer(2, kBlockSize * 8);
    latencyBuffer.clear();

    // Running: the level moves between blocks, so the block can only record the figure.
    setPitchLevel(*plugin, 1.0f);
    processAll(*plugin, latencyBuffer);
    pumpMessages();
    const int engagedLatency = plugin->getLatencySamples();

    setPitchLevel(*plugin, 0.0f);
    processAll(*plugin, latencyBuffer);
    pumpMessages();
    const int releasedLatency = plugin->getLatencySamples();

    // Prepared: a host loads the state first and prepares after, so the figure has to be right
    // before the first block rather than one ramp later.
    setPitchLevel(*plugin, 1.0f);
    juce::MemoryBlock engagedState;
    plugin->getStateInformation(engagedState);
    int preparedLatency = -1;
    juce::String preparedError;
    if (std::unique_ptr<juce::AudioPluginInstance> opened =
            instantiate(formats, bundle, preparedError))
    {
        MorphFXChecks::enableMainBuses(*opened);
        opened->setStateInformation(engagedState.getData(),
                                    static_cast<int>(engagedState.getSize()));
        opened->prepareToPlay(kSampleRate, kBlockSize);
        preparedLatency = opened->getLatencySamples();
    }
    else
    {
        std::printf("latency: a fresh instance failed to load: %s\n", preparedError.toRawUTF8());
    }

    // Back to an untouched patch, so the instance is left as the checks found it.
    setPitchLevel(*plugin, 0.0f);
    processAll(*plugin, latencyBuffer);
    pumpMessages();

    const bool latencyPath = idleLatency == 0 && engagedLatency == 2400 &&
                             releasedLatency == 0 && preparedLatency == 2400 &&
                             plugin->getLatencySamples() == 0;
    std::printf("latency: %d untouched, %d engaged, %d released, %d prepared%s\n",
                idleLatency, engagedLatency, releasedLatency, preparedLatency,
                latencyPath ? "" : " MISMATCH");

    // The curve family (S9) is a global control, not an A/B pair: one parameter, its default
    // the power law every patch before it used, its text the family's name, and a program load
    // writing Power beside the timing it derives (D11).
    bool curveFamilyWorks = false;
    juce::String defaultFamilyText("(no parameter)");
    juce::String smoothFamilyText("(no parameter)");
    juce::String ratedFamilyText("(no parameter)");
    juce::String unratedFamilyText("(no parameter)");
    if (auto* const family = findParameter(*plugin, "33", "Morph Curve Type"))
    {
        defaultFamilyText = family->getText(family->getDefaultValue(), 32);
        family->setValueNotifyingHost(1.0f);
        smoothFamilyText = family->getText(family->getValue(), 32);

        // Program 2 is the row with a pair of rates: its load is a Classic timing, and the
        // power family is the shape those two rates name, so the load writes Power with the
        // duration and curve it derives (D11).
        plugin->setCurrentProgram(2);
        ratedFamilyText = family->getText(family->getValue(), 32);

        // Program 0 has no rates, so it sets no timing and leaves the free one - family
        // included - where the host put it.
        family->setValueNotifyingHost(1.0f);
        plugin->setCurrentProgram(0);
        unratedFamilyText = family->getText(family->getValue(), 32);

        curveFamilyWorks = defaultFamilyText == "Power" && smoothFamilyText == "Smooth" &&
                           ratedFamilyText == "Power" && unratedFamilyText == "Smooth";
        family->setValueNotifyingHost(family->getDefaultValue());
    }
    std::printf("curve family: default \"%s\", 1 -> \"%s\", a rated load -> \"%s\", "
                "an unrated one -> \"%s\"%s\n",
                defaultFamilyText.toRawUTF8(), smoothFamilyText.toRawUTF8(),
                ratedFamilyText.toRawUTF8(), unratedFamilyText.toRawUTF8(),
                curveFamilyWorks ? "" : " MISMATCH");

    // Hearing an end without giving up the pair's position (1.4). The preview is a host
    // parameter rather than a window-only latch, because this is the binary a host loads: the
    // check drives the parameter the way a host does and measures the render. Every render is
    // its own instance reset, and the reference for "the B end" is a second instance the host
    // itself set to 1, so a comparison never leans on the first instance's own history.
    bool previewWorks = false;
    {
        constexpr int kPreviewBlocks = 94;  // about a second at 48 kHz
        constexpr float kPreviewPosition = 0.4f;

        const auto renderTone = [](juce::AudioPluginInstance& host) {
            juce::AudioBuffer<float> audio(2, kPreviewBlocks * kBlockSize);
            for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            {
                auto* samples = audio.getWritePointer(channel);
                for (int frame = 0; frame < audio.getNumSamples(); ++frame)
                {
                    const double seconds = static_cast<double>(frame) / kSampleRate;
                    samples[frame] = static_cast<float>(
                        0.25 * std::sin(juce::MathConstants<double>::twoPi * 220.0 * seconds));
                }
            }
            // reset() before every render: what is measured is the patch, not the tail the
            // render before it left in the delay lines.
            host.reset();
            processAll(host, audio);
            return audio;
        };

        juce::String previewError;
        std::unique_ptr<juce::AudioPluginInstance> pair =
            instantiate(formats, bundle, previewError);
        std::unique_ptr<juce::AudioPluginInstance> reference =
            instantiate(formats, bundle, previewError);
        juce::AudioProcessorParameter* morphPosition = nullptr;
        juce::AudioProcessorParameter* preview = nullptr;
        if (pair != nullptr && reference != nullptr)
        {
            MorphFXChecks::enableMainBuses(*pair);
            pair->prepareToPlay(kSampleRate, kBlockSize);
            MorphFXChecks::enableMainBuses(*reference);
            reference->prepareToPlay(kSampleRate, kBlockSize);
            morphPosition = findParameter(*pair, "9", "Morph Position");
            preview = findParameter(*pair, "34", "Preview");
        }

        if (morphPosition != nullptr && preview != nullptr)
        {
            juce::AudioProcessorParameter* const referencePosition =
                findParameter(*reference, "9", "Morph Position");
            // Off, A and B are 0, 1 and 2 of the parameter's 0..2 travel.
            const auto previewValue = [](int end) { return static_cast<float>(end) / 2.0f; };

            morphPosition->setValueNotifyingHost(kPreviewPosition);
            const juce::AudioBuffer<float> blend = renderTone(*pair);

            preview->setValueNotifyingHost(previewValue(1));
            const float positionWhilePreviewing = morphPosition->getValue();
            const juce::AudioBuffer<float> atA = renderTone(*pair);

            preview->setValueNotifyingHost(previewValue(2));
            const juce::AudioBuffer<float> atB = renderTone(*pair);

            // The two ends as the host itself sets them: the reference the preview must match.
            std::array<juce::AudioBuffer<float>, 2> ends;
            for (int end = 0; end < 2; ++end)
            {
                referencePosition->setValueNotifyingHost(static_cast<float>(end));
                ends[static_cast<std::size_t>(end)] = renderTone(*reference);
            }

            preview->setValueNotifyingHost(previewValue(0));
            const juce::AudioBuffer<float> released = renderTone(*pair);

            const double differsFromBlend = MorphFXChecks::levelsOf(atB, &blend).peak;
            const double aDifference = MorphFXChecks::levelsOf(atA, &ends[0]).peak;
            const double bDifference = MorphFXChecks::levelsOf(atB, &ends[1]).peak;
            const double releaseDifference = MorphFXChecks::levelsOf(released, &blend).peak;
            // The preview is an audition, so the pair's own Position has to be exactly where
            // the host left it while one end is being heard.
            const bool positionHeld =
                std::abs(positionWhilePreviewing - kPreviewPosition) < 1.0e-5f;

            previewWorks = positionHeld && differsFromBlend > 1.0e-3 && aDifference < 1.0e-5 &&
                           bDifference < 1.0e-5 && releaseDifference < 1.0e-5;
            std::printf("preview: position held=%s B-vs-blend=%.6f A=%.6f B=%.6f "
                        "released-vs-blend=%.6f%s\n",
                        positionHeld ? "yes" : "no", differsFromBlend, aDifference, bDifference,
                        releaseDifference, previewWorks ? "" : " MISMATCH");
        }
        else
        {
            std::printf("preview: %s\n", previewError.isNotEmpty()
                                             ? previewError.toRawUTF8()
                                             : "Morph Position or Preview not found");
        }
    }

    // One impulse measurement for both tempo cases - 2.1's host change and 2.2's tap - and
    // for the program glide: the patch is prepareWetPatch() and the arrival is echoArrivalMs(),
    // both shared above. The lead-in is past the parameter smoothing and the tail has room for
    // a repeat and its filter's ring, so no case can measure differently from another.
    constexpr int kSyncLeadIn = 4800;  // 100 ms
    constexpr int kSyncTail = 25000;
    constexpr double kSyncTailMs = 1000.0 * static_cast<double>(kSyncTail) / kSampleRate;
    constexpr int kSyncDivision = 8;   // program 2's A line, the row that carries divisions
    // A tap is a quarter note, so a row's division is that tap divided by its number.
    const auto divisionMs = [](double bpm) { return 60000.0 / bpm / kSyncDivision; };
    const auto renderImpulse = [](juce::AudioPluginInstance& host) {
        juce::AudioBuffer<float> audio(2, kSyncLeadIn + kSyncTail);
        audio.clear();
        addImpulse(audio, kSyncLeadIn);
        // reset() before every render: what is measured is the repeat at the tempo in
        // force, not what the render before it left in the delay lines.
        host.reset();
        processAll(host, audio);
        return audio;
    };

    // Host-synced delay times (2.1). The repeats follow the host's tempo: a program carries
    // divisions, the adapter resolves them against the tempo the playhead reports, and a tempo
    // change re-resolves them. The resolution was measured against the parameters, one block at
    // a time; this is the sound through the binary a host loads - a playhead set on the
    // instance, a loaded program, an impulse in, and the repeat's arrival at two tempos.
    bool tempoSyncWorks = false;
    {
        TempoPlayHead playHead;
        playHead.bpm = 65.0;
        juce::String tempoError;
        std::unique_ptr<juce::AudioPluginInstance> synced =
            instantiate(formats, bundle, tempoError);
        if (synced != nullptr)
        {
            MorphFXChecks::enableMainBuses(*synced);
            synced->prepareToPlay(kSampleRate, kBlockSize);
            synced->setPlayHead(&playHead);
            synced->setCurrentProgram(2);

            prepareWetPatch(*synced);

            // A silent block first: the playhead's tempo is captured in processBlock and the
            // row's division has resolved at load, and the wet path has started settling.
            juce::AudioBuffer<float> settle(2, kBlockSize * 4);
            settle.clear();
            processAll(*synced, settle);
            pumpMessages();

            const double slowMs =
                echoArrivalMs(renderImpulse(*synced), kSyncLeadIn, 0.0, kSyncTailMs);

            // The block that reads a host's tempo plays its own echoes at it. The resolve that
            // writes the delay milliseconds runs on the message thread, and this render pumps
            // no message at all, so an echo that waited for that hop would arrive at the tempo
            // the host left behind. The host moves its tempo, the instant way a host does: the
            // next block carries it.
            playHead.bpm = 120.0;
            const double changedMs =
                echoArrivalMs(renderImpulse(*synced), kSyncLeadIn, 0.0, kSyncTailMs);
            const bool changeIsRight = std::abs(changedMs - divisionMs(120.0)) <= 2.0;
            settle.clear();
            processAll(*synced, settle);
            const float wanted120 = MorphFX::normaliseParameter(
                MorphFX::ParameterId::DelayTimeAMs, static_cast<float>(divisionMs(120.0)));
            for (int attempt = 0; attempt < 100; ++attempt)
            {
                if (auto* delay = findParameter(*synced, "a0", "A: Delay A"))
                {
                    if (std::abs(delay->getValue() - wanted120) < 1.0e-6f)
                    {
                        break;
                    }
                }
                pumpMessages();
            }

            const double fastMs =
                echoArrivalMs(renderImpulse(*synced), kSyncLeadIn, 0.0, kSyncTailMs);
            const int latency = synced->getLatencySamples();
            const bool slowIsRight = std::abs(slowMs - divisionMs(65.0)) <= 2.0;
            const bool fastIsRight = std::abs(fastMs - divisionMs(120.0)) <= 2.0;
            tempoSyncWorks = latency == 0 && slowIsRight && fastIsRight &&
                             changeIsRight && slowMs > fastMs + 20.0;
            std::printf("tempo sync: 65 bpm repeat %.2f ms (want %.2f), 120 bpm repeat "
                        "%.2f ms (want %.2f), the change at %.2f ms (want %.2f), latency "
                        "%d%s\n",
                        slowMs, divisionMs(65.0), fastMs, divisionMs(120.0), changedMs,
                        divisionMs(120.0), latency, tempoSyncWorks ? "" : " MISMATCH");

            synced->setPlayHead(nullptr);
            synced->releaseResources();
        }
        else
        {
            std::printf("tempo sync: an instance failed to load: %s\n",
                        tempoError.toRawUTF8());
        }
    }

    // Echo swing (13.1): one impulse, four repeats. Program 2's A division resolves to 62.5 ms
    // at 120 bpm; straight swing puts the repeats at 62.5, 125, 187.5 and 250 ms. Swing 1
    // moves the odd repeats half a delay later to 93.75 and 218.75 ms and leaves the even
    // repeats at 125 and 250 ms. At 60 bpm the delay is 125 ms; the odd repeats move to 187.5
    // and 437.5 ms and the even ones stay at 250 and 500 ms.
    bool echoSwingWorks = false;
    {
        constexpr int kSwingTail = 105000;  // 2187.5 ms
        constexpr double kSwingTailMs = 1000.0 * static_cast<double>(kSwingTail) / kSampleRate;
        const auto matches = [](const std::vector<double>& peaks,
                                const std::vector<double>& wanted) {
            if (peaks.size() != wanted.size())
            {
                return false;
            }
            for (std::size_t i = 0; i < peaks.size(); ++i)
            {
                if (std::abs(peaks[i] - wanted[i]) > 8.0)
                {
                    return false;
                }
            }
            return true;
        };
        const auto formatPeaks = [](const std::vector<double>& peaks) {
            juce::String text;
            for (const double peak : peaks)
            {
                text += (text.isEmpty() ? "" : "/") + juce::String(peak, 1);
            }
            return text.isEmpty() ? juce::String("none") : text;
        };
        TempoPlayHead playHead;
        playHead.bpm = 120.0;
        juce::String swingError;
        std::unique_ptr<juce::AudioPluginInstance> swung =
            instantiate(formats, bundle, swingError);
        if (swung != nullptr)
        {
            MorphFXChecks::enableMainBuses(*swung);
            swung->prepareToPlay(kSampleRate, kBlockSize);
            swung->setPlayHead(&playHead);
            swung->setCurrentProgram(2);
            prepareWetPatch(*swung);
            for (const char side : {'a', 'b'})
            {
                setSideParameter(*swung, side, MorphFX::ParameterId::FeedbackA, 0.4f);
                setSideParameter(*swung, side, MorphFX::ParameterId::FeedbackB, 0.4f);
                setSideParameter(*swung, side, MorphFX::ParameterId::FilterCutoffHz, 20000.0f);
                setSideParameter(*swung, side, MorphFX::ParameterId::FeedbackToneA, 20000.0f);
                setSideParameter(*swung, side, MorphFX::ParameterId::FeedbackToneB, 20000.0f);
                setSideParameter(*swung, side, MorphFX::ParameterId::Envelope, 0.0f);
                setSideParameter(*swung, side, MorphFX::ParameterId::Diffusion, 0.0f);
                setSideParameter(*swung, side, MorphFX::ParameterId::LoopPitch, 0.0f);
                setSideParameter(*swung, side, MorphFX::ParameterId::LoopColour, 0.0f);
                setSideParameter(*swung, side, MorphFX::ParameterId::TapLevel, 0.0f);
                setSideParameter(*swung, side, MorphFX::ParameterId::ReverbLevel, 0.0f);
                setSideParameter(*swung, side, MorphFX::ParameterId::PitchLevel, 0.0f);
                setSideParameter(*swung, side, MorphFX::ParameterId::EndTrim, 0.0f);
            }
            const auto writePair = [&swung](MorphFX::ParameterId id, float value) {
                setGlobalParameter(*swung, PluginProcessor::parameterId(id),
                                   PluginProcessor::parameterName(id), id, value);
            };
            writePair(MorphFX::ParameterId::Ducking, 0.0f);
            writePair(MorphFX::ParameterId::OutputTrim, 0.0f);
            writePair(MorphFX::ParameterId::WetTilt, 0.0f);
            writePair(MorphFX::ParameterId::MuteA, 0.0f);
            writePair(MorphFX::ParameterId::MuteB, 0.0f);
            juce::AudioBuffer<float> settle(2, kBlockSize * 4);
            settle.clear();
            processAll(*swung, settle);
            pumpMessages();

            // Settle the tempo and the swing smoother first, then reset the engine and place
            // the impulse at once: the swing phase must start on its moved first repeat, not
            // partway through a cycle left by the silent settle.
            const auto renderImpulseSwing = [&](float amount) {
                setGlobalParameter(*swung, "66", "Echo Swing",
                                   MorphFX::ParameterId::EchoSwing, amount);
                juce::AudioBuffer<float> settleSwing(2, kBlockSize * 16);
                settleSwing.clear();
                processAll(*swung, settleSwing);
                pumpMessages();
                swung->reset();
                juce::AudioBuffer<float> audio(2, kSwingTail);
                audio.clear();
                addImpulse(audio, 0);
                processAll(*swung, audio);
                return audio;
            };

            const juce::AudioBuffer<float> straight = renderImpulseSwing(0.0f);
            const juce::AudioBuffer<float> swung120 = renderImpulseSwing(1.0f);
            const std::vector<double> straightPeaks =
                echoPeakTimesMs(straight, 0, 5.0, kSwingTailMs);
            const std::vector<double> swung120Peaks =
                echoPeakTimesMs(swung120, 0, 5.0, kSwingTailMs);

            playHead.bpm = 60.0;
            const juce::AudioBuffer<float> swung60 = renderImpulseSwing(1.0f);
            const std::vector<double> swung60Peaks =
                echoPeakTimesMs(swung60, 0, 5.0, kSwingTailMs);

            const bool straightRight = matches(straightPeaks, {62.5, 125.0, 187.5, 250.0});
            const bool swung120Right = matches(swung120Peaks, {93.75, 125.0, 218.75, 250.0});
            const bool swung60Right = matches(swung60Peaks, {187.5, 250.0, 437.5, 500.0});
            echoSwingWorks = straightRight && swung120Right && swung60Right;
            std::printf("echo swing: straight %s, swing %s, 60 bpm %s%s\n",
                        formatPeaks(straightPeaks).toRawUTF8(),
                        formatPeaks(swung120Peaks).toRawUTF8(),
                        formatPeaks(swung60Peaks).toRawUTF8(),
                        echoSwingWorks ? "" : " MISMATCH");
            swung->setPlayHead(nullptr);
            swung->releaseResources();
        }
        else
        {
            std::printf("echo swing: an instance failed to load: %s\n",
                        swingError.toRawUTF8());
        }
    }

    // Tape stop (14.1): a steady 440 Hz tone through a fully wet 80 ms delay. Pressing the
    // held parameter lowers both the repeat pitch and its level; the held stop is silent;
    // releasing it restores the reference pitch and level.
    bool tapeStopWorks = false;
    {
        constexpr int kTapeBlock = 64;
        const int totalFrames = static_cast<int>(kSampleRate * 2.0);
        const int pressFrame = static_cast<int>(kSampleRate * 0.5);
        const int releaseFrame = static_cast<int>(kSampleRate * 0.8);
        PluginProcessor stopping;
        prepareWetPatch(stopping);
        for (const char side : {'a', 'b'})
        {
            setSideParameter(stopping, side, MorphFX::ParameterId::DelayTimeAMs, 80.0f);
            setSideParameter(stopping, side, MorphFX::ParameterId::DelayTimeBMs, 80.0f);
            setSideParameter(stopping, side, MorphFX::ParameterId::FilterCutoffHz, 20000.0f);
            setSideParameter(stopping, side, MorphFX::ParameterId::FeedbackToneA, 20000.0f);
            setSideParameter(stopping, side, MorphFX::ParameterId::FeedbackToneB, 20000.0f);
            setSideParameter(stopping, side, MorphFX::ParameterId::Envelope, 0.0f);
            setSideParameter(stopping, side, MorphFX::ParameterId::Diffusion, 0.0f);
            setSideParameter(stopping, side, MorphFX::ParameterId::LoopPitch, 0.0f);
            setSideParameter(stopping, side, MorphFX::ParameterId::LoopColour, 0.0f);
            setSideParameter(stopping, side, MorphFX::ParameterId::TapLevel, 0.0f);
            setSideParameter(stopping, side, MorphFX::ParameterId::ReverbLevel, 0.0f);
            setSideParameter(stopping, side, MorphFX::ParameterId::PitchLevel, 0.0f);
            setSideParameter(stopping, side, MorphFX::ParameterId::EndTrim, 0.0f);
        }
        setGlobalParameter(stopping, PluginProcessor::parameterId(MorphFX::ParameterId::Ducking),
                           PluginProcessor::parameterName(MorphFX::ParameterId::Ducking),
                           MorphFX::ParameterId::Ducking, 0.0f);
        setGlobalParameter(stopping, "67", "Tape Stop", MorphFX::ParameterId::TapeStop, 0.0f);
        stopping.prepareToPlay(kSampleRate, kBlockSize);
        juce::AudioBuffer<float> settle(2, kBlockSize * 4);
        settle.clear();
        processAll(stopping, settle);

        std::vector<float> rendered(static_cast<std::size_t>(totalFrames), 0.0f);
        juce::AudioBuffer<float> block(2, kTapeBlock);
        for (int at = 0; at < totalFrames; at += kTapeBlock)
        {
            if (at == pressFrame)
            {
                setGlobalParameter(stopping, "67", "Tape Stop",
                                   MorphFX::ParameterId::TapeStop, 1.0f);
            }
            if (at == releaseFrame)
            {
                setGlobalParameter(stopping, "67", "Tape Stop",
                                   MorphFX::ParameterId::TapeStop, 0.0f);
            }
            for (int frame = 0; frame < kTapeBlock; ++frame)
            {
                const double t = static_cast<double>(at + frame) / kSampleRate;
                const float value =
                    0.3f * static_cast<float>(std::sin(2.0 * juce::MathConstants<double>::pi *
                                                      440.0 * t));
                block.setSample(0, frame, value);
                block.setSample(1, frame, value);
            }
            juce::MidiBuffer midi;
            stopping.processBlock(block, midi);
            for (int frame = 0; frame < kTapeBlock; ++frame)
            {
                rendered[static_cast<std::size_t>(at + frame)] = block.getSample(0, frame);
            }
        }
        const auto windowRms = [&rendered, &stopping](double fromSeconds, double toSeconds) {
            const int first = static_cast<int>(fromSeconds * kSampleRate);
            const int last = static_cast<int>(toSeconds * kSampleRate);
            double energy = 0.0;
            for (int i = first; i < last; ++i)
            {
                const double value = rendered[static_cast<std::size_t>(i)];
                energy += value * value;
            }
            return std::sqrt(energy / static_cast<double>(last - first));
        };
        const auto windowFrequency = [&rendered](double fromSeconds, double toSeconds) {
            const int first = static_cast<int>(fromSeconds * kSampleRate);
            const int last = static_cast<int>(toSeconds * kSampleRate);
            double firstCrossing = 0.0;
            double lastCrossing = 0.0;
            int crossings = 0;
            for (int i = first + 1; i < last; ++i)
            {
                const double previous = rendered[static_cast<std::size_t>(i - 1)];
                const double current = rendered[static_cast<std::size_t>(i)];
                if (previous <= 0.0 && current > 0.0)
                {
                    const double fraction = -previous / (current - previous);
                    const double at = static_cast<double>(i - 1) + fraction;
                    if (crossings == 0)
                    {
                        firstCrossing = at;
                    }
                    lastCrossing = at;
                    ++crossings;
                }
            }
            return crossings >= 2
                       ? kSampleRate * static_cast<double>(crossings - 1) /
                             (lastCrossing - firstCrossing)
                       : 0.0;
        };

        const double baseHz = windowFrequency(0.25, 0.45);
        const double baseLevel = windowRms(0.25, 0.45);
        const double lowHz = windowFrequency(0.54, 0.59);
        const double lowLevel = windowRms(0.54, 0.59);
        const double stoppedLevel = windowRms(0.68, 0.78);
        const double restoredHz = windowFrequency(1.05, 1.25);
        const double restoredLevel = windowRms(1.05, 1.25);
        const bool pressedRight = baseHz > 420.0 && baseHz < 460.0 && lowHz > 0.0 &&
                                  lowHz < baseHz * 0.75 && lowLevel < baseLevel * 0.75;
        const bool stoppedRight = stoppedLevel < baseLevel * 0.01;
        const bool restoredRight = std::abs(restoredHz - baseHz) < baseHz * 0.05 &&
                                   std::abs(restoredLevel - baseLevel) < baseLevel * 0.05;
        tapeStopWorks = pressedRight && stoppedRight && restoredRight;
        std::printf("tape stop: base %.1f Hz level %.4f, press %.1f Hz level %.4f, "
                    "stopped level %.5f, release %.1f Hz level %.4f%s\n",
                    baseHz, baseLevel, lowHz, lowLevel, stoppedLevel, restoredHz,
                    restoredLevel, tapeStopWorks ? "" : " MISMATCH");
        stopping.releaseResources();
    }

    // Echo rhythm gate (16.1): a steady 440 Hz tone through a fully wet 80 ms echo; eight
    // on/off steps of half a beat gate the wet return. At 120 bpm each step is 250 ms; the
    // pattern opens Steps 1, 3, 6 and 8 and closes 2, 4, 5 and 7, so the windows inside the
    // open steps carry the wet and the closed ones are silent. At 60 bpm the same pattern's
    // closed Step 2 spans 0.5 to 1.0 s, where 120 bpm's open Step 3 sits.
    bool echoGateWorks = false;
    {
        constexpr int kGateBlock = 512;
        const int totalFrames = static_cast<int>(kSampleRate * 2.0);
        const bool gateOpen[8] = {true, false, true, false, false, true, false, true};
        TempoPlayHead playHead;
        playHead.bpm = 120.0;
        PluginProcessor gating;
        prepareWetPatch(gating);
        for (const char side : {'a', 'b'})
        {
            setSideParameter(gating, side, MorphFX::ParameterId::DelayTimeAMs, 80.0f);
            setSideParameter(gating, side, MorphFX::ParameterId::DelayTimeBMs, 80.0f);
            setSideParameter(gating, side, MorphFX::ParameterId::FeedbackA, 0.7f);
            setSideParameter(gating, side, MorphFX::ParameterId::FilterCutoffHz, 20000.0f);
            setSideParameter(gating, side, MorphFX::ParameterId::FeedbackToneA, 20000.0f);
            setSideParameter(gating, side, MorphFX::ParameterId::FeedbackToneB, 20000.0f);
            setSideParameter(gating, side, MorphFX::ParameterId::Envelope, 0.0f);
            setSideParameter(gating, side, MorphFX::ParameterId::Diffusion, 0.0f);
            setSideParameter(gating, side, MorphFX::ParameterId::LoopPitch, 0.0f);
            setSideParameter(gating, side, MorphFX::ParameterId::LoopColour, 0.0f);
            setSideParameter(gating, side, MorphFX::ParameterId::TapLevel, 0.0f);
            setSideParameter(gating, side, MorphFX::ParameterId::ReverbLevel, 0.0f);
            setSideParameter(gating, side, MorphFX::ParameterId::PitchLevel, 0.0f);
            setSideParameter(gating, side, MorphFX::ParameterId::EndTrim, 0.0f);
        }
        const auto setGate = [&gating](MorphFX::ParameterId id, float value) {
            setGlobalParameter(gating, PluginProcessor::parameterId(id),
                               PluginProcessor::parameterName(id), id, value);
        };
        const auto gateStepId = [](std::uint32_t index) {
            return static_cast<MorphFX::ParameterId>(
                static_cast<std::uint32_t>(MorphFX::ParameterId::EchoGateStep1) + index);
        };
        setGate(MorphFX::ParameterId::Ducking, 0.0f);
        setGate(MorphFX::ParameterId::EchoGateOn, 1.0f);
        setGate(MorphFX::ParameterId::EchoGateLengthBeats, 0.5f);
        for (std::uint32_t i = 0; i < MorphFX::kEchoGateStepCount; ++i)
        {
            setGate(gateStepId(i), gateOpen[i] ? 1.0f : 0.0f);
        }
        gating.setPlayHead(&playHead);
        gating.prepareToPlay(kSampleRate, kGateBlock);

        std::vector<float> tone(static_cast<std::size_t>(totalFrames), 0.0f);
        for (int i = 0; i < totalFrames; ++i)
        {
            const double t = static_cast<double>(i) / kSampleRate;
            tone[static_cast<std::size_t>(i)] = 0.3f * static_cast<float>(
                std::sin(2.0 * juce::MathConstants<double>::pi * 440.0 * t));
        }
        const auto renderGate = [&](double bpm) {
            playHead.bpm = bpm;
            gating.reset();
            std::vector<float> rendered(static_cast<std::size_t>(totalFrames), 0.0f);
            for (int at = 0; at < totalFrames;)
            {
                const int frames = std::min(kGateBlock, totalFrames - at);
                juce::AudioBuffer<float> block(2, frames);
                for (int frame = 0; frame < frames; ++frame)
                {
                    const float value = tone[static_cast<std::size_t>(at + frame)];
                    block.setSample(0, frame, value);
                    block.setSample(1, frame, value);
                }
                juce::MidiBuffer midi;
                gating.processBlock(block, midi);
                for (int frame = 0; frame < frames; ++frame)
                {
                    rendered[static_cast<std::size_t>(at + frame)] =
                        block.getSample(0, frame);
                }
                at += frames;
            }
            return rendered;
        };
        const auto windowRms = [](const std::vector<float>& data, double fromSeconds,
                                  double toSeconds) {
            const int first = static_cast<int>(fromSeconds * kSampleRate);
            const int last = static_cast<int>(toSeconds * kSampleRate);
            double energy = 0.0;
            for (int i = first; i < last; ++i)
            {
                const double value = data[static_cast<std::size_t>(i)];
                energy += value * value;
            }
            return std::sqrt(energy / static_cast<double>(last - first));
        };

        const std::vector<float> rendered = renderGate(120.0);
        bool stepsRight = true;
        double lowestOpen = 1.0;
        double highestClosed = 0.0;
        for (int step = 0; step < 8; ++step)
        {
            const double rms = windowRms(rendered, step * 0.25 + 0.06, step * 0.25 + 0.20);
            if (gateOpen[step])
            {
                lowestOpen = std::min(lowestOpen, rms);
                stepsRight = stepsRight && rms > 0.02;
            }
            else
            {
                highestClosed = std::max(highestClosed, rms);
                stepsRight = stepsRight && rms < 1.0e-4;
            }
        }
        const std::vector<float> slow = renderGate(60.0);
        const double slowStepTwo = windowRms(slow, 0.56, 0.70);
        const double slowStepThree = windowRms(slow, 1.06, 1.20);
        echoGateWorks = stepsRight && slowStepTwo < 1.0e-4 && slowStepThree > 0.02;
        std::printf("echo gate: open at least %.4f rms, closed at most %.5f rms, 60 bpm"
                    " step 2 %.5f / step 3 %.4f%s\n",
                    lowestOpen, highestClosed, slowStepTwo, slowStepThree,
                    echoGateWorks ? "" : " MISMATCH");
        gating.setPlayHead(nullptr);
        gating.releaseResources();
    }

    // Reverse echo (17.2): the hosted binary renders a two-tone burst through a forward path
    // and a reverse path at 300 ms delay. The forward repeat puts the burst's first tone first;
    // the reverse repeat puts its last tone first. With path A forward and path B reverse,
    // sweeping Position moves the balance from the forward tail to the reverse tail. At 1200 ms
    // the limit holds and the reverse end stays forward.
    bool reverseAudioWorks = false;
    {
        constexpr int kRevDelayMs = 300;
        constexpr int kRevDelayFrames = 14400;  // 300 ms at 48 kHz
        constexpr int kBurstHalf = 1920;        // 40 ms at 48 kHz
        constexpr int kBurstFrames = 2 * kBurstHalf;
        constexpr int kRevFrames = 40000;       // reaches past 600 ms
        constexpr double kLowTone = 500.0;
        constexpr double kHighTone = 2000.0;
        const int forwardStart = kRevDelayFrames;
        const int reverseStart = 2 * kRevDelayFrames - kBurstFrames;

        juce::String reverseError;
        std::unique_ptr<juce::AudioPluginInstance> reverseHost =
            instantiate(formats, bundle, reverseError);
        if (reverseHost != nullptr)
        {
            MorphFXChecks::enableMainBuses(*reverseHost);
            reverseHost->prepareToPlay(kSampleRate, kBlockSize);
            prepareWetPatch(*reverseHost);
            const auto configureDelay = [&reverseHost](float delayMs) {
                for (const char side : {'a', 'b'})
                {
                    setSideParameter(*reverseHost, side, MorphFX::ParameterId::DelayTimeAMs,
                                     delayMs);
                    setSideParameter(*reverseHost, side, MorphFX::ParameterId::DelayTimeBMs,
                                     delayMs);
                }
            };
            configureDelay(static_cast<float>(kRevDelayMs));
            for (const char side : {'a', 'b'})
            {
                setSideParameter(*reverseHost, side, MorphFX::ParameterId::FilterCutoffHz,
                                 20000.0f);
                setSideParameter(*reverseHost, side, MorphFX::ParameterId::FeedbackToneA,
                                 20000.0f);
                setSideParameter(*reverseHost, side, MorphFX::ParameterId::FeedbackToneB,
                                 20000.0f);
                setSideParameter(*reverseHost, side, MorphFX::ParameterId::Envelope, 0.0f);
                setSideParameter(*reverseHost, side, MorphFX::ParameterId::Diffusion, 0.0f);
                setSideParameter(*reverseHost, side, MorphFX::ParameterId::LoopPitch, 0.0f);
                setSideParameter(*reverseHost, side, MorphFX::ParameterId::LoopColour, 0.0f);
                setSideParameter(*reverseHost, side, MorphFX::ParameterId::TapLevel, 0.0f);
                setSideParameter(*reverseHost, side, MorphFX::ParameterId::ReverbLevel, 0.0f);
                setSideParameter(*reverseHost, side, MorphFX::ParameterId::PitchLevel, 0.0f);
                setSideParameter(*reverseHost, side, MorphFX::ParameterId::EndTrim, 0.0f);
            }
            const auto setPair = [&reverseHost](MorphFX::ParameterId id, float value) {
                setGlobalParameter(*reverseHost, PluginProcessor::parameterId(id),
                                   PluginProcessor::parameterName(id), id, value);
            };
            setPair(MorphFX::ParameterId::Ducking, 0.0f);
            setPair(MorphFX::ParameterId::OutputTrim, 0.0f);
            setPair(MorphFX::ParameterId::WetTilt, 0.0f);
            setPair(MorphFX::ParameterId::MuteA, 0.0f);
            setPair(MorphFX::ParameterId::MuteB, 0.0f);
            setPair(MorphFX::ParameterId::EchoGateOn, 0.0f);
            setPair(MorphFX::ParameterId::TapeStop, 0.0f);
            setPair(MorphFX::ParameterId::EchoSwing, 0.0f);
            setPair(MorphFX::ParameterId::FreezeA, 0.0f);
            setPair(MorphFX::ParameterId::FreezeB, 0.0f);
            setPair(MorphFX::ParameterId::ReverseA, 0.0f);
            setPair(MorphFX::ParameterId::ReverseB, 1.0f);

            const auto settleAndReset = [&reverseHost, &pumpMessages]() {
                juce::AudioBuffer<float> settle(2, kBlockSize * 16);
                settle.clear();
                processAll(*reverseHost, settle);
                pumpMessages();
                reverseHost->reset();
            };
            const auto renderBurst = [&reverseHost](int totalFrames) {
                juce::AudioBuffer<float> audio(2, totalFrames);
                audio.clear();
                for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                {
                    for (int frame = 0; frame < kBurstFrames; ++frame)
                    {
                        const bool second = frame >= kBurstHalf;
                        const double t = static_cast<double>(second ? frame - kBurstHalf : frame) /
                                         kSampleRate;
                        const double hz = second ? kHighTone : kLowTone;
                        audio.setSample(channel, frame,
                                        0.3f * static_cast<float>(std::sin(
                                                   juce::MathConstants<double>::twoPi * hz * t)));
                    }
                }
                processAll(*reverseHost, audio);
                return audio;
            };
            const auto tonePower =
                [](const juce::AudioBuffer<float>& audio, int first, int length, double hz) {
                    const double coeff =
                        2.0 * std::cos(juce::MathConstants<double>::twoPi * hz / kSampleRate);
                    double s1 = 0.0;
                    double s2 = 0.0;
                    for (int i = 0; i < length; ++i)
                    {
                        const double sample =
                            static_cast<double>(audio.getSample(0, first + i));
                        const double s0 = sample + coeff * s1 - s2;
                        s2 = s1;
                        s1 = s0;
                    }
                    return s1 * s1 + s2 * s2 - coeff * s1 * s2;
                };
            const auto energyOf = [](const juce::AudioBuffer<float>& audio, int first,
                                     int length) {
                double energy = 0.0;
                for (int i = 0; i < length; ++i)
                {
                    const double sample = static_cast<double>(audio.getSample(0, first + i));
                    energy += sample * sample;
                }
                return energy;
            };
            const auto renderAt = [&](float position) {
                setGlobalParameter(*reverseHost, "9", "Morph Position",
                                   MorphFX::ParameterId::MorphPosition, position);
                settleAndReset();
                return renderBurst(kRevFrames);
            };

            const juce::AudioBuffer<float> atA = renderAt(0.0f);
            const juce::AudioBuffer<float> atBlend = renderAt(0.5f);
            const juce::AudioBuffer<float> atB = renderAt(1.0f);

            const double aForwardEnergy = energyOf(atA, forwardStart, kBurstFrames);
            const double aReverseEnergy = energyOf(atA, reverseStart, kBurstFrames);
            const double bForwardEnergy = energyOf(atB, forwardStart, kBurstFrames);
            const double bReverseEnergy = energyOf(atB, reverseStart, kBurstFrames);
            const double blendForwardEnergy = energyOf(atBlend, forwardStart, kBurstFrames);
            const double blendReverseEnergy = energyOf(atBlend, reverseStart, kBurstFrames);
            const bool aForwardOrder =
                tonePower(atA, forwardStart, kBurstHalf, kLowTone) >
                    5.0 * tonePower(atA, forwardStart, kBurstHalf, kHighTone) &&
                tonePower(atA, forwardStart + kBurstHalf, kBurstHalf, kHighTone) >
                    5.0 * tonePower(atA, forwardStart + kBurstHalf, kBurstHalf, kLowTone);
            const bool bReverseOrder =
                tonePower(atB, reverseStart, kBurstHalf, kHighTone) >
                    5.0 * tonePower(atB, reverseStart, kBurstHalf, kLowTone) &&
                tonePower(atB, reverseStart + kBurstHalf, kBurstHalf, kLowTone) >
                    5.0 * tonePower(atB, reverseStart + kBurstHalf, kBurstHalf, kHighTone);
            const bool aNoReverseTail = aReverseEnergy < 1.0e-3 * aForwardEnergy;
            const bool bNoForwardTail = bForwardEnergy < 1.0e-3 * bReverseEnergy;
            const bool blendShares =
                blendForwardEnergy > 0.15 * aForwardEnergy &&
                blendForwardEnergy < 0.45 * aForwardEnergy &&
                blendReverseEnergy > 0.15 * bReverseEnergy &&
                blendReverseEnergy < 0.45 * bReverseEnergy;
            const bool blendBalance = blendForwardEnergy > 1.0e-3 && blendReverseEnergy > 1.0e-3 &&
                                      blendForwardEnergy < 3.0 * blendReverseEnergy &&
                                      blendReverseEnergy < 3.0 * blendForwardEnergy;

            configureDelay(1200.0f);
            setGlobalParameter(*reverseHost, "9", "Morph Position",
                               MorphFX::ParameterId::MorphPosition, 1.0f);
            settleAndReset();
            const juce::AudioBuffer<float> aboveReverse = renderBurst(66000);
            setPair(MorphFX::ParameterId::ReverseB, 0.0f);
            settleAndReset();
            const juce::AudioBuffer<float> aboveForward = renderBurst(66000);
            const int aboveStart = static_cast<int>(kSampleRate * 1.2);  // 1200 ms
            const bool aboveForwardOrder =
                tonePower(aboveReverse, aboveStart, kBurstHalf, kLowTone) >
                    5.0 * tonePower(aboveReverse, aboveStart, kBurstHalf, kHighTone) &&
                tonePower(aboveReverse, aboveStart + kBurstHalf, kBurstHalf, kHighTone) >
                    5.0 * tonePower(aboveReverse, aboveStart + kBurstHalf, kBurstHalf,
                                    kLowTone);
            float aboveDifference = 0.0f;
            for (int channel = 0; channel < aboveReverse.getNumChannels(); ++channel)
            {
                for (int frame = 0; frame < aboveReverse.getNumSamples(); ++frame)
                {
                    const float difference =
                        aboveReverse.getSample(channel, frame) -
                        aboveForward.getSample(channel, frame);
                    aboveDifference = std::max(aboveDifference, std::fabs(difference));
                }
            }
            const bool aboveMatchesForward = aboveDifference < 1.0e-9f;
            reverseAudioWorks =
                aForwardEnergy > 0.01 && aForwardOrder && aNoReverseTail && bReverseOrder &&
                bNoForwardTail && blendShares && blendBalance && aboveForwardOrder &&
                aboveMatchesForward;
            std::printf("reverse audio: forward order %s, reverse order %s, blend %s "
                        "(fwd %.2f / rev %.2f of %.2f / %.2f), above 1000 ms order %s "
                        "match %s (diff %.6f)%s\n",
                        aForwardOrder ? "ok" : "no", bReverseOrder ? "ok" : "no",
                        (blendShares && blendBalance) ? "ok" : "no", blendForwardEnergy,
                        blendReverseEnergy, aForwardEnergy, bReverseEnergy,
                        aboveForwardOrder ? "ok" : "no", aboveMatchesForward ? "ok" : "no",
                        static_cast<double>(aboveDifference),
                        reverseAudioWorks ? "" : " MISMATCH");
            reverseHost->releaseResources();
        }
        else
        {
            std::printf("reverse audio: an instance failed to load: %s\n",
                        reverseError.toRawUTF8());
        }
    }

    // The tap through the binary a host loads (2.2). ProgramCheck taps the processor
    // directly and the editor's button through a real clock; neither is a host. A host reaches
    // a control as a parameter, so the tap is one (id 35, the preview's reason in 1.4), and
    // this case writes it the way a host does - with a standing playhead tempo the tap has to
    // beat. The host is at 90 bpm, so program 2's eighth is 83.33 ms: a time neither tap names,
    // which is what makes a tap that resolved nothing fail instead of passing at the host's
    // tempo.
    bool tapTempoWorks = false;
    {
        TempoPlayHead playHead;
        playHead.bpm = 90.0;
        juce::String tapError;
        std::unique_ptr<juce::AudioPluginInstance> tapped =
            instantiate(formats, bundle, tapError);
        if (tapped != nullptr)
        {
            MorphFXChecks::enableMainBuses(*tapped);
            tapped->prepareToPlay(kSampleRate, kBlockSize);
            tapped->setPlayHead(&playHead);
            tapped->setCurrentProgram(2);
            prepareWetPatch(*tapped);

            auto* const tap = findParameter(*tapped, "35", "Tap Tempo");
            auto* const tapDelayA = findParameter(*tapped, "a0", "A: Delay A");
            if (tap != nullptr && tapDelayA != nullptr)
            {
                juce::AudioBuffer<float> settle(2, kBlockSize * 4);
                settle.clear();
                processAll(*tapped, settle);
                pumpMessages();

                // The host's copy of the tempo in force: the playhead's 90 bpm resolved the
                // row, and the parameter a host reads says so - which is what leaves a host
                // able to tap that same value again later, when nothing else looks changed.
                const float hostShown = tap->getValue();
                const bool hostShownRight =
                    std::abs(hostShown -
                             MorphFX::normaliseParameter(MorphFX::ParameterId::TapTempoBpm,
                                                         90.0f)) < 1.0e-4f;

                // A resolve lands on the message thread, so the row is waited for: a resolve
                // that never happened reads as a wrong repeat rather than as a render that
                // measured nothing.
                const auto waitForDelayA = [&](float wanted) {
                    for (int attempt = 0; attempt < 100; ++attempt)
                    {
                        if (std::abs(tapDelayA->getValue() - wanted) < 1.0e-6f)
                        {
                            break;
                        }
                        pumpMessages();
                    }
                };

                // A tap is an interval, and the parameter carries the tempo it names. The block
                // notices the write and the message thread resolves, as the playhead's tempo
                // does.
                const auto tapAndMeasure = [&](double intervalMs) {
                    tap->setValueNotifyingHost(
                        MorphFX::normaliseParameter(MorphFX::ParameterId::TapTempoBpm,
                                                    static_cast<float>(60000.0 / intervalMs)));
                    settle.clear();
                    processAll(*tapped, settle);
                    waitForDelayA(MorphFX::normaliseParameter(
                        MorphFX::ParameterId::DelayTimeAMs,
                        static_cast<float>(intervalMs / kSyncDivision)));
                    return echoArrivalMs(renderImpulse(*tapped), kSyncLeadIn, 0.0,
                                         kSyncTailMs);
                };

                const double quarterMs = tapAndMeasure(250.0);   // 240 bpm
                const double halfMs = tapAndMeasure(500.0);      // 120 bpm
                const float shown = tap->getValue();
                const bool showsTapped =
                    std::abs(shown - MorphFX::normaliseParameter(
                                        MorphFX::ParameterId::TapTempoBpm, 120.0f)) < 1.0e-4f;
                // The write-back's real purpose. A resolve publishes the tempo it used, so the
                // parameter never sits on a tempo the row is not playing - which is what leaves
                // a host able to tap the tempo it moved away from. The tapped 120 bpm is on the
                // row and in the parameter; the host moves to 240, and 120 is tapped again. A
                // parameter left reading 120 would take that write for no change, and the row
                // would stay at the host's 31.25 ms.
                playHead.bpm = 240.0;
                settle.clear();
                processAll(*tapped, settle);
                waitForDelayA(MorphFX::normaliseParameter(
                    MorphFX::ParameterId::DelayTimeAMs,
                    static_cast<float>(divisionMs(240.0))));
                const float copyAfterHost = tap->getValue();
                const double hostMs =
                    echoArrivalMs(renderImpulse(*tapped), kSyncLeadIn, 0.0, kSyncTailMs);
                const double retappedMs = tapAndMeasure(500.0);  // the abandoned tempo
                const bool copyFollowedHost =
                    std::abs(copyAfterHost -
                             MorphFX::normaliseParameter(MorphFX::ParameterId::TapTempoBpm,
                                                         240.0f)) < 1.0e-4f;
                const bool retapMoved = std::abs(hostMs - divisionMs(240.0)) <= 2.0 &&
                                        std::abs(retappedMs - 500.0 / kSyncDivision) <= 2.0;

                tapTempoWorks = std::abs(quarterMs - 250.0 / kSyncDivision) <= 2.0 &&
                                std::abs(halfMs - 500.0 / kSyncDivision) <= 2.0 &&
                                halfMs > quarterMs + 20.0 && hostShownRight && showsTapped &&
                                copyFollowedHost && retapMoved;
                std::printf("tap: 90 bpm host, the copy %.2f bpm; 250 ms tap at %.2f ms"
                            " (want %.2f), 500 ms tap at %.2f ms (want %.2f), the copy"
                            " %.2f bpm; host at 240 at %.2f ms (want %.2f), the copy"
                            " %.2f bpm, the same 120 tapped again at %.2f ms (want %.2f)%s\n",
                            static_cast<double>(MorphFX::denormaliseParameter(
                                MorphFX::ParameterId::TapTempoBpm, hostShown)),
                            quarterMs, 250.0 / kSyncDivision, halfMs, 500.0 / kSyncDivision,
                            static_cast<double>(MorphFX::denormaliseParameter(
                                MorphFX::ParameterId::TapTempoBpm, shown)),
                            hostMs, divisionMs(240.0),
                            static_cast<double>(MorphFX::denormaliseParameter(
                                MorphFX::ParameterId::TapTempoBpm, copyAfterHost)),
                            retappedMs, 500.0 / kSyncDivision,
                            tapTempoWorks ? "" : " MISMATCH");
            }
            else
            {
                std::printf("tap: %s\n",
                            tapError.isNotEmpty() ? tapError.toRawUTF8()
                                                  : "Tap Tempo or A: Delay A not found");
            }

            tapped->setPlayHead(nullptr);
            tapped->releaseResources();
        }
        else
        {
            std::printf("tap: an instance failed to load: %s\n", tapError.toRawUTF8());
        }
    }

    // An end's hand-picked division through the binary a host loads (9.2). ProgramCheck drives
    // the panel's list; a host reaches the same choice as a parameter, so this writes A's pick
    // the way a host does and measures the repeat. Program 2's A lines are an eighth and a
    // quarter at the playhead's tempo, so at 65 bpm a sixteenth is 57.69 ms - a time neither
    // line holds, and earlier than both. A pick the instance ignores reads the row's 115.38 ms
    // instead. B is silent, so only A's repeats are in the render.
    bool tapDivisionWorks = false;
    {
        TempoPlayHead playHead;
        playHead.bpm = 65.0;
        juce::String pickError;
        std::unique_ptr<juce::AudioPluginInstance> picked =
            instantiate(formats, bundle, pickError);
        if (picked != nullptr)
        {
            MorphFXChecks::enableMainBuses(*picked);
            picked->prepareToPlay(kSampleRate, kBlockSize);
            picked->setPlayHead(&playHead);
            picked->setCurrentProgram(2);
            prepareWetPatch(*picked);
            setSideParameter(*picked, 'b', MorphFX::ParameterId::Mix, 0.0f);

            auto* const pick = findParameter(
                *picked,
                PluginProcessor::programParameterId(MorphFX::ParameterId::TapDivision, 'a'),
                "A: Tap Division");
            auto* const lineA = findParameter(*picked, "a0", "A: Delay A");
            if (pick != nullptr && lineA != nullptr)
            {
                // 1/16 is the choice after Row, which is 0.
                constexpr float kSixteenth = 1.0f;
                const auto pickMs = [](double bpm) {
                    return static_cast<float>(60000.0 / bpm / 16.0);
                };
                // A pick resolves on the message thread, so the lines are waited for: a pick
                // that never resolved reads as a wrong repeat rather than as a silent render.
                const auto waitForLine = [&](juce::AudioProcessorParameter& line,
                                            MorphFX::ParameterId id, float ms) {
                    const float wanted = MorphFX::normaliseParameter(id, ms);
                    for (int attempt = 0; attempt < 100; ++attempt)
                    {
                        if (std::abs(line.getValue() - wanted) < 1.0e-6f)
                        {
                            break;
                        }
                        pumpMessages();
                    }
                };

                juce::AudioBuffer<float> settle(2, kBlockSize * 4);
                settle.clear();
                processAll(*picked, settle);
                pumpMessages();

                // The host's write, and both of the end's lines have to follow it.
                const float pickValue =
                    MorphFX::normaliseParameter(MorphFX::ParameterId::TapDivision, kSixteenth);
                pick->setValueNotifyingHost(pickValue);
                settle.clear();
                processAll(*picked, settle);
                waitForLine(*lineA, MorphFX::ParameterId::DelayTimeAMs, pickMs(65.0));
                const double pickedMs =
                    echoArrivalMs(renderImpulse(*picked), kSyncLeadIn, 0.0, kSyncTailMs);

                // The host's value column names the choice, so a project stores and shows the
                // word the panel offers.
                const juce::String pickText = pick->getText(pickValue, 32);

                // The choice is musical time, so the host's next tempo halves it in place: the
                // block that reads the new tempo resolves the pick, and the message thread
                // follows one block later.
                playHead.bpm = 120.0;
                settle.clear();
                processAll(*picked, settle);
                const double doubledMs =
                    echoArrivalMs(renderImpulse(*picked), kSyncLeadIn, 0.0, kSyncTailMs);
                waitForLine(*lineA, MorphFX::ParameterId::DelayTimeAMs, pickMs(120.0));

                tapDivisionWorks = pickText == "1/16" &&
                                   std::abs(pickedMs - pickMs(65.0)) <= 2.0 &&
                                   std::abs(doubledMs - pickMs(120.0)) <= 2.0;
                std::printf("tap division: hosted pick 1/16 at 65 bpm repeat %.2f ms (want"
                            " %.2f), host at 120 at %.2f ms (want %.2f), the copy \"%s\"%s\n",
                            pickedMs, pickMs(65.0), doubledMs, pickMs(120.0),
                            pickText.toRawUTF8(), tapDivisionWorks ? "" : " MISMATCH");

                picked->setPlayHead(nullptr);
                picked->releaseResources();
            }
            else
            {
                std::printf("tap division: A: Tap Division or a delay line not found\n");
            }
        }
        else
        {
            std::printf("tap division: an instance failed to load: %s\n",
                        pickError.toRawUTF8());
        }
    }

    // The morph sequencer through the binary a host loads (3.3). The pattern is eight Positions
    // of the host's Morph Position, held one beat each at the tempo in force: the check states
    // 120 bpm, arms it and reads Position in the middle of four steps, then halves the tempo
    // and requires the boundary to move to where 60 bpm puts it. The steps are distinct on
    // purpose, so a sequencer stuck on one step fails the second sample, and the 2.25 s
    // sample is the tempo proof: at 120 the pattern would have moved on, at 60 it has not.
    bool sequencerWorks = false;
    {
        TempoPlayHead playHead;
        playHead.bpm = 120.0;
        juce::String sequenceError;
        std::unique_ptr<juce::AudioPluginInstance> sequenced =
            instantiate(formats, bundle, sequenceError);
        if (sequenced != nullptr)
        {
            MorphFXChecks::enableMainBuses(*sequenced);
            sequenced->prepareToPlay(kSampleRate, kBlockSize);
            sequenced->setPlayHead(&playHead);
            sequenced->setCurrentProgram(2);
            prepareWetPatch(*sequenced);

            auto* const position = findParameter(*sequenced, "9", "Morph Position");
            auto* const stepDivision = findParameter(*sequenced, "38", "Step Division");
            bool complete = position != nullptr && stepDivision != nullptr &&
                            findParameter(*sequenced, "37", "Sequencer On") != nullptr;
            constexpr float kPattern[MorphFX::kSequencerStepCount] = {
                0.0f, 0.125f, 0.25f, 0.375f, 0.5f, 0.625f, 0.75f, 0.875f};
            for (std::size_t i = 0; i < MorphFX::kSequencerStepCount; ++i)
            {
                const auto id = static_cast<MorphFX::ParameterId>(
                    static_cast<std::uint32_t>(MorphFX::ParameterId::SequencerStep1) +
                    static_cast<std::uint32_t>(i));
                complete = complete &&
                           findParameter(*sequenced, juce::String(static_cast<int>(id)),
                                         "Step " + juce::String(static_cast<int>(i) + 1)) !=
                               nullptr;
            }

            if (complete)
            {
                // The picker's parameter surface: a host sees the division a step spans, not
                // a raw count of beats, and a value typed as a division comes back as beats.
                const auto divisionText = [stepDivision](float beats) {
                    return stepDivision->getText(
                        MorphFX::normaliseParameter(MorphFX::ParameterId::SequencerLengthBeats,
                                                    beats),
                        32);
                };
                const auto typedBeats = [stepDivision](const juce::String& text) {
                    return MorphFX::denormaliseParameter(
                        MorphFX::ParameterId::SequencerLengthBeats,
                        stepDivision->getValueForText(text));
                };
                const bool divisionNames = divisionText(1.0f) == "1/4" &&
                                           divisionText(2.0f) == "1/2" &&
                                           divisionText(4.0f) == "1 bar" &&
                                           divisionText(8.0f) == "2 bars" &&
                                           divisionText(0.3f) == "1/16";
                const bool divisionParses = std::abs(typedBeats("1/16") - 0.25f) < 1.0e-4f &&
                                            std::abs(typedBeats("1 bar") - 4.0f) < 1.0e-4f;
                std::printf("sequencer: division names and typed values -> %s, %s\n",
                            divisionNames ? "ok" : "FAILED",
                            divisionParses ? "ok" : "FAILED");

                for (std::size_t i = 0; i < MorphFX::kSequencerStepCount; ++i)
                {
                    const auto id = static_cast<MorphFX::ParameterId>(
                        static_cast<std::uint32_t>(MorphFX::ParameterId::SequencerStep1) +
                        static_cast<std::uint32_t>(i));
                    setGlobalParameter(*sequenced, juce::String(static_cast<int>(id)),
                                       "Step " + juce::String(static_cast<int>(i) + 1), id,
                                       kPattern[i]);
                }
                setGlobalParameter(*sequenced, "38", "Step Division",
                                   MorphFX::ParameterId::SequencerLengthBeats, 1.0f);
                setGlobalParameter(*sequenced, "37", "Sequencer On",
                                   MorphFX::ParameterId::SequencerOn, 1.0f);

                juce::AudioBuffer<float> block(2, kBlockSize);
                int rendered = 0;
                const auto positionNow = [position]() {
                    return MorphFX::denormaliseParameter(MorphFX::ParameterId::MorphPosition,
                                                         position->getValue());
                };
                const auto renderTo = [&](double seconds) {
                    const int target = static_cast<int>(std::lround(seconds * kSampleRate));
                    while (rendered < target)
                    {
                        block.clear();
                        processAll(*sequenced, block);
                        rendered += kBlockSize;
                        pumpMessages();
                    }
                    return positionNow();
                };

                // One block carries the switch in and starts the pattern at Step 1.
                block.clear();
                processAll(*sequenced, block);
                rendered += kBlockSize;
                pumpMessages();
                const float atArm = positionNow();

                const float first = renderTo(0.25);
                const float second = renderTo(0.75);
                const float third = renderTo(1.25);
                const float fourth = renderTo(1.75);

                // The host halves its tempo: from here a beat is a second, so the step that
                // started at 1.5 s runs to 2.5 s rather than turning over at 2.0 s.
                playHead.bpm = 60.0;
                const float held = renderTo(2.25);
                const float next = renderTo(2.75);
                const float after = renderTo(3.75);

                // A host that starts playback or locates mid-pattern: the timeline decides
                // the step, not the clock. Position sits on Step 7 here; a transport at 0
                // must sound Step 1 at once, a locate to beat 4 must sound Step 5, and one
                // to beat 2 must sound Step 3.
                playHead.bpm = 120.0;
                playHead.ppq = 0.0;
                const float started = renderTo(4.0);
                playHead.ppq = 4.0;
                const float located = renderTo(4.25);
                playHead.ppq = 2.0;
                const float locatedBack = renderTo(4.5);
                const bool transportFollows = std::abs(started - kPattern[0]) < 0.01f &&
                                              std::abs(located - kPattern[4]) < 0.01f &&
                                              std::abs(locatedBack - kPattern[2]) < 0.01f;

                const float measured[MorphFX::kSequencerStepCount] = {
                    atArm, first, second, third, fourth, held, next, after};
                const float wanted[MorphFX::kSequencerStepCount] = {
                    0.0f, 0.0f, 0.125f, 0.25f, 0.375f, 0.375f, 0.5f, 0.625f};
                bool follows = true;
                for (std::size_t i = 0; i < MorphFX::kSequencerStepCount; ++i)
                {
                    follows = follows && std::abs(measured[i] - wanted[i]) < 0.01f;
                }

                sequencerWorks = follows && transportFollows && divisionNames && divisionParses;
                std::printf("sequencer: transport at 0 -> %.3f (want %.3f), locate to beat 4"
                            " -> %.3f (want %.3f), locate to beat 2 -> %.3f (want %.3f)%s\n",
                            started, kPattern[0], located, kPattern[4], locatedBack,
                            kPattern[2], transportFollows ? "" : " MISMATCH");
                std::printf("sequencer: 120 bpm at 0.25/0.75/1.25/1.75 s -> "
                            "%.3f/%.3f/%.3f/%.3f, 60 bpm at 2.25/2.75/3.75 s -> "
                            "%.3f/%.3f/%.3f (want %.3f/%.3f/%.3f/"
                            "%.3f/%.3f/%.3f/%.3f)%s\n",
                            first, second, third, fourth, held, next, after, wanted[1],
                            wanted[2], wanted[3], wanted[4], wanted[5], wanted[6], wanted[7],
                            follows ? "" : " MISMATCH");
            }
            else
            {
                std::printf("sequencer: Morph Position, Sequencer On, Step Division or a step "
                            "not found\n");
            }

            sequenced->setPlayHead(nullptr);
            sequenced->releaseResources();
        }
        else
        {
            std::printf("sequencer: an instance failed to load: %s\n",
                        sequenceError.toRawUTF8());
        }
    }

    // Freezing an end (4.1): the A path holds its loop while the B end stays live, so repeats
    // that were decaying sustain. A 100 ms line at 0.5 feedback halves per pass; with Freeze A
    // closed, two windows one pass apart carry the same energy, and with only Freeze B closed
    // they carry a quarter of it. A burst after the latch closes is dropped, so the held
    // windows either side of it match the one before: holding at unity is not enough, the
    // path must also stop taking input.
    bool freezeWorks = false;
    {
        juce::String freezeError;
        std::unique_ptr<juce::AudioPluginInstance> freezing =
            instantiate(formats, bundle, freezeError);
        if (freezing != nullptr)
        {
            MorphFXChecks::enableMainBuses(*freezing);
            freezing->prepareToPlay(kSampleRate, kBlockSize);
            prepareWetPatch(*freezing);
            setSideParameter(*freezing, 'a', MorphFX::ParameterId::DelayTimeAMs, 100.0f);
            setSideParameter(*freezing, 'a', MorphFX::ParameterId::FeedbackA, 0.5f);

            const auto frames = [](double seconds) {
                return static_cast<int>(std::lround(seconds * kSampleRate));
            };
            juce::AudioBuffer<float> tail(2, frames(2.0));
            tail.clear();
            addImpulse(tail, 0);
            int rendered = 0;
            const auto renderFor = [&](int count) {
                juce::AudioBuffer<float> slice(tail.getArrayOfWritePointers(),
                                                tail.getNumChannels(), rendered, count);
                processAll(*freezing, slice);
                rendered += count;
            };

            const int window = frames(0.1);
            renderFor(frames(0.55));
            const int frozeAt = rendered;
            setGlobalParameter(*freezing, "47", "Freeze A",
                               MorphFX::ParameterId::FreezeA, 1.0f);
            renderFor(frames(0.5));
            const double heldFirst = energyIn(tail, frozeAt + frames(0.02), window);
            const double heldSecond = energyIn(tail, frozeAt + frames(0.12), window);

            // The latch's own step: the largest sample-to-sample move in the 20 ms after a
            // switch is the click a player would hear, and the 20 ms before it is the tail it
            // must not exceed. Both are read off the same render, so the figure needs no
            // second run and the bar is the render's own movement rather than a constant.
            const auto largestStep = [&](int from, int count) {
                double largest = 0.0;
                for (int channel = 0; channel < tail.getNumChannels(); ++channel) {
                    const float* data = tail.getReadPointer(channel);
                    for (int frame = std::max(1, from); frame < from + count; ++frame)
                    {
                        const double step = std::abs(static_cast<double>(data[frame]) -
                                                     static_cast<double>(data[frame - 1]));
                        largest = std::max(largest, step);
                    }
                }
                return largest;
            };
            const double stepBefore = largestStep(frozeAt - window, window);
            const double stepAfter = largestStep(frozeAt, window);

            // A burst at the input while A is frozen: a path that holds its loop and takes
            // nothing new leaves the held windows untouched, and one that held at unity but
            // still accepted input rings with the burst one delay later.
            const int burstAt = rendered;
            const int burstFrames = frames(0.02);
            for (int channel = 0; channel < tail.getNumChannels(); ++channel) {
                for (int frame = 0; frame < burstFrames; ++frame) {
                    tail.setSample(channel, burstAt + frame,
                                   ((frame / 8) % 2 == 0) ? 0.5f : -0.5f);
                }
            }
            renderFor(burstFrames + frames(0.22));
            const double burstBaseline = energyIn(tail, burstAt - window, window);
            const double burstFirst = energyIn(tail, burstAt + frames(0.02), window);
            const double burstSecond = energyIn(tail, burstAt + frames(0.12), window);
            const double burstFirstRatio =
                burstBaseline > 0.0 ? burstFirst / burstBaseline : 0.0;
            const double burstSecondRatio =
                burstBaseline > 0.0 ? burstSecond / burstBaseline : 0.0;

            const int thawedAt = rendered;
            setGlobalParameter(*freezing, "47", "Freeze A",
                               MorphFX::ParameterId::FreezeA, 0.0f);
            setGlobalParameter(*freezing, "48", "Freeze B",
                               MorphFX::ParameterId::FreezeB, 1.0f);
            renderFor(frames(0.5));
            const double decayedFirst = energyIn(tail, thawedAt + frames(0.02), window);
            const double decayedSecond = energyIn(tail, thawedAt + frames(0.12), window);
            const double thawBefore = largestStep(thawedAt - window, window);
            const double thawAfter = largestStep(thawedAt, window);

            const double heldRatio = heldFirst > 0.0 ? heldSecond / heldFirst : 0.0;
            const double decayedRatio =
                decayedFirst > 0.0 ? decayedSecond / decayedFirst : 0.0;
            freezeWorks = std::abs(heldRatio - 1.0) < 0.02 &&
                          decayedRatio > 0.2 && decayedRatio < 0.3 &&
                          std::abs(burstFirstRatio - 1.0) < 0.02 &&
                          std::abs(burstSecondRatio - 1.0) < 0.02 &&
                          stepAfter <= stepBefore * 1.50 && thawAfter <= thawBefore * 1.50;
            std::printf("freeze: held windows %.3f, thawed windows %.3f (want 1.00 and "
                        "0.25), burst windows %.3f/%.3f (want 1.00)\n",
                        heldRatio, decayedRatio, burstFirstRatio, burstSecondRatio);
            std::printf("freeze latch: step %.6f -> %.6f on, %.6f -> %.6f off (want no move)%s\n",
                        stepBefore, stepAfter, thawBefore, thawAfter,
                        freezeWorks ? "" : " MISMATCH");

            freezing->releaseResources();
        }
        else
        {
            std::printf("freeze: an instance failed to load: %s\n", freezeError.toRawUTF8());
        }
    }


    // Freezing one end with the chain after it engaged (4.1). The tap and the reverb are
    // pair-level structures that sit after the echo crossfade, so freeze holds the echo loop
    // and not them: with both engaged and A frozen, a burst still moves the render because
    // the tap hears it and the reverb follows the tap, and the render comes back to where it
    // was once they ring out. Freezing the tap and the reverb too would stop both ends
    // answering, which is what this check refuses.
    bool freezeChainWorks = false;
    {
        juce::String chainError;
        std::unique_ptr<juce::AudioPluginInstance> chained =
            instantiate(formats, bundle, chainError);
        if (chained != nullptr)
        {
            MorphFXChecks::enableMainBuses(*chained);
            chained->prepareToPlay(kSampleRate, kBlockSize);
            prepareWetPatch(*chained);
            setSideParameter(*chained, 'a', MorphFX::ParameterId::DelayTimeAMs, 100.0f);
            setSideParameter(*chained, 'a', MorphFX::ParameterId::FeedbackA, 0.5f);
            setSideParameter(*chained, 'a', MorphFX::ParameterId::TapDelayMs, 250.0f);
            setSideParameter(*chained, 'a', MorphFX::ParameterId::TapOffsetMs, 80.0f);
            setSideParameter(*chained, 'a', MorphFX::ParameterId::TapFeedback, 0.0f);
            setSideParameter(*chained, 'a', MorphFX::ParameterId::TapLevel, 1.0f);
            setSideParameter(*chained, 'a', MorphFX::ParameterId::ReverbLevel, 1.0f);
            setSideParameter(*chained, 'a', MorphFX::ParameterId::ReverbDecayS, 0.6f);

            const auto frames = [](double seconds) {
                return static_cast<int>(std::lround(seconds * kSampleRate));
            };
            juce::AudioBuffer<float> tail(2, frames(6.0));
            tail.clear();
            addImpulse(tail, 0);
            int rendered = 0;
            const auto renderFor = [&](int count) {
                juce::AudioBuffer<float> slice(tail.getArrayOfWritePointers(),
                                                tail.getNumChannels(), rendered, count);
                processAll(*chained, slice);
                rendered += count;
            };

            const int window = frames(0.1);
            renderFor(frames(0.5));
            const int frozeAt = rendered;
            setGlobalParameter(*chained, "47", "Freeze A",
                               MorphFX::ParameterId::FreezeA, 1.0f);
            renderFor(frames(2.5));
            const double steadyFirst = energyIn(tail, frozeAt + frames(2.3), window);
            const double steadySecond = energyIn(tail, frozeAt + frames(2.4), window);

            const int burstAt = rendered;
            const int burstFrames = frames(0.02);
            for (int channel = 0; channel < tail.getNumChannels(); ++channel) {
                for (int frame = 0; frame < burstFrames; ++frame) {
                    tail.setSample(channel, burstAt + frame,
                                   ((frame / 8) % 2 == 0) ? 0.5f : -0.5f);
                }
            }
            renderFor(burstFrames + frames(0.14));
            const double heardTap = energyIn(tail, burstAt + frames(0.06), window);
            renderFor(frames(0.64));
            const double heardRoom = energyIn(tail, burstAt + frames(0.70), window);
            renderFor(frames(2.1));
            const double heardSettled = energyIn(tail, burstAt + frames(2.8), window);

            const double steadyRatio = steadyFirst > 0.0 ? steadySecond / steadyFirst : 0.0;
            const double tapRatio = steadyFirst > 0.0 ? heardTap / steadyFirst : 0.0;
            const double roomRatio = steadyFirst > 0.0 ? heardRoom / steadyFirst : 0.0;
            const double settleRatio =
                steadyFirst > 0.0 ? heardSettled / steadyFirst : 0.0;
            freezeChainWorks = std::abs(steadyRatio - 1.0) < 0.02 && tapRatio > 2.0 &&
                               roomRatio > 1.2 &&
                               std::abs(settleRatio - 1.0) < 0.02;
            std::printf("freeze chain: steady %.3f, at the burst %.3f tap and %.3f room, "
                        "after %.3f (want 1.00, over 2.00/1.20, 1.00)%s\n",
                        steadyRatio, tapRatio, roomRatio, settleRatio,
                        freezeChainWorks ? "" : " MISMATCH");

            chained->releaseResources();
        }
        else
        {
            std::printf("freeze chain: an instance failed to load: %s\n",
                        chainError.toRawUTF8());
        }
    }
    // 4.5: two ends render at one level. The patch puts one end at Mix 1 and the other at Mix
    // 0.25 - about 12 dB apart - and the quieter end's trim is set from the distance the two
    // renders measure rather than from the formula, so what the check holds is the match and
    // not a constant. Every render builds its own processor: the delay lines carry state, so a
    // second end cannot be measured on the first one's tail.
    bool trimWorks = false;
    {
        // The two helpers the routing block keeps to itself: a duration in frames, and the
        // burst every level here is measured from.
        const auto frames = [](double seconds) {
            return static_cast<int>(std::lround(seconds * kSampleRate));
        };
        constexpr int kBurstFrames = 128;
        const auto prepareTrim = [](PluginProcessor& instance, float position, float trimB) {
            instance.setRateAndBufferSizeDetails(kSampleRate, kBlockSize);
            const auto writeTo = [&instance](MorphFX::ParameterId id, char side, float value) {
                if (auto* parameter = instance.getValueTreeState().getParameter(
                        PluginProcessor::programParameterId(id, side)))
                {
                    parameter->setValueNotifyingHost(MorphFX::normaliseParameter(id, value));
                }
            };
            const auto writePair = [&instance](MorphFX::ParameterId id, float value) {
                if (auto* parameter = instance.getValueTreeState().getParameter(
                        PluginProcessor::parameterId(id)))
                {
                    parameter->setValueNotifyingHost(MorphFX::normaliseParameter(id, value));
                }
            };
            for (const char side : {'a', 'b'})
            {
                writeTo(MorphFX::ParameterId::DelayTimeAMs, side, 100.0f);
                writeTo(MorphFX::ParameterId::DelayTimeBMs, side, 220.0f);
                writeTo(MorphFX::ParameterId::FeedbackA, side, 0.50f);
                writeTo(MorphFX::ParameterId::FeedbackB, side, 0.45f);
                writeTo(MorphFX::ParameterId::CrossFeedback, side, 0.0f);
                writeTo(MorphFX::ParameterId::Mix, side, 1.0f);
                writeTo(MorphFX::ParameterId::Envelope, side, 0.0f);
                writeTo(MorphFX::ParameterId::EndTrim, side, 0.0f);
            }
            // The difference the trim has to answer: one end returns at a quarter of the other.
            writeTo(MorphFX::ParameterId::Mix, 'b', 0.25f);
            writeTo(MorphFX::ParameterId::EndTrim, 'b', trimB);
            writePair(MorphFX::ParameterId::MorphPosition, position);
            writePair(MorphFX::ParameterId::MorphCurve, 0.5f);
            writePair(MorphFX::ParameterId::Ducking, 0.0f);
        };

        const auto energyOfEnd = [&](float position, float trimB) {
            PluginProcessor instance;
            prepareTrim(instance, position, trimB);
            juce::AudioBuffer<float> audio(2, frames(1.4));
            audio.clear();
            for (int frame = 0; frame < kBurstFrames; ++frame)
            {
                audio.setSample(0, frame, 0.4f);
            }
            instance.prepareToPlay(kSampleRate, kBlockSize);
            for (int offset = 0; offset < audio.getNumSamples(); offset += kBlockSize)
            {
                const int blockFrames = juce::jmin(kBlockSize, audio.getNumSamples() - offset);
                juce::AudioBuffer<float> block(audio.getArrayOfWritePointers(),
                                                audio.getNumChannels(), offset, blockFrames);
                juce::MidiBuffer midi;
                instance.processBlock(block, midi);
            }
            return channelEnergy(audio, 0, frames(0.2), frames(1.2)) +
                   channelEnergy(audio, 1, frames(0.2), frames(1.2));
        };

        const double energyA = energyOfEnd(0.0f, 0.0f);
        const double energyB = energyOfEnd(1.0f, 0.0f);
        const double gapDb = 10.0 * std::log10(energyA / energyB);
        const auto trim = static_cast<float>(gapDb);
        const double trimmedA = energyOfEnd(0.0f, trim);
        const double trimmedB = energyOfEnd(1.0f, trim);
        const double left = std::abs(10.0 * std::log10(trimmedA / trimmedB));
        trimWorks = energyA > 1.0e-6 && energyB > 1.0e-6 && gapDb > 3.0 && gapDb <= 24.0 &&
                    left < 0.05;
        std::printf("trim: ends %.3f dB apart, B at %.3f dB leaves %.3f dB%s\n", gapDb, gapDb,
                    left, trimWorks ? "" : " MISMATCH");
    }

    // 6.2: the pair's output trim moves the whole patch and nothing inside it. The same patch
    // is rendered at 0 dB and at -12 dB; the level has to fall by 12 dB, and the distance
    // between the two ends has to stay where it was, because the trim sits after both returns
    // and after the dry/wet. Every render builds its own processor, for the reason the end
    // trim's block does: a delay line carries state from one render to the next.
    bool outputTrimWorks = false;
    {
        const auto framesOf = [](double seconds) {
            return static_cast<int>(std::lround(seconds * kSampleRate));
        };
        const auto render = [&](float position, float trim) {
            PluginProcessor instance;
            instance.setRateAndBufferSizeDetails(kSampleRate, kBlockSize);
            const auto writeSide = [&instance](MorphFX::ParameterId id, char side,
                                               float value) {
                if (auto* parameter = instance.getValueTreeState().getParameter(
                        PluginProcessor::programParameterId(id, side))) {
                    parameter->setValueNotifyingHost(
                        MorphFX::normaliseParameter(id, value));
                }
            };
            const auto writePair = [&instance](MorphFX::ParameterId id, float value) {
                if (auto* parameter = instance.getValueTreeState().getParameter(
                        PluginProcessor::parameterId(id))) {
                    parameter->setValueNotifyingHost(
                        MorphFX::normaliseParameter(id, value));
                }
            };
            for (const char side : {'a', 'b'}) {
                writeSide(MorphFX::ParameterId::DelayTimeAMs, side, 100.0f);
                writeSide(MorphFX::ParameterId::DelayTimeBMs, side, 220.0f);
                writeSide(MorphFX::ParameterId::FeedbackA, side, 0.50f);
                writeSide(MorphFX::ParameterId::FeedbackB, side, 0.45f);
                writeSide(MorphFX::ParameterId::CrossFeedback, side, 0.0f);
                writeSide(MorphFX::ParameterId::Mix, side, 1.0f);
                writeSide(MorphFX::ParameterId::Envelope, side, 0.0f);
                writeSide(MorphFX::ParameterId::EndTrim, side, side == 'a' ? 0.0f : -9.0f);
            }
            writePair(MorphFX::ParameterId::MorphPosition, position);
            writePair(MorphFX::ParameterId::MorphCurve, 0.5f);
            writePair(MorphFX::ParameterId::Ducking, 0.0f);
            writePair(MorphFX::ParameterId::OutputTrim, trim);

            juce::AudioBuffer<float> audio(2, framesOf(1.4));
            audio.clear();
            for (int frame = 0; frame < 128; ++frame) {
                audio.setSample(0, frame, 0.4f);
            }
            instance.prepareToPlay(kSampleRate, kBlockSize);
            for (int offset = 0; offset < audio.getNumSamples(); offset += kBlockSize) {
                const int blockFrames =
                    juce::jmin(kBlockSize, audio.getNumSamples() - offset);
                juce::AudioBuffer<float> block(audio.getArrayOfWritePointers(),
                                                audio.getNumChannels(), offset, blockFrames);
                juce::MidiBuffer midi;
                instance.processBlock(block, midi);
            }
            return channelEnergy(audio, 0, framesOf(0.2), framesOf(1.2)) +
                   channelEnergy(audio, 1, framesOf(0.2), framesOf(1.2));
        };

        const double loudA = render(0.0f, 0.0f);
        const double loudB = render(1.0f, 0.0f);
        const double quietA = render(0.0f, -12.0f);
        const double quietB = render(1.0f, -12.0f);
        const double fall = 10.0 * std::log10(loudA / quietA);
        const double balanceBefore = 10.0 * std::log10(loudA / loudB);
        const double balanceAfter = 10.0 * std::log10(quietA / quietB);
        outputTrimWorks = outputTrimEntry && loudA > 1.0e-6 && quietA > 1.0e-6 &&
                          std::abs(fall - 12.0) < 0.15 &&
                          std::abs(balanceBefore - balanceAfter) < 0.05;
        std::printf("output trim: %.2f dB down at -12, ends %.2f -> %.2f dB apart%s\n", fall,
                    balanceBefore, balanceAfter, outputTrimWorks ? "" : " MISMATCH");
    }

    // 7.1: the wet return's tone tilt. It sits after the loops and before the dry/wet mix, so
    // it shapes what the echoes and the room return and leaves the input alone. Two steady
    // tones through one fully wet patch: the low one falls and the high one rises when the
    // control turns bright. The same patch at Mix 0 is unchanged, because the dry never passes
    // the tilt.
    bool wetTiltWorks = false;
    {
        const auto framesOf = [](double seconds) {
            return static_cast<int>(std::lround(seconds * kSampleRate));
        };
        // One 60 ms line with 0.4 of feedback, so the wet settles into a steady level that the
        // window's energy reads; every render builds its own processor, for the reason the
        // output trim's block does.
        const auto render = [&](double hertz, float tilt, float mix) {
            PluginProcessor instance;
            instance.setRateAndBufferSizeDetails(kSampleRate, kBlockSize);
            const auto writeSide = [&instance](MorphFX::ParameterId id, char side,
                                               float value) {
                if (auto* parameter = instance.getValueTreeState().getParameter(
                        PluginProcessor::programParameterId(id, side))) {
                    parameter->setValueNotifyingHost(
                        MorphFX::normaliseParameter(id, value));
                }
            };
            const auto writePair = [&instance](MorphFX::ParameterId id, float value) {
                if (auto* parameter = instance.getValueTreeState().getParameter(
                        PluginProcessor::parameterId(id))) {
                    parameter->setValueNotifyingHost(
                        MorphFX::normaliseParameter(id, value));
                }
            };
            for (const char side : {'a', 'b'}) {
                writeSide(MorphFX::ParameterId::DelayTimeAMs, side, 60.0f);
                writeSide(MorphFX::ParameterId::FeedbackA, side, 0.4f);
                writeSide(MorphFX::ParameterId::FeedbackB, side, 0.0f);
                writeSide(MorphFX::ParameterId::CrossFeedback, side, 0.0f);
                writeSide(MorphFX::ParameterId::Mix, side, mix);
                writeSide(MorphFX::ParameterId::Envelope, side, 0.0f);
                writeSide(MorphFX::ParameterId::EndTrim, side, 0.0f);
            }
            writePair(MorphFX::ParameterId::MorphPosition, 0.0f);
            writePair(MorphFX::ParameterId::Ducking, 0.0f);
            writePair(MorphFX::ParameterId::OutputTrim, 0.0f);
            writePair(MorphFX::ParameterId::WetTilt, tilt);

            const int total = framesOf(1.2);
            juce::AudioBuffer<float> audio(2, total);
            audio.clear();
            const double step = 2.0 * juce::MathConstants<double>::pi * hertz / kSampleRate;
            for (int frame = 0; frame < total; ++frame) {
                const auto sample = static_cast<float>(0.3 * std::sin(step * frame));
                audio.setSample(0, frame, sample);
                audio.setSample(1, frame, sample);
            }
            instance.prepareToPlay(kSampleRate, kBlockSize);
            for (int offset = 0; offset < total; offset += kBlockSize) {
                const int blockFrames = juce::jmin(kBlockSize, total - offset);
                juce::AudioBuffer<float> block(audio.getArrayOfWritePointers(),
                                                audio.getNumChannels(), offset, blockFrames);
                juce::MidiBuffer midi;
                instance.processBlock(block, midi);
            }
            return channelEnergy(audio, 0, framesOf(0.4), framesOf(1.1));
        };

        const double lowFlat = render(1000.0, 0.0f, 1.0f);
        const double highFlat = render(8000.0, 0.0f, 1.0f);
        const double lowTilted = render(1000.0, 1.0f, 1.0f);
        const double highTilted = render(8000.0, 1.0f, 1.0f);
        const double dryLow = render(1000.0, 0.0f, 0.0f);
        const double dryLowTilted = render(1000.0, 1.0f, 0.0f);
        const double dryHigh = render(8000.0, 0.0f, 0.0f);
        const double dryHighTilted = render(8000.0, 1.0f, 0.0f);
        const double lowMove = 10.0 * std::log10(lowTilted / lowFlat);
        const double highMove = 10.0 * std::log10(highTilted / highFlat);
        const double dryLowMove = 10.0 * std::log10(dryLowTilted / dryLow);
        const double dryHighMove = 10.0 * std::log10(dryHighTilted / dryHigh);
        wetTiltWorks = wetTiltEntry && lowFlat > 1.0e-6 && highFlat > 1.0e-6 &&
                       lowMove < -1.0 && highMove > 3.0 && std::abs(dryLowMove) < 0.01 &&
                       std::abs(dryHighMove) < 0.01;
        std::printf("wet tilt: 1 kHz %.2f dB, 8 kHz %.2f dB, dry %.3f/%.3f dB%s\n", lowMove,
                    highMove, dryLowMove, dryHighMove, wetTiltWorks ? "" : " MISMATCH");
    }

    // 4.6: the two switches that turn an end off, and the master that turns the whole effect
    // off by putting both there. An end's return leaves by its own switch, so the other end -
    // and the tap and the room the pair shares - keeps playing, and the paths keep running
    // while an end is off, so the repeats that would have played are still there when it is
    // turned on. The reference is the same patch with neither switch set: the branch that keeps
    // an unmuted pair bit-identical is what the equality below rests on.
    bool muteWorks = false;
    bool midiLearnWorks = false;
    {
        const auto framesOf = [](double seconds) {
            return static_cast<int>(std::lround(seconds * kSampleRate));
        };
        // One patch, two rendered seconds: an impulse at 50 ms, both ends a 100 ms line with
        // 0.5 of feedback, Mix 1 and no tap or room, so the wet is the two returns alone. The
        // pair of energies is the first second's and the second's; an end that is off is
        // turned back on between them, which is what the tail is measured across.
        const auto render = [&](float position, bool muteA, bool muteB,
                                bool unmuteAfterFirst) {
            PluginProcessor instance;
            instance.setRateAndBufferSizeDetails(kSampleRate, kBlockSize);
            const auto writeSide = [&instance](MorphFX::ParameterId id, char side,
                                               float value) {
                if (auto* parameter = instance.getValueTreeState().getParameter(
                        PluginProcessor::programParameterId(id, side))) {
                    parameter->setValueNotifyingHost(
                        MorphFX::normaliseParameter(id, value));
                }
            };
            const auto writePair = [&instance](MorphFX::ParameterId id, float value) {
                if (auto* parameter = instance.getValueTreeState().getParameter(
                        PluginProcessor::parameterId(id))) {
                    parameter->setValueNotifyingHost(
                        MorphFX::normaliseParameter(id, value));
                }
            };
            for (const char side : {'a', 'b'}) {
                writeSide(MorphFX::ParameterId::DelayTimeAMs, side, 100.0f);
                writeSide(MorphFX::ParameterId::DelayTimeBMs, side, 100.0f);
                writeSide(MorphFX::ParameterId::FeedbackA, side, 0.85f);
                writeSide(MorphFX::ParameterId::FeedbackB, side, 0.0f);
                writeSide(MorphFX::ParameterId::CrossFeedback, side, 0.0f);
                writeSide(MorphFX::ParameterId::Mix, side, 1.0f);
                writeSide(MorphFX::ParameterId::Envelope, side, 0.0f);
                writeSide(MorphFX::ParameterId::TapLevel, side, 0.0f);
                writeSide(MorphFX::ParameterId::ReverbLevel, side, 0.0f);
            }
            writePair(MorphFX::ParameterId::MorphPosition, position);
            writePair(MorphFX::ParameterId::MorphCurve, 0.5f);
            writePair(MorphFX::ParameterId::Ducking, 0.0f);
            writePair(MorphFX::ParameterId::MuteA, muteA ? 1.0f : 0.0f);
            writePair(MorphFX::ParameterId::MuteB, muteB ? 1.0f : 0.0f);
            juce::AudioBuffer<float> first(2, framesOf(1.0));
            juce::AudioBuffer<float> second(2, framesOf(1.0));
            first.clear();
            second.clear();
            first.setSample(0, framesOf(0.05), 0.8f);
            instance.prepareToPlay(kSampleRate, kBlockSize);
            const auto run = [&instance](juce::AudioBuffer<float>& audio) {
                for (int offset = 0; offset < audio.getNumSamples(); offset += kBlockSize) {
                    const int blockFrames =
                        juce::jmin(kBlockSize, audio.getNumSamples() - offset);
                    juce::AudioBuffer<float> block(audio.getArrayOfWritePointers(),
                                                   audio.getNumChannels(), offset,
                                                   blockFrames);
                    juce::MidiBuffer midi;
                    instance.processBlock(block, midi);
                }
            };
            run(first);
            if (unmuteAfterFirst) {
                writePair(MorphFX::ParameterId::MuteA, 0.0f);
            }
            run(second);
            return std::pair<double, double>{
                channelEnergy(first, 0, 0, first.getNumSamples()) +
                    channelEnergy(first, 1, 0, first.getNumSamples()),
                channelEnergy(second, 0, 0, second.getNumSamples()) +
                    channelEnergy(second, 1, 0, second.getNumSamples())};
        };

        const auto aLive = render(0.0f, false, false, true);
        const auto aOff = render(0.0f, true, false, true);
        const auto aOffBOn = render(0.0f, false, true, false);
        const auto bLive = render(1.0f, false, false, true);
        const auto bOff = render(1.0f, false, true, true);
        const auto bOffAOn = render(1.0f, true, false, false);
        const auto bothOff = render(0.5f, true, true, false);

        const auto relative = [](double a, double b) {
            return std::abs(a - b) / juce::jmax(1.0e-12, juce::jmax(a, b));
        };
        const bool eachOwnEndOff = aLive.first > 1.0e-6 && bLive.first > 1.0e-6 &&
                                   aOff.first < 1.0e-9 && bOff.first < 1.0e-9;
        const bool otherEndUntouched = relative(aLive.first, aOffBOn.first) < 1.0e-9 &&
                                       relative(bLive.first, bOffAOn.first) < 1.0e-9;
        const bool pairOff = bothOff.first < 1.0e-9;
        const double tailDb = 10.0 * std::log10(juce::jmax(1.0e-12, aOff.second) /
                                               juce::jmax(1.0e-12, aLive.second));
        const bool tailKept = aOff.second > 1.0e-6 && std::abs(tailDb) < 0.001;
        muteWorks = eachOwnEndOff && otherEndUntouched && pairOff && tailKept;
        std::printf("mute: A off leaves %.6f, B off leaves %.6f, both off %.6f,"
                    " other end untouched %.6f, the loop kept %.3f dB%s\n",
                    aOff.first, bOff.first, bothOff.first,
                    juce::jmax(relative(aLive.first, aOffBOn.first),
                               relative(bLive.first, bOffAOn.first)),
                    tailDb, muteWorks ? "" : " MISMATCH");
    }


    // 4.3: a scramble is a patch the host's parameters and state can carry. The draw is
    // deterministic from a seed, so the check names what it expects - all thirty-five per-end
    // ids (the twenty-two program values and the thirteen Modern ones) carrying the seed's draw
    // bit for bit, one valid set at both ends, the pair's own controls untouched - and what a
    // project must keep.
    bool scrambleWorks = false;
    {
        PluginProcessor scrambled;
        const auto pairParameter = [&scrambled](MorphFX::ParameterId id) {
            return scrambled.getValueTreeState().getParameter(PluginProcessor::parameterId(id));
        };
        const auto pairValue = [&scrambled](MorphFX::ParameterId id) {
            return scrambled.getValueTreeState()
                .getRawParameterValue(PluginProcessor::parameterId(id))
                ->load();
        };
        const auto sideValue = [&scrambled](MorphFX::ParameterId id, char side) {
            return scrambled.getValueTreeState()
                .getRawParameterValue(PluginProcessor::programParameterId(id, side))
                ->load();
        };
        const auto writePair = [&pairParameter](MorphFX::ParameterId id, float value) {
            if (auto* parameter = pairParameter(id))
            {
                parameter->setValueNotifyingHost(MorphFX::normaliseParameter(id, value));
            }
        };
        // The states this check compares are a draw and its echo, not a measurement, so
        // they are equal to a float's worth rather than a level's.
        const auto about = [](float left, float right) {
            return std::abs(left - right) <= 1.0e-5f * std::max(1.0f, std::abs(left));
        };

        writePair(MorphFX::ParameterId::MorphPosition, 0.7f);
        writePair(MorphFX::ParameterId::Ducking, 0.4f);
        const float durationBefore = pairValue(MorphFX::ParameterId::MorphDurationMs);
        const float delayBefore = sideValue(MorphFX::ParameterId::DelayTimeAMs, 'a');

        scrambled.scramble(7u);

        // The draw is deterministic, so the adapter's result is compared with it id for id:
        // a value carried through the wrong parameter, or clamped by a range that does not
        // match the table, is not the patch the seed names. This is the range check too - a
        // parameter that clamped a drawn value could not match it.
        const MorphFX::RandomizedPatch expected = MorphFX::Randomizer(7u).nextPatch();
        bool carried = true;
        for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
        {
            const MorphFX::ParameterId id = PluginProcessor::kProgramParameters[i];
            carried = carried && about(sideValue(id, 'a'), expected.a.get(id)) &&
                      about(sideValue(id, 'b'), expected.b.get(id));
        }
        for (std::size_t i = 0; i < PluginProcessor::kModernParameterCount; ++i)
        {
            const MorphFX::ParameterId id = PluginProcessor::kModernParameters[i];
            carried = carried && about(sideValue(id, 'a'), expected.a.get(id)) &&
                      about(sideValue(id, 'b'), expected.b.get(id));
        }

        const MorphFX::GraphTopology drawnA = scrambled.getMorphController().getTopologyA();
        const bool oneSet = scrambled.getMorphController().getTopologyB() == drawnA &&
                            MorphFX::validateTopology(drawnA) == MorphFX::GraphError::None;
        const bool pairKept =
            about(pairValue(MorphFX::ParameterId::MorphPosition), 0.7f) &&
            about(pairValue(MorphFX::ParameterId::Ducking), 0.4f) &&
            about(pairValue(MorphFX::ParameterId::MorphDurationMs), durationBefore);
        const bool redrawn =
            !about(sideValue(MorphFX::ParameterId::DelayTimeAMs, 'a'), delayBefore);

        const float seed7Delay = sideValue(MorphFX::ParameterId::DelayTimeAMs, 'a');
        const float seed7Tone = sideValue(MorphFX::ParameterId::FeedbackToneB, 'b');
        scrambled.scramble(7u);
        const bool repeats =
            about(sideValue(MorphFX::ParameterId::DelayTimeAMs, 'a'), seed7Delay) &&
            about(sideValue(MorphFX::ParameterId::FeedbackToneB, 'b'), seed7Tone);
        scrambled.scramble(8u);
        const bool differs =
            !about(sideValue(MorphFX::ParameterId::DelayTimeAMs, 'a'), seed7Delay);
        const MorphFX::GraphTopology lastSet = scrambled.getMorphController().getTopologyA();

        scrambled.setRateAndBufferSizeDetails(kSampleRate, kBlockSize);
        scrambled.prepareToPlay(kSampleRate, kBlockSize);
        juce::AudioBuffer<float> block(2, kBlockSize);
        juce::MidiBuffer silence;
        bool allFinite = true;
        double peak = 0.0;
        for (int pass = 0; pass < 12; ++pass)
        {
            for (int channel = 0; channel < 2; ++channel)
            {
                float* const samples = block.getWritePointer(channel);
                for (int frame = 0; frame < kBlockSize; ++frame)
                {
                    const double seconds =
                        static_cast<double>(pass * kBlockSize + frame) / kSampleRate;
                    samples[frame] = static_cast<float>(
                        0.4 * std::sin(juce::MathConstants<double>::twoPi * 220.0 * seconds));
                }
            }
            scrambled.processBlock(block, silence);
            for (int channel = 0; channel < 2; ++channel)
            {
                const float* const samples = block.getReadPointer(channel);
                for (int frame = 0; frame < kBlockSize; ++frame)
                {
                    allFinite = allFinite && std::isfinite(samples[frame]);
                    peak = std::max(peak, std::abs(static_cast<double>(samples[frame])));
                }
            }
        }
        const bool audible = allFinite && peak > 1.0e-4;

        juce::MemoryBlock state;
        scrambled.getStateInformation(state);
        PluginProcessor reloaded;
        reloaded.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        const bool stateKept =
            about(reloaded.getValueTreeState()
                     .getRawParameterValue(PluginProcessor::programParameterId(
                         MorphFX::ParameterId::DelayTimeAMs, 'a'))
                     ->load(),
                 sideValue(MorphFX::ParameterId::DelayTimeAMs, 'a')) &&
            reloaded.getMorphController().getTopologyA() == lastSet;

        scrambleWorks = carried && oneSet && pairKept && redrawn && repeats && differs &&
                        audible && stateKept;
        std::printf("scramble: seed 7 carried %s, one set %s, pair kept %s, redrawn %s,"
                    " repeats %s, differs %s, peak %.4f, state %s%s\n",
                    carried ? "yes" : "no", oneSet ? "yes" : "no",
                    pairKept ? "yes" : "no", redrawn ? "yes" : "no",
                    repeats ? "yes" : "no", differs ? "yes" : "no", peak,
                    stateKept ? "yes" : "no", scrambleWorks ? "" : " MISMATCH");
    }

    // 4.4: the routing mode is where an end's wet leaves. One burst into the left channel, one
    // echo at 100 ms with 0.5 of feedback, Mix 1 and no modulation, so the repeat's own channel
    // is the whole claim: in Stereo it stays left, in PingPong it answers right and the repeat
    // after it is back on the left, in Mono both channels carry it equally. A mode that only
    // reordered the outputs would leave the second repeat on the side the first one took.
    bool routingWorks = false;
    {
        constexpr int kEchoFrames = 4800;   // 100 ms at 48 kHz
        constexpr int kWindowFrames = 192;  // 4 ms, the repeat's own arrival
        constexpr int kBurstFrames = 128;
        struct Repeats
        {
            double leftFirst;
            double rightFirst;
            double leftSecond;
            double rightSecond;
        };

        // A fresh instance per mode: the render is a patch of its own, so a mode cannot be
        // read through the tail or the settings a mode before it left behind.
        const auto prepareRouting = [](PluginProcessor& instance, int mode) {
            instance.setRateAndBufferSizeDetails(kSampleRate, kBlockSize);
            const auto write = [&instance](MorphFX::ParameterId id, char side, float value) {
                if (auto* parameter = instance.getValueTreeState().getParameter(
                        PluginProcessor::programParameterId(id, side)))
                {
                    parameter->setValueNotifyingHost(
                        MorphFX::normaliseParameter(id, value));
                }
            };
            for (const char side : {'a', 'b'})
            {
                write(MorphFX::ParameterId::Mix, side, 1.0f);
                write(MorphFX::ParameterId::ModFxLevel, side, 1.0f);
                write(MorphFX::ParameterId::EchoFxLevel, side, 1.0f);
                write(MorphFX::ParameterId::CrossFeedback, side, 0.0f);
                write(MorphFX::ParameterId::LfoDepthMs, side, 0.0f);
                write(MorphFX::ParameterId::Lfo2DepthMs, side, 0.0f);
                write(MorphFX::ParameterId::Envelope, side, 0.0f);
                write(MorphFX::ParameterId::FilterCutoffHz, side, 20000.0f);
                write(MorphFX::ParameterId::DelayTimeAMs, side, 100.0f);
                write(MorphFX::ParameterId::DelayTimeBMs, side, 100.0f);
                write(MorphFX::ParameterId::FeedbackA, side, 0.5f);
                write(MorphFX::ParameterId::FeedbackB, side, 0.5f);
                write(MorphFX::ParameterId::RoutingMode, side, static_cast<float>(mode));
            }
            if (auto* const position = instance.getValueTreeState().getParameter(
                    PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition)))
            {
                position->setValueNotifyingHost(0.0f);
            }
        };

        const auto measure = [&prepareRouting](int mode) {
            PluginProcessor instance;
            prepareRouting(instance, mode);
            juce::AudioBuffer<float> audio(2, kEchoFrames * 3);
            audio.clear();
            for (int frame = 0; frame < kBurstFrames; ++frame)
            {
                audio.setSample(0, frame, 0.4f);
            }
            instance.prepareToPlay(kSampleRate, kBlockSize);
            processAll(instance, audio);

            return Repeats{channelEnergy(audio, 0, kEchoFrames, kWindowFrames),
                           channelEnergy(audio, 1, kEchoFrames, kWindowFrames),
                           channelEnergy(audio, 0, 2 * kEchoFrames, kWindowFrames),
                           channelEnergy(audio, 1, 2 * kEchoFrames, kWindowFrames)};
        };

        const Repeats stereo = measure(0);
        const Repeats pingPong = measure(1);
        const Repeats mono = measure(2);

        const bool stereoKeeps = stereo.leftFirst > 1.0e-3 &&
                                 stereo.leftFirst > 4.0 * stereo.rightFirst &&
                                 stereo.leftSecond > 4.0 * stereo.rightSecond;
        const bool pingPongExchanges =
            pingPong.rightFirst > 1.0e-3 && pingPong.leftSecond > 1.0e-3 &&
            pingPong.rightFirst > 4.0 * pingPong.leftFirst &&
            pingPong.leftSecond > 4.0 * pingPong.rightSecond;
        const bool monoCentres =
            mono.leftFirst > 1.0e-3 &&
            std::abs(mono.leftFirst - mono.rightFirst) <= mono.leftFirst * 0.02;

        // A frozen path generates no new repeats, and the mode is applied to the return of a
        // new one, so freezing stops the crossing. What it holds is the loop the mode already
        // wrote: the repeats ping-pong placed stay on the channels they reached, so the held
        // texture is the one the end was playing and not a Stereo re-route. Freezing A after
        // the first repeat and lifting it at 320 ms shows both halves - the held windows at
        // 200 and 300 ms carry the same channel, which is where the second repeat landed, and
        // the repeat read at 500 ms, the first one written after the release, is on the other.
        // A frozen loop that kept swapping its write would move that content a delay later, so
        // the 300 ms window would have swapped sides.
        bool frozenHolds = false;
        bool frozenResumes = false;
        {
            PluginProcessor instance;
            prepareRouting(instance, 1);
            auto* const freeze = instance.getValueTreeState().getParameter(
                PluginProcessor::parameterId(MorphFX::ParameterId::FreezeA));
            const auto setFrozen = [freeze](bool on) {
                if (freeze != nullptr)
                {
                    freeze->setValueNotifyingHost(MorphFX::normaliseParameter(
                        MorphFX::ParameterId::FreezeA, on ? 1.0f : 0.0f));
                }
            };

            juce::AudioBuffer<float> audio(2, kEchoFrames * 6);
            audio.clear();
            for (int frame = 0; frame < kBurstFrames; ++frame)
            {
                audio.setSample(0, frame, 0.4f);
            }

            instance.prepareToPlay(kSampleRate, kBlockSize);
            // Both land on host-block starts, so the switch is where the block is.
            constexpr int kFreezeFrom = 6144;    // 128 ms, after the first repeat
            constexpr int kReleaseFrom = 15360;  // 320 ms, a repeat's length before the fifth
            for (int offset = 0; offset < audio.getNumSamples(); offset += kBlockSize)
            {
                setFrozen(offset >= kFreezeFrom && offset < kReleaseFrom);
                const int frames = juce::jmin(kBlockSize, audio.getNumSamples() - offset);
                juce::AudioBuffer<float> block(audio.getArrayOfWritePointers(),
                                                audio.getNumChannels(), offset, frames);
                juce::MidiBuffer midi;
                instance.processBlock(block, midi);
            }

            const double heldLeft = channelEnergy(audio, 0, 2 * kEchoFrames, kWindowFrames);
            const double heldRight = channelEnergy(audio, 1, 2 * kEchoFrames, kWindowFrames);
            const double stillLeft = channelEnergy(audio, 0, 3 * kEchoFrames, kWindowFrames);
            const double stillRight = channelEnergy(audio, 1, 3 * kEchoFrames, kWindowFrames);
            const double resumedLeft =
                channelEnergy(audio, 0, 5 * kEchoFrames, kWindowFrames);
            const double resumedRight =
                channelEnergy(audio, 1, 5 * kEchoFrames, kWindowFrames);

            frozenHolds = heldLeft > 1.0e-3 && stillLeft > 1.0e-3 &&
                          heldRight < heldLeft * 0.05 && stillRight < stillLeft * 0.05;
            frozenResumes = resumedRight > 1.0e-3 && resumedLeft < resumedRight * 0.05;
            std::printf("routing frozen: held %.4f/%.4f, still %.4f/%.4f, after release "
                        "%.4f/%.4f%s\n",
                        heldLeft, heldRight, stillLeft, stillRight, resumedLeft, resumedRight,
                        (frozenHolds && frozenResumes) ? "" : " MISMATCH");
        }

        routingWorks = stereoKeeps && pingPongExchanges && monoCentres && frozenHolds &&
                       frozenResumes;
        std::printf("routing: stereo %.4f/%.4f then %.4f/%.4f, ping-pong %.4f/%.4f then "
                    "%.4f/%.4f, mono %.4f/%.4f%s\n",
                    stereo.leftFirst, stereo.rightFirst, stereo.leftSecond,
                    stereo.rightSecond, pingPong.leftFirst, pingPong.rightFirst,
                    pingPong.leftSecond, pingPong.rightSecond, mono.leftFirst,
                    mono.rightFirst, routingWorks ? "" : " MISMATCH");
    }

    // The key (6.1) is a second input bus, and a signal on it lowers the wet without reaching
    // the output. The instance is its own, because a host that plugs a key in hands the wrapper
    // a buffer with the key's channels after the main ones, and this check is the only one that
    // does. The repeat is a second after the tone, so the duck on that tone has let go by the
    // time the repeat arrives: what the depth lowers there is the key's doing.
    bool keyBusWorks = false;
    bool keyDucksWet = false;
    {
        juce::String keyError;
        std::unique_ptr<juce::AudioPluginInstance> keyed =
            instantiate(formats, bundle, keyError);
        if (keyed != nullptr)
        {
            constexpr int kKeyFrames = 72000;    // 1.5 s at 48 kHz
            constexpr int kToneFrames = 9600;    // 200 ms of 1 kHz
            constexpr int kKeyFrom = 45600;      // 950 ms: before the repeat arrives
            constexpr int kRepeatFrom = 48480;   // 1010 ms
            constexpr int kRepeatFrames = 8640;  // 180 ms
            constexpr float kDelayMs = 1000.0f;

            // The bus is there under its own name and starts off: switching it on is a host's
            // own layout call, and it is the only thing this instance differs by.
            const bool named = keyed->getBusCount(true) == 2 &&
                               keyed->getBus(true, 1)->getName() == "Sidechain" &&
                               !keyed->getBus(true, 1)->isEnabled();
            auto layout = keyed->getBusesLayout();
            layout.inputBuses.getReference(1) = juce::AudioChannelSet::stereo();
            keyBusWorks = named && keyed->setBusesLayout(layout) &&
                          keyed->getBus(true, 1)->isEnabled();
            keyed->prepareToPlay(kSampleRate, kBlockSize);

            prepareWetPatch(*keyed);
            setSideParameter(*keyed, 'a', MorphFX::ParameterId::DelayTimeAMs, kDelayMs);
            setSideParameter(*keyed, 'a', MorphFX::ParameterId::DelayTimeBMs, kDelayMs);
            const juce::String duckId =
                PluginProcessor::parameterId(MorphFX::ParameterId::Ducking);

            // One render of the same main audio - the tone, then silence - with the key and the
            // depth as the only differences. The key's tone covers the repeat's own window.
            const auto wetOfRepeat = [&](bool keyTone, float ducking) {
                setGlobalParameter(*keyed, duckId, "Ducking", MorphFX::ParameterId::Ducking,
                                   ducking);
                juce::AudioBuffer<float> audio(4, kKeyFrames);
                audio.clear();
                for (int frame = 0; frame < kToneFrames; ++frame)
                {
                    const double phase = 2.0 * juce::MathConstants<double>::pi * 1000.0 *
                                         static_cast<double>(frame) / kSampleRate;
                    const float value = 0.5f * static_cast<float>(std::sin(phase));
                    audio.setSample(0, frame, value);
                    audio.setSample(1, frame, value);
                    if (keyTone)
                    {
                        audio.setSample(2, kKeyFrom + frame, value);
                        audio.setSample(3, kKeyFrom + frame, value);
                    }
                }
                processAll(*keyed, audio);
                return channelEnergy(audio, 0, kRepeatFrom, kRepeatFrames) +
                       channelEnergy(audio, 1, kRepeatFrom, kRepeatFrames);
            };

            const double open = wetOfRepeat(false, 0.0f);
            const double keyedOpen = wetOfRepeat(true, 0.0f);
            const double keyedDucked = wetOfRepeat(true, 1.0f);
            // The key's own signal never reaches the output: with the depth at 0 the repeat is
            // the one it is without a key at all. With the depth open it is gone, and only the
            // key is left to do it - the main audio is the same in both renders.
            const bool keyIsSilent =
                open > 1.0e-4 && std::abs(keyedOpen - open) <= 1.0e-6 * open;
            keyDucksWet = keyIsSilent && keyedDucked < 0.1 * open;
            std::printf("key: bus %s; wet %.6f with no key, %.6f with the key and duck 0,"
                        " %.6f with the key and duck 1%s\n",
                        keyBusWorks ? "on" : "off", open, keyedOpen, keyedDucked,
                        keyDucksWet ? "" : " MISMATCH");
            keyed->releaseResources();
        }
        else
        {
            std::printf("key: an instance failed to load: %s\n", keyError.toRawUTF8());
        }
    }

    // Position is a matrix destination (6.3): a cell aimed there moves the morph itself, so a
    // row of LFO 1 sweeps the pair from one end to the other. One impulse arrives at the LFO's
    // peak and one at its trough, and each path's echo is read in its own window: the peak
    // window hears path B and the trough window path A, which is the ends crossing. The same
    // patch with the cell at 0 hears path A only, so the cell is what moves it.
    bool positionCellWorks = false;
    {
        constexpr int kSweepFrames = 384000;  // 8 s at 48 kHz, one 0.125 Hz cycle
        constexpr int kPeakAt = 96000;        // 2 s: the LFO is at +1
        constexpr int kTroughAt = 288000;     // 6 s: the LFO is at -1
        constexpr int kEchoAFrames = 4800;    // 100 ms, path A's delay
        constexpr int kEchoBFrames = 26400;   // 550 ms, path B's delay
        constexpr int kWindowFrames = 2400;   // 50 ms around each echo
        constexpr float kLfoHz = 0.125f;

        struct Sweep
        {
            bool loaded = false;
            double peakA = 0.0;
            double peakB = 0.0;
            double troughA = 0.0;
            double troughB = 0.0;
        };

        // One render with the routing cell at `percent`, written to both ends so the morph's
        // interpolation keeps the weight as Position moves.
        const auto sweepOf = [&](int percent) {
            Sweep result;
            // The matrix is program data rather than a parameter, so the host has no id for a
            // cell: this builds the processor itself and writes the cell through the call the
            // window uses. Both ends carry the same weight, so the morph's interpolation keeps
            // it as Position moves.
            PluginProcessor swept;
            MorphFXChecks::enableMainBuses(swept);
            swept.prepareToPlay(kSampleRate, kBlockSize);
            prepareWetPatch(swept);
            const auto destination =
                static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::Position);
            const auto source = static_cast<std::uint32_t>(MorphFX::MatrixSource::Lfo1);
            for (const char side : {'a', 'b'})
            {
                setSideParameter(swept, side, MorphFX::ParameterId::DelayTimeAMs, 100.0f);
                setSideParameter(swept, side, MorphFX::ParameterId::DelayTimeBMs, 550.0f);
                setSideParameter(swept, side, MorphFX::ParameterId::LfoFrequencyHz, kLfoHz);
                if (!swept.setMatrixCell(side, source, destination, percent))
                {
                    std::printf("position: the grid refused the Position cell\n");
                    return result;
                }
            }
            juce::AudioBuffer<float> audio(2, kSweepFrames);
            audio.clear();
            addImpulse(audio, kPeakAt);
            addImpulse(audio, kTroughAt);
            processAll(swept, audio);
            const auto echo = [&audio](int start) {
                return channelEnergy(audio, 0, start, kWindowFrames) +
                       channelEnergy(audio, 1, start, kWindowFrames);
            };
            result.peakA = echo(kPeakAt + kEchoAFrames);
            result.peakB = echo(kPeakAt + kEchoBFrames);
            result.troughA = echo(kTroughAt + kEchoAFrames);
            result.troughB = echo(kTroughAt + kEchoBFrames);
            result.loaded = true;
            swept.releaseResources();
            return result;
        };

        const Sweep open = sweepOf(0);
        const Sweep driven = sweepOf(100);
        const bool peakIsB = driven.peakB > 1.0e-4 && driven.peakA < 0.05 * driven.peakB;
        const bool troughIsA =
            driven.troughA > 1.0e-4 && driven.troughB < 0.05 * driven.troughA;
        const bool openIsA = open.peakA > 1.0e-4 && open.peakB < 0.05 * open.peakA &&
                             open.troughB < 0.05 * open.troughA;
        positionCellWorks = open.loaded && driven.loaded && peakIsB && troughIsA && openIsA;
        std::printf("position: cell 100 peak %.6f/%.6f, trough %.6f/%.6f; cell 0 peak "
                    "%.6f/%.6f, trough %.6f/%.6f%s\n",
                    driven.peakA, driven.peakB, driven.troughA, driven.troughB, open.peakA,
                    open.peakB, open.troughA, open.troughB,
                    positionCellWorks ? "" : " MISMATCH");
    }

    // A drawn source in the matrix (8.2) moves the render: one cell on path A's level makes
    // each 100 ms window of the return a different level, because the row arrives at a new
    // level every 10 ms of audio whatever the block size is. The same patch with the cell at 0
    // gives every window the same level, so the cell is what moves it. Path A is the one the
    // patch plays at Position 0, and its level is `ModFxLevel`; the other path's level would
    // move nothing until the pair crosses.
    bool randomSourceWorks = false;
    {
        constexpr int kRenderFrames = 48000 * 3;
        constexpr int kSkipFrames = 14400;   // 300 ms: both paths' echoes have arrived
        constexpr int kWindowFrames = 4800;  // 100 ms, ten levels of the row
        constexpr float kWetBase = 0.5f;
        constexpr std::uint32_t kRandomSource = 3;  // MatrixSource::Random (8.2)

        // One render with the cell at `percent`, written at both ends, so a morph cannot hide
        // it. Returns the lowest and highest window energy after the echoes arrive.
        const auto spreadOf = [&](int percent) {
            PluginProcessor run;
            MorphFXChecks::enableMainBuses(run);
            run.prepareToPlay(kSampleRate, kBlockSize);
            prepareWetPatch(run);
            const auto destination =
                static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::ModFxLevel);
            for (const char side : {'a', 'b'})
            {
                setSideParameter(run, side, MorphFX::ParameterId::DelayTimeAMs, 100.0f);
                setSideParameter(run, side, MorphFX::ParameterId::DelayTimeBMs, 550.0f);
                setSideParameter(run, side, MorphFX::ParameterId::ModFxLevel, kWetBase);
                if (!run.setMatrixCell(side, kRandomSource, destination, percent))
                {
                    std::printf("random: the grid refused the path A level cell\n");
                    return std::pair{0.0, 0.0};
                }
            }
            juce::AudioBuffer<float> audio(2, kRenderFrames);
            for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            {
                auto* samples = audio.getWritePointer(channel);
                for (int frame = 0; frame < kRenderFrames; ++frame)
                {
                    const double seconds = static_cast<double>(frame) / kSampleRate;
                    samples[frame] = static_cast<float>(
                        0.5 * std::sin(juce::MathConstants<double>::twoPi * 1000.0 * seconds));
                }
            }
            processAll(run, audio);
            double lowest = 0.0;
            double highest = 0.0;
            bool first = true;
            for (int start = kSkipFrames; start + kWindowFrames <= kRenderFrames;
                 start += kWindowFrames)
            {
                const double energy = energyIn(audio, start, kWindowFrames);
                lowest = first ? energy : juce::jmin(lowest, energy);
                highest = first ? energy : juce::jmax(highest, energy);
                first = false;
            }
            run.releaseResources();
            return std::pair{lowest, highest};
        };

        const auto quiet = spreadOf(0);
        const auto drawn = spreadOf(100);
        const bool steady = quiet.first > 0.0 && quiet.second < quiet.first * 1.001;
        const bool moves = drawn.first > 0.0 && drawn.second > drawn.first * 1.2;
        randomSourceWorks = steady && moves;
        std::printf("random source: cell 100 windows %.6f..%.6f, cell 0 windows "
                    "%.6f..%.6f%s\n",
                    drawn.first, drawn.second, quiet.first, quiet.second,
                    randomSourceWorks ? "" : " MISMATCH");
    }

    // A program change from the host's own MIDI input selects the row it names (4.2): the
    // wrapper hands the message to the block, and the row is written on the message thread. The
    // host's own program index is the host's, not the plugin's, so the row is proved by what it
    // plays: the message must leave the pair on the values the host gets when it selects row 1.
    bool programChangeWorks = false;
    bool hostProgramWorks = false;
    {
        auto* const delay = findParameter(*plugin, "a0", "A: Delay A");
        const auto delayText = [delay] {
            return delay != nullptr ? delay->getText(delay->getValue(), 32) : juce::String();
        };
        const auto settle = [] {
            juce::MessageManager::getInstance()->runDispatchLoopUntil(200);
        };
        plugin->setCurrentProgram(1);
        settle();
        const juce::String rowOne = delayText();
        plugin->setCurrentProgram(0);
        settle();
        const juce::String before = delayText();

        juce::AudioBuffer<float> block(2, kBlockSize);
        block.clear();
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::programChange(1, 1), 0);
        plugin->processBlock(block, midi);
        settle();
        const juce::String after = delayText();
        programChangeWorks = !rowOne.isEmpty() && after == rowOne && after != before;

        // A host's program display reads the index and the name back (4.2), so a row that
        // plays must be the row the host names. The wrapper's program parameter carries the
        // index, and it follows only when the plugin announces the change.
        const juce::String rowOneName = plugin->getProgramName(1);
        const int hostRow = plugin->getCurrentProgram();
        const juce::String hostName = plugin->getProgramName(hostRow);
        hostProgramWorks = hostRow == 1 && !rowOneName.isEmpty() && hostName == rowOneName;
        std::printf("host program: %d (%s) after a MIDI change%s\n", hostRow,
                    hostName.toRawUTF8(), hostProgramWorks ? "" : " MISMATCH");
        std::printf("program change: row 1, A delay %s -> %s at %.1f ms\n",
                    before.toRawUTF8(), after.toRawUTF8(),
                    static_cast<double>(after.getFloatValue()));
    }

    // A note from the host's MIDI input starts the pair's glide (8.1): the move heads for the
    // end the pair is not at and lands there after the morph Duration, so a player can put the
    // move on the beat. Path A is 100 ms and path B is 550 ms, so one impulse says which end
    // sounds when its echo arrives. The pair's blend is read at the echo, not at the input, so
    // each impulse sounds before its note: the first at A, the second at B after one note, and
    // the third back at A after a second note. The same render with no note is the control: it
    // stays at A.
    bool noteGlideWorks = false;
    {
        constexpr int kFirstAt = 512 * 28;    // 298 ms, before any note
        constexpr int kNoteOneAt = 512 * 85;  // 906 ms, after both of its echoes
        constexpr int kSecondAt = 512 * 131;  // 1397 ms, a Duration after the press
        constexpr int kNoteTwoAt = 512 * 187; // 1994 ms, the second key press
        constexpr int kThirdAt = 512 * 234;   // 2496 ms, a Duration after the second
        constexpr int kFrames = 512 * 300;
        constexpr int kWindowFrames = 1200;  // 25 ms around an echo
        constexpr int kDurationMs = 400;
        constexpr int kDelayAMs = 100;
        constexpr int kDelayBMs = 550;

        struct NoteRun
        {
            double firstA = 0.0;
            double firstB = 0.0;
            double secondA = 0.0;
            double secondB = 0.0;
            double thirdA = 0.0;
            double thirdB = 0.0;
        };

        const auto run = [&](bool withNotes) {
            NoteRun result;
            setGlobalParameter(*plugin, "9", "Morph Position",
                               MorphFX::ParameterId::MorphPosition, 0.0f);
            setGlobalParameter(*plugin, "11", "Morph Duration",
                               MorphFX::ParameterId::MorphDurationMs,
                               static_cast<float>(kDurationMs));
            juce::AudioBuffer<float> audio(2, kFrames);
            audio.clear();
            addImpulse(audio, kFirstAt);
            addImpulse(audio, kSecondAt);
            addImpulse(audio, kThirdAt);
            for (int offset = 0; offset < kFrames; offset += kBlockSize)
            {
                const int frames = juce::jmin(kBlockSize, kFrames - offset);
                juce::AudioBuffer<float> block(audio.getArrayOfWritePointers(),
                                               audio.getNumChannels(), offset, frames);
                juce::MidiBuffer midi;
                const bool noteHere =
                    withNotes && (offset == kNoteOneAt || offset == kNoteTwoAt);
                if (noteHere)
                {
                    midi.addEvent(
                        juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 0);
                }
                plugin->processBlock(block, midi);
                if (noteHere)
                {
                    // The move's start is the message thread's, so it needs the loop to run
                    // before the next block, as a host's does.
                    juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
                }
            }
            const auto echo = [&audio](int impulse, int delayMs) {
                const int start = impulse + 48 * delayMs - kWindowFrames / 2;
                return energyIn(audio, start, kWindowFrames);
            };
            result.firstA = echo(kFirstAt, kDelayAMs);
            result.firstB = echo(kFirstAt, kDelayBMs);
            result.secondA = echo(kSecondAt, kDelayAMs);
            result.secondB = echo(kSecondAt, kDelayBMs);
            result.thirdA = echo(kThirdAt, kDelayAMs);
            result.thirdB = echo(kThirdAt, kDelayBMs);
            return result;
        };

        const auto only = [](double loud, double quiet) {
            return loud > 1.0e-5 && quiet < 0.05 * loud;
        };
        for (const char side : {'a', 'b'})
        {
            setSideParameter(*plugin, side, MorphFX::ParameterId::DelayTimeAMs,
                             static_cast<float>(kDelayAMs));
            setSideParameter(*plugin, side, MorphFX::ParameterId::DelayTimeBMs,
                             static_cast<float>(kDelayBMs));
        }
        // The two lines travel from another patch's 40 ms, and the echo of an impulse fed while
        // they move arrives early or late: one render lets their travel finish before the first
        // impulse is measured, and its result is thrown away.
        run(false);
        const NoteRun noted = run(true);
        const NoteRun plain = run(false);
        noteGlideWorks = only(noted.firstA, noted.firstB) &&
                         only(noted.secondB, noted.secondA) &&
                         only(noted.thirdA, noted.thirdB) &&
                         only(plain.firstA, plain.firstB) &&
                         only(plain.secondA, plain.secondB) &&
                         only(plain.thirdA, plain.thirdB);
        std::printf("note glide: A/B after each note %.4f/%.4f, %.4f/%.4f, %.4f/%.4f; with "
                    "no note %.4f/%.4f, %.4f/%.4f, %.4f/%.4f%s\n",
                    noted.firstA, noted.firstB, noted.secondA, noted.secondB, noted.thirdA,
                    noted.thirdB, plain.firstA, plain.firstB, plain.secondA, plain.secondB,
                    plain.thirdA, plain.thirdB, noteGlideWorks ? "" : " MISMATCH");
    }

    // A recorded gesture (Plan 4.4) plays back at the span it was recorded at. The two ends
    // are the same patch with different output trims, so Position is audible as level alone
    // - no delay-time sweep confuses the measurement. The capture holds A for half a second
    // and then jumps to B, and the replay's train of impulses shows where the level rises:
    // at half of the replay, because that is what the capture took.
    bool gestureWorks = false;
    {
        prepareWetPatch(*plugin);
        // The ends differ in one value only, so the level the check follows is Position's.
        for (const char side : {'a', 'b'})
        {
            setSideParameter(*plugin, side, MorphFX::ParameterId::DelayTimeAMs, 40.0f);
            setSideParameter(*plugin, side, MorphFX::ParameterId::DelayTimeBMs, 40.0f);
        }
        setSideParameter(*plugin, 'a', MorphFX::ParameterId::EndTrim, -24.0f);
        setSideParameter(*plugin, 'b', MorphFX::ParameterId::EndTrim, 0.0f);
        const auto position = [&plugin](float value) {
            setGlobalParameter(*plugin, "9", "Morph Position",
                               MorphFX::ParameterId::MorphPosition, value);
        };
        const auto switchOn = [&plugin](MorphFX::ParameterId id, const juce::String& text,
                                        const juce::String& name, float value) {
            setGlobalParameter(*plugin, text, name, id, value);
        };

        // Capture: half a second at A, then half a second at B, with a silent block each.
        position(0.0f);
        switchOn(MorphFX::ParameterId::GestureRecord, "55", "Record Gesture", 1.0f);
        constexpr int kBlockFrames = 256;
        constexpr int kBlocks = static_cast<int>(48000 / kBlockFrames); // one second
        juce::AudioBuffer<float> silent(2, kBlockFrames);
        for (int block = 0; block < kBlocks; ++block)
        {
            position(block < kBlocks / 2 ? 0.0f : 1.0f);
            silent.clear();
            juce::MidiBuffer midi;
            plugin->processBlock(silent, midi);
        }
        switchOn(MorphFX::ParameterId::GestureRecord, "55", "Record Gesture", 0.0f);

        // Replay over a train of impulses. The capture ended at B, so a few silent blocks let
        // the pair land back on A before the train starts. The same replay runs on the
        // instance that captured and on a new one that reads the saved state, because that
        // second run is what a project does when it reopens.
        const auto replay = [&](juce::AudioPluginInstance& target, float& quiet, float& loud) {
            const auto setPosition = [&target](float value) {
                setGlobalParameter(target, "9", "Morph Position",
                                   MorphFX::ParameterId::MorphPosition, value);
            };
            const auto setPlay = [&target](float value) {
                setGlobalParameter(target, "56", "Play Gesture",
                                   MorphFX::ParameterId::GesturePlay, value);
            };

            setPosition(0.0f);
            juce::AudioBuffer<float> settle(2, kBlockFrames);
            for (int block = 0; block < 4; ++block)
            {
                settle.clear();
                juce::MidiBuffer midi;
                target.processBlock(settle, midi);
            }

            juce::AudioBuffer<float> audio(2, static_cast<int>(1.4 * 48000.0));
            audio.clear();
            constexpr int kImpulseGap = 2400; // 50 ms at 48 kHz
            for (int frame = 0; frame < audio.getNumSamples(); frame += kImpulseGap)
            {
                addImpulse(audio, frame);
            }
            setPlay(1.0f);
            processAll(target, audio);
            setPlay(0.0f);

            // The amplitude of one impulse's echo: the loudest sample in the window its 40 ms
            // repeat falls in, which is the level the pair's trim gives it at that moment.
            const auto echoPeak = [&audio](int impulseFrame) {
                float peak = 0.0f;
                const int first = impulseFrame + static_cast<int>(0.02 * 48000.0);
                const int last = impulseFrame + static_cast<int>(0.08 * 48000.0);
                for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                {
                    for (int frame = first; frame < last && frame < audio.getNumSamples();
                         ++frame)
                    {
                        peak = juce::jmax(peak, std::abs(audio.getSample(channel, frame)));
                    }
                }
                return peak;
            };
            quiet = echoPeak(0);
            loud = echoPeak(static_cast<int>(1.2 * 48000.0));
            const float threshold = quiet + (loud - quiet) * 0.5f;
            double change = -1.0;
            for (int frame = 0; frame < audio.getNumSamples(); frame += kImpulseGap)
            {
                if (echoPeak(frame) >= threshold)
                {
                    change = static_cast<double>(frame) / 48000.0;
                    break;
                }
            }
            return change;
        };

        float quiet = 0.0f;
        float loud = 0.0f;
        const double changeSeconds = replay(*plugin, quiet, loud);
        // The trims are 24 dB apart, so twice the level is a clear rise after the pair's own
        // blending; the timing is what the fact pins, and it must be the capture's own half.
        const bool liveGesture = loud > quiet * 2.0f && changeSeconds > 0.38 &&
                                 changeSeconds < 0.63;
        std::printf("gesture: echo peak %.4f at A, %.4f at B, level rose at %.2f s%s\n",
                    static_cast<double>(quiet), static_cast<double>(loud), changeSeconds,
                    liveGesture ? "" : " MISMATCH");

        // The project carries the gesture (4.4): the state this instance saves, read by a new
        // one, replays the same sweep at the same point. The save and the load are the
        // wrapper's own calls, so a buffer the state does not carry fails here.
        juce::MemoryBlock savedState;
        plugin->getStateInformation(savedState);
        juce::String reopenedError;
        std::unique_ptr<juce::AudioPluginInstance> reopened =
            instantiate(formats, bundle, reopenedError);
        float savedQuiet = 0.0f;
        float savedLoud = 0.0f;
        double savedChangeSeconds = -1.0;
        if (reopened != nullptr)
        {
            MorphFXChecks::enableMainBuses(*reopened);
            reopened->prepareToPlay(kSampleRate, kBlockSize);
            reopened->setStateInformation(savedState.getData(),
                                          static_cast<int>(savedState.getSize()));
            savedChangeSeconds = replay(*reopened, savedQuiet, savedLoud);
        }
        else
        {
            std::printf("gesture saved: an instance failed to load: %s\n",
                        reopenedError.toRawUTF8());
        }
        const bool savedGestureWorks = savedLoud > savedQuiet * 2.0f &&
                                       savedChangeSeconds > 0.38 &&
                                       savedChangeSeconds < 0.63;
        std::printf("gesture saved: echo peak %.4f at A, %.4f at B, level rose at %.2f s%s\n",
                    static_cast<double>(savedQuiet), static_cast<double>(savedLoud),
                    savedChangeSeconds, savedGestureWorks ? "" : " MISMATCH");
        gestureWorks = liveGesture && savedGestureWorks;
    }

    // The MIDI learn map (4.1) through the host: the wrapper advertises a MIDI input, and the
    // state a host saves keeps the map. A windowless check has no editor to right-press, so it
    // writes the map the way a project carries one: it decodes the plugin's own document out of
    // the wrapper's base64 element, adds one CC, gives it back, and reads it again. The CC's
    // effect is pinned in ProgramCheck, through the same processBlock() call a host drives.
    {
        juce::String learnError;
        if (std::unique_ptr<juce::AudioPluginInstance> learned =
                instantiate(formats, bundle, learnError))
        {
            MorphFXChecks::enableMainBuses(*learned);
            learned->prepareToPlay(kSampleRate, kBlockSize);
            const juce::String aDelay =
                PluginProcessor::programParameterId(MorphFX::ParameterId::DelayTimeAMs, 'a');

            // The plugin's own document, out of the wrapper's `IComponent` element.
            const auto componentDocument = [](juce::XmlElement& hostXml) {
                juce::MemoryBlock inner;
                if (auto* const component = hostXml.getChildByName("IComponent"))
                {
                    if (inner.fromBase64Encoding(component->getAllSubText()))
                    {
                        return juce::AudioProcessor::getXmlFromBinary(
                            inner.getData(), static_cast<int>(inner.getSize()));
                    }
                }
                return std::unique_ptr<juce::XmlElement>();
            };

            bool wroteMap = false;
            bool mapKept = false;
            juce::MemoryBlock hostState;
            learned->getStateInformation(hostState);
            if (auto hostXml = juce::AudioProcessor::getXmlFromBinary(
                    hostState.getData(), static_cast<int>(hostState.getSize())))
            {
                if (auto innerXml = componentDocument(*hostXml))
                {
                    auto* const learnedElement = innerXml->createNewChildElement("MIDILEARN");
                    learnedElement->setAttribute("version", 1);
                    auto* const entry = learnedElement->createNewChildElement("CC");
                    entry->setAttribute("cc", 21);
                    entry->setAttribute("parameter", aDelay);

                    juce::MemoryBlock encodedInner;
                    juce::AudioProcessor::copyXmlToBinary(*innerXml, encodedInner);
                    auto* const component = hostXml->getChildByName("IComponent");
                    component->deleteAllChildElements();
                    component->addTextElement(encodedInner.toBase64Encoding());

                    juce::MemoryBlock encodedHost;
                    juce::AudioProcessor::copyXmlToBinary(*hostXml, encodedHost);
                    learned->setStateInformation(encodedHost.getData(),
                                                 static_cast<int>(encodedHost.getSize()));
                    wroteMap = true;

                    juce::MemoryBlock back;
                    learned->getStateInformation(back);
                    if (auto readBack = juce::AudioProcessor::getXmlFromBinary(
                            back.getData(), static_cast<int>(back.getSize())))
                    {
                        if (auto kept = componentDocument(*readBack))
                        {
                            mapKept = kept->getChildByName("MIDILEARN") != nullptr;
                        }
                    }
                }
            }

            learned->releaseResources();
            midiLearnWorks = wroteMap && mapKept && learned->acceptsMidi();
            std::printf("midi: map=%d kept=%d accepts=%d\n", wroteMap ? 1 : 0, mapKept ? 1 : 0,
                        learned->acceptsMidi() ? 1 : 0);
        }
    }

    // 8b's own claim, through the plugin a host loads: a repeat lands an octave up at +12, on
    // the end the morph is on. The ends take different delays - A 250 ms and B 700 ms - so a
    // repeat lands at 300 or at 750, and a check that set both ends alike could not say which
    // end it read. This block first ran on the shared instance, which still played the program
    // the checks before it had loaded: that program's mix and set decided what came back, not
    // this block's writes. It now loads its own instance and reads the position back.
    bool loopPitchOctave = false;
    if (std::unique_ptr<juce::AudioPluginInstance> shifted =
            instantiate(formats, bundle, error))
    {
        MorphFXChecks::enableMainBuses(*shifted);
        shifted->prepareToPlay(kSampleRate, kBlockSize);
        setSideParameter(*shifted, 'a', MorphFX::ParameterId::DelayTimeAMs, 250.0f);
        setSideParameter(*shifted, 'b', MorphFX::ParameterId::DelayTimeAMs, 700.0f);
        for (const char side : {'a', 'b'})
        {
            setSideParameter(*shifted, side, MorphFX::ParameterId::FeedbackA, 0.6f);
            setSideParameter(*shifted, side, MorphFX::ParameterId::FeedbackB, 0.0f);
            setSideParameter(*shifted, side, MorphFX::ParameterId::CrossFeedback, 0.0f);
            setSideParameter(*shifted, side, MorphFX::ParameterId::Mix, 1.0f);
            setSideParameter(*shifted, side, MorphFX::ParameterId::LoopPitch, 12.0f);
        }
        // The morph goes to A, and the block reads the position back: a write that landed
        // nowhere is the fault this block found, and a check that assumed it had landed would
        // not see it again.
        setGlobalParameter(*shifted, "9", "Morph Position",
                           MorphFX::ParameterId::MorphPosition, 0.0f);
        auto* const position = findParameter(*shifted, "9", "Morph Position");
        const float positionNow = position != nullptr ? position->getValue() : -1.0f;

        // A 500 Hz burst at 100 ms, then silence: A's first repeat lands at 400 ms and B's at
        // 850 ms, and the two windows below are those repeats' first 25 ms.
        const int leadIn = static_cast<int>(kSampleRate * 0.1);
        const int frames = static_cast<int>(kSampleRate * 1.5);
        juce::AudioBuffer<float> stream(2, frames);
        stream.clear();
        const int burst = static_cast<int>(kSampleRate * 0.02);
        for (int frame = 0; frame < burst; ++frame)
        {
            const double phase =
                2.0 * juce::MathConstants<double>::pi * 500.0 * frame / kSampleRate;
            const float value = 0.3f * static_cast<float>(std::sin(phase));
            stream.setSample(0, leadIn + frame, value);
            stream.setSample(1, leadIn + frame, value);
        }
        processAll(*shifted, stream);

        const auto powerAt = [&](double hz, double atMs) {
            const int first = leadIn + static_cast<int>(kSampleRate * atMs);
            const int last = first + static_cast<int>(kSampleRate * 0.025);
            const double coeff =
                2.0 * std::cos(2.0 * juce::MathConstants<double>::pi * hz / kSampleRate);
            double s1 = 0.0;
            double s2 = 0.0;
            for (int i = first; i < last; ++i)
            {
                const double s0 = stream.getSample(0, i) + coeff * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            return s1 * s1 + s2 * s2 - coeff * s1 * s2;
        };
        const double high = powerAt(1000.0, 0.30);
        const double low = powerAt(500.0, 0.30);
        const double other = powerAt(1000.0, 0.75);
        loopPitchOctave = std::abs(positionNow) < 1.0e-4f && high > 4.0 * low &&
                          high > 10.0 * other && high > 1.0e-6;
        std::printf("loop pitch: A's repeat 1 kHz %.4f at 0.5 kHz %.4f, B's %.4f, position "
                    "%.2f%s\n",
                    high, low, other, static_cast<double>(positionNow),
                    loopPitchOctave ? "" : " MISMATCH");
        shifted->releaseResources();
    }
    else
    {
        std::printf("loop pitch: the second instance did not load\n");
    }

    // MIDI sync, slice M1: a host that sends no playhead leaves the tempo to the player, so a
    // MIDI clock is the tempo. A quarter-note echo is a quarter of a quarter note, so 120 bpm
    // makes it 125 ms and 240 bpm 62.5. A second of silence keeps what the last clock left.
    //
    // The clock goes to the processor itself, not through the VST3 instance: the wrapper turns
    // MIDI into VST3 events, and VST3 has no event for a system real-time message, so a clock
    // sent to the hosted plugin never arrives. The reader is the processor's, which is what
    // this block measures.
    bool midiClockTempo = false;
    bool midiClockJitter = false;
    bool midiClockTransport = false;
    {
        PluginProcessor clocked;
        MorphFXChecks::enableMainBuses(clocked);
        clocked.prepareToPlay(kSampleRate, kBlockSize);
        // M3: Host ignores the clock's tempo, so the clock check selects Clock.
        setGlobalParameter(clocked, "62", "Tempo Source", MorphFX::ParameterId::TempoSource,
                           1.0f);
        setSideParameter(clocked, 'a', MorphFX::ParameterId::TapDivision, 3.0f);
        pumpMessages();
        const double startMs = echoTimeA(clocked);
        sendClock(clocked, 120.0, 2.0);
        pumpMessages();
        const double at120 = echoTimeA(clocked);

        // Jitter (M1 rule 3): gaps alternate 6 frames either side of 1000. Each gap alone is
        // 0.6% off 120 bpm, but the 24-interval mean stays within 0.03%, so the 0.5% gate
        // keeps the echoes still: no clock message may rewrite them.
        constexpr int kJitterClocks = 25;
        const double gateBandMs = 125.0 * 0.005;
        int jitterMoves = 0;
        double jitterMinMs = 1.0e9;
        double jitterMaxMs = 0.0;
        auto* const delayAParameter = findParameter(
            clocked,
            PluginProcessor::programParameterId(MorphFX::ParameterId::DelayTimeAMs, 'a'),
            juce::String("A: ") +
                PluginProcessor::parameterName(MorphFX::ParameterId::DelayTimeAMs));
        if (delayAParameter != nullptr)
        {
            float lastValue = delayAParameter->getValue();
            juce::AudioBuffer<float> jitterBuffer(2, kBlockSize);
            int nextClock = 0;
            int sent = 0;
            for (int offset = 0; sent < kJitterClocks; offset += kBlockSize)
            {
                jitterBuffer.clear();
                juce::MidiBuffer jitterMidi;
                bool hasClock = false;
                while (nextClock < offset + kBlockSize && sent < kJitterClocks)
                {
                    jitterMidi.addEvent(juce::MidiMessage::midiClock(),
                                        nextClock - offset);
                    hasClock = true;
                    ++sent;
                    nextClock += (sent % 2 == 1) ? 1000 + 6 : 1000 - 6;
                }
                juce::AudioBuffer<float> block(jitterBuffer.getArrayOfWritePointers(), 2, 0,
                                               kBlockSize);
                clocked.processBlock(block, jitterMidi);
                if (hasClock)
                {
                    pumpMessages();
                    const float value = delayAParameter->getValue();
                    if (std::abs(value - lastValue) > 1.0e-7f)
                    {
                        ++jitterMoves;
                        lastValue = value;
                    }
                    const double ms =
                        std::atof(delayAParameter->getCurrentValueAsText().toRawUTF8());
                    jitterMinMs = std::min(jitterMinMs, ms);
                    jitterMaxMs = std::max(jitterMaxMs, ms);
                }
            }
        }
        midiClockJitter = jitterMoves == 0 && jitterMinMs >= 125.0 - gateBandMs &&
                          jitterMaxMs <= 125.0 + gateBandMs;
        std::printf("midi clock jitter: %d clocks, %d echo moves, %.1f..%.1f ms%s\n",
                    kJitterClocks, jitterMoves, jitterMinMs, jitterMaxMs,
                    midiClockJitter ? "" : " MISMATCH");
        sendClock(clocked, 240.0, 2.0);
        pumpMessages();
        const double at240 = echoTimeA(clocked);
        juce::AudioBuffer<float> quiet(2, static_cast<int>(kSampleRate));
        quiet.clear();
        processAll(clocked, quiet);
        pumpMessages();
        const double afterSilence = echoTimeA(clocked);

        midiClockTempo = std::abs(at120 - 125.0) < 2.0 && std::abs(at240 - 62.5) < 2.0 &&
                         std::abs(afterSilence - 62.5) < 2.0;
        std::printf("midi clock: start %.1f ms, 120 bpm %.1f ms, 240 bpm %.1f ms, after "
                    "silence %.1f ms%s\n",
                    startMs, at120, at240, afterSilence,
                    midiClockTempo ? "" : " MISMATCH");
        clocked.releaseResources();
    }

    // MIDI sync, slice M2: start, continue and stop give the plugin its own ppq. The sequencer
    // steps once per beat: start plus 12 clocks keeps Step 1, and a silent half second leaves
    // it there because only clocks move the ppq. 12 more clocks make Step 2, a second start
    // resets to Step 1, and 48 clocks reach Step 3; stop freezes while clocks keep arriving,
    // continue resumes, and a host playhead with a ppq takes over until it is gone.
    {
        PluginProcessor clockedTransport;
        MorphFXChecks::enableMainBuses(clockedTransport);
        clockedTransport.prepareToPlay(kSampleRate, kBlockSize);
        constexpr float kPattern[MorphFX::kSequencerStepCount] = {
            0.0f, 0.125f, 0.25f, 0.375f, 0.5f, 0.625f, 0.75f, 0.875f};
        for (std::size_t i = 0; i < MorphFX::kSequencerStepCount; ++i)
        {
            const auto id = static_cast<MorphFX::ParameterId>(
                static_cast<std::uint32_t>(MorphFX::ParameterId::SequencerStep1) +
                static_cast<std::uint32_t>(i));
            setGlobalParameter(clockedTransport, juce::String(static_cast<int>(id)),
                               "Step " + juce::String(static_cast<int>(i) + 1), id,
                               kPattern[i]);
        }
        setGlobalParameter(clockedTransport, "38", "Step Division",
                           MorphFX::ParameterId::SequencerLengthBeats, 1.0f);
        setGlobalParameter(clockedTransport, "37", "Sequencer On",
                           MorphFX::ParameterId::SequencerOn, 1.0f);

        auto* const morphPosition = findParameter(clockedTransport, "9", "Morph Position");
        if (morphPosition != nullptr)
        {
            juce::AudioBuffer<float> block(2, kBlockSize);
            const auto positionNow = [morphPosition]() {
                return MorphFX::denormaliseParameter(MorphFX::ParameterId::MorphPosition,
                                                     morphPosition->getValue());
            };
            const auto renderOnce = [&]() {
                block.clear();
                processAll(clockedTransport, block);
                pumpMessages();
            };
            const auto sendRealtime = [&](const juce::MidiMessage& message) {
                block.clear();
                juce::MidiBuffer midi;
                midi.addEvent(message, 0);
                clockedTransport.processBlock(block, midi);
                pumpMessages();
            };
            const auto sendClockSpan = [&](double seconds) {
                sendClock(clockedTransport, 120.0, seconds);
                pumpMessages();
            };
            const auto isStep = [&](float value, std::size_t step) {
                return std::abs(value - kPattern[step]) < 0.01f;
            };

            renderOnce();
            sendRealtime(juce::MidiMessage::midiStart());
            sendClockSpan(0.25);
            juce::AudioBuffer<float> silence(2, static_cast<int>(kSampleRate * 0.5));
            silence.clear();
            processAll(clockedTransport, silence);
            pumpMessages();
            const float halfBeat = positionNow();
            sendClockSpan(0.25);
            const float oneBeat = positionNow();
            sendRealtime(juce::MidiMessage::midiStart());
            const float restarted = positionNow();
            sendClockSpan(1.0);
            sendRealtime(juce::MidiMessage::midiStop());
            sendClockSpan(0.5);
            const float stoppedWithClocks = positionNow();
            sendRealtime(juce::MidiMessage::midiContinue());
            sendClockSpan(0.5);
            const float continued = positionNow();

            TempoPlayHead hostHead;
            hostHead.bpm = 120.0;
            hostHead.ppq = 5.0;
            clockedTransport.setPlayHead(&hostHead);
            renderOnce();
            const float hostPosition = positionNow();
            clockedTransport.setPlayHead(nullptr);
            renderOnce();
            const float clockAgain = positionNow();

            midiClockTransport = isStep(halfBeat, 0) && isStep(oneBeat, 1) &&
                                 isStep(restarted, 0) &&
                                 isStep(stoppedWithClocks, 2) &&
                                 isStep(continued, 3) && isStep(hostPosition, 5) &&
                                 isStep(clockAgain, 3);
            std::printf("midi transport: half %.3f, 1 beat %.3f, restart %.3f, "
                        "stopped+clocks %.3f, continue %.3f, host %.3f, clock again "
                        "%.3f%s\n",
                        halfBeat, oneBeat, restarted, stoppedWithClocks, continued,
                        hostPosition, clockAgain, midiClockTransport ? "" : " MISMATCH");
        }
        else
        {
            std::printf("midi transport: Morph Position not found\n");
        }
        clockedTransport.releaseResources();
    }

    // MIDI sync, slice M3: the tempo source picks the host, the clock or the tap. Host ignores
    // the clock's tempo; Clock ignores the host's tempo; Tap ignores both. A tap write still
    // overrides Host or Clock until the next update, and switching back to Host restores the
    // host's tempo. The clock's transport stays rule 5's and does not depend on this switch.
    bool midiSourceSwitch = false;
    {
        PluginProcessor switched;
        MorphFXChecks::enableMainBuses(switched);
        switched.prepareToPlay(kSampleRate, kBlockSize);
        setSideParameter(switched, 'a', MorphFX::ParameterId::TapDivision, 3.0f);
        TempoPlayHead hostHead;
        hostHead.bpm = 120.0;
        switched.setPlayHead(&hostHead);
        const auto renderBlock = [&]() {
            juce::AudioBuffer<float> block(2, kBlockSize);
            block.clear();
            processAll(switched, block);
            pumpMessages();
        };
        const auto setSource = [&switched](float source) {
            setGlobalParameter(switched, "62", "Tempo Source",
                               MorphFX::ParameterId::TempoSource, source);
        };

        renderBlock();
        const double hostMs = echoTimeA(switched);
        sendClock(switched, 240.0, 2.0);
        pumpMessages();
        const double hostWithClockMs = echoTimeA(switched);

        setSource(1.0f);
        sendClock(switched, 90.0, 2.0);
        pumpMessages();
        const double clockMs = echoTimeA(switched);
        hostHead.bpm = 150.0;
        renderBlock();
        const double clockWithHostMoveMs = echoTimeA(switched);
        sendClock(switched, 180.0, 2.0);
        pumpMessages();
        const double clockMovedMs = echoTimeA(switched);

        setSource(2.0f);
        setGlobalParameter(switched, "35", "Tap Tempo", MorphFX::ParameterId::TapTempoBpm,
                           120.0f);
        renderBlock();
        const double tapMs = echoTimeA(switched);
        hostHead.bpm = 60.0;
        sendClock(switched, 240.0, 2.0);
        pumpMessages();
        renderBlock();
        const double tapHeldMs = echoTimeA(switched);

        setSource(0.0f);
        renderBlock();
        const double hostAgainMs = echoTimeA(switched);

        midiSourceSwitch =
            std::abs(hostMs - 125.0) < 2.0 && std::abs(hostWithClockMs - 125.0) < 2.0 &&
            std::abs(clockMs - 166.67) < 2.0 &&
            std::abs(clockWithHostMoveMs - 166.67) < 2.0 &&
            std::abs(clockMovedMs - 83.33) < 2.0 && std::abs(tapMs - 125.0) < 2.0 &&
            std::abs(tapHeldMs - 125.0) < 2.0 && std::abs(hostAgainMs - 250.0) < 2.0;
        std::printf("midi source: host %.1f ms, host with clock %.1f ms, clock with host "
                    "%.1f ms, clock after host move %.1f ms, clock move %.1f ms, tap %.1f "
                    "ms, tap held %.1f ms, host again %.1f ms%s\n",
                    hostMs, hostWithClockMs, clockMs, clockWithHostMoveMs, clockMovedMs, tapMs,
                    tapHeldMs, hostAgainMs, midiSourceSwitch ? "" : " MISMATCH");
        switched.setPlayHead(nullptr);
        switched.releaseResources();
    }

    // 11b: the loop colour stage through the hosted VST3. A clean end repeats as it did; an
    // Old end raises its third harmonic and drifts its repeat arrival slowly while the dry
    // input stays unchanged. A morph at Position 0.5 sits between the two readings and moves
    // with Position, the other path's window stays silent when not selected, and the full
    // stage at maximum feedback stays finite below the output ceiling.
    bool loopColourStage = false;
    {
        const auto configureColourPatch = [&](juce::AudioProcessor& host, float delayA,
                                              float delayB, float feedback, float cross,
                                              float mix, float colourA, float colourB) {
            MorphFXChecks::enableMainBuses(host);
            host.prepareToPlay(kSampleRate, kBlockSize);
            for (const char side : {'a', 'b'})
            {
                setSideParameter(host, side, MorphFX::ParameterId::DelayTimeAMs, delayA);
                setSideParameter(host, side, MorphFX::ParameterId::DelayTimeBMs, delayB);
                setSideParameter(host, side, MorphFX::ParameterId::FeedbackA, feedback);
                setSideParameter(host, side, MorphFX::ParameterId::FeedbackB, feedback);
                setSideParameter(host, side, MorphFX::ParameterId::CrossFeedback, cross);
                setSideParameter(host, side, MorphFX::ParameterId::Mix, mix);
                setSideParameter(host, side, MorphFX::ParameterId::ModFxLevel, 1.0f);
                setSideParameter(host, side, MorphFX::ParameterId::EchoFxLevel, 1.0f);
                setSideParameter(host, side, MorphFX::ParameterId::LfoDepthMs, 0.0f);
                setSideParameter(host, side, MorphFX::ParameterId::Lfo2DepthMs, 0.0f);
                setSideParameter(host, side, MorphFX::ParameterId::FilterCutoffHz, 20000.0f);
                setSideParameter(host, side, MorphFX::ParameterId::Diffusion, 0.0f);
                setSideParameter(host, side, MorphFX::ParameterId::LoopPitch, 0.0f);
                setSideParameter(host, side, MorphFX::ParameterId::TapLevel, 0.0f);
                setSideParameter(host, side, MorphFX::ParameterId::ReverbLevel, 0.0f);
                setSideParameter(host, side, MorphFX::ParameterId::PitchLevel, 0.0f);
                setSideParameter(host, side, MorphFX::ParameterId::EndTrim, 0.0f);
            }
            setSideParameter(host, 'a', MorphFX::ParameterId::LoopColour, colourA);
            setSideParameter(host, 'b', MorphFX::ParameterId::LoopColour, colourB);
            setGlobalParameter(host, "9", "Morph Position",
                               MorphFX::ParameterId::MorphPosition, 0.0f);
            pumpMessages();
        };

        bool dryUnchanged = false;
        bool wobbleMoves = false;
        bool bWindowClean = false;
        bool aOldRaises = false;
        bool morphBetween = false;
        bool fullStageBounded = false;
        const int leadIn = static_cast<int>(kSampleRate * 0.1);
        const int delayFrames = static_cast<int>(kSampleRate * 0.25);
        const int halfWindow = static_cast<int>(kSampleRate * 0.01);
        const int timingFrames = static_cast<int>(kSampleRate * 8.0);
        juce::AudioBuffer<float> impulseInput(2, timingFrames);
        impulseInput.clear();
        impulseInput.setSample(0, leadIn, 0.05f);
        impulseInput.setSample(1, leadIn, 0.05f);

        juce::String colourError;
        if (std::unique_ptr<juce::AudioPluginInstance> timing =
                instantiate(formats, bundle, colourError))
        {
            configureColourPatch(*timing, 250.0f, 650.0f, 0.85f, 0.0f, 0.5f, 0.0f, 1.0f);
            timing->reset();
            juce::AudioBuffer<float> cleanOutput = impulseInput;
            processAll(*timing, cleanOutput);

            setSideParameter(*timing, 'a', MorphFX::ParameterId::LoopColour, 1.0f);
            pumpMessages();
            timing->reset();
            juce::AudioBuffer<float> oldOutput = impulseInput;
            processAll(*timing, oldOutput);

            // Dry unchanged: before the first repeat leaves the line the output is the dry
            // input scaled by Mix, and the two renders must be identical there.
            double dryDifference = 0.0;
            const int dryEnd = leadIn + static_cast<int>(kSampleRate * 0.24);
            for (int channel = 0; channel < 2; ++channel)
            {
                for (int frame = 0; frame < dryEnd; ++frame)
                {
                    dryDifference = std::max(
                        dryDifference,
                        std::abs(static_cast<double>(cleanOutput.getSample(channel, frame)) -
                                 oldOutput.getSample(channel, frame)));
                }
            }
            dryUnchanged = dryDifference <= 1.0e-7;

            const auto repeatOffsets = [&](const juce::AudioBuffer<float>& audio) {
                std::vector<double> offsets;
                for (int n = 1; n <= 30; ++n)
                {
                    const int expected = leadIn + n * delayFrames;
                    const int first = std::max(0, expected - halfWindow);
                    const int last = std::min(audio.getNumSamples(), expected + halfWindow);
                    double weight = 0.0;
                    double moment = 0.0;
                    for (int i = first; i < last; ++i)
                    {
                        const double energy = std::abs(audio.getSample(0, i));
                        weight += energy;
                        moment += energy * static_cast<double>(i);
                    }
                    if (weight > 1.0e-9)
                    {
                        offsets.push_back((moment / weight - expected) * 1000.0 / kSampleRate);
                    }
                }
                return offsets;
            };
            const std::vector<double> cleanOffsets = repeatOffsets(cleanOutput);
            const std::vector<double> oldOffsets = repeatOffsets(oldOutput);
            const auto bounds = std::minmax_element(oldOffsets.begin(), oldOffsets.end());
            const double cleanSpread = cleanOffsets.empty()
                                           ? 1.0e9
                                           : *std::minmax_element(cleanOffsets.begin(),
                                                                  cleanOffsets.end())
                                                     .second -
                                                 *std::minmax_element(cleanOffsets.begin(),
                                                                      cleanOffsets.end())
                                                     .first;
            const double oldSpread = (bounds.first != bounds.second)
                                         ? *bounds.second - *bounds.first
                                         : 0.0;
            const double oldMeanInterval =
                oldOffsets.size() > 1 ? (oldOffsets.back() - oldOffsets.front()) /
                                            static_cast<double>(oldOffsets.size() - 1)
                                      : 1.0e9;
            wobbleMoves = !cleanOffsets.empty() && !oldOffsets.empty() &&
                          cleanSpread < 0.05 && oldSpread > 1.0 &&
                          std::abs(oldMeanInterval) < 0.1 &&
                          std::abs(oldOffsets.front()) < 1.1;

            // The unselected B path's window carries no repeat: A's repeats land every 250 ms,
            // and the 650 ms window is clear of them.
            const int bCenter = leadIn + static_cast<int>(kSampleRate * 0.65);
            const double bEnergy = energyIn(oldOutput, bCenter - 480, 960);
            const double aEnergy = energyIn(oldOutput, leadIn + delayFrames - 480, 960);
            bWindowClean = bEnergy < 1.0e-8 && aEnergy > 1.0e-6;
            std::printf("loop colour timing: dry diff %.2e, clean spread %.4f ms, old spread "
                        "%.3f ms, mean interval shift %.4f ms, B window %.2e vs A %.2e%s\n",
                        dryDifference, cleanSpread, oldSpread, oldMeanInterval, bEnergy,
                        aEnergy, (dryUnchanged && wobbleMoves && bWindowClean) ? "" : " MISMATCH");
            timing->releaseResources();
        }
        else
        {
            std::printf("loop colour timing: instance failed: %s\n",
                        colourError.toRawUTF8());
        }

        if (std::unique_ptr<juce::AudioPluginInstance> harmonic =
                instantiate(formats, bundle, colourError))
        {
            // Both delay paths carry the same 250 ms delay and no feedback, so a move of
            // Position changes only the interpolated loop colour: the third harmonic has to
            // rise with Position, one driven pass of the tone per repeat.
            configureColourPatch(*harmonic, 250.0f, 250.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f);
            const int toneFrames = static_cast<int>(kSampleRate * 2.5);
            const int measureFirst = static_cast<int>(kSampleRate * 1.5);
            const auto thirdRatio = [&](float colourA, float position) {
                setSideParameter(*harmonic, 'a', MorphFX::ParameterId::LoopColour, colourA);
                setSideParameter(*harmonic, 'b', MorphFX::ParameterId::LoopColour, 1.0f);
                setGlobalParameter(*harmonic, "9", "Morph Position",
                                   MorphFX::ParameterId::MorphPosition, position);
                pumpMessages();
                harmonic->reset();
                juce::AudioBuffer<float> tone(2, toneFrames);
                tone.clear();
                for (int frame = 0; frame < toneFrames; ++frame)
                {
                    const double phase = 2.0 * juce::MathConstants<double>::pi * 500.0 *
                                         static_cast<double>(frame) / kSampleRate;
                    const float value = 0.3f * static_cast<float>(std::sin(phase));
                    tone.setSample(0, frame, value);
                    tone.setSample(1, frame, value);
                }
                processAll(*harmonic, tone);
                const auto powerAt = [&](double hz) {
                    const double coeff = 2.0 * std::cos(2.0 * juce::MathConstants<double>::pi * hz /
                                                        kSampleRate);
                    double s1 = 0.0;
                    double s2 = 0.0;
                    for (int i = measureFirst; i < toneFrames; ++i)
                    {
                        const double s0 = tone.getSample(0, i) + coeff * s1 - s2;
                        s2 = s1;
                        s1 = s0;
                    }
                    return s1 * s1 + s2 * s2 - coeff * s1 * s2;
                };
                const double fundamental = powerAt(500.0);
                return fundamental > 0.0 ? powerAt(1500.0) / fundamental : 0.0;
            };
            const double cleanThird = thirdRatio(0.0f, 0.0f);
            const double quarterThird = thirdRatio(0.0f, 0.25f);
            const double midThird = thirdRatio(0.0f, 0.5f);
            const double threeQuarterThird = thirdRatio(0.0f, 0.75f);
            const double oldByMorph = thirdRatio(0.0f, 1.0f);
            const double aOldThird = thirdRatio(1.0f, 0.0f);
            aOldRaises = aOldThird > 3.0 * cleanThird && aOldThird > 1.0e-3;
            morphBetween = cleanThird < quarterThird && quarterThird < midThird &&
                           midThird < threeQuarterThird && threeQuarterThird < oldByMorph &&
                           midThird > 1.4 * cleanThird && oldByMorph > 1.2 * midThird;
            std::printf("loop colour drive: third ratio clean %.6f, A Old %.6f, sweep "
                        "%.6f/%.6f/%.6f/%.6f/%.6f%s\n",
                        cleanThird, aOldThird, cleanThird, quarterThird, midThird,
                        threeQuarterThird, oldByMorph,
                        (aOldRaises && morphBetween) ? "" : " MISMATCH");
            harmonic->releaseResources();
        }
        else
        {
            std::printf("loop colour drive: instance failed: %s\n",
                        colourError.toRawUTF8());
        }

        if (std::unique_ptr<juce::AudioPluginInstance> full =
                instantiate(formats, bundle, colourError))
        {
            configureColourPatch(*full, 20.0f, 35.0f, 0.9f, 0.05f, 1.0f, 1.0f, 1.0f);
            setGlobalParameter(*full, "9", "Morph Position",
                               MorphFX::ParameterId::MorphPosition, 0.5f);
            pumpMessages();
            full->reset();
            const int frames = static_cast<int>(kSampleRate * 2.5);
            juce::AudioBuffer<float> noisy(2, frames);
            for (int frame = 0; frame < frames; ++frame)
            {
                const float value =
                    0.5f * static_cast<float>((frame * 37) % 101) / 101.0f - 0.25f;
                noisy.setSample(0, frame, value);
                noisy.setSample(1, frame, -value);
            }
            processAll(*full, noisy);
            bool finite = true;
            float peak = 0.0f;
            for (int channel = 0; channel < 2; ++channel)
            {
                for (int frame = 0; frame < frames; ++frame)
                {
                    const float value = noisy.getSample(channel, frame);
                    finite = finite && std::isfinite(value);
                    peak = std::max(peak, std::fabs(value));
                }
            }
            fullStageBounded = finite && peak <= 4.0f && peak > 1.0e-3f;
            std::printf("loop colour full stage: finite=%s peak=%.3f%s\n",
                        finite ? "yes" : "no", static_cast<double>(peak),
                        fullStageBounded ? "" : " MISMATCH");
            full->releaseResources();
        }
        else
        {
            std::printf("loop colour full stage: instance failed: %s\n",
                        colourError.toRawUTF8());
        }

        loopColourStage =
            dryUnchanged && wobbleMoves && bWindowClean && aOldRaises && morphBetween &&
            fullStageBounded;
    }

    // 12.2: the drift autopilot through the hosted VST3. Position sits at 0.5; depth 0.4
    // swings it 0.2 either side of the centre, and the first peak arrives a quarter cycle in at
    // the set speed (0.25 s at 1 Hz, 0.5 s at 0.5 Hz). Returning depth to 0 puts Position back
    // on the centre and holds it there.
    bool driftWorks = false;
    {
        juce::String driftError;
        std::unique_ptr<juce::AudioPluginInstance> drifting =
            instantiate(formats, bundle, driftError);
        if (drifting != nullptr)
        {
            MorphFXChecks::enableMainBuses(*drifting);
            drifting->prepareToPlay(kSampleRate, kBlockSize);
            auto* const position = findParameter(*drifting, "9", "Morph Position");
            auto* const driftDepth = findParameter(*drifting, "64", "Drift Depth");
            auto* const driftSpeed = findParameter(*drifting, "65", "Drift Speed");
            if (position != nullptr && driftDepth != nullptr && driftSpeed != nullptr)
            {
                juce::AudioBuffer<float> block(2, kBlockSize);
                int rendered = 0;
                const auto positionNow = [position]() {
                    return MorphFX::denormaliseParameter(MorphFX::ParameterId::MorphPosition,
                                                         position->getValue());
                };
                const auto renderRawBlocks = [&](int count) {
                    for (int i = 0; i < count; ++i)
                    {
                        block.clear();
                        processAll(*drifting, block);
                        rendered += kBlockSize;
                    }
                };
                const auto renderBlocks = [&](int count) {
                    for (int i = 0; i < count; ++i)
                    {
                        block.clear();
                        processAll(*drifting, block);
                        rendered += kBlockSize;
                        pumpMessages();
                    }
                };
                const auto setDepth = [&](float value) {
                    setGlobalParameter(*drifting, "64", "Drift Depth",
                                       MorphFX::ParameterId::DriftDepth, value);
                };
                const auto setSpeed = [&](float value) {
                    setGlobalParameter(*drifting, "65", "Drift Speed",
                                       MorphFX::ParameterId::DriftSpeed, value);
                };
                setGlobalParameter(*drifting, "9", "Morph Position",
                                   MorphFX::ParameterId::MorphPosition, 0.5f);
                setDepth(0.0f);
                setSpeed(1.0f);
                renderBlocks(8);
                const float centre = positionNow();

                setDepth(0.4f);
                float high = 0.0f;
                float low = 1.0f;
                double highTime = 0.0;
                double lowTime = 0.0;
                const int firstStart = rendered;
                for (int i = 0; i < 100; ++i)
                {
                    renderBlocks(1);
                    const float now = positionNow();
                    const double t =
                        static_cast<double>(rendered - firstStart) / kSampleRate;
                    if (now > high)
                    {
                        high = now;
                        highTime = t;
                    }
                    if (now < low)
                    {
                        low = now;
                        lowTime = t;
                    }
                }

                setDepth(0.0f);
                renderBlocks(2);
                bool stopped = true;
                for (int i = 0; i < 30; ++i)
                {
                    renderBlocks(1);
                    if (std::abs(positionNow() - centre) > 0.002f)
                    {
                        stopped = false;
                    }
                }
                const float stoppedAt = positionNow();

                setSpeed(0.5f);
                renderBlocks(2);
                setDepth(0.4f);
                float slowHigh = 0.0f;
                double slowHighTime = 0.0;
                const int slowStart = rendered;
                for (int i = 0; i < 60; ++i)
                {
                    renderBlocks(1);
                    const float now = positionNow();
                    if (now > slowHigh)
                    {
                        slowHigh = now;
                        slowHighTime =
                            static_cast<double>(rendered - slowStart) / kSampleRate;
                    }
                }

                // The sequencer owns Position while On: the running drift pauses, Position
                // holds Step 1 (default 0), and after the pattern stops the drift resumes
                // around a fresh centre written by the host.
                setGlobalParameter(*drifting, "37", "Sequencer On",
                                   MorphFX::ParameterId::SequencerOn, 1.0f);
                renderBlocks(2);
                bool sequencedHeld = true;
                for (int i = 0; i < 30; ++i)
                {
                    renderBlocks(1);
                    if (std::abs(positionNow()) > 0.002f)
                    {
                        sequencedHeld = false;
                    }
                }
                const float sequencedAt = positionNow();
                setGlobalParameter(*drifting, "37", "Sequencer On",
                                   MorphFX::ParameterId::SequencerOn, 0.0f);
                setGlobalParameter(*drifting, "9", "Morph Position",
                                   MorphFX::ParameterId::MorphPosition, 0.5f);
                renderBlocks(2);
                float resumedHigh = 0.0f;
                for (int i = 0; i < 50; ++i)
                {
                    renderBlocks(1);
                    resumedHigh = std::max(resumedHigh, positionNow());
                }
                const bool pauseResumes = sequencedHeld && resumedHigh > 0.65f;

                // A host or hand write of an old drifted value is a real write: from the
                // current value it does not repeat a write-back step, so it moves the centre.
                setSpeed(1.0f);
                setDepth(0.0f);
                setGlobalParameter(*drifting, "9", "Morph Position",
                                   MorphFX::ParameterId::MorphPosition, 0.5f);
                renderBlocks(2);
                setDepth(0.4f);
                renderBlocks(8);
                const float oldRaw = position->getValue();
                const float oldValue = positionNow();
                renderBlocks(6);
                position->setValueNotifyingHost(oldRaw);
                renderBlocks(6);
                setDepth(0.0f);
                renderBlocks(2);
                const float oldRest = positionNow();
                const bool oldWriteMoves = std::abs(oldRest - oldValue) < 0.002f;

                // A late write-back repeats the whole step the plugin wrote. Record the
                // first step (0.5 -> first drifted value), return Position to 0.5, then let
                // the drift run without pumping messages so the parameter stays at 0.5.
                // Writing the old drifted value now repeats that step: it must be ignored
                // and the rest must stay 0.5.
                setDepth(0.0f);
                setGlobalParameter(*drifting, "9", "Morph Position",
                                   MorphFX::ParameterId::MorphPosition, 0.5f);
                renderBlocks(2);
                setDepth(0.4f);
                renderBlocks(1);
                const float echoRaw = position->getValue();
                const float echoValue = positionNow();
                setDepth(0.0f);
                renderBlocks(2);
                setDepth(0.4f);
                renderRawBlocks(6);
                position->setValueNotifyingHost(echoRaw);
                renderBlocks(6);
                setDepth(0.0f);
                renderBlocks(2);
                const float lateRest = positionNow();
                const bool lateWriteIgnored = std::abs(lateRest - 0.5f) < 0.002f;
                std::printf("drift echo: late %.3f rest %.3f, old %.3f rest %.3f%s\n",
                            echoValue, lateRest, oldValue, oldRest,
                            (lateWriteIgnored && oldWriteMoves) ? "" : " MISMATCH");

                // Once Depth is back at 0 the drift has stopped, so a host write of an old
                // drifted value must still move Position to that value and leave it there.
                setSpeed(1.0f);
                setDepth(0.0f);
                setGlobalParameter(*drifting, "9", "Morph Position",
                                   MorphFX::ParameterId::MorphPosition, 0.5f);
                renderBlocks(2);
                setDepth(0.4f);
                renderBlocks(8);
                const float depthZeroOldRaw = position->getValue();
                const float depthZeroOldValue = positionNow();
                renderBlocks(6);
                setDepth(0.0f);
                renderBlocks(2);
                const float depthZeroBefore = positionNow();
                position->setValueNotifyingHost(depthZeroOldRaw);
                renderBlocks(2);
                const float depthZeroRest = positionNow();
                const bool depthZeroOldWrite =
                    std::abs(depthZeroBefore - 0.5f) < 0.002f &&
                    std::abs(depthZeroRest - depthZeroOldValue) < 0.002f;
                std::printf("drift depth0: old %.3f, before %.3f, rest %.3f%s\n",
                            depthZeroOldValue, depthZeroBefore, depthZeroRest,
                            depthZeroOldWrite ? "" : " MISMATCH");

                // The echo steps are forgotten after 16384 frames. Record the first step
                // (0.5 -> first drifted value), return Position to 0.5, then render 33
                // blocks without pumping messages so the parameter stays at 0.5. That is
                // 16896 frames, past the window. Repeating the old step must now move
                // Position to the old drifted value.
                setSpeed(1.0f);
                setDepth(0.0f);
                setGlobalParameter(*drifting, "9", "Morph Position",
                                   MorphFX::ParameterId::MorphPosition, 0.5f);
                renderBlocks(2);
                setDepth(0.4f);
                renderBlocks(1);
                const float expireRaw = position->getValue();
                const float expireValue = positionNow();
                setDepth(0.0f);
                renderBlocks(2);
                renderRawBlocks(33);
                position->setValueNotifyingHost(expireRaw);
                renderBlocks(2);
                const float expireRest = positionNow();
                const bool expireAccepted = std::abs(expireRest - expireValue) < 0.002f;
                std::printf("drift expire: old %.3f, rest %.3f%s\n", expireValue, expireRest,
                            expireAccepted ? "" : " MISMATCH");

                // The ring holds 16 steps. Record the first step (0.5 -> first drifted
                // value), then write 16 more stepped echoes so the first slot is reused.
                // Still within the frame window, repeating the first step must move
                // Position because that slot no longer holds it.
                setDepth(0.0f);
                setGlobalParameter(*drifting, "9", "Morph Position",
                                   MorphFX::ParameterId::MorphPosition, 0.5f);
                renderBlocks(2);
                setDepth(0.4f);
                renderBlocks(1);
                const float wrapRaw = position->getValue();
                const float wrapValue = positionNow();
                renderBlocks(16);
                setDepth(0.0f);
                renderBlocks(2);
                position->setValueNotifyingHost(wrapRaw);
                renderBlocks(2);
                const float wrapRest = positionNow();
                const bool wrapAccepted = std::abs(wrapRest - wrapValue) < 0.002f;
                std::printf("drift wrap: old %.3f, rest %.3f%s\n", wrapValue, wrapRest,
                            wrapAccepted ? "" : " MISMATCH");

                // A host write after the audio block queues a settled Position but before
                // message pumping must stay. The pending step (0.5 -> 0.513) then fails its
                // compare against 0.7, so no stale writeback overwrites the host value.
                setSpeed(1.0f);
                setDepth(0.0f);
                setGlobalParameter(*drifting, "9", "Morph Position",
                                   MorphFX::ParameterId::MorphPosition, 0.5f);
                renderBlocks(2);
                setDepth(0.4f);
                renderRawBlocks(1);
                setDepth(0.0f);
                setGlobalParameter(*drifting, "9", "Morph Position",
                                   MorphFX::ParameterId::MorphPosition, 0.7f);
                pumpMessages();
                const float queuedHostAfterPump = positionNow();
                renderBlocks(2);
                const float queuedHostRest = positionNow();
                const bool queuedHostKept =
                    std::abs(queuedHostAfterPump - 0.7f) < 0.002f &&
                    std::abs(queuedHostRest - 0.7f) < 0.002f;
                std::printf("drift queued host: after pump %.3f, rest %.3f%s\n",
                            queuedHostAfterPump, queuedHostRest,
                            queuedHostKept ? "" : " MISMATCH");

                const bool centred = std::abs(centre - 0.5f) < 0.001f &&
                                     std::abs(high + low - 1.0f) < 0.02f;
                const bool amplitude = std::abs(high - 0.7f) < 0.02f &&
                                       std::abs(low - 0.3f) < 0.02f &&
                                       std::abs(slowHigh - 0.7f) < 0.02f;
                const bool speedFast = std::abs(highTime - 0.25) < 0.06 &&
                                       std::abs(lowTime - 0.75) < 0.06;
                const bool speedSlow = std::abs(slowHighTime - 0.5) < 0.08;
                const bool zeroStops = stopped && std::abs(stoppedAt - centre) < 0.001f;
                driftWorks = centred && amplitude && speedFast && speedSlow && zeroStops &&
                             pauseResumes && lateWriteIgnored && oldWriteMoves &&
                             depthZeroOldWrite && expireAccepted && wrapAccepted &&
                             queuedHostKept;
                std::printf("drift: centre %.3f, depth high %.3f at %.2f s, low %.3f at %.2f "
                            "s, zero %.3f, 0.5 Hz peak %.3f at %.2f s, sequencer %.3f, "
                            "resumed %.3f%s\n",
                            centre, high, highTime, low, lowTime, stoppedAt, slowHigh,
                            slowHighTime, sequencedAt, resumedHigh,
                            driftWorks ? "" : " MISMATCH");
            }
            else
            {
                std::printf("drift: Drift Depth or Drift Speed not found\n");
            }
            drifting->releaseResources();
        }
        else
        {
            std::printf("drift: an instance failed to load: %s\n", driftError.toRawUTF8());
        }
    }

    // A late Position echo during gesture playback: playback writes Position each block,
    // recording write-back steps. Once playback ends, repeating a step (0.5 -> 0.8) from
    // the parameter's old value must be ignored and leave the final playback Position at 0.5.
    {
        bool gestureEchoIgnored = false;
        float gesturePlaybackHigh = 0.0f;
        float gestureEchoRest = -1.0f;
        juce::String gestureEchoError;
        std::unique_ptr<juce::AudioPluginInstance> echoGesture =
            instantiate(formats, bundle, gestureEchoError);
        if (echoGesture != nullptr)
        {
            MorphFXChecks::enableMainBuses(*echoGesture);
            echoGesture->prepareToPlay(kSampleRate, kBlockSize);
            auto* const position = findParameter(*echoGesture, "9", "Morph Position");
            if (position != nullptr)
            {
                juce::AudioBuffer<float> block(2, kBlockSize);
                const auto positionNow = [position]() {
                    return MorphFX::denormaliseParameter(MorphFX::ParameterId::MorphPosition,
                                                         position->getValue());
                };
                const auto setPosition = [&echoGesture](float value) {
                    setGlobalParameter(*echoGesture, "9", "Morph Position",
                                       MorphFX::ParameterId::MorphPosition, value);
                };
                const auto renderGesture = [&](int count) {
                    for (int i = 0; i < count; ++i)
                    {
                        block.clear();
                        processAll(*echoGesture, block);
                        pumpMessages();
                    }
                };
                const auto playGestureBlock = [&](bool pump) {
                    block.clear();
                    processAll(*echoGesture, block);
                    if (pump)
                    {
                        pumpMessages();
                    }
                };

                // Capture: one block at 0.5, three at 0.8, three at 0.5, so playback has
                // seven blocks: 0.5, 0.5, 0.8, 0.8, 0.8, 0.5, 0.5.
                setPosition(0.5f);
                setGlobalParameter(*echoGesture, "55", "Record Gesture",
                                   MorphFX::ParameterId::GestureRecord, 1.0f);
                renderGesture(1);
                setPosition(0.8f);
                renderGesture(3);
                setPosition(0.5f);
                renderGesture(3);
                setGlobalParameter(*echoGesture, "55", "Record Gesture",
                                   MorphFX::ParameterId::GestureRecord, 0.0f);
                setPosition(0.5f);
                renderGesture(2);
                setGlobalParameter(*echoGesture, "56", "Play Gesture",
                                   MorphFX::ParameterId::GesturePlay, 1.0f);
                // Hold message pumping after block 2 so the 0.5 -> 0.8 write-back
                // stays pending while the gesture plays. Pump it after block 6, when
                // the gesture is back at 0.5: the echo reaches the parameter before
                // block 7, while playback still owns Position. Block 7 repeats the
                // step 0.5 -> 0.8, so the echo filter must ignore it during playback.
                playGestureBlock(true);
                playGestureBlock(true);
                playGestureBlock(false);
                playGestureBlock(false);
                playGestureBlock(false);
                playGestureBlock(false);
                pumpMessages();
                gesturePlaybackHigh = std::max(gesturePlaybackHigh, positionNow());
                playGestureBlock(true);
                const float playbackEnd = positionNow();
                setGlobalParameter(*echoGesture, "56", "Play Gesture",
                                   MorphFX::ParameterId::GesturePlay, 0.0f);
                // Let the audio thread see the playback end value before the repeat.
                renderGesture(1);
                // Repeat the old write-back step 0.5 -> 0.8 from the playback end value.
                position->setValueNotifyingHost(
                    MorphFX::normaliseParameter(MorphFX::ParameterId::MorphPosition, 0.8f));
                renderGesture(2);
                gestureEchoRest = positionNow();
                gestureEchoIgnored = gesturePlaybackHigh > 0.79f &&
                                     std::abs(playbackEnd - 0.5f) < 0.002f &&
                                     std::abs(gestureEchoRest - 0.5f) < 0.002f;
            }
            echoGesture->releaseResources();
        }
        else
        {
            std::printf("gesture echo: an instance failed to load: %s\n",
                        gestureEchoError.toRawUTF8());
        }
        std::printf("gesture echo: high %.3f, rest %.3f%s\n", gesturePlaybackHigh,
                    gestureEchoRest, gestureEchoIgnored ? "" : " MISMATCH");
        gestureWorks = gestureWorks && gestureEchoIgnored;
    }

    // Force a message-thread slot overwrite to pause after the slot turns odd, then scan
    // from another thread. The old slot values still match the scan, so only the odd
    // sequence can reject them. The scan must return in bounded time, and the new echo
    // must be visible after the overwrite finishes.
    bool echoRingScanWorks = false;
    {
#if defined(MORPHFX_ECHO_SCAN_TEST)
        struct ScanState
        {
            std::mutex mutex;
            std::condition_variable changed;
            bool writerPaused = false;
            bool releaseWriter = false;
            bool scanFinished = false;
            bool scanResult = true;
        };
        auto state = std::make_shared<ScanState>();
        auto direct = std::make_shared<PluginProcessor>();
        PositionEchoTestAccess::remember(*direct, 0.4f, 0.5f);
        for (int slot = 1; slot < PositionEchoTestAccess::echoSlotCount; ++slot)
        {
            PositionEchoTestAccess::remember(*direct, 0.1f, 0.2f);
        }

        PositionEchoTestAccess::setPause(*direct, [state](int slot) {
            if (slot != 0)
            {
                return;
            }
            std::unique_lock<std::mutex> lock(state->mutex);
            state->writerPaused = true;
            state->changed.notify_all();
            state->changed.wait(lock, [state] { return state->releaseWriter; });
        });

        std::thread writer([direct] {
            PositionEchoTestAccess::remember(*direct, 0.6f, 0.8f);
        });
        {
            std::unique_lock<std::mutex> lock(state->mutex);
            state->changed.wait(lock, [state] { return state->writerPaused; });
        }

        std::thread scanner([direct, state] {
            const bool result = PositionEchoTestAccess::isEcho(*direct, 0.4f, 0.5f);
            std::lock_guard<std::mutex> lock(state->mutex);
            state->scanResult = result;
            state->scanFinished = true;
            state->changed.notify_all();
        });

        bool scanReturned = false;
        bool scanResult = true;
        {
            std::unique_lock<std::mutex> lock(state->mutex);
            scanReturned = state->changed.wait_for(lock, std::chrono::milliseconds(500),
                                                   [state] { return state->scanFinished; });
            state->releaseWriter = true;
            scanResult = state->scanResult;
        }
        state->changed.notify_all();
        writer.join();
        if (scanReturned)
        {
            scanner.join();
        }
        else
        {
            scanner.detach();
        }

        const bool rejectedChangingSlot = scanReturned && !scanResult;
        bool newEchoFound = false;
        bool oldEchoGone = false;
        if (scanReturned)
        {
            newEchoFound = PositionEchoTestAccess::isEcho(*direct, 0.6f, 0.8f);
            oldEchoGone = !PositionEchoTestAccess::isEcho(*direct, 0.4f, 0.5f);
        }
        echoRingScanWorks = rejectedChangingSlot && newEchoFound && oldEchoGone;
        std::printf("echo ring scan: in time %s, rejected changing %s, new %s, old gone %s%s\n",
                    scanReturned ? "yes" : "no", rejectedChangingSlot ? "yes" : "no",
                    newEchoFound ? "yes" : "no", oldEchoGone ? "yes" : "no",
                    echoRingScanWorks ? "" : " MISMATCH");
#else
        std::printf("echo ring scan: hook not compiled\n");
#endif
    }

    // Pause the scanner after it reads a slot's even sequence and old values, overwrite
    // the slot on the message thread so its sequence moves to a different even value,
    // then let the scanner check again. The scan must reject the changing slot, find the
    // new echo and return without hanging.
    bool echoSeqChangeWorks = false;
    {
#if defined(MORPHFX_ECHO_SCAN_TEST)
        struct ScanState
        {
            std::mutex mutex;
            std::condition_variable changed;
            bool scanPaused = false;
            bool releaseScan = false;
            bool scanFinished = false;
            bool scanResult = true;
        };
        auto state = std::make_shared<ScanState>();
        auto direct = std::make_shared<PluginProcessor>();
        PositionEchoTestAccess::remember(*direct, 0.4f, 0.5f);
        for (int slot = 1; slot < PositionEchoTestAccess::echoSlotCount; ++slot)
        {
            PositionEchoTestAccess::remember(*direct, 0.1f, 0.2f);
        }

        PositionEchoTestAccess::setScanPause(*direct, [state](int slot) {
            if (slot != 0)
            {
                return;
            }
            std::unique_lock<std::mutex> lock(state->mutex);
            if (state->scanPaused)
            {
                return;
            }
            state->scanPaused = true;
            state->changed.notify_all();
            state->changed.wait(lock, [state] { return state->releaseScan; });
        });

        std::thread scanner([direct, state] {
            const bool result = PositionEchoTestAccess::isEcho(*direct, 0.4f, 0.5f);
            std::lock_guard<std::mutex> lock(state->mutex);
            state->scanResult = result;
            state->scanFinished = true;
            state->changed.notify_all();
        });

        bool reachedPause = false;
        {
            std::unique_lock<std::mutex> lock(state->mutex);
            reachedPause = state->changed.wait_for(lock, std::chrono::milliseconds(500),
                                                   [state] { return state->scanPaused; });
        }
        if (reachedPause)
        {
            PositionEchoTestAccess::remember(*direct, 0.6f, 0.8f);
        }
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->releaseScan = true;
            state->changed.notify_all();
        }
        bool scanReturned = false;
        bool scanResult = true;
        {
            std::unique_lock<std::mutex> lock(state->mutex);
            scanReturned = state->changed.wait_for(lock, std::chrono::milliseconds(500),
                                                   [state] { return state->scanFinished; });
            scanResult = state->scanResult;
        }
        if (scanReturned)
        {
            scanner.join();
            PositionEchoTestAccess::setScanPause(*direct, nullptr);
        }
        else
        {
            scanner.detach();
        }

        const bool rejectedChangingSlot = reachedPause && scanReturned && !scanResult;
        bool newEchoFound = false;
        bool oldEchoGone = false;
        if (scanReturned && reachedPause)
        {
            newEchoFound = PositionEchoTestAccess::isEcho(*direct, 0.6f, 0.8f);
            oldEchoGone = !PositionEchoTestAccess::isEcho(*direct, 0.4f, 0.5f);
        }
        echoSeqChangeWorks = rejectedChangingSlot && newEchoFound && oldEchoGone;
        std::printf("echo seq change: paused %s, in time %s, rejected %s, new %s, old gone %s%s\n",
                    reachedPause ? "yes" : "no", scanReturned ? "yes" : "no",
                    rejectedChangingSlot ? "yes" : "no", newEchoFound ? "yes" : "no",
                    oldEchoGone ? "yes" : "no", echoSeqChangeWorks ? "" : " MISMATCH");
#else
        std::printf("echo seq change: hook not compiled\n");
#endif
    }

    plugin->releaseResources();

    bool clapChecked = false;
    bool clapWorks = true;
    if (clapFile.getFullPathName().isNotEmpty())
    {
        clapChecked = true;
        if (!clapFile.exists())
        {
            std::printf("clap: file not found: %s\n", clapFile.getFullPathName().toRawUTF8());
            clapWorks = false;
        }
        else
        {
            clapWorks = checkClapHost(bundle, clapFile, formats);
        }
    }
    else
    {
        std::printf("clap: skipped (no path)\n");
    }

    std::printf("RESULT load=ok params=%s newparams=%s process=%s sound=%s mix=%s mixmorph=%s"
                " levels=%s lfo2=%s env=%s reset=%s programs=%s bank=%s progglide=%s progenv=%s"
                " ends=%s rates=%s mono=%s rows=%s layer=%s state=%s progindex=%s"
                " cutoff=%s typed=%s"
                " desttext=%s"
                " curvefamily=%s preview=%s regstate=%s latency=%s tempo=%s tap=%s pick=%s"
                " sequencer=%s freeze=%s freezechain=%s scramble=%s routing=%s names=%s"
                " trim=%s mutes=%s outtrim=%s tilt=%s prog=%s hostprog=%s lfo=%s midi=%s"
                " gesture=%s note=%s"
                " position=%s random=%s key=%s looppitch=%s clock=%s clockjitter=%s"
                " clocktransport=%s source=%s loopcolour=%s drift=%s echoSwing=%s "
                "tapeStop=%s echoGate=%s reverse=%s echo=%s"
                " echochange=%s clap=%s\n",
                parameterCountMatches ? "ok" : "FAILED",
                newParametersComplete ? "ok" : "FAILED", processes ? "ok" : "FAILED",
                soundUnchanged ? "ok" : "FAILED", mixPathWorks ? "ok" : "FAILED",
                mixMorphWorks ? "ok" : "FAILED", pathLevelsWork ? "ok" : "FAILED",
                secondLfoWorks ? "ok" : "FAILED", envelopeWorks ? "ok" : "FAILED",
                resetClearsTail ? "ok" : "FAILED",
                programsAffectAudio ? "ok" : "FAILED",
                programsLoad ? "ok" : "FAILED",
                programGlides ? "ok" : "FAILED",
                programEnvelopeWorks ? "ok" : "FAILED",
                programEndsAudible ? "ok" : "FAILED",
                sampleRatesMatch ? "ok" : "FAILED", monoHostWorks ? "ok" : "FAILED",
                programRowsDistinct ? "ok" : "FAILED",
                nameLayerPinned ? "ok" : "FAILED", recallsState ? "ok" : "FAILED",
                programIndexSurvives ? "ok" : "FAILED",
                cutoffIsLogarithmic ? "ok" : "FAILED", typedTextParses ? "ok" : "FAILED",
                destinationTextWorks ? "ok" : "FAILED",
                curveFamilyWorks ? "ok" : "FAILED", previewWorks ? "ok" : "FAILED",
                registerStatePaths ? "ok" : "FAILED", latencyPath ? "ok" : "FAILED",
                tempoSyncWorks ? "ok" : "FAILED", tapTempoWorks ? "ok" : "FAILED",
                tapDivisionWorks ? "ok" : "FAILED",
                sequencerWorks ? "ok" : "FAILED", freezeWorks ? "ok" : "FAILED",
                freezeChainWorks ? "ok" : "FAILED", scrambleWorks ? "ok" : "FAILED",
                routingWorks ? "ok" : "FAILED", programNamesSurvive ? "ok" : "FAILED",
                trimWorks ? "ok" : "FAILED", muteWorks ? "ok" : "FAILED",
                outputTrimWorks ? "ok" : "FAILED",
                wetTiltWorks ? "ok" : "FAILED",
                programChangeWorks ? "ok" : "FAILED",
                hostProgramWorks ? "ok" : "FAILED",
                lfoDivisionWorks ? "ok" : "FAILED",
                midiLearnWorks ? "ok" : "FAILED", gestureWorks ? "ok" : "FAILED",
                noteGlideWorks ? "ok" : "FAILED",
                positionCellWorks ? "ok" : "FAILED",
                randomSourceWorks ? "ok" : "FAILED",
                (keyBusWorks && keyDucksWet) ? "ok" : "FAILED",
                loopPitchOctave ? "ok" : "FAILED",
                midiClockTempo ? "ok" : "FAILED",
                midiClockJitter ? "ok" : "FAILED",
                midiClockTransport ? "ok" : "FAILED",
                midiSourceSwitch ? "ok" : "FAILED",
                loopColourStage ? "ok" : "FAILED",
                (driftEntries && driftWorks) ? "ok" : "FAILED",
                (echoSwingEntries && echoSwingWorks) ? "ok" : "FAILED",
                (tapeStopEntries && tapeStopWorks) ? "ok" : "FAILED",
                (echoGateEntries && echoGateWorks) ? "ok" : "FAILED",
                (reverseEntries && reverseWorks && reverseAudioWorks) ? "ok" : "FAILED",
                echoRingScanWorks ? "ok" : "FAILED",
                echoSeqChangeWorks ? "ok" : "FAILED",
                clapWorks ? (clapChecked ? "ok" : "skipped") : "FAILED");
    return (parameterCountMatches && newParametersComplete && processes && soundUnchanged &&
            mixPathWorks && mixMorphWorks && pathLevelsWork && secondLfoWorks &&
            envelopeWorks && resetClearsTail && programsAffectAudio && programsLoad &&
            programGlides && programEnvelopeWorks && programEndsAudible &&
            sampleRatesMatch && monoHostWorks &&
            programRowsDistinct &&
            nameLayerPinned && recallsState &&
            programIndexSurvives &&
            cutoffIsLogarithmic && typedTextParses && destinationTextWorks &&
            curveFamilyWorks && previewWorks && registerStatePaths && latencyPath &&
            tempoSyncWorks && tapTempoWorks && tapDivisionWorks && sequencerWorks &&
            freezeWorks &&
            freezeChainWorks && scrambleWorks && routingWorks && programNamesSurvive &&
            trimWorks && muteWorks && outputTrimWorks && wetTiltWorks && programChangeWorks &&
            hostProgramWorks &&
            lfoDivisionWorks &&
            midiLearnWorks && gestureWorks && keyBusWorks && keyDucksWet &&
            noteGlideWorks && positionCellWorks && randomSourceWorks && loopPitchOctave &&
            midiClockTempo && midiClockJitter && midiClockTransport && midiSourceSwitch &&
            loopColourStage && driftEntries && driftWorks && echoSwingEntries &&
            echoSwingWorks && tapeStopEntries && tapeStopWorks && echoGateEntries &&
            echoGateWorks && reverseEntries && reverseWorks && reverseAudioWorks &&
            echoRingScanWorks && echoSeqChangeWorks && clapWorks)
               ? 0
               : 1;
}
