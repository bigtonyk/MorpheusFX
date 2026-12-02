#pragma once

#include "GraphCrossfade.h"
#include "GraphTopology.h"

namespace MorphFX {

/// @brief What a transition between two topologies should do (Phase 4 S9).
struct TransitionPlan {
    /// False when a topology is invalid: nothing should run, and the strategy and mode are
    /// the safe fallback rather than a choice.
    bool valid{false};
    /// Parameter morph for two valid sets that match, a topology crossfade otherwise.
    MorphStrategy strategy{MorphStrategy::TopologyCrossfade};
    /// The mode that runs: the crossfade mode the budget allows, or SingleGraphSwap for a
    /// parameter morph, because one graph runs and nothing mixes.
    TransitionMode mode{TransitionMode::SingleGraphSwap};
};

/// @brief The whole transition decision: which strategy, and for a crossfade which mode.
///
/// Hybrid in the DSP specification's sense (section 5): shared structure is parameter-morphed -
/// one graph, whatever the budget - and two graphs run only when the module sets differ, in the
/// mode the budget allows. Structure is decided before cost, so a budget that cannot afford two
/// graphs does not turn a shared-structure change into a crossfade, and a generous one does not
/// make it pay for two.
///
/// This is not a partial hybrid - morphing the shared modules while fading only the difference.
/// That needs a union graph and a per-module bypass, and not every module is level-gated, so it
/// is a later decision this plan would be built on.
///
/// @param from the topology playing now
/// @param to the topology being moved to
/// @param budget the CPU a transition may cost, in units of one graph
/// @return the plan; invalid when either topology is rejected by validateTopology()
TransitionPlan planTransition(const GraphTopology& from, const GraphTopology& to,
                              const TransitionBudget& budget);

} // namespace MorphFX
