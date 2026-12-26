// propopen.cpp - a loose container's collision, open (propopen.h).
//
// HOW (engine_x64_rwdi.dll, ODE; read, not guessed): IPhGeom IS ODE's geom. A box is made as the engine makes one from a mesh's helper (+399E00: physics,
// space, sides), taken out of the space, given its place, and wrapped in a geom transform (+39A240, +39A3E0) that hangs on the body (IPhGeom::SetBody).
// Both are in the physics' own list, so they die with it like the game's. The old shape leaves the space - nothing meets it any more - and stays on the
// body, to die the same way. WHY BOXES and not the fine mesh: the engine tests a moving triangle mesh against another one triangle by triangle, and a
// mesh has no inside: a can that is once through the 3 mm wall stays there. Eleven boxes cost eleven box tests and are 14 mm thick.
//
// BACK TO PLAIN (test 53): the old shape goes into the space again (the space's slot 6, +36B690, what the engine's own makers call) and the boxes leave it;
// they stay on the body, so the way back to fitted is the same two calls. Everything that is moved is first found on the body again: a physics that was
// stopped and started may stand at the same address with none of our shapes.
#include "propopen.h"
#include "costp.h"   // PERF-P

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bodygrab.h"
#include "boneblend.h"         // RigGripWorldRead
#include "headwear.h"          // HeadWorn
#include "heavyprop.h"         // HeavyPropObjXf
#include "impale.h"            // ImpaleHolds
#include "lidhand.h"           // LidObjWorld
#include "physhold.h"          // HoldTaken (test 7: the joint hold)
#include "physjoint.h"         // JointBodyPose
#include "propguard.h"         // PropGuardWrote
#include "propguard_logic.h"
#include "propindex.h"
#include "propkick.h"          // PropKickedJust
#include "propindex_logic.h"
#include "propopen_logic.h"
#include "physworld.h"         // PhysWorldHoldingObject, PhysWorldRayOwner
#include "playerbody.h"        // SolidsOf
#include "stabstick.h"         // StabStickHolds (test 6 H2: a weapon stuck in it is the player's)
#include "weaponbody.h"        // WeaponBodyTool
#if __has_include("../common/buildrva.h")
#include "../common/buildrva.h"
#define DLVR_OPEN_EN_RVA(rva) ::dlvr::buildrva::Eng(rva)
#else
#define DLVR_OPEN_EN_RVA(rva) (rva)
#endif
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {

using hold::Q;
using heavy::V3;
static_assert(popen::kMaxBoxes == pbody::kSolidsMax, "everybody who asks SolidsOf has room for all of a prop");

constexpr uintptr_t kBodyFirstGeom = 0x40, kGeomClass = 0x08, kGeomOwner = 0x10, kGeomBody = 0x18, kGeomNext = 0x20, kGeomPos = 0x30, kGeomRot = 0x38, kGeomSpace = 0x50,
                    kBoxSides = 0xA0, kXfInner = 0xA0, kXfCleanup = 0xA8, kXfInfo = 0xAC;
constexpr int kClassBox = 1, kClassXf = 6;

using BoxFn = void*(__fastcall*)(void* phys, void* space, const float* sides);
using XfFn = void*(__fastcall*)(void* phys, void* space);
using XfGeomFn = void(__fastcall*)(void* phys, void* xf, void* geom);
using PtrFn = void(__fastcall*)(void*, void*);
using VecFn = void(__fastcall*)(void*, const float*);
using GetFn = int(__fastcall*)(const void*);
using SetFn = void(__fastcall*)(void*, int);
struct Api {
    BoxFn box; XfFn xf; XfGeomFn xfGeom;
    PtrFn setBody; VecFn setPos, setRot;
    GetFn getGroup, getMask, getCall;
    SetFn setGroup, setMask, setCall;
};
Api g_api = {};
int g_ready = 0;
unsigned g_lines = 0;

bool Same(uintptr_t at, const unsigned char* want, int n)
{
    __try {
        for (int i = 0; i < n; ++i) { if (reinterpret_cast<const unsigned char*>(at)[i] != want[i]) { return false; } }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Ready()
{
    if (g_ready) { return g_ready > 0; }
    const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    if (!en) { return false; }
    const auto get = [&](const char* n) { return reinterpret_cast<void*>(GetProcAddress(en, n)); };
    g_api.setBody = reinterpret_cast<PtrFn>(get("?SetBody@IPhGeom@@QEAAXPEAUIPhBody@@@Z"));
    g_api.setPos = reinterpret_cast<VecFn>(get("?SetPosition@IPhGeom@@QEAAXAEBVvec3@@@Z"));
    g_api.setRot = reinterpret_cast<VecFn>(get("?SetQuaternion@IPhGeom@@QEAAXAEBVquat@@@Z"));
    g_api.getGroup = reinterpret_cast<GetFn>(get("?GetCollisionGroup@IPhGeom@@QEBAHXZ"));
    g_api.getMask = reinterpret_cast<GetFn>(get("?GetCollisionMask@IPhGeom@@QEBAHXZ"));
    g_api.getCall = reinterpret_cast<GetFn>(get("?GetCollisionCallbackMask@IPhGeom@@QEBAHXZ"));
    g_api.setGroup = reinterpret_cast<SetFn>(get("?SetCollisionGroup@IPhGeom@@QEAAXH@Z"));
    g_api.setMask = reinterpret_cast<SetFn>(get("?SetCollisionMask@IPhGeom@@QEAAXH@Z"));
    g_api.setCall = reinterpret_cast<SetFn>(get("?SetCollisionCallbackMask@IPhGeom@@QEAAXH@Z"));
    const bool exp = g_api.setBody && g_api.setPos && g_api.setRot && g_api.getGroup && g_api.getMask && g_api.getCall && g_api.setGroup && g_api.setMask && g_api.setCall;
    const uintptr_t e = reinterpret_cast<uintptr_t>(en), b = e + DLVR_OPEN_EN_RVA(0x399E00), x = e + DLVR_OPEN_EN_RVA(0x39A240), s = e + DLVR_OPEN_EN_RVA(0x39A3E0);
    static const unsigned char kBox[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xC2, 0x48, 0x8B, 0xD9, 0x48, 0x8B, 0xC8,
                                          0x49, 0x8B, 0xD0, 0xE8 };
    static const unsigned char kXf[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x05 };
    static const unsigned char kXf2[] = { 0x48, 0x8B, 0xF2, 0x48, 0x8B, 0xF9, 0x48, 0x85, 0xC0, 0x74, 0x09, 0xB9, 0xE8, 0x00, 0x00, 0x00 };   // at +16: the transform's size
    static const unsigned char kSet[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20, 0x41, 0x56, 0x48, 0x83,
                                          0xEC, 0x20, 0x33, 0xDB, 0x4C, 0x8B, 0xF1, 0x48, 0x8B, 0x8A, 0xA0, 0x00, 0x00, 0x00 };
    const bool code = Same(b, kBox, sizeof(kBox)) && Same(x, kXf, sizeof(kXf)) && Same(x + 22, kXf2, sizeof(kXf2)) && Same(s, kSet, sizeof(kSet));
    g_api.box = reinterpret_cast<BoxFn>(b);
    g_api.xf = reinterpret_cast<XfFn>(x);
    g_api.xfGeom = reinterpret_cast<XfGeomFn>(s);
    g_ready = exp && code ? 1 : -1;
    LOG("[OPEN] %s", g_ready > 0 ? "READY - loose containers get a floor and walls for their solid shape"
                                 : exp ? "*** OFF: this engine build's shape functions are not where they are known to be - buckets stay solid ***" : "*** OFF: an engine export is missing ***");
    return g_ready > 0;
}

template <class T> T& At(void* p, uintptr_t off) { return *reinterpret_cast<T*>(reinterpret_cast<uintptr_t>(p) + off); }

// What the body collides as: how many shapes, and the class name of the first (behind its transform).
bool ShapeOf(void* body, void** first, int* count, char* name, int n)
{
    __try {
        void* g = At<void*>(body, kBodyFirstGeom);
        *first = g;
        *count = 0;
        for (void* k = g; k && *count < 32; k = At<void*>(k, kGeomNext)) { ++*count; }
        if (!g) { return false; }
        if (At<int>(g, kGeomClass) == kClassXf) { g = At<void*>(g, kXfInner); }
        if (!g) { return false; }
        const uintptr_t vt = At<uintptr_t>(g, 0), col = *reinterpret_cast<const uintptr_t*>(vt - 8);
        if (*reinterpret_cast<const uint32_t*>(col) != 1) { return false; }
        const char* t = reinterpret_cast<const char*>(col - *reinterpret_cast<const uint32_t*>(col + 20) + *reinterpret_cast<const uint32_t*>(col + 12) + 16);
        int i = 0;
        for (; i + 1 < n && t[i]; ++i) { name[i] = t[i]; }
        name[i] = 0;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The swap. l = the boxes in the body's frame. All of them are made and looked at before the old shape is touched: a failure leaves it there, and what was
// made till then lies inside it. Returns how many boxes hang on the body; *off = the old shape is out.
int Swap(void* body, void* old, const popen::Box* l, int n, bool* off, const char** why, void** xfs)
{
    *off = false;
    *why = "";
    int made = 0;
    __try {
        void* owner = At<void*>(old, kGeomOwner);
        void* space = At<void*>(old, kGeomSpace);
        void* phys = owner ? At<void*>(owner, 8) : nullptr;
        if (!space || !phys || At<void*>(old, kGeomBody) != body) { *why = "the old shape has no space or no physics"; return 0; }
        const int group = g_api.getGroup(old), mask = g_api.getMask(old), call = g_api.getCall(old);
        const PtrFn remove = At<PtrFn>(*reinterpret_cast<void**>(space), 0x38);
        for (int i = 0; i < n; ++i) {
            const float sides[3] = { 2.0f * l[i].half.x, 2.0f * l[i].half.y, 2.0f * l[i].half.z }, pos[3] = { l[i].c.x, l[i].c.y, l[i].c.z };
            alignas(16) const float rot[4] = { l[i].q.x, l[i].q.y, l[i].q.z, l[i].q.w };
            void* box = g_api.box(phys, space, sides);
            if (!box || At<int>(box, kGeomClass) != kClassBox || At<void*>(box, kGeomBody) || !At<float*>(box, kGeomPos) || !At<float*>(box, kGeomRot) || At<float>(box, kBoxSides) != sides[0]) {
                *why = "the box is not what it should be";
                return made;
            }
            remove(space, box);
            if (At<void*>(box, kGeomSpace)) { *why = "a box did not leave the space"; return made; }
            g_api.setRot(box, rot);
            g_api.setPos(box, pos);
            g_api.setGroup(box, group); g_api.setMask(box, mask); g_api.setCall(box, call);
            void* xf = g_api.xf(phys, space);
            if (!xf || At<int>(xf, kGeomClass) != kClassXf) { *why = "the transform is not what it should be"; return made; }
            At<int>(xf, kXfCleanup) = 1;     // the box dies with its transform
            g_api.xfGeom(phys, xf, box);
            At<int>(xf, kXfInfo) = 1;        // a contact names the transform, which has the body
            g_api.setGroup(xf, group); g_api.setMask(xf, mask); g_api.setCall(xf, call);
            g_api.setBody(xf, body);
            if (At<void*>(xf, kGeomBody) != body) { *why = "a transform did not go on the body"; return made; }
            xfs[made++] = xf;
        }
        remove(space, old);
        *off = At<void*>(old, kGeomSpace) == nullptr;
        if (!*off) { *why = "the old shape did not leave the space"; }
        return made;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { *why = "a FAULT"; return -made - 1; }
}

// BX2: our boxes still hang on this body, out of the space (its record was given up while it was plain). Reads only.
bool HangsThere(void* body, int want, void** old, void** xf)
{
    popen::Geom g[popen::kMaxBoxes + 2];
    void* at[popen::kMaxBoxes + 2];
    __try {
        int n = 0;
        for (void* k = At<void*>(body, kBodyFirstGeom); k; k = At<void*>(k, kGeomNext)) {
            if (n >= popen::kMaxBoxes + 2) { return false; }
            const bool isXf = At<int>(k, kGeomClass) == kClassXf;
            void* in = isXf ? At<void*>(k, kXfInner) : nullptr;
            g[n].xf = isXf;
            g[n].box = in && At<int>(in, kGeomClass) == kClassBox;
            g[n].inSpace = At<void*>(k, kGeomSpace) != nullptr;
            at[n++] = k;
        }
        const int base = popen::HangAt(g, n, want);
        if (base < 0) { return false; }
        *old = at[base];
        for (int i = 0, k = 0; i < n; ++i) { if (i != base) { xf[k++] = at[i]; } }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The boxes out and the old shape in (on = false), or the other way. 1 = done, 0 = not the shapes we know: nothing was touched, -1 = a fault.
int Turn(void* body, void* old, void* const* xf, int n, bool on)
{
    static const unsigned char kAdd[] = { 0x4C, 0x8D, 0x81, 0xA8, 0x00, 0x00, 0x00, 0x48, 0x89, 0x4A, 0x50 };
    __try {
        int seen = 0;
        bool base = false;
        int walk = 0;
        for (void* g = At<void*>(body, kBodyFirstGeom); g && walk < 128; g = At<void*>(g, kGeomNext), ++walk) {
            base = base || g == old;
            for (int i = 0; i < n; ++i) { seen += xf[i] == g && At<int>(g, kGeomClass) == kClassXf; }
        }
        if (!base || seen != n || n < 1) { return 0; }
        void* space = on ? At<void*>(old, kGeomSpace) : At<void*>(xf[0], kGeomSpace);
        if (!space) { return 0; }
        for (int i = 0; i < n; ++i) { if (At<void*>(xf[i], kGeomSpace) != (on ? nullptr : space)) { return 0; } }
        if (!on && At<void*>(old, kGeomSpace)) { return 0; }
        const uintptr_t add = At<uintptr_t>(*reinterpret_cast<void**>(space), 0x30);
        if (!Same(add, kAdd, sizeof(kAdd))) { return 0; }
        const PtrFn put = reinterpret_cast<PtrFn>(add), remove = At<PtrFn>(*reinterpret_cast<void**>(space), 0x38);
        if (on) { for (int i = 0; i < n; ++i) { put(space, xf[i]); } remove(space, old); }
        else { put(space, old); for (int i = 0; i < n; ++i) { remove(space, xf[i]); } }
        return 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// ---- the containers met ----
struct Met {
    void* obj = nullptr; int id = -1; void* body = nullptr;
    const popen::Container* c = nullptr;   // null = a fitting shape: nothing lies in it
    bool ours = false;             // opened here: the boxes hang on its body
    bool plain = false;            // ... but are out of the space: its old shape is back (test 53)
    void* old = nullptr; void* xf[popen::kMaxBoxes] = {};
    ULONGLONG notBefore = 0;       // it could not go plain where it is: not asked again until then
    popen::Box box[popen::kMaxBoxes];  // in the mesh's frame, scaled
    int n = 0;
    V3 scale;
    // what lies in it
    struct In { void* obj; int id; ULONGLONG since; } in[8] = {};
    ULONGLONG lookMs = 0;
    // test 5 H1: the first second after its boxes went in
    ULONGLONG swapMs = 0;
    float newD = 0.0f, oldD = 0.0f;  // how deep the boxes / the plain shape stood in a neighbour then
    bool told = false;
    // test 6 H2 probe: the calm's write and what the next update read
    ULONGLONG calmAskMs = 0; float calmFrom = 0.0f, calmTo = 0.0f; bool calmObj = false; int calmBody = -1; int calmSaid = 0;
};
Met g_met[popen::kSlots];
int g_faults = 0;

Met* Find(const void* obj)
{
    for (Met& m : g_met) { if (obj && m.obj == obj) { return &m; } }
    return nullptr;
}
bool Frame(void* obj, float W[12], float I[12], V3* scale, Q* q, V3* at)
{
    if (!HeavyPropObjXf(obj, W, I)) { return false; }
    float s[3], R[9];
    for (int c = 0; c < 3; ++c) {
        s[c] = std::sqrt(W[c] * W[c] + W[4 + c] * W[4 + c] + W[8 + c] * W[8 + c]);
        if (!(s[c] > 0.2f && s[c] < 5.0f)) { return false; }
        for (int r = 0; r < 3; ++r) { R[3 * r + c] = W[4 * r + c] / s[c]; }
    }
    *scale = { s[0], s[1], s[2] };
    *q = hold::FromR(R);
    *at = { W[3], W[7], W[11] };
    return true;
}
V3 Through(const float W[12], V3 p)
{
    return { W[0] * p.x + W[1] * p.y + W[2] * p.z + W[3], W[4] * p.x + W[5] * p.y + W[6] * p.z + W[7], W[8] * p.x + W[9] * p.y + W[10] * p.z + W[11] };
}

int Look(Met& m, void** out, int cap)
{
    float W[12], I[12];
    if (!m.c || !HeavyPropObjXf(m.obj, W, I)) { return 0; }
    const V3 mid = Through(W, { 0.5f * (m.c->rim[0] + m.c->floor[0]), 0.5f * (m.c->rim[1] + m.c->floor[1]), 0.5f * (m.c->rim[2] + m.c->floor[2]) });
    const float at[3] = { mid.x, mid.y, mid.z };
    PropHit hits[24];
    const int nh = PropIndexNear(at, 0.5f, propidx::kRunning, hits, 24);
    int n = 0;
    for (int i = 0; i < nh && n < cap; ++i) {
        float c[3], v[3];
        if (!hits[i].obj || hits[i].obj == m.obj || !BodyGrabBodyVel(hits[i].obj, 0, c, v)) { continue; }
        if (popen::Inside(*m.c, Through(I, { c[0], c[1], c[2] }))) { out[n++] = hits[i].obj; }
    }
    return n;
}
// IN and OUT, told once each: the proof that things stay in it, or fall out when it is tipped over
void Told(Met& m, ULONGLONG now)
{
    COSTP("prop shapes: in and out");   // PO2
    if (!m.c) { return; }
    void* in[8];
    const int n = Look(m, in, 8);
    float W[12], I[12], c[3] = {}, v[3] = {};
    if (!HeavyPropObjXf(m.obj, W, I)) { return; }
    BodyGrabBodyVel(m.obj, 0, c, v);
    const float tilt = std::acos(std::fmax(-1.0f, std::fmin(1.0f, W[5] / std::fmax(1e-3f, std::sqrt(W[1] * W[1] + W[5] * W[5] + W[9] * W[9]))))) * 57.3f;
    const float speed = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    for (Met::In& x : m.in) {
        if (!x.obj) { continue; }
        bool still = false;
        for (int i = 0; i < n; ++i) { still = still || in[i] == x.obj; }
        if (still) { continue; }
        PropHit p;
        if (g_lines < 300) {
            ++g_lines;
            LOG("[OPEN] OUT of '%s' after %.1f s: %s (it leans %.0f deg, %.1f m/s)", m.c->mesh, (now - x.since) / 1000.0f,
                !BodyGrabObjectAlive(x.obj, x.id) ? "something that is gone" : PropIndexGet(x.obj, &p) ? p.mesh : "?", tilt, speed);
        }
        x = Met::In{};
    }
    for (int i = 0; i < n; ++i) {
        bool known = false;
        Met::In* room = nullptr;
        for (Met::In& x : m.in) { if (x.obj == in[i]) { known = true; } else if (!x.obj && !room) { room = &x; } }
        if (known || !room) { continue; }
        int id = -1;
        PropHit p;
        BodyGrabObjectId(in[i], &id);
        *room = { in[i], id, now };
        if (g_lines < 300) { ++g_lines; LOG("[OPEN] IN '%s': %s, %d thing%s in it now", m.c->mesh, PropIndexGet(in[i], &p) ? p.mesh : "?", n, n == 1 ? "" : "s"); }
    }
}

// The mesh's boxes, scaled as this copy is, in `frame`.
void Place(const popen::Box* b, int n, V3 scale, Q q, V3 at, const pbody::Pose& frame, pbody::Solid* out)
{
    const Q iq = hold::Conj(frame.q);
    const float s = std::cbrt(scale.x * scale.y * scale.z);   // they stand turned: a copy that is not scaled evenly gets the mean
    for (int i = 0; i < n; ++i) {
        const V3 w = heavy::Add(at, hold::Rot(q, V3{ b[i].c.x * scale.x, b[i].c.y * scale.y, b[i].c.z * scale.z }));
        out[i] = pbody::Solid{};
        out[i].c = hold::Rot(iq, heavy::Sub(w, frame.pos));
        out[i].q = hold::NormQ(hold::MulQ(iq, hold::MulQ(q, b[i].q)));
        out[i].half = heavy::Mul(b[i].half, s);
    }
}
bool Fitted(Met& m, bool on)
{
    if (!m.ours || m.plain == !on) { return m.ours; }
    const int r = Turn(m.body, m.old, m.xf, m.n, on);
    if (r == 1) { m.plain = !on; return true; }
    if (r < 0) { ++g_faults; }
    if (g_lines < 300) { ++g_lines; LOG("[OPEN] *** %p: its shapes %s ***", m.obj, r < 0 ? "gave a FAULT" : "are not the ones we hung there: its physics was made anew"); }
    m = Met{};
    return false;
}

// May this mesh's body get another shape?
bool Wanted(const char* mesh)
{
    const popen::Both b = popen::FindBoth(mesh);
    return b.c && popen::Opens(*b.c) ? PropOpenReal : PropShapeFit && popen::HasFit(b);
}

// ---- test 5 H1: a shape that goes in must not burst a pile apart ----
struct NoFit { const void* obj = nullptr; ULONGLONG until = 0; };
NoFit g_noFit[32];
bool FitWaits(const void* obj, ULONGLONG now)
{
    for (const NoFit& x : g_noFit) { if (x.obj == obj && now < x.until) { return true; } }
    return false;
}
// True = the first refusal for it (it is logged); a refusal again is not.
bool FitRefused(const void* obj, ULONGLONG now)
{
    NoFit* slot = &g_noFit[0];
    for (NoFit& x : g_noFit) {
        if (x.obj == obj) { x.until = now + popen::kFitAgainMs; return false; }
        if (x.until < slot->until) { slot = &x; }   // the oldest one makes room
    }
    *slot = { obj, now + popen::kFitAgainMs };
    return true;
}
// Its plain box, world, from the index's bounds (as RoomPlain).
popen::Box PlainBox(const PropHit& p, const float W[12], V3 scale, Q q)
{
    popen::Box me;
    me.c = Through(W, { 0.5f * (p.lmn[0] + p.lmx[0]), 0.5f * (p.lmn[1] + p.lmx[1]), 0.5f * (p.lmn[2] + p.lmx[2]) });
    me.q = q;
    me.half = { 0.5f * (p.lmx[0] - p.lmn[0]) * scale.x, 0.5f * (p.lmx[1] - p.lmn[1]) * scale.y, 0.5f * (p.lmx[2] - p.lmn[2]) * scale.z };
    return me;
}
// How deep its fitted boxes (`box`, the mesh's frame) and its plain box stand in the props around it, by their shapes now. who = the neighbour the boxes
// stand deepest in. False = it could not be looked at (then nothing goes in).
bool Overlaps(void* obj, const PropHit& p, const popen::Box* box, int n, float* newD, float* oldD, char* who, size_t wn)
{
    COSTP("prop shapes: overlaps");   // PO2: one counter level deeper
    float W[12], I[12];
    V3 scale, at;
    Q q;
    *newD = *oldD = 0.0f;
    if (who && wn) { who[0] = 0; }
    if (!Frame(obj, W, I, &scale, &q, &at)) { return false; }
    pbody::Solid w[popen::kMaxBoxes];
    Place(box, n, scale, q, at, pbody::Pose{}, w);
    popen::Box fit[popen::kMaxBoxes];
    for (int i = 0; i < n; ++i) { fit[i] = { w[i].c, w[i].q, w[i].half }; }
    const popen::Box plain = PlainBox(p, W, scale, q);
    const float c[3] = { plain.c.x, plain.c.y, plain.c.z };
    PropHit hits[24];
    const int k = PropIndexNear(c, heavy::Len(plain.half) + 0.3f, propidx::kAnyPhys, hits, 24);
    for (int i = 0; i < k; ++i) {
        if (!hits[i].obj || hits[i].obj == obj) { continue; }
        pbody::Solid so[pbody::kSolidsMax];
        const int ns = SolidsOf(hits[i].obj, pbody::Pose{}, so, pbody::kSolidsMax);
        popen::Box b[pbody::kSolidsMax];
        for (int j = 0; j < ns; ++j) { b[j] = { so[j].c, so[j].q, so[j].half }; }   // a cylinder counts as its box: more, never less
        const float nd = popen::Deepest(fit, n, b, ns), od = popen::Deepest(&plain, 1, b, ns);
        if (nd > *newD) { *newD = nd; if (who && wn) { std::snprintf(who, wn, "%s", hits[i].mesh); } }
        *oldD = std::fmax(*oldD, od);
    }
    return true;
}
// May these boxes go in now? False = not now (logged once a refusal, then asked again after kFitAgainMs).
bool FitGate(void* obj, const PropHit& p, const popen::Box* box, int n, ULONGLONG now, float* newD, float* oldD)
{
    *newD = *oldD = 0.0f;
    const bool held = PhysWorldHoldingObject(obj);
    if (!PropSwapCalm || held) { return true; }
    if (FitWaits(obj, now)) { return false; }
    char who[64];
    if (!Overlaps(obj, p, box, n, newD, oldD, who, sizeof(who))) { FitRefused(obj, now); return false; }
    if (popen::FitMay(*newD, *oldD, held)) { return true; }
    if (FitRefused(obj, now) && g_lines < 300) {
        ++g_lines;
        LOG("[OPEN] '%s' %p KEEPS its plain shape: its %d boxes would stand %.0f mm in '%s' (the plain one %.0f mm) - asked again in %u s", p.mesh, obj, n, *newD * 1000.0f, who,
            *oldD * 1000.0f, popen::kFitAgainMs / 1000);
    }
    return false;
}

}  // namespace

bool PropHasFit(const void* obj)
{
    PropHit p;
    return PropShapeFit && PropIndexGet(const_cast<void*>(obj), &p) && popen::HasFit(p.mesh);
}

namespace {
Met* RecordFor(popen::Rank asks, ULONGLONG now);   // BX2, below
unsigned g_noRecord = 0, g_tookPlain = 0, g_tookOn = 0, g_backs = 0;
bool OpenNow(void* obj, popen::Rank asks)
{
    COSTP("prop shapes: open now");   // PO2
    PropHit p;
    unsigned pend = 0;
    bool woke = false;   // public test 2: the index still has it frozen, but its physics runs: it was woken this moment, and lies where it lay
    if ((!PropOpenReal && !PropShapeFit) || g_faults >= 2 || !PropIndexGet(obj, &p) ||
        (!(p.kind & propidx::kRunning) && !(BodyGrabPhysProbe(obj, &pend, &woke) == 1 && woke))) { const Met* m = Find(obj); return m && m->ours; }
    if (!Wanted(p.mesh)) { return false; }
    void* body = BodyGrabBodyPtr(obj, 0);
    Met* m = Find(obj);
    if (!body) { return false; }
    if (m && m->id == p.id && m->body == body) {   // a hand takes it: its true shape, whatever the limit says
        if (!m->plain) { return m->ours; }
        float nd = 0.0f, od = 0.0f;
        if (!FitGate(obj, p, m->box, m->n, GetTickCount64(), &nd, &od) || !Fitted(*m, true)) { return false; }
        m->swapMs = GetTickCount64(); m->newD = nd; m->oldD = od; m->told = false;
        return true;
    }
    if (!Ready()) { return false; }
    float W[12], I[12], bp[3], bq[4], cc[3], v[3];
    V3 scale, at;
    Q q;
    popen::Box fb[popen::kMaxBoxes];
    const popen::Container* fc = nullptr;
    const int fn = popen::Fit(p.mesh, p.lmn[1], fb, &fc);
    // BX2: our boxes hang on it already, at their places: it needs no rest and no new shapes, only a record
    void *old = nullptr, *hung[popen::kMaxBoxes] = {};
    const bool back = HangsThere(body, fn, &old, hung);
    // at rest only: what is drawn runs a little behind the solver, and the walls are placed by what is drawn
    if (!BodyGrabBodyVel(obj, 0, cc, v) || (!woke && !back && v[0] * v[0] + v[1] * v[1] + v[2] * v[2] > 0.04f)) { return false; }
    if (!Frame(obj, W, I, &scale, &q, &at) || !JointBodyPose(obj, 0, bp, bq)) { return false; }
    float newD = 0.0f, oldD = 0.0f;
    const ULONGLONG now = GetTickCount64();
    if (fn > 0 && !FitGate(obj, p, fb, fn, now, &newD, &oldD)) { return false; }
    if (!m) { for (Met& x : g_met) { if (!x.obj) { m = &x; break; } } }
    if (!m) { for (Met& x : g_met) { if (BodyGrabBodyPtr(x.obj, 0) != x.body) { m = &x; break; } } }   // its physics has stopped: there is nothing of ours on it any more
    if (!m) { m = RecordFor(asks, now); }
    if (!m) {
        static unsigned s_lines = 0;
        if (asks == popen::Rank::Mine) {
            ++g_noRecord;
            if (s_lines < 40) { ++s_lines; LOG("[OPEN] *** NO RECORD for '%s' %p, the player's: all %d are in use and none may go - it stays a solid block ***", p.mesh, obj, popen::kSlots); }
        }
        return false;
    }
    *m = Met{};
    m->obj = obj;
    m->id = p.id;
    m->body = body;
    m->n = fn;
    for (int i = 0; i < fn; ++i) { m->box[i] = fb[i]; }
    m->c = fc;
    if (back) {
        m->scale = scale;
        m->old = old;
        std::memcpy(m->xf, hung, sizeof(m->xf));
        m->ours = m->plain = true;
        ++g_backs;
        if (!Fitted(*m, true)) { return false; }
        m->swapMs = now; m->newD = newD; m->oldD = oldD;
        if (g_lines < 300) { ++g_lines; LOG("[OPEN] '%s' %p fits again: its %d boxes still hung on it, it has a record once more", p.mesh, obj, m->n); }
        return true;
    }
    const popen::Container* c = m->c;
    int count = 0;
    char cls[64] = "?";
    const bool read = ShapeOf(body, &old, &count, cls, sizeof(cls));
    const bool solid = read && count == 1 && (std::strstr(cls, "dxCylinder") || std::strstr(cls, "dxBox"));
    if (!solid) {   // open by itself (bucket_medi_a), or a shape that is not for us
        if (g_lines < 300) { ++g_lines; LOG("[OPEN] '%s' %p keeps its own collision: %d shape(s), %s", p.mesh, obj, count, cls); }
        return false;
    }
    m->scale = scale;
    pbody::Solid on[popen::kMaxBoxes];
    Place(m->box, m->n, scale, q, at, { { bp[0], bp[1], bp[2] }, { bq[0], bq[1], bq[2], bq[3] } }, on);
    popen::Box l[popen::kMaxBoxes];
    for (int i = 0; i < m->n; ++i) { l[i] = { on[i].c, on[i].q, on[i].half }; }
    bool off = false;
    const char* why = "";
    const int made = m->n > 0 ? Swap(body, old, l, m->n, &off, &why, m->xf) : 0;
    m->old = old;
    if (made < 0) { ++g_faults; }
    m->ours = made == m->n && off;
    if (m->ours) { m->swapMs = now; m->newD = newD; m->oldD = oldD; }
    if (g_lines < 300) {
        ++g_lines;
        if (m->ours && !c) {
            LOG("[OPEN] '%s' %p fits now: its solid %s replaced by %d boxes", p.mesh, obj, cls, made);
        } else if (m->ours) {
            LOG("[OPEN] '%s' %p is open: its solid %s replaced by %d boxes (%.0f L, rim %.2f m wide)", c->mesh, obj, cls, made, c->litres, 2.0f * c->rimHalfX);
        } else {
            LOG("[OPEN] *** '%s' %p stays solid (%s): %s after %d of %d boxes%s ***", p.mesh, obj, cls, why, made < 0 ? -made - 1 : made, m->n, g_faults >= 2 ? " - no more tries this session" : "");
        }
    }
    return m->ours;
}
}  // namespace
bool PropOpenNow(void* obj) { return OpenNow(obj, popen::Rank::Mine); }   // others ask for what a hand takes

int PropFitSolids(void* obj, const pbody::Pose& frame, pbody::Solid* out, int cap)
{
    const Met* m = Find(obj);
    float W[12], I[12];
    V3 scale, at;
    Q q;
    if (m && m->ours && cap >= m->n && BodyGrabObjectAlive(obj, m->id)) {   // on its body: these and no others, whatever the switches say now
        if (!Frame(obj, W, I, &scale, &q, &at)) { return 0; }
        Place(m->box, m->n, scale, q, at, frame, out);
        return m->n;
    }
    PropHit p;
    popen::Box b[popen::kMaxBoxes];
    const popen::Container* c = nullptr;
    if (!PropShapeFit || !PropIndexGet(obj, &p)) { return 0; }   // a mesh without a fit: Fit says 0
    const int n = popen::Fit(p.mesh, p.lmn[1], b, &c);
    if (n <= 0 || n > cap || !Frame(obj, W, I, &scale, &q, &at)) { return 0; }
    Place(b, n, scale, q, at, frame, out);
    return n;
}

namespace {
volatile LONG64 g_underMs[2] = { 0, 0 };
bool UnderWeapon(int hand)
{
    static struct { void* obj = nullptr; void* woke = nullptr; ULONGLONG ms = 0, wokeMs = 0; } s_o[2];
    float g[3], gc[9];
    if (!PropShapeFit || hand < 0 || hand > 1 || !RigGripWorldRead(hand, g, gc, nullptr)) { return false; }
    V3 pt[4] = { { g[0], g[1], g[2] } };
    int np = 1;
    WeaponTool t;
    if (WeaponBodyTool(hand, &t)) {   // along the weapon: a long one is in with its barrel only
        const V3 a = { t.a[0], t.a[1], t.a[2] }, b = { t.b[0], t.b[1], t.b[2] };
        pt[np++] = a;
        pt[np++] = heavy::Mul(heavy::Add(a, b), 0.5f);
        pt[np++] = b;
    }
    const ULONGLONG now = GetTickCount64();
    PropHit hits[12];
    const int n = PropIndexNear(g, 1.0f, propidx::kAnyPhys, hits, 12);
    for (int i = 0; i < n; ++i) {
        void* o = hits[i].obj;
        const popen::Container* c = o ? popen::Find(hits[i].mesh) : nullptr;
        float W[12], I[12];
        if (!c || !popen::Opens(*c) || !HeavyPropObjXf(o, W, I)) { continue; }
        const float up = W[5] / std::fmax(1e-3f, std::sqrt(W[1] * W[1] + W[5] * W[5] + W[9] * W[9]));
        bool over = false;
        for (int k = 0; k < np; ++k) { over = over || popen::Inside(*c, Through(I, pt[k]), up > 0.5f ? 0.30f : 0.05f); }
        if (!over) { continue; }
        const bool asleep = (hits[i].kind & propidx::kFrozen) != 0;
        // asleep it is whatever the game made of it, mostly solid: woken, weighed and (PropOpenTick, at rest) opened, so that what is let go falls in
        if (asleep && PropOpenReal && HeavyUnfix && hits[i].movable && !hits[i].anchored && (s_o[hand].woke != o || now - s_o[hand].wokeMs > 2000)) {
            const char* why = "?";
            const int r = BodyGrabWakePhysics(o, &why);
            PropGuardWrote(o, propguard::kBlow);
            s_o[hand].woke = o;
            s_o[hand].wokeMs = now;
            PropIndexTouch(o);
            if (r == 1) { PropIndexWeighNow(o); }
            if (g_lines < 300) { ++g_lines; LOG("[OPEN] '%s' %p slept: woken for the weapon over it: %s", c->mesh, o, why); }
        }
        if ((s_o[hand].obj != o || now - s_o[hand].ms > 1000) && g_lines < 300) {
            ++g_lines;
            LOG("[OPEN] the weapon in the %s hand is over '%s' %p (%s): no holster takes it here", hand ? "LEFT" : "RIGHT", c->mesh, o, asleep ? "asleep" : "awake");
        }
        s_o[hand].obj = o;
        s_o[hand].ms = now;
        return true;
    }
    return false;
}
}  // namespace
bool PropOpenUnderWeapon(int hand)
{
    const bool under = UnderWeapon(hand);
    if (hand == 0 || hand == 1) { InterlockedExchange64(&g_underMs[hand], under ? static_cast<LONG64>(GetTickCount64()) : 0); }
    return under;
}
bool PropOpenUnderNow(int hand)
{
    return (hand == 0 || hand == 1) && GetTickCount64() - static_cast<ULONGLONG>(InterlockedCompareExchange64(&g_underMs[hand], 0, 0)) < 200;
}

int PropOpenContents(void* obj, void** out, int cap)
{
    Met* m = Find(obj);
    return m && m->c && BodyGrabObjectAlive(m->obj, m->id) ? Look(*m, out, cap) : 0;
}

// N5: what the boxes cost. Our own code was timed (solids_logic: 25 us for a hand in a prop of 36 boxes); the engine's part is seen in the time from one
// update to the next, told with how many boxes are awake. Compare lines with many and with few.
static unsigned g_needed = 0;   // how often the LIMIT (not the distance) sent one back
static unsigned g_wild = 0, g_calmed = 0, g_calmLines = 0;   // test 5 H1: props faster than 2 m/s in the second after a swap; updates one was held back in
static void Cost(ULONGLONG now)
{
    static LARGE_INTEGER s_f = {}, s_was = {};
    static ULONGLONG s_line = 0;
    static double s_sum = 0.0, s_worst = 0.0;
    static int s_n = 0;
    LARGE_INTEGER t;
    if (!s_f.QuadPart) { QueryPerformanceFrequency(&s_f); }
    QueryPerformanceCounter(&t);
    const double ms = s_was.QuadPart ? 1000.0 * static_cast<double>(t.QuadPart - s_was.QuadPart) / static_cast<double>(s_f.QuadPart) : 0.0;
    s_was = t;
    if (ms > 0.0 && ms < 250.0) { s_sum += ms; s_worst = ms > s_worst ? ms : s_worst; ++s_n; }
    if (now - s_line < 10000) { return; }
    s_line = now;
    static unsigned s_lines = 0;
    int props = 0, boxes = 0, moving = 0, most = 0, plain = 0;
    for (const Met& m : g_met) {
        float c[3], v[3];
        PropHit p;
        if (!m.obj || !m.ours || !BodyGrabObjectAlive(m.obj, m.id) || !PropIndexGet(m.obj, &p) || !(p.kind & propidx::kRunning)) { continue; }
        if (m.plain) { ++plain; continue; }
        ++props;
        boxes += m.n;
        most = m.n > most ? m.n : most;
        if (BodyGrabBodyVel(m.obj, 0, c, v) && v[0] * v[0] + v[1] * v[1] + v[2] * v[2] > 0.0025f) { ++moving; }
    }
    if (props + plain && s_n && s_lines < 200) {
        ++s_lines;
        LOG("[OPEN] COST: %d props with %d boxes run (the most on one: %d), %d of them move | an update takes %.1f ms, the longest %.1f | the limit %s: %d plain again now, it was needed %u times | after a swap: %u went faster than 2 m/s, held back %u times", props, boxes, most, moving, s_sum / s_n, s_worst,
            PropBoxLimit ? "240" : "OFF", plain, g_needed, g_wild, g_calmed);
    }
    s_sum = s_worst = 0.0;
    s_n = 0;
}

namespace {
// Is there room for its plain shape where it lies? Against the other props by their shapes; along its edges against the level and everything else.
bool RoomPlain(const Met& m, uintptr_t player)
{
    COSTP("prop shapes: room for plain");   // PO2
    PropHit p, hits[24];
    float W[12], I[12];
    V3 scale, at;
    Q q;
    if (!PropIndexGet(m.obj, &p) || !Frame(m.obj, W, I, &scale, &q, &at)) { return false; }
    popen::Box me;
    me.c = Through(W, { 0.5f * (p.lmn[0] + p.lmx[0]), 0.5f * (p.lmn[1] + p.lmx[1]), 0.5f * (p.lmn[2] + p.lmx[2]) });
    me.q = q;
    me.half = { 0.5f * (p.lmx[0] - p.lmn[0]) * scale.x, 0.5f * (p.lmx[1] - p.lmn[1]) * scale.y, 0.5f * (p.lmx[2] - p.lmn[2]) * scale.z };
    const float c[3] = { me.c.x, me.c.y, me.c.z };
    const int n = PropIndexNear(c, heavy::Len(me.half), propidx::kAnyPhys, hits, 24);
    if (n >= 24) { return false; }
    for (int i = 0; i < n; ++i) {
        if (!hits[i].obj || hits[i].obj == m.obj) { continue; }
        pbody::Solid so[pbody::kSolidsMax];
        const int k = SolidsOf(hits[i].obj, pbody::Pose{}, so, pbody::kSolidsMax);
        for (int j = 0; j < k; ++j) { if (popen::Meet(me, { so[j].c, so[j].q, so[j].half })) { return false; } }
    }
    const V3 h = { me.half.x - 0.02f, me.half.y - 0.02f, me.half.z - 0.02f };
    if (h.x < 0.0f || h.y < 0.0f || h.z < 0.0f) { return true; }
    const auto corner = [&](int k) { return heavy::Add(me.c, hold::Rot(me.q, V3{ k & 1 ? h.x : -h.x, k & 2 ? h.y : -h.y, k & 4 ? h.z : -h.z })); };
    const auto blocked = [&](V3 a, V3 b) {   // both ways: a ray that starts in a wall does not see it
        const int parts = heavy::Len(heavy::Sub(b, a)) > 0.95f ? 2 : 1;
        for (int i = 0; i < 2 * parts; ++i) {
            const V3 d = heavy::Mul(heavy::Sub(b, a), 1.0f / parts), s = heavy::Add(a, heavy::Mul(d, static_cast<float>(i / 2))), e = heavy::Add(s, d), f = i & 1 ? e : s, t = i & 1 ? s : e;
            const float from[3] = { f.x, f.y, f.z }, to[3] = { t.x, t.y, t.z };
            float hit[3], nr[3];
            void* own = nullptr;
            if (PhysWorldRayOwner(player, from, to, hit, nr, &own) && own != m.obj) { return true; }
        }
        return false;
    };
    for (int k = 0; k < 8; ++k) { for (int b = 1; b < 8; b <<= 1) { if (!(k & b) && blocked(corner(k), corner(k | b))) { return false; } } }
    for (int k = 0; k < 4; ++k) { if (blocked(corner(k), corner(7 - k))) { return false; } }
    return true;
}
// B1: what the player had lately: held, kicked, pushed. What was thrown was held before.
struct Had { void* obj = nullptr; int id = -1; ULONGLONG ms = 0; };
Had g_had[12];
bool Mine(void* obj, int id, ULONGLONG now)
{
    const bool is = PhysWorldHoldingObject(obj) || HoldTaken(obj) || PropKickedJust(obj) || HeavyPropPushed(obj);
    Had* slot = &g_had[0];
    for (Had& h : g_had) {
        if (h.obj == obj && h.id == id) { if (is) { h.ms = now; } return now - h.ms < popen::kMineMs; }
        if (h.ms < slot->ms) { slot = &h; }   // the oldest
    }
    if (is) { *slot = { obj, id, now }; }
    return is;
}
popen::Rank RankIs(const PropHit& p, ULONGLONG now)
{
    const float a[3] = { p.lmx[0] - p.lmn[0], p.lmx[1] - p.lmn[1], p.lmx[2] - p.lmn[2] };
    return popen::RankOf(Mine(p.obj, p.id, now), std::strchr(p.mesh, '#') != nullptr, std::fmax(a[0], std::fmax(a[1], a[2])));
}
// The records in use (one whose physics stopped is free: PropOpenNow) and the boxes that run.
void InUse(int* slots, int* boxes)
{
    *slots = *boxes = 0;
    for (const Met& m : g_met) {
        if (!m.obj || (m.ours && m.plain) || !BodyGrabObjectAlive(m.obj, m.id) || BodyGrabBodyPtr(m.obj, 0) != m.body) { continue; }   // a plain one is free to take (BX2)
        ++*slots;
        if (m.ours && !m.plain) { *boxes += m.n; }
    }
}
struct Order { unsigned waited = 0, mine = 0; int slots = 0, boxes = 0; } g_order;   // since the last line
// May it have its boxes now, or does it wait for what goes first?
bool Asks(const PropHit& p, popen::Rank r, int want, bool hasSlot, int slots, int boxes)
{
    g_order.slots = std::max(g_order.slots, slots);
    g_order.boxes = std::max(g_order.boxes, boxes);
    if (!PropBoxLimit || popen::MayAsk(r, p.dist, want, boxes, slots, hasSlot)) { if (r == popen::Rank::Mine) { ++g_order.mine; } return true; }
    ++g_order.waited;
    return false;
}
void OrderLine(ULONGLONG now)
{
    static ULONGLONG s_at = 0;
    static unsigned s_lines = 0;
    if (now - s_at < 60000) { return; }
    if (s_at && g_order.waited && s_lines < 120) {
        ++s_lines;
        LOG("[OPEN] ORDER, the last minute: broken pieces waited %u times with their plain shape to leave room | at most %d of %d records and %d boxes in use | %u times something of the player's asked",
            g_order.waited, g_order.slots, popen::kSlots, g_order.boxes, g_order.mine);
    }
    static unsigned s_recLines = 0;
    if (s_at && g_tookPlain + g_tookOn + g_backs + g_noRecord && s_recLines < 120) {   // BX2
        ++s_recLines;
        LOG("[OPEN] RECORDS, the last minute: %u taken from a plain prop, %u from a fitted one for the player's, %u props had their boxes still and fit again, %u times NONE for the player's",
            g_tookPlain, g_tookOn, g_backs, g_noRecord);
    }
    g_tookPlain = g_tookOn = g_backs = g_noRecord = 0;
    s_at = now;
    g_order = Order{};
}
// The boxes on running props now. d = from the player.
int Piles(const float at[3], ULONGLONG now, popen::Pile* p, Met** who, bool plainToo = false)
{
    int n = 0;
    for (Met& m : g_met) {
        float c[3], v[3];
        if (!m.obj || !m.ours || (m.plain && !plainToo) || !BodyGrabObjectAlive(m.obj, m.id) || BodyGrabBodyPtr(m.obj, 0) != m.body || !BodyGrabBodyVel(m.obj, 0, c, v)) { continue; }
        popen::Pile& x = p[n];
        x = popen::Pile{};
        x.n = m.n;
        x.d = heavy::Len(V3{ c[0] - at[0], c[1] - at[1], c[2] - at[2] });
        x.on = !m.plain;
        if (m.plain) { who[n++] = &m; continue; }
        PropHit h;
        x.rank = PropIndexGet(m.obj, &h) ? RankIs(h, now) : popen::Rank::Whole;
        void* in[1];
        x.may = now >= m.notBefore && v[0] * v[0] + v[1] * v[1] + v[2] * v[2] < 0.01f && !PhysWorldHoldingObject(m.obj) && !HeadWorn(m.obj) && !HeadWearPasses(m.obj) && !ImpaleHolds(m.obj) &&
                !HeavyPropPushed(m.obj) && !Look(m, in, 1);
        who[n++] = &m;
    }
    return n;
}
// Sends one back to its plain shape if the limit or the distance asks for it. True = there is room for `want` more boxes at wantD.
bool MakeRoom(const float at[3], uintptr_t player, ULONGLONG now, int want, float wantD, popen::Rank asks = popen::Rank::Whole)
{
    if (!PropBoxLimit || g_faults >= 2) { return true; }
    popen::Pile p[popen::kSlots];
    Met* who[popen::kSlots];
    const int n = Piles(at, now, p, who);
    for (int tries = 0; tries < 2; ++tries) {   // a look at the room costs some forty rays
        const int k = popen::Plain(p, n, want, wantD, asks);
        if (k < 0) { break; }
        p[k].may = false;
        Met& m = *who[k];
        if (!RoomPlain(m, player)) { m.notBefore = now + 3000; continue; }
        const bool limit = popen::BoxesOn(p, n) + want > popen::kMostBoxes;
        if (!Fitted(m, false)) { break; }
        p[k].on = false;
        if (limit) { ++g_needed; }
        PropHit h;
        if (g_lines < 300) {
            ++g_lines;
            LOG("[OPEN] PLAIN again: '%s' %p, %d boxes, %.1f m away (%s) | %d boxes left on running props", PropIndexGet(m.obj, &h) ? h.mesh : "?", m.obj, m.n, p[k].d, limit ? "the limit" : "far off",
                popen::BoxesOn(p, n));
        }
        break;
    }
    return popen::BoxesOn(p, n) + want <= popen::kMostBoxes;
}
// BX2: a record when none is empty (popen::TakeRecord). What is given up keeps the shape it has now; a fitted one goes plain first, if there is room for it.
struct Here { float at[3]; uintptr_t player; } g_here = {};   // the last update's
Met* RecordFor(popen::Rank asks, ULONGLONG now)
{
    if (!g_here.player || g_faults >= 2) { return nullptr; }
    popen::Pile p[popen::kSlots];
    Met* who[popen::kSlots];
    const int n = Piles(g_here.at, now, p, who, true);
    for (int tries = 0; tries < 4; ++tries) {
        const int k = popen::TakeRecord(p, n, asks);
        if (k < 0) { return nullptr; }
        Met& m = *who[k];
        if (!p[k].on) { ++g_tookPlain; return &m; }
        p[k].may = false;
        if (!RoomPlain(m, g_here.player)) { m.notBefore = now + 3000; continue; }
        const int boxes = m.n;
        void* const obj = m.obj;
        if (!Fitted(m, false)) { return m.obj ? nullptr : &m; }   // refused: its physics was made anew, the record is empty now
        ++g_tookOn;
        PropHit h;
        if (g_lines < 300) { ++g_lines; LOG("[OPEN] PLAIN again: '%s' %p, %d boxes, %.1f m away (its record, for the player's)", PropIndexGet(obj, &h) ? h.mesh : "?", obj, boxes, p[k].d); }
        return &m;
    }
    return nullptr;
}
}  // namespace

namespace {
bool PileKeptJust(const void* obj);   // test 6 H2, below
void BuriedWatch(void* obj, int id, const char* mesh, const float good[12], ULONGLONG now);
// TEST 5 H1: the first second after a prop's boxes went in. Faster than 2 m/s: told once, with why. Nothing of the player's on it: sideways and up held to
// 1 m/s (a fall stays a fall).
void CalmTick(ULONGLONG now)
{
    COSTP("calm");
    for (Met& m : g_met) {
        if (!m.obj || !m.ours || m.plain || !m.swapMs || now - m.swapMs > popen::kCalmMs || BodyGrabBodyPtr(m.obj, 0) != m.body) { continue; }
        float c[3], v[3];
        if (!BodyGrabBodyVel(m.obj, 0, c, v)) { continue; }
        const V3 vel = { v[0], v[1], v[2] };
        const float speed = heavy::Len(vel);
        const char* why = PhysWorldHoldingObject(m.obj) || HoldTaken(m.obj) ? "a hand holds it"   // test 7: physhold's joint hold too (a table in both hands was "nothing")
                         : PropKickedJust(m.obj) ? "a kick sent it" : HeavyPropPushed(m.obj) ? "the player pushes it"
                        : HeadWorn(m.obj) ? "it is worn" : ImpaleHolds(m.obj) ? "something is stuck in it"
                        : (PropGuardTouchedWithin(m.obj, 1500) & (propguard::kPlayersOwn | propguard::kBody)) ? "the player touched it in the last 1.5 s" : nullptr;   // test 6 H2: a grip / shove / blow the record has
        const bool calm = PropSwapCalm && !why;
        if (speed > popen::kWildMps && !m.told) {
            m.told = true;
            ++g_wild;
            PropHit p;
            if (g_lines < 300) {
                ++g_lines;
                LOG("[OPEN] *** '%s' %p goes %.1f m/s (%.1f up) %llu ms after its shape went in: %s | its boxes stood %.0f mm in a neighbour then, the plain one %.0f mm%s ***",
                    PropIndexGet(m.obj, &p) ? p.mesh : "?", m.obj, speed, v[1], now - m.swapMs, why ? why : "NOTHING of the player's touched it", m.newD * 1000.0f, m.oldD * 1000.0f,
                    calm ? " - to be held to 1 m/s sideways and up for the rest of the second (the CALM line says if it was)" : "");
            }
        }
        if (m.calmAskMs && now > m.calmAskMs && m.calmSaid < 2) {   // test 6 H2 probe: what the last write did, one update on
            ++m.calmSaid;
            PropHit p;
            if (g_calmLines < 60) {
                ++g_calmLines;
                LOG("[OPEN] CALM '%s' %p: set %.2f m/s -> %.2f m/s, the next update %.2f m/s (the object's setter %s, the body's setter %s)", PropIndexGet(m.obj, &p) ? p.mesh : "?", m.obj,
                    m.calmFrom, m.calmTo, speed, m.calmObj ? "ok" : "not used", m.calmBody < 0 ? "not tried" : m.calmBody ? "ok" : "FAILED - no body");
            }
            m.calmAskMs = 0;
        }
        if (!calm) { continue; }
        const V3 to = popen::Calm(vel);
        if (heavy::Len(heavy::Sub(to, vel)) > 0.05f) {
            const float t[3] = { to.x, to.y, to.z };
            // test 7 (dlvr_crash.log 19:56:22, 3 caught faults): the OBJECT's setter (LidObjSetVel) read 0 on a table whose game physics was not
            // there - H1's calm never took. Now only the BODY's own setter (the lift guard's write), and only on the body this prop has now.
            void* const live = BodyGrabBodyPtr(m.obj, 0);
            const bool obj = false;
            int body = 0;
            if (live && live == m.body) { body = PropGuardSetBodyVel(m.obj, t) ? 1 : 0; }
            else if (g_calmLines < 60) { ++g_calmLines; LOG("[OPEN] CALM '%p': no physics body now - nothing written", m.obj); }
            if (body == 1) { ++g_calmed; }
            if (!m.calmAskMs) { m.calmAskMs = now; m.calmFrom = speed; m.calmTo = heavy::Len(to); m.calmObj = obj; m.calmBody = body; }
        }
    }
}
// PUBLIC TEST 2: the cart woke with its plain box and got its open shape 2 s later; the box had pushed the propane tank in it out onto the rim. So the
// frozen props near the player that get a shape are watched every update, and the moment their physics runs the shape goes in: before the solver has
// had more than the one step the game gave it.
struct Asleep { void* obj = nullptr; int id = -1; };
Asleep g_sleep[16];
void WakeWatch(const float at[3], ULONGLONG now)
{
    COSTP("prop shapes: wake watch");   // PO2
    static ULONGLONG s_list = 0;
    if (now - s_list >= 200) {
        s_list = now;
        PropHit hits[32];
        const int n = PropIndexNear(at, popen::kFitM, propidx::kFrozen, hits, 32);
        int k = 0;
        for (int i = 0; i < n && k < 16; ++i) {
            if (!hits[i].obj || hits[i].anchored || (hits[i].kind & propidx::kRunning) || !Wanted(hits[i].mesh)) { continue; }
            g_sleep[k++] = { hits[i].obj, hits[i].id };
        }
        for (; k < 16; ++k) { g_sleep[k] = Asleep{}; }
    }
    for (Asleep& s : g_sleep) {
        unsigned pend = 0;
        bool runs = false;
        if (!s.obj || !BodyGrabObjectAlive(s.obj, s.id)) { s = Asleep{}; continue; }
        if (BodyGrabPhysProbe(s.obj, &pend, &runs) != 1 || !runs || PileKeptJust(s.obj)) { continue; }
        float good[12];
        const bool posed = PropGuardPose(s.obj, good);   // test 6 H2: where it lay, before anything moved it
        PropHit p;
        const bool known = PropIndexGet(s.obj, &p);
        // B1: a piece that woke by itself asks as the others do; a prop, or what the player woke, has its shape at once
        const popen::Rank rank = known ? RankIs(p, now) : popen::Rank::Whole;
        popen::Box b[popen::kMaxBoxes];
        const popen::Container* is = nullptr;
        bool waits = false;
        if (known && rank < popen::Rank::Whole) {
            int slots = 0, boxes = 0;
            InUse(&slots, &boxes);
            waits = !Asks(p, rank, popen::Fit(p.mesh, p.lmn[1], b, &is), Find(s.obj) != nullptr, slots, boxes);
        }
        const bool ok = !waits && OpenNow(s.obj, rank);
        if (g_lines < 300) { ++g_lines; LOG("[OPEN] '%s' %p WOKE: its shape %s in the same update", known ? p.mesh : "?", s.obj, ok ? "went" : waits ? "waits (a piece leaves room), not" : "did NOT go"); }
        if (posed) { BuriedWatch(s.obj, s.id, known ? p.mesh : "?", good, now); }
        s = Asleep{};
    }
}
}  // namespace

// ---- TEST 6 H2: A PILE IS WOKEN BY THE PLAYER ONLY (propopen_logic.h has the rules) ----
// Frozen props near the player are measured once against their frozen neighbours with their PLAIN boxes (the index's bounds). 50 mm or deeper = a pile;
// the member's placed pose is kept. Every update each member near the player is asked if its physics runs: woken with nothing of the player's on it, it is
// put back where it was placed, at rest (PropGuardPutBack - F1's stop and place, without the anchor: the player may still take it). Woken by the player,
// it is let go, and its push-out from its neighbours is held to 1.5 m/s for 3 s while no hand holds it. Woken props are watched 10 s for being BURIED.
namespace {
struct PileRec {
    void* obj = nullptr; int id = -1;
    char mesh[48] = {};
    float placed[12] = {};
    popen::Box box;
    bool member = false, running = false, outSaid = false;
    void* nb[popen::kPileNb] = {}; int nbN = 0;
    float deepest = 0.0f; char deepMesh[48] = {};
    ULONGLONG seenMs = 0, wokeMs = 0;
    int kept = 0;
    popen::Fight fight;       // H2b
    bool gaveUp = false;      // put back kFightBacks times and woken again: it settles, held calm
    int pin = 0, pinWas = 0;  // PL2 (physics_joint_spike): the fixed joint that holds it; one that is on its way out, to be stopped after it
    ULONGLONG pinMs = 0, calmMs = 0, freeMs = 0;
    float pinOff = 0.0f, freeAt[3] = {};
};
PileRec g_pile[96];
unsigned g_pileLines = 0, g_pileKept = 0, g_pileFound = 0;
bool PileLine() { if (g_pileLines >= 400) { return false; } ++g_pileLines; return true; }

PileRec* PileFind(const void* obj)
{
    for (PileRec& r : g_pile) { if (obj && r.obj == obj) { return &r; } }
    return nullptr;
}
bool PileIsNb(const PileRec& r, const void* o)
{
    for (int i = 0; i < r.nbN; ++i) { if (r.nb[i] == o) { return true; } }
    return false;
}
void PileAddNb(PileRec& r, void* o, float d, const char* mesh)
{
    if (!PileIsNb(r, o) && r.nbN < popen::kPileNb) { r.nb[r.nbN++] = o; }
    if (d > r.deepest) { r.deepest = d; std::snprintf(r.deepMesh, sizeof(r.deepMesh), "%s", mesh); }
}
bool PlainOf(void* obj, const PropHit& p, popen::Box* b)
{
    float W[12], I[12];
    V3 scale, at;
    Q q;
    if (!Frame(obj, W, I, &scale, &q, &at)) { return false; }
    *b = PlainBox(p, W, scale, q);
    return true;
}
// A world piece of a pile kept by everybody who asks: a member woken by the pile guard's own return is no wake.
bool PileKeptJust(const void* obj)
{
    const PileRec* r = PileFind(obj);
    return r && r->wokeMs && GetTickCount64() - r->wokeMs < 100 && !r->running;
}

// Every 200 ms: the frozen props near the player that are not known yet are measured against all frozen ones near.
void PileScan(const float at[3], ULONGLONG now)
{
    COSTP("pile scan");
    static PropHit hits[64];
    static popen::Box box[64];
    static bool boxOk[64];
    const int n = PropIndexNear(at, popen::kPileNearM, propidx::kFrozen, hits, 64);
    int fresh[64], nf = 0;
    for (int i = 0; i < n; ++i) {
        boxOk[i] = hits[i].obj && !hits[i].anchored && hits[i].movable && !(hits[i].kind & propidx::kWeapon) && PlainOf(hits[i].obj, hits[i], &box[i]);
        if (!boxOk[i]) { continue; }
        PileRec* r = PileFind(hits[i].obj);
        if (r && r->id != hits[i].id) { *r = PileRec{}; r = nullptr; }
        if (r) { r->seenMs = now; continue; }
        PileRec* slot = nullptr;
        for (PileRec& x : g_pile) { if (!x.obj) { slot = &x; break; } }
        if (!slot) {   // the one not seen the longest, never a member the player woke lately
            for (PileRec& x : g_pile) { if (!x.pin && !x.pinWas && (!x.running || now - x.wokeMs > popen::kBuriedWatchMs) && (!slot || x.seenMs < slot->seenMs)) { slot = &x; } }
        }
        if (!slot || now - slot->seenMs < 1000) { continue; }   // full of props seen this second: asked again at the next look
        *slot = PileRec{};
        if (!PropGuardPose(hits[i].obj, slot->placed)) { continue; }
        slot->obj = hits[i].obj;
        slot->id = hits[i].id;
        slot->box = box[i];
        slot->seenMs = now;
        std::snprintf(slot->mesh, sizeof(slot->mesh), "%s", hits[i].mesh);
        fresh[nf++] = i;
    }
    if (!nf) { return; }
    int newly = 0;
    float deepest = 0.0f;
    char names[200] = "";
    size_t L = 0;
    for (int f = 0; f < nf; ++f) {
        const int i = fresh[f];
        PileRec* a = PileFind(hits[i].obj);
        for (int k = 0; k < n && a; ++k) {
            if (k == i || !boxOk[k]) { continue; }
            const float d = popen::Depth(box[i], box[k]);
            if (d < popen::kPileM) { continue; }
            PileRec* b = PileFind(hits[k].obj);
            if (!b) { continue; }
            for (PileRec* x : { a, b }) {
                if (x->member) { continue; }
                x->member = true;
                ++newly;
                ++g_pileFound;
                if (L + 40 < sizeof(names)) {
                    const int w = std::snprintf(names + L, sizeof(names) - L, "%s%s", L ? ", " : "", x->mesh);
                    if (w > 0) { L += static_cast<size_t>(w); }
                }
            }
            PileAddNb(*a, b->obj, d, b->mesh);
            PileAddNb(*b, a->obj, d, a->mesh);
            deepest = std::fmax(deepest, d);
        }
    }
    if (newly && PileLine()) {
        LOG("[PILE] FOUND %d props standing in each other: %s%s (deepest %.0f mm) | pile_guard %s - %u members known", newly, names, L + 40 >= sizeof(names) ? ", ..." : "",
            deepest * 1000.0f, PileGuard ? "ON: only the player wakes them" : "OFF: logged only", g_pileFound);
    }
}

// ---- buried ----
struct Bur { void* obj = nullptr; int id = -1; char mesh[48] = {}; ULONGLONG since = 0, lastMs = 0; float good[12] = {}; V3 lastC; bool lastOk = false, heldSaid = false; };
Bur g_bur[8];
unsigned g_burLines = 0;
void BuriedWatch(void* obj, int id, const char* mesh, const float good[12], ULONGLONG now)
{
    Bur* slot = nullptr;
    for (Bur& b : g_bur) { if (b.obj == obj) { slot = &b; break; } }
    if (!slot) { for (Bur& b : g_bur) { if (!b.obj || now - b.since > popen::kBuriedWatchMs) { slot = &b; break; } } }
    if (!slot) { for (Bur& b : g_bur) { if (!slot || b.since < slot->since) { slot = &b; } } }
    *slot = Bur{};
    slot->obj = obj;
    slot->id = id;
    slot->since = now;
    std::snprintf(slot->mesh, sizeof(slot->mesh), "%s", mesh);
    std::memcpy(slot->good, good, sizeof(slot->good));
    // PG1 (test 15): the MIDDLE of its box in that pose, as BuriedTick measures it. It was the pose's origin, which lies at the foot of a crate: the first
    // look then saw every standing crate "go through the level" by half its height (0.54 m in 0 ms) and put it back.
    PropHit p;
    slot->lastOk = PropIndexGet(obj, &p);
    if (slot->lastOk) { slot->lastC = popen::MiddleAt(good, p.lmn, p.lmx); }
}
// The first hit of the LEVEL (owner null) on from -> to, through the props, people and itself on the way (at most 4 of them). <= 1 m.
bool LevelRay(uintptr_t player, V3 from, V3 to, V3* hit)
{
    for (int k = 0; k < 4; ++k) {
        const float f[3] = { from.x, from.y, from.z }, t[3] = { to.x, to.y, to.z };
        float h[3], nr[3];
        void* own = nullptr;
        if (!PhysWorldRayOwner(player, f, t, h, nr, &own)) { return false; }
        if (!own) { *hit = { h[0], h[1], h[2] }; return true; }
        const V3 d = heavy::Sub(to, from);
        const float l = heavy::Len(d);
        if (l < 1e-3f) { return false; }
        from = heavy::Add(V3{ h[0], h[1], h[2] }, heavy::Mul(d, 0.01f / l));
        if (heavy::Len(heavy::Sub(to, from)) < 0.01f) { return false; }
    }
    return false;
}
void BuriedTick(uintptr_t player, ULONGLONG now)
{
    COSTP("prop shapes: buried");   // PO2
    static ULONGLONG s_at = 0;
    if (now - s_at < popen::kBuriedEveryMs) { return; }
    s_at = now;
    for (Bur& b : g_bur) {
        if (!b.obj) { continue; }
        if (now - b.since > popen::kBuriedWatchMs || !BodyGrabObjectAlive(b.obj, b.id)) { b = Bur{}; continue; }
        PropHit p;
        popen::Box box;
        float W[12];
        if (!PropIndexGet(b.obj, &p) || !PlainOf(b.obj, p, &box) || !PropGuardPose(b.obj, W)) { continue; }
        const V3 c = box.c;
        char what[128] = "";
        V3 h;
        if (!b.lastOk) { b.lastC = c; b.lastOk = true; }   // its box was not known at the wake: this look is the first
        const V3 moved = heavy::Sub(c, b.lastC);
        if (heavy::Len(moved) > 0.02f) {   // through the level since the last look: both ways (a ray that starts in a wall does not see it), 1 m a piece
            const float l = heavy::Len(moved);
            const int parts = static_cast<int>(l / 0.95f) + 1;
            for (int i = 0; i < parts && !what[0] && parts <= 4; ++i) {
                const V3 s = heavy::Add(b.lastC, heavy::Mul(moved, static_cast<float>(i) / parts)), e = heavy::Add(b.lastC, heavy::Mul(moved, static_cast<float>(i + 1) / parts));
                if (LevelRay(player, s, e, &h) || LevelRay(player, e, s, &h)) {
                    std::snprintf(what, sizeof(what), "it went through the level at %.2f %.2f %.2f (%.2f m in %llu ms)", h.x, h.y, h.z, l, static_cast<unsigned long long>(now - (b.lastMs ? b.lastMs : b.since)));
                }
            }
        }
        if (!what[0]) {   // in the floor: the level under its middle, and its plain box's lowest point
            const float drop = std::fmin(0.98f, c.y - popen::Lowest(box) + 0.4f);
            if (LevelRay(player, c, { c.x, c.y - drop, c.z }, &h) && popen::Buried(box, true, h.y)) {
                std::snprintf(what, sizeof(what), "%.2f m under the floor (the floor at %.2f, its lowest point %.2f)", popen::UnderFloor(box, h.y), h.y, popen::Lowest(box));
            }
        }
        if (!what[0]) {
            std::memcpy(b.good, W, sizeof(b.good));
            b.lastC = c;
            b.lastMs = now;
            continue;
        }
        const float away = heavy::Len(heavy::Sub(c, popen::MiddleAt(b.good, p.lmn, p.lmx)));
        if (PhysWorldHoldingObject(b.obj) || HoldTaken(b.obj)) {
            if (!b.heldSaid && g_burLines < 100) { ++g_burLines; LOG("[PILE] BURIED '%s' %p: %s - a hand holds it: left to the hand", b.mesh, b.obj, what); }
            b.heldSaid = true;
            continue;
        }
        if (!PileGuard) {
            if (g_burLines < 100) { ++g_burLines; LOG("[PILE] BURIED '%s' %p: %s - pile_guard is off: left there", b.mesh, b.obj, what); }
            b = Bur{};
            continue;
        }
        const bool ok = PropGuardPutBack(b.obj, b.id, b.good);
        if (g_burLines < 100) {
            ++g_burLines;
            if (ok) { LOG("[PILE] BURIED '%s' %p: %s - put back where it was last clear, %.2f m away", b.mesh, b.obj, what, away); }
            else { LOG("[PILE] BURIED '%s' %p: %s *** could not be put back ***", b.mesh, b.obj, what); }
        }
        b = Bur{};
    }
}

// PL2: the test of the pin. [PILE] PIN tells what holding costs to make, how far it let the prop go, and whether it was free afterwards.
unsigned g_pinLines = 0;
bool PinLine() { return g_pinLines < 120 && ++g_pinLines; }
bool PinTry(PileRec& r, ULONGLONG now)
{
    if (!PhysJointSpike || r.pin || r.pinWas || !JointsReady()) { return false; }
    int n = 0;
    for (const PileRec& x : g_pile) { n += x.pin || x.pinWas; }
    float W[12];
    if (n >= popen::kPins || !PropGuardPose(r.obj, W)) { return false; }
    static const LONGLONG s_f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return q.QuadPart; }();
    LARGE_INTEGER a, b;
    QueryPerformanceCounter(&a);
    const float still[3] = {}, at[3] = { W[3], W[7], W[11] };
    PropGuardSetBodyVel(r.obj, still);
    r.pin = JointCreate(physjoint::Type::Fixed, r.obj, 0, nullptr, -1, at, physjoint::Purpose::Anchor, nullptr);
    QueryPerformanceCounter(&b);
    r.pinMs = r.calmMs = now;
    r.pinOff = 0.0f;
    // [PROBE: PILE] gate=physics_joint_spike  site=HEADSET  log-only=no
    if (PinLine()) {
        LOG("[PILE] PIN '%s' %p: %s, made in %.0f us, %d of %d", r.mesh, r.obj, r.pin ? "held by a fixed joint instead of being given up" : "*** no joint ***",
            static_cast<double>(b.QuadPart - a.QuadPart) * 1e6 / static_cast<double>(s_f), n + (r.pin ? 1 : 0), popen::kPins);
    }
    return r.pin != 0;
}
// A pinned member that runs. True = nothing else is to be done with it in this update.
bool PinWatch(PileRec& r, bool players, const float c[3], ULONGLONG now)
{
    if (r.pinWas) {   // the joint goes in JointTick; then its physics is stopped
        if (JointAlive(r.pinWas)) { return true; }
        r.pinWas = 0;
        const bool ok = PropGuardPutBack(r.obj, r.id, r.placed);
        if (PinLine()) { LOG("[PILE] PIN '%s' %p: calm again after %llu ms -> %s", r.mesh, r.obj, now - r.pinMs, ok ? "its physics stopped where it was placed, no joint" : "*** its physics would not stop: it settles ***"); }
        r.running = r.gaveUp = !ok;
        r.wokeMs = now;
        return true;
    }
    if (r.freeMs && now - r.freeMs >= 300) {
        r.freeMs = 0;
        const float d[3] = { c[0] - r.freeAt[0], c[1] - r.freeAt[1], c[2] - r.freeAt[2] };
        if (PinLine()) { LOG("[PILE] PIN '%s' %p: 300 ms after it was freed it is %.3f m away", r.mesh, r.obj, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2])); }
    }
    if (!r.pin) { return false; }
    if (!JointAlive(r.pin)) {
        if (PinLine()) { LOG("[PILE] PIN '%s' %p: *** the joint went by itself after %llu ms ***", r.mesh, r.obj, now - r.pinMs); }
        r.pin = 0;
        return false;
    }
    float W[12];
    if (PropGuardPose(r.obj, W)) {
        const float d[3] = { W[3] - r.placed[3], W[7] - r.placed[7], W[11] - r.placed[11] };
        r.pinOff = std::fmax(r.pinOff, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
    }
    for (int i = 0; i < r.nbN; ++i) {
        unsigned p = 0;
        bool runs = false;
        const PileRec* o = PileFind(r.nb[i]);
        if (o && !o->pin && !o->pinWas && BodyGrabObjectAlive(o->obj, o->id) && BodyGrabPhysProbe(o->obj, &p, &runs) == 1 && runs) { r.calmMs = now; break; }
    }
    const popen::Pin what = popen::PinStep(PhysJointSpike, players, now - r.calmMs);
    if (what == popen::Pin::Hold) { return true; }
    if (PinLine()) {
        float f[3], n = -1.0f;
        if (!JointForce(r.pin, f, &n)) { n = -1.0f; }
        LOG("[PILE] PIN '%s' %p: held %llu ms, never more than %.3f m from its place, %.0f N on it now -> %s", r.mesh, r.obj, now - r.pinMs, r.pinOff, n,
            what == popen::Pin::Freeze ? "nothing runs beside it" : players ? "FREED: the player has it" : "FREED: the switch is off");
    }
    JointEnd(r.pin);
    if (what == popen::Pin::Freeze) { r.pinWas = r.pin; r.pin = 0; return true; }
    r.pin = 0;
    r.freeMs = now;
    for (int k = 0; k < 3; ++k) { r.freeAt[k] = c[k]; }
    return false;   // gaveUp goes on: the player's touch ends the settling below
}

// Every update: the members near the player. What woke one, and what is done with it.
void PileWatch(uintptr_t player, const float at[3], ULONGLONG now)
{
    COSTP("pile watch");
    void* const held[2] = { BodyGrabHeldObject(0, nullptr), BodyGrabHeldObject(1, nullptr) };
    for (PileRec& r : g_pile) {
        if (!r.obj || !r.member || (now - r.seenMs > 2000 && !r.running)) { continue; }   // what the last looks found near, and the player's ones until they rest
        if (!BodyGrabObjectAlive(r.obj, r.id)) { r = PileRec{}; continue; }
        unsigned pend = 0;
        bool runs = false;
        if (BodyGrabPhysProbe(r.obj, &pend, &runs) != 1) { continue; }
        if (!runs) {
            if (r.running) { r = PileRec{}; }   // the player's one has come to rest: measured again where it lies now
            continue;
        }
        float c[3], v[3];
        const bool vel = BodyGrabBodyVel(r.obj, 0, c, v);
        if (r.running && vel && (r.pin || r.pinWas || r.freeMs)) {   // PL2
            const bool players = PhysWorldHoldingObject(r.obj) || HoldTaken(r.obj) || PropKickedJust(r.obj) || HeavyPropPressed(r.obj) ||
                                 (PropGuardTouchedWithin(r.obj, popen::kPileTouchMs) & propguard::kPlayersOwn);
            if (PinWatch(r, players, c, now)) { continue; }
        }
        if (r.running) {   // the player woke it: its push-out out of the pile held, while no hand has it
            if (!vel || now - r.wokeMs > (r.gaveUp ? popen::kSettleMs : popen::kPileOutMs) || PhysWorldHoldingObject(r.obj) || HoldTaken(r.obj)) { continue; }
            if (r.gaveUp && (PropKickedJust(r.obj) || HeavyPropPressed(r.obj) || (PropGuardTouchedWithin(r.obj, popen::kPileTouchMs) & propguard::kPlayersOwn))) {
                if (PileLine()) { LOG("[PILE] TAKEN '%s' %p: the player has it now - the settling is over, nothing holds it", r.mesh, r.obj); }
                r.gaveUp = false;
                r.wokeMs = now - popen::kPileOutMs - 1;   // and no push-out cap after it: it goes as the player sends it
                continue;
            }
            const V3 vv = { v[0], v[1], v[2] }, to = r.gaveUp ? popen::Settle(vv, false) : popen::PileOut(vv);
            if (heavy::Len(heavy::Sub(to, vv)) <= 0.05f) { continue; }
            const float t[3] = { to.x, to.y, to.z };
            const bool ok = PropGuardSetBodyVel(r.obj, t);
            if (!r.outSaid && !r.gaveUp && PileLine()) {
                r.outSaid = true;
                LOG("[PILE] OUT '%s' %p: the player woke it in its pile - its push-out held to %.1f m/s (%.1f m/s -> %.1f, the body's setter %s)", r.mesh, r.obj, popen::kPileOutMps,
                    heavy::Len(vv), heavy::Len(to), ok ? "ok" : "FAILED");
            }
            continue;
        }
        // a wake: who did it
        popen::WokeBy w;
        char wrote[160];
        w.wrote = PropGuardTouchedWithin(r.obj, popen::kPileTouchMs, wrote, sizeof(wrote));
        const unsigned others = w.wrote & ~propguard::kPlayersOwn;   // the player's body, a ride on a zombie: told, but no player's wake
        w.wrote &= propguard::kPlayersOwn;
        w.held = PhysWorldHoldingObject(r.obj) || HoldTaken(r.obj) || held[0] == r.obj || held[1] == r.obj;
        w.kicked = PropKickedJust(r.obj);
        w.pushed = HeavyPropPressed(r.obj);
        w.worn = HeadWorn(r.obj);
        w.stuck = ImpaleHolds(r.obj) || StabStickHolds(r.obj);
        char by[560] = "";
        size_t L = 0;
        const auto say = [&](const char* fmt, auto... a) {
            if (L + 8 >= sizeof(by)) { return; }
            const int k = std::snprintf(by + L, sizeof(by) - L, fmt, a...);
            if (k > 0) { L = std::min(sizeof(by) - 1, L + static_cast<size_t>(k)); }
        };
        if (w.wrote || others) { say("%s%s%s", L ? ", " : "", wrote, others && !w.wrote ? " (not the player's hands)" : ""); }
        if (w.held) { say("%sa hand holds it", L ? ", " : ""); }
        if (w.kicked) { say("%sa kick", L ? ", " : ""); }
        if (w.pushed) { say("%sthe player pushes it", L ? ", " : ""); }
        if (w.worn) { say("%sit is worn", L ? ", " : ""); }
        if (w.stuck) { say("%ssomething is stuck in it", L ? ", " : ""); }
        Touched t[8];
        const int nt = PropTouches(r.obj, 0, t, 8);
        for (int i = 0; i < nt; ++i) {
            if (!t[i].obj) { say("%sthe level (%d contacts)", L ? ", " : "", t[i].contacts); continue; }
            float tc[3], tv[3];
            const float sp = BodyGrabBodyVel(t[i].obj, 0, tc, tv) ? std::sqrt(tv[0] * tv[0] + tv[1] * tv[1] + tv[2] * tv[2]) : 0.0f;
            if (t[i].obj == held[0] || t[i].obj == held[1] || PhysWorldHoldingObject(t[i].obj) || HoldTaken(t[i].obj)) { w.playersThing = true; say("%s'%s' in the player's hand", L ? ", " : "", t[i].mesh); continue; }
            const bool nb = PileIsNb(r, t[i].obj);
            const bool players = !nb && sp > 0.3f && (PropGuardTouchedWithin(t[i].obj, 2000) & propguard::kPlayersOwn) != 0;   // thrown, kicked or shoved by the player, and not of this pile
            if (players) { w.playersThing = true; }
            say("%s'%s'%s at %.1f m/s%s", L ? ", " : "", t[i].mesh, nb ? " (a neighbour in its pile)" : "", sp, players ? " (the player sent it)" : "");
        }
        void* ais[4];
        const int na = vel ? BodyGrabAisNear(c, 1.2f, ais, 4) : 0;
        if (na > 0) { say("%s%d zombie%s within 1.2 m", L ? ", " : "", na, na == 1 ? "" : "s"); }
        if (vel && PropGuardBlastNear(c, 1500)) { say("%sa blast", L ? ", " : ""); }
        float P[12];
        const float pd = LidObjWorld(reinterpret_cast<void*>(player), P) && vel ? std::sqrt((P[3] - c[0]) * (P[3] - c[0]) + (P[11] - c[2]) * (P[11] - c[2])) : -1.0f;
        // PG1: a wake nobody is seen at - what is awake beside it? The game wakes a frozen body that an awake one touches. Asked of the object itself: the
        // index may still have a thing as frozen that woke this moment. Props outside the pile and out of WakeWatch's reach are found here too.
        if (vel && !L) {
            PropHit near_[12], me;
            const bool box = PropIndexGet(r.obj, &me);
            const int nn = PropIndexNear(c, 1.5f, propidx::kAnyPhys, near_, 12);
            int told = 0;
            for (int i = 0; i < nn && told < 2; ++i) {
                unsigned p2 = 0;
                bool runs2 = false;
                if (!near_[i].obj || near_[i].obj == r.obj || !box || BodyGrabPhysProbe(near_[i].obj, &p2, &runs2) != 1 || !runs2) { continue; }
                const float gap = popen::BoxGap(me.wmn, me.wmx, near_[i].wmn, near_[i].wmx);
                if (gap > popen::kBesideM) { continue; }
                float nc[3], nv[3];
                const float sp = BodyGrabBodyVel(near_[i].obj, 0, nc, nv) ? std::sqrt(nv[0] * nv[0] + nv[1] * nv[1] + nv[2] * nv[2]) : -1.0f;
                say("%sAWAKE BESIDE IT '%s' %p at %.1f m/s, %.0f mm off", L ? ", " : "", near_[i].mesh, near_[i].obj, sp, gap * 1000.0f);
                ++told;
            }
        }
        if (!L) { say("nothing seen (no touch, no zombie, no blast, nothing awake beside it)"); }
        const bool keep = popen::PileKeeps(PileGuard, w);
        static int s_woke = 0;
        static propidx::Once<128> s_keptOf, s_upOf;
        const bool first = keep && s_keptOf.First(r.obj, r.id);
        if (popen::WokeTold(keep, r.kept, first, s_woke)) {
            ++s_woke;
            LOG("[PILE] WOKE '%s' %p by: %s | the player %.1f m away, %.0f mm in '%s' -> %s", r.mesh, r.obj, by, pd, r.deepest * 1000.0f, r.deepMesh,
                keep ? "not the player's" : popen::ByPlayer(w) ? "the player's: let go" : "pile_guard is off: let go");
        }
        r.wokeMs = now;
        if (!keep) {
            r.running = true;
            r.outSaid = false;
            BuriedWatch(r.obj, r.id, r.mesh, r.placed, now);
            continue;
        }
        if (!popen::PutBackAgain(r.fight, now)) {   // H2b: something awake wakes it each step - it would never end
            if (s_upOf.First(r.obj, r.id) && PileLine()) {
                LOG("[PILE] GAVE UP '%s' %p: put back %d times in %llu ms and woken again each time - left to settle, held to %.1f m/s sideways and up until it rests or the player takes it",
                    r.mesh, r.obj, r.fight.backs, now - r.fight.first, popen::kCalmMps);
            }
            r.running = r.gaveUp = true;
            PinTry(r, now);   // PL2: a test, with physics_joint_spike only
            BuriedWatch(r.obj, r.id, r.mesh, r.placed, now);
            continue;
        }
        const bool ok = PropGuardPutBack(r.obj, r.id, r.placed);
        ++r.kept;
        ++g_pileKept;
        if ((!ok || popen::KeptTold(r.kept, first)) && PileLine()) {
            if (ok) {
                LOG("[PILE] KEPT '%s' %p: woke with nothing of the player's on it, %.0f mm in '%s' - put back where it was placed (#%d for it, %u in all)", r.mesh, r.obj, r.deepest * 1000.0f,
                    r.deepMesh, r.kept, g_pileKept);
            } else {
                LOG("[PILE] *** '%s' %p woke with nothing of the player's on it and could not be put back: its physics would not stop - let go ***", r.mesh, r.obj);
            }
        }
        if (!ok) { r.running = true; BuriedWatch(r.obj, r.id, r.mesh, r.placed, now); }
    }
    (void)at;
}
}  // namespace

namespace { void FitPass(uintptr_t player, ULONGLONG now); }
void PropOpenTick(uintptr_t player)
{
    COSTP("prop shapes (all of it)");
    static ULONGLONG s_at = 0;
    const ULONGLONG now = GetTickCount64();
    if (!player) { g_here.player = 0; }
    if (player) { Cost(now); CalmTick(now); }
    float W0[12];
    if (player && LidObjWorld(reinterpret_cast<void*>(player), W0)) {   // test 6 H2: the pile before the shapes - a member put back is no wake for them
        const float at0[3] = { W0[3], W0[7] + 0.8f, W0[11] };
        static ULONGLONG s_scan = 0;
        static bool s_said = false;
        if (!s_said) { s_said = true; LOG("[PILE] READY - pile_guard %s: frozen props %.0f mm or deeper in each other are a pile, woken by the player only; woken props are watched %u s for being buried", PileGuard ? "ON" : "OFF (logged only)", popen::kPileM * 1000.0f, popen::kBuriedWatchMs / 1000); }
        if (now - s_scan >= 200 && PhysBudgetMayRun(kScanPile)) { s_scan = now; PileScan(at0, now); }   // PO3: waits while the update is over budget
        PileWatch(player, at0, now);
        BuriedTick(player, now);
    }
    if (player && (PropOpenReal || PropShapeFit) && g_faults < 2 && Ready() && LidObjWorld(reinterpret_cast<void*>(player), W0)) {
        const float at0[3] = { W0[3], W0[7] + 0.8f, W0[11] };
        WakeWatch(at0, now);
    }
    if (!player || now - s_at < 200 || !PhysBudgetMayRun(kScanFit)) { return; }   // PO3: waits while the update is over budget
    s_at = now;
    FitPass(player, now);
}
namespace {
// PO2: the five-a-second pass on its own counter
void FitPass(uintptr_t player, ULONGLONG now)
{
    COSTP("prop shapes: fit pass (5 a second)");
    for (Met& m : g_met) { if (m.obj && !BodyGrabObjectAlive(m.obj, m.id)) { m = Met{}; } }
    float P[12];
    if (!PropBoxLimit) { for (Met& m : g_met) { if (m.plain && BodyGrabBodyPtr(m.obj, 0) == m.body) { Fitted(m, true); } } }
    if ((!PropOpenReal && !PropShapeFit) || !LidObjWorld(reinterpret_cast<void*>(player), P)) { return; }
    const float at[3] = { P[3], P[7] + 0.8f, P[11] };
    g_here = { { at[0], at[1], at[2] }, player };
    PropHit hits[64];   // the index gives no more
    const int n = PropIndexNear(at, popen::kFitM, propidx::kRunning, hits, 64);
    MakeRoom(at, player, now, 0, 0.0f);   // what has got far
    bool asked = false;                   // one prop an update looks for room
    int tries = 2;   // a new one costs some engine calls: two an update at most
    popen::Used<void (*)(int*, int*)> used(InUse);
    popen::Rank rank[64] = {};
    bool want_[64] = {};
    for (int i = 0; i < n; ++i) {
        want_[i] = hits[i].obj && !hits[i].anchored && Wanted(hits[i].mesh);
        if (!want_[i]) { continue; }
        Met* m = Find(hits[i].obj);
        const bool fitted = m && !m->plain && m->body == BodyGrabBodyPtr(hits[i].obj, 0);
        if (popen::PassRanks(fitted, PropBoxLimit)) { rank[i] = RankIs(hits[i], now); }
        if (fitted) { Told(*m, now); want_[i] = false; }
    }
    for (int r = static_cast<int>(popen::Rank::Mine); r >= 0; --r) {   // B1: the player's first, small pieces last; of one rank the nearest
        for (int i = 0; i < n; ++i) {
            if (!want_[i] || static_cast<int>(rank[i]) != r) { continue; }
            Met* m = Find(hits[i].obj);
            const bool known = m && m->body == BodyGrabBodyPtr(hits[i].obj, 0);
            if (tries <= 0 || asked || (!known && rank[i] != popen::Rank::Mine && used.Slots() >= popen::kSlots)) { continue; }   // no record to be had
            float c[3], v[3];
            if (PropBoxLimit && !PhysWorldHoldingObject(hits[i].obj)) {
                if (!BodyGrabBodyVel(hits[i].obj, 0, c, v) || v[0] * v[0] + v[1] * v[1] + v[2] * v[2] > 0.04f) { continue; }   // only at rest, as PropOpenNow
                popen::Box b[popen::kMaxBoxes];
                const popen::Container* is = nullptr;
                const int want = known ? m->n : popen::Fit(hits[i].mesh, hits[i].lmn[1], b, &is);
                if (!Asks(hits[i], rank[i], want, known, used.Slots(), used.Boxes())) { continue; }
                if (!MakeRoom(at, player, now, want, heavy::Len(V3{ c[0] - at[0], c[1] - at[1], c[2] - at[2] }), rank[i])) { asked = true; continue; }
            }
            --tries;
            OpenNow(hits[i].obj, rank[i]);
            used.Changed();
        }
    }
    OrderLine(now);
}
}  // namespace

}  // namespace dlvr
