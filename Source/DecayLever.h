#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <optional>

#include "ReverbLookAndFeel.h"
#include "ReverbTheme.h"
#include "ReverbVisualModel.h"
#include "Zanders/ZandersDraw.h"

/**
    DecayLever: DECAY as a long lever across the face (Zanders::LookAndFeel's
    lever), with its times marked under it: 0.2, 0.5, 1, 2, 5, 10, 20 s.
    Clicking a mark sets DECAY to it. 46 px tall at 1x: the lever's 30, a
    4 px gap and the marks' 12.

    The editor attaches it to the parameter like any slider.
*/
class DecayLever : public juce::Slider
{
public:
    static constexpr float designHeight = 46.0f;

    DecayLever()
        : juce::Slider (juce::Slider::LinearHorizontal, juce::Slider::NoTextBox)
    {
        ReverbLookAndFeel::setLever (*this, true);
    }

    void setUiScale (float s) noexcept { uiScale = juce::jmax (0.1f, s); }

    /** Where mark `seconds` is, across the lever. */
    float markX (float seconds) const { return (float) getPositionOfValue (seconds); }

    void paint (juce::Graphics& g) override
    {
        juce::Slider::paint (g);

        const auto& t = Zanders::theme();
        const float s = uiScale;
        g.setFont (Reverb::Fonts::mono (9.0f * s));
        const float top = (designHeight - 12.0f) * s;
        for (const float mark : ReverbVisualModel::decayMarks)
        {
            const float x = markX (mark);
            Zanders::Draw::engravedText (g, juce::String (ReverbVisualModel::markLabel (mark)), { x - 15.0f * s, top, 30.0f * s, 12.0f * s },
                                         juce::Justification::centred, t.ink.muted, t, s);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        juce::Slider::mouseDown (e);   // starts the gesture
        if (const auto mark = markAt (e.position); mark.has_value())
            setValue ((double) *mark, juce::sendNotificationSync);
    }

    /** The mark under `position`, if any (its label is 30 px wide at 1x). */
    std::optional<float> markAt (juce::Point<float> position) const
    {
        if (position.y < (designHeight - 14.0f) * uiScale)
            return std::nullopt;
        for (const float mark : ReverbVisualModel::decayMarks)
            if (std::abs (position.x - markX (mark)) <= 15.0f * uiScale)
                return mark;
        return std::nullopt;
    }

private:
    float uiScale = 1.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DecayLever)
};
