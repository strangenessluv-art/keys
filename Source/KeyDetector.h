#pragma once
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <cmath>

struct Key { int root = 0; bool minor = false; };

// Cromagrama + perfiles de Krumhansl: estima la tonalidad de un loop
inline Key detectKey (const juce::AudioBuffer<float>& audio, double sampleRate)
{
    constexpr int order = 14, size = 1 << order;
    juce::dsp::FFT fft (order);
    juce::dsp::WindowingFunction<float> window (size, juce::dsp::WindowingFunction<float>::hann, false);
    std::vector<float> data (size * 2);
    std::array<double, 12> chroma {};

    for (int start = 0; start < audio.getNumSamples(); start += size / 4)
    {
        std::fill (data.begin(), data.end(), 0.0f);
        const int n = juce::jmin (size, audio.getNumSamples() - start);
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            juce::FloatVectorOperations::add (data.data(), audio.getReadPointer (ch, start), n);
        window.multiplyWithWindowingTable (data.data(), size);
        fft.performFrequencyOnlyForwardTransform (data.data());

        for (int bin = 1; bin < size / 2; ++bin)
        {
            const double hz = bin * sampleRate / size;
            if (hz < 55.0 || hz > 2000.0) continue;
            const int midi = (int) std::lround (69.0 + 12.0 * std::log2 (hz / 440.0));
            chroma[(size_t) (midi % 12)] += std::sqrt (data[(size_t) bin]);
        }
    }

    const double major[12] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
    const double minor[12] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };
    double mean = 0; for (auto c : chroma) mean += c / 12.0;

    Key best; double bestScore = -1.0e9;
    for (int mode = 0; mode < 2; ++mode)
    {
        const double* p = mode ? minor : major;
        double pm = 0; for (int i = 0; i < 12; ++i) pm += p[i] / 12.0;
        for (int root = 0; root < 12; ++root)
        {
            double top = 0, a = 0, b = 0;
            for (int i = 0; i < 12; ++i)
            {
                const double x = chroma[(size_t) ((i + root) % 12)] - mean, y = p[i] - pm;
                top += x * y; a += x * x; b += y * y;
            }
            const double score = top / std::sqrt (a * b + 1.0e-12);
            if (score > bestScore) { bestScore = score; best = { root, mode == 1 }; }
        }
    }
    return best;
}
