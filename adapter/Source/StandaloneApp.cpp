#include <juce_audio_utils/juce_audio_utils.h>

#include <memory>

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
constexpr int kCloseWindow = 2;
/// The editor's own top margin: the strip a press can move the frame-less window by.
constexpr int kDragStrip = 8;

class StandaloneWindow final : public juce::DocumentWindow
{
public:
    explicit StandaloneWindow (juce::PropertySet& settings)
        : DocumentWindow ("MorphFX",
                          juce::LookAndFeel::getDefaultLookAndFeel().findColour (
                              juce::ResizableWindow::backgroundColourId),
                          juce::DocumentWindow::minimiseButton | juce::DocumentWindow::closeButton),
          m_settings (settings)
    {
        // 6.2: the window has to be 768 px tall on screen, and every frame spends some of it -
        // the window's own title bar was 26 px, the system one 36. So it has neither: the
        // editor is the whole window, 620x768, with no border. What the bar gave is at the
        // edges: the 8 px strip along the top (or Alt-drag anywhere) moves it, and Ctrl+W,
        // Alt+F4 or the right-click menu closes it.
        setUsingNativeTitleBar (false);
        setTitleBarHeight (0);
        setResizable (false, false);

        restoreState();

        // The plugin has an editor of its own, so there is no generic one to fall back to.
        if (auto* editor = m_processor->createEditorIfNeeded())
        {
            setContentOwned (editor, true);
            editor->addMouseListener (this, true);
            centreWithSize (getWidth(), getHeight());
        }
    }

    /// No 1 px border: ResizableWindow's own would make the window 770 tall.
    juce::BorderSize<int> getBorderThickness() const override { return {}; }

    ~StandaloneWindow() override
    {
        m_deviceManager.removeAudioCallback (&m_player);

        saveState();
        saveAudioSetup();

        // The processor owns the editor and still points at it, so it is told before the
        // content component - which owns the component itself - is deleted.
        if (auto* editor = m_processor->getActiveEditor())
        {
            m_processor->editorBeingDeleted (editor);
        }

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
    /// gave live here: a right-click opens the menu at the pointer, and a press in the top
    /// strip - the editor's own 8 px margin - or anywhere with Alt held starts a move.
    void mouseDown (const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            openOptionsMenu (event.getScreenPosition());
            return;
        }

        const int y = event.getEventRelativeTo (this).y;
        if (y < kDragStrip || event.mods.isAltDown() || event.mods.isMiddleButtonDown())
        {
            m_dragging = true;
            m_dragOffset = event.getScreenPosition() - getScreenPosition();
        }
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
        m_deviceManager.addAudioCallback (&m_player);

        auto savedSetup = m_settings.getXmlValue ("audioSetup");
        m_deviceManager.initialise (m_processor->getMainBusNumInputChannels(),
                                    m_processor->getMainBusNumOutputChannels(),
                                    savedSetup.get(),
                                    true,
                                    {},
                                    nullptr);

        // What the effect hears is the opened device, not the names that were saved, so the
        // opening is written down before the player is attached.
        logDevice();

        // After the device is running: the player reads the sample rate and block size from it,
        // and its callback asserts that a device is current.
        m_player.setProcessor (m_processor.get());
    }

    /// Writes what was opened next to the application, so a silent input has an answer: the
    /// device, its two names, and the channels that are actually live.
    void logDevice()
    {
        const auto file = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                              .getSiblingFile ("MorphFX-standalone.log");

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

        text << "effect: " << m_processor->getMainBusNumInputChannels() << " in, "
             << m_processor->getMainBusNumOutputChannels() << " out\n";

        file.appendText (text);
    }

    /// Opens at a point when a click asked for it, and against the window when Ctrl+, did.
    void openOptionsMenu (juce::Point<int> at = {})
    {
        juce::PopupMenu menu;
        menu.addItem (kAudioSettings, "Audio/MIDI Settings...");
        menu.addSeparator();
        menu.addItem (kCloseWindow, "Close window");

        auto options = juce::PopupMenu::Options().withTargetComponent (this);
        if (at != juce::Point<int>())
        {
            options = options.withTargetScreenArea (juce::Rectangle<int> (at.x, at.y, 1, 1));
        }

        menu.showMenuAsync (options,
                            [safe = juce::Component::SafePointer<StandaloneWindow> (this)] (int result) {
                                if (safe == nullptr)
                                {
                                    return;
                                }

                                if (result == kAudioSettings)
                                {
                                    safe->showAudioSettings();
                                }
                                else if (result == kCloseWindow)
                                {
                                    juce::JUCEApplicationBase::quit();
                                }
                            });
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

    /// The device that is actually open, written in the shape AudioDeviceManager reads back.
    /// Its own createStateXml() returns nothing until a setup has been chosen explicitly, so a
    /// first run - which opens whatever the default device is - would never be remembered.
    void saveAudioSetup()
    {
        auto* device = m_deviceManager.getCurrentAudioDevice();
        if (device == nullptr)
        {
            return; // Nothing open: leave whatever was saved last time alone.
        }

        const auto setup = m_deviceManager.getAudioDeviceSetup();

        juce::XmlElement xml ("DEVICESETUP");
        xml.setAttribute ("deviceType", m_deviceManager.getCurrentAudioDeviceType());
        xml.setAttribute ("audioOutputDeviceName", setup.outputDeviceName);
        xml.setAttribute ("audioInputDeviceName", setup.inputDeviceName);
        xml.setAttribute ("audioDeviceRate", device->getCurrentSampleRate());
        xml.setAttribute ("audioDeviceBufferSize", device->getCurrentBufferSizeSamples());
        xml.setAttribute ("audioDeviceInChans", setup.inputChannels.toString (2));
        xml.setAttribute ("audioDeviceOutChans", setup.outputChannels.toString (2));

        m_settings.setValue ("audioSetup", &xml);
    }

    juce::PropertySet& m_settings;
    std::unique_ptr<juce::AudioProcessor> m_processor{
        std::unique_ptr<juce::AudioProcessor> (createPluginFilter())};
    juce::AudioDeviceManager m_deviceManager;
    juce::AudioProcessorPlayer m_player;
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
