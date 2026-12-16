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

/// @brief The recording file for `time` with suffix `index`: MorphFX-YYYYMMDD-HHMMSS.wav for
///        0, MorphFX-YYYYMMDD-HHMMSS-2.wav for 1, -3.wav for 2 and so on.
juce::File fileForTime(const juce::File& folder, const juce::Time& time, int index = 0);

/// @brief Why a recording stopped. `none` while it runs or after a stop the user asked for.
enum class StopReason
{
    none,
    deviceChanged, // the device reopened with a different sample rate or channel count
    deviceStopped, // the device stopped: a settings change, an unplug or the window closing
    deviceError,   // the device reported an error
    writeFailed    // the file did not take a block (for example, the disk is full)
};

/// @brief Short text for a stop reason, shown in the top strip when a take stops early.
juce::String stopReasonText(StopReason reason);

/// @brief Writes the live output to one 32-bit float WAV file.
///
/// start() and stop() are called from the message thread; write() is called from the audio
/// callback, and fail() from the device callbacks. One lock covers the writer, so a stop
/// closes the file only after a block in flight has finished writing. Any fault closes the
/// file, keeps the frames already written and ignores later blocks; getStopReason() says why.
/// A new recording never deletes or replaces an existing file.
class Recorder
{
public:
    /// @brief Makes the writer for a started recording. An empty factory uses the 32-bit
    ///        float WAV writer; the check passes one that returns nullptr to cover the
    ///        cleanup after writer creation fails.
    using WriterFactory = std::unique_ptr<juce::AudioFormatWriter> (*)(
        std::unique_ptr<juce::OutputStream>& stream, double sampleRate, int channels);

    explicit Recorder(WriterFactory writerFactory = {});
    ~Recorder();

    /// @brief Open `file` as a new 32-bit float WAV at `sampleRate` with `channels` channels.
    ///
    /// Refuses a second start while recording, a rate that is not finite or is 0 or less, a
    /// channel count below 1, or a file that already exists. The file is created exclusively,
    /// so no existing take is ever deleted or replaced. On failure `error` says why.
    bool start(const juce::File& file, double sampleRate, int channels, juce::String& error);

    /// @brief Open a new 32-bit float WAV in `folder` named for `time`.
    ///
    /// The base name is MorphFX-YYYYMMDD-HHMMSS.wav; when a take already holds it, -2.wav,
    /// -3.wav and so on are tried. Each name is reserved with an exclusive create, so two
    /// instances starting in the same second get separate files and neither replaces the
    /// other. Refuses the same bad rate, bad channel count or running start as the file form.
    bool start(const juce::File& folder, const juce::Time& time, double sampleRate, int channels,
               juce::String& error);

    void stop();

    /// @brief Stop an active recording because the device or the file failed. Ignored while
    ///        stopped; `reason` must not be none.
    void fail(StopReason reason);

    bool isRecording() const { return m_recording.load(std::memory_order_acquire); }

    /// @brief Why the current or last recording stopped: none while it runs or after a
    ///        normal stop.
    StopReason getStopReason() const;

    /// @brief True while not recording, or while recording at `sampleRate` with `channels`
    ///        channels.
    bool matchesFormat(double sampleRate, int channels) const;

    /// @brief The file the current or last recording wrote.
    const juce::File& getFile() const { return m_file; }

    /// @brief Frames written so far; valid after stop().
    juce::int64 getFramesWritten() const;

    /// @brief Append one block of the live output. No-op while stopped. A block whose channel
    ///        count no longer matches the file stops the recording with deviceChanged; a block
    ///        the file cannot take stops it with writeFailed.
    void write(const float* const* channels, int numChannels, int numSamples);

private:
    bool validateStartLocked(double sampleRate, int channels, juce::String& error);
    bool openReservedFile(const juce::File& file, double sampleRate, int channels,
                          juce::String& error);
    void stopLocked(StopReason reason);

    WriterFactory m_writerFactory{};
    juce::CriticalSection m_lock;
    std::unique_ptr<juce::AudioFormatWriter> m_writer;
    juce::File m_file;
    double m_sampleRate{0.0};
    int m_channels{0};
    juce::int64 m_framesWritten{0};
    StopReason m_stopReason{StopReason::none};
    std::atomic<bool> m_recording{false};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Recorder)
};

/// @brief Passes audio to `next`, then copies the processed output into `recorder`.
///
/// This is the callback the standalone registers with its device in place of the player:
/// the player processes the frame in place, so the output read after the call is what the
/// device plays and what the file records. A device that stops, fails or reopens with a
/// different rate or channel count ends an active recording instead of continuing it with a
/// wrong format.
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
