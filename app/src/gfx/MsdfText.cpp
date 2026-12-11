#include "gfx/MsdfText.h"

#include <SDL3/SDL.h>

#include <cstring>

// the only place the distance fields are compiled in
#include "MsdfFonts.h"

namespace gfx {

namespace {

// a cell's height to its width, for the letter-keeps-its-shape rule: 9 to 12
constexpr float CellShape = 0.75f;
// the tracker's own glyphs were seven pixels of a nine pixel cell, and every
// layout is built around that
constexpr float CapRows = 7.0f / 9.0f;

const char* VertexShader = R"(
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in vec4 a_color;
layout(location = 3) in float a_mode;
uniform vec2 u_viewport;
out vec2 v_uv;
out vec4 v_color;
out float v_mode;
void main() {
    v_uv = a_uv;
    v_color = a_color;
    v_mode = a_mode;
    vec2 ndc = (a_pos / u_viewport) * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
}
)";

// The HLSL of VTX's msdf.frag.hlsl, in GLSL; see that file for why each part
// is the way it is. v_mode 1 is a solid fill, which skips the field.
const char* FragmentShader = R"(
in vec2 v_uv;
in vec4 v_color;
in float v_mode;
out vec4 o_color;
uniform sampler2D u_atlas;
uniform vec2 u_unit_range;
uniform float u_time;
uniform vec3 u_glow_tint;
uniform float u_glow_strength;
uniform float u_glow_width;
uniform float u_opacity;
uniform float u_effect;
uniform float u_rainbow_rate;
uniform float u_glow_hard;
uniform vec3 u_ground;

float median3(vec3 c) { return max(min(c.r, c.g), min(max(c.r, c.g), c.b)); }

vec3 hue3(float h) {
    float x = fract(h) * 6.0;
    return clamp(vec3(abs(x - 3.0) - 1.0, 2.0 - abs(x - 2.0), 2.0 - abs(x - 4.0)), 0.0, 1.0);
}

void main() {
    if (v_mode > 0.5) {
        o_color = vec4(v_color.rgb * v_color.a, v_color.a);
        return;
    }
    vec3 field = texture(u_atlas, v_uv).rgb;
    float distance = median3(field) - 0.5;
    vec2 texels_per_px = vec2(1.0) / fwidth(v_uv);
    float px_range = max(0.5 * dot(u_unit_range, texels_per_px), 1.0);
    float coverage = clamp(px_range * distance + 0.5, 0.0, 1.0);

    vec3 ink = v_color.rgb;
    float glow_beat = 1.0;
    if (u_effect >= 1.5) {
        glow_beat = 0.40 + 0.60 * (0.5 + 0.5 * sin(u_time * 3.0));
    } else if (u_effect >= 0.5) {
        ink = hue3(gl_FragCoord.x * 0.0016 + u_time * u_rainbow_rate);
    }

    float text_a = v_color.a * coverage * u_opacity;
    vec3 rgb = ink;

    if (u_glow_strength > 0.0) {
        float reach = clamp(1.0 + distance / max(u_glow_width, 0.0001), 0.0, 1.0);
        float halo = mix(reach * reach, smoothstep(0.0, 0.28, reach), u_glow_hard);
        float off_ground = length(v_color.rgb - u_ground);
        float suits = mix(1.0, smoothstep(0.02, 0.10, off_ground), u_glow_hard);
        float glow_a = halo * (1.0 - coverage) * u_glow_strength * glow_beat * u_opacity * suits;
        vec3 halo_rgb = ink * u_glow_tint;
        float out_a = text_a + glow_a * (1.0 - text_a);
        if (out_a > 0.0)
            rgb = (ink * text_a + halo_rgb * glow_a * (1.0 - text_a)) / out_a;
        text_a = out_a;
    }
    // premultiplied, so the batch blends with ONE, ONE_MINUS_SRC_ALPHA
    o_color = vec4(rgb * text_a, text_a);
}
)";

} // namespace

MsdfText::~MsdfText() { Release(); }

std::vector<const char*> MsdfText::FaceNames()
{
    std::vector<const char*> names;
    for (const MsdfFont& f : embeddedMsdfFonts)
        if (std::strcmp(f.name, "console") != 0)
            names.push_back(f.name);
    return names;
}

void MsdfText::releaseFace(Face& face)
{
    if (face.atlas)
        glDeleteTextures(1, &face.atlas);
    face = Face{};
}

void MsdfText::Release()
{
    releaseFace(text_);
    releaseFace(console_);
    if (program_)
        glDeleteProgram(program_);
    if (vbo_)
        glDeleteBuffers(1, &vbo_);
    if (ibo_)
        glDeleteBuffers(1, &ibo_);
    if (vao_)
        glDeleteVertexArrays(1, &vao_);
    program_ = vao_ = vbo_ = ibo_ = 0;
}

bool MsdfText::loadFace(const char* name, Face& face)
{
    releaseFace(face);
    for (const MsdfFont& f : embeddedMsdfFonts) {
        if (std::strcmp(f.name, name) == 0) {
            face.font = &f;
            break;
        }
    }
    if (!face.font)
        return false;

    SDL_IOStream* io = SDL_IOFromConstMem(face.font->png, face.font->size);
    SDL_Surface* picture = io ? SDL_LoadPNG_IO(io, true) : nullptr;
    if (!picture) {
        SDL_Log("msdf %s: %s", name, SDL_GetError());
        face.font = nullptr;
        return false;
    }
    SDL_Surface* rgba = SDL_ConvertSurface(picture, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(picture);
    if (!rgba) {
        face.font = nullptr;
        return false;
    }

    glGenTextures(1, &face.atlas);
    glBindTexture(GL_TEXTURE_2D, face.atlas);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    // The rows are packed unless SDL padded them; RGBA32 rows are always a
    // multiple of four bytes, so the pitch is width * 4.
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, rgba->w, rgba->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba->pixels);
    // read smoothly between texels: that is where the sub-pixel outline comes from
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    SDL_DestroySurface(rgba);

    // The height of a capital, in em, with msdf-atlas-gen's padding taken off
    // the glyph's plane box (see SDL3Msdf::loadFace for the whole story).
    const MsdfGlyph* cap = find(face, 'H');
    if (cap && cap->planeRight > cap->planeLeft && cap->atlasRight > cap->atlasLeft) {
        float pxPerEm = (cap->atlasRight - cap->atlasLeft) / (cap->planeRight - cap->planeLeft);
        float pad = pxPerEm > 0 ? (face.font->distanceRange * 0.5f) / pxPerEm : 0.0f;
        face.capHeight = -cap->planeTop - pad;
    }
    return true;
}

bool MsdfText::Init(const char* face)
{
    Release();
    program_ = gl::MakeProgram(VertexShader, FragmentShader);
    if (!program_)
        return false;
    uViewport_ = glGetUniformLocation(program_, "u_viewport");
    uUnitRange_ = glGetUniformLocation(program_, "u_unit_range");
    uTime_ = glGetUniformLocation(program_, "u_time");
    uGlowTint_ = glGetUniformLocation(program_, "u_glow_tint");
    uGlowStrength_ = glGetUniformLocation(program_, "u_glow_strength");
    uGlowWidth_ = glGetUniformLocation(program_, "u_glow_width");
    uOpacity_ = glGetUniformLocation(program_, "u_opacity");
    uEffect_ = glGetUniformLocation(program_, "u_effect");
    uRainbowRate_ = glGetUniformLocation(program_, "u_rainbow_rate");
    uGlowHard_ = glGetUniformLocation(program_, "u_glow_hard");
    uGround_ = glGetUniformLocation(program_, "u_ground");
    uAtlas_ = glGetUniformLocation(program_, "u_atlas");

    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glGenBuffers(1, &ibo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    const GLsizei stride = sizeof(Vertex);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex, x)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex, u)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex, r)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex, mode)));
    glBindVertexArray(0);

    if (!face || !loadFace(face, text_)) {
        // a face from an older config, or one dropped from the set
        if (!loadFace(embeddedMsdfFonts[0].name, text_)) {
            Release();
            return false;
        }
    }
    // not fatal: without it the box pieces are simply not drawn
    loadFace("console", console_);
    return true;
}

const MsdfGlyph* MsdfText::find(const Face& face, unsigned char code) const
{
    if (!face.font)
        return nullptr;
    for (int g = 0; g < face.font->glyphCount; g++)
        if (face.font->glyphs[g].code == code)
            return &face.font->glyphs[g];
    return nullptr;
}

float MsdfText::FaceAdvance() const
{
    const MsdfGlyph* g = find(text_, '0');
    return g && g->advance > 0 ? g->advance : 0.55f;
}

float MsdfText::FaceLineHeight() const { return text_.font ? text_.font->lineHeight : 1.17f; }

void MsdfText::Begin(int viewportW, int viewportH)
{
    viewportW_ = viewportW;
    viewportH_ = viewportH;
    vertices_.clear();
    indices_.clear();
    batches_.clear();
}

void MsdfText::mark(const Face* face)
{
    if (batches_.empty() || (face && batches_.back().face != face)) {
        // a solid fill can ride on whatever batch is open
        batches_.push_back({face ? face : &text_, indices_.size(), 0});
    }
}

void MsdfText::addQuad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, Color c,
                       float mode)
{
    uint32_t base = static_cast<uint32_t>(vertices_.size());
    vertices_.push_back({x0, y0, u0, v0, c.r, c.g, c.b, c.a, mode});
    vertices_.push_back({x1, y0, u1, v0, c.r, c.g, c.b, c.a, mode});
    vertices_.push_back({x1, y1, u1, v1, c.r, c.g, c.b, c.a, mode});
    vertices_.push_back({x0, y1, u0, v1, c.r, c.g, c.b, c.a, mode});
    for (uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u})
        indices_.push_back(base + i);
    batches_.back().count += 6;
}

void MsdfText::FillRect(const Rect& r, Color c)
{
    mark(nullptr);
    addQuad(r.x, r.y, r.x + r.w, r.y + r.h, 0, 0, 0, 0, c, 1.0f);
}

void MsdfText::addFace(const Face& face, const Cell* cells, int count, float ox, float oy, float cellW, float cellH,
                       bool fill)
{
    if (!face.font || !face.atlas)
        return;
    float perEmX, perEmY, baseline;
    if (fill) {
        // a box piece reaches the edges of its cell, so the line carries on
        float advance = face.font->glyphs[0].advance;
        if (advance <= 0)
            advance = 0.6f;
        perEmX = cellW / advance;
        perEmY = cellH / face.font->lineHeight;
        baseline = -face.font->ascender * perEmY;
    } else if (naturalEm_ > 0) {
        // the font at its size, the line's ascent on top, the line centred
        // in the cell
        perEmX = perEmY = naturalEm_;
        const float lineH = face.font->lineHeight * naturalEm_;
        baseline = (cellH - lineH) / 2 - face.font->ascender * naturalEm_;
    } else {
        // text is sized by its capital; a cell taller than the screen's own
        // shape sizes the letter by its width and centres it
        float textH = cellH;
        if (cellH > cellW * CellShape + 1.0f)
            textH = cellW * CellShape;
        float top = (cellH - textH) / 2;
        perEmX = perEmY = face.capHeight > 0 ? (CapRows * textH) / face.capHeight : textH / face.font->lineHeight;
        perEmX *= widen_;
        baseline = top + CapRows * textH;
    }
    const float atlasW = static_cast<float>(face.font->width);
    const float atlasH = static_cast<float>(face.font->height);

    bool any = false;
    for (int i = 0; i < count; i++) {
        const Cell& cell = cells[i];
        const MsdfGlyph* glyph = find(face, cell.code);
        if (!glyph || glyph->atlasRight <= glyph->atlasLeft)
            continue;
        if (!any) {
            mark(&face);
            any = true;
        }
        float x = ox + cell.col * cellW;
        if (!fill)
            x += (cellW - glyph->advance * perEmX) * 0.5f;
        float y = oy + cell.row * cellH + baseline;
        addQuad(x + glyph->planeLeft * perEmX, y + glyph->planeTop * perEmY, x + glyph->planeRight * perEmX,
                y + glyph->planeBottom * perEmY, glyph->atlasLeft / atlasW, glyph->atlasTop / atlasH,
                glyph->atlasRight / atlasW, glyph->atlasBottom / atlasH, cell.colour, 0.0f);
    }
}

void MsdfText::Cells(const Cell* cells, int count, float originX, float originY, float cellW, float cellH)
{
    // the low slots first, so a letter drawn over a box wins
    addFace(console_, cells, count, originX, originY, cellW, cellH, true);
    addFace(text_, cells, count, originX, originY, cellW, cellH, false);
}

void MsdfText::Text(const char* text, float x, float y, float cellW, float cellH, Color colour)
{
    line_.clear();
    for (int i = 0; text[i]; i++)
        line_.push_back({i, 0, static_cast<unsigned char>(text[i]), colour});
    if (!line_.empty())
        Cells(line_.data(), static_cast<int>(line_.size()), x, y, cellW, cellH);
}

void MsdfText::End()
{
    if (!program_ || indices_.empty())
        return;
    glUseProgram(program_);
    glUniform2f(uViewport_, static_cast<float>(viewportW_), static_cast<float>(viewportH_));
    glUniform1f(uTime_, time_);
    glUniform3f(uGlowTint_, fx_.glowTintR, fx_.glowTintG, fx_.glowTintB);
    glUniform1f(uGlowStrength_, fx_.glowStrength);
    glUniform1f(uGlowWidth_, fx_.glowWidth);
    glUniform1f(uOpacity_, fx_.opacity);
    glUniform1f(uEffect_, static_cast<float>(fx_.effect));
    glUniform1f(uRainbowRate_, fx_.rainbowRate);
    glUniform1f(uGlowHard_, fx_.glowHard);
    glUniform3f(uGround_, ground_.r, ground_.g, ground_.b);
    glUniform1i(uAtlas_, 0);

    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices_.size() * sizeof(Vertex)), vertices_.data(),
                 GL_STREAM_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices_.size() * sizeof(uint32_t)),
                 indices_.data(), GL_STREAM_DRAW);
    glActiveTexture(GL_TEXTURE0);
    for (const Batch& b : batches_) {
        if (!b.count)
            continue;
        const Face& face = *b.face;
        if (face.font) {
            glUniform2f(uUnitRange_, face.font->distanceRange / static_cast<float>(face.font->width),
                        face.font->distanceRange / static_cast<float>(face.font->height));
        }
        glBindTexture(GL_TEXTURE_2D, face.atlas);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(b.count), GL_UNSIGNED_INT,
                       reinterpret_cast<void*>(b.first * sizeof(uint32_t)));
    }
    glBindVertexArray(0);
}

} // namespace gfx
