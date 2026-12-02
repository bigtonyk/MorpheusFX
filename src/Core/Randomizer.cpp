#include "Randomizer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace MorphFX {

namespace {

// The odds a module type is drawn, as one in two. Half keeps small and full sets equally
// likely, and validateTopology()'s refusals are repaired below rather than drawn again.
constexpr std::uint32_t kModuleDrawBound = 2;

} // namespace

Randomizer::Randomizer(std::uint32_t seed)
    : m_seed(seed)
    , m_state(static_cast<std::uint64_t>(seed)) {}

std::uint64_t Randomizer::nextWord() {
    // SplitMix64: unsigned 64-bit arithmetic only, so one seed draws one sequence on every
    // platform and no library distribution is involved.
    m_state += 0x9E3779B97F4A7C15ull;
    std::uint64_t word = m_state;
    word = (word ^ (word >> 30)) * 0xBF58476D1CE4E5B9ull;
    word = (word ^ (word >> 27)) * 0x94D049BB133111EBull;
    return word ^ (word >> 31);
}

std::uint32_t Randomizer::nextBelow(std::uint32_t bound) {
    if (bound <= 1) {
        return 0;
    }
    // Modulo bias is one part in 2^32 at worst, far below anything a patch can express; a
    // rejection loop would buy an exactness this generator has no use for.
    return static_cast<std::uint32_t>(nextWord() % bound);
}

float Randomizer::nextUnit() {
    // The top 24 bits: exactly representable in a float, and in [0, 1).
    return static_cast<float>(nextWord() >> 40) * 0x1p-24f;
}

float Randomizer::drawValue(const ParameterInfo& info) {
    if (info.interpolation == InterpolationPolicy::Stepped) {
        // A choice between whole values: draw one of them, not a fraction of the way between.
        const auto steps =
            static_cast<std::uint32_t>(std::lround(info.maxValue - info.minValue)) + 1u;
        return info.minValue + static_cast<float>(nextBelow(steps));
    }
    if (info.normalisation == NormalisationCurve::Logarithmic) {
        // Even steps of ratio, the travel the host draws for this parameter.
        return info.minValue * std::pow(info.maxValue / info.minValue, nextUnit());
    }
    return info.minValue + nextUnit() * (info.maxValue - info.minValue);
}

void Randomizer::fill(MorphConfiguration& configuration) {
    for (std::uint32_t index = 0; index < kParameterCount; ++index) {
        const ParameterInfo* info = getParameterInfo(static_cast<ParameterId>(index));
        // InterpolationPolicy::None is the morph controller's marker - the table already says a
        // morph must not write those ids - so the controller's ids are skipped by policy here
        // rather than by a second list that could drift from the table.
        if (info == nullptr || info->interpolation == InterpolationPolicy::None) {
            continue;
        }
        configuration.set(info->id, drawValue(*info));
    }
}

GraphTopology Randomizer::drawTopology() {
    GraphTopology topology;
    for (std::size_t index = 0; index < kModuleCount; ++index) {
        if (nextBelow(kModuleDrawBound) == 1) {
            topology.add(static_cast<ModuleType>(index));
        }
    }

    // Repair rather than redraw: each refusal names the module that fixes it, so adding that
    // module is the smallest change that makes the set valid.
    if (topology.size() == 0) {
        topology.add(ModuleType::DelayA);
    }
    if (topology.has(ModuleType::CrossFeedback)) {
        topology.add(ModuleType::DelayA);
        topology.add(ModuleType::DelayB);
    }
    if (topology.has(ModuleType::Lfo) &&
        !(topology.has(ModuleType::DelayA) || topology.has(ModuleType::DelayB))) {
        topology.add(ModuleType::DelayA);
    }

    // The repairs restate validateTopology()'s rules, so the answer is checked rather than
    // assumed: a rule the repair does not know about falls back to the full set, and the checks
    // confirm every draw is accepted.
    if (validateTopology(topology) == GraphError::None) {
        return topology;
    }
    return GraphTopology::full();
}

RandomizedPatch Randomizer::nextPatch() {
    RandomizedPatch patch;
    patch.topology = drawTopology();
    fill(patch.a);
    fill(patch.b);
    return patch;
}

} // namespace MorphFX
