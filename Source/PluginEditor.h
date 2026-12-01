#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>

#include "PluginProcessor.h"
#include "LevelStrip.h"
#include "WaterfallDisplay.h"
#include "PresetButton.h"
#include "ReverbLookAndFeel.h"
#include "Zanders/ZandersThemeSwitch.h"

/**
    ReverbAudioProcessorEditor, in the Zanders Plugins Designs rack look.

    A brushed-metal faceplate (light) or black anodised one (dark), 760 x 536
    at 1x, top to bottom:

      1. the header: wordmark, preset window, the IN, TAIL and OUT lamps and the
         theme switch;
      2. the waterfall: the tail over time as a landscape of LED bars,
         frequency left to right, time going back (WaterfallDisplay);
      3. four push keys for the SPACE: ROOM, HALL, PLATE, CHAMBER (the lamp of
         the one in use is lit), then the FREEZE key;
      4. seven equal knobs, each with its name and value under it: DECAY,
         PRE-DELAY, LOW CUT, DAMP, WIDTH, MIX, OUTPUT;
      5. a readout: the space, DECAY, PRE-DELAY and DAMP.

    Everything is drawn natively (no WebView) and scales proportionally from
    the 760 px design, 1x to 2x.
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

private:
    void timerCallback() override;
    void themeChanged() override;
    void paintHeader (juce::Graphics&, float scale) const;
    void paintKnobLabels (juce::Graphics&, float scale) const;
    void paintReadout (juce::Graphics&, float scale) const;
    void chooseSpace (int index);
    void showSpace();

    ReverbAudioProcessor& processorRef;
    ReverbLookAndFeel     look;

    // The knobs, in the order they're laid out: DECAY, PRE-DELAY, LOW CUT, DAMP,
    // WIDTH, MIX, OUTPUT.
    static constexpr int numKnobs = 7;
    std::array<juce::Slider, numKnobs> knobs;

    std::array<juce::TextButton, ReverbSpaces::numSpaces> spaceKeys;
    juce::TextButton freezeKey;

    LevelStrip       levels;
    WaterfallDisplay waterfall;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    struct Attachments
    {
        std::array<std::unique_ptr<SliderAttachment>, numKnobs> knobs;
        std::unique_ptr<ButtonAttachment> freeze;
    };
    Attachments attachments;

    // Painted regions computed by resized() and read back by paint().
    struct Layout
    {
        juce::Rectangle<int> header;
        std::array<juce::Rectangle<int>, numKnobs> knobLabels;
        juce::Rectangle<int> readout;
    };
    Layout layout;

    // The meters as shown: a peak jumps up and falls back at 20 dB a second.
    struct Shown
    {
        float input  = 0.0f;
        float tail   = 0.0f;
        float output = 0.0f;
        double lastTick = 0.0;
        int    space = -1;
        bool   frozen = false;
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
