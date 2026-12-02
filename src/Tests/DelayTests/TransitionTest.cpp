#include "GraphTopology.h"
#include "TestSupport.h"
#include "TransitionPlan.h"

#include <cmath>
#include <initializer_list>
#include <iostream>
#include <limits>

using namespace MorphFX;

namespace {

GraphTopology setOf(std::initializer_list<ModuleType> modules) {
    GraphTopology topology;
    for (const ModuleType module : modules) {
        topology.add(module);
    }
    return topology;
}

/// The default budget, which covers kDualGraphCostRatio and so allows two graphs.
TransitionBudget roomy() {
    return TransitionBudget{};
}

/// A budget that cannot afford the dual-graph crossfade.
TransitionBudget tight() {
    return TransitionBudget{kDualGraphCostRatio - 0.5f};
}

} // namespace

void test_transition_plan_keeps_a_shared_structure_on_one_graph() {
    const GraphTopology delayAndFilter = setOf({ModuleType::DelayA, ModuleType::Filter});

    // A shared structure is parameter-morphed whatever the budget says. Structure is decided
    // before cost, so neither a starved budget nor an unknown one turns a one-graph transition
    // into a crossfade.
    const TransitionBudget budgets[] = {roomy(), tight(),
                                        TransitionBudget{
                                            std::numeric_limits<float>::quiet_NaN()}};
    for (const TransitionBudget budget : budgets) {
        const TransitionPlan plan = planTransition(delayAndFilter, delayAndFilter, budget);
        CHECK(plan.valid);
        CHECK(plan.strategy == MorphStrategy::ParameterMorph);
        // One graph runs and nothing mixes, so the plan never quotes the dual graph's cost.
        CHECK(plan.mode == TransitionMode::SingleGraphSwap);
    }

    std::cout << "[PASS] transition: a shared structure stays a one-graph parameter morph on "
                 "every budget\n";
}

void test_transition_plan_prices_a_crossfade_from_the_budget() {
    const GraphTopology delayAndFilter = setOf({ModuleType::DelayA, ModuleType::Filter});
    const GraphTopology withLfo =
        setOf({ModuleType::DelayA, ModuleType::Filter, ModuleType::Lfo});

    const TransitionPlan afford = planTransition(delayAndFilter, withLfo, roomy());
    CHECK(afford.valid);
    CHECK(afford.strategy == MorphStrategy::TopologyCrossfade);
    CHECK(afford.mode == TransitionMode::DualGraphCrossfade);

    const TransitionPlan starved = planTransition(delayAndFilter, withLfo, tight());
    CHECK(starved.valid);
    CHECK(starved.strategy == MorphStrategy::TopologyCrossfade);
    CHECK(starved.mode == TransitionMode::SingleGraphSwap);
    // The same budget answers the same way in the decision it delegates to, so a second
    // threshold cannot appear here.
    CHECK(starved.mode == chooseTransitionMode(tight()));

    std::cout << "[PASS] transition: only a differing structure pays for a crossfade, in the "
                 "mode the budget allows\n";
}

void test_transition_plan_refuses_an_invalid_set() {
    const GraphTopology delayAndFilter = setOf({ModuleType::DelayA, ModuleType::Filter});
    const GraphTopology empty;
    const GraphTopology crossAlone = setOf({ModuleType::CrossFeedback});

    const TransitionPlan missingFrom = planTransition(empty, delayAndFilter, roomy());
    CHECK(!missingFrom.valid);
    CHECK(missingFrom.strategy != MorphStrategy::ParameterMorph);

    const TransitionPlan missingTo = planTransition(delayAndFilter, crossAlone, roomy());
    CHECK(!missingTo.valid);
    CHECK(missingTo.mode == TransitionMode::SingleGraphSwap);

    // Equal is not valid: two identical invalid sets are still refused, because a parameter
    // morph writes into both graphs and neither could be prepared.
    const TransitionPlan bothEmpty = planTransition(empty, empty, roomy());
    CHECK(!bothEmpty.valid);
    CHECK(bothEmpty.strategy != MorphStrategy::ParameterMorph);

    std::cout << "[PASS] transition: an invalid set is refused rather than morphed, even when "
                 "the two sets match\n";
}
