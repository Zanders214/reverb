#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>

#include "ReverbTheme.h"
#include "ReverbVisualModel.h"
#include "Zanders/ZandersDraw.h"

/**
    LevelStrip: Reverb's three signal LEDs (IN / TAIL / OUT), an LED strip in
    the Zanders design system.

    IN, TAIL and OUT are the peak levels of the input, of the reverb itself
    (before MIX) and of the output: green, red and blue, lit from -48 dBFS up.
    Each cell has its LED, its name and a live value.

    Compact (setCompact), it's a row of lamps for a header: each LED and its
    name only, right-aligned, 14 px apart.

    Read-only: the editor feeds it the meters on its timer.
*/
class LevelStrip : public juce::Component
{
public:
    LevelStrip() { setInterceptsMouseClicks (false, false); }

    void setUiScale (float s) noexcept { uiScale = juce::jmax (0.1f, s); }
    void setCompact (bool c)           { compact = c; repaint(); }

    /** The width the compact row needs at face scale `s`. */
    static float compactWidth (float s)
    {
        float w = 0.0f;
        for (const auto* name : { "IN", "TAIL", "OUT" })
            w += (9.0f + 5.0f) * s + Zanders::Fonts::width (compactFont (s), name) + 14.0f * s;
        return w - 14.0f * s;
    }

    /** The input, tail and output peaks (linear). */
    void setLevels (float inputPeak, float tailPeak, float outputPeak)
    {
        if (juce::exactlyEqual (inputPeak, input) && juce::exactlyEqual (tailPeak, tail) && juce::exactlyEqual (outputPeak, output))
            return;
        input  = inputPeak;
        tail   = tailPeak;
        output = outputPeak;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        using namespace Reverb;
        using M = ReverbVisualModel;

        struct Cell
        {
            const char*  name;
            juce::Colour colour;
            float        intensity;
            juce::String value;
        };

        const std::array<Cell, 3> cells
        {{
            { "IN",   Palette::input(),  M::levelIntensity (ReverbSpaces::gainToDb (input)),  Format::level (input) },
            { "TAIL", Palette::tail(),   M::levelIntensity (ReverbSpaces::gainToDb (tail)),   Format::level (tail) },
            { "OUT",  Palette::output(), M::levelIntensity (ReverbSpaces::gainToDb (output)), Format::level (output) },
        }};

        const auto& t = Zanders::theme();
        const float s = uiScale;
        const auto  bounds = getLocalBounds().toFloat();

        if (compact)
        {
            const float led = 9.0f * s;
            float x = bounds.getRight() - compactWidth (s);
            g.setFont (compactFont (s));
            for (const auto& cell : cells)
            {
                Zanders::Draw::led (g, { x + led * 0.5f, bounds.getCentreY() }, led, cell.colour, M::ledLevel (cell.intensity), t, s);
                x += led + 5.0f * s;
                const float w = Zanders::Fonts::width (compactFont (s), cell.name);
                Zanders::Draw::engravedText (g, cell.name, { x, bounds.getY(), w + 2.0f * s, bounds.getHeight() },
                                             juce::Justification::centredLeft, t.ink.regular, t, s);
                x += w + 14.0f * s;
            }
            return;
        }

        // An LED strip: engraved lines above and below, and between the cells.
        const auto  n     = (int) cells.size();
        const float line  = Zanders::Draw::hairline (s);
        const float cellW = bounds.getWidth() / (float) n;
        Zanders::Draw::engravedLineH (g, bounds.getX(), bounds.getRight(), bounds.getY(), t, s);
        Zanders::Draw::engravedLineH (g, bounds.getX(), bounds.getRight(), bounds.getBottom() - 2.0f * line, t, s);
        for (int i = 1; i < n; ++i)
            Zanders::Draw::engravedLineV (g, bounds.getX() + cellW * (float) i - line, bounds.getY() + 2.0f * line,
                                          bounds.getBottom() - 2.0f * line, t, s);

        const auto nameFont  = Fonts::sans (12.0f * s, true, 0.08f);   // legend-led
        const auto valueFont = Fonts::mono (9.0f * s);                 // readout-small
        const float pad = 12.0f * s;
        const float led = 10.0f * s;

        for (int i = 0; i < n; ++i)
        {
            const auto& cell = cells[(size_t) i];
            const juce::Rectangle area (bounds.getX() + (float) i * cellW, bounds.getY(), cellW, bounds.getHeight());

            Zanders::Draw::led (g, { area.getX() + pad + led * 0.5f, area.getCentreY() }, led, cell.colour,
                                M::ledLevel (cell.intensity), t, s);

            const float textX = area.getX() + pad + led + 8.0f * s;
            const juce::Rectangle text (textX, area.getCentreY() - 12.0f * s, area.getRight() - textX - 4.0f * s, 24.0f * s);

            g.setFont (nameFont);
            Zanders::Draw::engravedText (g, cell.name, text.withHeight (12.0f * s), juce::Justification::centredLeft,
                                         t.ink.regular, t, s);
            g.setFont (valueFont);
            g.setColour (t.ink.muted);
            g.drawText (cell.value, text.withTrimmedTop (13.0f * s), juce::Justification::centredLeft, false);
        }
    }

private:
    static juce::Font compactFont (float s) { return Reverb::Fonts::sans (11.0f * s, true, 0.16f); }   // legend-section

    bool  compact = false;
    float input  = 0.0f;
    float tail   = 0.0f;
    float output = 0.0f;
    float uiScale = 1.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LevelStrip)
};
