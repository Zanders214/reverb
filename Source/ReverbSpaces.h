#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <initializer_list>

/**
    ReverbSpaces: the four spaces and the maths behind the controls, framework-free.

    Each space is the design of the tank (ReverbEngine): its sixteen feedback
    delay lines (spread logarithmically between a shortest and a longest), the
    four allpasses that diffuse the input on its way in, the allpass inside each
    line that keeps thickening the echoes as they recirculate, how far the lines'
    lengths wander, where BASS's crossover sits, and its early reflections.

    The lines are long (25 ms and up) so that even a 20 s tail has enough
    resonances, close enough together, that none rings on its own as a tone:
    the total delay in the loop sets how many there are (Schroeder's rule asks
    for 0.15 x the decay time; together with the drift, 0.6 to 1.9 s covers it).

    DECAY is the time the tail takes to fall by 60 dB (RT60) in the mids,
    whatever the space: each line loses exactly its share of 60 dB per pass
    (lineGain). BASS multiplies that time below the space's crossover; DAMP is
    the frequency where it has halved, and above it the highs die faster still.

    The early reflections are Moorer's measured hall (18 taps over 80 ms, from
    "About this reverberation business", 1979), as it is for HALL, shrunk for
    ROOM and CHAMBER, and left out for PLATE (a plate has none).
*/
namespace ReverbSpaces
{
    enum class Space { room = 0, hall, plate, chamber };

    inline constexpr int numSpaces = 4;
    inline constexpr std::array<const char*, numSpaces> spaceNames { "ROOM", "HALL", "PLATE", "CHAMBER" };

    inline constexpr int numLines     = 16;
    inline constexpr int numDiffusers = 4;

    // ---- Early reflections ----------------------------------------------------------

    /** Moorer's large-hall reflections: when (ms) and how loud, in order. */
    inline constexpr int numEarlyTaps = 18;
    inline constexpr std::array<float, numEarlyTaps> earlyTapMs
        { 4.3f, 21.5f, 22.5f, 26.8f, 27.0f, 29.8f, 45.8f, 48.5f, 57.2f,
          58.7f, 59.5f, 61.2f, 70.7f, 70.8f, 72.6f, 74.1f, 75.3f, 79.7f };
    inline constexpr std::array<float, numEarlyTaps> earlyTapGain
        { 0.841f, 0.504f, 0.490f, 0.379f, 0.380f, 0.346f, 0.289f, 0.272f, 0.192f,
          0.193f, 0.217f, 0.181f, 0.180f, 0.181f, 0.176f, 0.142f, 0.167f, 0.134f };

    /** How a space shapes those reflections. */
    struct Early
    {
        float    timeScale;     // the taps' times, scaled: smaller rooms answer sooner
        unsigned tapMask;       // which taps this space keeps (bit i: tap i); 0: none
        float    gainExponent;  // the gains raised to this: above 1 they fall away faster
        float    nearCutHz;     // the first half of the reflections is lowpassed here,
        float    farCutHz;      // the second half (having bounced further) here
        float    level;         // their level at EARLY 50%, the taps' energy summing to this squared:
                                // set so that, at DECAY 2 s, they carry about 1.5 dB less energy than
                                // the tail in ROOM, 1 dB more in CHAMBER and 6 dB less in HALL
    };

    struct Design
    {
        float shortestLineMs;                          // the sixteen feedback delay lines,
        float longestLineMs;                           // spread logarithmically between
        std::array<float, numDiffusers> diffuserMs;    // the input diffusers, in series
        float diffusion;                               // the input diffusers' coefficient
        float loopDiffusion;                           // the in-loop allpasses' coefficient
        float modulationMs;                            // how far each line's length wanders, peak, at short DECAYs
        float bassCrossoverHz;                         // BASS's decay time applies below this
        Early early;
    };

    inline constexpr unsigned allTaps = (1u << numEarlyTaps) - 1u;
    inline constexpr unsigned taps (std::initializer_list<int> indices)
    {
        unsigned mask = 0;
        for (const int i : indices)
            mask |= 1u << i;
        return mask;
    }

    inline constexpr std::array<Design, numSpaces> designs
    {{
        // ROOM: small and close: the reflections crowd into the first 24 ms, bright.
        { 25.0f, 60.0f, { 1.3f, 2.1f, 3.3f, 4.7f }, 0.60f, 0.35f, 0.12f, 400.0f,
          { 0.30f, taps ({ 0, 1, 3, 5, 6, 7, 8, 11, 13, 17 }), 1.5f, 12000.0f, 7000.0f, 0.75f } },
        // HALL: big, long lines, a slow swell and a lush drift; Moorer's hall as it is.
        { 60.0f, 200.0f, { 4.3f, 7.1f, 10.9f, 15.7f }, 0.70f, 0.45f, 0.20f, 250.0f,
          { 1.00f, allTaps, 1.0f, 8000.0f, 3500.0f, 0.43f } },
        // PLATE: no reflections, heavy diffusion: instantly dense and bright.
        { 30.0f, 100.0f, { 0.9f, 1.7f, 2.9f, 4.1f }, 0.75f, 0.50f, 0.18f, 500.0f,
          { 1.00f, 0u, 1.0f, 12000.0f, 12000.0f, 0.0f } },
        // CHAMBER: in between, with a few distinct early echoes, held up longer.
        { 30.0f, 80.0f, { 2.3f, 3.9f, 6.1f, 8.7f }, 0.62f, 0.35f, 0.15f, 300.0f,
          { 0.75f, taps ({ 0, 1, 5, 6, 8, 11, 12, 17 }), 0.7f, 10000.0f, 5000.0f, 1.00f } },
    }};

    inline const Design& design (Space s) noexcept { return designs[(size_t) s]; }

    inline Space spaceFromIndex (int index) noexcept
    {
        return (Space) std::clamp (index, 0, numSpaces - 1);
    }

    /** Line `i`'s length in ms: the space's shortest to its longest, logarithmically. */
    inline float lineMs (const Design& d, int i) noexcept
    {
        const float t = (float) i / (float) (numLines - 1);
        return d.shortestLineMs * std::pow (d.longestLineMs / d.shortestLineMs, t);
    }

    /** The allpass inside line `i`: 10 to 20% of the line, in a scrambled order. */
    inline float loopAllpassMs (const Design& d, int i) noexcept
    {
        return lineMs (d, i) * (0.10f + 0.10f * (float) ((i * 7) % numLines) / (float) (numLines - 1));
    }

    /** How much further the lines wander at a DECAY: the space's own depth at 2 s
        and below, rising to 2.5 x at 20 s, where the few resonances left need
        smearing the most. */
    inline constexpr float maxModulationScale = 2.5f;
    inline float modulationScale (float decaySeconds) noexcept
    {
        const float t = std::clamp (std::log10 (std::max (decaySeconds, 1.0e-3f) / 2.0f), 0.0f, 1.0f);
        return 1.0f + (maxModulationScale - 1.0f) * t;
    }

    /** The longest delay any space needs, in ms, including its drift: what to allocate. */
    inline float longestLineMs() noexcept
    {
        float longest = 0.0f;
        for (const auto& d : designs)
            longest = std::max (longest, d.longestLineMs + d.modulationMs * maxModulationScale);
        return longest;
    }

    inline float longestLoopAllpassMs() noexcept
    {
        float longest = 0.0f;
        for (const auto& d : designs)
            for (int i = 0; i < numLines; ++i)
                longest = std::max (longest, loopAllpassMs (d, i));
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

    /** The latest reflection any space has, in ms, its right channel's spread included. */
    inline float longestEarlyMs() noexcept
    {
        float longest = 0.0f;
        for (const auto& d : designs)
            longest = std::max (longest, earlyTapMs.back() * d.early.timeScale);
        return longest * 1.05f;
    }

    /** The prime nearest `n` (n itself if it is one): delay lengths that share
        no factor never line their echoes up into a metallic ring. */
    inline int nearestPrime (int n) noexcept
    {
        const auto isPrime = [] (int k)
        {
            if (k < 2)
                return false;
            for (int f = 2; f * f <= k; ++f)
                if (k % f == 0)
                    return false;
            return true;
        };
        for (int step = 0; ; ++step)
        {
            if (isPrime (n - step))
                return n - step;
            if (isPrime (n + step))
                return n + step;
        }
    }

    // ---- The controls' ranges ----------------------------------------------------------

    inline constexpr float minDecaySeconds = 0.2f;
    inline constexpr float maxDecaySeconds = 20.0f;
    inline constexpr float maxPreDelayMs   = 250.0f;
    inline constexpr float minDampHz       = 1000.0f;
    inline constexpr float maxDampHz       = 20000.0f;
    inline constexpr float minLowCutHz     = 20.0f;
    inline constexpr float maxLowCutHz     = 1000.0f;
    inline constexpr float minBass         = 0.25f;
    inline constexpr float maxBass         = 4.0f;

    inline float dbToGain (float db) noexcept   { return std::pow (10.0f, db / 20.0f); }
    inline float gainToDb (float gain) noexcept { return 20.0f * std::log10 (std::max (gain, 1.0e-6f)); }

    /** The gain a line `delaySeconds` long applies on each pass so the tail
        falls by 60 dB in `decaySeconds`. */
    inline float lineGain (float delaySeconds, float decaySeconds) noexcept
    {
        return std::pow (10.0f, -3.0f * delaySeconds / std::max (decaySeconds, 1.0e-3f));
    }

    /** DAMP's lowpass in a line (one pole, unity at DC: y += (1 - p)(x - y)): its
        pole p, for a gain of `gain` at `hz`. Given the line's own gain per pass,
        the tail's decay time halves at `hz` (zita-rev1's damping filter). A gain
        of 1 (FREEZE) is no damping at all: p = 0. Takes cos(2 pi hz / rate)
        (dampCosine), so a tank works it out once for all its lines. */
    inline double dampPoleFromCosine (double gain, double cosine) noexcept
    {
        const double g2 = gain * gain;
        if (1.0 - g2 < 1.0e-12)
            return 0.0;
        const double m = (1.0 - g2 * cosine) / (1.0 - g2);
        return m - std::sqrt (std::max (0.0, m * m - 1.0));
    }

    /** cos(2 pi hz / rate), dampPoleFromCosine's second argument: -1 at Nyquist. */
    inline double dampCosine (double hz, double sampleRate) noexcept
    {
        return hz < 0.49 * sampleRate ? std::cos (2.0 * 3.14159265358979323846 * hz / sampleRate) : -1.0;
    }

    /** The same pole from `hz` itself. */
    inline double dampPole (double gain, double hz, double sampleRate) noexcept
    {
        return dampPoleFromCosine (gain, dampCosine (hz, sampleRate));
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

    /** BASS as the host shows it: "0.50x", "1.00x", "2.50x". */
    inline std::array<char, 16> formatMultiplier (float x) noexcept
    {
        std::array<char, 16> text {};
        std::snprintf (text.data(), text.size(), "%.2fx", (double) x);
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
