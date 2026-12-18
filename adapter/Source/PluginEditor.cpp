#include "PluginEditor.h"

#include "Filter.h"
#include "PresetSchema.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace {

// The cell is the unit every surface is built from: a name, the dial and the number under it.
// 6.2 fits the window into a 1366x768 laptop, and what gave way is this cell, 96 to 64: the
// Modern page is the tallest surface at five cell rows plus the module chooser, so a row fewer
// anywhere would take a control off the window, while a shorter cell keeps every page's rows.
// The dial's box is the 40 left under the name and above the number, and the ring draws in 32
// of them: a cell that narrow still holds a name, a dial and its value at the width it had.
constexpr int kLabelHeight = 12;
constexpr int kTextBoxHeight = 12;
// The dim words - the keyboard's line, the two pages' hints and the pair's module figure -
// clear the 4.5:1 contrast floor. JUCE's plain grey reads 4.39 on the window's own bed, and
// ProgramCheck pins the floor, so the shade is chosen rather than borrowed.
const juce::Colour kSecondaryText{0xff9a9a9a};
constexpr int kRowGap = 6;
constexpr int kDialHeight = 40;
constexpr int kCellHeight = kLabelHeight + kDialHeight + kTextBoxHeight;
constexpr int kPanelHeading = 18;
constexpr int kColumns = 3;
constexpr int kButtonWidth = 52;
/// The browser's two arrows: one glyph each, so a step is not the widest thing on the strip.
constexpr int kPresetStepWidth = 30;
// The page selector's buttons: five share the program row now, so each is a little narrower
// and the program box gives 10 px back. "Classic" still fits at the row's text size.
constexpr int kPageButtonWidth = 48;
// Every small button is 20 px tall: the register row's store, the title row's, the page
// selector's, the edit pair's and the six morph buttons'. The morph buttons are three to a
// column beside the row's five cells, so 3 x 20 + 2 x 2 has to fit the cell's 64.
constexpr int kButtonHeight = 20;
constexpr int kMorphButtonGap = 2;
constexpr int kTextPadding = 6;
constexpr int kProgramRowHeight = 24;
constexpr int kProgramLabelWidth = 64;
constexpr int kProgramChoiceWidth = 170;
constexpr int kChoiceHeight = 26;
constexpr int kChoiceInset = 4;
constexpr int kRegisterRowHeight = 24;
constexpr int kRegisterLabelWidth = 44;
constexpr int kRegisterChoiceWidth = 190;
constexpr int kRegisterGap = 4;
constexpr int kRegisterStoreWidth = 58;
/// The bank's two presses (9.1): "Save bank" and "Load bank" are two words each at the 20 px
/// height, so the row's buttons are wider than the copies beside the meter.
constexpr int kBankButtonWidth = 74;
/// The bank's name and the list of banks beside it (9.1b): the name takes the width
/// "MorpheusFX Bank" needs at the row's height, and the list shows the folder's names in the
/// same width, so a name is a press and a name rather than a figure.
constexpr int kBankNameWidth = 118;
constexpr int kBankListWidth = 118;
/// The title row's buttons except Capture: their words need no more than 54 px at the 20 px
/// height, and the width they give back leaves the standalone's close its own gap.
constexpr int kTitleButtonWidth = 54;
/// "Capture" is the title row's longest word and keeps its standing 58 px.
constexpr int kCaptureButtonWidth = 58;
/// The LFO division list beside Tap: "2 bars" and the arrow fit in 80 px.
constexpr int kLfoDivisionWidth = 80;
/// The two-file pair's button (3.3): wider than the edit pair because "Two files" is two words
/// and the button draws no icon. The preset row had the width: the name keeps 350 px beside it.
constexpr int kTwoFilesWidth = 70;
/// The preset row's width in the standing 620 px window: 620 less the 8 px frame at each side.
/// A narrower window lays the row out tight, so no control is placed past its edge.
constexpr int kPresetRowWidth = 604;
/// The tight row: 2 px gaps and buttons at the width their words need ("Two files" measures
/// 42.6 px at the 20 px height, "Undo" and "A/B" less). The row then holds every control in
/// a 260 px window, which is a 200% display or a host's smaller frame.
constexpr int kTightRowGap = 2;
constexpr int kTwoFilesTightWidth = 58;
constexpr int kEditTightWidth = 44;
/// The four stored pairs (3.4): one letter a button, under a word that names them.
constexpr int kSnapshotSlotWidth = 40;
constexpr int kSnapshotsLabelWidth = 66;
/// The one row the program list gains while a two-file pair is loaded: no program names that
/// pair, so the list says what plays instead of naming a row that does not.
constexpr const char* kTwoFilesRow = "Two files";

/// The scales the window draws at (5.2): 100 percent is the design, 125 and 150 are what a host
/// asks for on a big display. Below 100 a 64 px cell loses its labels, and above 150 the window
/// is taller than the 768-tall laptop 6.2 fitted it to, so a request outside the pair stops at
/// the nearer end rather than drawing a surface nothing is laid out for.
constexpr float kMinScale = 1.0f;
constexpr float kMaxScale = 1.5f;

/// The meter keeps 72 px for the CLIP lamp, its gaps and the readout, and 82 px for the channel
/// and tail bars. It is 40 px narrower than the old 196 px so the title row holds the LFO
/// division list and the standalone close too.
constexpr int kMeterWidth = 156;
/// The morph lane's strip (6.1): 20 px in the frame between the morph row and the pages, so at
/// the window's height the drawing is one of the rows the frame spends.
constexpr int kMorphLaneHeight = 20;
/// The keyboard's one line (K9): 10 px at the working area's foot, 750 to 760 in a 768 px
/// window, which is its font's own height. The Modern page's bottom row ends at 748, so the
/// line has 2 px of daylight and no control or gap gives anything up for it.
/// The width the learn line takes at the right of the keyboard's strip (4.1): enough for
/// "Waiting for a CC: Delay A" at 10 px.
constexpr int kLearnStatusWidth = 210;
/// How long a taken CC stays named (4.1), in milliseconds.
constexpr double kLearnStatusHoldMs = 3000.0;
constexpr int kKeyHintHeight = 10;
constexpr int kMeterHeight = 22;
constexpr int kMeterGap = 4;
/// The tail's strip under the two channel bars (5.3): 6 px at the meter's 22, so the channels
/// keep 5 px each and the title row keeps its 24.
constexpr int kMeterTailHeight = 6;
constexpr int kMeterTailGap = 2;
/// The longest tail the bar draws: 10 s fills it, and a longer one stays full. A tail is a
/// share of a bar, not a tape measure, and 60 s of echoes from a 2 s delay is not a reading
/// a player compares. -60 dB is the fall the figure names.
constexpr float kTailCeilingSeconds = 10.0f;
constexpr int kMeterClipWidth = 24;
constexpr int kMeterReadoutWidth = 40;
/// How long the clip lamp holds after an over: long enough to read after looking away from
/// the window, short enough that one over does not stay lit for the session.
constexpr double kClipHoldMs = 2000.0;
/// What one 100 ms poll leaves of a bar with nothing new: about 2 dB, so a repeat falls
/// visibly and a sustained note does not flicker.
constexpr float kMeterFall = 0.8f;

/// @brief Where a magnitude sits on the meter: its dBFS between -60 and 0. Below -60 reads as
///        nothing, so a denormal cannot show as signal.
float meterFraction(float level)
{
    if (level <= 0.0f)
    {
        return 0.0f;
    }
    const float db = juce::Decibels::gainToDecibels(level, -60.0f);
    return juce::jlimit(0.0f, 1.0f, (db + 60.0f) / 60.0f);
}

/// Where a parameter sits in kProgramParameters, so the layout can name the two controls
/// it has to treat differently instead of counting cells.
constexpr std::size_t programIndex(MorphFX::ParameterId id)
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

constexpr std::size_t kDestinationIndex =
    programIndex(MorphFX::ParameterId::EnvelopeDestination);
constexpr std::size_t kAmountIndex = programIndex(MorphFX::ParameterId::EnvelopeAmount);
constexpr std::size_t kRoutingModeIndex = programIndex(MorphFX::ParameterId::RoutingMode);
constexpr std::size_t kTrimIndex = programIndex(MorphFX::ParameterId::EndTrim);
constexpr std::size_t kTapDivisionIndex =
    programIndex(MorphFX::ParameterId::TapDivision);
constexpr std::size_t kDiffusionIndex = programIndex(MorphFX::ParameterId::Diffusion);
constexpr std::size_t kLoopPitchIndex = programIndex(MorphFX::ParameterId::LoopPitch);
constexpr std::size_t kLoopColourIndex = programIndex(MorphFX::ParameterId::LoopColour);
// The panel's last rows assume the envelope pair, the routing mode, the trim, the tap division,
// the diffusion, the loop pitch and the loop colour close the list in that order: the
// destination takes two cells, the routing list, the trim and the diffusion one each, and the
// division row holds the tap division, loop pitch and loop colour as three one-cell lists.
static_assert(kDestinationIndex + 1 == kAmountIndex &&
                  kAmountIndex + 1 == kRoutingModeIndex &&
                  kRoutingModeIndex + 1 == kTrimIndex &&
                  kTrimIndex + 1 == kTapDivisionIndex &&
                  kTapDivisionIndex + 1 == kDiffusionIndex &&
                  kDiffusionIndex + 1 == kLoopPitchIndex &&
                  kLoopPitchIndex + 1 == kLoopColourIndex &&
                  kLoopColourIndex + 1 == PluginProcessor::kProgramParameterCount,
              "the chooser layout assumes the envelope pair, the routing mode, the trim, the "
              "tap division, the diffusion, the loop pitch and the loop colour close "
              "kProgramParameters");

constexpr std::size_t kMatrixSlotsPerSide =
    MorphFX::kMatrixSourceCount + MorphFX::kMatrixDestinationCount;

/// The page holds A's cells then B's, each end in MatrixGrid order.
constexpr std::size_t matrixCellIndex(std::size_t side, std::uint32_t source,
                                      std::uint32_t destination)
{
    return side * MorphFX::kMatrixCellCount + MorphFX::MatrixGrid::index(source, destination);
}

/// An end's labels are its four source names, then its eight destination names.
constexpr std::size_t matrixLabelIndex(std::size_t side, std::uint32_t slot)
{
    return side * kMatrixSlotsPerSide + slot;
}

/// The name of one matrix row. The engine's sources are LFO 1, LFO 2, the envelope and the
/// drawn row, in MatrixSource order.
juce::String matrixSourceName(std::uint32_t source)
{
    switch (source)
    {
    case 0: return "LFO 1";
    case 1: return "LFO 2";
    case 2: return "Envelope";
    case 3: return "Random";
    }
    return {};
}

/// @brief The V4 rotary, drawn for the dial a 64 px cell leaves it.
///
/// V4 insets the dial by a fixed 10 px on every side. That is a tenth of the frame a large
/// knob has, but half of the 40 px a cell leaves once the name above and the number below
/// have theirs: the 96 px cell drew a 48 px ring where this one drew 22. Growing the bounds
/// by the difference gives the dial the share of its space it had at 96 px - a 32 px ring -
/// without adopting a look of its own.
class RotaryLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    void drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height,
                          float position, float rotaryStartAngle, float rotaryEndAngle,
                          juce::Slider& slider) override
    {
        const int room = juce::jmax(2, juce::jmin(width, height) / 10);
        const int grown = 10 - room;
        LookAndFeel_V4::drawRotarySlider(g, x - grown, y - grown, width + 2 * grown,
                                         height + 2 * grown, position, rotaryStartAngle,
                                         rotaryEndAngle, slider);
    }
};

/// One instance for every rotary here: the drawing reads nothing from it that changes, and a
/// static one cannot be destroyed before a slider still pointing at it.
/// The keyboard's ring (K2): one colour, drawn over every control type in
/// paintOverChildren(). Yellow is unused on this surface, so a check can name it in a
/// screenshot without confusing it with the green and red latches.
juce::Colour focusRingColour()
{
    return juce::Colour(0xfff2c14b);
}

juce::LookAndFeel& rotaryLookAndFeel()
{
    static RotaryLookAndFeel look;
    return look;
}

/// The font the label is drawn with, and the one used to measure it.
juce::Font labelFont()
{
    return juce::Font(juce::FontOptions(11.0f));
}

/// The font the slider's text box draws with: JUCE builds the box as a plain Label
/// and draws it in the label default font (15 px), not in a size derived from the
/// 14 px box. Measuring at the box height instead would under-size every box.
juce::Font textBoxFont()
{
    return juce::Label().getFont();
}

/// Width the slider's number strings need, taken from the widest text the box can show
/// rather than by sampling the travel: rounding to two decimals can add a digit
/// ("999.995" draws as "1000.00"), and a value between the ends can have wider digits
/// than either end.
///
/// Measuring is the expensive part of building the editor, and sampling every step cost
/// 257 glyph measurements per slider - thirty-five sliders, tens of seconds of CPU before
/// the standalone window could appear.
int textBoxWidthFor(const juce::Slider& slider)
{
    const juce::Font font = textBoxFont();
    int widest = 0;
    const auto widen = [&widest, &font](const juce::String& text) {
        // Rounded up, so the padding is the padding and not what rounding left of it.
        const float glyphWidth = juce::GlyphArrangement::getStringWidth(font, text);
        widest = juce::jmax(widest, static_cast<int>(std::ceil(glyphWidth)));
    };

    // The two ends, in the text their sliders actually show. Formatting them here means
    // the rounding carry is already accounted for: a range ending at 999.995 shows
    // "1000.00" in the box, and that is the string measured.
    const juce::String minimumText =
        PluginProcessor::parameterText(static_cast<float>(slider.getMinimum()));
    const juce::String maximumText =
        PluginProcessor::parameterText(static_cast<float>(slider.getMaximum()));
    widen(minimumText);
    widen(maximumText);

    // The widest text the range can produce: the longer end carries the most integer
    // digits, plus a sign when the negative end is the longer one. Measuring that shape
    // with the widest digit in every place covers the values between the ends, whose
    // digits can be wider than either end's.
    const juce::String& longest =
        minimumText.length() > maximumText.length() ? minimumText : maximumText;
    juce::String shape;
    for (auto pointer = longest.begin(); pointer != longest.end(); ++pointer)
    {
        const juce::juce_wchar character = *pointer;
        shape << (juce::CharacterFunctions::isDigit(character)
                      ? static_cast<juce::juce_wchar>('9')
                      : character);
    }
    widen(shape);

    return juce::jmax(44, widest + kTextPadding);
}

} // namespace

PluginEditor::PluginEditor(PluginProcessor& processor)
    : juce::AudioProcessorEditor(&processor), m_processor(processor)
{
    // The keyboard belongs to this window (K1): the editor can hold it when no child does, and
    // a press on any descendant moves the stop, so the ring and the keys agree.
    setWantsKeyboardFocus(true);
    addMouseListener(&m_pressFocus, true);

    prepareControl(m_position,
                   PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition),
                   PluginProcessor::parameterLabel(MorphFX::ParameterId::MorphPosition));
    prepareControl(m_curve,
                   PluginProcessor::parameterId(MorphFX::ParameterId::MorphCurve),
                   PluginProcessor::parameterLabel(MorphFX::ParameterId::MorphCurve));
    prepareNamedChoice(m_curveFamily,
                       PluginProcessor::parameterId(MorphFX::ParameterId::MorphCurveType),
                       "Curve Type", static_cast<int>(MorphFX::MorphCurveFamily::Count),
                       &PluginProcessor::morphCurveFamilyName);
    prepareControl(m_duration,
                   PluginProcessor::parameterId(MorphFX::ParameterId::MorphDurationMs),
                   PluginProcessor::parameterLabel(MorphFX::ParameterId::MorphDurationMs));
    prepareControl(m_durationBeats,
                   PluginProcessor::parameterId(MorphFX::ParameterId::MorphDurationBeats),
                   PluginProcessor::parameterLabel(MorphFX::ParameterId::MorphDurationBeats));

    for (std::size_t side = 0; side < 2; ++side)
    {
        const char letter = (side == 0) ? 'a' : 'b';
        for (std::size_t i = 0; i < kProgramCount; ++i)
        {
            const MorphFX::ParameterId id = PluginProcessor::kProgramParameters[i];
            const juce::String parameterId = PluginProcessor::programParameterId(id, letter);
            const juce::String label = PluginProcessor::parameterLabel(id);
            if (i == kDestinationIndex)
            {
                prepareNamedChoice(m_destinations[side], parameterId, label,
                                   static_cast<int>(MorphFX::kEnvelopeDestinationCount),
                                   &PluginProcessor::envelopeDestinationName);
                continue;
            }
            if (i == kRoutingModeIndex)
            {
                prepareNamedChoice(m_routingModes[side], parameterId, label,
                                   static_cast<int>(MorphFX::kRoutingModeCount),
                                   &PluginProcessor::routingModeName);
                continue;
            }
            // The pick is one control per end, bound to that end's copy of the one id: the
            // loop's index names the id, and the side letter names the copy. The list only
            // writes the choice; the processor resolves both echoes from any write of it.
            if (i == kTapDivisionIndex)
            {
                prepareNamedChoice(m_tapDivisions[side], parameterId, label,
                                   static_cast<int>(MorphFX::kTapDivisionCount),
                                   &PluginProcessor::tapDivisionName);
                continue;
            }
            // 8a's shift is a choice of whole semitones, so it is a list too, and it sits in
            // the spare cell of the tap-division row.
            if (i == kLoopPitchIndex)
            {
                prepareNamedChoice(m_loopPitch[side], parameterId, label,
                                   PluginProcessor::kLoopPitchCount,
                                   &PluginProcessor::loopPitchName);
                continue;
            }
            // 11a's loop colour is a list of four stops over a linear 0..1 parameter, so it
            // binds its own stop values and names the nearest stop on a host write.
            if (i == kLoopColourIndex)
            {
                prepareLoopColourChoice(m_loopColour[side], parameterId, label);
                continue;
            }
            prepareControl(m_programs[side * kProgramCount + i], parameterId, label);
        }
    }

    // Timed moves go through the controller, which reads the duration and curve
    // parameters from the engine: one copy of the state, automated by the host.
    m_morphToA.onClick = [this] {
        // A glide is the pair's move, not an audition: it ends a preview first, so the two
        // controls cannot be fighting over what sounds.
        setPreview(0);
        m_processor.requestMorphTo('a');
    };
    m_morphToB.onClick = [this] {
        setPreview(0);
        m_processor.requestMorphTo('b');
    };
    addAndMakeVisible(m_morphToA);
    addAndMakeVisible(m_morphToB);

    // Hearing an end while its panel is edited: a latch rather than a hold, because the hand
    // that presses it is the hand that then turns the panel's controls. The pair's Position is
    // not written, so the blend that was found is still there when the latch is released.
    const auto setUpHear = [this](juce::TextButton& button, char side, const juce::String& id,
                                  const juce::String& tip) {
        button.setComponentID(id);
        button.setTooltip(tip);
        button.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff2f6f4f));
        button.onClick = [this, side] { previewEnd(side); };
        addAndMakeVisible(button);
    };
    setUpHear(m_hearA, 'a', "previewA", "Hear end A alone; press again for the pair");
    setUpHear(m_hearB, 'b', "previewB", "Hear end B alone; press again for the pair");
    refreshPreviewButtons();

    // Freezing an end (4.1): a latch, like hearing one, because the hand that presses it then
    // plays the other end. A press held down holds the freeze only while it is down (8.3), so a
    // footswitch works here as it does on the floor. The button is the parameter, so a host
    // lane and this surface agree.
    const auto setUpFreeze = [this](juce::TextButton& button, bool isA) {
        const auto parameter =
            isA ? MorphFX::ParameterId::FreezeA : MorphFX::ParameterId::FreezeB;
        const juce::String id = PluginProcessor::parameterId(parameter);
        button.setComponentID(id);
        button.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff2f6f4f));
        button.setTooltip(isA ? "Hold end A's echo loop; end B keeps running"
                              : "Hold end B's echo loop; end A keeps running");
        addAndMakeVisible(button);
        if (isA)
        {
            m_freezeAttachmentA =
                std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
                    m_processor.getValueTreeState(), id, button);
        }
        else
        {
            m_freezeAttachmentB =
                std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
                    m_processor.getValueTreeState(), id, button);
        }
    };
    setUpFreeze(m_freezeA, true);
    setUpFreeze(m_freezeB, false);

    // Turning an end off (4.6): a latch like the freeze switches, held the same way (8.3), and
    // the parameter is the button, so a host's lane, a restored project and this surface are
    // one value.
    const auto setUpMute = [this](juce::TextButton& button, bool isA) {
        const auto parameter = isA ? MorphFX::ParameterId::MuteA : MorphFX::ParameterId::MuteB;
        button.setComponentID(PluginProcessor::parameterId(parameter));
        button.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff6f2f2f));
        button.setTooltip(isA ? "Turn end A's return off; end B keeps playing"
                              : "Turn end B's return off; end A keeps playing");
        addAndMakeVisible(button);
        if (isA)
        {
            m_muteAttachmentA =
                std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
                    m_processor.getValueTreeState(), button.getComponentID(), button);
        }
        else
        {
            m_muteAttachmentB =
                std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
                    m_processor.getValueTreeState(), button.getComponentID(), button);
        }
    };
    setUpMute(m_muteA, true);
    setUpMute(m_muteB, false);

    // The whole effect on and off (4.6): one button for both ends, because "off" is the pair
    // with neither end live. It writes the two switches rather than a parameter of its own -
    // a third state would have to be kept in step with them - so a press here and a press on
    // an end's own button are one kind of change.
    m_effect.setComponentID("effectOn");
    m_effect.setTooltip("Turn the whole effect off; the dry input passes untouched");
    m_effect.setClickingTogglesState(true);
    m_effect.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff2f6f4f));
    m_effect.onClick = [this] {
        const bool live = m_effect.getToggleState();
        setEndMuted(0, !live);
        setEndMuted(1, !live);
        refreshMuteButtons();
    };
    addAndMakeVisible(m_effect);
    refreshMuteButtons();

    // Tapping the echoes' tempo (2.2): the press is the surface the tempo path needs, because a
    // player without a host tempo has no other way to say how long a quarter note is. Two
    // presses make the tempo; the first only starts the count.
    m_tap.setComponentID("tapTempo");
    m_tap.setTooltip("Tap twice to set the echoes' tempo; the host's next tempo change takes "
                     "over");
    m_tap.onClick = [this] { m_processor.tapTempo(); };
    addAndMakeVisible(m_tap);

    // The LFO division (4.3). The parameter counts choices, so the box binds through a
    // ParameterAttachment rather than a ComboBoxAttachment: an item id would be a list
    // position, and the value is the choice the engine resolves. Rate is the first choice,
    // which keeps the Hz control in charge for a session that never syncs.
    m_lfoDivision.setComponentID("lfoDivision");
    m_lfoDivision.setTitle("LFO Division");
    m_lfoDivision.setTooltip("One LFO cycle per note value at the tempo in force; Rate "
                             "leaves the LFO's own rate control in charge");
    for (int i = 0; i < MorphFX::kLfoDivisionCount; ++i)
    {
        m_lfoDivision.addItem(MorphFX::kLfoDivisions[i].name, i + 1);
    }
    if (auto* const parameter =
            m_processor.getValueTreeState().getParameter(PluginProcessor::parameterId(
                MorphFX::ParameterId::LfoDivision)))
    {
        m_lfoDivisionAttachment = std::make_unique<juce::ParameterAttachment>(
            *parameter, [this](float value) {
                m_lfoDivision.setSelectedId(MorphFX::nearestLfoDivision(value) + 1,
                                            juce::dontSendNotification);
                nameList(m_lfoDivision);
            });
        m_lfoDivisionAttachment->sendInitialUpdate();
    }
    m_lfoDivision.onChange = [this] {
        const int index = m_lfoDivision.getSelectedItemIndex();
        if (index >= 0 && m_lfoDivisionAttachment != nullptr)
        {
            m_lfoDivisionAttachment->setValueAsCompleteGesture(
                static_cast<float>(index));
        }
        nameList(m_lfoDivision);
    };
    addAndMakeVisible(m_lfoDivision);

    // The program list belongs to the host; the editor shows the same list so a program
    // can be chosen in the standalone, which has no host list to offer.
    m_programLabel.setText("Program", juce::dontSendNotification);
    m_programLabel.setFont(juce::FontOptions(12.0f));
    m_programLabel.setJustificationType(juce::Justification::centredRight);
    m_programLabel.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    addAndMakeVisible(m_programLabel);

    rebuildProgramList();
    m_programChoice.setComponentID("programChoice");
    // What a screen reader says (K7): the label's word as the title, and the program the list
    // is on as the description. This list is built by hand, so it takes the words here.
    m_programChoice.setTitle("Program");
    m_programChoice.setSelectedItemIndex(m_processor.getCurrentProgram(),
                                         juce::dontSendNotification);
    nameList(m_programChoice);
    m_programChoice.onChange = [this] {
        const int index = m_programChoice.getSelectedItemIndex();
        // The list's last row names a two-file pair (3.3) or the document a player saved
        // (3.1), and is not a program: picking it changes nothing, because it is already what
        // plays.
        if (index >= 0 && index < m_processor.getNumPrograms() &&
            index != m_processor.getCurrentProgram())
        {
            m_shownProgram = index;
            m_processor.setCurrentProgram(index);
            refreshChangedLine();
        }
        nameList(m_programChoice);
    };
    addAndMakeVisible(m_programChoice);

    // The rename (3.1): a box laid over the program box, so a name is typed where it shows and
    // neither strip takes width for it. It starts hidden and holds nothing while hidden.
    m_programRename.setComponentID("programRenameEdit");
    m_programRename.setFont(juce::FontOptions(13.0f));
    m_programRename.setIndents(4, 1);
    m_programRename.setJustification(juce::Justification::centredLeft);
    m_programRename.setInputRestrictions(PluginProcessor::kProgramNameLength);
    m_programRename.setVisible(false);
    m_programRename.onReturnKey = [this] { commitProgramRename(); };
    m_programRename.onEscapeKey = [this] { cancelProgramRename(); };
    m_programRename.onFocusLost = [this] { cancelProgramRename(false); };
    addChildComponent(m_programRename);

    // The portable pair: Export writes the two ends and the morph controls as one document,
    // Import applies one whole. Both are file calls; the bank and the program rows are not
    // part of a preset, so neither button moves them.
    m_exportPreset.setComponentID("exportPreset");
    m_exportPreset.setTooltip("Write this A/B pair, or one end, to a preset file");
    m_exportPreset.onClick = [this] { exportPreset(); };
    addAndMakeVisible(m_exportPreset);
    m_importPreset.setComponentID("importPreset");
    m_importPreset.setTooltip("Load a pair or one end from a preset file");
    m_importPreset.onClick = [this] { importPreset(); };
    addAndMakeVisible(m_importPreset);

    // Two files as the two ends (3.3): the one press that makes a pair out of two sounds a
    // player saved, with the morph axis left where the session has it.
    m_twoFilesPreset.setComponentID("twoFilesPreset");
    m_twoFilesPreset.setTooltip(
        "Load two preset files: the first becomes end A, the second end B");
    m_twoFilesPreset.onClick = [this] { choosePresetPairFileA(); };
    addAndMakeVisible(m_twoFilesPreset);

    // The preset browser (5.3): the folder's documents, the current name between two arrows.
    // The program list stays beside it - a program is this build's pair, a preset is a
    // document the player keeps - so the strip is a second way to recall, not a replacement.
    m_presetPrevious.setComponentID("presetPrevious");
    m_presetPrevious.setTooltip("The previous preset in the folder");
    m_presetPrevious.onClick = [this] { refreshPresetBrowser(-1); };
    addAndMakeVisible(m_presetPrevious);
    m_presetNext.setComponentID("presetNext");
    m_presetNext.setTooltip("The next preset in the folder");
    m_presetNext.onClick = [this] { refreshPresetBrowser(1); };
    addAndMakeVisible(m_presetNext);
    m_presetName.setComponentID("presetName");
    m_presetName.onClick = [this] { openBrowsedPreset(); };
    addAndMakeVisible(m_presetName);

    // The browser's filter (3.2): a second press on the name lays a box over it, as the row
    // rename does, so the strip keeps its width. Return keeps the words, Escape drops them,
    // and a right press on the name marks the shown preset as a favourite.
    m_presetFilter.setComponentID("presetFilterEdit");
    m_presetFilter.setFont(juce::FontOptions(13.0f));
    m_presetFilter.setIndents(4, 1);
    m_presetFilter.setJustification(juce::Justification::centredLeft);
    m_presetFilter.setInputRestrictions(64);
    m_presetFilter.setVisible(false);
    m_presetFilter.onReturnKey = [this] { commitPresetFilter(); };
    m_presetFilter.onEscapeKey = [this] { cancelPresetFilter(); };
    m_presetFilter.onFocusLost = [this] { cancelPresetFilter(false); };
    addChildComponent(m_presetFilter);
    refreshPresetBrowser();

    // Undo and A/B compare (5.4), at the strip's right end: an edit is a gesture or a press,
    // and the comparison is the pair the first press stored. The compare light is the slot,
    // not a side: it is lit while a pair is stored, so a project load that clears the slot
    // cannot leave a comparison showing that is no longer there.
    m_undo.setComponentID("undoEdit");
    m_undo.setTooltip("Put the pair back as it was before the last edit. A right press lists "
                      "the steps Undo can reach, so any of them comes back");
    m_undo.onClick = [this] { undoEdit(); };
    addAndMakeVisible(m_undo);
    m_compareSlot.setComponentID("comparePair");
    m_compareSlot.setTooltip("Hear the pair against the one it replaced; press again to swap "
                             "back. The light means a pair is stored");
    m_compareSlot.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff3a3a55));
    m_compareSlot.onClick = [this] { compareWithSlot(); };
    addAndMakeVisible(m_compareSlot);
    refreshEditButtons();

    // Copying one end onto the other: a second end starts from a setting rather than from
    // Init. The morph controls belong to the pair, so a copy leaves Position and the timing.
    m_copyAToB.setComponentID("copyAToB");
    m_copyAToB.setTooltip("Copy every setting of end A onto end B");
    m_copyAToB.onClick = [this] { copyEnd('a', 'b'); };
    addAndMakeVisible(m_copyAToB);
    m_copyBToA.setComponentID("copyBToA");
    m_copyBToA.setTooltip("Copy every setting of end B onto end A");
    m_copyBToA.onClick = [this] { copyEnd('b', 'a'); };
    addAndMakeVisible(m_copyBToA);

    // The swap beside them: both ends exchanged, which one copy in each direction cannot do
    // without losing one of them in between.
    m_swapEnds.setComponentID("swapEnds");
    m_swapEnds.setTooltip("Swap the two ends' settings");
    m_swapEnds.onClick = [this] { swapEnds(); };
    addAndMakeVisible(m_swapEnds);

    // Capturing the blend: the one press that turns a sound found between the ends into the
    // pair itself, so the next patch starts from it.
    m_captureBlend.setComponentID("captureBlend");
    m_captureBlend.setTooltip(
        "Write the blend at the current Position into both ends, leaving it playing. Both ends "
        "must build the same modules");
    m_captureBlend.onClick = [this] { captureBlend(); };
    addAndMakeVisible(m_captureBlend);

    // The output meter: the reading is whatever the block wrote, and anything rendered before
    // this window existed is not its to show.
    addAndMakeVisible(m_meter);
    m_processor.takeOutputPeak();
    refreshTail();

    // The morph lane (6.1): the axis the pair moves along, drawn where the controls that shape
    // the move are above it and the surfaces it changes are below.
    m_morphLane.setComponentID("morphLane");
    m_morphLane.setInterceptsMouseClicks(false, false);
    addAndMakeVisible(m_morphLane);
    refreshMorphLane();

    // The source's user bank: each end names the register it is playing, and Store writes
    // the end's current effect back into it. The chooser is the stand-in for the unit's
    // register display, so an end loaded from a factory program says so rather than naming
    // a register it never touched.
    for (std::size_t side = 0; side < 2; ++side)
    {
        juce::Label& heading = m_panelHeadings[side];
        heading.setFont(juce::FontOptions(12.0f));
        heading.setJustificationType(juce::Justification::centred);
        heading.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
        heading.setComponentID(side == 0 ? "panelHeadingA" : "panelHeadingB");
        addAndMakeVisible(heading);

        prepareRegisterChoice(side);
    }

    // The bank row (9.1, 9.1b): the bank is the 32 registers, so its row sits with them. The
    // name is the file a press writes, the list is the folder's other banks, and the presses
    // write and read the file the name gives.
    m_bankName.setComponentID("bankName");
    m_bankName.setTooltip("The bank's name: press to type another");
    m_bankName.onClick = [this] { beginBankName(); };
    addAndMakeVisible(m_bankName);
    // The box the name is typed in, over the name it replaces: a field used once a session is
    // not worth a column of the row, and the preset name's box works the same way (3.2).
    m_bankNameEdit.setComponentID("bankNameEdit");
    m_bankNameEdit.setFont(juce::FontOptions(13.0f));
    m_bankNameEdit.setIndents(4, 1);
    m_bankNameEdit.setJustification(juce::Justification::centredLeft);
    m_bankNameEdit.setInputRestrictions(64);
    m_bankNameEdit.setVisible(false);
    m_bankNameEdit.onReturnKey = [this] { commitBankName(); };
    m_bankNameEdit.onEscapeKey = [this] { cancelBankName(); };
    m_bankNameEdit.onFocusLost = [this] { cancelBankName(); };
    addChildComponent(m_bankNameEdit);
    m_bankList.setComponentID("bankList");
    m_bankList.setTitle("Bank");
    m_bankList.setTooltip("The banks in the folder: pick one to name it");
    m_bankList.onChange = [this] { setBankName(m_bankList.getText()); };
    addAndMakeVisible(m_bankList);
    refreshBankList();

    m_bankSave.setComponentID("saveBank");
    m_bankSave.setTooltip("Write all 32 registers to the bank file");
    m_bankSave.onClick = [this] { saveBank(); };
    addAndMakeVisible(m_bankSave);
    m_bankLoad.setComponentID("loadBank");
    m_bankLoad.setTooltip("Read the bank file over this session's 32 registers");
    m_bankLoad.onClick = [this] { loadBank(); };
    addAndMakeVisible(m_bankLoad);
    m_bankStatus.setFont(juce::FontOptions(10.0f));
    m_bankStatus.setJustificationType(juce::Justification::centredLeft);
    m_bankStatus.setMinimumHorizontalScale(0.7f);
    m_bankStatus.setColour(juce::Label::textColourId, kSecondaryText);
    m_bankStatus.setComponentID("bankStatus");
    addAndMakeVisible(m_bankStatus);
    buildModernPage();
    buildMatrixPage();
    buildSequencerPage();
    buildLivePage();
    buildPageSelector();

    // The recall's line (9.3): the echo time and the mix of the row that now plays. It takes
    // the right end of the keyboard's strip, which every surface leaves at the foot, so a load
    // on a page still says its words. Built after the pages, so it draws over a page's blank
    // bottom, and hidden until a load writes it.
    m_programChanged.setFont(juce::FontOptions(10.0f));
    m_programChanged.setJustificationType(juce::Justification::centredLeft);
    m_programChanged.setMinimumHorizontalScale(0.7f);
    m_programChanged.setColour(juce::Label::textColourId, kSecondaryText);
    m_programChanged.setComponentID("programChanged");
    addChildComponent(m_programChanged);

    // The keyboard's one line (K9): the keys a player needs first, in the strip every surface
    // leaves at the working area's foot. Added last, so it draws over a page's blank bottom
    // rather than under it, and placed in resized().
    const juce::String keysLine =
        "Tab moves, arrows change a value, Return presses, Alt+1 to Alt+5 show a page";
    m_keyHint.setText(keysLine, juce::dontSendNotification);
    m_keyHint.setFont(juce::FontOptions(10.0f));
    m_keyHint.setJustificationType(juce::Justification::centredLeft);
    m_keyHint.setMinimumHorizontalScale(0.7f);
    m_keyHint.setColour(juce::Label::textColourId, kSecondaryText);
    m_keyHint.setComponentID("keyHint");
    m_keyHint.setTooltip("The keys in full are in the User Guide's Keyboard section");
    addAndMakeVisible(m_keyHint);

    // The learn line (4.1): the window says what it is waiting for, the way the browser's
    // star says a row is marked. It sits at the right of the keyboard's strip, in the colour
    // of a control that is armed, so a waiting window cannot look like a press that missed.
    // The label is one allocation the editor owns, for the reason the sequencer page is.
    m_learnStatus = std::make_unique<juce::Label>();
    m_learnStatus->setFont(juce::FontOptions(10.0f));
    m_learnStatus->setJustificationType(juce::Justification::centredRight);
    m_learnStatus->setMinimumHorizontalScale(0.7f);
    m_learnStatus->setColour(juce::Label::textColourId, juce::Colour(0xffe0a030));
    m_learnStatus->setComponentID("learnStatus");
    m_learnStatus->setTooltip("The control a right press armed, and the CC it took");
    addAndMakeVisible(*m_learnStatus);
    refreshPanelHeadings();

    // A host can change the program too, so poll rather than leaving the box showing a
    // program that is no longer loaded.
    startTimerHz(10);

    // Every control the surface built is named once it exists (K7), from the words it already
    // draws and the tooltip it already carries.
    nameControls();

    // Eighteen program parameters per side are six rows of three, one row more than
    // the fifteen that fitted at 672 - the panels get the height rather than the cells
    // getting narrower, so the text-box measurement still holds. The register row costs
    // one more row of 24 px at the top of each panel.
    // The Modern controls used to be a strip between the morph row and the panels; they are a
    // page now, so the window keeps this height and the strip's rows become the page's. Six
    // rotaries a row still, because a narrower cell cannot show "Reverb Damping" and its
    // value, and each end's filter-type chooser keeps a row to itself.
    // 768 is the standing height now (6.2): a 1366x768 laptop is where a delay often gets
    // opened first, and 942 put the panels' last row off the screen. The 16 px of margin, the
    // 24 px title, program and preset rows, the cell-tall morph row, the 20 px lane and three
    // gaps come to 188, which leaves the working area 572. The panels' seven
    // heading and the register row come to 496 of it, the Modern page to 562, the matrix grid
    // to 366 and the sequencer to 162 - the Modern page is still the tallest surface and still
    // the one that decides how tall the window has to be. Every page is laid out inside that
    // one area rather than under the panels, so nothing below the lane moved.
    // The preset strip under the program row costs the window one row of its own, so the
    // surfaces below it keep the height this comment's figures describe.
    setSize(620, 768);

    // The keyboard starts on the window's first control, in reading order (K1). Set at the end
    // of this constructor rather than in resized() or in a refresh: the layout runs half way
    // through, before the pages exist, so the list of stops is complete only now. The first
    // build of this slice put the call in refreshMuteButtons and the keyboard then started on
    // the morph row. The pointer is cleared first: showPage() put it on the page's button while
    // the pages were built, and a step from there lands one past the first stop.
    m_focusedControl = nullptr;
    focusStep(true);
}

void PluginEditor::exportPreset()
{
    // A pair and an end are different things to save: the pair carries the axis, the end is the
    // sound a player wants to put on A or B of another patch (schema version 11).
    juce::PopupMenu menu;
    menu.addItem(1, "Whole pair");
    menu.addItem(2, "End A only");
    menu.addItem(3, "End B only");

    const juce::Component::SafePointer<PluginEditor> safe(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&m_exportPreset),
                       [safe](int result) {
                           if (safe == nullptr || result == 0)
                           {
                               return;
                           }
                           safe->exportPresetFile(result == 2 ? 'a' : result == 3 ? 'b' : 0);
                       });
}

void PluginEditor::exportPresetFile(char side)
{
    const char* const name = side == 'a' ? "MorphFX-A.mfxp"
                              : side == 'b' ? "MorphFX-B.mfxp"
                                            : "MorphFX.mfxp";

    // The chooser starts in the folder the browser lists, so the default name is a row beside
    // the one that wrote it. A preset saved anywhere else still opens with Import.
    const juce::File folder = PluginProcessor::presetFolder();
    folder.createDirectory();
    m_presetChooser = std::make_unique<juce::FileChooser>(
        side == 0 ? "Export MorphFX pair" : "Export MorphFX end",
        folder.getChildFile(name), "*.mfxp");
    // The dialog can outlive this component when the host closes the editor while it is open,
    // so the callback holds a weak reference rather than a dangling editor.
    const juce::Component::SafePointer<PluginEditor> safe(this);
    m_presetChooser->launchAsync(
        juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles |
            juce::FileBrowserComponent::warnAboutOverwriting,
        [safe, side](const juce::FileChooser& chooser) {
            juce::File file = chooser.getResult();
            if (safe == nullptr || file == juce::File())
            {
                return;
            }
            if (!file.hasFileExtension(MorphFX::PresetSchema::kFileExtension))
            {
                file = file.withFileExtension(MorphFX::PresetSchema::kFileExtension);
            }

            juce::String error;
            const bool written = side == 0
                                     ? safe->m_processor.savePresetToFile(file, error)
                                     : safe->m_processor.saveEndToFile(file, side, error);
            if (!written)
            {
                juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                                       "Preset export failed", error);
            }
            else
            {
                // The file is the browser's now: show it, so Export and the strip agree.
                safe->m_browsedPreset = file;
                safe->refreshPresetBrowser();
            }
        });
}

void PluginEditor::applyPresetText(const juce::String& text, char into,
                                   const juce::String& documentName)
{
    juce::String error;
    if (!m_processor.applyPresetJson(text, error, into, documentName))
    {
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                               "Preset import failed", error);
        return;
    }
    // The pair is the document's now (9.3), so the row's line no longer says what plays.
    clearChangedLine();
}

void PluginEditor::importPresetFile(const juce::File& file)
{
    // Read and validate first, so a document this build refuses is reported before a menu asks
    // a question that could not be answered anyway.
    const juce::String text = file.loadFileAsString();
    juce::String error;
    const std::optional<MorphFX::PresetSchema::Preset> preset =
        MorphFX::PresetSchema::fromJson(text, error);
    if (!preset.has_value())
    {
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                               "Preset import failed", error);
        return;
    }

    const juce::String documentName = file.getFileNameWithoutExtension();
    if (preset->scope == MorphFX::PresetSchema::Scope::pair)
    {
        applyPresetText(text, 0, documentName);
        return;
    }

    // A one-end document names the side it was saved from, not the side it belongs on: a B end
    // saved for another patch is often wanted on A. The importer chooses, so both are offered.
    juce::PopupMenu menu;
    menu.addItem(1, "Into End A");
    menu.addItem(2, "Into End B");
    const juce::Component::SafePointer<PluginEditor> safe(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&m_importPreset),
                       [safe, text, documentName](int result) {
                           if (safe == nullptr || result == 0)
                           {
                               return;
                           }
                           safe->applyPresetText(text, result == 1 ? 'a' : 'b', documentName);
                       });
}

void PluginEditor::importPreset()
{
    m_presetChooser = std::make_unique<juce::FileChooser>(
        "Import MorphFX preset",
        PluginProcessor::presetFolder(), "*.mfxp");
    const juce::Component::SafePointer<PluginEditor> safe(this);
    m_presetChooser->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe](const juce::FileChooser& chooser) {
            const juce::File file = chooser.getResult();
            if (safe == nullptr || file == juce::File())
            {
                return;
            }

            safe->importPresetFile(file);
        });
}

void PluginEditor::choosePresetPairFileA()
{
    m_presetChooser = std::make_unique<juce::FileChooser>(
        "Choose the preset for end A", PluginProcessor::presetFolder(), "*.mfxp");
    const juce::Component::SafePointer<PluginEditor> safe(this);
    m_presetChooser->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe](const juce::FileChooser& chooser) {
            const juce::File file = chooser.getResult();
            if (safe == nullptr || file == juce::File())
            {
                return;
            }
            // The second dialog starts after this callback returns, so the chooser it replaces
            // is not destroyed inside its own callback.
            juce::MessageManager::callAsync([safe, file] {
                if (safe != nullptr)
                {
                    safe->choosePresetPairFileB(file);
                }
            });
        });
}

void PluginEditor::choosePresetPairFileB(const juce::File& aFile)
{
    m_presetChooser = std::make_unique<juce::FileChooser>(
        "Choose the preset for end B", PluginProcessor::presetFolder(), "*.mfxp");
    const juce::Component::SafePointer<PluginEditor> safe(this);
    m_presetChooser->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe, aFile](const juce::FileChooser& chooser) {
            const juce::File bFile = chooser.getResult();
            if (safe == nullptr || bFile == juce::File())
            {
                return;
            }
            safe->loadPresetPairFiles(aFile, bFile);
        });
}

void PluginEditor::loadPresetPairFiles(const juce::File& aFile, const juce::File& bFile)
{
    juce::String error;
    if (!m_processor.applyPresetPair(aFile.loadFileAsString(), bFile.loadFileAsString(), error))
    {
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                               "Two-file preset failed", error);
        return;
    }

    // The program list says what plays (3.3): the pair is no row, so the list gets its own row
    // and selects it. The browser keeps the folder it was showing: a file outside that folder
    // is not a row the arrows can step to.
    rebuildProgramList();
    refreshProgramSurfaces();
}

void PluginEditor::refreshPresetBrowser(int step)
{
    // The folder's rows, then the words the box took (3.2): the arrows walk what the filter
    // keeps, so a search is a shorter list rather than a jump inside the whole one.
    const std::vector<PluginProcessor::PresetEntry> all =
        PluginProcessor::listPresetsIn(m_presetFolder);
    const std::vector<PluginProcessor::PresetEntry> entries =
        PluginProcessor::filterPresetEntries(all, m_presetFilterText);
    // The step itself is the processor's (5.3): a pure walk of the listing, so PresetCheck can
    // measure the first press, both directions, both wraps and a file that has gone.
    const int at = PluginProcessor::stepPresetEntry(entries, m_browsedPreset, step);
    m_browsedPreset =
        at < 0 ? juce::File() : entries[static_cast<std::size_t>(at)].file;

    const bool any = m_browsedPreset != juce::File();
    const juce::String folder = m_presetFolder.getFullPathName();
    const bool favourite = any && entries[static_cast<std::size_t>(at)].favourite;
    juce::String shown = all.empty() ? juce::String("No presets") : juce::String("No match");
    if (any)
    {
        shown = (favourite ? juce::String("* ") : juce::String()) +
                m_browsedPreset.getFileNameWithoutExtension();
    }
    // A filtered strip says the words it is showing, before the row's own name (3.2): a row
    // found by a search is never mistaken for the whole folder.
    const juce::String words =
        m_presetFilterText.isNotEmpty() ? m_presetFilterText + ": " : juce::String();
    m_presetName.setButtonText(words + shown);

    juce::String tooltip = any ? "Load " + m_browsedPreset.getFileName() + " from " + folder
                               : "The preset folder is empty: " + folder;
    if (m_presetFilterText.isNotEmpty())
    {
        tooltip = "Showing \"" + m_presetFilterText + "\": " + tooltip +
                  ". Press the name twice to change the words";
    }
    m_presetName.setTooltip(tooltip);
    m_presetName.setTitle(words + shown);
    m_presetName.setDescription(tooltip);
    m_presetName.setEnabled(any);
    m_presetPrevious.setEnabled(any);
    m_presetNext.setEnabled(any);
}

void PluginEditor::setPresetFolder(const juce::File& folder)
{
    m_presetFolder = folder;
    m_browsedPreset = juce::File();
    refreshPresetBrowser();
}

void PluginEditor::refreshChangedLine()
{
    // What the row that now plays sounds like, in the two figures a recall was still guessed
    // from (9.3): A's echo time and A's mix, in the units the panels use. The line takes the
    // keyboard strip's slot rather than a row of its own, so a load on a page has somewhere
    // to say it and the window keeps its height.
    const auto read = [this](MorphFX::ParameterId id, char side) {
        const auto* value = m_processor.getValueTreeState().getRawParameterValue(
            PluginProcessor::programParameterId(id, side));
        return value != nullptr ? static_cast<double>(value->load()) : 0.0;
    };
    m_programChanged.setText(
        juce::String::formatted("Echo %.1f ms, Mix %.2f",
                                read(MorphFX::ParameterId::DelayTimeAMs, 'a'),
                                read(MorphFX::ParameterId::Mix, 'a')),
        juce::dontSendNotification);
    m_programChanged.setTitle(m_programChanged.getText());
    m_programChanged.setDescription(m_programChanged.getText());
    refreshFootLine();
}

void PluginEditor::refreshFootLine()
{
    // The strip's right end holds one message (9.3): a control waiting for a CC is the more
    // urgent, because a waiting window must not read as a press that missed, so the recall's
    // line steps aside until the wait and its three-second message have gone.
    m_programChanged.setVisible(m_programChanged.getText().isNotEmpty() &&
                                m_learnStatus->getText().isEmpty());
}

void PluginEditor::clearChangedLine()
{
    // A sound that arrives by another route (9.3) leaves the line naming values that may no
    // longer play: a register, a preset, a bank's read, an undo or a compare puts another pair
    // where the row's was, so the line goes with the row's sound.
    m_programChanged.setText({}, juce::dontSendNotification);
    m_programChanged.setTitle({});
    m_programChanged.setDescription({});
    refreshFootLine();
}

void PluginEditor::setBankFile(const juce::File& file)
{
    m_bankFile = file;
    m_bankName.setButtonText(file.getFileNameWithoutExtension());
    m_bankName.setTitle(m_bankName.getButtonText());
    // The words described the file the row held, so a row pointed at another one starts blank.
    m_bankStatus.setText({}, juce::dontSendNotification);
    m_bankStatus.setTitle({});
    refreshBankList();
}

void PluginEditor::setBankName(const juce::String& name)
{
    m_bankFile = PluginProcessor::bankFileNamed(m_bankFile.getParentDirectory(), name);
    // The row shows the name the file took rather than the words that were typed: a name with
    // no letter left is the standing bank's, and the row says which file a press will use.
    m_bankName.setButtonText(m_bankFile.getFileNameWithoutExtension());
    m_bankName.setTitle(m_bankName.getButtonText());
    // The words described the file the row held, so another name starts blank. The list is left
    // as it is: a pick from it arrives in its own callback, and rebuilding the rows there would
    // clear the list the press came from. A save refills it, where a new file can appear.
    m_bankStatus.setText({}, juce::dontSendNotification);
    m_bankStatus.setTitle({});
}

void PluginEditor::beginBankName()
{
    m_bankNameEdit.setText(m_bankName.getButtonText(), juce::dontSendNotification);
    m_bankNameEdit.setVisible(true);
    m_bankNameEdit.toFront(true);
    m_bankNameEdit.selectAll();
    m_bankNameEdit.grabKeyboardFocus();
}

void PluginEditor::commitBankName()
{
    const juce::String typed = m_bankNameEdit.getText();
    m_bankNameEdit.setVisible(false);
    setBankName(typed);
}

void PluginEditor::cancelBankName()
{
    m_bankNameEdit.setVisible(false);
}

void PluginEditor::refreshBankList()
{
    m_bankList.clear(juce::dontSendNotification);
    int itemId = 1;
    const juce::StringArray names =
        PluginProcessor::bankNamesIn(m_bankFile.getParentDirectory());
    for (const juce::String& name : names)
    {
        m_bankList.addItem(name, itemId++);
    }
    nameList(m_bankList);
    // Nothing is selected: the name is the button's, and a pick here is a change of name rather
    // than a second way of showing the one the row already holds.
}

bool PluginEditor::saveBank()
{
    // A save under a name the folder holds replaces that bank, so the press looks first and the
    // line says which of the two it did: a typed name in use must not read as a new library.
    const bool replaced = m_bankFile.existsAsFile();
    const juce::Result made = m_bankFile.getParentDirectory().createDirectory();
    if (made.failed())
    {
        m_bankStatus.setText(made.getErrorMessage(), juce::dontSendNotification);
        m_bankStatus.setTitle(made.getErrorMessage());
        return false;
    }
    juce::String error;
    if (!m_processor.saveBankToFile(m_bankFile, error))
    {
        m_bankStatus.setText(error, juce::dontSendNotification);
        m_bankStatus.setTitle(error);
        return false;
    }
    m_bankStatus.setText((replaced ? "Replaced " : "Saved ") + m_bankFile.getFileName(),
                         juce::dontSendNotification);
    m_bankStatus.setTitle(m_bankStatus.getText());
    // The folder now holds a file it may not have had, so the list offers the name it wrote.
    refreshBankList();
    return true;
}

bool PluginEditor::loadBank()
{
    juce::String error;
    if (!m_processor.loadBankToFile(m_bankFile, error))
    {
        m_bankStatus.setText(error, juce::dontSendNotification);
        m_bankStatus.setTitle(error);
        return false;
    }
    // A read replaces every slot and clears both pairings, so the choosers and the headings
    // say what the bank holds now rather than what it held before the press.
    refreshRegisterItems(0);
    refreshRegisterItems(1);
    refreshPanelHeadings();
    // A read puts the file's slots and pairings where the session's were (9.3), so the row's
    // line may no longer say what plays.
    clearChangedLine();
    m_bankStatus.setText("Loaded " + m_bankFile.getFileName(), juce::dontSendNotification);
    m_bankStatus.setTitle(m_bankStatus.getText());
    return true;
}

void PluginEditor::beginPresetFilter()
{
    m_presetFilter.setBounds(m_presetName.getBounds());
    m_presetFilter.setText(m_presetFilterText, juce::dontSendNotification);
    m_presetFilter.setVisible(true);
    m_presetFilter.toFront(true);
    m_presetFilter.selectAll();
    m_presetFilter.grabKeyboardFocus();
}

void PluginEditor::commitPresetFilter()
{
    if (!m_presetFilter.isVisible())
    {
        return;
    }
    m_presetFilterText = m_presetFilter.getText().trim();
    m_presetFilter.setVisible(false);
    // The row the box showed may not be one the words keep, so the strip starts again at the
    // first row the filter holds rather than showing a name the arrows cannot reach.
    m_browsedPreset = juce::File();
    refreshPresetBrowser();
    m_presetName.grabKeyboardFocus();
}

void PluginEditor::cancelPresetFilter(bool returnFocus)
{
    if (!m_presetFilter.isVisible())
    {
        return;
    }
    m_presetFilter.setVisible(false);
    if (returnFocus)
    {
        m_presetName.grabKeyboardFocus();
    }
}

void PluginEditor::toggleBrowsedFavourite()
{
    if (m_browsedPreset == juce::File())
    {
        return;
    }

    // The mark is read back from the folder rather than kept in the window, so the file is the
    // one answer to whether a preset is a favourite.
    bool favourite = false;
    for (const PluginProcessor::PresetEntry& entry :
         PluginProcessor::listPresetsIn(m_presetFolder))
    {
        if (entry.file == m_browsedPreset)
        {
            favourite = entry.favourite;
        }
    }
    PluginProcessor::setPresetFavourite(m_presetFolder, m_browsedPreset, !favourite);
    refreshPresetBrowser();
}

void PluginEditor::openBrowsedPreset()
{
    if (m_browsedPreset != juce::File())
    {
        importPresetFile(m_browsedPreset);
    }
}

void PluginEditor::undoEdit()
{
    if (m_processor.undo())
    {
        refreshProgramSurfaces();
    }
    refreshEditButtons();
}

juce::StringArray PluginEditor::undoHistory() const
{
    // Newest first: the list starts with the edit one press takes back, and a line is named by
    // the control or the press that made it. A step with no name still needs a word.
    juce::StringArray names;
    for (int step = m_processor.undoStepCount() - 1; step >= 0; --step)
    {
        const juce::String name = m_processor.undoStepName(step);
        names.add(name.isEmpty() ? juce::String("Edit") : name);
    }
    return names;
}

bool PluginEditor::restoreUndoStep(int index)
{
    // The list counts from the newest and the processor from the oldest: one conversion, here,
    // so a line's number cannot mean two steps.
    if (!m_processor.restoreUndoStep(m_processor.undoStepCount() - 1 - index))
    {
        return false;
    }
    refreshProgramSurfaces();
    refreshEditButtons();
    return true;
}

void PluginEditor::showUndoHistory()
{
    const juce::StringArray names = undoHistory();
    if (names.isEmpty())
    {
        return;
    }

    juce::PopupMenu menu;
    for (int i = 0; i < names.size(); ++i)
    {
        menu.addItem(i + 1, names[i]);
    }
    // The item's number is its line, so the callback needs no list of its own: a step added or
    // gone between the press and the choice cannot make the number mean another edit.
    const juce::Component::SafePointer<PluginEditor> safe(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&m_undo),
                       [safe](int chosen) {
                           if (safe == nullptr || chosen <= 0)
                           {
                               return;
                           }
                           safe->restoreUndoStep(chosen - 1);
                       });
}

void PluginEditor::compareWithSlot()
{
    m_processor.comparePair();
    refreshProgramSurfaces();
    refreshEditButtons();
}

void PluginEditor::refreshEditButtons()
{
    // Nothing to put back until an edit is pushed; the compare button is always live, because
    // its first press is what stores the pair it compares against. Its light is the slot and
    // not a press: lit while a pair is stored, dark once a loaded project clears it.
    m_undo.setEnabled(m_processor.canUndo());
    m_compareSlot.setToggleState(m_processor.hasComparePair(), juce::dontSendNotification);
    refreshSnapshotButtons();
}

void PluginEditor::pressSnapshot(int slot)
{
    // An empty slot stores and a full one recalls: the first press has nothing to put back, and
    // every press after it is the recall a player expects.
    if (!m_processor.recallSnapshot(slot))
    {
        m_processor.storeSnapshot(slot);
    }
    refreshProgramSurfaces();
    refreshEditButtons();
}

void PluginEditor::storeSnapshotButton(int slot)
{
    m_processor.storeSnapshot(slot);
    refreshSnapshotButtons();
}

void PluginEditor::refreshSnapshotButtons()
{
    const auto light = [this](auto& buttons) {
        for (std::size_t i = 0; i < buttons.size(); ++i)
        {
            buttons[i].setToggleState(m_processor.hasSnapshot(static_cast<int>(i)),
                                      juce::dontSendNotification);
        }
    };
    if (m_sequencerPage != nullptr)
    {
        light(m_sequencerPage->snapshots);
    }
    if (m_livePage != nullptr)
    {
        light(m_livePage->snapshots);
    }
}

void PluginEditor::copyEnd(char from, char to)
{
    if (m_processor.copyEnd(from, to))
    {
        refreshProgramSurfaces();
    }
}

void PluginEditor::swapEnds()
{
    m_processor.swapEnds();
    refreshProgramSurfaces();
}

void PluginEditor::setPreview(int value)
{
    if (auto* parameter = m_processor.getValueTreeState().getParameter(
            PluginProcessor::parameterId(MorphFX::ParameterId::Preview)))
    {
        parameter->setValueNotifyingHost(MorphFX::normaliseParameter(
            MorphFX::ParameterId::Preview, static_cast<float>(value)));
    }
    refreshPreviewButtons();
}

void PluginEditor::previewEnd(char side)
{
    setPreview(m_processor.previewedEnd() == side ? 0 : (side == 'a' ? 1 : 2));
}

void PluginEditor::refreshPreviewButtons()
{
    const char previewed = m_processor.previewedEnd();
    m_hearA.setToggleState(previewed == 'a', juce::dontSendNotification);
    m_hearB.setToggleState(previewed == 'b', juce::dontSendNotification);
}

bool PluginEditor::endMuted(std::size_t side) const
{
    const auto id = side == 0 ? MorphFX::ParameterId::MuteA : MorphFX::ParameterId::MuteB;
    const auto* value = m_processor.getValueTreeState().getRawParameterValue(
        PluginProcessor::parameterId(id));
    return value != nullptr && value->load() >= 0.5f;
}

void PluginEditor::setEndMuted(std::size_t side, bool muted)
{
    const auto id = side == 0 ? MorphFX::ParameterId::MuteA : MorphFX::ParameterId::MuteB;
    if (auto* parameter = m_processor.getValueTreeState().getParameter(
            PluginProcessor::parameterId(id)))
    {
        parameter->setValueNotifyingHost(
            MorphFX::normaliseParameter(id, muted ? 1.0f : 0.0f));
    }
}

void PluginEditor::refreshMuteButtons()
{
    m_effect.setToggleState(!(endMuted(0) && endMuted(1)), juce::dontSendNotification);
}

void PluginEditor::refreshMorphLane()
{
    const auto read = [this](MorphFX::ParameterId id) {
        const auto* value = m_processor.getValueTreeState().getRawParameterValue(
            PluginProcessor::parameterId(id));
        return value != nullptr ? value->load() : 0.0f;
    };
    m_morphLane.setValues(read(MorphFX::ParameterId::MorphPosition),
                          read(MorphFX::ParameterId::MorphCurve),
                          read(MorphFX::ParameterId::MorphCurveType));
}

void PluginEditor::refreshToneCurve()
{
    const auto readGlobal = [this](MorphFX::ParameterId id) {
        const auto* value = m_processor.getValueTreeState().getRawParameterValue(
            PluginProcessor::parameterId(id));
        return value != nullptr ? value->load() : 0.0f;
    };
    const auto readSide = [this](MorphFX::ParameterId id, char side) {
        const auto* value = m_processor.getValueTreeState().getRawParameterValue(
            PluginProcessor::programParameterId(id, side));
        return value != nullptr ? value->load() : 0.0f;
    };
    const auto typeOf = [&readSide](char side) {
        return std::clamp(
            static_cast<int>(std::lround(readSide(MorphFX::ParameterId::FilterType, side))),
            0, 2);
    };
    m_toneCurve.setValues(
        readGlobal(MorphFX::ParameterId::WetTilt),
        readSide(MorphFX::ParameterId::FilterCutoffHz, 'a'),
        readSide(MorphFX::ParameterId::FilterResonance, 'a'), typeOf('a'),
        readSide(MorphFX::ParameterId::FilterCutoffHz, 'b'),
        readSide(MorphFX::ParameterId::FilterResonance, 'b'), typeOf('b'), preparedRate());
}

void PluginEditor::refreshTail()
{
    const auto read = [this](MorphFX::ParameterId id, char side) {
        const auto* value = m_processor.getValueTreeState().getRawParameterValue(
            PluginProcessor::programParameterId(id, side));
        return value != nullptr ? value->load() : 0.0f;
    };
    // One delay line's tail: each repeat is the last one multiplied by the line's feedback, so
    // the time to fall 60 dB is the delay times ln(0.001)/ln(|feedback|). A feedback of 0 (or
    // one too small to measure) leaves the single echo the line plays, and a delay of 0 leaves
    // nothing.
    const auto lineTail = [&read](char side, MorphFX::ParameterId delay,
                                  MorphFX::ParameterId feedback) {
        const float delaySeconds = read(delay, side) * 0.001f;
        const float amount = std::abs(read(feedback, side));
        if (delaySeconds <= 0.0f)
        {
            return 0.0f;
        }
        if (amount < 0.001f)
        {
            return delaySeconds;
        }
        return delaySeconds * std::log(0.001f) / std::log(amount);
    };
    // Four lines, two an end: the pair is heard as the one that rings last, so the longer tail
    // is the one the meter draws.
    float longest = 0.0f;
    for (const char side : {'a', 'b'})
    {
        longest = juce::jmax(longest,
                             lineTail(side, MorphFX::ParameterId::DelayTimeAMs,
                                      MorphFX::ParameterId::FeedbackA),
                             lineTail(side, MorphFX::ParameterId::DelayTimeBMs,
                                      MorphFX::ParameterId::FeedbackB));
    }
    m_meter.setTail(longest);
}

float PluginEditor::tailSeconds() const
{
    return m_meter.tailSeconds();
}

float PluginEditor::tailFraction() const
{
    return m_meter.tailFraction();
}

juce::Rectangle<int> PluginEditor::tailBar() const
{
    return m_meter.tailBar().translated(m_meter.getX(), m_meter.getY());
}

void PluginEditor::captureBlend()
{
    juce::String refusal;
    if (!m_processor.captureBlend(refusal))
    {
        // The press did nothing, so it has to say why: the pair still plays what it played, and
        // the reason names the mismatch the Modern page's chooser can fix.
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                               "Capture did nothing", refusal);
        return;
    }
    refreshProgramSurfaces();
}

void PluginEditor::refreshProgramSurfaces()
{
    // The pages and the headings are drawn from program data, not from a parameter, so nothing
    // repaints them for a copy or a swap: an end is no longer the register it named, and its
    // routing and module set belong to the other end now.
    refreshMatrixPage();
    refreshModuleChooser();
    refreshPanelHeadings();
    // A swap, an undo and a capture write Curve and its family, and the lane draws both.
    refreshMorphLane();
    // A copy, a swap or an undo moves the filter settings the tone curve draws.
    refreshToneCurve();
    // A copy, a swap, an undo, a compare, a snapshot's recall, a capture and a two-file load
    // all put another sound in place (9.3), so the line that named the row's values goes.
    clearChangedLine();
}

juce::String PluginEditor::extraProgramRow() const
{
    // A pair from two files (3.3) and a pair a document named (3.1) are both no program, so
    // the window says which one plays in one row of its own; the host's list stays the 18.
    if (m_processor.pairIsFromFiles())
    {
        return kTwoFilesRow;
    }
    return m_processor.userRowName();
}

void PluginEditor::rebuildProgramList()
{
    m_programChoice.clear(juce::dontSendNotification);
    for (int i = 0; i < m_processor.getNumPrograms(); ++i)
    {
        m_programChoice.addItem(m_processor.getProgramName(i), i + 1);
    }

    // The extra row is what plays, so it is the selection when there is one, and picking it
    // changes nothing. Without one, the box shows the program the processor is on.
    const juce::String extra = extraProgramRow();
    if (extra.isNotEmpty())
    {
        m_programChoice.addItem(extra, m_processor.getNumPrograms() + 1);
        m_programChoice.setSelectedItemIndex(m_processor.getNumPrograms(),
                                             juce::dontSendNotification);
    }
    else
    {
        m_programChoice.setSelectedItemIndex(m_processor.getCurrentProgram(),
                                             juce::dontSendNotification);
    }
    m_shownProgram = m_processor.getCurrentProgram();
    // The state this list was drawn from, so the next tick does not rebuild it for a change it
    // has already drawn and a pick on its way is not reset under the handler that made it.
    m_shownListVersion = m_processor.listVersion();
    nameList(m_programChoice);
}

void PluginEditor::doubleClickFromPress(juce::Component* pressed)
{
    // A press on the box's text lands on its child label, which the box listens to; the
    // rename belongs to the box, so the label counts as the box.
    if (pressed == &m_programChoice ||
        (pressed != nullptr && pressed->getParentComponent() == &m_programChoice))
    {
        // A second press belongs to the rename, not to the list's menu.
        m_programChoice.cancelPendingPopup();
        beginProgramRename();
    }
    else if (pressed == &m_presetName)
    {
        beginPresetFilter();
    }
}

void PluginEditor::popupFromPress(juce::Component* pressed)
{
    // A right press on Undo opens the history (5.4): every step by name, newest first, so the
    // press picks the one to put back rather than only the last.
    if (pressed == &m_undo)
    {
        showUndoHistory();
        return;
    }

    if (pressed == &m_presetName)
    {
        toggleBrowsedFavourite();
        return;
    }

    // A right press on a control teaches it the next CC (4.1), and the same press again takes
    // that CC away: one gesture sets and clears, as the browser's star does. A control without
    // a parameter - a label, the strip - is not a target, so the press does nothing.
    const juce::String id = pressed != nullptr ? pressed->getComponentID() : juce::String();

    // A right press on a stored pair's slot (3.4) stores the live pair over it, so a pair that
    // moved can be kept where it was. The Live page has its own four buttons with the same
    // behaviour. The slot is not a parameter, so it is not a learn target.
    const bool liveSnapshot = id.startsWith("liveSnapshot") && id.length() == 13;
    if (liveSnapshot || (id.startsWith("snapshot") && id.length() == 9))
    {
        const int slot = id[liveSnapshot ? 12 : 8] - 'A';
        if (slot >= 0 && slot < PluginProcessor::kSnapshotCount)
        {
            storeSnapshotButton(slot);
            return;
        }
    }

    // The Live page has its own copies of controls the top row also shows, and its assignable
    // knobs stand in for whichever host parameter they hold. A right press on either teaches
    // the host parameter behind it, exactly as the top-row control does.
    static constexpr struct
    {
        const char* id;
        MorphFX::ParameterId parameter;
    } kLiveControls[] = {{"livePosition", MorphFX::ParameterId::MorphPosition},
                         {"liveFreezeA", MorphFX::ParameterId::FreezeA},
                         {"liveFreezeB", MorphFX::ParameterId::FreezeB},
                         {"liveMuteA", MorphFX::ParameterId::MuteA},
                         {"liveMuteB", MorphFX::ParameterId::MuteB}};
    juce::String learnId = id;
    for (const auto& control : kLiveControls)
    {
        if (id == control.id)
        {
            learnId = PluginProcessor::parameterId(control.parameter);
            break;
        }
    }
    if (id.startsWith("liveKnob") && id.length() == 9)
    {
        const int slot = id[8] - '1';
        learnId = juce::isPositiveAndBelow(slot, PluginProcessor::kLiveKnobCount)
                      ? m_processor.liveKnobTarget(slot)
                      : juce::String();
    }

    if (learnId.isEmpty() ||
        m_processor.getValueTreeState().getParameter(learnId) == nullptr)
    {
        return;
    }
    if (m_processor.ccForParameter(learnId) >= 0 || m_processor.learnTarget() == learnId)
    {
        m_processor.clearCcFor(learnId);
        // A CC that is gone says nothing: the line goes with it rather than standing for
        // the three seconds a taken CC does.
        m_learnWaitingId.clear();
        m_learnStatusUntil = 0.0;
        m_learnStatus->setText({}, juce::dontSendNotification);
        return;
    }
    m_processor.armLearn(learnId);
    refreshLearnStatus();
}

juce::String PluginEditor::controlNameFor(const juce::String& parameterId)
{
    auto& state = m_processor.getValueTreeState();
    if (auto* const parameter = state.getParameter(parameterId))
    {
        const juce::String name = parameter->getName(48);
        // The layout names an end's control "A: Delay A"; the line says which control it
        // is, and the panel already tells the end.
        for (const char* const prefix : {"A: ", "B: "})
        {
            if (name.startsWith(prefix))
            {
                return name.substring(3);
            }
        }
        return name;
    }
    return {};
}

void PluginEditor::refreshLearnStatus()
{
    const juce::String waiting = m_processor.learnTarget();
    juce::String text;
    if (waiting.isNotEmpty())
    {
        m_learnWaitingId = waiting;
        text = "Waiting for a CC: " + controlNameFor(waiting);
    }
    else
    {
        if (m_learnWaitingId.isNotEmpty())
        {
            // The wait is over: a CC bound to that control is the one it took.
            const int cc = m_processor.ccForParameter(m_learnWaitingId);
            const juce::String learned = controlNameFor(m_learnWaitingId);
            m_learnWaitingId.clear();
            if (cc >= 0)
            {
                text = "CC " + juce::String(cc) + ": " + learned;
                m_learnStatusUntil =
                    juce::Time::getMillisecondCounterHiRes() + kLearnStatusHoldMs;
            }
        }
        else if (juce::Time::getMillisecondCounterHiRes() < m_learnStatusUntil)
        {
            text = m_learnStatus->getText();
        }
    }
    if (m_learnStatus->getText() != text)
    {
        m_learnStatus->setText(text, juce::dontSendNotification);
        // A screen reader hears the state too (K7): the line is a title on the label.
        m_learnStatus->setTitle(text);
        // The two lines share the strip's right end (9.3), so the recall's waits while this
        // one has something to say. Only a change here moves it, so this is its one call.
        refreshFootLine();
    }
}

void PluginEditor::beginProgramRename()
{
    const int program = m_processor.getCurrentProgram();
    if (!juce::isPositiveAndBelow(program, m_processor.getNumPrograms()))
    {
        return;
    }
    m_renaming = true;
    m_programRename.setBounds(m_programChoice.getBounds());
    // The box names the row the box shows (3.1): the document's row when one is listed, and the
    // program row the processor is on otherwise. The commit reads the same rule.
    m_programRename.setText(m_processor.userRowName().isNotEmpty()
                                ? m_processor.userRowName()
                                : m_processor.getProgramName(program),
                            juce::dontSendNotification);
    m_programRename.setVisible(true);
    m_programRename.toFront(true);
    m_programRename.selectAll();
    m_programRename.grabKeyboardFocus();
}

void PluginEditor::commitProgramRename()
{
    if (!m_renaming)
    {
        return;
    }
    m_renaming = false;
    const juce::String typed = m_programRename.getText();
    m_programRename.setVisible(false);

    // The box names the row it shows (3.1): the document's row when one is listed, and the
    // program row the processor is on otherwise. One press, one rule.
    if (m_processor.userRowName().isNotEmpty())
    {
        m_processor.renameUserRow(typed);
    }
    else
    {
        m_processor.changeProgramName(m_processor.getCurrentProgram(), typed);
    }
    // The list is drawn from the processor's names, so it is rebuilt on the next tick; the
    // keyboard goes back to the box, which is where the player was before the rename.
    m_programChoice.grabKeyboardFocus();
}

void PluginEditor::cancelProgramRename(bool returnFocus)
{
    if (!m_renaming)
    {
        return;
    }
    m_renaming = false;
    m_programRename.setVisible(false);
    if (returnFocus)
    {
        m_programChoice.grabKeyboardFocus();
    }
}

void PluginEditor::timerCallback()
{
    // Where the box was when the tick began (9.3): a list rebuild below moves m_shownProgram to
    // the processor's row, so the recall's line reads this copy rather than that field.
    const int programAtTick = m_shownProgram;
    // A restored state can come from a build with a different list, so the item count is
    // checked before the selection is compared against it. A two-file pair carries one row
    // more (3.3), so a flag that moved rebuilds the list rather than only selecting a row.
    const int rows = m_processor.getNumPrograms() + (extraProgramRow().isNotEmpty() ? 1 : 0);
    // A rename (3.1) or a user row changes no program, so the list is rebuilt when the
    // processor says its state moved, not only when a row appears or goes.
    const int listVersion = m_processor.listVersion();
    if (m_programChoice.getNumItems() != rows || listVersion != m_shownListVersion)
    {
        m_shownListVersion = listVersion;
        rebuildProgramList();
    }

    // The box's own change arrives asynchronously, so a box that names a different program
    // than the one loaded is a choice in flight, not a stale box: snapping it back here
    // would drop the choice before its handler ever ran. Only the processor moving under the
    // box - a host program change, or a restored state - rewrites the selection.
    const int program = m_processor.getCurrentProgram();
    if (program != m_shownProgram)
    {
        m_shownProgram = program;
        m_programChoice.setSelectedItemIndex(program, juce::dontSendNotification);
        nameList(m_programChoice);
    }

    // A host's program change arrives here (9.3), so the window says what the new row plays.
    // The tick's starting row is the comparison, because a rebuild above has moved the box.
    if (program != programAtTick)
    {
        refreshChangedLine();
    }

    refreshEditButtons();
    refreshLiveKnobs();

    // Each end's register box follows the processor the same way, for the same reason: a
    // factory program clears the pairing and a restored state brings one back, while a pick
    // of the box's own is already recorded by its handler before this runs.
    for (std::size_t side = 0; side < 2; ++side)
    {
        const int slot = m_processor.getRegisterForSide(side == 0 ? 'a' : 'b');
        RegisterChoice& choice = m_registerChoices[side];
        if (slot != choice.shown)
        {
            choice.shown = slot;
            choice.box.setSelectedItemIndex(slot, juce::dontSendNotification);
            choice.store.setEnabled(slot >= 0);
            // The poll is the only path a host's change to a register takes, so the words are
            // said here as well as where a hand picks one (K7).
            nameList(choice.box);
            // Another sound arrived (9.3), so the line goes - but not in the tick that a
            // program load wrote it, because a load clears the pairing as well.
            if (program == programAtTick)
            {
                clearChangedLine();
            }
        }
    }

    refreshPanelHeadings();

    // The preview is a parameter, so a host's automation or a restored project can set it while
    // the window is open: the buttons read it back rather than remembering a press.
    refreshPreviewButtons();
    refreshMuteButtons();

    // The lane is drawn from the three morph parameters, so a glide, the sequencer or a host's
    // lane moves it while the window is untouched.
    refreshMorphLane();
    // The tone curve follows the two ends' filters and the pair's tilt, so a host's lane or a
    // program load moves it too.
    refreshToneCurve();

    // The block's peak, not a paint's: the meter shows the window since the last poll, and
    // the clip hold measures from now.
    const PluginProcessor::OutputPeak output = m_processor.takeOutputPeak();
    m_meter.update(output.left, output.right, juce::Time::getMillisecondCounterHiRes());
    // The tail is the four delay lines' own reading, so a turn, an automation lane or a loaded
    // program moves it the way it moves the sound.
    refreshTail();

    // A cell can change without this editor touching it - an imported preset, a reloaded
    // project - so the page is read back while it is up.
    if (m_matrixPage.isVisible())
    {
        refreshMatrixPage();
    }

    // The sets are program data too, and the Modern page is where they are read.
    if (m_modernPage.isVisible())
    {
        refreshModuleChooser();
    }

    // A CC can arrive from the host while a control waits (4.1), so the poll is what ends
    // the wait in the window when no press follows.
    refreshLearnStatus();
}

void PluginEditor::refreshPanelHeadings()
{
    for (std::size_t side = 0; side < 2; ++side)
    {
        const int slot = m_processor.getRegisterForSide(side == 0 ? 'a' : 'b');
        const bool provisional =
            slot >= 0 && m_processor.registerIsProvisional(static_cast<std::size_t>(slot));
        // The axis, not a direction: either end can be where a move starts.
        const juce::String heading =
            (side == 0 ? "A end (position 0)" : "B end (position 1)") +
            (provisional ? ", provisional" : juce::String());
        if (m_panelHeadings[side].getText() != heading)
        {
            m_panelHeadings[side].setText(heading, juce::dontSendNotification);
            m_panelHeadings[side].setTitle(heading);
        }
    }
}

void PluginEditor::prepareControl(Control& control, const juce::String& parameterId,
                                  const juce::String& text)
{
    control.label.setText(text, juce::dontSendNotification);
    control.label.setJustificationType(juce::Justification::centred);
    control.label.setFont(labelFont());
    // Long names shrink instead of clipping: "Filter Resonance" is wider than a third
    // of a panel at 11 px, and this keeps the layout honest if a name gets longer.
    control.label.setMinimumHorizontalScale(0.75f);
    control.label.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    // The label takes the control's id with a suffix, so a check finds the text the way it finds
    // the slider - which is how the strip's labels are measured against the cells they sit in.
    control.label.setComponentID(parameterId + "Label");
    addAndMakeVisible(control.label);

    control.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    // The dial fills the space the cell leaves it (6.2): the stock V4 inset was drawn for a
    // knob twice this cell's dial area and leaves a ring that reads as a dot.
    control.slider.setLookAndFeel(&rotaryLookAndFeel());
    // The parameter's id, as the destination boxes carry theirs: a control can then be named
    // without reaching into the editor's members.
    control.slider.setComponentID(parameterId);
    // juce::Slider turns keyboard focus off in its own constructor, so a rotary is unreachable
    // by Tab until this line exists (K1).
    control.slider.setWantsKeyboardFocus(true);
    addAndMakeVisible(control.slider);

    // A drag is one edit (5.4): the pair before it is what Undo puts back. A host's automation
    // opens no gesture here, and the processor's own edits push their own snapshot.
    control.slider.onDragStart = [this, parameterId] {
        m_processor.beginUndoEdit(controlNameFor(parameterId));
    };

    control.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        m_processor.getValueTreeState(), parameterId, control.slider);

    // After the attachment: the slider knows its range only once it is bound.
    control.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false,
                                   textBoxWidthFor(control.slider), kTextBoxHeight);

    // A slider's value box is a child that asks for the keyboard on its own. It is not a stop:
    // the slider is the control a hand works, and a stop with no id cannot be named to a screen
    // reader. A typed value reaches the box through the slider, which keeps the keys (K6).
    for (juce::Component* const child : control.slider.getChildren())
    {
        child->setWantsKeyboardFocus(false);
    }

    // What a screen reader says (K7): the panel's label as the title, which names the end, and
    // the value with its range as the description. The description is refreshed from the
    // slider's own change, so a read-out follows a hand, a host lane and a restored project.
    control.slider.setTitle(text);
    control.slider.setDescription(describeSlider(control.slider));
    control.slider.onValueChange = [&control] {
        control.slider.setDescription(describeSlider(control.slider));
    };
}

juce::String PluginEditor::describeSlider(juce::Slider& slider)
{
    return slider.getTextFromValue(slider.getValue()) + ", from " +
           slider.getTextFromValue(slider.getMinimum()) + " to " +
           slider.getTextFromValue(slider.getMaximum());
}

juce::String PluginEditor::describeChoice(const juce::ComboBox& box)
{
    // The words the list shows: its item, or the words it shows with no item. getText() is
    // empty when nothing is selected, so "No register" has to be asked for by name.
    juce::String item = box.getText();
    if (item.isEmpty())
    {
        item = box.getTextWhenNothingSelected();
    }
    if (item.isEmpty())
    {
        item = "nothing";
    }
    return "One of " + juce::String(box.getNumItems()) + " choices, now " + item;
}

void PluginEditor::nameList(juce::ComboBox& box)
{
    const juce::String words = describeChoice(box);
    if (box.getDescription() != words)
    {
        box.setDescription(words);
    }
}

void PluginEditor::nameControls()
{
    const std::function<void(juce::Component&)> visit = [&](juce::Component& parent) {
        for (juce::Component* const child : parent.getChildren())
        {
            if (child == nullptr)
            {
                continue;
            }
            if (auto* const button = dynamic_cast<juce::Button*>(child))
            {
                // A toggle with no text of its own - a module in a set - is named by the
                // tooltip the page wrote for it, which is the only words it has.
                if (button->getTitle().isEmpty())
                {
                    button->setTitle(button->getButtonText().isNotEmpty()
                                         ? button->getButtonText()
                                         : button->getTooltip());
                }
                if (button->getDescription().isEmpty() && button->getTooltip().isNotEmpty())
                {
                    button->setDescription(button->getTooltip());
                }
            }
            else if (auto* const list = dynamic_cast<juce::ComboBox*>(child))
            {
                // A list built by hand - the program list and the two register boxes - carries
                // its title already and gets its item here, which is the words a screen reader
                // would otherwise read as nothing (K7).
                if (list->getDescription().isEmpty())
                {
                    nameList(*list);
                }
            }
            visit(*child);
        }
    };
    visit(*this);
}

void PluginEditor::prepareNamedChoice(Choice& choice, const juce::String& parameterId,
                                      const juce::String& text, int itemCount,
                                      juce::String (*itemName)(int))
{
    choice.label.setText(text, juce::dontSendNotification);
    choice.label.setJustificationType(juce::Justification::centred);
    choice.label.setFont(labelFont());
    choice.label.setMinimumHorizontalScale(0.75f);
    choice.label.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    // The chooser's label takes the control's id with the same suffix a slider's does, so a
    // check measures the name against the cell the way it measures a slider's.
    choice.label.setComponentID(parameterId + "Label");
    addAndMakeVisible(choice.label);

    auto* const parameter = m_processor.getValueTreeState().getParameter(parameterId);
    // A list's item n holds the value n steps above its parameter's range's bottom: the
    // destination, the routing mode and the tap division start at 0, and 8a's shift starts at
    // -12. The item's name is asked for that value, so the box and the parameter agree.
    const int lowest =
        parameter != nullptr
            ? static_cast<int>(std::lround(parameter->getNormalisableRange().start))
            : 0;
    for (int i = 0; i < itemCount; ++i)
    {
        choice.box.addItem(itemName(i + lowest), i + 1);
    }
    choice.box.setComponentID(parameterId);
    // What a screen reader says (K7): the label as the title, and the item the list is on with
    // the set it belongs to as the description. The description is refreshed from the two paths
    // an item can arrive by, a hand and a host, so it never names the item before last.
    choice.box.setTitle(text);
    nameList(choice.box);
    addAndMakeVisible(choice.box);

    if (parameter != nullptr)
    {
        // The parameter reaches the list through the attachment; the list reaches the
        // parameter through the press below, which is also where the undo snapshot goes in
        // front of the write. One writer, so the pair Undo puts back is the one before the
        // choice rather than after it.
        choice.attachment = std::make_unique<juce::ParameterAttachment>(
            *parameter,             [&box = choice.box, lowest](float value) {
                box.setSelectedItemIndex(static_cast<int>(std::lround(value)) - lowest,
                                         juce::dontSendNotification);
                nameList(box);
            });
        choice.attachment->sendInitialUpdate();
        choice.box.onChange = [this, &box = choice.box, parameter, step = text, lowest] {
            m_processor.beginUndoEdit(step);
            parameter->setValueNotifyingHost(parameter->convertTo0to1(
                static_cast<float>(box.getSelectedItemIndex() + lowest)));
            nameList(box);
        };
    }
}

void PluginEditor::prepareLoopColourChoice(Choice& choice, const juce::String& parameterId,
                                           const juce::String& text)
{
    choice.label.setText(text, juce::dontSendNotification);
    choice.label.setJustificationType(juce::Justification::centred);
    choice.label.setFont(labelFont());
    choice.label.setMinimumHorizontalScale(0.75f);
    choice.label.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    choice.label.setComponentID(parameterId + "Label");
    addAndMakeVisible(choice.label);

    auto* const parameter = m_processor.getValueTreeState().getParameter(parameterId);
    for (int i = 0; i < MorphFX::kLoopColourCount; ++i)
    {
        choice.box.addItem(MorphFX::kLoopColourStops[i].name, i + 1);
    }
    choice.box.setComponentID(parameterId);
    choice.box.setTitle(text);
    nameList(choice.box);
    addAndMakeVisible(choice.box);

    if (parameter != nullptr)
    {
        // A host write or a morph can hold a value between two stops: the list shows the
        // nearest stop without writing the parameter back, so the engine keeps the fraction.
        choice.attachment = std::make_unique<juce::ParameterAttachment>(
            *parameter, [&box = choice.box](float value) {
                box.setSelectedItemIndex(MorphFX::nearestLoopColour(value),
                                         juce::dontSendNotification);
                nameList(box);
            });
        choice.attachment->sendInitialUpdate();
        choice.box.onChange = [this, &box = choice.box, parameter, step = text] {
            m_processor.beginUndoEdit(step);
            const int selected = box.getSelectedItemIndex();
            if (selected >= 0 && selected < MorphFX::kLoopColourCount)
            {
                parameter->setValueNotifyingHost(parameter->convertTo0to1(
                    MorphFX::kLoopColourStops[selected].value));
            }
            nameList(box);
        };
    }
}

void PluginEditor::buildModernPage()
{
    m_modernPage.setComponentID("modernPageArea");
    addChildComponent(m_modernPage);

    m_modernHeading.setText(
        "Modern - damping, tap, filter type (low-pass at 0), reverb and pitch (level 0 is off)",
        juce::dontSendNotification);
    m_modernHeading.setFont(juce::FontOptions(12.0f));
    m_modernHeading.setJustificationType(juce::Justification::centredLeft);
    m_modernHeading.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    m_modernHeading.setComponentID("modernHeading");
    m_modernPage.addAndMakeVisible(m_modernHeading);

    // 4.3's scramble draws the values this page shows and the module set the chooser below
    // shows, so the press belongs on the page its result is read from.
    m_scramble.setComponentID("scramble");
    m_scramble.setTooltip(
        "Draw a new patch: both ends' values and the module set they share");
    m_scramble.onClick = [this] { m_processor.scramble(m_processor.nextScrambleSeed()); };
    m_modernPage.addAndMakeVisible(m_scramble);

    // Item 20's near draw: the same generator blended a quarter of the way into the patch
    // that is playing, so the variation stays near the sound the player likes.
    m_nearDraw.setComponentID("nearDraw");
    m_nearDraw.setTooltip(
        "Draw a variation near this patch: each value moves a quarter of the way toward a new "
        "draw");
    m_nearDraw.onClick = [this] { m_processor.nearDraw(m_processor.nextScrambleSeed()); };
    m_modernPage.addAndMakeVisible(m_nearDraw);

    // prepareControl and prepareNamedChoice add their pieces to the editor, so each is moved
    // onto the page here: the page must own them for one visibility call to swap the surface,
    // and a control left behind would stay up while the panels were hidden.
    const auto adopt = [this](juce::Component& component) {
        m_modernPage.addAndMakeVisible(component);
    };

    for (std::size_t side = 0; side < 2; ++side)
    {
        const char letter = (side == 0) ? 'a' : 'b';
        std::size_t rotary = 0;
        for (const MorphFX::ParameterId id : PluginProcessor::kModernParameters)
        {
            if (id == MorphFX::ParameterId::FilterType)
            {
                continue;  // a chooser below, not a dial
            }
            Control& control = m_modern[side * kModernRotaryCount + rotary];
            prepareControl(control, PluginProcessor::programParameterId(id, letter),
                           juce::String(side == 0 ? "A: " : "B: ") +
                               PluginProcessor::parameterLabel(id));
            adopt(control.label);
            adopt(control.slider);
            ++rotary;
        }
        prepareNamedChoice(
            m_filterTypes[side],
            PluginProcessor::programParameterId(MorphFX::ParameterId::FilterType, letter),
            juce::String(side == 0 ? "A: " : "B: ") + "Filter Type", 3,
            &PluginProcessor::filterTypeName);
        adopt(m_filterTypes[side].label);
        adopt(m_filterTypes[side].box);
    }

    // 4.2's duck is one knob rather than one per end: there is one wet return to lower.
    // It shares the filter types' row, so the page keeps the height the chooser below needs.
    prepareControl(m_ducking, PluginProcessor::parameterId(MorphFX::ParameterId::Ducking),
                   PluginProcessor::parameterName(MorphFX::ParameterId::Ducking));
    adopt(m_ducking.label);
    adopt(m_ducking.slider);

    // 6.2's output trim is the pair's level, so it is one knob beside the duck rather than a
    // value of either end: the ends keep the balance their own trims gave them.
    prepareControl(m_outputTrim,
                   PluginProcessor::parameterId(MorphFX::ParameterId::OutputTrim),
                   PluginProcessor::parameterName(MorphFX::ParameterId::OutputTrim));
    adopt(m_outputTrim.label);
    adopt(m_outputTrim.slider);

    // 7.1's tone tilt shapes the same wet return, so it is the third knob on that row.
    prepareControl(m_wetTilt, PluginProcessor::parameterId(MorphFX::ParameterId::WetTilt),
                   PluginProcessor::parameterName(MorphFX::ParameterId::WetTilt));
    adopt(m_wetTilt.label);
    adopt(m_wetTilt.slider);

    // 15.1's tone curve: the two ends' filter response with the pair's tilt added, at the
    // foot of the page. A drawing like the morph lane: it takes no press and draws no words.
    m_toneCurve.setComponentID("toneCurve");
    m_modernPage.addAndMakeVisible(m_toneCurve);
    refreshToneCurve();

    buildModuleChooser();
}

void PluginEditor::prepareRegisterChoice(std::size_t side)
{
    RegisterChoice& choice = m_registerChoices[side];
    const char letter = (side == 0) ? 'a' : 'b';
    const bool isA = letter == 'a';

    choice.label.setText("Register", juce::dontSendNotification);
    choice.label.setFont(labelFont());
    choice.label.setJustificationType(juce::Justification::centredRight);
    choice.label.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    addAndMakeVisible(choice.label);

    // Item i is slot i, named the way the unit numbers its registers, so the display and
    // the docs agree while the bank's indices stay zero-based. The summaries are added when
    // the list opens, not here: what is on disk and in the state is the number alone.
    for (int slot = 0; slot < static_cast<int>(PluginProcessor::kNumRegisters); ++slot)
    {
        choice.box.addItem("Register " + juce::String(slot + 1), slot + 1);
    }
    choice.box.onAboutToShow = [this, side] { refreshRegisterItems(side); };
    choice.box.setTextWhenNothingSelected("No register");
    choice.box.setComponentID(isA ? "registerA" : "registerB");
    // The title is what a screen reader and a UI automation client read: the items stay the
    // unit's numbering, the control says which end it belongs to.
    choice.box.setTitle(isA ? "Register A" : "Register B");
    addAndMakeVisible(choice.box);

    choice.box.onChange = [this, side] {
        RegisterChoice& picked = m_registerChoices[side];
        const int slot = picked.box.getSelectedItemIndex();
        if (slot < 0)
        {
            return;
        }
        // Recorded before the write: the poll must not snap the box back while the
        // asynchronous change is still on its way.
        picked.shown = slot;
        m_processor.selectRegister(side == 0 ? 'a' : 'b', slot);
        // The end now plays the register rather than the row (9.3), so the line that named
        // the row's values may no longer say what plays.
        clearChangedLine();
        picked.store.setEnabled(true);
        nameList(picked.box);
    };

    choice.store.setComponentID(isA ? "storeA" : "storeB");
    choice.store.setTitle(isA ? "Store A" : "Store B");
    choice.store.setTooltip("Store this end's effect in the register it names");
    choice.store.setEnabled(false);
    choice.store.onClick = [this, side] {
        const int slot = m_registerChoices[side].box.getSelectedItemIndex();
        if (slot >= 0)
        {
            m_processor.storeRegister(side == 0 ? 'a' : 'b', slot);
        }
    };
    addAndMakeVisible(choice.store);
}

void PluginEditor::RegisterBox::showPopup()
{
    if (onAboutToShow)
    {
        onAboutToShow();
    }
    juce::ComboBox::showPopup();
}

void PluginEditor::refreshRegisterItems(std::size_t side)
{
    RegisterBox& box = m_registerChoices[side].box;
    const int selected = box.getSelectedItemIndex();
    // Clearing keeps the item ids, so the box still names the same slot when the list is
    // rebuilt underneath it; the selection is restored without a second change message.
    box.clear(juce::dontSendNotification);
    for (int slot = 0; slot < static_cast<int>(PluginProcessor::kNumRegisters); ++slot)
    {
        const juce::String summary = m_processor.describeRegister(slot);
        box.addItem("Register " + juce::String(slot + 1) +
                        (summary.isNotEmpty() ? " - " + summary : juce::String()),
                    slot + 1);
    }
    box.setSelectedItemIndex(selected, juce::dontSendNotification);
    // The summaries are part of the words a reader hears, so a rebuilt list says them now (K7).
    nameList(box);
}

void PluginEditor::placeRegisterChoice(RegisterChoice& choice, juce::Rectangle<int> row)
{
    choice.label.setBounds(row.removeFromLeft(kRegisterLabelWidth));
    choice.box.setBounds(row.removeFromLeft(kRegisterChoiceWidth));
    row.removeFromLeft(kRegisterGap);
    // A store is one line of text, not a dial: keep it centred in the row's height.
    choice.store.setBounds(row.removeFromLeft(kRegisterStoreWidth)
                               .withSizeKeepingCentre(kRegisterStoreWidth,
                                                      kButtonHeight));
}

void PluginEditor::placeControl(Control& control, juce::Rectangle<int> cell)
{
    control.label.setBounds(cell.removeFromTop(kLabelHeight));
    control.slider.setBounds(cell);
}

void PluginEditor::placeChoice(Choice& choice, juce::Rectangle<int> cell)
{
    choice.label.setBounds(cell.removeFromTop(kLabelHeight));
    // A list needs one line where a rotary needs a dial: centre it in the rest of the cell
    // so the row keeps the grid's height.
    choice.box.setBounds(
        cell.withSizeKeepingCentre(cell.getWidth() - kChoiceInset, kChoiceHeight));
}

PluginEditor::MorphLane::MorphLane()
{
    setTooltip("Where the pair sits between A and B, and the curve the move follows");
    // A drawing, not a surface: a press here would be a control nobody asked for.
    setInterceptsMouseClicks(false, false);
}

void PluginEditor::MorphLane::setValues(float position, float curve, float family)
{
    m_position = juce::jlimit(0.0f, 1.0f, position);
    m_curve = juce::jlimit(0.0f, 1.0f, curve);
    m_family = MorphFX::morphCurveFamilyFromValue(family);
    repaint();
}

float PluginEditor::MorphLane::shapedAt(float fraction) const
{
    // The controller's own mapping, so the drawing cannot disagree with what sounds.
    return MorphFX::applyMorphCurve(juce::jlimit(0.0f, 1.0f, fraction), m_curve, m_family);
}

void PluginEditor::MorphLane::paint(juce::Graphics& g)
{
    g.setColour(juce::Colour(0xff23232e));
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 3.0f);

    auto track = getLocalBounds().reduced(4, 1);
    auto aCell = track.removeFromLeft(12);
    auto bCell = track.removeFromRight(12);

    g.setFont(juce::FontOptions(9.0f));
    g.setColour(juce::Colours::lightgrey);
    g.drawText("A", aCell, juce::Justification::centred);
    g.drawText("B", bCell, juce::Justification::centred);

    // Where a shaped amount sits in the strip: A along the bottom, B along the top.
    const auto pointAt = [&track](float fraction, float shaped) {
        return juce::Point<float>(
            static_cast<float>(track.getX()) +
                fraction * static_cast<float>(track.getWidth()),
            static_cast<float>(track.getBottom()) - 1.0f -
                shaped * (static_cast<float>(track.getHeight()) - 2.0f));
    };

    // The straight line a curve of a half draws, under the shaped one: the two together are what
    // says how far the move bends rather than only where it ends.
    g.setColour(juce::Colour(0xff3c3c4a));
    g.drawLine(juce::Line<float>(pointAt(0.0f, 0.0f), pointAt(1.0f, 1.0f)), 1.0f);

    juce::Path curve;
    for (int i = 0; i <= 32; ++i)
    {
        const float fraction = static_cast<float>(i) / 32.0f;
        const juce::Point<float> at = pointAt(fraction, shapedAt(fraction));
        if (i == 0)
        {
            curve.startNewSubPath(at);
        }
        else
        {
            curve.lineTo(at);
        }
    }
    g.setColour(juce::Colour(0xff8fb8ff));
    g.strokePath(curve, juce::PathStrokeType(1.5f));

    // The marker: where Position stands, on the line the curve draws for it.
    const juce::Point<float> marker = pointAt(m_position, shapedAt(m_position));
    g.setColour(juce::Colours::white);
    g.drawLine(juce::Line<float>(
                   juce::Point<float>(marker.x, static_cast<float>(track.getY())),
                   juce::Point<float>(marker.x, static_cast<float>(track.getBottom()))),
               1.0f);
    g.fillEllipse(marker.x - 3.0f, marker.y - 3.0f, 6.0f, 6.0f);
}

PluginEditor::ToneCurve::ToneCurve()
{
    setInterceptsMouseClicks(false, false);
}

void PluginEditor::ToneCurve::setValues(float tilt, float cutoffA, float resonanceA, int typeA,
                                        float cutoffB, float resonanceB, int typeB,
                                        int sampleRate)
{
    m_tilt = juce::jlimit(-1.0f, 1.0f, tilt);
    m_cutoff[0] = cutoffA;
    m_cutoff[1] = cutoffB;
    m_resonance[0] = resonanceA;
    m_resonance[1] = resonanceB;
    m_type[0] = typeA;
    m_type[1] = typeB;
    m_sampleRate = sampleRate > 0 ? sampleRate : 44100;
    repaint();
}

float PluginEditor::ToneCurve::gainDbAt(std::size_t side, float frequencyHz) const
{
    const std::size_t index = side == 0 ? 0 : 1;
    return MorphFX::filterMagnitudeDb(m_cutoff[index], m_resonance[index], m_type[index],
                                      frequencyHz, m_sampleRate) +
           MorphFX::wetTiltMagnitudeDb(m_tilt, frequencyHz, m_sampleRate);
}

void PluginEditor::ToneCurve::paint(juce::Graphics& g)
{
    constexpr float kMinHz = 20.0f;
    constexpr float kMaxHz = 20000.0f;
    constexpr float kMinDb = -24.0f;
    constexpr float kMaxDb = 24.0f;
    const float logRange = std::log(kMaxHz / kMinHz);

    const auto bounds = getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xff23232e));
    g.fillRoundedRectangle(bounds, 3.0f);

    const juce::Rectangle<float> plot = bounds.reduced(2.0f, 1.0f);
    const auto levelY = [&plot](float db) {
        const float level = (db - kMinDb) / (kMaxDb - kMinDb);
        return plot.getBottom() - juce::jlimit(0.0f, 1.0f, level) * plot.getHeight();
    };
    const auto pointAt = [&plot, logRange, &levelY](float frequencyHz, float db) {
        const float fraction = std::log(frequencyHz / kMinHz) / logRange;
        return juce::Point<float>(plot.getX() + fraction * plot.getWidth(), levelY(db));
    };

    // A 0 dB line and the two 12 dB lines: the grid the curves are read against. No words.
    g.setColour(juce::Colour(0xff3c3c4a));
    for (const float db : {12.0f, 0.0f, -12.0f})
    {
        g.drawLine(plot.getX(), levelY(db), plot.getRight(), levelY(db), 1.0f);
    }

    const juce::Colour colours[2]{juce::Colour(0xff8fb8ff), juce::Colour(0xffe0a060)};
    constexpr int kSegments = 128;
    for (std::size_t side = 0; side < 2; ++side)
    {
        juce::Path curve;
        for (int i = 0; i <= kSegments; ++i)
        {
            const float fraction = static_cast<float>(i) / static_cast<float>(kSegments);
            const float frequencyHz = kMinHz * std::pow(kMaxHz / kMinHz, fraction);
            const juce::Point<float> at = pointAt(frequencyHz, gainDbAt(side, frequencyHz));
            if (i == 0)
            {
                curve.startNewSubPath(at);
            }
            else
            {
                curve.lineTo(at);
            }
        }
        g.setColour(colours[side]);
        g.strokePath(curve, juce::PathStrokeType(1.5f));
    }
}

PluginEditor::PeakMeter::PeakMeter()
{
    setComponentID("outputMeter");
    setTitle("Output peak meter");
    setTooltip("Output peak in dBFS; the CLIP lamp holds for two seconds after an over. "
               "Click to clear it.");
}

void PluginEditor::PeakMeter::paint(juce::Graphics& g)
{
    auto area = getLocalBounds().reduced(1);
    auto lamp =
        area.removeFromRight(kMeterClipWidth).withSizeKeepingCentre(kMeterClipWidth, 12);
    area.removeFromRight(kMeterGap);
    auto readout = area.removeFromRight(kMeterReadoutWidth);
    area.removeFromRight(kMeterGap);

    // The tail (5.3) takes the strip under the channels: the meter answers "how long" as well
    // as "how loud", and the title row has no second place to put it.
    const juce::Rectangle<int> tail = area.removeFromBottom(kMeterTailHeight);
    area.removeFromBottom(kMeterTailGap);

    const int barHeight = juce::jmax(3, (area.getHeight() - 2) / 2);
    juce::Rectangle<int> bars[2]{area.removeFromTop(barHeight), {}};
    area.removeFromTop(2);
    bars[1] = area.removeFromTop(barHeight);

    for (int i = 0; i < 2; ++i)
    {
        const juce::Rectangle<int>& bar = bars[i];
        g.setColour(juce::Colour(0xff101014));
        g.fillRect(bar);
        g.setColour(juce::Colour(0xff2c2c36));
        g.drawRect(bar, 1);

        const int filled =
            juce::roundToInt(meterFraction(m_level[i]) * static_cast<float>(bar.getWidth()));
        if (filled > 0)
        {
            // The gradient spans the whole bar, so the colour at a point means the same
            // whatever is filled: green at -60, red at full scale.
            const juce::ColourGradient gradient(
                juce::Colour(0xff35c759), static_cast<float>(bar.getX()), 0.0f,
                juce::Colour(0xffe5484d), static_cast<float>(bar.getRight()), 0.0f, false);
            g.setGradientFill(gradient);
            g.fillRect(bar.withWidth(filled));
        }
    }

    // The tail: a bed the length of the bar, and a fill for the seconds it holds. Light grey
    // rather than a level's green-to-red: it is a time, not a headroom, and a colour would
    // read as a warning beside a live meter.
    g.setColour(juce::Colour(0xff101014));
    g.fillRect(tail);
    g.setColour(juce::Colour(0xff2c2c36));
    g.drawRect(tail, 1);
    const int tailFilled =
        juce::roundToInt(tailFraction() * static_cast<float>(tail.getWidth()));
    if (tailFilled > 0)
    {
        g.setColour(juce::Colours::lightgrey);
        g.fillRect(tail.withWidth(tailFilled).reduced(1));
    }

    g.setColour(m_clipped ? juce::Colour(0xffe5484d) : juce::Colour(0xff272730));
    g.fillRoundedRectangle(lamp.toFloat(), 2.0f);
    g.setColour(m_clipped ? juce::Colours::white : juce::Colour(0xff6a6a74));
    g.setFont(juce::FontOptions(8.5f));
    g.drawText("CLIP", lamp, juce::Justification::centred);

    const juce::String figure =
        m_peak > 0.0f
            ? juce::String::formatted("%.1f", juce::Decibels::gainToDecibels(m_peak, -60.0f))
            : juce::String("-inf");
    g.setColour(m_clipped ? juce::Colour(0xffe5484d) : juce::Colours::lightgrey);
    g.setFont(juce::FontOptions(10.0f));
    g.drawText(figure, readout, juce::Justification::centredRight);
}

juce::Rectangle<int> PluginEditor::PeakMeter::tailBar() const
{
    // The same strip paint() uses: the channels' width, at the meter's foot. The lamp and the
    // readout own the right end, so the tail stops where the bars do.
    auto area = getLocalBounds().reduced(1);
    area.removeFromRight(kMeterClipWidth);
    area.removeFromRight(kMeterGap);
    area.removeFromRight(kMeterReadoutWidth);
    area.removeFromRight(kMeterGap);
    return area.removeFromBottom(kMeterTailHeight);
}

float PluginEditor::PeakMeter::tailFraction() const
{
    return juce::jlimit(0.0f, 1.0f, m_tailSeconds / kTailCeilingSeconds);
}

void PluginEditor::PeakMeter::setTail(float seconds)
{
    const float next = juce::jlimit(0.0f, 60.0f, seconds);
    if (std::abs(next - m_tailSeconds) < 0.005f)
    {
        return;
    }
    m_tailSeconds = next;
    // The figure in the tooltip is the one the bar only shows as a length: a full bar cannot
    // say whether it holds ten seconds or forty, and the words are not drawn, so the window's
    // count of drawn words does not move with the reading.
    setTooltip(juce::String("Output peak in dBFS; the CLIP lamp holds for two seconds after an "
                            "over. Click to clear it. Echo tail: ") +
               (next > 0.0f ? juce::String(next, 2) + " s to fall 60 dB, from the longest "
                                                    "delay line and its feedback"
                            : juce::String("nothing ringing")));
    repaint();
}

void PluginEditor::PeakMeter::mouseDown(const juce::MouseEvent& event)
{
    if (event.mods.isPopupMenu())
    {
        return;
    }
    m_clipped = false;
    m_clipHoldUntilMs = 0.0;
    repaint();
}

void PluginEditor::PeakMeter::update(float left, float right, double nowMs)
{
    const float incoming[2] = {left, right};
    bool changed = false;
    for (int i = 0; i < 2; ++i)
    {
        const float next = juce::jmax(incoming[i], m_level[i] * kMeterFall);
        changed = changed || next != m_level[i];
        m_level[i] = next;
    }

    const float peak = juce::jmax(m_level[0], m_level[1]);
    if (peak != m_peak)
    {
        m_peak = peak;
        changed = true;
    }

    if (incoming[0] >= 1.0f || incoming[1] >= 1.0f)
    {
        m_clipHoldUntilMs = nowMs + kClipHoldMs;
        if (!m_clipped)
        {
            m_clipped = true;
            changed = true;
        }
    }
    else if (m_clipped && nowMs >= m_clipHoldUntilMs)
    {
        m_clipped = false;
        changed = true;
    }

    if (changed)
    {
        repaint();
    }
}

void PluginEditor::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff1a1a20));

    // No name is painted here: the title row holds more controls than 620 px can space with a
    // name between them, so a painted one was covered by the buttons and only the letters that
    // fell in the two 4 px gaps showed through. A host's title bar names the plug-in, and the
    // standalone's strip names the application, so neither reads this editor for a name.

    // The panel backdrops belong to the Classic page: while a page is up, two empty rounded
    // rectangles behind it would read as panels that failed to draw. Every other page is a
    // page like the others, even when it draws no surface of its own.
    if (!m_matrixPage.isVisible() && !m_modernPage.isVisible() &&
        !m_sequencerPage->page.isVisible() &&
        (m_livePage == nullptr || !m_livePage->page.isVisible()))
    {
        g.setColour(juce::Colour(0xff23232e));
        g.fillRoundedRectangle(m_panelA.expanded(2).toFloat(), 4.0f);
        g.fillRoundedRectangle(m_panelB.expanded(2).toFloat(), 4.0f);
    }

    // The two headings are labels, not paint: the provisional note belongs to the selected
    // slot and changes under the heading, so it has to be a component.
}

void PluginEditor::setScaleFactor(float newScale)
{
    // 5.2: a host's request draws the whole surface bigger, and the design stays the 620 x 768
    // the layout is written in, so no cell moves and the tallest page still ends inside 768.
    // The base sets the transform the host's frame is measured against and asserts it owns it,
    // so the clamp goes in front of that call rather than around it.
    juce::AudioProcessorEditor::setScaleFactor(juce::jlimit(kMinScale, kMaxScale, newScale));
}

juce::Rectangle<int> PluginEditor::drawnBounds() const
{
    return getLocalBounds().toFloat().transformed(getTransform())
        .getSmallestIntegerContainer();
}

void PluginEditor::resized()
{
    auto area = getLocalBounds().reduced(8);
    auto titleRow = area.removeFromTop(24); // the master, LFO division, tap, copies and meter
    // The pair's master sits at the title row's left end, where a window's on/off belongs and
    // where nothing else is drawn. It is the one switch here rather than on a panel because a
    // page takes the panels' place, and the effect's state belongs to the pair rather than to
    // whichever surface is showing. The row has no width for the two per-end switches as well:
    // the LFO division, the tap, the copies, Capture and the meter already fill it, and the
    // meter is a level a player reads at a glance.
    m_effect.setBounds(titleRow.removeFromLeft(kTitleButtonWidth)
                           .withSizeKeepingCentre(kTitleButtonWidth, kButtonHeight));
    m_meter.setBounds(titleRow.removeFromRight(kMeterWidth)
                          .withSizeKeepingCentre(kMeterWidth, kMeterHeight));
    // The two copies sit beside the meter: the controls that build a second end belong on the
    // row a player looks at before reaching for a panel.
    m_swapEnds.setBounds(titleRow.removeFromRight(kTitleButtonWidth)
                             .withSizeKeepingCentre(kTitleButtonWidth, kButtonHeight));
    titleRow.removeFromRight(kRegisterGap);
    m_copyBToA.setBounds(titleRow.removeFromRight(kTitleButtonWidth)
                             .withSizeKeepingCentre(kTitleButtonWidth, kButtonHeight));
    titleRow.removeFromRight(kRegisterGap);
    m_copyAToB.setBounds(titleRow.removeFromRight(kTitleButtonWidth)
                             .withSizeKeepingCentre(kTitleButtonWidth, kButtonHeight));
    titleRow.removeFromRight(kRegisterGap);
    m_captureBlend.setBounds(titleRow.removeFromRight(kCaptureButtonWidth)
                                 .withSizeKeepingCentre(kCaptureButtonWidth, kButtonHeight));
    titleRow.removeFromRight(kRegisterGap);
    m_tap.setBounds(titleRow.removeFromRight(kTitleButtonWidth)
                        .withSizeKeepingCentre(kTitleButtonWidth, kButtonHeight));
    titleRow.removeFromRight(kRegisterGap);
    // The LFO division list sits beside Tap at its own width; the old 180 px program width
    // grew from the row's leftover, across Effect and Tap and around the standalone close.
    m_lfoDivision.setBounds(titleRow.removeFromRight(kLfoDivisionWidth)
                                .withSizeKeepingCentre(kLfoDivisionWidth, kButtonHeight));

    // What the row did not use, kept for a standalone window's own controls: it has no title
    // bar to hold a close, and the window is exactly this size, so the layout's leftover is
    // the only place one fits without taking height (6.2). The row leaves 20 px between Effect
    // and the LFO division list, the full width of the close.
    m_titleRowGap = titleRow;

    auto programRow = area.removeFromTop(kProgramRowHeight);
    m_programLabel.setBounds(programRow.removeFromLeft(kProgramLabelWidth));
    m_programChoice.setBounds(programRow.removeFromLeft(kProgramChoiceWidth));
    if (m_renaming)
    {
        m_programRename.setBounds(m_programChoice.getBounds());
    }
    m_importPreset.setBounds(programRow.removeFromRight(kButtonWidth)
                                 .withSizeKeepingCentre(kButtonWidth, kButtonHeight));
    programRow.removeFromRight(kRegisterGap);
    m_exportPreset.setBounds(programRow.removeFromRight(kButtonWidth)
                                 .withSizeKeepingCentre(kButtonWidth, kButtonHeight));
    programRow.removeFromRight(kRegisterGap);

    // The page selector takes the row's right end: five equal buttons, so which surface is up
    // is one glance and swapping is one press.
    auto selector = programRow.removeFromRight(
        static_cast<int>(m_pageButtons.size()) * kPageButtonWidth +
        static_cast<int>(m_pageButtons.size() - 1) * kRegisterGap);
    for (std::size_t i = 0; i < m_pageButtons.size(); ++i)
    {
        m_pageButtons[i].setBounds(selector.removeFromLeft(kPageButtonWidth)
                                       .withSizeKeepingCentre(kPageButtonWidth,
                                                              kButtonHeight));
        selector.removeFromLeft(kRegisterGap);
    }

    // The preset browser's strip (5.3): the name between two arrows, under the program row.
    // The row above is full at the window's width, and a preset belongs beside the program
    // list a player already reaches for.
    auto presetRow = area.removeFromTop(kProgramRowHeight);

    // A window narrower than the standing 620 - a 200% display, a host's smaller frame - has
    // less width than these controls take at their standing sizes. The row closes its gaps and
    // gives the buttons the width their words need, so every control stays inside the window
    // and no two controls meet; the name takes what is left.
    const bool tightRow = presetRow.getWidth() < kPresetRowWidth;
    const int rowGap = tightRow ? kTightRowGap : kRegisterGap;
    const int twoFilesWidth = tightRow ? kTwoFilesTightWidth : kTwoFilesWidth;
    const int editWidth = tightRow ? kEditTightWidth : kButtonWidth;

    m_presetPrevious.setBounds(presetRow.removeFromLeft(kPresetStepWidth)
                                   .withSizeKeepingCentre(kPresetStepWidth,
                                                          kButtonHeight));
    presetRow.removeFromLeft(rowGap);
    // The two edit buttons take the right end (5.4): undo is about what was just done, and
    // A/B about hearing it against what it replaced, so both belong beside the recall row.
    m_compareSlot.setBounds(presetRow.removeFromRight(editWidth)
                                .withSizeKeepingCentre(editWidth, kButtonHeight));
    presetRow.removeFromRight(rowGap);
    m_undo.setBounds(presetRow.removeFromRight(editWidth)
                         .withSizeKeepingCentre(editWidth, kButtonHeight));
    presetRow.removeFromRight(rowGap);
    // The two-file load sits beside the recall controls: it is a recall of two documents, so
    // it belongs on this row rather than with the panel edits on the title row.
    m_twoFilesPreset.setBounds(presetRow.removeFromRight(twoFilesWidth)
                                   .withSizeKeepingCentre(twoFilesWidth, kButtonHeight));
    presetRow.removeFromRight(rowGap);
    m_presetNext.setBounds(presetRow.removeFromRight(kPresetStepWidth)
                               .withSizeKeepingCentre(kPresetStepWidth,
                                                      kButtonHeight));
    presetRow.removeFromRight(rowGap);
    m_presetName.setBounds(
        presetRow.withSizeKeepingCentre(juce::jmax(0, presetRow.getWidth()), kButtonHeight));
    area.removeFromTop(kRowGap);

    // The morph row's right end holds six buttons, two cells wide and three tall: the glides
    // on top, the freezes under them and the previews at the bottom. Three button rows fit
    // the cell's height, so this costs width rather than height; the buttons take the wider
    // size because "Freeze A" and "Hear A" are wider than "A".
    auto morphRow = area.removeFromTop(kCellHeight);
    const int buttonColumn = 2 * kRegisterStoreWidth + kRegisterGap;
    auto buttons = morphRow.removeFromRight(buttonColumn);
    buttons =
        buttons.withSizeKeepingCentre(buttonColumn, 3 * kButtonHeight + 2 * kMorphButtonGap);
    auto glideRow = buttons.removeFromTop(kButtonHeight);
    buttons.removeFromTop(kMorphButtonGap);
    m_morphToA.setBounds(glideRow.removeFromLeft(kRegisterStoreWidth));
    glideRow.removeFromLeft(kRegisterGap);
    m_morphToB.setBounds(glideRow.removeFromLeft(kRegisterStoreWidth));
    auto freezeRow = buttons.removeFromTop(kButtonHeight);
    buttons.removeFromTop(kMorphButtonGap);
    m_freezeA.setBounds(freezeRow.removeFromLeft(kRegisterStoreWidth));
    freezeRow.removeFromLeft(kRegisterGap);
    m_freezeB.setBounds(freezeRow.removeFromLeft(kRegisterStoreWidth));
    m_hearA.setBounds(buttons.removeFromLeft(kRegisterStoreWidth));
    buttons.removeFromLeft(kRegisterGap);
    m_hearB.setBounds(buttons.removeFromLeft(kRegisterStoreWidth));

    // The family chooser sits beside the curve it refines, so one cell is a chooser rather
    // than a dial and the row keeps its height; the beat length sits beside the duration it
    // stands in for (2.3), so the two ways of saying how long a glide takes are one glance.
    const int morphWidth = morphRow.getWidth() / 5;
    placeControl(m_position, morphRow.removeFromLeft(morphWidth));
    placeControl(m_curve, morphRow.removeFromLeft(morphWidth));
    placeChoice(m_curveFamily, morphRow.removeFromLeft(morphWidth));
    placeControl(m_duration, morphRow.removeFromLeft(morphWidth));
    placeControl(m_durationBeats, morphRow);

    area.removeFromTop(kRowGap);

    // The morph lane (6.1) takes a strip of its own between the morph row and the panels: the
    // Modern page has no height to spare for it, and the drawing has to sit between the
    // controls that shape the move and the surfaces it changes.
    m_morphLane.setBounds(area.removeFromTop(kMorphLaneHeight));
    area.removeFromTop(kRowGap);

    // A page takes the two panels' place rather than growing the window: 48 routing cells need
    // a grid, and the Modern controls need more room than a strip had. Both pages are laid out
    // whether or not they are showing, so a page a check has not put up still has bounds (the
    // Modern labels' width check measures them with the panels up). Nothing here depends on
    // which page is up, so showPage() changes visibility and does not resize.
    // The keyboard's one line (K9) takes the 10 px at the working area's foot. The tallest
    // surface, the Modern page, ends its bottom row 2 px above that strip, so the line has its
    // daylight without taking 2 px from any page or gap.
    placeMatrixPage(area);
    placeModernPage(area);
    placeSequencerPage(area);
    placeLivePage(area);
    auto hintStrip =
        area.withHeight(kKeyHintHeight).withY(area.getBottom() - kKeyHintHeight);
    // The strip is placed by resized(), which can run before the constructor has made the
    // label: a window that is measured early would otherwise write through a null pointer.
    if (m_learnStatus != nullptr)
    {
        m_learnStatus->setBounds(hintStrip.removeFromRight(kLearnStatusWidth));
        // One slot, two lines (9.3): the recall's line draws where the learn line does, on
        // the strip every surface leaves, so a load on a page says its words and no page
        // loses height.
        m_programChanged.setBounds(m_learnStatus->getBounds());
    }
    m_keyHint.setBounds(hintStrip);

    // The bank's row (9.1) takes the working area's foot above the keyboard's line: the bank is
    // the 32 registers the panels name, so it belongs under them, and the panels' spare height
    // pays for the row. It goes when a page takes the panels' place, for the register row's
    // reason - the bank is what those registers are.
    auto bankRow = area.withTrimmedBottom(kKeyHintHeight + kRowGap)
                       .removeFromBottom(kButtonHeight);
    // The name leads the row: the presses act on the bank the name gives, and the list is the
    // folder's other names beside it.
    m_bankName.setBounds(bankRow.removeFromLeft(kBankNameWidth)
                             .withSizeKeepingCentre(kBankNameWidth, kButtonHeight));
    // The box takes its bounds when it opens, like the program rename's: a field that is not
    // being typed in is out of the window's way rather than a second rectangle over the name.
    bankRow.removeFromLeft(kRegisterGap);
    m_bankList.setBounds(bankRow.removeFromLeft(kBankListWidth)
                             .withSizeKeepingCentre(kBankListWidth, kButtonHeight));
    bankRow.removeFromLeft(kRegisterGap);
    m_bankSave.setBounds(bankRow.removeFromLeft(kBankButtonWidth)
                             .withSizeKeepingCentre(kBankButtonWidth, kButtonHeight));
    bankRow.removeFromLeft(kRegisterGap);
    m_bankLoad.setBounds(bankRow.removeFromLeft(kBankButtonWidth)
                             .withSizeKeepingCentre(kBankButtonWidth, kButtonHeight));
    bankRow.removeFromLeft(kRegisterGap);
    m_bankStatus.setBounds(bankRow);

    const int panelWidth = (area.getWidth() - kRowGap) / 2;
    m_panelA = area.removeFromLeft(panelWidth);
    area.removeFromLeft(kRowGap);
    m_panelB = area;

    // The panels' bed ends one row gap past their last row: the Modern page is the taller
    // surface (6.2), so the working area has room below the rows, and a rounded box drawn down
    // to it would read as a row that failed to draw. The gap keeps the last row's number off
    // the bed's edge, where the bed sat flush against it. The rows are placed from the panel's
    // top, so cutting the bed's height leaves them where they are; lastRow is the envelope
    // pair's row, and the routing and tap-division rows after it make the count three more.
    const int lastRow = static_cast<int>(kDestinationIndex / kColumns);
    const int bedHeight = kPanelHeading + kRegisterRowHeight + kRowGap +
                          (lastRow + 3) * kCellHeight + kRowGap;
    m_panelA = m_panelA.withHeight(juce::jmin(m_panelA.getHeight(), bedHeight));
    m_panelB = m_panelB.withHeight(juce::jmin(m_panelB.getHeight(), bedHeight));

    for (std::size_t side = 0; side < 2; ++side)
    {
        juce::Rectangle<int> panel = (side == 0) ? m_panelA : m_panelB;
        // The end's switch sits at its heading's right end: the heading names the end, and the
        // row is already there, so the panel gains the control without a row of its own. It is
        // part of this end's surface, so it goes when a page takes the panels' place - the
        // manual says so, and the master in the title row is the switch that stays.
        auto headingRow = panel.removeFromTop(kPanelHeading);
        juce::TextButton& mute = (side == 0) ? m_muteA : m_muteB;
        mute.setBounds(headingRow.removeFromRight(kRegisterStoreWidth)
                           .withSizeKeepingCentre(kRegisterStoreWidth, kPanelHeading - 2));
        m_panelHeadings[side].setBounds(headingRow);
        placeRegisterChoice(m_registerChoices[side],
                            panel.removeFromTop(kRegisterRowHeight));
        panel.removeFromTop(kRowGap);
        const int cellWidth = panel.getWidth() / kColumns;
        // The rotaries fill the rows above the envelope pair. The chooser below needs two
        // cells for "Cross Feedback", so it takes them and the amount takes the third.
        for (std::size_t i = 0; i < kDestinationIndex; ++i)
        {
            const int column = static_cast<int>(i % kColumns);
            const int row = static_cast<int>(i / kColumns);
            placeControl(m_programs[side * kProgramCount + i],
                         juce::Rectangle<int>(panel.getX() + column * cellWidth,
                                              panel.getY() + row * kCellHeight, cellWidth,
                                              kCellHeight));
        }

        auto envelopeRow = juce::Rectangle<int>(panel.getX(),
                                                panel.getY() + lastRow * kCellHeight,
                                                panel.getWidth(), kCellHeight);
        placeChoice(m_destinations[side], envelopeRow.removeFromLeft(2 * cellWidth));
        placeControl(m_programs[side * kProgramCount + kAmountIndex], envelopeRow);

        // The routing mode (4.4) takes the row under the envelope pair: a mode is a choice, so
        // it is a list rather than a dial. One cell holds "Ping-pong" in its 95 px box, and the
        // row's other two cells hold the trim and, from 6a, the end's diffusion. One row holds
        // all three, so the dial takes no height from the panels.
        auto routingRow = juce::Rectangle<int>(panel.getX(),
                                                panel.getY() + (lastRow + 1) * kCellHeight,
                                                panel.getWidth(), kCellHeight);
        placeChoice(m_routingModes[side], routingRow.removeFromLeft(cellWidth));
        // The end's trim (4.5) is a level, so it is a dial rather than a list.
        placeControl(m_programs[side * kProgramCount + kTrimIndex],
                     routingRow.removeFromLeft(cellWidth));
        // 6a's depth takes the last cell: a smear before the end's line, beside the trim.
        placeControl(m_programs[side * kProgramCount + kDiffusionIndex], routingRow);

        // The hand-picked tap division (9.2) takes the first cell of the row under the routing
        // mode: both of this end's echoes take the one division, and from 11a the row holds
        // three one-cell lists. Its words sit at the top of that row rather than the middle:
        // the panels' area ends a few pixels under it, and a centred box would take the bank's
        // row.
        auto divisionRow = juce::Rectangle<int>(panel.getX(),
                                                panel.getY() + (lastRow + 2) * kCellHeight,
                                                panel.getWidth(),
                                                kLabelHeight + kChoiceHeight + 2);
        placeChoice(m_tapDivisions[side], divisionRow.removeFromLeft(cellWidth));
        // 8a's shift stays beside the division, and 11a's loop colour takes the third cell.
        placeChoice(m_loopPitch[side], divisionRow.removeFromLeft(cellWidth));
        placeChoice(m_loopColour[side], divisionRow.removeFromLeft(cellWidth));
    }
}

void PluginEditor::buildPageSelector()
{
    // Not a radio group: turning the other members of a group off dispatches their clicks, and
    // each of those clicks would swap the page straight back. showPage sets every button's
    // state, so the buttons are exclusive by what was last shown rather than by JUCE's grouping.
    static constexpr const char* kNames[] = {"Classic", "Matrix", "Modern", "Seq", "Live"};
    static constexpr const char* kIds[] = {"classicPage", "matrixPage", "modernPage",
                                           "sequencerPage", "livePage"};
    static constexpr const char* kTitles[] = {"Classic panels", "Matrix page", "Modern page",
                                              "Sequencer page", "Live performance page"};
    static constexpr const char* kTooltips[] = {
        "The two ends' program controls and registers",
        "Edit the modulation matrix's routing",
        "Damping, tap, filter, reverb, pitch and the module sets",
        "Eight Position steps played at the tempo in force",
        "Large Position, Freeze, Mute, snapshots and four assignable knobs"};
    for (std::size_t i = 0; i < m_pageButtons.size(); ++i)
    {
        juce::TextButton& button = m_pageButtons[i];
        button.setButtonText(kNames[i]);
        button.setComponentID(kIds[i]);
        button.setTitle(kTitles[i]);
        button.setTooltip(kTooltips[i]);
        // A press on the page that is already up toggles it off, and off means the panels:
        // there is no state in which no page is up but the panels are hidden.
        button.setClickingTogglesState(true);
        button.onClick = [this, i] {
            const bool on = m_pageButtons[i].getToggleState();
            showPage(on ? static_cast<Page>(i) : Page::classic);
        };
        addAndMakeVisible(button);
    }

    showPage(Page::classic);
}

void PluginEditor::buildMatrixPage()
{
    m_matrixPage.setComponentID("matrixPageArea");
    addChildComponent(m_matrixPage);

    for (std::size_t side = 0; side < 2; ++side)
    {
        const char letter = side == 0 ? 'a' : 'b';

        juce::Label& heading = m_matrixHeadings[side];
        heading.setText(side == 0 ? "A - routing" : "B - routing",
                        juce::dontSendNotification);
        heading.setFont(juce::FontOptions(12.0f));
        heading.setJustificationType(juce::Justification::centredLeft);
        heading.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
        heading.setComponentID(side == 0 ? "matrixHeadingA" : "matrixHeadingB");
        m_matrixPage.addAndMakeVisible(heading);

        for (std::uint32_t source = 0; source < MorphFX::kMatrixSourceCount; ++source)
        {
            juce::Label& label = m_matrixLabels[matrixLabelIndex(side, source)];
            label.setText(matrixSourceName(source), juce::dontSendNotification);
            label.setFont(labelFont());
            label.setJustificationType(juce::Justification::centredRight);
            label.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
            m_matrixPage.addAndMakeVisible(label);
        }
        for (std::uint32_t destination = 1;
             destination <= MorphFX::kMatrixDestinationCount; ++destination)
        {
            juce::Label& label = m_matrixLabels[matrixLabelIndex(
                side, MorphFX::kMatrixSourceCount + destination - 1)];
            label.setText(PluginProcessor::envelopeDestinationName(
                              static_cast<int>(destination)),
                          juce::dontSendNotification);
            // Eight names across less than a panel's width: a tenth of the size and a lower
            // squeeze, because "Cross Feedback" is what has to fit.
            label.setFont(juce::FontOptions(10.0f));
            label.setJustificationType(juce::Justification::centred);
            label.setMinimumHorizontalScale(0.6f);
            label.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
            m_matrixPage.addAndMakeVisible(label);
        }

        for (std::uint32_t source = 0; source < MorphFX::kMatrixSourceCount; ++source)
        {
            for (std::uint32_t destination = 1;
                 destination <= MorphFX::kMatrixDestinationCount; ++destination)
            {
                const std::size_t at = matrixCellIndex(side, source, destination);
                PopupSafeSlider& cell = m_matrixCells[at];
                // A bar rather than a dial: a cell is 66 pixels wide, and the value is the
                // thing to read back, not a pointer's angle.
                cell.setSliderStyle(juce::Slider::LinearBar);
                // A cell is a control like a rotary, so it is a stop: without this the routing
                // page has no place for the keyboard and a page key could only reach its button
                // (K4). juce::Slider refuses focus in its own constructor.
                cell.setWantsKeyboardFocus(true);
                cell.setRange(-static_cast<double>(MorphFX::kMatrixWeightMax),
                              static_cast<double>(MorphFX::kMatrixWeightMax), 1.0);
                // The number inside the bar. A bar draws no text of its own, and JUCE gives a
                // bar's text box the whole control, so this is one read-only label as wide as
                // the cell rather than a box the layout has no room for.
                cell.setTextBoxStyle(juce::Slider::TextBoxLeft, true, 0, 0);
                cell.setValue(m_processor.getMatrixCell(letter, source, destination),
                              juce::dontSendNotification);
                cell.setComponentID(
                    juce::String("matrix") + (side == 0 ? 'A' : 'B') + "_" +
                    juce::String(static_cast<int>(source)) + "_" +
                    juce::String(static_cast<int>(destination)));
                // The title names the pair and the end, because both panels draw the same eight
                // pairs: without the end two cells would answer to one name (K7).
                cell.setTitle(matrixSourceName(source) + " to " +
                              PluginProcessor::envelopeDestinationName(
                                  static_cast<int>(destination)) +
                              (side == 0 ? " (A)" : " (B)"));
                // The description carries the value and the range, refreshed from the bar's own
                // change so a hand and a routing the processor pushes both keep it true.
                cell.setDescription(describeSlider(cell));
                cell.onValueChange = [this, letter, source, destination, at] {
                    m_processor.setMatrixCell(
                        letter, source, destination,
                        static_cast<int>(std::lround(m_matrixCells[at].getValue())));
                    m_matrixCells[at].setDescription(describeSlider(m_matrixCells[at]));
                };
                // A drag is one edit (5.4), as on a rotary: the routing as it stood is what
                // Undo puts back.
                cell.onDragStart = [this, letter] {
                    m_processor.beginUndoEdit(
                        "Routing " +
                        juce::String::charToString(static_cast<juce::juce_wchar>(letter))
                            .toUpperCase());
                };
                cell.onUndoUnused = [this, letter] {
                    m_processor.dropUndoEdit(
                        "Routing " +
                        juce::String::charToString(static_cast<juce::juce_wchar>(letter))
                            .toUpperCase());
                };
                m_matrixPage.addAndMakeVisible(cell);
            }
        }
    }

    m_matrixHint.setText("Each cell is a signed percent of its destination's span; 0 is no cell.",
                         juce::dontSendNotification);
    m_matrixHint.setFont(juce::FontOptions(10.0f));
    m_matrixHint.setJustificationType(juce::Justification::centredLeft);
    m_matrixHint.setColour(juce::Label::textColourId, kSecondaryText);
    m_matrixHint.setComponentID("matrixHint");
    m_matrixPage.addAndMakeVisible(m_matrixHint);

    // The panels are the editor's own members rather than a container, so the page hides them
    // by list. The envelope chooser's pair is included: it is a panel control too.
    // The name's box is not in the list: a page would make it visible at the window's corner,
    // where it has no bounds, and the program rename's box is left out for the same reason.
    // The recall's line is not in the list: it sits on the keyboard's strip, whose right end
    // every surface shows, so a load on a page still says its words (9.3).
    m_classicControls = {&m_panelHeadings[0], &m_panelHeadings[1], &m_muteA, &m_muteB,
                         &m_bankName,      &m_bankList,       &m_bankSave,
                         &m_bankLoad,      &m_bankStatus};
    for (std::size_t side = 0; side < 2; ++side)
    {
        m_classicControls.push_back(&m_registerChoices[side].label);
        m_classicControls.push_back(&m_registerChoices[side].box);
        m_classicControls.push_back(&m_registerChoices[side].store);
        m_classicControls.push_back(&m_destinations[side].label);
        m_classicControls.push_back(&m_destinations[side].box);
        m_classicControls.push_back(&m_routingModes[side].label);
        m_classicControls.push_back(&m_routingModes[side].box);
        m_classicControls.push_back(&m_tapDivisions[side].label);
        m_classicControls.push_back(&m_tapDivisions[side].box);
        m_classicControls.push_back(&m_loopPitch[side].label);
        m_classicControls.push_back(&m_loopPitch[side].box);
        m_classicControls.push_back(&m_loopColour[side].label);
        m_classicControls.push_back(&m_loopColour[side].box);
        for (std::size_t i = 0; i < kProgramCount; ++i)
        {
            // Those slots are the choosers, prepended above as m_destinations, the routing
            // mode, the tap division, the loop pitch and the loop colour.
            if (i == kDestinationIndex || i == kRoutingModeIndex || i == kTapDivisionIndex ||
                i == kLoopPitchIndex || i == kLoopColourIndex)
            {
                continue;
            }
            m_classicControls.push_back(&m_programs[side * kProgramCount + i].label);
            m_classicControls.push_back(&m_programs[side * kProgramCount + i].slider);
        }
    }
}

void PluginEditor::placeMatrixPage(juce::Rectangle<int> area)
{
    m_matrixPage.setBounds(area);
    auto page = m_matrixPage.getLocalBounds().reduced(8);

    constexpr int kHeadingHeight = 18;
    constexpr int kHeaderHeight = 30;
    constexpr int kRowHeight = 40;
    constexpr int kSourceLabelWidth = 68;
    const auto destinations = static_cast<int>(MorphFX::kMatrixDestinationCount);

    for (std::size_t side = 0; side < 2; ++side)
    {
        const int blockHeight = kHeadingHeight + kHeaderHeight +
                                static_cast<int>(MorphFX::kMatrixSourceCount) * kRowHeight;
        juce::Rectangle<int> block = page.removeFromTop(blockHeight);
        page.removeFromTop(kRowGap);

        m_matrixHeadings[side].setBounds(block.removeFromTop(kHeadingHeight));

        const int cellWidth = (block.getWidth() - kSourceLabelWidth) / destinations;

        auto header = block.removeFromTop(kHeaderHeight);
        header.removeFromLeft(kSourceLabelWidth);
        for (std::uint32_t destination = 1;
             destination <= MorphFX::kMatrixDestinationCount; ++destination)
        {
            // The last column takes the remainder, so rounding cannot leave a gap.
            const juce::Rectangle<int> cell =
                (static_cast<int>(destination) == destinations) ? header
                                                               : header.removeFromLeft(cellWidth);
            m_matrixLabels[matrixLabelIndex(side,
                                            MorphFX::kMatrixSourceCount + destination - 1)]
                .setBounds(cell.reduced(1, 3));
        }

        for (std::uint32_t source = 0; source < MorphFX::kMatrixSourceCount; ++source)
        {
            auto row = block.removeFromTop(kRowHeight);
            m_matrixLabels[matrixLabelIndex(side, source)].setBounds(
                row.removeFromLeft(kSourceLabelWidth).reduced(2, 0));
            for (std::uint32_t destination = 1;
                 destination <= MorphFX::kMatrixDestinationCount; ++destination)
            {
                const juce::Rectangle<int> cell =
                    (static_cast<int>(destination) == destinations)
                        ? row
                        : row.removeFromLeft(cellWidth);
                m_matrixCells[matrixCellIndex(side, source, destination)].setBounds(
                    cell.reduced(2, 5));
            }
        }
    }

    m_matrixHint.setBounds(page.removeFromTop(18));
}

void PluginEditor::placeModernPage(juce::Rectangle<int> area)
{
    m_modernPage.setBounds(area);
    auto page = m_modernPage.getLocalBounds().reduced(8);

    // The page's own heading, then one block per end. Six rotaries a row so the cells match the
    // width the strip had when the labels were measured against it, two rows of them per end
    // because a row of twelve is too narrow. The last row holds both ends' filter-type
    // choosers and the pair-wide duck: sharing the row the choosers used to take one each is
    // what keeps the module chooser inside the page.
    // The heading's row also holds the Scramble and Near presses: both buttons are 20 px
    // inside the 24 px the heading and its gap took, so the row and the page keep their heights.
    constexpr int kScrambleWidth = 76;
    constexpr int kNearWidth = 56;
    auto headerRow = page.removeFromTop(kButtonHeight);
    // Near is at the right end, Scramble beside it, so the reading order is the tab order.
    m_nearDraw.setBounds(headerRow.removeFromRight(kNearWidth)
                             .withSizeKeepingCentre(kNearWidth, kButtonHeight));
    headerRow.removeFromRight(kRegisterGap);
    m_scramble.setBounds(headerRow.removeFromRight(kScrambleWidth)
                             .withSizeKeepingCentre(kScrambleWidth, kButtonHeight));
    headerRow.removeFromRight(kRegisterGap);
    m_modernHeading.setBounds(headerRow);
    page.removeFromTop(kPanelHeading + kRowGap - kButtonHeight);

    constexpr int kModernPerRow = 6;
    constexpr int kModernRotaries = static_cast<int>(kModernRotaryCount);
    constexpr int kModernRows = (kModernRotaries + kModernPerRow - 1) / kModernPerRow;

    for (std::size_t side = 0; side < 2; ++side)
    {
        std::size_t rotary = 0;
        for (int row = 0; row < kModernRows; ++row)
        {
            auto modernRow = page.removeFromTop(kCellHeight);
            page.removeFromTop(kRowGap);
            const int inRow = std::min(kModernPerRow, kModernRotaries - row * kModernPerRow);
            const int modernWidth = modernRow.getWidth() / std::max(1, inRow);
            for (int i = 0; i < inRow; ++i)
            {
                // The last cell takes the remainder, so rounding cannot leave a gap.
                const juce::Rectangle<int> cell = (i + 1 == inRow)
                                                      ? modernRow
                                                      : modernRow.removeFromLeft(modernWidth);
                placeControl(m_modern[side * kModernRotaryCount + rotary], cell);
                ++rotary;
            }
        }

    }

    // The two ends share the filter types' row again, and the pair's two knobs take its right
    // end: one row where there were two is what pays for the duck, and the trim beside it
    // shares that row rather than adding one. Each list keeps half of what is left, because
    // placeChoice sizes the box to the cell it is given, and each knob gets a Modern cell's
    // width, the width every other rotary on the page has.
    auto lastRow = page.removeFromTop(kCellHeight);
    page.removeFromTop(kRowGap);
    // The pair's three knobs take the row's right end, a cell each (6.2, 7.1): the duck stays
    // where it was, the output trim beside it and the tone tilt beside that, so the row keeps
    // one line and the two lists keep the rest.
    const int pairCellWidth = lastRow.getWidth() / 6;
    const juce::Rectangle<int> duckCell = lastRow.removeFromRight(pairCellWidth);
    const juce::Rectangle<int> trimCell = lastRow.removeFromRight(pairCellWidth);
    const juce::Rectangle<int> tiltCell = lastRow.removeFromRight(pairCellWidth);
    const int typeWidth = lastRow.getWidth() / 2;
    placeChoice(m_filterTypes[0], lastRow.removeFromLeft(typeWidth));
    placeChoice(m_filterTypes[1], lastRow);
    placeControl(m_ducking, duckCell);
    placeControl(m_outputTrim, trimCell);
    placeControl(m_wetTilt, tiltCell);

    placeModuleChooser(page);
}

void PluginEditor::buildSequencerPage()
{
    m_sequencerPage = std::make_unique<SequencerPage>();
    SequencerPage& sequence = *m_sequencerPage;
    sequence.page.setComponentID("sequencerPageArea");
    addChildComponent(sequence.page);

    sequence.heading.setText("Sequencer - eight Position steps at the tempo in force",
                             juce::dontSendNotification);
    sequence.heading.setFont(juce::FontOptions(12.0f));
    sequence.heading.setJustificationType(juce::Justification::centredLeft);
    sequence.heading.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    sequence.heading.setComponentID("sequencerHeading");
    sequence.page.addAndMakeVisible(sequence.heading);

    // The switch is the parameter, not a copy of it: a host automating Sequencer On and this
    // button are the same decision, and the block reads the one the other wrote.
    const juce::String onId = PluginProcessor::parameterId(MorphFX::ParameterId::SequencerOn);
    sequence.on.setButtonText("Sequencer On");
    sequence.on.setComponentID(onId);
    sequence.on.setTooltip("Play the eight steps in order; Position follows them");
    sequence.onAttachment =
        std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
            m_processor.getValueTreeState(), onId, sequence.on);
    sequence.page.addAndMakeVisible(sequence.on);

    // The gesture's two switches (4.4) sit on this page rather than in the host's list alone:
    // a latch, like the freeze switches, because the hand that starts a capture then moves
    // Position. The button is the parameter, so a host's lane and this surface are one value.
    const auto setUpGesture = [this, &sequence](juce::TextButton& button,
                                                MorphFX::ParameterId parameter,
                                                const juce::String& tip) {
        const juce::String id = PluginProcessor::parameterId(parameter);
        button.setComponentID(id);
        button.setClickingTogglesState(true);
        button.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff2f6f4f));
        button.setTooltip(tip);
        sequence.page.addAndMakeVisible(button);
        return std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
            m_processor.getValueTreeState(), id, button);
    };
    sequence.recordAttachment = setUpGesture(
        sequence.record, MorphFX::ParameterId::GestureRecord,
        "Hold the moves of Position as a gesture; press again to end the capture");
    sequence.playAttachment = setUpGesture(
        sequence.play, MorphFX::ParameterId::GesturePlay,
        "Play the recorded gesture over the span the capture took");

    // The tempo source (M3) sits beside the sequencer controls whose tempo it chooses: a
    // session list bound through a ParameterAttachment, so the host's lane and this page are
    // one value and choosing a source does not push a pair edit onto the undo stack.
    const juce::String sourceId =
        PluginProcessor::parameterId(MorphFX::ParameterId::TempoSource);
    sequence.source.label.setText("Tempo Source", juce::dontSendNotification);
    sequence.source.label.setJustificationType(juce::Justification::centred);
    sequence.source.label.setFont(labelFont());
    sequence.source.label.setMinimumHorizontalScale(0.75f);
    sequence.source.label.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    sequence.source.label.setComponentID(sourceId + "Label");
    sequence.page.addAndMakeVisible(sequence.source.label);
    sequence.source.box.setComponentID(sourceId);
    sequence.source.box.setTitle("Tempo Source");
    sequence.source.box.setTooltip("The tempo in force comes from the host, MIDI clock or Tap");
    for (int i = 0; i < static_cast<int>(MorphFX::kTempoSourceCount); ++i)
    {
        sequence.source.box.addItem(
            MorphFX::tempoSourceName(static_cast<MorphFX::TempoSource>(i)), i + 1);
    }
    if (auto* const parameter =
            m_processor.getValueTreeState().getParameter(sourceId))
    {
        sequence.source.attachment = std::make_unique<juce::ParameterAttachment>(
            *parameter, [&box = sequence.source.box](float value) {
                box.setSelectedItemIndex(static_cast<int>(std::lround(value)),
                                         juce::dontSendNotification);
                nameList(box);
            });
        sequence.source.attachment->sendInitialUpdate();
    }
    sequence.source.box.onChange = [this, &box = sequence.source.box] {
        const int index = box.getSelectedItemIndex();
        if (index >= 0 && m_sequencerPage != nullptr &&
            m_sequencerPage->source.attachment != nullptr)
        {
            m_sequencerPage->source.attachment->setValueAsCompleteGesture(
                static_cast<float>(index));
        }
        nameList(box);
    };
    sequence.page.addAndMakeVisible(sequence.source.box);

    // The four stored pairs (3.4) take a row under the hint: four ideas kept beside the
    // performance switches. A press stores the pair in an empty slot and recalls it after
    // that; a right press stores over the slot, the same second gesture a right press uses to
    // teach a CC. The light is the slot, not a press, so the window never shows a pair that is
    // not there.
    sequence.snapshotsLabel.setText("Snapshots", juce::dontSendNotification);
    sequence.snapshotsLabel.setFont(juce::FontOptions(10.0f));
    sequence.snapshotsLabel.setJustificationType(juce::Justification::centredLeft);
    sequence.snapshotsLabel.setColour(juce::Label::textColourId, kSecondaryText);
    sequence.snapshotsLabel.setComponentID("snapshotsLabel");
    sequence.page.addAndMakeVisible(sequence.snapshotsLabel);
    for (std::size_t i = 0; i < sequence.snapshots.size(); ++i)
    {
        juce::TextButton& slot = sequence.snapshots[i];
        const juce::String letter = juce::String::charToString(
            static_cast<juce::juce_wchar>('A' + static_cast<int>(i)));
        slot.setButtonText(letter);
        slot.setComponentID("snapshot" + letter);
        slot.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff3a3a55));
        slot.setTooltip("Snapshot " + letter +
                        ": press to store this pair, press again to recall it; a right press "
                        "stores over it");
        slot.onClick = [this, i] { pressSnapshot(static_cast<int>(i)); };
        sequence.page.addAndMakeVisible(slot);
    }

    // A step length is a list of note values, not a continuous control: a step should land
    // on a division. The parameter still counts beats, so the box is bound through a
    // ParameterAttachment that maps a value to the nearest choice; a ComboBoxAttachment would
    // write the item id, which is a list position rather than a length. The sequencer's step
    // and the echo gate's share this binding.
    const auto bindDivisionChoice = [this, &sequence](DivisionChoice& choice,
                                                      MorphFX::ParameterId id,
                                                      const juce::String& tooltip) {
        const juce::String parameterId = PluginProcessor::parameterId(id);
        choice.label.setText("Step Division", juce::dontSendNotification);
        choice.label.setJustificationType(juce::Justification::centred);
        choice.label.setFont(labelFont());
        choice.label.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
        choice.label.setComponentID(parameterId + "Label");
        sequence.page.addAndMakeVisible(choice.label);

        for (int i = 0; i < MorphFX::kSequencerDivisionCount; ++i)
        {
            choice.box.addItem(MorphFX::kSequencerDivisions[i].name, i + 1);
        }
        choice.box.setComponentID(parameterId);
        choice.box.setTooltip(tooltip);
        // What a screen reader says (K7): the label's words as the title, and the division
        // the list is on as the description. The label is the only place the words are
        // written, so a rename cannot leave the title behind, and the description comes from
        // the attachment below, which runs on sendInitialUpdate; the naming pass covers a
        // missing parameter.
        choice.box.setTitle(choice.label.getText());
        sequence.page.addAndMakeVisible(choice.box);

        if (auto* const parameter = m_processor.getValueTreeState().getParameter(parameterId))
        {
            choice.attachment = std::make_unique<juce::ParameterAttachment>(
                *parameter, [&choice](float beats) {
                    choice.box.setSelectedId(
                        MorphFX::nearestSequencerDivision(beats) + 1,
                        juce::dontSendNotification);
                    nameList(choice.box);
                });
            choice.attachment->sendInitialUpdate();
        }
        choice.box.onChange = [&choice] {
            const int index = choice.box.getSelectedItemIndex();
            if (index >= 0 && choice.attachment != nullptr)
            {
                choice.attachment->setValueAsCompleteGesture(
                    MorphFX::kSequencerDivisions[index].beats);
            }
            nameList(choice.box);
        };
    };
    bindDivisionChoice(sequence.length, MorphFX::ParameterId::SequencerLengthBeats,
                       "How long a step holds: a note value at the tempo in force");

    for (std::size_t i = 0; i < PluginProcessor::kSequencerStepCount; ++i)
    {
        const auto id = static_cast<MorphFX::ParameterId>(
            static_cast<std::uint32_t>(MorphFX::ParameterId::SequencerStep1) +
            static_cast<std::uint32_t>(i));
        prepareControl(sequence.steps[i], PluginProcessor::parameterId(id),
                       PluginProcessor::parameterLabel(id));
        sequence.page.addAndMakeVisible(sequence.steps[i].label);
        sequence.page.addAndMakeVisible(sequence.steps[i].slider);
    }

    // 12.2's drift autopilot: two dials under the steps, bound to the pair controls that move
    // Position in the controller, so the line the page hint names can be heard breathing.
    prepareControl(sequence.driftDepth,
                   PluginProcessor::parameterId(MorphFX::ParameterId::DriftDepth),
                   PluginProcessor::parameterLabel(MorphFX::ParameterId::DriftDepth));
    sequence.page.addAndMakeVisible(sequence.driftDepth.label);
    sequence.page.addAndMakeVisible(sequence.driftDepth.slider);
    prepareControl(sequence.driftSpeed,
                   PluginProcessor::parameterId(MorphFX::ParameterId::DriftSpeed),
                   PluginProcessor::parameterLabel(MorphFX::ParameterId::DriftSpeed));
    sequence.page.addAndMakeVisible(sequence.driftSpeed.label);
    sequence.page.addAndMakeVisible(sequence.driftSpeed.slider);
    prepareControl(sequence.echoSwing,
                   PluginProcessor::parameterId(MorphFX::ParameterId::EchoSwing),
                   PluginProcessor::parameterLabel(MorphFX::ParameterId::EchoSwing));
    sequence.page.addAndMakeVisible(sequence.echoSwing.label);
    sequence.page.addAndMakeVisible(sequence.echoSwing.slider);

    // 14.1's tape stop shares the drift row at the right: a press writes 1 while held and 0
    // on release, so the pedal-like gesture is one parameter a host can automate too.
    const juce::String tapeStopId =
        PluginProcessor::parameterId(MorphFX::ParameterId::TapeStop);
    sequence.tapeStop.setComponentID(tapeStopId);
    sequence.tapeStop.setTitle("Tape Stop");
    sequence.tapeStop.setTooltip("Hold to slow the echoes to a stop; release to spin them back up");
    sequence.page.addAndMakeVisible(sequence.tapeStop);
    if (auto* const parameter = m_processor.getValueTreeState().getParameter(tapeStopId))
    {
        sequence.tapeStopAttachment = std::make_unique<juce::ParameterAttachment>(
            *parameter, [&button = sequence.tapeStop](float value) {
                button.setToggleState(value >= 0.5f, juce::dontSendNotification);
            });
        sequence.tapeStopAttachment->sendInitialUpdate();
        sequence.tapeStop.onHeld = [&attachment = sequence.tapeStopAttachment](bool held) {
            attachment->setValueAsCompleteGesture(held ? 1.0f : 0.0f);
        };
    }

    sequence.hint.setText("One step per division, looping; Tempo Source picks the host, clock "
                          "or tap, and the pattern follows the host's position.",
                          juce::dontSendNotification);
    sequence.hint.setFont(juce::FontOptions(10.0f));
    sequence.hint.setJustificationType(juce::Justification::centredLeft);
    sequence.hint.setMinimumHorizontalScale(0.7f);
    sequence.hint.setColour(juce::Label::textColourId, kSecondaryText);
    sequence.hint.setComponentID("sequencerHint");
    sequence.page.addAndMakeVisible(sequence.hint);

    // The echo rhythm gate (16.1) sits under the drift row, on the same page as the tempo it
    // follows. Its heading says what the eight on/off steps do, and the On switch, division
    // and steps are the same host parameters a project and a preset carry.
    sequence.gateHeading.setText(
        "Echo Gate - eight on/off steps gate the wet return at the tempo in force",
        juce::dontSendNotification);
    sequence.gateHeading.setFont(juce::FontOptions(12.0f));
    sequence.gateHeading.setJustificationType(juce::Justification::centredLeft);
    sequence.gateHeading.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    sequence.gateHeading.setComponentID("echoGateHeading");
    sequence.page.addAndMakeVisible(sequence.gateHeading);

    const juce::String gateOnId =
        PluginProcessor::parameterId(MorphFX::ParameterId::EchoGateOn);
    sequence.gateOn.setButtonText("Echo Gate On");
    sequence.gateOn.setComponentID(gateOnId);
    sequence.gateOn.setTooltip("Run the eight-step gate over the wet return at the tempo in force");
    sequence.gateOnAttachment =
        std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
            m_processor.getValueTreeState(), gateOnId, sequence.gateOn);
    sequence.page.addAndMakeVisible(sequence.gateOn);

    bindDivisionChoice(sequence.gateLength, MorphFX::ParameterId::EchoGateLengthBeats,
                       "How long a gate step holds: a note value at the tempo in force");

    sequence.gateHint.setText("On leaves the wet open; off mutes it for that step.",
                              juce::dontSendNotification);
    sequence.gateHint.setFont(juce::FontOptions(10.0f));
    sequence.gateHint.setJustificationType(juce::Justification::centredLeft);
    sequence.gateHint.setMinimumHorizontalScale(0.7f);
    sequence.gateHint.setColour(juce::Label::textColourId, kSecondaryText);
    sequence.gateHint.setComponentID("echoGateHint");
    sequence.page.addAndMakeVisible(sequence.gateHint);

    for (std::size_t i = 0; i < PluginProcessor::kEchoGateStepCount; ++i)
    {
        const auto id = static_cast<MorphFX::ParameterId>(
            static_cast<std::uint32_t>(MorphFX::ParameterId::EchoGateStep1) +
            static_cast<std::uint32_t>(i));
        juce::ToggleButton& step = sequence.gateSteps[i];
        step.setButtonText("Step " + juce::String(static_cast<int>(i) + 1));
        step.setComponentID(PluginProcessor::parameterId(id));
        step.setTooltip("Gate Step " + juce::String(static_cast<int>(i) + 1) +
                        ": On leaves the wet return open, Off mutes it");
        sequence.gateStepAttachments[i] =
            std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
                m_processor.getValueTreeState(), PluginProcessor::parameterId(id), step);
        sequence.page.addAndMakeVisible(step);
    }

    // 17.1's reverse echo block sits under the gate: a heading, a hint and one dial for each
    // physical echo path, bound to the pair controls a host automates and a project saves.
    sequence.reverseHeading.setText(
        "Reverse Echo - each echo path blends forward at 0 into backward at 1",
        juce::dontSendNotification);
    sequence.reverseHeading.setFont(juce::FontOptions(12.0f));
    sequence.reverseHeading.setJustificationType(juce::Justification::centredLeft);
    sequence.reverseHeading.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    sequence.reverseHeading.setComponentID("reverseEchoHeading");
    sequence.page.addAndMakeVisible(sequence.reverseHeading);

    prepareControl(sequence.reverseA,
                   PluginProcessor::parameterId(MorphFX::ParameterId::ReverseA),
                   PluginProcessor::parameterLabel(MorphFX::ParameterId::ReverseA));
    sequence.page.addAndMakeVisible(sequence.reverseA.label);
    sequence.page.addAndMakeVisible(sequence.reverseA.slider);
    prepareControl(sequence.reverseB,
                   PluginProcessor::parameterId(MorphFX::ParameterId::ReverseB),
                   PluginProcessor::parameterLabel(MorphFX::ParameterId::ReverseB));
    sequence.page.addAndMakeVisible(sequence.reverseB.label);
    sequence.page.addAndMakeVisible(sequence.reverseB.slider);

    sequence.reverseHint.setText(
        "0 forward, 1 backward, up to 1000 ms delay; a morph blends the two ends.",
        juce::dontSendNotification);
    sequence.reverseHint.setFont(juce::FontOptions(10.0f));
    sequence.reverseHint.setJustificationType(juce::Justification::centredLeft);
    sequence.reverseHint.setMinimumHorizontalScale(0.7f);
    sequence.reverseHint.setColour(juce::Label::textColourId, kSecondaryText);
    sequence.reverseHint.setComponentID("reverseEchoHint");
    sequence.page.addAndMakeVisible(sequence.reverseHint);
}

void PluginEditor::placeSequencerPage(juce::Rectangle<int> area)
{
    SequencerPage& sequence = *m_sequencerPage;
    sequence.page.setBounds(area);
    auto page = sequence.page.getLocalBounds().reduced(8);

    sequence.heading.setBounds(page.removeFromTop(kPanelHeading));
    page.removeFromTop(kRowGap);

    auto controls = page.removeFromTop(kCellHeight);
    auto lengthCell = controls.removeFromLeft(120);
    sequence.length.label.setBounds(lengthCell.removeFromTop(kLabelHeight));
    sequence.length.box.setBounds(
        lengthCell.withSizeKeepingCentre(lengthCell.getWidth() - kChoiceInset, kChoiceHeight));
    controls.removeFromLeft(kRowGap);
    sequence.on.setBounds(controls.removeFromLeft(120).withSizeKeepingCentre(120, 24));
    controls.removeFromLeft(kRowGap);
    sequence.record.setBounds(
        controls.removeFromLeft(118).withSizeKeepingCentre(118, 24));
    controls.removeFromLeft(kRowGap);
    sequence.play.setBounds(
        controls.removeFromLeft(104).withSizeKeepingCentre(104, 24));
    controls.removeFromLeft(kRowGap);
    placeChoice(sequence.source, controls.removeFromLeft(102));

    // The hint takes a line of its own under the switches: the row above now carries four
    // controls, and the words are read whole rather than squeezed into what is left.
    page.removeFromTop(kRowGap);
    sequence.hint.setBounds(page.removeFromTop(kLabelHeight));

    // The four stored pairs (3.4) sit under the hint, so they cost a line of the page's spare
    // height rather than the switches' width, and a narrow host frame cannot squeeze them.
    page.removeFromTop(kRowGap);
    auto snapshotRow = page.removeFromTop(kButtonHeight);
    sequence.snapshotsLabel.setBounds(snapshotRow.removeFromLeft(kSnapshotsLabelWidth));
    for (std::size_t i = 0; i < sequence.snapshots.size(); ++i)
    {
        sequence.snapshots[i].setBounds(
            snapshotRow.removeFromLeft(kSnapshotSlotWidth)
                .withSizeKeepingCentre(kSnapshotSlotWidth, kButtonHeight));
        snapshotRow.removeFromLeft(kRegisterGap);
    }

    page.removeFromTop(kRowGap);
    auto steps = page.removeFromTop(kCellHeight);
    const int cellWidth =
        steps.getWidth() / static_cast<int>(PluginProcessor::kSequencerStepCount);
    for (std::size_t i = 0; i < PluginProcessor::kSequencerStepCount; ++i)
    {
        // The last step takes the remainder, so rounding cannot leave a gap.
        const juce::Rectangle<int> cell =
            (i + 1 == PluginProcessor::kSequencerStepCount) ? steps
                                                            : steps.removeFromLeft(cellWidth);
        placeControl(sequence.steps[i], cell);
    }

    // 12.2's drift dials and 13.1's echo swing share a row under the steps, a Modern cell's
    // width each, so the page keeps its height and all three labels fit.
    page.removeFromTop(kRowGap);
    auto driftRow = page.removeFromTop(kCellHeight);
    const int driftWidth = driftRow.getWidth() / 6;
    placeControl(sequence.driftDepth, driftRow.removeFromLeft(driftWidth));
    placeControl(sequence.driftSpeed, driftRow.removeFromLeft(driftWidth));
    placeControl(sequence.echoSwing, driftRow.removeFromLeft(driftWidth));
    // 14.1's tape stop sits at the right end of the same row, clear of Echo Swing, so the
    // gesture has a place beside the timing controls and the page adds no row.
    const juce::Rectangle<int> tapeCell = driftRow.removeFromRight(driftWidth);
    sequence.tapeStop.setBounds(
        tapeCell.reduced(kTextPadding, 0)
            .withSizeKeepingCentre(tapeCell.getWidth() - 2 * kTextPadding, 24));

    // 16.1's echo gate takes a block of its own under the drift row: the heading, then its
    // switch, division and hint, then the eight step toggles across one line. The Sequencer
    // page has spare height below the drift row, so the 620x768 window does not grow.
    page.removeFromTop(kRowGap);
    sequence.gateHeading.setBounds(page.removeFromTop(kPanelHeading));
    page.removeFromTop(kRowGap);
    auto gateControls = page.removeFromTop(kCellHeight);
    auto gateLengthCell = gateControls.removeFromLeft(120);
    sequence.gateLength.label.setBounds(gateLengthCell.removeFromTop(kLabelHeight));
    sequence.gateLength.box.setBounds(
        gateLengthCell.withSizeKeepingCentre(gateLengthCell.getWidth() - kChoiceInset,
                                             kChoiceHeight));
    gateControls.removeFromLeft(kRowGap);
    sequence.gateOn.setBounds(gateControls.removeFromLeft(130).withSizeKeepingCentre(130, 24));
    gateControls.removeFromLeft(kRowGap);
    sequence.gateHint.setBounds(
        gateControls.withSizeKeepingCentre(gateControls.getWidth(), kButtonHeight));
    page.removeFromTop(kRowGap);
    auto gateStepsRow = page.removeFromTop(24);
    const int gateWidth =
        gateStepsRow.getWidth() / static_cast<int>(PluginProcessor::kEchoGateStepCount);
    for (std::size_t i = 0; i < PluginProcessor::kEchoGateStepCount; ++i)
    {
        const juce::Rectangle<int> cell =
            (i + 1 == PluginProcessor::kEchoGateStepCount)
                ? gateStepsRow
                : gateStepsRow.removeFromLeft(gateWidth);
        sequence.gateSteps[i].setBounds(cell);
    }

    // 17.1's reverse echo block sits under the gate's steps: the heading, then the two dials
    // on the left with the hint beside them. The Sequencer page has the spare height below the
    // gate, so the 620x768 window does not grow.
    page.removeFromTop(kRowGap);
    sequence.reverseHeading.setBounds(page.removeFromTop(kPanelHeading));
    page.removeFromTop(kRowGap);
    auto reverseRow = page.removeFromTop(kCellHeight);
    const int reverseDialWidth = reverseRow.getWidth() / 5;
    placeControl(sequence.reverseA, reverseRow.removeFromLeft(reverseDialWidth));
    placeControl(sequence.reverseB, reverseRow.removeFromLeft(reverseDialWidth));
    reverseRow.removeFromLeft(kRowGap);
    sequence.reverseHint.setBounds(
        reverseRow.withSizeKeepingCentre(reverseRow.getWidth(), kButtonHeight));
}

void PluginEditor::buildLivePage()
{
    m_livePage = std::make_unique<LivePage>();
    LivePage& live = *m_livePage;
    live.page.setComponentID("livePageArea");
    addChildComponent(live.page);

    live.heading.setText(
        "Live - large Position, Freeze, Mute, snapshots and four assignable knobs",
        juce::dontSendNotification);
    live.heading.setFont(juce::FontOptions(12.0f));
    live.heading.setJustificationType(juce::Justification::centredLeft);
    live.heading.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    live.heading.setComponentID("liveHeading");
    live.page.addAndMakeVisible(live.heading);

    // The large Position control is the same host parameter as the morph row's dial, so a hand
    // on either moves the sound and the lane together. It takes its own id so a check can find
    // it without the top-row control answering the same name.
    prepareControl(live.position,
                   PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition),
                   "Position");
    live.position.label.setComponentID("livePositionLabel");
    live.position.label.setFont(juce::FontOptions(14.0f));
    live.position.slider.setComponentID("livePosition");
    live.position.slider.setTitle("Live Position");
    live.page.addAndMakeVisible(live.position.label);
    live.page.addAndMakeVisible(live.position.slider);

    const auto setUpLiveSwitch = [this, &live](HoldSwitch& button, const char* id,
                                               const juce::String& tip,
                                               juce::Colour onColour) {
        button.setComponentID(id);
        button.setColour(juce::TextButton::buttonOnColourId, onColour);
        button.setTooltip(tip);
        live.page.addAndMakeVisible(button);
    };
    setUpLiveSwitch(live.freezeA, "liveFreezeA",
                    "Hold end A's echo loop; end B keeps running", juce::Colour(0xff2f6f4f));
    setUpLiveSwitch(live.freezeB, "liveFreezeB",
                    "Hold end B's echo loop; end A keeps running", juce::Colour(0xff2f6f4f));
    setUpLiveSwitch(live.muteA, "liveMuteA",
                    "Turn end A's return off; end B keeps playing", juce::Colour(0xff6f2f2f));
    setUpLiveSwitch(live.muteB, "liveMuteB",
                    "Turn end B's return off; end A keeps playing", juce::Colour(0xff6f2f2f));
    live.freezeAttachmentA =
        std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
            m_processor.getValueTreeState(),
            PluginProcessor::parameterId(MorphFX::ParameterId::FreezeA), live.freezeA);
    live.freezeAttachmentB =
        std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
            m_processor.getValueTreeState(),
            PluginProcessor::parameterId(MorphFX::ParameterId::FreezeB), live.freezeB);
    live.muteAttachmentA =
        std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
            m_processor.getValueTreeState(),
            PluginProcessor::parameterId(MorphFX::ParameterId::MuteA), live.muteA);
    live.muteAttachmentB =
        std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
            m_processor.getValueTreeState(),
            PluginProcessor::parameterId(MorphFX::ParameterId::MuteB), live.muteB);

    const auto setUpLiveLabel = [&live](juce::Label& label, const char* text,
                                        const char* id) {
        label.setText(text, juce::dontSendNotification);
        label.setFont(juce::FontOptions(12.0f));
        label.setJustificationType(juce::Justification::centredLeft);
        label.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
        label.setComponentID(id);
        live.page.addAndMakeVisible(label);
    };
    setUpLiveLabel(live.freezeLabel, "Freeze", "liveFreezeLabel");
    setUpLiveLabel(live.muteLabel, "Mute", "liveMuteLabel");
    setUpLiveLabel(live.snapshotsLabel, "Snapshots", "liveSnapshotsLabel");

    // The Live page's snapshots are the same four stored pairs as the Sequencer page's, so a
    // press on either page stores or recalls the same slot and both light together.
    for (std::size_t i = 0; i < live.snapshots.size(); ++i)
    {
        juce::TextButton& slot = live.snapshots[i];
        const juce::String letter = juce::String::charToString(
            static_cast<juce::juce_wchar>('A' + static_cast<int>(i)));
        slot.setButtonText(letter);
        slot.setComponentID("liveSnapshot" + letter);
        slot.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff3a3a55));
        slot.setTooltip("Snapshot " + letter +
                        ": press to store this pair, press again to recall it; a right press "
                        "stores over it");
        slot.onClick = [this, i] { pressSnapshot(static_cast<int>(i)); };
        live.page.addAndMakeVisible(slot);
    }

    live.knobsHeading.setText("Assignable knobs - pick a host parameter for each knob",
                              juce::dontSendNotification);
    live.knobsHeading.setFont(juce::FontOptions(12.0f));
    live.knobsHeading.setJustificationType(juce::Justification::centredLeft);
    live.knobsHeading.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    live.knobsHeading.setComponentID("liveKnobsHeading");
    live.page.addAndMakeVisible(live.knobsHeading);

    // The curated target list comes from the processor, so the editor, the setter and the
    // state reader share one rule. Item 0 is None; the rest are the continuous host targets.
    live.targetIds.push_back({});
    for (const juce::String& id : PluginProcessor::liveKnobTargets())
    {
        live.targetIds.push_back(id);
    }

    for (std::size_t slot = 0; slot < live.knobs.size(); ++slot)
    {
        LivePage::AssignableKnob& knob = live.knobs[slot];
        const juce::String number = juce::String(static_cast<int>(slot) + 1);
        knob.caption.setText("Knob " + number, juce::dontSendNotification);
        knob.caption.setJustificationType(juce::Justification::centredLeft);
        knob.caption.setFont(juce::FontOptions(11.0f));
        knob.caption.setColour(juce::Label::textColourId, kSecondaryText);
        knob.caption.setComponentID("liveKnob" + number + "Caption");
        live.page.addAndMakeVisible(knob.caption);

        knob.target.setComponentID("liveKnob" + number + "Target");
        knob.target.setTitle("Knob " + number + " target");
        knob.target.setTooltip("Choose the host parameter Knob " + number + " moves");
        knob.target.addItem("None", 1);
        for (std::size_t i = 1; i < live.targetIds.size(); ++i)
        {
            auto* const parameter =
                m_processor.getValueTreeState().getParameter(live.targetIds[i]);
            knob.target.addItem(parameter != nullptr ? parameter->getName(48)
                                                     : live.targetIds[i],
                                static_cast<int>(i) + 1);
        }
        knob.target.setSelectedItemIndex(0, juce::dontSendNotification);
        knob.target.onChange = [this, slot] {
            if (m_livePage == nullptr)
            {
                return;
            }
            LivePage& lp = *m_livePage;
            LivePage::AssignableKnob& target = lp.knobs[slot];
            const int index = target.target.getSelectedItemIndex();
            const juce::String id = index > 0 &&
                                            index < static_cast<int>(lp.targetIds.size())
                                        ? lp.targetIds[static_cast<std::size_t>(index)]
                                        : juce::String();
            m_processor.setLiveKnobTarget(static_cast<int>(slot), id);
            assignLiveKnob(
                slot, m_processor.liveKnobTarget(static_cast<int>(slot)));
            nameList(target.target);
        };
        nameList(knob.target);
        live.page.addAndMakeVisible(knob.target);

        knob.label.setJustificationType(juce::Justification::centred);
        knob.label.setFont(juce::FontOptions(10.0f));
        knob.label.setMinimumHorizontalScale(0.7f);
        knob.label.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
        knob.label.setComponentID("liveKnob" + number + "Label");
        live.page.addAndMakeVisible(knob.label);

        knob.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        knob.slider.setLookAndFeel(&rotaryLookAndFeel());
        knob.slider.setComponentID("liveKnob" + number);
        knob.slider.setWantsKeyboardFocus(true);
        knob.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 44, kTextBoxHeight);
        knob.slider.onDragStart = [this, slot] {
            if (m_livePage == nullptr)
            {
                return;
            }
            const juce::String id = m_livePage->knobs[slot].targetId;
            if (id.isNotEmpty())
            {
                m_processor.beginUndoEdit(controlNameFor(id));
            }
        };
        knob.slider.onValueChange = [this, slot] {
            if (m_livePage == nullptr)
            {
                return;
            }
            juce::Slider& control = m_livePage->knobs[slot].slider;
            control.setDescription(describeSlider(control));
        };
        live.page.addAndMakeVisible(knob.slider);
        assignLiveKnob(slot, {});
    }

    // A project opened with targets already stored binds them before the first tick.
    refreshLiveKnobs();
    refreshSnapshotButtons();
}

void PluginEditor::placeLivePage(juce::Rectangle<int> area)
{
    if (m_livePage == nullptr)
    {
        return;
    }
    LivePage& live = *m_livePage;
    live.page.setBounds(area);
    // Leave the bottom 4 px empty: the key hint line sits 2 px below the page area's bottom
    // edge, so a grid that filled the page would put its last row into that line.
    auto page = live.page.getLocalBounds().reduced(8);
    page.removeFromBottom(4);

    live.heading.setBounds(page.removeFromTop(kPanelHeading));
    page.removeFromTop(kRowGap);

    // The performance block: Position takes a large square on the left; the right stacks two
    // wide switch rows and one row of four snapshot buttons. The buttons are taller than the
    // other pages' small buttons because this page is the one played with the hands.
    constexpr int kLiveButtonHeight = 36;
    constexpr int kLiveRowGap = 12;
    auto performance = page.removeFromTop(190);
    auto positionCell = performance.removeFromLeft(206);
    live.position.label.setBounds(positionCell.removeFromTop(18));
    live.position.slider.setBounds(positionCell);
    performance.removeFromLeft(kRowGap);
    auto switches = performance.withSizeKeepingCentre(
        performance.getWidth(), 3 * kLiveButtonHeight + 2 * kLiveRowGap);
    const auto placeSwitchPair = [](juce::Rectangle<int>& row, juce::Label& label,
                                    juce::TextButton& first, juce::TextButton& second) {
        label.setBounds(row.removeFromLeft(76));
        const int buttonWidth = (row.getWidth() - kRegisterGap) / 2;
        first.setBounds(row.removeFromLeft(buttonWidth));
        row.removeFromLeft(kRegisterGap);
        second.setBounds(row);
    };
    auto freezeRow = switches.removeFromTop(kLiveButtonHeight);
    placeSwitchPair(freezeRow, live.freezeLabel, live.freezeA, live.freezeB);
    switches.removeFromTop(kLiveRowGap);
    auto muteRow = switches.removeFromTop(kLiveButtonHeight);
    placeSwitchPair(muteRow, live.muteLabel, live.muteA, live.muteB);
    switches.removeFromTop(kLiveRowGap);
    auto snapshotRow = switches.removeFromTop(kLiveButtonHeight);
    live.snapshotsLabel.setBounds(snapshotRow.removeFromLeft(76));
    for (std::size_t i = 0; i < live.snapshots.size(); ++i)
    {
        const bool last = i + 1 == live.snapshots.size();
        const int slotWidth =
            (snapshotRow.getWidth() - 3 * kRegisterGap) /
            static_cast<int>(live.snapshots.size());
        const juce::Rectangle<int> cell = last ? snapshotRow
                                               : snapshotRow.removeFromLeft(slotWidth);
        live.snapshots[i].setBounds(cell);
        if (!last)
        {
            snapshotRow.removeFromLeft(kRegisterGap);
        }
    }

    page.removeFromTop(kRowGap);
    live.knobsHeading.setBounds(page.removeFromTop(kPanelHeading));
    page.removeFromTop(kRowGap);
    const int rowHeight = (page.getHeight() - kRowGap) / 2;
    for (std::size_t row = 0; row < 2; ++row)
    {
        auto gridRow = page.removeFromTop(rowHeight);
        if (row == 0)
        {
            page.removeFromTop(kRowGap);
        }
        const int cellWidth = (gridRow.getWidth() - kRowGap) / 2;
        for (std::size_t column = 0; column < 2; ++column)
        {
            const std::size_t slot = row * 2 + column;
            auto cell = column == 0 ? gridRow.removeFromLeft(cellWidth) : gridRow;
            LivePage::AssignableKnob& knob = live.knobs[slot];
            auto top = cell.removeFromTop(26);
            knob.caption.setBounds(top.removeFromLeft(50));
            knob.target.setBounds(top.withSizeKeepingCentre(top.getWidth(), 24));
            cell.removeFromTop(2);
            knob.label.setBounds(cell.removeFromTop(kLabelHeight));
            knob.slider.setBounds(cell);
        }
    }
}

void PluginEditor::assignLiveKnob(std::size_t slot, const juce::String& parameterId)
{
    if (m_livePage == nullptr || slot >= m_livePage->knobs.size())
    {
        return;
    }
    LivePage::AssignableKnob& knob = m_livePage->knobs[slot];
    knob.attachment.reset();
    knob.targetId.clear();

    auto* const parameter = parameterId.isNotEmpty()
                                ? m_processor.getValueTreeState().getParameter(parameterId)
                                : nullptr;
    if (parameter == nullptr)
    {
        knob.label.setText("None", juce::dontSendNotification);
        knob.slider.setEnabled(false);
        knob.slider.setRange(0.0, 1.0, 0.0);
        knob.slider.setValue(0.0, juce::dontSendNotification);
        knob.slider.setTitle(knob.caption.getText() + ": None");
        knob.slider.setDescription("No target");
    }
    else
    {
        knob.targetId = parameterId;
        knob.attachment = std::make_unique<juce::SliderParameterAttachment>(*parameter,
                                                                            knob.slider);
        knob.slider.setEnabled(true);
        const juce::String name = parameter->getName(48);
        knob.label.setText(name, juce::dontSendNotification);
        knob.slider.setTitle(knob.caption.getText() + ": " + name);
        knob.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false,
                                    textBoxWidthFor(knob.slider), kTextBoxHeight);
        for (juce::Component* const child : knob.slider.getChildren())
        {
            child->setWantsKeyboardFocus(false);
        }
        knob.slider.setDescription(describeSlider(knob.slider));
    }
}

void PluginEditor::refreshLiveKnobs()
{
    if (m_livePage == nullptr)
    {
        return;
    }
    LivePage& live = *m_livePage;
    for (std::size_t slot = 0; slot < live.knobs.size(); ++slot)
    {
        LivePage::AssignableKnob& knob = live.knobs[slot];
        const juce::String wanted =
            m_processor.liveKnobTarget(static_cast<int>(slot));
        if (wanted == knob.targetId)
        {
            continue;
        }
        int index = 0;
        for (std::size_t i = 1; i < live.targetIds.size(); ++i)
        {
            if (live.targetIds[i] == wanted)
            {
                index = static_cast<int>(i);
                break;
            }
        }
        knob.target.setSelectedItemIndex(index, juce::dontSendNotification);
        assignLiveKnob(slot, index > 0 ? wanted : juce::String());
        nameList(knob.target);
    }
}

void PluginEditor::buildModuleChooser()
{
    for (std::size_t side = 0; side < 2; ++side)
    {
        for (std::size_t i = 0; i < MorphFX::kModuleCount; ++i)
        {
            const auto module = static_cast<MorphFX::ModuleType>(i);
            juce::ToggleButton& toggle = m_moduleToggles[side][i];
            toggle.setButtonText(PluginProcessor::moduleLabel(module));
            // The id is the document's spelling, so a check names a module the way a preset
            // does while the button says what the module is.
            toggle.setComponentID(juce::String("module") + (side == 0 ? 'A' : 'B') + "_" +
                                  MorphFX::moduleName(module));
            toggle.onClick = [this, side, module, i] {
                applyModuleChange(side, module, m_moduleToggles[side][i].getToggleState());
            };
            m_modernPage.addAndMakeVisible(toggle);
        }

        juce::Label& figure = m_moduleFigures[side];
        figure.setFont(juce::FontOptions(11.0f));
        figure.setJustificationType(juce::Justification::centredLeft);
        figure.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
        figure.setComponentID(side == 0 ? "moduleFigureA" : "moduleFigureB");
        m_modernPage.addAndMakeVisible(figure);
    }

    m_pairFigure.setFont(juce::FontOptions(11.0f));
    m_pairFigure.setJustificationType(juce::Justification::centredLeft);
    m_pairFigure.setColour(juce::Label::textColourId, kSecondaryText);
    m_pairFigure.setComponentID("moduleFigurePair");
    m_modernPage.addAndMakeVisible(m_pairFigure);

    m_liveEnd.setFont(juce::FontOptions(12.0f));
    m_liveEnd.setJustificationType(juce::Justification::centredLeft);
    m_liveEnd.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    m_liveEnd.setComponentID("moduleLiveEnd");
    m_modernPage.addAndMakeVisible(m_liveEnd);

    refreshModuleChooser();
}

void PluginEditor::placeModuleChooser(juce::Rectangle<int> page)
{
    constexpr std::size_t kModulesPerRow = 4;
    constexpr int kToggleHeight = 22;
    constexpr int kLineHeight = 16;
    constexpr int kCurveGap = 2;
    constexpr int kCurveHeight = 18;
    const std::size_t rows = (MorphFX::kModuleCount + kModulesPerRow - 1) / kModulesPerRow;

    page.removeFromTop(kRowGap);
    m_liveEnd.setBounds(page.removeFromTop(kLineHeight));
    page.removeFromTop(kRowGap);

    for (std::size_t side = 0; side < 2; ++side)
    {
        std::size_t module = 0;
        for (std::size_t row = 0; row < rows; ++row)
        {
            auto toggleRow = page.removeFromTop(kToggleHeight);
            const std::size_t inRow = std::min(kModulesPerRow, MorphFX::kModuleCount - module);
            const int width = toggleRow.getWidth() / static_cast<int>(inRow);
            for (std::size_t i = 0; i < inRow; ++i)
            {
                // The last cell takes the remainder, so rounding cannot leave a gap.
                const juce::Rectangle<int> cell =
                    (i + 1 == inRow) ? toggleRow : toggleRow.removeFromLeft(width);
                m_moduleToggles[side][module].setBounds(cell);
                ++module;
            }
            page.removeFromTop(2);
        }
    }

    // The two ends' memory figures share one line, which pays for the tone curve (15.1)
    // without a taller page. Each gets half the width and names its end, and ProgramCheck
    // holds the text to that width.
    auto figureRow = page.removeFromTop(kLineHeight);
    const int figureWidth = figureRow.getWidth() / 2;
    m_moduleFigures[0].setBounds(figureRow.removeFromLeft(figureWidth));
    m_moduleFigures[1].setBounds(figureRow);
    page.removeFromTop(kRowGap);

    m_pairFigure.setBounds(page.removeFromTop(kLineHeight));
    page.removeFromTop(kCurveGap);
    m_toneCurve.setBounds(page.removeFromTop(kCurveHeight));
}

void PluginEditor::refreshModuleChooser()
{
    const int rate = preparedRate();
    const int channels = preparedChannels();
    const juce::String format = formatName();
    const juce::String ceiling =
        juce::String(static_cast<juce::int64>(MorphFX::CoreEngine::kEngineBudgetBytes));
    std::size_t total = 0;

    for (std::size_t side = 0; side < 2; ++side)
    {
        const MorphFX::GraphTopology set = topologyFor(side);
        // A set that changed underneath - an imported preset, a restored project - clears the
        // refusal, which was about the set that is gone, and brings the toggles back in step.
        if (set != m_moduleSets[side])
        {
            m_moduleSets[side] = set;
            m_moduleRefusals[side].clear();
        }

        for (std::size_t i = 0; i < MorphFX::kModuleCount; ++i)
        {
            juce::ToggleButton& toggle = m_moduleToggles[side][i];
            const bool on = set.has(static_cast<MorphFX::ModuleType>(i));
            if (toggle.getToggleState() != on)
            {
                toggle.setToggleState(on, juce::dontSendNotification);
            }
        }

        const std::size_t bytes = MorphFX::CoreEngine::moduleBytesFor(rate, channels, set);
        total += bytes;
        // The two ends' figures share a line, so each starts with its end's letter rather
        // than relying on sitting under that end's toggles.
        const juce::String end = side == 0 ? "A: " : "B: ";
        const juce::String text =
            end + (m_moduleRefusals[side].isNotEmpty()
                       ? m_moduleRefusals[side]
                       : juce::String(static_cast<juce::int64>(bytes)) + " / " + ceiling +
                             " bytes at " + format);
        juce::Label& figure = m_moduleFigures[side];
        if (figure.getText() != text)
        {
            figure.setText(text, juce::dontSendNotification);
            figure.setTitle(text);
        }
    }

    // The pair cannot refuse while each end fits: two 8 MiB ends are the 16 MiB transition
    // ceiling exactly, so this figure is a check on the sum rather than a second rule.
    const juce::String pair =
        "Pair " + juce::String(static_cast<juce::int64>(total)) + " / " +
        juce::String(static_cast<juce::int64>(MorphFX::CoreEngine::kTransitionBudgetBytes)) +
        " bytes at " + format;
    if (m_pairFigure.getText() != pair)
    {
        m_pairFigure.setText(pair, juce::dontSendNotification);
        m_pairFigure.setTitle(pair);
    }

    refreshLiveEnd();
}

void PluginEditor::refreshLiveEnd()
{
    const MorphFX::MorphController& morph = m_processor.getMorphController();
    // The end the sound is at: the previewed one while a latch is held, else the pair's own.
    const MorphFX::GraphTopology at = morph.topologyAt(morph.soundingPosition());
    const bool sameSets = morph.getTopologyA() == morph.getTopologyB();

    // In flight covers the whole episode a set edit is: the set the position names differs
    // from the one the running graph was built with before the change is even published, the
    // pending build after that, and the fade (S12b). The pair's own states are what tell a
    // fade from a jump, and the topology comparison is what makes the edit show at the click
    // rather than one block later.
    const MorphFX::GraphCrossfade& graphs = m_processor.getCrossfade();
    // release() frees both graphs and clears the fade, so an unprepared pair has no graph to
    // compare and neither a pending change nor a transition: a null graph covers it.
    const MorphFX::PreparedGraph* const running = graphs.incomingGraph();
    const bool inFlight = graphs.hasPendingChange() || graphs.isTransitioning() ||
                          (running != nullptr && running->topology() != at);

    const juce::String end = (at == morph.getTopologyB() && !sameSets) ? "B" : "A";
    const juce::String text = inFlight ? "Changing to " + end
                              : sameSets ? juce::String("Playing A and B")
                                         : "Playing " + end;

    if (m_liveEnd.getText() != text)
    {
        m_liveEnd.setText(text, juce::dontSendNotification);
        m_liveEnd.setTitle(text);
    }
}

void PluginEditor::applyModuleChange(std::size_t side, MorphFX::ModuleType module, bool on)
{
    const MorphFX::GraphTopology current = topologyFor(side);

    // GraphTopology grows by add() and has no remove(), so the candidate is the current set
    // without that module, then the module back when the press was to add it.
    MorphFX::GraphTopology candidate;
    for (std::size_t i = 0; i < MorphFX::kModuleCount; ++i)
    {
        const auto type = static_cast<MorphFX::ModuleType>(i);
        if (type != module && current.has(type))
        {
            candidate.add(type);
        }
    }
    if (on)
    {
        candidate.add(module);
    }

    const juce::String refusal = moduleRefusal(candidate);
    if (refusal.isNotEmpty())
    {
        // The figure takes the reason and the toggle goes back to the set that ships: the
        // engine's log line is for a set that reached it, and nothing here does.
        m_moduleRefusals[side] = refusal;
    }
    else
    {
        // A module set is program data with no parameter of its own, so nothing else writes
        // a snapshot for a press of it: the toggle is an edit like a copy, and the pair
        // before it is what Undo puts back. Pushed ahead of the write, so the snapshot holds
        // the set the press replaced rather than the one it made.
        m_processor.beginUndoEdit(side == 0 ? "Module set A" : "Module set B");
        m_processor.setModuleSet(side == 0 ? 'a' : 'b', candidate);
        m_moduleRefusals[side].clear();
    }

    refreshModuleChooser();
}

juce::String PluginEditor::moduleRefusal(const MorphFX::GraphTopology& set) const
{
    // The rules are the validator's and the engine's own arithmetic; the page only names them.
    switch (MorphFX::validateTopology(set))
    {
        case MorphFX::GraphError::NoModules:
            return "no modules: nothing to process";
        case MorphFX::GraphError::CrossFeedbackNeedsBothDelays:
            return "cross feedback needs both delays";
        case MorphFX::GraphError::ModulationNeedsDelay:
            return "the LFO needs a delay to modulate";
        case MorphFX::GraphError::None:
            break;
    }

    if (!MorphFX::CoreEngine::fitsBudget(preparedRate(), preparedChannels(), set))
    {
        return "over " + juce::String(static_cast<juce::int64>(
                             MorphFX::CoreEngine::kEngineBudgetBytes)) +
               " bytes at " + formatName();
    }
    return {};
}

MorphFX::GraphTopology PluginEditor::topologyFor(std::size_t side)
{
    return side == 0 ? m_processor.getMorphController().getTopologyA()
                     : m_processor.getMorphController().getTopologyB();
}

int PluginEditor::preparedRate() const
{
    // Before the first prepareToPlay() the host has named no rate, and the figure says the
    // processor's default rather than standing unqualified.
    const double rate = m_processor.getSampleRate();
    return rate > 0.0 ? static_cast<int>(std::lround(rate)) : 44100;
}

int PluginEditor::preparedChannels() const
{
    return std::max(1, m_processor.getTotalNumOutputChannels());
}

juce::String PluginEditor::formatName() const
{
    const int rate = preparedRate();
    const int channels = preparedChannels();
    const juce::String kHz = (rate % 1000 == 0) ? juce::String(rate / 1000)
                                                : juce::String(rate / 1000.0, 1);
    const juce::String layout = channels == 1 ? "mono"
                               : channels == 2 ? "stereo"
                                               : juce::String(channels) + " ch";
    return kHz + " kHz " + layout;
}

void PluginEditor::refreshMatrixPage()
{
    for (std::size_t side = 0; side < 2; ++side)
    {
        const char letter = side == 0 ? 'a' : 'b';
        for (std::uint32_t source = 0; source < MorphFX::kMatrixSourceCount; ++source)
        {
            for (std::uint32_t destination = 1;
                 destination <= MorphFX::kMatrixDestinationCount; ++destination)
            {
                const std::size_t at = matrixCellIndex(side, source, destination);
                juce::Slider& cell = m_matrixCells[at];
                const int weight = m_processor.getMatrixCell(letter, source, destination);
                // Only when it differs: setValue() would otherwise fire onValueChange and
                // write the cell back every tenth of a second.
                if (static_cast<int>(std::lround(cell.getValue())) != weight)
                {
                    cell.setValue(weight, juce::dontSendNotification);
                    // A routing the processor pushed - a program, a preset, a register - says
                    // its new value to a reader here, where only the bar's own change is silent
                    // (K7).
                    cell.setDescription(describeSlider(cell));
                }
            }
        }
    }
}

void PluginEditor::showPage(Page page)
{
    const bool classic = page == Page::classic;
    for (juce::Component* const control : m_classicControls)
    {
        control->setVisible(classic);
    }
    m_matrixPage.setVisible(page == Page::matrix);
    m_modernPage.setVisible(page == Page::modern);
    m_sequencerPage->page.setVisible(page == Page::sequencer);
    m_livePage->page.setVisible(page == Page::live);
    if (page == Page::modern)
    {
        refreshModuleChooser();
    }

    for (std::size_t i = 0; i < m_pageButtons.size(); ++i)
    {
        m_pageButtons[i].setToggleState(static_cast<Page>(i) == page,
                                        juce::dontSendNotification);
    }

    // The page that was showing took its controls' stops with it, so a keyboard that was on one
    // of them lands on the button for the page now showing rather than on nothing.
    if (m_focusedControl == nullptr || !isOnShownSurface(m_focusedControl))
    {
        setFocusedControl(&m_pageButtons[static_cast<std::size_t>(page)]);
    }
}

void PluginEditor::showPageFromKey(Page page)
{
    showPage(page);

    // The key's promise is the page and a place to work in it (K4): the first control on the
    // surface now showing, in reading order. Not the page's button, which showPage() falls back
    // to when the control under the keyboard goes away with the page that was up.
    rebuildFocusStops();
    for (juce::Component* const stop : m_focusStops)
    {
        if (isOnPage(page, stop))
        {
            setFocusedControl(stop);
            return;
        }
    }
}

bool PluginEditor::isOnPage(Page page, const juce::Component* control) const
{
    if (control == nullptr)
    {
        return false;
    }

    // The Classic panels are the editor's own members rather than a container, so they are
    // named by the list showPage() hides; the other four pages own their controls.
    if (page == Page::classic)
    {
        return std::find(m_classicControls.begin(), m_classicControls.end(), control) !=
               m_classicControls.end();
    }

    const juce::Component* const area = page == Page::matrix   ? &m_matrixPage
                                        : page == Page::modern ? &m_modernPage
                                        : page == Page::live   ? &m_livePage->page
                                                               : &m_sequencerPage->page;
    for (const juce::Component* c = control; c != nullptr; c = c->getParentComponent())
    {
        if (c == area)
        {
            return true;
        }
    }
    return false;
}

bool PluginEditor::keyPressed(const juce::KeyPress& key)
{
    const bool taken = takeKey(key);

    // The one line (K9) has done its job once a key the editor takes has worked: it goes, and
    // it stays gone for this window.
    if (taken && m_keyHint.isVisible())
    {
        m_keyHint.setVisible(false);
    }

    return taken;
}

/// The page a key names (K4): a digit, or the character a Mac types for Option and that digit.
/// Called only when Alt is down and Shift is not.
static int pageFromKey(const juce::KeyPress& key)
{
    const int code = key.getKeyCode();
    if (code >= '1' && code <= '5')
    {
        return code - '1';
    }

    // A Mac types another character with Option and a digit, so a key that carries one of the
    // five names the same page. JUCE asks the Mac for the character without the modifiers and
    // so already hands over the digit, but the page must not depend on which one arrives.
    const auto typed = static_cast<juce::juce_wchar>(
        key.getTextCharacter() != 0 ? key.getTextCharacter() : code);
    switch (typed)
    {
        case 0x00a1: return 0;  // Option+1 types an inverted exclamation mark
        case 0x2122: return 1;  // Option+2 types a trade mark sign
        case 0x00a3: return 2;  // Option+3 types a pound sign
        case 0x00a2: return 3;  // Option+4 types a cent sign
        case 0x221e: return 4;  // Option+5 types an infinity sign
        default: break;
    }
    return -1;
}

bool PluginEditor::takeKey(const juce::KeyPress& key)
{
    // The shortcut policy (K8), in one place: a host owns Ctrl, Command and every function key,
    // so a key that carries one is refused before a branch can take it. Undo, Swap and the
    // copies have no key of their own, because a button a Tab reaches needs none.
    const juce::ModifierKeys modifiers = key.getModifiers();
    const int code = key.getKeyCode();
    if (modifiers.isCtrlDown() || modifiers.isCommandDown() ||
        (code >= juce::KeyPress::F1Key && code <= juce::KeyPress::F35Key))
    {
        return false;
    }

    // Alt is the host's for every key but the five page digits (K4): Alt+1 Classic, Alt+2
    // Routing, Alt+3 Modern, Alt+4 Sequencer, Alt+5 Live, which is the selector's order.
    // This block is the whole of what the editor does with Alt, so no branch below tests it,
    // and a Ctrl+Alt digit never arrives here because the gate above refused it. A plain digit
    // stays free for a value box.
    if (modifiers.isAltDown())
    {
        const int page = modifiers.isShiftDown() ? -1 : pageFromKey(key);
        if (page >= 0)
        {
            showPageFromKey(static_cast<Page>(page));
            return true;
        }
        return false;
    }

    // Delete ends the row a document named (3.1), when the program box has the keys. The pair
    // keeps playing: a row is a name for the sound, not part of it. Any other stop keeps
    // Delete for itself.

    if (key.isKeyCode(juce::KeyPress::deleteKey) && m_focusedControl == &m_programChoice)
    {
        if (m_processor.userRowName().isEmpty())
        {
            return false;
        }
        m_processor.endUserRow();
        return true;
    }
    if (key.isKeyCode(juce::KeyPress::tabKey))
    {
        focusStep(!modifiers.isShiftDown());
        return true;
    }

    // A button and a list from the keys (K5). Return and space are the two keys a focused
    // control keeps for itself, and they are taken here only while the stop is on a button or
    // a list: a host that hands space to the window loses nothing while a rotary has the keys.
    // A press is the button's own click, which is the call a mouse makes, and a list opens
    // through its own popup - a menu is the list's surface, not the editor's to draw.
    if (m_focusedControl != nullptr && isOnShownSurface(m_focusedControl))
    {
        const bool activate = key.isKeyCode(juce::KeyPress::returnKey) ||
                              key.isKeyCode(juce::KeyPress::spaceKey);
        if (auto* const button = dynamic_cast<juce::Button*>(m_focusedControl))
        {
            if (activate && button->isEnabled())
            {
                // A momentary button holds on the key itself (14.1), so the key's release can
                // end the hold; the base click path would only flash the light. A hold switch
                // toggles its latch through its own key handler, as its click does not toggle.
                if (auto* const momentary = dynamic_cast<MomentaryButton*>(button))
                {
                    momentary->keyPressed(key);
                }
                else if (auto* const hold = dynamic_cast<HoldSwitch*>(button))
                {
                    hold->keyPressed(key);
                }
                else
                {
                    button->triggerClick();
                }
                return true;
            }
        }
        else if (auto* const list = dynamic_cast<juce::ComboBox*>(m_focusedControl))
        {
            // The arrows pick from the list itself, at the step it keeps, and Return opens its
            // menu: the same calls a window makes when the list has the focus. Nothing is
            // opened here, because a menu belongs to the list and not to the editor, and a
            // process with no window cannot show one (K5 found the check hanging on it).
            if (list->keyPressed(key))
            {
                return true;
            }
        }
    }

    // Everything below is a rotary's value, and a key that reaches here carries nothing the
    // host owns (K8).
    auto* const slider = dynamic_cast<juce::Slider*>(m_focusedControl);
    if (slider == nullptr || !slider->isEnabled())
    {
        return false;
    }

    // A typed value (K6): a printable character on a focused rotary opens its value box and
    // writes that character into it, so the first key is not lost. The box is the slider's own
    // - it is not a stop, so the keys stay with the rotary that owns it - and Return commits
    // and Escape abandons there, which is the box's behaviour and not the editor's.
    // A key a window delivers carries the character it types; one a caller builds may carry the
    // key code alone, and both mean the same thing to a value box.
    const juce::juce_wchar typed =
        key.getTextCharacter() != 0 ? key.getTextCharacter()
                                    : static_cast<juce::juce_wchar>(key.getKeyCode());
    if (typed > ' ' && typed < 127)
    {
        slider->showTextBox();
        for (juce::Component* const child : slider->getChildren())
        {
            auto* const box = dynamic_cast<juce::Label*>(child);
            if (box == nullptr || !box->isBeingEdited())
            {
                continue;
            }
            if (auto* const entry = box->getCurrentTextEditor())
            {
                entry->setText(juce::String::charToString(typed), false);
                entry->moveCaretToEnd();
            }
        }
        return true;
    }

    // A plain arrow is normally consumed by the slider first, at its own step. These are the
    // keys it refuses: a modifier, and anything that is not an arrow (K3).
    const double range = slider->getRange().getLength();
    const double named = slider->getInterval();
    const double plainStep = named > 0.0 ? named : range / 100.0;
    double delta = 0.0;
    if (key.isKeyCode(juce::KeyPress::upKey) || key.isKeyCode(juce::KeyPress::rightKey))
    {
        delta = key.getModifiers().isShiftDown() ? plainStep * 10.0 : plainStep;
    }
    else if (key.isKeyCode(juce::KeyPress::downKey) ||
             key.isKeyCode(juce::KeyPress::leftKey))
    {
        delta = key.getModifiers().isShiftDown() ? -plainStep * 10.0 : -plainStep;
    }
    else if (key.isKeyCode(juce::KeyPress::pageUpKey))
    {
        delta = range / 10.0;
    }
    else if (key.isKeyCode(juce::KeyPress::pageDownKey))
    {
        delta = -range / 10.0;
    }
    else if (key.isKeyCode(juce::KeyPress::homeKey))
    {
        delta = slider->getMinimum() - slider->getValue();
    }
    else if (key.isKeyCode(juce::KeyPress::endKey))
    {
        delta = slider->getMaximum() - slider->getValue();
    }
    else
    {
        return false;
    }

    const double target =
        juce::jlimit(slider->getMinimum(), slider->getMaximum(), slider->getValue() + delta);
    if (std::abs(target - slider->getValue()) > 1.0e-9)
    {
        if (auto* const safe = dynamic_cast<PopupSafeSlider*>(slider))
        {
            if (safe->onDragStart)
            {
                safe->onDragStart();
            }
        }
        slider->setValue(target);
    }
    return true;
}

void PluginEditor::paintOverChildren(juce::Graphics& g)
{
    // The control a right press armed (4.1) carries a ring, so the window says which control
    // is waiting as well as what it waits for: a press that missed draws nothing.
    const juce::String waiting = m_processor.learnTarget();
    if (waiting.isNotEmpty())
    {
        juce::Component* armed = nullptr;
        if (m_livePage != nullptr && m_livePage->page.isVisible())
        {
            const auto isParameter = [&waiting](MorphFX::ParameterId id) {
                return waiting == PluginProcessor::parameterId(id);
            };
            if (isParameter(MorphFX::ParameterId::MorphPosition))
            {
                armed = &m_livePage->position.slider;
            }
            else if (isParameter(MorphFX::ParameterId::FreezeA))
            {
                armed = &m_livePage->freezeA;
            }
            else if (isParameter(MorphFX::ParameterId::FreezeB))
            {
                armed = &m_livePage->freezeB;
            }
            else if (isParameter(MorphFX::ParameterId::MuteA))
            {
                armed = &m_livePage->muteA;
            }
            else if (isParameter(MorphFX::ParameterId::MuteB))
            {
                armed = &m_livePage->muteB;
            }
            else
            {
                for (auto& knob : m_livePage->knobs)
                {
                    if (knob.targetId == waiting)
                    {
                        armed = &knob.slider;
                        break;
                    }
                }
            }
        }
        if (armed == nullptr)
        {
            armed = findChildWithID(waiting);
        }
        if (armed != nullptr && isOnShownSurface(armed))
        {
            const juce::Rectangle<int> ring =
                getLocalArea(armed, armed->getLocalBounds());
            g.setColour(juce::Colour(0xffe0a030));
            g.drawRoundedRectangle(ring.toFloat().expanded(2.0f), 4.0f, 2.0f);
        }
    }

    if (m_focusedControl == nullptr || !isOnShownSurface(m_focusedControl))
    {
        return;
    }

    const juce::Rectangle<int> bounds =
        getLocalArea(m_focusedControl, m_focusedControl->getLocalBounds());
    g.setColour(focusRingColour());
    g.drawRoundedRectangle(bounds.toFloat().expanded(1.0f), 3.0f, 2.0f);
}

juce::String PluginEditor::focusedControlId() const
{
    return m_focusedControl != nullptr ? m_focusedControl->getComponentID() : juce::String();
}

bool PluginEditor::focusControlWithId(const juce::String& id)
{
    rebuildFocusStops();
    for (juce::Component* const stop : m_focusStops)
    {
        if (stop->getComponentID() == id)
        {
            setFocusedControl(stop);
            return true;
        }
    }
    return false;
}

void PluginEditor::focusFromPress(juce::Component* pressed)
{
    juce::Component* target = pressed;
    while (target != nullptr && target != this && !target->getWantsKeyboardFocus())
    {
        target = target->getParentComponent();
    }
    if (target != nullptr && target != this)
    {
        setFocusedControl(target);
        return;
    }

    // A label is a control's sibling, not its parent, so a press on it would stop at the window.
    // Every label takes its control's id and the word Label, so the name leads to the control: a
    // press on "Delay A" puts the keys on the delay beside it.
    if (pressed != nullptr && pressed->getComponentID().endsWith("Label"))
    {
        focusControlWithId(pressed->getComponentID().dropLastCharacters(5));
    }
}

void PluginEditor::rebuildFocusStops()
{
    m_focusStops.clear();
    const std::function<void(juce::Component&)> visit = [&](juce::Component& parent) {
        for (juce::Component* const child : parent.getChildren())
        {
            if (child == nullptr || !child->isVisible() || !child->isEnabled())
            {
                continue;
            }
            if (child->getWantsKeyboardFocus())
            {
                m_focusStops.push_back(child);
            }
            visit(*child);
        }
    };
    visit(*this);

    // Reading order, from the window's own coordinates: the top of a control first, then the
    // left of it. Measured rather than kept by hand, so a control that moves takes its stop
    // with it.
    std::sort(m_focusStops.begin(), m_focusStops.end(),
              [this](juce::Component* a, juce::Component* b) {
                  const juce::Point<int> first = getLocalPoint(a, juce::Point<int>());
                  const juce::Point<int> second = getLocalPoint(b, juce::Point<int>());
                  return first.y != second.y ? first.y < second.y : first.x < second.x;
              });
}

void PluginEditor::focusStep(bool forward)
{
    rebuildFocusStops();
    if (m_focusStops.empty())
    {
        setFocusedControl(nullptr);
        return;
    }

    const auto current = std::find(m_focusStops.begin(), m_focusStops.end(), m_focusedControl);
    std::size_t index = 0;
    if (current == m_focusStops.end())
    {
        index = forward ? 0 : m_focusStops.size() - 1;
    }
    else
    {
        const auto position =
            static_cast<std::size_t>(std::distance(m_focusStops.begin(), current));
        index = forward ? (position + 1) % m_focusStops.size()
                        : (position + m_focusStops.size() - 1) % m_focusStops.size();
    }
    setFocusedControl(m_focusStops[index]);
}

bool PluginEditor::isOnShownSurface(const juce::Component* control) const
{
    for (const juce::Component* c = control; c != nullptr && c != this;
         c = c->getParentComponent())
    {
        if (!c->isVisible())
        {
            return false;
        }
    }
    return control != nullptr;
}

void PluginEditor::setFocusedControl(juce::Component* control)
{
    if (control == m_focusedControl)
    {
        return;
    }
    m_focusedControl = control;
    if (control != nullptr)
    {
        control->grabKeyboardFocus();
    }
    repaint();
}
