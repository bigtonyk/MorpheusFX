#include <juce_audio_utils/juce_audio_utils.h>

#include <memory>

#include "PluginEditor.h"
#include "StandaloneRecorder.h"
#include "StandaloneSetup.h"

extern juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

/// @file StandaloneApp.cpp
///
/// The standalone application, in place of the one JUCE's plugin wrapper generates.
///
/// The generated application is a `juce::StandaloneFilterWindow`: its `StandalonePluginHolder`
/// opens the audio device in the holder's constructor, before the window exists. A device can
/// take seconds to open - the Realtek output on the development machine needs about five - so
/// the application has no window at all until the driver returns, and reads as hung. This
/// window is built and painted first, and only then opens the device.
///
/// The rest of the generated application is left out rather than ported: no state file
/// chooser, no reset, no input mute, no remembered window position. What is here is what the
/// application cannot do without - the editor, the audio settings dialog, and the patch and
/// device recalled from the settings file under the keys the generated application also uses.
///
/// The processor is created once, with the window, and outlives it; the editor belongs to the
/// processor and is deleted before it. Nothing re-creates either, so neither needs the
/// ownership juggling a "reset to default state" would.

namespace {

constexpr int kAudioSettings = 1;
constexpr int kRecord = 2;
constexpr int kStopRecording = 3;
/// The editor's own top margin: the strip a press can move the frame-less window by.
constexpr int kDragStrip = 8;
/// The name is as tall as that strip plus the 2 px the title row's buttons leave above them.
constexpr int kNameHeight = 10;
/// The close is a 20 px square, the full width of the title row's leftover gap.
constexpr int kCloseSize = 20;

/// The frame-less window's close (6.2): a cross, in the title row's free gap where a title
/// bar's button would be, so the 620x768 window keeps its height. A cross rather than a
/// labelled button because two strokes read as close at 20 px and need no room for a word.
class CloseButton final : public juce::Button
{
public:
    // The shortcut is JUCE's command modifier, which is Cmd on a Mac, so the tip names what
    // the user actually presses.
    CloseButton() : Button ("Close window")
    {
       #if JUCE_MAC
        setTooltip ("Close the window (Cmd+W)");
       #else
        setTooltip ("Close the window (Ctrl+W)");
       #endif
    }

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        const auto cross = getLocalBounds().toFloat().reduced (6.0f);
        g.setColour (down || over ? juce::Colours::white.withAlpha (0.9f)
                                  : juce::Colours::lightgrey.withAlpha (0.65f));
        g.drawLine (cross.getX(), cross.getY(), cross.getRight(), cross.getBottom(), 1.5f);
        g.drawLine (cross.getX(), cross.getBottom(), cross.getRight(), cross.getY(), 1.5f);
    }
};

class StandaloneWindow final : public juce::DocumentWindow, private juce::Timer
{
public:
    explicit StandaloneWindow (juce::PropertySet& settings)
        : DocumentWindow ("MorphFX",
                          juce::LookAndFeel::getDefaultLookAndFeel().findColour (
                              juce::ResizableWindow::backgroundColourId),
                          0), // no bar buttons: the bar is 0 px, the cross below is the close
          m_settings (settings)
    {
        // 6.2: the window has to be 768 px tall on screen, and every frame spends some of it -
        // the window's own title bar was 26 px, the system one 36. So it has neither: the
        // editor is the whole window, 620x768, with no border. What the bar gave is at the
        // edges: the 8 px strip along the top (or Alt-drag anywhere) moves it, and the cross
        // in the title row, Ctrl+W or Alt+F4 closes it.
        setUsingNativeTitleBar (false);
        setTitleBarHeight (0);
        setResizable (false, false);

        restoreState();

        // The plugin has an editor of its own, so there is no generic one to fall back to.
        if (auto* editor = m_processor->createEditorIfNeeded())
        {
            m_editor = static_cast<PluginEditor*> (editor);
            setContentOwned (editor, true);
            editor->addMouseListener (this, true);
            centreWithSize (getWidth(), getHeight());
        }

        // 6.2: what the title bar gave, without the height it cost. The name is painted over
        // the editor's own 8 px top margin - the strip that moves the window - so a press
        // there still starts a drag; the close is a child of the window, so a press on it
        // closes instead.
        m_name.setText ("MorphFX", juce::dontSendNotification);
        m_name.setFont (juce::FontOptions (9.0f));
        m_name.setJustificationType (juce::Justification::centred);
        m_name.setColour (juce::Label::textColourId, juce::Colour (0xff9a9aa8));
        m_name.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (&m_name);

        m_close.onClick = [] { juce::JUCEApplicationBase::quit(); };
        addAndMakeVisible (&m_close);
    }

    void resized() override
    {
        // The content first: the close goes in the title row's own leftover, so the editor's
        // layout has to have run before that leftover can be read.
        juce::DocumentWindow::resized();

        m_name.setBounds (getLocalBounds().removeFromTop (kNameHeight));

        if (m_editor != nullptr)
        {
            const auto gap = getLocalArea (m_editor, m_editor->getTitleRowGap());
            const auto size = juce::jmin (kCloseSize, gap.getHeight());
            m_close.setBounds (gap.withSizeKeepingCentre (size, size));
        }
    }

    /// No 1 px border: ResizableWindow's own would make the window 770 tall.
    juce::BorderSize<int> getBorderThickness() const override { return {}; }

    ~StandaloneWindow() override
    {
        stopTimer();
        StandaloneSetup::detachCallbacks (m_deviceManager, m_player, m_outputTap);
        m_recorder.stop();

        saveState();
        saveAudioSetup();

        // The processor owns the editor and still points at it, so it is told before the
        // content component - which owns the component itself - is deleted.
        if (auto* editor = m_processor->getActiveEditor())
        {
            m_processor->editorBeingDeleted (editor);
        }

        m_editor = nullptr;
        clearContentComponent();
    }

    /// Open the device on a later message-loop turn: the window is on screen first, and the
    /// open itself blocks the message thread for as long as the driver takes.
    void openAudioDeviceSoon()
    {
        juce::Timer::callAfterDelay (100,
                                     [safe = juce::Component::SafePointer<StandaloneWindow> (this)] {
                                         if (safe != nullptr)
                                         {
                                             safe->openAudioDevice();
                                         }
                                     });
    }

    void closeButtonPressed() override { juce::JUCEApplicationBase::quit(); }

    /// The window has no title bar to click or drag (6.2), so the menu it gave and the move it
    /// gave live here: a right-click opens the settings menu at the pointer, and a press in the
    /// top strip - the editor's own 8 px margin - or anywhere with Alt held starts a move.
    void mouseDown (const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            // A right press on a control belongs to the editor (learn, favourite, or nothing),
            // not to the window's settings menu.
            if (! isOverControl (event.eventComponent))
            {
                openOptionsMenu (event.getScreenPosition());
            }
            return;
        }

        const int y = event.getEventRelativeTo (this).y;
        if (y < kDragStrip || event.mods.isAltDown())
        {
            m_dragging = true;
            m_dragOffset = event.getScreenPosition() - getScreenPosition();
        }
    }

    bool isOverControl (const juce::Component* component) const
    {
        for (const juce::Component* at = component; at != nullptr && at != m_editor;
             at = at->getParentComponent())
        {
            if (dynamic_cast<const juce::Button*> (at) != nullptr ||
                dynamic_cast<const juce::Slider*> (at) != nullptr ||
                dynamic_cast<const juce::ComboBox*> (at) != nullptr ||
                dynamic_cast<const juce::Label*> (at) != nullptr ||
                dynamic_cast<const juce::TextEditor*> (at) != nullptr)
            {
                return true;
            }
        }
        return false;
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (m_dragging)
        {
            setTopLeftPosition (event.getScreenPosition() - m_dragOffset);
        }
    }

    void mouseUp (const juce::MouseEvent&) override { m_dragging = false; }

    bool keyPressed (const juce::KeyPress& key) override
    {
        static const juce::KeyPress settingsKey (',', juce::ModifierKeys::commandModifier, 0);
        static const juce::KeyPress closeKey ('w', juce::ModifierKeys::commandModifier, 0);

        if (key == settingsKey)
        {
            showAudioSettings();
            return true;
        }

        if (key == closeKey)
        {
            juce::JUCEApplicationBase::quit();
            return true;
        }

        return false;
    }

private:
    void openAudioDevice()
    {
        // The output tap is the audio callback and records the processed output; the player
        // is the MIDI callback for every input enabled in the settings, so clock, start,
        // continue and stop reach the plugin (M2).
        StandaloneSetup::attachCallbacks (m_deviceManager, m_player, m_outputTap);

        auto savedSetup = m_settings.getXmlValue ("audioSetup");
        auto setup = preferredSetup (savedSetup.get());

        m_deviceManager.initialise (m_processor->getMainBusNumInputChannels(),
                                    m_processor->getMainBusNumOutputChannels(),
                                    setup.get(),
                                    true,
                                    {},
                                    nullptr);

        // The saved MIDI inputs are restored explicitly too, so the same selection survives
        // an initialise that falls back to another audio device.
        StandaloneSetup::restoreMidiInputs (
            setup.get(), juce::MidiInput::getAvailableDevices(),
            [this] (const juce::String& identifier)
            { m_deviceManager.setMidiInputDeviceEnabled (identifier, true); });

        // What the effect hears is the opened device, not the names that were saved, so the
        // opening is written down before the player is attached.
        logDevice();

        // After the device is running: the player reads the sample rate and block size from it,
        // and its callback asserts that a device is current.
        m_player.setProcessor (m_processor.get());
    }

    /// The setup to open. A saved one that already names a WASAPI input is used as it is, so a
    /// choice made in the settings survives; otherwise WASAPI is chosen and its microphone
    /// named. The default DirectSound capture is "Primary Sound Capture Driver", which stands
    /// for whatever the default recording device is - loopback included - and names nothing a
    /// user can confirm against their hardware.
    ///
    /// A Mac has no WASAPI type at all: the lookup finds nothing, and the saved setup, or the
    /// system default when there is none, is what opens. That is the right device there, so
    /// this path needs nothing else.
    std::unique_ptr<juce::XmlElement> preferredSetup (const juce::XmlElement* saved)
    {
        auto* wasapi = findWasapiType();
        if (wasapi == nullptr)
        {
            return StandaloneSetup::preferredSetupXml (saved, {}, {}, {});
        }

        wasapi->scanForDevices();
        return StandaloneSetup::preferredSetupXml (saved,
                                                   wasapi->getTypeName(),
                                                   wasapi->getDeviceNames (true),
                                                   wasapi->getDeviceNames (false));
    }

    /// "Windows Audio" is WASAPI's shared mode. The exclusive mode is a type of its own and
    /// takes the endpoint from other applications, so it is not a fallback here.
    juce::AudioIODeviceType* findWasapiType()
    {
        for (auto* type : m_deviceManager.getAvailableDeviceTypes())
        {
            if (type->getTypeName() == "Windows Audio")
            {
                return type;
            }
        }

        return nullptr;
    }

    /// Writes what was opened to the user's application data folder, so a silent input has
    /// an answer: the device, its two names, and the channels that are actually live. The
    /// application folder under Program Files is not writable for an installed user.
    void logDevice()
    {
        const auto folder =
            juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                .getChildFile ("MorphFX")
                .getChildFile ("logs");
        const auto file = folder.getChildFile ("MorphFX-standalone.log");

        juce::String text;
        text << "--- " << juce::Time::getCurrentTime().toString (true, true) << "\n";

        if (auto* device = m_deviceManager.getCurrentAudioDevice())
        {
            const auto setup = m_deviceManager.getAudioDeviceSetup();
            const auto inputs = device->getActiveInputChannels();
            const auto outputs = device->getActiveOutputChannels();

            text << "type: " << device->getTypeName() << "\n";
            text << "input: \"" << setup.inputDeviceName << "\" channels "
                 << inputs.countNumberOfSetBits() << " (" << inputs.toString (2) << ")\n";
            text << "output: \"" << setup.outputDeviceName << "\" channels "
                 << outputs.countNumberOfSetBits() << " (" << outputs.toString (2) << ")\n";
            text << "rate: " << juce::String (device->getCurrentSampleRate(), 0)
                 << " Hz, buffer " << device->getCurrentBufferSizeSamples() << " samples\n";
        }
        else
        {
            text << "device: none open\n";
        }

        if (folder.createDirectory().failed() || !file.appendText (text))
        {
            juce::Logger::writeToLog ("cannot write " + file.getFullPathName());
        }
    }

    /// Opens at a point when a click asked for it, and against the window when Ctrl+, did.
    /// The title bar's menu, which now holds the settings alone: the close is the cross in the
    /// title row, Ctrl+W or Alt+F4, and a menu item would make it a fourth way to do one thing.
    void openOptionsMenu (juce::Point<int> at = {})
    {
        juce::PopupMenu menu;
        menu.addItem (kAudioSettings, "Audio/MIDI Settings...");
        menu.addSeparator();
        if (m_recorder.isRecording())
        {
            menu.addItem (kStopRecording, "Stop Recording");
        }
        else
        {
            menu.addItem (kRecord, "Record Output to WAV");
        }

        auto options = juce::PopupMenu::Options().withTargetComponent (this);
        if (at != juce::Point<int>())
        {
            options = options.withTargetScreenArea (juce::Rectangle<int> (at.x, at.y, 1, 1));
        }

        auto opened =
            [safe = juce::Component::SafePointer<StandaloneWindow> (this)] (int result)
            {
                if (safe == nullptr)
                {
                    return;
                }
                if (result == kAudioSettings)
                {
                    safe->showAudioSettings();
                }
                else if (result == kRecord)
                {
                    safe->startRecording();
                }
                else if (result == kStopRecording)
                {
                    safe->stopRecording();
                }
            };

        menu.showMenuAsync (options, opened);
    }

    void showAudioSettings()
    {
        auto selector = std::make_unique<juce::AudioDeviceSelectorComponent> (
            m_deviceManager,
            0, m_processor->getMainBusNumInputChannels(),
            0, m_processor->getMainBusNumOutputChannels(),
            true, false, true, false);
        selector->setSize (500, 450);

        juce::DialogWindow::LaunchOptions options;
        options.content.setOwned (selector.release());
        options.dialogTitle = "Audio/MIDI Settings";
        options.dialogBackgroundColour =
            juce::LookAndFeel::getDefaultLookAndFeel().findColour (
                juce::ResizableWindow::backgroundColourId);
        options.escapeKeyTriggersCloseButton = true;
        options.useNativeTitleBar = true;
        options.resizable = false;
        options.launchAsync();
    }

    /// Row 37: start writing the live output to a timestamped WAV in the recordings folder.
    /// The open device sets the rate and the channel count; with no device there is nothing
    /// to record and the strip says so.
    void startRecording()
    {
        if (m_recorder.isRecording())
        {
            return;
        }
        stopTimer();

        double rate = 0.0;
        int channels = 0;
        if (auto* const device = m_deviceManager.getCurrentAudioDevice())
        {
            rate = device->getCurrentSampleRate();
            channels = device->getActiveOutputChannels().countNumberOfSetBits();
        }
        if (rate <= 0.0 || channels <= 0)
        {
            showStatus ("MorphFX - no audio device");
            return;
        }

        juce::String error;
        if (!m_recorder.start (StandaloneRecorder::defaultFolder(), juce::Time::getCurrentTime(),
                               rate, channels, error))
        {
            showStatus ("MorphFX - record failed");
            return;
        }
        showStatus ("MorphFX - recording " + m_recorder.getFile().getFileName());
        startTimer (200);
    }

    void stopRecording()
    {
        if (!m_recorder.isRecording())
        {
            return;
        }
        stopTimer();
        const juce::File file = m_recorder.getFile();
        m_recorder.stop();
        showStoppedStatus (m_recorder.getStopReason(), file);
    }

    /// A recording that stopped early because the device changed, stopped or failed, or
    /// because the file refused a block: the recorder has already closed the file, so the
    /// strip says why the take stopped.
    void timerCallback() override
    {
        const auto reason = m_recorder.getStopReason();
        if (reason == StandaloneRecorder::StopReason::none)
        {
            return;
        }
        stopTimer();
        showStoppedStatus (reason, m_recorder.getFile());
    }

    /// The window has no status bar; the name in the top strip doubles as one for the
    /// recording's state.
    void showStatus (const juce::String& text)
    {
        m_name.setText (text, juce::dontSendNotification);
    }

    /// After a stop: the saved name for a take the user ended, or the reason for one that
    /// stopped early.
    void showStoppedStatus (StandaloneRecorder::StopReason reason, const juce::File& file)
    {
        showTransientStatus (reason == StandaloneRecorder::StopReason::none
                                 ? "MorphFX - saved " + file.getFileName()
                                 : "MorphFX - recording stopped: " +
                                       StandaloneRecorder::stopReasonText (reason));
    }

    /// Show `text` for four seconds, then return to the name unless a new recording started.
    void showTransientStatus (const juce::String& text)
    {
        showStatus (text);
        juce::Timer::callAfterDelay (
            4000, [safe = juce::Component::SafePointer<StandaloneWindow> (this)]
                  {
                      if (safe != nullptr && !safe->m_recorder.isRecording())
                      {
                          safe->m_name.setText ("MorphFX", juce::dontSendNotification);
                      }
                  });
    }

    void saveState()
    {
        juce::MemoryBlock data;
        m_processor->getStateInformation (data);
        m_settings.setValue ("filterState", data.toBase64Encoding());
    }

    void restoreState()
    {
        juce::MemoryBlock data;
        if (data.fromBase64Encoding (m_settings.getValue ("filterState")) && data.getSize() > 0)
        {
            m_processor->setStateInformation (data.getData(), static_cast<int> (data.getSize()));
        }
    }

    /// The audio setup that is actually open, plus the MIDI inputs that are enabled, written
    /// in the shape AudioDeviceManager reads back. Its own createStateXml() returns nothing
    /// until a setup has been chosen explicitly, so a first run would never remember the
    /// device. With no device open the last audio fields stay and only the MIDI inputs change.
    void saveAudioSetup()
    {
        StandaloneSetup::OpenDevice open;
        if (auto* const device = m_deviceManager.getCurrentAudioDevice())
        {
            const auto setup = m_deviceManager.getAudioDeviceSetup();
            open.valid = true;
            open.deviceType = m_deviceManager.getCurrentAudioDeviceType();
            open.outputDeviceName = setup.outputDeviceName;
            open.inputDeviceName = setup.inputDeviceName;
            open.sampleRate = device->getCurrentSampleRate();
            open.bufferSize = device->getCurrentBufferSizeSamples();
            open.inputChannels = setup.inputChannels;
            open.outputChannels = setup.outputChannels;
        }

        const auto saved = m_settings.getXmlValue ("audioSetup");
        const auto enabled = StandaloneSetup::enabledMidiInputs(
            juce::MidiInput::getAvailableDevices(),
            [this] (const juce::String& identifier)
            { return m_deviceManager.isMidiInputDeviceEnabled (identifier); });
        const auto xml = StandaloneSetup::audioSetupXml (saved.get(), open, enabled);
        m_settings.setValue ("audioSetup", xml.get());
    }

    juce::PropertySet& m_settings;
    std::unique_ptr<juce::AudioProcessor> m_processor{
        std::unique_ptr<juce::AudioProcessor> (createPluginFilter())};
    juce::AudioDeviceManager m_deviceManager;
    juce::AudioProcessorPlayer m_player;
    StandaloneRecorder::Recorder m_recorder;
    StandaloneRecorder::OutputTap m_outputTap{m_player, m_recorder};
    PluginEditor* m_editor = nullptr;
    juce::Label m_name;
    CloseButton m_close;
    bool m_dragging = false;
    juce::Point<int> m_dragOffset;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StandaloneWindow)
};

class StandaloneApplication final : public juce::JUCEApplication
{
public:
    // The name the settings file has always used, so a launch picks up the device and the patch
    // an earlier run saved.
    const juce::String getApplicationName() override { return "MorphFX"; }
    const juce::String getApplicationVersion() override { return JucePlugin_VersionString; }
    bool moreThanOneInstanceAllowed() override { return true; }

    void anotherInstanceStarted (const juce::String&) override {}

    void initialise (const juce::String&) override
    {
        juce::PropertiesFile::Options options;
        options.applicationName = "MorphFX";
        options.filenameSuffix = ".settings";
        options.folderName = "";
        options.osxLibrarySubFolder = "Application Support";
        m_properties.setStorageParameters (options);

        auto* settings = m_properties.getUserSettings();
        if (settings == nullptr)
        {
            return;
        }

        m_window = std::make_unique<StandaloneWindow> (*settings);
        m_window->setVisible (true);
        m_window->openAudioDeviceSoon();
    }

    void shutdown() override
    {
        m_window = nullptr;
        m_properties.saveIfNeeded();
    }

    void systemRequestedQuit() override { quit(); }

private:
    juce::ApplicationProperties m_properties;
    std::unique_ptr<StandaloneWindow> m_window;
};

} // namespace

// The hook juce_audio_plugin_client_Standalone.cpp calls when
// JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP is set.
juce::JUCEApplicationBase* juce_CreateApplication()
{
    return new StandaloneApplication();
}
