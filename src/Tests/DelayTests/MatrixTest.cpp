#include "CoreEngine.h"
#include "Matrix.h"
#include "MorphConfiguration.h"
#include "MorphController.h"
#include "TestSupport.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <vector>

// Phase 4, slice S4: the modulation matrix's cells. Program data, not parameters: a fixed
// 4 x 9 grid of signed percents of a destination's span, interpolated across the morph and
// applied once per chunk alongside the envelope's stepped pair.
//
// What is pinned here is the S3 record's list: an engine nobody set a cell on and an engine
// whose cells were all cleared render the same, a cell is what the stepped pair is (one row,
// one weight), a routed cell is deterministic, cells aimed at one destination sum and clamp,
// and an LFO row moves its destination.

namespace {

constexpr int kSampleRate = 44100;
constexpr int kBlockSize = 256;
constexpr float kPi = 3.14159265358979323846f;

std::vector<float> render(MorphFX::CoreEngine& engine, const std::vector<float>& input) {
    std::vector<float> output(input.size(), 0.0f);
    int offset = 0;
    const int frames = static_cast<int>(input.size());
    while (offset < frames) {
        const int chunk = std::min(kBlockSize, frames - offset);
        engine.process(input.data() + offset, output.data() + offset, chunk);
        offset += chunk;
    }
    return output;
}

/// A patch with every source running: both LFOs moving their delay, the envelope assigned and
/// moving the cutoff, feedback and a filter in the loop.
void configureEngine(MorphFX::CoreEngine& engine) {
    engine.setParameter(MorphFX::ParameterId::DelayTimeAMs, 180.0f);
    engine.setParameter(MorphFX::ParameterId::DelayTimeBMs, 320.0f);
    engine.setParameter(MorphFX::ParameterId::FeedbackA, 0.35f);
    engine.setParameter(MorphFX::ParameterId::FeedbackB, 0.25f);
    engine.setParameter(MorphFX::ParameterId::CrossFeedback, 0.1f);
    engine.setParameter(MorphFX::ParameterId::FilterCutoffHz, 6000.0f);
    engine.setParameter(MorphFX::ParameterId::LfoFrequencyHz, 0.7f);
    engine.setParameter(MorphFX::ParameterId::LfoDepthMs, 120.0f);
    engine.setParameter(MorphFX::ParameterId::Lfo2FrequencyHz, 1.3f);
    engine.setParameter(MorphFX::ParameterId::Lfo2DepthMs, 90.0f);
    engine.setParameter(MorphFX::ParameterId::Envelope, 0.6f);
    engine.setParameter(MorphFX::ParameterId::EnvelopeDestination,
                        static_cast<float>(MorphFX::EnvelopeDestination::FilterCutoff));
    engine.setParameter(MorphFX::ParameterId::EnvelopeAmount, 0.4f);
}

/// Two sines, so every destination hears something with both a low and a high band.
std::vector<float> tone(std::size_t frames) {
    std::vector<float> input(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        input[i] = 0.4f * std::sin(2.0f * kPi * 220.0f * t) +
                   0.3f * std::sin(2.0f * kPi * 1240.0f * t);
    }
    return input;
}

std::vector<float> constant(std::size_t frames, float value) {
    return std::vector<float>(frames, value);
}

float maxDifference(const std::vector<float>& a, const std::vector<float>& b) {
    float difference = 0.0f;
    const std::size_t frames = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < frames; ++i) {
        difference = std::max(difference, std::fabs(a[i] - b[i]));
    }
    return difference;
}

}  // namespace

void test_matrix_default_routes_nothing() {
    // A cell of zero is an absent cell, and clearing is the same as never having set one:
    // the routing an untouched engine already has, over a patch with every source running.
    const std::vector<float> input = tone(static_cast<std::size_t>(kSampleRate) / 2);

    MorphFX::CoreEngine untouched;
    CHECK(untouched.create(kSampleRate, kBlockSize, 1));
    configureEngine(untouched);
    const std::vector<float> reference = render(untouched, input);

    MorphFX::CoreEngine cleared;
    CHECK(cleared.create(kSampleRate, kBlockSize, 1));
    configureEngine(cleared);
    CHECK(cleared.setMatrixCell(static_cast<std::uint32_t>(MorphFX::MatrixSource::Envelope),
                                static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::FeedbackA),
                                30));
    cleared.clearMatrixCells();
    const std::vector<float> clearedAgain = render(cleared, input);

    CHECK(maxDifference(reference, clearedAgain) == 0.0f);

    std::cout << "[PASS] matrix: a cell that was cleared renders the patch as it was (max "
                 "difference 0)\n";
}

void test_matrix_pair_and_cell_are_one_row() {
    // The stepped pair is the envelope row's automatable cell: destination from the parameter,
    // weight from the amount. A grid cell with the same weight at the same destination is the
    // same routing, and must render identically - which is what makes a version-3 document's
    // pair an empty grid plus one cell.
    const std::vector<float> input = tone(static_cast<std::size_t>(kSampleRate) / 2);

    MorphFX::CoreEngine pair;
    CHECK(pair.create(kSampleRate, kBlockSize, 1));
    pair.setParameter(MorphFX::ParameterId::DelayTimeAMs, 200.0f);
    pair.setParameter(MorphFX::ParameterId::FilterCutoffHz, 3000.0f);
    pair.setParameter(MorphFX::ParameterId::FilterResonance, 1.5f);
    pair.setParameter(MorphFX::ParameterId::Envelope, 0.8f);
    pair.setParameter(MorphFX::ParameterId::EnvelopeDestination,
                      static_cast<float>(MorphFX::EnvelopeDestination::FilterCutoff));
    pair.setParameter(MorphFX::ParameterId::EnvelopeAmount, 0.6f);
    const std::vector<float> fromPair = render(pair, input);

    // Modulation that is off, as the reference the identity must beat: without this, a build
    // that ignored the pair *and* the cells would compare two identical renders and pass.
    MorphFX::CoreEngine plain;
    CHECK(plain.create(kSampleRate, kBlockSize, 1));
    plain.setParameter(MorphFX::ParameterId::DelayTimeAMs, 200.0f);
    plain.setParameter(MorphFX::ParameterId::FilterCutoffHz, 3000.0f);
    plain.setParameter(MorphFX::ParameterId::FilterResonance, 1.5f);
    plain.setParameter(MorphFX::ParameterId::Envelope, 0.8f);
    plain.setParameter(MorphFX::ParameterId::EnvelopeDestination,
                       static_cast<float>(MorphFX::EnvelopeDestination::None));
    const std::vector<float> unmodulated = render(plain, input);

    MorphFX::CoreEngine cell;
    CHECK(cell.create(kSampleRate, kBlockSize, 1));
    cell.setParameter(MorphFX::ParameterId::DelayTimeAMs, 200.0f);
    cell.setParameter(MorphFX::ParameterId::FilterCutoffHz, 3000.0f);
    cell.setParameter(MorphFX::ParameterId::FilterResonance, 1.5f);
    cell.setParameter(MorphFX::ParameterId::Envelope, 0.8f);
    cell.setParameter(MorphFX::ParameterId::EnvelopeDestination,
                      static_cast<float>(MorphFX::EnvelopeDestination::None));
    // 0.6 as a percent of the span, which is the pair's amount.
    CHECK(cell.setMatrixCell(static_cast<std::uint32_t>(MorphFX::MatrixSource::Envelope),
                             static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::FilterCutoff),
                             60));
    const std::vector<float> fromCell = render(cell, input);

    CHECK(maxDifference(fromPair, fromCell) == 0.0f);
    CHECK(maxDifference(fromPair, unmodulated) > 1.0e-3f);

    std::cout << "[PASS] matrix: a cell of weight 0.6 is the stepped pair at amount 0.6 "
                 "(identical render, and neither is the unmodulated patch)\n";
}

void test_matrix_cell_is_deterministic() {
    // The same cells twice are the same audio: on a reset engine, and on a second engine built
    // the same way. Nothing about the routing depends on timing, load order or the host.
    const std::vector<float> input = tone(static_cast<std::size_t>(kSampleRate) / 2);

    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    configureEngine(engine);
    CHECK(engine.setMatrixCell(static_cast<std::uint32_t>(MorphFX::MatrixSource::Envelope),
                               static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::FeedbackA),
                               45));
    CHECK(engine.setMatrixCell(static_cast<std::uint32_t>(MorphFX::MatrixSource::Lfo1),
                               static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::FilterCutoff),
                               -70));
    const std::vector<float> first = render(engine, input);

    engine.reset();
    const std::vector<float> second = render(engine, input);

    MorphFX::CoreEngine copy;
    CHECK(copy.create(kSampleRate, kBlockSize, 1));
    configureEngine(copy);
    CHECK(copy.setMatrixCell(static_cast<std::uint32_t>(MorphFX::MatrixSource::Envelope),
                             static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::FeedbackA),
                             45));
    CHECK(copy.setMatrixCell(static_cast<std::uint32_t>(MorphFX::MatrixSource::Lfo1),
                             static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::FilterCutoff),
                             -70));
    const std::vector<float> third = render(copy, input);

    CHECK(maxDifference(first, second) == 0.0f);
    CHECK(maxDifference(first, third) == 0.0f);
    CHECK(engine.getMatrixCell(static_cast<std::uint32_t>(MorphFX::MatrixSource::Envelope),
                               static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::FeedbackA)) ==
          45);

    std::cout << "[PASS] matrix: a routed cell renders identically twice and on a second "
                 "engine\n";
}

void test_matrix_cells_sum_and_clamp() {
    // Two cells aimed at one destination add before the parameter is clamped: half a span from
    // the pair and a quarter from a cell is three quarters, and a full span from each is still
    // the parameter's ceiling, not twice it.
    const std::vector<float> input = constant(static_cast<std::size_t>(kSampleRate) / 4, 1.0f);

    {
        MorphFX::CoreEngine engine;
        CHECK(engine.create(kSampleRate, kBlockSize, 1));
        engine.setParameter(MorphFX::ParameterId::Envelope, 1.0f);
        engine.setParameter(MorphFX::ParameterId::EnvelopeDestination,
                            static_cast<float>(MorphFX::EnvelopeDestination::LfoDepth));
        engine.setParameter(MorphFX::ParameterId::EnvelopeAmount, 0.25f);
        engine.setParameter(MorphFX::ParameterId::LfoFrequencyHz, 0.5f);
        CHECK(engine.setMatrixCell(
            static_cast<std::uint32_t>(MorphFX::MatrixSource::Envelope),
            static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::LfoDepth), 25));
        render(engine, input);

        // The follower sits at 1, so the pair is 0.25 of the 2000 ms span and the cell is
        // another 0.25: 1000 ms in all.
        const float depth = engine.getSmoothedParameter(MorphFX::ParameterId::LfoDepthMs);
        CHECK(depth > 980.0f && depth < 1020.0f);
    }

    {
        MorphFX::CoreEngine engine;
        CHECK(engine.create(kSampleRate, kBlockSize, 1));
        engine.setParameter(MorphFX::ParameterId::Envelope, 1.0f);
        engine.setParameter(MorphFX::ParameterId::EnvelopeDestination,
                            static_cast<float>(MorphFX::EnvelopeDestination::FeedbackA));
        engine.setParameter(MorphFX::ParameterId::EnvelopeAmount, 1.0f);
        CHECK(engine.setMatrixCell(
            static_cast<std::uint32_t>(MorphFX::MatrixSource::Envelope),
            static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::FeedbackA), 100));
        render(engine, input);

        // A full span from each would be 3.6 of gain against a 0.9 ceiling: the sum clamps.
        const float feedback = engine.getSmoothedParameter(MorphFX::ParameterId::FeedbackA);
        CHECK(feedback <= 0.9001f);
        CHECK(feedback > 0.85f);
    }

    std::cout << "[PASS] matrix: cells on one destination sum, then clamp to the parameter's "
                 "range\n";
}

void test_matrix_lfo_row_moves_its_destination() {
    // A row that is not the envelope's: the LFO's own output, block rate, moving feedback. The
    // envelope is off, so nothing else writes this destination.
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setParameter(MorphFX::ParameterId::LfoFrequencyHz, 2.0f);
    // 10% of the 1.8 gain span is 0.18: the swing this measures is the weight's, not just the
    // fact that something moved.
    CHECK(engine.setMatrixCell(static_cast<std::uint32_t>(MorphFX::MatrixSource::Lfo1),
                               static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::FeedbackA),
                               10));

    const std::vector<float> input = constant(static_cast<std::size_t>(kSampleRate) / 2, 0.25f);
    float lowest = 1.0f;
    float highest = -1.0f;
    int offset = 0;
    const int frames = static_cast<int>(input.size());
    std::vector<float> output(input.size(), 0.0f);
    while (offset < frames) {
        const int chunk = std::min(kBlockSize, frames - offset);
        engine.process(input.data() + offset, output.data() + offset, chunk);
        const float feedback = engine.getSmoothedParameter(MorphFX::ParameterId::FeedbackA);
        lowest = std::min(lowest, feedback);
        highest = std::max(highest, feedback);
        offset += chunk;
    }

    CHECK(highest - lowest > 0.30f && highest - lowest < 0.45f);
    CHECK(lowest >= -0.30f && highest <= 0.30f);

    std::cout << "[PASS] matrix: an LFO row moves feedback between " << lowest << " and "
              << highest << "\n";
}

void test_matrix_cell_fades_in_across_a_morph() {
    // A cell that exists only at B fades in over the transition instead of switching on at the
    // midpoint: its weight is interpolated like a parameter, so a half-morphed pair publishes
    // half the weight. The envelope drives it, so the depth this reads is the cell's weight
    // times the 2000 ms span; a switch would read 0 here and 0 at three quarters.
    const std::vector<float> input = constant(static_cast<std::size_t>(kSampleRate) / 5, 1.0f);
    const auto depthAt = [&input](float position) {
        MorphFX::CoreEngine engine;
        CHECK(engine.create(kSampleRate, kBlockSize, 1));

        MorphFX::MorphConfiguration a;
        MorphFX::MorphConfiguration b;
        // The sensitivity is the same at both ends, so only the matrix differs and the depth
        // measured is the weight alone.
        CHECK(a.set(MorphFX::ParameterId::Envelope, 1.0f));
        CHECK(b.set(MorphFX::ParameterId::Envelope, 1.0f));
        CHECK(b.matrix.set(static_cast<std::uint32_t>(MorphFX::MatrixSource::Envelope),
                           static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::LfoDepth),
                           50));

        MorphFX::MorphController controller;
        controller.setConfigA(a);
        controller.setConfigB(b);
        controller.setPosition(engine, position);

        render(engine, input);
        return engine.getSmoothedParameter(MorphFX::ParameterId::LfoDepthMs);
    };

    const float none = depthAt(0.0f);
    const float quarter = depthAt(0.25f);
    const float half = depthAt(0.5f);
    const float threeQuarters = depthAt(0.75f);
    const float full = depthAt(1.0f);

    // 50% of a 2000 ms span at the B end; half of that at the midpoint, a quarter at a
    // quarter. The percent is stored as an integer, so a quarter of 50 rounds to 13.
    CHECK(none < 1.0f);
    CHECK(full > 990.0f && full < 1010.0f);
    CHECK(half > 480.0f && half < 520.0f);
    CHECK(quarter > 230.0f && quarter < 290.0f);
    CHECK(threeQuarters > 720.0f && threeQuarters < 780.0f);
    CHECK(none < quarter && quarter < half && half < threeQuarters && threeQuarters < full);

    std::cout << "[PASS] matrix: a cell that exists only at B fades in (" << none << " -> "
              << quarter << " -> " << half << " -> " << threeQuarters << " -> " << full
              << " ms)\n";
}

void test_matrix_configuration_carries_cells() {
    // captureFrom and applyTo carry the routing beside the values, and applyTo writes every
    // cell: a target that held a cell the configuration does not have ends up without it.
    MorphFX::CoreEngine source;
    CHECK(source.create(kSampleRate, kBlockSize, 1));
    CHECK(source.setMatrixCell(static_cast<std::uint32_t>(MorphFX::MatrixSource::Envelope),
                               static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::FilterCutoff),
                               -40));
    CHECK(source.setMatrixCell(static_cast<std::uint32_t>(MorphFX::MatrixSource::Lfo2),
                               static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::EchoFxLevel),
                               75));

    MorphFX::MorphConfiguration config;
    config.captureFrom(source);
    CHECK(config.matrix.get(static_cast<std::uint32_t>(MorphFX::MatrixSource::Envelope),
                            static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::FilterCutoff)) ==
          -40);
    CHECK(config.matrix.get(static_cast<std::uint32_t>(MorphFX::MatrixSource::Lfo2),
                            static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::EchoFxLevel)) ==
          75);
    CHECK(!config.matrix.empty());

    MorphFX::CoreEngine target;
    CHECK(target.create(kSampleRate, kBlockSize, 1));
    CHECK(target.setMatrixCell(static_cast<std::uint32_t>(MorphFX::MatrixSource::Lfo1),
                               static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::ModFxLevel),
                               30));
    config.applyTo(target);
    CHECK(target.getMatrixCell(static_cast<std::uint32_t>(MorphFX::MatrixSource::Envelope),
                               static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::FilterCutoff)) ==
          -40);
    CHECK(target.getMatrixCell(static_cast<std::uint32_t>(MorphFX::MatrixSource::Lfo2),
                               static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::EchoFxLevel)) ==
          75);
    CHECK(target.getMatrixCell(static_cast<std::uint32_t>(MorphFX::MatrixSource::Lfo1),
                               static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::ModFxLevel)) ==
          0);

    std::cout << "[PASS] matrix: a configuration captures its cells and writes them back, "
                 "clearing the ones it does not carry\n";
}

void test_matrix_random_source_stays_inside_its_span() {
    // The fourth row (8.2) is a drawn source: a level in [-1, 1] that takes a new level every
    // 10 ms of audio. A cell's weight is the range it moves inside, so a 20 percent cell on the
    // wet level - whose span is its whole 0..1 range - moves a base of 0.5 by at most 0.2
    // either way, and a run of it is not one value.
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setParameter(MorphFX::ParameterId::EchoFxLevel, 0.5f);
    constexpr std::uint32_t kRandom = 3;  // MatrixSource::Random, the row this slice adds.
    CHECK(engine.setMatrixCell(
        kRandom, static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::EchoFxLevel), 20));

    // Silence is enough: the row moves a target, not a signal, and the parameter's own ramp
    // says how far the block reached.
    std::vector<float> block(static_cast<std::size_t>(kBlockSize), 0.0f);
    std::vector<float> output(block.size(), 0.0f);
    float lowest = 1.0f;
    float highest = 0.0f;
    for (int chunk = 0; chunk < 64; ++chunk) {
        engine.process(block.data(), output.data(), kBlockSize);
        const float level = engine.getSmoothedParameter(MorphFX::ParameterId::EchoFxLevel);
        lowest = std::min(lowest, level);
        highest = std::max(highest, level);
    }

    CHECK(lowest >= 0.3f - 1.0e-4f);
    CHECK(highest <= 0.7f + 1.0e-4f);
    CHECK(highest - lowest > 0.02f);

    std::cout << "[PASS] matrix: a drawn source stays inside its span (" << lowest << " .. "
              << highest << " for a 20 percent cell on 0.5)\n";
}

void test_matrix_random_source_steps_at_a_fixed_rate() {
    // The row (8.2) takes a new level every 10 ms of audio whatever the host block size is,
    // so a patch keeps its speed in every host. Two seconds hold 200 levels, and both runs
    // below use blocks shorter than one step, so no level is skipped.
    constexpr int kFrames = 2 * kSampleRate;
    constexpr int kSteps = 200;

    const auto countSteps = [](int blockSize) {
        MorphFX::CoreEngine engine;
        if (!engine.create(kSampleRate, blockSize, 1)) {
            return -1;
        }
        std::vector<float> block(static_cast<std::size_t>(blockSize), 0.0f);
        std::vector<float> output(block.size(), 0.0f);
        int steps = 0;
        float previous = engine.randomLevel();
        for (int frames = 0; frames < kFrames; frames += blockSize) {
            engine.process(block.data(), output.data(), blockSize);
            const float level = engine.randomLevel();
            if (level != previous) {
                ++steps;
                previous = level;
            }
        }
        return steps;
    };

    const int small = countSteps(64);
    const int large = countSteps(320);
    CHECK(small >= kSteps - 2 && small <= kSteps + 2);
    CHECK(large >= kSteps - 2 && large <= kSteps + 2);

    std::cout << "[PASS] matrix: a drawn source steps at a fixed 100 levels a second (64-frame "
                 "blocks: "
              << small << ", 320-frame blocks: " << large << " in two seconds)\n";
}

void test_matrix_random_source_does_not_repeat() {
    // The row takes a new level every 10 ms from the engine's own 64-bit frame count, so a
    // level does not come back at the next 1024-step mark: the sequence a patch hears has no
    // short period. The run plays 1025 steps and compares the first with the last.
    constexpr int kStepFrames = kSampleRate / 100;  // one level's 10 ms
    constexpr int kCycle = 1024;
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kStepFrames, 1));
    std::vector<float> block(static_cast<std::size_t>(kStepFrames), 0.0f);
    std::vector<float> output(block.size(), 0.0f);
    std::vector<float> levels;
    for (int step = 0; step < kCycle + 1; ++step) {
        engine.process(block.data(), output.data(), kStepFrames);
        levels.push_back(engine.randomLevel());
    }
    CHECK(levels[0] != levels[1]);
    CHECK(levels[0] != levels[kCycle]);
    // The step the chunk read is the one the function gives, so the far steps below are the
    // row's own levels, not a second sequence.
    CHECK(MorphFX::CoreEngine::randomLevelAt(0) == levels[0]);
    CHECK(MorphFX::CoreEngine::randomLevelAt(static_cast<std::uint64_t>(kCycle)) ==
          levels[kCycle]);
    // The step count is 64 bits: a step far past any session still answers, and it is not the
    // first level again.
    CHECK(MorphFX::CoreEngine::randomLevelAt(1ull << 62) !=
          MorphFX::CoreEngine::randomLevelAt(0));

    std::cout << "[PASS] matrix: a drawn source does not repeat after 1024 levels ("
              << levels[0] << " at the first, " << levels[kCycle] << " after 10.24 s at "
              << kSampleRate << " Hz; step 2^62 reads "
              << MorphFX::CoreEngine::randomLevelAt(1ull << 62) << ")\n";
}

void test_matrix_rejects_cells_out_of_range() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    CHECK(!engine.setMatrixCell(MorphFX::kMatrixSourceCount, 1, 50));
    CHECK(!engine.setMatrixCell(0, 0, 50));
    CHECK(!engine.setMatrixCell(0, MorphFX::kMatrixDestinationCount + 1, 50));
    CHECK(engine.getMatrixCell(MorphFX::kMatrixSourceCount, 1) == 0);

    // A weight outside the grid's range is clamped, not refused: it is a value, like a
    // parameter, while a source or destination names a slot and cannot be approximated.
    CHECK(engine.setMatrixCell(0, 1, 400));
    CHECK(engine.getMatrixCell(0, 1) == MorphFX::kMatrixWeightMax);

    // Zero is how a cell is removed, one at a time, and it reads back as absent.
    CHECK(engine.setMatrixCell(0, 1, 0));
    CHECK(engine.getMatrixCell(0, 1) == 0);

    std::cout << "[PASS] matrix: an out-of-range source or destination is refused, a weight is "
                 "clamped\n";
}
