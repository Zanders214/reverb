#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "PresetManager.h"
#include "ReverbEngine.h"

/**
    ReverbAudioProcessor

    Thin host wrapper around ReverbEngine. It owns the parameter state and
    feeds the engine's controls each block; all DSP lives in ReverbEngine.
    Beside the engine sit the presets, saved as files (PresetManager).
*/
class ReverbAudioProcessor : public juce::AudioProcessor
{
public:
    ReverbAudioProcessor();
    ~ReverbAudioProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;   // keep the double-precision overload visible

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    const juce::String getName() const override;
    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState&       getState() noexcept       { return apvts; }
    const juce::AudioProcessorValueTreeState& getState() const noexcept { return apvts; }

    PresetManager& getPresets() noexcept { return presets; }

    /** The engine's meters since the last call (for the editor). */
    ReverbEngine::Meters takeMeters() noexcept { return engine.takeMeters(); }

    /** The reverb's own sound, as it plays, for the editor's tank. */
    const TailScope& getTailScope() const noexcept { return engine.getScope(); }

    // --- A recorded room's first moments, as the early reflections (message thread) ---

    static constexpr double earlyResponseSeconds     = 0.1;    // how much of an impulse response is used,
    static constexpr double earlyResponseFadeSeconds = 0.03;   // the last of it fading out

    /** Loads an impulse response file's first 100 ms in place of the space's own
        early reflections; it is kept with the project and with presets. An
        error message, or empty. */
    juce::String loadEarlyResponse (const juce::File& file);

    /** Back to the space's own early reflections. */
    void clearEarlyResponse();

    /** The impulse response in use, or none. */
    juce::File getEarlyResponse() const { return earlyResponse; }

    /** An impulse response's first moments, as they are convolved: from where
        it starts (within 40 dB of its peak), 100 ms long, fading out over the
        last 30, at most two channels, each with an energy of 1 on average.
        Empty if it is silent. */
    static juce::AudioBuffer<float> earlyResponseHead (const juce::AudioBuffer<float>& source, double rate);

    static constexpr const char* earlyResponseKey = "earlyResponse";

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void pushControls() noexcept;

    juce::AudioProcessorValueTreeState apvts;

    // The parameters' live values, found once by name; the audio thread reads them.
    struct Raw
    {
        explicit Raw (const juce::AudioProcessorValueTreeState& state);
        const std::atomic<float>* decay;
        const std::atomic<float>* space;
        const std::atomic<float>* preDelay;
        const std::atomic<float>* lowCut;
        const std::atomic<float>* bass;
        const std::atomic<float>* damp;
        const std::atomic<float>* early;
        const std::atomic<float>* width;
        const std::atomic<float>* mix;
        const std::atomic<float>* output;
        const std::atomic<float>* freeze;
    };
    Raw raw { apvts };

    ReverbEngine engine;
    juce::File   earlyResponse;
    PresetManager   presets { *this };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReverbAudioProcessor)
};
