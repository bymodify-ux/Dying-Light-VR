// gravglove.cpp - see gravglove.h. Spec docs/superpowers/specs/2026-12-21-gravity-gloves-design.md (APPROVED, Jay 2026-12-21 "Yes"),
// plan docs/superpowers/plans/2026-12-21-gravity-gloves.md Task 7, trace docs/traces/20261221_1420_gravity_gloves.md.
//
// HOW (spec §5, §7):
//   - Candidates (§7 item 8): looting.cpp's NearbyHook runs the game's own gather once more (slot 4, flags 1 = no look cone) <= 10 Hz into
//     its own buffer; GravGloveOnNearby classifies each by lidhand's rule (LidHandGloveClassify: chest item / dropped item / spawner; never
//     a carriable) and publishes {object, kind, world box} by seqlock.
//   - Per hand, game thread (GravGloveTick): the palm ray (RigGripWorldRead, palm-out = LEFT +column 0 / RIGHT -column 0 - OpenXR grip +X,
//     spec §7 item 4), blended with the eye -> hand line (gglove::AimDir, trace 20261221_1440), picks the candidate nearest that aim within
//     30 deg, keeping a lit one to 45 deg (gglove::PickHeld), re-checked by lidhand's in-reach filter. SINCE trace 20261221_1455 the aim
//     is the controller's POINTER (gglove::PointerWorld; Jay: "aim with the controller like the menu laser"), 15 deg cone, held to 30.
//     (LidHandGloveEligible); gglove::Machine decides Target / Locked / Flight / Done / Cancel.
//   - Showing it (§5.3): the item's skin -> its `_hl` twin when the mesh has one (IModelObject::SkinExists); restored by ONE exit function
//     only when the object is still the same live object (lidhand's id check). A buzz on a new target and a firmer one on lock.
//   - The pull (§5.4, §5.5): at the flight start the skin is restored and LidHandGloveTake hands the item to lidhand's own take block
//     THIS tick; lidhand flies it from where it lay to the drawn hand (its placement, blended) and then holds it with every one of its
//     existing exits (stow at the shoulder, give back, forget).
//   - Enemy rule (§5.4, §7 item 7): an enemy the hand collision tracks within 1.2 m -> no lock, no flight. hand_collision=0 -> no rule
//     (said at READY).
// THREADS: GravGloveGatherDue / GravGloveOnNearby on the HUD job workers (two callers - one writer at a time by an SRW try-lock);
// GravGloveTick on the game thread (HookTail -> BowDrawTick -> LidHandTick); GravGloveOwns on the pad thread (one volatile load).
#include "gravglove.h"

#include "gravglove_logic.h"
#include "lidhand.h"        // the take, the flight, the classification and the item filter are lidhand's
#include "boneblend.h"      // RigGripWorldRead, RigHeldFists, RightHandItemKind
#include "bodygrab.h"       // BodyGrabHandActive (its index: 0 LEFT / 1 RIGHT)
#include "breakout.h"       // BreakoutPlayerGrabbed
#include "calibscreen.h"    // CalibScreenActive
#include "camhook.h"        // CamHookGetRenderedViewMatrix - the eye (translation of the rendered view) for the aim's reach line
#include "climbing.h"       // ClimbOwnsArms, ClimbInputOwnedMask
#include "controllers.h"    // GetControllerSqueeze, GetControllerTrackingFrame, PulseController
#include "handcoll.h"       // HandCollisionNearestEnemyM - the enemy rule
#include "overlay.h"        // OverlayVisible
#include "twohand.h"        // RigTwoHandHaptic - the buzz strength switch (0 = no pulses, lidhand's rule)
#include "weaponcatch.h"    // WeaponHandLeft
#include "weaponhold.h"     // WeaponHoldArmed

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>

#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

// [DEP: gravity_gloves] required-for=the gravity gloves - point an open, steady, empty hand's palm at an item (chest item, dropped item,
//      placed spawner; never a prop / body / canister) up to the game's gather range, squeeze, pull: it flies to the hand (GravityGloves).
//      Spec 2026-12-21-gravity-gloves-design, trace 20261221_1420.
//      tree=INERT at 0: GravGloveGatherDue returns false (no extra gather), GravGloveTick returns at its first test (after restoring a skin
//      it lit, if switched off live), GravGloveOwns is false - nothing of the game's is read or written.
//      HEADSET: needs lid_by_hand=1 (the take, the flight and every let-go are lidhand's; with it off the gloves REFUSE by name), the
//      rig's grip pose (RigGripWorldRead - the three master enables), controller poses + squeeze, the gaze re-pick's gather (NearbyHook:
//      the camouflage poll or loot_by_hand installs it), and hand_collision=1 for the enemy rule (without it: no enemy rule, said at READY).
//      The glow needs the engine's skin exports (by name - Steam and Epic alike); missing -> the buzz only, said at READY.
//      FLAT: nothing (no hand pose -> no target; the gather refuses without a rendered view).
//      Compiled default ON - Jay 2026-12-21: verified ("it's fine", RUN CS-S1) -> shipped default "On" (trace 20261221_1600).
bool GravityGloves = true;

namespace {

namespace gg = gglove;

// (history) Tier D values of 215ae25e: a 30 deg cone round the AIM (was 15 round the bare palm - GG1, Jay: "the gaze for it also felt very limited"; trace
// 20261221_1440); steady below 0.6 m/s to light a NEW item; a pull of 1.0 m/s toward the head within 150 ms; a 250 ms flight; no lock /
// flight with an enemy inside 1.2 m; a lit item held out to 45 deg, another takes over only 5 deg nearer; the aim = half the eye -> hand line.
// RUN GG3 -> Jay "Yes, aim with the controller like the menu laser" (trace 20261221_1455): the aim is the controller's pointer, so the cone
// narrows to 15 deg (GG3: 21 of 52 targets lit at the 30 deg edge), held to 30, and the eye -> hand blend is off (reachWeight 0).
// RUN GG4 -> Jay "Go to 20'" (trace 20261221_1506): the find cone 15 -> 20 deg; hold 30 and switch 5 unchanged.
const gg::Params kParams = { 20.0f, 0.6f, 1.0f, 150.0, 250.0, 1.2f, 30.0f, 5.0f, 0.0f };
constexpr double kNothingLitMs = 1.5 * 1000.0;   // an open free hand with items listed and none lit this long -> one "nothing lit" count
constexpr int       kMaxPub = 48;            // published glove pickups per gather (the gather itself holds up to 256 triggers)
constexpr ULONGLONG kGatherEveryMs = 100;    // the gaze re-pick's cadence
constexpr ULONGLONG kStaleMs = 500;          // an older candidate list is treated as empty
constexpr double    kSkinProbeMs = 500.0;    // while lit: re-read the skin name this often (the "reset by the game" probe)
constexpr float     kPulseTargetAmp = 0.3f;  // a new target (Tier D)
constexpr int       kPulseTargetMs = 15;
constexpr float     kPulseLockAmp = 0.7f;    // the lock (Tier D)
constexpr int       kPulseLockMs = 40;
constexpr int       kPickTries = 4;          // candidates re-checked by lidhand's item filter per hand per tick, nearest-the-ray first
constexpr LONG      kLineCap = 60;           // per event kind, after which only the totals line counts

const char* const kSide[2] = { "RIGHT", "LEFT" };

// ---- the engine's skin calls (exports by NAME - the same on Steam and Epic; ENGINE_ARCHITECTURE "Setting a skin from code") ----
struct NStr { const char* p; uint32_t len; uint32_t cap; };   // ttl::string_base<char> (as objmarks.cpp / promptquad.cpp pass it)
using GetSkinNameFn = NStr*(__fastcall*)(void* model, NStr* out);
using SkinExistsFn = bool(__fastcall*)(void* model, const NStr* name);
using SetSkinNameFn = void(__fastcall*)(void* model, const NStr* name);
using SetSkinFn = bool(__fastcall*)(void* model);
GetSkinNameFn g_getSkin = nullptr;
SkinExistsFn  g_skinExists = nullptr;
SetSkinNameFn g_setSkinName = nullptr;
SetSkinFn     g_setSkin = nullptr;
int           g_skinResolved = 0;           // 0 not tried, 1 all four, -1 one missing (named at READY)
const char*   g_skinMissing = nullptr;

void ResolveSkin()
{
    if (g_skinResolved) { return; }
    const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    if (!en) { g_skinResolved = -1; g_skinMissing = "engine_x64_rwdi.dll not loaded"; return; }
    g_getSkin = reinterpret_cast<GetSkinNameFn>(GetProcAddress(en, "?GetSkinName@IModelObject@@QEBA?AV?$string_base@D@ttl@@XZ"));
    g_skinExists = reinterpret_cast<SkinExistsFn>(GetProcAddress(en, "?SkinExists@IModelObject@@QEAA_NAEBV?$string_base@D@ttl@@@Z"));
    g_setSkinName = reinterpret_cast<SetSkinNameFn>(GetProcAddress(en, "?SetSkinName@IModelObject@@QEAAXAEBV?$string_base@D@ttl@@@Z"));
    g_setSkin = reinterpret_cast<SetSkinFn>(GetProcAddress(en, "?SetSkin@IModelObject@@QEAA_NXZ"));
    g_skinMissing = !g_getSkin ? "IModelObject::GetSkinName" : !g_skinExists ? "IModelObject::SkinExists"
                  : !g_setSkinName ? "IModelObject::SetSkinName" : !g_setSkin ? "IModelObject::SetSkin" : nullptr;
    g_skinResolved = g_skinMissing ? -1 : 1;
}

// The returned string is NOT freed (the engine's heap is not ours to free into) - lidhand's SafeMeshName rule; read on events and once
// per 0.5 s while lit only.
bool SafeSkinName(void* obj, char* out, size_t n)
{
    __try {
        NStr s{};
        g_getSkin(obj, &s);
        if (!s.p) { return false; }
        strncpy_s(out, n, s.p, _TRUNCATE);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeSkinExists(void* obj, const char* name, bool* yes)
{
    const NStr s = { name, static_cast<uint32_t>(strlen(name)), static_cast<uint32_t>(strlen(name)) };
    __try { *yes = g_skinExists(obj, &s); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeSetSkin(void* obj, const char* name)
{
    const NStr s = { name, static_cast<uint32_t>(strlen(name)), static_cast<uint32_t>(strlen(name)) };
    __try {
        g_setSkinName(obj, &s);
        g_setSkin(obj);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool EndsWithHl(const char* s)
{
    const size_t n = strlen(s);
    return n >= 3 && _stricmp(s + n - 3, "_hl") == 0;
}

// ---- the published candidates (HUD -> game) ----
struct PubItem { void* obj; int kind; float box[6]; };
struct Pub {
    volatile LONG seq;
    ULONGLONG ms;
    int n;
    PubItem it[kMaxPub];
};
Pub g_pub = {};
SRWLOCK g_pubLock = SRWLOCK_INIT;
volatile LONG64 g_lastGatherMs = 0;

bool ReadPub(PubItem* out, int* n, ULONGLONG* ms)
{
    for (int tries = 0; tries < 3; ++tries) {
        const LONG s1 = g_pub.seq;
        if (s1 & 1) { continue; }
        MemoryBarrier();
        const int k = g_pub.n < 0 ? 0 : (g_pub.n > kMaxPub ? kMaxPub : g_pub.n);
        memcpy(out, g_pub.it, sizeof(PubItem) * static_cast<size_t>(k));
        const ULONGLONG m = g_pub.ms;
        MemoryBarrier();
        if (g_pub.seq == s1) { *n = k; *ms = m; return true; }
    }
    return false;
}

// ---- counters (the totals line) ----
volatile LONG g_nGather = 0, g_nNoList = 0, g_nCand = 0;
LONG g_nTarget = 0, g_nLock = 0, g_nNoLockEnemy = 0, g_nFlight = 0, g_nTake = 0, g_nTakeRefused = 0, g_nCancel = 0;
LONG g_nSwap = 0, g_nRestore = 0, g_nNotRestored = 0, g_nReset = 0, g_nNoTwin = 0, g_nHlAlready = 0;
LONG g_nMiss[2] = {}, g_nUnlit[2] = {};   // squeezes that locked nothing / "nothing lit" episodes, per hand (0 RIGHT, 1 LEFT)
bool g_activitySinceTotals = false;

volatile LONG g_owns[2] = {};

// ---- per hand ----
struct GHand {
    gg::Machine m;
    // the lit item (its skin): set at Target, cleared by Exit
    void* lit = nullptr;
    int   litKind = -1;
    int   litId = -1;
    bool  litIdOk = false;
    bool  swapped = false;            // we set its _hl skin and owe the restore
    bool  alreadyHl = false;          // its skin was already an _hl one (a quest highlight) - left alone
    char  orig[64] = {};
    char  hl[72] = {};
    double probeMs = 0.0;
    // the locked / flying item
    void* held = nullptr;
    int   heldKind = -1;
    bool  takeAsked = false;
    // the tracking history (the pull and the steadiness)
    bool  havePrev = false;
    long long prevT = 0;
    unsigned long long prevEpoch = 0;
    float prevRef[3] = {};
    float prevHeadDist = 0.0f;
    float handSpeed = 99.0f;
    float toward = 0.0f;
    // the miss lines (trace 20261221_1440): the squeeze edge, the "nothing lit" episode
    float  gripWas = 0.0f;
    double unlitSinceMs = -1.0;       // < 0 = not in an episode
    bool   unlitSaid = false;
};
GHand g_h[2];

Hand ControllerOf(int side) { return side == 0 ? kRightHand : kLeftHand; }

double NowMs()
{
    static LARGE_INTEGER s_f = {};
    if (!s_f.QuadPart) { QueryPerformanceFrequency(&s_f); }
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return static_cast<double>(q.QuadPart) * 1000.0 / static_cast<double>(s_f.QuadPart);
}

void Pulse(int side, float amp, int ms)
{
    if (RigTwoHandHaptic > 0.0f) { PulseController(ControllerOf(side), amp, ms); }
}

// Light obj on hand `side` (spec §5.3): the _hl twin of its CURRENT skin when the mesh has one. The identity is latched for the restore.
void Light(GHand& G, void* obj, int kind)
{
    G.lit = obj;
    G.litKind = kind;
    G.swapped = false;
    G.alreadyHl = false;
    G.orig[0] = G.hl[0] = 0;
    G.probeMs = NowMs();
    bool dying = false;
    G.litIdOk = LidHandObjIdentity(obj, &G.litId, &dying) && !dying;
    if (g_skinResolved != 1 || !G.litIdOk) { return; }
    if (!SafeSkinName(obj, G.orig, sizeof(G.orig))) { G.orig[0] = 0; return; }
    if (EndsWithHl(G.orig)) { G.alreadyHl = true; ++g_nHlAlready; return; }
    sprintf_s(G.hl, "%s_hl", G.orig);
    bool exists = false;
    if (!SafeSkinExists(obj, G.hl, &exists) || !exists) { ++g_nNoTwin; return; }
    if (SafeSetSkin(obj, G.hl)) {
        G.swapped = true;
        ++g_nSwap;
    }
}

// THE ONE EXIT (plan Review Focus 4): every way a lit item stops being lit comes here; the skin is restored exactly once, and only onto
// the same live object (its id unchanged, not dying) - a gone object is never written.
void Exit(int side, const char* why)
{
    GHand& G = g_h[side];
    if (!G.lit) { return; }
    if (G.swapped) {
        int id = -1;
        bool dying = false;
        const bool same = G.litIdOk && LidHandObjIdentity(G.lit, &id, &dying) && id == G.litId && !dying;
        if (same && SafeSetSkin(G.lit, G.orig)) {
            ++g_nRestore;
        } else {
            ++g_nNotRestored;
            static LONG s_n = 0;
            if (++s_n <= 8) {
                // [PROBE: GGLOVE] gate=gravity_gloves  site=HEADSET  log-only=no
                LOG("gravglove: [GGLOVE] SKIN NOT RESTORED %s hand: item %p (%s) - %s; nothing written to it (%ld of 8)", kSide[side],
                    G.lit, why, same ? "the restore call faulted" : "it is no longer the same live object", s_n);
            }
        }
    }
    G.lit = nullptr;
    G.swapped = false;
    G.alreadyHl = false;
    g_activitySinceTotals = true;
}

// The hand is free for the gloves (spec §7 item 6, plan Task 1 + rulings): no item / lid / fuse / switch in it (LidHandCarrying), not
// holding a body, the player not grabbed, no throw hold, no menu / calibration screen; RIGHT empty or fists; LEFT not wielding and the
// right hand's item not a two-handed kind (a firearm / bow uses the left hand).
// Returns why the hand is NOT free, nullptr = free (trace 20261221_1440: the same tests in the same order, now named for the miss lines).
const char* HandBusyWhy(int side)
{
    if (LidHandCarrying(side)) { return "the hand holds an item / lid / fuse / switch"; }
    if (BodyGrabHandActive(side == 0 ? 1 : 0)) { return "the hand holds a body"; }
    if (BreakoutPlayerGrabbed()) { return "a zombie has grabbed the player"; }
    if (WeaponHoldArmed()) { return "the throw hold is armed (3 s after a throw)"; }
    if (OverlayVisible()) { return "the menu is open"; }
    if (CalibScreenActive()) { return "the calibration screen is open"; }
    const int rk = RightHandItemKind(nullptr);
    if (side == 0) {
        if (rk == 0 || RigHeldFists(0)) { return nullptr; }
        return rk < 0 ? "the right hand's item is not known yet" : "the right hand holds a weapon";
    }
    if (WeaponHandLeft()) { return "the left hand wields a weapon"; }
    if (rk == 0 || rk == 1) { return nullptr; }
    return rk < 0 ? "the right hand's item is not known yet" : "the right hand holds a gun / bow (it uses the left hand)";
}

bool ClimbOwns(int side)
{
    return ClimbOwnsArms() || (ClimbInputOwnedMask() & (side == 0 ? 2u : 1u)) != 0;
}

// q (x, y, z, w) rotates v
void Rotate(const XrQuaternionf& q, const float v[3], float out[3])
{
    const float tx = 2.0f * (q.y * v[2] - q.z * v[1]);
    const float ty = 2.0f * (q.z * v[0] - q.x * v[2]);
    const float tz = 2.0f * (q.x * v[1] - q.y * v[0]);
    out[0] = v[0] + q.w * tx + (q.y * tz - q.z * ty);
    out[1] = v[1] + q.w * ty + (q.z * tx - q.x * tz);
    out[2] = v[2] + q.w * tz + (q.x * ty - q.y * tx);
}

// The hand's speed (tracking reference - locomotion and turning out) and its closing speed on the head (hand - head in the same app space)
// from the latest tracking frame; untracked -> not steady, no pull.
void TrackHands()
{
    ControllerTrackingFrame f{};
    const bool have = GetControllerTrackingFrame(f) && f.headLocated && f.allowed;
    constexpr XrSpaceLocationFlags req = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
    for (int side = 0; side < 2; ++side) {
        GHand& G = g_h[side];
        const ControllerGripSample& g = f.grip[ControllerOf(side)];
        const bool tracked = have && g.located && (g.flags & req) == req && g.displayTime == f.displayTime;
        if (!tracked) {
            G.havePrev = false;
            G.handSpeed = 99.0f;
            G.toward = 0.0f;
            continue;
        }
        const float app[3] = { g.pose.position.x, g.pose.position.y, g.pose.position.z };
        const float head[3] = { f.headPose.position.x, f.headPose.position.y, f.headPose.position.z };
        const float dh[3] = { app[0] - head[0], app[1] - head[1], app[2] - head[2] };
        const float hd = std::sqrt(dh[0] * dh[0] + dh[1] * dh[1] + dh[2] * dh[2]);
        float ref[3];
        Rotate(f.appSpaceInReference.orientation, app, ref);
        ref[0] += f.appSpaceInReference.position.x;
        ref[1] += f.appSpaceInReference.position.y;
        ref[2] += f.appSpaceInReference.position.z;
        const long long t = static_cast<long long>(f.displayTime);
        if (G.havePrev && G.prevEpoch == f.originEpoch && t > G.prevT) {
            const double dt = static_cast<double>(t - G.prevT) * 1e-9;
            if (dt > 0.002 && dt < 0.1) {
                const float dx = ref[0] - G.prevRef[0], dy = ref[1] - G.prevRef[1], dz = ref[2] - G.prevRef[2];
                G.handSpeed = static_cast<float>(std::sqrt(dx * dx + dy * dy + dz * dz) / dt);
                G.toward = static_cast<float>((G.prevHeadDist - hd) / dt);
            }
        } else if (G.havePrev && t == G.prevT) {
            continue;   // the same frame as last tick: keep the last speeds
        }
        G.havePrev = true;
        G.prevT = t;
        G.prevEpoch = f.originEpoch;
        memcpy(G.prevRef, ref, sizeof(ref));
        G.prevHeadDist = hd;
    }
}

void Totals(const char* when)
{
    static LONG s_n = 0;
    if (++s_n > 200) { return; }
    // [PROBE: GGLOVE] gate=gravity_gloves  site=HEADSET  log-only=no
    LOG("gravglove: [GGLOVE] TOTALS (%s) | targets %ld, locks %ld (no lock - enemy %ld), flights %ld, takes %ld (refused %ld), cancels %ld | "
        "skin swaps %ld, restores %ld, not restored (object gone) %ld, reset by the game %ld | no _hl twin %ld, already _hl %ld | gathers "
        "%ld (no list %ld), candidates last %ld | squeezes that locked nothing RIGHT %ld LEFT %ld, nothing-lit episodes RIGHT %ld LEFT %ld",
        when, g_nTarget, g_nLock, g_nNoLockEnemy, g_nFlight, g_nTake, g_nTakeRefused, g_nCancel,
        g_nSwap, g_nRestore, g_nNotRestored, g_nReset, g_nNoTwin, g_nHlAlready, g_nGather, g_nNoList, g_nCand, g_nMiss[0], g_nMiss[1],
        g_nUnlit[0], g_nUnlit[1]);
}

}  // namespace

bool GravGloveGatherDue()
{
    if (!GravityGloves) { return false; }
    if (!LidByHand) {
        static LONG s_said = 0;
        if (InterlockedExchange(&s_said, 1) == 0) {
            // [PROBE: GGLOVE] gate=gravity_gloves  site=HEADSET  log-only=no
            LOG("gravglove: [GGLOVE] REFUSED - gravity_gloves=1 but lid_by_hand=0: the take, the flight and every let-go are lid by hand's; "
                "the gloves do nothing this session");
        }
        return false;
    }
    const LONG64 now = static_cast<LONG64>(GetTickCount64());
    const LONG64 last = g_lastGatherMs;
    if (now - last < static_cast<LONG64>(kGatherEveryMs)) { return false; }
    return InterlockedCompareExchange64(&g_lastGatherMs, now, last) == last;
}

void GravGloveOnNearby(void* player, void* const* data, unsigned count, const char* noListWhy)
{
    if (!GravityGloves || !TryAcquireSRWLockExclusive(&g_pubLock)) { return; }
    PubItem tmp[kMaxPub];
    int n = 0;
    int kinds[4] = {};
    if (data) {
        for (unsigned i = 0; i < count && n < kMaxPub; ++i) {
            void* obj = data[i];
            if (!obj) { continue; }
            const int k = LidHandGloveClassify(obj, player, tmp[n].box);
            if (k < 0) { continue; }
            tmp[n].obj = obj;
            tmp[n].kind = k;
            if (k < 4) { ++kinds[k]; }
            ++n;
        }
    }
    InterlockedIncrement(&g_pub.seq);   // odd: writing
    memcpy(g_pub.it, tmp, sizeof(PubItem) * static_cast<size_t>(n));
    g_pub.n = n;
    g_pub.ms = data ? GetTickCount64() : 0;   // no list -> the game thread treats it as empty at once
    InterlockedIncrement(&g_pub.seq);   // even: done
    ReleaseSRWLockExclusive(&g_pubLock);
    if (data) {
        const LONG g = InterlockedIncrement(&g_nGather);
        InterlockedExchange(&g_nCand, n);
        if (g == 1) {
            // [PROBE: GGLOVE] gate=gravity_gloves  site=HEADSET  log-only=no
            LOG("gravglove: [GGLOVE] FIRST gather (logged unconditionally): %u triggers from the game's gather (no look cone) -> %d glove "
                "pickup(s): %d chest item(s), %d spawner(s), %d dropped item(s) | thread %lu", count, n, kinds[0], kinds[1], kinds[2],
                GetCurrentThreadId());
        }
    } else {
        if (InterlockedIncrement(&g_nNoList) == 1) {
            // [PROBE: GGLOVE] gate=gravity_gloves  site=HEADSET  log-only=no
            LOG("gravglove: [GGLOVE] FIRST gather REFUSED (logged unconditionally): %s - no candidates this time (counted on the totals "
                "line)", noListWhy && *noListWhy ? noListWhy : "(no reason given)");
        }
    }
}

bool GravGloveOwns(int side)
{
    return side >= 0 && side <= 1 && g_owns[side] != 0;
}

void GravGloveTick()
{
    static bool s_on = false;
    if (!GravityGloves) {
        if (s_on) {   // switched off live: restore what is lit, forget every hand - once
            s_on = false;
            for (int side = 0; side < 2; ++side) {
                if (g_h[side].lit) { Exit(side, "gravity_gloves switched off"); }
                g_h[side] = GHand{};
                InterlockedExchange(&g_owns[side], 0);
            }
        }
        return;
    }
    s_on = true;
    ResolveSkin();
    static bool s_ready = false;
    if (!s_ready) {
        s_ready = true;
        // [PROBE: GGLOVE] gate=gravity_gloves  site=HEADSET  log-only=no
        LOG("gravglove: [GGLOVE] READY - gravity_gloves=1, lid_by_hand=1 | glow: %s%s | enemy rule: %s | aim = the controller's pointer (no pointer "
            "pose: the palm blended %.2f with the eye -> hand line), %.0f deg cone, a lit item held to %.0f deg (another takes over %.0f deg nearer) | steady below %.2f m/s to light a "
            "new item, pull %.2f m/s toward the head within %.0f ms, flight %.0f ms, no pull with an enemy inside %.2f m | pulses %s",
            g_skinResolved == 1 ? "the item's _hl skin (engine skin exports resolved)" : "*** OFF - missing export ",
            g_skinResolved == 1 ? "" : (g_skinMissing ? g_skinMissing : "?"),
            HandCollision ? "ON (the hand collision's tracked enemies)" : "*** OFF - hand_collision=0, enemies are not seen ***",
            static_cast<double>(kParams.reachWeight), static_cast<double>(kParams.maxAngleDeg), static_cast<double>(kParams.stayAngleDeg),
            static_cast<double>(kParams.switchDeg), static_cast<double>(kParams.maxHandSpeed), static_cast<double>(kParams.pullSpeed),
            kParams.pullWindowMs, kParams.flightMs, static_cast<double>(kParams.enemyM),
            RigTwoHandHaptic > 0.0f ? "on" : "OFF (rig_two_hand_haptic=0)");
    }
    PubItem pub[kMaxPub];
    int np = 0;
    ULONGLONG pubMs = 0;
    if (!ReadPub(pub, &np, &pubMs) || !pubMs || GetTickCount64() - pubMs > kStaleMs) { np = 0; }
    TrackHands();
    float enemyM = std::numeric_limits<float>::infinity();
    {
        float m = 0.0f;
        if (HandCollisionNearestEnemyM(&m)) { enemyM = m; }
    }
    const double now = NowMs();
    // the eye for the aim's reach line (trace 20261221_1440): the rendered view's translation, game world - the same frame as the grip
    // (INV-279). Stale / none -> the palm alone. COST: one seqlock read per tick for both hands.
    float vm[12] = {};
    unsigned vAge = 0;
    const bool haveEye = CamHookGetRenderedViewMatrix(vm, &vAge);
    const float eye[3] = { vm[3], vm[7], vm[11] };
    for (int side = 0; side < 2; ++side) {
        GHand& G = g_h[side];
        GHand& O = g_h[1 - side];
        const gg::State before = G.m.state();
        // ---- the palm ray (game world) ----
        float gp[3], gc[9];
        long long gq = 0;
        const bool havePalm = RigGripWorldRead(side, gp, gc, &gq);
        const float sgn = side == 1 ? 1.0f : -1.0f;
        float palm[3] = { sgn * gc[0], sgn * gc[3], sgn * gc[6] };
        if (havePalm) {
            const float pl = std::sqrt(palm[0] * palm[0] + palm[1] * palm[1] + palm[2] * palm[2]);
            if (pl > 1e-4f) { for (float& c : palm) { c /= pl; } }
            static bool s_first[2] = {};
            if (!s_first[side]) {
                s_first[side] = true;
                // [PROBE: GGLOVE] gate=gravity_gloves  site=HEADSET  log-only=no
                LOG("gravglove: [GGLOVE] FIRST palm sample %s hand (logged unconditionally): grip (%.2f %.2f %.2f), palm-out ray (%.2f %.2f "
                    "%.2f) = %s grip +X column", kSide[side], gp[0], gp[1], gp[2], palm[0], palm[1], palm[2], side == 1 ? "the" : "minus the");
            }
        }
        // ---- the aim (trace 20261221_1455; Jay: "aim with the controller like the menu laser"): the controller's POINTER - the selection
        // wheel / grapple pose (left lean removed) - carried into game world by the yaw of the rig's own grip rotation. No pointer: the
        // palm (blended with the eye -> hand line by reachWeight, 0 now = the palm alone), as before. ----
        float aim[3] = { palm[0], palm[1], palm[2] };
        bool pointerAim = false;
        if (havePalm) {
            XrPosef gpz{}, apz{};
            if (GetControllerGripPoseSteady(ControllerOf(side), gpz) && GetControllerPointerPoseSteady(ControllerOf(side), apz)) {
                const float gq[4] = { gpz.orientation.x, gpz.orientation.y, gpz.orientation.z, gpz.orientation.w };
                const float aq[4] = { apz.orientation.x, apz.orientation.y, apz.orientation.z, apz.orientation.w };
                pointerAim = gg::PointerWorld(gc, gq, aq, aim);
            }
            if (!pointerAim) {
                aim[0] = palm[0]; aim[1] = palm[1]; aim[2] = palm[2];
                gg::AimDir(palm, gp, haveEye ? eye : nullptr, kParams.reachWeight, aim);
            }
            static bool s_firstPtr[2] = {};
            if (!s_firstPtr[side]) {
                s_firstPtr[side] = true;
                // [PROBE: GGLOVE] gate=gravity_gloves  site=HEADSET  log-only=yes
                LOG("gravglove: [GGLOVE] FIRST aim sample %s hand (logged unconditionally): %s aim (%.2f %.2f %.2f), %.1f deg from the palm-out ray",
                    kSide[side], pointerAim ? "the controller POINTER" : "*** NO POINTER POSE - the palm ***", aim[0], aim[1], aim[2],
                    static_cast<double>(gg::AngleDeg(aim, palm)));
            }
        }
        // ---- the pick: nearest the aim within the cone, the lit item kept (PickHeld), re-checked by lidhand's item filter ----
        void* pickObj = nullptr;
        int pickKind = -1;
        if (havePalm && np > 0) {
            gg::Cand c[kMaxPub];
            int idx[kMaxPub];
            int nc = 0;
            for (int i = 0; i < np; ++i) {
                const float* b = pub[i].box;
                const float v[3] = { 0.5f * (b[0] + b[3]) - gp[0], 0.5f * (b[1] + b[4]) - gp[1], 0.5f * (b[2] + b[5]) - gp[2] };
                const float d = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                if (!(d > 0.05f)) { continue; }
                c[nc].id = pub[i].obj;
                c[nc].dir[0] = v[0] / d; c[nc].dir[1] = v[1] / d; c[nc].dir[2] = v[2] / d;
                c[nc].dist = d;
                c[nc].hasHl = false;
                idx[nc] = i;
                ++nc;
            }
            // the lit item is kept only while this hand shows it (Target); a lock / flight holds its own item
            const void* cur = G.m.state() == gg::State::Target ? G.m.target() : nullptr;
            for (int t = 0; t < kPickTries; ++t) {
                const int b = t == 0 ? gg::PickHeld(aim, c, nc, cur, kParams.maxAngleDeg, kParams.stayAngleDeg, kParams.switchDeg)
                                     : gg::PickBest(aim, c, nc, kParams.maxAngleDeg);
                if (b < 0) { break; }
                if (LidHandGloveEligible(pub[idx[b]].obj, pub[idx[b]].kind)) {
                    pickObj = pub[idx[b]].obj;
                    pickKind = pub[idx[b]].kind;
                    break;
                }
                c[b].dir[0] = c[b].dir[1] = c[b].dir[2] = 0.0f;   // refused: 90 deg off - out of every cone for the next try
            }
        }
        // ---- the inputs ----
        float grip = 0.0f;
        if (!GetControllerSqueeze(ControllerOf(side), grip)) { grip = 0.0f; }
        gg::In in{};
        in.tMs = now;
        in.grip = grip;
        in.handSpeed = havePalm ? G.handSpeed : 99.0f;
        in.speedTowardHead = G.toward;
        const char* busyWhy = HandBusyWhy(side);
        in.handFree = busyWhy == nullptr;
        in.climbOwns = ClimbOwns(side);
        in.inReachTake = LidHandHandInZone(side);
        in.pickId = pickObj;
        in.enemyM = enemyM;
        const gg::State os = O.m.state();
        in.otherHandOwnsPick = pickObj && os != gg::State::Idle && O.m.target() == pickObj;
        // a squeeze toward the item the OTHER hand only shows (lit, not locked / flying) takes it (trace 20261221_1437; Jay: "Yes, let the
        // squeezing hand take it from the other"). The other hand's glow goes out through the one exit, then this hand locks it.
        if (in.otherHandOwnsPick && os == gg::State::Target && (before == gg::State::Idle || before == gg::State::Target) &&
            G.gripWas < mthrow::kGripPress && grip >= mthrow::kGripPress && in.handFree && !in.climbOwns && !in.inReachTake &&
            !(enemyM < kParams.enemyM)) {
            Exit(1 - side, "the other hand squeezed for it");
            O.m.Drop();
            in.otherHandOwnsPick = false;
            in.takeFromOther = true;
        }
        int takeResult = 0;
        const char* takeWhy = "";
        if (before == gg::State::Locked) {
            int id = -1;
            bool dying = false;
            in.targetAlive = G.held && G.litIdOk && LidHandObjIdentity(G.held, &id, &dying) && id == G.litId && !dying &&
                             LidHandGloveEligible(G.held, G.heldKind);
        } else if (before == gg::State::Flight) {
            takeResult = G.takeAsked ? LidHandGloveResult(side, &takeWhy) : 0;
            in.targetAlive = takeResult != -1 && LidHandCarriedItem(side) == G.held;
        } else {
            in.targetAlive = pickObj != nullptr;
        }
        const gg::Out o = G.m.Step(kParams, in);
        // ---- the miss counts (trace 20261221_1440), on TOTALS: a squeeze that locked nothing, an open free hand with nothing lit. Their
        //      per-event NO LOCK / NOTHING LIT lines were cut for 1.2.5 (trace 20261221_1640). ----
        {
            const bool edge = G.gripWas < mthrow::kGripPress && grip >= mthrow::kGripPress;
            if (edge && !o.lockedNow && before != gg::State::Locked && before != gg::State::Flight) {
                ++g_nMiss[side];
                g_activitySinceTotals = true;
            }
            const bool open = grip < mthrow::kGripRelease;
            if (open && o.s == gg::State::Idle && havePalm && np > 0 && in.handFree && !in.climbOwns && !in.inReachTake) {
                if (G.unlitSinceMs < 0.0) { G.unlitSinceMs = now; }
                if (!G.unlitSaid && now - G.unlitSinceMs >= kNothingLitMs) {
                    G.unlitSaid = true;
                    ++g_nUnlit[side];
                    g_activitySinceTotals = true;
                }
            } else {
                G.unlitSinceMs = -1.0;
                G.unlitSaid = false;
            }
            G.gripWas = grip;
        }
        // ---- the take's outcome (asked last tick) ----
        if (takeResult == 1) {
            ++g_nTake;   // (the per-event TAKE ok line cut for 1.2.5, trace 20261221_1640 - counted on TOTALS)
            G.takeAsked = false;
        } else if (takeResult == -1) {
            ++g_nTakeRefused;
            static LONG s_n = 0;
            if (++s_n <= kLineCap) {
                // [PROBE: GGLOVE] gate=gravity_gloves  site=HEADSET  log-only=no
                LOG("gravglove: [GGLOVE] TAKE refused %s hand: item %p - %s; it stays where it lay (%ld of %ld)", kSide[side], G.held,
                    takeWhy, s_n, kLineCap);
            }
            G.takeAsked = false;
        }
        // ---- the flight start: restore the skin (on take), then hand the item to lidhand's take this tick ----
        if (o.startFlight) {
            Exit(side, "taken");
            ++g_nFlight;
            const bool asked = LidHandGloveTake(side, G.held, G.heldKind, kParams.flightMs);
            G.takeAsked = asked;
            // (the per-event FLIGHT start line cut for 1.2.5, trace 20261221_1640 - counted on TOTALS; a refused hand-off on "refused")
            if (!asked) { ++g_nTakeRefused; }
        }
        // ---- the lock ----
        if (o.lockedNow) {
            ++g_nLock;
            G.held = const_cast<void*>(o.target);
            // a taken item is not lit on this hand yet at the lock (it lights below): its kind comes from the pick (trace 20261221_1437)
            G.heldKind = G.lit == o.target ? G.litKind : (pickObj == o.target ? pickKind : -1);
            Pulse(side, kPulseLockAmp, kPulseLockMs);
            // (the per-event LOCK line cut for 1.2.5, trace 20261221_1640 - counted on TOTALS)
        }
        // ---- no lock: an enemy (the squeeze is spent) ----
        if (before == gg::State::Target && o.s == gg::State::Idle && grip >= 0.5f && in.handFree && in.targetAlive &&
            enemyM < kParams.enemyM) {
            ++g_nNoLockEnemy;
            static LONG s_n = 0;
            if (++s_n <= kLineCap) {
                // [PROBE: GGLOVE] gate=gravity_gloves  site=HEADSET  log-only=no
                LOG("gravglove: [GGLOVE] CANCEL enemy - %s hand's squeeze did not lock: an enemy %.2f m away (inside %.2f m) (%ld of %ld)",
                    kSide[side], static_cast<double>(enemyM), static_cast<double>(kParams.enemyM), s_n, kLineCap);
            }
        }
        // (the PULL HELD line - an enemy inside the no-pull distance while locked - cut for 1.2.5, trace 20261221_1640)
        // ---- cancel ----
        if (o.cancel) {
            ++g_nCancel;
            const char* why = before == gg::State::Flight
                ? (grip < 0.4f ? "the grip opened mid-flight (lid by hand's let-go decides where it goes)"
                               : takeResult == -1 ? "the take was refused" : "the item left the hand mid-flight")
                : grip < 0.4f ? "the grip opened"
                : in.climbOwns ? "climbing took the hand"
                : !in.handFree ? "the hand is no longer free (a weapon / an item / a body / a menu)"
                : "the item is gone or no longer takeable";
            Exit(side, why);   // (the per-event CANCEL line cut for 1.2.5, trace 20261221_1640 - counted on TOTALS)
            G.held = nullptr;
            G.takeAsked = false;
        }
        if (o.s == gg::State::Done) { G.held = nullptr; }
        // ---- the lit item follows the machine: lit while Target / Locked ----
        void* const want = (o.s == gg::State::Target || o.s == gg::State::Locked) ? const_cast<void*>(o.target) : nullptr;
        if (G.lit != want) {
            if (G.lit) { Exit(side, want ? "the palm moved to another item" : "the palm moved off it"); }
            if (want) {
                Light(G, want, pickObj == want ? pickKind : G.litKind);
                ++g_nTarget;
                g_activitySinceTotals = true;
                Pulse(side, kPulseTargetAmp, kPulseTargetMs);
                // (the per-event TARGET line cut for 1.2.5, trace 20261221_1640 - counted on TOTALS)
            }
        }
        // ---- the skin probe while lit: has the game set another skin? ----
        if (G.lit && G.swapped && now - G.probeMs >= kSkinProbeMs) {
            G.probeMs = now;
            char cur[72] = {};
            int id = -1;
            bool dying = false;
            if (LidHandObjIdentity(G.lit, &id, &dying) && id == G.litId && !dying && SafeSkinName(G.lit, cur, sizeof(cur)) &&
                _stricmp(cur, G.hl) != 0) {
                ++g_nReset;
                G.swapped = false;   // the game's skin stands - never overwritten by our restore
                static LONG s_n = 0;
                if (++s_n <= 8) {
                    // [PROBE: GGLOVE] gate=gravity_gloves  site=HEADSET  log-only=no
                    LOG("gravglove: [GGLOVE] SKIN RESET BY GAME %s hand: item %p skin now '%s' (we set '%s') - left as the game set it (%ld of "
                        "8)", kSide[side], G.lit, cur, G.hl, s_n);
                }
            }
        }
        InterlockedExchange(&g_owns[side], o.s == gg::State::Target || o.s == gg::State::Locked || o.s == gg::State::Flight ? 1 : 0);
    }
    // the totals at rest (BETA compiles periodic lines out - this one is event-driven): both hands idle after something happened
    if (g_activitySinceTotals && g_h[0].m.state() == gg::State::Idle && g_h[1].m.state() == gg::State::Idle && !g_h[0].lit &&
        !g_h[1].lit) {
        g_activitySinceTotals = false;
        Totals("both hands at rest");
    }
}

}  // namespace dlvr
