#include "HotKeys.h"

#include <vt/IniFile.h>

#include <algorithm>
#include <cctype>
#include <utility>

namespace hotkeys {

namespace {

using editor::Key;

// Key names as the C# showed them ("Num +", "Ins", "Esc"...).
const std::vector<std::pair<Key, const char*>>& Names()
{
    static const std::vector<std::pair<Key, const char*>> names = {
        {Key::Up, "Up"},          {Key::Down, "Down"},        {Key::Left, "Left"},       {Key::Right, "Right"},
        {Key::PageUp, "PgUp"},    {Key::PageDown, "PgDn"},    {Key::Home, "Home"},       {Key::End, "End"},
        {Key::Insert, "Ins"},     {Key::Delete, "Del"},       {Key::Backspace, "Backspace"},
        {Key::Return, "Enter"},   {Key::Tab, "Tab"},          {Key::Escape, "Esc"},      {Key::Space, "Space"},
        {Key::F1, "F1"},          {Key::F2, "F2"},            {Key::F3, "F3"},           {Key::F4, "F4"},
        {Key::F5, "F5"},          {Key::F6, "F6"},            {Key::F7, "F7"},           {Key::F8, "F8"},
        {Key::F9, "F9"},          {Key::F10, "F10"},          {Key::F11, "F11"},         {Key::F12, "F12"},
        {Key::NumpadPlus, "Num +"}, {Key::NumpadMinus, "Num -"}, {Key::NumpadMultiply, "Num *"},
        {Key::NumpadDivide, "Num /"}, {Key::Numpad0, "Num 0"}, {Key::Numpad1, "Num 1"}, {Key::Numpad2, "Num 2"},
        {Key::Numpad3, "Num 3"},  {Key::Numpad4, "Num 4"},    {Key::Numpad5, "Num 5"},   {Key::Numpad6, "Num 6"},
        {Key::Numpad7, "Num 7"},  {Key::Numpad8, "Num 8"},    {Key::Numpad9, "Num 9"},
    };
    return names;
}

bool StartsWithNoCase(const std::string& s, const char* prefix, size_t& len)
{
    len = std::char_traits<char>::length(prefix);
    if (s.size() < len)
        return false;
    for (size_t i = 0; i < len; i++)
        if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(prefix[i])))
            return false;
    return true;
}

bool EqualNoCase(const std::string& a, const char* b)
{
    size_t len = 0;
    return StartsWithNoCase(a, b, len) && a.size() == len;
}

} // namespace

const std::vector<HotKey>& All()
{
    static const std::vector<HotKey> all = {
        {"Options", "Options", "Ctrl+Shift+O", "options"},
        {"PlayStop", "Play/Stop", "Space", "play-stop"},
        {"PlayFromLine", "Play From Line", "F5", "play-from-line"},
        {"PlayFromStart", "Play Track From Start", "F6", "play-from-start"},
        {"PlayPatternFromLine", "Play Pattern From Line", "F7", "play-pattern"},
        {"PlayPatternFromStart", "Play Pattern From Start", "F8", "play-pattern-from-start"},
        {"Stop", "Stop", "Esc", "stop"},
        {"ToggleLooping", "Toggle Looping", "Ctrl+L", "hotkey-toggle-looping"},
        {"ToggleLoopingAll", "Toggle Looping All", "Ctrl+Alt+L", "hotkey-toggle-looping-all"},
        {"ToggleSamples", "Toggle Samples", "Ctrl+M", "toggle-samples"},
        {"Undo", "Undo", "Ctrl+Z", "undo"},
        {"Redo", "Redo", "Ctrl+Shift+Z", "redo"},
        {"CopyToModPlug", "Copy Pattern To OpenMPT", "Ctrl+Shift+M", "copy-openmpt"},
        {"CopyToRenoise", "Copy Pattern To Renoise", "Ctrl+Shift+R", "copy-renoise"},
        {"CopyToFami", "Copy Pattern To FamiTracker", "Ctrl+Shift+F", "copy-famitracker"},
        // the C# bound Transpose +1 / +3 to the -1 / -3 actions: corrected
        {"TransposeUp1", "Transpose +1", "Num +", "transpose+1"},
        {"TransposeDown1", "Transpose -1", "Num -", "transpose-1"},
        {"TransposeUp3", "Transpose +3", "Shift+Num +", "transpose+3"},
        {"TransposeDown3", "Transpose -3", "Shift+Num -", "transpose-3"},
        {"TransposeUp5", "Transpose +5", "Ctrl+Shift+Num +", "transpose+5"},
        {"TransposeDown5", "Transpose -5", "Ctrl+Shift+Num -", "transpose-5"},
        {"TransposeUp12", "Transpose +12", "Ctrl+Num +", "transpose+12"},
        {"TransposeDown12", "Transpose -12", "Ctrl+Num -", "transpose-12"},
        {"ExpandPattern", "Expand Pattern", "Ctrl+Shift+/", "expand-pattern"},
        {"CompressPattern", "Compress Pattern", "Ctrl+Shift+Num *", "shrink-pattern"},
        {"SplitPattern", "Split Pattern", "Alt+X", "split-pattern"},
        {"PatternPacker", "Pattern Packer", "Ctrl+P", "pack-pattern"},
        {"SwapChannelsLeft", "Swap Selected Channels Left", "Ctrl+Alt+Left", "swap-channels-left"},
        {"SwapChannelsRight", "Swap Selected Channels Right", "Ctrl+Alt+Right", "swap-channels-right"},
        {"TracksManager", "Show Tracks Manager", "Ctrl+T", "tracks-manager"},
        {"SetLoopPosition", "Set Loop Position", "L", "pos-set-loop"},
        {"InsertPositions", "Insert Positions", "Ins", "pos-insert"},
        {"DeletePositions", "Delete Positions", "Del", "pos-delete"},
        {"DuplicatePositions", "Duplicate Positions", "Ctrl+D", "pos-duplicate"},
        {"ClonePositions", "Clone Positions", "Ctrl+Shift+D", "pos-clone"},
        {"ToggleChip", "Toggle Chip", "Ctrl+Alt+C", "toggle-chip"},
        {"ToggleChannels", "Toggle Channels", "Ctrl+Alt+A", "toggle-channels"},
        {"UseLastNoteParams", "Use Last Note Params - On/Off", "Shift+Esc", "use-last-note-params"},
        {"MoveBetweenPatterns", "Move Between Patterns - On/Off", "Shift+`", "move-between-patterns"},
        {"JumpPatternStart", "Jump To The Pattern First Line", "Ctrl+Home", "jump-pattern-start"},
        {"JumpPatternEnd", "Jump To The Pattern Last Line", "Ctrl+End", "jump-pattern-end"},
        {"JumpLineStart", "Jump To The Line Start", "Home", "jump-line-start"},
        {"JumpLineEnd", "Jump To The Line End", "End", "jump-line-end"},
    };
    return all;
}

bool IsSystem(const std::string& shortcut)
{
    // C# SystemHotKeys
    static const char* const keys[] = {"Ctrl+A", "Ctrl+V", "Ctrl+N", "Ctrl+O", "Ctrl+C", "Ctrl+X", "Ctrl+W",
                                       "Ctrl+S", "Ctrl+Shift+S", "Alt+Space", "Alt+F4"};
    editor::Key k;
    std::string c;
    editor::Modifiers m;
    if (!Parse(shortcut, k, c, m))
        return false;
    for (const char* s : keys) {
        editor::Key k2;
        std::string c2;
        editor::Modifiers m2;
        if (Parse(s, k2, c2, m2) && k2 == k && c2 == c && m2.control == m.control && m2.shift == m.shift &&
            m2.alt == m.alt)
            return true;
    }
    return false;
}

bool Parse(const std::string& shortcut, editor::Key& key, std::string& character, editor::Modifiers& mods)
{
    std::string s = shortcut;
    mods = {};
    character.clear();
    key = Key::None;
    for (;;) {
        size_t len = 0;
        if (StartsWithNoCase(s, "Ctrl+", len) || StartsWithNoCase(s, "Control+", len))
            mods.control = true;
        else if (StartsWithNoCase(s, "Shift+", len))
            mods.shift = true;
        else if (StartsWithNoCase(s, "Alt+", len))
            mods.alt = true;
        else
            break;
        s.erase(0, len);
    }
    if (s.empty())
        return false;
    for (const auto& [k, name] : Names())
        if (EqualNoCase(s, name)) {
            key = k;
            return true;
        }
    if (EqualNoCase(s, "Escape"))
        key = Key::Escape;
    else if (EqualNoCase(s, "Insert"))
        key = Key::Insert;
    else if (EqualNoCase(s, "Delete"))
        key = Key::Delete;
    else if (s.size() == 1) {
        key = Key::Character;
        character = std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(s[0]))));
    }
    return key != Key::None;
}

std::string ToText(const editor::KeyEvent& e)
{
    std::string name;
    if (e.key == Key::Character) {
        if (e.text.size() != 1 || e.text[0] == ' ')
            return "";
        name = std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(e.text[0]))));
    } else {
        for (const auto& [k, n] : Names())
            if (k == e.key)
                name = n;
    }
    if (name.empty())
        return "";
    std::string s;
    if (e.mods.control)
        s += "Ctrl+";
    if (e.mods.shift)
        s += "Shift+";
    if (e.mods.alt)
        s += "Alt+";
    return s + name;
}

Table::Table()
{
    for (const HotKey& h : All())
        current_.emplace_back(h.shortcut);
}

const HotKey* Table::Match(const editor::KeyEvent& e) const
{
    if (e.key == Key::None)
        return nullptr;
    std::string ch;
    if (e.key == Key::Character) {
        if (e.text.size() != 1)
            return nullptr;
        ch = std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(e.text[0]))));
    }
    for (size_t i = 0; i < current_.size(); i++) {
        Key k;
        std::string c;
        editor::Modifiers m;
        if (!Parse(current_[i], k, c, m))
            continue;
        if (k == e.key && c == ch && m.control == e.mods.control && m.shift == e.mods.shift && m.alt == e.mods.alt)
            return &All()[i];
    }
    return nullptr;
}

int Table::Owner(const std::string& shortcut, size_t except) const
{
    for (size_t i = 0; i < current_.size(); i++)
        if (i != except && !shortcut.empty() && current_[i] == shortcut)
            return static_cast<int>(i);
    return -1;
}

void Table::Read(vt::IniFile& ini)
{
    for (size_t i = 0; i < current_.size(); i++)
        current_[i] = ini.GetValue("HotKeys", All()[i].type, All()[i].shortcut);
}

void Table::Write(vt::IniFile& ini) const
{
    for (size_t i = 0; i < current_.size(); i++)
        ini.SetValue("HotKeys", All()[i].type, current_[i]);
}

} // namespace hotkeys
