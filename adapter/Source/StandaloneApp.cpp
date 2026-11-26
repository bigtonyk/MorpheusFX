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
        setTitleBarButtonsRequired (juce::DocumentWindow::minimiseButton
                                        | juce::DocumentWindow::closeButton,
                                    false);

        juce::Component::addAndMakeVisible (m_options);
        m_options.onClick = [this] { openOptionsMenu(); };

        restoreState();

        // The plugin has an editor of its own, so there is no generic one to fall back to.
        if (auto* editor = m_processor->createEditorIfNeeded())
        {
            setContentOwned (editor, true);
            setResizable (editor->isResizable(), false);
            centreWithSize (getWidth(), getHeight());
        }
    }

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

    void resized() override
    {
        DocumentWindow::resized();
        m_options.setBounds (8, 6, 60, getTitleBarHeight() - 8);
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

        // After the device is running: the player reads the sample rate and block size from it,
        // and its callback asserts that a device is current.
        m_player.setProcessor (m_processor.get());
    }

    void openOptionsMenu()
    {
        juce::PopupMenu menu;
        menu.addItem (kAudioSettings, "Audio/MIDI Settings...");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (m_options),
                            [safe = juce::Component::SafePointer<StandaloneWindow> (this)] (int result) {
                                if (safe != nullptr && result == kAudioSettings)
                                {
                                    safe->showAudioSettings();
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
    juce::TextButton m_options{"Options"};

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
