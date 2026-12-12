#include "editor/PatternView.h"

#include "editor/PatternEditor.h"

#include <vt/Main.h>
#include <vt/VTM.h>
#include <vt/VTModule.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace editor {

namespace {

struct VTThemeEntry {
    const char* name;
    uint32_t c[24];
};

// ColorThemes.DefaultColorThemes: the pattern roles (the first 24 colours).
const VTThemeEntry VTThemes[] = {
    {"Default", {0xFFFFFF, 0x4256A2, 0xEFEFEF, 0xFFFFFF, 0xF5F5F5, 0x7D7D88, 0x798EAB, 0x54545C, 0x8D8D95, 0x454455, 0xECEDD1, 0x414050, 0x515A6F, 0xFFFED9, 0x477C80, 0xFFFED9, 0x1F1C65, 0xFFFED9, 0x5A5E74, 0xFFFED9, 0x536B71, 0xFFFED9, 0x8E8E9F, 0x8E8E9F}},
    {"Classic Vortex 1.0", {0xFFFFFF, 0x0078D7, 0xEFEFEF, 0xFEFFFA, 0xF3F8FE, 0x000000, 0xFFFFFF, 0x000000, 0x828282, 0x000000, 0xFFFFFF, 0x000000, 0x000000, 0xFFFFFF, 0x000000, 0xFFFFFF, 0x000000, 0xFFFFFF, 0x000000, 0xFFFFFF, 0x000000, 0xFFFFFF, 0x404040, 0x404040}},
    {"MmcM", {0x000000, 0x0009A5, 0x000000, 0x000000, 0x000000, 0x808080, 0xCCCCCC, 0xD0D0D0, 0x808080, 0x808080, 0xC0C0C0, 0xD0D0D0, 0x06A6E1, 0xCCCCCC, 0xD47908, 0xCCCCCC, 0xCCCCCC, 0xCCCCCC, 0x00A30C, 0xCCCCCC, 0xC0C000, 0xCCCCCC, 0x505050, 0x505050}},
    {"n1k-o", {0x000000, 0x0009A5, 0x1D1D1D, 0x000000, 0x181818, 0x777777, 0xCCCCCC, 0xDAA721, 0x636363, 0x7F7F7F, 0xCCCCCC, 0xBBBBBB, 0x06A6E1, 0xCCCCCC, 0xD47908, 0xCCCCCC, 0xCCCCCC, 0xCCCCCC, 0x00A30C, 0xCCCCCC, 0xC9C804, 0xCCCCCC, 0x717171, 0x3C3C3C}},
    {"EA's Theme", {0x000000, 0x0000FF, 0x000040, 0x000000, 0x000040, 0x404040, 0xFFFFFF, 0x404040, 0x404040, 0x008000, 0xFFFFFF, 0x00B501, 0x00FFFF, 0xFFFFFF, 0xFF8000, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0x00FF00, 0xFFFFFF, 0xFFFF00, 0xFFFFFF, 0xC0C0C0, 0x404040}},
    {"Flexx", {0x131313, 0x42387A, 0x1D1C18, 0x161616, 0x1E1D19, 0x00570C, 0xB3B3B3, 0x515152, 0x4E4A35, 0x3F6B93, 0xFFFFFF, 0x44739E, 0xFA7351, 0xDAD9E4, 0xD3CCB2, 0xD8D2BB, 0x9391F4, 0xEEEEC8, 0xBF6240, 0xE8AB95, 0x35A36D, 0xA1CBB2, 0x4B4D44, 0x3B3D35}},
    {"FruityLoops", {0x34444E, 0x29363D, 0x3D4E59, 0x3A4853, 0x3E4F5D, 0x4D565B, 0xCFDEEA, 0x808082, 0x607783, 0x7CA0AA, 0x98B4BC, 0x6F97A2, 0x8590AE, 0x778BB1, 0x8C98BB, 0x778BB1, 0xC6C8CB, 0xD8E8F1, 0x77808A, 0xB997AC, 0x5C6E70, 0xA1CBB2, 0x5F686D, 0x5F686D}},
    {"OpenMPT", {0xFAFAFA, 0x2B2B2B, 0xEEEEEE, 0xFAFAFA, 0xF3F3F3, 0x8A8A8A, 0xFFFFFF, 0x757575, 0xA5A5A5, 0x374D5B, 0xFFFFFF, 0x1F2B33, 0x714D47, 0xFFFFFF, 0x617B4C, 0xFFFFFF, 0x38386E, 0xFFFFFF, 0x458C3B, 0xFFFFFF, 0x86880A, 0xFFFFFF, 0xCBCBCB, 0xC7C7BF}},
    {"Relaxed", {0x111B21, 0x275272, 0x122832, 0x131E24, 0x142C37, 0x303D43, 0xB7B85C, 0x4E626C, 0x3B584C, 0xA2B099, 0xECEDD1, 0xBAC4B3, 0x8D8942, 0xE1E4C8, 0x997D59, 0xE1E4C8, 0xF3A586, 0xE1E4C8, 0x8E8D5E, 0xE1E4C8, 0x8E8D5E, 0xE1E4C8, 0x35434A, 0x35434A}},
    {"Quiet", {0x181B18, 0x17BCD9, 0x282828, 0x191919, 0x262626, 0x10991C, 0xFFFFFF, 0x515152, 0x717171, 0x448265, 0xFFFFFF, 0x55A25E, 0x16DA28, 0xFFFFFF, 0xEFF518, 0xFFFFFF, 0x16DA28, 0xFFFFFF, 0x76D2E2, 0xFFFFFF, 0xB65FFC, 0xFFFFFF, 0x31BDC1, 0x434343}},
    {"Bfox", {0x000000, 0x0000E6, 0x101010, 0x000000, 0x0F0F0F, 0x005000, 0xFEFEFE, 0x005000, 0x303030, 0x00CC00, 0xFEFEFE, 0x009D00, 0x009D00, 0xFEFEFE, 0x009D00, 0xFEFEFE, 0x00CC00, 0xFEFEFE, 0x009D00, 0xFEFEFE, 0x009D00, 0xFEFEFE, 0x9D9D9D, 0x202020}},
    {"PT2 Scheme", {0x000000, 0x000000, 0x181818, 0x000000, 0x0F0F0F, 0x007800, 0xCCCCCC, 0x007800, 0x303030, 0x00CC00, 0xFEFEFE, 0xCCCC00, 0x00CCCC, 0xFEFEFE, 0xCCCC00, 0xFEFEFE, 0x00CC00, 0xFEFEFE, 0x00CC00, 0xFEFEFE, 0x00CC00, 0xFEFEFE, 0xCCCCCC, 0x3A3A3A}},
    {"PT3 Green", {0x000000, 0x0000FE, 0x141414, 0x000000, 0x0F0F0F, 0x009D00, 0xFEFEFE, 0x009D00, 0x383838, 0x00FE00, 0xFEFEFE, 0x00CC00, 0x00CC00, 0xFEFEFE, 0x00CC00, 0xFEFEFE, 0x00CC00, 0xFEFEFE, 0x00CC00, 0xFEFEFE, 0x00CC00, 0xFEFEFE, 0xCCCCCC, 0x3A3A3A}},
    {"Calmness", {0x181F2D, 0x1E4769, 0x1A2635, 0x181F2D, 0x192433, 0x3F3852, 0x918581, 0x464F54, 0x3D3D3D, 0x769A93, 0xDFDFDF, 0x7BA39A, 0x816E88, 0xB4B4B4, 0x7E6049, 0xB6B6B6, 0xD5D8CA, 0xFFFFFF, 0x806E4F, 0xCACACA, 0x8E6B47, 0xCACACA, 0x2D424E, 0x2D424E}},
    {"Grayscaled Light", {0xFFFFFF, 0x666666, 0xEFEFEF, 0xFFFFFF, 0xF9F9F9, 0x929292, 0xCCCCCC, 0x4F595F, 0xB9B9B9, 0x6C6C6C, 0xDFDFDF, 0x475056, 0x606060, 0xE0E0E0, 0x585858, 0xF7F7F7, 0x383838, 0xFFFFFF, 0x696969, 0xEAEAEA, 0x7C7C7C, 0xD2D2D2, 0x909090, 0xACACAC}},
    {"Grayscaled Dark", {0x131313, 0x3B3B3B, 0x191919, 0x0B0B0B, 0x1A1A1A, 0x323232, 0xCCCCCC, 0x424B50, 0x323232, 0x515151, 0xDFDFDF, 0x7C7C7C, 0x606060, 0xB4B4B4, 0x585858, 0xB6B6B6, 0xC5C5C5, 0xFFFFFF, 0x696969, 0xCACACA, 0x565656, 0xCACACA, 0x3A3A3A, 0x353535}},
    {"Dark Blue", {0x101021, 0x242478, 0x181830, 0x0D0D1B, 0x141427, 0x2C2739, 0x918581, 0x424B50, 0x364357, 0x63494D, 0xDFDFDF, 0x906B70, 0x507088, 0xB4B4B4, 0x4C7A67, 0xB6B6B6, 0xCCCCD3, 0xFFFFFF, 0x6A463A, 0xCACACA, 0x734D69, 0xCACACA, 0x242139, 0x1E1B2F}},
    {"Burgundi", {0x211010, 0x772222, 0x281414, 0x180B0B, 0x1D1010, 0x392927, 0x8D5E4D, 0x433737, 0x3F251E, 0x914237, 0xAED697, 0xC16F64, 0x81814B, 0xB4B4B4, 0x756537, 0xB89878, 0xE8C64D, 0xE9C54C, 0xAA654B, 0xCB8F79, 0x4F6C3D, 0x83B761, 0x402525, 0x361E1E}},
    {"Night Mode", {0x060906, 0x193449, 0x0B1315, 0x060906, 0x080E10, 0x172825, 0x8D5E4D, 0x283431, 0x192329, 0x1F4240, 0x2B706F, 0x326A67, 0x896241, 0xB8875D, 0x756537, 0xB89878, 0xE7C731, 0xE9C54C, 0x476B32, 0x5B8A40, 0x543B31, 0x8D6453, 0x1A2B2D, 0x152324}},
    {"Night Mode 2", {0x0B0C1B, 0x521C1C, 0x161627, 0x080911, 0x12121B, 0x172825, 0x8D5E4D, 0x283431, 0x443727, 0x8C7545, 0xC7C870, 0xB69E6C, 0x7792A6, 0x91A8B9, 0x786838, 0xB89878, 0xE0E542, 0xEDCF69, 0x6F8B42, 0x947A46, 0xA97049, 0xA97049, 0x4D302A, 0x2D2423}},
    {"School Notebook", {0xFFFFFF, 0x414273, 0xECF1E4, 0xFFFFFF, 0xF8FAF5, 0x8E8F9F, 0x7175B1, 0x767996, 0x918FAF, 0x7A7995, 0xE5E9F5, 0x56566C, 0xB26853, 0xF6DAC3, 0x756537, 0xB89878, 0x4E4ACB, 0xFCFCF2, 0xA5693D, 0xD8B296, 0xA75B83, 0xE8B7D1, 0xBAB7DB, 0xC0BEDE}},
    {"Iodine", {0xF7F7E7, 0x7D5737, 0xFFEBD2, 0xF7F7E7, 0xEEF1DE, 0xAB9F60, 0xB4A971, 0x9D9C54, 0xB6A573, 0x804D38, 0xFFFAFA, 0x6A402E, 0x737046, 0xFBF5E3, 0x617544, 0xFBF0EA, 0x29573B, 0xFBF0EA, 0x927553, 0xFBF0EA, 0x3F8F38, 0xFBF0EA, 0xBF9E75, 0xC6A884}},
    {"Aqua", {0x0B4152, 0x3A84BA, 0x3C4F68, 0x18415B, 0x0E4F64, 0x098285, 0xFFFFFF, 0x0A989B, 0x208D9E, 0x9DB7C8, 0xFFFFFF, 0xA9C0CF, 0x00F782, 0xFFFFFF, 0xEBB54D, 0xFFFFFF, 0xE9FFFF, 0xFFFFFF, 0x5EE566, 0xFFFFFF, 0xCBCA1A, 0xFFFFFF, 0x5B86A3, 0x5B86A3}},
    {"Red Wine", {0x290D0D, 0x911E1E, 0x350D0D, 0x280C1B, 0x31141C, 0x803030, 0xADBA5F, 0x973939, 0x6E402D, 0xCE6262, 0xFCF9B2, 0xF88181, 0xBFDE40, 0xFCF9B2, 0xE6D689, 0xFCF9B2, 0xD1D400, 0xFFFD9C, 0xC28342, 0xFFFD9C, 0xBF841A, 0xFFFD9C, 0x431D13, 0x431D13}},
    {"Green State", {0x132416, 0x1B5E16, 0x1D331F, 0x081D13, 0x172A19, 0x627A5F, 0x7CD568, 0x586D54, 0x3D5B28, 0xAEAB6B, 0xFEFEEC, 0xB4E19C, 0x7CDE40, 0xFEFEEC, 0xE6CB89, 0xFEFEEC, 0xB7F2B2, 0xFEFEEC, 0xC9A84B, 0xFEFEEC, 0xC2C123, 0xFEFEEC, 0x37663A, 0x37663A}},
    {"Norton", {0x181F3B, 0x414186, 0x232B4E, 0x0D1536, 0x192042, 0x103E59, 0x399FB6, 0x355777, 0x455855, 0x9C9F7C, 0xECEDD1, 0xC9CB9D, 0xB5B887, 0xE0DE92, 0x847D42, 0xE0DE92, 0xFBFBD8, 0xF4F2A7, 0xD29673, 0xE0DE92, 0xBA7E5A, 0xE0DE92, 0x1D3656, 0x1D3656}},
    {"Peach", {0xFDFCEF, 0x393E8C, 0xFAE7D4, 0xFBFBE8, 0xEFEFCC, 0xAC8576, 0xB7B85C, 0x8F8B5B, 0xC18573, 0x915D57, 0xECEDD1, 0x6B6844, 0x5E4C45, 0xE1E4C8, 0xA4744E, 0xE1E4C8, 0x00219D, 0xE1E4C8, 0x7F665D, 0xE1E4C8, 0x765F57, 0xE1E4C8, 0xD9998D, 0xB3B3A8}},
};

uint32_t Invert(uint32_t c) { return c ^ 0xFFFFFF; }

// C# Tracks.BlendColor: `ratio` of the way from a to b.
uint32_t Blend(uint32_t a, uint32_t b, double ratio)
{
    auto ch = [&](int shift) {
        const double v = ratio * ((b >> shift) & 0xFF) + (1 - ratio) * ((a >> shift) & 0xFF);
        return static_cast<uint32_t>(std::lround(v)) << shift;
    };
    return ch(16) | ch(8) | ch(0);
}

// C# ChildForm.LLTemplates: a '+' line keeps its colours, the others are
// low-lit; template n (1..9) is entry n-1, 0 none.
const char* const LLTemplates[] = {"+ ", " +", "+  ", " + ", "  +", "+   ", " +  ", "  + ", "   +"};

const vt::Pattern& EmptyPattern()
{
    static const vt::Pattern p;
    return p;
}

// GetPatternLineString without line numbers or separators, with the envelope
// drawn as a note the way Tracks.DrawTracks overlaid it (".C-4"), from the
// module's own note table.
std::string LineString(const vt::Pattern* p, int line, const std::array<int, 3>& chn, vt::NoteTableType table)
{
    const bool asNote = vt::Main::EnvelopeAsNote;
    vt::Main::EnvelopeAsNote = false;
    std::string s = vt::VTModule::GetPatternLineString(p, line, chn, false, false, vt::Main::DecBaseLinesOn,
                                                      vt::Main::DecBaseNoiseOn);
    vt::Main::EnvelopeAsNote = asNote;
    if (asNote && p) {
        const int e = p->Lines[static_cast<size_t>(line)].Envelope;
        if (e > 0) {
            const int n = vt::VTModule::GetNoteByEnvelope2(table, e);
            if (n >= 0 && n <= 60) {
                const size_t at = static_cast<size_t>(vt::Main::DecBaseLinesOn ? 4 : 3);
                s.replace(at, 4, "." + vt::VTModule::NoteToStr(n));
            }
        }
    }
    return s;
}

std::string LineNumber(int line)
{
    char b[8];
    if (vt::Main::DecBaseLinesOn)
        std::snprintf(b, sizeof b, "%03d", line);
    else
        std::snprintf(b, sizeof b, "%02X", line & 0xFF);
    return b;
}

bool IsBlank(const std::string& s) { return s.find_first_not_of(' ') == std::string::npos; }

} // namespace

PatternTheme PatternTheme::FromVT(const std::string& name)
{
    const VTThemeEntry* e = &VTThemes[0];
    for (const VTThemeEntry& t : VTThemes)
        if (name == t.name)
            e = &t;
    PatternTheme t;
    uint32_t* roles[24] = {&t.ground, &t.selLineBackground, &t.highlBackground, &t.outBackground, &t.outHlBackground,
                           &t.text, &t.selLineText, &t.highlText, &t.outText, &t.lineNum, &t.selLineNum,
                           &t.highlLineNum, &t.envelope, &t.selEnvelope, &t.noise, &t.selNoise, &t.note, &t.selNote,
                           &t.noteParams, &t.selNoteParams, &t.noteCommands, &t.selNoteCommands, &t.separators,
                           &t.outSeparators};
    for (int i = 0; i < 24; i++)
        *roles[i] = e->c[i];
    t.playRow = t.highlBackground;
    return t;
}

std::vector<std::string> PatternTheme::VTThemeNames()
{
    std::vector<std::string> names;
    for (const VTThemeEntry& t : VTThemes)
        names.emplace_back(t.name);
    return names;
}

// ---------------------------------------------------------------------------

struct PatternView::Frame {
    const vt::Pattern* pattern = nullptr;  // null: an empty pattern of DefaultPatternLength
    int patternLength = vt::DefaultPatternLength;
    const vt::Pattern* prev = nullptr;
    int prevNum = -1;
    const vt::Pattern* next = nullptr;
    int nextNum = -1;
    int shownFrom = 0, cursorY = 0, center = 0, visible = 1;
    int cursorX = 0;
    bool selVisible = false;
    int selX = 0, selY = 0;
    bool caret = true;
    int hlStep = 4;
    std::array<int, 3> chanAlloc{0, 1, 2};
    std::array<bool, 3> muted{};
    int llTemplate = 0;
    int playLine = -1;
    vt::NoteTableType noteTable = vt::NoteTableType::ASM;
};

int PatternView::PatternCharCount() { return vt::Main::DecBaseLinesOn ? 53 : 52; }

int PatternView::VisibleLines() const { return cellH_ > 0 ? std::max(1, static_cast<int>(rect_.h / cellH_) + 1) : 1; }

float PatternView::PatternLeft() const
{
    const float width = PatternCharCount() * CellWidth();
    return rect_.x + std::max(0.0f, (rect_.w - width) / 2);
}

void PatternView::HitTest(float x, float y, int& col, int& row) const
{
    const float cw = CellWidth();
    col = static_cast<int>(std::floor((rect_.x + x - PatternLeft()) / cw)) - PatternEditor::TracksCursorXLeft();
    row = static_cast<int>(std::floor(y / cellH_));
}

void PatternView::Draw(gfx::MsdfText& text, const PatternEditor& ed, int chip, int playLineIndex, bool caretOn)
{
    if (chip < 0)
        chip = ed.Chip();
    Frame f;
    const vt::VTM* m = ed.Module(chip);
    if (!m) {
        text.FillRect(rect_, gfx::Color::Rgb(theme_.ground));
        return;
    }
    f.pattern = ed.ShownPattern(chip);
    f.patternLength = ed.ShownPatternLength(chip);
    const int pos = ed.PositionIndex(chip);
    if (pos > 0 && pos - 1 < m->Positions.Length) {
        f.prevNum = m->Positions.Value[static_cast<size_t>(pos - 1)];
        f.prev = m->Patterns[static_cast<size_t>(f.prevNum)].get();
    }
    if (pos >= 0 && pos < m->Positions.Length - 1) {
        f.nextNum = m->Positions.Value[static_cast<size_t>(pos + 1)];
        f.next = m->Patterns[static_cast<size_t>(f.nextNum)].get();
    }
    f.shownFrom = ed.ShownFrom(chip);
    f.cursorY = ed.CursorY(chip);
    f.center = ed.CenterLineIndex();
    f.visible = ed.VisibleLineCount();
    f.cursorX = ed.CursorX(chip);
    f.selVisible = ed.SelectionVisible(chip) && !ed.trackPlaying;
    f.selX = ed.SelectionX(chip);
    f.selY = ed.SelectionY(chip);
    f.caret = caretOn && chip == ed.Chip() && !ed.IsSelected(chip) && !ed.trackPlaying;
    f.hlStep = ed.hlStep <= 0 ? 256 : ed.hlStep;
    f.chanAlloc = ed.chanAlloc;
    f.muted = ed.muted[static_cast<size_t>(std::clamp(chip, 0, 2))];
    f.llTemplate = ed.llTemplate[static_cast<size_t>(std::clamp(chip, 0, 2))];
    f.playLine = playLineIndex;
    f.noteTable = m->NoteTable;
    drawFrame(text, f);
}

void PatternView::Draw(gfx::MsdfText& text, const vt::Pattern* pattern)
{
    if (!pattern) {
        text.FillRect(rect_, gfx::Color::Rgb(theme_.ground));
        return;
    }
    Frame f;
    f.pattern = pattern;
    f.patternLength = pattern->Length;
    f.visible = VisibleLines();
    f.center = f.visible / 2;
    f.shownFrom = std::clamp(cursorLine, 0, std::max(0, pattern->Length - 1));
    f.cursorY = f.center;
    f.cursorX = std::clamp(cursorColumn - PatternEditor::TracksCursorXLeft(), 0, 48);
    f.selX = f.cursorX;
    f.selY = f.shownFrom;
    f.playLine = playLine;
    if (vt::VTModule::VTM)
        f.noteTable = vt::VTModule::VTM->NoteTable;
    drawFrame(text, f);
}

namespace {

// C# Tracks.ColorFromHSV (saturation, value 1)
uint32_t Hue(double hue)
{
    const int hi = static_cast<int>(std::floor(hue / 60)) % 6;
    const double f = hue / 60 - std::floor(hue / 60);
    const int v = 255, p = 0;
    const int q = static_cast<int>(std::lround(255 * (1 - f)));
    const int t = static_cast<int>(std::lround(255 * f));
    int r, g, b;
    switch (hi) {
    case 0: r = v, g = t, b = p; break;
    case 1: r = q, g = v, b = p; break;
    case 2: r = p, g = v, b = t; break;
    case 3: r = p, g = q, b = v; break;
    case 4: r = t, g = p, b = v; break;
    default: r = v, g = p, b = q; break;
    }
    return static_cast<uint32_t>((r << 16) | (g << 8) | b);
}

// Bar1.png, the VU bars' texture: red at the top to green at the bottom
uint32_t VuColor(float t)  // 0 bottom .. 1 top
{
    static const uint32_t stops[] = {0x33D900, 0x7FF300, 0xCCFF00, 0xFEFF00, 0xFECF00, 0xFE8300, 0xF93500, 0xC70000};
    const float x = std::clamp(t, 0.0f, 1.0f) * 7;
    const int i = std::min(6, static_cast<int>(x));
    const float k = x - i;
    auto mix = [&](int shift) {
        const float a = static_cast<float>((stops[i] >> shift) & 0xFF), b = static_cast<float>((stops[i + 1] >> shift) & 0xFF);
        return static_cast<uint32_t>(std::lround(a + (b - a) * k)) << shift;
    };
    return mix(16) | mix(8) | mix(0);
}

} // namespace

void PatternView::DrawBars(gfx::MsdfText& text, const PatternEditor& ed, const float* spectrum, int bands,
                           const float* vu)
{
    if (rect_.w <= 0 || rect_.h <= 0 || cellH_ <= 0 || bands <= 0)
        return;
    const float cw = CellWidth();
    const int shift = PatternCharCount() - 52;
    const int center = ed.CenterLineIndex();
    // C#: specRect = (CharWidth * (11 + Shift), CharHeight * CenterLineIndex / 2, 42 chars, the same height)
    const float x0 = PatternLeft() + cw * static_cast<float>(11 + shift);
    // the original: the upper half's lower half (CenterLineIndex / 2 lines,
    // ending half way to the cursor line); full: all the lines above it
    const float h = cellH_ * static_cast<float>(center) / (bars_.fullHeight ? 1 : 2);
    const float y0 = bars_.fullHeight ? rect_.y : rect_.y + h;
    const float bottom = y0 + h;
    const float barW = std::round(42 * cw / static_cast<float>(bands));
    for (int i = 0; i < bands && bars_.spectrum; i++) {
        const float level = std::clamp(spectrum[i], 0.0f, 1.0f);
        if (level <= 0)
            continue;
        const float hue = 360.0f * (1.0f - static_cast<float>(i) / static_cast<float>(bands - 1));
        // DrawBar centres the bar on x
        const float x = x0 + static_cast<float>(i) * barW - barW / 2;
        text.FillRect({x, bottom - h * level, barW, h * level},
                      gfx::Color::Rgb(bars_.themeColour ? theme_.noteParams : Hue(hue), bars_.opacity));
    }
    // the VU bars: 3 characters wide, 6 in from each channel, Bar1's gradient
    const float vuW = 3 * cw;
    for (int c = 0; c < 3 && bars_.vu; c++) {
        const float level = std::clamp(vu[c], 0.0f, 1.0f);
        if (level <= 0)
            continue;
        const float x = x0 + 6 * cw + static_cast<float>(c) * 14 * cw - vuW / 2;
        const int steps = std::max(1, static_cast<int>(h * level / 3));
        const float stepH = h * level / static_cast<float>(steps);
        for (int s = 0; s < steps; s++) {
            const float y = bottom - (static_cast<float>(s) + 1) * stepH;
            text.FillRect({x, y, vuW, stepH + 0.5f}, gfx::Color::Rgb(VuColor((bottom - y) / h)));
        }
    }
}

void PatternView::drawFrame(gfx::MsdfText& text, const Frame& f)
{
    const PatternTheme& th = theme_;
    text.FillRect(rect_, gfx::Color::Rgb(th.ground));
    if (rect_.w <= 0 || rect_.h <= 0 || cellH_ <= 0)
        return;

    const float cw = CellWidth();
    const float ch = cellH_;
    const float x0 = PatternLeft();
    const int count = PatternCharCount();
    const int shift = vt::Main::DecBaseLinesOn ? 1 : 0;
    const int left = PatternEditor::TracksCursorXLeft();
    const float patternWidth = count * cw;
    const int visible = f.visible;
    const vt::Pattern& pat = f.pattern ? *f.pattern : EmptyPattern();
    const int hl = f.hlStep;
    auto isHL = [&](int line) { return hl != 256 && line % hl == 0; };
    // the low-light template (C# llDown): every colour of a low-lit line
    // 80% of the way to its ground; never the cursor line
    const std::string ll = f.llTemplate >= 1 && f.llTemplate <= 9 ? LLTemplates[f.llTemplate - 1] : "";
    auto lowLit = [&](int line, int row) {
        return !ll.empty() && row != f.center && line >= 0 && ll[static_cast<size_t>(line) % ll.size()] == ' ';
    };

    cells_.clear();
    std::vector<uint32_t> bg(static_cast<size_t>(count)), fg(static_cast<size_t>(count));
    auto dim = [&]() {
        for (size_t i = 0; i < fg.size(); i++)
            fg[i] = Blend(fg[i], bg[i], 0.8);
    };

    auto emitRow = [&](int row, const std::string& s, const std::vector<uint32_t>& b, const std::vector<uint32_t>& c) {
        const float y = rect_.y + row * ch;
        // ground runs
        int start = 0;
        for (int i = 1; i <= count; i++) {
            if (i == count || b[static_cast<size_t>(i)] != b[static_cast<size_t>(start)]) {
                text.FillRect({x0 + start * cw, y, (i - start) * cw, ch}, gfx::Color::Rgb(b[static_cast<size_t>(start)]));
                start = i;
            }
        }
        for (int i = 0; i < count && i < static_cast<int>(s.size()); i++) {
            const char chr = s[static_cast<size_t>(i)];
            if (chr == ' ')
                continue;
            cells_.push_back({i, row, static_cast<unsigned char>(chr), gfx::Color::Rgb(c[static_cast<size_t>(i)])});
        }
    };

    // the row of line 0 of the shown pattern
    int y = f.center - f.shownFrom;
    int n = visible - y;
    if (f.patternLength < n)
        n = f.patternLength;
    int i1 = 0;
    if (y < 0) {
        i1 = -y;
        n += y;
        y = 0;
    }

    // ---- the previous position's lines (rows 0..y-1)
    int prevTop = 0, prevBottom = -1;
    if (f.prevNum != -1 && y > 0) {
        const vt::Pattern& pp = f.prev ? *f.prev : EmptyPattern();
        int row = 0;
        for (int line = y; line >= 1; line--, row++) {
            const int line2 = pp.Length - line;
            std::string s = line2 < 0 ? std::string(static_cast<size_t>(count), ' ') : LineString(&pp, line2, f.chanAlloc, f.noteTable);
            const bool blank = IsBlank(s);
            const uint32_t b = !blank && line2 >= 0 && isHL(line2) ? th.outHlBackground : th.outBackground;
            if (!blank)
                s.replace(0, static_cast<size_t>(2 + shift), LineNumber(line2));
            std::fill(bg.begin(), bg.end(), b);
            std::fill(fg.begin(), fg.end(), th.outText);
            if (lowLit(line2, row))
                dim();
            emitRow(row, s, bg, fg);
            if (blank)
                prevTop = (row + 1);
        }
        prevBottom = y;
    }
    const int curTop = y;

    // ---- the shown pattern
    const bool allMuted = f.muted[0] && f.muted[1] && f.muted[2];
    int selRow1 = 0, selRow2 = -1, selX1 = 0, selX2 = -1;
    if (f.selVisible) {
        selRow1 = f.selY - f.shownFrom + f.center;
        selRow2 = f.cursorY;
        if (selRow1 > selRow2)
            std::swap(selRow1, selRow2);
        selRow1 = std::max(selRow1, 0);
        selRow2 = std::min(selRow2, visible - 1);
        selX1 = std::min(f.selX, f.cursorX);
        selX2 = std::max(f.selX, f.cursorX);
        if (PatternEditor::IsNotePos(selX2))
            selX2 += 2;
        selX1 += left;
        selX2 += left;
    }
    int caretX1 = 0, caretX2 = -1;
    if (f.caret) {
        caretX1 = f.cursorX + left;
        caretX2 = caretX1 + (PatternEditor::IsNotePos(f.cursorX) ? 2 : 0);
    }

    for (int line = i1; line < i1 + n; line++, y++) {
        const bool sel = y == f.center;
        const bool hlLine = isHL(line);
        std::string s = LineString(&pat, line, f.chanAlloc, f.noteTable);
        s.replace(0, static_cast<size_t>(2 + shift), LineNumber(line));

        uint32_t rowBg, rowText, numText, envC, noiseC;
        if (allMuted) {
            rowBg = sel ? th.selLineBackground : hlLine ? th.outHlBackground : th.outBackground;
            rowText = numText = envC = noiseC = sel ? th.selLineText : th.outText;
        } else {
            rowBg = sel ? th.selLineBackground : hlLine ? th.highlBackground : th.ground;
            rowText = sel ? th.selLineText : hlLine ? th.highlText : th.text;
            numText = sel ? th.selLineNum : hlLine ? th.highlLineNum : th.lineNum;
            envC = sel ? th.selEnvelope : th.envelope;
            noiseC = sel ? th.selNoise : th.noise;
        }
        if (!sel && line == f.playLine)
            rowBg = th.playRow;
        std::fill(bg.begin(), bg.end(), rowBg);
        std::fill(fg.begin(), fg.end(), rowText);
        auto value = [&](int c) {
            const char chr = c < static_cast<int>(s.size()) ? s[static_cast<size_t>(c)] : ' ';
            return chr != '.' && chr != ' ';
        };
        for (int c = 0; c < 2 + shift; c++)
            fg[static_cast<size_t>(c)] = numText;
        for (int c = 3 + shift; c <= 6 + shift; c++)
            if (value(c))
                fg[static_cast<size_t>(c)] = envC;
        for (int c = 8 + shift; c <= 9 + shift; c++)
            if (value(c))
                fg[static_cast<size_t>(c)] = noiseC;
        if (!allMuted) {
            for (int i = 0; i < 3; i++) {
                const int j = f.chanAlloc[static_cast<size_t>(i)];
                const int b = 11 + 14 * i + shift;
                uint32_t tc, nc, pc, cc, cb;
                if (f.muted[static_cast<size_t>(j)]) {
                    tc = nc = pc = cc = sel ? th.selLineText : th.outText;
                    cb = sel ? th.selLineBackground : hlLine ? th.outHlBackground : th.outBackground;
                } else {
                    tc = rowText;
                    nc = sel ? th.selNote : th.note;
                    pc = sel ? th.selNoteParams : th.noteParams;
                    cc = sel ? th.selNoteCommands : th.noteCommands;
                    cb = rowBg;
                }
                for (int c = b - 1; c <= b + 13 && c < count; c++) {
                    if (f.muted[static_cast<size_t>(j)])
                        bg[static_cast<size_t>(c)] = cb;
                    fg[static_cast<size_t>(c)] = tc;
                }
                const int note = pat.Lines[static_cast<size_t>(line)].Channel[static_cast<size_t>(j)].Note;
                if (note != -1)
                    for (int c = b; c < b + 3; c++)
                        fg[static_cast<size_t>(c)] = nc;
                for (int c = b + 4; c < b + 8; c++)
                    if (value(c))
                        fg[static_cast<size_t>(c)] = pc;
                for (int c = b + 9; c < b + 13; c++)
                    if (value(c))
                        fg[static_cast<size_t>(c)] = cc;
            }
        }
        if (lowLit(line, y))
            dim();
        // the selection and the caret invert what they cover
        auto invert = [&](int a, int z) {
            for (int c = std::max(0, a); c <= z && c < count; c++) {
                bg[static_cast<size_t>(c)] = Invert(bg[static_cast<size_t>(c)]);
                fg[static_cast<size_t>(c)] = Invert(fg[static_cast<size_t>(c)]);
            }
        };
        if (f.selVisible && y >= selRow1 && y <= selRow2)
            invert(selX1, selX2);
        if (f.caret && y == f.cursorY)
            invert(caretX1, caretX2);
        emitRow(y, s, bg, fg);
    }
    const int curBottom = y;

    // ---- the next position's lines
    int nextTop = y, nextBottom = 0;
    if (f.nextNum != -1 && y < visible) {
        const vt::Pattern& np = f.next ? *f.next : EmptyPattern();
        const int toLine = visible - y;
        int row = y;
        for (int line = 0; line <= toLine && row < visible + 1; line++, row++) {
            std::string s = line > np.Length - 1 ? std::string(static_cast<size_t>(count), ' ')
                                                 : LineString(&np, line, f.chanAlloc, f.noteTable);
            const bool blank = IsBlank(s);
            const uint32_t b = !blank && isHL(line) ? th.outHlBackground : th.outBackground;
            if (!blank)
                s.replace(0, static_cast<size_t>(2 + shift), LineNumber(line));
            std::fill(bg.begin(), bg.end(), b);
            std::fill(fg.begin(), fg.end(), th.outText);
            if (lowLit(line, row))
                dim();
            emitRow(row, s, bg, fg);
            if (blank && nextBottom == 0)
                nextBottom = row;
        }
        if (nextBottom == 0)
            nextBottom = row;
    }

    text.Cells(cells_.data(), static_cast<int>(cells_.size()), x0, rect_.y, cw, ch);

    // ---- separators: vertical bars between the column groups, lines at the
    // patterns' ends
    const gfx::Color outSep = gfx::Color::Rgb(th.outSeparators);
    const gfx::Color curSep = gfx::Color::Rgb(th.separators);
    const float bar = std::max(1.0f, std::round(ch / 9.0f));  // C#: 2 pixels at its 15 pt font
    const float sepX[5] = {(2 + shift) * cw + cw / 2, (7 + shift) * cw + cw / 2, (10 + shift) * cw + cw / 2,
                           (24 + shift) * cw + cw / 2, (38 + shift) * cw + cw / 2};
    auto bars = [&](int rowTop, int rowBottom, gfx::Color c, bool groups) {
        if (rowBottom <= rowTop)
            return;
        const float yt = rect_.y + rowTop * ch, yb = rect_.y + rowBottom * ch;
        for (int i = groups ? 1 : 0; i < (groups ? 5 : 1); i++)
            text.FillRect({x0 + sepX[i] - bar / 2, yt, bar, yb - yt}, c);
    };
    auto hline = [&](int row, gfx::Color c) {
        text.FillRect({x0, rect_.y + row * ch - 0.5f, patternWidth, 1.0f}, c);
    };
    if (th.drawSeparators) {
        if (f.prevNum != -1 && prevBottom > 0) {
            if (prevTop > 0)
                hline(prevTop, outSep);
            bars(prevTop, prevBottom, outSep, true);
        }
        bars(curTop, curBottom, curSep, true);
        if (f.nextNum != -1 && curBottom < visible) {
            if (nextBottom < visible + 1 && nextBottom > nextTop)
                hline(nextBottom, outSep);
            bars(nextTop, nextBottom, outSep, true);
        }
    }
    if (f.prevNum == -1 && curTop > 0)
        hline(curTop, outSep);
    if (f.nextNum == -1 || curBottom >= visible)
        hline(curBottom, outSep);
    // the bar after the line numbers
    if (f.prevNum != -1 && prevBottom > 0)
        bars(prevTop, prevBottom, outSep, false);
    bars(curTop, curBottom, curSep, false);
    if (f.nextNum != -1 && nextBottom > nextTop)
        bars(nextTop, nextBottom, outSep, false);
}

std::string PatternView::LineText(const vt::Pattern& pattern, int line)
{
    static const std::array<int, 3> abc{0, 1, 2};
    return vt::VTModule::GetPatternLineString(&pattern, line, abc, true, true, vt::Main::DecBaseLinesOn,
                                             vt::Main::DecBaseNoiseOn);
}

} // namespace editor
