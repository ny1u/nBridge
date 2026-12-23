#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <cstdlib>
#include <iostream>

namespace
{
bool blockIsFinite (const juce::AudioBuffer<float>& buffer)
{
    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
            if (! std::isfinite (buffer.getSample (channel, sample)))
                return false;

    return true;
}

// Optional real-desktop harness. It is used only when
// NBRIDGE_VST3_DRAG_PROBE points at an existing audio file; the normal VST3
// load test remains non-interactive.
class DragProbeWindow final : public juce::DocumentWindow
{
public:
    DragProbeWindow()
        : juce::DocumentWindow ("nBridge VST3 drag probe", juce::Colours::darkgrey, closeButton)
    {
    }

    void closeButtonPressed() override { setVisible (false); }
};
} // namespace

int main (int argc, char** argv)
{
    // The loaded plugin writes global preferences; keep them out of the real
    // user profile during this test.
    const auto settingsFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getChildFile ("nBridgeUserSettings-vst3test.xml");
    settingsFile.deleteFile();
#ifdef _WIN32
    _putenv_s ("NBRIDGE_USER_SETTINGS_FILE", settingsFile.getFullPathName().toRawUTF8());
#else
    setenv ("NBRIDGE_USER_SETTINGS_FILE", settingsFile.getFullPathName().toRawUTF8(), 1);
#endif

    juce::ScopedJuceInitialiser_GUI juceInitialiser;

    const auto dragProbe = juce::SystemStats::getEnvironmentVariable ("NBRIDGE_VST3_DRAG_PROBE", {});
    if (dragProbe.isNotEmpty())
    {
        const auto audio = juce::File (dragProbe);
        if (! audio.existsAsFile())
        {
            std::cout << "FAIL: drag-probe audio file not found: " << dragProbe << "\n";
            return 1;
        }

        juce::ValueTree settings ("NBRIDGE_USER_SETTINGS");
        settings.setProperty ("page", 1, nullptr);
        settings.setProperty ("mediaLastDownloadPath", audio.getFullPathName(), nullptr);
        settings.setProperty ("mediaLastConvertPath", audio.getFullPathName(), nullptr);
        settings.setProperty ("mediaImportDir", audio.getParentDirectory().getFullPathName(), nullptr);
        settings.setProperty ("mediaOutDir", audio.getParentDirectory().getFullPathName(), nullptr);
        if (const auto xml = settings.createXml())
            settingsFile.replaceWithText (xml->toString());
    }

    const juce::String path = argc > 1
        ? juce::String::fromUTF8 (argv[1])
        : juce::String ("C:\\Program Files\\Common Files\\VST3\\nBridge.vst3");

    if (! juce::File (path).exists())
    {
        std::cout << "FAIL: plugin bundle not found: " << path << "\n";
        return 1;
    }

    const auto moduleInfo = juce::File (path).getChildFile ("Contents/Resources/moduleinfo.json")
                                 .loadFileAsString();
    if (! moduleInfo.contains ("\"Fx\"") || ! moduleInfo.contains ("\"Generator\""))
    {
        std::cout << "FAIL: VST3 must advertise Fx|Generator so hosts keep an "
                     "input-independent capture source processing\n";
        return 1;
    }

    juce::AudioPluginFormatManager formats;
    formats.addDefaultFormats();

    juce::VST3PluginFormat vst3;
    juce::OwnedArray<juce::PluginDescription> descriptions;
    vst3.findAllTypesForFile (descriptions, path);

    if (descriptions.isEmpty())
    {
        std::cout << "FAIL: no plugin type was found in " << path << "\n";
        return 1;
    }

    const auto& description = *descriptions[0];
    std::cout << "Found: " << description.name
              << " (" << description.manufacturerName << " "
              << description.version << ")\n";

    if (description.name != "nBridge" || description.manufacturerName != "ny1u")
    {
        std::cout << "FAIL: expected plugin \"nBridge\" by manufacturer \"ny1u\", got \""
                  << description.name << "\" by \"" << description.manufacturerName << "\"\n";
        return 1;
    }

    juce::String error;
    auto instance = formats.createPluginInstance (description, 48000.0, 512, error);
    if (instance == nullptr)
    {
        std::cout << "FAIL: could not instantiate the VST3: " << error << "\n";
        return 1;
    }

    std::cout << "Instantiated: " << instance->getName()
              << ", inputs: " << instance->getTotalNumInputChannels()
              << ", outputs: " << instance->getTotalNumOutputChannels()
              << "\n";

    if (instance->getTotalNumOutputChannels() != 2)
    {
        std::cout << "FAIL: expected a stereo output\n";
        return 1;
    }

    instance->prepareToPlay (48000.0, 512);

    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;

    // Silence in, silence out: no capture has been started yet.
    buffer.clear();
    instance->processBlock (buffer, midi);

    if (! blockIsFinite (buffer))
    {
        std::cout << "FAIL: processBlock produced a non-finite sample\n";
        return 1;
    }

    // Parameter round trip through the host-facing APVTS.
    const auto parameters = instance->getParameters();
    juce::AudioProcessorParameter* gain = nullptr;

    for (auto* parameter : parameters)
    {
        if (parameter->getName (64).containsIgnoreCase ("gain"))
            gain = parameter;
        if (parameter->getName (64).containsIgnoreCase ("mute"))
        {
            std::cout << "FAIL: the removed Mute parameter is still exposed\n";
            return 1;
        }
    }

    if (gain == nullptr)
    {
        std::cout << "FAIL: expected a Gain parameter, got " << parameters.size() << "\n";
        return 1;
    }

    // Export with the previous build, then verify in a separate process so
    // neither the module cache nor the preferences file can mask a regression.
    const bool saveState = argc == 4 && juce::String (argv[2]) == "--save-state";
    const bool loadState = argc == 4 && juce::String (argv[2]) == "--load-state";
    if (loadState)
    {
        juce::MemoryBlock state;
        if (! juce::File (argv[3]).loadFileAsData (state) || state.isEmpty()) return 2;
        instance->setStateInformation (state.getData(), static_cast<int> (state.getSize()));
        if (std::abs (gain->getValue() - 0.375f) > 0.002f) return 3;
    }

    if (auto* editor = instance->createEditorIfNeeded())
    {
        std::cout << "Editor: " << editor->getWidth() << "x" << editor->getHeight() << "\n";

        if (editor->getWidth() != (loadState ? 420 : 360) || editor->getHeight() != (loadState ? 700 : 640))
        {
            std::cout << "FAIL: unexpected editor size\n";
            instance->editorBeingDeleted (editor);
            delete editor;
            return 1;
        }

        if (saveState)
        {
            // JUCE forwards resize events to IPlugView only with a native peer.
            editor->addToDesktop (0);
            editor->setVisible (true);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (150);
            editor->setSize (420, 700);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (150);
            gain->setValueNotifyingHost (0.375f);
            juce::MemoryBlock state;
            instance->getStateInformation (state);
            editor->setVisible (false);
            editor->removeFromDesktop();
            if (state.isEmpty() || ! juce::File (argv[3]).replaceWithData (state.getData(), state.getSize()))
            {
                instance->editorBeingDeleted (editor);
                delete editor;
                return 4;
            }
        }

        if (dragProbe.isNotEmpty())
        {
            DragProbeWindow window;
            window.setContentNonOwned (editor, true);
            window.setResizable (true, false);
            window.centreWithSize (editor->getWidth(), editor->getHeight() + window.getTitleBarHeight());
            window.setAlwaysOnTop (true);
            window.setVisible (true);
            std::cout << "VST3 drag probe is visible. Close its window to finish." << std::endl;

            while (window.isVisible())
                juce::MessageManager::getInstance()->runDispatchLoopUntil (50);

            window.setContentNonOwned (nullptr, false);
            instance->editorBeingDeleted (editor);
            delete editor;
        }
        else
        {
            instance->editorBeingDeleted (editor);
            delete editor;
        }
    }
    else
    {
        std::cout << "FAIL: the plugin did not create an editor\n";
        return 1;
    }

    instance->releaseResources();
    instance.reset();

    settingsFile.deleteFile();

    std::cout << "VST3 load, processing and editor construction passed\n";
    return 0;
}
