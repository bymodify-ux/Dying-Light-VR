// physrebar.cpp - the rebar in a barrel (physrebar.h). R0: what it is and how it is tied to the barrel. Read 2026-12-15, engine and gamedll
// of 2026-11-29 (RVAs), PROVEN FROM THE CODE unless marked "live":
//   - class Spikes = a plain ModelObject: its own code is the constructor, the contact handler and the clean-up. It overrides no transform
//     or attach function, so it can hang off another object like any model.
//   - ITS KILL TEST has no volume of its own: IControlObject's OnPhysicsCollision (slot 12 = gamedll +B0A360) gets the contacts of the physics
//     step, and asks for the spike's GetWorldPosition / GetLeftVector at that moment. Nothing is cached from where it was placed.
//   - MOVING A PARENT MOVES ITS CHILDREN: the physics' publisher (CODEPhysicsSingle slot 3, +3CB1E0) writes the object's matrix and calls
//     "transform changed" (+135A30) with the propagate bit; that calls itself on every child, queues the child in the level's list of moved
//     objects, and tells the child's physics (slot 23, +3CAE80), which re-reads the object before the next step (+39EC30 -> +3CAEA0).
//   - COLLISION: the pair test (+323A00) asks BOTH sides' physics "may I touch this object?" (slot 19, +3A0240), which looks in a per-physics
//     set of object ids. IPhysics slot 61 (+1E8) adds to it, 62 (+1F0) empties it, 63 (+1F8) removes. The game fills it itself: a thrown
//     object ignores the parent it leaves (gamedll +EEB6F0). One side is enough; the set dies with the IPhysics.
//   - STARTING an object's physics takes it off its parent (+3A9BE0). A rebar whose own physics starts would come loose.
//   - THE SWAP: a Spikes made from a static mesh is known to DynamicObjectsManager. When it is destroyed, the manager (gamedll +4308C0) shows
//     the static mesh again WHERE THE LEVEL PLACED IT (OnDynamicSwitchToStatic). It destroys one only while its contact lists are empty
//     (+B0B940); what makes it ask is NOT found, but it happens: test 41's
//     log has two different Spikes at one spot, 10:46 and 10:52.
//   - NOT PROVEN: whether the shapes of a Spikes (they have no body) follow it when a parent carries it - live.
//
// R1: the rebar hangs off the prop by the game's own AttachChild, keeping its place, and the prop's physics is told to ignore it each time
// that physics starts. Nothing is written into a Spikes object's fields: the engine's exports and the prop's IPhysics are all that is used.
// A rebar the engine takes off again is put back (kRehangs times), then given up by name. A prop's inertia grows with its mass (SetMass
// scales it); the engine has no export for the moments themselves, so the rebar's reach is not in it.
#include "physrebar.h"

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <type_traits>

#include "physbody.h"   // PhysObjectsNear
#include "bodygrab.h"          // PhysProbe / ObjectAlive / ObjectsNear
#include "lidhand.h"           // LidObjWorld
#include "physrebar_logic.h"
#include "propguard.h"         // PropSpikesIn
#include "propindex.h"
#include "propindex_logic.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {

using BindFn = void*(__fastcall*)(void*);
using InvMtxFn = void(__fastcall*)(void*, float*);
using ParentFn = void*(__fastcall*)(const void*);
using AttachFn = void(__fastcall*)(void* parent, void* child, bool keepWorld);
using DetachFn = void(__fastcall*)(void* child, bool keepWorld);
using SetMtxFn = void(__fastcall*)(void*, const float*);

struct Api {
    BindFn bind = nullptr;
    InvMtxFn invX = nullptr;
    ParentFn parent = nullptr;
    AttachFn attach = nullptr;
    DetachFn detach = nullptr;
    SetMtxFn setX = nullptr;
    uintptr_t lo = 0, hi = 0;   // the engine's image
};
Api g_api;
int g_ready = 0;

bool Ready()
{
    if (g_ready) { return g_ready > 0; }
    const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    auto get = [&](auto& fn, const char* n) { fn = en ? reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(en, n)) : nullptr; };
    get(g_api.bind, "?PhysicsBind@IControlObject@@QEAAPEAVIPhysicsBind@@XZ");
    get(g_api.invX, "?GetInvWorldXform@IControlObject@@QEBAXAEAVmtx34@@@Z");
    get(g_api.parent, "?GetParent@IControlObject@@QEBAPEAV1@XZ");
    get(g_api.attach, "?AttachChild@IControlObject@@QEAAXPEAV1@_N@Z");
    get(g_api.detach, "?DetachFromParent@IControlObject@@QEAAX_N@Z");
    get(g_api.setX, "?SetWorldXform@IControlObject@@QEAAXAEBVmtx34@@@Z");
    if (en) {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(en);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const char*>(en) + dos->e_lfanew);
        g_api.lo = reinterpret_cast<uintptr_t>(en);
        g_api.hi = g_api.lo + nt->OptionalHeader.SizeOfImage;
    }
    g_ready = g_api.bind && g_api.invX && g_api.parent ? 1 : -1;
    LOG("[REBAR] probe %s", g_ready > 0 ? "READY (reads only)" : "*** OFF: an engine export is missing ***");
    return g_ready > 0;
}

// ---- SEH-guarded reads (no C++ objects in these frames) ----
void* ParentOf(void* obj)   // the parent as a game object (IControlObject - 24), nullptr = none / unreadable
{
    __try {
        void* p = g_api.parent(static_cast<char*>(obj) + 24);
        return p ? static_cast<char*>(p) - 24 : nullptr;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
bool Inv(void* obj, float I[12])
{
    __try {
        g_api.invX(static_cast<char*>(obj) + 24, I);
        for (int k = 0; k < 12; ++k) { if (!std::isfinite(I[k])) { return false; } }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// the object's running IPhysics, the way the game reaches it (PhysicsBind -> vfunc +0xA0), or nullptr
void* PhysOf(void* obj)
{
    __try {
        void* b = g_api.bind(static_cast<char*>(obj) + 24);
        if (!b) { return nullptr; }
        void* p = reinterpret_cast<BindFn>(*reinterpret_cast<const uintptr_t*>(*reinterpret_cast<const uintptr_t*>(b) + 0xA0))(b);
        if (!p) { return nullptr; }
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(p);
        return vt >= g_api.lo && vt < g_api.hi ? p : nullptr;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
// IPhysics slots 31 / 32: the counts of its bodies and shapes
bool Counts(void* phys, int* bodies, int* shapes)
{
    __try {
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(phys);
        *bodies = reinterpret_cast<int(__fastcall*)(void*)>(*reinterpret_cast<const uintptr_t*>(vt + 0xF8))(phys);
        *shapes = reinterpret_cast<int(__fastcall*)(void*)>(*reinterpret_cast<const uintptr_t*>(vt + 0x100))(phys);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// ---- R1's writes: the engine's own calls, SEH-guarded ----
bool Hang(void* prop, void* bar)
{
    __try { g_api.attach(static_cast<char*>(prop) + 24, static_cast<char*>(bar) + 24, true); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Unhang(void* bar)
{
    __try { g_api.detach(static_cast<char*>(bar) + 24, true); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Place(void* obj, const float W[12])
{
    __try { g_api.setX(static_cast<char*>(obj) + 24, W); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// IPhysics slot 61 (+1E8): this physics never touches `other` again. Called only when the function there starts with the code that was read
// (engine +3AEC10: sub rsp,38h / test rdx,rdx). 1 done, 0 not that function, -1 a fault.
int Ignore(void* phys, void* other)
{
    static const unsigned char kPro[] = { 0x48, 0x83, 0xEC, 0x38, 0x48, 0x85, 0xD2, 0x74 };
    __try {
        const uintptr_t fn = *reinterpret_cast<const uintptr_t*>(*reinterpret_cast<const uintptr_t*>(phys) + 0x1E8);
        if (fn < g_api.lo || fn + sizeof(kPro) >= g_api.hi || std::memcmp(reinterpret_cast<const void*>(fn), kPro, sizeof(kPro)) != 0) { return 0; }
        reinterpret_cast<void(__fastcall*)(void*, void*)>(fn)(phys, static_cast<char*>(other) + 24);
        return 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// slot 63 (+1F8, engine +3AEBE0: sub rsp,28h / test rdx,rdx): takes `other` off that list again.
int TouchAgain(void* phys, void* other)
{
    static const unsigned char kPro[] = { 0x48, 0x83, 0xEC, 0x28, 0x48, 0x85, 0xD2, 0x74 };
    __try {
        const uintptr_t fn = *reinterpret_cast<const uintptr_t*>(*reinterpret_cast<const uintptr_t*>(phys) + 0x1F8);
        if (fn < g_api.lo || fn + sizeof(kPro) >= g_api.hi || std::memcmp(reinterpret_cast<const void*>(fn), kPro, sizeof(kPro)) != 0) { return 0; }
        reinterpret_cast<void(__fastcall*)(void*, void*)>(fn)(phys, static_cast<char*>(other) + 24);
        return 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// ---- the props that carry their rebar ----
struct Bar { void* obj; int id; float rel[12]; int rehung; bool lost; bool taken; };   // taken: R4, the player pulled it out
struct Rig {
    void* obj; int id; char mesh[64]; Bar b[rebar::kMaxRebar]; int n;
    void* phys; int starts; float placed[12]; bool movedSaid, refused; ULONGLONG at;
};
constexpr int kRigs = 192, kRehangs = 3;
Rig g_rig[kRigs];
int g_nRig = 0;
unsigned g_rigLines = 0;

Rig* FindRig(const void* obj)
{
    for (int i = 0; i < g_nRig; ++i) { if (g_rig[i].obj == obj) { return &g_rig[i]; } }
    return nullptr;
}
bool SayRig() { return g_rigLines < 400 && ++g_rigLines; }

void PhysText(void* obj, char* out, size_t n)
{
    unsigned pend = 0;
    bool run = false;
    const int r = BodyGrabPhysProbe(obj, &pend, &run);
    if (r <= 0) { std::snprintf(out, n, "%s", r < 0 ? "physics unreadable" : "NO physics config"); return; }
    void* p = run ? PhysOf(obj) : nullptr;
    int b = -1, s = -1;
    if (p) { Counts(p, &b, &s); }
    if (run) { std::snprintf(out, n, "physics config (start type %u) RUNNING: %d bodies, %d shapes", pend, b, s); }
    else { std::snprintf(out, n, "physics config (start type %u%s), not running", pend, pend ? "" : " = it never starts"); }
}

// what was said about a prop: once per prop and state (how many of its rebars are objects, whether it runs)
struct Said { void* obj; int id; int objects, statics; bool run; ULONGLONG ms; };
Said g_said[128];
int g_saidAt = 0;
unsigned g_lines = 0;
constexpr unsigned kMaxLines = 300;
ULONGLONG g_at = 0;

}  // namespace

void RebarProbeTick(uintptr_t player)
{
    const ULONGLONG now = GetTickCount64();
    if (!PhysRebarProbe || !player || now - g_at < 1000 || g_lines >= kMaxLines || !Ready()) { return; }
    g_at = now;
    float P[12];
    if (!LidObjWorld(reinterpret_cast<void*>(player), P)) { return; }
    const float pp[3] = { P[3], P[7], P[11] };
    static PropHit hits[96];
    const int n = PropIndexNear(pp, 15.0f, propidx::kFrozen | propidx::kRunning, hits, 96);
    for (int i = 0; i < n && g_lines < kMaxLines; ++i) {
        const PropHit& h = hits[i];
        SpikeRef sp[8];
        const int ns = (h.kind & propidx::kWeapon) ? 0 : PropSpikesIn(h.obj, sp, 8);
        Said* was = nullptr;
        for (Said& s : g_said) { if (s.obj == h.obj && s.id == h.id) { was = &s; break; } }
        if (!ns && !was) { continue; }
        int objects = 0;
        for (int k = 0; k < ns; ++k) { objects += sp[k].obj != nullptr; }
        const bool run = (h.kind & propidx::kRunning) != 0;
        if (was && was->objects == objects && was->statics == ns - objects && was->run == run) { was->ms = now; continue; }
        char ph[128];
        PhysText(h.obj, ph, sizeof(ph));
        float I[12] = {}, W[12] = {};
        const bool x = Inv(h.obj, I) && LidObjWorld(h.obj, W);
        ++g_lines;
        LOG("[REBAR] %s %p (%s) at (%.2f %.2f %.2f), %.1f kg, %s%s, parent %p: %d rebar in its box, %d of them Spikes objects, %d still static meshes%s",
            h.mesh, h.obj, h.cls, W[3], W[7], W[11], h.mass, ph, h.anchored ? ", ANCHORED" : "", ParentOf(h.obj), ns, objects, ns - objects,
            !was ? "" : was->objects != objects || was->statics != ns - objects ? " | CHANGED: the game swapped or removed some" : " | its physics changed state");
        for (int k = 0; k < ns && g_lines < kMaxLines; ++k) {
            ++g_lines;
            if (!sp[k].obj) {
                const float* p = sp[k].pos;
                LOG("[REBAR]   %d: '%s' STATIC mesh at (%.2f %.2f %.2f), in the prop's frame (%+.3f %+.3f %+.3f) - cannot be carried until the game "
                    "makes it a Spikes object", k + 1, sp[k].mesh, p[0], p[1], p[2], I[0] * p[0] + I[1] * p[1] + I[2] * p[2] + I[3],
                    I[4] * p[0] + I[5] * p[1] + I[6] * p[2] + I[7], I[8] * p[0] + I[9] * p[1] + I[10] * p[2] + I[11]);
                continue;
            }
            float S[12], R[12] = {};
            if (!x || !LidObjWorld(sp[k].obj, S)) { LOG("[REBAR]   %d: Spikes %p - its transform does not read", k + 1, sp[k].obj); continue; }
            rebar::Mul(I, S, R);
            PhysText(sp[k].obj, ph, sizeof(ph));
            LOG("[REBAR]   %d: Spikes %p at (%.2f %.2f %.2f), in the prop's frame (%+.3f %+.3f %+.3f) with axes (%.2f %.2f %.2f / %.2f %.2f %.2f / "
                "%.2f %.2f %.2f), %s, parent %p", k + 1, sp[k].obj, S[3], S[7], S[11], R[3], R[7], R[11], R[0], R[4], R[8], R[1], R[5], R[9],
                R[2], R[6], R[10], ph, ParentOf(sp[k].obj));
        }
        if (!was) { was = &g_said[g_saidAt]; g_saidAt = (g_saidAt + 1) % 128; }
        *was = Said{ h.obj, h.id, objects, ns - objects, run, now };
    }
}

bool RebarCarried(void* obj)
{
    const Rig* r = obj ? FindRig(obj) : nullptr;
    return r && !r->refused && BodyGrabObjectAlive(r->obj, r->id);
}

float RebarCarriedKg(void* obj, int id)
{
    const Rig* r = obj ? FindRig(obj) : nullptr;
    if (!r || r->id != id) { return 0.0f; }
    int n = 0;
    for (int i = 0; i < r->n; ++i) { n += !r->b[i].lost && !r->b[i].taken; }
    return rebar::kRebarKg * static_cast<float>(n);
}

bool RebarCarry(void* obj, int id, const char* mesh, const SpikeRef* sp, int n)
{
    if (!PropSpikedLoose || !Ready() || !g_api.attach || !g_api.detach || !g_api.setX || g_nRig >= kRigs) { return false; }
    if (const Rig* old = FindRig(obj)) { if (old->id == id) { return false; } }   // refused before
    rebar::Bar bars[8];
    for (int i = 0; i < n && i < 8; ++i) {
        rebar::Bar& b = bars[i];
        b.object = sp[i].obj != nullptr;
        if (!b.object) { continue; }
        b.alive = BodyGrabObjectAlive(sp[i].obj, sp[i].id);
        if (!b.alive) { continue; }
        b.parent = ParentOf(sp[i].obj) != nullptr;
        bool run = false;
        BodyGrabPhysProbe(sp[i].obj, nullptr, &run);
        b.runs = run;
        b.shared = PropSpikeShared(sp[i], obj);
    }
    float I[12], W[12];
    const rebar::Why why = rebar::MayCarry(bars, n);
    if (why != rebar::Why::Ok || ParentOf(obj) || !Inv(obj, I) || !LidObjWorld(obj, W)) {
        static struct { const void* o; int w; } said[64];
        static int at = 0;
        for (const auto& s : said) { if (s.o == obj && s.w == static_cast<int>(why)) { return false; } }
        said[at] = { obj, static_cast<int>(why) };
        at = (at + 1) % 64;
        if (SayRig()) {
            LOG("[REBAR] %s %p stays ANCHORED: %s (%d rebar)", mesh, obj, why == rebar::Why::Ok ? "it hangs off something itself, or its transform does not read" : rebar::WhyName(why), n);
        }
        return false;
    }
    Rig r{};
    r.obj = obj;
    r.id = id;
    std::snprintf(r.mesh, sizeof(r.mesh), "%s", mesh);
    std::memcpy(r.placed, W, sizeof(W));
    bool ok = true;
    for (int i = 0; i < n && ok; ++i) {
        Bar& b = r.b[r.n];
        b = Bar{ sp[i].obj, sp[i].id, {}, 0, false, false };
        float S[12], A[12];
        ok = LidObjWorld(b.obj, S);
        if (!ok) { break; }
        rebar::Mul(I, S, b.rel);
        ok = Hang(obj, b.obj);
        ++r.n;
        // the engine's word for it: it hangs off the prop and did not move
        ok = ok && ParentOf(b.obj) == obj && LidObjWorld(b.obj, A) && rebar::Apart(S, A).m < 0.005f;
    }
    if (!ok) {   // all or none: whatever hangs is let go where it is
        for (int i = 0; i < r.n; ++i) { if (ParentOf(r.b[i].obj) == obj) { Unhang(r.b[i].obj); } }
        r.refused = true;
        r.n = 0;
    }
    if (Rig* dead = FindRig(obj)) { *dead = r; } else { g_rig[g_nRig++] = r; }
    if (SayRig()) {
        LOG("[REBAR] %s %p %s", mesh, obj, ok ? "CARRIES its rebar now (no longer anchored):" : "stays ANCHORED: the engine did not hang a rebar on it");
        for (int i = 0; i < r.n; ++i) {
            LOG("[REBAR]   Spikes %p at (%+.3f %+.3f %+.3f) in its frame, %.0f kg more", r.b[i].obj, r.b[i].rel[3], r.b[i].rel[7], r.b[i].rel[11], rebar::kRebarKg);
        }
    }
    return ok;
}

void* RebarCarrierOf(const void* spike, int* id)
{
    for (int i = 0; i < g_nRig; ++i) {
        const Rig& r = g_rig[i];
        for (int k = 0; k < r.n && !r.refused; ++k) {
            if (r.b[k].obj == spike && !r.b[k].lost && !r.b[k].taken) { if (id) { *id = r.id; } return r.obj; }
        }
    }
    return nullptr;
}

bool RebarTakeOut(void* spike, int id)
{
    constexpr float kTakenDownM = 300.0f;
    float W[12], A[12];
    if (!Ready() || !g_api.attach || !g_api.detach || !g_api.setX || !BodyGrabObjectAlive(spike, id) || !LidObjWorld(spike, W)) { return false; }
    void* on = RebarCarrierOf(spike, nullptr);
    if (ParentOf(spike) && !Unhang(spike)) { return false; }
    W[7] -= kTakenDownM;
    const bool ok = Place(spike, W) && LidObjWorld(spike, A) && rebar::Apart(W, A).m < 0.1f;
    if (!ok) {
        W[7] += kTakenDownM;
        Place(spike, W);
        if (on) { Hang(on, spike); }
        return false;
    }
    for (int i = 0; i < g_nRig; ++i) { for (int k = 0; k < g_rig[i].n; ++k) { if (g_rig[i].b[k].obj == spike) { g_rig[i].b[k].taken = true; } } }
    if (SayRig()) { LOG("[REBAR] Spikes %p was pulled out%s: it is kept, %.0f m under the level (destroyed, the game would show it again at its old place)", spike, on ? " of the prop that carried it" : "", kTakenDownM); }
    return true;
}

int PhysTouch(void* prop, void* other, bool touch)
{
    if (!prop || !other || !Ready()) { return 0; }
    void* phys = PhysOf(prop);
    return !phys ? 2 : touch ? TouchAgain(phys, other) : Ignore(phys, other);
}

bool PropPlaceAt(void* obj, const float W[12]) { return obj && Ready() && g_api.setX && Place(obj, W); }

void RebarCarryTick(uintptr_t player)
{
    if (!g_nRig || !player) { return; }
    float P[12];
    const bool seen = LidObjWorld(reinterpret_cast<void*>(player), P);
    const ULONGLONG now = GetTickCount64();
    for (int i = 0; i < g_nRig;) {
        Rig& r = g_rig[i];
        if (!BodyGrabObjectAlive(r.obj, r.id)) {
            int left = 0;
            for (int k = 0; k < r.n; ++k) { left += BodyGrabObjectAlive(r.b[k].obj, r.b[k].id); }
            if (!r.refused && SayRig()) {
                LOG("[REBAR] %s %p is gone (destroyed or unloaded); %d of its %d rebar still exist%s", r.mesh, r.obj, left, r.n, left ? " - *** without it ***" : ": they went with it");
            }
            g_rig[i] = g_rig[--g_nRig];
            continue;
        }
        ++i;
        if (r.refused) { continue; }
        // its physics started (or was made anew): it must not meet its own rebar
        bool run = false;
        BodyGrabPhysProbe(r.obj, nullptr, &run);
        void* phys = run ? PhysOf(r.obj) : nullptr;
        if (phys && phys != r.phys) {
            int done = 0, bad = 0;
            for (int k = 0; k < r.n; ++k) {
                if (r.b[k].lost || !BodyGrabObjectAlive(r.b[k].obj, r.b[k].id)) { continue; }
                (Ignore(phys, r.b[k].obj) == 1 ? done : bad) += 1;
            }
            ++r.starts;
            if (SayRig()) {
                LOG("[REBAR] %s %p: its physics runs (start #%d) - it ignores %d of its rebar%s", r.mesh, r.obj, r.starts, done,
                    bad ? " *** NOT all: it can push itself away from them ***" : "");
            }
        }
        r.phys = phys;
        if (now < r.at) { continue; }
        r.at = now + 200;
        // said again: a physics stopped and started between two looks can have the same address (the list is a set: the same id twice is once)
        for (int k = 0; phys && k < r.n; ++k) { if (!r.b[k].lost && BodyGrabObjectAlive(r.b[k].obj, r.b[k].id)) { Ignore(phys, r.b[k].obj); } }
        float I[12], W[12];
        if (!Inv(r.obj, I) || !LidObjWorld(r.obj, W)) { continue; }
        for (int k = 0; k < r.n; ++k) {
            Bar& b = r.b[k];
            if (b.lost) { continue; }
            if (!BodyGrabObjectAlive(b.obj, b.id)) {
                b.lost = true;
                if (SayRig()) {
                    LOG("[REBAR] %s %p: the GAME removed Spikes %p, %.2f m from where the prop was placed - if it was a static mesh, that shows again at its old place",
                        r.mesh, r.obj, b.obj, rebar::Apart(W, r.placed).m);
                }
                continue;
            }
            if (b.taken) { continue; }
            float S[12], R[12];
            if (!LidObjWorld(b.obj, S)) { continue; }
            rebar::Mul(I, S, R);
            const bool on = ParentOf(b.obj) == r.obj;
            if (on && rebar::StillIn(b.rel, R)) { continue; }
            const rebar::Off o = rebar::Apart(b.rel, R);
            if (b.rehung >= kRehangs) {
                b.lost = true;
                if (SayRig()) { LOG("[REBAR] *** %s %p: Spikes %p will not stay on it (%.2f m off) - given up ***", r.mesh, r.obj, b.obj, o.m); }
                continue;
            }
            ++b.rehung;
            float T[12];
            rebar::Mul(W, b.rel, T);
            const bool back = Place(b.obj, T) && (on || (Hang(r.obj, b.obj) && ParentOf(b.obj) == r.obj));
            if (SayRig()) {
                LOG("[REBAR] %s %p: Spikes %p %s, %.2f m off -> %s (#%d)", r.mesh, r.obj, b.obj, on ? "slipped" : "was taken off it", o.m, back ? "put back" : "*** could not be put back ***", b.rehung);
            }
        }
        // the game took a rebar back: out of sight the prop goes home too, so that the next rebar stands in it again
        bool lost = false;
        for (int k = 0; k < r.n; ++k) { lost = lost || r.b[k].lost; }
        if (seen && rebar::MayReturn(lost, rebar::Apart(P, W).m, rebar::Apart(P, r.placed).m)) {
            for (int k = 0; k < r.n; ++k) {   // the others ride home with it, then stand on their own
                if (!r.b[k].lost && !BodyGrabObjectAlive(r.b[k].obj, r.b[k].id)) { r.b[k].lost = true; }
            }
            if (PropGuardReturn(r.obj, r.id, r.mesh, r.placed)) {
                for (int k = 0; k < r.n; ++k) { if (!r.b[k].lost && ParentOf(r.b[k].obj) == r.obj) { Unhang(r.b[k].obj); } }
                if (SayRig()) { LOG("[REBAR] %s %p: went back to where the level placed it (out of sight), anchored until its rebar are all there again", r.mesh, r.obj); }
                g_rig[--i] = g_rig[--g_nRig];
                continue;
            }
            r.at = now + 5000;
        }
        // the proof that it works, once per prop: it went somewhere, the rebar is there too, and the engine finds it there
        const float moved = rebar::Apart(W, r.placed).m;
        if (!r.movedSaid && moved > 0.5f) {
            r.movedSaid = true;
            for (int k = 0; k < r.n; ++k) {
                float S[12], R[12];
                if (r.b[k].lost || r.b[k].taken || !LidObjWorld(r.b[k].obj, S)) { continue; }
                rebar::Mul(I, S, R);
                const float c[3] = { S[3], S[7], S[11] };
                uintptr_t near_[64];
                const int nn = PhysObjectsNear(c, 0.3f, near_, 64);
                bool found = false;
                for (int q = 0; q < nn && !found; ++q) { found = near_[q] == reinterpret_cast<uintptr_t>(r.b[k].obj); }
                if (SayRig()) {
                    LOG("[REBAR] MOVED %s %p %.2f m from its place: Spikes %p is %.3f m off its spot in it, the engine's object query finds it at its new place: %s",
                        r.mesh, r.obj, moved, r.b[k].obj, rebar::Apart(r.b[k].rel, R).m, found ? "YES" : "*** NO ***");
                }
            }
        }
    }
}

}  // namespace dlvr
