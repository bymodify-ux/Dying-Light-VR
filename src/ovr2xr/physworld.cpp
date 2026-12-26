// physworld.cpp - the HIGGS-style physical layer (physworld.h). Test vest-25.
#include "propindex.h"   // PropIndexNear - the shared prop map
#include "propguard.h"   // F1: PropAnchored, PropGuardWrote
#include "propguard_logic.h"
#include "propindex_logic.h"
#include "physworld.h"
#include "cart.h"
#include "costp.h"   // PERF-P
#include "impale.h"
#include "physworld_logic.h"   // the remembered contact plane (test 28d chatter)
#include "physhold.h"          // G1: safe hands
#include "playerbody.h"        // H1: the player is solid
#include "propopen.h"          // N2: PropHasFit
#include "solids_logic.h"
#include "physjoint.h"         // J0: real engine joints (the spike) and the body spin read
#include "physskel.h"          // J3: the skeleton census
#include "partcap_logic.h"     // K5
#include "physbody.h"          // B1: the [BODYMAP] probe (physics_bodymap, default off)
#include "physattach.h"        // B2 + S1: the attach record and the tip
#include "physbudget_logic.h"  // PO3: one budget for the update
#include "physguard_logic.h"   // PF3: dead pointers refused, by site

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bodygrab.h"    // BodyGrabObjectsNear / RagdollHitboxes / BodyNear / PushBody / IsAi / HeldObject / HandActive
#include "boneblend.h"   // RigGripWorldRead, RigDrawnHolderRead, HeldItemElementWorld
#include "climbing.h"    // ClimbOwnsArms - the climb pins the hands itself
#include "controllers.h" // PulseController
#include "fistswap.h"    // FistSwapHandVelocity, FistSwapLiveObject
#include "impact.h"      // ImpactNoteTouch - what the hands shove / hold / throw counts as the player's (Round A)
#include "handcoll.h"    // HandCollisionArmTip - the empty hand's real fingertip
#include "heavyprop_logic.h"   // ToolMassKg, StrikeImpulse - Round D
#include "heavyprop.h"   // HeavyPropLightMaxKg - heavier props are held by the point (Round C)
#include "lidhand.h"     // LidHandCarrying
#include "pushgrab.h"    // PushGrabHandActive
#include "physdmg.h"     // PhysicalArmKg
#include "weaponbody.h"  // WEAPONS S1: WeaponBodyStep - the held weapon is solid
#include "stabstick.h"   // StabStickLodged / StabStickHolds
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

// The settings (PhysWorld, PhysDropDistM, PhysHapticScale, PhysPushBodies, PhysPushScale, PhysGrabProps, PhysGrabReachM) live in physsettings.inc since the DLX split: the layer owns them, plugin.cpp mirrors them.

namespace {

// HIGGS's numbers (higgs_vr.ini, reviewed): collision haptics base 0.1 + 0.05 x speed + 0.01 x mass^0.6, 50 ms; the hand box half
// extents 5 x 1.5 x 9 cm (our empty hand = a 5 cm capsule wrist -> fingertip); MaxHandDistance 0.4 m (ours physics_drop_dist_m).
constexpr float kSkinM = 0.012f;          // the corrected surface clearance
constexpr float kEmptyR = 0.05f, kWeaponR = 0.035f;
constexpr float kMaxCorrM = 0.60f;        // past this an empty hand passes through (no pin)
constexpr int   kDropFrames = 4;          // frames past the drop distance before a weapon is torn away (one bad ray never drops)
constexpr unsigned kPlaneHoldMs = 150;    // a remembered contact plane no ray has seen for this long is let go (physworld_logic.h)
constexpr ULONGLONG kChatterMs = 100;     // a block this soon after a release counts as chatter in the summary

using RayFn = unsigned char(__fastcall*)(void*, unsigned char, void*, const float*, float*, unsigned short, void*, unsigned, unsigned, int);
RayFn g_ray = nullptr;
int g_rayState = 0;   // 0 not tried, 1 ready, -1 missing

struct Hit { bool hit = false; float p[3] = {}, n[3] = {}; void* owner = nullptr; };

float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float Len(const float a[3]) { return std::sqrt(Dot(a, a)); }
bool Fin(const float a[3]) { return std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]); }
void Sub(const float a[3], const float b[3], float o[3]) { o[0] = a[0] - b[0]; o[1] = a[1] - b[1]; o[2] = a[2] - b[2]; }

bool RayReady()
{
    if (g_rayState) { return g_rayState > 0; }
    HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    g_ray = en ? reinterpret_cast<RayFn>(GetProcAddress(en, "?Raytrace@IGSObject@@QEAAEEPEAUSCollision@@AEBVvec3@@AEAV3@GPEAVIControlObject@@IIH@Z"))
               : nullptr;
    g_rayState = g_ray ? 1 : -1;
    LOG("[PHYS] %s - the engine's ray (IGSObject::Raytrace, the climbing ray's arguments: mask 0x37, the player ignored)",
        g_ray ? "READY" : "*** REFUSED: Raytrace export missing - the physical layer is off ***");
    return g_ray != nullptr;
}

// One engine ray from -> to (<= 0.5 m pieces), ignoring the player. The first hit: point, normal (turned toward `from`), owner (null =
// static world geometry - SCollision +0x18 - 24, the climbing reading).
bool Cast(uintptr_t player, const float from[3], const float to[3], Hit& h)
{
    h = Hit{};
    if (!Fin(from) || !Fin(to)) { return false; }
    float d[3];
    Sub(to, from, d);
    const float len = Len(d);
    if (!(len > 1e-4f) || len > 3.0f) { return false; }
    const int steps = static_cast<int>(std::ceil(len / 0.5f));
    for (int s = 0; s < steps; ++s) {
        const float a = static_cast<float>(s) / steps, b = static_cast<float>(s + 1) / steps;
        const float st[3] = { from[0] + d[0] * a, from[1] + d[1] * a, from[2] + d[2] * a };
        float en[3] = { from[0] + d[0] * b, from[1] + d[1] * b, from[2] + d[2] * b };
        alignas(16) unsigned char coll[128] = {};
        *reinterpret_cast<int*>(coll + 32) = -1;
        unsigned char r = 0;
        __try { r = g_ray(reinterpret_cast<void*>(player + 40), 0x37, coll, st, en, 0, reinterpret_cast<void*>(player + 24), 8u, 0u, 0); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        if (!r) { continue; }
        uintptr_t c = 0;
        std::memcpy(&c, coll + 0x18, sizeof(c));
        std::memcpy(h.n, coll, sizeof(h.n));
        h.p[0] = en[0]; h.p[1] = en[1]; h.p[2] = en[2];
        h.owner = c > 24 ? reinterpret_cast<void*>(c - 24) : nullptr;
        const float nl = Len(h.n);
        if (!Fin(h.p) || !(nl > 0.5f) || nl > 1.5f) { continue; }
        for (float& x : h.n) { x /= nl; }
        float back[3];
        Sub(from, h.p, back);
        if (Dot(h.n, back) < 0.0f) { for (float& x : h.n) { x = -x; } }
        h.hit = true;
        {   // [PROBE: SURFACE] the hit's SCollision bytes past the normal / owner - the surface id (0..18) and flags live here somewhere;
            // test 28 compares them across known materials (a wall, a car, a crate, an enemy). The first 60 hits on distinct owners.
            static void* s_seen[60];
            static int s_n = 0;
            bool fresh = s_n < 60;
            for (int k = 0; k < s_n && fresh; ++k) { fresh = s_seen[k] != h.owner; }
            if (fresh) {
                s_seen[s_n++] = h.owner;
                PropHit ph;
                const bool known = h.owner && PropIndexGet(h.owner, &ph);
                char hex[3 * 104 + 1];
                for (int k = 0; k < 104; ++k) { std::snprintf(hex + 3 * k, 4, "%02X ", coll[24 + k]); }
                LOG("[SURFACE] ray hit %s %p '%s' (%s): SCollision+24.. %s", h.owner ? "object" : "LEVEL", h.owner, known ? ph.mesh : "",
                    known ? ph.cls : "-", hex);
            }
        }
        return true;
    }
    return false;
}

struct HandPhys {
    float corr[3] = {};           // the current pin offset (drawn = real + corr)
    float pubWas[3] = {};         // P1: pub as this update found it
    float pub[3] = {};            // the offset the last published pin carried (the drawn pose read now includes it)
    bool  safeOk = false;         // a corrected (outside) holder / tip from the last update
    float safeA[3] = {}, safeB[3] = {};
    bool  contact = false;
    ULONGLONG lastBuzz = 0, contactAt = 0;
    int   over = 0;               // frames past the drop distance
    float prevB[3] = {};
    ULONGLONG prevMs = 0;
    bool  prevOk = false;
    void* lastOwnerLogged = nullptr;
    physworld::Plane plane;       // the surface the tool is held off (kept between frames: hysteresis, continuous skin)
    void* planeOwner = nullptr;   // whose surface it is: null = the level (memory), an object = it may move (no memory, probe only)
};
HandPhys g_h[2];
volatile LONG g_dropReq[2] = { 0, 0 };
SRWLOCK g_pinLock = SRWLOCK_INIT;
bool g_pinOn[2] = {};
float g_pinPos[2][3] = {}, g_pinRot[2][9] = {};
bool g_pinTurns[2] = {};   // WEAPONS W1 / S1: this pin holds the position only (kPinShaft) - the hand keeps turning with the wrist
ULONGLONG g_pinMs[2] = {};

// session counters for the summary line
unsigned g_blocks = 0, g_drops = 0, g_pushes = 0, g_pushLines = 0, g_blockLines = 0, g_chatter = 0, g_probeKeeps = 0;
unsigned g_sumBlocks = 0, g_sumChatter = 0;   // the totals at the last summary - the summary now gives the window AND the session
ULONGLONG g_freeAt[2] = {};   // the last release per hand (outside HandPhys: Reset wipes that)
float g_maxDepth = 0.0f;
ULONGLONG g_sumAt = 0;

struct PushCool { void* obj; int body; ULONGLONG until; };
PushCool g_cool[16] = {};
bool Cooling(void* o, int b, ULONGLONG now)
{
    for (const PushCool& c : g_cool) { if (c.obj == o && c.body == b && now < c.until) { return true; } }
    return false;
}
void Cool(void* o, int b, ULONGLONG until)
{
    int slot = 0;
    for (int i = 0; i < 16; ++i) { if (g_cool[i].until < g_cool[slot].until) { slot = i; } }
    g_cool[slot] = PushCool{ o, b, until };
}

void Buzz(int h, float amp, int ms)
{
    amp *= PhysHapticScale;
    if (amp <= 0.0f) { return; }
    PulseController(h ? kLeftHand : kRightHand, amp > 1.0f ? 1.0f : amp, ms);
}

void Publish(int h, const float gp[3], const float gc[9], const float corr[3], bool turns = false)
{
    AcquireSRWLockExclusive(&g_pinLock);
    g_pinTurns[h] = turns;
    g_pinOn[h] = true;
    g_pinMs[h] = GetTickCount64();
    for (int k = 0; k < 3; ++k) { g_pinPos[h][k] = gp[k] + corr[k]; }
    for (int k = 0; k < 9; ++k) { g_pinRot[h][k] = gc[k]; }
    ReleaseSRWLockExclusive(&g_pinLock);
    for (int k = 0; k < 3; ++k) { g_h[h].pub[k] = corr[k]; }
}
void Unpin(int h)
{
    AcquireSRWLockExclusive(&g_pinLock);
    g_pinOn[h] = false;
    ReleaseSRWLockExclusive(&g_pinLock);
    for (float& x : g_h[h].pub) { x = 0.0f; }
}
void Reset(int h)
{
    Unpin(h);
    HandPhys& s = g_h[h];
    const bool was = s.contact;
    s = HandPhys{};
    (void)was;
}

// Closest points between segments p1-q1 and p2-q2 (Ericson 5.1.9): s, t in [0,1].
float SegSeg(const float p1[3], const float q1[3], const float p2[3], const float q2[3], float* sOut, float* tOut)
{
    float d1[3], d2[3], r[3];
    Sub(q1, p1, d1); Sub(q2, p2, d2); Sub(p1, p2, r);
    const float a = Dot(d1, d1), e = Dot(d2, d2), f = Dot(d2, r);
    float s = 0.0f, t = 0.0f;
    if (a <= 1e-8f && e <= 1e-8f) { s = t = 0.0f; }
    else if (a <= 1e-8f) { s = 0.0f; t = std::fmin(std::fmax(f / e, 0.0f), 1.0f); }
    else {
        const float c = Dot(d1, r);
        if (e <= 1e-8f) { t = 0.0f; s = std::fmin(std::fmax(-c / a, 0.0f), 1.0f); }
        else {
            const float b = Dot(d1, d2), den = a * e - b * b;
            s = den > 1e-8f ? std::fmin(std::fmax((b * f - c * e) / den, 0.0f), 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) { t = 0.0f; s = std::fmin(std::fmax(-c / a, 0.0f), 1.0f); }
            else if (t > 1.0f) { t = 1.0f; s = std::fmin(std::fmax((b - c) / a, 0.0f), 1.0f); }
        }
    }
    *sOut = s; *tOut = t;
    float c1[3], c2[3], dd[3];
    for (int k = 0; k < 3; ++k) { c1[k] = p1[k] + d1[k] * s; c2[k] = p2[k] + d2[k] * t; }
    Sub(c1, c2, dd);
    return Len(dd);
}

// rotate v by quaternion (x y z w)
void QRot(const float q[4], const float v[3], float o[3])
{
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float tx = 2.0f * (y * v[2] - z * v[1]), ty = 2.0f * (z * v[0] - x * v[2]), tz = 2.0f * (x * v[1] - y * v[0]);
    o[0] = v[0] + w * tx + (y * tz - z * ty);
    o[1] = v[1] + w * ty + (z * tx - x * tz);
    o[2] = v[2] + w * tz + (x * ty - y * tx);
}

constexpr float kSolverStepS = 0.02f;   // the physics steps at 50 Hz (physhold_logic.h): a force given once lasts one step, not one of our updates
bool HeldProp(void* o);   // below: a prop either hand holds (not shoved by its own holder)
// WEAPONS S1: what stops a held weapon (weaponbody.cpp sweeps its shape with this). The level, fixed and frozen objects, loose ones heavier
// than weapon + arm. Not: enemies and bodies (their own shapes do), what a hand holds, what is light enough to be knocked away, and the
// heavy props heavyprop.cpp's own contact already holds the hand out of.
struct WeaponRays {
    uintptr_t player; int h; float kg;
    struct { void* o; bool solid; } seen[12];
    int n;
};
bool StopsWeapon(WeaponRays& w, void* o, const float p[3])
{
    if (!o) { return true; }
    for (int i = 0; i < w.n; ++i) { if (w.seen[i].o == o) { return w.seen[i].solid; } }
    bool solid = false;
    if (reinterpret_cast<uintptr_t>(o) != w.player && !BodyGrabIsAi(o) && !HeldProp(o) && !HoldSpared(o) && !HeavyPropHoldsObject(o) && !StabStickHolds(o) &&
        !FistSwapLiveObject(reinterpret_cast<uintptr_t>(o)) && !PropStabLodgedIn(w.h, o) &&
        !HeavyPropOwnsTouch(o)) {   // PHYSICS N2: asleep, the game's shape of it is mostly solid; its drawn shape holds the weapon out (heavyprop.cpp)
        int bi = -1;
        float c[3], m = 0.0f;
        solid = BodyGrabBodyNear(o, p, &bi, c, &m) != 1 || m > 400.0f ||
                (m > w.kg + PhysicalArmKg && !(HeavyProps && WeaponBodies && m > HeavyPropLightMaxKg()));
    }
    if (w.n < 12) { w.seen[w.n].o = o; w.seen[w.n++].solid = solid; }
    return solid;
}
bool WeaponCast(void* ctx, const float from[3], const float to[3], float p[3], float n[3], void** owner)
{
    WeaponRays& w = *static_cast<WeaponRays*>(ctx);
    float a[3] = { from[0], from[1], from[2] };
    for (int i = 0; i < 4; ++i) {
        Hit hit;
        if (!Cast(w.player, a, to, hit)) { return false; }
        if (StopsWeapon(w, hit.owner, hit.p)) {
            for (int k = 0; k < 3; ++k) { p[k] = hit.p[k]; n[k] = hit.n[k]; }
            *owner = hit.owner;
            return true;
        }
        float d[3], left[3];   // through what does not stop it, on from just behind
        Sub(to, from, d);
        const float l = Len(d);
        Sub(to, hit.p, left);
        if (!(l > 1e-4f) || Len(left) < 0.025f) { return false; }
        for (int k = 0; k < 3; ++k) { a[k] = hit.p[k] + d[k] / l * 0.02f; }
    }
    return false;
}
partcap::Ledger g_given;
// The tool (drawn wrist -> tip, radius toolR, its point velocities va / vb) shoves the movable bodies it is in. Returns pushes made.
int PushBodies(uintptr_t player, int h, const float a[3], const float b[3], float toolR, const float va[3], const float vb[3], float dt,
               ULONGLONG now, float* hapticOut, int toolType)
{
    const float vmax = std::fmax(Len(va), Len(vb));
    if (vmax < 0.4f || !(dt > 0.0f)) { return 0; }
    if (toolType < 0 && !HandMayStrike(h)) { return 0; }   // G1: this hand closes to grip (test 41: it shoved with 115 N and gripped 38 ms later)
    const float mid[3] = { (a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f, (a[2] + b[2]) * 0.5f };
    float ab[3];
    Sub(b, a, ab);
    uintptr_t objs[24];
    const int n = PhysObjectsNear(mid, 0.5f * Len(ab) + 1.0f, objs, 24);
    bool relict = false;
    void* heldBody[2] = { BodyGrabHeldObject(0, &relict), BodyGrabHeldObject(1, &relict) };
    int made = 0;
    for (int i = 0; i < n; ++i) {
        void* o = reinterpret_cast<void*>(objs[i]);
        if (!o || objs[i] == player || o == heldBody[0] || o == heldBody[1] || StabStickHolds(o) || FistSwapLiveObject(objs[i]) || HeldProp(o) || HoldSpared(o)) { continue; }
        // the contact: a ragdoll's own hitboxes when it has them, else (a limb / a prop) its nearest body as a 0.2 m ball
        int bodyIdx = -1;
        float cp[3] = {}, dir[3] = {}, tAlong = 0.0f, mass = 0.0f, pen = -1.0f;
        float partC[3] = {}, partV[3] = {}, share = 1.0f;
        BodyGrabHitbox hb[24];
        const int nh = BodyGrabRagdollHitboxes(o, hb, 24);
        if (nh > 0) {
            for (int k = 0; k < nh; ++k) {
                float sa[3], sb[3], r;
                const BodyGrabHitbox& x = hb[k];
                if (x.shape == 2) {   // capsule: r + cylinder length along local Z
                    const float halfZ[3] = { 0.0f, 0.0f, x.prm[1] * 0.5f };
                    float off[3];
                    QRot(x.q, halfZ, off);
                    for (int j = 0; j < 3; ++j) { sa[j] = x.c[j] - off[j]; sb[j] = x.c[j] + off[j]; }
                    r = x.prm[0];
                } else {
                    for (int j = 0; j < 3; ++j) { sa[j] = sb[j] = x.c[j]; }
                    r = x.shape == 1 ? x.prm[0] : 0.5f * std::fmin(x.prm[0], std::fmin(x.prm[1], x.prm[2])) + 0.02f;
                }
                float s = 0.0f, t = 0.0f;
                const float d = SegSeg(a, b, sa, sb, &s, &t);
                const float p = r + toolR - d;
                if (p > pen) {
                    pen = p;
                    bodyIdx = x.body;
                    tAlong = s;
                    float tp[3], sp[3];
                    for (int j = 0; j < 3; ++j) { tp[j] = a[j] + ab[j] * s; sp[j] = sa[j] + (sb[j] - sa[j]) * t; }
                    Sub(sp, tp, dir);
                    const float dl = Len(dir);
                    if (dl > 1e-4f) { for (float& v : dir) { v /= dl; } } else { dir[0] = dir[1] = dir[2] = 0.0f; }
                    for (int j = 0; j < 3; ++j) { cp[j] = tp[j]; }
                }
            }
            if (pen <= 0.0f) { continue; }
            float bp[3];
            int bi2 = -1;
            if (!BodyGrabBodyVel(o, bodyIdx, partC, partV) || BodyGrabBodyNear(o, partC, &bi2, bp, &mass) != 1 || !(mass > 0.0f)) { continue; }   // its own weight, not the next part's
        } else {
            if (BodyGrabIsAi(o)) { continue; }   // a standing enemy: hand collision / the game's melee own it
            float bp[3];
            if (BodyGrabBodyNear(o, mid, &bodyIdx, bp, &mass) != 1) { continue; }
            if (mass > 400.0f) { continue; }   // a car / a heavy fixture is not shoved by hand
            pbody::Solid so[pbody::kSolidsMax];
            const int ns = PropHasFit(o) ? SolidsOf(o, pbody::Pose{}, so, pbody::kSolidsMax) : 0;
            if (ns > 0) {   // N2: by what it meets of it: a hand or a gun that goes into a bucket shoves nothing until it is at a wall
                const pbody::Cap tool = { { a[0], a[1], a[2] }, { b[0], b[1], b[2] }, toolR };
                solids::Memory none;
                const solids::Hit c = solids::Meet(none, o, so, ns, &tool, nullptr, 1);
                if (!c.on) { continue; }
                pen = c.pen;
                cp[0] = c.at.x; cp[1] = c.at.y; cp[2] = c.at.z;
                dir[0] = -c.n.x; dir[1] = -c.n.y; dir[2] = -c.n.z;
                float ap[3];
                Sub(cp, a, ap);
                const float l2 = Dot(ab, ab);
                tAlong = l2 > 1e-6f ? std::fmax(0.0f, std::fmin(1.0f, Dot(ap, ab) / l2)) : 0.0f;
            } else {
                float s = 0.0f, t = 0.0f;
                const float d = SegSeg(a, b, bp, bp, &s, &t);
                pen = 0.2f + toolR - d;
                if (pen <= 0.0f) { continue; }
                tAlong = s;
                for (int j = 0; j < 3; ++j) { cp[j] = a[j] + ab[j] * s; }
                Sub(bp, cp, dir);
                const float dl = Len(dir);
                if (dl > 1e-4f) { for (float& v : dir) { v /= dl; } } else { continue; }
            }
        }
        if (Cooling(o, bodyIdx, now)) { continue; }
        float tv[3];
        for (int j = 0; j < 3; ++j) { tv[j] = va[j] + (vb[j] - va[j]) * tAlong; }
        const float along = Dot(tv, dir);
        if (along < 0.3f) { continue; }   // moving away from / along it
        float f[3];
        if (nh > 0) {   // a ragdoll part (a corpse, a fallen enemy): two masses meeting (H1; before, the part got the tool's whole speed - up to 12.5 kN)
            const float mt = heavy::ToolMassKg(toolType), J = heavy::StrikeImpulse(mt, mass, along) * PhysPushScale, mu = mt * mass / (mt + mass);
            for (int j = 0; j < 3; ++j) { f[j] = (dir[j] * J + (tv[j] - dir[j] * along) * 0.3f * mu * PhysPushScale) / kSolverStepS; }
            const float dv[3] = { f[0] * kSolverStepS / mass, f[1] * kSolverStepS / mass, f[2] * kSolverStepS / mass };
            share = RagdollShoveShare(o, bodyIdx, partV, dv);
            if (share < 0.02f) { continue; }   // as fast as a shove of ours may make it
            for (float& x : f) { x *= share; }
        } else if (HeavyProps && WeaponBodies && mass > HeavyPropLightMaxKg()) {
            continue;   // a heavy prop: heavyprop.cpp's contact with its real shape owns it (blow, press, the hand held out)
        } else {
            // Round D: a prop takes the momentum the blow can give it - the tool's mass against its own (a knife barely moves a drum, the
            // rebar-concrete rocks it, a can flies off a hand)
            const float mt = toolType >= 0 ? WeaponBodyKg(h, heavy::ToolMassKg(toolType)) : heavy::ToolMassKg(toolType);   // WEAPONS S1: its real weight
            const float J = heavy::StrikeImpulse(mt, mass, along) * PhysPushScale;
            const float mu = mt * mass / (mt + mass);
            for (int j = 0; j < 3; ++j) { f[j] = (dir[j] * J + (tv[j] - dir[j] * along) * 0.3f * mu * PhysPushScale) / kSolverStepS; }   // a force acts for one physics step, whatever the headset's rate
        }
        if (nh <= 0 && PropAnchored(o)) { continue; }   // F1: part of the level
        const bool ok = BodyGrabPushBody(o, bodyIdx, cp, f);
        if (ok) { ImpactNoteTouch(o); if (nh <= 0) { PropGuardWrote(o, propguard::kShove); } }
        Cool(o, bodyIdx, now + 90);
        ++made;
        ++g_pushes;
        const float amp = 0.1f + 0.05f * along + 0.01f * std::pow(mass, 0.6f);
        if (amp > *hapticOut) { *hapticOut = amp; }
        if (g_pushLines < 60) {
            ++g_pushLines;
            LOG("[PHYS] %s %s SHOVED %s %p body %d (%.1f kg, %.0f mm in) at %.2f m/s - force %.0f N%s %s", h ? "LEFT" : "RIGHT",
                toolR == kEmptyR ? "hand" : "weapon", nh > 0 ? "ragdoll" : "physics body", o, bodyIdx, mass, pen * 1000.0f, along,
                Len(f), share < 0.999f ? " (cut: 15 m/s)" : "", ok ? "applied" : "*** REFUSED ***");
        }
    }
    return made;
}

// ---- the prop grab (HIGGS's physical grab, on the engine's AddForceAtPos) ----
// HIGGS's grab constraint (reviewed): linear motor max force 2300 N; we hold the prop's centre at the hand + the offset it was grabbed
// at (turning with the grip). Test 31 (the carton spasmed, then flew): the 6 Hz spring rang on the engine's frame of delay - now the
// velocity servo physworld::HoldStep (the target point's velocity + a pull of the error, part of the gap per frame, the engine's own
// body velocity; a ringing guard). Two hands on one prop each do half. Past 0.6 m from where it should be (snagged on the world) it
// is let go. Throw: past 2 m/s the hand's velocity x1.2 (ThrowVelocity*).
struct PropHold {
    void* obj = nullptr;
    int   body = -1;
    float mass = 0.0f;
    float offLocal[3] = {};       // the centre in the grip's frame at the grab
    float prevCom[3] = {};
    ULONGLONG prevMs = 0, at = 0, reportAt = 0;
    bool  prevOk = false;
    physworld::HoldState hs;
    float prevTgt[3] = {};
    bool  prevTgtOk = false;
    float peakSpeed = 0.0f;
    float peakSpin = -1.0f;       // rad/s from IPhBody::GetAngularVel (J0's read; -1 = never read)
};
PropHold g_prop[2];
bool HeldProp(void* o) { return o && (g_prop[0].obj == o || g_prop[1].obj == o); }
void* volatile g_cand[2] = { nullptr, nullptr };   // game -> pad: a prop within reach of this empty hand
volatile LONG64 g_candMs[2] = { 0, 0 };
volatile LONG g_claim[2] = { 0, 0 };               // pad -> game: 1 = the squeeze claims the candidate / holds; 0 = open
void* volatile g_claimObj[2] = { nullptr, nullptr };
ULONGLONG g_candScan[2] = { 0, 0 };
unsigned g_propLines = 0;

void PropEnd(uintptr_t player, int h, const char* why, bool thrown, const float hv[3], float dt)
{
    PropHold& p = g_prop[h];
    if (!p.obj) { return; }
    (void)player;
    float vb[3] = { 0.0f, 0.0f, 0.0f }, com[3] = {};
    float m = 0.0f;
    int bi = -1;
    const bool alive = BodyGrabBodyNear(p.obj, p.prevCom, &bi, com, &m) == 1;
    if (alive && p.prevOk && dt > 0.004f) { for (int k = 0; k < 3; ++k) { vb[k] = (com[k] - p.prevCom[k]) / dt; } }
    float out[3] = { 0.0f, 0.0f, 0.0f };
    if (alive && thrown && hv) {
        for (int k = 0; k < 3; ++k) { out[k] = hv[k] * 1.2f; }
        // P1 (PROPS' request): no faster than a person throws this mass (propcat::ThrowSpeedCap - a 17 kg propane tank 3.8 m/s)
        const bool both = g_prop[0].obj && g_prop[0].obj == g_prop[1].obj;
        const float cap = PropThrowSpeedCap(p.mass, both), sp = Len(out);
        if (cap > 0.0f && sp > cap) {
            for (float& x : out) { x *= cap / sp; }
            if (g_propLines < 60) {
                ++g_propLines;
                LOG("[PHYS] %s hand's throw of prop %p (%.1f kg) CAPPED %.1f -> %.1f m/s (%s)", h ? "LEFT" : "RIGHT", p.obj, p.mass, sp, cap,
                    both ? "two hands" : "one hand");
            }
        }
        const float f[3] = { p.mass * (out[0] - vb[0]) / kSolverStepS, p.mass * (out[1] - vb[1]) / kSolverStepS, p.mass * (out[2] - vb[2]) / kSolverStepS };   // at 11 ms it left 1.8 times too fast, over its own cap
        BodyGrabPushBody(p.obj, p.body, com, f);
    }
    PropGuardWrote(p.obj, propguard::kLightHold);
    ImpactNoteTouch(p.obj);   // a dropped / thrown prop's impacts are the player's for the linger
    LOG("[PHYS] %s hand let go of prop %p (%.1f kg) after %.1f s - %s%s | the hold: peak error %.0f mm, peak speed against the hand %.2f m/s, "
        "prop up to %.2f m/s, spin up to %.2f rad/s, gain %.2f (%u ringing back-offs)", h ? "LEFT" : "RIGHT", p.obj, p.mass,
        (GetTickCount64() - p.at) / 1000.0f, why, thrown ? " (THROWN)" : "", p.hs.peakErr * 1000.0f, p.hs.peakRel, p.peakSpeed, p.peakSpin,
        p.hs.gain, p.hs.backoffs);
    HoldNote(h, nullptr, -1, -1);
    p = PropHold{};
}

void PropTick(uintptr_t player, int h, bool empty, ULONGLONG now)
{
    PropHold& p = g_prop[h];
    const LONG claim = InterlockedCompareExchange(&g_claim[h], 0, 0);
    float gp[3], gc[9];
    const bool gripOk = RigGripWorldRead(h, gp, gc, nullptr);
    float hv[3] = { 0.0f, 0.0f, 0.0f };
    const bool hvOk = FistSwapHandVelocity(h, hv);
    const float dt = p.prevOk ? (now - p.prevMs) / 1000.0f : 0.0f;
    if (p.obj) {
        if (!claim) { const float hs = Len(hv); PropEnd(player, h, "the grip opened", hvOk && hs > 2.0f, hv, dt); return; }
        if (!empty || !gripOk || StabStickHolds(p.obj)) { PropEnd(player, h, "the hand is busy", false, nullptr, dt); return; }
        float com[3], m = 0.0f;
        int bi = -1;
        if (BodyGrabBodyNear(p.obj, p.prevCom, &bi, com, &m) != 1) { PropEnd(player, h, "its physics is gone", false, nullptr, dt); return; }
        float off[3];
        for (int r = 0; r < 3; ++r) { off[r] = gc[r * 3] * p.offLocal[0] + gc[r * 3 + 1] * p.offLocal[1] + gc[r * 3 + 2] * p.offLocal[2]; }
        const float tgt[3] = { gp[0] + off[0], gp[1] + off[1], gp[2] + off[2] };
        float x[3];
        Sub(tgt, com, x);
        if (Len(x) > 0.6f) { PropEnd(player, h, "snagged - 0.6 m from the hand", false, nullptr, dt); return; }
        const float fdt = dt > 0.004f && dt < 0.1f ? dt : 1.0f / 60.0f;
        // the body's velocity: the engine's own (no frame of lag); else the COM's difference
        float vb[3] = { 0.0f, 0.0f, 0.0f }, vp[3];
        if (!BodyGrabBodyVel(p.obj, bi, vp, vb) && p.prevOk && dt > 0.004f && dt < 0.1f) {
            for (int k = 0; k < 3; ++k) { vb[k] = (com[k] - p.prevCom[k]) / dt; }
        }
        // the target point's velocity: the hand's motion AND its turn about the off-centre grip
        float vt[3] = { hv[0], hv[1], hv[2] };
        if (p.prevTgtOk && dt > 0.004f && dt < 0.1f) { for (int k = 0; k < 3; ++k) { vt[k] = (tgt[k] - p.prevTgt[k]) / dt; } }
        for (int k = 0; k < 3; ++k) { p.prevTgt[k] = tgt[k]; }
        p.prevTgtOk = true;
        const bool both = g_prop[0].obj == g_prop[1].obj;
        const float mass = m > 0.05f ? m : p.mass;   // this tick's (PROPS sets the real weight after the grab)
        const physworld::HoldOut ho = physworld::HoldStep(p.hs, physworld::HoldCfg{}, x, vt, vb, mass, fdt, both ? 0.5f : 1.0f);
        const float sp = Len(vb);
        if (sp > p.peakSpeed) { p.peakSpeed = sp; }
        float w[3];
        if (JointBodyAngVel(p.obj, bi, w) && Fin(w) && Len(w) > p.peakSpin) { p.peakSpin = Len(w); }
        if (ho.backedOff && g_propLines < 60) {
            ++g_propLines;
            LOG("[PHYS] %s hand's hold on prop %p RANG (error %.0f mm) - gain backed off to %.2f", h ? "LEFT" : "RIGHT", p.obj, ho.err * 1000.0f,
                p.hs.gain);
        }
        if (now - p.reportAt >= 2000 && g_propLines < 60) {   // while held: every 2 s (Jay's 10 s walk with a box = 5 lines)
            p.reportAt = now;
            ++g_propLines;
            LOG("[PHYS] %s hand holds prop %p (%.1f kg%s): error %.0f mm (peak %.0f), speed against the hand %.2f m/s (peak %.2f), gain %.2f",
                h ? "LEFT" : "RIGHT", p.obj, mass, both ? ", both hands" : "", ho.err * 1000.0f, p.hs.peakErr * 1000.0f,
                std::sqrt((vb[0] - vt[0]) * (vb[0] - vt[0]) + (vb[1] - vt[1]) * (vb[1] - vt[1]) + (vb[2] - vt[2]) * (vb[2] - vt[2])),
                p.hs.peakRel, p.hs.gain);
        }
        BodyGrabPushBody(p.obj, p.body, com, ho.f);
        PropGuardWrote(p.obj, propguard::kLightHold);
        for (int k = 0; k < 3; ++k) { p.prevCom[k] = com[k]; }
        p.prevMs = now;
        p.prevOk = true;
        return;
    }
    // not holding: a claim starts the hold on the candidate it was made on
    void* want = InterlockedCompareExchangePointer(&g_claimObj[h], nullptr, nullptr);
    if (claim == 1 && want && gripOk && empty) {
        float com[3], m = 0.0f;
        int bi = -1;
        if (BodyGrabBodyNear(want, gp, &bi, com, &m) == 1 && m <= HeavyPropHoldFromKg()) {
            float sp[3], gap = 0.0f;
            const char* how = "";
            if (PropSafeHands && !HoldSurfacePoint(player, want, gp, HeavyGripReachM, sp, &gap, &how)) {   // G1: a hand in the air holds nothing
                InterlockedExchangePointer(&g_claimObj[h], nullptr);
                if (g_propLines < 60) { ++g_propLines; LOG("[PHYS] %s hand: NO GRIP on prop %p - its surface is %.2f m from the palm (%s)", h ? "LEFT" : "RIGHT", want, gap, how); }
                return;
            }
            int oid = -1;
            BodyGrabObjectId(want, &oid);
            HoldNote(h, want, oid, bi);
            p.obj = want;
            p.body = bi;
            p.mass = m;
            float d[3];
            Sub(com, gp, d);
            for (int c = 0; c < 3; ++c) { p.offLocal[c] = gc[c] * d[0] + gc[3 + c] * d[1] + gc[6 + c] * d[2]; }   // cWorld^T . d
            for (int k = 0; k < 3; ++k) { p.prevCom[k] = com[k]; }
            p.prevMs = now;
            p.prevOk = true;
            p.at = now;
            p.reportAt = now;
            InterlockedExchangePointer(&g_claimObj[h], nullptr);
            Buzz(h, 0.2f + 0.06f * std::pow(m, 0.6f), 50);
            if (g_propLines < 60) {
                ++g_propLines;
                LOG("[PHYS] %s hand GRABBED prop %p body %d (%.1f kg) %.2f m from its centre", h ? "LEFT" : "RIGHT", want, bi, m, Len(d));
            }
            return;
        }
        InterlockedExchangePointer(&g_claimObj[h], nullptr);
        if (g_propLines < 60) { ++g_propLines; LOG("[PHYS] %s hand's squeeze on prop %p refused - its physics is gone or it is over %.0f kg (held by the point instead)", h ? "LEFT" : "RIGHT", want, HeavyPropLightMaxKg()); }
    }
    // the candidate for the pad: a loose prop near this empty hand (10 Hz)
    if (!empty || !gripOk || now - g_candScan[h] < 100) { return; }
    g_candScan[h] = now;
    // the prop index (propindex.cpp): the running props whose box is within reach of the palm - no radius scan of its own
    PropHit hits[8];
    const int n = PropIndexNear(gp, PhysGrabReachM, propidx::kRunning, hits, 8);
    void* best = nullptr;
    float bestD = PhysGrabReachM;
    for (int i = 0; i < n; ++i) {
        void* o = hits[i].obj;
        if (!o || reinterpret_cast<uintptr_t>(o) == player || StabStickHolds(o) || hits[i].anchored || FistSwapLiveObject(reinterpret_cast<uintptr_t>(o))) { continue; }
        float com[3], m = 0.0f;
        int bi = -1;
        if (BodyGrabBodyNear(o, gp, &bi, com, &m) != 1 || m > HeavyPropHoldFromKg()) { continue; }
        // a small prop by its centre (as before); a long one (a pole, a plank) by its box - grabbed anywhere along it
        float d[3];
        Sub(com, gp, d);
        const float dl = std::fmin(Len(d), hits[i].dist + 0.05f);
        if (dl < bestD) { bestD = dl; best = o; }
    }
    InterlockedExchangePointer(&g_cand[h], best);
    InterlockedExchange64(&g_candMs[h], static_cast<LONG64>(now));
}

}  // namespace

bool PhysWorldHolding(int hand) { return hand >= 0 && hand <= 1 && g_prop[hand].obj != nullptr; }
bool PhysHandTaken(int hand) { return hand >= 0 && hand <= 1 && (PhysWorldHolding(hand) || InterlockedCompareExchange(&g_claim[hand], 0, 0) != 0 || HeavyPropHandTaken(hand)); }
bool PhysWorldHoldingObject(const void* obj) { return obj && (g_prop[0].obj == obj || g_prop[1].obj == obj || HeavyPropHoldsObject(obj)); }

void PhysWorldGripPoll(bool leftOwned, bool rightOwned, bool& withholdL1, bool& withholdR1)
{
    static heavy::LatePress s_press[2];
    for (int h = 0; h < 2; ++h) {
        if (!PhysWorld || !PhysGrabProps) { InterlockedExchange(&g_claim[h], 0); s_press[h] = heavy::LatePress{}; continue; }
        float sq = 0.0f;
        const LONG claimed = InterlockedCompareExchange(&g_claim[h], 0, 0);
        const bool down = GetControllerSqueeze(h ? kLeftHand : kRightHand, sq) && sq >= (claimed ? 0.35f : 0.6f);
        const bool owned = h ? leftOwned : rightOwned;
        const bool press = heavy::PressNow(s_press[h], down, owned, GetTickCount64());
        if (claimed) {
            if (!down) { InterlockedExchange(&g_claim[h], 0); }
        } else if (press) {
            void* c = InterlockedCompareExchangePointer(&g_cand[h], nullptr, nullptr);
            const ULONGLONG age = GetTickCount64() - static_cast<ULONGLONG>(InterlockedCompareExchange64(&g_candMs[h], 0, 0));
            if (c && age < 250) {
                InterlockedExchangePointer(&g_claimObj[h], c);
                InterlockedExchange(&g_claim[h], 1);
            }
        }
        if (InterlockedCompareExchange(&g_claim[h], 0, 0)) { if (h) { withholdL1 = true; } else { withholdR1 = true; } }
    }
}

bool PhysWorldHandPin(int side, float pos[3], float rot[9], int* mode)
{
    if (side < 0 || side > 1 || !PhysWorld) { return false; }
    AcquireSRWLockShared(&g_pinLock);
    const bool ok = g_pinOn[side] && GetTickCount64() - g_pinMs[side] < 150;
    if (ok) {
        for (int i = 0; i < 3; ++i) { pos[i] = g_pinPos[side][i]; }
        for (int i = 0; i < 9; ++i) { rot[i] = g_pinRot[side][i]; }
    }
    const bool turns = g_pinTurns[side];
    ReleaseSRWLockShared(&g_pinLock);
    if (ok && mode) { *mode = turns ? 5 : 1; }   // kPinShaft (W1) : kPinGrip
    return ok;
}
bool PhysWorldTakeDrop(int hand) { return hand >= 0 && hand <= 1 && InterlockedExchange(&g_dropReq[hand], 0) != 0; }
void PhysWorldPubWas(int hand, float out[3]) { for (int k = 0; k < 3; ++k) { out[k] = hand >= 0 && hand <= 1 ? g_h[hand].pubWas[k] : 0.0f; } }
bool PhysWorldBlocked(int hand) { return hand >= 0 && hand <= 1 && g_h[hand].contact; }

// PERF-P: once a minute, what our functions took (costp.h)
static void CostLine(uintptr_t player)
{
    static ULONGLONG s_at = 0;
    static unsigned s_lines = 0;
    const ULONGLONG now = GetTickCount64();
    costp::g_thread = GetCurrentThreadId();
    if (player) { ++costp::g_updates; }
    if (!s_at) { s_at = now; }
    if (now - s_at < 60000) { return; }
    if (costp::g_updates && s_lines < 240) {
        ++s_lines;
        char t[1700];
        if (costp::g_table.Text(t, sizeof(t), costp::g_updates) > 0) {
            LOG("[COST-P] %u updates in %.0f s | name, calls x average (worst), = us an update; a time includes what it calls | %s", costp::g_updates, (now - s_at) / 1000.0, t);
        }
    }
    s_at = now;
    costp::g_updates = 0;
    costp::g_table.Clear();
}

// ---- PO3 (round 17): one budget for the update (physbudget_logic.h) ----
namespace {
const char* const kPartName[pbudget::kParts] = { "joints", "player body", "hold and prop shapes", "impale", "cart", "hands", "census and body map", "grab, spikes, live probe" };
const char* const kScanName[pbudget::kScans] = { "pile scan", "impact scan", "shape fit pass", "census and body map" };
enum { kPartJoints, kPartBody, kPartHold, kPartImpale, kPartCart, kPartHands, kPartProbe, kPartRest };   // PX3: test 16's 5.5 ms a minute with nobody named was in the last three
LARGE_INTEGER g_bF = {}, g_bStart = {}, g_bMark = {};
double g_bPart[pbudget::kParts] = {};
int g_bWait[pbudget::kScans] = {};
pbudget::Minute g_bMin;
double BudgetUs(const LARGE_INTEGER& from)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return g_bF.QuadPart ? 1.0e6 * static_cast<double>(t.QuadPart - from.QuadPart) / static_cast<double>(g_bF.QuadPart) : 0.0;
}
void BudgetMark(int part)   // the time since the last mark goes to `part`
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    if (part >= 0 && part < pbudget::kParts && g_bF.QuadPart) { g_bPart[part] += 1.0e6 * static_cast<double>(t.QuadPart - g_bMark.QuadPart) / static_cast<double>(g_bF.QuadPart); }
    g_bMark = t;
}
struct BudgetScope {
    BudgetScope()
    {
        if (!g_bF.QuadPart) { QueryPerformanceFrequency(&g_bF); }
        QueryPerformanceCounter(&g_bStart);
        g_bMark = g_bStart;
        for (double& p : g_bPart) { p = 0.0; }
    }
    ~BudgetScope()
    {
        BudgetMark(kPartRest);
        pbudget::EndUpdate(g_bMin, BudgetUs(g_bStart), g_bPart, pbudget::kParts);
    }
    BudgetScope(const BudgetScope&) = delete;
    BudgetScope& operator=(const BudgetScope&) = delete;
};
void BudgetLine(ULONGLONG now)
{
    static ULONGLONG s_at = 0;
    static unsigned s_lines = 0;
    if (!s_at) { s_at = now; }
    if (now - s_at < 60000) { return; }
    s_at = now;
    unsigned waited = 0;
    for (unsigned w : g_bMin.waited) { waited += w; }
    if ((g_bMin.over || waited) && s_lines < 240) {
        ++s_lines;
        char c[300] = "", w[200] = "";
        int at = 0;
        for (int i = 0; i < pbudget::kParts; ++i) {
            if (!g_bMin.cause[i] || at < 0 || at >= static_cast<int>(sizeof(c))) { continue; }
            const int k = std::snprintf(c + at, sizeof(c) - at, "%s%s %u", at ? ", " : "", kPartName[i], g_bMin.cause[i]);
            at = k > 0 ? at + k : -1;
        }
        at = 0;
        for (int i = 0; i < pbudget::kScans; ++i) {
            if (!g_bMin.waited[i] || at < 0 || at >= static_cast<int>(sizeof(w))) { continue; }
            const int k = std::snprintf(w + at, sizeof(w) - at, "%s%s %u", at ? ", " : "", kScanName[i], g_bMin.waited[i]);
            at = k > 0 ? at + k : -1;
        }
        LOG("[PHYS] BUDGET 60 s: %u of %u updates went over %.1f ms in PhysWorldTick (worst %.1f ms) | put down to: %s | scans that waited an update: %s",
            g_bMin.over, g_bMin.updates, pbudget::kBudgetUs / 1000.0, g_bMin.worstUs / 1000.0, c[0] ? c : "-", w[0] ? w : "none");
    }
    g_bMin = pbudget::Minute{};
}
}  // namespace

namespace {
struct AiShare { LONGLONG update = 0; float c[3] = {}, r = 0.0f; int max = 0, n = 0; void* ais[32] = {}; } g_aiShare;
unsigned g_aiAsked = 0, g_aiShared = 0;   // since the last line
}  // namespace
int PhysAisNearShared(const float c[3], float r, void** out, int max)
{
    if (!c || !out || max <= 0) { return 0; }
    ++g_aiAsked;
    AiShare& s = g_aiShare;
    const bool same = s.update && s.update == g_bStart.QuadPart && s.c[0] == c[0] && s.c[1] == c[1] && s.c[2] == c[2] && s.r == r && s.max == max;
    if (!same) {
        if (max > 32) { return BodyGrabAisNear(c, r, out, max); }   // too long to keep: asked as before
        s.update = g_bStart.QuadPart;
        for (int k = 0; k < 3; ++k) { s.c[k] = c[k]; }
        s.r = r;
        s.max = max;
        s.n = BodyGrabAisNear(c, r, s.ais, max);
    } else {
        ++g_aiShared;
    }
    for (int i = 0; i < s.n; ++i) { out[i] = s.ais[i]; }
    static ULONGLONG s_line = 0;
    static unsigned s_lines = 0;
    const ULONGLONG now = GetTickCount64();
    if (!s_line) { s_line = now; }
    if (now - s_line >= 60000) {
        s_line = now;
        if (s_lines < 60) { ++s_lines; LOG("[PHYS] AI LIST SHARED 60 s: the census and the bodymap asked %u times, %u of them got the same update's answer (no level query)", g_aiAsked, g_aiShared); }
        g_aiAsked = g_aiShared = 0;
    }
    return s.n;
}

namespace {
physguard::Tally g_guard;   // PF3: since the last minute line
}  // namespace
bool PhysAlive(void* obj, int id, int site)
{
    if (!obj) { return false; }
    if (BodyGrabObjectAlive(obj, id)) { return true; }
    if (g_guard.Note(site)) {
        LOG("[PHYS] DEAD POINTER refused at %s: object %p id %d is no longer the engine's (destroyed, or the check faulted) - never read",
            physguard::SiteName(site), obj, id);
    }
    static ULONGLONG s_line = 0;
    static unsigned s_lines = 0;
    const ULONGLONG now = GetTickCount64();
    if (!s_line) { s_line = now; }
    if (now - s_line >= 60000) {
        s_line = now;
        if (s_lines < 60 && g_guard.Total()) {
            ++s_lines;
            LOG("[PHYS] DEAD POINTERS 60 s: refused before any read - blast frozen %u, prop records %u, impale cache %u, hold %u",
                g_guard.n[physguard::kBlastFrozen], g_guard.n[physguard::kIndexRecord], g_guard.n[physguard::kImpaleCache], g_guard.n[physguard::kHoldKept]);
        }
        g_guard.EndMinute();
    }
    return false;
}

bool PhysBudgetMayRun(int scan)
{
    if (scan < 0 || scan >= pbudget::kScans || !g_bStart.QuadPart) { return true; }
    const bool may = pbudget::MayRun(BudgetUs(g_bStart), g_bWait[scan]);
    if (!may) { ++g_bMin.waited[scan]; }
    return may;
}

void PhysWorldTick(uintptr_t player, const bool handEmpty[2], const int heldType[2])
{
    CostLine(player);
    COSTP("all of PhysWorldTick");
    BudgetLine(GetTickCount64());
    const BudgetScope budget;
    {   // J0: the joint layer's teardown sweep runs every update, whatever else is off (joints must never outlive their objects)
        void* const held[2] = { g_prop[0].obj, g_prop[1].obj };
        JointTick(player, held);
    }
    BudgetMark(kPartJoints);
    PlayerBodyTick(player);   // H1: the player's shapes of this update (WEAPONS reads them: PlayerBodyShapes)
    BudgetMark(kPartBody);
    HoldSafetyTick(player);   // G1: held props and the player's body; which hands may strike
    BudgetMark(kPartHold);
    ImpaleTick(player);       // R2 / R3: what meets a rebar point (before impact.cpp judges the same blow)
    BudgetMark(kPartImpale);
    CartTick(player);         // R5
    BudgetMark(kPartCart);
    if (!PhysWorld || !player || !RayReady()) {
        for (int h = 0; h < 2; ++h) { if (g_pinOn[h] || g_h[h].contact) { Reset(h); } }
        return;
    }
    const ULONGLONG now = GetTickCount64();
    {
    COSTP("hands");   // PX3
    for (int h = 0; h < 2; ++h) {
        HandPhys& s = g_h[h];
        for (int k = 0; k < 3; ++k) { s.pubWas[k] = g_pinOn[h] ? s.pub[k] : 0.0f; }
        if (PhysGrabProps) {
            const bool free = handEmpty[h] && !ClimbOwnsArms() && !BodyGrabHandActive(h ? 0 : 1) && !PushGrabHandActive(h ? 0 : 1) &&
                              !LidHandCarrying(h) && !HeavyPropHandActive(h);
            PropTick(player, h, free, now);
        } else if (g_prop[h].obj) {
            PropEnd(player, h, "physics_grab_props off", false, nullptr, 0.0f);
        }
        WeaponBodyHand(player, h, !handEmpty[h] && heldType[h] >= 0);   // WEAPONS L3: which hands hold a weapon; a bare one is swept as a fist
        PhysDmgContactTick(player, h);   // WEAPONS W2: the one damage of a judged contact (also while the blade is lodged)
        // another feature owns this hand's pose: the climb, a lodged blade, a held body / enemy, a carried item
        if (ClimbOwnsArms() || StabStickLodged(h) || BodyGrabHandActive(h ? 0 : 1) || PushGrabHandActive(h ? 0 : 1) || LidHandCarrying(h) ||
            HeavyPropHandActive(h)) {
            if (g_pinOn[h] || s.contact || s.safeOk) { Reset(h); }
            continue;
        }
        float gp[3], gc[9], H[12];
        long long gripQpc = 0;
        if (!RigGripWorldRead(h, gp, gc, &gripQpc) || !RigDrawnHolderRead(h, H)) { Reset(h); continue; }
        const bool weapon = !handEmpty[h] && heldType[h] >= 0;
        // >>> WEAPONS S1: a held weapon is solid - its whole shape against the world and the bodies. The rays below stay the empty hand's
        // (and an item's that has no shape).
        if (weapon) {
            WeaponRays rays = {};
            rays.player = player; rays.h = h; rays.kg = WeaponBodyKg(h, heavy::ToolMassKg(heldType[h]));
            float at[3], off[3];
            const int wb = WeaponBodyStep(player, h, gp, gc, gripQpc, H, g_pinOn[h], heldType[h], WeaponCast, &rays, at, off);
            WeaponTool t;
            if (wb && WeaponBodyTool(h, &t)) {
                const int over = PhysDropDistM > 0.0f && t.worldM > PhysDropDistM ? s.over + 1 : 0;
                const ULONGLONG buzz = s.lastBuzz;
                const float depthMax = g_maxDepth;
                float was[3];
                for (int k = 0; k < 3; ++k) { was[k] = s.pubWas[k]; }
                const bool had = s.contact;
                s = HandPhys{};   // nothing of the rays' memory survives a weapon
                for (int k = 0; k < 3; ++k) { s.pubWas[k] = was[k]; }
                s.lastBuzz = buzz;
                s.over = over;
                s.contact = t.world;
                if (t.world && !had) { ++g_blocks; if (g_freeAt[h] && now - g_freeAt[h] < kChatterMs) { ++g_chatter; } }
                if (!t.world && had) { g_freeAt[h] = now; }
                g_maxDepth = std::fmax(depthMax, t.worldM);
                if (over >= kDropFrames) {
                    InterlockedExchange(&g_dropReq[h], 1);
                    ++g_drops;
                    LOG("[PHYS] %s hand pushed its weapon (type %d) %.2f m past a surface - over physics_drop_dist_m %.2f: TORN from the hand",
                        h ? "LEFT" : "RIGHT", heldType[h], t.worldM, PhysDropDistM);
                    Buzz(h, 0.5f, 120);
                    Reset(h);
                    continue;
                }
                if (wb == 2) { Publish(h, at, gc, off, true); } else if (g_pinOn[h]) { Unpin(h); }
                float haptic = 0.0f;
                if (PhysPushBodies && t.dt > 0.0f && PushBodies(player, h, t.a, t.b, kWeaponR, t.va, t.vb, std::fmax(t.dt, 0.005f), now, &haptic, heldType[h]) > 0) {
                    Buzz(h, haptic, 50);
                }
                continue;
            }
        }
        // <<< WEAPONS S1
        // the drawn tool now (it carries the last pin's offset) -> the REAL one (where the controller puts it)
        float da[3] = { H[3], H[7], H[11] }, db[3];
        if (weapon) {
            float T[12];
            uintptr_t model = 0;
            int id = -1;
            const char* why = "?";
            if (!HeldItemElementWorld(h, "DTrailStart1", T, &model, &id, &why) && !HeldItemElementWorld(h, "barrel", T, &model, &id, &why)) {
                if (s.contact) { Reset(h); }
                continue;
            }
            db[0] = T[3]; db[1] = T[7]; db[2] = T[11];
        } else {
            float tip[3];
            if (!HandCollisionArmTip(h, tip)) { if (s.contact) { Reset(h); } continue; }
            // HandCollisionArmTip is the REAL fingertip already; put it on the drawn frame for the same subtraction below
            for (int k = 0; k < 3; ++k) { db[k] = tip[k] + s.pub[k]; }
        }
        float ra[3], rb[3];
        for (int k = 0; k < 3; ++k) { ra[k] = da[k] - s.pub[k]; rb[k] = db[k] - s.pub[k]; }
        float seg[3];
        Sub(rb, ra, seg);
        const float segLen = Len(seg);
        if (!(segLen > 0.02f) || segLen > 2.5f) { if (s.contact) { Reset(h); } continue; }
        // a jump of the hand (a teleport, a cutscene, a vehicle at speed) is not a crossing: the old "outside" reference is dropped
        if (s.safeOk) {
            float j[3];
            Sub(ra, s.safeA, j);
            if (Len(j) > 0.5f) { s.safeOk = false; }
        }
        // ---- the world: what the real tool went into ----
        Hit hit;
        const char* via = "";
        if (s.safeOk && Cast(player, s.safeA, ra, hit) && !hit.owner) { via = "the hand"; }
        else if (Cast(player, ra, rb, hit) && !hit.owner) { via = weapon ? "the blade" : "the fingers"; }
        else if (s.safeOk && Cast(player, s.safeB, rb, hit) && !hit.owner) { via = "the swing"; }
        else { hit.hit = false; }
        // a hit on an OWNED object (an enemy, a prop): not a wall - the game's melee / the shove below own it. A non-AI owner with no
        // movable body (a car, a fixed fixture) blocks like the world.
        if (!hit.hit) {
            Hit oh;
            if (Cast(player, ra, rb, oh) && oh.owner && !BodyGrabIsAi(oh.owner) && !HeavyPropOwnsTouch(oh.owner)) {   // N2
                int bi = -1;
                float bp[3], m = 0.0f;
                if (BodyGrabBodyNear(oh.owner, oh.p, &bi, bp, &m) != 1 || m > 400.0f) { hit = oh; via = "a fixed object"; }
            }
        }
        // test 29: the rays missed but a plane is held - one probe along its normal from OUTSIDE the surface (a deep tool's rays start
        // inside the geometry and see nothing). It must find the SAME owner's surface: the level, or the same fixed object.
        if (!hit.hit && s.plane.on) {
            float pf[3], pt[3];
            Hit ph;
            if (physworld::ProbeSegment(s.plane, ra, rb, pf, pt) && Cast(player, pf, pt, ph) && ph.owner == s.planeOwner) {
                hit = ph;
                via = "the surface probe";
                ++g_probeKeeps;
            }
        }
        if (hit.hit) { s.planeOwner = hit.owner; }
        float depth = 0.0f;   // the REAL penetration the rays saw this frame (no skin) - the drop
        if (hit.hit) {
            float pa[3], pb[3];
            Sub(ra, hit.p, pa);
            Sub(rb, hit.p, pb);
            const float dA = -Dot(pa, hit.n), dB = -Dot(pb, hit.n);
            depth = std::fmax(0.0f, std::fmax(dA, dB));
        }
        // ---- the drop (HIGGS MaxHandDistance) / the pass-through ----
        if (weapon && PhysDropDistM > 0.0f && depth > PhysDropDistM) {
            if (++s.over >= kDropFrames) {
                InterlockedExchange(&g_dropReq[h], 1);
                ++g_drops;
                LOG("[PHYS] %s hand pushed its weapon (type %d) %.2f m into %s (%s) - past physics_drop_dist_m %.2f: TORN from the hand",
                    h ? "LEFT" : "RIGHT", heldType[h], depth, hit.owner ? "a fixed object" : "the world", via, PhysDropDistM);
                Buzz(h, 0.5f, 120);
                Reset(h);
                continue;
            }
        } else {
            s.over = 0;
        }
        // the held-off correction: the remembered plane (physworld_logic.h). Test 28d chattered BLOCKED / free every 10-30 ms at 1 mm
        // with a 12 mm pop per flip; the plane keeps contact until the tool is a whole skin clear and pushes by skin - distance.
        physworld::PlaneOut po = physworld::PlaneStep(s.plane, hit.hit, hit.p, hit.n, ra, rb, now, kSkinM, s.planeOwner ? 0u : kPlaneHoldMs);
        if (po.pen > kMaxCorrM) { s.plane = physworld::Plane{}; po = physworld::PlaneOut{}; }   // an empty hand far through: let it pass
        float target[3] = { 0.0f, 0.0f, 0.0f };
        for (int k = 0; k < 3; ++k) { target[k] = po.n[k] * po.push; }
        // ease the offset: in fast (a wall is hard), out softer
        const float tl = Len(target), cl = Len(s.corr);
        const float k = tl > cl ? 0.75f : 0.3f;
        for (int j = 0; j < 3; ++j) { s.corr[j] += (target[j] - s.corr[j]) * k; }
        const bool pinned = Len(s.corr) > 0.002f;
        // ---- the feel ----
        const float dt = s.prevOk ? (now - s.prevMs) / 1000.0f : 0.0f;
        float vb[3] = { 0.0f, 0.0f, 0.0f };
        if (s.prevOk && dt > 0.004f && dt < 0.1f) { for (int j = 0; j < 3; ++j) { vb[j] = (rb[j] - s.prevB[j]) / dt; } }
        const float tipSpeed = Len(vb);
        const bool contact = po.contact;
        if (contact && !s.contact) {
            // Round D: the first touch of a FIXED object (a frozen drum / tank) is a blow on it - hard enough, it wakes and takes it
            if (hit.owner && !BodyGrabIsAi(hit.owner)) { HeavyPropStrike(hit.owner, hit.p, hit.n, vb, weapon ? heldType[h] : -1, h); }
            Buzz(h, 0.1f + 0.05f * tipSpeed, 50);
            s.contactAt = now;
            s.lastBuzz = now;
            ++g_blocks;
            if (g_freeAt[h] && now - g_freeAt[h] < kChatterMs) { ++g_chatter; }
            if (po.pen > g_maxDepth) { g_maxDepth = po.pen; }
            if (g_blockLines < 80) {
                ++g_blockLines;
                LOG("[PHYS] %s %s BLOCKED by %s (%s) at %.2f m/s - %.0f mm in (real, skin %.0f mm on top), held out along (%.2f %.2f %.2f)",
                    h ? "LEFT" : "RIGHT", weapon ? "weapon" : "hand", hit.owner ? "a fixed object" : "the world", via, tipSpeed, po.pen * 1000.0f,
                    kSkinM * 1000.0f, po.n[0], po.n[1], po.n[2]);
            }
        } else if (contact && tipSpeed > 0.3f && now - s.lastBuzz >= 50) {
            s.lastBuzz = now;
            Buzz(h, 0.04f + 0.03f * tipSpeed, 25);   // the scrape
        } else if (!contact && s.contact) {
            g_freeAt[h] = now;
            if (g_blockLines < 80) {
                ++g_blockLines;
                LOG("[PHYS] %s %s free after %.2f s", h ? "LEFT" : "RIGHT", weapon ? "weapon" : "hand", (now - s.contactAt) / 1000.0f);
            }
        }
        s.contact = contact;
        // its place only: the hand still turns on the wall (the fix WEAPONS made for a weapon)
        if (pinned) { Publish(h, gp, gc, s.corr, true); } else if (g_pinOn[h]) { Unpin(h); }
        // the safe (outside) tool for next update's hand / swing rays: the real tool + the offset just chosen
        for (int j = 0; j < 3; ++j) { s.safeA[j] = ra[j] + s.corr[j]; s.safeB[j] = rb[j] + s.corr[j]; }
        s.safeOk = true;
        // ---- the bodies: the DRAWN tool (what is seen touching) shoves what it is in ----
        float haptic = 0.0f;
        if (PhysPushBodies && dt > 0.004f && dt < 0.1f) {
            float va[3] = { 0.0f, 0.0f, 0.0f };
            if (!FistSwapHandVelocity(h, va)) { for (int j = 0; j < 3; ++j) { va[j] = vb[j]; } }
            float a2[3], b2[3];
            for (int j = 0; j < 3; ++j) { a2[j] = ra[j] + s.corr[j]; b2[j] = rb[j] + s.corr[j]; }
            if (PushBodies(player, h, a2, b2, weapon ? kWeaponR : kEmptyR, va, vb, dt, now, &haptic, weapon ? heldType[h] : -1) > 0) {
                Buzz(h, haptic, 50);
            }
        }
        for (int j = 0; j < 3; ++j) { s.prevB[j] = rb[j]; }
        s.prevMs = now;
        s.prevOk = true;
    }
    }
    BudgetMark(kPartHands);
    if (PhysJointSpike) {   // J0 spike (physics_joint_spike, DEFAULT OFF): the gestures on the props this file's hold has
        void* const held[2] = { g_prop[0].obj, g_prop[1].obj };
        const int body[2] = { g_prop[0].body, g_prop[1].body };
        float speed[2] = { 9.0f, 9.0f }, palm[2][3] = {};
        for (int h = 0; h < 2; ++h) {
            float v[3], gc[9];
            if (FistSwapHandVelocity(h, v)) { speed[h] = Len(v); }
            if (!RigGripWorldRead(h, palm[h], gc, nullptr)) { speed[h] = 9.0f; }   // no palm: never "still"
        }
        JointSpikeTick(held, body, speed, palm);
    }
    {   // J3: each ragdolled AI near the player is matched once to its generated skeleton archetype (log only)
        float c[3], gc[9];
        if (PhysBudgetMayRun(kScanProbes) && RigGripWorldRead(0, c, gc, nullptr)) {   // PX3: log only, so they wait (two updates at most) when this one is over budget
            COSTP("census and body map");
            SkeletonCensusTick(player, c);
            BodyMapTick(player, c);   // B1: four-layer alignment per zombie type (log only; returns at once when off)
        }
    }
    BudgetMark(kPartProbe);
    {
        COSTP("grab, spikes, live probe");
        PhysAttachTick(player);   // B2: the grab's point on the skin, followed with the bone (MAIN's hand pin reads it)
    }
    if (now - g_sumAt >= 30000) {
        if (g_sumAt && (g_blocks || g_pushes || g_drops)) {
            LOG("[PHYS] summary (last 30 s | session): %u | %u blocks, %u | %u re-blocked within %llu ms of a release (chatter) | deepest %.0f mm "
                "real, %u frames kept by the surface probe, %u shoves, %u weapons torn away", g_blocks - g_sumBlocks, g_blocks,
                g_chatter - g_sumChatter, g_chatter, kChatterMs, g_maxDepth * 1000.0f, g_probeKeeps, g_pushes, g_drops);
            g_sumBlocks = g_blocks;
            g_sumChatter = g_chatter;
        }
        g_sumAt = now;
    }
}


// Tier 2 (test vest-26): one engine ray for other systems (reload's dropped mag) - any hit (static or object), the player ignored.
bool PhysWorldRay(uintptr_t player, const float from[3], const float to[3], float hit[3], float normal[3])
{
    if (!player || !RayReady()) { return false; }
    Hit h;
    if (!Cast(player, from, to, h) || !h.hit) { return false; }
    for (int i = 0; i < 3; ++i) { hit[i] = h.p[i]; normal[i] = h.n[i]; }
    return true;
}

// Round C (heavyprop.cpp): the first hit from -> to with its OWNER (null = static geometry) and the point refined by halving (the engine
// ray reports only that a 0.5 m piece hit, so the piece is halved 7 times - within ~4 mm). <= 1 m.
bool PhysWorldRayOwner(uintptr_t player, const float from[3], const float to[3], float hit[3], float normal[3], void** owner)
{
    if (!player || !RayReady() || !Fin(from) || !Fin(to)) { return false; }
    Hit h;
    if (!Cast(player, from, to, h) || !h.hit) { return false; }
    float a[3] = { from[0], from[1], from[2] }, b[3] = { h.p[0], h.p[1], h.p[2] };
    // b is the end of the hit piece: back off to the piece's start, then halve [start, end] keeping the half that hits
    float d[3];
    Sub(to, from, d);
    const float len = Len(d);
    if (len > 1e-4f) {
        float back = std::fmin(0.5f, Len(d));
        float bd[3];
        Sub(b, a, bd);
        const float tb = Len(bd);
        const float ts = std::fmax(0.0f, tb - back);
        for (int k = 0; k < 3; ++k) { a[k] = from[k] + d[k] / len * ts; }
        for (int it = 0; it < 7; ++it) {
            const float m[3] = { 0.5f * (a[0] + b[0]), 0.5f * (a[1] + b[1]), 0.5f * (a[2] + b[2]) };
            Hit hm;
            if (Cast(player, a, m, hm) && hm.hit) { for (int k = 0; k < 3; ++k) { b[k] = m[k]; } h.n[0] = hm.n[0]; h.n[1] = hm.n[1]; h.n[2] = hm.n[2]; h.owner = hm.owner; }
            else { for (int k = 0; k < 3; ++k) { a[k] = m[k]; } }
        }
    }
    for (int i = 0; i < 3; ++i) { hit[i] = b[i]; normal[i] = h.n[i]; }
    if (owner) { *owner = h.owner; }
    return true;
}

float RagdollShoveShare(void* ai, int body, const float v[3], const float dv[3])
{
    return RagdollShoveCap ? partcap::Take(g_given, ai, body, { v[0], v[1], v[2] }, { dv[0], dv[1], dv[2] }, GetTickCount64()) : 1.0f;
}

}  // namespace dlvr
