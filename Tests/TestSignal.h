#pragma once
#include <cmath>
#include <numbers>
#include <vector>

namespace nbridge_test
{
inline std::vector<float> generateSine (double rate, int frames, double frequency)
{
    std::vector<float> result (static_cast<size_t> (frames) * 2);
    for (int i = 0; i < frames; ++i)
    {
        const auto sample = static_cast<float> (0.5 * std::sin (2.0 * std::numbers::pi
                                                                 * frequency * i / rate));
        result[static_cast<size_t> (i) * 2] = sample;
        result[static_cast<size_t> (i) * 2 + 1] = sample;
    }
    return result;
}
}
