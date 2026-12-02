#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "ParamIDs.h"

#include <juce_audio_formats/juce_audio_formats.h>

namespace
{
    const std::atomic<float>* find (const juce::AudioProcessorValueTreeState& state, const char* id)
    {
        const auto* value = state.getRawParameterValue (id);
        jassert (value != nullptr);   // every ID here is in the layout
        return value;
    }
}

ReverbAudioProcessor::Raw::Raw (const juce::AudioProcessorValueTreeState& state)
    : decay    (find (state, ParamID::decay)),
      space    (find (state, ParamID::space)),
      preDelay (find (state, ParamID::preDelay)),
      lowCut   (find (state, ParamID::lowCut)),
      bass     (find (state, ParamID::bass)),
      damp     (find (state, ParamID::damp)),
      early    (find (state, ParamID::early)),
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
    NormalisableRange decayRange (ReverbSpaces::minDecaySeconds, ReverbSpaces::maxDecaySeconds);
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

    NormalisableRange preDelayRange (0.0f, ReverbSpaces::maxPreDelayMs);
    preDelayRange.setSkewForCentre (50.0f);
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamID::preDelay, 1 }, "Pre-Delay", preDelayRange, 20.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float value, int)
        {
            return String (roundToInt (value)) + " ms";
        })));

    NormalisableRange lowCutRange (ReverbSpaces::minLowCutHz, ReverbSpaces::maxLowCutHz);
    lowCutRange.setSkewForCentre (150.0f);
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamID::lowCut, 1 }, "Low Cut", lowCutRange, 80.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction (hzFromValue)));

    NormalisableRange dampRange (ReverbSpaces::minDampHz, ReverbSpaces::maxDampHz);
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

    // BASS: the lows' decay time as a multiple of DECAY's, 0.25 to 4 x, 1 x at the middle.
    NormalisableRange bassRange (ReverbSpaces::minBass, ReverbSpaces::maxBass);
    bassRange.setSkewForCentre (1.0f);
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamID::bass, 1 }, "Bass", bassRange, 1.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float value, int)
        {
            return String (ReverbSpaces::formatMultiplier (value).data());
        })));

    // EARLY: the early reflections' level, the space's own balance at 50%.
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamID::early, 1 }, "Early",
        NormalisableRange (0.0f, 1.0f), 0.5f,
        AudioParameterFloatAttributes().withStringFromValueFunction (percentFromValue)));

    return layout;
}

void ReverbAudioProcessor::pushControls() noexcept
{
    engine.setDecaySeconds (raw.decay->load());
    engine.setSpace        (ReverbSpaces::spaceFromIndex (juce::roundToInt (raw.space->load())));
    engine.setPreDelayMs   (raw.preDelay->load());
    engine.setLowCutHz     (raw.lowCut->load());
    engine.setBass         (raw.bass->load());
    engine.setDampHz       (raw.damp->load());
    engine.setEarly        (raw.early->load());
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

    // The impulse response is kept by its file's path: load it again.
    const auto path = apvts.state.getProperty (earlyResponseKey).toString();
    if (path.isEmpty() || loadEarlyResponse (juce::File (path)).isNotEmpty())
        clearEarlyResponse();
}

// --- A recorded room's first moments -------------------------------------------------

juce::AudioBuffer<float> ReverbAudioProcessor::earlyResponseHead (const juce::AudioBuffer<float>& source, double rate)
{
    const int channels = juce::jmin (2, source.getNumChannels());
    const int length   = source.getNumSamples();
    const float peak   = channels > 0 && length > 0 ? source.getMagnitude (0, length) : 0.0f;
    if (peak <= 0.0f || rate <= 0.0)
        return {};

    // Where the sound starts: the first sample within 40 dB of the loudest, less
    // half a millisecond (a recording's silence before it is only a delay).
    int onset = 0;
    const auto loudEnough = [&source, channels, peak] (int i)
    {
        for (int ch = 0; ch < channels; ++ch)
            if (std::abs (source.getSample (ch, i)) >= 0.01f * peak)
                return true;
        return false;
    };
    while (onset < length && ! loudEnough (onset))
        ++onset;
    onset = juce::jmax (0, onset - juce::roundToInt (0.0005 * rate));

    // Its first moments, fading out (half a cosine) as the tank's tail takes over.
    const int size = juce::jmin (length - onset, juce::roundToInt (earlyResponseSeconds * rate));
    const int fade = juce::jmin (size, juce::roundToInt (earlyResponseFadeSeconds * rate));
    juce::AudioBuffer<float> head (channels, size);
    double energy = 0.0;
    for (int ch = 0; ch < channels; ++ch)
        for (int i = 0; i < size; ++i)
        {
            float x = source.getSample (ch, onset + i);
            if (const int intoFade = i - (size - fade); intoFade >= 0)
                x *= 0.5f * (1.0f + std::cos (juce::MathConstants<float>::pi * (float) intoFade / (float) fade));
            head.setSample (ch, i, x);
            energy += (double) x * x;
        }

    // The energy of 1 a channel, as the spaces' own reflections are made.
    if (energy <= 0.0)
        return {};
    head.applyGain ((float) (1.0 / std::sqrt (energy / channels)));
    return head;
}

juce::String ReverbAudioProcessor::loadEarlyResponse (const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr)
        return "Reverb can't read " + file.getFileName() + " as audio (WAV, AIFF or FLAC).";

    // Two seconds is plenty to find where it starts and take its first moments.
    const auto length = (int) juce::jmin (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 2.0));
    juce::AudioBuffer<float> whole ((int) juce::jlimit (1u, 2u, reader->numChannels), juce::jmax (1, length));
    whole.clear();
    reader->read (&whole, 0, length, 0, true, whole.getNumChannels() > 1);

    auto head = earlyResponseHead (whole, reader->sampleRate);
    if (head.getNumSamples() == 0)
        return file.getFileName() + " is silent.";

    engine.setEarlyResponse (std::move (head), reader->sampleRate);
    earlyResponse = file;
    apvts.state.setProperty (earlyResponseKey, file.getFullPathName(), nullptr);
    return {};
}

void ReverbAudioProcessor::clearEarlyResponse()
{
    engine.clearEarlyResponse();
    earlyResponse = juce::File();
    apvts.state.removeProperty (earlyResponseKey, nullptr);
}

// This creates new instances of the plugin.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ReverbAudioProcessor();   // NOSONAR(cpp:S5025): JUCE's plug-in entry point hands over a raw pointer
}
