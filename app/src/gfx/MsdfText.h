// Text from multi-channel signed distance fields, drawn with OpenGL.
//
// This is VTX's SDL3Msdf (sources/Adapters/SDL3/GUI/SDL3Msdf.*) moved from
// SDL's GPU renderer to OpenGL 3.3 / ES 3.0: the same atlases
// (resources/MsdfFonts.h, tools/fonts/make_msdf_fonts.py), the same layout
// rules and the same shader, now in GLSL.
//
// A face is a picture of distances rather than of ink: the shader works out
// where the outline falls in the pixel it is filling, so the edge is one
// pixel wide whatever the size, and the pattern editor survives being zoomed.
//
// Two faces are in play. The text face draws the printable characters,
// sized by the height of a capital. The console face draws the box pieces and
// block eighths that live in the low slots (1..0x1C), and those are laid
// across the WHOLE cell, so a box line meets its neighbour exactly.
//
// Besides glyphs it fills plain rectangles (cell grounds, the cursor, the
// selection), in the same draw call, so a whole screen of the pattern editor
// is one batch.
#pragma once

#include "gfx/Gl.h"

#include <cstdint>
#include <vector>

struct MsdfFont;
struct MsdfGlyph;

namespace gfx {

struct Color {
    float r = 1, g = 1, b = 1, a = 1;
    static Color Rgb(uint32_t rgb, float a = 1.0f)
    {
        return {((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f, (rgb & 0xFF) / 255.0f, a};
    }
};

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
};

class MsdfText {
public:
    // One cell of a character grid.
    struct Cell {
        int col, row;
        unsigned char code;
        Color colour;
    };

    // How the text is drawn beyond each cell's colour; one setting for the
    // whole batch (see SDL3Msdf::TextFx). A glow strength of zero costs nothing.
    struct TextFx {
        float glowTintR = 1, glowTintG = 1, glowTintB = 1;
        float glowStrength = 0;  // 0 = off
        float glowWidth = 0.35f; // 0..0.5, how far out the halo reaches
        float opacity = 1;
        int effect = 0;          // 0 ink as given, 1 rainbow, 2 halo breathes
        float rainbowRate = 0.08f;
        float glowHard = 0;      // 0 a soft halo, 1 a stroke round the letter
    };

    MsdfText() = default;
    ~MsdfText();
    MsdfText(const MsdfText&) = delete;
    MsdfText& operator=(const MsdfText&) = delete;

    // Builds the program and the atlases: `face` is one of the faces built
    // into resources/MsdfFonts.h ("orbitron", "firabold", ...); an unknown
    // name falls back to the first. Needs a current GL context.
    bool Init(const char* face);
    void Release();
    bool Ready() const { return program_ != 0; }
    // The faces built in, for a settings list.
    static std::vector<const char*> FaceNames();

    void SetEffects(const TextFx& fx) { fx_ = fx; }
    // The ground the text is drawn on (a stroke is skipped where ink is ground).
    void SetGround(Color c) { ground_ = c; }
    // How much wider than its own proportion to draw a letter (1 = as drawn).
    void SetWiden(float widen) { widen_ = (widen > 0.5f && widen < 2.0f) ? widen : 1.0f; }
    void SetTime(float seconds) { time_ = seconds; }
    // Draw the text face at its own size, `emPx` pixels to the em, on a
    // baseline at its ascender: what a WinForms program drawing the font
    // at a point size gets (the original's editors). 0: VTX's rule, the
    // capital sized to 7/9 of the cell.
    void SetNaturalSize(float emPx) { naturalEm_ = emPx; }
    // The text face's advance and line height, in em, for sizing cells.
    float FaceAdvance() const;
    float FaceLineHeight() const;

    // Starts a batch for a framebuffer of this size in pixels (y down).
    void Begin(int viewportW, int viewportH);
    // A filled rectangle.
    void FillRect(const Rect& r, Color c);
    // Cells of a grid of cellW x cellH placed at origin.
    void Cells(const Cell* cells, int count, float originX, float originY, float cellW, float cellH);
    // A line of text, one cell per character.
    void Text(const char* text, float x, float y, float cellW, float cellH, Color colour);
    // Draws everything since Begin.
    void End();

private:
    struct Face {
        const MsdfFont* font = nullptr;
        GLuint atlas = 0;
        float capHeight = 0;  // em, measured off 'H'
    };
    struct Vertex {
        float x, y, u, v;
        float r, g, b, a;
        float mode;  // 0 glyph, 1 solid
    };
    struct Batch {
        const Face* face;
        size_t first;  // index into indices_
        size_t count;
    };

    bool loadFace(const char* name, Face& face);
    void releaseFace(Face& face);
    const MsdfGlyph* find(const Face& face, unsigned char code) const;
    void addQuad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, Color c, float mode);
    void addFace(const Face& face, const Cell* cells, int count, float ox, float oy, float cellW, float cellH, bool fill);
    void mark(const Face* face);

    Face text_;
    Face console_;
    TextFx fx_;
    Color ground_{0, 0, 0, 1};
    float widen_ = 1.0f;
    float time_ = 0.0f;
    float naturalEm_ = 0.0f;
    GLuint program_ = 0;
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLuint ibo_ = 0;
    GLint uViewport_ = -1, uUnitRange_ = -1, uTime_ = -1, uGlowTint_ = -1, uGlowStrength_ = -1,
          uGlowWidth_ = -1, uOpacity_ = -1, uEffect_ = -1, uRainbowRate_ = -1, uGlowHard_ = -1,
          uGround_ = -1, uAtlas_ = -1;
    int viewportW_ = 0, viewportH_ = 0;
    std::vector<Vertex> vertices_;
    std::vector<uint32_t> indices_;
    std::vector<Batch> batches_;
    std::vector<Cell> line_;
};

} // namespace gfx
