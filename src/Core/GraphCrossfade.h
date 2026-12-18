#pragma once

#include "GraphStateHandoff.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace MorphFX {

/// @brief A pair of equal-power crossfade gains.
struct CrossfadeGains {
    float a{1.0f}; ///< graph A
    float b{0.0f}; ///< graph B
};

/// @brief Equal-power crossfade gains for a mix in 0..1.
///
/// a = cos(mix * pi/2) and b = sin(mix * pi/2), so a^2 + b^2 = 1: two
/// uncorrelated graphs keep their combined power constant through the
/// transition. The endpoints are exact, so a finished transition is graph B
/// alone, not 6e-17 of graph A.
CrossfadeGains equalPowerGains(float mix);

/// @brief How a topology transition runs.
enum class TransitionMode : std::uint8_t {
    /// Both graphs run and are equal-power mixed: the best continuity, at about
    /// twice the cost of one graph.
    DualGraphCrossfade = 0,
    /// One graph at a time: A fades out and B fades in with a linear envelope,
    /// both through silence. Costs one graph plus two multiplies per frame, but
    /// the incoming graph starts cold (it was not being fed) and the transition
    /// has a short gap.
    SingleGraphSwap = 1
};

/// @brief Measured cost of the dual-graph crossfade, in units of one graph.
///
/// Two graph renderings plus the per-frame equal-power mix. Measured on the
/// benchmark host (Release, stereo 48 kHz, the configuration in
/// `src/Tests/Benchmark/Benchmark.cpp`): 2.05x to 2.39x across six runs, which is
/// the same host noise the rest of the CPU figures carry (report §7.1). A
/// budget is a ceiling, so the top of that range is used and a tight budget is
/// not exceeded on the noisy end. This is a planning figure, not a guarantee:
/// the ratio is dominated by running the engine twice, so a slower machine has
/// a similar one.
inline constexpr float kDualGraphCostRatio = 2.4f;

/// @brief What a transition is allowed to cost, in units of one graph.
struct TransitionBudget {
    /// Ceiling for the whole transition. 2.0 allows twice a single graph, which
    /// is not quite enough for the dual-graph crossfade; the default allows it.
    float maxGraphEquivalents{2.5f};
};

/// @brief Pick the transition mode that fits a budget.
///
/// A NaN or a budget below kDualGraphCostRatio takes the cheaper path: when the
/// cost is unknown, failing toward half the CPU is the safe direction.
TransitionMode chooseTransitionMode(const TransitionBudget& budget);

/// @brief Prototype topology transition over a pool of prepared graphs.
///
/// Both graphs the crossfade renders live in a GraphStateHandoff pool, so a
/// topology change is built, published and retired there: nothing allocates or
/// frees on the audio thread, and the caller never configures an engine by hand.
///
/// Lifecycle:
///
/// - prepare() builds the first graph off the audio thread and publishes it.
/// - beginChange() builds the next graph from a topology and a configuration and
///   publishes it. It is refused while a transition runs or while the previous
///   outgoing graph has not been retired, so the pool never has to hold three.
/// - process() adopts a published graph at the start of a block, making the graph
///   that was running the outgoing side and restarting the fade at 0 — the output
///   stays continuous on the graph that was already playing.
/// - collectRetired() frees the outgoing graph on the control thread once the
///   audio thread has finished with it.
///
/// The mix and its timed move belong to the pair, not to a graph: a fade that is
/// half way when a change is adopted is abandoned (mix returns to 0), which is why
/// beginChange is refused until the previous fade is complete.
class GraphCrossfade {
public:
    GraphCrossfade() = default;

    /// @brief Prepare the pool and build the first graph. Allocates: call off
    ///        the audio thread.
    /// @param table the end the first graph plays, for its diffusion lengths (6b)
    /// @return false for an unsupported format or an invalid topology
    bool prepare(int sampleRate, int blockSize, int numChannels,
                 const GraphTopology& topology, const MorphConfiguration& configuration,
                 DiffusionTable table = DiffusionTable::A);

    /// @brief Release both graphs' memory. Call with the audio thread stopped.
    void release();

    /// @brief Audio thread, at a block boundary: adopt a graph published by
    ///        prepare() or beginChange(). process() calls this; it is public so a
    ///        caller can adopt outside process() and inspect the pair.
    void adoptPending();

    /// @brief Control thread: build and publish the next graph.
    ///
    /// A refusal caused by an uncollected retirement is reported rather than left
    /// silent: it counts in retirementStallReports(), and the first such refusal of
    /// a stall writes one line to stderr. Of the refusals this returns, that one has no other
    /// symptom - an unfinished fade and a busy pool are both normal states - so it
    /// is the one worth a trace. All of it runs on the caller's thread; nothing in
    /// this reporting path touches the audio thread.
    ///
    /// @return false when there is no prepared pool, the topology is invalid, a
    ///         published graph is still waiting to be adopted, or the previous
    ///         outgoing graph has not been retired
    bool beginChange(const GraphTopology& topology, const MorphConfiguration& configuration,
                     DiffusionTable table = DiffusionTable::A);

    /// @brief Control thread: how many beginChange() calls were refused because a
    ///        finished outgoing graph was waiting for collectRetired().
    ///
    /// The refusal a forgotten retirement timer produces. Every refusal counts, so
    /// this carries how long the stall has lasted and how often the caller has been
    /// refused, which is why the log line does not repeat. Deliberately not atomic:
    /// this and beginChange() are both control-thread only, and the audio thread
    /// neither reads nor writes it.
    std::uint64_t retirementStallReports() const { return m_retirementStallReports; }

    /// @brief Control thread: free the outgoing graph once the audio thread has
    ///        finished with it (the pair reached mix 1) and no block is using it.
    ///
    /// Defers rather than races: while a block holds the block gate this returns
    /// false and the graph stays alive, so a caller that calls it on a timer
    /// simply retires on a later callback.
    ///
    /// @return true when a graph was retired
    bool collectRetired();

    /// @brief Audio thread: take the block gate for the duration of a block.
    ///
    /// The gate is what makes a block in flight observable to the control thread:
    /// while it is held, collectRetired() cannot free the graph the block may be
    /// writing through. process() takes it once per block (and only while there
    /// is an outgoing graph to protect). It is public so a caller that renders
    /// the pair itself - or a test - can hold it and make the window explicit
    /// instead of waiting for the timing to line up.
    ///
    /// @return false when a reclaim owns the gate; a block that gets no gate must
    ///         render the incoming graph alone, which is what process() does
    bool enterAudioBlock();

    /// @brief Audio thread: release the block gate. Call only after
    ///        enterAudioBlock() returned true.
    void leaveAudioBlock();

    /// True once prepare() has built the first graph (until release()).
    bool isPrepared() const { return m_prepared; }

    bool hasPendingChange() const { return m_pool.hasPending(); }

    /// @brief True when the outgoing graph has finished and is waiting to be
    ///        freed: beginChange() will refuse every change until collectRetired()
    ///        runs.
    ///
    /// This is the diagnostic for a forgotten timer call, and it is the exact
    /// signal for the condition: it asks both fields, and the pointer load is what
    /// makes the answer exact under concurrency. collectRetired() and release()
    /// clear the pointer first and the flag second, so between those two stores the
    /// flag on its own still reads true over a graph that has already been freed;
    /// requiring a live pointer turns that leftover into a no. The flag supplies the
    /// other half - a live pointer with a fade that has not finished is not a
    /// retirement. A yes/no decision belongs here rather than on retirableBlocks().
    ///
    /// Both terms are load-bearing only in that window, which a single-threaded
    /// caller never reaches: dropping the pointer load leaves the whole suite
    /// passing. It is documented here, and at the clear sites, rather than left to
    /// look like a belt-and-braces check that can be simplified away.
    bool hasRetirableGraph() const {
        return m_out.load(std::memory_order_acquire) != nullptr &&
               m_outRetirable.load(std::memory_order_acquire);
    }

    /// @brief Blocks rendered since the outgoing graph became retirable: how long
    ///        a caller has been not collecting, for telling a retirement that has
    ///        just come due from one nobody ever frees.
    ///
    /// Deliberately approximate, and not the exact signal. The audio thread
    /// increments it on the same rare branch that raises the flag while the control
    /// thread clears it, so a collect that lands mid-block can leave it at one
    /// rather than zero: an answer of "no retirement is due" must come from
    /// hasRetirableGraph(). Zero does mean nothing has been waiting since that
    /// cleared it, and the value only ever grows while a graph is due.
    ///
    /// It saturates at its maximum instead of wrapping, so a stall that lasts
    /// longer than 2^32 blocks keeps reading as a stall rather than looking like a
    /// retirement that has only just come due.
    std::uint32_t retirableBlocks() const {
        return m_retirableBlocks.load(std::memory_order_relaxed);
    }

    /// @brief Frames of latency the transition reports (S12b): the figure for whatever the
    ///        output is made of right now.
    ///
    /// While the two graphs sound together it is the larger of their figures, because the pair
    /// is aligned to the later one; at the end of a fade it is the incoming graph's own. The
    /// swap mode has no overlap, so the figure moves at its silence. Reading this is two atomic
    /// loads in the steady state, so the adapter can poll it per block.
    int getLatencySamples() const;

    /// @brief Frames the pair delays the shorter graph by, latched when a graph is adopted
    ///        (0 when the two report the same). Diagnostics and the alignment check (S12b).
    int getAlignmentFrames() const { return m_alignFrames; }

    /// The graph rendered as the "in" side: the running one, or the one prepare() published
    /// before the first block adopts it. nullptr only before prepare().
    PreparedGraph* incomingGraph() {
        PreparedGraph* const running = m_pool.active();
        return running != nullptr ? running : m_pool.pending();
    }
    const PreparedGraph* incomingGraph() const {
        const PreparedGraph* const running = m_pool.active();
        return running != nullptr ? running : m_pool.pending();
    }
    /// The graph still rendered as the "out" side, or nullptr when there is none.
    PreparedGraph* outgoingGraph() { return m_out.load(std::memory_order_acquire); }

    /// @brief Clear both graphs' DSP state. Audio thread, or with audio stopped.
    void reset();

    /// @brief Jump to a mix position (0 = the outgoing graph, 1 = the incoming
    ///        one). Stops any move. Takes effect at the next block boundary.
    ///
    /// Safe from any thread: this publishes a request, it does not write the mix
    /// the audio thread owns.
    void setMix(float mix);

    /// The mix the audio thread is using (control-thread view; one atomic load).
    float getMix() const { return m_mix.load(std::memory_order_relaxed); }

    /// @brief Start a timed move to `target`. The mix does not jump: the move
    ///        begins from wherever it is, which makes reversal and retriggering
    ///        continuous. A duration of zero jumps immediately.
    void startTransition(float target, float durationMs);

    /// @brief Start a timed move in the mode the budget allows.
    void startTransition(float target, float durationMs, const TransitionBudget& budget);

    /// True while a timed move is running (control-thread view).
    bool isTransitioning() const {
        return m_transitioning.load(std::memory_order_relaxed);
    }

    /// The target last requested by the control thread (control-thread view).
    float getTarget() const { return m_requestedTarget; }

    /// @brief Set the transition mode. Set it before starting a move: changing
    ///        it during one steps the output, because the two modes mix
    ///        different signals.
    void setMode(TransitionMode mode) {
        m_mode.store(mode, std::memory_order_relaxed);
    }
    TransitionMode getMode() const { return m_mode.load(std::memory_order_relaxed); }

    /// @brief Render the pair. Adopts a published graph at the block boundary
    ///        and mixes; allocation-free after prepare().
    /// @param key Interleaved sidechain key (6.1) for the same frames, or nullptr. Both graphs
    ///        read it, so a fade between two sets ducks on the one key.
    void process(const float* input, float* output, int numSamples, const float* key = nullptr);

private:
    /// Audio thread: pin the pair to the incoming graph, for a block that could
    /// not take the gate because its outgoing graph is being reclaimed.
    void pinToIncoming();

    /// Audio thread: claim the published request, if any, and make it current.
    void applyPendingRequest();
    void advanceMix();

    /// @return the mix after `frames` more samples, without moving it
    float mixAfter(int frames) const;

    /// Audio thread: write one frame of a graph's output into the alignment ring.
    void feedRing(const std::vector<float>& samples, std::size_t frameOffset,
                  const PreparedGraph* owner);

    /// Package a move as one word, so target and step are published together and
    /// can never be seen half-applied.
    static std::uint64_t packMove(float target, float stepPerSample);
    static float targetOf(std::uint64_t move);
    static float stepOf(std::uint64_t move);
    static constexpr std::uint64_t kNoMove = ~std::uint64_t{0};

    GraphStateHandoff m_pool;
    // Written by the audio thread on adoption, cleared by the control thread
    // after it frees the graph.
    std::atomic<PreparedGraph*> m_out{nullptr};
    // Set by the audio thread once it will never render the outgoing graph again.
    std::atomic<bool> m_outRetirable{false};
    // Blocks spent waiting for collectRetired(), cleared when one is collected or
    // the pair changes: the observable form of "the caller forgot the timer".
    // Saturates, so a long stall cannot wrap into a fresh-looking number.
    std::atomic<std::uint32_t> m_retirableBlocks{0};
    static constexpr std::uint32_t kRetirableBlocksMax = 0xFFFFFFFFu;

    /// @brief Report a refusal that is a waiting retirement. Control thread: writes
    ///        plain members and stderr, and is reached only from beginChange(),
    ///        which is why it can afford both.
    void reportRetirementStall();

    // Every refused publish during a stall is counted; the log line is written once
    // per episode, because the count is the part that says how long it has been
    // going. Cleared when the graph is collected or the pair is released.
    std::uint64_t m_retirementStallReports{0};
    bool m_stallLogged{false};

    // Block gate. One word, three states: no block is in flight and no reclaim is
    // running, a block is in flight, or a reclaim is running. Only those two
    // owners exist, so a single CAS decides between them without a lock.
    enum : std::uint32_t { kGateIdle = 0, kGateBlock = 1, kGateReclaiming = 2 };
    std::atomic<std::uint32_t> m_gate{kGateIdle};

    std::vector<float> m_scratchA;
    std::vector<float> m_scratchB;
    int m_sampleRate{44100};
    int m_blockSize{0};
    int m_numChannels{0};
    bool m_prepared{false};

    // Alignment (S12b): a latency difference delays the shorter graph's output by the
    // difference, so an equal-power sum of the two does not comb. The ring holds every frame
    // the graph it delays has produced, so a graph that has been playing alone is primed when
    // it becomes the outgoing side; a graph that starts when a fade does waits out its own
    // alignment length before the fade may move (m_warmupFrames). Sized for the shifter at the
    // prepared rate: at most 9600 frames, 76,800 bytes stereo at 192 kHz.
    std::vector<float> m_align;
    std::size_t m_alignCapacity{0};   // frames the ring holds
    std::size_t m_alignWrite{0};      // frame index of the next write
    int m_alignFrames{0};             // frames of delay latched at adoption
    bool m_alignOutgoing{false};      // the outgoing graph is the shorter side
    int m_warmupFrames{0};            // frames before the fade may move, while the ring fills
    const PreparedGraph* m_ringOwner{nullptr}; // whose output the ring holds (identity only)
    std::size_t m_ringFrames{0};      // frames fed since m_ringOwner was set

    // Owned by the audio thread; getMix() reads it. setMix() and
    // startTransition() never write it, they publish a request instead, so there
    // is exactly one writer of the position the audio path advances.
    std::atomic<float> m_mix{1.0f};
    // Control thread -> audio thread. One 64-bit word holding target and step, so
    // a retarget is either fully visible or not at all. The audio thread claims
    // it with an exchange, which is also what makes the same request posted twice
    // two requests rather than one repeated value.
    std::atomic<std::uint64_t> m_request{kNoMove};
    // Control-thread view of the move, set when a request is published.
    std::atomic<bool> m_transitioning{false};
    float m_requestedTarget{1.0f};

    // Audio thread only: the claimed request and the scalars the inner loop uses.
    float m_target{1.0f};
    float m_stepPerSample{0.0f};
    bool m_moving{false};

    std::atomic<TransitionMode> m_mode{TransitionMode::DualGraphCrossfade};
};

} // namespace MorphFX
