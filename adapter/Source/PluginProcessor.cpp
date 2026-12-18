#include "PluginProcessor.h"

#include "Randomizer.h"

#include "PluginEditor.h"
#include "PresetSchema.h"

// The handoff JSON, embedded by juce_add_binary_data so a slot can be filled without reading a
// file at run time.
#include "BinaryData.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <functional>
#include <utility>

namespace {

/// Whether an id is one of the echo rhythm gate's on/off switches (16.1).
bool isEchoGateSwitch(MorphFX::ParameterId id)
{
    return id == MorphFX::ParameterId::EchoGateOn ||
           (id >= MorphFX::ParameterId::EchoGateStep1 &&
            id <= MorphFX::ParameterId::EchoGateStep8);
}

/// Position keeps its own atomic value so the message thread can write its settled value only
/// while the parameter still holds the value the block replaced. A host write before that
/// succeeds makes the compare fail; a host write after it stores over the settled value.
class AtomicPositionParameter final : public juce::RangedAudioParameter
{
public:
    AtomicPositionParameter(const juce::ParameterID& id, const juce::String& name,
                            juce::NormalisableRange<float> range, float defaultValue,
                            const juce::AudioParameterFloatAttributes& attributes)
        : RangedAudioParameter(id, name,
                               attributes.getAudioProcessorParameterWithIDAttributes()),
          m_range(std::move(range)),
          m_defaultValue(m_range.convertTo0to1(defaultValue)),
          m_value(defaultValue),
          m_stringFromValue(attributes.getStringFromValueFunction()),
          m_valueFromString(attributes.getValueFromStringFunction())
    {
    }

    const juce::NormalisableRange<float>& getNormalisableRange() const override
    {
        return m_range;
    }

    float getValue() const override
    {
        return convertTo0to1(m_value.load(std::memory_order_relaxed));
    }

    void setValue(float newValue) override
    {
        m_value.store(convertFrom0to1(newValue), std::memory_order_release);
    }

    float getDefaultValue() const override { return m_defaultValue; }

    juce::String getText(float normalisedValue, int maximumStringLength) const override
    {
        return m_stringFromValue(convertFrom0to1(normalisedValue), maximumStringLength);
    }

    float getValueForText(const juce::String& text) const override
    {
        return convertTo0to1(m_valueFromString(text));
    }

    bool compareAndSetDenormalised(float replaced, float settled)
    {
        return m_value.compare_exchange_strong(replaced, settled,
                                               std::memory_order_acq_rel,
                                               std::memory_order_acquire);
    }

private:
    juce::NormalisableRange<float> m_range;
    float m_defaultValue = 0.0f;
    std::atomic<float> m_value{0.0f};
    std::function<juce::String(float, int)> m_stringFromValue;
    std::function<float(const juce::String&)> m_valueFromString;
};

std::uint64_t packPositionStep(float replaced, float settled)
{
    return (static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(replaced)) << 32) |
           std::bit_cast<std::uint32_t>(settled);
}

float replacedOfPositionStep(std::uint64_t step)
{
    return std::bit_cast<float>(static_cast<std::uint32_t>(step >> 32));
}

float settledOfPositionStep(std::uint64_t step)
{
    return std::bit_cast<float>(static_cast<std::uint32_t>(step & 0xFFFFFFFFu));
}

/// Default for one side's copy of a program parameter. A starts at the parameter
/// metadata defaults; B starts somewhere audibly different so a morph is worth
/// listening to in the prototype.
float defaultForSide(MorphFX::ParameterId id, char side)
{
    if (side == 'a')
    {
        return MorphFX::getParameterInfo(id)->defaultValue;
    }

    switch (id)
    {
    case MorphFX::ParameterId::DelayTimeAMs: return 375.0f;
    case MorphFX::ParameterId::DelayTimeBMs: return 500.0f;
    case MorphFX::ParameterId::FeedbackA: return 0.55f;
    case MorphFX::ParameterId::FeedbackB: return 0.40f;
    case MorphFX::ParameterId::CrossFeedback: return 0.20f;
    case MorphFX::ParameterId::LfoFrequencyHz: return 0.30f;
    case MorphFX::ParameterId::LfoDepthMs: return 4.0f;
    case MorphFX::ParameterId::FilterCutoffHz: return 3500.0f;
    case MorphFX::ParameterId::FilterResonance: return 0.35f;
    // The Classic surface starts neutral on both sides. B deliberately matches A here:
    // a different B value would make the morph audible for a parameter that drives
    // nothing yet, and the patch has to sound exactly as it did before these existed.
    case MorphFX::ParameterId::Mix: return 1.0f;
    case MorphFX::ParameterId::ModFxLevel: return 1.0f;
    case MorphFX::ParameterId::EchoFxLevel: return 1.0f;
    case MorphFX::ParameterId::Envelope: return 0.0f;
    case MorphFX::ParameterId::Lfo2FrequencyHz: return 0.5f;
    case MorphFX::ParameterId::Lfo2DepthMs: return 0.0f;
    default: break;
    }
    return MorphFX::getParameterInfo(id)->defaultValue;
}

constexpr std::size_t kProgramValueCount = 2 * PluginProcessor::kProgramParameterCount;

struct Program
{
    const char* name;
    std::array<float, kProgramValueCount> values; ///< A's values, then B's

    /// Echo divisions against the tap: A's two lines, then B's. 0 means the row keeps the
    /// milliseconds it stores - the free mode D7 leaves open for a program without one.
    std::array<int, 4> divisions{};

    /// The pair's two morph rates, A's then B's: the panel's MORPH A/B values, the A rate
    /// being how quickly the morph leaves A and the B rate how quickly it arrives at B. 0
    /// means the row sets no timing, so a load leaves MorphDurationMs and MorphCurve alone.
    std::array<int, 2> morphRates{};
};

/// @brief What one side of a pair asks the envelope to move, and how far.
///
/// Destination and amount are ids 18 and 19. The sensitivity (id 15) is deliberately not
/// part of this record: it stays at its player-facing default, and the matrix records no
/// stored value for it.
struct EnvelopeAssignment
{
    MorphFX::EnvelopeDestination destination;
    float amount;
};

/// @brief What one side's RESONANCE 1 and RESONANCE 2 play, where its source says. D3 makes
///        RESONANCE a role rather than a parameter: a tap mix, a tuning or a filter cutoff
///        depending on the effect, and nothing at all on a side whose effect has no such part.
///        `None` is that nothing - the cell is not played, so a number in it is not a value the
///        bank can use.
enum class ResonanceRole
{
    None,
    FilterCutoff
};

/// What one side's two cells name. A side names one cutoff at most, and none does today: the
/// filter is one per side, so a side naming both cells would have the second overwrite the
/// first. Nothing enforces it, because the fill writes whichever cells the table names and no
/// row needs two.
struct ResonanceAssignment
{
    ResonanceRole resonance1 = ResonanceRole::None;
    ResonanceRole resonance2 = ResonanceRole::None;
};

/// @brief One pair from `docs/Phase-3-Source-Matrix.md`: the preset's name, two sides'
///        envelope assignments, and the role each side's two RESONANCE controls play.
struct PairProgram
{
    const char* name;
    EnvelopeAssignment a;
    EnvelopeAssignment b;
    ResonanceAssignment aResonance;
    ResonanceAssignment bResonance;
};

constexpr std::size_t kPairCount = 16;
constexpr MorphFX::EnvelopeDestination kNoDestination = MorphFX::EnvelopeDestination::None;

/// The manual's default tempo. A figure that cannot follow a host - the seed sheet's one
/// echo reading, and the pair rows' fill - is resolved at this rate, which is also the
/// engine's own default before a playhead is seen.
constexpr double kManualBpm = 65.0;

// The taps a tap tempo accepts (2.2): below 40 ms is a double click rather than a tempo, and
// the source's own tap reaches 28 s, so a pause longer than that starts a new count.
constexpr double kMinTapMs = 40.0;
constexpr double kMaxTapMs = 28000.0;

/// The seven sides the source matrix actually names, and no others. What this table is not:
/// a guess at a stored value. The manual names a destination and never a magnitude, so every
/// amount here is full travel, the sign is the one the manual states where it states one
/// (pair 12 only), and the player's ENVELOPE control is what scales it. It is also not a
/// claim that an unlisted side is "off" in the original - silence in the sources is not
/// evidence of a setting.
///
/// Pair 9 A is negative because its destination, the echo path's level, already sits at 1 by
/// default: a positive amount would clamp there and never act. The rest follow the engine's
/// own directions - a positive cutoff amount closes the filter, a positive feedback amount
/// adds it, a positive depth amount adds modulation.
constexpr std::array<PairProgram, kPairCount> kPairPrograms{{
    // 1 Reflexion A: "stereo envelope detune". A modulated delay's depth in milliseconds is
    // how this engine detunes, so the depth is the target; the program does not claim a
    // detune of its own.
    {"Reflexion", {MorphFX::EnvelopeDestination::LfoDepth, 1.0f}, {kNoDestination, 0.0f}},
    // 2 Atmosphere, 3 Orbits, 4 Centrifuge, 5 Aerosol, 6 Mosaic, 7 Maze, 8 Duo: the manual
    // says nothing about an envelope use on either side.
    {"Atmosphere", {kNoDestination, 0.0f}, {kNoDestination, 0.0f}},
    {"Orbits", {kNoDestination, 0.0f}, {kNoDestination, 0.0f}},
    {"Centrifuge", {kNoDestination, 0.0f}, {kNoDestination, 0.0f}},
    {"Aerosol", {kNoDestination, 0.0f}, {kNoDestination, 0.0f}},
    {"Mosaic", {kNoDestination, 0.0f}, {kNoDestination, 0.0f}},
    {"Maze", {kNoDestination, 0.0f}, {kNoDestination, 0.0f}},
    {"Duo", {kNoDestination, 0.0f}, {kNoDestination, 0.0f}},
    // 9 Deja Vu A: "envelope-controlled output", read as path A's output level. It has to be
    // that path: the A side of a pair is heard with path B faded out, so pointing it at the
    // echo path's level measured exactly zero.
    // 9 Deja Vu B: "envelope controls the input/feedback mix", read as path A's feedback
    // gain, the one feedback parameter that side's table row names.
    {"Deja Vu",
     {MorphFX::EnvelopeDestination::ModFxLevel, -1.0f},
     {MorphFX::EnvelopeDestination::FeedbackA, 1.0f}},
    // 10 Choir, 11 Shimmer: nothing stated.
    {"Choir", {kNoDestination, 0.0f}, {kNoDestination, 0.0f}},
    {"Shimmer", {kNoDestination, 0.0f}, {kNoDestination, 0.0f}},
    // 12 Sweep A: "envelope decreasing glide depth" - the only sign the manual states.
    {"Sweep", {MorphFX::EnvelopeDestination::LfoDepth, -1.0f}, {kNoDestination, 0.0f}},
    // 13 Shadow B: "a dynamic lo-pass filter used as master tone control" - RESONANCE 2 is that
    // filter's cutoff. A's cross-resonance modulator and the high-cut filters in its feedback
    // paths are other filters this engine does not have, so A's cells play nothing.
    {"Shadow",
     {kNoDestination, 0.0f},
     {MorphFX::EnvelopeDestination::FilterCutoff, 1.0f},
     {},
     {ResonanceRole::None, ResonanceRole::FilterCutoff}},
    // 14 Cycloid A: "dynamic stereo lo-pass filter across the outputs"; B: the cross-mix echoes
    // feed it instead. RESONANCE 1 and 2 are the left and right cutoffs, and the engine has one
    // filter per end, so only the left is wired; the right stays in the deviations ledger.
    {"Cycloid",
     {MorphFX::EnvelopeDestination::FilterCutoff, 1.0f},
     {kNoDestination, 0.0f},
     {ResonanceRole::FilterCutoff, ResonanceRole::None},
     {ResonanceRole::FilterCutoff, ResonanceRole::None}},
    // 15 Blean A: "envelope detune".
    {"Bleen", {MorphFX::EnvelopeDestination::LfoDepth, 1.0f}, {kNoDestination, 0.0f}},
    // 16 Fractal: the description page was not read.
    {"Fractal", {kNoDestination, 0.0f}, {kNoDestination, 0.0f}},
}};

/// The four settings a preset's name argues for on one end, laid over the row the sheet
/// fills: its two echo times, its feedback pair, its modulation depth and its cutoff.
/// Everything else in the row - mix, path levels, resonance, rates, envelope - stays as the
/// sheet states it.
///
/// Each preset carries one of these for each of its two versions. They differ on purpose: a
/// row whose ends agreed on the delay, the loop and the filter would be one effect with a
/// morph that moved nothing a delay is about. The B entry is the same effect a step further
/// along the axis its name describes - longer, darker, more modulated, with the two delay
/// lines exchanged so the pair's shape changes as well - which is the reading the sheet's own
/// A and B seeds take wherever they state one.
///
/// This is interpretation, not a reading. "Maze" and "Fractal" argue for long, self-similar
/// tails and "Shadow" for a closed filter; "Bleen" and "Cycloid" mean nothing in particular,
/// so their entries are middling by design and say only that. A feedback pair goes through
/// `feedbackGains()` like a panel reading, so the two cells are a gain and a self/cross blend,
/// not two gains. Delay times are milliseconds. Pair 1 carries the tempo path on both ends, so
/// its divisions resolve to the same echo times on both sides: only its loop and filter differ.
/// One row per version, A and B together: pair p's versions are entries 2p and 2p + 1.
constexpr std::array<PluginProcessor::NamedSideSettings, 2 * kPairCount> kNamedSettings{{
    //                     A ms   B ms  fb1 fb2  depth   cutoff
    {115.38462f, 230.76923f, 36, 30, 2.0f, 9000.0f},    // Reflexion A
    {115.38462f, 230.76923f, 44, 38, 3.0f, 6000.0f},    // Reflexion B
    {480.0f, 640.0f, 52, 35, 3.0f, 3500.0f},            // Atmosphere A
    {640.0f, 480.0f, 58, 30, 4.5f, 2200.0f},            // Atmosphere B
    {260.0f, 390.0f, 42, 52, 6.0f, 6000.0f},            // Orbits A
    {390.0f, 260.0f, 48, 58, 7.5f, 4500.0f},            // Orbits B
    {130.0f, 195.0f, 54, 55, 8.0f, 5000.0f},            // Centrifuge A
    {195.0f, 130.0f, 58, 60, 9.5f, 3800.0f},            // Centrifuge B
    {90.0f, 140.0f, 24, 40, 1.0f, 2500.0f},             // Aerosol A
    {140.0f, 90.0f, 30, 46, 1.5f, 1800.0f},             // Aerosol B
    {60.0f, 90.0f, 18, 58, 4.0f, 7000.0f},              // Mosaic A
    {90.0f, 60.0f, 26, 62, 5.0f, 5500.0f},              // Mosaic B
    {470.0f, 700.0f, 60, 22, 2.0f, 2000.0f},            // Maze A
    {700.0f, 470.0f, 62, 18, 3.0f, 1400.0f},            // Maze B
    {180.0f, 270.0f, 44, 46, 3.0f, 10000.0f},           // Duo A
    {270.0f, 180.0f, 50, 50, 4.0f, 7500.0f},            // Duo B
    {300.0f, 300.0f, 56, 24, 1.0f, 8000.0f},            // Deja Vu A
    {300.0f, 450.0f, 60, 20, 1.5f, 6000.0f},            // Deja Vu B
    {40.0f, 55.0f, 28, 44, 2.0f, 4000.0f},              // Choir A
    {55.0f, 40.0f, 34, 50, 3.0f, 3000.0f},              // Choir B
    {350.0f, 525.0f, 58, 30, 5.0f, 12000.0f},           // Shimmer A
    {525.0f, 350.0f, 62, 26, 6.5f, 9000.0f},            // Shimmer B
    {200.0f, 300.0f, 38, 36, 9.0f, 6000.0f},            // Sweep A
    {300.0f, 200.0f, 44, 42, 11.0f, 4500.0f},           // Sweep B
    {250.0f, 375.0f, 46, 32, 1.5f, 400.0f},             // Shadow A
    {375.0f, 250.0f, 52, 28, 2.5f, 300.0f},             // Shadow B
    {100.0f, 150.0f, 44, 54, 7.0f, 5000.0f},            // Cycloid A
    {150.0f, 100.0f, 50, 58, 8.5f, 3800.0f},            // Cycloid B
    {240.0f, 360.0f, 34, 40, 2.0f, 6000.0f},            // Bleen A
    {360.0f, 240.0f, 40, 46, 3.0f, 4500.0f},            // Bleen B
    {600.0f, 900.0f, 62, 26, 3.0f, 8000.0f},            // Fractal A
    {900.0f, 600.0f, 64, 22, 4.5f, 6000.0f},            // Fractal B
}};

/// What a slot's side is wired to. Out-of-range slots are the caller's to refuse.
const ResonanceAssignment& sideResonance(std::size_t slot)
{
    return slot >= kPairCount ? kPairPrograms[slot - kPairCount].bResonance
                              : kPairPrograms[slot].aResonance;
}

using PresetControl = PluginProcessor::PresetControl;

constexpr std::size_t controlColumn(PresetControl control)
{
    return static_cast<std::size_t>(control);
}

/// The panel's sixteen controls, in the column order `docs/Phase-3-Preset-Sheet.csv` uses.
constexpr std::size_t kControlCount = controlColumn(PresetControl::Count);
static_assert(controlColumn(PresetControl::Resonance2) + 1 == kControlCount,
              "every control has a column, and the sheet's order is the enum's order");

/// One preset as the front panel shows it: sixteen controls, each 1-64, and 0 where no
/// source gives a value. 0 is outside the panel's range, so it cannot be a setting.
using PresetDump = std::array<int, kControlCount>;

static_assert(PluginProcessor::kNumRegisters == 2 * kPairCount,
              "the bank is the two preset banks, one slot per pair and side");

constexpr PresetDump unread{};

/// What a panel reading becomes, which also decides where the reading may come from.
///
/// `Level`: the panel's 1 is the parameter's 0 and its 64 is 1. A seed fills an unread cell,
/// because the value is a level in the same unit a reading would be.
/// `TapDivision`: the panel value divides a quarter-note tap, so it needs the tempo. Only a
/// reading names a division: a seed's is speculative, and resolving it would retune every
/// slot's delay.
/// `Rate`: the panel spans 0.1-100 Hz geometrically (the sheet calls RATE ratio-like, not
/// linear in Hz), so the core's 20 Hz top clamps its last fifteen values.
enum class TransferLaw
{
    Level,
    TapDivision,
    Rate,
    Depth
};

/// Every control whose transfer this build applies - `Phase-3-Control-Mapping.md` rows 1, 3,
/// 4 and 6, then rows 7 and 8, then rows 11 and 14, then rows 12 and 15 - in the sheet's column
/// order. Each entry
/// names the parameter the reading lands in, so a reading reaches the same slot values a
/// store would.
///
/// Row 5 (MORPH A/B) is absent because it names no engine parameter. Its law is the pair's,
/// not one end's: two rates become one duration and one curve. The value therefore lands in
/// the slot's own cell (`kRegisterRateIndex`) and the pair takes it in `selectRegister()`,
/// not through a transfer here. Rows 9 and 10 (the feedbacks) are absent for the same reason:
/// neither value names a parameter on its own, and the two together become three gains
/// (`feedbackGains`), so the fill writes them as a pair.
struct ControlTransfer
{
    PresetControl control;
    MorphFX::ParameterId parameter;
    TransferLaw law;
};

constexpr ControlTransfer kControlTransfers[]{
    {PresetControl::Mix, MorphFX::ParameterId::Mix, TransferLaw::Level},
    {PresetControl::ModFxLevel, MorphFX::ParameterId::ModFxLevel, TransferLaw::Level},
    {PresetControl::EchoFxLevel, MorphFX::ParameterId::EchoFxLevel, TransferLaw::Level},
    {PresetControl::Envelope, MorphFX::ParameterId::Envelope, TransferLaw::Level},
    {PresetControl::Echo1, MorphFX::ParameterId::DelayTimeAMs, TransferLaw::TapDivision},
    {PresetControl::Echo2, MorphFX::ParameterId::DelayTimeBMs, TransferLaw::TapDivision},
    {PresetControl::Rate1, MorphFX::ParameterId::LfoFrequencyHz, TransferLaw::Rate},
    {PresetControl::Rate2, MorphFX::ParameterId::Lfo2FrequencyHz, TransferLaw::Rate},
    {PresetControl::Depth1, MorphFX::ParameterId::LfoDepthMs, TransferLaw::Depth},
    {PresetControl::Depth2, MorphFX::ParameterId::Lfo2DepthMs, TransferLaw::Depth},
};

/// Phase 3 task 4's preset dump: one row per slot, row i being slot i. Rows 0-15 are presets
/// 1A-16A and rows 16-31 are 1B-16B - the panel's two banks, in the sheet's row order, so a
/// transcribed sheet row lands in the row of the same number.
///
/// What is filled is what a source states. Three cells are read: 1A's MIX = 1 and ECHO 1 = 32
/// from a front panel, and Choir B's MIX = 17 quoted by the manual. No document prints the
/// rest: 509 of the 512 cells need a person at a unit reading PARAMETER and VALUE. A cell left at 0 is unread,
/// not a guess; that slot keeps the engine default for the control until someone reads it and
/// fills the sheet.
constexpr std::array<PresetDump, PluginProcessor::kNumRegisters> kPresetDump{{
    // 1A Reflexion: MIX = 1 and ECHO 1 = 32, the owner's readings of 27 November 2026 (unit and
    // firmware not recorded). Panel 1 is fully dry, so MIX plays 0 where the handoff's seed
    // would have made it 39/63 - the precedence in `slotPanelValue()`, exercised by a reading
    // rather than a quote. ECHO 1 is a division, so the slot's A delay is (60000 / bpm) / 32.
    // The dry end belongs to this slot: `presetEffect()`'s programRow gives a program row the
    // sheet's mix instead, so the row named Reflexion does not pass the input unchanged.
    {1, 0, 0, 0, 0, 0, 32, 0, 0, 0, 0, 0, 0, 0, 0, 0}, // 1A
    unread, // 2A
    unread, // 3A
    unread, // 4A
    unread, // 5A
    unread, // 6A
    unread, // 7A
    unread, // 8A
    unread, // 9A
    unread, // 10A
    unread, // 11A
    unread, // 12A
    unread, // 13A
    unread, // 14A
    unread, // 15A
    unread, // 16A
    unread, // 1B
    unread, // 2B
    unread, // 3B
    unread, // 4B
    unread, // 5B
    unread, // 6B
    unread, // 7B
    unread, // 8B
    unread, // 9B
    // 10B Choir: MIX is the one stored value the manual quotes - 17, described there as nearly
    // dry, which is what the 1 = dry / 64 = wet transfer makes it.
    {17, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    unread, // 11B
    unread, // 12B
    unread, // 13B
    unread, // 14B
    unread, // 15B
    unread, // 16B
}};

static_assert(kPresetDump.size() == PluginProcessor::kNumRegisters,
              "the dump has one row per register slot");

/// The panel shows 1-64; nothing else can be a value, so a transcription typo fails the
/// build rather than becoming a setting.
constexpr bool dumpHoldsPanelValues()
{
    for (const PresetDump& row : kPresetDump)
    {
        for (const int value : row)
        {
            if (value < 0 || value > 64)
            {
                return false;
            }
        }
    }
    return true;
}
static_assert(dumpHoldsPanelValues(),
              "a dumped control is 1-64, or 0 for a cell no source states");

/// @brief Index of a program parameter in kProgramParameters.
///        The order is positional data the editor and the programs read, so the pair rows
///        address the two envelope ids through it instead of repeating their positions.
constexpr std::size_t programSlot(MorphFX::ParameterId id)
{
    for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
    {
        if (PluginProcessor::kProgramParameters[i] == id)
        {
            return i;
        }
    }
    return PluginProcessor::kProgramParameterCount;
}

constexpr std::size_t kDestinationSlot = programSlot(MorphFX::ParameterId::EnvelopeDestination);
constexpr std::size_t kAmountSlot = programSlot(MorphFX::ParameterId::EnvelopeAmount);
static_assert(kDestinationSlot < PluginProcessor::kProgramParameterCount &&
                  kAmountSlot < PluginProcessor::kProgramParameterCount,
              "the envelope destination and amount must be program parameters");

/// A transfer fills a `Register` cell through programSlot(), and programSlot() answers
/// kProgramParameterCount for an id it does not hold - one past the array. A row naming a
/// morph control (MorphDurationMs, while row 5 was being decided) indexed past its cell and
/// hung the check run instead of failing it, so a row that names no program parameter stops
/// the build.
constexpr bool transfersNameProgramParameters()
{
    for (const ControlTransfer& transfer : kControlTransfers)
    {
        if (programSlot(transfer.parameter) == PluginProcessor::kProgramParameterCount)
        {
            return false;
        }
    }
    return true;
}
static_assert(transfersNameProgramParameters(),
              "every control transfer lands in a program parameter: a row naming an id "
              "outside kProgramParameters would index past a Register");

/// Init, the Slapback working program, then one row per pair.
constexpr std::size_t kProgramCount = 2 + kPairCount;

/// The name limit lives with the processor, because the window types against it.
constexpr int kProgramNameLength = PluginProcessor::kProgramNameLength;

/// Fills one register slot from the preset sheet. Defined below, with the sheet it reads:
/// the pair rows fill through it too, so a preset cannot sound one way in the bank and
/// another in the program list.
PluginProcessor::Register presetEffect(std::size_t slot, double bpm, bool programRow = false);

/// The factory list. These are working programs, not the verified classic inventory:
/// Phase 3's source matrix replaces their contents, and the mechanism - one complete
/// A/B pair per program, written into the parameters - is what stays.
std::array<Program, kProgramCount> buildPrograms()
{
    std::array<Program, kProgramCount> programs{};

    programs[0].name = "Init";
    for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
    {
        const MorphFX::ParameterId id = PluginProcessor::kProgramParameters[i];
        programs[0].values[i] = defaultForSide(id, 'a');
        programs[0].values[PluginProcessor::kProgramParameterCount + i] =
            defaultForSide(id, 'b');
    }

    // Values in the parameter's own unit, in kProgramParameters order: A's twenty-three values,
    // then B's. The controls added since the first two programs are neutral - Stereo, no trim,
    // Row, no diffusion, no shift, Clean - so the row sounds as it did. The list is written flat,
    // so a value left out shifts B's block by one.
    programs[1] = {"Slapback",
                   {120.0f, 160.0f, 0.15f, 0.20f, 0.0f, 0.20f, 1.0f, 8000.0f, 0.7f,
                    1.0f, 1.0f, 1.0f, 0.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                    0.0f, 0.0f, 0.0f,
                    180.0f, 240.0f, 0.30f, 0.35f, 0.05f, 0.50f, 2.0f, 5000.0f, 0.9f,
                    1.0f, 1.0f, 1.0f, 0.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                    0.0f, 0.0f, 0.0f}};

    // One program per Vortex preset, filled from the same provisional sheet the register
    // bank plays: the pair's two ends are the preset's A and B versions, so a row is the
    // preset under its own name. The numbers are the handoff's name-derived seeds, not
    // readings - the documents keep them labelled as such - and a row's echo columns stay at
    // the milliseconds it stores, for the reason presetEffect() gives: a seed does not name a
    // division.
    //
    // Over that sheet each row takes the four settings its name argues for (kNamedSettings):
    // the two echo times, the feedback pair, the depth and the cutoff. The sheet cannot give
    // those - it has no reading for Echo 1 or Echo 2, and its feedback and cutoff cells say
    // what the source stated, which for most rows is nothing - so a row that kept only the
    // sheet's numbers would still be sixteen way stations on the same broad setting.
    for (std::size_t pair = 0; pair < kPairCount; ++pair)
    {
        Program& program = programs[2 + pair];
        program.name = kPairPrograms[pair].name;
        const PluginProcessor::Register a = presetEffect(pair, kManualBpm, true);
        const PluginProcessor::Register b = presetEffect(kPairCount + pair, kManualBpm, true);
        for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
        {
            program.values[i] = a[i];
            program.values[PluginProcessor::kProgramParameterCount + i] = b[i];
        }

        for (std::size_t side = 0; side < 2; ++side)
        {
            const PluginProcessor::NamedSideSettings& namedSide =
                kNamedSettings[2 * pair + side];
            const PluginProcessor::FeedbackGains gains =
                PluginProcessor::feedbackGains(namedSide.feedback1, namedSide.feedback2);
            float* const values =
                program.values.data() + side * PluginProcessor::kProgramParameterCount;
            values[programSlot(MorphFX::ParameterId::DelayTimeAMs)] = namedSide.delayAMs;
            values[programSlot(MorphFX::ParameterId::DelayTimeBMs)] = namedSide.delayBMs;
            values[programSlot(MorphFX::ParameterId::FeedbackA)] = gains.self;
            values[programSlot(MorphFX::ParameterId::FeedbackB)] = gains.self;
            values[programSlot(MorphFX::ParameterId::CrossFeedback)] = gains.cross;
            values[programSlot(MorphFX::ParameterId::LfoDepthMs)] = namedSide.depthMs;
            values[programSlot(MorphFX::ParameterId::FilterCutoffHz)] = namedSide.cutoffHz;
        }
    }

    // Pair 1 carries the echo divisions the tempo path is exercised through. They are working
    // values, not a reading: the preset sheet's ECHO columns are unread, and a seed is not
    // program data. Against the manual's default quarter-note tap (65 bpm, 923.08 ms) they
    // resolve to 115.38 and 230.77 ms, and the same divisions follow the host from there.
    programs[2].divisions = {8, 4, 8, 4};

    // Pair 1 also carries the two morph rates the timing path is exercised through, 22 and 32:
    // working values, not a reading (the sheet's MORPH A/B column is unread). They are 1 s
    // leaving A and 0.33405 s arriving at B, so a load writes 1334.0485 ms and the curve
    // 0.265844.
    programs[2].morphRates = {22, 32};

    return programs;
}

/// The factory list, built on first use: filling a pair row reads the embedded seed sheet, and
/// that parse belongs after the module has started rather than in a static initialiser.
const std::array<Program, kProgramCount>& programs()
{
    static const std::array<Program, kProgramCount> built = buildPrograms();
    return built;
}

/// The handoff's control names in the form this file compares them by: lower case, letters and
/// digits only, with "level" folded to "lvl", so "ECHO FX LVL" and "Echo FX Level" are one
/// key. The names, not the positions, are what match: the handoff lists Echo 1 first and the
/// sheet lists MIX first.
juce::String controlKey(const juce::String& name)
{
    const juce::String folded = name.toLowerCase().replace("level", "lvl");
    juce::String key;
    for (const auto character : folded)
    {
        if (juce::CharacterFunctions::isLetterOrDigit(character))
        {
            key << character;
        }
    }
    return key;
}

std::pair<const char*, PresetControl> controlKeys[]{
    {"mix", PresetControl::Mix},
    {"output", PresetControl::Output},
    {"modfxlvl", PresetControl::ModFxLevel},
    {"echofxlvl", PresetControl::EchoFxLevel},
    {"morphab", PresetControl::MorphRate},
    {"envelope", PresetControl::Envelope},
    {"echo1", PresetControl::Echo1},
    {"echo2", PresetControl::Echo2},
    {"feedback1", PresetControl::Feedback1},
    {"feedback2", PresetControl::Feedback2},
    {"rate1", PresetControl::Rate1},
    {"depth1", PresetControl::Depth1},
    {"resonance1", PresetControl::Resonance1},
    {"rate2", PresetControl::Rate2},
    {"depth2", PresetControl::Depth2},
    {"resonance2", PresetControl::Resonance2},
};

/// One row of the handoff's JSON, parsed into the sheet's columns. Provisional seeds, not
/// readings: the file says so itself, and one of its cells - 10B's MIX, 42 - contradicts the
/// manual's 17, which is why the verified dump is consulted first.
std::array<PresetDump, PluginProcessor::kNumRegisters> parseSeedDump()
{
    std::array<PresetDump, PluginProcessor::kNumRegisters> rows{};

    const juce::var document = juce::JSON::parse(juce::String::fromUTF8(
        BinaryData::vortexfactorypresetsprovisional_json,
        BinaryData::vortexfactorypresetsprovisional_jsonSize));
    const juce::Array<juce::var>* const presets = document["presets"].getArray();
    if (presets == nullptr)
    {
        jassertfalse; // the JSON is embedded by the build, so this is a broken checkout
        return rows;
    }

    int filled = 0;
    for (const juce::var& preset : *presets)
    {
        const int number = static_cast<int>(preset["presetNumber"]);
        const juce::String bank = preset["bank"].toString();
        if (!juce::isPositiveAndBelow(number - 1, static_cast<int>(kPairCount)) ||
            (bank != "A" && bank != "B"))
        {
            continue;
        }

        // The bank numbers slots the way the panel does: nA is slot n - 1, nB is 16 + n - 1.
        const std::size_t slot =
            (bank == "B" ? kPairCount : 0) + static_cast<std::size_t>(number - 1);
        PresetDump& row = rows[slot];
        if (const auto* const parameters = preset["parameters"].getDynamicObject())
        {
            for (const auto& property : parameters->getProperties())
            {
                const juce::String key = controlKey(property.name.toString());
                const int value = static_cast<int>(property.value);
                for (const auto& known : controlKeys)
                {
                    if (key == known.first)
                    {
                        if (value >= 1 && value <= 64)
                        {
                            row[controlColumn(known.second)] = value;
                        }
                        break;
                    }
                }
            }
        }
        ++filled;
    }



    jassert(filled == static_cast<int>(PluginProcessor::kNumRegisters));
    return rows;
}

/// The handoff's seeds, parsed once. A function-local static so the parse and the one
/// allocation happen before the audio thread ever asks, on whichever thread constructs first.
const std::array<PresetDump, PluginProcessor::kNumRegisters>& seedDump()
{
    static const std::array<PresetDump, PluginProcessor::kNumRegisters> rows = parseSeedDump();
    return rows;
}

/// The panel value a slot's level control is played at: a verified reading where task 4's dump
/// has one, else the handoff's seed, else 0 for a cell nothing states. An echo column does not
/// come through here - its law is a division, and only a reading names one.
int slotPanelValue(std::size_t slot, PresetControl control)
{
    const std::size_t column = controlColumn(control);
    return kPresetDump[slot][column] != 0 ? kPresetDump[slot][column] : seedDump()[slot][column];
}

/// The effect a slot holds when nothing about its preset is known: Init's A end, built from
/// the same defaults the parameters are created with, so the bank and a fresh instance agree
/// by construction.
PluginProcessor::Register neutralEffect()
{
    PluginProcessor::Register values{};
    for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
    {
        values[i] = defaultForSide(PluginProcessor::kProgramParameters[i], 'a');
    }
    return values;
}

/// The effect one slot ships with: the neutral effect, then every value the dump has for the
/// preset that slot holds, in the parameter each control maps to. A control the sources do not
/// quote stays neutral, and the pair's documented envelope assignment is program data rather
/// than a panel reading, so it comes from the pair table.
///
/// A control whose law is `TapDivision` resolves against `bpm` at fill time and takes its value
/// from the dump alone: a seed's echo value is a speculative division, and resolving it would
/// retune every slot's delay.
PluginProcessor::Register presetEffect(std::size_t slot, double bpm, bool programRow)
{
    PluginProcessor::Register values = neutralEffect();
    if (slot >= PluginProcessor::kNumRegisters)
    {
        return values;
    }

    const bool bSide = slot >= kPairCount;
    const std::size_t pair = bSide ? slot - kPairCount : slot;
    // Every control with a decided transfer takes its reading through it; a control without
    // one has nowhere in the slot to put the number and is left at the neutral value.
    for (const ControlTransfer& transfer : kControlTransfers)
    {
        const int reading = transfer.law == TransferLaw::TapDivision
                                ? PluginProcessor::presetDumpCell(slot, transfer.control)
                                : slotPanelValue(slot, transfer.control);
        if (reading > 0)
        {
            values[programSlot(transfer.parameter)] =
                PluginProcessor::presetControlValue(transfer.control, reading, bpm);
        }
    }

    const EnvelopeAssignment& assignment =
        bSide ? kPairPrograms[pair].b : kPairPrograms[pair].a;
    values[kDestinationSlot] = static_cast<float>(assignment.destination);
    values[kAmountSlot] = assignment.amount;

    // RESONANCE is a role (D3): a side whose source describes a filter plays one of its cells as
    // that filter's cutoff, and every other side plays neither, so a seeded number there stays
    // on the sheet rather than moving a filter the effect does not have.
    const auto writeCutoff = [&](PresetControl control, ResonanceRole role) {
        if (role != ResonanceRole::FilterCutoff)
        {
            return;
        }
        const int reading = slotPanelValue(slot, control);
        if (reading > 0)
        {
            values[programSlot(MorphFX::ParameterId::FilterCutoffHz)] =
                PluginProcessor::resonanceCutoffHz(reading);
        }
    };
    const ResonanceAssignment& resonance = sideResonance(slot);
    writeCutoff(PresetControl::Resonance1, resonance.resonance1);
    writeCutoff(PresetControl::Resonance2, resonance.resonance2);

    // FEEDBACK 1 and FEEDBACK 2 are the second pair law: one value cannot say where the loop
    // gain goes, so the slot's two cells together write three gains. A cell neither the dump
    // nor the seed states leaves the loop neutral rather than guessing the other half, which
    // is also why a single feedback reading cannot play (or be pinned) without its partner.
    const int feedback1 = slotPanelValue(slot, PresetControl::Feedback1);
    const int feedback2 = slotPanelValue(slot, PresetControl::Feedback2);
    if (feedback1 > 0 && feedback2 > 0)
    {
        const PluginProcessor::FeedbackGains gains =
            PluginProcessor::feedbackGains(feedback1, feedback2);
        values[programSlot(MorphFX::ParameterId::FeedbackA)] = gains.self;
        values[programSlot(MorphFX::ParameterId::FeedbackB)] = gains.self;
        values[programSlot(MorphFX::ParameterId::CrossFeedback)] = gains.cross;
    }

    // MORPH A/B is the one panel control whose target is not a program parameter. The source
    // stores it with the effect, so the reading (or the seed) sits in the slot's own cell and
    // only becomes the pair's timing when both ends are selected.
    values[PluginProcessor::kRegisterRateIndex] =
        static_cast<float>(slotPanelValue(slot, PresetControl::MorphRate));

    // A program row is a working preset, and an end that plays only the dry input is not one:
    // a player who selects the row hears the input unchanged and looks for a fault. Slot 1A's
    // verified MIX of 1 is the one cell that does this, and it is what the front panel showed,
    // so the register slot keeps it while the row named for the preset takes the sheet's mix.
    if (programRow)
    {
        const std::size_t mixSlot = programSlot(MorphFX::ParameterId::Mix);
        if (values[mixSlot] <= 0.0f)
        {
            const int seeded = seedDump()[slot][controlColumn(PresetControl::Mix)];
            if (seeded > 0)
            {
                values[mixSlot] =
                    PluginProcessor::presetControlValue(PresetControl::Mix, seeded, bpm);
            }
        }
    }
    return values;
}

} // namespace

bool PluginProcessor::namedProgramSides(const juce::String& programName,
                                        std::array<NamedSideSettings, 2>& sides)
{
    for (std::size_t pair = 0; pair < kPairCount; ++pair)
    {
        if (programName == kPairPrograms[pair].name)
        {
            sides = {kNamedSettings[2 * pair], kNamedSettings[2 * pair + 1]};
            return true;
        }
    }
    return false;
}

PluginProcessor::PluginProcessor()
    : juce::AudioProcessor(BusesProperties()
                               .withInput("Input", juce::AudioChannelSet::stereo(), true)
                               // The key (6.1) is a bus of its own and starts off, so a host
                               // that never plugs one sees the surface this plugin had before.
                               .withInput("Sidechain", juce::AudioChannelSet::stereo(), false)
                               .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      m_state(*this, nullptr, "PARAMETERS", createParameterLayout())
{
    clearRegisterPairing();
    fillRegistersFromPresetDump();

    // The MIDI learn map (4.1): a CC to a slot, and the value a block heard for it. Both start
    // empty, so a fresh instance answers to no CC.
    m_ccSlot = std::make_unique<std::atomic<int>[]>(kCcCount);
    m_ccPendingValue = std::make_unique<std::atomic<int>[]>(kCcCount);
    m_learnSlots = std::make_unique<juce::AudioProcessorParameter*[]>(kLearnSlots + 1);
    for (int cc = 0; cc < kCcCount; ++cc)
    {
        m_ccSlot[cc].store(0, std::memory_order_relaxed);
        m_ccPendingValue[cc].store(-1, std::memory_order_relaxed);
    }
    for (int slot = 0; slot <= kLearnSlots; ++slot)
    {
        m_learnSlots[slot] = nullptr;
    }

    m_positionValue = m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::MorphPosition));
    for (auto& written : m_positionEchoes)
    {
        written.store(-1.0f, std::memory_order_relaxed);
    }
    m_curveValue = m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::MorphCurve));
    m_curveTypeValue =
        m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::MorphCurveType));
    m_durationValue = m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::MorphDurationMs));
    m_durationBeatsValue =
        m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::MorphDurationBeats));
    jassert(m_durationBeatsValue != nullptr);
    m_previewValue = m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::Preview));

    m_tapTempoValue =
        m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::TapTempoBpm));
    jassert(m_tapTempoValue != nullptr);
    // The block's "already applied" value comes from the parameter rather than a second copy of
    // the default, so a fresh instance has nothing to resolve in its first block. The tap's
    // default is the manual's own tempo too: a patch with no playhead and no tap stays at the
    // 65 bpm the fallback has always been, and the two cannot drift apart unnoticed.
    m_appliedTapBpm = static_cast<double>(m_tapTempoValue->load());
    const float tapDefault =
        MorphFX::getParameterInfo(MorphFX::ParameterId::TapTempoBpm)->defaultValue;
    jassert(std::abs(tapDefault - static_cast<float>(kManualBpm)) < 1.0e-3f);

    m_tempoSourceValue =
        m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::TempoSource));
    jassert(m_tempoSourceValue != nullptr);
    m_appliedTempoSource = MorphFX::tempoSourceFromValue(
        m_tempoSourceValue->load(std::memory_order_relaxed));

    for (std::size_t i = 0; i < kProgramParameterCount; ++i)
    {
        m_programParameters[0][i] =
            m_state.getParameter(programParameterId(kProgramParameters[i], 'a'));
        m_programParameters[1][i] =
            m_state.getParameter(programParameterId(kProgramParameters[i], 'b'));
        m_programA[i] = m_state.getRawParameterValue(programParameterId(kProgramParameters[i], 'a'));
        m_programB[i] = m_state.getRawParameterValue(programParameterId(kProgramParameters[i], 'b'));
        jassert(m_programA[i] != nullptr && m_programB[i] != nullptr);
        jassert(m_programParameters[0][i] != nullptr && m_programParameters[1][i] != nullptr);
    }

    // A pick is a division of the tap (9.2), so a write of it resolves that end's two echoes
    // wherever the write comes from: the window's list, a host's automation, a preset or a
    // program load. One listener per end, added after the state exists so no default write is
    // heard.
    for (const char side : {'a', 'b'})
    {
        m_state.addParameterListener(
            programParameterId(MorphFX::ParameterId::TapDivision, side), this);
    }

    for (std::size_t i = 0; i < kModernParameterCount; ++i)
    {
        m_modernA[i] =
            m_state.getRawParameterValue(programParameterId(kModernParameters[i], 'a'));
        m_modernB[i] =
            m_state.getRawParameterValue(programParameterId(kModernParameters[i], 'b'));
        jassert(m_modernA[i] != nullptr && m_modernB[i] != nullptr);
    }

    for (std::size_t i = 0; i < kSequencerParameterCount; ++i)
    {
        m_sequencer[i] = m_state.getRawParameterValue(parameterId(kSequencerParameters[i]));
        jassert(m_sequencer[i] != nullptr);
    }

    for (std::size_t i = 0; i < kEchoGateParameterCount; ++i)
    {
        m_echoGate[i] = m_state.getRawParameterValue(parameterId(kEchoGateParameters[i]));
        jassert(m_echoGate[i] != nullptr);
    }

    for (std::size_t i = 0; i < kReverseParameters.size(); ++i)
    {
        m_reverse[i] = m_state.getRawParameterValue(parameterId(kReverseParameters[i]));
        jassert(m_reverse[i] != nullptr);
    }

    for (std::size_t i = 0; i < kFreezeParameters.size(); ++i)
    {
        m_freeze[i] = m_state.getRawParameterValue(parameterId(kFreezeParameters[i]));
        jassert(m_freeze[i] != nullptr);
    }

    for (std::size_t i = 0; i < kMuteParameters.size(); ++i)
    {
        m_mute[i] = m_state.getRawParameterValue(parameterId(kMuteParameters[i]));
        jassert(m_mute[i] != nullptr);
    }

    m_ducking = m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::Ducking));
    jassert(m_ducking != nullptr);

    m_outputTrim =
        m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::OutputTrim));
    jassert(m_outputTrim != nullptr);
    m_wetTilt = m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::WetTilt));
    jassert(m_wetTilt != nullptr);

    m_lfoDivision =
        m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::LfoDivision));
    jassert(m_lfoDivision != nullptr);

    m_gestureRecord =
        m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::GestureRecord));
    m_gesturePlay =
        m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::GesturePlay));
    jassert(m_gestureRecord != nullptr && m_gesturePlay != nullptr);

    m_driftDepth =
        m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::DriftDepth));
    m_driftSpeed =
        m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::DriftSpeed));
    m_echoSwing =
        m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::EchoSwing));
    m_tapeStop =
        m_state.getRawParameterValue(parameterId(MorphFX::ParameterId::TapeStop));
    jassert(m_driftDepth != nullptr && m_driftSpeed != nullptr && m_echoSwing != nullptr &&
            m_tapeStop != nullptr);

    // The parameters are the source of truth for both ends: fold their values into
    // the controller's configurations once, so the plugin starts from the state it
    // reports.
    publishConfigurationsFromParameters();
}

PluginProcessor::~PluginProcessor()
{
    for (const char side : {'a', 'b'})
    {
        m_state.removeParameterListener(
            programParameterId(MorphFX::ParameterId::TapDivision, side), this);
    }
    // A queued tempo resolve would otherwise run against a half-destroyed processor.
    cancelPendingUpdate();
}

juce::String PluginProcessor::parameterId(MorphFX::ParameterId id)
{
    return juce::String(static_cast<int>(id));
}

juce::String PluginProcessor::programParameterId(MorphFX::ParameterId id, char side)
{
    return juce::String::charToString(static_cast<juce::juce_wchar>(side)) +
           juce::String(static_cast<int>(id));
}

juce::String PluginProcessor::parameterName(MorphFX::ParameterId id)
{
    // ParameterInfo::name is the stable machine name, so the names a host and the
    // editor show live here, in the layer that talks to them.
    switch (id)
    {
    case MorphFX::ParameterId::DelayTimeAMs: return "Delay A";
    case MorphFX::ParameterId::DelayTimeBMs: return "Delay B";
    case MorphFX::ParameterId::FeedbackA: return "Feedback A";
    case MorphFX::ParameterId::FeedbackB: return "Feedback B";
    case MorphFX::ParameterId::CrossFeedback: return "Cross Feedback";
    case MorphFX::ParameterId::LfoFrequencyHz: return "LFO Rate";
    case MorphFX::ParameterId::LfoDepthMs: return "LFO Depth";
    case MorphFX::ParameterId::FilterCutoffHz: return "Filter Cutoff";
    case MorphFX::ParameterId::FilterResonance: return "Filter Resonance";
    case MorphFX::ParameterId::MorphPosition: return "Morph Position";
    case MorphFX::ParameterId::MorphCurve: return "Morph Curve";
    case MorphFX::ParameterId::MorphCurveType: return "Morph Curve Type";
    case MorphFX::ParameterId::MorphDurationMs: return "Morph Duration";
    case MorphFX::ParameterId::MorphDurationBeats: return "Morph Beats";
    case MorphFX::ParameterId::Preview: return "Preview";
    case MorphFX::ParameterId::TapTempoBpm: return "Tap Tempo";
    case MorphFX::ParameterId::TempoSource: return "Tempo Source";
    case MorphFX::ParameterId::Mix: return "Mix";
    case MorphFX::ParameterId::ModFxLevel: return "Mod FX";
    case MorphFX::ParameterId::EchoFxLevel: return "Echo FX";
    case MorphFX::ParameterId::Envelope: return "Envelope";
    case MorphFX::ParameterId::Lfo2FrequencyHz: return "LFO 2 Rate";
    case MorphFX::ParameterId::Lfo2DepthMs: return "LFO 2 Depth";
    case MorphFX::ParameterId::LfoDivision: return "LFO Division";
    // 4.4's two switches: a capture and a replay, so the names say which is which.
    case MorphFX::ParameterId::GestureRecord: return "Record Gesture";
    case MorphFX::ParameterId::GesturePlay: return "Play Gesture";
    // 12.2's drift autopilot: depth around the held Position and the speed of the swing.
    case MorphFX::ParameterId::DriftDepth: return "Drift Depth";
    case MorphFX::ParameterId::DriftSpeed: return "Drift Speed";
    // 13.1's echo swing: one dial that moves every odd repeat later, a pair control.
    case MorphFX::ParameterId::EchoSwing: return "Echo Swing";
    // 14.1's tape stop: one held action that slows the wet return to a stop.
    case MorphFX::ParameterId::TapeStop: return "Tape Stop";
    // 16.1's echo rhythm gate: the switch, the division a step spans, then the eight on/off
    // gate steps in playing order. "Echo Gate Step" names the picker; the value is beats.
    case MorphFX::ParameterId::EchoGateOn: return "Echo Gate On";
    case MorphFX::ParameterId::EchoGateLengthBeats: return "Echo Gate Step";
    case MorphFX::ParameterId::EchoGateStep1: return "Gate Step 1";
    case MorphFX::ParameterId::EchoGateStep2: return "Gate Step 2";
    case MorphFX::ParameterId::EchoGateStep3: return "Gate Step 3";
    case MorphFX::ParameterId::EchoGateStep4: return "Gate Step 4";
    case MorphFX::ParameterId::EchoGateStep5: return "Gate Step 5";
    case MorphFX::ParameterId::EchoGateStep6: return "Gate Step 6";
    case MorphFX::ParameterId::EchoGateStep7: return "Gate Step 7";
    case MorphFX::ParameterId::EchoGateStep8: return "Gate Step 8";
    // 17.1's reverse echo: one amount for each physical echo path.
    case MorphFX::ParameterId::ReverseA: return "Reverse A";
    case MorphFX::ParameterId::ReverseB: return "Reverse B";
    case MorphFX::ParameterId::EnvelopeDestination: return "Envelope Destination";
    case MorphFX::ParameterId::EnvelopeAmount: return "Envelope Amount";
    // Modern: the one-pole in each line's feedback. "Damping" rather than "tone", because
    // what a player hears is each repeat losing its high end.
    case MorphFX::ParameterId::FeedbackToneA: return "Damping A";
    case MorphFX::ParameterId::FeedbackToneB: return "Damping B";
    case MorphFX::ParameterId::TapDelayMs: return "Tap Delay";
    case MorphFX::ParameterId::TapOffsetMs: return "Tap Head";
    case MorphFX::ParameterId::TapFeedback: return "Tap Feedback";
    case MorphFX::ParameterId::TapLevel: return "Tap Level";
    case MorphFX::ParameterId::FilterType: return "Filter Type";
    // Modern: the reverb's four controls. "Decay" and "Damping" are what a player listens to;
    // the network has no algorithm name a host would recognise.
    case MorphFX::ParameterId::ReverbDecayS: return "Reverb Decay";
    case MorphFX::ParameterId::ReverbDampingHz: return "Reverb Damping";
    case MorphFX::ParameterId::ReverbWidth: return "Reverb Width";
    case MorphFX::ParameterId::ReverbLevel: return "Reverb Level";
    // Modern: the shifter's two. "Pitch" is the shift itself, in semitones; "Pitch Level" is
    // how much of that shift the echoes hear, and 0 is the bypass. Level rather than mix
    // because Mix is the Classic surface's dry/wet control.
    case MorphFX::ParameterId::PitchSemitones: return "Pitch";
    case MorphFX::ParameterId::PitchLevel: return "Pitch Level";
    // 3.3's pattern: the switch that runs it, the division a step lasts, then the steps in
    // playing order. "Step Division" names the picker; the value it carries is still beats.
    case MorphFX::ParameterId::SequencerOn: return "Sequencer On";
    case MorphFX::ParameterId::SequencerLengthBeats: return "Step Division";
    case MorphFX::ParameterId::SequencerStep1: return "Step 1";
    case MorphFX::ParameterId::SequencerStep2: return "Step 2";
    case MorphFX::ParameterId::SequencerStep3: return "Step 3";
    case MorphFX::ParameterId::SequencerStep4: return "Step 4";
    case MorphFX::ParameterId::SequencerStep5: return "Step 5";
    case MorphFX::ParameterId::SequencerStep6: return "Step 6";
    case MorphFX::ParameterId::SequencerStep7: return "Step 7";
    case MorphFX::ParameterId::SequencerStep8: return "Step 8";
    // 4.1's performance switches: each holds one end's echo path.
    case MorphFX::ParameterId::FreezeA: return "Freeze A";
    case MorphFX::ParameterId::FreezeB: return "Freeze B";
    // 4.6's switches: each turns one end's return off.
    case MorphFX::ParameterId::MuteA: return "Mute A";
    case MorphFX::ParameterId::MuteB: return "Mute B";
    // 4.2's ducking depth, a pair control like the freeze switches beside it.
    case MorphFX::ParameterId::Ducking: return "Ducking";
    case MorphFX::ParameterId::OutputTrim: return "Output Trim";
    case MorphFX::ParameterId::WetTilt: return "Wet Tilt";
    // 4.4's routing: where one end's wet leaves its delay paths.
    case MorphFX::ParameterId::RoutingMode: return "Routing Mode";
    case MorphFX::ParameterId::EndTrim: return "End Trim";
    // 9.2's pick: one division for both of an end's echoes, so the name names the time rather
    // than a line.
    case MorphFX::ParameterId::TapDivision: return "Tap Division";
    // 6a's depth: it names the smear the taps give, not the taps themselves, so a host's column
    // reads the amount a player dialled.
    case MorphFX::ParameterId::Diffusion: return "Diffusion";
    // 8a's shift: the amount each repeat comes back by, so the name says where it acts.
    case MorphFX::ParameterId::LoopPitch: return "Loop Pitch";
    // 11a's loop colour: the age of each echo inside the loop.
    case MorphFX::ParameterId::LoopColour: return "Loop Colour";
    case MorphFX::ParameterId::Count: break;
    }
    return {};
}

juce::String PluginProcessor::parameterLabel(MorphFX::ParameterId id)
{
    juce::String label = parameterName(id);
    if (const MorphFX::ParameterInfo* const info = MorphFX::getParameterInfo(id))
    {
        if (juce::String(info->unit).isNotEmpty())
        {
            label << " (" << info->unit << ")";
        }
    }
    return label;
}

juce::String PluginProcessor::parameterText(float value)
{
    // The default formatting for an AudioParameterFloat is the raw float, which a
    // host showed as "632.4555054" - more digits than a text box or a value column
    // can hold. Two decimals is what the range widths warrant, and the unit is on
    // the parameter's label, so the number alone is the text.
    return juce::String(value, 2);
}

juce::String PluginProcessor::envelopeDestinationName(int destination)
{
    switch (static_cast<MorphFX::EnvelopeDestination>(destination))
    {
    case MorphFX::EnvelopeDestination::None: return "None";
    case MorphFX::EnvelopeDestination::LfoDepth: return "LFO Depth";
    case MorphFX::EnvelopeDestination::Lfo2Depth: return "LFO 2 Depth";
    case MorphFX::EnvelopeDestination::FeedbackA: return "Feedback A";
    case MorphFX::EnvelopeDestination::FeedbackB: return "Feedback B";
    case MorphFX::EnvelopeDestination::CrossFeedback: return "Cross Feedback";
    case MorphFX::EnvelopeDestination::FilterCutoff: return "Filter Cutoff";
    case MorphFX::EnvelopeDestination::EchoFxLevel: return "Echo FX";
    case MorphFX::EnvelopeDestination::ModFxLevel: return "Mod FX";
    }
    // A destination outside the enum has no name; None is what the engine would do with it.
    return "None";
}

juce::String PluginProcessor::filterTypeName(int type)
{
    switch (type)
    {
    case 0: return "Low-pass";
    case 1: return "High-pass";
    case 2: return "Band-pass";
    }
    // A type outside the three is low-pass, the direction the engine clamps in.
    return "Low-pass";
}

juce::String PluginProcessor::routingModeName(int mode)
{
    switch (static_cast<MorphFX::RoutingMode>(mode))
    {
    case MorphFX::RoutingMode::Stereo: return "Stereo";
    case MorphFX::RoutingMode::PingPong: return "Ping-pong";
    case MorphFX::RoutingMode::Mono: return "Mono";
    case MorphFX::RoutingMode::Count: break;
    }
    // A value outside the three is Stereo, the direction the engine clamps in.
    return "Stereo";
}

juce::String PluginProcessor::tapDivisionName(int choice)
{
    // The table is the core's, so the list, the host's text and the pick cannot drift; a value
    // outside it names Row, the direction the core clamps in.
    return MorphFX::kTapDivisions[MorphFX::nearestTapDivision(static_cast<float>(choice))].name;
}

juce::String PluginProcessor::loopPitchName(int semitones)
{
    return (semitones > 0 ? "+" : "") + juce::String(semitones);
}

juce::String PluginProcessor::previewEndName(int value)
{
    switch (value)
    {
    case 1: return "A";
    case 2: return "B";
    default: break;
    }
    // Off is the value the parameter ships at: anything else reads as the pair, which is what
    // the block publishes when the parameter names no end.
    return "Off";
}

juce::String PluginProcessor::morphCurveFamilyName(int family)
{
    switch (static_cast<MorphFX::MorphCurveFamily>(family))
    {
    case MorphFX::MorphCurveFamily::Power: return "Power";
    case MorphFX::MorphCurveFamily::Smooth: return "Smooth";
    case MorphFX::MorphCurveFamily::Count: break;
    }
    // A value outside the two names is the power law, the direction the core clamps in.
    return "Power";
}

juce::String PluginProcessor::moduleLabel(MorphFX::ModuleType module)
{
    switch (module)
    {
    case MorphFX::ModuleType::DelayA: return "Delay A";
    case MorphFX::ModuleType::DelayB: return "Delay B";
    case MorphFX::ModuleType::CrossFeedback: return "Cross feedback";
    case MorphFX::ModuleType::Lfo: return "LFO";
    case MorphFX::ModuleType::Filter: return "Filter";
    case MorphFX::ModuleType::TapDelay: return "Tap delay";
    case MorphFX::ModuleType::Reverb: return "Reverb";
    case MorphFX::ModuleType::Pitch: return "Pitch";
    case MorphFX::ModuleType::Count: break;
    }
    return {};
}

juce::String PluginProcessor::parameterText(MorphFX::ParameterId id, float value)
{
    if (id == MorphFX::ParameterId::EnvelopeDestination)
    {
        return envelopeDestinationName(static_cast<int>(std::lround(value)));
    }
    if (id == MorphFX::ParameterId::FilterType)
    {
        return filterTypeName(static_cast<int>(std::lround(value)));
    }
    if (id == MorphFX::ParameterId::MorphCurveType)
    {
        return morphCurveFamilyName(static_cast<int>(std::lround(value)));
    }
    if (id == MorphFX::ParameterId::Preview)
    {
        return previewEndName(static_cast<int>(std::lround(value)));
    }
    if (id == MorphFX::ParameterId::TempoSource)
    {
        // The switch is a name, not a number: a host's column and a typed value say which
        // source the session follows.
        return MorphFX::tempoSourceName(MorphFX::tempoSourceFromValue(value));
    }
    if (id == MorphFX::ParameterId::SequencerOn || id == MorphFX::ParameterId::FreezeA ||
        id == MorphFX::ParameterId::FreezeB || id == MorphFX::ParameterId::MuteA ||
        id == MorphFX::ParameterId::MuteB || isEchoGateSwitch(id))
    {
        // A switch reads as a word: a host's value column showing "1.00" says nothing about
        // whether the pattern is running, an end is holding, or the wet passes the gate.
        return value >= 0.5f ? "On" : "Off";
    }
    if (id == MorphFX::ParameterId::RoutingMode)
    {
        // A mode is a word: "1.00" says nothing about where the repeats leave.
        return routingModeName(static_cast<int>(std::lround(value)));
    }
    if (id == MorphFX::ParameterId::TapDivision)
    {
        // The picker's name, not the index: "1/8" is the division both of the end's echoes
        // take, and a value between two choices names the choice the picker shows.
        return tapDivisionName(static_cast<int>(std::lround(value)));
    }
    if (id == MorphFX::ParameterId::LoopColour)
    {
        // The list's nearest stop, not the number: a host's column and the window agree
        // even while a morph keeps a fractional value between two stops.
        return MorphFX::loopColourName(value);
    }
    if (id == MorphFX::ParameterId::LfoDivision)
    {
        // The box's name, not the index: "1/4" is the division a cycle spans, and a value
        // between two choices still names the choice the box shows.
        return MorphFX::kLfoDivisions[MorphFX::nearestLfoDivision(value)].name;
    }
    if (id == MorphFX::ParameterId::SequencerLengthBeats ||
        id == MorphFX::ParameterId::EchoGateLengthBeats)
    {
        // The picker's name, not the beat count: the page offers divisions, and a host's value
        // column should read the one a step spans. A value between two choices still names the
        // choice the picker shows.
        return MorphFX::kSequencerDivisions[MorphFX::nearestSequencerDivision(value)].name;
    }
    return parameterText(value);
}

float PluginProcessor::parameterValueFromText(MorphFX::ParameterId id, const juce::String& text)
{
    if (id == MorphFX::ParameterId::EnvelopeDestination)
    {
        for (int i = 0; i < static_cast<int>(MorphFX::kEnvelopeDestinationCount); ++i)
        {
            if (text.trim().equalsIgnoreCase(envelopeDestinationName(i)))
            {
                return static_cast<float>(i);
            }
        }
    }
    if (id == MorphFX::ParameterId::FilterType)
    {
        for (int i = 0; i < 3; ++i)
        {
            if (text.trim().equalsIgnoreCase(filterTypeName(i)))
            {
                return static_cast<float>(i);
            }
        }
    }
    if (id == MorphFX::ParameterId::MorphCurveType)
    {
        for (int i = 0; i < static_cast<int>(MorphFX::MorphCurveFamily::Count); ++i)
        {
            if (text.trim().equalsIgnoreCase(morphCurveFamilyName(i)))
            {
                return static_cast<float>(i);
            }
        }
    }
    if (id == MorphFX::ParameterId::Preview)
    {
        for (int i = 0; i <= 2; ++i)
        {
            if (text.trim().equalsIgnoreCase(previewEndName(i)))
            {
                return static_cast<float>(i);
            }
        }
    }
    if (id == MorphFX::ParameterId::TempoSource)
    {
        for (int i = 0; i < static_cast<int>(MorphFX::TempoSource::Count); ++i)
        {
            if (text.trim().equalsIgnoreCase(
                    MorphFX::tempoSourceName(static_cast<MorphFX::TempoSource>(i))))
            {
                return static_cast<float>(i);
            }
        }
    }
    if (id == MorphFX::ParameterId::RoutingMode)
    {
        for (int i = 0; i < static_cast<int>(MorphFX::kRoutingModeCount); ++i)
        {
            if (text.trim().equalsIgnoreCase(routingModeName(i)))
            {
                return static_cast<float>(i);
            }
        }
    }
    if (id == MorphFX::ParameterId::TapDivision)
    {
        for (int i = 0; i < MorphFX::kTapDivisionCount; ++i)
        {
            if (text.trim().equalsIgnoreCase(MorphFX::kTapDivisions[i].name))
            {
                return static_cast<float>(i);
            }
        }
    }
    if (id == MorphFX::ParameterId::LoopColour)
    {
        for (const auto& stop : MorphFX::kLoopColourStops)
        {
            if (text.trim().equalsIgnoreCase(stop.name))
            {
                return stop.value;
            }
        }
    }
    if (id == MorphFX::ParameterId::SequencerOn || id == MorphFX::ParameterId::FreezeA ||
        id == MorphFX::ParameterId::FreezeB || id == MorphFX::ParameterId::MuteA ||
        id == MorphFX::ParameterId::MuteB || isEchoGateSwitch(id))
    {
        if (text.trim().equalsIgnoreCase("On"))
        {
            return 1.0f;
        }
        if (text.trim().equalsIgnoreCase("Off"))
        {
            return 0.0f;
        }
    }
    if (id == MorphFX::ParameterId::SequencerLengthBeats ||
        id == MorphFX::ParameterId::EchoGateLengthBeats)
    {
        for (const auto& division : MorphFX::kSequencerDivisions)
        {
            if (text.trim().equalsIgnoreCase(division.name))
            {
                return division.beats;
            }
        }
    }
    if (id == MorphFX::ParameterId::LfoDivision)
    {
        for (int i = 0; i < MorphFX::kLfoDivisionCount; ++i)
        {
            if (text.trim().equalsIgnoreCase(MorphFX::kLfoDivisions[i].name))
            {
                return static_cast<float>(i);
            }
        }
    }
    // Everything else - and a destination entered as a number - is the plain float the
    // parameter's own range converts.
    return text.getFloatValue();
}

juce::AudioProcessorValueTreeState::ParameterLayout PluginProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    const auto add = [&layout](const juce::String& id, const juce::String& name,
                               MorphFX::ParameterId parameter, float defaultValue) {
        const MorphFX::ParameterInfo* const info = MorphFX::getParameterInfo(parameter);
        jassert(info != nullptr);
        jassert(defaultValue >= info->minValue && defaultValue <= info->maxValue);

        // The host's 0..1 travel comes from the core's own mapping, not from a range
        // built here: the curve a host draws an automation lane on has to be the one
        // normaliseParameter() reports, or the two disagree about what 0.5 means.
        const juce::NormalisableRange<float> range(
            info->minValue, info->maxValue,
            [parameter](float, float, float unit) {
                return MorphFX::denormaliseParameter(parameter, unit);
            },
            [parameter](float, float, float value) {
                return MorphFX::normaliseParameter(parameter, value);
            });
        const juce::AudioParameterFloatAttributes attributes =
            juce::AudioParameterFloatAttributes()
                .withLabel(info->unit)
                // Now that the text is rounded, a string typed back in has to be
                // honoured too, or a host's value entry would set something the
                // text cannot display.
                .withStringFromValueFunction([parameter](float value, int) {
                    return PluginProcessor::parameterText(parameter, value);
                })
                .withValueFromStringFunction([parameter](const juce::String& text) {
                    return PluginProcessor::parameterValueFromText(parameter, text);
                });
        if (parameter == MorphFX::ParameterId::MorphPosition)
        {
            layout.add(std::make_unique<AtomicPositionParameter>(
                juce::ParameterID{id, 1}, name, range, defaultValue, attributes));
        }
        else
        {
            layout.add(std::make_unique<juce::AudioParameterFloat>(
                juce::ParameterID{id, 1}, name, range, defaultValue, attributes));
        }
    };

    for (const MorphFX::ParameterId id : {MorphFX::ParameterId::MorphPosition,
                                          MorphFX::ParameterId::MorphCurve,
                                          MorphFX::ParameterId::MorphCurveType,
                                          MorphFX::ParameterId::MorphDurationMs,
                                          MorphFX::ParameterId::MorphDurationBeats})
    {
        add(parameterId(id), parameterName(id), id,
            MorphFX::getParameterInfo(id)->defaultValue);
    }

    // The preview (Phase 1.4) sits beside the morph controls in the host's list, because it
    // answers the same question - where the sound is - and a host has to be able to reach it:
    // a hosted binary hands a check its own window, not this plugin's editor, so a button alone
    // would be a sound only a person could prove.
    const MorphFX::ParameterId preview = MorphFX::ParameterId::Preview;
    add(parameterId(preview), parameterName(preview), preview, 0.0f);

    // The tap tempo (Phase 2.2) sits beside them, for the same reason and with one more: it
    // is the only way a host can tap, and resolveEchoesAt() writes it back, so the value a
    // host reads is always the tempo the divisions were resolved at.
    const MorphFX::ParameterId tapTempo = MorphFX::ParameterId::TapTempoBpm;
    add(parameterId(tapTempo), parameterName(tapTempo), tapTempo,
        MorphFX::getParameterInfo(tapTempo)->defaultValue);

    // The tempo source (M3) sits beside the tap tempo it can choose: a session control, so a
    // host can reach it and the project saves it, while a preset does not carry it.
    const MorphFX::ParameterId tempoSource = MorphFX::ParameterId::TempoSource;
    add(parameterId(tempoSource), parameterName(tempoSource), tempoSource,
        MorphFX::getParameterInfo(tempoSource)->defaultValue);

    // The morph sequencer's ten controls (3.3) sit beside the morph controls they drive, so a
    // host reaches the pattern the same way it reaches Position. They are pair controls, added
    // once: a program parameter belongs to an end, a step of the pattern belongs to the pair.
    for (const MorphFX::ParameterId id : kSequencerParameters)
    {
        add(parameterId(id), parameterName(id), id, MorphFX::getParameterInfo(id)->defaultValue);
    }

    // The two freeze switches (4.1) sit beside them: a performance action a host has to be
    // able to reach, and one that belongs to neither end's program row.
    for (const MorphFX::ParameterId id : kFreezeParameters)
    {
        add(parameterId(id), parameterName(id), id,
            MorphFX::getParameterInfo(id)->defaultValue);
    }

    // The two mute switches (4.6) are pair controls beside them: each turns one end's return
    // off, so a host can take an end out of the blend the way this window's buttons do.
    for (const MorphFX::ParameterId id : kMuteParameters)
    {
        add(parameterId(id), parameterName(id), id,
            MorphFX::getParameterInfo(id)->defaultValue);
    }

    // The ducking depth (4.2) is a pair control too: there is one wet return, so there is one
    // depth for the input to lower it by.
    const MorphFX::ParameterId ducking = MorphFX::ParameterId::Ducking;
    add(parameterId(ducking), parameterName(ducking), ducking,
        MorphFX::getParameterInfo(ducking)->defaultValue);

    // The pair's output trim (6.2) stands beside it: the duck is the wet's level under the
    // input, and this is the level everything leaves at. A host reaches it like any pair
    // control, and a preset does not carry it, because it is the session's monitor level
    // rather than a value of the patch.
    const MorphFX::ParameterId outputTrim = MorphFX::ParameterId::OutputTrim;
    add(parameterId(outputTrim), parameterName(outputTrim), outputTrim,
        MorphFX::getParameterInfo(outputTrim)->defaultValue);

    // The wet return's tone tilt (7.1) is a pair control beside them: there is one wet return,
    // and the control shapes all of it - both ends, the tap and the room - while the dry stays
    // as it arrived.
    const MorphFX::ParameterId wetTilt = MorphFX::ParameterId::WetTilt;
    add(parameterId(wetTilt), parameterName(wetTilt), wetTilt,
        MorphFX::getParameterInfo(wetTilt)->defaultValue);

    // The LFO's division (4.3) is a pair control beside them: one cycle per division at the
    // tempo in force, and Rate - its 0 - leaves the Hz control in charge for either end.
    const MorphFX::ParameterId lfoDivision = MorphFX::ParameterId::LfoDivision;
    add(parameterId(lfoDivision), parameterName(lfoDivision), lfoDivision,
        MorphFX::getParameterInfo(lfoDivision)->defaultValue);

    // The gesture's two switches (4.4) are pair controls beside them: a sweep of Position
    // belongs to the pair, and a host has to reach both the capture and the replay.
    for (const MorphFX::ParameterId id :
         {MorphFX::ParameterId::GestureRecord, MorphFX::ParameterId::GesturePlay})
    {
        add(parameterId(id), parameterName(id), id,
            MorphFX::getParameterInfo(id)->defaultValue);
    }

    // The drift autopilot's two controls (12.2) are pair controls beside the gesture: they
    // move the pair's Position, so a host reaches both the depth and the speed.
    for (const MorphFX::ParameterId id :
         {MorphFX::ParameterId::DriftDepth, MorphFX::ParameterId::DriftSpeed})
    {
        add(parameterId(id), parameterName(id), id,
            MorphFX::getParameterInfo(id)->defaultValue);
    }

    // Echo swing (13.1) is a pair control beside them: one dial shapes the pair's repeats,
    // so a host reaches it once and the project saves it.
    const MorphFX::ParameterId echoSwing = MorphFX::ParameterId::EchoSwing;
    add(parameterId(echoSwing), parameterName(echoSwing), echoSwing,
        MorphFX::getParameterInfo(echoSwing)->defaultValue);

    // Tape stop (14.1) is a pair control beside it: one held action shapes the pair's wet
    // return, so a host reaches it once and a project saves its released state.
    const MorphFX::ParameterId tapeStop = MorphFX::ParameterId::TapeStop;
    add(parameterId(tapeStop), parameterName(tapeStop), tapeStop,
        MorphFX::getParameterInfo(tapeStop)->defaultValue);

    // The echo rhythm gate's ten controls (16.1) sit beside the sequencer's pattern: they are
    // pair controls added once, so a host reaches the gate the same way it reaches the
    // sequencer's steps.
    for (const MorphFX::ParameterId id : kEchoGateParameters)
    {
        add(parameterId(id), parameterName(id), id, MorphFX::getParameterInfo(id)->defaultValue);
    }

    // The reverse echo's two controls (17.1) are pair controls beside the gate: one amount for
    // each physical echo path, so a host reaches each path once and a project saves both.
    for (const MorphFX::ParameterId id : kReverseParameters)
    {
        add(parameterId(id), parameterName(id), id, MorphFX::getParameterInfo(id)->defaultValue);
    }

    // Both lists are exposed as the same A/B pair. The split is the editor's and the
    // preset document's, not the host's: a Modern control automates and saves like any
    // other parameter, and only kProgramParameters defines a Classic program row.
    const auto addSides = [&add](const auto& ids) {
        for (const MorphFX::ParameterId id : ids)
        {
            for (const char side : {'a', 'b'})
            {
                const juce::String prefix(side == 'a' ? "A: " : "B: ");
                add(programParameterId(id, side), prefix + parameterName(id), id,
                    defaultForSide(id, side));
            }
        }
    };
    addSides(kProgramParameters);
    addSides(kModernParameters);

    return layout;
}

void PluginProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    // A gesture saved at a known rate and loaded before the device rate was known is scaled
    // once, here, at the rate the session actually runs.
    if (m_gestureRatePending > 0.0 && sampleRate > 0.0)
    {
        m_morph.rescaleGesture(sampleRate / m_gestureRatePending);
        m_gestureRatePending = 0.0;
    }
    // The engine is about to be built from the configurations, so bring the message copy up
    // to the parameters the host holds now.
    publishConfigurationsFromParameters();
    m_numChannels = juce::jmax(1, getTotalNumOutputChannels());
    m_interleaved.assign(static_cast<std::size_t>(juce::jmax(1, samplesPerBlock)) *
                             static_cast<std::size_t>(m_numChannels),
                         0.0f);
    m_interleavedKey.assign(m_interleaved.size(), 0.0f);
    // The clock (M1) starts from nothing: the first message only starts the count.
    m_lastClockFrame = -1;
    m_clockFrame = 0;
    m_clockIntervalCount = 0;
    m_clockIntervalIndex = 0;
    m_clockIntervalFrames.store(0.0, std::memory_order_relaxed);
    m_clockPending.store(false, std::memory_order_relaxed);
    m_hasHostTempo.store(false, std::memory_order_relaxed);
    m_clockTicks = 0;
    m_clockPlaying = false;
    m_hasClockTransport = false;
    m_clockSampleRate = sampleRate;
    // The configurations go in before create() so the engine prepares the patch rather than
    // whatever the targets happened to hold: a project that opens with pitch engaged starts at
    // its own level instead of ramping up from 0, and the figure published below is the patch's
    // and not the defaults'.
    // create() and the pair's prepare() allocate, and are the only places in the adapter that
    // do; they run on the host's prepare, never in processBlock(). Both build the set the
    // position names (S12a), read from the parameter so a restored project's position is
    // honoured before the first block. A refused format or set leaves the engine as it was,
    // and the host has already chosen the rate, so the log line is the only place a refusal
    // can be reported.
    // The set the sound names rather than only the one Position names: a project that opens
    // with an end previewed has to prepare that end's set, or the first block would fade into
    // it.
    const float preparedPosition = soundingPosition();
    m_morph.setPreviewPosition(previewedEnd() != 0 ? preparedPosition : -1.0f);
    const MorphFX::GraphTopology preparedSet = m_morph.topologyAt(preparedPosition);
    const bool twoSets = m_morph.getTopologyA() != m_morph.getTopologyB();
    m_refusedSetLogged = false;
    if (twoSets)
    {
        // Two sets: the pair renders, and a crossing between the ends changes the graph in
        // place (S12b). The single engine is released so a project never pays for both.
        m_engine.release();
        if (!m_graphs.prepare(static_cast<int>(sampleRate), samplesPerBlock, m_numChannels,
                              preparedSet, m_morph.configurationAt(preparedPosition),
                              endOf(preparedSet)))
        {
            reportRefusedPrepare(sampleRate);
        }
    }
    else
    {
        m_graphs.release();
        // The configurations go in before create() so the engine prepares the patch rather than
        // whatever the targets happened to hold: a project that opens with pitch engaged starts
        // at its own level instead of ramping up from 0.
        m_morph.apply(m_engine);
        if (!m_engine.create(static_cast<int>(sampleRate), samplesPerBlock, m_numChannels,
                             preparedSet))
        {
            reportRefusedPrepare(sampleRate);
        }
    }

    // The prepared case: a host reads the latency before it runs a block, so an engaged patch
    // has to report its L from here rather than one ramp later. While both graphs sound the
    // pair reports the larger figure (S12b).
    m_appliedLatency = m_graphs.isPrepared() ? m_graphs.getLatencySamples()
                                             : m_engine.getLatencySamples();
    m_pendingLatency.store(m_appliedLatency, std::memory_order_relaxed);
    setLatencySamples(m_appliedLatency);
}

void PluginProcessor::reset()
{
    // The engine clears its delay lines, LFO, filter and modulation buffer, and snaps the
    // smoothed parameters to their current targets so the next block does not glide from
    // the old state. Parameter values live in the tree above it and are untouched: reset
    // is about what the DSP has heard, not what the patch says.
    m_programGlide.store(ProgramGlide::cancel, std::memory_order_relaxed);
    m_engine.reset();
    m_graphs.reset();
    // A locate is not a level: the meter starts its window empty rather than showing the peak
    // of the audio that was playing before it.
    for (auto& peak : m_outputPeak)
    {
        peak.store(0.0f, std::memory_order_relaxed);
    }
}

void PluginProcessor::releaseResources()
{
    stopTimer();
    m_engine.release();
    m_graphs.release();
    m_interleaved.clear();
    m_interleavedKey.clear();
    m_numChannels = 0;
}

void PluginProcessor::reportRefusedPrepare(double sampleRate)
{
    juce::Logger::writeToLog("MorphFX: refused " + juce::String(static_cast<int>(sampleRate)) +
                             " Hz, " + juce::String(m_numChannels) +
                             " channels: over the module budget for its set");
}

void PluginProcessor::adoptGraphFor(float position)
{
    if (!m_graphs.isPrepared())
    {
        return;
    }
    MorphFX::PreparedGraph* const running = m_graphs.incomingGraph();
    if (running == nullptr)
    {
        return;
    }
    const MorphFX::GraphTopology wanted = m_morph.runningTopologyAt(position);
    if (running->topology() == wanted)
    {
        return;
    }
    // One change at a time, and each refusal has its own reason: a publish is waiting, a fade
    // owns the pair, or a finished graph is waiting for the timer - asking in that last case
    // would be counted as a stall. The next block decides again (S12b).
    if (m_graphs.hasPendingChange() || m_graphs.isTransitioning() ||
        m_graphs.hasRetirableGraph())
    {
        return;
    }
    if (MorphFX::validateTopology(wanted) != MorphFX::GraphError::None)
    {
        if (!m_refusedSetLogged)
        {
            m_refusedSetLogged = true;
            juce::Logger::writeToLog(
                "MorphFX: refused a graph change, its set is not one the engine can build");
        }
        return;
    }
    const MorphFX::DiffusionTable table =
        wanted == m_morph.runningTopologyA() ? MorphFX::DiffusionTable::A
                                             : MorphFX::DiffusionTable::B;
    if (!m_graphs.beginChange(wanted, m_morph.runningConfigurationAt(position), table))
    {
        return;
    }
    // A set the engine could build ends the episode, so a later refusal is a new trace rather
    // than silence for the rest of the session.
    m_refusedSetLogged = false;
    // A timed move fades over the share of its duration the crossing has left - the duration
    // the move is taking, beats or milliseconds (2.3), so the fade and the glide agree; a jump
    // fades over 20 ms, the shortest ramp any control uses, so a jump is a short fade rather
    // than a click.
    float fadeMs = 20.0f;
    if (m_morph.isMorphing())
    {
        const float span = std::fabs(m_morph.getTarget() - m_morph.getPosition());
        fadeMs = std::max(20.0f, renderEngine().morphDurationMs() * span);
    }
    m_graphs.startTransition(1.0f, fadeMs);
    // Not startTimer(): this runs on the audio thread when processBlock() publishes, and
    // startTimer() takes a lock and can allocate. The async update already exists for the
    // latency change, and it starts the timer on the message thread instead.
    triggerAsyncUpdate();
}

void PluginProcessor::timerCallback()
{
    // The graph the fade replaced is freed here, on the message thread, once the audio thread
    // has finished with it. While a fade is still running the timer keeps polling; with
    // nothing left due it stops itself (S12b).
    m_graphs.collectRetired();
    if (!m_graphs.hasRetirableGraph() && !m_graphs.isTransitioning() &&
        !m_graphs.hasPendingChange())
    {
        stopTimer();
    }
}

bool PluginProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
    {
        return false;
    }
    if (layouts.getMainInputChannelSet() != out)
    {
        return false;
    }
    // The key (6.1) is an input bus of its own: off, or one or two channels. Its width is not
    // tied to the main input's, because a host can key a stereo track from a mono bus and the
    // other way round; the adapter reads whichever channels the host supplies.
    if (layouts.inputBuses.size() > 1)
    {
        const auto& key = layouts.inputBuses.getReference(1);
        if (!key.isDisabled() && key != juce::AudioChannelSet::mono() &&
            key != juce::AudioChannelSet::stereo())
        {
            return false;
        }
    }
    return true;
}

int PluginProcessor::getNumPrograms()
{
    return getNumFactoryPrograms();
}

int PluginProcessor::getCurrentProgram()
{
    return m_currentProgram.load(std::memory_order_relaxed);
}

const juce::String PluginProcessor::getProgramName(int index)
{
    if (!juce::isPositiveAndBelow(index, getNumPrograms()))
    {
        return {};
    }
    const juce::ScopedLock lock(m_programNameLock);
    if (juce::isPositiveAndBelow(index, m_programNames.size()) &&
        m_programNames[index].isNotEmpty())
    {
        return m_programNames[index];
    }
    return programs()[static_cast<std::size_t>(index)].name;
}

int PluginProcessor::listVersion() const
{
    return m_listVersion.load(std::memory_order_relaxed);
}

void PluginProcessor::changeProgramName(int index, const juce::String& newName)
{
    if (!juce::isPositiveAndBelow(index, getNumPrograms()))
    {
        return;
    }

    // A row starts with the name this build gives it. A player owns it from then on: the name
    // is kept beside the values and travels in the state, and an empty name gives the row back
    // its own. The values do not move - a rename names the row, it does not select it - so the
    // sound behind the name is the one the row already played.
    const juce::String name = newName.trim().substring(0, kProgramNameLength);
    {
        const juce::ScopedLock lock(m_programNameLock);
        while (m_programNames.size() < getNumPrograms())
        {
            m_programNames.add({});
        }
        if (m_programNames[index] == name)
        {
            return;
        }
        m_programNames.set(index, name);
    }
    m_listVersion.fetch_add(1, std::memory_order_relaxed);

    // A host's program list is a cache of these names, so the rename has to be announced: a
    // reader that never hears of it keeps listing the row under its old name.
    updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withProgramChanged(true));
}

void PluginProcessor::setCurrentProgram(int index)
{
    if (!juce::isPositiveAndBelow(index, getNumPrograms()))
    {
        return;
    }

    // A host can deliver a program change from its audio thread when it automates the Program
    // parameter. Writing parameters, strings and host notifications belongs to the message
    // thread, so record the request here and let handleAsyncUpdate() apply it.
    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr &&
        !juce::MessageManager::existsAndIsCurrentThread())
    {
        m_pendingProgram.store(index, std::memory_order_relaxed);
        triggerAsyncUpdate();
        return;
    }

    // A row is what plays now, so the pair is no longer the one two files built and no longer
    // the document that names a row of its own (3.1).
    m_pairFromFiles = false;
    setUserRowName({});

    // A program change is heard over the morph Duration rather than as a step (3.2). The
    // block that follows takes the pair that is playing as the glide's source before it folds
    // this row into the configurations; before any block has played there is no pair to glide
    // from, so the first block lands this row instead.
    m_programGlide.store(ProgramGlide::start, std::memory_order_relaxed);

    // A program is written into the parameters, the same values automation writes, so
    // the host, the editor and the DSP read one copy and there is nothing to keep in
    // step. Measured through JUCE's VST3 hosting, a selection arrives on the message
    // thread from the edit controller's program parameter, outside processBlock(); a
    // host that automates the Program parameter instead delivers it from a block. This
    // stores an atomic and writes parameters either way, and takes no lock of its own.
    const Program& program = programs()[static_cast<std::size_t>(index)];
    const float* values = program.values.data();
    for (std::size_t side = 0; side < 2; ++side)
    {
        for (std::size_t i = 0; i < kProgramParameterCount; ++i)
        {
            if (auto* parameter = m_programParameters[side][i])
            {
                parameter->setValueNotifyingHost(MorphFX::normaliseParameter(
                    kProgramParameters[i],
                    values[side * kProgramParameterCount + i]));
            }
        }
    }

    // A program's echo divisions resolve against the tempo in force now; a row without
    // divisions keeps the milliseconds it stores, which is the free mode D7 leaves open.
    const double bpm = m_hostBpm.load(std::memory_order_relaxed);
    writeDelayDivisions(program.divisions, bpm, false, 0.0);
    recordTempoInForce(bpm);

    // The row's two rates are the pair's morph timing: the duration and the curve the
    // controller reads, which nothing in the audio path writes. A row without rates sets no
    // timing and leaves the control where the host or the user put it - the free case a
    // division of 0 leaves open too.
    if (program.morphRates[0] > 0 && program.morphRates[1] > 0)
    {
        writeMorphTiming(program.morphRates[0], program.morphRates[1]);
    }

    m_currentProgram.store(index, std::memory_order_relaxed);

    // The ends now hold a row from the table, not a slot from the bank and not an imported
    // pair: whatever pairing was recorded no longer names what is playing.
    clearRegisterPairing();
    m_importedEnd[0].store(false, std::memory_order_relaxed);
    m_importedEnd[1].store(false, std::memory_order_relaxed);
}

int PluginProcessor::getNumFactoryPrograms() const
{
    return static_cast<int>(programs().size());
}

PluginProcessor::MorphTiming PluginProcessor::morphTiming(int rateA, int rateB)
{
    // D6: a rate is a ramp time, 10 s at 1 down to 0.01 s at 64 - three decades over the
    // panel. A rate off the panel cannot be a panel value, so it reads as the nearest end.
    const auto rampSeconds = [](int rate) {
        const double value = static_cast<double>(juce::jlimit(1, 64, rate));
        return std::pow(10.0, 1.0 - 3.0 * (value - 1.0) / 63.0);
    };

    const double leavingA = rampSeconds(rateA);
    const double arrivingB = rampSeconds(rateB);
    const double total = leavingA + arrivingB;
    const double tau = leavingA / total;

    // The curve is the power skew that crosses halfway at `tau`. The control spans exponents
    // 4 to 1/4, so an asymmetry outside tau 0.159-0.841 clamps rather than extrapolating.
    const double curve = tau < 0.5
                             ? 0.5 + (std::log(0.5) / std::log(1.0 - tau) - 1.0) / 6.0
                             : 0.5 - (std::log(0.5) / std::log(tau) - 1.0) / 6.0;

    // The duration needs no clamp: two ramps sum to at least 20 ms and at most 20 s, which is
    // inside the parameter's own 1-30000 ms.
    return {static_cast<float>(1000.0 * total),
            juce::jlimit(0.0f, 1.0f, static_cast<float>(curve))};
}

PluginProcessor::MorphRates PluginProcessor::morphRates(float durationMs, float curve)
{
    const double total = static_cast<double>(durationMs) / 1000.0;
    // D6 sums two ramps of 0.01-10 s, and the curve's skew only spans the asymmetry window.
    // Outside that span no pair of panel rates produced the timing.
    if (!std::isfinite(total) || !std::isfinite(curve) || total < 0.02 || total > 20.0)
    {
        return {};
    }

    // Invert the curve: it gives the fraction of the travel spent leaving A, on both sides of
    // the halfway point. The two branch formulas are `morphTiming`'s solved for tau, and a
    // finite curve in 0-1 keeps tau inside the asymmetry window (0.159-0.841), so neither rate
    // can come out as a zero-length ramp.
    const double c = static_cast<double>(juce::jlimit(0.0f, 1.0f, curve));
    const double tau = c >= 0.5 ? 1.0 - std::pow(0.5, 1.0 / (1.0 + 6.0 * (c - 0.5)))
                                : std::pow(0.5, 1.0 / (1.0 + 6.0 * (0.5 - c)));

    const auto rateOf = [](double seconds) {
        return juce::jlimit(1, 64, juce::roundToInt(22.0 - 21.0 * std::log10(seconds)));
    };

    MorphRates rates;
    rates.a = rateOf(tau * total);
    rates.b = rateOf((1.0 - tau) * total);

    // Only a timing the recovered pair reproduces is a rate pair; a timing between steps (an
    // imported document, a hand-set control) has no rate and must not store a nearby one. The
    // tolerance is float resolution, far below the roughly 4.7% one rate step moves a ramp.
    const MorphTiming reproduced = morphTiming(rates.a, rates.b);
    if (std::abs(reproduced.durationMs - durationMs) > 0.1f ||
        std::abs(reproduced.curve - curve) > 1.0e-4f)
    {
        return {};
    }
    return rates;
}

void PluginProcessor::writeMorphTiming(int rateA, int rateB)
{
    const MorphTiming timing = morphTiming(rateA, rateB);
    // The family is written with the timing: a program's two rates name the power skew, so a
    // load restores the family that law belongs to. D11's rule - a load is authoritative for
    // the morph's timing - now covers the family beside the curve it refines.
    const std::array<MorphFX::ParameterId, 3> ids{MorphFX::ParameterId::MorphDurationMs,
                                                 MorphFX::ParameterId::MorphCurve,
                                                 MorphFX::ParameterId::MorphCurveType};
    const std::array<float, 3> derived{timing.durationMs, timing.curve,
                                       static_cast<float>(MorphFX::MorphCurveFamily::Power)};
    for (std::size_t i = 0; i < ids.size(); ++i)
    {
        if (auto* parameter = m_state.getParameter(parameterId(ids[i])))
        {
            parameter->setValueNotifyingHost(MorphFX::normaliseParameter(ids[i], derived[i]));
        }
    }
}

void PluginProcessor::writeDelayDivisions(const std::array<int, 4>& divisions, double bpm,
                                          bool isTempoChange, double resolvedBpm)
{
    const std::size_t firstLine = programSlot(MorphFX::ParameterId::DelayTimeAMs);
    const std::size_t secondLine = programSlot(MorphFX::ParameterId::DelayTimeBMs);
    const std::array<MorphFX::ParameterId, 2> lines{MorphFX::ParameterId::DelayTimeAMs,
                                                    MorphFX::ParameterId::DelayTimeBMs};
    const std::array<std::size_t, 2> slots{firstLine, secondLine};

    for (std::size_t side = 0; side < 2; ++side)
    {
        // A tempo change leaves a register-paired end alone: the register is the user's
        // effect, and its milliseconds are not the current program's divisions. An imported
        // pair is the same case for the same reason - its absolute delays are the document,
        // not a row's divisions. A program load passes false: it clears both and has always
        // written both ends.
        if (isTempoChange &&
            (m_registerForSide[side].load(std::memory_order_relaxed) >= 0 ||
             m_importedEnd[side].load(std::memory_order_relaxed)))
        {
            continue;
        }

        // An end's hand-picked division (9.2) is one number for both of its lines, in place of
        // the row's two. Row - 0 - leaves the row's divisions as they are.
        const int picked = pickedDivision(side);

        for (std::size_t line = 0; line < 2; ++line)
        {
            const int division = picked > 0 ? picked : divisions[2 * side + line];
            if (division <= 0)
            {
                continue;
            }

            // A tempo change claims only a line still holding the value the last resolve put
            // there. Anything further off than the normalised-range round trip is the user's
            // hand or a host's automation, and it is left alone until the row is loaded again
            // - which writes every line it divides. This is the free mode D7 leaves open, per
            // line rather than per row. No baseline - a state written before `resolvedBpm`
            // existed - resolves to -1, so the first tempo change writes every divided line.
            const float target = MorphFX::delayMsForDivision(division, bpm);
            const float resolved = MorphFX::delayMsForDivision(division, resolvedBpm);
            const auto& current = (side == 0 ? m_programA : m_programB)[slots[line]];
            const bool holdsResolved =
                resolved <= 0.0f ||
                std::abs(current->load(std::memory_order_relaxed) - resolved) <=
                    1.0e-3f + 1.0e-6f * std::abs(resolved);
            if (isTempoChange && !holdsResolved)
            {
                continue;
            }
            if (auto* parameter = m_programParameters[side][slots[line]])
            {
                parameter->setValueNotifyingHost(MorphFX::normaliseParameter(lines[line], target));
            }
        }
    }
}

void PluginProcessor::parameterChanged(const juce::String& parameterId, float newValue)
{
    juce::ignoreUnused(newValue);
    // Through the same hop the tap's tempo takes: a write of the pick may arrive on the audio
    // thread from automation, and the resolve writes parameters. A write that is not a pick is
    // not ours; the listener is only attached to the two copies.
    for (std::size_t side = 0; side < 2; ++side)
    {
        if (parameterId == programParameterId(MorphFX::ParameterId::TapDivision,
                                              side == 0 ? 'a' : 'b'))
        {
            m_pendingTapDivision[side].store(true, std::memory_order_relaxed);
            triggerAsyncUpdate();
        }
    }
}

void PluginProcessor::resolveTapDivision(char side)
{
    const int which = sideIndex(side);
    if (which < 0)
    {
        return;
    }
    const std::size_t index = static_cast<std::size_t>(which);
    const float ms = MorphFX::delayMsForDivision(
        pickedDivision(index), m_hostBpm.load(std::memory_order_relaxed));
    if (ms <= 0.0f)
    {
        return;
    }

    // Both of the end's echoes take the one division: the row says the two lines relate by one
    // number, and a per-line pick would be a second row's worth of controls.
    for (const MorphFX::ParameterId id : {MorphFX::ParameterId::DelayTimeAMs,
                                          MorphFX::ParameterId::DelayTimeBMs})
    {
        if (auto* const parameter = m_programParameters[index][programSlot(id)])
        {
            parameter->setValueNotifyingHost(MorphFX::normaliseParameter(id, ms));
        }
    }
}

int PluginProcessor::pickedDivision(std::size_t side) const
{
    const std::atomic<float>* const pick =
        (side == 0 ? m_programA : m_programB)[programSlot(MorphFX::ParameterId::TapDivision)];
    return pick != nullptr ? MorphFX::tapDivisionDivisor(pick->load(std::memory_order_relaxed))
                           : 0;
}

void PluginProcessor::setHostTempo(double bpm)
{
    if (bpm <= 0.0)
    {
        return;
    }
    m_hostBpm.store(bpm, std::memory_order_relaxed);
    refreshTempo();
}

void PluginProcessor::refreshTempo()
{
    resolveEchoesAt(m_hostBpm.load(std::memory_order_relaxed));
}

void PluginProcessor::tapTempo()
{
    tapTempo(juce::Time::getMillisecondCounterHiRes());
}

void PluginProcessor::tapTempo(double timeMs)
{
    const double previous = m_lastTapMs;
    m_lastTapMs = timeMs;
    if (previous < 0.0)
    {
        // The first tap starts the count; nothing is resolved from one press.
        return;
    }

    const double interval = timeMs - previous;
    if (interval < kMinTapMs || interval > kMaxTapMs)
    {
        // A double click, or a pause past the source's longest tap: this press is the first
        // of a new count rather than half of a tempo.
        return;
    }

    // A tap pair is a quarter note, so it is a tempo, and it resolves through the path a
    // host's tempo takes: the row's divisions still decide the lines' relationship.
    resolveEchoesAt(60000.0 / interval);
}

void PluginProcessor::publishTapTempo(double bpm)
{
    auto* const parameter =
        m_state.getParameter(parameterId(MorphFX::ParameterId::TapTempoBpm));
    if (parameter == nullptr || bpm <= 0.0)
    {
        return;
    }
    const float value = MorphFX::normaliseParameter(MorphFX::ParameterId::TapTempoBpm,
                                                    static_cast<float>(bpm));
    // A value the parameter already holds is not a change: writing it would make every
    // resolve look like a host's tap to the block that compares this parameter.
    if (std::abs(parameter->getValue() - value) > 1.0e-6f)
    {
        parameter->setValueNotifyingHost(value);
    }
}

void PluginProcessor::recordTempoInForce(double bpm)
{
    m_resolvedBpm.store(bpm, std::memory_order_relaxed);
    // A check that names a tempo has no playhead to hand the block one, so the tempo it names
    // is also the tempo the next block plays at.
    m_blockBpm.store(bpm, std::memory_order_relaxed);
    // The tempo in force is written to its host copy in the same breath: a parameter left on
    // the last tap would claim a tempo the row no longer plays, and would leave a host unable
    // to tap that value again - nothing would look changed to the block.
    publishTapTempo(bpm);
}

void PluginProcessor::resolveEchoesAt(double bpm)
{
    const double previousBpm = m_resolvedBpm.exchange(bpm, std::memory_order_relaxed);
    m_blockBpm.store(bpm, std::memory_order_relaxed);
    // The host's copy of the tempo in force, written before the early return so it is right
    // even when nothing moved: a tap leaves its tempo here, a host's change takes it back.
    publishTapTempo(bpm);
    if (previousBpm == bpm)
    {
        return;
    }

    const int index = m_currentProgram.load(std::memory_order_relaxed);
    if (juce::isPositiveAndBelow(index, getNumPrograms()))
    {
        writeDelayDivisions(programs()[static_cast<std::size_t>(index)].divisions, bpm, true,
                            previousBpm);
    }

    // The bank's echo readings are divisions too: the slots the project does not own follow
    // the new tempo. A playing end's parameters are not rewritten - the write above skipped a
    // paired end - so a re-selection is what makes the re-derived values audible.
    refillShippedRegisters(bpm);
}

void PluginProcessor::resolveBlockTempo(double bpm)
{
    // A host's tempo reaches the delay milliseconds through the message thread, so the block
    // that reads a change would play one more repeat at the tempo the host left. The block
    // resolves the row's divided lines itself, by the rule the message thread uses, and the
    // host's copy of the parameter follows on that thread. Only a change needs this: at the
    // resolved tempo the lines already hold what this would write.
    const int index = m_currentProgram.load(std::memory_order_relaxed);
    const double resolvedBpm = m_resolvedBpm.load(std::memory_order_relaxed);
    if (bpm <= 0.0 || bpm == resolvedBpm ||
        !juce::isPositiveAndBelow(index, getNumPrograms()))
    {
        return;
    }

    const auto& divisions = programs()[static_cast<std::size_t>(index)].divisions;
    const std::array<MorphFX::ParameterId, 2> lines{MorphFX::ParameterId::DelayTimeAMs,
                                                    MorphFX::ParameterId::DelayTimeBMs};
    const std::size_t firstLine = programSlot(MorphFX::ParameterId::DelayTimeAMs);
    for (std::size_t side = 0; side < 2; ++side)
    {
        // The same two cases the message thread's resolve leaves alone: a register's
        // milliseconds are the user's effect, and an imported end's are its document's.
        if (m_registerForSide[side].load(std::memory_order_relaxed) >= 0 ||
            m_importedEnd[side].load(std::memory_order_relaxed))
        {
            continue;
        }

        auto& configuration =
            side == 0 ? m_morph.runningConfigA() : m_morph.runningConfigB();
        const auto& parameters = side == 0 ? m_programA : m_programB;
        // The pick's one division replaces the row's two, so a tempo change keeps the choice.
        const int picked = pickedDivision(side);
        for (std::size_t line = 0; line < 2; ++line)
        {
            const int division = picked > 0 ? picked : divisions[2 * side + line];
            if (division <= 0)
            {
                continue;
            }

            // A line a hand or a host moved since the last resolve is not the row's division,
            // and a tempo change leaves it alone.
            const float resolved = MorphFX::delayMsForDivision(division, resolvedBpm);
            const float current =
                parameters[firstLine + line]->load(std::memory_order_relaxed);
            if (resolved > 0.0f &&
                std::abs(current - resolved) > 1.0e-3f + 1.0e-6f * std::abs(resolved))
            {
                continue;
            }
            configuration.set(lines[line], MorphFX::delayMsForDivision(division, bpm));
        }
    }
}

void PluginProcessor::requestMorphTo(char side)
{
    if (!m_engine.isPrepared() && !m_graphs.isPrepared())
    {
        if (side == 'b')
        {
            m_morph.morphToB(m_engine);
        }
        else
        {
            m_morph.morphToA(m_engine);
        }
        return;
    }
    m_morphRequested.store(side == 'b' ? 1 : 0, std::memory_order_relaxed);
}

void PluginProcessor::startNoteGlide()
{
    // A note is the window's Morph button without a hand (8.1): the audition ends, because a
    // glide and a preview cannot both decide what sounds, and the pair heads for the end it is
    // not at, over the Duration the session holds - milliseconds, or a beat length when the
    // count is above 0. reverse() takes the end a move is heading for as its reference, so a
    // note during a move comes back without a jump.
    if (m_previewValue->load(std::memory_order_relaxed) != 0.0f)
    {
        if (auto* parameter = m_state.getParameter(parameterId(MorphFX::ParameterId::Preview)))
        {
            parameter->setValueNotifyingHost(
                MorphFX::normaliseParameter(MorphFX::ParameterId::Preview, 0.0f));
        }
    }
    if (!m_engine.isPrepared() && !m_graphs.isPrepared())
    {
        // No block can run yet, so the message thread is the only user of the controller.
        m_morph.reverse(getEngine());
    }
    else
    {
        m_reverseRequested.store(true, std::memory_order_relaxed);
    }
}

void PluginProcessor::rememberPositionEcho(float replaced, float written)
{
    const int slot = m_positionEchoNext;
    m_positionEchoNext = (slot + 1 == kPositionEchoCount) ? 0 : slot + 1;
    const std::size_t index = static_cast<std::size_t>(slot);
    const std::uint32_t sequence =
        m_positionEchoSequence[index].load(std::memory_order_relaxed);
    m_positionEchoSequence[index].store(sequence + 1u, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
#if defined(MORPHFX_ECHO_SCAN_TEST)
    if (m_positionEchoTestPause != nullptr)
    {
        m_positionEchoTestPause(slot);
    }
#endif
    m_positionEchoFrames[index].store(m_positionFrame.load(std::memory_order_relaxed),
                                      std::memory_order_relaxed);
    m_positionEchoFrom[index].store(replaced, std::memory_order_relaxed);
    m_positionEchoes[index].store(written, std::memory_order_relaxed);
    m_positionEchoSequence[index].store(sequence + 2u, std::memory_order_release);
}

bool PluginProcessor::isPositionEcho(float replaced, float written) const
{
    const long long now = m_positionFrame.load(std::memory_order_relaxed);
    for (int slot = 0; slot < kPositionEchoCount; ++slot)
    {
        const std::size_t index = static_cast<std::size_t>(slot);
        // Do not spin without limit if the message thread pauses during a slot write.
        constexpr int kMaxEchoReadAttempts = 4;
        for (int attempt = 0; attempt < kMaxEchoReadAttempts; ++attempt)
        {
            const std::uint32_t sequence =
                m_positionEchoSequence[index].load(std::memory_order_acquire);
            if ((sequence & 1u) != 0u)
            {
                continue;
            }
            const float slotWritten = m_positionEchoes[index].load(std::memory_order_relaxed);
            const float slotFrom = m_positionEchoFrom[index].load(std::memory_order_relaxed);
            const long long slotFrame =
                m_positionEchoFrames[index].load(std::memory_order_relaxed);
#if defined(MORPHFX_ECHO_SCAN_TEST)
            if (m_positionEchoScanTestPause != nullptr)
            {
                m_positionEchoScanTestPause(slot);
            }
#endif
            std::atomic_thread_fence(std::memory_order_acquire);
            if (m_positionEchoSequence[index].load(std::memory_order_relaxed) != sequence)
            {
                continue;
            }
            if (slotWritten == written && slotFrom == replaced &&
                now - slotFrame <= kPositionEchoWindowFrames)
            {
                return true;
            }
            break;
        }
    }
    return false;
}

void PluginProcessor::handleAsyncUpdate()
{
    // A CC a player taught (4.1) is written here, on the thread that may write a parameter. A
    // stepped parameter lands on its nearest choice, as a host's own value does.
    for (int cc = 0; cc < kCcCount; ++cc)
    {
        const int value = m_ccPendingValue[cc].exchange(-1, std::memory_order_relaxed);
        if (value < 0)
        {
            continue;
        }
        const int slot = m_ccSlot[cc].load(std::memory_order_relaxed);
        if (slot <= 0 || slot > kLearnSlots || m_learnSlots[slot] == nullptr)
        {
            continue;
        }
        m_learnSlots[slot]->setValueNotifyingHost(static_cast<float>(value) / 127.0f);
    }

    // A program change a host's input carried (4.2) selects its row here, for the reason the
    // CCs above wait for this thread: a row is written into parameters, and that is not the
    // audio thread's work either.
    const int changedProgram = m_pendingProgram.exchange(-1, std::memory_order_relaxed);
    if (changedProgram >= 0)
    {
        setCurrentProgram(changedProgram);
        // The row was chosen by the plugin, not by the host (4.2), so the host does not know
        // its index moved. A host's display reads the index and the name back through the
        // program parameter, and the wrapper refreshes that parameter only when it hears of
        // a program change: without this the display keeps naming the row that played before.
        updateHostDisplay(
            juce::AudioProcessorListener::ChangeDetails().withProgramChanged(true));
    }

    // A note a host's input carried (8.1) starts the pair's glide here, for the reason the
    // program change above waits: the move writes the controller and a parameter.
    if (m_noteGlide.exchange(false, std::memory_order_relaxed))
    {
        startNoteGlide();
    }

    // The position a timed move came to rest at: written here because this is the thread that
    // may write a parameter, and because the block must not (2.3's glide path needs it too).
    // Only while the parameter still holds the value the block was replacing: anything else is
    // a host write that landed after the move settled, and it is the newer position.
    const std::uint64_t pendingPosition =
        m_pendingPosition.exchange(kNoPendingPosition, std::memory_order_acquire);
    if (pendingPosition != kNoPendingPosition)
    {
        const float replacedPosition = replacedOfPositionStep(pendingPosition);
        const float settledPosition = settledOfPositionStep(pendingPosition);
        if (auto* parameter = dynamic_cast<AtomicPositionParameter*>(
                m_state.getParameter(parameterId(MorphFX::ParameterId::MorphPosition))))
        {
            // Compare-and-set closes the check-then-write gap: a host write before it makes
            // the step fail, and a host write after it stores over the settled value.
            if (parameter->compareAndSetDenormalised(replacedPosition, settledPosition))
            {
                const float normalised = MorphFX::normaliseParameter(
                    MorphFX::ParameterId::MorphPosition, settledPosition);
                rememberPositionEcho(replacedPosition, normalised);
                // A host write after the compare-and-set may already have replaced the
                // settled value. Notify with the value the parameter holds now.
                parameter->sendValueChangedMessageToListeners(parameter->getValue());
            }
        }
    }

    // The clock (M1), when a new interval has arrived and the source switch says Clock:
    // the mean of the last beat's intervals is one clock's worth of frames, and 24 clocks are
    // a quarter note. A move of more than half a percent resolves, so a steady clock does not
    // rewrite the divisions on every message.
    const bool clockPending = m_clockPending.exchange(false, std::memory_order_relaxed);
    const bool clockSelected =
        m_tempoSourceValue != nullptr &&
        MorphFX::tempoSourceFromValue(
            m_tempoSourceValue->load(std::memory_order_relaxed)) == MorphFX::TempoSource::Clock;
    if (clockPending && clockSelected)
    {
        const double intervalFrames = m_clockIntervalFrames.load(std::memory_order_relaxed);
        if (intervalFrames > 0.0)
        {
            const double bpm = 60.0 * m_clockSampleRate / (intervalFrames * 24.0);
            const double inForce = m_resolvedBpm.load(std::memory_order_relaxed);
            if (bpm > 0.0 && (inForce <= 0.0 || std::abs(bpm - inForce) / inForce > 0.005))
            {
                m_pendingBpm.store(bpm, std::memory_order_relaxed);
            }
        }
    }

    // The tempo in force, if one was handed over since the last update: the playhead's
    // change or a tap, whichever came last. A latency update arrives here too and leaves the
    // tempo alone, which is what lets a tap outlive it.
    const double pendingBpm = m_pendingBpm.exchange(0.0, std::memory_order_relaxed);
    if (pendingBpm > 0.0)
    {
        resolveEchoesAt(pendingBpm);
    }

    // An end's hand-picked division, if a block saw one change (9.2): the pick writes that
    // end's two delay lines at the tempo in force. The tempo above is resolved first, so a
    // block that saw both lands on the pick's value at the new tempo.
    for (std::size_t side = 0; side < 2; ++side)
    {
        if (m_pendingTapDivision[side].exchange(false, std::memory_order_relaxed))
        {
            resolveTapDivision(side == 0 ? 'a' : 'b');
        }
    }

    // The engine's latency figure, published from the thread the host expects it on: a block
    // late is the cost of not calling setLatencySamples() from processBlock(). It changes when
    // the shifter engages and when it lets go, and the block only queues this when it moves.
    const int latency = m_pendingLatency.load(std::memory_order_relaxed);
    if (latency != m_appliedLatency)
    {
        m_appliedLatency = latency;
        setLatencySamples(latency);
        updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withLatencyChanged(true));
    }

    // The retirement timer, started from the thread that may start it: a block that published
    // a change raises this flag rather than calling startTimer() itself. The timer polls until
    // the publish, the fade and the retirement are all done, then stops in its callback (S12b).
    if ((m_graphs.hasPendingChange() || m_graphs.isTransitioning() ||
         m_graphs.hasRetirableGraph()) &&
        !isTimerRunning())
    {
        startTimer(50);
    }
}

int PluginProcessor::sideIndex(char side)
{
    return side == 'a' ? 0 : (side == 'b' ? 1 : -1);
}

void PluginProcessor::fillRegistersFromPresetDump()
{
    // Every slot back to the preset it ships with, and none of them the user's: a load starts
    // from the build's table, and the state's rows then say which slots the project owns. This
    // is what makes a changed seed table, or a newly verified reading, reach every slot the
    // project never stored into.
    m_registerStored.fill(false);
    refillShippedRegisters(m_hostBpm.load(std::memory_order_relaxed));
}

void PluginProcessor::refillShippedRegisters(double bpm)
{
    for (std::size_t slot = 0; slot < kNumRegisters; ++slot)
    {
        // A stored slot is the user's effect in milliseconds; a tempo change has no claim on
        // it. Only the slots the project does not own follow the build's reading and tempo.
        if (!m_registerStored[slot])
        {
            m_registers[slot] = presetEffect(slot, bpm);
        }
    }
}

PluginProcessor::Register PluginProcessor::shippedRegister(std::size_t slot, double bpm)
{
    return presetEffect(slot, bpm);
}

int PluginProcessor::presetDumpCell(std::size_t slot, PresetControl control)
{
    if (slot >= kPresetDump.size() || controlColumn(control) >= kControlCount)
    {
        return 0;
    }
    return kPresetDump[slot][controlColumn(control)];
}

float PluginProcessor::presetControlValue(PresetControl control, int panelValue, double bpm)
{
    for (const ControlTransfer& transfer : kControlTransfers)
    {
        if (transfer.control != control)
        {
            continue;
        }
        if (transfer.law == TransferLaw::TapDivision)
        {
            // The panel value is the division of a quarter-note tap, so the engine value
            // depends on the tempo in force, not on a fixed curve.
            return MorphFX::delayMsForDivision(panelValue, bpm);
        }
        if (transfer.law == TransferLaw::Rate)
        {
            // A geometric span: panel 1 is 0.1 Hz and panel 22, a third of the way, is 1 Hz,
            // so panel 43 is 10 Hz and 64 would be 100. Both parameters stop at 20 Hz, which
            // is the panel's value 50: the last fifteen readings all play 20 Hz.
            const float hz = static_cast<float>(0.1 * std::pow(1000.0, (panelValue - 1) / 63.0));
            const auto* const info = MorphFX::getParameterInfo(transfer.parameter);
            return juce::jlimit(info->minValue, info->maxValue, hz);
        }
        if (transfer.law == TransferLaw::Depth)
        {
            // D10 keeps DEPTH in milliseconds, and the panel's time-like controls are
            // ratio-like: RATE spans 0.1-100 Hz geometrically and D6 found MORPH A/B geometric
            // in seconds. So both depths span the parameter's own 0.1-2000 ms geometrically -
            // 1 is 0.1 ms, 43 is 73.68 and 64 its 2 s top - where a linear span would play 1A's
            // seeded 28 as 857 ms, a delay sweep rather than the chorus depth that value means.
            // Both endpoints are chosen: the source states no depth value anywhere. The panel
            // is clamped as `feedbackGains` clamps it, so a value no cell can hold still lands
            // inside the parameter's range.
            const int step = juce::jlimit(1, 64, panelValue);
            return static_cast<float>(0.1 * std::pow(20000.0, (step - 1) / 63.0));
        }
        // One law for the four levels: the panel's 1 is the parameter's 0 and its 64 is 1.
        return (static_cast<float>(panelValue) - 1.0f) / 63.0f;
    }
    return -1.0f;
}

float PluginProcessor::resonanceCutoffHz(int panelValue)
{
    // D3's one implemented role: where the source names a filter, a RESONANCE cell is its
    // cutoff. The cutoff parameter is the panel's whole span - 20 Hz at 1 and 20 kHz at 64 - and
    // the law is geometric like the rates, so a third of the way is 200 Hz and two thirds 2 kHz.
    // The panel is clamped as the other panel laws clamp it; no cell can hold a value that needs
    // it, because the dump's cells are 1-64 by construction.
    const int step = juce::jlimit(1, 64, panelValue);
    return static_cast<float>(20.0 * std::pow(1000.0, (step - 1) / 63.0));
}

PluginProcessor::FeedbackGains PluginProcessor::feedbackGains(int feedback1, int feedback2)
{
    // D5: FEEDBACK 1's per-effect meanings - a gain, a total level, an input/feedback mix -
    // collapse to one loop gain, a single pass at the panel's 1 and the engine's 0.90 top at
    // 64. An infinite repeat is unreachable by construction, which is what keeps the loop
    // bounded without the law depending on the engine's limiter.
    const double g = 0.9 * (static_cast<double>(juce::jlimit(1, 64, feedback1)) - 1.0) / 63.0;
    // D4: FEEDBACK 2 is the blend between the two lines' own feedback and the cross-feed,
    // linear across the panel - 1 is all self, 64 all cross.
    const double m = (static_cast<double>(juce::jlimit(1, 64, feedback2)) - 1.0) / 63.0;

    // Both self gains fall together as the blend crosses over, which is the original's
    // behaviour: the two lines are one blend, not two independent gains.
    return {static_cast<float>(g * (1.0 - m)), static_cast<float>(g * m)};
}

bool PluginProcessor::registerIsProvisional(std::size_t slot) const
{
    if (slot >= kNumRegisters || m_registerStored[slot])
    {
        return false;
    }

    // Provisional means a value the slot plays came from the handoff rather than a reading.
    // A level's seed reaches the slot, and so do a rate's and the morph rate's; an echo column
    // does not (a seed's division is speculative), so it is not consulted. The feedbacks are
    // consulted below rather than here: no transfer names them.
    for (const ControlTransfer& transfer : kControlTransfers)
    {
        if (transfer.law == TransferLaw::TapDivision)
        {
            continue;
        }
        const std::size_t column = controlColumn(transfer.control);
        if (kPresetDump[slot][column] == 0 && seedDump()[slot][column] > 0)
        {
            return true;
        }
    }
    // The columns whose law is the pair's, so neither is a control transfer: a seeded
    // FEEDBACK 1 or FEEDBACK 2 now reaches the slot through `feedbackGains()`, and MORPH A/B
    // through the slot's own cell.
    for (const PresetControl control :
         {PresetControl::Feedback1, PresetControl::Feedback2, PresetControl::MorphRate})
    {
        const std::size_t column = controlColumn(control);
        if (kPresetDump[slot][column] == 0 && seedDump()[slot][column] > 0)
        {
            return true;
        }
    }
    // A side the source gives a filter plays a seeded RESONANCE cell through the cutoff law, so
    // that seed reaches the slot too; a side with no role plays neither cell, whatever it holds.
    const ResonanceAssignment& resonance = sideResonance(slot);
    const auto seededRoleReachesSlot = [&](PresetControl control, ResonanceRole role) {
        const std::size_t column = controlColumn(control);
        return role != ResonanceRole::None && kPresetDump[slot][column] == 0 &&
               seedDump()[slot][column] > 0;
    };
    return seededRoleReachesSlot(PresetControl::Resonance1, resonance.resonance1) ||
           seededRoleReachesSlot(PresetControl::Resonance2, resonance.resonance2);
}

bool PluginProcessor::registerRateIsClamped(std::size_t slot) const
{
    if (slot >= kNumRegisters)
    {
        return false;
    }

    // D9 keeps the LFO's 20 Hz top, and the panel reading that reaches it is RATE above 49:
    // the panel has no value that names 20 Hz itself - 49 is 19.3 Hz and 50 is the clamp - so
    // a slot whose LFO sits at the top is playing a clamped reading. The two rates are read
    // from the slot whenever the flag is asked for, so a reading later filled into the table,
    // or an effect the user stored, needs no separate record. The top is compared exactly, not
    // with a tolerance: both writers reach it exactly - `presetControlValue()` returns the
    // parameter's maximum when the law overshoots it, and 20 Hz itself normalises to 1.0 - so a
    // band under the maximum would only make a slot at 19.999 Hz read as clamped.
    for (const MorphFX::ParameterId id :
         {MorphFX::ParameterId::LfoFrequencyHz, MorphFX::ParameterId::Lfo2FrequencyHz})
    {
        const auto* const info = MorphFX::getParameterInfo(id);
        if (m_registers[slot][programSlot(id)] >= info->maxValue)
        {
            return true;
        }
    }
    return false;
}

juce::String PluginProcessor::describeRegister(int index) const
{
    if (!juce::isPositiveAndBelow(index, static_cast<int>(kNumRegisters)))
    {
        return {};
    }

    // The clamp D9 asks to be visible, composed into every summary rather than replacing one:
    // the provenance and the echoes are still what the slot holds, and a clamped rate is a
    // second fact about it.
    const juce::String clamped =
        registerRateIsClamped(static_cast<std::size_t>(index))
            ? " (rate clamped at " +
                  juce::String(MorphFX::getParameterInfo(MorphFX::ParameterId::LfoFrequencyHz)
                                   ->maxValue,
                               0) +
                  " Hz)"
            : juce::String();

    // Provenance first: a slot still holding the build's provisional factory data says so in
    // the chooser, so the bank can be read per slot without selecting each one to see the
    // panel heading.
    if (registerIsProvisional(static_cast<std::size_t>(index)))
    {
        return juce::String("provisional") + clamped;
    }

    const Register& values = m_registers[static_cast<std::size_t>(index)];
    const Register neutral = neutralEffect();
    // "Empty" is the neutral effect at the resolution a selection writes, where each value
    // snaps to its parameter's step: a slot holding a value it was stored with is not empty,
    // and a slot still carrying Init is.
    bool empty = true;
    for (std::size_t i = 0; i < kProgramParameterCount && empty; ++i)
    {
        auto* const parameter = m_programParameters[0][i];
        const float interval =
            parameter != nullptr ? parameter->getNormalisableRange().interval : 0.0f;
        const float tolerance = interval > 0.0f ? 0.5f * interval + 1.0e-6f : 1.0e-6f;
        empty = std::abs(values[i] - neutral[i]) <= tolerance;
    }
    if (empty)
    {
        return "empty";
    }

    const auto delayA = values[programSlot(MorphFX::ParameterId::DelayTimeAMs)];
    const auto delayB = values[programSlot(MorphFX::ParameterId::DelayTimeBMs)];
    return juce::String(juce::roundToInt(delayA)) + "/" + juce::String(juce::roundToInt(delayB)) +
           " ms" + clamped;
}

int PluginProcessor::getRegisterForSide(char side) const
{
    const int which = sideIndex(side);
    if (which < 0)
    {
        return -1;
    }
    return m_registerForSide[static_cast<std::size_t>(which)].load(std::memory_order_relaxed);
}

void PluginProcessor::clearRegisterPairing()
{
    m_registerForSide[0].store(-1, std::memory_order_relaxed);
    m_registerForSide[1].store(-1, std::memory_order_relaxed);
}

bool PluginProcessor::selectRegister(char side, int index)
{
    const int which = sideIndex(side);
    if (which < 0 || !juce::isPositiveAndBelow(index, static_cast<int>(kNumRegisters)))
    {
        return false;
    }

    // One effect, written into the parameters exactly as a program writes a pair: they stay
    // the single copy the host, the editor and the DSP read.
    const Register& values = m_registers[static_cast<std::size_t>(index)];
    for (std::size_t i = 0; i < kProgramParameterCount; ++i)
    {
        if (auto* parameter = m_programParameters[static_cast<std::size_t>(which)][i])
        {
            parameter->setValueNotifyingHost(
                MorphFX::normaliseParameter(kProgramParameters[i], values[i]));
        }
    }

    m_registerForSide[static_cast<std::size_t>(which)].store(index,
                                                             std::memory_order_relaxed);
    // This end is the register's effect now, not an imported pair's.
    m_importedEnd[static_cast<std::size_t>(which)].store(false, std::memory_order_relaxed);

    // The timing belongs to the pair: it is written once both ends are slots and both carry a
    // rate. A single selection cannot state it, so it leaves the two controls alone - the same
    // case a program row without rates leaves open. A factory slot's rate is its provisional
    // seed and counts: the slot plays the seed, and keeping it out here would leave the pair
    // on a program's timing that neither selected slot names.
    const int other =
        m_registerForSide[static_cast<std::size_t>(1 - which)].load(std::memory_order_relaxed);
    if (other >= 0)
    {
        const auto rateOf = [this](int slot) {
            return juce::roundToInt(
                m_registers[static_cast<std::size_t>(slot)][kRegisterRateIndex]);
        };
        const int rateThis = rateOf(index);
        const int rateOther = rateOf(other);
        if (rateThis > 0 && rateOther > 0)
        {
            writeMorphTiming(which == 0 ? rateThis : rateOther,
                             which == 0 ? rateOther : rateThis);
        }
    }
    return true;
}

bool PluginProcessor::storeRegister(char side, int index)
{
    const int which = sideIndex(side);
    if (which < 0 || !juce::isPositiveAndBelow(index, static_cast<int>(kNumRegisters)))
    {
        return false;
    }

    // The end's parameters already are the effect, so a store reads the same values the
    // host and the editor share. Storing does not select: the end keeps its pairing.
    const auto& source = which == 0 ? m_programA : m_programB;
    Register& slot = m_registers[static_cast<std::size_t>(index)];
    for (std::size_t i = 0; i < kProgramParameterCount; ++i)
    {
        slot[i] = source[i]->load(std::memory_order_relaxed);
    }

    // The effect's morph rate travels with it. The pair's timing is what the end currently
    // plays, and `morphRates` recovers this end's rate from it only on the panel's grid, so an
    // imported or hand-set timing stores 0 rather than a nearby number nobody set.
    const MorphRates rates = morphRates(m_durationValue->load(std::memory_order_relaxed),
                                        m_curveValue->load(std::memory_order_relaxed));
    slot[kRegisterRateIndex] = static_cast<float>(which == 0 ? rates.a : rates.b);

    // The store is the record, not the values: a slot stored back unchanged is still the
    // user's, and has to survive a save that way or it would read as provisional again.
    m_registerStored[static_cast<std::size_t>(index)] = true;
    updateHostDisplay(
        juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
    return true;
}

bool PluginProcessor::moveRegister(int from, int to)
{
    if (!juce::isPositiveAndBelow(from, static_cast<int>(kNumRegisters)) ||
        !juce::isPositiveAndBelow(to, static_cast<int>(kNumRegisters)))
    {
        return false;
    }
    if (from == to)
    {
        return false;
    }

    const auto source = static_cast<std::size_t>(from);
    const auto destination = static_cast<std::size_t>(to);

    // One effect changes place: the destination takes the values and the store, and the source
    // is then rebuilt from the build's table. It must be rebuilt rather than cleared, because a
    // slot the project does not own plays the preset it ships with - that is what a state, a
    // bank file and a re-read of the table all leave behind, and a move has to leave the same.
    m_registers[destination] = m_registers[source];
    m_registerStored[destination] = m_registerStored[source];
    m_registers[source] = presetEffect(source, m_hostBpm.load(std::memory_order_relaxed));
    m_registerStored[source] = false;

    // The pairing names a slot, so it has to name the one that now holds the effect. An end
    // paired with the destination is unpaired instead: the slot it named has been overwritten,
    // and the effect it was selected from is nowhere in the bank any more. The end keeps
    // playing that effect - a move writes no parameter - but nothing in the bank describes it.
    for (auto& pairing : m_registerForSide)
    {
        const int index = pairing.load(std::memory_order_relaxed);
        if (index == from)
        {
            pairing.store(to, std::memory_order_relaxed);
        }
        else if (index == to)
        {
            pairing.store(-1, std::memory_order_relaxed);
        }
    }
    updateHostDisplay(
        juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
    return true;
}

bool PluginProcessor::copyEnd(char from, char to)
{
    const int source = sideIndex(from);
    const int target = sideIndex(to);
    if (source < 0 || target < 0 || source == target)
    {
        return false;
    }

    // The copy is an edit: the pair before it is what undo puts back, named so the window's
    // list says which way it went.
    pushUndo(from == 'a' ? "Copy A to B" : "Copy B to A");
    applyEnd(to, snapshotEnd(from));
    return true;
}

void PluginProcessor::swapEnds()
{
    pushUndo("Swap ends");

    // Both ends are read before either is written: a copy in each direction through one
    // snapshot, so the second write cannot read what the first already replaced.
    const EndSnapshot a = snapshotEnd('a');
    const EndSnapshot b = snapshotEnd('b');
    applyEnd('a', b);
    applyEnd('b', a);
}

bool PluginProcessor::captureBlend(juce::String& refusal)
{
    refusal.clear();

    // One set goes into both ends, so a pair whose ends build different ones has no capture:
    // either end's set would drop the other graph, and the sound would change with no control
    // moved. Refused before anything is read or written, so the pair is left exactly as it was.
    const MorphFX::GraphTopology& modulesA = m_morph.getTopologyA();
    const MorphFX::GraphTopology& modulesB = m_morph.getTopologyB();
    if (modulesA != modulesB)
    {
        const auto names = [](const MorphFX::GraphTopology& set) {
            juce::String list;
            for (std::size_t i = 0; i < MorphFX::kModuleCount; ++i)
            {
                const auto module = static_cast<MorphFX::ModuleType>(i);
                if (!set.has(module))
                {
                    continue;
                }
                if (list.isNotEmpty())
                {
                    list << ", ";
                }
                list << moduleLabel(module);
            }
            return list;
        };
        refusal = "Capture writes one set into both ends. A builds " + names(modulesA) +
                  ", B builds " + names(modulesB) +
                  ". Make the sets match on the Modern page, then capture again.";
        return false;
    }

    // The shape the controller publishes with, so a capture is the sound the mix is making
    // rather than a second interpolation that roughly agrees with it. The position is the one
    // that sounds - the previewed end while one is held, so a capture keeps what was heard, and
    // the morph's own while it moves. Not the parameter: that trails a glide until it settles,
    // so a capture pressed mid-move would take the blend the glide started from.
    const float position = m_morph.soundingPosition();
    const float curve = m_curveValue->load(std::memory_order_relaxed);
    const MorphFX::MorphCurveFamily family =
        MorphFX::morphCurveFamilyFromValue(m_curveTypeValue->load(std::memory_order_relaxed));
    const float shaped = MorphFX::applyMorphCurve(position, curve, family);

    const EndSnapshot a = snapshotEnd('a');
    const EndSnapshot b = snapshotEnd('b');
    EndSnapshot captured;
    for (std::size_t i = 0; i < kProgramParameterCount; ++i)
    {
        captured.classic[i] = MorphFX::interpolateParameter(kProgramParameters[i], a.classic[i],
                                                            b.classic[i], shaped);
    }
    for (std::size_t i = 0; i < kModernParameterCount; ++i)
    {
        captured.modern[i] = MorphFX::interpolateParameter(kModernParameters[i], a.modern[i],
                                                           b.modern[i], shaped);
    }
    captured.matrix = MorphFX::interpolateMatrices(a.matrix, b.matrix, shaped);
    // A set is a choice rather than a value, so the capture takes the one the position names.
    captured.modules = m_morph.topologyAt(position);

    // Both ends, and Position untouched: the engine's output law is a crossfade of the two
    // delay paths weighted by Position, so an end alone plays one path. Handing the same values
    // to both ends leaves that crossfade exactly as it was, which is what makes the pair go on
    // playing the blend instead of a copy of one of its sides.
    // The pair before the capture is what undo puts back.
    pushUndo("Capture blend");
    applyEnd('a', captured);
    applyEnd('b', captured);
    return true;
}

float PluginProcessor::soundingPosition() const
{
    const char preview = previewedEnd();
    return preview == 'a' ? 0.0f
         : preview == 'b' ? 1.0f
                          : m_positionValue->load(std::memory_order_relaxed);
}

MorphFX::DiffusionTable PluginProcessor::endOf(const MorphFX::GraphTopology& topology) const
{
    return topology == m_morph.getTopologyA() ? MorphFX::DiffusionTable::A
                                              : MorphFX::DiffusionTable::B;
}

char PluginProcessor::previewedEnd() const
{
    const int value =
        static_cast<int>(std::lround(m_previewValue->load(std::memory_order_relaxed)));
    return value == 1 ? 'a' : value == 2 ? 'b' : 0;
}

PluginProcessor::EndSnapshot PluginProcessor::snapshotEnd(char side) const
{
    const int which = sideIndex(side);
    EndSnapshot snapshot;
    if (which < 0)
    {
        return snapshot;
    }

    const auto& classic = which == 0 ? m_programA : m_programB;
    for (std::size_t i = 0; i < kProgramParameterCount; ++i)
    {
        snapshot.classic[i] = classic[i]->load(std::memory_order_relaxed);
    }
    const auto& modern = which == 0 ? m_modernA : m_modernB;
    for (std::size_t i = 0; i < kModernParameterCount; ++i)
    {
        snapshot.modern[i] = modern[i]->load(std::memory_order_relaxed);
    }
    snapshot.matrix = which == 0 ? m_matrixA : m_matrixB;
    snapshot.modules = which == 0 ? m_morph.getTopologyA() : m_morph.getTopologyB();
    return snapshot;
}

void PluginProcessor::applyEnd(char side, const EndSnapshot& snapshot)
{
    const int which = sideIndex(side);
    if (which < 0)
    {
        return;
    }

    // An explicit write is not a program change: a copy, a capture or an import lands at once,
    // even while a program change's glide is still travelling.
    m_programGlide.store(ProgramGlide::cancel, std::memory_order_relaxed);

    // Written through the destination's parameters, so automation, the editor and a host's
    // save see one edit each rather than a second copy of the state drifting beside them.
    const auto write = [this, side](MorphFX::ParameterId id, float value) {
        if (auto* parameter = m_state.getParameter(programParameterId(id, side)))
        {
            parameter->setValueNotifyingHost(MorphFX::normaliseParameter(id, value));
        }
    };
    for (std::size_t i = 0; i < kProgramParameterCount; ++i)
    {
        write(kProgramParameters[i], snapshot.classic[i]);
    }
    for (std::size_t i = 0; i < kModernParameterCount; ++i)
    {
        write(kModernParameters[i], snapshot.modern[i]);
    }

    // Routing and the module set are program data, so they take the processor's path rather
    // than a parameter: one host notification below covers both, which is what makes a project
    // save carry them.
    if (which == 0)
    {
        m_matrixA = snapshot.matrix;
    }
    else
    {
        m_matrixB = snapshot.matrix;
    }
    pushMatrixIntoConfigurations();

    if (which == 0)
    {
        m_morph.setTopologyA(snapshot.modules);
    }
    else
    {
        m_morph.setTopologyB(snapshot.modules);
    }
    updateHostDisplay(
        juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));

    m_registerForSide[static_cast<std::size_t>(which)].store(-1, std::memory_order_relaxed);
    m_importedEnd[static_cast<std::size_t>(which)].store(false, std::memory_order_relaxed);
}

PluginProcessor::PairSnapshot PluginProcessor::snapshotPair() const
{
    PairSnapshot snapshot;
    snapshot.a = snapshotEnd('a');
    snapshot.b = snapshotEnd('b');
    snapshot.position = m_positionValue->load(std::memory_order_relaxed);
    snapshot.curve = m_curveValue->load(std::memory_order_relaxed);
    snapshot.curveFamily = m_curveTypeValue->load(std::memory_order_relaxed);
    snapshot.fromFiles = pairIsFromFiles();
    return snapshot;
}

void PluginProcessor::applyPair(const PairSnapshot& snapshot)
{
    // Both ends through applyEnd, so the routing and the module set travel with the values and
    // the host is told once for each end.
    applyEnd('a', snapshot.a);
    applyEnd('b', snapshot.b);

    const auto write = [this](MorphFX::ParameterId id, float value) {
        if (auto* parameter = m_state.getParameter(parameterId(id)))
        {
            parameter->setValueNotifyingHost(MorphFX::normaliseParameter(id, value));
        }
    };
    write(MorphFX::ParameterId::MorphPosition, snapshot.position);
    write(MorphFX::ParameterId::MorphCurve, snapshot.curve);
    write(MorphFX::ParameterId::MorphCurveType, snapshot.curveFamily);

    // Where the pair came from is part of what the snapshot puts back: an undo or a compare
    // swap to a program pair names that row again, and a swap the other way says two files.
    m_pairFromFiles = snapshot.fromFiles;
    // The snapshot holds the sound, not the document it was written to, so the user row is not
    // part of this history (3.1).
}

void PluginProcessor::pushUndo(const juce::String& step)
{
    PairSnapshot snapshot = snapshotPair();
    snapshot.step = step;
    m_undoStack.push_back(std::move(snapshot));
    if (m_undoStack.size() > kUndoDepth)
    {
        m_undoStack.erase(m_undoStack.begin());
    }
}

void PluginProcessor::beginUndoEdit(const juce::String& step)
{
    pushUndo(step);
}

void PluginProcessor::dropUndoEdit(const juce::String& step)
{
    if (!m_undoStack.empty() && m_undoStack.back().step == step)
    {
        m_undoStack.pop_back();
    }
}

int PluginProcessor::undoStepCount() const
{
    return static_cast<int>(m_undoStack.size());
}

juce::String PluginProcessor::undoStepName(int index) const
{
    if (index < 0 || index >= undoStepCount())
    {
        return {};
    }
    return m_undoStack[static_cast<std::size_t>(index)].step;
}

bool PluginProcessor::restoreUndoStep(int index)
{
    if (index < 0 || index >= undoStepCount())
    {
        return false;
    }

    // The step and every step after it go: those edits were made to a pair this one replaces,
    // so a list that kept them would name steps the pair can no longer be at.
    const PairSnapshot snapshot = m_undoStack[static_cast<std::size_t>(index)];
    m_undoStack.erase(m_undoStack.begin() + index, m_undoStack.end());
    applyPair(snapshot);
    return true;
}

bool PluginProcessor::canUndo() const
{
    return !m_undoStack.empty();
}

bool PluginProcessor::undo()
{
    // The newest step is the last line of the list, so one press on Undo is a restore of it.
    return restoreUndoStep(undoStepCount() - 1);
}

void PluginProcessor::comparePair()
{
    if (!m_comparePair.has_value())
    {
        // Nothing to swap with yet: the press stores the pair and leaves it playing, which is
        // the only reading of A/B that does not change what is heard.
        m_comparePair = snapshotPair();
        return;
    }

    // A swap is an edit, so the pair it replaces can be put back with Undo as well, and the
    // axis changes place with the pair: Position and Curve are what name the sound the slot
    // stored, so leaving them behind would play the stored values somewhere else on the axis.
    pushUndo("A/B swap");
    const PairSnapshot live = snapshotPair();
    const PairSnapshot stored = *m_comparePair;
    m_comparePair = live;
    applyPair(stored);
}

bool PluginProcessor::hasComparePair() const
{
    return m_comparePair.has_value();
}

bool PluginProcessor::hasSnapshot(int slot) const
{
    return slot >= 0 && slot < kSnapshotCount &&
           m_snapshots[static_cast<std::size_t>(slot)].has_value();
}

void PluginProcessor::storeSnapshot(int slot)
{
    if (slot < 0 || slot >= kSnapshotCount)
    {
        return;
    }

    m_snapshots[static_cast<std::size_t>(slot)] = snapshotPair();
    updateHostDisplay(
        juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
}

bool PluginProcessor::recallSnapshot(int slot)
{
    if (!hasSnapshot(slot))
    {
        return false;
    }

    // The pair a recall replaces goes on the undo stack, so four ideas can be heard in turn
    // and the one that was playing can always be put back.
    pushUndo("Snapshot " +
             juce::String::charToString(static_cast<juce::juce_wchar>('A' + slot)));
    applyPair(*m_snapshots[static_cast<std::size_t>(slot)]);
    return true;
}

const std::vector<juce::String>& PluginProcessor::liveKnobTargets()
{
    static const std::vector<juce::String> targets = [] {
        std::vector<juce::String> ids;
        const auto add = [&ids](const juce::String& id) {
            if (std::find(ids.begin(), ids.end(), id) == ids.end())
            {
                ids.push_back(id);
            }
        };
        const MorphFX::ParameterId pairTargets[] = {
            MorphFX::ParameterId::MorphPosition, MorphFX::ParameterId::MorphCurve,
            MorphFX::ParameterId::MorphDurationMs, MorphFX::ParameterId::Ducking,
            MorphFX::ParameterId::OutputTrim, MorphFX::ParameterId::WetTilt,
            MorphFX::ParameterId::DriftDepth, MorphFX::ParameterId::DriftSpeed,
            MorphFX::ParameterId::EchoSwing, MorphFX::ParameterId::ReverseA,
            MorphFX::ParameterId::ReverseB};
        for (const MorphFX::ParameterId id : pairTargets)
        {
            add(parameterId(id));
        }
        const MorphFX::ParameterId programTargets[] = {
            MorphFX::ParameterId::DelayTimeAMs, MorphFX::ParameterId::DelayTimeBMs,
            MorphFX::ParameterId::FeedbackA, MorphFX::ParameterId::FeedbackB,
            MorphFX::ParameterId::CrossFeedback, MorphFX::ParameterId::LfoFrequencyHz,
            MorphFX::ParameterId::LfoDepthMs, MorphFX::ParameterId::FilterCutoffHz,
            MorphFX::ParameterId::FilterResonance, MorphFX::ParameterId::Mix,
            MorphFX::ParameterId::ModFxLevel, MorphFX::ParameterId::EchoFxLevel,
            MorphFX::ParameterId::Envelope, MorphFX::ParameterId::Lfo2FrequencyHz,
            MorphFX::ParameterId::Lfo2DepthMs, MorphFX::ParameterId::EnvelopeAmount,
            MorphFX::ParameterId::EndTrim, MorphFX::ParameterId::Diffusion,
            MorphFX::ParameterId::LoopColour};
        const MorphFX::ParameterId modernTargets[] = {
            MorphFX::ParameterId::FeedbackToneA, MorphFX::ParameterId::FeedbackToneB,
            MorphFX::ParameterId::TapDelayMs, MorphFX::ParameterId::TapOffsetMs,
            MorphFX::ParameterId::TapFeedback, MorphFX::ParameterId::TapLevel,
            MorphFX::ParameterId::ReverbDecayS, MorphFX::ParameterId::ReverbDampingHz,
            MorphFX::ParameterId::ReverbWidth, MorphFX::ParameterId::ReverbLevel,
            MorphFX::ParameterId::PitchSemitones, MorphFX::ParameterId::PitchLevel};
        for (const char side : {'a', 'b'})
        {
            for (const MorphFX::ParameterId id : programTargets)
            {
                add(programParameterId(id, side));
            }
            for (const MorphFX::ParameterId id : modernTargets)
            {
                add(programParameterId(id, side));
            }
        }
        return ids;
    }();
    return targets;
}

bool PluginProcessor::isLiveKnobTarget(const juce::String& parameterId)
{
    const auto& targets = liveKnobTargets();
    return std::find(targets.begin(), targets.end(), parameterId) != targets.end();
}

juce::String PluginProcessor::liveKnobTarget(int slot) const
{
    if (!juce::isPositiveAndBelow(slot, kLiveKnobCount))
    {
        return {};
    }
    return m_liveKnobTargets[static_cast<std::size_t>(slot)];
}

void PluginProcessor::setLiveKnobTarget(int slot, const juce::String& parameterId)
{
    if (!juce::isPositiveAndBelow(slot, kLiveKnobCount))
    {
        return;
    }
    const juce::String next = isLiveKnobTarget(parameterId) ? parameterId : juce::String();
    juce::String& current = m_liveKnobTargets[static_cast<std::size_t>(slot)];
    if (current == next)
    {
        return;
    }
    current = next;
    updateHostDisplay(
        juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
}

void PluginProcessor::refreshConfigurationsFromParameters()
{
    for (std::size_t i = 0; i < kProgramParameterCount; ++i)
    {
        const MorphFX::ParameterId id = kProgramParameters[i];
        m_configA.set(id, m_programA[i]->load(std::memory_order_relaxed));
        m_configB.set(id, m_programB[i]->load(std::memory_order_relaxed));
    }
    // The Modern ids are morph parameters too: the controller publishes every interpolated
    // id each block, so leaving them out here would overwrite the editor's damping with the
    // configuration defaults.
    for (std::size_t i = 0; i < kModernParameterCount; ++i)
    {
        const MorphFX::ParameterId id = kModernParameters[i];
        m_configA.set(id, m_modernA[i]->load(std::memory_order_relaxed));
        m_configB.set(id, m_modernB[i]->load(std::memory_order_relaxed));
    }
}

void PluginProcessor::publishConfigurationsFromParameters()
{
    refreshConfigurationsFromParameters();
    m_morph.setConfigA(m_configA);
    m_morph.setConfigB(m_configB);
}

void PluginProcessor::syncRunningConfigurationsFromParameters()
{
    // The audio thread updates the controller's running copies only: the message-thread
    // copies are never read here, and the matrix and module sets the block adopted stay.
    MorphFX::MorphConfiguration& configA = m_morph.runningConfigA();
    MorphFX::MorphConfiguration& configB = m_morph.runningConfigB();
    for (std::size_t i = 0; i < kProgramParameterCount; ++i)
    {
        const MorphFX::ParameterId id = kProgramParameters[i];
        const float a = m_programA[i]->load(std::memory_order_relaxed);
        if (a != configA.get(id))
        {
            configA.set(id, a);
        }
        const float b = m_programB[i]->load(std::memory_order_relaxed);
        if (b != configB.get(id))
        {
            configB.set(id, b);
        }
    }
    for (std::size_t i = 0; i < kModernParameterCount; ++i)
    {
        const MorphFX::ParameterId id = kModernParameters[i];
        const float a = m_modernA[i]->load(std::memory_order_relaxed);
        if (a != configA.get(id))
        {
            configA.set(id, a);
        }
        const float b = m_modernB[i]->load(std::memory_order_relaxed);
        if (b != configB.get(id))
        {
            configB.set(id, b);
        }
    }
}

bool PluginProcessor::setMatrixCell(char side, std::uint32_t source,
                                    std::uint32_t destination, int percent)
{
    const int which = sideIndex(side);
    if (which < 0)
    {
        return false;
    }

    // The grid holds the slot check and the clamp, so the only validation this adds is the
    // side: the adapter is the layer that knows an end is 'a' or 'b'.
    MorphFX::MatrixGrid& grid = (which == 0) ? m_matrixA : m_matrixB;
    if (!grid.set(source, destination, percent))
    {
        return false;
    }

    pushMatrixIntoConfigurations();
    // The routing is program data, so no parameter change tells the host to save it: this is
    // the flag that makes a project save carry an edit made in the editor.
    updateHostDisplay(
        juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
    return true;
}

int PluginProcessor::getMatrixCell(char side, std::uint32_t source,
                                   std::uint32_t destination) const
{
    const int which = sideIndex(side);
    if (which < 0)
    {
        return 0;
    }
    const MorphFX::MatrixGrid& grid = (which == 0) ? m_matrixA : m_matrixB;
    return grid.get(source, destination);
}

bool PluginProcessor::setModuleSet(char side, const MorphFX::GraphTopology& set)
{
    const int which = sideIndex(side);
    if (which < 0)
    {
        return false;
    }

    if (which == 0)
    {
        m_morph.setTopologyA(set);
    }
    else
    {
        m_morph.setTopologyB(set);
    }

    // The set is program data, so no parameter change tells the host to save it: this is the
    // flag that makes a project save carry a set edit made in the editor.
    updateHostDisplay(
        juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
    return true;
}

void PluginProcessor::scramble(std::uint32_t seed)
{
    const MorphFX::RandomizedPatch patch = MorphFX::Randomizer(seed).nextPatch();

    // The draw repairs its own set (S8), so this states what the generator promises rather
    // than guarding: a set the engine refused could never reach a project through a
    // scramble.
    jassert(MorphFX::validateTopology(patch.topology) == MorphFX::GraphError::None);

    // A scramble is an edit: the pair before the draw is what undo puts back.
    pushUndo("Scramble");

    // Only the ids a patch owns are written: the Classic and Modern lists are the per-end
    // values, and each is written through the same parameter a hand or a host turns, so the
    // draw is visible, automatable and saved like a patch dialled in by hand.
    const auto writeEnd = [this](std::size_t side,
                                 const MorphFX::MorphConfiguration& drawn) {
        const char letter = side == 0 ? 'a' : 'b';
        MorphFX::MorphConfiguration& configuration = side == 0 ? m_configA : m_configB;
        for (std::size_t i = 0; i < kProgramParameterCount; ++i)
        {
            const MorphFX::ParameterId id = kProgramParameters[i];
            if (auto* parameter = m_programParameters[side][i])
            {
                parameter->setValueNotifyingHost(
                    MorphFX::normaliseParameter(id, drawn.get(id)));
            }
            configuration.set(id, drawn.get(id));
        }
        for (std::size_t i = 0; i < kModernParameterCount; ++i)
        {
            const MorphFX::ParameterId id = kModernParameters[i];
            if (auto* parameter = m_state.getParameter(programParameterId(id, letter)))
            {
                parameter->setValueNotifyingHost(
                    MorphFX::normaliseParameter(id, drawn.get(id)));
            }
            configuration.set(id, drawn.get(id));
        }
    };
    writeEnd(0, patch.a);
    writeEnd(1, patch.b);

    // A drawn patch is one set at both ends and no routing (S8), so the pair morphs
    // parameters rather than crossfading two graphs - the path the budget covers.
    m_matrixA = MorphFX::MatrixGrid();
    m_matrixB = MorphFX::MatrixGrid();
    pushMatrixIntoConfigurations();
    m_morph.setTopologyA(patch.topology);
    m_morph.setTopologyB(patch.topology);

    // The parameters are the patch now, from no slot and no row, and both ends are imported,
    // so a later tempo change leaves the drawn delays where they landed.
    clearRegisterPairing();
    m_importedEnd[0].store(true, std::memory_order_relaxed);
    m_importedEnd[1].store(true, std::memory_order_relaxed);
    // A draw is a new patch, not the two files a pair may have come from and not the document
    // that named a row: the program list names the row it is on again.
    m_pairFromFiles = false;
    setUserRowName({});
    updateHostDisplay(
        juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
}

void PluginProcessor::nearDraw(std::uint32_t seed)
{
    const MorphFX::RandomizedPatch drawn = MorphFX::Randomizer(seed).nextPatch();
    const EndSnapshot beforeA = snapshotEnd('a');
    const EndSnapshot beforeB = snapshotEnd('b');

    // A near draw is the current pair blended a quarter of the way toward a fresh draw
    // (item 20), through the same interpolation a morph publishes: a value moves at most a
    // quarter of its travel, a stepped control keeps its choice because the blend takes the
    // nearer end below one half, and a routing cell moves a quarter toward the draw's empty
    // grid. Each end keeps its own module set, so the draw stays near in structure too and a
    // pair whose ends build different sets is not refused as a capture is.
    const auto blendEnd = [&drawn](const EndSnapshot& before, bool sideA) {
        const MorphFX::MorphConfiguration& target = sideA ? drawn.a : drawn.b;
        EndSnapshot out;
        for (std::size_t i = 0; i < kProgramParameterCount; ++i)
        {
            const MorphFX::ParameterId id = kProgramParameters[i];
            out.classic[i] = MorphFX::interpolateParameter(
                id, before.classic[i], target.get(id), kNearDrawDistance);
        }
        for (std::size_t i = 0; i < kModernParameterCount; ++i)
        {
            const MorphFX::ParameterId id = kModernParameters[i];
            out.modern[i] = MorphFX::interpolateParameter(
                id, before.modern[i], target.get(id), kNearDrawDistance);
        }
        out.matrix = MorphFX::interpolateMatrices(before.matrix, target.matrix,
                                                  kNearDrawDistance);
        out.modules = before.modules;
        return out;
    };

    // A near draw is an edit: the pair before the draw is what undo puts back.
    pushUndo("Near draw");
    applyEnd('a', blendEnd(beforeA, true));
    applyEnd('b', blendEnd(beforeB, false));

    // Like a scramble, the parameters are the patch now, from no slot and no row (applyEnd
    // clears each end's register pairing), and both ends are imported so a later tempo
    // change leaves the moved delays where they landed.
    m_importedEnd[0].store(true, std::memory_order_relaxed);
    m_importedEnd[1].store(true, std::memory_order_relaxed);
    m_pairFromFiles = false;
    setUserRowName({});
    updateHostDisplay(
        juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
}

void PluginProcessor::pushMatrixIntoConfigurations()
{
    refreshConfigurationsFromParameters();
    m_configA.matrix = m_matrixA;
    m_configB.matrix = m_matrixB;
    m_morph.setConfigA(m_configA);
    m_morph.setConfigB(m_configB);
}

void PluginProcessor::applyTransport(MorphFX::CoreEngine& engine) noexcept
{
    if (m_hasHostPpq)
    {
        engine.setTransport(m_hostPpq, m_hostPlaying);
    }
    else if (m_hasClockTransport)
    {
        // The plugin's own ppq enters where the host's does, only with no host position.
        engine.setTransport(static_cast<double>(m_clockTicks) / 24.0, m_clockPlaying);
    }
    else
    {
        engine.clearTransport();
    }
}

void PluginProcessor::publishAutomatedParameters()
{
    MorphFX::CoreEngine& engine = renderEngine();
    // Position is not published here: the controller writes it, and a block that copied the
    // parameter over it would look to the controller like a host write every block, ending the
    // timed move it is in the middle of. processBlock() hands it a parameter that actually
    // changed instead (see the adoption there).
    engine.setParameter(MorphFX::ParameterId::MorphCurve, m_curveValue->load());
    engine.setParameter(MorphFX::ParameterId::MorphCurveType, m_curveTypeValue->load());
    engine.setParameter(MorphFX::ParameterId::MorphDurationMs, m_durationValue->load());
    // The beat length and the tempo in force are what make a duration in beats (2.3): the core
    // resolves the pair, so it needs both, and the tempo it is told is the one the divisions
    // were resolved at rather than the raw tap a host may be writing.
    engine.setParameter(MorphFX::ParameterId::MorphDurationBeats,
                        m_durationBeatsValue->load());
    // The tempo the engine plays this block at: the host's from this block's playhead, so the
    // LFO's division and the sequencer's steps are already at it in a host's first block. The
    // resolved figure is what the echoes were rewritten at, and it follows a block later on the
    // message thread; a tap writes both, because a check's tap has no playhead behind it.
    engine.setParameter(MorphFX::ParameterId::TapTempoBpm,
                        static_cast<float>(m_blockBpm.load(std::memory_order_relaxed)));
    // The sequencer's pattern (3.3) travels with the block that plays it: the controller reads
    // On, a step's length and the steps from the engine, so a host's automation of any of them
    // is what the next step uses.
    for (std::size_t i = 0; i < kSequencerParameterCount; ++i)
    {
        engine.setParameter(kSequencerParameters[i],
                            m_sequencer[i]->load(std::memory_order_relaxed));
    }
    // The freeze switches (4.1) travel with the block that plays them: the engine reads them
    // per control block, and a host's automation of either is what the next block holds.
    for (std::size_t i = 0; i < kFreezeParameters.size(); ++i)
    {
        engine.setParameter(kFreezeParameters[i],
                            m_freeze[i]->load(std::memory_order_relaxed));
    }
    // The mute switches (4.6) travel with the block for the same reason: the engine resolves
    // them once per control block, and a host's write is the state the next block plays.
    for (std::size_t i = 0; i < kMuteParameters.size(); ++i)
    {
        engine.setParameter(kMuteParameters[i], m_mute[i]->load(std::memory_order_relaxed));
    }
    // The ducking depth (4.2) travels with the block as well: the engine resolves it once per
    // control block, so a host's write is the depth the next frame ducks by.
    engine.setParameter(MorphFX::ParameterId::Ducking,
                        m_ducking->load(std::memory_order_relaxed));
    // The LFO's division (4.3) is resolved against the tempo in force by the engine, so a
    // host's write has to be in the block that modulates at it. The morph does not publish
    // it - its interpolation policy is None - which is what makes this the only path.
    engine.setParameter(MorphFX::ParameterId::LfoDivision,
                        m_lfoDivision->load(std::memory_order_relaxed));
    // The pair's output trim (6.2) travels with the block too: it is the last multiply before
    // the output leaves, so a host's write has to be in the block that plays it. The table
    // marks it None for interpolation, so the morph does not publish an end's copy over it.
    engine.setParameter(MorphFX::ParameterId::OutputTrim,
                        m_outputTrim->load(std::memory_order_relaxed));
    // The wet return's tone tilt (7.1) travels with the block for the same reason: it shapes
    // the wet the block returns, and the table marks it None so the morph does not publish an
    // end's copy over it.
    engine.setParameter(MorphFX::ParameterId::WetTilt,
                        m_wetTilt->load(std::memory_order_relaxed));
    // A gesture (4.4) is captured and replayed in the controller, so both switches travel with
    // the block that reads them.
    engine.setParameter(MorphFX::ParameterId::GestureRecord,
                        m_gestureRecord->load(std::memory_order_relaxed));
    engine.setParameter(MorphFX::ParameterId::GesturePlay,
                        m_gesturePlay->load(std::memory_order_relaxed));
    // The drift autopilot (12.2) moves Position in the controller, so both controls travel
    // with the block that reads them.
    engine.setParameter(MorphFX::ParameterId::DriftDepth,
                        m_driftDepth->load(std::memory_order_relaxed));
    engine.setParameter(MorphFX::ParameterId::DriftSpeed,
                        m_driftSpeed->load(std::memory_order_relaxed));
    // Echo swing (13.1) travels with the block: the engine steps its phase once per frame
    // and reads the smoothed amount, so a host's write shapes the next block's repeats.
    engine.setParameter(MorphFX::ParameterId::EchoSwing,
                        m_echoSwing->load(std::memory_order_relaxed));
    // The tape-stop gesture (14.1) travels with the block: 1 while held slows the wet to a
    // stop, and 0 lets the release spin back up.
    engine.setParameter(MorphFX::ParameterId::TapeStop,
                        m_tapeStop->load(std::memory_order_relaxed));
    // The echo rhythm gate (16.1) travels with the block: the engine resolves the pattern's
    // step clock and reads the eight gate steps from the same block.
    for (std::size_t i = 0; i < kEchoGateParameterCount; ++i)
    {
        engine.setParameter(kEchoGateParameters[i],
                            m_echoGate[i]->load(std::memory_order_relaxed));
    }
    // The two reverse amounts (17.2) travel with the block: each shapes one physical echo
    // path, so a host's write changes the next block's repeat.
    for (std::size_t i = 0; i < kReverseParameters.size(); ++i)
    {
        engine.setParameter(kReverseParameters[i],
                            m_reverse[i]->load(std::memory_order_relaxed));
    }
}

juce::AudioProcessorParameter* PluginProcessor::parameterForId(const juce::String& id) const
{
    for (auto* parameter : getParameters())
    {
        if (auto* const withId = dynamic_cast<juce::AudioProcessorParameterWithID*>(parameter))
        {
            if (withId->paramID == id)
            {
                return parameter;
            }
        }
    }
    return nullptr;
}

int PluginProcessor::learnSlotFor(juce::AudioProcessorParameter* parameter)
{
    if (parameter == nullptr)
    {
        return 0;
    }
    // One slot per parameter: rebinding the same parameter reuses its slot, and a slot is
    // freed once no CC and no pending learn uses it, so the table cannot run out from rebinds.
    for (int slot = 1; slot <= kLearnSlots; ++slot)
    {
        if (m_learnSlots[slot] == parameter)
        {
            return slot;
        }
    }
    for (int slot = 1; slot <= kLearnSlots; ++slot)
    {
        if (m_learnSlots[slot] == nullptr)
        {
            m_learnSlots[slot] = parameter;
            return slot;
        }
    }
    return 0;
}

void PluginProcessor::releaseUnusedLearnSlots()
{
    const int target = m_learnTarget.load(std::memory_order_relaxed);
    for (int slot = 1; slot <= kLearnSlots; ++slot)
    {
        if (m_learnSlots[slot] == nullptr || slot == target)
        {
            continue;
        }
        bool used = false;
        for (int cc = 0; cc < kCcCount && !used; ++cc)
        {
            used = m_ccSlot[cc].load(std::memory_order_relaxed) == slot;
        }
        if (!used)
        {
            m_learnSlots[slot] = nullptr;
        }
    }
}

bool PluginProcessor::bindCc(int cc, const juce::String& parameterId, bool notifyHost)
{
    if (!juce::isPositiveAndBelow(cc, kCcCount))
    {
        return false;
    }
    auto* const parameter = parameterForId(parameterId);
    if (parameter == nullptr)
    {
        return false;
    }

    const int slot = learnSlotFor(parameter);
    if (slot == 0)
    {
        // A fixed table: a session that taught every slot has no room for another, and says so
        // by refusing rather than by overwriting a binding the player made earlier.
        return false;
    }
    m_ccSlot[cc].store(slot, std::memory_order_relaxed);
    m_ccPendingValue[cc].store(-1, std::memory_order_relaxed);
    releaseUnusedLearnSlots();
    if (notifyHost)
    {
        updateHostDisplay(
            juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
    }
    return true;
}

juce::String PluginProcessor::parameterForCc(int cc) const
{
    if (!juce::isPositiveAndBelow(cc, kCcCount))
    {
        return {};
    }
    const int slot = m_ccSlot[cc].load(std::memory_order_relaxed);
    if (slot <= 0 || slot > kLearnSlots)
    {
        return {};
    }
    if (auto* const withId =
            dynamic_cast<juce::AudioProcessorParameterWithID*>(m_learnSlots[slot]))
    {
        return withId->paramID;
    }
    return {};
}

int PluginProcessor::ccForParameter(const juce::String& parameterId) const
{
    for (int cc = 0; cc < kCcCount; ++cc)
    {
        if (parameterForCc(cc) == parameterId)
        {
            return cc;
        }
    }
    return -1;
}

void PluginProcessor::clearCcFor(const juce::String& parameterId)
{
    bool changed = false;
    for (int cc = 0; cc < kCcCount; ++cc)
    {
        if (parameterForCc(cc) == parameterId)
        {
            if (m_ccSlot[cc].load(std::memory_order_relaxed) != 0)
            {
                changed = true;
            }
            m_ccSlot[cc].store(0, std::memory_order_relaxed);
            m_ccPendingValue[cc].store(-1, std::memory_order_relaxed);
        }
    }
    if (learnTarget() == parameterId)
    {
        m_learnTarget.store(0, std::memory_order_relaxed);
        changed = true;
    }
    if (changed)
    {
        releaseUnusedLearnSlots();
        updateHostDisplay(
            juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
    }
}

void PluginProcessor::armLearn(const juce::String& parameterId)
{
    auto* const parameter = parameterForId(parameterId);
    if (parameter == nullptr)
    {
        return;
    }
    const int slot = learnSlotFor(parameter);
    if (slot == 0)
    {
        return;
    }
    m_learnTarget.store(slot, std::memory_order_relaxed);
    releaseUnusedLearnSlots();
}

juce::String PluginProcessor::learnTarget() const
{
    const int slot = m_learnTarget.load(std::memory_order_relaxed);
    if (slot <= 0 || slot > kLearnSlots)
    {
        return {};
    }
    if (auto* const withId =
            dynamic_cast<juce::AudioProcessorParameterWithID*>(m_learnSlots[slot]))
    {
        return withId->paramID;
    }
    return {};
}

int PluginProcessor::learnedCcs() const
{
    int count = 0;
    for (int cc = 0; cc < kCcCount; ++cc)
    {
        if (m_ccSlot[cc].load(std::memory_order_relaxed) > 0)
        {
            ++count;
        }
    }
    return count;
}

void PluginProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                   juce::MidiBuffer& midiMessages)
{
    const juce::ScopedNoDenormals noDenormals;

    // The MIDI learn map (4.1), the program change (4.2) and the note glide (8.1): a block
    // reads what it heard and records it. The write itself happens on the message thread,
    // because setValueNotifyingHost() is not for this one. A CC while a learn is waiting
    // teaches the control; a program change names the row the pair plays next; a note-on
    // starts the pair's move.
    if (!midiMessages.isEmpty())
    {
        bool heard = false;
        for (const auto metadata : midiMessages)
        {
            const auto message = metadata.getMessage();
            if (message.isMidiClock())
            {
                // M1: the frames between two clocks are the tempo. The count is taken here,
                // because a block is where time is exact; the tempo it makes is the message
                // thread's, like the playhead's.
                const std::int64_t at =
                    m_clockFrame + static_cast<std::int64_t>(metadata.samplePosition);
                if (m_lastClockFrame >= 0)
                {
                    const std::int64_t interval = at - m_lastClockFrame;
                    // A gap of more than a second, or no gap at all, is not a tempo: skip it
                    // and keep the last mean.
                    if (interval > 0 && m_clockSampleRate > 0.0 &&
                        interval <= static_cast<std::int64_t>(m_clockSampleRate))
                    {
                        m_clockIntervals[m_clockIntervalIndex] = interval;
                        m_clockIntervalIndex =
                            (m_clockIntervalIndex + 1) % m_clockIntervals.size();
                        m_clockIntervalCount =
                            std::min(m_clockIntervalCount + 1, m_clockIntervals.size());
                        std::int64_t sum = 0;
                        for (std::size_t i = 0; i < m_clockIntervalCount; ++i)
                        {
                            sum += m_clockIntervals[i];
                        }
                        m_clockIntervalFrames.store(
                            static_cast<double>(sum) /
                                static_cast<double>(m_clockIntervalCount),
                            std::memory_order_relaxed);
                        m_clockPending.store(true, std::memory_order_relaxed);
                        heard = true;
                    }
                }
                m_lastClockFrame = at;
                // M2: while the clock's transport plays, each clock is 1/24 of a quarter note.
                if (m_clockPlaying)
                {
                    ++m_clockTicks;
                }
                continue;
            }
            if (message.isMidiStart() || message.isMidiContinue() || message.isMidiStop())
            {
                // M2: the clock's transport. Start resets the plugin's own ppq to 0; Start
                // and Continue play, Stop freezes it. The block applies the state through
                // applyTransport() after this loop.
                if (message.isMidiStart())
                {
                    m_clockTicks = 0;
                }
                m_clockPlaying = !message.isMidiStop();
                m_hasClockTransport = true;
                continue;
            }
            if (message.isProgramChange())
            {
                // A row the pair does not have is not a row, so a change that names one is
                // ignored rather than folded onto its neighbour. Every channel is listened
                // to: the surface has no channel of its own.
                const int row = message.getProgramChangeNumber();
                if (juce::isPositiveAndBelow(row, getNumPrograms()))
                {
                    m_pendingProgram.store(row, std::memory_order_relaxed);
                    heard = true;
                }
                continue;
            }
            if (message.isNoteOn())
            {
                // A key press starts the pair's glide (8.1): the move and the parameter it
                // writes are the message thread's, so the block only records that a key went
                // down. Velocity does not enter, and isNoteOn() already leaves a note-off out.
                m_noteGlide.store(true, std::memory_order_relaxed);
                heard = true;
                continue;
            }
            if (!message.isController())
            {
                continue;
            }
            const int cc = message.getControllerNumber();
            if (!juce::isPositiveAndBelow(cc, kCcCount))
            {
                continue;
            }
            const int target = m_learnTarget.load(std::memory_order_relaxed);
            if (target > 0)
            {
                m_ccSlot[cc].store(target, std::memory_order_relaxed);
                m_ccPendingValue[cc].store(-1, std::memory_order_relaxed);
                m_learnTarget.store(0, std::memory_order_relaxed);
                heard = true;
                continue;
            }
            if (m_ccSlot[cc].load(std::memory_order_relaxed) > 0)
            {
                m_ccPendingValue[cc].store(message.getControllerValue(),
                                           std::memory_order_relaxed);
                heard = true;
            }
        }
        if (heard)
        {
            triggerAsyncUpdate();
        }
    }
    m_clockFrame += buffer.getNumSamples();

    // The source switch (M3) is read every block: the host branch and the message thread's
    // clock branch both check it, and a change resolves the new source's tempo below.
    const MorphFX::TempoSource tempoSource =
        m_tempoSourceValue != nullptr
            ? MorphFX::tempoSourceFromValue(
                  m_tempoSourceValue->load(std::memory_order_relaxed))
            : MorphFX::TempoSource::Host;

    // The playhead is only valid in a block, so the tempo and the musical position are
    // recorded here: the parameters the tempo resolves are written on the message thread
    // (setValueNotifyingHost() is not for the audio thread), and the sequencer follows the
    // position through the engine that renders this block.
    if (auto* const head = getPlayHead())
    {
        if (const auto position = head->getPosition())
        {
            const auto ppq = position->getPpqPosition();
            m_hasHostPpq = ppq.hasValue();
            if (m_hasHostPpq)
            {
                m_hostPpq = *ppq;
            }
            m_hostPlaying = position->getIsPlaying();
            const auto bpm = position->getBpm();
            const bool hostTempo = bpm.hasValue() && *bpm > 0.0;
            m_hasHostTempo.store(hostTempo, std::memory_order_relaxed);
            if (hostTempo)
            {
                if (tempoSource == MorphFX::TempoSource::Host)
                {
                    // The engine's tempo is this block's, not the last resolved one: the
                    // render that follows this read has to be at the host's tempo. The async
                    // update still resolves the echoes, so parameters stay on their thread.
                    m_blockBpm.store(*bpm, std::memory_order_relaxed);
                    if (m_hostBpm.exchange(*bpm, std::memory_order_relaxed) != *bpm)
                    {
                        // A host's tempo and a tap are one decision - the tempo in force -
                        // so they share a pending value, and the one that moved last wins.
                        m_pendingBpm.store(*bpm, std::memory_order_relaxed);
                        m_blockResolveBpm = *bpm;
                        triggerAsyncUpdate();
                    }
                }
                else
                {
                    // Keep the host's tempo for a later switch back; another source owns
                    // the tempo in force now.
                    m_hostBpm.store(*bpm, std::memory_order_relaxed);
                }
            }
        }
        else
        {
            m_hasHostPpq = false;
            m_hostPlaying = false;
            m_hasHostTempo.store(false, std::memory_order_relaxed);
        }
    }
    else
    {
        m_hasHostPpq = false;
        m_hostPlaying = false;
        m_hasHostTempo.store(false, std::memory_order_relaxed);
    }

    // A tap arrives as a parameter, because that is how a host reaches anything (the
    // preview's reason, 1.4). Reading it here rather than listening for it keeps every write
    // that resolves on the message thread; the comparison is against the value this block
    // last saw, so a resolve that writes the parameter back is not read as a new tap.
    const double tapBpm =
        m_tapTempoValue != nullptr
            ? static_cast<double>(m_tapTempoValue->load(std::memory_order_relaxed))
            : 0.0;
    if (tapBpm > 0.0 && tapBpm != m_appliedTapBpm)
    {
        m_appliedTapBpm = tapBpm;
        m_pendingBpm.store(tapBpm, std::memory_order_relaxed);
        m_blockResolveBpm = tapBpm;
        triggerAsyncUpdate();
    }

    // A source switch (M3) resolves the new source's tempo at once: the host's remembered
    // tempo, the last clock mean, or the tap value. The message thread still writes the
    // divisions, so the switch uses the same hop as a playhead change or a tap.
    if (m_tempoSourceValue != nullptr && tempoSource != m_appliedTempoSource)
    {
        m_appliedTempoSource = tempoSource;
        double target = 0.0;
        switch (tempoSource)
        {
        case MorphFX::TempoSource::Host:
            target = m_hasHostTempo.load(std::memory_order_relaxed)
                         ? m_hostBpm.load(std::memory_order_relaxed)
                         : tapBpm;
            break;
        case MorphFX::TempoSource::Clock:
            if (m_clockSampleRate > 0.0)
            {
                const double intervalFrames =
                    m_clockIntervalFrames.load(std::memory_order_relaxed);
                if (intervalFrames > 0.0)
                {
                    target = 60.0 * m_clockSampleRate / (intervalFrames * 24.0);
                }
            }
            break;
        case MorphFX::TempoSource::Tap: target = tapBpm; break;
        case MorphFX::TempoSource::Count: break;
        }
        if (target > 0.0)
        {
            m_pendingBpm.store(target, std::memory_order_relaxed);
            m_blockResolveBpm = target;
            m_blockBpm.store(target, std::memory_order_relaxed);
            triggerAsyncUpdate();
        }
    }

    // A host hands every bus over in one buffer: the main input's channels come first and the
    // key's (6.1) follow. A caller that drives processBlock directly - the checks do - passes
    // the main bus alone, so the key is read only when the buffer holds its channels.
    juce::AudioBuffer<float> main = getBusBuffer(buffer, true, 0);
    const int channels = main.getNumChannels();
    const int frames = buffer.getNumSamples();
    if (channels < 1 || frames < 1 || (!m_engine.isPrepared() && !m_graphs.isPrepared()))
    {
        return;
    }
    // Never allocate on the audio thread: a block larger than the prepared one
    // leaves the output as it is rather than resizing scratch under the host.
    if (static_cast<std::size_t>(channels * frames) > m_interleaved.size())
    {
        jassertfalse;
        return;
    }
    juce::AudioBuffer<float> key;
    if (getBusCount(true) > 1 && getBus(true, 1)->isEnabled())
    {
        const int keyChannels = getChannelCountOfBus(true, 1);
        if (keyChannels > 0 && buffer.getNumChannels() >= channels + keyChannels)
        {
            key = getBusBuffer(buffer, true, 1);
        }
    }

    // Adopt what the message thread published (matrix, module sets, a preset or a gesture)
    // before this block reads the controller, and run a reversal the message thread asked for
    // here rather than there.
    m_morph.adoptPublishedState();
    if (m_reverseRequested.exchange(false, std::memory_order_relaxed))
    {
        m_morph.reverse(renderEngine());
    }
    if (const int target = m_morphRequested.exchange(-1, std::memory_order_relaxed);
        target >= 0)
    {
        m_morph.morphTo(renderEngine(), target == 1 ? 1.0f : 0.0f);
    }

    // The glide a program change asked for begins here, before the new row is folded in: the
    // controller still holds the pair that was playing, which is what the glide starts from.
    // A selection made before anything has played is the patch the instance starts with, not
    // a move: there is no sound to glide from, so it lands on this block instead.
    switch (m_programGlide.exchange(ProgramGlide::none, std::memory_order_relaxed))
    {
    case ProgramGlide::start:
        if (m_hasPlayed.load(std::memory_order_relaxed))
        {
            m_morph.beginPairGlide(renderEngine());
        }
        break;
    case ProgramGlide::cancel: m_morph.cancelPairGlide(); break;
    case ProgramGlide::none: break;
    }

    // Host automation of a program parameter lands in the running configuration it belongs
    // to; advance() then publishes the pair for the current morph position, so an
    // edited program is audible without the position moving.
    syncRunningConfigurationsFromParameters();
    // The lines the tempo in force divides are resolved here, before the morph publishes them:
    // the message thread writes the same values to the parameters, one block later. The figure
    // is the one this block handed over - a host's change or a tap - not the playhead's, which
    // a tap outranks until the host moves again.
    resolveBlockTempo(m_blockResolveBpm);
    publishAutomatedParameters();
    // Position is the controller's while it moves and the host's when it writes one: a value
    // that differs from the one the last block saw came from a hand, a host or automation, and
    // it takes over from any timed move. A value that names the position the move is already at
    // has nothing to take over from - and that is also the settled copy coming back a block
    // late, which must not stop a glide a button has just started.
    {
        const float requested = m_positionValue->load(std::memory_order_relaxed);
        if (requested != m_positionParameterSeen)
        {
            const float previous = m_positionParameterSeen;
            m_positionParameterSeen = requested;
            if (requested != m_morph.getPosition() && !isPositionEcho(previous, requested))
            {
                m_morph.setPosition(renderEngine(), requested);
            }
        }
    }
    // The preview names an end to hold without touching Position: the controller publishes that
    // end's values and the crossfade at that end, while the pair's own position keeps its value
    // and any timed move goes on.
    m_morph.setPreviewPosition(previewedEnd() != 0 ? soundingPosition() : -1.0f);

    MorphFX::CoreEngine& engine = renderEngine();
    if (m_graphs.isPrepared())
    {
        // Adopt a published graph before the values are written: the block renders the
        // graph the position names, and the call site below compares against what is
        // actually running.
        m_graphs.adoptPending();
        MorphFX::CoreEngine& running = renderEngine();
        applyTransport(running);
        // The position is the pair's, not a graph's: an adopted graph is built from one end's
        // configuration, whose Position is that end's default, and a fade holds the values it
        // started with. Writing the axis into the graph the controller is about to read is
        // what keeps either from reading as a host write - without it a glide that crosses a
        // set change stops on the block after the adoption and the blend jumps to A.
        m_morph.publishPosition(running);
        // The set the position names is decided first: a crossing between the ends begins its
        // change before any value is published. A fade owns the output, so the values stay
        // where the fade started until it lands (S12b).
        m_morph.advancePosition(running, frames);
        adoptGraphFor(m_morph.soundingPosition());
        if (!m_graphs.isTransitioning())
        {
            m_morph.apply(running);
        }
    }
    else
    {
        // The controller adopts a host-written MorphPosition as a manual position and
        // otherwise advances any timed morph, then publishes the program parameters.
        applyTransport(engine);
        m_morph.advance(engine, frames);
    }

    // Where a move came to rest goes back into the parameter on the message thread, so the
    // copy a host reads is the position the morph is at rather than the one it left. Only a
    // settled position is written: mid-glide the audio thread is still moving, and a value it
    // had already passed would arrive as a host's write and drag the move back.
    if (!m_morph.isMorphing())
    {
        const float settled = m_morph.getPosition();
        const float replaced = m_positionValue->load(std::memory_order_relaxed);
        if (settled != replaced)
        {
            // The value the write would replace travels with it in one atomic step: the
            // message thread checks that value before writing, so a host write that lands
            // first has the newer value and its own stands.
            m_pendingPosition.store(packPositionStep(replaced, settled),
                                    std::memory_order_release);
            triggerAsyncUpdate();
        }
    }

    for (int channel = 0; channel < channels; ++channel)
    {
        const float* const source = main.getReadPointer(channel);
        for (int frame = 0; frame < frames; ++frame)
        {
            m_interleaved[static_cast<std::size_t>(frame) * channels + channel] = source[frame];
        }
    }

    // The key is interleaved at the main bus's width, so the engine reads one stride for both
    // and a mono key drives both channels. Empty when no host has plugged one in, which is the
    // pointer the engine takes as "no key".
    const float* keySamples = nullptr;
    if (key.getNumChannels() > 0 && m_interleavedKey.size() == m_interleaved.size())
    {
        const int keyChannels = key.getNumChannels();
        for (int frame = 0; frame < frames; ++frame)
        {
            for (int channel = 0; channel < channels; ++channel)
            {
                const int from = channel < keyChannels ? channel : keyChannels - 1;
                m_interleavedKey[static_cast<std::size_t>(frame) * channels + channel] =
                    key.getSample(from, frame);
            }
        }
        keySamples = m_interleavedKey.data();
    }

    if (m_graphs.isPrepared())
    {
        m_graphs.process(m_interleaved.data(), m_interleaved.data(), frames, keySamples);
    }
    else
    {
        m_engine.process(m_interleaved.data(), m_interleaved.data(), frames, keySamples);
    }

    // The shifter's latency is 0 while it is bypassed and L while it is engaged, and only the
    // message thread may tell the host. Coalesced like the tempo: one flag when the figure
    // changes, which is once per engage and once per disengage rather than once per block.
    const int latency = m_graphs.isPrepared() ? m_graphs.getLatencySamples()
                                              : m_engine.getLatencySamples();
    if (latency != m_pendingLatency.load(std::memory_order_relaxed))
    {
        m_pendingLatency.store(latency, std::memory_order_relaxed);
        triggerAsyncUpdate();
    }

    for (int channel = 0; channel < channels; ++channel)
    {
        float* const destination = main.getWritePointer(channel);
        // The meter's window is the buffer the host is handed, not the engine's scratch: a
        // refused prepare or a path that renders nothing has to show as the silence it is.
        // Every channel past the first two folds into the right bar, so a surround block
        // still shows that it is passing something.
        const std::size_t firstBar = (channel == 0) ? 0 : 1;
        // Mono is a supported layout and has no right channel to read: both bars carry the
        // one channel's peak rather than one bar that never moves.
        const std::size_t lastBar = (channels == 1) ? 1 : firstBar;
        float peak = 0.0f;
        for (int frame = 0; frame < frames; ++frame)
        {
            const float value =
                m_interleaved[static_cast<std::size_t>(frame) * channels + channel];
            destination[frame] = value;
            peak = juce::jmax(peak, std::abs(value));
        }
        // A running maximum, not a plain store: a window between two polls cannot lose an
        // over that happened on a block the meter did not see.
        for (std::size_t bar = firstBar; bar <= lastBar; ++bar)
        {
            if (peak > m_outputPeak[bar].load(std::memory_order_relaxed))
            {
                m_outputPeak[bar].store(peak, std::memory_order_relaxed);
            }
        }
    }

    // From here a program change has a pair to move from.
    m_hasPlayed.store(true, std::memory_order_relaxed);
    m_positionFrame.fetch_add(static_cast<long long>(frames), std::memory_order_relaxed);
}

PluginProcessor::OutputPeak PluginProcessor::takeOutputPeak()
{
    return {m_outputPeak[0].exchange(0.0f, std::memory_order_relaxed),
            m_outputPeak[1].exchange(0.0f, std::memory_order_relaxed)};
}

juce::AudioProcessorEditor* PluginProcessor::createEditor()
{
    return new PluginEditor(*this);
}

juce::String PluginProcessor::presetAsJson() const
{
    MorphFX::PresetSchema::Preset preset;
    preset.position = m_positionValue->load(std::memory_order_relaxed);
    preset.curve = m_curveValue->load(std::memory_order_relaxed);
    preset.durationMs = m_durationValue->load(std::memory_order_relaxed);
    preset.beats = m_durationBeatsValue->load(std::memory_order_relaxed);
    // The beat length is the pair's other duration, and a preset is the pair (schema version
    // 10), so it travels beside the milliseconds instead of staying with the project.

    // The sequencer's pattern (3.3) is the pair's like the axis, so a pair document carries it:
    // the switch, a step's length and the eight Positions, read from the same atomics the
    // controller plays. A one-end document carries none, because a pattern belongs to the pair.
    preset.sequencerOn =
        static_cast<int>(std::lround(m_sequencer[0]->load(std::memory_order_relaxed)));
    preset.sequencerLengthBeats = m_sequencer[1]->load(std::memory_order_relaxed);
    for (std::size_t i = 0; i < kSequencerStepCount; ++i)
    {
        preset.sequencerSteps[i] = m_sequencer[i + 2]->load(std::memory_order_relaxed);
    }

    // The echo rhythm gate (16.1) is the pair's like the sequencer's pattern: a pair document
    // carries the switch, the step division and the eight on/off steps.
    preset.echoGateOn =
        static_cast<int>(std::lround(m_echoGate[0]->load(std::memory_order_relaxed)));
    preset.echoGateLengthBeats = m_echoGate[1]->load(std::memory_order_relaxed);
    for (std::size_t i = 0; i < kEchoGateStepCount; ++i)
    {
        preset.echoGateSteps[i] = m_echoGate[i + 2]->load(std::memory_order_relaxed);
    }

    // The reverse echo (17.1) is one amount for each physical echo path. A pair document
    // carries both; a one-end document carries only its own side.
    preset.reverseA = m_reverse[0]->load(std::memory_order_relaxed);
    preset.reverseB = m_reverse[1]->load(std::memory_order_relaxed);

    // The duck depth (4.2) is a depth the patch is played at rather than a performance
    // action, so the document carries it: one wet return means one value, not one per end.
    preset.ducking = m_ducking->load(std::memory_order_relaxed);

    // The wet tilt (7.1) is the tone the patch is played through rather than a performance
    // action, so the document carries it from schema version 16: one wet return, one value.
    preset.wetTilt = m_wetTilt->load(std::memory_order_relaxed);

    // The curve family is a morph control like the curve, and the shape it names is part of the
    // sound a preset describes (schema version 8). The document gets the family the engine
    // plays - the choice, not a fractional automation value - so a file reopens as it exported.
    preset.curveFamily = static_cast<int>(MorphFX::morphCurveFamilyFromValue(
        m_curveTypeValue->load(std::memory_order_relaxed)));
    for (std::size_t i = 0; i < kProgramParameterCount; ++i)
    {
        // The atomics point into the state tree, so this reads the values the host and the
        // DSP see, including one written by automation since the last block.
        preset.a[i] = m_programA[i]->load(std::memory_order_relaxed);
        preset.b[i] = m_programB[i]->load(std::memory_order_relaxed);
    }
    // The Modern ids are part of the sound from schema version 2 on: they are audible, so a
    // document without them would reopen with a different tail.
    for (std::size_t i = 0; i < kModernParameterCount; ++i)
    {
        preset.modernA[i] = m_modernA[i]->load(std::memory_order_relaxed);
        preset.modernB[i] = m_modernB[i]->load(std::memory_order_relaxed);
    }
    // The matrix is not derived from a parameter: it is the program data beside them. The module
    // sets are too (S12a), and each end owns its own.
    preset.matrixA = m_matrixA;
    preset.matrixB = m_matrixB;
    preset.modulesA = m_morph.getTopologyA();
    preset.modulesB = m_morph.getTopologyB();
    return MorphFX::PresetSchema::toJson(preset);
}

bool PluginProcessor::applyPresetJson(const juce::String& json, juce::String& error, char into,
                                     const juce::String& documentName)
{
    if (into != 0 && sideIndex(into) < 0)
    {
        error = "no end " + juce::String(into);
        return false;
    }

    // Parse and validate before touching anything: a document with one bad value must leave
    // the pair as it was rather than half-imported.
    const std::optional<MorphFX::PresetSchema::Preset> preset =
        MorphFX::PresetSchema::fromJson(json, error);
    if (!preset.has_value())
    {
        return false;
    }

    // An import is an edit: the pair before it is what undo puts back. Pushed after the
    // refusal above, because a refused document changes nothing, and before the provenance
    // below is cleared, so undo restores the two-file origin as well as the sound. The step
    // names the document the way the press that brought it did: a whole pair is a load, one
    // end is an import.
    const juce::String importedEnd =
        preset->scope == MorphFX::PresetSchema::Scope::a ? "A" : "B";
    pushUndo(preset->scope == MorphFX::PresetSchema::Scope::pair
                 ? juce::String("Load preset")
                 : "Import end " + importedEnd);

    // The pair is a document now, not two files: the window's program list may name its row
    // again.
    m_pairFromFiles = false;

    // One rule for the row (3.1): a whole document names it after itself, and anything that
    // writes part of the pair - or text with no file behind it - ends it. Nothing below this
    // line can fail, so the row moves with the document that is about to land.
    setUserRowName(preset->scope == MorphFX::PresetSchema::Scope::pair ? documentName
                                                                     : juce::String());

    // A document is an explicit write, so it lands at once even while a program change's glide
    // is still travelling; a refused document changes nothing, glide included.
    m_programGlide.store(ProgramGlide::cancel, std::memory_order_relaxed);

    // A one-end document is that end's program data and nothing else (version 11). It takes the
    // copy path, so its routing and module set travel with it and the host is told; the pair's
    // axis and the other end are left exactly as they were.
    if (preset->scope != MorphFX::PresetSchema::Scope::pair)
    {
        const bool savedA = preset->scope == MorphFX::PresetSchema::Scope::a;
        // The document says which end it was written from; the importer says which end it goes
        // to. With no destination the two agree, which is what a caller that never chose gets.
        const bool writtenA = into == 0 ? savedA : into == 'a';
        EndSnapshot snapshot;
        snapshot.classic = savedA ? preset->a : preset->b;
        snapshot.modern = savedA ? preset->modernA : preset->modernB;
        snapshot.matrix = savedA ? preset->matrixA : preset->matrixB;
        snapshot.modules = savedA ? preset->modulesA : preset->modulesB;
        applyEnd(writtenA ? 'a' : 'b', snapshot);
        // Reverse is a pair control rather than program data, but a one-end document carries
        // its own side's amount: an import writes that amount on the destination path and
        // leaves the other path's reverse alone.
        const float reverse = savedA ? preset->reverseA : preset->reverseB;
        const MorphFX::ParameterId reverseId =
            writtenA ? MorphFX::ParameterId::ReverseA : MorphFX::ParameterId::ReverseB;
        if (auto* parameter = m_state.getParameter(parameterId(reverseId)))
        {
            parameter->setValueNotifyingHost(
                MorphFX::normaliseParameter(reverseId, reverse));
        }
        // applyEnd clears the provenance a copy clears, and an import is not a copy: the delays
        // are the document's, so a later tempo change must not re-resolve them.
        m_importedEnd[writtenA ? 0 : 1].store(true, std::memory_order_relaxed);
        return true;
    }

    for (std::size_t i = 0; i < kProgramParameterCount; ++i)
    {
        for (std::size_t side = 0; side < 2; ++side)
        {
            if (auto* parameter = m_programParameters[side][i])
            {
                const float value = side == 0 ? preset->a[i] : preset->b[i];
                parameter->setValueNotifyingHost(
                    MorphFX::normaliseParameter(kProgramParameters[i], value));
            }
        }
    }

    // A version-1 document has already been translated to the Modern defaults, so applying
    // them unconditionally is what makes an old file load as the sound it described.
    for (std::size_t i = 0; i < kModernParameterCount; ++i)
    {
        for (std::size_t side = 0; side < 2; ++side)
        {
            const char letter = side == 0 ? 'a' : 'b';
            if (auto* parameter =
                    m_state.getParameter(programParameterId(kModernParameters[i], letter)))
            {
                const float value = side == 0 ? preset->modernA[i] : preset->modernB[i];
                parameter->setValueNotifyingHost(
                    MorphFX::normaliseParameter(kModernParameters[i], value));
            }
        }
    }

    // The family is written with the curve it refines, including for a document that predates
    // it: such a document is Power, which is what its build played. The beat length comes with
    // the millisecond duration it stands in for; a document that predates it says 0 there.
    // The pair's controls: the axis's five, the duck depth (4.2), the wet tilt (7.1), the
    // sequencer's ten (version 12), the echo rhythm gate's ten (version 22) and the two
    // reverse amounts (version 23). A document that predates any of them has already been
    // translated to the defaults that sound it described, so applying all of them is what
    // makes an old file load as its build played.
    constexpr std::size_t kSequencerStart = 7;
    constexpr std::size_t kEchoGateStart = kSequencerStart + kSequencerParameterCount;
    constexpr std::size_t kReverseStart = kEchoGateStart + kEchoGateParameterCount;
    constexpr std::size_t kPairControls = kReverseStart + kReverseParameters.size();
    const std::array<MorphFX::ParameterId, kPairControls> morphIds{
        MorphFX::ParameterId::MorphPosition, MorphFX::ParameterId::MorphCurve,
        MorphFX::ParameterId::MorphCurveType, MorphFX::ParameterId::MorphDurationMs,
        MorphFX::ParameterId::MorphDurationBeats, MorphFX::ParameterId::Ducking,
        MorphFX::ParameterId::WetTilt, MorphFX::ParameterId::SequencerOn,
        MorphFX::ParameterId::SequencerLengthBeats,
        MorphFX::ParameterId::SequencerStep1, MorphFX::ParameterId::SequencerStep2,
        MorphFX::ParameterId::SequencerStep3, MorphFX::ParameterId::SequencerStep4,
        MorphFX::ParameterId::SequencerStep5, MorphFX::ParameterId::SequencerStep6,
        MorphFX::ParameterId::SequencerStep7, MorphFX::ParameterId::SequencerStep8,
        MorphFX::ParameterId::EchoGateOn, MorphFX::ParameterId::EchoGateLengthBeats,
        MorphFX::ParameterId::EchoGateStep1, MorphFX::ParameterId::EchoGateStep2,
        MorphFX::ParameterId::EchoGateStep3, MorphFX::ParameterId::EchoGateStep4,
        MorphFX::ParameterId::EchoGateStep5, MorphFX::ParameterId::EchoGateStep6,
        MorphFX::ParameterId::EchoGateStep7, MorphFX::ParameterId::EchoGateStep8,
        MorphFX::ParameterId::ReverseA, MorphFX::ParameterId::ReverseB};
    std::array<float, kPairControls> morphValues{};
    morphValues[0] = preset->position;
    morphValues[1] = preset->curve;
    morphValues[2] = static_cast<float>(preset->curveFamily);
    morphValues[3] = preset->durationMs;
    morphValues[4] = preset->beats;
    morphValues[5] = preset->ducking;
    morphValues[6] = preset->wetTilt;
    morphValues[kSequencerStart] = static_cast<float>(preset->sequencerOn);
    morphValues[kSequencerStart + 1] = preset->sequencerLengthBeats;
    for (std::size_t i = 0; i < kSequencerStepCount; ++i)
    {
        morphValues[kSequencerStart + 2 + i] = preset->sequencerSteps[i];
    }
    morphValues[kEchoGateStart] = static_cast<float>(preset->echoGateOn);
    morphValues[kEchoGateStart + 1] = preset->echoGateLengthBeats;
    for (std::size_t i = 0; i < kEchoGateStepCount; ++i)
    {
        morphValues[kEchoGateStart + 2 + i] = preset->echoGateSteps[i];
    }
    morphValues[kReverseStart] = preset->reverseA;
    morphValues[kReverseStart + 1] = preset->reverseB;
    for (std::size_t i = 0; i < morphIds.size(); ++i)
    {
        if (auto* parameter = m_state.getParameter(parameterId(morphIds[i])))
        {
            parameter->setValueNotifyingHost(
                MorphFX::normaliseParameter(morphIds[i], morphValues[i]));
        }
    }

    // The matrix is not a parameter, so it does not travel through the host's automation: the
    // document's cells are copied straight into the configurations the controller publishes
    // from, and the next block sends them to the engine.
    m_matrixA = preset->matrixA;
    m_matrixB = preset->matrixB;
    pushMatrixIntoConfigurations();

    // The sets are program data like the matrix, and they travel with the document. The running
    // engine keeps the set it was built with; the next prepareToPlay builds the position's one
    // (S12b's crossfade is what makes a change live).
    m_morph.setTopologyA(preset->modulesA);
    m_morph.setTopologyB(preset->modulesB);

    // The pair is the document now: it comes from no slot and from no program row. The index
    // the host reads is left alone, because the host still needs one.
    clearRegisterPairing();
    m_importedEnd[0].store(true, std::memory_order_relaxed);
    m_importedEnd[1].store(true, std::memory_order_relaxed);
    // The matrix and the two module sets are program data the host has no parameter for.
    updateHostDisplay(
        juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
    return true;
}

bool PluginProcessor::applyPresetPair(const juce::String& aJson, const juce::String& bJson,
                                      juce::String& error)
{
    // Both documents before either end: a second file this build refuses must leave the pair
    // holding what it held, not the first file on one side and the old sound on the other.
    const std::optional<MorphFX::PresetSchema::Preset> first =
        MorphFX::PresetSchema::fromJson(aJson, error);
    if (!first.has_value())
    {
        error = "End A: " + error;
        return false;
    }
    const std::optional<MorphFX::PresetSchema::Preset> second =
        MorphFX::PresetSchema::fromJson(bJson, error);
    if (!second.has_value())
    {
        error = "End B: " + error;
        return false;
    }

    // One document becomes one end as the sound it plays, by the law the capture uses: a pair
    // document is read at the position it was saved with, so a file saved at B contributes
    // B's sound rather than an A end it never played. A one-end document is that end already.
    const auto soundOf = [](const MorphFX::PresetSchema::Preset& preset) {
        EndSnapshot end;
        if (preset.scope == MorphFX::PresetSchema::Scope::pair)
        {
            const float shaped = MorphFX::applyMorphCurve(
                preset.position, preset.curve,
                MorphFX::morphCurveFamilyFromValue(static_cast<float>(preset.curveFamily)));
            for (std::size_t i = 0; i < kProgramParameterCount; ++i)
            {
                end.classic[i] = MorphFX::interpolateParameter(
                    kProgramParameters[i], preset.a[i], preset.b[i], shaped);
            }
            for (std::size_t i = 0; i < kModernParameterCount; ++i)
            {
                end.modern[i] = MorphFX::interpolateParameter(
                    kModernParameters[i], preset.modernA[i], preset.modernB[i], shaped);
            }
            end.matrix =
                MorphFX::interpolateMatrices(preset.matrixA, preset.matrixB, shaped);
            // A set is a choice rather than a value, so the document's own position names it.
            end.modules = preset.position < 0.5f ? preset.modulesA : preset.modulesB;
            return end;
        }

        const bool savedA = preset.scope == MorphFX::PresetSchema::Scope::a;
        end.classic = savedA ? preset.a : preset.b;
        end.modern = savedA ? preset.modernA : preset.modernB;
        end.matrix = savedA ? preset.matrixA : preset.matrixB;
        end.modules = savedA ? preset.modulesA : preset.modulesB;
        return end;
    };

    // An explicit write, like an import: it lands at once even while a program change's glide
    // is still travelling, and the pair before it is what undo puts back.
    pushUndo("Two files");
    applyEnd('a', soundOf(*first));
    applyEnd('b', soundOf(*second));
    // applyEnd clears the provenance a copy clears, and a two-file pair is not a copy: the
    // delays are the documents', so a later tempo change must not re-resolve them.
    m_importedEnd[0].store(true, std::memory_order_relaxed);
    m_importedEnd[1].store(true, std::memory_order_relaxed);
    m_pairFromFiles = true;
    // Two files are not one document: a row named by a document is not this pair (3.1).
    setUserRowName({});
    return true;
}

juce::String PluginProcessor::endAsJson(char side) const
{
    const int which = sideIndex(side);
    if (which < 0)
    {
        return {};
    }

    MorphFX::PresetSchema::Preset preset;
    preset.scope = which == 0 ? MorphFX::PresetSchema::Scope::a : MorphFX::PresetSchema::Scope::b;
    preset.reverseA = m_reverse[0]->load(std::memory_order_relaxed);
    preset.reverseB = m_reverse[1]->load(std::memory_order_relaxed);
    const EndSnapshot snapshot = snapshotEnd(side);
    if (which == 0)
    {
        preset.a = snapshot.classic;
        preset.modernA = snapshot.modern;
        preset.matrixA = snapshot.matrix;
        preset.modulesA = snapshot.modules;
    }
    else
    {
        preset.b = snapshot.classic;
        preset.modernB = snapshot.modern;
        preset.matrixB = snapshot.matrix;
        preset.modulesB = snapshot.modules;
    }
    return MorphFX::PresetSchema::toJson(preset);
}

bool PluginProcessor::saveEndToFile(const juce::File& file, char side, juce::String& error) const
{
    const juce::String json = endAsJson(side);
    if (json.isEmpty())
    {
        error = "no end " + juce::String(side);
        return false;
    }
    if (!file.replaceWithText(json))
    {
        error = "could not write " + file.getFullPathName();
        return false;
    }
    return true;
}

bool PluginProcessor::savePresetToFile(const juce::File& file, juce::String& error)
{
    if (!file.replaceWithText(presetAsJson()))
    {
        error = "could not write " + file.getFullPathName();
        return false;
    }

    // A file the player named is a document, and a whole document names the pair's row (3.1).
    setUserRowName(file.getFileNameWithoutExtension());
    return true;
}

/// The one place the user row moves (3.1), so every way in and out of a pair is one rule: the
/// name is the document the pair came from, and an empty name says no document holds it now.
void PluginProcessor::renameUserRow(const juce::String& name)
{
    const juce::String wanted = name.trim().substring(0, kProgramNameLength);
    if (wanted.isEmpty() || m_userRowName.isEmpty())
    {
        return;
    }
    setUserRowName(wanted);
}

void PluginProcessor::setUserRowName(const juce::String& name)
{
    const juce::String wanted = name.trim().substring(0, kProgramNameLength);
    if (m_userRowName == wanted)
    {
        return;
    }
    m_userRowName = wanted;
    // The window rebuilds its list on this count, and the host is told the state moved.
    m_listVersion.fetch_add(1, std::memory_order_relaxed);
    updateHostDisplay(
        juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
}

bool PluginProcessor::loadPresetFromFile(const juce::File& file, juce::String& error, char into)
{
    if (!file.existsAsFile())
    {
        error = "no file at " + file.getFullPathName();
        return false;
    }
    return applyPresetJson(file.loadFileAsString(), error, into,
                           file.getFileNameWithoutExtension());
}

juce::File PluginProcessor::presetFolder()
{
    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
        .getChildFile("MorpheusFX Presets");
}

namespace {

/// One line of a folder's index (3.2): a document's name, its tag and its star.
struct PresetIndexRow
{
    juce::String name;
    juce::String tag;
    bool favourite{false};
};

std::vector<PresetIndexRow> readPresetIndex(const juce::File& folder)
{
    std::vector<PresetIndexRow> rows;
    const juce::File file = PluginProcessor::presetIndexFile(folder);
    juce::String text;
    if (file.existsAsFile())
    {
        text = file.loadFileAsString();
    }

    // Lenient on purpose: a line with no name is skipped, a line with no fields after the name
    // is a tag and no star, and a word that is not `1` is no star.
    for (const juce::String& line : juce::StringArray::fromLines(text))
    {
        if (line.trim().isEmpty())
        {
            continue;
        }
        juce::StringArray fields;
        fields.addTokens(line, "\t", "");
        if (fields.isEmpty() || fields[0].trim().isEmpty())
        {
            continue;
        }
        PresetIndexRow row;
        row.name = fields[0].trim();
        row.tag = fields.size() > 1 ? fields[1].trim() : juce::String();
        row.favourite = fields.size() > 2 && fields[2].trim() == "1";
        rows.push_back(row);
    }
    return rows;
}

void writePresetIndex(const juce::File& folder, std::vector<PresetIndexRow> rows)
{
    // Sorted by name, so two writers that change different rows produce the same file, and a
    // row with neither a tag nor a star is not a line at all.
    rows.erase(std::remove_if(rows.begin(), rows.end(),
                              [](const PresetIndexRow& row)
                              { return row.tag.isEmpty() && !row.favourite; }),
               rows.end());
    std::sort(rows.begin(), rows.end(),
              [](const PresetIndexRow& left, const PresetIndexRow& right)
              { return left.name.compareIgnoreCase(right.name) < 0; });

    juce::StringArray lines;
    for (const PresetIndexRow& row : rows)
    {
        lines.add(row.name + "\t" + row.tag + "\t" + (row.favourite ? "1" : "0"));
    }

    const juce::File file = PluginProcessor::presetIndexFile(folder);
    if (lines.isEmpty())
    {
        file.deleteFile();
        return;
    }
    file.replaceWithText(lines.joinIntoString("\n") + "\n");
}

void writePresetRow(const juce::File& folder, const juce::File& file, const juce::String& tag,
                    bool favourite)
{
    std::vector<PresetIndexRow> rows = readPresetIndex(folder);
    const juce::String name = file.getFileName();
    PresetIndexRow* found = nullptr;
    for (PresetIndexRow& row : rows)
    {
        if (row.name == name)
        {
            found = &row;
        }
    }
    if (found == nullptr)
    {
        rows.push_back(PresetIndexRow{name, {}, false});
        found = &rows.back();
    }
    found->tag = tag.trim();
    found->favourite = favourite;
    writePresetIndex(folder, rows);
}

}  // namespace

juce::File PluginProcessor::presetIndexFile(const juce::File& folder)
{
    return folder.getChildFile("Preset-Index.txt");
}

void PluginProcessor::setPresetTag(const juce::File& folder, const juce::File& file,
                                   const juce::String& tag)
{
    bool favourite = false;
    for (const PresetIndexRow& row : readPresetIndex(folder))
    {
        if (row.name == file.getFileName())
        {
            favourite = row.favourite;
        }
    }
    writePresetRow(folder, file, tag, favourite);
}

void PluginProcessor::setPresetFavourite(const juce::File& folder, const juce::File& file,
                                         bool favourite)
{
    juce::String tag;
    for (const PresetIndexRow& row : readPresetIndex(folder))
    {
        if (row.name == file.getFileName())
        {
            tag = row.tag;
        }
    }
    writePresetRow(folder, file, tag, favourite);
}

std::vector<PluginProcessor::PresetEntry>
    PluginProcessor::filterPresetEntries(const std::vector<PresetEntry>& entries,
                                         const juce::String& query)
{
    juce::StringArray words;
    words.addTokens(query.trim(), " ", "");
    words.removeEmptyStrings();

    std::vector<PresetEntry> kept;
    for (const PresetEntry& entry : entries)
    {
        bool matches = true;
        for (const juce::String& word : words)
        {
            if (word == "*")
            {
                matches = matches && entry.favourite;
            }
            else if (word.startsWithChar('#'))
            {
                matches = matches && entry.tag.containsIgnoreCase(word.substring(1).trim());
            }
            else
            {
                matches = matches && (entry.name.containsIgnoreCase(word) ||
                                      entry.tag.containsIgnoreCase(word));
            }
        }
        if (matches)
        {
            kept.push_back(entry);
        }
    }
    return kept;
}

std::vector<PluginProcessor::PresetEntry>
    PluginProcessor::listPresetsIn(const juce::File& folder)
{
    std::vector<PresetEntry> entries;
    if (!folder.isDirectory())
    {
        return entries;
    }
    const std::vector<PresetIndexRow> index = readPresetIndex(folder);

    // One level deep and one extension: a library is a folder of documents, not the disk. Each
    // file is read before it is listed, so every row a browser shows is one it can open.
    const juce::String wildcard =
        juce::String("*.") + MorphFX::PresetSchema::kFileExtension;
    for (const juce::File& file :
         folder.findChildFiles(juce::File::findFiles, false, wildcard))
    {
        juce::String error;
        const std::optional<MorphFX::PresetSchema::Preset> preset =
            MorphFX::PresetSchema::fromJson(file.loadFileAsString(), error);
        if (!preset.has_value())
        {
            continue;
        }

        PresetEntry entry;
        entry.file = file;
        entry.name = file.getFileNameWithoutExtension();
        // The player's words for the row come from the folder's index (3.2), keyed by the file
        // name with its extension: a tag belongs to the file, not to the name it shows.
        for (const PresetIndexRow& row : index)
        {
            if (row.name == file.getFileName())
            {
                entry.tag = row.tag;
                entry.favourite = row.favourite;
            }
        }
        entry.pair = preset->scope == MorphFX::PresetSchema::Scope::pair;
        entry.end = preset->scope == MorphFX::PresetSchema::Scope::a
                        ? 'a'
                        : preset->scope == MorphFX::PresetSchema::Scope::b ? 'b' : 0;
        entries.push_back(entry);
    }

    // Case-insensitive, because a name is a name rather than a byte string: a folder's rows
    // should not put every capital ahead of every lower-case letter.
    std::sort(entries.begin(), entries.end(),
              [](const PresetEntry& left, const PresetEntry& right) {
                  return left.name.compareIgnoreCase(right.name) < 0;
              });
    return entries;
}

int PluginProcessor::stepPresetEntry(const std::vector<PresetEntry>& entries,
                                     const juce::File& current, int step)
{
    const int count = static_cast<int>(entries.size());
    if (count == 0)
    {
        return -1;
    }

    int at = -1;
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        if (entries[i].file == current)
        {
            at = static_cast<int>(i);
        }
    }

    if (at < 0)
    {
        // A file the folder no longer holds is no row, so the first step forward opens the
        // first row and the first step back the last.
        return step < 0 ? count - 1 : 0;
    }

    // A step wraps, so the folder's ends are as reachable as its middle.
    return ((at + step) % count + count) % count;
}

juce::String PluginProcessor::bankAsJson() const
{
    auto* root = new juce::DynamicObject();
    root->setProperty("document", "morphfx-user-bank");
    root->setProperty("version", 1);

    // Every slot is named, stored or not, so a reader that keeps its own seeds still learns
    // which of them the writer's library holds. A stored slot carries its program values under
    // the parameter ids and the panel rate those values played at.
    juce::Array<juce::var> slots;
    for (std::size_t slot = 0; slot < kNumRegisters; ++slot)
    {
        auto* row = new juce::DynamicObject();
        row->setProperty("index", static_cast<int>(slot));
        const bool stored = m_registerStored[slot];
        row->setProperty("stored", stored);
        if (stored)
        {
            const Register& values = m_registers[slot];
            for (std::size_t i = 0; i < kProgramParameterCount; ++i)
            {
                const juce::String key =
                    "p" + juce::String(static_cast<int>(kProgramParameters[i]));
                // Floats widen to doubles exactly, as the project state writes them, so the
                // slot reads back as the values it stored rather than a rounded copy.
                row->setProperty(key, static_cast<double>(values[i]));
            }
            row->setProperty("morphRate",
                             juce::roundToInt(values[kRegisterRateIndex]));
        }
        slots.add(juce::var(row));
    }
    root->setProperty("slots", slots);
    return juce::JSON::toString(juce::var(root));
}

bool PluginProcessor::applyBankJson(const juce::String& text, juce::String& error)
{
    juce::var parsed;
    const juce::Result parseResult = juce::JSON::parse(text, parsed);
    if (parseResult.failed() || !parsed.isObject())
    {
        error = "the file is not JSON";
        return false;
    }

    // What a file is, is a property of the file: a preset is not a bank and must not have its
    // first end read as slot 1 by a reader willing to guess.
    auto* root = parsed.getDynamicObject();
    if (root->getProperty("document").toString() != "morphfx-user-bank")
    {
        error = "not a MorpheusFX user bank";
        return false;
    }
    const juce::var versionVar = root->getProperty("version");
    if (!versionVar.isInt() && !versionVar.isInt64())
    {
        error = "bank version is not an integer";
        return false;
    }
    const juce::int64 versionWide = static_cast<juce::int64>(versionVar);
    if (versionWide != 1)
    {
        error = "bank version " + juce::String(versionWide) + " is not one this build reads";
        return false;
    }
    const juce::var slots = root->getProperty("slots");
    if (!slots.isArray() || slots.size() == 0)
    {
        error = "the bank names no slots";
        return false;
    }

    // The bank starts as the unit ships, so a document that names a few slots leaves the rest
    // at the reader's own effect - including the seeds of a build later than its file.
    fillRegistersFromPresetDump();
    clearRegisterPairing();
    for (const juce::var& rowVar : *slots.getArray())
    {
        auto* row = rowVar.getDynamicObject();
        if (row == nullptr || !static_cast<bool>(row->getProperty("stored")))
        {
            continue;
        }

        const juce::var indexVar = row->getProperty("index");
        if (!indexVar.isInt() && !indexVar.isInt64())
        {
            continue;
        }
        const juce::int64 indexWide = static_cast<juce::int64>(indexVar);
        if (indexWide < 0 || indexWide >= static_cast<juce::int64>(kNumRegisters))
        {
            continue;
        }
        const int index = static_cast<int>(indexWide);

        const auto slotIndex = static_cast<std::size_t>(index);
        Register& slot = m_registers[slotIndex];
        for (std::size_t i = 0; i < kProgramParameterCount; ++i)
        {
            const juce::String key =
                "p" + juce::String(static_cast<int>(kProgramParameters[i]));
            // A missing value keeps the effect the slot ships with, exactly as the project
            // state's bank element reads an absent attribute.
            if (row->hasProperty(key))
            {
                slot[i] = static_cast<float>(static_cast<double>(row->getProperty(key)));
            }
        }
        const juce::var rateVar = row->getProperty("morphRate");
        int rate = 0;
        if (rateVar.isInt() || rateVar.isInt64())
        {
            const juce::int64 rateWide = static_cast<juce::int64>(rateVar);
            if (rateWide >= -32768 && rateWide <= 32767)
            {
                rate = static_cast<int>(rateWide);
            }
        }
        slot[kRegisterRateIndex] = static_cast<float>(rate);
        m_registerStored[slotIndex] = true;
    }
    updateHostDisplay(
        juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
    return true;
}

bool PluginProcessor::saveBankToFile(const juce::File& file, juce::String& error) const
{
    if (!file.replaceWithText(bankAsJson()))
    {
        error = "could not write " + file.getFullPathName();
        return false;
    }
    return true;
}

bool PluginProcessor::loadBankToFile(const juce::File& file, juce::String& error)
{
    if (!file.existsAsFile())
    {
        error = "no file at " + file.getFullPathName();
        return false;
    }
    return applyBankJson(file.loadFileAsString(), error);
}

juce::File PluginProcessor::bankFolder()
{
    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
        .getChildFile("MorpheusFX Banks");
}

juce::File PluginProcessor::bankFileNamed(const juce::File& folder, const juce::String& name)
{
    juce::String legal = juce::File::createLegalFileName(name.trim());
    if (legal.endsWithIgnoreCase(".mfxb"))
    {
        legal = legal.dropLastCharacters(5).trim();
    }
    // A name of dots alone would be a directory or a file with no name of its own.
    if (legal.removeCharacters(".").isEmpty())
    {
        legal = kStandingBankName;
    }
    return folder.getChildFile(legal + ".mfxb");
}

juce::StringArray PluginProcessor::bankNamesIn(const juce::File& folder)
{
    juce::StringArray names;
    if (!folder.isDirectory())
    {
        return names;
    }
    // One level deep and one extension: a bank is a file of the folder, not of the disk.
    for (const juce::File& file : folder.findChildFiles(juce::File::findFiles, false, "*.mfxb"))
    {
        names.add(file.getFileNameWithoutExtension());
    }
    names.sort(true);
    return names;
}

void PluginProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    // The parameters are the state. copyState() flushes the live values into the tree
    // first, and the two configurations are folded back out of them on load, so there
    // is no second copy to keep in step.
    if (auto xml = m_state.copyState().createXml())
    {
        // The program a state came from is not derivable from the parameters: ten of the
        // eighteen programs store the same all-default values, and a host can restore a
        // state before it publishes the values. The index is written beside them.
        xml->setAttribute("currentProgram", m_currentProgram.load(std::memory_order_relaxed));

        // An imported pair's delays must not be re-resolved from the program row after the
        // project is reloaded, so the provenance travels beside the program index: the index
        // is what the host needs, and these say the values are not that row's.
        xml->setAttribute("importedA",
                          m_importedEnd[0].load(std::memory_order_relaxed) ? 1 : 0);
        xml->setAttribute("importedB",
                          m_importedEnd[1].load(std::memory_order_relaxed) ? 1 : 0);

        // The tempo the delays were last resolved at travels beside them: a tempo change only
        // rewrites a line that still holds that resolve, so a project opened at another tempo
        // must not read every line as the user's and stop following. A state written before
        // this attribute existed reads as 0 and re-resolves on the first tempo change.
        xml->setAttribute("resolvedBpm", m_resolvedBpm.load(std::memory_order_relaxed));

        // The document that names a user row (3.1) travels beside the program names. A project
        // with no such row writes nothing.
        if (m_userRowName.isNotEmpty())
        {
            xml->setAttribute("userRow", m_userRowName);
        }

        // The MIDI learn map (4.1) is neither a parameter nor program data: one element, and
        // only when a CC is bound, so an untouched project keeps the size it had.
        {
            juce::XmlElement* learned = nullptr;
            for (int cc = 0; cc < kCcCount; ++cc)
            {
                const juce::String id = parameterForCc(cc);
                if (id.isEmpty())
                {
                    continue;
                }
                if (learned == nullptr)
                {
                    learned = xml->createNewChildElement("MIDILEARN");
                    learned->setAttribute("version", 1);
                }
                auto* const entry = learned->createNewChildElement("CC");
                entry->setAttribute("cc", cc);
                entry->setAttribute("parameter", id);
            }
        }

        // The names a player gave rows (3.1) are neither a parameter nor program data, so they
        // sit in an element of their own. A project that renamed nothing writes none, so a
        // state keeps the size it had.
        {
            const juce::ScopedLock lock(m_programNameLock);
            juce::XmlElement* names = nullptr;
            for (int row = 0; row < m_programNames.size(); ++row)
            {
                if (m_programNames[row].isEmpty())
                {
                    continue;
                }
                if (names == nullptr)
                {
                    names = xml->createNewChildElement("PROGRAMNAMES");
                    names->setAttribute("version", 1);
                }
                auto* const entry = names->createNewChildElement("PROGRAM");
                entry->setAttribute("index", row);
                entry->setAttribute("name", m_programNames[row]);
            }
        }

        // The matrix is program data, not a parameter: one element with the cells that exist,
        // per side. An untouched project writes none, so a state stays the size it was.
        if (!m_matrixA.empty() || !m_matrixB.empty())
        {
            auto* matrix = xml->createNewChildElement("MATRIX");
            matrix->setAttribute("version", 1);
            const auto writeSide = [matrix](const char* tag, const MorphFX::MatrixGrid& grid) {
                auto* side = matrix->createNewChildElement(tag);
                for (std::uint32_t source = 0; source < MorphFX::kMatrixSourceCount; ++source)
                {
                    for (std::uint32_t destination = 1;
                         destination <= MorphFX::kMatrixDestinationCount; ++destination)
                    {
                        const int weight = grid.get(source, destination);
                        if (weight == 0)
                        {
                            continue;
                        }
                        auto* cell = side->createNewChildElement("CELL");
                        cell->setAttribute("source", static_cast<int>(source));
                        cell->setAttribute("destination", static_cast<int>(destination));
                        cell->setAttribute("weight", weight);
                    }
                }
            };
            writeSide("SIDE_A", m_matrixA);
            writeSide("SIDE_B", m_matrixB);
        }

        // The module set per end is program data like the matrix (S12a), written as names
        // because that is how a document writes them. A project with the full set at both ends
        // writes nothing, so its state keeps the size it had.
        const MorphFX::GraphTopology& modulesA = m_morph.getTopologyA();
        const MorphFX::GraphTopology& modulesB = m_morph.getTopologyB();
        if (modulesA != MorphFX::GraphTopology::full() ||
            modulesB != MorphFX::GraphTopology::full())
        {
            auto* modules = xml->createNewChildElement("MODULES");
            modules->setAttribute("version", 1);
            const auto writeSet = [](juce::XmlElement& element, const char* attribute,
                                     const MorphFX::GraphTopology& topology) {
                juce::String names;
                for (std::size_t i = 0; i < MorphFX::kModuleCount; ++i) {
                    const auto module = static_cast<MorphFX::ModuleType>(i);
                    if (!topology.has(module)) {
                        continue;
                    }
                    if (names.isNotEmpty()) {
                        names << ",";
                    }
                    names << MorphFX::moduleName(module);
                }
                element.setAttribute(attribute, names);
            };
            writeSet(*modules, "a", modulesA);
            writeSet(*modules, "b", modulesB);
        }

        // The user bank: the pairing and the slots the user has stored into, under a version
        // so a later layout can be migrated rather than guessed. A slot without a row is the
        // preset it ships with, rebuilt from the build's own table on load, so a project
        // carries only what its user changed - and a later reading, or a changed seed, reaches
        // every slot the project never stored into.
        auto* registers = xml->createNewChildElement("REGISTERS");
        registers->setAttribute("version", 1);
        registers->setAttribute("a", m_registerForSide[0].load(std::memory_order_relaxed));
        registers->setAttribute("b", m_registerForSide[1].load(std::memory_order_relaxed));
        for (std::size_t slot = 0; slot < kNumRegisters; ++slot)
        {
            // Only a slot the user has stored is written. The seeds and the readings are
            // factory content the build already carries; writing them would freeze one
            // build's table into every project, and a later reading or a changed seed would
            // then never reach a slot the project never touched.
            if (!m_registerStored[slot])
            {
                continue;
            }

            const Register& values = m_registers[slot];
            auto* child = registers->createNewChildElement("REGISTER");
            child->setAttribute("index", static_cast<int>(slot));
            for (std::size_t i = 0; i < kProgramParameterCount; ++i)
            {
                // Floats widen to doubles exactly and are read back the same way, so a
                // restored slot recalls the values it stored, not a rounded copy.
                child->setAttribute("p" + juce::String(static_cast<int>(i)),
                                    static_cast<double>(values[i]));
            }
            // The rate is a panel integer, not one of the program values.
            child->setAttribute("morphRate",
                                juce::roundToInt(values[kRegisterRateIndex]));
        }

        // A recorded gesture (4.4) is the controller's buffer, not a parameter: the host has no
        // id for it, and a project that reopens has to play the sweep it captured. One element
        // with the points as two lists, and none when nothing was recorded, so a project that
        // never swept keeps the size it had.
        int gestureCount = 0;
        double gestureSpan = 0.0;
        std::array<float, MorphFX::MorphController::kGesturePointCount> gesturePositions{};
        std::array<double, MorphFX::MorphController::kGesturePointCount> gestureOffsets{};
        m_morph.copyGesture(gestureCount, gestureSpan, gesturePositions.data(),
                            gestureOffsets.data());
        if (gestureCount >= 2)
        {
            auto* gesture = xml->createNewChildElement("GESTURE");
            gesture->setAttribute("version", 1);
            gesture->setAttribute("count", gestureCount);
            gesture->setAttribute("span", gestureSpan);
            juce::String positions;
            juce::String times;
            for (int i = 0; i < gestureCount; ++i)
            {
                if (i > 0)
                {
                    positions << " ";
                    times << " ";
                }
                // A position is a fraction, so six places carry it; an offset is a count of
                // frames, which the capture adds as whole blocks and reads back as one.
                positions << juce::String(gesturePositions[static_cast<std::size_t>(i)], 6);
                times << juce::String(
                    juce::roundToInt(gestureOffsets[static_cast<std::size_t>(i)]));
            }
            gesture->setAttribute("positions", positions);
            gesture->setAttribute("offsets", times);

            // The capture's own sample rate is what the span counts in, so a project reopened
            // at another rate still plays the sweep over the time it took. The active graph's
            // rate is the one that recorded it, in both the one-set and the two-set case; the
            // saved rate stands in before the first prepare.
            const bool prepared = m_engine.isPrepared() || m_graphs.isPrepared();
            double gestureRate =
                prepared ? static_cast<double>(renderEngine().getSampleRate()) : 0.0;
            if (gestureRate <= 0.0)
            {
                gestureRate = m_gestureRatePending;
            }
            gesture->setAttribute("rate", gestureRate);
        }

        // The four stored pairs (3.4) are program data the host has no id for, like the matrix
        // and the gesture: one element, one child per slot that holds a pair, and none when all
        // four are empty, so a project that never stored one keeps the size it had. A value is
        // written as the double its float widens to, which reads back as the same float.
        {
            const auto writeEnd = [](juce::XmlElement& slot, const char* tag,
                                     const EndSnapshot& end) {
                auto* const side = slot.createNewChildElement(tag);
                juce::String values;
                for (std::size_t i = 0; i < kProgramParameterCount; ++i)
                {
                    if (i > 0)
                    {
                        values << " ";
                    }
                    values << juce::String(static_cast<double>(end.classic[i]));
                }
                side->setAttribute("classic", values);
                values.clear();
                for (std::size_t i = 0; i < kModernParameterCount; ++i)
                {
                    if (i > 0)
                    {
                        values << " ";
                    }
                    values << juce::String(static_cast<double>(end.modern[i]));
                }
                side->setAttribute("modern", values);
                juce::String modules;
                for (std::size_t i = 0; i < MorphFX::kModuleCount; ++i)
                {
                    const auto module = static_cast<MorphFX::ModuleType>(i);
                    if (!end.modules.has(module))
                    {
                        continue;
                    }
                    if (modules.isNotEmpty())
                    {
                        modules << ",";
                    }
                    modules << MorphFX::moduleName(module);
                }
                side->setAttribute("modules", modules);
                for (std::uint32_t source = 0; source < MorphFX::kMatrixSourceCount;
                     ++source)
                {
                    for (std::uint32_t destination = 1;
                         destination <= MorphFX::kMatrixDestinationCount; ++destination)
                    {
                        const int weight = end.matrix.get(source, destination);
                        if (weight == 0)
                        {
                            continue;
                        }
                        auto* const cell = side->createNewChildElement("CELL");
                        cell->setAttribute("source", static_cast<int>(source));
                        cell->setAttribute("destination", static_cast<int>(destination));
                        cell->setAttribute("weight", weight);
                    }
                }
            };

            juce::XmlElement* stored = nullptr;
            for (int slot = 0; slot < kSnapshotCount; ++slot)
            {
                if (!hasSnapshot(slot))
                {
                    continue;
                }
                if (stored == nullptr)
                {
                    stored = xml->createNewChildElement("SNAPSHOTS");
                    stored->setAttribute("version", 1);
                }
                const PairSnapshot& pair = *m_snapshots[static_cast<std::size_t>(slot)];
                auto* const child = stored->createNewChildElement("SLOT");
                child->setAttribute("index", slot);
                child->setAttribute("position", static_cast<double>(pair.position));
                child->setAttribute("curve", static_cast<double>(pair.curve));
                child->setAttribute("family", static_cast<double>(pair.curveFamily));
                child->setAttribute("files", pair.fromFiles ? 1 : 0);
                writeEnd(*child, "SIDE_A", pair.a);
                writeEnd(*child, "SIDE_B", pair.b);
            }
        }

        // The Live page's assignable knob targets are neither host parameters nor program
        // values, so they sit in an element of their own. A project with every knob on None
        // writes nothing, so an untouched state keeps the size it had.
        {
            juce::XmlElement* knobs = nullptr;
            for (int slot = 0; slot < kLiveKnobCount; ++slot)
            {
                const juce::String& target = m_liveKnobTargets[static_cast<std::size_t>(slot)];
                if (target.isEmpty())
                {
                    continue;
                }
                if (knobs == nullptr)
                {
                    knobs = xml->createNewChildElement("LIVEKNOBS");
                    knobs->setAttribute("version", 1);
                }
                auto* const entry = knobs->createNewChildElement("KNOB");
                entry->setAttribute("index", slot);
                entry->setAttribute("parameter", target);
            }
        }

        copyXmlToBinary(*xml, destData);
    }
}

void PluginProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary(data, sizeInBytes);
    if (xml == nullptr)
    {
        return;
    }

    // A project carries a program index, not the two files a pair came from: the window names
    // the row the state restored. A document's name travels in the state below (3.1), and a
    // state without one ends the row.
    m_pairFromFiles = false;

    // A restored project is not a program change: the sound it names is there when the first
    // block runs, rather than gliding in from whatever was playing (3.2).
    m_programGlide.store(ProgramGlide::cancel, std::memory_order_relaxed);

    // A loaded project is a new starting point rather than an edit: the history that led to
    // the old pair is not this session's, and the compare slot held the old one (5.4).
    m_undoStack.clear();
    m_comparePair.reset();

    // A state written before a row was renamed - or by a build without names - reads as this
    // build's names, so the rows are cleared before the state's own are read.
    {
        const juce::ScopedLock lock(m_programNameLock);
        m_programNames.clear();
        for (int row = 0; row < getNumPrograms(); ++row)
        {
            m_programNames.add({});
        }
        if (auto* const names = xml->getChildByName("PROGRAMNAMES"))
        {
            if (names->getIntAttribute("version", 0) == 1)
            {
                for (auto* entry = names->getFirstChildElement(); entry != nullptr;
                     entry = entry->getNextElement())
                {
                    const int row = entry->getIntAttribute("index", -1);
                    const juce::String name = entry->getStringAttribute("name")
                                                  .trim()
                                                  .substring(0, kProgramNameLength);
                    if (entry->hasTagName("PROGRAM") &&
                        juce::isPositiveAndBelow(row, getNumPrograms()) && name.isNotEmpty())
                    {
                        m_programNames.set(row, name);
                    }
                }
            }
        }
    }
    m_listVersion.fetch_add(1, std::memory_order_relaxed);

    // The document that named a user row (3.1) is read after the rows: it is the one row the
    // state has that this build's list does not.
    setUserRowName(xml->getStringAttribute("userRow"));

    // The MIDI learn map (4.1): a state read starts with no bindings, so a project carries the
    // map it was saved with instead of adding to this instance's.
    for (int cc = 0; cc < kCcCount; ++cc)
    {
        m_ccSlot[cc].store(0, std::memory_order_relaxed);
        m_ccPendingValue[cc].store(-1, std::memory_order_relaxed);
    }
    for (int slot = 0; slot <= kLearnSlots; ++slot)
    {
        m_learnSlots[slot] = nullptr;
    }
    m_learnTarget.store(0, std::memory_order_relaxed);
    if (auto* const learned = xml->getChildByName("MIDILEARN"))
    {
        if (learned->getIntAttribute("version", 0) == 1)
        {
            for (auto* entry = learned->getFirstChildElement(); entry != nullptr;
                 entry = entry->getNextElement())
            {
                if (entry->hasTagName("CC"))
                {
                    bindCc(entry->getIntAttribute("cc", -1),
                           entry->getStringAttribute("parameter"), false);
                }
            }
        }
    }

    // The bank is lifted out of the tree below and starts as the unit ships, so a state
    // written before it existed - or by a version this build does not know - leaves every
    // slot holding its own preset instead of guessing at a layout it has never seen.
    fillRegistersFromPresetDump();
    clearRegisterPairing();
    m_importedEnd[0].store(false, std::memory_order_relaxed);
    m_importedEnd[1].store(false, std::memory_order_relaxed);
    if (auto* registers = xml->getChildByName("REGISTERS"))
    {
        if (registers->getIntAttribute("version", 0) == 1)
        {
            const auto readPairing = [registers](const char* attribute) {
                const int index = registers->getIntAttribute(attribute, -1);
                return juce::isPositiveAndBelow(index, static_cast<int>(kNumRegisters))
                           ? index
                           : -1;
            };
            m_registerForSide[0].store(readPairing("a"), std::memory_order_relaxed);
            m_registerForSide[1].store(readPairing("b"), std::memory_order_relaxed);

            for (int childIndex = 0; childIndex < registers->getNumChildElements(); ++childIndex)
            {
                auto* child = registers->getChildElement(childIndex);
                const int index = child != nullptr && child->hasTagName("REGISTER")
                                      ? child->getIntAttribute("index", -1)
                                      : -1;
                if (!juce::isPositiveAndBelow(index, static_cast<int>(kNumRegisters)))
                {
                    continue;
                }

                Register& slot = m_registers[static_cast<std::size_t>(index)];
                for (std::size_t i = 0; i < kProgramParameterCount; ++i)
                {
                    // The value the slot ships with is the fallback, so a missing attribute
                    // reads as that rather than as zero.
                    slot[i] = static_cast<float>(child->getDoubleAttribute(
                        "p" + juce::String(static_cast<int>(i)),
                        static_cast<double>(slot[i])));
                }

                // A row written before the rate existed says nothing, and then the slot has
                // no rate: that build did not apply one, so defaulting to the shipped seed
                // would credit the slot with a number its user never played.
                slot[kRegisterRateIndex] =
                    static_cast<float>(child->getIntAttribute("morphRate", 0));

                // A row is the user's slot, whatever it holds: this is what keeps a slot
                // stored back unchanged from reading as provisional again after a reload.
                m_registerStored[static_cast<std::size_t>(index)] = true;
            }
        }

        xml->removeChildElement(registers, true);
    }

    // The matrix travels beside the parameters for the same reason: it is program data the host
    // has no id for. One element, one child per side, one element per cell that exists - an
    // untouched project writes none, so its state stays the size it was.
    m_matrixA = {};
    m_matrixB = {};
    if (auto* matrix = xml->getChildByName("MATRIX"))
    {
        if (matrix->getIntAttribute("version", 0) == 1)
        {
            for (int sideIndex = 0; sideIndex < 2; ++sideIndex)
            {
                auto* side = matrix->getChildByName(sideIndex == 0 ? "SIDE_A" : "SIDE_B");
                if (side == nullptr)
                {
                    continue;
                }
                MorphFX::MatrixGrid& grid = sideIndex == 0 ? m_matrixA : m_matrixB;
                for (int cellIndex = 0; cellIndex < side->getNumChildElements(); ++cellIndex)
                {
                    auto* cell = side->getChildElement(cellIndex);
                    if (cell == nullptr || !cell->hasTagName("CELL"))
                    {
                        continue;
                    }
                    const int source = cell->getIntAttribute("source", -1);
                    const int destination = cell->getIntAttribute("destination", -1);
                    const int weight = cell->getIntAttribute("weight", 0);
                    grid.set(static_cast<std::uint32_t>(source),
                             static_cast<std::uint32_t>(destination), weight);
                }
            }
        }
        xml->removeChildElement(matrix, true);
    }
    pushMatrixIntoConfigurations();

    // The module sets travel beside the parameters (S12a). A state written by a build without
    // them, or one naming a module this build does not know, reads as the full set - which is
    // the engine that state played.
    m_morph.setTopologyA(MorphFX::GraphTopology::full());
    m_morph.setTopologyB(MorphFX::GraphTopology::full());
    if (auto* modules = xml->getChildByName("MODULES"))
    {
        if (modules->getIntAttribute("version", 0) == 1)
        {
                        const auto readSet = [modules](const char* attribute) {
                MorphFX::GraphTopology topology;
                bool known = true;
                const juce::String names = modules->getStringAttribute(attribute);
                for (const auto& name : juce::StringArray::fromTokens(names, ",", ""))
                {
                    MorphFX::ModuleType module{};
                    if (!MorphFX::moduleTypeFromName(name.trim().toStdString(), module))
                    {
                        // A name this build does not have: the project's set cannot be
                        // reproduced, so it reads as the full set rather than as a graph with
                        // the module quietly missing.
                        known = false;
                        break;
                    }
                    topology.add(module);
                }
                return known &&
                               MorphFX::validateTopology(topology) == MorphFX::GraphError::None
                           ? topology
                           : MorphFX::GraphTopology::full();
            };
            m_morph.setTopologyA(readSet("a"));
            m_morph.setTopologyB(readSet("b"));
        }
        xml->removeChildElement(modules, true);
    }

    // The four stored pairs (3.4): a state read empties the slots first, so a project carries
    // the pairs it was saved with rather than adding to this instance's, and a project that
    // stored none opens with four empty slots. A slot this reader cannot reproduce is left
    // empty rather than half written.
    for (auto& slot : m_snapshots)
    {
        slot.reset();
    }
    if (auto* const snapshots = xml->getChildByName("SNAPSHOTS"))
    {
        if (snapshots->getIntAttribute("version", 0) == 1)
        {
            const auto readValues = [](const juce::String& text, float* values,
                                       std::size_t count) {
                const juce::StringArray parts = juce::StringArray::fromTokens(text, " ", "");
                if (parts.size() != static_cast<int>(count))
                {
                    return false;
                }
                for (std::size_t i = 0; i < count; ++i)
                {
                    values[i] =
                        static_cast<float>(parts[static_cast<int>(i)].getDoubleValue());
                }
                return true;
            };
            const auto readEnd = [&readValues](const juce::XmlElement* side,
                                               EndSnapshot& end) {
                if (side == nullptr ||
                    !readValues(side->getStringAttribute("classic"), end.classic.data(),
                                kProgramParameterCount) ||
                    !readValues(side->getStringAttribute("modern"), end.modern.data(),
                                kModernParameterCount))
                {
                    return false;
                }
                MorphFX::GraphTopology topology;
                for (const auto& name : juce::StringArray::fromTokens(
                         side->getStringAttribute("modules"), ",", ""))
                {
                    MorphFX::ModuleType module{};
                    if (!MorphFX::moduleTypeFromName(name.trim().toStdString(), module))
                    {
                        return false;
                    }
                    topology.add(module);
                }
                if (MorphFX::validateTopology(topology) != MorphFX::GraphError::None)
                {
                    return false;
                }
                end.modules = topology;
                for (int i = 0; i < side->getNumChildElements(); ++i)
                {
                    auto* const cell = side->getChildElement(i);
                    if (cell == nullptr || !cell->hasTagName("CELL"))
                    {
                        continue;
                    }
                    const int source = cell->getIntAttribute("source", -1);
                    const int destination = cell->getIntAttribute("destination", -1);
                    if (source < 0 ||
                        source >= static_cast<int>(MorphFX::kMatrixSourceCount) ||
                        destination < 1 ||
                        destination > static_cast<int>(MorphFX::kMatrixDestinationCount))
                    {
                        return false;
                    }
                    end.matrix.set(static_cast<std::uint32_t>(source),
                                   static_cast<std::uint32_t>(destination),
                                   cell->getIntAttribute("weight", 0));
                }
                return true;
            };
            for (auto* child = snapshots->getFirstChildElement(); child != nullptr;
                 child = child->getNextElement())
            {
                const int index = child->getIntAttribute("index", -1);
                if (!child->hasTagName("SLOT") || index < 0 || index >= kSnapshotCount)
                {
                    continue;
                }
                PairSnapshot pair;
                if (!readEnd(child->getChildByName("SIDE_A"), pair.a) ||
                    !readEnd(child->getChildByName("SIDE_B"), pair.b))
                {
                    continue;
                }
                pair.position = static_cast<float>(child->getDoubleAttribute("position", 0.0));
                pair.curve = static_cast<float>(child->getDoubleAttribute("curve", 0.0));
                pair.curveFamily =
                    static_cast<float>(child->getDoubleAttribute("family", 0.0));
                pair.fromFiles = child->getIntAttribute("files", 0) != 0;
                m_snapshots[static_cast<std::size_t>(index)] = pair;
            }
        }
        xml->removeChildElement(snapshots, true);
    }

    // The gesture (4.4) travels beside the program data for the same reason the matrix does:
    // it is a buffer the host has no id for. A state that names none clears the one this
    // instance holds, so a project reopens with the sweep it saved or with none.
    m_morph.setGesture(0, 0.0, nullptr, nullptr);
    m_gestureRatePending = 0.0;
    if (auto* gesture = xml->getChildByName("GESTURE"))
    {
        if (gesture->getIntAttribute("version", 0) == 1)
        {
            const int count = gesture->getIntAttribute("count", 0);
            double span = gesture->getDoubleAttribute("span", 0.0);
            const double rate = gesture->getDoubleAttribute("rate", 0.0);
            const juce::StringArray positions = juce::StringArray::fromTokens(
                gesture->getStringAttribute("positions"), " ", "");
            const juce::StringArray offsets =
                juce::StringArray::fromTokens(gesture->getStringAttribute("offsets"), " ", "");
            const int limit = MorphFX::MorphController::kGesturePointCount;
            if (count >= 2 && count <= limit && positions.size() >= count &&
                offsets.size() >= count)
            {
                // A span is in the saved instance's samples. When a device is already prepared
                // the active graph's rate scales it now; before prepare the saved rate is kept
                // and prepareToPlay() scales the span once the real rate is known.
                const bool prepared = m_engine.isPrepared() || m_graphs.isPrepared();
                const double openedAt = prepared
                                            ? static_cast<double>(renderEngine().getSampleRate())
                                            : 0.0;
                double scale = 1.0;
                if (rate > 0.0)
                {
                    if (openedAt > 0.0)
                    {
                        scale = openedAt / rate;
                    }
                    else
                    {
                        m_gestureRatePending = rate;
                    }
                }
                std::array<float, MorphFX::MorphController::kGesturePointCount> points{};
                std::array<double, MorphFX::MorphController::kGesturePointCount> times{};
                double last = 0.0;
                for (int i = 0; i < count; ++i)
                {
                    points[static_cast<std::size_t>(i)] = positions[i].getFloatValue();
                    // A list that is not ascending cannot be interpolated between its own
                    // points, so the read holds each offset at the one before it.
                    last = std::max(last, offsets[i].getDoubleValue());
                    times[static_cast<std::size_t>(i)] = last * scale;
                }
                // The span covers the last point, so a replay reaches the position the capture
                // ended on rather than stopping before it.
                span = std::max(span, last) * scale;
                m_morph.setGesture(count, span, points.data(), times.data());
            }
        }
        xml->removeChildElement(gesture, true);
    }

    // The Live page's knob targets (18.1): a state read clears them first, so a project
    // carries the assignments it was saved with rather than adding to this instance's, and a
    // project that saved none opens with four knobs on None. An id with no parameter behind it
    // is dropped to None once the tree is in place.
    std::array<juce::String, static_cast<std::size_t>(kLiveKnobCount)> loadedLiveKnobs{};
    if (auto* const liveKnobs = xml->getChildByName("LIVEKNOBS"))
    {
        if (liveKnobs->getIntAttribute("version", 0) == 1)
        {
            for (auto* entry = liveKnobs->getFirstChildElement(); entry != nullptr;
                 entry = entry->getNextElement())
            {
                const int slot = entry->getIntAttribute("index", -1);
                if (entry->hasTagName("KNOB") &&
                    juce::isPositiveAndBelow(slot, kLiveKnobCount))
                {
                    loadedLiveKnobs[static_cast<std::size_t>(slot)] =
                        entry->getStringAttribute("parameter");
                }
            }
        }
        xml->removeChildElement(liveKnobs, true);
    }

    // A state written by the removed saved-pair bank still carries a USERPROGRAMS child.
    // The tree below is the APVTS's own, and a child it does not know would be carried
    // through every copyState() from then on, so it is lifted out and dropped: the rows
    // named a shape this build does not have, and the parameters are the patch.
    if (auto* programs = xml->getChildByName("USERPROGRAMS"))
    {
        xml->removeChildElement(programs, true);
    }

    const juce::ValueTree state = juce::ValueTree::fromXml(*xml);
    if (!state.isValid())
    {
        return;
    }

    // The restored parameters are the only record, so the configurations are derived
    // from them rather than read from anywhere else.
    m_state.replaceState(state);
    publishConfigurationsFromParameters();
    for (int slot = 0; slot < kLiveKnobCount; ++slot)
    {
        const juce::String& target = loadedLiveKnobs[static_cast<std::size_t>(slot)];
        m_liveKnobTargets[static_cast<std::size_t>(slot)] =
            isLiveKnobTarget(target) ? target : juce::String();
    }

    // The index travels with the state, and is the only way to name it exactly: ten of the
    // eighteen programs store the same all-default values, so comparing the parameters
    // would report the first program holding them rather than the one that was loaded. A
    // state written before the index existed leaves the index as it is.
    const int savedProgram = xml->getIntAttribute("currentProgram", -1);
    if (juce::isPositiveAndBelow(savedProgram, getNumPrograms()))
    {
        m_currentProgram.store(savedProgram, std::memory_order_relaxed);
    }

    // A state that predates the flag says nothing, and then the pair is the saved program's.
    m_importedEnd[0].store(xml->getBoolAttribute("importedA", false),
                           std::memory_order_relaxed);
    m_importedEnd[1].store(xml->getBoolAttribute("importedB", false),
                           std::memory_order_relaxed);

    // The tempo the restored delays were resolved at, so the next change compares against the
    // answer those values came from rather than against this instance's default. A state that
    // predates the attribute reads as 0: the first tempo change then rewrites every divided
    // line, which is what that build did on every change anyway. A state that predates the tap
    // carries no value for it, so the host's copy is written with the tempo: without that the
    // first block would read this instance's default as a tap and lose the baseline.
    recordTempoInForce(xml->getDoubleAttribute("resolvedBpm", 0.0));

    if (!m_engine.isPrepared() && !m_graphs.isPrepared())
    {
        // No block is running: publish the restored state directly. A prepared engine adopts
        // the published configurations and gesture at the start of its next block, so the
        // message thread never writes the controller's running state.
        m_morph.apply(renderEngine());
    }
}

// Entry point every JUCE plugin wrapper (VST3 and Standalone) links against.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new PluginProcessor();
}
