#pragma once

#include <cstdint>

namespace MorphFX {

/// @brief Stable parameter identifiers.
///
/// The numeric values are part of the public contract: they are written to
/// preset state, exposed over the C ABI and mapped by the plugin adapter, so an
/// existing value must never be renumbered. New parameters get the next unused
/// value and are appended before Count.
enum class ParameterId : std::uint32_t {
    DelayTimeAMs = 0,
    DelayTimeBMs = 1,
    FeedbackA = 2,
    FeedbackB = 3,
    CrossFeedback = 4,
    LfoFrequencyHz = 5,
    LfoDepthMs = 6,
    FilterCutoffHz = 7,
    FilterResonance = 8,
    MorphPosition = 9,
    MorphCurve = 10,
    MorphDurationMs = 11,
    // The Classic surface (Phase 3 task 3). Appended after the morph controls on
    // purpose: the six drive nothing yet, and their defaults are the values that
    // leave the patch sounding as it did before they existed.
    Mix = 12,
    ModFxLevel = 13,
    EchoFxLevel = 14,
    Envelope = 15,
    Lfo2FrequencyHz = 16,
    Lfo2DepthMs = 17,
    // The envelope's target (Phase 3 task 4's wiring slice). The destination is a
    // choice the morph cannot interpolate, and the amount says how far it may
    // move it. Both are program values like the rest of this surface.
    EnvelopeDestination = 18,
    EnvelopeAmount = 19,
    // Modern mode (Phase 4 slice S1): a one-pole low-pass at the output of each delay
    // line, before the feedback matrix, so a repeat loses its high end on every pass.
    // Both default to the top of their range, where the engine bypasses the filter, so a
    // patch that never touches them renders exactly as it did before they existed.
    FeedbackToneA = 20,
    FeedbackToneB = 21,
    // Modern mode (Phase 4 slice S2): a third delay line with a tap - its own line, read at
    // a main head and a shorter one, with its own feedback and one output level. Every one of
    // the four defaults is the neutral value (level 0), so a patch that never touches the
    // structure renders exactly as it did before it existed.
    TapDelayMs = 22,
    TapOffsetMs = 23,
    TapFeedback = 24,
    TapLevel = 25,
    // Modern mode (Phase 4 slice S5a): the shared filter's type - 0 low-pass, 1 high-pass,
    // 2 band-pass. A stepped choice, like the envelope's destination: a filter has no meaning
    // between two types, so a morph takes the nearer end. Low-pass is the default, which is the
    // type every render before this id used.
    FilterType = 26,
    // Modern mode (Phase 4 slice S5b): the four-line feedback delay network. Decay is the
    // seconds a 60 dB tail takes, damping a one-pole in each line's feedback, width the
    // stereo spread of the network's output, and level its share of the wet signal. Level 0 is
    // the default and the bypass, so a patch that never touches the reverb renders exactly as
    // it did before the network existed.
    ReverbDecayS = 27,
    ReverbDampingHz = 28,
    ReverbWidth = 29,
    ReverbLevel = 30,
    // Modern mode (Phase 4 slice S6): the two-head pitch shifter. Semitones is the shift, and
    // level is its share of what the delay paths hear. Level 0 is the default and a true
    // bypass - no reads, no writes and no latency - so a patch that never touches it renders
    // what it rendered before the module existed. Both are per end, so a morph off an end with
    // no pitch ramps the level up from 0 rather than switching the module in.
    PitchSemitones = 31,
    PitchLevel = 32,
    // Modern mode (Phase 4 S9): the family the morph curve belongs to. 0 is the power skew the
    // curve control has always been, and it is the default, so a patch saved before this id
    // plays exactly as it did; 1 is a symmetric S the power law cannot make. A family is a
    // choice, not a fraction, and it shapes a transition rather than an end, so it is
    // controller-owned: a morph must not write it.
    MorphCurveType = 33,
    // Phase 1.4: the end a preview holds while the pair's own position stays where it is. 0 is
    // off, 1 end A, 2 end B. A choice rather than a fraction, and an audition rather than the
    // patch, so the morph must not write it and a preset does not carry it.
    Preview = 34,
    // Phase 2.2: the tap tempo, as a host reaches it. Two taps are a quarter note and this is
    // that tempo, so a row's divisions resolve against it exactly as they resolve against the
    // playhead's. A new id for the preview's reason (1.4): a hosted binary hands a check its own
    // window, not this plugin's editor, so a control a host must reach has to be a parameter.
    // The ends are the tap's own 40 ms and 28 s, inverted; 65 bpm is the manual's default tap,
    // so a row that never taps renders what it rendered before this id existed.
    TapTempoBpm = 35,
    // Phase 2.3: the morph's duration as musical time. 0 is off - MorphDurationMs is the
    // duration - so a patch saved before this id glides for the time it always did; any beat
    // length is that many of the tempo in force's quarter notes, so 4 beats at 60 bpm and 1 at
    // 240 are the same move. Controller-owned like the duration it stands in for: a morph must
    // not write it.
    MorphDurationBeats = 36,
    // The morph sequencer (Feature Plan 3.3): Position becomes something the instrument plays.
    // Eight steps of Position, each held for a length in beats at the tempo in force, looping
    // while On. All ten are controller-owned like the curve and the preview - they describe the
    // pattern, not an end, so a morph must not write them - and 0 is the default, so a patch
    // that never arms the sequencer plays exactly as it did before the ids existed. The default
    // pattern is a ramp from A to B, seven steps of a seventh, so arming it is audible at once.
    SequencerOn = 37,
    SequencerLengthBeats = 38,
    SequencerStep1 = 39,
    SequencerStep2 = 40,
    SequencerStep3 = 41,
    SequencerStep4 = 42,
    SequencerStep5 = 43,
    SequencerStep6 = 44,
    SequencerStep7 = 45,
    SequencerStep8 = 46,
    // Phase 4.1: freeze one end's echo path. A frozen path stops taking input and holds its
    // loop at unity, so that end's repeats sustain instead of decaying while the other end
    // keeps running. Controller-owned and not a program value: it is a performance action,
    // like the preview, so a morph must not write it and a preset does not carry it.
    FreezeA = 47,
    FreezeB = 48,
    // Phase 4.2: ducking. The wet return is lowered while the input is present, by this
    // fraction of its presence: 0 is off, so a patch that never asks for it plays exactly as it
    // did. A pair control like the freeze switches, because there is one wet return to lower;
    // a morph must not write it, and there is no end for it to belong to.
    Ducking = 49,
    // Phase 4.4: where one end's wet leaves its delay paths. Stereo is 0 because that is the
    // routing every render before this id used, so a patch that never asks for another mode
    // sounds as it did. A mode is a program value - it belongs to the patch, so each end
    // carries its own and a morph switches whole at 0.5.
    RoutingMode = 50,
    // Phase 4.5: an end's own output trim, in decibels. The pair's ends can differ in level,
    // and a trim is what lets them sit together under a morph. It is a program value like the
    // rest of the Classic ids - it belongs to the end, so each carries its own, a morph
    // interpolates it and a preset stores it - and 0 dB is unity, so a patch that never trims
    // is untouched.
    EndTrim = 51,
    // Phase 4.6: one end's return turned off. A performance action like the freeze switches
    // and not a program value - the mute is a pair of switches, one per end, that belong to
    // the surface rather than to the patch - so 0 is the default, a morph must not write it
    // and a preset does not carry it. The other end, and the tap and the room the pair shares,
    // keep playing while one end is off.
    MuteA = 52,
    MuteB = 53,
    // Phase 4.3: the first LFO's rate as a division of the tempo in force. 0 is "Rate", the
    // LFO's own Hz control, so a patch that never picks a division modulates exactly as it
    // did. Controller-owned like the tap tempo: the division is the session's choice, not a
    // value of either end, so a morph must not write it and a preset does not carry it. One
    // cycle is the division at TapTempoBpm, which the adapter keeps at the tempo in force.
    LfoDivision = 54,
    // Feature Plan 4.4: a gesture is a sweep of Position that the plugin can play again.
    // Record holds the position of every block it is set on; Play replays those positions over
    // the span they took to capture, so a move found by hand sounds the same twice. Both are
    // performance actions like the freeze switches - 0 is the default, a morph must not write
    // them and a preset does not carry them - so a patch that never records plays what it
    // played before the ids existed.
    GestureRecord = 55,
    GesturePlay = 56,
    // Plan 6.2: the pair's output trim, in decibels. Both ends and the dry leave at this
    // level, so it is the patch's whole level rather than either end's - a controller-owned
    // pair control like the duck, with no end and no program row to belong to. 0 dB is
    // unity, so a patch that never trims is untouched.
    OutputTrim = 57,
    // 7.1: the tilt of the wet return, from dark to bright. It is the pair's, like the duck
    // and the trim - there is one wet return to shape - and 0 is a flat tilt, so a patch that
    // never turns it renders exactly as it did before the id existed. Controller-owned for the
    // duck's reason: a morph publishes its two ends, so a pair value it also published would
    // be overwritten by them.
    WetTilt = 58,
    // 9.2: an end's hand-picked tap division. 0 is Row - the row's own two divisions decide,
    // which is the sound every patch had before the id existed - and the rest are
    // kTapDivisions' entries, so both of that end's echoes take one division of the tap at the
    // tempo in force. A program value like the routing mode's: it belongs to the end, so the
    // adapter gives each end its own copy, a morph takes the nearer end (a division has no
    // meaning between two of them) and a preset stores it.
    TapDivision = 59,
    // 6a: an end's diffusion depth, before its line. One value per end like the trim, so the
    // adapter gives each end a copy, a morph interpolates it and a preset stores it. 0 is the
    // default and the bypass, so no golden moves; the amount scales the taps' coefficient, so a
    // move deepens the smear rather than moving it.
    Diffusion = 60,
    // 8a: the shift each repeat comes back by, inside the end's loop. Stepped over whole
    // semitones, one value per end like the diffusion depth, and 0 is the bypass, so a patch
    // that never shifts renders as it did.
    LoopPitch = 61,
    // M3 of the MIDI sync plan: where the tempo in force comes from. 0 Host, 1 Clock, 2 Tap.
    // A session choice like LFO Division: a morph must not write it and a preset does not
    // carry it. Host ignores the clock's tempo, Clock ignores the host's tempo and Tap
    // ignores both; a tap still overrides Host or Clock until the next source update.
    TempoSource = 62,
    // 11a of the 0.6 plan: an end's loop colour (item 29), the age of its echo loop. Linear
    // over 0..1 with four named stops; 0 is Clean and the exact bypass, and the drive and
    // wobble stage reads it in 11b, so a patch that never moves it renders as it did.
    LoopColour = 63,
    // 12.2 / item 34: the morph drift autopilot. Depth is how far Position swings either
    // side of the held centre and speed is how many cycles it makes each second. Both are
    // controller-owned like the sequencer: 0 depth is the default and the exact bypass, so
    // a patch that never asks for drift renders as it did.
    DriftDepth = 64,
    DriftSpeed = 65,
    // 13.1 / item 31: echo swing. 0 is straight; at 1 each odd repeat moves later by up to
    // half the delay, capped at 125 ms so the small swing lines fit the engine budget. One
    // pair control, controller-owned like the drift, so a morph must not write it and a
    // preset does not carry it.
    EchoSwing = 66,
    // 14.1 / item 33: tape-stop gesture. A momentary pair control: 1 while held slows the
    // wet return to a stop and lowers its level, and 0 spins it back up. Controller-owned
    // like the drift and swing, so a morph does not write it and a preset does not carry it.
    TapeStop = 67,
    // 16.1 / item 32: echo rhythm pattern. Eight on/off steps gate the pair's wet return
    // at the tempo in force. On is 0 by default and the pattern is skipped, so a patch that
    // never asks for it renders as it did. All ten ids are controller-owned pair controls
    // like the sequencer's, so a morph does not write them and a preset carries the pattern.
    EchoGateOn = 68,
    EchoGateLengthBeats = 69,
    EchoGateStep1 = 70,
    EchoGateStep2 = 71,
    EchoGateStep3 = 72,
    EchoGateStep4 = 73,
    EchoGateStep5 = 74,
    EchoGateStep6 = 75,
    EchoGateStep7 = 76,
    EchoGateStep8 = 77,
    // 17.1 / item 30: reverse echo per path. A pair control for each echo path, like the
    // freeze and mute switches: one value each, from 0 forward to 1 backward. Both default to
    // 0, so an untouched patch stays forward, and the morph does not write them because it
    // blends the two returns rather than moving either amount.
    ReverseA = 78,
    ReverseB = 79,
    Count = 80
};

/// @brief The number of Position steps the sequencer plays (3.3). The ids run from
///        SequencerStep1 to SequencerStep8 without a gap.
inline constexpr std::uint32_t kSequencerStepCount = 8;
/// @brief The number of on/off steps in the echo rhythm pattern (16.1). The ids run from
///        EchoGateStep1 to EchoGateStep8 without a gap.
inline constexpr std::uint32_t kEchoGateStepCount = 8;

/// One length the Sequencer page's division picker offers (3.3), in quarter notes: a
/// sixteenth through two bars of 4/4.
struct SequencerDivision {
    const char* name;
    float beats;
};

inline constexpr SequencerDivision kSequencerDivisions[] = {
    {"1/16", 0.25f}, {"1/8", 0.5f}, {"1/4", 1.0f},
    {"1/2", 2.0f},  {"1 bar", 4.0f}, {"2 bars", 8.0f}};

/// @brief How many choices kSequencerDivisions holds.
inline constexpr int kSequencerDivisionCount =
    static_cast<int>(sizeof(kSequencerDivisions) / sizeof(kSequencerDivisions[0]));

/// One choice the LFO's division box offers (4.3): a name, and the quarter notes one LFO
/// cycle spans. Rate is the first choice and spans 0, which means the Hz control runs the LFO.
struct LfoDivision {
    const char* name;
    float beats;
};

inline constexpr LfoDivision kLfoDivisions[] = {{"Rate", 0.0f},  {"1/16", 0.25f},
                                               {"1/8", 0.5f},  {"1/4", 1.0f},
                                               {"1/2", 2.0f},  {"1 bar", 4.0f},
                                               {"2 bars", 8.0f}};

/// @brief How many choices kLfoDivisions holds, Rate included.
inline constexpr int kLfoDivisionCount =
    static_cast<int>(sizeof(kLfoDivisions) / sizeof(kLfoDivisions[0]));

/// One choice an end's tap division offers (9.2): the note value, and how many of them a
/// quarter note holds - 0 for Row, which leaves the row's own divisions in charge.
struct TapDivision {
    const char* name;
    int perQuarter;
};

inline constexpr TapDivision kTapDivisions[] = {{"Row", 0},  {"1/16", 16}, {"1/8", 8},
                                               {"1/4", 4},  {"1/2", 2},   {"1/1", 1}};

/// @brief How many choices kTapDivisions holds, Row included.
inline constexpr int kTapDivisionCount =
    static_cast<int>(sizeof(kTapDivisions) / sizeof(kTapDivisions[0]));

/// One stop the loop colour list offers (11a): its name and the value it writes.
struct LoopColourStop {
    const char* name;
    float value;
};

inline constexpr LoopColourStop kLoopColourStops[] = {{"Clean", 0.0f},
                                                      {"Warm", 1.0f / 3.0f},
                                                      {"Worn", 2.0f / 3.0f},
                                                      {"Old", 1.0f}};

/// @brief How many stops the loop colour list holds, Clean through Old.
inline constexpr int kLoopColourCount =
    static_cast<int>(sizeof(kLoopColourStops) / sizeof(kLoopColourStops[0]));

/// @brief The stop a loop colour value names (11a): the nearest one, the lower on a tie.
int nearestLoopColour(float value);

/// @brief The name of the stop a loop colour value names (11a).
const char* loopColourName(float value);

/// @brief The choice a parameter value names (9.2): the nearest whole choice, clamped into
///        the table. 0 is Row.
int nearestTapDivision(float value);

/// @brief How many of a note value one quarter note holds (9.2): 0 for Row, 8 for "1/8".
int tapDivisionDivisor(float value);

/// @brief One division at a tempo (9.2): a quarter note over `division`, clamped to the delay
///        parameter's range. -1 for a division of 0 or no tempo - there is nothing to resolve.
float delayMsForDivision(int division, double bpm);

/// @brief The choice a parameter value names (4.3): the nearest whole choice, clamped into
///        the table. 0 is Rate.
int nearestLfoDivision(float value);

/// @brief The quarter notes one LFO cycle spans at a division value (4.3): 0 for Rate, so the
///        Hz control is in charge.
float lfoDivisionBeats(float value);

/// @brief The division a beat count names: the nearest one, and the shorter on a tie.
///
/// The parameter stores beats, so a preset or an automation lane can hold a value between
/// two choices; this is what the picker shows and what a preset reader keeps.
int nearestSequencerDivision(float beats);

/// @brief Number of addressable parameters (Count itself is not a parameter).
inline constexpr std::uint32_t kParameterCount =
    static_cast<std::uint32_t>(ParameterId::Count);

/// @brief Where one end's wet leaves its delay paths (Phase 4.4).
///
/// A mode is a choice, not a fraction: there is no routing between two designs, so the table
/// makes `ParameterId::RoutingMode` Stepped and a morph takes the nearer end.
enum class RoutingMode : std::uint8_t {
    /// Each channel as it arrived - the engine as it has always been.
    Stereo = 0,
    /// On the other channel, so one repeat later it answers from the far side.
    PingPong = 1,
    /// Both channels equal, so the end sits in the middle.
    Mono = 2,
    Count = 3
};

/// @brief How many modes `RoutingMode` names.
inline constexpr std::uint32_t kRoutingModeCount =
    static_cast<std::uint32_t>(RoutingMode::Count);

/// @brief The routing mode a parameter value names (Phase 4.4): the nearest whole choice,
///        because a value between two modes names no routing at all.
RoutingMode routingModeFromValue(float value);

/// @brief Where the tempo in force comes from (M3).
enum class TempoSource : std::uint8_t {
    /// The host's playhead; the clock's tempo is ignored.
    Host = 0,
    /// The MIDI clock's tempo; the host's tempo is ignored.
    Clock = 1,
    /// The tap tempo parameter; the host and clock tempos are ignored.
    Tap = 2,
    Count = 3
};

/// @brief How many sources `TempoSource` names.
inline constexpr std::uint32_t kTempoSourceCount =
    static_cast<std::uint32_t>(TempoSource::Count);

/// @brief The source a parameter value names: the nearest whole choice.
TempoSource tempoSourceFromValue(float value);

/// @brief The name one source shows in the host and the window: Host, Clock or Tap.
const char* tempoSourceName(TempoSource source);

/// @brief The linear gain an end's trim names (Phase 4.5).
///
/// Exactly 0 dB is exactly 1.0f rather than whatever `pow(10, 0)` is on the day, because the
/// engine skips the multiply at unity and the bit-identity of an untrimmed patch rests on it.
float endTrimGain(float decibels);

/// @brief How a parameter moves between two morph configurations.
enum class InterpolationPolicy : std::uint8_t {
    /// Owned by the morph controller, not an A/B program value. A morph must
    /// not write it.
    None = 0,
    /// Straight line between the endpoints.
    Linear = 1,
    /// Constant ratio between two positive endpoints (frequency, Q, time).
    Logarithmic = 2,
    /// A choice that has no meaning between its values, so a morph takes the nearer
    /// endpoint instead of interpolating. Used by parameters that select behaviour
    /// rather than measure it.
    Stepped = 3
};

/// @brief How a parameter's range is laid out across 0..1 for host automation and
///        state.
///
/// This is the mapping a host draws its automation curve in, so it decides how much
/// travel each part of the range gets. It is not the same question as how the morph
/// interpolates between two configurations, which is InterpolationPolicy.
enum class NormalisationCurve : std::uint8_t {
    /// Even steps of the parameter's unit across the travel.
    Linear = 0,
    /// Even steps of ratio, so every octave gets the same amount of travel and the
    /// midpoint is the geometric mean. Requires minValue > 0.
    Logarithmic = 1
};

/// @brief What the envelope follower moves. The parameter value of
/// ParameterId::EnvelopeDestination is one of these, rounded to the nearest.
/// None leaves the engine untouched: the follower still runs, but its output is
/// multiplied by nothing.
enum class EnvelopeDestination : std::uint8_t {
    None = 0,
    LfoDepth = 1,
    Lfo2Depth = 2,
    FeedbackA = 3,
    FeedbackB = 4,
    CrossFeedback = 5,
    FilterCutoff = 6,
    EchoFxLevel = 7,
    /// Path A's output level - the counterpart of EchoFxLevel, for a program side that sits
    /// at the A end of the morph, where path B's level is faded out and cannot be heard.
    ModFxLevel = 8,
    /// The morph itself (6.3). A cell aimed here moves the axis, so an LFO row or the
    /// follower sweeps the pair from one end to the other. The pair's Position keeps its own
    /// value: the move is the modulation's, and it is not written back.
    Position = 9
};

/// Number of destinations, including None.
inline constexpr std::uint32_t kEnvelopeDestinationCount = 10;

/// @brief Round a parameter value to a destination, clamped into the enum.
/// Non-finite input is None.
EnvelopeDestination envelopeDestinationFromValue(float value);

/// @brief Static description of a parameter.
struct ParameterInfo {
    ParameterId id;
    const char* name;   ///< Stable machine-readable name, not a display string
    const char* unit;   ///< "ms", "Hz", "st" or "" for a unitless value
    float minValue;
    float maxValue;
    float defaultValue;
    float smoothingMs;  ///< Ramp length applied by the engine; 0 = immediate
    InterpolationPolicy interpolation;
    NormalisationCurve normalisation;  ///< Layout of 0..1 for host and state
};

/// @return true for every id below Count
bool isValidParameterId(ParameterId id);

/// @return the description, or nullptr for an unknown id
const ParameterInfo* getParameterInfo(ParameterId id);

/// @brief Clamp a requested value into the parameter's range.
/// Non-finite requests fall back to the default so a NaN can never reach the
/// audio path.
float clampParameterValue(ParameterId id, float value);

/// @brief Map a value to 0..1 (clamped) for host automation and state.
float normaliseParameter(ParameterId id, float value);

/// @brief Map 0..1 back to the parameter's range (clamped).
float denormaliseParameter(ParameterId id, float normalised);

/// @brief Interpolate one parameter between two configuration values.
///
/// `position` is the shaped morph position in 0..1 and is clamped. The
/// endpoints are returned exactly, so a completed morph lands on the configured
/// value. Parameters with InterpolationPolicy::None return `from` unchanged, and
/// a Stepped parameter returns the nearer endpoint.
float interpolateParameter(ParameterId id, float from, float to, float position);

} // namespace MorphFX
