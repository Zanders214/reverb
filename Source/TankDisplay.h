#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <cmath>

#include "ParamIDs.h"
#include "ReverbTheme.h"
#include "ReverbVisualModel.h"
#include "TailAnalyser.h"
#include "Zanders/ZandersDraw.h"

/**
    TankDisplay: the reverb as an open plate tank behind glass (Zanders Plugins
    Designs), 768 x 210 at 1x.

    A steel plate hangs on eight springs in a steel frame. The driver in its
    middle (green) lights with what goes in, the two pickups (blue, L and R)
    with what comes out, and the plate rings with the reverb's own sound: it
    shakes, glows red from above and catches the light, as loud as the tail is.
    The 24 red LEDs over it are what it's ringing with, lowest band on the left
    (TailAnalyser). The damper slides over the plate from the right as DECAY
    comes down, with a little spring in it; FREEZE pulls it right off.

    Silent and still, nothing repaints. The editor calls setLevels() and tick()
    from its timer.
*/
class TankDisplay : public juce::Component
{
public:
    static constexpr float designWidth  = 768.0f;
    static constexpr float designHeight = 210.0f;

    TankDisplay (const juce::AudioProcessorValueTreeState& state, const TailScope& scope)
        : decayRange (state.getParameterRange (ParamID::decay)),
          decay      (state.getRawParameterValue (ParamID::decay)),
          freeze     (state.getRawParameterValue (ParamID::freeze)),
          analyser   (scope)
    {
        setInterceptsMouseClicks (false, false);
        setTitle ("Reverb tank");
        setDescription ("A steel plate on springs that rings with the reverb's sound; the damper over it shortens the tail.");
        cover = targetCover();
    }

    void setUiScale (float s) noexcept { uiScale = juce::jmax (0.1f, s); }
    void setSampleRate (double rate)   { analyser.setSampleRate (rate); }

    /** The input, tail and output peaks (linear), as the meters show them. */
    void setLevels (float inputPeak, float tailPeak, float outputPeak) noexcept
    {
        using M = ReverbVisualModel;
        input  = M::levelIntensity (ReverbSpaces::gainToDb (inputPeak));
        tail   = M::levelIntensity (ReverbSpaces::gainToDb (tailPeak));
        output = M::levelIntensity (ReverbSpaces::gainToDb (outputPeak));
    }

    /** Takes in the latest audio, moves the damper on and repaints if anything
        shows. `nowSeconds` is the clock. */
    void tick (double nowSeconds)
    {
        const auto seconds = (float) juce::jlimit (0.0, 0.1, nowSeconds - clock);
        clock = nowSeconds;
        analyser.update (nowSeconds);

        // The damper springs to where DECAY puts it, overshooting a little.
        const float target = targetCover();
        coverSpeed += (target - cover) * stiffness * seconds;
        coverSpeed *= std::exp (-damping * seconds);
        cover += coverSpeed * seconds;
        const bool settled = std::abs (target - cover) < 1.0e-4f && std::abs (coverSpeed) < 1.0e-3f;
        if (settled)
        {
            cover = target;
            coverSpeed = 0.0f;
        }

        const bool live = isRinging() || input > 0.0f || output > 0.0f;
        if (live || showingLive || ! settled || ! juce::exactlyEqual (cover, shownCover))
            repaint();
        showingLive = live;
        shownCover  = cover;
    }

    /** Whether the plate is ringing: any of its LEDs lit, or the tail heard. */
    bool isRinging() const noexcept { return analyser.isRinging() || tail > 0.0f; }

    /** How much of the plate the damper covers now, 0..1 (for tests). */
    float getCover() const noexcept { return cover; }

    void paint (juce::Graphics& g) override
    {
        using M = ReverbVisualModel;
        const auto& t = Zanders::theme();
        const float s = uiScale;
        const auto  origin = getLocalBounds().toFloat().getTopLeft();
        const auto  at   = [origin, s] (float x, float y) { return origin + juce::Point (x, y) * s; };
        const auto  rect = [at, s] (float x, float y, float w, float h) { return juce::Rectangle (at (x, y), at (x, y) + juce::Point (w, h) * s); };

        const float ring = M::ledLevel (tail);
        const float glow = 0.12f + 0.88f * ring;

        back.draw (g, *this, t, s, [this] (juce::Graphics& ig, const Zanders::Theme& th, float sc) { paintBack (ig, th, sc); });

        // The red glow from above.
        {
            juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (rect (0.0f, 0.0f, designWidth, 120.0f).toNearestInt());
            const auto top = at (designWidth * 0.5f, 0.0f);
            g.addTransform (juce::AffineTransform::scale (1.0f, 0.36f, top.x, top.y));
            g.setGradientFill (juce::ColourGradient (Reverb::Palette::tail().withAlpha (0.32f * glow), top,
                                                     Reverb::Palette::tail().withAlpha (0.0f), top.translated (designWidth * 0.62f * s, 0.0f), true));
            g.fillEllipse (juce::Rectangle (designWidth * 1.3f * s, designWidth * 1.3f * s).withCentre (top));
        }

        frame.draw (g, *this, t, s, [this] (juce::Graphics& ig, const Zanders::Theme& th, float sc) { paintFrame (ig, th, sc); });

        // The LEDs over the plate: what it's ringing with, lowest band on the left.
        const auto& bands = analyser.getLive();
        for (int k = 0; k < M::numBands; ++k)
        {
            const float x = 42.0f + (726.0f - 42.0f) * (float) k / (float) (M::numBands - 1);
            paintDot (g, at (x, 26.0f), 4.0f * s, Reverb::Palette::tail(), M::ledLevel (M::bandLevel (bands[(size_t) k])), s);
        }

        // The plate swings with the tail.
        const float swing = M::plateSwing (tail);
        const auto  phase = juce::MathConstants<double>::twoPi * clock;
        const juce::Point shake ((float) std::sin (phase * 7.7) * swing, (float) std::cos (phase * 5.3) * swing * 0.8f);

        paintSprings (g, shake, s, at);
        paintPlate (g, rect (plateX, plateY, plateW, plateH) + shake * s, ring, glow, t, s);
        paintDamper (g, s, at);

        // The rod the damper slides on, out to the frame.
        steelBar (g, rect (702.0f, 101.0f, 44.0f, 8.0f), false, s);
    }

private:
    static constexpr float plateX = 104.0f;
    static constexpr float plateY = 50.0f;
    static constexpr float plateW = 560.0f;
    static constexpr float plateH = 110.0f;
    static constexpr float stiffness = 260.0f;   // the damper's spring...
    static constexpr float damping   = 18.0f;    // ...and how quickly it settles

    float targetCover() const
    {
        if (freeze->load() >= 0.5f)
            return 0.0f;
        return ReverbVisualModel::damperCover (decayRange.convertTo0to1 (decayRange.snapToLegalValue (decay->load())));
    }

    // A layer drawn once into an image for each size, theme and pixel scale.
    struct Layer
    {
        template <typename Paint>
        void draw (const juce::Graphics& g, const juce::Component& c, const Zanders::Theme& t, float s, Paint&& paint)
        {
            const float pixels = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
            if (image.isNull() || image.getWidth() != (int) std::ceil ((float) c.getWidth() * pixels)
                || image.getHeight() != (int) std::ceil ((float) c.getHeight() * pixels) || theme != &t || ! juce::exactlyEqual (scale, s))
            {
                image = juce::Image (juce::Image::ARGB, (int) std::ceil ((float) c.getWidth() * pixels),
                                     (int) std::ceil ((float) c.getHeight() * pixels), true);
                juce::Graphics ig (image);
                ig.addTransform (juce::AffineTransform::scale (pixels));
                paint (ig, t, s);
                theme = &t;
                scale = s;
            }
            g.drawImageTransformed (image, juce::AffineTransform::scale (1.0f / pixels));
        }

        juce::Image image;
        const Zanders::Theme* theme = nullptr;
        float scale = 0.0f;
    };

    /** The window: black glass, cut into the plate. */
    void paintBack (juce::Graphics& g, const Zanders::Theme& t, float s) const
    {
        const auto r = juce::Rectangle (designWidth * s, designHeight * s);
        Zanders::Draw::recess (g, r, 4.0f * s, juce::Colour (0xff0c0d0e), t, s, Zanders::Draw::CutStyle::meter);
        juce::ColourGradient fill = juce::ColourGradient::vertical (juce::Colour (0xff0c0d0e), r.getY(), juce::Colour (0xff0c0d0e), r.getBottom());
        fill.addColour (0.6, juce::Colour (0xff1b1c1f));
        juce::Graphics::ScopedSaveState state (g);
        juce::Path clip;
        clip.addRoundedRectangle (r.reduced (Zanders::Draw::hairline (s)), 4.0f * s);
        g.reduceClipRegion (clip);
        g.setGradientFill (fill);
        g.fillRect (r);
        g.setGradientFill (juce::ColourGradient::vertical (juce::Colours::black.withAlpha (0.6f), 0.0f, juce::Colours::transparentBlack, 6.0f * s));
        g.fillRect (r.withHeight (6.0f * s));
    }

    /** The steel frame the springs hang from. */
    void paintFrame (juce::Graphics& g, const Zanders::Theme&, float s) const
    {
        const auto bar = [s] (float x, float y, float w, float h) { return juce::Rectangle (x * s, y * s, w * s, h * s); };
        steelBar (g, bar (14.0f, 14.0f, 740.0f, 8.0f), false, s);
        steelBar (g, bar (14.0f, 188.0f, 740.0f, 8.0f), false, s);
        steelBar (g, bar (14.0f, 14.0f, 8.0f, 182.0f), true, s);
        steelBar (g, bar (746.0f, 14.0f, 8.0f, 182.0f), true, s);
    }

    /** A round steel bar, lit from above (or the left, `upright`). */
    static void steelBar (juce::Graphics& g, juce::Rectangle<float> r, bool upright, float s)
    {
        const auto& t = Zanders::theme();
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillRect (r.translated (upright ? 2.0f * s : 0.0f, upright ? 0.0f : 2.0f * s));
        juce::ColourGradient steel (t.knob.capHi, r.getX(), r.getY(),
                                    t.knob.capRim, upright ? r.getRight() : r.getX(), upright ? r.getY() : r.getBottom(), false);
        steel.addColour (0.55, t.knob.capLo);
        g.setGradientFill (steel);
        g.fillRect (r);
    }

    /** A bare LED dot (no socket): dark red off, glowing as `level` rises. */
    static void paintDot (juce::Graphics& g, juce::Point<float> centre, float diameter, juce::Colour colour, float level, float s)
    {
        const auto lens = juce::Rectangle (diameter, diameter).withCentre (centre);
        g.setColour (colour.darker (2.2f).withAlpha (0.9f));
        g.fillEllipse (lens);
        if (level <= 0.001f)
            return;
        g.setGradientFill (juce::ColourGradient (colour.withAlpha (0.55f * level), centre,
                                                 colour.withAlpha (0.0f), centre.translated (diameter * 2.2f, 0.0f), true));
        g.fillEllipse (lens.expanded (diameter * 1.7f));
        g.setColour (colour.withAlpha (level));
        g.fillEllipse (lens);
        g.setColour (juce::Colours::white.withAlpha (0.5f * level));
        g.fillEllipse (lens.reduced (diameter * 0.3f).translated (-diameter * 0.1f, -diameter * 0.1f));
        juce::ignoreUnused (s);
    }

    template <typename At>
    void paintSprings (juce::Graphics& g, juce::Point<float> shake, float s, At at) const
    {
        // From the plate's corners to the frame's, and up and down from two points
        // along each long edge.
        constexpr std::array<std::array<float, 4>, 8> springs
        {{
            { 104.0f, 50.0f, 22.0f, 22.0f }, { 664.0f, 50.0f, 746.0f, 22.0f },
            { 104.0f, 160.0f, 22.0f, 188.0f }, { 664.0f, 160.0f, 746.0f, 188.0f },
            { 244.0f, 50.0f, 244.0f, 22.0f }, { 524.0f, 50.0f, 524.0f, 22.0f },
            { 244.0f, 160.0f, 244.0f, 188.0f }, { 524.0f, 160.0f, 524.0f, 188.0f },
        }};

        juce::Path path;
        for (const auto& sp : springs)
        {
            const auto from = at (sp[0], sp[1]) + shake * s;
            const auto to   = at (sp[2], sp[3]);
            const auto d    = to - from;
            const float len = d.getDistanceFromOrigin();
            if (len <= 0.0f)
                continue;
            const juce::Point across (-d.y / len, d.x / len);
            constexpr int coils = 9;
            path.startNewSubPath (from);
            for (int i = 1; i < coils; ++i)
                path.lineTo (from + d * ((float) i / (float) coils) + across * ((i % 2 ? 3.5f : -3.5f) * s));
            path.lineTo (to);
        }
        g.setColour (juce::Colour (0xff0b0c0d));
        g.strokePath (path, juce::PathStrokeType (3.0f * s, juce::PathStrokeType::curved), juce::AffineTransform::translation (0.0f, 1.5f * s));
        g.setColour (juce::Colour (0xffc6cacf));
        g.strokePath (path, juce::PathStrokeType (1.5f * s, juce::PathStrokeType::curved));
    }

    void paintPlate (juce::Graphics& g, juce::Rectangle<float> r, float ring, float glow, const Zanders::Theme& t, float s) const
    {
        const auto at = [r, s] (float x, float y) { return r.getTopLeft() + juce::Point (x, y) * s; };

        {
            juce::Path shape;
            shape.addRectangle (r);
            juce::DropShadow (juce::Colours::black.withAlpha (0.7f), juce::roundToInt (14.0f * s), { 0, juce::roundToInt (6.0f * s) })
                .drawForPath (g, shape);
        }

        // Rolled steel, lit across at a slant.
        juce::ColourGradient steel (juce::Colour (0xff8f9399), r.getX(), r.getY(),
                                    juce::Colour (0xff8f9399), r.getRight(), r.getY() + r.getWidth() * 0.18f, false);
        steel.addColour (0.22, juce::Colour (0xffe9ebee));
        steel.addColour (0.48, juce::Colour (0xffb4b8be));
        steel.addColour (0.70, juce::Colour (0xffdcdfe3));
        g.setGradientFill (steel);
        g.fillRect (r);

        {
            juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (r.toNearestInt());

            // Brushing, as on the faceplate.
            const float line = juce::jmax (1.0f, std::round (s));
            const auto stripes = (int) std::ceil (r.getHeight() / (2.0f * line));
            for (int i = 0; i < stripes; ++i)
            {
                const float y = r.getY() + (float) i * 2.0f * line;
                g.setColour (juce::Colours::white.withAlpha (0.08f));
                g.fillRect (r.getX(), y, r.getWidth(), line);
                g.setColour (juce::Colours::black.withAlpha (0.05f));
                g.fillRect (r.getX(), y + line, r.getWidth(), line);
            }

            // The red light from above, on its top half.
            g.setGradientFill (juce::ColourGradient::vertical (Reverb::Palette::tail().withAlpha (0.28f * glow), r.getY(),
                                                               Reverb::Palette::tail().withAlpha (0.0f), r.getY() + 60.0f * s));
            g.fillRect (r.withHeight (60.0f * s));

            // A sheen runs across it while it rings, quicker for a shorter tail.
            if (ring > 0.0f)
            {
                const float period = juce::jlimit (1.2f, 8.0f, 1.2f * decay->load());
                const float x = r.getX() + ((float) std::fmod (clock / period, 1.0) * 800.0f - 120.0f) * s;
                juce::Path band;
                band.addQuadrilateral (x + 20.0f * s, r.getY() - 20.0f * s, x + 110.0f * s, r.getY() - 20.0f * s,
                                       x + 70.0f * s, r.getBottom() + 20.0f * s, x - 20.0f * s, r.getBottom() + 20.0f * s);
                juce::ColourGradient sheen (juce::Colours::white.withAlpha (0.0f), x, r.getY(),
                                            juce::Colours::white.withAlpha (0.0f), x + 90.0f * s, r.getY(), false);
                sheen.addColour (0.5, juce::Colours::white.withAlpha (0.6f * ring));
                g.setGradientFill (sheen);
                g.fillPath (band);
            }
        }

        g.setColour (t.knob.capRim);
        g.drawRect (r, Zanders::Draw::hairline (s));

        // The driver, in the middle: a speaker grille with the input's lamp.
        {
            const auto centre = at (280.0f, 55.0f);
            const float radius = 15.0f * s;
            const auto disc = juce::Rectangle (radius * 2.0f, radius * 2.0f).withCentre (centre);
            juce::Path outline;
            juce::Path grille;
            outline.addEllipse (disc);
            for (int k = 0; k < 60; ++k)
                grille.addPieSegment (disc, juce::MathConstants<float>::twoPi * (float) k / 60.0f,
                                      juce::MathConstants<float>::twoPi * ((float) k + 0.5f) / 60.0f, 0.0f);
            juce::DropShadow (juce::Colours::black.withAlpha (0.6f), juce::roundToInt (4.0f * s), { 0, juce::roundToInt (2.0f * s) })
                .drawForPath (g, outline);
            g.setColour (juce::Colour (0xff101113));
            g.fillPath (outline);
            g.setColour (juce::Colour (0xff2a2c30));
            g.fillPath (grille);
            g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.14f), centre.translated (0.0f, -radius * 0.36f),
                                                     juce::Colours::black.withAlpha (0.35f), centre.translated (radius, 0.0f), true));
            g.fillPath (outline);
            paintDot (g, centre, 8.0f * s, Reverb::Palette::input(), ReverbVisualModel::ledLevel (input), s);
        }

        // The two pickups, L and R, with the output's lamps.
        const auto font = Reverb::Fonts::sans (10.0f * s, true, 0.1f);
        for (const auto& [x, name] : { std::pair (129.0f, "L"), std::pair (409.0f, "R") })
        {
            const auto box = juce::Rectangle (at (x, 48.0f), at (x + 22.0f, 62.0f));
            juce::Path shape;
            shape.addRoundedRectangle (box, 2.0f * s);
            juce::DropShadow (juce::Colours::black.withAlpha (0.6f), juce::roundToInt (3.0f * s), { 0, juce::roundToInt (2.0f * s) })
                .drawForPath (g, shape);
            g.setGradientFill (juce::ColourGradient::vertical (t.key.top, box.getY(), t.key.bottom, box.getBottom()));
            g.fillPath (shape);
            paintDot (g, box.getCentre(), 6.0f * s, Reverb::Palette::output(), ReverbVisualModel::ledLevel (output), s);

            g.setFont (font);
            const auto label = juce::Rectangle (at (x + 1.0f, 66.0f), at (x + 21.0f, 78.0f));
            g.setColour (juce::Colours::white.withAlpha (0.55f));
            g.drawText (name, label.translated (0.0f, s), juce::Justification::centredTop, false);
            g.setColour (juce::Colour (0xff26292e));
            g.drawText (name, label, juce::Justification::centredTop, false);
        }
    }

    template <typename At>
    void paintDamper (juce::Graphics& g, float s, At at)
    {
        const float covered = plateW * juce::jmax (0.0f, cover);
        const auto  r = juce::Rectangle (at (plateX + plateW - covered, 42.0f), at (plateX + plateW + 40.0f, 168.0f));

        juce::Path shape;
        shape.addRectangle (r);
        juce::DropShadow (juce::Colours::black.withAlpha (0.6f), juce::roundToInt (12.0f * s), { juce::roundToInt (-6.0f * s), juce::roundToInt (4.0f * s) })
            .drawForPath (g, shape);

        g.setGradientFill (juce::ColourGradient::vertical (juce::Colour (0xff3d3f44), r.getY(), juce::Colour (0xff2a2c30), r.getBottom()));
        g.fillRect (r);

        // Perforated: a dot every 6 px, from a tile.
        if (perforation.isNull() || ! juce::exactlyEqual (perforationScale, s))
        {
            const int cell = juce::jmax (2, juce::roundToInt (6.0f * s));
            perforation = juce::Image (juce::Image::ARGB, cell, cell, true);
            juce::Graphics tg (perforation);
            tg.setColour (juce::Colour (0xff0b0c0d));
            tg.fillEllipse (juce::Rectangle (2.9f * s, 2.9f * s).withCentre ({ 0.5f * (float) cell, 0.5f * (float) cell }));
            perforationScale = s;
        }
        g.setTiledImageFill (perforation, juce::roundToInt (r.getX()), juce::roundToInt (r.getY()), 0.96f);
        g.fillRect (r);

        steelBar (g, r.withWidth (6.0f * s), true, s);

        if (r.getWidth() > 80.0f * s)
        {
            g.setFont (Reverb::Fonts::sans (10.0f * s, true, 0.2f));
            g.setColour (Zanders::theme().key.legend);
            g.drawText ("DAMPER", juce::Rectangle (r.getX() + 14.0f * s, r.getY() + 6.0f * s, 80.0f * s, 14.0f * s),
                        juce::Justification::centredLeft, false);
        }
    }

    juce::NormalisableRange<float> decayRange;
    const std::atomic<float>* decay;
    const std::atomic<float>* freeze;
    TailAnalyser analyser;

    Layer back;
    Layer frame;
    juce::Image perforation;
    float perforationScale = 0.0f;

    float input = 0.0f;   // LED intensities, 0..1
    float tail = 0.0f;
    float output = 0.0f;
    float cover = 0.0f;
    float coverSpeed = 0.0f;
    float shownCover = -1.0f;
    double clock = 0.0;
    bool   showingLive = false;
    float  uiScale = 1.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TankDisplay)
};
