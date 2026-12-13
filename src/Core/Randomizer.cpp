#include "Randomizer.h"

#include <cmath>
#include <cstddef>

namespace MorphFX {

Randomizer::Randomizer(std::uint32_t seed)
    : m_state(seed) {}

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

float Randomizer::levelAt(std::uint64_t step, std::uint32_t seed) {
    // Counter-based SplitMix64: the step stands in for the generator's state, so a level
    // costs no state and a far step is a direct lookup. The finalizer is a bijection on 64-bit
    // words, so the sequence repeats only when the step count wraps.
    std::uint64_t word = step * 0x9E3779B97F4A7C15ull + seed;
    word = (word ^ (word >> 30)) * 0xBF58476D1CE4E5B9ull;
    word = (word ^ (word >> 27)) * 0x94D049BB133111EBull;
    word ^= word >> 31;
    // The top 24 bits, exactly representable in a float and in [0, 1), then to [-1, 1).
    return static_cast<float>(word >> 40) * 0x1p-24f * 2.0f - 1.0f;
}

float Randomizer::drawValue(const ParameterInfo& info) {
    if (info.interpolation == InterpolationPolicy::Stepped) {
        // A choice between whole values: draw one of them, not a fraction of the way between.
        // A stepped id's range spans whole numbers, so its span is its count of choices.
        const auto steps =
            static_cast<std::uint32_t>(std::lround(info.maxValue - info.minValue)) + 1u;
        return info.minValue + static_cast<float>(nextBelow(steps));
    }
    // The value the host's own travel maps this point to: even steps of ratio where the table
    // draws a logarithmic curve, even steps of value where it does not, and clamped to the
    // same range the check reads.
    return denormaliseParameter(info.id, nextUnit());
}

void Randomizer::fill(MorphConfiguration& configuration) {
    for (std::uint32_t index = 0; index < kParameterCount; ++index) {
        // Every id below Count has a table row - Parameter.cpp asserts it at compile time - so
        // the lookup cannot fail. InterpolationPolicy::None is the morph controller's marker,
        // and the table already says a morph must not write those ids, so they are skipped by
        // policy rather than by a second list that could drift from the table.
        const ParameterInfo& info = *getParameterInfo(static_cast<ParameterId>(index));
        if (info.interpolation != InterpolationPolicy::None) {
            configuration.set(info.id, drawValue(info));
        }
    }
}

GraphTopology Randomizer::drawTopology() {
    GraphTopology topology;
    for (std::size_t index = 0; index < kModuleCount; ++index) {
        // Even odds per module, then repaired rather than redrawn: a refused set costs a repair
        // and the draw stays uniform over the sets it can produce.
        if (nextBelow(2) == 1) {
            topology.add(static_cast<ModuleType>(index));
        }
    }
    return repairTopology(topology);
}

RandomizedPatch Randomizer::nextPatch() {
    RandomizedPatch patch;
    patch.topology = drawTopology();
    fill(patch.a);
    fill(patch.b);
    return patch;
}

} // namespace MorphFX
