#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <cmath>
#include <tuple>

#include "ParamIDs.h"
#include "ReverbTheme.h"
#include "ReverbVisualModel.h"
#include "TailAnalyser.h"
#include "Zanders/ZandersDraw.h"

/**
    TankDisplay: the reverb as an open plate tank behind glass (Zanders Plugins
    Designs), 768 x 210 at 1x.

    A steel plate hangs on eight springs in a steel frame. The driver in its
    middle (green) lights with what goes in, the two pickups (blue) with what
    comes out, L with the left side and R with the right, and the plate rings with the reverb's own sound: it
    shakes, glows red from above and catches the light, as loud as the tail is.
    The 24 red LEDs in the strip over it are what it's ringing with, lowest band
    on the left (TailAnalyser). The damper is a perforated mat on a roll, hung
    between the frame's bars just past the plate's right end: it unrolls over
    the plate as DECAY comes down, with a little spring in it, and FREEZE rolls
    it right up. The lamps under it shine through its holes.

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

    /** The input, tail and each side's output peaks (linear), as the meters show them. */
    void setLevels (float inputPeak, float tailPeak, float outputLeftPeak, float outputRightPeak) noexcept
    {
        using M = ReverbVisualModel;
        input  = M::levelIntensity (ReverbSpaces::gainToDb (inputPeak));
        tail   = M::levelIntensity (ReverbSpaces::gainToDb (tailPeak));
        output = { M::levelIntensity (ReverbSpaces::gainToDb (outputLeftPeak)),
                   M::levelIntensity (ReverbSpaces::gainToDb (outputRightPeak)) };
    }

    /** The L and R pickups' lamps, 0..1 (for tests). */
    float getPickupLevel (int side) const noexcept { return ReverbVisualModel::ledLevel (output[(size_t) juce::jlimit (0, 1, side)]); }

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

        const bool live = isRinging() || input > 0.0f || output[0] > 0.0f || output[1] > 0.0f;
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
        const auto plate = rect (plateX, plateY, plateW, plateH) + shake * s;
        paintPlate (g, plate, ring, glow, t, s);
        paintDamper (g, plate, s, at);
        paintRoller (g, s, at);
    }

private:
    static constexpr float plateX = 104.0f;
    static constexpr float plateY = 50.0f;
    static constexpr float plateW = 560.0f;
    static constexpr float plateH = 110.0f;
    // The damper is a perforated mat on a roller blind's roll, hung between the
    // frame's top and bottom bars just past the plate's right end. Its pull bar
    // rests against the roll when the mat is all rolled up.
    static constexpr float rollerX    = 680.0f;   // the roll's centre line
    static constexpr float matTop     = 42.0f;
    static constexpr float matBottom  = 168.0f;
    static constexpr float capTop     = 36.0f;    // the roll's steel end caps, above and below the mat
    static constexpr float capBottom  = 174.0f;
    static constexpr float capRadius  = 12.0f;
    static constexpr float pullBarWidth = 6.0f;
    // Where the lamps are on the plate, from its top-left corner: the driver's in
    // the middle, the pickups' boxes 22 px wide.
    static constexpr float driverX = 280.0f;
    static constexpr float lampY   = 55.0f;
    static constexpr std::array<float, 2> pickupX { 129.0f, 409.0f };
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
        // The strip the LEDs sit in, under the top bar.
        {
            const auto strip = bar (22.0f, 21.0f, 724.0f, 10.0f);
            g.setColour (juce::Colour (0xff121315));
            g.fillRect (strip);
            g.setColour (juce::Colours::white.withAlpha (0.07f));
            g.fillRect (strip.withTop (strip.getBottom() - Zanders::Draw::hairline (s)));
        }

        steelBar (g, bar (14.0f, 14.0f, 740.0f, 8.0f), false, s);
        steelBar (g, bar (14.0f, 188.0f, 740.0f, 8.0f), false, s);
        steelBar (g, bar (14.0f, 14.0f, 8.0f, 182.0f), true, s);
        steelBar (g, bar (746.0f, 14.0f, 8.0f, 182.0f), true, s);

        // The roller's axle, held by the top and bottom bars.
        steelBar (g, bar (rollerX - 2.5f, 22.0f, 5.0f, capTop - 22.0f), true, s);
        steelBar (g, bar (rollerX - 2.5f, capBottom, 5.0f, 188.0f - capBottom), true, s);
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
            const auto centre = at (driverX, lampY);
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

        // The two pickups, each with its own side's lamp.
        const auto font = Reverb::Fonts::sans (10.0f * s, true, 0.1f);
        for (const auto& [x, name, level] : { std::tuple (pickupX[0], "L", output[0]), std::tuple (pickupX[1], "R", output[1]) })
        {
            const auto box = juce::Rectangle (at (x, 48.0f), at (x + 22.0f, 62.0f));
            juce::Path shape;
            shape.addRoundedRectangle (box, 2.0f * s);
            juce::DropShadow (juce::Colours::black.withAlpha (0.6f), juce::roundToInt (3.0f * s), { 0, juce::roundToInt (2.0f * s) })
                .drawForPath (g, shape);
            g.setGradientFill (juce::ColourGradient::vertical (t.key.top, box.getY(), t.key.bottom, box.getBottom()));
            g.fillPath (shape);
            paintDot (g, box.getCentre(), 6.0f * s, Reverb::Palette::output(), ReverbVisualModel::ledLevel (level), s);

            g.setFont (font);
            const auto label = juce::Rectangle (at (x + 1.0f, 66.0f), at (x + 21.0f, 78.0f));
            g.setColour (juce::Colours::white.withAlpha (0.55f));
            g.drawText (name, label.translated (0.0f, s), juce::Justification::centredTop, false);
            g.setColour (juce::Colour (0xff26292e));
            g.drawText (name, label, juce::Justification::centredTop, false);
        }
    }

    /** Where the damper's pull bar is (its left edge), at 1x. All rolled up, it
        rests against the roll, just off the plate. */
    float pullBarX() const noexcept
    {
        return plateX + plateW - plateW * juce::jmax (0.0f, cover);
    }

    /** The mat, from its pull bar to the roll: perforated, so the plate and its
        lamps show dimly through it. */
    template <typename At>
    void paintDamper (juce::Graphics& g, juce::Rectangle<float> plate, float s, At at)
    {
        const auto r = juce::Rectangle (at (pullBarX(), matTop), at (rollerX, matBottom));
        if (r.getWidth() <= 0.0f)
            return;

        // Its shadow on the plate, from above like the plate's own.
        {
            juce::Path shape;
            shape.addRectangle (r);
            juce::DropShadow (juce::Colours::black.withAlpha (0.75f), juce::roundToInt (12.0f * s), { 0, juce::roundToInt (5.0f * s) })
                .drawForPath (g, shape);
        }

        // The lamps under it still shine, and only the holes let their light out.
        {
            juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (r.toNearestInt());
            const auto onPlate = [plate, s] (float x, float y) { return plate.getTopLeft() + juce::Point (x, y) * s; };
            for (const auto& [centre, colour, level] : { std::tuple (onPlate (driverX, lampY), Reverb::Palette::input(), input),
                                                         std::tuple (onPlate (pickupX[0] + 11.0f, lampY), Reverb::Palette::output(), output[0]),
                                                         std::tuple (onPlate (pickupX[1] + 11.0f, lampY), Reverb::Palette::output(), output[1]) })
            {
                const float lit = ReverbVisualModel::ledLevel (level);
                if (lit <= 0.001f || centre.x < r.getX())
                    continue;
                g.setGradientFill (juce::ColourGradient (colour.withAlpha (lit), centre, colour.withAlpha (0.0f), centre.translated (16.0f * s, 0.0f), true));
                g.fillEllipse (juce::Rectangle (32.0f * s, 32.0f * s).withCentre (centre));
            }
        }

        // Perforated right through, so the plate shows dimly in the holes, and the
        // holes move with the mat: a tile with a hole in it, every 6 px from the
        // pull bar, laid out at the screen's own pixels so the holes stay crisp.
        const float pixels = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
        const int   cell   = juce::jmax (3, juce::roundToInt (6.0f * s * pixels));
        if (perforation.getWidth() != cell)
        {
            perforation = juce::Image (juce::Image::ARGB, cell, cell, true);
            const float c      = 0.5f * (float) cell;
            const float radius = 1.45f * s * pixels;
            const float drop   = 0.7f * s * pixels;   // the hole's lower lip catches the light
            const auto  sheet  = juce::Colour (0xff3a3c41);
            for (int y = 0; y < cell; ++y)
                for (int x = 0; x < cell; ++x)
                {
                    const float px = (float) x + 0.5f - c, py = (float) y + 0.5f - c;
                    const float hole = juce::jlimit (0.0f, 1.0f, radius - std::hypot (px, py) + 0.5f);
                    const float lip  = juce::jlimit (0.0f, 1.0f, radius - std::hypot (px, py - drop) + 0.5f);
                    perforation.setPixelAt (x, y, sheet.interpolatedWith (juce::Colour (0xff7a7d83), 0.6f * lip)
                                                       .withAlpha (1.0f - hole));
                }
        }
        g.setFillType (juce::FillType (perforation, juce::AffineTransform::scale (1.0f / pixels)
                                                        .translated (r.getX() + pullBarWidth * s, r.getY() + 2.0f * s)));
        g.fillRect (r);

        // Shaded from above, like everything else in the tank.
        g.setGradientFill (juce::ColourGradient::vertical (juce::Colours::white.withAlpha (0.06f), r.getY(),
                                                           juce::Colours::black.withAlpha (0.22f), r.getBottom()));
        g.fillRect (r);

        // Its top and bottom hems.
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRect (r.withHeight (1.5f * s));
        g.fillRect (r.withTop (r.getBottom() - 1.5f * s));

        // The pull bar, a little taller than the mat.
        steelBar (g, juce::Rectangle (at (pullBarX(), matTop - 2.0f), at (pullBarX() + pullBarWidth, matBottom + 2.0f)), true, s);

        if (r.getWidth() > 80.0f * s)
        {
            g.setFont (Reverb::Fonts::sans (10.0f * s, true, 0.2f));
            g.setColour (Zanders::theme().key.legend);
            g.drawText ("DAMPER", juce::Rectangle (r.getX() + 14.0f * s, r.getY() + 6.0f * s, 80.0f * s, 14.0f * s),
                        juce::Justification::centredLeft, false);
        }
    }

    /** The roll the mat winds onto, fatter the more of the mat is on it, with its
        steel end caps. */
    template <typename At>
    void paintRoller (juce::Graphics& g, float s, At at)
    {
        const float wound  = 1.0f - juce::jlimit (0.0f, 1.0f, cover / ReverbVisualModel::maxCover);
        const float radius = 6.0f + 4.5f * wound;
        const auto roll = juce::Rectangle (at (rollerX - radius, matTop - 1.0f), at (rollerX + radius, matBottom + 1.0f));

        {
            juce::Path shape;
            shape.addRectangle (roll);
            juce::DropShadow (juce::Colours::black.withAlpha (0.6f), juce::roundToInt (8.0f * s), { 0, juce::roundToInt (4.0f * s) })
                .drawForPath (g, shape);
        }

        // The wound mat, round: lit from the left like the frame's uprights.
        juce::ColourGradient wrap (juce::Colour (0xff1e2023), roll.getX(), 0.0f, juce::Colour (0xff141517), roll.getRight(), 0.0f, false);
        wrap.addColour (0.3, juce::Colour (0xff55585e));
        wrap.addColour (0.55, juce::Colour (0xff34363b));
        g.setGradientFill (wrap);
        g.fillRect (roll);

        // The steel end caps.
        for (const float top : { capTop, matBottom })
        {
            const auto cap = juce::Rectangle (at (rollerX - capRadius, top), at (rollerX + capRadius, top + 6.0f));
            const auto& t = Zanders::theme();
            juce::ColourGradient steel (t.knob.capHi, cap.getX(), 0.0f, t.knob.capRim, cap.getRight(), 0.0f, false);
            steel.addColour (0.35, t.knob.capLo);
            g.setColour (juce::Colours::black.withAlpha (0.45f));
            g.fillRoundedRectangle (cap.translated (0.0f, 2.0f * s), 1.5f * s);
            g.setGradientFill (steel);
            g.fillRoundedRectangle (cap, 1.5f * s);
        }
    }

    juce::NormalisableRange<float> decayRange;
    const std::atomic<float>* decay;
    const std::atomic<float>* freeze;
    TailAnalyser analyser;

    Layer back;
    Layer frame;
    juce::Image perforation;   // one cell of the mat, with its hole, at the screen's pixels

    float input = 0.0f;   // LED intensities, 0..1
    float tail = 0.0f;
    std::array<float, 2> output {};   // left, right
    float cover = 0.0f;
    float coverSpeed = 0.0f;
    float shownCover = -1.0f;
    double clock = 0.0;
    bool   showingLive = false;
    float  uiScale = 1.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TankDisplay)
};
