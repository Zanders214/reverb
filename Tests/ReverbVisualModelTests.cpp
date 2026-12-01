/*
    ReverbVisualModel unit tests.

    The editor's numbers, framework-free: the waterfall's window, its bands (and
    how a spectrum's bins are summed into them), its tilt, scale and ballistics,
    the axis labels, and the LED and meter ballistics.
*/

#include "ReverbVisualModel.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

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
    check (approx (M::windowSeconds (0.02f, 2.0f), 2.4f, 1.0e-6f), "20 ms + 2 s fits a 2.4 s window");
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

    bool snug = true;
    for (float decay = 1.0f; decay <= 20.0f; decay *= 1.05f)
        snug = snug && M::windowSeconds (0.02f, decay) <= (0.02f + decay) * 1.34f;
    check (snug, "and is never more than a third longer than the tail, so the tail fills the rows");

}

void testBands()
{
    std::printf ("Waterfall bands:\n");
    check (approx (M::bandHz (0), 20.0f, 1.0e-3f) && approx (M::bandHz (M::numBands - 1), 20000.0f, 0.5f),
           "the bands run from 20 Hz to 20 kHz");
    bool rising = true, between = true;
    for (int k = 1; k < M::numBands; ++k)
    {
        rising  = rising && M::bandHz (k) > M::bandHz (k - 1);
        between = between && M::bandEdgeHz (k) > M::bandHz (k - 1) && M::bandEdgeHz (k) < M::bandHz (k);
    }
    check (rising, "each band higher than the last");
    check (between && M::bandEdgeHz (0) < 20.0f && M::bandEdgeHz (M::numBands) > 20000.0f,
           "and each edge lies between two centres, so the bands cover 20 Hz to 20 kHz");
    check (approx (M::bandHz (-3), 20.0f, 1.0e-3f) && approx (M::bandHz (99), M::bandHz (M::numBands - 1), 0.0f),
           "a band out of range is clamped");

    check (approx (M::tiltDb (1000.0f), 0.0f, 1.0e-5f) && approx (M::tiltDb (2000.0f), 3.0f, 1.0e-4f)
             && approx (M::tiltDb (250.0f), -6.0f, 1.0e-4f),
           "the tilt is 3 dB an octave about 1 kHz");

    // A spectrum of 1025 bins, 23.4 Hz apart (48 kHz, 2048 points), every bin at 1.
    std::vector<float> flat (1025, 1.0f);
    const double binHz = 48000.0 / 2048.0;
    const int top = M::numBands - 1;
    const float wide = M::bandPower (flat.data(), (int) flat.size(), binHz, top);
    const auto expected = (float) (std::floor (M::bandEdgeHz (top + 1) / binHz) - std::ceil (M::bandEdgeHz (top) / binHz) + 1.0);
    check (approx (wide, expected, 0.0f), "a wide band sums the bins inside it");
    check (approx (M::bandPower (flat.data(), (int) flat.size(), binHz, 0), 1.0f, 1.0e-6f),
           "a band narrower than a bin reads the power at its centre");

    std::vector<float> ramp (1025);
    for (size_t i = 0; i < ramp.size(); ++i)
        ramp[i] = (float) i;
    const float centre = M::bandHz (3);
    check (approx (M::bandPower (ramp.data(), (int) ramp.size(), binHz, 3), (float) (centre / binHz), 1.0e-3f),
           "read between the two bins round it");
}

void testBallistics()
{
    std::printf ("Waterfall levels:\n");
    check (approx (M::release (-60.0f, -10.0f, 0.016f), -10.0f, 0.0f), "a louder band shows at once");
    check (approx (M::release (-10.0f, -70.0f, 0.1f), -22.0f, 1.0e-4f), "a quieter one falls at 120 dB a second");
    check (approx (M::release (-10.0f, -20.0f, 0.5f), -20.0f, 0.0f), "but no further than it is");
    check (M::release (-77.0f, -200.0f, 10.0f) >= M::displayFloorDb - 6.0f, "and stops a little under the floor");

    check (approx (M::barHeight (M::displayTopDb), 1.0f, 0.0f) && approx (M::barHeight (M::displayFloorDb), 0.0f, 0.0f)
             && approx (M::barHeight (-39.0f), 0.5f, 1.0e-6f) && approx (M::barHeight (6.0f), 1.0f, 0.0f)
             && approx (M::barHeight (-1.0e9f), 0.0f, 0.0f),
           "a bar's height is its level on the -72..-6 dBFS scale, clamped");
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
    testBands();
    testBallistics();
    testAxis();
    testLeds();

    std::printf ("\n%s\n", failures == 0 ? "ALL TESTS PASSED" : "SOME TESTS FAILED");
    return failures == 0 ? 0 : 1;
}
