#include "Settings.h"

#include <vt/AY.h>
#include <vt/IniFile.h>
#include <vt/Main.h>
#include <vt/VTModule.h>
#include <vt/WaveOutAPI.h>

#include <SDL3/SDL.h>

#ifdef __EMSCRIPTEN__
#include "platform/Web.h"
#endif

#include <algorithm>
#include <exception>
#include <filesystem>

std::string Settings::FilePath()
{
#ifdef __EMSCRIPTEN__
    return std::string(web::DataDir()) + "/VortexTracker.ini";  // /vortex, kept in IndexedDB
#endif
    char* dir = SDL_GetPrefPath("RustyPixels", "VortexTracker");
    std::string path = dir ? std::string(dir) + "VortexTracker.ini" : "VortexTracker.ini";
    SDL_free(dir);
    return path;
}

void Settings::Load()
{
    const std::string path = FilePath();
    if (!std::filesystem::exists(path))
        return;
    try {
        vt::IniFile ini(path);
        themeList.Read(ini);
        barsSpectrum = ini.GetValue<bool>("Visualizations", "Spectrum", barsSpectrum);
        barsVu = ini.GetValue<bool>("Visualizations", "VuMeters", barsVu);
        barsOpacity = std::clamp(ini.GetValue<int>("Visualizations", "SpectrumOpacity", barsOpacity), 10, 100);
        barsHeight = std::clamp(ini.GetValue<int>("Visualizations", "BarsHeight", barsHeight), 0, 1);
        barsColours = std::clamp(ini.GetValue<int>("Visualizations", "SpectrumColours", barsColours), 0, 1);
        textEffect = std::clamp(ini.GetValue<int>("Visualizations", "TextEffect", textEffect), 0, 2);
        textGlow = std::clamp(ini.GetValue<int>("Visualizations", "Glow", textGlow), 0, 100);
        textGlowWidth = std::clamp(ini.GetValue<int>("Visualizations", "GlowWidth", textGlowWidth), 10, 50);
        textGlowStroke = ini.GetValue<bool>("Visualizations", "GlowStroke", textGlowStroke);
        rainbowSpeed = std::clamp(ini.GetValue<int>("Visualizations", "RainbowSpeed", rainbowSpeed), 1, 50);
        for (const std::string& section : ini.EnumerateSections()) {
            if (section.rfind("Plugin.", 0) != 0 || section.size() <= 7)
                continue;
            auto& values = pluginSettings[section.substr(7)];
            for (const std::string& key : ini.EnumerateKeys(section))
                values[key] = ini.GetValue(section, key);
        }
        samplesUserDir = ini.GetValue("Files", "SamplesUserFolder", samplesUserDir);
        for (int i = 0; i < 3; i++)
            toolBars[i] = ini.GetValue<bool>("Interface", "ToolBar" + std::to_string(i), toolBars[i]);
        fileAssociations = ini.GetValue("Interface", "FileAssociations", fileAssociations);
        ornamentsUserDir = ini.GetValue("Files", "OrnamentsUserFolder", ornamentsUserDir);
        hotKeys.Read(ini);
        audioDevice = ini.GetValue("Audio", "Device", audioDevice);
        sampleRate = std::clamp(ini.GetValue<int>("Audio", "SampleRate", sampleRate), 8000, 192000);
        ym = ini.GetValue<bool>("Chip", "YM", ym);
        channelAllocation = std::clamp(ini.GetValue<int>("Chip", "Allocation", channelAllocation), 0, 6);
        globalVolume = std::clamp(ini.GetValue<int>("Chip", "Volume", globalVolume), 0, 64);
        face = ini.GetValue("Editor", "Face", face);
        fontSize = std::clamp(ini.GetValue<int>("Editor", "FontSize", fontSize), 12, 40);
        followPlay = ini.GetValue<bool>("Editor", "FollowPlay", followPlay);
        loopMode = std::clamp(ini.GetValue<int>("Editor", "LoopMode", loopMode), 0, 2);
        {
            auto& m = midiImport;
            m.chips = std::clamp(ini.GetValue<int>("MidiImport", "Chips", m.chips), 0, 3);
            m.rowsPerBeat = std::clamp(ini.GetValue<int>("MidiImport", "RowsPerBeat", m.rowsPerBeat), 0, 16);
            m.patternLength = std::clamp(ini.GetValue<int>("MidiImport", "PatternLength", m.patternLength), 0, 256);
            m.transpose = std::clamp(ini.GetValue<int>("MidiImport", "Transpose", m.transpose), -24, 24);
            m.arpeggioSpeed = std::clamp(ini.GetValue<int>("MidiImport", "ArpeggioSpeed", m.arpeggioSpeed), 1, 8);
            m.instruments = std::clamp(ini.GetValue<int>("MidiImport", "Instruments", m.instruments), 0, 2);
            m.balanceLevels = ini.GetValue<bool>("MidiImport", "BalanceLevels", m.balanceLevels);
            m.buzzBass = ini.GetValue<bool>("MidiImport", "BuzzBass", m.buzzBass);
            m.drumChannel = std::clamp(ini.GetValue<int>("MidiImport", "DrumChannel", m.drumChannel), 0, 16);
            m.tempoChanges = ini.GetValue<bool>("MidiImport", "TempoChanges", m.tempoChanges);
            m.velocity = ini.GetValue<bool>("MidiImport", "Velocity", m.velocity);
            m.noteOffs = ini.GetValue<bool>("MidiImport", "NoteOffs", m.noteOffs);
            m.arpeggios = ini.GetValue<bool>("MidiImport", "Arpeggios", m.arpeggios);
            m.pitchBend = ini.GetValue<bool>("MidiImport", "PitchBend", m.pitchBend);
            m.modWheel = ini.GetValue<bool>("MidiImport", "ModWheel", m.modWheel);
        }
        theme = ini.GetValue("Editor", "Theme", theme);
        plugins = ini.GetValue("Plugins", "Enabled", plugins);
        midiInput = ini.GetValue("MIDI", "Input", midiInput);
        midiOutput = ini.GetValue("MIDI", "Output", midiOutput);
        hardwareMode = std::clamp(ini.GetValue<int>("Hardware", "Mode", hardwareMode), 0, 2);
        serialPort = ini.GetValue("Hardware", "SerialPort", serialPort);
        deviceClock = ini.GetValue<int>("Hardware", "DeviceClock", deviceClock);
        decLines = ini.GetValue<bool>("Interface", "DecLines", decLines);
        decNoise = ini.GetValue<bool>("Interface", "DecNoise", decNoise);
        highlightSpeed = ini.GetValue<bool>("Interface", "HighlightSpeed", highlightSpeed);
        disableSeparators = ini.GetValue<bool>("Interface", "DisableSeparators", disableSeparators);
        disableHints = ini.GetValue<bool>("Interface", "DisableHints", disableHints);
        disableCtrlClick = ini.GetValue<bool>("Interface", "DisableCtrlClick", disableCtrlClick);
        disableInfoWindow = ini.GetValue<bool>("Interface", "DisableInfoWindow", disableInfoWindow);
        startupAction = std::clamp(ini.GetValue<int>("Interface", "StartupAction", startupAction), 0, 2);
        templateSong = ini.GetValue("Interface", "TemplateSong", templateSong);
        autoBackups = ini.GetValue<bool>("Interface", "AutoBackups", autoBackups);
        backupMinutes = std::clamp(ini.GetValue<int>("Interface", "BackupMinutes", backupMinutes), 1, 30);
        defaultTable = std::clamp(ini.GetValue<int>("Interface", "DefaultTable", defaultTable), 0, 5);
        priority = std::clamp(ini.GetValue<int>("Interface", "Priority", priority), 0, 1);
        fontBold = ini.GetValue<bool>("Appearance", "FontBold", fontBold);
        positionSize = std::clamp(ini.GetValue<int>("Appearance", "PositionSize", positionSize), 0, 5);
        // (a key of its own: the C#'s WindowTheme was six recolourings)
        windowTheme = std::clamp(ini.GetValue<int>("Appearance", "WindowScheme", windowTheme), 0, 2);
        panA = std::clamp(ini.GetValue<int>("Chip", "PanA", panA), 0, 255);
        panB = std::clamp(ini.GetValue<int>("Chip", "PanB", panB), 0, 255);
        panC = std::clamp(ini.GetValue<int>("Chip", "PanC", panC), 0, 255);
        chipFreq = ini.GetValue<int>("Chip", "ChipFreq", chipFreq);
        intFreq = ini.GetValue<int>("Chip", "IntFreq", intFreq);
        engine = std::clamp(ini.GetValue<int>("Chip", "Engine", engine), 0, 2);
        firFilter = ini.GetValue<bool>("Chip", "FirFilter", firFilter);
        filterLength = std::clamp(ini.GetValue<int>("Chip", "FilterLength", filterLength), 16, 512);
        dcType = std::clamp(ini.GetValue<int>("Chip", "DCType", dcType), 0, 2);
        dcCutOff = std::clamp(ini.GetValue<int>("Chip", "DCCutOff", dcCutOff), 3, 10);
        sampleBits = ini.GetValue<int>("Audio", "SampleBits", sampleBits);
        audioChannels = std::clamp(ini.GetValue<int>("Audio", "Channels", audioChannels), 1, 2);
        bufferLengthMs = std::clamp(ini.GetValue<int>("Audio", "BufferLength", bufferLengthMs), 5, 2000);
        bufferCount = std::clamp(ini.GetValue<int>("Audio", "BufferCount", bufferCount), 2, 10);
        saveHeader = std::clamp(ini.GetValue<int>("Compatibility", "SaveHeader", saveHeader), 0, 2);
        featuresLevel = std::clamp(ini.GetValue<int>("Compatibility", "FeaturesLevel", featuresLevel), 0, 3);
        lastFolder = ini.GetValue("Files", "LastFolder", lastFolder);
        recentFiles.clear();
        for (int i = 0; i < MaxRecent; i++) {
            std::string f = ini.GetValue("Files", "Recent" + std::to_string(i), "");
            if (!f.empty())
                recentFiles.push_back(f);
        }
    } catch (const std::exception& e) {
        SDL_Log("settings: %s", e.what());
    }
}

void Settings::Save() const
{
    try {
        vt::IniFile ini;
        ini.SetValue("Audio", "Device", audioDevice);
        ini.SetValue("Audio", "SampleRate", sampleRate);
        ini.SetValue("Chip", "YM", ym);
        ini.SetValue("Chip", "Allocation", channelAllocation);
        ini.SetValue("Chip", "Volume", globalVolume);
        ini.SetValue("Editor", "Face", face);
        ini.SetValue("Editor", "FontSize", fontSize);
        ini.SetValue("Editor", "FollowPlay", followPlay);
        ini.SetValue("Editor", "LoopMode", loopMode);
        {
            const auto& m = midiImport;
            ini.SetValue("MidiImport", "Chips", m.chips);
            ini.SetValue("MidiImport", "RowsPerBeat", m.rowsPerBeat);
            ini.SetValue("MidiImport", "PatternLength", m.patternLength);
            ini.SetValue("MidiImport", "Transpose", m.transpose);
            ini.SetValue("MidiImport", "ArpeggioSpeed", m.arpeggioSpeed);
            ini.SetValue("MidiImport", "Instruments", m.instruments);
            ini.SetValue("MidiImport", "DrumChannel", m.drumChannel);
            ini.SetValue("MidiImport", "TempoChanges", m.tempoChanges);
            ini.SetValue("MidiImport", "Velocity", m.velocity);
            ini.SetValue("MidiImport", "NoteOffs", m.noteOffs);
            ini.SetValue("MidiImport", "Arpeggios", m.arpeggios);
            ini.SetValue("MidiImport", "PitchBend", m.pitchBend);
            ini.SetValue("MidiImport", "ModWheel", m.modWheel);
            ini.SetValue("MidiImport", "BalanceLevels", m.balanceLevels);
            ini.SetValue("MidiImport", "BuzzBass", m.buzzBass);
        }
        ini.SetValue("Editor", "Theme", theme);
        ini.SetValue("Plugins", "Enabled", plugins);
        ini.SetValue("MIDI", "Input", midiInput);
        ini.SetValue("MIDI", "Output", midiOutput);
        ini.SetValue("Hardware", "Mode", hardwareMode);
        ini.SetValue("Hardware", "SerialPort", serialPort);
        ini.SetValue("Hardware", "DeviceClock", deviceClock);
        ini.SetValue("Interface", "DecLines", decLines);
        ini.SetValue("Interface", "DecNoise", decNoise);
        ini.SetValue("Interface", "HighlightSpeed", highlightSpeed);
        ini.SetValue("Interface", "DisableSeparators", disableSeparators);
        ini.SetValue("Interface", "DisableHints", disableHints);
        ini.SetValue("Interface", "DisableCtrlClick", disableCtrlClick);
        ini.SetValue("Interface", "DisableInfoWindow", disableInfoWindow);
        ini.SetValue("Interface", "StartupAction", startupAction);
        ini.SetValue("Interface", "TemplateSong", templateSong);
        ini.SetValue("Interface", "AutoBackups", autoBackups);
        ini.SetValue("Interface", "BackupMinutes", backupMinutes);
        ini.SetValue("Interface", "DefaultTable", defaultTable);
        ini.SetValue("Interface", "Priority", priority);
        ini.SetValue("Appearance", "FontBold", fontBold);
        ini.SetValue("Appearance", "PositionSize", positionSize);
        ini.SetValue("Appearance", "WindowScheme", windowTheme);
        ini.SetValue("Chip", "PanA", panA);
        ini.SetValue("Chip", "PanB", panB);
        ini.SetValue("Chip", "PanC", panC);
        ini.SetValue("Chip", "ChipFreq", chipFreq);
        ini.SetValue("Chip", "IntFreq", intFreq);
        ini.SetValue("Chip", "Engine", engine);
        ini.SetValue("Chip", "FirFilter", firFilter);
        ini.SetValue("Chip", "FilterLength", filterLength);
        ini.SetValue("Chip", "DCType", dcType);
        ini.SetValue("Chip", "DCCutOff", dcCutOff);
        ini.SetValue("Audio", "SampleBits", sampleBits);
        ini.SetValue("Audio", "Channels", audioChannels);
        ini.SetValue("Audio", "BufferLength", bufferLengthMs);
        ini.SetValue("Audio", "BufferCount", bufferCount);
        ini.SetValue("Compatibility", "SaveHeader", saveHeader);
        ini.SetValue("Compatibility", "FeaturesLevel", featuresLevel);
        ini.SetValue("Files", "LastFolder", lastFolder);
        for (size_t i = 0; i < recentFiles.size(); i++)
            ini.SetValue("Files", "Recent" + std::to_string(i), recentFiles[i]);
        themeList.Write(ini);
        ini.SetValue("Visualizations", "Spectrum", barsSpectrum);
        ini.SetValue("Visualizations", "VuMeters", barsVu);
        ini.SetValue("Visualizations", "SpectrumOpacity", barsOpacity);
        ini.SetValue("Visualizations", "BarsHeight", barsHeight);
        ini.SetValue("Visualizations", "SpectrumColours", barsColours);
        ini.SetValue("Visualizations", "TextEffect", textEffect);
        ini.SetValue("Visualizations", "Glow", textGlow);
        ini.SetValue("Visualizations", "GlowWidth", textGlowWidth);
        ini.SetValue("Visualizations", "GlowStroke", textGlowStroke);
        ini.SetValue("Visualizations", "RainbowSpeed", rainbowSpeed);
        for (const auto& [plugin, values] : pluginSettings)
            for (const auto& [key, value] : values)
                ini.SetValue("Plugin." + plugin, key, value);
        ini.SetValue("Files", "SamplesUserFolder", samplesUserDir);
        for (int i = 0; i < 3; i++)
            ini.SetValue("Interface", "ToolBar" + std::to_string(i), toolBars[i]);
        ini.SetValue("Interface", "FileAssociations", fileAssociations);
        ini.SetValue("Files", "OrnamentsUserFolder", ornamentsUserDir);
        hotKeys.Write(ini);
        ini.SaveToFile(FilePath());
#ifdef __EMSCRIPTEN__
        web::SyncFS();
#endif
    } catch (const std::exception& e) {
        SDL_Log("settings: %s", e.what());
    }
}

void Settings::AddRecent(const std::string& path)
{
    recentFiles.erase(std::remove(recentFiles.begin(), recentFiles.end(), path), recentFiles.end());
    recentFiles.insert(recentFiles.begin(), path);
    if (recentFiles.size() > MaxRecent)
        recentFiles.resize(MaxRecent);
    const std::filesystem::path p(path);
    if (p.has_parent_path())
        lastFolder = p.parent_path().string();
}

void Settings::ApplyToEngine() const
{
    auto lock = vt::WaveOutAPI::LockAudio();
    vt::AY::EmulatingChip = ym ? vt::ChipType::YM : vt::ChipType::AY;
    vt::Main::GlobalVolume = globalVolume;
    // Options: interface, chip emulation, compatibility
    vt::Main::DecBaseLinesOn = decLines;
    vt::Main::DecBaseNoiseOn = decNoise;
    vt::Main::NoteTableOnLoad = static_cast<vt::NoteTableType>(std::clamp(defaultTable, 0, 5));
    vt::Main::Panoram = {static_cast<uint8_t>(panA), static_cast<uint8_t>(panB), static_cast<uint8_t>(panC)};
    vt::Main::DefaultChipFreq = chipFreq;
    vt::Main::DefaultIntFreq = intFreq;
    if (vt::AY::RenderEngine != engine)
        vt::AY::Set_Engine(engine);
    vt::AY::SetFilter(firFilter, filterLength);
    vt::AY::DCType = dcType;
    vt::AY::DCCutOff = dcCutOff;
    vt::AY::SetBuffers(bufferLengthMs, bufferCount);
    vt::VTModule::DetectFeaturesLevel = featuresLevel == 3;
    vt::VTModule::FeaturesLevel = featuresLevel == 3 ? vt::FeaturesLevel::VTII_PT36
                                                     : static_cast<vt::FeaturesLevel>(featuresLevel);
    vt::VTModule::VortexModuleHeader = saveHeader != 1;
    vt::VTModule::DetectModuleHeader = saveHeader == 2;
    // also recalculates the level tables for the chip type
    vt::AY::SetStdChannelsAllocation(channelAllocation);
    // and the Ayumi pans, if a song is playing
    vt::AY::UpdatePanoram();
}
