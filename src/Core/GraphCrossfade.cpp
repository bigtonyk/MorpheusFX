#include "GraphCrossfade.h"

#include "MathConstants.h"
#include "PitchShifter.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace MorphFX {

CrossfadeGains equalPowerGains(float mix) {
    const float position = std::clamp(mix, 0.0f, 1.0f);
    // Exact endpoints: a completed transition must be the target graph alone.
    if (position <= 0.0f) {
        return {1.0f, 0.0f};
    }
    if (position >= 1.0f) {
        return {0.0f, 1.0f};
    }
    const double angle = static_cast<double>(position) * (kPiDouble * 0.5);
    return {static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle))};
}

TransitionMode chooseTransitionMode(const TransitionBudget& budget) {
    // A NaN budget fails the comparison and takes the cheaper path.
    return (budget.maxGraphEquivalents >= kDualGraphCostRatio)
               ? TransitionMode::DualGraphCrossfade
               : TransitionMode::SingleGraphSwap;
}

bool GraphCrossfade::prepare(int sampleRate, int blockSize, int numChannels,
                             const GraphTopology& topology,
                             const MorphConfiguration& configuration, DiffusionTable table) {
    release();
    if (sampleRate <= 0 || blockSize <= 0 || numChannels <= 0) {
        return false;
    }
    if (!m_pool.prepare(sampleRate, blockSize, numChannels)) {
        return false;
    }

    const int channels = std::min(numChannels, CoreEngine::kMaxChannels);
    m_sampleRate = sampleRate;
    m_blockSize = blockSize;
    m_numChannels = channels;
    m_scratchA.assign(static_cast<std::size_t>(blockSize) * channels, 0.0f);
    m_scratchB.assign(static_cast<std::size_t>(blockSize) * channels, 0.0f);

    // The alignment buffer is sized for the largest figure any graph can report at this rate -
    // the engaged shifter - and allocated with the rest, so a fade never allocates (S12b).
    m_alignCapacity =
        static_cast<std::size_t>(std::max(1, PitchShifter::latencyFor(sampleRate)));
    m_align.assign(m_alignCapacity * static_cast<std::size_t>(channels), 0.0f);
    m_alignWrite = 0;
    m_alignFrames = 0;
    m_alignOutgoing = false;
    m_warmupFrames = 0;
    m_ringOwner = nullptr;
    m_ringFrames = 0;

    PreparedGraph* const first = m_pool.beginBuild();
    if (first == nullptr || !first->configure(topology, configuration, table) ||
        !m_pool.publish(first)) {
        release();
        return false;
    }

    m_mix.store(1.0f, std::memory_order_relaxed);
    m_target = 1.0f;
    m_requestedTarget = 1.0f;
    m_stepPerSample = 0.0f;
    m_moving = false;
    m_transitioning.store(false, std::memory_order_relaxed);
    m_request.store(kNoMove, std::memory_order_relaxed);
    m_prepared = true;
    return true;
}

void GraphCrossfade::release() {
    m_pool.release();
    m_out.store(nullptr, std::memory_order_relaxed);
    m_outRetirable.store(false, std::memory_order_relaxed);
    m_retirableBlocks.store(0, std::memory_order_relaxed);
    // The next stall is a new episode and gets its own line.
    m_stallLogged = false;
    m_scratchA.clear();
    m_scratchB.clear();
    m_align.clear();
    m_alignCapacity = 0;
    m_alignWrite = 0;
    m_alignFrames = 0;
    m_alignOutgoing = false;
    m_warmupFrames = 0;
    m_ringOwner = nullptr;
    m_ringFrames = 0;
    m_sampleRate = 0;
    m_blockSize = 0;
    m_numChannels = 0;
    m_prepared = false;
    m_moving = false;
    m_transitioning.store(false, std::memory_order_relaxed);
    m_request.store(kNoMove, std::memory_order_relaxed);
}

void GraphCrossfade::adoptPending() {
    PreparedGraph* const previous = m_pool.active();
    PreparedGraph* const adopted = m_pool.acquire();
    if (adopted == nullptr) {
        return;
    }

    m_out.store(previous, std::memory_order_release);
    // Defensive, and unreachable as the protocol stands: adoption only happens for
    // a publish, beginChange() refuses to publish while an outgoing graph exists,
    // and an outgoing graph exists for exactly as long as a retirement can be due.
    // Both values are therefore already clear here, and removing these two lines
    // leaves the whole suite passing. They are reset anyway so that a future change
    // to the publish rule cannot make a new pair inherit the retirement of the graph
    // it just replaced. No test covers them; the one that looks like it does says so.
    m_outRetirable.store(false, std::memory_order_relaxed);
    m_retirableBlocks.store(0, std::memory_order_relaxed);

    // The fade belongs to the pair: a new incoming graph restarts it at 0, so the
    // output stays on the graph that was already rendering. With nothing to fade
    // from, the first graph plays alone.
    const float position = (previous == nullptr) ? 1.0f : 0.0f;
    m_mix.store(position, std::memory_order_relaxed);
    m_target = position;
    m_stepPerSample = 0.0f;
    m_moving = false;
    m_transitioning.store(false, std::memory_order_relaxed);
    // A move requested for the new pair is claimed on this same block, after the
    // adoption: applyPendingRequest() runs next.

    // Alignment is latched here, where both graphs' figures are known before either
    // renders (S12b). The shorter side is delayed by the difference, and the ring is
    // primed if it has been fed by that side; a graph that has just started waits out
    // its own alignment length before the fade may move.
    if (previous == nullptr) {
        m_alignFrames = 0;
        m_warmupFrames = 0;
        return;
    }
    const int incomingLatency = adopted->engine().getLatencySamples();
    const int outgoingLatency = previous->engine().getLatencySamples();
    m_alignFrames = std::abs(incomingLatency - outgoingLatency);
    m_alignOutgoing = outgoingLatency < incomingLatency;
    m_warmupFrames = 0;
    if (m_alignFrames == 0) {
        return;
    }
    const PreparedGraph* const delayed = m_alignOutgoing ? previous : adopted;
    const bool primed =
        m_ringOwner == delayed && m_ringFrames >= static_cast<std::size_t>(m_alignFrames);
    if (primed) {
        return;
    }
    if (m_alignOutgoing) {
        // The outgoing side has no stored history to delay, and delaying its first
        // frames would be a hole in the sound: leave this fade unaligned rather than
        // mute it. Reachable only when the pair changes twice inside one alignment length.
        m_alignFrames = 0;
        return;
    }
    // The incoming side starts with this fade: feed the ring its own output for the
    // difference, with the mix held at 0 so the outgoing graph keeps playing alone. The ring is
    // not cleared: the fade moves only after one alignment length of writes, so every slot read
    // holds a frame from this episode (S12b).
    m_ringOwner = delayed;
    m_ringFrames = 0;
    m_warmupFrames = m_alignFrames;
}

void GraphCrossfade::reportRetirementStall() {
    ++m_retirementStallReports;
    // One line per stall episode. Repeating it would add nothing a caller cannot
    // get from the count, which keeps climbing for as long as the stall lasts and
    // is already reset when the graph is collected.
    if (m_stallLogged) {
        return;
    }
    m_stallLogged = true;
    const std::uint32_t waited = retirableBlocks();
    std::fprintf(stderr,
                 "MorphFX: change refused, the outgoing graph has been waiting %u"
                 " block%s for collectRetired(); is the retirement timer running?\n",
                 static_cast<unsigned>(waited), waited == 1 ? "" : "s");
}

bool GraphCrossfade::beginChange(const GraphTopology& topology,
                                 const MorphConfiguration& configuration,
                                 DiffusionTable table) {
    if (!m_prepared) {
        return false;
    }
    // A change is only meaningful when the previous one is finished and retired:
    // the pool has two slots, and a third state would need a third.
    //
    // Two refusals share this branch and only one of them is a fault: the fade may
    // still be running, which is normal, or it may be finished with nobody
    // collecting it, which is the forgotten timer. The second is the one with no
    // other symptom, so it is reported here, where the caller's own thread is
    // already paying for a control-thread call.
    if (m_out.load(std::memory_order_acquire) != nullptr) {
        if (hasRetirableGraph()) {
            reportRetirementStall();
        }
        return false;
    }
    if (m_pool.hasPending()) {
        return false;
    }

    PreparedGraph* const graph = m_pool.beginBuild();
    if (graph == nullptr) {
        return false;
    }

    // configure() refuses an invalid set, or one this format cannot hold, before it allocates;
    // abandoning the slot is all a refused change leaves to clean up.
    if (!graph->configure(topology, configuration, table) || !m_pool.publish(graph)) {
        m_pool.abandonBuild();
        return false;
    }
    return true;
}

bool GraphCrossfade::enterAudioBlock() {
    std::uint32_t expected = kGateIdle;
    return m_gate.compare_exchange_strong(expected, kGateBlock,
                                          std::memory_order_acquire,
                                          std::memory_order_relaxed);
}

void GraphCrossfade::leaveAudioBlock() {
    m_gate.store(kGateIdle, std::memory_order_release);
}

void GraphCrossfade::pinToIncoming() {
    m_mix.store(1.0f, std::memory_order_relaxed);
    m_target = 1.0f;
    m_stepPerSample = 0.0f;
    m_moving = false;
    m_transitioning.store(false, std::memory_order_relaxed);
    // A retarget cannot be honoured without the outgoing graph, so it is dropped
    // rather than left to fade toward a graph that no longer exists.
    m_request.store(kNoMove, std::memory_order_release);
}

bool GraphCrossfade::collectRetired() {
    if (m_out.load(std::memory_order_acquire) == nullptr) {
        return false;
    }
    if (!m_outRetirable.load(std::memory_order_acquire)) {
        return false;
    }

    // The gate is what makes the block in flight observable. While a block holds
    // it, that block may still be writing through the outgoing pointer, so this
    // call defers instead of racing it - the caller retries on a later callback.
    std::uint32_t expected = kGateIdle;
    if (!m_gate.compare_exchange_strong(expected, kGateReclaiming,
                                        std::memory_order_acq_rel,
                                        std::memory_order_acquire)) {
        return false;
    }

    // The free happens while the gate is still held: no block can be holding this
    // graph, and no change can be published either, because beginChange() still
    // sees an outgoing graph. That makes the free correct on its own terms instead
    // of leaning on the pool's spare-slot rule to keep publishes away.
    //
    // reclaim() frees the graph the audio thread replaced; the same adoption that
    // made the incoming graph current recorded it as replaced.
    PreparedGraph* const freed = m_pool.reclaim();
    if (freed == nullptr) {
        // Nothing was recorded as replaced, so the graph is left where it is
        // rather than being lost: the pointer stays valid and a later call retries.
        m_gate.store(kGateIdle, std::memory_order_release);
        return false;
    }

    // Cleared only now, so a block that starts after the gate is released finds no
    // outgoing graph instead of a freed one. release, not acq_rel: a store may not
    // carry an acquire, and the debug STL rejects that order.
    //
    // Pointer before flag, deliberately: hasRetirableGraph() combines the two, and a
    // reader that polls while this runs must not be told a graph is retirable after
    // it has been freed - the pointer being gone first makes that pair read as no.
    m_out.store(nullptr, std::memory_order_release);
    // The ring may have been holding the graph just freed; the identity is cleared rather
    // than left to name a slot that is now empty.
    m_ringOwner = nullptr;
    m_ringFrames = 0;
    m_outRetirable.store(false, std::memory_order_relaxed);
    m_retirableBlocks.store(0, std::memory_order_relaxed);
    // Same as release(): a later stall is a new episode and is announced again.
    m_stallLogged = false;
    m_gate.store(kGateIdle, std::memory_order_release);
    return true;
}

void GraphCrossfade::reset() {
    if (PreparedGraph* const incoming = m_pool.active()) {
        incoming->engine().reset();
    }
    if (PreparedGraph* const outgoing = m_out.load(std::memory_order_acquire)) {
        outgoing->engine().reset();
    }
}

std::uint64_t GraphCrossfade::packMove(float target, float stepPerSample) {
    return (static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(target)) << 32) |
           std::bit_cast<std::uint32_t>(stepPerSample);
}

float GraphCrossfade::targetOf(std::uint64_t move) {
    return std::bit_cast<float>(static_cast<std::uint32_t>(move >> 32));
}

float GraphCrossfade::stepOf(std::uint64_t move) {
    return std::bit_cast<float>(static_cast<std::uint32_t>(move & 0xFFFFFFFFu));
}

void GraphCrossfade::setMix(float mix) {
    const float position = std::clamp(mix, 0.0f, 1.0f);
    m_requestedTarget = position;
    m_transitioning.store(false, std::memory_order_relaxed);
    // A step of zero is an immediate jump, applied at the next block boundary.
    m_request.store(packMove(position, 0.0f), std::memory_order_release);
}

void GraphCrossfade::startTransition(float target, float durationMs) {
    const float clamped = std::clamp(target, 0.0f, 1.0f);
    m_requestedTarget = clamped;

    float step = 0.0f; // zero means "jump": no duration
    // The duration is carried even when the mix reads the target now: a graph change adopted
    // before the request is claimed resets the mix, and that fade is the one being asked for.
    // A claim that finds the mix already at the target still jumps, so this cannot start a
    // zero-travel move.
    if (durationMs > 0.0f) {
        // The running graph, or the first one published before its first block is
        // adopted, carries the prepared rate; the stored rate is the fallback when
        // neither exists yet.
        const PreparedGraph* const incoming = incomingGraph();
        const int graphRate = (incoming != nullptr) ? incoming->engine().getSampleRate() : 0;
        const int sampleRate = (graphRate > 0) ? graphRate
                               : (m_sampleRate > 0 ? m_sampleRate : 44100);
        const double durationSamples =
            std::max(1.0, static_cast<double>(durationMs) * 0.001 * sampleRate);
        step = static_cast<float>(1.0 / durationSamples);
    }

    m_transitioning.store(step > 0.0f, std::memory_order_relaxed);
    m_request.store(packMove(clamped, step), std::memory_order_release);
}

void GraphCrossfade::applyPendingRequest() {
    const std::uint64_t pending = m_request.load(std::memory_order_acquire);
    if (pending == kNoMove) {
        return;
    }
    // Claim the request. Exchanging is also what lets the same target and duration
    // be requested twice: the second one is a new word, not a repeated value.
    const std::uint64_t claimed = m_request.exchange(kNoMove, std::memory_order_acq_rel);
    if (claimed == kNoMove) {
        return;
    }

    const float target = std::clamp(targetOf(claimed), 0.0f, 1.0f);
    const float step = stepOf(claimed);
    const float mix = m_mix.load(std::memory_order_relaxed);

    // A fade back below 1 with an outgoing graph still present needs the delayed
    // side's own history in the ring. While the pair sat at 1 the ring may have been
    // refilled by the incoming graph, so check ownership before moving: an unprimed
    // ring would mix one graph's history into the other, so the pair runs unaligned.
    PreparedGraph* const outgoing = m_out.load(std::memory_order_acquire);
    if (outgoing != nullptr && target < 1.0f && m_alignFrames > 0) {
        const PreparedGraph* const delayed =
            m_alignOutgoing ? outgoing : m_pool.active();
        if (delayed == nullptr || m_ringOwner != delayed ||
            m_ringFrames < static_cast<std::size_t>(m_alignFrames)) {
            m_alignFrames = 0;
            m_warmupFrames = 0;
        }
    }

    m_target = target;
    if (target != mix && step > 0.0f) {
        m_stepPerSample = step;
        m_moving = true;
        m_transitioning.store(true, std::memory_order_relaxed);
        return;
    }

    // Either already there or a jump: both leave the move idle.
    m_stepPerSample = 0.0f;
    m_moving = false;
    m_mix.store(target, std::memory_order_relaxed);
    m_transitioning.store(false, std::memory_order_relaxed);
}

void GraphCrossfade::startTransition(float target, float durationMs,
                                     const TransitionBudget& budget) {
    setMode(chooseTransitionMode(budget));
    startTransition(target, durationMs);
}

float GraphCrossfade::mixAfter(int frames) const {
    const float mix = m_mix.load(std::memory_order_relaxed);
    if (!m_moving || frames <= 0) {
        return mix;
    }
    const float travel = m_stepPerSample * static_cast<float>(frames);
    const float remaining = m_target - mix;
    if (std::fabs(remaining) <= travel) {
        return m_target;
    }
    return mix + ((remaining > 0.0f) ? travel : -travel);
}

int GraphCrossfade::getLatencySamples() const {
    if (!m_prepared) {
        return 0;
    }
    const PreparedGraph* const incoming = incomingGraph();
    if (incoming == nullptr) {
        return 0;
    }
    const int incomingLatency = incoming->engine().getLatencySamples();
    const PreparedGraph* const outgoing = m_out.load(std::memory_order_acquire);
    if (outgoing == nullptr) {
        return incomingLatency;
    }
    const float mix = m_mix.load(std::memory_order_relaxed);
    // The pair is aligned to the later figure, so the host has to compensate the larger one
    // for as long as both graphs sound. The swap has no overlap: its figure moves at the
    // silence in the middle, where the audible graph changes (S12b).
    if (m_mode.load(std::memory_order_relaxed) == TransitionMode::DualGraphCrossfade) {
        return (mix < 1.0f) ? std::max(incomingLatency, outgoing->engine().getLatencySamples())
                            : incomingLatency;
    }
    return (mix < 0.5f) ? outgoing->engine().getLatencySamples() : incomingLatency;
}

void GraphCrossfade::feedRing(const std::vector<float>& samples, std::size_t frameOffset,
                              const PreparedGraph* owner) {
    if (m_align.empty()) {
        return;
    }
    if (m_ringOwner != owner) {
        m_ringOwner = owner;
        m_ringFrames = 0;
    }
    for (int channel = 0; channel < m_numChannels; ++channel) {
        m_align[m_alignWrite * static_cast<std::size_t>(m_numChannels) +
                static_cast<std::size_t>(channel)] =
            samples[frameOffset + static_cast<std::size_t>(channel)];
    }
    if (++m_alignWrite == m_alignCapacity) {
        m_alignWrite = 0;
    }
    if (m_ringFrames < m_alignCapacity) {
        ++m_ringFrames;
    }
}

void GraphCrossfade::advanceMix() {
    // A fade whose alignment ring is still filling holds at 0: the outgoing graph is
    // what is audible, and the incoming one must have a full difference of its own
    // history before its gain can rise (S12b).
    if (m_warmupFrames > 0) {
        --m_warmupFrames;
        return;
    }
    if (!m_moving) {
        return;
    }
    const float mix = m_mix.load(std::memory_order_relaxed);
    const float remaining = m_target - mix;
    if (std::fabs(remaining) <= m_stepPerSample) {
        m_mix.store(m_target, std::memory_order_relaxed);
        m_moving = false;
        m_transitioning.store(false, std::memory_order_relaxed);
    } else {
        m_mix.store(mix + ((remaining > 0.0f) ? m_stepPerSample : -m_stepPerSample),
                    std::memory_order_relaxed);
    }
}

void GraphCrossfade::process(const float* input, float* output, int numSamples,
                            const float* key) {
    if (!m_prepared || input == nullptr || output == nullptr || numSamples <= 0) {
        return;
    }

    // Adoption and retargets happen between blocks, never inside one.
    adoptPending();
    applyPendingRequest();

    PreparedGraph* const incoming = m_pool.active();
    if (incoming == nullptr) {
        return;
    }

    // Take the block gate before touching the outgoing graph: collectRetired()
    // frees that graph, and the gate is what stops the free landing in this
    // block. Nothing to protect when there is no outgoing graph, so the steady
    // state costs no atomic here.
    PreparedGraph* outgoing = m_out.load(std::memory_order_acquire);
    bool gateHeld = false;
    if (outgoing != nullptr) {
        gateHeld = enterAudioBlock();
        if (gateHeld) {
            // Re-read under the gate: the pointer cannot change while it is held.
            outgoing = m_out.load(std::memory_order_relaxed);
        } else {
            // The control thread is reclaiming it. This block renders the incoming
            // graph alone, which is exactly what mix 1 already sounds like.
            outgoing = nullptr;
            pinToIncoming();
        }
    }

    const TransitionMode mode = m_mode.load(std::memory_order_relaxed);
    // Latched at adoption, so the per-frame loop reads plain values rather than members (S12b).
    const bool hasAlignment = m_alignFrames > 0;
    const bool delayOutgoing = m_alignOutgoing;

    int offset = 0;
    while (offset < numSamples) {
        const int frames = std::min(m_blockSize, numSamples - offset);
        const std::size_t blockOffset = static_cast<std::size_t>(offset) * m_numChannels;
        const float* const keyChunk = key != nullptr ? key + blockOffset : nullptr;

        if (mode == TransitionMode::DualGraphCrossfade) {
            incoming->engine().process(input + blockOffset, m_scratchB.data(), frames,
                                       keyChunk);
            if (outgoing != nullptr) {
                outgoing->engine().process(input + blockOffset, m_scratchA.data(), frames,
                                           keyChunk);
            }

            for (int frame = 0; frame < frames; ++frame) {
                // One step per sample, so a move is smooth inside the block too.
                advanceMix();

                const float mixNow = m_mix.load(std::memory_order_relaxed);
                const std::size_t frameOffset =
                    static_cast<std::size_t>(frame) * m_numChannels;

                if (outgoing == nullptr) {
                    for (int channel = 0; channel < m_numChannels; ++channel) {
                        const std::size_t index =
                            frameOffset + static_cast<std::size_t>(channel);
                        output[blockOffset + index] = m_scratchB[index];
                    }
                    feedRing(m_scratchB, frameOffset, incoming);
                    continue;
                }

                // The shorter side comes out of the ring, one difference back, so the
                // equal-power sum does not comb (S12b). While the ring is still filling
                // the mix is held at 0 and only the ring is fed.
                const bool aligning = hasAlignment && mixNow < 1.0f;
                float aligned[CoreEngine::kMaxChannels] = {0.0f, 0.0f};
                if (aligning) {
                    const std::vector<float>& side = delayOutgoing ? m_scratchA : m_scratchB;
                    const PreparedGraph* const delayed = delayOutgoing ? outgoing : incoming;
                    if (m_ringOwner != delayed) {
                        m_ringOwner = delayed;
                        m_ringFrames = 0;
                    }
                    // One conditional subtract rather than a modulo per sample: both terms
                    // are below the capacity, so a single compare wraps them.
                    std::size_t readIndex = m_alignWrite + m_alignCapacity -
                                            static_cast<std::size_t>(m_alignFrames);
                    if (readIndex >= m_alignCapacity) {
                        readIndex -= m_alignCapacity;
                    }
                    for (int channel = 0; channel < m_numChannels; ++channel) {
                        const std::size_t at = frameOffset + static_cast<std::size_t>(channel);
                        const std::size_t slot =
                            m_alignWrite * static_cast<std::size_t>(m_numChannels) +
                            static_cast<std::size_t>(channel);
                        // Read before writing: with a ring exactly the difference long
                        // the slot being written holds the frame from `difference` ago.
                        aligned[channel] =
                            m_align[readIndex * static_cast<std::size_t>(m_numChannels) +
                                    static_cast<std::size_t>(channel)];
                        m_align[slot] = side[at];
                    }
                    if (++m_alignWrite == m_alignCapacity) {
                        m_alignWrite = 0;
                    }
                    if (m_ringFrames < m_alignCapacity) {
                        ++m_ringFrames;
                    }
                } else {
                    // Nothing to align yet: the graph playing alone feeds the ring, so it
                    // is primed when it becomes the outgoing side of the next fade.
                    feedRing(m_scratchB, frameOffset, incoming);
                }

                const CrossfadeGains gains = equalPowerGains(mixNow);
                for (int channel = 0; channel < m_numChannels; ++channel) {
                    const std::size_t at = frameOffset + static_cast<std::size_t>(channel);
                    const float a = (aligning && delayOutgoing) ? aligned[channel]
                                                               : m_scratchA[at];
                    const float b = (aligning && !delayOutgoing) ? aligned[channel]
                                                                : m_scratchB[at];
                    output[blockOffset + at] = a * gains.a + b * gains.b;
                }
            }
        } else {
            // Fallback: one graph at a time. The outgoing graph fades out and the
            // incoming one fades in, both through silence at the midpoint, so the
            // cost is one graph plus the envelope instead of two graphs plus the
            // mix.
            const float mixNow = m_mix.load(std::memory_order_relaxed);
            const float mixEnd = mixAfter(frames);
            const bool needA =
                outgoing != nullptr && std::min(mixNow, mixEnd) < 0.5f;
            const bool needB = (outgoing == nullptr) || std::max(mixNow, mixEnd) >= 0.5f;
            if (needA) {
                outgoing->engine().process(input + blockOffset, m_scratchA.data(), frames,
                                           keyChunk);
            }
            if (needB) {
                incoming->engine().process(input + blockOffset, m_scratchB.data(), frames,
                                           keyChunk);
            }

            for (int frame = 0; frame < frames; ++frame) {
                advanceMix();
                const float progress = m_mix.load(std::memory_order_relaxed);

                const std::size_t frameOffset =
                    static_cast<std::size_t>(frame) * m_numChannels;

                if (outgoing == nullptr) {
                    for (int channel = 0; channel < m_numChannels; ++channel) {
                        const std::size_t index =
                            frameOffset + static_cast<std::size_t>(channel);
                        output[blockOffset + index] = m_scratchB[index];
                    }
                    feedRing(m_scratchB, frameOffset, incoming);
                    continue;
                }

                // Linear envelope: 1 -> 0 over the first half, 0 -> 1 over the
                // second, so both halves meet at silence. No trig here: the
                // fallback exists to be cheap, and a linear ramp's per-sample
                // step is 2/duration, which is far below any click threshold.
                const bool onA = progress < 0.5f;
                const std::vector<float>& source = onA ? m_scratchA : m_scratchB;
                const float gain =
                    onA ? (1.0f - 2.0f * progress) : (2.0f * progress - 1.0f);
                for (int channel = 0; channel < m_numChannels; ++channel) {
                    const std::size_t index =
                        frameOffset + static_cast<std::size_t>(channel);
                    output[blockOffset + index] = source[index] * gain;
                }
            }
        }

        offset += frames;
    }

    // The outgoing graph is finished once the pair sits on the incoming one: the
    // control thread may now free it.
    if (outgoing != nullptr && !m_moving &&
        m_mix.load(std::memory_order_relaxed) >= 1.0f) {
        m_outRetirable.store(true, std::memory_order_release);
        // One block of waiting, so "nobody collected" is a number rather than a
        // silence. Relaxed: it is a diagnostic, never a synchronisation point.
        // Saturating, and a compare-exchange rather than a load-then-store so a
        // collect that clears the counter from the control thread between the two
        // cannot be overwritten with a stale, pre-reset count.
        std::uint32_t waited = m_retirableBlocks.load(std::memory_order_relaxed);
        while (waited < kRetirableBlocksMax &&
               !m_retirableBlocks.compare_exchange_weak(waited, waited + 1,
                                                        std::memory_order_relaxed,
                                                        std::memory_order_relaxed)) {
        }
    }

    if (gateHeld) {
        leaveAudioBlock();
    }
}

} // namespace MorphFX
