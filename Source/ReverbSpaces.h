#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

/**
    ReverbSpaces: the four spaces and the maths behind the controls, framework-free.

    Each space is the design of the tank (ReverbEngine): the lengths of its eight
    feedback delay lines, of the four allpasses that diffuse the input on its way
    in, and of the allpass inside each line that keeps thickening the echoes as
    they recirculate, plus how hard those allpasses diffuse and how far the lines'
    lengths drift. Short lines make a small space; long ones a big one.

    DECAY is the time the tail takes to fall by 60 dB (RT60), whatever the space:
    each line loses exactly its share of 60 dB per pass (lineGain).
*/
namespace ReverbSpaces
{
    enum class Space { room = 0, hall, plate, chamber };

    inline constexpr int numSpaces = 4;
    inline constexpr std::array<const char*, numSpaces> spaceNames { "ROOM", "HALL", "PLATE", "CHAMBER" };

    inline constexpr int numLines     = 8;
    inline constexpr int numDiffusers = 4;

    struct Design
    {
        std::array<float, numLines>     lineMs;        // the feedback delay lines
        std::array<float, numLines>     loopAllpassMs; // the allpass inside each line
        std::array<float, numDiffusers> diffuserMs;    // the input diffusers, in series
        float diffusion;                               // the input diffusers' coefficient
        float loopDiffusion;                           // the in-loop allpasses' coefficient
        float modulationMs;                            // how far each line's length drifts, peak
    };

    // Lengths are spread so that no two share a common factor at any usual rate,
    // which keeps the echoes from piling up into a metallic ring.
    inline constexpr std::array<Design, numSpaces> designs
    {{
        // ROOM: small and close, dense from the start.
        { { 7.3f, 9.1f, 11.7f, 13.9f, 16.3f, 19.1f, 22.7f, 25.3f },
          { 1.1f, 1.7f, 2.3f, 1.3f, 2.9f, 1.9f, 3.1f, 2.1f },
          { 1.3f, 2.1f, 3.3f, 4.7f }, 0.60f, 0.45f, 0.12f },
        // HALL: big, long lines, a slow swell and a lush drift.
        { { 29.7f, 37.1f, 41.3f, 47.9f, 53.3f, 61.7f, 71.9f, 83.3f },
          { 3.7f, 5.3f, 4.1f, 6.7f, 4.9f, 7.3f, 5.9f, 8.1f },
          { 4.3f, 7.1f, 10.9f, 15.7f }, 0.70f, 0.55f, 0.45f },
        // PLATE: short lines, heavy diffusion: instantly dense and bright.
        { { 11.3f, 13.7f, 17.9f, 21.1f, 24.7f, 29.3f, 33.1f, 37.7f },
          { 2.3f, 3.1f, 2.7f, 3.9f, 3.3f, 4.3f, 3.7f, 4.7f },
          { 0.9f, 1.7f, 2.9f, 4.1f }, 0.75f, 0.65f, 0.25f },
        // CHAMBER: in between, with distinct early echoes.
        { { 17.1f, 21.9f, 26.3f, 31.7f, 36.1f, 41.9f, 47.3f, 53.9f },
          { 1.9f, 2.9f, 2.3f, 3.7f, 2.7f, 4.1f, 3.3f, 4.5f },
          { 2.3f, 3.9f, 6.1f, 8.7f }, 0.62f, 0.40f, 0.20f },
    }};

    inline const Design& design (Space s) noexcept { return designs[(size_t) s]; }

    inline Space spaceFromIndex (int index) noexcept
    {
        return (Space) std::clamp (index, 0, numSpaces - 1);
    }

    /** The longest delay any space needs, in ms, including its drift: what to allocate. */
    inline float longestLineMs() noexcept
    {
        float longest = 0.0f;
        for (const auto& d : designs)
            for (const float ms : d.lineMs)
                longest = std::max (longest, ms + d.modulationMs);
        return longest;
    }

    inline float longestLoopAllpassMs() noexcept
    {
        float longest = 0.0f;
        for (const auto& d : designs)
            for (const float ms : d.loopAllpassMs)
                longest = std::max (longest, ms);
        return longest;
    }

    inline float longestDiffuserMs() noexcept
    {
        float longest = 0.0f;
        for (const auto& d : designs)
            for (const float ms : d.diffuserMs)
                longest = std::max (longest, ms);
        return longest;
    }

    // ---- The controls' ranges ----------------------------------------------------------

    inline constexpr float minDecaySeconds = 0.2f;
    inline constexpr float maxDecaySeconds = 20.0f;
    inline constexpr float maxPreDelayMs   = 250.0f;
    inline constexpr float minDampHz       = 1000.0f;
    inline constexpr float maxDampHz       = 20000.0f;
    inline constexpr float minLowCutHz     = 20.0f;
    inline constexpr float maxLowCutHz     = 1000.0f;

    inline float dbToGain (float db) noexcept   { return std::pow (10.0f, db / 20.0f); }
    inline float gainToDb (float gain) noexcept { return 20.0f * std::log10 (std::max (gain, 1.0e-6f)); }

    /** The gain a line `delaySeconds` long applies on each pass so the tail
        falls by 60 dB in `decaySeconds`. */
    inline float lineGain (float delaySeconds, float decaySeconds) noexcept
    {
        return std::pow (10.0f, -3.0f * delaySeconds / std::max (decaySeconds, 1.0e-3f));
    }

    /** A one-pole lowpass's coefficient for a cutoff of `hz` at `sampleRate`. */
    inline float onePoleCoefficient (float hz, double sampleRate) noexcept
    {
        const double nyquistSafe = std::min ((double) hz, 0.49 * sampleRate);
        return (float) (1.0 - std::exp (-2.0 * 3.14159265358979323846 * nyquistSafe / sampleRate));
    }

    /** DECAY as the host shows it: "850 ms", "2.40 s", "12.0 s". */
    inline std::array<char, 16> formatSeconds (float seconds) noexcept
    {
        std::array<char, 16> text {};
        if (seconds < 1.0f)
            std::snprintf (text.data(), text.size(), "%d ms", (int) std::lround (seconds * 1000.0f));
        else if (seconds < 10.0f)
            std::snprintf (text.data(), text.size(), "%.2f s", (double) seconds);
        else
            std::snprintf (text.data(), text.size(), "%.1f s", (double) seconds);
        return text;
    }

    /** A frequency as the host shows it: "80 Hz", "8.0 kHz". */
    inline std::array<char, 16> formatHz (float hz) noexcept
    {
        std::array<char, 16> text {};
        if (hz < 1000.0f)
            std::snprintf (text.data(), text.size(), "%d Hz", (int) std::lround (hz));
        else
            std::snprintf (text.data(), text.size(), "%.1f kHz", (double) hz / 1000.0);
        return text;
    }
}
