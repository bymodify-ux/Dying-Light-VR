// weaponbody.cpp - W1 + S1: every held weapon is solid (weaponbody.h). On bodies: weaponbody_logic.h; on the world: weaponworld_logic.h.
// ONE SHAPE per weapon for both: a melee weapon's oh_ boxes and its shaft, a gun's hull (gun_hulls_table.inc), else its model's element boxes.
//
// ORDER. This runs in PhysWorldTick, just before the arm solve that draws its result. The enemy shapes and the drawn hand it reads are the
// last update's, so both are carried one update on (their own motion over the last one): the stop is solved for the pose that will be seen.
// THE PIN. The hand is pinned by position only (kPinShaft: boneblend keeps the controller's rotation). With a grip-pose pin the rotation
// read back through RigGripWorldRead is the pinned one, so a hand held for longer than an update would never turn again.
#include "weaponbody.h"
#include "weaponbody_logic.h"
#include "weaponworld_logic.h"
#include "weaponcut_logic.h"

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "balance_logic.h" // W4: a gun as a club
#include "bladeline_logic.h"
#include "bladeline_table.inc"   // the weapons' oh_ boxes by mesh
#include "gun_hulls.h"     // the guns' boxes by mesh
#include "bodycombat.h"    // FistState
#include "xray.h"          // XrayStrike
#include "xray_logic.h"
#include "bodygrab.h"      // BodyGrabAisNear, BodyGrabRagdollHitboxes, BodyGrabObjectId / Alive
#include "boneblend.h"     // HeldItemElementWorld, ItemMeshName
#include "controllers.h"   // PulseController
#include "lidhand.h"       // LidObjWorld
#include "lodge_logic.h"   // PullN
#include "handcoll.h"      // HandCollisionEnemyBodies - the live bodies' shapes
#include "physattach.h"    // PhysTipRows
#include "physbody.h"      // BodySkinRead - the skin under the hitbox
#include "physdmg.h"       // PhysDmgProfileOfMesh - the weapon's mass
#include "heavyprop.h"     // HeavyPropStrike - a blow on a frozen or fixed prop
#include "heavyprop_logic.h"   // StrikeImpulse, ToolMassKg
#include "physworld.h"     // PhysHapticScale
#include "propguard.h"     // PropGuardWrote
#include "propguard_logic.h"
#include "playerbody.h"    // PlayerBodyShapes
#include "pushgrab.h"      // PushGrabStagger, PushGrabArmMps
#include "regrip.h"        // WeaponHandHold
#include "stabstick.h"     // StabStickLodged
#include "tip_logic.h"
#include "twohand_logic.h" // twohand::NormMesh
#include "costw.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {

using wbody::Len;
using wbody::Sub;

constexpr int kRagdollBone = 100;        // a ragdoll's body n is "bone" 100 + n, but the first kBodyBones are the standing shapes' own bones:
constexpr int kBodyBones = 14;           // ragdoll_ai.phx lists them in that order, so a contact goes on when the enemy falls
constexpr ULONGLONG kKeepShapesMs = 400; // between the standing shapes and the ragdoll's: the last ones stay
constexpr float kPressNPerM = 600.0f, kPressMaxN = 250.0f;   // the arm on a loose prop that is too heavy to be knocked away
constexpr float kPinMinM = 0.002f;       // physworld's own threshold
constexpr ULONGLONG kEntryMs = 200;      // how long a thrust may be in before the stab rule has taken it; then it is let out
constexpr ULONGLONG kContactGapMs = 150; // no touch for this long = the contact is over
// the lean: a held-back weapon is a spring between the real hand and the drawn one. 400 N/m: 0.30 m = 120 N, a hard shove with one arm.
constexpr float kLeanNPerM = 400.0f, kLeanStaggerN = 120.0f;
constexpr ULONGLONG kLeanMs = 350, kLeanCoolMs = 2500;

// ---- the bodies, gathered once per update for both hands ----
struct Seen { int id, bone, k; float a[3], b[3], ea[3], eb[3], r; ULONGLONG at; };   // a b = as read (at), ea eb = carried one update on
constexpr int kMaxSeen = 320;
Seen g_seen[2][kMaxSeen];
int g_nSeen[2] = {}, g_side = 0;
wbody::ShapeIndex<kMaxSeen> g_seenIx[2];   // PERF-W: the last update's shape of the same name without looking through all of them
wbody::Shape g_all[kMaxSeen + 64];
int g_nAll = 0;
struct Who { int id; void* ai; bool live, heavy; };
Who g_who[20];
int g_nWho = 0;
void* g_near[12];
int g_nearId[12], g_nNear = 0;
ULONGLONG g_nearAt = 0;
LONGLONG g_gatherQpc = 0, g_qpf = 0;

LONGLONG Qpc() { LARGE_INTEGER q; QueryPerformanceCounter(&q); if (!g_qpf) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); g_qpf = f.QuadPart; } return q.QuadPart; }

// one read shape -> the list, carried on by its own motion of the last update (k tells a body's shapes on one bone apart)
void Add(int id, int bone, int k, const float a[3], const float b[3], float r, ULONGLONG at)
{
    const int now = g_side, was = 1 - g_side;
    if (g_nSeen[now] >= kMaxSeen || !wbody::Fin(a, 3) || !wbody::Fin(b, 3) || !(r > 0.0f) || r > 0.6f) { return; }
    g_seenIx[now].Put(g_nSeen[now], id, bone, k);
    Seen& s = g_seen[now][g_nSeen[now]++];
    s.id = id; s.bone = bone; s.k = k; s.r = r; s.at = at;
    for (int i = 0; i < 3; ++i) { s.a[i] = s.ea[i] = a[i]; s.b[i] = s.eb[i] = b[i]; }
    wbody::Shape& x = g_all[g_nAll++];
    x = wbody::Shape{};
    x.id = id; x.bone = bone; x.r = r; x.fresh = true;
    const Seen* p = nullptr;
    for (int i = g_seenIx[was].First(id, bone, k); i >= 0 && !p; i = g_seenIx[was].next[i]) { const Seen& q = g_seen[was][i]; if (q.id == id && q.bone == bone && q.k == k) { p = &q; } }
    if (p) {
        float da[3], db[3];
        Sub(a, p->a, da); Sub(b, p->b, db);
        if (Len(da) < 0.3f && Len(db) < 0.3f) {
            const float m = std::fmax(Len(da), Len(db)), c = m > 0.10f ? 0.10f / m : 1.0f;
            for (int i = 0; i < 3; ++i) { s.ea[i] = a[i] + da[i] * c; s.eb[i] = b[i] + db[i] * c; x.a0[i] = p->ea[i]; x.b0[i] = p->eb[i]; }
            x.fresh = false;
        }
    }
    for (int i = 0; i < 3; ++i) { x.a[i] = s.ea[i]; x.b[i] = s.eb[i]; if (x.fresh) { x.a0[i] = x.a[i]; x.b0[i] = x.b[i]; } }
}
void QuatRot(const float q[4], const float v[3], float o[3]) { wbody::Rot(q, v, o); }

void Gather(const float at[3], ULONGLONG now)
{
    COSTW("BodyGather");
    const LONGLONG q = Qpc();
    if (g_gatherQpc && (q - g_gatherQpc) * 1000 < 2 * g_qpf) { return; }   // the other hand's call of the same update
    if ((q - g_gatherQpc) * 1000 > 200 * g_qpf) { g_nSeen[0] = g_nSeen[1] = 0; g_seenIx[0].Clear(); g_seenIx[1].Clear(); }
    g_gatherQpc = q;
    g_side = 1 - g_side;
    g_nSeen[g_side] = 0;
    g_seenIx[g_side].Clear();
    g_nAll = g_nWho = 0;
    static EnemyBody s_e[8];
    static int s_slot[64];
    static bool s_slots = false;
    if (!s_slots) {
        s_slots = true;
        static const char* const kName[6] = { "pelvis", "spine1", "spine3", "head", "l_upperarm", "r_upperarm" };
        for (int b = 0; b < 64; ++b) {
            s_slot[b] = -1;
            const char* n = HandCollisionBoneName(b);
            for (int i = 0; i < 6 && n; ++i) { if (!std::strcmp(n, kName[i])) { s_slot[b] = i; } }
        }
    }
    const int ne = HandCollisionEnemyBodies(s_e, 8);
    for (int i = 0; i < ne; ++i) {
        const EnemyBody& e = s_e[i];
        int idx[6] = { -1, -1, -1, -1, -1, -1 };
        const int first = g_nAll;
        for (int k = 0; k < e.n; ++k) {
            const int at0 = g_nAll;
            Add(e.id, e.bone[k], 0, e.a[k], e.b[k], e.r[k], now);
            if (g_nAll > at0 && e.bone[k] >= 0 && e.bone[k] < 64 && s_slot[e.bone[k]] >= 0) { idx[s_slot[e.bone[k]]] = at0 - first; }
        }
        if (g_nAll > first) { g_nAll = first + wbody::AddLinks(idx, g_all + first, g_nAll - first, kMaxSeen + 64 - first); }
        if (g_nWho < 20) { g_who[g_nWho++] = Who{ e.id, e.ai, true, e.heavy }; }
    }
    // the fallen and the dead: hand collision lets go of them, their ragdoll has hitboxes
    // the last update's enemies that are not in this one's list: they may have fallen just now - look at once
    struct Was { int id; ULONGLONG at; bool again; } was[20];
    int nWas = 0;
    const int old = 1 - g_side;
    for (int i = 0; i < g_nSeen[old]; ++i) {
        int k = 0;
        while (k < nWas && was[k].id != g_seen[old][i].id) { ++k; }
        if (k == nWas && nWas < 20) { was[nWas++] = Was{ g_seen[old][i].id, g_seen[old][i].at, false }; }
    }
    bool lost = false;
    for (int k = 0; k < nWas; ++k) {
        for (int i = 0; i < g_nWho; ++i) { was[k].again = was[k].again || g_who[i].id == was[k].id; }
        bool known = was[k].again;
        for (int i = 0; i < g_nNear && !known; ++i) { known = g_near[i] && g_nearId[i] == was[k].id; }
        lost = lost || !known;
    }
    if (now - g_nearAt >= (lost ? 15u : 100u)) {
        g_nearAt = now;
        g_nNear = BodyGrabAisNear(at, 2.5f, g_near, 12);
        for (int i = 0; i < g_nNear; ++i) { if (!BodyGrabObjectId(g_near[i], &g_nearId[i])) { g_near[i] = nullptr; } }
    }
    for (int i = 0; i < g_nNear; ++i) {
        bool tracked = !g_near[i];
        for (int k = 0; k < ne && !tracked; ++k) { tracked = s_e[k].ai == g_near[i]; }
        if (tracked || !BodyGrabObjectAlive(g_near[i], g_nearId[i])) { continue; }
        BodyGrabHitbox hb[24];
        const int nh = BodyGrabRagdollHitboxes(g_near[i], hb, 24);
        int idx[6] = { -1, -1, -1, -1, -1, -1 }, seenOn[kBodyBones] = {};
        const int first = g_nAll;
        for (int k = 0; k < nh; ++k) {
            const BodyGrabHitbox& x = hb[k];
            float a[3] = { x.c[0], x.c[1], x.c[2] }, b[3] = { x.c[0], x.c[1], x.c[2] };
            float r = x.prm[0];
            if (x.shape == 2) {                    // a capsule: r + the cylinder's length along its Z
                const float z[3] = { 0.0f, 0.0f, x.prm[1] * 0.5f };
                float o[3];
                QuatRot(x.q, z, o);
                for (int j = 0; j < 3; ++j) { a[j] -= o[j]; b[j] += o[j]; }
            } else if (x.shape != 1) {             // a box, as physworld's shove takes it
                r = 0.5f * std::fmin(x.prm[0], std::fmin(x.prm[1], x.prm[2])) + 0.02f;
            }
            const bool own = x.body >= 0 && x.body < kBodyBones;   // the same bone's standing shape before: one contact
            const int at0 = g_nAll;
            Add(g_nearId[i], own ? x.body : kRagdollBone + x.body, own ? seenOn[x.body]++ : k, a, b, r, now);
            if (g_nAll > at0 && x.body >= 0 && x.body < 6 && idx[x.body] < 0) { idx[x.body] = at0 - first; }
        }
        if (g_nAll > first) { g_nAll = first + wbody::AddLinks(idx, g_all + first, g_nAll - first, kMaxSeen + 64 - first); }
        if (nh > 0 && g_nWho < 20) { g_who[g_nWho++] = Who{ g_nearId[i], g_near[i], false, false }; }
        // standing shapes gone, no ragdoll yet: the last ones stay where they were for a moment
        for (int k = 0; k < nWas && nh <= 0; ++k) {
            if (was[k].id != g_nearId[i] || was[k].again || now - was[k].at > kKeepShapesMs) { continue; }
            for (int j = 0; j < g_nSeen[old]; ++j) { const Seen x = g_seen[old][j]; if (x.id == was[k].id) { Add(x.id, x.bone, x.k, x.a, x.b, x.r, x.at); } }
            if (g_nWho < 20) { g_who[g_nWho++] = Who{ g_nearId[i], g_near[i], false, false }; }
        }
    }
    // the player's own body is not among them: nothing cuts, pierces or bites there (OwnBody below)
}
const Who* WhoIs(int id) { for (int i = 0; i < g_nWho; ++i) { if (g_who[i].id == id) { return &g_who[i]; } } return nullptr; }
void BoneText(int bone, char* out, size_t n)
{
    if (bone >= kRagdollBone) { std::snprintf(out, n, "ragdoll body %d", bone - kRagdollBone); }
    else { std::snprintf(out, n, "%s", HandCollisionBoneName(bone)); }
}

// ---- per hand ----
struct HandW {
    // the weapon
    uintptr_t model, lastModel;   // lastModel: the item last built, also while its mesh is being read again
    bool  ghost;               // L4: drawn inside something: solid to nothing until it is out
    ULONGLONG ghostAt;
    char  mesh[64];
    wbody::Cap cap[wbody::kMaxCaps];
    int   nc;
    float reach, kg;
    balance::Body bal;         // W4: its weight and balance, in the Holder's frame
    ULONGLONG clubAt;          // the last blow with it: no shove on top
    wbody::State own;          // on the player's own body
    bool  ownClear, ownOn;     // it has stood clear of it since it was drawn / left a holster
    wbody::Shape ownWas[5];
    int   nOwn;
    wworld::Shape shape;       // the same capsules as sweep points and lines, for the world
    wworld::State ws;
    wworld::Motion mo;
    unsigned parts;            // a gun's parts that are not hidden
    ULONGLONG builtAt, lookAt;
    bool  holderSaid;
    bool  builtDone;
    const tip::TipRow* tips;
    int   nTips;
    // the hand: L = the palm in the controller's frame, gap = what the arm is short of it (out of reach)
    float L[3], gap[3];
    bool  haveL;
    float gp[3], gc[9];
    bool  havePrev;
    LONGLONG qpc;
    wbody::State st;
    wbody::Pose  real;
    bool  haveReal;
    wbody::Stroke stroke;      // HIT3
    float pub[3];
    bool  held;                // our correction was the one published
    WeaponTool tool;
    // the world contact
    bool  wOn;
    ULONGLONG wAt, wLast, wBuzz;
    void* wOwner;
    int   wBody;
    float wDepth;
    float vHand[3];
    ULONGLONG entryAt;
    // the contact being logged
    bool  open;
    wcut::Once once;           // HIT1: judged yet?
    wcut::Again again;         // HIT2, log only
    float tp[3], tn[3];        // the point that touched last (Holder frame), the surface's normal there
    char  unknown[230];        // why its speed was not known when it was met ("" = it was)
    ULONGLONG at, lastAt, buzzAt, leanAt;
    int   id, bone, bones;
    float depth, along, across, inM;
    bool  live, entered, staggered, slid;
    char  first[24], last[24];
    // W2: what this contact was judged to be, and the blade in the flesh
    wcut::Out  cut;
    wcut::Bite bite;
    int   biteBone;
    wbody::Let let[4];         // the limbs it went through or is in
    int   nLet;
    float way[3];              // the way it was going, world, unit
    bool  asked;               // the stab / the stuck edge of this contact was handed over
    tip::TipRow ownTip;        // a weapon nobody has catalogued: the point its boxes make
    bool  tipAsked, chop;
    WeaponStab stab;
    ULONGLONG stabAt;          // 0 = none waits
    bool  pierced;             // this entry was handed over, its damage sent
    int   type;
};
HandW g_w[2] = {};
unsigned g_lines = 0;
struct { int id; ULONGLONG until; } g_lean[8] = {};

void CloseContact(int side, const char* end)
{
    HandW& w = g_w[side];
    if (!w.open) { return; }
    w.open = false;
    if (g_lines >= 500) { return; }
    ++g_lines;
    if (!w.once.judged) { LOG("[WBODY] %s hand: %s on %s: speed NOT KNOWN at the touch (%s), never known while it touched: not judged", side ? "LEFT" : "RIGHT", w.mesh, w.first, w.unknown); }
    char judged[200];
    const wcut::Out& j = w.cut;
    if (j.kind == wcut::Kind::Cut) {
        std::snprintf(judged, sizeof(judged), "CUT %.0f J, %.0f cm of edge (led %.2f, %.2f kg): %s needs %.0f J -> %s, %.1f cm deep", j.energy, j.edgeM * 100.0f, j.align,
                      j.mEff, w.first, j.needJ, w.bite.through || w.nLet > 1 ? "THROUGH, slowed" : "STOPPED in it", (w.nLet > 1 ? w.bite.whole : w.bite.let) * 100.0f);
    } else {
        std::snprintf(judged, sizeof(judged), "%s %.0f J", w.entered ? (w.chop ? "CHOP" : "PIERCE") : wcut::KindName(j.kind), j.energy);
    }
    LOG("[WBODY] %s hand: %s on %s %s%s%s: %.2f m/s into it, %.2f m/s across; held back up to %.0f mm for %.2f s%s -> %s | %s%s%s", side ? "LEFT" : "RIGHT",
        w.mesh, w.live ? "a standing enemy's" : "a fallen body's", w.first, w.bones > 1 ? ", slid to " : "", w.bones > 1 ? w.last : "", w.along,
        w.across, w.depth * 1000.0f, (w.lastAt - w.at) / 1000.0f, w.inM > 0.005f ? " (it was inside)" : "", judged,
        w.entered ? (w.chop ? "LET IN: a head swung in" : "LET IN: a thrust") : w.slid ? "SLID OFF round it: the hand was past it" : "STOPPED at the surface",
        w.staggered ? ", leaned on: STAGGERED" : "", end);
}

// ---- the shape ----
using ElemCountFn = unsigned(__fastcall*)(void*);
using ElemExtFn = void*(__fastcall*)(void*, float*, int);
using ElemMtxFn = const float*(__fastcall*)(void*, int);
using ElemIdFn = int(__fastcall*)(void*, const char*);
using ElemHiddenFn = bool(__fastcall*)(const void*, int);
ElemCountFn g_count = nullptr;
ElemExtFn g_ext = nullptr;
ElemMtxFn g_mtx = nullptr;
ElemIdFn g_idOf = nullptr;
ElemHiddenFn g_hidden = nullptr;
bool Engine()
{
    static bool s_tried = false;
    if (!s_tried) {
        s_tried = true;
        HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
        auto get = [&](const char* n) { return en ? GetProcAddress(en, n) : nullptr; };
        g_count = reinterpret_cast<ElemCountFn>(get("?GetMeshElementsMatricesCount@IModelObject@@QEBAIXZ"));
        g_ext = reinterpret_cast<ElemExtFn>(get("?GetElementExtentsLocal@IModelObject@@QEBA?AVextents@@H@Z"));
        g_mtx = reinterpret_cast<ElemMtxFn>(get("?GetElementWorldMatrix@IModelObject@@QEBAAEBVmtx34@@H@Z"));
        g_idOf = reinterpret_cast<ElemIdFn>(get("?GetElementID@IModelObject@@QEBAHPEBD@Z"));
        g_hidden = reinterpret_cast<ElemHiddenFn>(get("?IsElementHidden@IModelObject@@QEBA_NH@Z"));
        LOG("[WBODY] READY - element calls: count %s, box %s, matrix %s, id by name %s, hidden %s", g_count ? "ok" : "MISSING", g_ext ? "ok" : "MISSING",
            g_mtx ? "ok" : "MISSING", g_idOf ? "ok" : "MISSING", g_hidden ? "ok" : "MISSING");
    }
    return g_count && g_ext && g_mtx;
}
bool PartHidden(uintptr_t model, const char* part)
{
    if (!part || !g_idOf || !g_hidden) { return false; }
    __try { const int id = g_idOf(reinterpret_cast<void*>(model), part); return id >= 0 && g_hidden(reinterpret_cast<const void*>(model), id); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
unsigned PartsShown(uintptr_t model, const GunHull& g)
{
    unsigned m = 0;
    for (int i = 0; i < g.n && i < 32; ++i) { if (!PartHidden(model, kGunHullBoxes[g.first + i].part)) { m |= 1u << i; } }
    return m;
}
bool ElemBox(uintptr_t model, int i, float lo[3], float hi[3], float W[12])
{
    __try {
        if (g_hidden && g_hidden(reinterpret_cast<const void*>(model), i)) { return false; }
        alignas(16) float buf[64] = {};
        g_ext(reinterpret_cast<void*>(model), buf, i);
        const float* m = g_mtx(reinterpret_cast<void*>(model), i);
        if (!m) { return false; }
        for (int k = 0; k < 12; ++k) { W[k] = m[k]; }
        for (int k = 0; k < 3; ++k) { lo[k] = buf[k]; hi[k] = buf[3 + k]; }
        return wbody::Fin(W, 12) && wbody::Fin(lo, 3) && wbody::Fin(hi, 3) && hi[0] >= lo[0] && hi[1] >= lo[1] && hi[2] >= lo[2];
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// a capsule of a frame F (world) into the Holder's frame H (world)
void IntoHolder(const float F[12], const float H[12], wbody::Cap& c)
{
    float* const ends[2] = { c.a, c.b };
    for (float* e : ends) {
        float q[3], d[3];
        for (int r = 0; r < 3; ++r) { q[r] = F[4 * r] * e[0] + F[4 * r + 1] * e[1] + F[4 * r + 2] * e[2] + F[4 * r + 3]; d[r] = q[r] - H[4 * r + 3]; }
        for (int k = 0; k < 3; ++k) {
            const float l2 = H[k] * H[k] + H[4 + k] * H[4 + k] + H[8 + k] * H[8 + k];
            e[k] = l2 > 1.0e-8f ? (H[k] * d[0] + H[4 + k] * d[1] + H[8 + k] * d[2]) / std::sqrt(l2) : 0.0f;   // metres, whatever the Holder's scale
        }
    }
}

bool NamedElem(uintptr_t model, const char* name, float W[12])
{
    if (!name || !Engine() || !g_idOf) { return false; }
    __try {
        const int id = g_idOf(reinterpret_cast<void*>(model), name);
        const float* m = id >= 0 ? g_mtx(reinterpret_cast<void*>(model), id) : nullptr;
        if (!m) { return false; }
        for (int k = 0; k < 12; ++k) { W[k] = m[k]; }
        return wbody::Fin(W, 12);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The capsules of a weapon or an item, in the frame H of its Holder: by its mesh name its hit boxes or its gun hull, else its model's own boxes.
int CapsOf(uintptr_t model, const char* nm, const float H[12], wbody::Cap cap[wbody::kMaxCaps], unsigned& parts, const char*& from)
{
    Engine();
    int nc = 0;
    from = "its hit boxes";
    const int row = bladeline::FindRow(nm, kBladeRows, kBladeRowsN);
    const GunHull* gun = FindGunHull(nm);
    if (row >= 0) {
        const bladeline::BladeRow& r = kBladeRows[row];
        for (unsigned i = r.box0; i < static_cast<unsigned>(r.box0) + r.boxN && i < kBladeBoxesN; ++i) {
            nc = wbody::BoxCaps(kBladeBoxes[i].c, kBladeBoxes[i].l, kBladeBoxes[i].w, cap, nc, wbody::kMaxCaps);
        }
        if (!nc && r.tipM > 0.05f) {   // no boxes in its model: its line, Holder to tip
            wbody::Cap& c = cap[nc++];
            c.r = 0.015f;
            for (int k = 0; k < 3; ++k) { c.a[k] = 0.0f; c.b[k] = r.dir[k] * (r.tipM - c.r); }
        } else if (nc && nc < wbody::kMaxCaps) {   // the boxes are what hits: the shaft from the hand to them is solid too
            float best = 1.0e9f, at[3] = {};
            const float o[3] = {};
            for (int i = 0; i < nc; ++i) { float c1[3], c2[3]; const float d = wbody::SegSeg(o, o, cap[i].a, cap[i].b, c1, c2); if (d < best) { best = d; std::memcpy(at, c2, sizeof(at)); } }
            if (best > 0.06f) { wbody::Cap& c = cap[nc++]; c.r = 0.015f; for (int k = 0; k < 3; ++k) { c.a[k] = 0.0f; c.b[k] = at[k]; } }
        }
    } else if (gun) {
        from = "its gun hull";
        float F[12];
        if (NamedElem(model, gun->frame, F)) {
            parts = PartsShown(model, *gun);
            for (int i = 0; i < gun->n; ++i) {
                if (!((parts >> i) & 1u)) { continue; }
                const int n0 = nc;
                nc = wbody::BlockCaps(kGunHullBoxes[gun->first + i].lo, kGunHullBoxes[gun->first + i].hi, cap, nc, wbody::kMaxCaps);
                for (int k = n0; k < nc; ++k) { IntoHolder(F, H, cap[k]); }
            }
        }
    }
    if (!nc && Engine()) {   // any other: the biggest boxes of its model's elements
        from = "its model's element boxes (rough)";
        struct B { float vol, lo[3], hi[3], W[12]; } b[8];
        int nb = 0;
        unsigned cnt = 0;
        __try { cnt = g_count(reinterpret_cast<void*>(model)); } __except (EXCEPTION_EXECUTE_HANDLER) { cnt = 0; }
        for (unsigned i = 0; i < cnt && i < 128; ++i) {
            B x;
            if (!ElemBox(model, static_cast<int>(i), x.lo, x.hi, x.W)) { continue; }
            const float s[3] = { x.hi[0] - x.lo[0], x.hi[1] - x.lo[1], x.hi[2] - x.lo[2] }, big = std::fmax(s[0], std::fmax(s[1], s[2]));
            if (big < 0.03f || big > 1.6f) { continue; }
            x.vol = std::fmax(s[0], 0.005f) * std::fmax(s[1], 0.005f) * std::fmax(s[2], 0.005f);
            int at = nb < 8 ? nb++ : 8;
            if (at == 8) { at = 0; for (int k = 1; k < 8; ++k) { if (b[k].vol < b[at].vol) { at = k; } } if (b[at].vol >= x.vol) { continue; } }
            b[at] = x;
        }
        for (int i = 0; i < nb; ++i) {
            const int n0 = nc;
            nc = wbody::BlockCaps(b[i].lo, b[i].hi, cap, nc, wbody::kMaxCaps);
            for (int k = n0; k < nc; ++k) { IntoHolder(b[i].W, H, cap[k]); }
        }
    }
    // a capsule that is nowhere near the hand is no part of a weapon (a stray element)
    for (int i = 0; i < nc;) {
        if (!wbody::Fin(cap[i].a, 3) || !wbody::Fin(cap[i].b, 3) || Len(cap[i].a) > 1.8f || Len(cap[i].b) > 1.8f) { cap[i] = cap[--nc]; } else { ++i; }
    }
    return nc;
}

// Unproven since test 48 (no line at all): the first time each reason keeps a weapon from resting on the player's own body is said, once.
bool g_ownSaid[6] = {};
void OwnSay(int side, const char* mesh, int why, const char* part)
{
    static const char* const kWhy[6] = { "weapon_own_body is off", "the player's own body has no shape now (player_body_solid off, or not read yet)",
                                         "the hand is at a holster or the vest (within 0.35 m of a slot)", "two hands are on it",
                                         "it was inside already when it came here: solid once it has been clear", "pushed more than 0.20 m in: let through until clear" };
    if (g_ownSaid[why]) { return; }
    g_ownSaid[why] = true;
    LOG("[OWNBODY] %s hand: %s does NOT rest on the player's own %s: %s (said once)", side ? "LEFT" : "RIGHT", mesh, part ? part : "body", kWhy[why]);
}

// W4: the held weapon rests on the player's own body: the same stop as on an enemy's, and nothing else of it - no cut, no damage, no buzz. Not on the
// way to a holster or the vest, not with two hands on it; a gun at its grip may lie against the chest (the stock at the shoulder).
void OwnBody(HandW& w, int side, int heldType, const wbody::Pose& at, float dt, float corr[3])
{
    static const char* const kPart[5] = { "head", "chest", "hips", "right thigh", "left thigh" };
    for (int k = 0; k < 3; ++k) { corr[k] = 0.0f; }
    PlayerShape ps[5];
    const int n = WeaponOwnBody ? PlayerBodyShapes(ps) : 0, hold = n > 0 ? WeaponHandHold(side) : 3;
    if (n <= 0) {
        OwnSay(side, w.mesh, WeaponOwnBody ? 1 : 0, nullptr);
        w.own = wbody::State{}; w.ownClear = w.ownOn = false; w.nOwn = 0;
        return;
    }
    if (hold & 3) {
        const int why = hold & 1 ? 2 : 3;
        if (!g_ownSaid[why]) {   // only until it has been said once
            wbody::Shape b[5] = {};
            for (int k = 0; k < n; ++k) { b[k].r = std::fmax(0.03f, ps[k].r - 0.04f); for (int c = 0; c < 3; ++c) { b[k].a[c] = ps[k].a[c]; b[k].b[c] = ps[k].b[c]; } }
            const int in = wbody::StandsIn(at, w.cap, w.nc, b, n);
            if (in >= 0) { OwnSay(side, w.mesh, why, kPart[ps[in].part >= 0 && ps[in].part < 5 ? ps[in].part : 1]); }
        }
        w.own = wbody::State{}; w.ownClear = w.ownOn = false; w.nOwn = 0;
        return;
    }
    const bool atGrip = heldType > 17 && !(hold & 4);
    wbody::Shape sh[5];
    int m = 0;
    for (int k = 0; k < n; ++k) {
        if (atGrip && ps[k].part == 1) { continue; }
        wbody::Shape& s = sh[m++];
        s = wbody::Shape{};
        s.id = -7;
        s.bone = kRagdollBone + ps[k].part;
        s.r = std::fmax(0.03f, ps[k].r - 0.04f);   // clothes and flesh give
        for (int c = 0; c < 3; ++c) { s.a[c] = s.a0[c] = ps[k].a[c]; s.b[c] = s.b0[c] = ps[k].b[c]; }
        s.fresh = true;
        for (int j = 0; j < w.nOwn; ++j) {
            if (w.ownWas[j].bone == s.bone && wworld::Dist(w.ownWas[j].a, s.a) < 0.3f) { for (int c = 0; c < 3; ++c) { s.a0[c] = w.ownWas[j].a[c]; s.b0[c] = w.ownWas[j].b[c]; } s.fresh = false; }
        }
    }
    for (int k = 0; k < m; ++k) { w.ownWas[k] = sh[k]; }
    w.nOwn = m;
    if (!w.ownClear) {
        const int in = wbody::StandsIn(at, w.cap, w.nc, sh, m);
        if (in >= 0) { OwnSay(side, w.mesh, 4, kPart[sh[in].bone - kRagdollBone >= 0 && sh[in].bone - kRagdollBone < 5 ? sh[in].bone - kRagdollBone : 1]); }
        w.own = wbody::State{}; w.ownClear = in < 0; w.ownOn = false;
        return;
    }
    const wbody::Out o = wbody::Step(w.own, at, w.cap, w.nc, sh, m, wbody::Entry{}, dt);
    if (o.reset) { return; }
    if (Len(o.corr) > 0.20f) { OwnSay(side, w.mesh, 5, nullptr); w.own = wbody::State{}; w.ownClear = w.ownOn = false; return; }   // the hand is well through: let it be
    for (int k = 0; k < 3; ++k) { corr[k] = o.corr[k]; }
    if (o.c.on && !w.ownOn && g_lines < 500) {
        ++g_lines;
        LOG("[OWNBODY] %s hand: %s rests on the player's own %s", side ? "LEFT" : "RIGHT", w.mesh, kPart[o.c.bone >= kRagdollBone && o.c.bone < kRagdollBone + 5 ? o.c.bone - kRagdollBone : 1]);
    }
    w.ownOn = o.c.on;
}

// Returns false while the model is not loaded yet (asked again next update).
bool Build(HandW& w, int side, uintptr_t model, const float H[12], ULONGLONG now)
{
    const ULONGLONG lastAt = w.lastAt;
    const ULONGLONG since = w.model == model && w.builtAt ? w.builtAt : now;   // the first try on this model
    const bool same = w.lastModel == model;
    if (!same) { CloseContact(side, " (the weapon changed)"); }
    static HandW s_was;        // game thread
    s_was = w;
    if (same) {
        // L3: the same item with another mesh (the game shows the damage after a hit) or other parts: its motion goes on. Started again it
        // had no speed for 150 ms and was let through whatever it stood in - the next blow had no contact.
        // HIT4: and so does the open contact: closed, the same blow was judged and dealt again if it still touched. Only the shape is new.
        static const HandW s_none = {};
        std::memcpy(w.mesh, s_none.mesh, sizeof(w.mesh));
        std::memcpy(w.cap, s_none.cap, sizeof(w.cap));
        w.nc = 0; w.reach = w.kg = 0.0f;
        w.bal = s_none.bal; w.shape = s_none.shape; w.parts = 0;
        w.own = s_none.own; w.ownClear = w.ownOn = false; w.nOwn = 0;
        w.tips = nullptr; w.nTips = 0; w.ownTip = s_none.ownTip; w.tipAsked = false;
        for (bool& t : w.ws.touch) { t = false; }   // its points are others now
    } else {
        w = HandW{};
        w.lastAt = lastAt;
        w.haveL = s_was.haveL;
        for (int k = 0; k < 3; ++k) { w.L[k] = s_was.L[k]; }
        w.ghost = true;        // L4: just drawn. Clear of everything, it is solid in this same update
    }
    w.model = w.lastModel = model;
    w.builtAt = since;
    w.lookAt = now;
    char raw[96] = {}, nm[96] = {};
    if (!ItemMeshName(model, raw, sizeof(raw)) || !twohand::NormMesh(raw, nm, sizeof(nm))) { return now - since > 2000; }
    strncpy_s(w.mesh, nm, _TRUNCATE);
    const char* from = "";
    w.nc = CapsOf(model, nm, H, w.cap, w.parts, from);
    if (!w.nc && now - since < 2000) { return false; }   // not loaded yet
    for (int i = 0; i < w.nc; ++i) { w.reach = std::fmax(w.reach, std::fmax(Len(w.cap[i].a), Len(w.cap[i].b)) + w.cap[i].r); }
    if (w.nc) { wworld::Reduce(w.cap, w.nc, 0.03f, &w.shape); }
    w.kg = PhysDmgMassOfMesh(nm);
    {
        float a[wbody::kMaxCaps][3], b[wbody::kMaxCaps][3], r[wbody::kMaxCaps];
        for (int k = 0; k < w.nc; ++k) { for (int c = 0; c < 3; ++c) { a[k][c] = w.cap[k].a[c]; b[k][c] = w.cap[k].b[c]; } r[k] = w.cap[k].r; }
        w.bal = balance::FromCaps(a, b, r, w.nc, w.kg);
    }
    w.nTips = PhysTipRows(nm, &w.tips);
    char whole[96];
    if (!w.nTips && physdmg::WornBase(nm, whole, sizeof(whole))) { w.nTips = PhysTipRows(whole, &w.tips); }   // HIT4: wn_pick_a has a point, its worn meshes no row
    if (same && w.cut.feat >= 0) { const physdmg::Profile* pr = PhysDmgProfileOfMesh(nm); if (!pr || w.cut.feat >= pr->n) { w.cut.feat = -1; } }
    static unsigned s_swaps = 0;
    if (same && s_was.mesh[0] && std::strcmp(s_was.mesh, w.mesh) != 0 && s_swaps++ < 100) {
        LOG("[WBODY] %s hand: the mesh changed in the hand %s -> %s: its motion goes on (%d poses)%s", side ? "LEFT" : "RIGHT", s_was.mesh, w.mesh, w.mo.n,
            w.open ? ", the open contact too: not judged again" : "");
    }
    w.tipAsked = w.nTips > 0 || PhysDmgMassOfMesh(nm) > 0.0f;   // a catalogued weapon without a row has no point
    static char s_said[64][64];
    static int s_nSaid = 0;
    for (int i = 0; i < s_nSaid; ++i) { if (!std::strcmp(s_said[i], w.mesh)) { return true; } }
    if (s_nSaid < 64) {
        strncpy_s(s_said[s_nSaid++], w.mesh, _TRUNCATE);
        LOG("[WBODY] %s: %s - %d capsules from %s, %.2f m reach, %d sweep points + %d lines for the world, %.2f kg%s, %d tip rows", w.mesh,
            w.nc ? "SOLID" : "*** NO SHAPE - only the old three rays hold it ***", w.nc, from, w.reach, w.shape.ns, w.shape.ne, w.kg,
            w.kg > 0.0f ? "" : " (not in the catalogue: its type's)", w.nTips);
    }
    return true;
}

// A sharp weapon nobody has catalogued (a mod's): the point its own hit boxes make at the end of its shaft. Asked once its shape is known -
// asked before (test 45) every pipe, wrench and hammer was given a blade's point, and went through a body as a thrust.
void OwnTip(HandW& w, const physdmg::Profile& pr)
{
    for (int i = 0; i < pr.n; ++i) {
        const physdmg::Feat& f = pr.f[i];
        if (f.type != physdmg::kPoint || physdmg::Dot(f.n, pr.shaft) < 0.8f || physdmg::Len(f.p) < 0.05f) { continue; }
        w.ownTip = tip::TipRow{ w.mesh, { f.p[0], f.p[1], f.p[2] }, { f.n[0], f.n[1], f.n[2] }, tip::BladeTip().widthM, tip::BladeTip().maxDepthM, 1 };
        w.tips = &w.ownTip;
        w.nTips = 1;
        return;
    }
}
// how long the edge at a point of the weapon is (m)
float EdgeAt(const physdmg::Profile* pr, const float p[3])
{
    float best = 0.12f, len = 0.08f;
    for (int i = 0; pr && i < pr->n; ++i) {
        if (pr->f[i].type != physdmg::kEdge) { continue; }
        const float d = wcut::RimDist(*pr, pr->f[i], p);
        if (d < best) { best = d; len = 2.0f * pr->f[i].half; }
    }
    return len;
}
float HeadDepth(const HandW& w)
{
    float d = 0.0f;
    for (int i = 0; i < w.nTips; ++i) { if (w.tips[i].kind == 1) { d = std::fmax(d, w.tips[i].depth); } }
    return d;
}
bool HoldsHard(const HandW& w) { for (int i = 0; i < w.nTips; ++i) { if (w.tips[i].kind) { return true; } } return false; }
// HIT1: why the weapon's speed is not known now, for the log
void WhyUnknown(const wworld::Motion& m, char* out, size_t n)
{
    const wworld::Lost l = wworld::MotionWhy(m);
    const double ago = m.n ? m.h[0].ms - m.lostAt : 0.0;
    if (l == wworld::Lost::None) { out[0] = 0; return; }
    if (m.ownAtLoss >= 0.0f && l != wworld::Lost::Window) {
        std::snprintf(out, n, "%s: %.0f mm in %.0f ms, %.0f ms before; in the room %.0f, with the player %.0f", wworld::LostText(l), m.lossM * 1000.0f, m.lossMs, ago,
                      m.ownAtLoss * 1000.0f, m.carryAtLoss * 1000.0f);
    } else if (m.lossM > 0.0f && l != wworld::Lost::Window) {
        std::snprintf(out, n, "%s: %.0f mm in %.0f ms, %.0f ms before", wworld::LostText(l), m.lossM * 1000.0f, m.lossMs, ago);
    } else { std::snprintf(out, n, "%s, %.0f ms before", wworld::LostText(l), ago); }
}
void MulMV(const float m[9], const float v[3], float o[3]) { for (int r = 0; r < 3; ++r) { o[r] = m[3 * r] * v[0] + m[3 * r + 1] * v[1] + m[3 * r + 2] * v[2]; } }

}  // namespace

bool WeaponShapeFrame(void* obj, float H[12])
{
    const uintptr_t o = reinterpret_cast<uintptr_t>(obj);
    bool ok = o && (NamedElem(o, "Holder", H) || NamedElem(o, "holder_0", H));
    if (!ok && !(o && LidObjWorld(obj, H) && wbody::Fin(H, 12))) { return false; }
    for (int c = 0; c < 3; ++c) {            // the axes without the item's scale
        const float l = std::sqrt(H[c] * H[c] + H[4 + c] * H[4 + c] + H[8 + c] * H[8 + c]);
        if (!(l > 0.05f)) { return false; }
        H[c] /= l; H[4 + c] /= l; H[8 + c] /= l;
    }
    return true;
}
int WeaponShapeOf(void* obj, const char* norm, const float H[12], wbody::Cap cap[wbody::kMaxCaps])
{
    unsigned parts = 0;
    const char* from = "";
    return obj ? CapsOf(reinterpret_cast<uintptr_t>(obj), norm ? norm : "", H, cap, parts, from) : 0;
}
float WeaponEdgeAt(const physdmg::Profile* pr, const float p[3]) { return EdgeAt(pr, p); }
float WeaponShapeGap(void* obj, const char* mesh, const float a[3], const float b[3])
{
    struct Known { void* obj; char mesh[64]; wbody::Cap cap[wbody::kMaxCaps]; int n; ULONGLONG used, tried; };
    static Known s_k[16] = {};   // game thread; read once per model: a hidden one shows no parts
    float H[12];
    char nm[96] = {};
    if (!obj || !mesh || !twohand::NormMesh(mesh, nm, sizeof(nm)) || !WeaponShapeFrame(obj, H)) { return 9.0f; }
    const ULONGLONG now = GetTickCount64();
    Known* k = nullptr;
    for (Known& x : s_k) { if (x.obj == obj && !std::strncmp(x.mesh, nm, sizeof(x.mesh) - 1)) { k = &x; } }
    if (!k) {
        k = &s_k[0];
        for (Known& x : s_k) { if (x.used < k->used) { k = &x; } }
        *k = Known{};
        k->obj = obj;
        strncpy_s(k->mesh, nm, _TRUNCATE);
    }
    k->used = now;
    if (!k->n && now - k->tried > 500) { k->tried = now; k->n = WeaponShapeOf(obj, nm, H, k->cap); }
    float best = 9.0f;
    for (int i = 0; i < k->n; ++i) {
        float w[2][3], c1[3], c2[3];
        for (int r = 0; r < 3; ++r) {
            w[0][r] = H[4 * r] * k->cap[i].a[0] + H[4 * r + 1] * k->cap[i].a[1] + H[4 * r + 2] * k->cap[i].a[2] + H[4 * r + 3];
            w[1][r] = H[4 * r] * k->cap[i].b[0] + H[4 * r + 1] * k->cap[i].b[1] + H[4 * r + 2] * k->cap[i].b[2] + H[4 * r + 3];
        }
        best = std::fmin(best, wbody::SegSeg(a, b, w[0], w[1], c1, c2) - k->cap[i].r);
    }
    return best;
}
bool WeaponBodyRealHolder(int side, const float drawn[12], float out[12])
{
    if (side < 0 || side > 1 || !g_w[side].held || !WeaponBodyContact) { return false; }
    const HandW& w = g_w[side];
    if ((Qpc() - w.qpc) * 1000 > 100 * g_qpf) { return false; }
    for (int i = 0; i < 12; ++i) { out[i] = drawn[i]; }
    for (int k = 0; k < 3; ++k) { out[4 * k + 3] -= w.pub[k]; }
    return true;
}
bool WeaponBodyTool(int side, WeaponTool* out)
{
    if (side < 0 || side > 1 || !g_w[side].nc || !WeaponBodyContact || (Qpc() - g_w[side].qpc) * 1000 > 100 * g_qpf) { return false; }
    *out = g_w[side].tool;
    return true;
}
int WeaponBodyTakeStab(int side, WeaponStab* out)
{
    if (side < 0 || side > 1 || !g_w[side].nc || !WeaponBodyContact || g_w[side].type < 11 || g_w[side].type > 17 || (Qpc() - g_w[side].qpc) * 1000 > 100 * g_qpf) { return -1; }
    HandW& w = g_w[side];
    if (!w.stabAt) { return 0; }
    const bool fresh = GetTickCount64() - w.stabAt < 60;
    w.stabAt = 0;
    if (!fresh || !out) { return 0; }
    *out = w.stab;
    return 1;
}
bool WeaponBodyBoneAt(void* ai, const float p[3], int* elem, float* skinM, char* name, int n)
{
    static BodySkin s_k;   // game thread
    int id = -1;
    if (!ai || !p || !elem || !BodyGrabObjectId(ai, &id) || !BodySkinRead(ai, id, &s_k) || !s_k.arch || s_k.nBones <= 0) { return false; }
    bodyattach::SkinHit h{};
    if (!bodyattach::SkinPick(s_k.bone, s_k.nBones, p, &h) || h.bone < 0 || s_k.elem[h.bone] < 0) { return false; }
    const skel::Bone* b = skel::BoneAt(s_k.arch, h.bone);
    *elem = s_k.elem[h.bone];
    if (skinM) { *skinM = h.signedM; }
    if (name && n > 0) { std::snprintf(name, static_cast<size_t>(n), "%s", b ? b->name : "?"); }
    return true;
}
namespace {
// L3: whom each hand touched lately (a weapon's contact, a blade let in, a bare fist)
struct Touched { int id; ULONGLONG at; } g_touch[2][6] = {};
struct InHand { bool weapon; ULONGLONG at; } g_in[2] = {};
struct Fist {
    float a[3], b[3]; LONGLONG qpc; ULONGLONG at;   // at = last swept
    float h[8][3]; double ht[8]; int hn;             // where its tip was (ht in s), for a speed over 35 ms and not over one update
    wbody::FistContacts c;
    void* ai; float where[3], vel[3], mps; ULONGLONG hit;   // the last punch
} g_fist[2] = {};
uintptr_t g_player = 0;
unsigned g_fistLines = 0;
struct { unsigned hits, none, fists, fistNone; } g_tally = {};
constexpr ULONGLONG kTouchedMs = 300;    // a swing goes on this long after it met the body
constexpr float kFistR = 0.08f;          // the fist, and what the hand collision stops it short by
void NoteTouch(int side, int id, ULONGLONG now)
{
    Touched* s = &g_touch[side][0];
    for (Touched& t : g_touch[side]) { if (t.id == id && t.at) { s = &t; break; } if (t.at < s->at) { s = &t; } }
    *s = Touched{ id, now };
}
bool WasTouched(int side, int id, ULONGLONG now)
{
    for (const Touched& t : g_touch[side]) { if (t.at && t.id == id && now - t.at <= kTouchedMs) { return true; } }
    return false;
}
const char* OtherHolds(int side) { const int o = 1 - side; return !g_in[o].weapon ? "nothing" : g_w[o].nc && g_w[o].mesh[0] ? g_w[o].mesh : "a weapon"; }
// F1: a bare hand meets an enemy. Closed = a punch: ONE damage, which the game's own fist hit carries (physdmg). Open = a slap.
void FistMeets(int side, const wbody::Shape& s, const float where[3], const float v[3], bool movingIn, ULONGLONG now)
{
    Fist& f = g_fist[side];
    const int kind = FistState(g_player, side);
    const float mps = Len(v);
    void* ai = nullptr;
    for (int i = 0; i < g_nWho; ++i) { if (g_who[i].id == s.id) { ai = g_who[i].ai; } }
    if (!kind || !ai || BodyGrabAiDead(ai) != 0) { return; }
    if (!f.c.Strike(s.id, mps, movingIn, now)) { return; }
    const char* bone = s.bone >= 0 && s.bone < kBodyBones ? HandCollisionBoneName(s.bone) : "the body";
    float origin[3];
    for (int k = 0; k < 3; ++k) { origin[k] = where[k] - v[k] / mps * 10.0f; }
    if (kind == 2) {
        f.ai = ai;
        f.mps = mps;
        f.hit = now;
        for (int k = 0; k < 3; ++k) { f.where[k] = where[k]; f.vel[k] = v[k]; }
        PhysDmgPunch(side, ai, s.id, mps, bone ? bone : "?", origin);
        return;
    }
    static unsigned s_dice = 2463534242u;    // xorshift
    s_dice ^= s_dice << 13; s_dice ^= s_dice >> 17; s_dice ^= s_dice << 5;
    const float health = PhysDmgHealth(ai);
    const wbody::Slap o = wbody::SlapOf(PhysDmgPunchDamage(mps), health, mps, s_dice >> 8);
    const char *hw = "nothing", *sw = "no";
    void* const pl = reinterpret_cast<void*>(g_player);
    if (o.damage > 0.0f) { PushGrabImpactHit(ai, pl, o.damage, origin, &hw); }
    if (o.stumble) { PushGrabStagger(ai, pl, origin, &sw); }
    PulseController(side ? kLeftHand : kRightHand, 0.3f * PhysHapticScale, 30);
    if (g_fistLines++ < 400) {
        LOG("[FIST] %s OPEN hand (the other holds %s) slaps enemy %d's %s at %.1f m/s: damage %.2f (%s; its health %.0f), stumble: %s | no x-ray: an open hand", side ? "LEFT" : "RIGHT",
            OtherHolds(side), s.id, bone ? bone : "?", mps, o.damage, hw, health, sw);
    }
}
void FistSweep(int side, ULONGLONG now)
{
    Fist& f = g_fist[side];
    float tip[3], H[12];
    if (!HandCollisionArmTip(side, tip) || !RigDrawnHolderRead(side, H) || !wbody::Fin(tip, 3) || !wbody::Fin(H, 12)) { f.qpc = 0; return; }
    const LONGLONG q = Qpc();
    float b[3];
    for (int k = 0; k < 3; ++k) { b[k] = tip[k] + (H[4 * k + 3] - tip[k]) * 0.6f; }
    const float dt = f.qpc ? static_cast<float>(static_cast<double>(q - f.qpc) / static_cast<double>(g_qpf)) : 1.0f;
    const float way = wworld::Dist(tip, f.a);
    const bool ran = dt > 0.0f && dt < 0.1f && way < std::fmax(wbody::kJumpM, wbody::kJumpMps * dt);
    const double t = static_cast<double>(q) / static_cast<double>(g_qpf);
    if (!ran) { f.hn = 0; }
    bool busy = false;                       // at somebody: the moment it is clear of them has to be seen too
    for (const auto& o : f.c.c) { busy = busy || (o.on && now - o.at <= wbody::kFistClearMs); }
    if (ran && (busy || way > 1.0f * dt)) {  // a hand at rest is no blow: nothing is looked up for it
        Gather(tip, now);
        wbody::Shape in[48];
        int n = 0;
        for (int i = 0; i < g_nAll && n < 48; ++i) {
            float c1[3], c2[3];
            if (wbody::SegSeg(tip, f.a, g_all[i].a, g_all[i].b, c1, c2) < g_all[i].r + 0.35f) { in[n++] = g_all[i]; }
        }
        float where[3] = {}, v[3] = {};
        const int j = wbody::SweepTouch(f.a, f.b, tip, b, kFistR, in, n, where);
        for (int i = 0; i < n; ++i) {
            float c1[3], c2[3];
            if (busy && wbody::SegSeg(tip, b, in[i].a, in[i].b, c1, c2) < in[i].r + kFistR + wbody::kFistClearM) {
                for (const auto& o : f.c.c) { if (o.on && o.id == in[i].id) { f.c.Near(in[i].id, now); break; } }
            }
        }
        if (j >= 0) {
            NoteTouch(side, in[j].id, now);
            int k = f.hn - 1;                // over the last 35 ms, at most 100
            while (k > 0 && t - f.ht[k] < 0.035) { --k; }
            const float* from = k >= 0 && t - f.ht[k] < 0.1 ? f.h[k] : f.a;
            const float over = k >= 0 && t - f.ht[k] < 0.1 ? static_cast<float>(t - f.ht[k]) : dt;
            for (int i = 0; i < 3; ++i) { v[i] = (tip[i] - from[i]) / over; }
            bool fresh = true;
            for (const auto& o : f.c.c) { fresh = fresh && !(o.on && o.id == in[j].id && now - o.at <= wbody::kFistClearMs); }
            float c1[3], c2[3], to[3];
            wbody::SegSeg(tip, b, in[j].a, in[j].b, c1, c2);
            Sub(c2, c1, to);                 // toward the bone: where the skin is says nothing once the hand has sunk in
            FistMeets(side, in[j], where, v, fresh || wbody::Dot(v, to) > 0.0f, now);
        }
    }
    if (f.hn == 8) { std::memmove(f.h[0], f.h[1], sizeof(f.h[0]) * 7); std::memmove(&f.ht[0], &f.ht[1], sizeof(f.ht[0]) * 7); f.hn = 7; }
    for (int k = 0; k < 3; ++k) { f.h[f.hn][k] = tip[k]; }
    f.ht[f.hn++] = t;
    f.at = ran ? now : 0;
    f.qpc = q;
    for (int k = 0; k < 3; ++k) { f.a[k] = tip[k]; f.b[k] = b[k]; }
}
}  // namespace
void WeaponBodyPunched(int side, void* ai, float took, const char* how)
{
    if (side < 0 || side > 1) { return; }
    const Fist& f = g_fist[side];
    const bool mine = f.ai == ai && f.hit && GetTickCount64() - f.hit < 500;
    const char* why = !mine ? "its contact is not known" : took < 0.0f ? "the health could not be read" : "it took no health";
    if (mine && took > 0.0f) { XrayStrike(ai, reinterpret_cast<void*>(g_player), f.where, f.vel, f.mps, xray::kFist, &why); }
    if (g_fistLines++ < 400) {
        LOG("[FIST] %s fist (the other holds %s) at %.1f m/s -> enemy %p: %.1f health by %s | x-ray: %s", side ? "LEFT" : "RIGHT", OtherHolds(side), mine ? f.mps : 0.0f, ai, took, how, why);
    }
}
void WeaponBodyHand(uintptr_t player, int side, bool weapon)
{
    g_player = player;
    if (side < 0 || side > 1 || !WeaponBodyContact) { return; }
    const ULONGLONG now = GetTickCount64();
    g_in[side] = InHand{ weapon, now };
    if (!weapon && g_w[side].lastModel) {    // put away, dropped, thrown: from here on it is no body of this hand; drawn again it starts as a new one
        HandW& w = g_w[side];
        CloseContact(side, " (it left the hand)");
        w.held = w.havePrev = w.ghost = false;
        w.st.on = w.ws.on = false;
        w.mo.n = 0;
        w.nc = 0;
        w.model = w.lastModel = 0;
    }
    if (!weapon) { FistSweep(side, now); } else { g_fist[side].qpc = 0; g_fist[side].at = 0; }
}
bool WeaponBodyGhost(int side) { return side >= 0 && side <= 1 && WeaponBodyContact && g_w[side].ghost && g_w[side].nc && (Qpc() - g_w[side].qpc) * 1000 <= 100 * g_qpf; }
void WeaponBodyHit(int side, void* ai, bool fist)
{
    int id = -1;
    if (side < 0 || side > 1 || !WeaponBodyContact || !BodyGrabObjectId(ai, &id)) { return; }
    const ULONGLONG now = GetTickCount64();
    const bool met = StabStickLodged(side) || WasTouched(side, id, now);
    ++(fist ? g_tally.fists : g_tally.hits);
    if (!met) { ++(fist ? g_tally.fistNone : g_tally.none); }
    static unsigned s_none = 0;
    if (!met && s_none++ < 60) {
        const HandW& w = g_w[side];
        LOG("[WBODY] *** A HIT WITH NO CONTACT: %s hand, %s, enemy %d | in the hand %s, its shape %s, last stepped %lld ms ago", side ? "LEFT" : "RIGHT", fist ? "a bare fist" : w.mesh,
            id, g_in[side].weapon ? "a weapon" : "nothing", w.nc ? "known" : "NOT known", w.qpc && g_qpf ? (Qpc() - w.qpc) * 1000 / g_qpf : -1);
    }
    const unsigned all = g_tally.hits + g_tally.fists;
    if (all == 1 || all % 20 == 0) {
        LOG("[WBODY] hits so far: %u with a weapon, %u of them with no contact; %u with a fist, %u of them with no contact", g_tally.hits, g_tally.none, g_tally.fists, g_tally.fistNone);
    }
}
bool WeaponBodyDecides(int side, void* const* ais, int n, bool fist)
{
    if (side >= 0 && side <= 1 && StabStickLodged(side) && WeaponBodyContact) { return true; }   // the blade sits in a body: pulling at it is no blow
    if (side < 0 || side > 1 || !WeaponBodyContact) { return false; }
    const ULONGLONG now = GetTickCount64();
    if (g_in[side].at && now - g_in[side].at < 100) {
        if (!g_in[side].weapon) {
            if (!fist) { return true; }      // the weapon has left the hand, the game's swing has not heard of it yet
            if (!g_fist[side].at || now - g_fist[side].at > 100) { return false; }   // the hand is not read: the game's own rule
            return true;                     // F1: a punch that waits for its hit never comes here (physdmg): none does
        }
        if (WeaponBodyGhost(side)) { return true; }
    }
    if (!g_w[side].nc || !WeaponBodyContact || g_w[side].type < 11 || g_w[side].type > 17 ||
        (Qpc() - g_w[side].qpc) * 1000 > 100 * g_qpf) { return false; }
    for (int i = 0; i < n; ++i) { for (int k = 0; k < g_nWho; ++k) { if (g_who[k].ai == ais[i]) { return true; } } }
    return false;
}
float WeaponBodyKg(int side, float fallback) { return side >= 0 && side <= 1 && g_w[side].nc && g_w[side].kg > 0.0f ? g_w[side].kg : fallback; }

namespace {
// HIT3 (measured only): a stroke that touched nobody - how near it came to the nearest living enemy's shape, one line each
struct { unsigned touched, none, near_, lines; } g_miss = {};
void NearMiss(HandW& w, int side, const wbody::Pose* was, const wbody::Pose& pose, const wbody::Shape* sh, int ns, bool touch, bool wall, float dt, ULONGLONG now)
{
    COSTW("NearMiss");
    float far_[3] = {}, v[3];
    for (int i = 0; i < w.nc; ++i) { if (Len(w.cap[i].a) > Len(far_)) { std::memcpy(far_, w.cap[i].a, sizeof(far_)); } if (Len(w.cap[i].b) > Len(far_)) { std::memcpy(far_, w.cap[i].b, sizeof(far_)); } }
    const bool known = wworld::PointVel(w.mo, far_, v), began = !w.stroke.on;
    wbody::Stroke& s = w.stroke;
    const wbody::Ended e = wbody::StrokeStep(s, known, v, touch, w.lastAt ? now - w.lastAt : 100000ull, dt, now);
    if (s.on && !s.skip && !s.touched && was) {
        static wbody::Shape live[wbody::kMaxShapes];   // game thread
        int n = 0, id = -1;
        bool alive = false;
        for (int i = 0; i < ns; ++i) {
            if (sh[i].id != id) { id = sh[i].id; const Who* who = WhoIs(id); alive = who && BodyGrabAiDead(who->ai) == 0; }
            if (alive) { live[n++] = sh[i]; }
        }
        int which = -1;
        const float g = wbody::NearGap(*was, pose, w.cap, w.nc, live, n, began ? wbody::kNearMostM : s.gap, &which);
        if (which >= 0) { s.gap = g; s.id = live[which].id; s.bone = live[which].bone; s.nearAt = now; }
        if (began) { int from = -1; s.gap0 = wbody::NearGap(*was, *was, w.cap, w.nc, live, n, wbody::kNearMostM, &from); }   // where it set out from
        s.wall = s.wall || wall;
    }
    if (e == wbody::Ended::Touched) { ++g_miss.touched; } else if (e == wbody::Ended::Nobody) { ++g_miss.none; }
    if (e != wbody::Ended::Near) { return; }
    ++g_miss.near_;
    if (g_miss.lines >= 150) { return; }
    ++g_miss.lines;
    char b[24];
    BoneText(s.bone, b, sizeof(b));
    const Who* who = WhoIs(s.id);
    LOG("[NEARMISS] %s hand: %s, a stroke of %llu ms, %.2f m, peak %.1f m/s at its end, touched nobody: %.0f mm from the %s of %s enemy %d, %llu ms into it%s | strokes so far: %u touched, %u came near, %u with nobody within %.0f cm",
        side ? "LEFT" : "RIGHT", w.mesh, now - s.at, s.way, s.peak, s.gap * 1000.0f, b, !who ? "an" : who->live ? "a standing" : "a fallen", s.id, s.nearAt - s.at,
        s.wall ? ", the world held it back on the way" : "", g_miss.touched, g_miss.near_, g_miss.none, wbody::kNearMostM * 100.0f);
}
// the mesh element of a shape's bone on this body now, and its world matrix. Only the bones that have a hitbox are asked for.
int BoneElem(void* ai, int bone, float B[12])
{
    if (!ai || bone < 0 || bone >= kBodyBones || !Engine() || !g_idOf) { return -1; }
    __try {
        const int e = g_idOf(ai, HandCollisionBoneName(bone));
        const float* m = e >= 0 ? g_mtx(ai, e) : nullptr;
        if (!m) { return -1; }
        for (int k = 0; k < 12; ++k) { B[k] = m[k]; }
        return wbody::Fin(B, 12) ? e : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
float LimbR(const wbody::Shape* sh, int ns, int id, int bone)
{
    for (int i = 0; i < ns; ++i) { if (sh[i].id == id && sh[i].bone == bone) { return sh[i].r; } }
    return 0.08f;
}
// W2: the blade in the flesh, one update on: how deep it may be in each limb of this contact
void BiteTick(HandW& w, const wbody::Shape* sh, int ns, float dt)
{
    if (!w.open || !w.bite.on || !w.nLet) { return; }
    wcut::BiteStep(w.bite, dt);
    w.let[w.nLet - 1].allow = wcut::BiteAllow(w.bite, LimbR(sh, ns, w.id, w.biteBone) + 0.015f);
}
void OpenLet(HandW& w, int bone)
{
    if (w.nLet < 4) { w.let[w.nLet++] = wbody::Let{ w.id, bone, 0.0f }; } else { w.let[3] = wbody::Let{ w.id, bone, 0.0f }; }
    w.biteBone = bone;
}
// A blade that sits in a body: what the layer needs to hold it there. x = the weapon as drawn, gp / gc = the grip that goes with it.
bool Offer(HandW& w, int side, int id, int bone, const wbody::Pose& x, const float gp[3], const float gc[9], ULONGLONG now)
{
    const Who* who = WhoIs(id);
    WeaponStab& s = w.stab;
    if (!who) { return false; }
    s.ai = who->ai;
    s.id = id;
    s.elem = BoneElem(who->ai, bone, s.boneW);
    if (s.elem < 0) { return false; }
    BoneText(bone, s.bone, sizeof(s.bone));
    for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { s.gripW[4 * r + c] = gc[3 * r + c]; } s.gripW[4 * r + 3] = gp[r]; }
    w.stabAt = now;
    (void)side; (void)x;
    return true;
}
struct CastCtx { WeaponCastFn fn; void* ctx; };
bool CastThunk(void* c, const float a[3], const float b[3], wworld::Hit* h)
{
    const CastCtx& x = *static_cast<CastCtx*>(c);
    h->on = x.fn(x.ctx, a, b, h->p, h->n, &h->owner);
    return h->on;
}
// what the rays cost, for the log
struct { LONGLONG qpc; unsigned long long rays; unsigned n; LONGLONG worst; ULONGLONG at; unsigned contacts, freed; } g_cost = {};

// The touch of the world: a blow on a prop that can wake, the push on a loose one, the hand's feel.
void WorldContact(HandW& w, int side, int type, const wworld::Out& o, ULONGLONG now, float dt)
{
    const float depth = Len(o.corr);
    const bool on = o.on && depth > kPinMinM;
    if (!on) {
        if (w.wOn && now - w.wLast > kContactGapMs) {
            w.wOn = false;
            if (g_lines < 500) { ++g_lines; LOG("[WBODY] %s hand: %s off the surface after %.2f s, held back up to %.0f mm", side ? "LEFT" : "RIGHT", w.mesh, (w.wLast - w.wAt) / 1000.0f, w.wDepth * 1000.0f); }
        }
        return;
    }
    const bool fresh = !w.wOn || o.owner != w.wOwner;
    w.wLast = now;
    float v[3];
    wworld::PointVel(w.mo, o.l, v);
    const float in = -wbody::Dot(v, o.n), kg = WeaponBodyKg(side, heavy::ToolMassKg(type));
    float com[3], M = 0.0f;
    int bi = -1;
    const bool loose = o.owner && BodyGrabBodyNear(o.owner, o.p, &bi, com, &M) == 1 && M > 0.0f && M <= 400.0f;
    if (fresh) {
        w.wOn = true; w.wOwner = o.owner; w.wAt = now; w.wDepth = 0.0f;
        ++g_cost.contacts;
        if (o.owner && !loose) { HeavyPropStrike(o.owner, o.p, o.n, v, type, side); }   // a frozen prop: hard enough, it wakes and takes the blow
        if (loose && in > 0.3f) {
            float f[3];
            const float J = heavy::StrikeImpulse(kg, M, in) * PhysPushScale;
            for (int k = 0; k < 3; ++k) { f[k] = -o.n[k] * J / std::fmax(dt, 0.005f); }
            if (BodyGrabPushBody(o.owner, bi, o.p, f)) { PropGuardWrote(o.owner, propguard::kShove); }
        }
        PulseController(side ? kLeftHand : kRightHand, std::fmin(1.0f, (0.1f + 0.05f * Len(v)) * PhysHapticScale), 50);
        w.wBuzz = now;
        if (g_lines < 500) {
            ++g_lines;
            LOG("[WBODY] %s hand: %s STOPPED by %s at %.2f m/s (%.2f into it), %.2f m from the hand%s, normal (%.2f %.2f %.2f)%s%.1f kg", side ? "LEFT" : "RIGHT", w.mesh,
                !o.owner ? "the level" : loose ? "a loose prop it cannot push away" : "a fixed or frozen object", Len(v), in, Len(o.l), o.edge ? " on a line between two points" : "",
                o.n[0], o.n[1], o.n[2], loose ? " | the prop's " : " | the weapon's ", loose ? M : kg);
        }
    } else if (loose) {   // the arm leans on it: it moves as far as that moves it
        const float F = std::fmin(kPressMaxN, kPressNPerM * depth);
        const float f[3] = { -o.n[0] * F, -o.n[1] * F, -o.n[2] * F };
        if (BodyGrabPushBody(o.owner, bi, o.p, f)) { PropGuardWrote(o.owner, propguard::kPress); }
    }
    w.wDepth = std::fmax(w.wDepth, depth);
    if (Len(v) > 0.3f && now - w.wBuzz >= 50) { w.wBuzz = now; PulseController(side ? kLeftHand : kRightHand, std::fmin(0.5f, (0.04f + 0.03f * Len(v)) * PhysHapticScale), 25); }
}
void CostLine(ULONGLONG now)
{
    if (now - g_cost.at < 30000) { return; }
    if (g_cost.at && g_cost.n && g_qpf) {
        LOG("[WBODY] the world stop, last 30 s: %u updates, %.1f rays each, %.0f us each, worst %.0f us | %u contacts, %u times let go of what the hand had gone round",
            g_cost.n, static_cast<double>(g_cost.rays) / g_cost.n, 1.0e6 * static_cast<double>(g_cost.qpc) / static_cast<double>(g_qpf) / g_cost.n,
            1.0e6 * static_cast<double>(g_cost.worst) / static_cast<double>(g_qpf), g_cost.contacts, g_cost.freed);
    }
    g_cost = {};
    g_cost.at = now;
}
}  // namespace

int WeaponBodyStep(uintptr_t player, int side, const float gp[3], const float gc[9], long long gripQpc, const float drawnHand[12], bool pinned,
                   int heldType, WeaponCastFn cast, void* ctx, float hand[3], float corr[3])
{
    costw::Say("weapon bodies (physics plugin)");
    COSTW("WeaponBody");
    if (side < 0 || side > 1) { return 0; }
    HandW& w = g_w[side];
    const ULONGLONG now = GetTickCount64();
    if (w.open && now - w.lastAt > kContactGapMs) { CloseContact(side, ""); }
    float H[12];
    uintptr_t model = 0;
    int eid = -1;
    const char* why = "?";
    if (!WeaponBodyContact || heldType < 0 || !wbody::Fin(gp, 3) || !wbody::Fin(gc, 9) ||
        !(HeldItemElementWorld(side, "Holder", H, &model, &eid, &why) || HeldItemElementWorld(side, "holder_0", H, &model, &eid, &why)) || !wbody::Fin(H, 12)) {
        CloseContact(side, " (the weapon is gone)");
        w.held = w.havePrev = false;
        w.st.on = w.ws.on = false;
        w.mo.n = 0;
        w.nc = 0;
        w.model = w.lastModel = 0;
        return 0;
    }
    if (model == w.model && w.nc && now - w.lookAt > 500) {   // the same item, another mesh or other parts (a mod, a silencer)
        w.lookAt = now;
        char raw[96] = {}, nm[96] = {};
        const GunHull* gun = FindGunHull(w.mesh);
        if ((ItemMeshName(model, raw, sizeof(raw)) && twohand::NormMesh(raw, nm, sizeof(nm)) && std::strcmp(nm, w.mesh) != 0) ||
            (gun && PartsShown(model, *gun) != w.parts)) { w.model = 0; }
    }
    if (model != w.model || (!w.nc && !w.builtDone)) { w.builtDone = Build(w, side, model, H, now); }
    if (!w.nc) { w.held = false; return 0; }
    if (!w.holderSaid && now - w.builtAt > 1000) { w.holderSaid = true; HeldHolderSay(side, "1 s after the draw"); }

    w.type = heldType;
    const LONGLONG q = Qpc();
    const float dt = w.qpc ? static_cast<float>(static_cast<double>(q - w.qpc) / static_cast<double>(g_qpf)) : 1.0f;
    const bool ran = w.havePrev && dt > 0.0f && dt < 0.1f;   // a gap: another system had this hand (a lodged blade, the climb)
    if (!ran) { w.st.on = w.ws.on = false; w.haveReal = false; w.mo.n = 0; }
    w.qpc = q;

    // the real palm now. Free: the drawn one. Held: the controller's, with the palm's place in it as last seen free.
    const float pw[3] = { drawnHand[3], drawnHand[7], drawnHand[11] };
    float gl[3], real[3];
    if (!pinned) {
        float d[3];
        Sub(pw, gp, d);
        if (Len(d) < 0.08f) {
            for (int c = 0; c < 3; ++c) { w.L[c] = gc[c] * d[0] + gc[3 + c] * d[1] + gc[6 + c] * d[2]; }
            w.haveL = true;
        }
        if (!w.haveL) { w.held = false; return 0; }
        MulMV(gc, w.L, gl);
        for (int k = 0; k < 3; ++k) { real[k] = pw[k]; w.gap[k] = pw[k] - gp[k] - gl[k]; }
    } else {
        if (!w.haveL) { w.held = false; return 0; }
        MulMV(gc, w.L, gl);
        const float g = Len(w.gap), keep = ran && g > 0.3f * dt ? 1.0f - 0.3f * dt / g : 0.0f;
        for (int k = 0; k < 3; ++k) { w.gap[k] *= keep; real[k] = gp[k] + gl[k] + w.gap[k]; }
    }
    // one update on, by the last update's motion
    float dR[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 }, dp[3] = {};
    if (ran) {
        Sub(gp, w.gp, dp);
        if (Len(dp) > 0.20f) { dp[0] = dp[1] = dp[2] = 0.0f; }
        else {
            float tr = 0.0f, t[9];
            for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { t[3 * r + c] = gc[3 * r] * w.gc[3 * c] + gc[3 * r + 1] * w.gc[3 * c + 1] + gc[3 * r + 2] * w.gc[3 * c + 2]; } }
            tr = t[0] + t[4] + t[8];
            if (tr > 1.0f + 2.0f * 0.76f) { std::memcpy(dR, t, sizeof(dR)); }   // < ~40 deg in one update
        }
    }
    for (int k = 0; k < 3; ++k) { w.gp[k] = gp[k]; }
    std::memcpy(w.gc, gc, sizeof(w.gc));
    w.havePrev = true;
    float gl2[3], next[3];
    MulMV(dR, gl, gl2);
    for (int k = 0; k < 3; ++k) { next[k] = real[k] + dp[k] + gl2[k] - gl[k]; }
    // the weapon there
    float arm[3] = { H[3] - pw[0], H[7] - pw[1], H[11] - pw[2] }, arm2[3], P[12];
    MulMV(dR, arm, arm2);
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) { P[4 * r + c] = dR[3 * r] * H[c] + dR[3 * r + 1] * H[4 + c] + dR[3 * r + 2] * H[8 + c]; }
        P[4 * r + 3] = next[r] + arm2[r];
    }
    wbody::Pose pose;
    wbody::FromM34(P, &pose);
    {   // the weapon as the hand has it now, by the time the controller was there: the speed of any of its points
        float N[12];
        for (int k = 0; k < 12; ++k) { N[k] = H[k]; }
        for (int r = 0; r < 3; ++r) { N[4 * r + 3] = real[r] + arm[r]; }
        wbody::Pose is;
        wbody::FromM34(N, &is);
        wworld::Frame fr{};
        fr.on = RigTrackingFrameRead(fr.anchor, &fr.c, &fr.s, fr.head, nullptr) && wbody::Fin(fr.anchor, 3) && wbody::Fin(fr.head, 3);
        const float was = w.mo.n ? wworld::Dist(is.p, w.mo.h[0].p.p) : 0.0f;
        wworld::MotionNote(w.mo, 1000.0 * static_cast<double>(gripQpc > 0 ? gripQpc : q) / static_cast<double>(g_qpf), is, gp, &fr);
        static unsigned s_long = 0;
        if (was > wworld::kJumpPoseM && w.mo.n > 1 && s_long++ < 60) {
            LOG("[WBODY] %s hand: %s LONG STEP kept as motion: %.0f mm in %.0f ms, in the room %.0f, with the player %.0f (before test 13 its speed was dropped here for 150 ms)",
                side ? "LEFT" : "RIGHT", w.mesh, w.mo.stepM * 1000.0f, w.mo.stepMs, w.mo.ownM * 1000.0f, w.mo.carryM * 1000.0f);
        }
        const float palm[3] = {};
        wworld::PointVel(w.mo, palm, w.vHand);
    }

    // the bodies within its reach
    Gather(pose.p, now);
    static wbody::Shape near_[wbody::kMaxShapes];
    int ns = 0;
    const float margin = w.reach + 0.35f + Len(w.pub) + Len(dp) + (w.haveReal ? wworld::Dist(pose.p, w.real.p) : 0.0f);
    for (int i = 0; i < g_nAll && ns < wbody::kMaxShapes; ++i) {
        float c1[3], c2[3];
        if (wbody::SegSeg(pose.p, pose.p, g_all[i].a, g_all[i].b, c1, c2) < margin + g_all[i].r) { near_[ns++] = g_all[i]; }
    }

    // ---- L4: what is holstered is not here at all; what was just drawn is solid from the moment it stands clear ----
    if (w.ghost) {
        float elbow[3], fore[9], wrist[3], hr[9];
        const int in = wbody::StandsIn(pose, w.cap, w.nc, near_, ns);
        bool wall = false;
        if (in < 0 && cast) {
            const bool arm_ = RigArmAnchorRead(side, elbow, fore, wrist, hr, nullptr) && wbody::Fin(elbow, 3) && wworld::Dist(elbow, pose.p) < 1.2f;
            CastCtx cc = { cast, ctx };
            wall = !wworld::StandsFree(pose, w.shape, CastThunk, &cc, arm_ ? elbow : nullptr);
        }
        static unsigned s_draws = 0;
        if (!w.ghostAt) {
            w.ghostAt = now;
            if (s_draws++ < 200) {
                char where[40] = "a wall or an object";
                if (in >= 0) { char b[24]; BoneText(near_[in].bone, b, sizeof(b)); std::snprintf(where, sizeof(where), "a body's %s", b); }
                LOG("[WBODY] %s hand: %s DRAWN (it touched nothing while holstered): %s%s", side ? "LEFT" : "RIGHT", w.mesh, in < 0 && !wall ? "clear - solid at once" : "inside ",
                    in < 0 && !wall ? "" : where);
            }
        } else if (in < 0 && !wall && s_draws < 200) {
            LOG("[WBODY] %s hand: %s is out after %.2f s - solid now", side ? "LEFT" : "RIGHT", w.mesh, (now - w.ghostAt) / 1000.0f);
        }
        w.ghost = in >= 0 || wall;
        w.st.on = w.ws.on = false;
        w.haveReal = false;
        if (w.ghost) {
            w.held = w.wOn = false;
            w.entryAt = 0;
            for (int k = 0; k < 3; ++k) { hand[k] = next[k]; corr[k] = w.pub[k] = 0.0f; }
            WeaponTool& t = w.tool;
            t = WeaponTool{};          // dt 0: it pushes nothing
            for (int k = 0; k < 3; ++k) { t.a[k] = t.b[k] = pose.p[k]; }
            t.kg = WeaponBodyKg(side, heavy::ToolMassKg(heldType));
            return 1;
        }
    }

    // a thrust (or a head's point / edge on its way in) with the energy to break the skin goes in - the stab rule then holds it
    wbody::Entry e{};
    float paid = 0.0f, pierceMps = 0.0f, pierceCos = 1.0f;
    const physdmg::Profile* prof = PhysDmgProfileOfMesh(w.mesh);
    if (!w.tipAsked && prof) { w.tipAsked = true; OwnTip(w, *prof); }
    int tipI = -1;
    if (w.haveReal && ran && w.nTips > 0) {
        if (!(w.kg > 0.0f)) { w.kg = PhysDmgMassOfMesh(w.mesh); }
        for (int i = 0; i < w.nTips; ++i) {
            const tip::TipRow& r = w.tips[i];
            float ax[3];
            wbody::Rot(pose.q, r.axis, ax);
            float tv[3];
            if (!wworld::PointVel(w.mo, r.p, tv)) { continue; }   // a draw, a tracking jump: no thrust
            const wcut::Enter_ to = wcut::Enter(r, tv, ax, (w.kg > 0.0f ? w.kg : 1.0f) + PhysicalArmKg, EdgeAt(prof, r.p));
            if (to.on && to.depth + 0.10f > e.depth) {
                e.on = true;
                e.depth = to.depth + 0.10f;   // the bodies' balls are up to 10 cm fatter than the skin
                paid = to.depth; pierceMps = to.mps; pierceCos = to.cosA; tipI = i;
                for (int k = 0; k < 3; ++k) { e.tip[k] = r.p[k]; e.axis[k] = r.axis[k]; }
            }
        }
    }
    if (w.entryAt && now - w.entryAt > kEntryMs) { e.on = false; }

    BiteTick(w, near_, ns, ran ? dt : 0.014f);
    const wbody::Out o = wbody::Step(w.st, pose, w.cap, w.nc, near_, ns, e, ran ? dt : 0.014f, w.let, w.open ? w.nLet : 0);
    if (heldType >= 11 && heldType <= 17) {
        const wbody::Pose was = w.real;
        NearMiss(w, side, w.haveReal && ran && !o.reset ? &was : nullptr, pose, near_, ns, o.c.on || o.leftIn > 0.004f, w.wOn, ran ? dt : 0.014f, now);
    }
    w.real = pose;
    w.haveReal = true;
    if (e.on && o.leftIn > 0.004f && !o.reset) { if (!w.entryAt) { w.entryAt = now; } } else if (o.leftIn <= 0.002f && Len(o.corr) < kPinMinM) { w.entryAt = 0; w.pierced = false; }

    // ---- the contact: one line each, the touch in the hand, the lean ----
    const float depth = Len(o.corr);
    const bool letIn = w.entryAt != 0 && o.leftIn > 0.004f;
    if (o.c.on) { NoteTouch(side, o.c.id, now); }
    if (o.c.on || (letIn && w.open)) {
        char bone[24] = {};
        if (o.c.on) { BoneText(o.c.bone, bone, sizeof(bone)); }
        const Who* who = o.c.on ? WhoIs(o.c.id) : nullptr;
        const bool fresh = !w.open || (o.c.on && o.c.id != w.id);
        if (o.c.on && w.open && o.c.id != w.id) { CloseContact(side, " (on to the next body)"); }
        if (!w.open) {
            w.open = true;
            HeldHolderSay(side, "contact");
            w.at = now;
            w.leanAt = 0;
            w.id = o.c.id; w.bone = o.c.bone; w.bones = 1;
            w.live = who && who->live;
            w.depth = w.inM = 0.0f;
            w.entered = w.staggered = w.slid = false;
            strncpy_s(w.first, bone, _TRUNCATE);
            strncpy_s(w.last, bone, _TRUNCATE);
            w.once = wcut::Once{};
            w.once.at = now;
            w.again = wcut::Again{};
            w.cut = wcut::Out{};
            w.cut.feat = -1;
            w.along = w.across = 0.0f;
            w.nLet = 0;
            w.asked = false;
            w.bite = wcut::Bite{};
            for (int k = 0; k < 3; ++k) { w.way[k] = -o.c.n[k]; }
            WhyUnknown(w.mo, w.unknown, sizeof(w.unknown));
            if (w.unknown[0]) { PulseController(side ? kLeftHand : kRightHand, std::fmin(1.0f, 0.1f * PhysHapticScale), 50); w.buzzAt = now; }
        }
        // how the hand drives that point of the weapon: into the surface, and along it. HIT1: not known = judged when it is, not as zero
        float v[3], a[3], ql[4] = { -pose.q[0], -pose.q[1], -pose.q[2], pose.q[3] }, d[3];
        for (int k = 0; k < 3; ++k) { d[k] = o.c.p[k] - (pose.p[k] + o.corr[k]); }
        wbody::Rot(ql, d, a);
        const bool judge = !w.once.judged && wcut::JudgeNow(w.once, o.c.on, o.c.on && wworld::PointVel(w.mo, a, v), now);
        if (judge) {
            w.along = -wbody::Dot(v, o.c.n);
            for (int k = 0; k < 3; ++k) { v[k] += o.c.n[k] * w.along; }
            w.across = Len(v);
            // ---- W2: judged once, here ----
            w.live = who && who->live;
            wcut::In in{};
            in.prof = PhysDmgProfileOfMesh(w.mesh);
            for (int k = 0; k < 3; ++k) { in.p[k] = a[k]; }
            float vw[3];
            wworld::PointVel(w.mo, a, vw);
            wbody::Rot(ql, vw, in.v);
            wbody::Rot(ql, o.c.n, in.n);
            in.kg = WeaponBodyKg(side, heavy::ToolMassKg(heldType));
            in.r = LimbR(near_, ns, o.c.id, o.c.bone);
            w.cut = wcut::Judge(in, PhysDmgCfg());
            static unsigned s_noProf = 0;
            if (!in.prof && heldType >= 11 && heldType <= 17 && s_noProf++ < 60) { LOG("[WBODY] *** A BLOW WITH NO PROFILE: %s hand, %s: no edge, no point, a guessed weight", side ? "LEFT" : "RIGHT", w.mesh); }
            const float vl = Len(vw);
            for (int k = 0; k < 3; ++k) { w.way[k] = vl > 1.0e-3f ? vw[k] / vl : -o.c.n[k]; }
            if (w.cut.kind == wcut::Kind::Cut && heldType >= 11 && heldType <= 17) {
                wcut::BiteStart(w.bite, w.cut, in.r);
                w.bite.cap = HeadDepth(w);
                OpenLet(w, o.c.bone);
            }
            if (who && heldType >= 11 && heldType <= 17 && w.cut.st.damage > 0.0f) {
                float from[3];
                for (int k = 0; k < 3; ++k) { from[k] = o.c.p[k] + o.c.n[k] * 0.5f; }
                PhysDmgContact(side, who->ai, o.c.id, w.cut.st, wcut::KindName(w.cut.kind), bone, from);
            }
            PulseController(side ? kLeftHand : kRightHand, std::fmin(1.0f, (0.1f + 0.05f * std::fabs(w.along)) * PhysHapticScale), 50);
            w.buzzAt = now;
            if (w.unknown[0] && g_lines < 500) {
                ++g_lines;
                LOG("[WBODY] %s hand: %s on %s: speed NOT KNOWN at the touch (%s), JUDGED %llu ms later on %s: %.2f m/s into it -> %s %.0f J", side ? "LEFT" : "RIGHT", w.mesh, w.first,
                    w.unknown, now - w.once.at, bone, w.along, wcut::KindName(w.cut.kind), w.cut.energy);
            }
        }
        if (judge) {
            w.bones += o.c.bone != w.bone ? 1 : 0;
            w.bone = o.c.bone;
            strncpy_s(w.last, bone, _TRUNCATE);
        } else if (o.c.on && o.c.bone != w.bone) {
            w.bone = o.c.bone;
            ++w.bones;
            if (w.bite.on && w.bite.through && w.bite.e > 0.0f && o.c.bone != w.biteBone && w.cut.feat >= 0) {   // out of one limb, on to the next
                const physdmg::Profile* pf = PhysDmgProfileOfMesh(w.mesh);
                wcut::BiteNext(w.bite, pf ? 2.0f * pf->f[w.cut.feat].half : 0.1f, LimbR(near_, ns, o.c.id, o.c.bone));
                OpenLet(w, o.c.bone);
                // the rest of the blow is the next limb's: an arm held out does not save the head behind it
                wcut::Out rest = w.cut;
                rest.st.speed = rest.st.into = wcut::BiteMps(w.bite);
                physdmg::StrikeCfg c = PhysDmgCfg();
                c.minSpeed = wcut::kTouchMps;
                physdmg::Score(rest.st, c);
                if (who && rest.st.damage > 0.0f) {
                    float from[3];
                    for (int k = 0; k < 3; ++k) { from[k] = o.c.p[k] + o.c.n[k] * 0.5f; }
                    PhysDmgContact(side, who->ai, o.c.id, rest.st, "CUT", bone, from);
                }
            }
            strncpy_s(w.last, bone, _TRUNCATE);
        }
        w.lastAt = now;
        w.depth = std::fmax(w.depth, depth);
        w.inM = std::fmax(w.inM, o.leftIn);
        w.entered = w.entered || letIn;
        w.slid = w.slid || o.slid;
        if (Len(w.vHand) > 0.3f && now - w.buzzAt >= 60) {
            w.buzzAt = now;
            PulseController(side ? kLeftHand : kRightHand, std::fmin(0.5f, 0.03f + 0.03f * Len(w.vHand)), 20);
        }
        // the first try of the club, also when it is refused: each reason once, "too slow" again when a faster one comes
        if (o.c.on && fresh && heldType >= 0 && heldType <= 37 && ((0x2501FC0000ull >> heldType) & 1ull)) {
            static bool s_said[4] = {};
            static float s_best = -1.0f;
            float d[3], a[3], v[3], vh[3], root[3], ql[4] = { -pose.q[0], -pose.q[1], -pose.q[2], pose.q[3] };
            for (int k = 0; k < 3; ++k) { d[k] = gp[k] + dp[k] - pose.p[k]; }
            wbody::Rot(ql, d, root);
            for (int k = 0; k < 3; ++k) { d[k] = o.c.p[k] - (pose.p[k] + o.corr[k]); }
            wbody::Rot(ql, d, a);
            const bool moves = wworld::PointVel(w.mo, a, v) && wworld::PointVel(w.mo, root, vh);
            balance::Body bal = w.bal;
            if (!(bal.kg > 0.0f)) { bal.kg = WeaponBodyKg(side, heavy::ToolMassKg(heldType)); bal.i = std::fmax(bal.i, 0.02f * bal.kg); }
            const balance::Club c = moves ? balance::ClubOf(bal, root, a, -wbody::Dot(v, o.c.n), -wbody::Dot(vh, o.c.n), PushGrabArmMps(side), PhysicalArmKg) : balance::Club{};
            const int why = !GunClub ? 0 : !(who && who->live) ? 1 : !moves ? 2 : !c.hit ? 3 : now - w.clubAt <= 250 ? 4 : -1;
            static const char* const kWhy[5] = { "gun_club is off", "that body is not a living, standing enemy", "its speed is not known yet (just drawn, or the hand jumped)",
                                                 "too slow", "less than 0.25 s after the last blow" };
            static bool s_soon = false;
            const bool say = why == 3 ? c.mps > s_best + 0.5f : why == 4 ? !s_soon : why >= 0 && !s_said[why];
            if (say) {
                if (why == 3) { s_best = c.mps; } else if (why == 4) { s_soon = true; } else { s_said[why] = true; }
                LOG("[CLUB] %s hand: %s met a body's %s, NO blow: %s | %.1f m/s of its own, %.1f needed", side ? "LEFT" : "RIGHT", w.mesh, bone, kWhy[why], c.mps, balance::kClubMps);
            }
        }
        // M5: a gun's body is the hand's: the open hand's shove rules with the gun's own speed and weight, no shot. W4: swung, it is a club
        if ((GunBash || GunClub) && o.c.on && who && who->live && heldType >= 0 && heldType <= 37 && ((0x2501FC0000ull >> heldType) & 1ull)) {
            float d[3], a[3], v[3], vh[3], ql[4] = { -pose.q[0], -pose.q[1], -pose.q[2], pose.q[3] };
            float root[3];             // the hand on the gun, wherever it holds it
            for (int k = 0; k < 3; ++k) { d[k] = gp[k] + dp[k] - pose.p[k]; }
            wbody::Rot(ql, d, root);
            for (int k = 0; k < 3; ++k) { d[k] = o.c.p[k] - (pose.p[k] + o.corr[k]); }
            wbody::Rot(ql, d, a);
            if (wworld::PointVel(w.mo, a, v) && wworld::PointVel(w.mo, root, vh)) {
                const float kg = WeaponBodyKg(side, heavy::ToolMassKg(heldType));
                char said[200] = "";
                if (!(w.bal.kg > 0.0f) && kg > 0.0f && w.nc) { w.bal.kg = kg; w.bal.i = std::fmax(w.bal.i, 0.02f * kg); }   // no row: the usual weight of its kind
                const balance::Club club = balance::ClubOf(w.bal, root, a, -wbody::Dot(v, o.c.n), -wbody::Dot(vh, o.c.n), PushGrabArmMps(side), PhysicalArmKg);
                if (GunClub && fresh && club.hit && now - w.clubAt > 250) {   // one blow, one damage, by the game's collision hit: it staggers by itself
                    w.clubAt = now;
                    physdmg::Strike st;
                    st.speed = st.into = club.mps;
                    st.align = 1.0f;
                    physdmg::Rescore(st, physdmg::kBlunt, club.kg, PhysDmgCfg());
                    float from[3];
                    for (int k = 0; k < 3; ++k) { from[k] = o.c.p[k] + o.c.n[k] * 0.5f; }
                    PhysDmgContact(side, who->ai, o.c.id, st, "CLUB", bone, from);
                    PulseController(side ? kLeftHand : kRightHand, std::fmin(1.0f, 0.6f * PhysHapticScale), 60);
                    if (g_lines < 500) {
                        ++g_lines;
                        LOG("[CLUB] %s hand: %s on enemy %d's %s: %.1f m/s, %.2f kg behind it, %.0f J, %.2f m from the hand", side ? "LEFT" : "RIGHT", w.mesh, o.c.id, bone, club.mps,
                            club.kg, st.energy, wworld::Dist(a, root));
                    }
                }
                const bool ok = GunBash && now - w.clubAt > 600 && PushGrabGunBash(side, who->ai, reinterpret_cast<void*>(player), fresh, o.c.p, v, -wbody::Dot(v, o.c.n), -wbody::Dot(vh, o.c.n), kg, said, sizeof(said));
                if (ok) { w.staggered = true; w.leanAt = now; PulseController(side ? kLeftHand : kRightHand, std::fmin(1.0f, 0.5f * PhysHapticScale), 50); }
                if (said[0] && g_lines < 500) {
                    ++g_lines;
                    LOG("[BASH] %s hand: %s against enemy %d's %s: %s", side ? "LEFT" : "RIGHT", w.mesh, o.c.id, bone, said);
                }
            }
        }
        // the lean: a standing enemy has no ragdoll to push - held hard for a while, the game's own body bump moves it a step
        if (o.c.on && who && who->live && depth * kLeanNPerM >= kLeanStaggerN) {
            if (!w.leanAt) { w.leanAt = now; }
            if (now - w.leanAt >= kLeanMs) {
                w.leanAt = 0;
                int slot = 0;
                bool cooling = false;
                for (int i = 0; i < 8; ++i) {
                    if (g_lean[i].id == o.c.id && now < g_lean[i].until) { cooling = true; }
                    if (g_lean[i].until < g_lean[slot].until) { slot = i; }
                }
                if (!cooling) {
                    g_lean[slot].id = o.c.id;
                    g_lean[slot].until = now + kLeanCoolMs;
                    float origin[3];
                    for (int k = 0; k < 3; ++k) { origin[k] = o.c.p[k] + o.c.n[k] * 0.5f; }
                    const char* sw = "?";
                    const bool ok = !who->heavy && PushGrabStagger(who->ai, reinterpret_cast<void*>(player), origin, &sw);
                    w.staggered = w.staggered || ok;
                    if (g_lines < 500) {
                        ++g_lines;
                        LOG("[WBODY] %s hand: %s LEANED on enemy %d's %s with %.0f N for %llu ms -> %s", side ? "LEFT" : "RIGHT", w.mesh, o.c.id,
                            bone, depth * kLeanNPerM, kLeanMs, who->heavy ? "nothing: too heavy to move" : ok ? "staggered (the game's body bump)" : sw);
                    }
                }
            }
        } else if (!o.c.on || depth * kLeanNPerM < 0.8f * kLeanStaggerN) {
            w.leanAt = 0;
        }
    }

    // ---- HIT2, log only: did a new stroke come in inside this contact and get nothing? ----
    if (w.open && w.once.judged && heldType >= 11 && heldType <= 17) {
        if (o.c.on) {
            float d[3], ql[4] = { -pose.q[0], -pose.q[1], -pose.q[2], pose.q[3] };
            for (int k = 0; k < 3; ++k) { d[k] = o.c.p[k] - (pose.p[k] + o.corr[k]); w.tn[k] = o.c.n[k]; }
            wbody::Rot(ql, d, w.tp);
        }
        float v[3];
        const bool known = wworld::PointVel(w.mo, w.tp, v);
        const float into = -wbody::Dot(v, w.tn);
        if (wcut::NewStroke(w.again, w.once, known, o.c.on, letIn || w.pierced || (w.nLet > 0 && o.leftIn > 0.004f), into, depth, now)) {
            static unsigned s_n = 0;
            if (++s_n <= 80) {
                char b[24];
                BoneText(o.c.bone, b, sizeof(b));
                LOG("[WBODY] %s hand: %s NEW STROKE inside one contact (number %u in it, %u so far): %.2f m/s into %s, %llu ms after the judged blow -> nothing dealt (log only)",
                    side ? "LEFT" : "RIGHT", w.mesh, w.again.n, s_n, into, b, now - w.once.judgedAt);
            }
        }
    }

    // ---- S2: the blade that sits in the body now goes to the stab rule, with the weapon as it is drawn ----
    const bool sinks = e.on && tipI >= 0 && o.leftIn > 0.004f && !o.reset;
    const bool stuck = w.open && w.bite.on && w.bite.stopped && w.bite.let >= (w.bite.cap > 0.0f ? std::fmin(wcut::kSitsM, 0.8f * w.bite.cap) : wcut::kSitsM) && o.c.on;
    if (heldType >= 11 && heldType <= 17 && (sinks ? !w.pierced : stuck && !w.asked)) {
        wbody::Pose x = pose;
        float grip[3], gc2[9];
        for (int k = 0; k < 3; ++k) { x.p[k] += o.corr[k]; grip[k] = gp[k] + dp[k] + o.corr[k]; }
        for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { gc2[3 * r + c] = dR[3 * r] * gc[c] + dR[3 * r + 1] * gc[3 + c] + dR[3 * r + 2] * gc[6 + c]; } }
        WeaponStab& s = w.stab;
        s = WeaponStab{};
        if (sinks) {
            float tp[3], ax[3];
            wbody::Rot(x.q, e.tip, tp); wbody::Rot(x.q, e.axis, ax);
            for (int k = 0; k < 3; ++k) { tp[k] += x.p[k]; }
            int at = -1;
            for (int i = 0; i < ns; ++i) {   // the limb the tip is deepest in, along the blade, from its hitbox's surface
                if (near_[i].bone >= kBodyBones) { continue; }
                const float in = wcut::AlongIn(tp, ax, near_[i].a, near_[i].b, near_[i].r);
                if (in > s.hitM) { s.hitM = in; at = i; }
            }
            if (at >= 0 && s.hitM > 0.005f) {
                const Who* who = WhoIs(near_[at].id);
                int el = -1;
                char nb[24];
                s.skinM = 0.0f;
                if (who) { WeaponBodyBoneAt(who->ai, tp, &el, &s.skinM, nb, sizeof(nb)); }
                s.moreM = std::fmax(0.0f, std::fmin(0.35f, std::fmin(s.skinM, 0.12f) + paid));   // through what the hitbox has over the skin, then what the energy pays for
                s.hard = w.tips[tipI].kind != 0;
                s.moreM = lodge::HeadMore(s.hitM, s.moreM, s.hard);   // test 11: a swung axe bites, it does not bury itself
                s.depthM = s.hitM + s.moreM;
                s.mps = pierceMps;
                s.pullN = lodge::BodyPullN(paid, s.hard);
                w.chop = w.tips[tipI].kind == 1;
                for (int k = 0; k < 3; ++k) { s.outW[k] = -ax[k]; }
                if (Offer(w, side, near_[at].id, near_[at].bone, x, grip, gc2, now)) {
                    NoteTouch(side, near_[at].id, now);
                    const bool dealt = w.open && w.cut.st.damage > 0.0f && (now - w.once.judgedAt > 20 ||
                                       (w.chop && w.tips[tipI].edge && w.cut.kind == wcut::Kind::Cut));   // this contact's damage went out before the point went in, or it was that axe's cut
                    if (!dealt) {
                        physdmg::Strike st;
                        st.type = w.chop && w.tips[tipI].edge ? physdmg::kEdge : physdmg::kPoint;
                        st.mEff = (w.kg > 0.0f ? w.kg : 1.0f) + PhysicalArmKg;
                        st.speed = st.into = pierceMps;
                        st.align = pierceCos;
                        physdmg::StrikeCfg c = PhysDmgCfg();
                        c.minSpeed = 0.0f;   // the tip model has judged it
                        physdmg::Score(st, c);
                        float from[3];
                        for (int k = 0; k < 3; ++k) { from[k] = tp[k] - ax[k] * 0.5f; }
                        PhysDmgContact(side, who->ai, who->id, st, w.chop ? "CHOP" : "PIERCE", s.bone, from);   // a blunt or cut judged for this same contact is replaced, not added
                    }
                    w.pierced = w.asked = true;
                    if (w.open && !w.once.judged) { w.once.judged = true; w.once.judgedAt = now; }   // the point was this contact's blow
                }
            }
        } else {
            s.edge = true;
            s.hitM = s.depthM = w.bite.let;
            s.mps = w.cut.into;
            s.hard = HoldsHard(w);
            s.pullN = lodge::BodyPullN(w.bite.let, s.hard);
            for (int k = 0; k < 3; ++k) { s.outW[k] = -w.way[k]; }
            Offer(w, side, w.id, w.biteBone, x, grip, gc2, now);
            w.asked = true;
        }
    }

    // the world, from where the bodies leave it: what is solid for everybody has the last word
    wbody::Pose at = pose;
    for (int k = 0; k < 3; ++k) { at.p[k] += o.corr[k]; }
    float own[3];
    OwnBody(w, side, heldType, at, ran ? dt : 0.014f, own);
    for (int k = 0; k < 3; ++k) { at.p[k] += own[k]; w.st.drawn.p[k] = at.p[k]; }
    wworld::Out wo{};
    if (cast) {
        float elbow[3], fore[9], wrist[3], hr[9];
        const bool arm_ = RigArmAnchorRead(side, elbow, fore, wrist, hr, nullptr) && wbody::Fin(elbow, 3) && wworld::Dist(elbow, pose.p) < 1.2f;
        CastCtx cc = { cast, ctx };
        const LONGLONG t0 = Qpc();
        wo = wworld::Step(w.ws, at, w.shape, CastThunk, &cc, arm_ ? elbow : nullptr, ran ? dt : 0.014f);
        const LONGLONG t1 = Qpc() - t0;
        g_cost.qpc += t1; g_cost.rays += static_cast<unsigned>(wo.rays); ++g_cost.n; g_cost.worst = t1 > g_cost.worst ? t1 : g_cost.worst;
        g_cost.freed += wo.freed ? 1u : 0u;
        for (int k = 0; k < 3; ++k) { w.st.drawn.p[k] = at.p[k] + wo.corr[k]; if (w.own.on) { w.own.drawn.p[k] = w.st.drawn.p[k]; } }
        WorldContact(w, side, heldType, wo, now, dt);
        CostLine(now);
    }
    float all[3];
    for (int k = 0; k < 3; ++k) { all[k] = o.corr[k] + own[k] + wo.corr[k]; }
    w.held = Len(all) > kPinMinM;
    for (int k = 0; k < 3; ++k) { hand[k] = next[k]; corr[k] = all[k]; w.pub[k] = w.held ? all[k] : 0.0f; }
    // the weapon as drawn, for who pushes with it
    WeaponTool& t = w.tool;
    const float o3[3] = {};
    float tipL[3] = {};
    for (int i = 0; i < w.nc; ++i) { if (Len(w.cap[i].a) > Len(tipL)) { std::memcpy(tipL, w.cap[i].a, sizeof(tipL)); } if (Len(w.cap[i].b) > Len(tipL)) { std::memcpy(tipL, w.cap[i].b, sizeof(tipL)); } }
    wbody::Rot(pose.q, tipL, t.b);
    for (int k = 0; k < 3; ++k) { t.a[k] = pose.p[k] + w.pub[k]; t.b[k] += t.a[k]; }
    wworld::PointVel(w.mo, o3, t.va);
    wworld::PointVel(w.mo, tipL, t.vb);
    t.kg = WeaponBodyKg(side, heavy::ToolMassKg(heldType));
    t.dt = ran ? dt : 0.0f;
    t.worldM = wo.on ? Len(wo.corr) : 0.0f;
    t.world = w.wOn;
    return w.held ? 2 : 1;
}

}  // namespace dlvr
