// propkick_logic.h - K1 (plan 2026-12-15-one-sword-one-rifle-one-hold.md section 10): the kick is a physical blow. Pure; propkick.cpp feeds it,
// tests/propkick_logic_test.cpp runs it.
//
// THE LEG IS WHAT IS DRAWN: shin and foot as two capsules between the joints of the player's own model, swept from one update to the next. The blow is two
// masses meeting (heavy::StrikeImpulse): a person's leg with 10 kg behind it, 25 kg when the whole body goes with it (a dropkick, a slide).
#pragma once
#include <cstdint>

#include "playerbody_logic.h"
#include "proppush_logic.h"

namespace kick {

using heavy::V3; using heavy::Add; using heavy::Sub; using heavy::Mul; using heavy::Dot; using heavy::Len; using heavy::Norm;

// the game's DefensiveController states (INV-491)
enum State { kAir = 1, kStand = 2, kMedium = 3, kLow = 4, kDrop = 5, kDropUp = 6, kDropUpFast = 7, kSlideBegin = 8, kSlideLoop = 9, kSlideKick = 10, kSlideEnd = 11 };
constexpr float kLegKg = 10.0f, kBodyKg = 25.0f;
constexpr float kMinMps = 6.0f;             // a kick that lands is never slower than this, whatever the animation does at that moment
constexpr float kTouchMps = 1.0f;           // ... but the foot has to be going INTO the thing
constexpr float kStepOnMps = 2.5f;          // getting up, a slide, a real foot: its own speed, and only what really is a kick
constexpr float kLightKg = 15.0f;           // up to this it is a ball: aimed, through its middle
constexpr float kMaxMps = 20.0f;            // nothing leaves a foot faster
constexpr float kPartMaxMps = 15.0f;        // K5: a ragdoll's part no faster than this from a shove of ours
constexpr float kLowDeg = 8.0f, kHighDeg = 40.0f;   // how steep a ball leaves the foot

inline bool On(int s) { return s >= kAir && s <= kSlideEnd; }
inline bool IsKick(int s) { return (s >= kAir && s <= kDrop) || s == kSlideKick; }
inline float Kg(int s) { return s >= kDrop && s <= kSlideEnd ? kBodyKg : kLegKg; }
// Is state b, coming right after a, a new blow? (a slide that ends in a kick is two: the legs going in, and the kick)
inline bool NewBlow(int a, int b) { return On(b) && (!On(a) || (b == kSlideKick && a != kSlideKick)); }
// How fast the leg hits: real = its speed into the thing. 0 = it does not.
inline float Speed(int state, bool tracker, float real)
{
    if (!std::isfinite(real) || real > 60.0f) { return 0.0f; }
    if (tracker || !IsKick(state)) { return real >= kStepOnMps ? real : 0.0f; }
    return real >= kTouchMps ? std::fmax(real, kMinMps) : 0.0f;
}
// The speed (m/s) a thing of M kg leaves with.
inline float LeaveMps(float kg, float M, float v) { return std::fmin(heavy::StrikeDv(kg, M, v), kMaxMps); }

// A ball's way (unit): where the foot goes, level, but within 60 degrees of where the player faces; up by what the foot does, within reason.
inline V3 BallWay(V3 foot, V3 facing)
{
    const V3 lf = { facing.x, 0.0f, facing.z };
    const V3 f = Len(lf) > 1e-3f ? Norm(lf) : V3{};
    const bool faces = Len(f) > 0.5f;
    V3 l = { foot.x, 0.0f, foot.z };
    const float level = Len(l);
    const bool goes = level > 1e-3f && level > 0.3f * Len(foot);
    if (goes && (!faces || Dot(l, f) >= 0.5f * level)) { l = Mul(l, 1.0f / level); } else { l = faces ? f : V3{ 0.0f, 0.0f, -1.0f }; }
    const float up = std::fmax(kLowDeg, std::fmin(kHighDeg, std::atan2(foot.y, std::fmax(level, 1e-3f)) * 57.29578f)) / 57.29578f;
    return { l.x * std::cos(up), std::sin(up), l.z * std::cos(up) };
}

// ---- the leg ----
struct Leg { V3 knee, ankle, toe; };
constexpr float kShinR = 0.06f, kFootR = 0.07f, kSweepM = 0.05f;
inline V3 Mix(V3 a, V3 b, float t) { return Add(a, Mul(Sub(b, a), t)); }
inline Leg Mix(const Leg& a, const Leg& b, float t) { return { Mix(a.knee, b.knee, t), Mix(a.ankle, b.ankle, t), Mix(a.toe, b.toe, t) }; }
inline float Moved(const Leg& a, const Leg& b) { return std::fmax(Len(Sub(b.knee, a.knee)), std::fmax(Len(Sub(b.ankle, a.ankle)), Len(Sub(b.toe, a.toe)))); }
struct Touch { bool on = false, shin = false; V3 at, vel, into; float t = 1.0f; };   // into = from the leg into the thing; vel = the leg's own speed there
// The first place on the way from a to b (dt apart) where the leg is in the thing.
inline Touch Sweep(const Leg& a, const Leg& b, float dt, const pbody::Solid* s, int ns)
{
    Touch r;
    if (ns <= 0 || !(dt > 1e-4f)) { return r; }
    const int n = 1 + static_cast<int>(std::fmin(24.0f, Moved(a, b) / kSweepM));
    for (int i = 1; i <= n; ++i) {
        const float t = static_cast<float>(i) / n;
        const Leg l = Mix(a, b, t);
        const pbody::Cap c[2] = { { l.ankle, l.toe, kFootR }, { l.knee, l.ankle, kShinR } };
        V3 nrm;
        int part = 0;
        if (pbody::Deepest(s, ns, pbody::Pose{}, c, 2, &nrm, &part) <= 0.0f) { continue; }
        r.on = true;
        r.shin = part == 1;
        r.t = t;
        // the point of that capsule that is deepest in, and how it moves
        float best = -1e9f, u = 0.0f;
        for (int k = 0; k <= 4; ++k) {
            const V3 p = Mix(c[part].a, c[part].b, k / 4.0f);
            const pbody::Cap dot = { p, p, c[part].r };
            V3 m;
            const float d = pbody::Deepest(s, ns, pbody::Pose{}, &dot, 1, &m);
            if (d > best) { best = d; u = k / 4.0f; r.into = Mul(m, -1.0f); r.at = Add(p, Mul(r.into, c[part].r)); }
        }
        const V3 va = part ? Sub(b.knee, a.knee) : Sub(b.ankle, a.ankle), vb = part ? Sub(b.ankle, a.ankle) : Sub(b.toe, a.toe);
        r.vel = Mul(Mix(va, vb, u), 1.0f / dt);
        return r;
    }
    return r;
}
// The leg's speed INTO a thing: against its face, or toward its middle (a foot that swings in under a ball still drives it on). A foot that comes back
// out of it kicks nothing.
inline float Into(const Touch& t, V3 middle)
{
    const V3 to = Sub(middle, t.at);
    const float n = Dot(t.vel, t.into), m = Len(to) > 1e-3f ? Dot(t.vel, Norm(to)) : n;
    return m > 0.0f || n > 0.0f ? std::fmax(n, m) : 0.0f;
}

// One hit per blow and thing.
struct Hits {
    static constexpr int kN = 24;
    const void* obj[kN] = {};
    uint64_t at[kN] = {};
    int next = 0;
};
// Was o hit since the blow began (since), or less than `again` ms ago? since = kNoBlow: only the second.
constexpr uint64_t kNoBlow = ~0ull;
inline bool Had(const Hits& h, const void* o, uint64_t since, uint64_t now, uint64_t again)
{
    for (int i = 0; i < Hits::kN; ++i) { if (h.obj[i] == o && h.at[i] && (h.at[i] >= since || now - h.at[i] < again)) { return true; } }
    return false;
}
inline void Note(Hits& h, const void* o, uint64_t now) { h.obj[h.next] = o; h.at[h.next] = now; h.next = (h.next + 1) % Hits::kN; }

// ---- N1: THE MAGNET (plan section 13): a kick takes what is near the feet; nobody looks down or aims a foot. One thing a kick: it comes to the foot's path and
// leaves from there as a kicked thing does. What the foot itself meets goes as before.
constexpr float kZoneAheadM = 0.9f, kZoneSideM = 0.5f, kZoneUpM = 0.9f, kZoneDownM = 0.15f;   // down: a step, a gutter
constexpr float kMagnetKg = 15.0f;
constexpr uint64_t kTakeMs = 600;           // how long into a kick it still takes something (what falls into the zone)
constexpr uint64_t kWindUpMs = 200;         // with no leg to read: the foot goes out after this
constexpr float kPullS = 0.09f, kPullMaxMps = 20.0f, kArrivedM = 0.15f;
constexpr uint64_t kPullLateMs = 180, kWakeLateMs = 400;   // it leaves from wherever it is after this; one that was frozen has to wake first
constexpr float kWideConeDeg = 20.0f;       // a kick's aim, if nobody is in the throw's cone
constexpr float kChargeUpDeg = 5.0f;        // a charge with nobody to aim at: straight ahead

struct InZone { bool on = false; float ahead = 0.0f, side = 0.0f, up = 0.0f; };   // side: + = the player's right
// Weapons and throwables (Jay after test 48: "a bit larger / easier"): from a little behind the feet to a long step ahead, up to the chest.
constexpr float kBigAheadM = 1.4f, kBigSideM = 0.85f, kBigUpM = 1.4f;   // kBigSideM: away from the kicking foot
// Local test 4 (Jay: a grenade at the feet a little to the side or a step behind was not kicked; 1.14 / 1.19 m to the side, 0.34 m behind):
// toward the kicking foot's side the leg's own swing reaches further, and a little behind the feet. kick = + the right foot, - the left,
// 0 = not known (both sides wide).
constexpr float kSwingSideM = 1.25f, kSwingBackM = 0.45f;
inline float SideLimit(float side, bool big, int kick)
{
    if (!big) { return kZoneSideM; }
    return kick == 0 || (kick > 0) == (side > 0.0f) ? kSwingSideM : kBigSideM;
}
inline InZone Zone(V3 feet, V3 facing, V3 p, bool big = false, int kick = 0)
{
    InZone z;
    const V3 f = Norm(V3{ facing.x, 0.0f, facing.z }), d = Sub(p, feet);
    if (!(Len(f) > 0.5f)) { return z; }
    z.ahead = Dot(d, f);
    z.side = -d.x * f.z + d.z * f.x;
    z.up = d.y;
    z.on = z.ahead >= (big ? -kSwingBackM : 0.0f) && z.ahead <= (big ? kBigAheadM : kZoneAheadM) && std::fabs(z.side) <= SideLimit(z.side, big, kick) && z.up >= -kZoneDownM &&
           z.up <= (big ? kBigUpM : kZoneUpM);
    return z;
}
// The point of a world box the zone asks about: the nearest to the zone's middle, so the near edge of a big one counts.
inline V3 NearPoint(V3 feet, V3 facing, const float mn[3], const float mx[3])
{
    const V3 f = Norm(V3{ facing.x, 0.0f, facing.z }), m = { feet.x + 0.45f * f.x, feet.y + 0.35f, feet.z + 0.45f * f.z };
    return { std::fmin(std::fmax(m.x, mn[0]), mx[0]), std::fmin(std::fmax(m.y, mn[1]), mx[1]), std::fmin(std::fmax(m.z, mn[2]), mx[2]) };
}
enum Rank { kCharge = 0, kItem = 1, kProp = 2 };
struct Pick { int rank = 99; float dist = 1e9f; };
inline bool Better(const Pick& a, const Pick& b) { return a.rank != b.rank ? a.rank < b.rank : a.dist < b.dist; }
// The velocity that brings it from p to `meet` in s seconds, the fall on the way counted in.
inline V3 PullVel(V3 p, V3 meet, float s)
{
    s = std::fmax(s, 0.03f);
    V3 v = Mul(Sub(meet, p), 1.0f / s);
    v.y += 0.5f * 9.81f * s;
    const float l = Len(v);
    return l > kPullMaxMps ? Mul(v, kPullMaxMps / l) : v;
}
// Where the foot is going to be: where it was furthest out in the last kick of this kind, within reason.
struct Spot { float ahead = 0.75f, up = 0.45f; };
inline Spot SpotOf(float ahead, float up) { return { std::fmax(0.5f, std::fmin(1.0f, ahead)), std::fmax(0.2f, std::fmin(0.9f, up)) }; }
enum class Pull { Wait, Go };
// Does it leave now? d = it to the foot's place, foot = it to the foot itself (huge = the leg is not read).
inline Pull PullStep(float d, float foot, bool runs, uint64_t since)
{
    if (!runs) { return Pull::Wait; }
    return d < kArrivedM || foot < 0.20f || since >= kPullLateMs ? Pull::Go : Pull::Wait;
}
// A live charge nobody stands for: level, where the player faces. (One that lay on the ground: up, or it skims the ground and stops - public test 2.)
constexpr float kGroundM = 0.15f, kGroundLoftDeg = 20.0f;
inline V3 ChargeWay(V3 facing, float upDeg = kChargeUpDeg)
{
    const V3 f = Norm(V3{ facing.x, 0.0f, facing.z });
    const float up = upDeg / 57.29578f;
    return Len(f) > 0.5f ? V3{ f.x * std::cos(up), std::sin(up), f.z * std::cos(up) } : V3{ 0.0f, std::sin(up), -std::cos(up) };
}

// At least `deg` up, the same speed and the same way over the ground.
inline V3 Loft(V3 v, float deg)
{
    const float s = Len(v), level = std::sqrt(v.x * v.x + v.z * v.z), up = deg / 57.29578f;
    if (!(s > 1e-3f) || !(level > 1e-3f) || v.y >= s * std::sin(up)) { return v; }
    const float k = s * std::cos(up) / level;
    return { v.x * k, s * std::sin(up), v.z * k };
}
// Where a thing will be in s seconds, falling.
inline V3 Ahead(V3 p, V3 v, float s) { return { p.x + v.x * s, p.y + v.y * s - 4.905f * s * s, p.z + v.z * s }; }
// The foot is at its fastest about this long into a kick (test 48 and public test 2: a thing taken 63 to 140 ms in leaves 70 to 110 ms later).
constexpr uint64_t kFootFastMs = 200;
inline float TimeLeft(uint64_t since) { return since >= kFootFastMs ? 0.0f : std::fmin(0.3f, (kFootFastMs - since) / 1000.0f); }
// Why a thing near the feet is not in the zone (big = a weapon or a throwable).
inline const char* WhyOut(const InZone& z, bool big, int kick = 0)
{
    if (z.ahead < (big ? -kSwingBackM : 0.0f)) { return "behind the feet"; }
    if (z.ahead > (big ? kBigAheadM : kZoneAheadM)) { return "too far ahead"; }
    if (std::fabs(z.side) > SideLimit(z.side, big, kick)) { return "too far to the side"; }
    if (z.up < -kZoneDownM) { return "too low"; }
    if (z.up > (big ? kBigUpM : kZoneUpM)) { return "too high"; }
    return "in the zone";
}

// ---- WHERE A KICK SENDS IT (Jay after test 48: up into the air, or far to a side, with zombies in front). The foot's own swing no longer says where: the
// LOOK does. Of everyone within kAimDeg to the sides of it the one nearest to the middle of the look; nobody there: straight ahead, hardly up.
constexpr float kAimDeg = 45.0f, kAimMinM = 0.8f, kAimMaxM = 25.0f, kAimDegPerM = 0.7f, kAimedMps = 14.0f;
constexpr float kAimUpDeg = 35.0f;          // nothing is lobbed steeper than this, whoever stands up there
// The level way a camera looks. down its nose the top of the head points ahead.
inline V3 LevelLook(V3 fwd, V3 up)
{
    const V3 f = { fwd.x, 0.0f, fwd.z }, u = { up.x, 0.0f, up.z };
    if (Len(f) > 0.35f) { return Norm(f); }
    return Len(u) > 0.35f ? Norm(fwd.y < 0.0f ? u : Mul(u, -1.0f)) : V3{};
}
// How good a target is, less = better; < 0 = none. Seen from the player, who may stand a step beside the thing.
inline float AimScore(V3 feet, V3 look, V3 target)
{
    const V3 d = { target.x - feet.x, 0.0f, target.z - feet.z }, l = Norm(V3{ look.x, 0.0f, look.z });
    const float m = Len(d);
    if (!(m >= kAimMinM && m <= kAimMaxM) || !(Len(l) > 0.5f)) { return -1.0f; }
    const float deg = std::acos(std::fmax(-1.0f, std::fmin(1.0f, Dot(d, l) / m))) * 57.29578f;
    return deg <= kAimDeg ? deg + kAimDegPerM * m : -1.0f;
}

// TEST 5 K2: what slowed a kicked thing in the air - its speed each update since it left (sent = the speed it left with). One update took at least half of
// all it lost: something SET its speed then (*at, *from, *to say when and from what to what). Else a steady slowdown (drag, or rubbing along something).
enum Slow { kSlowNone = 0, kSlowStep = 1, kSlowSteady = 2 };
inline Slow SlowOf(const unsigned short* ms, const float* mps, int n, float sent, unsigned* at, float* from, float* to)
{
    if (n <= 0 || !(sent > 0.0f)) { return kSlowNone; }
    const float lost = sent - mps[n - 1];
    if (!(lost > 0.1f * sent)) { return kSlowNone; }
    float was = sent, most = 0.0f;
    for (int i = 0; i < n; ++i) {
        if (was - mps[i] > most) { most = was - mps[i]; *at = ms[i]; *from = was; *to = mps[i]; }
        was = mps[i];
    }
    return most >= 0.5f * lost ? kSlowStep : kSlowSteady;
}

// TEST 5 K2: THE KICK WINDOW (Jay: "a window is open after the drop that would allow an automatic kick to hit the dropped item"). A throwable or a weapon that
// leaves a hand without a throw is THE kick target for kWindowMs while it is within kWindowM of the feet (flat) and no higher than the knees.
constexpr unsigned kWindowMs = 2000;
constexpr float kWindowM = 2.5f, kWindowDownM = 0.3f;
// K2b (Jay: "raise this up to waist height because the kick comes pretty high"): the top is the player's waist - the hip capsule's top, else 1.0 m.
constexpr float kWaistM = 1.0f, kWaistMinM = 0.7f, kWaistMaxM = 1.3f;
inline float Waist(bool have, float hipTopAboveFeet) { return have && hipTopAboveFeet >= kWaistMinM && hipTopAboveFeet <= kWaistMaxM ? hipTopAboveFeet : kWaistM; }
constexpr float kWindowFlatDeg = 3.0f;   // a window's thing with no enemy near: forward along the kick, flat - never up
constexpr float kThrowMps = 5.0f;        // let go of faster than this: a throw, no window
constexpr float kDropSeenMps = 0.3f;     // a loose thing that turns up at a hand: it has to move (fall) to count as just let go of
constexpr float kAtHandM = 0.6f;
inline bool LetGoOpens(float mps) { return mps < kThrowMps; }
inline bool NewAtHand(float mps, float fromGrip) { return fromGrip <= kAtHandM && mps >= kDropSeenMps && mps < kThrowMps; }
// flat / up: from the player's feet.
inline bool InWindow(uint64_t since, float flat, float up, float waist = kWaistM) { return since <= kWindowMs && flat <= kWindowM && up <= waist && up >= -kWindowDownM; }

}  // namespace kick
