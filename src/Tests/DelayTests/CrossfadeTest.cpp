#include "AllocationProbe.h"
#include "CoreEngine.h"
#include "GraphCrossfade.h"
#include "GraphStateHandoff.h"
#include "GraphTopology.h"
#include "MorphConfiguration.h"
#include "Parameter.h"
#include "TestSupport.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <thread>
#include <vector>

namespace {

constexpr int kSampleRate = 44100;
constexpr int kBlockSize = 256;

MorphFX::GraphTopology fullTopology() {
    return MorphFX::GraphTopology::full();
}

/// Path A only, at the given delay, everything else transparent: the shape the
/// echo-timing measurements expect.
MorphFX::MorphConfiguration pathAConfiguration(float delayAMs) {
    MorphFX::MorphConfiguration config;
    config.set(MorphFX::ParameterId::DelayTimeAMs, delayAMs);
    config.set(MorphFX::ParameterId::DelayTimeBMs, 0.0f);
    config.set(MorphFX::ParameterId::FeedbackA, 0.0f);
    config.set(MorphFX::ParameterId::FeedbackB, 0.0f);
    config.set(MorphFX::ParameterId::CrossFeedback, 0.0f);
    config.set(MorphFX::ParameterId::LfoDepthMs, 0.0f);
    config.set(MorphFX::ParameterId::FilterCutoffHz, 20000.0f);
    config.set(MorphFX::ParameterId::MorphPosition, 0.0f);
    return config;
}

/// Path B only, at the given delay.
MorphFX::MorphConfiguration pathBConfiguration(float delayBMs) {
    MorphFX::MorphConfiguration config = pathAConfiguration(0.0f);
    config.set(MorphFX::ParameterId::DelayTimeBMs, delayBMs);
    config.set(MorphFX::ParameterId::MorphPosition, 1.0f);
    return config;
}

/// Prepare the crossfade with `a` running and `b` adopted as the incoming graph:
/// the pair the mix tests operate on. Both graphs reach the crossfade through the
/// pool, never through a hand-configured engine.
bool buildPair(MorphFX::GraphCrossfade& fade, const MorphFX::MorphConfiguration& a,
               const MorphFX::MorphConfiguration& b, int channels = 1) {
    if (!fade.prepare(kSampleRate, kBlockSize, channels, fullTopology(), a)) {
        return false;
    }
    fade.adoptPending(); // the first graph, alone
    if (!fade.beginChange(fullTopology(), b)) {
        return false;
    }
    fade.adoptPending(); // b, with a as the outgoing side
    return true;
}

/// Impulse through the pair, with both graphs' DSP state cleared first so the
/// previous render's echoes cannot leak into this measurement.
std::vector<float> renderImpulse(MorphFX::GraphCrossfade& fade, int frames) {
    fade.reset();

    std::vector<float> input(static_cast<std::size_t>(frames), 0.0f);
    std::vector<float> output(static_cast<std::size_t>(frames), 0.0f);
    input[0] = 1.0f;

    int offset = 0;
    while (offset < frames) {
        const int chunk = std::min(kBlockSize, frames - offset);
        fade.process(input.data() + offset, output.data() + offset, chunk);
        offset += chunk;
    }
    return output;
}

float peakMagnitude(const std::vector<float>& buffer, int from, int to) {
    from = std::max(from, 0);
    to = std::min(to, static_cast<int>(buffer.size()));
    float peak = 0.0f;
    for (int i = from; i < to; ++i) {
        peak = std::max(peak, std::fabs(buffer[i]));
    }
    return peak;
}

int peakIndex(const std::vector<float>& buffer, float& magnitude) {
    int index = 0;
    magnitude = 0.0f;
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        if (std::fabs(buffer[i]) > magnitude) {
            magnitude = std::fabs(buffer[i]);
            index = static_cast<int>(i);
        }
    }
    return index;
}

/// Deterministic noise with a flat-enough spectrum that two copies of it 2205 frames
/// apart are uncorrelated: what the power measurement needs to see the gains instead of
/// the signal they are applied to.
void fillNoise(std::vector<float>& buffer, std::uint32_t seed) {
    std::uint32_t state = seed;
    for (float& sample : buffer) {
        state = state * 1664525u + 1013904223u;
        // The top 24 bits scale to [-0.5, 0.5).
        sample = static_cast<float>(state >> 8) / 16777216.0f - 0.5f;
    }
}

/// Render `input` through the pair in block-size chunks, with both graphs' DSP state
/// cleared first so the previous render's echoes cannot leak into this measurement.
std::vector<float> renderThrough(MorphFX::GraphCrossfade& fade,
                                 const std::vector<float>& input) {
    fade.reset();
    std::vector<float> output(input.size(), 0.0f);
    const int frames = static_cast<int>(input.size());
    int offset = 0;
    while (offset < frames) {
        const int chunk = std::min(kBlockSize, frames - offset);
        fade.process(input.data() + offset, output.data() + offset, chunk);
        offset += chunk;
    }
    return output;
}

float meanSquare(const std::vector<float>& buffer, int from, int to) {
    from = std::max(from, 0);
    to = std::min(to, static_cast<int>(buffer.size()));
    if (to <= from) {
        return 0.0f;
    }
    double sum = 0.0;
    for (int i = from; i < to; ++i) {
        sum += static_cast<double>(buffer[i]) * static_cast<double>(buffer[i]);
    }
    return static_cast<float>(sum / (to - from));
}

} // namespace

void test_equal_power_crossfade_gains() {
    // Exact endpoints: a finished transition is the target graph alone.
    const MorphFX::CrossfadeGains start = MorphFX::equalPowerGains(0.0f);
    CHECK(start.a == 1.0f);
    CHECK(start.b == 0.0f);

    const MorphFX::CrossfadeGains end = MorphFX::equalPowerGains(1.0f);
    CHECK(end.a == 0.0f);
    CHECK(end.b == 1.0f);

    const MorphFX::CrossfadeGains middle = MorphFX::equalPowerGains(0.5f);
    CHECK_NEAR(middle.a, 0.7071068f, 1e-5f);
    CHECK_NEAR(middle.b, 0.7071068f, 1e-5f);

    // Constant power across the sweep, with monotone gains. A linear pan would
    // sum to 0.5 at the midpoint and fail the power check.
    float previousA = 1.0f;
    float previousB = 0.0f;
    bool monotone = true;
    bool powerConstant = true;
    for (int i = 0; i <= 100; ++i) {
        const MorphFX::CrossfadeGains gains =
            MorphFX::equalPowerGains(static_cast<float>(i) / 100.0f);
        monotone = monotone && gains.a <= previousA + 1e-6f && gains.b >= previousB - 1e-6f;
        powerConstant =
            powerConstant && std::fabs(gains.a * gains.a + gains.b * gains.b - 1.0f) < 1e-5f;
        previousA = gains.a;
        previousB = gains.b;
    }
    CHECK(monotone);
    CHECK(powerConstant);

    // Out-of-range mixes clamp to the endpoints.
    const MorphFX::CrossfadeGains below = MorphFX::equalPowerGains(-1.0f);
    CHECK(below.a == 1.0f && below.b == 0.0f);
    const MorphFX::CrossfadeGains above = MorphFX::equalPowerGains(2.0f);
    CHECK(above.a == 0.0f && above.b == 1.0f);

    std::cout << "[PASS] crossfade: gains are equal-power with exact endpoints\n";
}

void test_crossfade_selects_graph_by_mix() {
    MorphFX::GraphCrossfade fade;
    CHECK(buildPair(fade, pathAConfiguration(100.0f), pathAConfiguration(50.0f)));

    fade.setMix(0.0f);
    const std::vector<float> onlyA = renderImpulse(fade, 8192);
    float singlePeak = 0.0f;
    CHECK(peakIndex(onlyA, singlePeak) == 4410);
    CHECK(singlePeak > 0.5f);
    // The other graph is exactly silenced at the endpoint, not merely quieter.
    CHECK(peakMagnitude(onlyA, 2205 - 40, 2205 + 40) < 1e-4f);

    fade.setMix(1.0f);
    const std::vector<float> onlyB = renderImpulse(fade, 8192);
    float bPeak = 0.0f;
    CHECK(peakIndex(onlyB, bPeak) == 2205);
    CHECK(bPeak > 0.5f);
    CHECK(peakMagnitude(onlyB, 4410 - 40, 4410 + 40) < 1e-4f);

    // At the midpoint both echoes are present at cos(pi/4) of their solo level.
    // The measured ratio is exact to a few ULP, so 1% is generous but still
    // rejects a swapped or equal-gain law.
    fade.setMix(0.5f);
    const std::vector<float> mixed = renderImpulse(fade, 8192);
    const float mixedA = peakMagnitude(mixed, 4410 - 40, 4410 + 40);
    const float mixedB = peakMagnitude(mixed, 2205 - 40, 2205 + 40);
    CHECK(mixedA > 0.3f);
    CHECK(mixedB > 0.3f);
    CHECK_NEAR(mixedA, singlePeak * 0.7071068f, 0.01f * singlePeak);
    CHECK_NEAR(mixedB, bPeak * 0.7071068f, 0.01f * bPeak);

    std::cout << "[PASS] crossfade: mix 0, 1 and 0.5 select and blend the two graphs ("
              << mixedA << " / " << mixedB << ")\n";
}

void test_crossfade_is_equal_power_not_equal_gain() {
    // Identical graphs: the mixed magnitude tells the two laws apart. Equal gain
    // would return the solo level; equal power returns sqrt(2) times it.
    MorphFX::GraphCrossfade fade;
    CHECK(buildPair(fade, pathAConfiguration(100.0f), pathAConfiguration(100.0f)));

    // 8192 frames, because the 100 ms echo lands past sample 4096.
    fade.setMix(0.0f);
    const std::vector<float> solo = renderImpulse(fade, 8192);
    const float soloLevel = peakMagnitude(solo, 4410 - 40, 4410 + 40);
    CHECK(soloLevel > 0.5f);

    fade.setMix(0.5f);
    const std::vector<float> mixed = renderImpulse(fade, 8192);
    const float ratio = peakMagnitude(mixed, 4410 - 40, 4410 + 40) / soloLevel;

    // Measured 1.41421 against sqrt(2) = 1.41421356. A linear pan would sit at
    // 1.0, so 1% separates the two laws by 40x.
    CHECK_NEAR(ratio, 1.4142136f, 0.01f);

    std::cout << "[PASS] crossfade: correlated graphs sum to +3 dB (" << ratio
              << "x), so the law is equal power\n";
}

void test_crossfade_advances_within_a_block() {
    // The mix has to move per sample, not per block: a per-block gain step is a
    // staircase, and on steady material that is audible. Constant input and two
    // identical graphs make the output level exactly gainA + gainB, so the level
    // must rise across a single block.
    MorphFX::GraphCrossfade fade;
    // Delay 0, so there is no delay-time ramp to confuse the measurement; the
    // filter still needs its 20 ms ramp, hence the long priming below.
    CHECK(buildPair(fade, pathAConfiguration(0.0f), pathAConfiguration(0.0f)));

    std::vector<float> input(kBlockSize, 1.0f);
    std::vector<float> output(kBlockSize, 0.0f);

    fade.setMix(0.3f);
    for (int block = 0; block < 32; ++block) { // 8192 frames: past every engine ramp
        fade.process(input.data(), output.data(), kBlockSize);
    }
    const float settled = output[kBlockSize - 1];
    CHECK(settled > 0.5f);
    // The engine has to be genuinely steady, or the rise measured below could
    // come from its own settling rather than from the crossfade.
    CHECK_NEAR(settled, output[kBlockSize - 2], 1e-6f);

    fade.startTransition(1.0f, 1000.0f); // 1/44100 of mix per sample
    fade.process(input.data(), output.data(), kBlockSize);

    bool monotone = true;
    for (int i = 1; i < kBlockSize; ++i) {
        monotone = monotone && output[i] >= output[i - 1] - 1e-7f;
    }
    CHECK(monotone);

    // 255 samples is 0.00578 of mix; d(cos+sin)/dm at 0.3 is about 0.69, so the
    // level should rise by roughly 0.004. A per-block (constant) gain gives
    // exactly zero here.
    const float withinBlock = output[kBlockSize - 1] - output[0];
    CHECK(withinBlock > 5e-4f);
    CHECK(withinBlock < 5e-3f);
    CHECK(output[kBlockSize - 1] > settled);

    std::cout << "[PASS] crossfade: the mix advances per sample inside a block (level "
                 "rose " << withinBlock << ")\n";
}

void test_crossfade_timed_transition() {
    MorphFX::GraphCrossfade fade;
    CHECK(buildPair(fade, pathAConfiguration(100.0f), pathAConfiguration(50.0f)));

    fade.setMix(0.0f);
    fade.startTransition(1.0f, 500.0f); // 22050 frames at 44.1 kHz
    CHECK(fade.isTransitioning());
    CHECK_NEAR(fade.getMix(), 0.0f, 1e-7f); // no jump when the move starts
    CHECK_NEAR(fade.getTarget(), 1.0f, 1e-7f);

    std::vector<float> silence(kBlockSize, 0.0f);
    std::vector<float> output(kBlockSize, 0.0f);

    float previous = 0.0f;
    float largestStep = 0.0f;
    bool monotonic = true;
    int blocks = 0;
    // Cap the loop: a broken rate would otherwise spin here forever.
    while (previous < 0.49f && blocks < 100) {
        fade.process(silence.data(), output.data(), kBlockSize);
        const float mix = fade.getMix();
        monotonic = monotonic && mix >= previous;
        largestStep = std::max(largestStep, mix - previous);
        previous = mix;
        ++blocks;
    }
    CHECK(blocks < 100);

    CHECK(monotonic);
    // 43 blocks of 256 frames is 11008 of the 22050, so 0.49923. The 0.002 band
    // is about a quarter of one block's step and still catches a rate error.
    CHECK_NEAR(fade.getMix(), 0.5f, 0.002f);
    // One block is 256/22050 = 0.0116 of the move; anything larger is a jump.
    CHECK(largestStep < 0.0125f);

    for (int i = 0; i < 200 && fade.isTransitioning(); ++i) {
        fade.process(silence.data(), output.data(), kBlockSize);
    }
    CHECK(!fade.isTransitioning());
    CHECK(fade.getMix() == 1.0f);

    std::cout << "[PASS] crossfade: a 500 ms move is monotone, stepped by block and lands "
                 "exactly on 1.0\n";
}

void test_crossfade_retrigger_is_continuous() {
    MorphFX::GraphCrossfade fade;
    CHECK(buildPair(fade, pathAConfiguration(100.0f), pathAConfiguration(50.0f)));

    std::vector<float> silence(kBlockSize, 0.0f);
    std::vector<float> output(kBlockSize, 0.0f);

    fade.setMix(0.0f);
    fade.startTransition(1.0f, 1000.0f); // 44100 frames
    for (int i = 0; i < 51; ++i) {       // 13056 frames
        fade.process(silence.data(), output.data(), kBlockSize);
    }

    const float beforeReverse = fade.getMix();
    CHECK_NEAR(beforeReverse, 0.296f, 0.002f);

    // A new target mid-flight keeps the current mix, so the gains do not step.
    fade.startTransition(0.0f, 1000.0f);
    CHECK(fade.isTransitioning());
    CHECK_NEAR(fade.getMix(), beforeReverse, 1e-7f);
    CHECK_NEAR(fade.getTarget(), 0.0f, 1e-7f);

    float previous = beforeReverse;
    bool monotonic = true;
    for (int i = 0; i < 200 && fade.isTransitioning(); ++i) {
        fade.process(silence.data(), output.data(), kBlockSize);
        monotonic = monotonic && fade.getMix() <= previous + 1e-7f;
        previous = fade.getMix();
    }
    CHECK(monotonic);
    CHECK(!fade.isTransitioning());
    CHECK(fade.getMix() == 0.0f);

    std::cout << "[PASS] crossfade: reversal/retrigger continues from the current mix\n";
}

void test_crossfade_rejects_unprepared_use() {
    MorphFX::GraphCrossfade fade;
    CHECK(!fade.prepare(0, kBlockSize, 1, fullTopology(), pathAConfiguration(100.0f)));
    CHECK(!fade.prepare(kSampleRate, 0, 1, fullTopology(), pathAConfiguration(100.0f)));
    CHECK(!fade.prepare(kSampleRate, kBlockSize, 0, fullTopology(),
                        pathAConfiguration(100.0f)));
    // An empty topology is not a graph the engine can run.
    CHECK(!fade.prepare(kSampleRate, kBlockSize, 1, MorphFX::GraphTopology{},
                        pathAConfiguration(100.0f)));

    // Processing before prepare leaves the output alone rather than reading
    // unallocated scratch buffers.
    std::vector<float> input(kBlockSize, 0.5f);
    std::vector<float> output(kBlockSize, -1.0f);
    fade.process(input.data(), output.data(), kBlockSize);
    CHECK(output[0] == -1.0f);

    // A valid prepare afterwards works.
    CHECK(fade.prepare(kSampleRate, kBlockSize, 1, fullTopology(),
                       pathAConfiguration(100.0f)));
    fade.process(input.data(), output.data(), kBlockSize);
    CHECK(output[0] != -1.0f);

    std::cout << "[PASS] crossfade: bad prepare is rejected and unprepared process is a "
                 "no-op\n";
}

void test_transition_budget_chooses_mode() {
    using MorphFX::TransitionBudget;
    using MorphFX::TransitionMode;

    // The documented default budget allows the documented dual-graph cost.
    CHECK(TransitionBudget{}.maxGraphEquivalents >= MorphFX::kDualGraphCostRatio);
    CHECK(MorphFX::chooseTransitionMode(TransitionBudget{}) ==
          TransitionMode::DualGraphCrossfade);
    CHECK(MorphFX::chooseTransitionMode(
              TransitionBudget{MorphFX::kDualGraphCostRatio}) ==
          TransitionMode::DualGraphCrossfade);

    // Anything below the measured dual-graph cost takes the cheaper path, and
    // an unknown or zero budget fails that way rather than overspending.
    CHECK(MorphFX::chooseTransitionMode(
              TransitionBudget{MorphFX::kDualGraphCostRatio - 0.5f}) ==
          TransitionMode::SingleGraphSwap);
    CHECK(MorphFX::chooseTransitionMode(TransitionBudget{0.0f}) ==
          TransitionMode::SingleGraphSwap);

    TransitionBudget unknown;
    unknown.maxGraphEquivalents = std::numeric_limits<float>::quiet_NaN();
    CHECK(MorphFX::chooseTransitionMode(unknown) == TransitionMode::SingleGraphSwap);

    std::cout << "[PASS] crossfade: the budget picks the crossfade or the swap fallback\n";
}

void test_swap_mode_runs_one_graph_at_a_time() {
    using MorphFX::TransitionMode;

    MorphFX::GraphCrossfade fade;
    CHECK(buildPair(fade, pathAConfiguration(100.0f), pathAConfiguration(50.0f)));
    fade.setMode(TransitionMode::SingleGraphSwap);
    CHECK(fade.getMode() == TransitionMode::SingleGraphSwap);

    // Solo level for reference, so the fade ratios below do not depend on the
    // filter's exact response.
    fade.setMix(0.0f);
    const std::vector<float> solo = renderImpulse(fade, 8192);
    const float soloPeak = peakMagnitude(solo, 4410 - 40, 4410 + 40);
    CHECK(soloPeak > 0.5f);

    // Before the midpoint only the outgoing graph is rendered, faded by the
    // linear envelope: 1 - 2 * progress = 0.4 at 0.3.
    fade.setMix(0.3f);
    const std::vector<float> firstHalf = renderImpulse(fade, 8192);
    float aPeak = 0.0f;
    CHECK(peakIndex(firstHalf, aPeak) == 4410);
    CHECK_NEAR(aPeak / soloPeak, 0.4f, 0.01f);
    // The incoming graph is not processed at all, so its echo is absent, not
    // just quiet.
    CHECK(peakMagnitude(firstHalf, 2205 - 40, 2205 + 40) == 0.0f);

    // After the midpoint only the incoming graph is rendered.
    fade.setMix(0.7f);
    const std::vector<float> secondHalf = renderImpulse(fade, 8192);
    float bPeak = 0.0f;
    CHECK(peakIndex(secondHalf, bPeak) == 2205);
    // Same linear envelope on the way in: 2 * 0.7 - 1 = 0.4 of B's solo level.
    CHECK(bPeak > 0.3f * soloPeak);
    CHECK_NEAR(bPeak / soloPeak, 0.4f, 0.05f);
    // The outgoing graph's echo would be about 0.8 here. This window also holds
    // whatever tiny residue the filter's feedback leaves thousands of samples
    // after the echo, so the test is "no echo", not bit-exact zero.
    const float aEcho = peakMagnitude(secondHalf, 4410 - 40, 4410 + 40);
    CHECK(aEcho < 1e-3f);

    std::cout << "[PASS] crossfade: the swap fallback renders one graph at a time "
                 "(absent echo " << aEcho << ")\n";
}

void test_swap_mode_is_click_free() {
    using MorphFX::TransitionMode;

    MorphFX::GraphCrossfade fade;
    CHECK(buildPair(fade, pathAConfiguration(0.0f), pathAConfiguration(0.0f)));
    fade.setMode(TransitionMode::SingleGraphSwap);

    std::vector<float> input(kBlockSize, 1.0f);
    std::vector<float> output(kBlockSize, 0.0f);

    // Settle the outgoing graph at mix 0, where the fade-out gain is exactly 1.
    fade.setMix(0.0f);
    for (int block = 0; block < 32; ++block) {
        fade.process(input.data(), output.data(), kBlockSize);
    }
    CHECK_NEAR(output[kBlockSize - 1], 1.0f, 0.01f);

    // Walk the whole 500 ms move and watch for steps.
    fade.startTransition(1.0f, 500.0f);
    float previous = output[kBlockSize - 1];
    float largestStep = 0.0f;
    float smallestMagnitude = 1.0f;
    int frames = 0;
    while (fade.isTransitioning() && frames < kSampleRate * 2) {
        fade.process(input.data(), output.data(), kBlockSize);
        for (int i = 0; i < kBlockSize; ++i) {
            largestStep = std::max(largestStep, std::fabs(output[i] - previous));
            smallestMagnitude = std::min(smallestMagnitude, std::fabs(output[i]));
            previous = output[i];
        }
        frames += kBlockSize;
    }

    CHECK(!fade.isTransitioning());
    CHECK(largestStep < 0.01f);
    // The fallback legitimately passes through silence at the midpoint.
    CHECK(smallestMagnitude < 0.01f);
    CHECK_NEAR(previous, 1.0f, 0.01f);

    std::cout << "[PASS] crossfade: the swap fallback fades through silence without "
                 "steps (largest " << largestStep << ")\n";
}

void test_crossfade_process_makes_no_allocations() {
    MorphFX::GraphCrossfade fade;
    CHECK(buildPair(fade, pathAConfiguration(60.0f), pathAConfiguration(180.0f), 2));

    std::vector<float> input(static_cast<std::size_t>(kBlockSize) * 2, 0.0f);
    std::vector<float> output(static_cast<std::size_t>(kBlockSize) * 2, 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>(i % 89) / 89.0f - 0.5f;
    }

    // Self-check: a probe that never fires would make the real check vacuous.
    test::beginAllocationProbe();
    float* scratch = new float[64];
    delete[] scratch;
    CHECK(test::endAllocationProbe() > 0);

    fade.setMix(0.0f);
    fade.startTransition(1.0f, 200.0f);

    test::beginAllocationProbe();
    for (int block = 0; block < 64; ++block) {
        fade.process(input.data(), output.data(), kBlockSize);
    }
    fade.startTransition(0.0f, 200.0f);
    for (int block = 0; block < 64; ++block) {
        fade.process(input.data(), output.data(), kBlockSize);
    }
    const std::size_t allocations = test::endAllocationProbe();

    CHECK(allocations == 0);
    std::cout << "[PASS] crossfade: process() made " << allocations
              << " allocations over 128 blocks and a retarget\n";
}

void test_crossfade_retarget_is_never_torn() {
    MorphFX::GraphCrossfade fade;
    CHECK(buildPair(fade, pathAConfiguration(0.0f), pathAConfiguration(0.0f)));

    std::vector<float> input(kBlockSize, 0.1f);
    std::vector<float> output(kBlockSize, 0.0f);

    std::atomic<bool> stop{false};
    std::atomic<int> blocksRendered{0};
    std::atomic<int> retargets{0};

    // The control thread retargets every few blocks, alternating direction and
    // duration. Target and step come from different requests if the handoff tears,
    // and a torn pair jumps the mix to a target in one block - 1.0 of travel - so
    // the per-block bound below is what makes that visible.
    std::thread control([&fade, &stop, &blocksRendered, &retargets]() {
        int seen = 0;
        int index = 0;
        while (!stop.load(std::memory_order_relaxed)) {
            if (blocksRendered.load(std::memory_order_relaxed) < seen + 16) {
                continue;
            }
            seen += 16;
            const float target = (index % 2 == 0) ? 1.0f : 0.0f;
            const float durationMs = 300.0f + static_cast<float>(index % 3) * 100.0f;
            fade.startTransition(target, durationMs);
            retargets.fetch_add(1, std::memory_order_relaxed);
            ++index;
        }
    });

    float previous = fade.getMix();
    float lowest = previous;
    float highest = previous;
    float largestStep = 0.0f;
    bool insideRange = true;
    bool finite = true;

    constexpr int kBlocks = 1200;
    for (int block = 0; block < kBlocks; ++block) {
        fade.process(input.data(), output.data(), kBlockSize);
        blocksRendered.store(block + 1, std::memory_order_relaxed);

        const float mix = fade.getMix();
        insideRange = insideRange && mix >= 0.0f && mix <= 1.0f;
        finite = finite && std::isfinite(mix);
        largestStep = std::max(largestStep, std::fabs(mix - previous));
        lowest = std::min(lowest, mix);
        highest = std::max(highest, mix);
        previous = mix;
    }

    stop.store(true, std::memory_order_relaxed);
    control.join();

    CHECK(retargets.load() > 10);
    CHECK(insideRange);
    CHECK(finite);
    // The slowest fade here is 300 ms, so one block moves at most
    // 256 / 13230 = 0.0193 of the mix. A torn target/step pair, or a step of zero
    // arriving with a real target, would move the whole distance instead.
    CHECK(largestStep <= 0.03f);
    // And the mix did move, so the bound is not the bound on a stuck value.
    CHECK(highest - lowest > 0.2f);

    // A final request still lands exactly: nothing was left half-applied.
    fade.startTransition(1.0f, 100.0f);
    for (int block = 0; block < 400 && fade.isTransitioning(); ++block) {
        fade.process(input.data(), output.data(), kBlockSize);
    }
    CHECK(!fade.isTransitioning());
    CHECK(fade.getMix() == 1.0f);

    std::cout << "[PASS] crossfade: " << retargets.load()
              << " concurrent retargets never tore the mix (largest block step "
              << largestStep << ")\n";
}

void test_crossfade_reclaim_defers_while_a_block_is_in_flight() {
    MorphFX::GraphCrossfade fade;
    // Path A at 100 ms runs first, then a change to path B at 50 ms: A becomes the
    // outgoing graph, which is the slot a reclaim is allowed to free.
    CHECK(buildPair(fade, pathAConfiguration(100.0f), pathBConfiguration(50.0f)));

    std::vector<float> input(kBlockSize, 0.0f);
    std::vector<float> output(kBlockSize, 0.0f);
    fade.setMix(1.0f);
    fade.process(input.data(), output.data(), kBlockSize);

    MorphFX::PreparedGraph* const outgoing = fade.outgoingGraph();
    CHECK(outgoing != nullptr);
    CHECK(outgoing->isPrepared());

    // Park a block mid-render. This is the window the gate exists for: the block
    // holds the outgoing pointer and has not finished writing through it.
    CHECK(fade.enterAudioBlock());

    // A reclaim now must defer. Freeing and rebuilding the slot here is the bug
    // this test is about, and it does not need the timing to line up: the block is
    // held open deliberately.
    CHECK(!fade.collectRetired());
    CHECK(fade.outgoingGraph() == outgoing);
    CHECK(outgoing->isPrepared());
    // The slot must not be reusable either, since the block could still write it.
    CHECK(!fade.beginChange(fullTopology(), pathAConfiguration(100.0f)));

    // The block keeps rendering while the reclaim waits. Ask for a partial mix
    // first: a block that cannot take the gate must pin to the incoming graph
    // rather than blend toward a graph the reclaim may be freeing, so the outgoing
    // echo has to be absent rather than merely quiet.
    fade.setMix(0.5f);
    const std::vector<float> parked = renderImpulse(fade, kSampleRate / 4);
    CHECK(peakMagnitude(parked, 2205 - 8, 2205 + 8) > 0.2f);  // 50 ms path B
    CHECK(peakMagnitude(parked, 4410 - 8, 4410 + 8) < 1e-3f); // 100 ms path A absent
    CHECK(fade.getMix() == 1.0f);

    // Once the block is finished the same call succeeds, so the deferral above was
    // the gate and not some other refusal.
    fade.leaveAudioBlock();
    CHECK(fade.collectRetired());
    CHECK(fade.outgoingGraph() == nullptr);
    CHECK(!outgoing->isPrepared());
    CHECK(fade.beginChange(fullTopology(), pathAConfiguration(100.0f)));

    std::cout << "[PASS] crossfade: a reclaim deferred while a block was parked mid-render"
                 " and freed the slot once it finished\n";
}

void test_crossfade_reports_a_stalled_retirement() {
    MorphFX::GraphCrossfade fade;
    CHECK(buildPair(fade, pathAConfiguration(100.0f), pathBConfiguration(50.0f)));

    // The change was just adopted: A is the outgoing graph and still needed, so
    // nothing is waiting to be freed.
    CHECK(!fade.hasRetirableGraph());
    CHECK(fade.retirableBlocks() == 0);

    std::vector<float> input(kBlockSize, 0.0f);
    std::vector<float> output(kBlockSize, 0.0f);

    // A block rendered while the pair still sits on the outgoing graph is not
    // waiting for anything, so it must not count. The mix is at 0: an outgoing
    // graph exists and both graphs render, and nothing is retirable. This phase is
    // what separates the counter from a count of rendered blocks - every other
    // check in this test renders at mix 1, where the two agree.
    fade.setMix(0.0f);
    for (int block = 0; block < 4; ++block) {
        fade.process(input.data(), output.data(), kBlockSize);
    }
    CHECK(fade.outgoingGraph() != nullptr);
    CHECK(!fade.hasRetirableGraph());
    CHECK(fade.retirableBlocks() == 0);

    // A refusal here is a fade in progress, not a stall, so it is not reported.
    CHECK(!fade.beginChange(fullTopology(), pathAConfiguration(100.0f)));
    CHECK(fade.retirementStallReports() == 0);

    fade.setMix(1.0f);
    constexpr int kBlocks = 8;
    for (int block = 0; block < kBlocks; ++block) {
        fade.process(input.data(), output.data(), kBlockSize);
    }

    // The pair has reached the incoming graph, so the outgoing one is finished and
    // waits for collectRetired(). The counter says how long it has been waiting.
    CHECK(fade.hasRetirableGraph());
    CHECK(fade.retirableBlocks() == static_cast<std::uint32_t>(kBlocks));

    // This is the diagnostic the caller did not have: the change is refused *and*
    // the flag says the reason is an uncollected retirement, not a bad topology.
    // beginChange() reports that refusal itself, so a caller that never looks at
    // the flag still leaves a trace.
    CHECK(!fade.beginChange(fullTopology(), pathAConfiguration(100.0f)));
    CHECK(fade.hasRetirableGraph());
    CHECK(fade.retirementStallReports() == 1);

    // A caller that never runs its timer keeps asking and keeps being refused, and
    // the wait keeps growing rather than sticking at one.
    const std::uint32_t waitedBefore = fade.retirableBlocks();
    for (int block = 0; block < 4; ++block) {
        fade.process(input.data(), output.data(), kBlockSize);
        CHECK(!fade.beginChange(fullTopology(), pathAConfiguration(100.0f)));
    }
    CHECK(fade.retirableBlocks() == waitedBefore + 4);
    CHECK(fade.retirementStallReports() == 5);

    // Collecting clears the flag and unblocks the change.
    CHECK(fade.collectRetired());
    CHECK(!fade.hasRetirableGraph());
    CHECK(fade.retirableBlocks() == 0);
    CHECK(fade.beginChange(fullTopology(), pathAConfiguration(100.0f)));
    // A publish that went through is not a stall report.
    CHECK(fade.retirementStallReports() == 5);

    // The graph that becomes the outgoing side of the new pair is fresh, so nothing
    // is retirable for it even though an outgoing graph now exists. No check is made
    // of that here: a change can only be published while nothing is retirable, so
    // both values are already clear before adoptPending() runs, and saying so again
    // would pass with the reset in adoptPending() deleted. That reset is documented
    // as defensive at its site; release() below is the one that can be observed.
    fade.adoptPending();
    CHECK(fade.outgoingGraph() != nullptr);

    // release() clears a counter that is genuinely non-zero.
    fade.setMix(1.0f);
    for (int block = 0; block < kBlocks; ++block) {
        fade.process(input.data(), output.data(), kBlockSize);
    }
    CHECK(fade.hasRetirableGraph());
    CHECK(fade.retirableBlocks() == static_cast<std::uint32_t>(kBlocks));
    CHECK(!fade.beginChange(fullTopology(), pathAConfiguration(100.0f)));
    CHECK(fade.retirementStallReports() == 6);

    fade.release();
    CHECK(!fade.hasRetirableGraph());
    CHECK(fade.retirableBlocks() == 0);

    std::cout << "[PASS] crossfade: a stalled retirement is visible, counted, reported by"
                 " beginChange(), and cleared by collecting or releasing\n";
}

void test_crossfade_topology_change_uses_the_pool() {
    using MorphFX::ModuleType;
    using MorphFX::PreparedGraph;

    MorphFX::GraphCrossfade fade;
    CHECK(fade.prepare(kSampleRate, kBlockSize, 1, fullTopology(),
                       pathAConfiguration(100.0f)));
    fade.adoptPending();

    PreparedGraph* const first = fade.incomingGraph();
    CHECK(first != nullptr);
    CHECK(fade.outgoingGraph() == nullptr); // nothing to fade from yet
    CHECK(!fade.hasPendingChange());

    // 100 ms echo before the change.
    const std::vector<float> before = renderImpulse(fade, 8192);
    float peak = 0.0f;
    CHECK(peakIndex(before, peak) == 4410);

    // A different topology: path B only, 50 ms.
    MorphFX::GraphTopology pathBOnly;
    CHECK(pathBOnly.add(ModuleType::DelayB));
    CHECK(fade.beginChange(pathBOnly, pathBConfiguration(50.0f)));
    CHECK(fade.hasPendingChange());
    // One publish at a time, and nothing is adopted until a block boundary.
    CHECK(!fade.beginChange(pathBOnly, pathBConfiguration(70.0f)));
    CHECK(fade.incomingGraph() == first);

    fade.adoptPending();
    PreparedGraph* const second = fade.incomingGraph();
    CHECK(second != nullptr);
    CHECK(second != first);
    CHECK(fade.outgoingGraph() == first);
    // The pool holds the topologies that were published, not the default.
    CHECK(second->topology() == pathBOnly);
    CHECK(first->topology() == fullTopology());
    // A change is refused while the previous outgoing graph is not retired.
    CHECK(!fade.beginChange(fullTopology(), pathAConfiguration(80.0f)));

    // The pair still renders: the outgoing graph keeps its echo at mix 0, the
    // incoming one at mix 1, and the outgoing echo is gone once fully faded.
    fade.setMix(0.0f);
    const std::vector<float> atStart = renderImpulse(fade, 8192);
    float startPeak = 0.0f;
    CHECK(peakIndex(atStart, startPeak) == 4410);
    CHECK(peakMagnitude(atStart, 2205 - 40, 2205 + 40) < 1e-4f);

    fade.setMix(1.0f);
    const std::vector<float> atEnd = renderImpulse(fade, 8192);
    float endPeak = 0.0f;
    CHECK(peakIndex(atEnd, endPeak) == 2205);
    CHECK(peakMagnitude(atEnd, 4410 - 40, 4410 + 40) < 1e-3f);

    // Retirement goes through the pool: the outgoing graph's memory is freed, and
    // its slot is free for the next change.
    CHECK(fade.collectRetired());
    CHECK(!first->isPrepared());
    // The engine is released, not just flagged: a skipped free would still render.
    CHECK(!first->engine().isPrepared());
    CHECK(fade.outgoingGraph() == nullptr);
    CHECK(!fade.collectRetired());
    CHECK(fade.beginChange(fullTopology(), pathAConfiguration(100.0f)));
    CHECK(fade.hasPendingChange());

    std::cout << "[PASS] crossfade: a topology change is built, adopted and retired "
                 "through the pool and the pair still renders\n";
}

void test_crossfade_aligns_a_latency_difference() {
    using MorphFX::ParameterId;

    // The outgoing graph is bypassed and the incoming one engages the shifter, which reports
    // 50 ms - 2205 frames at 44.1 kHz. The pair delays the outgoing side by that difference so
    // its equal-power sum does not comb, and reports the later figure while both sound (S12b).
    MorphFX::MorphConfiguration bypassed = pathAConfiguration(100.0f);
    bypassed.set(ParameterId::PitchLevel, 0.0f);
    MorphFX::MorphConfiguration engaged = bypassed;
    engaged.set(ParameterId::PitchLevel, 1.0f);

    MorphFX::GraphCrossfade fade;
    CHECK(fade.prepare(kSampleRate, kBlockSize, 1, fullTopology(), bypassed));
    fade.adoptPending();
    CHECK(fade.getLatencySamples() == 0);
    CHECK(fade.getAlignmentFrames() == 0);

    // An echo 100 ms out, and 8192 frames of ring history behind it.
    const std::vector<float> before = renderImpulse(fade, 8192);
    float peak = 0.0f;
    CHECK(peakIndex(before, peak) == 4410);

    CHECK(fade.beginChange(fullTopology(), engaged));
    fade.adoptPending();
    CHECK(fade.getAlignmentFrames() == 2205);
    CHECK(fade.getLatencySamples() == 2205);

    // The mix stays at 0, so only the outgoing graph sounds - delayed by the difference. The
    // echo that would sit at 4410 unaligned is at 4410 + 2205 instead.
    const std::vector<float> aligned = renderImpulse(fade, 8192);
    float alignedPeak = 0.0f;
    CHECK(peakIndex(aligned, alignedPeak) == 4410 + 2205);
    CHECK(peakMagnitude(aligned, 4410 - 40, 4410 + 40) < 1e-4f);

    // The other direction: fading out of the engaged graph into the bypassed one. The incoming
    // side has no history yet, so the fade waits for its own alignment length before moving,
    // and the figure drops to the incoming graph's own once the fade lands.
    MorphFX::GraphCrossfade back;
    CHECK(back.prepare(kSampleRate, kBlockSize, 1, fullTopology(), engaged));
    back.adoptPending();
    CHECK(back.getLatencySamples() == 2205);
    CHECK(back.beginChange(fullTopology(), bypassed));
    back.adoptPending();
    CHECK(back.getAlignmentFrames() == 2205);
    CHECK(back.getLatencySamples() == 2205);

    back.startTransition(1.0f, 100.0f);
    std::vector<float> silence(2205, 0.0f);
    std::vector<float> unused(2205, 0.0f);
    back.process(silence.data(), unused.data(), 2205);
    CHECK(back.getMix() == 0.0f); // held while the ring fills
    back.process(silence.data(), unused.data(), 2205);
    CHECK(back.getMix() > 0.0f);

    back.setMix(1.0f);
    back.process(silence.data(), unused.data(), 64);
    CHECK(back.getLatencySamples() == 0);

    std::cout << "[PASS] crossfade: a latency difference is aligned by delaying the "
                 "shorter graph, and the reported figure follows the pair\n";
}

void test_crossfade_double_change_inside_an_alignment_length_is_unaligned() {
    using MorphFX::ParameterId;

    // Two changes inside one alignment length. The first has no latency difference, so it
    // lands on a graph that owns the ring from its first frame alone; the second wants that
    // graph delayed, and 512 frames of history are not the 2205 the difference needs. The
    // pair leaves the fade unaligned rather than reading slots no hold wrote (S12b).
    MorphFX::MorphConfiguration bypassed = pathAConfiguration(100.0f);
    bypassed.set(ParameterId::PitchLevel, 0.0f);
    MorphFX::MorphConfiguration engaged = bypassed;
    engaged.set(ParameterId::PitchLevel, 1.0f);

    MorphFX::GraphCrossfade fade;
    CHECK(fade.prepare(kSampleRate, kBlockSize, 1, fullTopology(), bypassed));
    fade.adoptPending();
    renderImpulse(fade, 8192); // more of the playing graph's history than a difference

    // The first change keeps the latency, so it fills nothing: once the fade lands, the new
    // graph is the ring's owner with 512 frames behind it.
    CHECK(fade.beginChange(fullTopology(), bypassed));
    fade.adoptPending();
    CHECK(fade.getAlignmentFrames() == 0);
    fade.setMix(1.0f);
    std::vector<float> silence(512, 0.0f);
    fade.process(silence.data(), silence.data(), 512);
    CHECK(fade.collectRetired());

    // The second change asks for the 2205-frame difference, and there is nothing to delay
    // the outgoing side with.
    CHECK(fade.beginChange(fullTopology(), engaged));
    fade.adoptPending();
    CHECK(fade.getAlignmentFrames() == 0); // the fallback, not an alignment over stale slots
    CHECK(fade.getLatencySamples() == 2205);

    // Unaligned means the outgoing side sounds where it arrives: with the mix at zero the
    // echo stays at 4410 rather than moving to 4410 + 2205 or being replaced by ring data.
    std::vector<float> input(8192, 0.0f);
    std::vector<float> output(8192, 0.0f);
    input[0] = 1.0f;
    const auto finiteAndBounded = [](const std::vector<float>& samples) {
        return std::all_of(samples.begin(), samples.end(), [](float sample) {
            return std::isfinite(sample) && std::fabs(sample) <= 1.0f;
        });
    };
    fade.setMix(0.0f);
    for (int offset = 0; offset < 8192; offset += kBlockSize) {
        fade.process(input.data() + offset, output.data() + offset, kBlockSize);
    }
    CHECK(peakMagnitude(output, 4410 - 40, 4410 + 40) > 0.25f);
    CHECK(peakMagnitude(output, 6615 - 100, 6615 + 100) < 1e-3f);
    CHECK(finiteAndBounded(output));

    // The incoming side still arrives at its own figure once the mix is there, so the fade
    // has two endpoints and no hole where the ring would have been read.
    fade.setMix(1.0f);
    std::fill(output.begin(), output.end(), 0.0f);
    for (int offset = 0; offset < 8192; offset += kBlockSize) {
        fade.process(input.data() + offset, output.data() + offset, kBlockSize);
    }
    CHECK(peakMagnitude(output, 6615 - 100, 6615 + 100) > 0.25f);
    CHECK(peakMagnitude(output, 4410 - 40, 4410 + 40) < 1e-3f);
    CHECK(finiteAndBounded(output));

    std::cout << "[PASS] crossfade: a second change inside an alignment length is left "
                 "unaligned, not read from stale slots\n";
}

void test_crossfade_aligned_change_makes_no_allocations() {
    using MorphFX::ParameterId;

    // The alignment ring is the one buffer an aligned change needs, and prepare() sizes it
    // with the pair (S12b). This probe covers the whole audio side of a change that uses it:
    // the block that adopts the published graph, the ring fill, the hold at mix 0, and the
    // per-sample mix.
    MorphFX::MorphConfiguration bypassed = pathAConfiguration(100.0f);
    bypassed.set(ParameterId::PitchLevel, 0.0f);
    MorphFX::MorphConfiguration engaged = bypassed;
    engaged.set(ParameterId::PitchLevel, 1.0f);

    MorphFX::GraphCrossfade fade;
    CHECK(fade.prepare(kSampleRate, kBlockSize, 2, fullTopology(), engaged));
    fade.adoptPending();
    CHECK(fade.getLatencySamples() == 2205);

    std::vector<float> input(static_cast<std::size_t>(kBlockSize) * 2, 0.0f);
    std::vector<float> output(static_cast<std::size_t>(kBlockSize) * 2, 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>(i % 89) / 89.0f - 0.5f;
    }

    // Prime the ring with the outgoing graph's own output; the change below then goes to the
    // shorter side, which is the case that fills the ring while holding the mix at 0.
    for (int block = 0; block < 16; ++block) {
        fade.process(input.data(), output.data(), kBlockSize);
    }

    // Built and published off the audio thread, which is where the allocation belongs.
    CHECK(fade.beginChange(fullTopology(), bypassed));
    fade.startTransition(1.0f, 100.0f);

    // Self-check: a probe that never fires would make the real check vacuous.
    test::beginAllocationProbe();
    float* scratch = new float[64];
    delete[] scratch;
    CHECK(test::endAllocationProbe() > 0);

    test::beginAllocationProbe();
    for (int block = 0; block < 240; ++block) { // 61440 frames: the warm-up and the fade
        fade.process(input.data(), output.data(), kBlockSize);
    }
    const std::size_t allocations = test::endAllocationProbe();

    CHECK(allocations == 0);
    // The change and the ring really engaged: otherwise the probe re-covered the equal-latency
    // path that test_crossfade_process_makes_no_allocations already covers.
    CHECK(fade.getAlignmentFrames() == 2205);
    CHECK(fade.getMix() == 1.0f);

    std::cout << "[PASS] crossfade: an aligned change made " << allocations
              << " allocations over 240 blocks (" << fade.getAlignmentFrames()
              << " frames of alignment)\n";
}

void test_crossfade_sum_holds_power_through_the_fade() {
    // Two copies of the same noise, 2205 frames apart, are uncorrelated, so the pair's power
    // is gainA^2 P + gainB^2 P: a constant sum is exactly what an equal-power law produces,
    // and a linear pan would fall to half the power at the midpoint. Measured through a real
    // timed move rather than at a few sampled static mixes.
    MorphFX::GraphCrossfade fade;
    CHECK(buildPair(fade, pathAConfiguration(100.0f), pathAConfiguration(50.0f)));

    constexpr int kFrames = 98304; // 2.2 s: past both echoes and a 2000 ms move
    std::vector<float> input(static_cast<std::size_t>(kFrames), 0.0f);
    fillNoise(input, 0x5EED1234u);

    fade.setMix(1.0f);
    const std::vector<float> soloB = renderThrough(fade, input);
    fade.setMix(0.0f);
    const std::vector<float> soloA = renderThrough(fade, input);

    // Past both echoes (50 ms is 2205 frames) and the filter's 20 ms ramp, so nothing
    // measured is still settling.
    constexpr int kFrom = 8192;
    const float powerA = meanSquare(soloA, kFrom, kFrames);
    const float powerB = meanSquare(soloB, kFrom, kFrames);
    CHECK(powerA > 1e-4f);
    // The two graphs differ only in delay, so their solo power is the same figure; without
    // that, a constant sum below would be the sum of something else.
    CHECK_NEAR(powerB / powerA, 1.0f, 0.02f);

    // The mix is at 0 now, so this move starts where it should.
    fade.startTransition(1.0f, 2000.0f);
    const std::vector<float> fading = renderThrough(fade, input);
    CHECK(fade.getMix() == 1.0f);

    // Windows are long enough that a window's own sample variance is under 1%: the cross
    // term of two uncorrelated copies falls as 1/sqrt(length), so the 4% bound below is a
    // law check rather than a measurement of one noise excerpt.
    constexpr int kWindow = 16384;
    float worst = 0.0f;
    int windows = 0;
    for (int from = kFrom; from + kWindow <= kFrames; from += kWindow) {
        const float power = meanSquare(fading, from, from + kWindow);
        worst = std::max(worst, std::fabs(power / powerA - 1.0f));
        ++windows;
    }
    CHECK(windows >= 5);
    // The windows span mixes from 0.09 to 0.74, the midpoint among them. A linear law would
    // show a 50% dip there, an order of magnitude outside this bound.
    CHECK(worst < 0.04f);

    std::cout << "[PASS] crossfade: the sum held its power through a 2000 ms move (worst"
                 " window off by " << worst * 100.0f << "%, " << windows << " windows)\n";
}

void test_crossfade_request_to_the_current_mix_jumps() {
    // The adapter now always supplies a duration, because a graph adopted after the request
    // resets the mix and that fade is wanted (S12b). With nothing adopted, the mix already sits
    // at the target, so the same request must still jump: no move, no blend, and no fade held
    // open where none was wanted.
    MorphFX::GraphCrossfade fade;
    CHECK(buildPair(fade, pathAConfiguration(100.0f), pathBConfiguration(50.0f)));

    std::vector<float> silence(kBlockSize, 0.0f);
    std::vector<float> output(kBlockSize, 0.0f);

    fade.setMix(1.0f);
    fade.process(silence.data(), output.data(), kBlockSize);
    CHECK(fade.getMix() == 1.0f);

    fade.startTransition(1.0f, 500.0f);
    // The request carries the duration - that is the S12b change, and where the old
    // "already there" step of zero was dropped.
    CHECK(fade.isTransitioning());
    // The claimed request still jumps, because the mix it finds is the target.
    fade.process(silence.data(), output.data(), kBlockSize);
    CHECK(!fade.isTransitioning());
    CHECK(fade.getMix() == 1.0f);
    // And it stays a jump: no move starts on a later block.
    for (int block = 0; block < 8; ++block) {
        fade.process(silence.data(), output.data(), kBlockSize);
    }
    CHECK(!fade.isTransitioning());
    CHECK(fade.getMix() == 1.0f);

    // The pair is B alone, not a blend of the two: A's 100 ms echo is absent.
    const std::vector<float> after = renderImpulse(fade, 8192);
    float peak = 0.0f;
    CHECK(peakIndex(after, peak) == 2205);
    CHECK(peakMagnitude(after, 4410 - 40, 4410 + 40) < 1e-3f);

    // The same at the other end, and part way, so the rule is about the mix rather than about
    // 1.0: the position does not move and nothing transitions.
    fade.setMix(0.0f);
    fade.process(silence.data(), output.data(), kBlockSize);
    fade.startTransition(0.0f, 500.0f);
    fade.process(silence.data(), output.data(), kBlockSize);
    CHECK(!fade.isTransitioning());
    CHECK(fade.getMix() == 0.0f);

    fade.setMix(0.35f);
    fade.process(silence.data(), output.data(), kBlockSize);
    fade.startTransition(0.35f, 500.0f);
    fade.process(silence.data(), output.data(), kBlockSize);
    CHECK(!fade.isTransitioning());
    CHECK(fade.getMix() == 0.35f);
    for (int block = 0; block < 8; ++block) {
        fade.process(silence.data(), output.data(), kBlockSize);
    }
    CHECK(!fade.isTransitioning());
    CHECK(fade.getMix() == 0.35f);

    std::cout << "[PASS] crossfade: a timed request to the mix already current jumps"
                 " instead of fading\n";
}

void test_crossfade_serviced_retirement() {
    MorphFX::GraphCrossfade fade;
    CHECK(fade.prepare(kSampleRate, kBlockSize, 1, fullTopology(), pathAConfiguration(10.0f)));
    fade.adoptPending();

    MorphFX::GraphTopology pathBOnly;
    CHECK(pathBOnly.add(MorphFX::ModuleType::DelayB));

    std::vector<float> input(512, 0.0f);
    std::vector<float> output(512, 0.0f);
    for (int change = 0; change < 6; ++change) {
        const bool toB = (change % 2) == 0;
        CHECK(fade.beginChange(toB ? pathBOnly : fullTopology(),
                               toB ? pathBConfiguration(20.0f) : pathAConfiguration(10.0f)));
        fade.startTransition(1.0f, 20.0f);
        // Well past the fade, so the outgoing graph is due before it is collected.
        for (int block = 0; block < 40; ++block) {
            fade.process(input.data(), output.data(), 512);
        }
        CHECK(fade.hasRetirableGraph());
        CHECK(fade.collectRetired());
        CHECK(fade.retirementStallReports() == 0);
    }

    std::cout << "[PASS] crossfade: six changes each retire their graph, with no stall\n";
}
