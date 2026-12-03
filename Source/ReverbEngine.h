#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

#include "RtSafety.h"
#include "ReverbSpaces.h"
#include "TailScope.h"

namespace ReverbDetail
{
    /** A circular buffer a power of two long. tap(d) is the sample pushed d
        pushes ago (0: the latest). */
    class DelayBuffer
    {
    public:
        void allocate (int maxDelaySamples)
        {
            int size = 1;
            while (size < maxDelaySamples + 4)
                size <<= 1;
            data.assign ((size_t) size, 0.0f);
            mask = size - 1;
            write = 0;
        }

        void clear() noexcept
        {
            std::fill (data.begin(), data.end(), 0.0f);
            write = 0;
        }

        void push (float x) noexcept
        {
            write = (write + 1) & mask;
            data[(size_t) write] = x;
        }

        float tap (int delay) const noexcept { return data[(size_t) ((write - delay) & mask)]; }

        /** A fractional tap, linearly interpolated; `delay` >= 0. */
        float tap (float delay) const noexcept
        {
            const auto  whole = (int) delay;
            const float frac  = delay - (float) whole;
            const float a = tap (whole);
            const float b = tap (whole + 1);
            return a + frac * (b - a);
        }

        int capacity() const noexcept { return mask + 1; }

    private:
        std::vector<float> data;
        int mask  = 0;
        int write = 0;
    };

    /** A Schroeder allpass: flat in level, smearing each echo into many. */
    class Allpass
    {
    public:
        void allocate (int maxDelaySamples) { buffer.allocate (maxDelaySamples); }
        void clear() noexcept               { buffer.clear(); }
        void set (int delaySamples, float coefficient) noexcept
        {
            delay = std::clamp (delaySamples, 1, buffer.capacity() - 4);
            g     = coefficient;
        }

        float process (float x) noexcept
        {
            const float z = buffer.tap (delay - 1);   // v, `delay` samples ago
            const float v = x - g * z;
            buffer.push (v);
            return g * v + z;
        }

    private:
        DelayBuffer buffer;
        int   delay = 1;
        float g     = 0.5f;
    };

    /** A small, fast random number generator (xorshift32): the same sequence from
        the same seed, so a tank sounds the same every time it starts. */
    class Random
    {
    public:
        void seed (std::uint32_t s) noexcept { state = s != 0 ? s : 0x9e3779b9u; }

        /** -1 to 1. */
        float next() noexcept
        {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return (float) (state >> 8) * (2.0f / 16777216.0f) - 1.0f;
        }

    private:
        std::uint32_t state = 0x9e3779b9u;
    };

    /** A line's wander: from one random point (-1 to 1) to the next, eased in
        and out, over 0.3 to 1 s, then on to another. Smooth, never periodic,
        and different on every line, so no pitch wobble repeats pass after pass. */
    class Drift
    {
    public:
        void start (Random& random, double rate) noexcept
        {
            sampleRate = rate;
            from  = random.next();
            to    = random.next();
            phase = 0.5f * (random.next() + 1.0f);
            pickStep (random);
        }

        float next (Random& random) noexcept
        {
            phase += step;
            if (phase >= 1.0f)
            {
                phase -= 1.0f;
                from = to;
                to   = random.next();
                pickStep (random);
            }
            const float eased = phase * phase * (3.0f - 2.0f * phase);
            return from + (to - from) * eased;
        }

    private:
        void pickStep (Random& random) noexcept
        {
            const double seconds = 0.65 + 0.35 * (double) random.next();   // 0.3 to 1 s
            step = (float) (1.0 / (seconds * sampleRate));
        }

        double sampleRate = 44100.0;
        float from  = 0.0f;
        float to    = 0.0f;
        float phase = 0.0f;
        float step  = 1.0e-4f;
    };

    /**
        A space's early reflections: a tapped delay line per channel (the space's
        taps from Moorer's hall), the nearer half lowpassed less than the farther.
        Each side's taps alternate between the left and right inputs, the right's
        a few percent apart from the left's, so a sound from one side still
        reflects off both and the two sides don't match.
    */
    class EarlyReflections
    {
    public:
        void allocate (double rate)
        {
            sampleRate = rate;
            for (auto& buffer : buffers)
                buffer.allocate ((int) std::ceil (ReverbSpaces::longestEarlyMs() * 0.001 * rate) + 4);
        }

        void clear() noexcept
        {
            for (auto& buffer : buffers)
                buffer.clear();
            nearState.fill (0.0f);
            farState.fill (0.0f);
        }

        void setDesign (const ReverbSpaces::Early& e) noexcept
        {
            count = 0;
            double energy = 0.0;
            for (int i = 0; i < ReverbSpaces::numEarlyTaps; ++i)
                if ((e.tapMask >> i) & 1u)
                {
                    const float ms   = ReverbSpaces::earlyTapMs[(size_t) i] * e.timeScale;
                    const float gain = std::pow (ReverbSpaces::earlyTapGain[(size_t) i], e.gainExponent);
                    const bool  far  = ReverbSpaces::earlyTapMs[(size_t) i] > 0.5f * ReverbSpaces::earlyTapMs.back();
                    const float spread = 1.0f + 0.035f * (float) ((i % 3) - 1);
                    // Read after this sample's push, so tap(n) is n samples ago.
                    const auto at = [this] (float m) { return std::max (1, (int) std::lround (m * 0.001 * sampleRate)); };
                    auto& tap = taps[(size_t) count++];
                    tap = { { at (ms), at (ms * spread) }, gain, i & 1, far };
                    energy += (double) gain * gain;
                }
            const float norm = energy > 0.0 ? e.level / (float) std::sqrt (energy) : 0.0f;
            for (int i = 0; i < count; ++i)
                taps[(size_t) i].gain *= norm;

            nearCoefficient = ReverbSpaces::onePoleCoefficient (e.nearCutHz, sampleRate);
            farCoefficient  = ReverbSpaces::onePoleCoefficient (e.farCutHz, sampleRate);
        }

        void process (float inL, float inR, float& outL, float& outR) noexcept
        {
            buffers[0].push (inL);
            buffers[1].push (inR);
            if (count == 0)
            {
                outL = outR = 0.0f;
                return;
            }

            std::array<float, 2> nearSum {};
            std::array<float, 2> farSum {};
            for (int i = 0; i < count; ++i)
            {
                const auto& tap = taps[(size_t) i];
                // Left takes the even taps from the left input and the odd from the
                // right; the right side the other way round.
                const float l = tap.gain * buffers[(size_t) tap.source].tap (tap.delay[0]);
                const float r = tap.gain * buffers[(size_t) (1 - tap.source)].tap (tap.delay[1]);
                auto& sum = tap.far ? farSum : nearSum;
                sum[0] += l;
                sum[1] += r;
            }
            for (size_t ch = 0; ch < 2; ++ch)
            {
                nearState[ch] += nearCoefficient * (nearSum[ch] - nearState[ch]);
                farState[ch]  += farCoefficient * (farSum[ch] - farState[ch]);
            }
            outL = nearState[0] + farState[0];
            outR = nearState[1] + farState[1];
        }

    private:
        struct Tap
        {
            std::array<int, 2> delay;   // left, right
            float gain;
            int   source;               // the input the left side reads (the right reads the other)
            bool  far;
        };

        double sampleRate = 44100.0;
        std::array<DelayBuffer, 2> buffers;
        std::array<Tap, (size_t) ReverbSpaces::numEarlyTaps> taps {};
        int count = 0;
        float nearCoefficient = 1.0f;
        float farCoefficient  = 1.0f;
        std::array<float, 2> nearState {};
        std::array<float, 2> farState {};
    };

    /**
        The tank: a feedback delay network of sixteen lines, with the space's
        early reflections beside it.

        The input is diffused by four allpasses per channel, then fed into the
        lines (left into the even ones, right into the odd ones). Each line is
        read with an allpass interpolator (its length wanders, and unlike a
        linear one this loses no treble however often the tail goes round), then
        loses its share of the decay in three bands: a low shelf (BASS, below the
        space's crossover), a one-pole lowpass (DAMP: the decay time halves at
        its frequency) and a broadband gain (DECAY). Its own allpass smears it
        further, and a 16 x 16 Hadamard matrix with scrambled signs and order
        (orthogonal, so the mixing neither adds nor loses energy) feeds it into
        every other line. The two outputs take the lines with two orthogonal sign
        patterns, so left and right are decorrelated: wide.

        Every coefficient is worked out in double precision: at a 20 s DECAY a
        line loses well under a tenth of a dB per pass, and a rounding error there
        would be a large error in the decay time.
    */
    class Tank
    {
    public:
        static constexpr int numLines = ReverbSpaces::numLines;
        static constexpr int numDiffusers = ReverbSpaces::numDiffusers;

        void allocate (double rate)
        {
            sampleRate = rate;
            const auto samples = [rate] (float ms) { return (int) std::ceil (ms * 0.001 * rate) + 8; };
            for (auto& line : lines)
                line.allocate (samples (ReverbSpaces::longestLineMs()));
            for (auto& ap : loopAllpasses)
                ap.allocate (samples (ReverbSpaces::longestLoopAllpassMs()));
            for (auto& channel : diffusers)
                for (auto& ap : channel)
                    ap.allocate (samples (ReverbSpaces::longestDiffuserMs()));
            early.allocate (rate);
            lossInputs.fill (-1.0f);   // a new rate: the next setLoss works the losses out again
        }

        void clear() noexcept
        {
            for (auto& line : lines)
                line.clear();
            for (auto& ap : loopAllpasses)
                ap.clear();
            for (auto& channel : diffusers)
                for (auto& ap : channel)
                    ap.clear();
            early.clear();
            state = {};
            random.seed (seed);
            for (auto& drift : drifts)
                drift.start (random, sampleRate);
        }

        /** Sets the lengths for a space. Allocates nothing. */
        void setDesign (ReverbSpaces::Space space) noexcept
        {
            const auto& d = ReverbSpaces::design (space);
            const auto toSamples = [this] (float ms) { return ms * 0.001 * sampleRate; };

            baseModulation = (float) toSamples (d.modulationMs);
            for (int i = 0; i < numLines; ++i)
            {
                const auto index = (size_t) i;
                const int length = ReverbSpaces::nearestPrime ((int) std::lround (toSamples (ReverbSpaces::lineMs (d, i))));
                const int apLength = ReverbSpaces::nearestPrime ((int) std::lround (toSamples (ReverbSpaces::loopAllpassMs (d, i))));
                // A line's read is one sample behind its write, so it is read at length - 1.
                baseDelay[index] = (float) (length - 1);
                // A pass takes the line and its allpass (on average, an allpass
                // delays by its length): measured, the mids then fall 60 dB within
                // a few percent of DECAY in every space.
                passSeconds[index] = (double) (length + apLength) / sampleRate;
                loopAllpasses[index].set (apLength, d.loopDiffusion);
            }
            for (size_t ch = 0; ch < diffusers.size(); ++ch)
                for (size_t k = 0; k < (size_t) numDiffusers; ++k)
                    diffusers[ch][k].set ((int) std::lround (toSamples (d.diffuserMs[k] * (ch == 1 ? 1.07f : 1.0f))), d.diffusion);

            bassCoefficient = ReverbSpaces::onePoleCoefficient (d.bassCrossoverHz, sampleRate);
            early.setDesign (d.early);
            lossInputs.fill (-1.0f);   // new lengths: the next setLoss works them out
        }

        /** The three bands' losses per pass for DECAY (the mids), BASS (a multiple
            of it, below the crossover) and DAMP (where it halves), with FREEZE
            (0..1) taking every loss away. Once per few samples. */
        void setLoss (float decaySeconds, float bass, float dampHz, float freeze) noexcept
        {
            // Settled controls (the usual case): nothing to work out again.
            const std::array<float, 4> wanted { decaySeconds, bass, dampHz, freeze };
            if (wanted == lossInputs)
                return;
            lossInputs = wanted;

            // FREEZE scales every loss (in dB) down to nothing; a hair short of a
            // gain of 1, so rounding can never make the tail grow (that last
            // millionth takes some 90 hours to lose 60 dB).
            constexpr double ceiling = 1.0 - 1.0e-6;
            constexpr double ln1000  = 6.907755278982137;   // 60 dB, as a natural log
            const double lossScale = 1.0 - (double) freeze;
            const double decay = std::max ((double) decaySeconds, 1.0e-3);
            const double bassDecay = decay * std::max ((double) bass, 1.0e-3);
            const double midRate = -ln1000 * lossScale / decay;       // per second of pass
            const double lowRate = -ln1000 * lossScale / bassDecay;
            const double dampCos = ReverbSpaces::dampCosine ((double) dampHz, sampleRate);
            for (size_t i = 0; i < (size_t) numLines; ++i)
            {
                const double mid = std::min (ceiling, std::exp (midRate * passSeconds[i]));
                const double low = std::min (ceiling, std::exp (lowRate * passSeconds[i]));
                gains[i]     = (float) mid * matrixNorm;
                bassShelf[i] = (float) (low / mid - 1.0);
                dampCoefficient[i] = (float) (1.0 - ReverbSpaces::dampPoleFromCosine (mid, dampCos));
            }
            modulationDepth = baseModulation * ReverbSpaces::modulationScale (decaySeconds);
        }

        /** One sample: `early` is how loud the early reflections come out. */
        void process (float inL, float inR, float earlyGain, float& outL, float& outR) noexcept
        {
            float earlyL = 0.0f;
            float earlyR = 0.0f;
            early.process (inL, inR, earlyL, earlyR);

            for (auto& ap : diffusers[0]) inL = ap.process (inL);
            for (auto& ap : diffusers[1]) inR = ap.process (inR);

            std::array<float, (size_t) numLines> y {};
            std::array<float, (size_t) numLines> mix {};
            for (size_t i = 0; i < (size_t) numLines; ++i)
            {
                y[i] = read (i);

                // BASS: a first-order low shelf (bassShelf + 1 below the crossover, 1 above).
                state.bassLow[i] += bassCoefficient * (y[i] - state.bassLow[i]);
                const float shelved = y[i] + bassShelf[i] * state.bassLow[i];
                // DAMP: a one-pole lowpass, unity at DC.
                state.damped[i] += dampCoefficient[i] * (shelved - state.damped[i]);
                mix[i] = signs[i] * gains[i] * loopAllpasses[i].process (state.damped[i]);
            }

            // The 16 x 16 Hadamard matrix, as a fast Walsh-Hadamard transform. Its
            // 1 / 4 is in the gains; the signs above and the order below scramble it.
            for (size_t h = 1; h < (size_t) numLines; h <<= 1)
                for (size_t i = 0; i < (size_t) numLines; i += h << 1)
                    for (size_t j = i; j < i + h; ++j)
                    {
                        const float a = mix[j];
                        const float b = mix[j + h];
                        mix[j]     = a + b;
                        mix[j + h] = a - b;
                    }

            float left = 0.0f;
            float right = 0.0f;
            for (size_t i = 0; i < (size_t) numLines; ++i)
            {
                lines[order[i]].push (mix[i] + inputScale * ((order[i] & 1) == 0 ? inL : inR));
                left  += ((i & 1) == 0 ? y[i] : -y[i]);
                right += ((i & 2) == 0 ? y[i] : -y[i]);
            }
            outL = outputScale * left + earlyGain * earlyL;
            outR = outputScale * right + earlyGain * earlyR;
        }

    private:
        /** Line i, at its wandering length, through a first-order allpass
            interpolator: y = eta (x[M] - y') + x[M + 1], delaying M + d with
            d = 0.5 to 1.5, eta = (1 - d) / (1 + d). Flat at every frequency. */
        float read (size_t i) noexcept
        {
            const float delay = baseDelay[i] + modulationDepth * drifts[i].next (random);
            const auto  whole = (int) (delay - 0.5f);
            const float d     = delay - (float) whole;
            const float eta   = (1.0f - d) / (1.0f + d);
            const float y     = eta * (lines[i].tap (whole) - state.interpolated[i]) + lines[i].tap (whole + 1);
            state.interpolated[i] = y;
            return y;
        }

        static constexpr float matrixNorm  = 0.25f;                 // 1 / sqrt(16)
        static constexpr float inputScale  = 0.70710678f;           // twice the lines of the 8-line tank: the same energy in
        static constexpr float outputScale = 0.25f * 0.70710678f;   // and out
        static constexpr std::uint32_t seed = 0x5eed1234u;

        // The matrix's scrambling: a sign per line and the order its outputs go back in.
        static constexpr std::array<float, (size_t) numLines> signs
            { 1, -1, 1, 1, -1, 1, -1, -1, 1, 1, -1, 1, -1, -1, -1, 1 };
        static constexpr std::array<size_t, (size_t) numLines> order
            { 3, 8, 13, 2, 7, 12, 1, 6, 11, 0, 5, 10, 15, 4, 9, 14 };   // (5 i + 3) mod 16

        double sampleRate = 44100.0;
        std::array<DelayBuffer, (size_t) numLines> lines;
        std::array<Allpass, (size_t) numLines> loopAllpasses;
        std::array<std::array<Allpass, (size_t) numDiffusers>, 2> diffusers;
        EarlyReflections early;
        Random random;
        std::array<Drift, (size_t) numLines> drifts;

        std::array<float, (size_t) numLines> baseDelay {};
        std::array<double, (size_t) numLines> passSeconds {};
        std::array<float, (size_t) numLines> gains {};
        std::array<float, (size_t) numLines> bassShelf {};
        std::array<float, (size_t) numLines> dampCoefficient {};

        // The filters' memories, cleared together.
        struct State
        {
            std::array<float, (size_t) numLines> interpolated {};
            std::array<float, (size_t) numLines> bassLow {};
            std::array<float, (size_t) numLines> damped {};
        };
        State state;

        std::array<float, 4> lossInputs { -1.0f, -1.0f, -1.0f, -1.0f };   // setLoss's last decay, bass, damp, freeze

        float bassCoefficient = 0.05f;
        float baseModulation  = 0.0f;
        float modulationDepth = 0.0f;
    };
}

/**
    ReverbEngine: the host-agnostic DSP core.

    The chain, per sample:

                     ┌─> early reflections (SPACE's, or a loaded IR's first 100 ms) ─┐
        input ──┬──> PRE-DELAY ─> LOW CUT ─┤                                        EARLY ─┤
                │                          └─> tank (SPACE, DECAY, BASS, DAMP, FREEZE) ────┴─> WIDTH ──┐
                └──────────────────────────────── dry ─────────────────────────────────────── MIX ──┴─> OUTPUT

    The tank is a feedback delay network (ReverbDetail::Tank), with the space's
    own early reflections beside it. Changing SPACE hands the input to a second
    tank set up for the new space (its input rising over 50 ms), while the first
    one's tail fades out over 300 ms, so switching never clicks or cuts a tail
    dead. FREEZE closes the tank's input and stops all its losses, so the tail
    holds as it is; letting go ramps back over 50 ms.

    An impulse response loaded with setEarlyResponse() (its first 100 ms or so,
    see the processor) takes over from the space's reflections, crossfading over
    50 ms: a real room's first moments, convolved (juce::dsp::Convolution, with
    no latency), and the tank's tail after them.

    MIX keeps the dry signal at full level up to 50% and the wet at full level
    from 50% up, so the middle of its travel is both, at full level.

    Every control is smoothed, so automating any of them doesn't click.

    Message thread: prepare(), reset(), setEarlyResponse() and
    clearEarlyResponse(). Any thread: the other setters (they only store
    atomics). Audio thread: process(), which allocates nothing and takes no locks.
*/
class ReverbEngine
{
public:
    using Space = ReverbSpaces::Space;

    static constexpr int   controlStep    = 32;     // samples between updates of the tank's losses
    static constexpr float fadeSeconds    = 0.3f;   // an old space's tail fading out
    static constexpr float fadeInSeconds  = 0.05f;  // the new space's input rising
    static constexpr float freezeSeconds  = 0.05f;
    static constexpr int   minScratch     = 512;    // samples worked on at once, at least
    static constexpr float responseLevel  = 0.5f;   // a loaded response's level (its energy normalised to 1)

    ReverbEngine() = default;

    void prepare (double newSampleRate, int numChannels, int maxBlockSize)
    {
        sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0;
        channels   = juce::jlimit (1, 2, numChannels);

        const int maxPreDelay = (int) std::ceil (ReverbSpaces::maxPreDelayMs * 0.001 * sampleRate) + 2;
        for (auto& buffer : preDelayBuffers)
            buffer.allocate (maxPreDelay);
        for (auto& tank : tanks)
            tank.allocate (sampleRate);

        // Blocks of any size are worked through this much at a time.
        scratch.size = juce::jmax (minScratch, maxBlockSize);
        scratch.input.setSize (2, scratch.size);
        scratch.convolved.setSize (2, scratch.size);
        convolution.prepare ({ sampleRate, (juce::uint32) scratch.size, 2 });

        smooth.decay.reset (sampleRate, 0.05);
        smooth.bass.reset (sampleRate, 0.05);
        smooth.damp.reset (sampleRate, 0.05);
        smooth.lowCut.reset (sampleRate, 0.05);
        smooth.preDelay.reset (sampleRate, 0.2);
        smooth.freeze.reset (sampleRate, freezeSeconds);
        smooth.early.reset (sampleRate, 0.03);
        smooth.ir.reset (sampleRate, fadeInSeconds);
        smooth.width.reset (sampleRate, 0.03);
        smooth.mix.reset (sampleRate, 0.03);
        smooth.outputGain.reset (sampleRate, 0.03);

        fadeLength = juce::jmax (1, juce::roundToInt (sampleRate * fadeSeconds));
        prepared = true;
        reset();
    }

    /** Clears every delay and filter, and jumps each control to its target. */
    void reset()
    {
        if (! prepared)
            return;

        readControls();
        const auto snap = [] (auto& smoother) { smoother.setCurrentAndTargetValue (smoother.getTargetValue()); };
        snap (smooth.decay);
        snap (smooth.bass);
        snap (smooth.damp);
        snap (smooth.lowCut);
        snap (smooth.preDelay);
        snap (smooth.freeze);
        snap (smooth.early);
        snap (smooth.width);
        snap (smooth.mix);
        snap (smooth.outputGain);

        for (auto& buffer : preDelayBuffers)
            buffer.clear();
        for (auto& tank : tanks)
            tank.clear();
        lowCutState = {};
        lowCutCoefficient = ReverbSpaces::onePoleCoefficient (smooth.lowCut.getCurrentValue(), sampleRate);
        convolution.reset();
        convolving = false;
        smooth.ir.setCurrentAndTargetValue (0.0f);

        active      = 0;
        activeSpace = targetSpace;
        tanks[0].setDesign (activeSpace);
        fadeLeft = 0;
        updateLosses (0);
    }

    // --- Controls (any thread) -------------------------------------------------------

    void setDecaySeconds (float s) noexcept { settings.decaySeconds.store (juce::jlimit (ReverbSpaces::minDecaySeconds, ReverbSpaces::maxDecaySeconds, s)); }
    void setSpace (Space s) noexcept        { settings.spaceIndex.store ((int) s); }
    void setPreDelayMs (float ms) noexcept  { settings.preDelayMs.store (juce::jlimit (0.0f, ReverbSpaces::maxPreDelayMs, ms)); }
    void setBass (float multiple) noexcept  { settings.bass.store (juce::jlimit (ReverbSpaces::minBass, ReverbSpaces::maxBass, multiple)); }
    void setDampHz (float hz) noexcept      { settings.dampHz.store (juce::jlimit (ReverbSpaces::minDampHz, ReverbSpaces::maxDampHz, hz)); }
    void setLowCutHz (float hz) noexcept    { settings.lowCutHz.store (juce::jlimit (ReverbSpaces::minLowCutHz, ReverbSpaces::maxLowCutHz, hz)); }
    void setEarly (float early01) noexcept  { settings.earlyAmount.store (juce::jlimit (0.0f, 1.0f, early01)); }
    void setWidth (float width01) noexcept  { settings.widthAmount.store (juce::jlimit (0.0f, 1.0f, width01)); }
    void setMix (float mix01) noexcept      { settings.mixAmount.store (juce::jlimit (0.0f, 1.0f, mix01)); }
    void setOutputDb (float db) noexcept    { settings.outputDb.store (db); }
    void setFreeze (bool on) noexcept       { settings.freezeOn.store (on); }

    /** MIX's two gains: the dry stays at full level up to 50%, the wet from 50%. */
    static float dryGain (float mix01) noexcept { return juce::jmin (1.0f, 2.0f * (1.0f - mix01)); }
    static float wetGain (float mix01) noexcept { return juce::jmin (1.0f, 2.0f * mix01); }

    /** EARLY's gain on the reflections: 0 at 0%, the space's own balance at 50%,
        twice that (+6 dB) at 100%. */
    static float earlyGain (float early01) noexcept { return 2.0f * early01; }

    // --- A recorded room's first moments (message thread) -------------------------------

    /** Convolves the input with `response` (one or two channels at `rate`, its
        energy normalised to 1 per channel) in place of the space's own early
        reflections. Loaded in the background; it fades in once it's ready. */
    void setEarlyResponse (juce::AudioBuffer<float>&& response, double rate)
    {
        const auto stereo = response.getNumChannels() > 1 ? juce::dsp::Convolution::Stereo::yes
                                                           : juce::dsp::Convolution::Stereo::no;
        convolution.loadImpulseResponse (std::move (response), rate, stereo,
                                         juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::no);
        settings.responseWanted.store (true);
    }

    /** Back to the space's own early reflections (a fade over 50 ms). */
    void clearEarlyResponse()
    {
        settings.responseWanted.store (false);
        juce::AudioBuffer<float> unit (1, 1);
        unit.setSample (0, 0, 1.0f);
        convolution.loadImpulseResponse (std::move (unit), sampleRate, juce::dsp::Convolution::Stereo::no,
                                         juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::no);
    }

    bool hasEarlyResponse() const noexcept { return settings.responseWanted.load(); }

    // --- Meters (audio thread writes, one reader takes them) --------------------------

    struct Meters
    {
        float input  = 0.0f;   // peak of the input, linear
        float tail   = 0.0f;   // peak of the reverb itself (before MIX), linear
        float output = 0.0f;   // peak of the output, linear: the louder side
        float outputLeft  = 0.0f;   // ...and of each side (the same on a mono output)
        float outputRight = 0.0f;
    };

    /** The loudest of each since the last call, and starts over. For one reader (the editor). */
    Meters takeMeters() noexcept
    {
        const float outLeft  = outputLeftPeak.exchange (0.0f);
        const float outRight = outputRightPeak.exchange (0.0f);
        return { inputPeak.exchange (0.0f), tailPeak.exchange (0.0f), juce::jmax (outLeft, outRight), outLeft, outRight };
    }

    /** The reverb's own sound, mono and before MIX, for the editor's analyser (one reader). */
    const TailScope& getScope() const noexcept { return scope; }

    // --- Audio --------------------------------------------------------------------------

    void process (juce::AudioBuffer<float>& buffer) REVERB_RT_NONBLOCKING
    {
        if (! prepared)
            return;

        const int numChannels = juce::jmin (buffer.getNumChannels(), channels);
        const int numSamples  = buffer.getNumSamples();
        if (numChannels <= 0 || numSamples <= 0)
            return;

        juce::ScopedNoDenormals noDenormals;
        readControls();

        float* left  = buffer.getWritePointer (0);
        float* right = numChannels > 1 ? buffer.getWritePointer (1) : nullptr;
        Peaks peaks;

        for (int start = 0; start < numSamples; start += scratch.size)
        {
            const int count = juce::jmin (scratch.size, numSamples - start);
            prepareInput (left + start, right != nullptr ? right + start : nullptr, count, peaks);
            const bool withResponse = convolve (count);
            reverberate (left + start, right != nullptr ? right + start : nullptr, count, withResponse, peaks);
        }

        storeMax (inputPeak, peaks.input);
        storeMax (tailPeak, peaks.wet);
        scope.publish();
        storeMax (outputLeftPeak, peaks.outputLeft);
        storeMax (outputRightPeak, right != nullptr ? peaks.outputRight : peaks.outputLeft);
    }

private:
    struct HighpassState
    {
        float first  = 0.0f;
        float second = 0.0f;
    };

    struct Peaks
    {
        float input  = 0.0f;
        float wet    = 0.0f;
        float outputLeft  = 0.0f;
        float outputRight = 0.0f;
    };

    /** 0..1 to 0..1 with zero slope at both ends. */
    static float smoothStep (float x) noexcept { return x * x * (3.0f - 2.0f * x); }

    float highpass (HighpassState& s, float x) const noexcept
    {
        s.first += lowCutCoefficient * (x - s.first);
        const float once = x - s.first;
        s.second += lowCutCoefficient * (once - s.second);
        return once - s.second;
    }

    /** The input on its way to the reverb, into the scratch buffer: PRE-DELAY,
        then LOW CUT (two one-pole highpasses: 12 dB an octave), then FREEZE's gate. */
    void prepareInput (const float* left, const float* right, int count, Peaks& peaks) noexcept
    {
        float* toL = scratch.input.getWritePointer (0);
        float* toR = scratch.input.getWritePointer (1);
        for (int i = 0; i < count; ++i)
        {
            if (i % controlStep == 0)
                lowCutCoefficient = ReverbSpaces::onePoleCoefficient (smooth.lowCut.skip (juce::jmin (controlStep, count - i)), sampleRate);

            const float dryL = left[i];
            const float dryR = right != nullptr ? right[i] : dryL;
            peaks.input = juce::jmax (peaks.input, std::abs (dryL), std::abs (dryR));

            preDelayBuffers[0].push (dryL);
            preDelayBuffers[1].push (dryR);
            const float delay = smooth.preDelay.getNextValue();
            const float open  = 1.0f - smooth.freeze.getNextValue();   // FREEZE closes the input
            toL[i] = open * highpass (lowCutState[0], preDelayBuffers[0].tap (delay));
            toR[i] = open * highpass (lowCutState[1], preDelayBuffers[1].tap (delay));
        }
    }

    /** A loaded impulse response, convolved with the scratch input into its own
        buffer, while it's wanted or fading. Whether it ran. */
    bool convolve (int count) noexcept
    {
        const bool wanted = settings.responseWanted.load();
        if (! wanted && ! smooth.ir.isSmoothing() && smooth.ir.getCurrentValue() <= 0.0f)
        {
            convolving = false;
            return false;
        }
        if (! convolving)
        {
            convolution.reset();   // whatever it last heard is long gone
            convolving = true;
        }

        for (int ch = 0; ch < 2; ++ch)
            scratch.convolved.copyFrom (ch, 0, scratch.input, ch, 0, count);
        juce::dsp::AudioBlock<float> block (scratch.convolved.getArrayOfWritePointers(), 2, 0, (size_t) count);
        convolution.process (juce::dsp::ProcessContextReplacing<float> (block));

        // Fade it in once it's loaded (until then it is a plain one-sample pass-through).
        smooth.ir.setTargetValue (wanted && convolution.getCurrentIRSize() > 1 ? 1.0f : 0.0f);
        return true;
    }

    /** The tanks, the early reflections, WIDTH, MIX and OUTPUT, writing the block. */
    void reverberate (float* left, float* right, int count, bool withResponse, Peaks& peaks) noexcept
    {
        const float* inL = scratch.input.getReadPointer (0);
        const float* inR = scratch.input.getReadPointer (1);
        const float* irL = scratch.convolved.getReadPointer (0);
        const float* irR = scratch.convolved.getReadPointer (1);

        for (int start = 0; start < count; start += controlStep)
        {
            const int steps = juce::jmin (controlStep, count - start);
            switchSpaceIfAsked();
            updateLosses (steps);

            for (int i = start; i < start + steps; ++i)
            {
                const float early    = earlyGain (smooth.early.getNextValue());
                const float response = smooth.ir.getNextValue();
                const float spaceEarly = early * (1.0f - response);

                float wetL = 0.0f;
                float wetR = 0.0f;
                if (fadeLeft > 0)
                {
                    // Over the first 50 ms the input moves from the old space to the
                    // new one (cut off or started at once, a sound under way would
                    // leave a step in each tank to echo), while the old space's tail
                    // falls away over the whole fade.
                    const float elapsed = (float) (fadeLength - fadeLeft) / (float) fadeLength;
                    const float x       = (float) fadeLeft / (float) fadeLength;
                    const float in      = smoothStep (juce::jmin (1.0f, elapsed * fadeSeconds / fadeInSeconds));
                    const float out     = smoothStep (x);
                    tanks[(size_t) active].process (in * inL[i], in * inR[i], spaceEarly, wetL, wetR);

                    float oldL = 0.0f;
                    float oldR = 0.0f;
                    tanks[(size_t) (1 - active)].process ((1.0f - in) * inL[i], (1.0f - in) * inR[i], spaceEarly, oldL, oldR);
                    wetL += out * oldL;
                    wetR += out * oldR;
                    --fadeLeft;
                }
                else
                {
                    tanks[(size_t) active].process (inL[i], inR[i], spaceEarly, wetL, wetR);
                }

                if (withResponse)
                {
                    wetL += early * response * responseLevel * irL[i];
                    wetR += early * response * responseLevel * irR[i];
                }

                // WIDTH: the wet's side signal, 0 (mono) to 100%.
                const float dryL = left[i];
                const float dryR = right != nullptr ? right[i] : dryL;
                const float mid  = 0.5f * (wetL + wetR);
                const float side = 0.5f * (wetL - wetR) * smooth.width.getNextValue();
                wetL = mid + side;
                wetR = mid - side;
                if (right == nullptr)
                    wetL = mid;
                peaks.wet = juce::jmax (peaks.wet, std::abs (wetL), std::abs (wetR));
                scope.push (mid);

                const float m    = smooth.mix.getNextValue();
                const float gain = smooth.outputGain.getNextValue();
                const float dryG = dryGain (m);
                const float wetG = wetGain (m);
                left[i] = gain * (dryG * dryL + wetG * wetL);
                peaks.outputLeft = juce::jmax (peaks.outputLeft, std::abs (left[i]));
                if (right != nullptr)
                {
                    right[i] = gain * (dryG * dryR + wetG * wetR);
                    peaks.outputRight = juce::jmax (peaks.outputRight, std::abs (right[i]));
                }
            }
        }
    }

    /** Turns the controls into the smoothers' targets. */
    void readControls() noexcept
    {
        targetSpace = ReverbSpaces::spaceFromIndex (settings.spaceIndex.load());
        smooth.decay.setTargetValue (settings.decaySeconds.load());
        smooth.bass.setTargetValue (settings.bass.load());
        smooth.damp.setTargetValue (settings.dampHz.load());
        smooth.lowCut.setTargetValue (settings.lowCutHz.load());
        smooth.preDelay.setTargetValue ((float) (settings.preDelayMs.load() * 0.001 * sampleRate));
        smooth.freeze.setTargetValue (settings.freezeOn.load() ? 1.0f : 0.0f);
        smooth.early.setTargetValue (settings.earlyAmount.load());
        smooth.width.setTargetValue (settings.widthAmount.load());
        smooth.mix.setTargetValue (settings.mixAmount.load());
        smooth.outputGain.setTargetValue (ReverbSpaces::dbToGain (settings.outputDb.load()));
    }

    /** A new SPACE goes to the idle tank; the old one's tail fades out. One at a time. */
    void switchSpaceIfAsked() noexcept
    {
        if (targetSpace == activeSpace || fadeLeft > 0)
            return;

        active = 1 - active;
        auto& fresh = tanks[(size_t) active];
        fresh.clear();
        fresh.setDesign (targetSpace);
        activeSpace = targetSpace;
        fadeLeft    = fadeLength;
    }

    /** The tank's losses, from the smoothers, `count` samples on. */
    void updateLosses (int count) noexcept
    {
        const auto next = [count] (auto& smoother) { return count > 0 ? smoother.skip (count) : smoother.getCurrentValue(); };
        const float seconds = next (smooth.decay);
        const float bass    = next (smooth.bass);
        const float dampHz  = next (smooth.damp);
        const float frozen  = smooth.freeze.getCurrentValue();

        tanks[(size_t) active].setLoss (seconds, bass, dampHz, frozen);
        if (fadeLeft > 0)
            tanks[(size_t) (1 - active)].setLoss (seconds, bass, dampHz, frozen);
    }

    static void storeMax (std::atomic<float>& target, float value) noexcept
    {
        auto current = target.load();
        while (value > current && ! target.compare_exchange_weak (current, value))
        {
            // current now holds the latest value; try again while ours is larger
        }
    }

    // Controls, written by any thread.
    struct Settings
    {
        std::atomic<float> decaySeconds { 2.0f };
        std::atomic<int>   spaceIndex { (int) Space::hall };
        std::atomic<float> preDelayMs { 20.0f };
        std::atomic<float> bass { 1.0f };
        std::atomic<float> dampHz { 8000.0f };
        std::atomic<float> lowCutHz { 80.0f };
        std::atomic<float> earlyAmount { 0.5f };
        std::atomic<float> widthAmount { 1.0f };
        std::atomic<float> mixAmount { 0.3f };
        std::atomic<float> outputDb { 0.0f };
        std::atomic<bool>  freezeOn { false };
        std::atomic<bool>  responseWanted { false };
    };
    Settings settings;

    // Meters, written by the audio thread.
    std::atomic<float> inputPeak { 0.0f };
    std::atomic<float> tailPeak { 0.0f };
    std::atomic<float> outputLeftPeak { 0.0f };
    std::atomic<float> outputRightPeak { 0.0f };
    TailScope          scope;

    // Audio-thread state.
    double sampleRate = 44100.0;
    int    channels   = 2;
    bool   prepared   = false;

    std::array<ReverbDetail::DelayBuffer, 2> preDelayBuffers;
    std::array<ReverbDetail::Tank, 2> tanks;
    std::array<HighpassState, 2> lowCutState {};
    float lowCutCoefficient = 0.01f;

    // The input as the reverb hears it, and a loaded response's share, a block at a time.
    struct Scratch
    {
        juce::AudioBuffer<float> input;
        juce::AudioBuffer<float> convolved;
        int size = minScratch;
    };
    Scratch scratch;
    juce::dsp::Convolution convolution;
    bool convolving = false;

    Space targetSpace = Space::hall;
    Space activeSpace = Space::hall;
    int   active      = 0;
    int   fadeLeft    = 0;
    int   fadeLength  = 1;

    // The controls as they move, sample by sample.
    struct Smoothers
    {
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> decay { 2.0f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> bass { 1.0f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> damp { 8000.0f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> lowCut { 80.0f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>         preDelay { 0.0f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>         freeze { 0.0f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>         early { 0.5f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>         ir { 0.0f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>         width { 1.0f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>         mix { 0.3f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> outputGain { 1.0f };
    };
    Smoothers smooth;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReverbEngine)
};
