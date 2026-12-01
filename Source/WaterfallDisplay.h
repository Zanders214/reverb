#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>

#include "ParamIDs.h"
#include "ReverbTheme.h"
#include "ReverbVisualModel.h"
#include "TailAnalyser.h"
#include "Zanders/ZandersDraw.h"

/**
    WaterfallDisplay: the reverb's own sound as a live landscape of LED bars
    (Zanders Plugins Designs).

    In a recessed meter window, 708 x 280 at 1x: 13 rows of 40 LED bars, seen
    from the front and a little above. Left to right is frequency, 20 Hz to
    20 kHz; the front row is what the reverb is playing now, and the rows slide
    back as they age, a whole tail's length (PRE-DELAY and DECAY, rounded up) to
    the back row. Play a note and stop: its tail recedes into the distance as it
    dies away, the highs sooner as DAMP takes them, the lows held back by LOW
    CUT; with FREEZE on, the landscape stays.

    Each row is solid and hides what's behind it, as in a decay plot. A bar is an
    LED meter: green, amber from 70% of its height, red from 90%.

    The editor calls tick() from its timer; the numbers come from TailAnalyser.
*/
class WaterfallDisplay : public juce::Component
{
public:
    static constexpr float designWidth  = 708.0f;
    static constexpr float designHeight = 280.0f;

    WaterfallDisplay (const juce::AudioProcessorValueTreeState& state, const TailScope& scope)
        : decay    (state.getRawParameterValue (ParamID::decay)),
          preDelay (state.getRawParameterValue (ParamID::preDelay)),
          freeze   (state.getRawParameterValue (ParamID::freeze)),
          analyser (scope)
    {
        setInterceptsMouseClicks (false, false);
        setTitle ("Reverb tail");
        setDescription ("The reverb's sound as it plays: frequency left to right, and back into the distance as it ages.");
    }

    void setUiScale (float s) noexcept { uiScale = juce::jmax (0.1f, s); }
    void setSampleRate (double rate)   { analyser.setSampleRate (rate); }

    /** Takes in the latest audio and moves the rows on. From the editor's timer;
        `nowSeconds` is the clock (it only matters once the host stops playing). */
    void tick (double nowSeconds)
    {
        analyser.update (nowSeconds, windowSeconds() / (float) (ReverbVisualModel::numRows - 1));
        const bool sound  = analyser.isShowingSound();
        const bool frozen = freeze->load() >= 0.5f;
        if (sound || showingSound || frozen != showingFrozen || ! juce::exactlyEqual (windowSeconds(), shownWindow))
            repaint();
        showingSound  = sound;
        showingFrozen = frozen;
        shownWindow   = windowSeconds();
    }

    /** Whether any bar is lit (for tests). */
    bool isShowingSound() const noexcept { return analyser.isShowingSound(); }

    void paint (juce::Graphics& g) override
    {
        using namespace Reverb;
        using M = ReverbVisualModel;

        const auto& t = Zanders::theme();
        const float s = uiScale;
        const auto  b = getLocalBounds().toFloat();
        const auto  at = [&b, s] (float x, float y) { return juce::Point (b.getX() + x * s, b.getY() + y * s); };

        paintBackground (g, t, s);

        const auto legend = t.key.legend;
        const auto dim    = legend.withAlpha (0.5f);
        const bool frozen = freeze->load() >= 0.5f;

        g.setFont (Fonts::sans (11.0f * s, true, 0.16f));
        g.setColour (legend);
        g.drawText ("TAIL OVER TIME", juce::Rectangle (at (12.0f, 8.0f), at (300.0f, 22.0f)), juce::Justification::centredLeft, false);
        g.setFont (Fonts::mono (10.0f * s));
        g.setColour (frozen ? t.led.amber : dim);
        g.drawText (frozen ? juce::String ("FROZEN: THE TAIL HOLDS") : juce::String (juce::CharPointer_UTF8 ("FRONT = NOW  \xc2\xb7  BACK = EARLIER")),
                    juce::Rectangle (at (designWidth - 312.0f, 8.0f), at (designWidth - 12.0f, 22.0f)),
                    juce::Justification::centredRight, false);

        // The floor: a line where each row's time stands still, so the rows'
        // movement shows against it.
        for (int d = 0; d < M::numRows; ++d)
        {
            const auto p = at (rowLeft ((float) d), rowBaseline ((float) d));
            g.setColour (juce::Colours::white.withAlpha (0.05f * depthAlpha ((float) d)));
            g.fillRect (juce::Rectangle (p.x, p.y, rowWidth * s, juce::jmax (1.0f, s)));
        }

        // The rows, oldest (at the back) first, so the newer ones stand in front.
        const float phase = analyser.getPhase();
        for (int j = TailAnalyser::historyRows - 1; j >= 0; --j)
        {
            const float fadeOut = j == TailAnalyser::historyRows - 1 ? 1.0f - phase : 1.0f;
            paintRow (g, analyser.getRow (j), (float) j + phase, fadeOut, t, s);
        }
        paintRow (g, analyser.getLive(), 0.0f, 1.0f, t, s);

        // The time axis, up the right-hand side, in quarters of the window: how long ago.
        g.setFont (Fonts::mono (10.0f * s));
        g.setColour (dim);
        const float window = windowSeconds();
        for (int k = 0; k <= 4; ++k)
        {
            const auto d = (float) (k * (M::numRows - 1) / 4);
            const auto p = at (rowLeft (d) + rowWidth + 8.0f, rowBaseline (d) - 12.0f);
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
            const auto p = at (rowLeft (0.0f) + band * barPitch + barWidth * 0.5f - 15.0f, designHeight - 13.0f);
            g.drawText (label, juce::Rectangle (p.x, p.y, 30.0f * s, 11.0f * s), juce::Justification::centred, false);
        }
        g.setColour (dim);
        const auto hzLabel = at (12.0f, designHeight - 13.0f);
        g.drawText ("HZ", juce::Rectangle (hzLabel.x, hzLabel.y, 24.0f * s, 11.0f * s), juce::Justification::centredLeft, false);
    }

private:
    // Where a row `depth` rows back sits in the window, in design px: each row
    // back is one bar to the right and three LED segments up. The bars, 9 px
    // wide on an 11 px pitch, rise up to 80 px from the row's baseline.
    static constexpr float rowHeight = 80.0f;
    static constexpr float barWidth  = 9.0f;
    static constexpr float barPitch  = 11.0f;
    static constexpr float rowWidth  = barPitch * (float) ReverbVisualModel::numBands - (barPitch - barWidth);
    static float rowLeft (float depth) noexcept     { return 40.0f + barPitch * depth; }
    static float rowBaseline (float depth) noexcept { return designHeight - 18.0f - 12.0f * depth; }
    static float depthAlpha (float depth) noexcept  { return 1.0f - 0.05f * depth; }

    /** The recessed window and its faint dot grid, like an unlit LED matrix: drawn
        once per size and theme, as it's under every one of up to 60 frames a second. */
    void paintBackground (juce::Graphics& g, const Zanders::Theme& t, float s)
    {
        const float pixels = g.getInternalContext().getPhysicalPixelScaleFactor();
        const auto  size   = getLocalBounds().getSmallestIntegerContainer();
        if (background.isNull() || backgroundSize != size.getBottomRight() || backgroundTheme != &t
            || ! juce::exactlyEqual (backgroundScale, s * pixels))
        {
            background = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * pixels)),
                                      juce::jmax (1, juce::roundToInt ((float) getHeight() * pixels)), true);
            juce::Graphics ig (background);
            ig.addTransform (juce::AffineTransform::scale (pixels));
            const auto b = getLocalBounds().toFloat();
            Zanders::Draw::recess (ig, b, 4.0f * s, t.cut.meterWindow, t, s, Zanders::Draw::CutStyle::meter);
            juce::RectangleList<float> dots;
            for (float y = 4.0f; y < designHeight - 2.0f; y += 8.0f)
                for (float x = 4.0f; x < designWidth - 2.0f; x += 8.0f)
                    dots.addWithoutMerging ({ x * s, y * s, 1.5f * s, 1.5f * s });
            ig.setColour (juce::Colours::white.withAlpha (0.035f));
            ig.fillRectList (dots);
            backgroundSize  = size.getBottomRight();
            backgroundTheme = &t;
            backgroundScale = s * pixels;
        }
        g.drawImage (background, getLocalBounds().toFloat());
    }

    float windowSeconds() const noexcept
    {
        return ReverbVisualModel::windowSeconds (preDelay->load() * 0.001f, decay->load());
    }

    /** One row of bars, `depth` rows back, with a solid body that hides the rows behind it. */
    void paintRow (juce::Graphics& g, const TailAnalyser::Spectrum& row, float depth, float fade,
                   const Zanders::Theme& t, float s) const
    {
        using M = ReverbVisualModel;
        const float segH = 3.0f * s, segStep = 4.0f * s, barW = barWidth * s, barStep = barPitch * s;
        const int   maxSegments = (int) (rowHeight / 4.0f);
        const auto  b = getLocalBounds().toFloat();
        const juce::Point origin (b.getX() + rowLeft (depth) * s, b.getY() + rowBaseline (depth) * s);
        const float alpha = depthAlpha (depth) * fade;

        std::array<int, (size_t) M::numBands> counts {};
        bool any = false;
        for (int band = 0; band < M::numBands; ++band)
        {
            counts[(size_t) band] = (int) std::floor (M::barHeight (row[(size_t) band]) * (float) maxSegments);
            any = any || counts[(size_t) band] > 0;
        }
        if (! any || alpha <= 0.0f)
            return;

        juce::Path body;
        body.startNewSubPath (origin.x - 1.0f * s, origin.y);
        for (int band = 0; band < M::numBands; ++band)
        {
            const float x   = origin.x + (float) band * barStep;
            const int   n   = counts[(size_t) band];
            const float top = origin.y - (n > 0 ? (float) n * segStep + 1.0f * s : 0.0f);
            body.lineTo (band == 0 ? x - 1.0f * s : x - (barStep - barW) * 0.5f, top);
            body.lineTo (x + barW + (barStep - barW) * 0.5f, top);
        }
        body.lineTo (origin.x + rowWidth * s + 1.0f * s, origin.y);
        body.closeSubPath();
        g.setColour (t.cut.meterWindow.withMultipliedAlpha (fade));
        g.fillPath (body);

        std::array<juce::RectangleList<float>, 3> segments;
        juce::RectangleList<float> glows;
        for (int band = 0; band < M::numBands; ++band)
        {
            const int   n = counts[(size_t) band];
            const float x = origin.x + (float) band * barStep;
            if (n > 0)
                glows.addWithoutMerging ({ x - 1.0f * s, origin.y - (float) n * segStep - 1.0f * s, barW + 2.0f * s, (float) n * segStep + 1.0f * s });
            for (int k = 0; k < n; ++k)
            {
                const float up = (float) (k + 1) / (float) maxSegments;
                const size_t zone = up < M::amberFrom ? 0 : (up < M::redFrom ? 1 : 2);
                segments[zone].addWithoutMerging ({ x, origin.y - segH - (float) k * segStep, barW, segH });
            }
        }

        const std::array<juce::Colour, 3> on { t.meter.low, t.meter.mid, t.meter.high };
        g.setColour (on[0].withAlpha (0.12f * alpha));
        g.fillRectList (glows);
        for (size_t zone = 0; zone < 3; ++zone)
            if (! segments[zone].isEmpty())
            {
                g.setColour (on[zone].withMultipliedAlpha (alpha));
                g.fillRectList (segments[zone]);
            }
    }

    const std::atomic<float>* decay;
    const std::atomic<float>* preDelay;
    const std::atomic<float>* freeze;

    TailAnalyser analyser;
    juce::Image          background;
    juce::Point<int>     backgroundSize;
    const Zanders::Theme* backgroundTheme = nullptr;
    float                backgroundScale = 0.0f;
    bool  showingSound  = false;
    bool  showingFrozen = false;
    float shownWindow   = 0.0f;
    float uiScale       = 1.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaterfallDisplay)
};
