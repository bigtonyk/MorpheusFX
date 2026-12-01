#include "PitchShifter.h"

// 1.4.0 publishes the header at the repository root and an `include/signalsmith-stretch/` shim
// that points back at it; the target's include directory is `include/`, so this is the path that
// resolves without borrowing the checkout's layout.
#include <signalsmith-stretch/signalsmith-stretch.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

// Phase 4 S6's last open item: D5 asks whether the in-house shifter holds up against
// signalsmith-stretch, and only a person can answer that. So this program decides nothing. Its
// job is to remove the reasons a comparison would be unfair or unrepeatable: one dry file, the
// same semitone settings through both shifters, each output scaled to the dry file's level and
// trimmed to the same time origin, written where a person can A/B them - and, on request, a blind
// copy whose mapping is in a separate file.
//
// It renders nothing else. The listening patch in docs/Phase-4-S6-Listening.md is played in the
// plugin or the standalone, because the comparison here is shifter against shifter and anything
// the patch adds would colour both.
//
// Neither shifter's output is preferred, ranked or scored here.

namespace {

constexpr int kBlock = 512;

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

/// @brief Drop the first @p count frames, which is what aligning a renderer to the dry file
///        means: its output begins before the input does, by the latency it reports.
juce::AudioBuffer<float> trimFront(const juce::AudioBuffer<float>& buffer, int count)
{
    const int skip = juce::jlimit(0, buffer.getNumSamples(), count);
    juce::AudioBuffer<float> trimmed(buffer.getNumChannels(), buffer.getNumSamples() - skip);

    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
    {
        trimmed.copyFrom(channel, 0, buffer, channel, skip, trimmed.getNumSamples());
    }
    return trimmed;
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
                    file.getFileName().toRawUTF8(), static_cast<int>(reader->numChannels), channels);
    }
    return true;
}

bool writeWav(const juce::File& file, const juce::AudioBuffer<float>& audio, double sampleRate)
{
    file.deleteFile();
    auto fileStream = std::make_unique<juce::FileOutputStream>(file);

    if (!fileStream->openedOk())
    {
        std::printf("cannot write %s\n", file.getFullPathName().toRawUTF8());
        return false;
    }

    std::unique_ptr<juce::OutputStream> stream = std::move(fileStream);

    // 32-bit float: the renders are compared by ear, and nothing in the comparison should be the
    // file format's rounding.
    juce::WavAudioFormat format;
    const auto options =
        juce::AudioFormatWriterOptions{}
            .withSampleRate(sampleRate)
            .withNumChannels(audio.getNumChannels())
            .withBitsPerSample(32)
            .withSampleFormat(juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
    std::unique_ptr<juce::AudioFormatWriter> writer = format.createWriterFor(stream, options);

    if (writer == nullptr)
    {
        std::printf("cannot write 32-bit float to %s\n", file.getFullPathName().toRawUTF8());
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
    const int frames = audio.getNumSamples();
    const int start = frames / 4;
    const int count = frames / 2;

    if (count <= 0)
    {
        return 0.0f;
    }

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

/// @brief A static gain that puts @p audio at @p targetRms, capped so a near-silent render does
///        not become noise. A gain here matches levels; it says nothing about the algorithm.
float gainToMatch(const juce::AudioBuffer<float>& audio, float targetRms)
{
    const float rms = middleRms(audio);

    if (rms <= 1.0e-6f || targetRms <= 0.0f)
    {
        return 1.0f;
    }
    return juce::jlimit(0.25f, 4.0f, targetRms / rms);
}

/// @brief The in-house module on its own: level 1, the shifted signal only, trimmed by its `L`.
juce::AudioBuffer<float> renderInHouse(const Audio& dry, float semitones)
{
    MorphFX::PitchShifter shifter;
    shifter.initialize(static_cast<int>(dry.sampleRate), dry.channels());
    shifter.setSemitones(semitones);
    shifter.setLevel(1.0f);

    juce::AudioBuffer<float> output(dry.channels(), dry.frames());
    output.clear();

    std::vector<float> input(static_cast<std::size_t>(dry.channels()));
    std::vector<float> shifted(input.size());
    std::vector<float> delayedDry(input.size());

    for (int frame = 0; frame < dry.frames(); ++frame)
    {
        for (int channel = 0; channel < dry.channels(); ++channel)
        {
            input[static_cast<std::size_t>(channel)] = dry.samples.getSample(channel, frame);
        }

        shifter.processFrame(input.data(), shifted.data(), delayedDry.data());

        for (int channel = 0; channel < dry.channels(); ++channel)
        {
            output.setSample(channel, frame, shifted[static_cast<std::size_t>(channel)]);
        }
    }

    // Trimmed by `L`, then padded back to the dry length: the trim aligns the first sample with the
    // dry file's first sample, and the pad keeps the two files the same length so a player can
    // switch between them mid-file without the timing jumping.
    const juce::AudioBuffer<float> aligned = trimFront(output, shifter.getLatencySamples());
    juce::AudioBuffer<float> sameLength(dry.channels(), dry.frames());
    sameLength.clear();
    for (int channel = 0; channel < dry.channels(); ++channel)
    {
        sameLength.copyFrom(channel, 0, aligned, channel, 0,
                            juce::jmin(aligned.getNumSamples(), dry.frames()));
    }
    return sameLength;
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
    const int inputLatency = stretch.inputLatency();
    const int outputLatency = stretch.outputLatency();

    const int seekLength = stretch.outputSeekLength(1.0);
    const int outputIndex = juce::jmax(0, frames - interval);
    const int inputIndex = outputIndex + outputLatency + inputLatency;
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

    const auto channels = static_cast<std::size_t>(dry.channels());
    std::vector<float*> seekPointers(channels);
    std::vector<float*> processPointers(channels);
    std::vector<float*> outputPointers(channels);
    std::vector<float*> flushPointers(channels);

    for (int channel = 0; channel < dry.channels(); ++channel)
    {
        const auto index = static_cast<std::size_t>(channel);
        seekPointers[index] = input.data() + static_cast<std::ptrdiff_t>(channel) * inputFrames;
        processPointers[index] = seekPointers[index] + seekLength;
        outputPointers[index] = output.getWritePointer(channel);
        flushPointers[index] = outputPointers[index] + outputIndex;
    }

    stretch.outputSeek(seekPointers.data(), seekLength);
    stretch.process(processPointers.data(), inputIndex - seekLength, outputPointers.data(),
                    outputIndex);
    stretch.flush(flushPointers.data(), frames - outputIndex);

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
    abDirectory.createDirectory();
    const juce::File blindDirectory = outputDirectory.getChildFile("blind");
    if (blind)
    {
        blindDirectory.createDirectory();
    }

    // The material itself, so a render can always be traced back to what went in.
    writeWav(outputDirectory.getChildFile("input.wav"), dry.samples, dry.sampleRate);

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
        writeWav(abDirectory.getChildFile("inhouse_" + name + "st.wav"), inHouse, dry.sampleRate);
        writeWav(abDirectory.getChildFile("signalsmith_" + name + "st.wav"), challenger,
                 dry.sampleRate);

        std::printf("%3s st  in-house %6d frames, gain %+5.2f dB", name.toRawUTF8(),
                    inHouse.getNumSamples(), 20.0 * std::log10(static_cast<double>(inHouseGain)));
        std::printf("  |  signalsmith %6d frames, gain %+5.2f dB\n", challenger.getNumSamples(),
                    20.0 * std::log10(static_cast<double>(challengerGain)));

        if (blind)
        {
            ++pair;
            const bool challengerIsA = random.nextBool();
            const juce::String prefix = "pair" + juce::String(pair).paddedLeft('0', 2);
            writeWav(blindDirectory.getChildFile(prefix + "_A.wav"),
                     challengerIsA ? challenger : inHouse, dry.sampleRate);
            writeWav(blindDirectory.getChildFile(prefix + "_B.wav"),
                     challengerIsA ? inHouse : challenger, dry.sampleRate);
            keyLines.add(prefix + "," + juce::String(setting) + " st," +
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
