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

    // Each slot is a whole engine and a transition holds two (S7). A format one engine refuses
    // would leave a pool that can never hold a graph, because every slot's prepare() would
    // fail later, so the format is refused here where the refusal is an answer.
    if (!CoreEngine::fitsBudget(sampleRate, numChannels)) {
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
    m_state.store(kEmptyState, std::memory_order_relaxed);
    m_building = nullptr;
    for (PreparedGraph& slot : m_slots) {
        slot.retire();
    }
    m_sampleRate = 0;
    m_blockSize = 0;
    m_numChannels = 0;
    m_poolPrepared = false;
}

PreparedGraph* GraphStateHandoff::beginBuild() {
    if (!m_poolPrepared || m_building != nullptr) {
        return nullptr;
    }

    // One load of one word: the three slot fields cannot disagree with each
    // other, so there is no snapshot to re-read and nothing to retry.
    const std::uint32_t state = m_state.load(std::memory_order_acquire);
    const std::uint32_t running = fieldOf(state, kRunningShift);
    const std::uint32_t pending = fieldOf(state, kPendingShift);
    const std::uint32_t replaced = fieldOf(state, kReplacedShift);

    for (std::uint32_t index = 0; index < static_cast<std::uint32_t>(kSlotCount);
         ++index) {
        if (index == running || index == pending || index == replaced) {
            continue;
        }

        PreparedGraph& slot = m_slots[index];
        // A build that was never published leaves memory behind; free it so the
        // slot starts from an empty engine instead of the abandoned attempt.
        if (slot.isPrepared()) {
            slot.retire();
        }
        if (!slot.prepare(m_sampleRate, m_blockSize, m_numChannels)) {
            return nullptr;
        }

        m_building = &slot;
        return &slot;
    }

    return nullptr;
}

bool GraphStateHandoff::publish(PreparedGraph* graph) {
    // m_building is only ever set to a pool slot by beginBuild(), and cleared
    // here on success, so this one comparison also rejects a foreign pointer and
    // a second slot published before the first was adopted.
    if (graph == nullptr || m_building != graph) {
        return false;
    }
    if (!graph->isPrepared() || !graph->isConfigured()) {
        return false;
    }

    const std::uint32_t index =
        static_cast<std::uint32_t>(graph - &m_slots[0]);

    std::uint32_t state = m_state.load(std::memory_order_acquire);
    if (fieldOf(state, kPendingShift) != kNoSlot) {
        return false; // someone else's publish is waiting
    }

    const std::uint32_t next = withField(state, kPendingShift, index);
    if (!m_state.compare_exchange_strong(state, next, std::memory_order_acq_rel,
                                         std::memory_order_relaxed)) {
        // The audio thread adopted or the graph was reclaimed in the meantime.
        // The caller retries on its next tick; nothing is lost.
        return false;
    }

    m_building = nullptr;
    return true;
}

PreparedGraph* GraphStateHandoff::acquire() {
    std::uint32_t state = m_state.load(std::memory_order_acquire);

    for (int attempt = 0; attempt < 4; ++attempt) {
        const std::uint32_t pending = fieldOf(state, kPendingShift);
        if (pending == kNoSlot) {
            return nullptr;
        }

        // One exchange records the whole transition: the new graph runs and the
        // old one is handed back, so the slot is never owned by nobody and the
        // replaced graph is out of the audio path the moment this lands.
        const std::uint32_t running = fieldOf(state, kRunningShift);
        std::uint32_t next = withField(state, kRunningShift, pending);
        next = withField(next, kPendingShift, kNoSlot);
        next = withField(next, kReplacedShift, running);

        if (m_state.compare_exchange_weak(state, next, std::memory_order_acq_rel,
                                          std::memory_order_acquire)) {
            return &m_slots[pending];
        }
        // `state` now holds the value that beat us; loop and try from there.
    }

    return nullptr;
}

PreparedGraph* GraphStateHandoff::reclaim() {
    std::uint32_t state = m_state.load(std::memory_order_acquire);

    for (int attempt = 0; attempt < 4; ++attempt) {
        const std::uint32_t replaced = fieldOf(state, kReplacedShift);
        if (replaced == kNoSlot) {
            return nullptr;
        }

        const std::uint32_t next = withField(state, kReplacedShift, kNoSlot);
        if (m_state.compare_exchange_weak(state, next, std::memory_order_acq_rel,
                                          std::memory_order_acquire)) {
            PreparedGraph& graph = m_slots[replaced];
            // The audio thread left this graph before the exchange above
            // recorded it as replaced, and that exchange is what we just read.
            graph.retire();
            return &graph;
        }
    }

    return nullptr;
}

PreparedGraph* GraphStateHandoff::active() {
    const std::uint32_t running =
        fieldOf(m_state.load(std::memory_order_relaxed), kRunningShift);
    return (running == kNoSlot) ? nullptr : &m_slots[running];
}

bool GraphStateHandoff::hasPending() const {
    return fieldOf(m_state.load(std::memory_order_relaxed), kPendingShift) != kNoSlot;
}

} // namespace MorphFX
