#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>

#include "PluginProcessor.h"
#include "LevelStrip.h"
#include "TankDisplay.h"
#include "DecayLever.h"
#include "PresetButton.h"
#include "ReverbLookAndFeel.h"
#include "Zanders/ZandersThemeSwitch.h"

/**
    ReverbAudioProcessorEditor, in the Zanders Plugins Designs rack look: the
    open tank.

    A brushed-metal faceplate (light) or black anodised one (dark), 820 x 575
    at 1x, top to bottom:

      1. the header: wordmark, preset window, the IR key (a recorded room's
         first moments as the early reflections) and the theme switch;
      2. TANK, with a readout of the space, the damper and the decay time, over
         the tank: a steel plate on springs behind glass that rings with the
         reverb's sound, with the damper over it (TankDisplay);
      3. DECAY as a long lever under it, its times marked: pull the damper away
         for a longer tail (DecayLever); BASS on its left (the lows' decay time,
         as a multiple of it) and DAMP on its right (where the highs' has halved);
      4. the four SPACE keys (ROOM, HALL, PLATE, CHAMBER) in a column; six equal
         knobs with their names and values under them (PRE-DELAY, LOW CUT, EARLY,
         WIDTH, MIX, OUTPUT); and FREEZE over the IN, TAIL and OUT meters.

    Everything is drawn natively (no WebView) and scales proportionally from
    the 820 px design, 1x to 2x.
*/
class ReverbAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                            private juce::Timer,
                                            private Zanders::ThemeManager::Listener
{
public:
    explicit ReverbAudioProcessorEditor (ReverbAudioProcessor&);
    ~ReverbAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr float designWidth  = Reverb::Face::designWidth;
    static constexpr float designHeight = Reverb::Face::designHeight;

    /** The IR key's menu: load a file, the space's own reflections, and the file
        loaded (if any), greyed out. */
    juce::PopupMenu responseMenu() const;
    /** Acts on the menu's choice (0: closed, choosing nothing). */
    void responseChosen (int chosen);

    static constexpr int loadResponseItem   = 1;
    static constexpr int spaceResponseItem  = 2;
    static constexpr int loadedResponseItem = 3;

private:
    void timerCallback() override;
    void themeChanged() override;
    void paintHeader (juce::Graphics&, float scale) const;
    void paintHeadings (juce::Graphics&, float scale) const;
    void paintKnobLabels (juce::Graphics&, float scale) const;
    void chooseSpace (int index);
    void showSpace();
    void showResponse();
    void openResponseMenu();
    void chooseResponseFile();

    ReverbAudioProcessor& processorRef;
    ReverbLookAndFeel     look;

    // The knobs: the row along the bottom (PRE-DELAY, LOW CUT, EARLY, WIDTH, MIX,
    // OUTPUT), then the two either side of DECAY's lever (BASS, DAMP).
    static constexpr int numRowKnobs = 6;
    static constexpr int numKnobs = numRowKnobs + 2;
    std::array<juce::Slider, numKnobs> knobs;
    DecayLever decayLever;

    std::array<juce::TextButton, ReverbSpaces::numSpaces> spaceKeys;
    juce::TextButton freezeKey;
    juce::TextButton responseKey;
    std::unique_ptr<juce::FileChooser> responseChooser;

    LevelStrip  levels;
    TankDisplay tank;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    struct Attachments
    {
        std::array<std::unique_ptr<SliderAttachment>, numKnobs> knobs;
        std::unique_ptr<SliderAttachment> decay;
        std::unique_ptr<ButtonAttachment> freeze;
    };
    Attachments attachments;

    // Painted regions computed by resized() and read back by paint().
    struct Layout
    {
        juce::Rectangle<int> header;
        juce::Rectangle<int> tankHeading;
        juce::Rectangle<int> decayHeading;
        std::array<juce::Rectangle<int>, numKnobs> knobLabels;
        std::array<juce::Rectangle<int>, 2> dividers;
    };
    Layout layout;

    // The meters as shown: a peak jumps up and falls back at 20 dB a second.
    struct Shown
    {
        float input  = 0.0f;
        float tail   = 0.0f;
        float output = 0.0f;
        float outputLeft  = 0.0f;   // each side, for the tank's L and R pickups
        float outputRight = 0.0f;
        double lastTick = 0.0;
        int    space = -1;
        bool   frozen = false;
        juce::File response { juce::File::getCurrentWorkingDirectory() };   // anything but what's loaded: shown at once
    };
    Shown shown;

    float uiScale = 1.0f;

    // The faceplate's own parts: the header's preset window, the theme switch,
    // the cached plate and the tooltips.
    struct Face
    {
        Face (ReverbAudioProcessor& p, juce::LookAndFeel& keys, juce::Component& editor)
            : presets (p, keys), tooltips (&editor, 600) {}

        PresetButton              presets;
        Zanders::ThemeSwitch      themeSwitch;
        Zanders::Draw::PlateCache plate;
        juce::TooltipWindow       tooltips;
    };
    Face face;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReverbAudioProcessorEditor)
};
