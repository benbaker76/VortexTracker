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
    for (int c = 0; c < Chips; c++) {
        samples_[static_cast<size_t>(c)].SetModule(song.Module(c));
        ornaments_[static_cast<size_t>(c)].SetModule(song.Module(c));
        if (song.Module(c)) {
            samples_[static_cast<size_t>(c)].SetSampleIndex(1);
            ornaments_[static_cast<size_t>(c)].SetOrnamentIndex(1);
        }
        samples_[static_cast<size_t>(c)].ClearUndo();
        ornaments_[static_cast<size_t>(c)].ClearUndo();
        tabs_[static_cast<size_t>(c)] = Tab::Patterns;
    }
    chip_ = 0;
    focus_ = View::Pattern;
    playLines_.fill(-1);
    if (onFieldsChanged)
        onFieldsChanged();
}

int EditorHost::ChipCount() const { return song_ ? std::max(1, song_->ChipCount()) : 1; }

void EditorHost::SetCurrentChip(int chip)
{
    chip = std::clamp(chip, 0, ChipCount() - 1);
    if (chip == chip_)
        return;
    chip_ = chip;
    if (patterns_.Chip() != chip && chip < patterns_.ChipCount())
        handle(patterns_.SetChip(chip));
}

void EditorHost::SetFocus(int chip, View v)
{
    SetCurrentChip(chip);
    focus_ = v;
}

void EditorHost::SetTab(Tab tab) { SetTab(chip_, tab); }

void EditorHost::SetTab(int chip, Tab tab)
{
    SetCurrentChip(chip);
    if (tab == tabs_[static_cast<size_t>(chip_)])
        return;
    previewStop();
    tabs_[static_cast<size_t>(chip_)] = tab;
    focus_ = tab == Tab::Ornaments ? View::OrnamentEditor : tab == Tab::Samples ? View::SampleEditor : View::Pattern;
    if (onTabChanged)
        onTabChanged(chip_, tab);
    if (onRedraw)
        onRedraw();
}

void EditorHost::SetTheme(const editor::PatternTheme& t, const editor::SamOrnTheme& so)
{
    for (int c = 0; c < Chips; c++) {
        patternViews_[static_cast<size_t>(c)].SetTheme(t);
        sampleViews_[static_cast<size_t>(c)].SetTheme(so);
        ornamentViews_[static_cast<size_t>(c)].SetTheme(so);
    }
    if (onRedraw)
        onRedraw();
}

void EditorHost::SetBars(const editor::PatternView::BarsOptions& bars)
{
    for (auto& v : patternViews_)
        v.SetBars(bars);
    if (onRedraw)
        onRedraw();
}

void EditorHost::SetChrome(uint32_t control, uint32_t gridLine, uint32_t labelText, uint32_t thumb, uint32_t field,
                           uint32_t fieldText)
{
    field_ = field;
    fieldText_ = fieldText;
    for (int c = 0; c < Chips; c++) {
        sampleStrips_[static_cast<size_t>(c)].SetChrome(control, gridLine, labelText, thumb);
        ornamentStrips_[static_cast<size_t>(c)].SetChrome(control, gridLine, labelText, thumb);
    }
    if (onRedraw)
        onRedraw();
}

void EditorHost::SetArea(int chip, View view, const gfx::Rect& rect)
{
    areas_[static_cast<size_t>(chip)][static_cast<size_t>(view)] = rect;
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
    for (int c = 0; c < Chips; c++) {
        const size_t i = static_cast<size_t>(c);
        patternViews_[i].SetRect(area(c, View::Pattern));
        patternViews_[i].SetCellHeight(cellH_);
        patternViews_[i].SetCellWidth(cellW_);
        sampleViews_[i].SetRect(area(c, View::SampleEditor));
        sampleViews_[i].SetCellHeight(cellH_);
        sampleViews_[i].SetCellWidth(cellW_);
        samples_[i].lineCount = std::max(1, sampleViews_[i].VisibleLines());
        ornamentViews_[i].SetRect(area(c, View::OrnamentEditor));
        ornamentViews_[i].SetCellHeight(cellH_);
        ornamentViews_[i].SetCellWidth(cellW_);
        ornaments_[i].rows = std::max(1, ornamentViews_[i].VisibleRows());
        sampleStrips_[i].SetRect(area(c, View::SampleStrip));
        sampleStrips_[i].SetScale(scale_);
        ornamentStrips_[i].SetRect(area(c, View::OrnamentStrip));
        ornamentStrips_[i].SetScale(scale_);
    }
    // one visible-line count for the pattern editor (the windows are the same height)
    int lines = 0;
    for (int c = 0; c < Chips; c++)
        if (area(c, View::Pattern).h > 0)
            lines = std::max(lines, patternViews_[static_cast<size_t>(c)].VisibleLines());
    if (lines > 0)
        patterns_.SetVisibleLines(lines);
}

float EditorHost::SeparatorX(int chip, int i) const
{
    // C# Tracks.SeperatorX: between the line numbers, envelope, noise and the
    // three channels, at character columns 2.5, 7.5, 10.5, 24.5, 38.5 and
    // the right end (52, 53 with decimal line numbers)
    static const float cols[6] = {2.5f, 7.5f, 10.5f, 24.5f, 38.5f, 0.0f};
    const editor::PatternView& v = patternViews_[static_cast<size_t>(chip)];
    const int shift = editor::PatternView::PatternCharCount() - 52;
    const float cw = v.CellWidth();
    if (i >= 5)
        return v.PatternLeft() + editor::PatternView::PatternCharCount() * cw;
    return v.PatternLeft() + (cols[i] + (i >= 1 ? shift : 0)) * cw;
}

float EditorHost::PatternWidth() const
{
    // C# Tracks.PatternWidth: the characters and 2 pixels
    return editor::PatternView::PatternCharCount() * patternViews_[0].CellWidth() + 2;
}

void EditorHost::usage(int chip, std::array<bool, 32>& samples, std::array<bool, 32>& ornaments) const
{
    // C# RecalcSampOrnUsage: the samples and ornaments the song's lines name
    samples.fill(false);
    ornaments.fill(false);
    const vt::VTM* m = patterns_.Module(chip);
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
    for (int c = 0; c < ChipCount(); c++)
        drawChip(text, c, caretOn);
}

void EditorHost::drawChip(gfx::MsdfText& text, int c, bool caretOn)
{
    const size_t i = static_cast<size_t>(c);
    auto has = [&](View v) { return area(c, v).w > 0 && area(c, v).h > 0; };
    const bool current = c == chip_;
    std::array<bool, 32> usedS{}, usedO{};
    switch (tabs_[i]) {
    case Tab::Patterns:
        if (has(View::Pattern) && c < patterns_.ChipCount()) {
            patternViews_[i].Draw(text, patterns_, c, playLines_[i], caretOn && current);
            // C# Tracks.DrawBars: while the song (or a pattern) plays
            if (SongPlaying() && vt::AY::SoundChip[i]) {
                const vt::SoundChip& sc = *vt::AY::SoundChip[i];
                patternViews_[i].DrawBars(text, patterns_, sc.SpecLevels.data(), static_cast<int>(sc.SpecLevels.size()),
                                          sc.VULevel.data());
            }
        }
        break;
    case Tab::Samples:
        usage(c, usedS, usedO);
        if (has(View::SampleStrip))
            sampleStrips_[i].Draw(text, samples_[i].Module(), samples_[i].SampleIndex(), usedS);
        if (has(View::SampleTestLine)) {
            text.FillRect(area(c, View::SampleTestLine), gfx::Color::Rgb(field_));
            editor::DrawTestLine(text, area(c, View::SampleTestLine), area(c, View::SampleTestLine).h,
                                 samples_[i].testLine, current && focus_ == View::SampleTestLine && caretOn,
                                 testLineTheme());
        }
        if (has(View::SampleEditor)) {
            text.FillRect(area(c, View::SampleEditor), gfx::Color::Rgb(sampleViews_[i].Theme().background));
            sampleViews_[i].Draw(text, samples_[i], current && focus_ == View::SampleEditor && caretOn);
        }
        break;
    case Tab::Ornaments:
        usage(c, usedS, usedO);
        if (has(View::OrnamentStrip))
            ornamentStrips_[i].Draw(text, ornaments_[i].Module(), ornaments_[i].OrnamentIndex(), usedO);
        if (has(View::OrnamentTestLine)) {
            text.FillRect(area(c, View::OrnamentTestLine), gfx::Color::Rgb(field_));
            editor::DrawTestLine(text, area(c, View::OrnamentTestLine), area(c, View::OrnamentTestLine).h,
                                 ornaments_[i].testLine, current && focus_ == View::OrnamentTestLine && caretOn,
                                 testLineTheme());
        }
        if (has(View::OrnamentEditor)) {
            text.FillRect(area(c, View::OrnamentEditor), gfx::Color::Rgb(ornamentViews_[i].Theme().background));
            ornamentViews_[i].Draw(text, ornaments_[i], current && focus_ == View::OrnamentEditor && caretOn);
        }
        break;
    default:
        break;
    }
}

editor::SamOrnTheme EditorHost::testLineTheme() const
{
    // the test line is a text field: black on white in the original whatever
    // the colour theme, the window theme's field colours here (the same in Light)
    editor::SamOrnTheme t = sampleViews_[0].Theme();
    t.background = field_;
    t.text = t.selText = t.lineNum = t.selLineNum = fieldText_;
    t.tone = t.selTone = t.noise = t.selNoise = fieldText_;
    t.separators = fieldText_;
    t.cursor = fieldText_;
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

void EditorHost::KeyDown(int chip, View v, const editor::KeyEvent& e)
{
    SetCurrentChip(chip);
    v = KeyTarget(v, focus_);
    focus_ = v;
    editor::SampleEditor& se = samplesEd();
    editor::OrnamentEditor& oe = ornamentsEd();
    switch (v) {
    case View::Pattern: handle(patterns_.OnKeyDown(e)); break;
    case View::SampleTestLine: handle(se.TestLineKeyDown(e)); break;
    case View::SampleEditor: handle(se.KeyDown(e)); break;
    case View::OrnamentTestLine: handle(oe.TestLineKeyDown(e)); break;
    case View::OrnamentEditor: handle(oe.KeyDown(e)); break;
    case View::SampleStrip:
    case View::OrnamentStrip: {
        // the arrows step through the strip
        const bool samples = v == View::SampleStrip;
        const int cur = samples ? se.SampleIndex() : oe.OrnamentIndex();
        const int step = e.key == editor::Key::Left ? -1 : e.key == editor::Key::Right ? 1 : 0;
        if (step) {
            const int next = std::clamp(cur + step, 1, samples ? 31 : 15);
            handle(samples ? se.SetSampleIndex(next) : oe.SetOrnamentIndex(next));
            if (onFieldsChanged)
                onFieldsChanged();
        }
        break;
    }
    default: break;
    }
}

void EditorHost::KeyUp(int chip, View v, const editor::KeyEvent& e)
{
    SetCurrentChip(chip);
    v = KeyTarget(v, focus_);
    editor::SampleEditor& se = samplesEd();
    editor::OrnamentEditor& oe = ornamentsEd();
    switch (v) {
    case View::Pattern: handle(patterns_.OnKeyUp(e)); break;
    case View::SampleTestLine: handle(se.TestLineKeyUp(e)); break;
    case View::SampleEditor: handle(se.KeyUp(e)); break;
    case View::OrnamentTestLine: handle(oe.TestLineKeyUp(e)); break;
    case View::OrnamentEditor: handle(oe.KeyUp(e)); break;
    default: break;
    }
}

void EditorHost::Mouse(int chip, View v, const editor::MouseEvent& e)
{
    if (e.type == editor::MouseEvent::Type::Press) {
        SetCurrentChip(chip);
        focus_ = v;
    } else if (chip != chip_ && e.type != editor::MouseEvent::Type::Wheel) {
        return;  // a drag stays with the window it started in
    }
    const size_t i = static_cast<size_t>(chip);
    editor::SampleEditor& se = samples_[i];
    editor::OrnamentEditor& oe = ornaments_[i];
    switch (v) {
    case View::Pattern: {
        if (patterns_.Chip() != chip && chip < patterns_.ChipCount())
            handle(patterns_.SetChip(chip));
        int col = 0, row = 0;
        patternViews_[i].HitTest(e.x, e.y, col, row);
        handle(patterns_.OnMouse(e, col, row));
        break;
    }
    case View::SampleTestLine:
    case View::OrnamentTestLine:
        if (e.type == editor::MouseEvent::Type::Press) {
            const int col = editor::TestLineHitColumn(e, area(chip, v).h);
            handle(v == View::SampleTestLine ? se.TestLineClick(col, e.mods) : oe.TestLineClick(col, e.mods));
        }
        break;
    case View::SampleEditor: handle(se.Mouse(sampleViews_[i].HitTest(e))); break;
    case View::OrnamentEditor: handle(oe.Mouse(ornamentViews_[i].HitTest(e))); break;
    case View::SampleStrip:
    case View::OrnamentStrip: {
        editor::StripView& strip = v == View::SampleStrip ? sampleStrips_[i] : ornamentStrips_[i];
        if (e.type == editor::MouseEvent::Type::Wheel) {
            strip.Scroll(-e.wheelDelta);
        } else if (e.type == editor::MouseEvent::Type::Press &&
                   (e.button == editor::MouseButton::Left || e.button == editor::MouseButton::Right)) {
            // a right click selects the cell too, before its menu (C# SamplesGrid_MouseUp)
            if (e.button == editor::MouseButton::Left && strip.OnScrollbar(e.y)) {
                strip.ScrollTo(e.x);
            } else if (const int n = strip.HitTest(e.x)) {
                if (v == View::SampleStrip)
                    handle(se.SetSampleIndex(n));
                else if (n <= 15)
                    handle(oe.SetOrnamentIndex(n));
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
    // C# ChangePositionValue: the cell after the list adds a position
    if (!m || position < 0 || position > m->Positions.Length || position >= 256 || pattern < 0 ||
        pattern > vt::MaxPatternIndex)
        return;
    patterns_.SavePositionsUndo();
    if (position == m->Positions.Length)
        m->Positions.Length++;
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
    if (!ornamentsEd().Module())
        return false;
    auto lock = vt::WaveOutAPI::LockAudio();
    handle(ornamentsEd().Replace(index, o, undoable));
    return true;
}

bool EditorHost::ReplaceSample(int index, const vt::Sample& s, bool undoable)
{
    if (!samplesEd().Module())
        return false;
    auto lock = vt::WaveOutAPI::LockAudio();
    handle(samplesEd().Replace(index, s, undoable));
    return true;
}

void EditorHost::MidiNoteOn(int note)
{
    switch (CurrentTab()) {
    case Tab::Patterns: handle(patterns_.MidiNoteOn(note)); break;
    case Tab::Samples: handle(samplesEd().MidiNoteOn(note)); break;
    case Tab::Ornaments: handle(ornamentsEd().MidiNoteOn(note)); break;
    }
}

void EditorHost::MidiNoteOff(int note)
{
    switch (CurrentTab()) {
    case Tab::Patterns: handle(patterns_.MidiNoteOff(note)); break;
    case Tab::Samples: handle(samplesEd().MidiNoteOff(note)); break;
    case Tab::Ornaments: handle(ornamentsEd().MidiNoteOff(note)); break;
    }
}

bool EditorHost::PreviewFile(bool ornament, const std::string& path, std::string& error)
{
    error.clear();
    const editor::SamOrnRequests r = ornament ? ornamentsEd().PreviewFile(path, error) : samplesEd().PreviewFile(path, error);
    if (!error.empty())
        return false;
    handle(r);
    return true;
}

bool EditorHost::LoadFile(bool ornament, const std::string& path, std::string& error)
{
    editor::SamOrnRequests r;
    auto lock = vt::WaveOutAPI::LockAudio();
    const bool ok = ornament ? ornamentsEd().LoadFile(path, error, &r) : samplesEd().LoadFile(path, error, &r);
    if (ok)
        handle(r);
    return ok;
}

void EditorHost::FollowPlay(int chip, int position, int pattern, int line, bool follow)
{
    if (chip < 0 || chip >= Chips)
        return;
    playLines_[static_cast<size_t>(chip)] = line;
    if (follow)
        handle(patterns_.FollowPlay(chip, position, pattern, line));
}

void EditorHost::PreviewSample(const vt::Sample& sample, int note)
{
    vt::VTM* vtm = patterns_.Module();
    if (!vtm || SongPlaying())
        return;
    {
        auto lock = vt::WaveOutAPI::LockAudio();
        vtm->Samples[vt::PreviewSampleIndex] = std::make_unique<vt::Sample>(sample);
        vt::Line& line = vtm->ReservedPattern.Lines[3];
        line = vtm->ReservedPattern.Lines[1];  // the sample test line's other fields
        line.Channel[0].Note = static_cast<int8_t>(std::clamp(note, 0, 95));
        line.Channel[0].Sample = vt::PreviewSampleIndex;
    }
    editor::SamOrnRequests r;
    r.playTestLine = 3;
    handle(r);
}

void EditorHost::PreviewOrnament(const vt::Ornament& ornament, int note, int sample)
{
    vt::VTM* vtm = patterns_.Module();
    if (!vtm || SongPlaying())
        return;
    {
        auto lock = vt::WaveOutAPI::LockAudio();
        vtm->Ornaments[vt::PreviewOrnamentIndex] = std::make_unique<vt::Ornament>(ornament);
        vt::Line& line = vtm->ReservedPattern.Lines[2];
        line = vtm->ReservedPattern.Lines[0];  // the ornament test line's other fields
        line.Channel[0].Note = static_cast<int8_t>(std::clamp(note, 0, 95));
        if (sample >= 1 && sample <= 31)
            line.Channel[0].Sample = static_cast<uint8_t>(sample);
        line.Channel[0].Ornament = vt::PreviewOrnamentIndex;
    }
    editor::SamOrnRequests r;
    r.playTestLine = 2;
    handle(r);
}

void EditorHost::PreviewNote(int note, int sample, int ornament)
{
    vt::VTM* vtm = patterns_.Module();
    if (!vtm || SongPlaying())
        return;
    {
        auto lock = vt::WaveOutAPI::LockAudio();
        vt::Line& line = vtm->ReservedPattern.Lines[3];
        line = vtm->ReservedPattern.Lines[1];
        line.Channel[0].Note = static_cast<int8_t>(std::clamp(note, 0, 95));
        if (sample >= 1 && sample <= 31)
            line.Channel[0].Sample = static_cast<uint8_t>(sample);
        if (ornament >= 0 && ornament <= 15)
            line.Channel[0].Ornament = static_cast<uint8_t>(ornament);
    }
    editor::SamOrnRequests r;
    r.playTestLine = 3;
    handle(r);
}

void EditorHost::PreviewStop()
{
    if (vt::AY::PlayMode == vt::PlayModes::PlayLine && vt::WaveOutAPI::IsPlaying)
        vt::WaveOutAPI::StopPlaying();
    previewing_ = false;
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
    if (r.toggleSoloChannel && r.soloChannel >= 0 && onSoloChannel)
        onSoloChannel(patterns_.Chip(), r.soloChannel);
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
        handle(samplesEd().SetSampleIndex(r.openSample));
        focus_ = CurrentTab() == Tab::Ornaments ? View::OrnamentTestLine : View::SampleTestLine;
    } else if (r.openOrnament >= 0) {
        SetTab(Tab::Ornaments);
        handle(ornamentsEd().SetOrnamentIndex(r.openOrnament));
        focus_ = CurrentTab() == Tab::Ornaments ? View::OrnamentTestLine : View::SampleTestLine;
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
        vt::VTM* vtm = CurrentTab() == Tab::Ornaments ? ornamentsEd().Module() : samplesEd().Module();
        if (vtm) {
            vt::WaveOutAPI::StopPlaying();
            vt::WaveOutAPI::EnqueuePlayLine(vtm, -1, r.playTestLine);
            previewing_ = true;
        }
    }
    if (r.focusTestLine)
        focus_ = CurrentTab() == Tab::Ornaments ? View::OrnamentTestLine : View::SampleTestLine;
    if (r.focusEditor)
        focus_ = CurrentTab() == Tab::Ornaments ? View::OrnamentEditor : CurrentTab() == Tab::Samples ? View::SampleEditor : View::Pattern;
    if (r.openSample > 0) {
        SetTab(Tab::Samples);
        samplesEd().SetSampleIndex(r.openSample);
        focus_ = CurrentTab() == Tab::Ornaments ? View::OrnamentTestLine : View::SampleTestLine;
    } else if (r.openOrnament >= 0) {
        SetTab(Tab::Ornaments);
        ornamentsEd().SetOrnamentIndex(r.openOrnament);
        focus_ = CurrentTab() == Tab::Ornaments ? View::OrnamentTestLine : View::SampleTestLine;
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
