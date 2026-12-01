// RealtimeSanitizer driver for Reverb.
//
// Exercises the real audio callback under clang's -fsanitize=realtime so any
// allocation / lock / syscall on the audio thread becomes a hard failure.
// Reverb is an audio effect (no MIDI), so we drive it with a signal and an
// empty MidiBuffer, sweeping every control (and every SPACE, so the switch
// between tanks runs, and FREEZE) while it plays.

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

    for (int b = 0; b < blocks; ++b)
    {
        // Move every control while it plays: the smoothers, the tanks' losses,
        // the SPACE switch (a tank cleared and set up on the audio thread) and FREEZE.
        const float sweep = (float) b / (float) blocks;
        *state.getRawParameterValue (ParamID::decay)    = 0.2f + 19.8f * sweep;
        *state.getRawParameterValue (ParamID::space)    = (float) ((b / 12) % 4);
        *state.getRawParameterValue (ParamID::preDelay) = 250.0f * (1.0f - sweep);
        *state.getRawParameterValue (ParamID::lowCut)   = 20.0f + 980.0f * sweep;
        *state.getRawParameterValue (ParamID::damp)     = 1000.0f + 19000.0f * (1.0f - sweep);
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

    std::printf ("PASS: %d blocks with every control and space sweeping, no RT-safety violations\n", blocks);
    return 0;
}
