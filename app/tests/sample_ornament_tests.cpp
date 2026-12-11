// Tests of the sample and ornament editors' models (no SDL, Slint or GL).

#include "editor/FileBrowser.h"
#include "editor/OrnamentEditor.h"
#include "editor/SampleEditor.h"
#include "editor/TestLine.h"

#include <vt/AY.h>
#include <vt/Main.h>
#include <vt/VTM.h>
#include <vt/VTModule.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

using namespace editor;

namespace {

int failures = 0;
int checks = 0;

#define CHECK(cond)                                                                \
    do {                                                                           \
        checks++;                                                                  \
        if (!(cond)) {                                                             \
            failures++;                                                            \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);            \
        }                                                                          \
    } while (0)

KeyEvent K(Key k, bool shift = false, bool ctrl = false, bool alt = false)
{
    KeyEvent e;
    e.key = k;
    e.mods.shift = shift;
    e.mods.control = ctrl;
    e.mods.alt = alt;
    return e;
}

KeyEvent C(char c, bool shift = false, bool ctrl = false, bool alt = false)
{
    KeyEvent e = K(Key::Character, shift, ctrl, alt);
    e.text = std::string(1, c);
    return e;
}

MouseCell M(MouseEvent::Type t, MouseButton b, int col, int row, float y, bool shift = false, bool ctrl = false)
{
    MouseCell m;
    m.type = t;
    m.button = b;
    m.col = col;
    m.row = row;
    m.y = y;
    m.mods.shift = shift;
    m.mods.control = ctrl;
    return m;
}

std::unique_ptr<vt::VTM> NewModule()
{
    auto vtm = std::make_unique<vt::VTM>();
    vtm->NoteTable = vt::NoteTableType::ProTracker;
    vtm->InitialDelay = 3;
    for (int i = 0; i < 4; i++) {
        vtm->ReservedPattern.Lines[static_cast<size_t>(i)].Channel[0].Note = 36;  // C-4
        vtm->ReservedPattern.Lines[static_cast<size_t>(i)].Channel[0].Sample = 1;
        vtm->ReservedPattern.Lines[static_cast<size_t>(i)].Channel[0].Ornament = 1;
        vtm->ReservedPattern.Lines[static_cast<size_t>(i)].Channel[0].Volume = 15;
    }
    return vtm;
}

void TestNoteKeys()
{
    CHECK(NoteKey(C('z')) == 0);
    CHECK(NoteKey(C('Q')) == 12);
    CHECK(NoteKey(C('a')) == -2);
    CHECK(NoteKey(C('k')) == -1);
    CHECK(NoteKey(C(']')) == 31);
    CHECK(NoteKey(C('f')) == -3);
    CHECK(NoteKey(K(Key::Up)) == -3);
    CHECK(HexKey(C('B')) == 11);
    CHECK(Ns(-1) == -1 && Ns(0x1F) == -1 && Ns(15) == 15 && Ns(16) == -16);
}

void TestSampleFields()
{
    auto vtm = NewModule();
    SampleEditor ed;
    ed.SetModule(vtm.get());
    ed.lineCount = 16;
    CHECK(ed.SampleIndex() == 1);
    CHECK(ed.ShownSample() == nullptr);

    // T toggles the tone mask and creates the sample
    SamOrnRequests r = ed.KeyDown(C('t'));
    CHECK(ed.ShownSample() != nullptr);
    CHECK(ed.ShownSample()->Ticks[0].Mixer_Ton);
    CHECK(r.modified && r.redraw);
    ed.KeyDown(C('n'));
    ed.KeyDown(C('m'));
    CHECK(ed.ShownSample()->Ticks[0].Mixer_Noise && ed.ShownSample()->Ticks[0].Envelope_Enabled);

    // tone: cursor to column 5, type 1 2 3
    ed.KeyDown(K(Key::Right));
    ed.KeyDown(K(Key::Right));
    CHECK(ed.cursorX == 2);
    ed.KeyDown(K(Key::Right));
    CHECK(ed.cursorX == 4);
    ed.KeyDown(K(Key::Right));
    CHECK(ed.cursorX == 5);
    CHECK(ed.CaretWidth() == 3);
    ed.KeyDown(C('1'));
    ed.KeyDown(C('2'));
    ed.KeyDown(C('3'));
    CHECK(ed.ShownSample()->Ticks[0].AddToTone == 0x123);
    ed.KeyDown(K(Key::Space));
    CHECK(ed.ShownSample()->Ticks[0].AddToTone == -0x123);
    // + / - step the value (Shift: 32)
    ed.KeyDown(K(Key::NumpadPlus));
    CHECK(ed.ShownSample()->Ticks[0].AddToTone == -0x122);
    ed.KeyDown(K(Key::NumpadMinus, true));
    CHECK(ed.ShownSample()->Ticks[0].AddToTone == -0x122 - 32);

    // the cursor's stops
    ed.KeyDown(K(Key::Right));
    CHECK(ed.cursorX == 8);
    ed.KeyDown(K(Key::Right));
    CHECK(ed.cursorX == 10);
    ed.KeyDown(K(Key::Right));
    ed.KeyDown(K(Key::Right));
    CHECK(ed.cursorX == 14);
    ed.KeyDown(K(Key::Right));
    CHECK(ed.cursorX == 17);
    ed.KeyDown(K(Key::Right));
    CHECK(ed.cursorX == 19);
    ed.KeyDown(K(Key::Left));
    CHECK(ed.cursorX == 17);
    ed.KeyDown(K(Key::End));
    CHECK(ed.cursorX == 20);

    // volume beyond the end lengthens the sample
    for (int i = 0; i < 5; i++)
        ed.KeyDown(K(Key::Down));
    CHECK(ed.CurrentLine() == 5);
    ed.KeyDown(C('c'));
    CHECK(ed.ShownSample()->Ticks[5].Amplitude == 12);
    CHECK(ed.ShownSample()->Length == 6);
    // Shift+End: length, Shift+Home: loop
    ed.KeyDown(K(Key::Up));
    ed.KeyDown(K(Key::Up));
    r = ed.KeyDown(K(Key::End, true));
    CHECK(ed.ShownSample()->Length == 4);
    CHECK(r.lengthLoopChanged);
    ed.KeyDown(K(Key::Up));
    ed.KeyDown(K(Key::Up));
    ed.KeyDown(K(Key::Home, true));
    CHECK(ed.ShownSample()->Loop == 1);

    // volume slide toggles . -> v -> ^ -> .
    ed.KeyDown(K(Key::Space));
    CHECK(ed.ShownSample()->Ticks[1].Amplitude_Sliding && !ed.ShownSample()->Ticks[1].Amplitude_Slide_Up);
    ed.KeyDown(K(Key::Space));
    CHECK(ed.ShownSample()->Ticks[1].Amplitude_Slide_Up);
    ed.KeyDown(K(Key::Space));
    CHECK(!ed.ShownSample()->Ticks[1].Amplitude_Sliding);

    // undo all the way back, then redo
    int n = 0;
    while (ed.CanUndo()) {
        ed.Undo();
        n++;
    }
    CHECK(n > 10);
    CHECK(ed.ShownSample()->Length == 1 && !ed.ShownSample()->Ticks[0].Mixer_Ton);
    ed.Redo();
    CHECK(ed.ShownSample()->Ticks[0].Mixer_Ton);
    while (ed.CanRedo())
        ed.Redo();
    CHECK(ed.ShownSample()->Length == 4 && ed.ShownSample()->Loop == 1);
    CHECK(ed.ShownSample()->Ticks[0].AddToTone == -0x122 - 32);
    // Ctrl+Z goes through KeyDown too (the last step: the slide's third toggle)
    ed.KeyDown(C('z', false, true));
    CHECK(ed.ShownSample()->Ticks[1].Amplitude_Sliding && ed.ShownSample()->Ticks[1].Amplitude_Slide_Up);
    ed.KeyDown(C('y', false, true));
    CHECK(!ed.ShownSample()->Ticks[1].Amplitude_Sliding);
}

void TestSampleInsertDeleteAndClipboard()
{
    auto vtm = NewModule();
    SampleEditor ed;
    ed.SetModule(vtm.get());
    vt::Sample::ValidateSample(1, *vtm);
    vt::Sample& s = *vtm->Samples[1];
    s.Length = 4;
    s.Loop = 2;
    for (int i = 0; i < 4; i++)
        s.Ticks[static_cast<size_t>(i)].Amplitude = static_cast<uint8_t>(i + 1);

    // Insert at line 1: lengthens, the loop moves down
    ed.KeyDown(K(Key::Down));
    ed.KeyDown(K(Key::Insert));
    CHECK(s.Length == 5 && s.Loop == 3);
    CHECK(s.Ticks[1].Amplitude == 2 && s.Ticks[2].Amplitude == 2 && s.Ticks[4].Amplitude == 4);
    // value semantics (in C# the inserted tick aliased its neighbour)
    s.Ticks[1].Amplitude = 9;
    CHECK(s.Ticks[2].Amplitude == 2);
    ed.KeyDown(K(Key::Delete));
    CHECK(s.Length == 4 && s.Loop == 2 && s.Ticks[1].Amplitude == 2);

    // Shift+Down selects lines 1..2; Ctrl+C copies them
    ed.KeyDown(K(Key::Down, true));
    CHECK(ed.isSelecting && ed.selectionStart == 1 && ed.selectionEnd == 2);
    ed.KeyDown(C('c', false, true));
    CHECK(!ed.isSelecting);
    CHECK(SamOrnClipboard::Get().last == LastClipboard::Samples);
    CHECK(vt::Main::BuffSample && vt::Main::BuffSample->Length == 2);
    CHECK(vt::Main::BuffSample->Ticks[0].Amplitude == 2 && vt::Main::BuffSample->Ticks[1].Amplitude == 3);
    // paste at line 5: extends the sample
    for (int i = 0; i < 3; i++)
        ed.KeyDown(K(Key::Down));
    CHECK(ed.CurrentLine() == 5);
    ed.KeyDown(C('v', false, true));
    CHECK(s.Length == 7 && s.Ticks[5].Amplitude == 2 && s.Ticks[6].Amplitude == 3);
    ed.Undo();
    CHECK(s.Length == 4);

    // copy all, clear, paste whole
    ed.CopyAll();
    CHECK(vt::Main::BuffSample->Length == 4 && vt::Main::BuffSample->Loop == 2);
    ed.Clear();
    CHECK(s.Length == 1 && s.Ticks[2].Amplitude == 0);
    ed.PasteWhole();
    CHECK(s.Length == 4 && s.Loop == 2 && s.Ticks[3].Amplitude == 4);

    // column block: Ctrl+arrows from the volume column, copy, paste elsewhere
    ed.KeyDown(K(Key::Home, false, true));  // top
    ed.KeyDown(K(Key::End));                // column 20
    ed.KeyDown(K(Key::Down, false, true));  // starts the block
    CHECK(ed.isColSelecting && ed.colSel.fromColumn == 6);
    ed.KeyDown(K(Key::Down, false, true));
    CHECK(ed.colSel.fromLine == 0 && ed.colSel.toLine == 1);
    ed.Copy();
    CHECK(SamOrnClipboard::Get().sampleColumns.ready);
    for (int i = 0; i < 9; i++)
        ed.KeyDown(K(Key::Down));
    CHECK(ed.CurrentLine() == 10);
    ed.Paste();
    CHECK(s.Ticks[10].Amplitude == 1 && s.Ticks[11].Amplitude == 2 && s.Length == 12);
    CHECK(!s.Ticks[10].Mixer_Ton);
    SamOrnClipboard::Get().sampleColumns.ready = false;

    // Ctrl+A then Delete-free: + raises the volume of the selected lines
    ed.KeyDown(C('a', false, true));
    CHECK(ed.isSelecting && ed.selectionStart == 0 && ed.selectionEnd == 63);
    ed.KeyDown(K(Key::NumpadPlus));
    CHECK(s.Ticks[0].Amplitude == 2 && s.Ticks[10].Amplitude == 2);
}

void TestSampleMouse()
{
    auto vtm = NewModule();
    SampleEditor ed;
    ed.SetModule(vtm.get());
    ed.lineCount = 16;

    // the amplitude bars: column 3 + 21 + v is volume v
    ed.Mouse(M(MouseEvent::Type::Press, MouseButton::Left, 3 + 21 + 7, 0, 5));
    CHECK(ed.ShownSample() && ed.ShownSample()->Ticks[0].Amplitude == 7);
    ed.Mouse(M(MouseEvent::Type::Move, MouseButton::None, 3 + 21 + 9, 1, 25));
    ed.Mouse(M(MouseEvent::Type::Move, MouseButton::None, 3 + 21 + 11, 2, 45));
    SamOrnRequests r = ed.Mouse(M(MouseEvent::Type::Release, MouseButton::Left, 3 + 21 + 11, 2, 45));
    CHECK(ed.ShownSample()->Ticks[1].Amplitude == 9 && ed.ShownSample()->Ticks[2].Amplitude == 11);
    CHECK(r.modified);
    // one drag, one undo step
    ed.Undo();
    CHECK(ed.ShownSample()->Ticks[0].Amplitude == 0 && ed.ShownSample()->Ticks[2].Amplitude == 0);
    CHECK(!ed.CanUndo());

    // drag down the T column: the first click toggles, the rest follow it
    ed.Mouse(M(MouseEvent::Type::Press, MouseButton::Left, 3, 0, 5));
    ed.Mouse(M(MouseEvent::Type::Move, MouseButton::None, 3, 1, 25));
    ed.Mouse(M(MouseEvent::Type::Move, MouseButton::None, 3, 2, 45));
    ed.Mouse(M(MouseEvent::Type::Release, MouseButton::Left, 3, 2, 45));
    CHECK(ed.ShownSample()->Ticks[0].Mixer_Ton && ed.ShownSample()->Ticks[1].Mixer_Ton &&
          ed.ShownSample()->Ticks[2].Mixer_Ton && !ed.ShownSample()->Ticks[3].Mixer_Ton);

    // right drag: loop at the start line, length to the end line
    ed.Mouse(M(MouseEvent::Type::Press, MouseButton::Right, 10, 2, 45));
    ed.Mouse(M(MouseEvent::Type::Move, MouseButton::None, 10, 7, 145));
    ed.Mouse(M(MouseEvent::Type::Release, MouseButton::Right, 10, 7, 145));
    CHECK(ed.ShownSample()->Loop == 2 && ed.ShownSample()->Length == 8);

    // shift drag selects lines
    ed.Mouse(M(MouseEvent::Type::Press, MouseButton::Left, 10, 1, 25, true));
    ed.Mouse(M(MouseEvent::Type::Move, MouseButton::None, 10, 4, 85, true));
    CHECK(ed.isSelecting && ed.selectionStart == 1 && ed.selectionEnd == 4);
    ed.Mouse(M(MouseEvent::Type::Release, MouseButton::Left, 10, 4, 85, true));

    // ctrl drag selects columns
    ed.Mouse(M(MouseEvent::Type::Press, MouseButton::Left, 3 + 5, 0, 5, false, true));
    ed.Mouse(M(MouseEvent::Type::Move, MouseButton::None, 3 + 19, 3, 65, false, true));
    CHECK(ed.isColSelecting && ed.colSel.fromColumn == 4 && ed.colSel.toColumn == 6);
    CHECK(ed.colSel.fromLine == 0 && ed.colSel.toLine == 3);
    ed.Mouse(M(MouseEvent::Type::Release, MouseButton::Left, 3 + 19, 3, 65, false, true));

    // wheel scrolls
    MouseCell w;
    w.type = MouseEvent::Type::Wheel;
    w.wheelDelta = -1;
    ed.isColSelecting = false;
    ed.Mouse(w);
    CHECK(ed.shownFrom == 1);
}

void TestSampleNotes()
{
    auto vtm = NewModule();
    SampleEditor ed;
    ed.SetModule(vtm.get());

    // Shift+note plays the test line (an octave up, as the C# did)
    SamOrnRequests r = ed.KeyDown(C('z', true));
    CHECK(r.playTestLine == 1);
    CHECK(vtm->ReservedPattern.Lines[1].Channel[0].Note == 36 + 12);
    CHECK(ed.isLineTesting);
    r = ed.KeyUp(C('z', true));
    CHECK(r.stopTestLine);
    // Alt+3: the octave
    r = ed.KeyDown(C('3', false, false, true));
    CHECK(r.octaveChanged && ed.octave == 3 && ed.testLine.testOct == 3);

    // tone shift as note: a note key in the tone column sets the tone shift
    ed.SetToneShiftAsNote(true);
    ed.KeyDown(K(Key::Right));
    ed.KeyDown(K(Key::Right));
    ed.KeyDown(K(Key::Right));
    CHECK(ed.cursorX == 4);
    // the test line now plays C-5 (48); C-6 is an octave above
    ed.SetOctave(6);
    ed.KeyDown(C('z'));
    const int f4 = vt::VTModule::GetNoteFreq(vtm->NoteTable, 48);
    const int f5 = vt::VTModule::GetNoteFreq(vtm->NoteTable, 48 + 12);
    CHECK(ed.ShownSample()->Ticks[0].AddToTone == static_cast<int16_t>(f5 - f4));

    // paste an ornament into the sample: one note per line, volume F
    vt::Main::InitBuffOrnament();
    vt::Main::BuffOrnament->Length = 3;
    vt::Main::BuffOrnament->Offsets[0] = 0;
    vt::Main::BuffOrnament->Offsets[1] = 4;
    vt::Main::BuffOrnament->Offsets[2] = 7;
    SamOrnClipboard::Get().last = LastClipboard::Ornaments;
    ed.SetToneShiftAsNote(false);
    ed.Clear();
    ed.Paste();
    const vt::Sample& s = *ed.ShownSample();
    CHECK(s.Length == 3);
    CHECK(s.Ticks[0].AddToTone == 0 && s.Ticks[0].Mixer_Ton && s.Ticks[0].Amplitude == 15);
    const int base = vtm->ReservedPattern.Lines[1].Channel[0].Note;
    CHECK(s.Ticks[2].AddToTone ==
          static_cast<int16_t>(vt::VTModule::GetNoteFreq(vtm->NoteTable, base + 7) -
                               vt::VTModule::GetNoteFreq(vtm->NoteTable, base)));
    SamOrnClipboard::Get().last = LastClipboard::None;
}

void TestSampleFiles()
{
    vt::Sample s;
    s.Length = 3;
    s.Loop = 1;
    s.Ticks[0].Mixer_Ton = true;
    s.Ticks[0].Amplitude = 15;
    s.Ticks[1].AddToTone = -5;
    s.Ticks[1].Ton_Accumulation = true;
    s.Ticks[1].Amplitude = 12;
    s.Ticks[2].Mixer_Noise = true;
    s.Ticks[2].Add_to_Envelope_or_Noise = -3;
    s.Ticks[2].Amplitude = 8;
    s.Ticks[2].Amplitude_Sliding = true;
    const std::string text = SampleEditor::FormatVts(&s);
    vt::Sample back;
    CHECK(SampleEditor::ParseVts(text, back));
    CHECK(SameSample(s, back));

    // the C# wrote every tick on one line
    std::string one = "[Sample]\r\n";
    for (int i = 0; i < s.Length; i++) {
        one += vt::VTModule::GetSampleString(s.Ticks[static_cast<size_t>(i)], false, false);
        if (i == s.Loop)
            one += " L";
    }
    one += "\r\n";
    vt::Sample back2;
    CHECK(SampleEditor::ParseVts(one, back2));
    CHECK(SameSample(s, back2));
    CHECK(!SampleEditor::ParseVts("[Ornament]\nL0,1\n", back2));

    // through a file, with undo
    auto vtm = NewModule();
    SampleEditor ed;
    ed.SetModule(vtm.get());
    const std::string path = (std::filesystem::temp_directory_path() / "vt_sample_test.vts").string();
    {
        std::ofstream f(path, std::ios::binary);
        f << text;
    }
    std::string error;
    SamOrnRequests r;
    CHECK(ed.LoadFile(path, error, &r));
    CHECK(r.lengthLoopChanged && SameSample(*ed.ShownSample(), s));
    ed.Undo();
    CHECK(ed.ShownSample()->Length == 1);
    // preview: slot 32, the test line copied to line 3
    r = ed.PreviewFile(path, error);
    CHECK(vtm->Samples[vt::PreviewSampleIndex] && SameSample(*vtm->Samples[vt::PreviewSampleIndex], s));
    CHECK(r.playTestLine == 3 && vtm->ReservedPattern.Lines[3].Channel[0].Sample == vt::PreviewSampleIndex);
    std::filesystem::remove(path);
}

void TestUnloop()
{
    auto vtm = NewModule();
    SampleEditor ed;
    ed.SetModule(vtm.get());
    vt::Sample::ValidateSample(1, *vtm);
    vt::Sample& s = *vtm->Samples[1];
    s.Length = 3;
    s.Loop = 1;
    s.Ticks[0].Amplitude = 15;
    s.Ticks[1].Amplitude = 10;
    s.Ticks[1].Amplitude_Sliding = true;  // down
    s.Ticks[2].Amplitude = 10;
    ed.Unloop(2, true);
    // 3 + 2 * 2 lines, the loop on the last copy
    CHECK(s.Length == 7 && s.Loop == 5);
    CHECK(s.Ticks[1].Amplitude == 9 && s.Ticks[3].Amplitude == 8 && s.Ticks[5].Amplitude == 7);
    CHECK(!s.Ticks[3].Amplitude_Sliding);
    ed.Undo();
    CHECK(s.Length == 3 && s.Loop == 1);
    ed.Unloop(0, false);
    CHECK(s.Length == 64 && s.Loop == 63);
}

void TestOrnament()
{
    auto vtm = NewModule();
    OrnamentEditor ed;
    ed.SetModule(vtm.get());
    ed.rows = 8;
    CHECK(ed.OrnamentIndex() == 1);
    CHECK(ed.LineCount() == 32);

    // digits are decimal; space flips the sign
    ed.KeyDown(C('1'));
    ed.KeyDown(C('2'));
    CHECK(ed.ShownOrnament() && ed.ShownOrnament()->Offsets[0] == 12);
    ed.KeyDown(K(Key::Space));
    CHECK(ed.ShownOrnament()->Offsets[0] == -12);
    // + / -: 1, Shift 3, Ctrl 12
    ed.KeyDown(K(Key::NumpadPlus, false, true));
    CHECK(ed.ShownOrnament()->Offsets[0] == 0);
    ed.KeyDown(K(Key::NumpadMinus, true));
    CHECK(ed.ShownOrnament()->Offsets[0] == -3);
    // a note key sets the offset to that semitone
    ed.KeyDown(K(Key::Down));
    ed.KeyDown(C('m'));
    CHECK(ed.ShownOrnament()->Offsets[1] == 11);
    // the cursor wraps into the next column
    for (int i = 0; i < 7; i++)
        ed.KeyDown(K(Key::Down));
    CHECK(ed.cursorX == ed.CharCount() && ed.cursorY == 0 && ed.CurrentLine() == 8);
    ed.KeyDown(K(Key::Up));
    CHECK(ed.CurrentLine() == 7 && ed.cursorX == 0);
    // Shift+End / Shift+Home
    ed.KeyDown(K(Key::End, true));
    CHECK(ed.ShownOrnament()->Length == 8);
    ed.KeyDown(K(Key::Up));
    ed.KeyDown(K(Key::Up));
    ed.KeyDown(K(Key::Home, true));
    CHECK(ed.ShownOrnament()->Loop == 5);
    // Insert / Delete
    ed.KeyDown(K(Key::Home, false, true));
    ed.KeyDown(K(Key::Insert));
    CHECK(ed.ShownOrnament()->Length == 9 && ed.ShownOrnament()->Loop == 6);
    CHECK(ed.ShownOrnament()->Offsets[0] == -3 && ed.ShownOrnament()->Offsets[1] == -3 &&
          ed.ShownOrnament()->Offsets[2] == 11);
    ed.KeyDown(K(Key::Delete));
    CHECK(ed.ShownOrnament()->Length == 8 && ed.ShownOrnament()->Offsets[1] == 11);

    // copy two lines, paste them at line 10
    ed.KeyDown(K(Key::Down, true));
    CHECK(ed.isSelecting && ed.selectionStart == 0 && ed.selectionEnd == 1);
    ed.KeyDown(C('c', false, true));
    CHECK(vt::Main::BuffOrnament->Length == 2 && !vt::Main::BuffOrnament->CopyAll);
    ed.KeyDown(K(Key::Right));
    ed.KeyDown(K(Key::Down));
    CHECK(ed.CurrentLine() == 10);
    ed.KeyDown(K(Key::Insert, true));
    CHECK(ed.ShownOrnament()->Length == 12 && ed.ShownOrnament()->Offsets[10] == -3 &&
          ed.ShownOrnament()->Offsets[11] == 11);

    // undo / redo
    ed.Undo();
    CHECK(ed.ShownOrnament()->Length == 8);
    ed.Redo();
    CHECK(ed.ShownOrnament()->Length == 12);

    // right click flips a sign; right drag sets loop and length
    ed.KeyDown(K(Key::Home, false, true));
    ed.Mouse(M(MouseEvent::Type::Press, MouseButton::Right, 4, 0, 5));
    ed.Mouse(M(MouseEvent::Type::Release, MouseButton::Right, 4, 0, 5));
    CHECK(ed.ShownOrnament()->Offsets[0] == 3);
    ed.Mouse(M(MouseEvent::Type::Press, MouseButton::Right, 4, 1, 25));
    ed.Mouse(M(MouseEvent::Type::Move, MouseButton::None, 4, 3, 65));
    ed.Mouse(M(MouseEvent::Type::Move, MouseButton::None, 4, 5, 105));
    ed.Mouse(M(MouseEvent::Type::Release, MouseButton::Right, 4, 5, 105));
    CHECK(ed.ShownOrnament()->Loop == 1 && ed.ShownOrnament()->Length == 6);

    // .vto
    const std::string text = OrnamentEditor::FormatVto(ed.ShownOrnament());
    vt::Ornament back;
    CHECK(OrnamentEditor::ParseVto(text, back));
    CHECK(back.Length == ed.ShownOrnament()->Length && back.Loop == ed.ShownOrnament()->Loop);
    CHECK(std::equal(back.Offsets.begin(), back.Offsets.begin() + back.Length, ed.ShownOrnament()->Offsets.begin()));
    CHECK(OrnamentEditor::ParseVto("[ORNAMENT]\nL0,1,2,\n", back) && back.Length == 3 && back.Offsets[2] == 2);

    // Shift+note plays the ornament test line; key up stops it
    SamOrnRequests r = ed.KeyDown(C('x', true));
    CHECK(r.playTestLine == 0);
    r = ed.KeyUp(C('x', true));
    CHECK(r.stopTestLine);

    // tone shift as note: Shift+note sets the offset and borrows the sample test line
    ed.SetToneShiftAsNote(true);
    const vt::ChannelLine saved = vtm->ReservedPattern.Lines[1].Channel[0];
    ed.SetOctave(4);
    const int base = vtm->ReservedPattern.Lines[0].Channel[0].Note;  // set by the Shift+X above
    r = ed.KeyDown(C('e', true));  // E-4
    CHECK(ed.ShownOrnament()->Offsets[static_cast<size_t>(ed.CurrentLine())] == 16 + 36 - base);
    CHECK(r.playTestLine == 1 && vtm->ReservedPattern.Lines[1].Channel[0].Ornament == 0);
    r = ed.KeyUp(C('e', true));
    CHECK(r.stopTestLine && vtm->ReservedPattern.Lines[1].Channel[0].Sample == saved.Sample &&
          vtm->ReservedPattern.Lines[1].Channel[0].Ornament == saved.Ornament);
}

void TestPatternPastes()
{
    auto vtm = NewModule();
    vtm->Patterns[0] = std::make_unique<vt::Pattern>();
    vtm->Positions.Length = 1;
    vtm->Positions.Value[0] = 0;
    vt::Sample::ValidateSample(1, *vtm);
    vt::Sample& s1 = *vtm->Samples[1];
    s1.Length = 1;
    s1.Ticks[0].Mixer_Ton = true;
    s1.Ticks[0].Amplitude = 15;
    vt::Pattern& p = *vtm->Patterns[0];
    p.Length = 8;
    p.Lines[0].Channel[1].Note = 36;  // C-4
    p.Lines[0].Channel[1].Sample = 1;
    p.Lines[0].Channel[1].Volume = 15;
    p.Lines[2].Channel[1].Note = 40;  // E-4
    p.Lines[3].Channel[1].AdditionalCommand.Number = 0xB;
    p.Lines[3].Channel[1].AdditionalCommand.Parameter = 1;

    TracksCopy& tc = SamOrnClipboard::Get().tracks;
    tc.srcVtm = vtm.get();
    tc.pattern = p;
    tc.patternIndex = 0;
    tc.positionIndex = 0;
    tc.channel = 1;
    tc.fromLine = 0;
    tc.toLine = 3;
    tc.ornament = tc.command = false;
    SamOrnClipboard::Get().last = LastClipboard::Tracks;

    // as an ornament: speed 3, 3, 3, then 1 (B01) -> 10 lines
    OrnamentEditor oe;
    oe.SetModule(vtm.get());
    oe.SetOrnamentIndex(2);
    oe.Paste();
    const vt::Ornament& o = *oe.ShownOrnament();
    CHECK(o.Length == 10);
    CHECK(o.Offsets[0] == 0 && o.Offsets[5] == 0 && o.Offsets[6] == 4 && o.Offsets[9] == 4);

    // as a sample: one line per interrupt (3 lines of speed 3 + B01 -> 10)
    vt::AY::SetDefault(44100, 2, 16);
    SampleEditor se;
    se.SetModule(vtm.get());
    se.SetSampleIndex(2);
    SamOrnRequests r = se.Paste();
    CHECK(r.message.empty());
    const vt::Sample& s = *se.ShownSample();
    CHECK(s.Length == 10);
    CHECK(s.Ticks[0].Mixer_Ton && !s.Ticks[0].Mixer_Noise && s.Ticks[0].Amplitude == 15);
    const int c4 = vt::VTModule::GetNoteFreq(vtm->NoteTable, 36);
    const int e4 = vt::VTModule::GetNoteFreq(vtm->NoteTable, 40);
    CHECK(s.Ticks[0].AddToTone == 0);  // the test line plays C-4 too
    CHECK(s.Ticks[6].AddToTone == static_cast<int16_t>(e4 - c4));
    se.Undo();
    CHECK(se.ShownSample()->Length == 1);
    SamOrnClipboard::Get().last = LastClipboard::None;
    tc.srcVtm = nullptr;
}

void TestTestLine()
{
    auto vtm = NewModule();
    SampleEditor ed;
    ed.SetModule(vtm.get());
    TestLine& t = ed.testLine;
    CHECK(t.Text() == "....|..|C-4 1F1F ....");  // (the reserved lines start with envelope F: off)
    // the cursor's stops
    t.cursorX = 8;
    ed.TestLineKeyDown(K(Key::Right));
    CHECK(t.cursorX == 12);
    ed.TestLineKeyDown(K(Key::Left));
    CHECK(t.cursorX == 8);
    // a note plays the line
    SamOrnRequests r = ed.TestLineKeyDown(C('q'));
    CHECK(r.playTestLine == 1 && vtm->ReservedPattern.Lines[1].Channel[0].Note == 36 + 12);
    r = ed.TestLineKeyUp(C('q'));
    CHECK(r.stopTestLine);
    // the sample digit picks the sample shown
    t.cursorX = 12;
    r = ed.TestLineKeyDown(C('3'));
    CHECK(ed.SampleIndex() == 3 && vtm->ReservedPattern.Lines[1].Channel[0].Sample == 3);
    // envelope digits: all four survive (C# cast to a byte)
    t.cursorX = 0;
    ed.TestLineKeyDown(C('1'));
    t.cursorX = 3;
    ed.TestLineKeyDown(C('f'));
    CHECK(vtm->ReservedPattern.Lines[1].Envelope == 0x100F);
    // Ctrl+Enter on the ornament number opens the ornament (the line is copied to line 0)
    t.cursorX = 14;
    r = ed.TestLineKeyDown(K(Key::Return, false, true));
    CHECK(r.openOrnament == 1 && vtm->ReservedPattern.Lines[0].Envelope == 0x100F);
    // ` goes back to the editor
    r = ed.TestLineKeyDown(C('`'));
    CHECK(r.focusEditor);
    // a click on the note
    ed.TestLineClick(9, {});
    CHECK(t.cursorX == 8);

    // the pattern editor's Ctrl+click fills line 0
    vt::Pattern p;
    p.Lines[0].Channel[2].Note = 30;
    p.Lines[0].Channel[2].Sample = 5;
    p.Lines[0].Channel[2].Ornament = 2;
    p.Lines[0].Channel[2].Volume = 9;
    p.Lines[3].Channel[2].Volume = 0;
    int sample = 0, ornament = 0;
    TestLine::FillFromPattern(*vtm, p, 3, 2, sample, ornament);
    CHECK(sample == 5 && ornament == 2);
    CHECK(vtm->ReservedPattern.Lines[0].Channel[0].Note == 30 && vtm->ReservedPattern.Lines[0].Channel[0].Volume == 9);

    // MIDI
    r = ed.MidiNoteOn(50);
    CHECK(r.playTestLine == 1 && vtm->ReservedPattern.Lines[1].Channel[0].Note == 50);
    CHECK(!ed.MidiNoteOff(51).stopTestLine);
    CHECK(ed.MidiNoteOff(50).stopTestLine);
}

void TestFileBrowser()
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "vt_browser_test";
    fs::remove_all(dir);
    fs::create_directories(dir / "Sub");
    std::ofstream(dir / "b.vts") << "[Sample]\n";
    std::ofstream(dir / "A.vts") << "[Sample]\n";
    std::ofstream(dir / "c.vto") << "[Ornament]\n";

    FileBrowser b("vts");
    b.currentDir = dir.string();
    b.InitDir();
    CHECK(b.items.size() == 4);
    CHECK(b.items[0].isUp && b.items[1].text == "[Sub]" && b.items[2].text == "A.vts" && b.items[3].text == "b.vts");
    FileBrowser::OpenResult o = b.Open(2);
    CHECK(o.file == (dir / "A.vts").string());
    o = b.Open(1);
    CHECK(o.navigated && b.currentDir == (dir / "Sub").string() && b.items.size() == 1);
    o = b.Open(0);
    CHECK(o.navigated && fs::path(b.currentDir) == dir);
    CHECK(b.IndexOf("b.vts") == 3);
    FileBrowser ob("vto");
    ob.currentDir = dir.string();
    ob.ReadDir();
    CHECK(ob.items.size() == 3 && ob.items[2].text == "c.vto");
    fs::remove_all(dir);
}

void TestSwapAndPack()
{
    // samples: swap exchanges the samples and their numbers in the patterns
    auto vtm = NewModule();
    vtm->Patterns[0] = std::make_unique<vt::Pattern>();
    vtm->Patterns[3] = std::make_unique<vt::Pattern>();
    vt::Pattern& p0 = *vtm->Patterns[0];
    p0.Lines[0].Channel[0].Sample = 2;
    p0.Lines[1].Channel[1].Sample = 5;
    p0.Lines[2].Channel[2].Sample = 7;
    p0.Lines[100].Channel[0].Sample = 2;  // past the length too
    vtm->Patterns[3]->Lines[0].Channel[0].Sample = 5;
    vt::Sample::ValidateSample(2, *vtm);
    vtm->Samples[2]->Length = 7;
    SampleEditor se;
    se.SetModule(vtm.get());
    SamOrnRequests r = se.Swap(2, 5);
    CHECK(r.modified && r.redraw);
    CHECK(vtm->Samples[5] && vtm->Samples[5]->Length == 7);
    CHECK(vtm->Samples[2] && vtm->Samples[2]->Length == 1);
    CHECK(p0.Lines[0].Channel[0].Sample == 5);
    CHECK(p0.Lines[1].Channel[1].Sample == 2);
    CHECK(p0.Lines[2].Channel[2].Sample == 7);
    CHECK(p0.Lines[100].Channel[0].Sample == 5);
    CHECK(vtm->Patterns[3]->Lines[0].Channel[0].Sample == 2);
    CHECK(se.CanUndo());
    se.Undo();
    CHECK(vtm->Samples[2]->Length == 7);
    CHECK(p0.Lines[0].Channel[0].Sample == 2);
    CHECK(vtm->Patterns[3]->Lines[0].Channel[0].Sample == 5);
    se.Redo();
    CHECK(vtm->Samples[5]->Length == 7);
    CHECK(p0.Lines[0].Channel[0].Sample == 5);
    se.Undo();
    // nothing for 0 or the same sample
    CHECK(!se.Swap(0, 3).modified);
    CHECK(!se.Swap(4, 4).modified);
    // the copied sample with the shown one
    CHECK(se.copiedSample == -1);
    se.SetSampleIndex(2);
    se.CopyAll();
    CHECK(se.copiedSample == 2);
    se.SetSampleIndex(9);
    se.SwapWithCopied();
    CHECK(se.copiedSample == -1);
    CHECK(vtm->Samples[9]->Length == 7);
    CHECK(p0.Lines[0].Channel[0].Sample == 9);
    se.Undo();

    // pack: 2 and 7 used (5 empty) -> 1 and 2
    vt::Sample::ValidateSample(7, *vtm);
    vtm->Samples[7]->Length = 3;
    r = se.Pack();
    CHECK(r.modified);
    CHECK(vtm->Samples[1]->Length == 7);
    CHECK(vtm->Samples[2]->Length == 3);
    CHECK(vt::VTModule::IsSampleEmpty(*vtm, 7));
    CHECK(p0.Lines[0].Channel[0].Sample == 1);
    CHECK(p0.Lines[2].Channel[2].Sample == 2);
    CHECK(p0.Lines[1].Channel[1].Sample != 1 && p0.Lines[1].Channel[1].Sample != 2);
    se.Undo();  // one step
    CHECK(vtm->Samples[2]->Length == 7);
    CHECK(vtm->Samples[7]->Length == 3);
    CHECK(p0.Lines[0].Channel[0].Sample == 2);
    CHECK(p0.Lines[1].Channel[1].Sample == 5);
    CHECK(p0.Lines[2].Channel[2].Sample == 7);
    se.Redo();
    CHECK(vtm->Samples[1]->Length == 7);
    // packed already: no undo step
    se.Pack();
    se.Undo();
    CHECK(vtm->Samples[2]->Length == 7);

    // ornaments
    auto vo = NewModule();
    vo->Patterns[0] = std::make_unique<vt::Pattern>();
    vt::Pattern& q = *vo->Patterns[0];
    q.Lines[0].Channel[0].Ornament = 3;
    q.Lines[1].Channel[2].Ornament = 6;
    OrnamentEditor oe;
    oe.SetModule(vo.get());
    oe.SetOrnamentIndex(3);
    oe.SetLength(4);
    CHECK(vo->Ornaments[3] && vo->Ornaments[3]->Length == 4);
    oe.Swap(3, 6);
    CHECK(vo->Ornaments[6]->Length == 4);
    CHECK(vo->Ornaments[3]->Length == 1);
    CHECK(q.Lines[0].Channel[0].Ornament == 6);
    CHECK(q.Lines[1].Channel[2].Ornament == 3);
    oe.Undo();
    CHECK(vo->Ornaments[3]->Length == 4);
    CHECK(q.Lines[0].Channel[0].Ornament == 3);
    oe.Pack();
    CHECK(vo->Ornaments[1]->Length == 4);
    CHECK(q.Lines[0].Channel[0].Ornament == 1);
    oe.Undo();
    CHECK(q.Lines[0].Channel[0].Ornament == 3);
    // copied ornament; the grid menu's Cut takes the whole ornament
    oe.SetOrnamentIndex(3);
    oe.CutAll();
    CHECK(oe.copiedOrnament == 3);
    CHECK(vo->Ornaments[3]->Length == 1);
    CHECK(vt::Main::BuffOrnament && vt::Main::BuffOrnament->Length == 4);
    oe.SetOrnamentIndex(5);
    oe.SwapWithCopied();
    CHECK(oe.copiedOrnament == -1);
    CHECK(q.Lines[0].Channel[0].Ornament == 5);
}

} // namespace

int main()
{
    TestNoteKeys();
    TestSampleFields();
    TestSampleInsertDeleteAndClipboard();
    TestSampleMouse();
    TestSampleNotes();
    TestSampleFiles();
    TestUnloop();
    TestOrnament();
    TestPatternPastes();
    TestTestLine();
    TestFileBrowser();
    TestSwapAndPack();
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
