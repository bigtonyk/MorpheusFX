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

#include <array>
#include <cmath>
#include <cstdio>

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
    std::printf("RESULT state=%s processed=%s latency=%s compare=%s\n",
                stateApplied ? "ok" : "FAILED", processed ? "ok" : "FAILED",
                latency == 0 ? "ok" : "FAILED", within ? "ok" : "FAILED");

    const bool ok = stateApplied && processed && latency == 0 && within;
    return ok ? 0 : 1;
}
