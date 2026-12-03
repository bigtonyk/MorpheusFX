// Renders one fixed state through the built MorphFX VST3 with one fixed input, writes the
// input, the state and the output, and can measure another renderer's output against the
// first. This is the host-free half of Phase 5 task 11: a reference render and a stated
// tolerance, so an HaloLoop render of the same state and input can be measured against it
// later, without this check assuming anything about HaloLoop's callback, buffer or threading.
//
// The state is the portable preset document (`docs/Preset-Schema.md`), so one file names the
// same sound on both sides; the input is written out as a file rather than left as a formula,
// so a candidate render cannot differ by how its input was generated. What is left is a
// candidate file: a 48 kHz stereo float render of that input, in 512-frame blocks, from a
// cleared engine. `docs/Phase-5-Render-Comparison.md` states the conditions and the tolerance;
// the constants below are the same ones.

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>

#include "Parameter.h"
#include "PluginProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <optional>

namespace {

constexpr double kSampleRate = 48000.0;
constexpr int kBlockSize = 512;
constexpr int kChannels = 2;
// A whole number of blocks: a short final block would be a different cadence, and the block
// size is part of what the comparison holds fixed.
constexpr int kBlocks = 282;
constexpr int kFrames = kBlockSize * kBlocks;  // 144384 frames, 3.008 s

// The comparison's bounds, and the same ones `docs/Phase-5-Render-Comparison.md` states. Both
// sides render the same core, so a difference can only come from how that arithmetic was
// evaluated; a change to an algorithm is expected to land far above these. A peak and an RMS
// because a single sample and a sustained offset fail differently, and every run prints the
// figures it measured so the margin is visible rather than assumed.
constexpr double kPeakTolerance = 1.0e-5;  // -100 dBFS
constexpr double kRmsTolerance = 1.0e-6;   // -120 dBFS

// The input: one impulse on both channels at frame 0, then 250 ms of sine - 1 kHz left, 1.5 kHz
// right, so a difference between the channels shows - and silence for the rest. The impulse
// and the burst reach the delays, the feedback and the filter; the silence after them lets the
// tail and the envelope's release happen inside the render.
constexpr float kImpulse = 0.5f;
constexpr int kBurstFrames = 12000;  // 250 ms
constexpr float kBurstLevel = 0.1f;
constexpr std::array<double, kChannels> kBurstHz{1000.0, 1500.0};

struct Setting
{
    MorphFX::ParameterId id;
    float a;
    float b;
};

/// The state the reference plays, in engine units. Both ends are named for every program
/// parameter so a parameter added to the surface cannot quietly sit at its default in the
/// reference; the Modern ids stay at their defaults, which is what keeps the tap, the reverb
/// and the shifter out of the signal path and the latency at zero.
constexpr std::array kSettings{
    Setting{MorphFX::ParameterId::DelayTimeAMs, 120.0f, 90.0f},
    Setting{MorphFX::ParameterId::DelayTimeBMs, 180.0f, 210.0f},
    Setting{MorphFX::ParameterId::FeedbackA, 0.45f, 0.40f},
    Setting{MorphFX::ParameterId::FeedbackB, 0.40f, 0.50f},
    Setting{MorphFX::ParameterId::CrossFeedback, 0.15f, 0.20f},
    Setting{MorphFX::ParameterId::LfoFrequencyHz, 0.30f, 0.21f},
    Setting{MorphFX::ParameterId::LfoDepthMs, 3.0f, 5.0f},
    Setting{MorphFX::ParameterId::FilterCutoffHz, 6000.0f, 3500.0f},
    Setting{MorphFX::ParameterId::FilterResonance, 1.1f, 1.4f},
    Setting{MorphFX::ParameterId::Mix, 1.0f, 1.0f},
    Setting{MorphFX::ParameterId::ModFxLevel, 1.0f, 1.0f},
    Setting{MorphFX::ParameterId::EchoFxLevel, 1.0f, 0.8f},
    Setting{MorphFX::ParameterId::Envelope, 0.6f, 0.4f},
    Setting{MorphFX::ParameterId::Lfo2FrequencyHz, 0.07f, 0.05f},
    Setting{MorphFX::ParameterId::Lfo2DepthMs, 2.0f, 0.0f},
    Setting{MorphFX::ParameterId::EnvelopeDestination, 6.0f, 6.0f},
    Setting{MorphFX::ParameterId::EnvelopeAmount, 0.35f, 0.0f},
};
static_assert(std::size(kSettings) == PluginProcessor::kProgramParameterCount,
              "every program parameter is named, so an added one cannot be left at a default");

double dbfs(double gain)
{
    return gain > 0.0 ? 20.0 * std::log10(gain) : -200.0;
}

/// Load the built VST3 the way a host does. Synchronous on purpose: this check has no editor
/// and no message loop work to interleave, so the async form the host check needs would only
/// add a callback and a wait.
std::unique_ptr<juce::AudioPluginInstance> instantiate(juce::AudioPluginFormatManager& formats,
                                                       const juce::File& bundle,
                                                       juce::String& error)
{
    juce::VST3PluginFormat vst3;
    juce::OwnedArray<juce::PluginDescription> types;
    vst3.findAllTypesForFile(types, bundle.getFullPathName());

    if (types.isEmpty())
    {
        error = "no plugin types found in " + bundle.getFullPathName();
        return nullptr;
    }
    return formats.createPluginInstance(*types[0], kSampleRate, kBlockSize, error);
}

void writeProgram(PluginProcessor& processor, MorphFX::ParameterId id, char side, float value)
{
    if (auto* parameter = processor.getValueTreeState().getParameter(
            PluginProcessor::programParameterId(id, side)))
    {
        parameter->setValueNotifyingHost(MorphFX::normaliseParameter(id, value));
    }
}

void writeMorph(PluginProcessor& processor, MorphFX::ParameterId id, float value)
{
    if (auto* parameter =
            processor.getValueTreeState().getParameter(PluginProcessor::parameterId(id)))
    {
        parameter->setValueNotifyingHost(MorphFX::normaliseParameter(id, value));
    }
}

/// @brief The state the reference plays, built by this build's own reader and writer.
///
/// The document is what a candidate applies; the bytes are what a host hands the plugin. They
/// are produced from one instance so the two describe one pair - a state assembled twice could
/// differ by a parameter's own quantisation.
struct KnownState
{
    juce::MemoryBlock bytes;
    juce::String document;
};

bool buildState(KnownState& built, juce::String& error)
{
    PluginProcessor writer;

    for (const Setting& setting : kSettings)
    {
        writeProgram(writer, setting.id, 'a', setting.a);
        writeProgram(writer, setting.id, 'b', setting.b);
    }
    // The ends differ, so the position interpolates rather than selecting one end's numbers,
    // and it is held still: this render is a fixed patch, not a timed morph.
    writeMorph(writer, MorphFX::ParameterId::MorphPosition, 0.5f);
    writeMorph(writer, MorphFX::ParameterId::MorphCurve, 0.5f);
    writeMorph(writer, MorphFX::ParameterId::MorphDurationMs, 500.0f);

    built.document = writer.presetAsJson();
    writer.getStateInformation(built.bytes);

    if (built.document.isEmpty() || built.bytes.getSize() == 0)
    {
        error = "the writer produced no state";
        return false;
    }
    return true;
}

juce::AudioBuffer<float> makeInput()
{
    juce::AudioBuffer<float> input(kChannels, kFrames);
    input.clear();

    for (int channel = 0; channel < kChannels; ++channel)
    {
        input.setSample(channel, 0, kImpulse);
        for (int frame = 0; frame < kBurstFrames; ++frame)
        {
            const double phase = 2.0 * juce::MathConstants<double>::pi * kBurstHz[channel] *
                                 static_cast<double>(frame) / kSampleRate;
            input.addSample(channel, frame, kBurstLevel * static_cast<float>(std::sin(phase)));
        }
    }
    return input;
}

/// The plugin state put inside the VST3 wrapper's envelope at <IComponent>, which is the
/// shape a host stores in a project. A hosted instance's setStateInformation() reads that
/// element, not the plugin's own document, so handing it the document alone loads nothing
/// and the render is the defaults. The envelope is the instance's own, so its other
/// attributes are the wrapper's rather than anything invented here.
juce::MemoryBlock hostEnvelope(const juce::MemoryBlock& pluginState,
                               const juce::MemoryBlock& wrapperState)
{
    const std::unique_ptr<juce::XmlElement> host = juce::AudioProcessor::getXmlFromBinary(
        wrapperState.getData(), static_cast<int>(wrapperState.getSize()));
    juce::XmlElement* const component =
        host != nullptr ? host->getChildByName("IComponent") : nullptr;
    if (component == nullptr)
    {
        return {};
    }

    // The wrapper reads the element's sub-text, which is what the plugin's own state becomes in
    // a project; the plugin's bytes are already the binary XML that sub-text encodes.
    component->deleteAllTextElements();
    component->addTextElement(pluginState.toBase64Encoding());

    juce::MemoryBlock state;
    juce::AudioProcessor::copyXmlToBinary(*host, state);
    return state;
}

struct Render
{
    juce::AudioBuffer<float> output;
    int latency{0};
};

/// Render `input` in 512-frame blocks from a cleared engine, the way a host's offline render
/// does: prepare, hand over the project state, reset, then process. `state` null leaves the
/// wrapper's own state, which is the default patch - the comparison that says the state below
/// reached the DSP. Nothing is automated and no playhead is attached, so the adapter keeps its
/// default tempo and resolves nothing.
bool renderOnce(juce::AudioPluginFormatManager& formats, const juce::File& bundle,
                const KnownState* state, const juce::AudioBuffer<float>& input, Render& render,
                juce::String& error)
{
    std::unique_ptr<juce::AudioPluginInstance> plugin = instantiate(formats, bundle, error);
    if (plugin == nullptr)
    {
        return false;
    }

    plugin->enableAllBuses();

    if (state != nullptr)
    {
        juce::MemoryBlock wrapperState;
        plugin->getStateInformation(wrapperState);
        const juce::MemoryBlock projectState = hostEnvelope(state->bytes, wrapperState);
        if (projectState.getSize() == 0)
        {
            error = "cannot build the host state envelope";
            return false;
        }
        plugin->setStateInformation(projectState.getData(),
                                    static_cast<int>(projectState.getSize()));
    }

    plugin->prepareToPlay(kSampleRate, kBlockSize);
    plugin->reset();

    render.output.setSize(kChannels, kFrames);
    render.output.clear();

    juce::MidiBuffer midi;
    for (int offset = 0; offset < kFrames; offset += kBlockSize)
    {
        const int frames = juce::jmin(kBlockSize, kFrames - offset);
        juce::AudioBuffer<float> block(render.output.getArrayOfWritePointers(), kChannels,
                                       offset, frames);
        for (int channel = 0; channel < kChannels; ++channel)
        {
            std::copy_n(input.getReadPointer(channel, offset), frames,
                        block.getWritePointer(channel));
        }
        plugin->processBlock(block, midi);
    }

    render.latency = plugin->getLatencySamples();
    plugin->releaseResources();
    return true;
}

struct Levels
{
    double peak{0.0};
    double rms{0.0};
    bool finite{true};
};

/// Peak, RMS and finiteness of `audio`, or of `audio - subtract` when that is given. The
/// comparison's two metrics and the output's own level are one loop with one definition of
/// neither clamping nor normalising.
Levels levelsOf(const juce::AudioBuffer<float>& audio,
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

bool writeFloatWav(const juce::File& file, const juce::AudioBuffer<float>& audio,
                   juce::String& error)
{
    // 32-bit float: the comparison must not be the file format's rounding.
    juce::WavAudioFormat format;
    const auto options = juce::AudioFormatWriterOptions{}
                             .withSampleRate(kSampleRate)
                             .withNumChannels(audio.getNumChannels())
                             .withBitsPerSample(32)
                             .withSampleFormat(
                                 juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);

    // createOutputStream() appends to an existing file, so a second run would leave the first
    // render's samples in front of the new ones and a candidate would be measured against the
    // old file. The file is replaced, and one that cannot be removed is a failure rather than
    // an append.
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

/// Read a candidate render. A file at another rate, of another length or without two channels
/// is a different test rather than a failing one, so each is named.
bool readCandidate(const juce::File& file, juce::AudioBuffer<float>& audio, juce::String& error)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));

    if (reader == nullptr)
    {
        error = "cannot read " + file.getFullPathName();
        return false;
    }
    if (reader->numChannels < kChannels)
    {
        error = "the candidate has " + juce::String(static_cast<int>(reader->numChannels)) +
                " channels, the reference has " + juce::String(kChannels);
        return false;
    }
    if (std::abs(reader->sampleRate - kSampleRate) > 0.5)
    {
        error = "the candidate is at " + juce::String(reader->sampleRate, 1) +
                " Hz, the reference at " + juce::String(kSampleRate, 0);
        return false;
    }
    if (reader->lengthInSamples != kFrames)
    {
        error = "the candidate has " + juce::String(reader->lengthInSamples) +
                " frames, the reference has " + juce::String(kFrames);
        return false;
    }

    audio.setSize(kChannels, kFrames);
    reader->read(&audio, 0, kFrames, 0, true, true);
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    // Unbuffered: if a check crashes, the lines before it are still worth reading.
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    const juce::ScopedJuceInitialiser_GUI juceInit;

    if (argc < 3 || argc > 4)
    {
        std::printf("usage: MorphFXRenderCheck <path to MorphFX.vst3> <output directory>"
                    " [candidate.wav]\n");
        return 2;
    }

    const juce::File bundle{juce::String::fromUTF8(argv[1])};
    if (!bundle.exists())
    {
        std::printf("bundle not found: %s\n", bundle.getFullPathName().toRawUTF8());
        return 2;
    }

    const juce::File directory{juce::String::fromUTF8(argv[2])};
    if (const juce::Result created = directory.createDirectory(); created.failed())
    {
        std::printf("cannot create %s: %s\n", directory.getFullPathName().toRawUTF8(),
                    created.getErrorMessage().toRawUTF8());
        return 2;
    }

    std::printf("render: %.0f Hz, %d-frame blocks, %d frames (%.3f s), %d channels, "
                "no MIDI, no automation, tempo at the default\n",
                kSampleRate, kBlockSize, kFrames, kFrames / kSampleRate, kChannels);
    std::printf("tolerance: peak %.1e (%.1f dBFS), rms %.1e (%.1f dBFS)\n", kPeakTolerance,
                dbfs(kPeakTolerance), kRmsTolerance, dbfs(kRmsTolerance));

    juce::String error;
    KnownState state;
    if (!buildState(state, error))
    {
        std::printf("state: %s\n", error.toRawUTF8());
        return 1;
    }
    std::printf("state: %d bytes, document %d chars\n",
                static_cast<int>(state.bytes.getSize()), state.document.length());

    // Three artefacts and one flag for the RESULT line: each failure names its own file, and
    // none of them stops the render, so one run reports everything it found.
    bool filesWritten = true;
    const juce::File stateFile = directory.getChildFile("morphfx-render-state.json");
    if (stateFile.replaceWithText(state.document))
    {
        std::printf("wrote: %s\n", stateFile.getFullPathName().toRawUTF8());
    }
    else
    {
        std::printf("cannot write %s\n", stateFile.getFullPathName().toRawUTF8());
        filesWritten = false;
    }

    const juce::AudioBuffer<float> input = makeInput();
    const juce::File inputFile = directory.getChildFile("morphfx-render-input.wav");
    if (writeFloatWav(inputFile, input, error))
    {
        std::printf("wrote: %s\n", inputFile.getFullPathName().toRawUTF8());
    }
    else
    {
        std::printf("input: %s\n", error.toRawUTF8());
        filesWritten = false;
    }

    juce::AudioPluginFormatManager formats;
    formats.addDefaultFormats();

    Render reference;
    if (!renderOnce(formats, bundle, &state, input, reference, error))
    {
        std::printf("render: %s\n", error.toRawUTF8());
        return 1;
    }

    // A second load and render: the determinism the comparison rests on, measured rather than
    // assumed. Two instances of one binary are the closest this half can come to "the same
    // state and input", so a sample that differs between them is a difference the tolerance
    // would otherwise be blamed for.
    Render repeated;
    if (!renderOnce(formats, bundle, &state, input, repeated, error))
    {
        std::printf("second render: %s\n", error.toRawUTF8());
        return 1;
    }

    // The state has to reach the DSP, not merely load: the same binary at its defaults, given
    // the same input, has to render something else. A wrapper that refused the envelope would
    // render the default patch twice and this render would still look healthy without it.
    Render defaults;
    if (!renderOnce(formats, bundle, nullptr, input, defaults, error))
    {
        std::printf("default render: %s\n", error.toRawUTF8());
        return 1;
    }

    const juce::File referenceFile = directory.getChildFile("morphfx-render-vst3.wav");
    if (writeFloatWav(referenceFile, reference.output, error))
    {
        std::printf("wrote: %s\n", referenceFile.getFullPathName().toRawUTF8());
    }
    else
    {
        std::printf("output: %s\n", error.toRawUTF8());
        filesWritten = false;
    }

    const bool deterministic =
        reference.output.getNumSamples() == repeated.output.getNumSamples() &&
        std::memcmp(reference.output.getReadPointer(0), repeated.output.getReadPointer(0),
                    static_cast<std::size_t>(kFrames) * sizeof(float)) == 0 &&
        std::memcmp(reference.output.getReadPointer(1), repeated.output.getReadPointer(1),
                    static_cast<std::size_t>(kFrames) * sizeof(float)) == 0;

    const Levels levels = levelsOf(reference.output);
    const bool processes =
        levels.finite && levels.peak > 0.0 && levelsOf(reference.output, &input).peak > 0.0;
    const Levels againstDefaults = levelsOf(reference.output, &defaults.output);
    const bool stateArrived = againstDefaults.finite && againstDefaults.peak > 0.0;

    std::printf("latency: %d samples (0 untouched), state arrived %s (peak %.6f from the"
                " defaults)\n",
                reference.latency, stateArrived ? "yes" : "no", againstDefaults.peak);
    std::printf("output: peak %.6f (%.1f dBFS), rms %.6f (%.1f dBFS)%s\n", levels.peak,
                dbfs(levels.peak), levels.rms, dbfs(levels.rms),
                processes ? "" : " MISMATCH");
    std::printf("deterministic: two loads, %s\n", deterministic ? "identical" : "DIFFERENT");

    // The candidate, when there is one: the file an HaloLoop render of the same document and
    // input becomes. Compared against the render just made, not a stored one, so a candidate
    // and a reference can never disagree about which build produced the reference. A candidate
    // that is named but cannot be read is a failure, not a skip.
    std::optional<bool> within;
    if (argc == 4)
    {
        const juce::File candidate{juce::String::fromUTF8(argv[3])};
        juce::AudioBuffer<float> audio;
        if (readCandidate(candidate, audio, error))
        {
            const Levels difference = levelsOf(reference.output, &audio);
            within = difference.finite && difference.peak <= kPeakTolerance &&
                     difference.rms <= kRmsTolerance;
            std::printf("compare: %s peak %.6f (%.1f dBFS) rms %.6f (%.1f dBFS)%s\n",
                        candidate.getFileName().toRawUTF8(), difference.peak,
                        dbfs(difference.peak), difference.rms, dbfs(difference.rms),
                        *within ? " within tolerance" : " OUTSIDE TOLERANCE");
        }
        else
        {
            std::printf("compare: %s\n", error.toRawUTF8());
            within = false;
        }
    }
    else
    {
        std::printf("compare: skipped, no candidate named\n");
    }

    const bool ok = stateArrived && deterministic && processes && reference.latency == 0 &&
                    filesWritten && within.value_or(true);
    std::printf("RESULT state=%s deterministic=%s processed=%s latency=%s files=%s"
                " compare=%s\n",
                stateArrived ? "ok" : "FAILED", deterministic ? "ok" : "FAILED",
                processes ? "ok" : "FAILED", reference.latency == 0 ? "ok" : "FAILED",
                filesWritten ? "ok" : "FAILED",
                !within.has_value() ? "skipped" : (*within ? "ok" : "FAILED"));
    return ok ? 0 : 1;
}
