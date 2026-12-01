/*
    ReverbEngine unit tests.

    Headless and framework-free: plain check() asserts plus an int main() that
    returns non-zero on failure, so it runs on any platform without a display and
    plugs straight into CTest. The tank is measured through the real engine: the
    decay time each space actually gives, where the tail starts, what DAMP,
    LOW CUT, WIDTH and FREEZE do to it, that changing SPACE keeps the tail and
    doesn't click, that nothing runs away whatever the settings, and that the
    reverb's sound reaches the editor's waterfall (TailScope).
*/

#include "ReverbEngine.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace
{
int failures = 0;

void check (bool condition, const std::string& message)
{
    std::printf ("  [%s] %s\n", condition ? "PASS" : "FAIL", message.c_str());
    if (! condition)
        ++failures;
}

bool approx (float a, float b, float tolerance) { return std::abs (a - b) <= tolerance; }

using Space = ReverbSpaces::Space;
constexpr std::array<Space, 4> allSpaces { Space::room, Space::hall, Space::plate, Space::chamber };

std::string nameOf (Space s) { return ReverbSpaces::spaceNames[(size_t) s]; }

constexpr double kRate  = 48000.0;
constexpr int    kBlock = 512;

int samples (double seconds) { return (int) std::lround (seconds * kRate); }

/** Runs `buffer` through `engine` in host-sized blocks, in place. */
void run (ReverbEngine& engine, juce::AudioBuffer<float>& buffer, int block = kBlock)
{
    for (int start = 0; start < buffer.getNumSamples(); start += block)
    {
        const int count = juce::jmin (block, buffer.getNumSamples() - start);
        juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), start, count);
        engine.process (view);
    }
}

/** An engine set to the reverb alone (MIX 100%), every filter wide open. */
void prepareWet (ReverbEngine& engine, Space space, float decay, int channels = 2)
{
    engine.setSpace (space);
    engine.setDecaySeconds (decay);
    engine.setPreDelayMs (0.0f);
    engine.setLowCutHz (ReverbSpaces::minLowCutHz);
    engine.setDampHz (ReverbSpaces::maxDampHz);
    engine.setWidth (1.0f);
    engine.setMix (1.0f);
    engine.setOutputDb (0.0f);
    engine.setFreeze (false);
    engine.prepare (kRate, channels, kBlock);
}

juce::AudioBuffer<float> impulse (int length, int channels = 2)
{
    juce::AudioBuffer<float> buffer (channels, length);
    buffer.clear();
    for (int ch = 0; ch < channels; ++ch)
        buffer.setSample (ch, 0, 1.0f);
    return buffer;
}

juce::AudioBuffer<float> noise (int length, float amplitude, int channels = 2, unsigned seed = 1)
{
    std::mt19937 random (seed);
    std::uniform_real_distribution<float> uniform (-amplitude, amplitude);
    juce::AudioBuffer<float> buffer (channels, length);
    for (int ch = 0; ch < channels; ++ch)
        for (int i = 0; i < length; ++i)
            buffer.setSample (ch, i, uniform (random));
    return buffer;
}

juce::AudioBuffer<float> sine (double freq, float amplitude, int length, int channels = 2)
{
    juce::AudioBuffer<float> buffer (channels, length);
    for (int ch = 0; ch < channels; ++ch)
        for (int i = 0; i < length; ++i)
            buffer.setSample (ch, i, amplitude * (float) std::sin (2.0 * juce::MathConstants<double>::pi * freq * i / kRate));
    return buffer;
}

float rms (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
{
    double sum = 0.0;
    for (int i = start; i < start + length; ++i)
        sum += (double) buffer.getSample (channel, i) * buffer.getSample (channel, i);
    return (float) std::sqrt (sum / length);
}

/** The tail's decay time (to -60 dB) from an impulse response, by Schroeder's
    backward integration, fitted between -5 and -25 dB (the usual T20). */
float measureRt60 (const juce::AudioBuffer<float>& response)
{
    const int n = response.getNumSamples();
    std::vector<double> energy ((size_t) n + 1, 0.0);
    for (int i = n - 1; i >= 0; --i)
    {
        const double l = response.getSample (0, i), r = response.getSample (1, i);
        energy[(size_t) i] = energy[(size_t) i + 1] + l * l + r * r;
    }
    const double total = energy[0];
    int at5 = -1, at25 = -1;
    for (int i = 0; i < n; ++i)
    {
        const double db = 10.0 * std::log10 (energy[(size_t) i] / total + 1.0e-30);
        if (at5 < 0 && db <= -5.0)  at5 = i;
        if (at25 < 0 && db <= -25.0) { at25 = i; break; }
    }
    if (at5 < 0 || at25 <= at5)
        return -1.0f;
    return (float) (3.0 * (at25 - at5) / kRate);   // 20 dB in that span: x3 for 60 dB
}

/** The energy above ~5 kHz relative to the whole, over a span of channel 0
    (a first difference is a gentle highpass, rising 6 dB an octave). */
float brightness (const juce::AudioBuffer<float>& buffer, int start, int length)
{
    double high = 0.0, all = 0.0;
    for (int i = start + 1; i < start + length; ++i)
    {
        const double x = buffer.getSample (0, i);
        const double d = x - buffer.getSample (0, i - 1);
        high += d * d;
        all  += x * x;
    }
    return (float) (high / (all + 1.0e-30));
}

// ---- The spaces -------------------------------------------------------------------
void testSpaces()
{
    std::printf ("Spaces:\n");
    bool sane = true;
    for (const auto s : allSpaces)
    {
        const auto& d = ReverbSpaces::design (s);
        for (size_t i = 0; i < d.lineMs.size(); ++i)
            sane = sane && d.lineMs[i] > d.modulationMs + 1.0f && d.lineMs[i] <= ReverbSpaces::longestLineMs()
                   && d.loopAllpassMs[i] > 0.0f && d.loopAllpassMs[i] <= ReverbSpaces::longestLoopAllpassMs();
        sane = sane && d.diffusion > 0.0f && d.diffusion < 1.0f && d.loopDiffusion > 0.0f && d.loopDiffusion < 1.0f;
    }
    check (sane, "every space's lines are longer than their drift, and its allpasses are stable");

    const auto& room = ReverbSpaces::design (Space::room);
    const auto& hall = ReverbSpaces::design (Space::hall);
    check (room.lineMs.back() < hall.lineMs.front(), "ROOM's longest line is shorter than HALL's shortest");

    const float g = ReverbSpaces::lineGain (0.05f, 2.0f);
    check (approx (ReverbSpaces::gainToDb (std::pow (g, 2.0f / 0.05f)), -60.0f, 0.01f),
           "a line loses its share: 60 dB over DECAY, pass after pass");
    check (ReverbSpaces::spaceFromIndex (-3) == Space::room && ReverbSpaces::spaceFromIndex (9) == Space::chamber,
           "a space index out of range is clamped");
    check (std::string (ReverbSpaces::formatSeconds (0.85f).data()) == "850 ms"
             && std::string (ReverbSpaces::formatSeconds (2.4f).data()) == "2.40 s"
             && std::string (ReverbSpaces::formatSeconds (12.0f).data()) == "12.0 s",
           "times read as 850 ms, 2.40 s, 12.0 s");
    check (std::string (ReverbSpaces::formatHz (80.0f).data()) == "80 Hz" && std::string (ReverbSpaces::formatHz (8000.0f).data()) == "8.0 kHz",
           "frequencies read as 80 Hz, 8.0 kHz");
    check (approx (ReverbEngine::dryGain (0.0f), 1.0f, 0.0f) && approx (ReverbEngine::wetGain (0.0f), 0.0f, 0.0f)
             && approx (ReverbEngine::dryGain (0.5f), 1.0f, 0.0f) && approx (ReverbEngine::wetGain (0.5f), 1.0f, 0.0f)
             && approx (ReverbEngine::dryGain (1.0f), 0.0f, 0.0f) && approx (ReverbEngine::dryGain (0.75f), 0.5f, 1.0e-6f),
           "MIX: dry at full level to 50%, the reverb at full level from 50%");
}

// ---- The engine ---------------------------------------------------------------------
void testDryPath()
{
    std::printf ("Dry path:\n");
    ReverbEngine engine;
    prepareWet (engine, Space::hall, 2.0f);
    engine.setMix (0.0f);
    engine.reset();

    auto input = noise (kBlock * 8, 0.5f);
    auto output = input;
    run (engine, output);
    float worst = 0.0f;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < output.getNumSamples(); ++i)
            worst = juce::jmax (worst, std::abs (output.getSample (ch, i) - input.getSample (ch, i)));
    check (juce::exactlyEqual (worst, 0.0f), "MIX 0%: the dry signal passes untouched, with no delay");

    engine.setOutputDb (-12.0f);
    engine.reset();
    output = input;
    run (engine, output);
    check (approx (output.getSample (0, 1000) / input.getSample (0, 1000), ReverbSpaces::dbToGain (-12.0f), 1.0e-5f),
           "OUTPUT -12 dB scales it by exactly -12 dB");
}

void testPreDelay()
{
    std::printf ("Pre-delay:\n");
    for (const float ms : { 0.0f, 50.0f, 200.0f })
    {
        ReverbEngine engine;
        prepareWet (engine, Space::plate, 1.0f);
        engine.setPreDelayMs (ms);
        engine.reset();
        auto response = impulse (samples (0.5));
        run (engine, response);

        int first = -1;
        for (int i = 0; i < response.getNumSamples() && first < 0; ++i)
            if (std::abs (response.getSample (0, i)) > 1.0e-4f || std::abs (response.getSample (1, i)) > 1.0e-4f)
                first = i;
        const float onsetMs = (float) (first * 1000.0 / kRate);
        const float shortest = ReverbSpaces::design (Space::plate).lineMs.front();
        check (first >= 0 && onsetMs >= ms - 0.05f && onsetMs <= ms + shortest + 6.0f,
               "PRE-DELAY " + std::to_string ((int) ms) + " ms: the tail starts " + std::to_string (onsetMs).substr (0, 5)
                   + " ms after the sound, not before");
    }

    ReverbEngine engine;
    prepareWet (engine, Space::hall, 2.0f);
    engine.setPreDelayMs (50.0f);
    engine.reset();
    auto response = impulse (samples (0.1));
    run (engine, response);
    check (response.getMagnitude (0, samples (0.049)) < 1.0e-6f, "at MIX 100% none of the dry signal comes through");
}

void testDecayTimes()
{
    std::printf ("Decay times (measured, T20):\n");
    for (const auto space : allSpaces)
        for (const float decay : { 1.0f, 3.0f })
        {
            ReverbEngine engine;
            prepareWet (engine, space, decay);
            auto response = impulse (samples (decay * 1.6 + 0.3));
            run (engine, response);
            const float measured = measureRt60 (response);
            check (measured > decay * 0.85f && measured < decay * 1.15f,
                   nameOf (space) + " at DECAY " + std::to_string (decay).substr (0, 3) + " s rings for "
                       + std::to_string (measured).substr (0, 4) + " s (within 15%)");
        }

    ReverbEngine shortEngine, longEngine;
    prepareWet (shortEngine, Space::hall, 0.5f);
    prepareWet (longEngine, Space::hall, 8.0f);
    auto shortTail = impulse (samples (2.0));
    auto longTail  = impulse (samples (2.0));
    run (shortEngine, shortTail);
    run (longEngine, longTail);
    check (rms (longTail, 0, samples (1.5), samples (0.5)) > 100.0f * rms (shortTail, 0, samples (1.5), samples (0.5)),
           "a long DECAY is still ringing when a short one has died away");
}

void testDampAndLowCut()
{
    std::printf ("DAMP and LOW CUT:\n");
    const auto tail = [] (float dampHz, float lowCutHz, juce::AudioBuffer<float> input)
    {
        ReverbEngine engine;
        prepareWet (engine, Space::hall, 2.5f);
        engine.setDampHz (dampHz);
        engine.setLowCutHz (lowCutHz);
        engine.reset();
        run (engine, input);
        return input;
    };

    const auto bright = tail (20000.0f, 20.0f, impulse (samples (1.5)));
    const auto dark   = tail (1500.0f, 20.0f, impulse (samples (1.5)));
    check (brightness (dark, samples (0.6), samples (0.4)) < 0.3f * brightness (bright, samples (0.6), samples (0.4)),
           "a low DAMP makes the tail much darker");
    check (rms (dark, 0, samples (0.6), samples (0.4)) < rms (bright, 0, samples (0.6), samples (0.4)),
           "and fades it faster overall");

    const auto open = tail (8000.0f, 20.0f, sine (60.0, 0.5f, samples (1.0)));
    const auto cut  = tail (8000.0f, 1000.0f, sine (60.0, 0.5f, samples (1.0)));
    check (rms (cut, 0, samples (0.5), samples (0.5)) < 0.05f * rms (open, 0, samples (0.5), samples (0.5)),
           "LOW CUT at 1 kHz keeps a 60 Hz bass out of the reverb (more than 26 dB down)");
}

void testFreeze()
{
    std::printf ("FREEZE:\n");
    ReverbEngine engine;
    prepareWet (engine, Space::hall, 1.0f);

    auto burst = noise (samples (0.2), 0.5f);
    run (engine, burst);
    engine.setFreeze (true);
    auto held = juce::AudioBuffer<float> (2, samples (4.0));
    held.clear();
    run (engine, held);
    const float early = rms (held, 0, samples (0.5), samples (0.5));
    const float late  = rms (held, 0, samples (3.5), samples (0.5));
    check (early > 0.01f, "the tail is held when FREEZE goes on");
    check (late > 0.5f * early, "and four seconds on (four DECAYs) it is still within 6 dB, not 240 dB down");

    // Frozen, nothing new goes in.
    ReverbEngine empty;
    prepareWet (empty, Space::hall, 2.0f);
    empty.setFreeze (true);
    empty.reset();
    auto loud = noise (samples (0.5), 0.8f);
    run (empty, loud);
    check (loud.getMagnitude (0, loud.getNumSamples()) < 1.0e-4f, "frozen empty, a loud input stays out");

    // Let go: it decays again.
    engine.setFreeze (false);
    auto released = juce::AudioBuffer<float> (2, samples (2.0));
    released.clear();
    run (engine, released);
    check (rms (released, 0, samples (1.5), samples (0.5)) < 0.05f * late, "letting go, the tail dies away again");
}

void testWidth()
{
    std::printf ("WIDTH:\n");
    const auto correlation = [] (const juce::AudioBuffer<float>& b, int start, int length)
    {
        double lr = 0.0, ll = 0.0, rr = 0.0;
        for (int i = start; i < start + length; ++i)
        {
            const double l = b.getSample (0, i), r = b.getSample (1, i);
            lr += l * r; ll += l * l; rr += r * r;
        }
        return (float) (lr / std::sqrt (ll * rr + 1.0e-30));
    };

    ReverbEngine wide;
    prepareWet (wide, Space::hall, 2.0f);
    auto stereo = noise (samples (1.0), 0.3f, 2, 7);
    for (int i = 0; i < stereo.getNumSamples(); ++i)
        stereo.setSample (1, i, stereo.getSample (0, i));   // a mono source
    run (wide, stereo);
    check (std::abs (correlation (stereo, samples (0.3), samples (0.6))) < 0.5f,
           "WIDTH 100%: a mono source comes back wide (left and right largely uncorrelated)");

    ReverbEngine narrow;
    prepareWet (narrow, Space::hall, 2.0f);
    narrow.setWidth (0.0f);
    narrow.reset();
    auto mono = noise (samples (1.0), 0.3f, 2, 7);
    run (narrow, mono);
    float worst = 0.0f;
    for (int i = 0; i < mono.getNumSamples(); ++i)
        worst = juce::jmax (worst, std::abs (mono.getSample (0, i) - mono.getSample (1, i)));
    check (worst < 1.0e-6f, "WIDTH 0%: the reverb is mono");
}

void testSpaceChange()
{
    std::printf ("Changing SPACE:\n");
    // A low sine through the reverb alone: smooth, so a click would stand out.
    ReverbEngine engine;
    prepareWet (engine, Space::hall, 3.0f);
    auto before = sine (110.0, 0.5f, samples (1.0));
    run (engine, before);

    engine.setSpace (Space::plate);
    auto after = sine (110.0, 0.5f, samples (0.5));
    run (engine, after);

    // A click is a corner in the wave: a large second difference. A low sine's
    // tail has almost none, however loud it gets (only a loud tail's level, not
    // its corners, changes when the new space builds up).
    const auto sharpest = [] (const juce::AudioBuffer<float>& b, int start, int length, float x1, float x2)
    {
        float worst = 0.0f;
        for (int i = start; i < start + length; ++i)
        {
            const float x = b.getSample (0, i);
            worst = juce::jmax (worst, std::abs (x - 2.0f * x1 + x2) / juce::jmax (1.0e-3f, std::abs (x1) + 0.1f));
            x2 = x1;
            x1 = x;
        }
        return worst;
    };

    // The same sine through PLATE alone, settled, for its own corners.
    ReverbEngine plate;
    prepareWet (plate, Space::plate, 3.0f);
    auto plateOnly = sine (110.0, 0.5f, samples (1.5));
    run (plate, plateOnly);

    const int  end      = before.getNumSamples();
    const float settled = juce::jmax (sharpest (before, samples (0.5), samples (0.5), before.getSample (0, samples (0.5) - 1), before.getSample (0, samples (0.5) - 2)),
                                      sharpest (plateOnly, samples (1.0), samples (0.5), plateOnly.getSample (0, samples (1.0) - 1), plateOnly.getSample (0, samples (1.0) - 2)));
    const float across  = sharpest (after, 0, samples (0.4), before.getSample (0, end - 1), before.getSample (0, end - 2));
    check (across < 1.5f * settled, "the switch doesn't click (sharpest corner " + std::to_string (across).substr (0, 6)
                                        + ", the spaces' own " + std::to_string (settled).substr (0, 6) + ")");
    check (rms (after, 0, 0, samples (0.05)) > 0.5f * rms (before, 0, samples (0.9), samples (0.1)),
           "the old space's tail carries on through the switch rather than cutting out");

    // A change during the fade waits for it, then happens.
    engine.setSpace (Space::room);
    auto pending = juce::AudioBuffer<float> (2, samples (0.1));
    pending.clear();
    run (engine, pending);
    engine.setSpace (Space::chamber);
    auto later = noise (samples (1.0), 0.2f);
    run (engine, later);
    check (later.getMagnitude (0, later.getNumSamples()) > 0.0f && std::isfinite (later.getMagnitude (0, later.getNumSamples())),
           "a second change in quick succession is taken in turn");
}

void testStabilityAndMeters()
{
    std::printf ("Stability and meters:\n");
    bool finite = true;
    float loudest = 0.0f;
    for (const auto space : allSpaces)
        for (const bool frozen : { false, true })
        {
            ReverbEngine engine;
            prepareWet (engine, space, ReverbSpaces::maxDecaySeconds);
            engine.setDampHz (ReverbSpaces::maxDampHz);
            engine.reset();
            auto input = noise (samples (frozen ? 1.0 : 5.0), 1.0f, 2, 3);
            run (engine, input, 333);
            if (frozen)
            {
                engine.setFreeze (true);
                auto hold = juce::AudioBuffer<float> (2, samples (5.0));
                hold.clear();
                run (engine, hold, 333);
                input = hold;
            }
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < input.getNumSamples(); ++i)
                {
                    finite = finite && std::isfinite (input.getSample (ch, i));
                    loudest = juce::jmax (loudest, std::abs (input.getSample (ch, i)));
                }
        }
    check (finite, "full-scale noise at the longest DECAY, frozen or not: never NaN or infinite");
    check (loudest < 20.0f, "and bounded (peak " + std::to_string (loudest).substr (0, 5) + ")");

    ReverbEngine engine;
    prepareWet (engine, Space::hall, 2.0f);
    engine.setMix (0.5f);
    engine.reset();
    auto input = noise (samples (0.5), 0.5f);
    run (engine, input);
    const auto meters = engine.takeMeters();
    check (approx (meters.input, 0.5f, 0.01f) && meters.tail > 0.01f && meters.output > 0.1f, "the meters follow the audio");
    const auto again = engine.takeMeters();
    check (juce::exactlyEqual (again.input, 0.0f) && juce::exactlyEqual (again.tail, 0.0f), "and start over once read");

    // reset() empties the tank: silence in, silence out.
    engine.reset();
    juce::AudioBuffer<float> silence (2, kBlock);
    silence.clear();
    engine.process (silence);
    check (silence.getMagnitude (0, kBlock) < 1.0e-9f, "after reset() the tail is gone");

    // A long silence after a sound decays to nothing, without NaNs.
    ReverbEngine decaying;
    prepareWet (decaying, Space::plate, 1.0f);
    auto ring = impulse (samples (20.0));
    run (decaying, ring);
    check (std::isfinite (ring.getMagnitude (0, ring.getNumSamples())) && ring.getMagnitude (samples (19.0), samples (1.0)) < 1.0e-6f,
           "twenty DECAYs later it has died away completely");

    // Sample rates and block sizes the host may use.
    bool everyRate = true;
    for (const double rate : { 22050.0, 44100.0, 96000.0, 192000.0 })
    {
        ReverbEngine e;
        e.setMix (1.0f);
        e.prepare (rate, 2, 64);
        juce::AudioBuffer<float> b (2, 1000);
        b.clear();
        b.setSample (0, 0, 1.0f);
        for (int k = 0; k < 20; ++k)
        {
            e.process (b);
            everyRate = everyRate && std::isfinite (b.getMagnitude (0, 1000)) && b.getMagnitude (0, 1000) < 10.0f;
            b.clear();
        }
    }
    check (everyRate, "runs at 22.05 to 192 kHz, with blocks of any size");
}

void testScope()
{
    std::printf ("Scope (the reverb's sound, for the waterfall):\n");
    auto scope = std::make_unique<TailScope>();
    for (int i = 0; i < 40000; ++i)
        scope->push ((float) i);
    check (scope->getWritten() == 0, "nothing shows until the block is published");
    scope->publish();
    check (scope->getWritten() == 40000, "then the reader sees every sample written");

    std::vector<float> latest (100);
    scope->read (40000, latest.data(), latest.size());
    bool inOrder = true;
    for (size_t i = 0; i < latest.size(); ++i)
        inOrder = inOrder && approx (latest[i], (float) (39900 + i), 0.0f);
    check (inOrder, "and reads back the latest samples in order, across the ring's wrap");

    auto fresh = std::make_unique<TailScope>();
    for (int i = 0; i < 50; ++i)
        fresh->push ((float) i);
    fresh->publish();
    std::vector<float> early (100);
    fresh->read (fresh->getWritten(), early.data(), early.size());
    check (approx (early[0], 0.0f, 0.0f) && approx (early[49], 0.0f, 0.0f) && approx (early[50], 0.0f, 0.0f)
             && approx (early[99], 49.0f, 0.0f),
           "samples from before the start read as silence");

    ReverbEngine engine;
    prepareWet (engine, Space::hall, 2.0f);
    engine.setMix (0.0f);
    auto input = noise (samples (0.5), 0.5f);
    run (engine, input);
    const auto& tail = engine.getScope();
    std::vector<float> heard (4096);
    tail.read (tail.getWritten(), heard.data(), heard.size());
    float loudest = 0.0f;
    for (const float x : heard)
        loudest = juce::jmax (loudest, std::abs (x));
    check (tail.getWritten() == (std::uint64_t) samples (0.5), "the engine writes every sample it plays");
    check (loudest > 0.01f, "the reverb's own sound, even with MIX at 0%");
}

void testMono()
{
    std::printf ("Mono:\n");
    ReverbEngine engine;
    prepareWet (engine, Space::room, 1.0f, 1);
    auto buffer = impulse (samples (0.5), 1);
    run (engine, buffer);
    check (buffer.getMagnitude (0, samples (0.01), samples (0.3)) > 1.0e-3f, "a mono engine reverberates its one channel");

    // A buffer with more channels than prepared: the extra one is left as it is.
    auto wide = noise (kBlock, 0.5f, 2);
    const auto untouched = wide.getSample (1, 100);
    engine.process (wide);
    check (juce::exactlyEqual (wide.getSample (1, 100), untouched), "channels beyond those prepared pass through");

    ReverbEngine unprepared;
    auto ignored = noise (kBlock, 0.5f, 2);
    const auto same = ignored.getSample (0, 10);
    unprepared.process (ignored);
    unprepared.reset();
    check (juce::exactlyEqual (ignored.getSample (0, 10), same), "an engine that was never prepared leaves the audio alone");
}
} // namespace

int main()
{
    std::printf ("ReverbEngine tests\n==================\n");

    testSpaces();
    testDryPath();
    testPreDelay();
    testDecayTimes();
    testDampAndLowCut();
    testFreeze();
    testWidth();
    testSpaceChange();
    testStabilityAndMeters();
    testScope();
    testMono();

    std::printf ("\n%s\n", failures == 0 ? "ALL TESTS PASSED" : "SOME TESTS FAILED");
    return failures == 0 ? 0 : 1;
}
