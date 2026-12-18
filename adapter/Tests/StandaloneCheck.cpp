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
// VST3 reference with the tolerance `docs/Phase-5-Render-Comparison.md` states. Slice 7.1 adds
// a second render, a morph Position sweep: the standalone moves Position on the render check's
// block law and is measured against the VST3 sweep reference the same way.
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
#include <limits>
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
    explicit LoopbackDevice(double sampleRate = kSampleRate, int channels = kChannels)
        : juce::AudioIODevice("loopback", "loopback")
    {
        m_sampleRate = sampleRate;
        m_channels = channels;
    }

    juce::StringArray getOutputChannelNames() override { return channelNames(); }
    juce::StringArray getInputChannelNames() override { return channelNames(); }
    juce::Array<double> getAvailableSampleRates() override { return {m_sampleRate}; }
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
    double getCurrentSampleRate() override { return m_sampleRate; }
    int getCurrentBitDepth() override { return 32; }
    juce::BigInteger getActiveOutputChannels() const override
    {
        juce::BigInteger channels;
        channels.setRange(0, m_channels, true);
        return channels;
    }
    juce::BigInteger getActiveInputChannels() const override
    {
        return getActiveOutputChannels();
    }
    int getOutputLatencyInSamples() override { return 0; }
    int getInputLatencyInSamples() override { return 0; }

private:
    juce::StringArray channelNames() const
    {
        juce::StringArray names;
        for (int channel = 0; channel < m_channels; ++channel)
        {
            names.add(juce::String(channel + 1));
        }
        return names;
    }

    double m_sampleRate = kSampleRate;
    int m_channels = kChannels;
};

/// Fills every output channel with one value, so the fault checks need no processor behind the
/// tap.
class FixedOutputCallback final : public juce::AudioIODeviceCallback
{
public:
    explicit FixedOutputCallback(float value) : m_value(value) {}

    void audioDeviceIOCallbackWithContext(const float* const*, int,
                                          float* const* outputChannelData, int numOutputChannels,
                                          int numSamples,
                                          const juce::AudioIODeviceCallbackContext&) override
    {
        for (int channel = 0; channel < numOutputChannels; ++channel)
        {
            if (outputChannelData[channel] != nullptr)
            {
                juce::FloatVectorOperations::fill(outputChannelData[channel], m_value, numSamples);
            }
        }
    }

    void audioDeviceAboutToStart(juce::AudioIODevice*) override {}
    void audioDeviceStopped() override {}
    void audioDeviceError(const juce::String&) override {}

private:
    float m_value;
};

/// Refuse a file that would make this a different test rather than a failing one.
bool shapeOf(const MorphFXChecks::WavData& data, const char* what, juce::int64 frames,
             juce::String& error)
{
    if (data.channels != kChannels)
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

/// Remembers the device calls it gets, so the check can see what the tap forwards.
class CountingDeviceCallback final : public juce::AudioIODeviceCallback
{
public:
    void audioDeviceIOCallbackWithContext(const float* const*, int, float* const*, int, int,
                                          const juce::AudioIODeviceCallbackContext&) override
    {
    }
    void audioDeviceAboutToStart(juce::AudioIODevice* device) override
    {
        ++starts;
        startedDevice = device;
    }
    void audioDeviceStopped() override { ++stops; }
    void audioDeviceError(const juce::String& message) override
    {
        ++errors;
        errorText = message;
    }

    int starts = 0;
    int stops = 0;
    int errors = 0;
    const juce::AudioIODevice* startedDevice = nullptr;
    juce::String errorText;
};

/// The tap must pass device start, stop and error calls to the next callback unchanged, so
/// the player still starts, stops and reports errors, and the recorder stops on the same
/// faults.
bool checkTapForwarding()
{
    CountingDeviceCallback next;
    StandaloneRecorder::Recorder recorder;
    StandaloneRecorder::OutputTap tap(next, recorder);
    LoopbackDevice device;
    const char* const errorMessage = "device removed";

    tap.audioDeviceAboutToStart(&device);
    const bool startOk = next.starts == 1 && next.startedDevice == &device;
    tap.audioDeviceStopped();
    bool stopOk = next.stops == 1;
    tap.audioDeviceError(errorMessage);
    const bool errorOk = next.errors == 1 && next.errorText == errorMessage;
    const bool ok = startOk && stopOk && errorOk;
    std::printf("standalone tap: about_to_start=%s stopped=%s error=%s%s\n",
                startOk ? "ok" : "FAILED", stopOk ? "ok" : "FAILED",
                errorOk ? "ok" : "FAILED", ok ? "" : " MISMATCH");
    return ok;
}

/// The wiring the standalone uses: the output tap is the audio callback and the player is the
/// MIDI callback with the "" identifier, so every enabled input delivers to the same player.
/// Audio blocks pass through the tap to the player, and Clock, Start, Stop and Continue sent
/// through the MIDI callback drive the processor's sequencer.
bool checkMidiWiring()
{
    CallbackManager manager;
    juce::AudioProcessorPlayer player;
    StandaloneRecorder::Recorder recorder;
    StandaloneRecorder::OutputTap tap(player, recorder);
    StandaloneSetup::attachCallbacks(manager, player, tap);
    const bool wildcard = manager.midiIdentifier.isEmpty();
    const bool attached =
        manager.audio == &tap && manager.midi == &player && wildcard;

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
    tap.audioDeviceAboutToStart(&device);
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
        manager.audio->audioDeviceIOCallbackWithContext(inputs.data(), kChannels,
                                                       outputs.data(), kChannels, kBlockSize,
                                                       {});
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

    StandaloneSetup::detachCallbacks(manager, player, tap);
    const bool detached = manager.audio == nullptr && manager.midi == nullptr;
    player.setProcessor(nullptr);

    std::printf("standalone MIDI wiring: callbacks=%s wildcard=%s "
                "clock/start/stop/continue %.3f/%.3f/%.3f/%.3f%s\n",
                attached ? "tap+midi" : "missing", wildcard ? "yes" : "unset", start, oneBeat,
                stopped, continued, attached && detached && wiring ? "" : " MISMATCH");
    return attached && detached && wiring;
}

/// Faults while recording: a changed device format, a stopped or failed device, a block with
/// the wrong channel count or no buffer, and a refused write each end the take, close the file
/// and keep only the frames written before the fault. The texts the window shows for the
/// reasons are checked here too.
bool checkRecorderFaults(const juce::File& directory, juce::String& error)
{
    using StandaloneRecorder::Recorder;
    using StandaloneRecorder::StopReason;

    error.clear();
    const auto file = directory.getChildFile("morphfx-recorder-fault.wav");
    FixedOutputCallback source(0.25f);
    Recorder recorder;
    StandaloneRecorder::OutputTap tap(source, recorder);
    LoopbackDevice stereo;
    LoopbackDevice changedRate(44100.0, kChannels);

    std::array<std::array<float, kBlockSize>, kChannels> output{};
    std::array<float*, kChannels> outputPointers{};
    for (int channel = 0; channel < kChannels; ++channel)
    {
        outputPointers[static_cast<std::size_t>(channel)] =
            output[static_cast<std::size_t>(channel)].data();
    }

    const auto drive = [&](int blocks, int channels = kChannels)
    {
        for (int block = 0; block < blocks; ++block)
        {
            tap.audioDeviceIOCallbackWithContext(nullptr, 0, outputPointers.data(), channels,
                                                 kBlockSize, {});
        }
    };
    const auto start = [&]()
    {
        file.deleteFile(); // the previous stage's artefact; start() never replaces a file
        error.clear();
        return recorder.start(file, kSampleRate, kChannels, error);
    };
    const auto readFrames = [&](juce::int64 expected, const char* what)
    {
        MorphFXChecks::WavData recorded;
        if (!MorphFXChecks::readWav(file, recorded, error) ||
            !shapeOf(recorded, what, expected, error))
        {
            return false;
        }
        if (recorder.getFramesWritten() != expected)
        {
            error = juce::String(what) + " counts " +
                    juce::String(recorder.getFramesWritten()) + " frames, " +
                    juce::String(expected) + " expected";
            return false;
        }
        for (int channel = 0; channel < kChannels; ++channel)
        {
            const float* const samples = recorded.audio.getReadPointer(channel);
            for (int frame = 0; frame < recorded.audio.getNumSamples(); ++frame)
            {
                if (samples[frame] != 0.25f)
                {
                    error = juce::String(what) + " does not hold the written value";
                    return false;
                }
            }
        }
        return true;
    };

    bool formatOk = false;
    if (start())
    {
        tap.audioDeviceAboutToStart(&stereo);
        drive(2);
        tap.audioDeviceAboutToStart(&changedRate);
        drive(1);
        if (recorder.isRecording() || recorder.getStopReason() != StopReason::deviceChanged)
        {
            error = "a changed device format did not stop with deviceChanged";
        }
        else
        {
            formatOk = readFrames(2 * kBlockSize, "the format-change recording");
        }
    }

    bool stopOk = false;
    if (formatOk && start())
    {
        tap.audioDeviceAboutToStart(&stereo);
        drive(1);
        tap.audioDeviceStopped();
        drive(1);
        if (recorder.isRecording() || recorder.getStopReason() != StopReason::deviceStopped)
        {
            error = "a stopped device did not stop with deviceStopped";
        }
        else
        {
            stopOk = readFrames(kBlockSize, "the device-stop recording");
        }
    }

    bool deviceErrorOk = false;
    if (stopOk && start())
    {
        tap.audioDeviceAboutToStart(&stereo);
        drive(1);
        tap.audioDeviceError("device removed");
        if (recorder.isRecording() || recorder.getStopReason() != StopReason::deviceError)
        {
            error = "a device error did not stop with deviceError";
        }
        else
        {
            deviceErrorOk = readFrames(kBlockSize, "the device-error recording");
        }
    }

    bool channelsOk = false;
    if (deviceErrorOk && start())
    {
        tap.audioDeviceAboutToStart(&stereo);
        drive(1);
        drive(1, 1);
        if (recorder.isRecording() || recorder.getStopReason() != StopReason::deviceChanged)
        {
            error = "a block with one channel did not stop with deviceChanged";
        }
        else
        {
            channelsOk = readFrames(kBlockSize, "the channel-mismatch recording");
        }
    }

    bool writeOk = false;
    if (channelsOk && start())
    {
        tap.audioDeviceAboutToStart(&stereo);
        drive(1);
        std::array<const float*, kChannels> missing = {outputPointers[0], nullptr};
        recorder.write(missing.data(), kChannels, kBlockSize);
        if (recorder.isRecording() || recorder.getStopReason() != StopReason::writeFailed)
        {
            error = "a block with no buffer did not stop with writeFailed";
        }
        else
        {
            writeOk = readFrames(kBlockSize, "the write-failure recording");
        }
    }

    bool normalOk = false;
    if (writeOk && start())
    {
        tap.audioDeviceAboutToStart(&stereo);
        drive(1);
        recorder.stop();
        if (recorder.isRecording() || recorder.getStopReason() != StopReason::none)
        {
            error = "a normal stop did not clear the stop reason";
        }
        else
        {
            normalOk = readFrames(kBlockSize, "the normal-stop recording");
        }
    }

    const auto text = StandaloneRecorder::stopReasonText;
    const bool textOk = text(StopReason::writeFailed) == "write failed" &&
                        text(StopReason::deviceChanged).isNotEmpty() &&
                        text(StopReason::deviceStopped).isNotEmpty() &&
                        text(StopReason::deviceError).isNotEmpty() &&
                        text(StopReason::none).isEmpty();
    const bool ok = formatOk && stopOk && deviceErrorOk && channelsOk && writeOk && normalOk &&
                    textOk;
    if (ok)
    {
        file.deleteFile();
    }
    std::printf("recorder faults: format=%s stop=%s error=%s channels=%s write=%s normal=%s "
                "text=%s%s\n",
                formatOk ? "ok" : "FAILED", stopOk ? "ok" : "FAILED",
                deviceErrorOk ? "ok" : "FAILED", channelsOk ? "ok" : "FAILED",
                writeOk ? "ok" : "FAILED", normalOk ? "ok" : "FAILED",
                textOk ? "ok" : "FAILED", ok ? "" : " MISMATCH");
    if (!ok && error.isNotEmpty())
    {
        std::printf("recorder faults: %s\n", error.toRawUTF8());
    }
    return ok;
}

/// Recording file names: the timestamped base name, a -2 suffix when a take already holds
/// that name in the same second, and an existing take that is never deleted or replaced by
/// a new start. Two recorders started at the same time in one folder get separate files.
bool checkRecorderNames(const juce::File& directory, juce::String& error)
{
    using StandaloneRecorder::Recorder;

    error.clear();
    const auto folder = directory.getChildFile("morphfx-recorder-names");
    if (folder.exists() && !folder.deleteRecursively())
    {
        error = "cannot clear " + folder.getFullPathName();
        return false;
    }

    const juce::Time time(2026, 12, 16, 9, 1, 4);
    const juce::String stamp = time.formatted("%Y%m%d-%H%M%S");
    const bool formatOk =
        StandaloneRecorder::fileForTime(folder, time).getFileName() ==
            "MorphFX-" + stamp + ".wav" &&
        StandaloneRecorder::fileForTime(folder, time, 1).getFileName() ==
            "MorphFX-" + stamp + "-2.wav" &&
        StandaloneRecorder::fileForTime(folder, time, 2).getFileName() ==
            "MorphFX-" + stamp + "-3.wav";

    bool sameSecondOk = false;
    bool existingOk = false;
    if (formatOk)
    {
        Recorder first;
        Recorder second;
        const bool firstStarted = first.start(folder, time, kSampleRate, kChannels, error);
        const juce::File firstFile = first.getFile();
        const bool secondStarted =
            firstStarted && second.start(folder, time, kSampleRate, kChannels, error);
        const juce::File secondFile = second.getFile();
        const bool bothRecording = first.isRecording() && second.isRecording();
        first.stop();
        juce::MemoryBlock firstBefore;
        const bool firstSaved = firstFile.loadFileAsData(firstBefore);
        second.stop();
        juce::MemoryBlock firstAfter;
        const bool firstStillSaved = firstFile.loadFileAsData(firstAfter);

        sameSecondOk = firstStarted && secondStarted && bothRecording &&
                       firstFile != secondFile &&
                       firstFile.getFileName() == "MorphFX-" + stamp + ".wav" &&
                       secondFile.getFileName() == "MorphFX-" + stamp + "-2.wav" &&
                       firstFile.existsAsFile() && secondFile.existsAsFile() && firstSaved &&
                       firstStillSaved && firstBefore == firstAfter;
        if (!sameSecondOk && error.isEmpty())
        {
            error = "two same-second recordings did not get separate files";
        }

        if (firstStarted && firstSaved)
        {
            Recorder third;
            const bool accepted = third.start(firstFile, kSampleRate, kChannels, error);
            juce::MemoryBlock after;
            const bool untouched = firstFile.loadFileAsData(after) && after == firstBefore;
            existingOk = !accepted && !third.isRecording() && error.isNotEmpty() && untouched;
            if (accepted)
            {
                error = "start accepted an existing file";
            }
            else if (!untouched)
            {
                error = "start changed an existing file";
            }
            else if (!error.isNotEmpty())
            {
                error = "starting on an existing file did not say why";
            }
            else
            {
                error.clear();
            }
        }
    }

    const bool ok = formatOk && sameSecondOk && existingOk;
    if (ok)
    {
        folder.deleteRecursively();
    }
    std::printf("recorder names: format=%s same_second=%s existing=%s%s\n",
                formatOk ? "ok" : "FAILED", sameSecondOk ? "ok" : "FAILED",
                existingOk ? "ok" : "FAILED", ok ? "" : " MISMATCH");
    if (!ok && error.isNotEmpty())
    {
        std::printf("recorder names: %s\n", error.toRawUTF8());
    }
    return ok;
}

#if JUCE_WINDOWS
const juce::File* blockedDeleteFile = nullptr;

/// Marks the reserved file read-only before failing, so deleting the reserved file fails.
std::unique_ptr<juce::AudioFormatWriter> blockDeleteWriter(
    std::unique_ptr<juce::OutputStream>&, double, int)
{
    if (blockedDeleteFile != nullptr)
    {
        blockedDeleteFile->setReadOnly(true);
    }
    return {};
}
#endif

/// Start refusals: a zero, negative or non-finite rate, a bad channel count, a second start
/// while recording and a path whose folder is a file are rejected with a reason, leave the
/// recorder stopped and create no file. The folder/time form is exercised for the bad formats
/// too, and a writer that cannot be created removes the file it reserved. The running
/// recording stays intact when a second start is refused. Every refused start keeps the
/// frame count and stop reason the recorder had before it.
bool checkRecorderStarts(const juce::File& directory, juce::String& error)
{
    using StandaloneRecorder::Recorder;
    using StandaloneRecorder::StopReason;

    error.clear();
    const auto folder = directory.getChildFile("morphfx-recorder-starts");
    if (folder.exists() && !folder.deleteRecursively())
    {
        error = "cannot clear " + folder.getFullPathName();
        std::printf("recorder starts: %s\n", error.toRawUTF8());
        return false;
    }
    if (!folder.createDirectory())
    {
        error = "cannot create " + folder.getFullPathName();
        std::printf("recorder starts: %s\n", error.toRawUTF8());
        return false;
    }

    const auto file = folder.getChildFile("take.wav");
    const auto otherFile = folder.getChildFile("other-take.wav");
    const auto refusalFolder = folder.getChildFile("refused");
    if (!refusalFolder.createDirectory())
    {
        error = "cannot create " + refusalFolder.getFullPathName();
        std::printf("recorder starts: %s\n", error.toRawUTF8());
        return false;
    }
    const juce::Time time(2026, 12, 16, 9, 1, 4);
    Recorder recorder;
    juce::String reason;

    const auto refusedFileStart = [&](double rate, int channels)
    {
        reason.clear();
        const bool accepted = recorder.start(file, rate, channels, reason);
        return !accepted && !recorder.isRecording() && reason.isNotEmpty() && !file.exists() &&
               recorder.getFramesWritten() == 0 &&
               recorder.getStopReason() == StopReason::none;
    };
    const auto refusedFolderStart = [&](double rate, int channels)
    {
        reason.clear();
        const bool accepted = recorder.start(refusalFolder, time, rate, channels, reason);
        return !accepted && !recorder.isRecording() && reason.isNotEmpty() &&
               refusalFolder.getNumberOfChildFiles(juce::File::findFiles) == 0 &&
               recorder.getFramesWritten() == 0 &&
               recorder.getStopReason() == StopReason::none;
    };

    bool rateOk = refusedFileStart(0.0, kChannels) && refusedFileStart(-kSampleRate, kChannels);
    if (!rateOk && error.isEmpty())
    {
        error = "a zero or negative rate was accepted, created a file or left the recorder "
                "running";
    }

    bool channelsOk = refusedFileStart(kSampleRate, 0) && refusedFileStart(kSampleRate, -2);
    if (!channelsOk && error.isEmpty())
    {
        error = "a zero or negative channel count was accepted, created a file or left the "
                "recorder running";
    }

    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double infinity = std::numeric_limits<double>::infinity();
    const bool nonfiniteOk = refusedFileStart(nan, kChannels) &&
                             refusedFileStart(infinity, kChannels) &&
                             refusedFileStart(-infinity, kChannels);
    if (!nonfiniteOk && error.isEmpty())
    {
        error = "a non-finite rate was accepted, created a file or left the recorder running";
    }

    const bool folderOk = refusedFolderStart(0.0, kChannels) &&
                          refusedFolderStart(-kSampleRate, kChannels) &&
                          refusedFolderStart(nan, kChannels) &&
                          refusedFolderStart(infinity, kChannels) &&
                          refusedFolderStart(-infinity, kChannels) &&
                          refusedFolderStart(kSampleRate, 0) &&
                          refusedFolderStart(kSampleRate, -2);
    if (!folderOk && error.isEmpty())
    {
        error = "the folder/time start did not refuse a bad format cleanly";
    }

    std::array<std::array<float, kBlockSize>, kChannels> block{};
    std::array<const float*, kChannels> blockPointers{};
    for (int channel = 0; channel < kChannels; ++channel)
    {
        blockPointers[static_cast<std::size_t>(channel)] =
            block[static_cast<std::size_t>(channel)].data();
    }
    const auto writeOneBlock = [&]()
    {
        recorder.write(blockPointers.data(), kChannels, kBlockSize);
    };

    reason.clear();
    bool runningOk = false;
    if (recorder.start(file, kSampleRate, kChannels, reason))
    {
        writeOneBlock();
        const bool startedOther = recorder.start(otherFile, kSampleRate, kChannels, reason);
        const bool startedNamed = recorder.start(folder, time, kSampleRate, kChannels, reason);
        const bool stillSame = recorder.isRecording() && recorder.getFile() == file &&
                               recorder.getFramesWritten() == kBlockSize &&
                               recorder.getStopReason() == StopReason::none;
        recorder.stop();
        const bool stoppedKept = recorder.getFramesWritten() == kBlockSize &&
                                 recorder.getStopReason() == StopReason::none;
        runningOk = !startedOther && !startedNamed && stillSame && stoppedKept &&
                    reason.isNotEmpty() && file.existsAsFile() && !otherFile.exists();
        if (startedOther || startedNamed)
        {
            error = "a second start while recording was accepted";
        }
        else if (!stillSame)
        {
            error = "a refused second start changed the running recording";
        }
        else if (!reason.isNotEmpty())
        {
            error = "a refused second start did not say why";
        }
        else if (otherFile.exists())
        {
            error = "a refused second start created a file";
        }
        else if (!stoppedKept)
        {
            error = "stop changed the frame count or stop reason";
        }
    }
    else
    {
        error = "a valid recording did not start: " + reason;
    }

    bool pathOk = false;
    const auto blocker = folder.getChildFile("not-a-folder");
    const bool blocked = blocker.replaceWithText("file in the way");
    const auto blockedFile = blocker.getChildFile("take.wav");
    reason.clear();
    const bool fileRefused = recorder.start(blockedFile, kSampleRate, kChannels, reason);
    const bool fileSaidWhy = reason.isNotEmpty();
    reason.clear();
    const bool folderRefused = recorder.start(blocker, time, kSampleRate, kChannels, reason);
    const bool folderSaidWhy = reason.isNotEmpty();
    pathOk = blocked && !fileRefused && !folderRefused && fileSaidWhy && folderSaidWhy &&
             !recorder.isRecording() && !blockedFile.exists() &&
             recorder.getFramesWritten() == kBlockSize &&
             recorder.getStopReason() == StopReason::none;
    if (!pathOk && error.isEmpty())
    {
        error = "a start under a path that is a file was not refused cleanly";
    }

    // A refused start after a fault keeps the frame count and stop reason of that take.
    bool stateOk = false;
    {
        const auto keptFile = folder.getChildFile("stopped-take.wav");
        reason.clear();
        if (recorder.start(keptFile, kSampleRate, kChannels, reason))
        {
            writeOneBlock();
            recorder.fail(StopReason::writeFailed);
            reason.clear();
            const bool badRateRefused =
                !recorder.start(folder.getChildFile("never.wav"), 0.0, kChannels, reason);
            const bool badRateSaidWhy = reason.isNotEmpty();
            reason.clear();
            const bool badFolderRefused =
                !recorder.start(refusalFolder, time, -kSampleRate, kChannels, reason);
            const bool badFolderSaidWhy = reason.isNotEmpty();
            stateOk = badRateRefused && badRateSaidWhy && badFolderRefused &&
                      badFolderSaidWhy && !recorder.isRecording() &&
                      recorder.getFramesWritten() == kBlockSize &&
                      recorder.getStopReason() == StopReason::writeFailed;
            if (!stateOk && error.isEmpty())
            {
                error = "a refused start changed the frame count or stop reason of the last "
                        "take";
            }
        }
        else
        {
            error = "a valid recording did not start: " + reason;
        }
    }

    bool writerOk = false;
    {
        const auto failedFile = folder.getChildFile("writer-failed.wav");
        const auto failedFolder = folder.getChildFile("writer-failed-folder");
        if (!failedFolder.createDirectory())
        {
            error = "cannot create " + failedFolder.getFullPathName();
        }
        else
        {
            Recorder failing(
                [](std::unique_ptr<juce::OutputStream>&, double,
                   int) -> std::unique_ptr<juce::AudioFormatWriter> { return {}; });
            reason.clear();
            const bool writerFileRefused =
                !failing.start(failedFile, kSampleRate, kChannels, reason);
            const bool writerFileSaidWhy = reason.isNotEmpty();
            reason.clear();
            const bool writerFolderRefused =
                !failing.start(failedFolder, time, kSampleRate, kChannels, reason);
            const bool writerFolderSaidWhy = reason.isNotEmpty();
            writerOk = writerFileRefused && writerFileSaidWhy && !failedFile.exists() &&
                       writerFolderRefused && writerFolderSaidWhy &&
                       failedFolder.getNumberOfChildFiles(juce::File::findFiles) == 0 &&
                       !failing.isRecording() && failing.getFramesWritten() == 0 &&
                       failing.getStopReason() == StopReason::none;
            if (!writerOk && error.isEmpty())
            {
                error = "a writer that could not be created left a reserved file behind";
            }
        }
    }

    // A reserved file that cannot be deleted still refuses the start and reports the reason.
    // On Windows a read-only file cannot be deleted; other systems allow it.
    bool deleteOk = false;
   #if JUCE_WINDOWS
    {
        const auto lockedFile = folder.getChildFile("writer-delete-blocked.wav");
        blockedDeleteFile = &lockedFile;
        Recorder blockedDelete(blockDeleteWriter);
        reason.clear();
        const bool refused = !blockedDelete.start(lockedFile, kSampleRate, kChannels, reason);
        const bool saidWhy = reason.isNotEmpty();
        const bool stayed = lockedFile.existsAsFile();
        lockedFile.setReadOnly(false);
        blockedDeleteFile = nullptr;
        deleteOk = refused && saidWhy && stayed && !blockedDelete.isRecording() &&
                   blockedDelete.getFramesWritten() == 0 &&
                   blockedDelete.getStopReason() == StopReason::none;
        if (!deleteOk && error.isEmpty())
        {
            error = "a reserved file that could not be deleted was not refused cleanly";
        }
    }
   #else
    deleteOk = true;
   #endif

    const bool ok = rateOk && channelsOk && nonfiniteOk && folderOk && runningOk && pathOk &&
                    stateOk && writerOk && deleteOk;
    if (ok)
    {
        folder.deleteRecursively();
    }
    std::printf("recorder starts: rate=%s channels=%s nonfinite=%s folder=%s running=%s "
                "path=%s state=%s writer=%s delete=%s%s\n",
                rateOk ? "ok" : "FAILED", channelsOk ? "ok" : "FAILED",
                nonfiniteOk ? "ok" : "FAILED", folderOk ? "ok" : "FAILED",
                runningOk ? "ok" : "FAILED", pathOk ? "ok" : "FAILED",
                stateOk ? "ok" : "FAILED", writerOk ? "ok" : "FAILED",
                deleteOk ? "ok" : "FAILED", ok ? "" : " MISMATCH");
    if (!ok && error.isNotEmpty())
    {
        std::printf("recorder starts: %s\n", error.toRawUTF8());
    }
    return ok;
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
    const juce::File sweepFile = directory.getChildFile("morphfx-render-sweep.wav");
    for (const juce::File& file : {stateFile, inputFile, referenceFile, sweepFile})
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

    MorphFXChecks::WavData sweepReference;
    if (!MorphFXChecks::readWav(sweepFile, sweepReference, error))
    {
        std::printf("sweep reference: %s\n", error.toRawUTF8());
        return refuse("sweep", 1);
    }
    if (!shapeOf(sweepReference, "the sweep reference", input.frames, error))
    {
        std::printf("sweep reference: %s\n", error.toRawUTF8());
        return refuse("sweep", 1);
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
    const bool tapOk = checkTapForwarding();
    const bool wiringOk = checkMidiWiring() && tapOk;

    // Row 37: the live output goes through the player and the output tap into a 32-bit float
    // WAV; the file read back has to match the live output sample for sample. The same tap
    // output is the render measured against the VST3 reference below, so the comparison
    // covers the path the standalone uses as well as the recorder.
    const juce::File recordingFile = directory.getChildFile("morphfx-standalone-recording.wav");
    recordingFile.deleteFile(); // an artefact from an earlier run; start() never replaces a file
    juce::AudioBuffer<float> output(kChannels, input.audio.getNumSamples());
    output.clear();
    bool recorderOk = false;
    {
        StandaloneRecorder::Recorder recorder;
        juce::String recorderError;
        const bool started =
            recorder.start(recordingFile, kSampleRate, kChannels, recorderError);
        if (!started)
        {
            std::printf("recorder: cannot start: %s\n", recorderError.toRawUTF8());
        }

        LoopbackDevice recorderDevice;
        juce::AudioProcessorPlayer recorderPlayer;
        recorderPlayer.audioDeviceAboutToStart(&recorderDevice);
        recorderPlayer.setProcessor(&processor);
        StandaloneRecorder::OutputTap tap(recorderPlayer, recorder);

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
                    output.getWritePointer(channel, offset);
            }
            tap.audioDeviceIOCallbackWithContext(recorderInputs.data(), kChannels,
                                                 recorderOutputs.data(), kChannels, block, {});
        }

        const bool wasRecording = recorder.isRecording();
        const juce::int64 writtenWhileRecording = recorder.getFramesWritten();
        recorder.stop();
        const juce::int64 writtenAfterStop = recorder.getFramesWritten();
        recorderPlayer.setProcessor(nullptr);

        // A block written after stop must not reach the file or the frame count.
        std::array<std::array<float, kBlockSize>, kChannels> extra{};
        std::array<float*, kChannels> extraPointers{};
        for (int channel = 0; channel < kChannels; ++channel)
        {
            extraPointers[static_cast<std::size_t>(channel)] =
                extra[static_cast<std::size_t>(channel)].data();
        }
        recorder.write(extraPointers.data(), kChannels, kBlockSize);
        const bool framesHeld = writtenWhileRecording == frames &&
                                writtenAfterStop == frames &&
                                recorder.getFramesWritten() == frames;

        if (started)
        {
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
                    const float* const saved = output.getReadPointer(channel);
                    const float* const fileSamples = recorded.audio.getReadPointer(channel);
                    for (int frame = 0; frame < frames; ++frame)
                    {
                        if (saved[frame] != fileSamples[frame])
                        {
                            ++mismatches;
                            maxDifference = std::max(
                                maxDifference,
                                static_cast<double>(
                                    std::abs(saved[frame] - fileSamples[frame])));
                        }
                    }
                }
                const MorphFXChecks::Levels liveLevels = MorphFXChecks::levelsOf(output);
                recorderOk = wasRecording && framesHeld && mismatches == 0 &&
                             liveLevels.finite && liveLevels.peak > 0.0;
                std::printf("recorder: file=%s frames=%lld channels=%d rate=%.0f peak=%.6f "
                            "mismatches=%lld max_diff=%.9f frames_counted=%s%s\n",
                            recordingFile.getFileName().toRawUTF8(),
                            static_cast<long long>(recorded.frames), recorded.channels,
                            recorded.sampleRate, liveLevels.peak,
                            static_cast<long long>(mismatches), maxDifference,
                            framesHeld ? "ok" : "FAILED",
                            recorderOk ? "" : " MISMATCH");
            }
        }
    }

    juce::String detailError;
    const bool recorderFaultsOk = checkRecorderFaults(directory, detailError);
    const bool recorderNamesOk = checkRecorderNames(directory, detailError);
    const bool recorderStartsOk = checkRecorderStarts(directory, detailError);
    recorderOk = recorderOk && recorderFaultsOk && recorderNamesOk && recorderStartsOk;

    // 7.1: the sweep render through the standalone's player path. A fresh processor and player
    // take the same state and input while Morph Position moves on the render check's block law,
    // and the result is measured against the VST3 sweep reference from that directory.
    bool sweepOk = false;
    {
        PluginProcessor sweepProcessor;
        MorphFXChecks::enableMainBuses(sweepProcessor);
        juce::String sweepError;
        if (!sweepProcessor.applyPresetJson(document, sweepError))
        {
            std::printf("sweep state: %s\n", sweepError.toRawUTF8());
        }
        else
        {
            auto* const position = MorphFXChecks::findParameter(
                sweepProcessor, PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition),
                PluginProcessor::parameterName(MorphFX::ParameterId::MorphPosition));
            if (position == nullptr)
            {
                std::printf("sweep: Morph Position parameter not found\n");
            }
            else
            {
                LoopbackDevice sweepDevice;
                juce::AudioProcessorPlayer sweepPlayer;
                sweepPlayer.audioDeviceAboutToStart(&sweepDevice);
                sweepPlayer.setProcessor(&sweepProcessor);

                const int sweepFrames = input.audio.getNumSamples();
                const int sweepBlocks = sweepFrames / kBlockSize;
                juce::AudioBuffer<float> sweepOutput(kChannels, sweepFrames);
                sweepOutput.clear();
                std::array<float*, kChannels> sweepInputs{};
                std::array<float*, kChannels> sweepOutputs{};
                for (int blockIndex = 0; blockIndex < sweepBlocks; ++blockIndex)
                {
                    const int offset = blockIndex * kBlockSize;
                    for (int channel = 0; channel < kChannels; ++channel)
                    {
                        const auto index = static_cast<std::size_t>(channel);
                        sweepInputs[index] =
                            const_cast<float*>(input.audio.getReadPointer(channel, offset));
                        sweepOutputs[index] = sweepOutput.getWritePointer(channel, offset);
                    }
                    position->setValueNotifyingHost(MorphFX::normaliseParameter(
                        MorphFX::ParameterId::MorphPosition,
                        MorphFXChecks::sweepPositionForBlock(blockIndex, sweepBlocks)));
                    sweepPlayer.audioDeviceIOCallbackWithContext(
                        sweepInputs.data(), kChannels, sweepOutputs.data(), kChannels, kBlockSize,
                        {});
                }
                sweepPlayer.setProcessor(nullptr);

                const MorphFXChecks::Levels sweepLevels = MorphFXChecks::levelsOf(sweepOutput);
                const MorphFXChecks::Levels sweepDifference =
                    MorphFXChecks::levelsOf(sweepOutput, &sweepReference.audio);
                const int sweepLatency = sweepProcessor.getLatencySamples();
                const bool sweepProcessed =
                    sweepLevels.finite && sweepLevels.peak > 0.0;
                const bool sweepWithin =
                    sweepDifference.finite &&
                    sweepDifference.peak <= MorphFXChecks::kPeakTolerance &&
                    sweepDifference.rms <= MorphFXChecks::kRmsTolerance;
                sweepOk = sweepProcessed && sweepWithin && sweepLatency == 0;
                std::printf("sweep render: peak %.6f (%.1f dBFS), rms %.6f (%.1f dBFS), "
                            "latency %d%s\n",
                            sweepLevels.peak, dbfs(sweepLevels.peak), sweepLevels.rms,
                            dbfs(sweepLevels.rms), sweepLatency,
                            sweepProcessed && sweepLatency == 0 ? "" : " MISMATCH");
                std::printf("sweep compare: %s peak %.6f (%.1f dBFS) rms %.6f (%.1f dBFS)%s\n",
                            sweepFile.getFileName().toRawUTF8(), sweepDifference.peak,
                            dbfs(sweepDifference.peak), sweepDifference.rms,
                            dbfs(sweepDifference.rms),
                            sweepWithin ? " within tolerance" : " OUTSIDE TOLERANCE");
            }
        }
    }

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
    std::printf("RESULT state=%s processed=%s latency=%s compare=%s sweep=%s setup=%s "
                "wiring=%s recorder=%s\n",
                stateApplied ? "ok" : "FAILED", processed ? "ok" : "FAILED",
                latency == 0 ? "ok" : "FAILED", within ? "ok" : "FAILED",
                sweepOk ? "ok" : "FAILED", setupOk ? "ok" : "FAILED",
                wiringOk ? "ok" : "FAILED", recorderOk ? "ok" : "FAILED");

    const bool ok = stateApplied && processed && latency == 0 && within && sweepOk &&
                    setupOk && wiringOk && recorderOk;
    return ok ? 0 : 1;
}
