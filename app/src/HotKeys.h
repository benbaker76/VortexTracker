// The reassignable shortcuts (C# HotKeys.cs): each action of the table has
// a default shortcut ("Ctrl+Shift+O", "Num +", "F5"...) the user can change
// on the Options dialog's HotKeys tab; they are kept in [HotKeys] by the
// action's C# name (HotKeyType).
#pragma once

#include "editor/Input.h"

#include <string>
#include <vector>

namespace vt {
class IniFile;
}

namespace hotkeys {

struct HotKey {
    const char* type;      // C# HotKeyType: the [HotKeys] key
    const char* name;      // what the Options list shows
    const char* shortcut;  // the default
    const char* action;    // the host's action
};

// C# HotKeys.AllHotKeys, in its order.
const std::vector<HotKey>& All();

// C# SystemHotKeys: never assignable.
bool IsSystem(const std::string& shortcut);

// "Ctrl+Shift+Num +" <-> a key event (C# TextToShortcut / ShortcutToText).
// Parse: false if the text names no key.
bool Parse(const std::string& shortcut, editor::Key& key, std::string& character, editor::Modifiers& mods);
std::string ToText(const editor::KeyEvent& e);  // "" for a lone modifier or an unknown key

class Table {
public:
    Table();  // the defaults
    const std::string& Shortcut(size_t i) const { return current_[i]; }
    void Assign(size_t i, const std::string& shortcut) { current_[i] = shortcut; }
    // The action a key event triggers, or nullptr.
    const HotKey* Match(const editor::KeyEvent& e) const;
    // The entry using `shortcut` other than `except`, or -1.
    int Owner(const std::string& shortcut, size_t except) const;

    void Read(vt::IniFile& ini);
    void Write(vt::IniFile& ini) const;

private:
    std::vector<std::string> current_;
};

} // namespace hotkeys
