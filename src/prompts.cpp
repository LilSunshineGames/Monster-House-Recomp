// The game's button icons as what is played with: keys and mouse buttons, or the buttons of
// another controller than its own. They
// are all in one texture, its font's, each in a place of its own; the turning stick that asks
// for a way out of somebody's grip is four more. What is drawn over them here is drawn from
// scratch (gx::render_set_paint), larger than the originals, with the keys as they are set.
#include "gx/overlay_font.h"
#include "gx/render_gl.h"
#include "menu_game.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace {
constexpr uint64_t kFont = 0xF07DA8A110F318DFull;
constexpr uint64_t kSpin[4] = {0x607C2D3AEEF28920ull, 0x09C8E51DF222E313ull, 0x232355278070BA6Dull, 0xD0F59AF34F21822Cull};
constexpr int kScale = 4;   // of the pictures here to the game's

struct Color { float r, g, b; };
constexpr Color kDark{0.10f, 0.10f, 0.12f}, kFace{0.93f, 0.93f, 0.95f}, kSide{0.60f, 0.60f, 0.65f}, kLit{1.0f, 0.72f, 0.20f}, kLitSide{0.78f, 0.48f, 0.08f};

const std::vector<uint8_t>& font() {
    static const std::vector<uint8_t> px = [] {
        std::vector<uint8_t> v;
        v.reserve(kFontW * kFontH);
        for (uint8_t r : kFontRuns) v.insert(v.end(), (r & 15) + 1, (uint8_t)((r >> 4) * 17));
        v.resize(kFontW * kFontH);
        return v;
    }();
    return px;
}

// Draws in the texture's own units, whatever size the picture has.
class Canvas {
public:
    Canvas(int w, int h) : w_(w * kScale), h_(h * kScale), px_((size_t)w_ * h_) {}
    uint32_t* at(int x, int y) { return &px_[(size_t)y * w_ + x]; }
    int w() const { return w_; }
    int h() const { return h_; }
    std::vector<uint32_t> take() { return std::move(px_); }

    void clear(float x, float y, float w, float h) {
        for (int j = (int)(y * kScale); j < (int)((y + h) * kScale); j++)
            for (int i = (int)(x * kScale); i < (int)((x + w) * kScale); i++) *at(i, j) = 0;
    }
    // Fills where `inside` (a distance, positive within) is, with an edge a pixel soft.
    template <class F> void fill(float x0, float y0, float x1, float y1, Color c, F inside) {
        const int l = std::max(0, (int)floorf(x0 * kScale) - 1), r = std::min(w_, (int)ceilf(x1 * kScale) + 1);
        const int t = std::max(0, (int)floorf(y0 * kScale) - 1), b = std::min(h_, (int)ceilf(y1 * kScale) + 1);
        for (int j = t; j < b; j++)
            for (int i = l; i < r; i++)
                blend(i, j, c, std::clamp(inside((i + 0.5f) / kScale, (j + 0.5f) / kScale) * kScale + 0.5f, 0.0f, 1.0f));
    }
    static float box(float x, float y, float x0, float y0, float x1, float y1, float r) {
        const float dx = fabsf(x - (x0 + x1) / 2) - (x1 - x0) / 2 + r, dy = fabsf(y - (y0 + y1) / 2) - (y1 - y0) / 2 + r;
        return r - hypotf(std::max(dx, 0.0f), std::max(dy, 0.0f)) - std::min(std::max(dx, dy), 0.0f);
    }
    void round_box(float x0, float y0, float x1, float y1, float r, Color c) {
        fill(x0, y0, x1, y1, c, [=](float x, float y) { return box(x, y, x0, y0, x1, y1, r); });
    }
    // Pointing up, down, left or right (0 to 3), `s` from its middle to its point.
    void arrow(float cx, float cy, float s, int way, Color c) {
        fill(cx - s, cy - s, cx + s, cy + s, c, [=](float x, float y) {
            const float u = way == 0 ? cy - y : way == 1 ? y - cy : way == 2 ? cx - x : x - cx, v = way < 2 ? x - cx : y - cy;
            return std::min(u + s * 0.6f, (s - u - fabsf(v) * 1.6f) * 0.53f);
        });
    }
    static float width(const std::string& s) {
        float w = 0;
        for (char ch : s) w += glyph(ch).advance;
        return w / kFontSize;
    }
    // With the middle of a capital letter at cx, cy; `size` in the same units.
    void text(float cx, float cy, float size, const std::string& s, Color c) {
        const float k = size / kFontSize, top = cy - (kFontAscent - 14.6f) * k;
        float x = cx - width(s) * size / 2;
        for (char ch : s) {
            const FontGlyph& g = glyph(ch);
            const float left = x - 2 * k;
            for (int j = std::max(0, (int)(top * kScale)); j < std::min(h_, (int)((top + kFontLine * k) * kScale) + 1); j++)
                for (int i = std::max(0, (int)(left * kScale)); i < std::min(w_, (int)((left + g.w * k) * kScale) + 1); i++) {
                    float a = 0;   // the mean of 4x4 points, as the letters are made smaller here
                    for (int q = 0; q < 16; q++)
                        a += sample(g, ((i + (q % 4 + 0.5f) / 4) / kScale - left) / k, ((j + (q / 4 + 0.5f) / 4) / kScale - top) / k);
                    blend(i, j, c, a / 16);
                }
            x += g.advance * k;
        }
    }

private:
    static const FontGlyph& glyph(char ch) { return kFontGlyphs[ch >= 32 && ch < 127 ? ch - 32 : '?' - 32]; }
    static float sample(const FontGlyph& g, float u, float v) {
        const float fu = u - 0.5f, fv = v - 0.5f;
        const int x = (int)floorf(fu), y = (int)floorf(fv);
        auto at = [&](int i, int j) {
            return i < 0 || j < 0 || i >= g.w || j >= kFontLine || g.y + j >= kFontH ? 0.0f : font()[(size_t)(g.y + j) * kFontW + g.x + i] / 255.0f;
        };
        const float a = fu - x, b = fv - y;
        return (at(x, y) * (1 - a) + at(x + 1, y) * a) * (1 - b) + (at(x, y + 1) * (1 - a) + at(x + 1, y + 1) * a) * b;
    }
    void blend(int i, int j, Color c, float a) {
        if (a <= 0) return;
        uint32_t& p = *at(i, j);
        const float da = (p >> 24) / 255.0f, oa = a + da * (1 - a);
        auto mix = [&](float s, int shift) {
            const float d = (p >> shift & 255) / 255.0f;
            return (uint32_t)(std::clamp((s * a + d * da * (1 - a)) / oa, 0.0f, 1.0f) * 255 + 0.5f) << shift;
        };
        p = mix(c.r, 0) | mix(c.g, 8) | mix(c.b, 16) | (uint32_t)(oa * 255 + 0.5f) << 24;
    }
    int w_, h_;
    std::vector<uint32_t> px_;
};

struct Rect { float x, y, w, h; };

// A key of its own size in the middle of `r`, as wide as its name needs.
void key(Canvas& c, Rect r, const std::string& name, bool lit = false, bool down = false) {
    static const char* const kArrow[4] = {"Up", "Down", "Left", "Right"};
    int way = -1;
    for (int i = 0; i < 4; i++) if (name == kArrow[i]) way = i;
    const bool one = name.size() < 2 || way >= 0;
    const float h = one ? std::min(r.w, r.h) : std::min(r.h, r.w * 0.68f), w = one ? h : r.w;
    const float x0 = r.x + (r.w - w) / 2, y0 = r.y + (r.h - h) / 2, x1 = x0 + w, y1 = y0 + h;
    const float rim = std::max(0.5f, h * 0.05f), lip = h * (down ? 0.04f : 0.13f), sink = h * (down ? 0.09f : 0.0f), round = h * 0.2f;
    c.round_box(x0, y0 + sink, x1, y1, round, kDark);
    c.round_box(x0 + rim, y0 + sink + rim, x1 - rim, y1 - rim, round - rim, lit ? kLitSide : kSide);
    c.round_box(x0 + rim, y0 + sink + rim, x1 - rim, y1 - rim - lip, round - rim, lit ? kLit : kFace);
    const float cx = (x0 + x1) / 2, cy = (y0 + sink + y1 - lip) / 2;
    if (way >= 0) c.arrow(cx, cy, h * 0.27f, way, kDark);
    else c.text(cx, cy, std::min(h * 0.68f, (w - 2 * rim - h * 0.14f) / Canvas::width(name)), name, kDark);
}

// A mouse with one of its buttons (0 left, 1 right, 2 the wheel, -1 none) lit.
void mouse(Canvas& c, Rect r, int button) {
    const float h = std::min(r.h, r.w / 0.66f), w = h * 0.66f, x0 = r.x + (r.w - w) / 2, y0 = r.y + (r.h - h) / 2;
    const float rim = std::max(0.6f, h * 0.05f), x1 = x0 + w, y1 = y0 + h, cx = (x0 + x1) / 2, cut = y0 + h * 0.44f, round = w * 0.48f;
    c.round_box(x0, y0, x1, y1, round, kDark);
    auto body = [=](float x, float y) { return Canvas::box(x, y, x0 + rim, y0 + rim, x1 - rim, y1 - rim, round - rim); };
    c.fill(x0, y0, x1, y1, kFace, [=](float x, float y) { return std::min(body(x, y), y - cut - rim / 2); });
    for (int side = 0; side < 2; side++)
        c.fill(x0, y0, x1, cut, button == side ? kLit : kFace, [=](float x, float y) {
            return std::min({body(x, y), cut - rim / 2 - y, (side ? x - cx : cx - x) - rim / 2});
        });
    const float ww = w * 0.13f, wy = y0 + h * 0.13f, wh = h * 0.2f;
    c.round_box(cx - ww - rim * 0.7f, wy - rim * 0.7f, cx + ww + rim * 0.7f, wy + wh + rim * 0.7f, ww + rim * 0.7f, kDark);
    c.round_box(cx - ww, wy, cx + ww, wy + wh, ww, button == 2 ? kLit : kSide);
}

// ---- A controller's ----
Color ink_of(Prompts::Style style, int button) {
    static constexpr Color kXbox[4] = {{0.42f, 0.80f, 0.30f}, {0.95f, 0.33f, 0.27f}, {0.32f, 0.62f, 0.96f}, {0.98f, 0.80f, 0.20f}};
    static constexpr Color kPlay[4] = {{0.50f, 0.72f, 0.95f}, {0.96f, 0.38f, 0.42f}, {0.94f, 0.56f, 0.80f}, {0.33f, 0.82f, 0.66f}};
    if (button < 0 || button > 3 || style == Prompts::Switch) return kFace;
    return style == Prompts::Xbox ? kXbox[button] : kPlay[button];
}
constexpr Color kPadFace{0.17f, 0.17f, 0.20f}, kPadRing{0.72f, 0.72f, 0.76f};
void disc(Canvas& c, float cx, float cy, float r, Color face, Color ring, float rim) {
    c.round_box(cx - r, cy - r, cx + r, cy + r, r, kDark);
    c.round_box(cx - r + rim * 0.5f, cy - r + rim * 0.5f, cx + r - rim * 0.5f, cy + r - rim * 0.5f, r - rim * 0.5f, ring);
    c.round_box(cx - r + rim * 1.5f, cy - r + rim * 1.5f, cx + r - rim * 1.5f, cy + r - rim * 1.5f, r - rim * 1.5f, face);
}
// PlayStation's four: cross, circle, square and triangle, as SDL numbers them.
void shape(Canvas& c, float cx, float cy, float r, int which, Color ink) {
    const float t = r * 0.17f;   // half a stroke
    c.fill(cx - r, cy - r, cx + r, cy + r, ink, [=](float x, float y) {
        const float u = x - cx, v = y - cy;
        if (which == 0) {
            const float a = fabsf(u + v) * 0.7071f, b = fabsf(u - v) * 0.7071f;
            return std::max(std::min(t - a, r * 1.05f - b), std::min(t - b, r * 1.05f - a));
        }
        if (which == 1) return t - fabsf(hypotf(u, v) - r * 0.82f);
        if (which == 2) return t - fabsf(std::max(fabsf(u), fabsf(v)) - r * 0.70f);
        const float w = v - r * 0.12f;   // the distance out of a triangle with its middle here
        return t - fabsf(std::max(w, fabsf(u) * 0.866f - w * 0.5f) - r * 0.45f);
    });
}
// One of SDL's buttons, 100 and 101 being the triggers.
void pad_button(Canvas& c, Rect r, int button, Prompts::Style style) {
    const float cx = r.x + r.w / 2, cy = r.y + r.h / 2, d = std::min(r.w, r.h), rim = std::max(0.45f, d * 0.045f);
    const bool play = style == Prompts::PlayStation, ns = style == Prompts::Switch;
    if (button >= 0 && button < 4) {
        disc(c, cx, cy, d / 2, kPadFace, kPadRing, rim);
        if (play) shape(c, cx, cy, d * 0.29f, button, ink_of(style, button));
        else c.text(cx, cy, d * 0.74f, std::string(1, "ABXY"[button]), ink_of(style, button));
        return;
    }
    if (button == 6) {   // Start: a plus on a Switch, three lines on the others
        disc(c, cx, cy, d / 2, kPadFace, kPadRing, rim);
        const float l = d * 0.24f, t = d * 0.055f;
        if (ns) {
            c.round_box(cx - l, cy - t * 1.4f, cx + l, cy + t * 1.4f, t * 0.5f, kFace);
            c.round_box(cx - t * 1.4f, cy - l, cx + t * 1.4f, cy + l, t * 0.5f, kFace);
        } else {
            for (int i = -1; i <= 1; i++) c.round_box(cx - l, cy + i * d * 0.17f - t, cx + l, cy + i * d * 0.17f + t, t * 0.5f, kFace);
        }
        return;
    }
    std::string name = "-";
    const char* const kNames[6][3] = {{"LB", "L1", "L"}, {"RB", "R1", "R"}, {"LT", "L2", "ZL"}, {"RT", "R2", "ZR"}, {"LS", "L3", "LS"}, {"RS", "R3", "RS"}};
    const int row = button == 9 ? 0 : button == 10 ? 1 : button == 100 ? 2 : button == 101 ? 3 : button == 7 ? 4 : button == 8 ? 5 : -1;
    if (row >= 0) name = kNames[row][play ? 1 : ns ? 2 : 0];
    if (row >= 4) {
        disc(c, cx, cy, d / 2, kPadFace, kPadRing, rim);
        c.text(cx, cy, d * 0.42f, name, kFace);
        return;
    }
    // The ones along its edge: a trigger is rounder on top than a shoulder button.
    const float h = std::min(r.h, r.w * 0.62f), w = std::min(r.w, h * 2.0f), x0 = cx - w / 2, y0 = cy - h / 2, x1 = x0 + w, y1 = y0 + h;
    auto body = [&](float in, Color col) {
        const float top = h * (row >= 2 ? 0.48f : 0.3f), foot = h * 0.14f;
        c.fill(x0, y0, x1, y1, col, [=](float x, float y) {
            return Canvas::box(x, y, x0 + in, y0 + in, x1 - in, y1 - in, std::max(0.1f, (y < cy ? top : foot) - in));
        });
    };
    body(0, kDark);
    body(rim * 0.5f, kPadRing);
    body(rim * 1.5f, kPadFace);
    c.text(cx, cy + h * 0.02f, std::min(h * 0.74f, w * 0.72f / Canvas::width(name)), name, kFace);
}
void pad_stick(Canvas& c, float cx, float cy, float r, bool right) {
    disc(c, cx, cy, r, kPadFace, kPadRing, std::max(0.45f, r * 0.09f));
    c.round_box(cx - r * 0.66f, cy - r * 0.66f, cx + r * 0.66f, cy + r * 0.66f, r * 0.66f, {0.32f, 0.32f, 0.37f});
    c.text(cx, cy, r * 1.05f, right ? "R" : "L", kFace);
}

// Four keys as they lie on the keyboard: up, down, left, right.
void four(Canvas& c, Rect r, const std::string* k) {
    const float w = r.w / 3, h = std::min(w, r.h / 2), y = r.y + (r.h - 2 * h) / 2, gap = 0.25f;
    auto one = [&](float x, float yy, const std::string& n) { key(c, {x + gap, yy + gap, w - 2 * gap, h - 2 * gap}, n); };
    one(r.x + w, y, k[0]);
    one(r.x, y + h, k[2]);
    one(r.x + w, y + h, k[1]);
    one(r.x + 2 * w, y + h, k[3]);
}

gx::Painted paint_font(const Prompts& p, uint32_t w, uint32_t h, const std::vector<uint32_t>& own) {
    Canvas c((int)w, (int)h);
    // The letters, enlarged the way the screen would have done it.
    auto texel = [&](int x, int y) { return own[(size_t)std::clamp(y, 0, (int)h - 1) * w + std::clamp(x, 0, (int)w - 1)]; };
    for (int j = 0; j < c.h(); j++)
        for (int i = 0; i < c.w(); i++) {
            const float u = (i + 0.5f) / kScale - 0.5f, v = (j + 0.5f) / kScale - 0.5f;
            const int x = (int)floorf(u), y = (int)floorf(v);
            const float fx = u - x, fy = v - y;
            const uint32_t t[4] = {texel(x, y), texel(x + 1, y), texel(x, y + 1), texel(x + 1, y + 1)};
            uint32_t o = 0;
            for (int s = 0; s < 32; s += 8) {
                const float a = (t[0] >> s & 255) * (1 - fx) + (t[1] >> s & 255) * fx, b = (t[2] >> s & 255) * (1 - fx) + (t[3] >> s & 255) * fx;
                o |= (uint32_t)(a * (1 - fy) + b * fy + 0.5f) << s;
            }
            *c.at(i, j) = o;
        }
    // Where the icons are. A mouse button is shown where one does it and there is room to draw it.
    static const struct { int what; Rect at; } kButtons[] = {
        {KeyA, {143, 228, 28, 28}}, {KeyB, {78, 198, 25, 25}}, {KeyX, {106, 227, 17, 29}}, {KeyY, {209, 71, 29, 17}},
        {KeyZ, {149, 39, 24, 13}}, {KeyR, {0, 25, 29, 12}}, {KeyL, {30, 25, 29, 12}}, {KeyR, {60, 25, 29, 12}},
        {KeyR, {90, 25, 29, 12}}, {KeyL, {120, 25, 29, 12}}, {KeyL, {79, 38, 31, 14}}, {KeyStart, {227, 27, 9, 10}}, {KeyStart, {207, 40, 12, 12}},
    };
    for (const auto& b : kButtons) {
        c.clear(b.at.x, b.at.y, b.at.w, b.at.h);
        if (!p.keys) pad_button(c, b.at, p.pad[b.what], p.style);
        else if (b.what < 8 && p.mouse[b.what] >= 0 && b.at.h >= 20) mouse(c, b.at, p.mouse[b.what]);
        else key(c, b.at, p.key[b.what]);
    }
    // The stick, and the C stick: all ways, up and down, to the sides, and by itself.
    for (int s = 0; s < 2; s++) {
        const std::string* k = &p.key[s ? KeyCUp : KeyUp];
        static const Rect kAll[2] = {{73, 224, 32, 32}, {40, 224, 32, 32}}, kTall[2] = {{20, 224, 19, 32}, {0, 224, 19, 32}},
                          kWide[2] = {{0, 70, 32, 18}, {105, 108, 32, 19}}, kAlone[2] = {{213, 89, 32, 18}, {85, 108, 19, 19}};
        for (const Rect* r : {&kAll[s], &kTall[s], &kWide[s], &kAlone[s]}) c.clear(r->x, r->y, r->w, r->h);
        const Rect a = kAll[s], t = kTall[s], w2 = kWide[s];
        if (!p.keys || (s && p.look)) {   // looking round is the mouse's
            const Rect l = kAlone[s];
            if (p.keys) {
                mouse(c, {a.x + 7, a.y + 7, 18, 18}, -1);
                mouse(c, {t.x, t.y + 7, 19, 18}, -1);
                mouse(c, {w2.x + 7, w2.y, 18, 19}, -1);
                mouse(c, l, -1);
            } else {
                pad_stick(c, a.x + 16, a.y + 16, 9.5f, s);
                pad_stick(c, t.x + t.w / 2, t.y + 16, 9.3f, s);
                pad_stick(c, w2.x + 16, w2.y + w2.h / 2, 9.0f, s);
                pad_stick(c, l.x + l.w / 2, l.y + l.h / 2, 9.0f, s);
            }
            for (int way = 0; way < 4; way++) {
                const float dx = way == 2 ? -13.5f : way == 3 ? 13.5f : 0, dy = way == 0 ? -13.0f : way == 1 ? 13.0f : 0;
                c.arrow(a.x + 16 + dx, a.y + 16 + dy, 2.4f, way, kFace);
                if (way < 2) c.arrow(t.x + 9.5f, t.y + 16 + dy, 2.4f, way, kFace);
                else c.arrow(w2.x + 16 + dx, w2.y + 9.5f, 2.4f, way, kFace);
            }
            continue;
        }
        four(c, a, k);
        key(c, {t.x + 1.75f, t.y + 0.25f, 15.5f, 15.5f}, k[0]);
        key(c, {t.x + 1.75f, t.y + 16.25f, 15.5f, 15.5f}, k[1]);
        key(c, {w2.x + 0.25f, w2.y + 1.25f, 15.5f, 15.5f}, k[2]);
        key(c, {w2.x + 16.25f, w2.y + 1.25f, 15.5f, 15.5f}, k[3]);
        four(c, kAlone[s], k);
    }
    const uint32_t cw = (uint32_t)c.w(), ch = (uint32_t)c.h();
    return {cw, ch, c.take()};
}

// In place of the turning stick, two keys going down in turn. The picture is drawn upside
// down, as every one of the game's but its font is.
gx::Painted paint_spin(const Prompts& p, int frame, uint32_t w, uint32_t h) {
    Canvas c((int)w, (int)h);
    const float s = w / 128.0f;
    const bool left = frame < 2;
    key(c, {3 * s, 35 * s, 58 * s, 58 * s}, p.key[KeyLeft], left, left);
    key(c, {67 * s, 35 * s, 58 * s, 58 * s}, p.key[KeyRight], !left, !left);
    c.arrow((left ? 32 : 96) * s, 18 * s, 11 * s, 1, kLit);
    const int cw = c.w(), ch = c.h();
    std::vector<uint32_t> px = c.take();
    for (int y = 0; y < ch / 2; y++) std::swap_ranges(&px[(size_t)y * cw], &px[(size_t)y * cw] + cw, &px[(size_t)(ch - 1 - y) * cw]);
    return {(uint32_t)cw, (uint32_t)ch, std::move(px)};
}

gx::Painted paint(uint64_t hash, uint32_t w, uint32_t h, const std::vector<uint32_t>& own) {
    const Prompts p = prompts();
    if (!p.keys && p.style == Prompts::GameCube) return {};   // as they are
    if (hash == kFont) return paint_font(p, w, h, own);
    if (!p.keys) return {};   // a stick is a stick
    for (int i = 0; i < 4; i++)
        if (hash == kSpin[i]) return paint_spin(p, i, w, h);
    return {};
}

bool wants_spin() {
    for (uint64_t h : kSpin)
        if (gx::render_drawn_ago(h) < 200) return true;
    return false;
}
const bool g_set = (gx::render_set_paint(paint, {kFont, kSpin[0], kSpin[1], kSpin[2], kSpin[3]}), g_wants_spin = wants_spin, true);
}  // namespace
