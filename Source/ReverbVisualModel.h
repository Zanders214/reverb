#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>

#include "ReverbSpaces.h"

/**
    ReverbVisualModel: the numbers behind the editor's meters, framework-free.

    The waterfall is a live spectrogram of the reverb's own sound, in 3D: 40
    bands from 20 Hz to 20 kHz (left to right), and 13 rows of time, from now
    (the front row) back to a window ago (the back row). Rows slide back as they
    age, so when a sound stops you watch its tail die away into the distance,
    the highs sooner as DAMP takes them. The window is the first of a ladder of
    round lengths that holds PRE-DELAY and DECAY, so a whole tail fits and the
    axis always reads in round numbers.

    Levels are tilted 3 dB an octave about 1 kHz, as analysers do, so a sound
    with as much in every octave (pink) reads level, and shown from -72 to -6
    dBFS. The LED strip's three lamps follow the design system's rule:
    brightness = 0.2 + 1.6 x intensity (capped at 1), off at zero.
*/
struct ReverbVisualModel
{
    static constexpr float ledFloorDb  = -48.0f;   // the level LEDs are dark below this

    // Every length's quarters are round to a tenth of a second, and each is at
    // most a third longer than the one before, so a tail fills most of the rows.
    static constexpr std::array<float, 17> windows { 0.4f, 0.8f, 1.2f, 1.6f, 2.0f, 2.4f, 2.8f, 3.2f, 4.0f, 4.8f,
                                                     6.0f, 8.0f, 10.0f, 12.0f, 16.0f, 20.0f, 24.0f };

    /** The waterfall's window, in seconds: the shortest on the ladder that holds the whole tail. */
    static float windowSeconds (float preDelaySeconds, float decaySeconds) noexcept
    {
        const float total = std::max (0.0f, preDelaySeconds) + std::max (0.0f, decaySeconds);
        for (const float w : windows)
            if (w >= total - 1.0e-4f)
                return w;
        return windows.back();
    }

    /** The axis label at `k` quarters (0..4) of a window: "0", "0.6", "3", the last with " s". */
    static std::string axisLabel (int k, float window)
    {
        const float t = window * (float) std::clamp (k, 0, 4) / 4.0f;
        std::array<char, 16> text {};
        if (std::abs (t - std::round (t)) < 1.0e-3f)
            std::snprintf (text.data(), text.size(), "%d", (int) std::lround (t));
        else
            std::snprintf (text.data(), text.size(), "%.1f", (double) t);
        return std::string (text.data()) + (k == 4 ? " s" : "");
    }

    // ---- The waterfall -----------------------------------------------------------

    static constexpr int   numRows   = 13;
    static constexpr int   numBands  = 40;
    static constexpr float lowestHz  = 20.0f;
    static constexpr float highestHz = 20000.0f;

    static constexpr float displayFloorDb = -72.0f;   // a bar is empty here...
    static constexpr float displayTopDb   = -6.0f;    // ...and full here
    static constexpr float amberFrom      = 0.7f;     // an LED segment this high up a bar is amber,
    static constexpr float redFrom        = 0.9f;     // and this high up, red
    static constexpr float fallDbPerSecond = 120.0f;  // how fast a band may fall (a hit's flicker, not a tail)

    /** Band `k`'s centre, log-spaced from 20 Hz to 20 kHz. */
    static float bandHz (int k) noexcept
    {
        const float x = (float) std::clamp (k, 0, numBands - 1) / (float) (numBands - 1);
        return lowestHz * std::pow (highestHz / lowestHz, x);
    }

    /** Where band `k` starts (k = numBands: where the last one ends): halfway, on
        a log scale, between its centre and the one below. */
    static float bandEdgeHz (int k) noexcept
    {
        const float x = ((float) std::clamp (k, 0, numBands) - 0.5f) / (float) (numBands - 1);
        return lowestHz * std::pow (highestHz / lowestHz, x);
    }

    /** The analyser's tilt at `hz`: +3 dB an octave above 1 kHz, -3 below. */
    static float tiltDb (float hz) noexcept
    {
        return 3.0f * std::log2 (std::max (hz, 1.0f) / 1000.0f);
    }

    /** A band's power from a spectrum's bins (amplitude squared, bin `i` at
        i x binHz): the sum of the bins inside the band or, for a band narrower
        than a bin, the power at its centre, read between the two bins round it. */
    static float bandPower (const float* binPower, int numBins, double binHz, int band) noexcept
    {
        const double lo = bandEdgeHz (band), hi = bandEdgeHz (band + 1);
        const int first = std::max (1, (int) std::ceil (lo / binHz));
        const int last  = std::min (numBins - 1, (int) std::floor (hi / binHz));
        if (first <= last)
        {
            float sum = 0.0f;
            for (int i = first; i <= last; ++i)
                sum += binPower[i];
            return sum;
        }
        const double at = std::clamp ((double) bandHz (band) / binHz, 0.0, (double) (numBins - 1));
        const int    i0 = std::min ((int) at, numBins - 2);
        const float  f  = (float) (at - (double) i0);
        return binPower[i0] + f * (binPower[i0 + 1] - binPower[i0]);
    }

    /** A band's level shown after `seconds`: it jumps up to a louder `db` and falls
        at most 120 dB a second, so it doesn't flicker but still shows a tail truly. */
    static float release (float shownDb, float db, float seconds) noexcept
    {
        return std::max (db, std::max (shownDb - fallDbPerSecond * std::max (0.0f, seconds), displayFloorDb - 6.0f));
    }

    /** A bar's height, 0..1: its (tilted) level on the -72..-6 dBFS scale. */
    static float barHeight (float db) noexcept
    {
        return std::isfinite (db) ? std::clamp ((db - displayFloorDb) / (displayTopDb - displayFloorDb), 0.0f, 1.0f) : 0.0f;
    }

    /** A level LED's intensity, 0 at -48 dBFS and below to 1 at 0 dBFS. */
    static float levelIntensity (float db) noexcept
    {
        return std::clamp ((db - ledFloorDb) / (0.0f - ledFloorDb), 0.0f, 1.0f);
    }

    /** An LED's brightness for an intensity: off at zero, else 0.2 + 1.6 x, capped at 1. */
    static float ledLevel (float intensity) noexcept
    {
        return intensity <= 0.0f ? 0.0f : std::min (1.0f, 0.2f + 1.6f * intensity);
    }

    /** A meter's level after a frame of `seconds`: it jumps up to a louder
        `peak` and falls at 20 dB a second (both linear amplitudes). */
    static float fall (float shown, float peak, float seconds) noexcept
    {
        const float fallen = shown * ReverbSpaces::dbToGain (-20.0f * std::max (0.0f, seconds));
        return std::max (peak, fallen < 1.0e-5f ? 0.0f : fallen);
    }
};
