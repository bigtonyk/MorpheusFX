#pragma once

// A small CLAP host for HostCheck (row 38): enough of the CLAP API to load the built
// MorphFX.clap, inspect its descriptor and parameters, save and load state, and render stereo
// blocks. It deliberately supports no optional host extensions, so the plugin must work with
// the core CLAP contract alone.

#include <clap/clap.h>
#include <clap/ext/audio-ports.h>
#include <clap/ext/params.h>
#include <clap/ext/state.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace MorphFXClap {

namespace {

struct StateReader
{
    const char* data = nullptr;
    std::size_t size = 0;
    std::size_t offset = 0;
};

uint32_t CLAP_ABI emptyEventCount(const clap_input_events_t*)
{
    return 0;
}

const clap_event_header_t* CLAP_ABI emptyEventAt(const clap_input_events_t*, uint32_t)
{
    return nullptr;
}

bool CLAP_ABI discardEvent(const clap_output_events_t*, const clap_event_header_t*)
{
    return true;
}

int64_t CLAP_ABI writeState(const clap_ostream_t* stream, const void* buffer, uint64_t size)
{
    auto* const block = static_cast<juce::MemoryBlock*>(stream->ctx);
    block->append(buffer, static_cast<std::size_t>(size));
    return static_cast<int64_t>(size);
}

int64_t CLAP_ABI readState(const clap_istream_t* stream, void* buffer, uint64_t size)
{
    auto* const reader = static_cast<StateReader*>(stream->ctx);
    const std::size_t remaining = reader->size - reader->offset;
    const std::size_t count =
        static_cast<std::size_t>(std::min<uint64_t>(size, static_cast<uint64_t>(remaining)));
    if (count > 0)
    {
        std::memcpy(buffer, reader->data + reader->offset, count);
        reader->offset += count;
    }
    return static_cast<int64_t>(count);
}

const void* CLAP_ABI hostGetExtension(const clap_host_t*, const char*)
{
    return nullptr;
}

void CLAP_ABI hostRequestRestart(const clap_host_t*)
{
}

void CLAP_ABI hostRequestProcess(const clap_host_t*)
{
}

void CLAP_ABI hostRequestCallback(const clap_host_t*)
{
}

} // namespace

class Instance
{
public:
    Instance() = default;

    ~Instance()
    {
        close();
    }

    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;

    bool open(const juce::File& file, juce::String& error)
    {
        close();
        if (!m_library.open(file.getFullPathName()))
        {
            error = "cannot open " + file.getFullPathName();
            return false;
        }

        auto* const entry =
            static_cast<const clap_plugin_entry_t*>(m_library.getFunction("clap_entry"));
        if (entry == nullptr || !clap_version_is_compatible(entry->clap_version))
        {
            error = "clap_entry is missing or incompatible";
            close();
            return false;
        }

        m_entry = entry;
        const juce::String path = file.getFullPathName();
        if (!m_entry->init(path.toRawUTF8()))
        {
            error = "clap_entry.init() returned false";
            close();
            return false;
        }
        m_entryInitialised = true;

        const auto* const factory = static_cast<const clap_plugin_factory_t*>(
            m_entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
        if (factory == nullptr || factory->get_plugin_count(factory) != 1)
        {
            error = "CLAP factory is missing or does not hold exactly one plugin";
            close();
            return false;
        }

        m_descriptor = factory->get_plugin_descriptor(factory, 0);
        if (m_descriptor == nullptr || m_descriptor->id == nullptr ||
            m_descriptor->name == nullptr)
        {
            error = "CLAP descriptor is incomplete";
            close();
            return false;
        }

        m_host = {};
        m_host.clap_version = CLAP_VERSION;
        m_host.host_data = this;
        m_host.name = "MorphFXHostCheck";
        m_host.vendor = "MorphFX";
        m_host.url = "";
        m_host.version = "1.0.0";
        m_host.get_extension = &hostGetExtension;
        m_host.request_restart = &hostRequestRestart;
        m_host.request_process = &hostRequestProcess;
        m_host.request_callback = &hostRequestCallback;

        m_plugin = factory->create_plugin(factory, &m_host, m_descriptor->id);
        if (m_plugin == nullptr || !m_plugin->init(m_plugin))
        {
            error = "CLAP plugin creation or init failed";
            close();
            return false;
        }

        m_audioPorts = static_cast<const clap_plugin_audio_ports_t*>(
            m_plugin->get_extension(m_plugin, CLAP_EXT_AUDIO_PORTS));
        m_state = static_cast<const clap_plugin_state_t*>(
            m_plugin->get_extension(m_plugin, CLAP_EXT_STATE));
        m_params = static_cast<const clap_plugin_params_t*>(
            m_plugin->get_extension(m_plugin, CLAP_EXT_PARAMS));
        if (m_audioPorts == nullptr || m_state == nullptr)
        {
            error = "CLAP plugin lacks audio-ports or state";
            close();
            return false;
        }

        const auto readPorts = [this, &error](bool isInput, std::vector<uint32_t>& channels) {
            channels.clear();
            const uint32_t count = m_audioPorts->count(m_plugin, isInput);
            for (uint32_t index = 0; index < count; ++index)
            {
                clap_audio_port_info_t info{};
                if (!m_audioPorts->get(m_plugin, index, isInput, &info) ||
                    info.channel_count == 0)
                {
                    error = "CLAP audio port query failed";
                    return false;
                }
                channels.push_back(info.channel_count);
            }
            return !channels.empty();
        };

        if (!readPorts(true, m_inputChannels) || !readPorts(false, m_outputChannels))
        {
            if (error.isEmpty())
            {
                error = "CLAP plugin has no audio ports";
            }
            close();
            return false;
        }
        if (m_inputChannels[0] != 2 || m_outputChannels[0] != 2)
        {
            error = "CLAP main ports are not stereo";
            close();
            return false;
        }
        return true;
    }

    void close()
    {
        if (m_plugin != nullptr)
        {
            if (m_started)
            {
                m_plugin->stop_processing(m_plugin);
                m_started = false;
            }
            if (m_active)
            {
                m_plugin->deactivate(m_plugin);
                m_active = false;
            }
            m_plugin->destroy(m_plugin);
            m_plugin = nullptr;
        }
        if (m_entryInitialised && m_entry != nullptr)
        {
            m_entry->deinit();
            m_entryInitialised = false;
        }
        m_entry = nullptr;
        m_descriptor = nullptr;
        m_audioPorts = nullptr;
        m_state = nullptr;
        m_params = nullptr;
        m_library.close();
    }

    const clap_plugin_descriptor_t* descriptor() const
    {
        return m_descriptor;
    }

    bool hasFeature(const char* feature) const
    {
        if (m_descriptor == nullptr || m_descriptor->features == nullptr)
        {
            return false;
        }
        for (const char* const* entry = m_descriptor->features; *entry != nullptr; ++entry)
        {
            if (std::strcmp(*entry, feature) == 0)
            {
                return true;
            }
        }
        return false;
    }

    uint32_t parameterCount() const
    {
        if (m_params == nullptr || m_params->count == nullptr)
        {
            return 0;
        }
        return m_params->count(m_plugin);
    }

    bool parameterInfo(uint32_t index, clap_param_info_t& info) const
    {
        if (m_params == nullptr || m_params->get_info == nullptr)
        {
            return false;
        }
        return m_params->get_info(m_plugin, index, &info);
    }

    bool parameterValue(clap_id id, double& value) const
    {
        if (m_params == nullptr || m_params->get_value == nullptr)
        {
            return false;
        }
        return m_params->get_value(m_plugin, id, &value);
    }

    bool parameterText(clap_id id, double value, juce::String& text) const
    {
        if (m_params == nullptr || m_params->value_to_text == nullptr)
        {
            return false;
        }
        char buffer[128] = {};
        if (!m_params->value_to_text(m_plugin, id, value, buffer, sizeof(buffer)))
        {
            return false;
        }
        text = juce::String(buffer);
        return true;
    }

    bool saveState(juce::MemoryBlock& state)
    {
        if (m_state == nullptr)
        {
            return false;
        }
        state.reset();
        clap_ostream_t stream{};
        stream.ctx = &state;
        stream.write = &writeState;
        return m_state->save(m_plugin, &stream);
    }

    bool loadState(const juce::MemoryBlock& state)
    {
        if (m_state == nullptr || state.getSize() == 0)
        {
            return false;
        }
        StateReader reader{static_cast<const char*>(state.getData()), state.getSize(), 0};
        clap_istream_t stream{};
        stream.ctx = &reader;
        stream.read = &readState;
        return m_state->load(m_plugin, &stream);
    }

    bool activate(double sampleRate, uint32_t blockSize)
    {
        if (m_plugin == nullptr || m_active)
        {
            return false;
        }
        if (!m_plugin->activate(m_plugin, sampleRate, 1, blockSize))
        {
            return false;
        }
        m_active = true;
        if (!m_plugin->start_processing(m_plugin))
        {
            m_plugin->deactivate(m_plugin);
            m_active = false;
            return false;
        }
        m_started = true;
        m_steadyTime = 0;
        return true;
    }

    bool renderBlock(const juce::AudioBuffer<float>& input, juce::AudioBuffer<float>& output)
    {
        if (m_plugin == nullptr || !m_started || input.getNumChannels() != 2 ||
            input.getNumSamples() <= 0)
        {
            return false;
        }
        const auto frames = static_cast<uint32_t>(input.getNumSamples());

        std::vector<std::vector<float>> inputStorage(m_inputChannels.size());
        std::vector<std::vector<float*>> inputPointers(m_inputChannels.size());
        std::vector<clap_audio_buffer_t> inputBuffers(m_inputChannels.size());
        for (std::size_t port = 0; port < m_inputChannels.size(); ++port)
        {
            const uint32_t channels = m_inputChannels[port];
            inputStorage[port].assign(static_cast<std::size_t>(channels) * frames, 0.0f);
            inputPointers[port].resize(channels);
            for (uint32_t channel = 0; channel < channels; ++channel)
            {
                inputPointers[port][channel] =
                    inputStorage[port].data() + static_cast<std::size_t>(channel) * frames;
            }
            inputBuffers[port].data32 = inputPointers[port].data();
            inputBuffers[port].channel_count = channels;
            inputBuffers[port].latency = 0;
            inputBuffers[port].constant_mask = 0;
        }
        for (uint32_t channel = 0; channel < 2; ++channel)
        {
            std::copy_n(input.getReadPointer(static_cast<int>(channel)), frames,
                        inputPointers[0][channel]);
        }

        std::vector<std::vector<float>> outputStorage(m_outputChannels.size());
        std::vector<std::vector<float*>> outputPointers(m_outputChannels.size());
        std::vector<clap_audio_buffer_t> outputBuffers(m_outputChannels.size());
        for (std::size_t port = 0; port < m_outputChannels.size(); ++port)
        {
            const uint32_t channels = m_outputChannels[port];
            outputStorage[port].assign(static_cast<std::size_t>(channels) * frames, 0.0f);
            outputPointers[port].resize(channels);
            for (uint32_t channel = 0; channel < channels; ++channel)
            {
                outputPointers[port][channel] =
                    outputStorage[port].data() + static_cast<std::size_t>(channel) * frames;
            }
            outputBuffers[port].data32 = outputPointers[port].data();
            outputBuffers[port].channel_count = channels;
            outputBuffers[port].latency = 0;
            outputBuffers[port].constant_mask = 0;
        }

        clap_input_events_t inEvents{};
        inEvents.ctx = nullptr;
        inEvents.size = &emptyEventCount;
        inEvents.get = &emptyEventAt;
        clap_output_events_t outEvents{};
        outEvents.ctx = nullptr;
        outEvents.try_push = &discardEvent;

        clap_process_t process{};
        process.steady_time = m_steadyTime;
        process.frames_count = frames;
        process.transport = nullptr;
        process.audio_inputs = inputBuffers.data();
        process.audio_outputs = outputBuffers.data();
        process.audio_inputs_count = static_cast<uint32_t>(inputBuffers.size());
        process.audio_outputs_count = static_cast<uint32_t>(outputBuffers.size());
        process.in_events = &inEvents;
        process.out_events = &outEvents;

        if (m_plugin->process(m_plugin, &process) == CLAP_PROCESS_ERROR)
        {
            return false;
        }
        m_steadyTime += frames;

        output.setSize(2, static_cast<int>(frames), false, false, true);
        for (uint32_t channel = 0; channel < 2; ++channel)
        {
            std::copy_n(outputPointers[0][channel], frames,
                        output.getWritePointer(static_cast<int>(channel)));
        }
        return true;
    }

private:
    juce::DynamicLibrary m_library;
    const clap_plugin_entry_t* m_entry = nullptr;
    const clap_plugin_descriptor_t* m_descriptor = nullptr;
    const clap_plugin_t* m_plugin = nullptr;
    const clap_plugin_audio_ports_t* m_audioPorts = nullptr;
    const clap_plugin_state_t* m_state = nullptr;
    const clap_plugin_params_t* m_params = nullptr;
    clap_host_t m_host{};
    std::vector<uint32_t> m_inputChannels;
    std::vector<uint32_t> m_outputChannels;
    bool m_entryInitialised = false;
    bool m_active = false;
    bool m_started = false;
    int64_t m_steadyTime = 0;
};

} // namespace MorphFXClap
