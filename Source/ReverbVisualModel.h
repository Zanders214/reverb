#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>

#include "ReverbSpaces.h"

/**
    ReverbVisualModel: the numbers behind the editor's tank and meters,
    framework-free.

    The tank is a steel plate on springs behind glass, as in a plate reverb.
    The damper unrolls over it from the right: DECAY rolls it up (a longer
    tail), so at the shortest DECAY it covers the whole plate (perforated, it
    still shows the plate ringing under it) and at the longest none. Above
    the plate a row of 24 red LEDs shows what the plate is ringing with now,
    lowest band on the left: the reverb's own sound in 24 bands from 20 Hz to
    20 kHz, tilted 3 dB an octave about 1 kHz, as analysers do, so a sound with
    as much in every octave (pink) lights them evenly, and shown from -72 to -6
    dBFS.

    The signal LEDs follow the design system's rule: brightness = 0.2 + 1.6 x
    intensity (capped at 1), off at zero.
*/
struct ReverbVisualModel
{
    static constexpr float ledFloorDb  = -48.0f;   // the level LEDs are dark below this

    // ---- The tank ----------------------------------------------------------------

    /** The DECAY lever's marked times, in seconds. */
    static constexpr std::array<float, 7> decayMarks { 0.2f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 20.0f };

    /** A mark's label: "0.2", "1", "20 s" (the last says its unit). */
    static std::string markLabel (float seconds)
    {
        std::array<char, 16> text {};
        if (seconds < 1.0f)
            std::snprintf (text.data(), text.size(), "%.1f", (double) seconds);
        else
            std::snprintf (text.data(), text.size(), "%d", (int) std::lround (seconds));
        return std::string (text.data()) + (seconds >= decayMarks.back() ? " s" : "");
    }

    static constexpr float maxCover = 1.0f;    // at the shortest DECAY the damper reaches the plate's far edge

    /** How much of the plate the damper covers, 0..1, for the DECAY lever at
        `position` (0..1 along its travel): all the way left, it covers the most. */
    static float damperCover (float position) noexcept
    {
        return (1.0f - std::clamp (position, 0.0f, 1.0f)) * maxCover;
    }

    /** How far the plate swings, in px at 1x, for the tail's LED intensity (0..1). */
    static float plateSwing (float tailIntensity) noexcept
    {
        return 1.6f * std::clamp (tailIntensity, 0.0f, 1.0f);
    }

    // ---- The plate's LEDs ----------------------------------------------------------

    static constexpr int   numBands  = 24;
    static constexpr float lowestHz  = 20.0f;
    static constexpr float highestHz = 20000.0f;

    static constexpr float displayFloorDb = -72.0f;   // an LED is dark here...
    static constexpr float displayTopDb   = -6.0f;    // ...and fully lit here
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
        const double lo = bandEdgeHz (band);
        const double hi = bandEdgeHz (band + 1);
        const int first = std::max (1, (int) std::ceil (lo / binHz));
        if (const int last = std::min (numBins - 1, (int) std::floor (hi / binHz)); first <= last)
        {
            float sum = 0.0f;
            for (int i = first; i <= last; ++i)
                sum += binPower[i];
            return sum;
        }
        const double at = std::clamp ((double) bandHz (band) / binHz, 0.0, (double) (numBins - 1));
        const int    i0 = std::min ((int) at, numBins - 2);
        const auto   f  = (float) (at - (double) i0);
        return binPower[i0] + f * (binPower[i0 + 1] - binPower[i0]);
    }

    /** A band's level shown after `seconds`: it jumps up to a louder `db` and falls
        at most 120 dB a second, so it doesn't flicker but still shows a tail truly. */
    static float release (float shownDb, float db, float seconds) noexcept
    {
        return std::max (db, std::max (shownDb - fallDbPerSecond * std::max (0.0f, seconds), displayFloorDb - 6.0f));
    }

    /** A band's LED brightness, 0..1: its (tilted) level on the -72..-6 dBFS scale. */
    static float bandLevel (float db) noexcept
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
