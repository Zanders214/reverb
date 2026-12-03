/*
    ReverbVisualModel unit tests.

    The editor's numbers, framework-free: the tank's damper and DECAY marks, the
    plate's bands (and how a spectrum's bins are summed into them), their tilt,
    scale and ballistics, and the LED and meter ballistics.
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

void testTank()
{
    std::printf ("Tank:\n");
    check (approx (M::damperCover (0.0f), 1.0f, 0.0f) && approx (M::damperCover (1.0f), 0.0f, 0.0f),
           "the damper reaches the plate's far edge at the shortest DECAY and is off it at the longest");
    bool shrinking = true;
    for (float p = 0.05f; p <= 1.0f; p += 0.05f)
        shrinking = shrinking && M::damperCover (p) < M::damperCover (p - 0.05f);
    check (shrinking, "and less of it the longer DECAY is");
    check (approx (M::damperCover (-1.0f), M::maxCover, 0.0f) && approx (M::damperCover (2.0f), 0.0f, 0.0f),
           "a position off the lever is clamped");

    check (M::markLabel (0.2f) == "0.2" && M::markLabel (0.5f) == "0.5" && M::markLabel (1.0f) == "1"
             && M::markLabel (10.0f) == "10" && M::markLabel (20.0f) == "20 s",
           "the lever's marks read 0.2, 0.5, 1 .. 10, 20 s");
    check (approx (M::decayMarks.front(), ReverbSpaces::minDecaySeconds, 1.0e-6f)
             && approx (M::decayMarks.back(), ReverbSpaces::maxDecaySeconds, 1.0e-6f),
           "and span DECAY's whole range");

    check (approx (M::plateSwing (0.0f), 0.0f, 0.0f) && M::plateSwing (1.0f) > M::plateSwing (0.5f)
             && approx (M::plateSwing (5.0f), M::plateSwing (1.0f), 0.0f),
           "the plate is still when silent and swings more as the tail gets louder, up to a point");
}

void testBands()
{
    std::printf ("Plate bands:\n");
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
    const float centre = M::bandHz (0);
    check (approx (M::bandPower (ramp.data(), (int) ramp.size(), binHz, 0), (float) (centre / binHz), 1.0e-3f),
           "read between the two bins round it");
}

void testBallistics()
{
    std::printf ("Plate levels:\n");
    check (approx (M::release (-60.0f, -10.0f, 0.016f), -10.0f, 0.0f), "a louder band shows at once");
    check (approx (M::release (-10.0f, -70.0f, 0.1f), -22.0f, 1.0e-4f), "a quieter one falls at 120 dB a second");
    check (approx (M::release (-10.0f, -20.0f, 0.5f), -20.0f, 0.0f), "but no further than it is");
    check (M::release (-77.0f, -200.0f, 10.0f) >= M::displayFloorDb - 6.0f, "and stops a little under the floor");

    check (approx (M::bandLevel (M::displayTopDb), 1.0f, 0.0f) && approx (M::bandLevel (M::displayFloorDb), 0.0f, 0.0f)
             && approx (M::bandLevel (-39.0f), 0.5f, 1.0e-6f) && approx (M::bandLevel (6.0f), 1.0f, 0.0f)
             && approx (M::bandLevel (-1.0e9f), 0.0f, 0.0f),
           "a band's LED is its level on the -72..-6 dBFS scale, clamped");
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

    testTank();
    testBands();
    testBallistics();
    testLeds();

    std::printf ("\n%s\n", failures == 0 ? "ALL TESTS PASSED" : "SOME TESTS FAILED");
    return failures == 0 ? 0 : 1;
}
