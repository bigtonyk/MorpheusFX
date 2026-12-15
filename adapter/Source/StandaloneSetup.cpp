#include "StandaloneSetup.h"

#include <algorithm>

namespace StandaloneSetup {

juce::Array<juce::MidiDeviceInfo> enabledMidiInputs(
    const juce::Array<juce::MidiDeviceInfo>& available,
    const std::function<bool(const juce::String&)>& isEnabled)
{
    juce::Array<juce::MidiDeviceInfo> enabled;
    for (const auto& input : available)
    {
        if (isEnabled(input.identifier))
        {
            enabled.add(input);
        }
    }
    return enabled;
}

std::unique_ptr<juce::XmlElement> audioSetupXml(
    const juce::XmlElement* saved,
    const OpenDevice& device,
    const juce::Array<juce::MidiDeviceInfo>& midiInputs)
{
    std::unique_ptr<juce::XmlElement> xml;
    if (device.valid)
    {
        xml = std::make_unique<juce::XmlElement>("DEVICESETUP");
        xml->setAttribute("deviceType", device.deviceType);
        xml->setAttribute("audioOutputDeviceName", device.outputDeviceName);
        xml->setAttribute("audioInputDeviceName", device.inputDeviceName);
        xml->setAttribute("audioDeviceRate", device.sampleRate);
        xml->setAttribute("audioDeviceBufferSize", device.bufferSize);
        xml->setAttribute("audioDeviceInChans", device.inputChannels.toString(2));
        xml->setAttribute("audioDeviceOutChans", device.outputChannels.toString(2));
    }
    else if (saved != nullptr)
    {
        xml = std::make_unique<juce::XmlElement>(*saved);
        xml->deleteAllChildElementsWithTagName("MIDIINPUT");
    }
    else
    {
        xml = std::make_unique<juce::XmlElement>("DEVICESETUP");
    }

    for (const auto& input : midiInputs)
    {
        auto* const child = xml->createNewChildElement("MIDIINPUT");
        child->setAttribute("name", input.name);
        child->setAttribute("identifier", input.identifier);
    }
    return xml;
}

std::unique_ptr<juce::XmlElement> preferredSetupXml(
    const juce::XmlElement* saved,
    const juce::String& wasapiTypeName,
    const juce::StringArray& wasapiInputs,
    const juce::StringArray& wasapiOutputs)
{
    if (wasapiTypeName.isEmpty())
    {
        return saved != nullptr ? std::make_unique<juce::XmlElement>(*saved) : nullptr;
    }

    const auto savedType =
        saved != nullptr ? saved->getStringAttribute("deviceType") : juce::String();
    const auto savedInput =
        saved != nullptr ? saved->getStringAttribute("audioInputDeviceName") : juce::String();

    if (savedType == wasapiTypeName && savedInput.isNotEmpty())
    {
        return std::make_unique<juce::XmlElement>(*saved);
    }

    auto xml = std::make_unique<juce::XmlElement>("DEVICESETUP");
    xml->setAttribute("deviceType", wasapiTypeName);

    const auto mic = microphoneName(wasapiInputs);
    if (mic.isNotEmpty())
    {
        xml->setAttribute("audioInputDeviceName", mic);
    }

    const auto savedOutput =
        saved != nullptr ? saved->getStringAttribute("audioOutputDeviceName") : juce::String();
    if (wasapiOutputs.contains(savedOutput))
    {
        xml->setAttribute("audioOutputDeviceName", savedOutput);
    }

    xml->setAttribute("audioDeviceInChans", "11");
    xml->setAttribute("audioDeviceOutChans", "11");

    if (saved != nullptr)
    {
        for (const auto* child : saved->getChildWithTagNameIterator("MIDIINPUT"))
        {
            xml->addChildElement(new juce::XmlElement(*child));
        }
    }
    return xml;
}

int restoreMidiInputs(
    const juce::XmlElement* saved,
    const juce::Array<juce::MidiDeviceInfo>& available,
    const std::function<void(const juce::String&)>& enable)
{
    if (saved == nullptr)
    {
        return 0;
    }

    int restored = 0;
    for (const auto* child : saved->getChildWithTagNameIterator("MIDIINPUT"))
    {
        const juce::MidiDeviceInfo wanted{child->getStringAttribute("name"),
                                          child->getStringAttribute("identifier")};
        const auto byIdentifier =
            std::find_if(available.begin(), available.end(), [&](const auto& device) {
                return device.identifier == wanted.identifier;
            });
        if (byIdentifier != available.end())
        {
            enable(byIdentifier->identifier);
            ++restored;
            continue;
        }

        const auto byName =
            std::find_if(available.begin(), available.end(), [&](const auto& device) {
                return device.name == wanted.name;
            });
        if (byName != available.end())
        {
            enable(byName->identifier);
            ++restored;
        }
    }
    return restored;
}

juce::String microphoneName(const juce::StringArray& names)
{
    const auto isLoopback = [](const juce::String& name) {
        return name.containsIgnoreCase("stereo mix") ||
               name.containsIgnoreCase("what u hear") ||
               name.containsIgnoreCase("loopback") ||
               name.containsIgnoreCase("cable");
    };

    for (int i = 0; i < names.size(); ++i)
    {
        const auto name = names[i];
        if (!isLoopback(name) &&
            (name.containsIgnoreCase("microphone") || name.containsIgnoreCase("mic")))
        {
            return name;
        }
    }

    for (int i = 0; i < names.size(); ++i)
    {
        if (!isLoopback(names[i]))
        {
            return names[i];
        }
    }

    return {};
}

} // namespace StandaloneSetup
