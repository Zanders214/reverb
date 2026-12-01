/*
    ReverbVisualModel unit tests.

    The editor's numbers, framework-free: the waterfall's window, its envelope
    (pinned to DECAY's definition, 60 dB, and to PRE-DELAY), each band's level
    (pinned to the engine's DAMP and LOW CUT filters), which rows light, the
    axis labels, and the LED and meter ballistics.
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

}

void testEnvelope()
{
    std::printf ("Envelope:\n");
    check (std::isinf (M::envelopeDb (0.01f, 0.02f, 2.0f, false)), "silent until PRE-DELAY has passed");
    check (approx (M::envelopeDb (0.02f, 0.02f, 2.0f, false), 0.0f, 1.0e-6f), "full level the moment it starts");
    check (approx (M::envelopeDb (1.02f, 0.02f, 2.0f, false), -30.0f, 1.0e-4f), "30 dB down half a DECAY later");
    check (approx (M::envelopeDb (2.02f, 0.02f, 2.0f, false), -60.0f, 1.0e-4f), "60 dB down a whole DECAY later (RT60)");
    check (approx (M::envelopeDb (5.0f, 0.0f, 2.0f, true), 0.0f, 0.0f), "FROZEN it never falls");
}

void testWaterfallGrid()
{
    std::printf ("Waterfall grid:\n");
    check (approx (M::bandHz (0), 20.0f, 1.0e-3f) && approx (M::bandHz (M::numBands - 1), 20000.0f, 0.5f),
           "the bands run from 20 Hz to 20 kHz");
    bool rising = true;
    for (int k = 1; k < M::numBands; ++k)
        rising = rising && M::bandHz (k) > M::bandHz (k - 1);
    check (rising, "each band higher than the last");
    check (approx (M::bandHz (-3), 20.0f, 1.0e-3f) && approx (M::bandHz (99), M::bandHz (M::numBands - 1), 0.0f),
           "a band out of range is clamped");

    bool quarters = true;
    for (int k = 0; k <= 4; ++k)
        quarters = quarters && approx (M::rowSeconds (k * (M::numRows - 1) / 4, 4.0f), (float) k, 1.0e-5f);
    check (approx (M::rowSeconds (0, 4.0f), 0.0f, 0.0f) && quarters,
           "the first row is now, and the axis's quarters fall on rows");
}

void testWaterfallLevels()
{
    std::printf ("Waterfall levels:\n");
    constexpr double rate = 48000.0;
    check (M::dampLossDb (100.0f, 8000.0f, rate) < 0.01f, "DAMP leaves the lows alone");
    check (approx (M::dampLossDb (8000.0f, 8000.0f, rate), 3.0f, 0.6f), "and takes about 3 dB a pass at its own frequency");
    check (approx (M::lowCutDb (80.0f, 80.0f, rate), -6.0f, 0.6f), "LOW CUT is about 6 dB down at its frequency (two one-poles)");
    check (M::lowCutDb (10000.0f, 80.0f, rate) > -0.2f && M::lowCutDb (20.0f, 200.0f, rate) < -35.0f,
           "it leaves the highs within 0.2 dB and takes 40 dB a decade below it");

    M::Waterfall w;
    w.space = 1; w.decaySeconds = 2.0f; w.preDelaySeconds = 0.1f; w.dampHz = 20000.0f; w.lowCutHz = 20.0f; w.sampleRate = rate;
    check (std::isinf (M::waterfallDb (1000.0f, 0.05f, w)), "nothing comes out before PRE-DELAY has passed");
    check (approx (M::waterfallDb (1000.0f, 0.1f, w), 0.0f, 0.1f), "then the mids start at full level");
    check (approx (M::waterfallDb (1000.0f, 1.1f, w), -30.0f, 0.5f), "and are 30 dB down half a DECAY later");

    w.dampHz = 2000.0f;
    check (M::waterfallDb (10000.0f, 0.6f, w) < M::waterfallDb (500.0f, 0.6f, w) - 10.0f, "a low DAMP makes the highs die sooner");
    auto room = w;
    room.space = 0;
    check (M::waterfallDb (10000.0f, 0.6f, room) < M::waterfallDb (10000.0f, 0.6f, w),
           "and sooner still in a small space, whose short lines meet DAMP more often");

    w.frozen = true;
    w.lowCutHz = 200.0f;
    check (approx (M::waterfallDb (5000.0f, 0.2f, w), M::waterfallDb (5000.0f, 3.0f, w), 0.0f)
             && approx (M::waterfallDb (5000.0f, 3.0f, w), M::lowCutDb (5000.0f, 200.0f, rate), 0.0f),
           "FROZEN nothing falls; only LOW CUT shapes it");

    check (approx (M::barHeight (0.0f), 1.0f, 0.0f) && approx (M::barHeight (-30.0f), 0.5f, 1.0e-6f)
             && approx (M::barHeight (-90.0f), 0.0f, 0.0f) && approx (M::barHeight (M::silenceDb), 0.0f, 0.0f),
           "a bar's height is its level on the -60..0 dB scale, empty when silent");
}

void testLighting()
{
    std::printf ("Lighting:\n");
    // No pre-delay, 2 s DECAY in a 2 s window: row i sits at -60 i / 12 dB.
    M::Waterfall w;
    w.preDelaySeconds = 0.0f;
    w.decaySeconds = 2.0f;
    int litLoud = 0, litQuiet = 0, litNone = 0;
    bool fromTheLatest = true;
    bool seenLit = false;
    for (int i = 0; i < M::numRows; ++i)
    {
        const bool loud = M::rowLit (i, -3.0f, w);
        litLoud  += loud ? 1 : 0;
        litQuiet += M::rowLit (i, -40.0f, w) ? 1 : 0;
        litNone  += M::rowLit (i, -80.0f, w) ? 1 : 0;
        if (seenLit && ! loud && i < M::numRows - 1)
            fromTheLatest = false;
        seenLit = seenLit || loud;
    }
    check (litLoud > litQuiet && litQuiet > 0, "a loud tail lights more of the decay than a quiet one");
    check (litLoud == 11, "a tail at -3 dB lights every row but the front one (0 dB) and the last (-60 dB)");
    check (litQuiet == 4, "a tail at -40 dB lights the rows from -40 dB back");
    check (fromTheLatest, "the lit part runs back from the latest rows");
    check (litNone == 0, "silence lights nothing");

    w.preDelaySeconds = 0.5f;
    w.decaySeconds = 1.5f;
    bool preDark = true;
    for (int i = 0; i < M::numRows; ++i)
        if (M::rowSeconds (i, 2.0f) < 0.5f)
            preDark = preDark && ! M::rowLit (i, 0.0f, w);
    check (preDark, "the pre-delay's rows never light");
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
    testWaterfallGrid();
    testWaterfallLevels();
    testLighting();
    testAxis();
    testLeds();

    std::printf ("\n%s\n", failures == 0 ? "ALL TESTS PASSED" : "SOME TESTS FAILED");
    return failures == 0 ? 0 : 1;
}
