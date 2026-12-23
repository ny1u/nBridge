#include "AudioMeter.h"
#include "Theme.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>

namespace nbridge
{
AudioMeter::AudioMeter()
{
    setInterceptsMouseClicks (false, false);
}

float AudioMeter::normalise (float linear) noexcept
{
    if (linear <= 1.0e-5f)
        return 0.0f;

    const auto db = juce::Decibels::gainToDecibels (linear, -60.0f);
    return juce::jlimit (0.0f, 1.0f, juce::jmap (db, -60.0f, 0.0f, 0.0f, 1.0f));
}

void AudioMeter::setLevels (float leftLinear, float rightLinear) noexcept
{
    targetLeft = normalise (leftLinear);
    targetRight = normalise (rightLinear);

    const auto smooth = [] (float current, float target)
    {
        return target >= current ? target : current * 0.82f + target * 0.18f;
    };

    displayLeft = smooth (displayLeft, targetLeft);
    displayRight = smooth (displayRight, targetRight);

    if (displayLeft >= peakLeft)
    {
        peakLeft = displayLeft;
        peakHoldLeft = 45;
    }
    else if (--peakHoldLeft <= 0)
    {
        peakLeft = std::max (displayLeft, peakLeft - 0.006f);
    }

    if (displayRight >= peakRight)
    {
        peakRight = displayRight;
        peakHoldRight = 45;
    }
    else if (--peakHoldRight <= 0)
    {
        peakRight = std::max (displayRight, peakRight - 0.006f);
    }
}

void AudioMeter::reset() noexcept
{
    targetLeft = targetRight = 0.0f;
    displayLeft = displayRight = 0.0f;
    peakLeft = peakRight = 0.0f;
    peakHoldLeft = peakHoldRight = 0;
}

void AudioMeter::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const auto labelWidth = 18.0f;
    const auto trackX = labelWidth;
    const auto trackWidth = std::max (0.0f, bounds.getWidth() - labelWidth);
    const auto rowHeight = bounds.getHeight() * 0.5f;
    const auto barHeight = 4.0f;

    const auto drawRow = [&] (float centreY, const juce::String& label,
                              float level, float peak)
    {
        g.setColour (theme::mutedText);
        g.setFont (theme::font (14.0f));
        g.drawText (label,
                    juce::Rectangle<float> (0.0f, centreY - 8.0f, labelWidth, 16.0f),
                    juce::Justification::centredLeft, false);

        const juce::Rectangle<float> track (trackX, centreY - barHeight * 0.5f,
                                            trackWidth, barHeight);
        g.setColour (theme::meterTrack);
        g.fillRoundedRectangle (track, barHeight * 0.5f);

        if (level > 0.0f)
        {
            const auto fillWidth = std::max (barHeight, track.getWidth() * level);
            const auto fill = track.withWidth (std::min (fillWidth, track.getWidth()));
            g.setColour (level > 0.92f ? theme::red : theme::accent);
            g.fillRoundedRectangle (fill, barHeight * 0.5f);
        }

        if (peak > 0.01f)
        {
            const auto peakX = track.getX() + track.getWidth() * peak;
            g.setColour (theme::accentBright);
            g.fillRoundedRectangle (peakX - 1.0f, track.getY() - 1.0f,
                                    2.0f, track.getHeight() + 2.0f, 1.0f);
        }
    };

    drawRow (rowHeight * 0.5f, "L", displayLeft, peakLeft);
    drawRow (rowHeight * 1.5f, "R", displayRight, peakRight);
}
} // namespace nbridge
