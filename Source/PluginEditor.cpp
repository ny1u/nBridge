#include "PluginEditor.h"

#include "UserSettings.h"

namespace nbridge
{
NBridgeAudioProcessorEditor::NBridgeAudioProcessorEditor (NBridgeAudioProcessor& owner)
    : AudioProcessorEditor (&owner),
      processor (owner),
      mainView (owner)
{
    theme::loadFonts();
    setLookAndFeel (&lookAndFeel);

    addAndMakeVisible (mainView);

    // Read the size before setResizeLimits(): constraining the initial empty
    // component calls resized(), which persists the minimum size to the state.
    // A project keeps its own saved size; otherwise the last used size from the
    // global preferences is the fallback.
    auto savedWidth = static_cast<int> (processor.apvts.state.getProperty ("uiWidth", 0));
    auto savedHeight = static_cast<int> (processor.apvts.state.getProperty ("uiHeight", 0));
    if (savedWidth <= 0)
        savedWidth = user_settings::getInt ("uiWidth", defaultWidth);
    if (savedHeight <= 0)
        savedHeight = user_settings::getInt ("uiHeight", defaultHeight);

    // Resizable editor: the host frame provides edge resizing where it supports
    // VST3 IPlugView::canResize, and JUCE adds a corner grip inside the editor
    // for hosts that do not. Limits keep the layout usable.
    setResizeLimits (minWidth, minHeight, maxWidth, maxHeight);
    setResizable (true, true);
    setSize (juce::jlimit (minWidth, maxWidth, savedWidth),
             juce::jlimit (minHeight, maxHeight, savedHeight));

    setWantsKeyboardFocus (true);
}

NBridgeAudioProcessorEditor::~NBridgeAudioProcessorEditor()
{
    setLookAndFeel (nullptr);

    // Remember the last used size and input gain outside the project. When the
    // host destroys the editor this is the only reliable chance to do it.
    user_settings::setInt ("uiWidth", getWidth());
    user_settings::setInt ("uiHeight", getHeight());
    user_settings::setDouble ("gainDb", static_cast<double> (processor.getCurrentGainDb()));
}

void NBridgeAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);
}

void NBridgeAudioProcessorEditor::resized()
{
    // Scale the design uniformly when both dimensions grow. Extra width or
    // height remains available to the responsive layout and file lists.
    const auto scale = juce::jmax (1.0f, juce::jmin (static_cast<float> (getWidth()) / defaultWidth,
                                                    static_cast<float> (getHeight()) / defaultHeight));
    mainView.setTransform (juce::AffineTransform::scale (scale));
    mainView.setBounds (0, 0, static_cast<int> (std::ceil (getWidth() / scale)), static_cast<int> (std::ceil (getHeight() / scale)));

    // Remember the size with the plugin state (message thread only).
    if (getWidth() > 0 && getHeight() > 0)
    {
        processor.apvts.state.setProperty ("uiWidth", getWidth(), nullptr);
        processor.apvts.state.setProperty ("uiHeight", getHeight(), nullptr);
    }
}
} // namespace nbridge
