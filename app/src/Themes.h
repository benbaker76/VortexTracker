// The colour themes (C# ColorThemes): the original's built-in themes and
// the user's (cloned, renamed, edited, loaded from .vtt files), the current
// one by name. Each theme has the 36 ThemeColor roles; the pattern view and
// the sample/ornament editors take theirs from it.
#pragma once

#include "editor/PatternView.h"
#include "editor/SampleView.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace vt {
class IniFile;
}

namespace themes {

// C# ThemeColor, in its order (the .vtt keys are these names).
enum Role : int {
    Background,
    SelLineBackground,
    HighlBackground,
    OutBackground,
    OutHlBackground,
    Text,
    SelLineText,
    HighlText,
    OutText,
    LineNum,
    SelLineNum,
    HighlLineNum,
    Envelope,
    SelEnvelope,
    Noise,
    SelNoise,
    Note,
    SelNote,
    NoteParams,
    SelNoteParams,
    NoteCommands,
    SelNoteCommands,
    Separators,
    OutSeparators,
    SamOrnBackground,
    SamOrnSelBackground,
    SamOrnText,
    SamOrnSelText,
    SamOrnLineNum,
    SamOrnSelLineNum,
    SamNoise,
    SamSelNoise,
    SamOrnSeparators,
    SamOrnTone,
    SamOrnSelTone,
    FullScreenBackground,
    RoleCount
};
const char* RoleName(int role);

struct ColorTheme {
    std::string name;
    std::array<uint32_t, RoleCount> c{};  // 0xRRGGBB
};

// The C# DefaultColorThemes.
const std::vector<ColorTheme>& BuiltIn();

class ThemeList {
public:
    ThemeList();  // the built-in themes
    const std::vector<ColorTheme>& All() const { return themes_; }
    std::vector<std::string> Names() const;
    int IndexOf(const std::string& name) const;  // -1: none
    // The named theme, or the first ("Default").
    const ColorTheme& Get(const std::string& name) const;
    ColorTheme& Get(const std::string& name);

    // C# ValidColorThemeName: not empty (after trimming), not taken.
    bool ValidName(const std::string& name) const;
    // C# AddColorTheme: in front of the list.
    void Add(ColorTheme theme);
    // C# CloneColorTheme / RenameSelectedTheme / DeleteSelectedTheme
    // (never the last theme). false if refused.
    bool Clone(const std::string& from, const std::string& newName);
    bool Rename(const std::string& from, const std::string& newName);
    bool Remove(const std::string& name);

    // C# SaveColorTheme / LoadColorTheme (.vtt, an INI file, section
    // "Vortex Tracker 2.0 Theme"). Load adds the theme ("Name 1" ... if the
    // name is taken) and returns its name; empty on failure.
    static bool SaveVtt(const std::string& path, const ColorTheme& theme);
    std::string LoadVtt(const std::string& path);

    // The list in the settings file ([ColorThemes]); not there: the built-ins.
    void Read(vt::IniFile& ini);
    void Write(vt::IniFile& ini) const;

private:
    std::vector<ColorTheme> themes_;
};

// The editors' colours from a theme.
editor::PatternTheme ToPatternTheme(const ColorTheme& t);
editor::SamOrnTheme ToSamOrnTheme(const ColorTheme& t);

} // namespace themes
