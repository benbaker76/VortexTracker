// Input as the editors see it: independent of Slint and SDL, so the editors
// can be driven by tests. main.cpp translates Slint's KeyEvent/PointerEvent
// into these.
#pragma once

#include <cstdint>
#include <string>

namespace editor {

enum class Key {
    None,
    Character,  // printable: see KeyEvent::text (unshifted for shortcuts)
    Up, Down, Left, Right,
    PageUp, PageDown, Home, End,
    Insert, Delete, Backspace, Return, Tab, Escape, Space,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    NumpadPlus, NumpadMinus, NumpadMultiply, NumpadDivide,
    // The keypad's digits (the pattern editor: octave 1-8, auto envelope 0,
    // select all 5), whatever Num Lock says. Hosts that cannot tell them
    // from the main row send Key::Character instead.
    Numpad0, Numpad1, Numpad2, Numpad3, Numpad4, Numpad5, Numpad6, Numpad7, Numpad8, Numpad9,
    CapsLock,
};

struct Modifiers {
    bool shift = false;
    bool control = false;  // Ctrl on Windows/Linux, Cmd on macOS
    bool alt = false;
};

struct KeyEvent {
    Key key = Key::None;
    std::string text;      // UTF-8, for Key::Character: the character typed
    Modifiers mods;
    bool repeat = false;
};

enum class MouseButton { None, Left, Right, Middle };

struct MouseEvent {
    enum class Type { Press, Release, Move, Wheel } type = Type::Move;
    MouseButton button = MouseButton::None;
    float x = 0, y = 0;    // framebuffer pixels, relative to the view's rect
    float wheelDelta = 0;  // lines; positive = away from the user (scroll up)
    Modifiers mods;
};

} // namespace editor
