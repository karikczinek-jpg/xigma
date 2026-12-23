#pragma once
#include "PluginProcessor.h"

namespace
{
    constexpr double pi = juce::MathConstants<double>::pi;

    /** 4-point, 3rd-order Hermite (Catmull-Rom). */
    inline float hermite (float ym1, float y0, float y1, float y2, float t)
    {
        const float c1 = 0.5f * (y1 - ym1);
        const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
        const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
        return ((c3 * t + c2) * t + c1) * t + y0;
    }

    inline float readLevel (const Sample& s, int lvl, int ch, double index0, bool loop)
    {
        const auto& b = s.level[(size_t) lvl];
        const int n = b.getNumSamples();
        const double index = index0 / (double) (1 << lvl);
        const int i = (int) std::floor (index);
        const float* d = b.getReadPointer (ch);
        auto at = [&] (int k)
        {
            if (loop) { k %= n; return d[k < 0 ? k + n : k]; }
            return (k >= 0 && k < n) ? d[k] : 0.0f;
        };
        return hermite (at (i - 1), at (i), at (i + 1), at (i + 2), (float) (index - i));
    }

    /** Picks band-limited copies by read speed and crossfades between them. */
    inline float readSample (const Sample& s, int ch, double seconds, double step, bool loop)
    {
        const double index = seconds * s.rate;
        const double octave = juce::jlimit (0.0, (double) (Sample::kLevels - 1),
                                            std::log2 (juce::jmax (1.0, std::abs (step))));
        const int lo = (int) octave;
        const float f = (float) (octave - lo);
        const float a = readLevel (s, lo, ch, index, loop);
        return f > 0.0f ? a + f * (readLevel (s, lo + 1, ch, index, loop) - a) : a;
    }
}
