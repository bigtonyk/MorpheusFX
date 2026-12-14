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

void test_stress_patch_is_the_ceiling() {
    const MorphConfiguration ceiling = testkit::ceilingConfiguration();
    CoreEngine engine;
    CHECK(engine.create(48000, kBlock, kCeilingChannels));
    ceiling.applyTo(engine);

    // Read the patch back through the engine, so this is about what the render will use rather
    // than about a value the builder just wrote. Some controls have the bottom of their range
    // as the hard end: the cutoffs, where the top is each filter's bypass. The controls the
    // controller owns are skipped, the LFO's division among them: the morph must not write
    // it, so this patch cannot drive it to an end.
    int driven = 0;
    int wrongEnds = 0;
    int wrongTargets = 0;
    for (std::uint32_t id = 0; id < kParameterCount; ++id) {
        const auto parameterId = static_cast<ParameterId>(id);
        const ParameterInfo* info = getParameterInfo(parameterId);
        if (info == nullptr || info->interpolation == InterpolationPolicy::None) {
            continue;
        }
        const bool darkEnd = parameterId == ParameterId::FilterCutoffHz ||
                             parameterId == ParameterId::FeedbackToneA ||
                             parameterId == ParameterId::FeedbackToneB ||
                             parameterId == ParameterId::ReverbDampingHz;
        ++driven;
        const float requested = ceiling.get(parameterId);
        if (requested != (darkEnd ? info->minValue : info->maxValue)) {
            ++wrongEnds;
        }

        // The cross gain is the one control the engine owns: setParameter() runs it through
        // limitCrossGain() on the way in, so the render uses the limiter's answer, not the
        // patch's request. Both are checked below; every other target is the patch's own value.
        if (parameterId != ParameterId::CrossFeedback && engine.getParameter(parameterId) !=
                                                             requested) {
            ++wrongTargets;
        }
    }

    // Every parameter the controller does not own has to be given an end deliberately, so the
    // count is pinned: a new id makes this fail until someone decides what its ceiling is.
    std::printf("stress: %u parameters driven to a hard end\n",
                static_cast<unsigned>(driven));
    CHECK(driven == 34);
    CHECK(wrongEnds == 0);
    CHECK(wrongTargets == 0);

    // Both paths at 0.9 leave 0.05 of room in the loop, and 0.05 is what the render uses. That
    // is the bounded-feedback rule doing its job rather than the patch failing, and pinning the
    // answer keeps the measured case the same patch it describes. The tolerance is float
    // subtraction's, not the rule's: 0.95 - 0.9 is not exactly 0.05 in single precision.
    CHECK(ceiling.get(ParameterId::CrossFeedback) ==
          getParameterInfo(ParameterId::CrossFeedback)->maxValue);
    CHECK_NEAR(engine.getParameter(ParameterId::CrossFeedback), 0.05f, 1e-6f);

    int fullCells = 0;
    for (std::uint32_t source = 0; source < kMatrixSourceCount; ++source) {
        for (std::uint32_t destination = 1; destination <= kMatrixDestinationCount;
             ++destination) {
            if (engine.getMatrixCell(source, destination) == kMatrixWeightMax) {
                ++fullCells;
            }
        }
    }
    CHECK(fullCells == static_cast<int>(kMatrixCellCount));
    CHECK_NEAR(engine.getParameter(ParameterId::MorphPosition), 0.5f, 1e-6f);

    std::cout << "[PASS] stress: the ceiling patch drives " << driven
              << " parameters to their hard end through the engine, all "
              << kMatrixCellCount << " matrix cells at +100\n";
}

void test_stress_ceiling_fits_both_budgets() {
    const MorphConfiguration ceiling = testkit::ceilingConfiguration();
    const std::size_t plan = CoreEngine::moduleBytesFor(kCeilingRate, kCeilingChannels);

    // The patch cannot move the bytes, and these cases use the full set (S12a makes a smaller
    // graph cost less), so this is S7's full-set arithmetic at the format the stress cases
    // actually prepare, with the patch applied.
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
        // The build's set is the full one, so the plan is the same figure the engine uses.
        CHECK(graph->configure(GraphTopology::full(), ceiling));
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
    // The drawn row (8.2) moves every destination at full weight in this patch, so its level
    // would decide which return peaks higher and the check would measure the draw, not the
    // loop. Its cells are cleared; the other three rows still move what they always moved.
    for (std::uint32_t destination = 1; destination <= kMatrixDestinationCount; ++destination) {
        CHECK(engine.setMatrixCell(static_cast<std::uint32_t>(MatrixSource::Random),
                                   destination, 0));
    }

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

    // A patch that produced no return at all would pass a growth check on its own, so the
    // return has to be there before its size says anything. The second return is then required
    // to be strictly quieter: the loop has 0.9 of feedback and a 200 Hz damper in it, so equal
    // peaks would mean the loop had lost its loss.
    CHECK(finite);
    CHECK(peaks[2] > 0.01f);
    CHECK(peaks[4] < peaks[2]);

    std::cout << "[PASS] stress: the ceiling patch's returns peak at " << peaks[2] << " then "
              << peaks[4] << " (seconds 3 and 5), all samples finite\n";
}

void test_stress_drawn_patches_stay_finite_and_allocation_free() {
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

    // The patch is wet-only and its delays are two seconds long, so the pair is silent until
    // the tap's first head at 500 ms. Render past it: 64 blocks earlier, a silent pair would
    // satisfy finiteness and the allocation count while proving nothing about the mix.
    const int blocks = kCeilingRate / (2 * kBlock) + 30;
    const std::vector<float> input = noiseBlock();
    std::vector<float> output(input.size(), 0.0f);
    float peak = 0.0f;
    bool finite = true;
    test::beginAllocationProbe();
    for (int block = 0; block < blocks; ++block) {
        fade.process(input.data(), output.data(), kBlock);
        peak = std::max(peak, peakOf(output));
        finite = finite && allFinite(output);
    }
    const std::size_t allocations = test::endAllocationProbe();

    // Only an order of magnitude above the floor: the patch's band-pass sits at 20 Hz, so the
    // tap's first head arrives at about -40 dBFS. The floor separates a quiet pair from a
    // silent one, which is all it is for.
    CHECK(peak > 0.001f);
    CHECK(allocations == 0);
    CHECK(finite);
    CHECK_NEAR(fade.getMix(), 0.5f, 1e-6f);
    fade.release();

    std::cout << "[PASS] stress: a dual-graph transition at the ceiling made " << allocations
              << " allocations over " << blocks << " blocks (peak " << peak << "), with "
              << (CoreEngine::kTransitionBudgetBytes -
                  2 * CoreEngine::moduleBytesFor(kCeilingRate, kCeilingChannels))
              << " bytes left in the pair's ceiling\n";
}
