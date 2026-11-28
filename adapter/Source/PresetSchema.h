#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <optional>

#include "PluginProcessor.h"

/// @brief The portable preset document (`docs/Preset-Schema.md`), version 1.
///
/// A preset is one A/B pair: both ends' seventeen program values in engine units and the
/// three morph controls. It is not host state and not the user bank: nothing here names a
/// program, a register, a file or a build, so the same document describes the same sound in
/// the plugin and in the HaloLoop bridge. Parameter keys are the adapter's stable ids
/// (`a<id>`/`b<id>`), never display names or array positions.
namespace MorphFX::PresetSchema
{
inline constexpr const char* kDocumentName = "morphfx-engine-preset";
inline constexpr int kVersion = 1;
inline constexpr const char* kModeClassic = "classic";
/// The file extension the editor's chooser uses. The format is the JSON text itself, so a
/// preset copied out of a project or pasted into another tool still reads.
inline constexpr const char* kFileExtension = "mfxp";

struct Preset
{
    float position{};
    float curve{};
    float durationMs{};
    std::array<float, PluginProcessor::kProgramParameterCount> a{};
    std::array<float, PluginProcessor::kProgramParameterCount> b{};
};

/// @brief Serialise one pair. The writer emits every field the reader requires - both
///        full ends, not a diff against anything - so a document is the whole sound.
juce::String toJson(const Preset& preset);

/// @brief Parse and validate a document.
///
/// Returns nothing and sets `error` for anything this reader cannot reproduce exactly: the
/// wrong document name, another version, another mode, a missing field, a value outside its
/// parameter's range, or malformed JSON. Unknown keys are ignored, which is how a document
/// written by a later build still opens here with every field this version knows. On success
/// the whole document is present; the caller applies all of it or none of it.
std::optional<Preset> fromJson(const juce::String& json, juce::String& error);
}
