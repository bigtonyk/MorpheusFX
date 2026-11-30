#include "CoreEngine.h"
#include "GraphTopology.h"
#include "Parameter.h"
#include "TestSupport.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <vector>

// Phase 4, slice S2: a third delay structure with a tap. One line, shorter than the two main
// paths so it fits the preflight's memory ceiling (D2), read twice - a main head and a tap at
// a shorter offset - with its own feedback and one output level. Level 0 is the default and
// gates everything, so a patch that never touches the structure renders as it did before the
// structure existed; the first case is that claim, the rest pin the heads, the feedback and
// the place in the chain where the structure's output joins.

namespace {

constexpr int kSampleRate = 44100;
constexpr int kBlockSize = 256;
constexpr int kWindow = 64;  // frames either side of an arrival, for an energy reading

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

double energy(const std::vector<float>& buffer, int from, int to) {
    double sum = 0.0;
    const int begin = std::max(0, from);
    const int end = std::min(to, static_cast<int>(buffer.size()));
    for (int i = begin; i < end; ++i) {
        sum += static_cast<double>(buffer[i]) * static_cast<double>(buffer[i]);
    }
    return sum;
}

double energyAround(const std::vector<float>& buffer, int centre) {
    return energy(buffer, centre - kWindow, centre + kWindow);
}

/// The settings a tap case may move away from the defaults the others share.
struct TapRig
{
    float cutoffHz = 20000.0f;
    float modLevel = 1.0f;
    float echoLevel = 1.0f;
    float morph = 0.0f;
};

/// One tap render: an impulse into an engine whose two main paths are parked a second away,
/// so nothing they produce lands in the first 300 ms the tap cases read.
std::vector<float> renderTap(float level, float feedback, float mix, float delayMs,
                             float offsetMs, const TapRig& rig = {}) {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setDelayTimeA(1000.0f);
    engine.setDelayTimeB(1000.0f);
    engine.setFeedbackA(0.0f);
    engine.setFeedbackB(0.0f);
    engine.setFilterCutoff(rig.cutoffHz);
    engine.setParameter(MorphFX::ParameterId::ModFxLevel, rig.modLevel);
    engine.setParameter(MorphFX::ParameterId::EchoFxLevel, rig.echoLevel);
    engine.setMorphPosition(rig.morph);
    engine.setParameter(MorphFX::ParameterId::Mix, mix);
    engine.setParameter(MorphFX::ParameterId::TapDelayMs, delayMs);
    engine.setParameter(MorphFX::ParameterId::TapOffsetMs, offsetMs);
    engine.setParameter(MorphFX::ParameterId::TapFeedback, feedback);
    engine.setParameter(MorphFX::ParameterId::TapLevel, level);

    const int frames = kSampleRate / 2;  // 500 ms: the tap's whole span
    std::vector<float> input(static_cast<std::size_t>(frames), 0.0f);
    input[0] = 1.0f;
    return render(engine, input);
}

}  // namespace

void test_tap_is_silent_until_its_level() {
    // The ids' metadata and ranges are pinned once, in ParameterTest; what this case pins is
    // that the level is a gate: at 0 the structure adds nothing whatever its other controls do.
    //
    // The module exists in the topology and stands alone: it needs neither main delay and no
    // cross-feed, so a graph of just this structure is valid.
    MorphFX::GraphTopology tapOnly;
    CHECK(tapOnly.add(MorphFX::ModuleType::TapDelay));
    CHECK(tapOnly.has(MorphFX::ModuleType::TapDelay));
    CHECK(tapOnly.size() == 1);
    CHECK(MorphFX::validateTopology(tapOnly) == MorphFX::GraphError::None);
    CHECK(MorphFX::GraphTopology::full().size() == MorphFX::kModuleCount);

    // Everything the structure's other controls could do is silent at level 0: the delay
    // parked at its top, the heads crossed and the feedback at its ceiling render exactly as
    // the defaults do, so the level is a gate and not a gain that happens to be small.
    const std::vector<float> defaults = renderTap(0.0f, 0.0f, 1.0f, 250.0f, 80.0f);
    const std::vector<float> extreme = renderTap(0.0f, 0.9f, 1.0f, 500.0f, 500.0f);

    float maxDifference = 0.0f;
    for (std::size_t i = 0; i < defaults.size(); ++i) {
        maxDifference = std::max(maxDifference, std::fabs(defaults[i] - extreme[i]));
    }
    CHECK(maxDifference == 0.0f);

    std::cout << "[PASS] tap: silent at level 0 (extreme delay, heads and feedback render "
                 "bit-identically to the defaults); a tap-only graph validates\n";
}

void test_tap_places_two_heads() {
    // Level 1, no feedback, a 200 ms line with the tap at 50 ms: exactly two arrivals inside
    // 300 ms, equal because the two heads share the level, and silence before and between.
    const std::vector<float> output = renderTap(1.0f, 0.0f, 1.0f, 200.0f, 50.0f);

    const int tapFrame = kSampleRate / 20;   // 50 ms
    const int mainFrame = kSampleRate / 5;   // 200 ms
    const double tapHead = energyAround(output, tapFrame);
    const double mainHead = energyAround(output, mainFrame);

    CHECK(tapHead > 1.0e-4);
    CHECK(mainHead > 1.0e-4);
    // Both heads are scaled the same, so their energies agree; the graph's filter is linear
    // and sees the same impulse shape at each arrival.
    CHECK(tapHead > 0.98 * mainHead && tapHead < 1.02 * mainHead);

    // Nothing before the tap and nothing between it and the main head: the structure reads
    // its own line only, and the main paths are a second away.
    CHECK(energy(output, 100, tapFrame - kWindow) == 0.0);
    CHECK(energyAround(output, (tapFrame + mainFrame) / 2) < 1.0e-8);

    std::cout << "[PASS] tap: two heads at 50 ms and 200 ms (energies " << tapHead << " / "
              << mainHead << "), silence before and between\n";
}

void test_tap_feedback_repeats_the_main_head() {
    // A 100 ms line with 0.5 feedback: the main head arrives at 100 ms and every 100 ms after,
    // one feedback trip weaker each time. Energy falls by 4 (amplitude by 2) per repeat.
    const std::vector<float> output = renderTap(1.0f, 0.5f, 1.0f, 100.0f, 20.0f);

    const int first = kSampleRate / 10;  // 100 ms
    const double firstEnergy = energyAround(output, first);
    const double secondEnergy = energyAround(output, 2 * first);
    const double thirdEnergy = energyAround(output, 3 * first);

    CHECK(firstEnergy > 1.0e-4);
    CHECK(secondEnergy > 1.0e-5);
    CHECK(firstEnergy / secondEnergy > 3.8 && firstEnergy / secondEnergy < 4.2);
    CHECK(secondEnergy / thirdEnergy > 3.8 && secondEnergy / thirdEnergy < 4.2);

    // The tap head repeats with the line: a quarter of the main head's energy (a half in
    // amplitude) 20 ms after each main arrival.
    const int offset = kSampleRate / 50;  // 20 ms
    const double tapRepeat = energyAround(output, first + offset);
    CHECK(tapRepeat > 1.0e-5);
    CHECK(firstEnergy / tapRepeat > 3.6 && firstEnergy / tapRepeat < 4.4);

    std::cout << "[PASS] tap: feedback repeats the main head at 100 ms (" << firstEnergy << " -> "
              << secondEnergy << " -> " << thirdEnergy << "), tap head follows it\n";
}

void test_tap_head_clamps_to_the_main_head() {
    // An offset beyond the delay puts the tap at or before the main head by construction, so
    // at level 1 the two reads coincide and the arrival is twice one head's amplitude. Without
    // the clamp the tap would land at the offset instead: a quarter of the energy at the main
    // head and a second arrival where this case requires silence.
    const std::vector<float> clamped = renderTap(1.0f, 0.0f, 1.0f, 100.0f, 300.0f);
    const std::vector<float> oneHead = renderTap(1.0f, 0.0f, 1.0f, 100.0f, 20.0f);

    const int mainFrame = kSampleRate / 10;        // 100 ms
    const int offsetFrame = 3 * kSampleRate / 10;  // 300 ms, where an unclamped head would be

    const double clampedEnergy = energyAround(clamped, mainFrame);
    const double oneHeadEnergy = energyAround(oneHead, mainFrame);

    CHECK(oneHeadEnergy > 1.0e-4);
    // Two coincident heads: twice the amplitude, four times the energy.
    CHECK(clampedEnergy > 3.8 * oneHeadEnergy && clampedEnergy < 4.2 * oneHeadEnergy);
    CHECK(energyAround(clamped, offsetFrame) < 1.0e-8);

    std::cout << "[PASS] tap: an offset past the delay clamps to the main head (energy "
              << oneHeadEnergy << " -> " << clampedEnergy << ", nothing at 300 ms)\n";
}

void test_tap_level_scales_both_heads() {
    // One level for the two heads: halving it quarters each arrival's energy, so the level is
    // a scale and not a wet/dry balance that also moves the heads.
    const std::vector<float> full = renderTap(1.0f, 0.0f, 1.0f, 200.0f, 50.0f);
    const std::vector<float> half = renderTap(0.5f, 0.0f, 1.0f, 200.0f, 50.0f);

    const int tapFrame = kSampleRate / 20;
    const int mainFrame = kSampleRate / 5;
    const double fullTap = energyAround(full, tapFrame);
    const double fullMain = energyAround(full, mainFrame);
    const double fullEnergy = fullTap + fullMain;
    const double halfEnergy = energyAround(half, tapFrame) + energyAround(half, mainFrame);

    CHECK(fullEnergy > 1.0e-4);
    CHECK(halfEnergy > 0.24 * fullEnergy && halfEnergy < 0.26 * fullEnergy);

    // The 0.5 head gain, measured against a path rather than against another tap render: at
    // level 1 each head carries a quarter of a path's echo energy - half its amplitude - so two
    // coincident heads are unity, which is the clamp case's ratio. Every other tap assertion is
    // a ratio between tap renders, so an implementation missing the 0.5 would pass them all and
    // run twice as loud.
    MorphFX::CoreEngine pathEngine;
    CHECK(pathEngine.create(kSampleRate, kBlockSize, 1));
    pathEngine.setDelayTimeA(50.0f);
    pathEngine.setDelayTimeB(1000.0f);
    pathEngine.setFeedbackA(0.0f);
    pathEngine.setFeedbackB(0.0f);
    pathEngine.setFilterCutoff(20000.0f);
    std::vector<float> pathInput(static_cast<std::size_t>(kSampleRate) / 2, 0.0f);
    pathInput[0] = 1.0f;
    const double pathEnergy = energyAround(render(pathEngine, pathInput), tapFrame);

    CHECK(pathEnergy > 1.0e-4);
    CHECK(fullTap > 0.24 * pathEnergy && fullTap < 0.26 * pathEnergy);
    CHECK(fullMain > 0.24 * pathEnergy && fullMain < 0.26 * pathEnergy);

    std::cout << "[PASS] tap: one level scales both heads, a head is half a path (" << fullEnergy
              << " -> " << halfEnergy << ", heads " << fullTap << " / " << fullMain
              << " against " << pathEnergy << ")\n";
}

void test_tap_passes_through_the_shared_filter() {
    // The structure joins the wet signal before the filter, so closing the filter takes its top
    // and most of its energy the way it takes a path's. An add placed after the filter would
    // render the two cutoffs identically.
    const std::vector<float> open = renderTap(1.0f, 0.0f, 1.0f, 100.0f, 20.0f);
    const std::vector<float> closed =
        renderTap(1.0f, 0.0f, 1.0f, 100.0f, 20.0f, {.cutoffHz = 200.0f});

    const int headFrame = kSampleRate / 10;  // 100 ms, the main head of this render
    const double openEnergy = energyAround(open, headFrame);
    const double closedEnergy = energyAround(closed, headFrame);

    CHECK(openEnergy > 1.0e-4);
    CHECK(closedEnergy < 0.1 * openEnergy);

    std::cout << "[PASS] tap: the shared filter shapes the tap (" << openEnergy << " -> "
              << closedEnergy << " at 200 Hz)\n";
}

void test_tap_follows_the_morph_crossfade() {
    // The add sits after the A/B crossfade, so neither path's level scales it: muting path A at
    // morph 0, or path B at morph 1, leaves the tap at the same energy. A tap added to each
    // path before the crossfade would go silent with the path it was added to.
    const std::vector<float> normal = renderTap(1.0f, 0.0f, 1.0f, 100.0f, 20.0f);
    const std::vector<float> mutedA =
        renderTap(1.0f, 0.0f, 1.0f, 100.0f, 20.0f, {.modLevel = 0.0f});
    const std::vector<float> mutedB = renderTap(1.0f, 0.0f, 1.0f, 100.0f, 20.0f,
                                               {.echoLevel = 0.0f, .morph = 1.0f});

    const int headFrame = kSampleRate / 10;  // 100 ms, the main head of this render
    const double normalEnergy = energyAround(normal, headFrame);
    const double mutedAEnergy = energyAround(mutedA, headFrame);
    const double mutedBEnergy = energyAround(mutedB, headFrame);

    CHECK(normalEnergy > 1.0e-4);
    CHECK(mutedAEnergy > 0.98 * normalEnergy && mutedAEnergy < 1.02 * normalEnergy);
    CHECK(mutedBEnergy > 0.98 * normalEnergy && mutedBEnergy < 1.02 * normalEnergy);

    std::cout << "[PASS] tap: the tap is not scaled by a path's level or the morph ("
              << normalEnergy << " / " << mutedAEnergy << " / " << mutedBEnergy << ")\n";
}

void test_tap_is_part_of_the_wet_signal() {
    // Mix 0 is the dry input untouched, tap included: the structure's output joins the wet
    // signal the mix fades, so a fully dry patch does not hear it.
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setDelayTimeA(1000.0f);
    engine.setDelayTimeB(1000.0f);
    engine.setFilterCutoff(20000.0f);
    engine.setParameter(MorphFX::ParameterId::Mix, 0.0f);
    engine.setParameter(MorphFX::ParameterId::TapDelayMs, 200.0f);
    engine.setParameter(MorphFX::ParameterId::TapOffsetMs, 50.0f);
    engine.setParameter(MorphFX::ParameterId::TapLevel, 1.0f);

    const int frames = kSampleRate / 4;
    std::vector<float> input(static_cast<std::size_t>(frames), 0.0f);
    for (int i = 0; i < frames; ++i) {
        input[static_cast<std::size_t>(i)] =
            static_cast<float>((i * 37) % 101) / 101.0f - 0.5f;
    }
    const std::vector<float> output = render(engine, input);

    float maxDifference = 0.0f;
    for (std::size_t i = 0; i < input.size(); ++i) {
        maxDifference = std::max(maxDifference, std::fabs(output[i] - input[i]));
    }
    CHECK(maxDifference == 0.0f);

    std::cout << "[PASS] tap: mix 0 leaves the dry input untouched, tap included\n";
}
