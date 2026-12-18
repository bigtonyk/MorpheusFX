#pragma once

// Helpers the console checks and the listening rig share, so each is written once: loading the
// built plugin the way a host does, reading and writing float WAV files, and the peak and RMS
// comparison both render checks measure against. Nothing here decides what a check checks: the
// conditions and the printed messages stay with the caller.

#include <juce_audio_formats/juce_audio_formats.h>

// The shifter comparison links no plugin host, so the plugin helpers are compiled only where
// the target links that module - a console target either has juce_audio_processors or it does
// not.
#if defined(JUCE_MODULE_AVAILABLE_juce_audio_processors)
#include <juce_audio_processors/juce_audio_processors.h>
#endif

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

namespace MorphFXChecks {

#if defined(JUCE_MODULE_AVAILABLE_juce_audio_processors)

/// Load the first plugin type in `bundle` from the formats the caller registered, ready to
/// prepare at the given rate and block size. Synchronous: a console check has no event loop
/// work to interleave with the load, so the instance is ready when this returns. Nothing here
/// names a format, so the helper does not tie a check to the one this build ships.
inline std::unique_ptr<juce::AudioPluginInstance> instantiate(
    juce::AudioPluginFormatManager& formats, const juce::File& bundle, double sampleRate,
    int blockSize, juce::String& error)
{
    for (int index = 0; index < formats.getNumFormats(); ++index)
    {
        juce::OwnedArray<juce::PluginDescription> types;
        formats.getFormat(index)->findAllTypesForFile(types, bundle.getFullPathName());
        if (!types.isEmpty())
        {
            return formats.createPluginInstance(*types[0], sampleRate, blockSize, error);
        }
    }

    error = "no plugin types found in " + bundle.getFullPathName();
    return nullptr;
}

/// A hosted parameter, by id first and by name second: a host wrapper is allowed to rewrite
/// ids, and what a check reads is the value the host and the editor both see.
/// Switch on the buses a check drives: the main input and every output. The key (6.1) stays
/// off, because the wrapper reads every enabled bus's channels out of the one buffer the host
/// passes, and a check that passes the main bus alone has none to give it.
inline void enableMainBuses(juce::AudioProcessor& plugin)
{
    juce::AudioProcessor::BusesLayout layout = plugin.getBusesLayout();
    for (int i = 1; i < layout.inputBuses.size(); ++i)
    {
        layout.inputBuses.getReference(i) = juce::AudioChannelSet();
    }
    plugin.setBusesLayout(layout);
}

inline juce::AudioProcessorParameter* findParameter(juce::AudioProcessor& processor,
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

#endif

/// A WAV as read from disk: the samples taken and the file's own shape. `audio` holds at most
/// two channels and at most the caller's frame limit; `channels` and `frames` are what the file
/// has, so a caller can refuse a file it did not want without reading all of it.
struct WavData
{
    juce::AudioBuffer<float> audio;
    double sampleRate{0.0};
    int channels{0};
    juce::int64 frames{0};
};

/// Write `audio` as a 32-bit float WAV. The file is replaced rather than appended to:
/// File::createOutputStream() appends, so a second write to the same name would leave the first
/// file's samples in front of the new ones.
inline bool writeWav(const juce::File& file, const juce::AudioBuffer<float>& audio,
                     double sampleRate, juce::String& error)
{
    juce::WavAudioFormat format;
    const auto options = juce::AudioFormatWriterOptions{}
                             .withSampleRate(sampleRate)
                             .withNumChannels(audio.getNumChannels())
                             .withBitsPerSample(32)
                             .withSampleFormat(
                                 juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);

    if (file.existsAsFile() && !file.deleteFile())
    {
        error = "cannot replace " + file.getFullPathName();
        return false;
    }

    std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
    std::unique_ptr<juce::AudioFormatWriter> writer = format.createWriterFor(stream, options);
    if (writer == nullptr)
    {
        error = "cannot write " + file.getFullPathName();
        return false;
    }

    const bool written = writer->writeFromAudioSampleBuffer(audio, 0, audio.getNumSamples());
    writer.reset();  // close and flush before anyone reads the file back
    if (!written)
    {
        error = "cannot write " + file.getFullPathName();
    }
    return written;
}

/// Read a WAV through JUCE's basic formats: an integer file is converted to float, as both
/// callers already expected. Frames past `maxFrames` are not read.
inline bool readWav(const juce::File& file, WavData& data, juce::String& error,
                    juce::int64 maxFrames = std::numeric_limits<juce::int64>::max())
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr)
    {
        error = "cannot read " + file.getFullPathName();
        return false;
    }

    data.sampleRate = reader->sampleRate;
    data.channels = static_cast<int>(reader->numChannels);
    data.frames = reader->lengthInSamples;

    const auto frames = static_cast<int>(juce::jmin(
        data.frames, maxFrames, static_cast<juce::int64>(std::numeric_limits<int>::max())));
    data.audio.setSize(juce::jlimit(1, 2, data.channels), frames);
    if (!reader->read(&data.audio, 0, frames, 0, true, true))
    {
        error = "cannot read samples from " + file.getFullPathName();
        return false;
    }
    return true;
}

/// Slice 7.1's sweep law, shared by the render and standalone checks so the two move Position
/// on the same block values: one value per block, from near A on the first block to B on the
/// last. Both checks write the value through the host parameter before that block renders.
inline float sweepPositionForBlock(int blockIndex, int totalBlocks)
{
    if (totalBlocks <= 1)
    {
        return 1.0f;
    }
    return static_cast<float>(blockIndex + 1) / static_cast<float>(totalBlocks);
}

// The comparison's bounds, and the same ones `docs/Phase-5-Render-Comparison.md` states. Both
// sides render the same core, so a difference can only come from how that arithmetic was
// evaluated; a change to an algorithm is expected to land far above these. A peak and an RMS
// because a single sample and a sustained offset fail differently, and every run prints the
// figures it measured so the margin is visible rather than assumed.
inline constexpr double kPeakTolerance = 1.0e-5;  // -100 dBFS
inline constexpr double kRmsTolerance = 1.0e-6;   // -120 dBFS

/// Peak, RMS and finiteness of `audio`, or of `audio - subtract` when that is given. The
/// comparison's two metrics and a render's own level are one loop with one definition of
/// neither clamping nor normalising.
struct Levels
{
    double peak{0.0};
    double rms{0.0};
    bool finite{true};
};

inline Levels levelsOf(const juce::AudioBuffer<float>& audio,
                       const juce::AudioBuffer<float>* subtract = nullptr)
{
    Levels levels;
    double sum = 0.0;
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
    {
        const float* const samples = audio.getReadPointer(channel);
        const float* const other =
            subtract != nullptr ? subtract->getReadPointer(channel) : nullptr;
        for (int frame = 0; frame < audio.getNumSamples(); ++frame)
        {
            const double value =
                other != nullptr
                    ? static_cast<double>(samples[frame]) - static_cast<double>(other[frame])
                    : static_cast<double>(samples[frame]);
            if (!std::isfinite(value))
            {
                levels.finite = false;
            }
            levels.peak = std::max(levels.peak, std::abs(value));
            sum += value * value;
        }
    }
    const double count =
        static_cast<double>(audio.getNumSamples()) * audio.getNumChannels();
    levels.rms = count > 0.0 ? std::sqrt(sum / count) : 0.0;
    return levels;
}

} // namespace MorphFXChecks
