// The C# tracker's dialogs (app/ui/dialogs/*.slint, UI-SPEC §3): filled
// from the app's state when shown, applied when accepted. Each dialog is a
// Slint global (its fields, `shown`, and accepted/cancelled callbacks) and a
// layer main.slint shows while `shown` is set.
//
// Kept apart from main.cpp's App: what a dialog needs comes in through
// DialogHost, given once to Init.
#pragma once

#include "export/Exporters.h"
#include "import/MidiImport.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

class MainWindow;  // generated from main.slint
class Song;
struct Settings;
namespace editor {
class PatternEditor;
}
namespace vt {
class ProgressBarEventArgs;
class VTM;
}

namespace dialogs {

struct DialogHost {
    Settings* settings = nullptr;
    Song* song = nullptr;
    editor::PatternEditor* patterns = nullptr;

    std::function<void(const std::string&)> status;       // the status bar
    std::function<bool(const std::string&)> confirm;      // a Yes/No question: true for Yes
    std::function<void()> songChanged;                    // the module was edited: modified, redraw, refresh fields
    // The Options dialog changed something (live, as the original) or was
    // cancelled (the settings are back as they were): put *settings to work.
    // Settings::ApplyToEngine does the libvt part; the host does the rest
    // (theme, font, audio device, MIDI, hardware output).
    std::function<void()> applySettings;
    std::function<bool()> playing;                        // the module or a pattern plays

    // What the Options dialog lists
    std::function<std::vector<std::string>()> audioDevices;  // output devices, not counting the default
    std::function<std::vector<std::string>()> midiInputs;
    std::function<std::vector<std::string>()> midiOutputs;
    std::function<std::vector<std::pair<std::string, std::string>>()> serialPorts;  // (name, label)
    std::function<std::vector<std::string>()> fontFaces;     // gfx::MsdfText::FaceNames()
    // File dialogs (filters: {description, "ext;ext"}): open calls back with
    // the path; save calls `write` with the chosen path (false + error: failed).
    using Filters = std::vector<std::pair<std::string, std::string>>;
    // A key (Slint's KeyEvent text and modifiers) as a shortcut's text
    // ("Ctrl+Shift+O"; "" for a lone modifier).
    std::function<std::string(const std::string& text, bool control, bool shift, bool alt)> keyText;
    std::function<void(const Filters&, std::function<void(const std::string&)>)> pickOpen;
    std::function<void(const Filters&, const std::string& fileName,
                       std::function<bool(const std::string&, std::string&)>)>
        pickSave;
    // Options' "..." (Startup Template Song): pick a file, then call back
    // with its path (not called when cancelled).
    std::function<void(std::function<void(const std::string&)>)> browseFile;
    // The FXM parameters dialog's Start Conversion: load `path` again (the
    // new parameters are used through FXM2VTM::FXMDialog).
    std::function<void(const std::string&)> reopen;
};

// Wires every dialog's callbacks. `ui` and host's pointers must outlive the dialogs.
void Init(const MainWindow& ui, DialogHost host);
DialogHost& Host();

// Delphi's InputQuery: a prompt and a text box; `done` gets the text on OK.
void AskText(const std::string& prompt, const std::string& initial, std::function<void(const std::string&)> done);

// ---- File / Options -------------------------------------------------------
void ShowOptions();
// The open song's playback started or stopped (locks the Audio tab's options).
void PlayingChanged(bool playing);

// ---- Modeless tools (the C# toggled their visibility) -----------------------
void ToggleTracksManager();
void ToggleGlobalTransposition();
void ToggleSamples();
// A new song was loaded or created: the tools follow it (the C# hid the
// Tracks Manager and Global Transposition when the last window closed).
void SongChanged();
// The pattern editor shows another pattern (GlobalTransForm's pattern number
// follows it, ChildForm.cs:14851) / the position list changed (Toggle
// Samples' used samples, ChildForm.cs:16740).
void PatternShown(int pattern);
void PositionsChanged();

// ---- Per-use dialogs -----------------------------------------------------------
// TrackInfoForm for `vtm` (its title, author and info).
void ShowTrackInfo(const vt::VTM& vtm);
// TurboSoundForm: pick one of `items`; `chosen` gets its index on OK.
void ShowTurboSound(const std::vector<std::string>& items, std::function<void(int)> chosen);
// ExportWavOptionsForm. `selection`: a multi-position selection exists
// (Export Selected Positions starts checked). On Export, `exported` gets the
// options (the host fills fromPosition/toPosition) and Open Folder.
void ShowExportWav(bool selection, std::function<void(const exporters::WavOptions&, bool openFolder)> exported);
// ExportZXForm for the song's modules. On OK, `accepted` gets the options
// (format, the address as fitted, Disable Loop).
void ShowExportZx(std::function<void(const exporters::ZxOptions&)> accepted);
// UnloopForm. On OK, `accepted` gets the count (0: till the end) and Calculate Slides.
void ShowUnloop(std::function<void(int count, bool calcSlides)> accepted);
// File > Import MIDI (MidiImportForm): the chips, the MIDI channel each AY
// channel plays (suggested, then as the user picks), the timing, notes and
// sample set. `analyse` reads the file for a drum channel (-1 none: the
// dialog asks again when it changes). The choices are kept in
// Settings::midiImport; on Import `accepted` gets them.
void ShowMidiImport(const std::string& fileName, std::function<midiimport::Analysis(int drumChannel)> analyse,
                    std::function<void(const midiimport::Options&)> accepted);
// AboutForm. `version` is VT_VERSION ("3.0.0").
void ShowAbout(const std::string& version);

// ---- Loading -------------------------------------------------------------------
// Installs vt::FXM2VTM::FXMDialog: a load records the parameters the
// converter found (and uses them); AfterLoad then shows FxmParamsForm, and
// Start Conversion loads the file again with the values entered.
void InstallFxmHook();
// After a successful load of `path`: the FXM parameters dialog if the file
// was FXM, else the Track Info window if the module asks for it (VTM
// ShowInfo) and Options' "Don't Show Info Window" is off.
void AfterLoad(const std::string& path);

// ---- Progress ------------------------------------------------------------------
// vt::WaveAyumi::Progress: Initialize shows ProgressBarForm, Update moves
// it, Complete hides it. Any thread (posted to the UI thread).
void Progress(const vt::ProgressBarEventArgs& e);


} // namespace dialogs
