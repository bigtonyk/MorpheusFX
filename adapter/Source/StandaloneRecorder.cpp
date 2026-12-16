#include "StandaloneRecorder.h"

#include <cmath>

#if JUCE_WINDOWS
 #include <windows.h>
#else
 #include <cerrno>
 #include <fcntl.h>
 #include <unistd.h>
#endif

namespace StandaloneRecorder {

namespace {

enum class CreateResult { created, exists, failed };

/// Create `file` only when it does not exist yet, in one operating-system call, so two
/// instances asking for the same name cannot both get it.
CreateResult createNewFile(const juce::File& file)
{
   #if JUCE_WINDOWS
    const auto path = file.getFullPathName();
    const HANDLE handle = CreateFileW(path.toWideCharPointer(), GENERIC_WRITE, 0, nullptr,
                                      CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle != INVALID_HANDLE_VALUE)
    {
        CloseHandle(handle);
        return CreateResult::created;
    }
    const DWORD error = GetLastError();
    return error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS ? CreateResult::exists
                                                                        : CreateResult::failed;
   #else
    const int handle = ::open(file.getFullPathName().toRawUTF8(),
                              O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (handle >= 0)
    {
        ::close(handle);
        return CreateResult::created;
    }
    return errno == EEXIST ? CreateResult::exists : CreateResult::failed;
   #endif
}

std::unique_ptr<juce::AudioFormatWriter> createWavWriter(
    std::unique_ptr<juce::OutputStream>& stream, double sampleRate, int channels)
{
    juce::WavAudioFormat format;
    const auto options = juce::AudioFormatWriterOptions{}
                             .withSampleRate(sampleRate)
                             .withNumChannels(channels)
                             .withBitsPerSample(32)
                             .withSampleFormat(
                                 juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
    return format.createWriterFor(stream, options);
}

} // namespace

juce::File defaultFolder()
{
    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
        .getChildFile("MorphFX Recordings");
}

juce::File fileForTime(const juce::File& folder, const juce::Time& time, int index)
{
    const juce::String suffix = index > 0 ? "-" + juce::String(index + 1) : juce::String();
    return folder.getChildFile("MorphFX-" + time.formatted("%Y%m%d-%H%M%S") + suffix + ".wav");
}

juce::String stopReasonText(StopReason reason)
{
    switch (reason)
    {
        case StopReason::deviceChanged:
            return "audio device format changed";
        case StopReason::deviceStopped:
            return "audio device stopped or unplugged";
        case StopReason::deviceError:
            return "audio device error";
        case StopReason::writeFailed:
            return "write failed";
        case StopReason::none:
            break;
    }
    return {};
}

Recorder::Recorder(WriterFactory writerFactory)
    : m_writerFactory(writerFactory != nullptr ? writerFactory : createWavWriter)
{
}

Recorder::~Recorder()
{
    stop();
}

bool Recorder::validateStartLocked(double sampleRate, int channels, juce::String& error)
{
    if (m_writer != nullptr)
    {
        error = "a recording is already running";
        return false;
    }
    if (! std::isfinite(sampleRate) || sampleRate <= 0.0 || channels < 1)
    {
        error = "the device has no output to record";
        return false;
    }
    return true;
}

bool Recorder::start(const juce::File& file, double sampleRate, int channels,
                     juce::String& error)
{
    const juce::ScopedLock lock(m_lock);
    if (! validateStartLocked(sampleRate, channels, error))
    {
        return false;
    }

    const juce::File parent = file.getParentDirectory();
    if (!parent.isDirectory() && !parent.createDirectory())
    {
        error = "cannot create " + parent.getFullPathName();
        return false;
    }

    const CreateResult created = createNewFile(file);
    if (created == CreateResult::exists)
    {
        error = "file already exists: " + file.getFullPathName();
        return false;
    }
    if (created == CreateResult::failed)
    {
        error = "cannot write " + file.getFullPathName();
        return false;
    }
    return openReservedFile(file, sampleRate, channels, error);
}

bool Recorder::start(const juce::File& folder, const juce::Time& time, double sampleRate,
                     int channels, juce::String& error)
{
    const juce::ScopedLock lock(m_lock);
    if (! validateStartLocked(sampleRate, channels, error))
    {
        return false;
    }
    if (!folder.isDirectory() && !folder.createDirectory())
    {
        error = "cannot create " + folder.getFullPathName();
        return false;
    }

    for (int index = 0; index < 10000; ++index)
    {
        const juce::File file = fileForTime(folder, time, index);
        const CreateResult created = createNewFile(file);
        if (created == CreateResult::created)
        {
            return openReservedFile(file, sampleRate, channels, error);
        }
        if (created == CreateResult::failed)
        {
            error = "cannot write " + file.getFullPathName();
            return false;
        }
    }

    error = "cannot find a free recording file name in " + folder.getFullPathName();
    return false;
}

bool Recorder::openReservedFile(const juce::File& file, double sampleRate, int channels,
                                juce::String& error)
{
    std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
    std::unique_ptr<juce::AudioFormatWriter> writer;
    if (stream != nullptr)
    {
        writer = m_writerFactory(stream, sampleRate, channels);
    }
    if (writer == nullptr)
    {
        stream.reset();
        file.deleteFile();
        error = "cannot write " + file.getFullPathName();
        return false;
    }

    m_writer = std::move(writer);
    m_stopReason = StopReason::none;
    m_file = file;
    m_sampleRate = sampleRate;
    m_channels = channels;
    m_framesWritten = 0;
    m_recording.store(true, std::memory_order_release);
    return true;
}

void Recorder::stop()
{
    const juce::ScopedLock lock(m_lock);
    stopLocked(StopReason::none);
}

void Recorder::fail(StopReason reason)
{
    if (reason == StopReason::none)
    {
        return;
    }
    const juce::ScopedLock lock(m_lock);
    stopLocked(reason);
}

void Recorder::stopLocked(StopReason reason)
{
    if (m_writer == nullptr)
    {
        return;
    }
    m_recording.store(false, std::memory_order_release);
    m_writer.reset();
    m_sampleRate = 0.0;
    m_channels = 0;
    m_stopReason = reason;
}

StopReason Recorder::getStopReason() const
{
    const juce::ScopedLock lock(m_lock);
    return m_stopReason;
}

bool Recorder::matchesFormat(double sampleRate, int channels) const
{
    const juce::ScopedLock lock(m_lock);
    if (m_writer == nullptr)
    {
        return true;
    }
    return std::abs(sampleRate - m_sampleRate) < 0.5 && channels == m_channels;
}

juce::int64 Recorder::getFramesWritten() const
{
    const juce::ScopedLock lock(m_lock);
    return m_framesWritten;
}

void Recorder::write(const float* const* channels, int numChannels, int numSamples)
{
    if (!m_recording.load(std::memory_order_acquire))
    {
        return;
    }
    const juce::ScopedLock lock(m_lock);
    if (m_writer == nullptr || channels == nullptr || numSamples <= 0)
    {
        return;
    }
    if (numChannels != m_channels)
    {
        stopLocked(StopReason::deviceChanged);
        return;
    }
    for (int channel = 0; channel < m_channels; ++channel)
    {
        if (channels[channel] == nullptr)
        {
            stopLocked(StopReason::writeFailed);
            return;
        }
    }
    if (!m_writer->writeFromFloatArrays(channels, m_channels, numSamples))
    {
        stopLocked(StopReason::writeFailed);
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
    if (device == nullptr)
    {
        m_recorder.fail(StopReason::deviceStopped);
        return;
    }
    const double rate = device->getCurrentSampleRate();
    const int channels = device->getActiveOutputChannels().countNumberOfSetBits();
    if (!m_recorder.matchesFormat(rate, channels))
    {
        m_recorder.fail(StopReason::deviceChanged);
    }
}

void OutputTap::audioDeviceStopped()
{
    m_next.audioDeviceStopped();
    m_recorder.fail(StopReason::deviceStopped);
}

void OutputTap::audioDeviceError(const juce::String& errorMessage)
{
    m_next.audioDeviceError(errorMessage);
    m_recorder.fail(StopReason::deviceError);
}

} // namespace StandaloneRecorder
