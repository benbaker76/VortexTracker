// The editors in the GL area of the window: the pattern editor, the sample
// editor and the ornament editor (one shown at a time, by tab), with their
// views and test lines. Input comes in as editor::KeyEvent / MouseEvent;
// what the editors ask for (previews, clipboard, switching tabs, messages)
// is done here or handed to the host through the callbacks.
#pragma once

#include "editor/Input.h"
#include "editor/OrnamentEditor.h"
#include "editor/OrnamentView.h"
#include "editor/PatternEditor.h"
#include "editor/PatternView.h"
#include "editor/SampleEditor.h"
#include "editor/SampleView.h"
#include "gfx/MsdfText.h"

#include <functional>
#include <string>

class Song;

class EditorHost {
public:
    enum class Tab { Patterns = 0, Samples = 1, Ornaments = 2 };

    EditorHost();

    // A new or loaded song: every editor points at its modules again.
    void SetSong(Song& song);

    Tab CurrentTab() const { return tab_; }
    void SetTab(Tab tab);

    // The area the editors draw in (framebuffer pixels) and the line height.
    void Layout(const gfx::Rect& rect, float cellH);
    // The colours of all three editors (the sample/ornament editors take
    // theirs from the pattern editor's roles).
    void SetTheme(const editor::PatternTheme& theme);
    uint32_t Ground() const { return patternView_.Theme().ground; }
    void Draw(gfx::MsdfText& text, float seconds);

    void KeyDown(const editor::KeyEvent& e);
    void KeyUp(const editor::KeyEvent& e);
    // Coordinates relative to the area's top-left, in framebuffer pixels.
    void Mouse(const editor::MouseEvent& e);
    // The position list of the shown chip's module (all with undo).
    enum class PositionOp { Insert, Delete, Duplicate, Clone, SetLoop };
    void EditPosition(PositionOp op, int position);
    void SetPositionPattern(int position, int pattern);

    // Plugins' writes through the editors, so they can be undone.
    bool ReplaceOrnament(int index, const vt::Ornament& o, bool undoable);
    bool ReplaceSample(int index, const vt::Sample& s, bool undoable);

    void MidiNoteOn(int note);
    void MidiNoteOff(int note);

    // The player moved (UI thread): the pattern editor follows when asked.
    void FollowPlay(int position, int pattern, int line, bool follow);
    void StopFollowing() { playLine_ = -1; }

    editor::PatternEditor& Patterns() { return patterns_; }
    editor::SampleEditor& Samples() { return samples_; }
    editor::OrnamentEditor& Ornaments() { return ornaments_; }

    // ---- to the host ----
    std::function<void()> onRedraw;                  // draw again
    std::function<void()> onModified;                // the song changed
    std::function<void(int position)> onPosition;    // the shown position changed
    std::function<void()> onPositionsChanged;        // the position list changed
    std::function<void()> onPlayStop;                // Space
    std::function<void(Tab)> onTabChanged;           // an editor switched tabs
    std::function<void(const std::string&)> onMessage;
    std::function<void()> onFieldsChanged;           // sample/ornament number, length, loop, octave
    std::function<bool()> isPlaying;                 // the module or a pattern plays

    bool Focused() const { return true; }

private:
    void handle(const editor::EditorRequests& r);
    void handle(const editor::SamOrnRequests& r);
    void previewStop();

    Song* song_ = nullptr;
    Tab tab_ = Tab::Patterns;
    bool testLineFocus_ = false;  // samples/ornaments: keys go to the test line
    editor::PatternEditor patterns_;
    editor::SampleEditor samples_;
    editor::OrnamentEditor ornaments_;
    editor::PatternView patternView_;
    editor::SampleView sampleView_;
    editor::OrnamentView ornamentView_;
    gfx::Rect rect_;
    gfx::Rect testLineRect_;
    float cellH_ = 18.0f;
    int playLine_ = -1;
    bool previewing_ = false;     // a key holds a line/pattern preview
};
