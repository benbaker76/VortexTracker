// GoldenGen - produce reference ("golden") outputs from the C# LibVT so the C++ port
// (libvt / vtcli) can be checked byte for byte.
//
// For every file under <TestModules> (recursive):
//   1. load it exactly as the app does (WaveOutAPI.LoadTrackerModule + ChildForm post-load fixups)
//   2. dump each chip module with VTModule.VTM2TextFile
//   3. render PCM through
//        a) the live-playback path (AY.MakeBuffer -> AY.Synthesizer_Ayumi), OpenAL removed
//        b) the WAV export path    (WaveAyumi.CreateWaveAyumi -> WaveAyumi.FillBuffer)
//   4. write manifest.json with sha256 of everything.
//
// See ../README.md for the exact call sequence (that file is the spec for the C++ side).

using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using LibVT;
using VtMain = LibVT.Main;

namespace GoldenGen
{
    internal static class Program
    {
        // ---- fixed render settings -------------------------------------------------------
        const int SampleRate = 44100;
        const int Channels = 2;
        const int Bits = 16;
        const int FrameBytes = Channels * Bits / 8;
        const int TracksCursorXLeft = 3;          // MainForm default (DecBaseLinesOn = false)
        const int ExportWallClockLimitSec = 600;  // safety net only; never hit in practice

        static int Seconds = 20;
        static int MaxFrames => Seconds * SampleRate;

        // ---- headless UI state -----------------------------------------------------------
        static readonly List<string> UiLog = new();
        // Emulation of the bits of ChildForm state that WaveAyumi export reads via events.
        static readonly int[] WindowPositionIndex = new int[3];
        static Stopwatch ExportClock = new();

        static readonly JsonSerializerOptions JsonOpts = new()
        {
            WriteIndented = true,
            DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
            Encoder = System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping,
        };

        static int Main(string[] args)
        {
            if (args.Length >= 1 && args[0] == "--one")
                return RunOne(args);

            if (args.Length < 3)
            {
                Console.Error.WriteLine("usage: GoldenGen <TestModulesDir> <outDir> <manifest.json> [seconds=20] [filter-substring]");
                return 2;
            }

            string dataDir = Path.GetFullPath(args[0]);
            string outDir = Path.GetFullPath(args[1]);
            string manifestPath = Path.GetFullPath(args[2]);
            if (args.Length > 3) Seconds = int.Parse(args[3]);
            string filter = args.Length > 4 ? args[4] : null;

            var files = Directory.EnumerateFiles(dataDir, "*", SearchOption.AllDirectories)
                .Select(f => Path.GetRelativePath(dataDir, f).Replace('\\', '/'))
                .Where(r => filter == null || r.Contains(filter, StringComparison.OrdinalIgnoreCase))
                .OrderBy(r => r, StringComparer.Ordinal)
                .ToList();

            var entries = new List<ModuleEntry>();
            int ok = 0, failed = 0;
            string dll = typeof(Program).Assembly.Location;
            string tmpJson = Path.Combine(outDir, ".entry.json");
            Directory.CreateDirectory(outDir);

            // Each module runs in its own process: LibVT keeps lots of static state, and some
            // loaders can kill the runtime (e.g. FLS2VTM -> Marshal.PtrToStructure over-read
            // -> "Fatal error. Internal CLR error"), which cannot be caught in-process.
            foreach (string rel in files)
            {
                Console.Write($"{rel} ... ");
                if (File.Exists(tmpJson)) File.Delete(tmpJson);

                var psi = new ProcessStartInfo(Environment.ProcessPath)
                {
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    UseShellExecute = false,
                };
                psi.ArgumentList.Add(dll);
                foreach (var a in new[] { "--one", dataDir, outDir, rel, Seconds.ToString(), tmpJson })
                    psi.ArgumentList.Add(a);

                using var p = Process.Start(psi);
                var stdoutTask = p.StandardOutput.ReadToEndAsync();
                var stderrTask = p.StandardError.ReadToEndAsync();
                p.WaitForExit();
                string stdout = stdoutTask.Result, stderr = stderrTask.Result;

                ModuleEntry entry;
                if (p.ExitCode == 0 && File.Exists(tmpJson))
                    entry = JsonSerializer.Deserialize<ModuleEntry>(File.ReadAllText(tmpJson), JsonOpts);
                else
                {
                    string full = Path.Combine(dataDir, rel.Replace('/', Path.DirectorySeparatorChar));
                    string firstLines = string.Join(" | ", (stdout + stderr).Split('\n', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries).Take(6));
                    entry = new ModuleEntry
                    {
                        Path = rel, Bytes = new FileInfo(full).Length, Sha256 = Sha(full),
                        Loader = "crash",
                        Error = $"process exit code 0x{p.ExitCode:X8}: {firstLines}",
                    };
                }
                entries.Add(entry);

                if (entry.Loader == "ok" && entry.Error == null) { ok++; Console.WriteLine($"ok ({entry.ChipCount} chip)"); }
                else { failed++; Console.WriteLine($"FAILED: {entry.Loader}: {entry.Error}"); }
            }
            if (File.Exists(tmpJson)) File.Delete(tmpJson);

            var manifest = new Manifest
            {
                Generator = "tools/golden/GoldenGen",
                Settings = Settings.Describe(),
                Processed = files.Count,
                Succeeded = ok,
                Failed = failed,
                FailedFiles = entries.Where(e => !(e.Loader == "ok" && e.Error == null)).Select(e => e.Path).ToList(),
                Modules = entries,
            };

            string json = JsonSerializer.Serialize(manifest, JsonOpts).Replace("\r\n", "\n") + "\n";
            File.WriteAllText(manifestPath, json, new UTF8Encoding(false));

            Console.WriteLine($"processed={files.Count} ok={ok} failed={failed}");
            foreach (var f in manifest.FailedFiles) Console.WriteLine($"  failed: {f}");
            return 0;
        }

        // --one <dataDir> <outDir> <rel> <seconds> <entry.json>
        static int RunOne(string[] args)
        {
            string dataDir = args[1], outDir = args[2], rel = args[3];
            Seconds = int.Parse(args[4]);
            string jsonOut = args[5];

            InstallHeadlessUi();

            string full = Path.Combine(dataDir, rel.Replace('/', Path.DirectorySeparatorChar));
            string outBase = Path.Combine(outDir, rel.Replace('/', Path.DirectorySeparatorChar));
            Directory.CreateDirectory(Path.GetDirectoryName(outBase));

            var entry = new ModuleEntry { Path = rel, Bytes = new FileInfo(full).Length, Sha256 = Sha(full) };
            try
            {
                ProcessModule(full, outBase, outDir, entry);
            }
            catch (Exception ex)
            {
                entry.Loader = entry.Loader ?? "exception";
                entry.Error = $"{ex.GetType().Name}: {ex.Message}";
            }
            File.WriteAllText(jsonOut, JsonSerializer.Serialize(entry, JsonOpts));
            return 0;
        }

        // =====================================================================================
        // Global settings (applied once per module, before load)
        // =====================================================================================
        static class Settings
        {
            public static void ApplyGlobals()
            {
                // LibVT defaults, made explicit (MainForm.ReadConfig may override these from VT.ini).
                VTModule.FeaturesLevel = FeaturesLevel.VTII_PT36;
                VTModule.DetectFeaturesLevel = true;
                VTModule.VortexModuleHeader = true;
                VTModule.DetectModuleHeader = true;
                VTModule.UnlimitedDelay = false;
                VtMain.NoteTableOnLoad = 0;
                VtMain.DefaultChipFreq = 1750000;
                VtMain.DefaultIntFreq = 48828;
                VtMain.ManualChipFreq = 0;
                VtMain.GlobalVolume = 56;
                VtMain.GlobalVolumeMax = 64;
                VtMain.ChanAllocIndex = 1;      // ABC; non-zero so export doesn't send SetChannelsAllocation
                VtMain.Panoram[0] = 64; VtMain.Panoram[1] = 128; VtMain.Panoram[2] = 192;
                VtMain.LoopAllAllowed = false;
                VtMain.MoveBetweenPatterns = true;
                VtMain.EnvelopeAsNote = false;
                VtMain.DecBaseLinesOn = false;
                VtMain.DecBaseNoiseOn = false;
                VtMain.VTExit = false;
                AY.RenderEngine = 2;          // Ayumi (app default, LibVT default)
                AY.DCType = 1;
                AY.DCCutOff = 3;
                AY.LoopAllowed = false;
                AY.PlayingModuleCount = 0;
                WaveOutAPI.IsPlaying = false;
                WaveOutAPI.HasReset = false;
                WaveOutAPI.ExportStarted = false;
                WaveOutAPI.ExportFinished = false;
                WaveOutAPI.ExportLoops = 0;
            }

            public static Dictionary<string, object> Describe() => new()
            {
                ["sampleRate"] = SampleRate,
                ["channels"] = Channels,
                ["bitsPerSample"] = Bits,
                ["seconds"] = Seconds,
                ["maxFrames"] = Seconds * SampleRate,
                ["pcmFormat"] = "raw s16le interleaved L,R (no header)",
                ["vt2Encoding"] = "UTF-8 (no BOM), CRLF line endings (StreamWriter on Windows)",
                ["tracksCursorXLeft"] = TracksCursorXLeft,
                ["FeaturesLevel"] = "VTII_PT36 (1)",
                ["DetectFeaturesLevel"] = true,
                ["VortexModuleHeader"] = true,
                ["DetectModuleHeader"] = true,
                ["NoteTableOnLoad"] = 0,
                ["DefaultChipFreq"] = 1750000,
                ["DefaultIntFreq"] = 48828,
                ["live"] = new Dictionary<string, object>
                {
                    ["path"] = "AY.MakeBuffer -> AY.FrameSynthesizer -> AY.Synthesizer_Ayumi",
                    ["RenderEngine"] = 2,
                    ["EmulatingChip"] = "YM (forced by AY.SetDefault)",
                    ["FilterEnabled"] = "true, FilterLength 32 (set by SetDefault; unused by RenderEngine 2)",
                    ["DCType"] = 1,
                    ["DCCutOff"] = 3,
                    ["GlobalVolume"] = "56/64",
                    ["Panoram"] = "64,128,192 (ABC)",
                    ["BufferLengthMs"] = 100,
                    ["BufferLengthFrames"] = 4410,
                    ["LoopAllowed"] = false,
                    ["AYFreq/IntFreq"] = "from chip-0 module (AY.SetAYFreq(vtm.ChipFreq); AY.SetIntFreq(vtm.IntFreq))",
                },
                ["export"] = new Dictionary<string, object>
                {
                    ["path"] = "WaveAyumi.CreateWaveAyumi -> WaveAyumi.FillBuffer",
                    ["IsYm"] = true,
                    ["ExportSelected(PlayAll)"] = true,
                    ["ExportSeparate"] = false,
                    ["ExportLoops"] = 0,
                    ["IsrStep"] = "vtm[0].IntFreq / 1000.0 / 44100",
                    ["DCType"] = 1,
                    ["DCCutoff"] = "not set (Ayumi default)",
                    ["AYFreq"] = "AY.AYFreq after AY.SetAYFreq(vtm[0].ChipFreq)",
                    ["LoopAllowed"] = false,
                    ["note"] = "WAV header (44 bytes) stripped; PCM truncated to maxFrames",
                },
            };
        }

        // =====================================================================================
        // Headless UI: answer every AppEvents.SendEvent synchronously on the calling thread.
        // =====================================================================================
        static void InstallHeadlessUi()
        {
            AppEvents.IsOnUIThread = () => true;   // never queue + block; always dispatch inline
            AppEvents.Dispatcher = e =>
            {
                switch (e.EventType)
                {
                    case EventType.MessageBox:
                        {
                            var buttons = (MyMessageBoxButtons)e.Params[2];
                            // MessageBox default button: YesNo -> Yes (6), otherwise OK (1).
                            bool yesNo = buttons == MyMessageBoxButtons.YesNo || buttons == MyMessageBoxButtons.YesNoCancel;
                            e.Result = yesNo ? 6 : 1;
                            UiLog.Add($"MessageBox[{e.Params[1]}]: {e.Params[0]} -> {(yesNo ? "Yes" : "OK")}");
                            break;
                        }
                    case EventType.FXMDialog:
                        {
                            // Equivalent to pressing OK in FxmParamsForm without editing: keep the
                            // values FXM2VTM computed.
                            var a = (FxmParamsEventArgs)e.Params[0];
                            UiLog.Add($"FXMDialog: Length={a.Length} LoopInterrupt={a.LoopInterrupt} InitialTempo={a.InitialTempo} PatternSize={a.PatternSize} GlobalTranspose={a.GlobalTranspose} AmadAndSix={a.AmadAndSix} -> OK (unchanged)");
                            break;
                        }

                    // ---- WaveAyumi export support (ChildForm static helpers, headless) ----
                    case EventType.SetFromAndToPosition:
                        // ChildForm.SetFromAndToPosition, PlayAll branch, LeadWindow = PlayingWindow[0]
                        WaveAyumi.FromPosition = 0;
                        WaveAyumi.ToPosition = AY.PlayingModule[0].Positions.Length - 1;
                        WaveAyumi.PositionCount = WaveAyumi.ToPosition - WaveAyumi.FromPosition + 1;
                        break;
                    case EventType.RestartPlayingPosition:
                        RestartPlayingPosition((int)e.Params[0]);
                        break;
                    case EventType.ChangePositions:
                        ChangePositions((int)e.Params[0]);
                        break;
                    case EventType.DoEvents:
                    case EventType.ProgressBar:
                        if (WaveOutAPI.ExportStarted && ExportClock.Elapsed.TotalSeconds > ExportWallClockLimitSec)
                            VtMain.VTExit = true;   // abort CreateWaveAyumi (safety net)
                        break;

                    // Pure UI notifications: nothing to do headlessly.
                    case EventType.SetControlsForExport:
                    case EventType.SetChannelsAllocation:
                    case EventType.SetChildPositions:
                    case EventType.RedrawTracks:
                    case EventType.PlayingOff:
                    case EventType.FinalizeWO:
                    case EventType.UpdatePerformanceStats:
                        break;

                    default:
                        UiLog.Add($"unhandled event {e.EventType}");
                        break;
                }
                e.Complete();
            };
        }

        // ChildForm.RestartPlayingPosition(position) on the lead window (chip 0), which calls
        // RerollToPos(position, 0) and then WaveOutAPI.UnResetPlaying(). The latter is NOT called
        // here: in the app it is posted to the audio command thread and races with the export
        // (see README "Nondeterminism").
        static void RestartPlayingPosition(int position)
        {
            if (!WaveOutAPI.IsPlaying || AY.PlayMode == PlayModes.PlayLine) return;
            VTM vtm = AY.PlayingModule[0];
            if (position > vtm.Positions.Length - 1) return;

            // RerollToPos(position, 0)
            WaveOutAPI.InitForAllTypes(true);
            VTModule.Module_SetPointer(vtm, 0);
            VTModule.Module_SetDelay((sbyte)vtm.InitialDelay);
            VTModule.Module_SetCurrentPosition(0);
            if (position > 0)
            {
                PlayLineResult r;
                do r = VTModule.Module_PlayCurrentLine();
                while (r != PlayLineResult.AllPatternsEnded && VTModule.PlayArgs[0].PositionIndex != position);
                WaveOutAPI.LineReady = true;
            }
            for (int i = 1; i < AY.ChipCount; i++)
                RerollToInt(VTModule.PlayArgs[0].IntCount, i);
        }

        // ChildForm.RerollToInt
        static void RerollToInt(int intIndex, int chip)
        {
            VTM vtm = AY.PlayingModule[chip];
            VTModule.Module_SetPointer(vtm, chip);
            VTModule.Module_SetDelay((sbyte)vtm.InitialDelay);
            VTModule.Module_SetCurrentPosition(0);
            if (intIndex > 0)
            {
                do
                {
                    if (VTModule.Module_PlayCurrentLine() == PlayLineResult.AllPatternsEnded)
                    {
                        // MdiChildren.Length is the number of chip windows of this module
                        if (!AY.LoopAllowed && (!VtMain.LoopAllAllowed || AY.ChipCount != 1))
                        {
                            AY.RealEnd[chip] = true;
                            AY.SoundChip[chip].SetAmplitudeA(0);
                            AY.SoundChip[chip].SetAmplitudeB(0);
                            AY.SoundChip[chip].SetAmplitudeC(0);
                        }
                    }
                }
                while (VTModule.PlayArgs[chip].IntCount < intIndex && !AY.RealEnd[chip]);
                WaveOutAPI.LineReady = true;
            }
        }

        // ChildForm.ChangePositions(PlayingWindow[chip]); LeadWindow == PlayingWindow[0].
        static void ChangePositions(int chip)
        {
            VTM vtm = AY.PlayingModule[chip];
            int ci = VTModule.ChipIndex;   // == chip (FillBuffer called Module_SetPointer(.., chip))
            if (chip != 0)
            {
                if (WindowPositionIndex[chip] >= vtm.Positions.Length - 1)
                    VTModule.Module_SetCurrentPosition(vtm.Positions.Loop);
                else
                    VTModule.Module_SetCurrentPosition(VTModule.PlayArgs[ci].PositionIndex + 1);
                WindowPositionIndex[chip] = VTModule.PlayArgs[ci].PositionIndex;
                return;
            }

            if (VTModule.PlayArgs[ci].PositionIndex == WaveAyumi.ToPosition)
            {
                if (WaveAyumi.PlayAll)
                    VTModule.Module_SetCurrentPosition(vtm.Positions.Loop);
                else
                    VTModule.Module_SetCurrentPosition(WaveAyumi.FromPosition);

                if (WaveOutAPI.ExportLoops > 0)
                    WaveOutAPI.ExportLoops--;
                else
                    WaveOutAPI.ExportFinished = true;
            }
            else
                VTModule.Module_SetCurrentPosition(VTModule.PlayArgs[ci].PositionIndex + 1);

            WindowPositionIndex[0] = VTModule.PlayArgs[ci].PositionIndex;
        }

        // =====================================================================================
        // Loading (MainForm.OpenFile loop + ChildForm.LoadTrackerModule)
        // =====================================================================================
        static bool LoadLikeApp(string path, out VTM[] mods, out int cnt)
        {
            Settings.ApplyGlobals();

            VTM vtm = null, vtm2 = null, vtm3 = null;
            cnt = 0;
            mods = null;

            // MainForm: for i in 0..2 { child = new ChildForm (VTM = new VTM()); child.LoadTrackerModule(file, i, ...); if (i+1 >= numb) break; }
            var chips = new List<VTM>();
            for (int iter = 0; iter < 3; iter++)
            {
                VTM childVtm = new VTM();   // ChildForm.ChildWin_Load: VTM = new VTM()
                bool r = WaveOutAPI.LoadTrackerModule(path, iter, ref cnt, ref childVtm, ref vtm2, ref vtm3);
                if (!r) return false;
                chips.Add(childVtm);
                if (iter == 0) vtm = childVtm;
                if (iter + 1 >= cnt) break;
            }

            // ChildForm.LoadTrackerModule post-load normalisation (affects VTM2TextFile/IsOrnamentEmpty).
            foreach (VTM m in chips)
            {
                for (int i = 1; i < 32; i++)
                {
                    if (m.Samples[i] == null) continue;
                    m.Samples[i].Enabled = true;
                    for (int j = m.Samples[i].Length; j < VTModule.MaxSampleLength; j++)
                        m.Samples[i].Ticks[j] = new SampleTick();
                }
                for (int i = 1; i < 32; i++)
                {
                    if (m.Ornaments[i] == null) continue;
                    for (int j = m.Ornaments[i].Length; j < VTModule.MaxOrnamentLength; j++)
                        m.Ornaments[i].Offsets[j] = 0;
                }
            }

            mods = chips.ToArray();
            return true;
        }

        // =====================================================================================
        // Per-module processing
        // =====================================================================================
        static void ProcessModule(string full, string outBase, string outDir, ModuleEntry entry)
        {
            UiLog.Clear();

            // ---------- load ----------
            bool loaded;
            VTM[] mods;
            int cnt;
            try { loaded = LoadLikeApp(full, out mods, out cnt); }
            catch (Exception ex)
            {
                entry.Loader = "exception";
                entry.Error = $"{ex.GetType().Name}: {ex.Message}";
                entry.UiPrompts = UiLog.ToList();
                return;
            }
            entry.UiPrompts = UiLog.Count > 0 ? UiLog.ToList() : null;
            if (!loaded)
            {
                entry.Loader = "rejected";
                entry.Error = "WaveOutAPI.LoadTrackerModule returned false";
                return;
            }
            entry.Loader = "ok";
            entry.ChipCount = mods.Length;
            entry.LoaderChipCount = cnt;
            entry.Chips = mods.Select(m => new ChipInfo
            {
                ChipFreq = m.ChipFreq,
                IntFreq = m.IntFreq,
                FeaturesLevel = (int)m.FeaturesLevel,
                NoteTable = (int)m.NoteTable,
                InitialDelay = m.InitialDelay,
                Positions = m.Positions.Length,
                Loop = m.Positions.Loop,
                HasHeader = m.HasHeader,
            }).ToList();

            // ---------- vt2 dump ----------
            entry.Vt2 = new List<FileHash>();
            for (int i = 0; i < mods.Length; i++)
            {
                string name = mods.Length == 1 ? outBase + ".vt2" : $"{outBase}.{i + 1}.vt2";
                if (File.Exists(name)) File.Delete(name);
                // VTM2TextFile's 16/32-ornament check reads the static VTModule.VTM, not its argument;
                // point it at the module being written.
                VTModule.Module_SetPointer(mods[i], i);
                VTModule.VTM2TextFile(name, mods[i], i > 0, TracksCursorXLeft);
                entry.Vt2.Add(Hash(name, outDir));
            }

            // ---------- live render (fresh load) ----------
            entry.Pcm = new List<PcmInfo>();
            try
            {
                LoadLikeApp(full, out var liveMods, out _);
                string pcm = outBase + ".live.pcm";
                var info = RenderLive(liveMods, pcm);
                info.Kind = "live";
                FillHash(info, pcm, outDir);
                entry.Pcm.Add(info);
            }
            catch (Exception ex)
            {
                entry.Error = $"live: {ex.GetType().Name}: {ex.Message}";
            }

            // ---------- export render (fresh load) ----------
            try
            {
                LoadLikeApp(full, out var expMods, out _);
                string pcm = outBase + ".export.pcm";
                var info = RenderExport(expMods, outBase, pcm);
                info.Kind = "export";
                FillHash(info, pcm, outDir);
                entry.Pcm.Add(info);
            }
            catch (Exception ex)
            {
                entry.Error = (entry.Error == null ? "" : entry.Error + "; ") + $"export: {ex.GetType().Name}: {ex.Message}";
            }
        }

        // ---------------------------------------------------------------------------------
        // Live path: WaveOutAPI.ExecuteCommand(PlayModule) = ApplyPlayContext + InitForAllTypes(true)
        // + StartWOThreadInternal, with every OpenAL call removed; then AY.MakeBuffer is called
        // back to back exactly like ResetOpenALBuffers/WOThreadFunc do.
        // ---------------------------------------------------------------------------------
        static PcmInfo RenderLive(VTM[] mods, string pcmPath)
        {
            int chipCount = mods.Length;

            // ApplyPlayContext
            AY.ChipCount = VTModule.MaxSoundChipCount;   // so SetDefault re-creates all 3 SoundChips
            AY.SetDefault(AY.SampleRateDefault, AY.NumberOfChannelsDefault, AY.SampleBitDefault);
            AY.SetSampleRate(SampleRate);
            AY.SetBitRate(Bits);
            AY.SetNChans(Channels);
            AY.SetBuffers(WaveOutAPI.BufferLengthMsDefault, WaveOutAPI.BufferCountDefault);

            AY.ChipCount = chipCount;
            AY.LoopAllowed = false;
            AY.ActiveModule = mods[0];
            for (int i = 0; i < 3; i++) AY.PlayingModule[i] = i < chipCount ? mods[i] : null;

            AY.PlayMode = PlayModes.PlayModule;
            for (int i = 0; i < AY.ChipCount; i++)
            {
                VTModule.Module_SetPointer(AY.PlayingModule[i], i);
                VTModule.Module_SetDelay((sbyte)AY.PlayingModule[i].InitialDelay);
                VTModule.Module_SetCurrentPosition(0);
            }

            WaveOutAPI.InitForAllTypes(true);

            // StartWOThreadInternal (minus OpenAL / thread)
            AY.SetAYFreq(AY.ActiveModule.ChipFreq);
            AY.SetIntFreq(AY.ActiveModule.IntFreq);
            WaveOutAPI.ExportStarted = false;
            int samplesPerBuffer = (WaveOutAPI.SampleRate * WaveOutAPI.BufferLengthMs) / 1000;
            WaveOutAPI.BufferLength = samplesPerBuffer;
            WaveOutAPI.BufferPosition = samplesPerBuffer;
            for (int i = 0; i < 3; i++) AY.AyumiChip[i] = null;
            for (int i = 0; i < AY.ChipCount; i++)
            {
                AY.AyumiChip[i] = new Ayumi();
                AY.AyumiChip[i].Configure(AY.EmulatingChip == ChipType.YM, AY.AYFreq, WaveOutAPI.SampleRate, AY.DCType);
                AY.AyumiChip[i].SetDCCutoff(AY.DCCutOff);
                AY.AyumiChip[i].SetPan(0, VtMain.Panoram[0] / 255.0, false);
                AY.AyumiChip[i].SetPan(1, VtMain.Panoram[1] / 255.0, false);
                AY.AyumiChip[i].SetPan(2, VtMain.Panoram[2] / 255.0, false);
            }
            WaveOutAPI.HasReset = false;
            // NB: WaveOutAPI.IsPlaying deliberately left false (only gates StopPlaying/UnlimitedDelay).

            var info = new PcmInfo
            {
                AyFreq = AY.AYFreq,
                IntFreq = WaveOutAPI.InterruptFreq,
                EmulatingChip = AY.EmulatingChip.ToString(),
                RenderEngine = AY.RenderEngine,
                Synthesizer = AY.Synthesizer?.Method.Name,
                FilterEnabled = AY.FilterEnabled,
                FilterLength = AY.FilterLength,
                DelayInTiks = AY.DelayInTiks,
                AYTiksInInterrupt = (int)AY.AYTiksInInterrupt,
                BufferFrames = samplesPerBuffer,
            };

            byte[] buf = new byte[samplesPerBuffer * FrameBytes];
            int frames = 0;
            using (var fs = new FileStream(pcmPath, FileMode.Create, FileAccess.Write))
            {
                while (frames < MaxFrames)
                {
                    AY.MakeBuffer(buf);
                    int n = WaveOutAPI.BufferPosition;       // frames actually produced by this call
                    int take = Math.Min(n, MaxFrames - frames);
                    fs.Write(buf, 0, take * FrameBytes);
                    frames += take;
                    if (AY.RealEndAll) { info.EndedNaturally = true; break; }
                    if (n < samplesPerBuffer) throw new InvalidOperationException($"short buffer ({n}) without RealEndAll");
                }
            }
            info.Frames = frames;
            for (int i = 0; i < 3; i++) AY.AyumiChip[i] = null;
            return info;
        }

        // ---------------------------------------------------------------------------------
        // Export path: ChildForm.ExportToWavFile with default ExportWavOptionsForm values,
        // then WaveAyumi.CreateWaveAyumi unchanged.
        // ---------------------------------------------------------------------------------
        static PcmInfo RenderExport(VTM[] mods, string outBase, string pcmPath)
        {
            int chipCount = mods.Length;

            // Same AY global state as after a live play of this module (see README).
            AY.ChipCount = VTModule.MaxSoundChipCount;
            AY.SetDefault(AY.SampleRateDefault, AY.NumberOfChannelsDefault, AY.SampleBitDefault);
            AY.SetSampleRate(SampleRate);
            AY.SetBitRate(Bits);
            AY.SetNChans(Channels);
            AY.SetBuffers(WaveOutAPI.BufferLengthMsDefault, WaveOutAPI.BufferCountDefault);
            AY.ChipCount = chipCount;
            AY.LoopAllowed = false;
            AY.ActiveModule = mods[0];
            for (int i = 0; i < 3; i++) AY.PlayingModule[i] = i < chipCount ? mods[i] : null;
            AY.SetAYFreq(mods[0].ChipFreq);
            AY.SetIntFreq(mods[0].IntFreq);

            // ChildForm.ExportToWavFile (ExportWavOptionsForm defaults: 44100 / 16 bit / stereo / YM / 0 repeats)
            WaveAyumi.IsYm = true;
            WaveAyumi.SampleRate = SampleRate;
            WaveAyumi.BitRate = Bits;
            WaveAyumi.NumChannels = Channels;
            WaveAyumi.ExportSelected = true;     // -> PlayAll: whole song, From=0, To=len-1
            WaveAyumi.ExportSeparate = false;
            WaveAyumi.IsrStep = (mods[0].IntFreq / 1000.0) / SampleRate;
            WaveOutAPI.ExportLoops = 0;
            Array.Clear(WindowPositionIndex);

            string wav = outBase + ".export.tmp.wav";
            ExportClock = Stopwatch.StartNew();
            VtMain.VTExit = false;
            WaveAyumi.CreateWaveAyumi(wav);
            bool aborted = VtMain.VTExit;
            VtMain.VTExit = false;
            if (aborted || !File.Exists(wav))
                throw new TimeoutException("CreateWaveAyumi aborted (wall-clock limit)");

            byte[] all = File.ReadAllBytes(wav);
            File.Delete(wav);
            int totalFrames = (all.Length - 44) / FrameBytes;
            int frames = Math.Min(totalFrames, MaxFrames);
            using (var fs = new FileStream(pcmPath, FileMode.Create, FileAccess.Write))
                fs.Write(all, 44, frames * FrameBytes);

            return new PcmInfo
            {
                Frames = frames,
                FullSongFrames = totalFrames,
                EndedNaturally = totalFrames <= MaxFrames,
                AyFreq = AY.AYFreq,
                IntFreq = mods[0].IntFreq,
                EmulatingChip = "YM (WaveAyumi.IsYm)",
                IsrStep = WaveAyumi.IsrStep,
            };
        }

        // =====================================================================================
        static string Sha(string path)
        {
            using var s = File.OpenRead(path);
            return Convert.ToHexString(SHA256.HashData(s)).ToLowerInvariant();
        }

        static FileHash Hash(string path, string outDir) => new()
        {
            File = Path.GetRelativePath(outDir, path).Replace('\\', '/'),
            Bytes = new FileInfo(path).Length,
            Sha256 = Sha(path),
        };

        static void FillHash(PcmInfo info, string path, string outDir)
        {
            var h = Hash(path, outDir);
            info.File = h.File; info.Bytes = h.Bytes; info.Sha256 = h.Sha256;
        }
    }

    // ---- manifest model ----------------------------------------------------------------------
    class Manifest
    {
        public string Generator { get; set; }
        public Dictionary<string, object> Settings { get; set; }
        public int Processed { get; set; }
        public int Succeeded { get; set; }
        public int Failed { get; set; }
        public List<string> FailedFiles { get; set; }
        public List<ModuleEntry> Modules { get; set; }
    }

    class ModuleEntry
    {
        public string Path { get; set; }
        public long Bytes { get; set; }
        public string Sha256 { get; set; }
        public string Loader { get; set; }
        public string Error { get; set; }
        public int ChipCount { get; set; }
        public int? LoaderChipCount { get; set; }
        public List<string> UiPrompts { get; set; }
        public List<ChipInfo> Chips { get; set; }
        public List<FileHash> Vt2 { get; set; }
        public List<PcmInfo> Pcm { get; set; }
    }

    class ChipInfo
    {
        public int ChipFreq { get; set; }
        public int IntFreq { get; set; }
        public int FeaturesLevel { get; set; }
        public int NoteTable { get; set; }
        public int InitialDelay { get; set; }
        public int Positions { get; set; }
        public int Loop { get; set; }
        public bool HasHeader { get; set; }
    }

    class FileHash
    {
        public string File { get; set; }
        public long Bytes { get; set; }
        public string Sha256 { get; set; }
    }

    class PcmInfo : FileHash
    {
        public string Kind { get; set; }
        public int Frames { get; set; }
        public int? FullSongFrames { get; set; }
        public bool EndedNaturally { get; set; }
        public int AyFreq { get; set; }
        public int IntFreq { get; set; }
        public string EmulatingChip { get; set; }
        public int? RenderEngine { get; set; }
        public string Synthesizer { get; set; }
        public bool? FilterEnabled { get; set; }
        public int? FilterLength { get; set; }
        public int? DelayInTiks { get; set; }
        public int? AYTiksInInterrupt { get; set; }
        public int? BufferFrames { get; set; }
        public double? IsrStep { get; set; }
    }
}
