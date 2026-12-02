#include "Randomizer.h"

#include "AllocationProbe.h"
#include "CoreEngine.h"
#include "GraphTopology.h"
#include "MorphConfiguration.h"
#include "Parameter.h"
#include "TestSupport.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <vector>

using namespace MorphFX;

namespace {

/// The ids the morph controller owns, as D7 names them. The generator skips them through the
/// table's policy; this list exists so the checks can name the requirement and confirm the two
/// agree.
constexpr ParameterId kControllerOwned[] = {
    ParameterId::MorphPosition,
    ParameterId::MorphCurve,
    ParameterId::MorphDurationMs,
};

bool isControllerOwned(ParameterId id) {
    for (const ParameterId owned : kControllerOwned) {
        if (owned == id) {
            return true;
        }
    }
    return false;
}

} // namespace

void test_randomizer_is_deterministic_from_its_seed() {
    Randomizer first(20260802u);
    Randomizer second(20260802u);

    bool identical = true;
    for (int i = 0; i < 16; ++i) {
        const RandomizedPatch a = first.nextPatch();
        const RandomizedPatch b = second.nextPatch();
        identical = identical && a.topology == b.topology && a.a.values == b.a.values &&
                    a.b.values == b.b.values && a.a.matrix == b.a.matrix;
    }
    CHECK(identical);

    // The seed reaches the draw: the next seed up is a different patch, not the same one.
    Randomizer different(20260803u);
    const RandomizedPatch fromFirst = Randomizer(20260802u).nextPatch();
    const RandomizedPatch fromOther = different.nextPatch();
    CHECK(fromFirst.topology != fromOther.topology ||
          fromFirst.a.values != fromOther.a.values || fromFirst.b.values != fromOther.b.values);

    std::cout << "[PASS] randomizer: one seed draws one sequence, sixteen patches matching "
                 "patch for patch\n";
}

void test_randomizer_draws_inside_the_parameter_table() {
    Randomizer randomizer(7u);

    bool inside = true;
    bool steppedIsWhole = true;
    bool controllerAtDefault = true;
    int drawnIds = 0;

    for (int patchIndex = 0; patchIndex < 200; ++patchIndex) {
        const RandomizedPatch patch = randomizer.nextPatch();
        const MorphConfiguration* const ends[2] = {&patch.a, &patch.b};

        for (std::uint32_t index = 0; index < kParameterCount; ++index) {
            const ParameterInfo* info = getParameterInfo(static_cast<ParameterId>(index));
            if (info == nullptr) {
                continue;
            }
            if (patchIndex == 0 && info->interpolation != InterpolationPolicy::None) {
                ++drawnIds;
            }
            for (const MorphConfiguration* end : ends) {
                const float value = end->get(info->id);
                inside = inside && value >= info->minValue && value <= info->maxValue;
                if (info->interpolation == InterpolationPolicy::Stepped) {
                    steppedIsWhole = steppedIsWhole && value == std::round(value);
                }
                if (info->interpolation == InterpolationPolicy::None) {
                    controllerAtDefault = controllerAtDefault && value == info->defaultValue;
                }
            }
        }
    }

    CHECK(inside);
    CHECK(steppedIsWhole);
    CHECK(controllerAtDefault);
    std::cout << "[PASS] randomizer: over 200 patches, " << drawnIds
              << " ids are drawn inside their ParameterInfo ranges, a stepped id stays whole "
                 "and a controller id stays at its default\n";
}

void test_randomizer_skips_the_controller_ids_by_policy() {
    // The mechanism is the table's own marker: skipping InterpolationPolicy::None is skipping
    // exactly the three ids D7 names, so the policy and the requirement cannot part company.
    std::uint32_t markedCount = 0;
    bool sameSet = true;
    for (std::uint32_t index = 0; index < kParameterCount; ++index) {
        const ParameterId id = static_cast<ParameterId>(index);
        const ParameterInfo* info = getParameterInfo(id);
        const bool marked =
            info != nullptr && info->interpolation == InterpolationPolicy::None;
        if (marked) {
            ++markedCount;
        }
        sameSet = sameSet && (marked == isControllerOwned(id));
    }
    CHECK(markedCount == 3);
    CHECK(sameSet);

    Randomizer randomizer(99u);
    bool untouched = true;
    for (int i = 0; i < 64; ++i) {
        const RandomizedPatch patch = randomizer.nextPatch();
        for (const ParameterId owned : kControllerOwned) {
            const ParameterInfo* info = getParameterInfo(owned);
            if (info == nullptr) {
                continue;
            }
            untouched = untouched && patch.a.get(owned) == info->defaultValue &&
                        patch.b.get(owned) == info->defaultValue;
        }
    }
    CHECK(untouched);

    std::cout << "[PASS] randomizer: InterpolationPolicy::None marks exactly the three "
                 "controller-owned ids, and 64 patches leave all three at their defaults\n";
}

void test_randomizer_topologies_are_valid() {
    Randomizer randomizer(4242u);

    GraphTopology seen[64];
    std::size_t distinct = 0;
    bool valid = true;
    bool structural = true;
    std::size_t widest = 0;

    for (int i = 0; i < 500; ++i) {
        const GraphTopology topology = randomizer.nextPatch().topology;
        valid = valid && validateTopology(topology) == GraphError::None;
        structural = structural &&
                     (!topology.has(ModuleType::CrossFeedback) ||
                      (topology.has(ModuleType::DelayA) &&
                       topology.has(ModuleType::DelayB))) &&
                     (!topology.has(ModuleType::Lfo) || topology.has(ModuleType::DelayA) ||
                      topology.has(ModuleType::DelayB));
        widest = std::max(widest, topology.size());

        bool known = false;
        for (std::size_t j = 0; j < distinct; ++j) {
            known = known || seen[j] == topology;
        }
        if (!known && distinct < 64) {
            seen[distinct++] = topology;
        }
    }

    CHECK(valid);
    CHECK(structural);
    CHECK(distinct >= 16);
    CHECK(widest >= 4);
    std::cout << "[PASS] randomizer: 500 topologies validate, " << distinct
              << " of them distinct, the widest holding " << widest << " modules\n";
}

void test_random_patches_stay_bounded_on_the_engine() {
    constexpr int kRate = 48000;
    constexpr int kBlock = 64;
    constexpr int kFrames = 48000; // one second
    constexpr int kChannels = 2;

    // A deterministic input, so a patch that misbehaves can be reproduced from the seed alone.
    std::vector<float> input(static_cast<std::size_t>(kFrames) * kChannels, 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>((i * 37) % 101) / 101.0f - 0.5f;
    }

    Randomizer randomizer(31337u);
    bool finite = true;
    float worstPeak = 0.0f;

    for (int patchIndex = 0; patchIndex < 8; ++patchIndex) {
        const RandomizedPatch patch = randomizer.nextPatch();
        CoreEngine engine;
        CHECK(engine.create(kRate, kBlock, kChannels));
        patch.a.applyTo(engine);

        std::vector<float> output(input.size(), 0.0f);
        for (int offset = 0; offset < kFrames; offset += kBlock) {
            const std::size_t at = static_cast<std::size_t>(offset) * kChannels;
            engine.process(input.data() + at, output.data() + at, kBlock);
        }

        for (const float value : output) {
            finite = finite && std::isfinite(value);
            worstPeak = std::max(worstPeak, std::fabs(value));
        }
    }

    CHECK(finite);
    // The draw's bounds are meant to make the engine's own 4.0 clamp (kOutputCeiling)
    // unnecessary: a patch that reaches it is one whose gain limits did not hold, so the bound
    // is strictly below the clamp. The floor keeps the check from passing on silence.
    CHECK(worstPeak > 0.05f);
    CHECK(worstPeak < 4.0f);
    std::cout << "[PASS] randomizer: 8 random patches render one second each, all finite and "
                 "audible, worst |out| "
              << worstPeak << " under the engine's 4.0 clamp\n";
}

void test_randomizer_makes_no_allocations() {
    Randomizer randomizer(2026u);
    float sink = 0.0f;

    test::beginAllocationProbe();
    for (int i = 0; i < 512; ++i) {
        const RandomizedPatch patch = randomizer.nextPatch();
        sink += patch.a.values[static_cast<std::size_t>(ParameterId::DelayTimeAMs)] +
                patch.b.values[static_cast<std::size_t>(ParameterId::PitchLevel)];
    }
    const std::size_t allocations = test::endAllocationProbe();

    CHECK(allocations == 0);
    CHECK(std::isfinite(sink));
    std::cout << "[PASS] randomizer: 512 patches made " << allocations << " allocations\n";
}
