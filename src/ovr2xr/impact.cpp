// impact.cpp - Round A of the physics combat plan (docs/plans/2026-12-12-physics-combat-plan.md): impact damage.
//
// THE MONITOR. Five times a second the movable physics bodies within 12 m are listed (BodyGrabObjectsNear + BodyGrabBodyNear):
// loose props, severed limbs, corpses, and the enemies the player has handled (held, thrown, shoved, knocked - impact_logic.h's
// Touches, PLANCK's 5 s linger). Up to 48 are tracked; every game tick their velocity is read (IPhBody::GetPointVel at the centre,
// BodyGrabBodyVel - physics combat plan R4) and two things are looked for:
//   (a) a HIT - a body moving at least 5.7 m/s whose swept path (last centre -> this centre, a ball sized by its mass) touches a live
//       enemy's ragdoll hitbox. Damage by ½mv² (impact_logic.h Evaluate), the part by the bone nearest the contact. Projectiles the
//       player did not touch (a barrel rolling down a hill) need the base game's 7.1 m/s and 10 kg.
//   (b) a SLAM - a handled enemy's heaviest body loses impact_slam_dv_mps of speed in one step with the world in front of it
//       (PhysWorldRay): plowed into a wall, a car, a tree, thrown onto the ground. The mass is its whole ragdoll's (capped 90 kg).
// THE DELIVERY (R1): the game's own hit, +DC7190 with Special_CollisionDamage x damage (pushgrab.cpp PushGrabImpactHit); a stagger
// is the shove's body bump (PushGrabStagger), a knock-down the shove's SetShouldFall (PushGrabKnockDown). A held enemy is not knocked
// down (the hold owns it) - it takes the damage only.
//
// [DEP: impact_damage] required-for=impact damage (Round A)  tree=INERT at impact_damage=0 (ImpactTick returns at its first test)
#include "proppush_logic.h"   // the 50 Hz step
#include "propindex.h"   // PropIndexNear - the shared prop map
#include "propguard.h"   // F1: PropGuardWrote after every push
#include "propguard_logic.h"
#include "physdmg.h"     // PhysDmgPropStrike - a spiked / bladed prop cuts and sticks (Jay 2026-12-13)
#include "lidhand.h"     // LidObjWorld
#include "propindex_logic.h"
#include "impact.h"
#include "costp.h"   // PERF-P
#include "impact_logic.h"
#include "xpwatch.h"     // XP2: XpNoteEnvHit
#include "physcontact_logic.h"   // P2: props against actors / the player's body

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "physbody.h"   // PhysObjectsNear
#include "bodygrab.h"    // BodyGrabObjectsNear / BodyNear / BodyVel / RagdollHitboxes / AisNear / AiDead / StabPick / HeldObject
#include "boneblend.h"   // RigGripWorldRead
#include "fistswap.h"    // FistSwapLiveObject
#include "heavyprop.h"   // HeavyPropOnHit / HeavyPropReachOf - Round C
#include "handcoll.h"    // Round B: HandCollisionEnemyBodies / BoneName / WorldPos - the standing enemies' bones
#include "bodycombat_logic.h"   // RegionOfBone / PartOfRegion
#include "physworld.h"   // PhysWorldRay
#include "playerbody.h"  // SolidsOf - H2
#include "pushgrab.h"    // PushGrabImpactHit / PushGrabStagger / PushGrabKnockDown
#include "stabstick.h"   // StabStickHolds
#include "propstab.h"    // PropStabLodgedIn
#include "xray.h"        // PX1: XrayStrike
#include "xray_logic.h"
#include "propknock_logic.h"   // PX2: when has a prop knocked against something
#include "propsound.h"         // PropSoundAt / PropNoiseAt
#include "propsound_logic.h"
#include "propsound_pick.h"    // PROPS PS1: which sound, how far it is heard
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

// The settings (ImpactDamage, ImpactDamageScale, ImpactMinJ, ImpactCap, ImpactStaggerMomentum, ImpactKnockMomentum, ImpactSlamDvMps) live in physsettings.inc since the DLX split: the layer owns them, plugin.cpp mirrors them.

namespace {

using impact::V3;

constexpr float kRadiusM = 12.0f;
constexpr int   kMaxTracks = 48;
constexpr int   kMaxScan = 128;
constexpr ULONGLONG kScanMs = 200;
constexpr float kAiMassCapKg = 90.0f;
constexpr uintptr_t kWorld = 1;
constexpr float kGroundSlamMps = 5.0f;   // Round B: onto the ground only this hard counts (a fall is not a slam)   // the pair cooldown's "target" for a slam into the world

// PX2: what the sound of a tracked prop needs, from the velocities ImpactTick reads anyway
struct Knocking {
    knock::State st;
    knock::Loud  loud;
    V3    was, before, pos;        // its velocity and middle at the last update; its middle now
    V3    inHand[2];               // its middle in each hand's frame at the last update
    bool  inOk[2] = {};
    bool  step = false, held = false, mine = false;
    float flesh = 0.0f;            // this update it met an enemy at this speed ...
    V3    fleshAt;                 // ... there
};
struct Track {
    void* obj = nullptr;
    int   id = -1;
    int   body = -1;
    float mass = 0.0f;     // the body's own mass (a prop) / the whole ragdoll's (an enemy)
    bool  ai = false;
    bool  live = false;
    V3    prevPos, prevVel;
    bool  limb = false;    // H2: a severed limb - judged along its boxes, each point at its own speed
    int   nPts = 0;
    V3    ptVel[9];        // ... as they were last update
    bool  prevOk = false;
    Knocking kn;
};

Track g_t[kMaxTracks];
int g_n = 0;
ULONGLONG g_lastScan = 0;
double g_lastTick = 0.0;
impact::Touches g_touch;
impact::Touches g_others;    // PX1: props an explosion or a zombie moved since the player last touched them
impact::Touches g_knocked;   // enemies this knocked down (not knocked again while down)
impact::PairCooldown g_cool;
unsigned g_lines = 0, g_slamMiss = 0;
unsigned long g_hits = 0, g_slams = 0;
bool g_said = false;

// XP2: the player's own props on their way: where each left the hand. Also what keeps a prop tracked that fell out of the 12 m (a tall roof).
struct Fly { void* obj = nullptr; int id = -1; double at = -1e9; impact::FallRef ref; };
Fly g_fly[16];
Fly* FlyOf(const void* obj, int id)
{
    for (Fly& f : g_fly) { if (f.obj == obj && f.id == id) { return &f; } }
    return nullptr;
}
void FlyStep(const void* obj, int id, float y, float vy, bool held, float dt, double now)
{
    Fly* f = FlyOf(obj, id);
    if (!f) {
        f = &g_fly[0];
        for (Fly& x : g_fly) { if (x.at < f->at) { f = &x; } }
        *f = Fly{};
        f->obj = const_cast<void*>(obj);
        f->id = id;
    } else if (now - f->at > 1.0) { f->ref = impact::FallRef{}; }   // not the player's for a while: a new touch starts anew
    f->at = now;
    f->ref.Step(y, vy, held, dt);
}

// Between two updates GetTickCount64 says 0, 15.6 or 31 ms (it moves in 15.6 ms steps): at 60 Hz every 15th update counted double, at 90 Hz a third of
// them were thrown away as "no time went by" - a slam or a knock in one of those was never seen, and the body's own speed read twice too fast or not at all.
double Clock()
{
    static const double f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return 1.0 / static_cast<double>(q.QuadPart); }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * f;
}
double NowS() { return static_cast<double>(GetTickCount64()) / 1000.0; }
V3 ToV(const float a[3]) { return { a[0], a[1], a[2] }; }

impact::Config Cfg()
{
    impact::Config c;
    c.scale = ImpactDamageScale;
    c.minJ = ImpactMinJ;
    c.cap = ImpactCap;
    c.staggerMomentum = ImpactStaggerMomentum;
    c.knockMomentum = ImpactKnockMomentum;
    c.slamDvMps = ImpactSlamDvMps;
    c.heavyMinMps = HeavyImpactMinMps;   // Round C
    return c;
}

bool HeldByPlayer(const void* o)
{
    bool relict = false;
    return o && (BodyGrabHeldObject(0, &relict) == o || BodyGrabHeldObject(1, &relict) == o || PhysWorldHoldingObject(o));
}

// An enemy's whole ragdoll: the sum of its bodies' masses and its heaviest body (the torso / pelvis). False = no ragdoll now.
bool AiRagdoll(void* ai, int* body, float* mass)
{
    BodyGrabHitbox hb[24];
    const int nh = BodyGrabRagdollHitboxes(ai, hb, 24);
    if (nh <= 0) { return false; }
    int seen[24];
    int ns = 0, best = -1;
    float sum = 0.0f, bestM = 0.0f;
    for (int k = 0; k < nh; ++k) {
        int bi = -1;
        float pos[3], m = 0.0f;
        if (BodyGrabBodyNear(ai, hb[k].c, &bi, pos, &m) != 1 || bi < 0) { continue; }
        bool dup = false;
        for (int j = 0; j < ns; ++j) { dup = dup || seen[j] == bi; }
        if (dup) { continue; }
        seen[ns++] = bi;
        sum += m;
        if (m > bestM) { bestM = m; best = bi; }
    }
    if (best < 0) { return false; }
    *body = best;
    *mass = std::fmin(sum, kAiMassCapKg);
    return true;
}

// The tracked set, refreshed: handled enemies first, then by distance. A body tracked before keeps its last sample.
void Scan(uintptr_t player, const float centre[3], double now)
{
    COSTP("impact scan");
    // enemies from the level query (the index holds props only); props from THE PROP INDEX (running ones - a frozen object is no
    // projectile), so no per-scan physics reads of level geometry here
    uintptr_t objs[kMaxScan];
    int n = PhysObjectsNear(centre, kRadiusM, objs, kMaxScan);
    {
        int w = 0;
        // test 7 (dlvr_crash.log 19:54:54): the level query's list held entries 0x13F / 0x140 - no object; minus the control-object offset they
        // became 0x127 / 0x128 and were handed to BodyGrabIsAi. No object lives below 64 KB.
        for (int i = 0; i < n; ++i) { if (objs[i] >= 0x10000 && BodyGrabIsAi(reinterpret_cast<void*>(objs[i]))) { objs[w++] = objs[i]; } }
        n = w;
        static PropHit hits[64];
        const int np = PropIndexNear(centre, kRadiusM, propidx::kRunning, hits, 64);
        for (int i = 0; i < np && n < kMaxScan; ++i) { objs[n++] = reinterpret_cast<uintptr_t>(hits[i].obj); }
        // XP2: a prop the player let go of stays tracked past the 12 m, as long as the index has it (26 m): its hit far below is still the player's
        for (const Fly& f : g_fly) {
            if (!f.obj || now - f.at > 5.0 || n >= kMaxScan) { continue; }
            bool in = false;
            for (int i = 0; i < n && !in; ++i) { in = objs[i] == reinterpret_cast<uintptr_t>(f.obj); }
            PropHit ph;
            if (in || !PropIndexGet(f.obj, &ph) || ph.id != f.id) { continue; }
            objs[n++] = reinterpret_cast<uintptr_t>(f.obj);
            static unsigned s_far = 0;
            if (s_far++ < 10) { LOG("[IMPACT] FAR: '%s' is past 12 m and still followed (the player let go of it)", ph.mesh); }
        }
    }
    struct Cand { Track t; float key; };
    static Cand c[kMaxScan];
    int nc = 0;
    for (int i = 0; i < n && nc < kMaxScan; ++i) {
        void* o = reinterpret_cast<void*>(objs[i]);
        if (!o || objs[i] == player || StabStickHolds(o) || FistSwapLiveObject(objs[i])) { continue; }
        const bool touched = g_touch.Recent(objs[i], now, 5.0) || HeldByPlayer(o);
        Track t;
        t.obj = o;
        t.ai = BodyGrabIsAi(o);
        float pos[3] = {};
        if (t.ai) {
            const int dead = BodyGrabAiDead(o);
            if (dead < 0 || !touched) { continue; }   // an enemy the player has not handled is a target only
            t.live = dead == 0;
            if (!AiRagdoll(o, &t.body, &t.mass)) { continue; }
            float v[3];
            if (!BodyGrabBodyVel(o, t.body, pos, v)) { continue; }
        } else {
            float m = 0.0f;
            // over 400 kg (a car, the buggy - the game's own vehicle damage) is a surface to slam into, never a projectile
            if (BodyGrabBodyNear(o, centre, &t.body, pos, &m) != 1 || !(m >= 0.1f) || m > 400.0f) { continue; }
            t.mass = m;
            t.limb = BodyGrabIsRelict(o);
        }
        if (!BodyGrabObjectId(o, &t.id)) { continue; }
        const float d[3] = { pos[0] - centre[0], pos[1] - centre[1], pos[2] - centre[2] };
        c[nc].t = t;
        c[nc].key = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - (touched ? 1000.0f : 0.0f);
        ++nc;
    }
    // the nearest kMaxTracks (a partial selection sort - nc is small)
    Track next[kMaxTracks];
    int nn = 0;
    for (; nn < kMaxTracks && nn < nc; ++nn) {
        int bi = nn;
        for (int j = nn + 1; j < nc; ++j) { if (c[j].key < c[bi].key) { bi = j; } }
        if (bi != nn) { const Cand tmp = c[nn]; c[nn] = c[bi]; c[bi] = tmp; }
        next[nn] = c[nn].t;
        for (int k = 0; k < g_n; ++k) {
            if (g_t[k].obj == next[nn].obj && g_t[k].id == next[nn].id && g_t[k].body == next[nn].body) {
                next[nn].prevPos = g_t[k].prevPos;
                next[nn].prevVel = g_t[k].prevVel;
                next[nn].prevOk = g_t[k].prevOk;
                next[nn].nPts = g_t[k].nPts;
                next[nn].kn = g_t[k].kn;
                for (int q = 0; q < 9; ++q) { next[nn].ptVel[q] = g_t[k].ptVel[q]; }
                break;
            }
        }
    }
    for (int k = 0; k < nn; ++k) { g_t[k] = next[k]; }
    g_n = nn;
}

void Deliver(uintptr_t player, void* target, const impact::Hit& h, const impact::Result& r, const float origin[3], const char* what,
             const void* obj, bool held, const float* xrayAt = nullptr, const float* xrayVel = nullptr)
{
    const char* whyHit = "no damage";
    const char* whyKnock = "none";
    bool hitOk = false, knockOk = false;
    void* const pl = reinterpret_cast<void*>(player);
    if (r.damage > 0.0f) { hitOk = PushGrabImpactHit(target, pl, r.damage, origin, &whyHit); }
    // PX1: after the damage, so the killing hit shows it too; before the knock-down, while it still stands as it was hit
    const char* const xr = xrayAt && hitOk ? ImpactXray(pl, target, const_cast<void*>(obj), xrayAt, xrayVel, h.speed) : "-";
    if (r.knock == impact::Knock::KnockDown && !held) {
        knockOk = PushGrabKnockDown(target, pl, &whyKnock);
        if (knockOk) { g_knocked.Note(reinterpret_cast<uintptr_t>(target), NowS()); }
    } else if (r.knock != impact::Knock::None && !held) {
        knockOk = PushGrabStagger(target, pl, origin, &whyKnock);
    } else if (r.knock != impact::Knock::None) {
        whyKnock = "held - the hold owns it";
    }
    if (h.player) { g_touch.Note(reinterpret_cast<uintptr_t>(target), NowS()); }   // a player-made impact: its fall is the player's too
    // Round C: a heavy body that felled the enemy rolls on through it (heavyprop.cpp keeps most of its momentum)
    HeavyPropOnHit(const_cast<void*>(obj), target, r.knock == impact::Knock::KnockDown && knockOk, h.mass);
    if (g_lines < 150) {
        ++g_lines;
        // [PROBE: IMPACT] gate=impact_damage  site=FLAT  log-only=no
        LOG("[IMPACT] %s - %p (%.1f kg at %.1f m/s, %s) -> enemy %p %s | %.0f J, %.0f kg m/s -> damage %.1f (%s), %s (%s) | x-ray: %s | #%lu hits #%lu slams",
            what, obj, h.mass, h.speed, h.player ? "the player's" : "on its own", target, impact::PartName(h.part), r.energyJ, r.momentum,
            r.damage, hitOk ? "sent" : whyHit, impact::KnockName(r.knock), r.knock == impact::Knock::None ? "-" : knockOk ? "sent" : whyKnock,
            xr, g_hits, g_slams);
    }
}

// The shapes a moving body can hit on one enemy: a FALLEN enemy's ragdoll hitboxes; a STANDING one's live bones as the hand collision
// poses them (Round B - a standing enemy has no ragdoll, so Round A's hitbox test never met one); else (standing, not tracked - farther
// than the hand collision looks) a 1.75 m capsule up from its feet. part: the hit part, by bone / by height.
struct TShape { V3 a, b; float r; int bone; };   // bone: handcoll kBones index, -1 the capsule, -2 a ragdoll hitbox
int TargetShapes(void* ai, const EnemyBody* bodies, int nb, TShape* out, int cap)
{
    BodyGrabHitbox hb[24];
    const int nh = BodyGrabRagdollHitboxes(ai, hb, 24);
    int n = 0;
    if (nh > 0) {
        for (int k = 0; k < nh && n < cap; ++k) {
            const BodyGrabHitbox& x = hb[k];
            V3 sa = ToV(x.c), sb = sa;
            float r = 0.0f;
            if (x.shape == 2) {
                // capsule: r + cylinder length along local Z (rotate (0,0,len/2) by q = x y z w)
                const float qx = x.q[0], qy = x.q[1], qz = x.q[2], qw = x.q[3], hz = x.prm[1] * 0.5f;
                const V3 off = { 2.0f * (qx * qz + qw * qy) * hz, 2.0f * (qy * qz - qw * qx) * hz, (1.0f - 2.0f * (qx * qx + qy * qy)) * hz };
                sa = impact::Sub(sa, off);
                sb = impact::Add(sb, off);
                r = x.prm[0];
            } else {
                r = x.shape == 1 ? x.prm[0] : 0.5f * std::fmin(x.prm[0], std::fmin(x.prm[1], x.prm[2])) + 0.02f;
            }
            out[n++] = { sa, sb, r, -2 };
        }
        return n;
    }
    for (int i = 0; i < nb; ++i) {
        if (bodies[i].ai != ai) { continue; }
        for (int k = 0; k < bodies[i].n && n < cap; ++k) {
            out[n++] = { ToV(bodies[i].a[k]), ToV(bodies[i].b[k]), bodies[i].r[k], bodies[i].bone[k] };
        }
        return n;
    }
    float feet[3];
    if (cap > 0 && HandCollisionWorldPos(ai, feet)) {
        out[n++] = { { feet[0], feet[1] + 0.3f, feet[2] }, { feet[0], feet[1] + 1.45f, feet[2] }, 0.3f, -1 };
    }
    return n;
}

// What of the tracked thing can meet a target: its middle as one ball, or (H2) three points along each of a limb's boxes - swung, its far end is much
// faster than its middle.
struct Strike { V3 from, to, v; float r; };
int Strikes(Track& t, V3 pos, V3 vel, float dt, Strike out[9])
{
    if (t.limb) {
        pbody::Solid s[3];
        const int ns = SolidsOf(t.obj, pbody::Pose{}, s, 3);
        int n = 0;
        for (int i = 0; i < ns; ++i) {
            const float h[3] = { s[i].half.x, s[i].half.y, s[i].half.z };
            const int a = h[0] >= h[1] && h[0] >= h[2] ? 0 : h[1] >= h[2] ? 1 : 2;
            const float r = 0.5f * (h[(a + 1) % 3] + h[(a + 2) % 3]), reach = std::fmax(0.0f, h[a] - r);
            for (int k = -1; k <= 1; ++k) {
                const pbody::V3 ax = { a == 0 ? reach * k : 0.0f, a == 1 ? reach * k : 0.0f, a == 2 ? reach * k : 0.0f };
                const pbody::V3 p = pbody::Add(s[i].c, pbody::Rot(s[i].q, ax));
                const float at[3] = { p.x, p.y, p.z };
                float v[3], w[3];
                if (!HeavyPropBodyMotion(t.obj, t.body, at, v, w)) { continue; }
                Strike& o = out[n];
                o.to = { p.x, p.y, p.z };
                o.v = ToV(v);
                o.from = impact::Sub(o.to, impact::Mul(o.v, dt));
                o.r = r + 0.02f;
                const V3 now = o.v;
                if (n < t.nPts && impact::Len(t.ptVel[n]) > impact::Len(now)) { o.v = t.ptVel[n]; }   // the body has slowed it already
                t.ptVel[n++] = now;
            }
        }
        t.nPts = n;
        if (n) { return n; }
    }
    out[0] = { t.prevPos, pos, impact::Len(t.prevVel) > impact::Len(vel) ? t.prevVel : vel, std::fmax(0.10f + 0.04f * std::cbrt(t.mass), t.ai || t.limb ? 0.0f : HeavyPropReachOf(t.obj)) };
    return 1;
}

// (a) the tracked body's swept ball against the live enemies near it
void CheckHit(uintptr_t player, Track& t, V3 pos, V3 vel, float dt, double now, const impact::Config& cfg, bool player_,
              const EnemyBody* bodies, int nb)
{
    Strike st[9];
    const int nst = Strikes(t, pos, vel, dt, st);
    float fastest = 0.0f;
    V3 fv;
    for (int i = 0; i < nst; ++i) { if (impact::Len(st[i].v) > fastest) { fastest = impact::Len(st[i].v); fv = st[i].v; } }
    if (fastest < impact::MinSpeed(cfg, t.mass, player_, !t.ai && impact::FromAbove(cfg, fv))) { return; }
    const float c[3] = { pos.x, pos.y, pos.z };
    void* ais[24];   // was 8: dead bodies count too, a prop into a crowd over corpses could miss the living
    const int na = BodyGrabAisNear(c, 2.0f + impact::Len(impact::Sub(pos, t.prevPos)), ais, 24);
    for (int i = 0; i < na; ++i) {
        void* ai = ais[i];
        if (!ai || ai == t.obj || reinterpret_cast<uintptr_t>(ai) == player || BodyGrabAiDead(ai) != 0) { continue; }
        if (!g_cool.Ready(reinterpret_cast<uintptr_t>(t.obj), reinterpret_cast<uintptr_t>(ai), now)) { continue; }
        TShape sh[24];
        const int ns = TargetShapes(ai, bodies, nb, sh, 24);
        int bestK = -1;
        float closing = -1.0f;
        V3 contact, centre, vPre;
        for (int j = 0; j < nst; ++j) {   // of what touches it: the fastest
            const float speed = impact::Len(st[j].v);
            float gapJ = 1e9f;
            int kJ = -1;
            V3 cJ, mJ;
            for (int k = 0; k < ns; ++k) {
                float s = 0.0f, tt = 0.0f;
                const float gap = impact::SegSeg(st[j].from, st[j].to, sh[k].a, sh[k].b, &s, &tt) - sh[k].r - st[j].r;
                if (gap < gapJ) {
                    gapJ = gap;
                    kJ = k;
                    cJ = impact::Add(st[j].from, impact::Mul(impact::Sub(st[j].to, st[j].from), s));
                    mJ = impact::Add(sh[k].a, impact::Mul(impact::Sub(sh[k].b, sh[k].a), tt));
                }
            }
            if (kJ < 0 || gapJ > 0.0f) { continue; }
            // the closing speed: the part of the velocity toward the shape (at least half of it - a glancing blow still lands)
            const V3 n = impact::Sub(mJ, cJ);
            const float nl = impact::Len(n);
            const float cl = nl > 1e-3f ? std::fmax(impact::Dot(st[j].v, impact::Mul(n, 1.0f / nl)), 0.5f * speed) : speed;
            if (cl > closing) { closing = cl; bestK = kJ; contact = cJ; centre = mJ; vPre = st[j].v; }
        }
        if (bestK < 0) { continue; }
        const bool above = !t.ai && impact::FromAbove(cfg, vPre);   // P3: a weight coming down onto it - judged by its energy
        impact::Hit h;
        h.mass = t.mass;
        h.speed = closing;
        h.club = t.limb;
        h.player = player_;
        h.targetDown = g_knocked.Recent(reinterpret_cast<uintptr_t>(ai), now, 2.5);
        h.fromAbove = above;
        char bone[64] = {};
        const float cp[3] = { contact.x, contact.y, contact.z };
        const int b = sh[bestK].bone;
        if (b >= 0) {
            h.part = bodycombat::PartOfRegion(bodycombat::RegionOfBone(b));
            std::snprintf(bone, sizeof(bone), "%s", HandCollisionBoneName(b));
        } else if (b == -1) {
            const float up = contact.y - (sh[bestK].a.y - 0.3f);   // over its feet
            h.part = up > 1.45f ? impact::Part::Head : up < 0.85f ? impact::Part::Limb : impact::Part::Torso;
            std::snprintf(bone, sizeof(bone), "capsule %.2f m up", up);
        } else {
            int elem = -1;
            float boneD = 0.0f, hitD = 0.0f;
            if (BodyGrabStabPick(ai, cp, &elem, &boneD, &hitD, bone, sizeof(bone)) == 1) { h.part = impact::PartOfBone(bone); }
        }
        impact::Result r = impact::Evaluate(cfg, h);
        if (closing > t.kn.flesh) { t.kn.flesh = closing; t.kn.fleshAt = contact; }   // PX2: it sounds, harm or not
        g_cool.Mark(reinterpret_cast<uintptr_t>(t.obj), reinterpret_cast<uintptr_t>(ai), now + cfg.pairCooldownS);
        if (!r.counts) {
            // P3's proof both ways: a prop of 2+ kg that reached an enemy and did NOT count says why
            static unsigned s_miss = 0;
            if (!t.ai && t.mass >= 2.0f && s_miss < 40) {
                ++s_miss;
                LOG("[IMPACT] prop %p (%.1f kg) touched enemy %p's %s at %.1f m/s %s - NO damage: %s (%.0f J, floor %.0f J, speed floor %.1f m/s)",
                    t.obj, t.mass, ai, bone[0] ? bone : "?", closing, above ? "from above" : "sideways", r.why, 0.5f * t.mass * closing * closing,
                    cfg.minJ, impact::MinSpeed(cfg, t.mass, player_, above));
            }
            continue;
        }
        // SHARP PROPS (physdmg.cpp): the part of the prop that leads - a spike / a blade square-on cuts or stabs (more per joule than a
        // blunt face) and, deep enough into flesh, STAYS in the body (the stuck-weapon attach, one action under the detach guard)
        bool propStuck = false;
        if (!t.ai && !t.limb) {
            PropHit ph;
            int kind = -1;
            float factor = 1.0f, depth = 0.0f, tipW[3] = {};
            const float vv[3] = { vPre.x, vPre.y, vPre.z };
            if (PropIndexGet(t.obj, &ph) && PhysDmgPropStrike(t.obj, ph.mesh, vv, t.mass, &kind, &factor, &depth, tipW)) {
                r.damage *= factor;
                const bool sticks = PropSpikeStick && kind == physdmg::kPoint && physdmg::Sticks(depth, physdmg::kPoint);
                if (sticks) {
                    StabPick pick;
                    int e = -1;
                    float bd = -1.0f, hd = -1.0f;
                    char nm[48] = {};
                    float W[12];
                    if (BodyGrabStabPick(ai, tipW, &e, &bd, &hd, nm, sizeof(nm)) == 1 && LidObjWorld(t.obj, W)) {
                        pick.body = ai;
                        pick.elem = e;
                        pick.boneD = bd;
                        pick.hitD = hd;
                        strncpy_s(pick.bone, nm, _TRUNCATE);
                        BodyGrabBodyId(ai, &pick.bodyId);
                        std::snprintf(pick.mesh, sizeof(pick.mesh), "%s", ph.mesh);
                        propStuck = StabStickAttach(pick, t.obj, W);
                    }
                }
                static int s_said = 0;
                if (s_said++ < 80) {
                    LOG("[IMPACT] SHARP PROP '%s' led with its %s: damage x%.2f, %.1f cm into flesh%s", ph.mesh, physdmg::FeatName(kind), factor,
                        depth * 100.0f, propStuck ? " - STUCK in the body" : sticks ? " - would stick, the attach was refused" : "");
                }
            }
        }
        (void)propStuck;
        ++g_hits;
        // the hit comes from behind the contact, along the motion
        const float sl = impact::Len(vPre);
        const float origin[3] = { cp[0] - vPre.x / sl * 0.5f, cp[1] - vPre.y / sl * 0.5f, cp[2] - vPre.z / sl * 0.5f };
        char what[112];
        std::snprintf(what, sizeof(what), "HIT by a %s (%s, %s)", t.ai ? (t.live ? "thrown enemy" : "corpse") : t.limb ? (HeldByPlayer(t.obj) ? "severed limb in the hand" : "thrown severed limb") : above ? "prop dropped from above" : "prop",
                      bone[0] ? bone : "?",
                      b == -2 ? "fallen" : b == -1 ? "standing, untracked" : "standing");
        // XP2: a drop, or a concrete block: if the enemy dies of this, it counts as an environment kill. Noted before the hit - the death happens inside it.
        if (player_ && !t.ai && !t.limb && r.damage > 0.0f && !HeldByPlayer(t.obj)) {
            const Fly* f = FlyOf(t.obj, t.id);
            const float fall = f ? f->ref.Fall(contact.y) : 0.0f;
            PropContactInfo pc;
            const bool concrete = PropIndexContact(t.obj, cp, nullptr, &pc) && pc.material && std::strstr(pc.material, "concrete") != nullptr;
            const impact::Env e = impact::EnvKill(fall, t.mass, concrete);
            if (e != impact::Env::None) { XpNoteEnvHit(ai, impact::EnvName(e)); }
            static unsigned s_env = 0;
            if (s_env++ < 80) {
                PropHit f2;
                LOG("[IMPACT] XP: '%s' %.1f kg%s fell %.1f m from the hand -> %s", PropIndexGet(t.obj, &f2) ? f2.mesh : "?", t.mass,
                    concrete ? " concrete" : "", fall, impact::EnvName(e));
            }
        }
        // the place on its skin: from the bone's line toward what hit it (a barrel's own middle is half a metre from any bone)
        const V3 toProp = impact::Sub(contact, centre);
        const float tl = impact::Len(toProp);
        const V3 skin = impact::Add(centre, impact::Mul(toProp, tl > 1e-3f ? std::fmin(sh[bestK].r, tl) / tl : 0.0f));
        const float xa[3] = { skin.x, skin.y, skin.z }, xv[3] = { vPre.x, vPre.y, vPre.z };
        const bool prop = !t.ai && !t.limb;
        Deliver(player, ai, h, r, origin, what, t.obj, HeldByPlayer(ai), prop ? xa : nullptr, prop ? xv : nullptr);
    }
}

// (b) a handled enemy slammed into the world
void CheckSlam(uintptr_t player, const Track& t, V3 pos, V3 vel, float dt, double now, const impact::Config& cfg)
{
    const float lost = impact::SlamSpeed(cfg, t.prevVel, vel, dt);
    if (lost <= 0.0f) { return; }
    if (!g_cool.Ready(reinterpret_cast<uintptr_t>(t.obj), kWorld, now)) { return; }
    const float sp = impact::Len(t.prevVel);
    const V3 dir = impact::Mul(t.prevVel, 1.0f / sp);
    const V3 end = impact::Add(t.prevPos, impact::Mul(dir, sp * dt * 2.0f + 0.45f));
    const float a[3] = { t.prevPos.x, t.prevPos.y, t.prevPos.z }, b[3] = { end.x, end.y, end.z };
    float hit[3] = {}, nrm[3] = {};
    if (!PhysWorldRay(player, a, b, hit, nrm)) {
        if (g_slamMiss < 20) {
            ++g_slamMiss;
            LOG("[IMPACT] enemy %p lost %.1f m/s (%.1f -> %.1f) but no surface ahead - not a slam (an arm / another body stopped it?)",
                t.obj, lost, sp, impact::Len(vel));
        }
        return;
    }
    // Round B: knocked down / swept and simply falling, a body meets the ground at 3-5 m/s - that fall is not a slam. Only a body driven
    // into the ground (thrown down, slammed) scores there; walls, cars and trees score from impact_slam_dv_mps.
    if (nrm[1] > 0.7f && lost < kGroundSlamMps) { return; }
    g_cool.Mark(reinterpret_cast<uintptr_t>(t.obj), kWorld, now + cfg.pairCooldownS);
    impact::Hit h;
    h.mass = t.mass;
    h.speed = lost;
    h.player = true;   // only handled enemies are tracked as slammable
    h.targetDown = g_knocked.Recent(reinterpret_cast<uintptr_t>(t.obj), now, 2.5);
    const impact::Result r = impact::Evaluate(cfg, h);
    if (!r.counts) { return; }
    ++g_slams;
    const float origin[3] = { hit[0] + nrm[0] * 0.5f, hit[1] + nrm[1] * 0.5f, hit[2] + nrm[2] * 0.5f };   // the surface hits it back
    char what[96];
    std::snprintf(what, sizeof(what), "SLAM into the world (normal %.2f %.2f %.2f)", nrm[0], nrm[1], nrm[2]);
    Deliver(player, t.obj, h, r, origin, what, t.obj, HeldByPlayer(t.obj));
}


// ==== P2: props against BODIES - the measurement (physcontact_logic.h) ====
// (1) ACTOR CONTACTS: a tracked prop within reach of a standing enemy's handcoll shape starts a ~0.6 s watch; its end logs the bone,
//     the normal, the speeds and a verdict - does the engine collide props with LIVING actors at all (the bucket on a zombie's head),
//     do actors push props (a zombie walking into a crate)? Only pointers from this tick's HandCollisionEnemyBodies are compared -
//     a watched actor is never called into (rule 1).
// (2) THE PLAYER'S BODY: a prop the walking body runs into - the push force (m dv / dt), the body's speed into it, and the
//     mass-correct cap (PushCap, the prop's REAL mass); a prop driven faster than the cap is slowed to it (never sped up).
struct ContactSlot {
    void* prop = nullptr;
    void* ai = nullptr;
    int aiId = -1, shape = -1, bone = -1;
    bool held = false, playerMade = false;
    float kg = 0.0f;
    V3 n, prevMid;
    physcontact::ActorWatch w;
};
ContactSlot g_cw[8];
unsigned g_verdicts[5] = {}, g_cwFull = 0, g_cwLines = 0, g_cwLost = 0;
ULONGLONG g_cwSumAt = 0;
struct CwRecent { void* prop; ULONGLONG until; };
// P2 (2): props riding a standing actor (physcontact::RideStep) - 4 at once
struct RideSlot {
    void* prop = nullptr;
    void* ai = nullptr;
    int aiId = -1, shape = -1, bone = -1, frames = 0, holdFrames = 0;
    float kg = 0.0f, rest = 0.0f;
    V3 prevMid;
    ULONGLONG at = 0;
    physcontact::Ride last = physcontact::Ride::None;
};
RideSlot g_ride[4];
unsigned g_rideLines = 0, g_rides = 0, g_rideHeld = 0;
float g_rideLongestS = 0.0f;
// P2 (3): the body-push comparison by mass class (light < 6 kg, mid, heavy 30+): pushes, the prop's speed / the body's, slowed
unsigned g_bpClassN[3] = {}, g_bpClassSlowed[3] = {};
float g_bpClassRatio[3] = {};
CwRecent g_cwRecent[16] = {};   // a prop whose watch just ended waits 2 s (a zombie standing at a crate is one contact, not 100)

struct BodyPush {
    void* prop = nullptr;
    int ticks = 0;
    unsigned corrected = 0;
    float kg = 0.0f, peakN = 0.0f, maxProp = 0.0f, maxBody = 0.0f, capAtMax = 0.0f;
    ULONGLONG at = 0;
};
BodyPush g_bp[4];
unsigned g_bpLines = 0, g_bpN = 0, g_bpCorr = 0;
V3 g_prevFoot;
bool g_footOk = false, g_footSaid = false;

const char* MeshOf(void* obj, char* buf, size_t n)
{
    PropHit ph;
    std::snprintf(buf, n, "%s", PropIndexGet(obj, &ph) ? ph.mesh : "?");
    return buf;
}
float RealKg(void* obj, float bodyKg)
{
    const float k = PropIndexRealKg(obj);
    return k > 0.0f ? k : bodyKg;
}

void EndWatch(ContactSlot& c, const char* why)
{
    const physcontact::Verdict v = physcontact::Classify(c.w);
    ++g_verdicts[static_cast<int>(v)];
    if (g_cwLines < 120) {
        ++g_cwLines;
        char mesh[64];
        LOG("[CONTACT] prop %p '%s' (%.1f kg, %s) on AI %p's %s: came in at %.2f m/s along the normal (%.2f %.2f %.2f), prop velocity "
            "(%.2f %.2f %.2f) | centre gap %.0f -> min %.0f mm (its reach %.0f) over %d ticks, %d in contact, mean relative speed %.2f m/s, "
            "the actor up to %.2f m/s, the prop gained %.2f m/s along it | %s%s",
            c.prop, MeshOf(c.prop, mesh, sizeof(mesh)), c.kg, c.held ? "HELD" : c.playerMade ? "thrown / dropped by the player" : "untouched",
            c.ai, c.bone >= 0 ? HandCollisionBoneName(c.bone) : "capsule", c.w.approach, c.n.x, c.n.y, c.n.z, c.w.startVel[0], c.w.startVel[1],
            c.w.startVel[2], c.w.startGap * 1000.0f, c.w.minGap * 1000.0f, c.w.propR * 1000.0f, c.w.ticks, c.w.contactTicks,
            c.w.contactTicks ? c.w.relSum / c.w.contactTicks : 0.0f, c.w.shapeSpeedMax, c.w.pushGain, physcontact::VerdictName(v), why);
    }
    int slot = 0;
    for (int i = 1; i < 16; ++i) { if (g_cwRecent[i].until < g_cwRecent[slot].until) { slot = i; } }
    g_cwRecent[slot] = { c.prop, GetTickCount64() + 2000 };
    c = ContactSlot{};
}

// The nearest shape of a standing enemy to the point: gap from the point to the shape's SURFACE, the closest point, the shape's midpoint.
bool NearestShape(const EnemyBody& e, V3 p, int* k, float* gap, V3* closest, V3* mid)
{
    *k = -1;
    *gap = 1e9f;
    for (int j = 0; j < e.n; ++j) {
        const V3 a = ToV(e.a[j]), b = ToV(e.b[j]);
        const V3 c = physcontact::Closest(p, a, b);
        const float g = impact::Len(impact::Sub(p, c)) - e.r[j];
        if (g < *gap) { *gap = g; *k = j; *closest = c; *mid = impact::Mul(impact::Add(a, b), 0.5f); }
    }
    return *k >= 0;
}

void ProbeActor(const Track& t, V3 pos, V3 vel, const EnemyBody* bodies, int nb, float dt, bool held, bool playerMade)
{
    ContactSlot* slot = nullptr;
    for (ContactSlot& c : g_cw) { if (c.prop == t.obj) { slot = &c; break; } }
    if (slot) {
        const EnemyBody* e = nullptr;
        for (int i = 0; i < nb; ++i) { if (bodies[i].ai == slot->ai && bodies[i].id == slot->aiId) { e = &bodies[i]; break; } }
        if (!e || slot->shape >= e->n) { ++g_cwLost; EndWatch(*slot, " (the actor left the tracked set)"); return; }
        const V3 a = ToV(e->a[slot->shape]), b = ToV(e->b[slot->shape]);
        const V3 c = physcontact::Closest(pos, a, b), mid = impact::Mul(impact::Add(a, b), 0.5f);
        const float gap = impact::Len(impact::Sub(pos, c)) - e->r[slot->shape];
        const V3 vs = impact::Mul(impact::Sub(mid, slot->prevMid), 1.0f / dt);
        slot->prevMid = mid;
        if (!physcontact::Step(slot->w, gap, vel, vs)) { EndWatch(*slot, ""); }
        return;
    }
    const ULONGLONG now = GetTickCount64();
    for (const CwRecent& r : g_cwRecent) { if (r.prop == t.obj && now < r.until) { return; } }
    char mesh[64];
    if (physcontact::IsGore(MeshOf(t.obj, mesh, sizeof(mesh)))) { return; }   // test 31: gore spawns inside its zombie - not a contact
    const float reach = physcontact::PropReach(t.mass);
    for (int i = 0; i < nb; ++i) {
        const EnemyBody& e = bodies[i];
        if (!e.ai || e.n <= 0 || impact::Len(impact::Sub(pos, ToV(e.a[0]))) > 2.5f) { continue; }
        int k;
        float gap;
        V3 c, mid;
        if (!NearestShape(e, pos, &k, &gap, &c, &mid) || gap > reach + physcontact::kWatchEnterM) { continue; }
        ContactSlot* free = nullptr;
        for (ContactSlot& x : g_cw) { if (!x.prop) { free = &x; break; } }
        if (!free) { ++g_cwFull; return; }
        free->prop = t.obj;
        free->ai = e.ai;
        free->aiId = e.id;
        free->shape = k;
        free->bone = e.bone[k];
        free->held = held;
        free->playerMade = playerMade;
        free->kg = t.mass;
        const V3 d = impact::Sub(pos, c);
        const float dl = impact::Len(d);
        free->n = dl > 1e-4f ? impact::Mul(d, 1.0f / dl) : V3{ 0.0f, 1.0f, 0.0f };
        free->prevMid = mid;
        physcontact::Start(free->w, reach, gap, free->n, vel, V3{});
        return;
    }
}

void EndRide(RideSlot& r, const char* why)
{
    const float s = r.frames / 60.0f;
    if (r.holdFrames > 30) { ++g_rideHeld; }
    if (s > g_rideLongestS) { g_rideLongestS = s; }
    if (g_rideLines < 80) {
        ++g_rideLines;
        char mesh[64];
        LOG("[RIDE] prop %p '%s' (%.1f kg) off AI %p's %s after %.1f s (%d frames held by friction) - %s", r.prop, MeshOf(r.prop, mesh, sizeof(mesh)),
            r.kg, r.ai, r.bone >= 0 ? HandCollisionBoneName(r.bone) : "?", s, r.holdFrames, why);
    }
    r = RideSlot{};
}

// The prop's resting distance from a shape's surface: half its box's height when it sits on top (a bucket, a crate), else its reach.
float RestOf(void* obj, float kg)
{
    PropHit ph;
    if (PropIndexGet(obj, &ph)) {
        const float hh = 0.5f * (ph.wmx[1] - ph.wmn[1]);
        if (hh > 0.04f && hh < 0.5f) { return hh; }
    }
    return physcontact::PropReach(kg);
}

// P2 (2): a prop on top of a standing enemy's shape rides it: the weight carried, the bone's motion carried by friction, off past the
// friction angle / by a blow / by a grab. Pushes only through BodyGrabPushBody on the tracked prop (alive-checked this tick).
void RideTick(const Track& t, V3 pos, V3 vel, const EnemyBody* bodies, int nb, float dt, bool held)
{
    RideSlot* r = nullptr;
    for (RideSlot& x : g_ride) { if (x.prop == t.obj) { r = &x; break; } }
    if (r && held) { EndRide(*r, "TAKEN by the player's hand"); return; }
    if (held) { return; }
    const EnemyBody* e = nullptr;
    int k = -1;
    float gap = 1e9f;
    V3 c, mid;
    if (r) {
        for (int i = 0; i < nb; ++i) { if (bodies[i].ai == r->ai && bodies[i].id == r->aiId) { e = &bodies[i]; break; } }
        if (!e) { EndRide(*r, "the actor left the tracked set (died / out of range)"); return; }
        if (!NearestShape(*e, pos, &k, &gap, &c, &mid)) { EndRide(*r, "no shape"); return; }
    } else {
        if (impact::Len(vel) > physcontact::kKnockOffMps) { return; }
        char mesh[64];
        for (int i = 0; i < nb && !e; ++i) {
            if (!bodies[i].ai || bodies[i].n <= 0 || impact::Len(impact::Sub(pos, ToV(bodies[i].a[0]))) > 2.5f) { continue; }
            int kk;
            float gg;
            V3 cc, mm;
            if (NearestShape(bodies[i], pos, &kk, &gg, &cc, &mm) && gg < 0.6f) { e = &bodies[i]; k = kk; gap = gg; c = cc; mid = mm; }
        }
        if (!e) { return; }
        const float rest = RestOf(t.obj, t.mass);
        // only a prop that came to rest ON it from outside (its centre not deep in: gore / a spawn inside) and above it
        const V3 d0 = impact::Sub(pos, c);
        const float d0l = impact::Len(d0);
        if (gap > rest + physcontact::kRideSlackM || gap < 0.5f * rest || d0l < 1e-4f || d0.y < physcontact::kRideMinNy * d0l ||
            physcontact::IsGore(MeshOf(t.obj, mesh, sizeof(mesh)))) {
            return;   // not on TOP of it (beside / under), or sunk in
        }
        RideSlot* free = nullptr;
        for (RideSlot& x : g_ride) { if (!x.prop) { free = &x; break; } }
        if (!free) { return; }
        r = free;
        r->prop = t.obj;
        r->ai = e->ai;
        r->aiId = e->id;
        r->kg = t.mass;
        r->rest = rest;
        r->prevMid = mid;
        r->shape = k;
        r->at = GetTickCount64();
        ++g_rides;
    }
    r->bone = e->bone[k];
    V3 vs{};
    if (k == r->shape) { vs = impact::Mul(impact::Sub(mid, r->prevMid), 1.0f / dt); }   // a new shape under it: no velocity this frame
    r->shape = k;
    r->prevMid = mid;
    if (impact::Len(vs) > 8.0f) { vs = V3{}; }   // a teleport / a pose snap is not motion
    const V3 d = impact::Sub(pos, c);
    const float dl = impact::Len(d);
    const V3 n = dl > 1e-4f ? impact::Mul(d, 1.0f / dl) : V3{ 0.0f, 1.0f, 0.0f };
    const physcontact::RideOut o = physcontact::RideStep(r->rest - gap, n, vel, vs, dt);
    if (r->frames == 0 && g_rideLines < 80) {
        ++g_rideLines;
        char mesh[64];
        LOG("[RIDE] prop %p '%s' (%.1f kg) ON AI %p's %s: rest %.0f mm, gap %.0f mm, normal (%.2f %.2f %.2f), slope %.0f deg -> %s",
            t.obj, MeshOf(t.obj, mesh, sizeof(mesh)), t.mass, e->ai, HandCollisionBoneName(r->bone), r->rest * 1000.0f, gap * 1000.0f, n.x, n.y,
            n.z, std::acos(n.y > 1.0f ? 1.0f : n.y) * 57.2958f, physcontact::RideName(o.state));
    }
    ++r->frames;
    if (o.state == physcontact::Ride::None) { EndRide(*r, "no longer touching (slid / fell off)"); return; }
    if (o.state == physcontact::Ride::KnockedOff) { EndRide(*r, "KNOCKED OFF (a blow)"); return; }
    if (o.state == physcontact::Ride::Holds) { ++r->holdFrames; }
    if (o.state != r->last && r->frames > 1 && g_rideLines < 80) {
        ++g_rideLines;
        LOG("[RIDE] prop %p on AI %p's %s: %s -> %s", t.obj, e->ai, HandCollisionBoneName(r->bone), physcontact::RideName(r->last),
            physcontact::RideName(o.state));
    }
    r->last = o.state;
    const float f[3] = { t.mass * o.dv.x / dt, t.mass * o.dv.y / dt, t.mass * o.dv.z / dt };
    const float at[3] = { pos.x, pos.y, pos.z };
    BodyGrabPushBody(t.obj, t.body, at, f);
    PropGuardWrote(t.obj, propguard::kRide, o.dv.y);   // test 6 H2: a zombie carries it, not the player
}

// The player's feet this tick (the player object's world position; checked once against the head) and their velocity.
bool BodyFoot(uintptr_t player, float dt, V3* foot, V3* footVel)
{
    float p[3], anchor[3], head[3], cby = 1.0f, sby = 0.0f;
    const bool okHead = RigTrackingFrameRead(anchor, &cby, &sby, head, nullptr);
    bool ok = HandCollisionWorldPos(reinterpret_cast<void*>(player), p);
    if (ok && okHead) {
        const float h = anchor[1] - p[1];
        if (!g_footSaid) {
            g_footSaid = true;
            LOG("[BODYPUSH] the body capsule (logged once): the player object at (%.2f %.2f %.2f), the head %.2f m above it -> %s", p[0], p[1],
                p[2], h, h > 0.9f && h < 2.3f ? "its FEET (used)" : "NOT the feet - the head minus 1.65 m is used");
        }
        if (!(h > 0.9f && h < 2.3f)) { ok = false; }
    }
    if (!ok) {
        if (!okHead) { return false; }
        p[0] = anchor[0]; p[1] = anchor[1] - 1.65f; p[2] = anchor[2];
    }
    *foot = ToV(p);
    *footVel = g_footOk && dt > 0.0f ? impact::Mul(impact::Sub(*foot, g_prevFoot), 1.0f / dt) : V3{};
    footVel->y = 0.0f;   // the body pushes sideways; a jump / a fall is not a shove
    g_prevFoot = *foot;
    g_footOk = true;
    return true;
}

void EndPush(BodyPush& b)
{
    ++g_bpN;
    if (b.maxBody > 0.3f) {
        const int c = physcontact::PushClassOf(b.kg);
        ++g_bpClassN[c];
        g_bpClassRatio[c] += b.maxProp / b.maxBody;
        if (b.corrected) { ++g_bpClassSlowed[c]; }
    }
    if (g_bpLines < 80) {
        ++g_bpLines;
        char mesh[64];
        LOG("[BODYPUSH] prop %p '%s' (%.1f kg real): the body walked into it at up to %.2f m/s -> the prop up to %.2f m/s along the push, "
            "peak %.0f N, %d ticks | mass-correct cap %.2f m/s -> %s", b.prop, MeshOf(b.prop, mesh, sizeof(mesh)), b.kg, b.maxBody, b.maxProp,
            b.peakN, b.ticks, b.capAtMax, b.corrected ? "SLOWED to the cap" : "within it");
        if (b.corrected) { LOG("[BODYPUSH]   %u ticks slowed (the engine drove it faster than a walking body can)", b.corrected); }
    }
    b = BodyPush{};
}

void ProbeBody(const Track& t, V3 pos, V3 vel, V3 foot, V3 footVel, float dt, bool held, ULONGLONG ms)
{
    BodyPush* bp = nullptr;
    for (BodyPush& b : g_bp) { if (b.prop == t.obj) { bp = &b; break; } }
    const float reach = physcontact::PropReach(t.mass);
    V3 n;
    const float gap = physcontact::BodyGap(foot, pos, reach, &n);
    n.y = 0.0f;   // along the ground
    const float nl = impact::Len(n);
    if (held || HeavyPropHandActive(0) || HeavyPropHandActive(1) || gap > 0.08f || nl < 0.3f) {
        if (bp) { EndPush(*bp); }
        return;
    }
    n = impact::Mul(n, 1.0f / nl);
    const float into = impact::Dot(footVel, n);
    const float vn = impact::Dot(vel, n);
    const V3 dv = impact::Sub(vel, t.prevVel);
    const float dvn = impact::Dot(dv, n);
    if (!bp) {
        if (into < 0.2f || (dvn < 0.05f && vn < 0.1f)) { return; }
        for (BodyPush& b : g_bp) { if (!b.prop) { bp = &b; break; } }
        if (!bp) { return; }
        bp->prop = t.obj;
        bp->kg = RealKg(t.obj, t.mass);
        bp->at = ms;
    }
    ++bp->ticks;
    const float f = bp->kg * dvn / dt;
    if (f > bp->peakN) { bp->peakN = f; }
    if (into > bp->maxBody) { bp->maxBody = into; }
    const float cap = physcontact::PushCap(bp->kg, into > 0.0f ? into : 0.0f);
    // test 31 logged "cap 0.00": it was taken at the prop's top speed, when the body had already stopped. Now: at the push's top
    // body speed (what the prop is measured against)
    if (vn > bp->maxProp) { bp->maxProp = vn; }
    bp->capAtMax = physcontact::PushCap(bp->kg, bp->maxBody);
    // never faster than a walking body can drive it: take the excess away (along the push only; never add)
    if (into > 0.2f && vn > cap + 0.15f) {
        const float fc = push::Steady(push::ForceOf(t.mass * (cap - vn)), dt);   // the body's own mass: the engine moves THAT. Asked at every update: each gives its share of one physics step
        const float force[3] = { n.x * fc, 0.0f, n.z * fc };
        const float at[3] = { pos.x, pos.y, pos.z };
        if (BodyGrabPushBody(t.obj, t.body, at, force)) { ++bp->corrected; ++g_bpCorr; PropGuardWrote(t.obj, propguard::kShove); }
    }
    if (ms - bp->at > 1500) { EndPush(*bp); }
}

// ==== PX2: props SOUND when they hit, and the enemies hear what the player sets flying ====
unsigned g_knN[3] = {}, g_knSounds = 0, g_knSilent = 0, g_knRefused = 0, g_knNoises = 0, g_knLines = 0;   // against the world / an enemy / in the hand
constexpr float kOthersMps = 2.0f;   // what is not the player's sounds from here on: a level that settles is no clatter

unsigned KnockRoll()
{
    static unsigned s = static_cast<unsigned>(GetTickCount64()) | 1u;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}
// How its place in the hand moves: where the hand that holds it has taken that place since the last update. False = no hand of the last update.
bool HandWants(Track& t, const bool ok[2], const float gp[2][3], const float gr[2][9], float dt, V3* want)
{
    Knocking& k = t.kn;
    int best = -1;
    float bestD = 1e9f;
    V3 local[2];
    for (int h = 0; h < 2; ++h) {
        const bool has = ok[h] && (PhysWorldHolding(h) || HeavyPropHandActive(h) || PropStabLodgedIn(h, t.obj));
        if (!has) { k.inOk[h] = false; continue; }
        const V3 d = impact::Sub(k.pos, ToV(gp[h]));
        const float* R = gr[h];
        local[h] = { R[0] * d.x + R[3] * d.y + R[6] * d.z, R[1] * d.x + R[4] * d.y + R[7] * d.z, R[2] * d.x + R[5] * d.y + R[8] * d.z };
        if (k.inOk[h] && impact::Len(d) < bestD) { bestD = impact::Len(d); best = h; }
    }
    if (best >= 0) {
        const float* R = gr[best];
        const V3 l = k.inHand[best];
        const V3 there = { gp[best][0] + R[0] * l.x + R[1] * l.y + R[2] * l.z, gp[best][1] + R[3] * l.x + R[4] * l.y + R[5] * l.z, gp[best][2] + R[6] * l.x + R[7] * l.y + R[8] * l.z };
        *want = impact::Mul(impact::Sub(there, k.before), 1.0f / dt);
    }
    for (int h = 0; h < 2; ++h) { if (ok[h] && (PhysWorldHolding(h) || HeavyPropHandActive(h) || PropStabLodgedIn(h, t.obj))) { k.inHand[h] = local[h]; k.inOk[h] = true; } }
    return best >= 0;
}
void KnockSound(uintptr_t player, Track& t, const knock::Hit& hit, bool flesh, double now)
{
    static propsound::PickState s_last;
    Knocking& k = t.kn;
    PropHit ph;
    if (!PropIndexGet(t.obj, &ph) || (ph.kind & propidx::kWeapon) || physcontact::IsGore(ph.mesh)) { return; }
    const bool newFlight = k.st.bounces == 0 && !k.held;
    if (!knock::MaySound(k.st, now)) { return; }
    const float mps = flesh ? k.flesh : hit.mps, kg = RealKg(t.obj, t.mass);
    const V3 p = flesh ? k.fleshAt : impact::Sub(k.pos, impact::Mul(hit.n, physcontact::PropReach(t.mass)));
    const float at[3] = { p.x, p.y, p.z };
    void* const pl = reinterpret_cast<void*>(player);
    ++g_knN[flesh ? 1 : k.held ? 2 : 0];
    propsound::Pick a{}, b{};
    const char* why = "too soft to hear";
    const float vol = knock::Vol(k.st);
    const bool has = propsound::PropSoundPick(ph.mesh, flesh ? propsound::kFlesh : propsound::kWorld, mps, kg, KnockRoll(), &a, &s_last);
    const bool played = has && PropSoundAt(pl, a.name, at, a.vol * vol, a.pitch, a.minM, &why);
    const bool thump = flesh && propsound::PropFleshPick(ph.mesh, mps, kg, KnockRoll(), &b, &s_last) && PropSoundAt(pl, b.name, at, b.vol * vol, b.pitch, b.minM, nullptr);
    ++(played ? g_knSounds : has ? g_knRefused : g_knSilent);
    // the noise: only of what the player set moving; told at the flight's hardest contact (knock::Loud)
    float radius = 0.0f, fall = 0.0f;
    bool large = false;
    if (k.mine) {
        const Fly* f = k.held ? nullptr : FlyOf(t.obj, t.id);
        fall = f ? f->ref.Fall(p.y) : 0.0f;
        large = knock::IsLarge(kg, fall, mps);
        radius = propsound::PropNoiseM(ph.mesh, mps, kg);
        if (!large) { radius = std::fmin(radius, knock::kSmallMaxM); }
        if (newFlight || (k.held && now - k.loud.toldAt > knock::kHeldAgainS)) { knock::NewFlight(k.loud); }
        knock::Heard(k.loud, radius, p, large, now);
    }
    if (g_knLines < 150) {
        ++g_knLines;
        LOG("[KNOCK] '%s' %.1f kg at %.1f m/s against %s%s, knock %d of its flight -> \"%s\" vol %.2f (%s)%s%s | for the enemies: %.0f m%s", ph.mesh, kg, mps,
            flesh ? "an enemy" : "the world or a thing", k.held ? ", in the hand" : k.mine ? ", the player's" : ", not the player's", k.st.bounces, has ? a.name : "-", a.vol * vol, why,
            thump ? " + " : "", thump ? b.name : "", radius, large ? " (heavy, from a height)" : "");
    }
}
void KnockPass(uintptr_t player, const bool ok[2], const float gp[2][3], const float gr[2][9], float dt, double now)
{
    COSTP("prop knocks");
    for (int i = 0; i < g_n; ++i) {
        Track& t = g_t[i];
        Knocking& k = t.kn;
        if (t.ai || t.limb) { continue; }
        const bool gone = !t.obj;   // it broke in this update: its noise does not wait for a harder contact
        if (k.step && !gone) {
            const V3 is = t.prevVel;   // this update's: the main loop has moved on
            V3 want = is;              // no measure of the hand: nothing it does counts as a knock
            if (k.held) { HandWants(t, ok, gp, gr, dt, &want); } else { k.inOk[0] = k.inOk[1] = false; }
            const knock::Hit hit = knock::Step(k.st, k.was, is, dt, k.held, want, now);
            const bool flesh = k.flesh > 0.0f;
            if (flesh || (hit.on && (k.mine || hit.mps >= kOthersMps))) { KnockSound(player, t, hit, flesh, now); }
        }
        k.step = false;   // an update that could not read it gives nothing to judge
        k.flesh = 0.0f;
        if (knock::Due(k.loud, now) || (gone && k.loud.best > 0.0f)) {
            const float at[3] = { k.loud.at.x, k.loud.at.y, k.loud.at.z };
            const char* why = "";
            const bool made = PropNoiseAt(reinterpret_cast<void*>(player), at, k.loud.best, k.loud.large ? propsound::kLarge : propsound::kSmall, &why);
            if (made || gone || now - k.loud.bestAt > 1.0) {   // another noise was just made: asked again for a moment
                g_knNoises += made ? 1u : 0u;
                knock::Told(k.loud, now);
            }
        }
    }
    static double s_min = 0.0;
    if (s_min <= 0.0) { s_min = now; }
    if (now - s_min >= 60.0) {
        s_min = now;
        if (g_knN[0] + g_knN[1] + g_knN[2]) {
            LOG("[KNOCK] 60 s: %u against the world, %u against enemies, %u in the hand | %u sounded, %u too soft, %u not played (the gate or the banks) | %u noises for the enemies",
                g_knN[0], g_knN[1], g_knN[2], g_knSounds, g_knSilent, g_knRefused, g_knNoises);
        }
        g_knN[0] = g_knN[1] = g_knN[2] = g_knSounds = g_knSilent = g_knRefused = g_knNoises = 0;
    }
}

}  // namespace

void ImpactNoteTouch(const void* obj)
{
    if (obj) { g_touch.Note(reinterpret_cast<uintptr_t>(obj), NowS()); g_others.Forget(reinterpret_cast<uintptr_t>(obj)); }
}
void ImpactNoteMoving(const void* obj)
{
    if (obj) { g_touch.Note(reinterpret_cast<uintptr_t>(obj), NowS()); }
}
void ImpactNoteOthers(const void* obj)
{
    if (obj && !HeldByPlayer(obj)) { g_others.Note(reinterpret_cast<uintptr_t>(obj), NowS()); }
}

const char* ImpactXray(void* player, void* enemy, void* prop, const float at[3], const float vel[3], float mps)
{
    int id = -1;
    if (!prop || !enemy || !BodyGrabObjectId(prop, &id)) { return "no prop"; }
    const double now = NowS();
    const uintptr_t key = reinterpret_cast<uintptr_t>(prop);
    impact::XrayAsk a;
    a.held = HeldByPlayer(prop) || PropStabLodgedIn(0, prop) || PropStabLodgedIn(1, prop);
    a.players = g_touch.Recent(key, now, 5.0);
    a.blasted = g_others.Recent(key, now, 10.0);
    a.above = impact::FromAbove(Cfg(), ToV(vel));
    const Fly* f = FlyOf(prop, id);
    a.fallM = f ? f->ref.Fall(at[1]) : 0.0f;
    const float real = PropIndexRealKg(prop);
    float com[3], kg = 0.0f;
    int bi = -1;
    a.kg = real > 0.0f ? real : BodyGrabBodyNear(prop, at, &bi, com, &kg) == 1 ? kg : 0.0f;
    const char* why = "?";
    const impact::XrayAs as = impact::XrayOf(a, &why);
    if (as == impact::XrayAs::No) { return why; }
    XrayStrike(enemy, player, at, vel, mps, as == impact::XrayAs::Fell ? xray::kDrop : as == impact::XrayAs::Swung ? xray::kSwung : xray::kProp, &why);
    return why;
}

bool ImpactIsPlayers(const void* obj) { return obj && (HeldByPlayer(obj) || HeavyPropHoldsObject(obj) || g_touch.Recent(reinterpret_cast<uintptr_t>(obj), NowS(), 5.0)); }
void ImpactDealt(const void* obj, const void* enemy)
{
    if (obj && enemy) { g_cool.Mark(reinterpret_cast<uintptr_t>(obj), reinterpret_cast<uintptr_t>(enemy), NowS() + 1.0); }
}

void ImpactTick(uintptr_t player)
{
    COSTP("impact (all of it)");
    if (!ImpactDamage) { g_n = 0; return; }
    if (!player) { return; }
    if (!g_said) {
        g_said = true;
        LOG("[IMPACT] impact damage ON (logged once) - scale %.3f / J over %.0f J, cap %.0f, stagger %.0f / knock-down %.0f kg m/s, slam %.1f m/s",
            ImpactDamageScale, ImpactMinJ, ImpactCap, ImpactStaggerMomentum, ImpactKnockMomentum, ImpactSlamDvMps);
    }
    const double now = NowS();
    const double tick = Clock();
    const float dt = static_cast<float>(tick - g_lastTick);
    g_lastTick = tick;
    const bool fresh = dt > 0.0f && dt < 0.1f;   // a hitch / a pause: no velocity history across it
    // the centre: between the hands (the player's own position as the tracked rig has it)
    float gp[2][3], gr[2][9];
    const bool okR = RigGripWorldRead(0, gp[0], gr[0], nullptr), okL = RigGripWorldRead(1, gp[1], gr[1], nullptr);
    if (!okR && !okL) { return; }
    float centre[3];
    for (int k = 0; k < 3; ++k) { centre[k] = okR && okL ? 0.5f * (gp[0][k] + gp[1][k]) : okR ? gp[0][k] : gp[1][k]; }
    const ULONGLONG ms = GetTickCount64();
    if (ms - g_lastScan >= kScanMs && PhysBudgetMayRun(kScanImpact)) {   // PO3: waits while the update is over budget
        g_lastScan = ms;
        Scan(player, centre, now);
    }
    const impact::Config cfg = Cfg();
    EnemyBody bodies[8];
    const int nb = HandCollisionEnemyBodies(bodies, 8);   // the standing enemies' bones (last update's pose - same thread)
    V3 foot, footVel;
    const bool footOk = fresh && BodyFoot(player, dt, &foot, &footVel);
    for (ContactSlot& c : g_cw) {   // a watched prop that left the tracked set (destroyed / out of range) ends its watch
        if (!c.prop) { continue; }
        bool tracked = false;
        for (int i = 0; i < g_n && !tracked; ++i) { tracked = g_t[i].obj == c.prop; }
        if (!tracked) { ++g_cwLost; EndWatch(c, " (the prop left the tracked set)"); }
    }
    for (RideSlot& r : g_ride) {
        if (!r.prop) { continue; }
        bool tracked = false;
        for (int i = 0; i < g_n && !tracked; ++i) { tracked = g_t[i].obj == r.prop; }
        if (!tracked) { EndRide(r, "the prop left the tracked set"); }
    }
    for (int i = 0; i < g_n; ++i) {
        Track& t = g_t[i];
        float p[3], v[3];
        if (!t.obj || !BodyGrabObjectAlive(t.obj, t.id) || !BodyGrabBodyVel(t.obj, t.body, p, v)) { t.obj = nullptr; t.prevOk = false; continue; }
        const V3 pos = ToV(p), vel = ToV(v);
        const bool held = HeldByPlayer(t.obj);
        if (held) { ImpactNoteTouch(t.obj); }
        const bool playerMade = held || g_touch.Recent(reinterpret_cast<uintptr_t>(t.obj), now, cfg.lingerS);
        t.kn.step = t.prevOk && fresh;
        t.kn.flesh = 0.0f;
        if (t.prevOk && fresh) {
            CheckHit(player, t, pos, vel, dt, now, cfg, playerMade, bodies, nb);
            if (t.ai && t.live && playerMade) { CheckSlam(player, t, pos, vel, dt, now, cfg); }
            if (!t.ai) {
                ProbeActor(t, pos, vel, bodies, nb, dt, held, playerMade);              // P2 (1) / (2): the measurement
                RideTick(t, pos, vel, bodies, nb, dt, held);                            // P2 (2): riding a standing actor
                if (footOk) { ProbeBody(t, pos, vel, foot, footVel, dt, held, ms); }    // P2 (3)
                // Round D: a flying prop about to hit a frozen drum / tank wakes it; a sudden gain of speed is the blast finder's input
                HeavyPropProjectile(t.obj, p, v, t.mass, dt, playerMade);
                if (!held) {
                    const float dv[3] = { vel.x - t.prevVel.x, vel.y - t.prevVel.y + 9.81f * dt, vel.z - t.prevVel.z };
                    HeavyPropNoteKicked(p, dv, t.mass);
                }
            }
        }
        if (!t.ai && !t.limb && playerMade) { FlyStep(t.obj, t.id, pos.y, vel.y, held, dt, now); }   // XP2, after the hits were judged
        if (!t.ai && !t.limb) {   // PX2
            t.kn.held = held || PropStabLodgedIn(0, t.obj) || PropStabLodgedIn(1, t.obj);
            t.kn.mine = t.kn.held || (playerMade && !g_others.Recent(reinterpret_cast<uintptr_t>(t.obj), now, 10.0));
            t.kn.was = t.prevVel;
            t.kn.before = t.prevPos;
            t.kn.pos = pos;
        }
        t.prevPos = pos;
        t.prevVel = vel;
        t.prevOk = true;
    }
    const bool okH[2] = { okR, okL };
    KnockPass(player, okH, gp, gr, dt, tick);
    if (ms - g_cwSumAt >= 30000) {
        unsigned tot = 0;
        for (unsigned x : g_verdicts) { tot += x; }
        if (g_cwSumAt && (tot || g_bpN)) {
            LOG("[CONTACT] summary (session): %u actor contacts - %u passed through, %u rode, %u pushed by the actor, %u collided (%u watches "
                "full, %u ended early) | %u body pushes, %u ticks slowed to the mass-correct cap", tot, g_verdicts[1], g_verdicts[2],
                g_verdicts[3], g_verdicts[4], g_cwFull, g_cwLost, g_bpN, g_bpCorr);
        }
        if (g_cwSumAt && g_rides) {
            LOG("[RIDE] summary (session): %u props came to rest on a standing actor, %u held on by friction 0.5 s+, the longest ride %.1f s",
                g_rides, g_rideHeld, g_rideLongestS);
        }
        if (g_cwSumAt && (g_bpClassN[0] || g_bpClassN[1] || g_bpClassN[2])) {
            // Jay: "a 3.5 kg chair flies, a 60 kg crate barely moves" - the prop's top speed over the body's, by class
            LOG("[BODYPUSH] compare (session): light < 6 kg %u pushes, the prop at %.2f x the body's speed (%u slowed) | mid 6-30 kg %u, %.2f x "
                "(%u slowed) | heavy 30+ kg %u, %.2f x (%u slowed) - the light ones should go fastest", g_bpClassN[0],
                g_bpClassN[0] ? g_bpClassRatio[0] / g_bpClassN[0] : 0.0f, g_bpClassSlowed[0], g_bpClassN[1],
                g_bpClassN[1] ? g_bpClassRatio[1] / g_bpClassN[1] : 0.0f, g_bpClassSlowed[1], g_bpClassN[2],
                g_bpClassN[2] ? g_bpClassRatio[2] / g_bpClassN[2] : 0.0f, g_bpClassSlowed[2]);
        }
        g_cwSumAt = ms;
    }
}

}  // namespace dlvr
