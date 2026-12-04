# ZandersReverb

[![Quality Gate Status](https://sonarcloud.io/api/project_badges/measure?project=tape-stop_reverb&metric=alert_status)](https://sonarcloud.io/summary/new_code?id=tape-stop_reverb)

An algorithmic reverb plugin for DAWs (VST3 / AU / AAX / Standalone), built with
[JUCE](https://juce.com), in the Zanders Plugins Designs rack look. Pick a **SPACE**,
set how long it rings with **DECAY** (and the lows with **BASS**, the highs with
**DAMP**), and shape it with **PRE-DELAY**, **LOW CUT**, **EARLY** and **WIDTH**.
**FREEZE** holds the tail forever, so you can play over it. Or load a recorded room's
impulse response (**IR**) for its first moments, with the tank carrying the tail.

```
                 ┌─> early reflections (SPACE's, or an IR's first 100 ms) ─ EARLY ─┐
input ──┬──> PRE-DELAY ─> LOW CUT ─┤                                               ├─> WIDTH ──┐
        │                          └─> tank (SPACE, DECAY, BASS, DAMP, FREEZE) ────┘           │
        └──────────────────────────────────── dry ─────────────────────────────────── MIX ──┴─> OUTPUT
```

The tank is a feedback delay network: sixteen delay lines, 25 to 200 ms long and
rounded to prime numbers of samples, mixed back into one another through an orthogonal
16 x 16 (Hadamard) matrix with scrambled signs and order, so the echoes multiply into a
dense tail without any line ringing on its own. Four allpasses per channel diffuse the
input on its way in, and one inside each line keeps thickening it. Each line's length
wanders randomly and smoothly (never periodically, so no pitch wobble repeats), and is
read through an allpass interpolator, which unlike a linear one loses no treble however
many times the tail goes round. Each line then loses its share of the decay in three
bands: a low shelf (BASS), a one-pole lowpass (DAMP) and a broadband gain (DECAY), all
worked out in double precision. The two outputs take the lines with orthogonal sign
patterns, so a mono source comes back wide. There is no latency: the dry signal is
never delayed.

Why it is built like that, with the measurements behind it, is in
[the research notes](#how-it-sounds-measured) below.

## Spaces

The four keys beside the knobs pick the space: the design of the tank and its early
reflections. DECAY means the same in every space (the time the mids take to fall by
60 dB), so a space changes the character of the tail, not its length.

| Key         | Tank | Early reflections | Sound |
|-------------|------|-------------------|-------|
| **ROOM**    | lines 25 to 60 ms, quick diffusion | 10, crowded into the first 24 ms, bright | Small and close. |
| **HALL**    | lines 60 to 200 ms, slow diffusion, the most drift | Moorer's measured hall: 18 over 80 ms, darkening as they go | Big, with a slow swell and a lush tail. |
| **PLATE**   | lines 30 to 100 ms, the heaviest diffusion | none (a plate has none) | Instantly dense and bright, the classic vocal and drum reverb. |
| **CHAMBER** | lines 30 to 80 ms | 8 distinct echoes over 60 ms, held up | Distinct early echoes, then a smooth tail. |

The early reflections are J. A. Moorer's 18-tap hall ("About this reverberation
business", 1979), shrunk for ROOM and CHAMBER. Each side's taps alternate between the
left and right inputs, the right's a few percent apart from the left's, so a sound
from one side reflects off both and the two sides differ. At EARLY 50% they carry
about 1.5 dB less energy than a 2 s tail in ROOM, 1 dB more in CHAMBER and 6 dB less
in HALL.

Changing space hands the input to a second tank set up for the new one, moving the
input across over 50 ms, while the old space's tail fades out over 300 ms, so it can
be automated without clicks or tails cut dead.

## Controls

| Control       | What it does |
|---------------|--------------|
| **DECAY**     | The lever: the time the tail's mids take to fall by 60 dB (RT60), 0.2 to 20 s. 2 s sits at the middle; click a time under it to jump there. |
| **BASS**      | In TONE: how long the lows (below the space's crossover, 250 to 500 Hz) ring, as a multiple of DECAY, 0.25 to 4 x. Above 1 x a warmer, bigger room; below, a tighter one. |
| **SPACE**     | The key left of the DECAY lever names the space in use (see above). Click for the next (ROOM, HALL, PLATE, CHAMBER, round again), shift-click for the one before, right-click to pick from all four. |
| **FREEZE**    | Over the meters. Lit: the tank's input closes and it stops losing anything, so the tail holds as it is, forever. Letting go, it dies away again over DECAY. |
| **PRE-DELAY** | How long after the sound the reverb starts, 0 to 250 ms. A gap keeps the sound clear of its tail. |
| **WIDTH**     | How wide the reverb is: 0% mono, 100% fully stereo. |
| **LOW CUT**   | Keeps the lows out of the reverb (12 dB an octave), 20 Hz to 1 kHz, so it doesn't muddy the mix. |
| **DAMP**      | In TONE: where the tail's decay time has halved, 1 to 20 kHz, the highs above it dying faster still. Lower is darker, like a softer room. |
| **EARLY**     | The early reflections' level: 50% is the space's own balance with its tail, 0% the tail alone, 100% twice as loud. PLATE has none (unless an IR is loaded). |
| **IR**        | The header key: load an impulse response (WAV, AIFF or FLAC) and its first 100 ms, from where it starts and fading out over the last 30, take over from the space's early reflections (convolved, with no latency); the tank carries the tail on, so DECAY, BASS and DAMP still shape it. Lit while one is loaded; the menu goes back to the space's own. It is kept with the project and with presets, by its file. |
| **MIX**       | How much reverb. The dry sound stays at full level up to 50% and the reverb is at full level from 50%, so the middle of the travel is both. |
| **LEVEL**     | In OUTPUT: the level out (the OUTPUT parameter), -24 to +12 dB. |
| **Presets**   | The window in the header: the preset in use, arrows to step through them, and the presets panel (see below). |
| **Theme**     | The header's right end: Auto (follow the computer), Light or Dark, shared by every Zanders plug-in. |

Double-click any control to return it to its default.

### Meters

- **IN / OUT**: the peak levels of the input (green) and of the output (blue). The
  reverb's own level shows in the tank, which glows and shakes with it.
- **DECAY**: the tail's envelope, as an LED meter. Each of the 30 columns is a moment
  after a sound, from 0 (left) to the meter's window (right, a round length that holds
  the whole tail). The columns sit at the floor through PRE-DELAY, then fall 60 dB
  over DECAY; FROZEN, they stay level. Each is coloured by its level (red above -6 dB,
  amber above -18 dB, then green), and they light from the right up to where the tail's
  live level sits on the envelope, so you watch a tail run out along its decay. The
  readout shows the space and its decay time.

## Presets

The preset window in the header shows the preset in use, with a `*` after its name
once the sound has been changed from it (FREEZE aside). Its arrows load the previous
and next preset in the folder; a click on the name opens the **presets panel**: click
a preset to load it and keep listening, double-click to load it and close the panel.
Its keys: **SAVE AS**, **UPDATE**, **DELETE** (asks first), **IMPORT**, **EXPORT** and
**FOLDER**. **Init** at the top of the list goes back to the defaults. A preset is the
whole sound: every control above, and the IR's file if one is loaded. Presets are `.reverb` files in
`~/Library/Audio/Presets/Zanders/Reverb` on a Mac (the app-data folder's
`Zanders/Reverb/Presets` elsewhere). The name of the preset in use is saved with your
project.

Reverb comes with nine presets, written into the folder the first time you browse
them (delete any you don't want; they won't come back, unless a later version adds
presets, when the missing ones are written again):

| Preset | What it does |
|--------|--------------|
| **Small Room** | ROOM, 0.6 s, a little darker, the reflections up, 25% in. |
| **Drum Room** | ROOM, 1.1 s, tight lows (BASS 0.7 x) cut at 150 Hz, bright, the reflections up, 20% in. |
| **Concert Hall** | HALL, 3.2 s after 35 ms, warm (BASS 1.3 x), slightly darker. |
| **Vocal Plate** | PLATE, 1.8 s after 60 ms, the lows cut at 200 Hz, bright, 20% in. |
| **Bright Plate** | PLATE, 2.6 s, very bright. |
| **Stone Chamber** | CHAMBER, 2.2 s, dark, a little warm. |
| **Endless Pad** | HALL, 12 s after 80 ms, dark and thin, few reflections, 60% in. |
| **Narrow Ambience** | CHAMBER, 0.9 s, no pre-delay, only 35% wide. |
| **Bright Forever** | HALL, 20 s after 40 ms, DAMP wide open, the lows cut at 200 Hz, 50% in. |

## How it sounds, measured

What makes an algorithmic reverb sound good, and what each part of this one is for,
comes from published work (Schroeder, Moorer, Jot, Dattorro, Schlecht and Välimäki,
zita-rev1) and is checked by the engine tests against the real tank. Against the
previous 8-line tank (lines 7 to 84 ms, linear interpolation, a one-pole lowpass per
line), measured at 48 kHz from an impulse:

| At DECAY 20 s, DAMP 20 kHz | 8 lines (before) | 16 lines (now) |
|---|---|---|
| Strongest resonance over the typical one, 6 s in (white noise: 12 dB) | 30 to 72 dB: single tones ringing on | 12 to 17 dB |
| The 8 kHz octave's decay time | 2 to 5 s | about 16 s |

- **No ringing at long decays.** A tail rings as a tone when its resonances are
  further apart than they are wide. At a 20 s decay each is only about 0.1 Hz wide, so
  the loop needs a lot of delay (Schroeder: 0.15 x the decay time): sixteen lines of
  25 to 200 ms instead of eight of 7 to 84, plus the in-line allpasses and the random
  wander, which moves each resonance by more than its width.
- **Bright long tails.** A linear interpolator dulls the treble a little on every
  pass, and a 20 s tail makes hundreds of passes. The allpass interpolator is flat.
- **Decay by band.** BASS and DAMP set each band's decay time exactly, from each
  line's own length, rather than a filter whose effect grows with the line. The mids
  measure within 4% of DECAY in every space.
- **Early reflections**, per space, fill the gap before the tank's first echoes
  arrive (25 to 60 ms) and tell the ear how big the room is.

Oversampling is left out on purpose: the tank is linear (no saturation), so it would
add CPU and latency and change nothing; what does change with the sample rate (the
interpolation's treble loss, the filters near Nyquist) is handled by the allpass
interpolation and by working out every filter at the running rate. Machine learning
is left out too: the one approach that clearly helps a reverb like this is optimising
the matrix and gains offline (differentiable feedback delay networks), which would
only ever change constants in the code, and is a possible next step.

## Building

JUCE is pulled automatically via CMake `FetchContent` (pinned to `8.0.4`):

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

In locked-down / offline environments, point at a local JUCE checkout instead:

```sh
cmake -B build -DJUCE_PATH=/path/to/JUCE
```

Built plugins land under `build/Reverb_artefacts/`.

On a Mac, a plug-in bundle that macOS has marked as quarantined won't load ("is
damaged and can't be opened"), and JUCE's own post-build step, which loads the VST3
to write its `moduleinfo.json`, fails on it too. Clear the mark and build again:

```sh
xattr -dr com.apple.quarantine build/Reverb_artefacts
```

### AAX (Pro Tools)

On macOS and Windows the build also makes an AAX plug-in,
`build/Reverb_artefacts/Release/AAX/ZandersReverb.aaxplugin`. Linux has no AAX, so it
builds VST3 and Standalone only. JUCE 8 ships the AAX SDK in its
`juce_audio_plugin_client` module, so there is nothing extra to download. The AAX
offers mono and stereo inserts; multi-mono and AudioSuite are switched off.

Pro Tools only loads AAX plug-ins signed with PACE's wraptool. An unsigned build
(every local build, and every CI build without the signing secrets) loads only in
**Pro Tools Developer**. To try it, copy the `.aaxplugin` to
`/Library/Application Support/Avid/Audio/Plug-Ins` (macOS) or
`C:\Program Files\Common Files\Avid\Audio\Plug-Ins` (Windows).

#### Signing

The release workflow signs the AAX with PACE's `wraptool` when these repository
secrets are set, and leaves it unsigned (with a notice in the run) when none are:

| Secret | Used for |
|---|---|
| `PACE_ACCOUNT`, `PACE_PASSWORD` | Your PACE / iLok developer account |
| `PACE_WCGUID` | The wrap configuration GUID PACE gives you for Reverb |
| `APPLE_CERTIFICATE_P12`, `APPLE_CERTIFICATE_PASSWORD` | Base64 of your Developer ID Application certificate (`.p12`) and its password (macOS) |
| `APPLE_SIGN_ID` | That certificate's identity, e.g. `Developer ID Application: Name (TEAMID)` (macOS) |
| `WINDOWS_CERTIFICATE_PFX`, `WINDOWS_CERTIFICATE_PASSWORD` | Base64 of your code-signing certificate (`.pfx`) and its password (Windows) |

If only some of a platform's secrets are set the release fails, rather than quietly
shipping an unsigned AAX. `wraptool` needs PACE's Eden tools and iLok License
Manager, which GitHub's hosted runners don't have, so signed releases need a runner
where they are installed (or the `PACE_WRAPTOOL` repository variable pointing at it).

## Tests

The DSP core (`ReverbEngine`) and the spaces have a headless, framework-free test
harness that measures the real tank: each space's decay time (by Schroeder backward
integration in the 1 kHz octave, within 8% of DECAY), BASS's and DAMP's decay times
by band, that a 20 s tail has no resonance ringing out on its own and keeps its
treble, the early reflections' timing and stereo, a loaded impulse response fading in
and out, where the tail starts, what LOW CUT, WIDTH and FREEZE do, that changing space
neither clicks nor cuts the tail, and that nothing runs away at any setting or sample
rate. The editor's numeric model has its own
tests, and the processor and editor are tested headlessly too (the real UI is
rendered offscreen in both themes and at 2x; on Linux this runs under `xvfb-run`):

```sh
ctest --test-dir build --output-on-failure
```

To look at the face without a host, set `REVERB_SNAPSHOT_DIR` when running the plugin
tests; they write `reverb-light.png` and `reverb-dark.png` there:

```sh
REVERB_SNAPSHOT_DIR=/tmp ./build/ReverbPluginTests_artefacts/Release/ReverbPluginTests
```

## Layout

```
Source/
  PluginProcessor.{h,cpp}    thin host wrapper + parameters (APVTS)
  ParamIDs.h                 the parameter IDs
  ReverbSpaces.h             the four spaces' designs, their early reflections and the controls' maths (pure, no JUCE)
  ReverbEngine.h             host-agnostic DSP core: pre-delay, low cut, the tank, early reflections, an IR's convolution, width, mix
  ReverbVisualModel.h        pure numbers behind the tank and meters (the damper, DECAY's marks, the plate's bands)
  TailScope.h                lock-free hand-off of the reverb's sound from the audio thread to the editor
  TailAnalyser.h             the plate's FFT and bands (editor thread)
  PresetManager.{h,cpp}      presets: the sound as a .reverb file, saved, loaded, exported, imported
  PluginEditor.{h,cpp}       the faceplate: the IR key, the tank, BASS / DECAY lever / DAMP, the SPACE key, six knobs, FREEZE, meters
  LevelStrip.h               the IN / OUT meters
  TankDisplay.h              the open tank: a plate on springs that rings with the reverb, and its damper
  DecayLever.h               DECAY as a long lever, its times marked under it
  SpaceKey.h                 the SPACE key: one key naming the space, clicked round them, or right-clicked for all four
  PresetButton.h             the preset window (arrows, name) and the save / delete prompts
  PresetPanel.h              the presets panel: the list and its keys
  ReverbTheme.h              what each design-system colour means here, fonts, value formatting
  ReverbLookAndFeel.h        the shared Zanders look, as Reverb uses it
  RtSafety.h                 the [[clang::nonblocking]] hook for RealtimeSanitizer
  Zanders/                   Zanders Plugins Designs: theme tokens, look-and-feel, drawing, theme switch
Fonts/                       Barlow Condensed + IBM Plex Mono (SIL OFL), embedded as BinaryData
Tests/
  ReverbEngineTests.cpp       spaces and engine: decay times by band, ringing, early reflections, IR, pre-delay, freeze, width, switching
  ReverbVisualModelTests.cpp  the meters' numbers, pinned to DECAY and PRE-DELAY
  PluginTests.cpp             processor + editor: params, state, audio, presets, offscreen renders
  rt_check.cpp                RealtimeSanitizer driver (every control sweeping, an IR loaded and cleared)
  perf_bench.cpp              nanobench benchmark of the audio callback
```

## UI

The editor is built from the **Zanders Plugins Designs** design system, natively in
JUCE (no WebView): a brushed-aluminium faceplate in light mode and black anodised in
dark mode, with corner screws and engraved legends. Across the top, the preset window
the IR key and the theme switch. Under them, the open tank: a steel plate hanging on springs
behind glass, as in a plate reverb. It rings with the reverb's own sound (before
MIX): it shakes, glows red from above and catches the light as loud as the tail is;
the driver in its middle lights with the input and the L and R pickups with the
output; and the 24 red LEDs over it show what it's ringing with, 20 Hz to 20 kHz.
The audio thread hands its sound over through a lock-free ring (`TailScope`), and the
FFT runs on the editor's thread (`TailAnalyser`). The damper slides over the plate as
DECAY comes down (FREEZE pulls it off). Under the tank, the main row holds the three
settings reached for first: the SPACE key, DECAY as a long lever with its times
marked (click one to jump to it), and MIX as a big knurled knob. Under an engraved
line, the rest are smaller knobs in three named groups: SHAPE (PRE-DELAY, EARLY,
WIDTH), TONE (LOW CUT, BASS, DAMP) and OUTPUT (LEVEL, and FREEZE over the IN and OUT
meters). The face is authored at
820 x 575 and scales proportionally from 1x to 2x. The damper's travel, the marks and
the plate's bands come from `ReverbVisualModel`, which is unit-tested.

`Source/Zanders/` is the design system's shared module (plug-in neutral, shared with
the other Zanders plug-ins): its tokens, look-and-feel and parts. Its two faces,
Barlow Condensed and IBM Plex Mono, are embedded as BinaryData (see `Fonts/`), as the
design system asks, so the face looks the same on every computer.

## CI

When a change lands on `dev` or `main`, GitHub Actions builds on Linux/macOS/Windows,
runs the unit tests, and validates the VST3 with
[`pluginval`](https://github.com/Tracktion/pluginval) at strictness level 5. (It
doesn't run on each pull request; the checks below do.)
The macOS and Windows jobs also upload the unsigned AAX as its own artifact
(`Reverb-AAX-macOS` / `Reverb-AAX-Windows`). Alongside it:

- **SonarCloud** analyses `Source/` with test coverage from the unit tests, on every
  pull request and push;
- **Performance Gates** runs the audio callback under clang's RealtimeSanitizer, so
  any allocation, lock or system call on the audio thread fails the build;
- **Performance Benchmark** times the audio callback with nanobench and charts it on
  the `gh-pages` branch, alerting on a regression past 150%.

When a pull request from `dev` is merged into `main`, the release workflow builds and
tests all three platforms and publishes a GitHub Release containing:

- a Windows x64 ZIP (VST3, AAX and standalone app),
- a Linux x64 tarball (VST3 and standalone app), and
- a universal macOS installer package (Apple Silicon and Intel).

The macOS installer puts the VST3 in `/Library/Audio/Plug-Ins/VST3`, the AU in
`/Library/Audio/Plug-Ins/Components`, the AAX in
`/Library/Application Support/Avid/Audio/Plug-Ins`, and the standalone app in
`/Applications`. On Windows, copy the ZIP's `AAX/ZandersReverb.aaxplugin` to
`C:\Program Files\Common Files\Avid\Audio\Plug-Ins`. After installation, restart your
DAW so it scans the newly installed plug-in. The AAX is only PACE-signed when the
signing secrets are set (see [Signing](#signing)).
