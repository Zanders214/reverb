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

    // The faders, in layout order, two to a row: PRE-DELAY, WIDTH; LOW CUT, DAMP; MIX, OUTPUT.
    struct FaderSpec
    {
        const char* id;
        const char* name;
        const char* tooltip;
    };
    constexpr std::array<FaderSpec, 6> kFaders
    {{
        { ParamID::preDelay, "PRE-DELAY", "How long after the sound the reverb starts: 0 to 250 ms. A gap keeps the sound clear of its tail." },
        { ParamID::width,    "WIDTH",     "How wide the reverb is: 0% mono, 100% fully stereo." },
        { ParamID::lowCut,   "LOW CUT",   "Keeps the lows out of the reverb, below 20 Hz to 1 kHz, so it doesn't muddy the mix." },
        { ParamID::damp,     "DAMP",      "Where the reverb's highs fade faster than the rest, 1 to 20 kHz: lower is darker, like a softer room." },
        { ParamID::mix,      "MIX",       "How much reverb: the dry sound stays at full level up to 50%, the reverb is at full level from 50%." },
        { ParamID::output,   "OUTPUT",    "The level out of Reverb, in dB." },
    }};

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
      decayMeter (p.getState()),
      face (p, look, *this)
{
    // Every child without a look of its own (text fields, menus, tooltips)
    // takes the editor's, which follows the theme.
    setLookAndFeel (&look);
    auto& state = p.getState();

    // --- DECAY knob ------------------------------------------------------------
    decaySlider.setSliderStyle (juce::Slider::RotaryVerticalDrag);
    // 270 degree sweep from 7:30 to 4:30. JUCE wants non-negative angles, so
    // -135..135 degrees is written as the identical 225..495.
    decaySlider.setRotaryParameters (juce::degreesToRadians (225.0f), juce::degreesToRadians (495.0f), true);
    decaySlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    decaySlider.setMouseDragSensitivity (220);   // ~220 px of travel for full range
    decaySlider.setDoubleClickReturnValue (true, state.getParameterRange (ParamID::decay)
                                                     .convertFrom0to1 (state.getParameter (ParamID::decay)->getDefaultValue()));
    ReverbLookAndFeel::setDial (decaySlider, true);
    ReverbLookAndFeel::setDialShowsValue (decaySlider, true);
    decaySlider.setName ("Decay");   // the dial's readout: DECAY 2.00 s
    decaySlider.setTooltip ("How long the reverb takes to die away (by 60 dB): 0.2 to 20 seconds. Double-click: back to 2 s.");
    addAndMakeVisible (decaySlider);
    attachments.decay = std::make_unique<SliderAttachment> (state, ParamID::decay, decaySlider);

    // --- The faders ---------------------------------------------------------------
    for (size_t i = 0; i < faders.size(); ++i)
    {
        auto& fader = faders[i];
        const auto& spec = kFaders[i];
        fader.setSliderStyle (juce::Slider::LinearHorizontal);
        fader.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        fader.setDoubleClickReturnValue (true, state.getParameterRange (spec.id)
                                                   .convertFrom0to1 (state.getParameter (spec.id)->getDefaultValue()));
        fader.setTooltip (spec.tooltip);
        fader.setComponentID (spec.id);
        // The readouts are painted by the editor, so repaint as the cap moves
        // rather than trailing it by a timer tick.
        fader.onValueChange = [this] { repaint(); };
        addAndMakeVisible (fader);
        attachments.faders[i] = std::make_unique<SliderAttachment> (state, spec.id, fader);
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

    // --- FREEZE key, in the header ---------------------------------------------------
    freezeKey.setButtonText ("FREEZE");
    freezeKey.setComponentID (ParamID::freeze);
    freezeKey.setClickingTogglesState (true);
    freezeKey.setPaintingIsUnclipped (true);
    freezeKey.setTooltip ("Lit: the tail holds forever, as it is, and nothing new goes in. Play over it.");
    addAndMakeVisible (freezeKey);
    attachments.freeze = std::make_unique<ButtonAttachment> (state, ParamID::freeze, freezeKey);

    // --- Meters, preset window and theme switch -------------------------------------
    addAndMakeVisible (levels);
    addAndMakeVisible (decayMeter);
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
    startTimerHz (30);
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
    decayMeter.setTailLevel (shown.tail);
    decayMeter.refresh();

    showSpace();
    face.presets.refresh();
}

void ReverbAudioProcessorEditor::paint (juce::Graphics& g)
{
    const auto& t = Zanders::theme();
    const float s = uiScale;
    const auto w = (float) getWidth();

    // The faceplate (cached): brushed metal, screws, outline. Behind its round
    // corners, the plate's edge colour rather than whatever the host paints.
    g.fillAll (t.plate.edge);
    face.plate.draw (g, getLocalBounds(), t, s);

    paintHeader (g, s);

    // An engraved divider before the faders.
    Zanders::Draw::engravedLineH (g, kPanelPad * s, w - kPanelPad * s, (float) layout.dividerY, t, s);

    paintFaderLabels (g, s);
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

    // The preset window, the FREEZE key and the theme switch under it are children.
}

void ReverbAudioProcessorEditor::paintFaderLabels (juce::Graphics& g, float s) const
{
    const auto& t = Zanders::theme();
    const auto nameFont  = Fonts::sans (11.0f * s, true, 0.16f);   // legend-section
    const auto valueFont = Fonts::mono (10.0f * s);                // readout

    const std::array<juce::String, numFaders> values
    {
        Format::milliseconds (paramValue (processorRef, ParamID::preDelay)),
        Format::percent (paramValue (processorRef, ParamID::width)),
        Format::hertz (paramValue (processorRef, ParamID::lowCut)),
        Format::hertz (paramValue (processorRef, ParamID::damp)),
        Format::percent (paramValue (processorRef, ParamID::mix)),
        Format::decibels (paramValue (processorRef, ParamID::output)),
    };

    for (size_t i = 0; i < kFaders.size(); ++i)
    {
        const auto r = layout.faderLabels[i].toFloat();
        g.setFont (nameFont);
        Zanders::Draw::engravedText (g, kFaders[i].name, r, juce::Justification::centredLeft, t.ink.regular, t, s);
        g.setFont (valueFont);
        Zanders::Draw::engravedText (g, values[i], r, juce::Justification::centredRight, t.ink.muted, t, s);
    }
}

void ReverbAudioProcessorEditor::resized()
{
    uiScale = (float) getWidth() / designWidth;
    const float s = uiScale;
    const auto px = [s] (float v) { return (int) std::round (v * s); };

    look.setUiScale (s);
    levels.setUiScale (s);
    decayMeter.setUiScale (s);

    auto area = getLocalBounds().reduced (px (kPanelPad));

    // Header: the wordmark, the preset window, the FREEZE key; the theme
    // switch centred under FREEZE, beside the DECAY knob (it doesn't push
    // the knob down).
    layout.header = area.removeFromTop (px (20.0f));
    {
        auto header = layout.header;
        const auto key = header.removeFromRight (px (96.0f));
        freezeKey.setBounds (key);
        freezeKey.setButtonText (ReverbLookAndFeel::fitKeyLabel ("FREEZE", false, (float) key.getWidth(),
                                                                       ReverbLookAndFeel::keyScale (false, (float) key.getHeight())));
        face.themeSwitch.setBounds (juce::Rectangle<int> (px (41.0f), px (16.0f))
                                        .withCentre ({ key.getCentreX(), key.getBottom() + px (16.0f) }));
        header.removeFromRight (px (8.0f));

        const auto wordmark = (int) std::ceil (Zanders::Fonts::width (wordmarkFont (s), juce::String (kWordmarkHouse) + kWordmarkName));
        header.removeFromLeft (wordmark + px (10.0f));
        face.presets.setBounds (header.withSizeKeepingCentre (header.getWidth(), px (18.0f)));
    }

    // The knob's scale reaches just above its square and its readout ends a
    // little inside it: these gaps put about as much plate above the drawing
    // as below it, down to the LED strip.
    area.removeFromTop (px (18.0f));
    decaySlider.setBounds (area.removeFromTop (px (172.0f)).withSizeKeepingCentre (px (172.0f), px (172.0f)));

    area.removeFromTop (px (12.0f));
    levels.setBounds (area.removeFromTop (px (40.0f)));

    // A row of four SPACE keys, space-8 apart.
    area.removeFromTop (px (8.0f));
    {
        auto row = area.removeFromTop (px (18.0f));
        const int gap  = px (8.0f);
        const int keyW = (row.getWidth() - gap * (int) (spaceKeys.size() - 1)) / (int) spaceKeys.size();
        for (size_t i = 0; i < spaceKeys.size(); ++i)
        {
            spaceKeys[i].setBounds (i + 1 < spaceKeys.size() ? row.removeFromLeft (keyW) : row);
            row.removeFromLeft (gap);
        }
    }

    area.removeFromTop (px (6.0f));
    decayMeter.setBounds (area.removeFromTop (px (114.0f)));

    area.removeFromTop (px (20.0f));
    layout.dividerY = area.getY();
    area.removeFromTop (px (18.0f));   // padding under the divider

    // Three rows of two faders, space-22 apart: PRE-DELAY and WIDTH, LOW CUT
    // and DAMP, then MIX and OUTPUT.
    const int gap = px (22.0f);
    for (size_t row = 0; row < 3; ++row)
    {
        if (row > 0)
            area.removeFromTop (px (12.0f));
        auto faderRow = area.removeFromTop (px (40.0f));
        const int colW = (faderRow.getWidth() - gap) / 2;
        for (size_t col = 0; col < 2; ++col)
        {
            const size_t index = row * 2 + col;
            auto column = col == 0 ? faderRow.removeFromLeft (colW) : faderRow.withTrimmedLeft (gap);
            layout.faderLabels[index] = column.removeFromTop (px (14.0f));
            column.removeFromTop (px (6.0f));
            faders[index].setBounds (column.removeFromTop (px (20.0f)));
        }
    }
}
