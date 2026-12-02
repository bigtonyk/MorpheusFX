#include "GraphStateHandoff.h"

namespace MorphFX {

bool PreparedGraph::prepare(int sampleRate, int blockSize, int numChannels) {
    m_topology = GraphTopology{};
    m_configuration = MorphConfiguration{};
    m_configured = false;
    m_sampleRate = sampleRate;
    m_blockSize = blockSize;
    m_numChannels = numChannels;
    // The pool's own format check is the full set's (a slot can be asked for any graph); the
    // set a build uses re-creates the engine in configure(), where the set is known (S12a).
    m_prepared = m_engine.create(sampleRate, blockSize, numChannels);
    if (m_prepared) {
        // create() initialises the delay lines and filter, but clearing here
        // makes "a rebuilt slot starts from silence" a property of this class
        // rather than of the modules' initialise() implementations.
        m_engine.reset();
    }
    return m_prepared;
}

bool PreparedGraph::setFormat(int sampleRate, int blockSize, int numChannels) {
    if (sampleRate <= 0 || blockSize <= 0 || numChannels <= 0 ||
        numChannels > CoreEngine::kMaxChannels) {
        return false;
    }
    m_sampleRate = sampleRate;
    m_blockSize = blockSize;
    m_numChannels = numChannels;
    return true;
}

bool PreparedGraph::configure(const GraphTopology& topology,
                              const MorphConfiguration& configuration) {
    if (m_sampleRate <= 0 || m_blockSize <= 0 || m_numChannels <= 0) {
        return false;
    }
    if (validateTopology(topology) != GraphError::None) {
        return false;
    }

    // The set is what the engine builds, not a label it stores (S12a): the engine is created
    // here, on the control thread, before the configuration is written, so the slot allocates
    // exactly the graph's modules. A set the format cannot hold - or one over the budget -
    // leaves the slot as it was.
    if (!m_engine.prepare(m_sampleRate, m_blockSize, m_numChannels, topology)) {
        return false;
    }
    m_engine.reset();
    m_prepared = true;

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

    // The format is recorded, not judged (S12a): the ceiling belongs to a set, so a small graph
    // may play a format the full one refuses. Each build answers for its own set - a slot's
    // configure() re-creates the engine with it - and a set that does not fit is refused there,
    // where the pool can still hold the graph it already has.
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
        // The format is recorded here; the engine is created in configure(), for the build's
        // own set, so a slot allocates only the modules its graph names (S12a).
        if (!slot.setFormat(m_sampleRate, m_blockSize, m_numChannels)) {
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
