#include "CoreEngine.h"
#include "DelayLine.h"
#include "GraphTopology.h"
#include "TestSupport.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <vector>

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

void test_graph_repair_finds_a_valid_set() {
    // Every set the draw can produce: the 2^8 subsets of the eight modules. An exhaustive
    // sweep, not a sample, is what lets the randomizer hand back a repaired set without a
    // fallback - the repair is total over its input space, not correct for the sets a check
    // happened to draw.
    const std::uint32_t combinations = 1u << MorphFX::kModuleCount;
    std::uint32_t refused = 0;
    bool allValid = true;
    bool idempotent = true;

    for (std::uint32_t mask = 0; mask < combinations; ++mask) {
        GraphTopology topology;
        for (std::size_t index = 0; index < MorphFX::kModuleCount; ++index) {
            if ((mask & (1u << index)) != 0u) {
                topology.add(static_cast<ModuleType>(index));
            }
        }
        if (MorphFX::validateTopology(topology) != GraphError::None) {
            ++refused;
        }
        const GraphTopology repaired = MorphFX::repairTopology(topology);
        allValid = allValid && MorphFX::validateTopology(repaired) == GraphError::None;
        idempotent = idempotent && MorphFX::repairTopology(repaired) == repaired;
    }

    CHECK(allValid);
    CHECK(idempotent);
    std::cout << "[PASS] topology: of " << combinations << " module sets, " << refused
              << " needed repair, and every repaired set validates and repairs to itself\n";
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

void test_engine_builds_the_set() {
    constexpr int rate = 48000;

    GraphTopology set;
    set.add(ModuleType::DelayA);
    set.add(ModuleType::TapDelay);

    MorphFX::CoreEngine engine;
    CHECK(engine.create(rate, 64, 2, set));
    CHECK(engine.getTopology() == set);
    CHECK(engine.hasModule(ModuleType::DelayA));
    CHECK(!engine.hasModule(ModuleType::DelayB));

    // The bytes are the set's, not the format's: a graph pays for the modules it names.
    const std::size_t expected = MorphFX::CoreEngine::moduleBytesFor(rate, 2, set);
    CHECK(expected > 0);
    CHECK(engine.getModuleBytes() == expected);
    CHECK(expected < MorphFX::CoreEngine::moduleBytesFor(rate, 2));

    // A set the validator refuses is refused the way an over-budget format is: nothing is
    // written and the running engine keeps its graph.
    const std::size_t before = engine.getModuleBytes();
    CHECK(!engine.prepare(rate, 64, 2, GraphTopology{}));
    CHECK(engine.isPrepared());
    CHECK(engine.getModuleBytes() == before);
    CHECK(engine.getTopology() == set);

    // A set that leaves a module out gives its buffers back: the engine keeps one object per
    // module, but only the present ones own a line.
    GraphTopology narrower;
    narrower.add(ModuleType::DelayA);
    CHECK(engine.prepare(rate, 64, 2, narrower));
    CHECK(engine.getModuleBytes() == MorphFX::CoreEngine::moduleBytesFor(rate, 2, narrower));
    CHECK(engine.getModuleBytes() < before);

    std::cout << "[PASS] topology: the engine builds the set, refuses an invalid one and gives "
                 "buffers back\n";
}

void test_engine_set_is_heard() {
    constexpr int rate = 48000;
    constexpr int block = 2048;

    GraphTopology bothPaths;
    bothPaths.add(ModuleType::DelayA);
    bothPaths.add(ModuleType::DelayB);

    GraphTopology aOnly;
    aOnly.add(ModuleType::DelayA);

    const auto render = [](const GraphTopology& set, float morph) {
        MorphFX::CoreEngine engine;
        std::vector<float> buffer(static_cast<std::size_t>(block) * 2, 0.0f);
        if (!engine.create(rate, block, 2, set)) {
            return buffer;
        }
        engine.setParameter(MorphFX::ParameterId::DelayTimeAMs, 10.0f);
        engine.setParameter(MorphFX::ParameterId::DelayTimeBMs, 20.0f);
        engine.setParameter(MorphFX::ParameterId::FeedbackA, 0.0f);
        engine.setParameter(MorphFX::ParameterId::FeedbackB, 0.0f);
        engine.setParameter(MorphFX::ParameterId::CrossFeedback, 0.0f);
        engine.setParameter(MorphFX::ParameterId::ModFxLevel, 1.0f);
        engine.setParameter(MorphFX::ParameterId::EchoFxLevel, 1.0f);
        engine.setParameter(MorphFX::ParameterId::Mix, 1.0f);
        engine.setParameter(MorphFX::ParameterId::MorphPosition, morph);
        buffer[0] = 1.0f;
        buffer[1] = 1.0f;
        engine.process(buffer.data(), buffer.data(), block);
        return buffer;
    };

    const std::size_t atA = static_cast<std::size_t>(0.010 * rate) * 2;
    const std::size_t atB = static_cast<std::size_t>(0.020 * rate) * 2;

    // At either end the full set plays that end's path; the graph without B has no B to play.
    const std::vector<float> fullAtA = render(bothPaths, 0.0f);
    const std::vector<float> fullAtB = render(bothPaths, 1.0f);
    const std::vector<float> aAtA = render(aOnly, 0.0f);
    const std::vector<float> aAtB = render(aOnly, 1.0f);
    CHECK(std::abs(fullAtA[atA]) > 0.1f);
    CHECK(std::abs(fullAtB[atB]) > 0.1f);
    CHECK(std::abs(aAtA[atA]) > 0.1f);
    CHECK(aAtB[atB] == 0.0f);

    std::cout << "[PASS] topology: an absent path is not built, so it contributes nothing\n";
}

void test_engine_set_latency() {
    GraphTopology withPitch;
    withPitch.add(ModuleType::DelayA);
    withPitch.add(ModuleType::Pitch);

    GraphTopology withoutPitch;
    withoutPitch.add(ModuleType::DelayA);

    std::vector<float> block(64 * 2, 0.0f);

    MorphFX::CoreEngine engaged;
    CHECK(engaged.create(48000, 64, 2, withPitch));
    engaged.setParameter(MorphFX::ParameterId::PitchLevel, 1.0f);
    engaged.process(block.data(), block.data(), 64);
    CHECK(engaged.getLatencySamples() == 2400);

    MorphFX::CoreEngine absent;
    CHECK(absent.create(48000, 64, 2, withoutPitch));
    absent.setParameter(MorphFX::ParameterId::PitchLevel, 1.0f);
    absent.process(block.data(), block.data(), 64);
    CHECK(absent.getLatencySamples() == 0);

    std::cout << "[PASS] topology: the reported latency follows the shifter's presence\n";
}

void test_engine_set_budget() {
    GraphTopology filterOnly;
    filterOnly.add(ModuleType::Filter);
    const GraphTopology full = GraphTopology::full();

    // 384 kHz stereo: the two path lines alone cross the ceiling, while a filter-only set
    // holds only the always-prepared tape-stop line - so the budget answers for the set it
    // is asked about (14.1).
    const std::size_t tapeLine =
        MorphFX::DelayLine::bytesFor(384000, MorphFX::CoreEngine::kMaxTapeStopMs, 2);
    CHECK(!MorphFX::CoreEngine::fitsBudget(384000, 2, full));
    CHECK(MorphFX::CoreEngine::fitsBudget(384000, 2, filterOnly));
    CHECK(MorphFX::CoreEngine::moduleBytesFor(384000, 2, filterOnly) == tapeLine);

    MorphFX::CoreEngine refused;
    CHECK(!refused.create(384000, 64, 2, full));
    CHECK(!refused.isPrepared());

    MorphFX::CoreEngine small;
    CHECK(small.create(384000, 64, 2, filterOnly));
    CHECK(small.getModuleBytes() == tapeLine);

    std::cout << "[PASS] topology: the memory ceiling is measured per set\n";
}
