#include "PitchShifter.h"

// 1.4.0 publishes the header at the repository root and an `include/signalsmith-stretch/` shim
// that points back at it; the target's include directory is `include/`, so this is the path that
// resolves without borrowing the checkout's layout.
#include <signalsmith-stretch/signalsmith-stretch.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

// Phase 4 S6's last open item: D5 asks whether the in-house shifter holds up against
// signalsmith-stretch, and only a person can answer that. So this program decides nothing. It
// removes the reasons a comparison would be unfair or unrepeatable: one dry file, the same
// semitone settings through both shifters, each output scaled to the dry file's level and put at
// the same time origin, written where a person can A/B them - and, on request, blind copies whose
// key is in a separate file. The patch itself is played in the plugin, because anything it adds
// would colour both.
//
// Neither shifter's output is preferred, ranked or scored here.

namespace {

/// The settings the comparison is made at, in the order the record lists them. Not an option: a
/// rig that could be pointed at a different set would be comparing something the record does not
/// describe, and this is the set docs/Phase-4-S6-Listening.md §4 asks about.
constexpr float kSettings[] = {-12.0f, -7.0f, -3.0f, 0.0f, 3.0f, 7.0f, 12.0f};

struct Audio
{
    juce::AudioBuffer<float> samples;
    double sampleRate = 48000.0;

    int channels() const { return samples.getNumChannels(); }
    int frames() const { return samples.getNumSamples(); }
};

/// @brief The file name fragment for a setting: "+12", "0", "-3".
juce::String settingName(float semitones)
{
    const int rounded = static_cast<int>(std::lround(semitones));
    return (rounded > 0 ? "+" : "") + juce::String(rounded);
}

bool readWav(const juce::File& file, Audio& audio)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));

    if (reader == nullptr)
    {
        std::printf("cannot read %s\n", file.getFullPathName().toRawUTF8());
        return false;
    }

    const int channels = juce::jlimit(1, 2, static_cast<int>(reader->numChannels));
    audio.sampleRate = reader->sampleRate;
    audio.samples.setSize(channels, static_cast<int>(reader->lengthInSamples));
    reader->read(&audio.samples, 0, audio.frames(), 0, true, true);

    if (static_cast<int>(reader->numChannels) > channels)
    {
        std::printf("note: %s has %d channels, the first %d are used\n",
                    file.getFileName().toRawUTF8(), static_cast<int>(reader->numChannels),
                    channels);
    }
    return true;
}

bool writeWav(const juce::File& file, const juce::AudioBuffer<float>& audio, double sampleRate)
{
    // 32-bit float: the renders are compared by ear, and nothing in the comparison should be the
    // file format's rounding.
    juce::WavAudioFormat format;
    const auto options = juce::AudioFormatWriterOptions{}
                             .withSampleRate(sampleRate)
                             .withNumChannels(audio.getNumChannels())
                             .withBitsPerSample(32)
                             .withSampleFormat(
                                 juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);

    // createOutputStream() truncates an existing file and returns null where the directory is not
    // writable, so the writer's own null check covers both.
    std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
    std::unique_ptr<juce::AudioFormatWriter> writer = format.createWriterFor(stream, options);

    if (writer == nullptr)
    {
        std::printf("cannot write %s\n", file.getFullPathName().toRawUTF8());
        return false;
    }

    const bool written = writer->writeFromAudioSampleBuffer(audio, 0, audio.getNumSamples());
    writer.reset();  // close and flush before anyone reads the file back
    return written;
}

/// @brief RMS over the middle of the file: the ends are where an aligned renderer is still
///        filling its line, so measuring there would compare different material.
float middleRms(const juce::AudioBuffer<float>& audio)
{
    const int start = audio.getNumSamples() / 4;
    const int count = audio.getNumSamples() / 2;

    if (count <= 0)
    {
        return 0.0f;
    }

    // Accumulated in double: the gain applied later is the same number for both shifters, and a
    // float sum over a few seconds of material would not be.
    double sum = 0.0;
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
    {
        const float* const data = audio.getReadPointer(channel, start);
        for (int i = 0; i < count; ++i)
        {
            sum += static_cast<double>(data[i]) * static_cast<double>(data[i]);
        }
    }

    const double samples = static_cast<double>(count) * audio.getNumChannels();
    return static_cast<float>(std::sqrt(sum / samples));
}

/// @brief The gain that puts @p audio at @p targetRms. A gain here matches levels; it says nothing
///        about the algorithm, and the printed value is what tells a person how far it moved.
float gainToMatch(const juce::AudioBuffer<float>& audio, float targetRms)
{
    const float rms = middleRms(audio);
    return rms <= 1.0e-6f || targetRms <= 0.0f ? 1.0f : targetRms / rms;
}

/// @brief The in-house module on its own: level 1, the shifted signal only.
///
/// Its output carries the module's `L` of latency, so the first `L` frames are dropped and the end
/// padded to the dry file's length: the two files then start on the same sample of the material
/// and run the same length, which is what lets a player switch between them mid-file.
juce::AudioBuffer<float> renderInHouse(const Audio& dry, float semitones)
{
    MorphFX::PitchShifter shifter;
    shifter.initialize(static_cast<int>(dry.sampleRate), dry.channels());
    shifter.setSemitones(semitones);
    shifter.setLevel(1.0f);

    juce::AudioBuffer<float> rendered(dry.channels(), dry.frames());
    rendered.clear();

    std::array<float, 2> input{};
    std::array<float, 2> shifted{};
    std::array<float, 2> delayedDry{};

    for (int frame = 0; frame < dry.frames(); ++frame)
    {
        for (int channel = 0; channel < dry.channels(); ++channel)
        {
            input[static_cast<std::size_t>(channel)] = dry.samples.getSample(channel, frame);
        }

        shifter.processFrame(input.data(), shifted.data(), delayedDry.data());

        for (int channel = 0; channel < dry.channels(); ++channel)
        {
            rendered.setSample(channel, frame, shifted[static_cast<std::size_t>(channel)]);
        }
    }

    const int latency = juce::jmin(shifter.getLatencySamples(), dry.frames());
    juce::AudioBuffer<float> aligned(dry.channels(), dry.frames());
    aligned.clear();
    for (int channel = 0; channel < dry.channels(); ++channel)
    {
        aligned.copyFrom(channel, 0, rendered, channel, latency, dry.frames() - latency);
    }
    return aligned;
}

/// @brief The challenger on its own, pitch-only and with no tonality limit.
///
/// The library's own fixed-length recipe (its cmd/main.cpp): an output seek hands it the pre-roll
/// it wants and leaves the next sample it returns as the first sample of the file, so this output
/// is aligned to the dry file by construction and nothing is trimmed off it. The run then stops
/// one interval before the end, and flush() writes that interval without clicks. Equal input and
/// output counts are what make this a transpose rather than a time-stretch.
juce::AudioBuffer<float> renderChallenger(const Audio& dry, float semitones)
{
    signalsmith::stretch::SignalsmithStretch<float> stretch;
    stretch.presetDefault(dry.channels(), static_cast<float>(dry.sampleRate));
    stretch.setTransposeSemitones(semitones);

    const int frames = dry.frames();
    const int interval = stretch.intervalSamples();
    const int seekLength = stretch.outputSeekLength(1.0);
    const int outputIndex = juce::jmax(0, frames - interval);
    const int inputIndex = outputIndex + stretch.outputLatency() + stretch.inputLatency();
    const int inputFrames = juce::jmax(seekLength, inputIndex);

    // Zero-padded past the file, which is what the recipe asks for: the run reads a little beyond
    // the end, and the last interval is silence by design.
    std::vector<float> input(static_cast<std::size_t>(inputFrames) * dry.channels(), 0.0f);
    for (int channel = 0; channel < dry.channels(); ++channel)
    {
        std::copy(dry.samples.getReadPointer(channel),
                  dry.samples.getReadPointer(channel) + frames,
                  input.begin() + static_cast<std::ptrdiff_t>(channel) * inputFrames);
    }

    juce::AudioBuffer<float> output(dry.channels(), frames);
    output.clear();

    // The library takes a pointer per channel, so each stage needs its own view of the buffers.
    std::array<float*, 2> seek{};
    std::array<float*, 2> process{};
    std::array<float*, 2> write{};
    std::array<float*, 2> flush{};
    for (int channel = 0; channel < dry.channels(); ++channel)
    {
        const auto index = static_cast<std::size_t>(channel);
        seek[index] = input.data() + static_cast<std::ptrdiff_t>(channel) * inputFrames;
        process[index] = seek[index] + seekLength;
        write[index] = output.getWritePointer(channel);
        flush[index] = write[index] + outputIndex;
    }

    stretch.outputSeek(seek.data(), seekLength);
    stretch.process(process.data(), inputIndex - seekLength, write.data(), outputIndex);
    stretch.flush(flush.data(), frames - outputIndex);

    return output;
}

void printUsage()
{
    std::printf(
        "MorphFXShiftCompare - renders one dry file through both shifters for a person to judge\n"
        "\n"
        "  MorphFXShiftCompare <dry.wav> [options]\n"
        "\n"
        "  --out <dir>  where the renders go (default: next to the dry file, <name>-compare)\n"
        "  --blind      also write a blind copy and its key, for listening without labels\n"
        "\n"
        "  The settings are the seven in docs/Phase-4-S6-Listening.md §4, -12 to +12 st.\n");
}

} // namespace

int main(int argc, char* argv[])
{
    juce::File dryFile;
    juce::File outputDirectory;
    bool blind = false;

    for (int index = 1; index < argc; ++index)
    {
        const juce::String argument(argv[index]);

        if (argument == "--help" || argument == "-h")
        {
            printUsage();
            return 0;
        }
        if (argument == "--blind")
        {
            blind = true;
        }
        else if (argument == "--out" && index + 1 < argc)
        {
            outputDirectory = juce::File(juce::String(argv[++index]));
        }
        else if (argument.startsWith("--"))
        {
            std::printf("unknown option %s\n\n", argument.toRawUTF8());
            printUsage();
            return 2;
        }
        else
        {
            dryFile = juce::File(argument);
        }
    }

    Audio dry;
    if (dryFile == juce::File() || !readWav(dryFile, dry))
    {
        printUsage();
        return 2;
    }

    if (outputDirectory == juce::File())
    {
        outputDirectory = dryFile.getParentDirectory().getChildFile(
            dryFile.getFileNameWithoutExtension() + "-compare");
    }
    if (!outputDirectory.createDirectory())
    {
        std::printf("cannot create %s\n", outputDirectory.getFullPathName().toRawUTF8());
        return 1;
    }

    const juce::File abDirectory = outputDirectory.getChildFile("ab");
    const juce::File blindDirectory = outputDirectory.getChildFile("blind");
    if (!abDirectory.createDirectory() || (blind && !blindDirectory.createDirectory()))
    {
        std::printf("cannot create the render folders under %s\n",
                    outputDirectory.getFullPathName().toRawUTF8());
        return 1;
    }

    // The material itself, so a render can always be traced back to what went in.
    if (!writeWav(outputDirectory.getChildFile("input.wav"), dry.samples, dry.sampleRate))
    {
        return 1;
    }

    const float dryRms = middleRms(dry.samples);
    std::printf("input: %s, %d frames, %d channels, %g Hz, middle RMS %.4f\n",
                dryFile.getFileName().toRawUTF8(), dry.frames(), dry.channels(), dry.sampleRate,
                static_cast<double>(dryRms));
    std::printf("output: %s\n\n", outputDirectory.getFullPathName().toRawUTF8());

    juce::Random random(20260801);  // fixed, so a blind set can be re-made and checked
    juce::StringArray keyLines;
    int pair = 0;

    for (const float setting : kSettings)
    {
        const juce::String name = settingName(setting);
        juce::AudioBuffer<float> inHouse = renderInHouse(dry, setting);
        juce::AudioBuffer<float> challenger = renderChallenger(dry, setting);

        const float inHouseGain = gainToMatch(inHouse, dryRms);
        const float challengerGain = gainToMatch(challenger, dryRms);
        inHouse.applyGain(inHouseGain);
        challenger.applyGain(challengerGain);

        // Both are the dry file's length, so the two files differ only in what was done to them: a
        // length difference is visible in a player and reads as an artefact of its own.
        const bool written =
            writeWav(abDirectory.getChildFile("inhouse_" + name + "st.wav"), inHouse, dry.sampleRate) &&
            writeWav(abDirectory.getChildFile("signalsmith_" + name + "st.wav"), challenger,
                     dry.sampleRate);
        if (!written)
        {
            return 1;
        }

        std::printf("%3s st  in-house %6d frames, gain %+5.2f dB", name.toRawUTF8(),
                    inHouse.getNumSamples(), 20.0 * std::log10(static_cast<double>(inHouseGain)));
        std::printf("  |  signalsmith %6d frames, gain %+5.2f dB\n", challenger.getNumSamples(),
                    20.0 * std::log10(static_cast<double>(challengerGain)));

        if (blind)
        {
            ++pair;
            const bool challengerIsA = random.nextBool();
            const juce::String prefix = "pair" + juce::String(pair).paddedLeft('0', 2);
            const bool blindWritten =
                writeWav(blindDirectory.getChildFile(prefix + "_A.wav"),
                         challengerIsA ? challenger : inHouse, dry.sampleRate) &&
                writeWav(blindDirectory.getChildFile(prefix + "_B.wav"),
                         challengerIsA ? inHouse : challenger, dry.sampleRate);
            if (!blindWritten)
            {
                return 1;
            }
            // The same label the labelled files carry, so a pair can be looked up by name.
            keyLines.add(prefix + "," + name + "st," +
                         (challengerIsA ? "A=signalsmith,B=in-house" : "A=in-house,B=signalsmith"));
        }
    }

    if (blind)
    {
        keyLines.insert(0, "pair,semitones,key");
        blindDirectory.getChildFile("key.csv")
            .replaceWithText(keyLines.joinIntoString("\n") + "\n");
        std::printf("\nblind: %d pairs in %s, key in key.csv - listen on the pair names only\n", pair,
                    blindDirectory.getFullPathName().toRawUTF8());
    }

    std::printf(
        "\nnothing above ranks the two: same settings, matched in level and in time origin. The\n"
        "judgement is the listening one in docs/Phase-4-S6-Listening.md.\n");
    return 0;
}
