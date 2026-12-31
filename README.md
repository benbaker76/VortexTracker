![Vortex Tracker 3](.github/img/Vortex3x3.png)

# Vortex Tracker 3

The music tracker for the AY-3-8910 / YM2149 sound chips, rewritten in C++20
with SDL3, OpenGL and Slint. It runs on Windows, macOS, Linux and in the web
browser.

![Vortex Tracker playing a Turbo Sound module on two chips](docs/images/turbo-sound.png)

It is a rewrite of the C# [Vortex Tracker 3](https://github.com/benbaker76/VortexTracker-CSharp),
which is itself a port of Vortex Tracker II by S.V. Bulba, Ivan Pirog and
Dexus. The [Delphi original](https://github.com/Volutar/vortextracker/tree/TS3)
is the reference for behaviour, and the interface stays true to it: the same
windows, editors, keys and options. On top of that it has a fresh coat of paint:

* **Dark and light themes.** The original's 28 colour themes are included,
  alongside a light or dark window theme.
* **Modern icons** from [Tabler](https://tabler.io/icons), drawn as SVG so
  they follow the theme.
* **GPU-drawn editors.** The pattern, sample and ornament editors are drawn
  with OpenGL and signed-distance-field fonts, so they stay sharp at any size.
* **A spectrum analyser and VU meters behind the pattern while it plays,**
  plus optional rainbow and glow text effects.
* **Real hardware output.** It can play on YM2149 boards over serial or MIDI
  while the tracker's own audio keeps playing.

## Screenshots

| Patterns (dark) | Patterns (Default theme) |
| --- | --- |
| ![Pattern editor, dark](docs/images/main.png) | ![Pattern editor, Default theme](docs/images/light.png) |

| Samples | Ornaments |
| --- | --- |
| ![Sample editor](docs/images/samples.png) | ![Ornament editor](docs/images/ornaments.png) |

| Track options | Options: Visualizations |
| --- | --- |
| ![Chip and interrupt frequency for the track](docs/images/track-options.png) | ![The Visualizations page of Options](docs/images/visualizations.png) |

| OrGen ornament generator (plugin) |
| --- |
| ![OrGen](docs/images/orgen.png) |

## Features

* **Opens** PT1, PT2, PT3, STC, STP, SQT, ASC, PSC, PSM, FLS, FTC, GTR, FXM
  and VT2 modules, with up to three chips for Turbo Sound.
* **Imports MIDI files** (File → Import MIDI, or open a `.mid`). The Import
  MIDI window sets:
  * **Channels:** one to three chips, and which MIDI channel each AY channel
    plays. Channels that share a MIDI channel split its chords.
  * **Timing:** the quantising, as the import's PPQ and rows a beat (Auto
    suggests one from the notes and the tempo). Patterns are whole bars of
    the time signature or a set length, and tempo changes can become speed
    commands.
  * **Notes:** velocity as volume, sound offs, transpose, chords as
    arpeggio ornaments (and their speed), pitch bend as tone slides, and the
    mod wheel as vibrato.
  * **Instruments:** the original's hand-made samples (`MidiImport.ini`) or a
    General MIDI set measured from the FluidR3_GM SoundFont
    (`MidiImportGM.ini`, made by `tools/make_gm_samples.py` with the
    `vtimport` tool's WAV-to-sample converter), and the drum channel.

  * **AY mode:** a file in the YM2149 boards' MIDI (the YM2149F-Pi3's MONO
    mode with the AY voice controls, CC 112-117, as File → Exports → MIDI
    writes it) is recognised and imported as such: channels 1-9 are the
    chips' voices, each note's tone, noise and envelope and its exact volume
    come back, and the noise and envelope columns are filled in.

  Both `.ini` files can be edited to change the sounds without rebuilding.
  The window's choices are kept for the next import.
* **Saves** PT3 and VT2.
* **Exports** WAV, PSG, YM, SNDH (Atari ST), a ZX Spectrum build with
  the player included, and a MIDI file for YM2149 boards (File → Exports):
  what the hardware output's notes mode sends, a track a voice.
* **Two sound engines:** Ayumi and the classic synthesizer. Both have AY and
  YM chip models, adjustable chip and interrupt frequencies, panning and
  filtering.
* **MIDI:** play notes from a MIDI keyboard. On the web this uses Web MIDI.
* **Hardware output** (Options → Hardware) to boards with three real YM2149F
  chips, such as the [YM2149F Turbo Sound x3](https://github.com/benbaker76/YM2149F-TS-x3)
  and the [YM2149F-Pi3](https://github.com/Chiptune-Anamnesis/YM2149F-Pi3).
  There are two modes:
  * **Register stream:** the exact chip registers, sent over serial.
  * **Notes:** the music sent as MIDI.
* **Plugins**, through a small C API (`app/plugin-sdk/vt_plugin.h`). Native
  plugins are `.dll`, `.dylib` or `.so` files placed beside the app. Three
  plugins are built in:
  * **OrGen:** an ornament generator.
  * **YmPlayer:** streams the registers to a YM2149 board over serial while
    the tracker plays.
  * **Logger:** logs the events plugins receive.

  The plugin's panel is described in data and drawn by the app, so plugins
  work on every platform and match the app's look.
* **The web build** stores your files in the browser (IndexedDB). It needs
  WebGL 2 and no special server setup.

## Layout

* `libvt/` — a library with the player, the AY/YM emulation (Ayumi and the
  classic synthesizer) and the module formats.
* `app/` — the tracker: SDL3 for windows, audio and input; OpenGL for the
  editors; Slint for the rest of the interface; RtMidi for MIDI.
* `app/plugin-sdk/` — the plugin API and an example plugin.
* `docs/PLAN.md` — the architecture.
* `docs/PORTING.md` — the rules followed when porting from C#.
* `docs/UI-SPEC.md` — the original's interface, documented control by control.

## Building

You need CMake 3.24 or later, Ninja, and a C++20 compiler. Slint can come
from an installed copy (point `CMAKE_PREFIX_PATH` at it); otherwise CMake
downloads and builds it, which needs Rust's `cargo`.

```sh
git clone --recursive https://github.com/benbaker76/VortexTracker.git
cd VortexTracker
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Release   # -DCMAKE_PREFIX_PATH=/path/to/slint/install
cmake --build build
ctest --test-dir build                               # libvt and the golden checks
```

* **Windows:** run `tools\build-windows.bat [path\to\slint\install]` from
  any prompt. It loads Visual Studio 2022's x64 tools and builds
  `build-win\app\VortexTracker.exe`.
* **Linux** needs the SDL and ALSA development packages. See
  `.github/workflows/build.yml` for the list.
* **macOS** builds an app bundle for the Mac it is built on (Apple Silicon
  or Intel). CI makes one of each.
* **`cpack`** in the build folder makes a zip, tar.gz or dmg.

### Web

```sh
source ~/emsdk/emsdk_env.sh
emcmake cmake -G Ninja -B build-web -DCMAKE_BUILD_TYPE=Release
cmake --build build-web
cd build-web/app && python3 -m http.server 8000      # open http://localhost:8000/VortexTracker.html
```

## Command line

```
VortexTracker [module] [--play] [--tab 0..4] [--options] [--about] [--plugin name]
              [--screenshot file.png [--frames N]]
```

`--screenshot` saves the window to a PNG after N frames and then exits. The
screenshots above were taken this way.

## Credits

- (c) 2000-2009 S.V. Bulba — the original Vortex Tracker II
- (c) 2017-2021 Ivan Pirog (Flexx/Enhancers) — versions 1.5-2.6
- (c) 2022-2026 Dexus / Volutar — version 2.6.1
- (c) 2020-2026 Ben Baker (Baker76) — the C# port (3.0+) and this C++ port
- Oisee (Siril/4D) — the natural 4th note table, control improvements, MIDI
- Ayumi: Peter Sovietov (True Grue); Vortex Tracker adaptation by Ivan
  Pirog; sound improvements by Artem Vasilev (wbcbz7)
- Frank Wen — the FluidR3_GM SoundFont (MIT), measured into the General MIDI
  samples in `app/data/Samples/GM`
- Roman Scherbakov (idea and graphics), Shiru Otaku (OrGen), Denis
  Seleznev (icons), MmcM, nq, bfox, mr287cc, Flexx; Richard Faulkner
  / Technoshed Software; Zingot Graphics (logo)

The test modules shown in the screenshots belong to their authors. For
third-party components and their licences, see [THIRD-PARTY.md](THIRD-PARTY.md).
