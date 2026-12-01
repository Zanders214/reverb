#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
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

    /**
        The tank: a feedback delay network of eight lines.

        The input is diffused by four allpasses per channel, then fed into the
        lines (left into the even ones, right into the odd ones). Each line's
        output is damped (a one-pole lowpass: DAMP), smeared by its own allpass,
        scaled so the tail loses 60 dB in DECAY, and mixed into every other line
        through an 8 x 8 Hadamard matrix (orthogonal, so the mixing neither adds
        nor loses energy). Each line's length drifts slowly, so the tail never
        settles into a fixed ring. The two outputs take the lines with two
        orthogonal sign patterns, so left and right are decorrelated: wide.
    */
    class Tank
    {
    public:
        static constexpr int numLines = ReverbSpaces::numLines;
        static constexpr int numDiffusers = ReverbSpaces::numDiffusers;

        void allocate (double rate)
        {
            sampleRate = rate;
            const auto samples = [rate] (float ms) { return (int) std::ceil (ms * 0.001 * rate) + 2; };
            for (auto& line : lines)
                line.allocate (samples (ReverbSpaces::longestLineMs()));
            for (auto& ap : loopAllpasses)
                ap.allocate (samples (ReverbSpaces::longestLoopAllpassMs()));
            for (auto& channel : diffusers)
                for (auto& ap : channel)
                    ap.allocate (samples (ReverbSpaces::longestDiffuserMs()));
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
            damped.fill (0.0f);
        }

        /** Sets the lengths for a space. Allocates nothing. */
        void setDesign (ReverbSpaces::Space space) noexcept
        {
            const auto& d = ReverbSpaces::design (space);
            const auto toSamples = [this] (float ms) { return (float) (ms * 0.001 * sampleRate); };

            modDepth = toSamples (d.modulationMs);
            for (size_t i = 0; i < (size_t) numLines; ++i)
            {
                // A line's read is one sample behind its write, so it is read at length - 1.
                baseDelay[i]    = std::max (1.0f, toSamples (d.lineMs[i]) - 1.0f - modDepth) + modDepth;
                // A pass is timed by the line alone: measured, the tail then falls
                // 60 dB within a few percent of DECAY in every space (counting the
                // in-loop allpass too made every tail some 13% short).
                passSeconds[i]  = d.lineMs[i] * 0.001f;
                loopAllpasses[i].set ((int) std::lround (toSamples (d.loopAllpassMs[i])), d.loopDiffusion);

                // Slow, unrelated drift rates, 0.1 to 1 Hz, each line starting at its own phase.
                const double rateHz = 0.11 + 0.123 * (double) ((i * 5) % numLines);
                const double w      = 2.0 * juce::MathConstants<double>::pi * rateHz / sampleRate;
                rotorCos[i] = (float) std::cos (w);
                rotorSin[i] = (float) std::sin (w);
                const double phase = 2.0 * juce::MathConstants<double>::pi * (double) i / numLines;
                lfoCos[i] = (float) std::cos (phase);
                lfoSin[i] = (float) std::sin (phase);
            }
            for (auto& channel : diffusers)
                for (size_t k = 0; k < (size_t) numDiffusers; ++k)
                    channel[k].set ((int) std::lround (toSamples (d.diffuserMs[k] * (&channel == &diffusers[1] ? 1.07f : 1.0f))),
                                    d.diffusion);
        }

        /** The per-pass gains for a DECAY, and the damping, with FREEZE (0..1)
            blending both towards no loss at all. Once per few samples. */
        void setLoss (float decaySeconds, float dampCoefficient, float freeze) noexcept
        {
            for (size_t i = 0; i < (size_t) numLines; ++i)
            {
                const float g = ReverbSpaces::lineGain (passSeconds[i], decaySeconds);
                gains[i] = g + freeze * (1.0f - g);
            }
            damping = dampCoefficient + freeze * (1.0f - dampCoefficient);
        }

        /** Keeps the drift oscillators on the unit circle. Once per few samples. */
        void renormalise() noexcept
        {
            for (size_t i = 0; i < (size_t) numLines; ++i)
            {
                const float norm = 1.0f / std::sqrt (lfoCos[i] * lfoCos[i] + lfoSin[i] * lfoSin[i]);
                lfoCos[i] *= norm;
                lfoSin[i] *= norm;
            }
        }

        void process (float inL, float inR, float& outL, float& outR) noexcept
        {
            for (auto& ap : diffusers[0]) inL = ap.process (inL);
            for (auto& ap : diffusers[1]) inR = ap.process (inR);

            std::array<float, (size_t) numLines> y {};
            std::array<float, (size_t) numLines> mix {};
            for (size_t i = 0; i < (size_t) numLines; ++i)
            {
                // The drift: rotate each oscillator a step.
                const float c = lfoCos[i] * rotorCos[i] - lfoSin[i] * rotorSin[i];
                const float s = lfoSin[i] * rotorCos[i] + lfoCos[i] * rotorSin[i];
                lfoCos[i] = c;
                lfoSin[i] = s;

                y[i] = lines[i].tap (baseDelay[i] + modDepth * s);
                damped[i] += damping * (y[i] - damped[i]);
                mix[i] = gains[i] * loopAllpasses[i].process (damped[i]);
            }

            // The 8 x 8 Hadamard matrix, as a fast Walsh-Hadamard transform.
            for (size_t h = 1; h < (size_t) numLines; h <<= 1)
                for (size_t i = 0; i < (size_t) numLines; i += h << 1)
                    for (size_t j = i; j < i + h; ++j)
                    {
                        const float a = mix[j];
                        const float b = mix[j + h];
                        mix[j]     = a + b;
                        mix[j + h] = a - b;
                    }

            constexpr float norm = 0.35355339f;   // 1 / sqrt(8)
            float left = 0.0f;
            float right = 0.0f;
            for (size_t i = 0; i < (size_t) numLines; ++i)
            {
                lines[i].push (norm * mix[i] + ((i & 1) == 0 ? inL : inR));
                left  += ((i & 1) == 0 ? y[i] : -y[i]);
                right += ((i & 2) == 0 ? y[i] : -y[i]);
            }
            outL = outputScale * left;
            outR = outputScale * right;
        }

    private:
        static constexpr float outputScale = 0.25f;

        double sampleRate = 44100.0;
        std::array<DelayBuffer, (size_t) numLines> lines;
        std::array<Allpass, (size_t) numLines> loopAllpasses;
        std::array<std::array<Allpass, (size_t) numDiffusers>, 2> diffusers;

        std::array<float, (size_t) numLines> baseDelay {};
        std::array<float, (size_t) numLines> passSeconds {};
        std::array<float, (size_t) numLines> gains {};
        std::array<float, (size_t) numLines> damped {};
        std::array<float, (size_t) numLines> rotorCos {};
        std::array<float, (size_t) numLines> rotorSin {};
        std::array<float, (size_t) numLines> lfoCos {};
        std::array<float, (size_t) numLines> lfoSin {};
        float modDepth = 0.0f;
        float damping  = 1.0f;
    };
}

/**
    ReverbEngine: the host-agnostic DSP core.

    The chain, per sample:

        input ──┬──> PRE-DELAY ─> LOW CUT ─> tank (SPACE, DECAY, DAMP, FREEZE) ─> WIDTH ──┐
                └────────────────────────────── dry ──────────────────────────────── MIX ──┴─> OUTPUT

    The tank is a feedback delay network (ReverbDetail::Tank). Changing SPACE
    hands the input to a second tank set up for the new space (its input rising
    over 50 ms), while the first one's tail fades out over 300 ms, so switching
    never clicks or cuts a tail dead. FREEZE closes the tank's input and stops all its losses, so the tail
    holds as it is; letting go ramps back over 50 ms.

    MIX keeps the dry signal at full level up to 50% and the wet at full level
    from 50% up, so the middle of its travel is both, at full level.

    Every control is smoothed, so automating any of them doesn't click.

    Message thread: prepare() and reset(). Any thread: the setters (they only
    store atomics). Audio thread: process(), which allocates nothing and takes
    no locks.
*/
class ReverbEngine
{
public:
    using Space = ReverbSpaces::Space;

    static constexpr int   controlStep    = 32;     // samples between updates of the tank's losses
    static constexpr float fadeSeconds    = 0.3f;   // an old space's tail fading out
    static constexpr float fadeInSeconds  = 0.05f;  // the new space's input rising
    static constexpr float freezeSeconds  = 0.05f;

    ReverbEngine() = default;

    void prepare (double newSampleRate, int numChannels, int maxBlockSize)
    {
        sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0;
        channels   = juce::jlimit (1, 2, numChannels);
        juce::ignoreUnused (maxBlockSize);   // works sample by sample: any block size

        const int maxPreDelay = (int) std::ceil (ReverbSpaces::maxPreDelayMs * 0.001 * sampleRate) + 2;
        for (auto& buffer : preDelayBuffers)
            buffer.allocate (maxPreDelay);
        for (auto& tank : tanks)
            tank.allocate (sampleRate);

        smooth.decay.reset (sampleRate, 0.05);
        smooth.damp.reset (sampleRate, 0.05);
        smooth.lowCut.reset (sampleRate, 0.05);
        smooth.preDelay.reset (sampleRate, 0.2);
        smooth.freeze.reset (sampleRate, freezeSeconds);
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
        snap (smooth.damp);
        snap (smooth.lowCut);
        snap (smooth.preDelay);
        snap (smooth.freeze);
        snap (smooth.width);
        snap (smooth.mix);
        snap (smooth.outputGain);

        for (auto& buffer : preDelayBuffers)
            buffer.clear();
        for (auto& tank : tanks)
            tank.clear();
        lowCutState = {};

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
    void setDampHz (float hz) noexcept      { settings.dampHz.store (juce::jlimit (ReverbSpaces::minDampHz, ReverbSpaces::maxDampHz, hz)); }
    void setLowCutHz (float hz) noexcept    { settings.lowCutHz.store (juce::jlimit (ReverbSpaces::minLowCutHz, ReverbSpaces::maxLowCutHz, hz)); }
    void setWidth (float width01) noexcept  { settings.widthAmount.store (juce::jlimit (0.0f, 1.0f, width01)); }
    void setMix (float mix01) noexcept      { settings.mixAmount.store (juce::jlimit (0.0f, 1.0f, mix01)); }
    void setOutputDb (float db) noexcept    { settings.outputDb.store (db); }
    void setFreeze (bool on) noexcept       { settings.freezeOn.store (on); }

    /** MIX's two gains: the dry stays at full level up to 50%, the wet from 50%. */
    static float dryGain (float mix01) noexcept { return juce::jmin (1.0f, 2.0f * (1.0f - mix01)); }
    static float wetGain (float mix01) noexcept { return juce::jmin (1.0f, 2.0f * mix01); }

    // --- Meters (audio thread writes, one reader takes them) --------------------------

    struct Meters
    {
        float input  = 0.0f;   // peak of the input, linear
        float tail   = 0.0f;   // peak of the reverb itself (before MIX), linear
        float output = 0.0f;   // peak of the output, linear
    };

    /** The loudest of each since the last call, and starts over. For one reader (the editor). */
    Meters takeMeters() noexcept
    {
        return { inputPeak.exchange (0.0f), tailPeak.exchange (0.0f), outputPeak.exchange (0.0f) };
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
        float inPeak = 0.0f;
        float wetPeak = 0.0f;
        float outPeak = 0.0f;

        for (int start = 0; start < numSamples; start += controlStep)
        {
            const int count = juce::jmin (controlStep, numSamples - start);
            switchSpaceIfAsked();
            updateLosses (count);

            for (int i = start; i < start + count; ++i)
            {
                const float dryL = left[i];
                const float dryR = right != nullptr ? right[i] : dryL;
                inPeak = juce::jmax (inPeak, std::abs (dryL), std::abs (dryR));

                // PRE-DELAY, then LOW CUT (two one-pole highpasses: 12 dB an octave).
                preDelayBuffers[0].push (dryL);
                preDelayBuffers[1].push (dryR);
                const float delay = smooth.preDelay.getNextValue();
                const float open  = 1.0f - smooth.freeze.getNextValue();   // FREEZE closes the input
                const float inL   = open * highpass (lowCutState[0], preDelayBuffers[0].tap (delay));
                const float inR   = open * highpass (lowCutState[1], preDelayBuffers[1].tap (delay));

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
                    tanks[(size_t) active].process (in * inL, in * inR, wetL, wetR);

                    float oldL = 0.0f;
                    float oldR = 0.0f;
                    tanks[(size_t) (1 - active)].process ((1.0f - in) * inL, (1.0f - in) * inR, oldL, oldR);
                    wetL += out * oldL;
                    wetR += out * oldR;
                    --fadeLeft;
                }
                else
                {
                    tanks[(size_t) active].process (inL, inR, wetL, wetR);
                }

                // WIDTH: the wet's side signal, 0 (mono) to 100%.
                const float mid  = 0.5f * (wetL + wetR);
                const float side = 0.5f * (wetL - wetR) * smooth.width.getNextValue();
                wetL = mid + side;
                wetR = mid - side;
                if (right == nullptr)
                    wetL = mid;
                wetPeak = juce::jmax (wetPeak, std::abs (wetL), std::abs (wetR));
                scope.push (mid);

                const float m    = smooth.mix.getNextValue();
                const float gain = smooth.outputGain.getNextValue();
                const float dryG = dryGain (m);
                const float wetG = wetGain (m);
                left[i] = gain * (dryG * dryL + wetG * wetL);
                outPeak = juce::jmax (outPeak, std::abs (left[i]));
                if (right != nullptr)
                {
                    right[i] = gain * (dryG * dryR + wetG * wetR);
                    outPeak = juce::jmax (outPeak, std::abs (right[i]));
                }
            }

            tanks[0].renormalise();
            tanks[1].renormalise();
        }

        storeMax (inputPeak, inPeak);
        storeMax (tailPeak, wetPeak);
        scope.publish();
        storeMax (outputPeak, outPeak);
    }

private:
    struct HighpassState
    {
        float first  = 0.0f;
        float second = 0.0f;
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

    /** Turns the controls into the smoothers' targets. */
    void readControls() noexcept
    {
        targetSpace = ReverbSpaces::spaceFromIndex (settings.spaceIndex.load());
        smooth.decay.setTargetValue (settings.decaySeconds.load());
        smooth.damp.setTargetValue (settings.dampHz.load());
        smooth.lowCut.setTargetValue (settings.lowCutHz.load());
        smooth.preDelay.setTargetValue ((float) (settings.preDelayMs.load() * 0.001 * sampleRate));
        smooth.freeze.setTargetValue (settings.freezeOn.load() ? 1.0f : 0.0f);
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

    /** The tank's losses and the low cut, from the smoothers, `count` samples on. */
    void updateLosses (int count) noexcept
    {
        const float seconds = count > 0 ? smooth.decay.skip (count) : smooth.decay.getCurrentValue();
        const float dampHzNow = count > 0 ? smooth.damp.skip (count) : smooth.damp.getCurrentValue();
        const float cutHz = count > 0 ? smooth.lowCut.skip (count) : smooth.lowCut.getCurrentValue();
        const float dampCoefficient = ReverbSpaces::onePoleCoefficient (dampHzNow, sampleRate);
        const float frozen = smooth.freeze.getCurrentValue();

        tanks[(size_t) active].setLoss (seconds, dampCoefficient, frozen);
        if (fadeLeft > 0)
            tanks[(size_t) (1 - active)].setLoss (seconds, dampCoefficient, frozen);
        lowCutCoefficient = ReverbSpaces::onePoleCoefficient (cutHz, sampleRate);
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
        std::atomic<float> dampHz { 8000.0f };
        std::atomic<float> lowCutHz { 80.0f };
        std::atomic<float> widthAmount { 1.0f };
        std::atomic<float> mixAmount { 0.3f };
        std::atomic<float> outputDb { 0.0f };
        std::atomic<bool>  freezeOn { false };
    };
    Settings settings;

    // Meters, written by the audio thread.
    std::atomic<float> inputPeak { 0.0f };
    std::atomic<float> tailPeak { 0.0f };
    std::atomic<float> outputPeak { 0.0f };
    TailScope          scope;

    // Audio-thread state.
    double sampleRate = 44100.0;
    int    channels   = 2;
    bool   prepared   = false;

    std::array<ReverbDetail::DelayBuffer, 2> preDelayBuffers;
    std::array<ReverbDetail::Tank, 2> tanks;
    std::array<HighpassState, 2> lowCutState {};
    float lowCutCoefficient = 0.01f;

    Space targetSpace = Space::hall;
    Space activeSpace = Space::hall;
    int   active      = 0;
    int   fadeLeft    = 0;
    int   fadeLength  = 1;

    // The controls as they move, sample by sample.
    struct Smoothers
    {
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> decay { 2.0f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> damp { 8000.0f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> lowCut { 80.0f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>         preDelay { 0.0f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>         freeze { 0.0f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>         width { 1.0f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>         mix { 0.3f };
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> outputGain { 1.0f };
    };
    Smoothers smooth;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReverbEngine)
};
