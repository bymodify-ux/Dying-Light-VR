// propkick.cpp - K1: the kick is physical (propkick.h).
#include "propkick.h"
#include "costp.h"   // PERF-P

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bodycombat_logic.h"  // TrackingToWorld
#include "physbody.h"   // PhysObjectsNear
#include "bodygrab.h"
#include "camhook.h"           // CamHookGetRenderedViewMatrix: where the player looks
#include "boneblend.h"         // RigLegsRead, RigTrackingFrameRead, RigGripWorldRead
#include "controllers.h"       // GetFootTrackerPose
#include "fistswap.h"          // FistSwapLiveObject
#include "handcoll.h"          // HandCollisionWorldPos
#include "heavyprop.h"
#include "impact.h"            // ImpactNoteTouch
#include "lidhand.h"           // LidObjSetVel
#include "physhold.h"          // HoldSpared
#include "physworld.h"         // PhysWorldRayOwner
#include "playerbody.h"        // SolidsOf, the body's facing
#include "propguard.h"
#include "propindex.h"
#include "propindex_logic.h"
#include "propkick_logic.h"
#include "propstab.h"          // PropStabLodgedIn
#include "pushgrab.h"          // PushGrabIsEnemy
#include "stabstick.h"         // StabStickHolds
#include "throwable.h"         // ThrowableCharge
#include "throwaim_logic.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {

using kick::V3; using kick::Add; using kick::Sub; using kick::Mul; using kick::Dot; using kick::Len; using kick::Norm;

V3 ToV(const float a[3]) { return { a[0], a[1], a[2] }; }
double Clock()
{
    static const double f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return 1.0 / static_cast<double>(q.QuadPart); }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * f;
}
const char* StateName(int s)
{
    static const char* const k[] = { "a real foot", "KickAir", "Kick", "KickMedium", "KickLow", "DROPKICK", "dropkick, up", "dropkick, up fast", "SlideBegin", "SlideLoop", "SlideKick", "SlideEnd" };
    return s >= 0 && s <= 11 ? k[s] : "?";
}

struct Foot { kick::Leg leg; double at = 0.0; bool on = false; };
Foot g_foot[2];
kick::Hits g_hits;
int g_state = -99;
ULONGLONG g_blow = 0;         // when this blow began
float g_top = 0.0f, g_reach = 0.0f;
kick::Spot g_spot[12];        // where the foot was furthest out, by the kind of kick
int g_made = 0, g_touched = 0;
bool g_noBones = false;
unsigned g_lines = 0;
bool Line() { return g_lines < 300 ? (++g_lines, true) : false; }

// the people round the player when the blow began: where each was, so that it is hit where it will be; and who was a ragdoll already
struct Seen { void* ai = nullptr; int id = -1; V3 at; double t = 0.0; bool down = false; };
Seen g_seen[32];
int g_nSeen = 0;
ULONGLONG g_lookedAt = 0;
void LookRound(uintptr_t player, const float feet[3])
{
    g_nSeen = 0;
    g_lookedAt = GetTickCount64();
    void* ais[32];
    const int n = BodyGrabAisNear(feet, throwaim::kMaxM, ais, 32);
    const double t = Clock();
    for (int i = 0; i < n; ++i) {
        Seen s;
        float p[3];
        if (!ais[i] || reinterpret_cast<uintptr_t>(ais[i]) == player || !BodyGrabObjectId(ais[i], &s.id) || !HandCollisionWorldPos(ais[i], p)) { continue; }
        s.ai = ais[i];
        s.at = ToV(p);
        s.t = t;
        BodyGrabHitbox hb[2];
        s.down = Len(Sub(s.at, ToV(feet))) < 4.0f && BodyGrabRagdollHitboxes(s.ai, hb, 2) > 0;
        g_seen[g_nSeen++] = s;
    }
}
// Whoever a kicked thing can fly to: alive, an enemy, in sight. Chest and head: the nearer to where it goes wins.
int Targets(uintptr_t player, V3 from, V3 way, throwaim::Target* out, void** who, int cap)
{
    int n = 0;
    const double now = Clock();
    for (int i = 0; i < g_nSeen && n + 2 <= cap; ++i) {
        const Seen& s = g_seen[i];
        float p[3];
        if (!BodyGrabObjectAlive(s.ai, s.id) || BodyGrabAiDead(s.ai) != 0 || !HandCollisionWorldPos(s.ai, p)) { continue; }
        const V3 feet = ToV(p), chest = { feet.x, feet.y + 1.2f, feet.z }, head = { feet.x, feet.y + 1.65f, feet.z }, to = Sub(chest, from);
        const float d = Len(to), level = std::sqrt(to.x * to.x + to.z * to.z) * std::sqrt(way.x * way.x + way.z * way.z);
        if (d < throwaim::kMinM || d > throwaim::kMaxM || to.x * way.x + to.z * way.z < 0.9f * level) { continue; }   // over 26 degrees to a side: Help has the real cone
        if (!PushGrabIsEnemy(s.ai, reinterpret_cast<void*>(player))) { continue; }
        const float a[3] = { from.x, from.y + 0.15f, from.z }, b[3] = { chest.x, chest.y, chest.z };
        float hit[3], nrm[3];
        void* owner = nullptr;
        // behind a wall, or behind someone else
        if (PhysWorldRayOwner(player, a, b, hit, nrm, &owner) && owner != s.ai && Len(Sub(chest, ToV(hit))) > 0.6f && Len(Sub(ToV(hit), from)) > 0.3f) { continue; }
        const double dt = now - s.t;
        V3 v = dt > 0.06 ? Mul(Sub(feet, s.at), static_cast<float>(1.0 / dt)) : V3{};
        if (Len(v) > 8.0f) { v = {}; }
        who[n] = s.ai;
        out[n++] = { chest, v };
        who[n] = s.ai;
        out[n++] = { head, v };
    }
    return n;
}

struct Blow { int state = 0, foot = 0; bool tracker = false, low = false, win = false; V3 facing, look, feet; kick::Leg a, b; float dt = 0.0f; };

// The level way the player looks; without a camera the way the body faces.
V3 LookWay(V3 facing)
{
    float c[12];
    unsigned age = 0;
    const V3 l = CamHookGetRenderedViewMatrix(c, &age) && age < 500 ? kick::LevelLook({ -c[2], -c[6], -c[10] }, { c[1], c[5], c[9] }) : V3{};
    return Len(l) > 0.5f ? l : facing;
}
// Nothing but the enemy himself on the way there, from the thing or from the player's eyes (a kerb or a body on the ground does not hide him).
bool InSight(uintptr_t player, V3 from, V3 chest, const void* ai)
{
    const float a[3] = { from.x, from.y, from.z }, b[3] = { chest.x, chest.y, chest.z };
    float hit[3], nrm[3];
    void* owner = nullptr;
    return !PhysWorldRayOwner(player, a, b, hit, nrm, &owner) || owner == ai || Len(Sub(chest, ToV(hit))) < 0.6f || Len(Sub(ToV(hit), from)) < 0.3f;
}
// The kick's own aim: at the chest of whoever stands nearest to the middle of the look, where that one will be.
V3 LookAim(uintptr_t player, const Blow& k, V3 middle, float leaves, char* aimed, size_t n)
{
    const double now = Clock();
    float best = 1e9f, flies = 0.0f, away = 0.0f;
    V3 out;
    const void* who = nullptr;
    int wide = 0, hidden = 0, far_ = 0, dead = 0;
    for (int i = 0; i < g_nSeen; ++i) {
        const Seen& s = g_seen[i];
        float p[3];
        if (!BodyGrabObjectAlive(s.ai, s.id) || BodyGrabAiDead(s.ai) != 0 || !HandCollisionWorldPos(s.ai, p) || !PushGrabIsEnemy(s.ai, reinterpret_cast<void*>(player))) { ++dead; continue; }
        const V3 at = ToV(p), chest = { at.x, at.y + 1.15f, at.z };
        const float sc = kick::AimScore(k.feet, k.look, at);
        if (sc < 0.0f) { ++wide; continue; }
        if (sc >= best) { continue; }
        if (!InSight(player, { middle.x, middle.y + 0.15f, middle.z }, chest, s.ai) && !InSight(player, { k.feet.x, k.feet.y + 1.55f, k.feet.z }, chest, s.ai)) { ++hidden; continue; }
        const double dt = now - s.t;
        V3 v = dt > 0.06 ? Mul(Sub(at, s.at), static_cast<float>(1.0 / dt)) : V3{}, want;
        if (Len(v) > 6.0f) { v = {}; }
        float t = Len(Sub(chest, middle)) / leaves;
        bool ok = true;
        for (int j = 0; j < 3 && ok; ++j) { ok = throwaim::Arc(middle, Add(chest, Mul(v, t)), leaves, throwaim::kG, &want, &t); }
        if (!ok || want.y > leaves * std::sin(kick::kAimUpDeg / 57.29578f)) { ++far_; continue; }
        best = sc;
        out = want;
        who = s.ai;
        flies = t;
        away = Len(Sub(chest, middle));
    }
    const float turn = std::acos(std::fmax(-1.0f, std::fmin(1.0f, Dot(k.look, k.facing)))) * 57.29578f;
    if (!who && k.win) {   // K2b: the window's thing - the nearest enemy ahead within reach, else forward along the kick, flat
        float nearD = kick::kAimMaxM;
        for (int i = 0; i < g_nSeen; ++i) {
            const Seen& s = g_seen[i];
            float p[3];
            if (!BodyGrabObjectAlive(s.ai, s.id) || BodyGrabAiDead(s.ai) != 0 || !HandCollisionWorldPos(s.ai, p) || !PushGrabIsEnemy(s.ai, reinterpret_cast<void*>(player))) { continue; }
            const V3 at = ToV(p), chest = { at.x, at.y + 1.15f, at.z }, to = Sub(at, k.feet);
            const float d = Len(to);
            if (d >= nearD || Dot(to, k.facing) <= 0.0f || !InSight(player, { k.feet.x, k.feet.y + 1.55f, k.feet.z }, chest, s.ai)) { continue; }
            V3 want;
            float t = Len(Sub(chest, middle)) / leaves;
            bool ok = true;
            for (int j = 0; j < 3 && ok; ++j) { ok = throwaim::Arc(middle, chest, leaves, throwaim::kG, &want, &t); }
            if (!ok || want.y > leaves * std::sin(kick::kAimUpDeg / 57.29578f)) { continue; }
            nearD = d; out = want; who = s.ai; flies = t; away = Len(Sub(chest, middle));
        }
        if (who) {
            std::snprintf(aimed, n, " | WINDOW: nobody in the look - AIMED at the nearest enemy ahead %p, %.1f m away (%.2f s)", who, away, flies);
            return out;
        }
        std::snprintf(aimed, n, " | WINDOW: no enemy near enough - forward along the kick, flat (%.0f deg up)", kick::kWindowFlatDeg);
        return Mul(kick::ChargeWay(k.facing, kick::kWindowFlatDeg), leaves);
    }
    if (!who) {
        std::snprintf(aimed, n, " | NOBODY to aim at (%d to the sides, %d hidden, %d out of reach, %d no living enemy): straight where you look (%.0f deg from the body)%s", wide, hidden, far_, dead,
                      turn, k.low ? ", it lay on the ground: 20 deg up" : "");
        return Mul(kick::ChargeWay(k.look, k.low ? kick::kGroundLoftDeg : kick::kChargeUpDeg), leaves);
    }
    std::snprintf(aimed, n, " | AIMED at enemy %p, %.1f m away (%.2f s), the look %.0f deg from the body", who, away, flies, turn);
    return out;
}

// Where a thing goes that leaves at this speed. light = a ball, aimed.
V3 Away(uintptr_t player, const Blow& k, const kick::Touch& t, V3 middle, float leaves, bool light, bool charge, char* aimed, size_t n)
{
    if (light && KickMagnet && !k.tracker) { return LookAim(player, k, middle, leaves, aimed, n); }   // a real foot (a tracker) says itself where it goes
    if (!light) {   // it slides or tips: pushed where the foot goes, hardly up
        const V3 l = { t.vel.x, 0.0f, t.vel.z };
        return Mul(Norm(Add(Len(l) > 0.5f ? Norm(l) : k.facing, { 0.0f, 0.08f, 0.0f })), leaves);
    }
    const V3 v = Mul(kick::BallWay(t.vel, k.facing), leaves);
    throwaim::Target to[24];
    void* who[24];
    const int nt = leaves >= throwaim::kMinMps ? Targets(player, middle, v, to, who, 24) : 0;
    throwaim::Aim a = throwaim::Help(middle, v, to, nt);
    if (a.i < 0 && KickMagnet) { a = throwaim::Help(middle, v, to, nt, kick::kWideConeDeg); }
    if (a.i < 0) {
        std::snprintf(aimed, n, " | nobody in the cone (%d looked at)%s", nt / 2, charge && KickMagnet ? ", a charge: straight ahead" : "");
        return charge && KickMagnet ? Mul(kick::ChargeWay(k.facing, k.low ? kick::kGroundLoftDeg : kick::kChargeUpDeg), leaves) : k.low ? kick::Loft(v, kick::kGroundLoftDeg) : v;
    }
    std::snprintf(aimed, n, " | AIMED %.1f deg onto enemy %p, %.1f m away (%.2f s)", a.offDeg, who[a.i], Len(Sub(to[a.i].at, middle)), a.timeS);
    return a.v;
}

bool InAHand(void* o, V3 at)
{
    if (o == BodyGrabHeldObject(0, nullptr) || o == BodyGrabHeldObject(1, nullptr) || HoldSpared(o) || StabStickHolds(o) || PropStabLodgedIn(0, o) || PropStabLodgedIn(1, o)) { return true; }
    for (int h = 0; h < 2; ++h) {   // a live charge in a hand is no prop of the holds: what lies in a closed hand is held
        float p[3], c[9];
        if (BodyGrabSqueezeOf(h ? 0 : 1) > 0.3f && RigGripWorldRead(h, p, c, nullptr) && Len(Sub(ToV(p), at)) < 0.3f) { return true; }
    }
    return false;
}
// The magnet's question: is it in a hand NOW? What was let go counts from the first moment on.
bool HeldNow(void* o, V3 at, int charge)
{
    if (o == BodyGrabHeldObject(0, nullptr) || o == BodyGrabHeldObject(1, nullptr) || PhysWorldHoldingObject(o) || HoldTaken(o) || StabStickHolds(o) || PropStabLodgedIn(0, o) ||
        PropStabLodgedIn(1, o)) { return true; }
    for (int h = 0; h < 2; ++h) {
        float p[3], c[9];
        // launched and live: only the hand that caught it. Any other item: what lies in a closed hand
        const bool mine = charge > 0 ? FistSwapHoldsCharge(h) : BodyGrabSqueezeOf(h ? 0 : 1) >= 0.35f;
        if (mine && RigGripWorldRead(h, p, c, nullptr) && Len(Sub(ToV(p), at)) < (charge > 0 ? 0.35f : 0.2f)) { return true; }
    }
    return false;
}

// ---- N1: the magnet ----
struct Magnet {
    bool done = false;              // this kick has had its one thing
    void* obj = nullptr;
    int id = -1;
    ULONGLONG at = 0;
    unsigned saw = 0, held = 0, wall = 0, heavy = 0;   // the most it saw in one look, and what it left alone
    bool low = false;               // what it took lay on the ground
    bool window = false;            // K2b: what it took is the kick window's (flies at an enemy, or flat)
    float nearM = 9.0f;             // the nearest throwable or weapon that was NOT in the zone, and why
    char nearWhat[160] = "";
} g_mag;
ULONGLONG g_lastEnd = 0;
// K1 (local test 4, Jay: "the foot gets stuck in the ground or a wall close by"): the drawn foot's way against the level, one kick. We give the leg no
// collision; this says whether the game's foot meets the level and stops there. met = the first update the toe's way crossed the level.
struct FootLevel { bool met = false, wall = false; ULONGLONG at = 0; float out = 0.0f, stillMs = 0.0f, topAfter = 0.0f; int foot = -1; } g_lvl;
bool g_lastTook = false;
bool Coming(const void* o) { return o && g_mag.obj == o; }

// A body that lay on the ground before this blow. Whoever the game's own kick throws down now has got its blow.
void KickBody(const Blow& k, void* o, ULONGLONG now)
{
    bool down = k.tracker && !kick::On(k.state);
    for (int s = 0; s < g_nSeen && !down; ++s) { down = g_seen[s].ai == o && g_seen[s].down; }
    if (!down || o == BodyGrabHeldObject(0, nullptr) || o == BodyGrabHeldObject(1, nullptr) || o == BodyGrabHeldLiveAi(0) || o == BodyGrabHeldLiveAi(1)) { return; }
    BodyGrabHitbox hb[24];
    const int nh = BodyGrabRagdollHitboxes(o, hb, 24);
    if (nh <= 0 || (nh < 8 && BodyGrabAiDead(o) == 0)) { return; }   // one that stands, with a limp arm
    kick::Touch best;
    int part = -1;
    for (int b = 0; b < nh; ++b) {
        const pbody::Solid s = SolidOfHitbox(hb[b]);
        const kick::Touch t = kick::Sweep(k.a, k.b, k.dt, &s, 1);
        if (t.on && (part < 0 || t.t < best.t)) { best = t; part = b; }
    }
    float pc[3], pv[3], com[3], m = 0.0f;
    int bi = -1;
    if (part < 0 || !BodyGrabBodyVel(o, hb[part].body, pc, pv) || BodyGrabBodyNear(o, pc, &bi, com, &m) != 1 || !(m > 0.0f)) { return; }
    ++g_touched;
    const float v = kick::Speed(k.state, k.tracker, kick::Into(best, ToV(pc)));
    if (!(v > 0.0f)) { return; }
    const V3 dir = Norm(Add(Norm(best.vel), { 0.0f, 0.15f, 0.0f }));
    const float room = std::fmax(0.0f, kick::kPartMaxMps - Dot(ToV(pv), dir)), J = std::fmin(heavy::StrikeImpulse(kick::Kg(k.state), m, v), m * room), F = push::ForceOf(J);
    const float f[3] = { dir.x * F, dir.y * F, dir.z * F };
    const bool ok = J > 0.0f && BodyGrabPushBody(o, hb[part].body, pc, f);
    kick::Note(g_hits, o, now);
    ImpactNoteTouch(o);
    ++g_made;
    if (Line()) {
        LOG("[KICK] %s, %s %s at %.1f m/s (counts as %.1f) -> a body on the ground %p, part %d (%.1f kg): %.0f N s, +%.1f m/s%s", StateName(k.state), k.foot ? "LEFT" : "RIGHT",
            best.shin ? "shin" : "foot", Len(best.vel), v, o, hb[part].body, m, J, J / m, ok ? "" : " *** REFUSED ***");
    }
}

// What can be kicked, its middle, weight and speed now.
struct Thing {
    bool item = false, limb = false, known = false, runs = false;
    int charge = -1;                // ThrowableCharge: > 0 = live
    PropHit p;
    V3 middle, vel;
    float m = 0.0f;
    const char* What() const { return charge > 0 ? "LIVE CHARGE" : item ? "item" : limb ? "limb" : "prop"; }
};
bool ReadThing(void* o, Thing* out)
{
    Thing t;
    t.item = FistSwapLiveObject(reinterpret_cast<uintptr_t>(o));   // a world item or a live charge
    t.limb = !t.item && BodyGrabIsRelict(o);                       // a severed limb
    t.known = PropIndexGet(o, &t.p);
    if (!t.item && !t.limb && (!t.known || !t.p.movable || t.p.anchored || (t.p.kind & propidx::kWeapon) || PropAnchored(o))) { return false; }
    t.charge = t.item ? ThrowableCharge(o) : -1;
    float c[3] = {}, v[3] = {};
    t.m = t.known ? t.p.mass : 0.0f;
    t.runs = BodyGrabBodyVel(o, 0, c, v);
    if (t.runs) {
        int bi = -1;
        float com[3], kg = 0.0f;
        if (BodyGrabBodyNear(o, c, &bi, com, &kg) == 1 && kg > 0.0f) { t.m = kg; std::memcpy(c, com, sizeof(c)); }
    } else if (t.known) {
        for (int j = 0; j < 3; ++j) { c[j] = 0.5f * (t.p.wmn[j] + t.p.wmx[j]); }
    } else {
        float W[12], I[12];
        if (!HeavyPropObjXf(o, W, I)) { return false; }
        c[0] = W[3]; c[1] = W[7]; c[2] = W[11];
    }
    if (t.item && !(t.m > 0.05f)) { t.m = 0.6f; }
    t.middle = ToV(c);
    t.vel = ToV(v);
    *out = t;
    return true;
}

// How it really flies (the log): 0.15 s later, and what it struck if it lost half its speed within 0.4 s.
// frozen: it lay frozen when it left (its physics was woken for the launch); again = how often its speed was given again because it had not moved.
struct Watch { void* obj = nullptr; int id = -1; ULONGLONG at = 0; V3 from, sent, last; bool struck = false, said = false, frozen = false, rested = false; int again = 0; const char* woke = ""; V3 rest; int nTrace = 0; unsigned short traceMs[24] = {}; float traceMps[24] = {}; } g_watch;
constexpr ULONGLONG kAgainMs = 120;   // a woken thing that has not moved by then is given its speed again, each update
// Local test 4: a frozen grenade "left at 20 m/s" and lay still (STRUCK 31 ms on, 0.00 m out) - its physics did not run, so the speed set was lost.
// The game's own wake (StartPhysics, as the glove's yank does it) first. *why = what the wake said.
bool WakeItem(void* o, const char** why)
{
    const char* w = "";
    const int r = BodyGrabWakePhysics(o, &w);
    if (why) { *why = w ? w : ""; }
    return r == 1;
}
// On its way from where it was last seen: the player's own leg, the level (the ground or a wall), the player, someone, a prop.
void Struck(uintptr_t player, const Thing& x, ULONGLONG now)
{
    const V3 a = g_watch.last, b = Add(x.middle, Mul(Norm(g_watch.sent), 0.25f)), ab = Sub(b, a);
    char what[160] = "nothing a ray finds (turned in the air, or stopped by the game)";
    RigLegs legs;
    float best = 0.25f;
    if (RigLegsRead(&legs) && legs.bones) {
        for (int h = 0; h < 2; ++h) {
            const V3 pts[3] = { ToV(legs.knee[h]), ToV(legs.ankle[h]), ToV(legs.toe[h]) };
            for (const V3& q : pts) {
                const float t = std::fmax(0.0f, std::fmin(1.0f, Dot(Sub(q, a), ab) / std::fmax(1e-6f, Dot(ab, ab))));
                const float d = Len(Sub(q, Add(a, Mul(ab, t))));
                if (d < best) { best = d; std::snprintf(what, sizeof(what), "THE PLAYER'S OWN %s LEG (%.2f m from its way)", h ? "LEFT" : "RIGHT", d); }
            }
        }
    }
    const float fa[3] = { a.x, a.y, a.z }, fb[3] = { b.x, b.y, b.z };
    float hit[3], nrm[3];
    void* owner = nullptr;
    bool hitIt = best >= 0.25f && PhysWorldRayOwner(player, fa, fb, hit, nrm, &owner);
    for (int k = 0; k < 3 && hitIt && owner == g_watch.obj; ++k) {   // the ray starts inside the thing itself (local test 4: "'wn_petard_a.msh' <itself>")
        const V3 on = Add(ToV(hit), Mul(Norm(ab), 0.03f));
        if (Dot(Sub(b, on), ab) <= 0.0f) { hitIt = false; break; }
        const float fo[3] = { on.x, on.y, on.z };
        owner = nullptr;
        hitIt = PhysWorldRayOwner(player, fo, fb, hit, nrm, &owner);
    }
    if (hitIt && owner == g_watch.obj) { hitIt = false; }
    if (best >= 0.25f && !hitIt) {   // nothing on its way: which of the game's own reasons
        unsigned pend = 0;
        bool running = false;
        const int pr = BodyGrabPhysProbe(g_watch.obj, &pend, &running);
        const float sp = Len(x.vel), l = sp * Len(g_watch.sent);
        const float turned = l > 1e-3f ? std::acos(std::fmax(-1.0f, std::fmin(1.0f, Dot(x.vel, g_watch.sent) / l))) * 57.29578f : 0.0f;
        const float moved = Len(Sub(x.middle, g_watch.from));
        const char* why = pr == 1 && !running ? "ITS PHYSICS IS NOT RUNNING (frozen: the speed set was lost)"
                        : HeldNow(g_watch.obj, x.middle, x.charge) ? "a hand has it"
                        : moved < 0.03f ? "it never moved (the speed set did not reach its body)"
                        : turned > 45.0f ? "TURNED in the air (something the ray missed: a small shape, or the game's own push)"
                        : "slowed in the air with no turn (the game set its speed)";
        std::snprintf(what, sizeof(what), "nothing a ray finds - %s | now %.1f m/s (%.1f up), %.0f deg off its way, physics %s%s", why, sp, x.vel.y, turned,
                      pr == 1 ? (running ? "running" : "NOT running") : pr == 0 ? "none" : "unreadable", g_watch.frozen ? ", it lay frozen" : "");
    }
    if (hitIt) {
        PropHit h;
        if (!owner) { std::snprintf(what, sizeof(what), "%s, %.2f m from where it left", nrm[1] > 0.6f ? "THE GROUND" : nrm[1] < -0.6f ? "a ceiling" : "A WALL", Len(Sub(ToV(hit), g_watch.from))); }
        else if (reinterpret_cast<uintptr_t>(owner) == player) { std::snprintf(what, sizeof(what), "the player's own body"); }
        else if (BodyGrabIsAi(owner)) { std::snprintf(what, sizeof(what), "someone: %p%s", owner, BodyGrabAiDead(owner) != 0 ? " (dead)" : ""); }
        else { std::snprintf(what, sizeof(what), "'%s' %p", PropIndexGet(owner, &h) ? h.mesh : "?", owner); }
    }
    char trace[260] = "";
    size_t tl = 0;
    unsigned stepAt = 0;
    float stepFrom = 0.0f, stepTo = 0.0f;
    const kick::Slow slow = kick::SlowOf(g_watch.traceMs, g_watch.traceMps, g_watch.nTrace, Len(g_watch.sent), &stepAt, &stepFrom, &stepTo);
    if (slow == kick::kSlowStep) { tl += std::snprintf(trace, sizeof(trace), " | SET in one update, %u ms on: %.1f -> %.1f m/s |", stepAt, stepFrom, stepTo); }
    else if (slow == kick::kSlowSteady) { tl += std::snprintf(trace, sizeof(trace), " | a STEADY slowdown (drag, or rubbing along something) |"); }
    for (int i = 0; i < g_watch.nTrace && tl < sizeof(trace) - 16; ++i) { tl += std::snprintf(trace + tl, sizeof(trace) - tl, " %u:%.1f", g_watch.traceMs[i], g_watch.traceMps[i]); }
    if (Line()) {
        LOG("[KICK] %p STRUCK something %llu ms on, %.2f m out (%.1f -> %.1f m/s): %s%s%s", g_watch.obj, now - g_watch.at, Len(Sub(x.middle, g_watch.from)), Len(g_watch.sent), Len(x.vel), what,
            g_watch.nTrace ? trace : "", g_watch.nTrace ? " (ms:m/s each update)" : "");
    }
}
void WatchTick(uintptr_t player, ULONGLONG now)
{
    if (!g_watch.obj) { return; }
    void* o = g_watch.obj;
    Thing x;
    if (!BodyGrabObjectAlive(o, g_watch.id) || !ReadThing(o, &x)) { g_watch.obj = nullptr; return; }
    // where it is the first time its physics reads as running (a frozen thing's middle came from its box before: not comparable)
    if (g_watch.frozen && x.runs && !g_watch.rested) { g_watch.rested = true; g_watch.rest = x.middle; }
    if (g_watch.frozen && !g_watch.struck && now - g_watch.at <= kAgainMs && (!x.runs || Len(Sub(x.middle, g_watch.rest)) < 0.03f) && Len(x.vel) < 0.5f * Len(g_watch.sent)) {
        const float to[3] = { g_watch.sent.x, g_watch.sent.y, g_watch.sent.z };
        if (LidObjSetVel(o, to) && g_watch.again++ == 0 && Line()) {
            LOG("[KICK] %p lay still %llu ms on (it was frozen; the wake: %s): its speed given again each update for up to %llu ms", o, now - g_watch.at, g_watch.woke, kAgainMs);
        }
        g_watch.last = x.middle;
        return;
    }
    if (g_watch.nTrace < 24) { g_watch.traceMs[g_watch.nTrace] = static_cast<unsigned short>(now - g_watch.at); g_watch.traceMps[g_watch.nTrace++] = Len(x.vel); }   // test 5 K2: what slowed it
    if (!g_watch.struck && now - g_watch.at >= 20 && Len(x.vel) < 0.5f * Len(g_watch.sent)) { g_watch.struck = true; Struck(player, x, now); }
    if (!g_watch.said && now - g_watch.at >= 150) {
        g_watch.said = true;
        const V3 gone = Sub(x.middle, g_watch.from);
        const float l = Len(gone) * Len(g_watch.sent), deg = l > 1e-3f ? std::acos(std::fmax(-1.0f, std::fmin(1.0f, Dot(gone, g_watch.sent) / l))) * 57.29578f : 0.0f;
        if (Line()) { LOG("[KICK] %p, %llu ms on: %.2f m away, %.0f deg off its way, at %.1f m/s%s", o, now - g_watch.at, Len(gone), deg, Len(x.vel), deg > 20.0f ? " *** something turned it ***" : ""); }
    }
    g_watch.last = x.middle;
    if (now - g_watch.at > 400 || (g_watch.struck && g_watch.said)) { g_watch.obj = nullptr; }
}

// It leaves the foot. hits = the leg's speed into it.
void Send(uintptr_t player, const Blow& kb, void* o, const Thing& x, const kick::Touch& t, float hits, bool magnet, ULONGLONG now)
{
    Blow k = kb;
    k.win = Coming(o) && g_mag.window;
    k.low = k.low || (x.middle.y - k.feet.y <= kick::kGroundM && Len(x.vel) < 1.0f);   // it lay on the ground
    float leaves = kick::LeaveMps(kick::Kg(k.state), x.m, hits);
    if (x.item && KickMagnet && !k.tracker) { leaves = std::fmax(leaves, kick::kAimedMps); }   // a weapon or a charge the foot only brushed gets there too
    const bool light = x.m < kick::kLightKg || magnet;
    char aimed[220] = "";
    const V3 out = Away(player, k, t, x.middle, leaves, light, x.charge > 0, aimed, sizeof(aimed));
    bool ok;
    const char* woke = "";
    if (x.item && !x.runs && KickWakeFrozen) { WakeItem(o, &woke); }   // local test 4: a frozen grenade took the speed and lay still
    if (x.item) {   // as the hands' own blows on items (fistswap.cpp): the speed itself
        const float to[3] = { out.x, out.y, out.z };
        ok = LidObjSetVel(o, to);
        if (ok) { FistSwapNoteFlight(o, 2); }   // WEAPONS F2: it flies from here on (2 = xray::kKicked)
        ImpactNoteTouch(o);
    } else {
        // a ball leaves with exactly this speed, whatever it did before; a big thing gets the blow on top of what it does
        const V3 dv = light && x.runs ? Sub(out, x.vel) : out, way = Norm(dv);
        const float at[3] = { t.at.x, t.at.y, t.at.z }, dir[3] = { way.x, way.y, way.z };
        ok = HeavyPropKicked(o, light ? nullptr : at, dir, x.m * std::fmin(Len(dv), 2.0f * kick::kMaxMps));
    }
    kick::Note(g_hits, o, now);
    if (ok && light && BodyGrabObjectId(o, &g_watch.id)) {
        g_watch = Watch{ o, g_watch.id, now, x.middle, out, x.middle };
        g_watch.frozen = x.item && !x.runs && KickWakeFrozen;
        g_watch.woke = woke;
    }
    ++g_made;
    if (Line()) {
        char frz[160] = "";
        if (!x.runs) { std::snprintf(frz, sizeof(frz), ", frozen%s%s", woke[0] ? " - the wake: " : "", woke); }
        LOG("[KICK] %s, %s %s at %.1f m/s (counts as %.1f, %.0f kg) -> %s '%s' %p (%.1f kg%s): leaves at %.1f m/s (%.1f %.1f %.1f)%s%s", StateName(k.state), k.foot ? "LEFT" : "RIGHT",
            magnet ? "MAGNET" : t.shin ? "shin" : "foot", Len(t.vel), hits, kick::Kg(k.state), x.What(), x.known ? x.p.mesh : "?", o, x.m, frz, leaves, out.x,
            out.y, out.z, aimed, ok ? "" : " *** REFUSED ***");
    }
}

void KickThing(uintptr_t player, const Blow& k, void* o, ULONGLONG now)
{
    Thing x;
    if (!ReadThing(o, &x)) { return; }
    pbody::Solid s[pbody::kSolidsMax];
    int ns = SolidsOf(o, pbody::Pose{}, s, pbody::kSolidsMax);
    if (ns <= 0) { s[0] = pbody::Solid{}; s[0].c = x.middle; s[0].half = { 0.07f, 0.07f, 0.07f }; ns = 1; }   // a grenade the index does not have
    const kick::Touch t = kick::Sweep(k.a, k.b, k.dt, s, ns);
    if (!t.on || (InAHand(o, x.middle) && !Coming(o))) { return; }
    ++g_touched;
    if (Dot(Sub(x.middle, k.b.knee), k.facing) < -0.35f) { return; }   // behind the player: the leg drawing back
    const float hits = kick::Speed(k.state, k.tracker, kick::Into(t, x.middle));
    if (!(hits > 0.0f) || !(x.m > 0.05f) || x.m > 600.0f) { return; }
    Send(player, k, o, x, t, hits, false, now);
}

void KickAll(uintptr_t player, const Blow& k, ULONGLONG now)
{
    const V3 mid = kick::Mix(k.a.ankle, k.b.ankle, 0.5f);
    const float c[3] = { mid.x, mid.y, mid.z };
    uintptr_t objs[48];
    const int n = PhysObjectsNear(c, 1.2f + 0.5f * kick::Moved(k.a, k.b), objs, 48);
    const bool blow = kick::On(k.state);
    for (int i = 0; i < n; ++i) {
        void* o = reinterpret_cast<void*>(objs[i]);
        if (!o || objs[i] == player || kick::Had(g_hits, o, blow ? g_blow : kick::kNoBlow, now, 400)) { continue; }
        if (BodyGrabIsAi(o)) { KickBody(k, o, now); } else { KickThing(player, k, o, now); }
    }
}

// Nothing of the level, and nothing else, between the player and it: seen from the hips or from the knees.
bool Reaches(uintptr_t player, V3 feet, void* o, V3 p)
{
    for (const float up : { 0.95f, 0.40f }) {
        const float a[3] = { feet.x, feet.y + up, feet.z }, b[3] = { p.x, p.y, p.z };
        float hit[3], nrm[3];
        void* owner = nullptr;
        if (Len(Sub(p, ToV(a))) < 0.05f || !PhysWorldRayOwner(player, a, b, hit, nrm, &owner) || owner == o || Len(Sub(ToV(hit), p)) < 0.12f) { return true; }
    }
    return false;
}

// ---- TEST 5 K2: THE KICK WINDOW ----
// A throwable or weapon that leaves a hand without a throw is the kick target for 2 s (kick::InWindow). Two ways to see it go: the thing a hand held is
// loose now and slower than a throw; or a loose thing turns up at a hand already falling (the game drops a NEW object: a weapon, the countdown's release).
struct Window { void* obj = nullptr; int id = -1; ULONGLONG opened = 0; char how[64] = ""; } g_win;
struct InHand { void* obj = nullptr; int id = -1; } g_inHand[2];
struct Seen2 { void* obj = nullptr; ULONGLONG at = 0; } g_atHand[24];   // loose things already seen at a hand (they open no window again)
ULONGLONG g_winLook = 0;
unsigned g_winOpened = 0, g_winUsed = 0;
bool SeenAtHand(void* o, ULONGLONG now)
{
    for (Seen2& x : g_atHand) { if (x.obj == o && now - x.at < 4000) { x.at = now; return true; } }
    Seen2* slot = &g_atHand[0];
    for (Seen2& x : g_atHand) { if (x.at < slot->at) { slot = &x; } }
    *slot = { o, now };
    return false;
}
void OpenWindow(void* o, int id, const Thing& x, int hand, const char* how, ULONGLONG now)
{
    g_win = Window{ o, id, now };
    std::snprintf(g_win.how, sizeof(g_win.how), "%s the %s hand at %.1f m/s", how, hand ? "LEFT" : "RIGHT", Len(x.vel));
    ++g_winOpened;
    if (Line()) { LOG("[KICK] WINDOW open for %.0f s: %s '%s' %p %s", kick::kWindowMs / 1000.0f, x.What(), x.known ? x.p.mesh : "?", o, g_win.how); }
}
void WindowTick(uintptr_t player, ULONGLONG now)
{
    if (!KickWindow || !KickMagnet) { g_win = Window{}; return; }
    for (int h = 0; h < 2; ++h) {   // what a hand held: let go of?
        InHand& ih = g_inHand[h];
        if (!ih.obj) { continue; }
        Thing x;
        if (!BodyGrabObjectAlive(ih.obj, ih.id) || !ReadThing(ih.obj, &x)) { ih = InHand{}; continue; }
        if (HeldNow(ih.obj, x.middle, x.charge)) { continue; }
        if (kick::LetGoOpens(Len(x.vel))) { OpenWindow(ih.obj, ih.id, x, h, "let go of by", now); }
        SeenAtHand(ih.obj, now);
        ih = InHand{};
    }
    if (now - g_winLook < 50) { return; }
    g_winLook = now;
    for (int h = 0; h < 2; ++h) {
        float g[3], c[9];
        if (!RigGripWorldRead(h, g, c, nullptr)) { continue; }
        uintptr_t objs[24];
        const int n = PhysObjectsNear(g, kick::kAtHandM, objs, 24);
        for (int i = 0; i < n; ++i) {
            void* o = reinterpret_cast<void*>(objs[i]);
            Thing x;
            int id = -1;
            if (!o || objs[i] == player || BodyGrabIsAi(o) || !ReadThing(o, &x) || !x.item || !BodyGrabObjectId(o, &id)) { continue; }
            if (HeldNow(o, x.middle, x.charge)) { g_inHand[h] = { o, id }; continue; }
            if (o == g_win.obj || kick::Had(g_hits, o, kick::kNoBlow, now, 700) || !x.runs) { continue; }
            const bool fresh = !SeenAtHand(o, now);
            if (fresh && kick::NewAtHand(Len(x.vel), Len(Sub(x.middle, ToV(g))))) { OpenWindow(o, id, x, h, "turned up loose at", now); }
        }
    }
}
// The window's thing, if it is one now: alive, loose, not kicked yet, near the feet and low.
float g_winWaist = kick::kWaistM;   // the waist the last look used
void* WindowNow(V3 feet, ULONGLONG now, Thing* x)
{
    const PlayerBodyNow& me = PlayerBodyGet();
    const bool hips = me.n > pbody::kHips;
    g_winWaist = kick::Waist(hips, hips ? std::fmax(me.cap[pbody::kHips].a.y, me.cap[pbody::kHips].b.y) - feet.y : 0.0f);
    if (!g_win.obj) { return nullptr; }
    if (now - g_win.opened > kick::kWindowMs || !BodyGrabObjectAlive(g_win.obj, g_win.id) || !ReadThing(g_win.obj, x) || kick::Had(g_hits, g_win.obj, kick::kNoBlow, now, 700)) {
        g_win = Window{};
        return nullptr;
    }
    const V3 d = Sub(x->middle, feet);
    if (!kick::InWindow(now - g_win.opened, std::sqrt(d.x * d.x + d.z * d.z), d.y, g_winWaist) || HeldNow(g_win.obj, x->middle, x->charge)) { return nullptr; }
    return g_win.obj;
}

void MagnetTake(uintptr_t player, V3 feet, V3 facing, int state, int side, ULONGLONG now)
{
    const V3 f = Norm(V3{ facing.x, 0.0f, facing.z });
    if (!(Len(f) > 0.5f)) { return; }
    const float c[3] = { feet.x + 0.3f * f.x, feet.y + 0.6f, feet.z + 0.3f * f.z };
    uintptr_t objs[128];
    const int n = PhysObjectsNear(c, 2.6f, objs, 128);
    const float left = kick::TimeLeft(now - g_blow);
    kick::Pick best;
    void* take = nullptr;
    Thing it;
    kick::InZone where;
    unsigned saw = 0, held = 0, wall = 0, heavy = 0;
    char viaWin[120] = "";
    {
        Thing wx;
        void* wo = WindowNow(feet, now, &wx);
        if (wo && Reaches(player, feet, wo, wx.middle)) {
            take = wo;
            it = wx;
            where = kick::Zone(feet, f, wx.middle, true, side);
            std::snprintf(viaWin, sizeof(viaWin), " | WINDOW: %s %llu ms ago, %.2f m up (the waist %.2f m)", g_win.how, now - g_win.opened, wx.middle.y - feet.y, g_winWaist);
            ++g_winUsed;
        }
    }
    for (int i = 0; i < n && !take; ++i) {
        void* o = reinterpret_cast<void*>(objs[i]);
        Thing x;
        if (!o || objs[i] == player || BodyGrabIsAi(o) || !ReadThing(o, &x)) { continue; }
        V3 p = x.known && !x.item && !x.limb ? kick::NearPoint(feet, f, x.p.wmn, x.p.wmx) : x.middle;
        kick::InZone z = kick::Zone(feet, f, p, x.item, side);
        const bool falls = x.runs && x.vel.y < -1.0f;
        if (falls) {   // a falling thing: where it will be when the foot is at its fastest
            const V3 q = kick::Ahead(p, x.vel, left);
            const kick::InZone zq = kick::Zone(feet, f, q, x.item, side);
            if (zq.on || !z.on) { p = q; z = zq; }
        }
        if (!z.on) {
            const float d = Len(Sub(x.middle, feet));
            if (x.item && d < 2.5f && d < g_mag.nearM) {
                g_mag.nearM = d;
                std::snprintf(g_mag.nearWhat, sizeof(g_mag.nearWhat), "%s '%s' %p, %.1f m: %s (%.2f ahead, %.2f to the side, %.2f up%s)", x.What(), x.known ? x.p.mesh : "?", o, d,
                              falls && z.up < -kick::kZoneDownM ? "falling past, below the foot by then" : kick::WhyOut(z, true, side), z.ahead, z.side, z.up, falls ? ", falling" : "");
            }
            continue;
        }
        ++saw;
        if (x.m > kick::kMagnetKg || !(x.m > 0.05f)) { ++heavy; continue; }
        if (kick::Had(g_hits, o, g_blow, now, 400)) { continue; }
        if (HeldNow(o, x.middle, x.charge)) { ++held; continue; }
        const V3 d = Sub(p, feet);
        const kick::Pick me = { x.charge > 0 ? kick::kCharge : x.item ? kick::kItem : kick::kProp, std::sqrt(d.x * d.x + d.z * d.z) };
        if (!kick::Better(me, best)) { continue; }
        if (!Reaches(player, feet, o, p)) { ++wall; continue; }
        best = me;
        take = o;
        it = x;
        where = z;
    }
    g_mag.saw = std::max(g_mag.saw, saw);
    g_mag.held = std::max(g_mag.held, held);
    g_mag.wall = std::max(g_mag.wall, wall);
    g_mag.heavy = std::max(g_mag.heavy, heavy);
    int id = -1;
    if (!take || !BodyGrabObjectId(take, &id)) { return; }
    const bool fromWin = take == g_win.obj;
    if (fromWin) { g_win = Window{}; }
    g_mag.done = true;
    g_mag.low = where.up <= kick::kGroundM && Len(it.vel) < 1.0f;
    g_mag.obj = take;
    g_mag.window = fromWin;
    g_mag.id = id;
    g_mag.at = now;
    const V3 meet = Add(feet, Add(Mul(f, g_spot[state].ahead), { 0.0f, g_spot[state].up, 0.0f })), v = kick::PullVel(it.middle, meet, kick::kPullS);
    bool ok = true;
    const char* woke = "";
    if (it.item && !it.runs && KickWakeFrozen) { WakeItem(take, &woke); }   // it comes to the foot only if its physics runs
    char frz[160] = "";
    if (!it.runs) { std::snprintf(frz, sizeof(frz), ", frozen%s%s", woke[0] ? " - the wake: " : "", woke); }
    if (!it.item) {                 // a prop: one blow that carries it there (and wakes it, if it was frozen)
        const V3 dv = it.runs ? Sub(v, it.vel) : v, way = Norm(dv);
        const float dir[3] = { way.x, way.y, way.z };
        ok = HeavyPropKicked(take, nullptr, dir, it.m * Len(dv));
    }
    if (Line()) {
        LOG("[KICK] MAGNET, %llu ms into %s: %u in the zone (%u in a hand, %u behind something, %u too heavy) -> takes %s '%s' %p (%.1f kg%s), %.2f m ahead, %.2f m to the %s, %.2f m up, "
            "moving at %.1f m/s%s%s", now - g_blow, StateName(state), saw, held, wall, heavy, it.What(), it.known ? it.p.mesh : "?", take, it.m, frz, where.ahead,
            std::fabs(where.side), where.side < 0.0f ? "left" : "right", where.up, Len(it.vel), viaWin, ok ? "" : " *** it did not come ***");
    }
    if (!ok) { g_mag.obj = nullptr; }
}

void MagnetTick(uintptr_t player, const RigLegs& legs, V3 feet, V3 facing, ULONGLONG now)
{
    const int state = legs.state;
    if (!KickMagnet) { g_mag.obj = nullptr; return; }
    const V3 f = Norm(V3{ facing.x, 0.0f, facing.z });
    // the foot that goes out
    const bool leg = legs.bones && Len(Sub(ToV(legs.ankle[0]), feet)) < 3.0f;
    int foot = 0;
    float out = -1e9f;
    for (int h = 0; h < 2 && leg; ++h) { const float a = Dot(Sub(ToV(legs.toe[h]), feet), f); if (a > out) { out = a; foot = h; } }
    if (!g_mag.obj && !g_mag.done && kick::IsKick(state) && now - g_blow <= kick::kTakeMs && (leg ? out > 0.30f || now - g_blow >= kick::kWindUpMs : now - g_blow >= kick::kWindUpMs)) {
        MagnetTake(player, feet, f, state, leg ? (foot == 0 ? +1 : -1) : 0, now);   // + = the right foot swings
    }
    if (!g_mag.obj) { return; }
    Thing x;
    if (!BodyGrabObjectAlive(g_mag.obj, g_mag.id) || kick::Had(g_hits, g_mag.obj, g_blow, now, 400) || !ReadThing(g_mag.obj, &x) || HeldNow(g_mag.obj, x.middle, x.charge)) {
        g_mag.obj = nullptr;        // gone, taken, or the foot itself has hit it
        return;
    }
    const int s = kick::On(state) ? state : kick::kStand;
    const V3 meet = Add(feet, Add(Mul(f, g_spot[s].ahead), { 0.0f, g_spot[s].up, 0.0f }));
    const ULONGLONG since = now - g_mag.at;
    const float toFoot = leg ? Len(Sub(x.middle, kick::Mix(ToV(legs.ankle[foot]), ToV(legs.toe[foot]), 0.5f))) : 1e9f;
    if (kick::PullStep(Len(Sub(x.middle, meet)), toFoot, x.item || x.runs, since) == kick::Pull::Wait) {
        if (since > kick::kWakeLateMs) {
            if (Line()) { LOG("[KICK] MAGNET *** '%s' %p did not wake: left where it is ***", x.known ? x.p.mesh : "?", g_mag.obj); }
            g_mag.obj = nullptr;
        } else if (x.item) {
            const V3 v = kick::PullVel(x.middle, meet, kick::kPullS - since * 0.001f);
            const float to[3] = { v.x, v.y, v.z };
            LidObjSetVel(g_mag.obj, to);
        }
        return;
    }
    Blow k;
    k.state = s;
    k.foot = foot;
    k.facing = f;
    k.look = LookWay(f);
    k.feet = feet;
    k.low = g_mag.low;
    kick::Touch t;                  // the foot's blow, straight ahead
    t.on = true;
    t.vel = Mul(f, std::fmax(g_top < kick::kMaxMps ? g_top : kick::kMaxMps, kick::kMinMps));
    t.at = x.middle;
    void* o = g_mag.obj;
    g_mag.obj = nullptr;
    Send(player, k, o, x, t, Len(t.vel), true, now);
}

// The toe's way this update against the level (nothing that moves): the first crossing, and how long the foot then stands still.
void FootAgainstLevel(uintptr_t player, int f, const Blow& k, V3 feet, V3 facing, float sp, double dt, ULONGLONG now)
{
    if (g_lvl.met) {
        if (f != g_lvl.foot) { return; }
        if (sp < 0.5f) { g_lvl.stillMs += static_cast<float>(dt * 1000.0); } else { g_lvl.topAfter = std::fmax(g_lvl.topAfter, sp); }
        return;
    }
    const V3 a = k.a.toe, way = Sub(k.b.toe, a);
    if (!(Len(way) > 0.01f) || Dot(Sub(k.b.toe, feet), facing) < 0.1f) { return; }   // the foot going out, not the one it stands on
    const V3 b = Add(k.b.toe, Mul(Norm(way), 0.04f));
    const float fa[3] = { a.x, a.y, a.z }, fb[3] = { b.x, b.y, b.z };
    float hit[3], nrm[3];
    void* owner = nullptr;
    if (!PhysWorldRayOwner(player, fa, fb, hit, nrm, &owner) || owner) { return; }
    g_lvl.met = true;
    g_lvl.foot = f;
    g_lvl.at = now;
    g_lvl.wall = nrm[1] < 0.6f;
    g_lvl.out = Dot(Sub(ToV(hit), feet), facing);
}

}  // namespace

bool KickAimFrom(uintptr_t player, const float* from, float mps, float* out, char* said, int n)
{
    float feet[3];
    if (!player || !out || !HandCollisionWorldPos(reinterpret_cast<void*>(player), feet)) { return false; }
    const PlayerBodyNow& me = PlayerBodyGet();
    float anchor[3], head[3], cby = 1.0f, sby = 0.0f;
    const V3 facing = me.n ? me.fwd : RigTrackingFrameRead(anchor, &cby, &sby, head, nullptr) ? V3{ -sby, 0.0f, -cby } : V3{};
    Blow k;
    k.facing = facing;
    k.look = LookWay(facing);
    k.feet = ToV(feet);
    if (!(Len(k.look) > 0.5f)) { return false; }
    if (!kick::On(g_state) && GetTickCount64() - g_lookedAt > 600) { LookRound(player, feet); }   // a kick that runs keeps its own look (who lay on the ground before it)
    const V3 v = from ? LookAim(player, k, ToV(from), mps, said, static_cast<size_t>(n)) : k.look;
    out[0] = v.x; out[1] = v.y; out[2] = v.z;
    return true;
}

bool PropKickedJust(const void* obj) { return PropKick && obj && (Coming(obj) || kick::Had(g_hits, obj, kick::kNoBlow, GetTickCount64(), 700)); }

void PropKickTick(uintptr_t player)
{
    COSTP("kick");
    RigLegs legs;
    float feet[3];
    if (!PropKick || !player || !RigLegsRead(&legs) || !HandCollisionWorldPos(reinterpret_cast<void*>(player), feet)) { g_foot[0].on = g_foot[1].on = false; g_state = -99; return; }
    const ULONGLONG now = GetTickCount64();
    const double t = Clock();
    WatchTick(player, now);
    WindowTick(player, now);
    const int was = g_state, state = legs.state;
    g_state = state;
    if (kick::On(was) && (!kick::On(state) || kick::NewBlow(was, state)) && Line()) {
        char empty[220] = "";
        if (KickMagnet && !g_mag.done && !g_made) {
            std::snprintf(empty, sizeof(empty), " | NEAREST throwable or weapon within 2.5 m: %s", g_mag.nearWhat[0] ? g_mag.nearWhat : "none");
        }
        char lvl[200] = " | the foot met nothing of the level";
        if (g_lvl.met) {
            std::snprintf(lvl, sizeof(lvl), " | the %s foot met %s %llu ms in, %.2f m out, then stood still %.0f ms (up to %.1f m/s after)%s", g_lvl.foot ? "LEFT" : "RIGHT",
                          g_lvl.wall ? "A WALL" : "THE GROUND", g_lvl.at - g_blow, g_lvl.out, g_lvl.stillMs, g_lvl.topAfter, g_lvl.stillMs >= 100.0f ? " *** STUCK ***" : "");
        }
        LOG("[KICK] END after %llu ms: the leg up to %.1f m/s, %.2f m ahead of the player | touched %d things, kicked %d | the zone: %u thing(s) (%u in a hand, %u behind something, %u too heavy)%s%s%s%s", now - g_blow, g_top, g_reach,
            g_touched, g_made, g_mag.saw, g_mag.held, g_mag.wall, g_mag.heavy, !KickMagnet ? ", the magnet is OFF" : g_mag.done ? ", took one" : ", took nothing",
            g_noBones ? " | *** the leg's bones could not be read ***" : "", lvl, empty);
    }
    if (kick::On(was) && (!kick::On(state) || kick::NewBlow(was, state))) { g_lastEnd = now; g_lastTook = g_mag.done || g_made > 0; }
    if (kick::NewBlow(was, state)) {
        g_blow = now;
        g_top = g_reach = 0.0f;
        g_made = g_touched = 0;
        g_noBones = false;
        g_mag = Magnet{};
        g_lvl = FootLevel{};
        LookRound(player, feet);
        if (Line()) {
            LOG("[KICK] %s begins (controller group %d) - %d people within %.0f m%s", StateName(state), legs.group, g_nSeen, throwaim::kMaxM,
                g_lastTook && now - g_lastEnd < 150 ? " | right after a kick that hit (the game's second kick): its thing is gone already" : "");
        }
    }
    const bool trackers = HeavyKick && FootTrackers;
    if (!kick::On(state) && !trackers && !g_mag.obj) { g_foot[0].on = g_foot[1].on = false; return; }
    const PlayerBodyNow& me = PlayerBodyGet();
    float anchor[3], head[3], cby = 1.0f, sby = 0.0f;
    const bool frame = RigTrackingFrameRead(anchor, &cby, &sby, head, nullptr);
    const V3 facing = me.n ? me.fwd : frame ? V3{ -sby, 0.0f, -cby } : V3{};
    const V3 look = LookWay(facing);
    for (int f = 0; f < 2; ++f) {   // 0 = right
        Foot& ft = g_foot[f];
        Blow k;
        k.state = kick::On(state) ? state : 0;
        k.foot = f;
        k.facing = facing;
        k.look = look;
        k.feet = ToV(feet);
        XrPosef p{};
        k.tracker = trackers && frame && GetFootTrackerPose(f, p);   // a real foot wins over the drawn one
        bool ok = k.tracker;
        if (k.tracker) {
            const bodycombat::V3 w = bodycombat::TrackingToWorld({ anchor[0], anchor[1], anchor[2] }, cby, sby, { head[0], head[1], head[2] }, { p.position.x, p.position.y, p.position.z });
            const V3 a = { w.x, w.y, w.z };
            k.b = { { a.x, a.y + 0.40f, a.z }, a, Add(a, Add(Mul(facing, 0.13f), { 0.0f, -0.03f, 0.0f })) };
        } else if (kick::On(state)) {
            k.b = { ToV(legs.knee[f]), ToV(legs.ankle[f]), ToV(legs.toe[f]) };
            ok = legs.bones && Len(Sub(k.b.ankle, ToV(feet))) < 3.0f;
            if (!ok) { g_noBones = true; }
        }
        const double dt = t - ft.at;
        if (ok && ft.on && dt <= 0.002) { continue; }   // asked twice in one moment: the last place stays
        if (ok && ft.on && dt < 0.1 && kick::Moved(ft.leg, k.b) < 2.0f) {
            k.a = ft.leg;
            k.dt = static_cast<float>(dt);
            const float sp = kick::Moved(k.a, k.b) / k.dt;
            g_top = std::fmax(g_top, sp);
            const float out = Dot(Sub(k.b.toe, ToV(feet)), facing);
            if (out > g_reach) {
                g_reach = out;
                if (!k.tracker && kick::IsKick(state) && out > 0.5f) { g_spot[state] = kick::SpotOf(out, k.b.ankle.y - feet[1]); }
            }
            if (sp >= kick::kTouchMps) { KickAll(player, k, now); }
            if (!k.tracker && kick::On(state)) { FootAgainstLevel(player, f, k, ToV(feet), facing, sp, dt, now); }
        }
        ft.leg = k.b;
        ft.at = t;
        ft.on = ok;
    }
    MagnetTick(player, legs, ToV(feet), facing, now);
}

}  // namespace dlvr
