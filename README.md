# Vortex Tracker 3

The music tracker for the AY-3-8910 / YM2149 sound chips, in C++20 with
SDL3, OpenGL and Slint, for Windows, macOS, Linux and the web.

A rewrite of the C# [Vortex Tracker](https://github.com/benbaker76/VortexTracker)
3.x, itself a port of Vortex Tracker II (S.V. Bulba, Ivan Pirog, Dexus).

* `libvt/` — the player, AY/YM emulation (Ayumi and the classic
  synthesizer) and the module formats (PT1/2/3, STC, STP, SQT, ASC, PSC,
  PSM, FLS, FTC, GTR, FXM, VT2), as a library.
* `app/` — the tracker.
* `docs/PLAN.md` — the architecture and the plan; `docs/PORTING.md` — the
  rules of the C# → C++ port.

## Building

```sh
git submodule update --init --recursive
cmake -G Ninja -B build -DCMAKE_PREFIX_PATH=/path/to/slint/install   # or let it fetch Slint (needs cargo)
cmake --build build
```

## Credits

- (c) 2000-2009 S.V. Bulba — the original Vortex Tracker II
- (c) 2017-2021 Ivan Pirog (Flexx/Enhancers) — versions 1.5-2.6
- (c) 2022-2026 Dexus / Volutar — version 2.6.1
- (c) 2020-2026 Ben Baker / Rusty Pixels — C# port 3.0+, and this C++ port
- Ayumi: Peter Sovietov (True Grue); VT adaptation by Ivan Pirog; sound
  improvements by Artem Vasilev (wbcbz7)
- Roman Scherbakov (idea and graphics), Shiru Otaku (OrGen), Denis
  Seleznev (icons), MmcM, nq, bfox, mr287cc, Oisee, Flexx; Richard Faulkner
  / Technoshed Software; Zingot Graphics (logo)
