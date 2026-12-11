#include "Settings.h"

#include <vt/AY.h>
#include <vt/IniFile.h>
#include <vt/Main.h>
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
        audioDevice = ini.GetValue("Audio", "Device", audioDevice);
        sampleRate = std::clamp(ini.GetValue<int>("Audio", "SampleRate", sampleRate), 8000, 192000);
        ym = ini.GetValue<bool>("Chip", "YM", ym);
        channelAllocation = std::clamp(ini.GetValue<int>("Chip", "Allocation", channelAllocation), 0, 6);
        globalVolume = std::clamp(ini.GetValue<int>("Chip", "Volume", globalVolume), 0, 64);
        face = ini.GetValue("Editor", "Face", face);
        cellHeight = std::clamp(ini.GetValue<float>("Editor", "CellHeight", cellHeight), 8.0f, 64.0f);
        followPlay = ini.GetValue<bool>("Editor", "FollowPlay", followPlay);
        theme = ini.GetValue("Editor", "Theme", theme);
        plugins = ini.GetValue("Plugins", "Enabled", plugins);
        midiInput = ini.GetValue("MIDI", "Input", midiInput);
        midiOutput = ini.GetValue("MIDI", "Output", midiOutput);
        hardwareMode = std::clamp(ini.GetValue<int>("Hardware", "Mode", hardwareMode), 0, 2);
        serialPort = ini.GetValue("Hardware", "SerialPort", serialPort);
        deviceClock = ini.GetValue<int>("Hardware", "DeviceClock", deviceClock);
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
        ini.SetValue("Editor", "CellHeight", cellHeight);
        ini.SetValue("Editor", "FollowPlay", followPlay);
        ini.SetValue("Editor", "Theme", theme);
        ini.SetValue("Plugins", "Enabled", plugins);
        ini.SetValue("MIDI", "Input", midiInput);
        ini.SetValue("MIDI", "Output", midiOutput);
        ini.SetValue("Hardware", "Mode", hardwareMode);
        ini.SetValue("Hardware", "SerialPort", serialPort);
        ini.SetValue("Hardware", "DeviceClock", deviceClock);
        ini.SetValue("Files", "LastFolder", lastFolder);
        for (size_t i = 0; i < recentFiles.size(); i++)
            ini.SetValue("Files", "Recent" + std::to_string(i), recentFiles[i]);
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
    // also recalculates the level tables for the chip type
    vt::AY::SetStdChannelsAllocation(channelAllocation);
    // and the Ayumi pans, if a song is playing
    vt::AY::UpdatePanoram();
}
