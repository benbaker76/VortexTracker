#include "EditorHost.h"

#include "Song.h"

#include <vt/AY.h>
#include <vt/VTModule.h>
#include <vt/WaveOutAPI.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace {

// The module or a pattern is playing (a line preview doesn't count).
bool SongPlaying()
{
    return vt::WaveOutAPI::IsPlaying && vt::AY::PlayMode != vt::PlayModes::PlayLine;
}

} // namespace

EditorHost::EditorHost()
{
    patterns_.clipboardSetText = [](const std::string& text) { SDL_SetClipboardText(text.c_str()); };
    patterns_.clipboardGetText = []() -> std::string {
        char* t = SDL_GetClipboardText();
        std::string s = t ? t : "";
        SDL_free(t);
        return s;
    };
    // FamiTracker's binary clipboard format has no portable equivalent:
    // SDL's clipboard data is by MIME type, which FamiTracker (a Windows
    // program) doesn't read. Its text export is offered instead.
    patterns_.clipboardSetBinary = [this](const char*, const std::vector<uint8_t>&) {
        if (onMessage)
            onMessage("FamiTracker's binary clipboard isn't available on this platform.");
    };
    isPlaying = [] { return SongPlaying(); };
}

void EditorHost::SetSong(Song& song)
{
    song_ = &song;
    previewStop();
    patterns_.SetModules(song.Module(0), song.Module(1), song.Module(2));
    samples_.SetModule(song.Module(0));
    ornaments_.SetModule(song.Module(0));
    samples_.SetSampleIndex(1);
    ornaments_.SetOrnamentIndex(1);
    samples_.ClearUndo();
    ornaments_.ClearUndo();
    playLine_ = -1;
    if (onFieldsChanged)
        onFieldsChanged();
}

void EditorHost::SetTab(Tab tab)
{
    if (tab == tab_)
        return;
    previewStop();
    tab_ = tab;
    focus_ = tab_ == Tab::Ornaments ? View::OrnamentEditor : tab_ == Tab::Samples ? View::SampleEditor : View::Pattern;
    // the sample/ornament editors work on the chip shown in the pattern editor
    if (song_) {
        samples_.SetModule(song_->Module(patterns_.Chip()));
        ornaments_.SetModule(song_->Module(patterns_.Chip()));
    }
    if (onTabChanged)
        onTabChanged(tab_);
    if (onRedraw)
        onRedraw();
}

void EditorHost::SetTheme(const editor::PatternTheme& t)
{
    patternView_.SetTheme(t);
    editor::SamOrnTheme so = sampleView_.Theme();
    so.background = t.ground;
    so.selBackground = t.selLineBackground;
    so.text = t.text;
    so.selText = t.selLineText;
    so.lineNum = t.lineNum;
    so.selLineNum = t.selLineNum;
    so.noise = t.noise;
    so.selNoise = t.selNoise;
    so.separators = t.separators;
    so.tone = t.noteParams;
    so.selTone = t.selNoteParams;
    so.highlBackground = t.highlBackground;
    sampleView_.SetTheme(so);
    ornamentView_.SetTheme(so);
    if (onRedraw)
        onRedraw();
}

void EditorHost::SetArea(View view, const gfx::Rect& rect)
{
    areas_[static_cast<size_t>(view)] = rect;
    relayout();
}

void EditorHost::SetMetrics(float cellW, float cellH, float scale)
{
    cellW_ = cellW;
    cellH_ = cellH;
    editor::g_testLineCharAspect = cellH > 0 ? cellW / cellH : 0.6f;
    scale_ = scale;
    relayout();
}

void EditorHost::relayout()
{
    patternView_.SetRect(area(View::Pattern));
    patternView_.SetCellHeight(cellH_);
    patternView_.SetCellWidth(cellW_);
    patterns_.SetVisibleLines(patternView_.VisibleLines());
    sampleView_.SetRect(area(View::SampleEditor));
    sampleView_.SetCellHeight(cellH_);
    sampleView_.SetCellWidth(cellW_);
    samples_.lineCount = std::max(1, sampleView_.VisibleLines());
    ornamentView_.SetRect(area(View::OrnamentEditor));
    ornamentView_.SetCellHeight(cellH_);
    ornamentView_.SetCellWidth(cellW_);
    ornaments_.rows = std::max(1, ornamentView_.VisibleRows());
    sampleStrip_.SetRect(area(View::SampleStrip));
    sampleStrip_.SetScale(scale_);
    ornamentStrip_.SetRect(area(View::OrnamentStrip));
    ornamentStrip_.SetScale(scale_);
}

float EditorHost::SeparatorX(int i) const
{
    // C# Tracks.SeperatorX: between the line numbers, envelope, noise and the
    // three channels, at character columns 2.5, 7.5, 10.5, 24.5, 38.5 and
    // the right end (52, 53 with decimal line numbers)
    static const float cols[6] = {2.5f, 7.5f, 10.5f, 24.5f, 38.5f, 0.0f};
    const int shift = editor::PatternView::PatternCharCount() - 52;
    const float cw = patternView_.CellWidth();
    if (i >= 5)
        return patternView_.PatternLeft() + editor::PatternView::PatternCharCount() * cw;
    return patternView_.PatternLeft() + (cols[i] + (i >= 1 ? shift : 0)) * cw;
}

float EditorHost::PatternWidth() const
{
    // C# Tracks.PatternWidth: the characters and 2 pixels
    return editor::PatternView::PatternCharCount() * patternView_.CellWidth() + 2;
}

void EditorHost::usage(std::array<bool, 32>& samples, std::array<bool, 32>& ornaments) const
{
    // C# RecalcSampOrnUsage: the samples and ornaments the song's lines name
    samples.fill(false);
    ornaments.fill(false);
    const vt::VTM* m = patterns_.Module();
    if (!m)
        return;
    for (int p = 0; p < vt::MaxPatternCount; p++) {
        const vt::Pattern* pat = m->Patterns[static_cast<size_t>(p)].get();
        if (!pat)
            continue;
        for (int l = 0; l < pat->Length; l++)
            for (const vt::ChannelLine& c : pat->Lines[static_cast<size_t>(l)].Channel) {
                if (c.Sample != 0 && c.Sample < 32)
                    samples[c.Sample] = true;
                if (c.Ornament != 0 && c.Ornament < 32)
                    ornaments[c.Ornament] = true;
            }
    }
}

void EditorHost::Draw(gfx::MsdfText& text, float seconds)
{
    const bool caretOn = std::fmod(seconds, 1.0f) < 0.5f;
    auto has = [&](View v) { return area(v).w > 0 && area(v).h > 0; };
    std::array<bool, 32> usedS{}, usedO{};
    switch (tab_) {
    case Tab::Patterns:
        if (has(View::Pattern))
            patternView_.Draw(text, patterns_, -1, playLine_, caretOn);
        break;
    case Tab::Samples:
        usage(usedS, usedO);
        if (has(View::SampleStrip))
            sampleStrip_.Draw(text, samples_.Module(), samples_.SampleIndex(), usedS);
        if (has(View::SampleTestLine)) {
            text.FillRect(area(View::SampleTestLine), gfx::Color::Rgb(0xFFFFFF));
            editor::DrawTestLine(text, area(View::SampleTestLine), area(View::SampleTestLine).h, samples_.testLine,
                                 focus_ == View::SampleTestLine && caretOn, testLineTheme());
        }
        if (has(View::SampleEditor)) {
            text.FillRect(area(View::SampleEditor), gfx::Color::Rgb(sampleView_.Theme().background));
            sampleView_.Draw(text, samples_, focus_ == View::SampleEditor && caretOn);
        }
        break;
    case Tab::Ornaments:
        usage(usedS, usedO);
        if (has(View::OrnamentStrip))
            ornamentStrip_.Draw(text, ornaments_.Module(), ornaments_.OrnamentIndex(), usedO);
        if (has(View::OrnamentTestLine)) {
            text.FillRect(area(View::OrnamentTestLine), gfx::Color::Rgb(0xFFFFFF));
            editor::DrawTestLine(text, area(View::OrnamentTestLine), area(View::OrnamentTestLine).h,
                                 ornaments_.testLine, focus_ == View::OrnamentTestLine && caretOn, testLineTheme());
        }
        if (has(View::OrnamentEditor)) {
            text.FillRect(area(View::OrnamentEditor), gfx::Color::Rgb(ornamentView_.Theme().background));
            ornamentView_.Draw(text, ornaments_, focus_ == View::OrnamentEditor && caretOn);
        }
        break;
    default:
        break;
    }
}

editor::SamOrnTheme EditorHost::testLineTheme() const
{
    // the test line is black on white in the original, whatever the theme
    editor::SamOrnTheme t = sampleView_.Theme();
    t.background = 0xFFFFFF;
    t.text = t.selText = t.lineNum = t.selLineNum = 0x000000;
    t.tone = t.selTone = t.noise = t.selNoise = 0x000000;
    t.separators = 0x000000;
    t.cursor = 0x000000;
    return t;
}

// Keys arrive from the view Slint has focused; the editor and its test line
// hand the keys to each other (the ` key, Ctrl+Enter), which only this side
// knows about.
static EditorHost::View KeyTarget(EditorHost::View v, EditorHost::View focus)
{
    using V = EditorHost::View;
    auto pair = [](V a, V b, V x) { return x == a || x == b; };
    if (pair(V::SampleEditor, V::SampleTestLine, v) && pair(V::SampleEditor, V::SampleTestLine, focus))
        return focus;
    if (pair(V::OrnamentEditor, V::OrnamentTestLine, v) && pair(V::OrnamentEditor, V::OrnamentTestLine, focus))
        return focus;
    return v;
}

void EditorHost::KeyDown(View v, const editor::KeyEvent& e)
{
    v = KeyTarget(v, focus_);
    focus_ = v;
    switch (v) {
    case View::Pattern: handle(patterns_.OnKeyDown(e)); break;
    case View::SampleTestLine: handle(samples_.TestLineKeyDown(e)); break;
    case View::SampleEditor: handle(samples_.KeyDown(e)); break;
    case View::OrnamentTestLine: handle(ornaments_.TestLineKeyDown(e)); break;
    case View::OrnamentEditor: handle(ornaments_.KeyDown(e)); break;
    case View::SampleStrip:
    case View::OrnamentStrip: {
        // the arrows step through the strip
        const bool samples = v == View::SampleStrip;
        const int cur = samples ? samples_.SampleIndex() : ornaments_.OrnamentIndex();
        const int step = e.key == editor::Key::Left ? -1 : e.key == editor::Key::Right ? 1 : 0;
        if (step) {
            const int next = std::clamp(cur + step, 1, samples ? 31 : 15);
            handle(samples ? samples_.SetSampleIndex(next) : ornaments_.SetOrnamentIndex(next));
            if (onFieldsChanged)
                onFieldsChanged();
        }
        break;
    }
    default: break;
    }
}

void EditorHost::KeyUp(View v, const editor::KeyEvent& e)
{
    v = KeyTarget(v, focus_);
    switch (v) {
    case View::Pattern: handle(patterns_.OnKeyUp(e)); break;
    case View::SampleTestLine: handle(samples_.TestLineKeyUp(e)); break;
    case View::SampleEditor: handle(samples_.KeyUp(e)); break;
    case View::OrnamentTestLine: handle(ornaments_.TestLineKeyUp(e)); break;
    case View::OrnamentEditor: handle(ornaments_.KeyUp(e)); break;
    default: break;
    }
}

void EditorHost::Mouse(View v, const editor::MouseEvent& e)
{
    if (e.type == editor::MouseEvent::Type::Press)
        focus_ = v;
    switch (v) {
    case View::Pattern: {
        int col = 0, row = 0;
        patternView_.HitTest(e.x, e.y, col, row);
        handle(patterns_.OnMouse(e, col, row));
        break;
    }
    case View::SampleTestLine:
    case View::OrnamentTestLine:
        if (e.type == editor::MouseEvent::Type::Press) {
            const int col = editor::TestLineHitColumn(e, area(v).h);
            handle(v == View::SampleTestLine ? samples_.TestLineClick(col, e.mods)
                                             : ornaments_.TestLineClick(col, e.mods));
        }
        break;
    case View::SampleEditor: handle(samples_.Mouse(sampleView_.HitTest(e))); break;
    case View::OrnamentEditor: handle(ornaments_.Mouse(ornamentView_.HitTest(e))); break;
    case View::SampleStrip:
    case View::OrnamentStrip: {
        editor::StripView& strip = v == View::SampleStrip ? sampleStrip_ : ornamentStrip_;
        if (e.type == editor::MouseEvent::Type::Wheel) {
            strip.Scroll(-e.wheelDelta);
        } else if (e.type == editor::MouseEvent::Type::Press && e.button == editor::MouseButton::Left) {
            if (strip.OnScrollbar(e.y)) {
                strip.ScrollTo(e.x);
            } else if (const int i = strip.HitTest(e.x)) {
                if (v == View::SampleStrip)
                    handle(samples_.SetSampleIndex(i));
                else if (i <= 15)
                    handle(ornaments_.SetOrnamentIndex(i));
                if (onFieldsChanged)
                    onFieldsChanged();
            }
        }
        if (onRedraw)
            onRedraw();
        break;
    }
    default: break;
    }
}

void EditorHost::EditPosition(PositionOp op, int position)
{
    vt::VTM* m = patterns_.Module();
    if (!m)
        return;
    vt::Position& p = m->Positions;
    position = std::clamp(position, 0, std::max(0, p.Length - 1));
    auto insertAt = [&](int at, int pattern) {
        if (p.Length >= vt::MaxPositionCount)
            return false;
        for (int i = p.Length; i > at; i--) {
            p.Value[static_cast<size_t>(i)] = p.Value[static_cast<size_t>(i - 1)];
            p.Colors[static_cast<size_t>(i)] = p.Colors[static_cast<size_t>(i - 1)];
        }
        p.Value[static_cast<size_t>(at)] = pattern;
        p.Colors[static_cast<size_t>(at)] = 0;
        p.Length++;
        if (p.Loop >= at && p.Length > 1 && at <= p.Loop)
            p.Loop = std::min(p.Loop + 1, p.Length - 1);
        return true;
    };
    const int current = p.Length ? p.Value[static_cast<size_t>(position)] : 0;
    bool changed = false;
    if (op == PositionOp::Clone) {
        // a new pattern, a copy of this one, after it
        int fresh = -1;
        for (int i = 0; i < vt::MaxPatternCount && fresh < 0; i++) {
            bool used = m->Patterns[static_cast<size_t>(i)] != nullptr;
            for (int j = 0; j < p.Length && !used; j++)
                used = p.Value[static_cast<size_t>(j)] == i;
            if (!used)
                fresh = i;
        }
        if (fresh < 0 || p.Length >= vt::MaxPositionCount) {
            if (onMessage)
                onMessage("No free pattern number to clone into.");
            return;
        }
        patterns_.SaveTrackUndo();
        const vt::Pattern* src = m->Patterns[static_cast<size_t>(current)].get();
        m->Patterns[static_cast<size_t>(fresh)] = src ? std::make_unique<vt::Pattern>(*src)
                                                       : std::make_unique<vt::Pattern>();
        changed = insertAt(position + 1, fresh);
        patterns_.SaveTrackRedo();
    } else {
        patterns_.SavePositionsUndo();
        switch (op) {
        case PositionOp::Insert:
            changed = insertAt(p.Length ? position : 0, current);
            break;
        case PositionOp::Duplicate:
            changed = insertAt(p.Length ? position + 1 : 0, current);
            break;
        case PositionOp::Delete:
            if (p.Length > 1) {
                for (int i = position; i < p.Length - 1; i++) {
                    p.Value[static_cast<size_t>(i)] = p.Value[static_cast<size_t>(i + 1)];
                    p.Colors[static_cast<size_t>(i)] = p.Colors[static_cast<size_t>(i + 1)];
                }
                p.Length--;
                if (p.Loop > position || p.Loop >= p.Length)
                    p.Loop = std::max(0, p.Loop - 1);
                changed = true;
            }
            break;
        case PositionOp::SetLoop:
            p.Loop = position;
            changed = true;
            break;
        default:
            break;
        }
        patterns_.SavePositionsRedo();
    }
    if (!changed)
        return;
    if (!m->Patterns[static_cast<size_t>(current)])
        m->Patterns[static_cast<size_t>(current)] = std::make_unique<vt::Pattern>();
    handle(patterns_.SelectPosition(std::min(position + (op == PositionOp::Clone || op == PositionOp::Duplicate), p.Length - 1)));
    if (onPositionsChanged)
        onPositionsChanged();
    if (onModified)
        onModified();
}

void EditorHost::SetPositionPattern(int position, int pattern)
{
    vt::VTM* m = patterns_.Module();
    if (!m || position < 0 || position >= m->Positions.Length || pattern < 0 || pattern > vt::MaxPatternIndex)
        return;
    patterns_.SavePositionsUndo();
    m->Positions.Value[static_cast<size_t>(position)] = pattern;
    if (!m->Patterns[static_cast<size_t>(pattern)])
        m->Patterns[static_cast<size_t>(pattern)] = std::make_unique<vt::Pattern>();
    patterns_.SavePositionsRedo();
    handle(patterns_.SelectPosition(position));
    if (onPositionsChanged)
        onPositionsChanged();
    if (onModified)
        onModified();
}

bool EditorHost::ReplaceOrnament(int index, const vt::Ornament& o, bool undoable)
{
    if (!ornaments_.Module())
        return false;
    auto lock = vt::WaveOutAPI::LockAudio();
    handle(ornaments_.Replace(index, o, undoable));
    return true;
}

bool EditorHost::ReplaceSample(int index, const vt::Sample& s, bool undoable)
{
    if (!samples_.Module())
        return false;
    auto lock = vt::WaveOutAPI::LockAudio();
    handle(samples_.Replace(index, s, undoable));
    return true;
}

void EditorHost::MidiNoteOn(int note)
{
    switch (tab_) {
    case Tab::Patterns: handle(patterns_.MidiNoteOn(note)); break;
    case Tab::Samples: handle(samples_.MidiNoteOn(note)); break;
    case Tab::Ornaments: handle(ornaments_.MidiNoteOn(note)); break;
    }
}

void EditorHost::MidiNoteOff(int note)
{
    switch (tab_) {
    case Tab::Patterns: handle(patterns_.MidiNoteOff(note)); break;
    case Tab::Samples: handle(samples_.MidiNoteOff(note)); break;
    case Tab::Ornaments: handle(ornaments_.MidiNoteOff(note)); break;
    }
}

bool EditorHost::PreviewFile(bool ornament, const std::string& path, std::string& error)
{
    error.clear();
    const editor::SamOrnRequests r = ornament ? ornaments_.PreviewFile(path, error) : samples_.PreviewFile(path, error);
    if (!error.empty())
        return false;
    handle(r);
    return true;
}

bool EditorHost::LoadFile(bool ornament, const std::string& path, std::string& error)
{
    editor::SamOrnRequests r;
    auto lock = vt::WaveOutAPI::LockAudio();
    const bool ok = ornament ? ornaments_.LoadFile(path, error, &r) : samples_.LoadFile(path, error, &r);
    if (ok)
        handle(r);
    return ok;
}

void EditorHost::FollowPlay(int position, int pattern, int line, bool follow)
{
    playLine_ = line;
    if (follow)
        handle(patterns_.FollowPlay(patterns_.Chip(), position, pattern, line));
}

void EditorHost::previewStop()
{
    if (!previewing_)
        return;
    previewing_ = false;
    vt::VTModule::UnlimitedDelay = false;
    if (vt::WaveOutAPI::IsPlaying)
        vt::WaveOutAPI::StopPlaying();
}

void EditorHost::handle(const editor::EditorRequests& r)
{
    if (r.stopPreview)
        previewStop();
    if ((r.previewLine || r.playPatternFromLine) && song_ && !SongPlaying()) {
        vt::WaveOutAPI::StopPlaying();
        vt::VTModule::UnlimitedDelay = r.loopLine || (r.previewLine && song_->ChipCount() > 1);
        if (r.previewLine && song_->ChipCount() == 1) {
            vt::WaveOutAPI::EnqueuePlayLine(song_->Module(r.previewChip), r.previewPattern, r.previewLineIndex);
        } else {
            // TurboSound, or the pattern from the cursor line: all chips
            vt::WaveOutAPI::EnqueuePlayPatternLine(song_->Module(0), song_->Module(1), song_->Module(2),
                                                   song_->ChipCount(), false, r.previewPattern,
                                                   r.previewLineIndex);
        }
        previewing_ = true;
    }
    if (r.playStop && onPlayStop)
        onPlayStop();
    if (r.openSample > 0) {
        SetTab(Tab::Samples);
        handle(samples_.SetSampleIndex(r.openSample));
        focus_ = tab_ == Tab::Ornaments ? View::OrnamentTestLine : View::SampleTestLine;
    } else if (r.openOrnament >= 0) {
        SetTab(Tab::Ornaments);
        handle(ornaments_.SetOrnamentIndex(r.openOrnament));
        focus_ = tab_ == Tab::Ornaments ? View::OrnamentTestLine : View::SampleTestLine;
    }
    if (!r.message.empty() && onMessage)
        onMessage(r.message);
    if (r.modified && onModified)
        onModified();
    if ((r.positionChanged || r.chipChanged) && onPosition)
        onPosition(patterns_.PositionIndex());
    if (r.positionsModified && onPositionsChanged)
        onPositionsChanged();
    if ((r.redraw || r.handled) && onRedraw)
        onRedraw();
}

void EditorHost::handle(const editor::SamOrnRequests& r)
{
    if (r.stopTestLine && vt::AY::PlayMode == vt::PlayModes::PlayLine && vt::WaveOutAPI::IsPlaying) {
        vt::WaveOutAPI::StopPlaying();
        previewing_ = false;
    }
    if (r.playTestLine >= 0 && song_ && !SongPlaying()) {
        vt::VTM* vtm = tab_ == Tab::Ornaments ? ornaments_.Module() : samples_.Module();
        if (vtm) {
            vt::WaveOutAPI::StopPlaying();
            vt::WaveOutAPI::EnqueuePlayLine(vtm, -1, r.playTestLine);
            previewing_ = true;
        }
    }
    if (r.focusTestLine)
        focus_ = tab_ == Tab::Ornaments ? View::OrnamentTestLine : View::SampleTestLine;
    if (r.focusEditor)
        focus_ = tab_ == Tab::Ornaments ? View::OrnamentEditor : tab_ == Tab::Samples ? View::SampleEditor : View::Pattern;
    if (r.openSample > 0) {
        SetTab(Tab::Samples);
        samples_.SetSampleIndex(r.openSample);
        focus_ = tab_ == Tab::Ornaments ? View::OrnamentTestLine : View::SampleTestLine;
    } else if (r.openOrnament >= 0) {
        SetTab(Tab::Ornaments);
        ornaments_.SetOrnamentIndex(r.openOrnament);
        focus_ = tab_ == Tab::Ornaments ? View::OrnamentTestLine : View::SampleTestLine;
    }
    if (!r.message.empty() && onMessage)
        onMessage(r.message);
    if (r.modified && onModified)
        onModified();
    if ((r.lengthLoopChanged || r.indexChanged || r.octaveChanged || r.openSample > 0 || r.openOrnament >= 0) &&
        onFieldsChanged)
        onFieldsChanged();
    if (onRedraw)
        onRedraw();
}
