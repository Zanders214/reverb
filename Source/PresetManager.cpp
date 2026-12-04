#include "PresetManager.h"

#include <algorithm>

#include "PluginProcessor.h"
#include "ParamIDs.h"

#include <cmath>

const juce::Identifier PresetManager::presetTag { "REVERB_PRESET" };

namespace
{
const juce::Identifier parameterTag  { "PARAM" };
const juce::Identifier currentNameId { "presetName" };   // on the processor's state, saved with the project
constexpr int formatVersion = 1;
}

PresetManager::PresetManager (ReverbAudioProcessor& p) : processor (p)
{
}

juce::File PresetManager::defaultFolder()
{
   #if JUCE_MAC
    return juce::File::getSpecialLocation (juce::File::userHomeDirectory)
               .getChildFile ("Library/Audio/Presets/Zanders/Reverb");
   #else
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("Zanders/Reverb/Presets");
   #endif
}

juce::Array<juce::File> PresetManager::getPresets() const
{
    auto files = presetFolder.findChildFiles (juce::File::findFiles, false, juce::String ("*") + fileExtension);
    std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
    {
        return a.getFileNameWithoutExtension().compareNatural (b.getFileNameWithoutExtension()) < 0;
    });
    return files;
}

juce::String PresetManager::getCurrentName() const
{
    return processor.getState().state.getProperty (currentNameId).toString();
}

void PresetManager::setCurrentName (const juce::String& name)
{
    processor.getState().state.setProperty (currentNameId, name, nullptr);
}

juce::ValueTree PresetManager::capture() const
{
    juce::ValueTree preset (presetTag);
    preset.setProperty ("version", formatVersion, nullptr);

    for (const auto* p : processor.getParameters())
        if (const auto* withId = dynamic_cast<const juce::RangedAudioParameter*> (p))
        {
            juce::ValueTree value (parameterTag);
            value.setProperty ("id", withId->getParameterID(), nullptr);
            value.setProperty ("value", withId->convertFrom0to1 (withId->getValue()), nullptr);
            preset.appendChild (value, nullptr);
        }

    if (const auto response = processor.getEarlyResponse(); response != juce::File())
        preset.setProperty (ReverbAudioProcessor::earlyResponseKey, response.getFullPathName(), nullptr);

    return preset;
}

bool PresetManager::apply (const juce::ValueTree& preset) const
{
    if (! preset.hasType (presetTag))
        return false;

    for (auto* p : processor.getParameters())
    {
        auto* withId = dynamic_cast<juce::RangedAudioParameter*> (p);
        if (withId == nullptr)
            continue;

        const auto saved = preset.getChildWithProperty ("id", withId->getParameterID());
        const float normalised = saved.isValid() ? withId->convertTo0to1 ((float) saved.getProperty ("value"))
                                                 : withId->getDefaultValue();
        withId->beginChangeGesture();
        withId->setValueNotifyingHost (normalised);
        withId->endChangeGesture();
    }

    // An impulse response, by its file; a preset without one uses the space's own reflections.
    const auto response = preset.getProperty (ReverbAudioProcessor::earlyResponseKey).toString();
    if (response.isEmpty() || processor.loadEarlyResponse (juce::File (response)).isNotEmpty())
        processor.clearEarlyResponse();

    return true;
}

juce::File PresetManager::fileFor (const juce::String& name) const
{
    return presetFolder.getChildFile (juce::File::createLegalFileName (name.trim()) + fileExtension);
}

juce::String PresetManager::save (const juce::String& name)
{
    const auto legal = juce::File::createLegalFileName (name.trim());
    if (legal.isEmpty())
        return "Give the preset a name.";
    if (const auto made = presetFolder.createDirectory(); made.failed())
        return "Couldn't make the presets folder: " + made.getErrorMessage();

    if (const auto error = write (capture(), fileFor (legal)); error.isNotEmpty())
        return error;
    setCurrentName (legal);
    return {};
}

bool PresetManager::currentIsSaved() const
{
    const auto name = getCurrentName();
    return name.isNotEmpty() && fileFor (name).existsAsFile();
}

bool PresetManager::isModified() const
{
    const auto name = getCurrentName();
    if (name.isEmpty())
        return false;
    const auto file = fileFor (name);
    if (! file.existsAsFile())
        return false;

    if (const auto modified = file.getLastModificationTime(); file != lastRead.file || modified != lastRead.modified)
        lastRead = { file, modified, read (file) };
    const auto& preset = lastRead.preset;
    if (! preset.hasType (presetTag))
        return false;

    for (const auto* p : processor.getParameters())
    {
        const auto* withId = dynamic_cast<const juce::RangedAudioParameter*> (p);
        if (withId == nullptr || withId->getParameterID() == ParamID::freeze)
            continue;
        const auto saved = preset.getChildWithProperty ("id", withId->getParameterID());
        const float wanted = saved.isValid() ? withId->convertTo0to1 ((float) saved.getProperty ("value"))
                                             : withId->getDefaultValue();
        if (std::abs (withId->getValue() - wanted) > 1.0e-4f)
            return true;
    }

    const auto response = processor.getEarlyResponse();
    return preset.getProperty (ReverbAudioProcessor::earlyResponseKey).toString()
        != (response == juce::File() ? juce::String() : response.getFullPathName());
}

juce::String PresetManager::update()
{
    if (! currentIsSaved())
        return "There's no saved preset to update.";
    return save (getCurrentName());
}

juce::String PresetManager::remove (const juce::String& name)
{
    const auto file = fileFor (name);
    if (name.trim().isEmpty() || ! file.existsAsFile())
        return "There's no preset called " + name.trim() + ".";
    if (! file.deleteFile())
        return "Couldn't delete " + file.getFullPathName() + ".";
    if (getCurrentName() == file.getFileNameWithoutExtension())
        setCurrentName ({});
    return {};
}

juce::String PresetManager::exportTo (const juce::File& file) const
{
    return write (capture(), file.withFileExtension (fileExtension));
}

juce::String PresetManager::load (const juce::File& file)
{
    if (! apply (read (file)))
        return file.getFileName() + " isn't a Reverb preset.";
    setCurrentName (file.getFileNameWithoutExtension());
    return {};
}

void PresetManager::loadInit()
{
    apply (juce::ValueTree (presetTag));   // mentions nothing, so all of it returns to its default
    setCurrentName ({});
}

juce::String PresetManager::importFrom (const juce::File& file)
{
    const auto preset = read (file);
    if (! preset.hasType (presetTag))
        return file.getFileName() + " isn't a Reverb preset.";

    // Keep a copy beside the others, under its own name (numbered if another
    // preset has it); the same file imported again isn't copied twice.
    auto kept = file;
    if (file.getParentDirectory() != presetFolder)
    {
        if (const auto made = presetFolder.createDirectory(); made.failed())
            return "Couldn't make the presets folder: " + made.getErrorMessage();
        const auto name = file.getFileNameWithoutExtension();
        kept = fileFor (name);
        int number = 1;
        while (kept.existsAsFile() && ! kept.hasIdenticalContentTo (file))
            kept = fileFor (name + " (" + juce::String (++number) + ")");
        if (! kept.existsAsFile() && ! file.copyFileTo (kept))
            return "Couldn't copy " + file.getFileName() + " into the presets folder.";
    }

    apply (preset);
    setCurrentName (kept.getFileNameWithoutExtension());
    return {};
}

// --- Factory presets -------------------------------------------------------------
// Each lists only what differs from the defaults (HALL, DECAY 2 s, BASS 1 x,
// PRE-DELAY 20 ms, LOW CUT 80 Hz, DAMP 8 kHz, EARLY 50%, WIDTH 100%, MIX 30%,
// OUTPUT 0 dB, FREEZE off). SPACE is its index: 0 ROOM, 1 HALL, 2 PLATE, 3 CHAMBER.

const std::vector<PresetManager::Factory>& PresetManager::factoryPresets()
{
    static const std::vector<Factory> presets {
        { "Small Room",     { { "space", 0.0f }, { "decay", 0.6f }, { "preDelay", 5.0f }, { "damp", 6000.0f }, { "early", 0.65f }, { "mix", 0.25f } } },
        { "Drum Room",      { { "space", 0.0f }, { "decay", 1.1f }, { "bass", 0.7f }, { "preDelay", 10.0f }, { "lowCut", 150.0f }, { "damp", 9000.0f }, { "early", 0.7f }, { "mix", 0.2f } } },
        { "Concert Hall",   { { "decay", 3.2f }, { "bass", 1.3f }, { "preDelay", 35.0f }, { "damp", 7000.0f }, { "mix", 0.3f } } },
        { "Vocal Plate",    { { "space", 2.0f }, { "decay", 1.8f }, { "preDelay", 60.0f }, { "lowCut", 200.0f }, { "damp", 12000.0f }, { "mix", 0.2f } } },
        { "Bright Plate",   { { "space", 2.0f }, { "decay", 2.6f }, { "preDelay", 15.0f }, { "lowCut", 120.0f }, { "damp", 16000.0f }, { "mix", 0.25f } } },
        { "Stone Chamber",  { { "space", 3.0f }, { "decay", 2.2f }, { "bass", 1.2f }, { "preDelay", 20.0f }, { "damp", 5000.0f }, { "early", 0.6f }, { "mix", 0.3f } } },
        { "Endless Pad",    { { "decay", 12.0f }, { "bass", 0.8f }, { "preDelay", 80.0f }, { "lowCut", 250.0f }, { "damp", 4500.0f }, { "early", 0.2f }, { "mix", 0.6f } } },
        { "Narrow Ambience", { { "space", 3.0f }, { "decay", 0.9f }, { "preDelay", 0.0f }, { "width", 0.35f }, { "mix", 0.35f } } },
        { "Bright Forever", { { "decay", 20.0f }, { "preDelay", 40.0f }, { "lowCut", 200.0f }, { "damp", 20000.0f }, { "early", 0.25f }, { "mix", 0.5f } } },
    };
    return presets;
}

juce::ValueTree PresetManager::makePreset (const Factory& factory)
{
    juce::ValueTree preset (presetTag);
    preset.setProperty ("version", formatVersion, nullptr);
    for (const auto& [id, value] : factory.values)
    {
        juce::ValueTree parameter (parameterTag);
        parameter.setProperty ("id", juce::String (id), nullptr);
        parameter.setProperty ("value", value, nullptr);
        preset.appendChild (parameter, nullptr);
    }
    return preset;
}

int PresetManager::installFactoryPresets() const
{
    // A marker in the folder records that they've been written. Its number goes up
    // when presets are added (2: Bright Forever), so those are written too; only
    // presets missing from the folder are, so none of the user's is overwritten.
    const auto marker = presetFolder.getChildFile (".factory-presets-2");
    if (marker.existsAsFile() || presetFolder.createDirectory().failed())
        return 0;

    int written = 0;
    for (const auto& factory : factoryPresets())
        if (const auto file = fileFor (factory.name); ! file.existsAsFile() && write (makePreset (factory), file).isEmpty())
            ++written;
    marker.create();
    return written;
}

juce::String PresetManager::write (const juce::ValueTree& preset, const juce::File& file)
{
    if (const auto xml = preset.createXml(); xml == nullptr || ! xml->writeTo (file))
        return "Couldn't write " + file.getFullPathName() + ".";
    return {};
}

juce::ValueTree PresetManager::read (const juce::File& file)
{
    if (const auto xml = juce::XmlDocument::parse (file))
        return juce::ValueTree::fromXml (*xml);
    return {};
}
