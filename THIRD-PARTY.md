# Third-party components

| Component | Where | Licence |
| --- | --- | --- |
| SDL 3 | `third_party/SDL` (submodule) | zlib |
| RtMidi 6.1.0 | `third_party/rtmidi` (submodule) | MIT-style (RtMidi licence) |
| Slint | fetched or installed, linked statically | GPLv3 / Slint Royalty-free 2.0 / Slint Software 3.0 — the royalty-free licence requires the "Made with Slint" attribution in the app's About box |
| Ayumi | `libvt/src/AY/Ayumi.cpp` (ported from the C# port) | MIT, Peter Sovietov |
| Outline typefaces (MSDF atlases) | `app/resources/MsdfFonts.h`, from VTX | SIL Open Font License 1.1: Chivo Mono, Fira Mono, Source Code Pro, Space Mono, Michroma, Orbitron, Fira Code. The OFL text and each font's copyright line must ship with binaries. |
| Inter (UI typeface, web build only) | built into Slint for WebAssembly (`internal/common/sharedfontique/Inter-VariableFont.ttf`): the browser build has no system fonts | SIL Open Font License 1.1 (Reserved Font Name), Copyright 2020 The Inter Project Authors |
| Tabler Icons (toolbar icons of the web page) | `app/web/shell.html`, inline SVG | MIT, Copyright (c) 2020-2024 Paweł Kuna |
