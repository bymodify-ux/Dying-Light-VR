// heavyprop.cpp - heavy world objects: unfixed, held by the point, tipped, lifted at one end, rolled, steered, rolled through enemies,
// kicked (heavyprop.h; the rules in heavyprop_logic.h). Round C of the physics combat plan.
#include "heavyprop.h"
#include "cart.h"              // CartBarAt
#include "barpull.h"           // R4

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "heavyprop_logic.h"
#include "regrip.h"         // RegripHandBusy - a hand sliding a weapon is not a free hand
#include "bodygrab.h"      // ObjectsNear / BodyNear / BodyPtr / PushBody / PhysProbe / WakePhysics / IsAi / ObjectId / ObjectAlive
#include "boneblend.h"     // RigGripWorldRead, RigTrackingFrameRead
#include "climbing.h"      // ClimbOwnsArms
#include "controllers.h"   // GetControllerSqueeze, PulseController
#include "fistswap.h"      // FistSwapHandVelocity, FistSwapLiveObject, FistSwapHandEmpty
#include "handcoll.h"      // HandCollisionHeavyOf
#include "impact.h"        // ImpactNoteTouch
#include "lidhand.h"       // LidHandCarrying
#include "palmlay_logic.h"  // G3
#include "physhold.h"       // G1 / G2: safe hands, the joint hold
#include "playerbody.h"     // LimbWeigh
#include "propopen.h"       // G4
#include "proppush_logic.h" // G5
#include "physworld.h"     // PhysWorldRayOwner, PhysWorldHolding, PhysWorldHoldingObject
#include "propguard.h"     // F1: PropAnchored before every wake, PropGuardWrote after every write
#include "propguard_logic.h"
#include "propkick.h"       // K1
#include "propindex.h"     // PropIndexNear - the shared prop map (no radius scans here)
#include "propindex_logic.h"
#include "propphys_logic.h" // P2: WeighedDown (the climbing rule), ActorShove (actors push props)
#include "pushgrab.h"      // PushGrabHandActive
#include "propstab.h"      // P1: a weapon lodged in a prop - the grip, the press and the blow stand down
#include "solids_logic.h"   // N2: a tool against all the solids of a prop
#include "stabstick.h"     // StabStickHolds
#include "offhand.h"       // OffHandGripping - both hands on a left weapon
#include "twohand.h"       // TwoHandGripping - both hands on a right weapon
#include "weaponbody.h"    // WeaponBodyGhost - a weapon drawn inside something
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

// The settings (HeavyProps, HeavyUnfix, HeavyLightMaxKg, HeavyHandForceN, HeavyGripReachM, HeavyRoll, HeavyRollResistance, HeavyImpactMinMps, HeavyRollThrough, HeavyKick, HeavyWakeMomentum, HeavyBlasts, WeaponBodies, WeaponStrikeScale, WeaponPressN) live in physsettings.inc since the DLX split: the layer owns them, plugin.cpp mirrors them.

namespace {

using heavy::V3;

// ---- the engine's rigid body / model calls (exports of engine_x64_rwdi.dll) ----
using Vec3RetFn = float*(__fastcall*)(void*, float*, const float*);   // vec3 (hidden return) f(const vec3&) const
using Vec3RefFn = const float*(__fastcall*)(void*);                   // const vec3& f() const
using SetVecFn = void(__fastcall*)(void*, const float*);
using IntFn = int(__fastcall*)(void*);
using StrRetFn = void*(__fastcall*)(void*, void*);                    // string_base (hidden return) f() const
using ExtRefFn = const float*(__fastcall*)(void*);                    // const extents& f() const
using FreeFn = void(__cdecl*)(void*);

Vec3RetFn g_w2l = nullptr, g_l2w = nullptr, g_pointVel = nullptr, g_vecL2w = nullptr;
Vec3RefFn g_linVel = nullptr, g_angVel = nullptr;
SetVecFn  g_setLin = nullptr, g_setAng = nullptr;
IntFn     g_contacts = nullptr;
StrRetFn  g_meshName = nullptr;
ExtRefFn  g_extLocal = nullptr, g_extWorld = nullptr;
using MtxRefFn = const float*(__fastcall*)(void*);                    // const mtx34& f() const (row-major 3x4, translation in [3][7][11])
using InvMtxFn = void(__fastcall*)(void*, float*);                    // void f(mtx34&) const
using ElemCountFn = unsigned(__fastcall*)(void*);
using ElemExtFn = void*(__fastcall*)(void*, float*, int);             // extents (hidden return) f(int) const
using ElemMtxFn = const float*(__fastcall*)(void*, int);              // const mtx34& f(int) const
using ElemNameFn = const char*(__fastcall*)(void*, int);
MtxRefFn    g_worldX = nullptr;
InvMtxFn    g_invWorldX = nullptr;
ElemCountFn g_elemCount = nullptr;
ElemExtFn   g_elemExt = nullptr;
ElemMtxFn   g_elemWorld = nullptr;
ElemNameFn  g_elemName = nullptr;
FreeFn    g_free = nullptr;
int g_ready = 0;   // 0 not tried, 1 ready, -1 missing

bool Ready()
{
    if (g_ready) { return g_ready > 0; }
    HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    auto get = [&](const char* n) { return en ? GetProcAddress(en, n) : nullptr; };
    g_w2l = reinterpret_cast<Vec3RetFn>(get("?PointWorldToLocal@IPhBody@@QEBA?AVvec3@@AEBV2@@Z"));
    g_l2w = reinterpret_cast<Vec3RetFn>(get("?PointLocalToWorld@IPhBody@@QEBA?AVvec3@@AEBV2@@Z"));
    g_pointVel = reinterpret_cast<Vec3RetFn>(get("?GetPointVel@IPhBody@@QEBA?AVvec3@@AEBV2@@Z"));
    g_vecL2w = reinterpret_cast<Vec3RetFn>(get("?VectorLocalToWorld@IPhBody@@QEBA?AVvec3@@AEBV2@@Z"));
    g_linVel = reinterpret_cast<Vec3RefFn>(get("?GetLinearVel@IPhBody@@QEBAAEBVvec3@@XZ"));
    g_angVel = reinterpret_cast<Vec3RefFn>(get("?GetAngularVel@IPhBody@@QEBAAEBVvec3@@XZ"));
    g_setLin = reinterpret_cast<SetVecFn>(get("?SetLinearVel@IPhBody@@QEAAXAEBVvec3@@@Z"));
    g_setAng = reinterpret_cast<SetVecFn>(get("?SetAngularVel@IPhBody@@QEAAXAEBVvec3@@@Z"));
    g_contacts = reinterpret_cast<IntFn>(get("?GetNumContactJoints@IPhBody@@QEBAHXZ"));
    g_meshName = reinterpret_cast<StrRetFn>(get("?GetMeshName@IModelObject@@QEBA?AV?$string_base@D@ttl@@XZ"));
    g_extLocal = reinterpret_cast<ExtRefFn>(get("?GetExtentsLocal@IControlObject@@QEBAAEBVextents@@XZ"));
    g_extWorld = reinterpret_cast<ExtRefFn>(get("?GetExtentsInWorld@IControlObject@@QEBAAEBVextents@@XZ"));
    g_worldX = reinterpret_cast<MtxRefFn>(get("?GetWorldXform@IControlObject@@QEBAAEBVmtx34@@XZ"));
    g_invWorldX = reinterpret_cast<InvMtxFn>(get("?GetInvWorldXform@IControlObject@@QEBAXAEAVmtx34@@@Z"));
    g_elemCount = reinterpret_cast<ElemCountFn>(get("?GetMeshElementsMatricesCount@IModelObject@@QEBAIXZ"));
    g_elemExt = reinterpret_cast<ElemExtFn>(get("?GetElementExtentsLocal@IModelObject@@QEBA?AVextents@@H@Z"));
    g_elemWorld = reinterpret_cast<ElemMtxFn>(get("?GetElementWorldMatrix@IModelObject@@QEBAAEBVmtx34@@H@Z"));
    g_elemName = reinterpret_cast<ElemNameFn>(get("?GetElementNameCStr@IModelObject@@QEBAPEBDH@Z"));
    HMODULE crt = GetModuleHandleA("ucrtbase.dll");
    g_free = crt ? reinterpret_cast<FreeFn>(GetProcAddress(crt, "free")) : nullptr;
    const bool core = g_w2l && g_l2w && g_pointVel && g_vecL2w && g_linVel && g_angVel && g_setLin && g_setAng && g_contacts;
    g_ready = core ? 1 : -1;
    // [PROBE: HEAVY] gate=heavy_props  site=FLAT  log-only=no
    LOG("[HEAVY] %s - rigid body calls %s; mesh names %s; extents %s/%s; the crt's free %s",
        core ? "READY" : "*** REFUSED: an IPhBody export is missing - heavy objects off ***", core ? "resolved" : "MISSING",
        g_meshName ? "yes" : "no", g_extLocal ? "local" : "-", g_extWorld ? "world" : "-", g_free ? "yes" : "no (mesh names skipped)");
    return core;
}

bool Fin(V3 a) { return heavy::Finite(a); }
V3 ToV(const float a[3]) { return { a[0], a[1], a[2] }; }
void FromV(V3 v, float o[3]) { o[0] = v.x; o[1] = v.y; o[2] = v.z; }

bool CallVec(Vec3RetFn fn, void* body, V3 in, V3* out)
{
    __try {
        float r[3] = {};
        const float i[3] = { in.x, in.y, in.z };
        fn(body, r, i);
        *out = { r[0], r[1], r[2] };
        return Fin(*out);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool CallRef(Vec3RefFn fn, void* body, V3* out)
{
    __try {
        const float* q = fn(body);
        if (!q) { return false; }
        *out = { q[0], q[1], q[2] };
        return Fin(*out);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool CallSet(SetVecFn fn, void* body, V3 v)
{
    if (!Fin(v)) { return false; }
    __try {
        const float a[3] = { v.x, v.y, v.z };
        fn(body, a);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
int Contacts(void* body)
{
    __try { return g_contacts(body); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
// extents: two vec3 (min, max); a vec4-padded layout is tried too. False = unreadable / not a box.
bool ReadExtents(ExtRefFn fn, void* obj, float mn[3], float mx[3])
{
    if (!fn) { return false; }
    __try {
        const float* e = fn(static_cast<char*>(obj) + 24);
        if (!e) { return false; }
        for (int layout = 0; layout < 2; ++layout) {
            const int o = layout ? 4 : 3;
            bool ok = true;
            for (int k = 0; k < 3; ++k) {
                mn[k] = e[k];
                mx[k] = e[o + k];
                if (!std::isfinite(mn[k]) || !std::isfinite(mx[k]) || mx[k] < mn[k] || mx[k] - mn[k] > 50.0f) { ok = false; }
            }
            if (ok) { return true; }
        }
        return false;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// the object's class by its RTTI (".?AVGasTankObject@@" -> "GasTankObject")
void ClassName(void* obj, char* out, size_t n)
{
    std::snprintf(out, n, "?");
    __try {
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(obj);
        const uintptr_t col = *reinterpret_cast<const uintptr_t*>(vt - 8);
        if (*reinterpret_cast<const uint32_t*>(col) != 1) { return; }
        const uint32_t td = *reinterpret_cast<const uint32_t*>(col + 12), self = *reinterpret_cast<const uint32_t*>(col + 20);
        const char* name = reinterpret_cast<const char*>(col - self + td + 16);
        if (std::strncmp(name, ".?AV", 4) != 0) { return; }
        size_t i = 0;
        for (const char* p = name + 4; *p && *p != '@' && i + 1 < n; ++p) { out[i++] = *p; }
        out[i] = 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { std::snprintf(out, n, "?"); }
}
void MeshName(void* obj, char* out, size_t n)
{
    out[0] = 0;
    if (!g_meshName || !g_free) { return; }
    struct Str { char* p; uint32_t len, cap; } s{ nullptr, 0, 0 };
    __try {
        g_meshName(obj, &s);
        if (s.p) {
            size_t i = 0;
            for (; i + 1 < n && i < s.len && s.p[i]; ++i) { out[i] = s.p[i]; }
            out[i] = 0;
            g_free(s.p);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { out[0] = 0; }
}
void Buzz(int h, float amp, int ms) { PulseController(h ? kLeftHand : kRightHand, amp > 1.0f ? 1.0f : amp, ms); }

// ---- the objects this knows (seen by a hand, held, or round and near) ----
struct Known {
    void* obj = nullptr;
    int   id = -1;
    char  cls[40] = {}, mesh[64] = {};
    float size[3] = {};
    float lmn[3] = {}, lmx[3] = {};   // the local box itself (the contact shape)
    bool  sized = false;
    heavy::Shape shape;
    bool  rollable = false;   // round by its box and by its mesh's name
    float mass = 0.0f;
    ULONGLONG seenMs = 0, playerMs = 0, noteMs = 0, prevMs = 0;
    V3    prevV, prevW;
    bool  prevOk = false;
    float keep = 0.0f;       // roll-through: the share of v0 / w0 kept until carryUntil
    V3    v0, w0;
    ULONGLONG carryUntil = 0;
    bool  rollSaid = false;
};
constexpr int kKnown = 24;
Known g_k[kKnown];
void* g_seen[64] = {};
int g_seenAt = 0;
bool SeenBefore(void* o)
{
    for (void* s : g_seen) { if (s == o) { return true; } }
    g_seen[g_seenAt] = o;
    g_seenAt = (g_seenAt + 1) % 64;
    return false;
}
// objects found not worth a slot (not single-body physics, light and not round), skipped by the 10 m scan for 10 s
struct Skip { void* obj; int id; ULONGLONG until; };
Skip g_skip[384] = {};
bool Skipped(void* o, int id, ULONGLONG now)
{
    for (const Skip& s : g_skip) { if (s.obj == o && s.id == id && now < s.until) { return true; } }
    return false;
}
void MarkSkip(void* o, int id, ULONGLONG now)
{
    Skip* slot = &g_skip[0];
    for (Skip& s : g_skip) { if (s.until < slot->until) { slot = &s; } }
    *slot = Skip{ o, id, now + 10000 };
}
bool g_missSq[2] = {};
unsigned g_missLines = 0;
ULONGLONG g_missPend[2] = {};     // P3: a press that found no prop, judged 300 ms later
float g_missAt[2][3] = {};
ULONGLONG g_swapTryMs[2] = {};
unsigned g_swapLines = 0;
unsigned g_hazardLines = 0;
unsigned g_seeLines = 0, g_rollLines = 0, g_hitLines = 0, g_gripLines = 0;

Known* Find(const void* o)
{
    if (!o) { return nullptr; }
    for (Known& k : g_k) { if (k.obj == o) { return &k; } }
    return nullptr;
}
// Learn an object (class, mesh, local box -> shape) once. Null = no room.
Known* Learn(void* o, float mass, ULONGLONG now)
{
    Known* k = Find(o);
    int id = -1;
    BodyGrabObjectId(o, &id);
    if (k && k->id != id) { *k = Known{}; k = nullptr; }
    if (!k) {
        for (Known& c : g_k) { if (!c.obj) { k = &c; break; } }
        if (!k) {   // evict the longest unseen
            k = &g_k[0];
            for (Known& c : g_k) { if (c.seenMs < k->seenMs) { k = &c; } }
            *k = Known{};
        }
        k->obj = o;
        k->id = id;
        ClassName(o, k->cls, sizeof(k->cls));
        MeshName(o, k->mesh, sizeof(k->mesh));
        float mn[3], mx[3];
        if (ReadExtents(g_extLocal, o, mn, mx)) {
            for (int i = 0; i < 3; ++i) { k->size[i] = mx[i] - mn[i]; k->lmn[i] = mn[i]; k->lmx[i] = mx[i]; }
            k->sized = true;
            k->shape = heavy::ClassifyShape(k->size);
            k->rollable = heavy::Rollable(k->shape, g_meshName && g_free ? k->mesh : nullptr);
        }
    }
    if (mass > 0.0f) { k->mass = mass; }
    k->seenMs = now;
    return k;
}
const char* ShapeName(const Known& k)
{
    if (!k.sized) { return "unknown size"; }
    if (k.shape.kind != heavy::Kind::Round) { return "box"; }
    if (!k.rollable) { return "round-ish box, NOT rolled (its name is not a round thing)"; }
    return k.shape.axis == 1 ? "ROUND, rolls (axis up as placed)" : "ROUND, rolls (axis level as placed)";
}

// ---- the hold ----
struct Grip {
    void* obj = nullptr;
    int   id = -1;
    int   body = -1;
    V3    local;              // the held point, body-local
    float mass = 0.0f;
    ULONGLONG at = 0, buzzMs = 0, logMs = 0, noteMs = 0, wakeUntil = 0;
    float peak = 0.0f;
    bool  waking = false;
    bool  limb = false;       // H2: a severed limb
    bool  joint = false;      // G2: physhold.cpp holds it (else this file's spring)
    bool  pushOnly = false;   // too heavy to lift (PropIndexHoldOf == 2): the hand pushes, pulls and tips it, never lifts it
};
Grip g_g[2];
void* volatile g_cand[2] = { nullptr, nullptr };
volatile LONG64 g_candMs[2] = { 0, 0 };
volatile LONG g_claim[2] = { 0, 0 };
void* volatile g_claimObj[2] = { nullptr, nullptr };
ULONGLONG g_scanMs[2] = { 0, 0 };
SRWLOCK g_pinLock = SRWLOCK_INIT;
bool g_pinOn[2] = {};
float g_pinPos[2][3] = {}, g_pinRot[2][9] = {};
ULONGLONG g_pinMs[2] = {};

// turns (G2's hold): the pin holds the palm's PLACE only (kPinShaft). A pin with a rotation is read back as the hand's own by RigGripWorldRead (boneblend
// puts it in before it publishes the grip): test 43's hold followed the prop instead of the wrist from its second update on.
int g_pinMode[2] = { 1, 1 };   // boneblend's: 1 kPinGrip = place and turn, 4 kPinRimHold = place and the DRAWN hand's turn (G3), 5 kPinShaft = place only
// H2: the severed limb under a hand and its id (pad thread), and whether this hand's joint hold takes limbs now (game thread; a hand with a weapon in it
// does not, body grab drags the limb as before)
volatile LONG g_limbsOn[2] = {};
void* volatile g_limbCand[2] = {};
volatile LONG g_limbId[2] = {};
volatile LONG64 g_limbMs[2] = {};
void Pin(int h, bool on, const float p[3] = nullptr, const float r[9] = nullptr, int mode = 1)
{
    AcquireSRWLockExclusive(&g_pinLock);
    g_pinOn[h] = on;
    g_pinMode[h] = mode;
    if (on) {
        for (int i = 0; i < 3; ++i) { g_pinPos[h][i] = p[i]; }
        for (int i = 0; i < 9; ++i) { g_pinRot[h][i] = r[i]; }
        g_pinMs[h] = GetTickCount64();
    }
    ReleaseSRWLockExclusive(&g_pinLock);
}

heavy::GripConfig GripCfg()
{
    heavy::GripConfig c;
    c.handCapN = HeavyHandForceN;
    return c;
}

// G3: what was set down, looked at once more a second later
struct PutDown { void* obj = nullptr; int id = -1, body = -1; V3 at; ULONGLONG ms = 0; };
PutDown g_put[4];
unsigned g_putLines = 0;
void PutDownTick(ULONGLONG now)
{
    for (PutDown& p : g_put) {
        if (!p.obj || now - p.ms < 1000) { continue; }
        float c[3], v[3];
        if (g_g[0].obj != p.obj && g_g[1].obj != p.obj && BodyGrabObjectAlive(p.obj, p.id) && BodyGrabBodyVel(p.obj, p.body, c, v) && g_putLines < 60) {
            ++g_putLines;
            LOG("[PROP-HOLD] SET DOWN %p, 1 s later: it moved %.0f mm since the hand let go, now at %.2f m/s", p.obj, heavy::Len(heavy::Sub(ToV(c), p.at)) * 1000.0f, heavy::Len(ToV(v)));
        }
        p = PutDown{};
    }
}

// P13: two hands never open in the same update: the one that let go of this prop first, a moment ago, still counts for the throw.
constexpr ULONGLONG kBothMs = 250;
struct FirstOff { void* obj = nullptr; ULONGLONG ms = 0; } g_firstOff;

void GripEnd(int h, const char* why)
{
    Grip& g = g_g[h];
    if (g.obj) {
        if (Known* k = Find(g.obj)) { k->playerMs = GetTickCount64(); }
        ImpactNoteTouch(g.obj);
        if (g.joint) {
            HoldEnd(h, why);
            // it keeps its own speed, no faster than a person throws this weight - unless the other hand still has it
            float c[3], v[3];
            const float real = PropIndexRealKg(g.obj);   // its real weight may have been written after the grip
            const ULONGLONG offMs = GetTickCount64();
            const bool both = g_firstOff.obj == g.obj && offMs - g_firstOff.ms <= kBothMs;
            g_firstOff = FirstOff{};
            if (g_g[1 - h].obj == g.obj) { g_firstOff = { g.obj, offMs }; }
            const float cap = PropThrowSpeedCap(real > 0.0f ? real : g.mass, both);
            if (g_g[1 - h].obj != g.obj && cap > 0.0f && BodyGrabObjectAlive(g.obj, g.id) && BodyGrabBodyVel(g.obj, g.body, c, v) && heavy::Len(ToV(v)) > cap) {
                const float sp = heavy::Len(ToV(v));
                void* body = BodyGrabBodyPtr(g.obj, g.body);
                if (body && CallSet(g_setLin, body, heavy::Mul(ToV(v), cap / sp))) { LOG("[PROP-HOLD] its speed at the let-go CAPPED %.1f -> %.1f m/s (%.1f kg, %s)", sp, cap, g.mass, both ? "two hands" : "one hand"); }
            }
            // G3: let go slowly while it stands on something = it stands. The hand's last tremble is no throw.
            float w[3];
            void* put = PropPalmLay && g_g[1 - h].obj != g.obj && BodyGrabObjectAlive(g.obj, g.id) && BodyGrabBodyVel(g.obj, g.body, c, v) && HeavyPropBodyMotion(g.obj, g.body, c, v, w)
                            ? BodyGrabBodyPtr(g.obj, g.body) : nullptr;
            const int on = put ? Contacts(put) : 0;
            if (put && lay::PutDown(on, heavy::Len(ToV(v)), heavy::Len(ToV(w)))) {
                const bool ok = CallSet(g_setLin, put, {}) && CallSet(g_setAng, put, {});
                PutDown* s = &g_put[0];
                for (PutDown& p : g_put) { if (p.ms < s->ms) { s = &p; } }
                *s = { g.obj, g.id, g.body, ToV(c), GetTickCount64() };
                LOG("[PROP-HOLD] SET DOWN %p on %d contacts (it had %.2f m/s, %.2f rad/s)%s", g.obj, on, heavy::Len(ToV(v)), heavy::Len(ToV(w)), ok ? "" : " *** its speed could not be taken away ***");
            }
        }
        HoldNote(h, nullptr, -1, -1);
        LOG("[HEAVY] %s hand let go of %p (%.0f kg) after %.1f s, peak strain %.0f%% - %s", h ? "LEFT" : "RIGHT", g.obj, g.mass,
            (GetTickCount64() - g.at) / 1000.0f, g.peak * 100.0f, why);
    }
    g = Grip{};
    Pin(h, false);
}

bool HandFree(uintptr_t player, int h)
{
    return !BarPullHandActive(h) && FistSwapHandEmpty(player, h) && !ClimbOwnsArms() && !BodyGrabHandActive(1 - h) && !PushGrabHandActive(1 - h) &&
           !LidHandCarrying(h) && !PhysWorldHolding(h) && !RegripHandBusy(h) && !PropStabLodged(h) && !StabStickLodged(h);
}

// The grip starts on the claimed object: wake it if frozen, then hold the point the hand is on.
void GripStart(uintptr_t player, int h, void* o, V3 hand, ULONGLONG now)
{
    Grip& g = g_g[h];
    unsigned pend = 0;
    bool running = false;
    PropHit live;
    if (o == InterlockedCompareExchangePointer(&g_limbCand[h], nullptr, nullptr) && !BodyGrabObjectAlive(o, g_limbId[h])) {   // gone since the pad thread saw it
        InterlockedExchangePointer(&g_claimObj[h], nullptr);
        return;
    }
    const bool limb = BodyGrabIsRelict(o);   // H2: freshly cut, the index may not have it yet
    if (limb) { if (!PropIndexGet(o, &live)) { live.mesh = "a severed limb"; } }
    else if (!PropIndexGet(o, &live) || PropAnchored(o)) { InterlockedExchangePointer(&g_claimObj[h], nullptr); return; }   // not indexed, destroyed (test 28c) or part of the level (F1)
    if (BodyGrabPhysProbe(o, &pend, &running) != 1) { InterlockedExchangePointer(&g_claimObj[h], nullptr); return; }
    if (!running) {
        if (!HeavyUnfix) { InterlockedExchangePointer(&g_claimObj[h], nullptr); return; }
        if (!g.waking) {
            const char* why = "?";
            PropGuardWrote(o, propguard::kGrip);   // test 6 H2: the hand's wake is the player's, before the grip's first write
            const int r = BodyGrabWakePhysics(o, &why);
            char cls[40];
            ClassName(o, cls, sizeof(cls));
            // [PROBE: HEAVY] gate=heavy_unfix  site=FLAT  log-only=no
            LOG("[HEAVY] UNFIX %s %p (%s): %s", cls, o, r == 1 ? "physics started" : r == 0 ? "not woken" : "*** FAULT ***", why);
            if (r < 0 || (r == 0 && !std::strstr(why, "queued"))) { InterlockedExchangePointer(&g_claimObj[h], nullptr); return; }
            g.waking = true;
            g.wakeUntil = now + 500;
            if (r == 0) { return; }   // queued: retried next update
        } else if (now > g.wakeUntil) {
            LOG("[HEAVY] UNFIX %p gave up - its physics did not start within 0.5 s", o);
            g = Grip{};
            InterlockedExchangePointer(&g_claimObj[h], nullptr);
            return;
        } else {
            return;
        }
    }
    PropIndexWeighNow(o);   // before anything reads its mass
    PropOpenNow(o);         // G4: a bucket woken by this hand is open before it is held
    const float hp[3] = { hand.x, hand.y, hand.z };
    // P3 HANDLES AS GRAB POINTS: a handle part within 12 cm of the palm takes the grip (a jerry can by its handle, a toolbox by its bar)
    float hw[3];
    const char* handleName = nullptr;
    V3 holdPt = hand;
    float snapM = 0.0f;
    PropPhysInfo fam;
    if (!limb && PropIndexHandleAt(o, hp, 0.12f, hw, &handleName) && PropPalmLay && !lay::RealHandle(handleName, PropIndexPhys(o, &fam) ? fam.key : nullptr)) { handleName = nullptr; }
    if (!limb && !handleName && CartBarAt(o, hp, 0.15f, hw)) { handleName = "the cart's bar"; }   // public test 2: a hand near the bar takes the bar
    if (handleName) {
        holdPt = ToV(hw);
        snapM = heavy::Len(heavy::Sub(holdPt, hand));
    }
    // G1: no handle there - the point of its real surface nearest the palm, or no grip at all (test 41: a bucket held by the air 0.42 m from it)
    const char* how = handleName ? "a handle" : "the palm";
    float surfGap = snapM, into[3] = {};
    if (PropSafeHands && !handleName) {
        float sp[3];
        if (!HoldSurfacePoint(player, o, hp, limb ? std::fmax(HeavyGripReachM, 0.15f) : HeavyGripReachM, sp, &surfGap, &how, into)) {
            if (g_gripLines < 200) {
                ++g_gripLines;
                LOG("[PROP-HOLD] %s hand: NO GRIP on %p '%s' - its surface is %.2f m from the palm (%s), the reach is %.2f", h ? "LEFT" : "RIGHT", o, live.mesh, surfGap, how, HeavyGripReachM);
            }
            g = Grip{};
            InterlockedExchangePointer(&g_claimObj[h], nullptr);
            return;
        }
        holdPt = ToV(sp);
    }
    float com[3], m = 0.0f;
    int bi = -1;
    void* body = nullptr;
    V3 local;
    if (BodyGrabBodyNear(o, hp, &bi, com, &m) != 1 || !(body = BodyGrabBodyPtr(o, bi)) || !CallVec(g_w2l, body, holdPt, &local)) {
        LOG("[HEAVY] %s hand's grip on %p refused - no body to hold", h ? "LEFT" : "RIGHT", o);
        g = Grip{};
        InterlockedExchangePointer(&g_claimObj[h], nullptr);
        return;
    }
    if (limb) { const float kg = LimbWeigh(o, bi); if (kg > 0.0f) { m = kg; } }
    const bool woke = g.waking;
    g = Grip{};
    g.obj = o;
    BodyGrabObjectId(o, &g.id);
    g.body = bi;
    g.local = local;
    g.mass = m;
    g.pushOnly = !limb && PropIndexHoldOf(o) == 2;
    g.limb = limb;
    g.at = g.logMs = g.noteMs = now;
    InterlockedExchangePointer(&g_claimObj[h], nullptr);
    const float hold3[3] = { holdPt.x, holdPt.y, holdPt.z };
    g.joint = HoldBegin(h, o, g.id, bi, hold3, live.mesh, m, g.pushOnly, into);
    if (!g.joint && m <= HeavyLightMaxKg && PhysGrabProps && PropHoldJoint) {   // a light prop never goes on the point spring (it rang)
        LOG("[PROP-HOLD] %s hand: *** NO GRIP on '%s' (%.1f kg) - no joint could be made%s ***", h ? "LEFT" : "RIGHT", live.mesh, m, HoldByJoint() ? "" : "; the light hold takes it at the next squeeze");
        g = Grip{};
        return;
    }
    HoldNote(h, o, g.id, bi);
    if (g_gripLines < 200) {
        ++g_gripLines;
        LOG("[PROP-HOLD] %s hand's point on '%s': %s, %.0f mm from the palm%s", h ? "LEFT" : "RIGHT", live.mesh, how, surfGap * 1000.0f, g.joint ? "" : " | held by the old spring");
    }
    Known* k = Learn(o, m, now);
    if (k) { k->playerMs = now; }
    ImpactNoteTouch(o);
    Buzz(h, 0.25f + 0.05f * std::pow(m, 0.5f), 60);
    // P3: the part held, the hold mode from the inventory, and a hazard part under a bare hand (the damage is PHYSICS')
    const float hk[3] = { holdPt.x, holdPt.y, holdPt.z };
    PropContactInfo pc;
    const bool part = PropIndexContact(o, hk, nullptr, &pc) && pc.part >= 0;
    const int invHold = PropIndexHoldOf(o);
    static const char* const kHoldName[] = { "ONE HAND", "TWO HANDS", "PUSH / TIP ONLY" };
    if (g_gripLines < 80) {
        // [PROBE: HEAVY] gate=heavy_props  site=FLAT  log-only=yes
        char snap[64] = "";
        if (handleName) { std::snprintf(snap, sizeof(snap), " - THE HANDLE, the grip snapped %.2f m to it", snapM); }
        LOG("[HEAVY] %s hand HOLDS part '%s' (%s)%s | hold %s (the inventory's)", h ? "LEFT" : "RIGHT", part ? pc.partName : "?",
            part ? pc.material : "no family", snap, invHold >= 0 && invHold <= 2 ? kHoldName[invHold] : "?");
    }
    if (part && (pc.flags & (dlvr::propphys::kPF_hazard | dlvr::propphys::kPF_sharp)) && g_hazardLines < 40) {
        ++g_hazardLines;
        // [PROBE: PROPS] gate=heavy_props  site=FLAT  log-only=yes
        LOG("[PROPS] HAZARD - the bare %s hand grips '%s' (%s%s) of %p: it cuts a bare hand (the damage is PHYSICS')", h ? "LEFT" : "RIGHT", pc.partName,
            pc.material, (pc.flags & dlvr::propphys::kPF_sharp) ? ", sharp" : ", hazard", o);
    }
    if (g_gripLines < 80) {
        ++g_gripLines;
        const heavy::Hold hold = heavy::HoldFor(m, HeavyLightMaxKg, HeavyHandForceN);
        LOG("[HEAVY] %s hand GRIPS %s %p '%s' body %d (%.0f kg, %s%s) %.2f m from its centre - %s%s", h ? "LEFT" : "RIGHT", k ? k->cls : "?", o,
            k ? k->mesh : "", bi, m, k ? ShapeName(*k) : "?", woke ? ", just unfixed" : "",
            std::sqrt((com[0] - hp[0]) * (com[0] - hp[0]) + (com[1] - hp[1]) * (com[1] - hp[1]) + (com[2] - hp[2]) * (com[2] - hp[2])),
            heavy::HoldName(hold), g.pushOnly ? " | PUSH / TIP ONLY - too heavy to lift, the hand never raises it" : "");
    }
}

// ==== G5: what moves a crate nobody can lift (proppush_logic.h) ====
enum Shover { kOldBlow = 0, kByBlast, kByRun, kByHands, kByKick };
double Clock()   // s; GetTickCount64 moves in 15.6 ms steps
{
    static const double f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return 1.0 / static_cast<double>(q.QuadPart); }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * f;
}
// one push, followed until the thing lies still: the line that says how far it went
struct Slide { void* obj = nullptr; int id = -1, body = -1; Shover by = kOldBlow; float kg = 0.0f, size = 0.0f; V3 from, v0; float vMax = 0.0f; ULONGLONG at = 0, last = 0, still = 0; };
Slide g_slide[8];
unsigned g_pushLines = 0;
void SlideEnd(Slide& s, const V3& at, const char* end)
{
    static const char* const kBy[] = { "a blow", "a BLAST", "the player RAN into it", "HANDS", "a KICK" };
    if (g_pushLines < 200) {
        ++g_pushLines;
        const V3 d = heavy::Sub(at, s.from);
        char fell[32] = "";
        if (d.y < -0.3f) { std::snprintf(fell, sizeof(fell), ", FELL %.1f m", -d.y); }
        LOG("[PUSH] %s: %p %.0f kg, %.0f %s%s | speed %.1f -> %.1f m/s | slid %.2f m%s in %.1f s (%s)", kBy[s.by], s.obj, s.kg, s.size, s.by == kByHands ? "N" : "N s", s.by == kByHands ? " at most" : "",
            heavy::Len(s.v0), s.vMax, std::sqrt(d.x * d.x + d.z * d.z), fell, (GetTickCount64() - s.at) / 1000.0f, end);
    }
    s = Slide{};
}
void SlideNote(void* o, int body, Shover by, float kg, float size)
{
    float c[3], v[3];
    int id = -1;
    if (!BodyGrabObjectId(o, &id) || !BodyGrabBodyVel(o, body, c, v)) { return; }
    const ULONGLONG now = GetTickCount64();
    Slide* s = nullptr;
    for (Slide& x : g_slide) { if (x.obj == o) { s = &x; break; } }
    if (s && s->id == id && s->by == by) { s->last = now; s->size = std::fmax(s->size, size); return; }
    if (s) { SlideEnd(*s, ToV(c), "another push took over"); }
    for (Slide& x : g_slide) { if (!x.obj) { s = &x; break; } }
    if (!s) { return; }
    *s = Slide{};
    s->obj = o; s->id = id; s->body = body; s->by = by; s->kg = kg; s->size = size;
    s->from = ToV(c); s->v0 = ToV(v);
    s->at = s->last = now;
}
void SlideTick(ULONGLONG now)
{
    for (Slide& s : g_slide) {
        if (!s.obj) { continue; }
        float c[3], v[3];
        if (!BodyGrabObjectAlive(s.obj, s.id) || !BodyGrabBodyVel(s.obj, s.body, c, v)) { s = Slide{}; continue; }
        const float sp = heavy::Len(ToV(v));
        s.vMax = std::fmax(s.vMax, sp);
        if (sp > 0.05f || now - s.last < 200) { s.still = 0; } else if (!s.still) { s.still = now; }
        if (s.still && now - s.still >= 300) { SlideEnd(s, ToV(c), "it lies still"); }
        else if (now - s.at > 20000) { SlideEnd(s, ToV(c), "still moving after 20 s"); }
    }
}
// Exactly this impulse (N s): the force for one physics step. at = null: through its middle, it slides and does not spin.
bool ExactPush(void* o, const V3* at, V3 dir, float J, Shover by)
{
    float c[3], com[3], v[3], M = 0.0f;
    int bi = -1;
    if (PropAnchored(o) || !(J > 0.0f) || !BodyGrabBodyVel(o, 0, c, v) || BodyGrabBodyNear(o, c, &bi, com, &M) != 1 || M > 600.0f) { return false; }
    SlideNote(o, bi, by, M, J);
    const float F = push::ForceOf(J), f[3] = { dir.x * F, dir.y * F, dir.z * F }, p[3] = { at ? at->x : com[0], at ? at->y : com[1], at ? at->z : com[2] };
    const bool ok = BodyGrabPushBody(o, bi, p, f);
    if (ok) { PropGuardWrote(o, by == kByRun ? propguard::kShove : by == kByKick ? propguard::kKick : propguard::kBlow, dir.y * J / M); }
    if (Known* k = Learn(o, M, GetTickCount64())) { if (by != kByBlast) { k->playerMs = GetTickCount64(); } }
    if (by != kByBlast) { ImpactNoteTouch(o); } else { ImpactNoteOthers(o); }
    return ok;
}
// the palms: what each presses on now
struct Press { void* obj = nullptr; float forceN = 0.0f; ULONGLONG ms = 0; };
Press g_press[2];
double g_pressAt[2] = {};
push::Lean g_lean[2];
void* g_ranInto = nullptr;
ULONGLONG g_ranMs = 0;
float BothPress(const void* o, ULONGLONG now)
{
    float n = 0.0f;
    for (const Press& p : g_press) { if (p.obj == o && now - p.ms < 100) { n += p.forceN; } }
    return n;
}

void GripTick(uintptr_t player, int h, ULONGLONG now)
{
    Grip& g = g_g[h];
    const LONG claim = InterlockedCompareExchange(&g_claim[h], 0, 0);
    float gp[3], gc[9];
    const bool gripOk = RigGripWorldRead(h, gp, gc, nullptr);
    void* want = InterlockedCompareExchangePointer(&g_claimObj[h], nullptr, nullptr);
    if (!g.obj) {
        if (claim && want && gripOk && HandFree(player, h)) { GripStart(player, h, want, ToV(gp), now); }
        else if (g.waking && !claim) { g = Grip{}; }
        return;
    }
    if (!claim) { GripEnd(h, "the grip opened"); return; }
    if (!gripOk || !HandFree(player, h)) { GripEnd(h, "the hand is busy"); return; }
    if (!BodyGrabObjectAlive(g.obj, g.id)) { GripEnd(h, "the object is gone"); return; }
    if (g.joint) {   // G2
        HoldNow hn;
        HoldStep(h, &hn);
        if (hn.ended) { GripEnd(h, hn.ended); return; }
        PropGuardWrote(g.obj, propguard::kGrip);
        g.peak = std::fmax(g.peak, hn.load);
        if (g.pushOnly && PropBigPush) {
            g_press[h] = { g.obj, hn.load * push::kHandN, now };
            if (BothPress(g.obj, now) > 100.0f) { SlideNote(g.obj, g.body, kByHands, g.mass, BothPress(g.obj, now)); }
        }
        Pin(h, true, hn.pin, hn.laid ? hn.rot : gc, hn.laid ? 4 : 5);
        if (hn.load > 0.25f && now - g.buzzMs >= 120) { g.buzzMs = now; Buzz(h, 0.06f + 0.45f * hn.load, 30); }
        if (now - g.noteMs >= 1000) { g.noteMs = now; ImpactNoteTouch(g.obj); }
        if (Known* k = Find(g.obj)) { k->playerMs = now; k->seenMs = now; }
        return;
    }
    void* body = BodyGrabBodyPtr(g.obj, g.body);
    V3 wp, pv;
    if (!body || !CallVec(g_l2w, body, g.local, &wp) || !CallVec(g_pointVel, body, wp, &pv)) { GripEnd(h, "its physics is gone"); return; }
    float hvA[3] = { 0.0f, 0.0f, 0.0f };
    FistSwapHandVelocity(h, hvA);
    const V3 hand = ToV(gp), hv = ToV(hvA);
    const heavy::GripForce f = heavy::PointGrip(GripCfg(), heavy::Sub(hand, wp), heavy::Sub(pv, hv), g.mass);
    if (f.slipped) { GripEnd(h, f.stretch > 0.0f ? "it slipped from the hand - too heavy, or snagged" : "a bad reading"); return; }
    // PUSH / TIP ONLY: no upward pull - pushing high on it still tips it (the push is sideways), dragging still drags it
    const float at[3] = { wp.x, wp.y, wp.z }, fv[3] = { f.f.x, g.pushOnly ? std::fmin(f.f.y, 0.0f) : f.f.y, f.f.z };
    BodyGrabPushBody(g.obj, g.body, at, fv);
    PropGuardWrote(g.obj, propguard::kGrip);
    g.peak = std::fmax(g.peak, f.load);
    // the drawn hand stays on the held point (the object's weight holds it back)
    Pin(h, true, at, gc);
    if (f.load > 0.25f && now - g.buzzMs >= 120) { g.buzzMs = now; Buzz(h, 0.06f + 0.45f * f.load, 30); }
    if (now - g.noteMs >= 1000) { g.noteMs = now; ImpactNoteTouch(g.obj); }
    if (Known* k = Find(g.obj)) { k->playerMs = now; k->seenMs = now; }
    if (now - g.logMs >= 2500 && g_gripLines < 200) {
        g.logMs = now;
        ++g_gripLines;
        LOG("[HEAVY] %s hand holding %p (%.0f kg): hand %.0f mm from the point, pulling %.0f N (%.0f%% of its strength)%s, the point at %.2f m/s",
            h ? "LEFT" : "RIGHT", g.obj, g.mass, f.stretch * 1000.0f, heavy::Len(f.f), f.load * 100.0f, f.capped ? " - AT ITS LIMIT" : "",
            heavy::Len(pv));
    }
}

// CLIMBING YIELDS TO PROPS: is this palm on a prop the hands can move? Every update, whatever the hand is doing (the climb must ask before
// it grips). One index query (no rays): the nearest movable prop whose world box is within reach. Logs each time a hand comes onto one.
constexpr float kOnPropMaxKg = 150.0f;
constexpr float kOnPropMaxSide = 2.5f;
volatile LONG g_onProp[2] = { 0, 0 };
void* g_onPropObj[2] = { nullptr, nullptr };
bool g_onPropDown[2] = { false, false };    // P2: the prop under the hand is weighed down - a climbing hold again
ULONGLONG g_onPropStackMs[2] = { 0, 0 };
unsigned g_onPropLines = 0;
void OnPropTick(int h)
{
    float gp[3], gc[9];
    void* on = nullptr;
    PropHit hits[4];
    const int n = (PropIndex && RigGripWorldRead(h, gp, gc, nullptr)) ? PropIndexNear(gp, HeavyGripReachM + 0.03f, propidx::kAnyPhys, hits, 4) : 0;
    for (int i = 0; i < n && !on; ++i) {
        const PropHit& p = hits[i];
        if (!p.obj || !p.movable || (p.kind & propidx::kWeapon) || p.mass > kOnPropMaxKg) { continue; }
        if (std::strncmp(p.cls, "AIRelict", 8) == 0) { continue; }   // P3 (test 31): a gore scrap under the hand never takes the climb; H2: nor a limb, its box is the whole enemy's
        if (p.wmx[0] - p.wmn[0] > kOnPropMaxSide || p.wmx[1] - p.wmn[1] > kOnPropMaxSide || p.wmx[2] - p.wmn[2] > kOnPropMaxSide) { continue; }
        on = p.obj;
        // P2 WEIGHED DOWN = CLIMBABLE (test 30, MAIN): what rests on it (stacks of stacks), re-read when the hand comes onto it and every
        // 250 ms after. The rule is propphys::WeighedDown: load > 2 x its own mass, or it and its load > 80 kg with >= 10 kg on top.
        const ULONGLONG now = GetTickCount64();
        const bool fresh = on != g_onPropObj[h];
        if (fresh || now - g_onPropStackMs[h] >= 250) {
            g_onPropStackMs[h] = now;
            int cnt = 0;
            float own = 0.0f;
            const float load = PropIndexStackedKg(on, &cnt, &own);
            const bool down = dlvr::propphys::WeighedDown(own > 0.0f ? own : p.mass, load);
            if ((fresh || down != g_onPropDown[h]) && g_onPropLines < 100) {
                ++g_onPropLines;
                if (down) {
                    // [PROBE: HEAVY] gate=heavy_props  site=FLAT  log-only=no
                    LOG("[HEAVY] HAND ON PROP %s hand - %s %p '%s', %.0f kg, %.2f m from the palm: WEIGHED DOWN - climbable (%.0f kg on top in %d "
                        "prop%s; rule: load > %.0fx its own, or both > %.0f kg with >= %.0f kg on top)%s", h ? "LEFT" : "RIGHT", p.cls, p.obj, p.mesh,
                        p.mass, p.dist, load, cnt, cnt == 1 ? "" : "s", dlvr::propphys::kWeighedRatio, dlvr::propphys::kWeighedTotalKg,
                        dlvr::propphys::kWeighedMinLoadKg, ClimbOwnsArms() ? " | the climb holds the arms now" : "");
                } else {
                    // [PROBE: HEAVY] gate=heavy_props  site=FLAT  log-only=yes
                    LOG("[HEAVY] HAND ON PROP %s hand - %s %p '%s', %.0f kg, %.2f m from the palm: a climbing grip here yields to the prop%s%s",
                        h ? "LEFT" : "RIGHT", p.cls, p.obj, p.mesh, p.mass, p.dist, load > 0.0f ? " (a light load on top does not hold it down)" : "",
                        ClimbOwnsArms() ? " | the climb holds the arms now" : "");
                }
            }
            g_onPropDown[h] = down;
        }
    }
    if (!on) { g_onPropDown[h] = false; }
    g_onPropObj[h] = on;
    InterlockedExchange(&g_onProp[h], on && !g_onPropDown[h] ? 1 : 0);
}

// P3: a press that took nothing in 300 ms - what was the hand on? The nearest prop in the index, then the nearest surface: an object
// (6 axis rays, 0.30 m) or the level's static mesh (14 rays, 0.30 m, PropIndexLevelAt). Counted for the session summary.
unsigned g_sqPresses = 0, g_sqTook = 0, g_sqStatic = 0, g_sqObject = 0, g_sqNothing = 0, g_sqSwaps = 0;
ULONGLONG g_sqSumMs = 0;
void MissReport(uintptr_t player, int h, const float gp[3])
{
    const char* side = h ? "LEFT" : "RIGHT";
    PropHit nh[1];
    const bool nearOk = PropIndexNear(gp, 1.8f, propidx::kAnyPhys, nh, 1) == 1;
    void* onObj = nullptr;
    float onGap = 1e9f;
    static const float kAx[6][3] = { { 0, -1, 0 }, { 1, 0, 0 }, { -1, 0, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0, 1, 0 } };
    for (const auto& d : kAx) {
        const float from[3] = { gp[0] - d[0] * 0.03f, gp[1] - d[1] * 0.03f, gp[2] - d[2] * 0.03f };
        const float to[3] = { gp[0] + d[0] * 0.30f, gp[1] + d[1] * 0.30f, gp[2] + d[2] * 0.30f };
        float hit[3], nrm[3];
        void* owner = nullptr;
        if (!PhysWorldRayOwner(player, from, to, hit, nrm, &owner) || !owner) { continue; }
        const float gap = (hit[0] - gp[0]) * d[0] + (hit[1] - gp[1]) * d[1] + (hit[2] - gp[2]) * d[2];
        if (gap < onGap) { onGap = gap; onObj = owner; }
    }
    PropLevelHit lh;
    const bool level = PropIndexLevelAt(player, gp, &lh, 0.30f);
    char why[512];
    const char* what;
    bool onStatic = false;
    if (onObj && (!level || onGap <= lh.gap)) {
        PropIndexExplain(onObj, why, sizeof(why));
        what = "an object";
        ++g_sqObject;
    } else if (level) {
        PropIndexLevelExplain(player, lh, why, sizeof(why));
        onGap = lh.gap;
        what = lh.simple ? "a static mesh" : "level geometry";
        onStatic = lh.simple;
        ++g_sqStatic;
    } else {
        ++g_sqNothing;
        what = nullptr;
    }
    // BK2: a hand on a static mesh has lines of its own - in test 15 the 80 were gone at 08:50:35, nineteen minutes before the refused blocks
    static unsigned s_staticLines = 0;
    if (onStatic ? s_staticLines >= 80 : g_missLines >= 80) { return; }
    ++(onStatic ? s_staticLines : g_missLines);
    char nearTxt[160] = "no prop in the index within 1.8 m";
    if (nearOk) {
        std::snprintf(nearTxt, sizeof(nearTxt), "the nearest prop: %s '%s' (%s) %.2f m", nh[0].cls, nh[0].mesh, (nh[0].kind & propidx::kRunning) ? "running" : "frozen",
                      nh[0].dist);
    }
    // [PROBE: HEAVY] gate=heavy_props  site=FLAT  log-only=yes
    if (what) {
        LOG("[HEAVY] GRIP MISS %s hand - on %s: %s, %.2f m from the palm | %s%s", side, what, why, onGap, nearTxt, ClimbOwnsArms() ? " | the climb holds it" : "");
    } else {
        LOG("[HEAVY] GRIP MISS %s hand - the hand touches nothing within 0.30 m | %s%s", side, nearTxt, ClimbOwnsArms() ? " | the climb holds it" : "");
    }
}
void SqueezeSummary(ULONGLONG now)
{
    if (now - g_sqSumMs < 120000) { return; }   // it was every 30 s, changed or not
    static unsigned s_told = 0;
    if (g_sqSumMs && g_sqPresses != s_told) {
        s_told = g_sqPresses;
        const unsigned missed = g_sqStatic + g_sqObject + g_sqNothing;
        LOG("[HEAVY] SQUEEZES (session) - %u presses with no prop in reach: %u took something else (a weapon, the light hold, a body, the climb), %u on "
            "a static mesh / level, %u on an object, %u on NOTHING (%.0f%% of the misses) | %u statics swapped into props", g_sqPresses, g_sqTook, g_sqStatic,
            g_sqObject, g_sqNothing, missed ? 100.0f * g_sqNothing / missed : 0.0f, g_sqSwaps);
    }
    g_sqSumMs = now;
}

// A heavy object within reach of this free hand's palm (10 Hz): the nearest whose surface the hand is on. Logs what it sees (the probe).
void Candidate(uintptr_t player, int h, ULONGLONG now)
{
    if (g_missPend[h] && now - g_missPend[h] >= 300) {
        const bool took = g_g[h].obj || g_g[h].waking || !HandFree(player, h);
        if (took) { ++g_sqTook; } else { MissReport(player, h, g_missAt[h]); }
        g_missPend[h] = 0;
    }
    if (g_g[h].obj || g_g[h].waking || now - g_scanMs[h] < 100) { return; }
    g_scanMs[h] = now;
    void* best = nullptr;
    float gp[3], gc[9];
    if (HandFree(player, h) && RigGripWorldRead(h, gp, gc, nullptr)) {
        // THE PROP INDEX (propindex.cpp; Jay 2026-12-13: the per-hand scan "is bad design"): the movable props whose WORLD BOX is within
        // reach of the palm, nearest first - no radius query here, no level geometry, a long object near anywhere along it.
        PropHit hits[8];
        const int n = PropIndexNear(gp, HeavyGripReachM + 0.05f, propidx::kAnyPhys, hits, 8);
        float bestGap = 1e9f;
        int rays = 0;
        for (int i = 0; i < n; ++i) {
            void* o = hits[i].obj;
            if (!o || reinterpret_cast<uintptr_t>(o) == player || StabStickHolds(o) || FistSwapLiveObject(reinterpret_cast<uintptr_t>(o)) ||
                (PhysWorldHoldingObject(o) && !HeavyPropHoldsObject(o))) {   // G2: the other hand may take it too
                continue;
            }
            if (std::strncmp(hits[i].cls, "AIRelict", 8) == 0) { continue; }   // H2: its box here is the whole enemy's; limbs come from the limb search
            if (hits[i].anchored) { continue; }   // F1: part of the level - a hand on it is a hand on a wall
            const bool running = (hits[i].kind & propidx::kRunning) != 0;
            float centre[3], m = hits[i].mass;
            int bi = -1;
            bool okC = false;
            if (running && BodyGrabBodyNear(o, gp, &bi, centre, &m) == 1) {
                okC = m > HeavyPropHoldFromKg() && m <= 600.0f;
            } else if (HeavyUnfix) {
                // frozen - or indexed as running but its physics is not running now (test 29: the gas cylinder, "pending type 0, not running",
                // the hand ON it and still a GRIP MISS): the grip wakes it first (GripStart's UNFIX)
                if (running) { m = hits[i].mass; }
                const float* mn = hits[i].wmn;
                const float* mx = hits[i].wmx;
                const bool heavyEnough = !running || m > HeavyPropHoldFromKg();   // a light one stays physworld's centre hold
                if (heavyEnough && mx[0] - mn[0] < 4.0f && mx[1] - mn[1] < 4.0f && mx[2] - mn[2] < 4.0f) {
                    for (int k = 0; k < 3; ++k) { centre[k] = 0.5f * (mn[k] + mx[k]); }
                    okC = true;
                }
            }
            if (g_seeLines < 200 && !SeenBefore(o)) {
                ++g_seeLines;
                // [PROBE: HEAVY] gate=heavy_props  site=FLAT  log-only=yes
                LOG("[HEAVY] SEE %s %p '%s' - %s, %.0f kg%s, %.2f m from the palm -> %s", hits[i].cls, o, hits[i].mesh, running ? "running" : "frozen", m,
                    hits[i].massGuessed && !running ? " (guessed)" : "", hits[i].dist,
                    okC ? "a heavy-hold candidate" : running ? "light (the centre hold) or too heavy" : "too big to free");
            }
            if (!okC) { continue; }
            if (++rays > 3) { break; }   // at most three objects tested a scan (each test is up to 8 engine rays)
            // the surface: a ray from just behind the palm toward the box's nearest point (the centre when the palm is inside it)
            const float* aim = hits[i].dist > 0.01f ? hits[i].closest : centre;
            V3 dir = heavy::Sub(ToV(aim), ToV(gp));
            float dl = heavy::Len(dir);
            if (dl < 1e-3f) { dir = heavy::Sub(ToV(centre), ToV(gp)); dl = heavy::Len(dir); }
            if (dl < 1e-3f) { continue; }
            dir = heavy::Mul(dir, 1.0f / dl);
            const float from[3] = { gp[0] - dir.x * 0.15f, gp[1] - dir.y * 0.15f, gp[2] - dir.z * 0.15f };
            const float reach = std::fmin(dl + 0.05f, HeavyGripReachM + 0.05f);
            const float to[3] = { gp[0] + dir.x * reach, gp[1] + dir.y * reach, gp[2] + dir.z * reach };
            float hit[3], nrm[3];
            void* owner = nullptr;
            float gap = 1e9f;
            if (PhysWorldRayOwner(player, from, to, hit, nrm, &owner)) {
                const float* mn = hits[i].wmn;
                const float* mx = hits[i].wmx;
                const bool mine = owner == o || (hit[0] > mn[0] - 0.02f && hit[0] < mx[0] + 0.02f && hit[1] > mn[1] - 0.02f &&
                                                 hit[1] < mx[1] + 0.02f && hit[2] > mn[2] - 0.02f && hit[2] < mx[2] + 0.02f);
                if (mine) { gap = heavy::Dot(heavy::Sub(ToV(hit), ToV(gp)), dir); }
            }
            if (gap > 1e8f && hits[i].dist <= HeavyGripReachM) {
                gap = HeavyGripReachM;   // no surface reported (a frozen object's collision may be off): the box says the hand is on it
            }
            if (gap > HeavyGripReachM) { continue; }
            if (gap < bestGap) { bestGap = gap; best = o; }
        }
        // a squeeze that found nothing (test 27: no barrel was ever identified). P3 (test 31: 112 misses named nothing): judged 300 ms
        // after the press - a squeeze that took something else meanwhile (a holster draw, the light hold, a body, the climb) is no miss.
        const float sq = BodyGrabSqueezeOf(h ? 0 : 1);
        const bool sqDown = sq >= 0.6f;
        if (sqDown && !g_missSq[h] && !best && !g_missPend[h]) {
            g_missPend[h] = now;
            for (int k = 0; k < 3; ++k) { g_missAt[h][k] = gp[k]; }
            ++g_sqPresses;
        }
        // P3 STATIC CLUTTER BECOMES A PROP: a hand closing (squeeze 0.25+) within 8 cm of a declared static mesh - the game's swap list or
        // ours - swaps it now, so the prop is there when the press lands (the light hold and the heavy grip look for it then)
        if (!best && sq >= 0.25f && now - g_swapTryMs[h] >= 150) {
            g_swapTryMs[h] = now;
            PropLevelHit lh;
            if (PropIndexLevelAt(player, gp, &lh, 0.12f) && lh.simple && lh.dyn >= 0 && lh.gap <= 0.08f) {
                const char* why = "";
                const bool ok = PropIndexSwapStatic(player, lh, &why);
                if ((ok || why[0]) && g_swapLines < 80) {
                    ++g_swapLines;
                    // [PROBE: PROPS] gate=heavy_props  site=FLAT  log-only=no
                    LOG("[PROPS] SWAP %s hand - static '%s' skin '%s' (simple object #%d, %s) %.2f m from the palm: %s%s", h ? "LEFT" : "RIGHT", lh.mesh,
                        lh.skin, lh.id, PropIndexListText(player, PropIndexDynScope(lh)), lh.gap,   // P16: the list by the map
                        ok ? "NOW A PHYSICS OBJECT - squeeze to take it" : "*** not swapped: ", ok ? "" : why);
                }
                if (ok) { ++g_sqSwaps; PropIndexStackTaken(lh); }
            }
        }
        g_missSq[h] = sqDown;
    }
    InterlockedExchangePointer(&g_cand[h], best);
    InterlockedExchange64(&g_candMs[h], static_cast<LONG64>(now));
}

// ==== Round D: what frees and moves a heavy object besides a grip ====
// Frozen objects near the player (single-body physics config, nothing running), refreshed by the 10 m scan: the targets of blows,
// thrown things and blasts. Their local box (the contact shape) and world box (the quick test).
struct Frozen { void* obj = nullptr; int id = -1; float lmn[3] = {}, lmx[3] = {}, wmn[3] = {}, wmx[3] = {}; bool local = false; ULONGLONG seenMs = 0; };
constexpr int kFrozen = 32;
Frozen g_fz[kFrozen];
unsigned g_wakeLines = 0, g_strikeLines = 0, g_blastLines = 0;

void NoteFrozen(void* o, int id, ULONGLONG now)
{
    Frozen* slot = nullptr;
    for (Frozen& f : g_fz) { if (f.obj == o && f.id == id) { f.seenMs = now; return; } }
    for (Frozen& f : g_fz) { if (!f.obj || now - f.seenMs > 5000) { slot = &f; break; } }
    if (!slot) { return; }
    float mn[3], mx[3];
    if (!ReadExtents(g_extWorld, o, mn, mx) || mx[0] - mn[0] > 4.0f || mx[1] - mn[1] > 4.0f || mx[2] - mn[2] > 4.0f) { return; }
    *slot = Frozen{};
    slot->obj = o;
    slot->id = id;
    slot->seenMs = now;
    slot->local = ReadExtents(g_extLocal, o, slot->lmn, slot->lmx);
    for (int k = 0; k < 3; ++k) { slot->wmn[k] = mn[k]; slot->wmx[k] = mx[k]; }   // a frozen object does not move: read once
}
void ForgetFrozen(const void* o) { for (Frozen& f : g_fz) { if (f.obj == o) { f = Frozen{}; } } }

// A push waiting for a woken object's physics (StartPhysics may queue it a frame): the impulse is computed against its mass then.
struct PendPush { void* obj = nullptr; int id = -1; V3 at, dir; float toolKg = 0.0f, vClose = 0.0f, impulse = 0.0f; ULONGLONG until = 0; bool player = false; Shover by = kOldBlow; bool mid = false; };
PendPush g_pp[8];

// The blow lands: toolKg closing at vClose along dir (unit, INTO the object) at `at` - or a fixed impulse (toolKg 0). Force over one
// physics step (push::ForceOf, 20 ms), capped. True = applied.
bool ApplyBlow(void* o, V3 at, V3 dir, float toolKg, float vClose, float impulse, bool player, const char* what)
{
    float com[3], M = 0.0f;
    int bi = -1;
    const float a[3] = { at.x, at.y, at.z };
    if (BodyGrabBodyNear(o, a, &bi, com, &M) != 1 || M > 600.0f) { return false; }
    const float J = toolKg > 0.0f ? heavy::StrikeImpulse(toolKg, M, vClose) * WeaponStrikeScale : impulse;
    if (!(J > 0.0f)) { return false; }
    const float F = std::fmin(push::ForceOf(J), 9000.0f);
    const float f[3] = { dir.x * F, dir.y * F, dir.z * F };
    const bool ok = !PropAnchored(o) && BodyGrabPushBody(o, bi, a, f);
    if (ok) { PropGuardWrote(o, propguard::kBlow); }
    Known* k = Learn(o, M, GetTickCount64());
    if (k && player) { k->playerMs = GetTickCount64(); }
    if (player) { ImpactNoteTouch(o); } else { ImpactNoteOthers(o); }   // PX1: a blast, a zombie walking into it
    if (g_strikeLines < 120) {
        ++g_strikeLines;
        // [PROBE: HEAVY] gate=heavy_props  site=FLAT  log-only=no
        LOG("[HEAVY] BLOW - %s on %s %p (%.0f kg): %.1f N s -> %.2f m/s %s", what, k ? k->cls : "?", o, M, J, J / M, ok ? "applied" : "*** REFUSED ***");
    }
    return ok;
}

// Wake a frozen object (the game's StartPhysics) and land the blow on it - now, or when its physics appears (<= 0.5 s).
// 1 = woken (and the blow applied or queued), 0 = not frozen / not applicable, -1 = refused.
// by != kOldBlow: exactly `impulse` (G5); mid = through its middle, not at `at`.
int WakeAndBlow(void* o, V3 at, V3 dir, float toolKg, float vClose, float impulse, bool player, const char* what, Shover by = kOldBlow, bool mid = false)
{
    unsigned pend = 0;
    bool running = false;
    if (BodyGrabPhysProbe(o, &pend, &running) != 1 || pend != 4 || running) { return 0; }
    if (!HeavyUnfix || PropAnchored(o)) { return -1; }   // F1: part of the level - never woken
    const char* why = "?";
    const int r = BodyGrabWakePhysics(o, &why);
    PropGuardWrote(o, propguard::kBlow);
    if (g_wakeLines < 80) {
        ++g_wakeLines;
        char cls[40];
        ClassName(o, cls, sizeof(cls));
        // [PROBE: HEAVY] gate=heavy_unfix  site=FLAT  log-only=no
        LOG("[HEAVY] UNFIX by %s - %s %p: %s", what, cls, o, why);
    }
    if (r < 0 || (r == 0 && !std::strstr(why, "queued"))) { return -1; }
    ForgetFrozen(o);
    if (r == 1 && by != kOldBlow && impulse > 0.0f) { PropIndexWeighNow(o); ExactPush(o, mid ? nullptr : &at, dir, impulse, by); return 1; }
    if (r == 1 && (toolKg > 0.0f || impulse > 0.0f)) { ApplyBlow(o, at, dir, toolKg, vClose, impulse, player, what); return 1; }
    if (r == 1) { Learn(o, 0.0f, GetTickCount64()); return 1; }
    PendPush* slot = &g_pp[0];
    for (PendPush& q : g_pp) { if (!q.obj) { slot = &q; break; } }
    *slot = PendPush{};
    slot->obj = o;
    BodyGrabObjectId(o, &slot->id);
    slot->at = at;
    slot->dir = dir;
    slot->toolKg = toolKg;
    slot->vClose = vClose;
    slot->impulse = impulse;
    slot->player = player;
    slot->by = by;
    slot->mid = mid;
    slot->until = GetTickCount64() + 500;
    return 1;
}
void PendingTick(ULONGLONG now)
{
    for (PendPush& q : g_pp) {
        if (!q.obj) { continue; }
        bool running = false;
        unsigned pend = 0;
        if (!BodyGrabObjectAlive(q.obj, q.id) || now > q.until) { q = PendPush{}; continue; }
        if (BodyGrabPhysProbe(q.obj, &pend, &running) == 1 && running) {
            if (q.by != kOldBlow && q.impulse > 0.0f) { PropIndexWeighNow(q.obj); ExactPush(q.obj, q.mid ? nullptr : &q.at, q.dir, q.impulse, q.by); }
            else if (q.toolKg > 0.0f || q.impulse > 0.0f) { ApplyBlow(q.obj, q.at, q.dir, q.toolKg, q.vClose, q.impulse, q.player, "a queued blow"); }
            q = PendPush{};
        }
    }
}

// ---- the known objects: rolling, rolling through, the player's while moving ----
ULONGLONG g_knownScan = 0;
void ScanKnown(uintptr_t player, ULONGLONG now)
{
    if (now - g_knownScan < 500) { return; }
    g_knownScan = now;
    float c[3], gc[9];
    if (!RigGripWorldRead(0, c, gc, nullptr) && !RigGripWorldRead(1, c, gc, nullptr)) { return; }
    // THE PROP INDEX (propindex.cpp): the props within 8 m, nearest first - classified once there (no per-scan physics probes, no level
    // geometry). Running ones worth a slot are learnt; frozen ones are the targets of blows, thrown things and blasts.
    static PropHit hits[64];
    const int n = PropIndexNear(c, 8.0f, propidx::kAnyPhys, hits, 64);
    for (int i = 0; i < n; ++i) {
        void* o = hits[i].obj;
        if (!o || reinterpret_cast<uintptr_t>(o) == player) { continue; }
        if (Known* k = Find(o)) {
            if (k->id == hits[i].id) { k->seenMs = now; continue; }
        }
        const int oid = hits[i].id;
        if (Skipped(o, oid, now)) { continue; }
        if (hits[i].anchored) { ForgetFrozen(o); continue; }   // F1: no target of blows, actors or blasts
        if ((hits[i].kind & propidx::kFrozen) != 0) { NoteFrozen(o, oid, now); continue; }   // Round D: a frozen object something may free
        float com[3], m = 0.0f;
        int bi = -1;
        if (BodyGrabBodyNear(o, c, &bi, com, &m) != 1 || m < 3.0f || m > 600.0f) { MarkSkip(o, oid, now); continue; }
        // only round ones and heavy ones are worth a slot
        const float sz[3] = { hits[i].lmx[0] - hits[i].lmn[0], hits[i].lmx[1] - hits[i].lmn[1], hits[i].lmx[2] - hits[i].lmn[2] };
        const bool round = sz[0] > 0.0f && heavy::Rollable(heavy::ClassifyShape(sz), hits[i].mesh[0] ? hits[i].mesh : nullptr);
        if (!round && m <= HeavyPropLightMaxKg()) { MarkSkip(o, oid, now); continue; }
        bool room = false;
        for (const Known& k : g_k) { if (!k.obj || now - k.seenMs > 5000) { room = true; break; } }
        if (!room) { continue; }
        for (Known& k : g_k) { if (k.obj && now - k.seenMs > 5000) { k = Known{}; } }
        Learn(o, m, now);
    }
}

void KnownTick(ULONGLONG now)
{
    for (Known& k : g_k) {
        if (!k.obj) { continue; }
        if (now - k.seenMs > 8000 || !BodyGrabObjectAlive(k.obj, k.id)) { k = Known{}; continue; }
        void* body = BodyGrabBodyPtr(k.obj, 0);
        V3 v, w;
        if (PropAnchored(k.obj)) { k = Known{}; continue; }
        if (!body || !CallRef(g_linVel, body, &v) || !CallRef(g_angVel, body, &w)) { k.prevOk = false; continue; }
        const float dt = k.prevOk ? (now - k.prevMs) / 1000.0f : 0.011f;
        // roll-through: after felling an enemy keep the share of the momentum it carried in
        if (k.carryUntil > now) {
            const float want = k.keep * heavy::Len(k.v0);
            if (heavy::Len(v) < 0.9f * want) {
                v = heavy::Mul(k.v0, k.keep);
                w = heavy::Mul(k.w0, k.keep);
                CallSet(g_setLin, body, v);
                CallSet(g_setAng, body, w);
                PropGuardWrote(k.obj, propguard::kRollThrough, v.y);
            }
        }
        // rolling without slip (round, lying, on the ground)
        if (HeavyRoll && !HeavyPropHoldsObject(k.obj) && k.sized && k.rollable && Contacts(body) > 0 && dt > 0.002f && dt < 0.1f) {
            V3 ax = {};
            const V3 e = { k.shape.axis == 0 ? 1.0f : 0.0f, k.shape.axis == 1 ? 1.0f : 0.0f, k.shape.axis == 2 ? 1.0f : 0.0f };
            if (CallVec(g_vecL2w, body, e, &ax)) {
                heavy::RollConfig rc;
                rc.resistance = HeavyRollResistance;
                const heavy::RollResult r = heavy::Roll(rc, { v, w }, ax, k.shape.radius, dt);
                if (r.rolling) {
                    if (heavy::Len(heavy::Sub(r.v, v)) > 1e-3f) { CallSet(g_setLin, body, r.v); }
                    if (heavy::Len(heavy::Sub(r.w, w)) > 1e-3f) { CallSet(g_setAng, body, r.w); }
                    if (heavy::Len(heavy::Sub(r.v, v)) > 1e-3f || heavy::Len(heavy::Sub(r.w, w)) > 1e-3f) { PropGuardWrote(k.obj, propguard::kRoll, r.v.y - v.y); }   // F1: a suspect for the floating
                    v = r.v;
                    w = r.w;
                    if (!k.rollSaid && r.speed > 0.5f && g_rollLines < 40) {
                        k.rollSaid = true;
                        ++g_rollLines;
                        LOG("[HEAVY] ROLLING %s %p '%s' (%.0f kg, r %.2f m) at %.2f m/s%s", k.cls, k.obj, k.mesh, k.mass, k.shape.radius, r.speed,
                            now - k.playerMs < 60000 ? " - set moving by the player: its hits are the player's" : "");
                    }
                }
            }
        }
        // the player's while it moves (impact's linger is 5 s; a drum rolling off a ledge takes longer)
        const float sp = heavy::Len(v);
        if (k.playerMs && now - k.playerMs < 60000 && sp > 1.0f && now - k.noteMs >= 1000) { k.noteMs = now; ImpactNoteMoving(k.obj); }
        if (sp < 0.2f) { k.rollSaid = false; }
        k.prevV = v;
        k.prevW = w;
        k.prevMs = now;
        k.prevOk = true;
    }
}

// ---- P2: zombies and NPCs walking into frozen props (test 30, MAIN: "zombies and NPCs must push props") ----
// The frozen props near the player (g_fz, the 8 m scan) are checked 10 times a second for a live AI whose box overlaps one: the AI's speed
// comes from its own world position between checks. propphys::ActorShove decides (moving >= 0.4 m/s, toward the prop) and gives the plain
// inelastic impulse of the two masses; the prop is woken (the game's StartPhysics) and takes it. Running props are left to the engine.
bool ObjXf(void* o, float W[12], float I[12]);   // below (the engine's world transform)
struct ActorTrack { void* ai = nullptr; float pos[3] = {}; float vel[3] = {}; ULONGLONG ms = 0; bool velOk = false; };
ActorTrack g_at[16];
ULONGLONG g_actorScan = 0;
unsigned g_actorLines = 0;
bool ActorVel(void* ai, ULONGLONG now, float vel[3])
{
    float W[12], I[12];
    if (!ObjXf(ai, W, I)) { return false; }
    const float p[3] = { W[3], W[7], W[11] };
    ActorTrack* t = nullptr;
    ActorTrack* old = &g_at[0];
    for (ActorTrack& a : g_at) {
        if (a.ai == ai) { t = &a; break; }
        if (a.ms < old->ms) { old = &a; }
    }
    if (!t || now - t->ms > 600) {
        if (!t) { t = old; }
        *t = ActorTrack{};
        t->ai = ai;
        for (int k = 0; k < 3; ++k) { t->pos[k] = p[k]; }
        t->ms = now;
        return false;
    }
    const float dt = (now - t->ms) / 1000.0f;
    if (dt < 0.05f) { if (t->velOk) { for (int k = 0; k < 3; ++k) { vel[k] = t->vel[k]; } } return t->velOk; }
    for (int k = 0; k < 3; ++k) {
        const float v = (p[k] - t->pos[k]) / dt;
        t->vel[k] = t->velOk ? 0.5f * (t->vel[k] + v) : v;
        t->pos[k] = p[k];
        vel[k] = t->vel[k];
    }
    t->ms = now;
    t->velOk = std::isfinite(vel[0]) && std::isfinite(vel[1]) && std::isfinite(vel[2]);
    return t->velOk;
}
void ActorTick(uintptr_t player, ULONGLONG now)
{
    if (now - g_actorScan < 100) { return; }
    g_actorScan = now;
    bool any = false;
    for (const Frozen& f : g_fz) { if (f.obj && now - f.seenMs <= 2000) { any = true; break; } }
    if (!any) { return; }
    // ONE radius query a tick: the live AIs within 9 m of the player (the frozen list covers 8 m), then box tests against the frozen props
    float c[3], gc[9];
    if (!RigGripWorldRead(0, c, gc, nullptr) && !RigGripWorldRead(1, c, gc, nullptr)) { return; }
    void* ais[16];
    const int na = BodyGrabAisNear(c, 9.0f, ais, 16);
    for (int i = 0; i < na; ++i) {
        void* ai = ais[i];
        if (!ai || reinterpret_cast<uintptr_t>(ai) == player || BodyGrabAiDead(ai) != 0) { continue; }
        float vel[3];
        dlvr::propphys::WBox A;
        if (!ActorVel(ai, now, vel) || !ReadExtents(g_extWorld, ai, A.mn, A.mx)) { continue; }
        const float aKg = HandCollisionHeavyOf(ai) == 1 ? 150.0f : 70.0f;
        A.kg = aKg;
        for (Frozen& f : g_fz) {
            if (!f.obj || now - f.seenMs > 2000) { continue; }
            dlvr::propphys::WBox P;
            for (int k = 0; k < 3; ++k) { P.mn[k] = f.wmn[k]; P.mx[k] = f.wmx[k]; }
            P.kg = 1.0f;
            if (!dlvr::propphys::ActorShove(A, vel, aKg, P, 1.0f).push) { continue; }   // the cheap test first: touching, moving into it
            if (!BodyGrabObjectAlive(f.obj, f.id)) { f = Frozen{}; continue; }
            PropHit ph;
            if (!PropIndexGet(f.obj, &ph) || !ph.movable || !(ph.mass > 0.0f)) { continue; }
            {   // P3 (test 31: every ACTOR PUSH said "not frozen after all"): the game already woke it - the engine pushes a running prop
                unsigned pend = 0;
                bool run = false;
                if (BodyGrabPhysProbe(f.obj, &pend, &run) != 1 || run || pend != 4) { ForgetFrozen(f.obj); continue; }
            }
            P.kg = ph.mass;
            const dlvr::propphys::Shove sv = dlvr::propphys::ActorShove(A, vel, aKg, P, ph.mass);
            if (!sv.push) { continue; }
            void* const o = f.obj;
            const V3 at = { sv.at[0], sv.at[1], sv.at[2] }, dir = { sv.dir[0], sv.dir[1], sv.dir[2] };
            const int woke = WakeAndBlow(o, at, dir, 0.0f, 0.0f, sv.impulse, false, "an actor walking into it");
            ForgetFrozen(o);   // woken, or refused: the 8 m scan finds it again if it is still frozen
            if (g_actorLines < 60) {
                ++g_actorLines;
                char cls[40];
                ClassName(ai, cls, sizeof(cls));
                // [PROBE: HEAVY] gate=heavy_unfix  site=FLAT  log-only=no
                LOG("[HEAVY] ACTOR PUSH - %s %p (alive, ~%.0f kg) walked into %s %p '%s' (%.1f kg) at %.2f m/s: %s, %.1f N s -> %.2f m/s",
                    cls, ai, aKg, ph.cls, o, ph.mesh, ph.mass, sv.speed, woke == 1 ? "WOKEN by a non-player actor" : woke < 0 ? "*** wake REFUSED ***" :
                    "not frozen after all", sv.impulse, sv.impulse / ph.mass);
            }
        }
    }
}

// ==== Round D: every weapon's own physical body ====
// Jay: "each weapon out of the entire list will have it's own physical body. Adding modifications to that, that change the appearance
// of the weapon, will adjust it's body accordingly." The body is READ from the held model itself: each mesh element's local box (the
// blade, the handle, the concrete block, an added mod's parts) as a capsule along its longest side, posed by the element's own world
// matrix every update. Rebuilt when the item changes and every 2 s (a mod changes the elements). Mass: the weight class of its type.
struct ToolPart { V3 a, b; float r = 0.0f; };
struct ToolBody {
    uintptr_t model = 0;
    int   type = -2;
    ULONGLONG builtMs = 0;
    int   n = 0;
    int   elem[12] = {};
    float emn[12][3] = {}, emx[12][3] = {};
    int   np = 0;
    ToolPart part[12];
    V3    prevMid[12];
    bool  prevOk = false;
    ULONGLONG prevMs = 0;
    unsigned sig = 0;          // the element boxes' signature (a change = a mod / another model)
};
ToolBody g_tool[2];
V3 g_corr[2], g_pub[2];        // the hand pin out of a heavy object: now / as last published (the drawn pose carries it)
bool g_corrOn[2] = {};
void* g_lastTouch[2] = {};
ULONGLONG g_struckMs[2] = {};
void* g_struckObj[2] = {};
unsigned g_bodyLines = 0, g_lightLines = 0;

bool ElemBox(void* model, int i, float mn[3], float mx[3])
{
    __try {
        alignas(16) float buf[64] = {};   // the extents struct's size is not known for certain: room to spare
        g_elemExt(model, buf, i);
        for (int layout = 0; layout < 2; ++layout) {
            const int o = layout ? 4 : 3;
            bool ok = true;
            for (int k = 0; k < 3; ++k) {
                mn[k] = buf[k];
                mx[k] = buf[o + k];
                if (!std::isfinite(mn[k]) || !std::isfinite(mx[k]) || mx[k] < mn[k] || mx[k] - mn[k] > 3.0f) { ok = false; }
            }
            if (ok) { return true; }
        }
        return false;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool ElemWorld(void* model, int i, float W[12])
{
    __try {
        const float* m = g_elemWorld(model, i);
        if (!m) { return false; }
        for (int k = 0; k < 12; ++k) { W[k] = m[k]; if (!std::isfinite(W[k])) { return false; } }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
const char* ElemName(void* model, int i)
{
    if (!g_elemName) { return "?"; }
    __try { const char* n = g_elemName(model, i); return n ? n : "?"; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return "?"; }
}
unsigned ElemCount(void* model)
{
    __try { return g_elemCount(model); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
V3 Xf(const float W[12], V3 p) { return { W[0] * p.x + W[1] * p.y + W[2] * p.z + W[3], W[4] * p.x + W[5] * p.y + W[6] * p.z + W[7], W[8] * p.x + W[9] * p.y + W[10] * p.z + W[11] }; }
V3 XfDir(const float W[12], V3 p) { return { W[0] * p.x + W[1] * p.y + W[2] * p.z, W[4] * p.x + W[5] * p.y + W[6] * p.z, W[8] * p.x + W[9] * p.y + W[10] * p.z }; }

void BuildTool(int h, uintptr_t model, int type, ULONGLONG now)
{
    ToolBody& t = g_tool[h];
    const bool same = t.model == model && t.type == type;
    t.builtMs = now;
    void* m = reinterpret_cast<void*>(model);
    const unsigned cnt = ElemCount(m);
    struct C { int i; float vol; float mn[3], mx[3]; } c[64];
    int nc = 0;
    for (unsigned i = 0; i < cnt && i < 128 && nc < 64; ++i) {
        float mn[3], mx[3];
        if (!ElemBox(m, static_cast<int>(i), mn, mx)) { continue; }
        const float sx = mx[0] - mn[0], sy = mx[1] - mn[1], sz = mx[2] - mn[2];
        const float big = std::fmax(sx, std::fmax(sy, sz));
        if (big < 0.02f || big > 2.4f) { continue; }   // a helper point / a stray huge box
        c[nc] = { static_cast<int>(i), std::fmax(sx, 0.005f) * std::fmax(sy, 0.005f) * std::fmax(sz, 0.005f), { mn[0], mn[1], mn[2] }, { mx[0], mx[1], mx[2] } };
        ++nc;
    }
    // the 12 biggest
    for (int a = 0; a < nc && a < 12; ++a) {
        int b = a;
        for (int j = a + 1; j < nc; ++j) { if (c[j].vol > c[b].vol) { b = j; } }
        if (b != a) { const C x = c[a]; c[a] = c[b]; c[b] = x; }
    }
    t.n = nc < 12 ? nc : 12;
    unsigned sig = 2166136261u;
    for (int k = 0; k < t.n; ++k) {
        t.elem[k] = c[k].i;
        for (int j = 0; j < 3; ++j) {
            t.emn[k][j] = c[k].mn[j];
            t.emx[k][j] = c[k].mx[j];
            sig = (sig ^ static_cast<unsigned>(static_cast<int>(c[k].mn[j] * 1000.0f))) * 16777619u;
            sig = (sig ^ static_cast<unsigned>(static_cast<int>(c[k].mx[j] * 1000.0f))) * 16777619u;
        }
    }
    const bool changed = !same || sig != t.sig;
    if (!same) { t.prevOk = false; }
    t.model = model;
    t.type = type;
    t.sig = sig;
    if (changed && g_bodyLines < 80) {
        ++g_bodyLines;
        float vol = 0.0f, longest = 0.0f;
        int li = -1;
        for (int k = 0; k < t.n; ++k) {
            vol += c[k].vol;
            const float L = std::fmax(c[k].mx[0] - c[k].mn[0], std::fmax(c[k].mx[1] - c[k].mn[1], c[k].mx[2] - c[k].mn[2]));
            if (L > longest) { longest = L; li = c[k].i; }
        }
        // [PROBE: WEAPON BODY] gate=weapon_bodies  site=FLAT  log-only=yes
        LOG("[WEAPON BODY] %s hand: item type %d (weight class %d, %.1f kg behind a blow) - %d parts from %u elements%s, longest '%s' %.2f m, "
            "box volume %.4f m3",
            h ? "LEFT" : "RIGHT", type, heavy::WeightClassOfType(type), heavy::ToolMassKg(type), t.n, cnt, same ? " - CHANGED (a mod?)" : "",
            li >= 0 ? ElemName(m, li) : "-", longest, vol);
    }
}

// The tool's parts in the world now (drawn pose), minus the pin offset it carries: what the REAL hand puts there.
bool PoseTool(uintptr_t player, int h, int type, ULONGLONG now)
{
    ToolBody& t = g_tool[h];
    t.np = 0;
    if (type < 0) {   // the empty hand: wrist -> real fingertip
        float elbow[3], fore[9], wrist[3], hand[9], tip[3];
        if (!RigArmAnchorRead(h, elbow, fore, wrist, hand, nullptr) || !HandCollisionArmTip(h, tip)) { return false; }
        t.part[0] = { ToV(wrist), ToV(tip), 0.05f };
        t.np = 1;
        if (t.type != -1) { t.type = -1; t.model = 0; t.prevOk = false; }
    } else {
        if (!g_elemCount || !g_elemExt || !g_elemWorld) { return false; }
        float T[12];
        uintptr_t model = 0;
        int id = -1;
        const char* why = "?";
        HeldItemElementWorld(h, "DTrailStart1", T, &model, &id, &why);
        if (!model) { return false; }
        if (model != t.model || type != t.type || now - t.builtMs > 2000) { BuildTool(h, model, type, now); }
        for (int k = 0; k < t.n; ++k) {
            float W[12];
            if (!ElemWorld(reinterpret_cast<void*>(model), t.elem[k], W)) { continue; }
            float hs[3], c[3];
            int ax = 0;
            for (int j = 0; j < 3; ++j) { hs[j] = 0.5f * (t.emx[k][j] - t.emn[k][j]); c[j] = 0.5f * (t.emx[k][j] + t.emn[k][j]); if (hs[j] > hs[ax]) { ax = j; } }
            const int o1 = (ax + 1) % 3, o2 = (ax + 2) % 3;
            const float r = std::fmin(0.15f, std::fmax(0.012f, std::fmax(hs[o1], hs[o2])));
            const float half = std::fmax(0.0f, hs[ax] - r);
            V3 e = {};
            if (ax == 0) { e.x = half; } else if (ax == 1) { e.y = half; } else { e.z = half; }
            const V3 cc = { c[0], c[1], c[2] };
            t.part[t.np++] = { Xf(W, heavy::Sub(cc, e)), Xf(W, heavy::Add(cc, e)), r };
        }
        if (!t.np) { return false; }
    }
    if (g_corrOn[h]) {
        for (int k = 0; k < t.np; ++k) { t.part[k].a = heavy::Sub(t.part[k].a, g_pub[h]); t.part[k].b = heavy::Sub(t.part[k].b, g_pub[h]); }
    }
    (void)player;
    return true;
}

// The object's world transform and its inverse (the engine's own). False = unreadable.
bool ObjXf(void* o, float W[12], float I[12])
{
    if (!g_worldX || !g_invWorldX) { return false; }
    __try {
        void* ctl = static_cast<char*>(o) + 24;
        const float* w = g_worldX(ctl);
        if (!w) { return false; }
        for (int k = 0; k < 12; ++k) { W[k] = w[k]; }
        g_invWorldX(ctl, I);
        for (int k = 0; k < 12; ++k) { if (!std::isfinite(W[k]) || !std::isfinite(I[k])) { return false; } }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool TwoHandsOn(int h) { return h == 0 ? TwoHandGripping() : OffHandGripping(); }

// One hand's tool against the heavy objects near it: a blow on first contact (frozen ones woken if it is hard enough), a press while
// it stays in (the arm's strength, x2 with both hands on the weapon), and the drawn hand held out of the object.
void ToolTick(uintptr_t player, int h, ULONGLONG now)
{
    const bool empty = FistSwapHandEmpty(player, h);
    bool busy = g_g[h].obj || g_g[h].waking || PropStabLodged(h) || ClimbOwnsArms() || BodyGrabHandActive(1 - h) || PushGrabHandActive(1 - h) || LidHandCarrying(h) ||
                PhysWorldHolding(h) || RegripHandBusy(h) || (empty && !HandMayStrike(h)) ||   // G1: a hand closing to grip
                WeaponBodyGhost(h);   // WEAPONS L4: drawn inside something, it collides with nothing until it is out
    int type = -1;
    if (!empty) {
        int t = -1;
        FistSwapHeldItem(player, h, &t);
        type = t;
        if (!WeaponBodies || type < 0) { busy = true; }
    }
    if (busy || !PoseTool(player, h, type, now)) {
        g_tool[h].prevOk = false;
        if (g_corrOn[h]) { g_corrOn[h] = false; g_corr[h] = {}; g_pub[h] = {}; if (!g_g[h].obj) { Pin(h, false); } }
        g_lastTouch[h] = nullptr;
        return;
    }
    ToolBody& t = g_tool[h];
    const float dt = t.prevOk ? (now - t.prevMs) / 1000.0f : 0.0f;
    V3 vel[12];
    for (int k = 0; k < t.np; ++k) {
        const V3 mid = heavy::Mul(heavy::Add(t.part[k].a, t.part[k].b), 0.5f);
        vel[k] = t.prevOk && dt > 0.004f && dt < 0.1f ? heavy::Mul(heavy::Sub(mid, t.prevMid[k]), 1.0f / dt) : V3{};
        t.prevMid[k] = mid;
    }
    t.prevOk = true;
    t.prevMs = now;
    const float kg = heavy::ToolMassKg(type);
    const bool both = type >= 0 && TwoHandsOn(h);
    float gp[3], gc[9];
    if (!RigGripWorldRead(h, gp, gc, nullptr)) { return; }
    // the objects: known heavy ones (running) and frozen ones near this hand
    struct Obj { void* o; bool frozen; const float* mn; const float* mx; bool round; int axis; };
    Obj list[24];
    int nl = 0;
    for (Known& k : g_k) {
        if (!k.obj || !k.sized || nl >= 24 || k.mass <= HeavyPropLightMaxKg() || PhysWorldHoldingObject(k.obj) || HoldSpared(k.obj)) { continue; }
        list[nl++] = { k.obj, false, k.lmn, k.lmx, k.shape.kind == heavy::Kind::Round, k.shape.axis };
    }
    for (Frozen& f : g_fz) {
        if (f.obj && !BodyGrabObjectAlive(f.obj, f.id)) { f = Frozen{}; }   // test 28c: destroyed by the game - never touched
        if (!f.obj || !f.local || nl >= 24) { continue; }
        // N2: a hand holds it or has just let it go, or it was woken since it was seen asleep: it is no still thing any more
        if (PhysWorldHoldingObject(f.obj) || HoldSpared(f.obj)) { continue; }
        unsigned pend = 0;
        bool runs = false;
        if (PropShapeFit && BodyGrabPhysProbe(f.obj, &pend, &runs) == 1 && runs) { f = Frozen{}; continue; }
        const float sz[3] = { f.lmx[0] - f.lmn[0], f.lmx[1] - f.lmn[1], f.lmx[2] - f.lmn[2] };
        const heavy::Shape sh = heavy::ClassifyShape(sz);
        list[nl++] = { f.obj, true, f.lmn, f.lmx, sh.kind == heavy::Kind::Round, sh.axis };
    }
    // the tool's bounding sphere (optimisation: an object farther than its own half diagonal from it is not tested part by part)
    V3 tc = {};
    for (int k = 0; k < t.np; ++k) { tc = heavy::Add(tc, heavy::Add(t.part[k].a, t.part[k].b)); }
    tc = heavy::Mul(tc, 0.5f / static_cast<float>(t.np));
    float tr = 0.0f;
    for (int k = 0; k < t.np; ++k) {
        tr = std::fmax(tr, std::fmax(heavy::Len(heavy::Sub(t.part[k].a, tc)), heavy::Len(heavy::Sub(t.part[k].b, tc))) + t.part[k].r);
    }
    float bestPen = 0.0f;
    V3 bestN = {}, bestP = {}, bestV = {};
    Obj* bestO = nullptr;
    const char* bestWhat = "";
    int bestSolid = -1, bestOf = 0;
    static solids::Memory s_mem[2];   // the face of a thin wall this hand's tool is on
    solids::Memory mem;
    for (int i = 0; i < nl; ++i) {
        float W[12], I[12];
        if (!ObjXf(list[i].o, W, I)) { continue; }
        const V3 ctr = Xf(W, { 0.5f * (list[i].mn[0] + list[i].mx[0]), 0.5f * (list[i].mn[1] + list[i].mx[1]), 0.5f * (list[i].mn[2] + list[i].mx[2]) });
        const float hd = 0.5f * std::sqrt((list[i].mx[0] - list[i].mn[0]) * (list[i].mx[0] - list[i].mn[0]) +
                                          (list[i].mx[1] - list[i].mn[1]) * (list[i].mx[1] - list[i].mn[1]) +
                                          (list[i].mx[2] - list[i].mn[2]) * (list[i].mx[2] - list[i].mn[2]));
        if (heavy::Len(heavy::Sub(ctr, tc)) > hd + tr + 0.02f) { continue; }
        // N2: every solid it has (the list's box above only tells what is far away)
        pbody::Solid s[pbody::kSolidsMax];
        const char* what = "";
        const int ns = PropShapeFit ? SolidsOf(list[i].o, pbody::Pose{}, s, pbody::kSolidsMax, &what) : 0;
        if (ns > 0) {
            pbody::Cap tool[12];
            V3 rel[12], body;
            float bp[3], bv[3];
            if (!list[i].frozen && BodyGrabBodyVel(list[i].o, 0, bp, bv)) { body = ToV(bv); }
            for (int k = 0; k < t.np; ++k) { tool[k] = { t.part[k].a, t.part[k].b, t.part[k].r }; rel[k] = heavy::Sub(vel[k], body); }
            solids::Memory m = s_mem[h].obj == list[i].o ? s_mem[h] : solids::Memory{};
            const solids::Hit c = solids::Meet(m, list[i].o, s, ns, tool, rel, t.np);
            if (c.on && c.pen > bestPen && c.pen < 0.5f) {
                bestPen = c.pen;
                bestO = &list[i];
                bestP = c.at;
                bestN = c.n;
                bestV = vel[c.part];
                bestWhat = what;
                bestSolid = c.solid;
                bestOf = ns;
                mem = m;
            }
            continue;
        }
        for (int k = 0; k < t.np; ++k) {
            const heavy::CapsuleContact c = heavy::CapsuleVsShape(list[i].mn, list[i].mx, list[i].round, list[i].axis, Xf(I, t.part[k].a),
                                                                  Xf(I, t.part[k].b), t.part[k].r);
            if (c.pen > bestPen && c.pen < 0.5f) {
                bestPen = c.pen;
                bestO = &list[i];
                bestP = Xf(W, c.point);
                bestN = heavy::Norm(XfDir(W, c.normal));
                bestV = vel[k];
            }
        }
    }
    s_mem[h] = mem;
    if (!bestO) {
        g_lastTouch[h] = nullptr;
        if (g_corrOn[h]) {   // ease the hand back
            g_corr[h] = heavy::Mul(g_corr[h], 0.5f);
            if (heavy::Len(g_corr[h]) < 0.002f) { g_corrOn[h] = false; g_corr[h] = {}; if (!g_g[h].obj) { Pin(h, false); } }
        }
    } else {
        void* o = bestO->o;
        const V3 into = heavy::Mul(bestN, -1.0f);
        const float vClose = heavy::Dot(bestV, into);
        const bool fresh = g_lastTouch[h] != o;
        g_lastTouch[h] = o;
        static unsigned s_offLines = 0;
        if (fresh && bestOf > 0 && s_offLines < 150) {
            ++s_offLines;
            PropHit ph;
            LOG("[HEAVY] HELD OFF: the %s in the %s hand by '%s' %p (%s) - %s, %d of %d, %.0f mm in", type < 0 ? "bare hand itself" : "weapon", h ? "LEFT" : "RIGHT",
                PropIndexGet(o, &ph) ? ph.mesh : "?", o, bestO->frozen ? "asleep" : "awake", bestWhat, bestSolid + 1, bestOf, bestPen * 1000.0f);
        }
        const bool struckJust = g_struckObj[h] == o && now - g_struckMs[h] < 300;
        if (fresh && !struckJust && vClose > 0.8f) {
            if (bestO->frozen) {
                // test 27: a 14 kg propane tank, asleep after landing, took 3.7-4.0 kg m/s slaps under the 4.0 limit. The limit now scales
                // with the box's guessed mass (300 kg/m3 - a drum is part air): ~2.4 for that tank, the full limit for a 50 gal drum.
                const float vol = std::fabs((bestO->mx[0] - bestO->mn[0]) * (bestO->mx[1] - bestO->mn[1]) * (bestO->mx[2] - bestO->mn[2]));
                const float wake = std::fmax(1.0f, std::fmin(HeavyWakeMomentum, 0.15f * 300.0f * vol));
                if (kg * vClose >= wake) {
                    WakeAndBlow(o, bestP, into, kg, vClose, 0.0f, true, type < 0 ? "a hand's blow" : "a weapon's blow");
                } else if (g_lightLines < 30) {
                    ++g_lightLines;
                    LOG("[HEAVY] a %s's blow on frozen %p at %.1f m/s - %.1f kg m/s, under the wake limit %.1f: it stays put", type < 0 ? "hand" : "weapon",
                        o, vClose, kg * vClose, wake);
                }
            } else {
                ApplyBlow(o, bestP, into, kg, vClose, 0.0f, true, type < 0 ? "a hand's blow" : both ? "a two-handed weapon's blow" : "a weapon's blow");
            }
            g_struckObj[h] = o;
            g_struckMs[h] = now;
            Buzz(h, 0.25f + 0.08f * vClose, 60);
        }
        // the press: the arm leans on it (two arms on a two-handed hold)
        // G5: 300 N a hand, whatever the headset's rate (push::Steady), and a frozen one is freed by hands that lean on it
        const double t1 = Clock();
        const float since = static_cast<float>(t1 - g_pressAt[h]);
        g_pressAt[h] = t1;
        if (PropBigPush) { g_press[h] = { o, std::fmin(push::kPalmNPerM * bestPen, push::kHandN * (both ? 2.0f : 1.0f)), now }; }
        if (PropBigPush && bestO->frozen && push::LeansOn(g_lean[h], o, BothPress(o, now), now)) {
            g_lean[0] = g_lean[1] = push::Lean{};
            WakeAndBlow(o, bestP, into, 0.0f, 0.0f, 0.0f, true, "hands that lean on it");
        }
        if (!bestO->frozen) {
            const float cap = (WeaponPressN > 0.0f ? WeaponPressN : PropBigPush ? push::kHandN : HeavyHandForceN) * (both ? 2.0f : 1.0f);
            const float real = std::fmin(push::kPalmNPerM * bestPen, cap), F = PropBigPush ? push::Steady(real, since < 0.1f ? since : 0.011f) : real;
            float com[3], M = 0.0f;
            int bi = -1;
            const float at[3] = { bestP.x, bestP.y, bestP.z };
            if (F > 1.0f && BodyGrabBodyNear(o, at, &bi, com, &M) == 1) {
                const float f[3] = { into.x * F, into.y * F, into.z * F };
                BodyGrabPushBody(o, bi, at, f);
                PropGuardWrote(o, propguard::kPress);
                if (PropBigPush && BothPress(o, now) > 100.0f) { SlideNote(o, bi, kByHands, M, BothPress(o, now)); }
                if (Known* k = Find(o)) { k->playerMs = now; }
                if (real > 0.5f * cap && now - g_g[h].buzzMs >= 120) { g_g[h].buzzMs = now; Buzz(h, 0.05f + 0.3f * real / cap, 25); }
            }
        }
        // the drawn hand held out of it
        const V3 want = heavy::Mul(bestN, bestPen);
        g_corr[h] = heavy::Add(g_corr[h], heavy::Mul(heavy::Sub(want, g_corr[h]), heavy::Len(want) > heavy::Len(g_corr[h]) ? 0.75f : 0.3f));
        g_corrOn[h] = heavy::Len(g_corr[h]) > 0.002f;
    }
    if (g_corrOn[h] && !g_g[h].obj) {
        const float p[3] = { gp[0] + g_corr[h].x, gp[1] + g_corr[h].y, gp[2] + g_corr[h].z };
        Pin(h, true, p, gc, 5);   // its place only: a hand held off a crate still turns (the pin with a turn froze it, like the wall's)
        g_pub[h] = g_corr[h];
    } else {
        g_pub[h] = {};
    }
}

// ---- G5: the player runs into it ----
push::Going g_going;
push::Once g_once[6];
void RunTick(uintptr_t player, ULONGLONG now)
{
    float feet[3];
    RigLegs legs;   // a buggy, a rope, a ladder or a climb carries the player: that is no run, and its speed must not be left in g_going
    if (!PropBigPush || ClimbOwnsArms() || !RigLegsRead(&legs) || !legs.onFoot || !HandCollisionWorldPos(reinterpret_cast<void*>(player), feet)) { g_going = push::Going{}; return; }
    const V3 f = ToV(feet);
    push::Step(g_going, f, Clock());
    float fast = 0.0f;
    for (int i = 0; i < g_going.n; ++i) { fast = std::fmax(fast, heavy::Len(g_going.vel[i])); }
    bool waits = false;
    for (const push::Once& o : g_once) { waits = waits || (o.obj && !o.away); }
    if (fast < push::kRunMps && !waits) { return; }   // nothing to do, and nobody to see leave
    const float at[3] = { f.x, f.y + 0.8f, f.z };
    PropHit hits[12];
    const int n = PropIndexNear(at, 1.2f, propidx::kAnyPhys, hits, 12);
    for (push::Once& o : g_once) {   // out of reach = away from it
        bool here = false;
        for (int i = 0; i < n; ++i) { here = here || hits[i].obj == o.obj; }
        if (!here) { o.away = true; }
    }
    for (int i = 0; i < n; ++i) {
        const PropHit& p = hits[i];
        if (!p.obj || p.anchored || !p.movable || (p.kind & propidx::kWeapon) || p.mass < 15.0f || p.mass > 300.0f || HoldSpared(p.obj) || PropKickedJust(p.obj) || BodyGrabIsAi(p.obj)) { continue; }
        float W[12], I[12];
        if (!ObjXf(p.obj, W, I)) { continue; }
        const push::Meet m = push::MeetTurned(f, W, I, p.lmn, p.lmx, p.wmn, p.wmx);
        if (!m.on) { continue; }
        push::Once* o = &g_once[0];
        for (push::Once& x : g_once) { if (x.obj == p.obj) { o = &x; break; } if (x.at < o->at) { o = &x; } }
        if (!push::MayHit(*o, p.obj, m.gap, now)) { continue; }
        const bool running = (p.kind & propidx::kRunning) != 0;
        float c[3], v[3] = {};
        if (running && !BodyGrabBodyVel(p.obj, 0, c, v)) { continue; }
        const float mine = push::Toward(g_going, m.dir), its = heavy::Dot(ToV(v), m.dir), J = push::Run(mine, its, p.mass);
        if (!(J > 0.0f)) { continue; }
        push::Hit(*o, now);
        if (g_pushLines < 200) {
            ++g_pushLines;
            LOG("[PUSH] the player ran into '%s' %p (%.0f kg, %s) at %.1f m/s, it went %.1f m/s that way: %.0f N s", p.mesh, p.obj, p.mass, running ? "loose" : "frozen", mine, its, J);
        }
        g_ranInto = p.obj;
        g_ranMs = now;
        // at the height of its middle: it slides, and turns only if it is hit off the centre
        const V3 hit = running ? V3{ m.at.x, c[1], m.at.z } : m.at;
        if (!running) { WakeAndBlow(p.obj, hit, m.dir, 0.0f, 0.0f, J, true, "the player running into it", kByRun); } else { ExactPush(p.obj, &hit, m.dir, J, kByRun); }
        return;   // one thing at a time
    }
}

// ---- thrown things and blasts ----
// G5: a loose prop after a blast: what the engine gave it is read for 60 ms, then only what is missing is added
struct AfterBlast { void* obj = nullptr; int id = -1; V3 dir, at; float J = 0.0f, kg = 0.0f, best = -99.0f, dist = 0.0f; bool mid = false; ULONGLONG until = 0; char mesh[40] = {}; };
AfterBlast g_after[24];
void AfterBlastTick(ULONGLONG now)
{
    for (AfterBlast& a : g_after) {
        if (!a.obj) { continue; }
        float c[3], v[3];
        if (!BodyGrabObjectAlive(a.obj, a.id) || !BodyGrabBodyVel(a.obj, 0, c, v)) { a = AfterBlast{}; continue; }
        a.best = std::fmax(a.best, heavy::Dot(ToV(v), a.dir));
        if (now < a.until) { continue; }
        const float J = a.mid ? push::Missing(a.J, a.kg, a.best) : 0.0f;   // mid = a big one. A can flies as it does today: told, not touched
        if (g_pushLines < 200) {
            ++g_pushLines;
            LOG("[PUSH] a blast %.1f m from the loose '%s' %p (%.1f kg): the engine gave it %.1f m/s, it should have %.1f - %s%.0f N s", a.dist, a.mesh, a.obj, a.kg, a.best, a.J / a.kg,
                J > 0.1f * a.J ? "adding " : a.mid ? "enough, " : "small, left to the engine, ", J);
        }
        const V3 at = ToV(c);
        if (J > 0.1f * a.J && !HoldSpared(a.obj)) { ExactPush(a.obj, a.mid ? nullptr : &at, a.dir, J, kByBlast); }
        a = AfterBlast{};
    }
}
// One prop in a blast. True = freed, or followed.
bool Blasted(const PropHit& p, const PropBlast& b, V3 away, float d, V3 c)
{
    const float* mn = p.wmn;
    const float* mx = p.wmx;
    const V3 level = heavy::Norm({ away.x, 0.0f, away.z }), face = heavy::Len(away) > 0.05f ? heavy::Norm(away) : V3{ 0, 1, 0 };
    const float m2 = push::FacingM2(mn, mx, face), J = push::Blast(PropBlastImpulse(b, d), m2, p.mass);
    if (J < std::fmin(HeavyWakeMomentum, 0.5f * p.mass)) { return false; }
    // a big one slides off along the floor (a little lifted), a small one is thrown as it always was
    const bool big = m2 >= 1.0f;
    const V3 dir = big && heavy::Len(level) > 0.5f ? heavy::Norm({ level.x, 0.1f, level.z }) : heavy::Norm(heavy::Add(face, { 0.0f, 0.3f, 0.0f }));
    const V3 at = { c.x - dir.x * 0.5f * (mx[0] - mn[0]), c.y + 0.25f * (mx[1] - mn[1]), c.z - dir.z * 0.5f * (mx[2] - mn[2]) };
    ImpactNoteOthers(p.obj);   // PX1: a loose one flies by the engine's own push
    if (!(p.kind & propidx::kRunning)) { return WakeAndBlow(p.obj, at, dir, 0.0f, 0.0f, J, false, "the game's blast", kByBlast, big) == 1; }
    for (AfterBlast& a : g_after) {
        if (a.obj && a.obj != p.obj) { continue; }
        a = AfterBlast{ p.obj, p.id, dir, at, J, p.mass, -99.0f, d, big, GetTickCount64() + 60, {} };
        std::snprintf(a.mesh, sizeof(a.mesh), "%s", p.mesh);
        return true;
    }
    return false;
}
struct KickNote { V3 pos, dv; float mass; };
KickNote g_kn[16];
int g_knN = 0;
ULONGLONG g_blastMs = 0;
// THE GAME'S BLASTS (test 29: a red barrel exploded next to a car, the car flew, and no prop near it was freed - the guess below, from
// two gibs at 0.3 m, gave ~0.1 N s at 3 m against heavy_wake_momentum 4). An explosive prop the index found destroyed is the blast centre,
// with the game's own range and strength (explodingobject.pre): every frozen prop in range is woken and thrown away from it.
void GameBlastTick()
{
    PropBlast pb[8];
    const int nb = HeavyBlasts ? PropIndexTakeBlasts(pb, 8) : 0;
    if (nb > 0 && PropBigPush) { g_blastMs = GetTickCount64(); }   // this one is known: BlastTick must not read it a second time from what it threw
    for (int i = 0; i < nb; ++i) {
        int woken = 0, inRange = 0;
        float nearest = 1e9f;
        const V3 bc = { pb[i].pos[0], pb[i].pos[1], pb[i].pos[2] };
        PropGuardBlast(pb[i].pos, pb[i].rangeM + 2.0f);
        // the sleeping props around the BLAST (not the player): the index covers 26 m around the player
        PropHit hits[32];
        const int nh = PropIndexNear(pb[i].pos, pb[i].rangeM, PropBigPush ? propidx::kAnyPhys : propidx::kFrozen, hits, 32);
        for (int k = 0; k < nh; ++k) {
            if (!hits[k].obj || (hits[k].kind & propidx::kWeapon) || !hits[k].movable) { continue; }
            const float* mn = hits[k].wmn;
            const float* mx = hits[k].wmx;
            const V3 c = { 0.5f * (mn[0] + mx[0]), 0.5f * (mn[1] + mx[1]), 0.5f * (mn[2] + mx[2]) };
            const V3 away = heavy::Sub(c, bc);
            const float d = heavy::Len(away);
            ++inRange;
            nearest = std::fmin(nearest, d);
            if (PropBigPush) {
                if (!hits[k].anchored && hits[k].mass > 0.05f && hits[k].mass <= 600.0f && !HoldSpared(hits[k].obj) && Blasted(hits[k], pb[i], away, d, c)) { ++woken; }
                continue;
            }
            const float J = PropBlastImpulse(pb[i], d);
            if (J < HeavyWakeMomentum) { continue; }
            const V3 dir = heavy::Norm(heavy::Add(heavy::Mul(away, 1.0f / std::fmax(d, 0.01f)), { 0.0f, 0.3f, 0.0f }));
            const V3 at = { c.x - dir.x * 0.5f * (mx[0] - mn[0]), c.y + 0.25f * (mx[1] - mn[1]), c.z - dir.z * 0.5f * (mx[2] - mn[2]) };
            if (WakeAndBlow(hits[k].obj, at, dir, 0.0f, 0.0f, J, false, "the game's blast") == 1) { ++woken; }
        }
        if (g_blastLines < 30) {
            ++g_blastLines;
            LOG("[HEAVY] GAME BLAST '%s' (%s, %.1f m, x%.2f) at (%.1f %.1f %.1f) - %d %sprops in range (nearest %.1f m), %d freed and thrown",
                pb[i].mesh, pb[i].preset, pb[i].rangeM, pb[i].ratio, bc.x, bc.y, bc.z, inRange, PropBigPush ? "" : "frozen ", inRange ? nearest : 0.0f, woken);
        }
    }
}

void BlastTick(ULONGLONG now)
{
    GameBlastTick();
    AfterBlastTick(now);
    const int n = g_knN;
    g_knN = 0;
    if (!HeavyBlasts || n < 2 || now - g_blastMs < 1000) { return; }
    V3 pos[16], dv[16];
    float m[16];
    for (int i = 0; i < n; ++i) { pos[i] = g_kn[i].pos; dv[i] = g_kn[i].dv; m[i] = g_kn[i].mass; }
    const heavy::Blast b = heavy::FindBlast(pos, dv, m, n);
    if (!b.found) { return; }
    g_blastMs = now;
    const float bp[3] = { b.centre.x, b.centre.y, b.centre.z };
    PropGuardBlast(bp, 12.0f);
    int woken = 0;
    for (Frozen& f : g_fz) {
        if (f.obj && !PhysAlive(f.obj, f.id, physguard::kBlastFrozen)) { f = Frozen{}; }   // PF3: named when refused
        if (!f.obj) { continue; }
        const float* mn = f.wmn;
        const float* mx = f.wmx;
        const V3 c = { 0.5f * (mn[0] + mx[0]), 0.5f * (mn[1] + mx[1]), 0.5f * (mn[2] + mx[2]) };
        const V3 away = heavy::Sub(c, b.centre);
        const float d = heavy::Len(away);
        const float J = heavy::BlastImpulseAt(b, d);
        if (J < HeavyWakeMomentum) { continue; }
        V3 dir = heavy::Norm(heavy::Add(heavy::Mul(away, 1.0f / std::fmax(d, 0.01f)), { 0.0f, 0.3f, 0.0f }));
        void* o = f.obj;
        // the push lands on the side facing the blast, above the middle (it topples, not just slides)
        const V3 at = { c.x - dir.x * 0.5f * (mx[0] - mn[0]), c.y + 0.25f * (mx[1] - mn[1]), c.z - dir.z * 0.5f * (mx[2] - mn[2]) };
        if (WakeAndBlow(o, at, dir, 0.0f, 0.0f, J, false, "a blast") == 1) { ++woken; }
    }
    if (g_blastLines < 30) {
        ++g_blastLines;
        LOG("[HEAVY] BLAST at (%.1f %.1f %.1f), read from %d bodies it threw (%.0f N s each at %.1f m) - %d frozen objects freed and thrown",
            b.centre.x, b.centre.y, b.centre.z, b.n, b.impulse, b.meanDist, woken);
    }
}

bool g_said = false;

}  // namespace

float HeavyPropHoldFromKg() { return HeavyProps && PhysGrabProps && HoldByJoint() ? 0.0f : HeavyPropLightMaxKg(); }
bool HeavyPropLimb(int side, void* limb)
{
    if (side < 0 || side > 1 || !limb || !InterlockedCompareExchange(&g_limbsOn[side], 0, 0)) { return false; }
    int id = -1;
    if (!BodyGrabObjectId(limb, &id)) { return false; }
    InterlockedExchange(&g_limbId[side], id);
    InterlockedExchangePointer(&g_limbCand[side], limb);
    InterlockedExchange64(&g_limbMs[side], static_cast<LONG64>(GetTickCount64()));
    return true;
}
void* HeavyPropHeldLimb(int side) { return side >= 0 && side <= 1 && g_g[side].limb ? g_g[side].obj : nullptr; }
bool HeavyPropHoldsObject(const void* obj) { return obj && ((g_g[0].joint && g_g[0].obj == obj) || (g_g[1].joint && g_g[1].obj == obj)); }
float HeavyPropLightMaxKg() { return HeavyProps ? HeavyLightMaxKg : 60.0f; }
bool HeavyPropHandActive(int hand) { return hand >= 0 && hand <= 1 && (g_g[hand].obj != nullptr || PropStabLodged(hand) || BarPullHandActive(hand)); }
bool HeavyPropHandTaken(int hand) { return HeavyPropHandActive(hand) || (hand >= 0 && hand <= 1 && (g_g[hand].waking || InterlockedCompareExchange(&g_claim[hand], 0, 0) != 0)); }
bool HeavyPropObjXf(void* obj, float W[12], float I[12]) { return obj && ObjXf(obj, W, I); }
bool HeavyPropPressed(const void* obj)   // test 6 H2: the hands only (not running into it)
{
    const ULONGLONG now = GetTickCount64();
    if (!PropBigPush || !obj) { return false; }
    for (const Press& p : g_press) { if (p.obj == obj && now - p.ms < 300) { return true; } }
    return false;
}
bool HeavyPropPushed(const void* obj)
{
    const ULONGLONG now = GetTickCount64();
    if (!PropBigPush || !obj) { return false; }
    for (const Press& p : g_press) { if (p.obj == obj && now - p.ms < 300) { return true; } }
    return g_ranInto == obj && now - g_ranMs < 1500;
}
bool HeavyPropKicked(void* obj, const float at[3], const float dir[3], float J)
{
    if (!Ready() || !obj || !(J > 0.0f)) { return false; }
    const V3 d = ToV(dir), p = at ? ToV(at) : V3{};
    unsigned pend = 0;
    bool running = false;
    if (BodyGrabPhysProbe(obj, &pend, &running) == 1 && !running) { return WakeAndBlow(obj, p, d, 0.0f, 0.0f, J, true, "a kick", kByKick, !at) == 1; }
    return ExactPush(obj, at ? &p : nullptr, d, J, kByKick);
}
bool HeavyPropMeshName(void* obj, char* out, int n)
{
    if (!obj || !out || n < 2 || !Ready()) { return false; }
    MeshName(obj, out, static_cast<size_t>(n));
    return out[0] != 0;
}
bool HeavyPropBodyMotion(void* obj, int bi, const float at[3], float vel[3], float ang[3])
{
    void* body = Ready() ? BodyGrabBodyPtr(obj, bi) : nullptr;
    V3 v, w;
    if (!body || !CallVec(g_pointVel, body, ToV(at), &v) || !CallRef(g_angVel, body, &w) || !Fin(v) || !Fin(w)) { return false; }
    FromV(v, vel);
    FromV(w, ang);
    return true;
}
void HeavyPropNotePlayer(void* obj, float mass)
{
    const ULONGLONG now = GetTickCount64();
    if (Known* k = Learn(obj, mass, now)) { k->playerMs = k->seenMs = now; }
}
bool HeavyPropPubCorr(int hand, float out[3])
{
    if (hand < 0 || hand > 1 || !g_corrOn[hand]) { return false; }
    out[0] = g_pub[hand].x; out[1] = g_pub[hand].y; out[2] = g_pub[hand].z;
    return true;
}
bool HeavyPropHandOnProp(int hand) { return hand >= 0 && hand <= 1 && (InterlockedCompareExchange(&g_onProp[hand], 0, 0) != 0 || BarPullNear(hand) || BarPullHandActive(hand)); }

void HeavyPropGripPoll(bool leftOwned, bool rightOwned, bool& withholdL1, bool& withholdR1)
{
    static heavy::LatePress s_press[2];
    for (int h = 0; h < 2; ++h) {
        if (!HeavyProps) { InterlockedExchange(&g_claim[h], 0); s_press[h] = heavy::LatePress{}; continue; }
        float sq = 0.0f;
        const LONG claimed = InterlockedCompareExchange(&g_claim[h], 0, 0);
        const bool down = GetControllerSqueeze(h ? kLeftHand : kRightHand, sq) && sq >= (claimed ? 0.35f : 0.6f);
        const bool owned = h ? leftOwned : rightOwned;
        const bool press = heavy::PressNow(s_press[h], down, owned, GetTickCount64());
        if (!claimed && BarPullPoll(h, press, down)) { if (h) { withholdL1 = true; } else { withholdR1 = true; } continue; }   // R4: the bar under the palm first
        if (claimed) {
            if (!down) { InterlockedExchange(&g_claim[h], 0); }
        } else if (press) {
            void* c = InterlockedCompareExchangePointer(&g_cand[h], nullptr, nullptr);
            ULONGLONG age = GetTickCount64() - static_cast<ULONGLONG>(InterlockedCompareExchange64(&g_candMs[h], 0, 0));
            const ULONGLONG limbAge = GetTickCount64() - static_cast<ULONGLONG>(InterlockedCompareExchange64(&g_limbMs[h], 0, 0));
            if (limbAge < 60) { c = InterlockedCompareExchangePointer(&g_limbCand[h], nullptr, nullptr); age = limbAge; }   // H2: this poll's
            if (c && age < 250) {
                InterlockedExchangePointer(&g_claimObj[h], c);
                InterlockedExchange(&g_claim[h], 1);
            }
        }
        if (InterlockedCompareExchange(&g_claim[h], 0, 0)) { if (h) { withholdL1 = true; } else { withholdR1 = true; } }
    }
}

bool HeavyPropHandPin(int side, float pos[3], float rot[9], int* mode)
{
    if (side < 0 || side > 1 || !HeavyProps) { return false; }
    if (PropStabHandPin(side, pos, rot)) { if (mode) { *mode = 1; } return true; }   // P1
    if (BarPullPin(side, pos, rot)) { if (mode) { *mode = 5; } return true; }         // R4
    AcquireSRWLockShared(&g_pinLock);
    const bool ok = g_pinOn[side] && GetTickCount64() - g_pinMs[side] < 150;
    if (ok) {
        for (int i = 0; i < 3; ++i) { pos[i] = g_pinPos[side][i]; }
        for (int i = 0; i < 9; ++i) { rot[i] = g_pinRot[side][i]; }
    }
    const int how = g_pinMode[side];
    ReleaseSRWLockShared(&g_pinLock);
    if (ok && mode) { *mode = how; }
    return ok;
}

void HeavyPropOnHit(void* obj, void* enemy, bool knocked, float mass)
{
    if (!HeavyProps || !HeavyRollThrough || !obj) { return; }
    Known* k = Find(obj);
    if (!k || !k->prevOk || !(mass >= 40.0f)) { return; }
    const float m = HandCollisionHeavyOf(enemy) == 1 ? 150.0f : 70.0f;
    k->keep = heavy::RollThroughKeep(mass, m, knocked);
    k->v0 = k->prevV;
    k->w0 = k->prevW;
    k->carryUntil = GetTickCount64() + 250;
    if (g_hitLines < 60) {
        ++g_hitLines;
        LOG("[HEAVY] ROLL-THROUGH %s %p (%.0f kg at %.2f m/s) %s enemy %p (~%.0f kg) - keeps %.0f%% of its speed", k->cls, obj, mass,
            heavy::Len(k->prevV), knocked ? "felled" : "hit (still standing)", enemy, m, k->keep * 100.0f);
    }
}

float HeavyPropReachOf(const void* obj)
{
    const Known* k = Find(obj);
    if (!k || !k->sized) { return 0.0f; }
    if (k->shape.kind == heavy::Kind::Round) { return k->shape.radius; }
    return 0.5f * std::fmin(k->size[0], std::fmin(k->size[1], k->size[2])) + 0.05f;
}

void HeavyPropTick(uintptr_t player)
{
    for (int h = 0; h < 2; ++h) { InterlockedExchange(&g_limbsOn[h], HeavyProps && player && PhysGrabProps && HoldByJoint() && HandFree(player, h) ? 1 : 0); }   // H2
    if (!HeavyProps || !player) {
        for (int h = 0; h < 2; ++h) { if (g_g[h].obj || g_g[h].waking) { GripEnd(h, "heavy_props off"); } }
        PropStabReset("heavy_props off");
        BarPullTick(0);
        InterlockedExchange(&g_onProp[0], 0);
        InterlockedExchange(&g_onProp[1], 0);
        return;
    }
    for (int h = 0; h < 2; ++h) { OnPropTick(h); }   // before Ready(): the climb's question needs only the index
    if (!Ready()) { return; }
    const ULONGLONG now = GetTickCount64();
    if (!g_said) {
        g_said = true;
        LOG("[HEAVY] heavy objects ON (logged once) - over %.0f kg held by the point, %.0f N a hand, unfix %s, roll %s (resistance %.3f), "
            "roll-through %s, kicks %s, heavy hits from %.1f m/s",
            HeavyLightMaxKg, HeavyHandForceN, HeavyUnfix ? "on" : "off", HeavyRoll ? "on" : "off", HeavyRollResistance,
            HeavyRollThrough ? "on" : "off", PropKick ? HeavyKick ? "on (the drawn leg, or foot trackers)" : "on (the drawn leg)" : "off", HeavyImpactMinMps);
    }
    BarPullTick(player);   // R4
    for (int h = 0; h < 2; ++h) {
        GripTick(player, h, now);
        Candidate(player, h, now);
    }
    PutDownTick(now);
    ScanKnown(player, now);
    PendingTick(now);
    BlastTick(now);   // what impact.cpp noted last update
    KnownTick(now);
    PropKickTick(player);     // K1: before the run, whose body follows the leg
    RunTick(player, now);     // G5
    SlideTick(now);
    ActorTick(player, now);   // P2: zombies and NPCs push frozen props
    SqueezeSummary(now);      // P3: how many presses named what they were on
    PropStabTick(player);     // P1: a held tip going into a prop - before the weapon bodies, which would hold it out
    for (int h = 0; h < 2; ++h) { ToolTick(player, h, now); }   // Round D: hands and weapon bodies against heavy objects
}

void HeavyPropStrike(void* obj, const float p[3], const float n[3], const float v[3], int toolType, int hand)
{
    if (!HeavyProps || !obj || hand < 0 || hand > 1 || PropStabLodgedIn(hand, obj) || HoldSpared(obj) || (toolType < 0 && !HandMayStrike(hand))) { return; }
    const V3 into = heavy::Mul(heavy::Norm(ToV(n)), -1.0f);
    const float vClose = heavy::Dot(ToV(v), into);
    const float kg = heavy::ToolMassKg(toolType);
    if (vClose < 0.8f || kg * vClose < HeavyWakeMomentum) { return; }
    if (WakeAndBlow(obj, ToV(p), into, kg, vClose, 0.0f, true, toolType < 0 ? "a hand's blow (a wall-stop)" : "a weapon's blow (a wall-stop)") != 0) {
        g_struckObj[hand] = obj;
        g_struckMs[hand] = GetTickCount64();
    }
}

void HeavyPropProjectile(void* obj, const float pos[3], const float vel[3], float mass, float dt, bool player)
{
    if (!HeavyProps || !HeavyUnfix || !obj || !(mass > 0.0f)) { return; }
    const V3 p = ToV(pos), v = ToV(vel);
    const float sp = heavy::Len(v);
    if (sp < 1.0f || mass * sp < HeavyWakeMomentum) { return; }
    const float look = std::fmin(0.25f, std::fmax(0.0f, dt) + 0.12f);
    const V3 end = heavy::Add(p, heavy::Mul(v, look));
    const float r = std::fmax(0.10f + 0.04f * std::cbrt(mass), HeavyPropReachOf(obj));
    for (Frozen& f : g_fz) {
        if (f.obj && !BodyGrabObjectAlive(f.obj, f.id)) { f = Frozen{}; }
        if (!f.obj || f.obj == obj) { continue; }
        float t = 0.0f;
        V3 at;
        if (!heavy::SweepBox(p, end, r, f.wmn, f.wmx, &t, &at)) { continue; }
        // woken BEFORE it arrives: the engine's own collision of the two bodies does the rest. Already touching: the impulse by hand.
        void* o = f.obj;
        char what[96];
        std::snprintf(what, sizeof(what), "a thrown %.1f kg body at %.1f m/s%s", mass, sp, player ? " (the player's)" : "");
        if (t <= 0.0f) { WakeAndBlow(o, at, heavy::Mul(v, 1.0f / sp), mass, sp, 0.0f, player, what); }
        else { WakeAndBlow(o, at, heavy::Mul(v, 1.0f / sp), 0.0f, 0.0f, 0.0f, player, what); }
    }
}

void HeavyPropNoteKicked(const float pos[3], const float dv[3], float mass)
{
    if (!HeavyProps || !HeavyBlasts || g_knN >= 16) { return; }
    const V3 d = ToV(dv);
    if (heavy::Len(d) < 5.0f || !(mass > 0.0f)) { return; }
    g_kn[g_knN++] = { ToV(pos), d, mass };
}

// Grab-anywhere (regrip.cpp): the weapon in `hand` as its body last posed - its long axis (the longest part's direction) and how far
// it reaches along it either side of `from`, each part's ends and radius included. Game thread.
bool HeavyPropWeaponSpan(int hand, const float from[3], float axisW[3], float* amin, float* amax, uintptr_t* model)
{
    if (hand < 0 || hand > 1) { return false; }
    const ToolBody& t = g_tool[hand];
    if (t.type < 0 || !t.model || t.np <= 0) { return false; }
    int li = 0;
    float best = -1.0f;
    for (int k = 0; k < t.np; ++k) {
        const float L = heavy::Len(heavy::Sub(t.part[k].b, t.part[k].a)) + 2.0f * t.part[k].r;
        if (L > best) { best = L; li = k; }
    }
    V3 ax = heavy::Sub(t.part[li].b, t.part[li].a);
    if (heavy::Len(ax) < 0.02f) { return false; }
    ax = heavy::Norm(ax);
    const V3 f = ToV(from);
    float lo = 1e9f, hi = -1e9f;
    for (int k = 0; k < t.np; ++k) {
        const float pa = heavy::Dot(heavy::Sub(t.part[k].a, f), ax), pb = heavy::Dot(heavy::Sub(t.part[k].b, f), ax);
        lo = std::fmin(lo, std::fmin(pa, pb) - t.part[k].r);
        hi = std::fmax(hi, std::fmax(pa, pb) + t.part[k].r);
    }
    FromV(ax, axisW);
    *amin = lo;
    *amax = hi;
    if (model) { *model = t.model; }
    return true;
}
// The model's world rotation (columns normalised). False = unreadable.
bool HeavyPropModelRot(uintptr_t model, float R[9])
{
    float W[12], I[12];
    if (!model || !ObjXf(reinterpret_cast<void*>(model), W, I)) { return false; }
    for (int c = 0; c < 3; ++c) {
        const float l = std::sqrt(W[c] * W[c] + W[4 + c] * W[4 + c] + W[8 + c] * W[8 + c]);
        if (!(l > 1e-4f)) { return false; }
        for (int r = 0; r < 3; ++r) { R[3 * r + c] = W[4 * r + c] / l; }
    }
    return true;
}
// The tool's parts posed this update (regrip's grab test). Count; parts as a b r.
bool HeavyPropOwnsTouch(const void* obj)
{
    if (!HeavyProps || !WeaponBodies || !obj || !PropHasFit(obj)) { return false; }
    const ULONGLONG now = GetTickCount64();
    for (const Frozen& f : g_fz) { if (f.obj == obj && f.local && now - f.seenMs <= 2000) { return true; } }
    return false;
}
int HeavyPropToolParts(int hand, float (*a)[3], float (*b)[3], float* r, int cap)
{
    if (hand < 0 || hand > 1) { return 0; }
    const ToolBody& t = g_tool[hand];
    if (t.type < 0) { return 0; }
    int n = 0;
    for (int k = 0; k < t.np && n < cap; ++k, ++n) { FromV(t.part[k].a, a[n]); FromV(t.part[k].b, b[n]); r[n] = t.part[k].r; }
    return n;
}

}  // namespace dlvr
