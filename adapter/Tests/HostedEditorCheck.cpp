// Slice 7.2: the editor opened through a host, and the editor's control path. The built VST3
// is loaded through JUCE's host code and createEditor() is called on the hosted instance, as
// a DAW does, to prove the editor view opens at its stated size. A hosted VST3 editor's
// controls live inside the plugin's native view, not in the host's component tree, so the
// host/editor control path is measured on a PluginProcessor and its editor - the same
// processor and PluginEditor the bundle wraps - through the processor's host-facing
// parameter objects: a host write must move the editor's slider, an editor slider write must
// reach the host parameter, and a program pick must move a parameter the host reads.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "CheckSupport.h"
#include "PluginProcessor.h"

#include <cmath>
#include <cstdio>
#include <memory>

namespace {

constexpr double kSampleRate = 48000.0;
constexpr int kBlockSize = 512;

juce::Component* findByID(juce::Component& root, const juce::String& id)
{
    if (root.getComponentID() == id)
    {
        return &root;
    }
    for (juce::Component* const child : root.getChildren())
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
}

juce::AudioProcessorParameter* findByName(juce::AudioProcessor& processor,
                                          const juce::String& name)
{
    for (auto* parameter : processor.getParameters())
    {
        if (parameter->getName(64) == name)
        {
            return parameter;
        }
    }
    return nullptr;
}

void pump(int milliseconds)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil(milliseconds);
}

} // namespace

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    const juce::ScopedJuceInitialiser_GUI juceInit;

    if (argc < 2)
    {
        std::printf("usage: MorphFXHostedEditorCheck <path to MorphFX.vst3>\n");
        return 2;
    }

    const juce::File bundle{juce::String::fromUTF8(argv[1])};
    if (!bundle.exists())
    {
        std::printf("bundle not found: %s\n", bundle.getFullPathName().toRawUTF8());
        return 2;
    }

    juce::AudioPluginFormatManager formats;
    formats.addDefaultFormats();

    juce::String error;
    std::unique_ptr<juce::AudioPluginInstance> plugin =
        MorphFXChecks::instantiate(formats, bundle, kSampleRate, kBlockSize, error);
    if (plugin == nullptr)
    {
        std::printf("LOAD FAILED: %s\n", error.toRawUTF8());
        return 1;
    }
    MorphFXChecks::enableMainBuses(*plugin);
    plugin->prepareToPlay(kSampleRate, kBlockSize);
    std::printf("hosted: %s (%s)\n",
                plugin->getName().toRawUTF8(),
                plugin->getPluginDescription().pluginFormatName.toRawUTF8());

    bool editorCreated = false;
    bool sizeOk = false;
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor(plugin->createEditor());
        editorCreated = editor != nullptr;
        if (editorCreated)
        {
            pump(50);
            const int width = editor->getWidth();
            const int height = editor->getHeight();
            sizeOk = width == 620 && height == 768;
            std::printf("hosted editor: %d x %d%s\n", width, height,
                        sizeOk ? "" : " MISMATCH");
        }
        else
        {
            std::printf("hosted editor: createEditor returned null\n");
        }
    }
    plugin->releaseResources();
    plugin.reset();

    bool controlsOk = false;
    bool syncOk = false;
    bool programOk = false;
    {
        PluginProcessor processor;
        processor.prepareToPlay(kSampleRate, kBlockSize);
        std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());
        if (editor == nullptr)
        {
            std::printf("editor: createEditor returned null\n");
        }
        else
        {
            pump(100);
            auto* const programBox =
                dynamic_cast<juce::ComboBox*>(findByID(*editor, "programChoice"));
            auto* const positionSlider = dynamic_cast<juce::Slider*>(
                findByID(*editor,
                         PluginProcessor::parameterId(MorphFX::ParameterId::MorphPosition)));
            const int programItems = programBox != nullptr ? programBox->getNumItems() : 0;
            controlsOk = programBox != nullptr && positionSlider != nullptr &&
                         programItems == 18;
            std::printf("controls: programChoice=%s (%d rows), Morph Position=%s%s\n",
                        programBox != nullptr ? "yes" : "no", programItems,
                        positionSlider != nullptr ? "yes" : "no",
                        controlsOk ? "" : " MISMATCH");

            if (programBox != nullptr && positionSlider != nullptr)
            {
                juce::AudioProcessorParameter* const hostPosition =
                    findByName(processor, "Morph Position");
                juce::AudioProcessorParameter* const hostDelay =
                    findByName(processor, "A: Delay A");
                if (hostPosition != nullptr)
                {
                    const float start = hostPosition->getValue();
                    const float target = start < 0.5f ? 0.75f : 0.25f;
                    hostPosition->setValueNotifyingHost(target);
                    for (int attempt = 0;
                         attempt < 50 && std::abs(positionSlider->getValue() - target) > 0.005;
                         ++attempt)
                    {
                        pump(20);
                    }
                    const float readByEditor = static_cast<float>(positionSlider->getValue());
                    const bool hostToEditor = std::abs(readByEditor - target) <= 0.005;

                    const float editorTarget = std::abs(target - 0.6f) < 0.01f ? 0.4f : 0.6f;
                    positionSlider->setValue(editorTarget, juce::sendNotificationSync);
                    for (int attempt = 0;
                         attempt < 50 &&
                         std::abs(hostPosition->getValue() - editorTarget) > 0.005;
                         ++attempt)
                    {
                        pump(20);
                    }
                    const float readByHost = hostPosition->getValue();
                    const bool editorToHost = std::abs(readByHost - editorTarget) <= 0.005;
                    syncOk = hostToEditor && editorToHost;
                    std::printf("sync: host->editor %.3f (wanted %.3f), editor->host %.3f "
                                "(wanted %.3f)%s\n",
                                readByEditor, target, readByHost, editorTarget,
                                syncOk ? "" : " MISMATCH");
                }
                else
                {
                    std::printf("sync: Morph Position host parameter not found\n");
                }

                const float delayBefore = hostDelay != nullptr ? hostDelay->getValue() : 0.0f;
                programBox->setSelectedItemIndex(1, juce::sendNotification);
                for (int attempt = 0; attempt < 100; ++attempt)
                {
                    pump(20);
                    if (hostDelay != nullptr &&
                        std::abs(hostDelay->getValue() - delayBefore) > 1.0e-3f)
                    {
                        break;
                    }
                }
                const float delayAfter = hostDelay != nullptr ? hostDelay->getValue() : 0.0f;
                const bool picked = programBox->getSelectedItemIndex() == 1;
                programOk = picked && hostDelay != nullptr &&
                            std::abs(delayAfter - delayBefore) > 1.0e-3f;
                std::printf("program: box picked Slapback=%s, host A delay %.4f -> %.4f%s\n",
                            picked ? "yes" : "no", delayBefore, delayAfter,
                            programOk ? "" : " MISMATCH");
            }
        }
    }

    const bool ok = editorCreated && sizeOk && controlsOk && syncOk && programOk;
    std::printf("RESULT hosted=%s editor=%s controls=%s sync=%s program=%s\n",
                editorCreated ? "ok" : "FAILED", sizeOk ? "ok" : "FAILED",
                controlsOk ? "ok" : "FAILED", syncOk ? "ok" : "FAILED",
                programOk ? "ok" : "FAILED");
    return ok ? 0 : 1;
}
