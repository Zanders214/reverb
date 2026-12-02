// RealtimeSanitizer driver for Reverb.
//
// Exercises the real audio callback under clang's -fsanitize=realtime so any
// allocation / lock / syscall on the audio thread becomes a hard failure.
// Reverb is an audio effect (no MIDI), so we drive it with a signal and an
// empty MidiBuffer, sweeping every control (and every SPACE, so the switch
// between tanks runs, and FREEZE) while it plays. Halfway through, an impulse
// response is loaded from the message thread and later cleared, so the
// convolution's fade in, its engine being swapped in, and its fade out all run
// on the audio thread too.

#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
#include "ParamIDs.h"
#include <cmath>
#include <cstdio>

int main()
{
    juce::ScopedJuceInitialiser_GUI init;

    ReverbAudioProcessor proc;
    const double sr = 48000.0;
    const int    bs = 512;
    proc.prepareToPlay (sr, bs);

    auto& state = proc.getState();
    juce::AudioBuffer<float> buffer (2, bs);
    const int   blocks = (int) (sr / bs) * 2;          // ~2 s of callbacks
    const float freq   = 220.0f;
    double      phase  = 0.0;
    const double inc   = 2.0 * juce::MathConstants<double>::pi * freq / sr;

    // A recorded room's first moments, written to a file as the plug-in would load one.
    const auto irFile = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("reverb-rt-check-ir.wav");
    {
        juce::AudioBuffer<float> ir (2, (int) (0.3 * sr));
        juce::Random random (5);
        for (int ch = 0; ch < 2; ++ch)
            for (int n = 0; n < ir.getNumSamples(); ++n)
                ir.setSample (ch, n, (random.nextFloat() - 0.5f) * std::exp (-10.0f * (float) n / (float) sr));
        irFile.deleteFile();
        juce::WavAudioFormat wav;
        if (auto stream = irFile.createOutputStream())
            if (std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), sr, 2, 24, {}, 0)); writer != nullptr)
            {
                stream.release();   // the writer owns it now
                writer->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples());
            }
    }

    for (int b = 0; b < blocks; ++b)
    {
        if (b == blocks / 3 && proc.loadEarlyResponse (irFile).isNotEmpty())
        {
            std::printf ("FAIL: the impulse response didn't load\n");
            return 1;
        }
        if (b == 2 * blocks / 3)
            proc.clearEarlyResponse();
        if (b >= blocks / 3)
            juce::Thread::sleep (1);   // time for the background thread to build the convolution
        // Move every control while it plays: the smoothers, the tanks' losses,
        // the SPACE switch (a tank cleared and set up on the audio thread) and FREEZE.
        const float sweep = (float) b / (float) blocks;
        *state.getRawParameterValue (ParamID::decay)    = 0.2f + 19.8f * sweep;
        *state.getRawParameterValue (ParamID::space)    = (float) ((b / 12) % 4);
        *state.getRawParameterValue (ParamID::preDelay) = 250.0f * (1.0f - sweep);
        *state.getRawParameterValue (ParamID::lowCut)   = 20.0f + 980.0f * sweep;
        *state.getRawParameterValue (ParamID::damp)     = 1000.0f + 19000.0f * (1.0f - sweep);
        *state.getRawParameterValue (ParamID::bass)     = 0.25f + 3.75f * sweep;
        *state.getRawParameterValue (ParamID::early)    = 1.0f - sweep;
        *state.getRawParameterValue (ParamID::width)    = sweep;
        *state.getRawParameterValue (ParamID::mix)      = 0.5f + 0.5f * sweep;
        *state.getRawParameterValue (ParamID::freeze)   = (b / 20) % 3 == 2 ? 1.0f : 0.0f;

        for (int n = 0; n < bs; ++n)
        {
            const float s = (float) std::sin (phase);
            phase += inc;
            if (phase > 2.0 * juce::MathConstants<double>::pi)
                phase -= 2.0 * juce::MathConstants<double>::pi;
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                buffer.setSample (ch, n, s * 0.5f);
        }

        juce::MidiBuffer midi;                          // effect: stays empty
        proc.processBlock (buffer, midi);               // exercises the annotated DSP
        if (b % 4 == 0)
            proc.takeMeters();                          // the editor's read, from the audio thread here
    }

    irFile.deleteFile();
    std::printf ("PASS: %d blocks with every control and space sweeping, an impulse response loaded and cleared, "
                 "no RT-safety violations\n", blocks);
    return 0;
}
