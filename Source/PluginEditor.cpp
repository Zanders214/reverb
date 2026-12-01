#include "PluginEditor.h"
#include "ParamIDs.h"
#include "ReverbTheme.h"
#include "ReverbVisualModel.h"

#include <cmath>

using namespace Reverb;

namespace
{
    constexpr float kPanelPad = 26.0f;

    // The wordmark style (bold, 0.04 em), at 16 px rather than the design's 17.
    juce::Font wordmarkFont (float s) { return Fonts::sans (16.0f * s, true, 0.04f); }
    constexpr const char* kWordmarkHouse = "ZANDERS ";
    constexpr const char* kWordmarkName  = "Reverb";

    float paramValue (const ReverbAudioProcessor& p, const char* id) { return p.getState().getRawParameterValue (id)->load(); }

    // The knobs, in layout order: DECAY, PRE-DELAY, LOW CUT, DAMP, WIDTH, MIX, OUTPUT.
    struct KnobSpec
    {
        const char* id;
        const char* name;
        const char* tooltip;
    };
    constexpr std::array<KnobSpec, 7> kKnobs
    {{
        { ParamID::decay,    "DECAY",     "How long the reverb takes to die away (by 60 dB): 0.2 to 20 seconds. Double-click: back to 2 s." },
        { ParamID::preDelay, "PRE-DELAY", "How long after the sound the reverb starts: 0 to 250 ms. A gap keeps the sound clear of its tail." },
        { ParamID::lowCut,   "LOW CUT",   "Keeps the lows out of the reverb, below 20 Hz to 1 kHz, so it doesn't muddy the mix." },
        { ParamID::damp,     "DAMP",      "Where the reverb's highs fade faster than the rest, 1 to 20 kHz: lower is darker, like a softer room." },
        { ParamID::width,    "WIDTH",     "How wide the reverb is: 0% mono, 100% fully stereo." },
        { ParamID::mix,      "MIX",       "How much reverb: the dry sound stays at full level up to 50%, the reverb is at full level from 50%." },
        { ParamID::output,   "OUTPUT",    "The level out of Reverb, in dB." },
    }};

    constexpr float kKnobSize = 72.0f;

    constexpr std::array<const char*, ReverbSpaces::numSpaces> kSpaceTips
    {
        "ROOM: small and close, dense from the start.",
        "HALL: big, with a slow swell and a lush, drifting tail.",
        "PLATE: instantly dense and bright, the classic vocal and drum reverb.",
        "CHAMBER: in between, with distinct early echoes.",
    };
}

ReverbAudioProcessorEditor::ReverbAudioProcessorEditor (ReverbAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      waterfall (p.getState(), p.getTailScope()),
      face (p, look, *this)
{
    // Every child without a look of its own (text fields, menus, tooltips)
    // takes the editor's, which follows the theme.
    setLookAndFeel (&look);
    auto& state = p.getState();

    // --- The knobs -------------------------------------------------------------------
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        auto& knob = knobs[i];
        const auto& spec = kKnobs[i];
        knob.setSliderStyle (juce::Slider::RotaryVerticalDrag);
        // 270 degree sweep from 7:30 to 4:30. JUCE wants non-negative angles, so
        // -135..135 degrees is written as the identical 225..495.
        knob.setRotaryParameters (juce::degreesToRadians (225.0f), juce::degreesToRadians (495.0f), true);
        knob.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        knob.setMouseDragSensitivity (200);   // ~200 px of travel for full range
        knob.setDoubleClickReturnValue (true, state.getParameterRange (spec.id)
                                                  .convertFrom0to1 (state.getParameter (spec.id)->getDefaultValue()));
        ReverbLookAndFeel::setSmallDial (knob, true);
        knob.setTooltip (spec.tooltip);
        knob.setComponentID (spec.id);
        knob.setTitle (juce::String (spec.name).toLowerCase());
        // The names and values are painted by the editor, so repaint as the knob
        // turns rather than trailing it by a timer tick.
        knob.onValueChange = [this] { repaint(); };
        addAndMakeVisible (knob);
        attachments.knobs[i] = std::make_unique<SliderAttachment> (state, spec.id, knob);
    }

    // --- SPACE keys --------------------------------------------------------------
    for (size_t i = 0; i < spaceKeys.size(); ++i)
    {
        auto& key = spaceKeys[i];
        key.setButtonText (ReverbSpaces::spaceNames[i]);
        key.setComponentID (juce::String ("space") + ReverbSpaces::spaceNames[i]);
        key.setTooltip (kSpaceTips[i]);
        key.setPaintingIsUnclipped (true);   // the lit lamp's glow
        key.onClick = [this, i] { chooseSpace ((int) i); };
        addAndMakeVisible (key);
    }
    showSpace();

    // --- FREEZE key, after the SPACE keys ---------------------------------------------------
    freezeKey.setButtonText ("FREEZE");
    freezeKey.setComponentID (ParamID::freeze);
    freezeKey.setClickingTogglesState (true);
    freezeKey.setPaintingIsUnclipped (true);
    freezeKey.setTooltip ("Lit: the tail holds forever, as it is, and nothing new goes in. Play over it.");
    addAndMakeVisible (freezeKey);
    attachments.freeze = std::make_unique<ButtonAttachment> (state, ParamID::freeze, freezeKey);

    // --- Meters, preset window and theme switch -------------------------------------
    levels.setCompact (true);
    addAndMakeVisible (levels);
    waterfall.setSampleRate (p.getSampleRate());
    addAndMakeVisible (waterfall);
    addAndMakeVisible (face.presets);

    // The theme switch: Auto (the computer's setting), Light or Dark, shared by
    // every Zanders plug-in. Another one may have changed it since we last looked.
    face.themeSwitch.setComponentID ("theme");
    addAndMakeVisible (face.themeSwitch);
    Zanders::ThemeManager::get().reloadSavedMode();
    Zanders::ThemeManager::get().addListener (this);

    setResizable (true, true);
    if (auto* constrainer = getConstrainer())
        constrainer->setFixedAspectRatio ((double) designWidth / (double) designHeight);
    setResizeLimits ((int) designWidth, (int) designHeight, (int) (designWidth * 2.0f), (int) (designHeight * 2.0f));

    setSize ((int) designWidth, (int) designHeight);
    shown.lastTick = juce::Time::getMillisecondCounterHiRes() * 0.001;
    startTimerHz (60);   // the waterfall slides smoothly
}

ReverbAudioProcessorEditor::~ReverbAudioProcessorEditor()
{
    stopTimer();
    if (auto* themes = Zanders::ThemeManager::getInstanceWithoutCreating())
        themes->removeListener (this);
    setLookAndFeel (nullptr);
}

void ReverbAudioProcessorEditor::themeChanged()
{
    look.applyTheme();
    sendLookAndFeelChange();   // children re-read their colours, and everything repaints
}

void ReverbAudioProcessorEditor::chooseSpace (int index)
{
    auto* parameter = processorRef.getState().getParameter (ParamID::space);
    parameter->beginChangeGesture();
    parameter->setValueNotifyingHost (parameter->convertTo0to1 ((float) index));
    parameter->endChangeGesture();
    showSpace();
}

void ReverbAudioProcessorEditor::showSpace()
{
    const int index = juce::jlimit (0, ReverbSpaces::numSpaces - 1,
                                    juce::roundToInt (paramValue (processorRef, ParamID::space)));
    if (index == shown.space)
        return;

    shown.space = index;
    for (size_t i = 0; i < spaceKeys.size(); ++i)
        spaceKeys[i].setToggleState ((int) i == index, juce::dontSendNotification);
    repaint();   // the lamps' glow reaches past the keys
}

void ReverbAudioProcessorEditor::timerCallback()
{
    using M = ReverbVisualModel;

    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const auto seconds = (float) juce::jlimit (0.0, 0.5, now - shown.lastTick);
    shown.lastTick = now;

    const auto meters = processorRef.takeMeters();
    shown.input  = M::fall (shown.input,  meters.input,  seconds);
    shown.output = M::fall (shown.output, meters.output, seconds);
    shown.tail   = M::fall (shown.tail,   meters.tail,   seconds);
    levels.setLevels (shown.input, shown.tail, shown.output);
    waterfall.setSampleRate (processorRef.getSampleRate());
    waterfall.tick (now);

    showSpace();
    face.presets.refresh();

    // DECAY's value and the readout say FROZEN while it's on, and both are
    // painted here: FREEZE's key (or the host) changing it repaints only the key.
    const bool frozen = paramValue (processorRef, ParamID::freeze) >= 0.5f;
    if (frozen != shown.frozen)
    {
        shown.frozen = frozen;
        repaint();
    }
}

void ReverbAudioProcessorEditor::paint (juce::Graphics& g)
{
    const auto& t = Zanders::theme();
    const float s = uiScale;

    // The faceplate (cached): brushed metal, screws, outline. Behind its round
    // corners, the plate's edge colour rather than whatever the host paints.
    g.fillAll (t.plate.edge);
    face.plate.draw (g, getLocalBounds(), t, s);

    paintHeader (g, s);
    paintKnobLabels (g, s);
    paintReadout (g, s);
}

void ReverbAudioProcessorEditor::paintHeader (juce::Graphics& g, float s) const
{
    const auto& t = Zanders::theme();
    const auto area = layout.header.toFloat();

    // The wordmark: ZANDERS, then the plug-in's name in the brand red.
    const auto font = wordmarkFont (s);
    g.setFont (font);
    const juce::String house (kWordmarkHouse);
    Zanders::Draw::engravedText (g, house, area, juce::Justification::centredLeft, t.ink.strong, t, s);
    Zanders::Draw::engravedText (g, kWordmarkName, area.withTrimmedLeft (Zanders::Fonts::width (font, house)),
                                 juce::Justification::centredLeft, t.ink.brand, t, s);

    // The preset window, the lamps and the theme switch are children.
}

void ReverbAudioProcessorEditor::paintKnobLabels (juce::Graphics& g, float s) const
{
    const auto& t = Zanders::theme();
    const auto nameFont  = Fonts::sans (11.0f * s, true, 0.22f);   // legend-knob
    const auto valueFont = Fonts::mono (10.0f * s);                // readout
    const bool frozen    = paramValue (processorRef, ParamID::freeze) >= 0.5f;

    const std::array<juce::String, numKnobs> values
    {
        frozen ? juce::String ("FROZEN") : Format::seconds (paramValue (processorRef, ParamID::decay)),
        Format::milliseconds (paramValue (processorRef, ParamID::preDelay)),
        Format::hertz (paramValue (processorRef, ParamID::lowCut)),
        Format::hertz (paramValue (processorRef, ParamID::damp)),
        Format::percent (paramValue (processorRef, ParamID::width)),
        Format::percent (paramValue (processorRef, ParamID::mix)),
        Format::decibels (paramValue (processorRef, ParamID::output)),
    };

    for (size_t i = 0; i < kKnobs.size(); ++i)
    {
        auto r = layout.knobLabels[i].toFloat();
        g.setFont (nameFont);
        Zanders::Draw::engravedText (g, kKnobs[i].name, r.removeFromTop (14.0f * s), juce::Justification::centred, t.ink.regular, t, s);
        r.removeFromTop (1.0f * s);
        g.setFont (valueFont);
        Zanders::Draw::engravedText (g, values[i], r.removeFromTop (12.0f * s), juce::Justification::centred, t.ink.muted, t, s);
    }
}

void ReverbAudioProcessorEditor::paintReadout (juce::Graphics& g, float s) const
{
    const auto& t = Zanders::theme();
    const auto space = juce::jlimit (0, ReverbSpaces::numSpaces - 1, juce::roundToInt (paramValue (processorRef, ParamID::space)));
    const bool frozen = paramValue (processorRef, ParamID::freeze) >= 0.5f;
    const juce::String dot (juce::CharPointer_UTF8 ("  \xc2\xb7  "));
    const auto text = juce::String (ReverbSpaces::spaceNames[(size_t) space])
                    + dot + "RT60 " + (frozen ? juce::String ("FROZEN") : Format::seconds (paramValue (processorRef, ParamID::decay)))
                    + dot + "PRE " + Format::milliseconds (paramValue (processorRef, ParamID::preDelay))
                    + dot + "DAMP " + Format::hertz (paramValue (processorRef, ParamID::damp));
    g.setFont (Fonts::mono (10.0f * s));
    Zanders::Draw::engravedText (g, text, layout.readout.toFloat(),
                                 juce::Justification::centred, t.ink.muted, t, s);
}

void ReverbAudioProcessorEditor::resized()
{
    uiScale = (float) getWidth() / designWidth;
    const float s = uiScale;
    const auto px = [s] (float v) { return (int) std::round (v * s); };

    look.setUiScale (s);
    levels.setUiScale (s);
    waterfall.setUiScale (s);

    auto area = getLocalBounds().reduced (px (kPanelPad));

    // Header: the wordmark, the preset window; on the right the IN, TAIL and OUT
    // lamps and the theme switch.
    layout.header = area.removeFromTop (px (20.0f));
    {
        auto header = layout.header;
        face.themeSwitch.setBounds (header.removeFromRight (px (41.0f)).withSizeKeepingCentre (px (41.0f), px (16.0f)));
        header.removeFromRight (px (16.0f));
        levels.setBounds (header.removeFromRight ((int) std::ceil (LevelStrip::compactWidth (s)) + px (2.0f)));

        const auto wordmark = (int) std::ceil (Zanders::Fonts::width (wordmarkFont (s), juce::String (kWordmarkHouse) + kWordmarkName));
        header.removeFromLeft (wordmark + px (14.0f));
        face.presets.setBounds (header.removeFromLeft (px (180.0f)).withSizeKeepingCentre (px (180.0f), px (18.0f)));
    }

    // The waterfall, the full width.
    area.removeFromTop (px (10.0f));
    waterfall.setBounds (area.removeFromTop (px (WaterfallDisplay::designHeight)));

    // Four SPACE keys, space-8 apart, then FREEZE.
    area.removeFromTop (px (14.0f));
    {
        auto row = area.removeFromTop (px (18.0f));
        const auto key = row.removeFromRight (px (120.0f));
        freezeKey.setBounds (key);
        freezeKey.setButtonText (ReverbLookAndFeel::fitKeyLabel ("FREEZE", false, (float) key.getWidth(),
                                                                   ReverbLookAndFeel::keyScale (false, (float) key.getHeight())));
        row.removeFromRight (px (16.0f));
        const int gap  = px (8.0f);
        const int keyW = (row.getWidth() - gap * (int) (spaceKeys.size() - 1)) / (int) spaceKeys.size();
        for (size_t i = 0; i < spaceKeys.size(); ++i)
        {
            spaceKeys[i].setBounds (i + 1 < spaceKeys.size() ? row.removeFromLeft (keyW) : row);
            row.removeFromLeft (gap);
        }
    }

    // Seven equal knobs, spread across, each with its name and value under it.
    area.removeFromTop (px (16.0f));
    {
        auto row = area.removeFromTop (px (kKnobSize + 4.0f + 27.0f));
        const float step = ((float) row.getWidth() - kKnobSize * s) / (float) (numKnobs - 1);
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            const int x = row.getX() + (int) std::round (step * (float) i);
            knobs[i].setBounds (x, row.getY(), px (kKnobSize), px (kKnobSize));
            layout.knobLabels[i] = juce::Rectangle<int> (x - px (16.0f), row.getY() + px (kKnobSize + 4.0f),
                                                         px (kKnobSize + 32.0f), px (27.0f));
        }
    }

    // The readout, in what's left.
    area.removeFromTop (px (8.0f));
    layout.readout = area.removeFromTop (px (14.0f));
}
