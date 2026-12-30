// What this project adds to the game itself. Called from recomp/patches.txt.
#include "recomp.h"
#include "runtime.h"
#include "settings.h"
#include "mouse_look.h"
#include "menu_game.h"
#include "hw/memcard.h"
#include <algorithm>
#include <atomic>
#include "gx/render.h"
#include "gx/render_gl.h"
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>

// ---- Widescreen ----
// HGCamera: +0xCC projection (1 perspective), +0xE4/+0xE8 half the view's width and height
// at distance 1, +0x2A0 the texture it draws into (0: the screen). Only a perspective camera
// on the screen is widened; those that render shadows and textures keep their shape. The
// fields stay as the game set them, since its own code reads the field of view back.
//
// The main menu's backdrop is a wall built to fill the original picture and no more, so there
// the view is cut down in height to the same shape instead: it fills the picture, and
// nothing past the wall's edges shows.
static bool g_menu;
static uint32_t g_turn_frame;   // when the player could last turn
static uint32_t g_menu_frame;   // when it was opened
static constexpr float kMenuZoom = 1.05f;  // the title's picture stops just short of the sides
static bool on_screen(uint32_t cam) { return LD32(cam + 0xCC) == 1 && LD32(cam + 0x2A0) == 0; }
static float wide_for(uint32_t cam) { return on_screen(cam) && !g_menu ? g_wide.load() : 1.0f; }

// ---- Field of view ----
// The game plays at 105 degrees across a 4:3 picture, set by one function; a cutscene's
// camera has its own, set by another, and is left alone. The setting is in the same terms.
static constexpr float kFov = 105;
static const bool g_fov_set = (g_fov_original = (int)kFov, true);
static std::map<uint32_t, bool> g_played;   // the cameras last set by the first function
static float zoom_for(uint32_t cam) {
    if (g_menu || g_fov <= 0 || g_fov == (int)kFov || !on_screen(cam)) return 1.0f;
    const auto it = g_played.find(cam);
    if (it == g_played.end() || !it->second) return 1.0f;
    return tanf(g_fov * 0.00872665f) / tanf(kFov * 0.00872665f);
}
extern "C" void mh_view_set(CPU* c) { g_played[c->r[3]] = c->lr == 0x80052638; }
extern "C" void mh_view(CPU* c, int fr, uint32_t ea, uint32_t cam) {
    // Told as it was set to whoever asks for the angle itself.
    const double v = (double)(float)(LDF32(ea) * (c->lr == 0x800525B4 ? 1.0f : zoom_for(cam)));
    c->f[fr].d = v;
    c->ps1[fr] = v;
}
extern "C" uint32_t mh_view_changed(uint32_t camera) {
    static std::map<uint32_t, float> was;
    const uint32_t cam = camera + 0x60;
    const float now = zoom_for(cam) * wide_for(cam) + (g_menu ? 100.0f : 0.0f);
    float& w = was[camera];
    if (w == now) return 0;
    w = now;
    return 1;
}

extern "C" void mh_tall(CPU* c, int fr, uint32_t ea, uint32_t cam) {
    const double v = (double)(float)(LDF32(ea) * zoom_for(cam) / (on_screen(cam) && g_menu && g_wide != 1.0f ? g_wide * kMenuZoom : 1.0f));
    c->f[fr].d = v;
    c->ps1[fr] = v;
}

// Loads f[fr] from ea, widened for camera `cam`.
extern "C" void mh_wide(CPU* c, int fr, uint32_t ea, uint32_t cam) {
    const double v = (double)(float)(LDF32(ea) * wide_for(cam));
    c->f[fr].d = v;
    c->ps1[fr] = v;
}

// The same, where the camera starts drawing: what it draws is tagged, which is how the
// renderer knows that a frame has a widened scene in it.
static void aim_mark(uint32_t cam);
extern "C" void mh_wide_begin(CPU* c, int fr, uint32_t ea, uint32_t cam) {
    if (on_screen(cam)) aim_mark(cam);
    gx::set_draw_tag(!on_screen(cam) ? 0 : g_wide != 1.0f ? 1 : 2);   // 2: the scene, not widened
    mh_wide(c, fr, ea, cam);
    c->ps1[fr] = c->f[fr].d = (double)(float)(c->f[fr].d * zoom_for(cam));
    if (on_screen(cam) && g_menu && g_wide != 1.0f) c->ps1[fr] = c->f[fr].d = (double)(float)(c->f[fr].d / kMenuZoom);
}

// The health bar's frame, which the status display is known by (hud_sides in render_gl.cpp).
static const bool g_hud_key = (gx::render_set_hud_key(276, 68), true);

// ---- Skipping the intro ----
// The logo movies end on their first frame, the way they end on their last.
static bool g_skip_movie;
extern "C" void mh_movie_opened(uint32_t name) {
    static const bool skip = setting_on("skip_intro", true);
    const std::string s = guest_str(name);
    g_skip_movie = false;
    if (!skip) return;
    for (const char* logo : {"columbia", "sony", "thq", "a2m"}) {
        const size_t n = strlen(logo);
        for (size_t i = 0; i + n <= s.size(); i++) {
            size_t k = 0;
            while (k < n && (s[i + k] | 0x20) == (logo[k] | 0x20)) k++;
            if (k == n) g_skip_movie = true;
        }
    }
}
extern "C" uint32_t mh_movie_frames(uint32_t frames) { return g_skip_movie ? 0 : frames; }

// Between the logos stand two still cards on timers. The game runs flat out from its first
// file to the opening of the main menu's, or for 20 seconds of its own time at most, and
// shows nothing of it.
static void intro_over() {
    clock_fast_forward(false);
    // The last card may still be on its way to the window.
    if (gx::g_show_from == UINT32_MAX) gx::g_show_from = gx::g_frames_submitted + 3;
}
extern "C" void mh_file_opened(uint32_t path) {
    std::string s = guest_str(path);
    for (char& ch : s) ch = (char)tolower((unsigned char)ch);
    // A level's own file is mhouse/<level>/<level>.gc. The arcade game opens over the menu.
    const size_t a = s.find('/'), b = s.rfind('/');
    if (a != std::string::npos && b != a && s.substr(b + 1) == s.substr(a + 1, b - a - 1) + ".gc") {
        const std::string level = s.substr(a + 1, b - a - 1);
        if (level == "lu_mmenu") { g_menu = true; g_menu_frame = gx::g_frames_submitted.load(); }
        else if (level.rfind("lu_", 0) == 0 && level != "lu_tad") g_menu = false;
    }

    static bool started, done;
    if (done) return;
    if (!started) {
        started = true;
        if (!setting_on("skip_intro", true)) { done = true; return; }
        clock_fast_forward(true);
        gx::g_show_from = UINT32_MAX;
        event_schedule_in((uint64_t)TB_FREQ * 20, intro_over);
    }
    if (g_menu) {
        done = true;
        intro_over();
    }
}

// ---- Mouse aim ----
// The player shoots the way he faces, and the stick turns him, 127 degrees a second at most.
// The code that does it is in the level files, wherever they were loaded, so it is known here
// by its own instructions, as the interpreter enters it. Two functions:
//
// The turn, once a frame: takes the player's matrix, and if the stick is pushed far enough
// rotates it towards where the stick points. For the mouse it is run a second time with a
// stick pushed to the side, and its angle replaced by the mouse's: the turn then goes
// through everything a turn does, its collisions and its steps included.
//
// The camera's offset, once a frame: tilts it up or down by an angle that follows the right
// stick, within limits of the game's own. The mouse sets the angle, and it stays.
bool input_pose(const char* kind, bool* valid, float* v, int n);
static bool g_turning;          // within the second run
static float g_turn_by;
extern "C" void mh_rotate(CPU* c) {
    if (g_turning) c->ps1[1] = c->f[1].d = (double)g_turn_by;
}

struct Sig { uint32_t at, word; };
template <size_t N> static bool is_code(uint32_t addr, const Sig (&s)[N]) {
    for (const Sig& w : s)
        if (LD32(addr + w.at) != w.word) return false;
    return true;
}
static const Sig kTurn[] = {
    {0x00, 0x9421FF98}, {0x30, 0x7C7F1B78}, {0x34, 0x83DF000C}, {0x40, 0xC01E0408}, {0x44, 0x817F0008}, {0x50, 0x800B01B8},
};
static const Sig kTilt[] = {
    {0x00, 0x9421FFB8}, {0x48, 0xC1A901F8}, {0x4C, 0xC1690204}, {0x54, 0xC18901FC}, {0x58, 0xC0090200},
};

// ---- Free aim ----
// The gun fires along its muzzle's matrix, a copy of which the weapon keeps: a shot is an object
// made with that matrix, and flies along its front until it hits something. The matrix is
// turned to the crosshair for the length of the function that fires, which every water gun
// shares. The crosshair is where a shot along the player's front, raised or lowered by the
// camera's tilt, meets the picture, at the distance of what the picture shows there.
//
// Steps to the side: walking gives him a velocity along his front, which is swung round to
// the side the stick or the keys push to.
static const Sig kFire[] = {
    {0x00, 0x9421FFB0}, {0x2C, 0x7C7D1B78}, {0x30, 0x83FD000C}, {0x34, 0x83DD0008}, {0x38, 0x813F023C}, {0x54, 0x813E01F4}, {0xF4, 0x38DF0250},
};
static const Sig kWalk[] = {
    {0x00, 0x9421FFC0}, {0x20, 0x7C691B78}, {0x24, 0xFFE00890}, {0x28, 0x83A90008}, {0x2C, 0x817D01B8}, {0x104, 0x801D0278},
};
static const Sig kVelocity[] = {
    {0x00, 0x9421FFE8}, {0x0C, 0x8123000C}, {0x10, 0x7C8B2378}, {0x14, 0x80090224}, {0x18, 0x39290224},
};
// Playing an animation: the character's animations, the name of one.
static const Sig kPlay[] = {
    {0x00, 0x9421FFD0}, {0x08, 0xDBE10028}, {0x0C, 0x93610014}, {0x2C, 0x90810008}, {0x30, 0x8129004C}, {0x34, 0x7C7F1B78},
};
// His animation has come to its last frame.
static const Sig kPlayed[] = {
    {0x00, 0x9421FFE0}, {0x08, 0x9361000C}, {0x28, 0x7C7B1B78}, {0x48, 0x38E0012E}, {0x4C, 0x83BB000C}, {0x64, 0x60000040},
};
// Whether the player has him in hand. A scene may leave him standing in his ordinary state and
// only stop listening to the stick, by a flag of his; nor may the mouse move him then.
static bool in_hand(uint32_t hero) {
    if (!hero) return false;
    const uint32_t flags = LD32(LD32(LD32(hero + 0xC) + 0x1A0));
    return (flags & 0x08000000) != 0 && (flags & 0x80) == 0;
}
struct V3 { float x, y, z; };
static V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
static float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static V3 unit(V3 a) { const float n = sqrtf(dot(a, a)); return n > 1e-6f ? a * (1 / n) : V3{0, 0, 1}; }
static V3 load3(uint32_t a) { return {(float)LDF32(a), (float)LDF32(a + 4), (float)LDF32(a + 8)}; }
static void store3(uint32_t a, V3 v) { STF32(a, v.x); STF32(a + 4, v.y); STF32(a + 8, v.z); }

static uint32_t g_hero, g_hero_matrix;         // the player's module and his matrix, by the last turn
static uint32_t g_hero_was[2];                  // what his module had at +8 and +0xC then
static float g_tilt;                           // the camera's, in degrees downwards
static V3 g_target;                            // the point under the crosshair
static uint32_t g_target_frame;                // and when that was worked out
static float g_walking;                        // while his walk is being worked out: its speed

// The game puts one child away and brings in another with nobody the player in between, and what
// was his memory is soon something else's. He is forgotten as soon as his module is not itself.
static uint32_t g_wanted;       // the animation the game last asked for (below)
static uint32_t g_side;         // the one played instead, or 0
static void forget_hero() {
    g_hero = g_hero_matrix = 0;
    g_wanted = g_side = 0;
}
static void check_hero() {
    if (g_hero && (LD32(g_hero + 8) != g_hero_was[0] || LD32(g_hero + 0xC) != g_hero_was[1])) forget_hero();
}

// Locking on, if there is somebody to lock on to. Asked for by the X button, from one place in
// the same code, and by itself whenever he fires; that is kept from happening while the
// player aims, unless he wants it.
static const Sig kLockOn[] = {
    {0x00, 0x9421FFE8}, {0x08, 0x93A1000C}, {0x18, 0x83E3000C}, {0x1C, 0x7FE3FB78}, {0x50, 0x38E0007F}, {0x5C, 0x393F04DC}, {0x64, 0x60000020},
};
static constexpr uint32_t kLockAsked = 0x2BDC;   // from the function's start to where X comes back to
// Whether that call is really the secondary weapon's: a slingshot, a camera or a balloon asks from
// the very same place, just after saying so in the player's flags, which are still in r0.
static bool lock_by_weapon(CPU* c) { return (c->r[0] & 0x20) != 0 && c->r[0] == LD32(LD32(c->r[3] + 0xC) + 0x518); }
static bool locks_by_itself() {
    const std::string s = setting("auto_lock", "free");
    return s == "yes" || (s != "no" && !free_aim());
}

// The game has him locked on to a target: it faces him that way and aims the shots by itself.
static bool locked_on() {
    if (!g_hero) return false;
    const uint32_t st = LD32(g_hero + 0xC);
    return LD32(st + 0x30C) != 0 && (LD32(st + 0x4DC) & 0x20) != 0;
}

// Where he points: from about where a raised gun is, along his front, raised or lowered by the
// camera's tilt.
struct Aim { V3 from, along; };
static bool aim_line(Aim& a) {
    if (!g_hero_matrix) return false;
    V3 front = load3(g_hero_matrix + 0x20);
    front.y = 0;
    front = unit(front);
    const V3 right{-front.z, 0, front.x};
    a.from = load3(g_hero_matrix + 0x30) + right * 0.2f + V3{0, 0.8f, 0} + front * 0.4f;
    const float up = -g_tilt * 0.0174533f;
    a.along = front * cosf(up) + V3{0, sinf(up), 0};
    return true;
}

// The camera is about to draw: where on its picture the crosshair goes, which is where he points
// ten metres off, whatever is there; and what is there, which is what a shot is sent to. Its view
// matrix is at +0x8C, for row vectors, its first axis to the left of the picture.
static void aim_mark(uint32_t cam) {
    Aim a;
    check_hero();
    if (!free_aim() || g_menu || !in_hand(g_hero) || locked_on() || gx::g_frames_submitted.load() - g_turn_frame > 3 || !aim_line(a)) return;
    const uint32_t m = cam + 0x8C;
    const V3 r0 = load3(m), r1 = load3(m + 0x10), r2 = load3(m + 0x20), r3 = load3(m + 0x30);
    auto view = [&](V3 p) { return r0 * p.x + r1 * p.y + r2 * p.z + r3; };
    const V3 p = view(a.from + a.along * 10);
    if (p.z < 0.2f) return;
    const float zoom = zoom_for(cam);
    const float u = 0.5f - 0.5f * p.x / (p.z * (float)LDF32(cam + 0xE4) * wide_for(cam) * zoom), v = (0.5f - 0.5f * p.y / (p.z * (float)LDF32(cam + 0xE8) * zoom)) * gx::render_picture_lines() / 480;   // the scene is as tall as the lines shown
    gx::render_set_probe(u, v);
    // How deep the picture is there: the middle one of the last few, since a shot on its way
    // crosses it.
    static float last[9];
    static int at = 0;
    const float n = (float)LDF32(cam + 0xEC), f = (float)LDF32(cam + 0xF0), d = gx::render_probe();
    const float start = view(a.from).z, seen = d >= 0 ? n * f / (f - d * (f - n)) : 0;
    // Not something between the camera and him.
    if (seen > start + 0.5f) last[at++ % 9] = std::min(seen, 60.0f);
    float sorted[9];
    std::copy(last, last + 9, sorted);
    std::nth_element(sorted, sorted + 4, sorted + 9);
    const V3 there = p * ((sorted[4] > start ? sorted[4] : p.z) / p.z) - r3;
    g_target = {dot(r0, there), dot(r1, there), dot(r2, there)};
    g_target_frame = gx::g_frames_submitted.load();
    if (u > 0.005f && u < 0.995f && v > 0.005f && v < 0.93f) free_aim_mark(u, v);
}

// Jenny's slingshot has a function of its own for letting go of the marble, which goes the same way.
static const Sig kSling[] = {
    {0x00, 0x9421FFC8}, {0x08, 0xDBE10030}, {0x60, 0x3C602803}, {0x68, 0x60633057}, {0x88, 0x38E00012}, {0xA0, 0x397D0234},
};
// And Chowder's balloon has another.
static const Sig kBalloon[] = {
    {0x00, 0x9421FFC8}, {0x08, 0xDBE10030}, {0x74, 0x3C602803}, {0x7C, 0x60634055}, {0x9C, 0x38E00015}, {0xB4, 0x397C023C},
};
static bool g_let_go;           // it has gone, and she is not ready for the next yet
// The way to throw something that falls so that it comes down on `off`: the lower of the two arcs,
// or as far as it will go when that is out of reach.
static V3 lob(const V3& off, float speed) {
    const float g = 9.8f, d = sqrtf(off.x * off.x + off.z * off.z), v2 = speed * speed;
    if (!(d > 0.1f) || !(speed > 1)) return unit(off);
    const float reach = v2 * v2 - g * (g * d * d + 2 * off.y * v2);
    const float slope = (v2 - (reach > 0 ? sqrtf(reach) : 0)) / (g * d);
    return unit(V3{off.x, d * slope, off.z});
}
static void run_fire(CPU* c, uint32_t addr, void (*run)(CPU*, uint32_t), bool sling, bool falls = false) {
    const uint32_t st = LD32(c->r[3] + 0xC), m = st + 0x1C0;
    const V3 muzzle = load3(m + 0x30);
    bool valid = free_aim() && !locked_on() && g_hero_matrix && gx::g_frames_submitted.load() - g_target_frame < 10;
    V3 to{0, 0, 1};
    if (valid) {
        const V3 off = muzzle - load3(g_hero_matrix + 0x30);
        valid = dot(off, off) < 9;   // somebody else's gun is not aimed
        if (valid) to = unit(g_target - muzzle);
        if (valid && falls) to = lob(g_target - muzzle, 10 * load3(LD32(st + 0xBC) + 0x68).x);   // in metres a second
        if (valid && sling) g_let_go = true;
    }
    input_pose("aim", &valid, &to.x, 3);
    if (!valid) { run(c, addr); return; }
    uint32_t was[12];
    for (int i = 0; i < 12; i++) was[i] = LD32(m + 4 * i);
    const V3 right = unit(cross(V3{0, 1, 0}, to)), up = cross(to, right);
    store3(m, right);
    store3(m + 0x10, up);
    store3(m + 0x20, to);
    if (!sling) store3(st + 0x250, to);
    run(c, addr);
    for (int i = 0; i < 12; i++) ST32(m + 4 * i, was[i]);
}

// r[4] is the velocity, on the stack of the function that worked it out.
static float g_push[2];   // ahead and to the right, as last used
static void swing_velocity(CPU* c) {
    float* push = g_push;
    free_aim_get_push(&push[0], &push[1]);
    bool valid = free_aim() || strafe() != StrafeOff;
    input_pose("step", &valid, push, 2);
    if (!valid) push[0] = push[1] = 0;
    const V3 v = load3(c->r[4]);
    const float n = sqrtf(push[0] * push[0] + push[1] * push[1]), speed = sqrtf(v.x * v.x + v.z * v.z);
    if (!valid || n < 0.01f || speed < 0.001f) return;
    const float k = g_walking < 0 ? -1 / speed : 1 / speed;
    const V3 front{v.x * k, 0, v.z * k}, right{-front.z, 0, front.x};
    store3(c->r[4], (front * (push[0] / n) + right * (push[1] / n)) * speed + V3{0, v.y, 0});
}

// Locked on to somebody he steps sideways with an animation of its own, one for each side and
// for the gun up or down. The same are played here in place of his walk, while that is what the
// game wants of him and he goes more to a side than ahead or back. Each is a single step, and
// the next is with the other foot.
static uint32_t g_play;         // the function that plays one
static bool g_stepped;          // it is over
// Ahead, back, and turning to either side as he goes.
static bool is_walk(uint32_t name) { return name == 0x8D917A55 || name == 0x98164053 || name == 0x941734A2 || name == 0xC8A3E21D; }
static uint32_t side_step(uint32_t st) {
    if (!is_walk(g_wanted) || fabsf(g_push[1]) <= fabsf(g_push[0])) return 0;
    const bool other = LD32(st + 0x354) != 0;
    return g_push[1] < 0 ? (other ? 0x75219AD5 : 0xEC28CB6F) : (other ? 0xCA46EE74 : 0x534FBFCE);
}
static bool is_step(uint32_t name) {   // ahead, back, left and right, for either foot
    for (uint32_t n : {0x1D010D8Du, 0x84085C37u, 0x17EB2E2Cu, 0x8EE27F96u, 0xEC28CB6Fu, 0x75219AD5u, 0x534FBFCEu, 0xCA46EE74u})
        if (name == n) return true;
    return false;
}
// The game blends its animations over a time it keeps for each pair of them, but has none for
// a step followed by the walk, or for walking ahead and then back, which cut from one to the
// other. They get the one that the rest
// of the walk's have. The character's animations: +0x04 the one playing, +0x60 how many,
// +0x64 the list, of a name, ..., +0x10 the time when the pair has none.
static bool play_blended(CPU* c, uint32_t addr, void (*run)(CPU*, uint32_t)) {
    const uint32_t all = c->r[3], now = LD32(all + 4), list = LD32(all + 0x64), n = LD32(all + 0x60);
    if (!now || !is_walk(c->r[4]) || LD32(now) == c->r[4] || !(is_step(LD32(now)) || is_walk(LD32(now)))) return false;
    for (uint32_t i = 0; i < n && i < 256; i++) {
        const uint32_t e = list + i * 0x20;
        if (LD32(e) != c->r[4]) continue;
        if (LDF32(e + 0x10) != 0) return false;
        STF32(e + 0x10, 1.0 / 6);
        run(c, addr);
        STF32(e + 0x10, 0.0);
        return true;
    }
    return false;
}
static void play_steps(CPU* c) {
    const uint32_t st = LD32(g_hero + 0xC);
    if (g_side && g_stepped) ST32(st + 0x354, LD32(st + 0x354) ? 0 : 1);
    g_stepped = false;
    const uint32_t want = side_step(st);
    if (want == g_side || !g_play || !is_walk(g_wanted)) return;
    const uint32_t lr = c->lr, wanted = g_wanted;
    c->r[3] = LD32(st + 0xB0);
    c->r[4] = want ? want : wanted;
    g_side = 0xFFFFFFFF;   // this call is not the game's
    call_indirect(c, g_play);
    g_side = want;
    c->lr = lr;
}

static void run_turn(CPU* c, uint32_t addr, void (*run)(CPU*, uint32_t)) {
    const uint32_t self = c->r[3], lr = c->lr;
    float by = mouse_look_take_x();
    if (!in_hand(self)) by = 0;
    bool valid = true;
    input_pose("turn", &valid, &by, 1);
    const uint32_t st = LD32(self + 0xC), obj = LD32(self + 8);
    // His matrix, by the call the function itself starts with; its third row is his front.
    call_indirect(c, LD32(obj + 0x1B8));
    g_hero_matrix = c->r[3];
    g_hero = self;
    g_hero_was[0] = obj;
    g_hero_was[1] = st;
    // The game takes no notice of the button until the slingshot is down again; the frontend
    // keeps a press made meanwhile. The flag that says so also drops out for a moment midway.
    static int down = 0;
    down = LD32(st + 0x518) & 0x20 ? 0 : down + 1;
    if (down > 3 || !free_aim()) g_let_go = false;
    if (g_let_go) weapon_busy();
    c->r[3] = self;
    c->lr = lr;
    run(c, addr);
    if (!valid || by == 0.0f) return;
    const uint32_t m = g_hero_matrix;
    const float x = (float)LDF32(m + 0x20), z = (float)LDF32(m + 0x28);
    const float s = by > 0 ? 0.84f : -0.84f, k = 0.54f;   // a stick a radian to that side
    uint32_t was[7];
    static const uint32_t kAt[7] = {0x408, 0x424, 0x428, 0x42C, 0x430, 0x438, 0x43C};
    for (int i = 0; i < 7; i++) was[i] = LD32(st + kAt[i]);
    float push;
    memcpy(&push, &was[0], 4);
    STF32(st + 0x408, 1.0);
    STF32(st + 0x424, (double)(x * k + z * s));
    STF32(st + 0x428, 0.0);
    STF32(st + 0x42C, (double)(z * k - x * s));
    c->r[3] = self;
    c->lr = lr;
    g_turn_by = by;
    g_turning = true;
    run(c, addr);
    g_turning = false;
    // The stick as it was; and, if it is pushed, what it is doing with him too.
    for (int i = 0; i < (push > 0.1f ? 7 : 4); i++) ST32(st + kAt[i], was[i]);
}

static void run_tilt(CPU* c, uint32_t addr, void (*run)(CPU*, uint32_t)) {
    // The camera's variables, at the address the function loads them from.
    const uint32_t cam = LD32((LD32(addr + 0x34) << 16) + (uint32_t)(int32_t)(int16_t)LD32(addr + 0x40));
    static float tilt = 0;
    const float by = mouse_look_take_y();
    if (in_hand(g_hero)) tilt += by;
    const float up = (float)LDF32(cam + 0x214), down = (float)LDF32(cam + 0x218), stick = (float)LDF32(cam + 0x1F8);
    // Free aim looks up further than the camera does by itself, for what is overhead.
    const float highest = free_aim() ? 50.0f : down;
    if (up > 0 && down > 0) tilt = tilt > up ? up : tilt < -highest ? -highest : tilt;
    if (stick != 0.0f) tilt = 0;   // the right stick takes over
    float v = tilt;
    bool valid = true;
    input_pose("tilt", &valid, &v, 1);
    g_tilt = valid ? v : 0;
    if (!valid || v == 0.0f || stick != 0.0f) { run(c, addr); return; }
    STF32(cam + 0x1F8, (double)v);
    STF32(cam + 0x200, (double)v);
    run(c, addr);
    STF32(cam + 0x1F8, 0.0);
}

// ---- The gun follows the crosshair ----
// The game holds a raised gun level and has no way to point it up or down. After it has written a
// frame's pose, and before it works out where that puts everything, the player's back and arms are
// bent by the angle he aims at; the gun, its light and its muzzle hang from his hand and go along.
//
// A joint is 0xA0 bytes: +0x00 its matrix within its parent, +0x40 the same in the world, +0x80 its
// parent, first child and next sibling, +0x8C bit 2 when it has to be worked out again. All three
// children start with one for the whole, the hips and four for the back; the last carries neck and arms.
// The gun is the first thing under the right hand that is not one of his joints.
static uint32_t g_posing, g_gun_joint;
static float g_bend;            // how much of it is done: the gun may be down, or on its way
struct M3 { V3 x, y, z; };
static V3 operator*(V3 v, const M3& m) { return m.x * v.x + m.y * v.y + m.z * v.z; }
static M3 operator*(const M3& a, const M3& b) { return {a.x * b, a.y * b, a.z * b}; }
static M3 across(const M3& m) { return {{m.x.x, m.y.x, m.z.x}, {m.x.y, m.y.y, m.z.y}, {m.x.z, m.y.z, m.z.z}}; }
static M3 loadm(uint32_t a) { return {load3(a), load3(a + 0x10), load3(a + 0x20)}; }
struct Placed { M3 turn; V3 at; };
// Where a joint is, to the player: x to his left, y up, z ahead.
static Placed placed(uint32_t joint) {
    Placed p{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, {0, 0, 0}};
    for (int i = 0; i < 24 && joint && joint != g_hero_matrix; i++, joint = LD32(joint + 0x80)) {
        const M3 m = loadm(joint);
        p.at = p.at * m + load3(joint + 0x30);
        p.turn = p.turn * M3{unit(m.x), unit(m.y), unit(m.z)};
    }
    return p;
}
static uint32_t under(uint32_t joint, uint32_t first, uint32_t end) {   // what is held there
    for (uint32_t c = LD32(joint + 0x84), i = 0; c && i < 16; c = LD32(c + 0x88), i++) {
        if (c < first || c >= end) return c;
        if (const uint32_t g = under(c, first, end)) return g;
    }
    return 0;
}
static int depth(uint32_t joint, uint32_t first, uint32_t end) {
    int n = 0;
    for (uint32_t c = LD32(joint + 0x84), i = 0; c && i < 24; c = LD32(c + 0x88), i++)
        if (c >= first && c < end) n = std::max(n, depth(c, first, end));
    return n + 1;
}
// A joint the animation leaves alone still has what was done to it a frame ago.
struct Bent { uint32_t joint; uint32_t was[16], is[16]; };
static Bent g_bent[5];
static void unbend() {
    for (Bent& b : g_bent) {
        if (!b.joint) continue;
        bool same = true;
        for (int i = 0; i < 16; i++) same = same && LD32(b.joint + 4 * i) == b.is[i];
        if (same) for (int i = 0; i < 16; i++) ST32(b.joint + 4 * i, b.was[i]);
        b.joint = 0;
    }
}
// Turns a joint by an angle upwards, about itself or about another place.
static void bend(CPU* c, Bent& b, uint32_t joint, float up, const V3* about = nullptr) {
    b.joint = joint;
    for (int i = 0; i < 16; i++) b.was[i] = LD32(joint + 4 * i);
    const Placed p = placed(LD32(joint + 0x80));
    const M3 turn{{1, 0, 0}, {0, cosf(up), -sinf(up)}, {0, sinf(up), cosf(up)}}, k = p.turn * turn * across(p.turn), m = loadm(joint);
    if (about) {
        const V3 off = placed(joint).at - *about;
        store3(joint + 0x30, load3(joint + 0x30) + (off * turn - off) * across(p.turn));
    }
    store3(joint, m.x * k);
    store3(joint + 0x10, m.y * k);
    store3(joint + 0x20, m.z * k);
    for (int i = 0; i < 16; i++) b.is[i] = LD32(joint + 4 * i);
    if (!(LD32(joint + 0x8C) & 2)) {
        c->r[3] = joint;
        call_indirect(c, 0x800CA664);
    }
}
extern "C" void mh_pose_begin(CPU* c, uint32_t anims) {
    check_hero();
    g_posing = g_hero_matrix && LD32(LD32(anims + 0x30) + 0x40) == g_hero_matrix ? anims : 0;
    if (g_posing) unbend();
}
extern "C" void mh_pose_end(CPU* c) {
    if (!g_posing) return;
    const uint32_t anims = g_posing, joints = LD32(anims + 0xF8), n = LD32(LD32(anims + 0x6C) + 0x30) >> 16;
    g_posing = 0;
    if (n < 30 || n > 100) return;
    const uint32_t end = joints + n * 0xA0;
    uint32_t back[6];
    for (int i = 0; i < 6; i++) {
        back[i] = joints + i * 0xA0;
        if (LD32(back[i] + 0x80) != (i ? back[i - 1] : g_hero_matrix)) return;
    }
    uint32_t right = 0, left = 0;
    for (uint32_t a = LD32(back[5] + 0x84), i = 0; a && i < 16; a = LD32(a + 0x88), i++)
        if (a >= joints && a < end && a != back[5] + 0xA0 && depth(a, joints, end) >= 5) {
            const uint32_t held = under(a, joints, end);
            if (held && !right) { right = LD32(a + 0x84); g_gun_joint = held; } else left = LD32(a + 0x84);
        }
    const bool his = gx::g_frames_submitted.load() - g_turn_frame <= 3 && in_hand(g_hero) && !g_menu;
    float want = 0;
    if (his && free_aim() && !locked_on() && right && left) {
        const float ahead = placed(g_gun_joint).turn.z.z;
        want = std::clamp((ahead - 0.75f) / 0.2f, 0.0f, 1.0f);
        if (LD32(LD32(g_hero + 0xC) + 0x518) & 0x20) want = 1;   // the slingshot, or what the others have
    }
    g_bend = his ? g_bend + (want - g_bend) * 0.25f : 0;
    const float up = -g_tilt * 0.0174533f * g_bend;
    if (!right || !left || fabsf(up) < 0.002f) return;
    for (int i = 0; i < 3; i++) bend(c, g_bent[i], back[3 + i], up * 0.2f);
    const V3 shoulder = placed(right).at;
    bend(c, g_bent[3], right, up * 0.4f);
    bend(c, g_bent[4], left, up * 0.4f, &shoulder);   // so that both hands stay on it
}

// ---- Level select ----
// The game starts anywhere by a "loading point": a name (a hash) whose script unloads what is
// there, loads the rooms and characters it lists, and puts the player at the door. Replaying a
// chapter from the pause menu sets the chapter and the character in the game's state and goes
// to that chapter's; this does the same for any of them. Done from the load manager's own
// once-a-frame function, which is there from the title screen on.
struct Place { uint32_t point; int chapter; uint32_t who; const char* name; };
static const Place kPlaces[] = {
#include "levels.inc"
};
static constexpr int kPlaceCount = sizeof(kPlaces) / sizeof(kPlaces[0]);
static std::atomic<int> g_warp{-1};
static std::atomic<uint32_t> g_go_to{0};      // the function that goes to a loading point
static std::atomic<uint32_t> g_last_point{0};
static uint32_t g_point_frame;                // when it was gone to
static const Sig kGoTo[] = {
    {0x00, 0x9421FFD8}, {0x30, 0x7C7B1B78}, {0x40, 0x3880001A}, {0x58, 0x38600001}, {0x70, 0x80090014},
};
static const Sig kLoadTick[] = {
    {0x00, 0x9421FFC0}, {0x28, 0x2C030000}, {0x7C, 0x28000005}, {0x8C, 0x5400103A}, {0xA0, 0x7D4903A6}, {0xA4, 0x4E800420},
};

// Only while the player has him in hand, with the status display up, or at the main menu: a cutscene goes on using what it
// loaded, and leaving in the middle of one pulls that from under it. A jump asked for then
// waits for the end of it.
static bool can_leave() {
    const uint32_t f = gx::g_frames_submitted.load();
    if (g_menu) return f - g_menu_frame > 240;
    // The chase and the digger, the last two chapters, are played without him walking.
    for (const Place& p : kPlaces)
        if (p.point && p.point == g_last_point && p.chapter >= 7) return f - g_point_frame > 300;
    return f - g_turn_frame <= 2 && gx::hud_frames() > 30 && in_hand(g_hero);
}

static void warp_to(CPU* c, const Place& p) {
    const uint32_t go = g_go_to, sp = c->r[1], lr = c->lr;
    const uint32_t api = LD32((LD32(go + 0x24) << 16) + (uint32_t)(int32_t)(int16_t)LD32(go + 0x34));
    memcard_hold();
    ST32(sp - 0x30, sp);
    c->r[1] = sp - 0x30;
    ST32(c->r[1] + 8, 0);
    ST32(c->r[1] + 12, 0);
    c->r[4] = 0x24;   // the game state's interface: its object, its functions
    c->r[5] = c->r[1] + 8;
    c->r[6] = c->r[1] + 12;
    call_indirect(c, LD32(api + 0x16C));
    const uint32_t obj = LD32(c->r[1] + 8), fns = LD32(c->r[1] + 12);
    if (fns) {
        c->r[3] = obj;
        c->r[4] = 1;
        c->r[5] = (uint32_t)p.chapter;
        c->r[6] = p.who;
        call_indirect(c, LD32(fns + 0x9C));
    }
    c->r[3] = p.point;
    call_indirect(c, go);
    c->r[1] = sp;
    c->lr = lr;
}

static const char* place_here() {
    static std::string s;
    const uint32_t at = g_last_point;
    const char* chapter = "";
    for (const Place& p : kPlaces) {
        if (!p.point) chapter = p.name;
        else if (p.point == at) { s = std::string(chapter) + ": " + p.name; return s.c_str(); }
    }
    return "";
}
static const bool g_places_set = (menu_set_places({kPlaceCount, [](int i) { return kPlaces[i].name; }, [](int i) { return kPlaces[i].point == 0; },
                                                   [] { return g_go_to.load() != 0; }, [](int i) { g_warp = i; }, place_here, [] { return g_warp.load() >= 0; }}), true);

// "Accessing Memory Card" and "Loading game settings" stay up for four seconds, though the card has
// been read long before. The game's other notices of the kind take 0.4, and so do these now.
static const Sig kCardWait[] = {
    {0x00, 0x9421FFE8}, {0x34, 0x4CC63182}, {0x3C, 0x38800096}, {0x44, 0x38A00003}, {0x54, 0xC0290000}, {0x74, 0x38000001},
};
static void card_wait(uint32_t addr) {
    const uint32_t at = (LD32(addr + 0x4C) << 16) + (uint32_t)(int32_t)(int16_t)LD32(addr + 0x50);
    if (LD32(at) == 0x40800000) ST32(at, 0x3ECCCCCD);
}
static bool mh_logic_enter(CPU* c, uint32_t addr, void (*run)(CPU*, uint32_t)) {
    const uint32_t first = LD32(addr);
    check_hero();
    if (first == kTurn[0].word && !g_turning && is_code(addr, kTurn)) { g_turn_frame = gx::g_frames_submitted.load(); run_turn(c, addr, run); return true; }
    if (first == kTilt[0].word && is_code(addr, kTilt)) { run_tilt(c, addr, run); return true; }
    if (first == kFire[0].word && is_code(addr, kFire)) { run_fire(c, addr, run, false); return true; }
    if (first == kCardWait[0].word && is_code(addr, kCardWait)) card_wait(addr);
    if (first == kSling[0].word && is_code(addr, kSling)) { run_fire(c, addr, run, true); return true; }
    if (first == kBalloon[0].word && is_code(addr, kBalloon)) { run_fire(c, addr, run, true, true); return true; }
    if (first == kLockOn[0].word && is_code(addr, kLockOn)) return (c->lr - addr != kLockAsked || lock_by_weapon(c)) && !locks_by_itself();
    if (first == kWalk[0].word && c->r[3] == g_hero && is_code(addr, kWalk)) {
        g_walking = (float)c->f[1].d;
        g_push[0] = g_push[1] = 0;
        run(c, addr);
        g_walking = 0;
        play_steps(c);
        return true;
    }
    if (first == kVelocity[0].word && g_walking != 0.0f && is_code(addr, kVelocity)) { swing_velocity(c); return false; }
    if (first == kPlayed[0].word && g_side && c->r[3] == g_hero && is_code(addr, kPlayed)) {
        g_stepped = true;
        return true;   // not for the walk, which does not end
    }
    if (first == kPlay[0].word && g_hero && is_code(addr, kPlay)) {
        g_play = addr;
        if (g_side != 0xFFFFFFFF && c->r[3] == LD32(LD32(g_hero + 0xC) + 0xB0)) {
            g_wanted = c->r[4];
            g_stepped = false;
            g_side = side_step(LD32(g_hero + 0xC));
            if (g_side) c->r[4] = g_side;
        }
        return c->r[3] == LD32(LD32(g_hero + 0xC) + 0xB0) && play_blended(c, addr, run);
    }
    if (first == kGoTo[0].word && is_code(addr, kGoTo)) {
        g_go_to = addr;
        g_last_point = c->r[3];
        g_point_frame = gx::g_frames_submitted.load();
        forget_hero();
        return false;
    }
    if (first == kLoadTick[0].word && g_go_to && g_warp >= 0 && can_leave() && is_code(addr, kLoadTick)) {
        const uint32_t r3 = c->r[3], r4 = c->r[4];
        warp_to(c, kPlaces[g_warp.exchange(-1)]);
        c->r[3] = r3;
        c->r[4] = r4;
    }
    return false;
}
static const bool g_logic_hook = (interp_set_enter_hook(mh_logic_enter), true);
