// Slice 7.2: measures a render made by a real DAW (REAPER) from the committed project
// fixture against the committed REAPER reference. The render is read as samples, not hashed:
// REAPER writes a BWF header whose path and date differ per run while the samples stay the
// same. The project itself is inspected so a check cannot pass on a project that names
// another effect or input.

#include "CheckSupport.h"

#include <cstdio>

using MorphFXChecks::kPeakTolerance;
using MorphFXChecks::kRmsTolerance;
using MorphFXChecks::Levels;
using MorphFXChecks::levelsOf;
using MorphFXChecks::WavData;

namespace {

double dbfs(double value)
{
    return value > 0.0 ? 20.0 * std::log10(value) : -200.0;
}

bool readOrRefuse(const juce::File& file, const char* name, WavData& data)
{
    juce::String error;
    if (!MorphFXChecks::readWav(file, data, error))
    {
        std::printf("%s: %s\n", name, error.toRawUTF8());
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    if (argc != 5)
    {
        std::printf("usage: MorphFXProjectCheck <render.wav> <reference.wav> <input.wav> "
                    "<project.rpp>\n");
        return 2;
    }

    const juce::File renderFile{juce::String::fromUTF8(argv[1])};
    const juce::File referenceFile{juce::String::fromUTF8(argv[2])};
    const juce::File inputFile{juce::String::fromUTF8(argv[3])};
    const juce::File projectFile{juce::String::fromUTF8(argv[4])};
    for (const juce::File& file : {renderFile, referenceFile, inputFile, projectFile})
    {
        if (!file.existsAsFile())
        {
            std::printf("file not found: %s\n", file.getFullPathName().toRawUTF8());
            return 2;
        }
    }

    WavData render;
    WavData reference;
    WavData input;
    if (!readOrRefuse(renderFile, "render", render) ||
        !readOrRefuse(referenceFile, "reference", reference) ||
        !readOrRefuse(inputFile, "input", input))
    {
        return 1;
    }

    const bool shape =
        render.sampleRate == 48000.0 && reference.sampleRate == 48000.0 &&
        input.sampleRate == 48000.0 && render.channels == 2 && reference.channels == 2 &&
        input.channels == 2 && render.frames > 0 && render.frames == reference.frames &&
        render.frames == input.frames;
    std::printf("render: %lld frames, %.0f Hz, %d channels%s\n",
                static_cast<long long>(render.frames), render.sampleRate, render.channels,
                shape ? "" : " MISMATCH");

    const juce::String project = projectFile.loadFileAsString();
    const bool projectNamesPlugin =
        project.contains("<VST \"VST3: MorphFX (MorphFX)\"") &&
        project.contains("MorphFX.vst3") && project.contains("FILE \"morphfx-input.wav\"") &&
        project.contains("RENDER_PATTERN \"morphfx-render\"");
    std::printf("project: %s (%s)%s\n", projectFile.getFileName().toRawUTF8(),
                projectNamesPlugin ? "MorphFX.vst3 and morphfx-input.wav"
                                   : "does not name the fixture",
                projectNamesPlugin ? "" : " MISMATCH");

    const Levels levels = levelsOf(render.audio);
    const Levels fromInput = levelsOf(render.audio, &input.audio);
    const Levels difference = levelsOf(render.audio, &reference.audio);
    const bool processed = levels.finite && levels.peak > 0.0 && fromInput.finite &&
                           fromInput.peak > 1.0e-4;
    const bool compare = difference.finite && difference.peak <= kPeakTolerance &&
                         difference.rms <= kRmsTolerance;

    std::printf("levels: peak %.6f (%.1f dBFS), rms %.6f (%.1f dBFS)\n", levels.peak,
                dbfs(levels.peak), levels.rms, dbfs(levels.rms));
    std::printf("input difference: peak %.6f (%.1f dBFS), rms %.6f (%.1f dBFS)%s\n",
                fromInput.peak, dbfs(fromInput.peak), fromInput.rms, dbfs(fromInput.rms),
                processed ? "" : " MISMATCH");
    std::printf("compare: %s peak %.6f (%.1f dBFS) rms %.6f (%.1f dBFS)%s\n",
                referenceFile.getFileName().toRawUTF8(), difference.peak,
                dbfs(difference.peak), difference.rms, dbfs(difference.rms),
                compare ? " within tolerance" : " OUTSIDE TOLERANCE");
    std::printf("RESULT project=%s shape=%s processed=%s compare=%s\n",
                projectNamesPlugin ? "ok" : "FAILED", shape ? "ok" : "FAILED",
                processed ? "ok" : "FAILED", compare ? "ok" : "FAILED");

    return projectNamesPlugin && shape && processed && compare ? 0 : 1;
}
