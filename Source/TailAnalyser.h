#pragma once

#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <vector>

#include "ReverbVisualModel.h"
#include "TailScope.h"

/**
    TailAnalyser: what the tank's plate is ringing with, worked out on the
    editor's thread from the reverb's own sound (TailScope).

    Every 1/60 s of audio it takes the latest 2048 samples (Hann-windowed), runs
    an FFT, and sums the bins into ReverbVisualModel's 24 bands, tilted 3 dB an
    octave. Driven by the audio it reads, so it's the same however often the
    editor asks; but if the host stops calling the plug-in altogether, it lets
    the bands fall to silence by the clock rather than freeze on the last sound.
*/
class TailAnalyser
{
public:
    using M = ReverbVisualModel;
    using Spectrum = std::array<float, (size_t) M::numBands>;   // dB, tilted

    static constexpr int order = 11;
    static constexpr int size  = 1 << order;   // 2048 samples: 43 ms at 48 kHz

    explicit TailAnalyser (const TailScope& source)
        : scope (source),
          fft (order),
          window ((size_t) size, juce::dsp::WindowingFunction<float>::hann, false),
          frame ((size_t) size * 2, 0.0f),
          binPower ((size_t) size / 2 + 1, 0.0f)
    {
        live.fill (quietDb);
        setSampleRate (48000.0);
    }

    void setSampleRate (double rate)
    {
        sampleRate = rate > 0.0 ? rate : 48000.0;
        hop = juce::jmax (64, juce::roundToInt (sampleRate / 60.0));
    }

    /** Takes in everything the audio thread has written since the last call;
        `nowSeconds` is the clock, for when audio has stopped. */
    void update (double nowSeconds)
    {
        const auto written = scope.getWritten();

        if (! started || written != lastWritten)
        {
            lastWritten = written;
            lastAudioClock = nowSeconds;
        }
        if (! started || readPosition > written)
            readPosition = written;
        started = true;

        // Fallen too far behind (the editor was away): skip to what's still there.
        const auto keep = (std::uint64_t) (TailScope::capacity - (std::size_t) size);
        if (written - readPosition > keep)
            readPosition = written - keep;

        while (written - readPosition >= (std::uint64_t) hop)
        {
            readPosition += (std::uint64_t) hop;
            analyse (readPosition);
        }

        // The host has stopped calling us: let it all fall away by the clock.
        if (nowSeconds - lastAudioClock > stoppedAfterSeconds)
        {
            const auto seconds = (float) juce::jlimit (0.0, 0.1, nowSeconds - juce::jmax (lastClock, lastAudioClock + stoppedAfterSeconds));
            for (auto& db : live)
                db = M::release (db, quietDb, seconds);
        }
        lastClock = nowSeconds;
    }

    /** What the reverb is playing now, per band. */
    const Spectrum& getLive() const noexcept { return live; }

    /** Whether any band's LED is lit. */
    bool isRinging() const noexcept
    {
        return std::any_of (live.begin(), live.end(), [] (float db) { return M::bandLevel (db) > 0.0f; });
    }

private:
    static constexpr float  quietDb = M::displayFloorDb - 6.0f;
    static constexpr double stoppedAfterSeconds = 0.25;

    void analyse (std::uint64_t end)
    {
        scope.read (end, frame.data(), (std::size_t) size);
        std::fill (frame.begin() + size, frame.end(), 0.0f);
        window.multiplyWithWindowingTable (frame.data(), (size_t) size);
        fft.performFrequencyOnlyForwardTransform (frame.data(), true);

        // Amplitude squared, so a full-scale sine reads about 0 dB: a Hann
        // window's peak is a quarter of the frame.
        const float norm = 4.0f / (float) size;
        for (size_t i = 0; i < binPower.size(); ++i)
            binPower[i] = juce::square (frame[i] * norm);

        const double binHz = sampleRate / (double) size;
        const auto seconds = (float) hop / (float) sampleRate;
        for (int band = 0; band < M::numBands; ++band)
        {
            const float power = M::bandPower (binPower.data(), (int) binPower.size(), binHz, band);
            const float db    = 10.0f * std::log10 (power + 1.0e-12f) + M::tiltDb (M::bandHz (band));
            live[(size_t) band] = M::release (live[(size_t) band], db, seconds);
        }
    }

    const TailScope& scope;
    juce::dsp::FFT fft;
    juce::dsp::WindowingFunction<float> window;
    std::vector<float> frame;
    std::vector<float> binPower;

    Spectrum live {};

    double sampleRate     = 48000.0;
    int    hop            = 800;
    bool   started        = false;
    std::uint64_t readPosition = 0;
    std::uint64_t lastWritten  = 0;
    double lastAudioClock = 0.0;
    double lastClock      = 0.0;
};
