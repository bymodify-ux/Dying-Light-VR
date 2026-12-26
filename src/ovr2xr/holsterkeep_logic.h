// holsterkeep_logic.h - the holsters as text (dlvr\holsters.txt): what sits where, so a load, a death or a new session can put it back.
// Pure: no Windows, no logging (src/tests/holsterkeep_logic_test.cpp). One line per filled slot; an unknown or damaged line is skipped.
//   weapon <slot> <itemID> <type> <home 0|1> <mesh> <hang ok 0|1> <24 floats: rot 9, mhm 12, dp 3>
//   vest <slot> <itemID> <type> <kind> <mesh>
// home = 1: the weapon was in a hand when this was written; the slot is where it was drawn from.
#pragma once
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace holsterkeep {

constexpr int kWeapons = 8, kVest = 7, kHangN = 24;

struct Weapon { int id = -1; int type = -1; bool home = false; char mesh[128] = {}; bool hangOk = false; float hang[kHangN] = {}; };
struct Vest { int id = -1; int type = -1; int kind = 0; char mesh[128] = {}; };
struct Data { Weapon w[kWeapons]; Vest v[kVest]; };

inline bool MeshOk(const char* m)
{
    const size_t n = m ? std::strlen(m) : 0;
    if (n < 5 || n >= 128) { return false; }
    for (const char* p = m; *p; ++p) { if (*p <= ' ' || *p > '~') { return false; } }
    return true;
}

inline std::string Format(const Data& d)
{
    std::string s = "# Dying Light VR - what is in the holsters. Written by the mod.\n";
    char b[320];
    for (int i = 0; i < kWeapons; ++i) {
        const Weapon& w = d.w[i];
        if (w.id < 0 || !MeshOk(w.mesh)) { continue; }
        std::snprintf(b, sizeof(b), "weapon %d %d %d %d %s %d", i, w.id, w.type, w.home ? 1 : 0, w.mesh, w.hangOk ? 1 : 0);
        s += b;
        for (float f : w.hang) { std::snprintf(b, sizeof(b), " %.5f", static_cast<double>(f)); s += b; }
        s += "\n";
    }
    for (int i = 0; i < kVest; ++i) {
        const Vest& v = d.v[i];
        if (v.id < 0 || !MeshOk(v.mesh)) { continue; }
        std::snprintf(b, sizeof(b), "vest %d %d %d %d %s\n", i, v.id, v.type, v.kind, v.mesh);
        s += b;
    }
    return s;
}

inline bool NextTok(const char*& p, char* out, size_t n)
{
    while (*p == ' ') { ++p; }
    size_t k = 0;
    while (*p && *p != ' ' && *p != '\n' && *p != '\r') { if (k + 1 >= n) { return false; } out[k++] = *p++; }
    out[k] = 0;
    return k > 0;
}
inline bool NextInt(const char*& p, int* v)
{
    char t[32], *e = nullptr;
    if (!NextTok(p, t, sizeof(t))) { return false; }
    const long x = std::strtol(t, &e, 10);
    if (!e || *e) { return false; }
    *v = static_cast<int>(x);
    return true;
}
inline bool NextFloat(const char*& p, float* v)
{
    char t[48], *e = nullptr;
    if (!NextTok(p, t, sizeof(t))) { return false; }
    *v = std::strtof(t, &e);
    return e && !*e && std::isfinite(*v) && std::fabs(*v) < 100.0f;
}

// Rows read. A row past the arrays, without a real ID or cut short is skipped whole.
inline int Parse(const char* text, Data* d)
{
    *d = Data{};
    int rows = 0;
    for (const char* line = text; line && *line;) {
        const char* p = line;
        char word[16];
        int slot = -1, home = 0, ok = 0;
        if (NextTok(p, word, sizeof(word))) {
            if (!std::strcmp(word, "weapon")) {
                Weapon w;
                bool good = NextInt(p, &slot) && NextInt(p, &w.id) && NextInt(p, &w.type) && NextInt(p, &home) &&
                            NextTok(p, w.mesh, sizeof(w.mesh)) && NextInt(p, &ok);
                for (float& f : w.hang) { good = good && NextFloat(p, &f); }
                w.home = home != 0;
                w.hangOk = ok != 0;
                if (good && slot >= 0 && slot < kWeapons && w.id >= 0 && MeshOk(w.mesh)) { d->w[slot] = w; ++rows; }
            } else if (!std::strcmp(word, "vest")) {
                Vest v;
                const bool good = NextInt(p, &slot) && NextInt(p, &v.id) && NextInt(p, &v.type) && NextInt(p, &v.kind) &&
                                  NextTok(p, v.mesh, sizeof(v.mesh));
                if (good && slot >= 0 && slot < kVest && v.id >= 0 && MeshOk(v.mesh)) { d->v[slot] = v; ++rows; }
            }
        }
        line = std::strchr(line, '\n');
        if (line) { ++line; }
    }
    return rows;
}

}  // namespace holsterkeep
