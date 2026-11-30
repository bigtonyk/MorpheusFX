#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <optional>

#include "PluginProcessor.h"

/// @brief The portable preset document (`docs/Preset-Schema.md`), version 4.
///
/// A preset is one A/B pair: both ends' seventeen Classic values, both ends' Modern values
/// and the three morph controls, in engine units. It is not host state and not the user bank:
/// nothing here names a program, a register, a file or a build, so the same document describes
/// the same sound in the plugin and in the HaloLoop bridge. Parameter keys are the adapter's
/// stable ids (`a<id>`/`b<id>`), never display names or array positions.
///
/// Each version adds to the same document: version 2 the two feedback-damping ids, version 3
/// the four tap-structure ids, version 4 the modulation matrix. An older document is still
/// read, and its faithful translation is the ids it predates at their default - the bypass for
/// the damping, level 0 for the tap, no cells for the matrix - because that is the sound the
/// document described. The bump is deliberate: an older reader must refuse a newer file rather
/// than drop a control and play a different sound under the same name.
namespace MorphFX::PresetSchema
{
inline constexpr const char* kDocumentName = "morphfx-engine-preset";
inline constexpr int kVersion = 4;
/// The version that added the matrix block. Earlier documents carried no routing, which is an
/// empty grid.
inline constexpr int kMatrixVersion = 4;
/// The versions this reader translates, by filling the Modern ids each one predates with their
/// default. They are read, never written.
inline constexpr int kLegacyVersion = 1;
/// The version that added the feedback-damping ids (the first `kDampingIdCount` entries of
/// PluginProcessor::kModernParameters). Version 1 predates all of them, version 2 all of the
/// tap ids.
inline constexpr int kDampingVersion = 2;
inline constexpr std::size_t kDampingIdCount = 2;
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
    /// The Modern ids, in PluginProcessor::kModernParameters order. An older document arrives
    /// here with the ids it predates at their metadata default: it carried no damping and no
    /// tap, and those defaults are the bypass and silence, so the pair it described is the
    /// pair that loads.
    std::array<float, PluginProcessor::kModernParameterCount> modernA{};
    std::array<float, PluginProcessor::kModernParameterCount> modernB{};
    /// Each end's matrix cells. Program data, written as cells rather than parameter keys: a
    /// patch that routes nothing carries none, which is what an older document translates to.
    MatrixGrid matrixA{};
    MatrixGrid matrixB{};
};

/// @brief Serialise one pair. The writer emits every field the reader requires - both
///        full ends, not a diff against anything - so a document is the whole sound.
juce::String toJson(const Preset& preset);

/// @brief Parse and validate a document.
///
/// Accepts versions 1 to 4, translating what a version predates to its default.
/// Returns
/// nothing and sets `error` for anything this reader cannot reproduce exactly: the wrong
/// document name, a version it does not know, another mode, a missing field, a value outside
/// its parameter's range, or malformed JSON. Unknown keys are ignored, which is how a document
/// written by a later build still opens here with every field this version knows. On success
/// the whole document is present; the caller applies all of it or none of it.
std::optional<Preset> fromJson(const juce::String& json, juce::String& error);
}
