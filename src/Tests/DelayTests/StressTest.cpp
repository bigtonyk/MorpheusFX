#include "CoreEngine.h"
#include "GraphCrossfade.h"
#include "GraphStateHandoff.h"
#include "Randomizer.h"
#include "AllocationProbe.h"
#include "TestSupport.h"
#include "../CeilingPatch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <vector>

using namespace MorphFX;

namespace {

/// The largest format one engine takes (S7), and the block the ceiling is rendered at.
constexpr int kCeilingRate = 192000;
constexpr int kCeilingChannels = 2;
constexpr int kBlock = 512;

/// The ceiling patch's delay times are two seconds, so the first return is in the third second
/// of a render and the second in the fifth. Five seconds is the shortest horizon that shows
/// both.
constexpr int kStressSeconds = 5;

bool allFinite(const std::vector<float>& buffer) {
    for (const float value : buffer) {
        if (!std::isfinite(value)) {
            return false;
        }
    }
    return true;
}

float peakOf(const std::vector<float>& buffer) {
    float peak = 0.0f;
    for (const float value : buffer) {
        peak = std::max(peak, std::fabs(value));
    }
    return peak;
}

/// A deterministic, full-scale-ish block: enough to drive every module, the same one every run.
std::vector<float> noiseBlock() {
    std::vector<float> block(static_cast<std::size_t>(kBlock) * kCeilingChannels, 0.0f);
    for (std::size_t i = 0; i < block.size(); ++i) {
        block[i] = static_cast<float>((i * 37) % 101) / 101.0f - 0.5f;
    }
    return block;
}

} // namespace

void test_stress_ceiling_fits_both_budgets() {
    const MorphConfiguration ceiling = testkit::ceilingConfiguration();
    const std::size_t plan = CoreEngine::moduleBytesFor(kCeilingRate, kCeilingChannels);

    // The patch cannot move the bytes - the module set is fixed - so this is S7's arithmetic at
    // the format the stress cases actually prepare, with the patch applied.
    CHECK(plan < CoreEngine::kEngineBudgetBytes);
    CHECK(2 * plan < CoreEngine::kTransitionBudgetBytes);

    CoreEngine engine;
    CHECK(engine.create(kCeilingRate, kBlock, kCeilingChannels));
    ceiling.applyTo(engine);
    CHECK(engine.getModuleBytes() == plan);

    GraphStateHandoff pool;
    CHECK(pool.prepare(kCeilingRate, kBlock, kCeilingChannels));
    PreparedGraph* graph = pool.beginBuild();
    CHECK(graph != nullptr);
    if (graph != nullptr) {
        ceiling.applyTo(graph->engine());
        CHECK(graph->engine().getModuleBytes() == plan);
    }
    pool.release();

    std::cout << "[PASS] stress: the ceiling patch at 192 kHz stereo plans " << plan
              << " bytes, " << (CoreEngine::kEngineBudgetBytes - plan)
              << " inside one engine's ceiling and "
              << (CoreEngine::kTransitionBudgetBytes - 2 * plan) << " inside the pair's\n";
}

void test_stress_ceiling_does_not_grow() {
    const MorphConfiguration ceiling = testkit::ceilingConfiguration();
    CoreEngine engine;
    CHECK(engine.create(kCeilingRate, kBlock, kCeilingChannels));
    ceiling.applyTo(engine);

    // One second of noise, then silence: the ceiling patch's delay times are two seconds, so
    // its first return fills the third second and its second return the fifth. A stable loop
    // attenuates every pass, so the second return cannot be louder than the first.
    const std::vector<float> burst = noiseBlock();
    std::vector<float> input(burst.size(), 0.0f);
    std::vector<float> output(input.size(), 0.0f);
    std::array<float, kStressSeconds> peaks{};
    bool finite = true;

    const int blocks = (kCeilingRate * kStressSeconds) / kBlock;
    const int soundBlocks = kCeilingRate / kBlock;
    for (int block = 0; block < blocks; ++block) {
        if (block < soundBlocks) {
            input = burst;
        } else {
            std::fill(input.begin(), input.end(), 0.0f);
        }
        engine.process(input.data(), output.data(), kBlock);
        finite = finite && allFinite(output);
        const int second = (block * kBlock) / kCeilingRate;
        peaks[second] = std::max(peaks[second], peakOf(output));
    }

    CHECK(finite);
    CHECK(peaks[4] <= peaks[2] * 1.02f + 1e-6f);

    std::cout << "[PASS] stress: the ceiling patch's returns peak at " << peaks[2] << " then "
              << peaks[4] << " (seconds 3 and 5), all samples finite\n";
}

void test_stress_drawn_patches_stay_inside_the_ceiling() {
    CoreEngine engine;
    CHECK(engine.create(kCeilingRate, kBlock, kCeilingChannels));

    const std::vector<float> input = noiseBlock();
    std::vector<float> output(input.size(), 0.0f);
    Randomizer randomizer(11u);
    bool finite = true;
    float peakSeen = 0.0f;

    test::beginAllocationProbe();
    for (int patch = 0; patch < 32; ++patch) {
        const RandomizedPatch drawn = randomizer.nextPatch();
        drawn.a.applyTo(engine);
        for (int block = 0; block < 4; ++block) {
            engine.process(input.data(), output.data(), kBlock);
            finite = finite && allFinite(output);
            peakSeen = std::max(peakSeen, peakOf(output));
        }
    }
    const std::size_t allocations = test::endAllocationProbe();

    // Two silent engines would also stay finite, so require the draws to have produced signal.
    CHECK(peakSeen > 0.01f);
    CHECK(finite);
    CHECK(allocations == 0);

    std::cout << "[PASS] stress: 32 drawn patches at the ceiling made " << allocations
              << " allocations and stayed finite (peak " << peakSeen << ")\n";
}

void test_stress_ceiling_transition_makes_no_allocations() {
    const MorphConfiguration ceiling = testkit::ceilingConfiguration();
    GraphCrossfade fade;
    CHECK(fade.prepare(kCeilingRate, kBlock, kCeilingChannels, GraphTopology::full(), ceiling));
    fade.adoptPending();
    CHECK(fade.beginChange(GraphTopology::full(), ceiling));
    fade.adoptPending();

    // Both graphs live, mixed half and half: the dual-graph path, at the ceiling.
    CHECK(fade.incomingGraph() != nullptr);
    CHECK(fade.outgoingGraph() != nullptr);
    fade.setMix(0.5f);

    const std::vector<float> input = noiseBlock();
    std::vector<float> output(input.size(), 0.0f);
    test::beginAllocationProbe();
    for (int block = 0; block < 64; ++block) {
        fade.process(input.data(), output.data(), kBlock);
    }
    const std::size_t allocations = test::endAllocationProbe();

    CHECK(allocations == 0);
    CHECK(allFinite(output));
    CHECK_NEAR(fade.getMix(), 0.5f, 1e-6f);
    fade.release();

    std::cout << "[PASS] stress: a dual-graph transition at the ceiling made " << allocations
              << " allocations over 64 blocks, with "
              << (CoreEngine::kTransitionBudgetBytes -
                  2 * CoreEngine::moduleBytesFor(kCeilingRate, kCeilingChannels))
              << " bytes left in the pair's ceiling\n";
}
