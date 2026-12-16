#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include <functional>
#include <memory>

/// @file StandaloneSetup.h
///
/// The standalone's saved audio setup and its MIDI input wiring. These live apart from the
/// window so the console check drives the same code the application runs: the save shape,
/// the setup chosen at the next launch, and the callback registration that carries clock and
/// transport from the device manager to the player.

namespace StandaloneSetup
{
/// The audio device fields the setup element holds when a device is open.
struct OpenDevice
{
    bool valid{false};
    juce::String deviceType;
    juce::String outputDeviceName;
    juce::String inputDeviceName;
    double sampleRate{0.0};
    int bufferSize{0};
    juce::BigInteger inputChannels;
    juce::BigInteger outputChannels;
};

/// The inputs in `available` that `isEnabled` says are switched on, in the order given.
juce::Array<juce::MidiDeviceInfo> enabledMidiInputs(
    const juce::Array<juce::MidiDeviceInfo>& available,
    const std::function<bool(const juce::String&)>& isEnabled);

/// The DEVICESETUP element saved under `audioSetup`. A valid open device writes its fields;
/// otherwise the previous element's fields stay, or a new element is made. Each input in
/// `midiInputs` becomes one MIDIINPUT child carrying its name and identifier.
std::unique_ptr<juce::XmlElement> audioSetupXml(
    const juce::XmlElement* saved,
    const OpenDevice& device,
    const juce::Array<juce::MidiDeviceInfo>& midiInputs);

/// The setup to open at launch. On a platform with no WASAPI type, or with a saved setup that
/// already names WASAPI and an input, the saved element is copied as it is. Otherwise a WASAPI
/// element is built with a microphone input, the saved output when WASAPI offers it, and every
/// saved MIDIINPUT child copied over.
std::unique_ptr<juce::XmlElement> preferredSetupXml(
    const juce::XmlElement* saved,
    const juce::String& wasapiTypeName,
    const juce::StringArray& wasapiInputs,
    const juce::StringArray& wasapiOutputs);

/// Enable each MIDI input named in `saved` that `available` holds, matching the identifier
/// first and the name second as AudioDeviceManager does. Returns the number enabled.
int restoreMidiInputs(
    const juce::XmlElement* saved,
    const juce::Array<juce::MidiDeviceInfo>& available,
    const std::function<void(const juce::String&)>& enable);

/// The capture endpoint that is a microphone rather than a loopback of the output: a name
/// that mentions the microphone wins, then the first endpoint that is not a loopback.
juce::String microphoneName(const juce::StringArray& names);

/// Register the player as both callbacks: audio blocks, and every MIDI input enabled in the
/// settings, so clock and transport reach the processor.
template <typename DeviceManager>
void attachCallbacks(DeviceManager& manager, juce::AudioProcessorPlayer& player)
{
    manager.addAudioCallback(&player);
    manager.addMidiInputDeviceCallback({}, &player);
}

/// Remove the player's callbacks before its device closes.
template <typename DeviceManager>
void detachCallbacks(DeviceManager& manager, juce::AudioProcessorPlayer& player)
{
    manager.removeMidiInputDeviceCallback({}, &player);
    manager.removeAudioCallback(&player);
}

/// Register `audio` as the audio callback and the player as the MIDI callback. The standalone
/// passes its output tap here so the player still receives every enabled MIDI input while the
/// tap records what the player returns to the device (row 37).
template <typename DeviceManager>
void attachCallbacks(DeviceManager& manager, juce::AudioProcessorPlayer& player,
                     juce::AudioIODeviceCallback& audio)
{
    manager.addAudioCallback(&audio);
    manager.addMidiInputDeviceCallback({}, &player);
}

/// Remove the audio tap and the player's MIDI callback before the device closes.
template <typename DeviceManager>
void detachCallbacks(DeviceManager& manager, juce::AudioProcessorPlayer& player,
                     juce::AudioIODeviceCallback& audio)
{
    manager.removeMidiInputDeviceCallback({}, &player);
    manager.removeAudioCallback(&audio);
}
}
