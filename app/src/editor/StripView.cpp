#include "editor/StripView.h"

#include <vt/VTM.h>

#include <algorithm>

namespace editor {

namespace {

// ChildForm.Cols, NoteCol, OctCol: [dark, light background]
constexpr uint32_t Cols[2][3] = {{0xA0A0A0, 0x808080, 0xE0E0E0}, {0x808080, 0xA0A0A0, 0x303030}};
constexpr uint32_t NoteCol[2][12] = {
    {0xF8F8F8, 0xFF0000, 0xFFC000, 0x0050FF, 0x08B000, 0xFF8000, 0x909090, 0x8000FF, 0x00E080, 0x00B0FF, 0xA0E000,
     0xFF40A0},
    {0x000000, 0xFF0000, 0xFFC000, 0x0060FF, 0x10C000, 0xFF8000, 0x909090, 0x8000FF, 0x00F090, 0x00B0FF, 0xB0E000,
     0xFF00D0}};
constexpr uint32_t OctCol[2][9] = {
    {0xA0A0A0, 0x507090, 0x406080, 0x304050, 0x000000, 0x504030, 0x806040, 0x907050, 0xA0A0A0},
    {0x404040, 0xA09060, 0xC0A080, 0xD0C0B0, 0x000000, 0xB0C0D0, 0x80A0C0, 0x6090A0, 0x404040}};
constexpr uint32_t Control = 0xF0F0F0;  // SystemColors.Control
constexpr uint32_t GridLine = 0xC0C0C0;

const char* Label(int i)
{
    static const char* labels = "123456789ABCDEFGHIJKLMNOPQRSTUV";
    static char one[2];
    one[0] = labels[i - 1];
    one[1] = 0;
    return one;
}

} // namespace

void StripView::clampScroll()
{
    const float content = count() * cellW();
    scroll_ = std::clamp(scroll_, 0.0f, std::max(0.0f, content - rect_.w));
}

void StripView::Scroll(float cells)
{
    scroll_ += cells * cellW();
    clampScroll();
}

void StripView::ScrollTo(float x)
{
    const float content = count() * cellW();
    if (content <= rect_.w)
        return;
    scroll_ = (x / rect_.w) * content - rect_.w / 2;
    clampScroll();
}

int StripView::HitTest(float x) const
{
    const int i = static_cast<int>((x + scroll_) / cellW()) + 1;
    return i >= 1 && i <= count() ? i : 0;
}

void StripView::Draw(gfx::MsdfText& text, const vt::VTM* vtm, int selected, const std::array<bool, 32>& used)
{
    clampScroll();
    const float s = scale_;
    const float cw = cellW();
    const float ch = cellsHeight();
    const int pal = (((background_ >> 16) & 0xFF) + ((background_ >> 8) & 0xFF) + (background_ & 0xFF)) > 0x180 ? 1 : 0;
    auto px = [&](float x, float y, float w, float h, uint32_t c) {
        text.FillRect({x, y, w * s, h * s}, gfx::Color::Rgb(c));
    };

    // the strip's ground, and the scrollbar track under it
    text.FillRect({rect_.x, rect_.y, rect_.w, ch}, gfx::Color::Rgb(background_));
    text.FillRect({rect_.x, rect_.y + ch, rect_.w, rect_.h - ch}, gfx::Color::Rgb(Control));

    std::vector<gfx::MsdfText::Cell> labels;
    const float labelH = 15 * s;
    for (int i = 1; i <= count(); i++) {
        const float x1 = rect_.x + (i - 1) * cw - scroll_;
        if (x1 + cw < rect_.x || x1 > rect_.x + rect_.w)
            continue;
        const float y1 = rect_.y;
        const bool sel = i == selected;
        // the label band
        text.FillRect({x1, y1 + 33 * s, cw, labelH}, gfx::Color::Rgb(sel ? selBackground_ : Control));

        if (kind_ == Kind::Samples) {
            const vt::Sample* smp = vtm ? vtm->Samples[static_cast<size_t>(i)].get() : nullptr;
            if (smp) {
                int masterVol = 0, masterTon = 0, pen = 0;
                const int maxY = 33;
                const float nx = (24 - 21) / 2;
                const int mx = static_cast<int>(nx) + 10;
                for (int y = 0, yy = 0; y < maxY; y++, yy++) {
                    if (yy >= smp->Length) {
                        yy = smp->Loop;
                        pen = 1;
                    }
                    const vt::SampleTick& t = smp->Ticks[static_cast<size_t>(yy)];
                    if (t.Amplitude_Sliding) {
                        if (t.Amplitude_Slide_Up) {
                            if (masterVol < 15)
                                masterVol++;
                        } else if (masterVol > -15) {
                            masterVol--;
                        }
                    }
                    const int amp = std::clamp(t.Amplitude + masterVol, 0, 15);
                    // DrawLine from x to x+amp draws amp+1 pixels
                    px(x1 + (nx + 4) * s, y1 + y * s, static_cast<float>(amp + 1), 1, Cols[pal][pen]);
                    int mt = masterTon + t.AddToTone;
                    if (t.Ton_Accumulation)
                        masterTon += t.AddToTone;
                    mt &= 0xFFF;
                    if (mt > 0x400)
                        mt -= 0x1000;
                    if (mt > 3)
                        mt = ((mt - 3) / 48) + 3;
                    if (mt < -3)
                        mt = ((mt + 3) / 48) - 3;
                    mt = std::clamp(mt, -mx, mx);
                    if (t.Mixer_Ton)
                        px(x1 + (nx + 11 - mt) * s, y1 + y * s, 1, 1, Cols[pal][2]);
                    if (t.Mixer_Noise)
                        px(x1 + (nx + 2) * s, y1 + y * s, 1, 1, 0x40A0FF);
                    if (t.Envelope_Enabled)
                        px(x1 + (nx + 3) * s, y1 + y * s, 1, 1, 0x60FF60);
                }
            }
        } else {
            const vt::Ornament* orn = vtm ? vtm->Ornaments[static_cast<size_t>(i)].get() : nullptr;
            if (orn && (orn->Length > 1 || orn->Offsets[0] != 0)) {
                const float nx = (27 - 25) / 2;
                int yy = 0;
                for (int y = 0; y < 33 / 2; y++) {
                    const int v = orn->Offsets[static_cast<size_t>(yy)];
                    const int note = v % 12;  // C#: the sign follows v
                    const int oct = std::clamp(v / 12, -4, 4);
                    const float ry = y1 + (1 + y * 2) * s;
                    if (oct != 0)
                        px(x1 + (oct > 0 ? nx + 12 : nx + 1) * s, ry, oct > 0 ? 13.0f : 11.0f, 2, OctCol[pal][oct + 4]);
                    px(x1 + (nx + 12 + note) * s, ry, 2, 2, NoteCol[pal][note >= 0 ? note : note + 12]);
                    if (++yy == orn->Length)
                        yy = orn->Loop;
                }
            }
        }

        if (used[static_cast<size_t>(i)])
            px(x1 + cw - 6 * s, y1 + 36 * s, 3, 3, 0xFF0000);
        // grid lines: under the picture, the right edge, the bottom
        text.FillRect({x1, y1 + 33 * s, cw, s}, gfx::Color::Rgb(GridLine));
        text.FillRect({x1 + cw - s, y1, s, ch}, gfx::Color::Rgb(GridLine));
        text.FillRect({x1, y1 + ch - s, cw, s}, gfx::Color::Rgb(GridLine));
        labels.push_back({0, 0, static_cast<unsigned char>(Label(i)[0]), gfx::Color::Rgb(sel ? 0xFFFFFF : 0x000000)});
        // one cell per label: draw each at its own origin
        text.Cells(&labels.back(), 1, x1, y1 + 34 * s, cw, labelH - 2 * s);
    }

    // the scrollbar thumb
    const float content = count() * cw;
    if (content > rect_.w) {
        const float frac = rect_.w / content;
        const float tw = std::max(20 * s, rect_.w * frac);
        const float tx = rect_.x + (scroll_ / (content - rect_.w)) * (rect_.w - tw);
        text.FillRect({tx, rect_.y + ch + 4 * s, tw, rect_.h - ch - 8 * s}, gfx::Color::Rgb(0xC1C1C1));
    }
}

} // namespace editor
