#include "TransitionPlan.h"

namespace MorphFX {

TransitionPlan planTransition(const GraphTopology& from, const GraphTopology& to,
                              const TransitionBudget& budget) {
    const MorphDecision decision = decideMorph(from, to);

    TransitionPlan plan;
    plan.valid = decision.valid;
    plan.strategy = decision.strategy;
    if (!plan.valid || plan.strategy == MorphStrategy::ParameterMorph) {
        // One graph, or nothing at all: either way no mix runs, so the one-graph cost path is
        // what the plan reports rather than a two-graph mode it would never use.
        plan.mode = TransitionMode::SingleGraphSwap;
        return plan;
    }
    plan.mode = chooseTransitionMode(budget);
    return plan;
}

} // namespace MorphFX
