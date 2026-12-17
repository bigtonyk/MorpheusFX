#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <optional>

#include "GraphTopology.h"
#include "PluginProcessor.h"

/// @brief The portable preset document (`docs/Preset-Schema.md`), version 23.
///
/// A preset is one A/B pair: both ends' Classic values, both ends' Modern values,
/// the morph's five values (position, curve, family, and the duration in milliseconds and
/// in beats), the sequencer's pattern (version 12), the pair's duck depth (version 13) and each
/// end's routing mode (version 14), each end's output trim (version 15), the pair's wet tilt
/// (version 16), each end's tap division (version 18), each end's diffusion (version 19),
/// each end's loop pitch (version 20), each end's loop colour (version 21), the pair's echo
/// rhythm gate (version 22) and each path's reverse amount (version 23), in engine units.
/// It is not host state and not the user bank:
/// nothing here names a program, a register, a file or a build, so the same document describes
/// the same sound in the plugin and in the HaloLoop bridge. Parameter keys are the adapter's
/// stable ids (`a<id>`/`b<id>`), never display names or array positions.
///
/// Each version adds to the same document: version 2 the two feedback-damping ids, version 3
/// the four tap-structure ids, version 4 the modulation matrix, version 5 the filter type,
/// version 6 the reverb's four ids, version 7 the shifter's two, version 8 the morph curve
/// family, version 9 the module set per end, version 10 the morph's beat length, version 11 the
/// one-end document, version 12 the morph sequencer, version 13 the pair's duck depth,
/// version 14 the routing mode, version 15 the end trim, version 16 the wet tilt, version 17
/// the matrix's drawn row, version 18 the tap division, version 19 the diffusion, version 20
/// the loop pitch, version 21 the loop colour, version 22 the echo rhythm gate and version 23
/// the reverse amounts. An older
/// document is still read, and its
/// faithful translation is the ids and fields it predates at their default - the bypass for
/// the damping, level 0 for the tap, the
/// reverb and the pitch, no cells for the matrix, low-pass for the type, Power for the family
/// - because that is the sound the document described. The bump is deliberate: an older reader
/// must refuse a newer file rather than drop a control and play a different sound under the
/// same name.
namespace MorphFX::PresetSchema
{
inline constexpr const char* kDocumentName = "morphfx-engine-preset";
inline constexpr int kVersion = 23;
/// The version that named what the document is. Earlier documents were always a pair, which is
/// what they translate to; from version 11 a document says whether it carries a pair or one
/// end, and a one-end document is applied to one end alone - its own unless the importer asks
/// for the other.
inline constexpr int kEndVersion = 11;
/// The version that added the module set per end (S12a). Earlier documents carried no sets, and
/// an engine with every module is the graph they described.
inline constexpr int kModulesVersion = 9;
/// The version that added the matrix block. Earlier documents carried no routing, which is an
/// empty grid.
inline constexpr int kMatrixVersion = 4;
/// The version that added the morph curve family. Earlier documents had no family control, so
/// they were written by a build whose only curve was the power law, and Power is what they
/// translate to.
inline constexpr int kCurveFamilyVersion = 8;
/// The version that added the morph's beat length. Earlier documents carried the millisecond
/// duration alone, and a glide was that duration - which is exactly what a beat length of 0
/// means, so 0 is what they translate to.
inline constexpr int kBeatsVersion = 10;
/// The version that added the morph sequencer (3.3). Earlier documents played no pattern, so
/// they translate to off - the switch's default - with the step length and the ramp the
/// controls ship with; nothing they could have written is lost, because they had no pattern.
inline constexpr int kSequencerVersion = 12;
/// The version that added the pair's duck depth (4.2). Earlier documents were written by a
/// build that could not duck, and 0 - the depth a patch that never asks for it plays at - is
/// what they translate to.
inline constexpr int kDuckingVersion = 13;
/// The version that added the per-end routing mode (4.4). Earlier documents were written by a
/// build with one routing, and Stereo - the mode it played - is what they translate to.
inline constexpr int kRoutingModeVersion = 14;
/// The version that added each end's output trim (4.5). Earlier documents were written by a
/// build without the control, and 0 dB - unity - is the level their build returned at.
inline constexpr int kEndTrimVersion = 15;
/// The version that added the pair's wet tilt (7.1). Earlier documents were written by a build
/// with a flat wet return, and 0 - the tilt such a patch plays at - is what they translate to.
inline constexpr int kWetTiltVersion = 16;
/// The version that added the pair's echo rhythm gate (16.1). Earlier documents were written by
/// a build whose wet return had no gate, so they translate to off with the default pattern.
inline constexpr int kEchoGateVersion = 22;
/// The version that added each echo path's reverse amount (17.1). Earlier documents were
/// written by a build whose echoes were forward, so both amounts translate to 0.
inline constexpr int kReverseVersion = 23;
/// The version that added the matrix's drawn row (8.2). Earlier documents had three sources, so
/// a fourth in one is refused: no build before this one could have written it.
inline constexpr int kRandomSourceVersion = 17;
/// The versions this reader translates, by filling the Modern ids each one predates with their
/// default. They are read, never written. Which version introduced which id lives beside the
/// list itself (`PluginProcessor::kModernIdVersion`), so the two cannot drift.
inline constexpr int kLegacyVersion = 1;
inline constexpr const char* kModeClassic = "classic";
/// The file extension the editor's chooser uses. The format is the JSON text itself, so a
/// preset copied out of a project or pasted into another tool still reads.
inline constexpr const char* kFileExtension = "mfxp";

/// What a document carries: the whole pair, or one end of one. A one-end document is an end's
/// program data - its values, routing and module set - and nothing of the pair's axis, because
/// position, curve, the two durations and the sequencer's pattern describe both ends rather
/// than either.
enum class Scope
{
    pair,
    a,
    b
};

struct Preset
{
    Scope scope{Scope::pair};
    float position{};
    float curve{};
    float durationMs{};
    /// The morph's duration in beats, 0 for the millisecond one (schema version 10). The count
    /// is the pair's musical duration; the tempo it resolves against belongs to the session, so
    /// a document stores the count and keeps durationMs for the glide a tempo-less one plays.
    float beats{};
    /// The pair's duck depth (schema version 13): one value, because there is one wet return
    /// to lower, and a one-end document carries none - it is not either end's.
    float ducking{};
    /// The pair's wet tilt (schema version 16): -1 dark to 1 bright, one value because there is
    /// one wet return to shape, and a one-end document carries none - it is not either end's.
    float wetTilt{};
    /// The morph sequencer's pattern (schema version 12): whether it runs, how long a step is
    /// held in beats, and the eight Positions it plays. A pattern is the pair's, like the axis,
    /// so a one-end document carries none; a document older than the control played no pattern,
    /// and off is what it translates to.
    int sequencerOn{};
    float sequencerLengthBeats{};
    std::array<float, PluginProcessor::kSequencerStepCount> sequencerSteps{};
    /// The echo rhythm gate (schema version 22): whether it runs, how long a step is held in
    /// beats, and the eight on/off steps that gate the wet return. A pair control like the
    /// sequencer's pattern, so a one-end document carries none; older documents played no gate,
    /// and off is what they translate to.
    int echoGateOn{};
    float echoGateLengthBeats{};
    std::array<float, PluginProcessor::kEchoGateStepCount> echoGateSteps{};
    /// Each echo path's reverse amount (schema version 23): 0 forward to 1 backward. A pair
    /// document carries both sides; a one-end document carries only its own side's amount.
    float reverseA{};
    float reverseB{};
    /// The family the morph plays through: 0 power, 1 smooth (schema version 8). A choice
    /// rather than a fraction, and the value the engine's control resolves to, so a document
    /// reopens as the shape it exported rather than as a rounding of the host's automation.
    int curveFamily{};
    std::array<float, PluginProcessor::kProgramParameterCount> a{};
    std::array<float, PluginProcessor::kProgramParameterCount> b{};
    /// The Modern ids, in PluginProcessor::kModernParameters order. An older document arrives
    /// here with the ids it predates at their metadata default: it carried no damping, no tap
    /// and no reverb, and those defaults are the bypass and silence, so the pair it described
    /// is the pair that loads.
    std::array<float, PluginProcessor::kModernParameterCount> modernA{};
    std::array<float, PluginProcessor::kModernParameterCount> modernB{};
    /// Each end's matrix cells. Program data, written as cells rather than parameter keys: a
    /// patch that routes nothing carries none, which is what an older document translates to.
    MatrixGrid matrixA{};
    MatrixGrid matrixB{};
    /// The modules each end builds (schema version 9). A set is the graph, not a label: the
    /// engine allocates and processes what it names (S12a). A version-8 document carried none,
    /// so it loads `full()` at both ends - which is what it played.
    GraphTopology modulesA{GraphTopology::full()};
    GraphTopology modulesB{GraphTopology::full()};
};

/// @brief Serialise a preset in the shape its scope names: a pair (both full ends, the axis,
///        the module sets - not a diff against anything) or one end on its own (that end's
///        values, set and routing, and no axis).
juce::String toJson(const Preset& preset);

/// @brief Parse and validate a document.
///
/// Accepts every version up to this build's, translating what a version predates to its
/// default.
/// Returns
/// nothing and sets `error` for anything this reader cannot reproduce exactly: the wrong
/// document name, a version it does not know, another mode, a missing field, a value outside
/// its parameter's range, or malformed JSON. Unknown keys are ignored, which is how a document
/// written by a later build still opens here with every field this version knows. On success
/// the whole document is present; the caller applies all of it or none of it.
std::optional<Preset> fromJson(const juce::String& json, juce::String& error);
}
