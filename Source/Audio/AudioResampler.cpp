#include "AudioResampler.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace nbridge
{
namespace
{
constexpr uint32_t stagingCapacity = 1u << 17;
constexpr uint32_t outputCapacity = 1u << 18;
} // namespace

bool AudioResampler::configure (double sourceRate, double destinationRate)
{
    configured = false;
    outputFramesAvailable = 0;
    stagedFrames = 0;

    if (sourceRate <= 0.0 || destinationRate <= 0.0)
        return false;

    ratio = sourceRate / destinationRate;
    bypass = std::abs (ratio - 1.0) < 1.0e-9;

    if (! bypass)
    {
        if (ratio <= 0.0 || ! std::isfinite (ratio))
            return false;

        stagingLeft.assign (stagingCapacity, 0.0f);
        stagingRight.assign (stagingCapacity, 0.0f);
        outputLeft.assign (outputCapacity, 0.0f);
        outputRight.assign (outputCapacity, 0.0f);
        outputInterleaved.assign (static_cast<size_t> (outputCapacity) * 2, 0.0f);
        leftInterpolator.reset();
        rightInterpolator.reset();
    }

    configured = true;
    return true;
}

void AudioResampler::processAvailable()
{
    if (stagedFrames == 0)
        return;

    // Leave a small margin so the interpolator never reads past the staged
    // block. Any unused input is retained for the next capture packet.
    const auto producible = static_cast<uint32_t> (
        std::floor (static_cast<double> (stagedFrames > 8 ? stagedFrames - 8 : 0) / ratio));

    if (producible == 0)
        return;

    const auto requested = std::min (producible, outputCapacity);

    const auto leftUsed = leftInterpolator.process (ratio,
                                                    stagingLeft.data(),
                                                    outputLeft.data(),
                                                    static_cast<int> (requested),
                                                    static_cast<int> (stagedFrames),
                                                    0);
    const auto rightUsed = rightInterpolator.process (ratio,
                                                      stagingRight.data(),
                                                      outputRight.data(),
                                                      static_cast<int> (requested),
                                                      static_cast<int> (stagedFrames),
                                                      0);

    const auto used = static_cast<uint32_t> (std::min (leftUsed, rightUsed));
    const auto produced = requested;

    for (uint32_t frame = 0; frame < produced; ++frame)
    {
        outputInterleaved[static_cast<size_t> (frame) * 2] = outputLeft[frame];
        outputInterleaved[static_cast<size_t> (frame) * 2 + 1] = outputRight[frame];
    }

    outputFramesAvailable = produced;

    if (used > 0 && used < stagedFrames)
    {
        const auto remaining = stagedFrames - used;
        std::memmove (stagingLeft.data(), stagingLeft.data() + used,
                      static_cast<size_t> (remaining) * sizeof (float));
        std::memmove (stagingRight.data(), stagingRight.data() + used,
                      static_cast<size_t> (remaining) * sizeof (float));
        stagedFrames = remaining;
    }
    else if (used >= stagedFrames)
    {
        stagedFrames = 0;
    }
}

const float* AudioResampler::process (const float* interleavedStereo,
                                      uint32_t frames,
                                      uint32_t& outputFrames)
{
    outputFrames = 0;
    outputFramesAvailable = 0;

    if (! configured || interleavedStereo == nullptr || frames == 0)
        return nullptr;

    if (bypass)
    {
        outputFrames = frames;
        return interleavedStereo;
    }

    if (frames > stagingCapacity)
        frames = stagingCapacity;

    if (frames > stagingCapacity - stagedFrames)
    {
        // No real WASAPI packet approaches this size. Reset rather than
        // allocate or overrun the staging buffer on the capture thread.
        stagedFrames = 0;
    }

    for (uint32_t frame = 0; frame < frames; ++frame)
    {
        const auto source = static_cast<size_t> (frame) * 2;
        stagingLeft[stagedFrames + frame] = interleavedStereo[source];
        stagingRight[stagedFrames + frame] = interleavedStereo[source + 1];
    }

    stagedFrames += frames;
    processAvailable();
    outputFrames = outputFramesAvailable;
    return outputFramesAvailable > 0 ? outputInterleaved.data() : nullptr;
}
} // namespace nbridge
