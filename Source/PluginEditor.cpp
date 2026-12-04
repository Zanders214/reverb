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

    // The knobs: the bottom row (PRE-DELAY, LOW CUT, EARLY, WIDTH, MIX, OUTPUT),
    // then the two beside DECAY's lever (BASS, DAMP).
    struct KnobSpec
    {
        const char* id;
        const char* name;
        const char* tooltip;
    };
    constexpr std::array<KnobSpec, 8> kKnobs
    {{
        { ParamID::preDelay, "PRE-DELAY", "How long after the sound the reverb starts: 0 to 250 ms. A gap keeps the sound clear of its tail." },
        { ParamID::lowCut,   "LOW CUT",   "Keeps the lows out of the reverb, below 20 Hz to 1 kHz, so it doesn't muddy the mix." },
        { ParamID::early,    "EARLY",     "The early reflections: the first echoes off the space's walls, before the tail. 50% is the space's own "
                                          "balance, 0% the tail alone. PLATE has none (unless an impulse response is loaded: IR)." },
        { ParamID::width,    "WIDTH",     "How wide the reverb is: 0% mono, 100% fully stereo." },
        { ParamID::mix,      "MIX",       "How much reverb: the dry sound stays at full level up to 50%, the reverb is at full level from 50%." },
        { ParamID::output,   "LEVEL",     "The level out of Reverb, in dB." },
        { ParamID::bass,     "BASS",      "How long the lows ring, as a multiple of DECAY: 0.25 to 4 x. Above 1 x a warmer, bigger room; "
                                          "below, a tighter one. Double-click: 1 x." },
        { ParamID::damp,     "DAMP",      "Where the tail's decay time has halved, 1 to 20 kHz, the highs above dying faster still: "
                                          "lower is darker, like a softer room." },
    }};
    static_assert (kKnobs.size() == 8);

    // The knobs, by their place in kKnobs (and the editor's knobs).
    constexpr size_t preDelayKnob = 0, lowCutKnob = 1, earlyKnob = 2, widthKnob = 3, mixKnob = 4, outputKnob = 5,
                     bassKnob = 6, dampKnob = 7;

    constexpr float kBigKnob   = 88.0f;   // MIX, in the main row
    constexpr float kSmallKnob = 56.0f;   // the rest, in their groups
    constexpr float kCell      = 84.0f;   // a small knob's share of its group
    constexpr float kGroupGap  = 16.0f;   // either side of a group's divider
    constexpr float kMainGap   = 24.0f;   // either side of DECAY's lever
    constexpr float kColumn    = 96.0f;   // the SPACE key's column, MIX's, and FREEZE's
    constexpr float kResponseWidth = 150.0f;   // the IR key, in the header
    constexpr float kLabelsHeight  = 27.0f;    // a knob's name and value under it

    constexpr const char* kResponseTip = "IR: a recorded room's first moments as the early reflections. Load an impulse response "
                                         "(WAV, AIFF or FLAC): its first 100 ms take over from the space's own reflections, and the tank "
                                         "carries the tail on. EARLY sets its level.";

    constexpr const char* kDecayTip = "DECAY: how long the reverb takes to die away (by 60 dB), 0.2 to 20 seconds: "
                                      "pull the damper away for a longer tail. "
                                      "Click a time under the lever to jump to it. Double-click: back to 2 s.";

    constexpr std::array<const char*, 3> kGroupNames { "SHAPE", "TONE", "OUTPUT" };

    constexpr std::array<const char*, ReverbSpaces::numSpaces> kSpaceTips
    {
        "ROOM: small and close, dense from the start.",
        "HALL: big, with a slow swell and a lush, drifting tail.",
        "PLATE: instantly dense and bright, the classic vocal and drum reverb.",
        "CHAMBER: in between, with distinct early echoes.",
    };

    constexpr const char* kSpaceHowTo = "\n\nClick: the next space. Shift-click: the one before. Right-click: all four.";
}

ReverbAudioProcessorEditor::ReverbAudioProcessorEditor (ReverbAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      tank (p.getState(), p.getTailScope()),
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

    // --- The DECAY lever ---------------------------------------------------------------
    decayLever.setDoubleClickReturnValue (true, state.getParameterRange (ParamID::decay)
                                                    .convertFrom0to1 (state.getParameter (ParamID::decay)->getDefaultValue()));
    decayLever.setTooltip (kDecayTip);
    decayLever.setComponentID (ParamID::decay);
    decayLever.setTitle ("decay");
    decayLever.onValueChange = [this] { repaint(); };   // the readouts say the time
    addAndMakeVisible (decayLever);
    attachments.decay = std::make_unique<SliderAttachment> (state, ParamID::decay, decayLever);

    // --- SPACE key: one key, naming the space in use ----------------------------------
    spaceKey.setComponentID (ParamID::space);
    spaceKey.setTitle ("space");
    ReverbLookAndFeel::setLamp (spaceKey, ReverbLookAndFeel::Lamp::none);   // always on: its legend says which
    spaceKey.onStep = [this] (int step) { stepSpace (step); };
    spaceKey.onMenu = [this] { openSpaceMenu(); };
    addAndMakeVisible (spaceKey);
    showSpace();

    // --- FREEZE key, after the SPACE key ----------------------------------------------------
    freezeKey.setButtonText ("FREEZE");
    freezeKey.setComponentID (ParamID::freeze);
    freezeKey.setClickingTogglesState (true);
    freezeKey.setPaintingIsUnclipped (true);
    freezeKey.setTooltip ("Lit: the tail holds forever, as it is, and nothing new goes in. Play over it.");
    addAndMakeVisible (freezeKey);
    attachments.freeze = std::make_unique<ButtonAttachment> (state, ParamID::freeze, freezeKey);

    // --- IR key: a recorded room's first moments ---------------------------------------
    responseKey.setComponentID ("response");
    responseKey.setTooltip (kResponseTip);
    responseKey.setPaintingIsUnclipped (true);
    responseKey.onClick = [this] { openResponseMenu(); };
    addAndMakeVisible (responseKey);
    showResponse();

    // --- Meters, preset window and theme switch -------------------------------------
    levels.setStacked (true);
    addAndMakeVisible (levels);
    tank.setSampleRate (p.getSampleRate());
    addAndMakeVisible (tank);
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
    startTimerHz (60);   // the plate rings smoothly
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

void ReverbAudioProcessorEditor::stepSpace (int step)
{
    const int index = juce::roundToInt (paramValue (processorRef, ParamID::space));
    chooseSpace ((index + step + ReverbSpaces::numSpaces) % ReverbSpaces::numSpaces);
}

juce::PopupMenu ReverbAudioProcessorEditor::spaceMenu() const
{
    const int index = juce::roundToInt (paramValue (processorRef, ParamID::space));
    juce::PopupMenu menu;
    menu.addSectionHeader ("SPACE");
    for (int i = 0; i < ReverbSpaces::numSpaces; ++i)
        menu.addItem (i + 1, ReverbSpaces::spaceNames[(size_t) i], true, i == index);
    return menu;
}

void ReverbAudioProcessorEditor::spaceChosen (int chosen)
{
    if (chosen >= 1 && chosen <= ReverbSpaces::numSpaces)
        chooseSpace (chosen - 1);
}

void ReverbAudioProcessorEditor::openSpaceMenu()
{
    ReverbLookAndFeel::showMenu (spaceMenu(), spaceKey, [safe = juce::Component::SafePointer (this)] (int chosen)
    {
        if (safe != nullptr)
            safe->spaceChosen (chosen);
    });
}

void ReverbAudioProcessorEditor::showSpace()
{
    const int index = juce::jlimit (0, ReverbSpaces::numSpaces - 1,
                                    juce::roundToInt (paramValue (processorRef, ParamID::space)));
    if (index == shown.space)
        return;

    shown.space = index;
    spaceKey.setButtonText (ReverbSpaces::spaceNames[(size_t) index]);
    spaceKey.setTooltip (juce::String (kSpaceTips[(size_t) index]) + kSpaceHowTo);
}

void ReverbAudioProcessorEditor::showResponse()
{
    const auto file = processorRef.getEarlyResponse();
    if (file == shown.response)
        return;

    shown.response = file;
    const bool loaded = file != juce::File();
    responseKey.setToggleState (loaded, juce::dontSendNotification);
    const juce::String label = loaded ? "IR " + file.getFileNameWithoutExtension().toUpperCase() : juce::String ("IR OFF");
    responseKey.setButtonText (ReverbLookAndFeel::fitKeyLabel (label, false, (float) responseKey.getWidth(),
                                                               ReverbLookAndFeel::keyScale (false, (float) juce::jmax (1, responseKey.getHeight()))));
    responseKey.setTooltip (loaded ? juce::String (kResponseTip) + "\n\nLoaded: " + file.getFullPathName() : juce::String (kResponseTip));
}

juce::PopupMenu ReverbAudioProcessorEditor::responseMenu() const
{
    const auto file = processorRef.getEarlyResponse();
    const bool loaded = file != juce::File();
    juce::PopupMenu menu;
    menu.addSectionHeader ("EARLY REFLECTIONS");
    menu.addItem (loadResponseItem, "Load an impulse response...");
    menu.addItem (spaceResponseItem, "The space's own", true, ! loaded);
    if (loaded)
        menu.addItem (loadedResponseItem, file.getFileName(), false, true);
    return menu;
}

void ReverbAudioProcessorEditor::responseChosen (int chosen)
{
    if (chosen == loadResponseItem)
        chooseResponseFile();
    else if (chosen == spaceResponseItem)
    {
        processorRef.clearEarlyResponse();
        showResponse();
    }
}

void ReverbAudioProcessorEditor::openResponseMenu()
{
    ReverbLookAndFeel::showMenu (responseMenu(), responseKey, [safe = juce::Component::SafePointer (this)] (int chosen)
    {
        if (safe != nullptr)
            safe->responseChosen (chosen);
    });
}

void ReverbAudioProcessorEditor::chooseResponseFile()
{
    const auto current = processorRef.getEarlyResponse();
    responseChooser = std::make_unique<juce::FileChooser> ("Load an impulse response",
                                                           current != juce::File() ? current.getParentDirectory()
                                                                                   : juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                           "*.wav;*.aif;*.aiff;*.flac");
    responseChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe = juce::Component::SafePointer (this)] (const juce::FileChooser& chooser)
    {
        if (safe == nullptr || chooser.getResult() == juce::File())
            return;
        if (const auto error = safe->processorRef.loadEarlyResponse (chooser.getResult()); error.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Impulse response", error);
        safe->showResponse();
    });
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
    shown.outputLeft  = M::fall (shown.outputLeft,  meters.outputLeft,  seconds);
    shown.outputRight = M::fall (shown.outputRight, meters.outputRight, seconds);
    levels.setLevels (shown.input, shown.output);
    tank.setLevels (shown.input, shown.tail, shown.outputLeft, shown.outputRight);
    tank.setSampleRate (processorRef.getSampleRate());
    tank.tick (now);

    showSpace();
    showResponse();
    face.presets.refresh();

    // DECAY's value and the tank's readout say FROZEN while it's on, and both are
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
    paintHeadings (g, s);
    paintKnobLabels (g, s);

    Zanders::Draw::engravedLineH (g, (float) layout.rule.getX(), (float) layout.rule.getRight(), (float) layout.rule.getY(), t, s);
    for (const auto& divider : layout.dividers)
        Zanders::Draw::engravedLineV (g, (float) divider.getX(), (float) divider.getY(), (float) divider.getBottom(), t, s);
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

void ReverbAudioProcessorEditor::paintHeadings (juce::Graphics& g, float s) const
{
    const auto& t = Zanders::theme();
    const auto headingFont = Fonts::sans (11.0f * s, true, 0.16f);   // legend-section
    const auto readoutFont = Fonts::mono (10.0f * s);
    const bool frozen = paramValue (processorRef, ParamID::freeze) >= 0.5f;
    const auto decayText = frozen ? juce::String ("FROZEN") : Format::seconds (paramValue (processorRef, ParamID::decay));

    // SPACE over its key, and DECAY over its lever, with its time.
    g.setFont (headingFont);
    Zanders::Draw::engravedText (g, "SPACE", layout.spaceLabel.toFloat(), juce::Justification::centredLeft, t.ink.regular, t, s);
    Zanders::Draw::engravedText (g, "DECAY", layout.decayHeading.toFloat(),
                                 juce::Justification::centredLeft, t.ink.regular, t, s);
    g.setFont (readoutFont);
    Zanders::Draw::engravedText (g, decayText, layout.decayHeading.toFloat(), juce::Justification::centredRight, t.ink.muted, t, s);

    // The groups' names, quieter than the knobs' own.
    g.setFont (Fonts::sans (10.0f * s, true, 0.24f));
    for (size_t i = 0; i < kGroupNames.size(); ++i)
        Zanders::Draw::engravedText (g, kGroupNames[i], layout.groupHeadings[i].toFloat(), juce::Justification::centred, t.ink.muted, t, s);
}

void ReverbAudioProcessorEditor::paintKnobLabels (juce::Graphics& g, float s) const
{
    const auto& t = Zanders::theme();
    const auto nameFont  = Fonts::sans (11.0f * s, true, 0.22f);   // legend-knob
    const auto valueFont = Fonts::mono (10.0f * s);                // readout

    const std::array<juce::String, numKnobs> values
    {
        Format::milliseconds (paramValue (processorRef, ParamID::preDelay)),
        Format::hertz (paramValue (processorRef, ParamID::lowCut)),
        Format::percent (paramValue (processorRef, ParamID::early)),
        Format::percent (paramValue (processorRef, ParamID::width)),
        Format::percent (paramValue (processorRef, ParamID::mix)),
        Format::decibels (paramValue (processorRef, ParamID::output)),
        Format::multiplier (paramValue (processorRef, ParamID::bass)),
        Format::hertz (paramValue (processorRef, ParamID::damp)),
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

void ReverbAudioProcessorEditor::resized()
{
    uiScale = (float) getWidth() / designWidth;
    const float s = uiScale;
    const auto px = [s] (float v) { return (int) std::round (v * s); };

    // A knob `size` across, centred on `centreX` with its top at `top`, its name and value under it.
    const auto knobAt = [this, px] (size_t i, int centreX, int top, float size)
    {
        knobs[i].setBounds (centreX - px (size * 0.5f), top, px (size), px (size));
        layout.knobLabels[i] = { centreX - px (kCell * 0.5f + 8.0f), top + px (size + 4.0f), px (kCell + 16.0f), px (kLabelsHeight) };
    };

    look.setUiScale (s);
    levels.setUiScale (s);
    tank.setUiScale (s);
    decayLever.setUiScale (s);

    auto area = getLocalBounds().reduced (px (kPanelPad));

    // Header: the wordmark and the preset window; on the right the theme switch.
    layout.header = area.removeFromTop (px (20.0f));
    {
        auto header = layout.header;
        face.themeSwitch.setBounds (header.removeFromRight (px (41.0f)).withSizeKeepingCentre (px (41.0f), px (16.0f)));
        const auto wordmark = (int) std::ceil (Zanders::Fonts::width (wordmarkFont (s), juce::String (kWordmarkHouse) + kWordmarkName));
        header.removeFromLeft (wordmark + px (14.0f));
        face.presets.setBounds (header.removeFromLeft (px (220.0f)).withSizeKeepingCentre (px (220.0f), px (18.0f)));
        header.removeFromLeft (px (14.0f));
        responseKey.setBounds (header.removeFromLeft (px (kResponseWidth)).withSizeKeepingCentre (px (kResponseWidth), px (18.0f)));
        shown.response = juce::File::getCurrentWorkingDirectory();   // fit its label to the new size
        showResponse();
    }

    // The tank, the full width.
    area.removeFromTop (px (16.0f));
    tank.setBounds (area.removeFromTop (px (TankDisplay::designHeight)));

    // The main row: the SPACE key, DECAY's lever, and MIX, big, on the right.
    area.removeFromTop (px (20.0f));
    {
        const auto row = area.removeFromTop (px (kBigKnob + 4.0f + kLabelsHeight));
        const int  centreY = row.getY() + px (kBigKnob * 0.5f);

        knobAt (mixKnob, row.getRight() - px (kColumn * 0.5f), row.getY(), kBigKnob);

        const int leverX = row.getX() + px (kColumn + kMainGap);
        const int leverW = row.getRight() - px (kColumn + kMainGap) - leverX;
        decayLever.setBounds (leverX, centreY - px (DecayLever::designHeight * 0.5f) + px (6.0f), leverW, px (DecayLever::designHeight));
        layout.decayHeading = { leverX, decayLever.getY() - px (20.0f), leverW, px (14.0f) };

        // SPACE: its name over the key, in line with DECAY's, the key level with the lever's groove.
        layout.spaceLabel = layout.decayHeading.withX (row.getX()).withWidth (px (kColumn));
        const int grooveY = decayLever.getY() + px ((DecayLever::designHeight - 12.0f) * 0.5f);   // over its marks
        spaceKey.setBounds (row.getX(), grooveY - px (9.0f), px (kColumn), px (18.0f));
    }

    // An engraved line, then the rest in three groups: SHAPE (PRE-DELAY, EARLY,
    // WIDTH) | TONE (LOW CUT, BASS, DAMP) | OUTPUT (LEVEL, then FREEZE over the meters).
    area.removeFromTop (px (14.0f));
    layout.rule = area.removeFromTop (px (1.0f));
    area.removeFromTop (px (14.0f));
    {
        auto row = area.removeFromTop (px (14.0f + 8.0f + kSmallKnob + 4.0f + kLabelsHeight));
        const int knobsY = row.getY() + px (14.0f + 8.0f);
        const auto cells = [&] (int count) { return row.removeFromLeft (px ((float) count * kCell)); };
        const auto place = [&] (juce::Rectangle<int> group, std::initializer_list<size_t> members)
        {
            int x = group.getX();
            for (auto i : members)
            {
                knobAt (i, x + px (kCell * 0.5f), knobsY, kSmallKnob);
                x += px (kCell);
            }
            return group.withHeight (px (14.0f));
        };

        layout.groupHeadings[0] = place (cells (3), { preDelayKnob, earlyKnob, widthKnob });
        row.removeFromLeft (px (kGroupGap));
        layout.dividers[0] = row.removeFromLeft (px (1.0f)).withY (row.getY()).withHeight (row.getHeight());
        row.removeFromLeft (px (kGroupGap));
        layout.groupHeadings[1] = place (cells (3), { lowCutKnob, bassKnob, dampKnob });
        row.removeFromLeft (px (kGroupGap));
        layout.dividers[1] = row.removeFromLeft (px (1.0f)).withY (row.getY()).withHeight (row.getHeight());
        row.removeFromLeft (px (kGroupGap));

        const auto freezeColumn = row.removeFromRight (px (kColumn));
        place (cells (1), { outputKnob });
        layout.groupHeadings[2] = layout.dividers[1].withX (layout.dividers[1].getRight()).withRight (freezeColumn.getRight()).withHeight (px (14.0f));

        const int y = knobsY + px (kSmallKnob * 0.5f - 9.0f);
        freezeKey.setBounds (freezeColumn.getX(), y, px (kColumn), px (18.0f));
        freezeKey.setButtonText (ReverbLookAndFeel::fitKeyLabel ("FREEZE", false, (float) freezeKey.getWidth(),
                                                                   ReverbLookAndFeel::keyScale (false, (float) freezeKey.getHeight())));
        levels.setBounds (freezeColumn.getX(), y + px (30.0f), px (kColumn), px (LevelStrip::stackedHeight));
    }
}
