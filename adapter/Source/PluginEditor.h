#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>
#include <vector>

#include "PluginProcessor.h"

/// @brief A button whose normal click ignores a right press.
///
/// JUCE's Button treats a right press as a click, so a right press that opens the
/// browser's mark or arms a CC would also load the preset or store a snapshot. A popup
/// press belongs to the editor's press listener; this button takes no state from it.
class PopupSafeButton : public juce::TextButton
{
public:
    PopupSafeButton() = default;
    explicit PopupSafeButton(const juce::String& text) : juce::TextButton(text) {}

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            return;
        }
        juce::TextButton::mouseDown(event);
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            return;
        }
        juce::TextButton::mouseUp(event);
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            return;
        }
        juce::TextButton::mouseDrag(event);
    }
};

/// @brief A toggle button whose normal click ignores a right press.
class PopupSafeToggleButton : public juce::ToggleButton
{
public:
    PopupSafeToggleButton() = default;
    explicit PopupSafeToggleButton(const juce::String& text) : juce::ToggleButton(text) {}

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            return;
        }
        juce::ToggleButton::mouseDown(event);
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            return;
        }
        juce::ToggleButton::mouseUp(event);
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            return;
        }
        juce::ToggleButton::mouseDrag(event);
    }
};

/// @brief A slider whose right press is left to the editor's press listener.
///
/// A right press must not drag the value. A rotary's edit is opened on the first
/// movement of a drag rather than on the press, so a plain click pushes no undo step;
/// a key that changes the value opens one first, as a drag does.
class PopupSafeSlider : public juce::Slider
{
public:
    PopupSafeSlider() = default;

    // juce::Slider::onDragStart opens the undo step for a drag or a key change.
    /// Called when a press pushed an undo step but released at the value it started on.
    std::function<void()> onUndoUnused;

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            return;
        }
        const bool rotary = getSliderStyle() == RotaryHorizontalVerticalDrag ||
                            getSliderStyle() == RotaryVerticalDrag ||
                            getSliderStyle() == RotaryHorizontalDrag;
        if (rotary)
        {
            m_pendingDragUndo = onDragStart;
            onDragStart = {};
        }
        else
        {
            m_valueAtPress = getValue();
            m_undoPushedOnPress = static_cast<bool>(onDragStart);
        }
        juce::Slider::mouseDown(event);
        if (rotary)
        {
            onDragStart = m_pendingDragUndo;
            m_undoDeferred = true;
        }
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            return;
        }
        if (m_undoDeferred && event.mouseWasDraggedSinceMouseDown())
        {
            m_undoDeferred = false;
            if (onDragStart)
            {
                onDragStart();
            }
        }
        juce::Slider::mouseDrag(event);
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            return;
        }
        m_undoDeferred = false;
        const bool unusedUndo = m_undoPushedOnPress && getValue() == m_valueAtPress;
        m_undoPushedOnPress = false;
        juce::Slider::mouseUp(event);
        if (unusedUndo && onUndoUnused)
        {
            onUndoUnused();
        }
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        const bool plain = !key.getModifiers().isAnyModifierKeyDown();
        const bool up = key.isKeyCode(juce::KeyPress::rightKey) ||
                        key.isKeyCode(juce::KeyPress::upKey);
        const bool down = key.isKeyCode(juce::KeyPress::leftKey) ||
                          key.isKeyCode(juce::KeyPress::downKey);
        if (plain && isEnabled() &&
            ((up && getValue() < getMaximum()) || (down && getValue() > getMinimum())) &&
            onDragStart)
        {
            onDragStart();
        }
        return juce::Slider::keyPressed(key);
    }

private:
    std::function<void()> m_pendingDragUndo;
    bool m_undoDeferred{};
    double m_valueAtPress{};
    bool m_undoPushedOnPress{};
};

/// @brief The program list: a single press opens its menu after the double-click window,
///        so a double press opens the rename over the box instead of leaving the menu up.
class ProgramChoiceBox final : public juce::ComboBox
{
public:
    void mouseDown(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            return;
        }
        if (event.getNumberOfClicks() > 1)
        {
            cancelPendingPopup();
        }
        // The menu opens on the release below, after the double-click window has passed.
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        juce::ignoreUnused(event);
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu() || event.getNumberOfClicks() > 1 || !isEnabled())
        {
            return;
        }
        const int serial = ++m_serial;
        const juce::Component::SafePointer<ProgramChoiceBox> safe(this);
        juce::Timer::callAfterDelay(250, [safe, serial] {
            if (safe != nullptr && serial == safe->m_serial && safe->isShowing())
            {
                safe->showPopup();
            }
        });
    }

    void cancelPendingPopup()
    {
        ++m_serial;
        hidePopup();
    }

private:
    int m_serial{};
};

/// @brief A switch a footswitch can hold (8.3).
///
/// A press closes the switch at once, so the hand that presses hears it. A release before
/// kHoldMs leaves the switch as the press left it - a tap latches, which is what a switch here
/// has always done. A longer press is a hold: the switch opens when the button is let go, and a
/// press the pointer leaves without lifting ends there too. The length comes from the mouse
/// events' own times, so a hold is the events' own figure and not a clock of the switch's.
class HoldSwitch final : public PopupSafeButton
{
public:
    /// A press at least this long is a hold rather than a tap.
    static constexpr int kHoldMs = 250;

    /// A switch is on or off, and it says so. The hold is the button's own gesture and not a
    /// click that toggles, so the switch is made toggleable by hand: that is what gives a
    /// screen reader a checkable switch, the checked state while the lamp is lit, and an On or
    /// Off value. A click still does not flip it, because clickTogglesState stays off.
    explicit HoldSwitch(const juce::String& text) : PopupSafeButton(text)
    {
        setToggleable(true);
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            return;
        }
        m_held = true;
        m_pressedAt = event.eventTime;
        m_pressedState = getToggleState();
        setToggleState(true, juce::sendNotificationSync);
        PopupSafeButton::mouseDown(event);
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            return;
        }
        if (m_held)
        {
            m_held = false;
            const bool longPress = event.eventTime - m_pressedAt >=
                                   juce::RelativeTime::milliseconds(kHoldMs);
            // A tap toggles the latch; a hold ends off, because the hand let go.
            setToggleState(longPress ? false : !m_pressedState, juce::sendNotificationSync);
        }
        PopupSafeButton::mouseUp(event);
    }

    void mouseExit(const juce::MouseEvent& event) override
    {
        if (m_held)
        {
            m_held = false;
            setToggleState(false, juce::sendNotificationSync);
        }
        PopupSafeButton::mouseExit(event);
    }

    /// Return and space are presses that lift at once (K2), so the switch latches as a click
    /// does.
    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key.isKeyCode(juce::KeyPress::returnKey) ||
            key.isKeyCode(juce::KeyPress::spaceKey))
        {
            setToggleState(!getToggleState(), juce::sendNotificationSync);
            return true;
        }
        return PopupSafeButton::keyPressed(key);
    }

private:
    juce::Time m_pressedAt;
    bool m_pressedState{};
    bool m_held{};
};

/// @brief A button that is on only while the pointer or a key holds it (14.1).
///
/// Tape Stop is a gesture rather than a latch: the press writes its parameter to 1, so the
/// wet slows while the hand holds the button, and the release writes 0, so the release spins
/// it back up. Losing the pointer ends the hold, as a footswitch being let go does. Return
/// and space hold it from the keyboard while either key is down, and the key's release ends
/// the hold. The light is bound to the parameter, so it cannot change without the write.
class MomentaryButton final : public PopupSafeButton
{
public:
    explicit MomentaryButton(const juce::String& text) : PopupSafeButton(text)
    {
        setToggleable(true);
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            return;
        }
        m_pointerHeld = true;
        updateHeld();
        PopupSafeButton::mouseDown(event);
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            return;
        }
        m_pointerHeld = false;
        updateHeld();
        PopupSafeButton::mouseUp(event);
    }

    void mouseExit(const juce::MouseEvent& event) override
    {
        m_pointerHeld = false;
        updateHeld();
        PopupSafeButton::mouseExit(event);
    }

    /// Return and space hold the gesture while the key is down (K5). The base button's click
    /// path is not used, so a key press cannot flash the button without writing the parameter.
    bool keyPressed(const juce::KeyPress& key) override
    {
        const juce::ModifierKeys modifiers = key.getModifiers();
        if (modifiers.isCtrlDown() || modifiers.isCommandDown() || modifiers.isAltDown())
        {
            return false;
        }
        if (!key.isKeyCode(juce::KeyPress::returnKey) &&
            !key.isKeyCode(juce::KeyPress::spaceKey))
        {
            return false;
        }
        if (!isEnabled())
        {
            return false;
        }
        m_keyHeld = true;
        updateHeld();
        return true;
    }

    bool keyStateChanged(bool keyIsDown) override
    {
        if (keyIsDown || ! m_keyHeld ||
            juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::returnKey) ||
            juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::spaceKey))
        {
            return false;
        }
        m_keyHeld = false;
        updateHeld();
        return true;
    }

    void focusLost(juce::Component::FocusChangeType cause) override
    {
        m_pointerHeld = false;
        m_keyHeld = false;
        updateHeld();
        PopupSafeButton::focusLost(cause);
    }

    /// Called with true when the press starts and false when it ends.
    std::function<void(bool)> onHeld;

private:
    void updateHeld()
    {
        const bool held = m_pointerHeld || m_keyHeld;
        if (m_held == held)
        {
            return;
        }
        m_held = held;
        // The parameter link moves the light; this only writes the gesture.
        if (onHeld)
        {
            onHeld(held);
        }
    }

    bool m_pointerHeld{};
    bool m_keyHeld{};
    bool m_held{};
};

/// @brief Minimal editor: a program selector, a register chooser and store for each end,
///        the three morph controls with timed moves, a page selector (Classic panels, routing,
///        Modern), plus a rotary for every program parameter and the Modern ones on their own
///        page.
///
/// The point is reachability, not presentation: everything that is automatable is
/// also visible and editable here, so a patch can be dialled in without dropping to
/// the host's generic parameter list. The envelope destination is the one control that is
/// a list rather than a dial, because its values are names and not numbers. The program list is the host's, shown here so the
/// standalone can choose a program too.
///
/// Fixed size on purpose. The rotaries have pixel dimensions, and a stretched window
/// would only add empty space between them; a responsive layout is a different job.
class PluginEditor final : public juce::AudioProcessorEditor,
                          private juce::Timer
{
public:
    explicit PluginEditor(PluginProcessor& processor);
    ~PluginEditor() override = default;

    void paint(juce::Graphics& g) override;
    void resized() override;

    /// @brief Keyboard access (K1 to K3, `docs/Keyboard-Access.md`): Tab and Shift-Tab walk the
    ///        surface in reading order, and the keys a hand would use step the focused rotary.
    ///        A plain arrow keeps the rotary's own step and is usually consumed by the slider
    ///        itself; Shift, Page Up, Page Down, Home and End arrive here.
    bool keyPressed(const juce::KeyPress& key) override;

    /// The keys the editor takes (K4 to K6), without the hint's bookkeeping (K9): keyPressed()
    /// calls this and takes the one line away when it says a key worked.
    bool takeKey(const juce::KeyPress& key);

    /// The focus ring (K2) is drawn after the children, so no control can cover it.
    void paintOverChildren(juce::Graphics& g) override;

    /// @return the id of the control the keyboard is on, or an empty string when there is none
    juce::String focusedControlId() const;

    /// @brief Move the keyboard to the control with this id, as Tab would; false when the
    ///        surface showing no longer holds it. Public for the same reason the register
    ///        items are: a console check has to reach a named control without a window.
    bool focusControlWithId(const juce::String& id);

    /// @brief The listener that moves the keyboard's stop on a press (K1), for a console check:
    ///        a mouse event goes to a window, and this process has none.
    juce::MouseListener& pressListenerForCheck() { return m_pressFocus; }

    /// @brief A second press on the program box renames the row it names (3.1). The name is
    ///        typed into a box laid over the program box, so neither strip grows: a rename
    ///        needs no width of its own. Public because the console check drives the same
    ///        listener a window's mouse would.
    void doubleClickFromPress(juce::Component* pressed);

    /// Open the rename over the program box, holding the row's own name and ready to type.
    void beginProgramRename();

    /// Rebuild one end's item texts from the bank, as opening its list does. Public because
    /// the register check has to read the text a user would see without opening a modal list.
    void refreshRegisterItems(std::size_t side);

    /// @brief The preset browser (5.3): the folder's documents with the current name between
    ///        two arrows. It sits under the program row because the program row has no width
    ///        left at the window's size, and it is a strip rather than a page: a session's
    ///        recall is one press, not a dialog.
    ///
    ///        A press reads the folder again, so a preset exported since the last press is a
    ///        row, and a step wraps, so the folder's ends are as reachable as its middle. The
    ///        name is a button: pressing it loads what it shows, and a one-end document asks
    ///        which end to write it to, exactly as Import does. Public for the register's
    ///        reason: the keyboard check puts the strip on a document it wrote without
    ///        pressing Export, which opens a file chooser a windowless process cannot close.
    void refreshPresetBrowser(int step = 0);

    /// @brief Keep the learn line (4.1) saying what the window is waiting for, or the CC a
    ///        control took. Called where a press arms or clears and on every poll.
    void refreshLearnStatus();

    /// @brief The words a parameter's control shows: the layout's name without the end's
    ///        prefix, so the learn line reads "Delay A" rather than "A: Delay A".
    juce::String controlNameFor(const juce::String& parameterId);

    /// @brief A second press on the preset name opens the browser's own box (3.2) over the
    ///        name: the words it takes filter the folder, so a search needs no width. Public
    ///        for the rename's reason: the console check drives the same press a mouse would.
    void beginPresetFilter();

    /// @brief Point the browser at another folder (3.2). Public for the register's reason: a
    ///        console check has to give the strip a folder it wrote, because the player's own
    ///        documents folder may hold nothing on the machine that runs the check.
    void setPresetFolder(const juce::File& folder);

    /// @brief Point the bank's two presses at another file (9.1). Public for the preset
    ///        folder's reason: a console check has to give the presses a file it wrote,
    ///        because this machine's documents folder may hold nothing.
    void setBankFile(const juce::File& file);

    /// @brief Name the bank the row writes and reads (9.1b): the file becomes `<name>.mfxb`
    ///        in the row's folder, and the row shows the name it took. One standing file made a
    ///        player keep one bank, so a name is what lets a second one exist beside it.
    void setBankName(const juce::String& name);

    /// @brief Type the bank's name (9.1b): the box opens over the name, as the preset name's
    ///        box does, because the row has no width for a field a session uses once. Public
    ///        for the browser's reason: the console check drives the press a mouse would.
    void beginBankName();

    /// @brief Take the box's words as the bank's name, as Return does.
    void commitBankName();

    /// @brief Write the bank to the file the row uses, as a press on **Save bank** does: the
    ///        folder the file names is made first, so a first press needs no hand-made folder.
    /// @return false with the reason in the row when the file cannot be written
    bool saveBank();

    /// @brief Read the file the row uses over this instance's bank, as a press on **Load bank**
    ///        does, and put the two choosers and the headings in step with what it held.
    /// @return false with the reason in the row when the file is refused, and nothing changes
    bool loadBank();

    /// @brief Load two preset files as the A and B ends (3.3), without the two dialogs: the
    ///        path the button takes once both files are chosen. Public so a console check can
    ///        load a pair it wrote, for the preset browser's reason: the process has no window
    ///        to answer a chooser with.
    void loadPresetPairFiles(const juce::File& aFile, const juce::File& bFile);

    /// @brief Draw the tail on the meter from the four delay lines and the longer one's
    ///        feedback (5.3). The poll calls it, and a console check calls it after writing the
    ///        parameters, so what the check reads is what the window would draw.
    void refreshTail();

    /// @return the tail the meter draws, in seconds, and the share of its bar that fills
    float tailSeconds() const;
    float tailFraction() const;

    /// @return the rectangle the tail is drawn in, in the editor's coordinates
    juce::Rectangle<int> tailBar() const;

    /// @brief The tone curve (15.1): end A's and end B's filter response with the pair's wet
    ///        tilt added, drawn as two curves on one strip of the Modern page.
    ///
    /// A drawing and nothing else: no control lives inside it and it paints no words. The
    /// response uses the engine's own filter and tilt laws, so the curve shows the tone the
    /// two ends shape rather than a sketch of it.
    class ToneCurve final : public juce::Component
    {
    public:
        ToneCurve();

        void paint(juce::Graphics& g) override;

        /// @brief Take the values the curves follow: the pair's tilt and each end's filter.
        /// @param typeA/typeB the filter type as the parameter stores it, 0 to 2
        /// @param sampleRate the rate the response is laid out for
        void setValues(float tilt, float cutoffA, float resonanceA, int typeA, float cutoffB,
                       float resonanceB, int typeB, int sampleRate);

        /// @return the drawn gain at a frequency, in decibels, for end A (0) or end B (1)
        float gainDbAt(std::size_t side, float frequencyHz) const;

    private:
        float m_tilt{};
        float m_cutoff[2]{1000.0f, 1000.0f};
        float m_resonance[2]{1.0f, 1.0f};
        int m_type[2]{};
        int m_sampleRate{44100};
    };

    /// @brief Draw the whole surface at `newScale` (5.2), as a host's request does: 100, 125 or
    ///        150 percent. The design does not move - the layout is always the 620 x 768 it is
    ///        written in - and one transform draws it bigger, so every cell keeps its rectangle
    ///        and is drawn at the same factor, and the tallest page still ends inside 768. A
    ///        request outside the range stops at 100 or 150: below 100 a 64 px cell loses its
    ///        labels, and above 150 the window is taller than the laptop 6.2 fitted it to.
    void setScaleFactor(float newScale) override;

    /// @return the factor the surface is drawn at: 1.0, or as far as a host has asked, to 1.5
    float editorScale() const { return getTransform().getScaleFactor(); }

    /// @return the size the surface draws at: the design's 620 x 768 times the scale, which is
    ///         the size the host's frame takes
    juce::Rectangle<int> drawnBounds() const;

    /// @brief The undo history (5.4) as the list on **Undo** shows it: newest first, each line
    ///        named by the control or the press that made the edit. A right press on **Undo**
    ///        opens the list, and a press on a line puts that step back. Public for the
    ///        register's reason: a console check reads the lines the window would show without
    ///        opening a menu, which needs a window this process does not have.
    juce::StringArray undoHistory() const;

    /// @brief Put the pair back as it was before the step at `index` of undoHistory(), 0 the
    ///        newest, as a press on that line does. The step and every newer one go.
    /// @return false when the list has no such line; the pair is unchanged then
    bool restoreUndoStep(int index);

    /// @brief The part of the title row no control occupies, in the editor's coordinates.
    ///
    /// A standalone window has no title bar to hold its own controls (6.2), and the window is
    /// exactly the editor, so they have to go where the layout already left room. This is
    /// that room: 20 px between the effect switch and the LFO division list, the close's full
    /// width, which costs the row no height.
    juce::Rectangle<int> getTitleRowGap() const { return m_titleRowGap; }

    /// Put each panel's heading in step with the bank: an end playing a provisional factory
    /// slot says so in its heading. Public for the same reason as refreshRegisterItems().
    void refreshPanelHeadings();

    /// @brief The morph lane (6.1): the strip under the morph row that draws the axis the pair
    ///        moves along - A at its left end, B at its right, the curve's shape between them
    ///        and a marker where Position stands.
    ///
    /// It reads the three morph parameters rather than a press, because a hand, a glide, the
    /// sequencer and a host's lane all write those: the drawing follows whichever of them moved
    /// the pair. A drawing and nothing else - no control is inside it, so it writes nothing and
    /// takes no press.
    class MorphLane final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        MorphLane();

        void paint(juce::Graphics& g) override;

        /// @brief Take the three values the drawing follows: Position and Curve in 0..1 and the
        ///        curve family as the parameter's own value.
        void setValues(float position, float curve, float family);

        /// @return where the marker stands along the axis: Position, 0 at A and 1 at B
        float markerFraction() const { return m_position; }

        /// @return the shaped amount at `fraction` of the axis: what the curve maps it to, and
        ///         the height the drawn line and the marker take there
        float shapedAt(float fraction) const;

    private:
        float m_position{};
        float m_curve{};
        MorphFX::MorphCurveFamily m_family{MorphFX::MorphCurveFamily::Power};
    };

private:
    /// Which surface the panels' area shows: one of the five at a time (S13, 3.3, 18.1).
    enum class Page { classic, matrix, modern, sequencer, live };

    /// Keeps the program box in step with a program change made anywhere else, such as
    /// the host's program parameter.
    void timerCallback() override;

    /// @brief A press moves the keyboard's stop, so the ring follows the hand and the keys that
    ///        follow the press go to the control that was pressed. Called for every descendant,
    ///        so a press on a slider's value box reaches its slider, and a press on a label
    ///        reaches the control the label names.
    void focusFromPress(juce::Component* pressed);

    /// @brief Catches a press anywhere in the window (K1).
    ///
    /// A separate listener rather than the editor itself: a Component already inherits
    /// MouseListener, so a second base of the same type makes the pointer conversion ambiguous
    /// - which the first build of this slice proved by failing to compile.
    class PressFocus final : public juce::MouseListener
    {
    public:
        explicit PressFocus(PluginEditor& editorToUse) : m_editor(editorToUse) {}

        void mouseDown(const juce::MouseEvent& event) override
        {
            // A right press is the browser's mark (3.2), not a focus step.
            if (event.mods.isPopupMenu())
            {
                m_editor.popupFromPress(event.eventComponent);
                return;
            }
            m_editor.focusFromPress(event.eventComponent);
        }

        void mouseDoubleClick(const juce::MouseEvent& event) override
        {
            m_editor.doubleClickFromPress(event.eventComponent);
        }

    private:
        PluginEditor& m_editor;
    };

    /// @brief Rebuild the stops: every visible, enabled descendant that wants keyboard focus,
    ///        in reading order - the top of the control first, then the left of it. Rebuilt on
    ///        every step, so a hidden page contributes no stops and the order follows the
    ///        layout rather than a list kept by hand.
    void rebuildFocusStops();

    /// Move the keyboard to the next or the previous stop, wrapping at either end.
    void focusStep(bool forward);

    /// @return whether every ancestor up to the editor is visible, which `isVisible()` alone
    ///         does not answer for a control on a page that is not showing
    bool isOnShownSurface(const juce::Component* control) const;

    /// Put the ring on this control, or on none, and give it the keys.
    void setFocusedControl(juce::Component* control);

    /// Rebuild the box from the processor's list: saving a program and restoring a state
    /// both change how many rows there are.
    void rebuildProgramList();

    /// @brief Write the current pair to a file, or read one back, through the processor's
    ///        document API. The chooser is asynchronous so a plugin editor never blocks the
    ///        host's message loop; a refusal is reported with the validator's own message.
    void exportPreset();
    /// The chosen shape: 'a' or 'b' for one end, 0 for the pair.
    void exportPresetFile(char side);
    void importPreset();
    /// @brief Apply a chosen file: a pair lands whole, and a one-end document asks which end
    ///        to write, because `end` records where it was saved rather than where it goes.
    void importPresetFile(const juce::File& file);
    /// @brief Apply a document, reporting a refusal with the validator's own message.
    /// Apply a document read as text. `documentName` is the file it came from, empty when it
    /// came from no file: a whole document names the pair's user row after it (3.1).
    void applyPresetText(const juce::String& text, char into,
                         const juce::String& documentName = {});

    /// @brief The two-file pair's press (3.3): choose the file for A, then the file for B, and
    ///        load the two as the pair. Two dialogs rather than one, because the ends are two
    ///        files and the choice of which is which belongs to the player.
    void choosePresetPairFileA();
    void choosePresetPairFileB(const juce::File& aFile);

    /// @brief Load the preset the browser shows.
    void openBrowsedPreset();

    /// @brief Put the pair back as it was before the last edit (5.4), then redraw the surfaces
    ///        an edit can change outside the parameters.
    void undoEdit();

    /// @brief Swap the live pair with the compare slot, then redraw those surfaces.
    void compareWithSlot();

    /// @brief Open the history (5.4) over the Undo button: one line per step, newest first, so
    ///        the press picks the step to put back rather than only the last one. A list rather
    ///        than a page, because it is a press and not a place to work.
    void showUndoHistory();

    /// @brief A press on a stored pair's button (3.4): recall when the slot holds a pair, store
    ///        when it is empty, because the first press has nothing to put back.
    void pressSnapshot(int slot);

    /// @brief Write the live pair into the slot, over what it held: the right press's job.
    void storeSnapshotButton(int slot);

    /// @brief Light each slot that holds a pair, so the window never shows an empty one as full.
    void refreshSnapshotButtons();

    /// @brief Put the two edit buttons in step with the processor: nothing to undo until an
    ///        edit is pushed, and the compare button lights while it holds a pair.
    void refreshEditButtons();

    /// @brief Copy one end's whole setting onto the other, then redraw the surfaces that are
    ///        drawn from program data rather than from a parameter.
    void copyEnd(char from, char to);

    /// @brief Swap the two ends, then redraw the surfaces drawn from program data.
    void swapEnds();

    /// @brief Capture the blend at the current Position into both ends, then redraw.
    void captureBlend();

    /// @brief Hear one end on its own while the pair's Position keeps its value, or stop when
    ///        that end is the one already held. Writes the Preview parameter, so the button is
    ///        a latch over host state rather than a second copy of it, and a state save and an
    ///        automation lane see the same value.
    void previewEnd(char side);

    /// @brief Write the Preview parameter: 0 off, 1 end A, 2 end B.
    void setPreview(int value);

    /// @brief Put the two preview buttons in step with the parameter: automation can set it,
    ///        a restored project can carry it, and pressing one has to clear the other.
    void refreshPreviewButtons();

    /// @brief Whether an end's return is off: its Mute switch (4.6), read from the parameter.
    bool endMuted(std::size_t side) const;

    /// @brief Write an end's Mute switch.
    void setEndMuted(std::size_t side, bool muted);

    /// @brief Put the master button in step with the two switches: it is on while either end is
    ///        live, so automation that mutes one end shows there rather than in a stale state.
    void refreshMuteButtons();

    /// @brief Draw the lane from the three morph parameters, so a hand, a glide, the sequencer
    ///        and a host's automation all move it.
    void refreshMorphLane();

    /// @brief Draw the tone curve (15.1) from the two ends' filter settings and the pair's
    ///        wet tilt, so a hand, a host's automation and a program load all move it.
    void refreshToneCurve();

    /// @brief Redraw what a copy or a swap changes outside the parameters: the routing page,
    ///        the module chooser and the panel headings, which name the slot an end plays.
    void refreshProgramSurfaces();

    /// One labelled rotary bound to a parameter.
    struct Control
    {
        juce::Label label;
        PopupSafeSlider slider;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    /// One labelled chooser bound to the same kind of parameter: the list and the parameter
    /// share one value, so a selection is saved, automated and morphed like any other. The
    /// attachment is the plain one rather than the value-tree's combo binding, because a
    /// choice has to push its undo snapshot before the parameter is written (5.4): the
    /// value-tree binding writes from a listener the editor cannot get in front of.
    struct Choice
    {
        juce::Label label;
        juce::ComboBox box;
        std::unique_ptr<juce::ParameterAttachment> attachment;
    };

    /// One labelled division picker: a list of note values bound to a parameter that counts
    /// beats. A ComboBoxAttachment writes an item's id as the value, which is a list position
    /// rather than a length, so this carries a ParameterAttachment instead and maps a value
    /// to the nearest choice.
    struct DivisionChoice
    {
        juce::Label label;
        juce::ComboBox box;
        std::unique_ptr<juce::ParameterAttachment> attachment;
    };

    /// The sequencer page's controls, held on the heap rather than as members: a console check
    /// builds an editor on its own stack, and eight more rotaries pushed ProgramCheck's main
    /// frame past the stack it has. The page is one allocation the editor owns, so the check's
    /// frame does not grow with the number of steps a page draws.
    struct SequencerPage
    {
        juce::Component page;
        juce::Label heading;
        juce::Label hint;
        PopupSafeToggleButton on;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> onAttachment;
        DivisionChoice length;
        /// The tempo source (M3): a session choice bound to the parameter, beside the
        /// sequencer controls whose tempo it picks.
        Choice source;
        std::array<Control, PluginProcessor::kSequencerStepCount> steps;
        /// The drift autopilot's two dials (12.2): depth around the held Position and the
        /// speed of the swing, on the page whose steps also drive Position.
        Control driftDepth;
        Control driftSpeed;
        /// Echo swing (13.1): its dial shares the drift row and moves every odd repeat later.
        Control echoSwing;
        /// Tape stop (14.1): a momentary press on the drift row slows the wet to a stop.
        MomentaryButton tapeStop{"Tape Stop"};
        std::unique_ptr<juce::ParameterAttachment> tapeStopAttachment;
        /// The echo rhythm gate (16.1): a heading, an On switch, a division picker, a hint
        /// and eight on/off step toggles under the drift row.
        juce::Label gateHeading;
        PopupSafeToggleButton gateOn;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> gateOnAttachment;
        DivisionChoice gateLength;
        juce::Label gateHint;
        std::array<PopupSafeToggleButton, PluginProcessor::kEchoGateStepCount> gateSteps;
        std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>,
                   PluginProcessor::kEchoGateStepCount>
            gateStepAttachments;
        /// The reverse echo block (17.1): a heading, a hint and one dial for each path.
        juce::Label reverseHeading;
        juce::Label reverseHint;
        Control reverseA;
        Control reverseB;
        /// The gesture's two switches (4.4): latches like the freeze switches, so a press here
        /// and a host's write of the same parameter are one value.
        PopupSafeButton record{"Record Gesture"};
        PopupSafeButton play{"Play Gesture"};
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> recordAttachment;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> playAttachment;
        /// The four stored pairs (3.4): a press stores the live pair in an empty slot and
        /// recalls it after that, and a right press stores over a slot that already holds one.
        /// The light is the slot, so a window that never stored here shows four dark buttons.
        juce::Label snapshotsLabel;
        std::array<PopupSafeButton, static_cast<std::size_t>(PluginProcessor::kSnapshotCount)>
            snapshots;
    };

    /// @brief The Live page's four assignable knobs (18.1): each is a target list and a dial
    ///        bound to the chosen host parameter. One struct on the heap, for the reason the
    ///        sequencer page is.
    struct LivePage
    {
        juce::Component page;
        juce::Label heading;
        Control position;
        juce::Label freezeLabel;
        HoldSwitch freezeA{"Freeze A"};
        HoldSwitch freezeB{"Freeze B"};
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>
            freezeAttachmentA;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>
            freezeAttachmentB;
        juce::Label muteLabel;
        HoldSwitch muteA{"Mute A"};
        HoldSwitch muteB{"Mute B"};
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> muteAttachmentA;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> muteAttachmentB;
        juce::Label snapshotsLabel;
        std::array<PopupSafeButton, static_cast<std::size_t>(PluginProcessor::kSnapshotCount)>
            snapshots;
        juce::Label knobsHeading;
        struct AssignableKnob
        {
            juce::Label caption;
            juce::ComboBox target;
            juce::Label label;
            PopupSafeSlider slider;
            std::unique_ptr<juce::SliderParameterAttachment> attachment;
            juce::String targetId;
        };
        std::array<AssignableKnob, static_cast<std::size_t>(PluginProcessor::kLiveKnobCount)>
            knobs;
        /// The host parameter id behind each target list item; item 0 is None.
        std::vector<juce::String> targetIds;
    };

    /// A fixed-size array of controls held on the heap, indexed exactly like the std::array it
    /// replaces. The rotaries are the editor's weight - a Control is 1.3 KB - and with them in
    /// line a PluginEditor is 166 KB, which a console check cannot put on its 1 MB stack beside
    /// everything else its main frame holds. The page's controls are still members of the
    /// editor; only their storage is one allocation.
    template <typename T, std::size_t Count>
    class ControlArray
    {
    public:
        ControlArray() : m_values(std::make_unique<std::array<T, Count>>()) {}

        T& operator[](std::size_t index) { return (*m_values)[index]; }
        const T& operator[](std::size_t index) const { return (*m_values)[index]; }
        static constexpr std::size_t size() { return Count; }

    private:
        std::unique_ptr<std::array<T, Count>> m_values;
    };

    /// A chooser whose item texts are rebuilt just before the list is shown, so a slot's
    /// summary is read at popup time: it cannot drift from the bank and is never stored.
    /// The panel heading beside it is what names the factory data as provisional.
    class RegisterBox final : public juce::ComboBox
    {
    public:
        std::function<void()> onAboutToShow;
        void showPopup() override;
    };

    /// One end's register controls. The chooser names the slot the end is playing and loads
    /// that slot when picked; Store writes whatever the end holds now back into it, which is
    /// how an edited effect is kept. The box has no selection when the end came from a
    /// factory program rather than the bank.
    struct RegisterChoice
    {
        juce::Label label;
        RegisterBox box;
        PopupSafeButton store{"Store"};
        /// The slot the box last showed or committed; -1 when the end is not from the bank.
        int shown{-1};
    };

    void prepareControl(Control& control, const juce::String& parameterId,
                        const juce::String& text);

    /// @brief The words a screen reader reads for a slider (K7): the value it holds and the
    ///        range it sits in. The title names the end, which the range alone cannot.
    static juce::String describeSlider(juce::Slider& slider);

    /// @brief The words a screen reader reads for a chooser (K7): the item the list is on and
    ///        the set it belongs to. The title is the panel's label, which names the end.
    static juce::String describeChoice(const juce::ComboBox& box);

    /// @brief Keep a list's description on the item it is on (K7), and write it only when the
    ///        words changed, so an unchanged list sends no accessibility event. One helper, so
    ///        the words cannot differ from one path to the next.
    static void nameList(juce::ComboBox& box);

    /// @brief Give every control that has no name one, from the words it already shows: a
    ///        button its text or tooltip, and a list its item (K7). Called once, after the
    ///        build, so a list built by hand is named with the ones a page builds.
    void nameControls();

    /// @brief Build a chooser over a stepped parameter: one item per value, in enum order,
    ///        named by `itemName` and bound to the numeric parameter through the state tree.
    ///
    /// Every parameter behind a chooser is linear over its integer values, so the attachment's
    /// index mapping lands on the value and nothing has to convert in between.
    void prepareNamedChoice(Choice& choice, const juce::String& parameterId,
                            const juce::String& text, int itemCount,
                            juce::String (*itemName)(int));

    /// @brief Build a chooser over the loop colour parameter (11a): the four named stops write
    ///        their values, while a host write or morph names the nearest stop in the list.
    void prepareLoopColourChoice(Choice& choice, const juce::String& parameterId,
                                 const juce::String& text);

    /// @brief Build one end's register chooser and store button: 32 items numbered like the
    ///        unit, the store disabled until a slot is chosen.
    void prepareRegisterChoice(std::size_t side);

    /// @brief Fill the bank's list from the folder the row writes to (9.1b), leaving nothing
    ///        selected: the list is what a player picks from, and the name is the button's.
    void refreshBankList();

    /// Fill the recall's line with the echo time and the mix of the row that now plays (9.3).
    void refreshChangedLine();

    /// Show the recall's line only while it has words and the learn line has none (9.3): the
    /// keyboard strip's right end is one slot, and a wait for a CC outranks a load.
    void refreshFootLine();

    /// Clear the recall's line when a sound arrives by another route (9.3): a register's pick,
    /// a preset's load, a bank's read, an undo, a compare, a snapshot or a copy leaves the
    /// row's values stale.
    void clearChangedLine();

    /// Put the name's box away without taking its words, as Escape and a lost focus do.
    void cancelBankName();

    /// Label on top, rotary filling the rest of the cell.
    static void placeControl(Control& control, juce::Rectangle<int> cell);

    /// Label on top, the list centred in the rest of the cell.
    static void placeChoice(Choice& choice, juce::Rectangle<int> cell);

    /// Label, chooser and store button across one row.
    static void placeRegisterChoice(RegisterChoice& choice, juce::Rectangle<int> row);

    /// @brief Build the Modern page: its own list of engine ids, not kProgramParameters, so
    ///        these controls never appear among the Classic ones. A's rotaries then B's, in
    ///        kModernParameters order, then each end's filter-type chooser.
    void buildModernPage();

    /// @brief Build the set chooser on the Modern page: eight module toggles per end in
    ///        ModuleType order, each end's figure and the pair's. A set is program data
    ///        (D3, D12), so the toggles write the processor rather than a parameter.
    void buildModuleChooser();

    /// @brief Build the page selector: one button per page (Classic panels, routing, Modern).
    void buildPageSelector();

    /// @brief Build the routing page: three source rows against eight destination columns for
    ///        each end, one signed percent per cell. The cells are program data, so a control
    ///        is bound to the processor's setter rather than to a parameter (Phase 4 S4b).
    void buildMatrixPage();

    /// @brief Lay the routing page out in the space the two Classic panels would use.
    void placeMatrixPage(juce::Rectangle<int> area);

    /// @brief Lay the Modern page out in the same space: its heading, then each end's rotaries,
    ///        then one row holding both filter-type choosers and the pair-wide duck. Laid out
    ///        whether or not it is showing, so a check can measure a page the panels hide.
    void placeModernPage(juce::Rectangle<int> area);

    /// @brief Build the sequencer page (3.3): the switch that runs the pattern, the length of
    ///        a step in beats, and the eight Position steps, each bound to its own parameter so
    ///        a host automates the pattern the page shows.
    void buildSequencerPage();

    /// @brief Lay the sequencer page out in the panels' space: a heading, a row holding the
    ///        switch and the step length, then the eight steps.
    void placeSequencerPage(juce::Rectangle<int> area);

    /// @brief Build the Live page (18.1): large Position, Freeze and Mute switches, the four
    ///        snapshots beside them, and four assignable knobs under them.
    void buildLivePage();

    /// @brief Lay the Live page out in the panels' space: heading, the performance block,
    ///        the assignable heading and a 2x2 grid of target lists and dials.
    void placeLivePage(juce::Rectangle<int> area);

    /// @brief Bind one assignable knob to a curated host parameter id, or None with an empty
    ///        id. A new target removes the old attachment and makes a fresh one for its range.
    void assignLiveKnob(std::size_t slot, const juce::String& parameterId);

    /// @brief Put the Live knobs in step with the processor's stored targets, so a restored
    ///        project rebinds them without rebuilding the page.
    void refreshLiveKnobs();

    /// @brief Lay the chooser out in the rest of the Modern page: two rows of four toggles per
    ///        end (one row of eight gives each toggle too little width for "Cross feedback"),
    ///        the end's figure line, then the pair's under both.
    void placeModuleChooser(juce::Rectangle<int> page);

    /// @brief Draw the chooser from the processor: a set changed by an import or a restored
    ///        project moves the toggles, and every figure is the engine's own arithmetic.
    void refreshModuleChooser();

    /// @brief Say which end the position plays, or which end a change is heading for while the
    ///        pair is still building or fading one (S13, check 6).
    void refreshLiveEnd();

    /// @brief Add or remove one module from one end, if the engine will take the result.
    ///
    /// The validator and the budget are asked before the write, so a refusal shows its reason
    /// in the figure's place and leaves the set as it was rather than writing a set the next
    /// prepare would refuse into the log.
    ///
    /// An accepted press pushes the pair onto the undo stack before it writes (5.4), so a
    /// module set comes back with an Undo the way the values, the routing and the axis do.
    void applyModuleChange(std::size_t side, MorphFX::ModuleType module, bool on);

    /// @return why the engine cannot take this set for an end, or empty when it can
    juce::String moduleRefusal(const MorphFX::GraphTopology& set) const;

    /// @return the set one end plays, read from the processor
    MorphFX::GraphTopology topologyFor(std::size_t side);

    /// @return the rate and channel count the figures are for: the processor's prepared
    ///         format, or 44.1 kHz stereo before the first prepareToPlay()
    int preparedRate() const;
    int preparedChannels() const;
    juce::String formatName() const;

    /// @brief Draw every cell from the processor, so an import or a project load shows.
    void refreshMatrixPage();

    /// @brief Show one page in the panels' area, or the Classic panels again, and put the
    ///        selector's states in step.
    void showPage(Page page);

    /// @brief Show a page from the keyboard (K4) and put the stop on the first control the page
    ///        holds, so one press is both the page and the place to work in it.
    void showPageFromKey(Page page);

    /// @return whether this control is on `page`: one of the Classic controls, or inside the
    ///         page's own component
    bool isOnPage(Page page, const juce::Component* control) const;

    /// @brief The output peak meter: a bar per channel, the loudest as a dBFS figure, and a
    ///        clip lamp that holds after a sample reaches full scale. The pair's echo tail is
    ///        the strip under the two bars (5.3): the meter says how long as well as how loud.
    ///
    /// It answers the guide's first troubleshooting entry: an empty meter is the plugin
    /// passing nothing, a moving one puts the silence further down the chain. Fed from the
    /// processor's block peak by the editor's timer, so the audio thread never touches a
    /// component, and the reading is a display with nothing depending on it.
    class PeakMeter final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        PeakMeter();

        void paint(juce::Graphics& g) override;
        /// A press clears the hold: the lamp is a record of an over, not a latch a player has
        /// to reopen the window to clear.
        void mouseDown(const juce::MouseEvent& event) override;

        /// @brief Show one window of output. `left` and `right` are the largest magnitudes
        ///        the block wrote since the last call; `nowMs` is the clock the hold is
        ///        measured on.
        void update(float left, float right, double nowMs);

        /// @brief Draw the pair's echo tail (5.3): how long the echoes take to fall 60 dB,
        ///        from the longest of the four delay lines and its feedback. Fed by the
        ///        editor's poll, so the audio thread never touches the meter; 0 s draws
        ///        nothing.
        void setTail(float seconds);

        /// @return the tail the bar holds, in seconds
        float tailSeconds() const { return m_tailSeconds; }

        /// @return the share of the tail's bar the seconds fill, 0 .. 1
        float tailFraction() const;

        /// @return the rectangle the tail is drawn in: the strip under the two channels
        juce::Rectangle<int> tailBar() const;

    private:
        float m_tailSeconds{};
        float m_level[2]{};
        /// The loudest of the two bars: the figure the readout names.
        float m_peak{};
        bool m_clipped{};
        double m_clipHoldUntilMs{};
    };

    PluginProcessor& m_processor;

    juce::Label m_programLabel;
    ProgramChoiceBox m_programChoice;
    /// The meter sits at the title row's right end: the window has no spare row, and a meter
    /// belongs where it is glanced at rather than scrolled to.
    PeakMeter m_meter;
    /// The morph lane (6.1), between the morph row and the working area: the strip takes the
    /// height the panels had left, so no surface loses a row for it.
    MorphLane m_morphLane;

    /// One chooser at a time: the asynchronous callback owns the dialog, so the editor keeps
    /// it alive until the user has answered it.
    std::unique_ptr<juce::FileChooser> m_presetChooser;
    PopupSafeButton m_exportPreset{"Export"};
    PopupSafeButton m_importPreset{"Import"};
    /// The two-file pair (3.3): the first chosen file becomes A and the second B. No program
    /// row names that pair, so the program list names the pair while it is loaded.
    PopupSafeButton m_twoFilesPreset{"Two files"};
    /// The browser's two arrows and the name it shows: the name is a button so one press
    /// loads what the strip says, and the arrows step without loading anything.
    PopupSafeButton m_presetPrevious{"<"};
    PopupSafeButton m_presetNext{">"};
    PopupSafeButton m_presetName;
    /// The folder the browser reads: the player's presets unless a check points the strip at
    /// one it wrote (3.2).
    juce::File m_presetFolder{PluginProcessor::presetFolder()};
    /// The browser's filter (3.2): a box over the name, holding the words the arrows step
    /// within. A word is a name or a tag, `#word` is a tag and `*` is a favourite.
    juce::TextEditor m_presetFilter;
    juce::String m_presetFilterText;
    void commitPresetFilter();
    void cancelPresetFilter(bool returnFocus = true);
    /// Mark or unmark the shown preset as a favourite (3.2), from a right press on the name.
    void toggleBrowsedFavourite();
    void popupFromPress(juce::Component* pressed);
    /// The document the browser shows. A file rather than an index, because the listing is
    /// read again on every press and an index would follow a file exported in between.
    juce::File m_browsedPreset;
    /// Undo and A/B compare (5.4), at the strip's right end: that row is where a recall and
    /// an edit are reached, and it is the only row with width left.
    PopupSafeButton m_undo{"Undo"};
    PopupSafeButton m_compareSlot{"A/B"};
    /// The shortest way to a second end: the whole setting, routing and module set included.
    PopupSafeButton m_copyAToB{"A to B"};
    PopupSafeButton m_copyBToA{"B to A"};
    /// Both ends exchanged: the same two copies, through one snapshot.
    PopupSafeButton m_swapEnds{"Swap"};
    /// The blend at the current Position becomes both ends: the pair keeps playing it.
    PopupSafeButton m_captureBlend{"Capture"};
    /// The pair's random source made visible (4.3): one press draws a patch from the seed
    /// the processor hands out, so the Modern page is where a scramble is reached.
    PopupSafeButton m_scramble{"Scramble"};
    /// The near draw (item 20), beside Scramble: a variation that stays a quarter of the way
    /// from the patch that is playing toward a fresh draw.
    PopupSafeButton m_nearDraw{"Near"};
    /// The program the box last showed or committed. The processor tells the box when the
    /// host moves it; until then, a difference between the two is a choice on its way.
    int m_shownProgram{-1};
    /// The list count the box was last built from, so a rename or a user row (3.1) rebuilds it
    /// on the next tick rather than waiting for a row to appear or go.
    int m_shownListVersion{-1};

    /// The one row the window adds after the programs: a two-file pair (3.3) or the document a
    /// player saved (3.1), or empty when every row is a program. One place, so the list's
    /// count, its items and the rule that picking the row changes nothing agree.
    juce::String extraProgramRow() const;

    /// The rename (3.1): a text box laid over the program box, so the row's name is typed where
    /// it shows and neither strip takes width. Return commits, Escape and losing the focus
    /// cancel.
    juce::TextEditor m_programRename;
    bool m_renaming{false};
    void commitProgramRename();
    void cancelProgramRename(bool returnFocus = true);

    Control m_position;
    Control m_curve;
    Choice m_curveFamily;
    Control m_duration;
    /// The morph's duration in beats instead of milliseconds (2.3): 0 leaves Duration as the
    /// duration, so a gesture on this control is the only thing that makes a glide musical.
    Control m_durationBeats;

    PopupSafeButton m_morphToA{"A"};
    PopupSafeButton m_morphToB{"B"};
    /// Hearing either end on its own: the pair's Position is untouched, so an edit made at one
    /// end can be heard without giving up the blend in between.
    PopupSafeButton m_hearA{"Hear A"};
    PopupSafeButton m_hearB{"Hear B"};
    /// Freezing either end (4.1): a latch that holds that end's echo loop while the other
    /// stays live, and a hold (8.3) for as long as the button is down. The attachments make the
    /// switches and the host parameters one value.
    HoldSwitch m_freezeA{"Freeze A"};
    HoldSwitch m_freezeB{"Freeze B"};
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> m_freezeAttachmentA;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> m_freezeAttachmentB;
    /// Turning one end off (4.6): each button is its end's Mute switch, so a host lane and this
    /// surface agree. It sits on the panel it turns off, at its heading's right end, and so it
    /// goes with the panels when a page takes their place: the master beside the title is the
    /// switch that stays, because the pair's state is not one surface's.
    HoldSwitch m_muteA{"Mute A"};
    HoldSwitch m_muteB{"Mute B"};
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> m_muteAttachmentA;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> m_muteAttachmentB;
    /// The whole effect on and off (4.6): both ends' switches at once, so it is on while either
    /// end is live and there is no third state to keep in step with the pair.
    PopupSafeButton m_effect{"Effect"};
    /// The title row's leftover width, filled in by resized(); getTitleRowGap() reads it.
    juce::Rectangle<int> m_titleRowGap;
    /// The keyboard's one line (K9), in the strip every surface leaves at the working area's
    /// foot. It shows when the window opens and goes once a key the editor takes has worked.
    juce::Label m_keyHint;
    /// Two presses set the echoes' tempo by hand (2.2): the row's divisions then resolve
    /// against the tapped quarter note until the host's next tempo change.
    /// The first LFO's rate as a division (4.3): a list beside the tap, because a
    /// division is musical time like the echoes'. "Rate" leaves the Hz control in charge,
    /// so the box is the one place a session says the modulation follows the beat.
    juce::ComboBox m_lfoDivision;
    std::unique_ptr<juce::ParameterAttachment> m_lfoDivisionAttachment;
    PopupSafeButton m_tap{"Tap"};
    /// The words a learn says (4.1): "Waiting for a CC: Delay A" while a control waits, then
    /// the CC it took for a few seconds. A ring on the control itself is drawn over it, so
    /// the state is on the control and in one line of words beside the keyboard's.
    /// Held on the heap for the reason the sequencer page is: a console check builds an
    /// editor on its own stack, and one more label in line takes that frame near the limit.
    std::unique_ptr<juce::Label> m_learnStatus;
    /// The control the last press armed, and when the learned line stops being shown: the
    /// window's own record, read back on the poll so a CC a host sends is named too.
    juce::String m_learnWaitingId;
    double m_learnStatusUntil{0.0};

    static constexpr std::size_t kProgramCount = PluginProcessor::kProgramParameterCount;
    /// A's controls first, then B's, in kProgramParameters order. The envelope
    /// destination's slot stays unused: its control is a Choice, below.
    ControlArray<Control, 2 * kProgramCount> m_programs;
    /// The envelope destination chooser, A then B.
    std::array<Choice, 2> m_destinations;
    /// The routing mode chooser (4.4), A then B: a choice of three, so a list like the
    /// destination rather than a dial.
    std::array<Choice, 2> m_routingModes;
    /// The hand-picked tap division (9.2), A then B: one value for both of that end's echoes,
    /// so a list rather than two dials, and the one a pick sets writes both lines.
    std::array<Choice, 2> m_tapDivisions;
    /// 8a's loop pitch, A then B: whole semitones, a list in the division row.
    std::array<Choice, 2> m_loopPitch;
    /// 11a's loop colour, A then B: four named stops in the division row's last cell.
    std::array<Choice, 2> m_loopColour;
    /// The user bank, one chooser and store per end, A then B.
    std::array<RegisterChoice, 2> m_registerChoices;

    /// The bank's row (9.1, 9.1b): 5.1 defined the `.mfxb` document and nothing in the window
    /// reached it, so a library could travel only through something other than the plugin.
    /// The name is the file a press writes, the list is the folder's other banks, **Save bank**
    /// writes all 32 slots and **Load bank** reads one back, and the words beside them name the
    /// file a press wrote or say why a read was refused.
    PopupSafeButton m_bankName{PluginProcessor::kStandingBankName};
    /// The box the name is typed in, over the name it replaces while it is open.
    juce::TextEditor m_bankNameEdit;
    /// The banks the row's folder holds (9.1b): a library made last week is a row here rather
    /// than a name a player has to remember.
    juce::ComboBox m_bankList;
    PopupSafeButton m_bankSave{"Save bank"};
    PopupSafeButton m_bankLoad{"Load bank"};
    juce::Label m_bankStatus;

    /// The recall's line (9.3): the echo time and the mix of the row that now plays. It takes
    /// the right end of the keyboard's strip, the slot the learn line owns, because that strip
    /// is on every surface: the foot row goes with the panels, so a load on a page would
    /// otherwise say nothing. The slot holds one message, and a wait for a CC outranks a load.
    juce::Label m_programChanged;
    /// The file the presses use: the standing bank in the player's own folder unless a check
    /// points the row at one it wrote, for the preset folder's reason.
    juce::File m_bankFile{PluginProcessor::bankFileNamed(PluginProcessor::bankFolder())};

    /// Modern mode's own page, drawn from kModernParameters rather than kProgramParameters:
    /// the Classic panel is unchanged by a Modern id existing, and the page's heading says
    /// which surface it is.
    static constexpr std::size_t kModernCount = PluginProcessor::kModernParameterCount;
    /// The ids the page draws as rotaries: every Modern id but the filter type, which is a
    /// chooser of three names rather than a dial (S5a). It is skipped by id rather than by
    /// position, so appending the reverb's four ids (S5b) left the chooser where it was.
    static constexpr std::size_t kModernRotaryCount = kModernCount - 1;
    juce::Label m_modernHeading;
    ControlArray<Control, 2 * kModernRotaryCount> m_modern;
    /// The filter-type choosers, A then B. No brace initialiser: juce::ComboBox's constructor
    /// is explicit.
    std::array<Choice, 2> m_filterTypes;
    /// The pair-wide duck (4.2): one wet return to lower, so one knob rather than one per end.
    /// It shares the filter types' row, which is what keeps the module chooser on the page.
    Control m_ducking;
    /// The pair's output trim (6.2) beside it: the level every return leaves at, so the whole
    /// patch can be brought to the level a session wants without touching either end.
    Control m_outputTrim;
    /// The wet return's tone tilt (7.1) beside them: one wet return to shape, so one knob, from
    /// dark through flat to bright.
    Control m_wetTilt;
    /// The two ends' combined filter and tilt response (15.1), at the foot of the Modern page.
    ToneCurve m_toneCurve;

    /// The set chooser: eight toggles per end in ModuleType order, each end's figure, and the
    /// pair's. The toggles are the one control on the page that writes program data.
    std::array<std::array<PopupSafeToggleButton, MorphFX::kModuleCount>, 2> m_moduleToggles;
    std::array<juce::Label, 2> m_moduleFigures;
    juce::Label m_pairFigure;
    /// The end the position plays, or the end a change is heading for: the mark that a set
    /// edit is a change the audio thread has not finished with.
    juce::Label m_liveEnd;
    /// The sets the chooser last drew, and the refusal it is showing: a set that changes
    /// underneath clears the refusal, which was about the set that is gone.
    std::array<MorphFX::GraphTopology, 2> m_moduleSets;
    std::array<juce::String, 2> m_moduleRefusals;

    /// The page selector and the two pages that replace the panels. Each page is one child so
    /// showing it is one call, and m_classicControls is what the pages hide: the panels are
    /// drawn from the editor's own members rather than from a container of their own.
    std::array<PopupSafeButton, 5> m_pageButtons;
    juce::Component m_matrixPage;
    juce::Component m_modernPage;
    /// The sequencer page (3.3): the pattern's own surface, so eight steps and their switch do
    /// not crowd the morph row the position controls share. One heap allocation, for the reason
    /// the struct beside Control gives.
    std::unique_ptr<SequencerPage> m_sequencerPage;
    /// The Live performance page (18.1): large Position, the four playing switches, the
    /// snapshots and four assignable knobs. One heap allocation, for the same reason.
    std::unique_ptr<LivePage> m_livePage;
    std::array<juce::Label, 2> m_matrixHeadings;
    /// Per end: the three source names, then the eight destination names.
    std::array<juce::Label,
               2 * (MorphFX::kMatrixSourceCount + MorphFX::kMatrixDestinationCount)>
        m_matrixLabels;
    /// Per end: 3 sources by 8 destinations, indexed by MatrixGrid::index().
    ControlArray<PopupSafeSlider, 2 * MorphFX::kMatrixCellCount> m_matrixCells;
    juce::Label m_matrixHint;
    std::vector<juce::Component*> m_classicControls;

    /// The two panel headings, drawn as labels rather than paint so the provisional note can
    /// change with the selected slot and a check can read it.
    std::array<juce::Label, 2> m_panelHeadings;

    juce::Rectangle<int> m_panelA;
    juce::Rectangle<int> m_panelB;

    /// The keyboard's stops on the surface showing, in reading order, and the one it is on.
    /// The pointer rather than the component's own focus state: a console check builds the
    /// editor with no window, and a window's focus cannot be read back there.
    std::vector<juce::Component*> m_focusStops;
    juce::Component* m_focusedControl{};
    PressFocus m_pressFocus{*this};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
