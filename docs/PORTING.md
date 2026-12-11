# Porting LibVT (C#) to libvt (C++)

The C# source is `D:\Projects\GitHub\VortexTracker-CSharp\LibVT\LibVT`
(`/mnt/d/Projects/GitHub/VortexTracker-CSharp/LibVT/LibVT` from WSL).
The first goal is a **faithful** port: the same module loaded in both must
render the same samples and dump the same `.vt2` text. Cleaning up the
design (one `vt::Engine` object instead of static state) comes after the
golden checks pass, so it can be done against them.

## Layout

| C# | C++ |
| --- | --- |
| `Modules/Pattern.cs` etc. | `libvt/include/vt/Pattern.h`, `libvt/src/Modules/Pattern.cpp` |
| class `Foo` in `Dir/Foo.cs` | `libvt/include/vt/Foo.h`, `libvt/src/Dir/Foo.cpp` |

One header per C# class, named after the class, in `libvt/include/vt/`.
Sources mirror the C# folders under `libvt/src/`. Everything is in
`namespace vt`. `libvt/CMakeLists.txt` globs `src/**/*.cpp`, so a new file
needs no CMake change.

## Names

Keep the C# names: classes, methods, fields, enum members, as they are
(PascalCase), so a C++ line can be found from its C# line by searching. A
static C# class becomes a C++ class with `static` members (`inline static`
for data, so it needs no separate definition). `VTModule.MaxPatternLength`
etc. are free constants in `vt/Constants.h` and also `static constexpr`
members of `VTModule`.

## Types

| C# | C++ |
| --- | --- |
| `byte` / `sbyte` | `uint8_t` / `int8_t` |
| `short` / `ushort` | `int16_t` / `uint16_t` |
| `int` / `uint` / `long` | `int32_t` (`int`) / `uint32_t` / `int64_t` |
| `string` | `std::string` (UTF-8) |
| `byte[]` | `std::vector<uint8_t>`, or `std::array` when the size is fixed |
| `T[]` fixed length | `std::array<T, N>` |
| nullable reference to a module part | `std::unique_ptr<T>` (owner) or `T*` (not owner) |
| `ref VTM vtm2` that may be created | `std::unique_ptr<VTM>&` |
| `VTM` held by the player (`AY.PlayingModule`) | `VTM*` (the app owns the modules) |
| `ICloneable.Clone()` | copy constructor (the model types are values) |
| `event EventHandler<T>` | `std::function<void(const T&)>` member, or a small list of them |
| `Stream`/`BinaryReader` over a file | `std::vector<uint8_t>` read whole, and indices |
| `TextWriter` | `std::ostream&` |
| `Math.Round` | `vt::RoundHalfEven` (banker's rounding, as .NET does), in `vt/Helpers.h` |
| `(byte)x` / `(sbyte)x` casts | `static_cast<uint8_t>(x)` etc.: C# `unchecked` wraps the same way |

**Arithmetic must match C# exactly.** Watch for: C# integer promotion
(byte + byte is int), `>>` on negative ints (arithmetic in both), integer
division truncation (same), `Math.Round` (banker's rounding, not
`std::round`), `float` vs `double` (keep whichever C# used, and keep
`float` literals `f`), and `[StructLayout(LayoutKind.Explicit)]` unions
(port with explicit shifts and masks, little-endian, not with a C++
`union`, and reproduce what overlapping fields do — e.g. `Counter64.Hi` at
offset 2 overlaps `Lo`).

## What changes on purpose

* **No audio device in libvt.** `WaveOutAPI.cs` drove OpenAL from a
  thread of its own. In C++ the application owns the device (SDL3) and
  calls into libvt from its audio callback to have the next block of
  samples rendered: the player state is advanced exactly as `WOThreadFunc`
  advanced it, but the loop that waited on OpenAL buffers is gone. Commands
  that were queued to the audio thread (play module/pattern/line, stop,
  reset) are applied under a mutex at the start of a render call.
* **No UI.** `AppEvents.SendEvent` / message boxes become a host callback
  (`AppEvents::Dispatcher`), which the app routes to its UI thread. libvt
  never blocks on the UI.
* **No MIDI device.** The MIDI worker thread in `VTModule_MidiWorker.cs`
  becomes a queue the host drains (or a thread libvt owns that calls the
  host's callback); the device itself is the app's (RtMidi).
* **Files**: loaders take a path or bytes; use `std::filesystem::path`
  and `std::ifstream` in binary mode.
* `Debug.WriteLine` goes away (or to a `VT_LOG` macro that is off by default).

## Checks

* `libvt` must build with `-Wall -Wextra` on GCC and Clang, and with MSVC
  `/W4`, with no warnings worth reading.
* `tools/golden` renders and dumps the test modules with the C# library;
  `vtcli` does the same with libvt; the two must agree byte for byte.
