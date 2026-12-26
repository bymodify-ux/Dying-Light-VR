// propindex.cpp - THE PROP INDEX (see propindex.h / propindex_logic.h).
//
// COST, per game update: one level radius query (kTileRadius, at most 512 hits) every kSweepMs, at most kClassifyBudget objects classified
// (one physics probe + a mass / box / name read each - only for objects never seen before), at most kRefreshBudget running props' boxes
// re-read, kAliveBudget liveness checks, and a grid rebuild over <= kMaxProps entries. A query: the cells its sphere covers, a box distance
// per entry in them. Nothing else per frame.
#include "propindex.h"
#include "propindex_logic.h"
#include "physworld.h"   // PF3: PhysAlive
#include "propcatalog_logic.h"
#include "propphys_logic.h"   // the physical prop inventory (generated: tools/propphys/gen_propphys.py)
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "bodygrab.h"   // BodyGrabObjectsNear / PhysProbe / BodyNear / ObjectId / ObjectAlive / IsAi
#include "boneblend.h"  // RigGripWorldRead - where the player is
#include "lidhand.h"    // LidHandIsDroppedItem - weapons lying in the world
#include "physrebar.h"  // RebarCarriedKg (R1)
#include "propguard.h"  // PropAnchored / PropGuardNoteObject / PropGuardWrote / PropGuardTick (F1)
#include "propguard_logic.h"
#include "physdmg.h"    // PhysDmgNoteMass / PhysDmgSurfaceProbe - every weapon a prop with a weighed shape
#include "../common/log.h"
#include "piecemass_logic.h"   // W2: a frozen broken piece
#include "propphys_table.inc"

namespace {
#define PP_N(a) static_cast<int>(sizeof(a) / sizeof((a)[0]))
const dlvr::propphys::Table kPp = { kPpMaterials, PP_N(kPpMaterials), kPpParts, PP_N(kPpParts), kPpFamilies, PP_N(kPpFamilies),
                                    kPpTokens, PP_N(kPpTokens), kPpPresets, PP_N(kPpPresets), kPpMeshes, PP_N(kPpMeshes),
                                    kPpNeverClasses, PP_N(kPpNeverClasses), kPpNeverWords, PP_N(kPpNeverWords),
                                    kPpKeepEngineClasses, PP_N(kPpKeepEngineClasses), kPpBlasts, PP_N(kPpBlasts),
                                    kPpThrownClasses, PP_N(kPpThrownClasses), kPpDynObjs, PP_N(kPpDynObjs),
                                    kPpLootClasses, PP_N(kPpLootClasses), kPpClassPins, PP_N(kPpClassPins) };
#undef PP_N
dlvr::piecemass::Seen g_pieceSeen;   // W2: what the engine weighed running pieces at

// the catalogue's coarse material for an inventory family: its heaviest part that is not its contents
propcat::Mat CoarseMat(const dlvr::propphys::FamilyRow& f)
{
    int best = -1;
    float share = -1.0f;
    for (int p = f.part0; p < f.part0 + f.partN; ++p) {
        if (kPp.part[p].role == 13 /* contents */) { continue; }
        if (kPp.part[p].share > share) { share = kPp.part[p].share; best = p; }
    }
    if (best < 0) { return propcat::Mat::Unknown; }
    const char* m = kPp.mat[kPp.part[best].mat].name;
    auto is = [m](const char* pre) { return std::strncmp(m, pre, std::strlen(pre)) == 0; };
    if (is("steel") || is("cast_iron") || is("aluminium") || is("brass") || is("copper")) { return propcat::Mat::Metal; }
    if (is("wood")) { return propcat::Mat::Wood; }
    if (is("cardboard")) { return propcat::Mat::Cardboard; }
    if (is("paper")) { return propcat::Mat::Paper; }
    if (is("glass") || is("safety_glass")) { return propcat::Mat::Glass; }
    if (is("concrete") || is("stone")) { return propcat::Mat::Concrete; }
    if (is("ceramic") || is("plaster") || is("bone")) { return propcat::Mat::Ceramic; }
    if (is("rubber")) { return propcat::Mat::Rubber; }
    if (is("polymer") || is("electronics") || is("lead_acid")) { return propcat::Mat::Plastic; }
    return propcat::Mat::Cloth;
}

// each mesh name is matched ONCE (plan P0.7 / charter rule 3): a 1024-slot hash of the name -> family and how it matched. A full cache
// just matches again (still correct, only slower).
constexpr int kFindSlots = 1024;
struct FindSlot { uint32_t h; short fam; bool byTokens; bool piece; };
FindSlot g_find[kFindSlots] = {};
unsigned g_findHits = 0, g_findMisses = 0;
dlvr::propphys::Lookup CachedFind(const char* mesh)
{
    uint32_t h = 2166136261u;
    for (const char* p = mesh; p && *p; ++p) { h = (h ^ static_cast<unsigned char>(propcat::Lower(*p))) * 16777619u; }
    if (h == 0) { h = 1; }
    uint32_t k = h & (kFindSlots - 1);
    for (int n = 0; n < 16; ++n, k = (k + 1) & (kFindSlots - 1)) {
        if (g_find[k].h == h) {
            ++g_findHits;
            dlvr::propphys::Lookup l;
            l.family = g_find[k].fam;
            l.byTokens = g_find[k].byTokens;
            l.piece = g_find[k].piece;
            return l;
        }
        if (g_find[k].h == 0) { break; }
    }
    ++g_findMisses;
    const dlvr::propphys::Lookup l = dlvr::propphys::Find(kPp, mesh);
    k = h & (kFindSlots - 1);
    for (int n = 0; n < 16; ++n, k = (k + 1) & (kFindSlots - 1)) {
        if (g_find[k].h == 0) { g_find[k] = FindSlot{ h, static_cast<short>(l.family), l.byTokens, l.piece }; break; }
    }
    return l;
}

// a mesh's real weight: the inventory's family (exact row, else tokens), else the old catalogue. src: 0 none, 1 exact, 2 tokens, 3 catalogue,
// 4 a broken piece (test 29: each piece of a smashed crate got the whole crate's 10 kg) and 5 kept - both keep the engine's mass. Kept: a
// FIXED family, one flagged keep_engine_mass, or a class the game tunes itself (ExplodingObject - test 29's 140 kg gas cylinder missile).
propcat::Real RealFromInventory(const char* mesh, const char* cls, const float lmn[3], const float lmx[3], short* famOut,
                                unsigned char* srcOut)
{
    *famOut = -1;
    *srcOut = 0;
    dlvr::propphys::Lookup l = CachedFind(mesh);
    dlvr::propphys::ApplyClassPin(kPp, mesh, cls, l);
    if (l.family >= 0) {
        const dlvr::propphys::FamilyRow& f = kPp.fam[l.family];
        *famOut = static_cast<short>(l.family);
        *srcOut = l.byTokens ? 2 : 1;
        propcat::Real r;
        if (l.piece) { *srcOut = 4; return r; }
        if (!dlvr::propphys::WritesRealMass(kPp, l, cls)) { *srcOut = 5; return r; }
        r.known = true;
        r.kg = dlvr::propphys::KgFor(f, lmn, lmx);
        r.comUp = (f.com[1] - 0.5f) * 2.0f;
        r.mat = CoarseMat(f);
        r.note = f.label;
        r.key = f.key;
        return r;
    }
    if (std::strchr(mesh, '#') || dlvr::propphys::KeepsEngineMass(kPp, cls)) { *srcOut = std::strchr(mesh, '#') ? 4 : 5; return propcat::Real{}; }
    propcat::Real r = propcat::RealOf(mesh, lmn, lmx);
    if (r.known) { *srcOut = 3; }
    return r;
}
}  // namespace

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

// The settings (PropIndex) live in physsettings.inc since the DLX split: the layer owns them, plugin.cpp mirrors them.
// PropRealMass: defined by the bridge (physsettings.inc) - the prop_real_mass row (MAIN, test 29)

namespace {

using ExtRefFn = const float*(__fastcall*)(void*);
using StrRetFn = void*(__fastcall*)(void*, void*);
using FreeFn = void(__cdecl*)(void*);
ExtRefFn g_extLocal = nullptr, g_extWorld = nullptr;
StrRetFn g_meshName = nullptr;
FreeFn   g_free = nullptr;
int      g_ready = 0;
// IPhBody's mass (real weights): exported by engine_x64_rwdi.dll (the game's own scripts' Mass() / MassShift() end here)
using SetMassFn = void(__fastcall*)(void* body, float m);
using GetMassFn = float(__fastcall*)(const void* body);
using GetComFn = const float*(__fastcall*)(const void* body);
using SetComFn = void(__fastcall*)(void* body, const float* v3);
SetMassFn g_setMass = nullptr;
GetMassFn g_getMass = nullptr;
GetComFn  g_getCom = nullptr;
SetComFn  g_setCom = nullptr;
using InvXfFn = void(__fastcall*)(void*, float*);   // IControlObject::GetInvWorldXform(mtx34&) const - row-major 3x4
InvXfFn   g_invXf = nullptr;

bool Ready()
{
    if (g_ready) { return g_ready > 0; }
    HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    auto get = [&](const char* n) { return en ? GetProcAddress(en, n) : nullptr; };
    g_extLocal = reinterpret_cast<ExtRefFn>(get("?GetExtentsLocal@IControlObject@@QEBAAEBVextents@@XZ"));
    g_extWorld = reinterpret_cast<ExtRefFn>(get("?GetExtentsInWorld@IControlObject@@QEBAAEBVextents@@XZ"));
    g_meshName = reinterpret_cast<StrRetFn>(get("?GetMeshName@IModelObject@@QEBA?AV?$string_base@D@ttl@@XZ"));
    g_setMass = reinterpret_cast<SetMassFn>(get("?SetMass@IPhBody@@QEAAXM@Z"));
    g_getMass = reinterpret_cast<GetMassFn>(get("?GetMass@IPhBody@@QEBAMXZ"));
    g_getCom = reinterpret_cast<GetComFn>(get("?GetMassCenterOfGravity@IPhBody@@QEBAAEBVvec3@@XZ"));
    g_setCom = reinterpret_cast<SetComFn>(get("?SetMassCenterOfGravity@IPhBody@@QEAAXAEBVvec3@@@Z"));
    g_invXf = reinterpret_cast<InvXfFn>(get("?GetInvWorldXform@IControlObject@@QEBAXAEAVmtx34@@@Z"));
    HMODULE crt = GetModuleHandleA("ucrtbase.dll");
    g_free = crt ? reinterpret_cast<FreeFn>(GetProcAddress(crt, "free")) : nullptr;
    g_ready = (g_extLocal && g_extWorld) ? 1 : -1;
    LOG("[PROPINDEX] %s - extents %s, mesh names %s | real weights: mass %s, centre of mass %s, %d inventory families over %d meshes (+%u catalogue rows) | PHYSICS API %d, contact transform %s", g_ready > 0 ? "READY" :
        "*** REFUSED: the extents exports are missing - no prop index ***", g_ready > 0 ? "resolved" : "MISSING", g_meshName && g_free ? "yes" : "no",
        g_setMass && g_getMass ? "yes" : "NO (SetMass / GetMass missing)", g_getCom && g_setCom ? "yes" : "no", kPp.nFam, kPp.nMesh, static_cast<unsigned>(propcat::kSpecCount),
        dlvr::propphys::kPropPhysApi, g_invXf ? "yes" : "NO (GetInvWorldXform missing - PropIndexContact returns false)");
    return g_ready > 0;
}

// the object's inverse world transform (row-major 3x4; the same control object the local extents come from). SEH: false = unreadable.
bool ReadInvXf(void* obj, float I[12])
{
    if (!g_invXf) { return false; }
    __try {
        g_invXf(static_cast<char*>(obj) + 24, I);
        for (int k = 0; k < 12; ++k) { if (!std::isfinite(I[k])) { return false; } }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool ReadExt(ExtRefFn fn, void* obj, float mn[3], float mx[3])
{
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
void ClassOf(void* obj, char* out, size_t n)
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
void MeshOf(void* obj, char* out, size_t n)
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

constexpr int kMaxProps = 1024;
constexpr int kObjSlots = 2048;          // obj -> entry (open addressing, power of two)
constexpr int kGeoSlots = 16384;         // remembered level geometry (open addressing)
constexpr int kGridSlots = 4096;         // cell -> first entry
constexpr int kMaxPending = 256;
constexpr ULONGLONG kSweepMs = 33;       // one tile query per ~30 Hz -> a full nine-tile ring every ~0.3 s
constexpr int kClassifyBudget = 32;
constexpr int kRefreshBudget = 64;
constexpr int kAliveBudget = 24;

struct Entry {
    void* obj = nullptr;
    int id = -1;
    unsigned kind = 0;
    float mass = 0.0f;
    bool massGuessed = false;
    float wmn[3] = {}, wmx[3] = {}, lmn[3] = {}, lmx[3] = {};
    char mesh[64] = {};
    char cls[32] = {};
    ULONGLONG seenMs = 0;
    bool dirty = false;    // PropIndexTouch: re-classify next update
    bool anchored = false; // F1: part of the level (propguard.cpp)
    int gridNext = -1;
    propcat::Real real;    // the catalogue's answer (real.known = a real-life mass)
    short fam = -1;        // the inventory family (-1 = none)
    unsigned char src = 0; // where the real weight came from: 1 the inventory's exact row, 2 its tokens, 3 the old catalogue
};
Entry g_e[kMaxProps];
int   g_free_[kMaxProps];
int   g_nFree = 0;
int   g_objSlot[kObjSlots];               // entry index + 1, 0 empty, -1 tombstone
struct Geo { void* obj; int id; };
Geo   g_geo[kGeoSlots];
int   g_nGeo = 0;
int   g_grid[kGridSlots];                 // entry index of the cell's first, -1 empty
uint64_t g_gridKey[kGridSlots];
int   g_entryCount = 0;
// test 28c crash: a queued object can be DESTROYED by the game before its turn (walking fast through a safe zone) - its id is taken
// at the sweep, while it is surely live, and the engine's id lookup is asked before anything touches it again (a call into a dead
// object's vtable is a PURE VIRTUAL CALL - the C runtime aborts the game; no exception handler can catch it)
struct Pending { void* obj; int id; };
Pending g_pending[kMaxPending];
int   g_nPending = 0;
int   g_tile = 0, g_refreshAt = 0, g_aliveAt = 0;
ULONGLONG g_sweepMs = 0, g_statMs = 0;
bool  g_init = false;
unsigned long g_nQuery = 0, g_nClassified = 0, g_nGeoNew = 0, g_nDropped = 0, g_nDeadSkips = 0;

void Init()
{
    for (int i = 0; i < kMaxProps; ++i) { g_free_[i] = kMaxProps - 1 - i; }
    g_nFree = kMaxProps;
    std::memset(g_objSlot, 0, sizeof(g_objSlot));
    std::memset(g_geo, 0, sizeof(g_geo));
    g_init = true;
}

int FindEntry(void* obj)
{
    uint32_t h = propidx::HashPtr(obj, 0) & (kObjSlots - 1);
    for (int n = 0; n < kObjSlots; ++n, h = (h + 1) & (kObjSlots - 1)) {
        const int v = g_objSlot[h];
        if (v == 0) { return -1; }
        if (v > 0 && g_e[v - 1].obj == obj) { return v - 1; }
    }
    return -1;
}
void MapAdd(void* obj, int idx)
{
    uint32_t h = propidx::HashPtr(obj, 0) & (kObjSlots - 1);
    for (int n = 0; n < kObjSlots; ++n, h = (h + 1) & (kObjSlots - 1)) {
        if (g_objSlot[h] <= 0) { g_objSlot[h] = idx + 1; return; }
    }
}
void MapRemove(void* obj)
{
    uint32_t h = propidx::HashPtr(obj, 0) & (kObjSlots - 1);
    for (int n = 0; n < kObjSlots; ++n, h = (h + 1) & (kObjSlots - 1)) {
        const int v = g_objSlot[h];
        if (v == 0) { return; }
        if (v > 0 && g_e[v - 1].obj == obj) { g_objSlot[h] = -1; return; }
    }
}
// EXPLOSIVE PROPS THE GAME DESTROYED (test 29: a red barrel's blast woke no prop): an indexed prop whose family explodes (kPpBlasts) and is
// found destroyed becomes a blast at its last box centre, with the game's range and strength. heavyprop takes them (PropIndexTakeBlasts).
constexpr int kBlastRing = 8;
PropBlast g_blasts[kBlastRing];
int g_nBlasts = 0;
unsigned g_blastSrcLines = 0;
void NoteDestroyed(const Entry& e)
{
    const dlvr::propphys::BlastRow* b = e.fam >= 0 ? dlvr::propphys::BlastOf(kPp, e.fam) : nullptr;
    if (!b && std::strcmp(e.cls, "ExplodingObject") == 0) { b = &kPpBlastDefault; }   // the game's own explosive, family or not
    if (!b) { return; }
    PropBlast pb;
    for (int k = 0; k < 3; ++k) { pb.pos[k] = 0.5f * (e.wmn[k] + e.wmx[k]); }
    pb.rangeM = b->rangeM;
    pb.ratio = b->ratio;
    pb.preset = b->preset;
    std::memcpy(pb.mesh, e.mesh, sizeof(pb.mesh) - 1);
    pb.ms = GetTickCount64();
    if (g_nBlasts < kBlastRing) { g_blasts[g_nBlasts++] = pb; }
    if (g_blastSrcLines < 40) {
        ++g_blastSrcLines;
        LOG("[PROPS] BLAST SOURCE '%s' (%s) destroyed at (%.1f %.1f %.1f) - the game's %s: range %.1f m, physics x%.2f", e.mesh, e.cls,
            pb.pos[0], pb.pos[1], pb.pos[2], b->preset, b->rangeM, b->ratio);
    }
}

// G5: the game's thrown EXPLOSIVES are never props, but they are blasts: followed from where they are seen until they are gone. Not what burns, smokes or
// lures. Not a Mine: it may be gone because somebody took it. Their range is not in our tables: an ExplodingObject's own default (5 m, x1).
struct Thrown { void* obj = nullptr; int id = -1; float pos[3] = {}; char mesh[48] = {}; };
Thrown g_thrown[16];
void NoteThrown(void* o, int id, const char* cls, const char* mesh, const float mn[3], const float mx[3])
{
    if (std::strcmp(cls, "Grenade") != 0 && std::strcmp(cls, "DeveloperGrenade") != 0 && std::strcmp(cls, "ProximityGrenade") != 0) { return; }
    static const char* const kNot[] = { "smoke", "flare", "lure", "cracker", "decoy", "flash", "gas", "poison", "molotov" };
    for (const char* n : kNot) { if (std::strstr(mesh, n)) { return; } }
    for (Thrown& t : g_thrown) {
        if (t.obj) { continue; }
        t.obj = o;
        t.id = id;
        for (int k = 0; k < 3; ++k) { t.pos[k] = 0.5f * (mn[k] + mx[k]); }
        std::snprintf(t.mesh, sizeof(t.mesh), "%s", mesh);
        return;
    }
}
void ThrownTick(const float player[3])
{
    for (Thrown& t : g_thrown) {
        if (!t.obj) { continue; }
        const float d[3] = { t.pos[0] - player[0], t.pos[1] - player[1], t.pos[2] - player[2] };
        const bool near_ = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 40.0f * 40.0f;
        if (BodyGrabObjectAlive(t.obj, t.id)) {
            float mn[3], mx[3];
            if (!near_) { t = Thrown{}; } else if (ReadExt(g_extWorld, t.obj, mn, mx)) { for (int k = 0; k < 3; ++k) { t.pos[k] = 0.5f * (mn[k] + mx[k]); } }
            continue;
        }
        if (near_ && g_nBlasts < kBlastRing) {   // gone far away = the level let go of it
            PropBlast pb;
            for (int k = 0; k < 3; ++k) { pb.pos[k] = t.pos[k]; }
            pb.rangeM = kPpBlastDefault.rangeM;
            pb.ratio = kPpBlastDefault.ratio;
            pb.preset = "a thrown explosive, the range is our guess";
            std::memcpy(pb.mesh, t.mesh, sizeof(pb.mesh));
            pb.ms = GetTickCount64();
            g_blasts[g_nBlasts++] = pb;
            if (g_blastSrcLines < 40) { ++g_blastSrcLines; LOG("[PROPS] BLAST SOURCE '%s' (thrown) went off at (%.1f %.1f %.1f)", t.mesh, t.pos[0], t.pos[1], t.pos[2]); }
        }
        t = Thrown{};
    }
}

void Drop(int i)
{
    MapRemove(g_e[i].obj);
    g_e[i] = Entry{};
    g_free_[g_nFree++] = i;
    --g_entryCount;
    ++g_nDropped;
}

bool GeoKnown(void* obj, int id)
{
    uint32_t h = propidx::HashPtr(obj, id) & (kGeoSlots - 1);
    for (int n = 0; n < 64; ++n, h = (h + 1) & (kGeoSlots - 1)) {
        if (!g_geo[h].obj) { return false; }
        if (g_geo[h].obj == obj && g_geo[h].id == id) { return true; }
    }
    return false;
}
void GeoAdd(void* obj, int id)
{
    if (g_nGeo > kGeoSlots * 3 / 4) {   // a new area: start the set again (each object is classified once more, cheaply)
        std::memset(g_geo, 0, sizeof(g_geo));
        g_nGeo = 0;
    }
    uint32_t h = propidx::HashPtr(obj, id) & (kGeoSlots - 1);
    for (int n = 0; n < 64; ++n, h = (h + 1) & (kGeoSlots - 1)) {
        if (!g_geo[h].obj) { g_geo[h] = Geo{ obj, id }; ++g_nGeo; ++g_nGeoNew; return; }
    }
}

// ==== REAL WEIGHTS on the engine's body ====
// The centre-of-mass shift is applied once per BODY (a body the game rebuilds - frozen again, then woken - starts from the mesh's own
// centre and gets it again). Keyed by body pointer and object.
constexpr int kComSlots = 2048;
struct ComDone { void* body; void* obj; };
ComDone g_com[kComSlots];
int g_nCom = 0;
unsigned g_realLines = 0, g_realFaults = 0;
unsigned long g_nRealSet = 0, g_nComSet = 0;

bool ComDoneHas(void* body, void* obj)
{
    uint32_t h = propidx::HashPtr(body, 0) & (kComSlots - 1);
    for (int n = 0; n < 32; ++n, h = (h + 1) & (kComSlots - 1)) {
        if (!g_com[h].body) { return false; }
        if (g_com[h].body == body && g_com[h].obj == obj) { return true; }
    }
    return false;
}
void ComDoneAdd(void* body, void* obj)
{
    if (g_nCom > kComSlots * 3 / 4) { std::memset(g_com, 0, sizeof(g_com)); g_nCom = 0; }
    uint32_t h = propidx::HashPtr(body, 0) & (kComSlots - 1);
    for (int n = 0; n < 32; ++n, h = (h + 1) & (kComSlots - 1)) {
        if (!g_com[h].body) { g_com[h] = ComDone{ body, obj }; ++g_nCom; return; }
    }
}

// SEH only - no C++ objects in here
int SetBodyMass(void* body, float kg, float* before)
{
    __try {
        const float m = g_getMass(body);
        *before = m;
        if (std::isfinite(m) && m > 0.0f && std::fabs(m - kg) <= 0.02f * kg) { return 0; }   // already right
        g_setMass(body, kg);
        return 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
int ShiftBodyCom(void* body, float dy, float out[3])
{
    __try {
        const float* c = g_getCom(body);
        if (!c) { return 0; }
        const float v[3] = { c[0], c[1] + dy, c[2] };
        if (!std::isfinite(v[1])) { return 0; }
        g_setCom(body, v);
        out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
        return 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// a running catalogued prop: its body gets the real mass (re-checked every refresh - the engine may rebuild the body) and, once per body,
// its real centre of mass
void ApplyReal(Entry& e)
{
    if (e.anchored && PropAnchorSpiked) { return; }   // F1: part of the level - not re-weighed
    if (!PropRealMass || !e.real.known || !g_setMass || !g_getMass || g_realFaults >= 8) { return; }
    if (!BodyGrabObjectAlive(e.obj, e.id)) { return; }
    void* body = BodyGrabBodyPtr(e.obj, 0);
    if (!body) { return; }
    float before = 0.0f;
    const float kg = e.real.kg + RebarCarriedKg(e.obj, e.id);   // R1: the spikes it carries (SetMass scales the inertia with the mass)
    const int r = SetBodyMass(body, kg, &before);
    if (r < 0) {
        ++g_realFaults;
        LOG("[PROPS] *** SetMass FAULTED on '%s' %p (fault %u of 8 - real weights stop at 8) ***", e.mesh, e.obj, g_realFaults);
        return;
    }
    e.mass = kg;
    e.massGuessed = false;
    if (r == 1) { ++g_nRealSet; PropGuardWrote(e.obj, propguard::kMass); }
    float com[3] = {};
    int c = 0;
    const float halfH = 0.5f * (e.lmx[1] - e.lmn[1]);
    if (e.real.comUp != 0.0f && g_getCom && g_setCom && halfH > 0.0f && !ComDoneHas(body, e.obj)) {
        c = ShiftBodyCom(body, e.real.comUp * halfH, com);
        if (c < 0) { ++g_realFaults; }
        ComDoneAdd(body, e.obj);   // tried once, either way
        if (c > 0) { ++g_nComSet; }
    }
    static propidx::Once<256> s_said;   // once per object: test 16 told 69 objects in 200 lines, each wake again
    if ((r == 1 || c != 0) && g_realLines < 200 && s_said.First(e.obj, e.id)) {
        ++g_realLines;
        static const char* const kSrc[] = { "?", "inventory row", "inventory tokens", "old catalogue", "?", "?" };
        LOG("[PROPS] REAL WEIGHT '%s' %p (%s, %s, from the %s): engine %.1f kg -> %.1f kg | %s | throw at most %.1f m/s one hand, %.1f two%s",
            e.mesh, e.obj, e.real.note, propcat::MatName(e.real.mat), kSrc[e.src < 6 ? e.src : 0], before, kg, propcat::HoldName(propcat::HoldOf(kg)),
            propcat::ThrowSpeedCap(kg, false), propcat::ThrowSpeedCap(kg, true),
            c > 0 ? " | centre of mass moved along its up" : c < 0 ? " | *** centre-of-mass write FAULTED ***" : "");
    }
}

// classify a new object: a prop -> an entry; anything else -> remembered as geometry
constexpr int kMeshSeenSlots = 1024;
uint32_t g_meshSeen[kMeshSeenSlots] = {};
unsigned g_nMeshSeen = 0;
bool FirstOfMesh(const char* mesh)
{
    uint32_t h = 2166136261u;
    for (const char* p = mesh; *p; ++p) { h = (h ^ static_cast<unsigned char>(propcat::Lower(*p))) * 16777619u; }
    if (h == 0) { h = 1; }
    uint32_t k = h & (kMeshSeenSlots - 1);
    for (int n = 0; n < 32; ++n, k = (k + 1) & (kMeshSeenSlots - 1)) {
        if (g_meshSeen[k] == h) { return false; }
        if (g_meshSeen[k] == 0) {
            if (g_nMeshSeen >= 400) { return false; }
            g_meshSeen[k] = h;
            ++g_nMeshSeen;
            return true;
        }
    }
    return false;
}

// UNLISTED (charter 3.1, the harvest): a physics prop neither the inventory nor the catalogue names. One line per mesh the first time
// (the first 200 meshes of a session); every sighting is counted for the 15 s summary. Add these meshes to propphys_data.py.
constexpr int kUnlistedSlots = 512;
uint32_t g_unlistedHash[kUnlistedSlots] = {};
unsigned g_nUnlistedMeshes = 0, g_nUnlistedSeen = 0;
void NoteUnlisted(const char* mesh, const char* cls, bool running, const float lmn[3], const float lmx[3])
{
    uint32_t h = 2166136261u;
    for (const char* p = mesh; *p; ++p) { h = (h ^ static_cast<unsigned char>(propcat::Lower(*p))) * 16777619u; }
    if (h == 0) { h = 1; }
    ++g_nUnlistedSeen;
    uint32_t k = h & (kUnlistedSlots - 1);
    for (int n = 0; n < kUnlistedSlots; ++n, k = (k + 1) & (kUnlistedSlots - 1)) {
        if (g_unlistedHash[k] == h) { return; }
        if (g_unlistedHash[k] == 0) {
            g_unlistedHash[k] = h;
            ++g_nUnlistedMeshes;
            if (g_nUnlistedMeshes <= 200) {
                LOG("[PROPCAT] UNLISTED '%s' (%s, %s, box %.2f x %.2f x %.2f m) - no inventory family, no catalogue row: the engine's mass stands",
                    mesh, cls, running ? "running" : "frozen", lmx[0] - lmn[0], lmx[1] - lmn[1], lmx[2] - lmn[2]);
            }
            return;
        }
    }
}

void Classify(uintptr_t player, void* o, int id, ULONGLONG now)
{
    if (GeoKnown(o, id)) { return; }
    if (!BodyGrabObjectAlive(o, id)) { ++g_nDeadSkips; return; }   // destroyed since it was queued / indexed: never touched
    unsigned pend = 0;
    bool running = false;
    const int pr = BodyGrabPhysProbe(o, &pend, &running);
    const unsigned kind = propidx::Classify(pr, pend, running);
    float wmn[3], wmx[3], lmn[3] = {}, lmx[3] = {};
    if (!kind || reinterpret_cast<uintptr_t>(o) == player || BodyGrabIsAi(o) || !ReadExt(g_extWorld, o, wmn, wmx) || !propidx::PropBox(wmn, wmx)) {
        if (pr >= 0) { GeoAdd(o, id); PropGuardNoteObject(o, id); }   // an unreadable probe is retried on a later sweep; a Spikes object is kept (F1)
        return;
    }
    ReadExt(g_extLocal, o, lmn, lmx);
    float mass = 0.0f;
    bool guessed = true;
    if (running) {
        float c[3] = { 0.5f * (wmn[0] + wmx[0]), 0.5f * (wmn[1] + wmx[1]), 0.5f * (wmn[2] + wmx[2]) }, com[3];
        int bi = -1;
        if (BodyGrabBodyNear(o, c, &bi, com, &mass) == 1 && mass > 0.0f) { guessed = false; }
    }
    if (guessed) { mass = propidx::GuessMass(lmn, lmx); }
    if (g_nFree == 0) { return; }
    char mesh[64], cls[32];
    MeshOf(o, mesh, sizeof(mesh));
    ClassOf(o, cls, sizeof(cls));
    // DOORS are never props (test 29, MAIN: "exclude doors from props entirely"): remembered as geometry, never indexed or weighed
    if (dlvr::propphys::NeverProp(kPp, cls, mesh)) {
        static unsigned s_doorLines = 0;
        if (s_doorLines < 20) { ++s_doorLines; LOG("[PROPINDEX] - %s %p '%s' is a door: never a prop (remembered as geometry)", cls, o, mesh); }
        GeoAdd(o, id);
        return;
    }
    // THE GAME'S THROWN WEAPONS IN FLIGHT (P2, test 30: a grenade, dynamite and a smoke grenade showed as UNLISTED props): never props
    if (dlvr::propphys::ThrownWeapon(kPp, cls)) {
        static unsigned s_thrownLines = 0;
        if (s_thrownLines < 20) { ++s_thrownLines; LOG("[PROPINDEX] - %s %p '%s' is the game's thrown weapon: never a prop (its arc and fuse are the game's)", cls, o, mesh); }
        NoteThrown(o, id, cls, mesh, wmn, wmx);
        GeoAdd(o, id);
        return;
    }
    // LOOT a body drops (P3, test 31: 'drugs.msh' BodyContainer): never a prop
    if (dlvr::propphys::LootContainer(kPp, cls)) {
        static unsigned s_lootLines = 0;
        if (s_lootLines < 20) { ++s_lootLines; LOG("[PROPINDEX] - %s %p '%s' is loot: never a prop", cls, o, mesh); }
        GeoAdd(o, id);
        return;
    }
    // REAL WEIGHTS: a catalogued prop's mass is its real-life one. Not for weapons lying in the world (their own weight system),
    // severed limbs or gore (body grab's), nor for anything the catalogue cannot name.
    propcat::Real real;
    short fam = -1;
    unsigned char src = 0;
    const bool propLike = !LidHandIsDroppedItem(o) && std::strncmp(cls, "AIRelict", 8) != 0;
    if (PropRealMass && propLike) { real = RealFromInventory(mesh, cls, lmn, lmx, &fam, &src); }
    if (PropRealMass && propLike && src == 0 && fam < 0 && mesh[0]) { NoteUnlisted(mesh, cls, kind == propidx::kRunning, lmn, lmx); }
    // W2: a broken piece. Running, the engine's weight stays and is remembered for its brothers; frozen, a piece's guess instead of a whole object's
    char pieceOf[64] = "", pieceSaid[128] = "";
    if (propLike && dlvr::piecemass::ParentOf(mesh, pieceOf, sizeof(pieceOf))) {
        if (!guessed) { g_pieceSeen.Note(pieceOf, mass, dlvr::propphys::BoxVolume(lmn, lmx)); }
        else {
            const dlvr::piecemass::Out pm = dlvr::piecemass::Guess(kPp, g_pieceSeen, pieceOf, lmn, lmx);
            std::snprintf(pieceSaid, sizeof(pieceSaid), " (PIECE: %s; the box alone said %.1f)", pm.how, mass);
            mass = pm.kg;
        }
    }
    const float engineKg = guessed ? 0.0f : mass;
    if (real.known) { mass = real.kg + RebarCarriedKg(o, id); guessed = false; }
    const int i = g_free_[--g_nFree];
    Entry& e = g_e[i];
    e = Entry{};
    e.obj = o;
    e.id = id;
    e.kind = kind;
    e.mass = mass;
    e.massGuessed = guessed;
    std::memcpy(e.wmn, wmn, sizeof(wmn));
    std::memcpy(e.wmx, wmx, sizeof(wmx));
    std::memcpy(e.lmn, lmn, sizeof(lmn));
    std::memcpy(e.lmx, lmx, sizeof(lmx));
    std::memcpy(e.mesh, mesh, sizeof(e.mesh));
    std::memcpy(e.cls, cls, sizeof(e.cls));
    e.real = real;
    e.fam = fam;
    e.src = src;
    // Jay 2026-12-13: "all weapons ... will now be props in the world" - a dropped item is flagged; its engine mass weighs its profile
    if (LidHandIsDroppedItem(o)) {
        e.kind |= propidx::kWeapon;
        if (!guessed && e.mesh[0]) { PhysDmgNoteMass(e.mesh, mass); }
    }
    PhysDmgSurfaceProbe(o, e.mesh);   // the material table (test 28 names its layout): what can be pierced
    e.seenMs = now;
    MapAdd(o, i);
    PropGuardNoteObject(o, id);       // a Spikes object with a body of its own is indexed as a prop
    e.anchored = PropAnchored(o);     // F1: asked while it is new (and frozen); an anchored one stays so when the game wakes it
    if (kind == propidx::kRunning) { ApplyReal(e); }
    ++g_entryCount;
    ++g_nClassified;
    // what the world's props are: the FIRST object of each mesh (up to 400 meshes a session - test 29: the first 150 objects were mostly
    // one smashed crate's pieces, and later props were never named)
    if (FirstOfMesh(mesh)) {
        char eng[48] = "";
        if (real.known && engineKg > 0.0f) { std::snprintf(eng, sizeof(eng), " (the engine had %.1f)", engineKg); }
        LOG("[PROPINDEX] + %s %p '%s' - %s, %.1f kg%s%s, box %.2f x %.2f x %.2f m%s%s", e.cls, o, e.mesh,
            kind == propidx::kRunning ? "running" : "frozen", mass, pieceSaid[0] ? pieceSaid : guessed ? " (guessed from the box)" : real.known ? " REAL" : " (the engine's)",
            eng, lmx[0] - lmn[0], lmx[1] - lmn[1], lmx[2] - lmn[2], real.known ? " | " : "", real.known ? real.note : "");
    }
}

void RebuildGrid()
{
    for (int i = 0; i < kGridSlots; ++i) { g_grid[i] = -1; }
    for (int i = 0; i < kMaxProps; ++i) {
        Entry& e = g_e[i];
        e.gridNext = -1;
        if (!e.obj) { continue; }
        // an entry goes into the cell of its box centre; a query widens by the largest half-size (kCell-sized slack + the box)
        const float c[3] = { 0.5f * (e.wmn[0] + e.wmx[0]), 0.5f * (e.wmn[1] + e.wmx[1]), 0.5f * (e.wmn[2] + e.wmx[2]) };
        const uint64_t key = propidx::CellKey(propidx::CellOf(c[0]), propidx::CellOf(c[1]), propidx::CellOf(c[2]));
        uint32_t h = propidx::HashKey(key) & (kGridSlots - 1);
        for (int n = 0; n < kGridSlots; ++n, h = (h + 1) & (kGridSlots - 1)) {
            if (g_grid[h] < 0) { g_gridKey[h] = key; g_grid[h] = i; break; }
            if (g_gridKey[h] == key) { e.gridNext = g_grid[h]; g_grid[h] = i; break; }
        }
    }
}
float g_maxHalf = 1.0f;   // the largest stored box's half-diagonal (a query widens its cell range by it)
unsigned CountReal() { unsigned n = 0; for (const Entry& e : g_e) { if (e.obj && e.real.known) { ++n; } } return n; }
unsigned CountSrc(unsigned char s) { unsigned n = 0; for (const Entry& e : g_e) { if (e.obj && e.src == s) { ++n; } } return n; }

}  // namespace

void PropIndexTouch(void* obj)
{
    const int i = obj ? FindEntry(obj) : -1;
    if (i >= 0) { g_e[i].dirty = true; }
}

void PropIndexMarkAnchored(void* obj)
{
    const int i = obj ? FindEntry(obj) : -1;
    if (i >= 0) { g_e[i].anchored = true; }
}

void PropIndexUnanchor(void* obj)
{
    const int i = obj ? FindEntry(obj) : -1;
    if (i >= 0) { g_e[i].anchored = false; g_e[i].dirty = true; }
}

namespace {
float g_sweepReq[3] = {};
int g_sweepReqN = 0;
ULONGLONG g_sweepReqMs = 0;
void QueueNear(const float c[3], float r, ULONGLONG now)
{
    static uintptr_t objs[512];
    const int n = BodyGrabObjectsNear(c, r, objs, 512);
    ++g_nQuery;
    for (int k = 0; k < n; ++k) {
        void* o = reinterpret_cast<void*>(objs[k]);
        if (!o) { continue; }
        const int i = FindEntry(o);
        if (i >= 0) { g_e[i].seenMs = now; continue; }
        int id = -1;
        if (!BodyGrabObjectId(o, &id) || GeoKnown(o, id)) { continue; }   // level geometry, classified before: never queued again
        bool queued = false;
        for (int q = 0; q < g_nPending && !queued; ++q) { queued = g_pending[q].obj == o; }
        if (!queued && g_nPending < kMaxPending) { g_pending[g_nPending++] = Pending{ o, id }; }
    }
}
}  // namespace

namespace { void StackTick(uintptr_t player, ULONGLONG now); }   // BK1, at the static swap below
void PropIndexTick(uintptr_t player)
{
    if (!PropIndex || !player || !Ready()) { return; }
    if (!g_init) { Init(); }
    const ULONGLONG now = GetTickCount64();
    float pp[3], pc[9];
    if (!RigGripWorldRead(0, pp, pc, nullptr) && !RigGripWorldRead(1, pp, pc, nullptr)) { return; }
    // 1. the sweep: one tile's query; new objects queued for classification, known ones marked seen
    if (now - g_sweepMs >= kSweepMs) {
        g_sweepMs = now;
        float off[3];
        propidx::TileOffset(g_tile, off);
        g_tile = (g_tile + 1) % 9;
        const float c[3] = { pp[0] + off[0], pp[1] + off[1], pp[2] + off[2] };
        QueueNear(c, propidx::kTileRadius, now);
    }
    // 1b. P3: a static just swapped for a physics object - its spot is swept three times over 0.3 s (the new object may take a frame)
    if (g_sweepReqN > 0 && now - g_sweepReqMs >= 100) {
        g_sweepReqMs = now;
        --g_sweepReqN;
        QueueNear(g_sweepReq, 1.5f, now);
    }
    StackTick(player, now);
    // 2. classify a budget of the queued (geometry already known is a hash probe and skipped inside)
    int budget = kClassifyBudget;
    while (g_nPending > 0 && budget > 0) {
        const Pending q = g_pending[--g_nPending];
        if (FindEntry(q.obj) >= 0) { continue; }
        Classify(player, q.obj, q.id, now);
        --budget;
    }
    if (g_nPending == kMaxPending) { g_nPending = 0; }   // never a backlog older than a sweep ring
    ThrownTick(pp);
    // 3. running props move: refresh their world boxes (round robin); a touched one is re-classified
    for (int n = 0, done = 0; n < kMaxProps && done < kRefreshBudget; ++n) {
        g_refreshAt = (g_refreshAt + 1) % kMaxProps;
        Entry& e = g_e[g_refreshAt];
        if (!e.obj) { continue; }
        if (!PhysAlive(e.obj, e.id, physguard::kIndexRecord)) { NoteDestroyed(e); Drop(g_refreshAt); ++g_nDeadSkips; ++done; continue; }   // gone: never probed
        if (e.dirty) {
            void* o = e.obj;
            const int id = e.id;
            Drop(g_refreshAt);
            Classify(player, o, id, now);
            ++done;
            continue;
        }
        if (!(e.kind & propidx::kRunning)) {
            // a frozen prop the GAME woke (a blast, a car): re-classified as running
            unsigned pend = 0;
            bool running = false;
            if (BodyGrabPhysProbe(e.obj, &pend, &running) == 1 && running) { e.dirty = true; }
            ++done;
            continue;
        }
        ApplyReal(e);   // a running prop keeps its real weight (one GetMass when it already has it)
        float mn[3], mx[3];
        if (ReadExt(g_extWorld, e.obj, mn, mx) && propidx::PropBox(mn, mx)) {
            std::memcpy(e.wmn, mn, sizeof(mn));
            std::memcpy(e.wmx, mx, sizeof(mx));
        }
        ++done;
    }
    // 4. liveness / distance (round robin): gone, or far behind the swept ring, or not seen for 3 s
    for (int n = 0, done = 0; n < kMaxProps && done < kAliveBudget; ++n) {
        g_aliveAt = (g_aliveAt + 1) % kMaxProps;
        Entry& e = g_e[g_aliveAt];
        if (!e.obj) { continue; }
        ++done;
        const float c[3] = { 0.5f * (e.wmn[0] + e.wmx[0]) - pp[0], 0.5f * (e.wmn[1] + e.wmx[1]) - pp[1], 0.5f * (e.wmn[2] + e.wmx[2]) - pp[2] };
        const bool tooFar = c[0] * c[0] + c[1] * c[1] + c[2] * c[2] > propidx::kKeepRadius * propidx::kKeepRadius;
        if (tooFar || now - e.seenMs > 3000) { Drop(g_aliveAt); }
        else if (!PhysAlive(e.obj, e.id, physguard::kIndexRecord)) { NoteDestroyed(e); Drop(g_aliveAt); }
    }
    // 5. the grid
    RebuildGrid();
    float mh = 1.0f;
    for (const Entry& e : g_e) {
        if (!e.obj) { continue; }
        const float h = 0.5f * std::sqrt((e.wmx[0] - e.wmn[0]) * (e.wmx[0] - e.wmn[0]) + (e.wmx[1] - e.wmn[1]) * (e.wmx[1] - e.wmn[1]) +
                                         (e.wmx[2] - e.wmn[2]) * (e.wmx[2] - e.wmn[2]));
        if (h > mh) { mh = h; }
    }
    g_maxHalf = mh;
    PropGuardTick(player);   // F1: anchored props put back, floating ones held down (on the fresh grid)
    if (now - g_statMs >= 15000) {
        g_statMs = now;
        unsigned run = 0, fz = 0;
        for (const Entry& e : g_e) { if (e.obj) { ((e.kind & propidx::kRunning) ? run : fz)++; } }
        LOG("[PROPINDEX] %d props (%u running, %u frozen) within %.0f m | %d level geometry remembered | last 15 s: %lu queries, %lu classified, "
            "%lu new geometry, %lu dropped, %lu DESTROYED by the game before a touch (skipped - test 28c's crash) | real weights: %u of the props "
            "catalogued (%u by the inventory's own mesh row, %u by its name tokens, %u by the old catalogue; engine's mass kept for %u broken pieces "
            "and %u kept classes / families), %lu masses and %lu centres of mass "
            "written | %u meshes UNLISTED so far (%u sightings) | mesh matches %u, cached %u", g_entryCount, run, fz,
            propidx::kKeepRadius, g_nGeo, g_nQuery, g_nClassified, g_nGeoNew, g_nDropped, g_nDeadSkips, CountReal(), CountSrc(1), CountSrc(2),
            CountSrc(3), CountSrc(4), CountSrc(5), g_nRealSet, g_nComSet, g_nUnlistedMeshes, g_nUnlistedSeen, g_findMisses, g_findHits);
        g_nQuery = g_nClassified = g_nGeoNew = g_nDropped = g_nDeadSkips = 0;
        g_nRealSet = g_nComSet = 0;
    }
}

int PropIndexNear(const float p[3], float r, unsigned kindMask, PropHit* out, int max)
{
    if (!PropIndex || !g_init || !p || !out || max <= 0) { return 0; }
    constexpr int kCap = 64;
    int idx[kCap];
    float dist[kCap];
    int count = 0;
    const int cap = max < kCap ? max : kCap;
    const float w = r + g_maxHalf;
    const int x0 = propidx::CellOf(p[0] - w), x1 = propidx::CellOf(p[0] + w);
    const int y0 = propidx::CellOf(p[1] - w), y1 = propidx::CellOf(p[1] + w);
    const int z0 = propidx::CellOf(p[2] - w), z1 = propidx::CellOf(p[2] + w);
    if ((x1 - x0 + 1) * (y1 - y0 + 1) * (z1 - z0 + 1) > 4096) { return 0; }   // a query far too wide for the grid
    for (int x = x0; x <= x1; ++x) {
        for (int y = y0; y <= y1; ++y) {
            for (int z = z0; z <= z1; ++z) {
                const uint64_t key = propidx::CellKey(x, y, z);
                uint32_t h = propidx::HashKey(key) & (kGridSlots - 1);
                int first = -1;
                for (int n = 0; n < kGridSlots; ++n, h = (h + 1) & (kGridSlots - 1)) {
                    if (g_grid[h] < 0) { break; }
                    if (g_gridKey[h] == key) { first = g_grid[h]; break; }
                }
                for (int i = first; i >= 0; i = g_e[i].gridNext) {
                    const Entry& e = g_e[i];
                    if (!(e.kind & kindMask)) { continue; }   // kindMask kWeapon alone = weapons only
                    float c[3];
                    const float d = propidx::BoxDist(p, e.wmn, e.wmx, c);
                    if (d <= r && BodyGrabObjectAlive(e.obj, e.id)) { propidx::InsertSorted(idx, dist, count, cap, i, d); }   // never a dead one
                }
            }
        }
    }
    for (int k = 0; k < count; ++k) {
        const Entry& e = g_e[idx[k]];
        PropHit& o = out[k];
        o = PropHit{};
        o.obj = e.obj;
        o.id = e.id;
        o.kind = e.kind;
        o.dist = propidx::BoxDist(p, e.wmn, e.wmx, o.closest);
        o.mass = e.mass;
        o.massGuessed = e.massGuessed;
        std::memcpy(o.wmn, e.wmn, sizeof(o.wmn));
        std::memcpy(o.wmx, e.wmx, sizeof(o.wmx));
        std::memcpy(o.lmn, e.lmn, sizeof(o.lmn));
        std::memcpy(o.lmx, e.lmx, sizeof(o.lmx));
        o.mesh = e.mesh;
        o.cls = e.cls;
        o.real = e.real.known;
        o.mat = static_cast<unsigned char>(e.real.mat);
        o.comUp = e.real.comUp;
        o.family = e.fam;
        o.src = e.src;
        o.anchored = e.anchored && PropAnchorSpiked;
        o.movable = !o.anchored && (e.fam < 0 || dlvr::propphys::Movable(kPp.fam[e.fam]));
    }
    return count;
}

void PropIndexWeighNow(void* obj)
{
    if (!PropIndex || !g_init || !obj) { return; }
    const int i = FindEntry(obj);
    if (i >= 0) { ApplyReal(g_e[i]); }
}

bool PropIndexGet(void* obj, PropHit* out)
{
    if (!PropIndex || !g_init || !obj || !out) { return false; }
    const int i = FindEntry(obj);
    if (i < 0 || !BodyGrabObjectAlive(g_e[i].obj, g_e[i].id)) { return false; }
    const Entry& e = g_e[i];
    *out = PropHit{};
    out->obj = e.obj;
    out->id = e.id;
    out->kind = e.kind;
    out->mass = e.mass;
    out->massGuessed = e.massGuessed;
    std::memcpy(out->wmn, e.wmn, sizeof(out->wmn));
    std::memcpy(out->wmx, e.wmx, sizeof(out->wmx));
    std::memcpy(out->lmn, e.lmn, sizeof(out->lmn));
    std::memcpy(out->lmx, e.lmx, sizeof(out->lmx));
    out->mesh = e.mesh;
    out->cls = e.cls;
    out->real = e.real.known;
    out->mat = static_cast<unsigned char>(e.real.mat);
    out->comUp = e.real.comUp;
    out->family = e.fam;
    out->src = e.src;
    out->anchored = e.anchored && PropAnchorSpiked;
    out->movable = !out->anchored && (e.fam < 0 || dlvr::propphys::Movable(kPp.fam[e.fam]));
    return true;
}

float PropIndexRealKg(void* obj)
{
    PropHit h;
    return PropIndexGet(obj, &h) && h.real ? h.mass : 0.0f;
}

float PropThrowSpeedCap(float kg, bool twoHands) { return propcat::ThrowSpeedCap(kg, twoHands); }

// ==== P1: what PHYSICS reads (propphys_logic.h does the maths) ====
bool PropIndexPhys(void* obj, PropPhysInfo* out)
{
    PropHit h;
    if (!out || !PropIndexGet(obj, &h)) { return false; }
    const dlvr::propphys::Summary s = dlvr::propphys::Summarize(kPp, h.family, h.mass, h.lmn, h.lmx);
    *out = PropPhysInfo{};
    out->family = s.family;
    out->key = s.family >= 0 ? kPp.fam[s.family].key : "";
    out->label = s.family >= 0 ? kPp.fam[s.family].label : "";
    out->real = h.real;
    out->massGuessed = h.massGuessed;
    out->kg = s.kg;
    for (int k = 0; k < 3; ++k) { out->com[k] = s.com[k]; out->inertia[k] = s.inertia[k]; out->lmn[k] = h.lmn[k]; out->lmx[k] = h.lmx[k]; }
    out->hold = s.hold;
    out->throwOne = s.throwOne;
    out->throwTwo = s.throwTwo;
    out->cls = s.cls;
    out->flags = s.flags;
    out->confidence = s.confidence;
    out->mesh = h.mesh;
    out->gameClass = h.cls;
    return true;
}

bool PropIndexContact(void* obj, const float worldPt[3], const float worldDir[3], PropContactInfo* out)
{
    PropHit h;
    if (!out || !worldPt || !PropIndexGet(obj, &h)) { return false; }   // PropIndexGet checks the object is alive
    float I[12];
    if (!ReadInvXf(obj, I)) { return false; }
    float p[3], n[3] = { 0, 0, 0 };
    for (int r = 0; r < 3; ++r) {
        p[r] = I[r * 4 + 0] * worldPt[0] + I[r * 4 + 1] * worldPt[1] + I[r * 4 + 2] * worldPt[2] + I[r * 4 + 3];
        if (worldDir) { n[r] = I[r * 4 + 0] * worldDir[0] + I[r * 4 + 1] * worldDir[1] + I[r * 4 + 2] * worldDir[2]; }
    }
    *out = PropContactInfo{};
    for (int k = 0; k < 3; ++k) { out->local[k] = p[k]; }
    const dlvr::propphys::Summary s = dlvr::propphys::Summarize(kPp, h.family, h.mass, h.lmn, h.lmx);
    out->effMass = dlvr::propphys::EffectiveMass(s.kg, s.inertia, s.com, p, n);
    out->kg = s.kg;
    out->family = h.family;
    if (h.family < 0) { return true; }   // no family: no part, material unknown
    const dlvr::propphys::Contact c = dlvr::propphys::ContactAt(kPp, kPp.fam[h.family], h.mass, h.lmn, h.lmx, p);
    if (c.part < 0) { return true; }
    out->part = c.part;
    out->role = c.role;
    out->partName = kPp.part[c.part].name;
    out->material = c.mat >= 0 ? kPp.mat[c.mat].name : "";
    out->surface = c.surface;
    out->hardness = c.hardness;
    out->restitution = c.restitution;
    out->friction = c.friction;
    out->partMass = c.partMass;
    out->share = c.share;
    out->dist = c.dist;
    out->brittle = c.brittle;
    out->flags = c.flags;
    return true;
}

int PropIndexDescribe(void* obj, const float worldPt[3], char* out, int n)
{
    if (!out || n <= 0) { return 0; }
    out[0] = 0;
    PropPhysInfo ph;
    if (!PropIndexPhys(obj, &ph)) { return 0; }
    PropContactInfo c;
    const bool hit = worldPt && PropIndexContact(obj, worldPt, nullptr, &c) && c.part >= 0;
    const int w = std::snprintf(out, static_cast<size_t>(n), "prop '%s' %s, %.1f kg %s%s%s%s%s", ph.mesh, ph.family >= 0 ? ph.key : "(no family)", ph.kg, ph.real ? "REAL" : ph.massGuessed ? "guessed" : "the engine's",
                                hit ? " | part " : "", hit ? c.partName : "", hit ? " of " : "", hit ? c.material : "");
    return w < 0 ? 0 : (w < n ? w : n - 1);
}

int PropIndexTakeBlasts(PropBlast* out, int max)
{
    const int n = g_nBlasts < max ? g_nBlasts : max;
    for (int i = 0; i < n; ++i) { out[i] = g_blasts[i]; }
    g_nBlasts = 0;
    return n;
}
float PropBlastImpulse(const PropBlast& b, float d)
{
    const dlvr::propphys::BlastRow r = { -1, b.preset, b.rangeM, b.ratio };
    return dlvr::propphys::BlastWakeImpulse(r, d);
}

int PropIndexHoldOf(void* obj)
{
    PropHit h;
    if (!PropIndexGet(obj, &h)) { return -1; }
    const propcat::Hold hold = h.family >= 0 ? dlvr::propphys::HoldFor(kPp.fam[h.family], h.mass) : propcat::HoldOf(h.mass);
    return static_cast<int>(hold);
}

void PropIndexExplain(void* obj, char* out, int n)
{
    if (!out || n <= 0) { return; }
    out[0] = 0;
    if (!obj) { std::snprintf(out, n, "no object"); return; }
    if (!Ready()) { std::snprintf(out, n, "the index is not ready"); return; }
    char cls[32], mesh[64];
    ClassOf(obj, cls, sizeof(cls));
    MeshOf(obj, mesh, sizeof(mesh));
    int id = -1;
    const bool hasId = BodyGrabObjectId(obj, &id);
    unsigned pend = 0;
    bool running = false;
    const int pr = BodyGrabPhysProbe(obj, &pend, &running);
    float mn[3] = {}, mx[3] = {};
    const bool box = ReadExt(g_extWorld, obj, mn, mx);
    const char* verdict;
    if (g_init && FindEntry(obj) >= 0) {
        verdict = "INDEXED as a prop";
    } else if (pr < 0) {
        verdict = "not a prop: the physics probe faulted";
    } else if (pr == 0) {
        verdict = "not a prop: no physics config (static scenery - the game never moves it)";
    } else if (pend != 4) {
        verdict = "not a prop: its physics config is not a single body (pending type is not 4)";
    } else if (BodyGrabIsAi(obj)) {
        verdict = "not a prop: an AI";
    } else if (!box || !propidx::PropBox(mn, mx)) {
        verdict = "not a prop: no usable world box (unreadable or over 12 m)";
    } else if (hasId && g_init && GeoKnown(obj, id)) {
        verdict = "a prop by the rules but REMEMBERED AS GEOMETRY (classified when it was not one yet)";
    } else {
        verdict = "a prop by the rules, not indexed yet (queued, or outside the swept ring)";
    }
    std::snprintf(out, n, "%s %p '%s' | probe %d, pending type %u, %s | box %.2f x %.2f x %.2f m | id %d | %s", cls, obj, mesh, pr, pend,
                  running ? "running" : "not running", box ? mx[0] - mn[0] : -1.0f, box ? mx[1] - mn[1] : -1.0f, box ? mx[2] - mn[2] : -1.0f,
                  hasId ? id : -1, verdict);
}


// ==== P2: what a hand is on when no object owns it (log-only research) ====
namespace {
using RayFn = unsigned char(__fastcall*)(void*, unsigned char, void*, const float*, float*, unsigned short, void*, unsigned, unsigned, int);
using GetLevelFn = void*(__fastcall*)(const void*);
using GetSimpleFn = void*(__fastcall*)(void*);
using SoIdFn = int(__fastcall*)(void*, const unsigned long long*);                    // +0xC8: handle -> id
using SoHandleFn = void*(__fastcall*)(void*, unsigned long long*, int);               // +0xD0: id -> handle (written to *out)
using SoTypeFn = int(__fastcall*)(void*, const unsigned long long*);                  // +0x80: handle -> its mesh-skin type
using SoNameFn = const char*(__fastcall*)(void*, int);                                // +0x88 mesh / +0x90 skin of a type
RayFn g_lvRay = nullptr;
GetLevelFn g_lvGetLevel = nullptr;
GetSimpleFn g_lvSimple = nullptr;
int g_lvState = 0;   // 0 not tried, 1 ready, -1 missing
bool LevelReady()
{
    if (g_lvState) { return g_lvState > 0; }
    HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    auto get = [&](const char* n) { return en ? GetProcAddress(en, n) : nullptr; };
    g_lvRay = reinterpret_cast<RayFn>(get("?Raytrace@IGSObject@@QEAAEEPEAUSCollision@@AEBVvec3@@AEAV3@GPEAVIControlObject@@IIH@Z"));
    g_lvGetLevel = reinterpret_cast<GetLevelFn>(get("?GetLevel@IGSObject@@QEBAPEAVILevel@@XZ"));
    g_lvSimple = reinterpret_cast<GetSimpleFn>(get("?GetSimpleObjects@ILevel@@QEAAPEAVISimpleObjects@@XZ"));
    g_lvState = g_lvRay && g_lvGetLevel && g_lvSimple ? 1 : -1;
    LOG("[PROPINDEX] level probe %s (Raytrace %s, GetLevel %s, GetSimpleObjects %s) - names the static mesh under a hand that holds no object",
        g_lvState > 0 ? "READY" : "*** OFF ***", g_lvRay ? "yes" : "NO", g_lvGetLevel ? "yes" : "NO", g_lvSimple ? "yes" : "NO");
    return g_lvState > 0;
}
// p is code / data inside a loaded module (a vtable and its slots must be)
bool InImage(const void* p)
{
    HMODULE m = nullptr;
    return p && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCSTR>(p), &m) && m;
}
bool CopyName(const char* src, char* out, size_t n)
{
    out[0] = 0;
    if (!src) { return false; }
    __try {
        size_t i = 0;
        for (; i + 1 < n && src[i]; ++i) {
            const char c = src[i];
            if (c < 32 || c > 126) { out[0] = 0; return false; }
            out[i] = c;
        }
        out[i] = 0;
        return i > 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { out[0] = 0; return false; }
}
// one ray: true = it hit; *owner = the hit's object (0 = level), *handle / *surf = SCollision +40 / +56
bool LevelRay(uintptr_t player, const float a[3], const float b[3], uintptr_t* owner, unsigned long long* handle, int* surf)
{
    alignas(16) unsigned char coll[128] = {};
    *reinterpret_cast<int*>(coll + 32) = -1;
    float en[3] = { b[0], b[1], b[2] };
    unsigned char r = 0;
    __try { r = g_lvRay(reinterpret_cast<void*>(player + 40), 0x37, coll, a, en, 0, reinterpret_cast<void*>(player + 24), 8u, 0u, 0); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    if (!r) { return false; }
    uintptr_t c = 0;
    std::memcpy(&c, coll + 0x18, sizeof(c));
    *owner = c > 24 ? c - 24 : 0;
    std::memcpy(handle, coll + 40, sizeof(*handle));
    std::memcpy(surf, coll + 56, sizeof(*surf));
    return true;
}
// the simple object behind a handle: id both ways, then its type's mesh and skin. SEH; every pointer checked to be in a module image.
const char* ReadSimple(uintptr_t player, unsigned long long handle, PropLevelHit* h)
{
    if (!handle) { return "the hit carries no handle (SCollision +40 is 0)"; }
    void* level = nullptr;
    void* so = nullptr;
    __try {
        level = g_lvGetLevel(reinterpret_cast<void*>(player + 40));
        so = level ? g_lvSimple(level) : nullptr;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return "GetLevel / GetSimpleObjects faulted"; }
    if (!so) { return "the level has no simple objects"; }
    void* const* vt = nullptr;
    __try { vt = *static_cast<void* const* const*>(so); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return "the simple objects' vtable is unreadable"; }
    if (!InImage(vt)) { return "the simple objects' vtable is not in a module"; }
    void* f[5] = {};
    __try { f[0] = vt[0xC8 / 8]; f[1] = vt[0xD0 / 8]; f[2] = vt[0x80 / 8]; f[3] = vt[0x88 / 8]; f[4] = vt[0x90 / 8]; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return "the simple objects' vtable slots are unreadable"; }
    for (void* x : f) { if (!InImage(x)) { return "a simple objects' vtable slot is not code in a module"; } }
    int id = -1;
    unsigned long long back = 0;
    __try {
        id = reinterpret_cast<SoIdFn>(f[0])(so, &handle);
        if (id >= 0) { reinterpret_cast<SoHandleFn>(f[1])(so, &back, id); }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return "the id <-> handle calls faulted (the handle guess is wrong)"; }
    if (id < 0) { return "the handle has no id (the handle guess is wrong)"; }
    if (back != handle) {
        h->id = id;
        return "the id does not lead back to the handle (the handle guess is wrong)";
    }
    h->id = id;
    int type = -1;
    const char* m = nullptr;
    const char* sk = nullptr;
    __try {
        type = reinterpret_cast<SoTypeFn>(f[2])(so, &handle);
        if (type >= 0) {
            m = reinterpret_cast<SoNameFn>(f[3])(so, type);
            sk = reinterpret_cast<SoNameFn>(f[4])(so, type);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return "the type / name calls faulted"; }
    if (type < 0 || !CopyName(m, h->mesh, sizeof(h->mesh))) { return "no mesh name for its type"; }
    CopyName(sk, h->skin, sizeof(h->skin));
    h->simple = true;
    return "";
}
}  // namespace

namespace { bool ExtraMap(uintptr_t player); }   // the map loads its own swap list (kPpDynExtraLevels)
bool PropIndexLevelAt(uintptr_t player, const float p[3], PropLevelHit* out, float maxM)
{
    if (!out) { return false; }
    *out = PropLevelHit{};
    if (!player || !p || !LevelReady() || !std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) { return false; }
    if (!(maxM > 0.02f)) { maxM = 0.02f; }
    if (maxM > 0.5f) { maxM = 0.5f; }
    // the axes first (down first: a hand reaching for something on the floor), then the 8 diagonals
    constexpr float k = 0.57735f;
    static const float kDir[14][3] = { { 0, -1, 0 }, { 1, 0, 0 }, { -1, 0, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0, 1, 0 },
                                       { k, -k, k }, { k, -k, -k }, { -k, -k, k }, { -k, -k, -k }, { k, k, k }, { k, k, -k }, { -k, k, k }, { -k, k, -k } };
    float best = 1e9f;
    for (const auto& d : kDir) {
        const float a[3] = { p[0] - d[0] * 0.03f, p[1] - d[1] * 0.03f, p[2] - d[2] * 0.03f };
        const float b[3] = { p[0] + d[0] * maxM, p[1] + d[1] * maxM, p[2] + d[2] * maxM };
        uintptr_t owner = 0;
        unsigned long long handle = 0;
        int surf = -1;
        if (!LevelRay(player, a, b, &owner, &handle, &surf) || owner) { continue; }
        // halve [-0.03, maxM] five times keeping the half that hits: the surface to ~1 cm
        float lo = -0.03f, hi = maxM;
        for (int it = 0; it < 5; ++it) {
            const float mid = 0.5f * (lo + hi);
            const float m[3] = { p[0] + d[0] * mid, p[1] + d[1] * mid, p[2] + d[2] * mid };
            uintptr_t o2 = 0;
            unsigned long long h2 = 0;
            int s2 = -1;
            if (LevelRay(player, a, m, &o2, &h2, &s2) && !o2) { hi = mid; handle = h2; surf = s2; } else { lo = mid; }
        }
        if (hi >= best) { continue; }
        best = hi;
        out->level = true;
        out->handle = handle;
        out->surf = surf;
        out->gap = hi > 0.0f ? hi : 0.0f;
        for (int q = 0; q < 3; ++q) { out->point[q] = p[q] + d[q] * hi; }
    }
    if (!out->level) { return false; }
    out->why = ReadSimple(player, out->handle, out);
    if (out->simple) { out->dyn = dlvr::propphys::DynObjFind(kPp, out->mesh, out->skin, &out->dynOther, ExtraMap(player)); }
    return true;
}

// ==== P3: the game's static -> physics swap, found at run time ====
namespace {
using ReplaceFn = void*(__fastcall*)(void* mgr, const unsigned long long* handle, int reason, void* existing);
using GetterFn = void*(__fastcall*)(void*);
ReplaceFn g_swapFn = nullptr;
uintptr_t g_swapGlobal = 0;
unsigned g_swapOff1 = 0, g_swapSlot = 0, g_swapOff2 = 0;
int g_swapState = 0;   // 0 not tried, 1 ready, -1 not found
const char* g_swapWhy = "";
bool Text(HMODULE m, const unsigned char** lo, const unsigned char** hi, const unsigned char** imgLo, const unsigned char** imgHi)
{
    const auto* b = reinterpret_cast<const unsigned char*>(m);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(b);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) { return false; }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(b + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) { return false; }
    *imgLo = b;
    *imgHi = b + nt->OptionalHeader.SizeOfImage;
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) {
            *lo = b + sec[i].VirtualAddress;
            *hi = *lo + sec[i].Misc.VirtualSize;
            return true;
        }
    }
    return false;
}
int32_t Rel(const unsigned char* p) { int32_t v; std::memcpy(&v, p, 4); return v; }
uint32_t U32(const unsigned char* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
// the function holding `site`: its unwind entry, chained entries followed to the primary
const unsigned char* FuncStart(const unsigned char* site)
{
    DWORD64 base = 0;
    PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(site), &base, nullptr);
    for (int guard = 0; rf && guard < 8; ++guard) {
        const auto* ui = reinterpret_cast<const unsigned char*>(base + rf->UnwindData);
        if (!((ui[0] >> 3) & UNW_FLAG_CHAININFO)) { return reinterpret_cast<const unsigned char*>(base + rf->BeginAddress); }
        const unsigned codes = ui[2];
        rf = reinterpret_cast<PRUNTIME_FUNCTION>(const_cast<unsigned char*>(ui + 4 + ((codes + 1) & ~1u) * 2));
    }
    return nullptr;
}
bool FindSwap()
{
    HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    const unsigned char *tLo = nullptr, *tHi = nullptr, *iLo = nullptr, *iHi = nullptr;
    if (!gd || !Text(gd, &tLo, &tHi, &iLo, &iHi)) { g_swapWhy = "gamedll_x64_rwdi.dll is not loaded"; return false; }
    static const char kStr[] = "DynamicObjectsManager::ReplaceStaticByPtr";
    const unsigned char* str = nullptr;
    for (const unsigned char* q = iLo; q + sizeof(kStr) <= iHi && !str; ++q) {
        if (q >= tLo && q < tHi) { q = tHi - 1; continue; }
        if (*q == 'D' && std::memcmp(q, kStr, sizeof(kStr)) == 0) { str = q; }
    }
    if (!str) { g_swapWhy = "its log string is not in gamedll"; return false; }
    const unsigned char* site = nullptr;
    for (const unsigned char* q = tLo; q + 7 <= tHi && !site; ++q) {   // lea r8, [rip + str]
        if (q[0] == 0x4C && q[1] == 0x8D && q[2] == 0x05 && q + 7 + Rel(q + 3) == str) { site = q; }
    }
    if (!site) { g_swapWhy = "nothing uses its log string"; return false; }
    const unsigned char* fn = FuncStart(site);
    // its prologue (test 31's build): mov [rsp+20h], rbx / mov [rsp+18h], r8d / mov [rsp+10h], rdx - the arguments it keeps
    static const unsigned char kPro[] = { 0x48, 0x89, 0x5C, 0x24, 0x20, 0x44, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10 };
    if (!fn || fn < tLo || std::memcmp(fn, kPro, sizeof(kPro)) != 0) { g_swapWhy = "its prologue is not the one expected (another game build?)"; return false; }
    // a caller that reaches the manager: mov rax,[rip+G] / mov rcx,[rax+A] ... call [rax+V] ... mov rcx,[rax+B] ... call fn
    for (const unsigned char* q = tLo + 0x40; q + 5 <= tHi; ++q) {
        if (q[0] != 0xE8 || q + 5 + Rel(q + 1) != fn) { continue; }
        for (const unsigned char* a = q - 0x40; a < q - 14; ++a) {
            if (!(a[0] == 0x48 && a[1] == 0x8B && a[2] == 0x05 && a[7] == 0x48 && a[8] == 0x8B && a[9] == 0x88)) { continue; }
            const unsigned char *v = nullptr, *b2 = nullptr;
            for (const unsigned char* c = a + 14; c < q - 6; ++c) {
                if (!v && c[0] == 0xFF && c[1] == 0x90) { v = c; }
                else if (v && !b2 && c[0] == 0x48 && c[1] == 0x8B && c[2] == 0x88) { b2 = c; }
            }
            if (!v || !b2) { continue; }
            g_swapGlobal = reinterpret_cast<uintptr_t>(a + 7 + Rel(a + 3));
            g_swapOff1 = U32(a + 10);
            g_swapSlot = U32(v + 2);
            g_swapOff2 = U32(b2 + 3);
            if (g_swapOff1 > 0x10000 || g_swapSlot > 0x2000 || (g_swapSlot & 7) || g_swapOff2 > 0x10000) { continue; }
            g_swapFn = reinterpret_cast<ReplaceFn>(const_cast<unsigned char*>(fn));
            return true;
        }
    }
    g_swapWhy = "no caller reaches the manager the expected way";
    return false;
}
bool SwapReady()
{
    if (g_swapState) { return g_swapState > 0; }
    bool ok = false;
    __try { ok = FindSwap(); }
    __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; g_swapWhy = "the code scan faulted"; }
    g_swapState = ok ? 1 : -1;
    HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    LOG("[PROPS] static swap %s - ReplaceStaticByPtr gamedll+%llX, manager = [gamedll+%llX] +0x%X -> vtable 0x%X() +0x%X%s%s", ok ? "READY" : "*** OFF ***",
        ok && gd ? static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g_swapFn) - reinterpret_cast<uintptr_t>(gd)) : 0ull,
        ok && gd ? static_cast<unsigned long long>(g_swapGlobal - reinterpret_cast<uintptr_t>(gd)) : 0ull, g_swapOff1, g_swapSlot, g_swapOff2,
        ok ? "" : ": ", ok ? "" : g_swapWhy);
    return ok;
}
// the RTTI class name of a polymorphic object (MSVC x64: vtable[-1] = the complete object locator)
bool RttiIs(void* obj, const char* name)
{
    __try {
        void* const* vt = *static_cast<void* const* const*>(obj);
        if (!InImage(vt)) { return false; }
        const auto* col = static_cast<const unsigned char*>(vt[-1]);
        HMODULE m = nullptr;
        if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(col), &m) || !m) {
            return false;
        }
        const auto* td = reinterpret_cast<const char*>(m) + U32(col + 12);
        return std::strcmp(td + 16, name) == 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void* Manager(const char** why)
{
    __try {
        void* g = *reinterpret_cast<void* const*>(g_swapGlobal);
        if (!g) { *why = "the game object is not there yet"; return nullptr; }
        void* a = *reinterpret_cast<void* const*>(static_cast<char*>(g) + g_swapOff1);
        if (!a) { *why = "no level session"; return nullptr; }
        void* const* vt = *static_cast<void* const* const*>(a);
        if (!InImage(vt) || !InImage(vt[g_swapSlot / 8])) { *why = "the session's vtable is not code"; return nullptr; }
        void* r = reinterpret_cast<GetterFn>(vt[g_swapSlot / 8])(a);
        if (!r) { *why = "the session gave no level"; return nullptr; }
        void* mgr = *reinterpret_cast<void* const*>(static_cast<char*>(r) + g_swapOff2);
        if (!mgr) { *why = "the level has no dynamic objects manager"; return nullptr; }
        if (!RttiIs(mgr, ".?AVDynamicObjectsManager@@")) { *why = "the object found is not a DynamicObjectsManager (RTTI)"; return nullptr; }
        return mgr;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { *why = "reaching the manager faulted"; return nullptr; }
}
propidx::SwapMemo g_swaps;        // BK2: what was asked, and what came of it
uintptr_t g_swapsPlayer = 0;      // ... in this player's level: an id means another object in the next one
// why the game says no to a declared mesh (scope: propphys_logic.h DynObjRow - 0 every map's list, 1 some maps' own, 2 ours)
// The name of the level the player is in, or "" (the engine's own two exports, as bedspawn.cpp uses them).
const char* LevelNameNow(uintptr_t player)
{
    using GetLevelFn = void*(__fastcall*)(const void*);
    using LevelNameFn = const char*(__fastcall*)(void*);
    static const HMODULE engine = GetModuleHandleA("engine_x64_rwdi.dll");
    static const GetLevelFn getLevel = engine ? reinterpret_cast<GetLevelFn>(GetProcAddress(engine, "?GetLevel@IGSObject@@QEBAPEAVILevel@@XZ")) : nullptr;
    static const LevelNameFn levelName = engine ? reinterpret_cast<LevelNameFn>(GetProcAddress(engine, "?GetLevelName@ILevel@@QEAAPEBDXZ")) : nullptr;
    static char s_name[64];
    s_name[0] = 0;
    if (!player || !getLevel || !levelName) { return s_name; }
    __try {
        void* lv = getLevel(reinterpret_cast<const void*>(player + 40));   // its IGSObject part (fasttravel.cpp kPlayerGs)
        const char* n = lv ? levelName(lv) : nullptr;
        for (int i = 0; n && i < 63 && n[i]; ++i) { s_name[i] = n[i]; s_name[i + 1] = 0; }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { s_name[0] = 0; }
    return s_name;
}
bool ExtraMap(uintptr_t player)
{
    const char* level = LevelNameNow(player);
    for (const char* e : kPpDynExtraLevels) { if (level[0] && _stricmp(e, level) == 0) { return true; } }
    return false;
}
// The bootstrap's verdict on Data3.pak, as camhook.cpp asks it: 1 this build's, -1 another, -2 unreadable, 0 not checked yet.
int Data3State()
{
    using StateFn = int(__cdecl*)();
    static StateFn s_fn = nullptr;
    if (!s_fn) { if (const HMODULE b = GetModuleHandleA("xinput1_3.dll")) { s_fn = reinterpret_cast<StateFn>(GetProcAddress(b, "DlvrData3State")); } }
    return s_fn ? s_fn() : propidx::kNoData3State;
}
const char* RefusedWhy(uintptr_t player, int dyn)
{
    const int scope = dyn >= 0 && dyn < kPp.nDyn ? kPp.dyn[dyn].scope : -1;
    const bool extra = ExtraMap(player);   // P16: this map loads its own list, which has the scope 1 rows
    const char* level = LevelNameNow(player);
    static char s_text[220];
    std::snprintf(s_text, sizeof(s_text), "the game refused%s%s (map '%s')", scope == 2 || (scope == 1 && level[0] && !extra) ? " - " : "",
                  scope == 2 ? propidx::Data3Text(Data3State()) : scope == 1 && level[0] && !extra ? "not on this map's list (only other maps' lists have it)" : "", level[0] ? level : "?");
    return s_text;
}
}  // namespace

bool PropIndexSwapStatic(uintptr_t player, const PropLevelHit& h, const char** why)
{
    const char* dummy = "";
    if (!why) { why = &dummy; }
    *why = "";
    if (!h.level || !h.simple || !h.handle) { *why = "not a simple object"; return false; }
    if (h.dyn < 0) { *why = h.dynOther >= 0 ? "declared only for another skin" : "declared by nobody (not the game, not our clutter list)"; return false; }
    if (player != g_swapsPlayer) { g_swaps.Clear(); g_swapsPlayer = player; }
    const ULONGLONG now = GetTickCount64();
    if (g_swaps.Ask(h.id, now) != propidx::SwapAsk::Try) { return false; }   // swapped, or refused a moment ago: nothing new to say
    static char s_why[280];
    const auto refused = [&](const char* w) {
        const unsigned n = g_swaps.Note(h.id, false, now);
        if (propidx::RefusalTold(n)) { std::snprintf(s_why, sizeof(s_why), "%s | refused %u time(s), asked again in %u s", w, n, propidx::kSwapAgainMs / 1000); *why = s_why; }
        else { *why = ""; }
        return false;
    };
    if (!player || !SwapReady()) { return refused(g_swapWhy); }
    const char* noMgr = "";
    void* mgr = Manager(&noMgr);
    if (!mgr) { return refused(noMgr); }
    // reason: the player's contact + the game's force bit (0x40: the declared reasons are not checked - the game's own callers pass 0x7FFF)
    const int reason = static_cast<int>(dlvr::propphys::kDynPlayer | 0x40u);
    void* made = nullptr;
    const unsigned long long handle = h.handle;
    __try { made = g_swapFn(mgr, &handle, reason, nullptr); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return refused("the game's swap faulted"); }
    if (!made) { return refused(RefusedWhy(player, h.dyn)); }
    g_swaps.Note(h.id, true, now);
    for (int k = 0; k < 3; ++k) { g_sweepReq[k] = h.point[k]; }
    g_sweepReqN = 3;
    g_sweepReqMs = 0;
    return true;
}

// ==== BK1: what rested on a block that was taken ====
// The swap turns one static into a prop; what stands on it stays part of the level and hangs in the air. So: the new prop is looked for in the index (it
// has a box there; the static had none), the statics whose underside is on its top are found by rays, and one that has no support left (propidx::
// StandsWithout) is swapped too - by the same call, with the same rules - woken, and asked the same question about what stands on it. One block is judged
// an update, kStackMost come loose for one that was taken. prop_stack_loose OFF: judged and told, nothing is changed.
namespace {
struct StackJob { char mesh[64] = {}; float at[3] = {}; ULONGLONG since = 0; bool loosened = false; };
struct Stack {
    StackJob q[propidx::kStackMost + 1]; int head = 0, n = 0;
    int ups[16] = {}; int nUps = 0;                         // settled in this take: loose, refused, not declared, too large
    int stood[16] = {}; int nStood = 0, jobStood = 0;       // kept their support when they were judged; asked again for the next block under them
    const void* gone[propidx::kStackMost + 1] = {}; int nGone = 0;   // the taken one and what came loose: no support any more, wherever they are now
    bool full = false;                                      // the cap: nothing more is judged, what came loose is still woken
    int loose = 0, refused = 0, undeclared = 0, large = 0, lost = 0;
    bool on = false;
    bool slow = false;                                      // MAIN 2026-12-21: a judging ran out of kStackBudgetMs, the rest is left as it stands
    float worstMs = 0.0f;                                   // the dearest update of this take
    char mesh[64] = {}; int id = -1;
} g_stack;
constexpr float kStackBudgetMs = 6.0f;                      // for one update: the rays were never measured in the game, and this is the game thread
LONGLONG g_stackT0 = 0;
float StackMs()
{
    static LARGE_INTEGER f = {};
    if (!f.QuadPart) { QueryPerformanceFrequency(&f); }
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<float>(static_cast<double>(t.QuadPart - g_stackT0) * 1000.0 / static_cast<double>(f.QuadPart));
}
uintptr_t g_stackPlayer = 0;
unsigned g_stackLines = 0;

void StackTaken(const PropLevelHit& h, ULONGLONG now, bool loosened)
{
    if (!loosened) { g_stack = Stack{}; g_stack.on = true; std::snprintf(g_stack.mesh, sizeof(g_stack.mesh), "%s", h.mesh); g_stack.id = h.id; }
    if (g_stack.n > propidx::kStackMost) { return; }
    StackJob& j = g_stack.q[g_stack.n++];
    j = StackJob{};
    std::snprintf(j.mesh, sizeof(j.mesh), "%s", h.mesh);
    for (int k = 0; k < 3; ++k) { j.at[k] = h.point[k]; }
    j.since = now;
    j.loosened = loosened;
}
bool StackGone(const void* o) { for (int i = 0; i < g_stack.nGone; ++i) { if (g_stack.gone[i] == o) { return true; } } return false; }
bool Among(const int* ids, int n, int id) { for (int i = 0; i < n; ++i) { if (ids[i] == id) { return true; } } return false; }
// The first LEVEL thing on a vertical ray, past what came loose (StackGone) and past the static skipId. *other = another object was met first.
bool StackRay(uintptr_t player, float x, float z, float y0, float y1, int skipId, bool* other, PropLevelHit* out)
{
    *other = false;
    const float step = y1 > y0 ? 0.005f : -0.005f;
    for (int k = 0; k < 4 && (y1 - y0) * step > 0.0f; ++k) {
        const float a[3] = { x, y0, z }, b[3] = { x, y1, z };
        uintptr_t owner = 0;
        unsigned long long handle = 0;
        int surf = -1;
        if (!LevelRay(player, a, b, &owner, &handle, &surf)) { return false; }
        float lo = 0.0f, hi = 1.0f;      // where: halved, as PropIndexLevelAt does (the ray gives no point here)
        for (int i = 0; i < 5; ++i) {
            const float mid = 0.5f * (lo + hi), m[3] = { x, y0 + (y1 - y0) * mid, z };
            uintptr_t o2 = 0;
            unsigned long long h2 = 0;
            int s2 = -1;
            if (LevelRay(player, a, m, &o2, &h2, &s2)) { hi = mid; owner = o2; handle = h2; surf = s2; } else { lo = mid; }
        }
        const float y = y0 + (y1 - y0) * hi;
        if (owner && !StackGone(reinterpret_cast<const void*>(owner))) { *other = true; return false; }
        if (!owner) {
            PropLevelHit h;
            h.level = true;
            h.handle = handle;
            h.surf = surf;
            h.point[0] = x; h.point[1] = y; h.point[2] = z;
            h.why = ReadSimple(player, handle, &h);
            if (!h.simple || h.id != skipId) { *out = h; return true; }
        }
        y0 = y + step;
    }
    return false;
}
// Is `up` (its underside at up.point[1], on the box mn..mx) still held up without what came loose? 1 yes, 0 no, -1 larger than what was looked at, -2 no time left.
int StackStands(uintptr_t player, const PropLevelHit& up, const float mn[3], const float mx[3])
{
    static propidx::FootPt pt[propidx::kStackGrid * propidx::kStackGrid];
    const float y = up.point[1], mid = 0.5f * (propidx::kStackGrid - 1);
    for (int wide = 0; wide < 2; ++wide) {
        const float reach = (wide ? 3.0f : 1.6f) * std::fmax(mx[0] - mn[0], mx[2] - mn[2]);   // from the hit, which lies on the taken block
        int n = 0;
        bool edge = false;
        for (int ix = 0; ix < propidx::kStackGrid && !edge; ++ix) {
            if (StackMs() > kStackBudgetMs) { return -2; }
            for (int iz = 0; iz < propidx::kStackGrid && !edge; ++iz) {
                const float x = up.point[0] + (ix - mid) / mid * reach, z = up.point[2] + (iz - mid) / mid * reach;
                PropLevelHit h;
                bool other = false;
                if (!StackRay(player, x, z, y - 0.03f, y + 0.03f, -1, &other, &h) || !h.simple || h.id != up.id) { continue; }
                edge = propidx::StackEdge(ix, iz);
                propidx::FootPt& f = pt[n++];
                f.x = x;
                f.z = z;
                f.held = StackRay(player, x, z, y + 0.02f, y - 0.05f, up.id, &other, &h) || other;
            }
        }
        if (!edge) { return propidx::StandsWithout(pt, n) ? 1 : 0; }
    }
    return -1;
}
void StackDone(const char* how)
{
    const Stack& s = g_stack;
    int stand = 0;
    for (int i = 0; i < s.nStood; ++i) { stand += !Among(s.ups, s.nUps, s.stood[i]) && !Among(s.stood, i, s.stood[i]); }   // stood at first, and still
    const int met = stand + s.loose + s.refused + s.undeclared + s.large;
    if (g_stackLines < 100) {
        ++g_stackLines;
        // [PROBE: PROPS] gate=heavy_props  site=FLAT  log-only=no
        LOG("[PROPS] STACK '%s' #%d taken: %d static(s) on it and on what came loose - %d keep their support, %d %s, %d refused by the game, %d declared by nobody, "
            "%d too large to judge | the dearest update %.2f ms%s%s", s.mesh, s.id, met, stand, s.loose, PropStackLoose ? "CAME LOOSE" : "WOULD come loose (prop_stack_loose is off)", s.refused,
            s.undeclared, s.large, static_cast<double>(s.worstMs), how[0] ? " | " : "", how);
    }
    g_stack = Stack{};
}
void StackStep(uintptr_t player, ULONGLONG now)
{
    if (player != g_stackPlayer) { g_stackPlayer = player; g_stack = Stack{}; }
    Stack& s = g_stack;
    if (!s.on) { return; }
    if (s.head >= s.n) { StackDone(s.slow ? "*** out of time: the rest is left ***" : s.full ? "the cap: the rest is left" : s.lost ? "a loosened one was not found again" : ""); return; }
    StackJob& j = s.q[s.head];
    PropHit hits[8], t;
    const int n = PropIndexNear(j.at, 0.10f, propidx::kAnyPhys, hits, 8);
    for (int i = 0; i < n && !t.obj; ++i) { if (hits[i].obj && _stricmp(hits[i].mesh, j.mesh) == 0) { t = hits[i]; } }
    if (!t.obj) {
        if (now - j.since > 600 + 200ull * s.head) { ++s.head; ++s.lost; if (!j.loosened) { StackDone("*** the new prop was not found within 0.6 s: nothing judged ***"); } }
        return;
    }
    if (!StackGone(t.obj) && s.nGone < propidx::kStackMost + 1) { s.gone[s.nGone++] = t.obj; }
    const float top = t.wmx[1];
    for (int i = 0; i < 25 && !s.full; ++i) {
        const float x = t.wmn[0] + (t.wmx[0] - t.wmn[0]) * (0.1f + 0.2f * (i % 5)), z = t.wmn[2] + (t.wmx[2] - t.wmn[2]) * (0.1f + 0.2f * (i / 5));
        PropLevelHit up;
        bool other = false;
        if (!StackRay(player, x, z, top - 0.03f, top + propidx::kStackTouchM, -1, &other, &up) || !up.simple) { continue; }
        if (Among(s.ups, s.nUps, up.id) || Among(s.stood + s.jobStood, s.nStood - s.jobStood, up.id)) { continue; }   // settled, or judged for this block
        if (s.nUps >= 16 || s.nStood >= 16) { s.full = true; break; }
        up.dyn = dlvr::propphys::DynObjFind(kPp, up.mesh, up.skin, &up.dynOther, ExtraMap(player));
        const int stands = up.dyn < 0 ? 0 : StackStands(player, up, t.wmn, t.wmx);
        if (stands == -2) { s.slow = s.full = true; return; }
        if (up.dyn >= 0 && stands > 0) { s.stood[s.nStood++] = up.id; return; }   // one an update
        s.ups[s.nUps++] = up.id;
        const char* why = "";
        if (up.dyn < 0) { ++s.undeclared; }
        else if (stands < 0) { ++s.large; }
        else if (!PropStackLoose) { ++s.loose; }
        else if (!PropIndexSwapStatic(player, up, &why)) { ++s.refused; }
        else {
            StackTaken(up, now, true);
            s.full = ++s.loose >= propidx::kStackMost;
        }
        return;
    }
    // what stood on it is judged. A loosened one may lie asleep where it hung: woken last, by the player's doing (the pile guard asks who)
    if (j.loosened && !(t.kind & propidx::kRunning) && !t.anchored) {
        const char* why = "";
        PropGuardWrote(t.obj, propguard::kGrip);
        BodyGrabWakePhysics(t.obj, &why);
        PropIndexTouch(t.obj);
    }
    s.jobStood = s.nStood;
    ++s.head;
}
void StackTick(uintptr_t player, ULONGLONG now)
{
    if (!g_stack.on) { g_stackPlayer = player; return; }
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    g_stackT0 = t.QuadPart;
    StackStep(player, now);
    if (g_stack.on) { g_stack.worstMs = std::fmax(g_stack.worstMs, StackMs()); }
}
}  // namespace
void PropIndexStackTaken(const PropLevelHit& h) { StackTaken(h, GetTickCount64(), false); }

int PropIndexDynScope(const PropLevelHit& h) { return h.dyn >= 0 && h.dyn < kPp.nDyn ? kPp.dyn[h.dyn].scope : -1; }
// P16 (round 17b): the list a declared mesh is on, by the map the player is in, with the map's name (propidx::ListOf). Game thread; one static text.
const char* PropIndexListText(uintptr_t player, int scope)
{
    const bool extra = ExtraMap(player);
    const char* level = LevelNameNow(player);
    const propidx::List l = propidx::ListOf(scope, level[0] != 0, extra);
    static char s_text[160];
    if (level[0] && l != propidx::List::Ours) { std::snprintf(s_text, sizeof(s_text), "%s, map '%s'", propidx::ListText(l), level); }
    else { std::snprintf(s_text, sizeof(s_text), "%s", propidx::ListText(l)); }
    return s_text;
}

bool PropIndexHandleAt(void* obj, const float worldPt[3], float maxM, float outWorld[3], const char** partName)
{
    PropHit h;
    if (!obj || !worldPt || !outWorld || !PropIndexGet(obj, &h) || h.family < 0) { return false; }
    float I[12];
    if (!ReadInvXf(obj, I)) { return false; }
    float p[3];
    for (int r = 0; r < 3; ++r) { p[r] = I[r * 4 + 0] * worldPt[0] + I[r * 4 + 1] * worldPt[1] + I[r * 4 + 2] * worldPt[2] + I[r * 4 + 3]; }
    float at[3];
    const int part = dlvr::propphys::HandleNear(kPp, kPp.fam[h.family], h.lmn, h.lmx, p, maxM, at);
    if (part < 0) { return false; }
    // local -> world: the inverse of a rigid [R | t] is [R^T | -R^T t]
    const float d[3] = { at[0] - I[3], at[1] - I[7], at[2] - I[11] };
    for (int c = 0; c < 3; ++c) { outWorld[c] = I[0 * 4 + c] * d[0] + I[1 * 4 + c] * d[1] + I[2 * 4 + c] * d[2]; }
    if (partName) { *partName = kPp.part[part].name; }
    return true;
}

void PropIndexLevelExplain(uintptr_t player, const PropLevelHit& h, char* out, int n)
{
    if (!out || n <= 0) { return; }
    out[0] = 0;
    if (!h.level) { std::snprintf(out, n, "no level geometry"); return; }
    if (!h.simple) {
        std::snprintf(out, n, "level geometry, not read as a simple object: %s (SCollision +40 %llx, +56 %d, id %d)", h.why, h.handle, h.surf, h.id);
        return;
    }
    char rs[96];
    auto reasons = [&](unsigned r) {
        static const char* const kN[] = { "shot", "player", "vehicle", "envtarget", "melee", "explosion", "", "ai", "armored", "spawn" };
        rs[0] = 0;
        size_t at = 0;
        for (int i = 0; i < 10; ++i) {
            if (!(r & (1u << i)) || !kN[i][0]) { continue; }
            const int w = std::snprintf(rs + at, sizeof(rs) - at, "%s%s", at ? "|" : "", kN[i]);
            if (w < 0 || static_cast<size_t>(w) >= sizeof(rs) - at) { break; }
            at += static_cast<size_t>(w);
        }
        if (!at) { std::snprintf(rs, sizeof(rs), "never"); }
        return rs;
    };
    const dlvr::propphys::Lookup lk = dlvr::propphys::Find(kPp, h.mesh);
    const char* fam = lk.family >= 0 ? kPp.fam[lk.family].key : "(no family)";
    const char* level = LevelNameNow(player);
    const char* map = level[0] ? level : "?";
    if (h.dyn >= 0) {
        const auto& r = kPp.dyn[h.dyn];
        std::snprintf(out, n, "static mesh '%s' skin '%s' (simple object #%d, %s) %.2f m away - %s: becomes %s on %s (a squeeze forces it)", h.mesh, h.skin, h.id,
                      fam, h.gap, PropIndexListText(player, r.scope), r.cls, reasons(r.reason));   // P16: by the map
        const propidx::SwapMemo::Row* row = g_swaps.Find(h.id);   // BK2: it was asked, and the answer
        const size_t at = std::strlen(out);
        if (row && !row->done && at + 1 < static_cast<size_t>(n)) { std::snprintf(out + at, n - at, " | REFUSED %u time(s): %s", row->refused, RefusedWhy(player, h.dyn)); }
    } else if (h.dynOther >= 0) {
        const auto& r = kPp.dyn[h.dynOther];
        std::snprintf(out, n, "static mesh '%s' skin '%s' (simple object #%d, %s) %.2f m away - declared only for skin '%s' (%s on %s): placed with this "
                      "skin it can never move, map '%s'", h.mesh, h.skin, h.id, fam, h.gap, r.skin, r.cls, reasons(r.reason), map);
    } else {
        std::snprintf(out, n, "static mesh '%s' skin '%s' (simple object #%d, %s) %.2f m away - declared by nobody: it can never move, map '%s'", h.mesh, h.skin, h.id, fam, h.gap, map);
    }
}

float PropIndexStackedKg(void* obj, int* count, float* ownKg)
{
    if (count) { *count = 0; }
    if (ownKg) { *ownKg = 0.0f; }
    if (!g_init || !obj) { return 0.0f; }
    const int bi = FindEntry(obj);
    if (bi < 0) { return 0.0f; }
    const Entry& b = g_e[bi];
    if (ownKg) { *ownKg = b.mass; }
    dlvr::propphys::WBox base;
    std::memcpy(base.mn, b.wmn, sizeof(base.mn));
    std::memcpy(base.mx, b.wmx, sizeof(base.mx));
    base.kg = b.mass;
    // the props near its top: a sphere over the box and 2 m above it (a stack is rarely taller)
    const float c[3] = { 0.5f * (b.wmn[0] + b.wmx[0]), b.wmx[1] + 1.0f, 0.5f * (b.wmn[2] + b.wmx[2]) };
    const float r = 0.5f * std::sqrt((b.wmx[0] - b.wmn[0]) * (b.wmx[0] - b.wmn[0]) + (b.wmx[2] - b.wmn[2]) * (b.wmx[2] - b.wmn[2])) + 1.5f;
    PropHit hits[32];
    const int n = PropIndexNear(c, r, propidx::kAnyPhys, hits, 32);
    dlvr::propphys::WBox others[32];
    int m = 0;
    for (int i = 0; i < n; ++i) {
        if (hits[i].obj == obj || (hits[i].kind & propidx::kWeapon) || std::strncmp(hits[i].cls, "AIRelict", 8) == 0) { continue; }   // gore is no load
        std::memcpy(others[m].mn, hits[i].wmn, sizeof(others[m].mn));
        std::memcpy(others[m].mx, hits[i].wmx, sizeof(others[m].mx));
        others[m].kg = hits[i].mass;
        ++m;
    }
    return dlvr::propphys::StackedKg(base, others, m, count);
}

}  // namespace dlvr
