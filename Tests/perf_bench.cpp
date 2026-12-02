// nanobench micro-benchmark for Reverb's audio callback.
//
// Measures the per-block cost of the full reverb at 48 kHz / 512 and emits
// a github-action-benchmark "customSmallerIsBetter" JSON file so the perf workflow
// can chart the trend and alert on regressions. The headline metric is the
// "DSP load %" = ns_per_block / (blockSize / sampleRate); < 100% = real-time capable.
//
// `perf_bench --blocks N` instead processes N blocks and exits, timing nothing, for
// counting instructions under valgrind: CI runs it at two lengths and takes the
// difference, so the setup cancels out and what's left is the reverb's own work
// per block, the same on whichever runner the run gets.

#define ANKERL_NANOBENCH_IMPLEMENT
#include <nanobench.h>

#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const double sr = 48000.0;
    const int    bs = 512;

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

    const auto processOne = [&]
    {
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            buffer.copyFrom (ch, 0, sine.data(), bs);
        juce::MidiBuffer midi;
        proc.processBlock (buffer, midi);
    };

    if (argc > 2 && std::strcmp (argv[1], "--blocks") == 0)
    {
        const int blocks = std::atoi (argv[2]);
        for (int b = 0; b < blocks; ++b)
            processOne();
        std::printf ("processed %d blocks (%g)\n", blocks, (double) buffer.getReadPointer (0)[0]);
        return 0;
    }

    ankerl::nanobench::Bench bench;
    bench.title ("DSP @48k/512").unit ("block").warmup (20).minEpochIterations (200);
    bench.run ("processBlock", [&]
    {
        processOne();
        ankerl::nanobench::doNotOptimizeAway (buffer.getReadPointer (0)[0]);
    });

    // GOTCHA: the Measure enum is nested in Result, not the namespace.
    const double ns       = bench.results().back().median (ankerl::nanobench::Result::Measure::elapsed) * 1.0e9;
    const double budgetNs = (double) bs / sr * 1.0e9;          // 10.67 ms @48k/512
    const double loadPct  = ns / budgetNs * 100.0;

    // github-action-benchmark "customSmallerIsBetter" schema:
    juce::String json;
    json << "[\n"
         << "  { \"name\": \"processBlock\",      \"unit\": \"ns/block\", \"value\": " << juce::String (ns, 3)      << " },\n"
         << "  { \"name\": \"DSP load @48k/512\", \"unit\": \"%\",        \"value\": " << juce::String (loadPct, 3) << " }\n"
         << "]\n";
    const juce::String out = (argc > 1) ? juce::String (argv[1]) : juce::String ("bench_result.json");
    juce::File::getCurrentWorkingDirectory().getChildFile (out).replaceWithText (json);
    std::printf ("processBlock=%.0f ns (%.1f%% RT load)\n", ns, loadPct);
    return 0;
}
