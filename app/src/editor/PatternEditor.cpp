// The pattern editor's model. Port of the C# ChildForm.cs (Tracks_KeyDown and
// its TracksKeyDown_* helpers, ChangeNote, ChangeTracks, TracksMidiNoteOn/Off,
// TracksMoveCursorMouse, Tracks_MouseWheel*, Tracks_KeyUp, AddUndo, DoUndo,
// Save*Undo/Redo, CopyToModplug/Renoise/FamiTracker, PasteModPlugPattern,
// PasteRenoisePattern, PasteFamiTrackerPattern, Expand/CompressPattern,
// SplitPattern, PackPattern, DoSwapChannels, RenumberPatterns, CleanPatterns,
// AutoNumeratePatterns, ChangePatternsLength),
// Tracks.cs (selection, jumps, CopyToClipboard, PasteFromClipboard,
// ClearSelection) and MainForm.cs (TransposeSelection, TransposeColumns,
// SetPositionColor, ResetColors_Click).
//
// Keys (the C# defaults: menu shortcuts, the HotKeys table, ChildWin_KeyDown
// and Tracks_KeyDown, in the order WinForms saw them):
//
//   Arrows                 move (Shift: select; Alt+Up/Down: step by auto step;
//                          Ctrl+Left/Right: by field; Ctrl+Up/Down: first/last line)
//   PgUp/PgDn              16 lines (Ctrl: 8); at the pattern's ends, the next pattern
//   Home/End               line start/end;  Ctrl+Home/End: pattern start/end
//   Tab / Shift+Tab        next/previous channel (and chip)
//   note keys              z s x d c v g b h n j m , l . ; /  and  q 2 w 3 e r 5 t 6 y 7 u i 9 o 0 p [ = ]
//                          a = R-- (off), k = --- (no note); Shift: an octave up
//   Numpad 1-8, Alt+1-8    octave
//   0-9 a-f (a-v)          hex digits in the other fields
//   Insert / Ctrl+I        insert a line (the field's column group / all columns)
//   Backspace / Ctrl+Y     delete the line (Ctrl: all columns); Shift+Backspace: step back
//   Delete                 clear the field / selection;  Ctrl+Delete: clear the line
//   Shift+Delete, Ctrl+X   cut;  Ctrl+Insert, Ctrl+C copy;  Shift+Insert, Ctrl+V paste
//   Ctrl+Z / Ctrl+Shift+Z  undo / redo
//   Ctrl+A, Ctrl+Numpad 5  select all
//   = / - (with a selection)  transpose +-1 (Shift 3, Ctrl 12, Ctrl+Shift 5)
//   Numpad + / -           transpose +-1 (Shift 3, Ctrl 12, Ctrl+Shift 5)
//   Ctrl+Shift+/           expand pattern;  Ctrl+Shift+Num * or Num /: compress
//   Ctrl+Shift+\           tone slide between this note and the next
//   Num /                  envelope as note on/off
//   Ctrl+0..9              auto step value;  Ctrl+R, Ctrl+Space: auto step on/off
//   Ctrl+E, Numpad 0       auto envelope on/off;  Alt+E: next standard ratio
//   Shift+Esc              use last note params on/off
//   Shift+`                move between patterns on/off;  `: focus the position list
//   Ctrl+Shift+M/R/F       copy to OpenMPT / Renoise / FamiTracker
//   Ctrl+Enter             open the sample/ornament under the cursor
//   Enter                  play the pattern from the line while held (Shift: loop the line;
//                          Ctrl: return to the line afterwards)
//   Space                  Play/Stop (handed to the host)
//   Caps Lock, Numpad *    solo the channel (handed to the host)
#include "editor/PatternEditor.h"

#include "editor/SamOrnCommon.h"

#include <vt/Constants.h>
#include <vt/Helpers.h>
#include <vt/Main.h>
#include <vt/VTModule.h>
#include <vt/WaveOutAPI.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <regex>

namespace editor {

namespace {

// Windows virtual-key codes, as the C# Keys values the tables use.
enum Vk : int {
    VkBack = 0x08, VkTab = 0x09, VkReturn = 0x0D, VkCapital = 0x14, VkEscape = 0x1B, VkSpace = 0x20,
    VkPrior = 0x21, VkNext = 0x22, VkEnd = 0x23, VkHome = 0x24,
    VkLeft = 0x25, VkUp = 0x26, VkRight = 0x27, VkDown = 0x28,
    VkInsert = 0x2D, VkDelete = 0x2E,
    VkNumPad0 = 0x60, VkMultiply = 0x6A, VkAdd = 0x6B, VkSubtract = 0x6D, VkDecimal = 0x6E, VkDivide = 0x6F,
    VkF1 = 0x70,
    VkSemicolon = 0xBA, VkPlus = 0xBB, VkComma = 0xBC, VkMinus = 0xBD, VkPeriod = 0xBE, VkQuestion = 0xBF,
    VkTilde = 0xC0, VkOpenBrackets = 0xDB, VkPipe = 0xDC, VkCloseBrackets = 0xDD, VkQuotes = 0xDE,
};

// The physical key of a typed character (US layout), shifted or not.
int VkOfChar(unsigned char c)
{
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 'A';
    if (c >= 'A' && c <= 'Z')
        return c;
    if (c >= '0' && c <= '9')
        return c;
    switch (c) {
    case ' ': return VkSpace;
    case ',': case '<': return VkComma;
    case '.': case '>': return VkPeriod;
    case ';': case ':': return VkSemicolon;
    case '/': case '?': return VkQuestion;
    case '[': case '{': return VkOpenBrackets;
    case ']': case '}': return VkCloseBrackets;
    case '=': case '+': return VkPlus;
    case '-': case '_': return VkMinus;
    case '`': case '~': return VkTilde;
    case '\\': case '|': return VkPipe;
    case '\'': case '"': return VkQuotes;
    case '!': return '1';
    case '@': return '2';
    case '#': return '3';
    case '$': return '4';
    case '%': return '5';
    case '^': return '6';
    case '&': return '7';
    case '*': return '8';
    case '(': return '9';
    case ')': return '0';
    case '\t': return VkTab;
    case '\r': case '\n': return VkReturn;
    default: return 0;
    }
}

int VkOf(const KeyEvent& e)
{
    switch (e.key) {
    case Key::Character: return e.text.empty() ? 0 : VkOfChar(static_cast<unsigned char>(e.text[0]));
    case Key::Up: return VkUp;
    case Key::Down: return VkDown;
    case Key::Left: return VkLeft;
    case Key::Right: return VkRight;
    case Key::PageUp: return VkPrior;
    case Key::PageDown: return VkNext;
    case Key::Home: return VkHome;
    case Key::End: return VkEnd;
    case Key::Insert: return VkInsert;
    case Key::Delete: return VkDelete;
    case Key::Backspace: return VkBack;
    case Key::Return: return VkReturn;
    case Key::Tab: return VkTab;
    case Key::Escape: return VkEscape;
    case Key::Space: return VkSpace;
    case Key::NumpadPlus: return VkAdd;
    case Key::NumpadMinus: return VkSubtract;
    case Key::NumpadMultiply: return VkMultiply;
    case Key::NumpadDivide: return VkDivide;
    case Key::CapsLock: return VkCapital;
    default:
        if (e.key >= Key::F1 && e.key <= Key::F12)
            return VkF1 + (static_cast<int>(e.key) - static_cast<int>(Key::F1));
        if (e.key >= Key::Numpad0 && e.key <= Key::Numpad9)
            return VkNumPad0 + (static_cast<int>(e.key) - static_cast<int>(Key::Numpad0));
        return 0;
    }
}

// C# MainForm.NoteKeys: the note of a key, -3 none, -2 R--, -1 ---, 33..40
// octave 1..8 (Numpad 1-8).
struct NoteKeyTable {
    std::array<int8_t, 256> k{};
    NoteKeyTable()
    {
        k.fill(-3);
        k['A'] = -2;
        k['K'] = -1;
        k['Z'] = 0;
        k['S'] = 1;
        k['X'] = 2;
        k['D'] = 3;
        k['C'] = 4;
        k['V'] = 5;
        k['G'] = 6;
        k['B'] = 7;
        k['H'] = 8;
        k['N'] = 9;
        k['J'] = 10;
        k['M'] = 11;
        k[VkComma] = 12;
        k['L'] = 13;
        k[VkPeriod] = 14;
        k[VkSemicolon] = 15;
        k[VkQuestion] = 16;
        k['Q'] = 12;
        k['2'] = 13;
        k['W'] = 14;
        k['3'] = 15;
        k['E'] = 16;
        k['R'] = 17;
        k['5'] = 18;
        k['T'] = 19;
        k['6'] = 20;
        k['Y'] = 21;
        k['7'] = 22;
        k['U'] = 23;
        k['I'] = 24;
        k['9'] = 25;
        k['O'] = 26;
        k['0'] = 27;
        k['P'] = 28;
        k[VkOpenBrackets] = 29;
        k[VkPlus] = 30;
        k[VkCloseBrackets] = 31;
        for (int i = 1; i <= 8; i++)
            k[static_cast<size_t>(VkNumPad0 + i)] = static_cast<int8_t>(32 + i);
    }
};

int NoteKeyOf(int vk)
{
    static const NoteKeyTable table;
    return vk > 0 && vk < 256 ? table.k[static_cast<size_t>(vk)] : -3;
}

// C# ChildForm.ColTabs (Ctrl+Left/Right).
constexpr int ColTabs[] = {0, 5, 8, 12, 17, 22, 26, 31, 36, 40, 45, 49};

int ColTab(int i)
{
    int j = 0;
    while (j < static_cast<int>(std::size(ColTabs)) && i >= ColTabs[j])
        j++;
    return j - 1;
}

// C# MainForm.StdAutoEnv.
constexpr int StdAutoEnv[8][2] = {{1, 1}, {3, 4}, {1, 2}, {1, 4}, {3, 1}, {5, 2}, {2, 1}, {3, 2}};
constexpr int StdAutoEnvMax = 7;

// C#'s "GetNoteFreq(table, n) * AutoEnv0 / AutoEnv1 / 16.0" (integer
// arithmetic first, then the double division, rounded as .NET does).
int EnvelopeForNote(vt::NoteTableType table, int note, int a0, int a1, double div)
{
    const int f = vt::VTModule::GetNoteFreq(table, note) * a0 / a1;
    return static_cast<int>(vt::RoundHalfEven(f / div));
}

std::string Dec2(int v)
{
    char b[16];
    std::snprintf(b, sizeof b, "%02d", v);
    return b;
}

std::string Hex2(int v)
{
    char b[16];
    std::snprintf(b, sizeof b, "%02X", v & 0xFF);
    return b;
}

std::vector<std::string> SplitLines(const std::string& text)
{
    std::vector<std::string> lines;
    std::string cur;
    for (size_t i = 0; i < text.size(); i++) {
        const char c = text[i];
        if (c == '\r' || c == '\n') {
            lines.push_back(cur);
            cur.clear();
            if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
                i++;
        } else
            cur += c;
    }
    if (!cur.empty())
        lines.push_back(cur);
    return lines;
}

std::string Trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a])))
        a++;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        b--;
    return s.substr(a, b - a);
}

bool StartsWithNoCase(const std::string& s, const char* prefix)
{
    const size_t n = std::strlen(prefix);
    if (s.size() < n)
        return false;
    for (size_t i = 0; i < n; i++)
        if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(prefix[i])))
            return false;
    return true;
}

bool Blank(char c) { return c == '.' || c == ' ' || c == 0; }

void PutLE32(std::vector<uint8_t>& b, int32_t v)
{
    const uint32_t u = static_cast<uint32_t>(v);
    for (int i = 0; i < 4; i++)
        b.push_back(static_cast<uint8_t>(u >> (8 * i)));
}

int32_t GetLE32(const std::vector<uint8_t>& b, size_t at)
{
    uint32_t u = 0;
    for (int i = 0; i < 4; i++)
        u |= static_cast<uint32_t>(b[at + static_cast<size_t>(i)]) << (8 * i);
    return static_cast<int32_t>(u);
}

// The selection's channel (C# GetChannelFromCursorPosition).
int ChannelFromCursorX(int x)
{
    if (x <= 20)
        return 0;
    if (x <= 34)
        return 1;
    return 2;
}

} // namespace

// ---------------------------------------------------------------------------

void EditorRequests::Merge(const EditorRequests& o)
{
    handled |= o.handled;
    redraw |= o.redraw;
    modified |= o.modified;
    lengthChanged |= o.lengthChanged;
    positionChanged |= o.positionChanged;
    positionsModified |= o.positionsModified;
    chipChanged |= o.chipChanged;
    settingsChanged |= o.settingsChanged;
    if (o.previewLine) {
        previewLine = true;
        previewChip = o.previewChip;
        previewPosition = o.previewPosition;
        previewPattern = o.previewPattern;
        previewLineIndex = o.previewLineIndex;
    }
    if (o.playPatternFromLine) {
        playPatternFromLine = true;
        loopLine = o.loopLine;
        previewChip = o.previewChip;
        previewPosition = o.previewPosition;
        previewPattern = o.previewPattern;
        previewLineIndex = o.previewLineIndex;
    }
    stopPreview |= o.stopPreview;
    playStop |= o.playStop;
    if (o.openSample >= 0)
        openSample = o.openSample;
    if (o.openOrnament >= 0)
        openOrnament = o.openOrnament;
    if (o.openNote >= 0)
        openNote = o.openNote;
    focusPositions |= o.focusPositions;
    if (o.toggleSoloChannel) {
        toggleSoloChannel = true;
        soloChannel = o.soloChannel;
    }
    if (!o.message.empty())
        message = o.message;
}

bool PatternEditor::ColSpace(int x)
{
    static constexpr int cs[] = {4, 7, 11, 16, 21, 25, 30, 35, 39, 44};
    return std::find(std::begin(cs), std::end(cs), x) != std::end(cs);
}

bool PatternEditor::IsNotePos(int x) { return x == 8 || x == 22 || x == 36; }

bool PatternEditor::IsChannelPos(int x)
{
    // C# ChanPoses: 8, 12..21, 22, 26..34, 36, 40..48
    if (x == 8 || x == 22 || x == 36)
        return true;
    return (x >= 12 && x <= 21) || (x >= 26 && x <= 34) || (x >= 40 && x <= 48);
}

int PatternEditor::TracksCursorXLeft() { return vt::Main::DecBaseLinesOn ? 4 : 3; }

PatternEditor::PatternEditor() = default;

void PatternEditor::SetModules(vt::VTM* chip0, vt::VTM* chip1, vt::VTM* chip2)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    vt::VTM* m[3] = {chip0, chip1, chip2};
    chipCount_ = 0;
    for (int i = 0; i < 3; i++) {
        ChipState& s = chips_[static_cast<size_t>(i)];
        s = ChipState();
        if (m[i] && chipCount_ == i) {
            s.vtm = m[i];
            chipCount_++;
        }
        s.cursorY = centerLineIndex_;
        if (s.vtm && s.vtm->Positions.Length > 0)
            s.patternIndex = s.vtm->Positions.Value[0];
        s.selectionY = 0;
    }
    chip_ = 0;
    if (autoHL)
        CalcHLStep();
}

vt::VTM* PatternEditor::Module(int chip) const
{
    if (chip < 0 || chip >= chipCount_)
        return nullptr;
    return chips_[static_cast<size_t>(chip)].vtm;
}

const vt::Pattern* PatternEditor::ShownPattern(int chip) const
{
    const vt::VTM* m = Module(chip);
    if (!m)
        return nullptr;
    const int p = st(chip).patternIndex;
    if (p < 0 || p >= vt::MaxPatternCount)
        return nullptr;
    return m->Patterns[static_cast<size_t>(p)].get();
}

int PatternEditor::ShownPatternLength(int chip) const
{
    const vt::Pattern* p = ShownPattern(chip);
    return p ? p->Length : vt::DefaultPatternLength;
}

vt::Pattern* PatternEditor::pattern(int index)
{
    vt::VTM* m = Module();
    if (!m || index < 0 || index >= vt::MaxPatternCount)
        return nullptr;
    return m->Patterns[static_cast<size_t>(index)].get();
}

vt::Pattern& PatternEditor::validatePattern(int index)
{
    vt::VTModule::ValidatePattern(index, *Module());
    return *Module()->Patterns[static_cast<size_t>(index)];
}

int PatternEditor::channelAt(int x) const
{
    int c = (x - 8) / 14;  // C# truncates towards zero: 0 for the envelope and noise columns
    c = std::clamp(c, 0, 2);
    return chanAlloc[static_cast<size_t>(c)];
}

int PatternEditor::CurrentPatternLine(int chip) const
{
    const ChipState& s = st(chip);
    return s.shownFrom - centerLineIndex_ + s.cursorY;
}

int PatternEditor::CurrentChannel() const { return channelAt(st().cursorX); }

bool PatternEditor::IsSelected(int chip) const
{
    const ChipState& s = st(chip);
    return s.selectionX != s.cursorX || s.selectionY != CurrentPatternLine(chip);
}

void PatternEditor::RemoveSelection()
{
    ChipState& s = st();
    s.selectionVisible = false;
    s.selectionX = s.cursorX;
    s.selectionY = CurrentPatternLine();
}

void PatternEditor::showSelection() { st().selectionVisible = !trackPlaying; }

void PatternEditor::SelectAll()
{
    ChipState& s = st();
    s.shownFrom = 0;
    s.cursorY = centerLineIndex_;
    s.cursorX = 0;
    s.selectionY = patternLength() - 1;
    s.selectionX = 48;
    showSelection();
}

std::string PatternEditor::Hint() const
{
    if (!Module() || IsSelected())
        return {};
    const int x = st().cursorX;
    std::string s;
    switch (x) {
    case 0: case 1: case 2: case 3:
        s = "Envelope Generator Period (Hex Range 0-FFFF).\nSet Envelope Type to 1-E.";
        break;
    case 5: case 6:
        s = vt::Main::DecBaseNoiseOn ? "Noise Generator Base Period (Decimal Range 0-31)."
                                     : "Noise Generator Base Period (Hex Range 0-1F).";
        break;
    case 8: case 22: case 36:
        s = "Note From C-1 to B-8.\nNumpad 1-8 to Octave.\nA to R-- (Release).";
        break;
    case 12: case 26: case 40:
        s = "Sample (1-9, A-V).\nUsed With Note or R--.\n\nCtrl+Enter, Ctrl+Click -- Edit Sample.";
        break;
    case 13: case 27: case 41:
        s = "Envelope Type (Hex 1-E) or Envelope Off (F).\n0th Ornament can be set Only With 1-F.";
        break;
    case 14: case 28: case 42:
        s = "Ornament (Hex 0-F). 0th Ornament can be set\nOnly With Envelope Type or off (1-F).\n\nCtrl+Enter, "
            "Ctrl+Click -- Edit Ornament.";
        break;
    case 15: case 29: case 43:
        s = "Volume (Hex 1-F).\nUse R-- Instead of Volume 0.";
        break;
    case 17: case 31: case 45:
        s = "Special Command:\n1 - Tone Slide Down\n2 - Tone Slide Up\n3 - Tone Portamento\n4 - Sample Offset\n5 - "
            "Ornament Offset\n6 - Vibrato\n9 - Envelope Slide Down\nA - Envelope Slide Up\nB - Set Speed";
        break;
    case 18: case 32: case 46:
        s = "Delay for Commands 1-3, 9-A (1-F for Change Period, 0 for Stop).";
        break;
    case 19: case 33: case 47:
        s = "Hi Digit for Commands 1-5, 9-B. Hex: 0-F.\nOR 1st Parameter for Command 6 (Vibrato)\n(1-F to Sound on "
            "Period, 0 to Stop).";
        break;
    case 20: case 34: case 48:
        s = "Lo Digit for Commands 1-5, 9-B. Hex: 0-F\nOR Second Parameter for Command 6 (Vibrato)\n(1-F to Sound off "
            "Period, 0 to Stop After Sound on Period).";
        break;
    default:
        break;
    }
    if (x != 19 && x != 33 && x != 47 && x != 20 && x != 34 && x != 48)
        s += "\n\nCtrl + Space to AutoStep On/Off\nCtrl + 0..9 - Step for AutoStep.\nNumpad 0 to AutoEnvelope.";
    return s;
}

void PatternEditor::SetCursor(int line, int cursorX)
{
    ChipState& s = st();
    s.shownFrom = std::clamp(line, 0, patternLength() - 1);
    s.cursorY = centerLineIndex_;
    s.cursorX = std::clamp(cursorX, 0, 48);
    if (ColSpace(s.cursorX))
        s.cursorX--;
    if (s.cursorX >= 9 && s.cursorX <= 10)
        s.cursorX = 8;
    else if (s.cursorX >= 23 && s.cursorX <= 24)
        s.cursorX = 22;
    else if (s.cursorX >= 37 && s.cursorX <= 38)
        s.cursorX = 36;
    RemoveSelection();
}

void PatternEditor::SetVisibleLines(int visibleLineCount)
{
    visibleLineCount = std::max(1, visibleLineCount);
    if (visibleLineCount == visibleLineCount_)
        return;
    for (int c = 0; c < 3; c++) {
        ChipState& s = chips_[static_cast<size_t>(c)];
        const int line = s.shownFrom - centerLineIndex_ + s.cursorY;
        s.shownFrom = std::max(0, line);
        s.cursorY = visibleLineCount / 2;
    }
    visibleLineCount_ = visibleLineCount;
    centerLineIndex_ = visibleLineCount / 2;
}

void PatternEditor::SetOctave(int octave) { octave_ = std::clamp(octave, 1, 8); }

void PatternEditor::ToggleStdAutoEnv()
{
    if (!autoEnv)
        autoEnv = true;
    if (stdAutoEnvIndex >= StdAutoEnvMax || stdAutoEnvIndex < 0)
        stdAutoEnvIndex = 0;
    else
        stdAutoEnvIndex++;
    autoEnv0 = StdAutoEnv[stdAutoEnvIndex][0];
    autoEnv1 = StdAutoEnv[stdAutoEnvIndex][1];
}

void PatternEditor::CalcHLStep()
{
    const int len = patternLength();
    if (len % 5 == 0)
        hlStep = 5;
    else if (len % 3 == 0)
        hlStep = 3;
    else
        hlStep = 4;
}

// ---------------------------------------------------------------------------
// Positions and patterns

void PatternEditor::changePattern(int patternNumber, EditorRequests& r)
{
    ChipState& s = st();
    s.patternIndex = std::clamp(patternNumber, 0, vt::MaxPatternIndex);
    const int len = patternLength();
    if (autoHL)
        CalcHLStep();
    s.shownFrom = 0;
    if (s.cursorY > len - 1 + centerLineIndex_)
        s.cursorY = len - 1 + centerLineIndex_;
    else if (s.cursorY < centerLineIndex_)
        s.cursorY = centerLineIndex_;
    RemoveSelection();
    r.positionChanged = true;
    r.redraw = true;
}

void PatternEditor::selectPosition2(int position, EditorRequests& r)
{
    ChipState& s = st();
    vt::VTM* m = s.vtm;
    if (!m)
        return;
    if (m->Positions.Length == 0) {
        s.positionIndex = position;
        r.positionChanged = true;
        return;
    }
    position = std::clamp(position, 0, m->Positions.Length - 1);
    s.positionIndex = position;
    const int p = m->Positions.Value[static_cast<size_t>(position)];
    if (p != s.patternIndex)
        changePattern(p, r);
    r.positionChanged = true;
    r.redraw = true;
}

EditorRequests PatternEditor::SelectPosition(int position, int chip)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    if (chip >= 0 && chip < chipCount_)
        chip_ = chip;
    if (!Module())
        return r;
    selectPosition2(position, r);
    synchronizeModules();
    return r;
}

EditorRequests PatternEditor::SelectPattern(int pattern, int chip)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    if (chip >= 0 && chip < chipCount_)
        chip_ = chip;
    if (!Module())
        return r;
    changePattern(pattern, r);
    synchronizeModules();
    return r;
}

EditorRequests PatternEditor::FollowPlay(int chip, int position, int patternNumber, int line)
{
    EditorRequests r;
    if (chip < 0 || chip >= chipCount_)
        return r;
    ChipState& s = chips_[static_cast<size_t>(chip)];
    if (patternNumber < 0 || patternNumber >= vt::MaxPatternCount)
        return r;
    if (position >= 0 && position < 256 && position != s.positionIndex) {
        s.positionIndex = position;
        r.positionChanged = true;
    }
    if (s.patternIndex != patternNumber || s.shownFrom != line || s.cursorY != centerLineIndex_) {
        if (s.patternIndex != patternNumber)
            r.positionChanged = true;
        s.patternIndex = patternNumber;
        s.shownFrom = line;
        s.cursorY = centerLineIndex_;
        s.selectionVisible = false;
        s.selectionX = s.cursorX;
        s.selectionY = line;
        r.redraw = true;
    }
    return r;
}

EditorRequests PatternEditor::SetChip(int chip)
{
    EditorRequests r;
    if (chip < 0 || chip >= chipCount_ || chip == chip_)
        return r;
    chip_ = chip;
    r.chipChanged = true;
    r.positionChanged = true;
    r.redraw = true;
    return r;
}

void PatternEditor::betweenPatternsUp(EditorRequests& r)
{
    if (!vt::Main::MoveBetweenPatterns)
        return;
    ChipState& s = st();
    const vt::Position& pl = s.vtm->Positions;
    if (pl.Length == 0)
        return;
    const int pos = s.positionIndex > 0 ? s.positionIndex - 1 : pl.Length - 1;
    selectPosition2(pos, r);
    s.shownFrom = patternLength() - 1;
    s.cursorY = centerLineIndex_;
    RemoveSelection();
    r.redraw = true;
}

void PatternEditor::betweenPatternsDown(EditorRequests& r)
{
    if (!vt::Main::MoveBetweenPatterns)
        return;
    ChipState& s = st();
    const vt::Position& pl = s.vtm->Positions;
    if (pl.Length == 0)
        return;
    const int pos = s.positionIndex < pl.Length - 1 ? s.positionIndex + 1 : pl.Loop;
    selectPosition2(pos, r);
    s.shownFrom = 0;
    s.cursorY = centerLineIndex_;
    RemoveSelection();
    r.redraw = true;
}

// C# SynchronizeModules / CalculatePos / GoToTime: the other chips' tracks
// show the line played at the same time as this chip's ShownFrom.
void PatternEditor::synchronizeModules()
{
    if (synchronizing_ || chipCount_ < 2)
        return;
    const ChipState& s = st();
    const vt::VTM* m = s.vtm;
    if (!m || s.positionIndex >= m->Positions.Length || s.positionIndex < 0 ||
        m->Positions.Value[static_cast<size_t>(s.positionIndex)] != s.patternIndex)
        return;
    int posDelay = m->InitialDelay;
    const int posBegin = vt::VTModule::GetPositionTime(*m, s.positionIndex, posDelay);
    const int lineInts = vt::VTModule::GetPositionTimeEx(*m, s.positionIndex, posDelay, s.shownFrom);
    synchronizing_ = true;
    for (int c = 0; c < chipCount_; c++)
        if (c != chip_)
            goToTime(c, posBegin + lineInts);
    synchronizing_ = false;
}

void PatternEditor::goToTime(int chip, int time)
{
    ChipState& s = chips_[static_cast<size_t>(chip)];
    if (!s.vtm)
        return;
    int position = -1, line = 0;
    vt::VTModule::GetTimeParams(*s.vtm, time, position, line);
    if (position < 0)
        return;
    s.positionIndex = position;
    s.patternIndex = s.vtm->Positions.Value[static_cast<size_t>(position)];
    s.shownFrom = line;
    s.cursorY = centerLineIndex_;
    s.selectionVisible = false;
    s.selectionX = s.cursorX;
    s.selectionY = line;
}

// ---------------------------------------------------------------------------
// Undo

PatternEditor::UndoRecord& PatternEditor::addUndo(ChangeAction action, int par1, int par2)
{
    ChipState& s = st();
    // C# DisposeUndo(false): the redo tail goes
    s.changeList.resize(static_cast<size_t>(s.changeCount));
    if (undoLimit > 0 && static_cast<int>(s.changeList.size()) >= undoLimit) {
        s.changeList.erase(s.changeList.begin());
        s.changeCount--;
    }
    s.changeList.push_back(std::make_unique<UndoRecord>());
    s.changeCount++;
    s.changeTop = s.changeCount;
    UndoRecord& u = *s.changeList.back();
    u.action = action;
    u.oldValue = par1;
    u.newValue = par2;

    UndoParams p;
    if (action == ChangeAction::TransposePattern || action == ChangeAction::TracksManagerCopy) {
        p.pattern = par1;
        p.cursorX = 0;
        p.cursorY = centerLineIndex_;
        p.shownFrom = 0;
    } else {
        p.pattern = s.patternIndex;
        p.cursorX = s.cursorX;
        p.cursorY = s.cursorY;
        p.shownFrom = s.shownFrom;
    }
    const vt::Position& pl = s.vtm->Positions;
    if (s.positionIndex >= 0 && s.positionIndex < vt::MaxPositionCount &&
        pl.Value[static_cast<size_t>(s.positionIndex)] == s.patternIndex)
        p.position = s.positionIndex;
    else
        p.position = -1;
    u.oldParams = p;
    u.newParams = p;
    return u;
}

void PatternEditor::AddPatternUndo(ChangeAction action, int patternNumber)
{
    if (undoWorking_ || !Module())
        return;
    UndoRecord& u = addUndo(action, action == ChangeAction::TransposePattern ? patternNumber : 0, 0);
    if (action != ChangeAction::TransposePattern && action != ChangeAction::TracksManagerCopy)
        u.oldParams.pattern = u.newParams.pattern = patternNumber;
    validatePattern(patternNumber);
    u.pattern = std::make_unique<vt::Pattern>(*Module()->Patterns[static_cast<size_t>(patternNumber)]);
}

void PatternEditor::DisposeUndo(int chip)
{
    for (int c = 0; c < 3; c++) {
        if (chip >= 0 && c != chip)
            continue;
        ChipState& s = chips_[static_cast<size_t>(c)];
        s.changeList.clear();
        s.changeCount = 0;
        s.changeTop = 0;
    }
}

void PatternEditor::applyUndoParams(const UndoParams& p, EditorRequests& r)
{
    ChipState& s = st();
    if (p.position >= 0)
        selectPosition2(p.position, r);
    validatePattern(p.pattern);
    if (s.patternIndex != p.pattern) {
        s.patternIndex = p.pattern;
        if (autoHL)
            CalcHLStep();
    }
    s.shownFrom = p.shownFrom;
    s.cursorY = p.cursorY;
    s.cursorX = p.cursorX;
    if (s.cursorY < 0 || s.cursorY >= visibleLineCount_) {
        s.shownFrom = std::max(0, CurrentPatternLine());
        s.cursorY = centerLineIndex_;
    }
    RemoveSelection();
    r.positionChanged = true;
    r.redraw = true;
}

void PatternEditor::SavePatternUndo()
{
    if (!Module())
        return;
    ChipState& s = st();
    UndoRecord& u = addUndo(ChangeAction::ChangePatternContent, 0, 0);
    u.oldParams.position = u.newParams.position = s.positionIndex;
    u.oldParams.pattern = u.newParams.pattern = s.patternIndex;
    const vt::Pattern* p = ShownPattern();
    u.oldPattern = std::make_unique<vt::Pattern>(p ? *p : vt::Pattern());
}

void PatternEditor::SavePatternRedo()
{
    ChipState& s = st();
    if (s.changeCount == 0)
        return;
    UndoRecord& u = *s.changeList[static_cast<size_t>(s.changeCount - 1)];
    const vt::Pattern* p = ShownPattern();
    u.newPattern = std::make_unique<vt::Pattern>(p ? *p : vt::Pattern());
    u.newParams.pattern = s.patternIndex;
    u.newParams.cursorX = s.cursorX;
    u.newParams.cursorY = s.cursorY;
    u.newParams.shownFrom = s.shownFrom;
}

void PatternEditor::SavePositionsUndo()
{
    if (!Module())
        return;
    ChipState& s = st();
    UndoRecord& u = addUndo(ChangeAction::InsertPosition, 0, 0);
    u.oldParams.position = s.positionIndex;
    u.oldParams.pattern = s.patternIndex;
    u.oldParams.cursorX = s.cursorX;
    u.oldParams.cursorY = s.cursorY;
    u.oldParams.shownFrom = s.shownFrom;
    u.positions = std::make_unique<vt::Position>(s.vtm->Positions);
}

void PatternEditor::SavePositionsRedo()
{
    ChipState& s = st();
    if (s.changeCount == 0)
        return;
    UndoRecord& u = *s.changeList[static_cast<size_t>(s.changeCount - 1)];
    u.newParams.cursorX = s.cursorX;
    u.newParams.cursorY = s.cursorY;
    u.newParams.shownFrom = s.shownFrom;
    u.newParams.position = s.positionIndex;
    u.newParams.pattern = s.patternIndex;
}

void PatternEditor::SaveTrackUndo()
{
    if (!Module())
        return;
    ChipState& s = st();
    UndoRecord& u = addUndo(ChangeAction::ChangePositionsAndPatterns, 0, 0);
    u.oldParams.position = s.positionIndex;
    u.oldParams.pattern = s.patternIndex;
    u.positions = std::make_unique<vt::Position>(s.vtm->Positions);
    for (int i = 0; i < vt::MaxPatternCount; i++) {
        const vt::Pattern* p = s.vtm->Patterns[static_cast<size_t>(i)].get();
        if (!p)
            u.nilPatterns.push_back(i);
        else
            u.oldPatterns.emplace_back(i, *p);
    }
}

void PatternEditor::SaveTrackRedo()
{
    ChipState& s = st();
    if (s.changeCount == 0)
        return;
    UndoRecord& u = *s.changeList[static_cast<size_t>(s.changeCount - 1)];
    u.newPatterns.clear();
    u.newNilPatterns.clear();
    for (int i = 0; i < vt::MaxPatternCount; i++) {
        if (const vt::Pattern* p = s.vtm->Patterns[static_cast<size_t>(i)].get())
            u.newPatterns.emplace_back(i, *p);
        else
            u.newNilPatterns.push_back(i);
    }
    u.newParams.position = s.positionIndex;
    u.newParams.cursorX = s.cursorX;
    u.newParams.cursorY = s.cursorY;
    u.newParams.shownFrom = s.shownFrom;
    u.newParams.pattern = s.patternIndex;
}

EditorRequests PatternEditor::Undo()
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    ChipState& s = st();
    if (!s.vtm || s.changeCount == 0)
        return r;
    undoWorking_ = true;
    s.changeCount--;
    UndoRecord& u = *s.changeList[static_cast<size_t>(s.changeCount)];
    const UndoParams& cp = u.oldParams;
    vt::VTM& m = *s.vtm;
    switch (u.action) {
    case ChangeAction::ChangeNote:
        changeNote(cp.pattern, u.line, u.channel, u.oldValue, r);
        applyUndoParams(u.oldParams, r);
        break;
    case ChangeAction::ChangeNoteAndParams: {
        validatePattern(cp.pattern);
        changeNote(cp.pattern, u.line, u.channel, u.oldChannel.Note, r);
        vt::ChannelLine& cl = m.Patterns[static_cast<size_t>(cp.pattern)]->Lines[static_cast<size_t>(u.line)]
                                  .Channel[static_cast<size_t>(u.channel)];
        cl.Sample = u.oldChannel.Sample;
        cl.Ornament = u.oldChannel.Ornament;
        cl.Volume = u.oldChannel.Volume;
        cl.Envelope = u.oldChannel.Envelope;
        applyUndoParams(u.oldParams, r);
        break;
    }
    case ChangeAction::ChangeEnvelopePeriod: {
        int j = cp.cursorX;
        if (j > 3)
            j = 0;
        changeTracks(cp.pattern, u.line, u.channel, j, u.oldValue, false, r);
        applyUndoParams(u.oldParams, r);
        break;
    }
    case ChangeAction::ChangeNoise:
    case ChangeAction::ChangeSample:
    case ChangeAction::ChangeEnvelopeType:
    case ChangeAction::ChangeOrnament:
    case ChangeAction::ChangeVolume:
    case ChangeAction::ChangeSpecialCommandDelay:
    case ChangeAction::ChangeSpecialCommandNumber:
    case ChangeAction::ChangeSpecialCommandParameter:
        changeTracks(cp.pattern, u.line, u.channel, cp.cursorX, u.oldValue, false, r);
        applyUndoParams(u.oldParams, r);
        break;
    case ChangeAction::LoadPattern:
    case ChangeAction::InsertPatternFromClipboard:
    case ChangeAction::PatternInsertLine:
    case ChangeAction::PatternDeleteLine:
    case ChangeAction::PatternClearLine:
    case ChangeAction::PatternClearSelection:
    case ChangeAction::TransposePattern:
    case ChangeAction::TracksManagerCopy:
    case ChangeAction::ExpandCompressPattern:
        validatePattern(cp.pattern);
        if (!u.pattern)
            u.pattern = std::make_unique<vt::Pattern>();
        std::swap(u.pattern, m.Patterns[static_cast<size_t>(cp.pattern)]);
        applyUndoParams(cp, r);
        r.modified = r.lengthChanged = true;
        break;
    case ChangeAction::ChangePatternContent: {
        s.positionIndex = cp.position;
        vt::Pattern& p = validatePattern(cp.pattern);
        if (u.oldPattern)
            p = *u.oldPattern;
        s.patternIndex = cp.pattern;
        s.cursorX = cp.cursorX;
        s.cursorY = cp.cursorY;
        s.shownFrom = cp.shownFrom;
        RemoveSelection();
        r.modified = r.lengthChanged = r.positionChanged = r.redraw = true;
        break;
    }
    case ChangeAction::InsertPosition:
        if (u.positions)
            std::swap(*u.positions, m.Positions);
        applyUndoParams(cp, r);
        r.positionsModified = r.modified = r.lengthChanged = true;
        break;
    case ChangeAction::ChangePositionsAndPatterns:
        if (u.positions)
            std::swap(*u.positions, m.Positions);
        for (auto& [n, p] : u.oldPatterns)
            validatePattern(n) = p;
        for (int n : u.nilPatterns)
            m.Patterns[static_cast<size_t>(n)].reset();
        applyUndoParams(cp, r);
        r.positionsModified = r.modified = r.lengthChanged = true;
        break;
    }
    undoWorking_ = false;
    r.modified = true;
    r.redraw = true;
    synchronizeModules();
    undoPair(u, false, r);
    return r;
}

EditorRequests PatternEditor::Redo()
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    ChipState& s = st();
    if (!s.vtm || s.changeCount >= s.changeTop)
        return r;
    undoWorking_ = true;
    UndoRecord& u = *s.changeList[static_cast<size_t>(s.changeCount)];
    s.changeCount++;
    const UndoParams& cp = u.newParams;
    vt::VTM& m = *s.vtm;
    switch (u.action) {
    case ChangeAction::ChangeNote:
        changeNote(cp.pattern, u.line, u.channel, u.newValue, r);
        applyUndoParams(u.oldParams, r);
        break;
    case ChangeAction::ChangeNoteAndParams: {
        validatePattern(cp.pattern);
        changeNote(cp.pattern, u.line, u.channel, u.newChannel.Note, r);
        vt::ChannelLine& cl = m.Patterns[static_cast<size_t>(cp.pattern)]->Lines[static_cast<size_t>(u.line)]
                                  .Channel[static_cast<size_t>(u.channel)];
        cl.Sample = u.newChannel.Sample;
        cl.Ornament = u.newChannel.Ornament;
        cl.Volume = u.newChannel.Volume;
        cl.Envelope = u.newChannel.Envelope;
        applyUndoParams(u.oldParams, r);
        break;
    }
    case ChangeAction::ChangeEnvelopePeriod: {
        int j = cp.cursorX;
        if (j > 3)
            j = 0;
        changeTracks(cp.pattern, u.line, u.channel, j, u.newValue, false, r);
        applyUndoParams(u.oldParams, r);
        break;
    }
    case ChangeAction::ChangeNoise:
    case ChangeAction::ChangeSample:
    case ChangeAction::ChangeEnvelopeType:
    case ChangeAction::ChangeOrnament:
    case ChangeAction::ChangeVolume:
    case ChangeAction::ChangeSpecialCommandDelay:
    case ChangeAction::ChangeSpecialCommandNumber:
    case ChangeAction::ChangeSpecialCommandParameter:
        changeTracks(cp.pattern, u.line, u.channel, cp.cursorX, u.newValue, false, r);
        applyUndoParams(u.oldParams, r);
        break;
    case ChangeAction::LoadPattern:
    case ChangeAction::InsertPatternFromClipboard:
    case ChangeAction::PatternInsertLine:
    case ChangeAction::PatternDeleteLine:
    case ChangeAction::PatternClearLine:
    case ChangeAction::PatternClearSelection:
    case ChangeAction::TransposePattern:
    case ChangeAction::TracksManagerCopy:
    case ChangeAction::ExpandCompressPattern:
        validatePattern(cp.pattern);
        if (!u.pattern)
            u.pattern = std::make_unique<vt::Pattern>();
        std::swap(u.pattern, m.Patterns[static_cast<size_t>(cp.pattern)]);
        applyUndoParams(cp, r);
        r.modified = r.lengthChanged = true;
        break;
    case ChangeAction::ChangePatternContent: {
        s.positionIndex = cp.position;
        vt::Pattern& p = validatePattern(cp.pattern);
        if (u.newPattern)
            p = *u.newPattern;
        s.patternIndex = cp.pattern;
        s.cursorX = cp.cursorX;
        s.cursorY = cp.cursorY;
        s.shownFrom = cp.shownFrom;
        RemoveSelection();
        r.modified = r.lengthChanged = r.positionChanged = r.redraw = true;
        break;
    }
    case ChangeAction::InsertPosition:
        if (u.positions)
            std::swap(*u.positions, m.Positions);
        applyUndoParams(cp, r);
        r.positionsModified = r.modified = r.lengthChanged = true;
        break;
    case ChangeAction::ChangePositionsAndPatterns:
        if (u.positions)
            std::swap(*u.positions, m.Positions);
        for (auto& [n, p] : u.newPatterns)
            validatePattern(n) = p;
        for (int n : u.newNilPatterns)
            m.Patterns[static_cast<size_t>(n)].reset();
        applyUndoParams(cp, r);
        r.positionsModified = r.modified = r.lengthChanged = true;
        break;
    }
    undoWorking_ = false;
    r.modified = true;
    r.redraw = true;
    synchronizeModules();
    undoPair(u, true, r);
    return r;
}

// The other half of a two-chip record (SwapChannels across chips): undone /
// redone with it, the current chip staying the one asked.
void PatternEditor::undoPair(const UndoRecord& u, bool redo, EditorRequests& r)
{
    const int other = u.pairedChip;
    if (pairing_ || other < 0 || other >= chipCount_ || other == chip_)
        return;
    const ChipState& o = chips_[static_cast<size_t>(other)];
    const int index = redo ? o.changeCount : o.changeCount - 1;
    if (index < 0 || index >= o.changeTop || o.changeList[static_cast<size_t>(index)]->pairedChip != chip_)
        return;
    const int me = chip_;
    pairing_ = true;
    chip_ = other;
    r.Merge(redo ? Redo() : Undo());
    chip_ = me;
    pairing_ = false;
}

// ---------------------------------------------------------------------------
// Editing primitives (C# ChangeNote, ChangeTracks, DoAutoEnv, DoStep)

void PatternEditor::changeNote(int patternNumber, int line, int channel, int note, EditorRequests& r)
{
    vt::Pattern& p = validatePattern(patternNumber);
    vt::ChannelLine& cl = p.Lines[static_cast<size_t>(line)].Channel[static_cast<size_t>(channel)];
    const bool noteChanged = cl.Note != note;
    if (noteChanged)
        r.modified = true;
    if (cl.Note >= 0)
        vt::VTModule::PlayArgs[0].ChannelParams[static_cast<size_t>(channel)].Note = static_cast<uint8_t>(cl.Note);
    if (!undoWorking_ && noteChanged) {
        if (useLastNoteParams) {
            UndoRecord& u = addUndo(ChangeAction::ChangeNoteAndParams, note, 0);
            u.line = line;
            u.channel = channel;
            u.oldChannel = cl;
            u.newChannel = cl;
            u.newChannel.Note = static_cast<int8_t>(note);
            const LastNoteParams& lp = st().lastNoteParams[static_cast<size_t>(channel)];
            u.newChannel.Sample = lp.sample;
            u.newChannel.Ornament = lp.ornament;
            u.newChannel.Volume = lp.volume;
            u.newChannel.Envelope = lp.envelope;
        } else {
            UndoRecord& u = addUndo(ChangeAction::ChangeNote, cl.Note, note);
            u.line = line;
            u.channel = channel;
        }
    }
    cl.Note = static_cast<int8_t>(note);
    r.redraw = true;
}

void PatternEditor::resetLastNoteParams(int patternNumber, int line, int channel)
{
    const vt::ChannelLine& cl = validatePattern(patternNumber).Lines[static_cast<size_t>(line)]
                                    .Channel[static_cast<size_t>(channel)];
    LastNoteParams& lp = st().lastNoteParams[static_cast<size_t>(channel)];
    lp.line = line;
    lp.sample = cl.Sample;
    lp.envelope = cl.Envelope;
    lp.ornament = cl.Ornament;
    lp.volume = cl.Volume;
}

void PatternEditor::changeTracks(int patternNumber, int line, int channel, int cursorX, int n, bool keyboard,
                                 EditorRequests& r)
{
    vt::Pattern& p = validatePattern(patternNumber);
    vt::Line& ln = p.Lines[static_cast<size_t>(line)];
    vt::ChannelLine& cl = ln.Channel[static_cast<size_t>(channel)];
    int old = 0;

    switch (cursorX) {
    case 0: case 1: case 2: case 3:
        old = ln.Envelope;
        if (keyboard) {
            const int sh = 4 * (3 - cursorX);
            n = (old & (0xFFFF ^ (15 << sh))) | ((n & 15) << sh);
        }
        break;
    case 5: case 6:
        old = ln.Noise;
        if (keyboard) {
            if (vt::Main::DecBaseNoiseOn) {
                // the C# meant Format('%.2d'): replace the tens or the units
                const int tens = cursorX == 5 ? n % 10 : old / 10 % 10;
                const int units = cursorX == 6 ? n % 10 : old % 10;
                n = std::min(31, tens * 10 + units);
            } else {
                const int sh = 4 * (6 - cursorX);
                n = (old & (0xFF ^ (15 << sh))) | ((n & 15) << sh);
            }
        }
        break;
    case 19: case 20: case 33: case 34: case 47: case 48:
        old = cl.AdditionalCommand.Parameter;
        if (keyboard)
            n = (cursorX & 1) != 0 ? (old & 15) | (n << 4) : (old & 0xF0) | n;
        break;
    default:
        break;
    }

    if (!undoWorking_) {
        ChangeAction action = ChangeAction::ChangeNote;
        bool any = true;
        switch (cursorX) {
        case 0: case 1: case 2: case 3: action = ChangeAction::ChangeEnvelopePeriod; break;
        case 5: case 6: action = ChangeAction::ChangeNoise; break;
        case 12: case 26: case 40: old = cl.Sample; action = ChangeAction::ChangeSample; break;
        case 13: case 27: case 41: old = cl.Envelope; action = ChangeAction::ChangeEnvelopeType; break;
        case 14: case 28: case 42: old = cl.Ornament; action = ChangeAction::ChangeOrnament; break;
        case 15: case 29: case 43: old = cl.Volume; action = ChangeAction::ChangeVolume; break;
        case 17: case 31: case 45: old = cl.AdditionalCommand.Number; action = ChangeAction::ChangeSpecialCommandNumber; break;
        case 18: case 32: case 46: old = cl.AdditionalCommand.Delay; action = ChangeAction::ChangeSpecialCommandDelay; break;
        case 19: case 20: case 33: case 34: case 47: case 48: action = ChangeAction::ChangeSpecialCommandParameter; break;
        default: any = false; break;
        }
        if (any && old != n) {
            UndoRecord& u = addUndo(action, old, n);
            if (cursorX > 6)
                u.channel = channel;
            u.line = line;
        }
    } else {
        // DoUndo: compare with the value that is there
        switch (cursorX) {
        case 12: case 26: case 40: old = cl.Sample; break;
        case 13: case 27: case 41: old = cl.Envelope; break;
        case 14: case 28: case 42: old = cl.Ornament; break;
        case 15: case 29: case 43: old = cl.Volume; break;
        case 17: case 31: case 45: old = cl.AdditionalCommand.Number; break;
        case 18: case 32: case 46: old = cl.AdditionalCommand.Delay; break;
        default: break;
        }
    }

    if (old != n)
        r.modified = true;
    r.redraw = true;

    switch (cursorX) {
    case 0: case 1: case 2: case 3:
        ln.Envelope = static_cast<uint16_t>(n);
        break;
    case 5: case 6:
        ln.Noise = static_cast<uint8_t>(n);
        break;
    case 12: case 26: case 40:
        cl.Sample = static_cast<uint8_t>(n);
        if (st().lastNoteParams[static_cast<size_t>(channel)].line != line)
            resetLastNoteParams(patternNumber, line, channel);
        st().lastNoteParams[static_cast<size_t>(channel)].sample = static_cast<uint8_t>(n);
        break;
    case 13: case 27: case 41:
        cl.Envelope = static_cast<uint8_t>(n);
        if (st().lastNoteParams[static_cast<size_t>(channel)].line != line)
            resetLastNoteParams(patternNumber, line, channel);
        st().lastNoteParams[static_cast<size_t>(channel)].envelope = static_cast<uint8_t>(n);
        break;
    case 14: case 28: case 42:
        cl.Ornament = static_cast<uint8_t>(n);
        if (st().lastNoteParams[static_cast<size_t>(channel)].line != line)
            resetLastNoteParams(patternNumber, line, channel);
        st().lastNoteParams[static_cast<size_t>(channel)].ornament = static_cast<uint8_t>(n);
        break;
    case 15: case 29: case 43:
        cl.Volume = static_cast<int8_t>(n);
        if (st().lastNoteParams[static_cast<size_t>(channel)].line != line)
            resetLastNoteParams(patternNumber, line, channel);
        st().lastNoteParams[static_cast<size_t>(channel)].volume = static_cast<int8_t>(n);
        break;
    case 17: case 31: case 45:
        if (old != n) {
            cl.AdditionalCommand.Number = static_cast<uint8_t>(n);
            r.lengthChanged = true;
        }
        break;
    case 18: case 32: case 46:
        cl.AdditionalCommand.Delay = static_cast<uint8_t>(n);
        break;
    case 19: case 20: case 33: case 34: case 47: case 48:
        if (old != n) {
            cl.AdditionalCommand.Parameter = static_cast<uint8_t>(n);
            r.lengthChanged = true;
        }
        break;
    default:
        break;
    }
}

void PatternEditor::duplicateNoteParams(int patternNumber, int line, int channel)
{
    if (!useLastNoteParams)
        return;
    vt::ChannelLine& cl = validatePattern(patternNumber).Lines[static_cast<size_t>(line)]
                              .Channel[static_cast<size_t>(channel)];
    if (cl.Sample != 0 || cl.Envelope != 0 || cl.Ornament != 0 || cl.Volume != 0)
        return;
    const LastNoteParams& lp = st().lastNoteParams[static_cast<size_t>(channel)];
    cl.Sample = lp.sample;
    cl.Envelope = lp.envelope;
    cl.Ornament = lp.ornament;
    cl.Volume = lp.volume;
}

void PatternEditor::doAutoEnv(int patternNumber, int line, int channel, EditorRequests& r)
{
    if (!autoEnv)
        return;
    vt::VTM& m = *Module();
    vt::Pattern& p = validatePattern(patternNumber);
    const vt::ChannelLine& cl = p.Lines[static_cast<size_t>(line)].Channel[static_cast<size_t>(channel)];
    int n = cl.Note;
    if (n < 0)
        return;
    switch (cl.Envelope) {
    case 8:
    case 12:
        n = EnvelopeForNote(m.NoteTable, n, autoEnv0, autoEnv1, 16.0);
        break;
    case 10:
    case 14:
        n = EnvelopeForNote(m.NoteTable, n, autoEnv0, autoEnv1, 32.0);
        break;
    default:
        return;
    }
    const int old = p.Lines[static_cast<size_t>(line)].Envelope;
    if (n == old)
        return;
    if (!undoWorking_) {
        UndoRecord& u = addUndo(ChangeAction::ChangeEnvelopePeriod, old, n);
        u.line = line;
    }
    p.Lines[static_cast<size_t>(line)].Envelope = static_cast<uint16_t>(n);
    r.modified = true;
}

bool PatternEditor::doStep(int line, bool forward, bool force)
{
    if (!autoStep && !force)
        return false;
    int t = autoStepValue;
    if (t == 0)
        return false;
    t = forward ? t + line : line - t;
    if (t < 0 || t >= patternLength())
        return false;
    ChipState& s = st();
    s.shownFrom = t;
    s.cursorY = centerLineIndex_;
    RemoveSelection();
    return true;
}

void PatternEditor::restartPlayingNote(int line, EditorRequests& r)
{
    r.previewLine = true;
    r.previewChip = chip_;
    r.previewPosition = st().positionIndex;
    r.previewPattern = st().patternIndex;
    r.previewLineIndex = line;
}

// ---------------------------------------------------------------------------
// Keys

void PatternEditor::jumpToPatStart(bool shift)
{
    ChipState& s = st();
    if (!shift)
        RemoveSelection();
    s.shownFrom = 0;
    s.cursorY = centerLineIndex_;
    if (shift)
        showSelection();
    else
        RemoveSelection();
}

void PatternEditor::jumpToPatEnd(bool shift)
{
    ChipState& s = st();
    if (!shift)
        RemoveSelection();
    s.shownFrom = patternLength() - 1;
    s.cursorY = centerLineIndex_;
    if (shift)
        showSelection();
    else
        RemoveSelection();
}

void PatternEditor::jumpToLineStart(bool shift)
{
    if (!shift)
        RemoveSelection();
    st().cursorX = 0;
    if (shift)
        showSelection();
    else
        RemoveSelection();
}

void PatternEditor::jumpToLineEnd(bool shift)
{
    if (!shift)
        RemoveSelection();
    st().cursorX = 48;
    if (shift)
        showSelection();
    else
        RemoveSelection();
}

void PatternEditor::keyDoCursorDown(const Modifiers& m, EditorRequests& r)
{
    ChipState& s = st();
    const int len = patternLength();
    int to1 = len - s.shownFrom + centerLineIndex_;
    if (to1 > visibleLineCount_)
        to1 = visibleLineCount_;
    if (s.cursorY < to1 - 1 && s.cursorY != centerLineIndex_) {
        if (m.alt)
            doStep(CurrentPatternLine(), true, true);
        else
            s.cursorY++;
        if (m.shift)
            showSelection();
        else
            RemoveSelection();
    } else if (s.shownFrom < len - s.cursorY - 1 + centerLineIndex_) {
        if (m.alt)
            doStep(CurrentPatternLine(), true, true);
        else
            s.shownFrom++;
        if (m.shift)
            showSelection();
        else
            RemoveSelection();
    } else if (!mouseDown_) {
        if (vt::Main::MoveBetweenPatterns)
            betweenPatternsDown(r);
        else {
            s.shownFrom = 0;
            s.cursorY = centerLineIndex_;
            RemoveSelection();
        }
    }
    r.redraw = true;
}

void PatternEditor::keyDoCursorUp(const Modifiers& m, EditorRequests& r)
{
    ChipState& s = st();
    int from = centerLineIndex_ - s.shownFrom;
    if (from < 0)
        from = 0;
    if (s.cursorY > from && s.cursorY != centerLineIndex_) {
        if (m.alt)
            doStep(CurrentPatternLine(), false, true);
        else
            s.cursorY--;
        if (m.shift)
            showSelection();
        else
            RemoveSelection();
    } else if (s.shownFrom > centerLineIndex_ - s.cursorY) {
        if (m.alt)
            doStep(CurrentPatternLine(), false, true);
        else
            s.shownFrom--;
        if (m.shift)
            showSelection();
        else
            RemoveSelection();
    } else if (!mouseDown_) {
        if (vt::Main::MoveBetweenPatterns)
            betweenPatternsUp(r);
        else {
            s.shownFrom = patternLength() - 1;
            s.cursorY = centerLineIndex_;
            RemoveSelection();
        }
    }
    r.redraw = true;
}

void PatternEditor::keyDoCursorLeft(const Modifiers& m, EditorRequests& r)
{
    ChipState& s = st();
    const int min = m.control ? 4 : 0;
    if (s.cursorX > min) {
        if (m.control)
            s.cursorX = ColTabs[ColTab(s.cursorX) - 1];
        else if (s.cursorX == 12 || s.cursorX == 26 || s.cursorX == 40)
            s.cursorX -= 4;
        else if (ColSpace(s.cursorX - 1))
            s.cursorX -= 2;
        else
            s.cursorX--;
        if (m.shift)
            showSelection();
        else
            RemoveSelection();
        r.redraw = true;
    } else
        switchToNextWindow(true, false, r);
}

void PatternEditor::keyDoCursorRight(const Modifiers& m, EditorRequests& r)
{
    ChipState& s = st();
    const int max = m.control ? 44 : 48;
    if (s.cursorX < max) {
        if (m.control)
            s.cursorX = ColTabs[ColTab(s.cursorX) + 1];
        else {
            s.cursorX++;
            if (ColSpace(s.cursorX))
                s.cursorX++;
            else if (s.cursorX == 9 || s.cursorX == 23 || s.cursorX == 37)
                s.cursorX += 3;
        }
        if (m.shift)
            showSelection();
        else
            RemoveSelection();
        r.redraw = true;
    } else
        switchToNextWindow(false, false, r);
}

// C# TracksKeyDown_SwitchToNextWindow: `right` = arrive at the right end
// (moving left), on the previous chip; otherwise at the left end of the next.
void PatternEditor::switchToNextWindow(bool right, bool tab, EditorRequests& r)
{
    const int newX = right ? (tab ? 36 : 48) : 0;
    if (chipCount_ > 1) {
        const int curY = st().cursorY;
        const int next = right ? (chip_ + chipCount_ - 1) % chipCount_ : (chip_ + 1) % chipCount_;
        chip_ = next;
        ChipState& n = st();
        n.cursorX = newX;
        n.cursorY = curY;
        if (CurrentPatternLine() < 0)
            n.cursorY = centerLineIndex_ - n.shownFrom;
        const int len = patternLength();
        if (CurrentPatternLine() >= len)
            n.cursorY = len - n.shownFrom + centerLineIndex_ - 1;
        RemoveSelection();
        r.chipChanged = true;
        r.positionChanged = true;
    } else {
        st().cursorX = newX;
        RemoveSelection();
    }
    r.redraw = true;
}

void PatternEditor::keyDoNextColumn(const Modifiers& m, EditorRequests& r)
{
    ChipState& s = st();
    if (s.cursorX >= 36 && s.cursorX <= 48 && !m.shift) {
        RemoveSelection();
        switchToNextWindow(false, true, r);
        return;
    }
    if (s.cursorX >= 0 && s.cursorX <= 6 && m.shift) {
        RemoveSelection();
        switchToNextWindow(true, true, r);
        return;
    }
    if (m.shift) {
        if (s.cursorX >= 8 && s.cursorX <= 20)
            s.cursorX = 0;
        if (s.cursorX >= 22 && s.cursorX <= 34)
            s.cursorX = 8;
        if (s.cursorX >= 36 && s.cursorX <= 48)
            s.cursorX = 22;
    } else {
        if (s.cursorX >= 22 && s.cursorX <= 34)
            s.cursorX = 36;
        if (s.cursorX >= 8 && s.cursorX <= 20)
            s.cursorX = 22;
        if (s.cursorX >= 0 && s.cursorX <= 6)
            s.cursorX = 8;
    }
    RemoveSelection();
    r.redraw = true;
}

void PatternEditor::getColsToEdit(bool& envelope, bool& noise, std::array<bool, 3>& tone, bool allPat) const
{
    if (allPat) {
        envelope = noise = true;
        tone = {true, true, true};
        return;
    }
    envelope = noise = false;
    tone = {false, false, false};
    const int x = st().cursorX;
    if (x < 4)
        envelope = true;
    else if (x < 8)
        noise = true;
    else
        tone[static_cast<size_t>(channelAt(x))] = true;
}

EditorRequests PatternEditor::InsertLine(bool allColumns)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    RemoveSelection();
    ChipState& s = st();
    const int i = CurrentPatternLine();
    vt::Pattern* p = pattern(s.patternIndex);
    if (!p || i < 0 || i >= p->Length)
        return r;
    UndoRecord& u = addUndo(ChangeAction::PatternInsertLine, 0, 0);
    u.pattern = std::make_unique<vt::Pattern>(*p);
    bool env, noise;
    std::array<bool, 3> tone;
    getColsToEdit(env, noise, tone, allColumns);
    // (the C# loop ran down to j == i and read line i - 1: out of range on line 0)
    if (env) {
        for (int j = vt::MaxPatternLength - 1; j > i; j--)
            p->Lines[static_cast<size_t>(j)].Envelope = p->Lines[static_cast<size_t>(j - 1)].Envelope;
        p->Lines[static_cast<size_t>(i)].Envelope = 0;
    }
    if (noise) {
        for (int j = vt::MaxPatternLength - 1; j > i; j--)
            p->Lines[static_cast<size_t>(j)].Noise = p->Lines[static_cast<size_t>(j - 1)].Noise;
        p->Lines[static_cast<size_t>(i)].Noise = 0;
    }
    for (size_t c = 0; c < 3; c++) {
        if (!tone[c])
            continue;
        for (int j = vt::MaxPatternLength - 1; j > i; j--)
            p->Lines[static_cast<size_t>(j)].Channel[c] = p->Lines[static_cast<size_t>(j - 1)].Channel[c];
        p->Lines[static_cast<size_t>(i)].Channel[c] = vt::ChannelLine();
    }
    u.newParams.cursorY = s.cursorY;
    u.newParams.shownFrom = s.shownFrom;
    r.modified = r.lengthChanged = r.redraw = true;
    return r;
}

EditorRequests PatternEditor::RemoveLine(bool allColumns)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    RemoveSelection();
    ChipState& s = st();
    const int i = CurrentPatternLine();
    vt::Pattern* p = pattern(s.patternIndex);
    if (!p || i < 0 || i >= p->Length)
        return r;
    UndoRecord& u = addUndo(ChangeAction::PatternDeleteLine, 0, 0);
    u.pattern = std::make_unique<vt::Pattern>(*p);
    bool env, noise;
    std::array<bool, 3> tone;
    getColsToEdit(env, noise, tone, allColumns);
    constexpr size_t last = vt::MaxPatternLength - 1;
    if (env) {
        for (int j = i + 1; j < vt::MaxPatternLength; j++)
            p->Lines[static_cast<size_t>(j - 1)].Envelope = p->Lines[static_cast<size_t>(j)].Envelope;
        p->Lines[last].Envelope = 0;
    }
    if (noise) {
        for (int j = i + 1; j < vt::MaxPatternLength; j++)
            p->Lines[static_cast<size_t>(j - 1)].Noise = p->Lines[static_cast<size_t>(j)].Noise;
        p->Lines[last].Noise = 0;
    }
    for (size_t c = 0; c < 3; c++) {
        if (!tone[c])
            continue;
        for (int j = i + 1; j < vt::MaxPatternLength; j++)
            p->Lines[static_cast<size_t>(j - 1)].Channel[c] = p->Lines[static_cast<size_t>(j)].Channel[c];
        p->Lines[last].Channel[c] = vt::ChannelLine();
    }
    u.newParams.cursorY = s.cursorY;
    u.newParams.shownFrom = s.shownFrom;
    r.modified = r.lengthChanged = r.redraw = true;
    return r;
}

EditorRequests PatternEditor::ClearLine(bool allColumns)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    RemoveSelection();
    ChipState& s = st();
    const int i = CurrentPatternLine();
    vt::Pattern* p = pattern(s.patternIndex);
    if (!p || i < 0 || i >= p->Length)
        return r;
    UndoRecord& u = addUndo(ChangeAction::PatternClearLine, 0, 0);
    u.pattern = std::make_unique<vt::Pattern>(*p);
    bool env, noise;
    std::array<bool, 3> tone;
    getColsToEdit(env, noise, tone, allColumns);
    vt::Line& ln = p->Lines[static_cast<size_t>(i)];
    if (env)
        ln.Envelope = 0;
    if (noise)
        ln.Noise = 0;
    for (size_t c = 0; c < 3; c++)
        if (tone[c])
            ln.Channel[c] = vt::ChannelLine();
    doStep(i, true, false);
    u.newParams.cursorY = s.cursorY;
    u.newParams.shownFrom = s.shownFrom;
    r.modified = r.lengthChanged = r.redraw = true;
    return r;
}

void PatternEditor::keyDoNoteKey(int code, const Modifiers& m, EditorRequests& r)
{
    int note = NoteKeyOf(code);
    if (note == -3)
        return;
    r.handled = true;
    if (note > 32) {
        SetOctave(note & 31);
        r.settingsChanged = true;
        return;
    }
    if (note >= 0) {
        note += (octave_ - 1) * 12;
        if (m.shift)
            note += 12;
        if (note >= 96)
            return;
    }
    ChipState& s = st();
    s.keyPressed = code;
    validatePattern(s.patternIndex);
    const int i = CurrentPatternLine();
    if (i < 0 || i >= patternLength())
        return;
    if (!m.shift)
        RemoveSelection();
    const int j = CurrentChannel();
    const int before = s.changeCount;
    changeNote(s.patternIndex, i, j, note, r);
    // no duplicated params for R--
    if (code != 'A')
        duplicateNoteParams(s.patternIndex, i, j);
    // the redo of "note and params" sets what the line really got
    if (s.changeCount > before) {
        UndoRecord& u = *s.changeList[static_cast<size_t>(s.changeCount - 1)];
        if (u.action == ChangeAction::ChangeNoteAndParams)
            u.newChannel = pattern(s.patternIndex)->Lines[static_cast<size_t>(i)].Channel[static_cast<size_t>(j)];
    }
    doAutoEnv(s.patternIndex, i, j, r);
    doStep(i, true, false);
    restartPlayingNote(i, r);
    r.redraw = true;
}

void PatternEditor::keyDoNoteInEnvelope(int code, const Modifiers& m, EditorRequests& r)
{
    int note = NoteKeyOf(code);
    if (note == -3)
        return;
    r.handled = true;
    if (note > 32) {
        SetOctave(note & 31);
        r.settingsChanged = true;
        return;
    }
    if (note < 0)
        return;
    note += (octave_ - 1) * 12;
    if (m.shift)
        note += 12;
    else if (m.control)
        note -= 12;
    if (note < 0 || note >= 96)
        return;
    ChipState& s = st();
    vt::Pattern& p = validatePattern(s.patternIndex);
    const int y = CurrentPatternLine();
    if (y < 0 || y >= p.Length)
        return;
    const int envelope = EnvelopeForNote(s.vtm->NoteTable, note, autoEnv0, autoEnv1, 16.0);
    const int old = p.Lines[static_cast<size_t>(y)].Envelope;
    if (!undoWorking_) {
        UndoRecord& u = addUndo(ChangeAction::ChangeEnvelopePeriod, old, envelope);
        u.line = y;
    }
    p.Lines[static_cast<size_t>(y)].Envelope = static_cast<uint16_t>(envelope);
    r.modified = true;
    if (!m.shift)
        RemoveSelection();
    s.keyPressed = code;
    doStep(y, true, false);
    restartPlayingNote(y, r);
    r.redraw = true;
}

void PatternEditor::keyDoOtherKeys(int code, EditorRequests& r)
{
    ChipState& s = st();
    int max;
    if (std::find(std::begin(SamPoses), std::end(SamPoses), s.cursorX) != std::end(SamPoses))
        max = 31;
    else if (std::find(std::begin(OrnPoses), std::end(OrnPoses), s.cursorX) != std::end(OrnPoses))
        max = 15;  // the C# allowed 31 (a sample's range) for ornaments: there are 16
    else if (s.cursorX == 5)
        max = vt::Main::DecBaseNoiseOn ? 3 : 1;
    else if (s.cursorX == 6 && vt::Main::DecBaseNoiseOn)
        max = 9;
    else
        max = 15;
    int n;
    if (code >= '0' && code <= '9')
        n = code - '0';
    else if (code >= 'A' && code <= 'Z')
        n = code - 'A' + 10;
    else
        return;
    if (n < 0 || n > max)
        return;
    r.handled = true;
    s.keyPressed = code;
    vt::Pattern& p = validatePattern(s.patternIndex);
    const int i = CurrentPatternLine();
    if (i < 0 || i >= p.Length)
        return;
    RemoveSelection();
    const int c = channelAt(s.cursorX);
    changeTracks(s.patternIndex, i, c, s.cursorX, n, true, r);
    if (s.cursorX == 13 || s.cursorX == 27 || s.cursorX == 41)
        doAutoEnv(s.patternIndex, i, c, r);
    doStep(i, true, false);
    restartPlayingNote(i, r);
    r.redraw = true;
}

void PatternEditor::keyPageUp(const Modifiers& m, EditorRequests& r)
{
    ChipState& s = st();
    r.redraw = true;
    if (m.control) {
        s.shownFrom -= 8;
        if (s.shownFrom < 0) {
            if (vt::Main::MoveBetweenPatterns)
                betweenPatternsUp(r);
            else
                s.shownFrom = 0;
        }
        s.cursorY = centerLineIndex_;
        if (m.shift)
            showSelection();
        else
            RemoveSelection();
        return;
    }
    if (CurrentPatternLine() == 0 && !m.shift) {
        if (vt::Main::MoveBetweenPatterns)
            betweenPatternsUp(r);
        else {
            s.shownFrom = patternLength() - 1;
            s.cursorY = centerLineIndex_;
            RemoveSelection();
        }
    } else if (s.cursorY == centerLineIndex_ || s.cursorY == 0) {
        s.shownFrom -= 16;
        if (s.shownFrom < 0) {
            if (vt::Main::MoveBetweenPatterns)
                betweenPatternsUp(r);
            else
                s.shownFrom = 0;
        }
        if (CurrentPatternLine() < 0)
            s.cursorY = centerLineIndex_ - s.shownFrom;
        if (m.shift)
            showSelection();
        else
            RemoveSelection();
    } else {
        s.cursorY = centerLineIndex_ - s.shownFrom;
        if (s.cursorY < 0)
            s.cursorY = 0;
        if (m.shift)
            showSelection();
        else
            RemoveSelection();
    }
}

void PatternEditor::keyPageDown(const Modifiers& m, EditorRequests& r)
{
    ChipState& s = st();
    const int len = patternLength();
    r.redraw = true;
    if (m.control) {
        s.shownFrom += 8;
        if (s.shownFrom >= len) {
            if (vt::Main::MoveBetweenPatterns)
                betweenPatternsDown(r);
            else
                s.shownFrom = len - 1;
        }
        s.cursorY = centerLineIndex_;
        if (m.shift)
            showSelection();
        else
            RemoveSelection();
        return;
    }
    if (CurrentPatternLine() == len - 1) {
        if (!m.shift) {
            if (vt::Main::MoveBetweenPatterns)
                betweenPatternsDown(r);
            else {
                s.shownFrom = 0;
                s.cursorY = centerLineIndex_;
                RemoveSelection();
            }
        }
    } else if (s.cursorY == centerLineIndex_ || s.cursorY == visibleLineCount_ - 1) {
        s.shownFrom += 16;
        if (s.shownFrom >= len)
            s.shownFrom = len - 1;
        if (CurrentPatternLine() >= len)
            s.cursorY = len - s.shownFrom + centerLineIndex_ - 1;
        if (m.shift)
            showSelection();
        else
            RemoveSelection();
    } else {
        s.cursorY = len - s.shownFrom + centerLineIndex_ - 1;
        if (s.cursorY >= visibleLineCount_)
            s.cursorY = visibleLineCount_ - 1;
        if (m.shift)
            showSelection();
        else
            RemoveSelection();
    }
}

void PatternEditor::doDiffSlide(EditorRequests& r)
{
    ChipState& s = st();
    const int chan = channelAt(s.cursorX);
    vt::Pattern& p = validatePattern(s.patternIndex);
    const int spos = CurrentPatternLine();
    if (spos < 0 || spos >= p.Length)
        return;
    const int snote = p.Lines[static_cast<size_t>(spos)].Channel[static_cast<size_t>(chan)].Note;
    if (snote < 0)  // (the C# tested == 0)
        return;
    int epos = spos, enote = snote;
    for (int y = spos + 1; y < p.Length; y++) {
        epos = y;
        enote = p.Lines[static_cast<size_t>(y)].Channel[static_cast<size_t>(chan)].Note;
        if (enote >= 0)
            break;
    }
    if (enote < 0 || enote == snote)
        return;
    const int sfreq = vt::VTModule::GetNoteFreq(s.vtm->NoteTable, snote);
    const int efreq = vt::VTModule::GetNoteFreq(s.vtm->NoteTable, enote);
    const int len = std::abs(epos - spos) * std::max<int>(1, s.vtm->InitialDelay);
    int diff = std::abs(efreq - sfreq) / len;
    if (diff == 0)
        diff = 1;
    SavePatternUndo();
    vt::AdditionalCommand& ac = p.Lines[static_cast<size_t>(spos)].Channel[static_cast<size_t>(chan)].AdditionalCommand;
    ac.Number = efreq > sfreq ? 1 : 2;
    ac.Delay = 1;
    ac.Parameter = static_cast<uint8_t>(diff);
    SavePatternRedo();
    r.modified = r.redraw = true;
}

void PatternEditor::openSampleOrnament(EditorRequests& r)
{
    ChipState& s = st();
    if (std::find(std::begin(SamPoses), std::end(SamPoses), s.cursorX) == std::end(SamPoses) &&
        std::find(std::begin(OrnPoses), std::end(OrnPoses), s.cursorX) == std::end(OrnPoses))
        return;
    const int line = CurrentPatternLine();
    const vt::Pattern* p = ShownPattern();
    if (p && line >= 0 && line < p->Length) {
        const int ch = CurrentChannel();
        auto find = [&](auto get) {
            for (int i = line; i >= 0; i--) {
                const int v = get(p->Lines[static_cast<size_t>(i)].Channel[static_cast<size_t>(ch)]);
                if (v != 0)
                    return v;
            }
            return 0;
        };
        const int sample = find([](const vt::ChannelLine& c) { return static_cast<int>(c.Sample); });
        const int ornament = find([](const vt::ChannelLine& c) { return static_cast<int>(c.Ornament); });
        int note = -1;
        for (int i = line; i >= 0; i--)
            if (p->Lines[static_cast<size_t>(i)].Channel[static_cast<size_t>(ch)].Note != -1) {
                note = p->Lines[static_cast<size_t>(i)].Channel[static_cast<size_t>(ch)].Note;
                break;
            }
        // the test line gets the note and its parameters (C# copied them to ReservedPattern line 0)
        vt::ChannelLine& tl = s.vtm->ReservedPattern.Lines[0].Channel[0];
        const vt::ChannelLine& here = p->Lines[static_cast<size_t>(line)].Channel[static_cast<size_t>(ch)];
        tl = here;
        tl.Note = static_cast<int8_t>(note);
        tl.Sample = static_cast<uint8_t>(sample);
        tl.Ornament = static_cast<uint8_t>(ornament);
        if (tl.Volume == 0)
            tl.Volume = static_cast<int8_t>(find([](const vt::ChannelLine& c) { return static_cast<int>(c.Volume); }));
        if (tl.Envelope == 0)
            tl.Envelope = static_cast<uint8_t>(find([](const vt::ChannelLine& c) { return static_cast<int>(c.Envelope); }));
        if (s.cursorX == 12 || s.cursorX == 26 || s.cursorX == 40)
            r.openSample = sample;
        else
            r.openOrnament = ornament;
        r.openNote = note;
    }
}

EditorRequests PatternEditor::OnKeyDown(const KeyEvent& e)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    if (!Module())
        return r;
    const int vk = VkOf(e);
    if (vk == 0)
        return r;
    const Modifiers& m = e.mods;
    const bool none = !m.shift && !m.control && !m.alt;
    ChipState& s = st();
    const int line0 = s.shownFrom, pos0 = s.positionIndex, chip0 = chip_;
    auto done = [&]() {
        r.handled = true;
        r.redraw = true;
        if (st().shownFrom != line0 || st().positionIndex != pos0 || chip_ != chip0)
            synchronizeModules();
        return r;
    };

    // ---- Menu shortcuts and the MainForm hotkeys (WinForms saw them first)
    if (m.control && !m.alt) {
        if (vk == 'Z') {
            r.Merge(m.shift ? Redo() : Undo());
            return done();
        }
        if (!m.shift) {
            switch (vk) {
            case 'X': r.Merge(Cut()); return done();
            case 'C': r.Merge(Copy()); return done();
            case 'V': r.Merge(Paste(false)); return done();
            case 'E': autoEnv = !autoEnv; r.settingsChanged = true; return done();
            case 'R': autoStep = !autoStep; r.settingsChanged = true; return done();
            default: break;
            }
            if (vk >= '0' && vk <= '9') {
                autoStepValue = vk - '0';
                r.settingsChanged = true;
                return done();
            }
            if (vk == VkNumPad0) {
                autoEnv = !autoEnv;
                r.settingsChanged = true;
                return done();
            }
        } else {
            switch (vk) {
            case 'M': r.Merge(CopyToModPlug()); return done();
            case 'R': r.Merge(CopyToRenoise()); return done();
            case 'F': r.Merge(CopyToFamiTracker()); return done();
            case VkQuestion: r.Merge(ExpandPattern()); return done();
            case VkMultiply:
            case VkDivide: r.Merge(CompressPattern()); return done();
            case VkPipe: doDiffSlide(r); return done();
            default: break;
            }
        }
    }
    if (m.shift && !m.control && !m.alt) {
        if (vk == VkEscape) {
            useLastNoteParams = !useLastNoteParams;
            r.settingsChanged = true;
            return done();
        }
        if (vk == VkTilde) {
            vt::Main::MoveBetweenPatterns = !vt::Main::MoveBetweenPatterns;
            r.settingsChanged = true;
            return done();
        }
    }
    if (m.alt && !m.control) {
        if (vk == 'E') {
            ToggleStdAutoEnv();
            r.settingsChanged = true;
            return done();
        }
        // Alt+1..8: octave
        if (vk >= '1' && vk <= '8') {
            SetOctave(vk - '0');
            r.settingsChanged = true;
            return done();
        }
    }
    if ((vk == VkAdd || vk == VkSubtract) && !m.alt) {
        int t = 1;
        if (m.control && m.shift)
            t = 5;
        else if (m.control)
            t = 12;
        else if (m.shift)
            t = 3;
        r.Merge(TransposeSelection(vk == VkAdd ? t : -t));
        return done();
    }
    if (vk == VkSpace && none) {
        r.playStop = true;
        r.handled = true;
        return r;
    }
    if (vk == VkHome && !m.alt) {
        if (m.control)
            jumpToPatStart(m.shift);
        else
            jumpToLineStart(m.shift);
        return done();
    }
    if (vk == VkEnd && !m.alt) {
        if (m.control)
            jumpToPatEnd(m.shift);
        else
            jumpToLineEnd(m.shift);
        return done();
    }

    // ---- Tracks_KeyDown
    if (m.control && vk == VkReturn &&
        (s.cursorX == 12 || s.cursorX == 14 || s.cursorX == 26 || s.cursorX == 28 || s.cursorX == 40 ||
         s.cursorX == 42)) {
        openSampleOrnament(r);
        r.handled = true;
        return r;
    }

    // with a selection, = and - transpose
    if ((vk == VkPlus || vk == VkMinus) && IsSelected() && !m.alt) {
        int t = 1;
        if (m.control && m.shift)
            t = 5;
        else if (m.control)
            t = 12;
        else if (m.shift)
            t = 3;
        if (!mouseDown_)
            r.Merge(TransposeSelection(vk == VkPlus ? t : -t));
        return done();
    }

    switch (vk) {
    case VkDown:
        if (m.control) {
            s.shownFrom = patternLength() - 1;
            s.cursorY = centerLineIndex_;
            if (m.shift)
                showSelection();
            else
                RemoveSelection();
        } else
            keyDoCursorDown(m, r);
        return done();
    case VkUp:
        if (m.control) {
            s.shownFrom = 0;
            s.cursorY = centerLineIndex_;
            if (m.shift)
                showSelection();
            else
                RemoveSelection();
        } else
            keyDoCursorUp(m, r);
        return done();
    case VkLeft:
        keyDoCursorLeft(m, r);
        return done();
    case VkRight:
        keyDoCursorRight(m, r);
        return done();
    case VkTab:
        keyDoNextColumn(m, r);
        return done();
    case VkCapital:
    case VkMultiply:
        if (s.cursorX >= 8 && none) {
            r.toggleSoloChannel = true;
            r.soloChannel = channelAt(s.cursorX);
        }
        r.handled = true;
        return r;
    case VkDivide:
        if (none) {
            vt::Main::EnvelopeAsNote = !vt::Main::EnvelopeAsNote;
            r.settingsChanged = true;
        }
        return done();
    case VkPrior:
        keyPageUp(m, r);
        return done();
    case VkNext:
        keyPageDown(m, r);
        return done();
    case VkInsert:
        if (none)
            r.Merge(InsertLine(false));
        else if (m.shift && !m.control)
            r.Merge(Paste(false));
        else if (m.control && !m.shift)
            r.Merge(Copy());
        return done();
    case VkBack:
        if (m.shift) {
            const int i = CurrentPatternLine();
            if (i >= 0 && i < patternLength())
                doStep(i, false, false);
        } else
            r.Merge(RemoveLine(m.control));
        return done();
    case VkDelete:
        if (m.shift)
            r.Merge(Cut());
        else if (m.control)
            r.Merge(ClearLine(true));  // (the C# reached its ClearLine only with a mouse button down)
        else if (!mouseDown_) {
            if (IsEnvelopePos(s.cursorX) && !IsSelected()) {
                // C# zeroed the whole period, without undo: here with one
                const int i = CurrentPatternLine();
                vt::Pattern* p = pattern(s.patternIndex);
                if (p && i >= 0 && i < p->Length && p->Lines[static_cast<size_t>(i)].Envelope != 0) {
                    UndoRecord& u = addUndo(ChangeAction::ChangeEnvelopePeriod, p->Lines[static_cast<size_t>(i)].Envelope, 0);
                    u.line = i;
                    p->Lines[static_cast<size_t>(i)].Envelope = 0;
                    r.modified = true;
                }
            }
            r.Merge(ClearSelection());
            doStep(CurrentPatternLine(), true, false);
        }
        return done();
    case VkTilde:
        if (none) {
            r.focusPositions = true;
            r.handled = true;
            return r;
        }
        break;
    case VkNumPad0:
        if (!m.control) {
            autoEnv = !autoEnv;
            r.settingsChanged = true;
        }
        return done();
    case VkSpace:
        autoStep = !autoStep;
        r.settingsChanged = true;
        return done();
    case VkReturn:
        if (s.keyPressed != VkReturn) {
            if (m.control) {
                s.returnAfterPlay = true;
                s.returnCursorY = centerLineIndex_;
                s.returnShownFrom = CurrentPatternLine();
                s.returnPosition = s.positionIndex;
            } else
                s.returnAfterPlay = false;
            s.keyPressed = VkReturn;
            validatePattern(s.patternIndex);
            s.shownFrom = CurrentPatternLine();
            s.cursorY = centerLineIndex_;
            RemoveSelection();
            r.playPatternFromLine = true;
            r.loopLine = m.shift;
            r.previewChip = chip_;
            r.previewPosition = s.positionIndex;
            r.previewPattern = s.patternIndex;
            r.previewLineIndex = s.shownFrom;
        }
        return done();
    default:
        break;
    }

    if (m.control && !m.alt && vk == 'Y') {
        r.Merge(RemoveLine(true));
        return done();
    }
    if (m.control && !m.alt && (vk == 'A' || vk == VkNumPad0 + 5)) {
        SelectAll();
        return done();
    }
    if (m.control && !m.alt && vk == 'I') {
        r.Merge(InsertLine(true));
        return done();
    }
    if (s.keyPressed == vk) {
        r.handled = true;  // a held key does not repeat (C# Tracks.KeyPressed)
        return r;
    }
    if (m.alt)
        return r;

    if (IsNotePos(s.cursorX)) {
        if (m.control)
            return r;
        keyDoNoteKey(vk, m, r);
    } else if (IsEnvelopePos(s.cursorX)) {
        if (vt::Main::EnvelopeAsNote || m.shift)
            keyDoNoteInEnvelope(vk, m, r);
        else if (!m.control)
            keyDoOtherKeys(vk, r);
    } else if (!m.control)
        keyDoOtherKeys(vk, r);
    if (!r.handled)
        return r;
    return done();
}

EditorRequests PatternEditor::OnKeyUp(const KeyEvent& e)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    if (!Module())
        return r;
    ChipState& s = st();
    const int vk = VkOf(e);
    if (vk == 0 || s.keyPressed != vk)
        return r;
    s.keyPressed = 0;
    r.handled = true;
    r.stopPreview = true;
    if (s.returnAfterPlay) {
        selectPosition2(s.returnPosition, r);
        s.shownFrom = s.returnShownFrom;
        s.cursorY = s.returnCursorY;
        RemoveSelection();
        synchronizeModules();
        s.returnAfterPlay = false;
    }
    RemoveSelection();
    r.redraw = true;
    return r;
}

// ---------------------------------------------------------------------------
// MIDI (C# TracksMidiNoteOn / TracksMidiNoteOff)

EditorRequests PatternEditor::MidiNoteOn(int note)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    if (!Module() || note < 0 || note >= 96)
        return r;
    ChipState& s = st();
    if (s.currentMidiNote == note)
        return r;
    r.handled = true;
    if (IsChannelPos(s.cursorX)) {
        vt::Pattern& p = validatePattern(s.patternIndex);
        const int i = CurrentPatternLine();
        if (i >= 0 && i < p.Length) {
            const int j = channelAt(s.cursorX);
            s.currentMidiNote = note;
            const int before = s.changeCount;
            changeNote(s.patternIndex, i, j, note, r);
            duplicateNoteParams(s.patternIndex, i, j);
            if (s.changeCount > before) {
                UndoRecord& u = *s.changeList[static_cast<size_t>(s.changeCount - 1)];
                if (u.action == ChangeAction::ChangeNoteAndParams)
                    u.newChannel = p.Lines[static_cast<size_t>(i)].Channel[static_cast<size_t>(j)];
            }
            doAutoEnv(s.patternIndex, i, j, r);
            doStep(i, true, false);
            restartPlayingNote(i, r);
        }
    }
    if (IsEnvelopePos(s.cursorX)) {
        vt::Pattern& p = validatePattern(s.patternIndex);
        const int y = CurrentPatternLine();
        if (y >= 0 && y < p.Length) {
            const int env = EnvelopeForNote(s.vtm->NoteTable, note, autoEnv0, autoEnv1, 16.0);
            const int old = p.Lines[static_cast<size_t>(y)].Envelope;
            UndoRecord& u = addUndo(ChangeAction::ChangeEnvelopePeriod, old, env);
            u.line = y;
            p.Lines[static_cast<size_t>(y)].Envelope = static_cast<uint16_t>(env);
            s.currentMidiNote = note;
            r.modified = true;
            doStep(y, true, false);
            restartPlayingNote(y, r);
        }
    }
    r.redraw = true;
    synchronizeModules();
    return r;
}

EditorRequests PatternEditor::MidiNoteOff(int note)
{
    EditorRequests r;
    if (!Module())
        return r;
    ChipState& s = st();
    if (s.currentMidiNote != note)
        return r;
    r.handled = true;
    r.stopPreview = true;
    s.keyPressed = 0;
    s.currentMidiNote = -1;
    RemoveSelection();
    r.redraw = true;
    return r;
}

// ---------------------------------------------------------------------------
// Mouse (C# TracksMoveCursorMouse, Tracks_MouseDown/Move, Tracks_MouseWheel)

void PatternEditor::moveCursorMouse(int x1, int y1, bool sel, bool mv, bool butRight, EditorRequests& r)
{
    ChipState& s = st();
    if (mv && !s.clicked)
        return;
    int sx1 = s.selectionX, sx2 = s.cursorX;
    if (sx1 > sx2)
        std::swap(sx1, sx2);
    int sy1 = s.selectionY, sy2 = CurrentPatternLine();
    if (sy1 > sy2)
        std::swap(sy1, sy2);

    if (x1 > 48)  // C#: x1 > PatternCharCount - 1 - TracksCursorXLeft
        return;
    const int i = centerLineIndex_ - s.shownFrom;
    int pLen = patternLength();

    if (mv) {
        if (y1 < i)
            y1 = i;
        else if (y1 >= i + pLen)
            y1 = i + pLen - 1;
        x1 = std::clamp(x1, 0, 48);
    } else
        s.clicked = y1 >= i && y1 < i + pLen && x1 >= 0 && !ColSpace(x1);

    auto snapNote = [](int x) {
        if (x >= 9 && x <= 10)
            return 8;
        if (x >= 23 && x <= 24)
            return 22;
        if (x >= 37 && x <= 38)
            return 36;
        return x;
    };
    x1 = snapNote(x1);

    const vt::Position& pl = s.vtm->Positions;
    if (vt::Main::MoveBetweenPatterns && y1 < i && x1 >= 0 && !ColSpace(x1) && s.positionIndex > 0 && !mv) {
        // a click on the previous pattern's lines
        selectPosition2(s.positionIndex - 1, r);
        pLen = patternLength();
        s.shownFrom = std::max(0, pLen - (i - y1));
        s.cursorY = centerLineIndex_;
        s.cursorX = x1;
        RemoveSelection();
    } else if (vt::Main::MoveBetweenPatterns && y1 >= i + pLen && x1 >= 0 && !ColSpace(x1) &&
               s.positionIndex + 1 < pl.Length && !mv) {
        // ... on the next pattern's
        selectPosition2(s.positionIndex + 1, r);
        s.shownFrom = y1 - (i + pLen);
        pLen = patternLength();
        if (s.shownFrom > pLen)
            s.shownFrom = pLen - 1;
        s.cursorY = centerLineIndex_;
        s.cursorX = x1;
        RemoveSelection();
    } else if (y1 >= i && y1 < i + pLen && x1 >= 0) {
        if (butRight && x1 >= sx1 && x1 <= sx2 && y1 >= sy1 + i && y1 <= sy2 + i) {
            // a right click in the selection keeps it (the context menu)
            if (!mv)
                s.clicked = false;
            return;
        }
        if (ColSpace(x1) && IsSelected()) {
            if (x1 < sx1)
                x1++;
            else
                x1--;
        }
        if (ColSpace(x1) && !IsSelected())
            x1--;
        x1 = snapNote(x1);
        if (s.cursorX != x1 || s.cursorY != y1) {
            s.cursorX = x1;
            s.cursorY = y1;
            if (s.cursorY >= visibleLineCount_) {
                s.shownFrom += s.cursorY - visibleLineCount_ + 1;
                s.cursorY = visibleLineCount_ - 1;
            } else if (s.cursorY < 0) {
                s.shownFrom += s.cursorY;
                s.cursorY = 0;
            }
        }
        if (sel)
            showSelection();
        else
            RemoveSelection();
    }
    r.redraw = true;
}

void PatternEditor::wheel(bool up, bool shift, EditorRequests& r)
{
    ChipState& s = st();
    const int len = patternLength();
    if (!up) {
        if (s.shownFrom < len - 1) {
            s.shownFrom++;
            if (s.cursorY > 0 && s.cursorY != centerLineIndex_)
                s.cursorY--;
            else if (!shift)
                RemoveSelection();
        } else if (vt::Main::MoveBetweenPatterns)
            betweenPatternsDown(r);
        else {
            s.shownFrom = 0;
            s.cursorY = centerLineIndex_;
            RemoveSelection();
        }
    } else {
        if (s.shownFrom > 0) {
            s.shownFrom--;
            if (s.cursorY < visibleLineCount_ - 1 && s.cursorY != centerLineIndex_)
                s.cursorY++;
            else if (!shift)
                RemoveSelection();
        } else if (vt::Main::MoveBetweenPatterns)
            betweenPatternsUp(r);
        else {
            s.shownFrom = len - 1;
            s.cursorY = centerLineIndex_;
            RemoveSelection();
        }
    }
    r.redraw = true;
}

EditorRequests PatternEditor::OnMouse(const MouseEvent& e, int col, int row)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    if (!Module())
        return r;
    ChipState& s = st();
    const int line0 = s.shownFrom, pos0 = s.positionIndex;
    switch (e.type) {
    case MouseEvent::Type::Press:
        if (e.button == MouseButton::Left)
            mouseLeft_ = true;
        else if (e.button == MouseButton::Right)
            mouseRight_ = true;
        mouseDown_ = mouseLeft_ || mouseRight_;
        if (e.button != MouseButton::Left && e.button != MouseButton::Right)
            return r;
        r.handled = true;
        if (!trackPlaying)
            moveCursorMouse(col, row, e.mods.shift, false, e.button == MouseButton::Right, r);
        if (e.mods.control && e.button == MouseButton::Left && ctrlClickOpens)
            openSampleOrnament(r);  // Ctrl+click (C# OpenSampleOrnament, unless DisableCtrlClick)
        break;
    case MouseEvent::Type::Release:
        if (e.button == MouseButton::Left)
            mouseLeft_ = false;
        else if (e.button == MouseButton::Right)
            mouseRight_ = false;
        mouseDown_ = mouseLeft_ || mouseRight_;
        if (!mouseDown_)
            s.clicked = false;
        r.handled = true;
        break;
    case MouseEvent::Type::Move:
        if (mouseDown_) {
            r.handled = true;
            if (!trackPlaying)
                moveCursorMouse(col, row, true, true, false, r);
        }
        break;
    case MouseEvent::Type::Wheel: {
        r.handled = true;
        if (trackPlaying)
            break;
        const int steps = std::max(1, static_cast<int>(std::lround(std::fabs(e.wheelDelta))));
        for (int i = 0; i < steps; i++)
            wheel(e.wheelDelta > 0, e.mods.shift, r);
        break;
    }
    }
    if (st().shownFrom != line0 || st().positionIndex != pos0)
        synchronizeModules();
    return r;
}

// ---------------------------------------------------------------------------
// Selection, clipboard

void PatternEditor::selectionRect(int& x1, int& x2, int& y1, int& y2) const
{
    const ChipState& s = st();
    x1 = s.selectionX;
    x2 = s.cursorX;
    if (x1 > x2)
        std::swap(x1, x2);
    y1 = s.selectionY;
    y2 = CurrentPatternLine();
    if (y1 > y2)
        std::swap(y1, y2);
}

void PatternEditor::channelRange(int x1, int x2, int& fromChan, int& toChan) const
{
    fromChan = ChannelFromCursorX(x1);
    toChan = ChannelFromCursorX(x2);
}

EditorRequests PatternEditor::ClearSelection()
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    ChipState& s = st();
    int x1, x2, y1, y2;
    selectionRect(x1, x2, y1, y2);
    const bool one = y1 == y2 && x1 == x2;
    vt::Pattern& p = validatePattern(s.patternIndex);
    y1 = std::max(0, y1);
    y2 = std::min(y2, vt::MaxPatternLength - 1);
    if (!one) {
        UndoRecord& u = addUndo(ChangeAction::PatternClearSelection, 0, 0);
        u.pattern = std::make_unique<vt::Pattern>(p);  // (C# kept the live pattern: its undo did nothing)
        u.newParams.cursorY = s.cursorY;
        u.newParams.shownFrom = s.shownFrom;
    }
    for (int y = y1; y <= y2; y++) {
        int m = x1;
        do {
            const int c = channelAt(m);
            vt::Line& ln = p.Lines[static_cast<size_t>(y)];
            vt::ChannelLine& cl = ln.Channel[static_cast<size_t>(c)];
            if (IsNotePos(m)) {
                if (one)
                    changeNote(s.patternIndex, y, c, -1, r);
                else
                    cl.Note = -1;
            } else if (one) {
                if (!ColSpace(m))
                    changeTracks(s.patternIndex, y, c, m, 0, true, r);
            } else {
                switch (m) {
                case 0: ln.Envelope = static_cast<uint16_t>(ln.Envelope & 0xFFF); break;
                case 1: ln.Envelope = static_cast<uint16_t>(ln.Envelope & 0xF0FF); break;
                case 2: ln.Envelope = static_cast<uint16_t>(ln.Envelope & 0xFF0F); break;
                case 3: ln.Envelope = static_cast<uint16_t>(ln.Envelope & 0xFFF0); break;
                case 5: ln.Noise = static_cast<uint8_t>(ln.Noise & 15); break;
                case 6: ln.Noise = static_cast<uint8_t>(ln.Noise & 0xF0); break;
                case 12: case 26: case 40: cl.Sample = 0; break;
                case 13: case 27: case 41: cl.Envelope = 0; break;
                case 14: case 28: case 42: cl.Ornament = 0; break;
                case 15: case 29: case 43: cl.Volume = 0; break;
                case 17: case 31: case 45: cl.AdditionalCommand.Number = 0; break;
                case 18: case 32: case 46: cl.AdditionalCommand.Delay = 0; break;
                case 19: case 33: case 47: cl.AdditionalCommand.Parameter &= 0x0F; break;
                case 20: case 34: case 48: cl.AdditionalCommand.Parameter &= 0xF0; break;
                default: break;
                }
            }
            if (m >= 48)
                break;
            m++;
            if (ColSpace(m))
                m++;
            else if (m == 9 || m == 23 || m == 37)
                m += 3;
        } while (m <= x2);
    }
    r.modified = r.lengthChanged = r.redraw = true;
    return r;
}

std::string PatternEditor::CopyText()
{
    const vt::VTM* m = Module();
    if (!m)
        return {};
    const ChipState& s = st();
    int x1, x2, y1, y2;
    selectionRect(x1, x2, y1, y2);
    const vt::Pattern* p = ShownPattern();
    const vt::Pattern empty;
    const vt::Pattern& pat = p ? *p : empty;
    y1 = std::max(0, y1);
    y2 = std::min(y2, vt::MaxPatternLength - 1);

    // MainForm.TracksCopy (the sample/ornament editors' "paste pattern")
    SamOrnClipboard& cb = SamOrnClipboard::Get();
    int ch = 0;
    cb.tracks.ornament = cb.tracks.command = false;
    if (x2 >= 8 && x1 <= 8) {
        ch = chanAlloc[0];
        cb.tracks.ornament = x2 >= 14;
        cb.tracks.command = x2 >= 17;
    } else if (x2 >= 22 && x1 <= 22 && x1 > 8) {
        ch = chanAlloc[1];
        cb.tracks.ornament = x2 >= 28;
        cb.tracks.command = x2 >= 31;
    } else if (x2 >= 36 && x1 <= 36 && x1 > 22) {
        ch = chanAlloc[2];
        cb.tracks.ornament = x2 >= 42;  // (C#: x2 >= 36, always true there)
        cb.tracks.command = x2 >= 45;   // (C#: 39)
    }
    cb.tracks.srcVtm = m;
    cb.tracks.pattern = pat;
    cb.tracks.patternIndex = s.patternIndex;
    cb.tracks.positionIndex = s.positionIndex;
    cb.tracks.channel = ch;
    cb.tracks.fromLine = y1;
    cb.tracks.toLine = y2;
    cb.last = LastClipboard::Tracks;

    // VT's own text. Envelope periods are always copied as numbers (C#
    // switched "envelope as note" off around the copy).
    const bool envAsNote = vt::Main::EnvelopeAsNote;
    vt::Main::EnvelopeAsNote = false;
    std::string out = std::string(ClipHeader) + "\r\n";
    for (int i = y1; i <= y2; i++) {
        std::string line = vt::VTModule::GetPatternLineString(&pat, i, chanAlloc, true, true, vt::Main::DecBaseLinesOn,
                                                             vt::Main::DecBaseNoiseOn);
        // the fields start after the line number's '|' (C# indexed the Delphi
        // way: one character off); the field of column x is at left + x
        const size_t left = line.find('|') + 1;
        for (int l = 0; l < x1; l++)
            if (left + static_cast<size_t>(l) < line.size())
                line[left + static_cast<size_t>(l)] = ' ';
        const int from = IsNotePos(x2) ? x2 + 3 : x2 + 1;
        for (int l = from; l < 49 && left + static_cast<size_t>(l) < line.size(); l++)
            line[left + static_cast<size_t>(l)] = ' ';
        out += line + "\r\n";
    }
    vt::Main::EnvelopeAsNote = envAsNote;
    return out;
}

EditorRequests PatternEditor::Copy()
{
    EditorRequests r;
    r.handled = true;
    const std::string text = CopyText();
    if (!text.empty() && clipboardSetText)
        clipboardSetText(text);
    return r;
}

EditorRequests PatternEditor::Cut()
{
    EditorRequests r = Copy();
    r.Merge(ClearSelection());
    return r;
}

EditorRequests PatternEditor::Paste(bool merge)
{
    if (!clipboardGetText) {
        EditorRequests r;
        r.handled = true;
        return r;
    }
    return PasteText(clipboardGetText(), merge);
}

EditorRequests PatternEditor::PasteText(const std::string& clipText, bool merge)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    const std::string text = Trim(clipText);
    if (StartsWithNoCase(text, "ModPlug Tracker")) {
        pasteModPlug(text, r);
        return r;
    }
    if (std::regex_search(text, std::regex(R"(^<\?xml version="1\.0" encoding="UTF-8"\?>\s+<PatternClipboard)",
                                           std::regex::icase)) ||
        (StartsWithNoCase(text, "<?xml") && text.find("<PatternClipboard") != std::string::npos)) {
        pasteRenoise(text, r);
        return r;
    }
    pasteVT(text, merge, r);
    return r;
}

bool PatternEditor::pasteVT(const std::string& text, bool merge, EditorRequests& r)
{
    const std::vector<std::string> lines = SplitLines(text);
    if (lines.empty() || lines[0] != ClipHeader)
        return false;

    static int nums[vt::MaxPatternLength][33];
    for (auto& row : nums)
        for (int& v : row)
            v = -1;

    int l = 0;
    for (size_t li = 1; li < lines.size() && l < vt::MaxPatternLength; li++) {
        std::string s = lines[li];
        // drop the line number ("NN|" or "NNN|"; the field separators are at 4 and 7)
        {
            const size_t bar = s.find('|');
            if (bar != std::string::npos && bar < 4)
                s = s.substr(bar + 1);
        }
        if (s.size() > 49)
            break;
        s.resize(49, ' ');  // trailing blanks may have been trimmed
        int v;
        for (int j = 0; j < 4; j++)
            if (s[static_cast<size_t>(j)] != ' ') {
                if (!vt::VTModule::SGetNumber(std::string(1, s[static_cast<size_t>(j)]), 15, v))
                    return false;
                nums[l][j] = v;
            }
        if (s[5] != ' ') {
            const bool ok = vt::Main::DecBaseNoiseOn ? vt::VTModule::SGetDecNumber(std::string(1, s[5]), 4, v)
                                                     : vt::VTModule::SGetNumber(std::string(1, s[5]), 1, v);
            if (!ok)
                return false;
            nums[l][4] = v;
        }
        if (s[6] != ' ') {
            const bool ok = vt::Main::DecBaseNoiseOn ? vt::VTModule::SGetDecNumber(std::string(1, s[6]), 10, v)
                                                     : vt::VTModule::SGetNumber(std::string(1, s[6]), 15, v);
            if (!ok)
                return false;
            nums[l][5] = v;
        }
        for (int k = 0; k < 3; k++) {
            const size_t b = static_cast<size_t>(8 + k * 14);
            if (s[b] != ' ') {
                if (!vt::VTModule::SGetNote(s.substr(b, 3), v))
                    return false;
                nums[l][6 + k * 9] = v + 256;
            }
            if (s[b + 4] != ' ') {
                if (!vt::VTModule::SGetNumber(std::string(1, s[b + 4]), 31, v))
                    return false;
                nums[l][7 + k * 9] = v;
            }
            for (size_t j = 0; j < 3; j++)
                if (s[b + 5 + j] != ' ') {
                    if (!vt::VTModule::SGetNumber(std::string(1, s[b + 5 + j]), 15, v))
                        return false;
                    nums[l][8 + k * 9 + static_cast<int>(j)] = v;
                }
            for (size_t j = 0; j < 4; j++)
                if (s[b + 9 + j] != ' ') {
                    if (!vt::VTModule::SGetNumber(std::string(1, s[b + 9 + j]), 15, v))
                        return false;
                    nums[l][11 + k * 9 + static_cast<int>(j)] = v;
                }
        }
        l++;
    }
    if (l == 0)
        return false;
    int i = 0;
    while (i <= 32 && nums[0][i] < 0)
        i++;
    if (i == 33)
        return false;
    int j = 32;
    while (j >= 0 && nums[0][j] < 0)
        j--;

    ChipState& st_ = st();
    vt::VTM& vtm = *st_.vtm;
    vt::Pattern& pat = validatePattern(st_.patternIndex);
    UndoRecord& u = addUndo(ChangeAction::InsertPatternFromClipboard, 0, 0);
    u.pattern = std::make_unique<vt::Pattern>(pat);

    int x1, x2, y1, y2;
    selectionRect(x1, x2, y1, y2);
    if (x1 == x2 && y1 == y2) {
        x2 = 48;
        y2 = pat.Length - 1;
    }
    y1 = std::max(0, y1);
    if (l > y2 - y1 + 1)
        l = y2 - y1 + 1;
    const int count = std::max(0, std::min(l, vt::MaxPatternLength - y1));

    for (l = 0; l < count; l++) {
        vt::Line& ln = pat.Lines[static_cast<size_t>(y1 + l)];
        int m = x1;
        int newEnvelope = ln.Envelope;
        int newNoise = ln.Noise;
        vt::AdditionalCommand newCommand[3] = {ln.Channel[0].AdditionalCommand, ln.Channel[1].AdditionalCommand,
                                               ln.Channel[2].AdditionalCommand};
        for (int k = i; k <= j; k++) {
            const int v = nums[l][k];
            if (v >= 0) {
                const int ch = (m - 8) / 14 >= 0 && m >= 8 ? chanAlloc[static_cast<size_t>((m - 8) / 14)] : 0;
                vt::ChannelLine& cl = ln.Channel[static_cast<size_t>(ch)];
                if (IsNotePos(m)) {
                    if (v >= 256 - 2 && (!merge || v != 255))
                        cl.Note = static_cast<int8_t>(v - 256);
                } else if (m == 0 && v >= 256 - 2) {
                    // a note pasted on the envelope: its period
                    if (v - 256 >= 0) {
                        const int e = static_cast<int>(
                            vt::RoundHalfEven(vt::VTModule::GetNoteFreq(vtm.NoteTable, v - 256) / 16.0));
                        newEnvelope = e >= 2 && e < 0x10000 ? e : 0;
                    }
                } else {
                    int sz = 15;
                    if (m == 5)
                        sz = vt::Main::DecBaseNoiseOn ? 3 : 1;
                    else if (m == 6 && vt::Main::DecBaseNoiseOn)
                        sz = 9;
                    else if (m == 12 || m == 26 || m == 40)
                        sz = 31;
                    if (v <= sz) {
                        switch (m) {
                        case 0: newEnvelope = (newEnvelope & 0xFFF) | (v << 12); break;
                        case 1: newEnvelope = (newEnvelope & 0xF0FF) | (v << 8); break;
                        case 2: newEnvelope = (newEnvelope & 0xFF0F) | (v << 4); break;
                        case 3: newEnvelope = (newEnvelope & 0xFFF0) | v; break;
                        case 5:
                            newNoise = vt::Main::DecBaseNoiseOn ? 10 * v + newNoise % 10 : (newNoise & 15) | (v << 4);
                            break;
                        case 6:
                            newNoise = vt::Main::DecBaseNoiseOn ? newNoise / 10 * 10 + v : (newNoise & 0xF0) | v;
                            break;
                        case 12: case 26: case 40:
                            if (!merge || v != 0)
                                cl.Sample = static_cast<uint8_t>(v);
                            break;
                        case 13: case 27: case 41:
                            if (!merge || v != 0)
                                cl.Envelope = static_cast<uint8_t>(v);
                            break;
                        case 14: case 28: case 42:
                            if (!merge || v != 0)
                                cl.Ornament = static_cast<uint8_t>(v);
                            break;
                        case 15: case 29: case 43:
                            if (!merge || v != 0)
                                cl.Volume = static_cast<int8_t>(v);
                            break;
                        case 17: case 31: case 45: newCommand[ch].Number = static_cast<uint8_t>(v); break;
                        case 18: case 32: case 46: newCommand[ch].Delay = static_cast<uint8_t>(v); break;
                        case 19: case 33: case 47:
                            newCommand[ch].Parameter = static_cast<uint8_t>((newCommand[ch].Parameter & 15) | (v << 4));
                            break;
                        case 20: case 34: case 48:
                            newCommand[ch].Parameter = static_cast<uint8_t>((newCommand[ch].Parameter & 0xF0) | v);
                            break;
                        default: break;
                        }
                    }
                }
            }
            // every clipboard field is one column, blank or not
            if (m >= 48)
                break;
            m++;
            if (ColSpace(m))
                m++;
            else if (m == 9 || m == 23 || m == 37)
                m += 3;
            if (m > x2)
                break;
        }
        if (!merge || newEnvelope != 0)
            ln.Envelope = static_cast<uint16_t>(newEnvelope);
        if (!merge || newNoise != 0)
            ln.Noise = static_cast<uint8_t>(newNoise);
        for (size_t c = 0; c < 3; c++)
            if (!merge || newCommand[c].Number != 0)
                ln.Channel[c].AdditionalCommand = newCommand[c];
    }

    st_.cursorY = y1 - st_.shownFrom + centerLineIndex_;
    st_.cursorX = x1;
    if (st_.cursorY < 0 || st_.cursorY >= visibleLineCount_) {
        st_.shownFrom = y1;
        st_.cursorY = centerLineIndex_;
    }
    RemoveSelection();
    doStep(y1, true, false);
    u.newParams.cursorY = st_.cursorY;
    u.newParams.shownFrom = st_.shownFrom;
    r.modified = r.lengthChanged = r.redraw = true;
    return true;
}

void PatternEditor::pasteModPlug(const std::string& text, EditorRequests& r)
{
    ChipState& s = st();
    std::vector<std::string> lines = SplitLines(text);
    if (lines.empty())
        return;
    // "ModPlug Tracker MOD" / " S3M" / " XM" / " IT" / " MPT"
    std::string modType = "MOD";
    {
        const std::string& h = lines[0];
        const size_t sp = h.find_last_of(' ');
        const std::string t = sp == std::string::npos ? h : h.substr(sp + 1);
        if (t == "S3M" || t == "XM" || t == "IT" || t == "MPT")
            modType = t;
    }
    vt::Pattern& pat = validatePattern(s.patternIndex);
    SavePatternUndo();
    const int startChan = ChannelFromCursorX(s.cursorX);
    int patLine = CurrentPatternLine();
    for (size_t li = 1; li < lines.size() && patLine >= 0 && patLine < pat.Length; li++) {
        std::vector<std::string> parts;
        const std::string& ln = lines[li];
        size_t at = ln.find('|');
        while (at != std::string::npos) {
            const size_t next = ln.find('|', at + 1);
            parts.push_back(ln.substr(at + 1, next == std::string::npos ? std::string::npos : next - at - 1));
            at = next;
        }
        int curChan = startChan;
        for (const std::string& p : parts) {
            auto ch = [&](size_t k) { return k < p.size() ? p[k] : '.'; };
            vt::ChannelLine& cl = pat.Lines[static_cast<size_t>(patLine)].Channel[static_cast<size_t>(chanAlloc[static_cast<size_t>(curChan)])];
            cl.Ornament = 0;
            cl.Envelope = 0;
            // note
            if (Blank(ch(0)))
                cl.Note = -1;
            else if (ch(0) == '^' || ch(0) == '=' || ch(0) == '~')
                cl.Note = -2;
            else {
                int n;
                cl.Note = static_cast<int8_t>(vt::VTModule::SGetNote(p.substr(0, 3), n) ? n : -1);
            }
            // instrument (decimal)
            if (!Blank(ch(3)) && !Blank(ch(4)) && std::isdigit(static_cast<unsigned char>(ch(3))) &&
                std::isdigit(static_cast<unsigned char>(ch(4))))
                cl.Sample = static_cast<uint8_t>(((ch(3) - '0') * 10 + (ch(4) - '0')) & 31);
            else
                cl.Sample = 0;
            // volume column "vNN"
            if (std::tolower(static_cast<unsigned char>(ch(5))) == 'v' && std::isdigit(static_cast<unsigned char>(ch(6))) &&
                std::isdigit(static_cast<unsigned char>(ch(7)))) {
                const int num = (ch(6) - '0') * 10 + (ch(7) - '0');
                cl.Volume = static_cast<int8_t>(0xF * num / 64);
            } else
                cl.Volume = 0;
            // effect
            cl.AdditionalCommand = vt::AdditionalCommand();
            if (!Blank(ch(8)) && !Blank(ch(9)) && !Blank(ch(10))) {
                const char fx = static_cast<char>(std::toupper(static_cast<unsigned char>(ch(8))));
                uint8_t num = 0;
                if (modType == "MOD" || modType == "XM") {
                    switch (fx) {
                    case '1': num = 2; break;   // tone slide up
                    case '2': num = 1; break;   // tone slide down
                    case '3': num = 3; break;   // portamento
                    case '4': num = 6; break;   // vibrato
                    case 'F': num = 0xB; break; // speed
                    default: break;
                    }
                } else {
                    switch (fx) {
                    case 'F': num = 2; break;
                    case 'E': num = 1; break;
                    case 'G': num = 3; break;
                    case 'H': num = 6; break;
                    case 'A': num = 0xB; break;
                    default: break;
                    }
                }
                cl.AdditionalCommand.Number = num;
                if (num != 0) {
                    int v = 0;
                    vt::VTModule::SGetNumber(p.substr(9, 2), 255, v);
                    cl.AdditionalCommand.Parameter = static_cast<uint8_t>(v);
                }
                // no Set Tempo
                if (cl.AdditionalCommand.Number == 0xB && cl.AdditionalCommand.Parameter > 0x20)
                    cl.AdditionalCommand = vt::AdditionalCommand();
            }
            if (curChan == 2)
                break;
            curChan++;
        }
        patLine++;
    }
    SavePatternRedo();
    r.modified = r.lengthChanged = r.redraw = true;
}

void PatternEditor::pasteRenoise(const std::string& input, EditorRequests& r)
{
    ChipState& s = st();
    vt::Pattern& pat = validatePattern(s.patternIndex);
    SavePatternUndo();
    const int startChan = ChannelFromCursorX(s.cursorX);
    const auto ic = std::regex::icase;
    std::string txt = input;
    txt = std::regex_replace(txt, std::regex(R"(<\?xml[^>]+>)", ic), "");
    txt = std::regex_replace(txt, std::regex(R"(</?PatternClipboard[^>]+>)", ic), "");
    txt = std::regex_replace(txt, std::regex(R"(</?Columns?>)", ic), "");
    txt = std::regex_replace(txt, std::regex(R"(</?Lines>)", ic), "");
    txt = std::regex_replace(txt, std::regex(R"(<SubColumnMask>[^<]+</SubColumnMask>)", ic), "");
    txt = std::regex_replace(txt, std::regex(R"(\s+)"), "");
    txt = std::regex_replace(txt, std::regex(R"(</ColumnType>)", ic), "</ColumnType>####");

    std::vector<std::string> chans;
    for (size_t at = 0; at < txt.size();) {
        const size_t next = txt.find("####", at);
        const std::string part = txt.substr(at, next == std::string::npos ? std::string::npos : next - at);
        if (!part.empty() && std::regex_search(part, std::regex("<ColumnType>NoteColumn</ColumnType>", ic)))
            chans.push_back(part);
        if (next == std::string::npos)
            break;
        at = next + 4;
    }
    auto match = [&](const char* re, const std::string& s2) {
        std::smatch mm;
        if (std::regex_search(s2, mm, std::regex(re, ic)) && mm.size() > 1)
            return Trim(mm[1].str());
        return std::string();
    };
    int curChan = startChan;
    const std::regex lineRe("<Line[^>]+>", ic);
    for (const std::string& chan : chans) {
        int patLine = CurrentPatternLine();
        std::vector<std::string> lines;
        std::sregex_token_iterator it(chan.begin(), chan.end(), lineRe, -1), end;
        for (; it != end; ++it)
            lines.push_back(*it);
        if (!lines.empty())
            lines.erase(lines.begin());
        for (const std::string& line : lines) {
            if (patLine < 0 || patLine >= pat.Length)
                break;
            vt::ChannelLine& cl = pat.Lines[static_cast<size_t>(patLine)].Channel[static_cast<size_t>(chanAlloc[static_cast<size_t>(curChan)])];
            cl.Ornament = 0;
            cl.Envelope = 0;
            int note = -1, sample = 0, volume = 0;
            std::string v = match("<Note>([^<]+)</Note>", line);
            if (v == "OFF")
                note = -2;
            else if (v.size() == 3) {
                int n;
                note = vt::VTModule::SGetNote(v, n) ? n : -1;
            }
            v = match(R"(<Instrument>(\d+)</Instrument>)", line);
            if (!v.empty())
                sample = (std::atoi(v.c_str()) + 1) & 31;
            v = match(R"(<Volume>(\d+)</Volume>)", line);
            if (!v.empty())
                volume = 0xF * std::atoi(v.c_str()) / 99;
            cl.Note = static_cast<int8_t>(note);
            cl.Sample = static_cast<uint8_t>(sample);
            cl.Volume = static_cast<int8_t>(std::min(volume, 15));
            cl.AdditionalCommand = vt::AdditionalCommand();
            patLine++;
        }
        if (curChan == 2)
            break;
        curChan++;
    }
    SavePatternRedo();
    r.modified = r.lengthChanged = r.redraw = true;
}

std::string PatternEditor::CopyToModPlugText()
{
    if (!Module() || !IsSelected())
        return {};
    int x1, x2, y1, y2;
    selectionRect(x1, x2, y1, y2);
    int fromChan, toChan;
    channelRange(x1, x2, fromChan, toChan);
    const vt::Pattern* p = ShownPattern();
    const vt::Pattern empty;
    const vt::Pattern& pat = p ? *p : empty;
    std::string res = "ModPlug Tracker MOD\r\n";
    for (int line = std::max(0, y1); line <= y2 && line < vt::MaxPatternLength; line++) {
        for (int c = fromChan; c <= toChan; c++) {
            std::string sb = "|...........";
            const vt::ChannelLine& cl = pat.Lines[static_cast<size_t>(line)].Channel[static_cast<size_t>(chanAlloc[static_cast<size_t>(c)])];
            if (cl.Note != -1) {
                const std::string n = vt::VTModule::NoteToStr(cl.Note);
                if (n == "R--")
                    sb.replace(1, 3, "^^^");
                else
                    sb.replace(1, 3, n);
            }
            if (cl.Sample > 0)
                sb.replace(4, 2, Dec2(cl.Sample));
            if (cl.Volume > 0)
                sb.replace(6, 3, "v" + Dec2(cl.Volume * 64 / 0xF));
            if (cl.AdditionalCommand.Number > 0) {
                sb.replace(10, 2, Hex2(cl.AdditionalCommand.Parameter));
                switch (cl.AdditionalCommand.Number) {
                case 2: sb[9] = '1'; break;    // tone slide up
                case 1: sb[9] = '2'; break;    // tone slide down
                case 3: sb[9] = '3'; break;    // portamento
                case 6: sb[9] = '4'; break;    // vibrato
                case 0xB: sb[9] = 'F'; break;  // speed
                default: break;
                }
            }
            res += sb;
        }
        res += "\r\n";
    }
    return res;
}

std::string PatternEditor::CopyToRenoiseText()
{
    if (!Module() || !IsSelected())
        return {};
    int x1, x2, y1, y2;
    selectionRect(x1, x2, y1, y2);
    int fromChan, toChan;
    channelRange(x1, x2, fromChan, toChan);
    const vt::Pattern* p = ShownPattern();
    const vt::Pattern empty;
    const vt::Pattern& pat = p ? *p : empty;
    std::string res = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n";
    res += "<PatternClipboard.BlockBuffer doc_version=\"0\">\r\n";
    res += "<Columns>\r\n";
    for (int c = fromChan; c <= toChan; c++) {
        res += "<Column><Column>\r\n";
        res += "<Lines>\r\n";
        int lineIndex = 0;
        for (int line = std::max(0, y1); line <= y2 && line < vt::MaxPatternLength; line++) {
            const vt::ChannelLine& cl = pat.Lines[static_cast<size_t>(line)].Channel[static_cast<size_t>(chanAlloc[static_cast<size_t>(c)])];
            if (cl.Note == -1 && cl.Sample == 0 && cl.Volume == 0) {
                res += "<Line/>\r\n";
                lineIndex++;
                continue;
            }
            res += "<Line index=\"" + std::to_string(lineIndex) + "\">\r\n";
            res += "<NoteColumns><NoteColumn>\r\n";
            lineIndex++;
            if (cl.Note == -2)
                res += "<Note>OFF</Note>";
            else if (cl.Note != -1)
                res += "<Note>" + vt::VTModule::NoteToStr(cl.Note) + "</Note>";
            if (cl.Sample > 0)
                res += "<Instrument>" + Dec2(cl.Sample - 1) + "</Instrument>";
            if (cl.Volume > 0)
                res += "<Volume>" + Dec2(cl.Volume * 99 / 0xF) + "</Volume>\r\n";
            res += "</NoteColumn></NoteColumns></Line>\r\n";
        }
        res += "</Lines>\r\n";
        res += "<ColumnType>NoteColumn</ColumnType>\r\n";
        res += "<SubColumnMask>true true true false false false false false</SubColumnMask>\r\n";
        res += "</Column>\r\n";
        res += "<Column><Lines>\r\n";
        for (int i = 0; i <= lineIndex; i++)
            res += "<Line/>\r\n";
        res += "</Lines>\r\n";
        res += "<ColumnType>EffectColumn</ColumnType>\r\n";
        res += "<SubColumnMask>false false false false false true true false</SubColumnMask>\r\n";
        res += "</Column>\r\n";
        res += "</Column>\r\n";
    }
    res += "</Columns>\r\n";
    res += "</PatternClipboard.BlockBuffer>\r\n";
    return res;
}

std::vector<uint8_t> PatternEditor::CopyToFamiTrackerData()
{
    std::vector<uint8_t> b;
    if (!Module() || !IsSelected())
        return b;
    int x1, x2, y1, y2;
    selectionRect(x1, x2, y1, y2);
    y1 = std::max(0, y1);
    y2 = std::min(y2, vt::MaxPatternLength - 1);
    int fromChan, toChan;
    channelRange(x1, x2, fromChan, toChan);
    const vt::Pattern* p = ShownPattern();
    const vt::Pattern empty;
    const vt::Pattern& pat = p ? *p : empty;
    PutLE32(b, toChan - fromChan + 1);  // Channels
    PutLE32(b, y2 - y1 + 1);            // Rows
    PutLE32(b, 0);                      // SelectStart
    PutLE32(b, 3);                      // SelectEnd
    PutLE32(b, 0);
    PutLE32(b, 0);
    for (int c = fromChan; c <= toChan; c++) {
        for (int line = y1; line <= y2; line++) {
            const vt::ChannelLine& cl = pat.Lines[static_cast<size_t>(line)].Channel[static_cast<size_t>(chanAlloc[static_cast<size_t>(c)])];
            vt::FamiRow row;
            if (cl.Note == -2)
                row.Note = 0x0E;
            else if (cl.Note >= 0) {
                // the Delphi meant: 1..12 for C..B, and the octave digit
                row.Note = static_cast<uint8_t>(cl.Note % 12 + 1);
                row.Octave = static_cast<uint8_t>(std::min(8, cl.Note / 12 + 1));
            }
            row.Instrument = cl.Sample > 0 ? static_cast<uint8_t>(cl.Sample - 1) : 0x40;
            row.NoteVolume = cl.Volume > 0 ? static_cast<uint8_t>(cl.Volume) : 0x10;
            switch (cl.AdditionalCommand.Number) {
            case 2: row.Fx1Cmd = 0x10; row.Fx1Prm = cl.AdditionalCommand.Parameter; break;
            case 1: row.Fx1Cmd = 0x11; row.Fx1Prm = cl.AdditionalCommand.Parameter; break;
            case 3: row.Fx1Cmd = 0x06; row.Fx1Prm = cl.AdditionalCommand.Parameter; break;
            case 6: row.Fx1Cmd = 0x0B; row.Fx1Prm = cl.AdditionalCommand.Parameter; break;
            case 0xB: row.Fx1Cmd = 0x01; row.Fx1Prm = cl.AdditionalCommand.Parameter; break;
            default: break;
            }
            const uint8_t bytes[vt::FamiRow::Size] = {row.Note,   row.Octave, row.NoteVolume, row.Instrument,
                                                      row.Fx1Cmd, row.Fx2Cmd, row.Fx3Cmd,     row.Fx4Cmd,
                                                      row.Fx1Prm, row.Fx2Prm, row.Fx3Prm,     row.Fx4Prm};
            b.insert(b.end(), bytes, bytes + vt::FamiRow::Size);
        }
    }
    return b;
}

EditorRequests PatternEditor::CopyToModPlug()
{
    EditorRequests r;
    r.handled = true;
    const std::string t = CopyToModPlugText();
    if (t.empty())
        return r;
    SamOrnClipboard::Get().last = LastClipboard::None;
    if (clipboardSetText)
        clipboardSetText(t);
    RemoveSelection();
    r.redraw = true;
    return r;
}

EditorRequests PatternEditor::CopyToRenoise()
{
    EditorRequests r;
    r.handled = true;
    const std::string t = CopyToRenoiseText();
    if (t.empty())
        return r;
    SamOrnClipboard::Get().last = LastClipboard::None;
    if (clipboardSetText)
        clipboardSetText(t);
    RemoveSelection();
    r.redraw = true;
    return r;
}

EditorRequests PatternEditor::CopyToFamiTracker()
{
    EditorRequests r;
    r.handled = true;
    const std::vector<uint8_t> d = CopyToFamiTrackerData();
    if (d.empty())
        return r;
    SamOrnClipboard::Get().last = LastClipboard::None;
    if (clipboardSetBinary)
        clipboardSetBinary(vt::VTModule::FamiClipboardFormatName.c_str(), d);
    RemoveSelection();
    r.redraw = true;
    return r;
}

EditorRequests PatternEditor::PasteFamiTrackerData(const std::vector<uint8_t>& data)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    constexpr size_t headerSize = 24;
    if (!Module() || data.size() < headerSize)
        return r;
    const int channels = GetLE32(data, 4 * 0);
    const int rows = GetLE32(data, 4 * 1);
    const size_t rowCount = (data.size() - headerSize) / vt::FamiRow::Size;
    std::vector<vt::FamiRow> famiRows;
    size_t at = headerSize;
    for (size_t i = 0; i < rowCount; i++)
        famiRows.push_back(vt::FamiRow::Read(data, at));

    ChipState& s = st();
    vt::Pattern& pat = validatePattern(s.patternIndex);
    SavePatternUndo();
    int curChan = ChannelFromCursorX(s.cursorX);
    for (int j = 0; j < channels; j++) {
        int patLine = CurrentPatternLine();
        for (int i = 0; i < rows; i++) {
            const size_t idx = static_cast<size_t>(j) * static_cast<size_t>(rows) + static_cast<size_t>(i);
            if (idx >= famiRows.size() || patLine < 0 || patLine >= pat.Length)
                break;
            const vt::FamiRow& fr = famiRows[idx];
            vt::ChannelLine& cl = pat.Lines[static_cast<size_t>(patLine)].Channel[static_cast<size_t>(chanAlloc[static_cast<size_t>(curChan)])];
            cl.Ornament = 0;
            cl.Envelope = 0;
            if (fr.Note == 0 && fr.Octave == 0)
                cl.Note = -1;
            else if (fr.Note == 14 || fr.Note == 13)
                cl.Note = -2;
            else if (fr.Note >= 1 && fr.Note <= 12) {
                const int n = fr.Note - 1 + (std::clamp<int>(fr.Octave, 1, 8) - 1) * 12;
                cl.Note = static_cast<int8_t>(n);
            } else
                cl.Note = -1;
            cl.Sample = fr.Instrument != 64 ? static_cast<uint8_t>((fr.Instrument + 1) & 31) : 0;
            cl.Volume = fr.NoteVolume <= 0xF ? static_cast<int8_t>(fr.NoteVolume) : 0;
            cl.AdditionalCommand = vt::AdditionalCommand();
            switch (fr.Fx1Cmd) {
            case 0x10: cl.AdditionalCommand.Number = 2; cl.AdditionalCommand.Parameter = fr.Fx1Prm; break;
            case 0x11: cl.AdditionalCommand.Number = 1; cl.AdditionalCommand.Parameter = fr.Fx1Prm; break;
            case 0x06: cl.AdditionalCommand.Number = 3; cl.AdditionalCommand.Parameter = fr.Fx1Prm; break;
            case 0x0B: cl.AdditionalCommand.Number = 6; cl.AdditionalCommand.Parameter = fr.Fx1Prm; break;
            case 0x05: cl.Volume = static_cast<int8_t>(fr.Fx1Prm & 15); break;
            case 0x01:
                if (fr.Fx1Prm < 0x20) {
                    cl.AdditionalCommand.Number = 0xB;
                    cl.AdditionalCommand.Parameter = fr.Fx1Prm;
                }
                break;
            default: break;
            }
            patLine++;
        }
        if (curChan == 2)
            break;
        curChan++;
    }
    SavePatternRedo();
    r.modified = r.lengthChanged = r.redraw = true;
    return r;
}

// ---------------------------------------------------------------------------
// Transposition, expand/compress

void PatternEditor::transposeColumns(int patternIndex, bool isEnvelope, const std::array<bool, 3>& channelTrans,
                                     int fromLine, int toLine, int semitones, bool makeUndo, EditorRequests& r)
{
    vt::VTM& m = *Module();
    if (semitones == 0)
        return;
    vt::Pattern* p = m.Patterns[static_cast<size_t>(patternIndex)].get();
    if (!p)
        return;
    if (!isEnvelope && !channelTrans[0] && !channelTrans[1] && !channelTrans[2])
        return;
    if (toLine >= vt::MaxPatternLength)
        toLine = vt::MaxPatternLength - 1;
    fromLine = std::max(0, fromLine);
    if (fromLine > toLine)
        return;
    std::unique_ptr<vt::Pattern> oldPattern;
    if (makeUndo)
        oldPattern = std::make_unique<vt::Pattern>(*p);
    for (size_t c = 0; c < 3; c++) {
        if (!channelTrans[c])
            continue;
        for (int i = fromLine; i <= toLine; i++) {
            vt::ChannelLine& cl = p->Lines[static_cast<size_t>(i)].Channel[c];
            if (cl.Note >= 0) {
                const int j = cl.Note + semitones;
                if (j >= 0 && j < 96)
                    cl.Note = static_cast<int8_t>(j);
            }
        }
    }
    if (isEnvelope) {
        // (C#: Math.Exp(-semiTones / 12 * ...) divides as integers)
        const double scale = std::exp(static_cast<double>(-semitones / 12) * std::log(2.0));
        for (int i = fromLine; i <= toLine; i++) {
            const int old = p->Lines[static_cast<size_t>(i)].Envelope;
            if (old == 0)
                continue;
            const int note = vt::VTModule::GetNoteByEnvelope2(m.NoteTable, old);
            int scaled;
            if (note > 0) {
                if (note + semitones < 0 || note + semitones >= 96)
                    continue;
                scaled = static_cast<int>(vt::RoundHalfEven(vt::VTModule::GetNoteFreq(m.NoteTable, note + semitones) / 16.0));
            } else
                scaled = static_cast<int>(vt::RoundHalfEven(old * scale));
            if (scaled >= 0 && scaled < 0x10000)
                p->Lines[static_cast<size_t>(i)].Envelope = static_cast<uint16_t>(scaled);
        }
    }
    if (makeUndo) {
        UndoRecord& u = addUndo(ChangeAction::TransposePattern, patternIndex, 0);
        u.pattern = std::move(oldPattern);
    }
    r.modified = r.redraw = true;
}

EditorRequests PatternEditor::TransposeSelection(int semitones)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (semitones == 0 || !Module())
        return r;
    ChipState& s = st();
    int fromX, toX, fromY, toY;
    selectionRect(fromX, toX, fromY, toY);
    vt::Pattern& p = validatePattern(s.patternIndex);
    fromY = std::max(0, fromY);
    toY = std::min(toY, vt::MaxPatternLength - 1);
    if (toX == fromX && (fromX == 15 || fromX == 29 || fromX == 43)) {
        // the volume column: +-1 steps the volume, +-12 every other volume
        SavePatternUndo();
        const int volChan = chanAlloc[static_cast<size_t>((fromX - 8) / 14)];
        int evenVol = 0;
        for (int i = fromY; i <= toY; i++) {
            vt::ChannelLine& cl = p.Lines[static_cast<size_t>(i)].Channel[static_cast<size_t>(volChan)];
            const int v = cl.Volume;
            if (std::abs(semitones) == 1 && v + semitones >= 1 && v + semitones <= 15 && v != 0)
                cl.Volume = static_cast<int8_t>(v + semitones);
            else if (std::abs(semitones) == 12) {
                if (v != 0)
                    evenVol++;
                if (v != 0 && evenVol % 2 == 0) {
                    if (semitones > 0 && v + 1 <= 15)
                        cl.Volume = static_cast<int8_t>(v + 1);
                    if (semitones < 0 && v - 1 >= 1)
                        cl.Volume = static_cast<int8_t>(v - 1);
                }
            }
        }
        SavePatternRedo();
        r.modified = r.redraw = true;
    } else if (fromX == 6 || toX == 6) {
        // the noise column
        SavePatternUndo();
        for (int i = fromY; i <= toY; i++) {
            uint8_t& n = p.Lines[static_cast<size_t>(i)].Noise;
            if (semitones > 0 && n < 31 && n > 0)
                n++;
            if (semitones < 0 && n > 1)
                n--;
        }
        SavePatternRedo();
        r.modified = r.redraw = true;
    } else {
        std::array<bool, 3> trans{};
        trans[static_cast<size_t>(chanAlloc[0])] = fromX <= 8 && toX >= 8;
        trans[static_cast<size_t>(chanAlloc[1])] = fromX <= 22 && toX >= 22;
        trans[static_cast<size_t>(chanAlloc[2])] = fromX <= 36 && toX >= 36;
        transposeColumns(s.patternIndex, fromX <= 3, trans, fromY, toY, semitones, true, r);
    }
    return r;
}

void PatternEditor::checkTracksAfterSizeChanged(int newLength)
{
    ChipState& s = st();
    if (autoHL)
        CalcHLStep();
    if (undoWorking_)
        return;
    if (s.shownFrom >= newLength)
        s.shownFrom = newLength - 1;
    if (s.cursorY > newLength - s.shownFrom - 1 + centerLineIndex_)
        s.cursorY = newLength - s.shownFrom - 1 + centerLineIndex_;
    RemoveSelection();
    if (s.changeCount > 0) {
        UndoRecord& u = *s.changeList[static_cast<size_t>(s.changeCount - 1)];
        u.newParams.shownFrom = s.shownFrom;
        u.newParams.cursorY = s.cursorY;
    }
}

EditorRequests PatternEditor::ExpandPattern()
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    ChipState& s = st();
    const int len = patternLength();
    const int newLen = len * 2;
    if (newLen > vt::MaxPatternLength) {
        r.message = "To Expand Pattern Twice the Original Size it Must be " + std::to_string(vt::MaxPatternLength / 2) +
                    " Lines or Less.";
        return r;
    }
    vt::Pattern& p = validatePattern(s.patternIndex);
    UndoRecord& u = addUndo(ChangeAction::ExpandCompressPattern, 0, 0);
    u.pattern = std::make_unique<vt::Pattern>(p);
    p.Length = newLen;
    for (int i = len - 1; i >= 0; i--) {
        p.Lines[static_cast<size_t>(i * 2)] = p.Lines[static_cast<size_t>(i)];
        p.Lines[static_cast<size_t>(i * 2 + 1)] = vt::Line();
    }
    checkTracksAfterSizeChanged(newLen);
    r.modified = r.lengthChanged = r.positionChanged = r.redraw = true;
    return r;
}

EditorRequests PatternEditor::CompressPattern()
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    ChipState& s = st();
    const int len = patternLength();
    const int newLen = len / 2;
    if (newLen <= 0) {
        r.message = "To Shrink Pattern by Half it Must be 2 Lines or More.";
        return r;
    }
    vt::Pattern& p = validatePattern(s.patternIndex);
    UndoRecord& u = addUndo(ChangeAction::ExpandCompressPattern, 0, 0);
    u.pattern = std::make_unique<vt::Pattern>(p);
    p.Length = newLen;
    for (int i = 0; i < newLen; i++)
        p.Lines[static_cast<size_t>(i)] = p.Lines[static_cast<size_t>(i * 2)];
    for (int i = newLen; i < vt::MaxPatternLength; i++)
        p.Lines[static_cast<size_t>(i)] = vt::Line();
    checkTracksAfterSizeChanged(newLen);
    r.modified = r.lengthChanged = r.positionChanged = r.redraw = true;
    return r;
}


// ---------------------------------------------------------------------------
// Split, pack, swap channels (the C# ChildForm's pattern menu commands)

namespace {

// The original's TPatternsPacker (PatternPacker.pas of Vortex Tracker 2.x),
// which the C# LibVT/PatternPacker.cs broke in porting (ResPattern never
// allocated, the block pointers turned into struct copies, loops one past
// the arrays) and libvt's vt::PatternsPacker keeps as the C# wrote it. The
// lines from..to are cut into blocks of equally spaced non-empty lines; each
// block is written without its empty lines and with a speed command
// (step x speed) at its start and the speed back at its end. Corrections:
// the result's lines start empty (the original cleared only the channels),
// a range with no notes cannot be packed (the original indexed an empty
// block list), and the block list cannot grow without end.
class Packer {
public:
    vt::Pattern* pattern = nullptr;
    int fromLine = -1;
    int toLine = -1;
    std::function<int(int)> speedAfterLine;  // C# RerollToLineNum + PlayArgs.Delay

    bool CantPack()
    {
        if (!pattern || fromLine < 0 || toLine < 0)
            return false;
        init();
        bool notes = false;
        for (int i = fromLine; i <= toLine && !notes; i++)
            notes = !isEmptyLine(i);
        const bool result = !notes || !emptyLinesEnough();
        if (!result)
            validated_ = true;
        return result;
    }

    void Process()
    {
        if (!validated_ || !findBlocks())
            return;
        packBlocks();
        pattern->Length = res_.Length;
        pattern->Lines = res_.Lines;

        toLine = dest_.back().endLine;
        init();
        if (!emptyLinesEnough() || !findBlocks())
            return;
        packBlocks();
        pattern->Length = res_.Length;
        pattern->Lines = res_.Lines;
    }

private:
    struct Block {
        int startLine = 0;
        int endLine = 0;
        int speed = 0;
        int baseSpeed = 0;
        int step = 0;
    };

    vt::Pattern res_;
    bool validated_ = false;
    bool entirePattern_ = false;
    int current_ = 0;  // CurrentBlockNum (SrcBlock / DestBlock)
    std::vector<Block> src_, dest_;
    int restLines_ = 0;

    static bool isEmptyChan(const vt::ChannelLine& c)
    {
        return c.Note == -1 && c.Sample == 0 && c.Ornament == 0 && c.Volume == 0 && c.Envelope == 0 &&
               c.AdditionalCommand.Number == 0 && c.AdditionalCommand.Delay == 0 &&
               c.AdditionalCommand.Parameter == 0;
    }
    bool isEmptyLine(int line) const
    {
        const vt::Line& l = pattern->Lines[static_cast<size_t>(line)];
        return isEmptyChan(l.Channel[0]) && isEmptyChan(l.Channel[1]) && isEmptyChan(l.Channel[2]) && l.Noise == 0 &&
               l.Envelope == 0;
    }
    vt::Line& resLine(int line) { return res_.Lines[static_cast<size_t>(line)]; }
    bool lineHasSpeedCommand(int line)
    {
        const vt::Line& l = resLine(line);
        return l.Channel[0].AdditionalCommand.Number == 0xB || l.Channel[1].AdditionalCommand.Number == 0xB ||
               l.Channel[2].AdditionalCommand.Number == 0xB;
    }
    bool emptyLinesEnough() const
    {
        for (int i = fromLine; i <= toLine; i++)
            if (isEmptyLine(i))
                return true;
        return false;
    }

    void init()
    {
        restLines_ = 0;
        src_.clear();
        dest_.clear();
        res_.Lines.fill(vt::Line());
        entirePattern_ = fromLine == 0 && toLine == pattern->Length - 1;
        // FromLine to a non-empty line
        if (isEmptyLine(fromLine))
            for (int i = fromLine; i <= pattern->Length - 1; i++)
                if (!isEmptyLine(i)) {
                    fromLine = i;
                    break;
                }
        if (isEmptyLine(toLine))
            for (int i = toLine; i >= fromLine; i--)
                if (!isEmptyLine(i)) {
                    restLines_ = toLine - i;
                    toLine = i;
                    break;
                }
    }

    bool findBlocks()
    {
        int emptyLineCounter = 0;
        int line = fromLine;
        int b = 0;
        while (line <= toLine) {
            if (isEmptyLine(line)) {
                line++;
                emptyLineCounter++;
                continue;
            }
            // a non-empty line right after another starts a new block
            if (emptyLineCounter == 0) {
                if (line > fromLine && !src_.empty()) {
                    src_[static_cast<size_t>(b)].endLine = line - 1;
                    dest_[static_cast<size_t>(b)].endLine = line - 1;
                }
                b = static_cast<int>(src_.size());
                src_.push_back({line, -1, 0, 0, 0});
                dest_.push_back({line, -1, 0, 0, 0});
                line++;
                continue;
            }
            emptyLineCounter = 0;
            line++;
        }
        if (src_.empty())
            return false;
        if (src_[static_cast<size_t>(b)].endLine == -1) {
            src_[static_cast<size_t>(b)].endLine = line - 1;
            dest_[static_cast<size_t>(b)].endLine = line - 1;
        }

        // A non-empty line off a block's step: it starts a new block
        b = 0;
        for (;;) {
            calculateBlockSpeed(b);
            const Block sb = src_[static_cast<size_t>(b)];
            line = sb.startLine;
            do {
                if (line == sb.startLine) {
                    line += sb.step;
                    continue;
                }
                if (!isEmptyLine(line - 1)) {
                    if (static_cast<int>(src_.size()) >= vt::MaxPatternLength)
                        return false;
                    src_.insert(src_.begin() + b + 1, src_[static_cast<size_t>(b)]);
                    dest_.insert(dest_.begin() + b + 1, dest_[static_cast<size_t>(b)]);
                    src_[static_cast<size_t>(b + 1)].startLine = line - 1;
                    dest_[static_cast<size_t>(b + 1)].startLine = line - 1;
                    src_[static_cast<size_t>(b)].endLine = line - 2;
                    dest_[static_cast<size_t>(b)].endLine = line - 2;
                    break;
                }
                line += sb.step;
            } while (line < sb.endLine);
            b++;
            if (b > static_cast<int>(src_.size()) - 1)
                break;
        }

        // Empty lines at the bottom: a block of their own
        if (restLines_ > 0) {
            Block rb;
            rb.startLine = src_[static_cast<size_t>(b - 1)].endLine + 1;
            rb.endLine = rb.startLine + restLines_ - 1;
            src_.push_back(rb);
            dest_.push_back(rb);
            calculateBlockSpeed(b);
        }
        return true;
    }

    int getBlockSpeed(int b)
    {
        Block& sb = src_[static_cast<size_t>(b)];
        if (sb.endLine - sb.startLine <= 1) {
            sb.step = sb.endLine - sb.startLine;
            return sb.baseSpeed;
        }
        int notEmptyLine = -1;
        sb.step = sb.endLine - sb.startLine;
        // the smallest distance between the block's non-empty lines
        for (int i = sb.startLine; i <= sb.endLine; i++) {
            if (isEmptyLine(i))
                continue;
            if (notEmptyLine == -1) {
                notEmptyLine = i;
                continue;
            }
            sb.step = std::min(sb.step, i - notEmptyLine);
            notEmptyLine = i;
        }
        return sb.step * sb.baseSpeed;
    }

    void calculateBlockSpeed(int b)
    {
        Block& sb = src_[static_cast<size_t>(b)];
        sb.baseSpeed = speedAfterLine(sb.startLine);
        sb.speed = getBlockSpeed(b);
        Block& db = dest_[static_cast<size_t>(b)];
        db.speed = sb.speed;
        db.baseSpeed = sb.baseSpeed;
        db.step = sb.step;
    }

    void updateSpeedCommands(int line)
    {
        const Block& db = dest_[static_cast<size_t>(current_)];
        vt::Line& l = resLine(line);
        if (line == db.endLine && lineHasSpeedCommand(line))
            return;
        for (auto& c : l.Channel)
            if (c.AdditionalCommand.Number == 0xB) {
                c.AdditionalCommand.Parameter = static_cast<uint8_t>(c.AdditionalCommand.Parameter + db.speed);
                return;
            }
    }

    void setSpeedCommand(int line, int speed, bool startSpeed)
    {
        const Block& db = dest_[static_cast<size_t>(current_)];
        if (!startSpeed && speed == db.speed)
            return;
        if (line == db.endLine && lineHasSpeedCommand(line))
            return;
        vt::Line& l = resLine(line);
        if (startSpeed && lineHasSpeedCommand(line)) {
            for (auto& c : l.Channel)
                if (c.AdditionalCommand.Number == 0xB) {
                    c.AdditionalCommand.Parameter = static_cast<uint8_t>(speed);
                    return;
                }
            return;
        }
        vt::AdditionalCommand& a = l.Channel[0].AdditionalCommand.Number == 0   ? l.Channel[0].AdditionalCommand
                                   : l.Channel[1].AdditionalCommand.Number == 0 ? l.Channel[1].AdditionalCommand
                                                                                : l.Channel[2].AdditionalCommand;
        a.Number = 0xB;
        a.Delay = 0;
        a.Parameter = static_cast<uint8_t>(speed);
    }

    void packBlock()
    {
        const Block& sb = src_[static_cast<size_t>(current_)];
        Block& db = dest_[static_cast<size_t>(current_)];
        if (current_ > 0)
            db.startLine = dest_[static_cast<size_t>(current_ - 1)].endLine + 1;
        int srcLine = sb.startLine;
        const int blockLength = sb.endLine - sb.startLine;
        const int step = std::max(1, sb.step);
        db.endLine = blockLength == 0 ? db.startLine : db.startLine + blockLength / step;

        // one line: copied as it is
        if (db.startLine == db.endLine) {
            resLine(db.startLine) = pattern->Lines[static_cast<size_t>(srcLine)];
            return;
        }
        for (int line = db.startLine; line <= db.endLine; line++) {
            resLine(line) = pattern->Lines[static_cast<size_t>(srcLine)];
            updateSpeedCommands(line);
            if (line < db.endLine)
                srcLine += step;
        }
        setSpeedCommand(db.startLine, db.speed, true);      // the block's speed
        setSpeedCommand(db.endLine, db.baseSpeed, false);   // and the speed back after it
    }

    void speedCommandsCleaner()
    {
        int lastSpeed = -1;
        for (int line = 0; line < vt::MaxPatternLength; line++) {
            if (!lineHasSpeedCommand(line))
                continue;
            int speed = 0;
            vt::AdditionalCommand* cmd = nullptr;
            for (auto& c : resLine(line).Channel)
                if (c.AdditionalCommand.Number == 0xB) {
                    speed = c.AdditionalCommand.Parameter;
                    cmd = &c.AdditionalCommand;
                    break;
                }
            if (lastSpeed == -1) {
                lastSpeed = speed;
                continue;
            }
            if (speed == lastSpeed && cmd) {
                cmd->Number = 0;
                cmd->Parameter = 0;
            }
            lastSpeed = speed;
        }
    }

    void packBlocks()
    {
        for (int b = 0; b < static_cast<int>(src_.size()); b++) {
            current_ = b;
            packBlock();
        }
        if (entirePattern_) {
            res_.Length = dest_.back().endLine + 1;
        } else {
            for (int i = 0; i < dest_.front().startLine; i++)
                resLine(i) = pattern->Lines[static_cast<size_t>(i)];
            int line = dest_.back().endLine;
            for (int srcLine = src_.back().endLine + 1; srcLine <= pattern->Length - 1; srcLine++) {
                line++;
                resLine(line) = pattern->Lines[static_cast<size_t>(srcLine)];
            }
            res_.Length = line + 1;
        }
        speedCommandsCleaner();
    }
};

} // namespace

int PatternEditor::speedAfterLine(int line) const
{
    // C# RerollToLineNum: the player from the song's start to the shown
    // position, then through the pattern's lines up to `line`.
    const ChipState& s = st();
    const vt::VTM& m = *s.vtm;
    int delay = m.InitialDelay;
    if (s.positionIndex > 0 && s.positionIndex < m.Positions.Length)
        vt::VTModule::GetPositionTime(m, s.positionIndex, delay);
    const vt::Pattern* p = ShownPattern();
    if (!p)
        return delay;
    for (int j = 0; j <= line && j < vt::MaxPatternLength; j++)
        for (int k = 2; k >= 0; k--) {
            const vt::AdditionalCommand& ac = p->Lines[static_cast<size_t>(j)].Channel[static_cast<size_t>(k)].AdditionalCommand;
            if (ac.Number == 11 && ac.Parameter != 0) {
                delay = ac.Parameter;
                break;
            }
        }
    return delay;
}

EditorRequests PatternEditor::PackPattern()
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    ChipState& s = st();
    int fromLine, toLine;
    if (!IsSelected()) {
        fromLine = 0;
        toLine = patternLength() - 1;
    } else {
        fromLine = std::min(s.selectionY, CurrentPatternLine());
        toLine = std::max(s.selectionY, CurrentPatternLine());
    }
    if (toLine - fromLine < 2) {
        r.message = "Pattern Block Too Small to Pack.";
        return r;
    }
    Packer packer;
    packer.pattern = &validatePattern(s.patternIndex);
    packer.fromLine = fromLine;
    packer.toLine = toLine;
    packer.speedAfterLine = [this](int line) { return speedAfterLine(line); };
    if (packer.CantPack())
        return r;
    SavePatternUndo();
    packer.Process();
    s.shownFrom = fromLine;
    s.cursorY = centerLineIndex_;
    checkTracksAfterSizeChanged(patternLength());
    SavePatternRedo();
    r.modified = r.lengthChanged = r.positionChanged = r.redraw = true;
    return r;
}

EditorRequests PatternEditor::SplitPattern()
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    ChipState& s = st();
    vt::VTM& m = *s.vtm;
    const int line = s.selectionY;
    const int position = s.positionIndex;
    // The C# went on when InsertPosition could not insert (a full list, no
    // free pattern number) and split into whatever was there; a line at or
    // past the pattern's end made a pattern of no lines.
    if (line <= 0 || position < 0 || position >= m.Positions.Length || m.Positions.Length > vt::MaxPositionIndex)
        return r;
    const int curPattern = s.patternIndex;
    const int curLength = patternLength();
    if (line >= curLength)
        return r;
    // C# GetNewPatternNumber
    const int newPattern = *std::max_element(m.Positions.Value.begin(), m.Positions.Value.end()) + 1;
    if (newPattern > vt::MaxPatternIndex)
        return r;

    SaveTrackUndo();

    // C# InsertPosition(false, false, false): position + 1 shows the new pattern
    const int dest = position + 1;
    m.Positions.Length++;
    for (int i = m.Positions.Length - 1; i > dest; i--) {
        m.Positions.Value[static_cast<size_t>(i)] = m.Positions.Value[static_cast<size_t>(i - 1)];
        m.Positions.Colors[static_cast<size_t>(i)] = m.Positions.Colors[static_cast<size_t>(i - 1)];
    }
    if (dest <= m.Positions.Loop)  // C# ShiftLoopPosition(POS_COPY)
        m.Positions.Loop++;
    m.Positions.Value[static_cast<size_t>(dest)] = newPattern;
    m.Positions.Colors[static_cast<size_t>(dest)] = 0;

    // The lines from `line` on to the new pattern (C#: TracksOp on each
    // channel with the envelope and noise columns, as many lines as the
    // Tracks Manager's line box said; here all of them), then cleared here.
    vt::Pattern& cur = validatePattern(curPattern);
    vt::Pattern& np = validatePattern(newPattern);
    for (int i = 0; i < vt::MaxPatternLength; i++)
        np.Lines[static_cast<size_t>(i)] = i + line < vt::MaxPatternLength ? cur.Lines[static_cast<size_t>(i + line)]
                                                                           : vt::Line();
    for (int i = line; i < vt::MaxPatternLength; i++)
        cur.Lines[static_cast<size_t>(i)] = vt::Line();
    cur.Length = line;
    np.Length = curLength - line;

    s.shownFrom = 0;
    s.cursorY = centerLineIndex_;
    s.cursorX = 8;
    RemoveSelection();
    selectPosition2(dest, r);
    SaveTrackRedo();
    synchronizeModules();
    r.modified = r.lengthChanged = r.positionChanged = r.positionsModified = r.redraw = true;
    return r;
}

EditorRequests PatternEditor::SwapChannels(bool right)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    const int me = chip_;
    ChipState& s = st();
    const int fromX = std::min(s.selectionX, s.cursorX);
    const int toX = std::max(s.selectionX, s.cursorX);
    auto chanOf = [](int x) { return x <= 20 ? 0 : x <= 34 ? 1 : 2; };
    const int fromChan = chanOf(fromX);
    const int toChan = chanOf(toX);
    const int numChans = toChan - fromChan + 1;
    const bool selected = IsSelected();
    const int fromLine = std::min(s.selectionY, CurrentPatternLine());
    const int toLine = std::max(s.selectionY, CurrentPatternLine());

    // allocMap[i]: where shown channel i goes
    std::array<int, 3> allocMap{0, 1, 2};
    if (numChans == 3)
        allocMap = right ? std::array<int, 3>{1, 2, 0} : std::array<int, 3>{2, 0, 1};
    else if (numChans == 2)
        allocMap = fromChan == 0 ? std::array<int, 3>{1, 0, 2} : std::array<int, 3>{0, 2, 1};

    int other = me;
    int target = toChan;
    if (numChans == 1) {
        // one channel swaps with its neighbour; past the ends with the
        // next / previous chip's (C#: TSWindow), or round on one chip
        target = right ? fromChan + 1 : fromChan - 1;
        if (target == 3) {
            target = 0;
            if (chipCount_ > 1)
                other = (me + 1) % chipCount_;
        } else if (target == -1) {
            target = 2;
            if (chipCount_ > 1)
                other = (me + chipCount_ - 1) % chipCount_;
        }
        std::swap(allocMap[static_cast<size_t>(target)], allocMap[static_cast<size_t>(fromChan)]);
    }

    vt::Pattern& pat = validatePattern(s.patternIndex);
    SavePatternUndo();

    // the cursor follows a single channel (C#: the selection moves to it)
    auto moveCursor = [&](ChipState& t) {
        if (selected) {
            t.selectionX = 8 + target * 14;
            t.cursorX = 20 + target * 14;
        } else {
            const int x = std::max(s.cursorX, 8);
            t.cursorX = 8 + (x - 8) % 14 + target * 14;
            t.selectionX = t.cursorX;
        }
    };

    if (other == me) {
        for (int l = fromLine; l <= toLine; l++) {
            vt::Line& line = pat.Lines[static_cast<size_t>(l)];
            const std::array<vt::ChannelLine, 3> original = line.Channel;
            for (int i = 0; i < 3; i++) {
                if (allocMap[static_cast<size_t>(i)] == i)
                    continue;
                const int copyFrom = chanAlloc[static_cast<size_t>(i)];
                const int copyTo = chanAlloc[static_cast<size_t>(allocMap[static_cast<size_t>(i)])];
                line.Channel[static_cast<size_t>(copyTo)] = original[static_cast<size_t>(copyFrom)];
            }
        }
        if (numChans == 1)
            moveCursor(s);
        SavePatternRedo();
    } else {
        // Across chips: the other chip's shown pattern, the same lines. (The
        // C# took the other chip's channel without ChanAlloc, and its
        // cursor's place in the channel from the other chip's cursor.)
        ChipState& o = chips_[static_cast<size_t>(other)];
        st().changeList[static_cast<size_t>(s.changeCount - 1)]->pairedChip = other;
        chip_ = other;
        vt::Pattern& otherPat = validatePattern(o.patternIndex);
        SavePatternUndo();
        o.changeList[static_cast<size_t>(o.changeCount - 1)]->pairedChip = me;
        const size_t fc = static_cast<size_t>(chanAlloc[static_cast<size_t>(fromChan)]);
        const size_t tc = static_cast<size_t>(chanAlloc[static_cast<size_t>(target)]);
        for (int l = fromLine; l <= toLine; l++)
            std::swap(pat.Lines[static_cast<size_t>(l)].Channel[fc], otherPat.Lines[static_cast<size_t>(l)].Channel[tc]);
        o.selectionY = s.selectionY;
        o.selectionVisible = s.selectionVisible;
        o.shownFrom = s.shownFrom;
        o.cursorY = s.cursorY;
        moveCursor(o);
        SavePatternRedo();
        chip_ = me;
        SavePatternRedo();
        // the cursor goes to the other chip (C#: otherModule.Focus())
        chip_ = other;
        r.chipChanged = r.positionChanged = true;
    }
    r.modified = r.redraw = true;
    return r;
}

// ---------------------------------------------------------------------------
// Position list commands

EditorRequests PatternEditor::RenumberPatterns()
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    ChipState& s = st();
    vt::VTM& m = *s.vtm;
    SaveTrackUndo();

    // the new number of each old one, in the order of first use
    std::array<int, vt::MaxPatternCount> newNumber;
    newNumber.fill(-1);
    std::array<std::unique_ptr<vt::Pattern>, vt::MaxPatternCount> newPatterns;
    int next = 0;
    for (int i = 0; i < m.Positions.Length; i++) {
        const int old = m.Positions.Value[static_cast<size_t>(i)];
        if (old < 0 || old > vt::MaxPatternIndex || newNumber[static_cast<size_t>(old)] >= 0)
            continue;
        newNumber[static_cast<size_t>(old)] = next;
        newPatterns[static_cast<size_t>(next)] = std::move(m.Patterns[static_cast<size_t>(old)]);
        next++;
    }
    for (int i = 0; i < vt::MaxPatternCount; i++)
        m.Patterns[static_cast<size_t>(i)] = std::move(newPatterns[static_cast<size_t>(i)]);
    // C# ChangePositionValueNoUndo on each position
    for (int i = 0; i < m.Positions.Length; i++) {
        int& v = m.Positions.Value[static_cast<size_t>(i)];
        if (v >= 0 && v <= vt::MaxPatternIndex) {
            v = newNumber[static_cast<size_t>(v)];
            validatePattern(v);
        }
    }
    // the shown position keeps showing its pattern
    if (s.positionIndex >= 0 && s.positionIndex < m.Positions.Length)
        s.patternIndex = m.Positions.Value[static_cast<size_t>(s.positionIndex)];
    else if (s.patternIndex >= 0 && s.patternIndex <= vt::MaxPatternIndex &&
             newNumber[static_cast<size_t>(s.patternIndex)] >= 0)
        s.patternIndex = newNumber[static_cast<size_t>(s.patternIndex)];
    checkTracksAfterSizeChanged(patternLength());
    SaveTrackRedo();
    r.modified = r.positionsModified = r.positionChanged = r.redraw = true;
    return r;
}

EditorRequests PatternEditor::CleanPatterns(int fromPosition, int toPosition)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    ChipState& s = st();
    vt::VTM& m = *s.vtm;
    fromPosition = std::max(fromPosition, 0);
    toPosition = std::min(toPosition, m.Positions.Length - 1);
    if (fromPosition > toPosition)
        return r;
    SaveTrackUndo();
    std::array<bool, vt::MaxPatternCount> done{};
    for (int i = fromPosition; i <= toPosition; i++) {
        const int p = m.Positions.Value[static_cast<size_t>(i)];
        if (p < 0 || p > vt::MaxPatternIndex || done[static_cast<size_t>(p)])
            continue;
        done[static_cast<size_t>(p)] = true;
        vt::VTModule::CleanPattern(m.Patterns[static_cast<size_t>(p)].get());
    }
    checkTracksAfterSizeChanged(patternLength());
    SaveTrackRedo();
    r.modified = r.lengthChanged = r.positionChanged = r.redraw = true;
    return r;
}

EditorRequests PatternEditor::AutoNumeratePatterns(int position)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    ChipState& s = st();
    vt::VTM& m = *s.vtm;
    const int start = m.Positions.Length;
    if (position < start || position > vt::MaxPositionIndex)
        return r;
    int patternNumber = -1;  // the original: MaxIntValue(Positions.Value)
    for (int i = 0; i < start; i++)
        patternNumber = std::max(patternNumber, m.Positions.Value[static_cast<size_t>(i)]);
    if (patternNumber + 1 > vt::MaxPatternIndex)
        return r;
    // the new patterns are as long as the last position's
    const int lastPattern = m.Positions.Value[static_cast<size_t>(start > 0 ? start - 1 : 0)];
    const vt::Pattern* last = pattern(lastPattern);
    const int lastLength = last ? last->Length : vt::DefaultPatternLength;

    SaveTrackUndo();
    for (int i = start; i <= position; i++) {
        if (++patternNumber > vt::MaxPatternIndex)
            break;
        validatePattern(patternNumber).Length = lastLength;
        m.Positions.Value[static_cast<size_t>(i)] = patternNumber;
        m.Positions.Colors[static_cast<size_t>(i)] = 0;
        m.Positions.Length = i + 1;
    }
    selectPosition2(m.Positions.Length - 1, r);
    SaveTrackRedo();
    synchronizeModules();
    r.modified = r.lengthChanged = r.positionChanged = r.positionsModified = r.redraw = true;
    return r;
}

EditorRequests PatternEditor::ChangePatternsLength(int length, int fromPosition, int toPosition)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    ChipState& s = st();
    vt::VTM& m = *s.vtm;
    if (fromPosition < 0)
        fromPosition = toPosition = s.positionIndex;
    fromPosition = std::max(fromPosition, 0);
    toPosition = std::min(toPosition, m.Positions.Length - 1);
    if (fromPosition > toPosition)
        return r;
    length = std::clamp(length, 1, vt::MaxPatternLength);
    SaveTrackUndo();
    for (int i = fromPosition; i <= toPosition; i++)
        validatePattern(m.Positions.Value[static_cast<size_t>(i)]).Length = length;
    checkTracksAfterSizeChanged(patternLength());
    SaveTrackRedo();
    r.modified = r.lengthChanged = r.positionChanged = r.redraw = true;
    return r;
}

EditorRequests PatternEditor::SetPositionColor(int fromPosition, int toPosition, int color)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    fromPosition = std::max(fromPosition, 0);
    toPosition = std::min(toPosition, vt::MaxPositionIndex);
    if (fromPosition > toPosition)
        return r;
    SavePositionsUndo();
    for (int i = fromPosition; i <= toPosition; i++)
        st().vtm->Positions.Colors[static_cast<size_t>(i)] = color;
    SavePositionsRedo();
    r.modified = r.positionsModified = r.redraw = true;
    return r;
}

EditorRequests PatternEditor::ResetPositionColors()
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    SavePositionsUndo();
    st().vtm->Positions.Colors.fill(0);
    SavePositionsRedo();
    r.modified = r.positionsModified = r.redraw = true;
    return r;
}

// C# PositionsGrid_DragDrop and its nine PositionsGridDragDrop_{Move,Copy,
// Clone}Items{FromLeftToRight,FromLeftToRight2,FromRightToLeft} helpers, with
// ShiftLoopPosition, GetNewPatternNumbers and CloneAndCopyPattern.
EditorRequests PatternEditor::DropPositions(int from, int to, int dest, PositionDrop op)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    EditorRequests r;
    r.handled = true;
    if (!Module())
        return r;
    ChipState& s = st();
    vt::VTM& m = *s.vtm;
    vt::Position& pl = m.Positions;
    const int length = pl.Length;
    if (from > to)
        std::swap(from, to);
    // The C# returned only when dest was the block's first cell: a drop on
    // another of its cells ran none of the helpers but still saved an undo
    // step and shifted the loop position.
    if (from < 0 || to >= length || dest < 0 || dest > length || (dest >= from && dest <= to))
        return r;
    const int n = to - from + 1;
    const bool toRight = dest > to;
    // Where the block starts afterwards. Moved right it ends at dest
    // (MoveItemsFromLeftToRight; on the empty cell, at the list's end:
    // ...LeftToRight2); copied right it goes after dest (CopyItemsFromLeftToRight,
    // ...2 at the end); dropped left it starts at dest (...FromRightToLeft).
    const int start = op == PositionDrop::Move ? (toRight ? std::min(dest, length - 1) - n + 1 : dest)
                                               : (toRight ? std::min(dest + 1, length) : dest);
    const int newLength = op == PositionDrop::Move ? length : length + n;
    // C# IncreaseTrackLength did not check: past 256 positions it overran the arrays.
    if (newLength > vt::MaxPositionCount) {
        r.message = "Not Enough Free Positions: the Position List Holds " + std::to_string(vt::MaxPositionCount) +
                    " at Most.";
        return r;
    }
    // C# GetNewPatternNumbers: numbered on from the highest in the position
    // list. (The C# took the highest of all 256 cells, those past the list's
    // end too, wasting numbers; and returned after saving the undo step when
    // there were too few.)
    int firstNewPattern = 0;
    if (op == PositionDrop::Clone) {
        firstNewPattern = *std::max_element(pl.Value.begin(), pl.Value.begin() + length) + 1;
        if (firstNewPattern + n - 1 > vt::MaxPatternIndex) {
            r.message = "Not Enough Free Pattern Numbers to Clone " + std::to_string(n) + " Pattern" +
                        (n > 1 ? "s" : "") + " (the Last is " + std::to_string(vt::MaxPatternIndex) + ").";
            return r;
        }
    }

    if (op == PositionDrop::Clone)
        SaveTrackUndo();
    else
        SavePositionsUndo();

    std::vector<int> values(pl.Value.begin(), pl.Value.begin() + length);
    std::vector<int> colors(pl.Colors.begin(), pl.Colors.begin() + length);
    std::vector<int> blockValues(values.begin() + from, values.begin() + to + 1);
    const std::vector<int> blockColors(colors.begin() + from, colors.begin() + to + 1);
    int loop = pl.Loop;
    if (op == PositionDrop::Move) {
        values.erase(values.begin() + from, values.begin() + to + 1);
        colors.erase(colors.begin() + from, colors.begin() + to + 1);
        // C# ShiftLoopPosition(POS_MOVE): the loop follows its position
        if (loop >= from && loop <= to) {
            loop += start - from;
        } else {
            if (loop > to)
                loop -= n;
            if (loop >= start)
                loop += n;
        }
    } else {
        if (op == PositionDrop::Clone) {
            // C# CloneAndCopyPattern: the Tracks Manager copied the three
            // channels with the envelope and noise columns, and the length:
            // all of the pattern.
            for (int i = 0; i < n; i++) {
                const int newPattern = firstNewPattern + i;
                const vt::Pattern* src = pattern(blockValues[static_cast<size_t>(i)]);
                const vt::Pattern copy = src ? *src : vt::Pattern();
                vt::Pattern& dst = validatePattern(newPattern);
                if (src)
                    dst = copy;
                blockValues[static_cast<size_t>(i)] = newPattern;
            }
        }
        // C# ShiftLoopPosition(POS_COPY) moved the loop when dest <= loop,
        // also when copying right onto the loop's own cell, where the block
        // goes after it: the loop moves when the block goes before it.
        if (loop >= start)
            loop += n;
    }
    // (The C# helpers' shifts read past the moved cells - one cell past the
    // list for ...LeftToRight2, the copies' sources for CopyItemsFromLeftToRight
    // - which the block then overwrote.)
    values.insert(values.begin() + start, blockValues.begin(), blockValues.end());
    colors.insert(colors.begin() + start, blockColors.begin(), blockColors.end());
    for (int i = 0; i < newLength; i++) {
        pl.Value[static_cast<size_t>(i)] = values[static_cast<size_t>(i)];
        pl.Colors[static_cast<size_t>(i)] = colors[static_cast<size_t>(i)];
    }
    pl.Length = newLength;
    pl.Loop = std::clamp(loop, 0, std::max(newLength - 1, 0));

    // C# PositionMakeSelection(first, last): the first dropped position and
    // its pattern from line 0 (ChangePattern); after a copy / clone the
    // cursor on channel A's note in the middle row.
    s.positionIndex = start;
    changePattern(pl.Value[static_cast<size_t>(start)], r);
    if (op != PositionDrop::Move) {
        s.cursorX = 8;
        s.cursorY = centerLineIndex_;
        RemoveSelection();
    }
    if (op == PositionDrop::Clone)
        SaveTrackRedo();
    else
        SavePositionsRedo();
    synchronizeModules();
    r.modified = r.lengthChanged = r.positionChanged = r.positionsModified = r.redraw = true;
    return r;
}

} // namespace editor
