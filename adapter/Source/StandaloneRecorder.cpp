#include "StandaloneRecorder.h"

namespace StandaloneRecorder {

juce::File defaultFolder()
{
    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
        .getChildFile("MorphFX Recordings");
}

juce::File fileForTime(const juce::File& folder, const juce::Time& time)
{
    return folder.getChildFile("MorphFX-" + time.formatted("%Y%m%d-%H%M%S") + ".wav");
}

Recorder::~Recorder()
{
    stop();
}

bool Recorder::start(const juce::File& file, double sampleRate, int channels,
                     juce::String& error)
{
    const juce::ScopedLock lock(m_lock);
    if (m_writer != nullptr)
    {
        error = "a recording is already running";
        return false;
    }
    if (sampleRate <= 0.0 || channels < 1)
    {
        error = "the device has no output to record";
        return false;
    }

    const juce::File parent = file.getParentDirectory();
    if (!parent.isDirectory() && !parent.createDirectory())
    {
        error = "cannot create " + parent.getFullPathName();
        return false;
    }
    // File::createOutputStream() appends, so an older recording of the same name is removed.
    if (file.existsAsFile() && !file.deleteFile())
    {
        error = "cannot replace " + file.getFullPathName();
        return false;
    }

    std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
    if (stream == nullptr)
    {
        error = "cannot write " + file.getFullPathName();
        return false;
    }

    juce::WavAudioFormat format;
    const auto options = juce::AudioFormatWriterOptions{}
                             .withSampleRate(sampleRate)
                             .withNumChannels(channels)
                             .withBitsPerSample(32)
                             .withSampleFormat(
                                 juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
    std::unique_ptr<juce::AudioFormatWriter> writer = format.createWriterFor(stream, options);
    if (writer == nullptr)
    {
        error = "cannot write " + file.getFullPathName();
        return false;
    }

    m_writer = std::move(writer);
    m_file = file;
    m_channels = channels;
    m_framesWritten = 0;
    m_writeFailed = false;
    m_recording.store(true, std::memory_order_relaxed);
    return true;
}

void Recorder::stop()
{
    const juce::ScopedLock lock(m_lock);
    m_recording.store(false, std::memory_order_relaxed);
    m_writer.reset();
    m_channels = 0;
}

juce::int64 Recorder::getFramesWritten() const
{
    const juce::ScopedLock lock(m_lock);
    return m_framesWritten;
}

void Recorder::write(const float* const* channels, int numChannels, int numSamples)
{
    if (!m_recording.load(std::memory_order_relaxed))
    {
        return;
    }
    const juce::ScopedLock lock(m_lock);
    if (m_writer == nullptr || channels == nullptr || numSamples <= 0 ||
        numChannels < m_channels)
    {
        return;
    }
    if (!m_writer->writeFromFloatArrays(channels, m_channels, numSamples))
    {
        m_writeFailed = true;
        return;
    }
    m_framesWritten += numSamples;
}

OutputTap::OutputTap(juce::AudioIODeviceCallback& next, Recorder& recorder)
    : m_next(next), m_recorder(recorder)
{
}

void OutputTap::audioDeviceIOCallbackWithContext(
    const float* const* inputChannelData, int numInputChannels, float* const* outputChannelData,
    int numOutputChannels, int numSamples, const juce::AudioIODeviceCallbackContext& context)
{
    m_next.audioDeviceIOCallbackWithContext(inputChannelData, numInputChannels, outputChannelData,
                                            numOutputChannels, numSamples, context);
    // The player has written the processed frame into outputChannelData by now.
    m_recorder.write(outputChannelData, numOutputChannels, numSamples);
}

void OutputTap::audioDeviceAboutToStart(juce::AudioIODevice* device)
{
    m_next.audioDeviceAboutToStart(device);
}

void OutputTap::audioDeviceStopped()
{
    m_next.audioDeviceStopped();
}

void OutputTap::audioDeviceError(const juce::String& errorMessage)
{
    m_next.audioDeviceError(errorMessage);
}

} // namespace StandaloneRecorder
