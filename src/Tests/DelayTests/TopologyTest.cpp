#include "GraphTopology.h"
#include "TestSupport.h"

#include <cstddef>
#include <iostream>

namespace {

using MorphFX::GraphError;
using MorphFX::GraphTopology;
using MorphFX::ModuleType;

GraphTopology delayAndFilter() {
    GraphTopology topology;
    topology.add(ModuleType::DelayA);
    topology.add(ModuleType::Filter);
    return topology;
}

} // namespace

void test_graph_topology_validation() {
    // Nothing to process.
    CHECK(MorphFX::validateTopology(GraphTopology{}) == GraphError::NoModules);

    // Every module the engine has is a valid graph.
    const GraphTopology full = GraphTopology::full();
    CHECK(MorphFX::validateTopology(full) == GraphError::None);
    CHECK(full.size() == MorphFX::kModuleCount);

    // A single delay is usable.
    GraphTopology singleDelay;
    CHECK(singleDelay.add(ModuleType::DelayA));
    CHECK(MorphFX::validateTopology(singleDelay) == GraphError::None);

    // A filter on its own is valid: the engine can be configured with both delay
    // times at zero, so "filter only" is a representable program.
    GraphTopology filterOnly;
    filterOnly.add(ModuleType::Filter);
    CHECK(MorphFX::validateTopology(filterOnly) == GraphError::None);

    // Cross feedback needs both paths to feed back into.
    GraphTopology crossAlone;
    crossAlone.add(ModuleType::CrossFeedback);
    CHECK(MorphFX::validateTopology(crossAlone) == GraphError::CrossFeedbackNeedsBothDelays);

    GraphTopology crossOnePath;
    crossOnePath.add(ModuleType::DelayA);
    crossOnePath.add(ModuleType::CrossFeedback);
    CHECK(MorphFX::validateTopology(crossOnePath) ==
          GraphError::CrossFeedbackNeedsBothDelays);

    GraphTopology crossBothPaths;
    crossBothPaths.add(ModuleType::DelayA);
    crossBothPaths.add(ModuleType::DelayB);
    crossBothPaths.add(ModuleType::CrossFeedback);
    CHECK(MorphFX::validateTopology(crossBothPaths) == GraphError::None);

    // The LFO needs a delay time to modulate.
    GraphTopology lfoAlone;
    lfoAlone.add(ModuleType::Lfo);
    CHECK(MorphFX::validateTopology(lfoAlone) == GraphError::ModulationNeedsDelay);

    GraphTopology lfoWithDelay;
    lfoWithDelay.add(ModuleType::DelayB);
    lfoWithDelay.add(ModuleType::Lfo);
    CHECK(MorphFX::validateTopology(lfoWithDelay) == GraphError::None);

    // add() is the only way in, and it refuses modules the engine does not have.
    GraphTopology guarded;
    CHECK(!guarded.add(static_cast<ModuleType>(9)));
    CHECK(guarded.size() == 0);

    std::cout << "[PASS] topology: validation covers the empty, delay and modulation "
                 "rules\n";
}

void test_graph_compatibility_decision() {
    // Topology is a set: the order modules were added in is not part of identity.
    GraphTopology filterAndDelay;
    filterAndDelay.add(ModuleType::Filter);
    filterAndDelay.add(ModuleType::DelayA);
    CHECK(delayAndFilter() == filterAndDelay);
    CHECK(!(delayAndFilter() != filterAndDelay));

    const MorphFX::MorphDecision same = MorphFX::decideMorph(delayAndFilter(), filterAndDelay);
    CHECK(same.valid);
    CHECK(same.strategy == MorphFX::MorphStrategy::ParameterMorph);

    GraphTopology withLfo = delayAndFilter();
    withLfo.add(ModuleType::Lfo);
    const MorphFX::MorphDecision different =
        MorphFX::decideMorph(delayAndFilter(), withLfo);
    CHECK(different.valid);
    CHECK(different.strategy == MorphFX::MorphStrategy::TopologyCrossfade);

    // Invalid input never selects parameter morphing: the crossfade does not rely
    // on the two graphs sharing structure, so it is the safe fallback.
    const MorphFX::MorphDecision invalid = MorphFX::decideMorph(delayAndFilter(), GraphTopology{});
    CHECK(!invalid.valid);
    CHECK(invalid.strategy == MorphFX::MorphStrategy::TopologyCrossfade);
    CHECK(MorphFX::validateTopology(GraphTopology{}) == GraphError::NoModules);

    std::cout << "[PASS] topology: compatibility picks parameter morph or crossfade\n";
}
