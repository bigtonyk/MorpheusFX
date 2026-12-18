// Renders fixed states through the built MorphFX VST3 with one fixed input, writes the input,
// the states and the outputs, and can measure another renderer's output against the first.
// The second state (2.4) is the first patch with the Modern page in use - the reverb network
// and a moving second LFO - written and rendered for the second acceptance config, so the two
// sounds a host is asked to render come from one build and one input. It is rendered again at
// 44.1 kHz (2.5), with its own input and reference, because a render at another rate is a
// different set of samples and cannot be checked against the 48 kHz reference.
//
// This is the host-free half of Phase 5 task 11: a reference render and a stated
// tolerance, so an HaloLoop render of the same state and input can be measured against it
// later, without this check assuming anything about HaloLoop's callback, buffer or threading.
//
// The state is the portable preset document (`docs/Preset-Schema.md`), so one file names the
// same sound on both sides; the input is written out as a file rather than left as a formula,
// so a candidate render cannot differ by how its input was generated. What is left is a
// candidate file: a 48 kHz stereo float render of that input, in 512-frame blocks, from a
// cleared engine. `docs/Phase-5-Render-Comparison.md` states the conditions and the tolerance;
// the constants below are the same ones. The render is also compared, sample for sample, with
// the one this check produced before the routing mode existed (4.4), so a Stereo end - the mode
// every earlier patch translates to - is measured to be the render it always was rather than
// assumed to be.

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>

#include "CheckSupport.h"
#include "Parameter.h"
#include "PluginProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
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

/// The render a Stereo end has to reproduce, sample for sample: FNV-1a 64 over the two
/// channels' floats as stored - channel 0's frames, then channel 1's, little-endian - taken
/// from the reference `docs/Phase-5-Render-Comparison.md` records. The original file was
/// written on 2026-12-03 at `f618ff2`, the tree before the routing mode existed. The figure
/// is a fingerprint of the toolchain as much as of the render: a compiler, flag or runner
/// change can move it with no behaviour change, so a mismatch is triaged in that order - a
/// toolchain change to record from the baseline tree (`f618ff2` for the original reference, or
/// the reviewed sound-change commit), or the same code rendering different samples, which is
/// the regression. An intended sound change is recorded only after review from its own commit;
/// that commit becomes the new baseline. The pin is per build configuration because Debug and
/// Release can round the same code differently; both values come from the CI toolchain.
/// Section 1 of that document states the rule.
constexpr std::uint64_t kStereoReferenceHashDebug = 0xcc2ae1e4f9d1d82eull;
constexpr std::uint64_t kStereoReferenceHashRelease = 0xf8ac70a9954237e1ull;
#if defined(NDEBUG)
constexpr std::uint64_t kStereoReferenceHash = kStereoReferenceHashRelease;
#else
constexpr std::uint64_t kStereoReferenceHash = kStereoReferenceHashDebug;
#endif

// The bounds and the metrics live in CheckSupport.h, beside the conditions this check renders
// under, so it and the standalone check cannot disagree about what matching means.
using MorphFXChecks::kPeakTolerance;
using MorphFXChecks::kRmsTolerance;
using MorphFXChecks::Levels;
using MorphFXChecks::levelsOf;

// The input: one impulse on both channels at frame 0, then 250 ms of sine - 1 kHz left, 1.5 kHz
// right, so a difference between the channels shows - and silence for the rest. The impulse
// and the burst reach the delays, the feedback and the filter; the silence after them lets the
// tail and the envelope's release happen inside the render.
constexpr float kImpulse = 0.5f;
constexpr double kBurstSeconds = 0.25;  // 250 ms of sine, at whatever rate the render runs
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
    Setting{MorphFX::ParameterId::RoutingMode, 0.0f, 0.0f},
    Setting{MorphFX::ParameterId::EndTrim, 0.0f, 0.0f},
    // 9.2's pick stays at Row, which writes no delay: the reference plays the milliseconds it
    // names rather than a division of the tempo.
    Setting{MorphFX::ParameterId::TapDivision, 0.0f, 0.0f},
    // 6a's diffusion stays at 0 - the bypass - so the reference plays the render this build made
    // before the dial existed.
    Setting{MorphFX::ParameterId::Diffusion, 0.0f, 0.0f},
    // 8a's shift stays at 0 - the bypass - so the reference plays the same render.
    Setting{MorphFX::ParameterId::LoopPitch, 0.0f, 0.0f},
    // 11a's loop colour stays at 0 - Clean and the bypass - so the reference plays the same
    // render.
    Setting{MorphFX::ParameterId::LoopColour, 0.0f, 0.0f},
};
static_assert(std::size(kSettings) == PluginProcessor::kProgramParameterCount,
              "every program parameter is named, so an added one cannot be left at a default");

/// The second acceptance patch (2.4): a Modern page in use. It is `kSettings` with the second
/// LFO moving a read by tens of milliseconds, and the reverb network's four ids added above
/// their off level, so both modules are in the signal path rather than bypassed. Only these
/// ids differ from the first patch, so the two renders differ where this one says they do.
constexpr std::array kModernSettings{
    Setting{MorphFX::ParameterId::LfoDepthMs, 8.0f, 6.0f},
    Setting{MorphFX::ParameterId::Lfo2FrequencyHz, 0.80f, 0.55f},
    Setting{MorphFX::ParameterId::Lfo2DepthMs, 35.0f, 20.0f},
    Setting{MorphFX::ParameterId::ReverbDecayS, 2.5f, 1.8f},
    Setting{MorphFX::ParameterId::ReverbDampingHz, 6000.0f, 4000.0f},
    Setting{MorphFX::ParameterId::ReverbWidth, 0.8f, 0.6f},
    Setting{MorphFX::ParameterId::ReverbLevel, 0.45f, 0.35f},
};

/// A pair control: one value the whole pair shares, written through the same host parameter a
/// controller writes rather than one end's copy.
struct PairSetting
{
    MorphFX::ParameterId id;
    float value;
};

/// The tempo patch (2.9): the sequencer steps Position and the first LFO takes its rate from
/// a division, so both mean something only when a host hands over a tempo. No playhead is
/// attached here - pluginval's fixed one records this patch's reference - so this check writes
/// the state and does not render it. The steps are not a ramp: each one lands somewhere else
/// between the ends, so a step boundary moves the delay times and a mistimed step changes the
/// samples rather than only the phase. `SequencerLengthBeats` 0.5 is 1/8, so the eight steps
/// repeat every four beats.
///
/// `LfoDivision` 3 is 1/4, one cycle a quarter note. The division is the session's, so the
/// processor publishes it every block and the morph never writes it; setting it to Rate or to
/// 2 bars moves this render, which is what pins it.
///
/// pluginval plays this patch at 120 bpm in 4/4. A host's playhead is where the tempo is
/// known, and the block reads it before it renders, so the first block already plays at the
/// host's tempo (`m_blockBpm`); the echoes still resolve on the message thread a block later,
/// which this patch does not depend on. The recording was checked ten times in a row and
/// every run read `max abs diff 0`. The binary before that read failed nine of ten runs
/// against the same reference, all nine at `max abs diff 0.233985`: the first block's tempo
/// is pinned by the samples rather than by the order a thread wakes in.
constexpr std::array kTempoSettings{
    Setting{MorphFX::ParameterId::LfoDepthMs, 12.0f, 9.0f},
    Setting{MorphFX::ParameterId::Envelope, 0.0f, 0.0f},
    Setting{MorphFX::ParameterId::EnvelopeAmount, 0.0f, 0.0f},
};
constexpr std::array kTempoControls{
    PairSetting{MorphFX::ParameterId::LfoDivision, 3.0f},
    PairSetting{MorphFX::ParameterId::SequencerOn, 1.0f},
    PairSetting{MorphFX::ParameterId::SequencerLengthBeats, 0.5f},
    PairSetting{MorphFX::ParameterId::SequencerStep1, 0.0f},
    PairSetting{MorphFX::ParameterId::SequencerStep2, 0.9f},
    PairSetting{MorphFX::ParameterId::SequencerStep3, 0.25f},
    PairSetting{MorphFX::ParameterId::SequencerStep4, 1.0f},
    PairSetting{MorphFX::ParameterId::SequencerStep5, 0.5f},
    PairSetting{MorphFX::ParameterId::SequencerStep6, 0.1f},
    PairSetting{MorphFX::ParameterId::SequencerStep7, 0.75f},
    PairSetting{MorphFX::ParameterId::SequencerStep8, 0.4f},
};

double dbfs(double gain)
{
    return gain > 0.0 ? 20.0 * std::log10(gain) : -200.0;
}

/// FNV-1a 64 over the samples as they are stored: each channel's frames in order, the bytes of
/// each float as this machine holds them. The channels are hashed one after the other rather
/// than interleaved, so the figure does not depend on how a buffer is laid out in memory.
std::uint64_t renderHash(const juce::AudioBuffer<float>& audio, int frames)
{
    constexpr std::uint64_t kOffset = 1469598103934665603ull;
    constexpr std::uint64_t kPrime = 1099511628211ull;
    std::uint64_t hash = kOffset;
    for (int channel = 0; channel < kChannels; ++channel)
    {
        const auto* const bytes = reinterpret_cast<const unsigned char*>(
            audio.getReadPointer(channel));
        for (std::size_t i = 0; i < static_cast<std::size_t>(frames) * sizeof(float); ++i)
        {
            hash ^= bytes[i];
            hash *= kPrime;
        }
    }
    return hash;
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

template <std::size_t Size, std::size_t Overrides, std::size_t Controls>
bool buildState(KnownState& built, juce::String& error,
                const std::array<Setting, Size>& settings,
                const std::array<Setting, Overrides>& overrides,
                const std::array<PairSetting, Controls>& controls)
{
    PluginProcessor writer;

    for (const Setting& setting : settings)
    {
        writeProgram(writer, setting.id, 'a', setting.a);
        writeProgram(writer, setting.id, 'b', setting.b);
    }
    // Written after the program values, so an override of a program id - the second LFO's
    // rate and depth - replaces the value the first list set, and a Modern id joins the patch
    // that list cannot name.
    for (const Setting& setting : overrides)
    {
        writeProgram(writer, setting.id, 'a', setting.a);
        writeProgram(writer, setting.id, 'b', setting.b);
    }
    // Pair controls last: a choice or a switch has one value, and writing it is what a host's
    // automation lane or the window's own control does.
    for (const PairSetting& control : controls)
    {
        writeMorph(writer, control.id, control.value);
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

juce::AudioBuffer<float> makeInput(double sampleRate, int frames)
{
    juce::AudioBuffer<float> input(kChannels, frames);
    input.clear();

    // The burst is a length in time and its two tones are frequencies, so both follow the
    // rate: the same second of input reaches a patch prepared at another rate.
    const int burstFrames = juce::jmin(
        frames, static_cast<int>(std::lround(kBurstSeconds * sampleRate)));
    for (int channel = 0; channel < kChannels; ++channel)
    {
        input.setSample(channel, 0, kImpulse);
        for (int frame = 0; frame < burstFrames; ++frame)
        {
            const double phase = 2.0 * juce::MathConstants<double>::pi * kBurstHz[channel] *
                                 static_cast<double>(frame) / sampleRate;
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

/// The project state a host stores for `state`, built without a render: an instance is created,
/// asked for its wrapper state, and the plugin's bytes go inside it. pluginval's `state.file`
/// must hold this envelope, not the plugin's own document, because a hosted instance reads the
/// wrapper's element and loads nothing from the document alone.
bool projectStateFor(juce::AudioPluginFormatManager& formats, const juce::File& bundle,
                     const KnownState& state, juce::MemoryBlock& projectState,
                     juce::String& error)
{
    std::unique_ptr<juce::AudioPluginInstance> plugin =
        MorphFXChecks::instantiate(formats, bundle, kSampleRate, kBlockSize, error);
    if (plugin == nullptr)
    {
        return false;
    }
    juce::MemoryBlock wrapperState;
    plugin->getStateInformation(wrapperState);
    projectState = hostEnvelope(state.bytes, wrapperState);
    if (projectState.getSize() == 0)
    {
        error = "cannot build the host state envelope";
        return false;
    }
    return true;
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
/// default tempo and resolves nothing. `sampleRate` and `frames` are the caller's, because a
/// patch is a length in time: the reference is 48 kHz, and the other rates are the same
/// number of seconds sampled differently. With `sweep`, Morph Position moves one value per
/// block toward B (slice 7.1), the automation the standalone check repeats on its path.
bool renderOnce(juce::AudioPluginFormatManager& formats, const juce::File& bundle,
                const KnownState* state, const juce::AudioBuffer<float>& input,
                double sampleRate, int frames, Render& render, juce::String& error,
                juce::MemoryBlock* appliedState = nullptr, bool sweep = false)
{
    std::unique_ptr<juce::AudioPluginInstance> plugin =
        MorphFXChecks::instantiate(formats, bundle, sampleRate, kBlockSize, error);
    if (plugin == nullptr)
    {
        return false;
    }

    MorphFXChecks::enableMainBuses(*plugin);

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
        if (appliedState != nullptr)
        {
            *appliedState = projectState;
        }
    }

    plugin->prepareToPlay(sampleRate, kBlockSize);
    plugin->reset();

    render.output.setSize(kChannels, frames);
    render.output.clear();

    juce::AudioProcessorParameter* position = nullptr;
    const int totalBlocks = frames / kBlockSize;
    if (sweep)
    {
        position = MorphFXChecks::findParameter(
            *plugin, PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition),
            PluginProcessor::parameterName(MorphFX::ParameterId::MorphPosition));
        if (position == nullptr)
        {
            error = "the hosted plugin has no Morph Position parameter for the sweep";
            plugin->releaseResources();
            return false;
        }
    }

    juce::MidiBuffer midi;
    int blockIndex = 0;
    for (int offset = 0; offset < frames; offset += kBlockSize, ++blockIndex)
    {
        const int blockFrames = juce::jmin(kBlockSize, frames - offset);
        if (position != nullptr)
        {
            position->setValueNotifyingHost(MorphFX::normaliseParameter(
                MorphFX::ParameterId::MorphPosition,
                MorphFXChecks::sweepPositionForBlock(blockIndex, totalBlocks)));
        }
        juce::AudioBuffer<float> block(render.output.getArrayOfWritePointers(), kChannels,
                                       offset, blockFrames);
        for (int channel = 0; channel < kChannels; ++channel)
        {
            std::copy_n(input.getReadPointer(channel, offset), blockFrames,
                        block.getWritePointer(channel));
        }
        plugin->processBlock(block, midi);
    }

    render.latency = plugin->getLatencySamples();
    plugin->releaseResources();
    return true;
}

/// Read a candidate render. A file at another rate, of another length or without two channels
/// is a different test rather than a failing one, so each is named.
bool readCandidate(const juce::File& file, juce::AudioBuffer<float>& audio, juce::String& error)
{
    MorphFXChecks::WavData data;
    if (!MorphFXChecks::readWav(file, data, error, kFrames))
    {
        return false;
    }
    if (data.audio.getNumChannels() < kChannels)
    {
        error = "the candidate has " + juce::String(data.channels) +
                " channels, the reference has " + juce::String(kChannels);
        return false;
    }
    if (std::abs(data.sampleRate - kSampleRate) > 0.5)
    {
        error = "the candidate is at " + juce::String(data.sampleRate, 1) +
                " Hz, the reference at " + juce::String(kSampleRate, 0);
        return false;
    }
    if (data.frames != kFrames)
    {
        error = "the candidate has " + juce::String(data.frames) +
                " frames, the reference has " + juce::String(kFrames);
        return false;
    }

    audio = std::move(data.audio);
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
    if (!buildState(state, error, kSettings, std::array<Setting, 0>{},
                    std::array<PairSetting, 0>{}))
    {
        std::printf("state: %s\n", error.toRawUTF8());
        return 1;
    }
    std::printf("state: %d bytes, document %d chars\n",
                static_cast<int>(state.bytes.getSize()), state.document.length());

    KnownState modernState;
    if (!buildState(modernState, error, kSettings, kModernSettings,
                    std::array<PairSetting, 0>{}))
    {
        std::printf("modern state: %s\n", error.toRawUTF8());
        return 1;
    }
    std::printf("modern state: %d bytes, document %d chars\n",
                static_cast<int>(modernState.bytes.getSize()),
                modernState.document.length());

    KnownState tempoState;
    if (!buildState(tempoState, error, kSettings, kTempoSettings, kTempoControls))
    {
        std::printf("tempo state: %s\n", error.toRawUTF8());
        return 1;
    }
    std::printf("tempo state: %d bytes, document %d chars\n",
                static_cast<int>(tempoState.bytes.getSize()), tempoState.document.length());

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

    const juce::AudioBuffer<float> input = makeInput(kSampleRate, kFrames);
    const juce::File inputFile = directory.getChildFile("morphfx-render-input.wav");
    if (MorphFXChecks::writeWav(inputFile, input, kSampleRate, error))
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

    // The acceptance test (2.3) hands a third-party host this same state and input, so the
    // exact blob the render applies is written beside them: one file, not a second assembly of
    // the same patch, and a reader can see both checks play it.
    juce::MemoryBlock projectState;
    Render reference;
    if (!renderOnce(formats, bundle, &state, input, kSampleRate, kFrames, reference, error,
                    &projectState))
    {
        std::printf("render: %s\n", error.toRawUTF8());
        return 1;
    }

    const juce::File projectStateFile =
        directory.getChildFile("morphfx-render-vst3-state.bin");
    if (projectState.getSize() > 0 &&
        projectStateFile.replaceWithData(projectState.getData(), projectState.getSize()))
    {
        std::printf("wrote: %s\n", projectStateFile.getFullPathName().toRawUTF8());
    }
    else
    {
        std::printf("cannot write %s\n", projectStateFile.getFullPathName().toRawUTF8());
        filesWritten = false;
    }

    // A second load and render: the determinism the comparison rests on, measured rather than
    // assumed. Two instances of one binary are the closest this half can come to "the same
    // state and input", so a sample that differs between them is a difference the tolerance
    // would otherwise be blamed for.
    Render repeated;
    if (!renderOnce(formats, bundle, &state, input, kSampleRate, kFrames, repeated, error))
    {
        std::printf("second render: %s\n", error.toRawUTF8());
        return 1;
    }

    // The state has to reach the DSP, not merely load: the same binary at its defaults, given
    // the same input, has to render something else. A wrapper that refused the envelope would
    // render the default patch twice and this render would still look healthy without it.
    Render defaults;
    if (!renderOnce(formats, bundle, nullptr, input, kSampleRate, kFrames, defaults, error))
    {
        std::printf("default render: %s\n", error.toRawUTF8());
        return 1;
    }

    const juce::File referenceFile = directory.getChildFile("morphfx-render-vst3.wav");
    if (MorphFXChecks::writeWav(referenceFile, reference.output, kSampleRate, error))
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

    // The routing mode (4.4) is the one change to the return path, and Stereo is the setting it
    // claims leaves every earlier patch alone. That claim is measured here: the samples are the
    // ones the check rendered on 2026-12-03, before the mode existed.
    const std::uint64_t hash = renderHash(reference.output, kFrames);
    const bool referenceMatches = hash == kStereoReferenceHash;
    std::printf("reference: %016llx %s (the render before the routing mode existed)\n",
                static_cast<unsigned long long>(hash),
                referenceMatches ? "bit-identical" : "MISMATCH");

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

    // 7.1: a sweep render. The fixed reference holds Position at 0.5; this render moves it one
    // value per block toward B, so the standalone path is compared with a morph that travels
    // rather than with one sound. Both checks apply the same law from CheckSupport.h.
    bool sweepOk = true;
    {
        Render sweep;
        Render sweepRepeated;
        if (!renderOnce(formats, bundle, &state, input, kSampleRate, kFrames, sweep, error,
                        nullptr, true) ||
            !renderOnce(formats, bundle, &state, input, kSampleRate, kFrames, sweepRepeated,
                        error, nullptr, true))
        {
            std::printf("sweep render: %s\n", error.toRawUTF8());
            sweepOk = false;
        }
        else
        {
            const juce::File sweepFile = directory.getChildFile("morphfx-render-sweep.wav");
            if (MorphFXChecks::writeWav(sweepFile, sweep.output, kSampleRate, error))
            {
                std::printf("wrote: %s\n", sweepFile.getFullPathName().toRawUTF8());
            }
            else
            {
                std::printf("sweep output: %s\n", error.toRawUTF8());
                filesWritten = false;
                sweepOk = false;
            }

            const bool sweepDeterministic =
                sweep.output.getNumSamples() == sweepRepeated.output.getNumSamples() &&
                std::memcmp(sweep.output.getReadPointer(0),
                            sweepRepeated.output.getReadPointer(0),
                            static_cast<std::size_t>(kFrames) * sizeof(float)) == 0 &&
                std::memcmp(sweep.output.getReadPointer(1),
                            sweepRepeated.output.getReadPointer(1),
                            static_cast<std::size_t>(kFrames) * sizeof(float)) == 0;
            const Levels sweepLevels = levelsOf(sweep.output);
            const Levels fromFixed = levelsOf(reference.output, &sweep.output);
            const bool sweepAudible = sweepLevels.finite && sweepLevels.peak > 0.0;
            const bool sweepDiffers = fromFixed.finite && fromFixed.peak > 0.0;
            sweepOk = sweepOk && sweepDeterministic && sweepAudible && sweepDiffers &&
                      sweep.latency == 0;
            std::printf("sweep: peak %.6f (%.1f dBFS), rms %.6f (%.1f dBFS), two loads %s,"
                        " differs from the fixed render by peak %.6f, latency %d%s\n",
                        sweepLevels.peak, dbfs(sweepLevels.peak), sweepLevels.rms,
                        dbfs(sweepLevels.rms),
                        sweepDeterministic ? "identical" : "DIFFERENT", fromFixed.peak,
                        sweep.latency, sweepOk ? "" : " MISMATCH");
        }
    }

    // The rate is a condition the reference fixes at 48 kHz, and the engine sizes its delay
    // lines, module memory and LFO periods from the rate a host prepares it with. The same
    // state and the same input, as a length in time and in whole 512-frame blocks, are
    // therefore rendered at two more rates. What each has to show is that the plugin processes
    // at that rate, that two loads agree, that no latency appears, and that the level stays
    // within a band of the 48 kHz render's: a delay whose read pointer or buffer length
    // ignored the rate moves the level or the timing far wider than the band, and a rate the
    // adapter dropped renders silence. The patch's own timing - echo times and the 500 ms glide
    // in milliseconds - is pinned, so the levels should agree closely; the band is wide enough
    // for the bandwidth a different rate does carry and narrow enough to fail the above.
    struct RateCase
    {
        double rate;
        int blocks;
    };
    // 3.008 s at each rate in whole blocks, which is the span the 48 kHz reference covers.
    constexpr RateCase kRates[] = {{44100.0, 259}, {96000.0, 564}};
    constexpr double kRateLevelBand = 0.25;  // peak and rms within 25% of the reference's
    bool ratesMatch = true;
    for (const RateCase& test : kRates)
    {
        const int rateFrames = test.blocks * kBlockSize;
        const juce::AudioBuffer<float> rateInput = makeInput(test.rate, rateFrames);
        Render first;
        Render second;
        juce::String rateError;
        if (!renderOnce(formats, bundle, &state, rateInput, test.rate, rateFrames, first,
                        rateError) ||
            !renderOnce(formats, bundle, &state, rateInput, test.rate, rateFrames, second,
                        rateError))
        {
            std::printf("rate %.0f: %s\n", test.rate, rateError.toRawUTF8());
            ratesMatch = false;
            continue;
        }

        bool identical = true;
        for (int channel = 0; channel < kChannels && identical; ++channel)
        {
            identical = std::memcmp(first.output.getReadPointer(channel),
                                    second.output.getReadPointer(channel),
                                    static_cast<std::size_t>(rateFrames) * sizeof(float)) == 0;
        }
        const Levels atRate = levelsOf(first.output);
        const double peakRatio = levels.peak > 0.0 ? atRate.peak / levels.peak : 0.0;
        const double rmsRatio = levels.rms > 0.0 ? atRate.rms / levels.rms : 0.0;
        const bool withinBand = std::abs(peakRatio - 1.0) <= kRateLevelBand &&
                                std::abs(rmsRatio - 1.0) <= kRateLevelBand;
        const bool audible = atRate.finite && atRate.peak > 0.0;
        const bool thisRateOk =
            identical && audible && withinBand && first.latency == 0;
        std::printf("rate %.0f: peak %.6f (%.2fx), rms %.6f (%.2fx), two loads %s, latency"
                    " %d%s\n",
                    test.rate, atRate.peak, peakRatio, atRate.rms, rmsRatio,
                    identical ? "identical" : "DIFFERENT", first.latency,
                    thisRateOk ? "" : " MISMATCH");
        ratesMatch = ratesMatch && thisRateOk;
    }
    std::printf("rates: 48000 and %d more rendered, band %.0f%% of the 48 kHz levels\n",
                static_cast<int>(sizeof(kRates) / sizeof(kRates[0])),
                kRateLevelBand * 100.0);

    // The second acceptance config (2.4): the Modern page in use, written as its own project
    // state and rendered once, so pluginval applies that state and compares its render with the
    // committed reference. The blob is the one this build applies, as the first patch's is.
    Render modern;
    juce::MemoryBlock modernProjectState;
    bool modernOk = true;
    if (!renderOnce(formats, bundle, &modernState, input, kSampleRate, kFrames, modern, error,
                    &modernProjectState))
    {
        std::printf("modern render: %s\n", error.toRawUTF8());
        modernOk = false;
    }
    else
    {
        const juce::File modernStateFile =
            directory.getChildFile("morphfx-render-modern-state.bin");
        const juce::File modernDocumentFile =
            directory.getChildFile("morphfx-render-modern-state.json");
        const juce::File modernFile = directory.getChildFile("morphfx-render-modern.wav");

        const bool stateWritten =
            modernProjectState.getSize() > 0 &&
            modernStateFile.replaceWithData(modernProjectState.getData(),
                                            modernProjectState.getSize());
        const bool documentWritten = modernDocumentFile.replaceWithText(modernState.document);
        const bool renderWritten =
            MorphFXChecks::writeWav(modernFile, modern.output, kSampleRate, error);
        if (stateWritten && documentWritten && renderWritten)
        {
            std::printf("wrote: %s\n", modernStateFile.getFullPathName().toRawUTF8());
            std::printf("wrote: %s\n", modernFile.getFullPathName().toRawUTF8());
        }
        else
        {
            std::printf("modern files: state %s, document %s, render %s\n",
                        stateWritten ? "ok" : "FAILED", documentWritten ? "ok" : "FAILED",
                        renderWritten ? "ok" : "FAILED");
            modernOk = false;
        }

        // The second patch has to be a different sound, or its reference would pin the first
        // patch's samples under another name: the reverb and the moving LFO have to reach the
        // render. Both ends of the comparison are this run's, so nothing stored is involved.
        const Levels modernLevels = levelsOf(modern.output);
        const Levels modernDifference = levelsOf(reference.output, &modern.output);
        const bool modernAudible = modernLevels.finite && modernLevels.peak > 0.0;
        const bool modernDiffers = modernDifference.finite && modernDifference.peak > 0.0;
        modernOk = modernOk && modernAudible && modernDiffers && modern.latency == 0;
        std::printf("modern: peak %.6f (%.1f dBFS), rms %.6f (%.1f dBFS), %s from the stereo"
                    " render, latency %d\n",
                    modernLevels.peak, dbfs(modernLevels.peak), modernLevels.rms,
                    dbfs(modernLevels.rms),
                    modernDiffers ? "different" : "NOT DIFFERENT", modern.latency);
    }

    // 2.9: the tempo patch's state only. Its reference is recorded by pluginval with a fixed
    // playhead, which this check does not attach, so a render here would not be that reference.
    bool tempoStateOk = true;
    juce::MemoryBlock tempoProjectState;
    const juce::File tempoStateFile = directory.getChildFile("morphfx-render-tempo-state.bin");
    const juce::File tempoDocumentFile =
        directory.getChildFile("morphfx-render-tempo-state.json");
    if (!projectStateFor(formats, bundle, tempoState, tempoProjectState, error) ||
        !tempoStateFile.replaceWithData(tempoProjectState.getData(),
                                        tempoProjectState.getSize()) ||
        !tempoDocumentFile.replaceWithText(tempoState.document))
    {
        std::printf("cannot write %s\n", tempoStateFile.getFullPathName().toRawUTF8());
        tempoStateOk = false;
    }
    else
    {
        std::printf("wrote: %s (%d bytes)\n", tempoStateFile.getFullPathName().toRawUTF8(),
                    static_cast<int>(tempoProjectState.getSize()));
    }

    // The same Modern patch at the other two rates the plan names: 44.1 kHz (2.5), where most
    // projects run, and 96 kHz (2.6). The engine sizes its delay lines, module memory and LFO
    // periods from the rate a host prepares it with and rebuilds every coefficient, so each of
    // these renders is a different set of samples: neither can be compared with the 48 kHz
    // reference, and each has its own input and its own reference instead.
    struct ModernRateCase
    {
        double rate;
        int blocks;
        const char* tag;
    };
    constexpr ModernRateCase kModernRates[] = {
        {44100.0, 259, "44100"},  // 3.007 s in whole 512-frame blocks
        {96000.0, 564, "96000"},  // 3.008 s, the span the 48 kHz reference covers
    };
    struct RateResult
    {
        ModernRateCase test;
        bool ok{true};
    };
    std::array<RateResult, std::size(kModernRates)> modernRateResults{{
        {kModernRates[0]},
        {kModernRates[1]},
    }};
    for (RateResult& result : modernRateResults)
    {
        const double rate = result.test.rate;
        const int frames = result.test.blocks * kBlockSize;
        const juce::String tag{result.test.tag};

        const juce::AudioBuffer<float> rateInput = makeInput(rate, frames);
        const juce::File rateInputFile =
            directory.getChildFile("morphfx-render-input-" + tag + ".wav");
        if (MorphFXChecks::writeWav(rateInputFile, rateInput, rate, error))
        {
            std::printf("wrote: %s\n", rateInputFile.getFullPathName().toRawUTF8());
        }
        else
        {
            std::printf("modern %s input: %s\n", result.test.tag, error.toRawUTF8());
            result.ok = false;
            continue;
        }

        Render atRate;
        if (!renderOnce(formats, bundle, &modernState, rateInput, rate, frames, atRate, error))
        {
            std::printf("modern %s render: %s\n", result.test.tag, error.toRawUTF8());
            result.ok = false;
            continue;
        }

        const juce::File rateFile =
            directory.getChildFile("morphfx-render-modern-" + tag + ".wav");
        if (!MorphFXChecks::writeWav(rateFile, atRate.output, rate, error))
        {
            std::printf("modern %s output: %s\n", result.test.tag, error.toRawUTF8());
            result.ok = false;
            continue;
        }
        std::printf("wrote: %s\n", rateFile.getFullPathName().toRawUTF8());

        // The patch has to be the same sound at this rate: processed, finite, and with no
        // latency. Its level is printed rather than compared with the 48 kHz figure, because
        // a rate change moves it for reasons the reference is not there to catch.
        const Levels levelsAtRate = levelsOf(atRate.output);
        const bool audibleAtRate = levelsAtRate.finite && levelsAtRate.peak > 0.0;
        result.ok = audibleAtRate && atRate.latency == 0;
        std::printf("modern %s: %d frames, peak %.6f (%.1f dBFS), rms %.6f (%.1f dBFS),"
                    " latency %d\n",
                    result.test.tag, frames, levelsAtRate.peak, dbfs(levelsAtRate.peak),
                    levelsAtRate.rms, dbfs(levelsAtRate.rms), atRate.latency);
    }

    const bool modernRatesOk =
        std::all_of(modernRateResults.begin(), modernRateResults.end(),
                    [](const RateResult& result) { return result.ok; });

    const bool ok = stateArrived && deterministic && processes && referenceMatches &&
                    reference.latency == 0 && filesWritten && ratesMatch && modernOk &&
                    modernRatesOk && tempoStateOk && sweepOk && within.value_or(true);
    std::printf("RESULT state=%s deterministic=%s processed=%s reference=%s latency=%s files=%s"
                " rates=%s modern=%s modern44100=%s modern96000=%s tempo=%s sweep=%s"
                " compare=%s\n",
                stateArrived ? "ok" : "FAILED", deterministic ? "ok" : "FAILED",
                processes ? "ok" : "FAILED", referenceMatches ? "ok" : "FAILED",
                reference.latency == 0 ? "ok" : "FAILED",
                filesWritten ? "ok" : "FAILED",
                ratesMatch ? "ok" : "FAILED",
                modernOk ? "ok" : "FAILED",
                modernRateResults[0].ok ? "ok" : "FAILED",
                modernRateResults[1].ok ? "ok" : "FAILED",
                tempoStateOk ? "ok" : "FAILED", sweepOk ? "ok" : "FAILED",
                !within.has_value() ? "skipped" : (*within ? "ok" : "FAILED"));
    return ok ? 0 : 1;
}
