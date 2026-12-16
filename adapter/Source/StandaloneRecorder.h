#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <memory>

/// @file StandaloneRecorder.h
///
/// The standalone's WAV recorder (row 37): a 32-bit float WAV of the live output. The code
/// lives apart from the window so the console check drives the same recorder and the same
/// output tap the application uses.

namespace StandaloneRecorder
{
/// @brief The folder recordings are written into: "MorphFX Recordings" in the user's
///        documents folder.
juce::File defaultFolder();

/// @brief The file name for a recording started at `time`: MorphFX-YYYYMMDD-HHMMSS.wav.
juce::File fileForTime(const juce::File& folder, const juce::Time& time);

/// @brief Writes the live output to one 32-bit float WAV file.
///
/// start() and stop() are called from the message thread; write() is called from the audio
/// callback. One lock covers the writer, so stop() closes the file only after a block in
/// flight has finished writing. A stopped recorder ignores write() without touching the file.
class Recorder
{
public:
    Recorder() = default;
    ~Recorder();

    /// @brief Open `file` as a 32-bit float WAV at `sampleRate` with `channels` channels.
    ///
    /// Refuses a second start while recording, a rate of 0 or less, or a channel count below
    /// 1. An existing file of the same name is replaced. On failure `error` says why.
    bool start(const juce::File& file, double sampleRate, int channels, juce::String& error);
    void stop();
    bool isRecording() const { return m_recording.load(std::memory_order_relaxed); }

    /// @brief The file the current or last recording wrote.
    const juce::File& getFile() const { return m_file; }

    /// @brief Frames written so far; valid after stop().
    juce::int64 getFramesWritten() const;

    /// @brief Append one block of the live output. No-op while stopped.
    void write(const float* const* channels, int numChannels, int numSamples);

private:
    juce::CriticalSection m_lock;
    std::unique_ptr<juce::AudioFormatWriter> m_writer;
    juce::File m_file;
    int m_channels{0};
    juce::int64 m_framesWritten{0};
    bool m_writeFailed{false};
    std::atomic<bool> m_recording{false};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Recorder)
};

/// @brief Passes audio to `next`, then copies the processed output into `recorder`.
///
/// This is the callback the standalone registers with its device in place of the player:
/// the player processes the frame in place, so the output read after the call is what the
/// device plays and what the file records.
class OutputTap final : public juce::AudioIODeviceCallback
{
public:
    OutputTap(juce::AudioIODeviceCallback& next, Recorder& recorder);

    void audioDeviceIOCallbackWithContext(
        const float* const* inputChannelData, int numInputChannels,
        float* const* outputChannelData, int numOutputChannels, int numSamples,
        const juce::AudioIODeviceCallbackContext& context) override;
    void audioDeviceAboutToStart(juce::AudioIODevice* device) override;
    void audioDeviceStopped() override;
    void audioDeviceError(const juce::String& errorMessage) override;

private:
    juce::AudioIODeviceCallback& m_next;
    Recorder& m_recorder;
};

} // namespace StandaloneRecorder
