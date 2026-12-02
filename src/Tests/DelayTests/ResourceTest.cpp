#include "CoreEngine.h"
#include "DelayLine.h"
#include "GraphStateHandoff.h"
#include "PitchShifter.h"
#include "ReverbNetwork.h"
#include "TestSupport.h"

#include <cstddef>
#include <iostream>
#include <vector>

using namespace MorphFX;

namespace {

/// The figures the Phase 4 records measured at 192 kHz stereo, one per module: the path lines
/// (S5b), the tap's shorter line (S2), the reverb's four lines (S5b) and the shifter's line
/// (S6). The budget plans from these numbers, so the checks pin them rather than the formula.
constexpr std::size_t kPathLineBytes = 3'072'032;
constexpr std::size_t kTapLineBytes = 768'032;
constexpr std::size_t kReverbBytes = 273'536;
constexpr std::size_t kPitchBytes = 153'632;
constexpr std::size_t kEngineAt192k = 7'339'264;
constexpr std::size_t kEngineHeadroomAt192k = 1'049'344;
constexpr std::size_t kTransitionLeftAt192k = 2'098'688;

/// An impulse on every channel, rendered through the engine as it stands.
std::vector<float> renderImpulse(CoreEngine& engine, int frames, int channels) {
    const std::size_t samples = static_cast<std::size_t>(frames) *
                                static_cast<std::size_t>(channels);
    std::vector<float> input(samples, 0.0f);
    for (int ch = 0; ch < channels; ++ch) {
        input[static_cast<std::size_t>(ch)] = 1.0f;
    }
    std::vector<float> output(samples, 0.0f);
    engine.process(input.data(), output.data(), frames);
    return output;
}

} // namespace

void test_resource_bytes_match_the_recorded_figures() {
    CHECK(DelayLine::bytesFor(192000, CoreEngine::kMaxDelayMs, 2) == kPathLineBytes);
    CHECK(DelayLine::bytesFor(192000, CoreEngine::kMaxTapDelayMs, 2) == kTapLineBytes);
    CHECK(ReverbNetwork::bytesFor(192000, 2) == kReverbBytes);
    CHECK(PitchShifter::bytesFor(192000, 2) == kPitchBytes);

    // A plan before allocation, a module set measured after it: one number.
    CHECK(CoreEngine::moduleBytesFor(192000, 2) == kEngineAt192k);

    CoreEngine engine;
    CHECK(engine.getModuleBytes() == 0);
    CHECK(engine.create(192000, 64, 2));
    CHECK(engine.getModuleBytes() == kEngineAt192k);
    CHECK(engine.getReverbBufferBytes() == kReverbBytes);
    CHECK(engine.getPitchBufferBytes() == kPitchBytes);

    engine.release();
    CHECK(engine.getModuleBytes() == 0);

    std::cout << "[PASS] resources: 192 kHz stereo is " << CoreEngine::moduleBytesFor(192000, 2)
              << " bytes of module buffers, the S5b/S6 record's figure\n";
}

void test_resource_budget_holds_the_recorded_formats() {
    CHECK(CoreEngine::fitsBudget(44100, 2));
    CHECK(CoreEngine::fitsBudget(48000, 2));
    CHECK(CoreEngine::fitsBudget(192000, 2));
    CHECK(CoreEngine::kEngineBudgetBytes - CoreEngine::moduleBytesFor(192000, 2) ==
          kEngineHeadroomAt192k);

    // The transition ceiling is the engine's doubled, because that pairing is the decision;
    // two engines at 192 kHz leave the figure the S6 record states.
    CHECK(CoreEngine::kTransitionBudgetBytes == 2 * CoreEngine::kEngineBudgetBytes);
    CHECK(CoreEngine::kTransitionBudgetBytes - 2 * CoreEngine::moduleBytesFor(192000, 2) ==
          kTransitionLeftAt192k);

    // The format, not the module set, is what moves: mono at twice the rate fits where stereo
    // at that rate does not.
    CHECK(CoreEngine::fitsBudget(384000, 1));
    CHECK(!CoreEngine::fitsBudget(384000, 2));
    CHECK(!CoreEngine::fitsBudget(220500, 2));

    std::cout << "[PASS] resources: the budget leaves "
              << CoreEngine::kEngineBudgetBytes - CoreEngine::moduleBytesFor(192000, 2)
              << " bytes in one engine and "
              << CoreEngine::kTransitionBudgetBytes - 2 * CoreEngine::moduleBytesFor(192000, 2)
              << " in a transition; 384 kHz mono fits where stereo does not ("
              << CoreEngine::moduleBytesFor(384000, 2) << " bytes)\n";
}

void test_prepare_refusal_keeps_a_running_engine() {
    CoreEngine engine;
    CHECK(engine.create(48000, 64, 2));
    engine.setParameter(ParameterId::DelayTimeAMs, 10.0f);
    engine.setParameter(ParameterId::FeedbackA, 0.5f);

    const std::vector<float> before = renderImpulse(engine, 256, 2);
    engine.reset();

    // 384 kHz stereo is about twice the record's figure, so it is over the ceiling.
    CHECK(!engine.prepare(384000, 64, 2));

    // Nothing was written: the engine still plays the patch it accepted, at its own rate.
    CHECK(engine.isPrepared());
    CHECK(engine.getSampleRate() == 48000);
    CHECK(engine.getModuleBytes() == CoreEngine::moduleBytesFor(48000, 2));

    const std::vector<float> after = renderImpulse(engine, 256, 2);
    CHECK(before == after);

    std::cout << "[PASS] resources: a refused prepare at 384 kHz kept the 48000 Hz engine "
                 "and its render sample for sample ("
              << engine.getModuleBytes() << " bytes)\n";
}

void test_fresh_engine_stays_unprepared_after_a_refusal() {
    CoreEngine engine;
    CHECK(!engine.create(384000, 64, 2));
    CHECK(!engine.isPrepared());
    CHECK(engine.getModuleBytes() == 0);
    CHECK(engine.getSampleRate() == 44100);

    std::vector<float> buffer(64, 0.25f);
    engine.process(buffer.data(), buffer.data(), 64);
    CHECK(buffer.front() == 0.25f);
    CHECK(buffer.back() == 0.25f);

    std::cout << "[PASS] resources: a refused create left a fresh engine unprepared and its "
                 "output untouched\n";
}

void test_graph_pool_refuses_a_format_no_slot_can_hold() {
    GraphStateHandoff pool;
    CHECK(!pool.prepare(384000, 64, 2));
    CHECK(pool.active() == nullptr);
    CHECK(pool.beginBuild() == nullptr);

    CHECK(pool.prepare(192000, 64, 2));
    PreparedGraph* graph = pool.beginBuild();
    CHECK(graph != nullptr);
    if (graph != nullptr) {
        CHECK(graph->isPrepared());
        CHECK(graph->engine().getModuleBytes() == CoreEngine::moduleBytesFor(192000, 2));
    }
    pool.release();

    std::cout << "[PASS] resources: the graph pool refused 384 kHz stereo, where no slot could "
                 "ever hold a graph, and built one at 192 kHz\n";
}
