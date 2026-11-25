#pragma once

#include "CoreEngine.h"
#include "GraphTopology.h"
#include "MorphConfiguration.h"

#include <atomic>
#include <cstdint>

namespace MorphFX {

/// @brief One graph state, built entirely off the audio thread.
///
/// Holds its engine, the configuration written into it and the topology it was
/// validated against, so "the state of a graph" is one object that can be built,
/// published and retired as a unit. prepare(), configure() and retire() all
/// allocate or free: none of them may run on the audio thread. Once prepared
/// and configured, the audio thread only calls engine().process().
class PreparedGraph {
public:
    PreparedGraph() = default;
    PreparedGraph(const PreparedGraph&) = delete;
    PreparedGraph& operator=(const PreparedGraph&) = delete;

    /// @brief Allocate the engine. Starts from an empty state: a reused slot
    ///        must not inherit DSP state from the graph it replaces.
    /// @return true when the engine is ready to process
    bool prepare(int sampleRate, int blockSize, int numChannels);

    /// @brief Validate a topology and write a configuration into the engine.
    ///
    /// The topology is stored rather than interpreted: today the engine's module
    /// set is fixed, so validation is the whole check. An invalid description is
    /// refused and nothing is written, so an unpublished graph can never carry a
    /// topology the engine cannot run.
    /// @return false for an invalid topology or an unprepared graph
    bool configure(const GraphTopology& topology, const MorphConfiguration& configuration);

    /// @brief Free the engine's memory and clear the configuration.
    ///
    /// Control thread only, and only once the graph is out of the audio path.
    /// GraphStateHandoff::reclaim() is what establishes that.
    void retire();

    bool isPrepared() const { return m_prepared; }
    bool isConfigured() const { return m_configured; }
    const GraphTopology& topology() const { return m_topology; }
    const MorphConfiguration& configuration() const { return m_configuration; }

    CoreEngine& engine() { return m_engine; }
    const CoreEngine& engine() const { return m_engine; }

private:
    CoreEngine m_engine;
    MorphConfiguration m_configuration;
    GraphTopology m_topology;
    bool m_prepared{false};
    bool m_configured{false};
};

/// @brief Hands prepared graph states to the audio thread and retires them off it.
///
/// Thread model, and the reason it is this shape:
///
/// - The control thread builds a slot with beginBuild(), fills it with
///   configure(), and offers it with publish(). All allocation happens there.
/// - The audio thread adopts a published graph at a block boundary with
///   acquire(), and uses the returned pointer for that whole block. It never
///   allocates, frees or blocks, and the common case (nothing published) is one
///   relaxed load.
/// - The graph the audio thread stopped using is handed back through a second
///   mailbox. The control thread calls reclaim(), which frees that graph's
///   memory — off the audio thread — and only then is the slot free to rebuild.
///
/// Two slots, because that is exactly what the protocol needs: the graph being
/// run and the graph being built for it. A third would only let a publish queue
/// up behind an un-reclaimed graph, which the protocol refuses on purpose so the
/// bound stays explicit.
class GraphStateHandoff {
public:
    /// Slots in the pool. Active plus one in preparation.
    static constexpr int kSlotCount = 2;

    /// @brief Record the audio format and empty both slots. Allocates: call from
    ///        prepare, never from process.
    /// @return false for an unsupported format
    bool prepare(int sampleRate, int blockSize, int numChannels);

    /// @brief Free both slots. Call with the audio thread stopped.
    void release();

    /// @brief Control thread: the slot to build next, already allocated for the
    ///        pool's format, or nullptr when both slots are in use (one active,
    ///        one published or awaiting reclaim).
    ///
    /// A slot that was built but never published is retired first, so a build
    /// always starts from an empty engine.
    ///
    /// A handed-out slot stays reserved until publish() accepts it, so two
    /// graphs can be built at once but a slot is only ever handed out once.
    PreparedGraph* beginBuild();

    /// @brief Control thread: offer a configured graph to the audio thread.
    /// @return false when the graph is not prepared and configured, is not a slot
    ///         of this pool, is the running or the replaced graph, or when a
    ///         publish is already waiting to be adopted
    ///
    /// Single control thread only: the build reservations are not atomic.
    bool publish(PreparedGraph* graph);

    /// @brief Audio thread, at the start of a block: adopt a published graph.
    ///        Allocation-free.
    /// @return the graph now in use, or nullptr when nothing changed (keep using
    ///         the previous pointer)
    PreparedGraph* acquire();

    /// @brief Control thread: retire the graph the audio thread replaced.
    /// @return the retired slot, empty and ready for beginBuild(), or nullptr
    ///         when nothing has been replaced
    ///
    /// The audio thread stores that pointer only after it has stopped using the
    /// graph, so the memory is safe to free here and the acquire load orders the
    /// handoff before the free.
    PreparedGraph* reclaim();

    /// Graph currently run by the audio thread (nullptr before the first adoption).
    PreparedGraph* active() const { return m_active.load(std::memory_order_acquire); }

    /// True when a published graph is waiting for the audio thread.
    bool hasPending() const { return m_pending.load(std::memory_order_acquire) != nullptr; }

private:
    PreparedGraph m_slots[kSlotCount];

    // Written by the audio thread, read by the control thread.
    std::atomic<PreparedGraph*> m_active{nullptr};
    // Written by the control thread, adopted and cleared by the audio thread.
    std::atomic<PreparedGraph*> m_pending{nullptr};
    // Written by the audio thread, claimed and cleared by the control thread.
    std::atomic<PreparedGraph*> m_retired{nullptr};
    // Incremented by the audio thread on every adoption. The control thread
    // reads the three pointers under it so a snapshot that an adoption cut
    // through is retried instead of acted on: without it, a stale m_active read
    // makes the slot being adopted look free.
    std::atomic<std::uint32_t> m_epoch{0};
    // Control thread only: slots handed out by beginBuild() and not yet
    // published, so a second build cannot take one that is being filled in.
    bool m_reserved[kSlotCount]{};

    int m_sampleRate{0};
    int m_blockSize{0};
    int m_numChannels{0};
    bool m_poolPrepared{false};
};

} // namespace MorphFX
