// Phase 5 task 2: the standalone application has to process audio through the same engine as
// the plugin. The part of the application no check could reach is its audio path - a device
// feeds juce::AudioProcessorPlayer, which feeds the same PluginProcessor the VST3 wraps -
// because the application's own window opens a real device, and a console check cannot. This
// drives that path the way a device does: same order as the application (attach the callback,
// start the device, then hand over the processor), same 512-frame blocks, no window, no
// driver.
//
// The state and the input are the render check's artefacts, so the two checks cannot disagree
// about what was rendered. The document is applied through the processor's own preset path, the
// input is the file the reference was rendered from, and the result is measured against the
// VST3 reference with the tolerance `docs/Phase-5-Render-Comparison.md` states.
//
// The same check drives the standalone's saved audio setup and MIDI wiring through
// StandaloneSetup: an enabled input is saved, kept through the WASAPI fallback and restored
// on the next launch, and the player's MIDI callback carries clock, Start, Stop and Continue
// into the processor's sequencer.
//
// Every exit prints one RESULT line, including the ones that never reach a measurement: the
// schema version is printed beside the path so a binary built against an older document is
// visible in the log, and a state this build cannot read ends as `RESULT state=FAILED` with the
// reason above it rather than as a diagnostic with no result after it.

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_events/juce_events.h>

#include "CheckSupport.h"
#include "PluginProcessor.h"
#include "PresetSchema.h"
#include "StandaloneRecorder.h"
#include "StandaloneSetup.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

constexpr double kSampleRate = 48000.0;
constexpr int kBlockSize = 512;
constexpr int kChannels = 2;

double dbfs(double gain)
{
    return gain > 0.0 ? 20.0 * std::log10(gain) : -200.0;
}

/// A device that is never opened. The player asks a device for its shape - rate, block size,
/// active channels - and then calls its callback; here this check makes that call, one block at
/// a time, so nothing depends on a driver being present or on a device being free.
class LoopbackDevice final : public juce::AudioIODevice
{
public:
    LoopbackDevice() : juce::AudioIODevice("loopback", "loopback") {}

    juce::StringArray getOutputChannelNames() override { return {"L", "R"}; }
    juce::StringArray getInputChannelNames() override { return {"L", "R"}; }
    juce::Array<double> getAvailableSampleRates() override { return {kSampleRate}; }
    juce::Array<int> getAvailableBufferSizes() override { return {kBlockSize}; }
    int getDefaultBufferSize() override { return kBlockSize; }

    juce::String open(const juce::BigInteger&, const juce::BigInteger&, double, int) override
    {
        return {};
    }
    void close() override {}
    bool isOpen() override { return true; }
    void start(juce::AudioIODeviceCallback*) override {}
    void stop() override {}
    bool isPlaying() override { return false; }
    juce::String getLastError() override { return {}; }

    int getCurrentBufferSizeSamples() override { return kBlockSize; }
    double getCurrentSampleRate() override { return kSampleRate; }
    int getCurrentBitDepth() override { return 32; }
    juce::BigInteger getActiveOutputChannels() const override
    {
        juce::BigInteger channels;
        channels.setRange(0, kChannels, true);
        return channels;
    }
    juce::BigInteger getActiveInputChannels() const override
    {
        return getActiveOutputChannels();
    }
    int getOutputLatencyInSamples() override { return 0; }
    int getInputLatencyInSamples() override { return 0; }
};

/// Render `input` through the application's path. The player is prepared against the device
/// before it is given the processor, which is the order the application uses and the reason it
/// opens the device first: the player reads the rate and the block size from it.
void renderThroughPlayer(PluginProcessor& processor, const juce::AudioBuffer<float>& input,
                         juce::AudioBuffer<float>& output)
{
    LoopbackDevice device;
    juce::AudioProcessorPlayer player;

    player.audioDeviceAboutToStart(&device);
    player.setProcessor(&processor);

    const int frames = input.getNumSamples();
    output.setSize(kChannels, frames);
    output.clear();

    std::array<float*, kChannels> inputs{};
    std::array<float*, kChannels> outputs{};
    for (int offset = 0; offset < frames; offset += kBlockSize)
    {
        const int block = juce::jmin(kBlockSize, frames - offset);
        for (int channel = 0; channel < kChannels; ++channel)
        {
            inputs[static_cast<std::size_t>(channel)] =
                const_cast<float*>(input.getReadPointer(channel, offset));
            outputs[static_cast<std::size_t>(channel)] =
                output.getWritePointer(channel, offset);
        }
        player.audioDeviceIOCallbackWithContext(inputs.data(), kChannels, outputs.data(),
                                               kChannels, block, {});
    }

    // Detaching releases the processor's resources; the latency it reported stays on it.
    player.setProcessor(nullptr);
}

/// Refuse a file that would make this a different test rather than a failing one.
bool shapeOf(const MorphFXChecks::WavData& data, const char* what, juce::int64 frames,
             juce::String& error)
{
    if (data.audio.getNumChannels() != kChannels)
    {
        error = juce::String(what) + " has " + juce::String(data.channels) +
                " channels, the path has " + juce::String(kChannels);
        return false;
    }
    if (std::abs(data.sampleRate - kSampleRate) > 0.5)
    {
        error = juce::String(what) + " is at " + juce::String(data.sampleRate, 1) + " Hz, the"
                " path runs at " + juce::String(kSampleRate, 0) + " Hz";
        return false;
    }
    if (frames >= 0 && data.frames != frames)
    {
        error = juce::String(what) + " has " + juce::String(data.frames) + " frames, " +
                juce::String(frames) + " expected";
        return false;
    }
    return true;
}

/// Records the callbacks the standalone registers, so the check reads the same wiring the
/// application makes through StandaloneSetup::attachCallbacks() without opening a device.
struct CallbackManager final
{
    juce::AudioIODeviceCallback* audio = nullptr;
    juce::MidiInputCallback* midi = nullptr;
    juce::String midiIdentifier = "unset";

    void addAudioCallback(juce::AudioIODeviceCallback* callback) { audio = callback; }
    void addMidiInputDeviceCallback(const juce::String& identifier,
                                    juce::MidiInputCallback* callback)
    {
        midiIdentifier = identifier;
        midi = callback;
    }
    void removeMidiInputDeviceCallback(const juce::String& identifier,
                                       juce::MidiInputCallback* callback)
    {
        if (midi == callback && midiIdentifier == identifier)
        {
            midi = nullptr;
            midiIdentifier = "unset";
        }
    }
    void removeAudioCallback(juce::AudioIODeviceCallback* callback)
    {
        if (audio == callback)
        {
            audio = nullptr;
        }
    }
};

/// The saved audio setup and the next launch that reads it: an enabled MIDI input is written
/// as a MIDIINPUT child, the WASAPI fallback keeps it, the restore enables it again by
/// identifier or name, and a save with no audio device keeps the audio fields.
bool checkSavedSetup()
{
    StandaloneSetup::OpenDevice open;
    open.valid = true;
    open.deviceType = "Windows Audio";
    open.outputDeviceName = "Speakers";
    open.inputDeviceName = "Microphone";
    open.sampleRate = 48000.0;
    open.bufferSize = 480;
    open.inputChannels.setRange(0, 2, true);
    open.outputChannels.setRange(0, 2, true);

    juce::Array<juce::MidiDeviceInfo> available;
    available.add({"Clock Box", "clock-in"});
    available.add({"Keys", "keys-in"});
    available.add({"Pad", "pad-in"});
    const auto enabled = StandaloneSetup::enabledMidiInputs(
        available, [](const juce::String& identifier)
        { return identifier == "clock-in" || identifier == "pad-in"; });

    const auto xml = StandaloneSetup::audioSetupXml(nullptr, open, enabled);
    const auto hasMidi = [](const juce::XmlElement* element, const juce::String& identifier)
    {
        for (const auto* child : element->getChildWithTagNameIterator("MIDIINPUT"))
        {
            if (child->getStringAttribute("identifier") == identifier)
            {
                return true;
            }
        }
        return false;
    };
    int midiChildren = 0;
    for (const auto* child : xml->getChildWithTagNameIterator("MIDIINPUT"))
    {
        (void) child;
        ++midiChildren;
    }
    const bool saved = xml != nullptr && xml->hasTagName("DEVICESETUP") &&
                       xml->getStringAttribute("deviceType") == "Windows Audio" &&
                       xml->getStringAttribute("audioOutputDeviceName") == "Speakers" &&
                       xml->getStringAttribute("audioInputDeviceName") == "Microphone" &&
                       std::abs(xml->getDoubleAttribute("audioDeviceRate") - 48000.0) < 0.5 &&
                       xml->getIntAttribute("audioDeviceBufferSize") == 480 &&
                       xml->getStringAttribute("audioDeviceInChans") == "11" &&
                       xml->getStringAttribute("audioDeviceOutChans") == "11" &&
                       midiChildren == 2 && hasMidi(xml.get(), "clock-in") &&
                       hasMidi(xml.get(), "pad-in") && !hasMidi(xml.get(), "keys-in");
    std::printf("standalone setup: device=%s midi=%d clock=%s pad=%s keys=%s%s\n",
                xml->getStringAttribute("deviceType").toRawUTF8(), midiChildren,
                hasMidi(xml.get(), "clock-in") ? "saved" : "missing",
                hasMidi(xml.get(), "pad-in") ? "saved" : "missing",
                hasMidi(xml.get(), "keys-in") ? "saved" : "off",
                saved ? "" : " MISMATCH");

    // A saved setup from DirectSound with no named input takes the WASAPI fallback. The
    // fallback must keep the selected MIDI inputs, and the next launch restores them by
    // identifier first and by name when the identifier changed.
    xml->setAttribute("deviceType", "DirectSound");
    xml->removeAttribute("audioInputDeviceName");
    auto* const gone = xml->createNewChildElement("MIDIINPUT");
    gone->setAttribute("name", "Gone");
    gone->setAttribute("identifier", "gone-in");
    juce::PropertySet settings;
    settings.setValue("audioSetup", xml.get());
    const auto reloaded = settings.getXmlValue("audioSetup");
    const auto preferred = StandaloneSetup::preferredSetupXml(
        reloaded.get(), "Windows Audio", {"Stereo Mix", "Microphone (USB)"},
        {"Speakers", "HDMI"});

    juce::Array<juce::MidiDeviceInfo> nextAvailable;
    nextAvailable.add({"Clock Box", "clock-in"});
    nextAvailable.add({"Pad", "pad-new-id"});
    std::vector<juce::String> restoredIds;
    const int restoredCount = StandaloneSetup::restoreMidiInputs(
        preferred.get(), nextAvailable,
        [&](const juce::String& identifier) { restoredIds.push_back(identifier); });

    int preferredMidi = 0;
    for (const auto* child : preferred->getChildWithTagNameIterator("MIDIINPUT"))
    {
        (void) child;
        ++preferredMidi;
    }
    const bool nextLaunch =
        preferred != nullptr && preferred->hasTagName("DEVICESETUP") &&
        preferred->getStringAttribute("deviceType") == "Windows Audio" &&
        preferred->getStringAttribute("audioInputDeviceName") == "Microphone (USB)" &&
        preferred->getStringAttribute("audioOutputDeviceName") == "Speakers" &&
        preferred->getStringAttribute("audioDeviceInChans") == "11" &&
        preferred->getStringAttribute("audioDeviceOutChans") == "11" && preferredMidi == 3 &&
        restoredCount == 2 && restoredIds.size() == 2 &&
        restoredIds[0] == "clock-in" && restoredIds[1] == "pad-new-id";
    std::printf("standalone restore: type=%s input=%s midi=%d restored=%d ids=%s/%s%s\n",
                preferred->getStringAttribute("deviceType").toRawUTF8(),
                preferred->getStringAttribute("audioInputDeviceName").toRawUTF8(),
                preferredMidi, restoredCount,
                restoredIds.empty() ? "" : restoredIds[0].toRawUTF8(),
                restoredIds.size() < 2 ? "" : restoredIds[1].toRawUTF8(),
                nextLaunch ? "" : " MISMATCH");

    // A run with no audio device keeps the reloaded audio fields and replaces only the MIDI
    // selection, so closing without a device does not lose the input choice either.
    StandaloneSetup::OpenDevice none;
    auto onlyPad = juce::Array<juce::MidiDeviceInfo>();
    onlyPad.add({"Pad", "pad-in"});
    const auto kept = StandaloneSetup::audioSetupXml(reloaded.get(), none, onlyPad);
    int keptMidi = 0;
    for (const auto* child : kept->getChildWithTagNameIterator("MIDIINPUT"))
    {
        (void) child;
        ++keptMidi;
    }
    const bool noDevice = kept->getStringAttribute("deviceType") == "DirectSound" &&
                          kept->getStringAttribute("audioOutputDeviceName") == "Speakers" &&
                          kept->getIntAttribute("audioDeviceBufferSize") == 480 &&
                          keptMidi == 1 && hasMidi(kept.get(), "pad-in") &&
                          !hasMidi(kept.get(), "clock-in");
    std::printf("standalone no-device save: type=%s midi=%d pad=%s%s\n",
                kept->getStringAttribute("deviceType").toRawUTF8(), keptMidi,
                hasMidi(kept.get(), "pad-in") ? "saved" : "missing",
                noDevice ? "" : " MISMATCH");

    const bool ok = saved && nextLaunch && noDevice;
    std::printf("setup: saved=%s next_launch=%s no_device=%s%s\n", saved ? "ok" : "FAILED",
                nextLaunch ? "ok" : "FAILED", noDevice ? "ok" : "FAILED",
                ok ? "" : " MISMATCH");
    return ok;
}

/// The player is both callbacks, and the MIDI callback is the "" registration: every enabled
/// input delivers to the same player. Clock, Start, Stop and Continue sent through that
/// callback drive the processor's sequencer, so the wiring the standalone uses carries the
/// transport as well as audio.
bool checkMidiWiring()
{
    CallbackManager manager;
    juce::AudioProcessorPlayer player;
    StandaloneSetup::attachCallbacks(manager, player);
    const bool wildcard = manager.midiIdentifier.isEmpty();
    const bool attached =
        manager.audio == &player && manager.midi == &player && wildcard;

    PluginProcessor processor;
    MorphFXChecks::enableMainBuses(processor);
    constexpr float kPattern[MorphFX::kSequencerStepCount] = {
        0.0f, 0.125f, 0.25f, 0.375f, 0.5f, 0.625f, 0.75f, 0.875f};
    const auto setValue = [&](MorphFX::ParameterId id, float value)
    {
        if (auto* parameter = MorphFXChecks::findParameter(
                processor, PluginProcessor::parameterId(id),
                PluginProcessor::parameterName(id)))
        {
            parameter->setValueNotifyingHost(MorphFX::normaliseParameter(id, value));
        }
    };
    for (std::size_t i = 0; i < MorphFX::kSequencerStepCount; ++i)
    {
        setValue(static_cast<MorphFX::ParameterId>(
                     static_cast<std::uint32_t>(MorphFX::ParameterId::SequencerStep1) +
                     static_cast<std::uint32_t>(i)),
                 kPattern[i]);
    }
    setValue(MorphFX::ParameterId::SequencerLengthBeats, 1.0f);
    setValue(MorphFX::ParameterId::SequencerOn, 1.0f);
    auto* const morphPosition = MorphFXChecks::findParameter(
        processor, PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition),
        PluginProcessor::parameterName(MorphFX::ParameterId::MorphPosition));

    LoopbackDevice device;
    player.audioDeviceAboutToStart(&device);
    player.setProcessor(&processor);

    const auto renderBlock = [&]()
    {
        std::array<float*, kChannels> inputs{};
        std::array<float*, kChannels> outputs{};
        std::array<std::array<float, kBlockSize>, kChannels> inBuffer{};
        std::array<std::array<float, kBlockSize>, kChannels> outBuffer{};
        for (int channel = 0; channel < kChannels; ++channel)
        {
            const auto index = static_cast<std::size_t>(channel);
            inputs[index] = inBuffer[index].data();
            outputs[index] = outBuffer[index].data();
        }
        player.audioDeviceIOCallbackWithContext(inputs.data(), kChannels, outputs.data(),
                                               kChannels, kBlockSize, {});
        juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
    };
    const auto send = [&](const juce::MidiMessage& message)
    {
        juce::MidiMessage stamped(message);
        stamped.setTimeStamp(juce::Time::getMillisecondCounterHiRes() * 0.001);
        manager.midi->handleIncomingMidiMessage(nullptr, stamped);
    };
    const auto sendClocks = [&](int count)
    {
        for (int i = 0; i < count; ++i)
        {
            send(juce::MidiMessage::midiClock());
        }
    };
    const auto positionNow = [&]()
    {
        return morphPosition != nullptr
                   ? MorphFX::denormaliseParameter(MorphFX::ParameterId::MorphPosition,
                                                   morphPosition->getValue())
                   : -1.0f;
    };

    bool wiring = false;
    float start = -1.0f;
    float oneBeat = -1.0f;
    float stopped = -1.0f;
    float continued = -1.0f;
    if (attached && morphPosition != nullptr)
    {
        renderBlock();
        send(juce::MidiMessage::midiStart());
        renderBlock();
        start = positionNow();
        sendClocks(12);
        renderBlock();
        const float halfBeat = positionNow();
        sendClocks(12);
        renderBlock();
        oneBeat = positionNow();
        send(juce::MidiMessage::midiStop());
        renderBlock();
        sendClocks(12);
        renderBlock();
        stopped = positionNow();
        send(juce::MidiMessage::midiContinue());
        renderBlock();
        sendClocks(24);
        renderBlock();
        continued = positionNow();
        wiring = std::abs(halfBeat - kPattern[0]) < 0.01f &&
                 std::abs(oneBeat - kPattern[1]) < 0.01f &&
                 std::abs(stopped - kPattern[1]) < 0.01f &&
                 std::abs(continued - kPattern[2]) < 0.01f;
    }

    StandaloneSetup::detachCallbacks(manager, player);
    const bool detached = manager.audio == nullptr && manager.midi == nullptr;
    player.setProcessor(nullptr);
    std::printf("standalone MIDI wiring: callbacks=%s wildcard=%s clock/start/stop/continue "
                "%.3f/%.3f/%.3f/%.3f%s\n",
                attached ? "audio+midi" : "missing", wildcard ? "yes" : "unset", start, oneBeat,
                stopped,
                continued, attached && detached && wiring ? "" : " MISMATCH");
    return attached && detached && wiring;
}

} // namespace

int main(int argc, char** argv)
{
    // Unbuffered: if a check crashes, the lines before it are still worth reading.
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    const juce::ScopedJuceInitialiser_GUI juceInit;

    // Every exit prints one RESULT line naming the stage that failed, so a run that cannot
    // measure reads as a failure rather than as a log with no result in it.
    const auto refuse = [](const char* stage, int code) {
        std::printf("RESULT %s=FAILED\n", stage);
        return code;
    };

    if (argc != 2)
    {
        std::printf("usage: MorphFXStandaloneCheck <render check output directory>\n");
        return refuse("arguments", 2);
    }

    const juce::File directory{juce::String::fromUTF8(argv[1])};
    if (!directory.isDirectory())
    {
        std::printf("no such directory: %s\n", directory.getFullPathName().toRawUTF8());
        return refuse("directory", 2);
    }

    const juce::File stateFile = directory.getChildFile("morphfx-render-state.json");
    const juce::File inputFile = directory.getChildFile("morphfx-render-input.wav");
    const juce::File referenceFile = directory.getChildFile("morphfx-render-vst3.wav");
    for (const juce::File& file : {stateFile, inputFile, referenceFile})
    {
        if (!file.existsAsFile())
        {
            std::printf("missing: %s (run MorphFXRenderCheck on this directory first)\n",
                        file.getFullPathName().toRawUTF8());
            return refuse("files", 2);
        }
    }

    // The schema version this build reads, next to the one the render check wrote: a stale
    // binary and a document from a newer build then look different in the log, not alike.
    std::printf("path: AudioProcessorPlayer -> PluginProcessor, %.0f Hz, %d-frame "
                "blocks, preset schema %d\n",
                kSampleRate, kBlockSize, MorphFX::PresetSchema::kVersion);

    juce::String error;
    MorphFXChecks::WavData input;
    if (!MorphFXChecks::readWav(inputFile, input, error))
    {
        std::printf("input: %s\n", error.toRawUTF8());
        return refuse("input", 1);
    }
    if (!shapeOf(input, "the input", -1, error) || input.frames % kBlockSize != 0)
    {
        std::printf("input: %s\n",
                    (error.isNotEmpty() ? error
                                        : "the input is not a whole number of blocks")
                        .toRawUTF8());
        return refuse("input", 1);
    }

    MorphFXChecks::WavData reference;
    if (!MorphFXChecks::readWav(referenceFile, reference, error))
    {
        std::printf("reference: %s\n", error.toRawUTF8());
        return refuse("reference", 1);
    }
    if (!shapeOf(reference, "the reference", input.frames, error))
    {
        std::printf("reference: %s\n", error.toRawUTF8());
        return refuse("reference", 1);
    }

    // The document is the portable preset form (`docs/Preset-Schema.md`), and applying it is
    // the processor's own message-thread path - the one the editor's preset load uses.
    const juce::String document = stateFile.loadFileAsString();
    PluginProcessor processor;
    const bool stateApplied = processor.applyPresetJson(document, error);
    std::printf("state: %s (%d chars from %s)\n",
                stateApplied ? "applied" : error.toRawUTF8(), document.length(),
                stateFile.getFileName().toRawUTF8());
    if (!stateApplied)
    {
        return refuse("state", 1);
    }

    const bool setupOk = checkSavedSetup();
    const bool wiringOk = checkMidiWiring();

    // Row 37: the live output goes through the player and the output tap into a 32-bit float
    // WAV; the file read back has to match the live output sample for sample.
    juce::String recorderError;
    const juce::File recordingFile = directory.getChildFile("morphfx-standalone-recording.wav");
    bool recorderOk = false;
    PluginProcessor recorderProcessor;
    MorphFXChecks::enableMainBuses(recorderProcessor);
    if (!recorderProcessor.applyPresetJson(document, recorderError))
    {
        std::printf("recorder: cannot apply the state: %s\n", recorderError.toRawUTF8());
    }
    else
    {
        StandaloneRecorder::Recorder recorder;
        if (!recorder.start(recordingFile, kSampleRate, kChannels, recorderError))
        {
            std::printf("recorder: cannot start: %s\n", recorderError.toRawUTF8());
        }
        else
        {
            LoopbackDevice recorderDevice;
            juce::AudioProcessorPlayer recorderPlayer;
            recorderPlayer.audioDeviceAboutToStart(&recorderDevice);
            recorderPlayer.setProcessor(&recorderProcessor);
            StandaloneRecorder::OutputTap tap(recorderPlayer, recorder);

            juce::AudioBuffer<float> live(kChannels, input.audio.getNumSamples());
            live.clear();
            const int frames = input.audio.getNumSamples();
            std::array<float*, kChannels> recorderInputs{};
            std::array<float*, kChannels> recorderOutputs{};
            for (int offset = 0; offset < frames; offset += kBlockSize)
            {
                const int block = juce::jmin(kBlockSize, frames - offset);
                for (int channel = 0; channel < kChannels; ++channel)
                {
                    recorderInputs[static_cast<std::size_t>(channel)] =
                        const_cast<float*>(input.audio.getReadPointer(channel, offset));
                    recorderOutputs[static_cast<std::size_t>(channel)] =
                        live.getWritePointer(channel, offset);
                }
                tap.audioDeviceIOCallbackWithContext(recorderInputs.data(), kChannels,
                                                     recorderOutputs.data(), kChannels, block,
                                                     {});
            }

            const bool wasRecording = recorder.isRecording();
            recorder.stop();
            recorderPlayer.setProcessor(nullptr);

            // A block written after stop must not reach the file.
            std::array<std::array<float, kBlockSize>, kChannels> extra{};
            std::array<float*, kChannels> extraPointers{};
            for (int channel = 0; channel < kChannels; ++channel)
            {
                extraPointers[static_cast<std::size_t>(channel)] =
                    extra[static_cast<std::size_t>(channel)].data();
            }
            recorder.write(extraPointers.data(), kChannels, kBlockSize);

            MorphFXChecks::WavData recorded;
            if (!MorphFXChecks::readWav(recordingFile, recorded, recorderError) ||
                !shapeOf(recorded, "the recording", frames, recorderError))
            {
                std::printf("recorder: %s\n", recorderError.toRawUTF8());
            }
            else
            {
                juce::int64 mismatches = 0;
                double maxDifference = 0.0;
                for (int channel = 0; channel < kChannels; ++channel)
                {
                    const float* const saved = live.getReadPointer(channel);
                    const float* const fileSamples = recorded.audio.getReadPointer(channel);
                    for (int frame = 0; frame < frames; ++frame)
                    {
                        if (saved[frame] != fileSamples[frame])
                        {
                            ++mismatches;
                            maxDifference = std::max(
                                maxDifference,
                                static_cast<double>(std::abs(saved[frame] - fileSamples[frame])));
                        }
                    }
                }
                const MorphFXChecks::Levels liveLevels = MorphFXChecks::levelsOf(live);
                recorderOk = wasRecording && mismatches == 0 && liveLevels.finite &&
                             liveLevels.peak > 0.0;
                std::printf("recorder: file=%s frames=%lld channels=%d rate=%.0f peak=%.6f "
                            "mismatches=%lld max_diff=%.9f%s\n",
                            recordingFile.getFileName().toRawUTF8(),
                            static_cast<long long>(recorded.frames), recorded.channels,
                            recorded.sampleRate, liveLevels.peak,
                            static_cast<long long>(mismatches), maxDifference,
                            recorderOk ? "" : " MISMATCH");
            }
        }
    }

    juce::AudioBuffer<float> output;
    renderThroughPlayer(processor, input.audio, output);
    const int latency = processor.getLatencySamples();

    const MorphFXChecks::Levels levels = MorphFXChecks::levelsOf(output);
    const MorphFXChecks::Levels againstInput = MorphFXChecks::levelsOf(output, &input.audio);
    const MorphFXChecks::Levels difference = MorphFXChecks::levelsOf(output, &reference.audio);

    const bool processed =
        levels.finite && levels.peak > 0.0 && againstInput.peak > 0.0;
    const bool within = difference.finite && difference.peak <= MorphFXChecks::kPeakTolerance &&
                        difference.rms <= MorphFXChecks::kRmsTolerance;

    std::printf("render: peak %.6f (%.1f dBFS), rms %.6f (%.1f dBFS)%s\n", levels.peak,
                dbfs(levels.peak), levels.rms, dbfs(levels.rms),
                processed ? "" : " MISMATCH");
    std::printf("latency: %d samples%s\n", latency, latency == 0 ? "" : " (expected 0)");
    std::printf("compare: %s peak %.6f (%.1f dBFS) rms %.6f (%.1f dBFS)%s\n",
                referenceFile.getFileName().toRawUTF8(), difference.peak, dbfs(difference.peak),
                difference.rms, dbfs(difference.rms),
                within ? " within tolerance" : " OUTSIDE TOLERANCE");
    std::printf("RESULT state=%s processed=%s latency=%s compare=%s setup=%s wiring=%s "
                "recorder=%s\n",
                stateApplied ? "ok" : "FAILED", processed ? "ok" : "FAILED",
                latency == 0 ? "ok" : "FAILED", within ? "ok" : "FAILED",
                setupOk ? "ok" : "FAILED", wiringOk ? "ok" : "FAILED",
                recorderOk ? "ok" : "FAILED");

    const bool ok =
        stateApplied && processed && latency == 0 && within && setupOk && wiringOk && recorderOk;
    return ok ? 0 : 1;
}
