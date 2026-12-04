#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>

#include "PluginProcessor.h"
#include "LevelStrip.h"
#include "TankDisplay.h"
#include "DecayLever.h"
#include "PresetButton.h"
#include "SpaceKey.h"
#include "ReverbLookAndFeel.h"
#include "Zanders/ZandersThemeSwitch.h"

/**
    ReverbAudioProcessorEditor, in the Zanders Plugins Designs rack look: the
    open tank.

    A brushed-metal faceplate (light) or black anodised one (dark), 820 x 575
    at 1x, top to bottom:

      1. the header: wordmark, preset window, the IR key (a recorded room's
         first moments as the early reflections) and the theme switch;
      2. the tank: a steel plate on springs behind glass that rings with the
         reverb's sound, with the damper over it (TankDisplay);
      3. the main row, the three settings reached for first: the SPACE key
         (a click steps ROOM, HALL, PLATE, CHAMBER; a right-click lists them),
         DECAY as a long lever, its times marked (DecayLever), and MIX, big;
      4. under an engraved line, smaller knobs in three named groups: SHAPE
         (PRE-DELAY, EARLY, WIDTH), TONE (LOW CUT, BASS, DAMP) and OUTPUT
         (LEVEL, then FREEZE over the IN and OUT meters).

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

    /** The SPACE key's right-click menu: every space, the one in use ticked.
        Item i + 1 is space i. */
    juce::PopupMenu spaceMenu() const;
    /** Acts on the menu's choice (0: closed, choosing nothing). */
    void spaceChosen (int chosen);

private:
    void timerCallback() override;
    void themeChanged() override;
    void paintHeader (juce::Graphics&, float scale) const;
    void paintHeadings (juce::Graphics&, float scale) const;
    void paintKnobLabels (juce::Graphics&, float scale) const;
    void chooseSpace (int index);
    void stepSpace (int step);
    void openSpaceMenu();
    void showSpace();
    void showResponse();
    void openResponseMenu();
    void chooseResponseFile();

    ReverbAudioProcessor& processorRef;
    ReverbLookAndFeel     look;

    // The knobs: PRE-DELAY, LOW CUT, EARLY, WIDTH, MIX, OUTPUT (LEVEL), BASS, DAMP.
    // MIX is the big one in the main row; the rest sit in their groups.
    static constexpr int numKnobs = 8;
    std::array<juce::Slider, numKnobs> knobs;
    DecayLever decayLever;

    SpaceKey spaceKey;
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
        juce::Rectangle<int> decayHeading;
        juce::Rectangle<int> spaceLabel;
        std::array<juce::Rectangle<int>, numKnobs> knobLabels;
        std::array<juce::Rectangle<int>, 3> groupHeadings;
        std::array<juce::Rectangle<int>, 2> dividers;
        juce::Rectangle<int> rule;   // the line over the groups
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
