#include "CoreEngine.h"
#include "GraphCrossfade.h"
#include "../CeilingPatch.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <thread>
#include <vector>

namespace {

constexpr int kBlockSize = 512;
constexpr int kBlocks = 500;
constexpr int kWarmupBlocks = 32;
constexpr int kReps = 9;

constexpr int kSingleSampleRate = 44100;
constexpr int kTransitionSampleRate = 48000;
constexpr int kTransitionChannels = 2;

// Long enough that a measured pass never finishes the move, so the per-sample
// transition work is present for every block.
constexpr float kLongTransitionMs = 1000000.0f;
constexpr int kTrigIterations = 5000000;

// Keeps measured buffers live so the optimiser cannot drop the work.
double g_sink = 0.0;

struct BenchmarkCase {
    const char* name;
    int sampleRate;
    int channels;
    /// Feedback damping cutoff for both paths. 20000 Hz is the parameter's top, where the
    /// engine bypasses the filter: the case that must cost what it cost before Phase 4 S1.
    float feedbackToneHz;
    /// Output level of the tap structure (Phase 4 S2). 0 is its default and the value at which
    /// it is inaudible; 1 engages both heads and the output mix.
    float tapLevel;
};

struct Result {
    double framesPerSecond;
    double nanosecondsPerFrame;
    double realtimeFactor;
};

struct Timing {
    double nanosecondsPerFrame;
    double realtimeFactor;
};

void configureEngine(MorphFX::CoreEngine& engine) {
    engine.setDelayTimeA(120.0f);
    engine.setDelayTimeB(340.0f);
    engine.setFeedbackA(0.6f);
    engine.setFeedbackB(0.5f);
    engine.setCrossFeedback(0.2f);
    engine.setFilterCutoff(18000.0f);
    engine.setLFOFrequency(2.0f);
    engine.setModulationDepth(5.0f);
    engine.setMorphPosition(0.5f);
}

/// The same configuration as configureEngine(), as a value the crossfade's pool
/// can build from.
MorphFX::MorphConfiguration transitionConfiguration() {
    MorphFX::MorphConfiguration config;
    config.set(MorphFX::ParameterId::DelayTimeAMs, 120.0f);
    config.set(MorphFX::ParameterId::DelayTimeBMs, 340.0f);
    config.set(MorphFX::ParameterId::FeedbackA, 0.6f);
    config.set(MorphFX::ParameterId::FeedbackB, 0.5f);
    config.set(MorphFX::ParameterId::CrossFeedback, 0.2f);
    config.set(MorphFX::ParameterId::FilterCutoffHz, 18000.0f);
    config.set(MorphFX::ParameterId::LfoFrequencyHz, 2.0f);
    config.set(MorphFX::ParameterId::LfoDepthMs, 5.0f);
    config.set(MorphFX::ParameterId::MorphPosition, 0.5f);
    return config;
}

/// Prepare a crossfade with the same two graphs configured, ready for a move.
void preparePair(MorphFX::GraphCrossfade& fade) {
    fade.prepare(kTransitionSampleRate, kBlockSize, kTransitionChannels,
                 MorphFX::GraphTopology::full(), transitionConfiguration());
    fade.adoptPending(); // the outgoing graph
    fade.beginChange(MorphFX::GraphTopology::full(), transitionConfiguration());
    fade.adoptPending(); // the incoming graph
}

std::vector<float> makeInput(int channels) {
    std::vector<float> input(static_cast<std::size_t>(kBlockSize) * channels, 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>((i * 37) % 101) / 101.0f - 0.5f;
    }
    return input;
}

double checksum(const std::vector<float>& buffer) {
    double sum = 0.0;
    for (float value : buffer) {
        sum += value;
    }
    return sum;
}

Result runCase(const BenchmarkCase& testCase) {
    MorphFX::CoreEngine engine;
    if (!engine.create(testCase.sampleRate, kBlockSize, testCase.channels)) {
        std::fprintf(stderr, "core engine create failed: %s\n", testCase.name);
        std::exit(1);
    }
    configureEngine(engine);
    engine.setParameter(MorphFX::ParameterId::FeedbackToneA, testCase.feedbackToneHz);
    engine.setParameter(MorphFX::ParameterId::FeedbackToneB, testCase.feedbackToneHz);
    engine.setParameter(MorphFX::ParameterId::TapLevel, testCase.tapLevel);

    std::vector<float> input = makeInput(testCase.channels);
    std::vector<float> output(input.size(), 0.0f);

    for (int i = 0; i < kWarmupBlocks; ++i) {
        engine.process(input.data(), output.data(), kBlockSize);
    }

    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < kBlocks; ++i) {
        engine.process(input.data(), output.data(), kBlockSize);
    }
    const auto stop = std::chrono::steady_clock::now();

    g_sink += checksum(output);

    const double seconds = std::chrono::duration<double>(stop - start).count();
    const double frames = static_cast<double>(kBlocks) * kBlockSize;

    Result result{};
    result.framesPerSecond = frames / seconds;
    result.nanosecondsPerFrame = (seconds * 1e9) / frames;
    result.realtimeFactor = result.framesPerSecond / testCase.sampleRate;
    return result;
}

/// Median of kReps independent runCase() passes: a single 500-block window on this host
/// moves by tens of percent, so an A/B probe needs repeats even inside one process.
Result runProbe(const BenchmarkCase& testCase) {
    std::vector<double> nanoseconds;
    nanoseconds.reserve(kReps);
    for (int rep = 0; rep < kReps; ++rep) {
        nanoseconds.push_back(runCase(testCase).nanosecondsPerFrame);
    }
    std::sort(nanoseconds.begin(), nanoseconds.end());

    // Every figure is derived from the same median, not mixed with the last pass.
    Result result{};
    result.nanosecondsPerFrame = nanoseconds[nanoseconds.size() / 2];
    result.framesPerSecond = 1e9 / result.nanosecondsPerFrame;
    result.realtimeFactor = 1e9 / (result.nanosecondsPerFrame * testCase.sampleRate);
    return result;
}

struct Measurement {
    const char* name;
    std::function<void()> run;
    std::vector<double> samples;
};

/// One timed pass over `blocks` blocks, after warm-up, in nanoseconds per frame.
double timedPass(const std::function<void()>& run, int blocks = kBlocks) {
    for (int i = 0; i < kWarmupBlocks; ++i) {
        run();
    }
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < blocks; ++i) {
        run();
    }
    const auto stop = std::chrono::steady_clock::now();
    const double seconds = std::chrono::duration<double>(stop - start).count();
    return seconds * 1e9 / (static_cast<double>(blocks) * kBlockSize);
}

/// Cases are interleaved across repeats and each case reports its median: this
/// host drifts by tens of percent between runs, so measuring one case to
/// completion before starting the next attributes drift to the wrong case.
Timing medianOf(const std::vector<double>& samples) {
    std::vector<double> sorted = samples;
    std::sort(sorted.begin(), sorted.end());
    Timing timing{};
    timing.nanosecondsPerFrame = sorted[sorted.size() / 2];
    timing.realtimeFactor = 1e9 / (timing.nanosecondsPerFrame * kTransitionSampleRate);
    return timing;
}

/// Nanoseconds per equalPowerGains() call (one cos and one sin, mid-range mix),
/// median of kReps passes like the block measurements.
double measureTrigPerCall() {
    constexpr int kWarmup = 100000;
    double acc = 0.0;
    std::vector<double> samples;
    samples.reserve(kReps);

    for (int rep = 0; rep < kReps; ++rep) {
        for (int i = 0; i < kWarmup; ++i) {
            const MorphFX::CrossfadeGains gains = MorphFX::equalPowerGains(
                0.4f + 0.2f * static_cast<float>(i % 1000) / 1000.0f);
            acc += gains.a + gains.b;
        }

        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < kTrigIterations; ++i) {
            const MorphFX::CrossfadeGains gains = MorphFX::equalPowerGains(
                0.4f + 0.2f * static_cast<float>(i % 1000) / 1000.0f);
            acc += gains.a + gains.b;
        }
        const auto stop = std::chrono::steady_clock::now();

        const double seconds = std::chrono::duration<double>(stop - start).count();
        samples.push_back((seconds * 1e9) / kTrigIterations);
    }

    g_sink += acc;
    std::sort(samples.begin(), samples.end());
    return samples[samples.size() / 2];
}

} // namespace

int main(int argc, char** argv) {
    // A/B probe mode: one configuration, printed alone, so a caller can alternate two builds
    // or two tone settings in one session instead of comparing two long runs.
    //   MorphFXBenchmark --engine <sampleRate> <channels> [toneHz] [tapLevel]
    if (argc >= 3 && std::strcmp(argv[1], "--engine") == 0) {
        const int sampleRate = std::atoi(argv[2]);
        const int channels = (argc >= 4) ? std::atoi(argv[3]) : 2;
        const float toneHz = (argc >= 5) ? static_cast<float>(std::atof(argv[4])) : 20000.0f;
        const float tapLevel = (argc >= 6) ? static_cast<float>(std::atof(argv[5])) : 0.0f;
        const Result result =
            runProbe({ "engine probe", sampleRate, channels, toneHz, tapLevel });
        std::printf(
            "engine %d Hz %d ch tone %.0f tap %.2f: median %.2f ns/frame (%.0f frames/s)\n",
            sampleRate, channels, toneHz, tapLevel, result.nanosecondsPerFrame,
            result.framesPerSecond);
        return 0;
    }

    // The damping cases are not in this table: one timed pass per case is context, not a
    // measurement on this host. The paired block below is what compares them.
    const auto createEngine = [](MorphFX::CoreEngine& engine, int sampleRate, int channels,
                                 const char* name) {
        if (engine.create(sampleRate, kBlockSize, channels)) {
            return true;
        }
        std::fprintf(stderr, "core engine create failed: %s\n", name);
        return false;
    };

    const BenchmarkCase cases[] = {
        {"mono 44.1 kHz", 44100, 1, 20000.0f, 0.0f},
        {"stereo 48 kHz", 48000, 2, 20000.0f, 0.0f},
        {"stereo 96 kHz", 96000, 2, 20000.0f, 0.0f},
    };

    std::printf("MorphFX DSP benchmark\n");
    std::printf("hardware threads: %u\n", std::thread::hardware_concurrency());
    std::printf("%d blocks of %d frames per case, after %d warm-up blocks\n\n",
                kBlocks, kBlockSize, kWarmupBlocks);
    std::printf("%-26s %12s %12s %11s\n",
                "case", "frames/s", "ns/frame", "x realtime");
    std::printf("%-26s %12s %12s %11s\n",
                "--------------------------", "------------", "------------", "-----------");

    for (const BenchmarkCase& testCase : cases) {
        const Result result = runCase(testCase);
        std::printf("%-26s %12.0f %12.2f %10.2fx\n",
                    testCase.name, result.framesPerSecond,
                    result.nanosecondsPerFrame, result.realtimeFactor);
    }

    // The ceiling patch (S11) against the same format with the default configuration, in
    // interleaved passes with medians: one pass per case above is context, not a ratio this
    // host can resolve.
    MorphFX::CoreEngine lightAt192;
    if (!createEngine(lightAt192, 192000, 2, "ceiling patch light")) {
        return 1;
    }
    configureEngine(lightAt192);

    MorphFX::CoreEngine ceilingAt192;
    if (!createEngine(ceilingAt192, 192000, 2, "ceiling patch ceiling")) {
        return 1;
    }
    MorphFX::testkit::ceilingConfiguration().applyTo(ceilingAt192);

    std::vector<float> input192 = makeInput(2);
    std::vector<float> lightOut(input192.size(), 0.0f);
    std::vector<float> ceilingOut(input192.size(), 0.0f);
    // Fewer blocks than the table's 500: the ceiling case is several times slower.
    constexpr int kCeilingBlocks = 100;
    std::vector<double> lightSamples;
    std::vector<double> ceilingSamples;
    for (int rep = 0; rep < kReps; ++rep) {
        lightSamples.push_back(timedPass(
            [&] { lightAt192.process(input192.data(), lightOut.data(), kBlockSize); },
            kCeilingBlocks));
        ceilingSamples.push_back(timedPass(
            [&] { ceilingAt192.process(input192.data(), ceilingOut.data(), kBlockSize); },
            kCeilingBlocks));
    }
    std::sort(lightSamples.begin(), lightSamples.end());
    std::sort(ceilingSamples.begin(), ceilingSamples.end());
    const double lightMedian = lightSamples[lightSamples.size() / 2];
    const double ceilingMedian = ceilingSamples[ceilingSamples.size() / 2];
    g_sink += checksum(lightOut) + checksum(ceilingOut);

    std::printf("\nceiling patch (S11), stereo 192 kHz, median of %d interleaved passes of %d "
                "blocks\n",
                kReps, kCeilingBlocks);
    std::printf("light %.2f ns/frame (%.2fx realtime), ceiling %.2f ns/frame (%.2fx "
                "realtime), %.2fx the light case\n",
                lightMedian, 1e9 / (lightMedian * 192000.0), ceilingMedian,
                1e9 / (ceilingMedian * 192000.0), ceilingMedian / lightMedian);

    // Dual-graph transition cost -------------------------------------------
    std::printf("\nTopology transition cost, stereo 48 kHz, median of %d interleaved "
                "runs\n", kReps);
    std::printf("(same engine configuration, one long move so the transition work is "
                "always present)\n\n");

    std::vector<float> input = makeInput(kTransitionChannels);
    std::vector<float> mixed(input.size(), 0.0f);
    std::vector<float> outA(input.size(), 0.0f);
    std::vector<float> outB(input.size(), 0.0f);

    MorphFX::CoreEngine single;
    if (!createEngine(single, kTransitionSampleRate, kTransitionChannels, "single graph")) {
        return 1;
    }
    configureEngine(single);

    MorphFX::CoreEngine graphA;
    MorphFX::CoreEngine graphB;
    if (!createEngine(graphA, kTransitionSampleRate, kTransitionChannels, "graph A") ||
        !createEngine(graphB, kTransitionSampleRate, kTransitionChannels, "graph B")) {
        return 1;
    }
    configureEngine(graphA);
    configureEngine(graphB);

    MorphFX::GraphCrossfade fade;
    preparePair(fade);

    MorphFX::GraphCrossfade swapFade;
    preparePair(swapFade);
    swapFade.setMode(MorphFX::TransitionMode::SingleGraphSwap);

    fade.setMix(0.5f);
    fade.startTransition(1.0f, kLongTransitionMs); // moving: dual graph, per-sample mix
    swapFade.setMix(0.0f);
    swapFade.startTransition(1.0f, kLongTransitionMs); // moving: one graph at a time

    // The static case is the same fade with no move in progress; stop it so the
    // measured work is the mix alone.
    MorphFX::GraphCrossfade staticFade;
    preparePair(staticFade);
    staticFade.setMix(0.5f);

    // Feedback damping against its own bypass: two engines with an identical configuration
    // that differ only in the tone parameter, run alternately in the loop below. This is the
    // comparison the independent probe cannot make reliably on this host - the per-sample
    // difference is a few compares plus the one-pole - because between-process drift is
    // larger than the effect.
    MorphFX::CoreEngine bypassed;
    if (!createEngine(bypassed, kTransitionSampleRate, kTransitionChannels, "feedback bypass")) {
        return 1;
    }
    configureEngine(bypassed);
    bypassed.setParameter(MorphFX::ParameterId::FeedbackToneA, 20000.0f);
    bypassed.setParameter(MorphFX::ParameterId::FeedbackToneB, 20000.0f);

    MorphFX::CoreEngine dampedLoop;
    if (!createEngine(dampedLoop, kTransitionSampleRate, kTransitionChannels, "feedback damped")) {
        return 1;
    }
    configureEngine(dampedLoop);
    dampedLoop.setParameter(MorphFX::ParameterId::FeedbackToneA, 800.0f);
    dampedLoop.setParameter(MorphFX::ParameterId::FeedbackToneB, 800.0f);

    std::vector<Measurement> measurements = {
        {"single graph", [&] {
             single.process(input.data(), mixed.data(), kBlockSize);
         }, {}},
        {"two graphs, unmixed", [&] {
             graphA.process(input.data(), outA.data(), kBlockSize);
             graphB.process(input.data(), outB.data(), kBlockSize);
         }, {}},
        {"crossfade, static mix", [&] {
             staticFade.process(input.data(), mixed.data(), kBlockSize);
         }, {}},
        {"crossfade, moving", [&] {
             fade.process(input.data(), mixed.data(), kBlockSize);
         }, {}},
        {"swap fallback, moving", [&] {
             swapFade.process(input.data(), mixed.data(), kBlockSize);
         }, {}},
        {"feedback bypass (20 kHz)", [&] {
             bypassed.process(input.data(), outA.data(), kBlockSize);
         }, {}},
        {"feedback damped (800 Hz)", [&] {
             dampedLoop.process(input.data(), outB.data(), kBlockSize);
         }, {}},
    };

    for (int rep = 0; rep < kReps; ++rep) {
        for (Measurement& measurement : measurements) {
            measurement.samples.push_back(timedPass(measurement.run));
        }
    }

    g_sink += checksum(mixed) + checksum(outA) + checksum(outB);

    const double trigNs = measureTrigPerCall();

    const Timing singleTiming = medianOf(measurements[0].samples);
    const Timing twoUnmixed = medianOf(measurements[1].samples);
    const Timing crossfadeStatic = medianOf(measurements[2].samples);
    const Timing crossfadeMoving = medianOf(measurements[3].samples);
    const Timing swapMoving = medianOf(measurements[4].samples);

    const double singleNs = singleTiming.nanosecondsPerFrame;
    const Timing bypassTiming = medianOf(measurements[5].samples);
    const Timing dampedTiming = medianOf(measurements[6].samples);
    const Measurement* all[] = {&measurements[0], &measurements[1], &measurements[2],
                                &measurements[3], &measurements[4], &measurements[5],
                                &measurements[6]};
    const Timing timings[] = {singleTiming, twoUnmixed, crossfadeStatic, crossfadeMoving,
                              swapMoving, bypassTiming, dampedTiming};
    constexpr int kMeasurementCount = 7;

    std::printf("%-26s %9s %8s %8s %10s\n", "case", "median", "min", "max",
                "x single");
    for (int i = 0; i < kMeasurementCount; ++i) {
        std::vector<double> sorted = all[i]->samples;
        std::sort(sorted.begin(), sorted.end());
        std::printf("%-26s %9.2f %8.2f %8.2f %10.3f\n", all[i]->name,
                    timings[i].nanosecondsPerFrame, sorted.front(), sorted.back(),
                    timings[i].nanosecondsPerFrame / singleNs);
    }

    const double mixCost =
        crossfadeStatic.nanosecondsPerFrame - twoUnmixed.nanosecondsPerFrame;
    const double moveCost =
        crossfadeMoving.nanosecondsPerFrame - crossfadeStatic.nanosecondsPerFrame;

    // The two feedback cases again, with more passes and paired differences: the per-sample
    // cost is smaller than this host's drift, and a paired median needs the passes to be
    // adjacent rather than separated by the other five cases.
    constexpr int kDampingReps = 31;
    std::vector<double> bypassSamples;
    std::vector<double> dampedSamples;
    std::vector<double> differences;
    bypassSamples.reserve(kDampingReps);
    dampedSamples.reserve(kDampingReps);
    differences.reserve(kDampingReps);
    const auto runBypassed = [&] {
        bypassed.process(input.data(), outA.data(), kBlockSize);
    };
    const auto runDamped = [&] { dampedLoop.process(input.data(), outB.data(), kBlockSize); };
    for (int rep = 0; rep < kDampingReps; ++rep) {
        const double openNsPass = timedPass(runBypassed);
        const double dampedNsPass = timedPass(runDamped);
        bypassSamples.push_back(openNsPass);
        dampedSamples.push_back(dampedNsPass);
        differences.push_back(dampedNsPass - openNsPass);
    }
    std::sort(bypassSamples.begin(), bypassSamples.end());
    std::sort(dampedSamples.begin(), dampedSamples.end());
    std::sort(differences.begin(), differences.end());
    const double bypassMedian = bypassSamples[bypassSamples.size() / 2];
    const double dampedMedian = dampedSamples[dampedSamples.size() / 2];
    const double differenceMedian = differences[differences.size() / 2];
    int slower = 0;
    for (const double difference : differences) {
        slower += (difference > 0.0) ? 1 : 0;
    }
    std::printf("\nfeedback damping, stereo 48 kHz, %d paired passes: bypass %.2f, damped "
                "%.2f ns/frame; paired difference median %+.2f ns/frame (%+0.1f%%), damped "
                "slower in %d of %d\n",
                kDampingReps, bypassMedian, dampedMedian, differenceMedian,
                100.0 * differenceMedian / bypassMedian, slower, kDampingReps);
    std::printf("single-pass table above: %.2f ns/frame difference (%+0.1f%%)\n",
                dampedTiming.nanosecondsPerFrame - bypassTiming.nanosecondsPerFrame,
                100.0 * (dampedTiming.nanosecondsPerFrame - bypassTiming.nanosecondsPerFrame) /
                    bypassTiming.nanosecondsPerFrame);
    std::printf("equalPowerGains(): %.1f ns per call (cos + sin)\n", trigNs);
    std::printf("crossfade overhead over two graphs: %.2f ns/frame (%.1f%% of the "
                "crossfade)\n",
                mixCost, 100.0 * mixCost / crossfadeStatic.nanosecondsPerFrame);
    // The tap structure against its own silence, paired like the damping block: the same
    // engine configuration, differing only in the level parameter, which is the gate on both
    // the reads and the output mix.
    MorphFX::CoreEngine tapIdle;
    if (!createEngine(tapIdle, kTransitionSampleRate, kTransitionChannels, "tap idle")) {
        return 1;
    }
    configureEngine(tapIdle);
    tapIdle.setParameter(MorphFX::ParameterId::TapLevel, 0.0f);

    MorphFX::CoreEngine tapOn;
    if (!createEngine(tapOn, kTransitionSampleRate, kTransitionChannels, "tap on")) {
        return 1;
    }
    configureEngine(tapOn);
    tapOn.setParameter(MorphFX::ParameterId::TapLevel, 1.0f);

    std::vector<double> idleSamples;
    std::vector<double> onSamples;
    std::vector<double> tapDifferences;
    for (int rep = 0; rep < kDampingReps; ++rep) {
        const double idleNs = timedPass(
            [&] { tapIdle.process(input.data(), outA.data(), kBlockSize); });
        const double onNs =
            timedPass([&] { tapOn.process(input.data(), outB.data(), kBlockSize); });
        idleSamples.push_back(idleNs);
        onSamples.push_back(onNs);
        tapDifferences.push_back(onNs - idleNs);
    }
    std::sort(idleSamples.begin(), idleSamples.end());
    std::sort(onSamples.begin(), onSamples.end());
    std::sort(tapDifferences.begin(), tapDifferences.end());
    const double idleMedian = idleSamples[idleSamples.size() / 2];
    const double onMedian = onSamples[onSamples.size() / 2];
    const double tapDifference = tapDifferences[tapDifferences.size() / 2];
    int tapSlower = 0;
    for (const double difference : tapDifferences) {
        tapSlower += (difference > 0.0) ? 1 : 0;
    }
    std::printf("\ntap structure, stereo 48 kHz, %d paired passes: level 0 %.2f, level 1 %.2f "
                "ns/frame; paired difference median %+.2f ns/frame (%+0.1f%%), level 1 slower "
                "in %d of %d\n",
                kDampingReps, idleMedian, onMedian, tapDifference,
                100.0 * tapDifference / idleMedian, tapSlower, kDampingReps);

    // The loop's two shifters (8b) against the bypass: three engines that differ only in the
    // loop-pitch parameter, timed alternately in one loop so drift lands on all three.
    constexpr int kLoopPitchReps = 15;
    std::printf("\nloop pitch stage (8b), stereo, %d interleaved passes per case, median\n",
                kLoopPitchReps);
    std::printf("%-12s %9s %9s %9s %12s %12s %8s\n", "rate", "0", "+12", "-12", "+12 - 0",
                "-12 - 0", "x 0");
    for (const int rate : {44100, 96000}) {
        MorphFX::CoreEngine off;
        if (!createEngine(off, rate, 2, "loop pitch off")) {
            return 1;
        }
        configureEngine(off);
        off.setParameter(MorphFX::ParameterId::LoopPitch, 0.0f);

        MorphFX::CoreEngine up;
        if (!createEngine(up, rate, 2, "loop pitch up")) {
            return 1;
        }
        configureEngine(up);
        up.setParameter(MorphFX::ParameterId::LoopPitch, 12.0f);

        MorphFX::CoreEngine down;
        if (!createEngine(down, rate, 2, "loop pitch down")) {
            return 1;
        }
        configureEngine(down);
        down.setParameter(MorphFX::ParameterId::LoopPitch, -12.0f);

        std::vector<float> loopInput = makeInput(2);
        std::vector<float> offOut(loopInput.size(), 0.0f);
        std::vector<float> upOut(loopInput.size(), 0.0f);
        std::vector<float> downOut(loopInput.size(), 0.0f);

        std::vector<double> offSamples;
        std::vector<double> upSamples;
        std::vector<double> downSamples;
        std::vector<double> upDiffs;
        std::vector<double> downDiffs;
        for (int rep = 0; rep < kLoopPitchReps; ++rep) {
            const double offNs = timedPass(
                [&] { off.process(loopInput.data(), offOut.data(), kBlockSize); });
            const double upNs =
                timedPass([&] { up.process(loopInput.data(), upOut.data(), kBlockSize); });
            const double downNs =
                timedPass([&] { down.process(loopInput.data(), downOut.data(), kBlockSize); });
            offSamples.push_back(offNs);
            upSamples.push_back(upNs);
            downSamples.push_back(downNs);
            upDiffs.push_back(upNs - offNs);
            downDiffs.push_back(downNs - offNs);
        }
        std::sort(offSamples.begin(), offSamples.end());
        std::sort(upSamples.begin(), upSamples.end());
        std::sort(downSamples.begin(), downSamples.end());
        std::sort(upDiffs.begin(), upDiffs.end());
        std::sort(downDiffs.begin(), downDiffs.end());
        g_sink += checksum(offOut) + checksum(upOut) + checksum(downOut);

        const double offMedian = offSamples[offSamples.size() / 2];
        const double upMedian = upSamples[upSamples.size() / 2];
        const double downMedian = downSamples[downSamples.size() / 2];
        const double upDiff = upDiffs[upDiffs.size() / 2];
        const double downDiff = downDiffs[downDiffs.size() / 2];
        std::printf("%-12d %9.2f %9.2f %9.2f %+11.2f %+12.2f %7.2fx\n", rate, offMedian,
                    upMedian, downMedian, upDiff, downDiff, offMedian / upMedian);
        std::printf("%-12s %9s %9s %9s %+10.1f%% %+11.1f%%\n", "  as percent", "", "", "",
                    100.0 * upDiff / offMedian, 100.0 * downDiff / offMedian);
    }

    std::printf("per-sample advance + trig during a move: %.2f ns/frame\n", moveCost);
    std::printf("documented kDualGraphCostRatio = %.2f, measured %.3f\n",
                MorphFX::kDualGraphCostRatio,
                crossfadeStatic.nanosecondsPerFrame / singleNs);
    std::printf("checksum %.0f\n", g_sink);

    std::printf("\nMachine- and build-specific figures, not a cross-platform claim.\n");
    return 0;
}
