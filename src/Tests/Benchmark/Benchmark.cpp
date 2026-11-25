#include "CoreEngine.h"

#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

namespace {

constexpr int kBlockSize = 512;
constexpr int kBlocks = 500;
constexpr int kWarmupBlocks = 32;

struct BenchmarkCase {
    const char* name;
    int sampleRate;
    int channels;
};

struct Result {
    double framesPerSecond;
    double nanosecondsPerFrame;
    double realtimeFactor;
};

Result runCase(const BenchmarkCase& testCase) {
    MorphFX::CoreEngine engine;
    engine.create(testCase.sampleRate, kBlockSize, testCase.channels);
    engine.setDelayTimeA(120.0f);
    engine.setDelayTimeB(340.0f);
    engine.setFeedbackA(0.6f);
    engine.setFeedbackB(0.5f);
    engine.setCrossFeedback(0.2f);
    engine.setFilterCutoff(18000.0f);
    engine.setLFOFrequency(2.0f);
    engine.setModulationDepth(5.0f);
    engine.setMorphPosition(0.5f);

    // Buffers are allocated here, outside the timed region.
    std::vector<float> input(
        static_cast<std::size_t>(kBlockSize) * testCase.channels, 0.0f);
    std::vector<float> output(input.size(), 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>((i * 37) % 101) / 101.0f - 0.5f;
    }

    for (int i = 0; i < kWarmupBlocks; ++i) {
        engine.process(input.data(), output.data(), kBlockSize);
    }

    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < kBlocks; ++i) {
        engine.process(input.data(), output.data(), kBlockSize);
    }
    const auto stop = std::chrono::steady_clock::now();

    const double seconds = std::chrono::duration<double>(stop - start).count();
    const double frames = static_cast<double>(kBlocks) * kBlockSize;

    Result result{};
    result.framesPerSecond = frames / seconds;
    result.nanosecondsPerFrame = (seconds * 1e9) / frames;
    result.realtimeFactor = result.framesPerSecond / testCase.sampleRate;
    return result;
}

} // namespace

int main() {
    const BenchmarkCase cases[] = {
        {"mono 44.1 kHz", 44100, 1},
        {"stereo 48 kHz", 48000, 2},
        {"stereo 96 kHz", 96000, 2},
    };

    std::printf("MorphFX DSP benchmark\n");
    std::printf("hardware threads: %u\n", std::thread::hardware_concurrency());
    std::printf("%d blocks of %d frames per case, after %d warm-up blocks\n\n",
                kBlocks, kBlockSize, kWarmupBlocks);
    std::printf("%-20s %12s %12s %11s\n",
                "case", "frames/s", "ns/frame", "x realtime");
    std::printf("%-20s %12s %12s %11s\n",
                "--------------------", "------------", "------------", "-----------");

    for (const BenchmarkCase& testCase : cases) {
        const Result result = runCase(testCase);
        std::printf("%-20s %12.0f %12.2f %10.0fx\n",
                    testCase.name, result.framesPerSecond,
                    result.nanosecondsPerFrame, result.realtimeFactor);
    }

    std::printf("\nMachine- and build-specific figures, not a cross-platform claim.\n");
    return 0;
}
