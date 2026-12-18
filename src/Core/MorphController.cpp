#include "MorphController.h"

#include "CoreEngine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace MorphFX {

namespace {

constexpr float kCurveMin = 0.0f;
constexpr float kCurveMax = 1.0f;
constexpr float kCurveLinear = 0.5f;
// Exponent spread at the ends of the curve control: 4 at 0 and at 1.
constexpr float kCurveExponentSpread = 6.0f;
// The Smooth family's exponent at the middle of the control and at its ends. The middle is a
// real S rather than a straight line, because choosing the family has to change the shape by
// itself; the ends keep the strength the power law reaches there.
constexpr float kSmoothMinExponent = 2.0f;
constexpr float kSmoothMaxExponent = 1.0f + kCurveLinear * kCurveExponentSpread;

} // namespace

float applyMorphCurve(float t, float curve) {
    const float position = std::clamp(t, 0.0f, 1.0f);
    // Endpoints are exact regardless of curve or rounding.
    if (position <= 0.0f || position >= 1.0f) {
        return position;
    }
    const float shape = std::clamp(curve, kCurveMin, kCurveMax);
    if (shape == kCurveLinear) {
        return position;
    }
    if (shape < kCurveLinear) {
        const float exponent = 1.0f + (kCurveLinear - shape) * kCurveExponentSpread;
        return std::pow(position, exponent);
    }
    const float exponent = 1.0f + (shape - kCurveLinear) * kCurveExponentSpread;
    return 1.0f - std::pow(1.0f - position, exponent);
}

MorphCurveFamily morphCurveFamilyFromValue(float value) {
    if (!std::isfinite(value)) {
        return MorphCurveFamily::Power;
    }
    // Rounded rather than truncated, so a value halfway to the S reads as the S, then clamped
    // into the enum: an out-of-range value is the nearest family, not a silent wrap, and the
    // bound comes from the enum so a third family only has to be added there.
    const int index = static_cast<int>(std::lround(value));
    const int last = static_cast<int>(MorphCurveFamily::Count) - 1;
    return static_cast<MorphCurveFamily>(std::clamp(index, 0, last));
}

namespace {

/// One endpoint of a pair glide: `to`, with every value that takes part in the morph moved
/// `amount` of the way from `from`. A parameter the engine does not interpolate keeps the
/// destination's value, and the matrix travels like the values beside it.
MorphConfiguration blendedConfig(const MorphConfiguration& from, const MorphConfiguration& to,
                                 float amount) {
    MorphConfiguration blended = to;
    for (std::uint32_t i = 0; i < kParameterCount; ++i) {
        const ParameterId id = static_cast<ParameterId>(i);
        const ParameterInfo* info = getParameterInfo(id);
        if (info == nullptr || info->interpolation == InterpolationPolicy::None) {
            continue;
        }
        blended.values[i] = interpolateParameter(id, from.values[i], to.values[i], amount);
    }
    blended.matrix = interpolateMatrices(from.matrix, to.matrix, amount);
    return blended;
}

/// One step of the pattern, clamped: the table already bounds it, and the clamp keeps a
/// malformed engine value from putting Position outside the axis.
float sequencerStepValue(CoreEngine& engine, int index) {
    const std::uint32_t id = static_cast<std::uint32_t>(ParameterId::SequencerStep1) +
                             static_cast<std::uint32_t>(index);
    return std::clamp(engine.getParameter(static_cast<ParameterId>(id)), 0.0f, 1.0f);
}

} // namespace

float applyMorphCurve(float t, float curve, MorphCurveFamily family) {
    if (family != MorphCurveFamily::Smooth) {
        return applyMorphCurve(t, curve);
    }

    const float position = std::clamp(t, 0.0f, 1.0f);
    // Endpoints are exact regardless of curve or rounding, as in the power law.
    if (position <= 0.0f || position >= 1.0f) {
        return position;
    }
    // The control still means "how hard the curve bends", but this family never passes through
    // the straight line: the default 0.5 is already an S, or the chooser would do nothing until
    // the curve was moved as well. A linear ramp is the power family at 0.5.
    const float strength = std::clamp(curve, kCurveMin, kCurveMax);
    const float bend = std::fabs(strength - kCurveLinear) / kCurveLinear; // 0 at 0.5, 1 at the ends
    const float exponent = kSmoothMinExponent + (kSmoothMaxExponent - kSmoothMinExponent) * bend;
    // A symmetric slow-fast-slow curve: f(t) + f(1 - t) = 1 for every strength, and the slope
    // is zero at both ends rather than at one, which is the shape a power law cannot make.
    const float rising = std::pow(position, exponent);
    const float falling = std::pow(1.0f - position, exponent);
    return rising / (rising + falling);
}

void MorphController::lockPublished() const {
    while (m_publishFlag.test_and_set(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
}

void MorphController::unlockPublished(bool publish) const {
    if (publish) {
        m_publishedGeneration.fetch_add(1, std::memory_order_release);
    }
    m_publishFlag.clear(std::memory_order_release);
}

void MorphController::setConfigA(const MorphConfiguration& config) {
    lockPublished();
    m_configA = config;
    m_publishedConfigA = config;
    m_publishedConfigB = m_configB;
    m_publishedTopologyA = m_topologyA;
    m_publishedTopologyB = m_topologyB;
    unlockPublished(true);
}

void MorphController::setConfigB(const MorphConfiguration& config) {
    lockPublished();
    m_configB = config;
    m_publishedConfigA = m_configA;
    m_publishedConfigB = config;
    m_publishedTopologyA = m_topologyA;
    m_publishedTopologyB = m_topologyB;
    unlockPublished(true);
}

void MorphController::setTopologyA(const GraphTopology& topology) {
    lockPublished();
    m_topologyA = topology;
    m_publishedConfigA = m_configA;
    m_publishedConfigB = m_configB;
    m_publishedTopologyA = topology;
    m_publishedTopologyB = m_topologyB;
    unlockPublished(true);
}

void MorphController::setTopologyB(const GraphTopology& topology) {
    lockPublished();
    m_topologyB = topology;
    m_publishedConfigA = m_configA;
    m_publishedConfigB = m_configB;
    m_publishedTopologyA = m_topologyA;
    m_publishedTopologyB = topology;
    unlockPublished(true);
}

void MorphController::adoptPublishedState() {
    m_audioThreadHash.store(std::hash<std::thread::id>{}(std::this_thread::get_id()),
                            std::memory_order_relaxed);
    if (m_publishedGeneration.load(std::memory_order_acquire) == m_adoptedGeneration) {
        return;
    }
    // The message thread is publishing: keep the last adopted copy and try next block.
    if (m_publishFlag.test_and_set(std::memory_order_acquire)) {
        return;
    }
    const std::uint64_t generation = m_publishedGeneration.load(std::memory_order_relaxed);
    if (generation != m_adoptedGeneration) {
        m_audioConfigA = m_publishedConfigA;
        m_audioConfigB = m_publishedConfigB;
        m_audioTopologyA = m_publishedTopologyA;
        m_audioTopologyB = m_publishedTopologyB;
        if (m_publishedGestureSerial.load(std::memory_order_relaxed) != m_audioGestureSerial) {
            m_gesturePointCount = 0;
            m_gestureSpanSamples = 0.0;
            m_gestureRecording = false;
            m_gesturePlaying = false;
            m_gesturePlayed = 0.0;
            if (m_publishedGestureCount >= 2 && m_publishedGestureSpan > 0.0) {
                m_gesturePointCount = std::min(m_publishedGestureCount, kGesturePointCount);
                m_gestureSpanSamples = m_publishedGestureSpan;
                for (int i = 0; i < m_gesturePointCount; ++i) {
                    (*m_gesturePositions)[static_cast<std::size_t>(i)] =
                        std::clamp((*m_publishedPositions)[static_cast<std::size_t>(i)], 0.0f,
                                   1.0f);
                    (*m_gestureOffsets)[static_cast<std::size_t>(i)] =
                        (*m_publishedOffsets)[static_cast<std::size_t>(i)];
                }
            }
            m_audioGestureSerial = m_publishedGestureSerial.load(std::memory_order_relaxed);
            m_gestureSnapshotDirty = true;
        }
        m_adoptedGeneration = generation;
    }
    unlockPublished(false);
    publishGestureSnapshot();
}

void MorphController::apply(CoreEngine& engine) {
    publish(engine);
}

void MorphController::publish(CoreEngine& engine) {
    const bool audio = isAudioThread();
    if (audio) {
        adoptPublishedState();
    }
    const float curve = engine.getParameter(ParameterId::MorphCurve);
    const MorphCurveFamily family = morphCurveFamilyFromValue(
        engine.getParameter(ParameterId::MorphCurveType));
    // What sounds is the previewed end while one is held, and the pair's position otherwise:
    // the preview is published, never written back, so releasing it needs no memory.
    const float sounding = soundingPosition();
    const float shaped = applyMorphCurve(sounding, curve, family);

    // A pair glide moves the endpoints themselves: what they play travels from the pair that
    // was sounding to the one now held, and Position is still what selects between them. With
    // no glide the pair is published as it stands, so neither configuration is copied. A
    // message-thread publish reads the message configurations and does not read the glide's
    // audio-thread state.
    std::optional<MorphConfiguration> glidedA;
    std::optional<MorphConfiguration> glidedB;
    if (audio && m_pairGliding) {
        const float amount = applyMorphCurve(m_pairProgress, curve, family);
        glidedA = blendedConfig(m_glideFromA, m_audioConfigA, amount);
        glidedB = blendedConfig(m_glideFromB, m_audioConfigB, amount);
    }
    const MorphConfiguration& glideA =
        glidedA ? *glidedA : (audio ? m_audioConfigA : m_configA);
    const MorphConfiguration& glideB =
        glidedB ? *glidedB : (audio ? m_audioConfigB : m_configB);

    for (std::uint32_t i = 0; i < kParameterCount; ++i) {
        const ParameterId id = static_cast<ParameterId>(i);
        const ParameterInfo* info = getParameterInfo(id);
        if (info == nullptr || info->interpolation == InterpolationPolicy::None) {
            continue;
        }
        engine.setParameter(
            id, interpolateParameter(id, glideA.values[i], glideB.values[i], shaped));
    }

    // The matrix travels the same way as the parameters: each cell's weight is interpolated
    // from the two ends, so a cell that exists only at B fades in over the transition rather
    // than switching on. Every cell is written, zeros included, which is what clears one the
    // morph has moved away from.
    const MatrixGrid grid = interpolateMatrices(glideA.matrix, glideB.matrix, shaped);
    for (std::uint32_t source = 0; source < kMatrixSourceCount; ++source) {
        for (std::uint32_t destination = 1; destination <= kMatrixDestinationCount;
             ++destination) {
            engine.setMatrixCell(source, destination, grid.get(source, destination));
        }
    }

    // The controller owns the position; it is published so hosts, meters and
    // state save can read where the morph actually is.
    publishPosition(engine);
}

void MorphController::publishPosition(CoreEngine& engine) {
    // Recording what we wrote is what makes the next external write detectable.
    const float sounding = soundingPosition();
    engine.setParameter(ParameterId::MorphPosition, sounding);
    m_publishedPosition.store(sounding, std::memory_order_relaxed);
}

void MorphController::setPreviewPosition(float position) {
    m_previewPosition.store(position < 0.0f ? -1.0f : std::clamp(position, 0.0f, 1.0f),
                            std::memory_order_relaxed);
}

void MorphController::setPosition(CoreEngine& engine, float position) {
    const float clamped = std::clamp(position, 0.0f, 1.0f);
    m_position.store(clamped, std::memory_order_relaxed);
    m_target.store(clamped, std::memory_order_relaxed);
    m_morphing.store(false, std::memory_order_relaxed);
    if (m_driftActive) {
        // A hand or host write while the autopilot runs moves the centre the drift swings
        // around, and starts the swing again from there.
        recentreDrift(clamped);
    }
    apply(engine);
}

void MorphController::morphTo(CoreEngine& engine, float target) {
    const float clamped = std::clamp(target, 0.0f, 1.0f);
    m_target.store(clamped, std::memory_order_relaxed);
    m_morphing.store(clamped != m_position.load(std::memory_order_relaxed),
                     std::memory_order_relaxed);
    apply(engine);
}

void MorphController::morphToA(CoreEngine& engine) {
    morphTo(engine, 0.0f);
}

void MorphController::morphToB(CoreEngine& engine) {
    morphTo(engine, 1.0f);
}

void MorphController::reverse(CoreEngine& engine) {
    // Before a move starts the current position is the reference, so reversing
    // from a settled endpoint heads for the other one.
    const float position = m_position.load(std::memory_order_relaxed);
    const float reference =
        m_morphing.load(std::memory_order_relaxed) ? m_target.load(std::memory_order_relaxed)
                                                   : position;
    const float target = (reference >= 0.5f) ? 0.0f : 1.0f;
    m_target.store(target, std::memory_order_relaxed);
    m_morphing.store(target != position, std::memory_order_relaxed);
    apply(engine);
}

void MorphController::beginPairGlide(CoreEngine& engine) {
    adoptPublishedState();
    if (m_pairGliding) {
        // A glide already under way: what is publishing now is the source of the new one, so
        // the destination change is continuous rather than a step back to the pair it left.
        const float curve = engine.getParameter(ParameterId::MorphCurve);
        const MorphCurveFamily family =
            morphCurveFamilyFromValue(engine.getParameter(ParameterId::MorphCurveType));
        const float amount = applyMorphCurve(m_pairProgress, curve, family);
        m_glideFromA = blendedConfig(m_glideFromA, m_audioConfigA, amount);
        m_glideFromB = blendedConfig(m_glideFromB, m_audioConfigB, amount);
    } else {
        m_glideFromA = m_audioConfigA;
        m_glideFromB = m_audioConfigB;
    }
    m_pairProgress = 0.0f;
    m_pairGliding = true;
}

void MorphController::cancelPairGlide() {
    m_pairGliding = false;
    m_pairProgress = 1.0f;
}

bool MorphController::advanceSequencer(CoreEngine& engine, int frames) {
    if (engine.getParameter(ParameterId::SequencerOn) < 0.5f) {
        // Off leaves Position on the step it reached. The parameter still holds that value on
        // the block after the block that wrote it back, so nothing looks like a host write.
        m_sequenced = false;
        return false;
    }

    const double sampleRate = static_cast<double>(std::max(engine.getSampleRate(), 1));
    const double bpm = static_cast<double>(engine.getParameter(ParameterId::TapTempoBpm));
    const double beats =
        std::max(static_cast<double>(engine.getParameter(ParameterId::SequencerLengthBeats)),
                 1.0e-6);
    // The shared pattern law sets one step's length and the transport's step/phase, so the
    // sequencer and the echo rhythm gate stay on the same grid.
    const double stepSamples = patternStepSamples(bpm, beats, sampleRate);

    if (engine.hasTransport()) {
        // The transport's timeline is the clock: playback that starts at the top sounds Step 1,
        // a locate sounds the step its position holds, and a stopped transport holds that
        // position. The phase within that step is kept, so a source that stops reporting a
        // position resumes the fallback clock where the timeline had got to.
        m_sequenced = true;
        m_sequencedStep = patternTransportStep(
            engine.getTransportPpq(), beats, stepSamples,
            static_cast<int>(kSequencerStepCount), m_sequencePhase);
    } else if (!m_sequenced) {
        // No playhead to follow: arming starts the pattern at its first step, with no phase,
        // so the first step is heard at once rather than after a rest of unknown length.
        m_sequenced = true;
        m_sequencedStep = 0;
        m_sequencePhase = 0.0;
    } else if (frames > 0) {
        m_sequencePhase += static_cast<double>(frames);
        while (m_sequencePhase >= stepSamples) {
            m_sequencePhase -= stepSamples;
            m_sequencedStep =
                (m_sequencedStep + 1) % static_cast<int>(kSequencerStepCount);
        }
    }

    const float step = sequencerStepValue(engine, m_sequencedStep);
    // While the pattern runs it owns Position: a host or hand write is replaced in the same
    // block instead of sounding until the next boundary.
    if (m_position.load(std::memory_order_relaxed) != step) {
        m_position.store(step, std::memory_order_relaxed);
        m_target.store(step, std::memory_order_relaxed);
        m_morphing.store(false, std::memory_order_relaxed);
    }
    return true;
}

float MorphController::gesturePositionAt(double samples) const {
    if (m_gesturePointCount <= 0) {
        return m_position.load(std::memory_order_relaxed);
    }
    if (samples <= 0.0) {
        return (*m_gesturePositions)[0];
    }
    if (samples >= m_gestureSpanSamples) {
        return (*m_gesturePositions)[static_cast<std::size_t>(m_gesturePointCount - 1)];
    }
    // The offsets only grow, so the segment that holds `samples` is found by walking forward
    // from the last point the sweep reached; a sweep has one pass, so the walk is short.
    std::size_t next = 1;
    while (next < static_cast<std::size_t>(m_gesturePointCount) &&
           (*m_gestureOffsets)[next] < samples) {
        ++next;
    }
    if (next >= static_cast<std::size_t>(m_gesturePointCount)) {
        return (*m_gesturePositions)[static_cast<std::size_t>(m_gesturePointCount - 1)];
    }
    const double before = (*m_gestureOffsets)[next - 1];
    const double after = (*m_gestureOffsets)[next];
    const double span = after - before;
    const float from = (*m_gesturePositions)[next - 1];
    const float to = (*m_gesturePositions)[next];
    if (span <= 0.0) {
        return to;
    }
    const float amount = static_cast<float>((samples - before) / span);
    return from + (to - from) * std::clamp(amount, 0.0f, 1.0f);
}

void MorphController::setGesture(int count, double spanSamples, const float* positions,
                                 const double* offsets) {
    lockPublished();
    m_publishedGestureCount = 0;
    m_publishedGestureSpan = 0.0;
    if (count >= 2 && spanSamples > 0.0 && positions != nullptr && offsets != nullptr) {
        m_publishedGestureCount = std::min(count, kGesturePointCount);
        m_publishedGestureSpan = spanSamples;
        for (int i = 0; i < m_publishedGestureCount; ++i) {
            (*m_publishedPositions)[static_cast<std::size_t>(i)] =
                std::clamp(positions[i], 0.0f, 1.0f);
            (*m_publishedOffsets)[static_cast<std::size_t>(i)] = offsets[i];
        }
    }
    m_pendingCount.store(m_publishedGestureCount, std::memory_order_relaxed);
    m_pendingSpan.store(m_publishedGestureSpan, std::memory_order_relaxed);
    m_publishedGestureSerial.fetch_add(1, std::memory_order_release);
    unlockPublished(true);
}

void MorphController::rescaleGesture(double factor) {
    if (!(factor > 0.0) || !std::isfinite(factor)) {
        return;
    }
    lockPublished();
    if (m_publishedGestureCount >= 2) {
        m_publishedGestureSpan *= factor;
        for (int i = 0; i < m_publishedGestureCount; ++i) {
            (*m_publishedOffsets)[static_cast<std::size_t>(i)] *= factor;
        }
        m_pendingSpan.store(m_publishedGestureSpan, std::memory_order_relaxed);
        m_publishedGestureSerial.fetch_add(1, std::memory_order_release);
    }
    unlockPublished(true);
}

int MorphController::getGesturePointCount() const {
    if (m_publishedGestureSerial.load(std::memory_order_acquire) !=
        m_adoptedGestureSerial.load(std::memory_order_acquire)) {
        return m_pendingCount.load(std::memory_order_relaxed);
    }
    return m_snapshotCount.load(std::memory_order_relaxed);
}

double MorphController::getGestureSpanSamples() const {
    if (m_publishedGestureSerial.load(std::memory_order_acquire) !=
        m_adoptedGestureSerial.load(std::memory_order_acquire)) {
        return m_pendingSpan.load(std::memory_order_relaxed);
    }
    return m_snapshotSpan.load(std::memory_order_relaxed);
}

void MorphController::copyGesture(int& count, double& spanSamples, float* positions,
                                  double* offsets) const {
    count = 0;
    spanSamples = 0.0;
    if (m_publishedGestureSerial.load(std::memory_order_acquire) !=
        m_adoptedGestureSerial.load(std::memory_order_acquire)) {
        lockPublished();
        count = m_publishedGestureCount;
        spanSamples = m_publishedGestureSpan;
        for (int i = 0; i < count; ++i) {
            if (positions != nullptr) {
                positions[i] = (*m_publishedPositions)[static_cast<std::size_t>(i)];
            }
            if (offsets != nullptr) {
                offsets[i] = (*m_publishedOffsets)[static_cast<std::size_t>(i)];
            }
        }
        unlockPublished(false);
        return;
    }
    while (m_snapshotFlag.test_and_set(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    count = m_snapshotCount.load(std::memory_order_relaxed);
    spanSamples = m_snapshotSpan.load(std::memory_order_relaxed);
    for (int i = 0; i < count; ++i) {
        if (positions != nullptr) {
            positions[i] = (*m_snapshotPositions)[static_cast<std::size_t>(i)];
        }
        if (offsets != nullptr) {
            offsets[i] = (*m_snapshotOffsets)[static_cast<std::size_t>(i)];
        }
    }
    m_snapshotFlag.clear(std::memory_order_release);
}

void MorphController::publishGestureSnapshot() {
    if (!m_gestureSnapshotDirty) {
        return;
    }
    if (m_snapshotFlag.test_and_set(std::memory_order_acquire)) {
        return;
    }
    m_snapshotCount.store(m_gesturePointCount, std::memory_order_relaxed);
    m_snapshotSpan.store(m_gestureSpanSamples, std::memory_order_relaxed);
    for (int i = 0; i < m_gesturePointCount; ++i) {
        (*m_snapshotPositions)[static_cast<std::size_t>(i)] =
            (*m_gesturePositions)[static_cast<std::size_t>(i)];
        (*m_snapshotOffsets)[static_cast<std::size_t>(i)] =
            (*m_gestureOffsets)[static_cast<std::size_t>(i)];
    }
    m_gestureSnapshotDirty = false;
    m_adoptedGestureSerial.store(m_audioGestureSerial, std::memory_order_release);
    m_snapshotFlag.clear(std::memory_order_release);
}

bool MorphController::advanceGesture(CoreEngine& engine, int frames) {
    const bool recordArmed = engine.getParameter(ParameterId::GestureRecord) >= 0.5f;
    const bool playArmed = engine.getParameter(ParameterId::GesturePlay) >= 0.5f;

    if (recordArmed && !m_gestureRecordArmed) {
        // A fresh capture: the old sweep goes, and a replay stops, so one gesture is what the
        // controller holds. The first point is where the hand starts from.
        m_gesturePointCount = 1;
        (*m_gesturePositions)[0] = m_position.load(std::memory_order_relaxed);
        (*m_gestureOffsets)[0] = 0.0;
        m_gestureSpanSamples = 0.0;
        m_gestureRecording = true;
        m_gesturePlaying = false;
        m_gesturePlayed = 0.0;
        m_gestureSnapshotDirty = true;
    } else if (!recordArmed) {
        m_gestureRecording = false;
    }
    m_gestureRecordArmed = recordArmed;

    if (m_gestureRecording && frames > 0) {
        // One point per block, taken at the block's end: what a replay has to reproduce is the
        // sweep, and the span it took is what sets the tempo it plays back at.
        m_gestureSpanSamples += static_cast<double>(frames);
        if (m_gesturePointCount < kGesturePointCount) {
            (*m_gesturePositions)[static_cast<std::size_t>(m_gesturePointCount)] =
                m_position.load(std::memory_order_relaxed);
            (*m_gestureOffsets)[static_cast<std::size_t>(m_gesturePointCount)] =
                m_gestureSpanSamples;
            ++m_gesturePointCount;
        }
        m_gestureSnapshotDirty = true;
    }

    const bool playEdge = playArmed && !m_gesturePlayArmed;
    m_gesturePlayArmed = playArmed;
    if (playEdge && !m_gestureRecording && m_gesturePointCount >= 2) {
        m_gesturePlaying = true;
        m_gesturePlayed = 0.0;
    }

    if (!m_gesturePlaying) {
        publishGestureSnapshot();
        return m_gestureRecording;
    }

    // The sweep owns Position while it runs, like the sequencer: a write that lands between
    // blocks is replaced by the recorded value in the block that follows it.
    const float swept = gesturePositionAt(m_gesturePlayed);
    m_position.store(swept, std::memory_order_relaxed);
    m_target.store(swept, std::memory_order_relaxed);
    m_morphing.store(false, std::memory_order_relaxed);
    m_gesturePlayed += static_cast<double>(std::max(frames, 0));
    if (m_gesturePlayed >= m_gestureSpanSamples) {
        const float last = (*m_gesturePositions)[static_cast<std::size_t>(
            std::max(m_gesturePointCount - 1, 0))];
        m_position.store(last, std::memory_order_relaxed);
        m_target.store(last, std::memory_order_relaxed);
        m_gesturePlaying = false;
    }
    publishGestureSnapshot();
    return true;
}

void MorphController::recentreDrift(float position) {
    m_driftCentre = position;
    m_driftPhase = 0.0;
}

void MorphController::advanceDrift(CoreEngine& engine, int frames, bool positionOwned) {
    if (positionOwned) {
        // The sequencer, gesture or a timed morph owns Position: stop the swing and make the
        // position they leave the centre it resumes around.
        m_driftActive = false;
        recentreDrift(m_position.load(std::memory_order_relaxed));
        return;
    }
    const float depth = std::clamp(engine.getParameter(ParameterId::DriftDepth), 0.0f, 1.0f);
    if (depth <= 0.0f) {
        if (m_driftActive) {
            m_driftActive = false;
            m_driftPhase = 0.0;
            m_position.store(m_driftCentre, std::memory_order_relaxed);
            m_target.store(m_driftCentre, std::memory_order_relaxed);
            m_morphing.store(false, std::memory_order_relaxed);
        }
        return;
    }
    if (!m_driftActive) {
        m_driftActive = true;
        recentreDrift(m_position.load(std::memory_order_relaxed));
    }
    const double sampleRate = static_cast<double>(std::max(engine.getSampleRate(), 1));
    const double speed = static_cast<double>(engine.getParameter(ParameterId::DriftSpeed));
    if (frames > 0 && speed > 0.0) {
        m_driftPhase += static_cast<double>(frames) / sampleRate * speed;
        m_driftPhase -= std::floor(m_driftPhase);
    }
    const double twoPi = 6.28318530717958647692;
    const float offset = 0.5f * depth * static_cast<float>(std::sin(twoPi * m_driftPhase));
    const float drifted = std::clamp(m_driftCentre + offset, 0.0f, 1.0f);
    m_position.store(drifted, std::memory_order_relaxed);
    m_target.store(drifted, std::memory_order_relaxed);
}

void MorphController::advance(CoreEngine& engine, int frames) {
    advancePosition(engine, frames);
    publish(engine);
}

void MorphController::advancePosition(CoreEngine& engine, int frames) {
    adoptPublishedState();
    // A target that no longer matches what we published was written by someone
    // else. Adopt it as the manual position instead of overwriting it, and stop
    // any timed move: the external control is now driving.
    const float requested = engine.getParameter(ParameterId::MorphPosition);
    if (requested != m_publishedPosition.load(std::memory_order_relaxed)) {
        const float clamped = std::clamp(requested, 0.0f, 1.0f);
        m_position.store(clamped, std::memory_order_relaxed);
        m_target.store(clamped, std::memory_order_relaxed);
        m_morphing.store(false, std::memory_order_relaxed);
        if (m_driftActive) {
            recentreDrift(clamped);
        }
    }

    // The sequencer runs after the adoption, so a write that lands while it is on is replaced
    // by the current step in the block that would otherwise sound it (3.3). The gesture runs
    // after the sequencer, so a sweep a player records wins over a pattern that is playing.
    // The drift runs after both and pauses while either, or a timed morph, owns Position.
    const bool sequenced = advanceSequencer(engine, frames);
    const bool gestured = advanceGesture(engine, frames);
    advanceDrift(engine, frames,
                 sequenced || gestured || m_morphing.load(std::memory_order_relaxed));

    if (frames > 0 && (m_morphing.load(std::memory_order_relaxed) || m_pairGliding)) {
        const double sampleRate = static_cast<double>(std::max(engine.getSampleRate(), 1));
        // Milliseconds, or the beat length at the tempo in force (2.3). Resolved every block,
        // so a host's tempo change carries a move that is already under way.
        const double durationSamples =
            std::max(1.0, static_cast<double>(engine.morphDurationMs()) * 0.001 * sampleRate);
        const float step = static_cast<float>(static_cast<double>(frames) / durationSamples);

        if (m_morphing.load(std::memory_order_relaxed)) {
            const float position = m_position.load(std::memory_order_relaxed);
            const float target = m_target.load(std::memory_order_relaxed);
            const float remaining = target - position;
            if (std::fabs(remaining) <= step) {
                m_position.store(target, std::memory_order_relaxed);
                m_morphing.store(false, std::memory_order_relaxed);
            } else {
                m_position.store(std::clamp(position + ((remaining > 0.0f) ? step : -step),
                                            0.0f, 1.0f),
                                 std::memory_order_relaxed);
            }
        }

        // A program glide takes the same Duration and the same per-block resolution.
        if (m_pairGliding) {
            m_pairProgress += step;
            if (m_pairProgress >= 1.0f) {
                m_pairProgress = 1.0f;
                m_pairGliding = false;
            }
        }
    }
}

} // namespace MorphFX
