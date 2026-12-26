// propguard.cpp - F1 (propguard.h).
// STOPPING A PROP'S PHYSICS: IPhysicsConfig::StopPhysics (engine +3089F0), read 2026-12-15 before its first use (engine of 2026-11-29):
//   - it jumps through the config's owner (cfg+0x38, vfunc +0x648 = +137C70): outside a physics step it destroys the IPhysics at once
//     (+3A4550: the game object is told, the body's state kept in cfg+0x20 for the next start, the object deleted) and clears cfg+0x28;
//     during a step it only queues the job.
//   - its users are the engine's own: CControlObject's enable switch (+13A800, vfunc +0x4F0 - stops the main config and every extra one, and
//     starts them again) and the change of a config's physics type (+137110). gamedll never calls it. Neither does anything after it that a
//     caller would have to repeat.
//   - so: the body must be standing still first (its velocity would come back with the next start), and every body pointer is dead after.
#include "propguard.h"
#include "costp.h"   // PERF-P

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <type_traits>

#include "bodygrab.h"    // PhysProbe / BodyPtr / ObjectId / ObjectAlive / AisNear / IsAi / HeldObject
#include "lidhand.h"     // LidObjWorld
#include "physbody.h"    // BodyClassName
#include "physjoint.h"   // the fallback: a Fixed joint to the world
#include "physrebar.h"   // RebarProbeTick, the carried rebar (R1)
#include "propguard_logic.h"
#include "propindex.h"
#include "propindex_logic.h"
#include "propopen.h"     // PileGuard (test 6 H2)
#include "stabstick.h"   // StabStickHolds
#include "spike_spots.inc"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {

using namespace propguard;

using Vec3RefFn = const float*(__fastcall*)(const void*);
using SetVecFn = void(__fastcall*)(void*, const float*);
using IntFn = int(__fastcall*)(const void*);
using JointAtFn = void*(__fastcall*)(const void*, int);
using VoidFn = void(__fastcall*)(void*);
using BindFn = void*(__fastcall*)(void*);
using FloatFn = float(__fastcall*)(const void*);
using MtxRefFn = const float*(__fastcall*)(void*);
using InvMtxFn = void(__fastcall*)(void*, float*);
using SetMtxFn = void(__fastcall*)(void*, const float*);
using StrRetFn = void*(__fastcall*)(void*, void*);
using FreeFn = void(__cdecl*)(void*);

struct Api {
    Vec3RefFn pos = nullptr, lin = nullptr, ang = nullptr, force = nullptr, contactPos = nullptr;
    SetVecFn setLin = nullptr, setAng = nullptr;
    IntFn contacts = nullptr, gravity = nullptr;
    JointAtFn contactAt = nullptr, jointBody = nullptr;
    VoidFn stop = nullptr;
    BindFn bind = nullptr;
    FloatFn mass = nullptr;
    MtxRefFn worldX = nullptr;
    InvMtxFn invX = nullptr;
    SetMtxFn setX = nullptr;
    StrRetFn mesh = nullptr;
    FreeFn crtFree = nullptr;
};
Api g_api;
int g_ready = 0;

bool Ready()
{
    if (g_ready) { return g_ready > 0; }
    const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    auto get = [&](auto& fn, const char* n) { fn = en ? reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(en, n)) : nullptr; };
    get(g_api.pos, "?GetPosition@IPhBody@@QEBAAEBVvec3@@XZ");
    get(g_api.lin, "?GetLinearVel@IPhBody@@QEBAAEBVvec3@@XZ");
    get(g_api.ang, "?GetAngularVel@IPhBody@@QEBAAEBVvec3@@XZ");
    get(g_api.force, "?GetForce@IPhBody@@QEBAAEBVvec3@@XZ");
    get(g_api.setLin, "?SetLinearVel@IPhBody@@QEAAXAEBVvec3@@@Z");
    get(g_api.setAng, "?SetAngularVel@IPhBody@@QEAAXAEBVvec3@@@Z");
    get(g_api.contacts, "?GetNumContactJoints@IPhBody@@QEBAHXZ");
    get(g_api.contactAt, "?GetContactJoint@IPhBody@@QEBAPEAUIPhJointContact@@H@Z");
    get(g_api.jointBody, "?GetBody@IPhJoint@@QEBAPEAUIPhBody@@H@Z");
    get(g_api.contactPos, "?GetContactPos@IPhJointContact@@QEBAAEBVvec3@@XZ");
    get(g_api.gravity, "?GetGravityMode@IPhBody@@QEBAHXZ");
    get(g_api.mass, "?GetMass@IPhBody@@QEBAMXZ");
    get(g_api.stop, "?StopPhysics@IPhysicsConfig@@QEAAXXZ");
    get(g_api.bind, "?PhysicsBind@IControlObject@@QEAAPEAVIPhysicsBind@@XZ");
    get(g_api.worldX, "?GetWorldXform@IControlObject@@QEBAAEBVmtx34@@XZ");
    get(g_api.invX, "?GetInvWorldXform@IControlObject@@QEBAXAEAVmtx34@@@Z");
    get(g_api.setX, "?SetWorldXform@IControlObject@@QEAAXAEBVmtx34@@@Z");
    get(g_api.mesh, "?GetMeshName@IModelObject@@QEBA?AV?$string_base@D@ttl@@XZ");
    const HMODULE crt = GetModuleHandleA("ucrtbase.dll");
    g_api.crtFree = crt ? reinterpret_cast<FreeFn>(GetProcAddress(crt, "free")) : nullptr;
    const bool core = g_api.pos && g_api.lin && g_api.ang && g_api.setLin && g_api.setAng && g_api.contacts && g_api.worldX && g_api.invX;
    g_ready = core ? 1 : -1;
    LOG("[ANCHOR] %s - body calls %s, contact joints %s, StopPhysics %s, SetWorldXform %s | prop_anchor_spiked %s, prop_lift_guard %s",
        core ? "READY" : "*** OFF: an engine export is missing ***", core ? "resolved" : "MISSING",
        g_api.contactAt && g_api.jointBody ? "readable" : "NO (the other object stays unnamed)",
        g_api.stop && g_api.bind ? "yes" : "NO (the joint fallback only)", g_api.setX ? "yes" : "NO", PropAnchorSpiked ? "ON" : "off",
        PropLiftGuard ? "ON" : "off");
    return core;
}

// ---- SEH-guarded engine calls (no C++ objects in these frames) ----
bool Vec(Vec3RefFn fn, const void* b, float out[3])
{
    if (!fn) { return false; }
    __try {
        const float* p = fn(b);
        if (!p) { return false; }
        for (int k = 0; k < 3; ++k) { out[k] = p[k]; if (!std::isfinite(out[k])) { return false; } }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SetVec(SetVecFn fn, void* b, const float v[3])
{
    __try { const float a[4] = { v[0], v[1], v[2], 0.0f }; fn(b, a); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
int Int(IntFn fn, const void* b, int bad)
{
    if (!fn) { return bad; }
    __try { return fn(b); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return bad; }
}
float BodyMassOf(const void* b)
{
    if (!g_api.mass) { return -1.0f; }
    __try { return g_api.mass(b); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1.0f; }
}
bool WorldX(void* obj, float W[12])
{
    __try {
        const float* m = g_api.worldX(static_cast<char*>(obj) + 24);
        if (!m) { return false; }
        for (int k = 0; k < 12; ++k) { W[k] = m[k]; if (!std::isfinite(W[k])) { return false; } }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool InvX(void* obj, float I[12])
{
    __try {
        g_api.invX(static_cast<char*>(obj) + 24, I);
        for (int k = 0; k < 12; ++k) { if (!std::isfinite(I[k])) { return false; } }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SetX(void* obj, const float W[12])
{
    if (!g_api.setX) { return false; }
    __try { g_api.setX(static_cast<char*>(obj) + 24, W); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// the main config, the way the game reaches it (PhysicsBind -> vfunc +208; bodygrab's ConfigOf), then StopPhysics on it
bool StopMain(void* obj)
{
    if (!g_api.stop || !g_api.bind) { return false; }
    __try {
        void* bind = g_api.bind(static_cast<char*>(obj) + 24);
        if (!bind) { return false; }
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(bind);
        void* cfg = reinterpret_cast<BindFn>(*reinterpret_cast<const uintptr_t*>(vt + 208))(bind);
        if (!cfg) { return false; }
        g_api.stop(cfg);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void MeshOf(void* obj, char* out, size_t n)
{
    out[0] = 0;
    if (!g_api.mesh || !g_api.crtFree) { return; }
    struct Str { char* p; uint32_t len, cap; } s{ nullptr, 0, 0 };
    __try {
        g_api.mesh(obj, &s);
        if (s.p) {
            size_t i = 0;
            for (; i + 1 < n && i < s.len && s.p[i]; ++i) { out[i] = s.p[i]; }
            out[i] = 0;
            g_api.crtFree(s.p);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { out[0] = 0; }
}
// The game object a body belongs to: body+0x18 = its CODEPhysicsBase, +0x38 = the engine's control object, +0xA0 = the game's
// IControlObject (obj+24) - the chain +3A4550 and the joint-break callback walk. Trusted only after it led from a prop's own body back to
// that prop (OwnerWorks).
void* OwnerOfBody(const void* body)
{
    __try {
        const uintptr_t base = *reinterpret_cast<const uintptr_t*>(reinterpret_cast<uintptr_t>(body) + 0x18);
        if (!base) { return nullptr; }
        const uintptr_t x = *reinterpret_cast<const uintptr_t*>(base + 0x38);
        if (!x) { return nullptr; }
        const uintptr_t ico = *reinterpret_cast<const uintptr_t*>(x + 0xA0);
        return ico ? reinterpret_cast<void*>(ico - 24) : nullptr;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
void* ContactAt(const void* body, int i)
{
    __try { return g_api.contactAt(body, i); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
void* JointBody(const void* j, int i)
{
    __try { return g_api.jointBody(j, i); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

float Len(const float v[3]) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

// ---- the spikes ----
struct Spike { void* obj; int id; float pos[3]; bool asked; };   // asked: the frozen props beside it were tested
constexpr int kSpikes = 384;
Spike g_sp[kSpikes];
int g_nSp = 0;

// ---- the anchored props ----
struct Anchor { void* obj; int id; float W[12]; bool placed; char mesh[64]; int tries; int joint; unsigned puts; ULONGLONG at; Restarts again; };
constexpr int kAnchors = 192;
Anchor g_an[kAnchors];
int g_nAn = 0;
unsigned g_nearLines = 0, g_putLines = 0;

// a spike near a prop but outside its box, once per pair: whether the margin is right is a question for the log
void NearMiss(const char* mesh, const void* obj, const void* spike, const char* what, float out)
{
    static struct { const void* o; const void* s; } said[64];
    static int at = 0;
    for (const auto& q : said) { if (q.o == obj && q.s == spike) { return; } }
    if (g_nearLines >= 100) { return; }
    ++g_nearLines;
    said[at] = { obj, spike };
    at = (at + 1) % 64;
    LOG("[ANCHOR] %s %p: %s %p is %.2f m OUTSIDE its box (margin %.2f) - not fixed by it", mesh, obj, what, spike, out, kSpikeMarginM);
}

// props that ran in front of us (never anchored later)
struct Ran { void* obj; int id; };
Ran g_ran[256];
int g_ranAt = 0;
bool EverRan(const void* o, int id)
{
    for (const Ran& r : g_ran) { if (r.obj == o && r.id == id) { return true; } }
    return false;
}
void NoteRan(void* o, int id)
{
    if (EverRan(o, id)) { return; }
    g_ran[g_ranAt] = Ran{ o, id };
    g_ranAt = (g_ranAt + 1) % 256;
}

Anchor* FindAnchor(const void* o, int id)
{
    for (int i = 0; i < g_nAn; ++i) { if (g_an[i].obj == o && g_an[i].id == id) { return &g_an[i]; } }
    return nullptr;
}

// ---- what our own code wrote, and the rise of each running prop ----
struct Track {
    void* obj = nullptr;
    int id = -1;
    ULONGLONG wroteMs[kWroteN] = {};
    ULONGLONG upAt = 0;          // the upward speed our writes gave: this second's sum and the last one's
    float up = 0.0f, upPrev = 0.0f;
    ULONGLONG seenMs = 0;
    Lift lift;
};
constexpr int kTracks = 128;
Track g_tr[kTracks];
Track* TrackOf(const void* o, int id)
{
    Track* old = &g_tr[0];
    for (Track& t : g_tr) {
        if (t.obj == o) {
            if (id >= 0 && t.id >= 0 && t.id != id) { t = Track{}; t.obj = const_cast<void*>(o); }   // another object at the same address
            if (id >= 0) { t.id = id; }
            return &t;
        }
        if (t.seenMs < old->seenMs) { old = &t; }
    }
    *old = Track{};
    old->obj = const_cast<void*>(o);
    old->id = id;
    return old;
}
struct Blast { float p[3]; float r; ULONGLONG ms; };
Blast g_bl[8];
int g_blAt = 0;
ULONGLONG g_at = 0;
float g_playerY = 0.0f, g_playerVy = 0.0f;
ULONGLONG g_playerMs = 0;
int g_ownerOk = 0;   // 0 untried, 1 the body -> object chain led home, -1 it did not

bool OwnerWorks(void* obj, const void* body)
{
    if (g_ownerOk == 0) {
        g_ownerOk = OwnerOfBody(body) == obj ? 1 : -1;
        LOG("[LIFT] body -> object chain (body+0x18 -> +0x38 -> +0xA0 - 24) %s", g_ownerOk > 0 ? "CHECKED on a prop's own body: contacts are named"
            : "*** does not lead back to the prop: contacts stay unnamed ***");
    }
    return g_ownerOk > 0;
}

// Who the body touches, one entry per other body. actor = a person or the player among them.
struct Others { char text[640]; int n; bool actor, vehicle; };
void ReadContacts(uintptr_t player, void* obj, const void* body, int cnt, const float com[3], Others* o)
{
    *o = Others{};
    if (!g_api.contactAt || !g_api.jointBody || cnt <= 0) { return; }
    const bool named = OwnerWorks(obj, body);
    void* seen[6];
    int hits[6], nSeen = 0, level = 0;
    float at[6][3] = {}, lv[3] = {};
    for (int i = 0; i < cnt && i < 48; ++i) {
        void* j = ContactAt(body, i);
        if (!j) { break; }
        void* b = JointBody(j, 0);
        if (b == body) { b = JointBody(j, 1); }
        float p[3] = { com[0], com[1], com[2] };
        Vec(g_api.contactPos, j, p);
        if (!b) {   // no body on the other side: the level, or a prop whose physics does not run
            if (!level++) { for (int k = 0; k < 3; ++k) { lv[k] = p[k] - com[k]; } }
            continue;
        }
        int k = 0;
        while (k < nSeen && seen[k] != b) { ++k; }
        if (k < nSeen) { ++hits[k]; continue; }
        if (nSeen >= 6) { continue; }
        seen[nSeen] = b;
        hits[nSeen] = 1;
        for (int q = 0; q < 3; ++q) { at[nSeen][q] = p[q] - com[q]; }
        ++nSeen;
    }
    size_t w = 0;
    auto add = [&](const char* s) {
        const size_t L = std::strlen(s);
        if (w + L + 1 < sizeof(o->text)) { std::memcpy(o->text + w, s, L + 1); w += L; }
    };
    char b[240];
    if (level) {
        // the thing without a body: the frozen prop whose box the contact is in, else the level
        const float wp[3] = { com[0] + lv[0], com[1] + lv[1], com[2] + lv[2] };
        PropHit fz[3];
        const int nf = PropIndexNear(wp, 0.05f, propidx::kFrozen, fz, 3);
        const char* what = "the level";
        for (int i = 0; i < nf; ++i) { if (fz[i].obj != obj) { what = fz[i].mesh; break; } }
        std::snprintf(b, sizeof(b), "%s (no body) x%d at (%+.2f %+.2f %+.2f)", what, level, lv[0], lv[1], lv[2]);
        add(b);
    }
    for (int k = 0; k < nSeen; ++k) {
        void* own = named ? OwnerOfBody(seen[k]) : nullptr;
        int id = -1;
        float v[3] = {};
        Vec(g_api.lin, seen[k], v);
        char cls[48] = "?", mesh[64] = "";
        if (own && BodyGrabObjectId(own, &id) && BodyGrabObjectAlive(own, id)) {
            BodyClassName(own, cls, sizeof(cls));
            if (reinterpret_cast<uintptr_t>(own) == player || BodyGrabIsAi(own)) { o->actor = true; } else { MeshOf(own, mesh, sizeof(mesh)); }
            if (std::strstr(cls, "Vehicle") || std::strstr(cls, "Car")) { o->vehicle = true; }
        }
        std::snprintf(b, sizeof(b), "%s%s / %s %p x%d at (%+.2f %+.2f %+.2f), itself %+.2f m/s up, %.2f in all", w ? "; " : "", mesh[0] ? mesh : "(no mesh)",
                      cls, own, hits[k], at[k][0], at[k][1], at[k][2], v[1], Len(v));
        add(b);
    }
    o->n = nSeen + (level ? 1 : 0);
}

// The other side of contact i of this body: its shape's owner. A shape without a body (a spike, the level) has one too: the engine's own pair test goes
// shape -> +0x10 -> its physics (+8) -> the control object (+0x38) (+323A50), then as OwnerOfBody. The contact's two shapes stand side by side behind its
// position; where exactly is not assumed: it is where one of OUR shapes is found. 1 = *owner (null = nobody), 0 = not readable.
int ContactOther(const void* joint, const void* body, const void* otherBody, void** owner, bool* moves)
{
    *owner = nullptr;
    *moves = false;
    __try {
        const auto at = [](const void* q, uintptr_t off) { return *reinterpret_cast<const uintptr_t*>(reinterpret_cast<uintptr_t>(q) + off); };
        uintptr_t mine[64];
        int n = 0;
        for (uintptr_t g = at(body, 0x40); g && n < 64; g = at(reinterpret_cast<void*>(g), 0x20)) { mine[n++] = g; }
        const auto is = [&](uintptr_t g) { for (int i = 0; i < n; ++i) { if (mine[i] == g) { return true; } } return false; };
        uintptr_t other = 0;
        for (uintptr_t off = 0xC8; off <= 0x100 && !other; off += 8) {
            if (!is(at(joint, off))) { continue; }
            for (int side = 0; side < 2; ++side) {
                const uintptr_t g = at(joint, side ? off - 8 : off + 8);
                if (g < 0x10000 || (g & 7) || g >> 47 || is(g)) { continue; }
                const int cls = *reinterpret_cast<const int*>(g + 8);
                if (cls >= 0 && cls < 32 && at(reinterpret_cast<void*>(g), 0x18) == reinterpret_cast<uintptr_t>(otherBody)) { other = g; break; }
            }
        }
        if (!other) { return 0; }
        const void* g = reinterpret_cast<const void*>(other);
        *moves = at(g, 0x18) != 0;
        const uintptr_t info = at(g, 0x10), phys = info ? at(reinterpret_cast<void*>(info), 8) : 0, x = phys ? at(reinterpret_cast<void*>(phys), 0x38) : 0;
        const uintptr_t ico = x ? at(reinterpret_cast<void*>(x), 0xA0) : 0;
        *owner = ico ? reinterpret_cast<void*>(ico - 24) : nullptr;
        return 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { *owner = nullptr; return 0; }
}

bool Running(void* obj)
{
    unsigned p = 0;
    bool r = false;
    return BodyGrabPhysProbe(obj, &p, &r) == 1 && r;
}

// R1: an anchored prop all of whose rebar can be carried becomes a loose one that takes it along. Tried while it stands at its placed pose,
// once a second each (the game makes the Spikes objects some time after the prop).
void LoosenAnchors(ULONGLONG now)
{
    static int at = 0;
    static ULONGLONG last = 0;
    if (!PropSpikedLoose || !g_nAn || now - last < static_cast<ULONGLONG>(1000 / g_nAn)) { return; }
    last = now;
    at = (at + 1) % g_nAn;
    Anchor& a = g_an[at];
    float W[12];
    if (!a.placed || !BodyGrabObjectAlive(a.obj, a.id) || (!a.joint && Running(a.obj)) || !WorldX(a.obj, W)) { return; }
    for (int k = 0; k < 12; ++k) { if (std::fabs(W[k] - a.W[k]) > (a.joint ? 0.10f : 0.01f)) { return; } }
    SpikeRef sp[8];
    const int n = PropSpikesIn(a.obj, sp, 8);
    if (!RebarCarry(a.obj, a.id, a.mesh, sp, n)) { return; }
    if (a.joint) { JointEnd(a.joint); }
    PropIndexUnanchor(a.obj);
    g_an[at] = g_an[--g_nAn];
}

// Stand it still and end its physics. True = it no longer runs.
bool PutToRest(void* obj)
{
    if (void* body = BodyGrabBodyPtr(obj, 0)) {
        const float z[3] = {};
        SetVec(g_api.setLin, body, z);
        SetVec(g_api.setAng, body, z);
    }
    StopMain(obj);
    PropIndexTouch(obj);
    return !Running(obj);
}

void DropJoints()
{
    for (int i = 0; i < g_nAn; ++i) { if (g_an[i].joint) { JointEnd(g_an[i].joint); g_an[i].joint = 0; g_an[i].tries = 0; } }
}

void EnforceAnchors(ULONGLONG now)
{
    for (int i = 0; i < g_nAn;) {
        Anchor& a = g_an[i];
        if (!BodyGrabObjectAlive(a.obj, a.id)) {
            if (a.joint) { JointEnd(a.joint); }
            g_an[i] = g_an[--g_nAn];
            continue;
        }
        ++i;
        if (a.joint && !JointAlive(a.joint)) { JointEnd(a.joint); a.joint = 0; }   // it went with the body when the game stopped that physics
        if (!Running(a.obj)) { a.tries = 0; continue; }
        if (a.joint || now < a.at) { continue; }
        float W[12] = {}, d[3] = {}, turn = 0.0f;
        const bool x = a.placed && WorldX(a.obj, W);
        if (x) {
            for (int k = 0; k < 12; ++k) {
                if (k % 4 == 3) { d[k / 4] = W[k] - a.W[k]; } else { turn = std::fmax(turn, std::fabs(W[k] - a.W[k])); }
            }
        }
        const float off = Len(d);
        if (x && off < 0.10f && NeedsJoint(a.again, now)) {   // something presses on it: let its physics run, fixed to the world where it is
            if (void* body = BodyGrabBodyPtr(a.obj, 0)) {
                const float z[3] = {};
                SetVec(g_api.setLin, body, z);
                SetVec(g_api.setAng, body, z);
            }
            const float at[3] = { W[3], W[7], W[11] };
            a.joint = JointCreate(physjoint::Type::Fixed, a.obj, 0, nullptr, -1, at, physjoint::Purpose::Anchor, nullptr);
            LOG("[ANCHOR] %s %p: the game started its physics %d times within a second of each other -> %s (%.2f m from its placed pose)", a.mesh, a.obj, a.again.n,
                a.joint ? "held by a fixed joint to the world, no more stopping" : "*** no joint either: stopped again ***", off);
            if (a.joint) { continue; }
            a.again = Restarts{};
        }
        const bool rest = PutToRest(a.obj);
        ++a.tries;
        const bool back = rest && x && (off > 0.005f || turn > 0.01f) && SetX(a.obj, a.W);
        ++a.puts;
        if (g_putLines < 200) {
            ++g_putLines;
            LOG("[ANCHOR] %s %p: the GAME started its physics (moved %.2f m) -> %s%s (#%u)", a.mesh, a.obj, off, rest ? "stopped" : "the stop was queued or refused",
                back ? ", put back at its placed pose" : "", a.puts);
        }
        if (!rest && a.tries >= 10) {   // the stop does not take: an unbreakable fixed joint to the world
            const float at[3] = { W[3], W[7], W[11] };
            a.joint = JointCreate(physjoint::Type::Fixed, a.obj, 0, nullptr, -1, at, physjoint::Purpose::Anchor, nullptr);
            LOG("[ANCHOR] %s %p: StopPhysics did not take in %d tries -> %s", a.mesh, a.obj, a.tries,
                a.joint ? "held by a fixed joint to the world" : "*** and no joint either: it may move ***");
            if (!a.joint) { a.at = now + 5000; a.tries = 0; }
        }
    }
}

void LiftTick(uintptr_t player, ULONGLONG now)
{
    float P[12];
    if (!LidObjWorld(reinterpret_cast<void*>(player), P)) { return; }
    const float pp[3] = { P[3], P[7], P[11] };
    g_playerVy = g_playerMs && now > g_playerMs && now - g_playerMs < 300 ? (pp[1] - g_playerY) * 1000.0f / static_cast<float>(now - g_playerMs) : 0.0f;
    g_playerY = pp[1];
    g_playerMs = now;
    static PropHit hits[64];
    const int n = PropIndexNear(pp, 20.0f, propidx::kRunning, hits, 64);
    void* const held[2] = { BodyGrabHeldObject(0, nullptr), BodyGrabHeldObject(1, nullptr) };
    for (int i = 0; i < n; ++i) {
        void* o = hits[i].obj;
        if (!o || (hits[i].kind & propidx::kWeapon) || hits[i].anchored || std::strncmp(hits[i].cls, "AIRelict", 8) == 0) { continue; }
        NoteRan(o, hits[i].id);
        void* body = BodyGrabBodyPtr(o, 0);
        float c[3], v[3], w[3];
        if (!body || !Vec(g_api.pos, body, c) || !Vec(g_api.lin, body, v) || !Vec(g_api.ang, body, w)) { continue; }
        Track* t = TrackOf(o, hits[i].id);
        t->seenMs = now;
        const int cnt = Int(g_api.contacts, body, 0);
        const float r = 0.5f * std::fmin(hits[i].lmx[0] - hits[i].lmn[0], std::fmin(hits[i].lmx[1] - hits[i].lmn[1], hits[i].lmx[2] - hits[i].lmn[2]));
        Sample s;
        s.ms = now;
        s.y = c[1];
        s.vy = v[1];
        s.energy = Energy(v, w, r);
        s.contact = cnt > 0;
        const bool carried = g_playerVy > 0.1f && s.vy > 0.0f && std::fabs(s.vy - g_playerVy) < 0.3f;   // a lift takes both up
        bool touched = o == held[0] || o == held[1] || StabStickHolds(o) || carried;
        for (int b = 0; b < kWroteN && !touched; ++b) { touched = ((1u << b) & kTouches) && t->wroteMs[b] && now - t->wroteMs[b] < kTouchMs; }
        for (const Blast& b : g_bl) {
            if (!b.ms || now - b.ms >= kTouchMs) { continue; }
            const float e[3] = { b.p[0] - c[0], b.p[1] - c[1], b.p[2] - c[2] };
            if (Len(e) < b.r) { touched = true; }
        }
        s.touched = touched;
        const Lift before = t->lift;
        const Act a = Step(t->lift, s);
        if (a == Act::None) { continue; }
        // about to act: is a person against it? (asked only now - its contacts, then the people at its box)
        Others ot;
        ReadContacts(player, o, body, cnt, c, &ot);
        void* ais[4];
        const float wx = hits[i].wmx[0] - hits[i].wmn[0], wz = hits[i].wmx[2] - hits[i].wmn[2];
        if (ot.actor || ot.vehicle || BodyGrabAisNear(c, 0.6f + 0.5f * std::sqrt(wx * wx + wz * wz), ais, 4) > 0) {
            s.touched = true;
            t->lift = before;
            Step(t->lift, s);
            continue;
        }
        char ours[256] = "";
        size_t L = 0;
        for (int b = 0; b < kWroteN; ++b) {
            if (!t->wroteMs[b] || now - t->wroteMs[b] >= 1000) { continue; }
            const int k = std::snprintf(ours + L, sizeof(ours) - L, "%s%s %llu ms ago", L ? ", " : "", WroteName(b), static_cast<unsigned long long>(now - t->wroteMs[b]));
            if (k <= 0 || L + static_cast<size_t>(k) >= sizeof(ours)) { break; }
            L += static_cast<size_t>(k);
        }
        float f[3] = {};
        Vec(g_api.force, body, f);
        const float engineKg = BodyMassOf(body);
        const int grav = Int(g_api.gravity, body, -1);
        const char* did;
        if (a == Act::Rest) {
            did = PutToRest(o) ? "3rd time: PUT TO REST until touched" : "3rd time: the stop was queued or refused";   // body is dead from here
        } else {
            const float flat[3] = { v[0], std::fmin(v[1], 0.0f), v[2] };
            did = SetVec(g_api.setLin, body, flat) ? "held down" : "*** the write faulted ***";
        }
        LOG("[LIFT] %s %p rose %.2f m in %.1f s at %.2f m/s (spin %.1f rad/s), %d contacts, with: %s | our writes in the last second: %s (they gave "
            "%+.2f m/s up) | engine mass %.1f kg (the index says %.1f), gravity mode %d, force on it (%.0f %.0f %.0f) N -> %s", hits[i].mesh, o,
            t->lift.rose, t->lift.secs, v[1], Len(w), cnt, ot.n ? ot.text : "nothing readable", L ? ours : "NONE",
            now - t->upAt < 2000 ? t->up + t->upPrev : 0.0f, engineKg, hits[i].mass, grav, f[0], f[1], f[2], did);
    }
}

}  // namespace

void PropGuardNoteObject(void* obj, int id)
{
    char cls[64];
    if (!obj || !BodyClassName(obj, cls, sizeof(cls)) || std::strcmp(cls, "Spikes") != 0) { return; }
    for (int i = 0; i < g_nSp; ++i) { if (g_sp[i].obj == obj && g_sp[i].id == id) { return; } }
    float W[12];
    if (!LidObjWorld(obj, W)) { return; }
    if (g_nSp >= kSpikes) {
        int k = 0;
        for (int i = 0; i < g_nSp; ++i) { if (BodyGrabObjectAlive(g_sp[i].obj, g_sp[i].id)) { g_sp[k++] = g_sp[i]; } }
        g_nSp = k;
        if (g_nSp >= kSpikes) { return; }
    }
    g_sp[g_nSp++] = Spike{ obj, id, { W[3], W[7], W[11] }, false };
}

bool PropAnchored(void* obj)
{
    if (!PropAnchorSpiked || !obj || !Ready()) { return false; }
    if (RebarCarried(obj)) { return false; }   // R1: its spikes go with it
    int id = -1;
    if (g_nAn && BodyGrabObjectId(obj, &id) && FindAnchor(obj, id)) { return true; }
    PropHit h;
    if (!PropIndexGet(obj, &h) || !MayAnchor(!Running(obj), EverRan(obj, h.id), (h.kind & propidx::kWeapon) != 0)) { return false; }
    float I[12];
    bool read = false;
    auto inside = [&](const float p[3], float* out) {   // 1 in its oriented box, 0 near it, -1 not near / unreadable
        for (int k = 0; k < 3; ++k) { if (!(p[k] > h.wmn[k] - 0.5f && p[k] < h.wmx[k] + 0.5f)) { return -1; } }
        if (!read && !(read = InvX(obj, I))) { return -1; }
        return InBox(I, h.lmn, h.lmx, p, kSpikeMarginM, out) ? 1 : 0;
    };
    const void* by = nullptr;         // the Spikes object inside it ...
    const SpikeSpot* spot = nullptr;  // ... or the level's own rebar there, still a static mesh
    for (int i = 0; i < g_nSp && !by; ++i) {
        const Spike& s = g_sp[i];
        float out = 0.0f;
        const int in = s.obj == obj ? -1 : inside(s.pos, &out);
        if (in == 1 && BodyGrabObjectAlive(s.obj, s.id)) { by = s.obj; }
        if (in == 0) { NearMiss(h.mesh, obj, s.obj, "Spikes", out); }
    }
    for (const SpikeSpot& s : kSpikeSpots) {
        if (by || spot) { break; }
        const float p[3] = { s.x, s.y, s.z };
        float out = 0.0f;
        if (inside(p, &out) == 1) { spot = &s; }
    }
    if (!by && !spot) { return false; }
    if (g_nAn >= kAnchors) {
        static bool full = false;
        if (!full) { full = true; LOG("[ANCHOR] *** the table is full (%d) - %s %p is not fixed ***", kAnchors, h.mesh, obj); }
        return false;
    }
    Anchor& a = g_an[g_nAn++];
    a = Anchor{};
    a.obj = obj;
    a.id = h.id;
    a.placed = WorldX(obj, a.W);
    std::snprintf(a.mesh, sizeof(a.mesh), "%s", h.mesh);
    PropIndexMarkAnchored(obj);
    if (by) { LOG("[ANCHOR] %s %p: Spikes %p inside its box -> fixed", h.mesh, obj, by); }
    else { LOG("[ANCHOR] %s %p: the level's '%s' (%.1f %.1f %.1f, static, no Spikes object yet) inside its box -> fixed", h.mesh, obj, spot->mesh, spot->x, spot->y, spot->z); }
    return true;
}

int PropTouches(void* obj, int body, Touched* out, int cap)
{
    void* b = obj && Ready() && g_api.contacts && g_api.contactAt ? BodyGrabBodyPtr(obj, body) : nullptr;
    if (!b || !OwnerWorks(obj, b)) { return 0; }
    const int cnt = Int(g_api.contacts, b, 0);
    int n = 0;
    for (int i = 0; i < cnt && i < 48; ++i) {
        const void* j = ContactAt(b, i);
        if (!j) { break; }
        void* own = nullptr;
        bool moves = false;
        const void* o = JointBody(j, 0);
        if (o == b) { o = JointBody(j, 1); }
        if (!ContactOther(j, b, o, &own, &moves)) { continue; }
        int id = -1;
        if (own && (!BodyGrabObjectId(own, &id) || !BodyGrabObjectAlive(own, id))) { own = nullptr; id = -1; }
        int k = 0;
        while (k < n && out[k].obj != own) { ++k; }
        if (k < n) { ++out[k].contacts; continue; }
        if (n >= cap) { continue; }
        out[n] = Touched{ own, id, own && FindAnchor(own, id) != nullptr, moves, 1, {} };
        if (own) { MeshOf(own, out[n].mesh, sizeof(out[n].mesh)); }
        ++n;
    }
    return n;
}

int PropSpikesIn(void* obj, SpikeRef* out, int max)
{
    PropHit h;
    float I[12];
    if (!obj || !out || max <= 0 || !Ready() || !PropIndexGet(obj, &h)) { return 0; }
    bool read = false;
    auto inside = [&](const float p[3]) {
        for (int k = 0; k < 3; ++k) { if (!(p[k] > h.wmn[k] - 0.5f && p[k] < h.wmx[k] + 0.5f)) { return false; } }
        if (!read && !(read = InvX(obj, I))) { return false; }
        return InBox(I, h.lmn, h.lmx, p, kSpikeMarginM);
    };
    int n = 0;
    for (int i = 0; i < g_nSp && n < max; ++i) {
        const Spike& s = g_sp[i];
        float W[12];
        if (s.obj == obj || !inside(s.pos) || !BodyGrabObjectAlive(s.obj, s.id) || !WorldX(s.obj, W)) { continue; }
        const float p[3] = { W[3], W[7], W[11] };   // where it is now (pos = where it was met)
        if (inside(p)) { out[n++] = SpikeRef{ s.obj, s.id, "Spikes", { p[0], p[1], p[2] } }; }
    }
    for (const SpikeSpot& s : kSpikeSpots) {
        const float p[3] = { s.x, s.y, s.z };
        if (n >= max) { break; }
        if (!inside(p)) { continue; }
        bool swapped = false;   // a live Spikes was met at that spot: the same rebar
        for (int i = 0; i < g_nSp && !swapped; ++i) {
            const float d[3] = { g_sp[i].pos[0] - p[0], g_sp[i].pos[1] - p[1], g_sp[i].pos[2] - p[2] };
            swapped = Len(d) < kSameSpotM && BodyGrabObjectAlive(g_sp[i].obj, g_sp[i].id);
        }
        if (!swapped) { out[n++] = SpikeRef{ nullptr, -1, s.mesh, { p[0], p[1], p[2] } }; }
    }
    return n;
}

int PropSpikesNear(const float c[3], float r, SpikeRef* out, int max)
{
    int n = 0;
    for (int i = 0; i < g_nSp && n < max; ++i) {
        const Spike& s = g_sp[i];
        float W[12];
        const float was[3] = { s.pos[0] - c[0], s.pos[1] - c[1], s.pos[2] - c[2] };
        if (Len(was) > r && !RebarCarrierOf(s.obj, nullptr)) { continue; }   // only a carried one can have left its place
        if (!BodyGrabObjectAlive(s.obj, s.id) || !LidObjWorld(s.obj, W)) { continue; }
        const float d[3] = { W[3] - c[0], W[7] - c[1], W[11] - c[2] };
        if (Len(d) <= r) { out[n++] = SpikeRef{ s.obj, s.id, "Spikes", { W[3], W[7], W[11] } }; }
    }
    return n;
}
bool PropMeshName(void* obj, char* out, int n)
{
    if (n > 0) { out[0] = 0; }
    if (!obj || n <= 1 || !Ready()) { return false; }
    MeshOf(obj, out, static_cast<size_t>(n));
    return out[0] != 0;
}

bool PropGuardReturn(void* obj, int id, const char* mesh, const float placed[12])
{
    if (!PropAnchorSpiked || !Ready() || g_nAn >= kAnchors || !BodyGrabObjectAlive(obj, id)) { return false; }
    if ((Running(obj) && !PutToRest(obj)) || !SetX(obj, placed)) { return false; }
    Anchor& a = g_an[g_nAn++];
    a = Anchor{};
    a.obj = obj;
    a.id = id;
    a.placed = true;
    std::memcpy(a.W, placed, sizeof(a.W));
    std::snprintf(a.mesh, sizeof(a.mesh), "%s", mesh);
    PropIndexMarkAnchored(obj);
    PropIndexTouch(obj);
    return true;
}

bool PropSpikeShared(const SpikeRef& s, const void* obj)
{
    PropHit near_[16];
    const int n = PropIndexNear(s.pos, 0.3f, propidx::kFrozen | propidx::kRunning, near_, 16);
    for (int i = 0; i < n; ++i) {
        float I[12];
        if (near_[i].obj == obj || (near_[i].kind & propidx::kWeapon) || !InvX(near_[i].obj, I)) { continue; }
        if (InBox(I, near_[i].lmn, near_[i].lmx, s.pos, kSpikeMarginM)) { return true; }
    }
    return false;
}

void PropGuardWrote(const void* obj, unsigned what, float upMps)
{
    if ((!PropLiftGuard && !PileGuard) || !obj) { return; }   // test 6 H2: the pile guard asks who touched a prop, so the record is kept for it too
    const ULONGLONG now = GetTickCount64();
    Track* t = TrackOf(obj, -1);
    t->seenMs = now;
    for (int b = 0; b < kWroteN; ++b) { if (what & (1u << b)) { t->wroteMs[b] = now; } }
    if (now - t->upAt >= 1000) { t->upPrev = now - t->upAt < 2000 ? t->up : 0.0f; t->up = 0.0f; t->upAt = now; }
    t->up += upMps;
}

unsigned PropGuardTouchedWithin(const void* obj, unsigned ms, char* names, int n)
{
    if (names && n > 0) { names[0] = 0; }
    if (!obj) { return 0; }
    const ULONGLONG now = GetTickCount64();
    unsigned bits = 0;
    for (const Track& t : g_tr) {
        if (t.obj != obj) { continue; }
        size_t L = 0;
        for (int b = 0; b < kWroteN; ++b) {
            if (!((1u << b) & kTouches) || !t.wroteMs[b] || now - t.wroteMs[b] >= ms) { continue; }
            bits |= 1u << b;
            if (!names || n <= 0) { continue; }
            const int k = std::snprintf(names + L, static_cast<size_t>(n) - L, "%s%s %llu ms before", L ? ", " : "", WroteName(b), static_cast<unsigned long long>(now - t.wroteMs[b]));
            if (k <= 0 || L + static_cast<size_t>(k) >= static_cast<size_t>(n)) { break; }
            L += static_cast<size_t>(k);
        }
        break;
    }
    return bits;
}

bool PropGuardBlastNear(const float p[3], unsigned ms)
{
    const ULONGLONG now = GetTickCount64();
    for (const Blast& b : g_bl) {
        if (!b.ms || now - b.ms >= ms) { continue; }
        const float e[3] = { b.p[0] - p[0], b.p[1] - p[1], b.p[2] - p[2] };
        if (Len(e) < b.r) { return true; }
    }
    return false;
}

bool PropGuardPose(void* obj, float W[12]) { return obj && Ready() && WorldX(obj, W); }

bool PropGuardPutBack(void* obj, int id, const float placed[12])
{
    if (!Ready() || !BodyGrabObjectAlive(obj, id)) { return false; }
    if (Running(obj) && !PutToRest(obj)) { return false; }
    if (!SetX(obj, placed)) { return false; }
    PropIndexTouch(obj);
    return true;
}

bool PropGuardSetBodyVel(void* obj, const float v[3])
{
    void* body = obj && Ready() ? BodyGrabBodyPtr(obj, 0) : nullptr;
    return body && g_api.setLin && SetVec(g_api.setLin, body, v);
}

void PropGuardBlast(const float p[3], float r)
{
    g_bl[g_blAt] = Blast{ { p[0], p[1], p[2] }, r, GetTickCount64() };
    g_blAt = (g_blAt + 1) % 8;
}

void PropGuardTick(uintptr_t player)
{
    COSTP("prop guard");
    RebarCarryTick(player);          // R1: every update - a prop whose physics just started must not meet its own rebar
    RebarProbeTick(player);
    const ULONGLONG now = GetTickCount64();
    if (!player || now - g_at < 50) { return; }
    g_at = now;
    if (!PropAnchorSpiked) { DropJoints(); }
    if ((!PropAnchorSpiked && !PropLiftGuard) || !Ready()) { return; }
    if (PropAnchorSpiked) {
        static PropHit hits[16];
        for (int i = 0, asked = 0; i < g_nSp && asked < 8; ++i) {   // a spike met after the prop around it: ask the frozen props beside it
            if (g_sp[i].asked) { continue; }
            g_sp[i].asked = true;
            ++asked;
            const int n = PropIndexNear(g_sp[i].pos, 0.5f, propidx::kFrozen, hits, 16);
            for (int k = 0; k < n; ++k) { PropAnchored(hits[k].obj); }
        }
        LoosenAnchors(now);
        EnforceAnchors(now);
    }
    if (PropLiftGuard) { LiftTick(player, now); }
}

}  // namespace dlvr
