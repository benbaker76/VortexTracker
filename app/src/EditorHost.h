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
#include "editor/StripView.h"
#include "gfx/MsdfText.h"

#include <array>
#include <functional>
#include <string>

class Song;

class EditorHost {
public:
    enum class Tab { Patterns = 0, Samples = 1, Ornaments = 2 };

    EditorHost();

    // A new or loaded song: every editor points at its modules again.
    void SetSong(Song& song);

    // A TurboSound song has a song window a chip, side by side, each with
    // its own tab, views and sample/ornament editors (one pattern editor
    // knows all the chips). Input selects the chip it came from.
    static constexpr int Chips = 3;
    int CurrentChip() const { return chip_; }
    void SetCurrentChip(int chip);
    int ChipCount() const;
    Tab CurrentTab() const { return tabs_[static_cast<size_t>(chip_)]; }
    Tab TabOf(int chip) const { return tabs_[static_cast<size_t>(chip)]; }
    void SetTab(Tab tab);  // the current chip's
    void SetTab(int chip, Tab tab);

    // The GL views, in the order of song.slint's GlView.
    enum class View { Pattern, SampleStrip, SampleTestLine, SampleEditor, OrnamentStrip, OrnamentTestLine, OrnamentEditor, Count };
    // Where each view is (framebuffer pixels; an empty rect: not shown), the
    // editors' line height and framebuffer pixels per logical pixel.
    void SetArea(int chip, View view, const gfx::Rect& rect);
    // The editors' cells (framebuffer pixels) and framebuffer pixels per
    // logical pixel.
    void SetMetrics(float cellW, float cellH, float scale);
    // The pattern view's column separators (framebuffer x; 0..5, C#
    // SeperatorX) and its width, for the channel header row above it.
    float SeparatorX(int chip, int i) const;
    float PatternWidth() const;
    View Focus() const { return focus_; }
    void SetFocus(int chip, View v);
    // The colours of all three editors (the sample/ornament editors take
    // theirs from the pattern editor's roles).
    void SetTheme(const editor::PatternTheme& theme, const editor::SamOrnTheme& samOrn);
    // Options' Visualizations: the pattern bars (all chips).
    void SetBars(const editor::PatternView::BarsOptions& bars);
    // The window theme's colours in the strips (StripView::SetChrome) and the
    // test lines (a text field: `field` behind `fieldText`).
    void SetChrome(uint32_t control, uint32_t gridLine, uint32_t labelText, uint32_t thumb, uint32_t field,
                   uint32_t fieldText);
    uint32_t Ground() const { return patternViews_[0].Theme().ground; }
    void Draw(gfx::MsdfText& text, float seconds);

    void KeyDown(int chip, View view, const editor::KeyEvent& e);
    void KeyUp(int chip, View view, const editor::KeyEvent& e);
    // Coordinates relative to the view's top-left, in framebuffer pixels.
    void Mouse(int chip, View view, const editor::MouseEvent& e);
    // The position list of the shown chip's module (all with undo).
    enum class PositionOp { Insert, Delete, Duplicate, Clone, SetLoop };
    void EditPosition(PositionOp op, int position);
    void SetPositionPattern(int position, int pattern);

    // The file browsers: a click previews a .vts/.vto, a double click loads
    // it into the shown sample/ornament. false and `error` on failure.
    bool PreviewFile(bool ornament, const std::string& path, std::string& error);
    bool LoadFile(bool ornament, const std::string& path, std::string& error);

    // Plugins' writes through the editors, so they can be undone.
    bool ReplaceOrnament(int index, const vt::Ornament& o, bool undoable);
    bool ReplaceSample(int index, const vt::Sample& s, bool undoable);

    // Plugins' previews (VtHost preview_*), on the current chip's module: the
    // sample / ornament goes into the reserved preview slot (32) and plays on
    // the reserved pattern's preview line, as a browser preview does, until
    // PreviewStop.
    void PreviewSample(const vt::Sample& sample, int note);
    void PreviewOrnament(const vt::Ornament& ornament, int note, int sample);
    void PreviewNote(int note, int sample, int ornament);
    void PreviewStop();

    void MidiNoteOn(int note);
    void MidiNoteOff(int note);

    // The player moved (UI thread): the pattern editor follows when asked.
    void FollowPlay(int chip, int position, int pattern, int line, bool follow);
    void StopFollowing() { playLines_.fill(-1); }

    editor::PatternEditor& Patterns() { return patterns_; }
    // the current chip's, or chip's
    editor::SampleEditor& Samples() { return samples_[static_cast<size_t>(chip_)]; }
    editor::OrnamentEditor& Ornaments() { return ornaments_[static_cast<size_t>(chip_)]; }
    editor::SampleEditor& Samples(int chip) { return samples_[static_cast<size_t>(chip)]; }
    editor::OrnamentEditor& Ornaments(int chip) { return ornaments_[static_cast<size_t>(chip)]; }

    // ---- to the host ----
    std::function<void()> onRedraw;                  // draw again
    std::function<void()> onModified;                // the song changed
    std::function<void(int position)> onPosition;    // the shown position changed
    std::function<void()> onPositionsChanged;        // the position list changed
    std::function<void()> onPlayStop;                // Space
    std::function<void(int chip, Tab)> onTabChanged; // an editor switched a window's tab
    std::function<void(const std::string&)> onMessage;
    std::function<void()> onFieldsChanged;           // sample/ornament number, length, loop, octave
    std::function<void(int chip, int channel)> onSoloChannel;  // Caps Lock / Numpad * in the tracks
    std::function<bool()> isPlaying;                 // the module or a pattern plays

    bool Focused() const { return true; }

    // What a command run from outside (a menu) asks for, as if its key did.
    void Handle(const editor::EditorRequests& r) { handle(r); }
    void Handle(const editor::SamOrnRequests& r) { handle(r); }

private:
    void handle(const editor::EditorRequests& r);
    void handle(const editor::SamOrnRequests& r);
    void previewStop();

    Song* song_ = nullptr;
    int chip_ = 0;
    std::array<Tab, Chips> tabs_{};
    View focus_ = View::Pattern;
    std::array<std::array<gfx::Rect, static_cast<size_t>(View::Count)>, Chips> areas_{};
    const gfx::Rect& area(View v) const { return area(chip_, v); }
    const gfx::Rect& area(int chip, View v) const { return areas_[static_cast<size_t>(chip)][static_cast<size_t>(v)]; }
    float scale_ = 1.0f;
    float cellW_ = 0.0f;
    void relayout();
    void usage(int chip, std::array<bool, 32>& samples, std::array<bool, 32>& ornaments) const;
    uint32_t field_ = 0xFFFFFF;      // the test lines: the window theme's field colours
    uint32_t fieldText_ = 0x000000;
    void drawChip(gfx::MsdfText& text, int chip, bool caretOn);
    editor::SamOrnTheme testLineTheme() const;
    std::array<editor::StripView, Chips> sampleStrips_{editor::StripView(editor::StripView::Kind::Samples),
                                                       editor::StripView(editor::StripView::Kind::Samples),
                                                       editor::StripView(editor::StripView::Kind::Samples)};
    std::array<editor::StripView, Chips> ornamentStrips_{editor::StripView(editor::StripView::Kind::Ornaments),
                                                         editor::StripView(editor::StripView::Kind::Ornaments),
                                                         editor::StripView(editor::StripView::Kind::Ornaments)};
    editor::PatternEditor patterns_;
    std::array<editor::SampleEditor, Chips> samples_;
    std::array<editor::OrnamentEditor, Chips> ornaments_;
    std::array<editor::PatternView, Chips> patternViews_;
    std::array<editor::SampleView, Chips> sampleViews_;
    std::array<editor::OrnamentView, Chips> ornamentViews_;
    // the current chip's
    editor::SampleEditor& samplesEd() { return samples_[static_cast<size_t>(chip_)]; }
    editor::OrnamentEditor& ornamentsEd() { return ornaments_[static_cast<size_t>(chip_)]; }
    float cellH_ = 18.0f;
    std::array<int, Chips> playLines_{-1, -1, -1};
    bool previewing_ = false;     // a key holds a line/pattern preview
};
