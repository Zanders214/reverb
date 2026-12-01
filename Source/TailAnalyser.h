#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <vector>

#include "ReverbVisualModel.h"
#include "TailScope.h"

/**
    TailAnalyser: the waterfall's data, worked out on the editor's thread from
    the reverb's own sound (TailScope).

    Every 1/60 s of audio it takes the latest 2048 samples (Hann-windowed), runs
    an FFT, and sums the bins into the waterfall's 40 bands (ReverbVisualModel),
    tilted 3 dB an octave: that's the live row. As audio time passes, a copy of
    the live row is pushed onto the history every `rowSeconds`, and the rows in
    between slide back smoothly (phase()). Driven by the audio it reads, so it's
    the same however often the editor asks; but if the host stops calling the
    plug-in altogether, it lets the picture fall to silence by the clock rather
    than freeze on the last sound.
*/
class TailAnalyser
{
public:
    using M = ReverbVisualModel;
    using Spectrum = std::array<float, (size_t) M::numBands>;   // dB, tilted

    static constexpr int order       = 11;
    static constexpr int size        = 1 << order;   // 2048 samples: 43 ms at 48 kHz
    static constexpr int historyRows = M::numRows - 1;

    explicit TailAnalyser (const TailScope& source)
        : scope (source),
          fft (order),
          window ((size_t) size, juce::dsp::WindowingFunction<float>::hann, false),
          frame ((size_t) size * 2, 0.0f),
          binPower ((size_t) size / 2 + 1, 0.0f)
    {
        silent.fill (quietDb);
        live = silent;
        history.fill (silent);
        setSampleRate (48000.0);
    }

    void setSampleRate (double rate)
    {
        sampleRate = rate > 0.0 ? rate : 48000.0;
        hop = juce::jmax (64, juce::roundToInt (sampleRate / 60.0));
    }

    /** Takes in everything the audio thread has written since the last call, with the
        rows `rowSeconds` apart; `nowSeconds` is the clock, for when audio has stopped. */
    void update (double nowSeconds, float rowSeconds)
    {
        rowInterval = juce::jmax (0.01f, rowSeconds);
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
            advance ((float) hop / (float) sampleRate);
        }

        // The host has stopped calling us: let it all fall away by the clock.
        const double sinceAudio = nowSeconds - lastAudioClock;
        if (sinceAudio > stoppedAfterSeconds)
        {
            const auto seconds = (float) juce::jlimit (0.0, 0.1, nowSeconds - juce::jmax (lastClock, lastAudioClock + stoppedAfterSeconds));
            for (auto& db : live)
                db = M::release (db, quietDb, seconds);
            advance (seconds);
        }
        lastClock = nowSeconds;
    }

    /** What the reverb is playing now, per band. */
    const Spectrum& getLive() const noexcept { return live; }
    /** Row `j` of the history: 0 is the newest, historyRows - 1 the oldest. */
    const Spectrum& getRow (int j) const noexcept { return history[(size_t) juce::jlimit (0, historyRows - 1, j)]; }
    /** How far the history has slid towards its next row, 0..1. */
    float getPhase() const noexcept { return juce::jlimit (0.0f, 1.0f, sinceRow / rowInterval); }

    /** Whether any bar has anything in it, now or in the history. */
    bool isShowingSound() const noexcept
    {
        const auto loud = [] (const Spectrum& s)
        {
            return std::any_of (s.begin(), s.end(), [] (float db) { return M::barHeight (db) > 0.0f; });
        };
        return loud (live) || std::any_of (history.begin(), history.end(), loud);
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

    void advance (float seconds)
    {
        sinceRow = juce::jmin (sinceRow + seconds, rowInterval * (float) (historyRows + 1));
        while (sinceRow >= rowInterval)
        {
            std::move_backward (history.begin(), history.end() - 1, history.end());
            history.front() = live;
            sinceRow -= rowInterval;
        }
    }

    const TailScope& scope;
    juce::dsp::FFT fft;
    juce::dsp::WindowingFunction<float> window;
    std::vector<float> frame;
    std::vector<float> binPower;

    Spectrum silent {};
    Spectrum live {};
    std::array<Spectrum, (size_t) historyRows> history {};

    double sampleRate     = 48000.0;
    int    hop            = 800;
    float  rowInterval    = 0.2f;
    float  sinceRow       = 0.0f;
    bool   started        = false;
    std::uint64_t readPosition = 0;
    std::uint64_t lastWritten  = 0;
    double lastAudioClock = 0.0;
    double lastClock      = 0.0;
};
