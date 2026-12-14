#include "AllocationProbe.h"
#include "CoreEngine.h"
#include "GraphCrossfade.h"
#include "Parameter.h"
#include "TestSupport.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <iostream>
#include <vector>

// Slice 6b: four all-pass stages per channel, on the way in and outside the loop, so the smear
// arrives with the first repeat and every repeat recycles it. Amount 0 is the bypass, which is
// why the render pin does not move; the rest pin what the chain does to a signal.

namespace {

constexpr int kRate = 44100;
constexpr int kBlockSize = 256;
constexpr int kFrames = kRate / 4;
constexpr double kPi = 3.14159265358979323846;

std::vector<float> render(MorphFX::CoreEngine& engine, const std::vector<float>& input,
                          int channels) {
    std::vector<float> output(input.size(), 0.0f);
    int offset = 0;
    const int frames = static_cast<int>(input.size()) / channels;
    while (offset < frames) {
        const int chunk = std::min(kBlockSize, frames - offset);
        engine.process(input.data() + static_cast<std::size_t>(offset) * channels,
                       output.data() + static_cast<std::size_t>(offset) * channels, chunk);
        offset += chunk;
    }
    return output;
}

/// A mono burst written to both channels: one signal, so a correlation the chain leaves alone
/// reads 1.
std::vector<float> monoBurst() {
    std::vector<float> input(static_cast<std::size_t>(kFrames) * 2, 0.0f);
    for (int frame = 0; frame < kFrames; ++frame) {
        const float value =
            static_cast<float>(0.25 * std::sin(2.0 * kPi * 1000.0 * frame / kRate));
        input[static_cast<std::size_t>(frame) * 2] = value;
        input[static_cast<std::size_t>(frame) * 2 + 1] = value;
    }
    return input;
}

/// How alike the two channels are between two frames: 1 for one signal, 0 for signals that do
/// not meet. A silence has no correlation to report, and reads 0.
double stereoCorrelation(const std::vector<float>& audio, int first, int last) {
    double cross = 0.0;
    double left = 0.0;
    double right = 0.0;
    for (int frame = first; frame < last; ++frame) {
        const double l = audio[static_cast<std::size_t>(frame) * 2];
        const double r = audio[static_cast<std::size_t>(frame) * 2 + 1];
        cross += l * r;
        left += l * l;
        right += r * r;
    }
    return (left > 0.0 && right > 0.0) ? cross / std::sqrt(left * right) : 0.0;
}

/// One end's echo with the amount and the tap lengths given. Below 0 leaves the amount alone:
/// the untouched patch.
std::vector<float> renderEnd(float amount, MorphFX::DiffusionTable table =
                                             MorphFX::DiffusionTable::A) {
    MorphFX::CoreEngine engine;
    engine.setDiffusionTable(table);
    engine.create(kRate, kBlockSize, 2);
    engine.setDelayTimeA(20.0f);
    engine.setDelayTimeB(40.0f);
    engine.setFilterCutoff(20000.0f);
    engine.setMorphPosition(0.0f);
    if (amount >= 0.0f) {
        engine.setParameter(MorphFX::ParameterId::Diffusion, amount);
    }
    return render(engine, monoBurst(), 2);
}

} // namespace

void test_diffusion_default_is_the_old_render() {
    const std::vector<float> untouched = renderEnd(-1.0f);
    const std::vector<float> off = renderEnd(0.0f);
    CHECK(untouched == off);
    std::cout << "[PASS] diffusion: amount 0 is the render it made before the id existed\n";
}

void test_diffusion_separates_the_channels() {
    const std::vector<float> flat = renderEnd(0.0f);
    const std::vector<float> spread = renderEnd(0.7f);
    const double together = stereoCorrelation(flat, kRate / 100, kFrames);
    const double apart = stereoCorrelation(spread, kRate / 100, kFrames);
    CHECK(together > 0.999);
    CHECK(apart < 0.90);
    std::printf("[PASS] diffusion: amount 0.7 separates the channels (%.3f apart, %.3f at 0)\n",
                apart, together);
}

void test_diffusion_keeps_the_echo_at_its_time() {
    MorphFX::CoreEngine engine;
    engine.create(kRate, kBlockSize, 1);
    engine.setDelayTimeA(100.0f);
    engine.setFilterCutoff(20000.0f);
    engine.setParameter(MorphFX::ParameterId::Diffusion, 1.0f);

    std::vector<float> input(static_cast<std::size_t>(kRate) / 4, 0.0f);
    input[0] = 1.0f;
    const std::vector<float> output = render(engine, input, 1);

    int first = -1;
    for (std::size_t i = 0; i < output.size(); ++i) {
        if (std::fabs(output[i]) > 1e-6f) {
            first = static_cast<int>(i);
            break;
        }
    }
    // A stage's own term arrives with its input, so the echo begins at its delay at any amount.
    CHECK(std::abs(first - kRate / 10) <= 1);
    std::cout << "[PASS] diffusion: the echo begins at " << first << " (expected "
              << kRate / 10 << ")\n";
}

void test_diffusion_stays_bounded() {
    MorphFX::CoreEngine engine;
    engine.create(kRate, kBlockSize, 2);
    engine.setDelayTimeA(10.0f);
    engine.setDelayTimeB(15.0f);
    engine.setFeedbackA(0.9f);
    engine.setFeedbackB(0.9f);
    engine.setFilterCutoff(20000.0f);
    engine.setParameter(MorphFX::ParameterId::Diffusion, 1.0f);

    const int frames = kRate * 5;
    std::vector<float> input(static_cast<std::size_t>(frames) * 2, 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>((i * 37) % 101) / 101.0f - 0.5f;
    }
    const std::vector<float> output = render(engine, input, 2);

    bool finite = true;
    float peak = 0.0f;
    for (float value : output) {
        finite = finite && std::isfinite(value);
        peak = std::max(peak, std::fabs(value));
    }
    CHECK(finite);
    CHECK(peak <= 4.0f);
    std::cout << "[PASS] diffusion: the ceiling stays bounded (max |out| = " << peak << ")\n";
}

void test_diffusion_process_makes_no_allocations() {
    MorphFX::CoreEngine engine;
    engine.create(kRate, kBlockSize, 2);
    engine.setDelayTimeA(20.0f);
    engine.setParameter(MorphFX::ParameterId::Diffusion, 0.7f);

    std::vector<float> input(static_cast<std::size_t>(kBlockSize) * 2, 0.0f);
    std::vector<float> output(static_cast<std::size_t>(kBlockSize) * 2, 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>(i % 89) / 89.0f - 0.5f;
    }

    test::beginAllocationProbe();
    for (int block = 0; block < 32; ++block) {
        engine.process(input.data(), output.data(), kBlockSize);
    }
    const std::size_t allocations = test::endAllocationProbe();
    CHECK(allocations == 0);
    std::cout << "[PASS] diffusion: process() made " << allocations << " allocations\n";
}

void test_diffusion_tables_differ_per_end() {
    const std::vector<float> a = renderEnd(0.7f);
    const std::vector<float> b = renderEnd(0.7f, MorphFX::DiffusionTable::B);
    double difference = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        difference = std::max(difference, static_cast<double>(std::fabs(a[i] - b[i])));
    }
    CHECK(difference > 1.0e-3);
    CHECK(stereoCorrelation(a, kRate / 100, kFrames) < 0.90);
    CHECK(stereoCorrelation(b, kRate / 100, kFrames) < 0.90);
    std::cout << "[PASS] diffusion: the ends take different lengths (max diff " << difference
              << ")\n";
}

void test_diffusion_memory_is_measured() {
    // The chain is not part of the graph's module figure, so its bytes are pinned here: four
    // stages per channel at the highest rate, and one table per engine.
    MorphFX::CoreEngine engineA;
    engineA.create(192000, kBlockSize, 2);
    MorphFX::CoreEngine engineB;
    engineB.setDiffusionTable(MorphFX::DiffusionTable::B);
    engineB.create(192000, kBlockSize, 2);
    CHECK(engineA.getDiffusionBufferBytes() == 84324);
    CHECK(engineB.getDiffusionBufferBytes() == 91700);
    std::cout << "[PASS] diffusion: " << engineA.getDiffusionBufferBytes() << " bytes for one "
              << "end at 192 kHz stereo, " << engineB.getDiffusionBufferBytes()
              << " for the other\n";
}

void test_diffusion_graph_takes_its_end() {
    // A pair of graphs is what the adapter builds while the two ends name different sets, so a
    // graph has to reach its own end's table through the pool.
    MorphFX::MorphConfiguration configuration;
    MorphFX::GraphCrossfade fade;
    CHECK(fade.prepare(192000, kBlockSize, 2, MorphFX::GraphTopology::full(), configuration,
                       MorphFX::DiffusionTable::B));
    const MorphFX::PreparedGraph* const graph = fade.incomingGraph();
    CHECK(graph != nullptr);
    CHECK(graph->engine().getDiffusionBufferBytes() == 91700);
    std::cout << "[PASS] diffusion: a graph prepared for B holds B's lengths\n";
}
