#include "PresetSchema.h"

#include "MorphController.h"
#include "Parameter.h"

#include <cmath>

namespace MorphFX::PresetSchema
{
// Version 8 added a morph field rather than a Modern id, so the newest id's version is a floor
// of this build's document version rather than equal to it. The id list itself is pinned in
// PluginProcessor, beside the ids.
static_assert(PluginProcessor::kModernIdVersion.back() <= kVersion,
              "no Modern id arrives in a version this build does not write");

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
} // namespace

juce::String toJson(const Preset& preset)
{
    auto* const root = new juce::DynamicObject();
    root->setProperty("schema", kDocumentName);
    root->setProperty("version", kVersion);
    root->setProperty("mode", kModeClassic);

    auto* const morph = new juce::DynamicObject();
    morph->setProperty("position", static_cast<double>(preset.position));
    morph->setProperty("curve", static_cast<double>(preset.curve));
    morph->setProperty("durationMs", static_cast<double>(preset.durationMs));
    // A whole family value, because a family is a choice and not a fraction of one.
    morph->setProperty("curveFamily", preset.curveFamily);
    root->setProperty("morph", juce::var(morph));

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
    addSide(*parameters, 'a', preset.a, preset.modernA);
    addSide(*parameters, 'b', preset.b, preset.modernB);
    root->setProperty("parameters", juce::var(parameters));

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
    addGrid(*matrix, 'a', preset.matrixA);
    addGrid(*matrix, 'b', preset.matrixB);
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

    const juce::var versionValue = document.getProperty("version", {});
    if (!versionValue.isInt() && !versionValue.isInt64())
    {
        error = "version is missing or not an integer";
        return std::nullopt;
    }
    const int version = versionValue.isInt()
                            ? static_cast<int>(versionValue)
                            : static_cast<int>(static_cast<juce::int64>(versionValue));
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

    const juce::var morph = document.getProperty("morph", {});
    if (!morph.isObject())
    {
        error = "morph is missing";
        return std::nullopt;
    }

    Preset preset;
    if (!readRanged(morph, "position", "morph.position", ParameterId::MorphPosition,
                    preset.position, error) ||
        !readRanged(morph, "curve", "morph.curve", ParameterId::MorphCurve, preset.curve, error) ||
        !readRanged(morph, "durationMs", "morph.durationMs", ParameterId::MorphDurationMs,
                    preset.durationMs, error))
    {
        return std::nullopt;
    }

    // The curve family is a choice, not a fraction: a document stores the family its sound
    // plays through, so only a whole family value is read, and one outside the enum is refused
    // rather than clamped. A document older than the control is Power, the law every render
    // before S9 used.
    if (version >= kCurveFamilyVersion)
    {
        const juce::var family = morph.getProperty("curveFamily", {});
        if (!family.isInt() && !family.isInt64())
        {
            error = "morph.curveFamily is missing or not an integer";
            return std::nullopt;
        }
        preset.curveFamily = family.isInt()
                                 ? static_cast<int>(family)
                                 : static_cast<int>(static_cast<juce::int64>(family));
        if (preset.curveFamily < 0 ||
            preset.curveFamily >= static_cast<int>(MorphCurveFamily::Count))
        {
            error = "morph.curveFamily " + juce::String(preset.curveFamily) +
                    " is not a curve family";
            return std::nullopt;
        }
    }

    const juce::var parameters = document.getProperty("parameters", {});
    if (!parameters.isObject())
    {
        error = "parameters is missing";
        return std::nullopt;
    }

    for (std::size_t side = 0; side < 2; ++side)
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
            for (std::size_t side = 0; side < 2; ++side) {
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

                    const auto readWhole = [&cell, &at, &error](const char* name,
                                                                int& out) {
                        const juce::var value = cell.getProperty(juce::Identifier(name), {});
                        if (!value.isInt() && !value.isInt64()) {
                            error = at + "." + name + " is missing or not an integer";
                            return false;
                        }
                        out = value.isInt() ? static_cast<int>(value)
                                            : static_cast<int>(static_cast<juce::int64>(value));
                        return true;
                    };

                    int source = 0;
                    int destination = 0;
                    if (!readWhole("source", source) ||
                        !readWhole("destination", destination)) {
                        return std::nullopt;
                    }
                    if (source < 0 || source >= static_cast<int>(kMatrixSourceCount)) {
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
