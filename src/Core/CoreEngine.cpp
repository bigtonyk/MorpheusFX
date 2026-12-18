#include "CoreEngine.h"

#include "DelayLine.h"
#include "Diffuser.h"
#include "Filter.h"
#include "LFO.h"
#include "MathConstants.h"
#include "PitchShifter.h"
#include "Randomizer.h"
#include "ReverbNetwork.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace MorphFX {

namespace {

// Ceiling for a single feedback gain.
constexpr float kMaxFeedbackGain = 0.9f;
// Ceiling for the combined loop gain, |self| + |cross|. Keeping it below one
// bounds the coupled feedback matrix even in the worst case.
constexpr float kMaxLoopGain = 0.95f;
// Hard output safety clamp, independent of the feedback limits.
constexpr float kOutputCeiling = 4.0f;
// The drawn row's sequence (8.2): one fixed seed, so two engines in one session agree and no
// session draws a different movement.
constexpr std::uint32_t kDefaultRandomSeed = 20260812u;
// The follower's times are not specified anywhere yet (Phase-3-Source-Matrix.md, item 8), so
// they are constants: fast to react, slow to let go.
constexpr float kEnvelopeAttackMs = 10.0f;
constexpr float kEnvelopeReleaseMs = 150.0f;
// Ducking (4.2) is presence-triggered rather than level-proportional: the follower reaches
// this level in ordinary playing, and the wet is lowered by the whole amount once it does. A
// quieter signal ducks it proportionally. The figure is an absolute input level, about
// -34 dBFS, because the follower is a peak follower on the left input rather than a
// normalised measure of the wet.
constexpr float kDuckPresenceLevel = 0.02f;
// How far each destination may travel at full sensitivity and full amount. Four octaves of
// cutoff is how the filter has always been moved here; the other spans are the parameter's
// own width, so an amount of 1 reaches an end of its range from the middle.
constexpr float kEnvelopeCutoffOctaves = 4.0f;
constexpr float kEnvelopeGainSpan = 1.8f;
constexpr float kEnvelopeDepthSpanMs = 2000.0f;
// Feedback damping is bypassed at the top of its range rather than run there: a one-pole at
// 20 kHz still colours the loop, and the default has to leave the sound it had before the
// control existed.
constexpr float kFeedbackToneOpenHz = 20000.0f;
// The wet tilt (7.1) splits the return at CoreEngine::kWetTiltPivotHz and moves the two bands
// by CoreEngine::kWetTiltRangeDb at full travel. 3 kHz leaves a 1 kHz tone on the low side and
// an 8 kHz tone on the high side, which is the pair HostCheck measures.
// Loop colour (11b): the drive's curve gain and the wobble's fixed oscillators. The two rates
// and weights are fixed wear, not controls: 0.47 Hz at 0.75 and 0.13 Hz at 0.25 move the read
// by up to +/- 1.0 ms at colour 1, as the plan states.
constexpr float kLoopColourDriveGain = 4.0f;
constexpr float kLoopColourWobbleMaxMs = 1.0f;
constexpr float kLoopColourWobbleRate1Hz = 0.47f;
constexpr float kLoopColourWobbleRate2Hz = 0.13f;
constexpr float kLoopColourWobbleWeight1 = 0.75f;
constexpr float kLoopColourWobbleWeight2 = 0.25f;

/// @brief One-pole low-pass coefficient for a cutoff: y += a * (x - y).
float onePoleCoefficient(float cutoffHz, int sampleRate) {
    return 1.0f - std::exp(-2.0f * kPi * cutoffHz / static_cast<float>(sampleRate));
}

std::size_t slot(ParameterId id) {
    return static_cast<std::size_t>(id);
}

/// @brief Limit a cross-feedback gain so |self| + |cross| stays inside the loop
/// ceiling for both paths.
float limitCrossGain(float selfA, float selfB, float cross) {
    const float limited = std::clamp(cross, -kMaxFeedbackGain, kMaxFeedbackGain);
    const float roomA = kMaxLoopGain - std::fabs(selfA);
    const float roomB = kMaxLoopGain - std::fabs(selfB);
    const float room = std::max(0.0f, std::min(roomA, roomB));
    return std::clamp(limited, -room, room);
}

float sanitize(float value) {
    if (!std::isfinite(value)) {
        return 0.0f;
    }
    return std::clamp(value, -kOutputCeiling, kOutputCeiling);
}

/// @brief Replace a non-finite input sample with silence before it reaches any state.
///
/// Finite samples pass unchanged, so the render of a finite input stays bit-identical.
float sanitizeInput(float value) {
    return std::isfinite(value) ? value : 0.0f;
}

/// @brief Give an absent module's buffers back.
///
/// No module has a release(): its buffers live as long as the object, so replacing it with a
/// fresh one is how a set that leaves the module out frees the memory (S12a).
template <typename Module>
void dropModule(std::unique_ptr<Module>& module) {
    module = std::make_unique<Module>();
}

} // namespace

float wetTiltMagnitudeDb(float tilt, float frequencyHz, int sampleRate) {
    if (tilt == 0.0f) {
        return 0.0f;
    }
    const float rate = static_cast<float>(std::max(1, sampleRate));
    const float split = onePoleCoefficient(CoreEngine::kWetTiltPivotHz, std::max(1, sampleRate));
    const float f = std::clamp(frequencyHz, 1.0f, 0.49f * rate);
    const float omega = 2.0f * kPi * f / rate;
    const float cosw = std::cos(omega);
    const float sinw = std::sin(omega);
    const float pole = 1.0f - split;
    const float denRe = 1.0f - pole * cosw;
    const float denIm = pole * sinw;
    const float den = denRe * denRe + denIm * denIm;
    if (den <= 0.0f) {
        return 0.0f;
    }
    // H_low = split / (1 - pole e^-jw), and the tilt is highGain + (lowGain - highGain) H_low.
    const float hRe = split * denRe / den;
    const float hIm = -split * denIm / den;
    const float lowGain =
        std::pow(10.0f, -tilt * CoreEngine::kWetTiltRangeDb / 20.0f);
    const float highGain = std::pow(10.0f, tilt * CoreEngine::kWetTiltRangeDb / 20.0f);
    const float re = highGain + (lowGain - highGain) * hRe;
    const float im = (lowGain - highGain) * hIm;
    return 10.0f * std::log10(std::max(re * re + im * im, 1.0e-12f));
}

double patternStepSamples(double bpm, double beats, double sampleRate) {
    const double rate = std::max(sampleRate, 1.0);
    return bpm > 0.0 ? std::max(1.0, beats * 60.0 / bpm * rate) : rate;
}

int patternTransportStep(double ppq, double beats, double stepSamples, int count,
                         double& phase) {
    const double steps = ppq / beats;
    const double whole = std::floor(steps);
    int index = static_cast<int>(std::fmod(whole, static_cast<double>(count)));
    if (index < 0) {
        index += count;
    }
    phase = (steps - whole) * stepSamples;
    return index;
}

CoreEngine::CoreEngine()
    : m_delayA(std::make_unique<DelayLine>())
    , m_delayB(std::make_unique<DelayLine>())
    , m_swingA(std::make_unique<DelayLine>())
    , m_swingB(std::make_unique<DelayLine>())
    , m_tapeStop(std::make_unique<DelayLine>())
    , m_tapDelay(std::make_unique<DelayLine>())
    , m_lfo(std::make_unique<LFO>())
    , m_lfo2(std::make_unique<LFO>())
    , m_filter(std::make_unique<Filter>())
    , m_reverb(std::make_unique<ReverbNetwork>())
    , m_pitch(std::make_unique<PitchShifter>())
    , m_diffuser(std::make_unique<Diffuser>())
    , m_loopPitch{std::make_unique<PitchShifter>(), std::make_unique<PitchShifter>()}
{
    for (std::uint32_t i = 0; i < kParameterCount; ++i) {
        const ParameterInfo* info = getParameterInfo(static_cast<ParameterId>(i));
        const float value = (info != nullptr) ? info->defaultValue : 0.0f;
        m_parameterTargets[i].store(value, std::memory_order_relaxed);
        m_smoothers[i].reset(value);
    }
    for (auto& cell : m_matrixCells) {
        cell.store(0, std::memory_order_relaxed);
    }
}

CoreEngine::~CoreEngine() = default;

bool CoreEngine::create(int sampleRate, int blockSize, int numChannels,
                        const GraphTopology& topology) {
    return prepare(sampleRate, blockSize, numChannels, topology);
}

std::size_t CoreEngine::moduleBytesFor(int sampleRate, int numChannels,
                                       const GraphTopology& topology) {
    const int rate = std::max(1, sampleRate);
    const int channels = std::clamp(numChannels, 1, kMaxChannels);
    std::size_t bytes = 0;
    // The tape-stop line is always prepared: the gesture belongs to the pair, not to a
    // module in either end's set, so every topology carries it.
    bytes += DelayLine::bytesFor(rate, kMaxTapeStopMs, channels);
    if (topology.has(ModuleType::DelayA)) {
        bytes += DelayLine::bytesFor(rate, kMaxDelayMs, channels);
        bytes += DelayLine::bytesFor(rate, kMaxSwingRouteMs, channels);
    }
    if (topology.has(ModuleType::DelayB)) {
        bytes += DelayLine::bytesFor(rate, kMaxDelayMs, channels);
        bytes += DelayLine::bytesFor(rate, kMaxSwingRouteMs, channels);
    }
    if (topology.has(ModuleType::TapDelay)) {
        bytes += DelayLine::bytesFor(rate, kMaxTapDelayMs, channels);
    }
    if (topology.has(ModuleType::Reverb)) {
        bytes += ReverbNetwork::bytesFor(rate, channels);
    }
    if (topology.has(ModuleType::Pitch)) {
        bytes += PitchShifter::bytesFor(rate, channels);
    }
    return bytes;
}

bool CoreEngine::fitsBudget(int sampleRate, int numChannels, const GraphTopology& topology) {
    return moduleBytesFor(sampleRate, numChannels, topology) <= kEngineBudgetBytes;
}

std::size_t CoreEngine::getModuleBytes() const {
    if (!m_isPrepared) {
        return 0;
    }
    std::size_t bytes = 0;
    bytes += m_tapeStop->getBufferBytes();
    if (m_topology.has(ModuleType::DelayA)) {
        bytes += m_delayA->getBufferBytes();
        bytes += m_swingA->getBufferBytes();
    }
    if (m_topology.has(ModuleType::DelayB)) {
        bytes += m_delayB->getBufferBytes();
        bytes += m_swingB->getBufferBytes();
    }
    if (m_topology.has(ModuleType::TapDelay)) {
        bytes += m_tapDelay->getBufferBytes();
    }
    if (m_topology.has(ModuleType::Reverb)) {
        bytes += m_reverb->getBufferBytes();
    }
    if (m_topology.has(ModuleType::Pitch)) {
        bytes += m_pitch->getBufferBytes();
    }
    return bytes;
}

bool CoreEngine::prepare(int sampleRate, int blockSize, int numChannels,
                         const GraphTopology& topology) {
    const int rate = std::max(1, sampleRate);
    const int channels = std::clamp(numChannels, 1, kMaxChannels);
    // The refusal comes before the member writes and every allocation: an engine that was
    // already playing keeps its buffers, its rate, its set and its sound rather than being
    // released into silence by a format or a graph it never accepted.
    if (validateTopology(topology) != GraphError::None) {
        return false;
    }
    if (!fitsBudget(rate, channels, topology)) {
        return false;
    }
    m_sampleRate = rate;
    m_blockSize = std::max(1, blockSize);
    m_numChannels = channels;
    m_topology = topology;

    // Parameters are the source of truth: delay times are stored in
    // milliseconds, so they survive a prepare() unchanged.
    const float delayA = getParameter(ParameterId::DelayTimeAMs);
    const float delayB = getParameter(ParameterId::DelayTimeBMs);

    // Only the set's modules are allocated (S12a): an absent module owns no buffers and stays
    // out of processChunk(), so a graph pays for the modules it names and nothing else.
    if (m_topology.has(ModuleType::DelayA)) {
        m_delayA->initialize(m_sampleRate, kMaxDelayMs, m_numChannels);
        m_delayA->setDelayTime(delayA);
        m_swingA->initialize(m_sampleRate, kMaxSwingRouteMs, m_numChannels);
    } else {
        dropModule(m_delayA);
        dropModule(m_swingA);
    }
    if (m_topology.has(ModuleType::DelayB)) {
        m_delayB->initialize(m_sampleRate, kMaxDelayMs, m_numChannels);
        m_delayB->setDelayTime(delayB);
        m_swingB->initialize(m_sampleRate, kMaxSwingRouteMs, m_numChannels);
    } else {
        dropModule(m_delayB);
        dropModule(m_swingB);
    }

    // The tap line is shorter than the two main paths, which is what keeps the third
    // structure inside the preflight's memory ceiling (see kMaxTapDelayMs).
    if (m_topology.has(ModuleType::TapDelay)) {
        m_tapDelay->initialize(m_sampleRate, kMaxTapDelayMs, m_numChannels);
    } else {
        dropModule(m_tapDelay);
    }

    // The diffuser (6b) sits on the way in, before both lines, so it is prepared whatever the
    // set: no set names it, 0 is the bypass, and its memory is small enough to keep.
    m_diffuser->prepare(m_sampleRate, m_numChannels, m_diffusionTable);

    // The loop's two shifters (8b) are prepared the same way: one per path, always present,
    // and 0 is the bypass.
    for (auto& shifter : m_loopPitch) {
        shifter->initialize(m_sampleRate, m_numChannels);
    }
    m_loopPitchBlendStep =
        1.0f / (kLoopPitchBlendMs * 0.001f * static_cast<float>(m_sampleRate));

    // The tape-stop line (14.1) is prepared whatever the set, like the diffuser: the
    // gesture shapes the pair's wet return, and its 150 ms line fits the budget.
    m_tapeStop->initialize(m_sampleRate, kMaxTapeStopMs, m_numChannels);
    m_tapeRampStep = 1.0f / (kTapeStopRampMs * 0.001f * static_cast<float>(m_sampleRate));
    m_tapeRestoreStep = 1.0f / (kTapeRestoreMs * 0.001f * static_cast<float>(m_sampleRate));
    resetTapeStop();

    // The echo rhythm gate (16.1) adds no memory: its state is the step clock and a per-frame
    // gain ramp. prepare() starts it at rest with the gain open.
    m_echoGateActive = false;
    m_echoGateStep = 0;
    m_echoGatePhase = 0.0;
    m_echoGateGain = 1.0f;
    m_echoGateRampStep = 1.0f / (kEchoGateFadeMs * 0.001f * static_cast<float>(m_sampleRate));

    // The reverse echo reader (17.2) adds no memory: its state is a per-path block index,
    // a block length and a 20 ms gate that fades the reverse amount to 0 above the 1000 ms
    // limit. prepare() starts both blocks fresh and closes the gate when the prepared delay
    // is already above the limit.
    m_reverseEdgeFrames = static_cast<int>(std::lround(
        static_cast<double>(kReverseEdgeMs) * static_cast<double>(m_sampleRate) / 1000.0));
    for (std::size_t path = 0; path < 2; ++path) {
        m_reverseGate[path].setSampleRate(m_sampleRate);
        m_reverseGate[path].setSmoothingTimeMs(kReverseLimitFadeMs);
    }
    resetReverseState();

    if (m_topology.has(ModuleType::Lfo)) {
        m_lfo->initialize(m_sampleRate);
        m_lfo->setFrequency(getParameter(ParameterId::LfoFrequencyHz));
        m_lfo2->initialize(m_sampleRate);
        m_lfo2->setFrequency(getParameter(ParameterId::Lfo2FrequencyHz));
    } else {
        // An absent oscillator routes nothing: the matrix's LFO rows must not read a stale last
        // output from a set that had one. Its phase is re-initialised when a later set includes
        // it, so the object itself holds nothing worth clearing.
        m_lfoValue = 0.0f;
        m_lfo2Value = 0.0f;
    }

    if (m_topology.has(ModuleType::Filter)) {
        m_filter->initialize(m_sampleRate, m_numChannels);
        m_filter->setCutoffFrequency(getParameter(ParameterId::FilterCutoffHz));
        m_filter->setResonance(getParameter(ParameterId::FilterResonance));
        // The type is a choice, not a ramp: set here and whenever the stepped value changes, so
        // a patch at the default low-pass takes exactly the path it took before the id existed.
        m_appliedFilterType =
            static_cast<int>(std::lround(getParameter(ParameterId::FilterType)));
        m_filter->setType(m_appliedFilterType);
    }

    // The reverb's lines are allocated here with the rest, at their own lengths. Its controls
    // are taken from the current targets so a prepared engine plays the patch it reports.
    if (m_topology.has(ModuleType::Reverb)) {
        m_reverb->initialize(m_sampleRate, m_numChannels);
        m_reverb->setDecaySeconds(getParameter(ParameterId::ReverbDecayS));
        m_reverb->setDampingCutoff(getParameter(ParameterId::ReverbDampingHz));
    } else {
        dropModule(m_reverb);
    }
    m_reverbWasActive = false;

    // The shifter's line is allocated here with the rest, and its controls are taken from the
    // current targets so a prepared engine plays the patch it reports.
    if (m_topology.has(ModuleType::Pitch)) {
        m_pitch->initialize(m_sampleRate, m_numChannels);
        m_pitch->setSemitones(getParameter(ParameterId::PitchSemitones));
        m_pitch->setLevel(getParameter(ParameterId::PitchLevel));
    } else {
        dropModule(m_pitch);
    }
    // The prepared figure, so prepareToPlay can report it before the first block runs. An absent
    // shifter reports no latency, which is what PDC has to see.
    m_latencySamples.store(
        m_topology.has(ModuleType::Pitch) ? m_pitch->getLatencySamples() : 0,
        std::memory_order_release);

    allocateBuffers(m_blockSize);

    // Re-arm the ramps for the new rate. Values set before the first block are
    // initial state, so they are applied without a ramp from the old value.
    for (std::uint32_t i = 0; i < kParameterCount; ++i) {
        const ParameterInfo* info = getParameterInfo(static_cast<ParameterId>(i));
        m_smoothers[i].setSampleRate(m_sampleRate);
        m_smoothers[i].setSmoothingTimeMs(info != nullptr ? info->smoothingMs : 0.0f);
        m_smoothers[i].reset(
            m_parameterTargets[i].load(std::memory_order_acquire));
    }
    m_appliedCutoff = -1.0f;
    m_appliedResonance = -1.0f;
    m_envelope = 0.0f;
    m_duckEnvelope = 0.0f;
    m_duckKeyEnvelope = 0.0f;
    for (int ch = 0; ch < kMaxChannels; ++ch) {
        m_toneStateA[ch] = 0.0f;
        m_toneStateB[ch] = 0.0f;
        m_tiltState[ch] = 0.0f;
    }
    m_tiltSplit = onePoleCoefficient(kWetTiltPivotHz, m_sampleRate);
    m_wobblePhase1 = 0.0;
    m_wobblePhase2 = 0.0;
    m_swingLongPhase[0] = true;
    m_swingLongPhase[1] = true;
    m_swingElapsedMs[0] = 0.0;
    m_swingElapsedMs[1] = 0.0;
    m_wobbleStep1 = 2.0 * kPiDouble * static_cast<double>(kLoopColourWobbleRate1Hz) /
                    static_cast<double>(m_sampleRate);
    m_wobbleStep2 = 2.0 * kPiDouble * static_cast<double>(kLoopColourWobbleRate2Hz) /
                    static_cast<double>(m_sampleRate);
    m_randomStepFrames =
        std::max(1, static_cast<int>(std::lround(kRandomStepMs * 0.001f * m_sampleRate)));
    m_envelopeAttack =
        1.0f - std::exp(-1.0f / (kEnvelopeAttackMs * 0.001f * static_cast<float>(m_sampleRate)));
    m_envelopeRelease = 1.0f - std::exp(-1.0f / (kEnvelopeReleaseMs * 0.001f *
                                                 static_cast<float>(m_sampleRate)));

    m_processedFrames = 0;
    m_isPrepared = true;
    return true;
}

void CoreEngine::allocateBuffers(int blockSize) {
    m_modBuffer.assign(static_cast<std::size_t>(std::max(1, blockSize)), 0.0f);
    m_modBuffer2.assign(static_cast<std::size_t>(std::max(1, blockSize)), 0.0f);
    m_dryBuffer.assign(
        static_cast<std::size_t>(std::max(1, blockSize)) *
            static_cast<std::size_t>(m_numChannels),
        0.0f);
    m_duckGain.assign(static_cast<std::size_t>(std::max(1, blockSize)), 1.0f);
    m_muteGain.assign(static_cast<std::size_t>(std::max(1, blockSize)), 1.0f);
}

void CoreEngine::process(const float* input, float* output, int numSamples, const float* key) {
    if (!m_isPrepared || input == nullptr || output == nullptr || numSamples <= 0) {
        return;
    }

    int remaining = numSamples;
    while (remaining > 0) {
        const int chunk = std::min(remaining, m_blockSize);
        processChunk(input, output, chunk, key);

        const std::size_t advance = static_cast<std::size_t>(chunk) * m_numChannels;
        input += advance;
        output += advance;
        if (key != nullptr) {
            key += advance;
        }
        remaining -= chunk;
    }
}

void CoreEngine::syncParameterTargets() {
    // One acquire load per parameter per block: the control thread may store at
    // any time, and the audio thread never reads a half-written value.
    for (std::uint32_t i = 0; i < kParameterCount; ++i) {
        m_smoothers[i].setTarget(
            m_parameterTargets[i].load(std::memory_order_acquire));
    }
}

void CoreEngine::snapParameters() {
    for (std::uint32_t i = 0; i < kParameterCount; ++i) {
        m_smoothers[i].reset(
            m_parameterTargets[i].load(std::memory_order_acquire));
    }
    m_appliedCutoff = -1.0f;
    m_appliedResonance = -1.0f;
    resetReverseState();
}

void CoreEngine::resetReverseState() {
    for (std::size_t path = 0; path < 2; ++path) {
        m_reverseBlockIndex[path] = 0;
        m_reverseBlockLength[path] = 0;
        const ParameterId delayId =
            path == 0 ? ParameterId::DelayTimeAMs : ParameterId::DelayTimeBMs;
        m_reverseGate[path].reset(getParameter(delayId) <= kMaxReverseBlockMs ? 1.0f : 0.0f);
    }
}

int CoreEngine::reverseBlockFrames(float delayMs) const {
    const double framesPerMs = static_cast<double>(m_sampleRate) / 1000.0;
    const int maxFrames = std::max(
        2, static_cast<int>(std::lround(static_cast<double>(kMaxReverseBlockMs) * framesPerMs)));
    const int requested = static_cast<int>(std::lround(static_cast<double>(delayMs) * framesPerMs));
    return std::clamp(requested, 2, maxFrames);
}

float CoreEngine::reverseEdgeWindow(int index, int length) const {
    if (length <= 0) {
        return 1.0f;
    }
    const int edge = std::min(m_reverseEdgeFrames, length / 4);
    if (edge <= 0) {
        return 1.0f;
    }
    const int position = index < edge ? index : length - 1 - index;
    if (position >= edge) {
        return 1.0f;
    }
    return 0.5f * (1.0f - std::cos(kPi * static_cast<float>(position + 1) /
                                  static_cast<float>(edge + 1)));
}

float CoreEngine::advanceSwing(std::size_t path, float delayMs, float swing, bool frozen,
                               float frameMs, float& baseDelayMs, float& routeDelayMs) {
    auto& longPhase = m_swingLongPhase[path];
    auto& elapsed = m_swingElapsedMs[path];
    const float amount = std::clamp(swing, 0.0f, 1.0f);
    const float delta =
        frozen ? 0.0f : std::min(amount * delayMs * 0.5f, kMaxSwingShiftMs);
    routeDelayMs = 2.0f * delta;
    if (routeDelayMs <= 1.0e-4f) {
        baseDelayMs = delayMs;
        routeDelayMs = 0.0f;
        longPhase = true;
        elapsed = 0.0;
        return 0.0f;
    }
    baseDelayMs = delayMs - delta;
    double phaseMs = longPhase ? (delayMs + delta) : baseDelayMs;
    if (phaseMs <= 0.001) {
        baseDelayMs = delayMs;
        routeDelayMs = 0.0f;
        longPhase = true;
        elapsed = 0.0;
        return 0.0f;
    }
    if (elapsed >= phaseMs) {
        elapsed = std::fmod(elapsed, phaseMs);
        longPhase = !longPhase;
        phaseMs = longPhase ? (delayMs + delta) : baseDelayMs;
    }
    const double remaining = std::max(0.0, phaseMs - elapsed);
    const double fadeMs = std::min<double>(kSwingBlendMs, phaseMs * 0.5);
    double weight = 0.0;
    if (fadeMs > 0.0) {
        weight = longPhase ? std::clamp(remaining / fadeMs, 0.0, 1.0)
                           : std::clamp(1.0 - remaining / fadeMs, 0.0, 1.0);
    }
    elapsed += static_cast<double>(frameMs);
    return static_cast<float>(weight);
}

void CoreEngine::resetTapeStop() {
    if (m_tapeStop != nullptr) {
        m_tapeStop->reset();
    }
    m_tapeSpeed = 1.0f;
    m_tapeLagSamples = 1.0f;
    m_tapeRestoreMix = 0.0f;
    m_tapeEngaged = false;
    m_tapeRestoring = false;
}

void CoreEngine::beginTapeStop() {
    resetTapeStop();
    m_tapeEngaged = true;
}

void CoreEngine::applyTapeStop(float* frame, bool pressed, float frameMs) {
    if (!m_tapeEngaged) {
        return;
    }
    if (!m_tapeRestoring) {
        if (pressed) {
            m_tapeSpeed = std::max(0.0f, m_tapeSpeed - m_tapeRampStep);
            if (m_tapeSpeed <= 0.0f) {
                // The tape has stopped: the wet is silent and the line holds the last state,
                // so a release spins up from where the press stopped it.
                for (int ch = 0; ch < m_numChannels; ++ch) {
                    frame[ch] = 0.0f;
                }
                return;
            }
        } else {
            m_tapeSpeed = std::min(1.0f, m_tapeSpeed + m_tapeRampStep);
            if (m_tapeSpeed >= 1.0f) {
                m_tapeRestoring = true;
                m_tapeRestoreMix = 0.0f;
            }
        }
    }

    float wet[kMaxChannels] = {0.0f, 0.0f};
    for (int ch = 0; ch < m_numChannels; ++ch) {
        wet[ch] = frame[ch];
    }
    m_tapeStop->pushFrame(wet);
    const float lagMs = m_tapeLagSamples * frameMs;
    float tapeOut[kMaxChannels] = {0.0f, 0.0f};
    for (int ch = 0; ch < m_numChannels; ++ch) {
        tapeOut[ch] = m_tapeStop->readSample(ch, lagMs);
    }

    if (m_tapeRestoring) {
        const float direct = m_tapeRestoreMix;
        for (int ch = 0; ch < m_numChannels; ++ch) {
            frame[ch] = tapeOut[ch] * (1.0f - direct) + wet[ch] * direct;
        }
        m_tapeRestoreMix = std::min(1.0f, m_tapeRestoreMix + m_tapeRestoreStep);
        if (m_tapeRestoreMix >= 1.0f) {
            resetTapeStop();
        }
        return;
    }

    m_tapeLagSamples += 1.0f - m_tapeSpeed;
    for (int ch = 0; ch < m_numChannels; ++ch) {
        frame[ch] = tapeOut[ch] * m_tapeSpeed;
    }
}

void CoreEngine::applyModulationTargets(int frames) {
    // Both envelope parameters advance every chunk, whether or not the row is assigned, so a
    // ramp resumes where it was rather than jumping when sensitivity or amount returns. The
    // follower runs per sample, so its level is the one the previous chunk ended on.
    const float sensitivity = m_smoothers[slot(ParameterId::Envelope)].advance(frames);
    const float amount = m_smoothers[slot(ParameterId::EnvelopeAmount)].advance(frames);
    const float envelopeScale = sensitivity * m_envelope;

    // One accumulated displacement per destination, in units of its span. The stepped pair,
    // every matrix cell and, later, other sources add here; each destination is written once,
    // so two cells aimed at one target sum and are clamped together rather than overwriting.
    float scale[kEnvelopeDestinationCount] = {};

    const auto pairDestination = static_cast<std::uint32_t>(envelopeDestinationFromValue(
        m_parameterTargets[slot(ParameterId::EnvelopeDestination)].load(
            std::memory_order_acquire)));
    if (pairDestination > 0 && pairDestination <= kMatrixDestinationCount) {
        scale[pairDestination] += envelopeScale * amount;
    }

    // A cell's weight is a percent of the destination's span, and the source's own level
    // scales it - the follower's for the envelope row, the oscillator's for an LFO row.
    const float sources[kMatrixSourceCount] = {m_lfoValue, m_lfo2Value, envelopeScale,
                                               m_randomValue.load(std::memory_order_relaxed)};
    for (std::uint32_t source = 0; source < kMatrixSourceCount; ++source) {
        if (sources[source] == 0.0f) {
            continue;  // an idle source routes nothing, whatever its cells say
        }
        for (std::uint32_t destination = 1; destination <= kMatrixDestinationCount;
             ++destination) {
            const int percent = m_matrixCells[MatrixGrid::index(source, destination)].load(
                std::memory_order_acquire);
            if (percent == 0) {
                continue;
            }
            scale[destination] += sources[source] * (static_cast<float>(percent) /
                                                     static_cast<float>(kMatrixWeightMax));
        }
    }

    // Offset the target itself and clamp there, so the ramps stay inside the parameter's
    // range and the audio loop needs no clamp of its own. The target is the parameter's own
    // value, not the smoothed one: the smoother is what turns this into a ramp.
    const auto move = [this, &scale](ParameterId id, float span, EnvelopeDestination destination) {
        const float displacement = scale[static_cast<std::uint32_t>(destination)];
        if (displacement == 0.0f) {
            return;  // nothing aimed here this chunk
        }
        const float target = m_parameterTargets[slot(id)].load(std::memory_order_acquire);
        m_smoothers[slot(id)].setTarget(clampParameterValue(id, target + displacement * span));
    };

    move(ParameterId::LfoDepthMs, kEnvelopeDepthSpanMs, EnvelopeDestination::LfoDepth);
    move(ParameterId::Lfo2DepthMs, kEnvelopeDepthSpanMs, EnvelopeDestination::Lfo2Depth);
    move(ParameterId::FeedbackA, kEnvelopeGainSpan, EnvelopeDestination::FeedbackA);
    move(ParameterId::FeedbackB, kEnvelopeGainSpan, EnvelopeDestination::FeedbackB);
    move(ParameterId::CrossFeedback, kEnvelopeGainSpan, EnvelopeDestination::CrossFeedback);
    // The levels' own range is 0..1, so the signed displacement is the span.
    move(ParameterId::EchoFxLevel, 1.0f, EnvelopeDestination::EchoFxLevel);
    move(ParameterId::ModFxLevel, 1.0f, EnvelopeDestination::ModFxLevel);
    // The morph itself (6.3) is a destination like the rest: its span is the whole axis, so a
    // cell at full weight moves the crossfade from one end to the other. The controller
    // publishes the pair's own Position every block, so the base is the axis it set and the
    // modulation is the only part that moves with time.
    move(ParameterId::MorphPosition, 1.0f, EnvelopeDestination::Position);

    // A cutoff is heard in ratios, so it moves in octaves rather than hertz; a positive
    // displacement closes the filter, the direction the stepped pair always moved it.
    const float cutoffDisplacement =
        scale[static_cast<std::uint32_t>(EnvelopeDestination::FilterCutoff)];
    if (cutoffDisplacement != 0.0f) {
        const float target = m_parameterTargets[slot(ParameterId::FilterCutoffHz)].load(
            std::memory_order_acquire);
        m_smoothers[slot(ParameterId::FilterCutoffHz)].setTarget(clampParameterValue(
            ParameterId::FilterCutoffHz,
            target * std::exp2(-cutoffDisplacement * kEnvelopeCutoffOctaves)));
    }
}

void CoreEngine::applyFilterCoefficients(float cutoff, float resonance) {
    // Coefficient updates run sin/cos, so they only happen when the smoothed
    // value actually moved.
    if (cutoff == m_appliedCutoff && resonance == m_appliedResonance) {
        return;
    }
    m_filter->setCutoffFrequency(cutoff);
    m_filter->setResonance(resonance);
    m_appliedCutoff = cutoff;
    m_appliedResonance = resonance;
}

void CoreEngine::processChunk(const float* input, float* output, int numFrames,
                              const float* key) {
    syncParameterTargets();
    // Everything set before the first block is initial state, not a live
    // change: applying it immediately keeps a preset's timing exact.
    if (m_processedFrames == 0) {
        snapParameters();
    }
    // The drawn row (8.2) takes a new level every kRandomStepMs of audio, chosen by the
    // engine's own frame count, so its speed is fixed in time and does not follow the host's
    // block size. A cell is applied once per chunk, so the chunk keeps the level of its first
    // frame: a block longer than a step skips the levels inside it, and a block shorter than
    // one keeps every level. The level is a function of the step, so there is no table to
    // wrap: the sequence repeats only when the 64-bit frame count does.
    const auto step = static_cast<std::uint64_t>(m_randomStepFrames);
    m_randomValue.store(randomLevelAt(m_processedFrames / step), std::memory_order_relaxed);
    // The envelope's pair and the matrix cells move their destinations' targets once per
    // chunk. The per-sample loop below is the code this engine had before either existed, so
    // an unassigned row costs nothing per sample.
    applyModulationTargets(numFrames);

    // The LFO rate is part of the oscillator step, so it follows the smoothed
    // value once per chunk; the depth is applied per frame below.
    float lfoRate = m_smoothers[slot(ParameterId::LfoFrequencyHz)].advance(numFrames);
    // A division (4.3) replaces the Hz control with one cycle per division at the tempo in
    // force, so the modulation sits against the beat and a tempo change carries it along. Rate
    // - the division's 0 - leaves the smoothed value alone, which is what every patch did
    // before the choice existed.
    const float divisionBeats =
        MorphFX::lfoDivisionBeats(getParameter(ParameterId::LfoDivision));
    if (divisionBeats > 0.0f) {
        const float bpm = getParameter(ParameterId::TapTempoBpm);
        if (bpm > 0.0f) {
            lfoRate = bpm / (60.0f * divisionBeats);
        }
    }
    m_appliedLfoRateHz.store(lfoRate, std::memory_order_relaxed);
    // The second LFO has its own rate, which advances whether or not the oscillation is built.
    const float lfo2Rate =
        m_smoothers[slot(ParameterId::Lfo2FrequencyHz)].advance(numFrames);
    if (m_topology.has(ModuleType::Lfo)) {
        m_lfo->setFrequency(lfoRate);

        // The LFO writes only into its own modulation buffer: it must never touch
        // the audio buffer.
        m_lfo->process(m_modBuffer.data(), numFrames);
        m_lfoValue =
            (numFrames > 0) ? m_modBuffer[static_cast<std::size_t>(numFrames) - 1] : 0.0f;

        // The second LFO's depth defaults to 0, which multiplies its output away exactly, so a
        // render that does not ask for it is the render this engine produced before it existed.
        m_lfo2->setFrequency(lfo2Rate);
        m_lfo2->process(m_modBuffer2.data(), numFrames);
        m_lfo2Value =
            (numFrames > 0) ? m_modBuffer2[static_cast<std::size_t>(numFrames) - 1] : 0.0f;
    }

    // The set's modules, resolved once per chunk so the inner loops read a bool (S12a).
    const bool hasDelayA = m_topology.has(ModuleType::DelayA);
    const bool hasDelayB = m_topology.has(ModuleType::DelayB);
    const bool hasTap = m_topology.has(ModuleType::TapDelay);
    const bool hasFilter = m_topology.has(ModuleType::Filter);
    const bool hasReverb = m_topology.has(ModuleType::Reverb);
    const bool hasPitch = m_topology.has(ModuleType::Pitch);

    float frameA[DelayLine::kMaxChannels] = {0.0f, 0.0f};
    float frameB[DelayLine::kMaxChannels] = {0.0f, 0.0f};
    float tapFrame[DelayLine::kMaxChannels] = {0.0f, 0.0f};
    // What each loop writes before 8b's shifter runs over it: the smeared input and both gains.
    float loopFrameA[DelayLine::kMaxChannels] = {0.0f, 0.0f};
    float loopFrameB[DelayLine::kMaxChannels] = {0.0f, 0.0f};
    float shiftedA[DelayLine::kMaxChannels] = {0.0f, 0.0f};
    float shiftedB[DelayLine::kMaxChannels] = {0.0f, 0.0f};
    float shiftedDry[DelayLine::kMaxChannels] = {0.0f, 0.0f};

    const std::size_t slotDelayA = slot(ParameterId::DelayTimeAMs);
    const std::size_t slotDelayB = slot(ParameterId::DelayTimeBMs);
    const std::size_t slotFeedbackA = slot(ParameterId::FeedbackA);
    const std::size_t slotFeedbackB = slot(ParameterId::FeedbackB);
    const std::size_t slotCross = slot(ParameterId::CrossFeedback);
    const std::size_t slotDepth = slot(ParameterId::LfoDepthMs);
    const std::size_t slotDepth2 = slot(ParameterId::Lfo2DepthMs);
    const std::size_t slotMorph = slot(ParameterId::MorphPosition);
    const std::size_t slotCutoff = slot(ParameterId::FilterCutoffHz);
    const std::size_t slotResonance = slot(ParameterId::FilterResonance);
    const std::size_t slotMix = slot(ParameterId::Mix);
    const std::size_t slotDiffusion = slot(ParameterId::Diffusion);
    const std::size_t slotLoopPitch = slot(ParameterId::LoopPitch);
    const std::size_t slotLoopColour = slot(ParameterId::LoopColour);
    const std::size_t slotModFx = slot(ParameterId::ModFxLevel);
    const std::size_t slotEchoFx = slot(ParameterId::EchoFxLevel);
    const std::size_t slotToneA = slot(ParameterId::FeedbackToneA);
    const std::size_t slotToneB = slot(ParameterId::FeedbackToneB);
    const std::size_t slotTapDelay = slot(ParameterId::TapDelayMs);
    const std::size_t slotTapOffset = slot(ParameterId::TapOffsetMs);
    const std::size_t slotTapFeedback = slot(ParameterId::TapFeedback);
    const std::size_t slotTapLevel = slot(ParameterId::TapLevel);
    const std::size_t slotFilterType = slot(ParameterId::FilterType);
    const std::size_t slotReverbDecay = slot(ParameterId::ReverbDecayS);
    const std::size_t slotReverbDamping = slot(ParameterId::ReverbDampingHz);
    const std::size_t slotReverbWidth = slot(ParameterId::ReverbWidth);
    const std::size_t slotReverbLevel = slot(ParameterId::ReverbLevel);
    const std::size_t slotPitchSemitones = slot(ParameterId::PitchSemitones);
    const std::size_t slotPitchLevel = slot(ParameterId::PitchLevel);
    const std::size_t slotDucking = slot(ParameterId::Ducking);
    const std::size_t slotRouting = slot(ParameterId::RoutingMode);
    const std::size_t slotTrim = slot(ParameterId::EndTrim);
    const std::size_t slotMuteA = slot(ParameterId::MuteA);
    const std::size_t slotMuteB = slot(ParameterId::MuteB);
    const std::size_t slotOutputTrim = slot(ParameterId::OutputTrim);
    const std::size_t slotWetTilt = slot(ParameterId::WetTilt);
    const std::size_t slotEchoSwing = slot(ParameterId::EchoSwing);
    const std::size_t slotTapeStop = slot(ParameterId::TapeStop);
    const std::size_t slotReverseA = slot(ParameterId::ReverseA);
    const std::size_t slotReverseB = slot(ParameterId::ReverseB);
    const float frameMs = 1000.0f / static_cast<float>(m_sampleRate);

    // Echo rhythm gate (16.1): the step clock follows the sequencer's law through the shared
    // pattern helpers. A host transport's position picks the step; without one the sample
    // clock starts at Step 1 when the gate is armed and advances by the frames processed. Off
    // stops the clock, so arming restarts at Step 1 while the transport is absent.
    const bool echoGateOn =
        m_parameterTargets[slot(ParameterId::EchoGateOn)].load(std::memory_order_acquire) >=
        0.5f;
    double echoGateStepSamples = 1.0;
    if (echoGateOn) {
        const double echoGateBpm = static_cast<double>(
            m_parameterTargets[slot(ParameterId::TapTempoBpm)].load(std::memory_order_acquire));
        const double echoGateBeats = std::max(
            static_cast<double>(
                m_parameterTargets[slot(ParameterId::EchoGateLengthBeats)].load(
                    std::memory_order_acquire)),
            1.0e-6);
        echoGateStepSamples = patternStepSamples(
            echoGateBpm, echoGateBeats,
            static_cast<double>(std::max(m_sampleRate, 1)));
        if (m_hasTransport) {
            m_echoGateActive = true;
            m_echoGateStep = patternTransportStep(
                m_transportPpq, echoGateBeats, echoGateStepSamples,
                static_cast<int>(kEchoGateStepCount), m_echoGatePhase);
        } else if (!m_echoGateActive) {
            m_echoGateActive = true;
            m_echoGateStep = 0;
            m_echoGatePhase = 0.0;
        }
    } else {
        m_echoGateActive = false;
    }

    // The dry path is the input as it arrived. Copied before anything writes to the output,
    // because the adapter processes in place and the two pointers are the same buffer. While
    // the shifter is engaged its own delayed dry overwrites these entries frame by frame, and
    // that is the dry the mix uses in that case.
    const int chunkSamples = numFrames * m_numChannels;
    for (int i = 0; i < chunkSamples; ++i) {
        m_dryBuffer[static_cast<std::size_t>(i)] = sanitizeInput(input[i]);
    }

    for (int start = 0; start < numFrames; start += kControlBlockFrames) {
        const int frames = std::min(kControlBlockFrames, numFrames - start);
        // Echo rhythm gate (16.1): the step the block is on decides whether the wet passes.
        const std::size_t gateStepSlot =
            slot(ParameterId::EchoGateStep1) + static_cast<std::size_t>(m_echoGateStep);
        const bool echoGateClosed =
            echoGateOn && m_echoGateActive &&
            m_parameterTargets[gateStepSlot].load(std::memory_order_acquire) < 0.5f;

        // Cutoff and resonance drive biquad coefficients, so they are resolved
        // once per control block and then applied to that sub-block.
        const float cutoff = m_smoothers[slotCutoff].advance(frames);
        const float resonance = m_smoothers[slotResonance].advance(frames);
        // A type is read where the coefficients are resolved, but it is compared first: the
        // setter clears the filter's state, and that must happen once per change, not per block.
        const int filterType = std::clamp(
            static_cast<int>(std::lround(
                m_parameterTargets[slotFilterType].load(std::memory_order_acquire))),
            0, 2);
        if (filterType != m_appliedFilterType) {
            if (hasFilter) {
                m_filter->setType(filterType);
            }
            m_appliedFilterType = filterType;
        }
        if (hasFilter) {
            applyFilterCoefficients(cutoff, resonance);
        }

        // Feedback damping needs an exp() per coefficient, so it is resolved once per
        // control block like the biquad, and a cutoff at the top of its range is a bypass
        // branch per sample rather than a coefficient of its own.
        const float toneA = m_smoothers[slotToneA].advance(frames);
        const float toneB = m_smoothers[slotToneB].advance(frames);
        const bool dampingA = toneA < kFeedbackToneOpenHz;
        const bool dampingB = toneB < kFeedbackToneOpenHz;
        const float toneCoefficientA =
            dampingA ? onePoleCoefficient(toneA, m_sampleRate) : 0.0f;
        const float toneCoefficientB =
            dampingB ? onePoleCoefficient(toneB, m_sampleRate) : 0.0f;

        // A bypassed path keeps no state, so engaging starts the one-pole from rest rather
        // than from a sample that could be seconds old. Clearing here costs two stores per
        // control block; following the signal per sample would cost the bypass path two
        // stores per frame for a continuity nothing can hear - the filter touches only the
        // feedback, converges within a millisecond, and is fed a cutoff that is itself
        // ramping over 20 ms.
        if (!dampingA) {
            for (int ch = 0; ch < m_numChannels; ++ch) {
                m_toneStateA[ch] = 0.0f;
            }
        }
        if (!dampingB) {
            for (int ch = 0; ch < m_numChannels; ++ch) {
                m_toneStateB[ch] = 0.0f;
            }
        }

        // The third structure's controls, resolved once per control block like the rest. The
        // tap sits at or before the main head, so the two reads cannot cross.
        const float tapDelay = m_smoothers[slotTapDelay].advance(frames);
        const float tapOffset =
            std::min(m_smoothers[slotTapOffset].advance(frames), tapDelay);
        const float tapFeedback = m_smoothers[slotTapFeedback].advance(frames);
        const float tapLevel = m_smoothers[slotTapLevel].advance(frames);
        const bool tapActive = hasTap && tapLevel > 0.0f;

        // The diffusion (6b), resolved once per control block like the rest: the amount scales
        // the stage coefficient, so a move deepens the smear rather than moving it, and 0
        // leaves a coefficient that passes the input.
        const float diffusion = m_smoothers[slotDiffusion].advance(frames);
        m_diffuser->setCoefficient(Diffuser::kMaxCoefficient * diffusion);

        // The loop pitch (8b), resolved once per control block like the rest. A step of the
        // range engages both shifters at unity level; at 0 they are not read, so the frame is
        // the unshifted sum and a bypassed patch sounds as it did. Their lines are still fed,
        // which is what lets a turn read recent audio. A shifter that is still fading out keeps
        // its level until the fade reaches 0, or the fade would have nothing to read.
        const float loopPitch = m_smoothers[slotLoopPitch].advance(frames);
        const bool loopPitchActive = std::abs(loopPitch) >= 0.5f;

        // The loop colour (11b), resolved once per control block like the rest. Colour 0 is the
        // exact bypass: no wobble offset, no oscillator read and no drive blend, so an
        // untouched patch runs the arithmetic it ran before the stage existed.
        const float loopColour = m_smoothers[slotLoopColour].advance(frames);
        const bool loopColourActive = loopColour > 0.0f;
        for (std::size_t path = 0; path < 2; ++path) {
            if (loopPitchActive) {
                m_loopPitch[path]->setSemitones(loopPitch);
                m_loopPitch[path]->setLevel(1.0f);
            } else if (m_loopPitchBlend[path] <= 0.0f) {
                m_loopPitch[path]->setLevel(0.0f);
            }
        }

        // The reverb's controls, resolved once per control block like the rest. Level 0 is
        // the bypass: the network is not read, written or added to, so an untouched patch
        // does the work it did before the module existed. Reaching 0 clears the tail once,
        // so turning it back up cannot replay a tail from before the mute.
        const float reverbDecay = m_smoothers[slotReverbDecay].advance(frames);
        const float reverbDamping = m_smoothers[slotReverbDamping].advance(frames);
        const float reverbWidth = m_smoothers[slotReverbWidth].advance(frames);
        const float reverbLevel = m_smoothers[slotReverbLevel].advance(frames);
        const bool reverbActive = hasReverb && reverbLevel > 0.0f;
        if (reverbActive) {
            m_reverb->setDecaySeconds(reverbDecay);
            m_reverb->setDampingCutoff(reverbDamping);
        } else if (hasReverb && m_reverbWasActive) {
            m_reverb->reset();
        }
        m_reverbWasActive = reverbActive;

        // The shifter's controls, resolved once per control block like the rest, so the ids'
        // 20 ms ramps reach the module rather than a step. Level 0 is its bypass: the module is
        // not called, the delay paths hear the input as it arrived, and the engine reports no
        // latency. The level is still told to the module every block, so a ramp down to 0 is
        // what tells it to clear its line, once.
        const float pitchLevel = m_smoothers[slotPitchLevel].advance(frames);
        const float pitchSemitones = m_smoothers[slotPitchSemitones].advance(frames);
        const bool pitchActive = hasPitch && pitchLevel > 0.0f;
        // The dry's weight in what the delay paths hear: the level crossfades the shifter's
        // delayed dry into its shifted output, whose own gain already carries the level.
        const float pitchDryWeight = 1.0f - pitchLevel;
        if (hasPitch) {
            m_pitch->setLevel(pitchLevel);
            if (pitchActive) {
                m_pitch->setSemitones(pitchSemitones);
            }
        }
        // Published here rather than read out of the module on demand: the adapter's message
        // thread compares this figure, and the module's level is the audio thread's state. A
        // set without the shifter reports none of it, whatever its level control says.
        m_latencySamples.store(hasPitch ? m_pitch->getLatencySamples() : 0,
                               std::memory_order_release);

        // Freeze per end (4.1). The switch is read as a choice, not smoothed: half a frozen
        // loop is not a state, and a performance action should land on the block it is made.
        // A frozen path keeps its read head still and holds its own output at unity, so what
        // it held when the switch closed sustains; the other path keeps running.
        const bool freezeA = m_parameterTargets[slot(ParameterId::FreezeA)]
                                 .load(std::memory_order_acquire) >= 0.5f;
        const bool freezeB = m_parameterTargets[slot(ParameterId::FreezeB)]
                                 .load(std::memory_order_acquire) >= 0.5f;

        // Ducking (4.2): the depth the input lowers the wet by, resolved once per control block
        // like the rest. The follower runs per frame, so what follows the input is its gain.
        const float ducking = m_smoothers[slotDucking].advance(frames);

        // The routing mode (4.4): a choice, so it is read whole and rounded like the filter
        // type rather than smoothed through values that name no mode.
        const int routing = std::clamp(
            static_cast<int>(std::lround(
                m_parameterTargets[slotRouting].load(std::memory_order_acquire))),
            0, static_cast<int>(kRoutingModeCount) - 1);
        const bool pingPong = routing == static_cast<int>(RoutingMode::PingPong);
        const bool mono = routing == static_cast<int>(RoutingMode::Mono);

        // Tape stop (14.1): a held action, read whole like freeze. Pressing from rest or
        // during the release crossfade starts a fresh gesture from the top of the ramp.
        const bool tapePressed =
            m_parameterTargets[slotTapeStop].load(std::memory_order_acquire) >= 0.5f;
        if (tapePressed && (!m_tapeEngaged || m_tapeRestoring)) {
            beginTapeStop();
        }

        for (int offset = 0; offset < frames; ++offset) {
            const int i = start + offset;

            // Ducking (4.2): its presence is measured on the input as it arrives, before this
            // frame is written. The frame is processed in place, so a follower read at the end
            // of a frame follows the wet - and the wet is what ducking lowers, so a duck on
            // that follower would hear its own gain and hold itself down. This one runs the
            // same attack and release on the input, and only while there is a depth to apply.
            if (ducking > 0.0f) {
                const float level = std::fabs(
                    sanitizeInput(input[static_cast<std::size_t>(i) * m_numChannels]));
                const float coefficient =
                    level > m_duckEnvelope ? m_envelopeAttack : m_envelopeRelease;
                m_duckEnvelope += (level - m_duckEnvelope) * coefficient;
                float presence = std::min(1.0f, m_duckEnvelope / kDuckPresenceLevel);
                // The key (6.1) runs the same follower on the sidechain bus, and the louder of
                // the two is what ducks: a keyed patch ducks where the key plays, and an
                // unkeyed one ducks on its own input as it always did.
                if (key != nullptr) {
                    const float keyLevel = std::fabs(
                        sanitizeInput(key[static_cast<std::size_t>(i) * m_numChannels]));
                    const float keyCoefficient =
                        keyLevel > m_duckKeyEnvelope ? m_envelopeAttack : m_envelopeRelease;
                    m_duckKeyEnvelope += (keyLevel - m_duckKeyEnvelope) * keyCoefficient;
                    presence = std::max(
                        presence, std::min(1.0f, m_duckKeyEnvelope / kDuckPresenceLevel));
                }
                m_duckGain[static_cast<std::size_t>(offset)] = 1.0f - ducking * presence;
            }

            // Smoothed values for this sample. The joint loop-gain limit is
            // re-applied here so a ramp can never pass through an unsafe
            // combination.
            const float selfA = m_smoothers[slotFeedbackA].next();
            const float selfB = m_smoothers[slotFeedbackB].next();
            const float cross =
                limitCrossGain(selfA, selfB, m_smoothers[slotCross].next());
            // The smoothers advance whether or not a path is frozen, so a switch that opens
            // resumes from the delay the modulation would have reached rather than a stale
            // one. A frozen path's read head is the unmodulated delay: moving it would move
            // the loop's content and the held texture would not be stationary.
            const float delayA = m_smoothers[slotDelayA].next();
            const float delayB = m_smoothers[slotDelayB].next();
            const float swingAmount = std::clamp(m_smoothers[slotEchoSwing].next(), 0.0f, 1.0f);
            float baseDelayA = delayA;
            float routeDelayA = 0.0f;
            float baseDelayB = delayB;
            float routeDelayB = 0.0f;
            const float swingWeightA = advanceSwing(0, delayA, swingAmount, freezeA, frameMs,
                                                    baseDelayA, routeDelayA);
            const float swingWeightB = advanceSwing(1, delayB, swingAmount, freezeB, frameMs,
                                                    baseDelayB, routeDelayB);
            const float delayAMod = m_modBuffer[static_cast<std::size_t>(i)] *
                                     m_smoothers[slotDepth].next();
            const float delayBMod = m_modBuffer2[static_cast<std::size_t>(i)] *
                                     m_smoothers[slotDepth2].next();
            // Loop colour wobble (11b): the two fixed oscillators join the read time, moving
            // the repeat's pitch as tape speed does. The two loops read them half a cycle
            // apart. At colour 0 the oscillators are not read and no offset is added.
            float wobbleA = 0.0f;
            float wobbleB = 0.0f;
            if (loopColourActive) {
                const float wave =
                    kLoopColourWobbleWeight1 * static_cast<float>(std::sin(m_wobblePhase1)) +
                    kLoopColourWobbleWeight2 * static_cast<float>(std::sin(m_wobblePhase2));
                const float wobble = kLoopColourWobbleMaxMs * loopColour * wave;
                wobbleA = wobble;
                wobbleB = -wobble;
                m_wobblePhase1 += m_wobbleStep1;
                if (m_wobblePhase1 >= kTwoPiDouble) {
                    m_wobblePhase1 -= kTwoPiDouble;
                }
                m_wobblePhase2 += m_wobbleStep2;
                if (m_wobblePhase2 >= kTwoPiDouble) {
                    m_wobblePhase2 -= kTwoPiDouble;
                }
            }
            const float readA = freezeA ? delayA : baseDelayA + delayAMod + wobbleA;
            const float readB = freezeB ? delayB : baseDelayB + delayBMod + wobbleB;
            // Reverse echo (17.2): the effective amount is the smoothed control times a 20 ms
            // gate that closes while the path's delay is above the 1000 ms reverse limit.
            // Both smoothers advance every frame so a return below the limit is continuous.
            m_reverseGate[0].setTarget(delayA <= kMaxReverseBlockMs ? 1.0f : 0.0f);
            m_reverseGate[1].setTarget(delayB <= kMaxReverseBlockMs ? 1.0f : 0.0f);
            const float reverseA = m_smoothers[slotReverseA].next() * m_reverseGate[0].next();
            const float reverseB = m_smoothers[slotReverseB].next() * m_reverseGate[1].next();
            const bool reverseOnA = hasDelayA && !freezeA && reverseA > 0.0f;
            const bool reverseOnB = hasDelayB && !freezeB && reverseB > 0.0f;
            int reverseIndexA = 0;
            int reverseIndexB = 0;
            float reverseWindowA = 1.0f;
            float reverseWindowB = 1.0f;
            if (reverseOnA) {
                if (m_reverseBlockIndex[0] == 0) {
                    m_reverseBlockLength[0] = reverseBlockFrames(delayA);
                }
                reverseIndexA = m_reverseBlockIndex[0];
                reverseWindowA = reverseEdgeWindow(reverseIndexA, m_reverseBlockLength[0]);
            } else {
                m_reverseBlockIndex[0] = 0;
                m_reverseBlockLength[0] = 0;
            }
            if (reverseOnB) {
                if (m_reverseBlockIndex[1] == 0) {
                    m_reverseBlockLength[1] = reverseBlockFrames(delayB);
                }
                reverseIndexB = m_reverseBlockIndex[1];
                reverseWindowB = reverseEdgeWindow(reverseIndexB, m_reverseBlockLength[1]);
            } else {
                m_reverseBlockIndex[1] = 0;
                m_reverseBlockLength[1] = 0;
            }
            const float morph = m_smoothers[slotMorph].next();
            // An end's mute (4.6): the gain its return leaves by, ramped so the switch does not
            // click. The paths keep running while an end is off - the gain is on the way out,
            // not on the way in - so unmuting brings back the repeats that would have played
            // rather than starting from a hole. The tap and the room are the pair's: one end
            // still live keeps them, and only both ends off takes the whole effect away.
            const float gainA = 1.0f - m_smoothers[slotMuteA].next();
            const float gainB = 1.0f - m_smoothers[slotMuteB].next();
            const float pairGain = gainA > gainB ? gainA : gainB;
            m_muteGain[static_cast<std::size_t>(offset)] = pairGain;
            // Path levels. The modulated delay is the Mod FX portion and the unmodulated
            // one the echo portion, so each level scales what its path contributes to the
            // output and nothing else: at unity the multiply is exact, and a muted path
            // keeps feeding back, so unmuting it does not start from a hole.
            const float modLevel = m_smoothers[slotModFx].next();
            const float echoLevel = m_smoothers[slotEchoFx].next();

            // The shifter runs over this frame before the delay paths read their input: what
            // they hear is what it returns, and its delayed dry is the dry the final mix uses.
            // A bypassed module is not called at all, so an untouched patch runs the code it
            // ran before the module existed.
            float cleanFrame[kMaxChannels] = {0.0f, 0.0f};
            for (int ch = 0; ch < m_numChannels; ++ch) {
                cleanFrame[ch] = sanitizeInput(
                    input[static_cast<std::size_t>(i) * m_numChannels +
                          static_cast<std::size_t>(ch)]);
            }
            float shiftedFrame[kMaxChannels] = {0.0f, 0.0f};
            float pitchDryFrame[kMaxChannels] = {0.0f, 0.0f};
            if (pitchActive) {
                m_pitch->processFrame(cleanFrame, shiftedFrame, pitchDryFrame);
            }

            // The routing mode (4.4) re-places each path's return, so a frame's two channels
            // are collected before either is written: the mode belongs to the return, and a
            // return that speaks on the other channel needs that channel's wet as well.
            float wetA[kMaxChannels] = {0.0f, 0.0f};
            float wetB[kMaxChannels] = {0.0f, 0.0f};
            float tapAdd[kMaxChannels] = {0.0f, 0.0f};
            float morphAt[kMaxChannels] = {0.0f, 0.0f};

            for (int ch = 0; ch < m_numChannels; ++ch) {
                const int index = i * m_numChannels + ch;
                const float dry = cleanFrame[ch];
                // The delay paths hear one signal: the level crossfades the shifter's delayed
                // dry into its shifted output, so 0 is the input as it arrived and 1 is the
                // shifted signal alone. Engaging moves the whole wet path to `L`, which is the
                // figure the engine reports for it.
                const float wetIn =
                    pitchActive ? pitchDryWeight * pitchDryFrame[ch] + shiftedFrame[ch]
                                : dry;
                if (pitchActive) {
                    m_dryBuffer[static_cast<std::size_t>(index)] = pitchDryFrame[ch];
                }

                // Read both paths before writing either, so the cross-feedback
                // always uses the delayed (causal) signals.
                float outA = hasDelayA ? m_delayA->readSample(ch, readA) : 0.0f;
                float outB = hasDelayB ? m_delayB->readSample(ch, readB) : 0.0f;
                // The backward reader reads the block the loop has just recorded in reverse
                // order at unit speed. At reverse 0 the branch is skipped, so the forward
                // read's arithmetic stays bit-identical.
                if (reverseOnA) {
                    const float back =
                        m_delayA->readFrameBehind(ch, 2 * reverseIndexA + 1) * reverseWindowA;
                    outA = (1.0f - reverseA) * outA + reverseA * back;
                }
                if (reverseOnB) {
                    const float back =
                        m_delayB->readFrameBehind(ch, 2 * reverseIndexB + 1) * reverseWindowB;
                    outB = (1.0f - reverseB) * outB + reverseB * back;
                }

                // Each line's output is damped once, before the matrix reads it, so the
                // damped signal is what feeds this line and the cross path alike. A bypassed
                // path has no state at all (cleared above), so the open case is exactly the
                // arithmetic this engine had before the control existed.
                float feedbackA = outA;
                float feedbackB = outB;
                if (dampingA) {
                    m_toneStateA[ch] += toneCoefficientA * (outA - m_toneStateA[ch]);
                    feedbackA = m_toneStateA[ch];
                }
                if (dampingB) {
                    m_toneStateB[ch] += toneCoefficientB * (outB - m_toneStateB[ch]);
                    feedbackB = m_toneStateB[ch];
                }

                // A frozen path's loop is its own output at unity: no new input and no cross
                // feed, so nothing written after the switch closed can change what it holds.
                // The diffuser smears what both lines hear, before either write: the loop
                // recycles it, so every repeat carries the first one's texture. It runs even
                // when a path is frozen, so unfreezing starts from recent audio. 8b's shift
                // runs over the same frame, once both paths have it, so a frozen path still
                // feeds its shifter.
                const float diffused = m_diffuser->processSample(ch, wetIn);
                if (freezeA) {
                    frameA[ch] = outA;
                }
                if (freezeB) {
                    frameB[ch] = outB;
                }
                loopFrameA[ch] = diffused + selfA * feedbackA + cross * feedbackB;
                loopFrameB[ch] = diffused + selfB * feedbackB + cross * feedbackA;

                const float levelA = outA * modLevel;
                const float levelB = outB * echoLevel;

                // The two paths' wet, placed on the output's channels below: the routing
                // mode decides which channel each of them returns on.
                wetA[ch] = levelA;
                wetB[ch] = levelB;
                morphAt[ch] = morph;

                // The third structure, mixed into the wet signal the morph selects. Its two
                // heads share one level: the main head at the line's delay, and the tap at
                // the shorter offset. At level 0 nothing is added, so the structure is
                // inaudible; the line still receives the dry input either way, which is what
                // lets switching it on start from recent audio instead of a stale tail.
                tapFrame[ch] = wetIn;
                if (tapActive) {
                    const float tapMain = m_tapDelay->readSample(ch, tapDelay);
                    const float tapHead = m_tapDelay->readSample(ch, tapOffset);
                    tapAdd[ch] = tapLevel * 0.5f * (tapMain + tapHead);
                    tapFrame[ch] = wetIn + tapFeedback * tapMain;
                }
            }
            if (reverseOnA) {
                if (++m_reverseBlockIndex[0] >= m_reverseBlockLength[0]) {
                    m_reverseBlockIndex[0] = 0;
                }
            }
            if (reverseOnB) {
                if (++m_reverseBlockIndex[1] >= m_reverseBlockLength[1]) {
                    m_reverseBlockIndex[1] = 0;
                }
            }

            // 13.1's swing route: the direct path is the loop's own frame, and the swung
            // path adds the small route line so an odd repeat lands later. The route line is
            // fed by the current weight, so a short phase leaves no stale copy to re-enter.
            if (hasDelayA) {
                float extraInA[DelayLine::kMaxChannels] = {0.0f, 0.0f};
                for (int ch = 0; ch < m_numChannels; ++ch) {
                    const float direct = loopFrameA[ch];
                    if (routeDelayA > 0.0f && swingWeightA > 0.0f) {
                        const float extraOut = m_swingA->readSample(ch, routeDelayA);
                        loopFrameA[ch] =
                            direct * (1.0f - swingWeightA) + extraOut * swingWeightA;
                    } else if (routeDelayA > 0.0f) {
                        loopFrameA[ch] = direct;
                    }
                    if (routeDelayA > 0.0f) {
                        extraInA[ch] = direct * swingWeightA;
                    }
                }
                m_swingA->pushFrame(extraInA);
            }
            if (hasDelayB) {
                float extraInB[DelayLine::kMaxChannels] = {0.0f, 0.0f};
                for (int ch = 0; ch < m_numChannels; ++ch) {
                    const float direct = loopFrameB[ch];
                    if (routeDelayB > 0.0f && swingWeightB > 0.0f) {
                        const float extraOut = m_swingB->readSample(ch, routeDelayB);
                        loopFrameB[ch] =
                            direct * (1.0f - swingWeightB) + extraOut * swingWeightB;
                    } else if (routeDelayB > 0.0f) {
                        loopFrameB[ch] = direct;
                    }
                    if (routeDelayB > 0.0f) {
                        extraInB[ch] = direct * swingWeightB;
                    }
                }
                m_swingB->pushFrame(extraInB);
            }

            // 8b's shifters, one per path, run once per frame on the sum that path writes, so
            // every repeat comes back by the ratio and the loop's period grows by the
            // shifter's 50 ms. The input enters through them too, which is why the first
            // repeat lands one shifter length after the delay. Each writes its own frame: the
            // shifter pushes its input after it reads, so it cannot write over it.
            //
            // A turn of the list crossfades the frame over kLoopPitchBlendMs rather than
            // jumping, and a bypassed shifter's line is still fed: without that the turn would
            // have an empty line to read, and the wet would drop out for its 50 ms.
            const float blendTarget = loopPitchActive ? 1.0f : 0.0f;
            for (std::size_t path = 0; path < 2; ++path) {
                float& blend = m_loopPitchBlend[path];
                blend = (blend < blendTarget)
                            ? std::min(blendTarget, blend + m_loopPitchBlendStep)
                            : std::max(blendTarget, blend - m_loopPitchBlendStep);
            }
            if (m_loopPitchBlend[0] > 0.0f) {
                m_loopPitch[0]->processFrame(loopFrameA, shiftedA, shiftedDry);
            } else {
                m_loopPitch[0]->pushFrame(loopFrameA);
            }
            if (m_loopPitchBlend[1] > 0.0f) {
                m_loopPitch[1]->processFrame(loopFrameB, shiftedB, shiftedDry);
            } else {
                m_loopPitch[1]->pushFrame(loopFrameB);
            }
            for (int ch = 0; ch < m_numChannels; ++ch) {
                if (!freezeA) {
                    frameA[ch] = loopFrameA[ch] +
                                 m_loopPitchBlend[0] * (shiftedA[ch] - loopFrameA[ch]);
                }
                if (!freezeB) {
                    frameB[ch] = loopFrameB[ch] +
                                 m_loopPitchBlend[1] * (shiftedB[ch] - loopFrameB[ch]);
                }
            }

            // Loop colour drive (11b), after the loop pitch and on the frame the loop writes,
            // so the first repeat and every later pass carry the colour. The blend has unit
            // small-signal gain, never raises a sample's magnitude, and holds at +/- 0.25 at
            // colour 1. Colour 0 skips the blend entirely for the exact bypass.
            if (loopColourActive) {
                const float clean = 1.0f - loopColour;
                for (int ch = 0; ch < m_numChannels; ++ch) {
                    if (!freezeA) {
                        const float x = frameA[ch];
                        frameA[ch] = clean * x +
                                     loopColour * std::tanh(kLoopColourDriveGain * x) /
                                         kLoopColourDriveGain;
                    }
                    if (!freezeB) {
                        const float x = frameB[ch];
                        frameB[ch] = clean * x +
                                     loopColour * std::tanh(kLoopColourDriveGain * x) /
                                         kLoopColourDriveGain;
                    }
                }
            }

            // A ping-pong end returns on the other channel: the frame this path writes back
            // is placed on the opposite channel, so the repeat one delay later is read from
            // there - it answers on the far side - and the repeat after that has crossed back
            // again. Reading happens before writing, so the exchange stays causal, and the two
            // lines and the two gains are untouched: only the channel the return lands on
            // moves, so the loop-gain limit still describes the graph it was derived for. A
            // frozen path keeps its write where it is: swapping it every frame would exchange
            // the channels' content each sample, so the held texture would alternate sides
            // instead of standing still. Freezing a Ping-pong end therefore stops the crossing
            // rather than re-routing the loop - the repeats the mode placed stay on the
            // channels they reached, and the first repeat written after the freeze lifts
            // crosses again (4.4; HostCheck reads both halves).
            if (pingPong && m_numChannels > 1) {
                if (!freezeA) {
                    std::swap(frameA[0], frameA[1]);
                }
                if (!freezeB) {
                    std::swap(frameB[0], frameB[1]);
                }
            }

            // What the mix hears. A ping-pong's crossing is in what the loops were written,
            // not in this read, so a path's wet is placed on its own channel here. Mono sums
            // the two channels of the return after the paths, so the loops keep the stereo
            // content they circulate and only what leaves is centred; the tap and the room are
            // separate modules and are not re-placed here (4.4).
            for (int ch = 0; ch < m_numChannels; ++ch) {
                const int index = i * m_numChannels + ch;
                const float centreA =
                    (m_numChannels > 1) ? 0.5f * (wetA[0] + wetA[1]) : wetA[0];
                const float centreB =
                    (m_numChannels > 1) ? 0.5f * (wetB[0] + wetB[1]) : wetB[0];
                const float routedA = mono ? centreA : wetA[ch];
                const float routedB = mono ? centreB : wetB[ch];
                // An end that is off contributes nothing to the blend, and the tap follows the
                // pair: the branch keeps the untrimmed, unmuted case bit-identical to the
                // arithmetic this engine had before the mutes existed.
                if (gainA >= 1.0f && gainB >= 1.0f) {
                    output[index] = routedA + (routedB - routedA) * morphAt[ch] + tapAdd[ch];
                    continue;
                }
                const float keepA = (1.0f - morphAt[ch]) * gainA;
                const float keepB = morphAt[ch] * gainB;
                output[index] = routedA * keepA + routedB * keepB + tapAdd[ch] * pairGain;
            }

            // The follower reads the left input, not the output written above in the
            // adapter's in-place buffer.
            followEnvelope(cleanFrame[0]);

            if (hasDelayA) {
                m_delayA->pushFrame(frameA);
            }
            if (hasDelayB) {
                m_delayB->pushFrame(frameB);
            }
            if (hasTap) {
                m_tapDelay->pushFrame(tapFrame);
            }
        }

        const std::size_t sampleOffset =
            static_cast<std::size_t>(start) * m_numChannels;
        if (hasFilter) {
            m_filter->process(output + sampleOffset, output + sampleOffset, frames);
        }

        // The reverb sits after the shared filter and before the dry/wet mix: the filter is
        // the patch's tone, and the network is the room that tone is in. Its input is the wet
        // signal, so it hears what the filter left rather than the dry input.
        if (reverbActive) {
            for (int offset = 0; offset < frames; ++offset) {
                const std::size_t base =
                    sampleOffset + static_cast<std::size_t>(offset) * m_numChannels;
                float frameIn[kMaxChannels] = {0.0f, 0.0f};
                float wet[kMaxChannels] = {0.0f, 0.0f};
                for (int ch = 0; ch < m_numChannels; ++ch) {
                    frameIn[ch] = output[base + static_cast<std::size_t>(ch)];
                }
                m_reverb->processFrame(frameIn, wet);
                // The room is the pair's (4.6): its output follows the pair's mute gain, so
                // turning both ends off takes the tail with it while one end's mute leaves it.
                const float room = m_muteGain[static_cast<std::size_t>(offset)];
                if (m_numChannels == 1) {
                    output[base] += reverbLevel * wet[0] * room;
                    continue;
                }
                // Width is mid/side on the network's two outputs: 0 is the mono sum of them,
                // 1 leaves the two channels as the network produced them.
                const float mid = 0.5f * (wet[0] + wet[1]);
                const float side = 0.5f * (wet[0] - wet[1]);
                output[base] += reverbLevel * (mid + reverbWidth * side) * room;
                output[base + 1] += reverbLevel * (mid - reverbWidth * side) * room;
            }
        }

        // Ducking (4.2): the whole wet return - both paths, the tap and the room - follows
        // the input's presence. It is applied here, after the reverb and before the dry/wet
        // mix, so the dry is untouched and the loops keep the audio they were fed: letting go
        // brings the repeats back at the level they would have had.
        if (ducking > 0.0f) {
            for (int offset = 0; offset < frames; ++offset) {
                const float gain = m_duckGain[static_cast<std::size_t>(offset)];
                if (gain >= 1.0f) {
                    continue;
                }
                const std::size_t base =
                    sampleOffset + static_cast<std::size_t>(offset) * m_numChannels;
                for (int ch = 0; ch < m_numChannels; ++ch) {
                    output[base + static_cast<std::size_t>(ch)] *= gain;
                }
            }
        }

        // The end's trim (4.5) is the level its whole return leaves at: both paths, the tap
        // and the room, as placed above, and never the dry - the trim is the end, not the
        // patch. At 0 dB the multiply is skipped, which is what keeps an untrimmed patch
        // bit-identical to the render it had before the control existed.
        // Dry/wet, after the filter so 1 is exactly the wet path this engine had
        // before Mix existed - the branch keeps that case bit-identical rather than
        // trusting an arithmetic identity - and 0 is the input untouched.
        for (int offset = 0; offset < frames; ++offset) {
            const float trim = endTrimGain(m_smoothers[slotTrim].next());
            if (trim != 1.0f) {
                const std::size_t at =
                    sampleOffset + static_cast<std::size_t>(offset) * m_numChannels;
                for (int ch = 0; ch < m_numChannels; ++ch) {
                    output[at + static_cast<std::size_t>(ch)] *= trim;
                }
            }
            // The wet return's tilt (7.1) is here, after the end's trim and before the dry/wet
            // mix: it shapes the whole wet - both ends, the tap and the room - and never the
            // dry. One one-pole splits the band, and the two halves leave at gains that move
            // in opposite directions by the same number of decibels, so 0 is flat and the
            // branch is skipped entirely.
            const std::size_t index =
                sampleOffset + static_cast<std::size_t>(offset) * m_numChannels;
            const float tilt = m_smoothers[slotWetTilt].next();
            if (tilt != 0.0f) {
                const float lowGain = std::pow(10.0f, -tilt * kWetTiltRangeDb / 20.0f);
                const float highGain = std::pow(10.0f, tilt * kWetTiltRangeDb / 20.0f);
                for (int ch = 0; ch < m_numChannels; ++ch) {
                    const std::size_t at = index + static_cast<std::size_t>(ch);
                    const float wet = output[at];
                    float& low = m_tiltState[ch];
                    low += m_tiltSplit * (wet - low);
                    output[at] = low * lowGain + (wet - low) * highGain;
                }
            }
            // Tape stop (14.1) shapes the wet return only, after the tilt and before the
            // dry/wet mix: the dry input keeps passing while the echoes slow to a stop.
            if (m_tapeEngaged) {
                float wetFrame[kMaxChannels] = {0.0f, 0.0f};
                for (int ch = 0; ch < m_numChannels; ++ch) {
                    wetFrame[ch] = output[index + static_cast<std::size_t>(ch)];
                }
                applyTapeStop(wetFrame, tapePressed, frameMs);
                for (int ch = 0; ch < m_numChannels; ++ch) {
                    output[index + static_cast<std::size_t>(ch)] = wetFrame[ch];
                }
            }
            // Echo rhythm gate (16.1): gates the pair's wet return after the tilt and the
            // tape stop, before the dry/wet mix. The ramp keeps a step edge from clicking,
            // and with the gate off the branch is skipped so the default render is unchanged.
            if (echoGateClosed || m_echoGateGain < 1.0f) {
                const float gateTarget = echoGateClosed ? 0.0f : 1.0f;
                if (m_echoGateGain != gateTarget) {
                    const float gateStep =
                        echoGateClosed ? -m_echoGateRampStep : m_echoGateRampStep;
                    m_echoGateGain = std::clamp(m_echoGateGain + gateStep, 0.0f, 1.0f);
                }
                if (m_echoGateGain <= 0.0f) {
                    for (int ch = 0; ch < m_numChannels; ++ch) {
                        output[index + static_cast<std::size_t>(ch)] = 0.0f;
                    }
                } else if (m_echoGateGain < 1.0f) {
                    for (int ch = 0; ch < m_numChannels; ++ch) {
                        output[index + static_cast<std::size_t>(ch)] *= m_echoGateGain;
                    }
                }
            }
            const float mix = m_smoothers[slotMix].next();
            if (mix >= 1.0f) {
                continue;
            }
            for (int ch = 0; ch < m_numChannels; ++ch) {
                const std::size_t at = index + static_cast<std::size_t>(ch);
                const float dry = m_dryBuffer[at];
                output[at] = (mix <= 0.0f) ? dry : dry + (output[at] - dry) * mix;
            }
        }

        // The pair's output trim (6.2) is the level everything leaves at - the two ends and
        // the dry together - so it sits after the dry/wet rather than inside an end's return.
        // The smoother advances every frame whether or not the multiply runs, so a trim that
        // returns to 0 dB lands where the same move at an end's trim would. At 0 dB the
        // multiply is skipped, which keeps an untrimmed patch bit-identical.
        for (int offset = 0; offset < frames; ++offset) {
            const float outputTrim = endTrimGain(m_smoothers[slotOutputTrim].next());
            if (outputTrim == 1.0f) {
                continue;
            }
            const std::size_t at =
                sampleOffset + static_cast<std::size_t>(offset) * m_numChannels;
            for (int ch = 0; ch < m_numChannels; ++ch) {
                output[at + static_cast<std::size_t>(ch)] *= outputTrim;
            }
        }
        if (echoGateOn && !m_hasTransport) {
            m_echoGatePhase += static_cast<double>(frames);
            while (m_echoGatePhase >= echoGateStepSamples) {
                m_echoGatePhase -= echoGateStepSamples;
                m_echoGateStep =
                    (m_echoGateStep + 1) % static_cast<int>(kEchoGateStepCount);
            }
        }
    }

    const int samples = numFrames * m_numChannels;
    for (int i = 0; i < samples; ++i) {
        output[i] = sanitize(output[i]);
    }

    m_processedFrames += static_cast<std::uint64_t>(numFrames);
}

void CoreEngine::reset() {
    // State lives in the set's modules; an absent one was never called, so it has nothing to
    // clear. Every member is non-null whatever the set - prepare() keeps one object per module,
    // replacing only the ones a set leaves out - so no null check is owed here.
    if (hasModule(ModuleType::DelayA)) {
        m_delayA->reset();
        m_swingA->reset();
    }
    if (hasModule(ModuleType::DelayB)) {
        m_delayB->reset();
        m_swingB->reset();
    }
    m_swingLongPhase[0] = true;
    m_swingLongPhase[1] = true;
    m_swingElapsedMs[0] = 0.0;
    m_swingElapsedMs[1] = 0.0;
    if (hasModule(ModuleType::TapDelay)) {
        m_tapDelay->reset();
    }
    // The diffuser is always prepared, so it is always cleared: a reset must not replay a smear
    // from before it.
    m_diffuser->reset();
    for (auto& shifter : m_loopPitch) {
        shifter->reset();
    }
    m_loopPitchBlend[0] = 0.0f;
    m_loopPitchBlend[1] = 0.0f;
    resetTapeStop();
    m_echoGateActive = false;
    m_echoGateStep = 0;
    m_echoGatePhase = 0.0;
    m_echoGateGain = 1.0f;
    m_wobblePhase1 = 0.0;
    m_wobblePhase2 = 0.0;
    if (hasModule(ModuleType::Lfo)) {
        m_lfo->reset();
        m_lfo2->reset();
    }
    if (hasModule(ModuleType::Filter)) {
        m_filter->reset();
    }
    if (hasModule(ModuleType::Reverb)) {
        m_reverb->reset();
    }
    if (hasModule(ModuleType::Pitch)) {
        m_pitch->reset();
    }
    m_reverbWasActive = false;
    std::fill(m_modBuffer.begin(), m_modBuffer.end(), 0.0f);
    std::fill(m_modBuffer2.begin(), m_modBuffer2.end(), 0.0f);
    m_lfoValue = 0.0f;
    m_lfo2Value = 0.0f;
    for (int ch = 0; ch < kMaxChannels; ++ch) {
        m_toneStateA[ch] = 0.0f;
        m_toneStateB[ch] = 0.0f;
        m_tiltState[ch] = 0.0f;
    }
    m_envelope = 0.0f;
    m_duckEnvelope = 0.0f;
    m_duckKeyEnvelope = 0.0f;

    // State was cleared, so there is nothing to glide from: parameters resume
    // at their current targets.
    snapParameters();
}

void CoreEngine::release() {
    // A released engine owns no buffers (CoreEngine.h). Each module is replaced the way
    // dropModule() replaces one a set leaves out, which frees its lines, and prepare()
    // reallocates every module it uses before marking the engine prepared again.
    dropModule(m_delayA);
    dropModule(m_delayB);
    dropModule(m_swingA);
    dropModule(m_swingB);
    dropModule(m_tapeStop);
    dropModule(m_tapDelay);
    dropModule(m_lfo);
    dropModule(m_lfo2);
    dropModule(m_filter);
    dropModule(m_reverb);
    dropModule(m_pitch);
    dropModule(m_diffuser);
    dropModule(m_loopPitch[0]);
    dropModule(m_loopPitch[1]);
    // swap with an empty vector returns the capacity, which clear() does not.
    std::vector<float>().swap(m_modBuffer);
    std::vector<float>().swap(m_modBuffer2);
    std::vector<float>().swap(m_dryBuffer);
    std::vector<float>().swap(m_duckGain);
    std::vector<float>().swap(m_muteGain);
    m_latencySamples.store(0, std::memory_order_release);
    m_envelope = 0.0f;
    m_duckEnvelope = 0.0f;
    m_duckKeyEnvelope = 0.0f;
    m_lfoValue = 0.0f;
    m_lfo2Value = 0.0f;
    m_reverbWasActive = false;
    m_echoGateActive = false;
    m_echoGateStep = 0;
    m_echoGatePhase = 0.0;
    m_echoGateGain = 1.0f;
    m_tapeEngaged = false;
    m_tapeRestoring = false;
    m_reverseBlockIndex[0] = 0;
    m_reverseBlockIndex[1] = 0;
    m_reverseBlockLength[0] = 0;
    m_reverseBlockLength[1] = 0;
    for (int ch = 0; ch < kMaxChannels; ++ch) {
        m_toneStateA[ch] = 0.0f;
        m_toneStateB[ch] = 0.0f;
        m_tiltState[ch] = 0.0f;
    }
    m_isPrepared = false;
    m_processedFrames = 0;
}

bool CoreEngine::setParameter(ParameterId id, float value) {
    const ParameterInfo* info = getParameterInfo(id);
    if (info == nullptr) {
        return false;
    }

    m_parameterTargets[slot(id)].store(clampParameterValue(id, value),
                                       std::memory_order_release);

    // |self| + |cross| must stay below the loop ceiling, so changing any of the
    // three feedback parameters re-derives the stored cross gain.
    if (id == ParameterId::FeedbackA || id == ParameterId::FeedbackB ||
        id == ParameterId::CrossFeedback) {
        applyFeedbackLimit();
    }
    return true;
}

float CoreEngine::getParameter(ParameterId id) const {
    if (getParameterInfo(id) == nullptr) {
        return 0.0f;
    }
    return m_parameterTargets[slot(id)].load(std::memory_order_acquire);
}

std::size_t CoreEngine::getReverbBufferBytes() const {
    return hasModule(ModuleType::Reverb) ? m_reverb->getBufferBytes() : 0;
}

std::size_t CoreEngine::getPitchBufferBytes() const {
    return hasModule(ModuleType::Pitch) ? m_pitch->getBufferBytes() : 0;
}

std::size_t CoreEngine::getDiffusionBufferBytes() const {
    return m_diffuser->getBufferBytes();
}

std::size_t CoreEngine::getLoopPitchBufferBytes() const {
    return m_loopPitch[0]->getBufferBytes() + m_loopPitch[1]->getBufferBytes();
}

void CoreEngine::setDiffusionTable(DiffusionTable table) {
    m_diffusionTable = table;
}

void CoreEngine::refreshPreparedLatency() {
    const bool hasPitch = hasModule(ModuleType::Pitch);
    if (hasPitch) {
        // The module's own figure follows its level, which the configuration just wrote.
        m_pitch->setLevel(getParameter(ParameterId::PitchLevel));
    }
    m_latencySamples.store(hasPitch ? m_pitch->getLatencySamples() : 0,
                           std::memory_order_release);
}

int CoreEngine::getLatencySamples() const {
    return m_latencySamples.load(std::memory_order_acquire);
}

float CoreEngine::getSmoothedParameter(ParameterId id) const {
    if (getParameterInfo(id) == nullptr) {
        return 0.0f;
    }
    return m_smoothers[slot(id)].getCurrent();
}

float CoreEngine::randomLevelAt(std::uint64_t step) {
    return Randomizer::levelAt(step, kDefaultRandomSeed);
}

float CoreEngine::morphDurationMs() const {
    const float durationMs = getParameter(ParameterId::MorphDurationMs);
    const float beats = getParameter(ParameterId::MorphDurationBeats);
    const float bpm = getParameter(ParameterId::TapTempoBpm);
    if (beats <= 0.0f || bpm <= 0.0f) {
        return durationMs;
    }
    // A quarter note is 60000 / the tempo, so a beat length is that many of them.
    return beats * 60000.0f / bpm;
}

void CoreEngine::setTransport(double ppqPosition, bool playing) {
    m_transportPpq = std::isfinite(ppqPosition) ? ppqPosition : 0.0;
    m_transportPlaying = playing;
    m_hasTransport = true;
}

void CoreEngine::clearTransport() {
    m_hasTransport = false;
    m_transportPlaying = false;
    m_transportPpq = 0.0;
}

bool CoreEngine::setMatrixCell(std::uint32_t source, std::uint32_t destination, int percent) {
    if (source >= kMatrixSourceCount || destination < 1 ||
        destination > kMatrixDestinationCount) {
        return false;
    }
    const int clamped = std::clamp(percent, -kMatrixWeightMax, kMatrixWeightMax);
    m_matrixCells[MatrixGrid::index(source, destination)].store(
        static_cast<std::int8_t>(clamped), std::memory_order_release);
    return true;
}

void CoreEngine::clearMatrixCells() {
    for (auto& cell : m_matrixCells) {
        cell.store(0, std::memory_order_release);
    }
}

int CoreEngine::getMatrixCell(std::uint32_t source, std::uint32_t destination) const {
    if (source >= kMatrixSourceCount || destination < 1 ||
        destination > kMatrixDestinationCount) {
        return 0;
    }
    return m_matrixCells[MatrixGrid::index(source, destination)].load(
        std::memory_order_acquire);
}

void CoreEngine::followEnvelope(float sample) {
    // One-pole peak follower: rises quickly, falls slowly, never below zero.
    const float level = std::fabs(sample);
    const float coefficient = level > m_envelope ? m_envelopeAttack : m_envelopeRelease;
    m_envelope += (level - m_envelope) * coefficient;
}

void CoreEngine::applyFeedbackLimit() {
    const float selfA = getParameter(ParameterId::FeedbackA);
    const float selfB = getParameter(ParameterId::FeedbackB);
    const float cross = getParameter(ParameterId::CrossFeedback);
    m_parameterTargets[slot(ParameterId::CrossFeedback)].store(
        limitCrossGain(selfA, selfB, cross), std::memory_order_release);
}

void CoreEngine::setDelayTimeA(float ms) {
    setParameter(ParameterId::DelayTimeAMs, ms);
}

void CoreEngine::setDelayTimeB(float ms) {
    setParameter(ParameterId::DelayTimeBMs, ms);
}

float CoreEngine::getDelayTimeA() const {
    return getParameter(ParameterId::DelayTimeAMs);
}

float CoreEngine::getDelayTimeB() const {
    return getParameter(ParameterId::DelayTimeBMs);
}

void CoreEngine::setFeedbackA(float gain) {
    setParameter(ParameterId::FeedbackA, gain);
}

void CoreEngine::setFeedbackB(float gain) {
    setParameter(ParameterId::FeedbackB, gain);
}

void CoreEngine::setCrossFeedback(float gain) {
    setParameter(ParameterId::CrossFeedback, gain);
}

float CoreEngine::getFeedbackA() const {
    return getParameter(ParameterId::FeedbackA);
}

float CoreEngine::getFeedbackB() const {
    return getParameter(ParameterId::FeedbackB);
}

float CoreEngine::getCrossFeedback() const {
    return getParameter(ParameterId::CrossFeedback);
}

void CoreEngine::setLFOFrequency(float freq) {
    setParameter(ParameterId::LfoFrequencyHz, freq);
}

float CoreEngine::getLFOFrequency() const {
    return getParameter(ParameterId::LfoFrequencyHz);
}

void CoreEngine::setModulationDepth(float ms) {
    setParameter(ParameterId::LfoDepthMs, ms);
}

float CoreEngine::getModulationDepth() const {
    return getParameter(ParameterId::LfoDepthMs);
}

void CoreEngine::setFilterCutoff(float freq) {
    setParameter(ParameterId::FilterCutoffHz, freq);
}

float CoreEngine::getFilterCutoff() const {
    return getParameter(ParameterId::FilterCutoffHz);
}

void CoreEngine::setMorphPosition(float pos) {
    setParameter(ParameterId::MorphPosition, pos);
}

float CoreEngine::getMorphPosition() const {
    return getParameter(ParameterId::MorphPosition);
}

void CoreEngine::setMorphCurve(float curve) {
    setParameter(ParameterId::MorphCurve, curve);
}

float CoreEngine::getMorphCurve() const {
    return getParameter(ParameterId::MorphCurve);
}

} // namespace MorphFX
