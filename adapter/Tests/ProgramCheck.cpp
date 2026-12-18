// Constructs the adapter's processor and editor directly and checks the host program list
// through them: that a program is written into the parameters absolutely, and that a pick in
// the editor's program box reaches the same call and moves the control the parameter drives.
//
// The editor half needs this binary for the same reason the box exists: a hosted VST3 can be
// loaded (MorphFXHostCheck does that) but there is no editor to pick in. The list itself is
// also covered there, through the wrapper a host actually talks to.

#include "CoreEngine.h"
#include "Randomizer.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "PresetSchema.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <memory>
#include <vector>

namespace {

constexpr float kInitDelayMs = 0.0f;
constexpr float kInitBEndDelayMs = 375.0f;
constexpr float kSlapbackDelayMs = 120.0f;
constexpr float kSlapbackBEndDelayMs = 180.0f;

bool sameValue(float a, float b)
{
    return std::abs(a - b) < 1.0e-4f;
}

/// @brief The contrast between two colours as WCAG states it: the lighter colour's relative
///        luminance over the darker, each with 0.05 added. 1 is no contrast and 21 is black
///        on white, so a floor is one number whichever two colours are read.
float contrastRatio(juce::Colour first, juce::Colour second)
{
    const auto luminance = [](juce::Colour colour) {
        const auto channel = [](float value) {
            return value <= 0.03928f ? value / 12.92f
                                     : std::pow((value + 0.055f) / 1.055f, 2.4f);
        };
        return 0.2126f * channel(colour.getFloatRed()) +
               0.7152f * channel(colour.getFloatGreen()) +
               0.0722f * channel(colour.getFloatBlue());
    };
    const float light = std::max(luminance(first), luminance(second));
    const float dark = std::min(luminance(first), luminance(second));
    return (light + 0.05f) / (dark + 0.05f);
}

/// @brief A press, a release or a leave on a switch at a stated time (8.3).
///
/// Button keeps its own mouse handlers protected, so the event goes through the component the
/// button is; the call still reaches the button's override. The event carries the press time,
/// so a check reads a hold without waiting for one.
void sendSwitchEvent(juce::Button& button,
                     void (juce::Component::*handler)(const juce::MouseEvent&),
                     juce::Time when, juce::Time pressWhen)
{
    const juce::Point<float> centre = button.getLocalBounds().toFloat().getCentre();
    const juce::ModifierKeys mods =
        handler == &juce::Component::mouseDown
            ? juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier)
            : juce::ModifierKeys();
    const juce::MouseEvent event(juce::Desktop::getInstance().getMainMouseSource(), centre,
                                 mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &button, &button, when,
                                 centre, pressWhen, 1, false);
    (static_cast<juce::Component&>(button).*handler)(event);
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
    return processor.getValueTreeState().getRawParameterValue(PluginProcessor::parameterId(id))->load();
}

void setGlobal(PluginProcessor& processor, MorphFX::ParameterId id, float value)
{
    if (auto* parameter =
            processor.getValueTreeState().getParameter(PluginProcessor::parameterId(id)))
    {
        parameter->setValueNotifyingHost(MorphFX::normaliseParameter(id, value));
    }
}

/// One end's parameter, for a value a hand or a host writes rather than a program row.
void setSide(PluginProcessor& processor, MorphFX::ParameterId id, char side, float value)
{
    if (auto* parameter = processor.getValueTreeState().getParameter(
            PluginProcessor::programParameterId(id, side)))
    {
        parameter->setValueNotifyingHost(MorphFX::normaliseParameter(id, value));
    }
}

/// Render one morph end of a processor: a 220 Hz tone through it at a pinned position, block
/// by block. The input and the block size are the same for every end, so two renders differ
/// only by what the processor does with the signal.
juce::AudioBuffer<float> renderEnd(PluginProcessor& processor, float position, int blockSize,
                                   int blockCount)
{
    if (auto* parameter = processor.getValueTreeState().getParameter(
            PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition)))
    {
        parameter->setValueNotifyingHost(
            MorphFX::normaliseParameter(MorphFX::ParameterId::MorphPosition, position));
    }

    const int frames = blockSize * blockCount;
    juce::AudioBuffer<float> out(2, frames);
    juce::AudioBuffer<float> block(2, blockSize);
    juce::MidiBuffer midi;
    for (int start = 0; start < frames; start += blockSize)
    {
        for (int channel = 0; channel < 2; ++channel)
        {
            auto* samples = block.getWritePointer(channel);
            for (int i = 0; i < blockSize; ++i)
            {
                const double seconds = static_cast<double>(start + i) / 44100.0;
                samples[i] = static_cast<float>(
                    0.5 * std::sin(juce::MathConstants<double>::twoPi * 220.0 * seconds));
            }
        }
        processor.processBlock(block, midi);
        for (int channel = 0; channel < 2; ++channel)
        {
            out.copyFrom(channel, start, block, channel, 0, blockSize);
        }
    }
    return out;
}

/// The largest sample difference between two renders of the same length.
float largestDifference(const juce::AudioBuffer<float>& first,
                        const juce::AudioBuffer<float>& second)
{
    float largest = 0.0f;
    for (int channel = 0; channel < first.getNumChannels(); ++channel)
    {
        for (int i = 0; i < first.getNumSamples(); ++i)
        {
            largest = std::max(
                largest,
                std::abs(first.getSample(channel, i) - second.getSample(channel, i)));
        }
    }
    return largest;
}

/// Goertzel: the power at one frequency, one multiply-add a sample and no trig in the loop, so a
/// search over a band costs about what one correlation would.
double powerAt(const std::vector<float>& buffer, int fromFrame, int toFrame, int sampleRate,
               double hz)
{
    const double omega = 2.0 * juce::MathConstants<double>::pi * hz / sampleRate;
    const double coefficient = 2.0 * std::cos(omega);
    double previous = 0.0;
    double beforeThat = 0.0;
    for (int frame = fromFrame; frame < toFrame; ++frame)
    {
        const double current =
            buffer[static_cast<std::size_t>(frame)] + coefficient * previous - beforeThat;
        beforeThat = previous;
        previous = current;
    }
    return previous * previous + beforeThat * beforeThat - coefficient * previous * beforeThat;
}

/// The strongest frequency in a window: coarse over the whole band, then refined to a hundredth of
/// a hertz. The search does not know which answer it expects, so a shifter that never engaged
/// reads the input's own frequency rather than the octave.
double dominantFrequency(const std::vector<float>& buffer, int fromFrame, int toFrame,
                         int sampleRate, double lowHz, double highHz)
{
    double bestHz = lowHz;
    double bestPower = -1.0;
    for (double hz = lowHz; hz <= highHz; hz += 1.0)
    {
        const double power = powerAt(buffer, fromFrame, toFrame, sampleRate, hz);
        if (power > bestPower)
        {
            bestPower = power;
            bestHz = hz;
        }
    }
    for (double hz = bestHz - 1.0; hz <= bestHz + 1.0; hz += 0.02)
    {
        const double power = powerAt(buffer, fromFrame, toFrame, sampleRate, hz);
        if (power > bestPower)
        {
            bestPower = power;
            bestHz = hz;
        }
    }
    return bestHz;
}

/// A playhead a check can move. The tempo is the only field the adapter reads: it captures it
/// in processBlock and resolves on the message thread, which is what this drives.
class FixedPlayHead final : public juce::AudioPlayHead
{
public:
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setBpm(bpm);
        return info;
    }

    double bpm = 65.0;
};

/// A control on the Modern page: findChildWithID reads direct children only, so the page's
/// controls are looked up inside it.
juce::Component* findOnModernPage(juce::Component& editor, const juce::String& id)
{
    auto* const page = editor.findChildWithID("modernPageArea");
    return page != nullptr ? page->findChildWithID(id) : nullptr;
}

/// One end of one row, as the committed list states it.
struct GoldenEnd
{
    int program{0};
    char side{'a'};
    std::vector<double> values;
};

/// @brief Reads the committed rows. Each line is the program index, the side, then the values
///        in kProgramParameters order; '#' lines are commentary, as in the golden
///        parameter-id list.
bool readGoldenPrograms(const juce::File& file, std::vector<GoldenEnd>& ends,
                        juce::String& error)
{
    if (!file.existsAsFile())
    {
        error = "no golden program list at " + file.getFullPathName();
        return false;
    }

    ends.clear();
    for (const auto& line : juce::StringArray::fromLines(file.loadFileAsString()))
    {
        const juce::String trimmed = line.trim();
        if (trimmed.isEmpty() || trimmed.startsWithChar('#'))
        {
            continue;
        }

        juce::StringArray fields;
        fields.addTokens(trimmed, " ", "");
        if (fields.size() < 3)
        {
            error = "a golden row carries no values: " + trimmed;
            return false;
        }

        GoldenEnd end;
        end.program = fields[0].getIntValue();
        end.side = static_cast<char>(fields[1].toLowerCase()[0]);
        for (int field = 2; field < fields.size(); ++field)
        {
            end.values.push_back(fields[field].getDoubleValue());
        }
        ends.push_back(end);
    }
    return true;
}

} // namespace

/// The learn line's words (4.1): the window's own label, found by the id it carries, so a
/// check reads the sign a player reads.
juce::String learnStatusText(PluginEditor& editor)
{
    if (auto* const label = dynamic_cast<juce::Label*>(editor.findChildWithID("learnStatus")))
    {
        return label->getText();
    }
    return {};
}

int main()
{
    // Unbuffered, as the host check is: a check that crashes must still leave the lines before
    // it in the log, and the keyboard block's first version crashed with an empty file.
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    juce::ScopedJuceInitialiser_GUI gui;

    int failures = 0;
    const auto check = [&failures](bool condition, const char* what) {
        std::printf("[%s] %s\n", condition ? "PASS" : "FAIL", what);
        if (!condition)
        {
            ++failures;
        }
    };

    PluginProcessor processor;
    const int programCount = processor.getNumFactoryPrograms();

    check(programCount == 18, "the list holds eighteen programs");
    check(processor.getNumPrograms() == programCount, "an instance lists every program");
    check(processor.getCurrentProgram() == 0, "a new instance has Init selected");
    check(processor.getProgramName(0) == "Init", "the first row is named Init");
    check(processor.getProgramName(1) == "Slapback", "the second row is named Slapback");
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                    kInitDelayMs),
          "Init holds its own A delay");
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'b'),
                    kInitBEndDelayMs),
          "Init holds its own B-end delay");

    // Slapback writes both ends of the pair: 120 ms on A, 180 ms on B. Selecting Init again
    // has to write 0 ms, not leave the 120 there - that is what shows a selection is
    // absolute rather than additive.
    processor.setCurrentProgram(1);
    check(processor.getCurrentProgram() == 1, "selecting a program records it");
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                    kSlapbackDelayMs),
          "Slapback writes its A-end delay");
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'b'),
                    kSlapbackBEndDelayMs),
          "Slapback writes its B-end delay");

    processor.setCurrentProgram(0);
    check(processor.getCurrentProgram() == 0, "selecting Init records it");
    check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                    kInitDelayMs),
          "selecting Init writes 0 ms over Slapback's 120");

    // A row can be renamed (3.1). The name is the player's from then on: it reads back from
    // the list, it travels in the state, and it changes nothing else - the row keeps its sound,
    // the selection does not move, and the other rows keep their names. An empty name gives the
    // row the name this build ships, which is also what a fresh instance holds. The name is
    // given back before the blocks below, because they look rows up by name.
    {
        processor.changeProgramName(1, "  Night Drive  ");
        check(processor.getProgramName(1) == "Night Drive",
              "a row keeps the name a host gives it");
        check(processor.getCurrentProgram() == 0, "a rename selects nothing");
        check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        kInitDelayMs),
              "a rename leaves the pair alone");
        check(processor.getProgramName(2) == "Reflexion", "a rename leaves the other rows");

        juce::MemoryBlock named;
        processor.getStateInformation(named);
        PluginProcessor reopened;
        reopened.setStateInformation(named.getData(), static_cast<int>(named.getSize()));
        check(reopened.getProgramName(1) == "Night Drive",
              "a renamed row survives save and reopen");
        check(reopened.getProgramName(0) == "Init", "the rows without a name keep their own");

        processor.changeProgramName(1, "");
        check(processor.getProgramName(1) == "Slapback",
              "an empty name gives the row its own back");
    }

    // The name-derived layer, row by row: each of the sixteen has to hold the delay times,
    // feedback gains, depth and cutoff its own name's table entry states. The expectation is
    // looked up by the row's name rather than by its position, so a row filled from the wrong
    // table index - Maze playing Choir's numbers - fails here rather than shipping. Pair 1 is
    // compared too: its divisions resolve to the times its entry states at the manual's 65 bpm.
    {
        processor.setHostTempo(65.0);
        const auto near = [](float value, float wanted, float tolerance) {
            return std::abs(value - wanted) <= tolerance;
        };
        int rowsMatched = 0;
        juce::String wrongRows;
        bool endsDiffer = true;
        bool delayDiffers = false;
        bool feedbackDiffers = false;
        bool depthDiffers = false;
        bool cutoffDiffers = false;
        for (int program = 2; program < programCount; ++program)
        {
            const juce::String name = processor.getProgramName(program);
            std::array<PluginProcessor::NamedSideSettings, 2> sides;
            if (!PluginProcessor::namedProgramSides(name, sides))
            {
                wrongRows << (wrongRows.isEmpty() ? "" : " ") << name << "(no entry)";
                continue;
            }

            processor.setCurrentProgram(program);
            bool rowMatches = true;
            float playedDelay[2][2] = {};
            float playedSelf[2] = {};
            float playedDepth[2] = {};
            float playedCutoff[2] = {};
            for (const char side : {'a', 'b'})
            {
                const std::size_t index = side == 'a' ? 0 : 1;
                const PluginProcessor::NamedSideSettings& wanted = sides[index];
                const PluginProcessor::FeedbackGains gains =
                    PluginProcessor::feedbackGains(wanted.feedback1, wanted.feedback2);
                playedDelay[index][0] =
                    parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, side);
                playedDelay[index][1] =
                    parameterValue(processor, MorphFX::ParameterId::DelayTimeBMs, side);
                playedSelf[index] =
                    parameterValue(processor, MorphFX::ParameterId::FeedbackA, side);
                const float playedFeedbackB =
                    parameterValue(processor, MorphFX::ParameterId::FeedbackB, side);
                const float playedCross =
                    parameterValue(processor, MorphFX::ParameterId::CrossFeedback, side);
                playedDepth[index] =
                    parameterValue(processor, MorphFX::ParameterId::LfoDepthMs, side);
                playedCutoff[index] =
                    parameterValue(processor, MorphFX::ParameterId::FilterCutoffHz, side);

                // A delay takes 0.01 ms because Pair 1's 115.38462 arrives as the division's
                // own float at 65 bpm; the gains are written from the same call, so 1e-6.
                rowMatches = rowMatches &&
                             near(playedDelay[index][0], wanted.delayAMs, 0.01f) &&
                             near(playedDelay[index][1], wanted.delayBMs, 0.01f) &&
                             near(playedSelf[index], gains.self, 1.0e-6f) &&
                             near(playedFeedbackB, gains.self, 1.0e-6f) &&
                             near(playedCross, gains.cross, 1.0e-6f) &&
                             near(playedDepth[index], wanted.depthMs, 1.0e-3f) &&
                             near(playedCutoff[index], wanted.cutoffHz, 0.5f);
            }

            // A row whose versions agreed would be one effect with a morph that has nothing
            // to travel over. Two of the four settings have to differ on every row, and all
            // four have to differ somewhere in the table.
            const bool delayChanged =
                std::abs(playedDelay[0][0] - playedDelay[1][0]) > 0.01f ||
                std::abs(playedDelay[0][1] - playedDelay[1][1]) > 0.01f;
            const bool feedbackChanged = std::abs(playedSelf[0] - playedSelf[1]) > 1.0e-4f;
            const bool depthChanged = std::abs(playedDepth[0] - playedDepth[1]) > 1.0e-3f;
            const bool cutoffChanged = std::abs(playedCutoff[0] - playedCutoff[1]) > 0.5f;
            delayDiffers = delayDiffers || delayChanged;
            feedbackDiffers = feedbackDiffers || feedbackChanged;
            depthDiffers = depthDiffers || depthChanged;
            cutoffDiffers = cutoffDiffers || cutoffChanged;
            const int changes = delayChanged + feedbackChanged + depthChanged + cutoffChanged;
            endsDiffer = endsDiffer && changes >= 2;
            if (rowMatches)
            {
                ++rowsMatched;
            }
            else
            {
                wrongRows << (wrongRows.isEmpty() ? "" : " ") << name;
            }
        }

        juce::String detail;
        if (!wrongRows.isEmpty())
        {
            detail = " - " + wrongRows;
        }
        std::printf("named settings: %d of %d rows hold their own entry%s\n", rowsMatched,
                    programCount - 2, detail.toRawUTF8());
        check(rowsMatched == programCount - 2 && wrongRows.isEmpty(),
              "every preset row holds its name's delay times, feedback, depth and cutoff");
        check(endsDiffer,
              "every row's two versions differ in at least two of the four settings");
        check(delayDiffers && feedbackDiffers && depthDiffers && cutoffDiffers,
              "all four name-chosen settings differ somewhere in the table");
        processor.setCurrentProgram(0);
    }

    // The rows as they ship, pinned. The assertion above compares each row with the table
    // that wrote it, so it proves the transfer and not the numbers: a regenerated sheet or an
    // edited entry would change what ships with every assertion still green. The values are
    // therefore also committed and compared, as the parameter ids are. Compared, never
    // regenerated - a mismatch is the change the reviewer needs to see, so it names the row,
    // the end and the parameter.
    bool goldenRows = false;
    {
        const juce::File golden{MORPHFX_PROGRAMS_FILE};
        std::vector<GoldenEnd> ends;
        juce::String goldenError;
        if (!readGoldenPrograms(golden, ends, goldenError))
        {
            std::printf("%s\n", goldenError.toRawUTF8());
        }
        else
        {
            constexpr int kValuesPerEnd =
                static_cast<int>(PluginProcessor::kProgramParameterCount);
            const int kEnds = 2 * (programCount - 2);
            // Which end each line accounts for, so a repeated line cannot stand in for a
            // missing one: the count alone would still total 32 comparisons.
            std::vector<bool> covered(static_cast<std::size_t>(kEnds), false);
            int mismatched = 0;
            juce::String mismatchText;
            for (const GoldenEnd& end : ends)
            {
                if (end.program < 2 || end.program >= programCount ||
                    (end.side != 'a' && end.side != 'b'))
                {
                    ++mismatched;
                    mismatchText << " " << end.program << " " << end.side << " is not a row";
                    continue;
                }

                const auto slot = static_cast<std::size_t>(
                    2 * (end.program - 2) + (end.side == 'a' ? 0 : 1));
                if (covered[slot])
                {
                    ++mismatched;
                    mismatchText << " " << processor.getProgramName(end.program) << " "
                                 << end.side << " is repeated";
                    continue;
                }
                covered[slot] = true;

                if (static_cast<int>(end.values.size()) != kValuesPerEnd)
                {
                    ++mismatched;
                    mismatchText << " " << processor.getProgramName(end.program) << " "
                                 << end.side << " carries "
                                 << static_cast<int>(end.values.size()) << " values";
                    continue;
                }

                processor.setCurrentProgram(end.program);
                const juce::String name = processor.getProgramName(end.program);
                for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
                {
                    const MorphFX::ParameterId id = PluginProcessor::kProgramParameters[i];
                    const double wanted = end.values[i];
                    const double played =
                        static_cast<double>(parameterValue(processor, id, end.side));
                    // The list stores six decimals, so a thousandth of a value this size would
                    // be visible in the file and hidden by the comparison.
                    const double tolerance = 1.0e-5 * juce::jmax(1.0, std::abs(wanted));
                    if (std::abs(played - wanted) > tolerance)
                    {
                        ++mismatched;
                        if (mismatched <= 5)
                        {
                            mismatchText << " " << name << " " << end.side << " "
                                         << PluginProcessor::parameterName(id) << " golden "
                                         << juce::String(wanted, 6) << " plays "
                                         << juce::String(played, 6);
                        }
                    }
                }
            }

            const int endsCovered =
                static_cast<int>(std::count(covered.begin(), covered.end(), true));
            goldenRows = endsCovered == kEnds && mismatched == 0;
            std::printf("program values: %d ends, %d of %d covered with %s,"
                        " %d mismatched%s\n",
                        static_cast<int>(ends.size()), endsCovered, kEnds,
                        golden.getFileName().toRawUTF8(), mismatched,
                        mismatchText.toRawUTF8());
        }
        processor.setCurrentProgram(0);
    }
    check(goldenRows, "the sixteen rows hold the values committed in the golden list");

    // A program's echo divisions resolve against the tempo in force when it loads, and a
    // tempo change re-resolves them. Pair 1 carries working divisions of 8 and 4 on both
    // sides - not a reading - so the expected times are the tap (one quarter note) divided by
    // the division: 500 / 8 = 62.5 ms at 120 bpm and 923.08 / 8 = 115.38 ms at 65 bpm. A row
    // without divisions, Slapback, keeps its milliseconds through the same tempo change.
    {
        const auto divisionMs = [](double bpm, int division) {
            return static_cast<float>(60000.0 / bpm / division);
        };
        processor.setHostTempo(120.0);
        processor.setCurrentProgram(2);
        check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        divisionMs(120.0, 8)) &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeBMs, 'a'),
                            divisionMs(120.0, 4)) &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'b'),
                            divisionMs(120.0, 8)) &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeBMs, 'b'),
                            divisionMs(120.0, 4)),
              "a program's divisions resolve against the tempo in force at load");

        processor.setHostTempo(65.0);
        check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        divisionMs(65.0, 8)) &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeBMs, 'b'),
                            divisionMs(65.0, 4)),
              "a tempo change re-resolves them");

        processor.setCurrentProgram(1);
        processor.setHostTempo(90.0);
        check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        kSlapbackDelayMs) &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeBMs, 'b'),
                            240.0f),
              "a program without divisions keeps its milliseconds");

        check(sameValue(MorphFX::delayMsForDivision(0, 120.0), -1.0f) &&
                  sameValue(MorphFX::delayMsForDivision(1, 20.0), 2000.0f),
              "no division is -1, and the resolver clamps to the delay range");

        // The block path: the tempo is captured in processBlock and the parameters are written
        // on the message thread, because setValueNotifyingHost() is not an audio-thread call.
        juce::MessageManager* const messages = juce::MessageManager::getInstance();
        FixedPlayHead playHead;
        processor.setHostTempo(65.0);
        processor.setCurrentProgram(2);
        processor.setPlayHead(&playHead);
        processor.prepareToPlay(48000.0, 512);
        {
            juce::AudioBuffer<float> buffer(2, 512);
            juce::MidiBuffer midi;
            playHead.bpm = 120.0;
            processor.processBlock(buffer, midi);
            for (int attempt = 0;
                 attempt < 100 &&
                 !sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                            divisionMs(120.0, 8));
                 ++attempt)
            {
                messages->runDispatchLoopUntil(10);
            }
        }
        check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        divisionMs(120.0, 8)),
              "a playhead's tempo reaches the resolve through the message thread");
        processor.setPlayHead(nullptr);
        processor.releaseResources();

        // A tempo change follows the program only on an end the user has not paired to a
        // register. A's slot 1 holds the neutral delays (0/0), so writing B's division result
        // into it would be visible; B stays unpaired and must re-resolve.
        check(processor.selectRegister('a', 0),
              "a register can be paired while a program with divisions is current");
        const float pairedDelayA =
            parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a');
        const float pairedDelayB =
            parameterValue(processor, MorphFX::ParameterId::DelayTimeBMs, 'a');
        processor.setHostTempo(65.0);
        check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        pairedDelayA) &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeBMs, 'a'),
                            pairedDelayB) &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'b'),
                            divisionMs(65.0, 8)) &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeBMs, 'b'),
                            divisionMs(65.0, 4)),
              "a tempo change leaves a register-paired end alone");

        // A line the user moves is the user's: a tempo change writes only a line still holding
        // what the last resolve put there, so A's hand-set 300 ms stays while the other three
        // lines follow the tap. Loading the row again is authoritative and re-adopts its
        // division; a second tempo change still leaves the hand-set line alone.
        processor.setCurrentProgram(2);
        setSide(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', 300.0f);
        processor.setHostTempo(120.0);
        check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        300.0f) &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeBMs, 'a'),
                            divisionMs(120.0, 4)) &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'b'),
                            divisionMs(120.0, 8)) &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeBMs, 'b'),
                            divisionMs(120.0, 4)),
              "a hand-set delay is not overwritten by a tempo change");

        processor.setHostTempo(90.0);
        check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        300.0f) &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeBMs, 'a'),
                            divisionMs(90.0, 4)),
              "the hand-set delay stays put across a second tempo change");

        processor.setCurrentProgram(2);
        check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        divisionMs(90.0, 8)),
              "loading the row again re-adopts its division");

        // The tempo the lines were resolved at travels in the state, so a project saved at one
        // tempo and opened at another does not read every line as the user's - and a hand-set
        // line survives the reload and the tempo change after it.
        setSide(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', 300.0f);
        juce::MemoryBlock saved;
        processor.getStateInformation(saved);
        PluginProcessor reloaded;
        reloaded.setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
        reloaded.setHostTempo(120.0);
        check(sameValue(parameterValue(reloaded, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        300.0f) &&
                  sameValue(parameterValue(reloaded, MorphFX::ParameterId::DelayTimeBMs, 'a'),
                            divisionMs(120.0, 4)),
              "a hand-set delay survives a project reload and the tempo change after it");

        // A state written before `resolvedBpm` existed carries no baseline, which is the case
        // the -1 guard is for: the next tempo change re-resolves every divided line rather than
        // reading each one as the user's and leaving the project stale. The attribute is removed
        // from a state this build wrote, so the rest of the document is the reader's own.
        {
            juce::MemoryBlock current;
            processor.getStateInformation(current);
            std::unique_ptr<juce::XmlElement> xml(juce::AudioProcessor::getXmlFromBinary(
                current.getData(), static_cast<int>(current.getSize())));

            float agedA = 0.0f;
            float agedB = 0.0f;
            if (xml != nullptr)
            {
                xml->removeAttribute("resolvedBpm");
                juce::MemoryBlock legacy;
                juce::AudioProcessor::copyXmlToBinary(*xml, legacy);
                PluginProcessor aged;
                aged.setStateInformation(legacy.getData(), static_cast<int>(legacy.getSize()));
                aged.setHostTempo(120.0);
                agedA = parameterValue(aged, MorphFX::ParameterId::DelayTimeAMs, 'a');
                agedB = parameterValue(aged, MorphFX::ParameterId::DelayTimeBMs, 'b');
            }
            check(xml != nullptr && sameValue(agedA, divisionMs(120.0, 8)) &&
                      sameValue(agedB, divisionMs(120.0, 4)),
                  "a state without resolvedBpm re-resolves its lines on the next tempo change");
        }

        // The tap is a parameter, so a project written before it existed carries no value
        // for it. The host's copy has to come back as the tempo the lines were resolved at,
        // not as this instance's default: the block compares that parameter, so a default
        // left in it would be read as a tap and resolve the row at 65 bpm on the first block
        // after the load, discarding the baseline the next tempo change compares against.
        {
            PluginProcessor source;
            source.setHostTempo(120.0);
            source.setCurrentProgram(2);
            juce::MemoryBlock current;
            source.getStateInformation(current);
            std::unique_ptr<juce::XmlElement> xml(juce::AudioProcessor::getXmlFromBinary(
                current.getData(), static_cast<int>(current.getSize())));

            float tapAfterLoad = 0.0f;
            bool removed = false;
            if (xml != nullptr)
            {
                // The state's root is the parameter tree itself, so the tap's PARAM is its child.
                // It has to be found: a removal that silently matched nothing would leave the
                // value in place and make this case pass without testing anything.
                if (auto* tap = xml->getChildByAttribute(
                        "id",
                        PluginProcessor::parameterId(MorphFX::ParameterId::TapTempoBpm)))
                {
                    xml->removeChildElement(tap, true);
                    removed = true;
                }
                juce::MemoryBlock aged;
                juce::AudioProcessor::copyXmlToBinary(*xml, aged);
                PluginProcessor restored;
                restored.setStateInformation(aged.getData(), static_cast<int>(aged.getSize()));
                tapAfterLoad = globalValue(restored, MorphFX::ParameterId::TapTempoBpm);
            }
            check(removed && sameValue(tapAfterLoad, 120.0f),
                  "a state without the tap leaves it at the tempo the lines were resolved at");
        }

        // Tapping the tempo (2.2). Two taps are a quarter note, so they are a tempo, and they
        // resolve through the path a host's tempo takes: the row's divisions still decide how
        // the lines relate and the tap only says how long the tap is. The first press starts
        // the count, and a gap too short to be a tap or past the source's 28 s tap starts a new
        // one rather than resolving.
        processor.setHostTempo(120.0);
        processor.setCurrentProgram(2);
        const float loadedA =
            parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a');
        processor.tapTempo(1000.0);
        check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        loadedA),
              "a first tap only starts the count");
        processor.tapTempo(1250.0);  // a 250 ms quarter note, 240 bpm
        check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        250.0f / 8.0f) &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeBMs, 'a'),
                            250.0f / 4.0f) &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'b'),
                            250.0f / 8.0f) &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeBMs, 'b'),
                            250.0f / 4.0f),
              "two taps set the tap the row's divisions resolve against");

        // The host is still the authority: its next tempo change resolves the row again, so a
        // tap is a tempo until the host says otherwise, not a lock.
        processor.setHostTempo(60.0);
        check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        divisionMs(60.0, 8)) &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeBMs, 'b'),
                            divisionMs(60.0, 4)),
              "the host's next tempo change replaces the tap");

        // Guards: a double click and a pause past 28 s both start a new count, and neither
        // moves the row.
        processor.setHostTempo(120.0);
        processor.setCurrentProgram(2);
        processor.tapTempo(5000.0);  // far from the last tap, so this press starts a count
        const float beforeGuards =
            parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a');
        processor.tapTempo(5020.0);
        check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        beforeGuards),
              "a double click starts a new count rather than a tempo");
        processor.tapTempo(5020.0 + 28001.0);
        check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        beforeGuards),
              "a pause past the source's 28 s tap starts a new count");

        // Leave the instance the editor block expects: Init, at the default tempo.
        processor.setCurrentProgram(0);
        processor.setHostTempo(65.0);
    }

    // The morph's duration as musical time (2.3). Duration is wall-clock; a beat length is the
    // tempo in force's quarter note, so four beats are 4000 ms at 60 bpm and 2000 at 120 - the
    // same four in milliseconds would take 4000 at both, which is what this measures without
    // the slice. 0 beats leaves the millisecond duration alone at either tempo.
    {
        const auto glideMs = [](float beats, double bpm) {
            PluginProcessor timed;
            timed.setHostTempo(bpm);
            setGlobal(timed, MorphFX::ParameterId::MorphDurationBeats, beats);
            timed.prepareToPlay(48000.0, 512);
            juce::AudioBuffer<float> audio(2, 512);
            juce::MidiBuffer midi;
            audio.clear();
            // A silent block publishes the beat length and the tempo into the engine and
            // settles the pair, so the move starts from what this set rather than a default.
            timed.processBlock(audio, midi);
            timed.getMorphController().morphToB(timed.getEngine());

            constexpr double kBlockMs = 1000.0 * 512.0 / 48000.0;
            double elapsed = 0.0;
            for (int i = 0; i < 2000 && timed.getMorphController().isMorphing(); ++i)
            {
                audio.clear();
                timed.processBlock(audio, midi);
                elapsed += kBlockMs;
            }
            return elapsed;
        };
        const auto near = [](double value, double wanted, double tolerance) {
            return std::abs(value - wanted) <= tolerance;
        };
        const double fourAt60 = glideMs(4.0f, 60.0);
        const double fourAt120 = glideMs(4.0f, 120.0);
        const double freeAt120 = glideMs(0.0f, 120.0);
        // A block is 10.67 ms, and a move lands within the block that reaches it.
        check(near(freeAt120, 1000.0, 25.0),
              "a glide runs for its Duration, not for the block that starts it");
        check(near(fourAt60, 4000.0, 25.0) && near(fourAt120, 2000.0, 25.0),
              "four beats are the tempo's quarter notes: 4000 ms at 60 bpm, 2000 at 120");
        std::printf("morph beats: 4 at 60 bpm %0.1f ms (want 4000), 4 at 120 bpm %0.1f ms "
                    "(want 2000), 0 at 120 bpm %0.1f ms (want the 1000 ms duration)\n",
                    fourAt60, fourAt120, freeAt120);
    }

    // A program's two morph rates are its timing (D6). The law is pinned first, at the
    // panel's decades, at an asymmetry inside the curve's span and at both clamps, then the
    // load: Pair 1's working rates 22 and 32 are 1 s leaving A and 0.334 s arriving at B, so
    // the row writes 1334.0485 ms and the curve 0.265844.
    {
        const auto duration = [&processor] {
            return globalValue(processor, MorphFX::ParameterId::MorphDurationMs);
        };
        const auto curve = [&processor] {
            return globalValue(processor, MorphFX::ParameterId::MorphCurve);
        };
        const auto near = [](float value, float expected, float tolerance = 1.0e-4f) {
            return std::abs(value - expected) <= tolerance;
        };
        const auto timing = [](int rateA, int rateB) {
            return PluginProcessor::morphTiming(rateA, rateB);
        };

        check(near(timing(1, 1).durationMs, 20'000.0f, 0.01f) && near(timing(1, 1).curve, 0.5f),
              "a rate is a ramp time: 1 and 1 are 10 s each, so the symmetric pair is straight");
        check(near(timing(22, 22).durationMs, 2'000.0f, 0.01f) &&
                  near(timing(43, 43).durationMs, 200.0f, 0.01f) &&
                  near(timing(64, 64).durationMs, 20.0f, 0.01f),
              "the panel spans three decades: 22 is 1 s, 43 is 0.1 s and 64 is 0.01 s");
        // The asymmetry's expected values carry more digits than the panel needs. Rounded to
        // four decimals, 0.7342 and 0.2658 sit 4.4e-5 from the law's answer, which is most of a
        // 1e-4 tolerance: a differing last digit in pow or log could flip the check. The
        // tolerance is stated per comparison instead, and 1e-6 is still far below the 0.16-0.84
        // span these two curves have to tell apart.
        check(near(timing(32, 22).durationMs, 1'334.0485f, 0.01f) &&
                  near(timing(32, 22).curve, 0.7341563523f, 1.0e-6f) &&
                  near(timing(22, 32).curve, 0.2658436477f, 1.0e-6f),
              "an asymmetric pair sums its ramps, and the curve sets where the midpoint lands");
        check(near(timing(1, 64).curve, 0.0f) && near(timing(64, 1).curve, 1.0f) &&
                  near(timing(0, 0).durationMs, 20'000.0f, 0.01f),
              "past the curve's 4-to-1/4 span the asymmetry clamps, and a rate off the panel "
              "reads as 1");

        processor.setCurrentProgram(2);
        // The duration keeps the 0.01 tolerance because it is a 1-30000 ms parameter: one
        // float step at 1334 ms is 1.2e-4, so a tighter figure would test float width, not
        // the law. The curve is a 0-1 control written and read at the same width, so it
        // takes the law's own 1e-6.
        check(near(duration(), 1'334.0485f, 0.01f) &&
                  near(curve(), 0.2658436477f, 1.0e-6f),
              "loading Pair 1 writes the timing its two rates name");

        // Automation of the two controls outlives a load that sets no timing, and loading the
        // same row again is still a load, so it writes its timing again (D11).
        setGlobal(processor, MorphFX::ParameterId::MorphDurationMs, 750.0f);
        processor.setCurrentProgram(1);
        check(near(duration(), 750.0f, 0.01f),
              "a program without rates leaves the duration the user set");
        processor.setCurrentProgram(2);
        check(near(duration(), 1'334.0485f, 0.01f),
              "and selecting the row with rates again writes them again");
        processor.setCurrentProgram(0);
    }

    // The same selection through the editor. A pick in the popup ends in
    // setSelectedItemIndex (index, sendNotification), so driving the box that way walks the
    // editor's own handler and the processor call behind it; the value is read off the
    // rotary the parameter drives, and the loop is pumped because a parameter reaches a
    // control through an AsyncUpdater.
    {
        juce::MessageManager& messages = *juce::MessageManager::getInstance();
        // On the heap for the reason the keyboard check gives: main's frame sits close to the
        // 1 MB a console app has, and a button's worth of editor was enough to overflow it.
        auto owned = std::make_unique<PluginEditor>(processor);
        PluginEditor& editor = *owned;

        auto* const box = dynamic_cast<juce::ComboBox*>(editor.findChildWithID("programChoice"));
        auto* const delay = dynamic_cast<juce::Slider*>(editor.findChildWithID(
            PluginProcessor::programParameterId(MorphFX::ParameterId::DelayTimeAMs, 'a')));
        check(box != nullptr, "the editor has a program box");
        check(delay != nullptr, "the editor has the A delay control");

        if (box != nullptr && delay != nullptr)
        {
            check(box->getNumItems() == programCount, "the box lists every program");
            check(box->getText() == "Init", "the box names the program that is loaded");
            check(sameValue(static_cast<float>(delay->getValue()), kInitDelayMs),
                  "the delay control shows Init's value");

            // The change is asynchronous. Wait for the handler rather than for a fixed time:
            // a fixed 20 ms was seen to run the check before the handler on a loaded machine,
            // and a longer fixed wait only moves the window.
            box->setSelectedItemIndex(1, juce::sendNotification);
            for (int attempt = 0; attempt < 100 && processor.getCurrentProgram() != 1; ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
            messages.runDispatchLoopUntil(100);
            check(processor.getCurrentProgram() == 1, "picking Slapback selects it");
            check(box->getText() == "Slapback", "the box shows Slapback after the pick");
            check(sameValue(static_cast<float>(delay->getValue()), kSlapbackDelayMs),
                  "the delay control follows the pick");

            box->setSelectedItemIndex(0, juce::sendNotification);
            for (int attempt = 0; attempt < 100 && processor.getCurrentProgram() != 0; ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
            messages.runDispatchLoopUntil(100);
            check(processor.getCurrentProgram() == 0, "picking Init selects it again");
            check(box->getText() == "Init", "the box names Init again");
            check(sameValue(static_cast<float>(delay->getValue()), kInitDelayMs),
                  "the delay control shows Init's value again");

            // A rename (3.1) reaches the list: the row's name moves and the box shows it on
            // the next tick, with no program change behind it. The row is given its own name
            // back before the blocks below, which look rows up by name.
            processor.changeProgramName(0, "Starting Point");
            for (int attempt = 0; attempt < 100 && box->getText() != "Starting Point";
                 ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
            check(box->getText() == "Starting Point",
                  "a renamed row shows its name in the box");
            check(processor.getCurrentProgram() == 0, "the box shows a name, not a selection");
            processor.changeProgramName(0, "");
            for (int attempt = 0; attempt < 100 && box->getText() != "Init"; ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
            check(box->getText() == "Init", "the row's own name comes back in the box");

            // A second press on the program box renames the current row (3.1). The name is
            // typed into a box laid over the program box, so neither strip takes width: the
            // check reads the rename's bounds against the box's and finds them the same.
            auto* const rename =
                dynamic_cast<juce::TextEditor*>(editor.findChildWithID("programRenameEdit"));
            check(rename != nullptr && !rename->isVisible(),
                  "the window has a rename box and it starts hidden");
            if (rename != nullptr)
            {
                const juce::Rectangle<int> before = box->getBounds();
                const juce::Point<float> where = box->getLocalBounds().toFloat().getCentre();
                const juce::MouseEvent secondPress(
                    juce::Desktop::getInstance().getMainMouseSource(), where,
                    juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, box,
                    box, juce::Time::getCurrentTime(), where, juce::Time::getCurrentTime(), 2,
                    false);
                editor.pressListenerForCheck().mouseDoubleClick(secondPress);
                check(rename->isVisible(),
                      "a second press on the program box opens the rename");
                check(rename->getBounds() == box->getBounds() && box->getBounds() == before,
                      "the rename sits on the program box and widens nothing");
                check(rename->getText() == "Init", "the rename holds the row's own name");

                rename->setText("Key Row", juce::dontSendNotification);
                rename->keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
                for (int attempt = 0; attempt < 100 && box->getText() != "Key Row";
                     ++attempt)
                {
                    messages.runDispatchLoopUntil(10);
                }
                check(processor.getProgramName(0) == "Key Row",
                      "Return commits the typed name");
                check(box->getText() == "Key Row", "the box shows the committed name");
                check(!rename->isVisible(), "the rename closes when the name is committed");

                editor.pressListenerForCheck().mouseDoubleClick(secondPress);
                rename->setText("Thrown Away", juce::dontSendNotification);
                rename->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
                messages.runDispatchLoopUntil(50);
                check(!rename->isVisible() && processor.getProgramName(0) == "Key Row",
                      "Escape abandons the typed name");

                // The row is given its own name back through the same box, so the blocks below
                // look rows up by name again.
                editor.pressListenerForCheck().mouseDoubleClick(secondPress);
                rename->setText({}, juce::dontSendNotification);
                rename->keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
                messages.runDispatchLoopUntil(50);
                check(processor.getProgramName(0) == "Init",
                      "an empty name gives the row its own back");
            }

            // The browser's words (3.2): a second press on the preset name lays the same kind
            // of box over it, and Return leaves the words in charge of the arrows.
            auto* const presetName =
                dynamic_cast<juce::TextButton*>(editor.findChildWithID("presetName"));
            auto* const filter =
                dynamic_cast<juce::TextEditor*>(editor.findChildWithID("presetFilterEdit"));
            if (presetName != nullptr && filter != nullptr)
            {
                const juce::Point<float> nameCentre =
                    presetName->getLocalBounds().toFloat().getCentre();
                const juce::MouseEvent namePress(
                    juce::Desktop::getInstance().getMainMouseSource(), nameCentre,
                    juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                    presetName, presetName, juce::Time::getCurrentTime(), nameCentre,
                    juce::Time::getCurrentTime(), 2, false);
                editor.pressListenerForCheck().mouseDoubleClick(namePress);
                check(filter->isVisible() && filter->getBounds() == presetName->getBounds(),
                      "a second press on the preset name lays its box on the name");

                filter->setText("#nomatch", juce::dontSendNotification);
                filter->keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
                for (int attempt = 0;
                     attempt < 100 && presetName->getButtonText() != "No match"; ++attempt)
                {
                    messages.runDispatchLoopUntil(10);
                }
                check(!filter->isVisible() && !presetName->isEnabled(),
                      "Return takes the words and leaves no row to show");

                // The words are the browser's from then on: the same press opens on them, so a
                // search survives closing the box and adding to it.
                editor.beginPresetFilter();
                check(filter->getText() == "#nomatch",
                      "the words are kept for the next press");

                // Empty words show the folder again: the filter is a view, never a change.
                editor.beginPresetFilter();
                filter->setText({}, juce::dontSendNotification);
                filter->keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
                messages.runDispatchLoopUntil(50);
                check(!filter->isVisible() && presetName->getButtonText() != "No match",
                      "empty words show the folder again");

                // The right press marks (3.2): the name takes a star, the same press clears it,
                // and the folder's index holds the mark. The library is a folder the check
                // writes, because the machine's own preset folder may hold nothing.
                const juce::File markFolder =
                    juce::File::getSpecialLocation(juce::File::tempDirectory)
                        .getChildFile("MorphFX-favourite-check");
                markFolder.deleteRecursively();
                markFolder.createDirectory();
                markFolder.getChildFile("Marked.mfxp")
                    .replaceWithText(processor.presetAsJson());
                editor.setPresetFolder(markFolder);
                check(presetName->getButtonText() == "Marked" && presetName->isEnabled(),
                      "the strip names the row of the folder it was given");

                // A filtered strip says the words it is showing (3.2), in the name and in the
                // tooltip, so a row a search found never looks like the whole folder.
                editor.beginPresetFilter();
                filter->setText("mar", juce::dontSendNotification);
                filter->keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
                messages.runDispatchLoopUntil(50);
                check(presetName->getButtonText() == "mar: Marked" &&
                          presetName->getTooltip().contains("mar"),
                      "a filtered strip says which words it is showing");

                // The words go again, so the mark's own facts read the plain name.
                editor.beginPresetFilter();
                filter->setText({}, juce::dontSendNotification);
                filter->keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
                messages.runDispatchLoopUntil(50);
                check(presetName->getButtonText() == "Marked",
                      "cleared words put the row back under its own name");

                // A right press on a control waits for the next CC (4.1), and the same press
                // again takes a CC away. The dial is found by the id it carries, so the check
                // names the control the way the window does.
                const juce::String aDelayId = PluginProcessor::programParameterId(
                    MorphFX::ParameterId::DelayTimeAMs, 'a');
                auto* const dial =
                    dynamic_cast<juce::Slider*>(editor.findChildWithID(aDelayId));
                if (dial != nullptr)
                {
                    const juce::Point<float> dialCentre =
                        dial->getLocalBounds().toFloat().getCentre();
                    const juce::MouseEvent dialPress(
                        juce::Desktop::getInstance().getMainMouseSource(), dialCentre,
                        juce::ModifierKeys::rightButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                        dial, dial, juce::Time::getCurrentTime(), dialCentre,
                        juce::Time::getCurrentTime(), 1, false);
                    editor.pressListenerForCheck().mouseDown(dialPress);
                    check(processor.learnTarget() == aDelayId,
                          "a right press on a dial waits for the next CC");
                    // The wait is visible (4.1): the line at the foot names the control, so a
                    // press that worked cannot look like a press that missed.
                    check(learnStatusText(editor) == "Waiting for a CC: Delay A",
                          "the window says which control waits for a CC");
                    // A CC from the host ends the wait, and the line then names it. The
                    // message goes through processBlock rather than bindCc, because the
                    // plugin takes the first CC after a press and only that path ends it.
                    {
                        juce::AudioBuffer<float> block(2, 256);
                        block.clear();
                        juce::MidiBuffer midi;
                        midi.addEvent(juce::MidiMessage::controllerEvent(1, 23, 100), 0);
                        processor.processBlock(block, midi);
                    }
                    // The CC is written on the message thread and the line follows on the
                    // editor's next tick, so the loop waits for the fact: a fixed 150 ms ran
                    // ahead of the handler on a loaded Mac and failed the second line only.
                    for (int attempt = 0;
                         attempt < 100 && learnStatusText(editor) != "CC 23: Delay A";
                         ++attempt)
                    {
                        messages.runDispatchLoopUntil(10);
                    }
                    check(processor.ccForParameter(aDelayId) == 23,
                          "a CC from the host teaches the armed control");
                    check(learnStatusText(editor) == "CC 23: Delay A",
                          "the window names the CC a control took");
                    editor.pressListenerForCheck().mouseDown(dialPress);
                    check(processor.ccForParameter(aDelayId) == -1,
                          "a right press takes its CC away");
                    check(learnStatusText(editor).isEmpty(),
                          "a CC taken away leaves the line empty");
                }

                const juce::MouseEvent rightPress(
                    juce::Desktop::getInstance().getMainMouseSource(), nameCentre,
                    juce::ModifierKeys::rightButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                    presetName, presetName, juce::Time::getCurrentTime(), nameCentre,
                    juce::Time::getCurrentTime(), 1, false);
                editor.pressListenerForCheck().mouseDown(rightPress);
                check(presetName->getButtonText() == "* Marked",
                      "a right press marks the row and shows a star");
                check(PluginProcessor::filterPresetEntries(
                          PluginProcessor::listPresetsIn(markFolder), "*")
                              .size() == 1,
                      "the mark is kept in the folder's index");

                editor.pressListenerForCheck().mouseDown(rightPress);
                check(presetName->getButtonText() == "Marked",
                      "a second right press clears the mark");
                check(PluginProcessor::filterPresetEntries(
                          PluginProcessor::listPresetsIn(markFolder), "*")
                          .empty(),
                      "the cleared mark leaves the index");

                markFolder.deleteRecursively();
                editor.setPresetFolder(PluginProcessor::presetFolder());
                check(presetName->getButtonText() != "* Marked",
                      "the strip reads the player's folder again");
            }

            // With only the 18 factory rows, Delete belongs to the box (3.1): the editor does
            // not take it, and the pair and the list stay as they were.
            editor.focusControlWithId("programChoice");
            juce::MemoryBlock beforeDelete;
            processor.getStateInformation(beforeDelete);
            check(!editor.keyPressed(juce::KeyPress(juce::KeyPress::deleteKey)),
                  "Delete on a factory row is not taken");
            juce::MemoryBlock afterDelete;
            processor.getStateInformation(afterDelete);
            check(afterDelete == beforeDelete && box->getNumItems() == programCount &&
                      box->getText() == "Init",
                  "Delete on a factory row changes nothing");

            // The press that opens the name box, built here because the block below needs it
            // outside the factory row's scope.
            const auto openRename = [&]() {
                const juce::Point<float> centre = box->getLocalBounds().toFloat().getCentre();
                const juce::MouseEvent press(
                    juce::Desktop::getInstance().getMainMouseSource(), centre,
                    juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, box,
                    box, juce::Time::getCurrentTime(), centre, juce::Time::getCurrentTime(), 2,
                    false);
                editor.pressListenerForCheck().mouseDoubleClick(press);
            };

            // A document names a row of the player's own (3.1): saving the pair adds one row
            // beside the 18 this build ships, on the document's name. A row is named by any
            // document, so the check writes to the temp folder and a machine with no preset
            // folder still measures the row.
            const juce::File userFolder =
                juce::File::getSpecialLocation(juce::File::tempDirectory);
            const juce::File userDocument = userFolder.getChildFile("My Row.mfxp");
            userDocument.deleteFile();
            juce::String userError;
            // The pair as it stands before a document names it, so the row can be ended and the
            // state compared with this one.
            juce::MemoryBlock beforeRow;
            processor.getStateInformation(beforeRow);
            const bool userWritten = processor.savePresetToFile(userDocument, userError);
            for (int attempt = 0; attempt < 100 && box->getNumItems() != programCount + 1;
                 ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
            check(userWritten && box->getNumItems() == programCount + 1 &&
                      box->getItemText(programCount) == "My Row",
                  "a saved document adds a row to the box");

            // The same press renames the player's row (3.1): the box names the row it shows,
            // which is the document's while one is listed. An empty name leaves it, because
            // the row belongs to the document and only another way in ends it.
            openRename();
            check(rename->isVisible() && rename->getText() == "My Row",
                  "a second press opens the player's row under its name");
            rename->setText("Kept Row", juce::dontSendNotification);
            rename->keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
            for (int attempt = 0; attempt < 100 && box->getText() != "Kept Row"; ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
            check(processor.userRowName() == "Kept Row" && box->getText() == "Kept Row",
                  "the player's row keeps the name typed over it");
            check(processor.getProgramName(0) == "Init",
                  "renaming the player's row leaves the program rows alone");

            openRename();
            rename->setText({}, juce::dontSendNotification);
            rename->keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
            messages.runDispatchLoopUntil(50);
            check(processor.userRowName() == "Kept Row",
                  "an empty name leaves the player's row as it was");

            // Delete ends the row (3.1), and the pair plays on: the state after the row goes
            // is the state the pair had before a document named it, byte for byte.
            editor.focusControlWithId("programChoice");
            check(editor.keyPressed(juce::KeyPress(juce::KeyPress::deleteKey)) &&
                      processor.userRowName().isEmpty(),
                  "Delete ends the player's row");
            for (int attempt = 0; attempt < 100 && box->getNumItems() != programCount;
                 ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
            check(box->getNumItems() == programCount && box->getText() == "Init",
                  "the box names the program again");
            juce::MemoryBlock afterRow;
            processor.getStateInformation(afterRow);
            check(afterRow == beforeRow, "the pair plays on after its row goes");

            // The row is added back, so the factory row's own check still has one to take away.
            processor.savePresetToFile(userDocument, userError);
            for (int attempt = 0; attempt < 100 && box->getNumItems() != programCount + 1;
                 ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
            processor.setCurrentProgram(0);
            for (int attempt = 0; attempt < 100 && box->getNumItems() != programCount;
                 ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
            check(box->getNumItems() == programCount,
                  "a factory row takes the document's row away");
            userDocument.deleteFile();
        }
    }

    // A user row's pair comes back with its name (3.1): the document writes the sound, the
    // state carries the name, and a fresh instance that reads the state has both. The row sits
    // beside the 18 rows, not in place of one.
    {
        const juce::File folder =
            juce::File::getSpecialLocation(juce::File::tempDirectory);
        const juce::File document = folder.getChildFile("Kept Row.mfxp");
        document.deleteFile();
        processor.setCurrentProgram(1);  // Slapback, 120 ms at the A end
        juce::String writtenWhy;
        const bool written = processor.savePresetToFile(document, writtenWhy);
        juce::MemoryBlock rowState;
        processor.getStateInformation(rowState);
        PluginProcessor owner;
        owner.setStateInformation(rowState.getData(), static_cast<int>(rowState.getSize()));
        check(written && processor.userRowName() == "Kept Row",
              "a saved document names the row");
        check(owner.userRowName() == "Kept Row", "the user row survives save and reopen");
        check(sameValue(parameterValue(owner, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a')),
              "the user row returns its pair after a reopen");
        check(owner.getNumPrograms() == programCount, "the user row sits beside the 18 rows");

        // The row is the window's, not the host's (3.1): the two calls a host makes for its
        // program list - getNumPrograms() and getProgramName() - still answer with the 18
        // factory rows while a document names the pair. VST3 gives a host no way to learn of a
        // row added later, so a host list that grew would go stale in the next instance; the
        // row stays where it can be read, in the window.
        check(processor.getNumPrograms() == programCount &&
                  processor.getProgramName(programCount).isEmpty() &&
                  processor.getProgramName(programCount - 1) == "Fractal",
              "a user row stays out of the host's program list");

        // Three other ways in end the document's row (3.1), because the pair is then not the
        // document's: a two-file pair, a scramble and one end's import.
        const auto nameRow = [&](const juce::String& name) {
            const juce::File file = folder.getChildFile(name + ".mfxp");
            file.deleteFile();
            juce::String why;
            return processor.savePresetToFile(file, why) ? file : juce::File();
        };
        const juce::File first = nameRow("Row A");
        const juce::File second = nameRow("Row B");
        check(first.existsAsFile() && second.existsAsFile() &&
                  processor.userRowName() == "Row B",
              "the latest saved document names the row");

        // The same rule when a whole document is read back: its file names the row.
        processor.setCurrentProgram(0);
        juce::String loadWhy;
        check(processor.loadPresetFromFile(second, loadWhy) &&
                  processor.userRowName() == "Row B",
              "a whole document names the row when it is read");

        juce::String pairWhy;
        check(processor.applyPresetPair(first.loadFileAsString(), second.loadFileAsString(),
                                        pairWhy) &&
                  processor.userRowName().isEmpty(),
              "a two-file pair takes the user row away");

        nameRow("Row C");
        processor.scramble(7u);
        check(processor.userRowName().isEmpty(), "a scramble takes the user row away");

        // A one-end document is one end's sound, so the pair is no longer any document's.
        const juce::File oneEnd = folder.getChildFile("Row End.mfxp");
        oneEnd.deleteFile();
        juce::String endWriteWhy;
        const bool endWritten = processor.saveEndToFile(oneEnd, 'a', endWriteWhy);
        nameRow("Row D");
        juce::String endWhy;
        check(endWritten && processor.loadPresetFromFile(oneEnd, endWhy, 'a') &&
                  processor.userRowName().isEmpty(),
              "a one-end import takes the user row away");
        oneEnd.deleteFile();

        processor.setCurrentProgram(0);
        document.deleteFile();
        first.deleteFile();
        second.deleteFile();
    }

    // Keyboard access (K1 to K3, docs/Keyboard-Access.md). The window has to be usable with no
    // mouse: a stop in reading order, a ring that shows which one, and keys that move a value.
    //
    // A lambda, not a block: main's frame already sits near the 1 MB stack, and a scope adds
    // nothing to the frame it lives in. The first version of this check was a block and the
    // program died with a stack overflow before printing a line. The editor is on the heap for
    // the reason the lane check gives: one is 166 KB.
    const auto keyboardChecks = [&processor, &check]() {
        const auto owned = std::make_unique<PluginEditor>(processor);
        PluginEditor& editor = *owned;

        // The keyboard's one line (K9) is the window's first state, so it is read before any
        // key: the first key that works takes it away.
        auto* const keyHint = dynamic_cast<juce::Label*>(editor.findChildWithID("keyHint"));
        // The learn line sits on that strip too (4.1), and so does the recall's (9.3), so
        // neither is a control the line has to clear: they share the foot of the window by
        // design.
        auto* const learnLine =
            dynamic_cast<juce::Label*>(editor.findChildWithID("learnStatus"));
        auto* const recallLine =
            dynamic_cast<juce::Label*>(editor.findChildWithID("programChanged"));
        std::printf("key hint: %s | tooltip: %s\n",
                    keyHint != nullptr ? keyHint->getText().toRawUTF8() : "<none>",
                    keyHint != nullptr ? keyHint->getTooltip().toRawUTF8() : "<none>");
        check(keyHint != nullptr && keyHint->isVisible() &&
                  keyHint->getText().contains("Tab") &&
                  keyHint->getText().contains("Alt+1") &&
                  keyHint->getText().contains("Alt+5"),
              "the window opens with the keyboard's one line");
        check(keyHint != nullptr && keyHint->getTooltip().containsIgnoreCase("keyboard") &&
                  keyHint->getTooltip().containsIgnoreCase("user guide"),
              "the line's tooltip says where the keys are written down");

        // The line's clearance: nothing in the window may sit under it, and the nearest thing
        // is the Modern page's bottom row. Every leaf is one number - the lowest bottom - so
        // the five pages are read in the one measurement, and a page cannot quietly grow into
        // the line, whether it is showing or not. Equality is not enough: the first version
        // sat flush on that row.
        const juce::Rectangle<int> lineArea =
            keyHint != nullptr ? editor.getLocalArea(keyHint, keyHint->getLocalBounds())
                               : juce::Rectangle<int>();
        juce::Component* lowest = nullptr;
        juce::Rectangle<int> lowestArea;
        std::function<void(juce::Component&)> visit;
        visit = [&](juce::Component& node) {
            for (juce::Component* const child : node.getChildren())
            {
                if (child == nullptr || child == keyHint || child == learnLine ||
                    child == recallLine)
                {
                    continue;
                }
                if (child->getNumChildComponents() == 0)
                {
                    const juce::Rectangle<int> bounds =
                        editor.getLocalArea(child, child->getLocalBounds());
                    if (lowest == nullptr || bounds.getBottom() > lowestArea.getBottom())
                    {
                        lowest = child;
                        lowestArea = bounds;
                    }
                }
                visit(*child);
            }
        };
        visit(editor);
        std::printf("key line: top %d, lowest control %s at %d, daylight %d\n",
                    lineArea.getY(),
                    lowest != nullptr ? lowest->getComponentID().toRawUTF8() : "<none>",
                    lowestArea.getBottom(), lineArea.getY() - lowestArea.getBottom());
        check(keyHint != nullptr && lowest != nullptr &&
                  lineArea.getY() >= lowestArea.getBottom() + 2,
              "the key line clears every control by 2 px");
        const int lineHeight = keyHint != nullptr ? keyHint->getHeight() : 0;
        const float lineFont = keyHint != nullptr ? keyHint->getFont().getHeight() : 0.0f;
        std::printf("key line: height %d, font %.1f\n", lineHeight, lineFont);
        check(keyHint != nullptr && lineHeight >= lineFont,
              "the line's font fits its height, so no letter is cut");

        // The order is measured, not named: six stops, each printed with the corner it sits at,
        // and every step has to move right on its row or down to the next one.
        const juce::String first = editor.focusedControlId();
        juce::String order;
        juce::Point<int> previous{-1, -1};
        bool readingOrder = true;
        for (int step = 0; step < 6; ++step)
        {
            if (step > 0 && !editor.keyPressed(juce::KeyPress(juce::KeyPress::tabKey)))
            {
                readingOrder = false;
                break;
            }
            juce::Component* const stop = editor.findChildWithID(editor.focusedControlId());
            if (stop == nullptr)
            {
                readingOrder = false;
                break;
            }
            const juce::Rectangle<int> area = editor.getLocalArea(stop, stop->getLocalBounds());
            const juce::Point<int> here{area.getX(), area.getY()};
            order << (order.isEmpty() ? "" : ", ") << editor.focusedControlId() << " @"
                  << here.x << "," << here.y;
            readingOrder = readingOrder &&
                           (here.y > previous.y ||
                            (here.y == previous.y && here.x >= previous.x));
            previous = here;
        }
        std::printf("focus order: %s\n", order.toRawUTF8());
        check(readingOrder, "six stops follow reading order");
        check(previous.y < 80, "the walk starts in the window's top rows");
        check(keyHint != nullptr && !keyHint->isVisible(),
              "a key that works takes the one line away");

        // The backward step from where the walk ended lands on the stop before it.
        const juce::String sixth = editor.focusedControlId();
        check(editor.keyPressed(juce::KeyPress(juce::KeyPress::tabKey)) &&
                  editor.keyPressed(juce::KeyPress(juce::KeyPress::tabKey,
                                                   juce::ModifierKeys::shiftModifier, 0)) &&
                  editor.focusedControlId() == sixth,
              "Shift-Tab returns from a stop to the one before it");

        check(editor.focusControlWithId(first),
              "the keyboard can be put back on the first stop");
        check(editor.keyPressed(juce::KeyPress(juce::KeyPress::tabKey,
                                                juce::ModifierKeys::shiftModifier, 0)) &&
                  editor.focusedControlId() != first,
              "Shift-Tab at the first stop wraps to the last");
        check(editor.keyPressed(juce::KeyPress(juce::KeyPress::tabKey)) &&
                  editor.focusedControlId() == first,
              "Tab at the last stop wraps to the first");

        auto* const delay = dynamic_cast<juce::Slider*>(editor.findChildWithID(
            PluginProcessor::programParameterId(MorphFX::ParameterId::DelayTimeAMs, 'a')));
        check(delay != nullptr, "the editor has the A delay control");
        check(editor.focusControlWithId("a0"), "the keyboard can be put on a named control");

        if (delay != nullptr)
        {
            // The ring, read from a picture: the focus colour only inside the focused control.
            const auto ringPixels = [&editor](juce::Rectangle<int> area) {
                // The same offscreen paint the page check uses, rather than
                // createComponentSnapshot(): that call builds its own graphics context, and
                // this console process has no desktop.
                juce::Image image(juce::Image::ARGB, editor.getWidth(), editor.getHeight(),
                                  true, juce::SoftwareImageType());
                juce::Graphics g(image);
                editor.paintEntireComponent(g, true);
                int count = 0;
                for (int y = area.getY(); y < area.getBottom(); ++y)
                {
                    for (int x = area.getX(); x < area.getRight(); ++x)
                    {
                        if (!image.getBounds().contains(x, y))
                        {
                            continue;
                        }
                        const juce::Colour colour = image.getPixelAt(x, y);
                        if (colour.getRed() > 200 && colour.getGreen() > 150 &&
                            colour.getBlue() < 120)
                        {
                            ++count;
                        }
                    }
                }
                return count;
            };
            const juce::Rectangle<int> delayArea =
                editor.getLocalArea(delay, delay->getLocalBounds()).expanded(3);
            const int withRing = ringPixels(delayArea);
            editor.focusControlWithId("effectOn");
            const int withoutRing = ringPixels(delayArea);
            std::printf("focus ring: %d pixels on the focused control, %d after moving on\n",
                        withRing, withoutRing);
            check(withRing > 100 && withoutRing == 0,
                  "the ring is drawn on the focused control and nowhere else");

            // The keys a hand would use on a rotary. The arrows are the slider's own step, so
            // they are sent to it; the keys it refuses reach the editor, as a host delivers
            // them through the parent chain.
            editor.focusControlWithId("a0");
            const double start = delay->getValue();
            const bool plain = delay->keyPressed(juce::KeyPress(juce::KeyPress::upKey));
            const double afterPlain = delay->getValue();
            const bool coarse = editor.keyPressed(juce::KeyPress(
                juce::KeyPress::upKey, juce::ModifierKeys::shiftModifier, 0));
            const double afterCoarse = delay->getValue();
            check(plain && afterPlain > start, "an arrow steps the focused rotary up");
            check(coarse && (afterCoarse - afterPlain) >= 9.0 * (afterPlain - start),
                  "Shift and an arrow take ten steps");

            const bool home = editor.keyPressed(juce::KeyPress(juce::KeyPress::homeKey));
            const bool atMinimum =
                sameValue(static_cast<float>(delay->getValue()),
                          static_cast<float>(delay->getMinimum()));
            const bool end = editor.keyPressed(juce::KeyPress(juce::KeyPress::endKey));
            const bool atMaximum =
                sameValue(static_cast<float>(delay->getValue()),
                          static_cast<float>(delay->getMaximum()));
            check(home && atMinimum, "Home puts the rotary at its minimum");
            check(end && atMaximum, "End puts the rotary at its maximum");

            const bool page = editor.keyPressed(juce::KeyPress(juce::KeyPress::pageDownKey));
            const double tenth = delay->getRange().getLength() / 10.0;
            std::printf("page down: %.2f ms below the top (a tenth is %.2f)\n",
                        delay->getMaximum() - delay->getValue(), tenth);
            check(page && std::abs(delay->getMaximum() - delay->getValue() - tenth) < 0.5,
                  "Page Down takes a tenth of the range");

            // The editor's own keys do not touch a control that carries a host's modifiers.
            const double before = delay->getValue();
            check(!editor.keyPressed(juce::KeyPress(juce::KeyPress::upKey,
                                                    juce::ModifierKeys::ctrlModifier, 0)) &&
                      sameValue(static_cast<float>(delay->getValue()),
                                static_cast<float>(before)),
                  "a host's Ctrl and an arrow is left alone");
        }

        // K4: Alt and a digit show one page and put the keyboard on its first control. The
        // three pages are checked first and the Classic panels last, from another page, so the
        // classic key is a real move rather than a key on the page already up.
        const auto pressPageKey = [&editor](char digit) {
            return editor.keyPressed(juce::KeyPress(static_cast<int>(digit),
                                                    juce::ModifierKeys::altModifier, 0));
        };
        // JUCE's findChildWithID() reads one level of children only, and a page's controls are
        // its own children, so the check walks the tree itself.
        std::function<juce::Component*(juce::Component&, const juce::String&)> findByID;
        findByID = [&findByID](juce::Component& node, const juce::String& id)
            -> juce::Component* {
            if (node.getComponentID() == id)
            {
                return &node;
            }
            for (juce::Component* const child : node.getChildren())
            {
                if (child != nullptr)
                {
                    if (juce::Component* const found = findByID(*child, id))
                    {
                        return found;
                    }
                }
            }
            return nullptr;
        };
        const auto areaShown = [&editor, &findByID](const char* id) {
            const juce::Component* const area = findByID(editor, id);
            return area != nullptr && area->isVisible();
        };
        // The panels and the three pages share one area, so a stop inside it is on the surface
        // showing: the page's own component holds its controls, and the panels are laid out in
        // the same rectangle.
        // Up to the editor, not past it: this console run has no window, so the editor's own
        // visible flag is false and its children would all read as hidden.
        const auto shown = [&editor](const juce::Component* c) {
            for (; c != nullptr && c != &editor; c = c->getParentComponent())
            {
                if (!c->isVisible())
                {
                    return false;
                }
            }
            return true;
        };
        const auto insideArea = [&editor, &findByID, &shown](const char* id) {
            const juce::Component* const area = findByID(editor, id);
            juce::Component* const stop = findByID(editor, editor.focusedControlId());
            if (area == nullptr || stop == nullptr || !shown(stop))
            {
                return false;
            }
            const juce::Rectangle<int> outer =
                editor.getLocalArea(area, area->getLocalBounds());
            return outer.contains(editor.getLocalArea(stop, stop->getLocalBounds()));
        };

        juce::String pageLands;
        const auto pageReport = [&](char digit, const char* areaId, bool wantShown) {
            const bool pressed = pressPageKey(digit);
            const bool shownNow = areaShown(areaId);
            const bool inside = insideArea(areaId);
            pageLands << (pageLands.isEmpty() ? "" : ", ") << digit << " -> "
                      << editor.focusedControlId() << (inside ? "" : " (outside)");
            return pressed && shownNow == wantShown && inside;
        };

        const bool routingKey = pageReport('2', "matrixPageArea", true);
        const bool modernKey = pageReport('3', "modernPageArea", true);
        const bool sequencerKey = pageReport('4', "sequencerPageArea", true);
        const bool liveKey = pageReport('5', "livePageArea", true);
        const bool classicKey = pageReport('1', "matrixPageArea", false);
        std::printf("page keys: %s\n", pageLands.toRawUTF8());
        check(routingKey, "Alt and 2 show the routing page and land inside it");
        check(modernKey, "Alt and 3 show the Modern page and land inside it");
        check(sequencerKey, "Alt and 4 show the sequencer page and land inside it");
        check(liveKey, "Alt and 5 show the Live page and land inside it");
        check(classicKey, "Alt and 1 show the Classic panels and land inside them");

        // A Mac types another character with Option and a digit - an inverted exclamation mark
        // for 1, one each for 2 to 4, and an infinity sign for 5 - so a check cannot assume a
        // page key hands over a digit. Those characters name the five pages too, and the checks
        // after this one start where the digits left the window: on Classic.
        const auto optionPress = [&editor](juce::juce_wchar typed) {
            const juce::KeyPress press(static_cast<int>(typed),
                                       juce::ModifierKeys::altModifier, typed);
            return editor.keyPressed(press);
        };
        const juce::juce_wchar optionForms[] = {0x00a1, 0x2122, 0x00a3, 0x00a2, 0x221e};
        const char* const optionAreas[] = {nullptr, "matrixPageArea", "modernPageArea",
                                           "sequencerPageArea", "livePageArea"};
        bool optionPages = true;
        juce::String optionLands;
        for (int page = 0; page < 5; ++page)
        {
            const bool pressed = optionPress(optionForms[page]);
            const bool on = page == 0 ? !areaShown("matrixPageArea") &&
                                            !areaShown("modernPageArea") &&
                                            !areaShown("sequencerPageArea") &&
                                            !areaShown("livePageArea")
                                      : areaShown(optionAreas[page]);
            optionLands << (page == 0 ? "" : ", ") << page << " -> "
                        << editor.focusedControlId();
            optionPages = optionPages && pressed && on;
        }
        optionPages = optionPress(optionForms[0]) && optionPages;
        std::printf("option page keys: %s\n", optionLands.toRawUTF8());
        check(optionPages, "the page keys work when Option hands over another character");

        // The digit carries a host's modifier in this check: the page stays and the keyboard
        // does not move, because a host that keeps the key is not to be fought (K8).
        const juce::String beforeCtrl = editor.focusedControlId();
        check(!editor.keyPressed(juce::KeyPress('3', juce::ModifierKeys::ctrlModifier, 0)) &&
                  editor.focusedControlId() == beforeCtrl &&
                  !areaShown("modernPageArea"),
              "a host's Ctrl with a digit is left alone");

        // Tab after a page change (K1 and K4): the list of stops is rebuilt on every step, so
        // the walk follows the page showing. Each page is walked with Tab alone, from the first
        // control its key lands on, and the walk must visit every control the page holds: the
        // panels and the pages share one area, so the area tells which stops belong to it.
        const auto focusableInside = [&](const char* areaId) {
            const juce::Component* const area = findByID(editor, areaId);
            if (area == nullptr)
            {
                return 0;
            }
            const juce::Rectangle<int> outer =
                editor.getLocalArea(area, area->getLocalBounds());
            int count = 0;
            std::function<void(juce::Component&)> walk;
            walk = [&walk, &count, &editor, &outer, &shown](juce::Component& node) {
                for (juce::Component* const child : node.getChildren())
                {
                    if (child == nullptr || !child->isVisible() || !child->isEnabled())
                    {
                        continue;
                    }
                    if (child->getWantsKeyboardFocus() && shown(child) &&
                        outer.contains(editor.getLocalArea(child, child->getLocalBounds())))
                    {
                        ++count;
                    }
                    walk(*child);
                }
            };
            walk(editor);
            return count;
        };
        const auto tabWalk = [&editor, &insideArea](const char* areaId) {
            int visited = 0;
            while (insideArea(areaId) && visited < 200)
            {
                ++visited;
                if (!editor.keyPressed(juce::KeyPress(juce::KeyPress::tabKey)))
                {
                    break;
                }
            }
            return visited;
        };
        const auto walkPage = [&](char digit, const char* name) {
            pressPageKey(digit);
            const int expected = focusableInside("matrixPageArea");
            const int visited = tabWalk("matrixPageArea");
            std::printf("tab walk on %s: %d of %d controls\n", name, visited, expected);
            return expected > 0 && visited == expected;
        };
        check(walkPage('1', "Classic"), "Tab reaches every control on the Classic panels");
        check(walkPage('2', "routing"), "Tab reaches every control on the routing page");
        check(walkPage('3', "Modern"), "Tab reaches every control on the Modern page");
        check(walkPage('4', "sequencer"), "Tab reaches every control on the sequencer page");
        check(walkPage('5', "Live"), "Tab reaches every control on the Live page");

        // A hidden page holds no stops: with the panels up, every control on the Modern page is
        // refused, which is the same list the Tab walk reads.
        pressPageKey('1');
        int hiddenReachable = 0;
        if (juce::Component* const modernArea = findByID(editor, "modernPageArea"))
        {
            std::function<void(juce::Component&)> walk;
            walk = [&walk, &hiddenReachable, &editor](juce::Component& node) {
                for (juce::Component* const child : node.getChildren())
                {
                    if (child == nullptr || !child->isVisible() ||
                        !child->getWantsKeyboardFocus())
                    {
                        continue;
                    }
                    if (editor.focusControlWithId(child->getComponentID()))
                    {
                        ++hiddenReachable;
                    }
                    walk(*child);
                }
            };
            walk(*modernArea);
        }
        std::printf("hidden Modern controls the keyboard can reach: %d\n", hiddenReachable);
        check(hiddenReachable == 0, "a hidden page's controls are not stops");

        // One full cycle of Tab: every stop it lands on is on a surface showing, and the walk
        // comes back to where it started.
        pressPageKey('3');
        const juce::String cycleStart = editor.focusedControlId();
        int cycle = 0;
        bool everyStopShown = true;
        do
        {
            const juce::Component* const stop = findByID(editor, editor.focusedControlId());
            everyStopShown = everyStopShown && stop != nullptr && shown(stop);
            ++cycle;
        } while (editor.keyPressed(juce::KeyPress(juce::KeyPress::tabKey)) &&
                 editor.focusedControlId() != cycleStart && cycle < 400);
        std::printf("tab cycle: %d stops, all on a shown surface=%d\n", cycle,
                    everyStopShown ? 1 : 0);
        check(everyStopShown && editor.focusedControlId() == cycleStart,
              "a full cycle of Tab lands on no hidden control");

        // A press moves the keyboard's stop (K1), through the listener that hears every press
        // in the window. A mouse event needs a window, so the check builds one and calls the
        // listener by hand: the same call JUCE makes for a press on this control.
        pressPageKey('1');
        auto* const pressedDelay = dynamic_cast<juce::Slider*>(findByID(
            editor,
            PluginProcessor::programParameterId(MorphFX::ParameterId::DelayTimeAMs, 'a')));
        const auto pressOn = [&editor](juce::Component* target) {
            if (target == nullptr)
            {
                return false;
            }
            const juce::Point<float> where = target->getLocalBounds().toFloat().getCentre();
            const juce::MouseEvent event(juce::Desktop::getInstance().getMainMouseSource(),
                                         where, juce::ModifierKeys::leftButtonModifier, 1.0f,
                                         0.0f, 0.0f, 0.0f, 0.0f, target, target,
                                         juce::Time::getCurrentTime(), where,
                                         juce::Time::getCurrentTime(), 1, false);
            editor.pressListenerForCheck().mouseDown(event);
            return true;
        };

        editor.focusControlWithId("effectOn");
        check(pressedDelay != nullptr && pressOn(pressedDelay) &&
                  editor.focusedControlId() == pressedDelay->getComponentID(),
              "a press moves the keyboard's stop to the pressed control");

        // The label is a sibling of the control it names, so the press cannot climb to it. It
        // has to be led there by name, which is the case this check holds in place.
        juce::Component* const delayLabel =
            pressedDelay != nullptr
                ? findByID(editor, pressedDelay->getComponentID() + "Label")
                : nullptr;
        editor.focusControlWithId("effectOn");
        check(delayLabel != nullptr && delayLabel->getParentComponent() != pressedDelay &&
                  pressOn(delayLabel) &&
                  editor.focusedControlId() == pressedDelay->getComponentID(),
              "a press on a label moves the stop to its control");

        // A button and a list from the keys (K5). Return and space press the focused button, a
        // focused list opens with them and walks with the arrows, and the browser's name loads
        // the document under it. Each press is the call a mouse makes, so the message loop is
        // pumped between the key and the fact it is meant to cause.
        const auto pump = [](int ms) {
            juce::MessageManager::getInstance()->runDispatchLoopUntil(ms);
        };
        juce::PopupMenu::dismissAllActiveMenus();

        // The page button is the press this block can make without moving the pair: Return
        // shows the matrix page, space puts the panels back.
        auto* const matrixPageButton =
            dynamic_cast<juce::Button*>(findByID(editor, "matrixPage"));
        check(matrixPageButton != nullptr && editor.focusControlWithId("matrixPage") &&
                  editor.keyPressed(juce::KeyPress(juce::KeyPress::returnKey)),
              "Return is taken by a focused button");
        pump(50);
        check(matrixPageButton != nullptr && matrixPageButton->getToggleState(),
              "Return presses the focused button");
        check(editor.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)),
              "space is taken by a focused button");
        pump(50);
        check(matrixPageButton != nullptr && !matrixPageButton->getToggleState(),
              "space presses the focused button");
        check(!editor.keyPressed(juce::KeyPress(juce::KeyPress::returnKey,
                                                juce::ModifierKeys::ctrlModifier, 0)),
              "a host's Ctrl and Return is left alone");
        pump(20);
        check(matrixPageButton != nullptr && !matrixPageButton->getToggleState(),
              "the key a host owns presses nothing");

        // The program list: an arrow moves the selection, at the list's own step. Return is the
        // list's too, but it opens the list's menu, and a menu needs a window this process has
        // none of: the check stays on the keys that pick.
        auto* const programBox =
            dynamic_cast<juce::ComboBox*>(findByID(editor, "programChoice"));
        const int programWas = processor.getCurrentProgram();
        check(programBox != nullptr && editor.focusControlWithId("programChoice") &&
                  editor.keyPressed(juce::KeyPress(juce::KeyPress::downKey)),
              "an arrow is taken by a focused list");
        pump(50);
        check(processor.getCurrentProgram() != programWas, "an arrow moves the focused list");
        check(editor.keyPressed(juce::KeyPress(juce::KeyPress::upKey)),
              "the other arrow is taken by the list too");
        pump(50);
        check(processor.getCurrentProgram() == programWas,
              "the other arrow walks the list back");

        // The browser's name loads the document under it, from the keys alone, and the arrows
        // walk the folder to it. The check writes one document of its own into a temporary
        // folder and points the browser at it, so a check never writes into the player's own
        // library; the player's folder is restored afterwards.
        const juce::File folder = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                      .getChildFile("MorphFX-keyboard-check");
        folder.deleteRecursively();
        folder.createDirectory();
        editor.setPresetFolder(folder);
        const juce::File document = folder.getChildFile("keyboard-check.mfxp");
        setSide(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', 432.1f);
        const float savedDelay =
            parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a');
        juce::String writtenWhy;
        const bool written = processor.savePresetToFile(document, writtenWhy);
        setSide(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', 111.0f);

        editor.refreshPresetBrowser();
        auto* const presetName = dynamic_cast<juce::Button*>(findByID(editor, "presetName"));
        const int inFolder = static_cast<int>(PluginProcessor::listPresetsIn(folder).size());
        bool onIt = false;
        for (int step = 0; written && presetName != nullptr && step <= inFolder && !onIt;
             ++step)
        {
            onIt = presetName->getButtonText() == document.getFileNameWithoutExtension();
            if (!onIt)
            {
                editor.focusControlWithId("presetNext");
                editor.keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
                pump(20);
            }
        }
        check(onIt, "the arrows walk the folder to the check's document");

        check(editor.focusControlWithId("presetName") &&
                  editor.keyPressed(juce::KeyPress(juce::KeyPress::returnKey)),
              "Return is taken by the browser's name");
        pump(50);
        check(onIt &&
                  sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                            savedDelay),
              "a preset loads with the keys alone");
        document.deleteFile();
        folder.deleteRecursively();
        editor.setPresetFolder(PluginProcessor::presetFolder());

        // A typed value (K6). A digit on the focused rotary opens its value box with that digit
        // in it, and the number the box holds becomes the parameter. The box is the slider's
        // child and not a stop, so the check finds it the way the slider does: the child that
        // is being edited.
        //
        // Return is the box's own commit key, but a process with no window cannot tell it from
        // the label's own commit: a label that does not hold the keyboard focus commits as soon
        // as its text changes, which is what happens here. The check therefore pins the value
        // the plan asks for - the typed delay is the value the parameter holds - and not the
        // key that carried it.
        const auto editingBox = [](juce::Slider* slider) -> juce::Label* {
            if (slider == nullptr)
            {
                return nullptr;
            }
            for (juce::Component* const child : slider->getChildren())
            {
                auto* const label = dynamic_cast<juce::Label*>(child);
                if (label != nullptr && label->isBeingEdited())
                {
                    return label;
                }
            }
            return nullptr;
        };

        // The keys a window delivers carry the character they type, so the check builds them
        // the same way rather than as a bare key code.
        const auto typedKey = [](char character) {
            return juce::KeyPress(character, juce::ModifierKeys(),
                                  static_cast<juce::juce_wchar>(character));
        };

        check(editor.focusControlWithId("a0") && editor.keyPressed(typedKey('5')),
              "a digit is taken by a focused rotary");
        juce::Label* const box = editingBox(delay);
        check(box != nullptr, "the digit opens the value box");
        juce::TextEditor* const entry = box != nullptr ? box->getCurrentTextEditor() : nullptr;
        check(entry != nullptr && entry->getText() == "5",
              "the box holds the digit that opened it");
        if (entry != nullptr)
        {
            entry->keyPressed(typedKey('0'));
            entry->keyPressed(typedKey('5'));
            entry->keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
        }
        pump(50);
        const float typedDelay =
            parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs, 'a');
        std::printf("typed delay: %.2f ms (want 505.00)\n",
                    static_cast<double>(typedDelay));
        check(std::abs(typedDelay - 505.0f) < 0.11f,
              "the typed delay is the value the parameter holds");
        check(box == nullptr || !box->isBeingEdited(),
              "the box closes when the value is taken");

        // Names for a screen reader (K7). Each control answers with a title and a description
        // through JUCE's accessibility handler: the panel's label as the title, which names the
        // end, and the value with the range it sits in as the description. Four controls,
        // because a name that is right on one says nothing about the next.
        // getAccessibilityHandler() answers null in a process with no window, because it wants
        // a window handle, so the check builds the handler a window would build: the same call,
        // one step earlier.
        const auto nameOf = [](juce::Component* control) {
            const auto handler =
                control != nullptr ? control->createAccessibilityHandler() : nullptr;
            return handler != nullptr ? handler->getTitle() : juce::String("<none>");
        };
        const auto descriptionOf = [](juce::Component* control) {
            const auto handler =
                control != nullptr ? control->createAccessibilityHandler() : nullptr;
            return handler != nullptr ? handler->getDescription() : juce::String("<none>");
        };

        auto* const feedbackB = dynamic_cast<juce::Slider*>(findByID(
            editor, PluginProcessor::programParameterId(MorphFX::ParameterId::FeedbackB, 'b')));
        auto* const position = dynamic_cast<juce::Slider*>(findByID(
            editor, PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition)));
        auto* const curve = dynamic_cast<juce::Slider*>(findByID(
            editor, PluginProcessor::parameterId(MorphFX::ParameterId::MorphCurve)));

        std::printf("names: %s | %s | %s | %s\n", nameOf(delay).toRawUTF8(),
                    nameOf(feedbackB).toRawUTF8(), nameOf(position).toRawUTF8(),
                    nameOf(curve).toRawUTF8());
        check(nameOf(delay) == "Delay A (ms)",
              "the A delay's title names the end and its unit");
        check(nameOf(feedbackB) == "Feedback B", "the B feedback's title names the end");
        check(nameOf(position) == "Morph Position", "the position's title names the axis");
        check(nameOf(curve) == "Morph Curve", "the curve's title names the shape");

        // A button and a chooser too, because a name that is right on a rotary says nothing
        // about the other two kinds of control the same change touches.
        auto* const effect = dynamic_cast<juce::Button*>(findByID(editor, "effectOn"));
        auto* const destination = dynamic_cast<juce::ComboBox*>(findByID(
            editor, PluginProcessor::programParameterId(
                        MorphFX::ParameterId::EnvelopeDestination, 'a')));
        std::printf("button: %s | %s\nchooser: %s | %s\n", nameOf(effect).toRawUTF8(),
                    descriptionOf(effect).toRawUTF8(), nameOf(destination).toRawUTF8(),
                    descriptionOf(destination).toRawUTF8());
        check(effect != nullptr && nameOf(effect) == "Effect",
              "the effect switch's title is the word it draws");
        check(effect != nullptr && descriptionOf(effect) == effect->getTooltip(),
              "the effect switch's description is the tooltip the surface wrote");
        check(destination != nullptr && nameOf(destination) == "Envelope Destination",
              "the destination's title is its label");
        check(destination != nullptr &&
                  descriptionOf(destination) ==
                      "One of " + juce::String(destination->getNumItems()) + " choices, now " +
                          destination->getText(),
              "the destination's description names the item and its set");
        if (destination != nullptr)
        {
            // A hand picks the next item. The description must name it at once, not on a timer
            // or at the next read.
            const int before = destination->getSelectedItemIndex();
            destination->setSelectedItemIndex((before + 1) % destination->getNumItems(),
                                              juce::sendNotificationSync);
            std::printf("chooser moved: %s | %s\n", destination->getText().toRawUTF8(),
                        descriptionOf(destination).toRawUTF8());
            check(descriptionOf(destination).endsWith(destination->getText()),
                  "the destination's description follows the item");
        }

        // A list built by hand too: the program list is not made by the page code that names
        // the others, so it is the one that proves the pass reaches the rest (K7).
        auto* const programs = dynamic_cast<juce::ComboBox*>(findByID(editor, "programChoice"));
        std::printf("program list: %s | %s\n", nameOf(programs).toRawUTF8(),
                    descriptionOf(programs).toRawUTF8());
        check(programs != nullptr && nameOf(programs) == "Program",
              "the program list's title is the word its label draws");
        check(programs != nullptr &&
                  descriptionOf(programs) ==
                      "One of " + juce::String(programs->getNumItems()) + " choices, now " +
                          programs->getText(),
              "the program list names the program it is on");
        if (programs != nullptr)
        {
            programs->setSelectedItemIndex(1, juce::sendNotificationSync);
            std::printf("program list moved: %s | %s\n", programs->getText().toRawUTF8(),
                        descriptionOf(programs).toRawUTF8());
            check(descriptionOf(programs).endsWith(programs->getText()),
                  "the program list's description follows the program");

            // A host's program change does not touch the list. The poll moves the list, and it
            // must say the new words too, or a reader behind the window hears the program
            // before last (K7).
            processor.setCurrentProgram(0);
            juce::MessageManager::getInstance()->runDispatchLoopUntil(300);
            std::printf("program list after a host change: %s | %s\n",
                        programs->getText().toRawUTF8(), descriptionOf(programs).toRawUTF8());
            check(programs->getText() == "Init" && descriptionOf(programs).endsWith("Init"),
                  "a host's program change reaches the description");
        }

        // One register box too: it is built by hand like the program list and named by the same
        // pass, so the box that carries both a title and a poll gets a fact (K7).
        auto* const registerA = dynamic_cast<juce::ComboBox*>(findByID(editor, "registerA"));
        // The words the box shows: its item, or the ones it shows with no item. getText() alone
        // is empty then, which is why the placeholder is asked for by name.
        const auto shownWords = [](const juce::ComboBox& box) {
            return box.getText().isNotEmpty() ? box.getText()
                                              : box.getTextWhenNothingSelected();
        };
        std::printf("register A: %s | %s\n", nameOf(registerA).toRawUTF8(),
                    descriptionOf(registerA).toRawUTF8());
        check(registerA != nullptr && nameOf(registerA) == "Register A",
              "the A register box's title names the end");
        check(registerA != nullptr &&
                  descriptionOf(registerA) ==
                      "One of " + juce::String(registerA->getNumItems()) + " choices, now " +
                          shownWords(*registerA),
              "the A register box names the register it is on");
        if (registerA != nullptr)
        {
            registerA->setSelectedItemIndex(0, juce::sendNotificationSync);
            std::printf("register A picked: %s | %s\n", registerA->getText().toRawUTF8(),
                        descriptionOf(registerA).toRawUTF8());
            check(descriptionOf(registerA).endsWith(shownWords(*registerA)),
                  "the A register box's description follows the pick");

            // The reset clears the pairing and the poll puts the box back: the words must come
            // back with it, as the placeholder the box draws, not keep naming the register that
            // is gone and not say "nothing" over a box that says "No register".
            processor.setCurrentProgram(0);
            juce::MessageManager::getInstance()->runDispatchLoopUntil(300);
            std::printf("register A restored: %s | %s\n", shownWords(*registerA).toRawUTF8(),
                        descriptionOf(registerA).toRawUTF8());
            check(shownWords(*registerA) == "No register" &&
                      descriptionOf(registerA).endsWith("No register"),
                  "the words come back when the pairing is cleared");
        }

        // The description carries the value and the range, and follows the value when it moves.
        const juce::String delayWords = descriptionOf(delay);
        std::printf("delay description: %s\n", delayWords.toRawUTF8());
        check(delay != nullptr && delayWords.contains("from") &&
                  delayWords.contains(delay->getTextFromValue(delay->getValue())),
              "the A delay's description carries its value and range");
        if (delay != nullptr)
        {
            delay->setValue(250.0, juce::sendNotificationSync);
            check(descriptionOf(delay).contains(delay->getTextFromValue(250.0)),
                  "the description follows the value");
        }

        // A matrix cell is built by hand as well (K7): the bar is a stop on the routing page,
        // so it must say which pair and which end it belongs to, and the value it carries.
        auto* const cell = dynamic_cast<juce::Slider*>(findByID(editor, "matrixA_0_1"));
        std::printf("matrix cell: %s | %s\n", nameOf(cell).toRawUTF8(),
                    descriptionOf(cell).toRawUTF8());
        check(cell != nullptr && nameOf(cell) == "LFO 1 to LFO Depth (A)",
              "the A cell's title names the pair and the end");
        check(cell != nullptr &&
                  descriptionOf(cell) ==
                      cell->getTextFromValue(cell->getValue()) + ", from -100 to 100",
              "the A cell's description carries its value and its range");
        if (cell != nullptr)
        {
            cell->setValue(25.0, juce::sendNotificationSync);
            std::printf("matrix cell set: %s | %s\n", cell->getTextFromValue(25.0).toRawUTF8(),
                        descriptionOf(cell).toRawUTF8());
            check(descriptionOf(cell) == "25, from -100 to 100",
                  "the cell's description follows the value");
        }

        // The shortcut policy (K8). A host owns Ctrl, Command, the function keys and Alt beyond
        // the five page digits, so no key that carries one is consumed, and plain space stays
        // the host's while the keys are on anything other than a button.
        const auto hostKeys = {
            juce::KeyPress('z', juce::ModifierKeys::ctrlModifier, 0),
            juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0),
            juce::KeyPress('s', juce::ModifierKeys::ctrlModifier, 0),
            juce::KeyPress('v', juce::ModifierKeys::commandModifier, 0),
            juce::KeyPress(juce::KeyPress::F1Key),
            juce::KeyPress(juce::KeyPress::F5Key),
            juce::KeyPress(juce::KeyPress::F12Key),
            juce::KeyPress(juce::KeyPress::F35Key),
            juce::KeyPress(juce::KeyPress::F4Key, juce::ModifierKeys::altModifier, 0),
            juce::KeyPress('6', juce::ModifierKeys::altModifier, 0),
            // Alt with Shift is the host's too: only a lone Alt and a digit shows a page.
            juce::KeyPress('1',
                           juce::ModifierKeys::altModifier | juce::ModifierKeys::shiftModifier,
                           0),
        };
        const auto countEaten = [&editor, &hostKeys](juce::String& first) {
            int count = 0;
            for (const juce::KeyPress& key : hostKeys)
            {
                if (editor.keyPressed(key))
                {
                    ++count;
                    if (first.isEmpty())
                    {
                        first = key.getTextDescription();
                    }
                }
            }
            return count;
        };

        editor.focusControlWithId("a0");
        const double beforeHostKeys = delay->getValue();
        juce::String firstOnRotary;
        const int eatenOnRotary = countEaten(firstOnRotary);
        const bool spaceOnRotary = editor.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey));
        std::printf("host keys, rotary: %d consumed (%s), space=%d, focus %s, moved=%d\n",
                    eatenOnRotary, firstOnRotary.isEmpty() ? "none" : firstOnRotary.toRawUTF8(),
                    spaceOnRotary ? 1 : 0, editor.focusedControlId().toRawUTF8(),
                    sameValue(static_cast<float>(delay->getValue()),
                              static_cast<float>(beforeHostKeys))
                        ? 0
                        : 1);
        check(eatenOnRotary == 0 && !spaceOnRotary && editor.focusedControlId() == "a0" &&
                  sameValue(static_cast<float>(delay->getValue()),
                            static_cast<float>(beforeHostKeys)),
              "no host key is consumed while the keys are on a rotary");

        // A button keeps Return and space and nothing a host owns.
        editor.focusControlWithId("undoEdit");
        juce::String firstOnButton;
        const int eatenOnButton = countEaten(firstOnButton);
        std::printf("host keys on a button: %d consumed (%s), focus %s\n", eatenOnButton,
                    firstOnButton.isEmpty() ? "none" : firstOnButton.toRawUTF8(),
                    editor.focusedControlId().toRawUTF8());
        check(eatenOnButton == 0 && editor.focusedControlId() == "undoEdit",
              "no host key is consumed while the keys are on a button");

        // The sequencer page is built by hand like the matrix cells (K7): its eight steps go
        // through prepareControl and its switch through the naming pass, but the step-division
        // chooser is named where it is made, so it is the one that gets a fact.
        const juce::String lengthId =
            PluginProcessor::parameterId(MorphFX::ParameterId::SequencerLengthBeats);
        auto* const division = dynamic_cast<juce::ComboBox*>(findByID(editor, lengthId));
        auto* const divisionLabel =
            dynamic_cast<juce::Label*>(findByID(editor, lengthId + "Label"));
        std::printf("sequencer division: %s | %s\n", nameOf(division).toRawUTF8(),
                    descriptionOf(division).toRawUTF8());
        check(division != nullptr && divisionLabel != nullptr &&
                  nameOf(division) == divisionLabel->getText() &&
                  nameOf(division) == "Step Division",
              "the step division's title is the word its label draws");
        check(division != nullptr &&
                  descriptionOf(division) ==
                      "One of " + juce::String(division->getNumItems()) + " choices, now " +
                          shownWords(*division),
              "the step division names the division it is on");
        if (division != nullptr && division->getNumItems() > 1)
        {
            const int was = division->getSelectedItemIndex();
            division->setSelectedItemIndex((was + 1) % division->getNumItems(),
                                           juce::sendNotificationSync);
            std::printf("sequencer division picked: %s | %s\n",
                        division->getText().toRawUTF8(),
                        descriptionOf(division).toRawUTF8());
            check(descriptionOf(division).endsWith(shownWords(*division)),
                  "the step division's description follows the pick");
            division->setSelectedItemIndex(was, juce::sendNotificationSync);
        }

        // The keys moved a shared processor: put the row back before the checks that follow.
        processor.setCurrentProgram(0);
    };
    keyboardChecks();

    // Feature Plan 9.2: hand-picked tap divisions. A row's echoes are milliseconds, resolved
    // from the row's divisions when it loads and again when the tempo moves, but no press let a
    // player say "one eighth" and hear both of an end's lines land there. The choice is one
    // parameter per end and a list on the panel, and a pick writes both lines at the tempo in
    // force. The id is the one after the end trim - 59 - and is looked up as a string, because
    // this measurement has to fail before the choice exists rather than refuse to build.
    {
        auto picked = std::make_unique<PluginProcessor>();
        auto window = std::make_unique<PluginEditor>(*picked);
        const auto findBox = [&window](const char* id) {
            return dynamic_cast<juce::ComboBox*>(window->findChildWithID(id));
        };
        auto* const pickA = findBox("a59");
        auto* const pickB = findBox("b59");
        std::printf("tap division: A %s, B %s\n",
                    pickA != nullptr ? pickA->getText().toRawUTF8() : "none",
                    pickB != nullptr ? pickB->getText().toRawUTF8() : "none");
        check(pickA != nullptr && pickB != nullptr && pickA->getNumItems() == 6 &&
                  pickA->getItemText(0) == "Row",
              "each Classic panel offers a tap division, Row first");

        // The list takes a row of the panel's own, so it sits inside the window and off the
        // bank's row and the keyboard's line under it. A row that overflowed the panels would
        // be measured here rather than only looked at.
        const auto sitsClear = [&window](const juce::Component& pick) {
            bool clear = window->getLocalBounds().contains(pick.getBounds());
            for (const char* const id : {"bankName", "bankList", "bankSave", "bankLoad",
                                         "bankStatus", "keyHint"})
            {
                const juce::Component* const below = window->findChildWithID(id);
                clear = clear && (below == nullptr || !pick.getBounds().intersects(
                                                         below->getBounds()));
            }
            return clear;
        };
        check(pickA != nullptr && pickB != nullptr && sitsClear(*pickA) && sitsClear(*pickB),
              "both tap division lists sit inside the window and above the bank's row");

        juce::MessageManager& messages = *juce::MessageManager::getInstance();
        const auto pumped = [&messages](auto landed) {
            for (int attempt = 0; attempt < 100 && !landed(); ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
        };
        if (pickA != nullptr && pickB != nullptr)
        {
            const auto aEchoes = [&picked] {
                return parameterValue(*picked, MorphFX::ParameterId::DelayTimeAMs, 'a');
            };
            const auto aSecond = [&picked] {
                return parameterValue(*picked, MorphFX::ParameterId::DelayTimeBMs, 'a');
            };
            const auto bEcho = [&picked] {
                return parameterValue(*picked, MorphFX::ParameterId::DelayTimeAMs, 'b');
            };
            // One eighth of a quarter note, which 120 bpm makes 500 ms long and 60 bpm 1000.
            const float eighthAt120 = MorphFX::delayMsForDivision(8, 120.0);
            const float eighthAt60 = MorphFX::delayMsForDivision(8, 60.0);
            const float halfAt60 = MorphFX::delayMsForDivision(2, 60.0);

            // A pick is a division at the tempo in force, and both of A's lines take it. B is
            // another end with a pick of its own, so it stays where its row left it.
            const float bBefore = bEcho();
            picked->setHostTempo(120.0);
            pickA->setSelectedItemIndex(2, juce::sendNotificationSync);
            pumped([&aSecond, eighthAt120] { return sameValue(aSecond(), eighthAt120); });
            std::printf("tap division: 1/8 at 120 bpm, A echoes %.2f and %.2f ms, B %.2f ms\n",
                        static_cast<double>(aEchoes()), static_cast<double>(aSecond()),
                        static_cast<double>(bEcho()));
            check(sameValue(aEchoes(), eighthAt120) && sameValue(aSecond(), eighthAt120) &&
                      sameValue(bEcho(), bBefore),
                  "a pick writes both of that end's echoes and leaves the other end");

            // The choice is musical time, so a tempo change re-resolves it: the same eighth is
            // twice as long at half the tempo.
            picked->setHostTempo(60.0);
            pumped([&aEchoes, eighthAt60] { return sameValue(aEchoes(), eighthAt60); });
            std::printf("tap division: 1/8 at 60 bpm, A echoes %.2f and %.2f ms\n",
                        static_cast<double>(aEchoes()), static_cast<double>(aSecond()));
            check(sameValue(aEchoes(), eighthAt60) && sameValue(aSecond(), eighthAt60),
                  "a tempo change re-resolves a picked division on both of its echoes");

            // The choice travels with the preset: saved at 60 bpm with an eighth, it reopens
            // with the eighth and its two lines, whatever the window holds now.
            const juce::String saved = picked->presetAsJson();
            pickA->setSelectedItemIndex(4, juce::sendNotificationSync);
            pumped([&aEchoes, halfAt60] { return sameValue(aEchoes(), halfAt60); });
            juce::String error;
            const bool reopened = picked->applyPresetJson(saved, error);
            pumped([&aEchoes, eighthAt60] { return sameValue(aEchoes(), eighthAt60); });
            std::printf("tap division: reopened \"%s\", A echoes %.2f ms\n",
                        pickA->getText().toRawUTF8(), static_cast<double>(aEchoes()));
            check(reopened && pickA->getSelectedItemIndex() == 2 &&
                      sameValue(aEchoes(), eighthAt60) && sameValue(aSecond(), eighthAt60),
                  "a picked division and its echoes survive a save and a reload");

            // Row leaves the row in charge: the pick writes nothing, and the next row's own two
            // divisions are what both lines play.
            pickA->setSelectedItemIndex(0, juce::sendNotificationSync);
            pumped([&aEchoes, eighthAt60] { return sameValue(aEchoes(), eighthAt60); });
            picked->setCurrentProgram(2);
            const float rowA = aEchoes();
            const float rowB = aSecond();
            const float rowEight = MorphFX::delayMsForDivision(8, 60.0);
            const float rowFour = MorphFX::delayMsForDivision(4, 60.0);
            std::printf("tap division: Row leaves row 2's %.2f and %.2f ms\n",
                        static_cast<double>(rowA), static_cast<double>(rowB));
            check(pickA->getSelectedItemIndex() == 0 && sameValue(rowA, rowEight) &&
                      sameValue(rowB, rowFour),
                  "Row leaves the row's own two divisions in charge");

            // A host reaches the pick as a parameter and writes the value itself, not the
            // window's list: this is the write an automation lane makes. No block runs here and
            // the tempo does not move, so a resolve that only follows the list leaves both
            // echoes where the row put them.
            setSide(*picked, MorphFX::ParameterId::TapDivision, 'a', 4.0f);  // 1/2
            pumped([&aEchoes, halfAt60] { return sameValue(aEchoes(), halfAt60); });
            std::printf("tap division: a host's pick 1/2 at 60 bpm, A echoes %.2f and %.2f"
                        " ms\n",
                        static_cast<double>(aEchoes()), static_cast<double>(aSecond()));
            check(sameValue(aEchoes(), halfAt60) && sameValue(aSecond(), halfAt60),
                  "a host's write of the pick writes both of that end's echoes");
        }
    }

    // Feature Plan 9.3: the "what changed" line. A recall moved every control in silence, so a
    // player could not say what the row now plays. The line names the echo time and the mix of
    // the row that now plays. It takes the right end of the keyboard's strip, which every
    // surface leaves at the foot, so a load on a page still says its words and no row and no
    // page gives up a pixel. The budget, set before the work: seven words, and the window's
    // open count stays 473 because the slot is empty until a load writes it.
    {
        auto changed = std::make_unique<PluginProcessor>();
        auto window = std::make_unique<PluginEditor>(*changed);
        juce::MessageManager& messages = *juce::MessageManager::getInstance();
        const auto pumped = [&messages](auto landed) {
            for (int attempt = 0; attempt < 100 && !landed(); ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
        };
        auto* const line =
            dynamic_cast<juce::Label*>(window->findChildWithID("programChanged"));
        auto* const learnLine =
            dynamic_cast<juce::Label*>(window->findChildWithID("learnStatus"));
        const auto shown = [&line] {
            return line != nullptr && line->isVisible() ? line->getText() : juce::String();
        };
        // The window opens with the slot empty: that is the count the contrast run pins.
        std::printf("what changed: at open \"%s\"\n", shown().toRawUTF8());
        check(shown().isEmpty(), "the line is empty until a load writes it");

        // The line sits at the right end of the keyboard's strip, where the learn line is: the
        // foot row the line started on goes with the panels, so a load on a page said nothing.
        // The slot is the learn line's, so the line takes no height of its own and no row of
        // the window moves.
        check(line != nullptr && learnLine != nullptr &&
                  line->getBounds() == learnLine->getBounds(),
              "the line takes the keyboard strip's slot and no height from a page");

        // Row 2 is the recall: its echo time and its mix are what the line has to name.
        changed->setCurrentProgram(2);
        pumped([&shown] { return shown().isNotEmpty(); });
        const juce::String text = shown();
        std::printf("what changed: \"%s\"\n", text.toRawUTF8());
        check(text == "Echo 115.4 ms, Mix 0.62",
              "a program load names the echo time and the mix of the row that now plays");

        // The budget: at most seven words, in the strip the keyboard's line shares.
        juce::StringArray words = juce::StringArray::fromTokens(text, " ,", "\"");
        words.removeEmptyStrings();
        std::printf("what changed: %d words\n", words.size());
        check(words.size() <= 7, "the line stays inside its seven-word budget");

        // A sound can arrive by another route (9.3): a register's pick or a preset's load moves
        // the pair, so a line that names the row's values would name values that may no longer
        // play. The line goes with the sound it described.
        if (auto* const registerA =
                dynamic_cast<juce::ComboBox*>(window->findChildWithID("registerA")))
        {
            registerA->setSelectedItemIndex(0, juce::sendNotificationSync);
            std::printf("what changed: after a register pick \"%s\"\n", shown().toRawUTF8());
            check(shown().isEmpty(), "a register's pick clears the line it described");
        }

        // The document holds row 0's sound, so the line's row 2 words no longer say what
        // plays when the preset lands.
        changed->setCurrentProgram(0);
        pumped([&shown] { return shown().isNotEmpty(); });
        const juce::File folder =
            juce::File::getSpecialLocation(juce::File::tempDirectory)
                .getChildFile("MorphFXProgramCheckChanged");
        folder.createDirectory();
        const juce::File preset = folder.getChildFile("Changed.mfxp");
        preset.replaceWithText(changed->presetAsJson());
        changed->setCurrentProgram(2);
        pumped([&shown, &text] { return shown() == text; });
        // The strip's name loads the document under it from the keys alone, as the keyboard
        // check does (5.3): the same path the preset name's press takes.
        window->setPresetFolder(folder);
        window->focusControlWithId("presetName");
        window->keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
        pumped([&shown] { return shown().isEmpty(); });
        std::printf("what changed: after a preset load \"%s\"\n", shown().toRawUTF8());
        check(shown().isEmpty(), "a preset's load clears the line it described");
        folder.deleteRecursively();

        // A load on a page says the same words (9.3): the line is on the strip every surface
        // leaves at the foot, so the two pages that replace the panels still show it. The host
        // loads row 2 again, because a load of the row already playing is no change at all.
        struct Page
        {
            const char* button;
            const char* name;
        };
        const Page pages[] = {{"modernPage", "Modern"},
                              {"matrixPage", "routing"},
                              {"sequencerPage", "sequencer"},
                              {"livePage", "Live"}};
        for (const auto& page : pages)
        {
            if (auto* const button =
                    dynamic_cast<juce::Button*>(window->findChildWithID(page.button)))
            {
                button->setToggleState(true, juce::sendNotification);
            }
            changed->setCurrentProgram(0);
            pumped([&shown, &text] { return shown().isNotEmpty() && shown() != text; });
            changed->setCurrentProgram(2);
            pumped([&shown, &text] { return shown() == text; });
            std::printf("what changed: on the %s page \"%s\", visible %d\n", page.name,
                        shown().toRawUTF8(),
                        line != nullptr && line->isVisible() ? 1 : 0);
            check(shown() == text,
                  "a load on a page still names the echo time and the mix");
        }
    }

    // 5.1's contrast floor. The keys, the names and the ring landed as K1 to K9
    // (docs/Keyboard-Access.md); what the audit left was the floor itself - the words a player
    // must read, not only reach. Every surface is drawn offscreen and each word on it is read
    // against the colour that fills most of its own rectangle, so a hint dimmed below the bar
    // or a bed lightened under it fails here. The bar is 4.5:1, WCAG's for normal text.
    {
        auto voiced = std::make_unique<PluginProcessor>();
        auto editor = std::make_unique<PluginEditor>(*voiced);
        const auto shot = [&editor] {
            juce::Image image(juce::Image::ARGB, editor->getWidth(), editor->getHeight(), true,
                              juce::SoftwareImageType());
            juce::Graphics g(image);
            editor->paintEntireComponent(g, true);
            return image;
        };
        // The colour that fills most of the rectangle is the surface: a word's letters cover
        // less of their own box than the bed does, so the mode is the bed even where a glyph
        // is bright.
        const auto surfaceBehind = [](const juce::Image& image, juce::Rectangle<int> area) {
            const juce::Rectangle<int> inside = area.getIntersection(image.getBounds());
            std::map<juce::uint32, int> counts;
            for (int y = inside.getY(); y < inside.getBottom(); ++y)
            {
                for (int x = inside.getX(); x < inside.getRight(); ++x)
                {
                    ++counts[image.getPixelAt(x, y).getARGB()];
                }
            }
            juce::uint32 common = 0;
            int most = 0;
            for (const auto& entry : counts)
            {
                if (entry.second > most)
                {
                    most = entry.second;
                    common = entry.first;
                }
            }
            return juce::Colour(common);
        };

        struct Surface
        {
            const char* button;
            const char* name;
        };
        const Surface surfaces[] = {{"classicPage", "Classic"},
                                    {"matrixPage", "routing"},
                                    {"modernPage", "Modern"},
                                    {"sequencerPage", "sequencer"},
                                    {"livePage", "Live"}};
        // The count is a fact of the window, so it is pinned: a word that appears or disappears
        // has to be looked at, and not only a word that falls below the floor. 9.1's two presses
        // took it from 464 to 466, 9.1b's bank name to 467, 9.2's two lists to 473, 6a's dial
        // to 477, 8a's two labels and their two values to 483, M3's tempo source label and
        // list to 486, item 20's Near button to 487, 11a's Loop Colour labels and values
        // to 493, 12.2's Drift Depth and Drift Speed labels and values to 497, 13.1's
        // Echo Swing label and value to 499, 14.1's Tape Stop button to 500, 16.1's echo
        // gate heading, switch, division, hint and eight steps to 514, 17.1's reverse
        // echo heading, hint and two dials to 520, and 18.1's Live selector button plus the
        // Live page's heading, block labels, switches, snapshots, target lists and dials to
        // 601.
        constexpr int kDrawnWords = 601;
        int words = 0;
        int below = 0;
        float lowest = 100.0f;
        juce::String lowestWord;
        juce::String failed;
        for (const auto& surface : surfaces)
        {
            if (auto* const page = dynamic_cast<juce::Button*>(
                    editor->findChildWithID(surface.button)))
            {
                page->setToggleState(true, juce::sendNotification);
            }
            const juce::Image image = shot();
            std::function<void(juce::Component&)> visit;
            visit = [&](juce::Component& node) {
                for (juce::Component* const child : node.getChildren())
                {
                    if (child == nullptr || !child->isVisible())
                    {
                        continue;
                    }
                    juce::String text;
                    juce::Colour ink;
                    if (auto* const label = dynamic_cast<juce::Label*>(child))
                    {
                        text = label->getText();
                        ink = label->findColour(juce::Label::textColourId);
                    }
                    else if (auto* const button = dynamic_cast<juce::TextButton*>(child))
                    {
                        text = button->getButtonText();
                        ink = button->findColour(button->getToggleState()
                                                     ? juce::TextButton::textColourOnId
                                                     : juce::TextButton::textColourOffId);
                    }
                    else if (auto* const toggle = dynamic_cast<juce::ToggleButton*>(child))
                    {
                        text = toggle->getButtonText();
                        ink = toggle->findColour(juce::ToggleButton::textColourId);
                    }
                    else if (auto* const box = dynamic_cast<juce::ComboBox*>(child))
                    {
                        text = box->getText();
                        ink = box->findColour(juce::ComboBox::textColourId);
                    }
                    const juce::Rectangle<int> area =
                        editor->getLocalArea(child, child->getLocalBounds());
                    if (text.isNotEmpty() && !area.isEmpty() && ink.getAlpha() > 0)
                    {
                        const float ratio = contrastRatio(ink, surfaceBehind(image, area));
                        ++words;
                        if (ratio < 4.5f)
                        {
                            ++below;
                            if (failed.length() < 240)
                            {
                                failed << (failed.isEmpty() ? "" : ", ")
                                       << child->getComponentID() << " "
                                       << juce::String(ratio, 2);
                            }
                        }
                        if (ratio < lowest)
                        {
                            lowest = ratio;
                            lowestWord = juce::String(surface.name) + " " +
                                         child->getComponentID() + " \"" +
                                         text.substring(0, 20) + "\"";
                        }
                    }
                    visit(*child);
                }
            };
            visit(*editor);
        }
        std::printf("contrast: %d words on five surfaces, lowest %.2f:1 (%s)%s\n", words,
                    static_cast<double>(lowest), lowestWord.toRawUTF8(),
                    below == 0 && words == kDrawnWords ? "" : " MISMATCH");
        if (words != kDrawnWords)
        {
            std::printf("contrast: %d words, pinned at %d\n", words, kDrawnWords);
        }
        if (below > 0)
        {
            std::printf("contrast: %d below the floor: %s\n", below, failed.toRawUTF8());
        }
        check(words == kDrawnWords && below == 0,
              "the pinned word count the window draws meets 4.5:1 against the surface behind "
              "it");
    }

    // 2.3: a glide whose way crosses a module-set change. The graph adopted at the crossing is
    // built from one end's configuration, and a configuration's Position is that end's default;
    // read as the graph's own value, it looks like a host write and the move stops at the
    // crossover. The pair publishes its axis into the graph it is about to read, so a move that
    // changes set runs the same duration as one that does not.
    {
        constexpr double kBlockMs = 1000.0 * 256.0 / 44100.0;
        MorphFX::GraphTopology aSet;
        aSet.add(MorphFX::ModuleType::DelayA);
        aSet.add(MorphFX::ModuleType::DelayB);
        MorphFX::GraphTopology bSet = aSet;
        bSet.add(MorphFX::ModuleType::Reverb);

        auto crossing = std::make_unique<PluginProcessor>();
        crossing->setModuleSet('a', aSet);
        crossing->setModuleSet('b', bSet);
        crossing->prepareToPlay(44100.0, 256);
        setGlobal(*crossing, MorphFX::ParameterId::MorphDurationMs, 1000.0f);
        crossing->getMorphController().morphToB(crossing->getEngine());

        juce::AudioBuffer<float> audio(2, 256);
        juce::MidiBuffer midi;
        double elapsed = 0.0;
        for (int block = 0; block < 4000 && crossing->getMorphController().isMorphing(); ++block)
        {
            audio.clear();
            crossing->processBlock(audio, midi);
            elapsed += kBlockMs;
        }
        const float reached = crossing->getMorphController().getPosition();
        std::printf("crossing glide: %.1f ms to position %.3f (want 1000 ms to 1.000)\n",
                    elapsed, static_cast<double>(reached));
        check(std::abs(elapsed - 1000.0) <= 2.0 * kBlockMs,
              "a glide that crosses a set change runs its duration");
        check(reached > 0.99f, "a glide that crosses a set change reaches the end it names");
    }

    // A capture is taken at the position that sounds. The parameter trails a glide until it
    // settles, so a capture that read the parameter would snapshot the blend the move left
    // rather than the one being heard.
    {
        constexpr float kDelayA = 190.0f;
        constexpr float kDelayB = 420.0f;

        auto midGlide = std::make_unique<PluginProcessor>();
        midGlide->prepareToPlay(44100.0, 256);
        setSide(*midGlide, MorphFX::ParameterId::DelayTimeAMs, 'a', kDelayA);
        setSide(*midGlide, MorphFX::ParameterId::DelayTimeAMs, 'b', kDelayB);
        setGlobal(*midGlide, MorphFX::ParameterId::MorphDurationMs, 1000.0f);
        midGlide->getMorphController().morphToB(midGlide->getEngine());

        juce::AudioBuffer<float> audio(2, 256);
        juce::MidiBuffer midi;
        for (int block = 0; block < 30; ++block)
        {
            audio.clear();
            midGlide->processBlock(audio, midi);
        }

        const float live = midGlide->getMorphController().getPosition();
        const float parameter = globalValue(*midGlide, MorphFX::ParameterId::MorphPosition);
        juce::String why;
        check(midGlide->captureBlend(why), "a pair in the middle of a glide captures");
        // The straight part of the curve: the capture must write the delay at the position the
        // morph is at, which is what the render law says, not 190 whatever the move has done.
        const float expected = kDelayA + (kDelayB - kDelayA) * live;
        bool bothEnds = true;
        for (const char side : {'a', 'b'})
        {
            bothEnds = bothEnds &&
                       std::abs(parameterValue(*midGlide, MorphFX::ParameterId::DelayTimeAMs,
                                               side) -
                                expected) < 0.05f;
        }
        std::printf("capture mid-glide: position %.3f (parameter %.3f), delay %.2f ms "
                    "(want %.2f)\n",
                    static_cast<double>(live), static_cast<double>(parameter),
                    static_cast<double>(parameterValue(*midGlide,
                                                      MorphFX::ParameterId::DelayTimeAMs, 'a')),
                    static_cast<double>(expected));
        check(live > 0.02f && std::abs(parameter) < 1.0e-6f,
              "the parameter trails the glide the capture has to follow");
        check(bothEnds, "a capture mid-glide takes the blend that is sounding");
    }

    // The settled position goes into the parameter on the message thread, and only while the
    // parameter still holds the value the move left: a host write that lands between the settle
    // and that write is the newer value and stands.
    {
        const auto settle = [](PluginProcessor& processor) {
            juce::AudioBuffer<float> audio(2, 256);
            juce::MidiBuffer midi;
            for (int block = 0; block < 4000 && processor.getMorphController().isMorphing();
                 ++block)
            {
                audio.clear();
                processor.processBlock(audio, midi);
            }
        };

        auto written = std::make_unique<PluginProcessor>();
        written->prepareToPlay(44100.0, 256);
        setGlobal(*written, MorphFX::ParameterId::MorphDurationMs, 200.0f);
        written->getMorphController().morphToB(written->getEngine());
        settle(*written);
        juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
        const float afterSettle = globalValue(*written, MorphFX::ParameterId::MorphPosition);
        std::printf("settled glide: parameter %.3f (want 1.000)\n",
                    static_cast<double>(afterSettle));
        check(std::abs(afterSettle - 1.0f) < 1.0e-6f,
              "a settled move writes its position back into the parameter");

        auto raced = std::make_unique<PluginProcessor>();
        raced->prepareToPlay(44100.0, 256);
        setGlobal(*raced, MorphFX::ParameterId::MorphDurationMs, 200.0f);
        raced->getMorphController().morphToB(raced->getEngine());
        settle(*raced);
        // The host writes before the message thread runs: the write-back is now stale.
        setGlobal(*raced, MorphFX::ParameterId::MorphPosition, 0.375f);
        juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
        const float afterHost = globalValue(*raced, MorphFX::ParameterId::MorphPosition);
        std::printf("settle and host write: parameter %.3f (want 0.375)\n",
                    static_cast<double>(afterHost));
        check(std::abs(afterHost - 0.375f) < 1.0e-6f,
              "a host write that lands as a move settles is not overwritten");
    }

    // 2.3 put a fifth control in the morph row, and the row shipped without anyone opening the
    // window. This is the glance it never had: the five cells are measured against the text they
    // have to draw, at the size the editor gives itself. A cell narrower than its label's shrink
    // floor, or than the number its slider prints, fails here instead of in a window nobody
    // opened. Nothing repeats the layout's numbers: the cells and their contents are read from
    // the components the layout placed.
    {
        PluginProcessor sized;
        // On the heap: this check is the last of several editor blocks in main, and a window
        // this size on the frame is what MSVC reserves for the whole function at entry.
        const auto editor = std::make_unique<PluginEditor>(sized);

        const MorphFX::ParameterId cells[] = {
            MorphFX::ParameterId::MorphPosition,
            MorphFX::ParameterId::MorphCurve,
            MorphFX::ParameterId::MorphCurveType,
            MorphFX::ParameterId::MorphDurationMs,
            MorphFX::ParameterId::MorphDurationBeats,
        };

        bool placed = true;  // every cell has its control and label, left to right
        bool fits = true;    // nothing a cell draws is clipped by the cell
        bool even = true;    // the five share the row rather than the last taking a remnant
        int previousRight = 0;
        int narrowest = std::numeric_limits<int>::max();
        int widest = 0;
        juce::String widths;
        juce::String tightestText;
        float tightestScale = 1.0e9f;
        float tightestFloor = 0.0f;
        int tightestCell = 0;

        for (const MorphFX::ParameterId cell : cells)
        {
            const juce::String id = PluginProcessor::parameterId(cell);
            auto* const control = editor->findChildWithID(id);
            auto* const label =
                dynamic_cast<juce::Label*>(editor->findChildWithID(id + "Label"));
            placed = placed && control != nullptr && label != nullptr;
            if (control == nullptr || label == nullptr)
            {
                continue;  // the missing piece has already failed the check
            }

            // The label is the cell's top strip and the slider or list fills the rest, so the
            // label's width is the cell's width.
            const int cellWidth = label->getWidth();
            narrowest = std::min(narrowest, cellWidth);
            widest = std::max(widest, cellWidth);

            // A long name is shrunk to the editor's floor and clipped below it, so the floor is
            // the bar, read off the label rather than repeated here.
            const float textWidth =
                juce::GlyphArrangement::getStringWidth(label->getFont(), label->getText());
            const float scale =
                textWidth > 0.0f ? static_cast<float>(cellWidth) / textWidth : 0.0f;
            if (scale < tightestScale)
            {
                tightestScale = scale;
                tightestFloor = label->getMinimumHorizontalScale();
                tightestText = label->getText();
                tightestCell = cellWidth;
            }
            bool cellFits = scale >= label->getMinimumHorizontalScale();

            // The control's own drawing, measured the way JUCE clamps it: a slider's number is
            // drawn in its text box, whose width is cut to the slider's, and a list has to hold
            // its longest name.
            if (auto* const slider = dynamic_cast<juce::Slider*>(control))
            {
                cellFits = cellFits && cellWidth >= slider->getTextBoxWidth();
            }
            else if (auto* const box = dynamic_cast<juce::ComboBox*>(control))
            {
                const juce::Font font = box->getLookAndFeel().getComboBoxFont(*box);
                float longest = 0.0f;
                for (int item = 0; item < box->getNumItems(); ++item)
                {
                    longest = juce::jmax(longest, juce::GlyphArrangement::getStringWidth(
                                                      font, box->getItemText(item)));
                }
                cellFits = cellFits && static_cast<float>(box->getWidth()) >= longest;
            }
            fits = fits && cellFits;

            // A cell starts where the last one ended: the five are the morph row, not five
            // controls that happen to share a line.
            placed = placed && label->getX() >= previousRight &&
                     label->getRight() <= editor->getWidth();
            previousRight = label->getRight();

            widths << (widths.isEmpty() ? "" : "/") << cellWidth;
        }

        // The row divides its width by five and the last cell takes what integer division left
        // over, so four pixels is all the spread five cells can have.
        even = widest > 0 && widest - narrowest <= 4;

        std::printf("morph row: %s px per cell, tightest \"%s\" needs %.2f of its font in %d px "
                    "(floor %.2f)\n",
                    widths.toRawUTF8(), tightestText.toRawUTF8(),
                    static_cast<double>(tightestScale), tightestCell,
                    static_cast<double>(tightestFloor));
        check(placed, "the morph row holds five controls, left to right and inside the window");
        check(fits, "every morph cell holds its label and its control's own text");
        check(even, "the five morph cells share the row evenly");

        // 6.2: a 1366x768 laptop is where a delay gets opened first, and a window taller than
        // the screen is a window whose last row sits under the taskbar. The editor this block
        // built is the measurement: the size it gives itself is the fact, and the layout facts
        // around this one are what say the height was taken from something no page needed.
        std::printf("window: %d x %d\n", editor->getWidth(), editor->getHeight());
        check(editor->getHeight() <= 768, "the window is at most 768 tall");
    }

    // Phase 4 S1/S13: Modern parameters are a surface of their own. The Classic panel is drawn
    // from kProgramParameters and the Modern page from kModernParameters, so a Modern id gets a
    // rotary on its own page while both panel headings stay clear of it.
    {
        PluginEditor editor(processor);
        auto* const modernPage = editor.findChildWithID("modernPageArea");
        auto* const heading =
            dynamic_cast<juce::Label*>(findOnModernPage(editor, "modernHeading"));
        auto* const panelA = dynamic_cast<juce::Label*>(editor.findChildWithID("panelHeadingA"));
        auto* const panelB = dynamic_cast<juce::Label*>(editor.findChildWithID("panelHeadingB"));
        check(heading != nullptr && panelA != nullptr && panelB != nullptr,
              "the editor has a Modern heading and both panel headings");

        // The Modern controls are a page of their own now, so "apart from the panels" is
        // "never up at the same time as them": the page starts behind the panels and the
        // selector swaps the two. Bounds are no longer comparable across the two parents.
        auto* const modernButton =
            dynamic_cast<juce::TextButton*>(editor.findChildWithID("modernPage"));
        auto* const classicButton =
            dynamic_cast<juce::TextButton*>(editor.findChildWithID("classicPage"));
        check(modernPage != nullptr && modernButton != nullptr && classicButton != nullptr &&
                  !modernPage->isVisible() && panelA->isVisible() && panelB->isVisible(),
              "the Modern page starts behind the Classic panels");

        if (modernButton != nullptr)
        {
            modernButton->setToggleState(true, juce::sendNotification);
        }
        check(modernPage != nullptr && modernPage->isVisible() && !panelA->isVisible() &&
                  !panelB->isVisible(),
              "the Modern button puts its page in the panels' place");
        check(modernButton != nullptr && modernButton->getToggleState() &&
                  classicButton != nullptr && !classicButton->getToggleState(),
              "the selector shows which page is up");

        if (classicButton != nullptr)
        {
            classicButton->setToggleState(true, juce::sendNotification);
        }
        check(panelA->isVisible() && panelB->isVisible() && modernPage != nullptr &&
                  !modernPage->isVisible(),
              "the Classic button brings the panels back");

        bool modernControls = true;
        for (const char side : {'a', 'b'})
        {
            for (const MorphFX::ParameterId id : PluginProcessor::kModernParameters)
            {
                auto* const control =
                    findOnModernPage(editor, PluginProcessor::programParameterId(id, side));
                modernControls = modernControls && control != nullptr;
            }
        }
        check(modernControls, "every Modern id has a control on both ends");

        // Six rotaries a row make each cell about a hundred pixels wide, so every Modern label has
        // to fit the one it is drawn in. The editor's own floor is the threshold, not full size: a
        // label is allowed to shrink to 75 % of its font and is clipped below it, so the figure to
        // pin is the scale the text needs against that floor, read off the label rather than
        // repeated here. Nothing else in the suite reads text width.
        bool labelsFit = true;
        juce::String tightest;
        float tightestScale = 1.0e9f;
        float tightestFloor = 0.0f;
        for (const char side : {'a', 'b'})
        {
            for (const MorphFX::ParameterId id : PluginProcessor::kModernParameters)
            {
                if (id == MorphFX::ParameterId::FilterType)
                {
                    continue;  // a chooser, whose label spans a row of its own
                }
                auto* const label = dynamic_cast<juce::Label*>(findOnModernPage(
                    editor, PluginProcessor::programParameterId(id, side) + "Label"));
                if (label == nullptr)
                {
                    labelsFit = false;  // the strip stopped drawing a label the suite can measure
                    continue;
                }

                const float textWidth =
                    juce::GlyphArrangement::getStringWidth(label->getFont(), label->getText());
                // Zero for a label with no text, so that fails too instead of dividing by it.
                const float scale =
                    textWidth > 0.0f ? static_cast<float>(label->getWidth()) / textWidth : 0.0f;
                if (scale < tightestScale)
                {
                    tightestScale = scale;
                    tightestFloor = label->getMinimumHorizontalScale();
                    tightest = label->getText();
                }
                labelsFit = labelsFit && scale >= label->getMinimumHorizontalScale();
            }
        }
        std::printf("modern labels: tightest \"%s\" needs %.2f of its font width (floor %.2f)\n",
                    tightest.toRawUTF8(), static_cast<double>(tightestScale),
                    static_cast<double>(tightestFloor));
        check(labelsFit, "every Modern label fits the cell it is drawn in");

        // The filter type is the one Modern id that is not a dial: a rot named Filter Type
        // would show 0, 1 or 2, so it is a chooser of the three names instead (S5a).
        const juce::String typeId =
            PluginProcessor::programParameterId(MorphFX::ParameterId::FilterType, 'a');
        auto* const typeChooser =
            dynamic_cast<juce::ComboBox*>(findOnModernPage(editor, typeId));
        check(typeChooser != nullptr && typeChooser->getNumItems() == 3 &&
                  typeChooser->getItemText(0) == "Low-pass" &&
                  typeChooser->getItemText(2) == "Band-pass",
              "the filter type is a three-name chooser on both ends");

        // 4.2's duck is a pair control, so the page that carries the Modern ids is where a
        // standalone user reaches it. It is one knob, bound like every other control: a move
        // writes the host parameter, and the value it shows is the parameter's.
        const juce::String duckId =
            PluginProcessor::parameterId(MorphFX::ParameterId::Ducking);
        auto* const duckKnob = dynamic_cast<juce::Slider*>(findOnModernPage(editor, duckId));
        check(duckKnob != nullptr, "the Modern page has the pair-wide Ducking knob");
        if (duckKnob != nullptr)
        {
            duckKnob->setValue(1.0, juce::sendNotificationSync);
        }
        check(sameValue(globalValue(processor, MorphFX::ParameterId::Ducking), 1.0f),
              "the Ducking knob writes the host parameter");
        setGlobal(processor, MorphFX::ParameterId::Ducking, 0.0f);
        check(duckKnob != nullptr &&
                  sameValue(static_cast<float>(duckKnob->getValue()), 0.0f),
              "the Ducking knob shows the parameter's value");

        // 7.1's tone tilt is the third knob on that row and is bound the same way: a move
        // writes the host parameter, and the value it shows is the parameter's.
        const juce::String tiltId =
            PluginProcessor::parameterId(MorphFX::ParameterId::WetTilt);
        auto* const tiltKnob = dynamic_cast<juce::Slider*>(findOnModernPage(editor, tiltId));
        check(tiltKnob != nullptr, "the Modern page has the pair-wide Wet Tilt knob");
        if (tiltKnob != nullptr)
        {
            tiltKnob->setValue(1.0, juce::sendNotificationSync);
        }
        check(sameValue(globalValue(processor, MorphFX::ParameterId::WetTilt), 1.0f),
              "the Wet Tilt knob writes the host parameter");
        setGlobal(processor, MorphFX::ParameterId::WetTilt, 0.0f);
        check(tiltKnob != nullptr &&
                  sameValue(static_cast<float>(tiltKnob->getValue()), 0.0f),
              "the Wet Tilt knob shows the parameter's value");
        // 15.1's tone curve: the strip at the foot of the Modern page draws end A's and end
        // B's filter response with the pair's wet tilt added. The values are host parameters,
        // so the check writes them and the editor's own timer redraws the strip, then reads
        // the drawing's law and the pixels it paints.
        {
            auto* const curve =
                dynamic_cast<PluginEditor::ToneCurve*>(findOnModernPage(editor, "toneCurve"));
            check(curve != nullptr && curve->getNumChildComponents() == 0 &&
                      !curve->getWantsKeyboardFocus(),
                  "the Modern page has a tone curve that is a drawing with no controls in it");
            if (curve != nullptr)
            {
                juce::MessageManager& messages = *juce::MessageManager::getInstance();
                const auto settle = [&messages] {
                    for (int tick = 0; tick < 40; ++tick)
                    {
                        messages.runDispatchLoopUntil(10);
                    }
                };
                // Filter first: A is a low-pass at 400 Hz and B at 6 kHz. A's 8 kHz gain must
                // sit far below its 200 Hz gain, and below B's 8 kHz gain. Changing A to a
                // high-pass swaps the two sides of A's curve.
                setGlobal(processor, MorphFX::ParameterId::WetTilt, 0.0f);
                setSide(processor, MorphFX::ParameterId::FilterCutoffHz, 'a', 400.0f);
                setSide(processor, MorphFX::ParameterId::FilterCutoffHz, 'b', 6000.0f);
                setSide(processor, MorphFX::ParameterId::FilterResonance, 'a', 1.0f);
                setSide(processor, MorphFX::ParameterId::FilterResonance, 'b', 1.0f);
                setSide(processor, MorphFX::ParameterId::FilterType, 'a', 0.0f);
                setSide(processor, MorphFX::ParameterId::FilterType, 'b', 0.0f);
                settle();
                const float aLow = curve->gainDbAt(0, 200.0f);
                const float aHigh = curve->gainDbAt(0, 8000.0f);
                const float bHigh = curve->gainDbAt(1, 8000.0f);
                check(aLow > aHigh + 10.0f && bHigh > aHigh + 10.0f,
                      "the tone curve follows each end's filter cutoff");
                setSide(processor, MorphFX::ParameterId::FilterType, 'a', 1.0f);
                settle();
                const float aLowHighPass = curve->gainDbAt(0, 200.0f);
                const float aHighHighPass = curve->gainDbAt(0, 8000.0f);
                check(aHighHighPass > aLowHighPass + 10.0f,
                      "the tone curve follows each end's filter type");
                // Tilt: with both filters open, flat is near 0 dB at both probes and +1 lifts
                // 8 kHz above 1 kHz by the pair's tilt; -1 mirrors it.
                setSide(processor, MorphFX::ParameterId::FilterType, 'a', 0.0f);
                setSide(processor, MorphFX::ParameterId::FilterCutoffHz, 'a', 20000.0f);
                setSide(processor, MorphFX::ParameterId::FilterCutoffHz, 'b', 20000.0f);
                setSide(processor, MorphFX::ParameterId::FilterResonance, 'a', 0.707f);
                setSide(processor, MorphFX::ParameterId::FilterResonance, 'b', 0.707f);
                setGlobal(processor, MorphFX::ParameterId::WetTilt, 0.0f);
                settle();
                const float flatLow = curve->gainDbAt(0, 1000.0f);
                const float flatHigh = curve->gainDbAt(0, 8000.0f);
                check(std::abs(flatLow) < 1.0f && std::abs(flatHigh) < 1.0f,
                      "the tone curve is flat at 0 dB with an open filter and no tilt");
                setGlobal(processor, MorphFX::ParameterId::WetTilt, 1.0f);
                settle();
                const float brightLow = curve->gainDbAt(0, 1000.0f);
                const float brightHigh = curve->gainDbAt(0, 8000.0f);
                check(brightHigh > brightLow + 6.0f && brightLow < -2.0f && brightHigh > 2.0f,
                      "the tone curve follows the pair's wet tilt");
                setGlobal(processor, MorphFX::ParameterId::WetTilt, -1.0f);
                settle();
                const float darkLow = curve->gainDbAt(1, 1000.0f);
                const float darkHigh = curve->gainDbAt(1, 8000.0f);
                check(darkLow > darkHigh + 5.0f && darkLow > 3.0f && darkHigh < 0.0f,
                      "the tone curve follows the tilt's dark end on the other curve");
                std::printf("tone curve: A 200 Hz %.2f dB, A 8 kHz %.2f dB, B 8 kHz %.2f dB; "
                            "tilt +1 1 kHz %.2f dB, 8 kHz %.2f dB\n",
                            static_cast<double>(aLow), static_cast<double>(aHigh),
                            static_cast<double>(bHigh), static_cast<double>(brightLow),
                            static_cast<double>(brightHigh));
                // The pixels: the same strip drawn offscreen with A dark and B open. The
                // blue A curve must sit below the orange B curve at the right-hand side, and
                // the drawing must contain no bright neutral pixels - the wordless rule.
                PluginEditor::ToneCurve drawn;
                drawn.setSize(400, 80);
                drawn.setValues(0.0f, 500.0f, 1.0f, 0, 8000.0f, 1.0f, 0, 48000);
                juce::Image canvas(juce::Image::ARGB, drawn.getWidth(), drawn.getHeight(), true,
                                   juce::SoftwareImageType());
                {
                    juce::Graphics g(canvas);
                    drawn.paint(g);
                }
                const auto isBlue = [](juce::Colour at) {
                    return at.getBlue() > 120 && at.getBlue() > at.getRed() + 40;
                };
                const auto isOrange = [](juce::Colour at) {
                    return at.getRed() > 120 && at.getRed() > at.getBlue() + 40;
                };
                const auto curveRow = [&canvas](int x, auto test) {
                    float weight = 0.0f;
                    float sum = 0.0f;
                    for (int y = 0; y < canvas.getHeight(); ++y)
                    {
                        const juce::Colour at = canvas.getPixelAt(x, y);
                        if (test(at))
                        {
                            const float level = static_cast<float>(
                                std::max(at.getRed(), std::max(at.getGreen(), at.getBlue())));
                            weight += level;
                            sum += level * (static_cast<float>(y) + 0.5f);
                        }
                    }
                    return weight > 0.0f ? sum / weight : -1.0f;
                };
                // Three quarters along the log axis, about 3.6 kHz: A's 500 Hz low-pass is
                // already clamped at the bottom and B's 8 kHz low-pass is near the top.
                const int xProbe = 2 + (canvas.getWidth() - 4) * 3 / 4;
                const float blueRow = curveRow(xProbe, isBlue);
                const float orangeRow = curveRow(xProbe, isOrange);
                check(blueRow >= 0.0f && orangeRow >= 0.0f && blueRow > orangeRow,
                      "the tone curve draws end A below end B when A is the darker filter");
                // A word would paint a run of bright neutral pixels. The two curves cross
                // once, where their antialiased strokes blend through a neutral shade; that
                // crossing is a handful of pixels, not a line of words.
                int neutralBright = 0;
                for (int y = 0; y < canvas.getHeight(); ++y)
                {
                    for (int x = 0; x < canvas.getWidth(); ++x)
                    {
                        const juce::Colour at = canvas.getPixelAt(x, y);
                        const int high = std::max(at.getRed(), std::max(at.getGreen(), at.getBlue()));
                        const int low = std::min(at.getRed(), std::min(at.getGreen(), at.getBlue()));
                        if (high > 140 && high - low < 30)
                        {
                            ++neutralBright;
                        }
                    }
                }
                std::printf("tone curve pixels: A row %.1f, B row %.1f at x %d, neutral %d\n",
                            static_cast<double>(blueRow), static_cast<double>(orangeRow),
                            xProbe, neutralBright);
                check(neutralBright <= 12,
                      "the tone curve paints curves and a grid, with no words");
            }
        }
        // The knob is new room, not a taller page. The module chooser is the page's last
        // block, so every toggle, both figures and the pair's must sit inside the page's
        // content box with a height of their own: a row added without one being reclaimed
        // leaves them collapsed to nothing under the page's edge, where a lookup still
        // finds the control but a player cannot. The spare below the pair figure is printed
        // because it is the room the page has for one more control, and the pair figure is
        // held to the line height the end figures get: a cell too tall for the page collapses
        // it, which is the cell's cost measured rather than seen.
        const juce::Rectangle<int> content =
            modernPage != nullptr ? modernPage->getLocalBounds().reduced(8)
                                  : juce::Rectangle<int>();
        const auto drawn = [&content](juce::Component* component) {
            return component != nullptr && component->getHeight() > 0 &&
                   content.contains(component->getBounds());
        };
        bool chooserOnPage = modernPage != nullptr && drawn(duckKnob);
        chooserOnPage = chooserOnPage && drawn(tiltKnob);
        for (const char* side : {"A", "B"})
        {
            for (std::size_t i = 0; i < MorphFX::kModuleCount; ++i)
            {
                const juce::String id = juce::String("module") + side + "_" +
                                        MorphFX::moduleName(
                                            static_cast<MorphFX::ModuleType>(i));
                chooserOnPage =
                    chooserOnPage &&
                    drawn(dynamic_cast<juce::ToggleButton*>(findOnModernPage(editor, id)));
            }
            chooserOnPage = chooserOnPage &&
                            drawn(dynamic_cast<juce::Label*>(findOnModernPage(
                                editor, juce::String("moduleFigure") + side)));
        }
        auto* const pair =
            dynamic_cast<juce::Label*>(findOnModernPage(editor, "moduleFigurePair"));
        auto* const toneCurve =
            dynamic_cast<PluginEditor::ToneCurve*>(findOnModernPage(editor, "toneCurve"));
        chooserOnPage = chooserOnPage && drawn(pair);
        const int spare = pair != nullptr ? content.getBottom() - pair->getBottom() : 0;
        std::printf("modern page: %d px below the pair figure, content %d px tall\n", spare,
                    modernPage != nullptr ? modernPage->getHeight() - 16 : 0);
        check(chooserOnPage,
              "the module chooser and the pair knobs stay inside the Modern page");
        check(toneCurve != nullptr && drawn(toneCurve) && toneCurve->getHeight() == 18 &&
                  pair != nullptr && toneCurve->getY() == pair->getBottom() + 2,
              "the tone curve is an 18 px strip 2 px under the pair figure inside the page");
        auto* const figureA =
            dynamic_cast<juce::Label*>(findOnModernPage(editor, "moduleFigureA"));
        auto* const figureB =
            dynamic_cast<juce::Label*>(findOnModernPage(editor, "moduleFigureB"));
        check(figureA != nullptr && pair != nullptr && pair->getHeight() > 0 &&
                  figureA->getHeight() == pair->getHeight(),
              "the pair figure gets the line the end figures do");
        const auto figureTextWidth = [](juce::Label* label) {
            return label != nullptr
                       ? juce::GlyphArrangement::getStringWidth(label->getFont(), label->getText())
                       : 0.0f;
        };
        const float widthA = figureTextWidth(figureA);
        const float widthB = figureTextWidth(figureB);
        std::printf("module figures: A %.1f/%d px, B %.1f/%d px\n",
                    static_cast<double>(widthA), figureA != nullptr ? figureA->getWidth() : 0,
                    static_cast<double>(widthB), figureB != nullptr ? figureB->getWidth() : 0);
        check(figureA != nullptr && figureB != nullptr &&
                  figureA->getY() == figureB->getY() &&
                  figureA->getRight() <= figureB->getX() &&
                  figureA->getText().startsWith("A: ") &&
                  figureB->getText().startsWith("B: ") &&
                  widthA <= static_cast<float>(figureA->getWidth()) &&
                  widthB <= static_cast<float>(figureB->getWidth()),
              "the two end figures share one line, name their ends and fit their halves");
        // The separation is the lists, not the layout: a Modern id must never also be a
        // Classic program parameter, or it would appear in the panel, a program row, a
        // register slot and the preset document as well as its own strip.
        bool separateLists = true;
        for (const MorphFX::ParameterId modern : PluginProcessor::kModernParameters)
        {
            for (const MorphFX::ParameterId classic : PluginProcessor::kProgramParameters)
            {
                separateLists = separateLists && modern != classic;
            }
        }
        check(separateLists, "no Modern id is also a Classic program parameter");
    }

    // 4.4's routing mode is program data, so it takes a cell of the Classic grid; a mode is a
    // choice, so the cell is a list of the three names and not a dial, and it has to be laid
    // out on the page rather than existing at 0 x 0 off the panels.
    {
        PluginProcessor routed;
        PluginEditor routingEditor(routed);
        const auto findMode = [&routingEditor](char side) {
            return dynamic_cast<juce::ComboBox*>(routingEditor.findChildWithID(
                PluginProcessor::programParameterId(MorphFX::ParameterId::RoutingMode, side)));
        };
        auto* const modeA = findMode('a');
        auto* const modeB = findMode('b');
        const bool listed = modeA != nullptr && modeB != nullptr &&
                            modeA->getNumItems() == 3 && modeB->getNumItems() == 3 &&
                            modeA->getItemText(0) == "Stereo" &&
                            modeA->getItemText(1) == "Ping-pong" &&
                            modeA->getItemText(2) == "Mono";
        const juce::Rectangle<int> content = routingEditor.getLocalBounds();
        check(listed && !modeA->getBounds().isEmpty() && !modeB->getBounds().isEmpty() &&
                  content.contains(modeA->getBounds()) &&
                  content.contains(modeB->getBounds()),
              "each end's routing mode is a three-name list laid out on the Classic page");
    }

    // 4.5's trim is program data too, and it takes the cell the two-cell routing row leaves:
    // a level is a fraction, so it is a dial, it sits beside the mode rather than over it, and
    // it is laid out on the page instead of existing at 0 x 0.
    {
        PluginProcessor trimmed;
        PluginEditor trimEditor(trimmed);
        const auto findTrim = [&trimEditor](char side) {
            return dynamic_cast<juce::Slider*>(trimEditor.findChildWithID(
                PluginProcessor::programParameterId(MorphFX::ParameterId::EndTrim, side)));
        };
        auto* const trimA = findTrim('a');
        auto* const trimB = findTrim('b');
        auto* const modeA = dynamic_cast<juce::ComboBox*>(trimEditor.findChildWithID(
            PluginProcessor::programParameterId(MorphFX::ParameterId::RoutingMode, 'a')));
        const juce::Rectangle<int> content = trimEditor.getLocalBounds();
        check(trimA != nullptr && trimB != nullptr && modeA != nullptr &&
                  !trimA->getBounds().isEmpty() && content.contains(trimA->getBounds()) &&
                  content.contains(trimB->getBounds()) &&
                  !modeA->getBounds().intersects(trimA->getBounds()),
              "each end's trim is a dial laid out beside the routing mode");
    }

    // 6a's diffusion: the third cell of each end's routing row, so the row is three one-cell
    // controls - the mode list, the trim and the diffusion. One cell holds "Ping-pong" at
    // 66.8 px inside its 95 px box, each end's dial is laid out rather than at 0 x 0, and the
    // dial writes the parameter a host reads.
    {
        PluginProcessor spread;
        PluginEditor spreadEditor(spread);
        const auto find = [&spreadEditor](const juce::String& id) {
            return spreadEditor.findChildWithID(id);
        };
        const juce::String modeId =
            PluginProcessor::programParameterId(MorphFX::ParameterId::RoutingMode, 'a');
        const juce::String dialIdA =
            PluginProcessor::programParameterId(MorphFX::ParameterId::Diffusion, 'a');
        const juce::String dialIdB =
            PluginProcessor::programParameterId(MorphFX::ParameterId::Diffusion, 'b');
        auto* const label = dynamic_cast<juce::Label*>(find(modeId + "Label"));
        auto* const mode = dynamic_cast<juce::ComboBox*>(find(modeId));
        auto* const trim = dynamic_cast<juce::Slider*>(find(
            PluginProcessor::programParameterId(MorphFX::ParameterId::EndTrim, 'a')));
        auto* const dialA = dynamic_cast<juce::Slider*>(find(dialIdA));
        auto* const dialB = dynamic_cast<juce::Slider*>(find(dialIdB));
        const int cell = label != nullptr ? label->getWidth() : 0;
        float longest = 0.0f;
        if (mode != nullptr)
        {
            const juce::Font font = mode->getLookAndFeel().getComboBoxFont(*mode);
            for (int i = 0; i < mode->getNumItems(); ++i)
            {
                longest = juce::jmax(longest, juce::GlyphArrangement::getStringWidth(
                                                  font, mode->getItemText(i)));
            }
        }
        if (dialA != nullptr)
        {
            dialA->setValue(0.62, juce::sendNotificationSync);
        }
        auto* const reached = spread.getValueTreeState().getRawParameterValue(dialIdA);
        const float hostValue = reached != nullptr ? reached->load() : -1.0f;
        std::printf("diffusion: dial %s, routing box %d px in a %d px cell, "
                    "\"Ping-pong\" needs %.1f px, host reads %.2f\n",
                    dialA != nullptr && dialB != nullptr ? "both ends" : "missing",
                    mode != nullptr ? mode->getWidth() : 0, cell,
                    static_cast<double>(longest), static_cast<double>(hostValue));
        check(dialA != nullptr && dialB != nullptr && mode != nullptr && trim != nullptr &&
                  cell > 0 && mode->getWidth() <= cell &&
                  longest <= static_cast<float>(mode->getWidth()) &&
                  !mode->getBounds().intersects(trim->getBounds()) &&
                  !trim->getBounds().intersects(dialA->getBounds()) &&
                  spreadEditor.getLocalBounds().contains(dialA->getBounds()) &&
                  spreadEditor.getLocalBounds().contains(dialB->getBounds()),
              "the routing list keeps its longest name in one cell, beside the trim and the "
              "diffusion dial");
        check(sameValue(hostValue, 0.62f),
              "the diffusion dial writes the parameter a host reads");
    }

    // 6b's per-end tables: the pair exists only while the two ends name different sets, and
    // each graph then takes its own end's lengths. The adapter decides the end from the set, so
    // the check builds a real pair and reads both graphs' chains against a reference engine.
    {
        PluginProcessor pair;
        MorphFX::GraphTopology setB;
        setB.add(MorphFX::ModuleType::DelayA);
        setB.add(MorphFX::ModuleType::DelayB);
        pair.setModuleSet('a', MorphFX::GraphTopology::full());
        pair.setModuleSet('b', setB);
        pair.prepareToPlay(48000.0, 512);

        MorphFX::CoreEngine reference;
        reference.create(48000, 512, 2);
        const std::size_t bytesForA = reference.getDiffusionBufferBytes();
        reference.setDiffusionTable(MorphFX::DiffusionTable::B);
        reference.create(48000, 512, 2);
        const std::size_t bytesForB = reference.getDiffusionBufferBytes();

        const MorphFX::PreparedGraph* const first = pair.getCrossfade().incomingGraph();
        const std::size_t bytesA =
            first != nullptr ? first->engine().getDiffusionBufferBytes() : 0;
        // The position moves to B, and the pair builds and adopts B's graph.
        renderEnd(pair, 1.0f, 512, 4);
        const MorphFX::PreparedGraph* const second = pair.getCrossfade().incomingGraph();
        const std::size_t bytesB =
            second != nullptr ? second->engine().getDiffusionBufferBytes() : 0;
        std::printf("diffusion: A graph %zu bytes, B graph %zu bytes\n", bytesA, bytesB);
        check(bytesA == bytesForA && bytesB == bytesForB,
              "each graph of a two-set pair takes its own end's diffusion lengths");
    }

    // 8a's loop pitch: the list takes the tap-division row's spare cell, beside the division
    // and under its own label, and it writes the parameter a host reads at both ends of its
    // range.
    // The cell is one column wide, so the check measures the box against its longest name and
    // against the cell it sits in.
    {
        PluginProcessor pitch;
        PluginEditor pitchEditor(pitch);
        const juce::String pitchId =
            PluginProcessor::programParameterId(MorphFX::ParameterId::LoopPitch, 'a');
        auto* const label =
            dynamic_cast<juce::Label*>(pitchEditor.findChildWithID(pitchId + "Label"));
        auto* const box = dynamic_cast<juce::ComboBox*>(pitchEditor.findChildWithID(pitchId));
        const juce::String divisionId =
            PluginProcessor::programParameterId(MorphFX::ParameterId::TapDivision, 'a');
        auto* const divisionLabel =
            dynamic_cast<juce::Label*>(pitchEditor.findChildWithID(divisionId + "Label"));
        auto* const divisionBox =
            dynamic_cast<juce::ComboBox*>(pitchEditor.findChildWithID(divisionId));
        const int cell = label != nullptr ? label->getWidth() : 0;
        float longest = 0.0f;
        if (box != nullptr)
        {
            const juce::Font font = box->getLookAndFeel().getComboBoxFont(*box);
            for (int i = 0; i < box->getNumItems(); ++i)
            {
                longest = juce::jmax(longest, juce::GlyphArrangement::getStringWidth(
                                                  font, box->getItemText(i)));
            }
        }
        // The parameter's range starts at -12, so the list's first item is that value and a
        // host's 0 - the bypass - is its thirteenth. A list that numbered by item would call
        // the bypass "-12" and write an octave for it, so both directions are checked.
        const int shownDefault = box != nullptr ? box->getSelectedItemIndex() : -1;
        const juce::String shownText = box != nullptr ? box->getText() : juce::String();
        auto* const reached = pitch.getValueTreeState().getRawParameterValue(pitchId);
        float highEnd = -100.0f;
        float lowEnd = -100.0f;
        if (box != nullptr && reached != nullptr)
        {
            box->setSelectedItemIndex(24, juce::sendNotificationSync);
            highEnd = reached->load();
            box->setSelectedItemIndex(0, juce::sendNotificationSync);
            lowEnd = reached->load();
        }
        std::printf("loop pitch: %s, box %d px in a %d px cell, longest name %.1f px, "
                    "shows \"%s\" at a host's 0, writes %.0f at the top item and %.0f at "
                    "the bottom\n",
                    box != nullptr ? "on A's tap-division row" : "absent",
                    box != nullptr ? box->getWidth() : 0, cell,
                    static_cast<double>(longest), shownText.toRawUTF8(),
                    static_cast<double>(highEnd), static_cast<double>(lowEnd));
        check(label != nullptr && box != nullptr && divisionLabel != nullptr &&
                  divisionBox != nullptr && box->getNumItems() == 25 && cell > 0 &&
                  box->getWidth() <= cell &&
                  longest <= static_cast<float>(box->getWidth()) &&
                  pitchEditor.getLocalBounds().contains(box->getBounds()) &&
                  label->getX() == divisionLabel->getRight() &&
                  label->getY() == divisionLabel->getY() &&
                  box->getY() == divisionBox->getY() && shownDefault == 12 &&
                  shownText == "0" && sameValue(highEnd, 12.0f) &&
                  sameValue(lowEnd, -12.0f),
              "the loop pitch list sits in the tap-division row's spare cell and writes its "
              "parameter");
    }

    // 11a's loop colour: both Classic panels hold a four-item list beside the loop pitch, the
    // division row keeps its height, every list fits its one cell, and a pick writes a63/b63.
    {
        PluginProcessor colour;
        PluginEditor colourEditor(colour);
        const auto findLabel = [&colourEditor](char side, MorphFX::ParameterId id) {
            const juce::String parameterId =
                PluginProcessor::programParameterId(id, side);
            return dynamic_cast<juce::Label*>(
                colourEditor.findChildWithID(parameterId + "Label"));
        };
        const auto findBox = [&colourEditor](char side, MorphFX::ParameterId id) {
            const juce::String parameterId =
                PluginProcessor::programParameterId(id, side);
            return dynamic_cast<juce::ComboBox*>(
                colourEditor.findChildWithID(parameterId));
        };
        const auto longestItem = [](juce::ComboBox* box) {
            float longest = 0.0f;
            if (box != nullptr)
            {
                const juce::Font font = box->getLookAndFeel().getComboBoxFont(*box);
                for (int i = 0; i < box->getNumItems(); ++i)
                {
                    longest = juce::jmax(longest, juce::GlyphArrangement::getStringWidth(
                                                      font, box->getItemText(i)));
                }
            }
            return longest;
        };
        auto* const label = findLabel('a', MorphFX::ParameterId::LoopColour);
        auto* const box = findBox('a', MorphFX::ParameterId::LoopColour);
        auto* const divisionLabel = findLabel('a', MorphFX::ParameterId::TapDivision);
        auto* const divisionBox = findBox('a', MorphFX::ParameterId::TapDivision);
        auto* const pitchLabel = findLabel('a', MorphFX::ParameterId::LoopPitch);
        auto* const pitchBox = findBox('a', MorphFX::ParameterId::LoopPitch);
        auto* const bankName =
            dynamic_cast<juce::Component*>(colourEditor.findChildWithID("bankName"));
        auto* const labelB = findLabel('b', MorphFX::ParameterId::LoopColour);
        const int bCell = labelB != nullptr ? labelB->getWidth() : 0;
        juce::String shownItems;
        if (box != nullptr)
        {
            for (int i = 0; i < box->getNumItems(); ++i)
            {
                shownItems << (i == 0 ? "" : " ") << box->getItemText(i);
            }
        }
        const int cell = label != nullptr ? label->getWidth() : 0;
        auto* const reachedA = colour.getValueTreeState().getRawParameterValue(
            PluginProcessor::programParameterId(MorphFX::ParameterId::LoopColour, 'a'));
        auto* const reachedB = colour.getValueTreeState().getRawParameterValue(
            PluginProcessor::programParameterId(MorphFX::ParameterId::LoopColour, 'b'));
        auto* const boxB = findBox('b', MorphFX::ParameterId::LoopColour);
        const bool panelsHoldList = boxB != nullptr && labelB != nullptr &&
                                    boxB->getNumItems() == 4 && bCell > 0;
        float aOld = -1.0f;
        float aWarm = -1.0f;
        float bWorn = -1.0f;
        if (box != nullptr && reachedA != nullptr && reachedB != nullptr)
        {
            box->setSelectedItemIndex(3, juce::sendNotificationSync);
            aOld = reachedA->load();
            box->setSelectedItemIndex(1, juce::sendNotificationSync);
            aWarm = reachedA->load();
            box->setSelectedItemIndex(0, juce::sendNotificationSync);
        }
        if (boxB != nullptr && reachedB != nullptr)
        {
            boxB->setSelectedItemIndex(2, juce::sendNotificationSync);
            bWorn = reachedB->load();
            boxB->setSelectedItemIndex(0, juce::sendNotificationSync);
        }
        const auto boxInside = [](juce::ComboBox* list, juce::Label* name) {
            return list != nullptr && name != nullptr && list->getX() >= name->getX() &&
                   list->getRight() <= name->getRight();
        };
        const bool fits = divisionBox != nullptr && pitchBox != nullptr &&
                          divisionBox->getWidth() <= cell &&
                          pitchBox->getWidth() <= cell && box != nullptr &&
                          box->getWidth() <= cell &&
                          longestItem(divisionBox) <= divisionBox->getWidth() &&
                          longestItem(pitchBox) <= pitchBox->getWidth() &&
                          longestItem(box) <= box->getWidth() &&
                          boxInside(divisionBox, divisionLabel) &&
                          boxInside(pitchBox, pitchLabel) && boxInside(box, label);
        const bool placed = label != nullptr && box != nullptr && divisionLabel != nullptr &&
                            pitchLabel != nullptr && bankName != nullptr &&
                            divisionLabel->getWidth() == cell &&
                            pitchLabel->getWidth() == cell &&
                            pitchLabel->getX() == divisionLabel->getRight() &&
                            label->getX() == pitchLabel->getRight() &&
                            label->getY() == divisionLabel->getY() &&
                            box->getY() == divisionBox->getY() &&
                            colourEditor.getLocalBounds().contains(label->getBounds()) &&
                            colourEditor.getLocalBounds().contains(box->getBounds()) &&
                            box->getBottom() < bankName->getY();
        std::printf("loop colour: items \"%s\", box %d px in a %d px cell, longest %.1f px, "
                    "picks %.3f / %.3f / %.3f\n",
                    shownItems.toRawUTF8(), box != nullptr ? box->getWidth() : 0, cell,
                    static_cast<double>(longestItem(box)), static_cast<double>(aOld),
                    static_cast<double>(aWarm), static_cast<double>(bWorn));
        const bool panelANamed = label != nullptr && box != nullptr &&
                                 box->getNumItems() == 4 &&
                                 shownItems == "Clean Warm Worn Old" &&
                                 box->getSelectedItemIndex() == 0;
        juce::String shownB;
        if (boxB != nullptr)
        {
            for (int i = 0; i < boxB->getNumItems(); ++i)
            {
                shownB << (i == 0 ? "" : " ") << boxB->getItemText(i);
            }
        }
        check(panelANamed && panelsHoldList && shownB == "Clean Warm Worn Old",
              "both Classic panels hold a four-item Loop Colour list in stop order");
        check(fits && placed,
              "Loop Colour, Loop Pitch and Tap Division each fit one cell and clear the bank row");
        check(sameValue(aOld, 1.0f) && sameValue(aWarm, 1.0f / 3.0f) &&
                  sameValue(bWorn, 2.0f / 3.0f),
              "a Loop Colour pick writes its stop value to a63 or b63");
    }

    // 11a's loop colour is linear over 0..1, so a morph keeps the fraction between the stops
    // rather than taking the nearer end.
    {
        PluginProcessor colourMorph;
        colourMorph.prepareToPlay(44100.0, 256);
        setSide(colourMorph, MorphFX::ParameterId::LoopColour, 'a', 0.0f);
        setSide(colourMorph, MorphFX::ParameterId::LoopColour, 'b', 1.0f);
        const auto colourAt = [&colourMorph](float position) {
            if (auto* parameter = colourMorph.getValueTreeState().getParameter(
                    PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition)))
            {
                parameter->setValueNotifyingHost(MorphFX::normaliseParameter(
                    MorphFX::ParameterId::MorphPosition, position));
            }
            juce::AudioBuffer<float> buffer(2, 256);
            buffer.clear();
            juce::MidiBuffer midi;
            colourMorph.processBlock(buffer, midi);
            return colourMorph.getEngine().getParameter(MorphFX::ParameterId::LoopColour);
        };
        const float atA = colourAt(0.0f);
        const float atMiddle = colourAt(0.5f);
        const float atB = colourAt(1.0f);
        std::printf("loop colour morph: A %.3f, middle %.3f, B %.3f\n",
                    static_cast<double>(atA), static_cast<double>(atMiddle),
                    static_cast<double>(atB));
        check(sameValue(atA, 0.0f) && sameValue(atMiddle, 0.5f) && sameValue(atB, 1.0f),
              "a Clean-to-Old morph reads 0.5 at Position 0.5");
    }

    // 4.6's switches: each end's mute is a toggle on its own panel's heading, and the master
    // puts both there at once. They are parameters, so a host's lane and this surface are one
    // value; the master is the two of them rather than a third, which is what the last check
    // is about.
    {
        PluginProcessor muted;
        PluginEditor muteEditor(muted);
        const auto findButton = [&muteEditor](const juce::String& id) {
            return dynamic_cast<juce::Button*>(muteEditor.findChildWithID(id));
        };
        auto* const muteA =
            findButton(PluginProcessor::parameterId(MorphFX::ParameterId::MuteA));
        auto* const muteB =
            findButton(PluginProcessor::parameterId(MorphFX::ParameterId::MuteB));
        auto* const effect = findButton("effectOn");
        const juce::Rectangle<int> content = muteEditor.getLocalBounds();
        check(muteA != nullptr && muteB != nullptr && effect != nullptr &&
                  !muteA->getBounds().isEmpty() && content.contains(muteA->getBounds()) &&
                  content.contains(muteB->getBounds()) &&
                  content.contains(effect->getBounds()) &&
                  !muteA->getBounds().intersects(muteB->getBounds()) &&
                  !muteA->getBounds().intersects(effect->getBounds()),
              "each end's mute is a switch on its panel, with the effect's in the title row");

        // The switch takes most of the heading's width, and the heading carries the end's name,
        // its position and whether its register slot is provisional. Laid out is not the same
        // as legible: the label has to hold that longest text at its own size, without the
        // shrink a label applies before it clips, and it must stop before the switch starts.
        const auto headingFor = [&muteEditor](std::size_t side) {
            return dynamic_cast<juce::Label*>(muteEditor.findChildWithID(
                side == 0 ? "panelHeadingA" : "panelHeadingB"));
        };
        bool headingsHoldTheirText = true;
        bool headingsClearTheirSwitches = true;
        juce::String headingRoom;
        for (std::size_t side = 0; side < 2; ++side)
        {
            auto* const heading = headingFor(side);
            auto* const endSwitch = (side == 0) ? muteA : muteB;
            if (heading == nullptr || endSwitch == nullptr)
            {
                headingsHoldTheirText = false;
                headingsClearTheirSwitches = false;
                continue;
            }
            const juce::String longest =
                juce::String(side == 0 ? "A end (position 0)" : "B end (position 1)") +
                ", provisional";
            const float needed =
                juce::GlyphArrangement::getStringWidth(heading->getFont(), longest);
            headingsHoldTheirText = headingsHoldTheirText &&
                                    static_cast<float>(heading->getWidth()) >= needed;
            headingsClearTheirSwitches =
                headingsClearTheirSwitches &&
                !heading->getBounds().intersects(endSwitch->getBounds()) &&
                heading->getRight() <= endSwitch->getX();
            headingRoom << (side == 0 ? "" : ", ") << (side == 0 ? "A " : "B ")
                        << heading->getWidth() << " px for " << juce::roundToInt(needed);
        }
        std::printf("panel headings: %s%s\n", headingRoom.toRawUTF8(),
                    (headingsHoldTheirText && headingsClearTheirSwitches) ? "" : " MISMATCH");
        check(headingsHoldTheirText,
              "each panel heading is wide enough for its longest text beside the switch");
        check(headingsClearTheirSwitches, "each heading stops before its end's switch");

        const auto value = [&muted](MorphFX::ParameterId id) {
            const auto* raw = muted.getValueTreeState().getRawParameterValue(
                PluginProcessor::parameterId(id));
            return raw != nullptr ? raw->load() : -1.0f;
        };
        // A toggle's own notification runs the attachment, which is the press's effect.
        if (muteA != nullptr) {
            muteA->setToggleState(true, juce::sendNotification);
        }
        check(value(MorphFX::ParameterId::MuteA) >= 0.5f &&
                  value(MorphFX::ParameterId::MuteB) < 0.5f &&
                  std::abs(globalValue(muted, MorphFX::ParameterId::MuteA) - 1.0f) < 1.0e-6f,
              "an end's mute writes its own parameter and leaves the other end alone");

        // The master's press is its handler: clickingTogglesState would toggle the button, so
        // the state a press leaves is set first, then the handler runs.
        if (effect != nullptr) {
            effect->setToggleState(false, juce::dontSendNotification);
            effect->onClick();
        }
        const bool masterOff = effect != nullptr &&
                               value(MorphFX::ParameterId::MuteA) >= 0.5f &&
                               value(MorphFX::ParameterId::MuteB) >= 0.5f &&
                               !effect->getToggleState();
        if (effect != nullptr) {
            effect->setToggleState(true, juce::dontSendNotification);
            effect->onClick();
        }
        const bool masterOn = effect != nullptr &&
                              value(MorphFX::ParameterId::MuteA) < 0.5f &&
                              value(MorphFX::ParameterId::MuteB) < 0.5f &&
                              effect->getToggleState();
        check(masterOff && masterOn,
              "the effect's switch mutes both ends, comes back, and reads as either live");

        // The master is not a parameter of its own: it reads the two switches on the editor's
        // timer, which is the only path a host's lane can reach it by. Nothing pumps that timer
        // unless this asks, so the pump is the check - both ends through the parameters leave
        // the switch reading off, and putting one end back brings it on again.
        setGlobal(muted, MorphFX::ParameterId::MuteA, 1.0f);
        setGlobal(muted, MorphFX::ParameterId::MuteB, 1.0f);
        juce::MessageManager::getInstance()->runDispatchLoopUntil(300);
        const bool followsBothOff = effect != nullptr && !effect->getToggleState();
        setGlobal(muted, MorphFX::ParameterId::MuteB, 0.0f);
        juce::MessageManager::getInstance()->runDispatchLoopUntil(300);
        const bool followsOneOn = effect != nullptr && effect->getToggleState();
        check(followsBothOff && followsOneOn,
              "the effect's switch follows the two parameters: off with both, on with one");

        // A page replaces the panels, and the manual says what that means for the switches:
        // the pair's master stays, because the effect's state is not one surface's, and the
        // per-end switches go with the panels, because each is part of the end it turns off.
        // The check holds the guide to it rather than leaving the difference to be discovered.
        bool pagesKeepTheMaster = true;
        bool panelsTakeTheEnds = true;
        for (const char* pageId : {"matrixPage", "modernPage", "sequencerPage", "livePage"})
        {
            if (auto* page = dynamic_cast<juce::Button*>(
                    muteEditor.findChildWithID(pageId)))
            {
                page->setToggleState(true, juce::sendNotification);
            }
            pagesKeepTheMaster = pagesKeepTheMaster && effect != nullptr &&
                                 effect->isVisible();
            panelsTakeTheEnds = panelsTakeTheEnds && muteA != nullptr && muteB != nullptr &&
                                !muteA->isVisible() && !muteB->isVisible();
        }
        // Back to the panels, so what the rest of the block is about is the page a player
        // starts on.
        if (auto* classic = dynamic_cast<juce::Button*>(
                muteEditor.findChildWithID("classicPage")))
        {
            classic->setToggleState(true, juce::sendNotification);
        }
        check(pagesKeepTheMaster && panelsTakeTheEnds && muteA->isVisible() &&
                  muteB->isVisible() && effect->isVisible(),
              "a page keeps the effect switch and takes the two end switches with it");
    }

    // 8.3: a press holds while the button is down. Freeze and Mute are the four switches a
    // footswitch drives, so a held press closes its switch and a release before the hold time
    // leaves it latched. The mouse event's own time is the press's length, so the check reads a
    // 40 ms tap and a 400 ms hold without waiting for either one.
    {
        PluginProcessor holding;
        // A block runs before the switch is read, so the instance is prepared for one, as a
        // host prepares it before the first call.
        holding.prepareToPlay(44100.0, 256);
        PluginEditor holdEditor(holding);
        const auto findSwitch = [&holdEditor](MorphFX::ParameterId id) {
            return dynamic_cast<juce::Button*>(
                holdEditor.findChildWithID(PluginProcessor::parameterId(id)));
        };
        auto* const freezeA = findSwitch(MorphFX::ParameterId::FreezeA);
        auto* const muteA = findSwitch(MorphFX::ParameterId::MuteA);
        const auto switchValue = [&holding](MorphFX::ParameterId id) {
            const auto* raw = holding.getValueTreeState().getRawParameterValue(
                PluginProcessor::parameterId(id));
            return raw != nullptr ? raw->load() : -1.0f;
        };
        check(freezeA != nullptr && muteA != nullptr,
              "the freeze and mute switches the gesture drives are on the surface");
        if (freezeA != nullptr && muteA != nullptr)
        {
            const juce::Time start = juce::Time::getCurrentTime();
            const auto at = [start](int milliseconds) {
                return start + juce::RelativeTime::milliseconds(milliseconds);
            };

            // A press, held: the switch closes at once, and the block that follows reads the
            // freeze the button shows, so the echo is held and not only the lamp lit.
            sendSwitchEvent(*freezeA, &juce::Component::mouseDown, at(0), at(0));
            const bool freezePressed = switchValue(MorphFX::ParameterId::FreezeA) >= 0.5f;
            juce::AudioBuffer<float> heldBlock(2, 256);
            heldBlock.clear();
            juce::MidiBuffer heldMidi;
            holding.processBlock(heldBlock, heldMidi);
            const bool freezeReached =
                holding.getEngine().getParameter(MorphFX::ParameterId::FreezeA) >= 0.5f;
            check(freezePressed && freezeReached,
                  "a press closes the freeze while the button is down");

            // A tap: the release comes before the hold time, so the switch stays where the
            // press put it.
            sendSwitchEvent(*freezeA, &juce::Component::mouseUp, at(40), at(0));
            const bool freezeTapped = switchValue(MorphFX::ParameterId::FreezeA) >= 0.5f;
            check(freezeTapped, "a short press of the freeze latches it");

            // A second press on the latch: the switch is on while the finger is down and the
            // tap takes the latch off, because a latch is a press that flips.
            sendSwitchEvent(*freezeA, &juce::Component::mouseDown, at(100), at(100));
            const bool freezeSecondDown = switchValue(MorphFX::ParameterId::FreezeA) >= 0.5f;
            sendSwitchEvent(*freezeA, &juce::Component::mouseUp, at(140), at(100));
            const bool freezeSecondUp = switchValue(MorphFX::ParameterId::FreezeA) < 0.5f;
            check(freezeSecondDown && freezeSecondUp,
                  "a second press of the freeze takes its latch off");

            // A hold: the switch is closed for as long as the button is down, and the release
            // opens it, so a hand on a footswitch holds the echo and then lets it go.
            sendSwitchEvent(*freezeA, &juce::Component::mouseDown, at(200), at(200));
            const bool freezeHeldDown = switchValue(MorphFX::ParameterId::FreezeA) >= 0.5f;
            sendSwitchEvent(*freezeA, &juce::Component::mouseUp, at(600), at(200));
            const bool freezeLetGo = switchValue(MorphFX::ParameterId::FreezeA) < 0.5f;
            check(freezeHeldDown && freezeLetGo,
                  "a held freeze ends when the button is let go");

            // A press that leaves the button without lifting ends there: a hand that slides
            // off must not leave the echo frozen.
            sendSwitchEvent(*freezeA, &juce::Component::mouseDown, at(700), at(700));
            const bool freezeBeforeLeave = switchValue(MorphFX::ParameterId::FreezeA) >= 0.5f;
            sendSwitchEvent(*freezeA, &juce::Component::mouseExit, at(740), at(700));
            const bool freezeAfterLeave = switchValue(MorphFX::ParameterId::FreezeA) < 0.5f;
            sendSwitchEvent(*freezeA, &juce::Component::mouseUp, at(800), at(700));
            check(freezeBeforeLeave && freezeAfterLeave &&
                      switchValue(MorphFX::ParameterId::FreezeA) < 0.5f,
                  "a press that leaves the button ends its hold");

            // The mute switch is the same gesture: a hold holds the mute while the button is
            // down, and a tap latches it.
            sendSwitchEvent(*muteA, &juce::Component::mouseDown, at(900), at(900));
            const bool muteHeldDown = switchValue(MorphFX::ParameterId::MuteA) >= 0.5f;
            sendSwitchEvent(*muteA, &juce::Component::mouseUp, at(1300), at(900));
            const bool muteLetGo = switchValue(MorphFX::ParameterId::MuteA) < 0.5f;
            sendSwitchEvent(*muteA, &juce::Component::mouseDown, at(1400), at(1400));
            sendSwitchEvent(*muteA, &juce::Component::mouseUp, at(1440), at(1400));
            const bool muteTapped = switchValue(MorphFX::ParameterId::MuteA) >= 0.5f;
            check(muteHeldDown && muteLetGo, "a held mute ends when the button is let go");
            check(muteTapped, "a short press of the mute latches it");

            // The light reaches a screen reader too. The hold is not a toggle button's click,
            // so the reader must still hear a switch with an on and an off: the handler's state
            // is checkable, and checked only while the switch is lit. The value the reader
            // speaks is the same figure, for a reader that reads words and not state.
            // Button keeps createAccessibilityHandler() protected, so the calls go through a
            // Component reference, as the switch events above do with the mouse handlers.
            const auto handlerOf = [](juce::Button* button) {
                return button != nullptr
                           ? static_cast<juce::Component&>(*button).createAccessibilityHandler()
                           : nullptr;
            };
            const auto readerState = [&handlerOf](juce::Button* button) {
                const auto handler = handlerOf(button);
                return handler != nullptr ? handler->getCurrentState()
                                          : juce::AccessibleState();
            };
            const auto readerValue = [&handlerOf](juce::Button* button) {
                const auto handler = handlerOf(button);
                const auto* value = handler != nullptr ? handler->getValueInterface() : nullptr;
                return value != nullptr ? value->getCurrentValueAsString()
                                       : juce::String("<none>");
            };

            // The freeze is dark after the press that left it. A tap lights it, a second tap
            // puts it out, and the reader must follow both.
            sendSwitchEvent(*freezeA, &juce::Component::mouseDown, at(1500), at(1500));
            sendSwitchEvent(*freezeA, &juce::Component::mouseUp, at(1540), at(1500));
            const auto freezeOn = readerState(freezeA);
            const juce::String freezeValueOn = readerValue(freezeA);
            sendSwitchEvent(*freezeA, &juce::Component::mouseDown, at(1600), at(1600));
            sendSwitchEvent(*freezeA, &juce::Component::mouseUp, at(1640), at(1600));
            const auto freezeOff = readerState(freezeA);
            const juce::String freezeValueOff = readerValue(freezeA);

            // The mute is the other pair, and it is lit at this point.
            const auto muteOn = readerState(muteA);
            const juce::String muteValueOn = readerValue(muteA);

            std::printf("reader: freeze %d/%d '%s' off %d/%d '%s' mute %d/%d '%s'\n",
                        freezeOn.isCheckable(), freezeOn.isChecked(),
                        freezeValueOn.toRawUTF8(), freezeOff.isCheckable(),
                        freezeOff.isChecked(), freezeValueOff.toRawUTF8(), muteOn.isCheckable(),
                        muteOn.isChecked(), muteValueOn.toRawUTF8());
            check(freezeOn.isCheckable() && freezeOff.isCheckable() &&
                      muteOn.isCheckable(),
                  "a freeze and a mute switch are switches to a screen reader, lit or dark");
            check(freezeOn.isChecked() && !freezeOff.isChecked() && muteOn.isChecked(),
                  "the reader's checked state follows the switch's light");
            check(freezeValueOn == "On" && freezeValueOff == "Off" && muteValueOn == "On",
                  "the reader's value names the switch's state");

            std::printf("momentary switches: freeze press %d tap %d second %d hold %d leave ",
                        freezePressed, freezeTapped, freezeSecondDown, freezeHeldDown);
            std::printf("%d, mute hold %d tap %d\n", freezeAfterLeave, muteHeldDown,
                        muteTapped);
        }
    }


    // 12.2's drift autopilot dials: two pair rotaries on the sequencer page under the steps,
    // each named by its label and inside the page.
    {
        PluginProcessor drifting;
        PluginEditor driftEditor(drifting);
        auto* const page = driftEditor.findChildWithID("sequencerPageArea");
        const auto findDial = [page](MorphFX::ParameterId id) -> juce::Slider* {
            return page != nullptr ? dynamic_cast<juce::Slider*>(
                                         page->findChildWithID(PluginProcessor::parameterId(id)))
                                   : nullptr;
        };
        const auto findLabel = [page](MorphFX::ParameterId id) -> juce::Label* {
            return page != nullptr
                       ? dynamic_cast<juce::Label*>(page->findChildWithID(
                             PluginProcessor::parameterId(id) + "Label"))
                       : nullptr;
        };
        auto* const depth = findDial(MorphFX::ParameterId::DriftDepth);
        auto* const speed = findDial(MorphFX::ParameterId::DriftSpeed);
        auto* const swing = findDial(MorphFX::ParameterId::EchoSwing);
        auto* const depthLabel = findLabel(MorphFX::ParameterId::DriftDepth);
        auto* const speedLabel = findLabel(MorphFX::ParameterId::DriftSpeed);
        auto* const swingLabel = findLabel(MorphFX::ParameterId::EchoSwing);
        bool laidOut = page != nullptr && depth != nullptr && speed != nullptr &&
                       swing != nullptr && depthLabel != nullptr && speedLabel != nullptr &&
                       swingLabel != nullptr;
        if (laidOut)
        {
            const juce::Rectangle<int> inner = page->getLocalBounds();
            laidOut = inner.contains(depth->getBounds()) && inner.contains(speed->getBounds()) &&
                      inner.contains(swing->getBounds()) &&
                      inner.contains(depthLabel->getBounds()) &&
                      inner.contains(speedLabel->getBounds()) &&
                      inner.contains(swingLabel->getBounds()) &&
                      depthLabel->getText() == "Drift Depth" &&
                      speedLabel->getText() == "Drift Speed (Hz)" &&
                      swingLabel->getText() == "Echo Swing" &&
                      depth->getBounds().getWidth() >= 80 &&
                      speed->getBounds().getWidth() >= 80 &&
                      swing->getBounds().getWidth() >= 80 &&
                      !depth->getBounds().intersects(speed->getBounds()) &&
                      !speed->getBounds().intersects(swing->getBounds()) &&
                      !swing->getBounds().intersects(depth->getBounds()) &&
                      !depth->getBounds().intersects(depthLabel->getBounds()) &&
                      !speed->getBounds().intersects(speedLabel->getBounds()) &&
                      !swing->getBounds().intersects(swingLabel->getBounds());
        }
        std::printf("drift dials: depth %dx%d at %d, speed %dx%d at %d, swing %dx%d at %d%s\n",
                    depth != nullptr ? depth->getWidth() : 0,
                    depth != nullptr ? depth->getHeight() : 0,
                    depth != nullptr ? depth->getX() : -1,
                    speed != nullptr ? speed->getWidth() : 0,
                    speed != nullptr ? speed->getHeight() : 0,
                    speed != nullptr ? speed->getX() : -1,
                    swing != nullptr ? swing->getWidth() : 0,
                    swing != nullptr ? swing->getHeight() : 0,
                    swing != nullptr ? swing->getX() : -1, laidOut ? "" : " MISMATCH");
        check(laidOut,
              "the sequencer page carries Drift Depth, Drift Speed and Echo Swing under its steps");
    }

    // 14.1's tape stop button: a momentary button on the drift row, clear of Echo Swing. A
    // press writes 1 while held, and a release or a pointer exit writes 0, so the button is
    // the gesture rather than a latch.
    {
        PluginProcessor stopping;
        PluginEditor tapeEditor(stopping);
        auto* const page = tapeEditor.findChildWithID("sequencerPageArea");
        const juce::String id =
            PluginProcessor::parameterId(MorphFX::ParameterId::TapeStop);
        auto* const tape =
            page != nullptr ? dynamic_cast<juce::Button*>(page->findChildWithID(id)) : nullptr;
        auto* const swing =
            page != nullptr
                ? page->findChildWithID(PluginProcessor::parameterId(
                      MorphFX::ParameterId::EchoSwing))
                : nullptr;
        bool laidOut = page != nullptr && tape != nullptr && swing != nullptr;
        if (laidOut)
        {
            const juce::Rectangle<int> inner = page->getLocalBounds();
            laidOut = inner.contains(tape->getBounds()) &&
                      tape->getButtonText() == "Tape Stop" &&
                      tape->getBounds().getWidth() >= 80 &&
                      !tape->getBounds().intersects(swing->getBounds());
        }
        const auto value = [&stopping](MorphFX::ParameterId parameter) {
            const auto* raw = stopping.getValueTreeState().getRawParameterValue(
                PluginProcessor::parameterId(parameter));
            return raw != nullptr ? raw->load() : -1.0f;
        };
        bool pressHolds = false;
        bool releaseClears = false;
        bool exitClears = false;
        bool pointerFocusClears = false;
        bool keyFocusClears = false;
        bool returnHolds = false;
        bool returnClears = false;
        bool spaceHolds = false;
        bool spaceClears = false;
        bool hostKeyRefused = false;
        if (tape != nullptr)
        {
            const juce::Time when = juce::Time::getCurrentTime();
            auto* const tapeKey = dynamic_cast<MomentaryButton*>(tape);
            const auto cleared = [&] {
                return value(MorphFX::ParameterId::TapeStop) < 0.5f &&
                       !tape->getToggleState();
            };
            const auto held = [&] {
                return value(MorphFX::ParameterId::TapeStop) >= 0.5f &&
                       tape->getToggleState();
            };
            sendSwitchEvent(*tape, &juce::Component::mouseDown, when, when);
            pressHolds = held();
            sendSwitchEvent(*tape, &juce::Component::mouseUp, when, when);
            releaseClears = cleared();
            sendSwitchEvent(*tape, &juce::Component::mouseDown, when, when);
            sendSwitchEvent(*tape, &juce::Component::mouseExit, when, when);
            exitClears = cleared();
            sendSwitchEvent(*tape, &juce::Component::mouseDown, when, when);
            if (tapeKey != nullptr)
            {
                tapeKey->focusLost(juce::Component::focusChangedDirectly);
            }
            pointerFocusClears = cleared();

            // Keyboard activation (K5): Return and space hold the gesture while the key is
            // down and end it on release or focus loss. The light must follow the parameter
            // on both edges, and a key the host owns must leave both alone.
            const bool shown = tapeEditor.keyPressed(
                juce::KeyPress('4', juce::ModifierKeys::altModifier, 0));
            const bool focused = tapeEditor.focusControlWithId(id);
            returnHolds = shown && focused && tapeKey != nullptr &&
                          tapeEditor.keyPressed(juce::KeyPress(juce::KeyPress::returnKey)) &&
                          held();
            if (tapeKey != nullptr)
            {
                tapeKey->keyStateChanged(false);
            }
            returnClears = cleared();
            if (tapeKey != nullptr)
            {
                tapeKey->keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
                tapeKey->focusLost(juce::Component::focusChangedDirectly);
            }
            keyFocusClears = cleared();
            spaceHolds = focused && tapeKey != nullptr &&
                         tapeKey->keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)) &&
                         held();
            if (tapeKey != nullptr)
            {
                tapeKey->keyStateChanged(false);
            }
            spaceClears = cleared();
            hostKeyRefused = focused &&
                             !tapeEditor.keyPressed(juce::KeyPress(
                                 juce::KeyPress::returnKey,
                                 juce::ModifierKeys::ctrlModifier, 0)) &&
                             cleared();
        }
        std::printf("tape stop: %dx%d at %d,%d press %d release %d exit %d "
                    "focus %d/%d Return %d/%d space %d/%d host key %d%s\n",
                    tape != nullptr ? tape->getWidth() : 0,
                    tape != nullptr ? tape->getHeight() : 0,
                    tape != nullptr ? tape->getX() : -1,
                    tape != nullptr ? tape->getY() : -1, pressHolds ? 1 : 0,
                    releaseClears ? 1 : 0, exitClears ? 1 : 0,
                    pointerFocusClears ? 1 : 0, keyFocusClears ? 1 : 0,
                    returnHolds ? 1 : 0, returnClears ? 1 : 0,
                    spaceHolds ? 1 : 0, spaceClears ? 1 : 0,
                    hostKeyRefused ? 1 : 0, laidOut ? "" : " MISMATCH");
        check(laidOut, "the sequencer page carries a Tape Stop button on the drift row");
        check(pressHolds, "holding Tape Stop writes its held value");
        check(releaseClears, "releasing Tape Stop writes its released value");
        check(exitClears, "leaving Tape Stop ends the hold");
        check(pointerFocusClears, "losing focus ends a pointer hold");
        check(keyFocusClears, "losing focus ends a key hold");
        check(returnHolds, "Return holds Tape Stop and writes its held value");
        check(returnClears, "releasing Return ends Tape Stop and its light");
        check(spaceHolds, "space holds Tape Stop and writes its held value");
        check(spaceClears, "releasing space ends Tape Stop and its light");
        check(hostKeyRefused, "a host's Ctrl and Return leaves Tape Stop alone");
    }

    // 16.1's echo rhythm gate: a heading, switch, division picker, hint and eight step toggles
    // under the drift row. Each control writes its host parameter, the pattern survives a
    // project save and reopen, and a reopened window draws the saved lights.
    {
        PluginProcessor gateProcessor;
        PluginEditor gateEditor(gateProcessor);
        const auto stepId = [](std::size_t index) {
            return static_cast<MorphFX::ParameterId>(
                static_cast<std::uint32_t>(MorphFX::ParameterId::EchoGateStep1) +
                static_cast<std::uint32_t>(index));
        };
        auto* const page = gateEditor.findChildWithID("sequencerPageArea");
        auto* const heading = page != nullptr
                                  ? dynamic_cast<juce::Label*>(
                                        page->findChildWithID("echoGateHeading"))
                                  : nullptr;
        auto* const hint = page != nullptr
                               ? dynamic_cast<juce::Label*>(
                                     page->findChildWithID("echoGateHint"))
                               : nullptr;
        const juce::String onId =
            PluginProcessor::parameterId(MorphFX::ParameterId::EchoGateOn);
        const juce::String lengthId =
            PluginProcessor::parameterId(MorphFX::ParameterId::EchoGateLengthBeats);
        auto* const on = page != nullptr
                             ? dynamic_cast<juce::ToggleButton*>(page->findChildWithID(onId))
                             : nullptr;
        auto* const lengthBox = page != nullptr
                                    ? dynamic_cast<juce::ComboBox*>(
                                          page->findChildWithID(lengthId))
                                    : nullptr;
        auto* const lengthLabel = page != nullptr
                                      ? dynamic_cast<juce::Label*>(
                                            page->findChildWithID(lengthId + "Label"))
                                      : nullptr;
        std::array<juce::ToggleButton*, PluginProcessor::kEchoGateStepCount> stepToggles{};
        bool stepsFound = true;
        for (std::size_t i = 0; i < PluginProcessor::kEchoGateStepCount; ++i)
        {
            stepToggles[i] =
                page != nullptr
                    ? dynamic_cast<juce::ToggleButton*>(
                          page->findChildWithID(PluginProcessor::parameterId(stepId(i))))
                    : nullptr;
            stepsFound = stepsFound && stepToggles[i] != nullptr;
        }
        bool laidOut = page != nullptr && heading != nullptr && hint != nullptr && on != nullptr &&
                       lengthBox != nullptr && lengthLabel != nullptr && stepsFound;
        if (laidOut)
        {
            const auto contains = [page](juce::Component* component) {
                return component != nullptr && component->getHeight() > 0 &&
                       page->getLocalBounds().reduced(8).contains(component->getBounds());
            };
            laidOut = contains(heading) && contains(hint) && contains(on) &&
                      contains(lengthBox) && contains(lengthLabel);
            for (std::size_t i = 0; i < PluginProcessor::kEchoGateStepCount; ++i)
            {
                laidOut = laidOut && contains(stepToggles[i]) &&
                          stepToggles[i]->getButtonText() ==
                              "Step " + juce::String(static_cast<int>(i) + 1) &&
                          stepToggles[i]->getBounds().getWidth() >= 60;
                if (i > 0)
                {
                    laidOut = laidOut &&
                              !stepToggles[i]->getBounds().intersects(
                                  stepToggles[i - 1]->getBounds());
                }
            }
            laidOut = laidOut && heading->getText().startsWith("Echo Gate") &&
                      on->getButtonText() == "Echo Gate On" &&
                      lengthLabel->getText() == "Step Division" &&
                      lengthBox->getSelectedItemIndex() == 1;
            std::printf("echo gate: heading %d px, on %d px, division %d px, steps %d px\n",
                        heading->getWidth(), on->getWidth(), lengthBox->getWidth(),
                        stepToggles[0]->getWidth());
        }
        check(laidOut, "the sequencer page carries the echo gate under its drift row");

        bool writes = false;
        bool survives = false;
        bool lights = false;
        if (laidOut)
        {
            const bool pattern[PluginProcessor::kEchoGateStepCount] = {true, true, false,
                                                                       true, false, false,
                                                                       true, true};
            on->setToggleState(true, juce::sendNotification);
            lengthBox->setSelectedItemIndex(2, juce::sendNotificationSync);
            for (std::size_t i = 0; i < PluginProcessor::kEchoGateStepCount; ++i)
            {
                stepToggles[i]->setToggleState(pattern[i], juce::sendNotification);
            }
            const auto valueOf = [](PluginProcessor& source, MorphFX::ParameterId id) {
                const auto* raw = source.getValueTreeState().getRawParameterValue(
                    PluginProcessor::parameterId(id));
                return raw != nullptr ? raw->load() : -1.0f;
            };
            const auto patternSaved = [&](PluginProcessor& source) {
                bool matches = valueOf(source, MorphFX::ParameterId::EchoGateOn) >= 0.5f &&
                               sameValue(valueOf(source, MorphFX::ParameterId::EchoGateLengthBeats),
                                         1.0f);
                for (std::size_t i = 0; i < PluginProcessor::kEchoGateStepCount; ++i)
                {
                    matches = matches &&
                              ((valueOf(source, stepId(i)) >= 0.5f) == pattern[i]);
                }
                return matches;
            };
            writes = patternSaved(gateProcessor);

            juce::MemoryBlock saved;
            gateProcessor.getStateInformation(saved);
            PluginProcessor reopened;
            reopened.setStateInformation(saved.getData(),
                                         static_cast<int>(saved.getSize()));
            survives = patternSaved(reopened);

            PluginEditor reopenedEditor(reopened);
            const auto* const reopenedPage =
                reopenedEditor.findChildWithID("sequencerPageArea");
            auto* const reopenedOn =
                reopenedPage != nullptr
                    ? dynamic_cast<juce::ToggleButton*>(
                          reopenedPage->findChildWithID(onId))
                    : nullptr;
            auto* const reopenedLength =
                reopenedPage != nullptr
                    ? dynamic_cast<juce::ComboBox*>(reopenedPage->findChildWithID(lengthId))
                    : nullptr;
            lights = reopenedOn != nullptr && reopenedOn->getToggleState() &&
                     reopenedLength != nullptr && reopenedLength->getSelectedItemIndex() == 2;
            for (std::size_t i = 0; i < PluginProcessor::kEchoGateStepCount && lights; ++i)
            {
                auto* const step =
                    reopenedPage != nullptr
                        ? dynamic_cast<juce::ToggleButton*>(
                              reopenedPage->findChildWithID(
                                  PluginProcessor::parameterId(stepId(i))))
                        : nullptr;
                lights = step != nullptr && step->getToggleState() == pattern[i];
            }
        }
        check(writes, "the echo gate controls write the host parameters");
        check(survives, "the echo gate pattern survives a project save and reopen");
        check(lights, "a reopened window draws the saved echo gate pattern");
    }

    // 17.1's reverse echo block: a heading, hint and two dials under the echo gate. Each dial
    // writes its host parameter, both values survive a project save and reopen, and a reopened
    // window draws the saved values.
    {
        PluginProcessor reverseProcessor;
        PluginEditor reverseEditor(reverseProcessor);
        auto* const page = reverseEditor.findChildWithID("sequencerPageArea");
        auto* const heading = page != nullptr
                                  ? dynamic_cast<juce::Label*>(
                                        page->findChildWithID("reverseEchoHeading"))
                                  : nullptr;
        auto* const hint = page != nullptr
                               ? dynamic_cast<juce::Label*>(
                                     page->findChildWithID("reverseEchoHint"))
                               : nullptr;
        const juce::String idA =
            PluginProcessor::parameterId(MorphFX::ParameterId::ReverseA);
        const juce::String idB =
            PluginProcessor::parameterId(MorphFX::ParameterId::ReverseB);
        auto* const dialA = page != nullptr
                                ? dynamic_cast<juce::Slider*>(page->findChildWithID(idA))
                                : nullptr;
        auto* const dialB = page != nullptr
                                ? dynamic_cast<juce::Slider*>(page->findChildWithID(idB))
                                : nullptr;
        auto* const labelA = page != nullptr
                                 ? dynamic_cast<juce::Label*>(
                                       page->findChildWithID(idA + "Label"))
                                 : nullptr;
        auto* const labelB = page != nullptr
                                 ? dynamic_cast<juce::Label*>(
                                       page->findChildWithID(idB + "Label"))
                                 : nullptr;
        auto* const gateStepEight =
            page != nullptr
                ? dynamic_cast<juce::ToggleButton*>(
                      page->findChildWithID(PluginProcessor::parameterId(
                          MorphFX::ParameterId::EchoGateStep8)))
                : nullptr;
        bool laidOut = page != nullptr && heading != nullptr && hint != nullptr &&
                       dialA != nullptr && dialB != nullptr && labelA != nullptr &&
                       labelB != nullptr && gateStepEight != nullptr;
        if (laidOut)
        {
            const juce::Rectangle<int> inner = page->getLocalBounds().reduced(8);
            laidOut = inner.contains(heading->getBounds()) &&
                      inner.contains(hint->getBounds()) &&
                      inner.contains(dialA->getBounds()) &&
                      inner.contains(dialB->getBounds()) &&
                      inner.contains(labelA->getBounds()) &&
                      inner.contains(labelB->getBounds()) &&
                      heading->getText().startsWith("Reverse Echo") &&
                      hint->getText().contains("0 forward") &&
                      hint->getText().contains("1000 ms") &&
                      labelA->getText() == "Reverse A" &&
                      labelB->getText() == "Reverse B" &&
                      dialA->getBounds().getWidth() >= 80 &&
                      dialB->getBounds().getWidth() >= 80 &&
                      !dialA->getBounds().intersects(dialB->getBounds()) &&
                      !dialA->getBounds().intersects(hint->getBounds()) &&
                      !dialB->getBounds().intersects(hint->getBounds()) &&
                      !heading->getBounds().intersects(gateStepEight->getBounds()) &&
                      heading->getY() >= gateStepEight->getBottom() &&
                      dialA->getY() >= gateStepEight->getBottom() &&
                      dialB->getY() >= gateStepEight->getBottom();
            std::printf("reverse echo: heading %d px, hint %d px, dials %d px at y %d, %d px\n",
                        heading->getWidth(), hint->getWidth(), dialA->getWidth(),
                        dialA->getY(), dialB->getWidth());
        }
        check(laidOut, "the sequencer page carries the Reverse Echo block below the echo gate");

        bool writes = false;
        bool survives = false;
        bool lights = false;
        if (laidOut)
        {
            dialA->setValue(0.35, juce::sendNotificationSync);
            dialB->setValue(0.8, juce::sendNotificationSync);
            const auto valueOf = [](PluginProcessor& source, MorphFX::ParameterId id) {
                const auto* raw = source.getValueTreeState().getRawParameterValue(
                    PluginProcessor::parameterId(id));
                return raw != nullptr ? raw->load() : -1.0f;
            };
            writes = sameValue(valueOf(reverseProcessor, MorphFX::ParameterId::ReverseA),
                               0.35f) &&
                     sameValue(valueOf(reverseProcessor, MorphFX::ParameterId::ReverseB),
                               0.8f);

            juce::MemoryBlock saved;
            reverseProcessor.getStateInformation(saved);
            PluginProcessor reopened;
            reopened.setStateInformation(saved.getData(),
                                         static_cast<int>(saved.getSize()));
            survives = sameValue(valueOf(reopened, MorphFX::ParameterId::ReverseA), 0.35f) &&
                       sameValue(valueOf(reopened, MorphFX::ParameterId::ReverseB), 0.8f);

            PluginEditor reopenedEditor(reopened);
            const auto* const reopenedPage =
                reopenedEditor.findChildWithID("sequencerPageArea");
            auto* const reopenedA =
                reopenedPage != nullptr
                    ? dynamic_cast<juce::Slider*>(reopenedPage->findChildWithID(idA))
                    : nullptr;
            auto* const reopenedB =
                reopenedPage != nullptr
                    ? dynamic_cast<juce::Slider*>(reopenedPage->findChildWithID(idB))
                    : nullptr;
            lights = reopenedA != nullptr && reopenedB != nullptr &&
                     sameValue(static_cast<float>(reopenedA->getValue()), 0.35f) &&
                     sameValue(static_cast<float>(reopenedB->getValue()), 0.8f);
        }
        check(writes, "the reverse echo dials write the host parameters");
        check(survives, "the reverse echo amounts survive a project save and reopen");
        check(lights, "a reopened window draws the saved reverse amounts");
    }

    // 4.4's two switches on the sequencer page: the page is where a hand reaches them, and the
    // parameter behind each is the button, so a host's lane and this surface are one value.
    // Record is a latch - the hand that starts a capture then moves Position - and Play arms
    // the replay of what the capture holds.
    {
        PluginProcessor recording;
        PluginEditor gestureEditor(recording);
        auto* const page = gestureEditor.findChildWithID("sequencerPageArea");
        const auto findSwitch = [page](MorphFX::ParameterId id) {
            return page != nullptr
                       ? dynamic_cast<juce::Button*>(
                             page->findChildWithID(PluginProcessor::parameterId(id)))
                       : nullptr;
        };
        auto* const record = findSwitch(MorphFX::ParameterId::GestureRecord);
        auto* const play = findSwitch(MorphFX::ParameterId::GesturePlay);
        auto* const on = findSwitch(MorphFX::ParameterId::SequencerOn);
        auto* const hint = page != nullptr ? page->findChildWithID("sequencerHint") : nullptr;
        bool laidOut = page != nullptr && record != nullptr && play != nullptr &&
                       on != nullptr && hint != nullptr;
        if (laidOut)
        {
            const juce::Rectangle<int> inner = page->getLocalBounds();
            laidOut = inner.contains(record->getBounds()) &&
                      inner.contains(play->getBounds()) &&
                      record->getButtonText() == "Record Gesture" &&
                      play->getButtonText() == "Play Gesture" &&
                      record->getBounds().getWidth() >= 100 &&
                      play->getBounds().getWidth() >= 90 &&
                      !record->getBounds().intersects(play->getBounds()) &&
                      !record->getBounds().intersects(on->getBounds()) &&
                      !record->getBounds().intersects(hint->getBounds()) &&
                      !play->getBounds().intersects(hint->getBounds());
        }
        std::printf("gesture switches: record %dx%d at %d, play %dx%d at %d%s\n",
                    record != nullptr ? record->getWidth() : 0,
                    record != nullptr ? record->getHeight() : 0,
                    record != nullptr ? record->getX() : -1,
                    play != nullptr ? play->getWidth() : 0,
                    play != nullptr ? play->getHeight() : 0,
                    play != nullptr ? play->getX() : -1, laidOut ? "" : " MISMATCH");
        check(laidOut, "the sequencer page carries Record and Play beside its switch");

        const auto value = [&recording](MorphFX::ParameterId id) {
            const auto* raw = recording.getValueTreeState().getRawParameterValue(
                PluginProcessor::parameterId(id));
            return raw != nullptr ? raw->load() : -1.0f;
        };
        if (record != nullptr)
        {
            record->setToggleState(true, juce::sendNotification);
        }
        check(value(MorphFX::ParameterId::GestureRecord) >= 0.5f &&
                  value(MorphFX::ParameterId::GesturePlay) < 0.5f,
              "pressing Record Gesture arms the capture and leaves Play alone");
        if (record != nullptr)
        {
            record->setToggleState(false, juce::sendNotification);
        }
        if (play != nullptr)
        {
            play->setToggleState(true, juce::sendNotification);
        }
        check(value(MorphFX::ParameterId::GesturePlay) >= 0.5f &&
                  value(MorphFX::ParameterId::GestureRecord) < 0.5f,
              "pressing Play Gesture arms the replay and leaves Record alone");
        if (play != nullptr)
        {
            play->setToggleState(false, juce::sendNotification);
        }

        // The button reads the parameter a host writes, which is the other half of the pair:
        // an automation lane that arms a capture lights the switch here.
        setGlobal(recording, MorphFX::ParameterId::GestureRecord, 1.0f);
        juce::MessageManager::getInstance()->runDispatchLoopUntil(300);
        check(record != nullptr && record->getToggleState() &&
                  value(MorphFX::ParameterId::GesturePlay) < 0.5f,
              "the window's Record shows a host that armed the capture");
        setGlobal(recording, MorphFX::ParameterId::GestureRecord, 0.0f);
    }

    // M3's tempo source: the list closes the sequencer's control row at the page's right
    // margin, clear of Play Gesture and the hint, and its session attachment reads and writes
    // parameter 62.
    {
        PluginProcessor sourced;
        PluginEditor sourceEditor(sourced);
        auto* const page = sourceEditor.findChildWithID("sequencerPageArea");
        const juce::String id =
            PluginProcessor::parameterId(MorphFX::ParameterId::TempoSource);
        auto* const label =
            page != nullptr
                ? dynamic_cast<juce::Label*>(page->findChildWithID(id + "Label"))
                : nullptr;
        auto* const box =
            page != nullptr
                ? dynamic_cast<juce::ComboBox*>(page->findChildWithID(id))
                : nullptr;
        auto* const play =
            page != nullptr
                ? page->findChildWithID(PluginProcessor::parameterId(
                      MorphFX::ParameterId::GesturePlay))
                : nullptr;
        auto* const hint = page != nullptr ? page->findChildWithID("sequencerHint") : nullptr;
        const juce::Rectangle<int> inner =
            page != nullptr ? page->getLocalBounds().reduced(8) : juce::Rectangle<int>();
        bool placed = label != nullptr && box != nullptr && play != nullptr && hint != nullptr;
        if (placed)
        {
            const float labelWidth = juce::GlyphArrangement::getStringWidth(
                label->getFont(), label->getText());
            placed = inner.contains(label->getBounds()) && inner.contains(box->getBounds()) &&
                     label->getRight() == inner.getRight() &&
                     box->getX() > play->getRight() &&
                     labelWidth <= static_cast<float>(label->getWidth()) &&
                     !label->getBounds().intersects(box->getBounds()) &&
                     !box->getBounds().intersects(play->getBounds()) &&
                     !box->getBounds().intersects(hint->getBounds()) &&
                     box->getItemText(0) == "Host" && box->getItemText(1) == "Clock" &&
                     box->getItemText(2) == "Tap";
        }
        auto* const raw = sourced.getValueTreeState().getRawParameterValue(id);
        const int shown = box != nullptr ? box->getSelectedItemIndex() : -1;
        const juce::String shownText = box != nullptr ? box->getText() : juce::String();
        float written = -1.0f;
        if (box != nullptr)
        {
            box->setSelectedItemIndex(1, juce::sendNotificationSync);
        }
        if (raw != nullptr)
        {
            written = raw->load();
        }
        setGlobal(sourced, MorphFX::ParameterId::TempoSource, 2.0f);
        juce::MessageManager::getInstance()->runDispatchLoopUntil(100);
        const bool followed = box != nullptr && box->getSelectedItemIndex() == 2;
        std::printf("tempo source: label %d px at %d, box %dx%d at %d,%d, shows \"%s\" "
                    "at host 0, writes %.0f, follows host write %d%s\n",
                    label != nullptr ? label->getWidth() : 0,
                    label != nullptr ? label->getX() : -1,
                    box != nullptr ? box->getWidth() : 0,
                    box != nullptr ? box->getHeight() : 0,
                    box != nullptr ? box->getX() : -1,
                    box != nullptr ? box->getY() : -1, shownText.toRawUTF8(),
                    static_cast<double>(written), followed ? 1 : 0, placed ? "" : " MISMATCH");
        check(placed, "Tempo Source sits at the right of the sequencer row");
        check(shown == 0 && shownText == "Host" && written == 1.0f,
              "the Tempo Source list shows Host and writes parameter 62");
        check(followed, "the Tempo Source list follows a host write");
    }

    // 4.3's scramble draws a patch: both ends' values and the one module set they share. A
    // press takes the seed the processor's counter hands out, so a session's sequence is its
    // own; the check presses the button rather than a copy of the draw, and reads the pair
    // through the same parameter tree a host automates.
    {
        PluginProcessor scrambled;
        PluginEditor scrambleEditor(scrambled);
        auto* const scramble =
            dynamic_cast<juce::TextButton*>(findOnModernPage(scrambleEditor, "scramble"));
        check(scramble != nullptr, "the Modern page has the Scramble button");

        // A live duck and position, so "left alone" is a value the draw could have
        // overwritten rather than the defaults a draw might happen to match.
        setGlobal(scrambled, MorphFX::ParameterId::MorphPosition, 0.3f);
        setGlobal(scrambled, MorphFX::ParameterId::Ducking, 0.4f);
        const float positionBefore =
            globalValue(scrambled, MorphFX::ParameterId::MorphPosition);
        const float duckBefore = globalValue(scrambled, MorphFX::ParameterId::Ducking);
        const float delayBefore =
            parameterValue(scrambled, MorphFX::ParameterId::DelayTimeAMs, 'a');
        const float toneB =
            parameterValue(scrambled, MorphFX::ParameterId::FeedbackToneB, 'b');
        if (scramble != nullptr)
        {
            scramble->onClick();
        }

        const MorphFX::GraphTopology drawnA =
            scrambled.getMorphController().getTopologyA();
        check(scrambled.getMorphController().getTopologyB() == drawnA &&
                  MorphFX::validateTopology(drawnA) == MorphFX::GraphError::None,
              "a scramble writes one valid module set to both ends");
        check(sameValue(globalValue(scrambled, MorphFX::ParameterId::MorphPosition),
                        positionBefore) &&
                  sameValue(globalValue(scrambled, MorphFX::ParameterId::Ducking),
                            duckBefore),
              "a scramble leaves the pair's own controls alone");
        check(!sameValue(parameterValue(scrambled, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                         delayBefore) ||
                  !sameValue(
                      parameterValue(scrambled, MorphFX::ParameterId::FeedbackToneB, 'b'),
                      toneB),
              "a scramble draws new values");
    }

    // Item 20: a near draw is the patch that is playing blended a quarter of the way toward a
    // fresh draw, so a variation stays inside a stated distance: each continuous value moves
    // at most a quarter of its travel (the law interpolateParameter states), a stepped choice
    // keeps its value, a routing cell moves a quarter toward zero, and each end keeps its own
    // module set. The check drives the window's button, so the claim includes the path a
    // player reaches, and starts from a pair whose ends build different sets so the draw has
    // to keep both rather than refuse the pair as a capture would.
    {
        const MorphFX::GraphTopology twoModules = [] {
            MorphFX::GraphTopology set;
            set.add(MorphFX::ModuleType::DelayA);
            set.add(MorphFX::ModuleType::DelayB);
            return set;
        }();
        const auto makeBase = [&twoModules](PluginProcessor& processor) {
            setSide(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', 500.0f);
            setSide(processor, MorphFX::ParameterId::DelayTimeBMs, 'a', 750.0f);
            setSide(processor, MorphFX::ParameterId::FeedbackA, 'a', 0.4f);
            setSide(processor, MorphFX::ParameterId::Mix, 'a', 0.5f);
            setSide(processor, MorphFX::ParameterId::FilterCutoffHz, 'a', 1000.0f);
            setSide(processor, MorphFX::ParameterId::FilterType, 'a', 1.0f);
            setSide(processor, MorphFX::ParameterId::DelayTimeAMs, 'b', 900.0f);
            setSide(processor, MorphFX::ParameterId::DelayTimeBMs, 'b', 300.0f);
            setSide(processor, MorphFX::ParameterId::FeedbackB, 'b', 0.7f);
            setSide(processor, MorphFX::ParameterId::Mix, 'b', 0.25f);
            setSide(processor, MorphFX::ParameterId::FilterCutoffHz, 'b', 8000.0f);
            setSide(processor, MorphFX::ParameterId::FilterType, 'b', 2.0f);
            processor.setMatrixCell('a', 0, 1, 40);
            processor.setMatrixCell('b', 1, 2, -20);
            processor.setModuleSet('a', MorphFX::GraphTopology::full());
            processor.setModuleSet('b', twoModules);
            setGlobal(processor, MorphFX::ParameterId::MorphPosition, 0.3f);
            setGlobal(processor, MorphFX::ParameterId::Ducking, 0.4f);
            setGlobal(processor, MorphFX::ParameterId::MorphDurationMs, 1500.0f);
        };
        const auto about = [](float left, float right) {
            return std::abs(left - right) <= 1.0e-4f * std::max(1.0f, std::abs(right));
        };

        auto near = std::make_unique<PluginProcessor>();
        makeBase(*near);
        const auto nearEditor = std::make_unique<PluginEditor>(*near);
        auto* const button =
            dynamic_cast<juce::TextButton*>(findOnModernPage(*nearEditor, "nearDraw"));
        auto* const scrambleButton =
            dynamic_cast<juce::TextButton*>(findOnModernPage(*nearEditor, "scramble"));
        auto* const heading =
            dynamic_cast<juce::Label*>(findOnModernPage(*nearEditor, "modernHeading"));
        auto* const modernPage = nearEditor->findChildWithID("modernPageArea");
        const juce::Rectangle<int> content =
            modernPage != nullptr ? modernPage->getLocalBounds().reduced(8)
                                  : juce::Rectangle<int>();
        float headingScale = 0.0f;
        if (heading != nullptr)
        {
            const float headingWidth = juce::GlyphArrangement::getStringWidth(
                heading->getFont(), heading->getText());
            headingScale = headingWidth > 0.0f
                               ? static_cast<float>(heading->getWidth()) / headingWidth
                               : 0.0f;
        }
        const bool placed = button != nullptr && scrambleButton != nullptr &&
                            heading != nullptr && content.contains(button->getBounds()) &&
                            content.contains(scrambleButton->getBounds()) &&
                            !button->getBounds().intersects(scrambleButton->getBounds()) &&
                            heading->getRight() <= scrambleButton->getX() &&
                            headingScale >= heading->getMinimumHorizontalScale();
        std::printf("near draw: button %s %dx%d at %d,%d, scramble at %d, heading %.2f of "
                    "its font%s\n",
                    button != nullptr ? button->getButtonText().toRawUTF8() : "<none>",
                    button != nullptr ? button->getWidth() : 0,
                    button != nullptr ? button->getHeight() : 0,
                    button != nullptr ? button->getX() : -1,
                    button != nullptr ? button->getY() : -1,
                    scrambleButton != nullptr ? scrambleButton->getX() : -1,
                    static_cast<double>(headingScale), placed ? "" : " MISMATCH");
        check(placed, "the Near button sits beside Scramble in the Modern heading row");

        char sides[2] = {'a', 'b'};
        std::array<std::array<float, PluginProcessor::kProgramParameterCount>, 2> baseClassic{};
        std::array<std::array<float, PluginProcessor::kModernParameterCount>, 2> baseModern{};
        for (std::size_t side = 0; side < 2; ++side)
        {
            for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
            {
                baseClassic[side][i] = parameterValue(
                    *near, PluginProcessor::kProgramParameters[i], sides[side]);
            }
            for (std::size_t i = 0; i < PluginProcessor::kModernParameterCount; ++i)
            {
                baseModern[side][i] = parameterValue(
                    *near, PluginProcessor::kModernParameters[i], sides[side]);
            }
        }
        const float positionBefore = globalValue(*near, MorphFX::ParameterId::MorphPosition);
        const float duckBefore = globalValue(*near, MorphFX::ParameterId::Ducking);
        const float durationBefore = globalValue(*near, MorphFX::ParameterId::MorphDurationMs);

        if (button != nullptr)
        {
            button->onClick();
        }

        // The stated distance is the check's own quarter, not whichever constant the build
        // holds, so moving the constant fails here instead of moving the bar with it.
        constexpr float kNearDistance = 0.25f;
        check(PluginProcessor::kNearDrawDistance == kNearDistance,
              "a near draw's distance is the stated quarter");

        // The first press takes the processor's first seed, 1, so the draw the button made is
        // the one the generator names for that seed.
        const MorphFX::RandomizedPatch drawn = MorphFX::Randomizer(1u).nextPatch();
        bool expected = true;
        bool inside = true;
        bool steppedKept = true;
        bool moved = false;
        float furthest = 0.0f;
        for (std::size_t side = 0; side < 2; ++side)
        {
            const MorphFX::MorphConfiguration& target = side == 0 ? drawn.a : drawn.b;
            const auto checkValue = [&](const MorphFX::ParameterId id, float before,
                                        float now, float& widest) {
                const float want =
                    MorphFX::interpolateParameter(id, before, target.get(id), kNearDistance);
                expected = expected && about(now, want);
                const float travel = std::abs(MorphFX::normaliseParameter(id, now) -
                                              MorphFX::normaliseParameter(id, before));
                widest = std::max(widest, travel);
                inside = inside && travel <= kNearDistance + 1.0e-3f;
                const MorphFX::ParameterInfo* const info = MorphFX::getParameterInfo(id);
                if (info != nullptr &&
                    info->interpolation == MorphFX::InterpolationPolicy::Stepped)
                {
                    steppedKept = steppedKept && about(now, before);
                }
                moved = moved || !about(now, before);
            };
            for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
            {
                const MorphFX::ParameterId id = PluginProcessor::kProgramParameters[i];
                checkValue(id, baseClassic[side][i],
                           parameterValue(*near, id, sides[side]), furthest);
            }
            for (std::size_t i = 0; i < PluginProcessor::kModernParameterCount; ++i)
            {
                const MorphFX::ParameterId id = PluginProcessor::kModernParameters[i];
                checkValue(id, baseModern[side][i], parameterValue(*near, id, sides[side]),
                           furthest);
            }
        }
        const bool cellsMoved = near->getMatrixCell('a', 0, 1) == 30 &&
                                near->getMatrixCell('b', 1, 2) == -15;
        const bool setsKept =
            near->getMorphController().getTopologyA() == MorphFX::GraphTopology::full() &&
            near->getMorphController().getTopologyB() == twoModules;
        const bool pairKept =
            about(globalValue(*near, MorphFX::ParameterId::MorphPosition), positionBefore) &&
            about(globalValue(*near, MorphFX::ParameterId::Ducking), duckBefore) &&
            about(globalValue(*near, MorphFX::ParameterId::MorphDurationMs), durationBefore);
        std::printf("near draw: travel %.3f of range at most, moved %d, stepped kept %d, "
                    "cells %d/%d, sets kept %d, pair kept %d%s\n",
                    static_cast<double>(furthest), moved ? 1 : 0, steppedKept ? 1 : 0,
                    near->getMatrixCell('a', 0, 1), near->getMatrixCell('b', 1, 2),
                    setsKept ? 1 : 0, pairKept ? 1 : 0,
                    expected && inside && steppedKept && moved && cellsMoved && setsKept &&
                            pairKept
                        ? ""
                        : " MISMATCH");
        check(expected,
              "a near draw is the current pair blended a quarter of the way toward the draw");
        check(inside && steppedKept,
              "a near draw stays inside a quarter of each control's travel and keeps stepped "
              "choices");
        check(moved, "a near draw moves at least one value");
        check(cellsMoved, "a near draw moves each routing cell a quarter toward zero");
        check(setsKept, "a near draw keeps each end's module set");
        check(pairKept, "a near draw leaves the pair's own controls alone");

        // The draw is an edit: undo puts back every value, the routing and both sets.
        const bool undone = near->undo();
        bool undoPutBack = undone;
        for (std::size_t side = 0; side < 2; ++side)
        {
            for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
            {
                undoPutBack = undoPutBack &&
                              about(parameterValue(*near,
                                                   PluginProcessor::kProgramParameters[i],
                                                   sides[side]),
                                    baseClassic[side][i]);
            }
            for (std::size_t i = 0; i < PluginProcessor::kModernParameterCount; ++i)
            {
                undoPutBack = undoPutBack &&
                              about(parameterValue(*near,
                                                   PluginProcessor::kModernParameters[i],
                                                   sides[side]),
                                    baseModern[side][i]);
            }
        }
        undoPutBack = undoPutBack && near->getMatrixCell('a', 0, 1) == 40 &&
                      near->getMatrixCell('b', 1, 2) == -20 &&
                      near->getMorphController().getTopologyA() ==
                          MorphFX::GraphTopology::full() &&
                      near->getMorphController().getTopologyB() == twoModules &&
                      about(globalValue(*near, MorphFX::ParameterId::MorphPosition),
                            positionBefore);
        check(undoPutBack, "undo puts back the pair a near draw moved");

        // Deterministic from the seed on the same starting pair, and the next seed differs.
        near->nearDraw(7u);
        const float seed7Delay =
            parameterValue(*near, MorphFX::ParameterId::DelayTimeAMs, 'a');
        const float seed7Tone =
            parameterValue(*near, MorphFX::ParameterId::FeedbackToneB, 'b');
        near->undo();
        near->nearDraw(7u);
        const bool repeats =
            about(parameterValue(*near, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                  seed7Delay) &&
            about(parameterValue(*near, MorphFX::ParameterId::FeedbackToneB, 'b'), seed7Tone);
        near->undo();
        near->nearDraw(8u);
        const bool differs =
            !about(parameterValue(*near, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                   seed7Delay);
        check(repeats && differs,
              "the same seed draws the same near variation and the next seed differs");
    }

    // Phase 4 S13: the set chooser on the Modern page. Eight toggles per end bound to the
    // engine's module set rather than to parameters, each end's bytes against the engine
    // budget and the pair's against the transition budget, and a refused press that leaves
    // the set where it was.
    {
        PluginProcessor chooser;
        PluginEditor editor(chooser);

        // A missing page leaves every toggle lookup null, so the loop below fails either way.
        bool everyModule = true;
        for (const char* side : {"A", "B"})
        {
            for (std::size_t i = 0; i < MorphFX::kModuleCount; ++i)
            {
                const auto module = static_cast<MorphFX::ModuleType>(i);
                const juce::String id =
                    juce::String("module") + side + "_" + MorphFX::moduleName(module);
                const auto* const toggle =
                    dynamic_cast<juce::ToggleButton*>(findOnModernPage(editor, id));
                everyModule = everyModule && toggle != nullptr;
            }
        }
        check(everyModule, "every module has a toggle on both ends");

        // A press removes the module from that end's set, and only from that end's.
        auto* const tapB =
            dynamic_cast<juce::ToggleButton*>(findOnModernPage(editor, "moduleB_tapDelay"));
        if (tapB != nullptr)
        {
            tapB->setToggleState(false, juce::sendNotification);
        }
        const MorphFX::GraphTopology afterTapB = chooser.getMorphController().getTopologyB();
        check(tapB != nullptr && !afterTapB.has(MorphFX::ModuleType::TapDelay) &&
                  chooser.getMorphController().getTopologyA().has(
                      MorphFX::ModuleType::TapDelay),
              "a toggle removes its module from that end's set");

        // The figures are the engine's arithmetic at the prepared format, not a second one
        // computed in the editor. Nothing has prepared this processor, so the page names the
        // processor's default: 44.1 kHz stereo.
        auto* const figureB =
            dynamic_cast<juce::Label*>(findOnModernPage(editor, "moduleFigureB"));
        auto* const pairFigure =
            dynamic_cast<juce::Label*>(findOnModernPage(editor, "moduleFigurePair"));
        const std::size_t bytesA = MorphFX::CoreEngine::moduleBytesFor(
            44100, 2, chooser.getMorphController().getTopologyA());
        const std::size_t bytesB = MorphFX::CoreEngine::moduleBytesFor(
            44100, 2, chooser.getMorphController().getTopologyB());
        const auto bytesText = [](std::size_t bytes) {
            return juce::String(static_cast<juce::int64>(bytes));
        };
        check(figureB != nullptr && figureB->getText().contains(bytesText(bytesB)) &&
                  figureB->getText().contains(
                      bytesText(MorphFX::CoreEngine::kEngineBudgetBytes)) &&
                  figureB->getText().contains("44.1 kHz stereo"),
              "an end's figure is its bytes against the engine budget");
        check(pairFigure != nullptr &&
                  pairFigure->getText().contains(bytesText(bytesA + bytesB)) &&
                  pairFigure->getText().contains(
                      bytesText(MorphFX::CoreEngine::kTransitionBudgetBytes)),
              "the pair's figure is both ends against the transition budget");

        // The figure follows the prepared format, which is why it names it: a second
        // arithmetic in the editor would agree with 44.1 kHz stereo and drift here. The rate
        // is a host setting, not a prepareToPlay argument, so the test sets it the way a host
        // does before asking the processor to prepare.
        PluginProcessor prepared;
        prepared.setRateAndBufferSizeDetails(192000.0, 256);
        prepared.prepareToPlay(192000.0, 256);
        PluginEditor preparedEditor(prepared);
        auto* const preparedFigure =
            dynamic_cast<juce::Label*>(findOnModernPage(preparedEditor, "moduleFigureA"));
        const std::size_t bytes192 = MorphFX::CoreEngine::moduleBytesFor(
            192000, 2, prepared.getMorphController().getTopologyA());
        check(preparedFigure != nullptr &&
                  preparedFigure->getText().contains(bytesText(bytes192)) &&
                  preparedFigure->getText().contains("192 kHz stereo"),
              "the figure follows the prepared format");

        // Cross feedback without both delays is the validator's rule, and it is the chooser's
        // reason too: the set does not move and the toggle goes back.
        const MorphFX::GraphTopology beforeRefusal =
            chooser.getMorphController().getTopologyB();
        auto* const delayA =
            dynamic_cast<juce::ToggleButton*>(findOnModernPage(editor, "moduleB_delayA"));
        if (delayA != nullptr)
        {
            delayA->setToggleState(false, juce::sendNotification);
        }
        check(delayA != nullptr && delayA->getToggleState(),
              "a refused press puts its toggle back");
        check(chooser.getMorphController().getTopologyB() == beforeRefusal,
              "a refused press leaves the set where it was");
        check(figureB != nullptr && figureB->getText().contains("both delays"),
              "the refusal is shown where the figure was");

        // The empty set is the validator's other refusal. The set is put at one module, since a
        // run of presses down to one module would pin the order the rules happen to refuse in
        // rather than the refusal; the editor built after it reads the set the way a load does,
        // so the press lands on a page already showing the one module.
        MorphFX::GraphTopology tapOnly;
        tapOnly.add(MorphFX::ModuleType::TapDelay);
        chooser.setModuleSet('a', tapOnly);
        auto smallEditor = std::make_unique<PluginEditor>(chooser);
        auto* const tapA = dynamic_cast<juce::ToggleButton*>(
            findOnModernPage(*smallEditor, "moduleA_tapDelay"));
        if (tapA != nullptr)
        {
            tapA->setToggleState(false, juce::sendNotification);
        }
        auto* const figureA =
            dynamic_cast<juce::Label*>(findOnModernPage(*smallEditor, "moduleFigureA"));
        check(tapA != nullptr && tapA->getToggleState() &&
                  chooser.getMorphController().getTopologyA() == tapOnly,
              "the empty set leaves the last module in place");
        check(figureA != nullptr && figureA->getText().contains("no modules"),
              "the empty-set refusal is shown where the figure was");
    }

    // Phase 4 S13, checks 3 and 5, second halves: a set the page wrote is program data, so it
    // travels in the state document and a project loaded from it draws the set back; and at a
    // format where even a nearly full set cannot fit, the figure gives the budget's reason
    // rather than a rule's. Heap-held for the same reason as the live-end block below: main's
    // frame is already close to its limit.
    {
        // The press is the page's own, so what the state carries is a set the chooser wrote.
        auto writer = std::make_unique<PluginProcessor>();
        auto writerEditor = std::make_unique<PluginEditor>(*writer);
        if (auto* const tapB = dynamic_cast<juce::ToggleButton*>(
                findOnModernPage(*writerEditor, "moduleB_tapDelay")))
        {
            tapB->setToggleState(false, juce::sendNotification);
        }
        const MorphFX::GraphTopology written = writer->getMorphController().getTopologyB();
        check(written != writer->getMorphController().getTopologyA(),
              "the press changed end B's set before the state is saved");

        juce::MemoryBlock state;
        writer->getStateInformation(state);
        auto reader = std::make_unique<PluginProcessor>();
        reader->setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        check(reader->getMorphController().getTopologyB() == written,
              "a set edit survives a state save and reload");

        // The loaded project's page draws the set from the document, not from a toggle it kept.
        auto readerEditor = std::make_unique<PluginEditor>(*reader);
        const auto* const reloadedTap = dynamic_cast<juce::ToggleButton*>(
            findOnModernPage(*readerEditor, "moduleB_tapDelay"));
        check(reloadedTap != nullptr && !reloadedTap->getToggleState(),
              "the page draws a reloaded set from the document");

        // 384 kHz stereo: the two delays alone are over kEngineBudgetBytes, so full minus the
        // tap is a valid set the format cannot take - a budget reason, not a rule's.
        auto large = std::make_unique<PluginProcessor>();
        large->setRateAndBufferSizeDetails(384000.0, 256);
        large->prepareToPlay(384000.0, 256);
        auto largeEditor = std::make_unique<PluginEditor>(*large);
        const MorphFX::GraphTopology unchanged = large->getMorphController().getTopologyA();
        auto* const tapA = dynamic_cast<juce::ToggleButton*>(
            findOnModernPage(*largeEditor, "moduleA_tapDelay"));
        if (tapA != nullptr)
        {
            tapA->setToggleState(false, juce::sendNotification);
        }
        auto* const figureA =
            dynamic_cast<juce::Label*>(findOnModernPage(*largeEditor, "moduleFigureA"));
        const juce::String budget =
            juce::String(static_cast<juce::int64>(MorphFX::CoreEngine::kEngineBudgetBytes));
        check(tapA != nullptr && tapA->getToggleState() &&
                  large->getMorphController().getTopologyA() == unchanged,
              "a set too big for the format leaves the set where it was");
        check(figureA != nullptr && figureA->getText().contains(budget) &&
                  figureA->getText().contains("384 kHz stereo") &&
                  !figureA->getText().contains("delays"),
              "the budget refuses the press, not the validator");
    }

    // Phase 4 S13, check 6: the page marks the end the position plays, and a set edit is shown
    // as a change in flight until the crossfade lands. B's set differs before the first
    // prepare, so the processor runs the graph pair and an edit is a real change (S12a/S12b).
    // The processors and editors are heap objects: main's frame holds the whole suite's locals,
    // and two more of each on it overflowed the stack.
    {
        // B differs from A with one delay and nothing else: a small set, and a valid one.
        MorphFX::GraphTopology bSet;
        bSet.add(MorphFX::ModuleType::DelayA);

        auto live = std::make_unique<PluginProcessor>();
        live->setModuleSet('b', bSet);
        live->prepareToPlay(44100.0, 256);

        juce::AudioBuffer<float> buffer(2, 256);
        juce::MidiBuffer midi;
        buffer.clear();
        live->processBlock(buffer, midi);  // the controller takes the position

        auto editor = std::make_unique<PluginEditor>(*live);
        // The page is where a set is edited, so the mark is read with the page up: the
        // timer that re-reads the pair runs only for the page that is showing.
        if (auto* const modernButton =
                dynamic_cast<juce::TextButton*>(editor->findChildWithID("modernPage")))
        {
            modernButton->setToggleState(true, juce::sendNotification);
        }
        auto* const liveLabel =
            dynamic_cast<juce::Label*>(findOnModernPage(*editor, "moduleLiveEnd"));
        check(liveLabel != nullptr && liveLabel->getText() == "Playing A",
              "the page marks the end the position plays");

        // The press is a change the pair builds on its next block, and the page says so before
        // that block: the mark is the set the position names against the running graph.
        auto* const reverb =
            dynamic_cast<juce::ToggleButton*>(findOnModernPage(*editor, "moduleA_reverb"));
        if (reverb != nullptr)
        {
            reverb->setToggleState(false, juce::sendNotification);
        }
        check(liveLabel != nullptr && liveLabel->getText() == "Changing to A",
              "a set edit in flight is shown as a change");

        // Run the fade out, then let the editor's own timer read the pair again.
        for (int block = 0; block < 60; ++block)
        {
            live->processBlock(buffer, midi);
        }
        juce::MessageManager::getInstance()->runDispatchLoopUntil(200);
        check(liveLabel != nullptr && liveLabel->getText() == "Playing A" &&
                  !live->getCrossfade().isTransitioning(),
              "the label settles on the end the position plays once the fade lands");

        // The other end names itself: position 1 from the start, its own set prepared.
        auto atB = std::make_unique<PluginProcessor>();
        atB->setModuleSet('b', bSet);
        if (auto* parameter = atB->getValueTreeState().getParameter(
                PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition)))
        {
            parameter->setValueNotifyingHost(
                MorphFX::normaliseParameter(MorphFX::ParameterId::MorphPosition, 1.0f));
        }
        atB->prepareToPlay(44100.0, 256);
        atB->processBlock(buffer, midi);
        auto atBEditor = std::make_unique<PluginEditor>(*atB);
        auto* const atBLabel =
            dynamic_cast<juce::Label*>(findOnModernPage(*atBEditor, "moduleLiveEnd"));
        check(atBLabel != nullptr && atBLabel->getText() == "Playing B",
              "the mark follows the position to the other end");
    }

    // The filter type is a Modern id like any other: it reaches the engine at both morph ends,
    // and being stepped, a morph takes the nearer end rather than averaging two filters into
    // one that does not exist.
    {
        PluginProcessor typed;
        typed.prepareToPlay(44100.0, 256);
        setSide(typed, MorphFX::ParameterId::FilterType, 'a', 0.0f);
        setSide(typed, MorphFX::ParameterId::FilterType, 'b', 2.0f);

        const auto typeAt = [&typed](float position) {
            if (auto* parameter = typed.getValueTreeState().getParameter(
                    PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition)))
            {
                parameter->setValueNotifyingHost(
                    MorphFX::normaliseParameter(MorphFX::ParameterId::MorphPosition, position));
            }
            juce::AudioBuffer<float> buffer(2, 256);
            buffer.clear();
            juce::MidiBuffer midi;
            typed.processBlock(buffer, midi);
            return typed.getEngine().getParameter(MorphFX::ParameterId::FilterType);
        };

        check(sameValue(typeAt(0.0f), 0.0f) && sameValue(typeAt(1.0f), 2.0f),
              "the filter type reaches the engine at both morph ends");
        check(sameValue(typeAt(0.5f), 2.0f),
              "a stepped type takes the nearer end at the middle of a morph");
    }

    // A Modern value survives a processed block. processBlock folds each end's value into the
    // morph configuration and the controller republishes every interpolated id; a Modern id
    // left out of that fold would be reset to the metadata default on the first block, which
    // is exactly what this reads back from the engine.
    {
        PluginProcessor modern;
        modern.prepareToPlay(44100.0, 256);
        setSide(modern, MorphFX::ParameterId::FeedbackToneA, 'a', 500.0f);
        setSide(modern, MorphFX::ParameterId::FeedbackToneA, 'b', 600.0f);
        setSide(modern, MorphFX::ParameterId::TapLevel, 'a', 0.35f);
        setSide(modern, MorphFX::ParameterId::TapLevel, 'b', 0.45f);
        setSide(modern, MorphFX::ParameterId::ReverbLevel, 'a', 0.3f);
        setSide(modern, MorphFX::ParameterId::ReverbLevel, 'b', 0.55f);
        setSide(modern, MorphFX::ParameterId::ReverbDecayS, 'a', 6.0f);
        setSide(modern, MorphFX::ParameterId::ReverbDecayS, 'b', 1.5f);

        juce::AudioBuffer<float> buffer(2, 256);
        buffer.clear();
        juce::MidiBuffer midi;
        modern.processBlock(buffer, midi);
        MorphFX::CoreEngine& engine = modern.getEngine();
        check(sameValue(engine.getParameter(MorphFX::ParameterId::FeedbackToneA), 500.0f),
              "the A end's damping reaches the engine at morph 0");

        check(sameValue(engine.getParameter(MorphFX::ParameterId::TapLevel), 0.35f),
              "the A end's tap level reaches the engine at morph 0");
        check(sameValue(engine.getParameter(MorphFX::ParameterId::ReverbLevel), 0.3f) &&
                  sameValue(engine.getParameter(MorphFX::ParameterId::ReverbDecayS), 6.0f),
              "the A end's reverb level and decay reach the engine at morph 0");

        setGlobal(modern, MorphFX::ParameterId::MorphPosition, 1.0f);
        modern.processBlock(buffer, midi);
        check(sameValue(engine.getParameter(MorphFX::ParameterId::FeedbackToneA), 600.0f),
              "the B end's damping is what the morph selects at 1");
        check(sameValue(engine.getParameter(MorphFX::ParameterId::TapLevel), 0.45f),
              "the B end's tap level is what the morph selects at 1");
        check(sameValue(engine.getParameter(MorphFX::ParameterId::ReverbLevel), 0.55f) &&
                  sameValue(engine.getParameter(MorphFX::ParameterId::ReverbDecayS), 1.5f),
              "the B end's reverb is what the morph selects at 1");
    }

    // The shifter at the output of the chain (Phase 4 S6): a host write to A's Pitch and its level
    // has to reach the delay paths, not only the engine's parameter tree. The patch is the wet
    // path alone - a 1 ms head, no feedback, no modulation, the tap and the reverb off - so what
    // leaves the plugin is what those paths were fed. A 441 Hz tone at +12 has to read as the
    // octave; with the level at 0 the same tone has to come back where it was, an ordinary delay
    // and nothing else.
    {
        PluginProcessor pitch;
        pitch.prepareToPlay(48000.0, 256);
        setGlobal(pitch, MorphFX::ParameterId::MorphPosition, 0.0f);  // the A end
        for (const MorphFX::ParameterId id : {MorphFX::ParameterId::DelayTimeAMs,
                                              MorphFX::ParameterId::DelayTimeBMs})
        {
            setSide(pitch, id, 'a', 1.0f);
        }
        for (const MorphFX::ParameterId id :
             {MorphFX::ParameterId::FeedbackA, MorphFX::ParameterId::FeedbackB,
              MorphFX::ParameterId::CrossFeedback, MorphFX::ParameterId::LfoDepthMs,
              MorphFX::ParameterId::Lfo2DepthMs, MorphFX::ParameterId::TapLevel,
              MorphFX::ParameterId::ReverbLevel})
        {
            setSide(pitch, id, 'a', 0.0f);
        }
        setSide(pitch, MorphFX::ParameterId::FilterCutoffHz, 'a', 20000.0f);

        const auto renderPitch = [&pitch](float semitones, float level) {
            setSide(pitch, MorphFX::ParameterId::PitchSemitones, 'a', semitones);
            setSide(pitch, MorphFX::ParameterId::PitchLevel, 'a', level);

            constexpr int kFrames = 48000;  // 1 s, the first half discarded
            juce::AudioBuffer<float> buffer(2, kFrames);
            for (int frame = 0; frame < kFrames; ++frame)
            {
                const float value = 0.4f * std::sin(2.0f * juce::MathConstants<float>::pi * 441.0f *
                                                    static_cast<float>(frame) / 48000.0f);
                buffer.setSample(0, frame, value);
                buffer.setSample(1, frame, value);
            }

            juce::MidiBuffer midi;
            for (int offset = 0; offset < kFrames; offset += 256)
            {
                juce::AudioBuffer<float> block(buffer.getArrayOfWritePointers(), 2, offset,
                                               std::min(256, kFrames - offset));
                pitch.processBlock(block, midi);
            }

            std::vector<float> channel(static_cast<std::size_t>(kFrames), 0.0f);
            for (int frame = 0; frame < kFrames; ++frame)
            {
                channel[static_cast<std::size_t>(frame)] = buffer.getSample(0, frame);
            }
            return dominantFrequency(channel, kFrames / 2, kFrames, 48000, 80.0, 1400.0);
        };

        const double shifted = renderPitch(12.0f, 1.0f);
        const double plain = renderPitch(0.0f, 0.0f);
        std::printf("pitch: A's Pitch at +12 reads %.2f Hz and level 0 reads %.2f Hz"
                    " (a 441 Hz input, expecting 882 and 441)\n",
                    shifted, plain);
        check(std::abs(shifted - 882.0) <= 4.4, "A's Pitch at +12 reaches the delay paths");
        check(std::abs(plain - 441.0) <= 2.2, "level 0 leaves the patch on the dry");
    }

    // The program index is part of the state, because ten of the eighteen rows store the
    // same parameter values as Init and no comparison can name them.
    juce::MemoryBlock state;
    processor.getStateInformation(state);
    PluginProcessor restored;
    restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    check(restored.getNumPrograms() == programCount, "a restored state lists the same rows");
    check(restored.getCurrentProgram() == 0, "the restored index names Init");
    check(sameValue(parameterValue(restored, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                    kInitDelayMs),
          "the restored state carries the values");

    // Phase 4 S4 left the matrix without a surface: its 24 cells per end could only arrive
    // from a document. The routing page edits them, and a cell is program data, so its path is
    // the processor's setter - grid, configurations, host dirty state - not a parameter.
    {
        PluginProcessor matrix;
        matrix.prepareToPlay(44100.0, 256);

        struct DirtyWatcher final : juce::AudioProcessorListener
        {
            void audioProcessorParameterChanged(juce::AudioProcessor*, int, float) override {}

            void audioProcessorChanged(juce::AudioProcessor*,
                                       const ChangeDetails& details) override
            {
                if (details.nonParameterStateChanged)
                {
                    ++nonParameterChanges;
                }
            }

            int nonParameterChanges = 0;
        } watcher;
        matrix.addListener(&watcher);

        PluginEditor editor(matrix);
        auto* const button =
            dynamic_cast<juce::TextButton*>(editor.findChildWithID("matrixPage"));
        // The page is one component of its own, so the cells are its children: findChildWithID
        // looks at direct children only.
        auto* const page = editor.findChildWithID("matrixPageArea");
        auto* const cell = page != nullptr
                               ? dynamic_cast<juce::Slider*>(
                                     page->findChildWithID("matrixA_2_6"))
                               : nullptr;
        auto* const delayLabel = editor.findChildWithID(
            PluginProcessor::programParameterId(MorphFX::ParameterId::DelayTimeAMs, 'a'));
        check(button != nullptr && button->getClickingTogglesState(),
              "the editor offers the routing page");
        check(cell != nullptr && page != nullptr && !page->isVisible() && delayLabel != nullptr &&
                  delayLabel->isVisible(),
              "the routing page starts behind the Classic panels");

        // triggerClick() only posts a command message and nothing pumps it here, so the toggle
        // state is set the way a click would leave it and the notification runs the handler.
        if (button != nullptr)
        {
            button->setToggleState(true, juce::sendNotification);
        }
        check(cell != nullptr && page != nullptr && page->isVisible() && delayLabel != nullptr &&
                  !delayLabel->isVisible(),
              "the button puts the routing page in the panels' place");

        // Shown is not laid out: a page that never took the panels' space would leave every
        // cell at 0 x 0, which no value check would notice.
        check(cell != nullptr && page != nullptr && !cell->getBounds().isEmpty() &&
                  page->getLocalBounds().contains(cell->getBounds()),
              "the routing page lays its cells out inside itself");

        if (cell != nullptr)
        {
            // A drag reports synchronously; sendNotification would only queue the callback
            // for a message loop this test never runs.
            cell->setValue(60.0, juce::sendNotificationSync);
        }
        check(matrix.getMatrixCell('a', 2, 6) == 60, "a cell edit reaches the processor's grid");
        check(watcher.nonParameterChanges == 1,
              "a cell edit tells the host its non-parameter state changed");

        juce::AudioBuffer<float> buffer(2, 256);
        buffer.clear();
        juce::MidiBuffer midi;
        matrix.processBlock(buffer, midi);
        check(matrix.getEngine().getMatrixCell(2, 6) == 60,
              "the edited cell is what the engine routes with");

        // That flag is what a save is for: the state the host writes has to carry the cell.
        juce::MemoryBlock saved;
        matrix.getStateInformation(saved);
        PluginProcessor reloaded;
        reloaded.setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
        check(reloaded.getMatrixCell('a', 2, 6) == 60, "a project save keeps the edit");
        check(reloaded.getMatrixCell('a', 2, 5) == 0, "and leaves the cells beside it alone");
        check(!matrix.setMatrixCell('c', 0, 1, 10) &&
                  !matrix.setMatrixCell('a', MorphFX::kMatrixSourceCount, 1, 10),
              "a side or a slot outside the grid is refused");

        if (button != nullptr)
        {
            button->setToggleState(false, juce::sendNotification);
        }
        check(cell != nullptr && page != nullptr && !page->isVisible() && delayLabel != nullptr &&
                  delayLabel->isVisible(),
              "the button brings the panels back");

        matrix.removeListener(&watcher);
    }

    // Copying an end onto the other carries the whole setting, not only the dials: the thirty
    // parameters, the routing grid and the module set. The proof is the sound: the copy is
    // rendered at the destination end and compared, sample for sample, with a processor whose
    // destination was written by hand from the same source values. A copy that moved the
    // rotaries but not the routing, or wrote a raw value where the parameter normalises, fails
    // here and not in a list of numbers. Both processors and the editor are heap objects:
    // main's frame already holds the suite's locals and two processors beside it overflow it.
    {
        constexpr int kBlock = 256;
        constexpr int kBlocks = 60;
        constexpr int kFrames = kBlock * kBlocks;

        MorphFX::GraphTopology aSet;
        aSet.add(MorphFX::ModuleType::DelayA);
        aSet.add(MorphFX::ModuleType::DelayB);
        aSet.add(MorphFX::ModuleType::Filter);
        aSet.add(MorphFX::ModuleType::Reverb);

        auto copied = std::make_unique<PluginProcessor>();
        copied->prepareToPlay(44100.0, kBlock);
        setSide(*copied, MorphFX::ParameterId::DelayTimeAMs, 'a', 210.0f);
        setSide(*copied, MorphFX::ParameterId::FeedbackA, 'a', 0.55f);
        setSide(*copied, MorphFX::ParameterId::FilterCutoffHz, 'a', 1200.0f);
        setSide(*copied, MorphFX::ParameterId::FilterType, 'a', 1.0f);
        setSide(*copied, MorphFX::ParameterId::ReverbLevel, 'a', 0.4f);
        copied->setMatrixCell('a', 0, 6, 65);
        copied->setModuleSet('a', aSet);

        // B starts somewhere else in every category the copy has to carry.
        MorphFX::GraphTopology bSet;
        bSet.add(MorphFX::ModuleType::DelayB);
        setSide(*copied, MorphFX::ParameterId::DelayTimeAMs, 'b', 55.0f);
        setSide(*copied, MorphFX::ParameterId::FeedbackA, 'b', -0.2f);
        setSide(*copied, MorphFX::ParameterId::FilterType, 'b', 2.0f);
        setSide(*copied, MorphFX::ParameterId::ReverbLevel, 'b', 0.0f);
        copied->setMatrixCell('b', 0, 6, -30);
        copied->setModuleSet('b', bSet);

        auto copyEditor = std::make_unique<PluginEditor>(*copied);
        check(copyEditor->findChildWithID("copyAToB") != nullptr &&
                  copyEditor->findChildWithID("copyBToA") != nullptr,
              "the editor offers both copies");

        check(copied->copyEnd('a', 'b'), "an end copies onto the other");
        check(!copied->copyEnd('a', 'a') && !copied->copyEnd('c', 'b'),
              "a copy onto itself or from a side that is not one is refused");

        bool sameValues = true;
        for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
        {
            const MorphFX::ParameterId id = PluginProcessor::kProgramParameters[i];
            sameValues = sameValues && sameValue(parameterValue(*copied, id, 'a'),
                                                 parameterValue(*copied, id, 'b'));
        }
        for (std::size_t i = 0; i < PluginProcessor::kModernParameterCount; ++i)
        {
            const MorphFX::ParameterId id = PluginProcessor::kModernParameters[i];
            sameValues = sameValues && sameValue(parameterValue(*copied, id, 'a'),
                                                 parameterValue(*copied, id, 'b'));
        }
        check(sameValues, "the copied end holds the same thirty values as its source");

        bool sameRouting = true;
        for (std::uint32_t source = 0; source < MorphFX::kMatrixSourceCount; ++source)
        {
            for (std::uint32_t destination = 1;
                 destination <= MorphFX::kMatrixDestinationCount; ++destination)
            {
                sameRouting = sameRouting && copied->getMatrixCell('a', source, destination) ==
                                                 copied->getMatrixCell('b', source, destination);
            }
        }
        check(sameRouting, "the copy carries the routing grid");
        check(copied->getMorphController().getTopologyB() == aSet,
              "the copy carries the module set");

        // The reference is the same effect written by hand into both ends, so the two
        // processors differ only in how the destination got its values.
        auto reference = std::make_unique<PluginProcessor>();
        reference->prepareToPlay(44100.0, kBlock);
        for (const char side : {'a', 'b'})
        {
            for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
            {
                const MorphFX::ParameterId id = PluginProcessor::kProgramParameters[i];
                setSide(*reference, id, side, parameterValue(*copied, id, 'a'));
            }
            for (std::size_t i = 0; i < PluginProcessor::kModernParameterCount; ++i)
            {
                const MorphFX::ParameterId id = PluginProcessor::kModernParameters[i];
                setSide(*reference, id, side, parameterValue(*copied, id, 'a'));
            }
            reference->setMatrixCell(side, 0, 6, 65);
            reference->setModuleSet(side, aSet);
        }

        const juce::AudioBuffer<float> copiedOut = renderEnd(*copied, 1.0f, kBlock, kBlocks);
        const juce::AudioBuffer<float> referenceOut = renderEnd(*reference, 1.0f, kBlock, kBlocks);
        float largest = 0.0f;
        float loudest = 0.0f;
        for (int channel = 0; channel < 2; ++channel)
        {
            for (int i = 0; i < kFrames; ++i)
            {
                largest = std::max(largest, std::abs(copiedOut.getSample(channel, i) -
                                                     referenceOut.getSample(channel, i)));
                loudest = std::max(loudest, std::abs(referenceOut.getSample(channel, i)));
            }
        }
        check(loudest > 0.01f,
              "the hand-set reference reaches the destination end with signal");
        std::printf("copy render: largest difference %.9f against a peak of %.3f\n",
                    static_cast<double>(largest), static_cast<double>(loudest));
        check(largest < 1.0e-6f,
              "the destination end renders as the same effect set by hand");
    }

    // A swap is two copies through one snapshot, and the proof is that each end renders the
    // setting the other held. The expected sound is built by hand - the other end's thirty
    // values written onto this end, its routing cell and its module set written the way an edit
    // writes them - so the comparison leans on neither copyEnd nor the swap's own path. The two
    // ends are also required to differ first: two identical ends would pass any exchange.
    {
        constexpr int kBlock = 256;
        constexpr int kBlocks = 60;

        // Both ends keep both delay lines, so each has a chain to render; the extra module is
        // what differs between the sets.
        MorphFX::GraphTopology aSet;
        aSet.add(MorphFX::ModuleType::DelayA);
        aSet.add(MorphFX::ModuleType::DelayB);
        aSet.add(MorphFX::ModuleType::Filter);
        MorphFX::GraphTopology bSet;
        bSet.add(MorphFX::ModuleType::DelayA);
        bSet.add(MorphFX::ModuleType::DelayB);
        bSet.add(MorphFX::ModuleType::Reverb);

        const auto configure = [&aSet, &bSet](PluginProcessor& processor) {
            processor.prepareToPlay(44100.0, kBlock);
            setSide(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', 190.0f);
            setSide(processor, MorphFX::ParameterId::FeedbackA, 'a', 0.5f);
            setSide(processor, MorphFX::ParameterId::FilterCutoffHz, 'a', 1500.0f);
            setSide(processor, MorphFX::ParameterId::ReverbLevel, 'a', 0.35f);
            setSide(processor, MorphFX::ParameterId::Mix, 'a', 0.6f);
            setSide(processor, MorphFX::ParameterId::ModFxLevel, 'a', 0.9f);
            setSide(processor, MorphFX::ParameterId::EchoFxLevel, 'a', 0.9f);
            processor.setMatrixCell('a', 1, 4, 50);
            processor.setModuleSet('a', aSet);

            setSide(processor, MorphFX::ParameterId::DelayTimeAMs, 'b', 420.0f);
            setSide(processor, MorphFX::ParameterId::FeedbackA, 'b', -0.35f);
            setSide(processor, MorphFX::ParameterId::FilterCutoffHz, 'b', 480.0f);
            setSide(processor, MorphFX::ParameterId::ReverbLevel, 'b', 0.0f);
            setSide(processor, MorphFX::ParameterId::Mix, 'b', 0.6f);
            setSide(processor, MorphFX::ParameterId::ModFxLevel, 'b', 0.9f);
            setSide(processor, MorphFX::ParameterId::EchoFxLevel, 'b', 0.9f);
            processor.setMatrixCell('b', 1, 4, -60);
            processor.setModuleSet('b', bSet);
        };

        // One processor per render: a second render on the same processor would begin with the
        // first one's tails still in the delay lines.
        auto beforeA = std::make_unique<PluginProcessor>();
        configure(*beforeA);
        const juce::AudioBuffer<float> aBefore = renderEnd(*beforeA, 0.0f, kBlock, kBlocks);

        auto beforeB = std::make_unique<PluginProcessor>();
        configure(*beforeB);
        const juce::AudioBuffer<float> bBefore = renderEnd(*beforeB, 1.0f, kBlock, kBlocks);

        // The configured settings, read once so the references are written from numbers rather
        // than from another call into the code the swap uses.
        std::array<float, PluginProcessor::kProgramParameterCount> classic[2];
        std::array<float, PluginProcessor::kModernParameterCount> modern[2];
        for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
        {
            classic[0][i] = parameterValue(*beforeB, PluginProcessor::kProgramParameters[i], 'a');
            classic[1][i] = parameterValue(*beforeB, PluginProcessor::kProgramParameters[i], 'b');
        }
        for (std::size_t i = 0; i < PluginProcessor::kModernParameterCount; ++i)
        {
            modern[0][i] = parameterValue(*beforeB, PluginProcessor::kModernParameters[i], 'a');
            modern[1][i] = parameterValue(*beforeB, PluginProcessor::kModernParameters[i], 'b');
        }

        // What each end must play after the swap: the other end's setting, written onto it by
        // hand, with that setting's routing cell and module set.
        const auto writeByHand = [&classic, &modern](PluginProcessor& processor, char side,
                                                     std::size_t from, int cell,
                                                     const MorphFX::GraphTopology& set) {
            for (std::size_t i = 0; i < PluginProcessor::kProgramParameterCount; ++i)
            {
                setSide(processor, PluginProcessor::kProgramParameters[i], side, classic[from][i]);
            }
            for (std::size_t i = 0; i < PluginProcessor::kModernParameterCount; ++i)
            {
                setSide(processor, PluginProcessor::kModernParameters[i], side, modern[from][i]);
            }
            processor.setMatrixCell(side, 1, 4, cell);
            processor.setModuleSet(side, set);
        };

        auto referenceA = std::make_unique<PluginProcessor>();
        configure(*referenceA);
        writeByHand(*referenceA, 'a', 1, -60, bSet);
        const auto aExpected = renderEnd(*referenceA, 0.0f, kBlock, kBlocks);

        auto referenceB = std::make_unique<PluginProcessor>();
        configure(*referenceB);
        writeByHand(*referenceB, 'b', 0, 50, aSet);
        const auto bExpected = renderEnd(*referenceB, 1.0f, kBlock, kBlocks);

        auto afterA = std::make_unique<PluginProcessor>();
        configure(*afterA);
        afterA->swapEnds();
        const juce::AudioBuffer<float> aAfter = renderEnd(*afterA, 0.0f, kBlock, kBlocks);

        auto afterB = std::make_unique<PluginProcessor>();
        configure(*afterB);
        afterB->swapEnds();
        const juce::AudioBuffer<float> bAfter = renderEnd(*afterB, 1.0f, kBlock, kBlocks);

        auto twice = std::make_unique<PluginProcessor>();
        configure(*twice);
        twice->swapEnds();
        twice->swapEnds();
        const juce::AudioBuffer<float> aTwice = renderEnd(*twice, 0.0f, kBlock, kBlocks);

        auto swapEditor = std::make_unique<PluginEditor>(*afterA);
        check(swapEditor->findChildWithID("swapEnds") != nullptr,
              "the editor offers the swap");

        check(sameValue(parameterValue(*afterA, MorphFX::ParameterId::DelayTimeAMs, 'a'), 420.0f) &&
                  sameValue(parameterValue(*afterA, MorphFX::ParameterId::DelayTimeAMs, 'b'),
                            190.0f),
              "the swap exchanges the two ends' values");
        check(afterA->getMatrixCell('a', 1, 4) == -60 && afterA->getMatrixCell('b', 1, 4) == 50,
              "the swap exchanges the routing");
        check(afterA->getMorphController().getTopologyA() == bSet &&
                  afterA->getMorphController().getTopologyB() == aSet,
              "the swap exchanges the module sets");

        const float endsDiffer = largestDifference(aBefore, bBefore);
        const float atA = largestDifference(aAfter, aExpected);
        const float atB = largestDifference(bAfter, bExpected);
        std::printf("swap render: ends differ by %.3f, exchange agrees by %.9f at A and "
                    "%.9f at B\n",
                    static_cast<double>(endsDiffer), static_cast<double>(atA),
                    static_cast<double>(atB));
        check(endsDiffer > 0.05f, "the two ends start out audibly different");
        check(atA < 1.0e-6f && atB < 1.0e-6f,
              "each end renders the setting the other held");
        check(largestDifference(aTwice, aBefore) < 1.0e-6f,
              "swapping twice restores the pair");
    }

    // Capturing the blend: the pair at 0.4 becomes both ends, so a sound found in the middle can
    // start the next patch. The engine weighs two delay paths by Position, so one end alone plays
    // one path and never the blend; both ends take the interpolated values and the pair goes on
    // playing what it played. The ends share a module set, which is the case a capture can hold.
    {
        constexpr int kBlock = 256;
        constexpr int kBlocks = 60;
        constexpr float kPosition = 0.4f;

        MorphFX::GraphTopology set;
        set.add(MorphFX::ModuleType::DelayA);
        set.add(MorphFX::ModuleType::DelayB);
        set.add(MorphFX::ModuleType::Filter);

        const auto configure = [&set](PluginProcessor& processor) {
            processor.prepareToPlay(44100.0, kBlock);
            setSide(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', 190.0f);
            setSide(processor, MorphFX::ParameterId::FeedbackA, 'a', 0.5f);
            setSide(processor, MorphFX::ParameterId::FilterCutoffHz, 'a', 1500.0f);
            setSide(processor, MorphFX::ParameterId::DelayTimeAMs, 'b', 420.0f);
            setSide(processor, MorphFX::ParameterId::FeedbackA, 'b', -0.35f);
            setSide(processor, MorphFX::ParameterId::FilterCutoffHz, 'b', 480.0f);
            for (const char side : {'a', 'b'})
            {
                setSide(processor, MorphFX::ParameterId::Mix, side, 0.6f);
                setSide(processor, MorphFX::ParameterId::ModFxLevel, side, 0.9f);
                setSide(processor, MorphFX::ParameterId::EchoFxLevel, side, 0.9f);
                processor.setModuleSet(side, set);
            }
            processor.setMatrixCell('a', 1, 4, 40);
            processor.setMatrixCell('b', 1, 4, -40);
            setGlobal(processor, MorphFX::ParameterId::MorphPosition, kPosition);
            // The parameter names the position; a block is where the engine takes it, and a
            // capture reads the position that sounds rather than the parameter's copy.
            juce::AudioBuffer<float> positionBlock(2, kBlock);
            juce::MidiBuffer positionMidi;
            positionBlock.clear();
            processor.processBlock(positionBlock, positionMidi);
        };

        auto blend = std::make_unique<PluginProcessor>();
        configure(*blend);
        const auto blendOut = renderEnd(*blend, kPosition, kBlock, kBlocks);

        auto endA = std::make_unique<PluginProcessor>();
        configure(*endA);
        const auto endAOut = renderEnd(*endA, 0.0f, kBlock, kBlocks);

        // A fresh pair, captured and then played: the blend processor above has already been
        // through the engine's smoothing, so comparing its own second render would compare a
        // settled engine against a starting one.
        auto captured = std::make_unique<PluginProcessor>();
        configure(*captured);
        juce::String why;
        check(captured->captureBlend(why), "a pair whose ends share a set captures");
        check(std::abs(globalValue(*captured, MorphFX::ParameterId::MorphPosition) - kPosition) <
                  1.0e-6f,
              "the capture leaves Position where it was");

        // The value the capture must write, from the law the controller publishes with: 190 ms
        // to 420 ms at the straight part of the curve is 190 + 230 * 0.4, and the cell moves
        // 40 to -40 the same way. Both ends, or the pair would be a blend of the blend.
        bool bothEnds = true;
        for (const char side : {'a', 'b'})
        {
            bothEnds = bothEnds &&
                       std::abs(parameterValue(*captured, MorphFX::ParameterId::DelayTimeAMs, side) -
                                282.0f) < 0.05f &&
                       captured->getMatrixCell(side, 1, 4) == 8;
        }
        check(bothEnds, "the capture writes the interpolated values into both ends");

        const auto capturedOut = renderEnd(*captured, kPosition, kBlock, kBlocks);
        const float fromEnd = largestDifference(blendOut, endAOut);
        const float atBlend = largestDifference(capturedOut, blendOut);
        std::printf("capture render: blend differs from the A end by %.3f, captured ends agree "
                    "by %.9f\n",
                    static_cast<double>(fromEnd), static_cast<double>(atBlend));
        check(fromEnd > 0.05f, "the blend differs from the end it was taken from");
        check(atBlend < 1.0e-5f, "the captured ends play what the blend played");
    }

    // A capture refuses a pair whose ends build different module sets: one set goes into both
    // ends, so either end's would drop the other graph and the sound would change with no
    // control moved. Nothing is written, so the values, the routing and the two sets stay as
    // they were - and the same pair captures once the sets match, which makes the refusal about
    // the mismatch rather than about capture.
    {
        constexpr float kPosition = 0.3f;

        MorphFX::GraphTopology aSet;
        aSet.add(MorphFX::ModuleType::DelayA);
        aSet.add(MorphFX::ModuleType::DelayB);
        MorphFX::GraphTopology bSet = aSet;
        bSet.add(MorphFX::ModuleType::Reverb);

        auto differing = std::make_unique<PluginProcessor>();
        differing->prepareToPlay(44100.0, 256);
        differing->setModuleSet('a', aSet);
        differing->setModuleSet('b', bSet);
        setSide(*differing, MorphFX::ParameterId::DelayTimeAMs, 'a', 190.0f);
        setSide(*differing, MorphFX::ParameterId::DelayTimeAMs, 'b', 420.0f);
        for (const char side : {'a', 'b'})
        {
            setSide(*differing, MorphFX::ParameterId::Mix, side, 0.6f);
            setSide(*differing, MorphFX::ParameterId::ModFxLevel, side, 0.9f);
            setSide(*differing, MorphFX::ParameterId::EchoFxLevel, side, 0.9f);
        }
        differing->setMatrixCell('a', 1, 4, 40);
        differing->setMatrixCell('b', 1, 4, -40);
        setGlobal(*differing, MorphFX::ParameterId::MorphPosition, kPosition);

        juce::String refusal;
        check(!differing->captureBlend(refusal),
              "the capture refuses a pair whose ends build different module sets");
        check(refusal.containsIgnoreCase("A builds") && refusal.containsIgnoreCase("B builds") &&
                  refusal.contains("Delay A") && refusal.contains("Reverb"),
              "the refusal names the two sets in the panel's own words");

        const float delayA =
            parameterValue(*differing, MorphFX::ParameterId::DelayTimeAMs, 'a');
        const float delayB =
            parameterValue(*differing, MorphFX::ParameterId::DelayTimeAMs, 'b');
        const float position = globalValue(*differing, MorphFX::ParameterId::MorphPosition);
        check(std::abs(delayA - 190.0f) < 1.0e-4f && std::abs(delayB - 420.0f) < 1.0e-4f &&
                  std::abs(position - kPosition) < 1.0e-6f,
              "the refusal writes no parameter");
        check(differing->getMatrixCell('a', 1, 4) == 40 &&
                  differing->getMatrixCell('b', 1, 4) == -40,
              "the refusal leaves the routing alone");
        check(differing->getMorphController().getTopologyA() == aSet &&
                  differing->getMorphController().getTopologyB() == bSet,
              "the refusal leaves each end's modules alone");

        // The same pair with the sets matched: the guard is the mismatch, not capture itself.
        differing->setModuleSet('b', aSet);
        juce::String matched;
        check(differing->captureBlend(matched), "the refusal ends when the sets match");
    }

    // Previewing across a set change (1.4): when the ends build different module sets a preview
    // does not only move the position, it swaps the graph, so the engine that plays the
    // previewed end starts mid-render. The check plays the pair at 0.4 (A's set, no filter),
    // previews B, and requires the settled output to be what a pair whose set and position are
    // B's plays - the same values through the filtered set as one graph the processor prepared
    // that way. The same values without the filter are rendered too, so the measurement is of
    // the set changing and not only of the values.
    {
        constexpr int kBlock = 256;
        constexpr int kBlocks = 344;      // 2 s at 44.1 kHz: the swap at block 8, then a settle
        constexpr int kPreviewBlock = 8;  // 46 ms into the render
        constexpr int kTailBlocks = 40;   // the last 232 ms: past the swap and the delays

        MorphFX::GraphTopology plain;
        plain.add(MorphFX::ModuleType::DelayA);
        plain.add(MorphFX::ModuleType::DelayB);
        MorphFX::GraphTopology filtered = plain;
        filtered.add(MorphFX::ModuleType::Filter);

        // No feedback and no modulation: a delay line then holds exactly the last delay's worth
        // of input, so a graph that starts mid-render reaches the state one that has played
        // since the start reaches, and the settled tails can be compared sample for sample.
        const auto voice = [](PluginProcessor& processor, char side, float delayA, float delayB,
                              float cutoff) {
            setSide(processor, MorphFX::ParameterId::DelayTimeAMs, side, delayA);
            setSide(processor, MorphFX::ParameterId::DelayTimeBMs, side, delayB);
            setSide(processor, MorphFX::ParameterId::FilterCutoffHz, side, cutoff);
            for (const MorphFX::ParameterId id : {MorphFX::ParameterId::FeedbackA,
                                                  MorphFX::ParameterId::FeedbackB,
                                                  MorphFX::ParameterId::CrossFeedback,
                                                  MorphFX::ParameterId::LfoDepthMs,
                                                  MorphFX::ParameterId::Lfo2DepthMs}) {
                setSide(processor, id, side, 0.0f);
            }
            setSide(processor, MorphFX::ParameterId::Mix, side, 0.6f);
            setSide(processor, MorphFX::ParameterId::ModFxLevel, side, 0.9f);
            setSide(processor, MorphFX::ParameterId::EchoFxLevel, side, 0.9f);
        };

        // One render of the 220 Hz tone, whole, with the preview written at `previewBlock`: a
        // block index past the end never writes it, which is the reference's render.
        const auto render = [](PluginProcessor& processor, int previewBlock) {
            juce::AudioBuffer<float> out(2, kBlocks * kBlock);
            juce::AudioBuffer<float> block(2, kBlock);
            juce::MidiBuffer midi;
            for (int index = 0; index < kBlocks; ++index) {
                if (index == previewBlock) {
                    setGlobal(processor, MorphFX::ParameterId::Preview, 2.0f);
                }
                for (int channel = 0; channel < 2; ++channel) {
                    auto* samples = block.getWritePointer(channel);
                    for (int i = 0; i < kBlock; ++i) {
                        const double seconds =
                            static_cast<double>(index * kBlock + i) / 44100.0;
                        const double phase =
                            juce::MathConstants<double>::twoPi * 220.0 * seconds;
                        samples[i] = static_cast<float>(0.5 * std::sin(phase));
                    }
                }
                processor.processBlock(block, midi);
                for (int channel = 0; channel < 2; ++channel) {
                    out.copyFrom(channel, index * kBlock, block, channel, 0, kBlock);
                }
            }
            return out;
        };

        // B's sound as one graph: both ends B's values through B's set, at position 1.
        const auto oneGraph = [&voice](const MorphFX::GraphTopology& set) {
            auto processor = std::make_unique<PluginProcessor>();
            processor->setModuleSet('a', set);
            processor->setModuleSet('b', set);
            voice(*processor, 'a', 320.0f, 420.0f, 700.0f);
            voice(*processor, 'b', 320.0f, 420.0f, 700.0f);
            setGlobal(*processor, MorphFX::ParameterId::MorphPosition, 1.0f);
            processor->prepareToPlay(44100.0, kBlock);
            return processor;
        };

        // The pair: sets and values both differ between the ends, and the sets are written
        // before prepareToPlay, which is what decides that this pair renders through the
        // crossfade rather than one engine.
        auto pair = std::make_unique<PluginProcessor>();
        pair->setModuleSet('a', plain);
        pair->setModuleSet('b', filtered);
        voice(*pair, 'a', 190.0f, 300.0f, 1200.0f);
        voice(*pair, 'b', 320.0f, 420.0f, 700.0f);
        setGlobal(*pair, MorphFX::ParameterId::MorphPosition, 0.4f);
        pair->prepareToPlay(44100.0, kBlock);

        auto endB = oneGraph(filtered);
        auto valuesWithoutFilter = oneGraph(plain);

        const juce::AudioBuffer<float> previewed = render(*pair, kPreviewBlock);
        const juce::AudioBuffer<float> atEndB = render(*endB, kBlocks);
        const juce::AudioBuffer<float> plainAtB = render(*valuesWithoutFilter, kBlocks);

        const int tailStart = (kBlocks - kTailBlocks) * kBlock;
        const auto tailDifference = [tailStart](const juce::AudioBuffer<float>& first,
                                                const juce::AudioBuffer<float>& second) {
            float largest = 0.0f;
            for (int channel = 0; channel < first.getNumChannels(); ++channel) {
                for (int frame = tailStart; frame < first.getNumSamples(); ++frame) {
                    largest = std::max(
                        largest, std::abs(first.getSample(channel, frame) -
                                          second.getSample(channel, frame)));
                }
            }
            return largest;
        };

        float tailPeak = 0.0f;
        for (int channel = 0; channel < previewed.getNumChannels(); ++channel) {
            for (int frame = tailStart; frame < previewed.getNumSamples(); ++frame) {
                tailPeak = std::max(tailPeak, std::abs(previewed.getSample(channel, frame)));
            }
        }

        const float atEndBDifference = tailDifference(previewed, atEndB);
        const float setDifference = tailDifference(atEndB, plainAtB);
        std::printf("preview set swap: tail peak %.3f, previewed vs end B %.9f, end B vs the "
                    "same values through A's set %.4f\n",
                    static_cast<double>(tailPeak), static_cast<double>(atEndBDifference),
                    static_cast<double>(setDifference));
        check(tailPeak > 1.0e-3f, "the previewed pair still plays after the graph swap");
        check(setDifference > 1.0e-2f,
              "the two sets are far enough apart for the comparison to mean the set");
        check(atEndBDifference < 1.0e-5f,
              "a previewed end with its own set sounds as that end as one graph");
    }

    // The editor's preview buttons (1.4): what sounds is the host parameter's, so the check for
    // the sound is HostCheck's; these two lines are the reach - the press has to write the same
    // value, and pressing the lit button has to put the pair back without moving Position.
    {
        auto pair = std::make_unique<PluginProcessor>();
        pair->prepareToPlay(44100.0, 256);
        setGlobal(*pair, MorphFX::ParameterId::MorphPosition, 0.35f);
        auto editor = std::make_unique<PluginEditor>(*pair);
        auto* hearA = dynamic_cast<juce::TextButton*>(editor->findChildWithID("previewA"));
        auto* hearB = dynamic_cast<juce::TextButton*>(editor->findChildWithID("previewB"));
        check(hearA != nullptr && hearB != nullptr, "the editor offers hearing either end");
        if (hearB != nullptr)
        {
            hearB->onClick();
            check(pair->previewedEnd() == 'b' && hearB->getToggleState(),
                  "pressing Hear B holds end B");
            check(std::abs(globalValue(*pair, MorphFX::ParameterId::MorphPosition) - 0.35f) <
                      1.0e-6f,
                  "the press leaves Position alone");
            hearB->onClick();
            check(pair->previewedEnd() == 0 && !hearB->getToggleState(),
                  "pressing it again returns the pair");
        }
    }

    // Tapping from the window (2.2): the press is the only surface the taps have, so two
    // presses have to reach the processor and move the row's divided lines. The button reads
    // the real clock, so the interval is whatever the machine made of the two presses: the
    // tempo that interval sets is read back from the parameter the tap publishes, and the row's
    // delay is held to that tempo rather than to a band around a 120 ms press. The fixed band
    // is what failed the mac runner, where the sleep between the presses ran long.
    {
        auto tapper = std::make_unique<PluginProcessor>();
        tapper->setHostTempo(120.0);
        tapper->setCurrentProgram(2);
        auto editor = std::make_unique<PluginEditor>(*tapper);
        auto* tap = dynamic_cast<juce::TextButton*>(editor->findChildWithID("tapTempo"));
        check(tap != nullptr, "the editor offers tapping the tempo");
        if (tap != nullptr)
        {
            const float before =
                parameterValue(*tapper, MorphFX::ParameterId::DelayTimeAMs, 'a');
            tap->onClick();
            check(sameValue(parameterValue(*tapper, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                            before),
                  "one press only starts the count");
            juce::Thread::sleep(120);
            tap->onClick();
            const float tapped =
                parameterValue(*tapper, MorphFX::ParameterId::DelayTimeAMs, 'a');
            // A division scales with the tempo in force, so the tapped delay is the 120 bpm
            // delay times the ratio of the two tempos. The tempo is the one the tap wrote,
            // which is the interval this machine produced - a slow runner's overshoot cannot
            // turn a right tap into a wrong reading.
            const float bpm = globalValue(*tapper, MorphFX::ParameterId::TapTempoBpm);
            const float expected =
                before * static_cast<float>(120.0 / static_cast<double>(bpm));
            std::printf("tap: tempo %.1f bpm, delay %.2f ms (want %.2f from %.2f at 120)\n",
                        static_cast<double>(bpm), static_cast<double>(tapped),
                        static_cast<double>(expected), static_cast<double>(before));
            check(tapped < before && bpm > 121.0f &&
                      std::abs(tapped - expected) <= 0.02f * before,
                  "the second press sets the echoes to the tapped tempo");
        }
    }

    // 5.4 undo. An undo is the pair before an edit: the editor pushes one when a rotary's drag
    // starts, which is the burst of moves a hand makes, and the processor pushes one before
    // each edit it performs. A press puts the last one back and steps further back on the next.
    {
        PluginProcessor edited;
        setSide(edited, MorphFX::ParameterId::DelayTimeAMs, 'a', 120.0f);
        setSide(edited, MorphFX::ParameterId::FeedbackA, 'a', 0.20f);
        setSide(edited, MorphFX::ParameterId::DelayTimeBMs, 'b', 400.0f);
        check(!edited.canUndo(), "a pair that was never edited has nothing to undo");

        edited.beginUndoEdit("Delay A");
        setSide(edited, MorphFX::ParameterId::DelayTimeAMs, 'a', 300.0f);
        edited.beginUndoEdit("Delay A");
        setSide(edited, MorphFX::ParameterId::DelayTimeAMs, 'a', 450.0f);
        setGlobal(edited, MorphFX::ParameterId::MorphPosition, 0.8f);

        check(edited.undo() &&
                  sameValue(parameterValue(edited, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                            300.0f),
              "undo puts back the value the edit replaced");
        check(sameValue(globalValue(edited, MorphFX::ParameterId::MorphPosition), 0.0f),
              "and the morph axis the snapshot held");
        check(edited.undo() &&
                  sameValue(parameterValue(edited, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                            120.0f) &&
                  sameValue(parameterValue(edited, MorphFX::ParameterId::FeedbackA, 'a'),
                            0.20f),
              "a second undo steps further back, the whole end with it");
        check(!edited.canUndo(), "and the stack is empty after it");
        const float standing = parameterValue(edited, MorphFX::ParameterId::DelayTimeAMs, 'a');
        check(!edited.undo() &&
                  sameValue(parameterValue(edited, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                            standing),
              "an undo with nothing waiting changes nothing");

        // An edit the processor performs is on the same stack: a copy puts back what it
        // replaced, so a press after a copy is not a special case.
        setSide(edited, MorphFX::ParameterId::DelayTimeBMs, 'b', 111.0f);
        edited.copyEnd('a', 'b');
        check(sameValue(parameterValue(edited, MorphFX::ParameterId::DelayTimeAMs, 'b'),
                        120.0f),
              "a copy writes the source end onto the other");
        check(edited.undo() &&
                  sameValue(parameterValue(edited, MorphFX::ParameterId::DelayTimeBMs, 'b'),
                            111.0f),
              "undo puts back what a copy replaced");
    }

    // The surfaces that edit program data without a rotary push the same snapshot (5.4): a
    // routing cell is a drag, a chooser writes its parameter from a list, and a module toggle
    // writes that end's set. Each is pressed through the control itself, so a control that
    // lost its wiring is what fails - the snapshot being written by hand would pass whatever
    // the window did.
    {
        PluginProcessor fixed;
        const auto window = std::make_unique<PluginEditor>(fixed);
        auto* const matrixPage = window->findChildWithID("matrixPageArea");
        auto* const cell =
            matrixPage != nullptr
                ? dynamic_cast<juce::Slider*>(matrixPage->findChildWithID("matrixA_0_2"))
                : nullptr;
        auto* const undo = dynamic_cast<juce::TextButton*>(window->findChildWithID("undoEdit"));
        const auto findBox = [&window](const juce::String& id) {
            return dynamic_cast<juce::ComboBox*>(window->findChildWithID(id));
        };
        auto* const mode = findBox(PluginProcessor::programParameterId(
            MorphFX::ParameterId::RoutingMode, 'a'));
        auto* const destination = findBox(PluginProcessor::programParameterId(
            MorphFX::ParameterId::EnvelopeDestination, 'a'));
        auto* const family = findBox(
            PluginProcessor::parameterId(MorphFX::ParameterId::MorphCurveType));
        auto* const tapToggle = dynamic_cast<juce::ToggleButton*>(
            findOnModernPage(*window, "moduleA_tapDelay"));
        check(cell != nullptr && cell->onDragStart != nullptr && undo != nullptr &&
                  mode != nullptr && destination != nullptr && family != nullptr &&
                  tapToggle != nullptr,
              "the window offers a routing cell that opens an edit, three choosers and a "
              "module toggle");

        // A press reaches the processor through a posted message - a slider's default
        // notification is the asynchronous one - so the pump is the wait, as it is for the
        // program box above.
        juce::MessageManager& messages = *juce::MessageManager::getInstance();
        const auto pumped = [&messages](auto landed) {
            for (int attempt = 0; attempt < 100 && !landed(); ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
        };

        if (cell != nullptr && undo != nullptr)
        {
            if (cell->onDragStart != nullptr)
            {
                cell->onDragStart();
            }
            cell->setValue(70.0);
            pumped([&fixed] { return fixed.getMatrixCell('a', 0, 2) == 70; });
            check(fixed.getMatrixCell('a', 0, 2) == 70,
                  "dragging a routing cell writes the routing");
            undo->onClick();
            check(fixed.getMatrixCell('a', 0, 2) == 0,
                  "Undo puts back the routing a cell drag replaced");
        }

        if (mode != nullptr && undo != nullptr)
        {
            const auto modeValue = [&fixed] {
                return parameterValue(fixed, MorphFX::ParameterId::RoutingMode, 'a');
            };
            const float before = modeValue();
            mode->setSelectedItemIndex(2);
            pumped([&modeValue] { return sameValue(modeValue(), 2.0f); });
            check(sameValue(modeValue(), 2.0f), "choosing a routing mode writes the mode");
            undo->onClick();
            check(sameValue(modeValue(), before),
                  "Undo puts back the routing mode a chooser replaced");
        }

        if (destination != nullptr && undo != nullptr)
        {
            const auto destinationValue = [&fixed] {
                return parameterValue(fixed, MorphFX::ParameterId::EnvelopeDestination, 'a');
            };
            const float before = destinationValue();
            destination->setSelectedItemIndex(3);
            pumped([&destinationValue] { return sameValue(destinationValue(), 3.0f); });
            check(sameValue(destinationValue(), 3.0f),
                  "choosing an envelope destination writes it");
            undo->onClick();
            check(sameValue(destinationValue(), before),
                  "Undo puts back the envelope destination a chooser replaced");
        }

        if (family != nullptr && undo != nullptr)
        {
            const auto familyValue = [&fixed] {
                return globalValue(fixed, MorphFX::ParameterId::MorphCurveType);
            };
            // From the second family rather than the default, so a snapshot that left the
            // family out would put back the default and be seen; the list has to follow the
            // parameter before its own selection counts as a change.
            setGlobal(fixed, MorphFX::ParameterId::MorphCurveType, 1.0f);
            pumped([&family] { return family->getSelectedItemIndex() == 1; });
            const float before = familyValue();
            family->setSelectedItemIndex(0);
            pumped([&familyValue] { return sameValue(familyValue(), 0.0f); });
            check(sameValue(familyValue(), 0.0f), "choosing a curve family writes the family");
            undo->onClick();
            check(sameValue(familyValue(), before),
                  "Undo puts back the curve family a chooser replaced");
        }

        // A module set has no parameter of its own, so the press is where its snapshot has to
        // come from. The light is read back after the undo as well, because the window draws
        // the set the processor holds rather than the state a press left the switch in.
        if (tapToggle != nullptr && undo != nullptr)
        {
            const MorphFX::GraphTopology before = fixed.getMorphController().getTopologyA();
            tapToggle->setToggleState(false, juce::sendNotification);
            check(before.has(MorphFX::ModuleType::TapDelay) &&
                      !fixed.getMorphController().getTopologyA().has(
                          MorphFX::ModuleType::TapDelay),
                  "a module toggle writes that end's set");
            undo->onClick();
            check(fixed.getMorphController().getTopologyA() == before &&
                      tapToggle->getToggleState(),
                  "Undo puts back the module set a toggle replaced, and the light with it");
        }
    }

    // 5.2: a host asks for a bigger surface and the window is drawn at 125 or 150 percent. The
    // design does not move - the layout is always the 620 x 768 it is written in - so every
    // cell keeps its rectangle and is drawn at the same factor, and the tallest page still ends
    // inside 768. A request outside 100 to 150 stops at the nearer end.
    {
        PluginProcessor scaled;
        PluginEditor window(scaled);
        juce::Component* const cells[] = {
            window.findChildWithID(PluginProcessor::programParameterId(
                MorphFX::ParameterId::DelayTimeAMs, 'a')),
            window.findChildWithID("presetName"), window.findChildWithID("undoEdit")};
        const bool there = cells[0] != nullptr && cells[1] != nullptr && cells[2] != nullptr;
        check(there, "the window has a panel dial, the preset name and Undo to measure");
        if (there)
        {
            juce::Rectangle<int> design[3];
            for (int i = 0; i < 3; ++i)
            {
                design[i] = cells[i]->getBounds();
            }
            const auto scaledRect = [](const juce::Rectangle<int>& r, float s) {
                return juce::Rectangle<int>(
                    juce::roundToInt(static_cast<float>(r.getX()) * s),
                    juce::roundToInt(static_cast<float>(r.getY()) * s),
                    juce::roundToInt(static_cast<float>(r.getWidth()) * s),
                    juce::roundToInt(static_cast<float>(r.getHeight()) * s));
            };
            const auto close = [](const juce::Rectangle<int>& a,
                                  const juce::Rectangle<int>& b) {
                return std::abs(a.getX() - b.getX()) <= 1 &&
                       std::abs(a.getY() - b.getY()) <= 1 &&
                       std::abs(a.getWidth() - b.getWidth()) <= 1 &&
                       std::abs(a.getHeight() - b.getHeight()) <= 1;
            };
            bool together = true;
            bool sizeHeld = true;
            bool designHeld = true;
            juce::String drawnList;
            for (const float scale : {1.0f, 1.25f, 1.5f})
            {
                window.setScaleFactor(scale);
                const juce::Rectangle<int> drawn = window.drawnBounds();
                designHeld =
                    designHeld && window.getWidth() == 620 && window.getHeight() == 768;
                sizeHeld = sizeHeld && drawn == scaledRect(window.getLocalBounds(), scale);
                for (int i = 0; i < 3; ++i)
                {
                    together = together &&
                               close(cells[i]->getScreenBounds(), scaledRect(design[i], scale));
                }
                drawnList << (drawnList.isEmpty() ? "" : ", ")
                          << juce::String(scale * 100.0f, 0) << "% " << drawn.getWidth() << "x"
                          << drawn.getHeight();
            }
            window.setScaleFactor(2.0f);
            const float high = window.editorScale();
            window.setScaleFactor(0.25f);
            const float low = window.editorScale();
            window.setScaleFactor(1.0f);
            std::printf("scale: %s; 200%% asks %.2f, 25%% asks %.2f\n", drawnList.toRawUTF8(),
                        static_cast<double>(high), static_cast<double>(low));
            check(designHeld, "the design keeps its 620x768 at every scale");
            check(sizeHeld, "and the window draws the design at the scale it was asked for");
            check(together, "every cell moves together: each is its own rectangle times the"
                            " scale");
            check(sameValue(high, 1.5f) && sameValue(low, 1.0f),
                  "a scale outside 100 to 150 stops at the nearer end");
        }
    }

    // The history is a list and not a stack of values (5.4): every edit carries the name of the
    // control or the press that made it, and a press on any line puts that step back. The
    // restored step and the ones after it go, because those edits were made to a pair the
    // restored one replaces.
    {
        PluginProcessor named;
        setSide(named, MorphFX::ParameterId::DelayTimeAMs, 'a', 100.0f);
        named.beginUndoEdit("Delay A");
        setSide(named, MorphFX::ParameterId::DelayTimeAMs, 'a', 200.0f);
        named.beginUndoEdit("Delay B");
        setSide(named, MorphFX::ParameterId::DelayTimeBMs, 'b', 600.0f);
        named.beginUndoEdit("Curve");
        setGlobal(named, MorphFX::ParameterId::MorphCurve, 0.7f);

        juce::String list;
        for (int step = 0; step < named.undoStepCount(); ++step)
        {
            list << (step == 0 ? "" : ", ") << named.undoStepName(step);
        }
        std::printf("undo: %d steps - %s\n", named.undoStepCount(), list.toRawUTF8());
        check(named.undoStepCount() == 3 && named.undoStepName(0) == "Delay A" &&
                  named.undoStepName(1) == "Delay B" && named.undoStepName(2) == "Curve",
              "the history names each step, oldest first");
        check(named.undoStepName(3).isEmpty() && named.undoStepName(-1).isEmpty(),
              "a step that is not in the history has no name");

        // The middle step, not the newest: the pair goes back to what it held before that edit,
        // and the two steps after it go with it.
        check(named.restoreUndoStep(1) &&
                  sameValue(parameterValue(named, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                            200.0f) &&
                  !sameValue(parameterValue(named, MorphFX::ParameterId::DelayTimeBMs, 'b'),
                             600.0f),
              "restoring a step puts back the pair it held, not only the newest");
        check(named.undoStepCount() == 1 && named.undoStepName(0) == "Delay A",
              "and the steps after it go, so the list names the ones still reachable");
        check(named.undo() &&
                  sameValue(parameterValue(named, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                            100.0f),
              "the step before it still steps back from there");
    }

    // The window's list (5.4) is the same names, newest first: a right press on Undo and a
    // press on a line are one conversion away from the processor's step. A menu needs a
    // window, so the check reads the list the press would show and takes its first line,
    // which is the press.
    {
        PluginProcessor windowed;
        auto window = std::make_unique<PluginEditor>(windowed);
        auto* const position = dynamic_cast<juce::Slider*>(window->findChildWithID(
            PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition)));
        check(position != nullptr && position->onDragStart != nullptr,
              "the window's Position dial opens an edit");
        if (position != nullptr)
        {
            const float before = globalValue(windowed, MorphFX::ParameterId::MorphPosition);
            position->onDragStart();
            position->setValue(0.6, juce::sendNotificationSync);
            const juce::StringArray names = window->undoHistory();
            std::printf("undo list: %s\n", names.joinIntoString(", ").toRawUTF8());
            check(names.size() == 1 && names[0] == "Morph Position",
                  "the window's list names the dial the edit was made on");
            check(window->restoreUndoStep(0) &&
                      sameValue(globalValue(windowed, MorphFX::ParameterId::MorphPosition),
                                before) &&
                      window->undoHistory().isEmpty(),
                  "a press on the list's line puts the pair back and the line goes");
        }
    }

    // The press itself (5.4): a right press on Undo is the list, so the branch has to be more
    // than compiled. The press goes through the same listener a window's mouse uses, and the
    // menu it opens is a temporary component on the desktop, which is the one thing this
    // process can see of it: a windowless check cannot click a line.
    {
        PluginProcessor pressed;
        auto window = std::make_unique<PluginEditor>(pressed);
        setGlobal(pressed, MorphFX::ParameterId::MorphCurve, 0.4f);
        pressed.beginUndoEdit("Morph Curve");
        setGlobal(pressed, MorphFX::ParameterId::MorphCurve, 0.9f);
        auto* const undo =
            dynamic_cast<juce::TextButton*>(window->findChildWithID("undoEdit"));
        check(undo != nullptr && window->undoHistory().size() == 1,
              "the window has an Undo button and a step to list");
        if (undo != nullptr)
        {
            const int before = juce::Desktop::getInstance().getNumComponents();
            const juce::Point<float> centre = undo->getLocalBounds().toFloat().getCentre();
            const juce::MouseEvent press(
                juce::Desktop::getInstance().getMainMouseSource(), centre,
                juce::ModifierKeys::rightButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, undo,
                undo, juce::Time::getCurrentTime(), centre, juce::Time::getCurrentTime(), 1,
                false);
            window->pressListenerForCheck().mouseDown(press);
            const auto count = [] { return juce::Desktop::getInstance().getNumComponents(); };
            for (int attempt = 0; attempt < 20 && count() <= before; ++attempt)
            {
                juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
            }
            std::printf("undo menu: %d desktop components before the press, %d after\n", before,
                        count());
            check(count() > before, "a right press on Undo opens the history");
            juce::PopupMenu::dismissAllActiveMenus();
            for (int attempt = 0; attempt < 20 && count() > before; ++attempt)
            {
                juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
            }
            std::printf("undo menu: %d desktop components once it is dismissed\n", count());
        }
    }

    // A/B compare is the same pair data through a slot of its own: the first press stores the
    // pair and leaves it playing, every press after it swaps the two, and a swap is an edit the
    // undo stack can put back.
    {
        PluginProcessor compared;
        setSide(compared, MorphFX::ParameterId::DelayTimeAMs, 'a', 120.0f);
        setSide(compared, MorphFX::ParameterId::DelayTimeBMs, 'b', 400.0f);
        compared.setMatrixCell('a', 0, 2, 45);
        setGlobal(compared, MorphFX::ParameterId::MorphPosition, 0.2f);
        setGlobal(compared, MorphFX::ParameterId::MorphCurve, 0.25f);
        check(!compared.hasComparePair(), "no compare slot before the first press");

        compared.comparePair();
        check(compared.hasComparePair() &&
                  sameValue(parameterValue(compared, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                            120.0f),
              "the first A/B press stores the pair and leaves it playing");

        setSide(compared, MorphFX::ParameterId::DelayTimeAMs, 'a', 260.0f);
        compared.setMatrixCell('a', 0, 2, -20);
        // The axis is part of the sound the slot names, so a swap moves Position and Curve
        // with the pair rather than leaving them where the edit put them.
        setGlobal(compared, MorphFX::ParameterId::MorphPosition, 0.8f);
        setGlobal(compared, MorphFX::ParameterId::MorphCurve, 0.75f);
        compared.comparePair();
        check(sameValue(parameterValue(compared, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        120.0f) &&
                  compared.getMatrixCell('a', 0, 2) == 45 &&
                  sameValue(globalValue(compared, MorphFX::ParameterId::MorphPosition), 0.2f) &&
                  sameValue(globalValue(compared, MorphFX::ParameterId::MorphCurve), 0.25f),
              "the next press puts the stored pair back, routing and axis included");

        // Moved off both stored values, so the press back has to restore the edit's axis
        // rather than leaving this one where it stands.
        setGlobal(compared, MorphFX::ParameterId::MorphPosition, 0.5f);
        setGlobal(compared, MorphFX::ParameterId::MorphCurve, 0.55f);
        compared.comparePair();
        check(sameValue(parameterValue(compared, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                        260.0f) &&
                  compared.getMatrixCell('a', 0, 2) == -20 &&
                  sameValue(globalValue(compared, MorphFX::ParameterId::MorphPosition), 0.8f) &&
                  sameValue(globalValue(compared, MorphFX::ParameterId::MorphCurve), 0.75f),
              "and the press after it returns to the edit, axis and all");

        check(compared.undo() &&
                  sameValue(parameterValue(compared, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                            120.0f),
              "a swap is an edit, so undo puts the pair it replaced back");
    }

    // The four stored pairs (3.4): each slot holds the pair and the axis a press put there, so
    // four ideas can be kept and heard in turn. A press on an empty slot stores, a press after
    // that recalls, and a right press stores over a slot that already holds a pair.
    {
        PluginProcessor storing;
        PluginEditor slotEditor(storing);
        auto* const area = slotEditor.findChildWithID("sequencerPageArea");
        auto* const caption = dynamic_cast<juce::Label*>(
            area != nullptr ? area->findChildWithID("snapshotsLabel") : nullptr);
        juce::TextButton* slots[PluginProcessor::kSnapshotCount]{};
        bool allThere = area != nullptr && caption != nullptr;
        for (int i = 0; i < PluginProcessor::kSnapshotCount; ++i)
        {
            const juce::String letter = juce::String::charToString(
                static_cast<juce::juce_wchar>('A' + i));
            slots[i] = dynamic_cast<juce::TextButton*>(
                area != nullptr ? area->findChildWithID("snapshot" + letter) : nullptr);
            allThere = allThere && slots[i] != nullptr;
        }

        if (allThere)
        {
            const juce::Rectangle<int> inner = area->getLocalBounds();
            bool laidOut = caption->getText() == "Snapshots" && caption->isVisible();
            for (int i = 0; i < PluginProcessor::kSnapshotCount; ++i)
            {
                laidOut = laidOut && slots[i]->isVisible() &&
                          inner.contains(slots[i]->getBounds()) &&
                          slots[i]->getWidth() >= 30 && slots[i]->getHeight() >= 18;
                for (int j = i + 1; j < PluginProcessor::kSnapshotCount; ++j)
                {
                    laidOut = laidOut &&
                              !slots[i]->getBounds().intersects(slots[j]->getBounds());
                }
            }
            std::printf("snapshots: A %dx%d at %d, B %dx%d at %d, C %dx%d at %d, D %dx%d at "
                        "%d%s\n",
                        slots[0]->getWidth(), slots[0]->getHeight(), slots[0]->getX(),
                        slots[1]->getWidth(), slots[1]->getHeight(), slots[1]->getX(),
                        slots[2]->getWidth(), slots[2]->getHeight(), slots[2]->getX(),
                        slots[3]->getWidth(), slots[3]->getHeight(), slots[3]->getX(),
                        laidOut ? "" : " MISMATCH");
            check(laidOut, "the sequencer page carries four labelled slots that do not touch");

            // Four pairs, each a different sound: the delay and the position name it, and the
            // second slot takes a routing cell, so a pair is not just its parameters.
            const float delays[] = {90.0f, 120.0f, 150.0f, 180.0f};
            const float places[] = {0.1f, 0.3f, 0.5f, 0.7f};
            bool lit = true;
            for (int i = 0; i < PluginProcessor::kSnapshotCount; ++i)
            {
                setSide(storing, MorphFX::ParameterId::DelayTimeAMs, 'a', delays[i]);
                setSide(storing, MorphFX::ParameterId::DelayTimeBMs, 'b', 400.0f - delays[i]);
                setGlobal(storing, MorphFX::ParameterId::MorphPosition, places[i]);
                storing.setMatrixCell('a', 0, 2, 10 * (i + 1));
                slots[i]->onClick();
                lit = lit && slots[i]->getToggleState() && storing.hasSnapshot(i);
            }
            check(lit, "the first press on an empty slot stores the pair and lights it");

            // Moved off every stored pair, so each press back has to return its own values
            // rather than whatever the last one left standing.
            setSide(storing, MorphFX::ParameterId::DelayTimeAMs, 'a', 300.0f);
            setGlobal(storing, MorphFX::ParameterId::MorphPosition, 0.9f);
            storing.setMatrixCell('a', 0, 2, -40);
            bool returns = true;
            for (int i = 0; i < PluginProcessor::kSnapshotCount; ++i)
            {
                slots[i]->onClick();
                returns =
                    returns &&
                    sameValue(parameterValue(storing, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                              delays[i]) &&
                    sameValue(globalValue(storing, MorphFX::ParameterId::MorphPosition),
                              places[i]) &&
                    storing.getMatrixCell('a', 0, 2) == 10 * (i + 1);
            }
            check(returns, "four stored pairs each return the sound they stored");

            // The pairs travel in the project's state (3.4): a state written before any store
            // carries no element of its own, so it empties the slots it is read into, and a
            // state with pairs in it brings all four back with the values, routing and axis
            // each slot holds.
            PluginProcessor beforeStore;
            juce::MemoryBlock emptyState;
            beforeStore.getStateInformation(emptyState);
            PluginProcessor holder;
            for (int i = 0; i < PluginProcessor::kSnapshotCount; ++i)
            {
                holder.storeSnapshot(i);
            }
            holder.setStateInformation(emptyState.getData(),
                                       static_cast<int>(emptyState.getSize()));
            bool cleared = true;
            for (int i = 0; i < PluginProcessor::kSnapshotCount; ++i)
            {
                cleared = cleared && !holder.hasSnapshot(i);
            }
            check(cleared, "a project with no stored pair writes no snapshot element");

            juce::MemoryBlock pairState;
            storing.getStateInformation(pairState);
            PluginProcessor reopened;
            reopened.setStateInformation(pairState.getData(),
                                         static_cast<int>(pairState.getSize()));
            bool kept = true;
            for (int i = 0; i < PluginProcessor::kSnapshotCount; ++i)
            {
                kept = kept && reopened.hasSnapshot(i);
                reopened.recallSnapshot(i);
                kept = kept &&
                       sameValue(parameterValue(reopened,
                                                MorphFX::ParameterId::DelayTimeAMs, 'a'),
                                 delays[i]) &&
                       sameValue(globalValue(reopened, MorphFX::ParameterId::MorphPosition),
                                 places[i]) &&
                       reopened.getMatrixCell('a', 0, 2) == 10 * (i + 1);
            }
            std::printf("snapshot state: %d bytes with four pairs, %d bytes with none\n",
                        static_cast<int>(pairState.getSize()),
                        static_cast<int>(emptyState.getSize()));
            check(kept, "a saved project brings all four stored pairs back");

            // The recall that just played D is an edit of its own, so the pair it replaced can
            // be put back without another press.
            check(storing.undo() &&
                      sameValue(
                          parameterValue(storing, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                          150.0f) &&
                      sameValue(globalValue(storing, MorphFX::ParameterId::MorphPosition),
                                0.5f),
                  "a recall is an edit, so undo puts the pair it replaced back");

            // A right press is the store, as it is for a learned CC, so a pair that moved can
            // be kept in the slot it was in without emptying it first.
            setSide(storing, MorphFX::ParameterId::DelayTimeAMs, 'a', 240.0f);
            const juce::Point<float> centre = slots[0]->getLocalBounds().toFloat().getCentre();
            const juce::MouseEvent rightPress(
                juce::Desktop::getInstance().getMainMouseSource(), centre,
                juce::ModifierKeys::rightButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, slots[0],
                slots[0], juce::Time::getCurrentTime(), centre, juce::Time::getCurrentTime(), 1,
                false);
            slotEditor.pressListenerForCheck().mouseDown(rightPress);
            bool stored = false;
            setSide(storing, MorphFX::ParameterId::DelayTimeAMs, 'a', 60.0f);
            slots[0]->onClick();
            stored = sameValue(parameterValue(storing, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                               240.0f);
            check(stored,
                  "a right press stores the live pair over the slot, and the press recalls it");
        }
        else
        {
            check(false, "the sequencer page carries four labelled slots that do not touch");
        }

        // An empty slot answers nothing, so a press before any store leaves the pair alone.
        PluginProcessor untouched;
        setSide(untouched, MorphFX::ParameterId::DelayTimeAMs, 'a', 60.0f);
        check(!untouched.hasSnapshot(2) && !untouched.recallSnapshot(2) &&
                  sameValue(parameterValue(untouched, MorphFX::ParameterId::DelayTimeAMs, 'a'),
                            60.0f),
              "an empty slot holds nothing and a press on it changes nothing");
    }

    // 18.1: the Live performance page. Every control fits the page, each reaches the host
    // parameter or pair target it names, the four assignable knobs bind and persist with the
    // project, and the contrast run below pins its words on the fifth surface.
    {
        auto liveProcessor = std::make_unique<PluginProcessor>();
        auto liveEditor = std::make_unique<PluginEditor>(*liveProcessor);
        PluginEditor& editor = *liveEditor;
        PluginProcessor& processor = *liveProcessor;
        const auto pump = [] {
            juce::MessageManager::getInstance()->runDispatchLoopUntil(250);
        };
        const auto rawValue = [&processor](const juce::String& id) {
            const auto* const value =
                processor.getValueTreeState().getRawParameterValue(id);
            return value != nullptr ? value->load() : -1.0f;
        };
        const auto parameterNamed = [&processor](const juce::String& id) {
            return processor.getValueTreeState().getParameter(id);
        };
        const auto parameterText = [&parameterNamed](const juce::String& id) {
            const auto* const parameter = parameterNamed(id);
            return parameter != nullptr ? parameter->getName(48) : juce::String();
        };
        struct LiveDirtyWatcher final : juce::AudioProcessorListener
        {
            void audioProcessorParameterChanged(juce::AudioProcessor*, int, float) override {}
            void audioProcessorChanged(juce::AudioProcessor*,
                                       const ChangeDetails& details) override
            {
                if (details.nonParameterStateChanged)
                {
                    ++changes;
                }
            }
            int changes = 0;
        };
        const auto rightPressOn = [&editor](juce::Component* target) {
            if (target == nullptr)
            {
                return false;
            }
            const juce::Point<float> centre = target->getLocalBounds().toFloat().getCentre();
            const juce::MouseEvent rightPress(
                juce::Desktop::getInstance().getMainMouseSource(), centre,
                juce::ModifierKeys::rightButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, target,
                target, juce::Time::getCurrentTime(), centre, juce::Time::getCurrentTime(), 1,
                false);
            editor.pressListenerForCheck().mouseDown(rightPress);
            return true;
        };
        const auto targetIndex = [](juce::ComboBox& box, const juce::String& text) {
            for (int i = 0; i < box.getNumItems(); ++i)
            {
                if (box.getItemText(i) == text)
                {
                    return i;
                }
            }
            return -1;
        };
        const auto orangePixels = [&editor](juce::Rectangle<int> area) {
            juce::Image image(juce::Image::ARGB, editor.getWidth(), editor.getHeight(), true,
                              juce::SoftwareImageType());
            juce::Graphics g(image);
            editor.paintEntireComponent(g, true);
            int count = 0;
            for (int y = area.getY(); y < area.getBottom(); ++y)
            {
                for (int x = area.getX(); x < area.getRight(); ++x)
                {
                    if (!image.getBounds().contains(x, y))
                    {
                        continue;
                    }
                    const juce::Colour colour = image.getPixelAt(x, y);
                    if (colour.getRed() > 200 && colour.getGreen() > 150 &&
                        colour.getBlue() < 120)
                    {
                        ++count;
                    }
                }
            }
            return count;
        };

        auto* const liveButton =
            dynamic_cast<juce::Button*>(editor.findChildWithID("livePage"));
        check(liveButton != nullptr && liveButton->getButtonText() == "Live",
              "the page selector has a Live button");
        if (liveButton != nullptr)
        {
            liveButton->setToggleState(true, juce::sendNotification);
        }
        auto* const liveArea = editor.findChildWithID("livePageArea");
        const auto findLive = [liveArea](const juce::String& id) -> juce::Component* {
            return liveArea != nullptr ? liveArea->findChildWithID(id) : nullptr;
        };
        check(liveArea != nullptr && liveArea->isVisible(),
              "the Live button shows the Live page");

        // The page selector still fits each word after the narrower five-button row.
        const char* const selectorIds[] = {"classicPage", "matrixPage", "modernPage",
                                           "sequencerPage", "livePage"};
        bool selectorWordsFit = true;
        float leastSelectorRoom = 1000.0f;
        for (const char* id : selectorIds)
        {
            auto* const button =
                dynamic_cast<juce::TextButton*>(editor.findChildWithID(id));
            if (button == nullptr)
            {
                selectorWordsFit = false;
                continue;
            }
            const float needed = juce::GlyphArrangement::getStringWidth(
                button->getLookAndFeel().getTextButtonFont(*button, button->getHeight()),
                button->getButtonText());
            const float room = static_cast<float>(button->getWidth()) - needed;
            leastSelectorRoom = std::min(leastSelectorRoom, room);
            selectorWordsFit = selectorWordsFit && room >= 4.0f;
        }
        std::printf("live selector: least room %.1f px%s\n",
                    static_cast<double>(leastSelectorRoom),
                    selectorWordsFit ? "" : " MISMATCH");
        check(selectorWordsFit, "all five page buttons hold their words at the narrower width");

        // Every direct child of the page is inside it and clear of every other direct child.
        std::vector<juce::Component*> liveControls;
        bool liveInside = liveArea != nullptr;
        if (liveArea != nullptr)
        {
            const juce::Rectangle<int> inner = liveArea->getLocalBounds();
            for (juce::Component* const child : liveArea->getChildren())
            {
                if (child == nullptr)
                {
                    continue;
                }
                liveControls.push_back(child);
                liveInside = liveInside && !child->getBounds().isEmpty() &&
                             inner.contains(child->getBounds());
            }
        }
        bool liveClear = true;
        for (std::size_t i = 0; i < liveControls.size(); ++i)
        {
            for (std::size_t j = i + 1; j < liveControls.size(); ++j)
            {
                liveClear = liveClear &&
                            !liveControls[i]->getBounds().intersects(
                                liveControls[j]->getBounds());
            }
        }
        std::printf("live page: %d direct controls, inside=%d clear=%d\n",
                    static_cast<int>(liveControls.size()), liveInside ? 1 : 0,
                    liveClear ? 1 : 0);
        check(liveInside, "every Live page control fits inside the page");
        check(liveClear && liveControls.size() == 31,
              "the Live page lays out all 31 controls without overlap");

        // Large Position: the same host parameter as the morph row's dial, in a larger dial.
        auto* const livePosition = dynamic_cast<juce::Slider*>(findLive("livePosition"));
        auto* const topPosition = dynamic_cast<juce::Slider*>(editor.findChildWithID(
            PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition)));
        const bool largePosition = livePosition != nullptr && livePosition->getWidth() >= 160 &&
                                   livePosition->getHeight() >= 150 &&
                                   topPosition != nullptr &&
                                   livePosition->getHeight() >= topPosition->getHeight() + 64;
        std::printf("live position: %dx%d against the top dial's %dx%d%s\n",
                    livePosition != nullptr ? livePosition->getWidth() : 0,
                    livePosition != nullptr ? livePosition->getHeight() : 0,
                    topPosition != nullptr ? topPosition->getWidth() : 0,
                    topPosition != nullptr ? topPosition->getHeight() : 0,
                    largePosition ? "" : " MISMATCH");
        check(largePosition, "the Live Position dial is large and larger than the top dial");
        if (livePosition != nullptr)
        {
            livePosition->setValue(0.7, juce::sendNotificationSync);
            pump();
            const bool writes = std::abs(rawValue(PluginProcessor::parameterId(
                                                       MorphFX::ParameterId::MorphPosition)) -
                                         0.7f) < 1.0e-3f;
            setGlobal(processor, MorphFX::ParameterId::MorphPosition, 0.25f);
            pump();
            const bool follows = std::abs(livePosition->getValue() - 0.25) < 1.0e-3;
            check(writes && follows,
                  "the Live Position dial writes Morph Position and follows it back");
            setGlobal(processor, MorphFX::ParameterId::MorphPosition, 0.5f);
            pump();
        }
        else
        {
            check(false, "the Live Position dial writes Morph Position and follows it back");
        }

        // Freeze and Mute: each Live switch reaches its own end's host parameter and leaves the
        // other end alone. The switch latches through the attachment as the top-row switch does.
        struct LiveSwitch
        {
            const char* id;
            MorphFX::ParameterId parameter;
        };
        const std::pair<LiveSwitch, LiveSwitch> livePairs[] = {
            {{"liveFreezeA", MorphFX::ParameterId::FreezeA},
             {"liveFreezeB", MorphFX::ParameterId::FreezeB}},
            {{"liveMuteA", MorphFX::ParameterId::MuteA},
             {"liveMuteB", MorphFX::ParameterId::MuteB}}};
        bool switchesReach = true;
        bool switchesIsolated = true;
        for (const auto& pair : livePairs)
        {
            auto* const first = dynamic_cast<juce::Button*>(findLive(pair.first.id));
            auto* const second = dynamic_cast<juce::Button*>(findLive(pair.second.id));
            if (first == nullptr || second == nullptr)
            {
                switchesReach = false;
                switchesIsolated = false;
                continue;
            }
            first->setToggleState(true, juce::sendNotification);
            pump();
            switchesReach = switchesReach &&
                            rawValue(PluginProcessor::parameterId(pair.first.parameter)) >=
                                0.5f &&
                            rawValue(PluginProcessor::parameterId(pair.second.parameter)) < 0.5f;
            switchesIsolated = switchesIsolated && first->getToggleState();
            first->setToggleState(false, juce::sendNotification);
            pump();
            switchesReach = switchesReach &&
                            rawValue(PluginProcessor::parameterId(pair.first.parameter)) < 0.5f;
            second->setToggleState(true, juce::sendNotification);
            pump();
            switchesReach = switchesReach &&
                            rawValue(PluginProcessor::parameterId(pair.second.parameter)) >=
                                0.5f &&
                            rawValue(PluginProcessor::parameterId(pair.first.parameter)) < 0.5f;
            second->setToggleState(false, juce::sendNotification);
            pump();
            switchesReach = switchesReach &&
                            rawValue(PluginProcessor::parameterId(pair.second.parameter)) < 0.5f;
        }
        check(switchesReach && switchesIsolated,
              "each Live Freeze and Mute switch reaches its own end alone");

        // Snapshots: the Live page's four slots store and recall the same pairs as the
        // Sequencer page's, light both pages, and take a right press to store over.
        juce::TextButton* liveSlots[PluginProcessor::kSnapshotCount]{};
        juce::TextButton* seqSlots[PluginProcessor::kSnapshotCount]{};
        auto* const seqArea = editor.findChildWithID("sequencerPageArea");
        bool liveSlotsThere = true;
        for (int i = 0; i < PluginProcessor::kSnapshotCount; ++i)
        {
            const juce::String letter = juce::String::charToString(
                static_cast<juce::juce_wchar>('A' + i));
            liveSlots[i] = dynamic_cast<juce::TextButton*>(
                findLive("liveSnapshot" + letter));
            seqSlots[i] = dynamic_cast<juce::TextButton*>(
                seqArea != nullptr ? seqArea->findChildWithID("snapshot" + letter) : nullptr);
            liveSlotsThere = liveSlotsThere && liveSlots[i] != nullptr &&
                             seqSlots[i] != nullptr;
        }
        check(liveSlotsThere, "the Live page carries four snapshot buttons matching the Seq page");
        if (liveSlotsThere)
        {
            const float delays[] = {80.0f, 110.0f, 140.0f, 170.0f};
            const float places[] = {0.1f, 0.25f, 0.4f, 0.65f};
            bool stored = true;
            for (int i = 0; i < PluginProcessor::kSnapshotCount; ++i)
            {
                setSide(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', delays[i]);
                setGlobal(processor, MorphFX::ParameterId::MorphPosition, places[i]);
                liveSlots[i]->onClick();
                stored = stored && liveSlots[i]->getToggleState() &&
                         seqSlots[i]->getToggleState() && processor.hasSnapshot(i);
            }
            std::printf("live snapshots: stored and mirrored=%d\n", stored ? 1 : 0);
            check(stored, "the Live snapshots store and light the same slots as the Seq page");
            setSide(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', 300.0f);
            setGlobal(processor, MorphFX::ParameterId::MorphPosition, 0.9f);
            bool recalled = true;
            for (int i = 0; i < PluginProcessor::kSnapshotCount; ++i)
            {
                liveSlots[i]->onClick();
                recalled =
                    recalled &&
                    sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs,
                                             'a'),
                              delays[i]) &&
                    sameValue(globalValue(processor, MorphFX::ParameterId::MorphPosition),
                              places[i]);
            }
            check(recalled, "each Live snapshot recalls the pair it stored");

            setSide(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', 235.0f);
            rightPressOn(liveSlots[0]);
            setSide(processor, MorphFX::ParameterId::DelayTimeAMs, 'a', 65.0f);
            liveSlots[0]->onClick();
            check(sameValue(parameterValue(processor, MorphFX::ParameterId::DelayTimeAMs,
                                           'a'),
                            235.0f),
                  "a right press stores over a Live snapshot");
        }

        // Four assignable knobs: None by default, then each bound to a different kind of host
        // parameter. Moving the dial writes the target; the target's host write moves the dial.
        struct KnobTarget
        {
            int slot;
            juce::String id;
        };
        const KnobTarget knobTargets[] = {
            {0, PluginProcessor::programParameterId(MorphFX::ParameterId::Mix, 'a')},
            {1, PluginProcessor::parameterId(MorphFX::ParameterId::WetTilt)},
            {2, PluginProcessor::programParameterId(MorphFX::ParameterId::FilterCutoffHz, 'a')},
            {3, PluginProcessor::parameterId(MorphFX::ParameterId::ReverseB)}};
        juce::ComboBox* knobCombos[PluginProcessor::kLiveKnobCount]{};
        juce::Slider* knobSliders[PluginProcessor::kLiveKnobCount]{};
        juce::Label* knobLabels[PluginProcessor::kLiveKnobCount]{};
        bool knobsPresent = true;
        bool defaultNone = true;
        for (int i = 0; i < PluginProcessor::kLiveKnobCount; ++i)
        {
            const juce::String number = juce::String(i + 1);
            knobCombos[i] = dynamic_cast<juce::ComboBox*>(
                findLive("liveKnob" + number + "Target"));
            knobSliders[i] = dynamic_cast<juce::Slider*>(
                findLive("liveKnob" + number));
            knobLabels[i] = dynamic_cast<juce::Label*>(
                findLive("liveKnob" + number + "Label"));
            const bool present = knobCombos[i] != nullptr && knobSliders[i] != nullptr &&
                                 knobLabels[i] != nullptr;
            knobsPresent = knobsPresent && present;
            if (present)
            {
                defaultNone = defaultNone && knobCombos[i]->getSelectedItemIndex() == 0 &&
                              knobCombos[i]->getText() == "None" &&
                              !knobSliders[i]->isEnabled() &&
                              knobLabels[i]->getText() == "None";
            }
        }
        check(knobsPresent, "the Live page has four assignable target lists and dials");
        check(defaultNone, "all four assignable knobs start on None and disabled");

        // The full curated contract: None plus 11 pair targets and 31 targets for each end.
        constexpr int kLiveTargetItems = 1 + 11 + 2 * (19 + 12);
        bool targetListsComplete = knobsPresent;
        for (int i = 0; i < PluginProcessor::kLiveKnobCount && knobsPresent; ++i)
        {
            juce::ComboBox& target = *knobCombos[i];
            std::map<juce::String, int> names;
            for (int item = 0; item < target.getNumItems(); ++item)
            {
                ++names[target.getItemText(item)];
            }
            const auto has = [&target](const juce::String& text) {
                for (int item = 0; item < target.getNumItems(); ++item)
                {
                    if (target.getItemText(item) == text)
                    {
                        return true;
                    }
                }
                return false;
            };
            targetListsComplete =
                targetListsComplete && target.getNumItems() == kLiveTargetItems &&
                static_cast<int>(names.size()) == kLiveTargetItems &&
                target.getItemText(0) == "None" && has("A: Damping A") &&
                has("A: Tap Head") && has("B: Pitch Level") && has("A: Mix") &&
                has("Wet Tilt");
        }
        check(targetListsComplete,
              "each Live knob list offers None and all 73 curated targets");

        bool knobBindings = knobsPresent;
        bool knobWrites = knobsPresent;
        bool knobFollows = knobsPresent;
        for (const auto& slotTarget : knobTargets)
        {
            if (!knobsPresent)
            {
                break;
            }
            juce::ComboBox& target = *knobCombos[slotTarget.slot];
            juce::Slider& dial = *knobSliders[slotTarget.slot];
            juce::Label& label = *knobLabels[slotTarget.slot];
            auto* const parameter = parameterNamed(slotTarget.id);
            const juce::String name = parameterText(slotTarget.id);
            const int item = targetIndex(target, name);
            if (parameter == nullptr || item < 0)
            {
                knobBindings = false;
                knobWrites = false;
                knobFollows = false;
                continue;
            }
            target.setSelectedItemIndex(item, juce::sendNotificationSync);
            pump();
            const auto range = parameter->getNormalisableRange();
            knobBindings = knobBindings && dial.isEnabled() &&
                            dial.getWantsKeyboardFocus() && label.getText() == name &&
                            processor.liveKnobTarget(slotTarget.slot) == slotTarget.id &&
                            std::abs(dial.getMinimum() - static_cast<double>(range.start)) <
                                1.0e-3 &&
                            std::abs(dial.getMaximum() - static_cast<double>(range.end)) <
                                1.0e-3;
            const float desired = static_cast<float>(
                range.start + 0.6 * (range.end - range.start));
            dial.setValue(desired, juce::sendNotificationSync);
            pump();
            const float written = rawValue(slotTarget.id);
            knobWrites = knobWrites &&
                         std::abs(written - desired) <=
                             std::max(1.0e-3f, std::abs(desired) * 1.0e-4f);
            const float moved = static_cast<float>(
                range.start + 0.35 * (range.end - range.start));
            parameter->setValueNotifyingHost(parameter->convertTo0to1(moved));
            pump();
            knobFollows = knobFollows &&
                          std::abs(static_cast<float>(dial.getValue()) - moved) <=
                              std::max(1.0e-3f, std::abs(moved) * 1.0e-4f);
        }
        check(knobBindings, "each assignable knob binds the chosen host parameter");
        check(knobWrites, "each assignable knob writes the host parameter it drives");
        check(knobFollows, "each assignable knob follows a host write to its parameter");

        // Reassigning a knob replaces its old binding rather than driving both parameters.
        if (knobsPresent)
        {
            auto* const mixBParameter = parameterNamed(
                PluginProcessor::programParameterId(MorphFX::ParameterId::Mix, 'b'));
            const juce::String mixBName = parameterText(
                PluginProcessor::programParameterId(MorphFX::ParameterId::Mix, 'b'));
            const int item = targetIndex(*knobCombos[0], mixBName);
            const float mixABefore = rawValue(PluginProcessor::programParameterId(
                MorphFX::ParameterId::Mix, 'a'));
            knobCombos[0]->setSelectedItemIndex(item, juce::sendNotificationSync);
            pump();
            knobSliders[0]->setValue(0.8, juce::sendNotificationSync);
            pump();
            check(mixBParameter != nullptr && item >= 0 &&
                      std::abs(rawValue(PluginProcessor::programParameterId(
                                   MorphFX::ParameterId::Mix, 'b')) -
                               0.8f) < 1.0e-3f &&
                      sameValue(rawValue(PluginProcessor::programParameterId(
                                    MorphFX::ParameterId::Mix, 'a')),
                                mixABefore) &&
                      processor.liveKnobTarget(0) ==
                          PluginProcessor::programParameterId(MorphFX::ParameterId::Mix, 'b'),
                  "reassigning a knob drops its old target and drives the new one");

            // A right press on the assigned knob teaches its current target, and the ring is
            // drawn on the Live knob itself rather than on a hidden parameter control.
            const juce::String mixBId = PluginProcessor::programParameterId(
                MorphFX::ParameterId::Mix, 'b');
            const bool knobArmed =
                rightPressOn(knobSliders[0]) && processor.learnTarget() == mixBId;
            const int knobRing = orangePixels(
                editor.getLocalArea(knobSliders[0], knobSliders[0]->getLocalBounds())
                    .expanded(3));
            std::printf("live CC learn: knob target %s, ring %d px\n",
                        processor.learnTarget().toRawUTF8(), knobRing);
            check(knobArmed && knobRing > 100,
                  "a right press on an assigned Live knob arms its target and rings the knob");
        }
        if (livePosition != nullptr)
        {
            const juce::String positionId = PluginProcessor::parameterId(
                MorphFX::ParameterId::MorphPosition);
            const bool positionArmed =
                rightPressOn(livePosition) && processor.learnTarget() == positionId;
            const int positionRing = orangePixels(
                editor.getLocalArea(livePosition, livePosition->getLocalBounds()).expanded(3));
            check(positionArmed && positionRing > 100,
                  "a right press on Live Position arms Morph Position and rings the Live dial");
        }

        // The assignments travel in the project state, not in a preset: a reopened project
        // brings back every target and binds a fresh editor to it.
        juce::MemoryBlock liveState;
        processor.getStateInformation(liveState);
        PluginProcessor reopened;
        reopened.setStateInformation(liveState.getData(),
                                     static_cast<int>(liveState.getSize()));
        bool targetsKept = true;
        for (const auto& slotTarget : knobTargets)
        {
            const juce::String expected =
                slotTarget.slot == 0
                    ? PluginProcessor::programParameterId(MorphFX::ParameterId::Mix, 'b')
                    : slotTarget.id;
            targetsKept = targetsKept &&
                          reopened.liveKnobTarget(slotTarget.slot) == expected;
        }
        auto reopenedEditor = std::make_unique<PluginEditor>(reopened);
        if (auto* const reopenedButton =
                dynamic_cast<juce::Button*>(reopenedEditor->findChildWithID("livePage")))
        {
            reopenedButton->setToggleState(true, juce::sendNotification);
        }
        auto* const reopenedArea = reopenedEditor->findChildWithID("livePageArea");
        bool reopenedBound = targetsKept && reopenedArea != nullptr;
        for (int i = 0; i < PluginProcessor::kLiveKnobCount; ++i)
        {
            const juce::String number = juce::String(i + 1);
            auto* const combo = dynamic_cast<juce::ComboBox*>(
                reopenedArea != nullptr ? reopenedArea->findChildWithID(
                                              "liveKnob" + number + "Target")
                                        : nullptr);
            auto* const dial = dynamic_cast<juce::Slider*>(
                reopenedArea != nullptr
                    ? reopenedArea->findChildWithID("liveKnob" + number)
                    : nullptr);
            const juce::String expected =
                i == 0 ? PluginProcessor::programParameterId(MorphFX::ParameterId::Mix, 'b')
                       : knobTargets[i].id;
            reopenedBound = reopenedBound && combo != nullptr && dial != nullptr &&
                            combo->isEnabled() && dial->isEnabled() &&
                            combo->getText() == parameterText(expected);
        }
        std::printf("live knob state: %d bytes, reopened bound=%d\n",
                    static_cast<int>(liveState.getSize()), reopenedBound ? 1 : 0);
        check(reopenedBound, "a saved project brings back and rebinds the four knob targets");

        // A target change or snapshot store changes project state outside the parameters, so
        // the host has to hear about it; an unchanged target or an uncurated id does not.
        PluginProcessor dirty;
        LiveDirtyWatcher watcher;
        dirty.addListener(&watcher);
        const juce::String mixA = PluginProcessor::programParameterId(
            MorphFX::ParameterId::Mix, 'a');
        dirty.setLiveKnobTarget(0, mixA);
        const int afterAssign = watcher.changes;
        dirty.setLiveKnobTarget(0, mixA);
        const bool noRepeat = watcher.changes == afterAssign;
        dirty.setLiveKnobTarget(0, {});
        const bool afterClear = watcher.changes == afterAssign + 1;
        dirty.storeSnapshot(0);
        const bool afterSnapshot = watcher.changes == afterAssign + 2;
        dirty.setLiveKnobTarget(1, PluginProcessor::programParameterId(
                                      MorphFX::ParameterId::FilterType, 'a'));
        const bool rejectsUncurated = dirty.liveKnobTarget(1).isEmpty() &&
                                      watcher.changes == afterAssign + 2;
        dirty.removeListener(&watcher);
        std::printf("live dirty: assign %d, same=%d, clear=%d, snapshot=%d, curated=%d\n",
                    afterAssign, noRepeat ? 1 : 0, afterClear ? 1 : 0,
                    afterSnapshot ? 1 : 0, rejectsUncurated ? 1 : 0);
        check(afterAssign == 1 && noRepeat && afterClear && afterSnapshot &&
                  rejectsUncurated,
              "a Live knob assignment or snapshot store tells the host its state changed");

        // A project saved with every knob on None carries no assignments, so loading it into an
        // open window returns all four to None and disables them on the next poll.
        PluginProcessor fresh;
        juce::MemoryBlock noneState;
        fresh.getStateInformation(noneState);
        processor.setStateInformation(noneState.getData(),
                                      static_cast<int>(noneState.getSize()));
        pump();
        bool cleared = true;
        for (int i = 0; i < PluginProcessor::kLiveKnobCount; ++i)
        {
            const juce::String number = juce::String(i + 1);
            cleared = cleared && processor.liveKnobTarget(i).isEmpty();
            if (knobsPresent)
            {
                cleared = cleared && knobCombos[i]->getSelectedItemIndex() == 0 &&
                          knobCombos[i]->getText() == "None" &&
                          !knobSliders[i]->isEnabled() &&
                          knobLabels[i]->getText() == "None";
            }
        }
        check(cleared, "a project with no assignments clears all four Live knobs to None");
    }

    // The strip's pieces (5.3's arrows and name, 5.4's Undo and A/B) are placed by arithmetic,
    // so a window that lost width would let them overlap or leave the name at nothing. A fresh
    // instance, because an editor on the main one would start with that pair's history.
    {
        PluginProcessor fresh;
        const auto editor = std::make_unique<PluginEditor>(fresh);
        auto* const undo =
            dynamic_cast<juce::TextButton*>(editor->findChildWithID("undoEdit"));
        auto* const compare =
            dynamic_cast<juce::TextButton*>(editor->findChildWithID("comparePair"));
        auto* const name =
            dynamic_cast<juce::TextButton*>(editor->findChildWithID("presetName"));
        auto* const previous =
            dynamic_cast<juce::TextButton*>(editor->findChildWithID("presetPrevious"));
        auto* const next =
            dynamic_cast<juce::TextButton*>(editor->findChildWithID("presetNext"));

        juce::Component* const pieces[] = {undo, previous, name, next, compare};
        bool laidOut = undo != nullptr && compare != nullptr && name != nullptr &&
                       previous != nullptr && next != nullptr;
        bool inside = laidOut;
        bool touching = false;
        for (std::size_t i = 0; i < 5; ++i)
        {
            inside = inside && pieces[i]->getWidth() > 20 &&
                     editor->getLocalBounds().contains(pieces[i]->getBounds());
            for (std::size_t j = i + 1; j < 5; ++j)
            {
                touching = touching ||
                           pieces[i]->getBounds().intersects(pieces[j]->getBounds());
            }
        }
        std::printf("preset strip: name %d px, undo %d px, compare %d px\n",
                    name != nullptr ? name->getWidth() : 0,
                    undo != nullptr ? undo->getWidth() : 0,
                    compare != nullptr ? compare->getWidth() : 0);
        check(laidOut && inside && !touching,
              "the arrows, the name, Undo and A/B share the strip without touching");
        check(undo != nullptr && !undo->isEnabled(),
              "Undo starts with nothing to put back");

        // The A/B light is the slot and not a press (5.4): a swap keeps it lit because a pair
        // is still stored, and a project load clears the slot and the light together.
        if (compare != nullptr)
        {
            check(!compare->getToggleState(), "A/B starts dark with no pair stored");
            compare->onClick();
            check(compare->getToggleState(), "the first press stores a pair and lights A/B");
            compare->onClick();
            check(compare->getToggleState(),
                  "a swap keeps the light lit, because a pair is still stored");

            juce::MemoryBlock savedState;
            fresh.getStateInformation(savedState);
            fresh.setStateInformation(savedState.getData(),
                                      static_cast<int>(savedState.getSize()));
            juce::MessageManager& messages = *juce::MessageManager::getInstance();
            for (int attempt = 0; attempt < 100 && compare->getToggleState(); ++attempt)
            {
                messages.runDispatchLoopUntil(10);
            }
            check(!compare->getToggleState() && !fresh.hasComparePair(),
                  "a project load clears the slot, and the light goes with it");
        }
    }

    // 6.1's morph lane: the strip under the morph row draws the axis the pair moves along. Its
    // three values are parameters, so the check writes the tree a host automates rather than a
    // press, and the lane's own reading is what says it followed - the marker stands where
    // Position does, and the shape at a fraction of the axis is what the curve gives there.
    {
        PluginProcessor drifting;
        const auto editor = std::make_unique<PluginEditor>(drifting);
        auto* const lane =
            dynamic_cast<PluginEditor::MorphLane*>(editor->findChildWithID("morphLane"));
        auto* const position = editor->findChildWithID(
            PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition));
        auto* const heading = editor->findChildWithID("panelHeadingA");
        check(lane != nullptr, "the window has a morph lane");
        if (lane != nullptr)
        {
            check(lane->getWidth() > 400 && lane->getHeight() >= 16 &&
                      position != nullptr && heading != nullptr &&
                      lane->getY() >= position->getBottom() &&
                      lane->getBottom() <= heading->getY(),
                  "the lane fills the strip between the morph row and the panels");

            // The lane is redrawn on the editor's 10 Hz timer, so a reading is taken after a
            // few ticks. Waiting for the value itself would not do: a lane still showing the
            // last write can satisfy the very condition the new one is meant to make, and one
            // of these lines passed that way before the ticks were used - with the family
            // ignored it read a curve of 0 left over from the line above and looked right.
            juce::MessageManager& messages = *juce::MessageManager::getInstance();
            const auto settle = [&messages] {
                for (int tick = 0; tick < 40; ++tick)
                {
                    messages.runDispatchLoopUntil(10);
                }
            };

            setGlobal(drifting, MorphFX::ParameterId::MorphPosition, 0.3f);
            setGlobal(drifting, MorphFX::ParameterId::MorphCurve, 0.5f);
            settle();
            check(sameValue(lane->markerFraction(), 0.3f),
                  "the lane's marker stands where Position does");

            // The curve's ends bend the same axis opposite ways, and a half is the straight
            // line the drawing puts under it.
            check(sameValue(lane->shapedAt(0.5f), 0.5f),
                  "a curve of a half draws the straight line");
            setGlobal(drifting, MorphFX::ParameterId::MorphCurve, 1.0f);
            settle();
            check(lane->shapedAt(0.5f) > 0.9f, "a curve at 1 crosses the middle near B");
            setGlobal(drifting, MorphFX::ParameterId::MorphCurve, 0.0f);
            settle();
            check(lane->shapedAt(0.5f) < 0.1f, "and a curve at 0 keeps the middle near A");

            // The family is the third value: the same half is a straight line in Power and an S
            // in Smooth, which is the one thing the chooser changes on its own.
            setGlobal(drifting, MorphFX::ParameterId::MorphCurve, 0.5f);
            setGlobal(drifting, MorphFX::ParameterId::MorphCurveType, 1.0f);
            settle();
            check(lane->shapedAt(0.25f) < 0.2f, "Smooth bends the halfway curve into an S");

            // Those are the lane's readings; nothing yet said the strip draws them. So the same
            // paint is drawn offscreen - a lane of the class, at a size with room to read a
            // pixel row - and the pixels are measured: a paint that ignored Position would put
            // the marker in a fixed column, and one that ignored the curve would draw the
            // straight line the curve bends.
            PluginEditor::MorphLane drawn;
            drawn.setSize(800, 120);
            drawn.setValues(0.3f, 1.0f, 0.0f);
            // A software image: the default one is a Direct2D bitmap on Windows, which asks
            // for a device this check has no use for, and is not what a pixel read should
            // depend on.
            juce::Image canvas(juce::Image::ARGB, drawn.getWidth(), drawn.getHeight(), true,
                               juce::SoftwareImageType());
            {
                juce::Graphics g(canvas);
                drawn.paint(g);
            }

            // The curve is the only blue in the strip - the marker is white, and the straight
            // line, the letters and the bed are grey - so its columns are the axis the drawing
            // spans, and its row in a column is the height the strip shows there.
            const auto isCurve = [](juce::Colour at) {
                return at.getBlue() > 120 && at.getBlue() > at.getRed() + 40;
            };
            int axisLeft = -1;
            int axisRight = -1;
            for (int x = 0; x < canvas.getWidth(); ++x)
            {
                for (int y = 0; y < canvas.getHeight(); ++y)
                {
                    if (isCurve(canvas.getPixelAt(x, y)))
                    {
                        axisLeft = axisLeft < 0 ? x : axisLeft;
                        axisRight = x;
                        break;
                    }
                }
            }
            check(axisLeft >= 0 && axisRight > axisLeft,
                  "the strip draws the curve along its axis");

            const auto curveRow = [&canvas, &isCurve](int x) {
                float weight = 0.0f;
                float sum = 0.0f;
                for (int y = 0; y < canvas.getHeight(); ++y)
                {
                    const juce::Colour at = canvas.getPixelAt(x, y);
                    if (isCurve(at))
                    {
                        const auto w = static_cast<float>(at.getBlue() - at.getRed());
                        weight += w;
                        sum += w * (static_cast<float>(y) + 0.5f);
                    }
                }
                return weight > 0.0f ? sum / weight : -1.0f;
            };

            // Where a fraction of the axis falls, between the ends the drawing puts the curve's
            // own ends at.
            const auto columnAt = [axisLeft, axisRight](float fraction) {
                return static_cast<float>(axisLeft) +
                       fraction * static_cast<float>(axisRight - axisLeft);
            };

            if (axisLeft >= 0 && axisRight > axisLeft)
            {
                // The marker: the white column it was drawn in, against where 0.3 of the axis
                // falls.
                float whiteSum = 0.0f;
                float whiteCount = 0.0f;
                for (int x = axisLeft; x <= axisRight; ++x)
                {
                    for (int y = 0; y < canvas.getHeight(); ++y)
                    {
                        const juce::Colour at = canvas.getPixelAt(x, y);
                        if (at.getRed() > 200 && at.getGreen() > 200 && at.getBlue() > 200)
                        {
                            whiteSum += static_cast<float>(x) + 0.5f;
                            whiteCount += 1.0f;
                        }
                    }
                }
                const float markerColumn = whiteCount > 0.0f ? whiteSum / whiteCount : -1.0f;
                check(std::abs(markerColumn - columnAt(0.3f)) < 2.0f,
                      "the drawn marker stands where Position does");

                // The curve's height a quarter along, as a shaped amount: read against the rows
                // its own ends draw at, 0 at the bottom and 1 at the top. A curve of 1 draws a
                // straight line at 0.25 where the shape gives 0.68, so a paint that ignored the
                // curve stands a long way from the shape; a pixel row is 1/116 of the axis.
                const auto quarterColumn = static_cast<int>(std::lround(columnAt(0.25f)));
                const float rowAtZero = curveRow(axisLeft);
                const float rowAtOne = curveRow(axisRight);
                const float rowAtQuarter = curveRow(quarterColumn);
                const float drawnQuarter = (rowAtZero - rowAtQuarter) / (rowAtZero - rowAtOne);
                check(rowAtQuarter > 0.0f &&
                          std::abs(drawnQuarter - drawn.shapedAt(0.25f)) < 0.05f,
                      "the drawn curve is the shape a quarter along");
            }
        }
    }

    // The beds belong to the Classic page (6.2): a page that draws no surface of its own must
    // not leave the two panels behind it, and the sequencer page shares their space. The probe
    // is a point inside panel A below every page's content, and the reference is a point below
    // the bed in the same image, so neither the bed's colour nor the window's is written here:
    // a bed drawn behind the page makes the two points differ, and a bed that stopped being
    // drawn at all makes them equal on the Classic page instead. A software image for the
    // reason the lane's offscreen paint gives (6.1).
    {
        // Both on the heap, as the editor blocks above do: this frame is already close to the
        // 1 MB a console app gets, and a processor on it overflowed the stack before the
        // check printed anything.
        const auto paged = std::make_unique<PluginProcessor>();
        const auto editor = std::make_unique<PluginEditor>(*paged);
        auto* const sequencer =
            dynamic_cast<juce::TextButton*>(editor->findChildWithID("sequencerPage"));
        check(sequencer != nullptr, "the window offers the sequencer page");

        const auto shot = [&editor] {
            juce::Image image(juce::Image::ARGB, editor->getWidth(), editor->getHeight(), true,
                              juce::SoftwareImageType());
            juce::Graphics g(image);
            editor->paintEntireComponent(g, true);
            return image;
        };
        constexpr int inPanelX = 10;
        constexpr int inPanelY = 400;
        constexpr int belowBedX = 20;
        constexpr int belowBedY = 730;

        const juce::Image classic = shot();
        check(classic.getPixelAt(inPanelX, inPanelY) !=
                  classic.getPixelAt(belowBedX, belowBedY),
              "the Classic page paints its bed where the pages are read");

        if (sequencer != nullptr)
        {
            sequencer->setToggleState(true, juce::sendNotification);
            const juce::Image page = shot();
            check(page.getPixelAt(inPanelX, inPanelY) == page.getPixelAt(belowBedX, belowBedY),
                  "the sequencer page leaves no panel bed behind it");
        }
    }

    // Two presets become the pair (3.3): each file lands as the sound it plays, so a file saved
    // at B contributes B's end, and the pair's own axis stays with the session. The middle of
    // the loaded pair then plays what a hand-built pair of the same two sounds plays, which is
    // the blend the feature promises.
    {
        constexpr int kBlock = 256;
        constexpr int kBlocks = 60;

        // A pair document at `position` whose A end is `delayA` and whose B end is
        // `delayB`: which of the two it plays is the position's to say, so a document
        // saved at B tests the rule that a file becomes the sound it plays, not its A end.
        const auto presetAt = [](float position, float delayA, float delayB) {
            auto source = std::make_unique<PluginProcessor>();
            source->prepareToPlay(44100.0, kBlock);
            for (const char side : {'a', 'b'})
            {
                setSide(*source, MorphFX::ParameterId::FeedbackA, side, 0.0f);
                setSide(*source, MorphFX::ParameterId::FeedbackB, side, 0.0f);
                setSide(*source, MorphFX::ParameterId::Mix, side, 0.6f);
                setSide(*source, MorphFX::ParameterId::ModFxLevel, side, 0.9f);
                setSide(*source, MorphFX::ParameterId::EchoFxLevel, side, 0.9f);
            }
            setSide(*source, MorphFX::ParameterId::DelayTimeAMs, 'a', delayA);
            setSide(*source, MorphFX::ParameterId::DelayTimeBMs, 'a', delayA);
            setSide(*source, MorphFX::ParameterId::DelayTimeAMs, 'b', delayB);
            setSide(*source, MorphFX::ParameterId::DelayTimeBMs, 'b', delayB);
            setGlobal(*source, MorphFX::ParameterId::MorphPosition, position);
            return source->presetAsJson();
        };

        const juce::String firstPreset = presetAt(1.0f, 100.0f, 240.0f);
        const juce::String secondPreset = presetAt(0.0f, 480.0f, 900.0f);

        auto loaded = std::make_unique<PluginProcessor>();
        loaded->prepareToPlay(44100.0, kBlock);
        setGlobal(*loaded, MorphFX::ParameterId::MorphPosition, 0.25f);
        juce::String error;
        check(loaded->applyPresetPair(firstPreset, secondPreset, error),
              "two preset documents become the pair");
        check(std::abs(parameterValue(*loaded, MorphFX::ParameterId::DelayTimeAMs, 'a') -
                       240.0f) < 0.05f &&
                  std::abs(parameterValue(*loaded, MorphFX::ParameterId::DelayTimeAMs, 'b') -
                           480.0f) < 0.05f,
              "each file lands as the sound it plays, not as its A end");
        check(std::abs(globalValue(*loaded, MorphFX::ParameterId::MorphPosition) - 0.25f) <
                  1.0e-6f,
              "a two-file load leaves the pair's own axis alone");
        check(loaded->getRegisterForSide('a') == -1 && loaded->getRegisterForSide('b') == -1,
              "a two-file pair is not a register pairing");

        // A refused second file writes neither end: the first document is valid on its own, and
        // a load that half wrote it would be the case this check exists for.
        auto refused = std::make_unique<PluginProcessor>();
        refused->prepareToPlay(44100.0, kBlock);
        setSide(*refused, MorphFX::ParameterId::DelayTimeAMs, 'a', 111.0f);
        setSide(*refused, MorphFX::ParameterId::DelayTimeAMs, 'b', 222.0f);
        const juce::String broken = secondPreset.replace(
            MorphFX::PresetSchema::kDocumentName, "another-tool-preset");
        juce::String reason;
        check(!refused->applyPresetPair(firstPreset, broken, reason) &&
                  reason.startsWith("End B: "),
              "a refused second file names the end and writes nothing");
        check(std::abs(parameterValue(*refused, MorphFX::ParameterId::DelayTimeAMs, 'a') -
                       111.0f) < 0.05f &&
                  std::abs(parameterValue(*refused, MorphFX::ParameterId::DelayTimeAMs, 'b') -
                           222.0f) < 0.05f,
              "the refusal leaves both ends where they were");

        // The project's state, saved before any block has played: a reopened instance then
        // starts where this one does, so the two first renders can be compared sample for
        // sample rather than a settled engine against a fresh one.
        juce::MemoryBlock savedState;
        loaded->getStateInformation(savedState);

        // The reference pair, built a different way: one end imported at a time. A loaded pair
        // that agrees with it sample for sample is the pair the documents describe.
        const auto oneEnd = [](float delay) {
            auto source = std::make_unique<PluginProcessor>();
            source->prepareToPlay(44100.0, kBlock);
            setSide(*source, MorphFX::ParameterId::FeedbackA, 'a', 0.0f);
            setSide(*source, MorphFX::ParameterId::FeedbackB, 'a', 0.0f);
            setSide(*source, MorphFX::ParameterId::Mix, 'a', 0.6f);
            setSide(*source, MorphFX::ParameterId::ModFxLevel, 'a', 0.9f);
            setSide(*source, MorphFX::ParameterId::EchoFxLevel, 'a', 0.9f);
            setSide(*source, MorphFX::ParameterId::DelayTimeAMs, 'a', delay);
            setSide(*source, MorphFX::ParameterId::DelayTimeBMs, 'a', delay);
            return source->endAsJson('a');
        };

        // A one-end document is that end already, so it takes the same path with no axis to
        // shape: the second file lands on B as it stands.
        auto single = std::make_unique<PluginProcessor>();
        single->prepareToPlay(44100.0, kBlock);
        juce::String singleReason;
        check(single->applyPresetPair(firstPreset, oneEnd(360.0f), singleReason) &&
                  std::abs(parameterValue(*single, MorphFX::ParameterId::DelayTimeAMs, 'b') -
                           360.0f) < 0.05f,
              "a one-end document becomes its end as it stands");

        auto reference = std::make_unique<PluginProcessor>();
        reference->prepareToPlay(44100.0, kBlock);
        juce::String why;
        check(reference->applyPresetJson(oneEnd(240.0f), why, 'a') &&
                  reference->applyPresetJson(oneEnd(480.0f), why, 'b'),
              "the same two sounds are built by importing one end at a time");

        const auto blend = renderEnd(*loaded, 0.5f, kBlock, kBlocks);
        const auto expected = renderEnd(*reference, 0.5f, kBlock, kBlocks);
        const auto atA = renderEnd(*reference, 0.0f, kBlock, kBlocks);
        const auto atB = renderEnd(*reference, 1.0f, kBlock, kBlocks);
        const float atBlend = largestDifference(blend, expected);
        const float fromA = largestDifference(expected, atA);
        const float fromB = largestDifference(expected, atB);
        std::printf("two-file pair: the middle agrees with a hand-set pair by %.9f, differs "
                    "from A by %.3f and B by %.3f\n",
                    static_cast<double>(atBlend), static_cast<double>(fromA),
                    static_cast<double>(fromB));
        check(atBlend < 1.0e-5f,
              "the loaded pair's middle plays what a hand-set pair of the same sounds plays");
        check(fromA > 0.05f && fromB > 0.05f, "the middle is neither end");

        // Saving and reloading the project (3.3): the pair is the parameters and the program
        // data beside them, so a reopened instance must hold the same two ends and play the
        // same middle. The state was taken before this instance's first block, and the
        // reopened one is fresh, so the two renders are the same first render.
        auto reopened = std::make_unique<PluginProcessor>();
        reopened->prepareToPlay(44100.0, kBlock);
        reopened->setStateInformation(savedState.getData(),
                                      static_cast<int>(savedState.getSize()));
        check(std::abs(parameterValue(*reopened, MorphFX::ParameterId::DelayTimeAMs, 'a') -
                       240.0f) < 0.05f &&
                  std::abs(parameterValue(*reopened, MorphFX::ParameterId::DelayTimeAMs, 'b') -
                           480.0f) < 0.05f,
              "a reopened project keeps both ends the two files set");
        const auto reopenedBlend = renderEnd(*reopened, 0.5f, kBlock, kBlocks);
        const float afterReload = largestDifference(blend, reopenedBlend);
        std::printf("two-file pair saved and reopened: the middle agrees by %.9f\n",
                    static_cast<double>(afterReload));
        check(afterReload < 1.0e-5f, "a saved and reopened project plays the same middle");
        check(!reopened->pairIsFromFiles(),
              "a project carries the pair, not the two files that built it");

        // The comparison's own sensitivity: the same reopened state with one end's wet taken
        // out is a different middle, so the line above measures the pair and not only that two
        // renders of one machine agree.
        auto moved = std::make_unique<PluginProcessor>();
        moved->prepareToPlay(44100.0, kBlock);
        moved->setStateInformation(savedState.getData(),
                                   static_cast<int>(savedState.getSize()));
        setSide(*moved, MorphFX::ParameterId::Mix, 'a', 0.0f);
        const auto movedBlend = renderEnd(*moved, 0.5f, kBlock, kBlocks);
        const float movedBy = largestDifference(blend, movedBlend);
        std::printf("one end's wet removed after the reopen: the middle differs by %.3f\n",
                    static_cast<double>(movedBy));
        check(movedBy > 0.05f,
              "one end's wet removed after the reopen does not play the same middle");
    }

    // The tail the meter draws (5.3): its length is the time the echoes take to fall 60 dB, so
    // it follows each line's delay and feedback and the longer line is the one it shows.
    {
        auto p = std::make_unique<PluginProcessor>();
        p->prepareToPlay(44100.0, 256);
        auto editor = std::make_unique<PluginEditor>(*p);

        const auto drawn = [&](float delayMs, float feedback) {
            for (const char side : {'a', 'b'})
            {
                setSide(*p, MorphFX::ParameterId::DelayTimeAMs, side, delayMs);
                setSide(*p, MorphFX::ParameterId::DelayTimeBMs, side, delayMs);
                setSide(*p, MorphFX::ParameterId::FeedbackA, side, feedback);
                setSide(*p, MorphFX::ParameterId::FeedbackB, side, feedback);
            }
            editor->refreshTail();
            return std::make_pair(
                editor->tailSeconds(),
                juce::roundToInt(editor->tailFraction() *
                                 static_cast<float>(editor->tailBar().getWidth())));
        };

        {
            auto* const meter = editor->findChildWithID("outputMeter");
            check(meter != nullptr, "the window has no meter to draw the tail on");

            const auto half = drawn(120.0f, 0.5f);
            const auto longDelay = drawn(240.0f, 0.5f);
            const auto loudReturn = drawn(120.0f, 0.9f);
            const auto oneEcho = drawn(120.0f, 0.0f);
            std::printf("tail: 120 ms at 0.50 draws %.2f s (%d px), 240 ms draws %.2f s "
                        "(%d px), 0.90 draws %.2f s (%d px), 0.00 draws %.2f s (%d px)\n",
                        static_cast<double>(half.first), half.second,
                        static_cast<double>(longDelay.first), longDelay.second,
                        static_cast<double>(loudReturn.first), loudReturn.second,
                        static_cast<double>(oneEcho.first), oneEcho.second);

            check(std::abs(half.first - 1.20f) < 0.02f && half.second > 2 &&
                      longDelay.first > half.first * 1.9f &&
                      longDelay.second > half.second &&
                      loudReturn.first > half.first * 5.0f &&
                      loudReturn.second > longDelay.second,
                  "the drawn tail follows the delay and the feedback");
            check(std::abs(oneEcho.first - 0.12f) < 0.01f && oneEcho.second > 0,
                  "a line with no feedback draws its single echo");

            // The bar is the strip under the two channels, inside the meter and wide enough to
            // show a difference: a bar of a few pixels could not follow anything.
            const juce::Rectangle<int> tail = editor->tailBar();
            const juce::Rectangle<int> meterArea =
                meter != nullptr ? meter->getBounds() : juce::Rectangle<int>();
            check(tail.getWidth() >= 80 && tail.getHeight() >= 4 &&
                      tail.getBottom() <= meterArea.getBottom() &&
                      tail.getY() >= meterArea.getY() && meterArea.getHeight() <= 24,
                  "the tail sits under the channels in the meter's own strip");
        }
    }

    // The window's way in to a two-file pair (3.3): one button, two files, and a program list
    // that says what plays. The button's place is measured, because the preset row was full
    // before it and a squeezed name would be the first thing to give.
    {
        const juce::File folder = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                      .getChildFile("MorphFXProgramCheckPair");
        folder.deleteRecursively();
        folder.createDirectory();

        const auto writePreset = [&folder](const juce::String& name, float delay) {
            auto source = std::make_unique<PluginProcessor>();
            source->prepareToPlay(44100.0, 256);
            setSide(*source, MorphFX::ParameterId::DelayTimeAMs, 'a', delay);
            setSide(*source, MorphFX::ParameterId::DelayTimeBMs, 'a', delay);
            const juce::File file = folder.getChildFile(name);
            juce::String why;
            return source->savePresetToFile(file, why) ? file : juce::File();
        };
        const juce::File aFile = writePreset("pair-a-check.mfxp", 171.0f);
        const juce::File bFile = writePreset("pair-b-check.mfxp", 389.0f);

        auto p = std::make_unique<PluginProcessor>();
        p->prepareToPlay(44100.0, 256);
        auto editor = std::make_unique<PluginEditor>(*p);

        auto* const button =
            dynamic_cast<juce::TextButton*>(editor->findChildWithID("twoFilesPreset"));
        auto* const name = dynamic_cast<juce::Button*>(editor->findChildWithID("presetName"));
        auto* const next = dynamic_cast<juce::Button*>(editor->findChildWithID("presetNext"));
        auto* const undo = dynamic_cast<juce::Button*>(editor->findChildWithID("undoEdit"));
        check(button != nullptr && button->isVisible() && button->isEnabled(),
              "the window offers a two-file pair load");
        if (button != nullptr && name != nullptr && next != nullptr && undo != nullptr)
        {
            const juce::Rectangle<int> bounds = button->getBounds();
            const juce::Font font =
                button->getLookAndFeel().getTextButtonFont(*button, bounds.getHeight());
            const float textWidth = juce::GlyphArrangement::getStringWidth(
                font, button->getButtonText());
            std::printf("two-file button: %d px, \"%s\" needs %.1f, name %d px\n",
                        bounds.getWidth(), button->getButtonText().toRawUTF8(),
                        static_cast<double>(textWidth), name->getWidth());
            check(bounds.getX() >= next->getRight() && undo->getX() >= bounds.getRight() &&
                      bounds.getHeight() == undo->getHeight() && bounds.getY() >= 0 &&
                      bounds.getBottom() <= 768,
                  "the two-file button sits between the browser and Undo in the row");
            check(bounds.getWidth() >= static_cast<int>(textWidth) + 8,
                  "the two-file button is wide enough for its words");
            check(name->getWidth() >= 300,
                  "the preset name keeps its width beside one more button");
        }

        if (aFile != juce::File() && bFile != juce::File())
        {
            editor->loadPresetPairFiles(aFile, bFile);
            check(std::abs(parameterValue(*p, MorphFX::ParameterId::DelayTimeAMs, 'a') -
                           171.0f) < 0.05f &&
                      std::abs(parameterValue(*p, MorphFX::ParameterId::DelayTimeAMs, 'b') -
                               389.0f) < 0.05f,
                  "the window's two-file load writes both ends");

            auto* const box =
                dynamic_cast<juce::ComboBox*>(editor->findChildWithID("programChoice"));
            check(box != nullptr && box->getNumItems() == p->getNumPrograms() + 1 &&
                      box->getText() == "Two files" &&
                      box->getSelectedItemIndex() == p->getNumPrograms(),
                  "the program list adds one row and names the two-file pair");

            // A program row puts the list back: the extra row is about the pair, not a mode.
            p->setCurrentProgram(1);
            juce::MessageManager::getInstance()->runDispatchLoopUntil(300);
            check(box != nullptr && box->getNumItems() == p->getNumPrograms() &&
                      box->getText() == p->getProgramName(1),
                  "a program row replaces the two-file row");

            // Undo after a two-file load (5.4): the snapshot the load pushed holds the pair
            // that played before it, and that is a program row. The list must name the row
            // again, not keep saying "Two files" over a program pair.
            editor->loadPresetPairFiles(aFile, bFile);
            check(box != nullptr && box->getText() == "Two files",
                  "the two-file row is back before the undo");
            p->undo();
            juce::MessageManager::getInstance()->runDispatchLoopUntil(300);
            check(box != nullptr && box->getNumItems() == p->getNumPrograms() &&
                      box->getText() == p->getProgramName(1),
                  "undo after a two-file load puts the program row back");

            // A compare swap (5.4) can bring a program pair back while the two-file row is
            // showing: the slot was stored before the load, so the pair and the row both have
            // to change place.
            p->setCurrentProgram(0);
            p->comparePair();
            editor->loadPresetPairFiles(aFile, bFile);
            check(box != nullptr && box->getText() == "Two files",
                  "the two-file row is back before the swap");
            p->comparePair();
            juce::MessageManager::getInstance()->runDispatchLoopUntil(300);
            check(box != nullptr && box->getNumItems() == p->getNumPrograms() &&
                      box->getText() == p->getProgramName(0),
                  "a compare swap back to a program pair puts the program row back");

            // A scramble (4.3) draws a new patch: it is not the two files either.
            editor->loadPresetPairFiles(aFile, bFile);
            check(box != nullptr && box->getText() == "Two files",
                  "the two-file row is back before the scramble");
            p->scramble(1);
            juce::MessageManager::getInstance()->runDispatchLoopUntil(300);
            check(box != nullptr && box->getNumItems() == p->getNumPrograms() &&
                      box->getText() != "Two files",
                  "a scramble takes the two-file row away");
        }

        // The row at the widths a 200% display or a host's smaller frame leaves: the editor
        // is 620 px wide at 100%, and what changes is the width it is given. At 260 px the
        // standing buttons and 4 px gaps would push the next arrow over the previous one, so
        // the row has to close its gaps and narrow its buttons to the words they draw.
        auto* const prevButton =
            dynamic_cast<juce::Button*>(editor->findChildWithID("presetPrevious"));
        auto* const compareButton =
            dynamic_cast<juce::Button*>(editor->findChildWithID("comparePair"));
        if (button != nullptr && undo != nullptr && name != nullptr && next != nullptr &&
            prevButton != nullptr && compareButton != nullptr)
        {
            const auto words = [](juce::Button& b) {
                auto* const text = dynamic_cast<juce::TextButton*>(&b);
                if (text == nullptr)
                {
                    return 0.0f;
                }
                const juce::Font font = b.getLookAndFeel().getTextButtonFont(*text,
                                                                           b.getHeight());
                return juce::GlyphArrangement::getStringWidth(font, b.getButtonText());
            };

            for (const int width : {512, 260})
            {
                editor->setSize(width, 768);
                const auto inside = [width](const juce::Button& b) {
                    return b.getX() >= 0 && b.getRight() <= width;
                };
                std::printf("preset row at %d px: name %d px, \"Two files\" %d px\n", width,
                            name->getWidth(), button->getWidth());
                check(inside(*prevButton) && inside(*name) && inside(*next) &&
                          inside(*button) && inside(*undo) && inside(*compareButton) &&
                          prevButton->getRight() <= name->getX() &&
                          name->getRight() <= next->getX() &&
                          next->getRight() <= button->getX() &&
                          button->getRight() <= undo->getX() &&
                          undo->getRight() <= compareButton->getX(),
                      "the preset row fits the window at a narrower width");
                check(button->getWidth() >= static_cast<int>(words(*button)) + 8 &&
                          undo->getWidth() >= static_cast<int>(words(*undo)) + 8 &&
                          compareButton->getWidth() >=
                              static_cast<int>(words(*compareButton)) + 8,
                      "the narrow row's buttons are wide enough for their words");
            }

            editor->setSize(620, 768);
        }

        folder.deleteRecursively();
    }

    std::printf("program box: %d rows, \"Init\" -> \"Slapback\" -> \"Init\", A delay %.2f / "
                "%.2f / %.2f ms\n",
                programCount, static_cast<double>(kInitDelayMs),
                static_cast<double>(kSlapbackDelayMs), static_cast<double>(kInitDelayMs));
    // MIDI learn (4.1): a right press waits for a CC, the CC that arrives teaches the control,
    // and that CC then moves it through the block path a host drives. The write lands on the
    // message thread, so the check pumps the loop.
    {
        // The processor is large, and this check already holds two: the map's own home is the
        // heap, as every other instance in this file is.
        const std::unique_ptr<PluginProcessor> learning = std::make_unique<PluginProcessor>();
        learning->prepareToPlay(48000.0, 256);
        const juce::String aDelay =
            PluginProcessor::programParameterId(MorphFX::ParameterId::DelayTimeAMs, 'a');
        const juce::String bDelay =
            PluginProcessor::programParameterId(MorphFX::ParameterId::DelayTimeBMs, 'b');
        check(learning->acceptsMidi(), "the plugin listens to the host's MIDI input");

        const auto dial = [learning = learning.get()](const juce::String& id) {
            return learning->getValueTreeState().getRawParameterValue(id)->load();
        };
        const auto sendCc = [learning = learning.get()](int cc, int value) {
            juce::AudioBuffer<float> block(2, 256);
            block.clear();
            juce::MidiBuffer midi;
            midi.addEvent(juce::MidiMessage::controllerEvent(1, cc, value), 0);
            learning->processBlock(block, midi);
            juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
        };

        learning->armLearn(aDelay);
        check(learning->learnTarget() == aDelay, "a right press waits for the next CC");
        const float beforeLearn = dial(aDelay);
        sendCc(21, 127);
        check(learning->parameterForCc(21) == aDelay && learning->learnedCcs() == 1,
              "the first CC after a press is the one that teaches the control");
        // The teaching message only names the CC; the next one is the first that moves it.
        sendCc(21, 127);
        check(dial(aDelay) > beforeLearn + 1.0f, "the CC moves the parameter it was taught");

        const float stranger = dial(bDelay);
        sendCc(22, 127);
        check(dial(bDelay) == stranger, "a CC nobody taught moves nothing");

        juce::MemoryBlock mapState;
        learning->getStateInformation(mapState);
        const std::unique_ptr<PluginProcessor> restored = std::make_unique<PluginProcessor>();
        restored->setStateInformation(mapState.getData(),
                                      static_cast<int>(mapState.getSize()));
        check(restored->parameterForCc(21) == aDelay,
              "the taught CC survives save and reopen");

        const float learned = dial(aDelay);
        learning->clearCcFor(aDelay);
        sendCc(21, 0);
        check(learning->ccForParameter(aDelay) == -1 && dial(aDelay) == learned,
              "a second press takes the CC away");
    }

    // The LFO's rate as a division (4.3): one cycle per division at the tempo in force, so a
    // tempo change carries the modulation along the way it carries the echoes.
    {
        MorphFX::CoreEngine synced;
        if (synced.create(48000, 256, 1))
        {
            // The rate settles over the Hz control's ramp, so the block renders enough for the
            // smoother to arrive before it is read.
            const auto settle = [](MorphFX::CoreEngine& engine) {
                std::vector<float> silence(256, 0.0f);
                for (int chunk = 0; chunk < 40; ++chunk)
                {
                    engine.process(silence.data(), silence.data(), 128);
                }
                return engine.lfoRateHz();
            };
            const auto rateAt = [&settle](float division, float bpm, float hz) {
                MorphFX::CoreEngine engine;
                if (!engine.create(48000, 256, 1))
                {
                    return -1.0f;
                }
                engine.setParameter(MorphFX::ParameterId::DelayTimeAMs, 200.0f);
                engine.setParameter(MorphFX::ParameterId::LfoDivision, division);
                engine.setParameter(MorphFX::ParameterId::TapTempoBpm, bpm);
                engine.setParameter(MorphFX::ParameterId::LfoFrequencyHz, hz);
                return settle(engine);
            };

            const float quarterAt120 = rateAt(3.0f, 120.0f, 0.5f);
            const float quarterAt90 = rateAt(3.0f, 90.0f, 0.5f);
            const float eighthAt120 = rateAt(2.0f, 120.0f, 0.5f);
            const float rateChoice = rateAt(0.0f, 120.0f, 7.0f);
            std::printf("lfo division: 1/4 at 120 %.4f Hz, at 90 %.4f Hz, 1/8 at 120 %.4f Hz, "
                        "Rate %.4f Hz\n",
                        static_cast<double>(quarterAt120), static_cast<double>(quarterAt90),
                        static_cast<double>(eighthAt120), static_cast<double>(rateChoice));
            check(std::abs(quarterAt120 - 2.0f) < 1.0e-4f,
                  "a quarter note at 120 bpm runs the LFO at 2 Hz");
            check(std::abs(quarterAt90 - 1.5f) < 1.0e-4f,
                  "a tempo change moves a synced LFO: 1/4 at 90 bpm is 1.5 Hz");
            check(std::abs(eighthAt120 - 4.0f) < 1.0e-4f,
                  "the division names the cycle: 1/8 at 120 bpm is 4 Hz");
            check(std::abs(rateChoice - 7.0f) < 0.05f,
                  "Rate leaves the LFO's own Hz control in charge");

            // The audio: a matrix cell routes the LFO into the wet level, so the output's own
            // level rises once per cycle. Two seconds at 1/4 and 120 bpm hold four cycles, and
            // two bars at the same tempo hold one, so the count is the rate a room would hear.
            const auto cyclesIn = [](float division, float bpm) {
                MorphFX::CoreEngine engine;
                if (!engine.create(48000, 128, 1))
                {
                    return -1;
                }
                engine.setParameter(MorphFX::ParameterId::Mix, 1.0f);
                engine.setParameter(MorphFX::ParameterId::ModFxLevel, 0.5f);
                engine.setParameter(MorphFX::ParameterId::DelayTimeAMs, 100.0f);
                engine.setParameter(MorphFX::ParameterId::FeedbackA, 0.0f);
                engine.setParameter(MorphFX::ParameterId::CrossFeedback, 0.0f);
                engine.setParameter(MorphFX::ParameterId::FilterCutoffHz, 20000.0f);
                engine.setParameter(MorphFX::ParameterId::LfoDivision, division);
                engine.setParameter(MorphFX::ParameterId::TapTempoBpm, bpm);
                engine.setMatrixCell(
                    static_cast<std::uint32_t>(MorphFX::MatrixSource::Lfo1),
                    static_cast<std::uint32_t>(MorphFX::EnvelopeDestination::ModFxLevel), 100);

                constexpr int kFrames = 48000 * 3;
                std::vector<float> in(static_cast<std::size_t>(kFrames), 0.0f);
                std::vector<float> out(static_cast<std::size_t>(kFrames), 0.0f);
                for (int i = 0; i < kFrames; ++i)
                {
                    in[static_cast<std::size_t>(i)] =
                        std::sin(6.28318530718f * 441.0f * static_cast<float>(i) / 48000.0f);
                }
                engine.process(in.data(), out.data(), kFrames);

                // One envelope, a 20 ms one-pole, and one rising crossing per cycle, counted
                // over the last two seconds: the first second lets the level settle.
                float envelope = 0.0f;
                int cycles = 0;
                bool low = true;
                for (int i = 48000; i < kFrames; ++i)
                {
                    envelope +=
                        0.001f * (std::abs(out[static_cast<std::size_t>(i)]) - envelope);
                    if (low && envelope > 0.5f)
                    {
                        low = false;
                        ++cycles;
                    }
                    else if (!low && envelope < 0.2f)
                    {
                        low = true;
                    }
                }
                return cycles;
            };
            const int quarterCycles = cyclesIn(3.0f, 120.0f);
            const int barsCycles = cyclesIn(6.0f, 120.0f);
            std::printf("lfo division audio: 1/4 at 120 %d rises in 2 s, 2 bars %d rises\n",
                        quarterCycles, barsCycles);
            check(quarterCycles >= 3 && quarterCycles <= 5 && barsCycles >= 1 &&
                      barsCycles <= 2 && quarterCycles >= 2 * barsCycles,
                  "a synced LFO moves the sound at the division's rate");
        }
    }

    // The box's own words (4.3): a host's value column and a typed value name the choice.
    {
        check(juce::String(PluginProcessor::parameterText(MorphFX::ParameterId::LfoDivision,
                                                          3.0f)) == "1/4" &&
                  PluginProcessor::parameterValueFromText(MorphFX::ParameterId::LfoDivision,
                                                         "1 bar") == 5.0f &&
                  PluginProcessor::parameterValueFromText(MorphFX::ParameterId::LfoDivision,
                                                         "Rate") == 0.0f,
              "the division box names its choices and takes them back");

        const std::unique_ptr<PluginProcessor> carried = std::make_unique<PluginProcessor>();
        carried->prepareToPlay(48000.0, 256);
        const juce::String divisionId =
            PluginProcessor::parameterId(MorphFX::ParameterId::LfoDivision);
        if (auto* const parameter = carried->getValueTreeState().getParameter(divisionId))
        {
            parameter->setValueNotifyingHost(parameter->convertTo0to1(3.0f));
        }
        juce::MemoryBlock divisionState;
        carried->getStateInformation(divisionState);
        const std::unique_ptr<PluginProcessor> reopened = std::make_unique<PluginProcessor>();
        reopened->setStateInformation(divisionState.getData(),
                                      static_cast<int>(divisionState.getSize()));
        const auto* const readBack =
            reopened->getValueTreeState().getRawParameterValue(divisionId);
        check(readBack != nullptr && std::abs(readBack->load() - 3.0f) < 1.0e-4f,
              "the division survives save and reopen");
    }

    // A program change from the host's input selects its row (4.2). A row is written into
    // parameters, so the block records the number and the message thread selects it.
    {
        const std::unique_ptr<PluginProcessor> changing = std::make_unique<PluginProcessor>();
        changing->prepareToPlay(48000.0, 256);
        const juce::String aDelay =
            PluginProcessor::programParameterId(MorphFX::ParameterId::DelayTimeAMs, 'a');
        const auto* const dial = changing->getValueTreeState().getRawParameterValue(aDelay);
        const auto sendChange = [changing = changing.get()](int program) {
            juce::AudioBuffer<float> block(2, 256);
            block.clear();
            juce::MidiBuffer midi;
            midi.addEvent(juce::MidiMessage::programChange(1, program), 0);
            changing->processBlock(block, midi);
            juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
        };

        changing->setCurrentProgram(2);
        const float rowTwo = dial->load();
        changing->setCurrentProgram(0);
        const float rowZero = dial->load();
        sendChange(2);
        check(changing->getCurrentProgram() == 2 && std::abs(dial->load() - rowTwo) < 1.0e-3f &&
                  std::abs(rowTwo - rowZero) > 0.01f,
              "a program change selects the row it names");
        sendChange(100);
        check(changing->getCurrentProgram() == 2,
              "a program change past the last row selects nothing");
    }

    std::printf("RESULT %s\n", failures == 0 ? "progbox=ok" : "progbox=FAILED");
    return failures == 0 ? 0 : 1;
}
