/*
    Reverb plugin tests.

    Drives the real ReverbAudioProcessor and its editor headlessly: parameter
    layout, bus support, tail length, audio, state save/restore, presets, and
    offscreen renders of the whole editor (both themes, two sizes) so every
    paint / layout path runs exactly as it does in a host. The DSP maths has its
    own tests in ReverbEngineTests.cpp; this file covers the host-facing
    wrapper and the UI.

    Same plain check() + int main() shape as the other tests, so it plugs into
    CTest without a framework. On Linux CTest runs it under xvfb-run.
*/

#include <juce_audio_utils/juce_audio_utils.h>

#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "ParamIDs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <set>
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

float param (const ReverbAudioProcessor& p, const char* id)
{
    return p.getState().getRawParameterValue (id)->load();
}

void setParam (ReverbAudioProcessor& p, const char* id, float value)
{
    auto* prm = p.getState().getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (value));
}

// Paints a component (and its visible children) into an offscreen software
// image, so the render is identical on every platform and needs no window.
juce::Image render (juce::Component& c)
{
    juce::Image image (juce::Image::ARGB, c.getWidth(), c.getHeight(), true, juce::SoftwareImageType());
    juce::Graphics g (image);
    c.paintEntireComponent (g, true);
    return image;
}

// True when a render drew real content rather than a flat fill.
bool hasDetail (const juce::Image& image)
{
    const auto reference = image.getPixelAt (0, 0);
    int differing = 0;
    for (int y = 0; y < image.getHeight(); y += 4)
        for (int x = 0; x < image.getWidth(); x += 4)
            if (image.getPixelAt (x, y) != reference)
                ++differing;
    return differing > 100;
}

// How many sampled pixels differ between two same-sized renders.
int pixelsChanged (const juce::Image& a, const juce::Image& b)
{
    int changed = 0;
    for (int y = 0; y < a.getHeight(); y += 2)
        for (int x = 0; x < a.getWidth(); x += 2)
            if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                ++changed;
    return changed;
}

void pumpMessages (int milliseconds)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil (milliseconds);
}

// Pumps the message loop until `done` holds or ~2 s pass; true if it held.
template <typename Condition>
bool pumpUntil (Condition done)
{
    for (int i = 0; i < 100 && ! done(); ++i)
        pumpMessages (20);
    return done();
}

juce::Component* findById (juce::Component& parent, const juce::String& id)
{
    for (auto* child : parent.getChildren())
        if (child->getComponentID() == id)
            return child;
    return nullptr;
}

template <typename ComponentType>
ComponentType* findChild (juce::Component& parent)
{
    for (auto* child : parent.getChildren())
        if (auto* match = dynamic_cast<ComponentType*> (child))
            return match;
    return nullptr;
}

/** Runs a sine through the processor's real callback; returns the last block's RMS. */
float runSine (ReverbAudioProcessor& p, float amplitude, int blocks, int block = 512)
{
    juce::MidiBuffer midi;
    juce::AudioBuffer<float> buffer (2, block);
    for (int b = 0; b < blocks; ++b)
    {
        for (int ch = 0; ch < 2; ++ch)
            for (int n = 0; n < block; ++n)
                buffer.setSample (ch, n, amplitude * std::sin (0.0654f * (float) (b * block + n)));
        p.processBlock (buffer, midi);
    }
    return buffer.getRMSLevel (0, 0, block);
}

// ---- Processor --------------------------------------------------------------
void testProcessorBasics()
{
    std::printf ("Processor basics:\n");
    ReverbAudioProcessor p;

    check (p.getName() == "ZandersReverb", "the plug-in is called ZandersReverb");
    check (! p.acceptsMidi() && ! p.producesMidi() && ! p.isMidiEffect(), "an audio effect: no MIDI in or out");
    check (p.hasEditor(), "it has an editor");
    check (approx ((float) p.getTailLengthSeconds(), 2.02f, 1.0e-3f), "its tail is PRE-DELAY plus DECAY (2.02 s)");
    check (p.getNumPrograms() == 1 && p.getCurrentProgram() == 0 && p.getProgramName (0).isEmpty(),
           "one unnamed program (presets are files)");
    p.setCurrentProgram (0);
    p.changeProgramName (0, "ignored");

    check (approx (param (p, ParamID::decay), 2.0f, 1.0e-6f), "DECAY starts at 2 s");
    check (juce::exactlyEqual (param (p, ParamID::space), 1.0f), "SPACE starts at HALL");
    check (approx (param (p, ParamID::preDelay), 20.0f, 1.0e-4f) && approx (param (p, ParamID::lowCut), 80.0f, 1.0e-3f)
             && approx (param (p, ParamID::damp), 8000.0f, 0.01f),
           "PRE-DELAY 20 ms, LOW CUT 80 Hz, DAMP 8 kHz");
    check (approx (param (p, ParamID::width), 1.0f, 1.0e-6f) && approx (param (p, ParamID::mix), 0.3f, 1.0e-6f)
             && approx (param (p, ParamID::output), 0.0f, 1.0e-4f),
           "WIDTH 100%, MIX 30%, OUTPUT 0 dB");
    check (param (p, ParamID::freeze) < 0.5f, "FREEZE off");
    check (approx (param (p, ParamID::bass), 1.0f, 1.0e-4f) && approx (param (p, ParamID::early), 0.5f, 1.0e-6f),
           "BASS 1 x (the lows ring as long as the mids), EARLY 50% (the space's own balance)");
    auto* bass = p.getState().getParameter (ParamID::bass);
    check (bass->getText (bass->getDefaultValue(), 64) == "1.00x" && approx (bass->getDefaultValue(), 0.5f, 1.0e-3f),
           "BASS shows its multiple, 1 x at the middle of the dial");

    auto* decay = p.getState().getParameter (ParamID::decay);
    check (decay->getText (1.0f, 64) == "20.0 s" && decay->getText (decay->getDefaultValue(), 64) == "2.00 s",
           "DECAY shows its time to the host (2.00 s .. 20.0 s)");
    check (approx (decay->getDefaultValue(), 0.5f, 1.0e-3f), "2 s sits at the middle of the dial");
    auto* damp = p.getState().getParameter (ParamID::damp);
    check (damp->getText (damp->getDefaultValue(), 64) == "8.0 kHz", "DAMP shows its frequency");
    auto* space = p.getState().getParameter (ParamID::space);
    check (space->getText (1.0f, 64) == "Chamber", "SPACE names its choices (Room .. Chamber)");

    p.prepareToPlay (48000.0, 512);
    check (p.getLatencySamples() == 0, "no latency: the dry signal is never delayed");
    p.releaseResources();
}

void testBusLayouts()
{
    std::printf ("Bus layouts:\n");
    ReverbAudioProcessor p;
    juce::AudioProcessor::BusesLayout layout;

    layout.inputBuses.add (juce::AudioChannelSet::stereo());
    layout.outputBuses.add (juce::AudioChannelSet::stereo());
    check (p.checkBusesLayoutSupported (layout), "stereo in, stereo out");

    layout.inputBuses.getReference (0)  = juce::AudioChannelSet::mono();
    layout.outputBuses.getReference (0) = juce::AudioChannelSet::mono();
    check (p.checkBusesLayoutSupported (layout), "mono in, mono out");

    layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
    check (! p.checkBusesLayoutSupported (layout), "not mono in, stereo out");

    layout.inputBuses.getReference (0)  = juce::AudioChannelSet::create5point1();
    layout.outputBuses.getReference (0) = juce::AudioChannelSet::create5point1();
    check (! p.checkBusesLayoutSupported (layout), "not surround");
}

void testProcessing()
{
    std::printf ("Processing:\n");
    ReverbAudioProcessor p;
    p.prepareToPlay (48000.0, 512);

    setParam (p, ParamID::mix, 0.0f);
    const float dry = runSine (p, 0.25f, 40);
    check (approx (dry, 0.25f / std::sqrt (2.0f), 0.005f), "MIX 0%: the sine comes out as it went in");

    setParam (p, ParamID::output, -12.0f);
    const float quieter = runSine (p, 0.25f, 40);
    check (approx (ReverbSpaces::gainToDb (quieter / dry), -12.0f, 0.05f), "OUTPUT -12 dB is 12 dB quieter");
    setParam (p, ParamID::output, 0.0f);

    setParam (p, ParamID::mix, 1.0f);
    const float wet = runSine (p, 0.25f, 80);
    check (wet > 0.02f && wet < 0.6f, "MIX 100%: the reverb alone, at a sensible level");


    const auto meters = p.takeMeters();
    check (meters.input > 0.2f && meters.tail > 0.01f && meters.output > 0.0f, "the meters follow the audio");

    // The tail rings on after the sound stops, and FREEZE holds it.
    setParam (p, ParamID::output, 0.0f);
    runSine (p, 0.5f, 40);
    const float ringing = runSine (p, 0.0f, 20);
    check (ringing > 1.0e-3f, "the tail rings on after the sound stops");
    setParam (p, ParamID::freeze, 1.0f);
    runSine (p, 0.0f, 10);
    const float held = runSine (p, 0.0f, 400);   // ~4 s, two DECAYs
    check (held > 0.1f * ringing, "FREEZE holds it");
    setParam (p, ParamID::freeze, 0.0f);

    // From a fresh start silence stays silent.
    p.prepareToPlay (48000.0, 512);
    juce::AudioBuffer<float> silence (2, 512);
    silence.clear();
    juce::MidiBuffer midi;
    p.processBlock (silence, midi);
    check (silence.getMagnitude (0, 512) < 1.0e-9f, "silence in, silence out");
}

void testStateRoundTrip()
{
    std::printf ("State:\n");
    ReverbAudioProcessor a;
    setParam (a, ParamID::decay, 6.5f);
    setParam (a, ParamID::space, 2.0f);
    setParam (a, ParamID::preDelay, 80.0f);
    setParam (a, ParamID::lowCut, 300.0f);
    setParam (a, ParamID::damp, 4000.0f);
    setParam (a, ParamID::bass, 2.0f);
    setParam (a, ParamID::early, 0.8f);
    setParam (a, ParamID::width, 0.4f);
    setParam (a, ParamID::mix, 0.7f);
    setParam (a, ParamID::output, -3.0f);
    setParam (a, ParamID::freeze, 1.0f);

    juce::MemoryBlock saved;
    a.getStateInformation (saved);

    ReverbAudioProcessor b;
    b.setStateInformation (saved.getData(), (int) saved.getSize());
    check (approx (param (b, ParamID::decay), 6.5f, 1.0e-3f) && juce::exactlyEqual (param (b, ParamID::space), 2.0f)
             && approx (param (b, ParamID::preDelay), 80.0f, 1.0e-3f) && approx (param (b, ParamID::lowCut), 300.0f, 0.01f)
             && approx (param (b, ParamID::damp), 4000.0f, 0.1f) && approx (param (b, ParamID::width), 0.4f, 1.0e-4f)
             && approx (param (b, ParamID::mix), 0.7f, 1.0e-4f) && approx (param (b, ParamID::output), -3.0f, 0.05f)
             && param (b, ParamID::freeze) >= 0.5f && approx (param (b, ParamID::bass), 2.0f, 0.01f)
             && approx (param (b, ParamID::early), 0.8f, 1.0e-4f),
           "every setting comes back with the project");

    const char junk[] = "not a reverb state";
    b.setStateInformation (junk, (int) sizeof (junk));
    check (approx (param (b, ParamID::decay), 6.5f, 1.0e-3f), "a state that isn't Reverb's is ignored");
}

// ---- A recorded room's first moments ------------------------------------------------
/** A stereo impulse response: 50 ms of silence, then a decaying burst. */
juce::AudioBuffer<float> recordedRoom (double rate, double seconds = 1.0)
{
    juce::AudioBuffer<float> ir (2, (int) (rate * seconds));
    ir.clear();
    juce::Random random (3);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = (int) (0.05 * rate); i < ir.getNumSamples(); ++i)
            ir.setSample (ch, i, (random.nextFloat() - 0.5f) * std::exp (-6.9f * (float) (i / rate)));
    return ir;
}

juce::File writeWav (const juce::AudioBuffer<float>& audio, double rate, const juce::String& name)
{
    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (name);
    file.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());
    std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), rate, (unsigned) audio.getNumChannels(), 24, {}, 0));
    if (writer != nullptr)
    {
        stream.release();   // the writer owns it now
        writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    }
    return file;
}

void testEarlyResponse()
{
    std::printf ("Impulse response (IR):\n");
    constexpr double rate = 44100.0;

    const auto head = ReverbAudioProcessor::earlyResponseHead (recordedRoom (rate), rate);
    double energy = 0.0;
    for (int ch = 0; ch < head.getNumChannels(); ++ch)
        for (int i = 0; i < head.getNumSamples(); ++i)
            energy += (double) head.getSample (ch, i) * head.getSample (ch, i);
    const int fade = (int) std::lround (ReverbAudioProcessor::earlyResponseFadeSeconds * rate);
    check (head.getNumChannels() == 2 && head.getNumSamples() == (int) std::lround (ReverbAudioProcessor::earlyResponseSeconds * rate),
           "its first 100 ms are used, both channels");
    check (head.getMagnitude (0, (int) (0.0004 * rate)) < 1.0e-6f && head.getMagnitude ((int) (0.0006 * rate), (int) (0.002 * rate)) > 0.0f,
           "from just before the sound starts (the silence ahead of it is skipped)");
    check (approx ((float) energy, 2.0f, 1.0e-3f), "with an energy of 1 a channel, like the spaces' own reflections");
    check (head.getMagnitude (head.getNumSamples() - 2, 2) < 0.01f * head.getMagnitude (0, head.getNumSamples() - fade),
           "fading out at the end, as the tank's tail takes over");
    juce::AudioBuffer<float> silent (1, 1000);
    silent.clear();
    check (ReverbAudioProcessor::earlyResponseHead (silent, rate).getNumSamples() == 0, "a silent one gives nothing");

    ReverbAudioProcessor p;
    p.prepareToPlay (48000.0, 512);
    const auto file = writeWav (recordedRoom (rate), rate, "reverb-test-room.wav");
    check (p.loadEarlyResponse (file).isEmpty() && p.getEarlyResponse() == file, "a WAV file loads");

    // It plays: with it, the first reflection comes 0.5 ms after the sound (as the
    // file has it), not with ROOM's first at 1.3 ms.
    setParam (p, ParamID::mix, 1.0f);
    setParam (p, ParamID::preDelay, 0.0f);
    juce::MidiBuffer midi;
    for (int i = 0; i < 100; ++i)
    {
        juce::AudioBuffer<float> silence (2, 512);
        silence.clear();
        p.processBlock (silence, midi);
        juce::Thread::sleep (5);
    }
    juce::AudioBuffer<float> click (2, 512);
    click.clear();
    click.setSample (0, 0, 1.0f);
    click.setSample (1, 0, 1.0f);
    p.processBlock (click, midi);
    check (click.getMagnitude (0, 60) > 1.0e-3f, "and the sound comes back through it at once");

    const auto keyShows = [&p] (bool lit, const juce::String& start)
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        const auto* key = dynamic_cast<juce::TextButton*> (findById (*editor, "response"));
        return key != nullptr && key->getToggleState() == lit && key->getButtonText().startsWith (start);
    };
    check (keyShows (true, "IR REVERB"), "the IR key is lit, and names it");
    {
        // Its menu: load, the space's own (unticked), and the file, ticked and greyed.
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        auto* reverbEditor = dynamic_cast<ReverbAudioProcessorEditor*> (editor.get());
        std::vector<std::pair<int, bool>> items;   // id, ticked
        bool fileGreyed = false;
        const auto menu = reverbEditor != nullptr ? reverbEditor->responseMenu() : juce::PopupMenu();
        for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
            if (const auto& item = it.getItem(); item.itemID != 0)
            {
                items.emplace_back (item.itemID, item.isTicked);
                if (item.itemID == ReverbAudioProcessorEditor::loadedResponseItem)
                    fileGreyed = ! item.isEnabled && item.text == file.getFileName();
            }
        check (items == std::vector<std::pair<int, bool>> { { 1, false }, { 2, false }, { 3, true } } && fileGreyed,
               "its menu offers a file, the space's own, and names the file loaded");

        if (reverbEditor != nullptr)
            reverbEditor->responseChosen (0);
        check (p.getEarlyResponse() == file, "closing the menu changes nothing");

       #if JUCE_MAC
        // And it opens from the key, on screen. Only on the Mac: a menu is a window
        // of its own, which a headless X server (Linux CI) can't take.
        editor->setVisible (true);
        editor->addToDesktop (0);
        if (auto* key = dynamic_cast<juce::TextButton*> (findById (*editor, "response")))
            key->onClick();
        pumpMessages (100);
        const bool open = juce::PopupMenu::dismissAllActiveMenus();
        pumpMessages (50);
        editor->removeFromDesktop();
        check (open && p.getEarlyResponse() == file, "its menu opens from the key, and closing it changes nothing");
       #endif
    }

    juce::MemoryBlock saved;
    p.getStateInformation (saved);
    ReverbAudioProcessor restored;
    restored.setStateInformation (saved.getData(), (int) saved.getSize());
    check (restored.getEarlyResponse() == file, "it comes back with the project, by its file");

    const auto preset = p.getPresets().capture();
    {
        // Choosing "The space's own" from its menu clears it, and the key says so at once.
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        if (auto* reverbEditor = dynamic_cast<ReverbAudioProcessorEditor*> (editor.get()))
            reverbEditor->responseChosen (ReverbAudioProcessorEditor::spaceResponseItem);
        const auto* key = dynamic_cast<juce::TextButton*> (findById (*editor, "response"));
        check (p.getEarlyResponse() == juce::File() && key != nullptr && ! key->getToggleState()
                   && key->getButtonText().startsWith ("IR OFF") && keyShows (false, "IR OFF"),
               "the space's own, from its menu, clears it");
    }
    check (p.getPresets().apply (preset) && p.getEarlyResponse() == file, "a preset brings it back");
    auto without = preset.createCopy();
    without.removeProperty (ReverbAudioProcessor::earlyResponseKey, nullptr);
    check (p.getPresets().apply (without) && p.getEarlyResponse() == juce::File(),
           "and a preset without one clears it");

    const auto notAudio = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("reverb-test-not-audio.wav");
    notAudio.replaceWithText ("not audio");
    check (p.loadEarlyResponse (notAudio).isNotEmpty() && p.getEarlyResponse() == juce::File(), "a file that isn't audio is refused");
    const auto silentFile = writeWav (silent, rate, "reverb-test-silent.wav");
    check (p.loadEarlyResponse (silentFile).isNotEmpty(), "and so is a silent one");

    // A project whose file has gone uses the space's own reflections.
    file.deleteFile();
    ReverbAudioProcessor moved;
    moved.setStateInformation (saved.getData(), (int) saved.getSize());
    check (moved.getEarlyResponse() == juce::File(), "a project whose file has gone falls back to the space's own");

    notAudio.deleteFile();
    silentFile.deleteFile();
    p.releaseResources();
}

// ---- Editor -------------------------------------------------------------------
void testEditor()
{
    std::printf ("Editor:\n");
    ReverbAudioProcessor p;
    p.prepareToPlay (48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());

    check (editor->getWidth() == 820 && editor->getHeight() == 575, "the face is 820 x 575 at 1x");
    check (editor->isResizable(), "and resizable");

    for (const auto mode : { Zanders::ThemeMode::light, Zanders::ThemeMode::dark })
    {
        Zanders::ThemeManager::get().setMode (mode);
        const auto name = std::string (mode == Zanders::ThemeMode::light ? "light" : "dark");
        check (hasDetail (render (*editor)), "the " + name + " face renders at 1x");
        editor->setSize (1640, 1150);
        check (hasDetail (render (*editor)), "the " + name + " face renders at 2x");
        editor->setSize (820, 575);
    }
    const auto dark = render (*editor);
    Zanders::ThemeManager::get().setMode (Zanders::ThemeMode::light);
    check (pixelsChanged (dark, render (*editor)) > 1000, "the theme switch changes the whole face");
    Zanders::ThemeManager::get().setMode (Zanders::ThemeMode::automatic);

    // Every control lies inside the face, clear of the 26 px padding.
    const auto inner = editor->getLocalBounds().reduced (26);
    bool inside = true;
    for (auto* child : editor->getChildren())
        if (child->isVisible() && dynamic_cast<juce::TooltipWindow*> (child) == nullptr
            && dynamic_cast<juce::ResizableCornerComponent*> (child) == nullptr)
            if (! inner.contains (child->getBounds()))
            {
                inside = false;
                std::printf ("    outside the padding: %s %s\n", child->getComponentID().toRawUTF8(),
                             child->getBounds().toString().toRawUTF8());
            }
    check (inside, "every control sits inside the faceplate's padding");

    // The SPACE key: one key naming the space; a click steps to the next, a
    // right-click lists them all.
    auto* space = dynamic_cast<SpaceKey*> (findById (*editor, ParamID::space));
    check (space != nullptr && space->getButtonText() == "HALL", "one SPACE key, saying HALL");
    if (space != nullptr)
    {
        space->triggerClick();
        check (pumpUntil ([&] { return space->getButtonText() == "PLATE"; }) && juce::exactlyEqual (param (p, ParamID::space), 2.0f),
               "a click steps HALL to PLATE");
        space->triggerClick();
        space->triggerClick();
        check (pumpUntil ([&] { return space->getButtonText() == "ROOM"; }) && juce::exactlyEqual (param (p, ParamID::space), 0.0f),
               "and CHAMBER wraps round to ROOM");

        if (auto* reverbEditor = dynamic_cast<ReverbAudioProcessorEditor*> (editor.get()))
        {
            int items = 0, ticked = -1;
            const auto menu = reverbEditor->spaceMenu();
            for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
                if (it.getItem().itemID > 0)
                {
                    ++items;
                    if (it.getItem().isTicked)
                        ticked = it.getItem().itemID - 1;
                }
            check (items == ReverbSpaces::numSpaces && ticked == 0, "its menu lists all four, ROOM ticked");
            reverbEditor->spaceChosen (2);
            check (juce::exactlyEqual (param (p, ParamID::space), 1.0f), "and choosing from it picks that space");
        }

        setParam (p, ParamID::space, 3.0f);
        check (pumpUntil ([&] { return space->getButtonText() == "CHAMBER"; }), "the key follows automation, CHAMBER whole");
    }

    // FREEZE is a toggle on its parameter.
    auto* freeze = dynamic_cast<juce::TextButton*> (findById (*editor, ParamID::freeze));
    check (freeze != nullptr && ! freeze->getToggleState(), "FREEZE's key is dark while it's off");
    if (freeze != nullptr)
    {
        freeze->triggerClick();
        check (pumpUntil ([&] { return param (p, ParamID::freeze) >= 0.5f; }), "clicking it turns FREEZE on");
        check (freeze->getButtonText() == "FREEZE", "its legend fits the key whole");
        freeze->triggerClick();
        pumpUntil ([&] { return param (p, ParamID::freeze) < 0.5f; });
    }

    // Eight knobs: MIX big in the main row, the other seven alike in one row
    // under it, in their groups.
    int knobs = 0;
    std::set<int> sizes;
    std::set<int> rowTops;
    for (const auto* id : { ParamID::preDelay, ParamID::early, ParamID::width, ParamID::lowCut, ParamID::bass, ParamID::damp,
                            ParamID::output })
        if (auto* knob = dynamic_cast<juce::Slider*> (findById (*editor, id)))
        {
            knobs += knob->getSliderStyle() == juce::Slider::RotaryVerticalDrag ? 1 : 0;
            sizes.insert (knob->getWidth());
            rowTops.insert (knob->getY());
        }
    auto* mixKnob = dynamic_cast<juce::Slider*> (findById (*editor, ParamID::mix));
    check (knobs == 7 && sizes.size() == 1 && rowTops.size() == 1, "seven smaller knobs, all the same size, in one row");
    check (mixKnob != nullptr && ! sizes.empty() && mixKnob->getWidth() > *sizes.begin() && mixKnob->getY() < *rowTops.begin(),
           "MIX is bigger, and above them");

    // The groups: SHAPE (PRE-DELAY, EARLY, WIDTH), TONE (LOW CUT, BASS, DAMP), OUTPUT (LEVEL).
    {
        std::vector<int> xs;
        for (const auto* id : { ParamID::preDelay, ParamID::early, ParamID::width, ParamID::lowCut, ParamID::bass, ParamID::damp,
                                ParamID::output })
            if (const auto* knob = findById (*editor, id))
                xs.push_back (knob->getX());
        check (xs.size() == 7 && std::is_sorted (xs.begin(), xs.end()), "the knobs run SHAPE, then TONE, then OUTPUT");
    }

    // The main row: SPACE, DECAY's lever, MIX, level with each other.
    auto* lever = dynamic_cast<DecayLever*> (findById (*editor, ParamID::decay));
    check (lever != nullptr && lever->getSliderStyle() == juce::Slider::LinearHorizontal && lever->getWidth() > 450,
           "DECAY is a long lever across the face");
    {
        const auto* spaceKey = findById (*editor, ParamID::space);
        check (lever != nullptr && spaceKey != nullptr && mixKnob != nullptr
                   && spaceKey->getRight() < lever->getX() && mixKnob->getX() > lever->getRight()
                   && std::abs (spaceKey->getBounds().getCentreY() - mixKnob->getBounds().getCentreY()) <= 1,
               "SPACE on the lever's left and MIX on its right, level with each other");
    }
    if (lever != nullptr)
    {
        lever->setValue (6.0, juce::sendNotificationSync);
        check (approx (param (p, ParamID::decay), 6.0f, 0.01f), "moving it sets DECAY");
        const float width = (float) lever->getWidth();
        check (approx (lever->markX (0.2f), 9.0f, 0.5f) && approx (lever->markX (20.0f), width - 9.0f, 0.5f),
               "its cap travels the whole groove, less half the cap at each end");
        check (approx (lever->markX (2.0f), 9.0f + (width - 18.0f) * 0.5f, 1.0f), "2 s is halfway, as DECAY's knob had it");
        const float y = (float) lever->getHeight() - 6.0f;
        check (lever->markAt ({ lever->markX (5.0f) + 10.0f, y }) == 5.0f && lever->markAt ({ lever->markX (0.5f), y }) == 0.5f,
               "a click on a time's label picks it");
        check (! lever->markAt ({ lever->markX (5.0f), 10.0f }).has_value(), "a click on the lever itself doesn't");
    }
    auto* damp = dynamic_cast<juce::Slider*> (findById (*editor, ParamID::damp));
    if (damp != nullptr)
    {
        damp->setValue (3000.0, juce::sendNotificationSync);
        check (approx (param (p, ParamID::damp), 3000.0f, 0.5f), "moving DAMP sets its parameter");
    }

    // The meters move with the audio.
    const auto before = render (*editor);
    setParam (p, ParamID::mix, 1.0f);
    runSine (p, 0.7f, 40);
    pumpMessages (200);
    check (pixelsChanged (before, render (*editor)) > 50, "the lamps and the tank light up with the signal");
    check (findChild<TankDisplay> (*editor) != nullptr && findChild<TankDisplay> (*editor)->isRinging(),
           "the plate rings with the reverb's sound");

    // The theme switch is there, and so is the preset window.
    check (findById (*editor, "theme") != nullptr && findChild<PresetButton> (*editor) != nullptr,
           "the header has the theme switch and the preset window");
}

void testLevelStripAndMeter()
{
    std::printf ("Meters:\n");
    ReverbAudioProcessor p;

    LevelStrip strip;
    strip.setSize (308, 40);
    const auto dark = render (strip);
    strip.setLevels (0.5f, 0.4f);
    check (pixelsChanged (dark, render (strip)) > 20, "the LEDs light with the levels");

    strip.setStacked (true);
    strip.setSize ((int) LevelStrip::stackedWidth, (int) LevelStrip::stackedHeight);
    const auto stackedLit = render (strip);
    strip.setLevels (0.0f, 0.0f);
    check (pixelsChanged (render (strip), stackedLit) > 10, "and stacked, one above another");

    // The tank, live: driven by the processor's real callback, with the clock in our hands.
    ReverbAudioProcessor q;
    q.prepareToPlay (48000.0, 512);
    setParam (q, ParamID::mix, 1.0f);
    setParam (q, ParamID::decay, 0.5f);
    TankDisplay tank (q.getState(), q.getTailScope());
    tank.setSampleRate (48000.0);
    tank.setSize ((int) TankDisplay::designWidth, (int) TankDisplay::designHeight);
    double clock = 0.0;
    tank.tick (clock);
    const auto idle = render (tank);
    check (hasDetail (idle) && ! tank.isRinging(), "silent, the plate is still");

    runSine (q, 0.5f, 10);
    tank.tick (clock += 0.1);
    const auto first = render (tank);
    check (tank.isRinging() && pixelsChanged (idle, first) > 50, "it rings with the reverb's sound: its LEDs light");

    tank.setLevels (0.5f, 0.5f, 0.5f, 0.5f);
    tank.tick (clock += 0.05);
    const auto loud = render (tank);
    tank.tick (clock += 0.05);
    check (pixelsChanged (first, loud) > 50 && pixelsChanged (loud, render (tank)) > 50,
           "and with the levels it glows and shakes, moving from frame to frame");

    // Each pickup follows its own side.
    tank.setLevels (0.0f, 0.0f, 0.5f, 0.0f);
    tank.tick (clock += 0.05);
    const auto leftLit = render (tank);
    const bool onlyLeft = tank.getPickupLevel (0) > 0.5f && juce::exactlyEqual (tank.getPickupLevel (1), 0.0f);
    tank.setLevels (0.0f, 0.0f, 0.0f, 0.5f);
    tank.tick (clock += 0.05);
    check (onlyLeft && tank.getPickupLevel (1) > 0.5f && juce::exactlyEqual (tank.getPickupLevel (0), 0.0f)
               && pixelsChanged (leftLit, render (tank)) > 20,
           "the L pickup lights with the left output and R with the right");
    tank.setLevels (0.0f, 0.0f, 0.0f, 0.0f);

    // The host keeps playing, silence now: the tail dies away and the plate goes still.
    juce::MidiBuffer midi;
    juce::AudioBuffer<float> quiet (2, 512);
    for (int i = 0; i < 20; ++i)
    {
        for (int b = 0; b < 10; ++b)
        {
            quiet.clear();
            q.processBlock (quiet, midi);
        }
        tank.tick (clock += 0.1);
    }
    check (! tank.isRinging(), "when the sound stops, its tail dies away and the plate goes still");

    // The host stops calling the plug-in at all: it goes still by the clock rather than freezing.
    runSine (q, 0.5f, 10);
    tank.tick (clock += 0.1);
    const bool rang = tank.isRinging();
    for (int i = 0; i < 40; ++i)
        tank.tick (clock += 0.1);
    check (rang && ! tank.isRinging(), "and if the host stops playing, it goes still rather than freezing");

    // DECAY moves the damper, springing there; FREEZE pulls it off the plate.
    const float shortCover = tank.getCover();
    setParam (q, ParamID::decay, 10.0f);
    tank.tick (clock += 0.02);
    const float moving = tank.getCover();
    for (int i = 0; i < 60; ++i)
        tank.tick (clock += 1.0 / 60.0);
    check (shortCover > 0.55f && moving < shortCover && moving > tank.getCover() && tank.getCover() < 0.25f,
           "a longer DECAY slides the damper back off the plate, not all at once");
    const auto unfrozen = render (tank);
    setParam (q, ParamID::freeze, 1.0f);
    for (int i = 0; i < 60; ++i)
        tank.tick (clock += 1.0 / 60.0);
    check (tank.getCover() < 0.01f && pixelsChanged (unfrozen, render (tank)) > 50, "FREEZE pulls the damper right off");
}

// ---- Presets -------------------------------------------------------------------
void testPresets()
{
    std::printf ("Presets:\n");
    const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("reverb-preset-tests");
    root.deleteRecursively();
    const auto folder = root.getChildFile ("Presets");

    ReverbAudioProcessor p;
    auto& presets = p.getPresets();
    check (PresetManager::defaultFolder().getFullPathName().contains ("Reverb"), "presets have a home folder");
    presets.setFolder (folder);
    check (presets.getPresets().isEmpty() && presets.getCurrentName().isEmpty(), "there are none to start with");

    setParam (p, ParamID::decay, 4.5f);
    setParam (p, ParamID::space, 2.0f);
    setParam (p, ParamID::mix, 0.6f);

    check (presets.save ("  ").isNotEmpty(), "a preset needs a name");
    check (presets.save ("Big Plate").isEmpty() && presets.fileFor ("Big Plate").existsAsFile()
             && presets.getCurrentName() == "Big Plate",
           "saving writes Big Plate.reverb into the folder and names the sound");

    setParam (p, ParamID::decay, 0.5f);
    setParam (p, ParamID::space, 0.0f);
    setParam (p, ParamID::mix, 1.0f);
    check (presets.load (presets.fileFor ("Big Plate")).isEmpty(), "it loads");
    check (approx (param (p, ParamID::decay), 4.5f, 1.0e-3f) && juce::exactlyEqual (param (p, ParamID::space), 2.0f)
             && approx (param (p, ParamID::mix), 0.6f, 1.0e-3f),
           "and brings the sound back");

    setParam (p, ParamID::width, 0.5f);
    check (presets.currentIsSaved() && presets.update().isEmpty(), "UPDATE saves over the preset in use");

    const auto exported = root.getChildFile ("Shared");
    check (presets.exportTo (exported).isEmpty() && exported.withFileExtension (".reverb").existsAsFile(),
           "EXPORT writes a .reverb file anywhere");

    presets.loadInit();
    check (approx (param (p, ParamID::decay), 2.0f, 1.0e-3f) && presets.getCurrentName().isEmpty(), "Init goes back to the defaults");

    check (presets.importFrom (exported.withFileExtension (".reverb")).isEmpty()
             && approx (param (p, ParamID::width), 0.5f, 1.0e-3f) && presets.fileFor ("Shared").existsAsFile(),
           "IMPORT loads it and keeps a copy in the folder");

    const auto bogus = root.getChildFile ("bogus.reverb");
    bogus.replaceWithText ("<NOPE/>");
    check (presets.load (bogus).isNotEmpty() && presets.importFrom (bogus).isNotEmpty(), "a file that isn't a preset is refused");

    check (presets.remove ("Big Plate").isEmpty() && ! presets.fileFor ("Big Plate").existsAsFile(), "DELETE removes it");
    check (presets.remove ("Nothing Here").isNotEmpty(), "deleting one that isn't there says so");
    check (! presets.currentIsSaved() || presets.getCurrentName() == "Shared", "the preset in use is still named correctly");

    // The name in use is saved with the project.
    presets.save ("Kept");
    juce::MemoryBlock state;
    p.getStateInformation (state);
    ReverbAudioProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    check (restored.getPresets().getCurrentName() == "Kept", "the project remembers which preset is in use");

    root.deleteRecursively();
}

void testFactoryPresets()
{
    std::printf ("Factory presets:\n");
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("reverb-factory-tests");
    folder.deleteRecursively();

    ReverbAudioProcessor p;
    auto& presets = p.getPresets();
    presets.setFolder (folder);

    const auto& factory = PresetManager::factoryPresets();
    check (factory.size() >= 6, "Reverb comes with its own presets");

    bool known = true;
    for (const auto& preset : factory)
        for (const auto& [id, value] : preset.values)
            known = known && p.getState().getParameter (id) != nullptr
                    && approx (p.getState().getParameterRange (id).snapToLegalValue (value), value, 1.0e-4f);
    check (known, "every factory setting is a real parameter, within its range");

    check (presets.installFactoryPresets() == (int) factory.size(), "they're written into the folder the first time");
    check (presets.installFactoryPresets() == 0, "and only the first time");
    presets.fileFor (factory.front().name).deleteFile();
    check (presets.installFactoryPresets() == 0 && ! presets.fileFor (factory.front().name).existsAsFile(),
           "one that was deleted stays deleted");

    check (presets.load (presets.fileFor ("Vocal Plate")).isEmpty() && juce::exactlyEqual (param (p, ParamID::space), 2.0f),
           "Vocal Plate loads as PLATE");
    folder.deleteRecursively();
}

void testPresetWindow()
{
    std::printf ("Preset window:\n");
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("reverb-window-tests");
    folder.deleteRecursively();

    ReverbAudioProcessor p;
    p.getPresets().setFolder (folder);
    std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
    auto* window = findChild<PresetButton> (*editor);
    check (window != nullptr && window->getLabel() == "PRESETS", "the preset window says PRESETS before one is in use");
    if (window == nullptr)
        return;

    window->step (1);
    check (p.getPresets().getCurrentName().isNotEmpty() && window->getLabel() != "PRESETS",
           "its arrow loads the first factory preset and shows its name");
    const auto first = p.getPresets().getCurrentName();
    window->step (1);
    window->step (-1);
    check (p.getPresets().getCurrentName() == first, "and steps back and forth through them");

    // A changed preset says so, with a *; FREEZE doesn't count, and putting it back clears it.
    check (! p.getPresets().isModified() && ! window->getLabel().endsWith ("*"), "a preset as loaded has no *");
    const float mixWas = param (p, ParamID::mix);
    setParam (p, ParamID::mix, mixWas < 0.5f ? 0.9f : 0.1f);
    window->refresh();
    check (p.getPresets().isModified() && window->getLabel() == first.toUpperCase() + " *", "moving a knob adds a * to its name");
    setParam (p, ParamID::mix, mixWas);
    setParam (p, ParamID::freeze, 1.0f);
    window->refresh();
    check (! p.getPresets().isModified() && window->getLabel() == first.toUpperCase(), "putting it back (FREEZE aside) clears it");
    setParam (p, ParamID::freeze, 0.0f);

    auto& panel = window->openPanel();
    check (panel.isVisible() && editor->getIndexOfChildComponent (&panel) >= 0, "the name opens the presets panel over the face");
    check (hasDetail (render (*editor)), "which renders");
    for (const auto size : { juce::Point (820, 575), juce::Point (1640, 1150) })
    {
        editor->setSize (size.x, size.y);
        panel.setBounds (editor->getLocalBounds());
        bool onFace = panel.plateBounds().getY() >= 0.0f && panel.plateBounds().getBottom() <= (float) editor->getHeight();
        for (int k = 0; k <= (int) PresetPanel::Key::folder; ++k)
            onFace = onFace && editor->getLocalBounds().toFloat().contains (panel.keyBounds ((PresetPanel::Key) k));
        check (onFace, "the panel and all its keys fit on the face at " + std::to_string (size.x) + " px");
    }
    editor->setSize (820, 575);
    window->closePanel();
    check (window->getPanel() == nullptr, "and closes");

    auto& naming = window->startNaming();
    naming.field().setText ("Mine", true);
    window->finishNaming (1);
    check (p.getPresets().fileFor ("Mine").existsAsFile() && p.getPresets().getCurrentName() == "Mine",
           "SAVE AS asks for a name and saves");

    auto* deleting = window->startDeleting();
    check (deleting != nullptr && deleting->getMessage().contains ("Mine"), "DELETE asks first, naming it");
    window->finishDeleting (1);
    check (! p.getPresets().fileFor ("Mine").existsAsFile(), "and deletes it");

    editor.reset();
    folder.deleteRecursively();
}
// A mouse event at `p` on `c`, as if from the main mouse.
juce::MouseEvent mouseAt (juce::Component& c, juce::Point<float> p)
{
    const auto now = juce::Time::getCurrentTime();
    return { juce::Desktop::getInstance().getMainMouseSource(), p, {},
             juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation,
             juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
             juce::MouseInputSource::defaultTiltY, &c, &c, now, p, now, 1, false };
}

// The presets panel by hand (wheel, arrows, hover, Escape), the prompts, a click
// on DECAY's marks and the menus' items.
void testPanelAndControls()
{
    std::printf ("Panel and controls:\n");
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("reverb-panel-tests");
    folder.deleteRecursively();

    ReverbAudioProcessor p;
    p.getPresets().setFolder (folder);
    std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
    auto* window = findChild<PresetButton> (*editor);
    if (window == nullptr)
        return;

    window->step (-1);
    const auto last = p.getPresets().getCurrentName();
    check (last.isNotEmpty() && last == p.getPresets().getPresets().getLast().getFileNameWithoutExtension(),
           "with none in use, the window's back arrow loads the last preset");

    for (int i = 0; i < 12; ++i)   // more than the list shows, so it scrolls
        p.getPresets().save ("Extra " + juce::String (i));
    auto& panel = window->openPanel();
    panel.loadRow (1);
    const auto firstRow = p.getPresets().getCurrentName();
    check (panel.keyPressed (juce::KeyPress (juce::KeyPress::downKey)) && p.getPresets().getCurrentName() != firstRow,
           "the down arrow loads the next row");
    check (panel.keyPressed (juce::KeyPress (juce::KeyPress::upKey)) && p.getPresets().getCurrentName() == firstRow,
           "and the up arrow the one before");
    check (! panel.keyPressed (juce::KeyPress ('x')), "other keys go to the host");

    const auto row = panel.rowBounds (2);
    panel.mouseMove (mouseAt (panel, row.getCentre()));
    const auto hot = render (*editor);
    panel.mouseMove (mouseAt (panel, panel.plateBounds().getTopLeft().translated (2.0f, 2.0f)));
    check (! row.isEmpty() && pixelsChanged (hot, render (*editor)) > 20, "a row lights under the mouse");

    juce::MouseWheelDetails wheel {};
    wheel.deltaY = -1.0f;
    const auto before = panel.rowBounds (1);
    panel.mouseWheelMove (mouseAt (panel, row.getCentre()), wheel);
    check (! juce::exactlyEqual (before.getY(), panel.rowBounds (1).getY()) || panel.rowBounds (1).isEmpty(),
           "the wheel scrolls the list");

    panel.pressKey (PresetPanel::Key::save);
    check (window->getPrompt() != nullptr, "the panel's SAVE AS asks for a name");
    window->finishNaming (0);

    check (panel.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)), "Escape closes the panel");
    check (pumpUntil ([&] { return window->getPanel() == nullptr; }), "and it goes");

    // DELETE's prompt says what it would delete.
    window->openPanel().loadRow (0);
    window->closePanel();
    window->startNaming().field().setText ("Doomed", true);
    window->finishNaming (1);
    const auto beforePrompt = render (*editor);
    window->startDeleting();
    check (pixelsChanged (beforePrompt, render (*editor)) > 500, "DELETE's prompt shows over the face");
    window->finishDeleting (0);
    check (p.getPresets().fileFor ("Doomed").existsAsFile(), "and CANCEL keeps the preset");

    // A bare prompt (no content of its own) still draws its plate and keys. Its keys
    // use the editor's look, so it goes before the editor does.
    {
        PresetPrompt bare ("TITLE", "OK", 0.0f, editor->getLookAndFeel());
        bare.setSize (820, 575);
        check (hasDetail (render (bare)), "a prompt with nothing in it still renders");
    }

    // A click on one of DECAY's marks sets it there.
    if (auto* lever = dynamic_cast<DecayLever*> (findById (*editor, ParamID::decay)))
    {
        const auto at = mouseAt (*lever, { lever->markX (10.0f), (float) lever->getHeight() - 6.0f });
        lever->mouseDown (at);
        lever->mouseUp (at);
        check (approx (param (p, ParamID::decay), 10.0f, 0.01f), "clicking 10 under the lever sets DECAY to 10 s");
    }

    // The menus' items: lit, dimmed, with a colour of their own and a shortcut. Each is
    // drawn into an image of its own, its Graphics gone before it's read: on Windows,
    // Direct2D only draws when the Graphics is done.
    auto& look = editor->getLookAndFeel();
    const auto colour = juce::Colours::orange;
    const auto item = [&look] (bool highlighted, const juce::Colour* textColour)
    {
        juce::Image image (juce::Image::ARGB, 200, 24, true);
        {
            juce::Graphics g (image);
            look.drawPopupMenuItem (g, { 0, 0, 200, 24 }, false, highlighted, highlighted, highlighted, false,
                                    highlighted ? "Lit" : "Dim", highlighted ? "Cmd+L" : "Cmd+D", nullptr, textColour);
        }
        return image;
    };
    const auto lit = item (true, nullptr);
    const auto dim = item (false, &colour);
    const juce::Image blank (juce::Image::ARGB, 200, 24, true);
    check (pixelsChanged (blank, lit) > 50 && pixelsChanged (blank, dim) > 2 && pixelsChanged (lit, dim) > 50,
           "menu items draw lit, and dimmed in their own colour with a shortcut");

    editor.reset();
    folder.deleteRecursively();
}

// With REVERB_SNAPSHOT_DIR set, writes the face in both themes (playing, at
// 2x) as PNGs there, to look at the design without opening a host.
// REVERB_SNAPSHOT_DECAY (seconds) and REVERB_SNAPSHOT_FREEZE=1 set those for it.
void writeSnapshots()
{
    const auto dir = juce::SystemStats::getEnvironmentVariable ("REVERB_SNAPSHOT_DIR", {});
    if (dir.isEmpty())
        return;

    ReverbAudioProcessor p;
    p.prepareToPlay (48000.0, 512);
    setParam (p, ParamID::decay, juce::SystemStats::getEnvironmentVariable ("REVERB_SNAPSHOT_DECAY", "3").getFloatValue());
    setParam (p, ParamID::freeze, juce::SystemStats::getEnvironmentVariable ("REVERB_SNAPSHOT_FREEZE", "0").getFloatValue());
    setParam (p, ParamID::preDelay, 40.0f);
    setParam (p, ParamID::mix, 0.5f);
    std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
    editor->setSize (1640, 1150);

    // A burst of noise, then a second and a bit of silence through the real
    // callback, letting the editor's timer take it in as it goes: the tail is
    // still ringing in the tank.
    juce::MidiBuffer midi;
    juce::AudioBuffer<float> block (2, 480);
    juce::Random random (7);
    for (int chunk = 0; chunk < 15; ++chunk)
    {
        for (int b = 0; b < 10; ++b)
        {
            for (int ch = 0; ch < 2; ++ch)
                for (int n = 0; n < block.getNumSamples(); ++n)
                    block.setSample (ch, n, chunk < 3 ? 0.5f * (random.nextFloat() * 2.0f - 1.0f) : 0.0f);
            p.processBlock (block, midi);
        }
        pumpMessages (40);
    }

    for (const auto mode : { Zanders::ThemeMode::light, Zanders::ThemeMode::dark })
    {
        Zanders::ThemeManager::get().setMode (mode);
        const auto file = juce::File (dir).getChildFile (mode == Zanders::ThemeMode::light ? "reverb-light.png" : "reverb-dark.png");
        file.deleteFile();
        juce::FileOutputStream out (file);
        juce::PNGImageFormat().writeImageToStream (render (*editor), out);
    }
    Zanders::ThemeManager::get().setMode (Zanders::ThemeMode::automatic);
}
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI juce;

    std::printf ("Reverb plugin tests\n======================\n");

    testProcessorBasics();
    testBusLayouts();
    testProcessing();
    testStateRoundTrip();
    testEarlyResponse();
    testEditor();
    testLevelStripAndMeter();
    testPresets();
    testFactoryPresets();
    testPresetWindow();
    testPanelAndControls();
    writeSnapshots();

    std::printf ("\n%s\n", failures == 0 ? "ALL TESTS PASSED" : "SOME TESTS FAILED");
    return failures == 0 ? 0 : 1;
}
