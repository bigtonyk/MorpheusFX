#include "PresetSchema.h"

#include "MorphController.h"
#include "Parameter.h"

#include <cmath>
#include <limits>

namespace MorphFX::PresetSchema
{
// Version 8 added a morph field rather than a Modern id, so the newest id's version is a floor
// of this build's document version rather than equal to it. The id list itself is pinned in
// PluginProcessor, beside the ids.
static_assert(PluginProcessor::kModernIdVersion.back() <= kVersion,
              "no Modern id arrives in a version this build does not write");
// Versions 8 and 16 added a field of the document's own rather than a program id, so the newest
// id's version is a floor here too.
static_assert(PluginProcessor::kProgramIdVersion.back() <= kVersion,
              "no program id arrives in a version this build does not write");
static_assert(PresetSchema::kEndTrimVersion <= PluginProcessor::kProgramIdVersion.back(),
              "no program id arrives earlier than the trim's gate");
static_assert(PresetSchema::kWetTiltVersion <= kVersion,
              "the wet tilt arrives no later than the document version this build writes");
static_assert(PresetSchema::kRandomSourceVersion <= kVersion,
              "the drawn row arrives no later than the document version this build writes");
static_assert(PresetSchema::kEchoGateVersion <= kVersion,
              "the echo gate arrives no later than the document version this build writes");
static_assert(PresetSchema::kReverseVersion <= kVersion,
              "the reverse amounts arrive no later than the document version this build writes");

namespace {

/// The value a JSON object names, in the shape the writer emits it: a number, never a string
/// or a boolean. A missing property is a missing field, not a zero.
bool readNumber(const juce::var& object, const juce::String& name, const juce::String& path,
                float& out, juce::String& error)
{
    const juce::var value = object.getProperty(juce::Identifier(name), {});
    if (value.isVoid())
    {
        error = path + " is missing";
        return false;
    }

    if (!value.isInt() && !value.isInt64() && !value.isDouble())
    {
        error = path + " is not a number";
        return false;
    }

    const double number = value.isDouble()
                              ? static_cast<double>(value)
                              : static_cast<double>(static_cast<juce::int64>(value));
    if (!std::isfinite(number))
    {
        error = path + " is not finite";
        return false;
    }

    out = static_cast<float>(number);
    return true;
}

/// A whole number, in the shape the writer emits a choice: JSON `1`, never `1.0` or "1". Used
/// for the document's version and for every value that names a member of a fixed set.
bool readWhole(const juce::var& object, const juce::String& name, const juce::String& path,
               int& out, juce::String& error)
{
    const juce::var value = object.getProperty(juce::Identifier(name), {});
    if (!value.isInt() && !value.isInt64())
    {
        error = path + " is missing or not an integer";
        return false;
    }
    if (value.isInt())
    {
        out = static_cast<int>(value);
        return true;
    }
    // A JSON integer larger than an int is held as int64: refuse it rather than narrow it,
    // because narrowing 4294967297 would make it read as version 1 or slot 0.
    const juce::int64 wide = static_cast<juce::int64>(value);
    if (wide < static_cast<juce::int64>(std::numeric_limits<int>::min()) ||
        wide > static_cast<juce::int64>(std::numeric_limits<int>::max()))
    {
        error = path + " is outside the integer range";
        return false;
    }
    out = static_cast<int>(wide);
    return true;
}

/// A number inside the range the engine itself accepts for that parameter. A value outside
/// it is refused rather than clamped: clamping would import a sound nobody wrote.
bool readRanged(const juce::var& object, const juce::String& name, const juce::String& path,
                MorphFX::ParameterId id, float& out, juce::String& error)
{
    if (!readNumber(object, name, path, out, error))
    {
        return false;
    }

    const MorphFX::ParameterInfo* const info = MorphFX::getParameterInfo(id);
    if (info != nullptr && (out < info->minValue || out > info->maxValue))
    {
        error = path + " " + juce::String(static_cast<double>(out)) + " is outside " +
                juce::String(static_cast<double>(info->minValue)) + ".." +
                juce::String(static_cast<double>(info->maxValue));
        return false;
    }
    return true;
}

/// Read one pattern's eight step numbers, each inside its parameter's range.
bool readSteps(const juce::var& container, const juce::String& key, const juce::String& path,
               ParameterId firstStep, std::uint32_t count, float* out, juce::String& error)
{
    const juce::var steps = container.getProperty(key, {});
    const juce::Array<juce::var>* const list = steps.getArray();
    if (list == nullptr || list->size() != static_cast<int>(count))
    {
        error = path + " is missing or does not name eight steps";
        return false;
    }
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const auto id = static_cast<ParameterId>(
            static_cast<std::uint32_t>(firstStep) + i);
        const juce::var& value = list->getReference(static_cast<int>(i));
        if (value.isVoid() || (!value.isInt() && !value.isInt64() && !value.isDouble()))
        {
            error = path + "[" + juce::String(static_cast<int>(i)) + "] is not a number";
            return false;
        }
        const double number =
            value.isDouble()
                ? static_cast<double>(value)
                : static_cast<double>(static_cast<juce::int64>(value));
        const MorphFX::ParameterInfo* const info = getParameterInfo(id);
        if (!std::isfinite(number) || number < info->minValue || number > info->maxValue)
        {
            error = path + "[" + juce::String(static_cast<int>(i)) + "] " +
                    juce::String(number) + " is outside " +
                    juce::String(static_cast<double>(info->minValue)) + ".." +
                    juce::String(static_cast<double>(info->maxValue));
            return false;
        }
        out[i] = static_cast<float>(number);
    }
    return true;
}

const char* scopeName(Scope scope)
{
    return scope == Scope::a ? "a" : scope == Scope::b ? "b" : "pair";
}
} // namespace

juce::String toJson(const Preset& preset)
{
    auto* const root = new juce::DynamicObject();
    root->setProperty("schema", kDocumentName);
    root->setProperty("version", kVersion);
    root->setProperty("mode", kModeClassic);
    root->setProperty("end", scopeName(preset.scope));

    const auto divisionBeats = [](float beats) {
        return static_cast<double>(
            kSequencerDivisions[nearestSequencerDivision(beats)].beats);
    };
    const auto writeSteps = [](juce::DynamicObject& object, const auto& values) {
        juce::Array<juce::var> list;
        for (const float value : values) {
            list.add(static_cast<double>(value));
        }
        object.setProperty("steps", juce::var(list));
    };

    // A pair carries the axis; a one-end document does not, because position, curve and the two
    // durations describe the pair rather than either end (version 11).
    const bool pair = preset.scope == Scope::pair;
    if (pair)
    {
        auto* const morph = new juce::DynamicObject();
        morph->setProperty("position", static_cast<double>(preset.position));
        morph->setProperty("curve", static_cast<double>(preset.curve));
        morph->setProperty("durationMs", static_cast<double>(preset.durationMs));
        // A whole family value, because a family is a choice and not a fraction of one.
        morph->setProperty("curveFamily", preset.curveFamily);
        // The beat length beside the millisecond duration, because a glide obeys the
        // milliseconds only when the count is 0 or the session has no tempo to resolve it
        // against (version 10).
        morph->setProperty("beats", static_cast<double>(preset.beats));
        // The sequencer's pattern (version 12): the switch, a step's length in beats and the
        // eight Positions it plays. A pair's pattern, like the axis, so a one-end document
        // carries none and an older reader ignores the field. The field stays a count of beats,
        // but only one a division names, so an automation lane that left the parameter between
        // two choices is written as the choice the picker shows.
        auto* const sequencer = new juce::DynamicObject();
        sequencer->setProperty("on", preset.sequencerOn);
        sequencer->setProperty("lengthBeats", divisionBeats(preset.sequencerLengthBeats));
        writeSteps(*sequencer, preset.sequencerSteps);
        morph->setProperty("sequencer", juce::var(sequencer));
        root->setProperty("morph", juce::var(morph));

        // The pair's duck depth (version 13), at the root rather than under "morph":
        // it is a pair control, not part of the axis. A one-end document carries none.
        root->setProperty("ducking", static_cast<double>(preset.ducking));

        // The pair's wet tilt (version 16), beside the duck's depth and for the same reason:
        // one wet return means one value, and a one-end document carries none.
        root->setProperty("wetTilt", static_cast<double>(preset.wetTilt));

        // The echo rhythm gate (version 22), beside the duck and the tilt: it gates the pair's
        // one wet return, so it is a pair control and a one-end document carries none.
        auto* const echoGate = new juce::DynamicObject();
        echoGate->setProperty("on", preset.echoGateOn);
        echoGate->setProperty("lengthBeats", divisionBeats(preset.echoGateLengthBeats));
        writeSteps(*echoGate, preset.echoGateSteps);
        root->setProperty("echoGate", juce::var(echoGate));
    }

    // The reverse amounts (version 23), at the root like the gate. A pair carries both paths,
    // while a one-end document carries only the path it names, so importing it leaves the
    // other path's reverse amount untouched.
    auto* const reverse = new juce::DynamicObject();
    if (pair || preset.scope == Scope::a)
    {
        reverse->setProperty("a", static_cast<double>(preset.reverseA));
    }
    if (pair || preset.scope == Scope::b)
    {
        reverse->setProperty("b", static_cast<double>(preset.reverseB));
    }
    root->setProperty("reverse", juce::var(reverse));

    // Floats widen to doubles exactly and are read back the same way, so a document recalls
    // the values it stored rather than a rounded copy. Every field the reader requires is
    // written: a document is the whole sound, never a diff against a default.
    const auto addSide = [](juce::DynamicObject& parameters, char side, const auto& values,
                            const auto& modern) {
        auto* const block = new juce::DynamicObject();
        for (std::size_t i = 0; i < values.size(); ++i)
        {
            block->setProperty(
                PluginProcessor::programParameterId(PluginProcessor::kProgramParameters[i], side),
                static_cast<double>(values[i]));
        }
        for (std::size_t i = 0; i < modern.size(); ++i)
        {
            block->setProperty(
                PluginProcessor::programParameterId(PluginProcessor::kModernParameters[i], side),
                static_cast<double>(modern[i]));
        }
        parameters.setProperty(side == 'a' ? "a" : "b", juce::var(block));
    };

    auto* const parameters = new juce::DynamicObject();
    if (pair)
    {
        addSide(*parameters, 'a', preset.a, preset.modernA);
        addSide(*parameters, 'b', preset.b, preset.modernB);
    }
    else if (preset.scope == Scope::a)
    {
        addSide(*parameters, 'a', preset.a, preset.modernA);
    }
    else
    {
        addSide(*parameters, 'b', preset.b, preset.modernB);
    }
    root->setProperty("parameters", juce::var(parameters));

    // The module set per end (S12a), as names in ModuleType order: a document says which
    // modules it means, and a version-9 reader requires both lists.
    auto* const modules = new juce::DynamicObject();
    const auto addModules = [](juce::DynamicObject& block, char side,
                               const GraphTopology& topology) {
        juce::Array<juce::var> names;
        for (std::size_t i = 0; i < kModuleCount; ++i) {
            const auto module = static_cast<ModuleType>(i);
            if (topology.has(module)) {
                names.add(juce::var(moduleName(module)));
            }
        }
        block.setProperty(side == 'a' ? "a" : "b", juce::var(names));
    };
    if (pair)
    {
        addModules(*modules, 'a', preset.modulesA);
        addModules(*modules, 'b', preset.modulesB);
    }
    else if (preset.scope == Scope::a)
    {
        addModules(*modules, 'a', preset.modulesA);
    }
    else
    {
        addModules(*modules, 'b', preset.modulesB);
    }
    root->setProperty("modules", juce::var(modules));

    // The matrix is program data, so it is written as cells rather than keys: only the cells
    // that exist, per side. A patch that routes nothing writes two empty arrays.
    auto* const matrix = new juce::DynamicObject();
    const auto addGrid = [](juce::DynamicObject& block, char side, const MatrixGrid& grid) {
        juce::Array<juce::var> cells;
        for (std::uint32_t source = 0; source < kMatrixSourceCount; ++source) {
            for (std::uint32_t destination = 1; destination <= kMatrixDestinationCount;
                 ++destination) {
                const int weight = grid.get(source, destination);
                if (weight == 0) {
                    continue;
                }
                auto* const cell = new juce::DynamicObject();
                cell->setProperty("source", static_cast<int>(source));
                cell->setProperty("destination", static_cast<int>(destination));
                cell->setProperty("depth", static_cast<double>(weight) / 100.0);
                cells.add(juce::var(cell));
            }
        }
        block.setProperty(side == 'a' ? "a" : "b", juce::var(cells));
    };
    if (pair)
    {
        addGrid(*matrix, 'a', preset.matrixA);
        addGrid(*matrix, 'b', preset.matrixB);
    }
    else if (preset.scope == Scope::a)
    {
        addGrid(*matrix, 'a', preset.matrixA);
    }
    else
    {
        addGrid(*matrix, 'b', preset.matrixB);
    }
    root->setProperty("matrix", juce::var(matrix));

    return juce::JSON::toString(juce::var(root), false);
}

std::optional<Preset> fromJson(const juce::String& json, juce::String& error)
{
    error.clear();

    juce::var document;
    const juce::Result parsed = juce::JSON::parse(json, document);
    if (parsed.failed())
    {
        error = "not JSON: " + parsed.getErrorMessage();
        return std::nullopt;
    }
    if (!document.isObject())
    {
        error = "the document is not a JSON object";
        return std::nullopt;
    }

    const auto readString = [&document, &error](const char* name, juce::String& out) {
        const juce::var value = document.getProperty(juce::Identifier(name), {});
        if (value.isVoid())
        {
            error = juce::String(name) + " is missing";
            return false;
        }
        if (!value.isString())
        {
            error = juce::String(name) + " is not a string";
            return false;
        }
        out = value.toString();
        return true;
    };

    juce::String schema;
    if (!readString("schema", schema))
    {
        return std::nullopt;
    }
    if (schema != kDocumentName)
    {
        error = "schema \"" + schema + "\" is not " + kDocumentName;
        return std::nullopt;
    }

    int version = 0;
    if (!readWhole(document, "version", "version", version, error))
    {
        return std::nullopt;
    }
    if (version < kLegacyVersion || version > kVersion)
    {
        error = "version " + juce::String(version) + " is not supported; this reader is version " +
                juce::String(kVersion);
        return std::nullopt;
    }

    juce::String mode;
    if (!readString("mode", mode))
    {
        return std::nullopt;
    }
    if (mode != kModeClassic)
    {
        error = "mode \"" + mode + "\" is not " + kModeClassic;
        return std::nullopt;
    }

    // What the document is (version 11): a pair, or one end to load on its own. A document
    // older than the field was always a pair, which is what it translates to; a document that
    // names neither the pair nor a side is refused rather than guessed at.
    Preset preset;
    if (version >= kEndVersion)
    {
        juce::String endName;
        if (!readString("end", endName))
        {
            return std::nullopt;
        }
        if (endName == "pair")
        {
            preset.scope = Scope::pair;
        }
        else if (endName == "a")
        {
            preset.scope = Scope::a;
        }
        else if (endName == "b")
        {
            preset.scope = Scope::b;
        }
        else
        {
            error = "end \"" + endName + "\" is not pair, a or b";
            return std::nullopt;
        }
    }
    const bool pair = preset.scope == Scope::pair;

    // The axis belongs to the pair. A one-end document carries none, and a morph block an end
    // document happens to hold is ignored like any other key this shape does not use.
    if (pair)
    {
        const juce::var morph = document.getProperty("morph", {});
        if (!morph.isObject())
        {
            error = "morph is missing";
            return std::nullopt;
        }

        if (!readRanged(morph, "position", "morph.position", ParameterId::MorphPosition,
                        preset.position, error) ||
            !readRanged(morph, "curve", "morph.curve", ParameterId::MorphCurve, preset.curve,
                        error) ||
            !readRanged(morph, "durationMs", "morph.durationMs", ParameterId::MorphDurationMs,
                        preset.durationMs, error))
        {
            return std::nullopt;
        }

        // The curve family is a choice, not a fraction: a document stores the family its sound
        // plays through, so only a whole family value is read, and one outside the enum is
        // refused rather than clamped. A document older than the control is Power, the law
        // every render before S9 used.
        if (version >= kCurveFamilyVersion)
        {
            if (!readWhole(morph, "curveFamily", "morph.curveFamily", preset.curveFamily,
                           error))
            {
                return std::nullopt;
            }
            // A family is a member of the enum, not a number on the control's continuum: half
            // of one names no shape.
            if (preset.curveFamily < 0 ||
                preset.curveFamily >= static_cast<int>(MorphCurveFamily::Count))
            {
                error = "morph.curveFamily " + juce::String(preset.curveFamily) +
                        " is not a curve family";
                return std::nullopt;
            }
        }

        // The beat length is the second way of saying how long a glide takes (version 10). A
        // document older than it carried milliseconds alone, which is what a count of 0 means,
        // so the default is that glide rather than a guess; a current document states the
        // count, and a value outside the control's range is refused like every other.
        if (version >= kBeatsVersion &&
            !readRanged(morph, "beats", "morph.beats", ParameterId::MorphDurationBeats,
                        preset.beats, error))
        {
            return std::nullopt;
        }

        // The sequencer's pattern (version 12). An older document played none, so it
        // translates to off, a one-beat step and the ramp the controls ship with: the pattern
        // that would have been there if the sequencer had existed and stayed off. From version
        // 12 the block is required, and a step count other than eight is refused rather than
        // padded, because a pattern of another length is a different pattern.
        preset.sequencerOn = 0;
        preset.sequencerLengthBeats =
            getParameterInfo(ParameterId::SequencerLengthBeats)->defaultValue;
        for (std::uint32_t i = 0; i < kSequencerStepCount; ++i)
        {
            const auto id = static_cast<ParameterId>(
                static_cast<std::uint32_t>(ParameterId::SequencerStep1) + i);
            preset.sequencerSteps[i] = getParameterInfo(id)->defaultValue;
        }
        if (version >= kSequencerVersion)
        {
            const juce::var sequencer = morph.getProperty("sequencer", {});
            if (!sequencer.isObject())
            {
                error = "morph.sequencer is missing";
                return std::nullopt;
            }

            int on = 0;
            if (!readWhole(sequencer, "on", "morph.sequencer.on", on, error))
            {
                return std::nullopt;
            }
            if (on < 0 || on > 1)
            {
                error = "morph.sequencer.on " + juce::String(on) + " is not 0 or 1";
                return std::nullopt;
            }
            preset.sequencerOn = on;

            if (!readRanged(sequencer, "lengthBeats", "morph.sequencer.lengthBeats",
                            ParameterId::SequencerLengthBeats, preset.sequencerLengthBeats,
                            error))
            {
                return std::nullopt;
            }
            // The document stores beats and the page offers divisions, so a value between two
            // choices - a hand-edited file, or one written by an older reader - loads as the
            // nearest division, the shorter on a tie.
            preset.sequencerLengthBeats =
                kSequencerDivisions[nearestSequencerDivision(preset.sequencerLengthBeats)]
                    .beats;
            if (!readSteps(sequencer, "steps", "morph.sequencer.steps",
                           ParameterId::SequencerStep1, kSequencerStepCount,
                           preset.sequencerSteps.data(), error))
            {
                return std::nullopt;
            }
        }

        // The pair's duck depth (version 13). A document older than the control carried no
        // duck, and a patch that never asks for one plays at 0, so 0 is what an older
        // document translates to. From version 13 the field is required, like every other
        // value the pair carries.
        if (version >= kDuckingVersion &&
            !readRanged(document, "ducking", "ducking", ParameterId::Ducking,
                        preset.ducking, error))
        {
            return std::nullopt;
        }

        // The pair's wet tilt (version 16). A document older than the control carried no tilt,
        // and its build returned a flat wet, so 0 is what an older document translates to. From
        // version 16 the field is required, like every other value the pair carries.
        if (version >= kWetTiltVersion &&
            !readRanged(document, "wetTilt", "wetTilt", ParameterId::WetTilt,
                        preset.wetTilt, error))
        {
            return std::nullopt;
        }

        // The echo rhythm gate (version 22). An older document had no gate, so it translates
        // to off with the default step length and alternating pattern; from version 22 the
        // block is required, and a step list other than eight is refused rather than padded.
        preset.echoGateOn = 0;
        preset.echoGateLengthBeats =
            getParameterInfo(ParameterId::EchoGateLengthBeats)->defaultValue;
        for (std::uint32_t i = 0; i < kEchoGateStepCount; ++i)
        {
            const auto id = static_cast<ParameterId>(
                static_cast<std::uint32_t>(ParameterId::EchoGateStep1) + i);
            preset.echoGateSteps[i] = getParameterInfo(id)->defaultValue;
        }
        if (version >= kEchoGateVersion)
        {
            const juce::var echoGate = document.getProperty("echoGate", {});
            if (!echoGate.isObject())
            {
                error = "echoGate is missing";
                return std::nullopt;
            }
            int on = 0;
            if (!readWhole(echoGate, "on", "echoGate.on", on, error))
            {
                return std::nullopt;
            }
            if (on < 0 || on > 1)
            {
                error = "echoGate.on " + juce::String(on) + " is not 0 or 1";
                return std::nullopt;
            }
            preset.echoGateOn = on;
            if (!readRanged(echoGate, "lengthBeats", "echoGate.lengthBeats",
                            ParameterId::EchoGateLengthBeats, preset.echoGateLengthBeats,
                            error))
            {
                return std::nullopt;
            }
            preset.echoGateLengthBeats =
                kSequencerDivisions[nearestSequencerDivision(preset.echoGateLengthBeats)]
                    .beats;
            if (!readSteps(echoGate, "steps", "echoGate.steps", ParameterId::EchoGateStep1,
                           kEchoGateStepCount, preset.echoGateSteps.data(), error))
            {
                return std::nullopt;
            }
        }
    }

    // The reverse amounts (version 23). Older documents were written by a build whose echoes
    // were forward, so both translate to 0. A pair document states both paths; a one-end
    // document states only its own path, and a missing side is refused by name.
    if (version >= kReverseVersion)
    {
        const juce::var reverse = document.getProperty("reverse", {});
        if (!reverse.isObject())
        {
            error = "reverse is missing";
            return std::nullopt;
        }
        if (preset.scope != Scope::b &&
            !readRanged(reverse, "a", "reverse.a", ParameterId::ReverseA, preset.reverseA,
                        error))
        {
            return std::nullopt;
        }
        if (preset.scope != Scope::a &&
            !readRanged(reverse, "b", "reverse.b", ParameterId::ReverseB, preset.reverseB,
                        error))
        {
            return std::nullopt;
        }
    }

    const juce::var parameters = document.getProperty("parameters", {});
    if (!parameters.isObject())
    {
        error = "parameters is missing";
        return std::nullopt;
    }

    // A pair document carries both ends, so both are required. A one-end document carries the
    // side it names, and the other end is not read because the document is not applied to it.
    const std::size_t firstSide =
        preset.scope == Scope::pair ? 0 : (preset.scope == Scope::a ? 0 : 1);
    const std::size_t sideCount = pair ? 2 : 1;

    for (std::size_t side = firstSide; side < firstSide + sideCount; ++side)
    {
        const char letter = side == 0 ? 'a' : 'b';
        const juce::var block = parameters.getProperty(letter == 'a' ? "a" : "b", {});
        if (!block.isObject())
        {
            error = juce::String("parameters.") + letter + " is missing";
            return std::nullopt;
        }

        for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
        {
            const ParameterId id = PluginProcessor::kProgramParameters[i];
            const juce::String key = PluginProcessor::programParameterId(id, letter);
            float& value = side == 0 ? preset.a[i] : preset.b[i];
            // A document predates the program ids it does not carry - version 14 the routing
            // mode (4.4) - and such a document was written by a build with one routing, so
            // that id's default is the sound it described rather than a guess.
            if (version < PluginProcessor::kProgramIdVersion[i])
            {
                value = getParameterInfo(id)->defaultValue;
                continue;
            }
            if (!readRanged(block, key, "parameters." + key, id, value, error))
            {
                return std::nullopt;
            }
        }

        // A document predates the Modern ids it does not carry - version 1 all of them, version
        // 2 the tap ids, version 4 the filter type. Such a document described a pair with no
        // damping, no tap and one low-pass, and those parameters' defaults are those exact
        // sounds, so the default is what it translates to - not a guess, and not a value the
        // author could have written.
        for (std::size_t i = 0; i < PluginProcessor::kModernParameterCount; ++i)
        {
            const ParameterId id = PluginProcessor::kModernParameters[i];
            float& value = side == 0 ? preset.modernA[i] : preset.modernB[i];
            const bool carried = version >= PluginProcessor::kModernIdVersion[i];
            if (!carried)
            {
                value = getParameterInfo(id)->defaultValue;
                continue;
            }
            const juce::String key = PluginProcessor::programParameterId(id, letter);
            if (!readRanged(block, key, "parameters." + key, id, value, error))
            {
                return std::nullopt;
            }
        }
    }

    // Version 9 adds the module set per end (S12a). A document older than it described a pair
    // whose engine built every module, so that is what it translates to. A name this build does
    // not know, a repeat, or a set validateTopology() rejects is refused rather than repaired:
    // the reader only accepts what it can reproduce exactly.
    if (version >= kModulesVersion)
    {
        const juce::var modules = document.getProperty("modules", {});
        if (!modules.isObject())
        {
            error = "modules is missing";
            return std::nullopt;
        }
        for (std::size_t side = firstSide; side < firstSide + sideCount; ++side)
        {
            const char letter = side == 0 ? 'a' : 'b';
            const juce::var list = modules.getProperty(letter == 'a' ? "a" : "b", {});
            if (!list.isArray())
            {
                error = juce::String("modules.") + letter + " is missing";
                return std::nullopt;
            }
            const juce::Array<juce::var>* names = list.getArray();
            GraphTopology topology;
            for (int i = 0; i < names->size(); ++i)
            {
                const juce::var& item = names->getReference(i);
                if (!item.isString())
                {
                    error = "modules." + juce::String(letter) + "[" + juce::String(i) +
                            "] is not a name";
                    return std::nullopt;
                }
                ModuleType module{};
                if (!moduleTypeFromName(item.toString().toStdString(), module))
                {
                    error = "modules." + juce::String(letter) + " names \"" +
                            item.toString() + "\", which is not a module";
                    return std::nullopt;
                }
                if (topology.has(module))
                {
                    error = "modules." + juce::String(letter) + " repeats \"" +
                            item.toString() + "\"";
                    return std::nullopt;
                }
                topology.add(module);
            }
            if (validateTopology(topology) != GraphError::None)
            {
                error =
                    "modules." + juce::String(letter) + " is not a graph the engine can build";
                return std::nullopt;
            }
            (side == 0 ? preset.modulesA : preset.modulesB) = topology;
        }
    }

    // Version 4 adds the matrix. A v3 document carried no routing and an empty grid is the
    // routing it described; a version-4 document without the block is read the same way, and a
    // cell is refused rather than clamped when any of its three numbers is out of range.
    if (version >= kMatrixVersion) {
        const juce::var matrix = document.getProperty("matrix", {});
        if (!matrix.isVoid()) {
            if (!matrix.isObject()) {
                error = "matrix is not an object";
                return std::nullopt;
            }
            // The drawn row is version 17's (8.2). An older document was written by a build
            // with three rows, so a fourth in one names a row that build could not have
            // written, and it is refused rather than folded onto the envelope.
            const int sourceCount = version >= kRandomSourceVersion
                                        ? static_cast<int>(kMatrixSourceCount)
                                        : static_cast<int>(kMatrixSourceCount) - 1;
            for (std::size_t side = firstSide; side < firstSide + sideCount; ++side) {
                const char letter = side == 0 ? 'a' : 'b';
                const juce::var cells = matrix.getProperty(letter == 'a' ? "a" : "b", {});
                if (cells.isVoid()) {
                    continue;
                }
                const juce::String path = juce::String("matrix.") + letter;
                if (!cells.isArray()) {
                    error = path + " is not an array";
                    return std::nullopt;
                }

                MatrixGrid& grid = side == 0 ? preset.matrixA : preset.matrixB;
                std::array<bool, kMatrixCellCount> seen{};
                for (int index = 0; index < cells.size(); ++index) {
                    const juce::var cell = cells[index];
                    const juce::String at = path + "[" + juce::String(index) + "]";
                    if (!cell.isObject()) {
                        error = at + " is not an object";
                        return std::nullopt;
                    }

                    int source = 0;
                    int destination = 0;
                    if (!readWhole(cell, "source", at + ".source", source, error) ||
                        !readWhole(cell, "destination", at + ".destination", destination,
                                   error))
                    {
                        return std::nullopt;
                    }

                    if (source < 0 || source >= sourceCount) {
                        error = at + ".source " + juce::String(source) + " is not a source";
                        return std::nullopt;
                    }
                    if (destination < 1 ||
                        destination > static_cast<int>(kMatrixDestinationCount)) {
                        error = at + ".destination " + juce::String(destination) +
                                " is not a destination";
                        return std::nullopt;
                    }

                    float depth = 0.0f;
                    if (!readNumber(cell, "depth", at + ".depth", depth, error)) {
                        return std::nullopt;
                    }
                    if (depth < -1.0f || depth > 1.0f) {
                        error = at + ".depth " + juce::String(static_cast<double>(depth)) +
                                " is outside -1..1";
                        return std::nullopt;
                    }

                    const std::size_t slot = static_cast<std::size_t>(source) *
                                             kMatrixDestinationCount +
                                             static_cast<std::size_t>(destination) - 1;
                    if (seen[slot]) {
                        error = at + " duplicates a cell already given for this source";
                        return std::nullopt;
                    }
                    seen[slot] = true;
                    grid.set(static_cast<std::uint32_t>(source),
                             static_cast<std::uint32_t>(destination),
                             static_cast<int>(std::lround(static_cast<double>(depth) *
                                                          kMatrixWeightMax)));
                }
            }
        }
    }

    return preset;
}
}
