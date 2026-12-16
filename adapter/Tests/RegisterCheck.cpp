// Constructs the adapter's processor directly and checks the user bank: 32 single-effect
// slots, the free A/B pairing, storing one end's effect into a slot, the editor's chooser and
// store, and every path of the versioned state element - absent, unknown version, truncated.
//
// The bank has no host-facing read, so a slot's contents are read the way a user reaches
// them: select the slot into an end and look at the parameters. That also means the check
// fails if a slot is written but the selection cannot play it. The slots ship holding the 32
// presets, filled only where a source states a value; every slot is compared with the effect
// it ships with, so a row transcribed into the preset sheet cannot invalidate the check.
//
// The last reading is the audio: every slot is also played at both ends, because a slot whose
// values read back correctly and whose effect renders silence passes every comparison above.

#include "CheckSupport.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

namespace {

constexpr float kSlapbackDelayMs = 120.0f;
constexpr float kSlapbackDelayBMs = 160.0f;
constexpr float kSlapbackBEndDelayMs = 180.0f;

bool sameValue(float a, float b)
{
    return std::abs(a - b) < 1.0e-4f;
}

float parameterValue(PluginProcessor& processor, MorphFX::ParameterId id, char side)
{
    return processor.getValueTreeState()
        .getRawParameterValue(PluginProcessor::programParameterId(id, side))
        ->load();
}

/// A parameter that is not one side's: the morph timing the adapter owns.
float globalValue(PluginProcessor& processor, MorphFX::ParameterId id)
{
    return processor.getValueTreeState()
        .getRawParameterValue(PluginProcessor::parameterId(id))
        ->load();
}

void setGlobal(PluginProcessor& processor, MorphFX::ParameterId id, float value)
{
    if (auto* parameter =
            processor.getValueTreeState().getParameter(PluginProcessor::parameterId(id)))
    {
        parameter->setValueNotifyingHost(MorphFX::normaliseParameter(id, value));
    }
}

/// One end's parameter, for the values a host writes on a side rather than globally.
void setSide(PluginProcessor& processor, MorphFX::ParameterId id, char side, float value)
{
    if (auto* parameter = processor.getValueTreeState().getParameter(
            PluginProcessor::programParameterId(id, side)))
    {
        parameter->setValueNotifyingHost(MorphFX::normaliseParameter(id, value));
    }
}

/// A timing is written and read through a 1-30000 ms parameter, where one float step is a
/// hundredth of a millisecond; the curve is a 0-1 control at float width.
bool near(float value, float expected, float tolerance)
{
    return std::abs(value - expected) <= tolerance;
}

/// Compare a slot's value with the effect it ships with, at the resolution of the parameter
/// that carries it: a selection writes through a parameter, so it snaps to the parameter's
/// step, and a logarithmic one loses a relative float step on the way out - the cutoff at
/// 480.82 Hz reads back 9e-5 low, which an absolute 1e-6 would call a different value. The
/// tolerance is that relative step plus the interval, far tighter than any wrong value and
/// looser than the round trip.
bool sameSlotValue(PluginProcessor& processor,
                   std::size_t index,
                   float played,
                   float shipped,
                   char side)
{
    auto* const parameter = processor.getValueTreeState().getParameter(
        PluginProcessor::programParameterId(PluginProcessor::kProgramParameters[index], side));
    const float interval =
        parameter != nullptr ? parameter->getNormalisableRange().interval : 0.0f;
    const float magnitude = std::abs(shipped) > 1.0f ? std::abs(shipped) : 1.0f;
    const float tolerance =
        (interval > 0.0f ? 0.5f * interval : 0.0f) + 1.0e-6f * magnitude;
    return std::abs(played - shipped) <= tolerance;
}

void readSide(PluginProcessor& processor, char side, PluginProcessor::Register& values)
{
    for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
    {
        values[i] = parameterValue(processor, PluginProcessor::kProgramParameters[i], side);
    }
}

/// The slot as a user reaches it: select it into that end, then read the parameters back.
PluginProcessor::Register slotAsPlayed(PluginProcessor& processor, char side, int slot)
{
    (void) processor.selectRegister(side, slot);
    PluginProcessor::Register values{};
    readSide(processor, side, values);
    return values;
}

/// The read-back of a slot's MORPH A/B cell. A rate has no parameter of its own, so the read
/// is the pair's timing: select the slot as one end and a slot of known rate as the other, and
/// compare the duration and curve with D6's law for the two panel values. The timing is set to
/// a value no pair produces first, so a slot whose rate is 0 - one whose selection writes no
/// timing - cannot read back as the expected pair.
bool rateReadsBack(PluginProcessor& processor, int slot, int partnerSlot, int panelValue,
                   int partnerValue)
{
    processor.setCurrentProgram(0);
    setGlobal(processor, MorphFX::ParameterId::MorphDurationMs, 1234.0f);
    setGlobal(processor, MorphFX::ParameterId::MorphCurve, 0.37f);
    if (!processor.selectRegister('a', slot) || !processor.selectRegister('b', partnerSlot))
    {
        return false;
    }

    const PluginProcessor::MorphTiming expected =
        PluginProcessor::morphTiming(panelValue, partnerValue);
    return near(globalValue(processor, MorphFX::ParameterId::MorphDurationMs),
                expected.durationMs, 0.01f) &&
           near(globalValue(processor, MorphFX::ParameterId::MorphCurve), expected.curve,
                1.0e-5f);
}

/// The state as XML, so a path can be built that this build's writer never produces.
std::unique_ptr<juce::XmlElement> stateXml(PluginProcessor& processor)
{
    juce::MemoryBlock state;
    processor.getStateInformation(state);
    return juce::AudioProcessor::getXmlFromBinary(state.getData(),
                                                  static_cast<int>(state.getSize()));
}

void loadXml(PluginProcessor& processor, const juce::XmlElement& xml)
{
    juce::MemoryBlock state;
    juce::AudioProcessor::copyXmlToBinary(xml, state);
    processor.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
}

/// Rows in the state's REGISTERS element, or -1 when the state has none.
int bankRows(const juce::MemoryBlock& state)
{
    const std::unique_ptr<juce::XmlElement> xml = juce::AudioProcessor::getXmlFromBinary(
        state.getData(), static_cast<int>(state.getSize()));
    const juce::XmlElement* registers =
        xml != nullptr ? xml->getChildByName("REGISTERS") : nullptr;
    return registers != nullptr ? registers->getNumChildElements() : -1;
}

/// One value a source states, pinned the way a user reaches it: play the slot, read the
/// parameter. Every cell transcribed into kPresetDump needs an entry here - a comparison
/// against shippedRegister() agrees with the fill whatever the fill does, so it cannot stand
/// in for this.
struct TranscribedValue
{
    int slot;
    PluginProcessor::PresetControl control;
    MorphFX::ParameterId parameter;
    float expected;
};

constexpr TranscribedValue kTranscribedValues[]{
    // 1A Reflexion: MIX reads 1 of 64 (owner's reading, 27 November 2026; unit and firmware
    // not recorded); 1 = dry and 64 = wet, linear, so (1 - 1) / 63 = 0. The handoff's seed for
    // the same cell is 40, so the slot must play 0 rather than 39/63.
    {0, PluginProcessor::PresetControl::Mix, MorphFX::ParameterId::Mix, 0.0f},
    // 1A Reflexion: ECHO 1 reads 32 (owner's reading, 27 November 2026; unit and firmware not
    // recorded). The value is a division of the tap, so at the 65 bpm the build starts with it
    // is (60000 / 65) / 32 = 28.846 ms - a reading the bank can only carry with a tempo.
    {0, PluginProcessor::PresetControl::Echo1, MorphFX::ParameterId::DelayTimeAMs,
     60'000.0f / 65.0f / 32.0f},
    // 10B Choir: the manual quotes MIX as 17 of 64; (17 - 1) / 63 = 16/63.
    {25, PluginProcessor::PresetControl::Mix, MorphFX::ParameterId::Mix, 16.0f / 63.0f},
};

/// One MORPH A/B reading. The rate has no parameter to read back through, so the entry names
/// the known-rate slot the pin is paired with as well as the value: the read-back is that
/// pair's duration and curve. The slot under test is selected as end A and `partnerSlot` as
/// end B, so the expected pair is `panelValue` and `partnerValue` in that order.
struct TranscribedRate
{
    int slot;
    int panelValue;
    int partnerSlot;
    int partnerValue;
};

/// Empty because no MORPH A/B reading has been taken. A filled rate cell needs an entry here,
/// exactly as a filled program cell needs one in kTranscribedValues above; the coverage rule
/// below refuses the column until the reading is recorded and its pair read-back passes.
constexpr std::array<TranscribedRate, 0> kTranscribedRates{};

std::size_t parameterSlot(MorphFX::ParameterId id)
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

} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;

    int failures = 0;
    bool bankAudible = false;
    const auto check = [&failures](bool condition, const juce::String& what) {
        std::printf("[%s] %s\n", condition ? "PASS" : "FAIL", what.toRawUTF8());
        if (!condition)
        {
            ++failures;
        }
    };

    PluginProcessor processor;
    check(processor.getRegisterForSide('a') == -1 &&
              processor.getRegisterForSide('b') == -1,
          "a new instance is paired to no register");

    processor.setCurrentProgram(0);

    // A bank nobody has stored into writes the pairing and no slot values: the loader starts
    // every slot from the same dump, so writing them would only repeat what the presets
    // already say. The presets are factory content, not user data, so a project that stored
    // nothing carries no rows however many slots the dump fills.
    juce::MemoryBlock freshState;
    processor.getStateInformation(freshState);
    check(bankRows(freshState) == 0, "a bank nobody has stored into saves no rows");

    // The bank ships with the presets: every slot has to play the effect the dump builds for
    // it, whatever the sheet holds today. The comparison is against the same function the
    // fill uses rather than a neutral effect, so transcribing a row cannot make the check
    // wrong about the slots it did not touch.
    int slotMismatches = 0;
    for (int slot = 0; slot < static_cast<int>(PluginProcessor::kNumRegisters); ++slot)
    {
        const PluginProcessor::Register played = slotAsPlayed(processor, 'b', slot);
        // At the 65 bpm the build starts with, which is the tempo this instance plays.
        const PluginProcessor::Register shipped =
            PluginProcessor::shippedRegister(static_cast<std::size_t>(slot), 65.0);
        for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
        {
            if (!sameSlotValue(processor, i, played[i], shipped[i], 'b'))
            {
                ++slotMismatches;
            }
        }
    }
    check(slotMismatches == 0, "every slot plays the effect it ships with");

    // The bank as it ships, pinned. The comparison above is against the function that fills the
    // slots, so it proves the transfer and not the numbers: a sheet edit moves the fill and the
    // expectation together and stays green. Every slot's seventeen values are therefore
    // committed and compared, as the program rows and the parameter ids are. Compared, never
    // regenerated - a mismatch names the slot and the parameter.
    bool bankPinned = false;
    {
        const juce::File golden{MORPHFX_BANK_VALUES_FILE};
        std::vector<juce::StringArray> rows;
        juce::String goldenError;
        if (!golden.existsAsFile())
        {
            goldenError = "no golden bank list at " + golden.getFullPathName();
        }
        else
        {
            for (const auto& line : juce::StringArray::fromLines(golden.loadFileAsString()))
            {
                const juce::String trimmed = line.trim();
                if (trimmed.isEmpty() || trimmed.startsWithChar('#'))
                {
                    continue;
                }
                juce::StringArray fields;
                fields.addTokens(trimmed, " ", "");
                rows.push_back(fields);
            }
        }

        constexpr int kSlots = static_cast<int>(PluginProcessor::kNumRegisters);
        constexpr int kValuesPerSlot =
            static_cast<int>(PluginProcessor::kProgramParameterCount);
        // Which slot each line accounts for, so a repeated line cannot stand in for a missing
        // one: the count alone would still total 544 comparisons.
        std::vector<bool> covered(static_cast<std::size_t>(kSlots), false);
        int mismatched = 0;
        juce::String mismatchText;
        if (goldenError.isNotEmpty())
        {
            ++mismatched;
            mismatchText << " " << goldenError;
        }
        for (const juce::StringArray& fields : rows)
        {
            const int slot = fields[0].getIntValue();
            if (fields.size() != kValuesPerSlot + 1 || slot < 0 || slot >= kSlots)
            {
                ++mismatched;
                mismatchText << " " << fields[0] << " is not a slot with " << kValuesPerSlot
                             << " values";
                continue;
            }
            if (covered[static_cast<std::size_t>(slot)])
            {
                ++mismatched;
                mismatchText << " slot " << slot + 1 << " is repeated";
                continue;
            }
            covered[static_cast<std::size_t>(slot)] = true;

            const PluginProcessor::Register played = slotAsPlayed(processor, 'a', slot);
            for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
            {
                const juce::String& cell = fields[static_cast<int>(i) + 1];
                if (sameSlotValue(processor, i, played[i],
                                  static_cast<float>(cell.getDoubleValue()), 'a'))
                {
                    continue;
                }
                ++mismatched;
                if (mismatched <= 3)
                {
                    mismatchText << " slot " << slot + 1 << " "
                                 << PluginProcessor::parameterName(
                                        PluginProcessor::kProgramParameters[i])
                                 << " golden " << cell << " plays "
                                 << juce::String(played[i], 6);
                }
            }
        }

        int missing = 0;
        juce::String missingText;
        for (int slot = 0; slot < kSlots; ++slot)
        {
            if (covered[static_cast<std::size_t>(slot)])
            {
                continue;
            }
            ++missing;
            if (missing <= 3)
            {
                missingText << (missing > 1 ? ", " : "") << slot + 1;
            }
        }
        const juce::String missingDetail =
            missingText.isEmpty() ? "" : " (" + missingText + ")";
        const juce::String mismatchDetail =
            mismatchText.isEmpty() ? "" : " -" + mismatchText;
        std::printf("bank values: %d slots, %d missing%s, %d mismatched%s\n", kSlots, missing,
                    missingDetail.toRawUTF8(), mismatched, mismatchDetail.toRawUTF8());
        bankPinned = missing == 0 && mismatched == 0;
    }
    check(bankPinned, "the thirty-two slots hold the values the bank list commits");

    // The seeds fill the cells no reading covers, through the same linear transfers, so a slot
    // plays a whole preset rather than four empty controls. 1A's MIX is the exception: the
    // reading is 1, so the slot plays 0 (fully dry) where the seed would have been 39/63.
    (void) processor.selectRegister('b', 0);
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::Mix, 'b'), 0.0f) &&
              sameValue(parameterValue(processor, MorphFX::ParameterId::ModFxLevel, 'b'),
                        41.0f / 63.0f) &&
              sameValue(parameterValue(processor, MorphFX::ParameterId::EchoFxLevel, 'b'),
                        17.0f / 63.0f) &&
              sameValue(parameterValue(processor, MorphFX::ParameterId::Envelope, 'b'),
                        31.0f / 63.0f),
          "slot 1 plays its reading for MIX and the handoff's seeds for the rest");

    // A RATE seed is a panel value the slot can pass through the law, so 1A's seeded 18 and
    // 22 play as 0.644947 Hz and 1 Hz rather than the neutral rate.
    check(near(parameterValue(processor, MorphFX::ParameterId::LfoFrequencyHz, 'b'), 0.644947f,
               1.0e-5f) &&
              near(parameterValue(processor, MorphFX::ParameterId::Lfo2FrequencyHz, 'b'), 1.0f,
                   1.0e-5f),
          "a slot plays its preset's RATE 1 and RATE 2 through the geometric law");

    // The feedback seeds reach the slot as a pair. 1B ships FEEDBACK 1 = 20 and FEEDBACK 2 = 6,
    // so g = 0.9 * 19/63 = 0.271429, m = 5/63, and both self gains hold g * (1 - m) = 0.249887
    // with 0.021542 across the feed. 1B's two panel values differ, so a fill that read the
    // columns the other way round would fail here.
    (void) processor.selectRegister('b', 16);
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::FeedbackA, 'b'),
                    0.249886621f) &&
              sameValue(parameterValue(processor, MorphFX::ParameterId::FeedbackB, 'b'),
                        0.249886621f) &&
              sameValue(parameterValue(processor, MorphFX::ParameterId::CrossFeedback, 'b'),
                        0.021541950f),
          "a slot plays its preset's FEEDBACK 1 and FEEDBACK 2 as the three gains D4 names");

    // A DEPTH seed passes the law the same way: 1B ships DEPTH 1 = 22 and DEPTH 2 = 32, so the
    // slot plays 2.714418 ms and 13.073138 ms. The two values differ, so a fill that sent both
    // columns to one depth parameter, or swapped them, fails here rather than sounding wrong.
    check(near(parameterValue(processor, MorphFX::ParameterId::LfoDepthMs, 'b'), 2.714418f,
               1.0e-5f) &&
              near(parameterValue(processor, MorphFX::ParameterId::Lfo2DepthMs, 'b'),
                   13.073138f, 1.0e-5f),
          "a slot plays its preset's DEPTH 1 and DEPTH 2 through the geometric law");

    // RESONANCE is a role, not a transfer (D3): the three sides whose source describes a filter
    // play one of their cells as the cutoff, over the cutoff parameter's own 20 Hz-20 kHz.
    // Shadow B (slot 28) uses RESONANCE 2 = 28, Cycloid A and B (13, 29) use RESONANCE 1 = 28, so
    // all three play 386.139546 Hz. Each side's other cell holds 24 or 30, which would play
    // 249.04 or 480.82 - and is not played at all.
    {
        PluginProcessor roles;
        check(near(PluginProcessor::resonanceCutoffHz(1), 20.0f, 1.0e-4f) &&
                  near(PluginProcessor::resonanceCutoffHz(22), 200.0f, 1.0e-4f) &&
                  near(PluginProcessor::resonanceCutoffHz(43), 2000.0f, 1.0e-3f) &&
                  near(PluginProcessor::resonanceCutoffHz(64), 20000.0f, 1.0e-2f),
              "a RESONANCE cell plays the cutoff's own 20 Hz-20 kHz geometrically");

        const auto cutoffOf = [&roles](int slot) {
            (void) roles.selectRegister('b', slot);
            return parameterValue(roles, MorphFX::ParameterId::FilterCutoffHz, 'b');
        };
        const float shadowB = cutoffOf(28);
        const float cycloidA = cutoffOf(13);
        const float cycloidB = cutoffOf(29);
        check(near(shadowB, 386.139546f, 1.0e-3f) && near(cycloidA, 386.139546f, 1.0e-3f) &&
                  near(cycloidB, 386.139546f, 1.0e-3f),
              "the three sides the source gives a filter play their RESONANCE as its cutoff");

        // Every other slot's cutoff stays at the parameter's own default, which is the sweep
        // that says no role sits anywhere else: a side with a seeded 24 or 30 would move it.
        int movedSlots = 0;
        for (int slot = 0; slot < static_cast<int>(PluginProcessor::kNumRegisters); ++slot)
        {
            movedSlots += near(cutoffOf(slot), 1000.0f, 1.0e-2f) ? 0 : 1;
        }
        check(movedSlots == 3,
              "only the three sides whose source describes a filter move the cutoff");
    }

    // The same precedence on the manual's quote: 10B MIX is 17 where the handoff's is 42, so
    // the slot must play 16/63 while the rest of its row stays seeded. Its ECHO FX LVL is 48
    // since the sheet repair (it was 16), the value the patch of its own A end needed, so the
    // seeded reading here is 47/63 rather than 15/63.
    (void) processor.selectRegister('b', 25);
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::Mix, 'b'), 16.0f / 63.0f) &&
              sameValue(parameterValue(processor, MorphFX::ParameterId::ModFxLevel, 'b'),
                        49.0f / 63.0f) &&
              sameValue(parameterValue(processor, MorphFX::ParameterId::EchoFxLevel, 'b'),
                        47.0f / 63.0f) &&
              sameValue(parameterValue(processor, MorphFX::ParameterId::Envelope, 'b'),
                        55.0f / 63.0f),
          "a reading wins over the seed of the same cell (10B MIX 17, not 42)");

    // The other half of the seed rule: an echo cell is a division of the tap, and only a
    // reading names one. 2A's handoff row carries ECHO 1 = 40, which the slot must not play:
    // the neutral delay stays, rather than (60000 / 65) / 40 = 23.08 ms that nobody read.
    (void) processor.selectRegister('b', 1);
    const float twoAEcho = parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'b');
    check(sameValue(twoAEcho, 0.0f) && !sameValue(twoAEcho, 60'000.0f / 65.0f / 40.0f),
          "a seed's echo value never reaches a slot (2A keeps 0 ms, not its seeded 40)");

    check(processor.registerIsProvisional(0) && processor.registerIsProvisional(25),
          "a slot still playing its shipped values is provisional");
    check(!processor.registerIsProvisional(PluginProcessor::kNumRegisters),
          "a slot outside the bank is not provisional");

    const std::size_t destinationSlot = parameterSlot(MorphFX::ParameterId::EnvelopeDestination);
    const std::size_t amountSlot = parameterSlot(MorphFX::ParameterId::EnvelopeAmount);
    const PluginProcessor::Register pairOneA = slotAsPlayed(processor, 'a', 0);
    check(destinationSlot < PluginProcessor::kProgramParameterCount &&
              sameValue(pairOneA[destinationSlot], 1.0f) &&
              sameValue(pairOneA[amountSlot], 1.0f),
          "slot 1 plays preset 1A with the envelope role the sources describe");
    // The linear transfers, at the three points that pin a straight line: 1 -> 0, 17 -> 16/63
    // and 64 -> 1. The echo columns are not linear - their panel value is a division of the
    // tap - and the controls that need a role binding have no transfer and say -1.
    const auto transferIsLinear = [](PluginProcessor::PresetControl control) {
        return sameValue(PluginProcessor::presetControlValue(control, 1, 65.0), 0.0f) &&
               sameValue(PluginProcessor::presetControlValue(control, 17, 65.0), 16.0f / 63.0f) &&
               sameValue(PluginProcessor::presetControlValue(control, 64, 65.0), 1.0f);
    };
    check(transferIsLinear(PluginProcessor::PresetControl::ModFxLevel),
          "MOD FX LVL turns panel 1-64 into 0-1, linearly");
    check(transferIsLinear(PluginProcessor::PresetControl::EchoFxLevel),
          "ECHO FX LVL turns panel 1-64 into 0-1, linearly");
    check(transferIsLinear(PluginProcessor::PresetControl::Envelope),
          "ENVELOPE turns panel 1-64 into 0-1, linearly");
    check(sameValue(PluginProcessor::presetControlValue(PluginProcessor::PresetControl::Echo1, 32,
                                                       65.0),
                    60'000.0f / 65.0f / 32.0f) &&
              sameValue(PluginProcessor::presetControlValue(
                            PluginProcessor::PresetControl::Echo2, 8, 120.0),
                        60'000.0f / 120.0f / 8.0f),
          "an echo reading resolves as a division of the tempo's tap");
    check(sameValue(PluginProcessor::presetControlValue(
                            PluginProcessor::PresetControl::Resonance1, 17, 65.0),
                        -1.0f) &&
              sameValue(PluginProcessor::presetControlValue(
                            PluginProcessor::PresetControl::Resonance2, 17, 65.0),
                        -1.0f),
          "the controls that need a role have no transfer yet");

    // RATE 1 and RATE 2 are ratio-like rather than linear in Hz: the panel's 1 is 0.1 Hz and
    // its 64 is 100 Hz, so a third of the way (22) is 1 Hz and two thirds (43) is 10. The
    // core's 20 Hz top is the panel's 50, so the last fifteen values clamp there.
    check(near(PluginProcessor::presetControlValue(PluginProcessor::PresetControl::Rate1, 1, 65.0),
               0.1f, 1.0e-6f) &&
              near(PluginProcessor::presetControlValue(PluginProcessor::PresetControl::Rate1,
                                                       22, 65.0),
                   1.0f, 1.0e-5f) &&
              near(PluginProcessor::presetControlValue(PluginProcessor::PresetControl::Rate1,
                                                       43, 65.0),
                   10.0f, 1.0e-4f) &&
              near(PluginProcessor::presetControlValue(PluginProcessor::PresetControl::Rate1,
                                                       49, 65.0),
                   19.306977f, 0.001f) &&
              near(PluginProcessor::presetControlValue(PluginProcessor::PresetControl::Rate1,
                                                       50, 65.0),
                   20.0f, 0.0f) &&
              near(PluginProcessor::presetControlValue(PluginProcessor::PresetControl::Rate2,
                                                       64, 65.0),
                   20.0f, 0.0f),
          "RATE 1 and RATE 2 span 0.1-100 Hz geometrically and clamp the panel above 49 at 20 Hz");

    // D10 keeps a depth in milliseconds: both ends are the parameter's own range and the span
    // is geometric, so 43 - two thirds of the way - is 73.68 rather than the 1333 a linear law
    // would give. 22 is left to the seed check below, which plays it through a slot.
    const auto depthMs = [](PluginProcessor::PresetControl control, int panelValue) {
        return PluginProcessor::presetControlValue(control, panelValue, 65.0);
    };
    check(near(depthMs(PluginProcessor::PresetControl::Depth1, 1), 0.1f, 1.0e-6f) &&
              near(depthMs(PluginProcessor::PresetControl::Depth1, 43), 73.68063f, 1.0e-4f) &&
              near(depthMs(PluginProcessor::PresetControl::Depth1, 64), 2000.0f, 1.0e-4f),
          "DEPTH 1 spans 0.1-2000 ms geometrically, the depth parameter's own range");

    // D9 keeps the 20 Hz top and requires the clamp to be flagged rather than silent. The flag
    // belongs to the slot, because the panel cannot name 20 Hz itself: 49 is 19.3 Hz and 50 is
    // already the clamp, so a slot playing the top is playing a clamped reading. No slot ships
    // above 49 - the highest seed rate is 33 - so a stored slot at the top is what shows it.
    {
        PluginProcessor unflagged;
        unflagged.setCurrentProgram(0);
        int flaggedSlots = 0;
        for (int slot = 0; slot < static_cast<int>(PluginProcessor::kNumRegisters); ++slot)
        {
            flaggedSlots += unflagged.registerRateIsClamped(static_cast<std::size_t>(slot)) ? 1 : 0;
        }
        check(flaggedSlots == 0 && !unflagged.registerRateIsClamped(PluginProcessor::kNumRegisters),
              "no slot ships with a rate the panel cannot reach, so none is flagged");

        PluginProcessor clamped;
        clamped.setCurrentProgram(1);
        const auto panelRate = [](PluginProcessor::PresetControl control, int panelValue) {
            return PluginProcessor::presetControlValue(control, panelValue, 65.0);
        };
        setSide(clamped, MorphFX::ParameterId::LfoFrequencyHz, 'a',
                panelRate(PluginProcessor::PresetControl::Rate1, 50));
        check(clamped.storeRegister('a', 4), "a slot whose rate the panel cannot reach stores");
        check(clamped.registerRateIsClamped(4) &&
                  clamped.describeRegister(4) == "120/160 ms (rate clamped at 20 Hz)",
              "a slot playing the clamped top says so in the chooser's summary");

        // LFO 2 clamps a slot too, and the flag stays with the slot it was stored into: the
        // end moves on to 19.3 Hz, and slot 4 is still playing the top it was stored with.
        setSide(clamped, MorphFX::ParameterId::LfoFrequencyHz, 'a',
                panelRate(PluginProcessor::PresetControl::Rate1, 49));
        setSide(clamped, MorphFX::ParameterId::Lfo2FrequencyHz, 'a',
                panelRate(PluginProcessor::PresetControl::Rate2, 64));
        check(clamped.storeRegister('a', 6) && clamped.registerRateIsClamped(6) &&
                  clamped.registerRateIsClamped(4),
              "either of a slot's two rates can clamp it, and storing another slot leaves the "
              "first flagged");

        // The panel's own 49 is the last value the law reaches, so it is not the clamp.
        setSide(clamped, MorphFX::ParameterId::Lfo2FrequencyHz, 'a',
                panelRate(PluginProcessor::PresetControl::Rate2, 49));
        check(clamped.storeRegister('a', 7) && !clamped.registerRateIsClamped(7),
              "the panel's 49 plays 19.3 Hz and is not flagged");
    }

    // FEEDBACK 1 and FEEDBACK 2 are a pair law (D4/D5), not two transfers: one value cannot
    // say where the loop gain goes, so the two together write three gains.
    {
        const PluginProcessor::FeedbackGains silent = PluginProcessor::feedbackGains(1, 64);
        const PluginProcessor::FeedbackGains allCross = PluginProcessor::feedbackGains(64, 64);
        const PluginProcessor::FeedbackGains allSelf = PluginProcessor::feedbackGains(32, 1);
        const PluginProcessor::FeedbackGains even = PluginProcessor::feedbackGains(32, 32);
        check(sameValue(silent.self, 0.0f) && sameValue(silent.cross, 0.0f),
              "FEEDBACK 1 at 1 is a single pass whatever FEEDBACK 2 asks for");
        check(sameValue(allCross.self, 0.0f) && near(allCross.cross, 0.9f, 1.0e-6f),
              "FEEDBACK 2 at 64 puts the whole loop gain into the cross-feed");
        check(near(allSelf.self, 0.9f * 31.0f / 63.0f, 1.0e-6f) &&
                  sameValue(allSelf.cross, 0.0f),
              "FEEDBACK 2 at 1 keeps the loop gain on the two lines' own feedback");
        // D4's arithmetic at the middle: g = 0.9 * 31/63 and m = 31/63, so the gain splits
        // 0.224943 / 0.217914 and the two halves sum back to g.
        check(near(even.self, 0.224943311f, 1.0e-6f) &&
                  near(even.cross, 0.217913832f, 1.0e-6f) &&
                  near(even.self + even.cross, 0.9f * 31.0f / 63.0f, 1.0e-6f),
              "32/32 splits the 0.442857 loop gain between self and cross feedback");
        check(sameValue(PluginProcessor::presetControlValue(
                            PluginProcessor::PresetControl::Feedback1, 32, 65.0),
                        -1.0f) &&
                  sameValue(PluginProcessor::presetControlValue(
                                PluginProcessor::PresetControl::Feedback2, 32, 65.0),
                            -1.0f),
              "the feedbacks have no single-value transfer: the pair law owns them");
    }

    // MORPH A/B is not a transfer to a program parameter; it is a panel value the source stores
    // with the effect, so it has a cell of its own in the slot. The law is still the pair's -
    // two rates become one duration and one curve - so a selection writes the timing only when
    // both ends are slots that carry a rate.
    check(sameValue(PluginProcessor::presetControlValue(PluginProcessor::PresetControl::MorphRate,
                                                       17, 65.0),
                    -1.0f),
          "MORPH A/B has no transfer: presetControlValue refuses the control");
    check(parameterSlot(MorphFX::ParameterId::MorphDurationMs) ==
                  PluginProcessor::kProgramParameterCount &&
              parameterSlot(MorphFX::ParameterId::MorphCurve) ==
                  PluginProcessor::kProgramParameterCount,
          "neither timing control is one of the slot's program values");

    {
        // The seed table gives every slot a rate; the first pair (1A, 1B) is 32 and 24. The
        // rate is the slot's own value, after the program parameters.
        const PluginProcessor::Register firstA = PluginProcessor::shippedRegister(0, 65.0);
        const PluginProcessor::Register firstB = PluginProcessor::shippedRegister(16, 65.0);
        check(sameValue(firstA[PluginProcessor::kRegisterRateIndex], 32.0f) &&
                  sameValue(firstB[PluginProcessor::kRegisterRateIndex], 24.0f),
              "a slot ships with its preset's morph rate in its own cell");

        // One end alone cannot state a pair's timing. After the second selection both rates are
        // known, and D6's values for 32 and 24 are written.
        PluginProcessor pair;
        pair.setCurrentProgram(0);
        const float untouched = globalValue(pair, MorphFX::ParameterId::MorphDurationMs);
        check(pair.selectRegister('a', 0) &&
                  sameValue(globalValue(pair, MorphFX::ParameterId::MorphDurationMs), untouched),
              "one selected end leaves the pair's timing alone");
        check(pair.selectRegister('b', 16) &&
                  near(globalValue(pair, MorphFX::ParameterId::MorphDurationMs),
                       1137.134220f, 0.01f) &&
                  near(globalValue(pair, MorphFX::ParameterId::MorphCurve), 0.665486423f,
                       1.0e-5f),
              "two selected slots with rates write the timing their two rates name");

        // The inverse is the store's read-back: a timing D6 produced returns the pair, and a
        // timing between rate steps - an imported document, a hand-set control - returns none.
        const PluginProcessor::MorphTiming derived =
            PluginProcessor::morphTiming(22, 32);
        const PluginProcessor::MorphRates rates =
            PluginProcessor::morphRates(derived.durationMs, derived.curve);
        const PluginProcessor::MorphRates offGrid = PluginProcessor::morphRates(800.0f, 0.5f);
        const PluginProcessor::MorphTiming clamped = PluginProcessor::morphTiming(1, 64);
        const PluginProcessor::MorphRates clampedRates =
            PluginProcessor::morphRates(clamped.durationMs, clamped.curve);
        check(rates.a == 22 && rates.b == 32,
              "a timing a rate pair produces inverts to that pair");
        check(offGrid.a == 0 && offGrid.b == 0 && clampedRates.a == 0 && clampedRates.b == 0,
              "a timing between rate steps, or clamped at the asymmetry window, has no rate");

        // Storing Pair 1's A end keeps its 22 (program index 2 is the row that carries the
        // rates; Slapback sets no timing): the slot, selected beside the 1B slot's 24, must
        // write the timing of 22 and 24 - not the 1334 ms the pair had before.
        PluginProcessor kept;
        kept.setCurrentProgram(2);
        check(kept.storeRegister('a', 5), "an end whose timing is a rate pair stores");
        check(kept.selectRegister('a', 5) && kept.selectRegister('b', 16) &&
                  near(globalValue(kept, MorphFX::ParameterId::MorphDurationMs),
                       1803.085722f, 0.01f) &&
                  near(globalValue(kept, MorphFX::ParameterId::MorphCurve), 0.470696131f,
                       1.0e-5f),
              "the stored slot kept the 22 its timing came from");

        // And it travels in the state: reload over a different timing, then select the same
        // pair, and the stored rate is what writes the timing again.
        juce::MemoryBlock saved;
        kept.getStateInformation(saved);
        PluginProcessor reloaded;
        reloaded.setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
        reloaded.setCurrentProgram(0);
        check(reloaded.selectRegister('a', 5) && reloaded.selectRegister('b', 16) &&
                  near(globalValue(reloaded, MorphFX::ParameterId::MorphDurationMs),
                       1803.085722f, 0.01f),
              "the stored rate travels in the state with the slot");
    }

    // Each transcribed value is read back through the bank, so a fill that stopped applying
    // the dump - or a reading transcribed into the wrong slot - fails here.
    for (const TranscribedValue& value : kTranscribedValues)
    {
        (void) processor.selectRegister('a', value.slot);
        check(sameValue(parameterValue(processor, value.parameter, 'a'), value.expected),
              "slot " + juce::String(value.slot + 1) + " plays the transcribed " +
                  PluginProcessor::parameterName(value.parameter));
    }

    // No dump cell holds a MORPH A/B reading yet, so the rate read-back is exercised against
    // the seed the bank plays: 1A ships 32 beside 1B's 24, and the pair's timing must be the
    // law's. The wrong value shows the read-back is not vacuous - the slot holds 32, not 31.
    {
        PluginProcessor rates;
        check(rateReadsBack(rates, 0, 16, 32, 24),
              "a slot's rate reads back through the pair's timing (1A 32 beside 1B 24)");
        check(!rateReadsBack(rates, 0, 16, 31, 24),
              "the rate read-back refuses a panel value the slot does not hold");
    }

    // Each transcribed rate is read back the same way, so a filled MORPH A/B cell cannot be
    // left unpinned once its entry is added.
    for (const TranscribedRate& value : kTranscribedRates)
    {
        PluginProcessor rates;
        check(rateReadsBack(rates, value.slot, value.partnerSlot, value.panelValue,
                            value.partnerValue),
              "slot " + juce::String(value.slot + 1) + " plays the transcribed MORPH A/B " +
                  juce::String(value.panelValue));
    }

    // A reading cannot land in the dump without a read-back: every filled cell needs an entry
    // above, whether its control has a transfer or not. Without this, a transcribed cell would
    // change the bank with nothing checking it.
    int unpinnedCells = 0;
    for (std::size_t slot = 0; slot < PluginProcessor::kNumRegisters; ++slot)
    {
        for (std::size_t column = 0;
             column < static_cast<std::size_t>(PluginProcessor::PresetControl::Count); ++column)
        {
            const auto control = static_cast<PluginProcessor::PresetControl>(column);
            const int panelValue = PluginProcessor::presetDumpCell(slot, control);
            if (panelValue == 0)
            {
                continue;
            }

            bool pinned = false;
            if (control == PluginProcessor::PresetControl::MorphRate)
            {
                // The rate has no parameter; its read-back is the pair's timing, so the entry
                // records the slot and the value, and the loop above proves the pair.
                for (const TranscribedRate& rate : kTranscribedRates)
                {
                    pinned = pinned || (rate.slot == static_cast<int>(slot) &&
                                        rate.panelValue == panelValue);
                }
            }
            else if (control == PluginProcessor::PresetControl::Feedback1 ||
                     control == PluginProcessor::PresetControl::Feedback2)
            {
                // A feedback value is one half of the pair law, so it moves three gains: a pin
                // on one of them would leave the other two free to be wrong. The other half is
                // the slot's other feedback cell, so a reading plays and pins only once both
                // are read.
                pinned = true;
                for (const MorphFX::ParameterId id :
                     {MorphFX::ParameterId::FeedbackA, MorphFX::ParameterId::FeedbackB,
                      MorphFX::ParameterId::CrossFeedback})
                {
                    bool hasPin = false;
                    for (const TranscribedValue& value : kTranscribedValues)
                    {
                        hasPin = hasPin || (value.slot == static_cast<int>(slot) &&
                                            value.control == control && value.parameter == id);
                    }
                    pinned = pinned && hasPin;
                }
            }
            else
            {
                for (const TranscribedValue& value : kTranscribedValues)
                {
                    pinned = pinned ||
                             (value.slot == static_cast<int>(slot) && value.control == control);
                }
            }
            if (!pinned)
            {
                std::printf("unpinned: slot %d, control column %d, value %d\n",
                            static_cast<int>(slot) + 1, static_cast<int>(column) + 1, panelValue);
                ++unpinnedCells;
            }
        }
    }
    check(unpinnedCells == 0, "every value in the preset dump has a bank read-back");

    // A store is the record, not a value comparison. Storing one slot into a fresh bank
    // writes exactly that slot's row: the other 31 slots are factory content, so they stay
    // out of the state and a later reading or a changed seed still reaches them on load.
    {
        PluginProcessor oneSlot;
        oneSlot.setCurrentProgram(0);
        check(oneSlot.describeRegister(3) == "provisional",
              "a slot nobody has stored into reads as provisional");
        check(oneSlot.selectRegister('a', 3), "a slot can be selected before it is stored into");
        check(oneSlot.storeRegister('a', 3), "the selected effect can be stored back");

        juce::MemoryBlock oneState;
        oneSlot.getStateInformation(oneState);
        check(bankRows(oneState) == 1,
              "storing one slot writes one row, not the other thirty-one");

        const std::unique_ptr<juce::XmlElement> oneXml =
            juce::AudioProcessor::getXmlFromBinary(oneState.getData(),
                                                   static_cast<int>(oneState.getSize()));
        const juce::XmlElement* const registers =
            oneXml != nullptr ? oneXml->getChildByName("REGISTERS") : nullptr;
        const juce::XmlElement* const row =
            registers != nullptr ? registers->getFirstChildElement() : nullptr;
        check(row != nullptr && row->getIntAttribute("index", -1) == 3,
              "the one row names the slot the store wrote");

        // The store's provenance survives the save: the slot is the user's after a reload,
        // and a slot the state does not name is still the provisional preset. Comparing the
        // stored values with the shipped effect would call slot 3 factory data again here,
        // because the store copied the effect that slot already held.
        PluginProcessor reloaded;
        reloaded.setStateInformation(oneState.getData(),
                                     static_cast<int>(oneState.getSize()));
        check(!reloaded.registerIsProvisional(3),
              "a slot stored back unchanged stays the user's after the state is loaded");
        check(reloaded.describeRegister(0) == "provisional",
              "a slot the state does not name is still the provisional preset");
    }

    // The source's free pairing, and a factory program that is not from the bank.
    processor.setCurrentProgram(0);
    check(processor.getRegisterForSide('a') == -1 &&
              processor.getRegisterForSide('b') == -1,
          "a factory program clears the pairing");
    check(processor.selectRegister('a', 5) && processor.getRegisterForSide('a') == 5,
          "a register can be chosen for end A and is recorded");
    check(processor.getRegisterForSide('b') == -1, "B is untouched by A's choice");
    check(processor.selectRegister('b', 9) && processor.getRegisterForSide('a') == 5 &&
              processor.getRegisterForSide('b') == 9,
          "the two ends pair freely");

    // Storing copies one end's effect and does not select. The slot is read back through the
    // other end, which is the only read the processor offers.
    processor.setCurrentProgram(1);
    check(processor.storeRegister('a', 5), "the current effect stores into a slot");
    check(processor.getRegisterForSide('a') == -1, "storing does not select");
    const PluginProcessor::Register stored = slotAsPlayed(processor, 'b', 5);
    check(sameValue(stored[0], kSlapbackDelayMs), "the slot holds the stored A delay");
    check(sameValue(stored[1], kSlapbackDelayBMs), "the slot holds both delay values of the end");

    check(processor.selectRegister('a', 5) &&
              sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        kSlapbackDelayMs) &&
              sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeBMs, 'a'),
                        kSlapbackDelayBMs),
          "selecting the stored slot plays both of its delay values");

    processor.setCurrentProgram(1);
    check(processor.storeRegister('b', 31), "end B stores into its own slot");
    const PluginProcessor::Register bStored = slotAsPlayed(processor, 'a', 31);
    check(sameValue(bStored[0], kSlapbackBEndDelayMs), "the B slot keeps the B end's delay");

    // Bad input is refused and changes nothing.
    (void) processor.selectRegister('a', 5);
    check(!processor.selectRegister('a', 32) && !processor.selectRegister('c', 0) &&
              !processor.storeRegister('b', -1),
          "a slot past the bank, an unknown side and a negative slot are refused");
    check(processor.getRegisterForSide('a') == 5, "a refused choice leaves the pairing alone");

    // The bank and the pairing travel in the state, under a version.
    (void) processor.selectRegister('b', 31);
    juce::MemoryBlock state;
    processor.getStateInformation(state);

    PluginProcessor restored;
    restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    const int restoredA = restored.getRegisterForSide('a');
    const int restoredB = restored.getRegisterForSide('b');
    check(restoredA == 5 && restoredB == 31, "the restored pairing names both slots");
    check(sameValue(parameterValue(restored, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                    kSlapbackDelayMs),
          "the restored state plays the bank's effect");
    const PluginProcessor::Register restored5 = slotAsPlayed(restored, 'a', 5);
    check(sameValue(restored5[0], kSlapbackDelayMs) && sameValue(restored5[1], kSlapbackDelayBMs),
          "slot 5 keeps both delay values");
    const PluginProcessor::Register restored31 = slotAsPlayed(restored, 'b', 31);
    check(sameValue(restored31[0], kSlapbackBEndDelayMs), "slot 31 keeps its delay");
    const PluginProcessor::Register restoredEmpty = slotAsPlayed(restored, 'a', 7);
    check(sameSlotValue(restored, 0, restoredEmpty[0],
                        PluginProcessor::shippedRegister(7, 65.0)[0], 'a'),
          "a slot nobody stored into still holds the preset it ships with");
    check(state.getSize() > freshState.getSize() + 300,
          "the stored slots add their values to the state");

    // The chooser's summary is built from the slot when it is asked for: a slot still holding
    // the handoff's seeds names its provenance, the neutral effect reads as empty, anything
    // else as the pair's two echoes.
    check(processor.describeRegister(0) == "provisional",
          "a shipped slot's summary names the provisional seed it holds");
    processor.setCurrentProgram(0);
    check(processor.storeRegister('a', 9), "the neutral effect stores into a slot");
    check(processor.describeRegister(9) == "empty",
          "a slot holding the neutral effect describes as empty");
    check(!processor.registerIsProvisional(9),
          "a slot a user has stored into is no longer provisional");
    processor.setCurrentProgram(1);
    check(processor.storeRegister('a', 12), "Slapback stores for the summary");
    check(processor.describeRegister(12) == "120/160 ms",
          "a stored slot describes its two echoes");
    check(processor.describeRegister(static_cast<int>(PluginProcessor::kNumRegisters)).isEmpty() &&
              processor.describeRegister(-1).isEmpty(),
          "an index outside the bank has no description");

    // The state paths this build's writer never produces. A writer and a reader that agreed
    // only on this build's own output would still pass everything above.
    //
    // No element at all: an older project, and everything a build without the bank wrote.
    {
        PluginProcessor aged;
        aged.setCurrentProgram(0);
        if (auto xml = stateXml(processor))
        {
            if (auto* registers = xml->getChildByName("REGISTERS"))
            {
                xml->removeChildElement(registers, true);
            }
            loadXml(aged, *xml);
        }
        check(aged.getRegisterForSide('a') == -1 && aged.getRegisterForSide('b') == -1,
              "a state without the element leaves both ends unpaired");
        juce::MemoryBlock agedState;
        aged.getStateInformation(agedState);
        check(bankRows(agedState) == bankRows(freshState),
              "and leaves the bank as the unit ships");
        check(sameValue(parameterValue(aged, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        kSlapbackDelayMs),
              "while its parameters still recall");
        const PluginProcessor::Register slot = slotAsPlayed(aged, 'b', 5);
        check(sameSlotValue(aged, 0, slot[0], PluginProcessor::shippedRegister(5, 65.0)[0], 'b'),
              "and the bank holds the presets it ships with");
    }

    // A version this build does not know: the element is lifted out rather than guessed at,
    // so it cannot leak into the next save.
    {
        PluginProcessor future;
        if (auto xml = stateXml(processor))
        {
            if (auto* registers = xml->getChildByName("REGISTERS"))
            {
                registers->setAttribute("version", 2);
                registers->deleteAllChildElements();
                auto* row = registers->createNewChildElement("REGISTER");
                row->setAttribute("index", 5);
                row->setAttribute("p0", 300.0);
            }
            loadXml(future, *xml);
        }
        check(future.getRegisterForSide('a') == -1 && future.getRegisterForSide('b') == -1,
              "an unknown version clears the pairing rather than guessing");
        const PluginProcessor::Register slot = slotAsPlayed(future, 'a', 5);
        check(!sameValue(slot[0], 300.0f), "and does not read its slot values");

        juce::MemoryBlock resaved;
        future.getStateInformation(resaved);
        const std::unique_ptr<juce::XmlElement> resavedXml =
            juce::AudioProcessor::getXmlFromBinary(resaved.getData(),
                                                   static_cast<int>(resaved.getSize()));
        const juce::XmlElement* resavedRegisters =
            resavedXml != nullptr ? resavedXml->getChildByName("REGISTERS") : nullptr;
        check(resavedRegisters != nullptr &&
                  resavedRegisters->getIntAttribute("version", 0) == 1 &&
                  resavedRegisters->getNumChildElements() == bankRows(freshState),
              "a save after the unknown version writes this build's own bank");
    }

    // A row the writer always fills completely, with values missing: the reader falls back to
    // the effect the slot ships with, per attribute, instead of zero or a stale slot.
    {
        PluginProcessor truncated;
        if (auto xml = stateXml(processor))
        {
            if (auto* registers = xml->getChildByName("REGISTERS"))
            {
                registers->deleteAllChildElements();
                auto* row = registers->createNewChildElement("REGISTER");
                row->setAttribute("index", 5);
                row->setAttribute("p0", 300.0);
            }
            loadXml(truncated, *xml);
        }
        const PluginProcessor::Register slot = slotAsPlayed(truncated, 'a', 5);
        check(sameValue(slot[0], 300.0f), "a truncated slot keeps the values it carries");
        const PluginProcessor::Register shipped = PluginProcessor::shippedRegister(5, 65.0);
        bool missingFilled = true;
        for (std::size_t i = 1; i < PluginProcessor::kProgramParameterCount; ++i)
        {
            if (!sameSlotValue(truncated, i, slot[i], shipped[i], 'a'))
            {
                missingFilled = false;
            }
        }
        check(missingFilled, "and reads the values it lacks as the effect the slot ships with");
    }

    // A slot's echo reading is a division, so an un-stored slot follows the tempo; a slot the
    // user stored is the effect they stored, in milliseconds, and a tempo change leaves it -
    // and the parameters of an end it is paired to - exactly as they play.
    {
        PluginProcessor tempo;
        const float at65 = 60'000.0f / 65.0f / 32.0f;
        const float at120 = 60'000.0f / 120.0f / 32.0f;
        tempo.setCurrentProgram(2); // Pair 1's 8/4 divisions, so an unpaired end moves too.
        (void) tempo.selectRegister('a', 0);
        check(sameValue(parameterValue(tempo, MorphFX::ParameterId::DelayTimeAMs, 'a'), at65),
              "an un-stored slot plays its echo reading at the tempo in force");
        tempo.setHostTempo(120.0);
        check(sameValue(parameterValue(tempo, MorphFX::ParameterId::DelayTimeAMs, 'a'), at65),
              "a tempo change leaves a paired end's delay as it plays");
        (void) tempo.selectRegister('a', 0);
        check(sameValue(parameterValue(tempo, MorphFX::ParameterId::DelayTimeAMs, 'a'), at120),
              "and selecting it again plays the slot at the new tempo");
        check(tempo.storeRegister('a', 3), "the 120 bpm effect stores into a slot");
        tempo.setHostTempo(65.0);
        (void) tempo.selectRegister('b', 3);
        check(sameValue(parameterValue(tempo, MorphFX::ParameterId::DelayTimeAMs, 'b'), at120),
              "a stored slot keeps the effect it was stored with when the tempo moves");
    }

    // The bank heard, not only read. Every assertion above compares values, so a slot whose
    // values add up but whose effect is silent would pass all of them: 3B was exactly that,
    // its ECHO FX LVL of 1 taking the fully wet mix to 0. Each of the 32 slots is therefore
    // selected into each end and played through a quarter second of tone, and the render's
    // level is compared with the input's. A tone rather than a click because a modulated delay
    // smears one sample across its sweep and a click would read as quietness: throughput is
    // what "audible" means here. The bar is a ratio, so it does not depend on the input, and
    // -60 dB is far below the quietest slot that ships while far above a zeroed path.
    {
        constexpr int kBlockSize = 512;
        // The whole render is measured, so it runs past the burst: a slot that only answers
        // late is still counted.
        constexpr int kBlocks = 176;  // 1.88 s at 48 kHz
        constexpr double kRate = 48000.0;
        constexpr double kAudibleRatio = 1.0e-3;  // -60 dB of the input, in amplitude

        juce::AudioBuffer<float> input(2, kBlockSize * kBlocks);
        input.clear();
        const int burst = static_cast<int>(0.25 * kRate);
        for (int frame = 0; frame < burst; ++frame)
        {
            const float sample = static_cast<float>(
                0.25 * std::sin(2.0 * juce::MathConstants<double>::pi * 1000.0 * frame /
                                kRate));
            for (int channel = 0; channel < input.getNumChannels(); ++channel)
            {
                input.setSample(channel, frame, sample);
            }
        }
        const double inputRms = MorphFXChecks::levelsOf(input).rms;

        PluginProcessor bank;
        bank.prepareToPlay(kRate, kBlockSize);

        // The three levels that explain a failure, in the message rather than in the sheet.
        const auto readings = [&bank](char side) {
            const auto of = [&bank, side](MorphFX::ParameterId id) {
                return juce::String(parameterValue(bank, id, side), 3);
            };
            return " (mix " + of(MorphFX::ParameterId::Mix) + ", mod " +
                   of(MorphFX::ParameterId::ModFxLevel) + ", echo " +
                   of(MorphFX::ParameterId::EchoFxLevel) + ")";
        };

        int belowBar = 0;
        double quietest = 1.0e9;
        juce::String quietestText;
        juce::String offenderText;

        for (int slot = 0; slot < static_cast<int>(PluginProcessor::kNumRegisters); ++slot)
        {
            // The sheet's own label: slots 1-16 are the A versions, 17-32 the B ones.
            const juce::String label =
                juce::String(slot < 16 ? slot + 1 : slot - 15).paddedLeft('0', 2) +
                (slot < 16 ? "A" : "B");
            for (const char side : {'a', 'b'})
            {
                // Both the slot and the side are inside the bank, so this cannot be refused;
                // the refusals the API does owe are pinned above.
                (void) bank.selectRegister(side, slot);

                // Only the selected end is audible: the morph sits at the end it was selected
                // into, so the other end's values cannot cover for it. The silent blocks let
                // it reach that position before the tone starts.
                setGlobal(bank, MorphFX::ParameterId::MorphPosition,
                          side == 'a' ? 0.0f : 1.0f);
                juce::AudioBuffer<float> settle(2, kBlockSize);
                juce::MidiBuffer midi;
                for (int block = 0; block < 8; ++block)
                {
                    settle.clear();
                    bank.processBlock(settle, midi);
                }
                bank.reset();

                juce::AudioBuffer<float> output(input);
                for (int offset = 0; offset < output.getNumSamples(); offset += kBlockSize)
                {
                    juce::AudioBuffer<float> frame(output.getArrayOfWritePointers(),
                                                   output.getNumChannels(), offset,
                                                   kBlockSize);
                    bank.processBlock(frame, midi);
                }

                const MorphFXChecks::Levels levels = MorphFXChecks::levelsOf(output);
                const double ratio = inputRms > 0.0 ? levels.rms / inputRms : 0.0;
                const juce::String where = "slot " + label + " at " +
                                           (side == 'a' ? "A" : "B");
                if (ratio >= kAudibleRatio)
                {
                    if (ratio < quietest)
                    {
                        quietest = ratio;
                        quietestText = where;
                    }
                    continue;
                }

                ++belowBar;
                // The engine sanitises every output sample - non-finite to 0, then a clamp - so
                // the only cases here are a zeroed path and a live one below the bar.
                juce::String levelText;
                if (levels.rms <= 0.0)
                {
                    levelText = " is silent";
                }
                else
                {
                    levelText = " at " + juce::String(20.0 * std::log10(ratio), 1) + " dB";
                }
                offenderText << (offenderText.isEmpty() ? "" : " ") << where << levelText
                             << readings(side);
            }
        }

        juce::String detail;
        if (!offenderText.isEmpty())
        {
            detail = " - " + offenderText;
        }
        std::printf("bank audio: %d renders, quietest %s at %.1f dB, %d under -60 dB%s\n",
                    2 * static_cast<int>(PluginProcessor::kNumRegisters),
                    quietestText.toRawUTF8(),
                    quietest < 1.0e9 ? 20.0 * std::log10(quietest) : -200.0, belowBar,
                    detail.toRawUTF8());
        bankAudible = belowBar == 0;
        check(bankAudible, "every slot plays sound at both ends");
    }

    // The editor's per-side chooser and store.
    {
        PluginProcessor uiProcessor;
        juce::MessageManager& messages = *juce::MessageManager::getInstance();
        PluginEditor editor(uiProcessor);

        auto* const boxA = dynamic_cast<juce::ComboBox*>(editor.findChildWithID("registerA"));
        auto* const boxB = dynamic_cast<juce::ComboBox*>(editor.findChildWithID("registerB"));
        auto* const storeA = dynamic_cast<juce::Button*>(editor.findChildWithID("storeA"));
        auto* const storeB = dynamic_cast<juce::Button*>(editor.findChildWithID("storeB"));
        auto* const headingA = dynamic_cast<juce::Label*>(editor.findChildWithID("panelHeadingA"));
        check(boxA != nullptr && boxB != nullptr && storeA != nullptr && storeB != nullptr &&
                  headingA != nullptr,
              "the editor has a register chooser, a store and a heading for each end");
        if (headingA != nullptr)
        {
            check(headingA->getText() == "A end (position 0)",
                  "an end that is not from the bank carries no provisional note");
        }

        if (boxA != nullptr && boxB != nullptr && storeA != nullptr && storeB != nullptr)
        {
            check(boxA->getNumItems() == static_cast<int>(PluginProcessor::kNumRegisters),
                  "A's chooser lists the whole bank");
            check(boxA->getSelectedItemIndex() == -1 && boxB->getSelectedItemIndex() == -1 &&
                      !storeA->isEnabled() && !storeB->isEnabled(),
                  "neither end names a register at first, and there is nothing to store into");

            // The box's change is asynchronous: pump until its handler has run, rather than
            // for a fixed time that a loaded machine can outrun.
            boxA->setSelectedItemIndex(4, juce::sendNotification);
            for (int attempt = 0; attempt < 100 && uiProcessor.getRegisterForSide('a') != 4;
                 ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
            messages.runDispatchLoopUntil(50);
            check(uiProcessor.getRegisterForSide('a') == 4 && boxA->getText() == "Register 5",
                  "a pick pairs the slot and A's chooser names it");
            check(storeA->isEnabled(), "a named register can be stored into");
            editor.refreshPanelHeadings();
            if (headingA != nullptr)
            {
                check(headingA->getText() == "A end (position 0), provisional",
                      "the heading names a slot holding provisional factory data");
            }

            // Edit the end, then store: the slot takes what the end holds now rather than what
            // was loaded into it.
            auto* const delay = uiProcessor.getValueTreeState().getParameter(
                PluginProcessor::programParameterId(MorphFX::ParameterId::DelayTimeAMs, 'a'));
            delay->setValueNotifyingHost(delay->convertTo0to1(250.0f));
            storeA->triggerClick();
            messages.runDispatchLoopUntil(100);
            const PluginProcessor::Register written = slotAsPlayed(uiProcessor, 'b', 4);
            check(sameValue(written[0], 250.0f),
                  "Store writes the end's edited effect into the chosen slot");
            editor.refreshPanelHeadings();
            if (headingA != nullptr)
            {
                check(headingA->getText() == "A end (position 0)",
                      "and the note goes once the slot holds the user's own effect");
            }

            // The list's text is built when it opens: the slot's summary is read then, and
            // the refresh must not touch the state.
            juce::MemoryBlock beforeRefresh;
            uiProcessor.getStateInformation(beforeRefresh);
            editor.refreshRegisterItems(0);
            juce::MemoryBlock afterRefresh;
            uiProcessor.getStateInformation(afterRefresh);
            check(beforeRefresh == afterRefresh, "the summary is not stored in the state");
            // Only the A delay was edited before the store, so the B echo is still the
            // neutral 0 ms the slot was loaded with.
            check(uiProcessor.describeRegister(4) == "250/0 ms",
                  "the slot describes the echoes it was stored with");
            check(boxA->getItemText(4) == "Register 5 - 250/0 ms",
                  "opening the list names the slot's two echoes");
            check(boxA->getItemText(0) == "Register 1 - provisional",
                  "and names every slot from the list that still holds provisional seeds");

            // The chooser is cleared by the editor's poll, not by the program call: wait for
            // the poll to show it instead of assuming a fixed number of ticks.
            uiProcessor.setCurrentProgram(0);
            for (int attempt = 0; attempt < 100 && boxA->getSelectedItemIndex() != -1; ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
            messages.runDispatchLoopUntil(50);
            check(boxA->getSelectedItemIndex() == -1 && boxB->getSelectedItemIndex() == -1 &&
                      !storeA->isEnabled(),
                  "a factory program clears both choosers and disables the store");
        }
    }

    // Feature Plan 5.1: the bank as a document of its own. A slot stored here has to reach
    // another instance through the file alone, and a slot the writer never stored has to stay
    // the reader's seed rather than carry one build's table into another user's library.
    bool bankDocument = false;
    {
        const juce::File bankFile = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                        .getChildFile("MorphFXRegisterCheck.mfxb");
        const juce::File presetFile = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                          .getChildFile("MorphFXRegisterCheck.mfxp");
        bankFile.deleteFile();
        presetFile.deleteFile();
        juce::String error;

        PluginProcessor writer;
        if (auto* const delay = writer.getValueTreeState().getParameter(
                PluginProcessor::programParameterId(MorphFX::ParameterId::DelayTimeAMs, 'a')))
        {
            delay->setValueNotifyingHost(delay->convertTo0to1(287.0f));
        }
        // Slot 12 is stored and slot 13 is not, so both halves of the rule travel together.
        check(writer.storeRegister('a', 11), "a slot stores before the bank is written");
        const bool written = writer.saveBankToFile(bankFile, error);
        check(written && bankFile.existsAsFile() && error.isEmpty(),
              "the whole bank writes to one file");

        PluginProcessor reader;
        const bool readBack = reader.loadBankToFile(bankFile, error);
        check(readBack && error.isEmpty(), "a written bank reads back");
        if (readBack && reader.selectRegister('a', 11))
        {
            const float played =
                parameterValue(reader, MorphFX::ParameterId::DelayTimeAMs, 'a');
            check(std::abs(played - 287.0f) < 1.0e-4f,
                  "the slot a bank carries plays the effect that was stored");
            check(!reader.registerIsProvisional(11),
                  "a stored slot comes back as the user's own, not as a seed");
        }
        check(reader.registerIsProvisional(12),
              "a slot the writer never stored stays the reader's provisional seed");

        // A bank names no end, so reading one leaves both ends unpaired rather than pointing
        // them at slots the file never described.
        (void) reader.loadBankToFile(bankFile, error);
        check(reader.getRegisterForSide('a') == -1 && reader.getRegisterForSide('b') == -1,
              "reading a bank clears both ends' pairing");

        // Files that are not this bank, refused with a reason rather than read as one: a newer
        // version this build does not know, a preset whose root says what it is, and nothing
        // at all.
        bankFile.replaceWithText(
            "{\"document\":\"morphfx-user-bank\",\"version\":9,\"slots\":[{}]}");
        const bool newerRefused = !reader.loadBankToFile(bankFile, error);
        std::printf("bank refusals: newer %s, ", error.toRawUTF8());

        juce::String presetError;
        const bool presetWritten = writer.savePresetToFile(presetFile, presetError);
        const bool presetRefused = presetWritten && !reader.loadBankToFile(presetFile, error);
        std::printf("preset %s, ", error.toRawUTF8());

        bankFile.deleteFile();
        const bool absentRefused = !reader.loadBankToFile(bankFile, error);
        std::printf("absent %s\n", error.toRawUTF8());
        check(newerRefused && presetRefused && absentRefused,
              "a file that is not a bank this build reads is refused, and says why");
        bankDocument = written && readBack && newerRefused && presetRefused && absentRefused;
        presetFile.deleteFile();
    }

    // 11a's loop colour: a stored slot keeps it through store and recall, the bank carries it as
    // p63, and a bank that predates p63 keeps the value the slot ships with, Clean at 0.
    {
        const auto setColour = [](PluginProcessor& processor, char side, float value) {
            if (auto* const parameter = processor.getValueTreeState().getParameter(
                    PluginProcessor::programParameterId(
                        MorphFX::ParameterId::LoopColour, side)))
            {
                parameter->setValueNotifyingHost(
                    MorphFX::normaliseParameter(MorphFX::ParameterId::LoopColour, value));
            }
        };
        PluginProcessor colourStore;
        setColour(colourStore, 'a', 2.0f / 3.0f);
        const bool stored = colourStore.storeRegister('a', 7);
        setColour(colourStore, 'a', 0.0f);
        const bool recalled = colourStore.selectRegister('a', 7);
        const float storedColour =
            parameterValue(colourStore, MorphFX::ParameterId::LoopColour, 'a');
        check(stored && recalled &&
                  std::abs(storedColour - 2.0f / 3.0f) < 1.0e-4f,
              "a stored slot keeps the loop colour through store and recall");

        juce::File colourBank = juce::File::createTempFile(".mfxb");
        juce::String error;
        const bool written = colourStore.saveBankToFile(colourBank, error);
        const juce::String bankText =
            colourBank.existsAsFile() ? colourBank.loadFileAsString() : juce::String();
        PluginProcessor colourReader;
        const bool readBack = colourReader.loadBankToFile(colourBank, error);
        const bool selected = readBack && colourReader.selectRegister('a', 7);
        const float bankColour =
            parameterValue(colourReader, MorphFX::ParameterId::LoopColour, 'a');
        check(written && bankText.contains("\"p63\"") && selected &&
                  std::abs(bankColour - 2.0f / 3.0f) < 1.0e-4f,
              "a bank writes p63 and reads the stored loop colour back");

        colourBank.replaceWithText(
            "{\"document\":\"morphfx-user-bank\",\"version\":1,\"slots\":[{\"index\":5,"
            "\"stored\":true,\"p0\":300.0,\"morphRate\":0}]}");
        PluginProcessor missingReader;
        const bool missingRead = missingReader.loadBankToFile(colourBank, error);
        const bool missingSelected = missingRead && missingReader.selectRegister('a', 5);
        const float missingColour =
            parameterValue(missingReader, MorphFX::ParameterId::LoopColour, 'a');
        check(missingSelected && std::abs(missingColour - 0.0f) < 1.0e-5f,
              "a bank without p63 reads the shipped loop colour 0");
        colourBank.deleteFile();
    }

    // Feature Plan 9.1 and 9.1b: the window's own path to the bank. 5.1 wrote the document and
    // read it, and no press in the window reached either, so a player who wants to carry a
    // library had to reach the file another way. One standing file meant one bank as well, so
    // the row also gives the bank a name and lists the folder's banks.
    {
        const juce::File folder = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                      .getChildFile("MorphFXRegisterCheckBank");
        folder.deleteRecursively();
        const juce::File pressFile = folder.getChildFile("MorphFXRegisterCheck.mfxb");
        const juce::File firstBank = folder.getChildFile("First.mfxb");
        const juce::File secondBank = folder.getChildFile("Second.mfxb");
        juce::MessageManager& messages = *juce::MessageManager::getInstance();

        // The standing file sits in a folder of its own, so the presses write somewhere the
        // window can name rather than into the user's documents folder itself.
        check(PluginProcessor::bankFolder().getFileName() == "MorpheusFX Banks",
              "the bank's standing folder is named for the plugin");

        // A name is a file name without its extension. The characters a file system refuses are
        // taken out, so "A/B" stays in the folder, and a name with no letters is the standing
        // bank's.
        check(PluginProcessor::bankFileNamed(folder, "Live") ==
                      folder.getChildFile("Live.mfxb") &&
                  PluginProcessor::bankFileNamed(folder, "Live.mfxb") ==
                      folder.getChildFile("Live.mfxb") &&
                  PluginProcessor::bankFileNamed(folder, "A/B") ==
                      folder.getChildFile("AB.mfxb") &&
                  PluginProcessor::bankFileNamed(folder, "  ") ==
                      folder.getChildFile("MorpheusFX Bank.mfxb") &&
                  PluginProcessor::bankFileNamed(folder, "...") ==
                      folder.getChildFile("MorpheusFX Bank.mfxb"),
              "a bank's name names one file in the folder");

        PluginProcessor ui;
        PluginEditor editor(ui);
        editor.setBankFile(pressFile);
        auto* const save = dynamic_cast<juce::Button*>(editor.findChildWithID("saveBank"));
        auto* const load = dynamic_cast<juce::Button*>(editor.findChildWithID("loadBank"));
        auto* const name = dynamic_cast<juce::Button*>(editor.findChildWithID("bankName"));
        auto* const list = dynamic_cast<juce::ComboBox*>(editor.findChildWithID("bankList"));
        auto* const status = dynamic_cast<juce::Label*>(editor.findChildWithID("bankStatus"));
        check(save != nullptr && load != nullptr && name != nullptr && list != nullptr &&
                  status != nullptr,
              "the registers' surface holds the bank's name, its list and the two presses");
        if (save != nullptr && load != nullptr && name != nullptr && list != nullptr &&
            status != nullptr)
        {
            // Every control of the row is inside the window and apart from the others: one off
            // the edge or under its neighbour is one a hand cannot use.
            const juce::Component* const row[] = {name, list, save, load, status};
            const juce::Rectangle<int> window = editor.getLocalBounds();
            bool fits = true;
            for (std::size_t i = 0; i < 5; ++i)
            {
                fits = fits && window.contains(row[i]->getBounds());
                for (std::size_t j = i + 1; j < 5; ++j)
                {
                    fits = fits && !row[i]->getBounds().intersects(row[j]->getBounds());
                }
            }
            check(fits, "the bank's name, list, presses and words fit the window apart");
            check(name->getButtonText() == "MorphFXRegisterCheck",
                  "the name shows the bank the row writes");

            // A stored slot is what a bank carries. The press writes the file the window names,
            // and the folder it needs is made by the press rather than by a hand.
            setSide(ui, MorphFX::ParameterId::DelayTimeAMs, 'a', 287.0f);
            check(ui.storeRegister('a', 11), "the slot a press will carry stores");
            save->triggerClick();
            messages.runDispatchLoopUntil(100);
            std::printf("bank presses: saved \"%s\"\n", status->getText().toRawUTF8());
            check(pressFile.existsAsFile() &&
                      status->getText() == "Saved MorphFXRegisterCheck.mfxb",
                  "a press writes the bank to the file the window names");

            // The file is a bank and not only a file: a second instance reads it and plays the
            // slot the press carried.
            PluginProcessor other;
            juce::String error;
            const bool readElsewhere =
                other.loadBankToFile(pressFile, error) && other.selectRegister('a', 11) &&
                std::abs(parameterValue(other, MorphFX::ParameterId::DelayTimeAMs, 'a') -
                         287.0f) < 1.0e-4f;
            check(readElsewhere, "the file a press wrote is the bank a second instance reads");

            // The instance's own bank moves on, and the press puts it back: a read is what the
            // file says rather than what the window held.
            setSide(ui, MorphFX::ParameterId::DelayTimeAMs, 'a', 111.0f);
            check(ui.storeRegister('a', 11), "the slot the file carries is overwritten");
            load->triggerClick();
            messages.runDispatchLoopUntil(100);
            std::printf("bank presses: loaded \"%s\"\n", status->getText().toRawUTF8());
            const bool loaded =
                ui.getRegisterForSide('a') == -1 && ui.selectRegister('a', 11) &&
                std::abs(parameterValue(ui, MorphFX::ParameterId::DelayTimeAMs, 'a') - 287.0f) <
                    1.0e-4f;
            check(loaded, "a press reads the bank back over what the instance held");
            check(status->getText() == "Loaded MorphFXRegisterCheck.mfxb",
                  "the row names the file a read came from");

            // A press with no file behind it says why and changes nothing, so a failed read
            // cannot look like one that worked.
            const float held = parameterValue(ui, MorphFX::ParameterId::DelayTimeAMs, 'a');
            pressFile.deleteFile();
            load->triggerClick();
            messages.runDispatchLoopUntil(100);
            std::printf("bank presses: refused \"%s\"\n", status->getText().toRawUTF8());
            check(status->getText().startsWith("no file at ") &&
                      std::abs(parameterValue(ui, MorphFX::ParameterId::DelayTimeAMs, 'a') -
                               held) < 1.0e-4f,
                  "a read with no file says why and changes nothing");

            // A bank has a name (9.1b), typed in a box over it as the preset name is (3.2):
            // the press opens the box and Return takes its words.
            auto* const box =
                dynamic_cast<juce::TextEditor*>(editor.findChildWithID("bankNameEdit"));
            check(box != nullptr, "the bank's name has a box to type in");
            if (box != nullptr)
            {
                name->triggerClick();
                messages.runDispatchLoopUntil(100);
                box->setText("First", juce::dontSendNotification);
                box->onReturnKey();
                messages.runDispatchLoopUntil(100);
            }
            check(name->getButtonText() == "First",
                  "the words typed in the box name the bank");

            // Two banks, two files: the same slot holds a different effect in each.
            setSide(ui, MorphFX::ParameterId::DelayTimeAMs, 'a', 287.0f);
            check(ui.storeRegister('a', 11), "the first bank's slot stores");
            save->triggerClick();
            messages.runDispatchLoopUntil(100);
            const juce::String firstSaid = status->getText();
            check(firstBank.existsAsFile() && firstSaid == "Saved First.mfxb",
                  "a named press writes the bank under its name");

            editor.setBankName("Second");
            setSide(ui, MorphFX::ParameterId::DelayTimeAMs, 'a', 111.0f);
            check(ui.storeRegister('a', 11), "the second bank's slot stores");
            save->triggerClick();
            messages.runDispatchLoopUntil(100);
            std::printf("bank names: %s, then \"%s\"\n", firstSaid.toRawUTF8(),
                        status->getText().toRawUTF8());
            check(secondBank.existsAsFile() && firstBank.existsAsFile() &&
                      status->getText() == "Saved Second.mfxb",
                  "a second name keeps both banks rather than overwriting one");

            // Each file is its own bank: an instance reads 287 ms from the first and 111 from
            // the second, so a name is a library and not a label.
            PluginProcessor reader;
            const bool firstReads =
                reader.loadBankToFile(firstBank, error) && reader.selectRegister('a', 11) &&
                std::abs(parameterValue(reader, MorphFX::ParameterId::DelayTimeAMs, 'a') -
                         287.0f) < 1.0e-4f;
            const bool secondReads =
                reader.loadBankToFile(secondBank, error) && reader.selectRegister('a', 11) &&
                std::abs(parameterValue(reader, MorphFX::ParameterId::DelayTimeAMs, 'a') -
                         111.0f) < 1.0e-4f;
            check(firstReads, "the first named bank reads back its own effect");
            check(secondReads, "the second named bank reads back its own effect");

            // The list is the folder: both names are rows, and a pick names the row and its
            // file, so a press on Load reads the bank the pick chose.
            int firstRow = -1;
            juce::String rows;
            for (int i = 0; i < list->getNumItems(); ++i)
            {
                rows << (i == 0 ? "" : ", ") << list->getItemText(i);
                if (list->getItemText(i) == "First")
                {
                    firstRow = i;
                }
            }
            std::printf("bank names: the list holds %s\n", rows.toRawUTF8());
            check(list->getNumItems() == 2 && firstRow >= 0,
                  "the list names both banks in the folder");
            if (firstRow >= 0)
            {
                list->setSelectedItemIndex(firstRow, juce::sendNotificationSync);
                messages.runDispatchLoopUntil(100);
                load->triggerClick();
                messages.runDispatchLoopUntil(100);
                check(name->getButtonText() == "First" && ui.selectRegister('a', 11) &&
                          std::abs(parameterValue(ui, MorphFX::ParameterId::DelayTimeAMs, 'a') -
                                   287.0f) < 1.0e-4f,
                      "a pick from the list reads that bank back");
            }

            // The pick named the bank `First`, and the folder holds that file. A save under the
            // same name replaces that bank, and the row has to say so rather than claim a new
            // one: a player who types a name in use must see what the press did.
            setSide(ui, MorphFX::ParameterId::DelayTimeAMs, 'a', 168.0f);
            check(ui.storeRegister('a', 11), "the slot a replacing save will carry stores");
            save->triggerClick();
            messages.runDispatchLoopUntil(100);
            std::printf("bank replaces: \"%s\"\n", status->getText().toRawUTF8());
            check(status->getText() == "Replaced First.mfxb",
                  "a save over a bank the folder holds says it replaced it");
            const bool replaced =
                reader.loadBankToFile(firstBank, error) && reader.selectRegister('a', 11) &&
                std::abs(parameterValue(reader, MorphFX::ParameterId::DelayTimeAMs, 'a') -
                         168.0f) < 1.0e-4f;
            check(replaced, "the replaced bank holds what the second press wrote");
        }
        folder.deleteRecursively();
    }

    // Feature Plan 5.2: the housekeeping a library needs the day it can be carried. A move is
    // one effect changing slots - not a copy and not a selection - so the slot it lands in has
    // to play what the slot it left held, and the slot it left has to be the preset it ships
    // with rather than a second copy of what moved out.
    {
        PluginProcessor mover;
        setSide(mover, MorphFX::ParameterId::DelayTimeAMs, 'a', 287.0f);
        check(mover.storeRegister('a', 4), "the slot a move starts from stores");
        // The destination is a different effect of its own, so a move that ignored it would
        // leave the wrong slot playing 287 ms and this block would say so.
        setSide(mover, MorphFX::ParameterId::DelayTimeAMs, 'a', 111.0f);
        check(mover.storeRegister('a', 21), "the slot a move lands in stores");

        check(mover.selectRegister('b', 4), "one end pairs with the slot before it moves");
        check(mover.selectRegister('a', 21), "the other end pairs with the destination");
        check(mover.moveRegister(4, 21), "a stored slot moves to another slot");

        // The pairing names a slot rather than a value, so the end that named the source
        // follows it. The end that named the destination is unpaired: its effect has been
        // overwritten and no slot describes it any more.
        check(mover.getRegisterForSide('b') == 21,
              "an end paired with the source follows the slot it moved to");
        check(mover.getRegisterForSide('a') == -1,
              "an end paired with the destination is unpaired, its effect gone from the bank");

        const float played =
            parameterValue(mover, MorphFX::ParameterId::DelayTimeAMs, 'a');
        check(std::abs(played - 111.0f) < 1.0e-4f,
              "a move writes no parameter: the destination end plays what it played");

        (void) mover.selectRegister('a', 21);
        const float moved = parameterValue(mover, MorphFX::ParameterId::DelayTimeAMs, 'a');
        check(std::abs(moved - 287.0f) < 1.0e-4f, "a moved slot keeps its values");
        check(!mover.registerIsProvisional(21),
              "and the store travels with it, so it stays the user's own");

        const PluginProcessor::Register left = slotAsPlayed(mover, 'a', 4);
        const PluginProcessor::Register shipped = PluginProcessor::shippedRegister(4, 65.0);
        bool sourceRestored = true;
        for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
        {
            sourceRestored = sourceRestored &&
                             sameSlotValue(mover, i, left[i], shipped[i], 'a');
        }
        check(sourceRestored, "the slot a move left plays the preset it ships with again");

        check(!mover.moveRegister(21, 21) && !mover.moveRegister(21, 32),
              "a move onto itself or outside the bank is refused");
        (void) mover.selectRegister('a', 21);
        const float unchanged = parameterValue(mover, MorphFX::ParameterId::DelayTimeAMs, 'a');
        check(std::abs(unchanged - 287.0f) < 1.0e-4f,
              "a refused move changes nothing");
    }

    std::printf("register state: %d slots, paired A=%d B=%d, slot 31 A delay %.2f ms\n",
                static_cast<int>(PluginProcessor::kNumRegisters),
                processor.getRegisterForSide('a'), processor.getRegisterForSide('b'),
                static_cast<double>(restored31[0]));
    std::printf("register bytes: %d with no stored slot, %d with %d stored slots\n",
                static_cast<int>(freshState.getSize()), static_cast<int>(state.getSize()),
                bankRows(state));
    // One failure belongs to the audio pass, so the value field counts the rest: without this
    // a silent slot would report the register checks as failed too.
    const int registerFailures = failures - (bankAudible ? 0 : 1);
    std::printf("RESULT registers=%s audio=%s bank=%s\n",
                registerFailures == 0 ? "ok" : "FAILED", bankAudible ? "ok" : "FAILED",
                bankDocument ? "ok" : "FAILED");
    return failures == 0 ? 0 : 1;
}
