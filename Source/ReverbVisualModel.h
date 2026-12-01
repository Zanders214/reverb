#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

#include "ReverbSpaces.h"

/**
    ReverbVisualModel: the numbers behind the editor's meters, framework-free.

    The waterfall is the tail over time, from the same numbers the engine runs
    on: each row a moment after a sound, from 0 (the back row) to the meter's
    window (the front row). Nothing comes out until PRE-DELAY has passed (those
    rows stay empty); then the tail falls 60 dB over DECAY (on a -60..0 dB
    scale), the highs faster as DAMP takes them, and LOW CUT trims the lows.
    FROZEN, it never falls. The window is the first of a ladder of round lengths
    that holds PRE-DELAY and DECAY, so the axis always reads in round numbers.

    The rows light from the front (the latest) back to where the tail's live
    level sits on its envelope: as a tail dies away, the lit part retreats
    along the decay, towards you.

    The LED strip's three lamps follow the design system's rule:
    brightness = 0.2 + 1.6 x intensity (capped at 1), off at zero.
*/
struct ReverbVisualModel
{
    static constexpr float floorDb     = -60.0f;   // the envelope's scale: 60 dB, DECAY's definition
    static constexpr float ledFloorDb  = -48.0f;   // the level LEDs are dark below this
    static constexpr float silenceDb   = -std::numeric_limits<float>::infinity();

    static constexpr std::array<float, 10> windows { 0.4f, 0.8f, 1.2f, 2.0f, 4.0f, 6.0f, 8.0f, 12.0f, 16.0f, 24.0f };

    /** The meter's window, in seconds: the shortest on the ladder that holds the whole tail. */
    static float windowSeconds (float preDelaySeconds, float decaySeconds) noexcept
    {
        const float total = std::max (0.0f, preDelaySeconds) + std::max (0.0f, decaySeconds);
        for (const float w : windows)
            if (w >= total - 1.0e-4f)
                return w;
        return windows.back();
    }

    /** The tail's level `t` seconds after a sound, dB under its start (-inf before PRE-DELAY has passed). */
    static float envelopeDb (float t, float preDelaySeconds, float decaySeconds, bool frozen) noexcept
    {
        if (t < preDelaySeconds)
            return silenceDb;
        if (frozen)
            return 0.0f;
        return floorDb * (t - preDelaySeconds) / std::max (decaySeconds, 1.0e-3f);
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
    //
    // The tail's spectrum over time, as rows of LED bars: 40 bands from 20 Hz to
    // 20 kHz (left to right), and 13 moments after a sound, from 0 (the back row)
    // to the meter's window (the front row), so its quarters fall on rows 0, 3, 6,
    // 9 and 12 and read in round numbers (axisLabel).
    //
    // Each band's level is what the engine does to it: the LOW CUT's two one-pole
    // highpasses on the way in, then 60 dB over DECAY, plus what DAMP's one-pole
    // lowpass takes on every pass round the tank (so the highs die sooner, and
    // sooner still in a small space, whose lines are short). FROZEN, nothing falls.

    static constexpr int   numRows     = 13;
    static constexpr int   numBands    = 40;
    static constexpr float lowestHz    = 20.0f;
    static constexpr float highestHz   = 20000.0f;

    struct Waterfall
    {
        int    space           = 1;
        float  decaySeconds    = 2.0f;
        float  preDelaySeconds = 0.02f;
        float  dampHz          = 8000.0f;
        float  lowCutHz        = 80.0f;
        bool   frozen          = false;
        double sampleRate      = 48000.0;
    };

    /** Band `k`'s centre, log-spaced from 20 Hz to 20 kHz. */
    static float bandHz (int k) noexcept
    {
        const float x = (float) std::clamp (k, 0, numBands - 1) / (float) (numBands - 1);
        return lowestHz * std::pow (highestHz / lowestHz, x);
    }

    /** The moment row `i` stands for, in seconds: 0 at the back, the window at the front. */
    static float rowSeconds (int row, float window) noexcept
    {
        return window * (float) std::clamp (row, 0, numRows - 1) / (float) (numRows - 1);
    }

    /** The average of a space's line lengths, in seconds: how often the tail meets DAMP. */
    static float meanLineSeconds (int space) noexcept
    {
        const auto& lines = ReverbSpaces::design (ReverbSpaces::spaceFromIndex (space)).lineMs;
        float sum = 0.0f;
        for (const float ms : lines)
            sum += ms;
        return sum / (float) lines.size() * 0.001f;
    }

    /** What one pass through DAMP's one-pole lowpass takes from `hz`, in dB (>= 0). */
    static float dampLossDb (float hz, float dampHz, double sampleRate) noexcept
    {
        const double a = ReverbSpaces::onePoleCoefficient (dampHz, sampleRate);
        const double c = std::cos (2.0 * 3.14159265358979323846 * std::min ((double) hz, 0.5 * sampleRate) / sampleRate);
        const double power = a * a / (1.0 - 2.0 * (1.0 - a) * c + (1.0 - a) * (1.0 - a));
        return (float) std::max (0.0, -10.0 * std::log10 (std::max (power, 1.0e-12)));
    }

    /** What LOW CUT (two one-pole highpasses) does to `hz`, in dB (<= 0). */
    static float lowCutDb (float hz, float lowCutHz, double sampleRate) noexcept
    {
        const double a = ReverbSpaces::onePoleCoefficient (lowCutHz, sampleRate);
        const double c = std::cos (2.0 * 3.14159265358979323846 * std::min ((double) hz, 0.5 * sampleRate) / sampleRate);
        const double once = (1.0 - a) * (1.0 - a) * (2.0 - 2.0 * c) / (1.0 - 2.0 * (1.0 - a) * c + (1.0 - a) * (1.0 - a));
        return (float) std::min (0.0, 2.0 * 10.0 * std::log10 (std::max (once, 1.0e-12)));
    }

    /** Band `hz`'s level `t` seconds after a sound, dB under the tail's start (-inf before PRE-DELAY has passed). */
    static float waterfallDb (float hz, float t, const Waterfall& w) noexcept
    {
        if (t < w.preDelaySeconds)
            return silenceDb;
        const float cut = lowCutDb (hz, w.lowCutHz, w.sampleRate);
        if (w.frozen)
            return cut;
        const float perSecond = -floorDb / std::max (w.decaySeconds, 1.0e-3f)
                              + dampLossDb (hz, w.dampHz, w.sampleRate) / meanLineSeconds (w.space);
        return cut - perSecond * (t - w.preDelaySeconds);
    }

    /** A bar's height, 0..1: its level on the -60..0 dB scale (0 when silent). */
    static float barHeight (float db) noexcept
    {
        return std::isfinite (db) ? std::clamp ((db - floorDb) / (0.0f - floorDb), 0.0f, 1.0f) : 0.0f;
    }

    /** Whether row `i` is lit by a tail now at `tailDb` dBFS: as the tail dies away,
        the lit rows retreat towards the latest, along DECAY. */
    static bool rowLit (int row, float tailDb, const Waterfall& w) noexcept
    {
        const float window = windowSeconds (w.preDelaySeconds, w.decaySeconds);
        const float db = envelopeDb (rowSeconds (row, window), w.preDelaySeconds, w.decaySeconds, w.frozen);
        return tailDb > floorDb && std::isfinite (db) && db > floorDb && db <= tailDb + 1.0e-4f;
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
