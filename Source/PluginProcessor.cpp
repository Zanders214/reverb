#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "ParamIDs.h"

namespace
{
    const std::atomic<float>* find (const juce::AudioProcessorValueTreeState& state, const char* id)
    {
        auto* value = state.getRawParameterValue (id);
        jassert (value != nullptr);   // every ID here is in the layout
        return value;
    }
}

ReverbAudioProcessor::Raw::Raw (const juce::AudioProcessorValueTreeState& state)
    : decay    (find (state, ParamID::decay)),
      space    (find (state, ParamID::space)),
      preDelay (find (state, ParamID::preDelay)),
      lowCut   (find (state, ParamID::lowCut)),
      damp     (find (state, ParamID::damp)),
      width    (find (state, ParamID::width)),
      mix      (find (state, ParamID::mix)),
      output   (find (state, ParamID::output)),
      freeze   (find (state, ParamID::freeze))
{
}

ReverbAudioProcessor::ReverbAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
}

juce::AudioProcessorValueTreeState::ParameterLayout ReverbAudioProcessor::createParameterLayout()
{
    using namespace juce;

    AudioProcessorValueTreeState::ParameterLayout layout;

    const auto percentFromValue = [] (float value, int) { return String (roundToInt (value * 100.0f)) + " %"; };
    const auto hzFromValue      = [] (float value, int) { return String (ReverbSpaces::formatHz (value).data()); };

    // DECAY: 0.2 to 20 s, 2 s at the middle of the dial.
    NormalisableRange<float> decayRange (ReverbSpaces::minDecaySeconds, ReverbSpaces::maxDecaySeconds);
    decayRange.setSkewForCentre (2.0f);
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamID::decay, 1 }, "Decay", decayRange, 2.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float value, int)
        {
            return String (ReverbSpaces::formatSeconds (value).data());
        })));

    StringArray spaces;
    for (const auto* name : ReverbSpaces::spaceNames)
        spaces.add (String (name).substring (0, 1) + String (name).substring (1).toLowerCase());
    layout.add (std::make_unique<AudioParameterChoice> (
        ParameterID { ParamID::space, 1 }, "Space", spaces, (int) ReverbSpaces::Space::hall));

    NormalisableRange<float> preDelayRange (0.0f, ReverbSpaces::maxPreDelayMs);
    preDelayRange.setSkewForCentre (50.0f);
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamID::preDelay, 1 }, "Pre-Delay", preDelayRange, 20.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float value, int)
        {
            return String (roundToInt (value)) + " ms";
        })));

    NormalisableRange<float> lowCutRange (ReverbSpaces::minLowCutHz, ReverbSpaces::maxLowCutHz);
    lowCutRange.setSkewForCentre (150.0f);
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamID::lowCut, 1 }, "Low Cut", lowCutRange, 80.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction (hzFromValue)));

    NormalisableRange<float> dampRange (ReverbSpaces::minDampHz, ReverbSpaces::maxDampHz);
    dampRange.setSkewForCentre (6000.0f);
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamID::damp, 1 }, "Damp", dampRange, 8000.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction (hzFromValue)));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamID::width, 1 }, "Width",
        NormalisableRange<float> (0.0f, 1.0f), 1.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction (percentFromValue)));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamID::mix, 1 }, "Mix",
        NormalisableRange<float> (0.0f, 1.0f), 0.3f,
        AudioParameterFloatAttributes().withStringFromValueFunction (percentFromValue)));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamID::output, 1 }, "Output",
        NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f,
        AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<AudioParameterBool> (
        ParameterID { ParamID::freeze, 1 }, "Freeze", false));

    return layout;
}

void ReverbAudioProcessor::pushControls() noexcept
{
    engine.setDecaySeconds (raw.decay->load());
    engine.setSpace        (ReverbSpaces::spaceFromIndex (juce::roundToInt (raw.space->load())));
    engine.setPreDelayMs   (raw.preDelay->load());
    engine.setLowCutHz     (raw.lowCut->load());
    engine.setDampHz       (raw.damp->load());
    engine.setWidth        (raw.width->load());
    engine.setMix          (raw.mix->load());
    engine.setOutputDb     (raw.output->load());
    engine.setFreeze       (raw.freeze->load() >= 0.5f);
}

void ReverbAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    pushControls();   // so the engine starts at the current settings, not ramping to them
    engine.prepare (sampleRate, juce::jmax (getTotalNumInputChannels(), getTotalNumOutputChannels()), samplesPerBlock);
}

void ReverbAudioProcessor::releaseResources()
{
    // Nothing to free: the engine's buffers are sized once in prepareToPlay()
    // and reused, so there is no per-session allocation to release here.
}

bool ReverbAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& mainOutput = layouts.getMainOutputChannelSet();
    const auto& mainInput  = layouts.getMainInputChannelSet();

    if (mainOutput != juce::AudioChannelSet::mono()
        && mainOutput != juce::AudioChannelSet::stereo())
        return false;

    return mainInput == mainOutput;
}

void ReverbAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int totalNumInputChannels  = getTotalNumInputChannels();
    const int totalNumOutputChannels = getTotalNumOutputChannels();

    for (int i = totalNumInputChannels; i < totalNumOutputChannels; ++i)
        buffer.clear (i, 0, buffer.getNumSamples());

    pushControls();
    engine.process (buffer);
}

juce::AudioProcessorEditor* ReverbAudioProcessor::createEditor()
{
    return new ReverbAudioProcessorEditor (*this);   // NOSONAR(cpp:S5025): JUCE's API hands ownership of a raw pointer to the host wrapper
}

bool ReverbAudioProcessor::hasEditor() const            { return true; }

const juce::String ReverbAudioProcessor::getName() const { return JucePlugin_Name; }   // NOSONAR(cpp:S5951): signature fixed by juce::AudioProcessor

bool ReverbAudioProcessor::acceptsMidi() const          { return false; }
bool ReverbAudioProcessor::producesMidi() const         { return false; }
bool ReverbAudioProcessor::isMidiEffect() const         { return false; }
// The tail: PRE-DELAY, then DECAY (the time to fall 60 dB). A frozen tail
// never ends, but hosts want a number; they get the same one.
double ReverbAudioProcessor::getTailLengthSeconds() const
{
    return raw.preDelay->load() * 0.001 + raw.decay->load();
}

int ReverbAudioProcessor::getNumPrograms()              { return 1; }
int ReverbAudioProcessor::getCurrentProgram()           { return 0; }
// A single unnamed program: presets are files (PresetManager), not host programs.
void ReverbAudioProcessor::setCurrentProgram (int)      { /* only program 0 exists */ }
const juce::String ReverbAudioProcessor::getProgramName (int) { return {}; }   // NOSONAR(cpp:S5951): signature fixed by juce::AudioProcessor
void ReverbAudioProcessor::changeProgramName (int, const juce::String&) { /* the one program has no name */ }

void ReverbAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void ReverbAudioProcessor::setStateInformation (const void* data, int sizeInBytes)   // NOSONAR(cpp:S5008): signature fixed by juce::AudioProcessor
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

// This creates new instances of the plugin.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ReverbAudioProcessor();   // NOSONAR(cpp:S5025): JUCE's plug-in entry point hands over a raw pointer
}
