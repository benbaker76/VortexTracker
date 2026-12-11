// Tests of editor::PatternEditor: keys, mouse, undo, clipboard formats.
// No framework: CHECK prints the failures and main returns their count.

#include "editor/PatternEditor.h"
#include "editor/SamOrnCommon.h"

#include <vt/Helpers.h>
#include <vt/Main.h>
#include <vt/VTM.h>
#include <vt/VTModule.h>

#include <cstdio>
#include <memory>
#include <string>

using namespace editor;

namespace {

int failures = 0;
int checks = 0;

#define CHECK(cond)                                                                 \
    do {                                                                            \
        checks++;                                                                   \
        if (!(cond)) {                                                              \
            failures++;                                                             \
            std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);   \
        }                                                                           \
    } while (0)

#define CHECK_EQ(a, b)                                                                              \
    do {                                                                                            \
        checks++;                                                                                   \
        const long long va = static_cast<long long>(a), vb = static_cast<long long>(b);             \
        if (va != vb) {                                                                             \
            failures++;                                                                             \
            std::printf("%s:%d: CHECK_EQ failed: %s == %lld, %s == %lld\n", __FILE__, __LINE__, #a, \
                        va, #b, vb);                                                                \
        }                                                                                           \
    } while (0)

std::unique_ptr<vt::VTM> MakeModule(int positions = 2)
{
    auto m = std::make_unique<vt::VTM>();
    m->Positions.Length = positions;
    for (int i = 0; i < positions; i++) {
        m->Positions.Value[static_cast<size_t>(i)] = i;
        m->Patterns[static_cast<size_t>(i)] = std::make_unique<vt::Pattern>();
    }
    return m;
}

KeyEvent Ch(char c, bool shift = false, bool ctrl = false, bool alt = false)
{
    KeyEvent e;
    e.key = Key::Character;
    e.text = std::string(1, c);
    e.mods.shift = shift;
    e.mods.control = ctrl;
    e.mods.alt = alt;
    return e;
}

KeyEvent K(Key k, bool shift = false, bool ctrl = false, bool alt = false)
{
    KeyEvent e;
    e.key = k;
    e.mods.shift = shift;
    e.mods.control = ctrl;
    e.mods.alt = alt;
    return e;
}

// press and release
EditorRequests Type(PatternEditor& ed, const KeyEvent& e)
{
    EditorRequests r = ed.OnKeyDown(e);
    ed.OnKeyUp(e);
    return r;
}

vt::Pattern& Pat(vt::VTM& m, int i = 0) { return *m.Patterns[static_cast<size_t>(i)]; }

const vt::ChannelLine& Cell(const vt::VTM& m, int pat, int line, int ch)
{
    return m.Patterns[static_cast<size_t>(pat)]->Lines[static_cast<size_t>(line)].Channel[static_cast<size_t>(ch)];
}

struct Fixture {
    std::unique_ptr<vt::VTM> m = MakeModule();
    PatternEditor ed;
    std::string clip;
    Fixture()
    {
        vt::Main::MoveBetweenPatterns = true;
        vt::Main::EnvelopeAsNote = false;
        vt::Main::DecBaseLinesOn = false;
        vt::Main::DecBaseNoiseOn = false;
        ed.SetVisibleLines(33);
        ed.SetModules(m.get());
        ed.SetOctave(4);
        ed.clipboardSetText = [this](const std::string& s) { clip = s; };
        ed.clipboardGetText = [this] { return clip; };
    }
    void Right(int n = 1)
    {
        for (int i = 0; i < n; i++)
            ed.OnKeyDown(K(Key::Right));
    }
    void Down(int n = 1, bool shift = false)
    {
        for (int i = 0; i < n; i++)
            ed.OnKeyDown(K(Key::Down, shift));
    }
};

void TestGeometry()
{
    Fixture f;
    CHECK_EQ(f.ed.VisibleLineCount(), 33);
    CHECK_EQ(f.ed.CenterLineIndex(), 16);
    CHECK_EQ(f.ed.CursorY(), 16);
    CHECK_EQ(f.ed.CurrentPatternLine(), 0);
    CHECK_EQ(f.ed.CursorX(), 0);
    // the cursor walks the fields: 0 1 2 3 5 6 8 12 13 14 15 17 18 19 20 22 ...
    const int expect[] = {1, 2, 3, 5, 6, 8, 12, 13, 14, 15, 17, 18, 19, 20, 22, 26};
    for (int x : expect) {
        f.Right();
        CHECK_EQ(f.ed.CursorX(), x);
    }
    // left from a sample column jumps over the note
    f.ed.SetCursor(0, 26);
    f.ed.OnKeyDown(K(Key::Left));
    CHECK_EQ(f.ed.CursorX(), 22);
    f.ed.OnKeyDown(K(Key::Left));
    CHECK_EQ(f.ed.CursorX(), 20);
    // Ctrl+Right by field groups
    f.ed.SetCursor(0, 0);
    f.ed.OnKeyDown(K(Key::Right, false, true));
    CHECK_EQ(f.ed.CursorX(), 5);
    f.ed.OnKeyDown(K(Key::Right, false, true));
    CHECK_EQ(f.ed.CursorX(), 8);
    // Tab: next channel's note
    f.ed.SetCursor(0, 15);
    f.ed.OnKeyDown(K(Key::Tab));
    CHECK_EQ(f.ed.CursorX(), 22);
    f.ed.OnKeyDown(K(Key::Tab, true));
    CHECK_EQ(f.ed.CursorX(), 8);
    // End / Home
    f.ed.OnKeyDown(K(Key::End));
    CHECK_EQ(f.ed.CursorX(), 48);
    f.ed.OnKeyDown(K(Key::Home));
    CHECK_EQ(f.ed.CursorX(), 0);
    // right at the end wraps to the start (one chip)
    f.ed.SetCursor(0, 48);
    f.ed.OnKeyDown(K(Key::Right));
    CHECK_EQ(f.ed.CursorX(), 0);
}

void TestNoteEntry()
{
    Fixture f;
    f.ed.SetCursor(0, 8);
    EditorRequests r = f.ed.OnKeyDown(Ch('z'));
    CHECK(r.handled);
    CHECK(r.modified);
    CHECK(r.previewLine);
    CHECK_EQ(r.previewLineIndex, 0);
    CHECK_EQ(r.previewPattern, 0);
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, 36);  // C-4
    // held: no repeat
    f.m->Patterns[0]->Lines[0].Channel[0].Note = -1;
    r = f.ed.OnKeyDown(Ch('z'));
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, -1);
    r = f.ed.OnKeyUp(Ch('z'));
    CHECK(r.stopPreview);
    // Shift: an octave up; '2' is C#
    Type(f.ed, Ch('@', true));  // shift+2 as typed on a US keyboard
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, 13 + 36 + 12);
    Type(f.ed, Ch('a'));
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, -2);  // R--
    Type(f.ed, Ch('k'));
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, -1);  // ---
    // numpad 1-8 set the octave on the note column
    r = f.ed.OnKeyDown(K(Key::Numpad2));
    CHECK(r.settingsChanged);
    CHECK_EQ(f.ed.Octave(), 2);
    f.ed.OnKeyUp(K(Key::Numpad2));
    Type(f.ed, Ch('q'));
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, 12 + 12);  // q = C one octave up: C-3
    // Alt+5: octave 5
    f.ed.OnKeyDown(Ch('5', false, false, true));
    CHECK_EQ(f.ed.Octave(), 5);
    // the note of the top of the keyboard
    f.ed.SetOctave(8);
    Type(f.ed, Ch(']'));
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, 12 + 12);  // past B-8: nothing
    // channel 2 and the channel allocation
    f.ed.SetOctave(1);
    f.ed.SetCursor(3, 22);
    Type(f.ed, Ch('m'));
    CHECK_EQ(Cell(*f.m, 0, 3, 1).Note, 11);
    f.ed.chanAlloc = {2, 1, 0};
    f.ed.SetCursor(4, 8);
    Type(f.ed, Ch('z'));
    CHECK_EQ(Cell(*f.m, 0, 4, 2).Note, 0);
}

void TestAutoStep()
{
    Fixture f;
    f.ed.SetCursor(0, 8);
    // Ctrl+R: auto step on; Ctrl+2: step 2
    f.ed.OnKeyDown(Ch('r', false, true));
    CHECK(f.ed.autoStep);
    f.ed.OnKeyDown(Ch('2', false, true));
    CHECK_EQ(f.ed.autoStepValue, 2);
    Type(f.ed, Ch('z'));
    CHECK_EQ(f.ed.CurrentPatternLine(), 2);
    Type(f.ed, Ch('x'));
    CHECK_EQ(f.ed.CurrentPatternLine(), 4);
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, 36);
    CHECK_EQ(Cell(*f.m, 0, 2, 0).Note, 38);
    // Shift+Backspace steps back
    f.ed.OnKeyDown(K(Key::Backspace, true));
    CHECK_EQ(f.ed.CurrentPatternLine(), 2);
    // Alt+Down steps even when auto step is off
    f.ed.autoStep = false;
    f.ed.OnKeyDown(K(Key::Down, false, false, true));
    CHECK_EQ(f.ed.CurrentPatternLine(), 4);
}

void TestHexEntry()
{
    Fixture f;
    // envelope period, digit by digit
    f.ed.SetCursor(5, 0);
    Type(f.ed, Ch('1'));
    f.Right();
    Type(f.ed, Ch('a'));
    f.Right();
    Type(f.ed, Ch('3'));
    f.Right();
    Type(f.ed, Ch('f'));
    CHECK_EQ(f.m->Patterns[0]->Lines[5].Envelope, 0x1A3F);
    // noise: the first digit only 0-1
    f.ed.SetCursor(5, 5);
    Type(f.ed, Ch('2'));
    CHECK_EQ(f.m->Patterns[0]->Lines[5].Noise, 0);
    Type(f.ed, Ch('1'));
    f.Right();
    Type(f.ed, Ch('f'));
    CHECK_EQ(f.m->Patterns[0]->Lines[5].Noise, 0x1F);
    // sample 1-V, envelope type, ornament, volume
    f.ed.SetCursor(6, 12);
    Type(f.ed, Ch('v'));
    CHECK_EQ(Cell(*f.m, 0, 6, 0).Sample, 31);
    Type(f.ed, Ch('w'));  // past V: nothing
    CHECK_EQ(Cell(*f.m, 0, 6, 0).Sample, 31);
    f.Right();
    Type(f.ed, Ch('e'));
    CHECK_EQ(Cell(*f.m, 0, 6, 0).Envelope, 14);
    f.Right();
    Type(f.ed, Ch('7'));
    CHECK_EQ(Cell(*f.m, 0, 6, 0).Ornament, 7);
    f.Right();
    Type(f.ed, Ch('c'));
    CHECK_EQ(Cell(*f.m, 0, 6, 0).Volume, 12);
    // command, delay, parameter
    f.Right();
    CHECK_EQ(f.ed.CursorX(), 17);
    Type(f.ed, Ch('b'));
    f.Right();
    Type(f.ed, Ch('1'));
    f.Right();
    Type(f.ed, Ch('4'));
    f.Right();
    Type(f.ed, Ch('2'));
    const vt::AdditionalCommand& ac = Cell(*f.m, 0, 6, 0).AdditionalCommand;
    CHECK_EQ(ac.Number, 11);
    CHECK_EQ(ac.Delay, 1);
    CHECK_EQ(ac.Parameter, 0x42);
    // the line string the view draws
    const std::string s = vt::VTModule::GetPatternLineString(f.m->Patterns[0].get(), 6, f.ed.chanAlloc, false, false,
                                                             false, false);
    CHECK(s == "   .... .. --- VE7C B142 --- .... .... --- .... ....");
}

void TestUndoRedo()
{
    Fixture f;
    f.ed.SetCursor(0, 8);
    Type(f.ed, Ch('z'));
    f.ed.SetCursor(1, 12);
    Type(f.ed, Ch('3'));
    CHECK_EQ(f.ed.UndoCount(0), 2);
    CHECK_EQ(Cell(*f.m, 0, 1, 0).Sample, 3);
    EditorRequests r = f.ed.OnKeyDown(Ch('z', false, true));
    CHECK(r.modified);
    CHECK_EQ(Cell(*f.m, 0, 1, 0).Sample, 0);
    CHECK_EQ(f.ed.CurrentPatternLine(), 1);
    CHECK_EQ(f.ed.CursorX(), 12);
    f.ed.OnKeyDown(Ch('z', false, true));
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, -1);
    CHECK_EQ(f.ed.CurrentPatternLine(), 0);
    CHECK_EQ(f.ed.CursorX(), 8);
    CHECK(!f.ed.CanUndo());
    // redo: Ctrl+Shift+Z
    f.ed.OnKeyDown(Ch('Z', true, true));
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, 36);
    f.ed.OnKeyDown(Ch('Z', true, true));
    CHECK_EQ(Cell(*f.m, 0, 1, 0).Sample, 3);
    CHECK(!f.ed.CanRedo());
    // a new edit drops the redo tail
    f.ed.Undo();
    f.ed.SetCursor(2, 15);
    Type(f.ed, Ch('5'));
    CHECK(!f.ed.CanRedo());
    CHECK_EQ(f.ed.UndoCount(0), 2);

    // envelope period digits: one record per digit
    f.ed.SetCursor(9, 2);
    Type(f.ed, Ch('7'));
    CHECK_EQ(f.m->Patterns[0]->Lines[9].Envelope, 0x70);
    f.ed.Undo();
    CHECK_EQ(f.m->Patterns[0]->Lines[9].Envelope, 0);
    f.ed.Redo();
    CHECK_EQ(f.m->Patterns[0]->Lines[9].Envelope, 0x70);

    // note with "use last note params"
    f.ed.useLastNoteParams = true;
    f.ed.SetCursor(10, 12);
    Type(f.ed, Ch('4'));  // sample 4 remembered
    f.ed.SetCursor(11, 8);
    Type(f.ed, Ch('c'));
    CHECK_EQ(Cell(*f.m, 0, 11, 0).Note, 40);
    CHECK_EQ(Cell(*f.m, 0, 11, 0).Sample, 4);
    f.ed.Undo();
    CHECK_EQ(Cell(*f.m, 0, 11, 0).Note, -1);
    CHECK_EQ(Cell(*f.m, 0, 11, 0).Sample, 0);
    f.ed.Redo();
    CHECK_EQ(Cell(*f.m, 0, 11, 0).Note, 40);
    CHECK_EQ(Cell(*f.m, 0, 11, 0).Sample, 4);
}

void TestLines()
{
    Fixture f;
    vt::Pattern& p0 = *f.m->Patterns[0];
    for (int i = 0; i < 8; i++) {
        p0.Lines[static_cast<size_t>(i)].Channel[0].Note = static_cast<int8_t>(i);
        p0.Lines[static_cast<size_t>(i)].Channel[1].Note = static_cast<int8_t>(20 + i);
        p0.Lines[static_cast<size_t>(i)].Envelope = static_cast<uint16_t>(100 + i);
    }
    // Insert in channel 1: only its column moves
    f.ed.SetCursor(0, 12);
    f.ed.OnKeyDown(K(Key::Insert));
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, -1);
    CHECK_EQ(Cell(*f.m, 0, 1, 0).Note, 0);
    CHECK_EQ(Cell(*f.m, 0, 0, 1).Note, 20);
    CHECK_EQ(Pat(*f.m).Lines[0].Envelope, 100);
    f.ed.Undo();
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, 0);
    // Backspace deletes the line in the column
    f.ed.SetCursor(2, 22);
    f.ed.OnKeyDown(K(Key::Backspace));
    CHECK_EQ(Cell(*f.m, 0, 2, 1).Note, 23);
    CHECK_EQ(Cell(*f.m, 0, 2, 0).Note, 2);
    f.ed.Undo();
    CHECK_EQ(Cell(*f.m, 0, 2, 1).Note, 22);
    // Ctrl+Y: all columns
    f.ed.OnKeyDown(Ch('y', false, true));
    CHECK_EQ(Cell(*f.m, 0, 2, 0).Note, 3);
    CHECK_EQ(Cell(*f.m, 0, 2, 1).Note, 23);
    CHECK_EQ(Pat(*f.m).Lines[2].Envelope, 103);
    f.ed.Undo();
    // Ctrl+I: insert in all columns
    f.ed.OnKeyDown(Ch('i', false, true));
    CHECK_EQ(Cell(*f.m, 0, 3, 0).Note, 2);
    CHECK_EQ(Pat(*f.m).Lines[2].Envelope, 0);
    f.ed.Undo();
    CHECK_EQ(Pat(*f.m).Lines[2].Envelope, 102);
    // Envelope column: insert moves the envelope only
    f.ed.SetCursor(1, 0);
    f.ed.OnKeyDown(K(Key::Insert));
    CHECK_EQ(Pat(*f.m).Lines[1].Envelope, 0);
    CHECK_EQ(Pat(*f.m).Lines[2].Envelope, 101);
    CHECK_EQ(Cell(*f.m, 0, 1, 0).Note, 1);
    f.ed.Undo();
    // Ctrl+Delete clears the line
    f.ed.SetCursor(4, 8);
    f.ed.OnKeyDown(K(Key::Delete, false, true));
    CHECK_EQ(Cell(*f.m, 0, 4, 0).Note, -1);
    CHECK_EQ(Cell(*f.m, 0, 4, 1).Note, -1);
    CHECK_EQ(Pat(*f.m).Lines[4].Envelope, 0);
    f.ed.Undo();
    CHECK_EQ(Pat(*f.m).Lines[4].Envelope, 104);
    // Delete: the field
    f.ed.SetCursor(5, 22);
    f.ed.OnKeyDown(K(Key::Delete));
    CHECK_EQ(Cell(*f.m, 0, 5, 1).Note, -1);
    f.ed.Undo();
    CHECK_EQ(Cell(*f.m, 0, 5, 1).Note, 25);
    f.ed.SetCursor(5, 1);
    f.ed.OnKeyDown(K(Key::Delete));
    CHECK_EQ(Pat(*f.m).Lines[5].Envelope, 0);
    f.ed.Undo();
    CHECK_EQ(Pat(*f.m).Lines[5].Envelope, 105);
}

void TestSelectionClipboard()
{
    Fixture f;
    vt::Pattern& p0 = *f.m->Patterns[0];
    for (int i = 0; i < 4; i++) {
        vt::ChannelLine& c = p0.Lines[static_cast<size_t>(i)].Channel[0];
        c.Note = static_cast<int8_t>(30 + i);
        c.Sample = static_cast<uint8_t>(i + 1);
        c.Volume = static_cast<int8_t>(15 - i);
        c.AdditionalCommand = {1, 2, static_cast<uint8_t>(0x10 + i)};
    }
    p0.Lines[1].Envelope = 0x123;
    p0.Lines[1].Noise = 0x0A;
    // select channel 1, lines 0-3, note to the parameter
    f.ed.SetCursor(0, 8);
    f.Down(3, true);
    CHECK(f.ed.IsSelected());
    CHECK(f.ed.SelectionVisible(0));
    for (int i = 0; i < 8; i++)
        f.ed.OnKeyDown(K(Key::Right, true));
    CHECK_EQ(f.ed.CursorX(), 20);
    f.ed.OnKeyDown(Ch('c', false, true));
    CHECK(f.clip.rfind("Vortex Tracker II v2.0 Pattern\r\n", 0) == 0);
    const std::string line1 = f.clip.substr(f.clip.find("\r\n") + 2, 52);
    CHECK(line1 == "00|        F#3 1..F 1210" + std::string(28, ' '));
    // the sample/ornament editors' copy
    CHECK(SamOrnClipboard::Get().last == LastClipboard::Tracks);
    CHECK_EQ(SamOrnClipboard::Get().tracks.channel, 0);
    CHECK_EQ(SamOrnClipboard::Get().tracks.fromLine, 0);
    CHECK_EQ(SamOrnClipboard::Get().tracks.toLine, 3);
    // paste at channel 3, line 10
    f.ed.SetCursor(10, 36);
    EditorRequests r = f.ed.OnKeyDown(Ch('v', false, true));
    CHECK(r.modified);
    for (int i = 0; i < 4; i++) {
        const vt::ChannelLine& a = Cell(*f.m, 0, i, 0);
        const vt::ChannelLine& b = Cell(*f.m, 0, 10 + i, 2);
        CHECK_EQ(a.Note, b.Note);
        CHECK_EQ(a.Sample, b.Sample);
        CHECK_EQ(a.Volume, b.Volume);
        CHECK_EQ(a.AdditionalCommand.Number, b.AdditionalCommand.Number);
        CHECK_EQ(a.AdditionalCommand.Delay, b.AdditionalCommand.Delay);
        CHECK_EQ(a.AdditionalCommand.Parameter, b.AdditionalCommand.Parameter);
    }
    CHECK_EQ(Pat(*f.m).Lines[11].Envelope, 0);  // outside the copy
    f.ed.Undo();
    CHECK_EQ(Cell(*f.m, 0, 10, 2).Note, -1);

    // the whole line, envelope and noise included, pasted with Shift+Insert
    f.ed.SetCursor(1, 0);
    f.ed.OnKeyDown(K(Key::End, true));
    f.ed.OnKeyDown(K(Key::Insert, false, true));  // Ctrl+Insert: copy
    f.ed.SetCursor(20, 0);
    f.ed.OnKeyDown(K(Key::Insert, true));
    CHECK_EQ(Pat(*f.m).Lines[20].Envelope, 0x123);
    CHECK_EQ(Pat(*f.m).Lines[20].Noise, 0x0A);
    CHECK_EQ(Cell(*f.m, 0, 20, 0).Note, 31);

    // Cut (Ctrl+X) clears; merge paste keeps what the clipboard leaves empty
    f.ed.SetCursor(0, 8);
    f.Down(1, true);
    f.ed.OnKeyDown(K(Key::Right, true));
    f.ed.OnKeyDown(Ch('x', false, true));
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, -1);
    CHECK_EQ(Cell(*f.m, 0, 1, 0).Sample, 0);
    CHECK_EQ(Cell(*f.m, 0, 1, 0).Volume, 14);  // not in the selection
    f.ed.Undo();
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, 30);
    CHECK_EQ(Cell(*f.m, 0, 1, 0).Sample, 2);

    // a garbage clipboard changes nothing
    f.clip = "hello";
    const int count = f.ed.UndoCount(0);
    f.ed.OnKeyDown(Ch('v', false, true));
    CHECK_EQ(f.ed.UndoCount(0), count);

    // Ctrl+A selects the pattern
    f.ed.OnKeyDown(Ch('a', false, true));
    CHECK(f.ed.IsSelected());
    CHECK_EQ(f.ed.SelectionX(0), 48);
    CHECK_EQ(f.ed.SelectionY(0), 63);
    // Delete clears it, one undo record
    const int before = f.ed.UndoCount(0);
    f.ed.OnKeyDown(K(Key::Delete));
    CHECK_EQ(f.ed.UndoCount(0), before + 1);
    CHECK_EQ(Cell(*f.m, 0, 3, 0).Note, -1);
    CHECK_EQ(Pat(*f.m).Lines[1].Envelope, 0);
    f.ed.Undo();
    CHECK_EQ(Cell(*f.m, 0, 3, 0).Note, 33);
    CHECK_EQ(Pat(*f.m).Lines[1].Envelope, 0x123);
}

void TestOtherFormats()
{
    Fixture f;
    vt::Pattern& p = *f.m->Patterns[0];
    vt::ChannelLine& a = p.Lines[0].Channel[0];
    a.Note = 48;  // C-5
    a.Sample = 3;
    a.Volume = 15;
    a.AdditionalCommand = {2, 0, 0x1F};
    p.Lines[1].Channel[0].Note = -2;
    vt::ChannelLine& b = p.Lines[2].Channel[1];
    b.Note = 13;  // C#2
    b.Sample = 12;
    b.Volume = 7;
    // nothing selected: nothing copied
    f.ed.SetCursor(0, 8);
    CHECK(f.ed.CopyToModPlugText().empty());
    f.Down(2, true);
    for (int i = 0; i < 10; i++)
        f.ed.OnKeyDown(K(Key::Right, true));
    CHECK_EQ(f.ed.CursorX(), 26);
    const std::string mpt = f.ed.CopyToModPlugText();
    CHECK(mpt == "ModPlug Tracker MOD\r\n"
                 "|C-503v6411F|...........\r\n"
                 "|^^^........|...........\r\n"
                 "|...........|C#212v29...\r\n");
    // paste it back one channel to the right
    f.ed.SetCursor(20, 22);
    f.ed.PasteText(mpt);
    CHECK_EQ(Cell(*f.m, 0, 20, 1).Note, 48);
    CHECK_EQ(Cell(*f.m, 0, 20, 1).Sample, 3);
    CHECK_EQ(Cell(*f.m, 0, 20, 1).Volume, 15);
    CHECK_EQ(Cell(*f.m, 0, 20, 1).AdditionalCommand.Number, 2);
    CHECK_EQ(Cell(*f.m, 0, 20, 1).AdditionalCommand.Parameter, 0x1F);
    CHECK_EQ(Cell(*f.m, 0, 21, 1).Note, -2);
    CHECK_EQ(Cell(*f.m, 0, 22, 2).Note, 13);
    CHECK_EQ(Cell(*f.m, 0, 22, 2).Sample, 12);
    CHECK_EQ(Cell(*f.m, 0, 22, 2).Volume, 6);  // 7 -> v29 -> 6: OpenMPT's 0-64 scale
    f.ed.Undo();
    CHECK_EQ(Cell(*f.m, 0, 20, 1).Note, -1);

    // Renoise
    f.ed.SetCursor(0, 8);
    f.Down(2, true);
    for (int i = 0; i < 10; i++)
        f.ed.OnKeyDown(K(Key::Right, true));
    const std::string xml = f.ed.CopyToRenoiseText();
    CHECK(xml.find("<Note>C-5</Note><Instrument>02</Instrument><Volume>99</Volume>") != std::string::npos);
    CHECK(xml.find("<Note>OFF</Note>") != std::string::npos);
    CHECK(xml.find("<Line index=\"2\">") != std::string::npos);
    f.ed.SetCursor(30, 22);
    f.ed.PasteText(xml);
    CHECK_EQ(Cell(*f.m, 0, 30, 1).Note, 48);
    CHECK_EQ(Cell(*f.m, 0, 30, 1).Sample, 3);
    CHECK_EQ(Cell(*f.m, 0, 30, 1).Volume, 15);
    CHECK_EQ(Cell(*f.m, 0, 31, 1).Note, -2);
    CHECK_EQ(Cell(*f.m, 0, 32, 2).Note, 13);
    CHECK_EQ(Cell(*f.m, 0, 32, 2).Volume, 6);  // 7 -> 46 -> 6: the 0-99 scale

    // FamiTracker
    f.ed.SetCursor(0, 8);
    f.Down(2, true);
    for (int i = 0; i < 10; i++)
        f.ed.OnKeyDown(K(Key::Right, true));
    const std::vector<uint8_t> fami = f.ed.CopyToFamiTrackerData();
    CHECK_EQ(fami.size(), 24u + 2u * 3u * 12u);
    CHECK_EQ(fami[0], 2);   // channels
    CHECK_EQ(fami[4], 3);   // rows
    CHECK_EQ(fami[24], 1);  // C
    CHECK_EQ(fami[25], 5);  // octave 5
    f.ed.SetCursor(40, 22);
    f.ed.PasteFamiTrackerData(fami);
    CHECK_EQ(Cell(*f.m, 0, 40, 1).Note, 48);
    CHECK_EQ(Cell(*f.m, 0, 40, 1).Sample, 3);
    CHECK_EQ(Cell(*f.m, 0, 40, 1).Volume, 15);
    CHECK_EQ(Cell(*f.m, 0, 40, 1).AdditionalCommand.Number, 2);
    CHECK_EQ(Cell(*f.m, 0, 41, 1).Note, -2);
    CHECK_EQ(Cell(*f.m, 0, 42, 2).Note, 13);
    CHECK_EQ(Cell(*f.m, 0, 42, 2).Sample, 12);
}

void TestTranspose()
{
    Fixture f;
    vt::Pattern& p0 = *f.m->Patterns[0];
    p0.Lines[0].Channel[0].Note = 10;
    p0.Lines[1].Channel[0].Note = 95;
    p0.Lines[2].Channel[1].Note = 20;
    p0.Lines[0].Channel[0].Volume = 5;
    f.ed.SetCursor(0, 8);
    f.Down(2, true);
    // Numpad +: +1 (B-8 stays)
    f.ed.OnKeyDown(K(Key::NumpadPlus));
    CHECK_EQ(Pat(*f.m).Lines[0].Channel[0].Note, 11);
    CHECK_EQ(Pat(*f.m).Lines[1].Channel[0].Note, 95);
    CHECK_EQ(Pat(*f.m).Lines[2].Channel[1].Note, 20);  // channel 2 not selected
    // Ctrl+Numpad -: -12
    f.ed.OnKeyDown(K(Key::NumpadMinus, false, true));
    CHECK_EQ(Pat(*f.m).Lines[0].Channel[0].Note, 11);  // would go below C-1
    CHECK_EQ(Pat(*f.m).Lines[1].Channel[0].Note, 83);
    // = with a selection: +1; Shift+=: +3
    f.ed.OnKeyDown(Ch('='));
    CHECK_EQ(Pat(*f.m).Lines[1].Channel[0].Note, 84);
    f.ed.OnKeyDown(Ch('+', true));
    CHECK_EQ(Pat(*f.m).Lines[1].Channel[0].Note, 87);
    f.ed.Undo();
    CHECK_EQ(Pat(*f.m).Lines[1].Channel[0].Note, 84);
    // the volume column alone
    f.ed.SetCursor(0, 15);
    f.ed.OnKeyDown(K(Key::NumpadPlus));
    CHECK_EQ(Pat(*f.m).Lines[0].Channel[0].Volume, 6);
    f.ed.Undo();
    CHECK_EQ(Pat(*f.m).Lines[0].Channel[0].Volume, 5);
}

void TestMoveBetweenPatterns()
{
    Fixture f;
    f.ed.SetCursor(63, 8);
    CHECK_EQ(f.ed.CurrentPatternLine(), 63);
    EditorRequests r = f.ed.OnKeyDown(K(Key::Down));
    CHECK(r.positionChanged);
    CHECK_EQ(f.ed.PositionIndex(), 1);
    CHECK_EQ(f.ed.PatternIndex(), 1);
    CHECK_EQ(f.ed.CurrentPatternLine(), 0);
    f.ed.OnKeyDown(K(Key::Up));
    CHECK_EQ(f.ed.PositionIndex(), 0);
    CHECK_EQ(f.ed.CurrentPatternLine(), 63);
    // off: wraps in the pattern
    vt::Main::MoveBetweenPatterns = false;
    f.ed.OnKeyDown(K(Key::Down));
    CHECK_EQ(f.ed.PositionIndex(), 0);
    CHECK_EQ(f.ed.CurrentPatternLine(), 0);
    f.ed.OnKeyDown(K(Key::Up));
    CHECK_EQ(f.ed.CurrentPatternLine(), 63);
    // Shift+` toggles it
    f.ed.OnKeyDown(Ch('~', true));
    CHECK(vt::Main::MoveBetweenPatterns);
    // Page Down: 16 lines; at the end, the next pattern
    f.ed.SetCursor(0, 8);
    f.ed.OnKeyDown(K(Key::PageDown));
    CHECK_EQ(f.ed.CurrentPatternLine(), 16);
    f.ed.OnKeyDown(K(Key::PageDown, false, true));
    CHECK_EQ(f.ed.CurrentPatternLine(), 24);
    f.ed.OnKeyDown(K(Key::PageUp));
    CHECK_EQ(f.ed.CurrentPatternLine(), 8);
    f.ed.OnKeyDown(K(Key::PageUp));
    // past the top: the previous position (the last one, wrapping)
    CHECK_EQ(f.ed.PositionIndex(), 1);
    CHECK_EQ(f.ed.CurrentPatternLine(), 63);
    // Ctrl+Home / Ctrl+End / Ctrl+Up
    f.ed.OnKeyDown(K(Key::Home, false, true));
    CHECK_EQ(f.ed.CurrentPatternLine(), 0);
    f.ed.OnKeyDown(K(Key::End, false, true));
    CHECK_EQ(f.ed.CurrentPatternLine(), 63);
    f.ed.OnKeyDown(K(Key::Up, false, true));
    CHECK_EQ(f.ed.CurrentPatternLine(), 0);
}

void TestMouse()
{
    Fixture f;
    MouseEvent e;
    e.type = MouseEvent::Type::Press;
    e.button = MouseButton::Left;
    // row 18 = line 2 (the cursor row is 16 at line 0); column 13 = channel 1 envelope
    EditorRequests r = f.ed.OnMouse(e, 13, 18);
    CHECK(r.handled);
    CHECK_EQ(f.ed.CurrentPatternLine(), 2);
    CHECK_EQ(f.ed.CursorX(), 13);
    CHECK_EQ(f.ed.CursorY(), 18);
    // a click on the note's second character lands on the note
    f.ed.OnMouse(e, 10, 17);
    CHECK_EQ(f.ed.CursorX(), 8);
    CHECK_EQ(f.ed.CurrentPatternLine(), 1);
    // drag selects
    MouseEvent mv;
    mv.type = MouseEvent::Type::Move;
    f.ed.OnMouse(mv, 15, 20);
    CHECK(f.ed.IsSelected());
    CHECK_EQ(f.ed.CurrentPatternLine(), 4);
    CHECK_EQ(f.ed.SelectionY(0), 1);
    MouseEvent up;
    up.type = MouseEvent::Type::Release;
    up.button = MouseButton::Left;
    f.ed.OnMouse(up, 15, 20);
    // the cursor off the middle row: Down moves the cursor, not the pattern
    f.ed.OnKeyDown(K(Key::Down));
    CHECK_EQ(f.ed.CursorY(), 21);
    CHECK_EQ(f.ed.ShownFrom(), 0);
    // a click above line 0 (on the previous pattern's lines) goes there
    f.ed.OnMouse(e, 8, 10);  // row 10: 6 lines before line 0
    CHECK_EQ(f.ed.PositionIndex(), 0);  // position 0 has no previous one
    // wheel: one line per notch
    f.ed.SetCursor(10, 8);
    MouseEvent w;
    w.type = MouseEvent::Type::Wheel;
    w.wheelDelta = -1;
    f.ed.OnMouse(w, 0, 0);
    CHECK_EQ(f.ed.CurrentPatternLine(), 11);
    w.wheelDelta = 3;
    f.ed.OnMouse(w, 0, 0);
    CHECK_EQ(f.ed.CurrentPatternLine(), 8);
    // a click on the next pattern's lines
    f.ed.SetCursor(63, 8);
    f.ed.OnMouse(e, 8, 16 + 3);  // 2 lines into the next pattern
    CHECK_EQ(f.ed.PositionIndex(), 1);
    CHECK_EQ(f.ed.CurrentPatternLine(), 2);
}

void TestTurboSound()
{
    auto m1 = MakeModule();
    auto m2 = MakeModule();
    PatternEditor ed;
    vt::Main::MoveBetweenPatterns = true;
    ed.SetVisibleLines(33);
    ed.SetModules(m1.get(), m2.get());
    CHECK_EQ(ed.ChipCount(), 2);
    ed.SetCursor(5, 48);
    EditorRequests r = ed.OnKeyDown(K(Key::Right));
    CHECK(r.chipChanged);
    CHECK_EQ(ed.Chip(), 1);
    CHECK_EQ(ed.CursorX(), 0);
    ed.SetOctave(1);
    ed.SetCursor(5, 8);
    Type(ed, Ch('z'));
    CHECK_EQ(m2->Patterns[0]->Lines[5].Channel[0].Note, 0);
    CHECK_EQ(m1->Patterns[0]->Lines[5].Channel[0].Note, -1);
    // undo is per chip
    CHECK_EQ(ed.UndoCount(0), 0);
    CHECK_EQ(ed.UndoCount(1), 1);
    // the other chip follows the line (same speed: same line)
    for (int i = 0; i < 4; i++)
        ed.OnKeyDown(K(Key::Down));
    CHECK_EQ(ed.ShownFrom(1), 9);
    CHECK_EQ(ed.ShownFrom(0), 9);
    ed.SetCursor(0, 0);
    r = ed.OnKeyDown(K(Key::Left));
    CHECK(r.chipChanged);
    CHECK_EQ(ed.Chip(), 0);
    CHECK_EQ(ed.CursorX(), 48);
    // Tab from the last channel: the next chip's first
    ed.SetCursor(0, 40);
    ed.OnKeyDown(K(Key::Tab));
    CHECK_EQ(ed.Chip(), 1);
    CHECK_EQ(ed.CursorX(), 0);
}

void TestExpandCompress()
{
    Fixture f;
    vt::Pattern& p = *f.m->Patterns[0];
    p.Length = 4;
    for (int i = 0; i < 4; i++)
        p.Lines[static_cast<size_t>(i)].Channel[0].Note = static_cast<int8_t>(i + 1);
    f.ed.SelectPattern(0);
    f.ed.ExpandPattern();
    CHECK_EQ(p.Length, 8);
    vt::Pattern& q = *f.m->Patterns[0];
    CHECK_EQ(q.Length, 8);
    CHECK_EQ(q.Lines[0].Channel[0].Note, 1);
    CHECK_EQ(q.Lines[1].Channel[0].Note, -1);
    CHECK_EQ(q.Lines[2].Channel[0].Note, 2);
    CHECK_EQ(q.Lines[6].Channel[0].Note, 4);
    f.ed.CompressPattern();
    CHECK_EQ(f.m->Patterns[0]->Length, 4);
    CHECK_EQ(f.m->Patterns[0]->Lines[3].Channel[0].Note, 4);
    f.ed.Undo();
    f.ed.Undo();
    CHECK_EQ(f.m->Patterns[0]->Length, 4);
    CHECK_EQ(f.m->Patterns[0]->Lines[1].Channel[0].Note, 2);
}

void TestAutoEnvAndEnvelopeNotes()
{
    Fixture f;
    // envelope as a note: Shift+key on the envelope column
    f.ed.SetCursor(0, 0);
    f.ed.SetOctave(1);
    Type(f.ed, Ch('z', true));  // C-2 (Shift: an octave up)
    const int e = static_cast<int>(vt::RoundHalfEven(vt::VTModule::GetNoteFreq(f.m->NoteTable, 12) / 16.0));
    CHECK_EQ(f.m->Patterns[0]->Lines[0].Envelope, e);
    // auto envelope: a note with envelope type 8 sets the period
    f.ed.autoEnv = true;
    f.ed.SetCursor(1, 13);
    Type(f.ed, Ch('8'));
    f.ed.SetCursor(1, 8);
    Type(f.ed, Ch('z'));
    CHECK_EQ(f.m->Patterns[0]->Lines[1].Envelope,
             static_cast<int>(vt::RoundHalfEven(vt::VTModule::GetNoteFreq(f.m->NoteTable, 0) / 16.0)));
    // Ctrl+E toggles it; Alt+E steps the ratio
    f.ed.OnKeyDown(Ch('e', false, true));
    CHECK(!f.ed.autoEnv);
    f.ed.OnKeyDown(Ch('e', false, false, true));
    CHECK(f.ed.autoEnv);
    CHECK_EQ(f.ed.autoEnv0, 3);
    CHECK_EQ(f.ed.autoEnv1, 4);
}

void TestPlayKeys()
{
    Fixture f;
    f.ed.SetCursor(7, 8);
    EditorRequests r = f.ed.OnKeyDown(K(Key::Return));
    CHECK(r.playPatternFromLine);
    CHECK_EQ(r.previewLineIndex, 7);
    CHECK(!r.loopLine);
    r = f.ed.OnKeyDown(K(Key::Return));  // held
    CHECK(!r.playPatternFromLine);
    r = f.ed.OnKeyUp(K(Key::Return));
    CHECK(r.stopPreview);
    r = f.ed.OnKeyDown(K(Key::Space));
    CHECK(r.playStop);
    // Ctrl+Enter on a sample column: open the sample in force
    f.m->Patterns[0]->Lines[2].Channel[0].Sample = 5;
    f.ed.SetCursor(7, 12);
    r = f.ed.OnKeyDown(K(Key::Return, false, true));
    CHECK_EQ(r.openSample, 5);
    CHECK(!r.playPatternFromLine);
    // MIDI
    f.ed.SetCursor(3, 8);
    r = f.ed.MidiNoteOn(50);
    CHECK(r.previewLine);
    CHECK_EQ(Cell(*f.m, 0, 3, 0).Note, 50);
    r = f.ed.MidiNoteOff(50);
    CHECK(r.stopPreview);
}

void TestFollowPlay()
{
    Fixture f;
    EditorRequests r = f.ed.FollowPlay(0, 1, 1, 12);
    CHECK(r.positionChanged);
    CHECK_EQ(f.ed.PositionIndex(), 1);
    CHECK_EQ(f.ed.PatternIndex(), 1);
    CHECK_EQ(f.ed.CurrentPatternLine(), 12);
}

void TestSplitPattern()
{
    Fixture f;
    vt::Pattern& p0 = Pat(*f.m, 0);
    p0.Lines[10].Channel[0].Note = 10;
    p0.Lines[20].Channel[1].Note = 20;
    p0.Lines[20].Noise = 5;
    f.ed.SelectPosition(0);
    // nothing at line 0
    f.ed.SetCursor(0, 8);
    f.ed.SplitPattern();
    CHECK_EQ(f.m->Positions.Length, 2);
    f.ed.SetCursor(10, 8);
    EditorRequests r = f.ed.SplitPattern();
    CHECK(r.modified && r.positionsModified && r.positionChanged && r.lengthChanged);
    CHECK_EQ(f.m->Positions.Length, 3);
    CHECK_EQ(f.m->Positions.Value[0], 0);
    CHECK_EQ(f.m->Positions.Value[1], 2);
    CHECK_EQ(f.m->Positions.Value[2], 1);
    CHECK_EQ(Pat(*f.m, 0).Length, 10);
    CHECK_EQ(Pat(*f.m, 2).Length, 54);
    CHECK_EQ(Cell(*f.m, 2, 0, 0).Note, 10);
    CHECK_EQ(Cell(*f.m, 2, 10, 1).Note, 20);
    CHECK_EQ(Pat(*f.m, 2).Lines[10].Noise, 5);
    CHECK_EQ(Cell(*f.m, 0, 10, 0).Note, -1);
    CHECK_EQ(Cell(*f.m, 0, 20, 1).Note, -1);
    CHECK_EQ(f.ed.PositionIndex(), 1);
    CHECK_EQ(f.ed.PatternIndex(), 2);
    CHECK_EQ(f.ed.CurrentPatternLine(), 0);
    CHECK_EQ(f.ed.CursorX(), 8);
    f.ed.Undo();
    CHECK_EQ(f.m->Positions.Length, 2);
    CHECK_EQ(f.m->Positions.Value[1], 1);
    CHECK_EQ(Pat(*f.m, 0).Length, 64);
    CHECK_EQ(Cell(*f.m, 0, 20, 1).Note, 20);
    CHECK(!f.m->Patterns[2]);
    f.ed.Redo();
    CHECK_EQ(f.m->Positions.Length, 3);
    CHECK_EQ(Pat(*f.m, 0).Length, 10);
    CHECK_EQ(Cell(*f.m, 2, 0, 0).Note, 10);
    // the loop position moves with the positions after it
    Fixture g;
    g.m->Positions.Loop = 1;
    g.ed.SelectPosition(0);
    g.ed.SetCursor(32, 8);
    g.ed.SplitPattern();
    CHECK_EQ(g.m->Positions.Loop, 2);
}

void TestPackPattern()
{
    Fixture f;
    vt::Pattern& p = Pat(*f.m, 0);
    p.Length = 8;
    for (int i = 0; i < 8; i += 2)
        p.Lines[static_cast<size_t>(i)].Channel[0].Note = static_cast<int8_t>(40 + i);
    f.ed.SelectPosition(0);
    EditorRequests r = f.ed.PackPattern();
    CHECK(r.modified && r.lengthChanged);
    // 8 lines at speed 3 (24 ticks) -> 4 lines at speed 6, then 3 again
    const vt::Pattern& q = Pat(*f.m, 0);
    CHECK_EQ(q.Length, 5);
    CHECK_EQ(q.Lines[0].Channel[0].Note, 40);
    CHECK_EQ(q.Lines[1].Channel[0].Note, 42);
    CHECK_EQ(q.Lines[2].Channel[0].Note, 44);
    CHECK_EQ(q.Lines[3].Channel[0].Note, 46);
    CHECK_EQ(q.Lines[4].Channel[0].Note, -1);
    CHECK_EQ(q.Lines[0].Channel[0].AdditionalCommand.Number, 0xB);
    CHECK_EQ(q.Lines[0].Channel[0].AdditionalCommand.Parameter, 6);
    CHECK_EQ(q.Lines[3].Channel[0].AdditionalCommand.Number, 0xB);
    CHECK_EQ(q.Lines[3].Channel[0].AdditionalCommand.Parameter, 3);
    int posDelay = 0;
    CHECK_EQ(vt::VTModule::GetPositionTime(*f.m, 1, posDelay), 24);
    f.ed.Undo();
    CHECK_EQ(Pat(*f.m, 0).Length, 8);
    CHECK_EQ(Cell(*f.m, 0, 2, 0).Note, 42);
    CHECK_EQ(Cell(*f.m, 0, 0, 0).AdditionalCommand.Number, 0);
    f.ed.Redo();
    CHECK_EQ(Pat(*f.m, 0).Length, 5);
    // too small a block
    f.ed.SetCursor(0, 8);
    f.ed.OnKeyDown(K(Key::Down, true));
    r = f.ed.PackPattern();
    CHECK(r.message == "Pattern Block Too Small to Pack.");
    // nothing to remove: unchanged, no undo record
    Fixture g;
    for (int i = 0; i < 64; i++)
        Pat(*g.m, 0).Lines[static_cast<size_t>(i)].Channel[1].Note = 30;
    g.ed.PackPattern();
    CHECK_EQ(Pat(*g.m, 0).Length, 64);
    CHECK(!g.ed.CanUndo());
}

void TestSwapChannels()
{
    Fixture f;
    f.ed.SelectPosition(0);
    for (int c = 0; c < 3; c++)
        Pat(*f.m, 0).Lines[0].Channel[static_cast<size_t>(c)].Note = static_cast<int8_t>(c + 1);
    // all three channels: rotate
    f.ed.SetCursor(0, 8);
    f.ed.SelectAll();
    f.ed.SwapChannels(true);
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, 3);
    CHECK_EQ(Cell(*f.m, 0, 0, 1).Note, 1);
    CHECK_EQ(Cell(*f.m, 0, 0, 2).Note, 2);
    f.ed.Undo();
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, 1);
    CHECK_EQ(Cell(*f.m, 0, 0, 2).Note, 3);
    f.ed.SelectAll();
    f.ed.SwapChannels(false);
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, 2);
    CHECK_EQ(Cell(*f.m, 0, 0, 1).Note, 3);
    CHECK_EQ(Cell(*f.m, 0, 0, 2).Note, 1);
    f.ed.Undo();
    // one channel, no selection: with its neighbour; the cursor follows
    f.ed.SetCursor(0, 12);
    f.ed.SwapChannels(true);
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, 2);
    CHECK_EQ(Cell(*f.m, 0, 0, 1).Note, 1);
    CHECK_EQ(f.ed.CursorX(), 26);
    // the first channel to the left: the last one (one chip)
    f.ed.Undo();
    f.ed.SetCursor(0, 8);
    f.ed.SwapChannels(false);
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, 3);
    CHECK_EQ(Cell(*f.m, 0, 0, 2).Note, 1);
    CHECK_EQ(f.ed.CursorX(), 36);
    f.ed.Undo();
    // two channels: they swap, lines of the selection only
    Pat(*f.m, 0).Lines[1].Channel[1].Note = 7;
    f.ed.SetCursor(0, 22);
    f.ed.OnKeyDown(K(Key::Down, true));
    for (int i = 0; i < 14; i++)
        f.ed.OnKeyDown(K(Key::Right, true));
    f.ed.SwapChannels(false);
    CHECK_EQ(Cell(*f.m, 0, 0, 1).Note, 3);
    CHECK_EQ(Cell(*f.m, 0, 0, 2).Note, 2);
    CHECK_EQ(Cell(*f.m, 0, 1, 2).Note, 7);
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, 1);

    // TurboSound: the last channel to the right goes to the next chip
    auto m1 = MakeModule();
    auto m2 = MakeModule();
    PatternEditor ed;
    ed.SetVisibleLines(33);
    ed.SetModules(m1.get(), m2.get());
    m1->Patterns[0]->Lines[5].Channel[2].Note = 11;
    m2->Patterns[0]->Lines[5].Channel[0].Note = 22;
    ed.SetCursor(5, 36);
    EditorRequests r = ed.SwapChannels(true);
    CHECK(r.chipChanged);
    CHECK_EQ(ed.Chip(), 1);
    CHECK_EQ(ed.CursorX(), 8);
    CHECK_EQ(m1->Patterns[0]->Lines[5].Channel[2].Note, 22);
    CHECK_EQ(m2->Patterns[0]->Lines[5].Channel[0].Note, 11);
    // one undo on either chip undoes both
    ed.Undo();
    CHECK_EQ(m1->Patterns[0]->Lines[5].Channel[2].Note, 11);
    CHECK_EQ(m2->Patterns[0]->Lines[5].Channel[0].Note, 22);
    CHECK_EQ(ed.UndoCount(0), 0);
    CHECK_EQ(ed.UndoCount(1), 0);
    ed.Redo();
    CHECK_EQ(m1->Patterns[0]->Lines[5].Channel[2].Note, 22);
    CHECK_EQ(m2->Patterns[0]->Lines[5].Channel[0].Note, 11);
    CHECK_EQ(ed.UndoCount(0), 1);
    CHECK_EQ(ed.Chip(), 1);
}

void TestPositionCommands()
{
    // Renumber: by first use; unused patterns go
    Fixture f;
    f.m->Positions.Length = 3;
    f.m->Positions.Value[0] = 3;
    f.m->Positions.Value[1] = 1;
    f.m->Positions.Value[2] = 3;
    for (int i = 2; i < 4; i++)
        f.m->Patterns[static_cast<size_t>(i)] = std::make_unique<vt::Pattern>();
    Pat(*f.m, 3).Lines[0].Channel[0].Note = 33;
    Pat(*f.m, 1).Lines[0].Channel[0].Note = 11;
    f.ed.SelectPosition(0);
    EditorRequests r = f.ed.RenumberPatterns();
    CHECK(r.modified && r.positionsModified);
    CHECK_EQ(f.m->Positions.Value[0], 0);
    CHECK_EQ(f.m->Positions.Value[1], 1);
    CHECK_EQ(f.m->Positions.Value[2], 0);
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, 33);
    CHECK_EQ(Cell(*f.m, 1, 0, 0).Note, 11);
    CHECK(!f.m->Patterns[2] && !f.m->Patterns[3]);
    CHECK_EQ(f.ed.PatternIndex(), 0);
    f.ed.Undo();
    CHECK_EQ(f.m->Positions.Value[0], 3);
    CHECK_EQ(Cell(*f.m, 3, 0, 0).Note, 33);
    CHECK_EQ(Cell(*f.m, 0, 0, 0).Note, -1);
    CHECK(f.m->Patterns[2] != nullptr);
    f.ed.Redo();
    CHECK_EQ(f.m->Positions.Value[0], 0);
    CHECK(!f.m->Patterns[2] && !f.m->Patterns[3]);

    // Clean: the patterns of the positions, once each
    Fixture c;
    Pat(*c.m, 0).Length = 10;
    Pat(*c.m, 0).Lines[3].Channel[1].Note = 5;
    Pat(*c.m, 1).Lines[3].Channel[1].Note = 6;
    c.ed.CleanPatterns(0, 0);
    CHECK_EQ(Pat(*c.m, 0).Length, vt::DefaultPatternLength);
    CHECK_EQ(Cell(*c.m, 0, 3, 1).Note, -1);
    CHECK_EQ(Cell(*c.m, 1, 3, 1).Note, 6);
    c.ed.Undo();
    CHECK_EQ(Pat(*c.m, 0).Length, 10);
    CHECK_EQ(Cell(*c.m, 0, 3, 1).Note, 5);

    // Fill empty positions: new patterns numbered on, as long as the last
    Fixture a;
    Pat(*a.m, 1).Length = 32;
    r = a.ed.AutoNumeratePatterns(1);
    CHECK(!r.modified);
    r = a.ed.AutoNumeratePatterns(4);
    CHECK(r.positionsModified);
    CHECK_EQ(a.m->Positions.Length, 5);
    CHECK_EQ(a.m->Positions.Value[2], 2);
    CHECK_EQ(a.m->Positions.Value[4], 4);
    CHECK_EQ(Pat(*a.m, 4).Length, 32);
    CHECK_EQ(a.ed.PositionIndex(), 4);
    a.ed.Undo();
    CHECK_EQ(a.m->Positions.Length, 2);
    CHECK(!a.m->Patterns[2]);
    // up to the last pattern number only
    a.m->Positions.Value[1] = vt::MaxPatternIndex - 1;
    a.ed.AutoNumeratePatterns(5);
    CHECK_EQ(a.m->Positions.Length, 3);
    CHECK_EQ(a.m->Positions.Value[2], vt::MaxPatternIndex);

    // Change patterns length: the positions given, or the shown one
    Fixture l;
    l.ed.SelectPosition(1);
    r = l.ed.ChangePatternsLength(16, 0, 1);
    CHECK(r.lengthChanged);
    CHECK_EQ(Pat(*l.m, 0).Length, 16);
    CHECK_EQ(Pat(*l.m, 1).Length, 16);
    l.ed.ChangePatternsLength(20);
    CHECK_EQ(Pat(*l.m, 0).Length, 16);
    CHECK_EQ(Pat(*l.m, 1).Length, 20);
    l.ed.Undo();
    l.ed.Undo();
    CHECK_EQ(Pat(*l.m, 0).Length, 64);
    CHECK_EQ(Pat(*l.m, 1).Length, 64);

    // Colours
    Fixture k;
    r = k.ed.SetPositionColor(0, 1, PositionColor::Red);
    CHECK(r.modified && r.positionsModified);
    CHECK_EQ(k.m->Positions.Colors[0], 1);
    CHECK_EQ(k.m->Positions.Colors[1], 1);
    k.ed.SetPositionColor(1, 1, PositionColor::Light5);
    CHECK_EQ(k.m->Positions.Colors[1], 13);
    k.ed.Undo();
    CHECK_EQ(k.m->Positions.Colors[1], 1);
    k.ed.ResetPositionColors();
    CHECK_EQ(k.m->Positions.Colors[0], 0);
    CHECK_EQ(k.m->Positions.Colors[1], 0);
    k.ed.Undo();
    CHECK_EQ(k.m->Positions.Colors[0], 1);
}

// positions 0..n-1 showing patterns 0..n-1, colour 20 + i
void SetPositions(Fixture& f, int n)
{
    f.m->Positions.Length = n;
    f.m->Positions.Loop = 0;
    for (int i = 0; i < n; i++) {
        f.m->Positions.Value[static_cast<size_t>(i)] = i;
        f.m->Positions.Colors[static_cast<size_t>(i)] = 20 + i;
        if (!f.m->Patterns[static_cast<size_t>(i)])
            f.m->Patterns[static_cast<size_t>(i)] = std::make_unique<vt::Pattern>();
    }
    f.ed.SetModules(f.m.get());
}

// the position list as "0,3,4,..."
std::string Order(const vt::VTM& m)
{
    std::string s;
    for (int i = 0; i < m.Positions.Length; i++)
        s += (i ? "," : "") + std::to_string(m.Positions.Value[static_cast<size_t>(i)]);
    return s;
}

std::string ColorOrder(const vt::VTM& m)
{
    std::string s;
    for (int i = 0; i < m.Positions.Length; i++)
        s += (i ? "," : "") + std::to_string(m.Positions.Colors[static_cast<size_t>(i)] - 20);
    return s;
}

void TestDropPositions()
{
    // Move right: the block ends at the cell dropped on
    Fixture f;
    SetPositions(f, 6);
    f.m->Positions.Loop = 3;
    f.ed.SelectPosition(5);
    EditorRequests r = f.ed.DropPositions(1, 2, 4, PositionDrop::Move);
    CHECK(r.modified && r.positionsModified && r.positionChanged && r.lengthChanged && r.redraw);
    CHECK(Order(*f.m) == "0,3,4,1,2,5");
    CHECK(ColorOrder(*f.m) == "0,3,4,1,2,5");
    CHECK_EQ(f.m->Positions.Length, 6);
    CHECK_EQ(f.m->Positions.Loop, 1);  // it follows position 3 (pattern 3)
    CHECK_EQ(f.ed.PositionIndex(), 3);
    CHECK_EQ(f.ed.PatternIndex(), 1);
    CHECK_EQ(f.ed.CurrentPatternLine(), 0);
    CHECK_EQ(f.ed.UndoCount(0), 1);
    f.ed.Undo();
    CHECK(Order(*f.m) == "0,1,2,3,4,5");
    CHECK(ColorOrder(*f.m) == "0,1,2,3,4,5");
    CHECK_EQ(f.m->Positions.Loop, 3);
    CHECK_EQ(f.ed.PositionIndex(), 5);
    f.ed.Redo();
    CHECK(Order(*f.m) == "0,3,4,1,2,5");
    CHECK_EQ(f.m->Positions.Loop, 1);
    CHECK_EQ(f.ed.PositionIndex(), 3);
    // the loop inside the block moves with it
    SetPositions(f, 6);
    f.m->Positions.Loop = 2;
    f.ed.DropPositions(1, 2, 4, PositionDrop::Move);
    CHECK_EQ(f.m->Positions.Loop, 4);
    // a loop after the drop cell stays
    SetPositions(f, 6);
    f.m->Positions.Loop = 5;
    f.ed.DropPositions(1, 2, 4, PositionDrop::Move);
    CHECK_EQ(f.m->Positions.Loop, 5);

    // Move left: the block starts at the cell dropped on
    SetPositions(f, 6);
    f.m->Positions.Loop = 2;
    r = f.ed.DropPositions(3, 4, 1, PositionDrop::Move);
    CHECK(r.positionsModified);
    CHECK(Order(*f.m) == "0,3,4,1,2,5");
    CHECK(ColorOrder(*f.m) == "0,3,4,1,2,5");
    CHECK_EQ(f.m->Positions.Loop, 4);
    CHECK_EQ(f.ed.PositionIndex(), 1);
    CHECK_EQ(f.ed.PatternIndex(), 3);
    SetPositions(f, 6);
    f.m->Positions.Loop = 4;
    f.ed.DropPositions(3, 4, 0, PositionDrop::Move);
    CHECK(Order(*f.m) == "3,4,0,1,2,5");
    CHECK_EQ(f.m->Positions.Loop, 1);
    f.ed.Undo();
    CHECK(Order(*f.m) == "0,1,2,3,4,5");
    CHECK_EQ(f.m->Positions.Loop, 4);
    f.ed.Redo();
    CHECK(Order(*f.m) == "3,4,0,1,2,5");

    // Move to the empty cell after the list: to the end
    SetPositions(f, 6);
    f.m->Positions.Loop = 3;
    f.ed.DropPositions(1, 2, 6, PositionDrop::Move);
    CHECK(Order(*f.m) == "0,3,4,5,1,2");
    CHECK_EQ(f.m->Positions.Loop, 1);
    CHECK_EQ(f.ed.PositionIndex(), 4);
    CHECK_EQ(f.ed.PatternIndex(), 1);
    f.ed.Undo();
    CHECK(Order(*f.m) == "0,1,2,3,4,5");
    f.ed.Redo();
    CHECK(Order(*f.m) == "0,3,4,5,1,2");

    // Nothing inside the block, or out of range; no undo step
    SetPositions(f, 6);
    r = f.ed.DropPositions(1, 3, 1, PositionDrop::Move);
    CHECK(!r.modified);
    r = f.ed.DropPositions(1, 3, 3, PositionDrop::Copy);
    CHECK(!r.modified);
    r = f.ed.DropPositions(1, 3, 7, PositionDrop::Move);
    CHECK(!r.modified);
    r = f.ed.DropPositions(4, 6, 0, PositionDrop::Move);
    CHECK(!r.modified);
    CHECK(Order(*f.m) == "0,1,2,3,4,5");
    CHECK_EQ(f.ed.UndoCount(0), 0);

    // Copy right: after the cell dropped on
    SetPositions(f, 6);
    f.m->Positions.Loop = 3;  // the drop cell: the C# moved it, here it stays
    f.ed.SetCursor(10, 30);
    r = f.ed.DropPositions(1, 2, 3, PositionDrop::Copy);
    CHECK(r.modified && r.positionsModified && r.positionChanged && r.lengthChanged);
    CHECK(Order(*f.m) == "0,1,2,3,1,2,4,5");
    CHECK(ColorOrder(*f.m) == "0,1,2,3,1,2,4,5");
    CHECK_EQ(f.m->Positions.Length, 8);
    CHECK_EQ(f.m->Positions.Loop, 3);
    CHECK_EQ(f.ed.PositionIndex(), 4);
    CHECK_EQ(f.ed.PatternIndex(), 1);
    CHECK_EQ(f.ed.CurrentPatternLine(), 0);
    CHECK_EQ(f.ed.CursorX(), 8);
    CHECK(!f.m->Patterns[6]);  // no new patterns
    f.ed.Undo();
    CHECK(Order(*f.m) == "0,1,2,3,4,5");
    CHECK_EQ(f.m->Positions.Loop, 3);
    f.ed.Redo();
    CHECK(Order(*f.m) == "0,1,2,3,1,2,4,5");
    // a loop after the drop cell moves on
    SetPositions(f, 6);
    f.m->Positions.Loop = 4;
    f.ed.DropPositions(1, 2, 3, PositionDrop::Copy);
    CHECK_EQ(f.m->Positions.Loop, 6);

    // Copy left: at the cell dropped on
    SetPositions(f, 6);
    f.m->Positions.Loop = 1;
    f.ed.DropPositions(3, 4, 1, PositionDrop::Copy);
    CHECK(Order(*f.m) == "0,3,4,1,2,3,4,5");
    CHECK_EQ(f.m->Positions.Loop, 3);
    CHECK_EQ(f.ed.PositionIndex(), 1);
    CHECK_EQ(f.ed.PatternIndex(), 3);
    f.ed.Undo();
    CHECK(Order(*f.m) == "0,1,2,3,4,5");
    CHECK_EQ(f.m->Positions.Loop, 1);
    f.ed.Redo();
    CHECK(Order(*f.m) == "0,3,4,1,2,3,4,5");
    CHECK_EQ(f.m->Positions.Loop, 3);

    // Copy to the end
    SetPositions(f, 6);
    f.m->Positions.Loop = 5;
    f.ed.DropPositions(0, 1, 6, PositionDrop::Copy);
    CHECK(Order(*f.m) == "0,1,2,3,4,5,0,1");
    CHECK_EQ(f.m->Positions.Loop, 5);
    CHECK_EQ(f.ed.PositionIndex(), 6);
    f.ed.Undo();
    CHECK(Order(*f.m) == "0,1,2,3,4,5");
    f.ed.Redo();
    CHECK(Order(*f.m) == "0,1,2,3,4,5,0,1");

    // Clone: new patterns numbered on, the same content, their own
    SetPositions(f, 6);
    f.m->Positions.Loop = 2;
    Pat(*f.m, 1).Length = 20;
    Pat(*f.m, 1).Lines[3].Channel[2].Note = 40;
    Pat(*f.m, 1).Lines[4].Envelope = 0x123;
    Pat(*f.m, 1).Lines[5].Noise = 7;
    Pat(*f.m, 2).Lines[0].Channel[0].Sample = 9;
    r = f.ed.DropPositions(1, 2, 6, PositionDrop::Clone);
    CHECK(r.modified && r.positionsModified && r.positionChanged && r.lengthChanged);
    CHECK(Order(*f.m) == "0,1,2,3,4,5,6,7");
    CHECK(ColorOrder(*f.m) == "0,1,2,3,4,5,1,2");
    CHECK_EQ(f.m->Positions.Loop, 2);
    CHECK_EQ(f.ed.PositionIndex(), 6);
    CHECK_EQ(f.ed.PatternIndex(), 6);
    CHECK_EQ(Pat(*f.m, 6).Length, 20);
    CHECK_EQ(Cell(*f.m, 6, 3, 2).Note, 40);
    CHECK_EQ(Pat(*f.m, 6).Lines[4].Envelope, 0x123);
    CHECK_EQ(Pat(*f.m, 6).Lines[5].Noise, 7);
    CHECK_EQ(Cell(*f.m, 7, 0, 0).Sample, 9);
    Pat(*f.m, 6).Lines[3].Channel[2].Note = 41;
    CHECK_EQ(Cell(*f.m, 1, 3, 2).Note, 40);
    Pat(*f.m, 6).Lines[3].Channel[2].Note = 40;
    f.ed.Undo();
    CHECK(Order(*f.m) == "0,1,2,3,4,5");
    CHECK(!f.m->Patterns[6] && !f.m->Patterns[7]);
    f.ed.Redo();
    CHECK(Order(*f.m) == "0,1,2,3,4,5,6,7");
    CHECK_EQ(Cell(*f.m, 6, 3, 2).Note, 40);
    CHECK_EQ(Pat(*f.m, 6).Length, 20);
    // cloned right (after the drop cell) and left (at it), a pattern twice
    SetPositions(f, 6);
    f.m->Positions.Value[2] = 1;
    f.m->Positions.Loop = 4;
    f.ed.DropPositions(1, 2, 3, PositionDrop::Clone);
    CHECK(Order(*f.m) == "0,1,1,3,6,7,4,5");
    CHECK_EQ(f.m->Positions.Loop, 6);
    CHECK_EQ(f.ed.PositionIndex(), 4);
    CHECK_EQ(Pat(*f.m, 7).Length, 20);
    SetPositions(f, 6);
    f.ed.DropPositions(4, 4, 0, PositionDrop::Clone);
    CHECK(Order(*f.m) == "6,0,1,2,3,4,5");
    CHECK_EQ(f.ed.PositionIndex(), 0);

    // Limits: 256 positions
    SetPositions(f, 6);
    f.m->Positions.Length = vt::MaxPositionCount - 1;
    r = f.ed.DropPositions(0, 1, 3, PositionDrop::Copy);
    CHECK(!r.modified && !r.message.empty());
    CHECK_EQ(f.m->Positions.Length, vt::MaxPositionCount - 1);
    CHECK_EQ(f.ed.UndoCount(0), 0);
    r = f.ed.DropPositions(0, 0, vt::MaxPositionCount - 1, PositionDrop::Copy);
    CHECK(r.modified && r.message.empty());
    CHECK_EQ(f.m->Positions.Length, vt::MaxPositionCount);
    CHECK_EQ(f.ed.PositionIndex(), vt::MaxPositionIndex);
    r = f.ed.DropPositions(0, 0, 3, PositionDrop::Move);  // a move still works
    CHECK(r.modified);
    // ... and the last pattern number
    SetPositions(f, 6);
    f.m->Positions.Value[5] = vt::MaxPatternIndex - 1;
    r = f.ed.DropPositions(1, 2, 6, PositionDrop::Clone);
    CHECK(!r.modified && !r.message.empty());
    CHECK_EQ(f.m->Positions.Length, 6);
    CHECK_EQ(f.ed.UndoCount(0), 0);
    r = f.ed.DropPositions(1, 1, 6, PositionDrop::Clone);
    CHECK(r.modified);
    CHECK_EQ(f.m->Positions.Value[6], vt::MaxPatternIndex);
}

} // namespace

int main()
{
    TestGeometry();
    TestNoteEntry();
    TestAutoStep();
    TestHexEntry();
    TestUndoRedo();
    TestLines();
    TestSelectionClipboard();
    TestOtherFormats();
    TestTranspose();
    TestMoveBetweenPatterns();
    TestMouse();
    TestTurboSound();
    TestExpandCompress();
    TestAutoEnvAndEnvelopeNotes();
    TestPlayKeys();
    TestFollowPlay();
    TestSplitPattern();
    TestPackPattern();
    TestSwapChannels();
    TestPositionCommands();
    TestDropPositions();
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
