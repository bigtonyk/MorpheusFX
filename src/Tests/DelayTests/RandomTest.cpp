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

/// The ids the morph controller owns - the three D7 names, the curve family S9, the preview
/// 1.4 appended and the beat length 2.3 - the tap tempo 2.2, the LFO's division 4.3, the
/// tempo source (M3), the sequencer's ten 3.3, the two freeze switches 4.1, the ducking depth
/// 4.2, the two mute switches 4.6, the gesture recorder's two switches 4.4, the pair's output
/// trim 6.2, the wet return's tone tilt 7.1, the drift autopilot's two controls 12.2, echo
/// swing 13.1, tape stop 14.1, the echo rhythm gate 16.1 and the reverse amounts 17.1, which
/// are global controls rather than patch values: none of
/// them is something a patch draws. The
/// generator skips them through the
/// table's policy; this list exists so the checks can name the requirement and confirm the
/// two agree.
constexpr ParameterId kControllerOwned[] = {
    ParameterId::MorphPosition,
    ParameterId::MorphCurve,
    ParameterId::MorphDurationMs,
    ParameterId::MorphDurationBeats,
    ParameterId::MorphCurveType,
    ParameterId::Preview,
    ParameterId::TapTempoBpm,
    ParameterId::LfoDivision,
    ParameterId::TempoSource,
    ParameterId::SequencerOn,
    ParameterId::SequencerLengthBeats,
    ParameterId::SequencerStep1,
    ParameterId::SequencerStep2,
    ParameterId::SequencerStep3,
    ParameterId::SequencerStep4,
    ParameterId::SequencerStep5,
    ParameterId::SequencerStep6,
    ParameterId::SequencerStep7,
    ParameterId::SequencerStep8,
    ParameterId::FreezeA,
    ParameterId::FreezeB,
    ParameterId::Ducking,
    ParameterId::MuteA,
    ParameterId::MuteB,
    ParameterId::GestureRecord,
    ParameterId::GesturePlay,
    ParameterId::OutputTrim,
    ParameterId::WetTilt,
    ParameterId::DriftDepth,
    ParameterId::DriftSpeed,
    ParameterId::EchoSwing,
    ParameterId::TapeStop,
    ParameterId::EchoGateOn,
    ParameterId::EchoGateLengthBeats,
    ParameterId::EchoGateStep1,
    ParameterId::EchoGateStep2,
    ParameterId::EchoGateStep3,
    ParameterId::EchoGateStep4,
    ParameterId::EchoGateStep5,
    ParameterId::EchoGateStep6,
    ParameterId::EchoGateStep7,
    ParameterId::EchoGateStep8,
    ParameterId::ReverseA,
    ParameterId::ReverseB,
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
                    a.b.values == b.b.values;
    }
    CHECK(identical);

    // The seed reaches the draw: the next seed up is a different patch, not the same one.
    const RandomizedPatch fromFirst = Randomizer(20260802u).nextPatch();
    const RandomizedPatch fromOther = Randomizer(20260803u).nextPatch();
    CHECK(fromFirst.topology != fromOther.topology ||
          fromFirst.a.values != fromOther.a.values || fromFirst.b.values != fromOther.b.values);

    std::cout << "[PASS] randomizer: one seed draws one sequence, sixteen patches matching "
                 "patch for patch\n";
}

void test_randomizer_draws_inside_the_parameter_table() {
    Randomizer randomizer(7u);

    bool inside = true;
    bool steppedIsWhole = true;
    int drawnIds = 0;

    for (int patchIndex = 0; patchIndex < 200; ++patchIndex) {
        const RandomizedPatch patch = randomizer.nextPatch();
        const MorphConfiguration* const ends[2] = {&patch.a, &patch.b};

        for (std::uint32_t index = 0; index < kParameterCount; ++index) {
            const ParameterInfo* info = getParameterInfo(static_cast<ParameterId>(index));
            if (info == nullptr || info->interpolation == InterpolationPolicy::None) {
                continue;
            }
            if (patchIndex == 0) {
                ++drawnIds;
            }
            for (const MorphConfiguration* end : ends) {
                const float value = end->get(info->id);
                inside = inside && value >= info->minValue && value <= info->maxValue;
                if (info->interpolation == InterpolationPolicy::Stepped) {
                    steppedIsWhole = steppedIsWhole && value == std::round(value);
                }
            }
        }
    }

    CHECK(inside);
    CHECK(steppedIsWhole);
    std::cout << "[PASS] randomizer: over 200 patches, " << drawnIds
              << " ids are drawn inside their ParameterInfo ranges and a stepped id stays "
                 "whole\n";
}

void test_randomizer_skips_the_controller_ids_by_policy() {
    // The mechanism is the table's own marker: skipping InterpolationPolicy::None is skipping
    // exactly the ids named above, so the policy and the requirement cannot part company.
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

    std::cout << "[PASS] randomizer: InterpolationPolicy::None marks exactly the "
              << markedCount << " controller-owned ids, and 64 patches leave all of them at "
                 "their defaults\n";
}

void test_randomizer_topologies_are_valid() {
    Randomizer randomizer(4242u);

    GraphTopology seen[64];
    std::size_t distinct = 0;
    bool valid = true;
    std::size_t widest = 0;

    for (int i = 0; i < 500; ++i) {
        const GraphTopology topology = randomizer.nextPatch().topology;
        valid = valid && validateTopology(topology) == GraphError::None;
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
    // The valid set alone cannot tell a draw from a constant: one set would pass every time.
    CHECK(distinct >= 16);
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
        // A patch is two ends; alternate which one is heard, so both get rendered.
        const MorphConfiguration& end = (patchIndex % 2 == 0) ? patch.a : patch.b;
        CoreEngine engine;
        CHECK(engine.create(kRate, kBlock, kChannels));
        end.applyTo(engine);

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

    test::beginAllocationProbe();
    for (int i = 0; i < 512; ++i) {
        randomizer.nextPatch();
    }
    const std::size_t allocations = test::endAllocationProbe();

    CHECK(allocations == 0);
    std::cout << "[PASS] randomizer: 512 patches made " << allocations << " allocations\n";
}

void test_routing_mode_morphs_whole() {
    // 4.4: a mode is a choice, so a morph between any two ends has to land on one of them at
    // every position rather than passing through a routing that does not exist. Every pair of
    // the three modes is travelled at 21 positions, the same travel a host's lane makes.
    const ParameterInfo& info = *getParameterInfo(ParameterId::RoutingMode);
    bool inside = true;
    bool lands = true;
    std::size_t compared = 0;

    for (int from = 0; from <= 2; ++from) {
        for (int to = 0; to <= 2; ++to) {
            for (int step = 0; step <= 20; ++step) {
                const float position = static_cast<float>(step) / 20.0f;
                const float value = interpolateParameter(
                    info.id, static_cast<float>(from), static_cast<float>(to), position);
                inside = inside && std::isfinite(value) && value >= info.minValue &&
                         value <= info.maxValue;
                lands = lands && (std::fabs(value - static_cast<float>(from)) < 1.0e-6f ||
                                  std::fabs(value - static_cast<float>(to)) < 1.0e-6f);
                ++compared;
            }
        }
    }

    CHECK(inside);
    CHECK(lands);
    std::cout << "[PASS] routing mode: " << compared
              << " positions between the nine mode pairs each land on one end\n";
}

void test_scramble_pair_morphs_through_valid_values() {
    // A scramble is a pair, not one end: both are drawn, so the morph between them is where
    // a draw can be valid at each end and invalid in between - a stepped id averaged to a
    // value no choice names, or a level carried past its range by the curve. Every owned id
    // is read at 21 positions, the same travel a host's automation makes.
    bool inside = true;
    bool whole = true;
    std::size_t compared = 0;

    for (std::uint32_t seed = 1; seed <= 8; ++seed) {
        const RandomizedPatch patch = Randomizer(seed).nextPatch();
        for (std::uint32_t index = 0; index < kParameterCount; ++index) {
            const ParameterInfo& info = *getParameterInfo(static_cast<ParameterId>(index));
            if (info.interpolation == InterpolationPolicy::None) {
                continue;
            }
            for (int step = 0; step <= 20; ++step) {
                const float position = static_cast<float>(step) / 20.0f;
                const float value = interpolateParameter(
                    info.id, patch.a.get(info.id), patch.b.get(info.id), position);
                inside = inside && std::isfinite(value) && value >= info.minValue &&
                         value <= info.maxValue;
                if (info.interpolation == InterpolationPolicy::Stepped) {
                    whole = whole && std::fabs(value - std::round(value)) < 1.0e-6f;
                }
                ++compared;
            }
        }
    }

    CHECK(inside);
    CHECK(whole);
    std::cout << "[PASS] scramble: 8 drawn pairs morph through " << compared
              << " values, all inside their ranges and whole where stepped\n";
}
