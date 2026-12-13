#pragma once

#include "GraphTopology.h"
#include "MorphConfiguration.h"
#include "Parameter.h"

#include <cstdint>

namespace MorphFX {

/// @brief A patch a randomizer drew: a valid module set and its two morph ends.
///
/// One topology for both ends on purpose - a randomized patch then morphs parameters rather
/// than crossfading two graphs, which is the cheaper transition the budget already covers.
struct RandomizedPatch {
    GraphTopology topology;
    MorphConfiguration a;
    MorphConfiguration b;
};

/// @brief Deterministic, constrained random generation of patches (Phase 4 S8, D7).
///
/// Every bound comes from the data that already states it, so there is no second table to
/// drift: a value is drawn through `denormaliseParameter()`, which is the travel the table's
/// own curve describes, a stepped parameter is drawn as one of its whole values, and the module
/// set is whatever the draw yields, repaired by `repairTopology()` until `validateTopology()`
/// accepts it. The parameters whose interpolation is `InterpolationPolicy::None` are the morph
/// controller's - the table already says a morph must not write them - so they are skipped by
/// policy rather than by a list of ids, and one that becomes controller-owned needs no edit
/// here.
///
/// Deterministic from a seed: the same seed draws the same patches on every platform, because
/// the generator is SplitMix64 over unsigned 64-bit arithmetic and uses no library
/// distribution.
///
/// Control thread only, and it allocates nothing: a patch is a fixed-size value.
class Randomizer {
public:
    explicit Randomizer(std::uint32_t seed);

    /// @brief Draw one patch: a valid module set and two ends inside every range.
    RandomizedPatch nextPatch();

    /// @brief One level for the matrix's drawn row (8.2) at a step, in [-1, 1).
    ///
    /// A pure function of the step and the seed, so the audio thread runs no generator and
    /// two engines agree. The finalizer is a bijection, and the step enters it once, so the
    /// row has no table to wrap and repeats only when the 64-bit step count wraps.
    static float levelAt(std::uint64_t step, std::uint32_t seed);

private:
    /// @brief One SplitMix64 word.
    std::uint64_t nextWord();
    /// @return a uniform value in [0, bound), 0 for a bound of at most 1
    std::uint32_t nextBelow(std::uint32_t bound);
    /// @return a uniform value in [0, 1)
    float nextUnit();
    /// @brief The module set, repaired until validateTopology() accepts it.
    GraphTopology drawTopology();
    /// @brief One end: every parameter the generator owns, drawn inside its range.
    void fill(MorphConfiguration& configuration);
    /// @brief One parameter's value inside [minValue, maxValue].
    float drawValue(const ParameterInfo& info);

    std::uint64_t m_state;
};

} // namespace MorphFX
