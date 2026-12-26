// palmlay_logic.h - G3: how the palm and the fingers lie on a held prop (plan 2026-12-15-one-sword-one-rifle-one-hold.md). Jay: "I simply want to be able
// to grab the body of the bucket anywhere". A prop is held WHERE the hand took it; a zone (grab_zones.inc, PROPS) never moves the grip, it only says
// how a hand that is already there lies on it. No zone: the palm flat to the surface. Pure; tests/palmlay_logic_test.cpp runs it.
#pragma once
#include <cctype>
#include <cstring>

#include "physhold_logic.h"

namespace lay {

using heavy::V3; using heavy::Add; using heavy::Sub; using heavy::Mul; using heavy::Dot; using heavy::Cross; using heavy::Len; using heavy::Norm;
using hold::Q;

#include "grab_zones.inc"

// palm = the way the palm faces, fingers = the way the fingertips go (0 0 0 = as the hand has them); either = the fingers may go the other way too
struct Lie { V3 palm, fingers; bool either = false; const char* what = ""; };
constexpr float kZoneM = 0.06f;        // the held point is this near a zone, or it is none
constexpr float kMostRad = 1.2f;       // the drawn hand turns at most this far from the wrist: more looks broken
constexpr float kFacing = 0.35f;       // the palm must already face the zone's way (cos), or that zone is not how it is held

inline bool SameMesh(const char* a, const char* row)
{
    size_t n = std::strlen(a);
    if (n > 4 && a[n - 4] == '.') { n -= 4; }
    if (std::strlen(row) != n) { return false; }
    for (size_t i = 0; i < n; ++i) { if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(row[i]))) { return false; } }
    return true;
}
// p = the held point, faces = the way the palm faces now; both in the mesh's frame.
inline bool ZoneAt(const char* mesh, V3 p, V3 faces, Lie* out)
{
    float best = kZoneM;
    bool got = false;
    for (const GrabZone& z : kGrabZones) {
        if (!SameMesh(mesh, z.mesh)) { continue; }
        const V3 a = { z.a[0], z.a[1], z.a[2] }, b = { z.b[0], z.b[1], z.b[2] };
        V3 palm = { z.palm[0], z.palm[1], z.palm[2] }, fingers = { z.fingers[0], z.fingers[1], z.fingers[2] }, on;
        if (z.shape == kGrabRing) {
            const V3 ax = Norm(b), d = Sub(p, a), flat = Sub(d, Mul(ax, Dot(d, ax)));
            if (Len(flat) < 1e-3f) { continue; }
            const V3 out3 = Norm(flat), round = Cross(ax, out3);
            on = Add(a, Mul(out3, z.radiusM));
            const auto there = [&](V3 v) { return Add(Add(Mul(out3, v.x), Mul(ax, v.y)), Mul(round, v.z)); };
            palm = there(palm);
            fingers = there(fingers);
        } else {
            const V3 l = Sub(b, a);
            const float ll = Dot(l, l), t = ll > 1e-9f ? std::fmax(0.0f, std::fmin(1.0f, Dot(Sub(p, a), l) / ll)) : 0.0f;
            on = Add(a, Mul(l, t));
        }
        const float off = Len(Sub(p, on));
        if (off >= best || Len(palm) < 0.5f || Dot(Norm(palm), faces) < kFacing) { continue; }
        best = off;
        got = true;
        out->palm = Norm(palm);
        out->fingers = Len(fingers) > 0.5f ? Norm(fingers) : V3{};
        // round a side or along a bar the hand goes either way; over a rim or an edge the fingers have ONE way
        out->either = z.kind == kGrabWall || z.kind == kGrabHandle;
        out->what = z.what;
    }
    return got;
}

// The hand's basis (x = along the fingers, z = out of the BACK of the hand; palmSide -1 = the palm faces -z, as both our hands are drawn) laid as `l`
// says, from how it is drawn now. Turned at most kMostRad.
inline Q LayHand(Q drawn, const Lie& l, float palmSide)
{
    const V3 z = Mul(Norm(l.palm), palmSide), nowX = hold::Rot(drawn, { 1, 0, 0 });
    V3 want = Len(l.fingers) > 0.5f ? l.fingers : nowX;
    if (l.either && Dot(want, nowX) < 0.0f) { want = Mul(want, -1.0f); }
    V3 x = Sub(want, Mul(z, Dot(want, z)));
    if (Len(x) < 0.1f) { x = Sub(nowX, Mul(z, Dot(nowX, z))); }
    if (Len(x) < 0.1f) { return drawn; }
    x = Norm(x);
    const V3 y = Cross(z, x);
    const float m[9] = { x.x, y.x, z.x, x.y, y.y, z.y, x.z, y.z, z.z };
    const V3 turn = hold::Log(hold::MulQ(hold::FromR(m), hold::Conj(drawn)));
    const float a = Len(turn);
    return a > kMostRad ? hold::NormQ(hold::MulQ(hold::Exp(Mul(turn, kMostRad / a)), drawn)) : hold::FromR(m);
}
// from a to b, u 0..1
inline Q Between(Q a, Q b, float u)
{
    return u >= 1.0f ? b : hold::NormQ(hold::MulQ(hold::Exp(Mul(hold::Log(hold::MulQ(b, hold::Conj(a))), std::fmax(0.0f, u))), a));
}

// The grip jumps to a handle (12 cm) only where there is a real one: a fuel can's, a tool box's. A lid or a shell is none, and a bucket's wire is not
// either (Jay: "no bucket handle"). part = the part's name, family = its family's key (PROPS' tables).
inline bool RealHandle(const char* part, const char* family)
{
    return part && std::strstr(part, "handle") && !(family && (std::strncmp(family, "bucket", 6) == 0 || std::strcmp(family, "paint_can") == 0));
}

// ---- putting down ----
// A prop let go while it stands on something and hardly moves is left standing: no kick, no slide, no tip from the hand's last tremble.
constexpr float kPutMps = 0.35f, kPutRadS = 1.5f;
inline bool PutDown(int contacts, float v, float w) { return contacts > 0 && v < kPutMps && w < kPutRadS; }

}  // namespace lay
