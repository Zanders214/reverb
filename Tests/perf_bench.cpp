// nanobench micro-benchmark for Reverb's audio callback.
//
// Measures the per-block cost of the full reverb at 48 kHz / 512, and the cost of
// a fixed reference workload on the same machine, and writes two
// github-action-benchmark "customSmallerIsBetter" JSON files:
//
//   - the gated one: the reverb's cost as a multiple of the reference's. GitHub's
//     shared runners differ in hardware (the same code has measured 23 to 47 us a
//     block from one run to the next), and a runner's speed cancels out of this
//     ratio, so a real regression stands out from which machine the run got;
//   - the raw one, charted but not gated: ns per block and the "DSP load %"
//     = ns_per_block / (blockSize / sampleRate); < 100% = real-time capable.

#define ANKERL_NANOBENCH_IMPLEMENT
#include <nanobench.h>

#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <vector>

namespace
{
    /** The reference: a block of work shaped like a reverb's (sixteen delay lines
        read and written, a one-pole lowpass on each, mixed back in) that never
        changes, so it measures the machine and not the plug-in. */
    class Reference
    {
    public:
        Reference()
        {
            for (size_t i = 0; i < lines; ++i)
                delays[i] = 1499 + 331 * (int) i;   // 31 to 141 ms at 48 kHz
        }

        float process (const float* in, int count) noexcept
        {
            float out = 0.0f;
            for (int n = 0; n < count; ++n)
            {
                float sum = 0.0f;
                for (size_t i = 0; i < lines; ++i)
                {
                    const float x = buffer[i * size + (size_t) ((write - delays[i]) & mask)];
                    state[i] += 0.3f * (x - state[i]);
                    sum += state[i];
                }
                write = (write + 1) & mask;
                for (size_t i = 0; i < lines; ++i)   // each line hears the others: a loop gain of 0.9
                    buffer[i * size + (size_t) write] = in[n] + 0.06f * (sum - state[i]);
                out += sum;
            }
            return out;
        }

    private:
        static constexpr size_t lines = 16;
        static constexpr size_t size  = 8192;
        static constexpr int    mask  = (int) size - 1;
        std::vector<float> buffer = std::vector<float> (lines * size, 0.0f);
        std::array<int, lines>   delays {};
        std::array<float, lines> state {};
        int write = 0;
    };

    double medianNs (const ankerl::nanobench::Bench& bench)
    {
        // GOTCHA: the Measure enum is nested in Result, not the namespace.
        return bench.results().back().median (ankerl::nanobench::Result::Measure::elapsed) * 1.0e9;
    }

    void writeJson (const char* path, const juce::String& entries)
    {
        juce::File::getCurrentWorkingDirectory().getChildFile (path).replaceWithText ("[\n" + entries + "]\n");
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const double sr = 48000.0;
    constexpr int bs = 512;

    ReverbAudioProcessor proc;
    proc.prepareToPlay (sr, bs);

    // A long HALL with PRE-DELAY, LOW CUT and a blend, so every stage does real work.
    *proc.getState().getRawParameterValue ("decay")    = 4.0f;
    *proc.getState().getRawParameterValue ("preDelay") = 40.0f;
    *proc.getState().getRawParameterValue ("lowCut")   = 150.0f;
    *proc.getState().getRawParameterValue ("mix")      = 0.5f;

    juce::AudioBuffer<float> buffer (2, bs);

    // A one-period sine table we copy in each block so input energy is constant.
    std::vector<float> sine ((size_t) bs);
    for (int n = 0; n < bs; ++n)
        sine[(size_t) n] = 0.25f * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                                     * 220.0 * n / sr);

    Reference reference;
    const auto runReference = [&reference, &sine]
    {
        ankerl::nanobench::Bench bench;
        bench.title ("Reference @48k/512").unit ("block").warmup (20).minEpochIterations (200);
        bench.run ("reference", [&] { ankerl::nanobench::doNotOptimizeAway (reference.process (sine.data(), bs)); });
        return medianNs (bench);
    };

    // The reference either side of the reverb, so a runner that speeds up or slows
    // down part way through moves both alike.
    const double referenceBefore = runReference();

    ankerl::nanobench::Bench bench;
    bench.title ("DSP @48k/512").unit ("block").warmup (20).minEpochIterations (200);
    bench.run ("processBlock", [&]
    {
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            buffer.copyFrom (ch, 0, sine.data(), bs);
        juce::MidiBuffer midi;
        proc.processBlock (buffer, midi);
        ankerl::nanobench::doNotOptimizeAway (buffer.getReadPointer (0)[0]);
    });
    const double ns = medianNs (bench);

    const double referenceNs = 0.5 * (referenceBefore + runReference());
    const double relative    = ns / referenceNs;
    const double budgetNs    = (double) bs / sr * 1.0e9;          // 10.67 ms @48k/512
    const double loadPct     = ns / budgetNs * 100.0;

    // github-action-benchmark "customSmallerIsBetter" schema.
    juce::String gated;
    gated << "  { \"name\": \"processBlock / reference\", \"unit\": \"x\", \"value\": " << juce::String (relative, 4) << " }\n";
    juce::String raw;
    raw << "  { \"name\": \"processBlock\",      \"unit\": \"ns/block\", \"value\": " << juce::String (ns, 3)      << " },\n"
        << "  { \"name\": \"DSP load @48k/512\", \"unit\": \"%\",        \"value\": " << juce::String (loadPct, 3) << " }\n";
    writeJson (argc > 1 ? argv[1] : "bench_result.json", gated);
    writeJson (argc > 2 ? argv[2] : "bench_raw.json", raw);

    std::printf ("processBlock=%.0f ns (%.1f%% RT load), reference=%.0f ns, relative=%.3fx\n",
                 ns, loadPct, referenceNs, relative);
    return 0;
}
