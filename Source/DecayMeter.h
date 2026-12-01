#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>

#include "ParamIDs.h"
#include "ReverbTheme.h"
#include "ReverbVisualModel.h"
#include "Zanders/ZandersDraw.h"

/**
    DecayMeter: the tail's envelope, as an LED meter (Zanders Plugins Designs).

    Thirty columns of LED segments, one per moment after a sound, from 0 (left)
    to the meter's window (right), each as tall as the tail is then
    (ReverbVisualModel): flat at the floor through PRE-DELAY, then falling 60 dB
    over DECAY, or level while FROZEN. A column's colour is its level (green,
    amber from -18 dB, red from -6 dB). The columns light from the right up to
    the tail's live level, so you watch a tail run out along its decay; the
    unlit ones stay faintly visible.

    Above it DECAY, the space and its decay time; below, the time axis.
*/
class DecayMeter : public juce::Component
{
public:
    explicit DecayMeter (const juce::AudioProcessorValueTreeState& state)
        : decay    (state.getRawParameterValue (ParamID::decay)),
          space    (state.getRawParameterValue (ParamID::space)),
          preDelay (state.getRawParameterValue (ParamID::preDelay)),
          freeze   (state.getRawParameterValue (ParamID::freeze))
    {
        setInterceptsMouseClicks (false, false);
    }

    void setUiScale (float s) noexcept { uiScale = juce::jmax (0.1f, s); }

    /** The tail's peak (linear), which lights the columns. */
    void setTailLevel (float peak)
    {
        if (juce::exactlyEqual (peak, tailPeak))
            return;
        tailPeak = peak;
        repaint();
    }

    /** Redraws when a setting the envelope depends on has changed. From the editor's timer. */
    void refresh()
    {
        const Settings now = current();
        if (now != shown)
        {
            shown = now;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        using namespace Reverb;
        using M = ReverbVisualModel;

        const auto& t = Zanders::theme();
        const float s = uiScale;
        const auto settings = current();
        const float preDelaySeconds = settings.preDelayMs * 0.001f;
        auto b = getLocalBounds().toFloat();

        // --- label row ------------------------------------------------------
        const auto labelRow = b.removeFromTop (14.0f * s);
        g.setFont (Fonts::sans (11.0f * s, true, 0.16f));   // legend-section
        Zanders::Draw::engravedText (g, "DECAY", labelRow, juce::Justification::centredLeft, t.ink.regular, t, s);
        g.setFont (Fonts::mono (10.0f * s));                // readout
        const auto readout = juce::String (ReverbSpaces::spaceNames[(size_t) settings.space]) + " "
                           + (settings.frozen ? juce::String ("FROZEN") : Format::seconds (settings.decay));
        Zanders::Draw::engravedText (g, readout, labelRow, juce::Justification::centredRight, t.ink.muted, t, s);

        // --- the meter window -------------------------------------------------
        b.removeFromTop (6.0f * s);
        const auto window = b.removeFromTop (76.0f * s);
        Zanders::Draw::recess (g, window, 4.0f * s, t.cut.meterWindow, t, s, Zanders::Draw::CutStyle::meter);

        const auto  cols    = window.withTrimmedLeft (8.0f * s).withTrimmedRight (8.0f * s)
                                    .withTrimmedTop (7.0f * s).withTrimmedBottom (6.0f * s);
        const int   n       = M::numColumns;
        const float gap     = 2.0f * s;
        const float colW    = (cols.getWidth() - gap * (float) (n - 1)) / (float) n;
        const float segH    = 3.0f * s;
        const float segStep = 5.0f * s;
        const float tailDb  = ReverbSpaces::gainToDb (tailPeak);
        const float span    = M::windowSeconds (preDelaySeconds, settings.decay);

        for (int i = 0; i < n; ++i)
        {
            const float level  = M::envelopeDb (M::columnSeconds (i, span), preDelaySeconds, settings.decay, settings.frozen);
            const float height = cols.getHeight() * M::columnHeight (i, preDelaySeconds, settings.decay, settings.frozen);
            const float cx     = cols.getX() + (float) i * (colW + gap);
            const bool  lit    = M::columnLit (i, tailDb, preDelaySeconds, settings.decay, settings.frozen);

            juce::Colour colour;
            if (level < -18.0f)     colour = lit ? t.meter.low  : t.meter.lowOff;
            else if (level < -6.0f) colour = lit ? t.meter.mid  : t.meter.midOff;
            else                    colour = lit ? t.meter.high : t.meter.highOff;

            const int segments = juce::jmax (1, (int) std::floor ((height + segStep - segH) / segStep));
            juce::RectangleList<float> column;
            for (int k = 0; k < segments; ++k)
                column.addWithoutMerging ({ cx, cols.getBottom() - segH - (float) k * segStep, colW, segH });

            if (lit)
            {
                // A 2 px glow in the LED's own colour.
                g.setColour (colour.withAlpha (0.3f));
                g.fillRect (column.getBounds().expanded (1.5f * s));
            }
            g.setColour (colour);
            g.fillRectList (column);
        }

        // --- axis: time after the sound, seconds (space-between) ----------------
        b.removeFromTop (4.0f * s);
        const auto axisRow = b.removeFromTop (12.0f * s);
        g.setFont (Fonts::mono (9.0f * s));   // readout-small
        const float labelW = 34.0f * s;
        for (int k = 0; k <= 4; ++k)
        {
            const float anchor = axisRow.getX() + (float) k / 4.0f * axisRow.getWidth();
            auto just = juce::Justification::centred;
            float lx = anchor - labelW * 0.5f;
            if (k == 0) { just = juce::Justification::centredLeft;  lx = axisRow.getX(); }
            if (k == 4) { just = juce::Justification::centredRight; lx = axisRow.getRight() - labelW; }
            Zanders::Draw::engravedText (g, juce::String (M::axisLabel (k, span)), juce::Rectangle (lx, axisRow.getY(), labelW, axisRow.getHeight()),
                                         just, t.ink.muted, t, s);
        }
    }

private:
    struct Settings
    {
        int   space      = -1;
        float decay      = -1.0f;
        float preDelayMs = -1.0f;
        bool  frozen     = false;

        bool operator!= (const Settings& other) const noexcept
        {
            return space != other.space || ! juce::exactlyEqual (decay, other.decay)
                || ! juce::exactlyEqual (preDelayMs, other.preDelayMs) || frozen != other.frozen;
        }
    };

    Settings current() const noexcept
    {
        return { juce::jlimit (0, ReverbSpaces::numSpaces - 1, juce::roundToInt (space->load())),
                 decay->load(), preDelay->load(), freeze->load() >= 0.5f };
    }

    const std::atomic<float>* decay;
    const std::atomic<float>* space;
    const std::atomic<float>* preDelay;
    const std::atomic<float>* freeze;
    Settings shown;
    float    tailPeak = 0.0f;
    float    uiScale  = 1.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DecayMeter)
};
