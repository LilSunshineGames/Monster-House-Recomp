// Hints that name a GameCube button in words. Most of the game's have the button's icon, which
// prompts.cpp draws as whatever is played with; the few that spell it out are given the icon too,
// or the key's name where there is no icon, as they are read from the disc.
//
// A text in a level's file is a record: +0x30 how many lines, +0x34 where they are, a line being
// (at +0x08 of what that points to) how many characters and where the list of them is. A character
// is its kind (0x13, or 0x14 a space, 0x15 a new line), its code, and the next one. All "where"s
// count from the record's start.
//
// The font is a record too: +0x70 a list of 0x30 bytes for each of its pictures (where in the
// texture and how large, then how large on the screen and how far down), +0x2920 which of them a
// code has. The L and R among them are half as tall as its letters; two others, which look
// the same, are made as tall as a letter, for these hints.
#include "runtime.h"
#include "menu_game.h"
#include <algorithm>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {
enum Put { IconL, IconR, IconStick, NameDUp, NameCStick, Font };
struct Rule { const char* file; const char* text; const char* words; Put put; };
const Rule kRules[] = {
    {"lu_text", "mhfont", "", Font},
    {"lu_ch01", "ch01_tut_doors", "the Control Stick", IconStick},
    {"lu_ch01", "ch01_tut_melee", "the R Button", IconR},
    {"lu_ch01", "ch01_tut_duck", "the L Button", IconL},
    {"lu_ch02", "ch02_found_walkie_talkie_2", "Up on the Control Pad", NameDUp},
    {"lu_ch10", "chap10_controls_1", "the Control Stick", IconStick},
    {"lu_ch10", "chap10_controls_2", "the C Stick", NameCStick},
    {"lu_ch10", "chap10_controls_3", "the R Button", IconR},
};
const Rule kRulesFr[] = {
    {"lu_text", "mhfont", "", Font},
    {"lu_ch01", "ch01_tut_doors", "le stick directionnel", IconStick},
    {"lu_ch01", "ch01_tut_melee", "le bouton R", IconR},
    {"lu_ch01", "ch01_tut_duck", "le bouton L", IconL},
    {"lu_ch02", "ch02_found_walkie_talkie_2", "haut de la manette +", NameDUp},
    {"lu_ch10", "chap10_controls_1", "le stick directionnel", IconStick},
    {"lu_ch10", "chap10_controls_2", "le stick C", NameCStick},
    {"lu_ch10", "chap10_controls_3", "le bouton R", IconR},
};

uint32_t get(const std::vector<uint8_t>& b, size_t at) {
    return at + 4 <= b.size() ? (uint32_t)b[at] << 24 | b[at + 1] << 16 | b[at + 2] << 8 | b[at + 3] : 0;
}
void put(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    if (at + 4 <= b.size()) for (int i = 0; i < 4; i++) b[at + i] = (uint8_t)(v >> (24 - 8 * i));
}

// Where a file is on the disc, by its place in the disc's own list of them.
bool find_file(const std::string& path, uint32_t& at, uint32_t& size) {
    static const std::vector<uint8_t> fst = [] {
        std::vector<uint8_t> h(0x10), f;
        if (!iso_read(0x420, h.data(), 0x10)) return f;
        const uint32_t n = get(h, 8);
        if (!n || n > 0x200000) return f;
        f.resize(n);
        if (!iso_read(get(h, 4), f.data(), n)) f.clear();
        return f;
    }();
    const uint32_t n = get(fst, 8);
    if (!n || (size_t)n * 12 > fst.size()) return false;
    uint32_t i = 1, end = n;
    for (size_t from = 0; from <= path.size();) {
        const size_t to = std::min(path.find('/', from), path.size());
        const std::string part = path.substr(from, to - from);
        for (; i < end; i = fst[i * 12] ? get(fst, i * 12 + 8) : i + 1) {
            const size_t s = (size_t)n * 12 + (get(fst, i * 12) & 0xFFFFFF);
            if (s + part.size() < fst.size() && !memcmp(&fst[s], part.c_str(), part.size() + 1)) break;
        }
        if (i >= end) return false;
        if (to == path.size()) {
            at = get(fst, i * 12 + 4);
            size = get(fst, i * 12 + 8);
            return !fst[i * 12];
        }
        end = get(fst, i * 12 + 8);
        i++;
        from = to + 1;
    }
    return false;
}

struct Text { const Rule* rule; bool fr; uint64_t at; std::vector<uint8_t> own; };   // a record, as it is on the disc

std::vector<Text> find_texts() {
    std::vector<Text> found;
    static const uint8_t kHead[8] = {2, 7, 0, 0x64, 0, 0, 0, 0};
    for (int fr = 0; fr < 2; fr++) {
        std::string open;
        std::vector<uint8_t> f;
        uint32_t at = 0, size = 0;
        for (const Rule& r : fr ? kRulesFr : kRules) {
            if (open != r.file) {
                open = r.file;
                f.clear();
                if (!find_file("mhouse/" + open + (fr ? "/fr/" : "/en/") + open + ".gc", at, size) || size > 0x400000) continue;
                f.resize(size);
                if (!iso_read(at, f.data(), size)) f.clear();
            }
            const size_t name = strlen(r.text) + 1;
            for (auto p = f.begin(); (p = std::search(p, f.end(), kHead, kHead + 8)) != f.end(); p += 8) {
                const size_t o = (size_t)(p - f.begin());
                if (o < 4 || o + 12 + name > f.size() || memcmp(&f[o + 12], r.text, name)) continue;
                if (r.put == Font) {
                    const size_t len = 0x2920 + 4 * 0x200;
                    if (o - 4 + len <= f.size()) found.push_back({&r, fr != 0, (uint64_t)at + o - 4, {f.begin() + (long)(o - 4), f.begin() + (long)(o - 4 + len)}});
                    break;
                }
                const uint32_t chars = get(f, o - 4 + 0x54);
                const size_t len = 0x60 + (size_t)chars * 20 + 32;
                if (chars < 4 || chars > 400 || get(f, o - 4 + 0x30) != 1 || o - 4 + len > f.size()) continue;
                found.push_back({&r, fr != 0, (uint64_t)at + o - 4, {f.begin() + (long)(o - 4), f.begin() + (long)(o - 4 + len)}});
                break;
            }
        }
    }
    return found;
}

std::vector<uint8_t> reworded(const Text& t, const Prompts& p) {
    std::vector<uint8_t> b = t.own;
    const uint32_t icon = t.fr ? 0x100 : 0x80;   // where the font has them
    if (t.rule->put == Font) {
        const uint32_t like[2] = {9, 8}, made[2] = {0xE, 0xC};
        for (int i = 0; i < 2; i++) {
            const size_t from = 0x70 + 0x30 * (size_t)get(b, 0x2920 + 4 * (icon + like[i])), to = 0x70 + 0x30 * (size_t)get(b, 0x2920 + 4 * (icon + made[i]));
            if (from >= 0x2900 || to >= 0x2900) continue;
            for (int k = 0; k < 7; k++) {
                const uint32_t w = get(b, from + 4 * k);
                float v;
                memcpy(&v, &w, 4);
                if (k == 4 || k == 5) v *= 1.7f;
                uint32_t o;
                memcpy(&o, &v, 4);
                put(b, to + 4 * k, o);
            }
        }
        return b;
    }
    std::vector<uint32_t> now;
    std::string name;
    switch (t.rule->put) {
    case IconL: now = {icon + 0xE}; break;
    case IconR: now = {icon + 0xC}; break;
    case IconStick: now = {icon + 0x14}; break;
    case NameDUp: if (p.keys) name = p.key[KeyDUp]; break;
    case Font: break;
    case NameCStick: if (p.keys) name = p.key[KeyCUp] + "/" + p.key[KeyCDown]; break;
    }
    for (unsigned char c : name) now.push_back(c);
    const uint32_t n = get(b, 0x54), list = 0x60, gone = (uint32_t)strlen(t.rule->words);
    if (now.empty() || now.size() > gone || get(b, 0x58) != list) return b;
    for (uint32_t i = 1; i + gone <= n; i++) {
        bool same = true;
        for (uint32_t k = 0; k < gone && same; k++) {
            const uint32_t c = get(b, get(b, list + 4 * (i + k)) + 4);
            same = c == (uint8_t)t.rule->words[k] || (c == '\n' && t.rule->words[k] == ' ');
        }
        if (!same) continue;
        // The new ones take the places of the last of the old, and the rest are passed over.
        const uint32_t m = (uint32_t)now.size(), less = gone - m;
        for (uint32_t k = 0; k < m; k++) {
            const uint32_t at = get(b, list + 4 * (i + less + k));
            put(b, at, now[k] == ' ' ? 0x14 : 0x13);
            put(b, at + 4, now[k]);
        }
        put(b, get(b, list + 4 * (i - 1)) + 8, get(b, list + 4 * (i + less)));
        for (uint32_t k = i; k + less < n; k++) put(b, list + 4 * k, get(b, list + 4 * (k + less)));
        put(b, 0x54, n - less);
        break;
    }
    return b;
}

// Some of the disc has just been read.
void patch(uint64_t offset, uint8_t* to, uint32_t len) {
    static const std::vector<Text> texts = find_texts();
    for (const Text& t : texts) {
        if (offset >= t.at + t.own.size() || t.at >= offset + len) continue;
        const std::vector<uint8_t> now = reworded(t, prompts());
        const uint64_t a = std::max(offset, t.at), b = std::min(offset + len, t.at + now.size());
        memcpy(to + (a - offset), &now[(size_t)(a - t.at)], (size_t)(b - a));
    }
}
const bool g_set = (g_disc_patch = patch, true);
}  // namespace
