#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <cstdint>
#include <vector>

namespace nbridge
{
/**
    Stateful, two-channel sample-rate converter used on the capture thread.

    WASAPI is normally asked to convert directly to the host rate. This class is
    the fallback for drivers/endpoints that only expose a native mix format, and
    it also handles a host rate change without changing pitch or speed.
*/
class AudioResampler
{
public:
    bool configure (double sourceRate, double destinationRate);

    bool isBypass() const noexcept { return bypass; }

    /** Converts interleaved stereo input. The returned pointer remains valid
        until the next call. */
    const float* process (const float* interleavedStereo, uint32_t frames, uint32_t& outputFrames);

private:
    void processAvailable();

    bool configured = false;
    bool bypass = false;
    double ratio = 1.0;

    juce::WindowedSincInterpolator leftInterpolator;
    juce::WindowedSincInterpolator rightInterpolator;

    std::vector<float> stagingLeft;
    std::vector<float> stagingRight;
    std::vector<float> outputLeft;
    std::vector<float> outputRight;
    std::vector<float> outputInterleaved;

    uint32_t stagedFrames = 0;
    uint32_t outputFramesAvailable = 0;
};
} // namespace nbridge
