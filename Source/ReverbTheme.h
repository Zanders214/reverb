#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>

#include "ReverbSpaces.h"
#include "Zanders/ZandersTheme.h"

/**
    Reverb's names for the Zanders Plugins Designs tokens (see Zanders/):
    what each signal colour means in Reverb, read from the theme showing now
    (light or dark), plus the font helpers and value formatters.

    Each LED colour has one meaning here and is used for nothing else:
    green is the input level, red the tail (the reverb's own sound), blue the
    output level. Amber keeps its house meaning: a key's lamp is on.
*/
namespace Reverb
{
    /** The faceplate's design size at 1x. The editor and the overlays on it (the
        presets panel, the prompts) all scale from its width. */
    namespace Face
    {
        inline constexpr float designWidth  = 820.0f;
        inline constexpr float designHeight = 575.0f;
    }

    namespace Palette
    {
        inline const Zanders::Theme& t() { return Zanders::theme(); }

        inline juce::Colour input()  { return t().led.green; }
        inline juce::Colour tail()   { return t().led.red; }
        inline juce::Colour output() { return t().led.blue; }
    }

    /** Legends (Barlow Condensed) and readouts (IBM Plex Mono); see Zanders::Fonts. */
    namespace Fonts
    {
        inline juce::Font sans (float height, bool bold = false, float letterSpacingEm = 0.0f)
        {
            return Zanders::Fonts::legend (height, bold, letterSpacingEm);
        }

        inline juce::Font mono (float height, float letterSpacingEm = 0.0f)
        {
            return Zanders::Fonts::readout (height, letterSpacingEm);
        }
    }

    namespace Format
    {
        /** 0..1 as an integer percentage, e.g. "73%". */
        inline juce::String percent (float x)
        {
            return juce::String (juce::roundToInt (x * 100.0f)) + "%";
        }

        /** Decibels with one decimal and a sign when positive: "+3.5 dB", "0.0 dB", "-12.0 dB". */
        inline juce::String decibels (float db)
        {
            const float shown = std::abs (db) < 0.05f ? 0.0f : db;
            return (shown > 0.0f ? "+" : "") + juce::String (shown, 1) + " dB";
        }

        /** A time: "850 ms", "2.40 s", "12.0 s". */
        inline juce::String seconds (float s) { return ReverbSpaces::formatSeconds (s).data(); }

        /** Milliseconds, whole: "20 ms". */
        inline juce::String milliseconds (float ms) { return juce::String (juce::roundToInt (ms)) + " ms"; }

        /** A frequency: "80 Hz", "8.0 kHz". */
        inline juce::String hertz (float hz) { return ReverbSpaces::formatHz (hz).data(); }
        inline juce::String multiplier (float x) { return ReverbSpaces::formatMultiplier (x).data(); }

        /** A meter's level: decibels, or "-INF" below -60 dBFS. */
        inline juce::String level (float linear)
        {
            if (linear < 0.001f)
                return "-INF";
            return juce::String (20.0f * std::log10 (linear), 1) + " dB";
        }
    }
}
