#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>

#include "PluginProcessor.h"
#include "LevelStrip.h"
#include "DecayMeter.h"
#include "PresetButton.h"
#include "ReverbLookAndFeel.h"
#include "Zanders/ZandersThemeSwitch.h"

/**
    ReverbAudioProcessorEditor, in the Zanders Plugins Designs rack look.

    A brushed-metal faceplate (light) or black anodised one (dark), 360 x 642
    at 1x, top to bottom:

      1. the header: wordmark, preset window, FREEZE key, and the theme
         switch centred under FREEZE;
      2. the DECAY knob (the design system's big knob, 172 px);
      3. an LED strip: IN, TAIL and OUT;
      4. four push keys for the SPACE: ROOM, HALL, PLATE, CHAMBER (the lamp of
         the one in use is lit);
      5. the DECAY meter: the tail's envelope as an LED meter, lit by the tail;
      6. an engraved divider, then three rows of faders: PRE-DELAY and WIDTH,
         LOW CUT and DAMP, MIX and OUTPUT.

    Everything is drawn natively (no WebView) and scales proportionally from
    the 360 px design, 1x to 2x.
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

    static constexpr float designWidth  = 360.0f;
    static constexpr float designHeight = 642.0f;

private:
    void timerCallback() override;
    void themeChanged() override;
    void paintHeader (juce::Graphics&, float scale) const;
    void paintFaderLabels (juce::Graphics&, float scale) const;
    void chooseSpace (int index);
    void showSpace();

    ReverbAudioProcessor& processorRef;
    ReverbLookAndFeel     look;

    juce::Slider decaySlider;

    // The faders, in the order they're laid out, two to a row: PRE-DELAY, WIDTH;
    // LOW CUT, DAMP; MIX, OUTPUT.
    static constexpr int numFaders = 6;
    std::array<juce::Slider, numFaders> faders;

    std::array<juce::TextButton, ReverbSpaces::numSpaces> spaceKeys;
    juce::TextButton freezeKey;

    LevelStrip    levels;
    DecayMeter    decayMeter;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    struct Attachments
    {
        std::unique_ptr<SliderAttachment> decay;
        std::array<std::unique_ptr<SliderAttachment>, numFaders> faders;
        std::unique_ptr<ButtonAttachment> freeze;
    };
    Attachments attachments;

    // Painted regions computed by resized() and read back by paint().
    struct Layout
    {
        juce::Rectangle<int> header;
        std::array<juce::Rectangle<int>, numFaders> faderLabels;
        int dividerY = 0;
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
