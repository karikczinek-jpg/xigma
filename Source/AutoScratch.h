#pragma once
#include "Resample.h"

/** Chop finder and generative scratch composer. Offline: never called on the audio thread. */
namespace autoscratch
{
    constexpr int kPads = 16;
    struct Chop { double start, end; };

    /** Transient detection. variation 0 = the strongest hits; other values pick a different set. */
    inline std::vector<Chop> findChops (const Sample& s, juce::int64 variation)
    {
        const int hop = 256, n = s.length();
        const float* l = s.level[0].getReadPointer (0);
        const float* r = s.level[0].getReadPointer (1);
        std::vector<float> loud;
        for (int i = 0; i + hop <= n; i += hop)
        {
            float e = 0.0f, prev = i > 0 ? l[i - 1] + r[i - 1] : 0.0f;
            for (int k = i; k < i + hop; ++k)
            {
                const float m = l[k] + r[k], d = m - prev; // difference favours attacks
                prev = m;
                e += 0.3f * m * m + d * d;
            }
            loud.push_back (std::log (1.0e-4f + std::sqrt (e / hop)));
        }

        struct Hit { double time; float score; };
        std::vector<Hit> hits;
        const int size = (int) loud.size();
        auto rise = [&] (int i) { return juce::jmax (0.0f, loud[(size_t) i] - (i > 0 ? loud[(size_t) i - 1] : std::log (1.0e-4f))); };
        for (int i = 0; i < size; ++i)
        {
            const float v = rise (i);
            if (v < 0.35f) continue;
            bool peak = true;
            for (int k = juce::jmax (0, i - 8); k <= juce::jmin (size - 1, i + 8); ++k)
                if (rise (k) > v || (k < i && juce::exactlyEqual (rise (k), v))) peak = false;
            if (peak)
                hits.push_back ({ juce::jmax (0, i * hop - hop / 2) / s.rate, v * (loud[(size_t) juce::jmin (size - 1, i + 2)] + 10.0f) });
        }

        juce::Random rng (variation);
        if (variation != 0)
            for (auto& h : hits) h.score *= 0.3f + rng.nextFloat();
        std::sort (hits.begin(), hits.end(), [] (const Hit& a, const Hit& b) { return a.score > b.score; });

        std::vector<double> starts;
        for (const auto& h : hits)
        {
            bool clear = true;
            for (double t : starts) clear = clear && std::abs (t - h.time) > 0.12;
            if (clear && h.time < s.seconds() - 0.05) starts.push_back (h.time);
            if ((int) starts.size() == kPads) break;
        }
        // Smooth material has few transients: fill the pads with even cuts instead.
        for (int i = 0; (int) starts.size() < 4 && i < 8; ++i)
        {
            const double t = s.seconds() * i / 8.0;
            bool clear = true;
            for (double x : starts) clear = clear && std::abs (x - t) > 0.05;
            if (clear) starts.push_back (t);
        }
        std::sort (starts.begin(), starts.end());

        std::vector<Chop> chops;
        for (size_t i = 0; i < starts.size(); ++i)
            chops.push_back ({ starts[i], i + 1 < starts.size() ? starts[i + 1] : s.seconds() });
        return chops;
    }

    /** One bar, composed stroke by stroke: timing, distance, hand curve, cuts and chop are all drawn fresh. */
    inline juce::AudioBuffer<float> compose (const Sample& s, const std::vector<Chop>& chops, double bpm, juce::int64 seed)
    {
        const double beat = 60.0 / juce::jlimit (40.0, 220.0, bpm);
        juce::Random rng (seed);
        juce::AudioBuffer<float> out (2, juce::roundToInt (4.0 * beat * s.rate));
        out.clear();
        if (chops.empty()) return out;

        const double lengths[] { 0.25, 0.25, 0.5, 0.5, 0.5, 0.75, 1.0, 1.0 / 3.0, 1.0 / 6.0 }; // beats
        auto pick = [&] { return chops[(size_t) rng.nextInt ((int) chops.size())]; };
        Chop chop = pick();
        double at = 0.0, offset = 0.0; // beats into the bar, seconds into the chop
        bool forward = true;
        int done = 0;

        while (done < out.getNumSamples())
        {
            if (at > 0.0 && rng.nextFloat() < 0.18f) { chop = pick(); offset = 0.0; forward = true; }

            double len = lengths[rng.nextInt (juce::numElementsInArray (lengths))];
            len = juce::jmin (len, 4.0 - at);
            const bool rest = at > 0.0 && len <= 0.25 && rng.nextFloat() < 0.08f;
            const int end = juce::jmin (out.getNumSamples(), juce::roundToInt ((at + len) * beat * s.rate));
            const int count = end - done;

            const double range = juce::jmax (0.02, juce::jmin (chop.end - chop.start, len * beat * 2.2));
            if (offset > range * 0.8) forward = false;
            if (offset < range * 0.2) forward = true;
            const double room = forward ? range - offset : offset;
            const double target = offset + (forward ? 1.0 : -1.0) * room * (0.45 + 0.55 * rng.nextDouble());

            const double skew = std::pow (2.0, rng.nextDouble() * 1.4 - 0.7); // early or late push
            const int cuts = rng.nextFloat() < 0.45f ? 0 : 1 + rng.nextInt (4);
            double cutAt[4] {};
            for (int c = 0; c < cuts; ++c) cutAt[c] = (c + 0.5 + 0.5 * (rng.nextDouble() - 0.5)) / cuts;
            const int chirp = rng.nextInt (6); // 0: closes early, 1: opens late, else neither

            double previous = chop.start + offset, fader = 0.0;
            for (int i = 0; i < count; ++i, ++done)
            {
                const double u = (i + 1.0) / count;
                const double shape = 0.5 - 0.5 * std::cos (pi * std::pow (u, skew));
                const double p = chop.start + offset + (target - offset) * shape;
                const double step = (p - previous) * s.rate;
                previous = p;

                bool open = ! rest && ! (chirp == 0 && u > 0.7) && ! (chirp == 1 && u < 0.3);
                for (int c = 0; c < cuts; ++c) open = open && std::abs (u - cutAt[c]) > 0.05;
                fader += juce::jlimit (-1.0, 1.0, (open ? 1.0 : 0.0) - fader) * juce::jmin (1.0, 1.0 / (0.0015 * s.rate) * 2.0);

                const int tail = juce::jmin (i, count - 1 - i);
                const float gain = (float) (fader * juce::jmin (1.0, std::abs (step) / 0.06)) * juce::jmin (1.0f, tail / 48.0f);
                for (int ch = 0; ch < 2; ++ch)
                    out.setSample (ch, done, gain * readSample (s, ch, p, step, false));
            }
            offset = target;
            forward = ! forward;
            at += len;
        }
        return out;
    }

    inline juce::AudioBuffer<float> slice (const Sample& s, Chop c)
    {
        const int a = juce::jlimit (0, s.length() - 1, (int) (c.start * s.rate));
        const int len = juce::jlimit (1, s.length() - a, (int) ((c.end - c.start) * s.rate));
        juce::AudioBuffer<float> out (2, len);
        for (int ch = 0; ch < 2; ++ch) out.copyFrom (ch, 0, s.level[0], ch, a, len);
        const int fade = juce::jmin (64, len / 2);
        out.applyGainRamp (0, fade, 0.0f, 1.0f);
        out.applyGainRamp (len - fade, fade, 1.0f, 0.0f);
        return out;
    }

    inline bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& audio, double rate)
    {
        auto stream = file.createOutputStream();
        if (stream == nullptr) return false;
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), rate, 2, 24, {}, 0));
        if (writer == nullptr) return false;
        stream.release(); // the writer owns it now
        return writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    }
}
