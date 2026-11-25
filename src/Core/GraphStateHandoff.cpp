#include "GraphStateHandoff.h"

namespace MorphFX {

bool PreparedGraph::prepare(int sampleRate, int blockSize, int numChannels) {
    m_topology = GraphTopology{};
    m_configuration = MorphConfiguration{};
    m_configured = false;
    m_prepared = m_engine.create(sampleRate, blockSize, numChannels);
    if (m_prepared) {
        // create() initialises the delay lines and filter, but clearing here
        // makes "a rebuilt slot starts from silence" a property of this class
        // rather than of the modules' initialise() implementations.
        m_engine.reset();
    }
    return m_prepared;
}

bool PreparedGraph::configure(const GraphTopology& topology,
                              const MorphConfiguration& configuration) {
    if (!m_prepared) {
        return false;
    }
    if (validateTopology(topology) != GraphError::None) {
        return false;
    }

    m_topology = topology;
    m_configuration = configuration;
    // Parameter targets are atomic, so this is safe on a graph no one is
    // processing yet. The engine applies them without a ramp on its first block
    // (processChunk snaps when no frames have been processed), so a published
    // graph has its timing from the first sample.
    m_configuration.applyTo(m_engine);
    m_configured = true;
    return true;
}

void PreparedGraph::retire() {
    m_engine.release();
    m_configuration = MorphConfiguration{};
    m_topology = GraphTopology{};
    m_prepared = false;
    m_configured = false;
}

bool GraphStateHandoff::prepare(int sampleRate, int blockSize, int numChannels) {
    if (sampleRate <= 0 || blockSize <= 0 || numChannels <= 0 ||
        numChannels > CoreEngine::kMaxChannels) {
        return false;
    }

    release();
    m_sampleRate = sampleRate;
    m_blockSize = blockSize;
    m_numChannels = numChannels;
    m_poolPrepared = true;
    return true;
}

void GraphStateHandoff::release() {
    m_active.store(nullptr, std::memory_order_relaxed);
    m_pending.store(nullptr, std::memory_order_relaxed);
    m_retired.store(nullptr, std::memory_order_relaxed);
    for (bool& reserved : m_reserved) {
        reserved = false;
    }
    m_epoch.store(0, std::memory_order_relaxed);
    for (PreparedGraph& slot : m_slots) {
        slot.retire();
    }
    m_sampleRate = 0;
    m_blockSize = 0;
    m_numChannels = 0;
    m_poolPrepared = false;
}

PreparedGraph* GraphStateHandoff::beginBuild() {
    if (!m_poolPrepared) {
        return nullptr;
    }

    // Snapshot the three pointers under the adoption epoch. If the audio thread
    // adopted a graph while the snapshot was being taken, the pointers disagree
    // with each other (typically a stale active pointer and a cleared mailbox),
    // so the snapshot is retried rather than trusted. Eight attempts is generous:
    // adoption happens at most once per block and this runs on the control thread.
    PreparedGraph* active = nullptr;
    PreparedGraph* replaced = nullptr;
    PreparedGraph* pending = nullptr;
    bool consistent = false;
    for (int attempt = 0; attempt < 8 && !consistent; ++attempt) {
        const std::uint32_t before = m_epoch.load(std::memory_order_acquire);
        active = m_active.load(std::memory_order_acquire);
        replaced = m_retired.load(std::memory_order_acquire);
        pending = m_pending.load(std::memory_order_acquire);
        consistent = m_epoch.load(std::memory_order_acquire) == before;
    }
    if (!consistent) {
        // Fail closed: no build rather than a build over a graph in use. The
        // caller retries on its next tick, which is what a UI timer does anyway.
        return nullptr;
    }

    for (int index = 0; index < kSlotCount; ++index) {
        PreparedGraph& slot = m_slots[index];
        if (&slot == active || &slot == replaced || &slot == pending || m_reserved[index]) {
            continue;
        }
        // A build that was never published leaves memory behind; free it so the
        // slot starts from an empty engine instead of the abandoned attempt.
        if (slot.isPrepared()) {
            slot.retire();
        }
        if (!slot.prepare(m_sampleRate, m_blockSize, m_numChannels)) {
            return nullptr;
        }
        m_reserved[index] = true;
        return &slot;
    }

    return nullptr;
}

bool GraphStateHandoff::publish(PreparedGraph* graph) {
    if (graph == nullptr || !graph->isPrepared() || !graph->isConfigured()) {
        return false;
    }

    // Only this pool's slots can be handed over: a caller's own PreparedGraph
    // would not be kept alive by the pool.
    bool inPool = false;
    for (const PreparedGraph& slot : m_slots) {
        inPool = inPool || (&slot == graph);
    }
    if (!inPool) {
        return false;
    }

    if (graph == m_active.load(std::memory_order_acquire) ||
        graph == m_retired.load(std::memory_order_acquire)) {
        return false;
    }

    // Refusing a second publish keeps the mailbox single-entry: the audio thread
    // adopts one graph per block, and one waiting slot is all the pool holds.
    if (m_pending.load(std::memory_order_acquire) != nullptr) {
        return false;
    }

    m_pending.store(graph, std::memory_order_release);
    for (int index = 0; index < kSlotCount; ++index) {
        if (&m_slots[index] == graph) {
            m_reserved[index] = false;
        }
    }
    return true;
}

PreparedGraph* GraphStateHandoff::acquire() {
    // A graph the control thread has not retired yet keeps its slot reserved, so
    // the pool never holds two replaced graphs at once.
    if (m_retired.load(std::memory_order_acquire) != nullptr) {
        return nullptr;
    }

    PreparedGraph* const pending = m_pending.load(std::memory_order_acquire);
    if (pending == nullptr) {
        return nullptr;
    }

    PreparedGraph* const previous = m_active.load(std::memory_order_relaxed);
    if (previous != nullptr) {
        m_retired.store(previous, std::memory_order_release);
    }

    // Publish the new active graph before clearing the mailbox, so the slot is
    // always reachable from one of the two: a control thread scanning for a free
    // slot must never see it in neither and rebuild the graph about to run.
    m_active.store(pending, std::memory_order_release);
    // Marks the new active graph before the mailbox is cleared, so a control
    // thread that sees an empty mailbox with a stale active pointer retries
    // instead of mistaking the adopted slot for a free one.
    m_epoch.fetch_add(1, std::memory_order_release);

    PreparedGraph* expected = pending;
    m_pending.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel,
                                      std::memory_order_relaxed);
    return pending;
}

PreparedGraph* GraphStateHandoff::reclaim() {
    PreparedGraph* const replaced = m_retired.exchange(nullptr, std::memory_order_acquire);
    if (replaced == nullptr) {
        return nullptr;
    }

    // The audio thread stored this pointer only after it stopped using the graph,
    // and the acquire load above orders that handoff before these frees.
    replaced->retire();
    return replaced;
}

} // namespace MorphFX
