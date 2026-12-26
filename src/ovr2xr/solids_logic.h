// solids_logic.h - N2 (plan 2026-12-15-one-sword-one-rifle-one-hold.md section 13): a tool - a hand, a held weapon - against ALL the solids a prop really has
// (playerbody.h SolidsOf: floor and walls, fitting boxes, or the one plain box / cylinder). Pure; tests/solids_logic_test.cpp runs it.
//
// THIN WALLS: a bucket's wall is 14 mm thick, a hand at 2 m/s goes 22 mm in an update. The nearest face of a wall that is half gone through is the wrong
// one: the hand would pop out inside. So the face that was met first is remembered, and holds until the tool is off it or beside it.
#pragma once
#include "playerbody_logic.h"

namespace solids {

using namespace pbody;

constexpr float kThinHalfM = 0.03f;      // thinner than 6 cm: the way the tool came from says which face it met
constexpr float kHoldDeepM = 0.30f;      // held off a remembered face at most this far: deeper, the hand is somewhere else
constexpr float kBesideM = 0.005f;
constexpr float kRidgeM = 0.02f;         // two faces as near as this to each other share the way out
constexpr int kSamples = 9;

struct Memory { const void* obj = nullptr; int solid = -1, axis = 0; float sign = 1.0f; };
struct Hit { bool on = false; float pen = 0.0f; V3 at, n; int solid = -1, part = -1; };   // world; n = out of the prop

inline float Get(V3 v, int k) { return k == 0 ? v.x : k == 1 ? v.y : v.z; }
inline V3 Axis(int k, float s) { return { k == 0 ? s : 0.0f, k == 1 ? s : 0.0f, k == 2 ? s : 0.0f }; }
inline V3 Local(const Solid& s, V3 p) { return Rot(Conj(s.q), Sub(p, s.c)); }

// How deep the tool is behind ONE face of a box, over that face only.
inline Hit Behind(const Solid& s, int axis, float sign, const Cap* tool, int nt)
{
    Hit h;
    const float half = Get(s.half, axis);
    for (int k = 0; k < nt; ++k) {
        for (int i = 0; i < kSamples; ++i) {
            const V3 w = Add(tool[k].a, Mul(Sub(tool[k].b, tool[k].a), i / static_cast<float>(kSamples - 1))), l = Local(s, w);
            bool over = true;
            for (int j = 0; j < 3; ++j) { if (j != axis && std::fabs(Get(l, j)) > Get(s.half, j) + kBesideM) { over = false; } }
            const float off = sign * Get(l, axis) - half, pen = tool[k].r - off;
            if (!over || pen <= h.pen || pen > kHoldDeepM) { continue; }
            h.on = true;
            h.pen = pen;
            h.n = Rot(s.q, Axis(axis, sign));
            h.at = Sub(w, Mul(h.n, off));
            h.part = k;
        }
    }
    return h;
}
inline bool Covered(const Solid* s, int ns, int but, V3 p)
{
    for (int i = 0; i < ns; ++i) {
        const V3 l = Local(s[i], p);
        if (i != but && std::fabs(l.x) <= s[i].half.x && std::fabs(l.y) <= s[i].half.y && std::fabs(l.z) <= s[i].half.z) { return true; }
    }
    return false;
}
// The deepest place of the tool in the prop. s = its solids in the world; vel = how fast each part of the tool moves against the prop (null = not known).
inline Hit Meet(Memory& m, const void* obj, const Solid* s, int ns, const Cap* tool, const V3* vel, int nt)
{
    if (m.obj == obj && m.solid >= 0 && m.solid < ns && ns > 1) {
        // the face it is on, and those beside it that look about the same way (a hand that slides round a bucket goes from wall to wall)
        struct Side { Hit h; Memory m; V3 mid; } f[12];
        int nf = 0, ref = -1;
        const V3 was = Rot(s[m.solid].q, Axis(m.axis, m.sign));
        for (int i = 0; i < ns; ++i) {
            for (int a = 0; a < 3; ++a) {
                for (int g = -1; g < 2; g += 2) {
                    const float sg = static_cast<float>(g);
                    const V3 n = Rot(s[i].q, Axis(a, sg));
                    const bool own = i == m.solid && a == m.axis && sg == m.sign;
                    if ((!own && Dot(n, was) < 0.6f) || nf >= 12) { continue; }
                    const Hit t = Behind(s[i], a, sg, tool, nt);
                    if (!t.on) { continue; }
                    const V3 mid = Add(s[i].c, Mul(n, Get(s[i].half, a)));
                    if (!own && Covered(s, ns, i, Add(mid, Mul(n, 0.002f)))) { continue; }   // the end of a wall, inside the next one: nobody can touch it
                    if (own) { ref = nf; }
                    f[nf++] = { t, Memory{ obj, i, a, sg }, mid };
                }
            }
        }
        if (nf > 0) {
            int least = 0;
            for (int i = 1; i < nf; ++i) { if (f[i].h.pen < f[least].h.pen) { least = i; } }
            if (ref < 0) { ref = least; }
            // b stands out past a's plane: the two make a hollow, and the tool has to be off both. Else a ridge: off one is enough.
            const auto hollow = [&](const Side& a, const Side& b) { return Dot(Sub(b.mid, a.mid), a.h.n) > 0.002f; };
            if (f[least].h.pen < f[ref].h.pen - 0.005f && !hollow(f[ref], f[least])) { ref = least; }
            const Side& r = f[ref];
            V3 way;
            for (int i = 0; i < nf; ++i) {   // round a ridge: from the one way out to the other little by little
                if (!hollow(r, f[i])) { way = Add(way, Mul(f[i].h.n, std::fmax(0.0f, 1.0f - std::fabs(f[i].h.pen - r.h.pen) / kRidgeM))); }
            }
            way = Norm(way);
            float go = 1e9f;
            for (int i = 0; i < nf; ++i) { const float c = Dot(way, f[i].h.n); if (c > 0.5f && !hollow(r, f[i])) { go = std::fmin(go, f[i].h.pen / c); } }
            V3 out = Mul(way, go);
            for (int k = 0; k < 4; ++k) {
                for (int i = 0; i < nf; ++i) {
                    const float more = f[i].h.pen - Dot(out, f[i].h.n);
                    if (more > 0.0f && f[i].h.pen < r.h.pen + 0.06f && hollow(r, f[i])) { out = Add(out, Mul(f[i].h.n, more)); }
                }
            }
            Hit h = r.h;
            h.solid = r.m.solid;
            m = r.m;
            if (Len(out) > 1e-5f) { h.pen = Len(out); h.n = Norm(out); }
            return h;
        }
    }
    m = Memory{};
    Hit h;
    for (int i = 0; i < ns; ++i) {
        const float mn[3] = { -s[i].half.x, -s[i].half.y, -s[i].half.z }, mx[3] = { s[i].half.x, s[i].half.y, s[i].half.z };
        const float reach = Len(s[i].half);
        for (int k = 0; k < nt; ++k) {
            const V3 a = Local(s[i], tool[k].a), b = Local(s[i], tool[k].b);
            if (Len(Mul(Add(a, b), 0.5f)) > reach + 0.5f * Len(Sub(b, a)) + tool[k].r) { continue; }
            const heavy::CapsuleContact c = heavy::CapsuleVsShape(mn, mx, s[i].round, s[i].axis, a, b, tool[k].r);
            if (c.pen <= 0.0f) { continue; }
            float pen = c.pen;
            V3 n = c.normal, at = c.point;
            int axis = -1;
            if (Len(n) < 0.5f) {   // exactly on the surface: the face it is on
                float least = 1e9f;
                for (int j = 0; j < 3; ++j) { const float d = std::fabs(Get(s[i].half, j) - std::fabs(Get(at, j))); if (d < least) { least = d; axis = j; } }
                n = Axis(axis, Get(at, axis) < 0.0f ? -1.0f : 1.0f);
            }
            for (int j = 0; j < 3; ++j) { if (std::fabs(Get(n, j)) > 0.95f) { axis = j; } }
            if (ns > 1 && axis >= 0 && vel && Get(s[i].half, axis) < kThinHalfM && Dot(Rot(Conj(s[i].q), vel[k]), n) > 0.2f) {   // it moves OUT of the nearest face: it came from the other side
                const Hit o = Behind(s[i], axis, Get(n, axis) > 0.0f ? -1.0f : 1.0f, &tool[k], 1);
                if (o.on) { pen = o.pen; n = Mul(n, -1.0f); at = Local(s[i], o.at); }
            }
            if (pen <= h.pen) { continue; }
            h.on = true;
            h.pen = pen;
            h.solid = i;
            h.part = k;
            h.n = Norm(Rot(s[i].q, n));
            h.at = Add(s[i].c, Rot(s[i].q, at));
            if (ns > 1 && axis >= 0) { m = Memory{ obj, i, axis, Get(n, axis) > 0.0f ? 1.0f : -1.0f }; } else { m = Memory{}; }
        }
    }
    return h;
}
// The point of the solids' surface nearest p, and how far it is.
inline float Nearest(const Solid* s, int ns, V3 p, V3* on)
{
    float best = 1e9f;
    for (int i = 0; i < ns; ++i) {
        const float mn[3] = { -s[i].half.x, -s[i].half.y, -s[i].half.z }, mx[3] = { s[i].half.x, s[i].half.y, s[i].half.z };
        heavy::Shape sh;
        if (s[i].round) { sh.kind = heavy::Kind::Round; sh.axis = s[i].axis; sh.radius = 0.5f * (Get(s[i].half, (s[i].axis + 1) % 3) + Get(s[i].half, (s[i].axis + 2) % 3)); }
        const V3 q = Add(s[i].c, Rot(s[i].q, hold::OnShape(mn, mx, sh, Local(s[i], p))));
        const float d = Len(Sub(q, p));
        if (d < best) { best = d; *on = q; }
    }
    return best;
}
// The first box the line a -> b goes into (a cylinder counts as its box): where, its face, and how long the line stays in THAT box.
inline bool Line(const Solid* s, int ns, V3 a, V3 b, V3* at, V3* n, float* through)
{
    const float l = Len(Sub(b, a));
    float best = 2.0f;
    for (int i = 0; i < ns && l > 1e-4f; ++i) {
        const V3 p = Local(s[i], a), d = Sub(Local(s[i], b), p);
        float in = -1e9f, out = 1e9f;
        int ax = -1;
        bool miss = false;
        for (int k = 0; k < 3; ++k) {
            const float o = Get(p, k), v = Get(d, k), h = Get(s[i].half, k);
            if (std::fabs(v) < 1e-7f) { miss = miss || std::fabs(o) > h; continue; }
            const float t0 = ((v > 0.0f ? -h : h) - o) / v, t1 = ((v > 0.0f ? h : -h) - o) / v;
            if (t0 > in) { in = t0; ax = k; }
            out = std::fmin(out, t1);
        }
        if (miss || ax < 0 || in > out || in < 0.0f || in > 1.0f || in >= best) { continue; }
        best = in;
        *at = Add(a, Mul(Sub(b, a), in));
        *n = Rot(s[i].q, Axis(ax, Get(d, ax) > 0.0f ? -1.0f : 1.0f));
        *through = (out - in) * l;
    }
    return best <= 1.0f;
}

}  // namespace solids
