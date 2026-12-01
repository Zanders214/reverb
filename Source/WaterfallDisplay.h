#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>

#include "ParamIDs.h"
#include "ReverbTheme.h"
#include "ReverbVisualModel.h"
#include "Zanders/ZandersDraw.h"

/**
    WaterfallDisplay: the tail as a landscape of LED bars (Zanders Plugins Designs).

    In a recessed meter window, 708 x 280 at 1x: 13 rows of 40 LED bars, seen
    from the front and a little above, like a loudspeaker's decay plot. Left to
    right is frequency, 20 Hz to 20 kHz; back to front is time after a sound, 0
    (the back row) to the meter's window (the front one), so each later, quieter
    row stands lower and in front of the one before and none is hidden. Each
    bar is as tall as that band is then (ReverbVisualModel): the rows stay empty
    through PRE-DELAY, then fall 60 dB over DECAY, the highs sooner as DAMP takes
    them, with LOW CUT trimming the lows. FROZEN, every row is the same.

    A bar is an LED meter: green, amber from -18 dB, red from -6 dB. The rows
    light from the front back to the tail's live level, so you watch a tail run
    out towards you; the unlit ones stay faintly visible.
*/
class WaterfallDisplay : public juce::Component
{
public:
    static constexpr float designWidth  = 708.0f;
    static constexpr float designHeight = 280.0f;

    explicit WaterfallDisplay (const juce::AudioProcessorValueTreeState& state)
        : decay    (state.getRawParameterValue (ParamID::decay)),
          space    (state.getRawParameterValue (ParamID::space)),
          preDelay (state.getRawParameterValue (ParamID::preDelay)),
          damp     (state.getRawParameterValue (ParamID::damp)),
          lowCut   (state.getRawParameterValue (ParamID::lowCut)),
          freeze   (state.getRawParameterValue (ParamID::freeze))
    {
        setInterceptsMouseClicks (false, false);
        setTitle ("Reverb tail");
        setDescription ("The reverb's tail over time: frequency left to right, time going back.");
        refresh();
    }

    void setUiScale (float s) noexcept { uiScale = juce::jmax (0.1f, s); }

    /** The sample rate the levels are worked out at (DAMP and LOW CUT are one-pole filters). */
    void setSampleRate (double rate)
    {
        sampleRate = rate > 0.0 ? rate : 48000.0;
        refresh();
    }

    /** The tail's peak (linear), which lights the rows. */
    void setTailLevel (float peak)
    {
        const float tailDb = ReverbSpaces::gainToDb (peak);
        int lit = 0;
        for (int row = 0; row < ReverbVisualModel::numRows; ++row)
            lit += ReverbVisualModel::rowLit (row, tailDb, shown) ? 1 : 0;
        tailPeak = peak;
        if (lit != litRows)
        {
            litRows = lit;
            repaint();
        }
    }

    /** Works the bars out again when a setting they depend on has changed. From the editor's timer. */
    void refresh()
    {
        const auto now = current();
        if (same (now, shown) && levelsReady)
            return;

        shown = now;
        levelsReady = true;
        for (int row = 0; row < ReverbVisualModel::numRows; ++row)
            for (int band = 0; band < ReverbVisualModel::numBands; ++band)
                levels[(size_t) row][(size_t) band] = ReverbVisualModel::waterfallDb (
                    ReverbVisualModel::bandHz (band),
                    ReverbVisualModel::rowSeconds (row, ReverbVisualModel::windowSeconds (now.preDelaySeconds, now.decaySeconds)),
                    now);
        setTailLevel (tailPeak);
        repaint();
    }

    /** How many rows the tail lights now (for tests). */
    int getLitRows() const noexcept { return litRows; }

    void paint (juce::Graphics& g) override
    {
        using namespace Reverb;
        using M = ReverbVisualModel;

        const auto& t = Zanders::theme();
        const float s = uiScale;
        const auto  b = getLocalBounds().toFloat();
        const auto  at = [&b, s] (float x, float y) { return juce::Point (b.getX() + x * s, b.getY() + y * s); };

        Zanders::Draw::recess (g, b, 4.0f * s, t.cut.meterWindow, t, s, Zanders::Draw::CutStyle::meter);

        // A faint dot grid behind the bars, like an unlit LED matrix.
        {
            juce::RectangleList<float> dots;
            for (float y = 4.0f; y < designHeight - 2.0f; y += 8.0f)
                for (float x = 4.0f; x < designWidth - 2.0f; x += 8.0f)
                    dots.addWithoutMerging ({ at (x, y).x, at (x, y).y, 1.5f * s, 1.5f * s });
            g.setColour (juce::Colours::white.withAlpha (0.035f));
            g.fillRectList (dots);
        }

        const auto legend = t.key.legend;
        const auto dim    = legend.withAlpha (0.5f);

        g.setFont (Fonts::sans (11.0f * s, true, 0.16f));
        g.setColour (legend);
        g.drawText ("TAIL OVER TIME", juce::Rectangle (at (12.0f, 8.0f), at (300.0f, 22.0f)), juce::Justification::centredLeft, false);
        g.setFont (Fonts::mono (10.0f * s));
        g.setColour (shown.frozen ? t.led.amber : dim);
        g.drawText (shown.frozen ? juce::String ("FROZEN: THE TAIL HOLDS") : juce::String (juce::CharPointer_UTF8 ("BACK = NOW  \xc2\xb7  FRONT = LATER")),
                    juce::Rectangle (at (designWidth - 312.0f, 8.0f), at (designWidth - 12.0f, 22.0f)),
                    juce::Justification::centredRight, false);

        // The rows, back (now) to front (later), so the nearer ones stand in front.
        const float segH = 3.0f * s, segStep = 4.0f * s, barW = barWidth * s, barStep = barPitch * s;
        const int   maxSegments = (int) (rowHeight / 4.0f);
        const float tailDb = ReverbSpaces::gainToDb (tailPeak);

        for (int row = 0; row < M::numRows; ++row)
        {
            const auto  origin = at (rowLeft (row), rowBaseline (row));
            const bool  lit    = M::rowLit (row, tailDb, shown);
            const float alpha  = 1.0f - 0.05f * (float) depth (row);

            g.setColour (juce::Colours::white.withAlpha (0.06f * alpha));
            g.fillRect (juce::Rectangle (origin.x, origin.y, rowWidth * s, juce::jmax (1.0f, s)));

            std::array<juce::RectangleList<float>, 3> segments;
            juce::RectangleList<float> glows;
            for (int band = 0; band < M::numBands; ++band)
            {
                const int count = (int) std::floor (M::barHeight (levels[(size_t) row][(size_t) band]) * (float) maxSegments);
                const float x = origin.x + (float) band * barStep;
                if (lit && count > 0)
                    glows.addWithoutMerging ({ x - 1.0f * s, origin.y - (float) count * segStep - 1.0f * s, barW + 2.0f * s, (float) count * segStep + 1.0f * s });
                for (int k = 0; k < count; ++k)
                {
                    const float db = M::floorDb * (1.0f - (float) (k + 1) / (float) maxSegments);
                    const size_t zone = db < -18.0f ? 0 : (db < -6.0f ? 1 : 2);
                    segments[zone].addWithoutMerging ({ x, origin.y - segH - (float) k * segStep, barW, segH });
                }
            }

            const std::array<juce::Colour, 3> on  { t.meter.low,    t.meter.mid,    t.meter.high };
            const std::array<juce::Colour, 3> off { t.meter.lowOff, t.meter.midOff, t.meter.highOff };
            if (! glows.isEmpty())
            {
                // A soft halo round each lit bar, in the LEDs' own green.
                g.setColour (on[0].withAlpha (0.12f * alpha));
                g.fillRectList (glows);
            }
            for (size_t zone = 0; zone < 3; ++zone)
            {
                if (segments[zone].isEmpty())
                    continue;
                g.setColour ((lit ? on[zone] : off[zone]).withMultipliedAlpha (alpha));
                g.fillRectList (segments[zone]);
            }
        }

        // The time axis, up the right-hand side of the rows, in quarters of the window.
        g.setFont (Fonts::mono (10.0f * s));
        g.setColour (dim);
        const float window = M::windowSeconds (shown.preDelaySeconds, shown.decaySeconds);
        for (int k = 0; k <= 4; ++k)
        {
            const int row = k * (M::numRows - 1) / 4;
            const auto p = at (rowLeft (row) + rowWidth + 8.0f, rowBaseline (row) - 12.0f);
            g.drawText (juce::String (M::axisLabel (k, window)), juce::Rectangle (p.x, p.y, 44.0f * s, 11.0f * s),
                        juce::Justification::centredLeft, false);
        }

        // The frequency axis, under the front row.
        g.setFont (Fonts::sans (10.0f * s, true, 0.06f));
        g.setColour (legend);
        constexpr std::array<std::pair<float, const char*>, 3> ticks {{ { 100.0f, "100" }, { 1000.0f, "1K" }, { 10000.0f, "10K" } }};
        for (const auto& [hz, label] : ticks)
        {
            const float band = std::log (hz / M::lowestHz) / std::log (M::highestHz / M::lowestHz) * (float) (M::numBands - 1);
            const auto p = at (rowLeft (M::numRows - 1) + band * barPitch + barWidth * 0.5f - 15.0f, designHeight - 13.0f);
            g.drawText (label, juce::Rectangle (p.x, p.y, 30.0f * s, 11.0f * s), juce::Justification::centred, false);
        }
        g.setColour (dim);
        const auto hzLabel = at (12.0f, designHeight - 13.0f);
        g.drawText ("HZ", juce::Rectangle (hzLabel.x, hzLabel.y, 24.0f * s, 11.0f * s), juce::Justification::centredLeft, false);
    }

private:
    // Where row `i` sits in the window, in design px: the first moment at the
    // back, the last at the front. Each step back is 12 px to the right and 13 px
    // up; the bars, 9 px wide on an 11 px pitch, rise up to 80 px from the baseline.
    static constexpr float rowHeight = 80.0f;
    static constexpr float barWidth  = 9.0f;
    static constexpr float barPitch  = 11.0f;
    static constexpr float rowWidth  = barPitch * (float) ReverbVisualModel::numBands - (barPitch - barWidth);
    static int   depth (int row) noexcept       { return ReverbVisualModel::numRows - 1 - row; }
    static float rowLeft (int row) noexcept     { return 40.0f + 12.0f * (float) depth (row); }
    static float rowBaseline (int row) noexcept { return designHeight - 18.0f - 13.0f * (float) depth (row); }

    ReverbVisualModel::Waterfall current() const noexcept
    {
        ReverbVisualModel::Waterfall w;
        w.space           = juce::jlimit (0, ReverbSpaces::numSpaces - 1, juce::roundToInt (space->load()));
        w.decaySeconds    = decay->load();
        w.preDelaySeconds = preDelay->load() * 0.001f;
        w.dampHz          = damp->load();
        w.lowCutHz        = lowCut->load();
        w.frozen          = freeze->load() >= 0.5f;
        w.sampleRate      = sampleRate;
        return w;
    }

    static bool same (const ReverbVisualModel::Waterfall& a, const ReverbVisualModel::Waterfall& b) noexcept
    {
        return a.space == b.space && juce::exactlyEqual (a.decaySeconds, b.decaySeconds)
            && juce::exactlyEqual (a.preDelaySeconds, b.preDelaySeconds) && juce::exactlyEqual (a.dampHz, b.dampHz)
            && juce::exactlyEqual (a.lowCutHz, b.lowCutHz) && a.frozen == b.frozen
            && juce::exactlyEqual (a.sampleRate, b.sampleRate);
    }

    const std::atomic<float>* decay;
    const std::atomic<float>* space;
    const std::atomic<float>* preDelay;
    const std::atomic<float>* damp;
    const std::atomic<float>* lowCut;
    const std::atomic<float>* freeze;

    ReverbVisualModel::Waterfall shown;
    std::array<std::array<float, (size_t) ReverbVisualModel::numBands>, (size_t) ReverbVisualModel::numRows> levels {};
    bool   levelsReady = false;
    double sampleRate  = 48000.0;
    float  tailPeak    = 0.0f;
    int    litRows     = -1;
    float  uiScale     = 1.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaterfallDisplay)
};
