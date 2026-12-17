#include "Parameter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace MorphFX {

namespace {

// Order matters: entry i must describe ParameterId i. The static assertions
// below fail the build if an id is renumbered or a range is malformed.
constexpr std::array<ParameterInfo,
                     static_cast<std::size_t>(kParameterCount)> kParameterTable{{
    {ParameterId::DelayTimeAMs, "delayTimeA", "ms", 0.0f, 2000.0f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    {ParameterId::DelayTimeBMs, "delayTimeB", "ms", 0.0f, 2000.0f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    {ParameterId::FeedbackA, "feedbackA", "", -0.9f, 0.9f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    {ParameterId::FeedbackB, "feedbackB", "", -0.9f, 0.9f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    {ParameterId::CrossFeedback, "crossFeedback", "", -0.9f, 0.9f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    // Frequency and Q are heard as ratios, so a linear travel would spend half the
    // knob above 10 Hz and above 10 kHz and squeeze every slow rate and every low
    // cutoff into the first few percent.
    {ParameterId::LfoFrequencyHz, "lfoFrequency", "Hz", 0.01f, 20.0f, 0.5f, 50.0f,
     InterpolationPolicy::Logarithmic, NormalisationCurve::Logarithmic},
    {ParameterId::LfoDepthMs, "lfoDepth", "ms", 0.0f, 2000.0f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    {ParameterId::FilterCutoffHz, "filterCutoff", "Hz", 20.0f, 20000.0f, 1000.0f,
     20.0f, InterpolationPolicy::Logarithmic, NormalisationCurve::Logarithmic},
    {ParameterId::FilterResonance, "filterResonance", "", 0.5f, 20.0f, 1.0f, 20.0f,
     InterpolationPolicy::Logarithmic, NormalisationCurve::Logarithmic},
    {ParameterId::MorphPosition, "morphPosition", "", 0.0f, 1.0f, 0.0f, 30.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::MorphCurve, "morphCurve", "", 0.0f, 1.0f, 0.5f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::MorphDurationMs, "morphDuration", "ms", 1.0f, 30000.0f, 1000.0f,
     20.0f, InterpolationPolicy::None, NormalisationCurve::Linear},
    // The Classic surface, inert until the engine uses them (tasks 4-5). Their
    // defaults are neutral - fully wet, unity levels, envelope off, no second-LFO
    // modulation - so a patch saved before they existed still sounds the same.
    {ParameterId::Mix, "mix", "", 0.0f, 1.0f, 1.0f, 20.0f, InterpolationPolicy::Linear,
     NormalisationCurve::Linear},
    {ParameterId::ModFxLevel, "modFxLevel", "", 0.0f, 1.0f, 1.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    {ParameterId::EchoFxLevel, "echoFxLevel", "", 0.0f, 1.0f, 1.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    {ParameterId::Envelope, "envelope", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    {ParameterId::Lfo2FrequencyHz, "lfo2Frequency", "Hz", 0.01f, 20.0f, 0.5f, 50.0f,
     InterpolationPolicy::Logarithmic, NormalisationCurve::Logarithmic},
    {ParameterId::Lfo2DepthMs, "lfo2Depth", "ms", 0.0f, 2000.0f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    // A destination is a choice between whole values, so a morph takes the nearer
    // endpoint rather than averaging two behaviours into one that does not exist.
    {ParameterId::EnvelopeDestination, "envelopeDestination", "", 0.0f,
     static_cast<float>(kEnvelopeDestinationCount) - 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::Stepped, NormalisationCurve::Linear},
    {ParameterId::EnvelopeAmount, "envelopeAmount", "", -1.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    // Modern feedback damping (Phase 4 S1). A cutoff is heard as a ratio, and the default
    // sits at the top of the range where the engine bypasses the filter entirely: 20 kHz - 1
    // would still colour the loop and change every existing render.
    {ParameterId::FeedbackToneA, "feedbackToneA", "Hz", 200.0f, 20000.0f, 20000.0f,
     20.0f, InterpolationPolicy::Logarithmic, NormalisationCurve::Logarithmic},
    {ParameterId::FeedbackToneB, "feedbackToneB", "Hz", 200.0f, 20000.0f, 20000.0f,
     20.0f, InterpolationPolicy::Logarithmic, NormalisationCurve::Logarithmic},
    // The third delay structure (Phase 4 S2). Its own line is capped at the 500 ms its delay
    // control spans, which is what keeps it inside the preflight's memory ceiling; the tap is
    // a second read head inside that same line, so it costs no memory of its own. Level 0 is
    // the default and gates the output, so the structure is inaudible until it is asked for.
    {ParameterId::TapDelayMs, "tapDelay", "ms", 1.0f, 500.0f, 250.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    {ParameterId::TapOffsetMs, "tapOffset", "ms", 1.0f, 500.0f, 80.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    {ParameterId::TapFeedback, "tapFeedback", "", -0.9f, 0.9f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    {ParameterId::TapLevel, "tapLevel", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    // The filter's type (Phase 4 S5a). A choice of three, stepped because there is no
    // filter between a low-pass and a band-pass; low-pass is what every render before the
    // id used, so the default leaves them bit-identical.
    {ParameterId::FilterType, "filterType", "", 0.0f, 2.0f, 0.0f, 20.0f,
     InterpolationPolicy::Stepped, NormalisationCurve::Linear},
    // The reverb (Phase 4 S5b). A decay and a damping are heard as ratios, so both travel
    // logarithmically and morph logarithmically; the damping's default sits at the top of its
    // range, where the network bypasses the one-pole, so the default is a clear tail rather
    // than one coloured by a filter that is nominally open. Width and level are fractions of
    // the network's output, and level's default of 0 is the bypass.
    {ParameterId::ReverbDecayS, "reverbDecay", "s", 0.2f, 20.0f, 2.0f, 20.0f,
     InterpolationPolicy::Logarithmic, NormalisationCurve::Logarithmic},
    {ParameterId::ReverbDampingHz, "reverbDamping", "Hz", 200.0f, 20000.0f, 20000.0f,
     20.0f, InterpolationPolicy::Logarithmic, NormalisationCurve::Logarithmic},
    {ParameterId::ReverbWidth, "reverbWidth", "", 0.0f, 1.0f, 1.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    {ParameterId::ReverbLevel, "reverbLevel", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    // The shifter (Phase 4 S6). Semitones are a logarithmic unit already, so the travel is even
    // steps of it rather than of ratio, and a morph averages two shifts the way a player would
    // expect; level is the share of the shift the delay paths hear, with 0 the bypass that
    // leaves a patch bit-identical and reports no latency. Both ramp over the usual 20 ms, so a
    // host jump in either is a glide rather than a click.
    {ParameterId::PitchSemitones, "pitchSemitones", "st", -12.0f, 12.0f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    {ParameterId::PitchLevel, "pitchLevel", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    // The curve family (Phase 4 S9). Controller-owned like the curve it refines, and 0 - the
    // power skew - is the default, so the row changes no existing render. The choice is whole:
    // morphCurveFamilyFromValue() rounds it and clamps it into the two families.
    {ParameterId::MorphCurveType, "morphCurveType", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    // The preview (Phase 1.4): which end's sound is held while the pair's own position stays
    // where it is. Controller-owned like the curve family, and 0 - off - is the default, so a
    // patch that never previews renders what it rendered before the row existed. The choice is
    // whole (the adapter rounds it, 1 being A and 2 B). Its 20 ms ramp is the table's rule for
    // a host jump rather than a claim about the sound: what changes is already A's or B's
    // values, which the engine ramps itself.
    {ParameterId::Preview, "preview", "", 0.0f, 2.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    // The tap tempo (Phase 2.2), a quarter note as bpm: 60000 / the interval between two taps.
    // Controller-owned like the preview - a global control, not an A/B program value, and a
    // morph must not write it. Linear rather than logarithmic because the resolve reads the
    // value itself, and the adapter reads it raw for the same reason the playhead's tempo is
    // raw: a tap is a tempo, not a ramp.
    {ParameterId::TapTempoBpm, "tapTempoBpm", "bpm", 60000.0f / 28000.0f, 1500.0f, 65.0f,
     20.0f, InterpolationPolicy::None, NormalisationCurve::Linear},
    // Phase 2.3: the morph's duration in beats, 0 leaving MorphDurationMs as the duration. A
    // beat is the tempo in force's quarter note, so a host automating this gets the same move
    // at any tempo; 32 beats at the manual's 65 bpm is 29.5 s, and the millisecond duration
    // still caps nothing when this is set - a beat length is the duration it names.
    {ParameterId::MorphDurationBeats, "morphBeats", "beats", 0.0f, 32.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    // The morph sequencer (3.3). A pattern is a row of Positions, so every id is
    // controller-owned like the curve: a morph moves between ends and must not rewrite the
    // pattern while it runs. On is 0 and the pattern's first step is 0, so an untouched patch
    // plays what it played before the ids existed; the remaining steps ramp to B, which makes
    // arming the sequencer audible without editing it first. A length is a count of quarter
    // notes at the tempo in force, 0.125 (a thirty-second) to 8 (two bars of 4/4), so a step
    // follows a tempo change the way a beat length does. The page offers the divisions in
    // kSequencerDivisions rather than this continuous range; the value stays beats, so a
    // preset and an automation lane keep the range they had.
    {ParameterId::SequencerOn, "sequencerOn", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::SequencerLengthBeats, "sequencerLength", "beats", 0.125f, 8.0f, 1.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::SequencerStep1, "sequencerStep1", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::SequencerStep2, "sequencerStep2", "", 0.0f, 1.0f, 1.0f / 7.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::SequencerStep3, "sequencerStep3", "", 0.0f, 1.0f, 2.0f / 7.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::SequencerStep4, "sequencerStep4", "", 0.0f, 1.0f, 3.0f / 7.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::SequencerStep5, "sequencerStep5", "", 0.0f, 1.0f, 4.0f / 7.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::SequencerStep6, "sequencerStep6", "", 0.0f, 1.0f, 5.0f / 7.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::SequencerStep7, "sequencerStep7", "", 0.0f, 1.0f, 6.0f / 7.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::SequencerStep8, "sequencerStep8", "", 0.0f, 1.0f, 1.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    // Phase 4.1: freeze per end. A switch, not a fraction, and off by default, so an untouched
    // patch plays exactly as it did. Controller-owned like the pattern: a morph must not write
    // a performance action, and a preset does not carry it.
    {ParameterId::FreezeA, "freezeA", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::FreezeB, "freezeB", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    // Phase 4.2: ducking. The wet is lowered by this fraction of the input's presence, so 0 -
    // the default - leaves an untouched patch bit-identical and 1 takes the wet fully out of
    // the way while sound arrives. Controller-owned like the freeze switches: a pair control,
    // not one end's value.
    {ParameterId::Ducking, "ducking", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    // Phase 4.4: where one end's wet leaves. A mode is a choice of three, so a morph takes
    // the nearer end rather than averaging two routings into one that does not exist; 0 -
    // Stereo - is the default, so an untouched patch renders what it rendered before.
    {ParameterId::RoutingMode, "routingMode", "", 0.0f, 2.0f, 0.0f, 20.0f,
     InterpolationPolicy::Stepped, NormalisationCurve::Linear},
    // Phase 4.5: an end's output trim, in decibels. 0 dB - the default - is exactly unity,
    // so an untrimmed patch is bit-identical; a pair's ends can sit a long way apart, so the
    // range is wide enough to bring two of them together without being a second Mix.
    {ParameterId::EndTrim, "endTrim", "dB", -24.0f, 24.0f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    // Phase 4.6: one end's return turned off. A switch, not a fraction, and off by default, so
    // an untouched patch plays exactly as it did. Stepped like the freeze switches: a mute is a
    // state, and the smoother below still ramps the gain so the switch does not click.
    {ParameterId::MuteA, "muteA", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::MuteB, "muteB", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    // Phase 4.3: the LFO's rate as a division. The value is a choice - 0 is Rate, the Hz
    // control, and the rest are kLfoDivisions' entries - so the range is the table's. It is
    // controller-owned like the tap tempo: the division is the session's, not an end's, so a
    // preset does not carry it and a morph must not write it. Its policy is None for that
    // reason. Stepped used to let the controller publish each end's default - Rate - over a
    // host's value on every block, so the choice never reached the sound.
    {ParameterId::LfoDivision, "lfoDivision", "", 0.0f,
     static_cast<float>(kLfoDivisionCount - 1), 0.0f, 20.0f, InterpolationPolicy::None,
     NormalisationCurve::Linear},
    // Plan 4.4: the gesture recorder and its transport. A switch each, off by default, and
    // controller-owned like the pattern: the buffer is a performance action, not an end's
    // value, so a morph must not write either and a preset does not carry them.
    {ParameterId::GestureRecord, "gestureRecord", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::GesturePlay, "gesturePlay", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    // Plan 6.2: the pair's output trim, in decibels, after both ends and the dry/wet. 0 dB is
    // exactly unity, so an untrimmed patch is bit-identical; the range is an end's trim's,
    // because the pair needs the headroom one end has. None rather than Linear, like the duck:
    // a morph publishes every interpolated value from its two ends, so a pair control it also
    // published would be overwritten by the ends' copies - a level the session sets is not a
    // value either end carries.
    {ParameterId::OutputTrim, "outputTrim", "dB", -24.0f, 24.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    // 7.1: the wet return's tone tilt. -1 is dark and 1 is bright, and 0 - the default - is
    // a flat tilt the engine skips, so an untouched patch is bit-identical. None like the duck
    // and the trim: the tilt is the pair's, and a morph must not publish an end's copy over it.
    {ParameterId::WetTilt, "wetTilt", "", -1.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    // 9.2: an end's tap division. A choice, so a morph takes the nearer end rather than
    // averaging two divisions into one nobody picked; the range is the table's and 0 - Row -
    // is the default, so a patch that never picks one resolves exactly as it did.
    {ParameterId::TapDivision, "tapDivision", "", 0.0f,
     static_cast<float>(kTapDivisionCount - 1), 0.0f, 20.0f, InterpolationPolicy::Stepped,
     NormalisationCurve::Linear},
    // 6a: an end's diffusion. A fraction like the tap's level: 0 is the bypass and 1 the deepest
    // smear the taps give. Linear, and 20 ms of ramp as the table's rule, so a host's jump moves
    // the coefficient rather than stepping it.
    {ParameterId::Diffusion, "diffusion", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    // 8a: an end's loop pitch. A choice like the tap division, so a morph takes the nearer end
    // rather than averaging two shifts; 0 is the bypass and the default, so a patch that never
    // shifts renders as it did.
    {ParameterId::LoopPitch, "loopPitch", "st", -12.0f, 12.0f, 0.0f, 20.0f,
     InterpolationPolicy::Stepped, NormalisationCurve::Linear},
    // M3 of the MIDI sync plan: the tempo source, a stepped session choice like LFO Division.
    // 0 Host is the default, so an untouched session keeps the host's tempo; the switch has
    // no sound of its own and no preset field.
    {ParameterId::TempoSource, "tempoSource", "", 0.0f, 2.0f, 0.0f, 0.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    // 11a of the 0.6 plan: the loop colour, a linear value over 0..1 so a morph keeps the
    // fractional value between the four named stops. 0 is Clean and the bypass; the stage
    // that reads it arrives in 11b.
    {ParameterId::LoopColour, "loopColour", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::Linear, NormalisationCurve::Linear},
    // 12.2: the drift autopilot's two controls. Depth is a fraction of half the axis and
    // 0 is the exact bypass; speed is in Hz, heard as a ratio, so it travels logarithmically.
    // Both are controller-owned like the sequencer's pattern, not a value of an end.
    {ParameterId::DriftDepth, "driftDepth", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::DriftSpeed, "driftSpeed", "Hz", 0.05f, 1.0f, 0.2f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Logarithmic},
    // 13.1: echo swing. 0 is the exact bypass; 1 moves each odd repeat later by half the
    // delay, capped at 125 ms by the engine's small swing lines. Controller-owned like the
    // drift: it is the pair's session control, not a value of either end.
    {ParameterId::EchoSwing, "echoSwing", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    // 14.1: the tape-stop gesture. One held action, so 0 while released is the exact bypass
    // and 1 while held slows the wet return to a stop. The engine ramps the speed itself,
    // so the parameter does not smooth; it is controller-owned like the swing.
    {ParameterId::TapeStop, "tapeStop", "", 0.0f, 1.0f, 0.0f, 0.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    // 16.1 / item 32: the echo rhythm pattern. Eight on/off steps gate the pair's wet return
    // at the tempo in force. On is 0 and the default pattern alternates open and closed, so
    // arming it gates the tail at once; all ten ids are controller-owned pair controls like
    // the sequencer's, because a morph must not write them.
    {ParameterId::EchoGateOn, "echoGateOn", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::EchoGateLengthBeats, "echoGateStep", "beats", 0.125f, 8.0f, 0.5f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::EchoGateStep1, "echoGateStep1", "", 0.0f, 1.0f, 1.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::EchoGateStep2, "echoGateStep2", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::EchoGateStep3, "echoGateStep3", "", 0.0f, 1.0f, 1.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::EchoGateStep4, "echoGateStep4", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::EchoGateStep5, "echoGateStep5", "", 0.0f, 1.0f, 1.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::EchoGateStep6, "echoGateStep6", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::EchoGateStep7, "echoGateStep7", "", 0.0f, 1.0f, 1.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::EchoGateStep8, "echoGateStep8", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    // 17.1 / item 30: reverse echo per path. 0 is the forward echo and 1 reads each repeat
    // backward, with 20 ms smoothing between the two. Controller-owned like the gate: a pair
    // control for each physical echo path, so a morph must not write it.
    {ParameterId::ReverseA, "reverseA", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
    {ParameterId::ReverseB, "reverseB", "", 0.0f, 1.0f, 0.0f, 20.0f,
     InterpolationPolicy::None, NormalisationCurve::Linear},
}};

constexpr bool sameText(const char* a, const char* b) {
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

consteval bool tableIsWellFormed() {
    for (std::size_t i = 0; i < kParameterTable.size(); ++i) {
        const ParameterInfo& info = kParameterTable[i];
        if (static_cast<std::size_t>(info.id) != i) {
            return false;
        }
        if (info.name == nullptr || info.name[0] == '\0') {
            return false;
        }
        if (!(info.minValue < info.maxValue)) {
            return false;
        }
        if (info.defaultValue < info.minValue || info.defaultValue > info.maxValue) {
            return false;
        }
        if (info.smoothingMs < 0.0f) {
            return false;
        }
        // A logarithmic policy cannot interpolate through or from zero, and a
        // logarithmic curve has no ratio below it either.
        if (info.interpolation == InterpolationPolicy::Logarithmic &&
            info.minValue <= 0.0f) {
            return false;
        }
        if (info.normalisation == NormalisationCurve::Logarithmic &&
            info.minValue <= 0.0f) {
            return false;
        }
    }
    return true;
}

consteval bool namesAreUnique() {
    for (std::size_t i = 0; i < kParameterTable.size(); ++i) {
        for (std::size_t j = i + 1; j < kParameterTable.size(); ++j) {
            if (sameText(kParameterTable[i].name, kParameterTable[j].name)) {
                return false;
            }
        }
    }
    return true;
}

static_assert(tableIsWellFormed(), "parameter table has a bad id, name or range");
static_assert(namesAreUnique(), "parameter names must be unique");
// Pinned to the last id, so a new parameter appended in the wrong place - or an
// existing one inserted rather than appended - fails the build instead of quietly
// renumbering the persisted contract.
static_assert(kParameterTable.back().id == ParameterId::ReverseB,
              "the table must cover every ParameterId");

} // namespace

bool isValidParameterId(ParameterId id) {
    return static_cast<std::uint32_t>(id) < kParameterCount;
}

const ParameterInfo* getParameterInfo(ParameterId id) {
    if (!isValidParameterId(id)) {
        return nullptr;
    }
    return &kParameterTable[static_cast<std::size_t>(id)];
}

float clampParameterValue(ParameterId id, float value) {
    const ParameterInfo* info = getParameterInfo(id);
    if (info == nullptr) {
        return 0.0f;
    }
    if (!std::isfinite(value)) {
        return info->defaultValue;
    }
    return std::clamp(value, info->minValue, info->maxValue);
}

float normaliseParameter(ParameterId id, float value) {
    const ParameterInfo* info = getParameterInfo(id);
    if (info == nullptr) {
        return 0.0f;
    }
    const float clamped = clampParameterValue(id, value);
    if (info->normalisation == NormalisationCurve::Logarithmic) {
        return std::log(clamped / info->minValue) /
               std::log(info->maxValue / info->minValue);
    }
    return (clamped - info->minValue) / (info->maxValue - info->minValue);
}

float denormaliseParameter(ParameterId id, float normalised) {
    const ParameterInfo* info = getParameterInfo(id);
    if (info == nullptr) {
        return 0.0f;
    }
    if (!std::isfinite(normalised)) {
        return info->defaultValue;
    }
    const float unit = std::clamp(normalised, 0.0f, 1.0f);
    if (info->normalisation == NormalisationCurve::Logarithmic) {
        return info->minValue * std::pow(info->maxValue / info->minValue, unit);
    }
    return info->minValue + unit * (info->maxValue - info->minValue);
}

float interpolateParameter(ParameterId id, float from, float to, float position) {
    const ParameterInfo* info = getParameterInfo(id);
    if (info == nullptr || info->interpolation == InterpolationPolicy::None) {
        return from;
    }

    const float t = std::clamp(position, 0.0f, 1.0f);
    // Exact endpoints: a completed morph must land on the configured value, not
    // on whatever the interpolation formula rounds to.
    if (t <= 0.0f) {
        return from;
    }
    if (t >= 1.0f) {
        return to;
    }

    if (info->interpolation == InterpolationPolicy::Stepped) {
        return (t < 0.5f) ? from : to;
    }

    // A zero or negative endpoint has no ratio, so fall back to a straight line
    // rather than producing NaN or inf.
    if (info->interpolation == InterpolationPolicy::Logarithmic && from > 0.0f &&
        to > 0.0f) {
        return from * std::pow(to / from, t);
    }
    return from + (to - from) * t;
}

int nearestLfoDivision(float value) {
    if (!std::isfinite(value)) {
        return 0;
    }
    const int choice = static_cast<int>(std::lround(value));
    return std::clamp(choice, 0, kLfoDivisionCount - 1);
}

float lfoDivisionBeats(float value) {
    return kLfoDivisions[nearestLfoDivision(value)].beats;
}

int nearestTapDivision(float value) {
    if (!std::isfinite(value)) {
        return 0;
    }
    const int choice = static_cast<int>(std::lround(value));
    return std::clamp(choice, 0, kTapDivisionCount - 1);
}

int tapDivisionDivisor(float value) {
    return kTapDivisions[nearestTapDivision(value)].perQuarter;
}

int nearestLoopColour(float value) {
    if (!std::isfinite(value)) {
        return 0;
    }
    int nearest = 0;
    float distance = std::fabs(value - kLoopColourStops[0].value);
    for (int i = 1; i < kLoopColourCount; ++i) {
        const float candidate = std::fabs(value - kLoopColourStops[i].value);
        if (candidate < distance) {
            distance = candidate;
            nearest = i;
        }
    }
    return nearest;
}

const char* loopColourName(float value) {
    return kLoopColourStops[nearestLoopColour(value)].name;
}

float delayMsForDivision(int division, double bpm) {
    if (division <= 0 || bpm <= 0.0) {
        return -1.0f;
    }
    // The tap is the tempo's quarter note, and the delay parameter's own range is the clamp, so
    // a slow tap with a short division cannot become a delay the engine refuses.
    const ParameterInfo* const info = getParameterInfo(ParameterId::DelayTimeAMs);
    const float tapMs = static_cast<float>(60000.0 / bpm);
    return std::clamp(tapMs / static_cast<float>(division), info->minValue, info->maxValue);
}

int nearestSequencerDivision(float beats) {
    int nearest = 0;
    float distance = std::fabs(beats - kSequencerDivisions[0].beats);
    for (int i = 1; i < kSequencerDivisionCount; ++i) {
        const float candidate = std::fabs(beats - kSequencerDivisions[i].beats);
        if (candidate < distance) {
            distance = candidate;
            nearest = i;
        }
    }
    return nearest;
}

RoutingMode routingModeFromValue(float value) {
    if (!std::isfinite(value)) {
        return RoutingMode::Stereo;
    }
    const int index = static_cast<int>(std::lround(value));
    const int last = static_cast<int>(RoutingMode::Count) - 1;
    return static_cast<RoutingMode>(std::clamp(index, 0, last));
}

TempoSource tempoSourceFromValue(float value) {
    if (!std::isfinite(value)) {
        return TempoSource::Host;
    }
    const int index = static_cast<int>(std::lround(value));
    const int last = static_cast<int>(TempoSource::Count) - 1;
    return static_cast<TempoSource>(std::clamp(index, 0, last));
}

const char* tempoSourceName(TempoSource source) {
    switch (source) {
    case TempoSource::Host: return "Host";
    case TempoSource::Clock: return "Clock";
    case TempoSource::Tap: return "Tap";
    case TempoSource::Count: break;
    }
    return "Host";
}

float endTrimGain(float decibels) {
    if (decibels == 0.0f) {
        return 1.0f;
    }
    return std::pow(10.0f, decibels / 20.0f);
}

EnvelopeDestination envelopeDestinationFromValue(float value) {
    if (!std::isfinite(value)) {
        return EnvelopeDestination::None;
    }
    const int index = static_cast<int>(std::lround(value));
    const int last = static_cast<int>(kEnvelopeDestinationCount) - 1;
    return static_cast<EnvelopeDestination>(std::clamp(index, 0, last));
}

} // namespace MorphFX
