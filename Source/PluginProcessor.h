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

    /** The reverb's own sound, as it plays, for the editor's waterfall. */
    const TailScope& getTailScope() const noexcept { return engine.getScope(); }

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
        const std::atomic<float>* damp;
        const std::atomic<float>* width;
        const std::atomic<float>* mix;
        const std::atomic<float>* output;
        const std::atomic<float>* freeze;
    };
    Raw raw { apvts };

    ReverbEngine engine;
    PresetManager   presets { *this };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReverbAudioProcessor)
};
