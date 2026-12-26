// hitcam_logic.h - pure: what a hit does to the view (local test 4 S1, Jay: "dramatically shaking the camera, making me sick").
// The eye anchor of the rig map (world = anchor + Ry(yaw) (p - head)) moves with the player's feet, with the real head, and with whatever
// the game's hit reaction does to the body the camera sits on. Excess = what is left after the feet and the real head: the game's own jolt.
// Tested in tests/hitcam_logic_test.cpp.
#pragma once

#include <cmath>

namespace dlvr {
namespace hitcam {

struct V3 { float x = 0.0f, y = 0.0f, z = 0.0f; };
inline V3 Sub(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline float Len(V3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
// A tracking-space step in the world, as bodycombat::TrackingToWorld turns it (the same (cby, sby)).
inline V3 TurnStep(V3 d, float cby, float sby) { return { d.x * cby + d.z * sby, d.y, -d.x * sby + d.z * cby }; }

// One update: the eye anchor's step against the feet, less the real head's own step (turned into the world).
inline V3 Excess(V3 eye0, V3 feet0, V3 head0, V3 eye1, V3 feet1, V3 head1, float cby, float sby)
{
    const V3 body = Sub(Sub(eye1, feet1), Sub(eye0, feet0)), real = TurnStep(Sub(head1, head0), cby, sby);
    return Sub(body, real);
}
// The body yaw's step in degrees, -180..180.
inline float YawStepDeg(float cby0, float sby0, float cby1, float sby1)
{
    float d = (std::atan2(sby1, cby1) - std::atan2(sby0, cby0)) * 57.29578f;
    while (d > 180.0f) { d -= 360.0f; }
    while (d < -180.0f) { d += 360.0f; }
    return d;
}
// A hit reaction (a stagger), not a death (10..19, cinlook's DEATHLOOK) and not "none" (-1) or "not read" (-99).
inline bool IsHitReaction(long t) { return t >= 0 && !(t >= 10 && t <= 19); }
// After the reaction type goes back to none, the body settles for this long: still counted.
constexpr unsigned long long kSettleMs = 300;
// A step this big in one update is the reader catching up (a teleport, a load), not a jolt: left out.
constexpr float kTeleportM = 0.5f;

// ---- S1c: DRIFT OR BACK-AND-FORTH? The drawn camera's offset from the tracked eye, in the body's own frame (a turn of the body is no movement). ----
// In pieces of one second at most, a hit's as a calm second's, so that they compare: drift = from where a piece began to where it ended;
// back-and-forth = the rest of the way it went. A TURN = it went kTurnM back from where it had got to; its swing = the smaller of the ways before and
// after it, so a single start or stop swings little and a shake swings every time.
constexpr float kTurnM = 0.003f;
constexpr float kPieceMs = 1000.0f;
constexpr float kShortMs = 300.0f;      // a calm piece shorter than this says nothing about a second
constexpr float kRunMps = 1.5f;         // a calm second this fast is running
constexpr float kSnapDeg = 10.0f;       // a snap turn: the frame jumps, not the camera
inline V3 ToBody(V3 d, float cby, float sby) { return { d.x * cby - d.z * sby, d.y, d.x * sby + d.z * cby }; }   // TurnStep's way back
struct Split {
    float ms = 0.0f, feetM = 0.0f, eyeM = 0.0f;
    float driftM[3] = {}, backM[3] = {}, swingSum[3] = {}, swingMax[3] = {};   // x sideways, y up, z fore and aft
    unsigned turns[3] = {};
    void Join(const Split& o)
    {
        ms += o.ms; feetM += o.feetM; eyeM += o.eyeM;
        for (int k = 0; k < 3; ++k) {
            driftM[k] += o.driftM[k]; backM[k] += o.backM[k]; swingSum[k] += o.swingSum[k]; turns[k] += o.turns[k];
            swingMax[k] = std::fmax(swingMax[k], o.swingMax[k]);
        }
    }
    float PerS(float x) const { return ms > 0.0f ? x * 1000.0f / ms : 0.0f; }
    float Swing(int k) const { return turns[k] ? swingSum[k] / static_cast<float>(turns[k]) : 0.0f; }
    bool Ran() const { return PerS(feetM) >= kRunMps; }
};
class Splitter {
public:
    void Step(V3 off, float dtMs, float feetM, float eyeM)
    {
        const float p[3] = { off.x, off.y, off.z };
        m_s.ms += dtMs; m_s.feetM += feetM; m_s.eyeM += eyeM;
        for (int k = 0; k < 3; ++k) {
            Axis& a = m_a[k];
            if (!m_on) { a = Axis{}; a.from = a.at = a.ext = a.was = p[k]; continue; }
            a.way += std::fabs(p[k] - a.at);
            a.at = p[k];
            Turns(a, k);
        }
        m_on = true;
    }
    void Break() { Close(); m_on = false; }   // the camera was not read, or it jumped: what comes next begins anew
    Split Take()   // the piece so far; the next one goes on from here
    {
        Close();
        const Split s = m_s;
        m_s = Split{};
        return s;
    }
    float Ms() const { return m_s.ms; }
private:
    struct Axis { float from = 0.0f, at = 0.0f, way = 0.0f, ext = 0.0f, was = 0.0f, before = 0.0f, given = 0.0f; int dir = 0; };   // was = the last turning point
    void Close()
    {
        if (!m_on) { return; }
        for (int k = 0; k < 3; ++k) {
            Axis& a = m_a[k];
            const float net = std::fabs(a.at - a.from);
            m_s.driftM[k] += net;
            m_s.backM[k] += std::fmax(0.0f, a.way - net);
            a.from = a.at;
            a.way = 0.0f;
        }
    }
    void Turns(Axis& a, int k)
    {
        if (!a.dir) {
            if (std::fabs(a.at - a.was) < kTurnM) { return; }
            a.dir = a.at > a.was ? 1 : -1;
            a.ext = a.at;
        } else if ((a.at - a.ext) * static_cast<float>(a.dir) >= 0.0f) {
            a.ext = a.at;
        } else if (std::fabs(a.at - a.ext) >= kTurnM) {
            a.before = std::fabs(a.ext - a.was);
            a.was = a.ext;
            a.ext = a.at;
            a.dir = -a.dir;
            a.given = 0.0f;
            ++m_s.turns[k];
        }
        const float swing = std::fmin(a.before, std::fabs(a.ext - a.was));   // grows while it goes back
        if (swing > a.given) { m_s.swingSum[k] += swing - a.given; a.given = swing; m_s.swingMax[k] = std::fmax(m_s.swingMax[k], swing); }
    }
    Split m_s;
    Axis m_a[3];
    bool m_on = false;
};
// The last five calm seconds. All = all of them, Ran = those the player ran in.
struct Calm {
    static constexpr int kN = 5;
    Split s[kN];
    int at = 0;
    void Put(const Split& x) { if (x.ms < kShortMs) { return; } s[at] = x; at = (at + 1) % kN; }
    Split Sum(bool ranOnly) const
    {
        Split o;
        for (const Split& x : s) { if (x.ms > 0.0f && (!ranOnly || x.Ran())) { o.Join(x); } }
        return o;
    }
};

}  // namespace hitcam
}  // namespace dlvr
