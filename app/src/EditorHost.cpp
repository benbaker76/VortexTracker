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
    testLineFocus_ = false;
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

void EditorHost::Layout(const gfx::Rect& rect, float cellH)
{
    rect_ = rect;
    cellH_ = cellH;
    patternView_.SetRect(rect);
    patternView_.SetCellHeight(cellH);
    patterns_.SetVisibleLines(patternView_.VisibleLines());

    // samples / ornaments: the test line on top, the editor under it
    const float pad = std::round(cellH * 0.5f);
    testLineRect_ = {rect.x + pad, rect.y + pad, rect.w - 2 * pad, cellH};
    const gfx::Rect below{rect.x + pad, rect.y + pad + cellH * 2, rect.w - 2 * pad, rect.h - pad * 2 - cellH * 2};
    sampleView_.SetRect(below);
    sampleView_.SetCellHeight(cellH);
    samples_.lineCount = std::max(1, sampleView_.VisibleLines());
    ornamentView_.SetRect(below);
    ornamentView_.SetCellHeight(cellH);
    ornaments_.rows = std::max(1, ornamentView_.VisibleRows());
}

void EditorHost::Draw(gfx::MsdfText& text, float seconds)
{
    const bool caretOn = std::fmod(seconds, 1.0f) < 0.5f;
    switch (tab_) {
    case Tab::Patterns:
        patternView_.Draw(text, patterns_, -1, playLine_, caretOn);
        break;
    case Tab::Samples:
        text.FillRect(rect_, gfx::Color::Rgb(sampleView_.Theme().background));
        editor::DrawTestLine(text, testLineRect_, cellH_, samples_.testLine, testLineFocus_ && caretOn,
                             sampleView_.Theme());
        sampleView_.Draw(text, samples_, !testLineFocus_ && caretOn);
        break;
    case Tab::Ornaments:
        text.FillRect(rect_, gfx::Color::Rgb(ornamentView_.Theme().background));
        editor::DrawTestLine(text, testLineRect_, cellH_, ornaments_.testLine, testLineFocus_ && caretOn,
                             ornamentView_.Theme());
        ornamentView_.Draw(text, ornaments_, !testLineFocus_ && caretOn);
        break;
    }
}

void EditorHost::KeyDown(const editor::KeyEvent& e)
{
    switch (tab_) {
    case Tab::Patterns:
        handle(patterns_.OnKeyDown(e));
        break;
    case Tab::Samples:
        handle(testLineFocus_ ? samples_.TestLineKeyDown(e) : samples_.KeyDown(e));
        break;
    case Tab::Ornaments:
        handle(testLineFocus_ ? ornaments_.TestLineKeyDown(e) : ornaments_.KeyDown(e));
        break;
    }
}

void EditorHost::KeyUp(const editor::KeyEvent& e)
{
    switch (tab_) {
    case Tab::Patterns:
        handle(patterns_.OnKeyUp(e));
        break;
    case Tab::Samples:
        handle(testLineFocus_ ? samples_.TestLineKeyUp(e) : samples_.KeyUp(e));
        break;
    case Tab::Ornaments:
        handle(testLineFocus_ ? ornaments_.TestLineKeyUp(e) : ornaments_.KeyUp(e));
        break;
    }
}

void EditorHost::Mouse(const editor::MouseEvent& e)
{
    if (tab_ == Tab::Patterns) {
        int col = 0, row = 0;
        patternView_.HitTest(e.x, e.y, col, row);
        handle(patterns_.OnMouse(e, col, row));
        return;
    }
    // relative to the test line / the editor view
    editor::MouseEvent local = e;
    local.x = e.x + rect_.x - testLineRect_.x;
    local.y = e.y + rect_.y - testLineRect_.y;
    const bool onTestLine = local.y >= 0 && local.y < cellH_ && local.x >= 0;
    if (onTestLine && e.type == editor::MouseEvent::Type::Press) {
        testLineFocus_ = true;
        const int col = editor::TestLineHitColumn(local, cellH_);
        handle(tab_ == Tab::Samples ? samples_.TestLineClick(col, e.mods) : ornaments_.TestLineClick(col, e.mods));
        return;
    }
    const gfx::Rect& view = tab_ == Tab::Samples ? sampleView_.GetRect() : ornamentView_.GetRect();
    local.x = e.x + rect_.x - view.x;
    local.y = e.y + rect_.y - view.y;
    if (e.type == editor::MouseEvent::Type::Press)
        testLineFocus_ = false;
    if (tab_ == Tab::Samples)
        handle(samples_.Mouse(sampleView_.HitTest(local)));
    else
        handle(ornaments_.Mouse(ornamentView_.HitTest(local)));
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
        testLineFocus_ = true;
    } else if (r.openOrnament >= 0) {
        SetTab(Tab::Ornaments);
        handle(ornaments_.SetOrnamentIndex(r.openOrnament));
        testLineFocus_ = true;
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
        testLineFocus_ = true;
    if (r.focusEditor)
        testLineFocus_ = false;
    if (r.openSample > 0) {
        SetTab(Tab::Samples);
        samples_.SetSampleIndex(r.openSample);
        testLineFocus_ = true;
    } else if (r.openOrnament >= 0) {
        SetTab(Tab::Ornaments);
        ornaments_.SetOrnamentIndex(r.openOrnament);
        testLineFocus_ = true;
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
