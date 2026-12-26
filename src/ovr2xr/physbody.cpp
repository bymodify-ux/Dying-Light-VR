// physbody.cpp - the body's layers in game (physbody.h): BodySkinRead (shared by the [BODYMAP] probe and B2's attach) and the probe.
//   SKIN    IModelObject::GetElementExtentsLocal(element) - the element's box (min / max, element frame: read from gamedll +ECF3A6,
//           where the arrow stick takes its centre the same way). Test 35: the flesh (the hitboxes are 3-6 cm fatter).
//   BONE    IModelObject::GetElementWorldMatrix(element).
//   BODY    the ragdoll bodies (bodygrab's BodyGrabBodyPtr) - IPhBody::GetPosition / GetMass. Body i drives script bone i on a WHOLE
//           ragdoll (test 35: 14 of 14); a DISMEMBERED one (b1.1) keeps its other bodies in order: matched by mass, ties (left /
//           right) by which bone each body sits nearest.
//   HITBOX  the geoms on each body (bodygrab's BodyGrabRagdollHitboxes) - the probe only.
// b1.1 (test 35): every RTTI read first checks the pointer is a real object (its vftable and type info inside the game's or the
// engine's image) - 17 caught faults came from reading module slots that held floats; the AI's class is read once per AI and cached.
// Every engine call: a named export resolved once, SEH-guarded; a fault turns the reads off for the session, with a line. Nothing here
// writes to the game.
#include "physbody.h"
#include "physworld.h"   // PO4b: PhysAisNearShared
#include "costp.h"   // PERF-P

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bodygrab.h"
#include "bodymap_logic.h"
#include "rttibase_logic.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {
const char* const kExpElemId = "?GetElementID@IModelObject@@QEBAHPEBD@Z";                                 // +142720
const char* const kExpElemOrBoneId = "?GetElementOrBoneElementID@IModelObject@@QEBAHPEBD@Z";              // +142770
const char* const kExpElemMtx = "?GetElementWorldMatrix@IModelObject@@QEBAAEBVmtx34@@H@Z";                // +142E90
const char* const kExpElemExtLocal = "?GetElementExtentsLocal@IModelObject@@QEBA?AVextents@@H@Z";         // +1424F0
const char* const kExpBoneIdOf = "?GetBoneIDFromMeshElem@IModelObject@@QEBAEH@Z";                         // +143D20
const char* const kExpBodyPos = "?GetPosition@IPhBody@@QEBAAEBVvec3@@XZ";                                 // +3069C0
const char* const kExpBodyMass = "?GetMass@IPhBody@@QEBAMXZ";                                             // +306920

using ElemIdFn = int (*)(void*, const char*);
using ElemMtxFn = const float* (*)(void*, int);
using ElemExtFn = void* (*)(void*, float*, int);   // returns by value: the hidden result pointer comes after `this`
using BoneIdFn = unsigned char (*)(void*, int);
using BodyPosFn = const float* (*)(void*);
using BodyMassFn = float (*)(void*);

struct Api {
    ElemIdFn elemId, elemOrBoneId;
    ElemMtxFn elemMtx;
    ElemExtFn elemExt;
    BoneIdFn boneId;
    BodyPosFn bodyPos;
    BodyMassFn bodyMass;
} g_api;
int g_state = 0;   // 0 unresolved, 1 ready, -1 off for the session

struct Range { uintptr_t lo, hi; };
Range g_img[2] = {};   // gamedll, engine: where vftables and RTTI live

void Off(const char* why)
{
    if (g_state < 0) { return; }
    g_state = -1;
    LOG("[BODYMAP] *** body reads OFF for the session (the probe and the attach record): %s ***", why);
}
void ImageRange(const char* name, Range* r)
{
    const HMODULE h = GetModuleHandleA(name);
    if (!h) { return; }
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(h);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(reinterpret_cast<const char*>(h) + dos->e_lfanew);
    r->lo = reinterpret_cast<uintptr_t>(h);
    r->hi = r->lo + nt->OptionalHeader.SizeOfImage;
}
bool InImage(uintptr_t a)
{
    for (const Range& r : g_img) { if (r.lo && a >= r.lo && a < r.hi) { return true; } }
    return false;
}
bool Resolve()
{
    if (g_state) { return g_state > 0; }
    const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    if (!en) { Off("engine_x64_rwdi.dll is not loaded"); return false; }
    ImageRange("gamedll_x64_rwdi.dll", &g_img[0]);
    ImageRange("engine_x64_rwdi.dll", &g_img[1]);
    auto get = [&](const char* n) { return reinterpret_cast<void*>(GetProcAddress(en, n)); };
    g_api.elemId = reinterpret_cast<ElemIdFn>(get(kExpElemId));
    g_api.elemOrBoneId = reinterpret_cast<ElemIdFn>(get(kExpElemOrBoneId));
    g_api.elemMtx = reinterpret_cast<ElemMtxFn>(get(kExpElemMtx));
    g_api.elemExt = reinterpret_cast<ElemExtFn>(get(kExpElemExtLocal));
    g_api.boneId = reinterpret_cast<BoneIdFn>(get(kExpBoneIdOf));
    g_api.bodyPos = reinterpret_cast<BodyPosFn>(get(kExpBodyPos));
    g_api.bodyMass = reinterpret_cast<BodyMassFn>(get(kExpBodyMass));
    const char* missing = !g_api.elemId ? kExpElemId : !g_api.elemOrBoneId ? kExpElemOrBoneId : !g_api.elemMtx ? kExpElemMtx
                        : !g_api.elemExt ? kExpElemExtLocal : !g_api.boneId ? kExpBoneIdOf : !g_api.bodyPos ? kExpBodyPos
                        : !g_api.bodyMass ? kExpBodyMass : nullptr;
    if (missing) {
        char b[200];
        std::snprintf(b, sizeof(b), "export %s missing", missing);
        Off(b);
        return false;
    }
    if (!g_img[0].lo || !g_img[1].lo) { Off("the game / engine image range is unreadable"); return false; }
    g_state = 1;
    LOG("[BODYMAP] READY - 7 engine exports resolved (element id / matrix / extents / bone id, body position / mass); the skin box is "
        "the grab / stab surface (B2); [BODYMAP] tables %s", PhysBodyMap ? "ON (physics_bodymap)" : "off");
    return true;
}

// ---- SEH-guarded engine reads (no C++ objects with destructors in these frames) ----
bool SafeElemId(void* model, const char* name, int* out)
{
    __try {
        int e = g_api.elemId(model, name);
        if (e < 0) { e = g_api.elemOrBoneId(model, name); }
        *out = e;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeElemMtx(void* model, int e, bodymap::Mtx34* m)
{
    __try {
        const float* p = g_api.elemMtx(model, e);
        if (!p) { return false; }
        for (int i = 0; i < 12; ++i) { m->m[i] = p[i]; }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeElemExt(void* model, int e, float box[6])
{
    __try {
        float tmp[8] = {};   // 24 bytes written; 8 floats of room
        g_api.elemExt(model, tmp, e);
        for (int i = 0; i < 6; ++i) { box[i] = tmp[i]; }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeBoneId(void* model, int e, int* id)
{
    __try { *id = g_api.boneId(model, e); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeBody(void* body, float pos[3], float* mass)
{
    __try {
        const float* p = g_api.bodyPos(body);
        if (!p) { return false; }
        pos[0] = p[0]; pos[1] = p[1]; pos[2] = p[2];
        *mass = g_api.bodyMass(body);
        return std::isfinite(pos[0]) && std::isfinite(pos[1]) && std::isfinite(pos[2]) && std::isfinite(*mass);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool PlausiblePtr(uintptr_t p) { return p >= 0x10000 && p < 0x00007FFFFFFFFFF0ull && (p & 7) == 0; }
bool SafeReadPtr(uintptr_t a, uintptr_t* v)
{
    __try { *v = *reinterpret_cast<const uintptr_t*>(a); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { *v = 0; return false; }
}
// The RTTI class of a REAL object only: obj a plausible pointer, its vftable and its COL inside the game / engine image.
bool SafeRtti(uintptr_t obj, char* out, size_t n)
{
    out[0] = 0;
    uintptr_t vt = 0, col = 0;
    if (!PlausiblePtr(obj) || !SafeReadPtr(obj, &vt) || !InImage(vt) || !SafeReadPtr(vt - 8, &col) || !InImage(col)) { return false; }
    __try {
        if (*reinterpret_cast<const uint32_t*>(col) != 1) { return false; }
        const uint32_t td = *reinterpret_cast<const uint32_t*>(col + 12), self = *reinterpret_cast<const uint32_t*>(col + 20);
        const uintptr_t base = col - self;
        if (!InImage(base + td)) { return false; }
        const char* name = reinterpret_cast<const char*>(base + td + 16);
        if (std::strncmp(name, ".?AV", 4) != 0) { return false; }
        size_t i = 0;
        for (const char* p = name + 4; *p && *p != '@' && i + 1 < n; ++p) { out[i++] = *p; }
        out[i] = 0;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { out[0] = 0; return false; }
}
// The AI's logic-module class ("ZombieLogicModule"): physdmg's walk (entity = AI + 0x10 .., modules[] at +0xC10), any slot whose RTTI
// name ends in LogicModule. Cached per AI (the walk is ~300 guarded reads). "" = not found (cached too).
struct ClassMemo { const void* ai; int id; char cls[96]; };
ClassMemo g_cls[64];
int g_clsNext = 0;
void LogicClassOf(void* ai, int id, char* out, size_t n)
{
    for (const ClassMemo& c : g_cls) {
        if (c.ai == ai && c.id == id) { strncpy_s(out, n, c.cls, _TRUNCATE); return; }
    }
    out[0] = 0;
    static const int kOffs[] = { 0x10, 0x28, 0x0, 0x18, 0x20, 0x8 };
    for (int off : kOffs) {
        const uintptr_t e = reinterpret_cast<uintptr_t>(ai) + static_cast<uintptr_t>(off);
        for (int slot = 0; slot < 48 && !out[0]; ++slot) {
            uintptr_t m = 0;
            char cls[96];
            if (!SafeReadPtr(e + 0xC10 + static_cast<uintptr_t>(slot) * 8, &m) || !SafeRtti(m, cls, sizeof(cls))) { continue; }
            const size_t L = std::strlen(cls), suf = std::strlen("LogicModule");
            if (L > suf && std::strcmp(cls + L - suf, "LogicModule") == 0) { strncpy_s(out, n, cls, _TRUNCATE); }
        }
        if (out[0]) { break; }
    }
    ClassMemo& c = g_cls[g_clsNext];
    g_clsNext = (g_clsNext + 1) % 64;
    c.ai = ai;
    c.id = id;
    strncpy_s(c.cls, sizeof(c.cls), out, _TRUNCATE);
}

// The archetype's bones on this model: element, matrix, skin box. False = a fault (reads turned off).
bool ReadBones(void* ai, BodySkin* s)
{
    s->nBones = skel::BoneCount(s->arch);
    if (s->nBones <= 0 || s->nBones > kSkinMaxBones) { s->nBones = 0; return true; }
    for (int i = 0; i < s->nBones; ++i) {
        const skel::Bone* b = skel::BoneAt(s->arch, i);
        s->elem[i] = -1;
        s->bone[i] = bodyattach::SkinBone{};
        if (!b) { continue; }
        if (!SafeElemId(ai, b->name, &s->elem[i])) { Off("GetElementID faulted"); return false; }
        if (s->elem[i] < 0) { continue; }
        bodyattach::SkinBone& sb = s->bone[i];
        if (!SafeElemMtx(ai, s->elem[i], &sb.m)) { continue; }
        float ext[6];
        if (!SafeElemExt(ai, s->elem[i], ext)) { Off("GetElementExtentsLocal faulted"); return false; }
        for (int k = 0; k < 3; ++k) { sb.mn[k] = ext[k]; sb.mx[k] = ext[3 + k]; }
        sb.ok = bodymap::BoxFrom(sb.mn, sb.mx).ok;
    }
    return true;
}
// Body i -> bone by geometry: each body takes the nearest skin-box centre among the bones its mass fits and no other body took.
// Returns the summed distance (m) - the partial-arm side test compares two of these.
float MapByGeometry(BodySkin* s)
{
    float sum = 0.0f;
    bool taken[kSkinMaxBones] = {};
    for (int j = 0; j < s->nBodies; ++j) {
        int best = -1;
        float bd = 1.0e30f;
        for (int i = 0; i < s->nBones; ++i) {
            if (taken[i] || !s->bone[i].ok) { continue; }
            const skel::Bone* b = skel::BoneAt(s->arch, i);
            if (!b || !skel::MassFits(s->mass[j], b->massKg)) { continue; }
            const bodymap::Box bx = bodymap::BoxFrom(s->bone[i].mn, s->bone[i].mx);
            float c[3];
            bodymap::ToWorld(s->bone[i].m, bx.c, c);
            const float d = bodymap::Dist(c, s->bodyPos[j]);
            if (d < bd) { bd = d; best = i; }
        }
        if (best >= 0) {
            taken[best] = true;
            s->boneOfBody[j] = best;
            sum += bd;
        } else {
            sum += 10.0f;   // nothing fits: a bad side / a bad map
        }
    }
    return sum;
}
}  // namespace

bool BodySkinReady() { return Resolve(); }

bool BodySkinRead(void* ai, int id, BodySkin* s)
{
    *s = BodySkin{};
    if (!ai || !Resolve()) { return false; }
    for (int i = 0; i < kSkinMaxBones; ++i) { s->boneOfBody[i] = -1; s->bodyOfBone[i] = -1; }
    s->alive = BodyGrabAiDead(ai) == 0;
    for (; s->nBodies < kSkinMaxBones; ++s->nBodies) {
        void* b = BodyGrabBodyPtr(ai, s->nBodies);
        if (!b) { break; }
        s->body[s->nBodies] = b;
        float m = 0.0f;
        if (!SafeBody(b, s->bodyPos[s->nBodies], &m)) { m = 0.0f; }
        s->mass[s->nBodies] = m;
        s->totalKg += m > 0.0f ? m : 0.0f;
    }
    if (s->alive && s->nBodies == 1) { s->nBodies = 0; s->totalKg = 0.0f; }   // a standing AI's walk body is not a ragdoll
    LogicClassOf(ai, id, s->cls, sizeof(s->cls));
    int boneOf[kSkinMaxBones];
    bool amb = false;
    if (s->nBodies == 0) {
        s->arch = skel::ArchForClass(s->cls[0] ? s->cls : nullptr, nullptr);
        if (!ReadBones(ai, s)) { return false; }
        s->missing = s->nBones;
        return s->arch != nullptr;
    }
    // the engine's partial arm on a standing zombie (J4): 4 bodies ~10 kg - which side by geometry
    const skel::Arch* r = skel::PartialArm(0);
    if (r && s->nBodies == skel::BoneCount(r) && std::fabs(s->totalKg - r->massKg) < 4.0f) {
        BodySkin left = *s;
        s->arch = r;
        left.arch = skel::PartialArm(1);
        if (!ReadBones(ai, s) || !ReadBones(ai, &left)) { return false; }
        const float cr = MapByGeometry(s), cl = MapByGeometry(&left);
        if (cl < cr) { *s = left; }
        s->byGeometry = true;
    } else {
        s->arch = skel::ArchByBodies(s->mass, s->nBodies, boneOf, &s->missing, &amb);
        if (!s->arch) { return true; }   // nothing fits: arch null, the caller logs it
        // several 90 kg types fit the masses: the class map names the file (then its own bone order)
        const skel::ClassRow* row = s->cls[0] ? skel::ClassOf(s->cls) : nullptr;
        if (row) {
            const skel::Arch* byClass = skel::ArchByFile(row->ragdoll);
            if (byClass && byClass != s->arch && skel::MatchSubseq(byClass, s->mass, s->nBodies, boneOf) > 0) {
                s->arch = byClass;
                s->missing = skel::BoneCount(byClass) - s->nBodies;
            }
        }
        if (!ReadBones(ai, s)) { return false; }
        const int sols = skel::MatchSubseq(s->arch, s->mass, s->nBodies, boneOf);
        if (sols == 1) {
            for (int j = 0; j < s->nBodies; ++j) { s->boneOfBody[j] = boneOf[j]; }
        } else {
            MapByGeometry(s);
            s->byGeometry = true;
            for (int j = 0; j < s->nBodies; ++j) { if (s->boneOfBody[j] < 0 && sols > 0) { s->boneOfBody[j] = boneOf[j]; } }
        }
    }
    for (int j = 0; j < s->nBodies; ++j) {
        const int b = s->boneOfBody[j];
        if (b >= 0 && b < s->nBones) { s->bodyOfBone[b] = j; }
    }
    return true;
}

bool BodyClassName(void* obj, char* out, size_t n)
{
    if (!out || n == 0) { return false; }
    out[0] = 0;
    if (!obj || !Resolve()) { return false; }
    return SafeRtti(reinterpret_cast<uintptr_t>(obj), out, n);
}

// ---- PF1 / O1: the level query's list, objects of the +24 layout only (physbody.h) ----
int PhysObjectsNear(const float c[3], float r, uintptr_t* out, int max)
{
    COSTP("level list");
    static bool s_said = false;
    if (!s_said) { s_said = true; LOG("[CTLOBJ] the physics' lists are filtered by the level query itself ([OBJLIST] in the layer's log): no second look here"); }
    return BodyGrabObjectsNear(c, r, out, max);   // it looks at 512 entries and fills max with what is an object
}

// ---- B5a: the live ragdoll read (physbody.h) ----
namespace {
using PhysicsBindFn = void* (*)(void*);
using VFn0 = void* (*)(void*);
using GravFn = int (*)(void*);
PhysicsBindFn g_bind = nullptr;
GravFn g_grav = nullptr;
int g_liveState = 0;   // 0 unresolved, 1 ready, -1 missing
constexpr size_t kCtlObjOff = 24, kBindRagdollOff = 168, kRdStateOff = 0x300, kRdFlagsOff = 0xB3, kRdGate8D8 = 0x8D8, kRdGate3E4 = 0x3E4,
                 kRdBonesOff = 0x740, kRdCfgOff = 0x48, kCfgDataOff = 0x18, kDataInfluenceOff = 0xB0;
bool LiveResolve()
{
    if (g_liveState) { return g_liveState > 0; }
    const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    g_bind = en ? reinterpret_cast<PhysicsBindFn>(GetProcAddress(en, "?PhysicsBind@IControlObject@@QEAAPEAVIPhysicsBind@@XZ")) : nullptr;
    g_grav = en ? reinterpret_cast<GravFn>(GetProcAddress(en, "?GetGravityMode@IPhBody@@QEBAHXZ")) : nullptr;
    g_liveState = (g_bind && g_grav) ? 1 : -1;
    if (g_liveState < 0) { LOG("[LIVE] *** the live ragdoll read is OFF: engine export PhysicsBind / GetGravityMode missing ***"); }
    return g_liveState > 0;
}
bool SafeRagdollOf(void* ai, bool* bound, void** p)
{
    __try {
        void* bind = g_bind(static_cast<char*>(ai) + kCtlObjOff);
        *bound = bind != nullptr;
        if (!bind) { *p = nullptr; return true; }
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(bind);
        if (!InImage(vt)) { *bound = false; *p = nullptr; return true; }
        *p = reinterpret_cast<VFn0>(*reinterpret_cast<const uintptr_t*>(vt + kBindRagdollOff))(bind);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { *p = nullptr; return false; }
}
// N4: what the bind gives is the object's IPhysics base, 0x700 into the 0x990 bytes of a CODEPhysicsRagdoll (engine of 2026-11-29: +1377CF allocates it, the
// vtable at +86B090 says 700). The fields count from the START. Until 2026-12-16 they were read from the base: state, gates and influence of every [LIVE]
// line were bytes past the object's end, and 3 such reads faulted in test 46 (plugin +134E3).
uintptr_t SafeStart(void* p)
{
    __try { return rttibase::Start(reinterpret_cast<uintptr_t>(p), g_img[1].lo, g_img[1].hi); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
bool SafeRdFields(const char* p, LiveRagdoll* o)
{
    __try {
        o->state = *reinterpret_cast<const int*>(p + kRdStateOff);
        o->flags = *reinterpret_cast<const unsigned char*>(p + kRdFlagsOff);
        o->gate8D8 = *reinterpret_cast<const unsigned char*>(p + kRdGate8D8);
        o->gate3E4 = *reinterpret_cast<const unsigned char*>(p + kRdGate3E4);
        o->bones = *reinterpret_cast<const int*>(p + kRdBonesOff);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeData(const char* d, LiveRagdoll* o)
{
    __try {
        o->influence = *reinterpret_cast<const float*>(d + kDataInfluenceOff);
        o->s08 = *reinterpret_cast<const float*>(d + 0x08);
        o->s18 = *reinterpret_cast<const float*>(d + 0x18);
        o->s28 = *reinterpret_cast<const float*>(d + 0x28);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
int SafeGrav(void* body)
{
    __try { return g_grav(body); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
}  // namespace

bool BodyLiveRagdoll(void* ai, LiveRagdoll* o)
{
    if (!o) { return false; }
    *o = LiveRagdoll{};
    if (!ai || !Resolve() || !LiveResolve() || !PlausiblePtr(reinterpret_cast<uintptr_t>(ai))) { return false; }
    void* p = nullptr;
    if (!SafeRagdollOf(ai, &o->bound, &p)) { return false; }
    o->hasRagdoll = p != nullptr;
    if (!p) { return true; }
    if (!SafeRtti(reinterpret_cast<uintptr_t>(p), o->pClass, sizeof(o->pClass))) { std::snprintf(o->pClass, sizeof(o->pClass), "?"); return true; }
    if (std::strcmp(o->pClass, "CODEPhysicsRagdoll") != 0) { return true; }
    const uintptr_t start = SafeStart(p);
    if (!start || !SafeRdFields(reinterpret_cast<const char*>(start), o)) { return true; }
    o->odeRagdoll = true;
    uintptr_t cfg = 0, data = 0;
    if (!SafeReadPtr(start + kRdCfgOff, &cfg) || !PlausiblePtr(cfg) ||
        !SafeReadPtr(cfg + kCfgDataOff, &data) || !PlausiblePtr(data)) { return true; }
    if (!SafeRtti(data, o->cfgClass, sizeof(o->cfgClass))) { return true; }
    if (std::strstr(o->cfgClass, "Ragdoll") && SafeData(reinterpret_cast<const char*>(data), o)) {
        o->haveInfluence = std::isfinite(o->influence);
    }
    return true;
}

int BodyGravityMode(void* body)
{
    if (!body || !Resolve() || !LiveResolve() || !PlausiblePtr(reinterpret_cast<uintptr_t>(body))) { return -1; }
    return SafeGrav(body);
}

int BodyElemId(void* model, const char* name)
{
    int e = -1;
    return model && name && Resolve() && SafeElemId(model, name, &e) ? e : -1;
}

bool BodyElemSkin(void* model, int elem, bodyattach::SkinBone* out)
{
    *out = bodyattach::SkinBone{};
    if (!model || elem < 0 || !Resolve()) { return false; }
    if (!SafeElemMtx(model, elem, &out->m)) { return false; }
    float ext[6];
    if (!SafeElemExt(model, elem, ext)) { return false; }
    for (int k = 0; k < 3; ++k) { out->mn[k] = ext[k]; out->mx[k] = ext[3 + k]; }
    out->ok = bodymap::BoxFrom(out->mn, out->mx).ok;
    return out->ok;
}

namespace {
// DroppedItem's stick record (Steam build 2026-11-29; B0 research 1.2 - the hit handler +6E9550 writes them). The reader below checks
// every value for sanity (and the caller checks the element against the engine's own parent element), so another build reads "no".
constexpr size_t kDropStickElemOff = 0x6E0, kDropStickPtOff = 0x6E8, kDropStickDirOff = 0x6F4;
bool SafeArrowRecord(const char* o, int* elem, float pt[3], float dir[3])
{
    __try {
        *elem = *reinterpret_cast<const int*>(o + kDropStickElemOff);
        for (int k = 0; k < 3; ++k) {
            pt[k] = *reinterpret_cast<const float*>(o + kDropStickPtOff + 4 * k);
            dir[k] = *reinterpret_cast<const float*>(o + kDropStickDirOff + 4 * k);
        }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}  // namespace

bool BodyArrowRecord(void* dropped, int* elem, float localPt[3], float localDir[3])
{
    if (!dropped || !PlausiblePtr(reinterpret_cast<uintptr_t>(dropped))) { return false; }
    if (!SafeArrowRecord(static_cast<const char*>(dropped), elem, localPt, localDir)) { return false; }
    if (*elem < 0 || *elem > 4096) { return false; }
    float dl = 0.0f;
    for (int k = 0; k < 3; ++k) {
        if (!std::isfinite(localPt[k]) || !std::isfinite(localDir[k]) || std::fabs(localPt[k]) > 1000.0f) { return false; }
        dl += localDir[k] * localDir[k];
    }
    return dl > 1.0e-6f;   // a direction (VectorWorldToLocal of a unit shot: unit in an unscaled frame, any length in a scaled one)
}

bool BodyBoneMatrix(void* ai, int elem, bodymap::Mtx34* m)
{
    if (!ai || elem < 0 || !Resolve()) { return false; }
    return SafeElemMtx(ai, elem, m);
}

// ======================================== the [BODYMAP] probe ========================================
namespace {
constexpr int kPend = 32;
struct Pend { void* ai; int id; ULONGLONG since; };   // an AI first seen with a ragdoll: measured 1 s later
Pend g_pend[kPend];
int g_nPend = 0;
bodymap::Seen g_seen{};
// R2 (round 19): the AIs this probe is done with, alive / dead apart - it read the whole skin of every AI within 8 m each second, also of known classes
struct Done { void* ai; int id; bool alive; };
constexpr int kDone = 64;
Done g_done[kDone] = {};
int g_nDone = 0;
bool IsDone(void* ai, int id, bool alive)
{
    for (const Done& d : g_done) { if (d.ai == ai && d.id == id && d.alive == alive) { return true; } }
    return false;
}
void MarkDone(void* ai, int id, bool alive) { g_done[g_nDone++ % kDone] = Done{ ai, id, alive }; }
uintptr_t g_player = 0;
ULONGLONG g_at = 0;
unsigned g_lines = 0;
constexpr unsigned kMaxLines = 700;

ULONGLONG RagdollAge(void* ai, int id, ULONGLONG now)
{
    for (int i = 0; i < g_nPend; ++i) { if (g_pend[i].ai == ai && g_pend[i].id == id) { return now - g_pend[i].since; } }
    if (g_nPend < kPend) { g_pend[g_nPend++] = Pend{ ai, id, now }; }
    return 0;
}

void Cm3(char* b, size_t n, const float v[3]) { std::snprintf(b, n, "(%.1f %.1f %.1f)", v[0] * 100.0f, v[1] * 100.0f, v[2] * 100.0f); }

void Measure(void* ai, int id, const BodySkin& s, const BodyGrabHitbox* hb, int nh)
{
    float boxWorld[kSkinMaxBones][3] = {};
    bool hasBox[kSkinMaxBones] = {};
    int found = 0;
    for (int i = 0; i < s.nBones; ++i) {
        if (s.elem[i] >= 0) { ++found; }
        if (!s.bone[i].ok) { continue; }
        const bodymap::Box bx = bodymap::BoxFrom(s.bone[i].mn, s.bone[i].mx);
        bodymap::ToWorld(s.bone[i].m, bx.c, boxWorld[i]);
        hasBox[i] = true;
    }
    char lost[160] = "";
    if (s.nBodies > 0 && s.missing > 0) {
        size_t w = 0;
        for (int i = 0; i < s.nBones && w + 16 < sizeof(lost); ++i) {
            if (s.bodyOfBone[i] < 0) { w += static_cast<size_t>(std::snprintf(lost + w, sizeof(lost) - w, " %s", skel::BoneAt(s.arch, i)->name)); }
        }
    }
    ++g_lines;
    LOG("[BODYMAP] === %s (%s) - AI %p id %d, class %s: %d bones in the script, %d found on the model, %d ragdoll bodies (%.1f kg)%s%s%s, "
        "%d hitboxes. Per bone, in the BONE's frame, cm: skin box centre / half sides / flesh depth / off-axis, then body, hitbox ===",
        s.arch->file, s.alive ? "ALIVE" : "dead", ai, id, s.cls[0] ? s.cls : "?", s.nBones, found, s.nBodies, s.totalKg,
        s.missing > 0 && s.nBodies > 0 ? " - DISMEMBERED, no body for:" : "", s.missing > 0 && s.nBodies > 0 ? lost : "",
        s.byGeometry ? " (bodies placed by position)" : "", nh);
    int named = 0, mapped = 0, mappedOk = 0;
    char worst[160] = "";
    float worstD = 0.0f;
    for (int i = 0; i < s.nBones; ++i) {
        const skel::Bone* bone = skel::BoneAt(s.arch, i);
        if (!bone) { continue; }
        if (s.elem[i] < 0) {
            ++g_lines;
            LOG("[BODYMAP]   %-11s NOT on this model (GetElementID and GetElementOrBoneElementID both -1)", bone->name);
            continue;
        }
        bodymap::PartIn in{};
        in.bone = s.bone[i].m;
        in.hasBox = true;
        for (int k = 0; k < 3; ++k) { in.boxMin[k] = s.bone[i].mn[k]; in.boxMax[k] = s.bone[i].mx[k]; }
        const int j = s.bodyOfBone[i];
        if (j >= 0) {
            in.hasBody = true;
            for (int k = 0; k < 3; ++k) { in.body[k] = s.bodyPos[j][k]; }
            // the hitbox on body j nearest that body's centre
            float bd = 1.0e30f;
            int hit = -1;
            for (int k = 0; k < nh; ++k) {
                if (hb[k].body != j) { continue; }
                const float d = bodymap::Dist(hb[k].c, in.body);
                if (d < bd) { bd = d; hit = k; }
            }
            if (hit >= 0) {
                in.hitShape = hb[hit].shape;
                for (int k = 0; k < 3; ++k) { in.hitC[k] = hb[hit].c[k]; in.hitPrm[k] = hb[hit].prm[k]; }
            }
        }
        int boneId = -1;
        if (!SafeBoneId(ai, s.elem[i], &boneId)) { Off("GetBoneIDFromMeshElem faulted"); return; }
        const bodymap::PartOut o = bodymap::Compare(in);
        char sc[48] = "-", sh[48] = "-", bc[48] = "-", hc[48] = "-";
        if (o.box.ok) { Cm3(sc, sizeof(sc), o.box.c); Cm3(sh, sizeof(sh), o.box.half); }
        if (o.hasBody) { Cm3(bc, sizeof(bc), o.body); }
        if (o.hasHit) { Cm3(hc, sizeof(hc), o.hit); }
        char drives[64] = "";
        if (o.hasBody) {
            const int nbn = bodymap::NearestBone(in.body, boxWorld, hasBox, s.nBones);
            ++mapped;
            if (nbn == i) { ++mappedOk; std::snprintf(drives, sizeof(drives), "body %d = this bone", j); }
            else {
                const skel::Bone* other = skel::BoneAt(s.arch, nbn);
                std::snprintf(drives, sizeof(drives), "body %d NEAREST %s", j, other ? other->name : "none");
            }
        } else if (s.nBodies > 0) {
            std::snprintf(drives, sizeof(drives), "NO BODY (limb gone)");
        }
        char flags[160] = "";
        size_t w = 0;
        auto flag = [&](const char* what, float v) {
            if (w + 32 < sizeof(flags)) { w += static_cast<size_t>(std::snprintf(flags + w, sizeof(flags) - w, " %s %.1f", what, v * 100.0f)); }
            if (std::fabs(v) > worstD) {
                worstD = std::fabs(v);
                std::snprintf(worst, sizeof(worst), "%s %s %.1f cm", bone->name, what, v * 100.0f);
            }
        };
        if (o.skinBody > bodymap::kOffM) { flag("skin-body", o.skinBody); }
        if (o.skinHit > bodymap::kOffM) { flag("skin-hit", o.skinHit); }
        if (o.bodyHit > bodymap::kOffM) { flag("body-hit", o.bodyHit); }
        if (o.box.ok && o.box.offAxis > bodymap::kOffM) { flag("bone-off-flesh", o.box.offAxis); }
        if (o.thickDiff > -1.0e8f && std::fabs(o.thickDiff) > bodymap::kOffM) { flag("hit-vs-flesh", o.thickDiff); }
        named += o.named;
        ++g_lines;
        LOG("[BODYMAP]   %-11s elem %d boneId %d scale %.3f | skin c%s half%s flesh %.1f off-axis %.1f | body c%s skin-body %.1f | %s c%s "
            "r %.1f len %.1f skin-hit %.1f body-hit %.1f thick %+.1f len %+.1f | %s%s%s",
            bone->name, s.elem[i], boneId, o.scale[0], sc, sh, o.box.ok ? o.box.flesh * 100.0f : -1.0f,
            o.box.ok ? o.box.offAxis * 100.0f : -1.0f, bc, o.skinBody * 100.0f,
            !o.hasHit ? "no hitbox" : in.hitShape == 1 ? "sphere" : in.hitShape == 2 ? "capsule" : "box", hc,
            o.hs.thick * 100.0f, o.hs.len * 100.0f, o.skinHit * 100.0f, o.bodyHit * 100.0f,
            o.thickDiff > -1.0e8f ? o.thickDiff * 100.0f : 0.0f, o.lenDiff > -1.0e8f ? o.lenDiff * 100.0f : 0.0f, drives,
            o.named ? "  <<< NAMED:" : "", flags);
    }
    ++g_lines;
    LOG("[BODYMAP] === %s (%s): %d pairs over %.0f cm%s%s; ragdoll bodies on their mapped bone: %d of %d ===", s.arch->file,
        s.alive ? "ALIVE" : "dead", named, bodymap::kOffM * 100.0f, named ? ", worst " : "", named ? worst : "", mappedOk, mapped);
}
}  // namespace

void BodyMapTick(uintptr_t player, const float centre[3])
{
    if (!PhysBodyMap || !player || !centre || g_lines >= kMaxLines) { return; }
    if (player != g_player) { g_player = player; g_seen = bodymap::Seen{}; g_nPend = 0; for (Done& d : g_done) { d = Done{}; } }
    const ULONGLONG now = GetTickCount64();
    if (now - g_at < 1000) { return; }
    g_at = now;
    if (!Resolve()) { return; }
    void* ais[16];
    const int na = PhysAisNearShared(centre, 8.0f, ais, 16);   // PO4b: one level query for the census and the bodymap
    static BodySkin s;   // game thread only (~5 KB)
    for (int i = 0; i < na && g_state > 0; ++i) {
        int id = -1;
        if (!ais[i] || !BodyGrabObjectId(ais[i], &id)) { continue; }
        if (IsDone(ais[i], id, BodyGrabAiDead(ais[i]) == 0)) { continue; }
        if (!BodySkinRead(ais[i], id, &s)) { continue; }
        if (!s.alive && s.nBodies == 0) { continue; }   // a dead AI whose ragdoll expired: nothing left to compare
        if (s.nBodies > 0 && RagdollAge(ais[i], id, now) < 1000) { continue; }   // let the death blend finish first
        MarkDone(ais[i], id, s.alive);
        const unsigned ck = bodymap::ClassKey(s.cls);
        if (!s.arch) {
            if (bodymap::FirstOf(g_seen, nullptr, ck, s.alive)) {
                char m[200];
                size_t w = 0;
                for (int j = 0; j < s.nBodies && w + 8 < sizeof(m); ++j) {
                    w += static_cast<size_t>(std::snprintf(m + w, sizeof(m) - w, "%s%.1f", j ? " " : "", s.mass[j]));
                }
                ++g_lines;
                LOG("[BODYMAP] AI %p id %d class %s: %d ragdoll bodies, %.1f kg (%s) - NO archetype fits, even with limbs missing; "
                    "not measured", ais[i], id, s.cls[0] ? s.cls : "?", s.nBodies, s.totalKg, m);
            }
            continue;
        }
        if (!bodymap::FirstOf(g_seen, s.arch, ck, s.alive)) { continue; }
        BodyGrabHitbox hb[48];
        int nh = s.nBodies > 0 ? BodyGrabRagdollHitboxes(ais[i], hb, 48) : 0;
        if (nh < 0) { nh = 0; }
        Measure(ais[i], id, s, hb, nh);
    }
}

}  // namespace dlvr
