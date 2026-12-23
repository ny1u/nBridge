#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace nbridge
{
class AudioMeter final : public juce::Component
{
public:
    AudioMeter();

    void setLevels (float leftLinear, float rightLinear) noexcept;
    void reset() noexcept;

    void paint (juce::Graphics&) override;

private:
    static float normalise (float linear) noexcept;

    float targetLeft = 0.0f;
    float targetRight = 0.0f;
    float displayLeft = 0.0f;
    float displayRight = 0.0f;
    float peakLeft = 0.0f;
    float peakRight = 0.0f;
    int peakHoldLeft = 0;
    int peakHoldRight = 0;
};
} // namespace nbridge
