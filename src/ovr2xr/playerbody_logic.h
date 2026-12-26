// playerbody_logic.h - H1 (plan 2026-12-15-one-sword-one-rifle-one-hold.md, section 7): the player's own body as solid shapes, and where a held prop
// stops against them. No engine, no Windows: playerbody.cpp and physhold.cpp feed it, tests/playerbody_logic_test.cpp runs it.
//
// THE BODY STOPS THE TARGET, NEVER THE PLAYER: the place a hand asks for is moved out of the body before the hold's joint gets it. Nothing here makes
// a force on the player. The target WALKS from where it was to where the hand is, a few cm at a time, so a prop pressed through the chest stays on
// the side it came from and slides round, as a solid thing does.
#pragma once
#include "physhold_logic.h"

namespace pbody {

using heavy::V3; using heavy::Add; using heavy::Sub; using heavy::Mul; using heavy::Dot; using heavy::Cross; using heavy::Len; using heavy::Norm;
using hold::Q; using hold::Rot; using hold::Conj; using hold::MulQ;

struct Cap { V3 a, b; float r = 0.0f; };          // a capsule, world
struct Pose { V3 pos; Q q; };
constexpr int kSolidsMax = 40;                     // the most one prop has (tire_b, a heap of three tyres: 36)
struct Solid { V3 c; Q q; V3 half; bool round = false; int axis = 1; };   // a box, or a cylinder about its axis, in some frame

// ---- the body, from the headset ----
enum Part { kHead = 0, kChest, kHips, kThighR, kThighL, kParts };
constexpr float kTorsoM = 0.50f;      // neck -> belt (holster_logic.h kHipTorsoM: measured 0.499 m)
constexpr float kThighM = 0.42f, kShinM = 0.47f;
// eye, neck: the headset's. hip: the holsters' hip anchor (the hips raised by the torso's length, so a lean or a squat moves it as a body does).
// fwd: where the BODY faces (not the head), flat. feetY: the ground under the player. All world.
inline void Build(V3 eye, V3 neck, V3 hip, V3 fwd, float feetY, Cap out[kParts])
{
    fwd.y = 0.0f;
    fwd = Len(fwd) > 1e-3f ? Norm(fwd) : V3{ 0.0f, 0.0f, -1.0f };
    const V3 right = { -fwd.z, 0.0f, fwd.x };
    V3 belt = { hip.x, std::fmax(hip.y - kTorsoM, feetY + 0.30f), hip.z };
    const V3 head = Add(neck, Mul(Sub(eye, neck), 0.35f));
    out[kHead] = { { head.x, head.y + 0.08f, head.z }, { head.x, head.y + 0.01f, head.z }, 0.095f };
    const V3 spine = Sub(belt, neck), front = Mul(fwd, 0.03f);
    out[kChest] = { Add(Add(neck, Mul(spine, 0.32f)), front), Add(Add(neck, Mul(spine, 0.68f)), front), 0.13f };
    const V3 hips = { belt.x, belt.y - 0.06f, belt.z };
    out[kHips] = { Sub(hips, Mul(right, 0.06f)), Add(hips, Mul(right, 0.06f)), 0.125f };
    // the thighs: down to the knees; lower than standing, the knees go forward (a squat, a chair)
    const float top = belt.y - 0.12f, drop = std::fmax(0.0f, std::fmin(kThighM, top - (feetY + kShinM))), ahead = std::sqrt(std::fmax(0.0f, kThighM * kThighM - drop * drop));
    for (int s = 0; s < 2; ++s) {
        const V3 a = Add({ belt.x, top, belt.z }, Mul(right, s ? -0.09f : 0.09f));
        out[kThighR + s] = { a, Add(Add(a, Mul(fwd, ahead)), { 0.0f, -drop, 0.0f }), 0.075f };
    }
}

// ---- how deep a body shape is in a solid ----
// n = out of the solid at that point: the solid moves along -n to clear it. Negative = the gap between them.
inline float Depth(const Solid& s, const Pose& at, const Cap& c, V3* n)
{
    const Q q = MulQ(at.q, s.q), iq = Conj(q);
    const V3 centre = Add(at.pos, Rot(at.q, s.c));
    const V3 a = Rot(iq, Sub(c.a, centre)), b = Rot(iq, Sub(c.b, centre));
    {   // far apart: no need to look closely
        const V3 d = Sub(b, a);
        const float dd = Dot(d, d), t = dd > 1e-9f ? std::fmax(0.0f, std::fmin(1.0f, -Dot(a, d) / dd)) : 0.0f;
        const float apart = Len(Add(a, Mul(d, t))) - Len(s.half) - c.r;
        if (apart > 0.0f) { *n = {}; return -apart; }
    }
    const float mn[3] = { -s.half.x, -s.half.y, -s.half.z }, mx[3] = { s.half.x, s.half.y, s.half.z };
    heavy::Shape sh;
    if (s.round) { const float h[3] = { s.half.x, s.half.y, s.half.z }; sh.kind = heavy::Kind::Round; sh.axis = s.axis; sh.radius = 0.5f * (h[(s.axis + 1) % 3] + h[(s.axis + 2) % 3]); }
    float best = -1e9f;
    V3 bn;
    constexpr int kN = 7;
    for (int i = 0; i < kN; ++i) {
        const V3 p = Add(a, Mul(Sub(b, a), static_cast<float>(i) / (kN - 1)));
        const V3 on = hold::OnShape(mn, mx, sh, p), d = Sub(p, on);
        bool in = std::fabs(p.x) < s.half.x && std::fabs(p.y) < s.half.y && std::fabs(p.z) < s.half.z;
        if (in && s.round) { const float v[3] = { p.x, p.y, p.z }; const float u = v[(s.axis + 1) % 3], w = v[(s.axis + 2) % 3]; in = u * u + w * w < sh.radius * sh.radius; }
        const float l = Len(d), depth = c.r + (in ? l : -l);
        if (depth > best) { best = depth; bn = l > 1e-5f ? Mul(d, (in ? -1.0f : 1.0f) / l) : Norm(p); }
    }
    *n = Rot(q, bn);
    return best;
}
inline float Deepest(const Solid* s, int ns, const Pose& at, const Cap* c, int nc, V3* n, int* part = nullptr)
{
    float best = -1e9f;
    for (int i = 0; i < ns; ++i) {
        for (int k = 0; k < nc; ++k) {
            V3 m;
            const float d = Depth(s[i], at, c[k], &m);
            if (d > best) { best = d; *n = m; if (part) { *part = k; } }
        }
    }
    return best;
}

// ---- where a held prop stops ----
constexpr float kStepM = 0.03f;            // the walk: well under any body shape's thickness
constexpr float kWarpM = 0.75f;            // further in one update = a teleport, not a move
constexpr float kOutMps = 0.5f;            // a prop taken while it is already in the body comes out this fast
constexpr float kSlideMps = 4.0f;          // what the body held off comes round it, or back to the hand, no faster than this on top of the hand's own move
constexpr uint64_t kRoundMs = 300;         // the hand has been clear of the body this long, and the prop is still stuck behind it: it goes to the hand
// K3: it goes ROUND the body to a hand that is behind it. Only when it finds no way for this long does it go through, as before.
constexpr uint64_t kNoWayMs = 1500;
constexpr float kLeanInM = 0.008f;         // asked for this far into the skin: the hand's strength then presses it there (Touches() keeps it out)
struct Stop { bool on = false, through = false; V3 rel, wanted; float yaw = 0.0f, allow = 0.0f; uint64_t freeAt = 0; float moved = 0.0f; int part = -1; float side = 0.0f; };
inline V3 TurnY(V3 v, float a) { const float c = std::cos(a), s = std::sin(a); return { v.x * c + v.z * s, v.y, -v.x * s + v.z * c }; }
// want = where the hands would have the prop's frame, turned as `turn`; chest = a point that moves with the body; yaw = the world's turn under the
// player (the stick). Returns where it goes; s.moved = how far the body held it off.
inline V3 StopAt(Stop& s, V3 want, Q turn, const Solid* so, int ns, const Cap* c, int nc, V3 chest, float yaw, uint64_t now, float dt, bool round = false)
{
    V3 n;
    if (ns <= 0 || nc <= 0 || !heavy::Finite(want) || !heavy::Finite(chest)) { s = Stop{}; return want; }
    const float wantIn = Deepest(so, ns, { want, turn }, c, nc, &n);
    if (!s.on) { s = Stop{}; s.on = true; s.allow = std::fmax(0.0f, wantIn); s.rel = s.wanted = Sub(want, chest); s.yaw = yaw; }
    s.allow = std::fmax(round ? kLeanInM : 0.0f, s.allow - kOutMps * std::fmax(0.0f, std::fmin(dt, 0.1f)));
    V3 at = Add(chest, TurnY(s.rel, yaw - s.yaw));
    const V3 wasWanted = Add(chest, TurnY(s.wanted, yaw - s.yaw));
    float room = Len(Sub(want, wasWanted)) + kSlideMps * std::fmax(0.0f, std::fmin(dt, 0.1f)) + 0.002f;
    if (Len(Sub(want, round ? wasWanted : at)) > kWarpM) { at = want; room = kWarpM; }   // K3: the HAND went that far; a prop far behind it is only held up
    s.part = -1;
    const V3 way = Sub(want, at);
    const int steps = 1 + static_cast<int>(Len(way) / kStepM);
    for (int i = 0; i < steps && room > 0.0f; ++i) {
        const V3 before = at;
        // each step goes for the target from where it is now: that is the slide
        const V3 left = Sub(want, at);
        at = Add(at, Mul(left, std::fmin(1.0f / static_cast<float>(steps - i), room / std::fmax(1e-6f, Len(left)))));
        const auto clear = [&]() {
            bool met = false;
            for (int k = 0; k < 6 && !s.through; ++k) {
                int part = -1;
                const float in = Deepest(so, ns, { at, turn }, c, nc, &n, &part) - s.allow;
                if (in <= 0.0005f) { break; }
                at = Sub(at, Mul(n, in));
                s.part = part;
                met = true;
            }
            return met;
        };
        const V3 off3 = Sub(want, at);
        if (clear() && round && s.freeAt && now - s.freeAt >= kRoundMs) {   // it is in the way: along the body, always the same way round
            const V3 t = { -n.z, 0.0f, n.x };
            if (Len(t) > 0.2f) {
                if (s.side == 0.0f) { s.side = Dot(t, off3) < 0.0f ? -1.0f : 1.0f; }
                at = Add(at, Mul(Norm(t), s.side * std::fmin(kStepM, room)));
                clear();
            }
        }
        room -= std::fmax(Len(Sub(at, before)), 1e-4f);
    }
    const float off = Len(Sub(want, at));
    if (wantIn > s.allow || off < 0.02f) { s.freeAt = 0; s.through = false; s.side = 0.0f; }
    else if (!s.freeAt) { s.freeAt = now; }
    else if (now - s.freeAt >= kRoundMs + (round ? kNoWayMs : 0)) { s.through = true; }
    s.rel = Sub(at, chest);
    s.wanted = Sub(want, chest);
    s.yaw = yaw;
    s.moved = Len(Sub(want, at));
    return at;
}

// ---- K3: where the prop itself meets the body ----
// Up to six places, the deepest first; a place still kNearM off counts, so the prop is stopped AT the skin and not in it. Three places along each body
// shape: what lies against the chest lies there flat and does not rock.
constexpr float kNearM = 0.04f;
inline int Touches(const Solid* so, int ns, const Pose& at, const Cap* c, int nc, hold::Touch out[hold::kTouches])
{
    float deep[hold::kTouches];
    int n = 0;
    for (int k = 0; k < nc; ++k) {
        for (int i = 0; i < 3; ++i) {
            const V3 p = Add(c[k].a, Mul(Sub(c[k].b, c[k].a), 0.5f * i));
            const Cap ball = { p, p, c[k].r };
            float best = -kNearM;
            V3 bn;
            for (int s = 0; s < ns; ++s) { V3 m; const float d = Depth(so[s], at, ball, &m); if (d > best && Len(m) > 0.5f) { best = d; bn = m; } }
            if (best <= -kNearM) { continue; }
            int j = n < hold::kTouches ? n++ : hold::kTouches;
            if (j == hold::kTouches) { if (deep[j - 1] >= best) { continue; } --j; }
            for (; j > 0 && deep[j - 1] < best; --j) { deep[j] = deep[j - 1]; out[j] = out[j - 1]; }
            const V3 skin = Sub(p, Mul(bn, c[k].r)), on = Add(skin, Mul(bn, best));   // the skin toward the prop; the prop's own surface there
            deep[j] = best;
            out[j] = { Rot(Conj(at.q), Sub(on, at.pos)), skin, Mul(bn, -1.0f) };
        }
    }
    return n;
}

// ---- a loose prop or a limb that comes in ----
// The impulse (N s) along -n that stops it and lets it drift out. in = how deep, vIn = its speed INTO the body against the body's own. Only what moves
// by itself (own): a body that leans on a resting thing is not pushed and does not push.
constexpr float kOwnMps = 0.3f, kOutSoftMps = 0.4f, kPushMaxNs = 12.0f;
inline float OutImpulse(float mass, float in, float vIn, float own)
{
    if (!(mass > 0.0f) || !(in > 0.0f) || !(own > kOwnMps) || !std::isfinite(vIn)) { return 0.0f; }
    const float dv = vIn + std::fmin(kOutSoftMps, in * 4.0f);
    return dv > 0.0f ? std::fmin(mass * dv, kPushMaxNs) : 0.0f;
}

// K3: what is in the body is pushed OUT to the skin, not only slowed (test 45: a 20 kg barrel stayed 0.36 m inside the thigh). What flies in is stopped
// whole. What RESTS there and is more than 3 cm in goes out with the strength of a leg (150 N): a barrel slides off, a table one leans over stays.
constexpr float kRestInM = 0.03f, kExpelMps = 1.2f, kRestNs = 6.0f, kMostInMps = 15.0f;
inline float ExpelImpulse(float mass, float in, float vIn, float own)
{
    if (!(mass > 0.0f) || !(in > 0.0f) || !std::isfinite(vIn) || !std::isfinite(own)) { return 0.0f; }
    const bool rests = !(own > kOwnMps);
    if (rests && in < kRestInM) { return 0.0f; }
    const float dv = std::fmin(kMostInMps, vIn) + std::fmin(kExpelMps, in * 6.0f);
    return dv <= 0.0f ? 0.0f : rests ? std::fmin(mass * dv, kRestNs) : mass * dv;
}

}  // namespace pbody
