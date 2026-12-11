# tools/golden: reference output from the C# LibVT

`GoldenGen` loads every file under `VortexTracker-CSharp/Data/TestModules` (recursively)
with the C# **LibVT** and writes reference ("golden") output. The C++ port (`libvt` / `vtcli`)
has to reproduce it **byte for byte**:

| output | where | committed? |
|---|---|---|
| `.vt2` text dump of every chip module (`VTModule.VTM2TextFile`) | `out/<rel>.vt2`, or `out/<rel>.1.vt2`, `.2.vt2`, `.3.vt2` for TurboSound | no (`out/` is gitignored) |
| PCM from the live-playback path (`AY.MakeBuffer` → `Synthesizer_Ayumi`) | `out/<rel>.live.pcm` | no |
| PCM from the WAV-export path (`WaveAyumi.CreateWaveAyumi` → `FillBuffer`) | `out/<rel>.export.pcm` | no |
| sha256 and size of everything above, plus loader result, chip count, per-chip header values, UI prompts answered and the settings in effect | `manifest.json` | **yes** |

`<rel>` is the module's path relative to `Data/TestModules`, with `/` as the separator.
PCM is raw signed 16-bit little-endian stereo (L,R interleaved) at 44100 Hz with no header. A
render covers the first **20 s** (882000 frames), or less if the song ends first (looping is
off).

## Running

```bash
tools/golden/run.sh                 # full run: wipes out/, rebuilds, rewrites manifest.json
tools/golden/run.sh 20 "Turbo"      # only paths containing "Turbo" (out/ is kept)
```

* It needs the Windows .NET SDK (`/mnt/c/Program Files/dotnet/dotnet.exe`, SDK 9 or 10, with
  the .NET 8 runtime). Override the location with `DOTNET=...`.
* By default the C# repo is looked for at `<this repo>/../../../../GitHub/VortexTracker-CSharp`.
  Override with `VT_CSHARP_REPO=/mnt/d/...`.
* `GoldenGen.csproj` has a `ProjectReference` to `LibVT/LibVT/LibVT.csproj`. `run.sh` passes
  `-p:DirectoryBuildPropsPath=GoldenGen/GoldenBuild.props`, which sends `bin/` and `obj/` of
  **both** projects to `tools/golden/build/`. Nothing is written into the C# repo.
* Each module runs in a **separate child process** (`GoldenGen.dll --one ...`). Two reasons:
  LibVT keeps a lot of static state, and one loader can kill the CLR in a way that can't be
  caught (see the Failures section).
* A run takes a few minutes. The export path always renders the whole song before the result
  is cut to 20 s.

## Global settings (applied before every load)

These are LibVT's built-in defaults, set explicitly. The app reads them from `VT.ini`, and the
values below match a fresh `VT.ini`, with one exception noted underneath.

```
VTModule.FeaturesLevel       = FeaturesLevel.VTII_PT36 (1)
VTModule.DetectFeaturesLevel = true
VTModule.VortexModuleHeader  = true
VTModule.DetectModuleHeader  = true
VTModule.UnlimitedDelay      = false
Main.NoteTableOnLoad         = 0
Main.DefaultChipFreq         = 1750000
Main.DefaultIntFreq          = 48828
Main.ManualChipFreq          = 0
Main.GlobalVolume / Max      = 56 / 64
Main.ChanAllocIndex          = 1          (ABC)
Main.Panoram                 = {64,128,192}
Main.LoopAllAllowed          = false
Main.MoveBetweenPatterns     = true
Main.EnvelopeAsNote          = false
Main.DecBaseLinesOn/NoiseOn  = false
AY.RenderEngine              = 2          (Ayumi)
AY.DCType                    = 1
AY.DCCutOff                  = 3
AY.LoopAllowed               = false
AY.PlayingModuleCount        = 0
WaveOutAPI.IsPlaying/HasReset/ExportStarted/ExportFinished = false, ExportLoops = 0
```

The exception: `MainForm.ReadConfig` defaults `FeaturesLevel` to `AutoDetect` (3) when
`VT.ini` has no entry. 3 isn't a valid index for the per-module "Features level" box, and for
non-PT2/PT3 formats it would produce `Version=3.8` in `.vt2` files. The golden data uses
LibVT's own default instead (`VTII_PT36`).

The process runs with `InvariantGlobalization=true`, so text formatting doesn't depend on the
culture.

## EXACT LibVT call sequence (the spec for vtcli)

### 0. Headless UI (installed once per process)

```
AppEvents.IsOnUIThread = () => true      // SendEvent dispatches inline, never queues and blocks
AppEvents.Dispatcher   = handler:
  MessageBox            -> Result = 6 (Yes) if buttons are YesNo/YesNoCancel, else 1 (OK)
                           (only YesNo prompt: PT32VTM "This PT 3.6 Module May Contain Turbo
                            Sound Data. Try To Import?" -> Yes, i.e. the dialog's default button)
  FXMDialog             -> leave FxmParamsEventArgs unchanged (= OK in FxmParamsForm, no edits)
  SetFromAndToPosition  -> WaveAyumi.FromPosition = 0; ToPosition = PlayingModule[0].Positions.Length-1;
                           PositionCount = To-From+1                  (ChildForm, PlayAll branch)
  RestartPlayingPosition(pos) -> ChildForm.RestartPlayingPosition on the lead window:
                           if (!IsPlaying || PlayMode==PlayLine || pos > len-1) return;
                           RerollToPos(pos, 0):
                             WaveOutAPI.InitForAllTypes(true);
                             Module_SetPointer(vtm0,0); Module_SetDelay(vtm0.InitialDelay); Module_SetCurrentPosition(0);
                             if (pos>0) { do r=Module_PlayCurrentLine(); while(r!=AllPatternsEnded && PlayArgs[0].PositionIndex!=pos); LineReady=true; }
                             for chip i=1..ChipCount-1: RerollToInt(PlayArgs[0].IntCount, i)
                           (WaveOutAPI.UnResetPlaying() is NOT called: see Nondeterminism)
  ChangePositions(c)    -> ChildForm.ChangePositions with LeadWindow = chip 0, window position
                           indices start at 0:
                           c != 0: if (winPos[c] >= len-1) Module_SetCurrentPosition(Loop)
                                   else Module_SetCurrentPosition(PlayArgs[c].PositionIndex+1);
                                   winPos[c] = PlayArgs[c].PositionIndex
                           c == 0: if (PlayArgs[0].PositionIndex == ToPosition) {
                                     Module_SetCurrentPosition(PlayAll ? Loop : FromPosition);
                                     if (ExportLoops>0) ExportLoops--; else ExportFinished = true; }
                                   else Module_SetCurrentPosition(PlayArgs[0].PositionIndex+1);
                                   winPos[0] = PlayArgs[0].PositionIndex
  SetControlsForExport, SetChannelsAllocation, SetChildPositions, ProgressBar, DoEvents,
  RedrawTracks, PlayingOff, FinalizeWO, UpdatePerformanceStats -> no-op (UI only)
```

### 1. Load (as MainForm.OpenFile + ChildForm.LoadTrackerModule)

```
<apply global settings above>
cnt = 0; vtm2 = null; vtm3 = null
for iter in 0..2:
    vtm = new VTM()                                    // ChildForm.ChildWin_Load
    ok  = WaveOutAPI.LoadTrackerModule(path, iter, ref cnt, ref vtm, ref vtm2, ref vtm3)
    if (!ok) -> "rejected"                              // LoadTrackerModule returned false
    chips[iter] = vtm                                  // iter>0: LoadTrackerModule sets vtm = vtm2/vtm3
    if (iter + 1 >= cnt) break
// LoadTrackerModule ends with Module_SetPointer(vtm, iter) for each iter.
// ChildForm.LoadTrackerModule post-load normalisation, for each chip module m:
for i in 1..31: if m.Samples[i] != null:
    m.Samples[i].Enabled = true
    for j in m.Samples[i].Length .. MaxSampleLength-1:   m.Samples[i].Ticks[j] = new SampleTick()
for i in 1..31: if m.Ornaments[i] != null:
    for j in m.Ornaments[i].Length .. MaxOrnamentLength-1: m.Ornaments[i].Offsets[j] = 0
```

`chipCount` = number of chip modules (1..3).

### 2. Dump .vt2

```
for i in 0..chipCount-1:
    file = chipCount==1 ? "<rel>.vt2" : "<rel>.<i+1>.vt2"      (fresh file)
    VTModule.Module_SetPointer(chips[i], i)     // VTM2TextFile's 16/32-ornament check reads VTModule.VTM
    VTModule.VTM2TextFile(file, chips[i], append: i > 0, tracksCursorXLeft: 3)
```

`append: true` (chips 2 and 3) leaves out the `ShowInfo=` line and the `[Info]` block, the
same as the app's TurboSound save. The text is UTF-8 without a BOM, with CRLF line endings.

### 3a. Live render: `<rel>.live.pcm`

This is `WaveOutAPI.ExecuteCommand(PlayModule)`, i.e. `ApplyPlayContext` +
`InitForAllTypes(true)` + `StartWOThreadInternal`, with all OpenAL and thread code removed.
The module is loaded fresh with step 1.

```
AY.ChipCount = 3                                     // so SetDefault re-creates SoundChip[0..2]
AY.SetDefault(44100, 2, 16)                          // AYFreq=1750000, IntFreq=48828, EmulatingChip=YM,
                                                     // Filter on/32, level tables, play grid
AY.SetSampleRate(44100); AY.SetBitRate(16); AY.SetNChans(2); AY.SetBuffers(100, 3)
                                                     // RenderEngine 2 -> AY.Synthesizer = Synthesizer_Ayumi
AY.ChipCount = chipCount; AY.LoopAllowed = false
AY.ActiveModule = chips[0]; AY.PlayingModule[i] = chips[i] (null beyond chipCount)
AY.PlayMode = PlayModes.PlayModule
for i in 0..chipCount-1:
    VTModule.Module_SetPointer(PlayingModule[i], i)
    VTModule.Module_SetDelay((sbyte)PlayingModule[i].InitialDelay)
    VTModule.Module_SetCurrentPosition(0)
WaveOutAPI.InitForAllTypes(true)                     // NB: before SetAYFreq -> Tik.Re = DelayInTiks @1750000
AY.SetAYFreq(chips[0].ChipFreq)
AY.SetIntFreq(chips[0].IntFreq)
WaveOutAPI.ExportStarted = false
WaveOutAPI.BufferLength = BufferPosition = 44100*100/1000 = 4410
for i in 0..chipCount-1:
    AY.AyumiChip[i] = new Ayumi()
    AY.AyumiChip[i].Configure(AY.EmulatingChip == YM /*true*/, AY.AYFreq, 44100, AY.DCType /*1*/)
    AY.AyumiChip[i].SetDCCutoff(AY.DCCutOff /*3*/)
    AY.AyumiChip[i].SetPan(c, Main.Panoram[c] / 255.0, false)   for c = 0,1,2
WaveOutAPI.HasReset = false                          // IsPlaying stays false
buf = new byte[4410*4]
loop until 882000 frames:
    AY.MakeBuffer(buf)
    append the first WaveOutAPI.BufferPosition frames of buf
    if AY.RealEndAll: stop                           // song ended (LoopAllowed = false)
```

Engine in effect: `RenderEngine = 2` (Ayumi), `Synthesizer_Ayumi`, chip **YM** (`SetDefault`
forces YM), DC filter type 1 with cutoff 3, global volume 56/64 → ratio `exp(56·ln2/64) − 1`,
clamp ±1.6, output `(short)Math.Round(x * 0x4FFF)`. The FIR filter
(`FilterEnabled = true`, length 32) is set up but **not used** by engine 2.

### 3b. Export render: `<rel>.export.pcm`

This is `ChildForm.ExportToWavFile` with the `ExportWavOptionsForm` defaults (44100 Hz,
16-bit, stereo, YM, 0 repeats, whole song), followed by an unmodified
`WaveAyumi.CreateWaveAyumi`. The module is loaded fresh with step 1.

```
AY.ChipCount = 3; AY.SetDefault(44100, 2, 16); AY.SetSampleRate(44100); AY.SetBitRate(16)
AY.SetNChans(2); AY.SetBuffers(100, 3)
AY.ChipCount = chipCount; AY.LoopAllowed = false
AY.ActiveModule = chips[0]; AY.PlayingModule[i] = chips[i] (null beyond chipCount)
AY.SetAYFreq(chips[0].ChipFreq); AY.SetIntFreq(chips[0].IntFreq)   // state as after playing it
WaveAyumi.IsYm = true; WaveAyumi.SampleRate = 44100; WaveAyumi.BitRate = 16; WaveAyumi.NumChannels = 2
WaveAyumi.ExportSelected = true      // -> PlayAll
WaveAyumi.ExportSeparate = false
WaveAyumi.IsrStep = (chips[0].IntFreq / 1000.0) / 44100
WaveOutAPI.ExportLoops = 0
WaveAyumi.CreateWaveAyumi("<rel>.export.tmp.wav")
pcm = wav[44 ..], truncated to 882000 frames
```

What `CreateWaveAyumi` does internally, given the handlers in step 0:

1. Creates `ayumi[i] = new Ayumi()` with `Configure(IsYm, AY.AYFreq, 44100, AY.DCType)` and
   `SetPan(c, Panoram[c]/255.0)`. There is **no** `SetDCCutoff` call.
2. Calls `InitForAllTypes(true)`, then `Module_SetPointer` and `Module_SetDelay` for each chip.
3. Sets `IsPlaying = HasReset = true` and sends `RestartPlayingPosition(0)`, which runs
   `RerollToPos(0, 0)`. Then it restores both flags.
4. Repeats `FillBuffer` until `ExportFinished`, starting with `IsrCounter = 1`. For each
   output frame, `IsrCounter += IsrStep`. When `IsrCounter >= 1`, it subtracts 1 and, for each
   chip, calls `Module_SetPointer`, then `Pattern_PlayCurrentLine()`. On `PatternEnded` it
   sends `ChangePositions(c)` and, unless finished, calls `Pattern_PlayCurrentLine()` again.
   Then it calls `SetAyumiParams`.
5. Runs `Process()` and `RemoveDC()` on each chip and sums them. It divides by 1.2 when a third
   chip is present, and by 1.2 again when a second chip is present. It clamps to ±1.6 and
   writes `(short)Math.Round(x * 0x4FFF)`. There is no global volume.

## Quirks the C++ port must reproduce (they are in the golden data)

* **Export drops one frame per 4096-frame block.** `FillBuffer` sets `RealBufferSize = i`
  *after* writing frame `i`, and `CreateWaveAyumi` writes `FrameBytes * RealBufferSize`. Each
  full block therefore contributes 4095 frames: frame 4095 is synthesized (the Ayumi state
  advances) but never written. The last block loses its last frame the same way.
* `SetAyumiRegisters`/`SetAyumiParams` build the envelope-enable bit differently per channel:
  channel A uses `AmplitudeA >> 4`, while B and C use `(AmplitudeX >> 4) & 1`.
* `VTM2TextFile` writes `Colors=` with a non-interpolated literal: every entry except the last
  is the text `${vtm.Positions.Colors[i]},`.
* `Math.Round` uses banker's rounding (`MidpointRounding.ToEven`). In C++ use
  `std::nearbyint`/`rint` with the default rounding mode, not `std::round`. Conversions after
  that are `(short)` / `(int)` truncations of an already-rounded double.
* Live: `InitForAllTypes(true)` runs before `SetAYFreq`. `ResetAYChipEmulation` therefore
  seeds `Tik.Re` with `DelayInTiks` for 1750000 Hz, and the module's ChipFreq only applies from
  the next tick. This matters only when ChipFreq ≠ 1750000.
* Live: `SetDefault` forces `EmulatingChip = YM`, whatever the user's chip setting is.

## How the UI prompts were answered

* **AppEvents dispatcher.** `AppEvents.IsOnUIThread = () => true` makes every `SendEvent` call
  the `Dispatcher` synchronously on the calling thread. Nothing is queued, and nothing blocks on
  `ManualResetEventSlim`. The handler (step 0) answers every event.
* **MessageBox.** YesNo prompts get Yes (6); everything else gets OK (1). In practice the only
  YesNo prompt is the PT3 TurboSound import question, and Yes is its default button. Other
  message boxes are loader error reports; they are recorded in `uiPrompts` in the manifest, and
  the load is marked `rejected`.
* **FXM parameters dialog.** The `FxmParamsEventArgs` computed by `FXM2VTM` are kept
  unchanged, which is what pressing OK without editing does. The values are recorded in
  `uiPrompts`.
* **Export UI events** (`SetFromAndToPosition`, `RestartPlayingPosition`, `ChangePositions`)
  are re-implemented from `ChildForm` as shown above. The window state they read (positions
  grid selection, `PositionIndex`) is emulated: there is no selection, every window
  `PositionIndex` starts at 0, and the lead window is chip 0.

## Nondeterminism found, and how it was neutralised

| Source | Effect in the app | Here |
|---|---|---|
| Audio threads (`AudioCommandThread`, `WOThread`) and OpenAL pacing (`WaitForOpenALBuffers` uses `DateTime.UtcNow`, `Thread.Sleep`) | timing only; the sample stream is a sequence of `AY.MakeBuffer` calls | OpenAL and threads removed; `MakeBuffer` called back to back on one thread |
| `AY.SongClock` / `_nextPlayUs` (Stopwatch) | only timestamps on `RegisterEvent`; no audio effect | no subscribers; ignored |
| **Export race:** `RestartPlayingPosition` → `WaveOutAPI.UnResetPlaying()` is posted to the audio command thread. If it runs while `CreateWaveAyumi` still has `HasReset = true`, `ResetOpenALBuffers` calls `AY.MakeBuffer` three times on the old play buffers (advancing the shared player state) and makes AL calls with no context | the exported WAV can depend on thread timing | `UnResetPlaying` is not called (headless handler) |
| `AppEvents.SendEvent` off the UI thread queues and blocks until a UI timer drains the queue | deadlock without a UI | inline dispatch (`IsOnUIThread = () => true`) |
| `AY.SetDefault` only re-creates `SoundChip[i]` for `i < AY.ChipCount` (the *previous* count), so a 3-chip module played after a 1-chip one inherits stale `SoundChip[1..2]` state | depends on what was played before | `AY.ChipCount = 3` before `SetDefault`; one process per module; fresh load for each render |
| `VTM2TextFile` decides between 16 and 32 ornaments using the static `VTModule.VTM`, not its `vtm` argument | depends on the last `Module_SetPointer` | `Module_SetPointer(chips[i], i)` right before each dump |
| `VTM2TextFile(append: true)` opens with `FileMode.OpenOrCreate` and doesn't seek, so the app's TurboSound save **overwrites the beginning** of the file instead of appending | corrupt combined file | each chip written to its own fresh file (`.1/.2/.3.vt2`) |
| Live: when the song ends mid-buffer, the rest of that rotating OpenAL buffer still holds stale samples from 3 buffers earlier, and they are played | garbage tail | only the `BufferPosition` frames actually produced are emitted |
| Export uses the global `AY.AYFreq`, whatever the last played or selected module left behind | depends on history | `AY.SetAYFreq(chips[0].ChipFreq)` before export |
| Culture-dependent formatting | possible differences between locales | `InvariantGlobalization = true` |
| `Helpers.CastToStruct<FLS>` / `<GTR>` marshal a ~64 KB struct from a shorter array (out-of-bounds native read) | undefined; can crash the process | loaded in an isolated process and recorded as `crash` (see below) |

The run was checked for repeatability: two consecutive full runs produced an identical
`manifest.json`, so every vt2 and PCM hash matched.

## Failures

Loader failures are listed in `manifest.json` under `failedFiles`, with a reason in each
module's `loader`/`error` fields:

* `rejected`: `WaveOutAPI.LoadTrackerModule` returned false. The loader's MessageBox text is in
  `uiPrompts`.
* `crash`: the child process died. The cases seen are `Fatal error. Internal CLR error
  (0x80131506)` / exit code 0xC0000005 in `FLS2VTM`/`GTR2VTM` → `Helpers.CastToStruct<FLS|GTR>`
  → `Marshal.PtrToStructure`. A fixed ~64 KB struct is marshalled from a shorter byte array.
  The app would crash the same way.
* `exception`: a managed exception, with its message.

### Results of the last run (2026-12-11)

96 files processed: **92 ok, 4 failed**.

* 75 single-chip modules and 17 TurboSound modules (2 chips each; none of the test files has 3).
* `Flash Tracker/Beratron.fls`, `Flash Tracker/Floppys.fls`: `crash` (CastToStruct<FLS>)
* `Global Tracker/HYMN.gtr`: `crash` (CastToStruct<GTR>)
* `Turbo-Sound/BallQuest2 ver 001.vt2`: `rejected` ("Text Module Loader Error: Error in Line 2")
* `Fuxoft AY Language/View_To_A_Kill.ay` loads: `ZXModule` treats it as FXM.
* Prompts answered: the FXM dialog (3 files), and the PT3 TurboSound question for
  `Turbo-Sound/smvenuTS.pt3` (answered Yes).
* Songs shorter than 20 s with looping off: `Vortex Tracker II/1stVTII.pt3` (live 130056 /
  export 130025 frames) and `Vortex Tracker II/EnvTest.pt3` (578028 / 577887 frames).
