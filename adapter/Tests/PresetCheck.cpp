// Constructs the adapter's processor directly and checks the portable preset document: the
// shape the writer emits, a full round trip through both ends and the morph controls, the
// rejection of every document the reader cannot reproduce exactly, and the one piece of
// behaviour a preset adds to the tempo path - an imported pair's delays are absolute values,
// so a later tempo change must not re-resolve them from the program row that was playing.
//
// The schema itself is `docs/Preset-Schema.md`. Nothing here listens to audio: the checks are
// parameter reads and document comparisons.

#include "PluginProcessor.h"
#include "PresetSchema.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include "Parameter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

constexpr std::size_t kValueCount = 2 * PluginProcessor::kProgramParameterCount;

/// A restored value passed through the parameter's normalised range, so the tolerance
/// follows the range: a millisecond value and a 0-1 level cannot share one absolute epsilon.
bool sameValue(float a, float b)
{
    return std::abs(a - b) <= 1.0e-5f + 1.0e-6f * std::max(std::abs(a), std::abs(b));
}

void writeProgram(PluginProcessor& processor, MorphFX::ParameterId id, char side, float value)
{
    if (auto* parameter = processor.getValueTreeState().getParameter(
            PluginProcessor::programParameterId(id, side)))
    {
        parameter->setValueNotifyingHost(MorphFX::normaliseParameter(id, value));
    }
}

void writeMorph(PluginProcessor& processor, MorphFX::ParameterId id, float value)
{
    if (auto* parameter =
            processor.getValueTreeState().getParameter(PluginProcessor::parameterId(id)))
    {
        parameter->setValueNotifyingHost(MorphFX::normaliseParameter(id, value));
    }
}

float programValue(PluginProcessor& processor, MorphFX::ParameterId id, char side)
{
    return processor.getValueTreeState()
        .getRawParameterValue(PluginProcessor::programParameterId(id, side))
        ->load();
}

float morphValue(PluginProcessor& processor, MorphFX::ParameterId id)
{
    return processor.getValueTreeState().getRawParameterValue(PluginProcessor::parameterId(id))->load();
}

/// One end's Modern value. The Modern ids are addressed like program parameters in the host.
float modernValue(PluginProcessor& processor, MorphFX::ParameterId id, char side)
{
    return processor.getValueTreeState()
        .getRawParameterValue(PluginProcessor::programParameterId(id, side))
        ->load();
}

std::array<float, kValueCount> snapshot(PluginProcessor& processor)
{
    std::array<float, kValueCount> values{};
    for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
    {
        values[i] = programValue(processor, PluginProcessor::kProgramParameters[i], 'a');
        values[PluginProcessor::kProgramParameterCount + i] =
            programValue(processor, PluginProcessor::kProgramParameters[i], 'b');
    }
    return values;
}

bool unchanged(PluginProcessor& processor, const std::array<float, kValueCount>& before)
{
    const std::array<float, kValueCount> after = snapshot(processor);
    for (std::size_t i = 0; i < kValueCount; ++i)
    {
        if (!sameValue(before[i], after[i]))
        {
            return false;
        }
    }
    return true;
}

juce::var documentFrom(const juce::String& text)
{
    return juce::JSON::parse(text);
}

juce::String textOf(const juce::var& document)
{
    return juce::JSON::toString(document, false);
}

juce::var parametersOf(const juce::var& document)
{
    return document.getProperty("parameters", {});
}

juce::var sideOf(const juce::var& document, char side)
{
    return parametersOf(document).getProperty(side == 'a' ? "a" : "b", {});
}

double numberProperty(const juce::var& object, const char* name)
{
    return static_cast<double>(object.getProperty(juce::Identifier(name), {}));
}

} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;

    int failures = 0;
    const auto check = [&failures](bool condition, const juce::String& what) {
        std::printf("[%s] %s\n", condition ? "PASS" : "FAIL", what.toRawUTF8());
        if (!condition)
        {
            ++failures;
        }
    };

    PluginProcessor processor;

    // The document's shape: one pair, the morph controls, and the names and version a reader
    // of any build can recognise. Both ends are complete - a preset is never a diff.
    const juce::var exported = documentFrom(processor.presetAsJson());
    check(exported.isObject(), "the export is a JSON object");
    check(exported.getProperty("schema", {}).toString() == MorphFX::PresetSchema::kDocumentName,
          "the document names the schema");
    check(static_cast<int>(numberProperty(exported, "version")) ==
              MorphFX::PresetSchema::kVersion,
          "the document carries the reader's version");
    check(exported.getProperty("mode", {}).toString() == MorphFX::PresetSchema::kModeClassic,
          "the document names Classic mode");
    check(exported.getProperty("end", {}).toString() == "pair",
          "a pair document says it is a pair");
    const juce::var exportedA = sideOf(exported, 'a');
    const juce::var exportedB = sideOf(exported, 'b');
    check(exportedA.isObject() && exportedB.isObject() &&
              exportedA.getDynamicObject()->getProperties().size() ==
                  static_cast<int>(PluginProcessor::kProgramParameterCount +
                                   PluginProcessor::kModernParameterCount) &&
              exportedB.getDynamicObject()->getProperties().size() ==
                  static_cast<int>(PluginProcessor::kProgramParameterCount +
                                   PluginProcessor::kModernParameterCount),
          "both ends carry every Classic and Modern value");
    const juce::var exportedMorph = exported.getProperty("morph", {});
    check(exportedMorph.isObject() && !exportedMorph.getProperty("position", {}).isVoid() &&
              !exportedMorph.getProperty("curve", {}).isVoid() &&
              !exportedMorph.getProperty("durationMs", {}).isVoid() &&
              !exportedMorph.getProperty("beats", {}).isVoid(),
          "the morph's numbers are in the document, both durations among them");
    check(exportedMorph.getProperty("curveFamily", {}).isInt() &&
              static_cast<int>(numberProperty(exportedMorph, "curveFamily")) == 0,
          "the document names the curve family, Power by default");
    const juce::var exportedSequencer = exportedMorph.getProperty("sequencer", {});
    const juce::var exportedSteps = exportedSequencer.getProperty("steps", {});
    check(exportedSequencer.isObject() && exportedSteps.isArray() &&
              exportedSteps.getArray() != nullptr &&
              exportedSteps.getArray()->size() ==
                  static_cast<int>(PluginProcessor::kSequencerStepCount),
          "the document carries the sequencer's eight-step pattern");

    // A spread of values, then a full round trip: every parameter, not only the ones this
    // test moved, because a writer that dropped one value would still pass a spot check.
    writeProgram(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', 123.5f);
    writeProgram(processor, MorphFX::ParameterId::FeedbackB, 'b', 0.25f);
    writeProgram(processor, MorphFX::ParameterId::EnvelopeDestination, 'a', 5.0f);
    writeProgram(processor, MorphFX::ParameterId::Mix, 'b', 0.75f);
    writeMorph(processor, MorphFX::ParameterId::MorphPosition, 0.3f);
    writeMorph(processor, MorphFX::ParameterId::MorphCurve, 0.2f);
    writeMorph(processor, MorphFX::ParameterId::MorphDurationMs, 800.0f);

    const std::array<float, kValueCount> savedValues = snapshot(processor);
    const float savedPosition = morphValue(processor, MorphFX::ParameterId::MorphPosition);
    const float savedCurve = morphValue(processor, MorphFX::ParameterId::MorphCurve);
    const float savedDuration = morphValue(processor, MorphFX::ParameterId::MorphDurationMs);
    const juce::String savedText = processor.presetAsJson();

    // The writer's numbers are the values the parameters actually hold, not the ones the test
    // asked for: a parameter snaps to its own resolution, and the document must carry that.
    const juce::var savedDocument = documentFrom(savedText);
    check(sameValue(static_cast<float>(numberProperty(sideOf(savedDocument, 'a'), "a0")),
                    savedValues[0]) &&
              sameValue(static_cast<float>(numberProperty(sideOf(savedDocument, 'b'), "b3")),
                        savedValues[PluginProcessor::kProgramParameterCount + 3]),
          "the document carries the values the parameters hold");

    // Applying the document is whole-document: the pair, all three morph controls, and no
    // bank pairing or program index that describes something else.
    processor.setCurrentProgram(1);
    processor.selectRegister('a', 5);
    juce::String error;
    check(processor.applyPresetJson(savedText, error), "a saved document imports");
    check(unchanged(processor, savedValues) &&
              sameValue(morphValue(processor, MorphFX::ParameterId::MorphPosition), savedPosition) &&
              sameValue(morphValue(processor, MorphFX::ParameterId::MorphCurve), savedCurve) &&
              sameValue(morphValue(processor, MorphFX::ParameterId::MorphDurationMs),
                        savedDuration),
          "every parameter and all three morph controls come back");
    check(processor.getRegisterForSide('a') == -1 && processor.getRegisterForSide('b') == -1,
          "an imported pair is not a register pairing");
    check(processor.getCurrentProgram() == 1, "an import leaves the host's program index alone");

    // The curve family (schema version 8). The shape a morph plays through is part of the
    // sound, so a Smooth pair exports as Smooth; the document holds the family the engine
    // resolves to rather than the host's raw value, so a fractional control still writes a
    // choice, and a document that predates the control is Power - the only curve its build had.
    {
        writeMorph(processor, MorphFX::ParameterId::MorphCurveType, 1.0f);
        const juce::String smoothDocument = processor.presetAsJson();
        check(static_cast<int>(numberProperty(
                  documentFrom(smoothDocument).getProperty("morph", {}), "curveFamily")) == 1,
              "a Smooth pair writes a Smooth family");

        writeMorph(processor, MorphFX::ParameterId::MorphCurveType, 0.0f);
        juce::String reason;
        check(processor.applyPresetJson(smoothDocument, reason) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::MorphCurveType), 1.0f),
              "the curve family round trips through the document");

        writeMorph(processor, MorphFX::ParameterId::MorphCurveType, 0.5f);
        check(static_cast<int>(numberProperty(
                  documentFrom(processor.presetAsJson()).getProperty("morph", {}),
                  "curveFamily")) == 1,
              "a fractional family writes the family the engine plays");

        writeMorph(processor, MorphFX::ParameterId::MorphCurveType, 1.0f);
        juce::var older = documentFrom(smoothDocument);
        older.getDynamicObject()->setProperty("version",
                                              MorphFX::PresetSchema::kCurveFamilyVersion - 1);
        older.getProperty("morph", {}).getDynamicObject()->removeProperty(
            juce::Identifier("curveFamily"));
        check(processor.applyPresetJson(textOf(older), reason) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::MorphCurveType), 0.0f),
              "a version-7 document loads: the curve family is Power");

        // From version 8 the field is required, so a current document without it is refused by
        // name like every other required value - the version gate is not a licence to omit it.
        juce::var missing = documentFrom(smoothDocument);
        missing.getProperty("morph", {}).getDynamicObject()->removeProperty(
            juce::Identifier("curveFamily"));
        check(!processor.applyPresetJson(textOf(missing), reason) &&
                  reason.contains("curveFamily"),
              "a version-8 document without a curve family is refused by name");

        writeMorph(processor, MorphFX::ParameterId::MorphCurveType, 0.0f);
    }

    // The beat length (schema version 10). A musical duration is the pair's, not the project's,
    // so a preset carries it beside the milliseconds; and a glide obeys the milliseconds when
    // the count is 0, which is what a document written before the control means.
    {
        writeMorph(processor, MorphFX::ParameterId::MorphDurationBeats, 4.0f);
        writeMorph(processor, MorphFX::ParameterId::MorphDurationMs, 900.0f);
        const float storedBeats = morphValue(processor, MorphFX::ParameterId::MorphDurationBeats);
        const float storedMs = morphValue(processor, MorphFX::ParameterId::MorphDurationMs);
        const juce::String beatsText = processor.presetAsJson();
        const juce::var beatsDocument = documentFrom(beatsText);
        const juce::var beatsMorph = beatsDocument.getProperty("morph", {});
        check(!beatsMorph.getProperty("beats", {}).isVoid() &&
                  sameValue(static_cast<float>(numberProperty(beatsMorph, "beats")),
                            storedBeats) &&
                  sameValue(static_cast<float>(numberProperty(beatsMorph, "durationMs")),
                            storedMs),
              "a pair with a beat length writes it beside the millisecond duration");

        // Round trip: both durations come back, not only the one the pair names.
        writeMorph(processor, MorphFX::ParameterId::MorphDurationBeats, 0.0f);
        writeMorph(processor, MorphFX::ParameterId::MorphDurationMs, 250.0f);
        juce::String reason;
        check(processor.applyPresetJson(beatsText, reason) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::MorphDurationBeats),
                            storedBeats) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::MorphDurationMs),
                            storedMs),
              "the beat length round trips through the document");

        // A document written before the field is a millisecond glide: 0 is the count it had.
        juce::var older = documentFrom(beatsText);
        older.getDynamicObject()->setProperty("version", MorphFX::PresetSchema::kBeatsVersion - 1);
        older.getProperty("morph", {}).getDynamicObject()->removeProperty(
            juce::Identifier("beats"));
        writeMorph(processor, MorphFX::ParameterId::MorphDurationBeats, 3.0f);
        juce::String olderReason;
        check(processor.applyPresetJson(textOf(older), olderReason) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::MorphDurationBeats),
                            0.0f) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::MorphDurationMs),
                            storedMs),
              "a version-9 document loads with the millisecond duration");

        // From version 10 the field is required, like every other value in the morph block.
        juce::var missing = documentFrom(beatsText);
        missing.getProperty("morph", {}).getDynamicObject()->removeProperty(
            juce::Identifier("beats"));
        check(!processor.applyPresetJson(textOf(missing), olderReason) &&
                  olderReason.contains("beats"),
              "a version-10 document without a beat length is refused by name");

        // Past the control's range there is no value to reopen, so it is refused, not clamped.
        juce::var tooMany = documentFrom(beatsText);
        tooMany.getProperty("morph", {}).getDynamicObject()->setProperty("beats", 64.0);
        check(!processor.applyPresetJson(textOf(tooMany), olderReason) &&
                  olderReason.contains("beats"),
              "a beat length past the control's range is refused");

        writeMorph(processor, MorphFX::ParameterId::MorphDurationBeats, 0.0f);
        writeMorph(processor, MorphFX::ParameterId::MorphDurationMs, 800.0f);
    }

    // The morph sequencer (schema version 12). A pattern is the pair's like the axis, so it
    // travels in the pair document: the switch, the step length and the eight Positions all
    // come back, and a document that predates the sequencer translates to off - the state in
    // which it played.
    {
        const auto stepId = [](std::size_t i) {
            return static_cast<MorphFX::ParameterId>(
                static_cast<std::uint32_t>(MorphFX::ParameterId::SequencerStep1) +
                static_cast<std::uint32_t>(i));
        };

        writeMorph(processor, MorphFX::ParameterId::SequencerOn, 1.0f);
        writeMorph(processor, MorphFX::ParameterId::SequencerLengthBeats, 2.0f);
        for (std::size_t i = 0; i < PluginProcessor::kSequencerStepCount; ++i)
        {
            writeMorph(processor, stepId(i), static_cast<float>(i) / 8.0f);
        }

        const juce::String sequencerText = processor.presetAsJson();
        const juce::var sequencerMorph = documentFrom(sequencerText).getProperty("morph", {});
        const juce::var sequencer = sequencerMorph.getProperty("sequencer", {});
        const juce::Array<juce::var>* const steps =
            sequencer.getProperty("steps", {}).getArray();
        bool written = sequencer.isObject() &&
                       static_cast<int>(numberProperty(sequencer, "on")) == 1 &&
                       sameValue(static_cast<float>(numberProperty(sequencer, "lengthBeats")),
                                 2.0f) &&
                       steps != nullptr &&
                       steps->size() == static_cast<int>(PluginProcessor::kSequencerStepCount);
        const int stepCount = static_cast<int>(PluginProcessor::kSequencerStepCount);
        for (int i = 0; written && i < stepCount; ++i)
        {
            written = sameValue(static_cast<float>(steps->getReference(i)),
                                static_cast<float>(i) / 8.0f);
        }
        check(written, "a pair writes the sequencer's switch, step length and eight steps");

        // Round trip from a pattern the pair is not playing: every step comes back, not only
        // the first one the switch would play.
        writeMorph(processor, MorphFX::ParameterId::SequencerOn, 0.0f);
        writeMorph(processor, MorphFX::ParameterId::SequencerLengthBeats, 0.5f);
        for (std::size_t i = 0; i < PluginProcessor::kSequencerStepCount; ++i)
        {
            writeMorph(processor, stepId(i), 1.0f - static_cast<float>(i) / 8.0f);
        }
        juce::String reason;
        bool restored = processor.applyPresetJson(sequencerText, reason);
        for (std::size_t i = 0; restored && i < PluginProcessor::kSequencerStepCount; ++i)
        {
            restored =
                sameValue(morphValue(processor, stepId(i)), static_cast<float>(i) / 8.0f);
        }
        check(restored &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::SequencerOn), 1.0f) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::SequencerLengthBeats),
                            2.0f),
              "the sequencer's pattern round trips through the document");

        // The page offers divisions while the field stores beats: a value between two choices
        // is written as the nearest one, so an exported document holds a division even after
        // an automation lane left the parameter between them. 1.3 beats is nearest 1 (a
        // quarter note).
        writeMorph(processor, MorphFX::ParameterId::SequencerOn, 1.0f);
        writeMorph(processor, MorphFX::ParameterId::SequencerLengthBeats, 1.3f);
        const juce::var snapped = documentFrom(processor.presetAsJson());
        const juce::var snappedSequencer =
            snapped.getProperty("morph", {}).getProperty("sequencer", {});
        check(sameValue(static_cast<float>(numberProperty(snappedSequencer, "lengthBeats")),
                        1.0f),
              "a step length between divisions is written as the nearest one");

        // And a document holding such a value reads back as that division too, so a
        // hand-edited or older file lands on a note value instead of an unpickable fraction.
        juce::var between = documentFrom(sequencerText);
        between.getProperty("morph", {})
            .getDynamicObject()
            ->getProperty("sequencer")
            .getDynamicObject()
            ->setProperty("lengthBeats", 1.3);
        check(processor.applyPresetJson(textOf(between), reason) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::SequencerLengthBeats),
                            1.0f),
              "a document's step length between divisions loads as the nearest one");

        // A version-11 document has no pattern, and off is the state it played in.
        juce::var older = documentFrom(sequencerText);
        older.getDynamicObject()->setProperty("version",
                                              MorphFX::PresetSchema::kSequencerVersion - 1);
        older.getProperty("morph", {}).getDynamicObject()->removeProperty(
            juce::Identifier("sequencer"));
        writeMorph(processor, MorphFX::ParameterId::SequencerOn, 1.0f);
        writeMorph(processor, MorphFX::ParameterId::SequencerLengthBeats, 4.0f);
        check(processor.applyPresetJson(textOf(older), reason) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::SequencerOn), 0.0f) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::SequencerLengthBeats),
                            1.0f),
              "a version-11 document loads with the sequencer off and a one-beat step");

        // From version 12 the block is required, so a current document without it is refused
        // by name like every other required value.
        juce::var missing = documentFrom(sequencerText);
        missing.getProperty("morph", {}).getDynamicObject()->removeProperty(
            juce::Identifier("sequencer"));
        check(!processor.applyPresetJson(textOf(missing), reason) &&
                  reason.contains("sequencer"),
              "a version-12 document without a sequencer block is refused by name");

        // Seven steps are a different pattern, not a shorter one: the reader refuses rather
        // than padding the eighth with a value nobody wrote.
        juce::var shortPattern = documentFrom(sequencerText);
        shortPattern.getProperty("morph", {})
            .getDynamicObject()
            ->getProperty("sequencer")
            .getDynamicObject()
            ->getProperty("steps")
            .getArray()
            ->remove(static_cast<int>(PluginProcessor::kSequencerStepCount) - 1);
        check(!processor.applyPresetJson(textOf(shortPattern), reason) &&
                  reason.contains("steps"),
              "a pattern that does not name eight steps is refused");

        writeMorph(processor, MorphFX::ParameterId::SequencerOn, 0.0f);
    }

    // The echo rhythm gate (schema version 22). A pattern belongs to the pair like the
    // sequencer's, so a pair document carries the switch, the step division and the eight
    // on/off steps; a version-21 document reads the default off pattern, a current document
    // without the block is refused by name, and a one-end document carries none.
    {
        const bool pattern[PluginProcessor::kEchoGateStepCount] = {true, true, false, true,
                                                                   false, false, true, true};
        const bool defaultPattern[PluginProcessor::kEchoGateStepCount] = {
            true, false, true, false, true, false, true, false};
        const auto stepId = [](std::size_t index) {
            return static_cast<MorphFX::ParameterId>(
                static_cast<std::uint32_t>(MorphFX::ParameterId::EchoGateStep1) +
                static_cast<std::uint32_t>(index));
        };
        const auto writeSteps = [&](const auto& valueAt) {
            for (std::size_t i = 0; i < PluginProcessor::kEchoGateStepCount; ++i)
            {
                writeMorph(processor, stepId(i), valueAt(i));
            }
        };
        const auto gateMatches = [&](const bool* expected, bool on, float length) {
            const float storedOn = morphValue(processor, MorphFX::ParameterId::EchoGateOn);
            bool matches =
                sameValue(storedOn, on ? 1.0f : 0.0f) &&
                sameValue(morphValue(processor,
                                     MorphFX::ParameterId::EchoGateLengthBeats),
                          length);
            for (std::size_t i = 0; i < PluginProcessor::kEchoGateStepCount; ++i)
            {
                matches = matches &&
                          sameValue(morphValue(processor, stepId(i)),
                                    expected[i] ? 1.0f : 0.0f);
            }
            return matches;
        };

        writeMorph(processor, MorphFX::ParameterId::EchoGateOn, 1.0f);
        writeMorph(processor, MorphFX::ParameterId::EchoGateLengthBeats, 1.0f);
        writeSteps([&](std::size_t i) { return pattern[i] ? 1.0f : 0.0f; });
        const juce::String gateText = processor.presetAsJson();
        const juce::var gateDocument = documentFrom(gateText);
        const juce::var echoGate = gateDocument.getProperty("echoGate", {});
        const juce::Array<juce::var>* const steps =
            echoGate.getProperty("steps", {}).getArray();
        bool shape = echoGate.isObject() &&
                     static_cast<int>(numberProperty(echoGate, "on")) == 1 &&
                     sameValue(static_cast<float>(numberProperty(echoGate, "lengthBeats")),
                               1.0f) &&
                     steps != nullptr &&
                     steps->size() == static_cast<int>(PluginProcessor::kEchoGateStepCount);
        if (shape)
        {
            for (std::size_t i = 0; i < PluginProcessor::kEchoGateStepCount; ++i)
            {
                shape = shape &&
                        sameValue(static_cast<float>(steps->getReference(static_cast<int>(i))),
                                  pattern[i] ? 1.0f : 0.0f);
            }
        }
        check(shape, "a pair writes its echo gate pattern");

        writeMorph(processor, MorphFX::ParameterId::EchoGateOn, 0.0f);
        writeMorph(processor, MorphFX::ParameterId::EchoGateLengthBeats, 0.5f);
        writeSteps([](std::size_t) { return 0.0f; });
        juce::String reason;
        check(processor.applyPresetJson(gateText, reason) &&
                  gateMatches(pattern, true, 1.0f),
              "the echo gate pattern round trips through the document");

        juce::var older = documentFrom(gateText);
        older.getDynamicObject()->setProperty("version",
                                              MorphFX::PresetSchema::kEchoGateVersion - 1);
        older.getDynamicObject()->removeProperty(juce::Identifier("echoGate"));
        writeMorph(processor, MorphFX::ParameterId::EchoGateOn, 1.0f);
        writeMorph(processor, MorphFX::ParameterId::EchoGateLengthBeats, 2.0f);
        writeSteps([](std::size_t) { return 0.0f; });
        check(processor.applyPresetJson(textOf(older), reason) &&
                  gateMatches(defaultPattern, false, 0.5f),
              "a version-21 document loads with the echo gate off and its default pattern");

        juce::var missing = documentFrom(gateText);
        missing.getDynamicObject()->removeProperty(juce::Identifier("echoGate"));
        check(!processor.applyPresetJson(textOf(missing), reason) &&
                  reason.contains("echoGate"),
              "a version-22 document without an echo gate block is refused by name");

        juce::var shortGate = documentFrom(gateText);
        shortGate.getProperty("echoGate", {})
            .getDynamicObject()
            ->getProperty("steps")
            .getArray()
            ->remove(static_cast<int>(PluginProcessor::kEchoGateStepCount) - 1);
        check(!processor.applyPresetJson(textOf(shortGate), reason) &&
                  reason.contains("steps"),
              "an echo gate pattern that does not name eight steps is refused");

        writeMorph(processor, MorphFX::ParameterId::EchoGateOn, 1.0f);
        writeMorph(processor, MorphFX::ParameterId::EchoGateLengthBeats, 1.0f);
        writeSteps([&](std::size_t i) { return pattern[i] ? 1.0f : 0.0f; });
        const juce::String endText = processor.endAsJson('a');
        check(documentFrom(endText).getProperty("echoGate", {}).isVoid(),
              "a one-end document carries no echo gate");
        writeMorph(processor, MorphFX::ParameterId::EchoGateOn, 0.0f);
        writeMorph(processor, MorphFX::ParameterId::EchoGateLengthBeats, 0.5f);
        writeSteps([&](std::size_t i) { return defaultPattern[i] ? 1.0f : 0.0f; });
        juce::String endReason;
        check(processor.applyPresetJson(endText, endReason) &&
                  gateMatches(defaultPattern, false, 0.5f),
              "a one-end import leaves the pair's echo gate alone");

        writeMorph(processor, MorphFX::ParameterId::EchoGateOn, 0.0f);
        writeMorph(processor, MorphFX::ParameterId::EchoGateLengthBeats, 0.5f);
        writeSteps([](std::size_t i) { return i % 2 == 0 ? 1.0f : 0.0f; });
    }

    // The reverse amounts (schema version 23). Each physical echo path has its own amount;
    // a pair document writes both, a one-end document carries only its own side, and an
    // older document translates to forward on both paths.
    {
        writeMorph(processor, MorphFX::ParameterId::ReverseA, 0.35f);
        writeMorph(processor, MorphFX::ParameterId::ReverseB, 0.8f);
        const float storedA = morphValue(processor, MorphFX::ParameterId::ReverseA);
        const float storedB = morphValue(processor, MorphFX::ParameterId::ReverseB);
        const juce::String reverseText = processor.presetAsJson();
        const juce::var reverseDocument = documentFrom(reverseText);
        const juce::var reverse = reverseDocument.getProperty("reverse", {});
        check(reverse.isObject() &&
                  sameValue(static_cast<float>(numberProperty(reverse, "a")), storedA) &&
                  sameValue(static_cast<float>(numberProperty(reverse, "b")), storedB),
              "a pair writes its reverse amounts");

        writeMorph(processor, MorphFX::ParameterId::ReverseA, 0.0f);
        writeMorph(processor, MorphFX::ParameterId::ReverseB, 0.0f);
        juce::String reason;
        check(processor.applyPresetJson(reverseText, reason) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::ReverseA), storedA) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::ReverseB), storedB),
              "the reverse amounts round trip through the document");

        juce::var older = documentFrom(reverseText);
        older.getDynamicObject()->setProperty("version",
                                              MorphFX::PresetSchema::kReverseVersion - 1);
        older.getDynamicObject()->removeProperty(juce::Identifier("reverse"));
        writeMorph(processor, MorphFX::ParameterId::ReverseA, 1.0f);
        writeMorph(processor, MorphFX::ParameterId::ReverseB, 1.0f);
        check(processor.applyPresetJson(textOf(older), reason) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::ReverseA), 0.0f) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::ReverseB), 0.0f),
              "a version-22 document loads both reverse amounts as 0");

        juce::var missing = documentFrom(reverseText);
        missing.getDynamicObject()->removeProperty(juce::Identifier("reverse"));
        check(!processor.applyPresetJson(textOf(missing), reason) &&
                  reason.contains("reverse"),
              "a version-23 pair without a reverse object is refused by name");

        juce::var missingSide = documentFrom(reverseText);
        missingSide.getProperty("reverse", {})
            .getDynamicObject()
            ->removeProperty(juce::Identifier("a"));
        check(!processor.applyPresetJson(textOf(missingSide), reason) &&
                  reason.contains("reverse.a"),
              "a pair reverse object without a is refused by name");
        missingSide = documentFrom(reverseText);
        missingSide.getProperty("reverse", {})
            .getDynamicObject()
            ->removeProperty(juce::Identifier("b"));
        check(!processor.applyPresetJson(textOf(missingSide), reason) &&
                  reason.contains("reverse.b"),
              "a pair reverse object without b is refused by name");

        juce::var outside = documentFrom(reverseText);
        outside.getProperty("reverse", {})
            .getDynamicObject()
            ->setProperty("a", 1.25);
        check(!processor.applyPresetJson(textOf(outside), reason) &&
                  reason.contains("reverse.a"),
              "a reverse amount outside 0 to 1 is refused by name");

        writeMorph(processor, MorphFX::ParameterId::ReverseA, 0.65f);
        writeMorph(processor, MorphFX::ParameterId::ReverseB, 0.2f);
        const juce::String endText = processor.endAsJson('a');
        const juce::var endDocument = documentFrom(endText);
        const juce::var endReverse = endDocument.getProperty("reverse", {});
        check(endReverse.isObject() &&
                  sameValue(static_cast<float>(numberProperty(endReverse, "a")),
                            morphValue(processor, MorphFX::ParameterId::ReverseA)) &&
                  endReverse.getProperty("b", {}).isVoid(),
              "a one-end document carries only its own reverse side");

        writeMorph(processor, MorphFX::ParameterId::ReverseA, 0.1f);
        writeMorph(processor, MorphFX::ParameterId::ReverseB, 0.9f);
        juce::String endReason;
        check(processor.applyPresetJson(endText, endReason) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::ReverseA), 0.65f) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::ReverseB), 0.9f),
              "a one-end import writes its own side and leaves the other end's reverse alone");

        juce::var missingEndSide = documentFrom(endText);
        missingEndSide.getProperty("reverse", {})
            .getDynamicObject()
            ->removeProperty(juce::Identifier("a"));
        check(!processor.applyPresetJson(textOf(missingEndSide), reason) &&
                  reason.contains("reverse.a"),
              "a one-end document without its own reverse side is refused by name");

        writeMorph(processor, MorphFX::ParameterId::ReverseA, 0.4f);
        writeMorph(processor, MorphFX::ParameterId::ReverseB, 0.7f);
        const juce::String bText = processor.endAsJson('b');
        const juce::var bReverse = documentFrom(bText).getProperty("reverse", {});
        check(bReverse.isObject() && bReverse.getProperty("a", {}).isVoid() &&
                  sameValue(static_cast<float>(numberProperty(bReverse, "b")), 0.7f),
              "a B-end document carries only the B reverse side");

        writeMorph(processor, MorphFX::ParameterId::ReverseA, 0.0f);
        writeMorph(processor, MorphFX::ParameterId::ReverseB, 0.0f);
    }

    // The pair's duck depth (schema version 13). Freeze and the previews are performance
    // actions, so a preset carries neither; the duck is a depth the patch is played at, like
    // Mix, so it travels. One wet return means one value, which is why it sits beside the
    // axis rather than in either end's block.
    {
        writeMorph(processor, MorphFX::ParameterId::Ducking, 0.6f);
        const float storedDuck = morphValue(processor, MorphFX::ParameterId::Ducking);
        const juce::String duckText = processor.presetAsJson();
        const juce::var duckDocument = documentFrom(duckText);
        check(!duckDocument.getProperty("ducking", {}).isVoid() &&
                  sameValue(static_cast<float>(numberProperty(duckDocument, "ducking")),
                            storedDuck),
              "a pair writes its duck depth");

        // Round trip from a pair that does not duck, so a reader that ignored the field
        // would leave the 0 it was given rather than pass on the value it had.
        writeMorph(processor, MorphFX::ParameterId::Ducking, 0.0f);
        juce::String reason;
        check(processor.applyPresetJson(duckText, reason) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::Ducking), storedDuck),
              "the duck depth round trips through the document");

        // A version-12 document has no duck: it was written by a build that could not duck,
        // and 0 is the depth such a patch plays at.
        juce::var older = documentFrom(duckText);
        older.getDynamicObject()->setProperty("version",
                                              MorphFX::PresetSchema::kDuckingVersion - 1);
        older.getDynamicObject()->removeProperty(juce::Identifier("ducking"));
        writeMorph(processor, MorphFX::ParameterId::Ducking, 1.0f);
        check(processor.applyPresetJson(textOf(older), reason) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::Ducking), 0.0f),
              "a version-12 document loads with no duck");

        // From version 13 the field is required, so a current document without it is
        // refused by name like every other required value.
        juce::var missing = documentFrom(duckText);
        missing.getDynamicObject()->removeProperty(juce::Identifier("ducking"));
        check(!processor.applyPresetJson(textOf(missing), reason) &&
                  reason.contains("ducking"),
              "a version-13 document without a duck depth is refused by name");

        // A one-end document is one end's, so it carries none and its import leaves the
        // pair's depth where it was.
        writeMorph(processor, MorphFX::ParameterId::Ducking, 0.75f);
        const juce::String endText = processor.endAsJson('a');
        check(documentFrom(endText).getProperty("ducking", {}).isVoid(),
              "a one-end document carries no duck depth");
        writeMorph(processor, MorphFX::ParameterId::Ducking, 0.25f);
        juce::String endReason;
        check(processor.applyPresetJson(endText, endReason) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::Ducking), 0.25f),
              "a one-end import leaves the pair's duck alone");

        writeMorph(processor, MorphFX::ParameterId::Ducking, 0.0f);
    }

    // The wet tilt (schema version 16). It is a tone the patch is played through, like the
    // duck's depth, so the document carries it: one wet return means one value, which is why it
    // sits beside the axis rather than in either end's block. The output trim beside it stays
    // the session's, because the level a session monitors at is not the sound.
    {
        writeMorph(processor, MorphFX::ParameterId::WetTilt, 0.6f);
        const float storedTilt = morphValue(processor, MorphFX::ParameterId::WetTilt);
        const juce::String tiltText = processor.presetAsJson();
        const juce::var tiltDocument = documentFrom(tiltText);
        check(!tiltDocument.getProperty("wetTilt", {}).isVoid() &&
                  sameValue(static_cast<float>(numberProperty(tiltDocument, "wetTilt")),
                            storedTilt),
              "a pair writes its wet tilt");

        // Round trip from a flat pair, so a reader that ignored the field would leave the 0 it
        // was given rather than pass on the value it had.
        writeMorph(processor, MorphFX::ParameterId::WetTilt, 0.0f);
        juce::String reason;
        check(processor.applyPresetJson(tiltText, reason) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::WetTilt), storedTilt),
              "the wet tilt round trips through the document");

        // A document written before the tilt has none: its build returned a flat wet, and 0 is
        // the tone such a patch plays at.
        juce::var older = documentFrom(tiltText);
        older.getDynamicObject()->setProperty("version",
                                              MorphFX::PresetSchema::kWetTiltVersion - 1);
        older.getDynamicObject()->removeProperty(juce::Identifier("wetTilt"));
        writeMorph(processor, MorphFX::ParameterId::WetTilt, 1.0f);
        check(processor.applyPresetJson(textOf(older), reason) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::WetTilt), 0.0f),
              "the version before the tilt loads with a flat wet");

        // From the tilt's version the field is required, so a current document without it is
        // refused by name like every other required value.
        juce::var missing = documentFrom(tiltText);
        missing.getDynamicObject()->removeProperty(juce::Identifier("wetTilt"));
        check(!processor.applyPresetJson(textOf(missing), reason) &&
                  reason.contains("wetTilt"),
              "a current document without a wet tilt is refused by name");

        // A one-end document is one end's, so it carries none and its import leaves the pair's
        // tilt where it was.
        writeMorph(processor, MorphFX::ParameterId::WetTilt, 0.6f);
        const juce::String endText = processor.endAsJson('a');
        check(documentFrom(endText).getProperty("wetTilt", {}).isVoid(),
              "a one-end document carries no wet tilt");
        writeMorph(processor, MorphFX::ParameterId::WetTilt, -0.25f);
        juce::String endReason;
        check(processor.applyPresetJson(endText, endReason) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::WetTilt), -0.25f),
              "a one-end import leaves the pair's wet tilt alone");

        writeMorph(processor, MorphFX::ParameterId::WetTilt, 0.0f);
    }

    // The routing mode (schema version 14) is an end's, so it travels inside that end's block
    // like the rest of the program values. A document older than it carried none, and Stereo is
    // the routing its build played; from 14 the value is required like every other.
    {
        juce::String routingReason;
        writeProgram(processor, MorphFX::ParameterId::RoutingMode, 'a', 1.0f);
        writeProgram(processor, MorphFX::ParameterId::RoutingMode, 'b', 2.0f);
        const juce::String routingText = processor.presetAsJson();
        check(processor.applyPresetJson(routingText, routingReason) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::RoutingMode, 'a'),
                            1.0f) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::RoutingMode, 'b'),
                            2.0f),
              "each end's routing mode round trips through the document");

        juce::var older = documentFrom(routingText);
        older.getDynamicObject()->setProperty(
            "version", MorphFX::PresetSchema::kRoutingModeVersion - 1);
        const auto dropMode = [](const juce::var& end) {
            auto* const block = end.getDynamicObject();
            for (const char side : {'a', 'b'})
            {
                block->removeProperty(juce::Identifier(
                    PluginProcessor::programParameterId(
                        MorphFX::ParameterId::RoutingMode, side)));
            }
        };
        dropMode(sideOf(older, 'a'));
        dropMode(sideOf(older, 'b'));
        writeProgram(processor, MorphFX::ParameterId::RoutingMode, 'a', 2.0f);
        writeProgram(processor, MorphFX::ParameterId::RoutingMode, 'b', 1.0f);
        check(processor.applyPresetJson(textOf(older), routingReason) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::RoutingMode, 'a'),
                            0.0f) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::RoutingMode, 'b'),
                            0.0f),
              "a version-13 document reads each end as Stereo");

        const juce::String modeKeyA = PluginProcessor::programParameterId(
            MorphFX::ParameterId::RoutingMode, 'a');
        juce::var missing = documentFrom(routingText);
        missing.getDynamicObject()
            ->getProperty("parameters")
            .getDynamicObject()
            ->getProperty("a")
            .getDynamicObject()
            ->removeProperty(juce::Identifier(modeKeyA));
        check(!processor.applyPresetJson(textOf(missing), routingReason) &&
                  routingReason.contains(modeKeyA),
              "a version-14 document without a routing mode is refused by name");

        writeProgram(processor, MorphFX::ParameterId::RoutingMode, 'a', 0.0f);
        writeProgram(processor, MorphFX::ParameterId::RoutingMode, 'b', 0.0f);
    }

    // An end's diffusion (schema version 19) travels inside that end's block like the rest of
    // the program values. A document older than it carried none, and 0 - the bypass - is the
    // depth such a build played; from 19 the value is required like every other.
    {
        juce::String spreadReason;
        writeProgram(processor, MorphFX::ParameterId::Diffusion, 'a', 0.62f);
        writeProgram(processor, MorphFX::ParameterId::Diffusion, 'b', 0.25f);
        const juce::String spreadText = processor.presetAsJson();
        check(processor.applyPresetJson(spreadText, spreadReason) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::Diffusion, 'a'),
                            0.62f) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::Diffusion, 'b'),
                            0.25f),
              "each end's diffusion round trips through the document");

        juce::var older = documentFrom(spreadText);
        // The document the diffusion predates: version 18, the one before it arrived.
        older.getDynamicObject()->setProperty("version", 18);
        const auto dropDepth = [](const juce::var& end) {
            auto* const block = end.getDynamicObject();
            for (const char side : {'a', 'b'})
            {
                block->removeProperty(juce::Identifier(
                    PluginProcessor::programParameterId(MorphFX::ParameterId::Diffusion, side)));
            }
        };
        dropDepth(sideOf(older, 'a'));
        dropDepth(sideOf(older, 'b'));
        writeProgram(processor, MorphFX::ParameterId::Diffusion, 'a', 0.75f);
        writeProgram(processor, MorphFX::ParameterId::Diffusion, 'b', 0.75f);
        check(processor.applyPresetJson(textOf(older), spreadReason) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::Diffusion, 'a'),
                            0.0f) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::Diffusion, 'b'),
                            0.0f),
              "a version-18 document reads each end's diffusion as off");

        const juce::String depthKeyA = PluginProcessor::programParameterId(
            MorphFX::ParameterId::Diffusion, 'a');
        juce::var missing = documentFrom(spreadText);
        missing.getDynamicObject()
            ->getProperty("parameters")
            .getDynamicObject()
            ->getProperty("a")
            .getDynamicObject()
            ->removeProperty(juce::Identifier(depthKeyA));
        check(!processor.applyPresetJson(textOf(missing), spreadReason) &&
                  spreadReason.contains(depthKeyA),
              "a version-19 document without a diffusion depth is refused by name");

        writeProgram(processor, MorphFX::ParameterId::Diffusion, 'a', 0.0f);
        writeProgram(processor, MorphFX::ParameterId::Diffusion, 'b', 0.0f);
    }

    // An end's loop pitch (schema version 20) travels inside that end's block like the rest of
    // the program values. A document older than it carried none, and 0 - the bypass - is the
    // shift such a build played; from 20 the value is required like every other.
    {
        juce::String pitchReason;
        writeProgram(processor, MorphFX::ParameterId::LoopPitch, 'a', 7.0f);
        writeProgram(processor, MorphFX::ParameterId::LoopPitch, 'b', -5.0f);
        const juce::String pitchText = processor.presetAsJson();
        check(processor.applyPresetJson(pitchText, pitchReason) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::LoopPitch, 'a'),
                            7.0f) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::LoopPitch, 'b'),
                            -5.0f),
              "each end's loop pitch round trips through the document");

        juce::var older = documentFrom(pitchText);
        // The document loop pitch predates: version 19, the one before it arrived.
        older.getDynamicObject()->setProperty("version", 19);
        const auto dropPitch = [](const juce::var& end) {
            auto* const block = end.getDynamicObject();
            for (const char side : {'a', 'b'})
            {
                const juce::String key = PluginProcessor::programParameterId(
                    MorphFX::ParameterId::LoopPitch, side);
                block->removeProperty(juce::Identifier(key));
            }
        };
        dropPitch(sideOf(older, 'a'));
        dropPitch(sideOf(older, 'b'));
        writeProgram(processor, MorphFX::ParameterId::LoopPitch, 'a', 9.0f);
        writeProgram(processor, MorphFX::ParameterId::LoopPitch, 'b', 9.0f);
        check(processor.applyPresetJson(textOf(older), pitchReason) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::LoopPitch, 'a'),
                            0.0f) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::LoopPitch, 'b'),
                            0.0f),
              "a version-19 document reads each end's loop pitch as off");

        const juce::String pitchKeyA = PluginProcessor::programParameterId(
            MorphFX::ParameterId::LoopPitch, 'a');
        juce::var missingPitch = documentFrom(pitchText);
        missingPitch.getDynamicObject()
            ->getProperty("parameters")
            .getDynamicObject()
            ->getProperty("a")
            .getDynamicObject()
            ->removeProperty(juce::Identifier(pitchKeyA));
        check(!processor.applyPresetJson(textOf(missingPitch), pitchReason) &&
                  pitchReason.contains(pitchKeyA),
              "a version-20 document without a loop pitch is refused by name");

        writeProgram(processor, MorphFX::ParameterId::LoopPitch, 'a', 0.0f);
        writeProgram(processor, MorphFX::ParameterId::LoopPitch, 'b', 0.0f);
    }

    // 11a's loop colour (schema version 21) travels inside each end's block like the rest of
    // the program values. A version-20 document reads 0 at both ends, a version-21 document
    // without either key is refused by name, and a one-end document carries only its own key.
    {
        juce::String colourReason;
        writeProgram(processor, MorphFX::ParameterId::LoopColour, 'a', 0.75f);
        writeProgram(processor, MorphFX::ParameterId::LoopColour, 'b', 0.25f);
        const juce::String colourText = processor.presetAsJson();
        check(processor.applyPresetJson(colourText, colourReason) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::LoopColour, 'a'),
                            0.75f) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::LoopColour, 'b'),
                            0.25f),
              "each end's loop colour round trips through the document");

        juce::var older = documentFrom(colourText);
        older.getDynamicObject()->setProperty("version", 20);
        const auto dropColour = [](const juce::var& end) {
            auto* const block = end.getDynamicObject();
            for (const char side : {'a', 'b'})
            {
                block->removeProperty(juce::Identifier(
                    PluginProcessor::programParameterId(MorphFX::ParameterId::LoopColour,
                                                        side)));
            }
        };
        dropColour(sideOf(older, 'a'));
        dropColour(sideOf(older, 'b'));
        writeProgram(processor, MorphFX::ParameterId::LoopColour, 'a', 0.75f);
        writeProgram(processor, MorphFX::ParameterId::LoopColour, 'b', 0.75f);
        check(processor.applyPresetJson(textOf(older), colourReason) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::LoopColour, 'a'),
                            0.0f) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::LoopColour, 'b'),
                            0.0f),
              "a version-20 document reads each end's loop colour as Clean");

        for (const char side : {'a', 'b'})
        {
            const juce::String key = PluginProcessor::programParameterId(
                MorphFX::ParameterId::LoopColour, side);
            juce::var missing = documentFrom(colourText);
            missing.getDynamicObject()
                ->getProperty("parameters")
                .getDynamicObject()
                ->getProperty(side == 'a' ? "a" : "b")
                .getDynamicObject()
                ->removeProperty(juce::Identifier(key));
            check(!processor.applyPresetJson(textOf(missing), colourReason) &&
                      colourReason.contains(key),
                  "a version-21 document without either loop colour is refused by name");
        }

        writeProgram(processor, MorphFX::ParameterId::LoopColour, 'a', 0.75f);
        writeProgram(processor, MorphFX::ParameterId::LoopColour, 'b', 0.25f);
        const juce::String endText = processor.endAsJson('a');
        const juce::var endDocument = documentFrom(endText);
        const bool onlyOwnKey =
            endDocument.getProperty("end", {}).toString() == "a" &&
            endText.contains("\"a63\"") && !endText.contains("\"b63\"");
        writeProgram(processor, MorphFX::ParameterId::LoopColour, 'a', 0.0f);
        check(onlyOwnKey && processor.applyPresetJson(endText, colourReason) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::LoopColour, 'a'),
                            0.75f) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::LoopColour, 'b'),
                            0.25f),
              "a one-end document carries only its own loop colour key and leaves the other end");
        writeProgram(processor, MorphFX::ParameterId::LoopColour, 'a', 0.0f);
        writeProgram(processor, MorphFX::ParameterId::LoopColour, 'b', 0.0f);
    }

    // The end trim (schema version 15) is an end's, so it travels inside that end's block. A
    // document older than it carried none, and 0 dB - unity - is the level its build returned
    // at; from 15 the value is required like every other.
    {
        juce::String trimReason;
        writeProgram(processor, MorphFX::ParameterId::EndTrim, 'a', 6.0f);
        writeProgram(processor, MorphFX::ParameterId::EndTrim, 'b', -3.0f);
        const juce::String trimText = processor.presetAsJson();
        check(processor.applyPresetJson(trimText, trimReason) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::EndTrim, 'a'),
                            6.0f) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::EndTrim, 'b'),
                            -3.0f),
              "each end's trim round trips through the document");

        juce::var older = documentFrom(trimText);
        older.getDynamicObject()->setProperty("version",
                                             MorphFX::PresetSchema::kEndTrimVersion - 1);
        const auto dropTrim = [](const juce::var& end) {
            auto* const block = end.getDynamicObject();
            for (const char side : {'a', 'b'})
            {
                block->removeProperty(juce::Identifier(PluginProcessor::programParameterId(
                    MorphFX::ParameterId::EndTrim, side)));
            }
        };
        dropTrim(sideOf(older, 'a'));
        dropTrim(sideOf(older, 'b'));
        writeProgram(processor, MorphFX::ParameterId::EndTrim, 'a', 9.0f);
        writeProgram(processor, MorphFX::ParameterId::EndTrim, 'b', -9.0f);
        check(processor.applyPresetJson(textOf(older), trimReason) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::EndTrim, 'a'),
                            0.0f) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::EndTrim, 'b'), 0.0f),
              "a version-14 document reads each end as untrimmed");

        const juce::String trimKeyA = PluginProcessor::programParameterId(
            MorphFX::ParameterId::EndTrim, 'a');
        juce::var missing = documentFrom(trimText);
        missing.getDynamicObject()
            ->getProperty("parameters")
            .getDynamicObject()
            ->getProperty("a")
            .getDynamicObject()
            ->removeProperty(juce::Identifier(trimKeyA));
        check(!processor.applyPresetJson(textOf(missing), trimReason) &&
                  trimReason.contains(trimKeyA),
              "a version-15 document without a trim is refused by name");

        writeProgram(processor, MorphFX::ParameterId::EndTrim, 'a', 0.0f);
        writeProgram(processor, MorphFX::ParameterId::EndTrim, 'b', 0.0f);
    }

    // One end's own document (schema version 11). The axis and the other end are not the end's,
    // so an end document carries that end alone, and importing it writes that end alone - its
    // values, its routing and its module set - while the pair keeps its position and timing and
    // the other end keeps everything, including the register pairing it had.
    {
        // The block leaves the pair as it found it, so the translation checks that follow read
        // the values they wrote rather than this one's.
        const std::array<float, kValueCount> beforeBlock = snapshot(processor);
        std::array<float, PluginProcessor::kModernParameterCount> beforeModernA{};
        std::array<float, PluginProcessor::kModernParameterCount> beforeModernB{};
        for (std::size_t i = 0; i < PluginProcessor::kModernParameterCount; ++i)
        {
                        beforeModernA[i] =
                modernValue(processor, PluginProcessor::kModernParameters[i], 'a');
            beforeModernB[i] =
                modernValue(processor, PluginProcessor::kModernParameters[i], 'b');
        }
        const float beforePosition = morphValue(processor, MorphFX::ParameterId::MorphPosition);
        const float beforeCurve = morphValue(processor, MorphFX::ParameterId::MorphCurve);
        const float beforeDuration =
            morphValue(processor, MorphFX::ParameterId::MorphDurationMs);
        const float beforeBeats =
            morphValue(processor, MorphFX::ParameterId::MorphDurationBeats);
        const float beforeFamily = morphValue(processor, MorphFX::ParameterId::MorphCurveType);

        // Two ends that differ in every category the document carries: values, routing and set.
        MorphFX::GraphTopology shortSet;
        shortSet.add(MorphFX::ModuleType::DelayA);
        MorphFX::GraphTopology longSet = shortSet;
        longSet.add(MorphFX::ModuleType::Filter);

        processor.selectRegister('a', 5);
        processor.selectRegister('b', 6);
        writeProgram(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', 137.0f);
        writeProgram(processor, MorphFX::ParameterId::FeedbackB, 'a', 0.10f);
        writeProgram(processor, MorphFX::ParameterId::DelayTimeAMs, 'b', 411.0f);
        writeProgram(processor, MorphFX::ParameterId::FeedbackB, 'b', 0.60f);
        processor.setMatrixCell('a', 0, 2, 45);
        processor.setMatrixCell('b', 0, 2, -45);
        processor.setModuleSet('a', shortSet);
        processor.setModuleSet('b', longSet);

        const float exportedDelay =
            programValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a');
        const float exportedFeedback =
            programValue(processor, MorphFX::ParameterId::FeedbackB, 'a');
        const juce::String endText = processor.endAsJson('a');
        const juce::var endDocument = documentFrom(endText);
        check(endDocument.getProperty("end", {}).toString() == "a" &&
                  endDocument.getProperty("morph", {}).isVoid(),
              "an end document names its end and carries no morph block");
        check(!sideOf(endDocument, 'a').isVoid() && sideOf(endDocument, 'b').isVoid() &&
                  endDocument.getProperty("modules", {}).getProperty("b", {}).isVoid() &&
                  endDocument.getProperty("matrix", {}).getProperty("b", {}).isVoid(),
              "an end document carries that end alone");

        // The pair the end is loaded into: another A, a B that must not move, and a position
        // and timing that belong to the pair rather than to the end.
        writeProgram(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', 900.0f);
        writeProgram(processor, MorphFX::ParameterId::DelayTimeAMs, 'b', 222.0f);
        processor.setMatrixCell('a', 0, 2, -5);
        processor.setModuleSet('a', longSet);
        const float bDelay = programValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'b');
        const float bFeedback = programValue(processor, MorphFX::ParameterId::FeedbackB, 'b');
        writeMorph(processor, MorphFX::ParameterId::MorphPosition, 0.25f);
        writeMorph(processor, MorphFX::ParameterId::MorphDurationMs, 700.0f);
        writeMorph(processor, MorphFX::ParameterId::MorphDurationBeats, 2.0f);
        const float pairPosition = morphValue(processor, MorphFX::ParameterId::MorphPosition);
        const float pairDuration = morphValue(processor, MorphFX::ParameterId::MorphDurationMs);
        const float pairBeats = morphValue(processor, MorphFX::ParameterId::MorphDurationBeats);

        juce::String reason;
        check(processor.applyPresetJson(endText, reason) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                            exportedDelay) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::FeedbackB, 'a'),
                            exportedFeedback),
              "an end document loads into the end it names");
        check(sameValue(programValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'b'),
                        bDelay) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::FeedbackB, 'b'),
                            bFeedback) &&
                  processor.getMatrixCell('b', 0, 2) == -45 &&
                  processor.getMorphController().getTopologyB() == longSet,
              "the other end keeps its values, routing and set");
        check(processor.getMatrixCell('a', 0, 2) == 45 &&
                  processor.getMorphController().getTopologyA() == shortSet,
              "the loaded end brings its routing and module set");
        check(sameValue(morphValue(processor, MorphFX::ParameterId::MorphPosition), pairPosition) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::MorphDurationMs),
                            pairDuration) &&
                  sameValue(morphValue(processor, MorphFX::ParameterId::MorphDurationBeats),
                            pairBeats),
              "the pair's position and timing are left where they were");
        check(processor.getRegisterForSide('a') == -1 && processor.getRegisterForSide('b') == 6,
              "the loaded end leaves its register pairing; the other end keeps its own");

        // The same document naming B, and the B it lands on.
        const juce::String bText = processor.endAsJson('b');
        check(documentFrom(bText).getProperty("end", {}).toString() == "b",
              "an end document can name B");
        writeProgram(processor, MorphFX::ParameterId::DelayTimeAMs, 'b', 41.0f);
        juce::String bReason;
        check(processor.applyPresetJson(bText, bReason) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'b'),
                            bDelay),
              "a B-end document loads into B");

        // Where a one-end document lands is the importer's choice, not the file's: `end`
        // records the side it was written from, so an A end can be written into B and a B end
        // into A without a copy step. The end the document does not name keeps everything.
        writeProgram(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', 611.0f);
        processor.setMatrixCell('a', 0, 2, -7);
        processor.setModuleSet('a', longSet);
        juce::String crossReason;
        check(processor.applyPresetJson(endText, crossReason, 'b') &&
                  sameValue(programValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'b'),
                            exportedDelay) &&
                  sameValue(programValue(processor, MorphFX::ParameterId::FeedbackB, 'b'),
                            exportedFeedback) &&
                  processor.getMatrixCell('b', 0, 2) == 45 &&
                  processor.getMorphController().getTopologyB() == shortSet,
              "an A-end document can be written into B with its routing and module set");
        check(sameValue(programValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        611.0f) &&
                  processor.getMatrixCell('a', 0, 2) == -7 &&
                  processor.getMorphController().getTopologyA() == longSet,
              "the end an A-end document does not name keeps its values, routing and set");

        juce::String backReason;
        check(processor.applyPresetJson(bText, backReason, 'a') &&
                  sameValue(programValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                            bDelay) &&
                  processor.getMatrixCell('a', 0, 2) == -45 &&
                  processor.getMorphController().getTopologyA() == longSet &&
                  sameValue(programValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'b'),
                            exportedDelay),
              "a B-end document can be written into A, and B keeps what it held");

        // The version gate: a current document states what it is. A document that names neither
        // the pair nor a side, or that omits the side it names, is refused by name.
        juce::var noEnd = documentFrom(processor.presetAsJson());
        noEnd.getDynamicObject()->removeProperty(juce::Identifier("end"));
        check(!processor.applyPresetJson(textOf(noEnd), reason) && reason.contains("end"),
              "a version-11 document without an end is refused by name");

        juce::var badEnd = documentFrom(endText);
        badEnd.getDynamicObject()->setProperty("end", "c");
        check(!processor.applyPresetJson(textOf(badEnd), reason) && reason.contains("end"),
              "an end that names no side is refused");

        juce::var missingSide = documentFrom(endText);
        missingSide.getProperty("parameters", {})
            .getDynamicObject()
            ->removeProperty(juce::Identifier("a"));
        check(!processor.applyPresetJson(textOf(missingSide), reason) &&
                  reason.contains("parameters.a"),
              "an end document without its end is refused by name");

        juce::String badDestinationReason;
        check(!processor.applyPresetJson(endText, badDestinationReason, 'c') &&
                  badDestinationReason.contains("no end"),
              "a destination that names no end is refused by name");

        // A document written before the field was always a pair, which is what its build played.
        juce::var older = documentFrom(processor.presetAsJson());
        older.getDynamicObject()->removeProperty(juce::Identifier("end"));
        older.getDynamicObject()->setProperty("version", MorphFX::PresetSchema::kEndVersion - 1);
        writeProgram(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', 55.0f);
        juce::String olderReason;
        check(processor.applyPresetJson(textOf(older), olderReason) &&
                  !sameValue(programValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                             55.0f),
              "a version-10 document still loads as a pair");

        processor.setMatrixCell('a', 0, 2, 0);
        processor.setMatrixCell('b', 0, 2, 0);
        processor.setModuleSet('a', MorphFX::GraphTopology::full());
        processor.setModuleSet('b', MorphFX::GraphTopology::full());
        for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
        {
            writeProgram(processor, PluginProcessor::kProgramParameters[i], 'a', beforeBlock[i]);
            writeProgram(processor, PluginProcessor::kProgramParameters[i], 'b',
                         beforeBlock[PluginProcessor::kProgramParameterCount + i]);
        }
        for (std::size_t i = 0; i < PluginProcessor::kModernParameterCount; ++i)
        {
            writeProgram(processor, PluginProcessor::kModernParameters[i], 'a', beforeModernA[i]);
            writeProgram(processor, PluginProcessor::kModernParameters[i], 'b', beforeModernB[i]);
        }
        writeMorph(processor, MorphFX::ParameterId::MorphPosition, beforePosition);
        writeMorph(processor, MorphFX::ParameterId::MorphCurve, beforeCurve);
        writeMorph(processor, MorphFX::ParameterId::MorphDurationMs, beforeDuration);
        writeMorph(processor, MorphFX::ParameterId::MorphDurationBeats, beforeBeats);
        writeMorph(processor, MorphFX::ParameterId::MorphCurveType, beforeFamily);
    }

    // The Modern ids (schema version 2): both ends' damping is part of the document. Without
    // this an export would reopen with the loop open and a different tail, which is a sound
    // the author never wrote.
    {
        writeProgram(processor, MorphFX::ParameterId::FeedbackToneA, 'a', 500.0f);
        writeProgram(processor, MorphFX::ParameterId::FeedbackToneB, 'b', 700.0f);
        writeProgram(processor, MorphFX::ParameterId::TapLevel, 'a', 0.6f);
        const float storedA = modernValue(processor, MorphFX::ParameterId::FeedbackToneA, 'a');
        const float storedB = modernValue(processor, MorphFX::ParameterId::FeedbackToneB, 'b');
        const float storedTap = modernValue(processor, MorphFX::ParameterId::TapLevel, 'a');

        const juce::String text = processor.presetAsJson();
        const juce::var document = documentFrom(text);
        check(sameValue(static_cast<float>(numberProperty(sideOf(document, 'a'), "a20")), storedA) &&
                  sameValue(static_cast<float>(numberProperty(sideOf(document, 'b'), "b21")),
                            storedB) &&
                  sameValue(static_cast<float>(numberProperty(sideOf(document, 'a'), "a21")),
                            20000.0f) &&
                  sameValue(static_cast<float>(numberProperty(sideOf(document, 'a'), "a25")),
                            storedTap) &&
                  sameValue(static_cast<float>(numberProperty(sideOf(document, 'b'), "b25")),
                            0.0f),
              "the document carries both ends' damping and tap, including untouched ids");

        writeProgram(processor, MorphFX::ParameterId::FeedbackToneA, 'a', 1000.0f);
        writeProgram(processor, MorphFX::ParameterId::FeedbackToneB, 'b', 1200.0f);
        writeProgram(processor, MorphFX::ParameterId::TapLevel, 'a', 0.1f);
        juce::String reason;
        check(processor.applyPresetJson(text, reason) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::FeedbackToneA, 'a'),
                            storedA) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::FeedbackToneB, 'b'),
                            storedB) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::TapLevel, 'a'),
                            storedTap),
              "a round trip restores the damping and the tap it stored");
    }

    // A version-1 document carries no Modern ids. It still loads, and its damping is the
    // parameter default - the bypass - because that is the sound a version-1 document
    // described. The Classic values load unchanged, which is what keeps existing files
    // working.
    {
        juce::var doc = documentFrom(savedText);
        doc.getDynamicObject()->setProperty("version", 1);
        for (const char side : {'a', 'b'})
        {
            for (const MorphFX::ParameterId id : PluginProcessor::kModernParameters)
            {
                sideOf(doc, side).getDynamicObject()->removeProperty(juce::Identifier(
                    PluginProcessor::programParameterId(id, side)));
            }
        }

        writeProgram(processor, MorphFX::ParameterId::FeedbackToneA, 'a', 3000.0f);
        writeProgram(processor, MorphFX::ParameterId::FeedbackToneB, 'b', 3000.0f);
        const std::array<float, kValueCount> before = snapshot(processor);

        juce::String reason;
        check(processor.applyPresetJson(textOf(doc), reason) && unchanged(processor, before) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::FeedbackToneA, 'a'),
                            20000.0f) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::FeedbackToneB, 'b'),
                            20000.0f),
              "a version-1 document loads: its Classic values, and damping at the bypass");
    }

    // A version-2 document predates the tap ids. It still loads, with its damping as stored
    // and the tap at level 0 - the silence a version-2 document described - so a file written
    // before S2 keeps the sound it was written for.
    {
        juce::var doc = documentFrom(savedText);
        doc.getDynamicObject()->setProperty("version", 2);
        for (const char side : {'a', 'b'})
        {
            for (const MorphFX::ParameterId id : {MorphFX::ParameterId::TapDelayMs,
                                                  MorphFX::ParameterId::TapOffsetMs,
                                                  MorphFX::ParameterId::TapFeedback,
                                                  MorphFX::ParameterId::TapLevel})
            {
                sideOf(doc, side).getDynamicObject()->removeProperty(juce::Identifier(
                    PluginProcessor::programParameterId(id, side)));
            }
        }

        const float documentDamping =
            static_cast<float>(numberProperty(sideOf(doc, 'a'), "a20"));
        writeProgram(processor, MorphFX::ParameterId::FeedbackToneA, 'a', 900.0f);
        writeProgram(processor, MorphFX::ParameterId::TapLevel, 'a', 0.5f);
        juce::String reason;
        check(processor.applyPresetJson(textOf(doc), reason) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::FeedbackToneA, 'a'),
                            documentDamping) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::TapLevel, 'a'), 0.0f),
              "a version-2 document loads its damping and its tap at silence");
    }

    // A version-4 document predates the filter type (schema version 5). It still loads, with
    // the type at low-pass - the only filter such a document could have described - and a
    // current document carries the choice through both ends.
    {
        juce::var doc = documentFrom(savedText);
        doc.getDynamicObject()->setProperty("version", 4);
        for (const char side : {'a', 'b'})
        {
            sideOf(doc, side).getDynamicObject()->removeProperty(juce::Identifier(
                PluginProcessor::programParameterId(MorphFX::ParameterId::FilterType, side)));
        }
        writeProgram(processor, MorphFX::ParameterId::FilterType, 'a', 2.0f);
        juce::String reason;
        check(processor.applyPresetJson(textOf(doc), reason) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::FilterType, 'a'), 0.0f),
              "a version-4 document loads: the filter type is low-pass");

        writeProgram(processor, MorphFX::ParameterId::FilterType, 'a', 2.0f);
        writeProgram(processor, MorphFX::ParameterId::FilterType, 'b', 1.0f);
        const juce::String typedDocument = processor.presetAsJson();
        juce::String rereadReason;
        check(processor.applyPresetJson(typedDocument, rereadReason) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::FilterType, 'a'), 2.0f) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::FilterType, 'b'), 1.0f),
              "the filter type round trips through the document");

        // The type is a value, not a free number: past band-pass there is no fourth name.
        juce::var bad = documentFrom(typedDocument);
        sideOf(bad, 'a').getDynamicObject()->setProperty("a26", 3.0);
        check(!processor.applyPresetJson(textOf(bad), rereadReason) &&
                  rereadReason.isNotEmpty(),
              "a filter type past band-pass is refused");
    }

    // A version-5 document predates the reverb (schema version 6) and a version-6 one the shifter
    // (schema version 7). It still loads, with the
    // network at its bypass - level 0, decay at the parameter's own default - because that is
    // the sound such a document described, and a current document carries the four values
    // through both ends.
    {
        juce::var doc = documentFrom(savedText);
        doc.getDynamicObject()->setProperty("version", 5);
        for (const char side : {'a', 'b'})
        {
            for (const MorphFX::ParameterId id :
                 {MorphFX::ParameterId::ReverbDecayS, MorphFX::ParameterId::ReverbDampingHz,
                  MorphFX::ParameterId::ReverbWidth, MorphFX::ParameterId::ReverbLevel})
            {
                sideOf(doc, side).getDynamicObject()->removeProperty(
                    juce::Identifier(PluginProcessor::programParameterId(id, side)));
            }
        }
        writeProgram(processor, MorphFX::ParameterId::ReverbLevel, 'a', 0.8f);
        juce::String reason;
        check(processor.applyPresetJson(textOf(doc), reason) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::ReverbLevel, 'a'),
                            0.0f) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::ReverbDecayS, 'a'),
                            2.0f),
              "a version-5 document loads: the reverb is off at its default decay");

        writeProgram(processor, MorphFX::ParameterId::ReverbDecayS, 'a', 7.5f);
        writeProgram(processor, MorphFX::ParameterId::ReverbWidth, 'b', 0.25f);
        writeProgram(processor, MorphFX::ParameterId::ReverbLevel, 'b', 0.6f);
        const juce::String typed = processor.presetAsJson();
        juce::String reread;
        check(processor.applyPresetJson(typed, reread) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::ReverbDecayS, 'a'),
                            7.5f) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::ReverbWidth, 'b'),
                            0.25f) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::ReverbLevel, 'b'), 0.6f),
              "the reverb's values round trip through the document");

        // A level is a fraction of the wet signal: past unity there is nothing to name.
        juce::var bad = documentFrom(typed);
        sideOf(bad, 'a').getDynamicObject()->setProperty("a30", 1.5);
        check(!processor.applyPresetJson(textOf(bad), reread) && reread.isNotEmpty(),
              "a reverb level past unity is refused");
    }

    // A version-6 document predates the shifter (schema version 7). It still loads, with the
    // module at its bypass - level 0 and no shift, which is also no latency - because that is
    // the sound such a document described. A current document carries both values through.
    {
        juce::var doc = documentFrom(savedText);
        doc.getDynamicObject()->setProperty("version", 6);
        for (const char side : {'a', 'b'})
        {
            for (const MorphFX::ParameterId id :
                 {MorphFX::ParameterId::PitchSemitones, MorphFX::ParameterId::PitchLevel})
            {
                sideOf(doc, side).getDynamicObject()->removeProperty(
                    juce::Identifier(PluginProcessor::programParameterId(id, side)));
            }
        }
        writeProgram(processor, MorphFX::ParameterId::PitchSemitones, 'a', 7.0f);
        writeProgram(processor, MorphFX::ParameterId::PitchLevel, 'a', 0.8f);
        juce::String reason;
        check(processor.applyPresetJson(textOf(doc), reason) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::PitchLevel, 'a'), 0.0f) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::PitchSemitones, 'a'),
                            0.0f) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::PitchSemitones, 'b'),
                            0.0f),
              "a version-6 document loads: the shifter is bypassed at 0 semitones");

        writeProgram(processor, MorphFX::ParameterId::PitchSemitones, 'b', -5.0f);
        writeProgram(processor, MorphFX::ParameterId::PitchLevel, 'b', 0.4f);
        const juce::String typed = processor.presetAsJson();
        juce::String reread;
        check(processor.applyPresetJson(typed, reread) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::PitchSemitones, 'b'),
                            -5.0f) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::PitchLevel, 'b'), 0.4f) &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::PitchLevel, 'a'), 0.0f),
              "the shifter's two values round trip through the document");

        // Twelve semitones is the top of the range, so a document naming more is refused rather
        // than clamped: a clamp would import a sound nobody wrote.
        juce::var bad = documentFrom(typed);
        sideOf(bad, 'a').getDynamicObject()->setProperty("a31", 13.0);
        check(!processor.applyPresetJson(textOf(bad), reread) && reread.isNotEmpty(),
              "a shift past the range is refused");
    }

    // A version-3 document must carry every Modern id: one missing is refused rather than
    // defaulted, because a default would import a sound nobody wrote.
    {
        juce::var doc = documentFrom(savedText);
        sideOf(doc, 'a').getDynamicObject()->removeProperty(juce::Identifier("a22"));
        juce::String reason;
        check(!processor.applyPresetJson(textOf(doc), reason) && reason.contains("a22"),
              "a version-3 document without a tap value is refused by key");
    }

    // The matrix (schema version 4): cells are program data, so the document carries them per
    // side and the round trip has to reach the configurations the controller publishes from.
    {
        juce::var doc = documentFrom(savedText);
        auto* const matrix = doc.getDynamicObject()->getProperty("matrix").getDynamicObject();
        check(matrix != nullptr, "a version-4 document carries a matrix block");

        juce::Array<juce::var> cells;
        auto* const cell = new juce::DynamicObject();
        cell->setProperty("source", 2);
        cell->setProperty("destination", 6);
        cell->setProperty("depth", 0.6);
        cells.add(juce::var(cell));
        matrix->setProperty("a", juce::var(cells));

        juce::String reason;
        check(processor.applyPresetJson(textOf(doc), reason),
              "a preset can route a matrix cell");
        check(processor.getMorphController().getConfigA().matrix.get(2, 6) == 60,
              "the document's cell reaches the end the controller publishes");

        // The configuration is only what the controller publishes *from*, so run a real block
        // and read the destination the cell aims at. With the pair off and the envelope at full
        // sensitivity on a constant input, 60% of the cutoff row's 4-octave span closes 20000 Hz
        // by 2.4 octaves to about 3789 - which only happens if publish() carried the cell into
        // the engine.
        writeProgram(processor, MorphFX::ParameterId::Envelope, 'a', 1.0f);
        writeProgram(processor, MorphFX::ParameterId::EnvelopeAmount, 'a', 0.0f);
        writeProgram(processor, MorphFX::ParameterId::EnvelopeDestination, 'a', 0.0f);
        writeProgram(processor, MorphFX::ParameterId::FilterCutoffHz, 'a', 20000.0f);
        writeMorph(processor, MorphFX::ParameterId::MorphPosition, 0.0f);

        processor.prepareToPlay(48000.0, 512);
        juce::AudioBuffer<float> block(2, 512);
        juce::MidiBuffer midi;
        // The envelope is a follower with an attack, so give it long enough to reach the top
        // before reading the destination: 64 blocks is 0.68 s at this rate.
        for (int i = 0; i < 64; ++i)
        {
            // Refill every block: processBlock() leaves the render in the buffer.
            for (int channel = 0; channel < block.getNumChannels(); ++channel)
            {
                juce::FloatVectorOperations::fill(block.getWritePointer(channel), 1.0f, 512);
            }
            processor.processBlock(block, midi);
        }
        const float cutoff =
            processor.getEngine().getSmoothedParameter(MorphFX::ParameterId::FilterCutoffHz);
        check(cutoff > 3650.0f && cutoff < 3950.0f,
              "an imported cell moves its destination through the published block (cutoff " +
                  juce::String(cutoff, 1) + " Hz)");

        const juce::var reread = documentFrom(processor.presetAsJson());
        const juce::var rereadCells = reread.getProperty("matrix", {}).getProperty("a", {});
        check(rereadCells.isArray() && rereadCells.size() == 1 &&
                  numberProperty(rereadCells[0], "source") == 2.0 &&
                  numberProperty(rereadCells[0], "destination") == 6.0 &&
                  std::abs(numberProperty(rereadCells[0], "depth") - 0.6) < 1.0e-3,
              "a cell round trips through the document");

        // The project state carries the cells too, beside the parameters: program data has no
        // host id, so it cannot travel in the parameter tree.
        juce::MemoryBlock state;
        processor.getStateInformation(state);
        PluginProcessor reloaded;
        reloaded.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        check(reloaded.getMorphController().getConfigA().matrix.get(2, 6) == 60,
              "a project state reloads the matrix cells it saved");

        // A program row and a register slot carry the Classic values; the matrix, like the
        // Modern ids, is not part of either, so selecting one leaves the routing alone.
        processor.setCurrentProgram(2);
        check(processor.getMorphController().getConfigA().matrix.get(2, 6) == 60,
              "a program change leaves the matrix cells as they were");
        check(processor.selectRegister('a', 5), "the seed slot selects");
        check(processor.getMorphController().getConfigA().matrix.get(2, 6) == 60,
              "a register selection leaves the matrix cells as they were");

        // A version-3 document predates the matrix: it carried no routing, and an empty grid
        // is the routing it described.
        juce::var older = documentFrom(savedText);
        older.getDynamicObject()->setProperty("version", 3);
        older.getDynamicObject()->removeProperty(juce::Identifier("matrix"));
        check(processor.applyPresetJson(textOf(older), reason) &&
                  processor.getMorphController().getConfigA().matrix.empty() &&
                  processor.getMorphController().getConfigB().matrix.empty(),
              "a version-3 document loads with no matrix cells");
    }

    // And a version-2 document missing one of the ids it does define is refused the same way.
    {
        juce::var doc = documentFrom(savedText);
        doc.getDynamicObject()->setProperty("version", 2);
        sideOf(doc, 'b').getDynamicObject()->removeProperty(juce::Identifier("b21"));
        const float before = modernValue(processor, MorphFX::ParameterId::FeedbackToneB, 'b');
        juce::String reason;
        check(!processor.applyPresetJson(textOf(doc), reason) && reason.contains("b21") &&
                  sameValue(modernValue(processor, MorphFX::ParameterId::FeedbackToneB, 'b'),
                            before),
              "a version-2 document without a damping value is refused by key");
    }

    // And a Modern value outside its range is refused, not clamped, like every other value.
    {
        juce::var doc = documentFrom(savedText);
        sideOf(doc, 'a').getDynamicObject()->setProperty("a20", 21000.0);
        juce::String reason;
        check(!processor.applyPresetJson(textOf(doc), reason) && reason.contains("a20"),
              "a Modern value outside its range is refused");
    }

    // The documents this reader must refuse. Each is a copy of a good document with one thing
    // wrong, and a refusal has to leave every parameter as it was: a half-imported pair is the
    // failure mode a validating reader exists to prevent.
    struct Rejection
    {
        const char* what;
        juce::String text;
    };
    std::vector<Rejection> rejections;
    {
        juce::var doc = documentFrom(savedText);
        // One past the version this build writes, so the case cannot go stale when the reader
        // gains a version: 6 was unknown until the reverb made it current.
        doc.getDynamicObject()->setProperty("version", MorphFX::PresetSchema::kVersion + 1);
        rejections.push_back({"a version this reader does not know", textOf(doc)});
    }

    // Cells the reader cannot place. A cell names a source and a destination slot, so a number
    // outside either enum is refused rather than approximated; a depth is a value and is
    // checked against its range the same way a parameter is.
    const auto documentWithCell = [&savedText](int source, int destination, double depth) {
        juce::var doc = documentFrom(savedText);
        auto* const matrix = doc.getDynamicObject()->getProperty("matrix").getDynamicObject();
        juce::Array<juce::var> cells;
        auto* const cell = new juce::DynamicObject();
        cell->setProperty("source", source);
        cell->setProperty("destination", destination);
        cell->setProperty("depth", depth);
        cells.add(juce::var(cell));
        matrix->setProperty("a", juce::var(cells));
        return textOf(doc);
    };
    rejections.push_back(
        {"a cell from a source that does not exist",
         documentWithCell(static_cast<int>(MorphFX::kMatrixSourceCount), 6, 0.5)});
    // The drawn row arrived with version 17: a document written before it that names a fourth
    // source is refused, because no build of that version could have written the cell.
    {
        juce::var doc = documentFrom(documentWithCell(3, 6, 0.5));
        doc.getDynamicObject()->setProperty(
            "version", MorphFX::PresetSchema::kRandomSourceVersion - 1);
        rejections.push_back(
            {"a cell from the drawn row in an older document", textOf(doc)});
    }
    rejections.push_back(
        {"a cell aimed at destination zero", documentWithCell(0, 0, 0.5)});
    const int pastLastDestination =
        static_cast<int>(MorphFX::kMatrixDestinationCount) + 1;
    rejections.push_back(
        {"a cell aimed past the last destination",
         documentWithCell(0, pastLastDestination, 0.5)});
    rejections.push_back(
        {"a cell depth outside -1..1", documentWithCell(0, 6, 1.5)});
    {
        juce::var doc = documentFrom(documentWithCell(0, 6, 0.5));
        auto* const matrix = doc.getDynamicObject()->getProperty("matrix").getDynamicObject();
        auto* const cells = matrix->getProperty("a").getArray();
        auto* const duplicate = new juce::DynamicObject();
        duplicate->setProperty("source", 0);
        duplicate->setProperty("destination", 6);
        duplicate->setProperty("depth", -0.5);
        cells->add(juce::var(duplicate));
        rejections.push_back({"two cells for one source and destination", textOf(doc)});
    }
    {
        juce::var doc = documentFrom(savedText);
        doc.getDynamicObject()->setProperty("matrix", 3);
        rejections.push_back({"a matrix that is not an object", textOf(doc)});
    }
    {
        juce::var doc = documentFrom(savedText);
        doc.getDynamicObject()->setProperty("schema", "something-else");
        rejections.push_back({"a document that is not a MorphFX preset", textOf(doc)});
    }
    {
        juce::var doc = documentFrom(savedText);
        doc.getDynamicObject()->setProperty("mode", "modern");
        rejections.push_back({"a mode this version does not describe", textOf(doc)});
    }
    {
        juce::var doc = documentFrom(savedText);
        doc.getDynamicObject()->removeProperty(juce::Identifier("schema"));
        rejections.push_back({"a missing schema name", textOf(doc)});
    }
    {
        juce::var doc = documentFrom(savedText);
        sideOf(doc, 'a').getDynamicObject()->removeProperty(juce::Identifier("a0"));
        rejections.push_back({"a missing program value", textOf(doc)});
    }
    {
        juce::var doc = documentFrom(savedText);
        const MorphFX::ParameterInfo* const info =
            MorphFX::getParameterInfo(MorphFX::ParameterId::DelayTimeAMs);
        sideOf(doc, 'a').getDynamicObject()->setProperty(
            "a0", static_cast<double>(info->maxValue) + 1.0);
        rejections.push_back({"a value outside its parameter's range", textOf(doc)});
    }
    {
        juce::var doc = documentFrom(savedText);
        doc.getProperty("morph", {}).getDynamicObject()->setProperty("position", 1.5);
        rejections.push_back({"a morph value outside its range", textOf(doc)});
    }
    // A family is a choice, not a number on the control's continuum: half of one names no
    // shape, and there are two.
    {
        juce::var doc = documentFrom(savedText);
        doc.getProperty("morph", {}).getDynamicObject()->setProperty("curveFamily", 0.5);
        rejections.push_back({"a curve family that is a fraction", textOf(doc)});
    }
    {
        juce::var doc = documentFrom(savedText);
        doc.getProperty("morph", {}).getDynamicObject()->setProperty("curveFamily", 2);
        rejections.push_back({"a curve family past Smooth", textOf(doc)});
    }
    rejections.push_back({"malformed JSON", "{"});

    // Hold the family away from the documents' Power while the refusals run, so a reader that
    // wrote it before it had finished validating would show.
    writeMorph(processor, MorphFX::ParameterId::MorphCurveType, 1.0f);
    const auto familyIsSmooth = [&processor]() {
        return sameValue(morphValue(processor, MorphFX::ParameterId::MorphCurveType), 1.0f);
    };
    for (const Rejection& rejection : rejections)
    {
        const std::array<float, kValueCount> before = snapshot(processor);
        const MorphFX::MatrixGrid matrixABefore =
            processor.getMorphController().getConfigA().matrix;
        const MorphFX::MatrixGrid matrixBBefore =
            processor.getMorphController().getConfigB().matrix;
        juce::String reason;
        check(!processor.applyPresetJson(rejection.text, reason) && reason.isNotEmpty() &&
                  unchanged(processor, before) &&
                  familyIsSmooth() &&
                  processor.getMorphController().getConfigA().matrix == matrixABefore &&
                  processor.getMorphController().getConfigB().matrix == matrixBBefore,
              juce::String("a refused import changes nothing: ") + rejection.what);
    }
    writeMorph(processor, MorphFX::ParameterId::MorphCurveType, 0.0f);

    {
        juce::var doc = documentFrom(savedText);
        const int future = MorphFX::PresetSchema::kVersion + 1;
        doc.getDynamicObject()->setProperty("version", future);
        juce::String reason;
        check(!processor.applyPresetJson(textOf(doc), reason) &&
                  reason.contains("version " + juce::String(future)),
              "a version refusal names the version it saw");
    }

    // Forward compatibility: a document written by a later build may carry fields this one
    // has never heard of, and they must not stop the fields it does know from loading.
    {
        juce::var doc = documentFrom(savedText);
        doc.getDynamicObject()->setProperty("future", 1);
        sideOf(doc, 'a').getDynamicObject()->setProperty("zzz", 3);
        juce::String reason;
        check(processor.applyPresetJson(textOf(doc), reason),
              "an unknown key is ignored, so a later build's document still opens");
    }

    // A preset's delays are absolute, so a tempo change must not re-resolve them. The row at
    // index 2 is the pair whose echoes are divisions, which is exactly the row a tempo change
    // would otherwise write over.
    {
        PluginProcessor playing;
        playing.setCurrentProgram(2);
        const float fromRow = programValue(playing, MorphFX::ParameterId::DelayTimeAMs, 'a');
        check(!sameValue(fromRow, 123.0f),
              "the division row's delay is not the value the preset will name");

        juce::var doc = documentFrom(playing.presetAsJson());
        sideOf(doc, 'a').getDynamicObject()->setProperty("a0", 123.0);
        juce::String reason;
        check(playing.applyPresetJson(textOf(doc), reason) &&
                  sameValue(programValue(playing, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                            123.0f),
              "a preset can name an absolute delay");

        playing.setHostTempo(140.0);
        check(sameValue(programValue(playing, MorphFX::ParameterId::DelayTimeAMs, 'a'), 123.0f),
              "a tempo change does not re-resolve an imported pair's delays");

        // The provenance has to survive the project, or reopening it would turn the same
        // tempo change into a rewrite of the saved pair.
        juce::MemoryBlock state;
        playing.getStateInformation(state);
        PluginProcessor reloaded;
        reloaded.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        reloaded.setHostTempo(200.0);
        check(sameValue(programValue(reloaded, MorphFX::ParameterId::DelayTimeAMs, 'a'), 123.0f),
              "the imported pair stays absolute after the project is reloaded");
    }

    // The file path is the document with a name: an export followed by an import is the same
    // pair, and a file that is not there is refused rather than silently ignored.
    {
        const juce::File file = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                    .getChildFile("MorphFXPresetCheck.mfxp");
        file.deleteFile();

        juce::String reason;
        check(processor.savePresetToFile(file, reason), "the pair writes to a file");

        PluginProcessor loaded;
        check(loaded.loadPresetFromFile(file, reason),
              "the file imports into another instance");
        check(unchanged(loaded, savedValues), "the file carries every parameter");

        const juce::var reread = documentFrom(loaded.presetAsJson());
        check(sameValue(static_cast<float>(numberProperty(sideOf(reread, 'a'), "a0")),
                        savedValues[0]),
              "a file round trip re-exports the same values");

        file.deleteFile();
        check(!loaded.loadPresetFromFile(file, reason) && reason.isNotEmpty(),
              "a missing file is refused with a reason");
    }

    // The module set per end (schema version 9, S12a). A document names its modules, one list per
    // end, in ModuleType order, and the pair it names is the graph the engine builds.
    {
        const juce::var setsDoc = documentFrom(processor.presetAsJson());
        const juce::var sets = setsDoc.getProperty("modules", {});
        check(sets.isObject(), "the document carries the module sets");
        const juce::var listA = sets.getProperty("a", {});
        const juce::var listB = sets.getProperty("b", {});
        check(listA.isArray() && listB.isArray() &&
                  listA.getArray()->size() == static_cast<int>(MorphFX::kModuleCount) &&
                  listB.getArray()->size() == static_cast<int>(MorphFX::kModuleCount),
              "an untouched pair carries every module at both ends");
        check(listA.isArray() && listA.getArray()->getReference(0).toString() == "delayA" &&
                  listA.getArray()->getReference(MorphFX::kModuleCount - 1).toString() ==
                      "pitch",
              "the names are written in ModuleType order");

        // Two different sets round-trip as the names they were written with.
        const juce::var differing = documentFrom(processor.presetAsJson());
        auto* modules = new juce::DynamicObject();
        juce::Array<juce::var> namesA{"delayA", "filter"};
        juce::Array<juce::var> namesB{"delayA", "delayB", "reverb"};
        modules->setProperty("a", juce::var(namesA));
        modules->setProperty("b", juce::var(namesB));
        differing.getDynamicObject()->setProperty("modules", juce::var(modules));

        juce::String setError;
        check(processor.applyPresetJson(juce::JSON::toString(differing), setError),
              "a document with two different module sets loads" +
                  (setError.isEmpty() ? juce::String() : ": " + setError));

        const juce::var reExported = documentFrom(processor.presetAsJson());
        const juce::var exportedSets = reExported.getProperty("modules", {});
        check(exportedSets.getProperty("a", {}).isArray() &&
                  exportedSets.getProperty("a", {}).getArray()->size() == 2 &&
                  exportedSets.getProperty("a", {})
                          .getArray()
                          ->getReference(1)
                          .toString() == "filter" &&
                  exportedSets.getProperty("b", {}).getArray()->size() == 3,
              "the two sets export as the names they were imported with");

        // A version-8 document carried none, and the pair it described had every module.
        const juce::var legacy = documentFrom(processor.presetAsJson());
        auto* legacyObject = legacy.getDynamicObject();
        legacyObject->setProperty("version", 8);
        legacyObject->removeProperty("modules");
        juce::String legacyError;
        check(processor.applyPresetJson(juce::JSON::toString(legacy), legacyError),
              "a version-8 document loads without module sets" +
                  (legacyError.isEmpty() ? juce::String() : ": " + legacyError));
        const juce::var afterLegacy = documentFrom(processor.presetAsJson());
        check(afterLegacy.getProperty("modules", {})
                          .getProperty("a", {})
                          .getArray()
                          ->size() == static_cast<int>(MorphFX::kModuleCount) &&
                  afterLegacy.getProperty("modules", {})
                          .getProperty("b", {})
                          .getArray()
                          ->size() == static_cast<int>(MorphFX::kModuleCount),
              "a version-8 document means the full set at both ends");

        const auto refusedSet = [&processor, &check](juce::Array<juce::var> names,
                                                     const juce::String& what) {
            const juce::var doc = documentFrom(processor.presetAsJson());
            auto* mods = new juce::DynamicObject();
            mods->setProperty("a", juce::var(names));
            mods->setProperty("b", juce::var(names));
            doc.getDynamicObject()->setProperty("modules", juce::var(mods));
            juce::String reason;
            check(!processor.applyPresetJson(juce::JSON::toString(doc), reason) &&
                      reason.contains("modules"),
                  what);
        };
        refusedSet(juce::Array<juce::var>{"delayA", "mixer"},
                   "a name this build does not know is refused");
        refusedSet(juce::Array<juce::var>{"delayA", "delayA"},
                   "a repeated module is refused");
        refusedSet(juce::Array<juce::var>{}, "an empty set is refused");
        refusedSet(juce::Array<juce::var>{"crossFeedback"},
                   "cross feedback without both delays is refused");
    }

    // The adapter's prepared graph is the set the position names (S12a): the one engine when
    // both ends share a set, the pair's starting graph when they differ. Nothing rebuilds it
    // in place - with two sets the change is the pair's (S12b) - and the next prepareToPlay
    // builds the set the new position names.
    {
        const juce::var doc = documentFrom(processor.presetAsJson());
        auto* modules = new juce::DynamicObject();
        juce::Array<juce::var> namesA{"delayA", "filter"};
        juce::Array<juce::var> namesB{"delayA", "delayB", "reverb"};
        modules->setProperty("a", juce::var(namesA));
        modules->setProperty("b", juce::var(namesB));
        doc.getDynamicObject()->setProperty("modules", juce::var(modules));
        juce::String reason;
        check(processor.applyPresetJson(juce::JSON::toString(doc), reason),
              "the sets load before the engine is created");

        writeMorph(processor, MorphFX::ParameterId::MorphPosition, 0.0f);
        processor.prepareToPlay(48000.0, 480);
        const MorphFX::CoreEngine& engine = processor.getEngine();
        check(engine.getTopology() == processor.getMorphController().getTopologyA(),
              "the prepared engine builds the end the position names");
        check(engine.getModuleBytes() ==
                  MorphFX::CoreEngine::moduleBytesFor(48000, 2,
                                                      processor.getMorphController().getTopologyA()),
              "the prepared engine's bytes are that set's");

        // A move does not rebuild the running graph in place: with two sets the change is the
        // pair's, and it happens on the next block.
        writeMorph(processor, MorphFX::ParameterId::MorphPosition, 1.0f);
        check(engine.getTopology() == processor.getMorphController().getTopologyA(),
              "a move does not rebuild the running set");

        processor.prepareToPlay(48000.0, 480);
        check(processor.getEngine().getTopology() ==
                  processor.getMorphController().getTopologyB(),
              "the next prepare builds the set the new position names");

        // The project state carries the sets too, and a state naming a module this build does
        // not have reads as the full set rather than as a graph with the module quietly gone.
        PluginProcessor written;
        juce::MemoryBlock state;
        written.getStateInformation(state);
        const std::unique_ptr<juce::XmlElement> xml =
            juce::AudioProcessor::getXmlFromBinary(state.getData(),
                                                  static_cast<int>(state.getSize()));
        check(xml != nullptr, "the project state carries XML");
        if (xml != nullptr)
        {
            auto* modules = xml->createNewChildElement("MODULES");
            modules->setAttribute("version", 1);
            modules->setAttribute("a", "delayA,notAModule");
            modules->setAttribute("b", "delayA,reverb");
            juce::MemoryBlock edited;
            juce::AudioProcessor::copyXmlToBinary(*xml, edited);

            PluginProcessor reloaded;
            reloaded.setStateInformation(edited.getData(), static_cast<int>(edited.getSize()));
            const MorphFX::MorphController& restored = reloaded.getMorphController();
            check(restored.getTopologyA() == MorphFX::GraphTopology::full(),
                  "a state naming an unknown module reads as the full set");

            MorphFX::GraphTopology expectedB;
            expectedB.add(MorphFX::ModuleType::DelayA);
            expectedB.add(MorphFX::ModuleType::Reverb);
            check(restored.getTopologyB() == expectedB,
                  "and the other end keeps the set the state names");
        }
    }

    // S12b: the transition call site. A project whose ends name different sets prepares the
    // pair, changes the graph when the position crosses between them, and moves no host
    // surface the document does not already move.
    {
        const int parameterCount = static_cast<int>(processor.getParameters().size());
        const int programCount = processor.getNumPrograms();

        MorphFX::GraphTopology setA;
        setA.add(MorphFX::ModuleType::DelayA);
        MorphFX::GraphTopology setB = setA;
        setB.add(MorphFX::ModuleType::Filter);

        // Equal ends never crossfade: one engine, no pair.
        PluginProcessor single;
        single.prepareToPlay(48000.0, 512);
        check(!single.getCrossfade().isPrepared(), "equal ends never build a pair");

        PluginProcessor two;
        two.getMorphController().setTopologyA(setA);
        two.getMorphController().setTopologyB(setB);
        writeMorph(two, MorphFX::ParameterId::MorphPosition, 0.0f);
        two.prepareToPlay(48000.0, 512);
        check(two.getCrossfade().isPrepared(), "two sets prepare the pair");
        check(two.getCrossfade().incomingGraph()->topology() == setA,
              "the pair starts on the set the position names");

        juce::AudioBuffer<float> block(2, 512);
        juce::MidiBuffer midi;
        block.clear();
        const auto renderBlock = [&]() {
            block.clear();
            two.processBlock(block, midi);
        };

        // The position crosses to B: the call site begins a change, and the next block
        // adopts it.
        writeMorph(two, MorphFX::ParameterId::MorphPosition, 1.0f);
        renderBlock();
        check(two.getCrossfade().outgoingGraph() != nullptr &&
                  two.getCrossfade().isTransitioning(),
              "a crossing between the sets begins a change");
        for (int i = 0; i < 30; ++i) {
            renderBlock();
        }
        check(two.getCrossfade().incomingGraph()->topology() == setB,
              "the pair lands on the set the new position names");
        check(two.getCrossfade().hasRetirableGraph(),
              "the replaced graph waits to be collected");
        check(two.getCrossfade().collectRetired(), "collecting frees it");
        check(two.retirementStallReports() == 0, "serviced retirement reports no stall");

        // A set the engine cannot build is refused, the running graph stays, and the refusal
        // leaves the one trace a host can get: a log line, written once for the episode rather
        // than once per block.
        MorphFX::GraphTopology broken;
        broken.add(MorphFX::ModuleType::CrossFeedback);
        two.getMorphController().setTopologyB(broken);

        struct CaptureLogger final : juce::Logger
        {
            juce::String text;
            void logMessage(const juce::String& message) override { text += message + "\n"; }
        };
        CaptureLogger capture;
        juce::Logger::setCurrentLogger(&capture);
        renderBlock();
        renderBlock(); // a second block must not log again
        juce::Logger::setCurrentLogger(nullptr);

        check(!two.getCrossfade().hasPendingChange(), "an impossible set is refused");
        check(two.getCrossfade().incomingGraph()->topology() == setB,
              "and the running graph stays");
        int refusalsLogged = 0;
        for (int at = capture.text.indexOf("refused a graph change"); at >= 0;
             at = capture.text.indexOf(at + 1, "refused a graph change"))
        {
            ++refusalsLogged;
        }
        check(refusalsLogged == 1, "and the refusal is logged once, not once per block");

        // And the refusal leaves the audio path untouched: two identical projects at the A
        // end, one of them naming a set the engine cannot build, render the same samples.
        PluginProcessor withAttempt;
        PluginProcessor withoutAttempt;
        for (PluginProcessor* processor : {&withAttempt, &withoutAttempt})
        {
            processor->getMorphController().setTopologyA(setA);
            processor->getMorphController().setTopologyB(setB);
            writeMorph(*processor, MorphFX::ParameterId::MorphPosition, 0.0f);
            processor->prepareToPlay(48000.0, 512);
        }
        // The position names the A end, so the broken set is the one that would be wanted.
        withAttempt.getMorphController().setTopologyA(broken);

        float level = 0.0f;
        const auto sameRender = [&](int blockIndex) {
            juce::AudioBuffer<float> attempted(2, 512);
            juce::AudioBuffer<float> plain(2, 512);
            for (int channel = 0; channel < 2; ++channel)
            {
                for (int frame = 0; frame < 512; ++frame)
                {
                    const float sample = static_cast<float>(
                        std::sin(0.05 * static_cast<double>(frame + 512 * blockIndex)));
                    attempted.setSample(channel, frame, sample);
                    plain.setSample(channel, frame, sample);
                }
            }
            juce::MidiBuffer attemptedMidi;
            juce::MidiBuffer plainMidi;
            withAttempt.processBlock(attempted, attemptedMidi);
            withoutAttempt.processBlock(plain, plainMidi);
            bool equal = true;
            for (int channel = 0; channel < 2; ++channel)
            {
                for (int frame = 0; frame < 512; ++frame)
                {
                    const float produced = attempted.getSample(channel, frame);
                    level = std::max(level, std::fabs(produced));
                    equal = equal && produced == plain.getSample(channel, frame);
                }
            }
            return equal;
        };
        bool identical = true;
        for (int i = 0; i < 4; ++i)
        {
            identical = sameRender(i) && identical;
        }
        check(identical, "a refused change leaves the render bit-identical");
        check(level > 0.01f, "and the compared render is not silent");

        // The host surface does not move: no parameter, no program.
        check(static_cast<int>(two.getParameters().size()) == parameterCount &&
                  two.getNumPrograms() == programCount,
              "the parameter and program lists are what they were");

        std::cout << "[PASS] transition: two sets prepare the pair, a crossing changes "
                     "the graph and the host surface stays put\n";
    }

    // S12b: the retirement timer is started from the async update, so its work waits for the
    // message loop - and every check above reads the pair on the audio thread alone. A
    // crossing made while audio runs leaves the replaced graph retirable and the host on the
    // old latency until the loop is serviced; then the timer frees the graph and the pair's
    // figure reaches the host.
    {
        // The ends differ in latency as well as in set, so the crossing moves the figure the
        // host is told as well as the graph it renders.
        MorphFX::GraphTopology shortSet;
        shortSet.add(MorphFX::ModuleType::DelayA);
        MorphFX::GraphTopology longSet = shortSet;
        longSet.add(MorphFX::ModuleType::Pitch);

        PluginProcessor pumped;
        pumped.getMorphController().setTopologyA(shortSet);
        pumped.getMorphController().setTopologyB(longSet);
        writeProgram(pumped, MorphFX::ParameterId::PitchLevel, 'b', 1.0f);
        writeMorph(pumped, MorphFX::ParameterId::MorphPosition, 0.0f);
        pumped.prepareToPlay(48000.0, 512);

        const int startLatency = pumped.getLatencySamples();
        juce::AudioBuffer<float> block(2, 512);
        juce::MidiBuffer midi;
        const auto render = [&]() {
            block.clear();
            pumped.processBlock(block, midi);
        };

        writeMorph(pumped, MorphFX::ParameterId::MorphPosition, 1.0f);
        for (int i = 0; i < 31; ++i)
        {
            render();
        }

        const int pairLatency = pumped.getEngine().getLatencySamples();
        check(pairLatency != startLatency && pumped.getEngine().getTopology() == longSet,
              "the end the fade lands on reports a different latency");
        check(pumped.getCrossfade().hasRetirableGraph(),
              "the replaced graph waits for the timer");
        check(pumped.getLatencySamples() == startLatency,
              "the host keeps the old figure until the loop is serviced");

        // Serviced in slices, so the check does not wait out a fixed budget: the async update
        // starts the timer on the first one, and the timer's first tick frees the graph.
        const juce::uint32 deadline = juce::Time::getMillisecondCounter() + 1000;
        while (pumped.getCrossfade().hasRetirableGraph() &&
               juce::Time::getMillisecondCounter() < deadline)
        {
            juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
        }

        check(!pumped.getCrossfade().hasRetirableGraph() &&
                  pumped.getCrossfade().outgoingGraph() == nullptr,
              "the timer frees the replaced graph once the loop is serviced");
        check(pumped.getLatencySamples() == pairLatency,
              "and the pair's latency reaches the host");

        std::cout << "[PASS] timer: a change's retirement and latency wait for the message "
                     "loop\n";
    }

    // The preset browser (5.3): the folder a browser opens, listed as the rows it shows. The
    // listing is the window's data, so it is measured here without a window - a hosted binary
    // gives a check its own - and the folder is a temporary one, because a check must not
    // write into the player's library.
    {
        const juce::File folder = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                      .getChildFile("MorphFX-preset-browser-check");
        folder.deleteRecursively();
        folder.createDirectory();

        const auto write = [&folder](const juce::String& name, const juce::String& text) {
            folder.getChildFile(name).replaceWithText(text);
        };

        // One of each shape the writer offers, and names whose order only a case-insensitive
        // sort puts in this order: "mid" would follow both capitals by the byte.
        write("Zeta.mfxp", processor.presetAsJson());
        write("Alpha.mfxp", processor.endAsJson('a'));
        write("mid.mfxp", processor.endAsJson('b'));
        // Three things the list must leave out: a valid document under another extension (so
        // the extension alone excludes it), a file that is not a document at all, and a
        // document one folder deeper than the browser looks.
        write("notes.txt", processor.presetAsJson());
        write("Broken.mfxp", "not a preset");
        folder.getChildFile("nested").createDirectory();
        write("nested/Hidden.mfxp", processor.presetAsJson());

        const std::vector<PluginProcessor::PresetEntry> entries =
            PluginProcessor::listPresetsIn(folder);
        juce::String names;
        for (const PluginProcessor::PresetEntry& entry : entries)
        {
            names << (names.isEmpty() ? juce::String() : juce::String(", ")) << entry.name;
        }
        std::printf("preset browser: %s\n", names.toRawUTF8());
        check(names == "Alpha, mid, Zeta",
              "the browser lists the folder's presets by name, and nothing else");

        // The scope is what a browser offers its row as: a pair loads whole, and a one-end
        // document has to ask which end before it can be opened at all.
        check(entries.size() == 3 && !entries[0].pair && entries[0].end == 'a' &&
                  !entries[1].pair && entries[1].end == 'b' && entries[2].pair &&
                  entries[2].end == 0,
              "each row says whether it is a pair or which end it carries");

        // A row is a file to open rather than a name: what it shows is the file's own name.
        bool rowsAreFiles = !entries.empty();
        for (const PluginProcessor::PresetEntry& entry : entries)
        {
            rowsAreFiles = rowsAreFiles && entry.file.existsAsFile() &&
                           entry.file.getFileNameWithoutExtension() == entry.name;
        }
        check(rowsAreFiles, "every row names the file the browser opens");

        // The step the arrows take (5.3), now the processor's own: the first press from
        // nothing, both directions, and the wrap at either end. A file the folder no longer
        // holds is no row, so the walk starts at the end the press points from.
        const juce::File none;
        check(PluginProcessor::stepPresetEntry({}, none, 1) == -1,
              "an empty folder has no row to step to");
        check(PluginProcessor::stepPresetEntry(entries, none, 1) == 0 &&
                  PluginProcessor::stepPresetEntry(entries, none, -1) == 2,
              "the first press opens the first preset going on and the last going back");
        check(entries.size() == 3 &&
                  PluginProcessor::stepPresetEntry(entries, entries[1].file, 1) == 2 &&
                  PluginProcessor::stepPresetEntry(entries, entries[1].file, -1) == 0,
              "the arrows walk the listing one row at a time");
        check(entries.size() == 3 &&
                  PluginProcessor::stepPresetEntry(entries, entries[2].file, 1) == 0 &&
                  PluginProcessor::stepPresetEntry(entries, entries[0].file, -1) == 2,
              "a step past either end wraps to the other");
        const juce::File gone = folder.getChildFile("Gone.mfxp");
        check(entries.size() == 3 &&
                  PluginProcessor::stepPresetEntry(entries, gone, 1) == 0 &&
                  PluginProcessor::stepPresetEntry(entries, gone, -1) == 2,
              "a preset that disappeared starts the walk at the end the press points from");

        // The player's own words (3.2). A tag and a favourite live beside the folder, not in
        // the document, so filing a preset never rewrites a sound.
        const juce::String alphaText = folder.getChildFile("Alpha.mfxp").loadFileAsString();
        PluginProcessor::setPresetTag(folder, folder.getChildFile("mid.mfxp"), "space");
        PluginProcessor::setPresetFavourite(folder, folder.getChildFile("Zeta.mfxp"), true);
        const std::vector<PluginProcessor::PresetEntry> filed =
            PluginProcessor::listPresetsIn(folder);
        check(filed.size() == 3 && filed[1].tag == "space" && !filed[1].favourite &&
                  filed[2].tag.isEmpty() && filed[2].favourite,
              "a tag and a favourite are read back from the folder's index");
        check(PluginProcessor::presetIndexFile(folder).existsAsFile() &&
                  folder.getChildFile("Alpha.mfxp").loadFileAsString() == alphaText,
              "the index is a file in the folder, and a tagged preset keeps its document");

        const std::vector<PluginProcessor::PresetEntry> byTag =
            PluginProcessor::filterPresetEntries(filed, "#space");
        check(byTag.size() == 1 && byTag[0].name == "mid",
              "a tag filters the list");
        check(PluginProcessor::filterPresetEntries(filed, "#SPACE").size() == 1,
              "a tag matches without regard to case");
        const std::vector<PluginProcessor::PresetEntry> stars =
            PluginProcessor::filterPresetEntries(filed, "*");
        check(stars.size() == 1 && stars[0].name == "Zeta",
              "a star shows only the favourites");
        check(PluginProcessor::filterPresetEntries(filed, "#space *").empty(),
              "every word must match, so two words no row meets leave none");

        // A search finds a row the arrows would not show first: the whole folder steps from
        // Alpha to mid, and the word zet opens Zeta, the row two steps away.
        check(filed.size() == 3 &&
                  PluginProcessor::stepPresetEntry(filed, filed[0].file, 1) == 1,
              "the arrows reach the next row of the whole folder");
        const std::vector<PluginProcessor::PresetEntry> found =
            PluginProcessor::filterPresetEntries(filed, "zet");
        check(found.size() == 1 && found[0].name == "Zeta" &&
                  PluginProcessor::stepPresetEntry(found, juce::File(), 1) == 0,
              "a search finds a file the arrows would not show first");
        check(PluginProcessor::filterPresetEntries(filed, "spa").size() == 1,
              "a plain word matches a tag too");

        // The two marks are separate: setting one leaves the other, and a row that loses both
        // leaves no line at all.
        PluginProcessor::setPresetFavourite(folder, folder.getChildFile("mid.mfxp"), true);
        const std::vector<PluginProcessor::PresetEntry> both =
            PluginProcessor::listPresetsIn(folder);
        check(both.size() == 3 && both[1].tag == "space" && both[1].favourite,
              "a tag and a favourite sit on the same row");
        PluginProcessor::setPresetFavourite(folder, folder.getChildFile("mid.mfxp"), false);
        PluginProcessor::setPresetFavourite(folder, folder.getChildFile("Zeta.mfxp"), false);
        check(PluginProcessor::filterPresetEntries(PluginProcessor::listPresetsIn(folder), "*")
                  .empty(),
              "clearing the last star leaves no favourite");

        check(PluginProcessor::listPresetsIn(folder.getChildFile("absent")).empty(),
              "a folder that is not there lists no presets, rather than failing");

        folder.deleteRecursively();
    }

    // The schema document's example is a preset like any other, so it is read from the source
    // tree and imported: "the example is valid" is then a measurement, not an inspection. This
    // is the last check because it applies the example's values.
    {
        const juce::String markdown =
            juce::File(juce::String(MORPHFX_DOCS_DIR) +
                       juce::File::getSeparatorString() + "Preset-Schema.md")
                .loadFileAsString();
        const int fence = markdown.indexOf("```json");
        const int start = (fence < 0) ? -1 : markdown.indexOfChar(fence, '{');
        const int end = (start < 0) ? -1 : markdown.indexOf(start, "```");
        const juce::String example =
            (end > start) ? markdown.substring(start, end) : juce::String();
        check(example.isNotEmpty(), "the schema document carries a JSON example");

        juce::String exampleError;
        check(example.isNotEmpty() && processor.applyPresetJson(example, exampleError),
              "the schema's example document loads" +
                  (exampleError.isEmpty() ? juce::String() : ": " + exampleError));
    }

    std::printf("preset=%s\n", failures == 0 ? "ok" : "failed");
    return failures == 0 ? 0 : 1;
}
