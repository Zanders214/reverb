/*
    ReverbVisualModel unit tests.

    The editor's numbers, framework-free: the DECAY meter's window, its
    envelope (pinned to DECAY's definition, 60 dB, and to PRE-DELAY), which
    columns light, the axis labels, and the LED and meter ballistics.
*/

#include "ReverbVisualModel.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace
{
int failures = 0;

void check (bool condition, const std::string& message)
{
    std::printf ("  [%s] %s\n", condition ? "PASS" : "FAIL", message.c_str());
    if (! condition)
        ++failures;
}

bool approx (float a, float b, float tolerance) { return std::abs (a - b) <= tolerance; }

using M = ReverbVisualModel;

void testWindow()
{
    std::printf ("Window:\n");
    check (approx (M::windowSeconds (0.02f, 2.0f), 4.0f, 1.0e-6f), "20 ms + 2 s fits a 4 s window");
    check (approx (M::windowSeconds (0.0f, 2.0f), 2.0f, 1.0e-6f), "exactly 2 s fits a 2 s window");
    check (approx (M::windowSeconds (0.0f, 0.2f), 0.4f, 1.0e-6f), "the shortest window is 0.4 s");
    check (approx (M::windowSeconds (0.25f, 20.0f), 24.0f, 1.0e-6f), "the longest tail fits 24 s");
    check (approx (M::windowSeconds (5.0f, 50.0f), 24.0f, 1.0e-6f), "and nothing goes past it");

    bool covers = true, rising = true;
    float previous = 0.0f;
    for (float decay = 0.2f; decay <= 20.0f; decay *= 1.1f)
    {
        const float w = M::windowSeconds (0.1f, decay);
        covers = covers && w >= 0.1f + decay - 1.0e-4f;
        rising = rising && w >= previous;
        previous = w;
    }
    check (covers, "the window always holds PRE-DELAY and DECAY");
    check (rising, "and never shrinks as DECAY grows");

    check (approx (M::columnSeconds (0, 3.0f), 0.05f, 1.0e-6f) && approx (M::columnSeconds (29, 3.0f), 2.95f, 1.0e-5f),
           "columns stand for the centres of 30 equal slices");
    check (approx (M::columnSeconds (-5, 3.0f), M::columnSeconds (0, 3.0f), 0.0f)
             && approx (M::columnSeconds (99, 3.0f), M::columnSeconds (29, 3.0f), 0.0f),
           "an index out of range is clamped");
}

void testEnvelope()
{
    std::printf ("Envelope:\n");
    check (std::isinf (M::envelopeDb (0.01f, 0.02f, 2.0f, false)), "silent until PRE-DELAY has passed");
    check (approx (M::envelopeDb (0.02f, 0.02f, 2.0f, false), 0.0f, 1.0e-6f), "full level the moment it starts");
    check (approx (M::envelopeDb (1.02f, 0.02f, 2.0f, false), -30.0f, 1.0e-4f), "30 dB down half a DECAY later");
    check (approx (M::envelopeDb (2.02f, 0.02f, 2.0f, false), -60.0f, 1.0e-4f), "60 dB down a whole DECAY later (RT60)");
    check (approx (M::envelopeDb (5.0f, 0.0f, 2.0f, true), 0.0f, 0.0f), "FROZEN it never falls");

    // Heights: a falling staircase after the pre-delay's flat floor.
    const float pre = 0.5f, decay = 1.5f;   // a 2 s window: columns of 1/15 s
    bool floorFirst = true, falling = true;
    float previous = 2.0f;
    for (int i = 0; i < M::numColumns; ++i)
    {
        const float h = M::columnHeight (i, pre, decay, false);
        if (M::columnSeconds (i, 2.0f) < pre)
            floorFirst = floorFirst && approx (h, 0.06f, 1.0e-6f);
        else
        {
            falling = falling && h <= previous + 1.0e-6f && h >= 0.06f;
            previous = h;
        }
    }
    check (floorFirst, "the pre-delay's columns sit at the floor");
    check (falling, "then the columns fall, never below the floor");
    check (approx (M::columnHeight (8, 0.5f, 1.5f, false), 0.06f + 0.94f * (1.0f + M::envelopeDb (M::columnSeconds (8, 2.0f), 0.5f, 1.5f, false) / 60.0f), 1.0e-5f),
           "each column's height is its level on the -60..0 dB scale");

    bool level = true;
    for (int i = 0; i < M::numColumns; ++i)
        level = level && approx (M::columnHeight (i, 0.0f, 2.0f, true), 1.0f, 1.0e-6f);
    check (level, "FROZEN with no pre-delay, every column is full height");
}

void testLighting()
{
    std::printf ("Lighting:\n");
    // No pre-delay, 2 s DECAY in a 2 s window: column i sits at -60 (i + 0.5) / 30 dB.
    int litLoud = 0, litQuiet = 0, litNone = 0;
    bool fromTheRight = true;
    bool seenLit = false;
    for (int i = 0; i < M::numColumns; ++i)
    {
        const bool loud = M::columnLit (i, -3.0f, 0.0f, 2.0f, false);
        litLoud  += loud ? 1 : 0;
        litQuiet += M::columnLit (i, -40.0f, 0.0f, 2.0f, false) ? 1 : 0;
        litNone  += M::columnLit (i, -80.0f, 0.0f, 2.0f, false) ? 1 : 0;
        if (seenLit && ! loud)
            fromTheRight = false;
        seenLit = seenLit || loud;
    }
    check (litLoud > litQuiet && litQuiet > 0, "a loud tail lights more of the decay than a quiet one");
    check (litLoud == 29, "a tail at -3 dB lights all but the first column (-1 dB)");
    check (litQuiet == 10, "a tail at -40 dB lights the last third");
    check (fromTheRight, "the lit part runs from the right");
    check (litNone == 0, "silence lights nothing");

    bool preDark = true;
    for (int i = 0; i < M::numColumns; ++i)
        if (M::columnSeconds (i, 2.0f) < 0.5f)
            preDark = preDark && ! M::columnLit (i, 0.0f, 0.5f, 1.5f, false);
    check (preDark, "the pre-delay's columns never light");
}

void testAxis()
{
    std::printf ("Axis:\n");
    check (M::axisLabel (0, 4.0f) == "0" && M::axisLabel (2, 4.0f) == "2" && M::axisLabel (4, 4.0f) == "4 s",
           "a 4 s window reads 0 .. 4 s");
    check (M::axisLabel (1, 6.0f) == "1.5" && M::axisLabel (1, 0.4f) == "0.1", "quarters show one decimal when they need it");
    bool round = true;
    for (const float w : M::windows)
        for (int k = 0; k <= 4; ++k)
        {
            const float t = w * (float) k / 4.0f;
            round = round && approx (t * 10.0f, std::round (t * 10.0f), 1.0e-3f);
        }
    check (round, "every window's quarters are round to a tenth of a second");
}

void testLeds()
{
    std::printf ("LEDs and ballistics:\n");
    check (approx (M::levelIntensity (0.0f), 1.0f, 0.0f) && approx (M::levelIntensity (-48.0f), 0.0f, 0.0f)
             && approx (M::levelIntensity (-24.0f), 0.5f, 1.0e-6f),
           "level intensity runs from -48 dBFS to 0 dBFS");
    check (approx (M::ledLevel (0.0f), 0.0f, 0.0f) && approx (M::ledLevel (0.25f), 0.6f, 1.0e-6f) && approx (M::ledLevel (1.0f), 1.0f, 0.0f),
           "an LED is off at zero, then 0.2 + 1.6 x, capped at 1");
    check (approx (M::fall (0.1f, 0.5f, 0.033f), 0.5f, 0.0f), "a louder peak shows at once");
    check (approx (ReverbSpaces::gainToDb (M::fall (1.0f, 0.0f, 0.5f)), -10.0f, 1.0e-3f), "then falls at 20 dB a second");
    check (approx (M::fall (1.2e-5f, 0.0f, 0.1f), 0.0f, 0.0f), "and goes dark rather than creeping on forever");
}
} // namespace

int main()
{
    std::printf ("ReverbVisualModel tests\n=======================\n");

    testWindow();
    testEnvelope();
    testLighting();
    testAxis();
    testLeds();

    std::printf ("\n%s\n", failures == 0 ? "ALL TESTS PASSED" : "SOME TESTS FAILED");
    return failures == 0 ? 0 : 1;
}
