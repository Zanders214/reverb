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

    The DECAY meter is the tail's envelope over time, from the same numbers the
    engine runs on: 30 columns, each a moment after a sound, from 0 (left) to the
    meter's window (right). Nothing comes out until PRE-DELAY has passed (those
    columns stay at the floor); then each column is as tall as the tail's level
    at that moment, falling 60 dB over DECAY (on a -60..0 dB scale). FROZEN, it
    never falls. The window is the first of a ladder of round lengths that holds
    PRE-DELAY and DECAY, so the axis always reads in round numbers.

    The columns light from the right up to where the tail's live level sits on
    the envelope: as a tail dies away, the lit part retreats along the decay.

    The LED strip's three lamps follow the design system's rule:
    brightness = 0.2 + 1.6 x intensity (capped at 1), off at zero.
*/
struct ReverbVisualModel
{
    static constexpr int   numColumns  = 30;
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

    /** The moment column `index` stands for, at its centre, in seconds. */
    static float columnSeconds (int index, float window) noexcept
    {
        const int i = std::clamp (index, 0, numColumns - 1);
        return ((float) i + 0.5f) / (float) numColumns * window;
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

    /** A column's height, 0.06..1 of the window: its level on the -60..0 dB scale, over a 6% floor. */
    static float columnHeight (int index, float preDelaySeconds, float decaySeconds, bool frozen) noexcept
    {
        const float window = windowSeconds (preDelaySeconds, decaySeconds);
        const float db = envelopeDb (columnSeconds (index, window), preDelaySeconds, decaySeconds, frozen);
        const float position = std::isfinite (db) ? std::clamp ((db - floorDb) / (0.0f - floorDb), 0.0f, 1.0f) : 0.0f;
        return 0.06f + 0.94f * position;
    }

    /** Whether column `index` is lit by a tail now at `tailDb` dBFS. */
    static bool columnLit (int index, float tailDb, float preDelaySeconds, float decaySeconds, bool frozen) noexcept
    {
        const float window = windowSeconds (preDelaySeconds, decaySeconds);
        const float db = envelopeDb (columnSeconds (index, window), preDelaySeconds, decaySeconds, frozen);
        return tailDb > floorDb && std::isfinite (db) && db > floorDb && db <= tailDb + 1.0e-4f;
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
