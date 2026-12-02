#include "AllocationProbe.h"
#include "CoreEngine.h"
#include "GraphStateHandoff.h"
#include "GraphTopology.h"
#include "MorphConfiguration.h"
#include "Parameter.h"
#include "TestSupport.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <thread>
#include <vector>

namespace {

constexpr int kSampleRate = 44100;
constexpr int kBlockSize = 256;

MorphFX::MorphConfiguration delayConfiguration(float delayAMs, float delayBMs) {
    MorphFX::MorphConfiguration config;
    config.set(MorphFX::ParameterId::DelayTimeAMs, delayAMs);
    config.set(MorphFX::ParameterId::DelayTimeBMs, delayBMs);
    config.set(MorphFX::ParameterId::FeedbackA, 0.0f);
    config.set(MorphFX::ParameterId::FeedbackB, 0.0f);
    config.set(MorphFX::ParameterId::CrossFeedback, 0.0f);
    config.set(MorphFX::ParameterId::LfoDepthMs, 0.0f);
    config.set(MorphFX::ParameterId::FilterCutoffHz, 20000.0f);
    config.set(MorphFX::ParameterId::MorphPosition, 0.0f);
    return config;
}

std::vector<float> renderImpulse(MorphFX::CoreEngine& engine, int frames) {
    std::vector<float> input(static_cast<std::size_t>(frames), 0.0f);
    std::vector<float> output(static_cast<std::size_t>(frames), 0.0f);
    input[0] = 1.0f;

    int offset = 0;
    while (offset < frames) {
        const int chunk = std::min(kBlockSize, frames - offset);
        engine.process(input.data() + offset, output.data() + offset, chunk);
        offset += chunk;
    }
    return output;
}

int firstNonZeroIndex(const std::vector<float>& buffer) {
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        if (std::fabs(buffer[i]) > 1e-6f) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

} // namespace

void test_graph_state_publishes_at_a_block_boundary() {
    MorphFX::GraphStateHandoff fresh;
    CHECK(fresh.prepare(kSampleRate, kBlockSize, 1));
    CHECK(fresh.active() == nullptr);

    MorphFX::PreparedGraph* const first = fresh.beginBuild();
    CHECK(first != nullptr);
    if (first == nullptr) {
        return; // the rest of the test dereferences it
    }
    // One build at a time: a second call while the first is unpublished would
    // have to reserve the other slot for a graph the pool cannot hold anyway.
    CHECK(fresh.beginBuild() == nullptr);

    CHECK(!fresh.publish(first)); // prepared but never configured
    CHECK(first->configure(MorphFX::GraphTopology::full(),
                           delayConfiguration(100.0f, 250.0f)));
    CHECK(first->isConfigured());
    CHECK(fresh.publish(first));
    CHECK(fresh.hasPending());

    // Published is not active: the audio thread has not reached a block boundary.
    CHECK(fresh.active() == nullptr);
    CHECK(fresh.acquire() == first);
    CHECK(fresh.active() == first);
    CHECK(!fresh.hasPending());

    // Nothing new is waiting, so an audio block keeps its graph.
    CHECK(fresh.acquire() == nullptr);
    CHECK(fresh.acquire() == nullptr);

    // The running graph is never handed back out for a rebuild; the spare slot is.
    MorphFX::PreparedGraph* const spare = fresh.beginBuild();
    CHECK(spare != nullptr);
    CHECK(spare != first);

    // The configuration that was published is the one the engine runs: 100 ms.
    const std::vector<float> output = renderImpulse(first->engine(), 8192);
    CHECK(firstNonZeroIndex(output) == 4410);

    std::cout << "[PASS] graph state: publish is adopted at a block boundary and "
                 "runs its configured graph\n";
}

void test_graph_state_rejects_invalid_publishes() {
    MorphFX::GraphStateHandoff handoff;
    CHECK(handoff.prepare(kSampleRate, kBlockSize, 1));
    CHECK(!handoff.prepare(kSampleRate, kBlockSize, 3)); // beyond channel support
    CHECK(handoff.prepare(kSampleRate, kBlockSize, 1));  // unchanged by the refusal

    MorphFX::PreparedGraph* const graph = handoff.beginBuild();
    CHECK(graph != nullptr);
    if (graph == nullptr) {
        return;
    }

    CHECK(!handoff.publish(nullptr));
    CHECK(!handoff.publish(graph)); // not configured

    // Cross feedback with no delay path to feed is not a graph the engine runs.
    MorphFX::GraphTopology broken;
    CHECK(broken.add(MorphFX::ModuleType::CrossFeedback));
    CHECK(!graph->configure(broken, delayConfiguration(10.0f, 20.0f)));
    CHECK(!graph->isConfigured());
    CHECK(!handoff.publish(graph)); // still unusable

    CHECK(graph->configure(MorphFX::GraphTopology::full(),
                           delayConfiguration(10.0f, 20.0f)));

    // A graph the pool does not own would not be kept alive for the audio thread.
    MorphFX::PreparedGraph foreign;
    CHECK(foreign.setFormat(kSampleRate, kBlockSize, 1));
    CHECK(foreign.configure(MorphFX::GraphTopology::full(),
                            delayConfiguration(10.0f, 20.0f)));
    CHECK(!handoff.publish(&foreign));

    CHECK(handoff.publish(graph));
    CHECK(handoff.hasPending());

    // One publish at a time: the mailbox holds a single graph.
    MorphFX::PreparedGraph* const other = handoff.beginBuild();
    CHECK(other != nullptr && other != graph);
    if (other == nullptr) {
        return;
    }
    CHECK(other->configure(MorphFX::GraphTopology::full(),
                           delayConfiguration(30.0f, 40.0f)));
    CHECK(!handoff.publish(other));

    CHECK(handoff.acquire() == graph);
    CHECK(!handoff.publish(handoff.active())); // the running graph is not a candidate
    CHECK(handoff.publish(other));             // the mailbox is free again

    std::cout << "[PASS] graph state: invalid, foreign and double publishes are "
                 "refused\n";
}

void test_graph_state_retires_the_replaced_graph() {
    MorphFX::GraphStateHandoff handoff;
    CHECK(handoff.prepare(kSampleRate, kBlockSize, 1));

    MorphFX::PreparedGraph* const graphA = handoff.beginBuild();
    CHECK(graphA != nullptr);
    if (graphA == nullptr) {
        return;
    }
    CHECK(graphA->configure(MorphFX::GraphTopology::full(),
                            delayConfiguration(100.0f, 250.0f)));
    CHECK(handoff.publish(graphA));
    CHECK(handoff.acquire() == graphA);
    CHECK(handoff.active() == graphA);

    MorphFX::PreparedGraph* const graphB = handoff.beginBuild();
    CHECK(graphB != nullptr && graphB != graphA);
    if (graphB == nullptr) {
        return;
    }
    CHECK(graphB->configure(MorphFX::GraphTopology::full(),
                            delayConfiguration(50.0f, 75.0f)));
    CHECK(handoff.publish(graphB));

    // Both slots are committed: active A, waiting B. No third build.
    CHECK(handoff.beginBuild() == nullptr);

    CHECK(handoff.acquire() == graphB);
    CHECK(handoff.active() == graphB);

    // The audio thread has released A; the control thread frees it.
    MorphFX::PreparedGraph* const retired = handoff.reclaim();
    CHECK(retired == graphA);
    if (retired == nullptr) {
        return; // a failed retirement must report, not crash on the next line
    }
    CHECK(!retired->isPrepared());
    CHECK(!retired->isConfigured());
    CHECK(handoff.reclaim() == nullptr);

    // The slot is free again and comes back empty, not with A's state.
    MorphFX::PreparedGraph* const reuse = handoff.beginBuild();
    CHECK(reuse == graphA);
    if (reuse == nullptr) {
        return;
    }
    // A build slot holds a format and no engine (S12a): configure() creates the engine for the
    // build's own set, so a reused slot cannot carry the previous graph's modules either.
    CHECK(!reuse->isPrepared());
    CHECK(!reuse->isConfigured());

    std::cout << "[PASS] graph state: the replaced graph is retired off the audio "
                 "thread and reused empty\n";
}

void test_graph_state_initialisation_is_deterministic() {
    MorphFX::GraphStateHandoff handoff;
    CHECK(handoff.prepare(kSampleRate, kBlockSize, 1));

    MorphFX::PreparedGraph* slot = handoff.beginBuild();
    CHECK(slot != nullptr);
    if (slot == nullptr) {
        return;
    }
    CHECK(slot->configure(MorphFX::GraphTopology::full(),
                          delayConfiguration(100.0f, 250.0f)));
    CHECK(handoff.publish(slot));
    CHECK(handoff.acquire() == slot);

    // 8192 frames: the 100 ms echo at 4410 has to fit, or this compares two
    // silent buffers and proves nothing.
    const std::vector<float> first = renderImpulse(slot->engine(), 8192);
    CHECK(firstNonZeroIndex(first) == 4410);

    // Replace it, which retires its state, then rebuild the same slot with the
    // same configuration. A deterministic initialisation means identical output.
    MorphFX::PreparedGraph* const replacement = handoff.beginBuild();
    CHECK(replacement != nullptr);
    if (replacement == nullptr) {
        return;
    }
    CHECK(replacement->configure(MorphFX::GraphTopology::full(),
                                 delayConfiguration(20.0f, 30.0f)));
    CHECK(handoff.publish(replacement));
    CHECK(handoff.acquire() == replacement);
    CHECK(handoff.reclaim() == slot);
    CHECK(!slot->isPrepared());

    MorphFX::PreparedGraph* const rebuilt = handoff.beginBuild();
    CHECK(rebuilt == slot);
    if (rebuilt == nullptr) {
        return;
    }
    CHECK(rebuilt->configure(MorphFX::GraphTopology::full(),
                             delayConfiguration(100.0f, 250.0f)));
    CHECK(handoff.publish(rebuilt));
    CHECK(handoff.acquire() == rebuilt);

    const std::vector<float> second = renderImpulse(rebuilt->engine(), 8192);
    CHECK(firstNonZeroIndex(second) == 4410);
    CHECK(first == second);

    std::cout << "[PASS] graph state: a rebuilt slot reproduces its output sample "
                 "for sample\n";
}

void test_graph_state_retired_graph_is_inert() {
    MorphFX::GraphStateHandoff handoff;
    CHECK(handoff.prepare(48000, kBlockSize, 1));

    MorphFX::PreparedGraph* const first = handoff.beginBuild();
    CHECK(first != nullptr);
    if (first == nullptr) {
        return;
    }
    CHECK(first->configure(MorphFX::GraphTopology::full(),
                           delayConfiguration(2.0f, 4.0f)));
    CHECK(handoff.publish(first));
    CHECK(handoff.acquire() == first);

    // Give the graph real state: this input produces signal through a live
    // engine, which is what makes the silence check after retirement meaningful.
    std::vector<float> input(static_cast<std::size_t>(kBlockSize), 0.1f);
    std::vector<float> live(static_cast<std::size_t>(kBlockSize), 0.0f);
    for (int block = 0; block < 4; ++block) {
        first->engine().process(input.data(), live.data(), kBlockSize);
    }
    float livePeak = 0.0f;
    for (float value : live) {
        livePeak = std::max(livePeak, std::fabs(value));
    }
    CHECK(livePeak > 0.05f);

    // Replace it, so it becomes the graph the control thread must retire.
    MorphFX::PreparedGraph* const second = handoff.beginBuild();
    CHECK(second != nullptr);
    if (second == nullptr) {
        return;
    }
    CHECK(second->configure(MorphFX::GraphTopology::full(),
                            delayConfiguration(2.0f, 4.0f)));
    CHECK(handoff.publish(second));
    CHECK(handoff.acquire() == second);

    MorphFX::PreparedGraph* const retired = handoff.reclaim();
    CHECK(retired == first);
    if (retired == nullptr) {
        return;
    }

    // Retirement is visible in the engine itself, not only in the graph's flag: a
    // released engine owns no buffers and cannot render.
    CHECK(!retired->engine().isPrepared());
    CHECK(!retired->isPrepared());

    // The same input that produced signal above must now leave the buffer alone.
    // A reclaim() that unlinked the graph without freeing it would still render,
    // because the engine would still be prepared and full of state.
    std::vector<float> after(static_cast<std::size_t>(kBlockSize), 0.0f);
    for (int block = 0; block < 4; ++block) {
        retired->engine().process(input.data(), after.data(), kBlockSize);
    }
    float retiredPeak = 0.0f;
    for (float value : after) {
        retiredPeak = std::max(retiredPeak, std::fabs(value));
    }
    CHECK(retiredPeak == 0.0f);

    std::cout << "[PASS] graph state: a retired graph is inert (same input, retired "
                 "engine peak " << retiredPeak << ")\n";
}

void test_graph_state_audio_path_makes_no_allocations() {
    MorphFX::GraphStateHandoff handoff;
    CHECK(handoff.prepare(kSampleRate, kBlockSize, 2));

    MorphFX::PreparedGraph* const graph = handoff.beginBuild();
    CHECK(graph != nullptr);
    if (graph == nullptr) {
        return;
    }
    CHECK(graph->configure(MorphFX::GraphTopology::full(),
                           delayConfiguration(40.0f, 90.0f)));
    CHECK(handoff.publish(graph));

    std::vector<float> input(static_cast<std::size_t>(kBlockSize) * 2, 0.0f);
    std::vector<float> output(input.size(), 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>((i * 17) % 89) / 89.0f - 0.5f;
    }

    // Self-check: a probe that never fires would make the real check vacuous.
    test::beginAllocationProbe();
    float* scratch = new float[16];
    delete[] scratch;
    CHECK(test::endAllocationProbe() > 0);

    MorphFX::PreparedGraph* current = nullptr;
    test::beginAllocationProbe();
    for (int block = 0; block < 64; ++block) {
        MorphFX::PreparedGraph* const adopted = handoff.acquire();
        if (adopted != nullptr) {
            current = adopted;
        }
        if (current != nullptr) {
            current->engine().process(input.data(), output.data(), kBlockSize);
        }
    }
    const std::size_t allocations = test::endAllocationProbe();

    CHECK(current != nullptr);
    CHECK(allocations == 0);
    std::cout << "[PASS] graph state: acquire and process made " << allocations
              << " allocations over 64 blocks\n";
}

void test_graph_state_survives_concurrent_publishing() {
    // The audio loop runs until the control thread has published everything, not
    // for a fixed number of blocks: a fixed count finishes before the control
    // thread starts in a Release build, which would make the test vacuous.
    constexpr int kMaxAudioBlocks = 50000;
    constexpr int kMaxPublications = 100;

    MorphFX::GraphStateHandoff handoff;
    CHECK(handoff.prepare(48000, kBlockSize, 1));

    MorphFX::PreparedGraph* const initial = handoff.beginBuild();
    CHECK(initial != nullptr);
    CHECK(initial->configure(MorphFX::GraphTopology::full(),
                             delayConfiguration(2.0f, 4.0f)));
    CHECK(handoff.publish(initial));

    std::atomic<bool> stop{false};
    std::atomic<int> publications{0};
    std::atomic<int> retirements{0};
    // Reclaims that handed back a slot which had not been freed. The audio path
    // cannot see this - the slot is rebuilt either way - so it is counted here.
    std::atomic<int> unretired{0};

    const auto reclaimOne = [&handoff, &retirements, &unretired]() {
        MorphFX::PreparedGraph* const freed = handoff.reclaim();
        if (freed == nullptr) {
            return false;
        }
        if (freed->isPrepared() || freed->isConfigured()) {
            unretired.fetch_add(1, std::memory_order_relaxed);
        }
        retirements.fetch_add(1, std::memory_order_relaxed);
        return true;
    };

    std::thread control([&handoff, &stop, &publications, &reclaimOne]() {
        int built = 0;
        while (!stop.load(std::memory_order_relaxed)) {
            if (built >= kMaxPublications) {
                reclaimOne();
                continue;
            }

            MorphFX::PreparedGraph* const slot = handoff.beginBuild();
            if (slot == nullptr) {
                reclaimOne();
                continue;
            }

            const float delay = 2.0f + static_cast<float>(built % 11);
            if (!slot->configure(MorphFX::GraphTopology::full(),
                                 delayConfiguration(delay, delay + 1.0f))) {
                continue;
            }

            bool published = false;
            for (int attempt = 0; attempt < 1000 && !published; ++attempt) {
                published = handoff.publish(slot);
                if (!published) {
                    reclaimOne();
                }
            }
            if (published) {
                publications.fetch_add(1, std::memory_order_relaxed);
            }
            ++built;
        }
    });

    std::vector<float> input(static_cast<std::size_t>(kBlockSize), 0.1f);
    std::vector<float> output(static_cast<std::size_t>(kBlockSize), 0.0f);

    MorphFX::PreparedGraph* current = nullptr;
    bool everyGraphPrepared = true;
    bool everyTopologyValid = true;
    bool everySampleFinite = true;
    int silentRun = 0;
    int longestSilentRun = 0;

    for (int block = 0; block < kMaxAudioBlocks &&
                        publications.load(std::memory_order_relaxed) < kMaxPublications;
         ++block) {
        MorphFX::PreparedGraph* const adopted = handoff.acquire();
        if (adopted != nullptr) {
            current = adopted;
        }
        if (current == nullptr) {
            continue;
        }

        everyGraphPrepared = everyGraphPrepared && current->isPrepared();
        everyTopologyValid =
            everyTopologyValid && current->topology() == MorphFX::GraphTopology::full();

        // A graph released while in use would leave this buffer untouched, so
        // zeroing it first turns that bug into silence rather than stale audio.
        std::fill(output.begin(), output.end(), 0.0f);
        current->engine().process(input.data(), output.data(), kBlockSize);

        float energy = 0.0f;
        for (float value : output) {
            everySampleFinite = everySampleFinite && std::isfinite(value);
            energy += std::fabs(value);
        }
        silentRun = (energy > 1e-9f) ? 0 : silentRun + 1;
        longestSilentRun = std::max(longestSilentRun, silentRun);
    }

    stop.store(true, std::memory_order_relaxed);
    control.join();

    // Drain whatever the control thread left in the mailbox.
    while (reclaimOne()) {
    }

    CHECK(publications.load() == kMaxPublications);
    CHECK(retirements.load() > 0);
    // Every reclaimed slot came back empty: retirement frees, not just unlinks.
    CHECK(unretired.load() == 0);
    CHECK(current != nullptr);
    CHECK(handoff.active() != nullptr);
    CHECK(everyGraphPrepared);
    CHECK(everyTopologyValid);
    CHECK(everySampleFinite);
    // A cold graph is silent while its delay line fills (a few blocks at these
    // delays); a graph retired under the audio thread stays silent for ever.
    CHECK(longestSilentRun <= 16);

    std::cout << "[PASS] graph state: " << publications.load()
              << " publications and " << retirements.load()
              << " retirements while the audio thread ran, longest silent run "
              << longestSilentRun << " blocks, all reclaimed slots empty\n";
}
