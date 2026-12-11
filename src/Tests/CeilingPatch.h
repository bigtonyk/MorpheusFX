#pragma once

// The ceiling patch S11 defines (D11), in one place: the stress checks and the benchmark both
// render it, so neither can describe a different "most expensive supported case".
//
// Every parameter except the morph controller's own is taken from its ParameterInfo, so the
// patch moves with the table rather than with a second copy of the values: the top of every
// level, depth, rate and gain, the cutoffs at the bottom where each filter works instead of
// bypassing, and all 24 matrix cells at full weight. The morph controller's own ids are left at
// their defaults - the engine's render does not depend on them - except the position, which is
// put in the middle so both paths are equally audible.

#include "MorphConfiguration.h"
#include "Parameter.h"

#include <cstdint>

namespace MorphFX {
namespace testkit {

inline MorphConfiguration ceilingConfiguration() {
    MorphConfiguration configuration;
    for (std::uint32_t id = 0; id < kParameterCount; ++id) {
        const auto parameterId = static_cast<ParameterId>(id);
        const ParameterInfo* info = getParameterInfo(parameterId);
        if (info == nullptr || info->interpolation == InterpolationPolicy::None) {
            continue;
        }
        configuration.set(parameterId, info->maxValue);
    }

    // A cutoff at the top of its range is each filter's bypass, which is the cheap case.
    configuration.set(ParameterId::FilterCutoffHz,
                     getParameterInfo(ParameterId::FilterCutoffHz)->minValue);
    configuration.set(ParameterId::FeedbackToneA,
                     getParameterInfo(ParameterId::FeedbackToneA)->minValue);
    configuration.set(ParameterId::FeedbackToneB,
                     getParameterInfo(ParameterId::FeedbackToneB)->minValue);
    configuration.set(ParameterId::ReverbDampingHz,
                     getParameterInfo(ParameterId::ReverbDampingHz)->minValue);

    // The LFO's division (4.3) is a choice, and its top - two bars - is the slowest the
    // modulation can run. The ceiling patch is the most expensive case, so it keeps the
    // LFO on its own rate control, where the table's top of 20 Hz is; that is also what the
    // patch rendered before the division existed.
    configuration.set(ParameterId::LfoDivision, 0.0f);

    configuration.set(ParameterId::MorphPosition, 0.5f);

    for (std::uint32_t source = 0; source < kMatrixSourceCount; ++source) {
        for (std::uint32_t destination = 1; destination <= kMatrixDestinationCount;
             ++destination) {
            configuration.matrix.set(source, destination, kMatrixWeightMax);
        }
    }
    return configuration;
}

} // namespace testkit
} // namespace MorphFX
