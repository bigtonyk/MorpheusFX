#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace MorphFX {

/// @brief A processing module the core engine provides.
enum class ModuleType : std::uint8_t {
    DelayA = 0,
    DelayB = 1,
    CrossFeedback = 2,
    Lfo = 3,
    Filter = 4,
    /// A third delay line with a tap: two read heads on one line, its own feedback and one
    /// output level. Standalone - it needs neither of the other delays and no cross-feed.
    TapDelay = 5,
    /// A four-line feedback delay network (Phase 4 S5b). It needs no delay line and no
    /// cross-feed, so a graph may consist of it alone; the network's own lines are the module.
    Reverb = 6,
    /// The two-head pitch shifter (Phase 4 S6). Its own line is the module, and it needs no
    /// delay path and no cross-feed, so a graph may consist of it alone.
    Pitch = 7,
    Count = 8
};

inline constexpr std::size_t kModuleCount = static_cast<std::size_t>(ModuleType::Count);

/// @brief Why a graph description was rejected; None means valid.
enum class GraphError : std::uint8_t {
    None = 0,
    NoModules,                    ///< nothing to process
    CrossFeedbackNeedsBothDelays, ///< no second path to feed back into
    ModulationNeedsDelay          ///< the LFO has no delay time to modulate
};

/// @brief The set of modules a configuration uses.
///
/// A set, not an ordered graph: the engine's processing order is fixed, so which
/// modules are present is the whole difference a topology can express today. It
/// is a fixed-size bit mask, so copying or comparing one never allocates, and
/// add() refuses anything outside ModuleType, so a topology cannot hold a module
/// the engine does not have.
class GraphTopology {
public:
    GraphTopology() = default;

    /// @brief Every module the engine provides.
    static GraphTopology full();

    /// @return false for a module outside the supported set
    bool add(ModuleType module);

    bool has(ModuleType module) const;

    std::size_t size() const;

    bool operator==(const GraphTopology& other) const { return m_mask == other.m_mask; }
    bool operator!=(const GraphTopology& other) const { return !(*this == other); }

private:
    std::uint32_t m_mask{0};
};

/// @brief The name a document writes for a module (`delayA`, `crossFeedback`, `tapDelay`, ...).
///
/// The schema's spelling, in `ModuleType` order: a document names modules, because a person
/// reading one should see which modules it means and a mask's bit order is an implementation
/// detail the schema has never exposed (S12a).
const char* moduleName(ModuleType module);

/// @brief Parse a name moduleName() writes.
///
/// Case-sensitive, because a document is data rather than a label the reader may reinterpret.
/// @return false for a name this build does not know
bool moduleTypeFromName(std::string_view name, ModuleType& out);

/// @brief Check a graph description before it is used or morphed.
///
/// Only reachable states are checked, because add() is the only way to build
/// one: something must be present, cross feedback needs both delay paths, and
/// modulation needs a delay time to act on.
GraphError validateTopology(const GraphTopology& topology);

/// @brief Make a description valid by adding the modules the validator's refusal names.
///
/// The repair reads validateTopology() rather than restating its rules, so a rule added there
/// is a case added here and the two cannot drift. Each refusal is cleared by adding a delay
/// path, so one pass suffices; a check confirms that over every subset of the modules, and is
/// what holds the pair together if the validator grows a rule.
///
/// @param topology the set to repair; a valid one is returned unchanged
/// @return a valid set holding every module the input held
GraphTopology repairTopology(GraphTopology topology);

/// @brief How two configurations should be morphed.
enum class MorphStrategy : std::uint8_t {
    ParameterMorph = 0,    ///< same modules: interpolate one graph's parameters
    TopologyCrossfade = 1  ///< different modules: run both graphs and crossfade
};

/// @brief Decision for a transition between two topologies.
struct MorphDecision {
    MorphStrategy strategy{MorphStrategy::TopologyCrossfade};

    /// Both descriptions are valid, so the strategy is a real choice rather than
    /// the safe fallback. An invalid description cannot be parameter-morphed
    /// safely, and a crossfade does not depend on shared structure.
    bool valid{false};
};

MorphDecision decideMorph(const GraphTopology& a, const GraphTopology& b);

} // namespace MorphFX
