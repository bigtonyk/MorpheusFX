#include "GraphTopology.h"

#include <bit>

namespace MorphFX {

namespace {

bool isKnownModule(ModuleType module) {
    return static_cast<std::uint8_t>(module) < kModuleCount;
}

std::uint32_t bitFor(ModuleType module) {
    return 1u << static_cast<std::uint8_t>(module);
}

/// The schema's spelling of each module, in ModuleType order.
constexpr const char* kModuleNames[] = {"delayA", "delayB", "crossFeedback", "lfo",
                                        "filter", "tapDelay", "reverb",    "pitch"};

static_assert(sizeof(kModuleNames) / sizeof(kModuleNames[0]) == kModuleCount,
              "every module has exactly one name");

} // namespace

const char* moduleName(ModuleType module) {
    if (!isKnownModule(module)) {
        return "";
    }
    return kModuleNames[static_cast<std::size_t>(module)];
}

bool moduleTypeFromName(std::string_view name, ModuleType& out) {
    for (std::size_t i = 0; i < kModuleCount; ++i) {
        if (name == kModuleNames[i]) {
            out = static_cast<ModuleType>(i);
            return true;
        }
    }
    return false;
}

GraphTopology GraphTopology::full() {
    GraphTopology topology;
    for (std::size_t i = 0; i < kModuleCount; ++i) {
        topology.add(static_cast<ModuleType>(i));
    }
    return topology;
}

bool GraphTopology::add(ModuleType module) {
    if (!isKnownModule(module)) {
        return false;
    }
    m_mask |= bitFor(module);
    return true;
}

bool GraphTopology::has(ModuleType module) const {
    return isKnownModule(module) && (m_mask & bitFor(module)) != 0u;
}

std::size_t GraphTopology::size() const {
    return static_cast<std::size_t>(std::popcount(m_mask));
}

GraphError validateTopology(const GraphTopology& topology) {
    if (topology.size() == 0) {
        return GraphError::NoModules;
    }

    const bool delayA = topology.has(ModuleType::DelayA);
    const bool delayB = topology.has(ModuleType::DelayB);

    if (topology.has(ModuleType::CrossFeedback) && !(delayA && delayB)) {
        return GraphError::CrossFeedbackNeedsBothDelays;
    }
    if (topology.has(ModuleType::Lfo) && !(delayA || delayB)) {
        return GraphError::ModulationNeedsDelay;
    }
    // Reverb is deliberately absent here: its own four lines are the module, so a graph may
    // consist of it alone, like the tap.

    return GraphError::None;
}

GraphTopology repairTopology(GraphTopology topology) {
    // One pass, in the order the validator checks, is enough: each refusal names the modules
    // that clear it, every fix is additive, and cross feedback is decided before modulation, so
    // the delay pair added for one also gives the LFO its delay. Nothing loops, so a rule this
    // switch does not name returns the set as it is and the sweep below fails rather than the
    // control thread spinning.
    switch (validateTopology(topology)) {
    case GraphError::None:
        break;
    case GraphError::NoModules:
        topology.add(ModuleType::DelayA);
        break;
    case GraphError::CrossFeedbackNeedsBothDelays:
        topology.add(ModuleType::DelayA);
        topology.add(ModuleType::DelayB);
        break;
    case GraphError::ModulationNeedsDelay:
        topology.add(ModuleType::DelayA);
        break;
    }
    return topology;
}

MorphDecision decideMorph(const GraphTopology& a, const GraphTopology& b) {
    MorphDecision decision;
    decision.valid =
        validateTopology(a) == GraphError::None && validateTopology(b) == GraphError::None;
    decision.strategy = (decision.valid && a == b) ? MorphStrategy::ParameterMorph
                                                   : MorphStrategy::TopologyCrossfade;
    return decision;
}

} // namespace MorphFX
