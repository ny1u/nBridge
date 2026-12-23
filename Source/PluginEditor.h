#pragma once

#include "PluginProcessor.h"
#include "UI/MainView.h"
#include "UI/Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace nbridge
{
class NBridgeAudioProcessorEditor final : public juce::AudioProcessorEditor
{
public:
    explicit NBridgeAudioProcessorEditor (NBridgeAudioProcessor&);
    ~NBridgeAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    static constexpr int minWidth = 300, minHeight = 520;
    static constexpr int maxWidth = 640, maxHeight = 800;
    static constexpr int defaultWidth = 360, defaultHeight = 640;

    NBridgeAudioProcessor& processor;
    theme::NBridgeLookAndFeel lookAndFeel;
    MainView mainView;
    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NBridgeAudioProcessorEditor)
};
} // namespace nbridge
