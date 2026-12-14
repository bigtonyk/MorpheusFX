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
/// published and retired as a unit. configure() and retire() allocate or free:
/// neither may run on the audio thread. Once configured, the audio thread only
/// calls engine().process().
class PreparedGraph {
public:
    PreparedGraph() = default;
    PreparedGraph(const PreparedGraph&) = delete;
    PreparedGraph& operator=(const PreparedGraph&) = delete;

    /// @brief Record the format to build at, without allocating.
    ///
    /// configure() creates the engine for the build's own set (S12a), so a slot never
    /// allocates the modules of a graph it is not building.
    bool setFormat(int sampleRate, int blockSize, int numChannels);

    /// @brief Build the engine for a topology and write a configuration into it.
    ///
    /// The set is what the engine builds (S12a): the engine is created here, on the
    /// control thread, with exactly the modules the set names, so an absent module owns no
    /// buffers and is never processed. An invalid description, or a set the format cannot
    /// hold, is refused and nothing is written, so an unpublished graph can never carry a
    /// set the engine cannot run.
    /// @param table which end's diffusion tap lengths the engine takes (6b)
    /// @return false for an invalid topology, an over-budget set, or a slot with no format
    bool configure(const GraphTopology& topology, const MorphConfiguration& configuration,
                   DiffusionTable table = DiffusionTable::A);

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
    /// The format this slot was prepared for, so configure() can rebuild the engine with the
    /// build's own set (S12a).
    int m_sampleRate{0};
    int m_blockSize{0};
    int m_numChannels{0};
    bool m_prepared{false};
    bool m_configured{false};
};

/// @brief Hands prepared graph states to the audio thread and retires them off it.
///
/// Thread model:
///
/// - The control thread builds a slot with beginBuild(), fills it with
///   configure(), and offers it with publish(). All allocation happens there, and
///   one build is in flight at a time so a slot is never handed out twice.
/// - The audio thread adopts a published graph at a block boundary with
///   acquire(), and uses the returned pointer for that whole block. It never
///   allocates, frees or blocks, and the common case (nothing published) is one
///   relaxed load.
/// - The graph the audio thread stopped using is handed back through the same
///   word. The control thread calls reclaim(), which frees that graph's memory —
///   off the audio thread — and only then is the slot free to rebuild.
///
/// All of that state is one atomic word: which slot runs, which waits to be
/// adopted, which waits to be freed. Every transition is a compare-exchange on
/// the whole word, so no thread can act on a mix of an old and a new value. That
/// is the reason it is packed rather than kept in separate pointers: with
/// separate atomics a reader can see a stale "running" beside an already cleared
/// mailbox and conclude that the graph being adopted is free, which is a real
/// data race that was observed before this shape replaced it.
///
/// Two slots, because the audio thread needs exactly two: the graph it is
/// running and the graph being built for it. A third would only let a publish
/// queue up behind an un-reclaimed graph, which the protocol refuses on purpose
/// so the bound stays explicit.
class GraphStateHandoff {
public:
    /// Slots in the pool. Each is a 2-bit index in m_state, so 3 is the ceiling.
    static constexpr int kSlotCount = 2;

    /// @brief Record the audio format and empty both slots. Frees: call from
    ///        prepare, never from process.
    ///
    /// The format is recorded rather than judged (S12a): the memory ceiling belongs to a set,
    /// so a small graph may play a format the full one refuses. Each build answers for its own
    /// set in configure().
    /// @return false for an unsupported format
    bool prepare(int sampleRate, int blockSize, int numChannels);

    /// @brief Free both slots. Call with the audio thread stopped.
    void release();

    /// @brief Control thread: the slot to build next, already allocated for the
    ///        pool's format.
    /// @return nullptr while a build is unpublished, or when both slots are in
    ///         use (one running, one published or awaiting reclaim)
    ///
    /// A slot that was built but never published is retired first, so a build
    /// always starts from an empty engine.
    PreparedGraph* beginBuild();

    /// @brief Control thread: drop the slot from beginBuild() without publishing
    ///        it, so the next build can take a slot again.
    ///
    /// The slot keeps its memory; the next beginBuild() retires it.
    void abandonBuild() { m_building = nullptr; }

    /// @brief Control thread: offer the slot from beginBuild() to the audio thread.
    /// @return false when the graph is not prepared and configured, was not handed
    ///         out by beginBuild(), or when a publish is already waiting to be
    ///         adopted
    ///
    /// Single control thread only: the build slot is not atomic.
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
    /// The audio thread records that replacement in the same compare-exchange that
    /// switched it to the new graph, so the old graph is out of the audio path
    /// before this can observe it, and before these frees.
    PreparedGraph* reclaim();

    /// Graph currently run by the audio thread (nullptr before the first adoption).
    PreparedGraph* active();
    const PreparedGraph* active() const;

    /// Graph published and waiting for the audio thread (nullptr when none is). This is the
    /// graph a caller means before the first adoption, when nothing is running yet.
    PreparedGraph* pending();
    const PreparedGraph* pending() const;

    /// True when a published graph is waiting for the audio thread.
    bool hasPending() const;

private:
    // Each field is a 2-bit slot index; this value means "no slot".
    static constexpr std::uint32_t kNoSlot = 3;
    static constexpr int kRunningShift = 0;
    static constexpr int kPendingShift = 2;
    static constexpr int kReplacedShift = 4;
    static constexpr std::uint32_t kEmptyState =
        (kNoSlot << kRunningShift) | (kNoSlot << kPendingShift) |
        (kNoSlot << kReplacedShift);

    static_assert(kSlotCount < static_cast<int>(kNoSlot),
                  "a slot index must fit in its 2-bit field");

    static constexpr std::uint32_t fieldOf(std::uint32_t state, int shift) {
        return (state >> shift) & 0x3u;
    }

    static constexpr std::uint32_t withField(std::uint32_t state, int shift,
                                             std::uint32_t value) {
        return (state & ~(0x3u << shift)) | ((value & 0x3u) << shift);
    }

    PreparedGraph m_slots[kSlotCount];
    // Control thread only. The slot between beginBuild() and publish(), which
    // also makes "one build at a time" and "only pool slots are published" rules
    // of the API rather than checks on every call.
    PreparedGraph* m_building{nullptr};

    // The only state both threads touch.
    std::atomic<std::uint32_t> m_state{kEmptyState};

    int m_sampleRate{0};
    int m_blockSize{0};
    int m_numChannels{0};
    bool m_poolPrepared{false};
};

} // namespace MorphFX
