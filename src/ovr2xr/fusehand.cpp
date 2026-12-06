// fusehand.cpp - the safe-zone fuse panel by hand: two fuses stand on the box (drawn from a distance), the hand takes one, pushes it
// into a socket and twists it in; both seated -> the game's own TurnOn.
// Spec docs/superpowers/specs/2026-12-04-fuse-panel-by-hand-design.md (APPROVED 2026-12-04); plan
// docs/superpowers/plans/2026-12-04-fuse-panel-by-hand.md Tasks 5-6; trace docs/traces/20261204_1118_fuse_hand.md.
// Static reads it rests on: ghidra-project/ENGINE_ARCHITECTURE.md "FUSE PANEL TURN-ON FROM CODE - read 2026-12-04" and
// "PhysicalSwitchDI LAYOUT - read 2026-12-04" (OUR gamedll 97046bba). Every game effect is a call the game makes: the engine's element
// exports (the lids' writes), +B9B930 (the execute) and +EF4430 (the stage jump) - no game field is written.
// Threads: FuseHandOnNearby = HUD (NearbyHook); FuseHandTick = game (LidHandTick, boneblend.cpp BowDrawTick); the two share two
// seqlocks (gathered panels HUD -> game, ready panels game -> HUD) and g_hold / g_busy (game -> any reader).
#include "fusehand.h"

#include "boneblend.h"      // RigGripWorldRead, RigDrawnHolderRead (game world; the drawn hand's grip socket)
#include "camhook.h"        // BoneProbeCapturedModel (the PlayerDI - the level stamp and the level query)
#include "controllers.h"    // GetControllerSqueeze, PulseController
#include "fusehand_logic.h"
#include "lidhand.h"        // LidByHand - this feature rides it (spec 4.6)
#include "lidhand_logic.h"  // Compose34, InvRigid34, CheckSlot, StampChange (the lids' instance check)
#include "rtti_vtable.h"    // RttiFindVtable
#include "twohand.h"        // RigTwoHandHaptic - the buzz strength (the lids' haptic, no new key)

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>

#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

#if __has_include("../common/buildrva.h")
#include "../common/buildrva.h"
#define DLVR_FUSE_GD_RVA(rva) ::dlvr::buildrva::Gd(rva)
#else
#define DLVR_FUSE_GD_RVA(rva) (rva)
#endif

namespace dlvr {

namespace {

namespace fh = fusehand;
namespace lh = lidhand;

// ---- OUR gamedll 97046bba ----
constexpr uintptr_t kExecuteRva = 0xB9B930;     // sub_180B9B930(player, trigger, info) - the game's execute (lidhand.cpp kExecuteRva)
constexpr uintptr_t kJumpRva = 0xEF4430;        // sub_180EF4430(obj) - the CURRENT state's stage, jump + force (ENGINE_ARCHITECTURE :13900)
constexpr uintptr_t kSwitchVtWant = 0x16ADF98;  // PhysicalSwitchDI's primary vftable (Task 3) - logged against the RTTI result
constexpr size_t    kCtlObjOff = 24;            // IControlObject (Task 3: the query's entry - 24 = the object)
constexpr size_t    kGsoOff = 40;               // IGSObject (Task 3)
constexpr size_t    kStateOff = 824;            // *(uint*)(obj+824) = vfunc +1560 +A57BF0 (Task 3): 3 = on, 4 = off
constexpr size_t    kRecLevelOff = 72, kLevelNextIdOff = 3452;   // the lids' level stamp (lidhand.cpp :160)
constexpr size_t    kPickHolderOff = 5272, kPickOff = 5280;      // the player's pick (lidhand.cpp :1757)
constexpr size_t    kCanExecSlotOff = 1048;     // vfunc +1048 = +A57710 CanExecute (Task 3)
constexpr int       kStateOn = 3, kStateOffV = 4;
constexpr int       kActionTurnOn = 14;         // +A575B0: state 4 -> 14 (TurnOn), state 3 -> 15
constexpr float     kGrip = 0.5f;               // ovr2xr.cpp's vr_grip threshold (lidhand.cpp kGrip)
constexpr float     kReachM = 0.20f;            // the hand's grip point within this of a fuse takes it (the lids' edge reach, kLidEdgeReachM)
constexpr float     kPullOutM = 0.10f;          // a held fuse in a socket: the hand this far from where it was at the snap -> out again (my call)
constexpr ULONGLONG kTurnRetryMs = 1000;        // a TurnOn call that left the panel OFF waits this long before the next (my call)
constexpr int       kMaxCache = 4;              // panels kept at once (two are never within a few m of each other)
constexpr int       kMaxPub = 8;                // gathered switches published per HUD call
constexpr int       kMaxReject = 16;            // switches identified as NOT a handled panel (not re-identified)
constexpr int       kMaxHits = 256;             // query entries looked at
constexpr const char* kPanelMesh = "circuit_box_fuse_panel_a";
constexpr const char* kBoneName[2] = { "bone_fuse_01", "bone_fuse_02" };
constexpr const char* kSideName[2] = { "right", "left" };

struct UseInfo {   // lidhand.cpp :180 - as the game builds it
    void*         actor;
    int           slot;
    float         f0;
    float         f1;
    unsigned char flags;
    unsigned char pad[3];
    float         v[4];
};
struct StrBase { char* p; unsigned size; unsigned cap; };
struct EngineVec { void** data; unsigned count; unsigned capacity; };   // bodygrab.cpp :472

using SetLocalFn = void(__fastcall*)(void* model, int elem, const float* m);
using GetLocalFn = const float*(__fastcall*)(void* model, int elem);
using GetIdFn = int(__fastcall*)(void* model, const char* name);
using GetWorldElemFn = const float*(__fastcall*)(void* model, int elem);
using GetParentFn = int(__fastcall*)(void* model, int elem);
using GetMeshNameFn = StrBase*(__fastcall*)(void* model, StrBase* out);
using GetXformFn = const float*(__fastcall*)(void* co);
using FindRadiusFn = bool(__fastcall*)(void* level, EngineVec* out, const float* c, float r, const void* cls, bool exact, int* n);
using GetLevelFn = void*(__fastcall*)(const void* gso);
using ObjIdFn = int(__fastcall*)(const void* gso);
using ObjFlagFn = bool(__fastcall*)(const void* gso);
using ExecuteFn = void(__fastcall*)(void* player, void* trigger, UseInfo* info);
using JumpFn = char(__fastcall*)(void* obj);
using CanExecFn = bool(__fastcall*)(void* trigger, int action, UseInfo* info);

SetLocalFn     g_setLocal = nullptr;
GetLocalFn     g_getLocal = nullptr;
GetIdFn        g_getId = nullptr;
GetWorldElemFn g_getWorldElem = nullptr;
GetParentFn    g_getParent = nullptr;
GetMeshNameFn  g_getMeshName = nullptr;
GetXformFn     g_getXform = nullptr;
FindRadiusFn   g_findRadius = nullptr;
GetLevelFn     g_getLevel = nullptr;
ObjIdFn        g_objId = nullptr;
ObjFlagFn      g_objDying = nullptr, g_objDead = nullptr;
ExecuteFn      g_execute = nullptr;
JumpFn         g_jump = nullptr;           // null = its head bytes differ: the TurnOn plays the game's clip from its start (named)
uintptr_t      g_vtSwitch = 0;
volatile LONG  g_ready = 0;                // 0 not tried, 1 ready, -1 refused (named once); written by the game thread only
void* volatile g_player = nullptr;         // the PlayerDI NearbyHook was called with (the execute's actor)
EngineVec      g_vec = {};                 // game thread only; grown by the engine, kept (bodygrab's rule)

// ---- HUD -> game: the gathered switches (seqlock) ----
volatile LONG g_pubSeq = 0;
int   g_pubN = 0;
void* g_pub[kMaxPub] = {};
// ---- game -> HUD: the panels READY and OFF (seqlock) ----
volatile LONG g_readySeq = 0;
int   g_readyN = 0;
void* g_readyObj[kMaxCache] = {};
// ---- game -> any reader ----
volatile LONG g_hold[2] = {};
volatile LONG g_busy[2] = {};
volatile LONG g_nNull = 0;

struct Panel {
    void* obj = nullptr;
    int   gid = -1;
    bool  gidOk = false;
    int   row = -1;
    int   bone[2] = { -1, -1 };
    fh::Fuse f[2];
    int   owner[2] = { -1, -1 };   // the hand holding fuse k (-1 = none)
    bool  refused = false;         // a write / read faulted on it: not ready, the game's press stays (spec 4.3)
    bool  on = false;
    bool  wrote[2] = {};
    float last[2][12] = {};
    LONG  nOverwrite = 0;
    bool  overwriteSaid = false;
    bool  firstWriteSaid = false;
    bool  turnFault = false;
    bool  turnWaitSaid = false;
    ULONGLONG turnMs = 0;
    int   nTurn = 0;
    bool  stateSaid = false;
};
Panel g_p[kMaxCache];
struct Reject { void* obj; int gid; bool gidOk; };
Reject g_rej[kMaxReject] = {};
int    g_rejNext = 0;
ULONGLONG g_searchMs = 0;
ULONGLONG g_rowSearchMs[fh::kPanelRows] = {};
bool   g_rowRefused[fh::kPanelRows] = {};

struct FuseHandState {   // not "Hand": controllers.h's enum dlvr::Hand
    int   panel = -1, fuse = -1;
    float rel[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };   // the fuse's world in the drawn holder's frame at the grab
    bool  prevDown = false;
    float snapPos[3] = {};         // the grip point when the fuse went into / was taken in its socket
    float rPrev[9] = {};           // the holder's rotation last tick (the twist's per-tick roll)
    bool  haveRPrev = false;
};
FuseHandState g_h[2];

// ---- SEH-guarded game access (no C++ objects in these frames) ----
bool ReadPtr(uintptr_t a, uintptr_t* out)
{
    __try { *out = *reinterpret_cast<const uintptr_t*>(a); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool ReadI32(uintptr_t a, int* out)
{
    __try { *out = *reinterpret_cast<const int*>(a); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool IsVt(void* obj, uintptr_t vt)
{
    uintptr_t v = 0;
    return obj && vt && ReadPtr(reinterpret_cast<uintptr_t>(obj), &v) && v == vt;
}
int State(void* obj)
{
    int s = -1;
    return ReadI32(reinterpret_cast<uintptr_t>(obj) + kStateOff, &s) ? s : -1;
}
bool ObjIdentity(void* obj, int* id, bool* dying)
{
    if (!obj || !g_objId || !g_objDying || !g_objDead) { return false; }
    __try {
        const void* g = static_cast<const char*>(obj) + kGsoOff;
        *id = g_objId(g);
        *dying = g_objDying(g) || g_objDead(g);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool LevelStamp(const void* player, uintptr_t* level, int* next)
{
    uintptr_t rec = 0, lv = 0;
    int n = 0;
    if (!player || !ReadPtr(reinterpret_cast<uintptr_t>(player) + kGsoOff + 32, &rec) || !rec || !ReadPtr(rec + kRecLevelOff, &lv) ||
        !lv || !ReadI32(lv + kLevelNextIdOff, &n)) {
        return false;
    }
    *level = lv;
    *next = n;
    return true;
}
bool SafeMeshName(void* obj, char* out, size_t n)
{
    // the returned string is NOT freed (the engine's heap is not ours to free into) - once per identified object (lidhand's rule)
    __try {
        StrBase s{};
        g_getMeshName(obj, &s);
        if (!s.p) { return false; }
        strncpy_s(out, n, s.p, _TRUNCATE);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeElemId(void* obj, const char* name, int* out)
{
    __try { *out = g_getId(obj, name); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeXform(void* obj, float out[12])
{
    __try {
        const float* m = g_getXform(static_cast<char*>(obj) + kCtlObjOff);
        if (!m) { return false; }
        memcpy(out, m, 12 * sizeof(float));
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeLocal(void* obj, int elem, float out[12])
{
    __try {
        const float* m = g_getLocal(obj, elem);
        if (!m) { return false; }
        memcpy(out, m, 12 * sizeof(float));
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeSetLocal(void* obj, int elem, const float m[12])
{
    __try { g_setLocal(obj, elem, m); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The fuse bone's PARENT frame in world: its parent element's world, or the object's world xform at root level (lidhand.cpp :478).
bool SafeParentWorld(void* obj, int elem, float out[12])
{
    __try {
        const int p = g_getParent(obj, elem);
        const float* m = p >= 0 ? g_getWorldElem(obj, p) : g_getXform(static_cast<char*>(obj) + kCtlObjOff);
        if (!m) { return false; }
        memcpy(out, m, 12 * sizeof(float));
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool LevelOf(const void* player, void** level)
{
    __try { *level = g_getLevel(static_cast<const char*>(player) + kGsoOff); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool QueryRadius(void* level, const float c[3], float r)
{
    __try { return g_findRadius(level, &g_vec, c, r, nullptr, false, nullptr); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void FillInfo(UseInfo* info, void* player)
{
    memset(info, 0, sizeof(*info));
    info->actor = player;
    info->slot = 0;          // +A575B0 derives 14 (TurnOn) from state 4 only with slot 0
    info->f0 = 0.1f;
    info->f1 = 2.6f;
    info->v[0] = 1.5707964f; info->v[1] = 1.5707964f; info->v[2] = 1.0f; info->v[3] = 1.0f;
}
bool SafeCanExecute(void* trig, UseInfo* info, int action, bool* out)
{
    __try {
        uintptr_t vt = 0, fn = 0;
        if (!ReadPtr(reinterpret_cast<uintptr_t>(trig), &vt) || !ReadPtr(vt + kCanExecSlotOff, &fn) || !fn) { return false; }
        *out = reinterpret_cast<CanExecFn>(fn)(trig, action, info);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeExecute(void* player, void* trig, UseInfo* info)
{
    __try { g_execute(player, trig, info); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeJump(void* obj, char* out)
{
    if (!g_jump) { return false; }
    __try { *out = g_jump(obj); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool HeadOk(const void* p, const unsigned char* want, int n, int skipFrom, int skipTo)
{
    __try {
        const unsigned char* b = static_cast<const unsigned char*>(p);
        for (int i = 0; i < n; ++i) {
            if (i >= skipFrom && i <= skipTo) { continue; }
            if (b[i] != want[i]) { return false; }
        }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// ---- small math (3x4 rows, translation in column 3) ----
float Dist3(const float a[3], const float b[3])
{
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return std::sqrt(x * x + y * y + z * z);
}
void TransOf(const float m[12], float out[3]) { out[0] = m[3]; out[1] = m[7]; out[2] = m[11]; }
void RotOf(const float m[12], float out[9])
{
    for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { out[3 * r + c] = m[4 * r + c]; } }
}
// The roll (deg) of rotation Rnow . Rprev^T about the unit axis a (right-hand rule): the rotation's twist part, 2 atan2(v . a, 1 + tr)
// with v = (R21 - R12, R02 - R20, R10 - R01) - exact for a pure rotation about a (tr = 1 + 2 cos t, v = 2 sin t a).
float RollAbout(const float rNow[9], const float rPrev[9], const float a[3])
{
    double R[3][3];
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            R[r][c] = static_cast<double>(rNow[3 * r + 0]) * rPrev[3 * c + 0] + static_cast<double>(rNow[3 * r + 1]) * rPrev[3 * c + 1] +
                      static_cast<double>(rNow[3 * r + 2]) * rPrev[3 * c + 2];
        }
    }
    const double tr = R[0][0] + R[1][1] + R[2][2];
    const double v = (R[2][1] - R[1][2]) * a[0] + (R[0][2] - R[2][0]) * a[1] + (R[1][0] - R[0][1]) * a[2];
    return static_cast<float>(2.0 * std::atan2(v, 1.0 + tr) * 180.0 / 3.14159265358979323846);
}

// Resolve once (game thread): the exports by name, the class by RTTI, the two calls by their head bytes. Refuses by name.
bool Ready()
{
    if (g_ready != 0) { return g_ready == 1; }
    const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!en || !gd) { return false; }   // not mapped yet: retried
    g_setLocal = reinterpret_cast<SetLocalFn>(GetProcAddress(en, "?SetElementLocalMatrix@IModelObject@@QEAAXHAEBVmtx34@@@Z"));
    g_getLocal = reinterpret_cast<GetLocalFn>(GetProcAddress(en, "?GetElementLocalMatrix@IModelObject@@QEBAAEBVmtx34@@H@Z"));
    g_getId = reinterpret_cast<GetIdFn>(GetProcAddress(en, "?GetElementID@IModelObject@@QEBAHPEBD@Z"));
    g_getWorldElem = reinterpret_cast<GetWorldElemFn>(GetProcAddress(en, "?GetElementWorldMatrix@IModelObject@@QEBAAEBVmtx34@@H@Z"));
    g_getParent = reinterpret_cast<GetParentFn>(GetProcAddress(en, "?GetElementParent@IModelObject@@QEBAHH@Z"));
    g_getMeshName = reinterpret_cast<GetMeshNameFn>(GetProcAddress(en, "?GetMeshName@IModelObject@@QEBA?AV?$string_base@D@ttl@@XZ"));
    g_getXform = reinterpret_cast<GetXformFn>(GetProcAddress(en, "?GetWorldXform@IControlObject@@QEBAAEBVmtx34@@XZ"));
    g_findRadius = reinterpret_cast<FindRadiusFn>(GetProcAddress(en,
        "?FindObjectsInRadius@ILevel@@QEAA_NPEAV?$vector@PEAVIControlObject@@@ttl@@AEBVvec3@@MPEBVCRTTI@@_NPEAH@Z"));   // +299560
    g_getLevel = reinterpret_cast<GetLevelFn>(GetProcAddress(en, "?GetLevel@IGSObject@@QEBAPEAVILevel@@XZ"));            // +2521D0
    g_objId = reinterpret_cast<ObjIdFn>(GetProcAddress(en, "?GetID@IGSObject@@QEBAHXZ"));                                   // +252080
    g_objDying = reinterpret_cast<ObjFlagFn>(GetProcAddress(en, "?IsDestroying@IGSObject@@QEBA_NXZ"));                      // +252250
    g_objDead = reinterpret_cast<ObjFlagFn>(GetProcAddress(en, "?IsDestroyed@IGSObject@@QEBA_NXZ"));                        // +252280
    const uintptr_t gdb = reinterpret_cast<uintptr_t>(gd);
    int st = -1;
    g_vtSwitch = RttiFindVtable(gdb, ".?AVPhysicalSwitchDI@@", 0, &st);
    // +B9B930's first 16 bytes = lidhand.cpp ExecHeadOk (the jz's rel32, bytes 5-8, not compared)
    static const unsigned char kExecHead[16] = { 0x48, 0x85, 0xD2, 0x0F, 0x84, 0x02, 0x02, 0x00, 0x00, 0x55, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x40 };
    // +EF4430's first 16 bytes (set-aside gamedll 97046bba, read 2026-12-04 with the sdd rvabytes.py; control: +B9B930 / +EF4340 read
    // lidhand's recorded heads): push rbx / sub rsp,30h / mov rax,[rcx] / mov rbx,rcx / call [rax+568h] (vfunc +1384)
    static const unsigned char kJumpHead[16] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0x01, 0x48, 0x8B, 0xD9, 0xFF, 0x90, 0x68, 0x05 };
    void* ex = reinterpret_cast<void*>(gdb + DLVR_FUSE_GD_RVA(kExecuteRva));
    const bool execOk = HeadOk(ex, kExecHead, 16, 5, 8);
    g_execute = execOk ? reinterpret_cast<ExecuteFn>(ex) : nullptr;
    void* jp = reinterpret_cast<void*>(gdb + DLVR_FUSE_GD_RVA(kJumpRva));
    g_jump = HeadOk(jp, kJumpHead, 16, -1, -1) ? reinterpret_cast<JumpFn>(jp) : nullptr;
    const char* missing = !g_setLocal ? "SetElementLocalMatrix" : !g_getLocal ? "GetElementLocalMatrix" : !g_getId ? "GetElementID"
                        : !g_getWorldElem ? "GetElementWorldMatrix" : !g_getParent ? "GetElementParent"
                        : !g_getMeshName ? "GetMeshName" : !g_getXform ? "GetWorldXform" : !g_findRadius ? "ILevel::FindObjectsInRadius"
                        : !g_getLevel ? "IGSObject::GetLevel" : !g_objId ? "IGSObject::GetID" : !g_objDying ? "IGSObject::IsDestroying"
                        : !g_objDead ? "IGSObject::IsDestroyed" : !g_vtSwitch ? "PhysicalSwitchDI vtable (RTTI)"
                        : !execOk ? "the execute's code (+B9B930 head bytes)" : nullptr;
    if (missing) {
        InterlockedExchange(&g_ready, -1);
        // [PROBE: FUSEHAND] gate=lid_by_hand  site=FLAT  log-only=no
        LOG("fusehand: [FUSEHAND] REFUSED - %s not found (RTTI stage %d) - every fuse panel keeps the game's own prompt and press",
            missing, st);
        return false;
    }
    InterlockedExchange(&g_ready, 1);
    // [PROBE: FUSEHAND] gate=lid_by_hand  site=FLAT  log-only=no
    LOG("fusehand: [FUSEHAND] READY (logged unconditionally) - PhysicalSwitchDI vt +%llX (want +%llX), execute +%llX, jump +%llX %s | "
        "%d table rows, mesh '%s', bones %s / %s | match %.2f m, far search %.1f m radius within %.0f m every %u ms, capture %.0f mm / "
        "%.0f deg, seated at %.0f deg, carry limit %.1f m, reach %.2f m",
        static_cast<unsigned long long>(g_vtSwitch - gdb), static_cast<unsigned long long>(kSwitchVtWant),
        static_cast<unsigned long long>(DLVR_FUSE_GD_RVA(kExecuteRva)), static_cast<unsigned long long>(DLVR_FUSE_GD_RVA(kJumpRva)),
        g_jump ? "ON (the TurnOn's clip goes straight to its end)"
               : "*** OFF - its code does not match the Steam bytes: the TurnOn plays the game's clip from its start ***",
        fh::kPanelRows, kPanelMesh, kBoneName[0], kBoneName[1], fh::kMatchTolM, fh::kSearchRadiusM, fh::kSearchRangeM,
        fh::kSearchEveryMs, fh::kCaptureM * 1000.0f, fh::kCaptureDeg, fh::kSeatTwistDeg, fh::kCarryMaxM, kReachM);
    return true;
}

bool Cached(void* obj)
{
    for (const Panel& p : g_p) { if (p.obj == obj) { return true; } }
    return false;
}
bool Rejected(void* obj, int gid, bool gidOk)
{
    for (Reject& r : g_rej) {
        if (r.obj != obj) { continue; }
        if (r.gidOk && gidOk && r.gid != gid) { r = Reject{}; return false; }   // another object built at this address: identify it
        return true;
    }
    return false;
}
void AddReject(void* obj, int gid, bool gidOk)
{
    g_rej[g_rejNext] = { obj, gid, gidOk };
    g_rejNext = (g_rejNext + 1) % kMaxReject;
}

// Is obj a handled panel? -> a cache slot (via = "far search" / "gather", hw = a hand's world for the distance, null = none).
void Identify(void* obj, const char* via, const float* hw)
{
    if (!obj || Cached(obj)) { return; }
    int gid = -1;
    bool dying = false;
    const bool gidOk = ObjIdentity(obj, &gid, &dying);
    if (dying || Rejected(obj, gid, gidOk)) { return; }
    if (!IsVt(obj, g_vtSwitch)) { return; }
    char mesh[96] = {};
    char base[96] = {};
    const bool haveName = SafeMeshName(obj, mesh, sizeof(mesh));
    if (haveName) {
        const char* s = mesh;
        for (const char* q = mesh; *q; ++q) { if (*q == '/' || *q == '\\') { s = q + 1; } }
        strncpy_s(base, sizeof(base), s, _TRUNCATE);
        char* dot = strrchr(base, '.');
        if (dot) { *dot = 0; }
    }
    if (!haveName || _stricmp(base, kPanelMesh) != 0) { AddReject(obj, gid, gidOk); return; }   // another switch (a gate lever ...)
    float X[12];
    float T[3] = {};
    const bool haveX = SafeXform(obj, X);
    if (haveX) { TransOf(X, T); }
    const int row = haveX ? fh::MatchRow(T, fh::kPanels, fh::kPanelRows, fh::kMatchTolM) : -1;
    int nearRow = -1;
    float nearD = 0.0f;
    for (int r = 0; haveX && r < fh::kPanelRows; ++r) {
        const float d = Dist3(T, fh::kPanels[r].worldT);
        if (nearRow < 0 || d < nearD) { nearRow = r; nearD = d; }
    }
    int bones[2] = { -1, -1 };
    const bool b0 = row >= 0 && SafeElemId(obj, kBoneName[0], &bones[0]) && bones[0] >= 0;
    const bool b1 = row >= 0 && SafeElemId(obj, kBoneName[1], &bones[1]) && bones[1] >= 0;
    const int st = State(obj);
    if (row < 0 || !b0 || !b1) {
        AddReject(obj, gid, gidOk);
        if (row >= 0) { g_rowRefused[row] = true; }
        static LONG s_said = 0;
        if (InterlockedIncrement(&s_said) <= 16) {
            // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("fusehand: [FUSEHAND] NOT HANDLED - panel %p (%s) at (%.3f %.3f %.3f)%s: %s - the game's own prompt and press stay | "
                "nearest row %s at %.3f m, state %d (%ld of 16 logged)", obj, via, T[0], T[1], T[2], haveX ? "" : " *** world not read ***",
                row < 0 ? "no table row within the match (the lighthouse / an unknown panel)"
                        : !b0 ? "bone_fuse_01 not in its model" : "bone_fuse_02 not in its model",
                nearRow >= 0 ? fh::kPanels[nearRow].name : "none", nearD, st, s_said);
        }
        return;
    }
    int slot = -1;
    for (int k = 0; k < kMaxCache && slot < 0; ++k) { if (!g_p[k].obj) { slot = k; } }
    if (slot < 0) {
        static LONG s_full = 0;
        if (InterlockedIncrement(&s_full) <= 4) {
            // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("fusehand: [FUSEHAND] *** CACHE FULL *** - panel %s (%p) not kept: %d panels already (%ld of 4 logged)",
                fh::kPanels[row].name, obj, kMaxCache, s_full);
        }
        return;
    }
    Panel& P = g_p[slot];
    P = Panel{};
    P.obj = obj;
    P.gid = gid;
    P.gidOk = gidOk;
    P.row = row;
    P.bone[0] = bones[0];
    P.bone[1] = bones[1];
    const float dh = hw ? Dist3(hw, T) : -1.0f;
    static LONG s_first = 0;
    const LONG nf = InterlockedIncrement(&s_first);
    // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
    LOG("fusehand: [FUSEHAND] %sFOUND %s at %.2f m (%s) - panel %p id %d, world (%.3f %.3f %.3f) vs table (%.3f %.3f %.3f) = %.3f m, "
        "bones %d / %d, state %d (%s)", nf == 1 ? "FIRST " : "", fh::kPanels[row].name, dh, via, obj, gid, T[0], T[1], T[2],
        fh::kPanels[row].worldT[0], fh::kPanels[row].worldT[1], fh::kPanels[row].worldT[2], Dist3(T, fh::kPanels[row].worldT),
        bones[0], bones[1], st, st == kStateOn ? "ON - nothing to do" : st == kStateOffV ? "OFF - the fuses stand on the box" : "*** unknown ***");
}

void ForgetPanel(int i, const char* why)
{
    Panel& P = g_p[i];
    for (int side = 0; side < 2; ++side) {
        if (g_h[side].panel != i) { continue; }
        g_h[side].panel = -1;
        g_h[side].fuse = -1;
        // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("fusehand: [FUSEHAND] FORGOT - the %s hand's fuse on %s: %s (nothing written to it)", kSideName[side],
            P.row >= 0 ? fh::kPanels[P.row].name : "?", why);
    }
    static LONG s_said = 0;
    if (InterlockedIncrement(&s_said) <= 16) {
        // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("fusehand: [FUSEHAND] FORGOT panel %s %p - %s (%ld of 16 logged)", P.row >= 0 ? fh::kPanels[P.row].name : "?", P.obj, why, s_said);
    }
    P = Panel{};
}

// The game thread's read of the HUD's last gathered switches (3 tries; none this tick if every read raced a write).
int ReadPub(void* out[kMaxPub])
{
    for (int attempt = 0; attempt < 3; ++attempt) {
        const LONG s0 = g_pubSeq;
        if (s0 & 1) { continue; }
        MemoryBarrier();
        const int n = g_pubN < kMaxPub ? g_pubN : kMaxPub;
        for (int k = 0; k < n; ++k) { out[k] = g_pub[k]; }
        MemoryBarrier();
        if (g_pubSeq == s0) { return n; }
    }
    return 0;
}

void PublishReady()
{
    void* r[kMaxCache];
    int n = 0;
    for (const Panel& P : g_p) {
        if (P.obj && !P.refused && !P.on && State(P.obj) == kStateOffV) { r[n++] = P.obj; }
    }
    InterlockedIncrement(&g_readySeq);   // odd: writing
    for (int k = 0; k < n; ++k) { g_readyObj[k] = r[k]; }
    g_readyN = n;
    InterlockedIncrement(&g_readySeq);   // even: settled
}

void ReleaseHand(int side, const char* what)
{
    FuseHandState& H = g_h[side];
    if (H.panel >= 0 && H.fuse >= 0) {
        Panel& P = g_p[H.panel];
        P.owner[H.fuse] = -1;
        const fh::Fuse before = P.f[H.fuse];
        P.f[H.fuse] = fh::OnRelease(P.f[H.fuse]);
        // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("fusehand: [FUSEHAND] LET GO %s hand: fuse %d of %s - %s -> %s (twist %.1f deg)", kSideName[side], H.fuse + 1,
            fh::kPanels[P.row].name, what,
            before.phase == fh::Phase::Held ? "back to its spot on the box"
            : before.phase == fh::Phase::InSocket ? "stays in its socket" : "stays seated", P.f[H.fuse].twistDeg);
    }
    H.panel = -1;
    H.fuse = -1;
    H.haveRPrev = false;
}

}  // namespace

bool FuseHandOnNearby(void* player, void* const* gameData, unsigned gameCount, void* const* gazeData, unsigned gazeCount)
{
    if (!LidByHand || !player) { return false; }
    g_player = player;
    if (g_ready != 1) { return false; }   // resolved on the game thread; g_vtSwitch is written before g_ready = 1
    void* pub[kMaxPub];
    int n = 0;
    const unsigned total = gameCount + gazeCount;
    for (unsigned i = 0; i < total && n < kMaxPub; ++i) {
        uintptr_t o = 0;
        if (i < gameCount) {
            if (!ReadPtr(reinterpret_cast<uintptr_t>(gameData) + 8 * i, &o) || !o) { continue; }
        } else {
            o = reinterpret_cast<uintptr_t>(gazeData[i - gameCount]);
            if (!o) { continue; }
        }
        void* obj = reinterpret_cast<void*>(o);
        if (!IsVt(obj, g_vtSwitch)) { continue; }
        bool dup = false;
        for (int k = 0; k < n && !dup; ++k) { dup = pub[k] == obj; }
        if (!dup) { pub[n++] = obj; }
    }
    InterlockedIncrement(&g_pubSeq);   // odd: writing
    for (int k = 0; k < n; ++k) { g_pub[k] = pub[k]; }
    g_pubN = n;
    InterlockedIncrement(&g_pubSeq);   // even: settled
    // the game's pick (lidhand.cpp :1757): a panel READY and OFF -> the caller writes the game's own null pick
    uintptr_t h = 0, pick = 0;
    const uintptr_t pl = reinterpret_cast<uintptr_t>(player);
    if (!ReadPtr(pl + kPickHolderOff, &h) || !h || !ReadPtr(pl + kPickOff, &pick) || !pick) { return false; }
    bool ready = false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        const LONG s0 = g_readySeq;
        if (s0 & 1) { continue; }
        MemoryBarrier();
        bool hit = false;
        const int rn = g_readyN < kMaxCache ? g_readyN : kMaxCache;
        for (int k = 0; k < rn; ++k) { hit = hit || reinterpret_cast<uintptr_t>(g_readyObj[k]) == pick; }
        MemoryBarrier();
        if (g_readySeq == s0) { ready = hit; break; }
    }
    const bool nullIt = fh::PickIsNulled(ready);
    if (nullIt && InterlockedIncrement(&g_nNull) == 1) {
        // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("fusehand: [FUSEHAND] FIRST NULL PICK - the game picked fuse panel %p (ready, OFF): its prompt and X are withheld, the "
            "fuses are taken by hand | thread %lu", reinterpret_cast<void*>(pick), GetCurrentThreadId());
    }
    return nullIt;
}

void FuseHandTick(const bool padOwned[2], const bool lidOwns[2])
{
    auto idle = []() {
        g_hold[0] = g_hold[1] = 0;
        g_busy[0] = g_busy[1] = 0;
    };
    if (!LidByHand) { idle(); return; }
    if (!Ready()) { idle(); return; }
    const ULONGLONG now = GetTickCount64();
    bool any = false;
    for (const Panel& P : g_p) { any = any || P.obj != nullptr; }
    void* pub[kMaxPub];
    const int np = ReadPub(pub);
    const bool searchTime = now - g_searchMs >= fh::kSearchEveryMs;
    // COST (plan Global Constraints): no panel cached, nothing gathered, no search due -> this is the whole tick
    if (!any && np == 0 && !searchTime) { idle(); return; }
    const void* pl = BoneProbeCapturedModel();
    float hw[2][3] = {};
    bool haveHw[2] = {};
    for (int side = 0; side < 2; ++side) {
        float rot[9];
        long long qpc = 0;
        haveHw[side] = RigGripWorldRead(side, hw[side], rot, &qpc);
    }
    const float* anyHw = haveHw[0] ? hw[0] : haveHw[1] ? hw[1] : nullptr;
    // ---- the level stamp + the instance check (the lids' D-405 rule): before any use of a cached panel this tick ----
    {
        static uintptr_t s_level = 0;
        static int s_next = 0;
        bool rekey = false;
        uintptr_t lv = 0;
        int nx = 0;
        if (pl && LevelStamp(pl, &lv, &nx)) {
            const lh::StampVerdict v = lh::StampChange(s_level, s_next, lv, nx);
            if (v == lh::StampVerdict::Flush) {
                for (int i = 0; i < kMaxCache; ++i) { if (g_p[i].obj) { ForgetPanel(i, "another level"); } }
                for (Reject& r : g_rej) { r = Reject{}; }
                for (bool& b : g_rowRefused) { b = false; }
            }
            rekey = v == lh::StampVerdict::Rekey;
            s_level = lv;
            s_next = nx;
        }
        for (int i = 0; i < kMaxCache; ++i) {
            Panel& P = g_p[i];
            if (!P.obj) { continue; }
            int idNow = -1;
            bool dying = false;
            const bool readOk = ObjIdentity(P.obj, &idNow, &dying);
            const lh::SlotVerdict v = lh::CheckSlot(P.gidOk, P.gid, readOk, idNow, dying, rekey);
            if (v == lh::SlotVerdict::Rekey) {
                P.gid = idNow;
                P.gidOk = true;
            } else if (v == lh::SlotVerdict::Drop) {
                ForgetPanel(i, dying ? "the panel is being / has been destroyed" : "a different object lives at its address now");
            } else if (!IsVt(P.obj, g_vtSwitch)) {
                ForgetPanel(i, "its vtable is no longer PhysicalSwitchDI's");
            }
        }
    }
    // ---- new panels: the HUD's gathered switches, then the far search (spec 4.1b) ----
    for (int k = 0; k < np; ++k) { Identify(pub[k], "gather", anyHw); }
    if (searchTime) {
        g_searchMs = now;
        void* level = nullptr;
        if (anyHw && pl && LevelOf(pl, &level) && level) {
            for (int r = 0; r < fh::kPanelRows; ++r) {
                if (g_rowRefused[r]) { continue; }
                bool found = false;
                for (const Panel& P : g_p) { found = found || (P.obj && P.row == r); }
                if (found) { continue; }
                const float d = Dist3(anyHw, fh::kPanels[r].worldT);
                if (!fh::SearchDue(now, g_rowSearchMs[r], d)) { continue; }
                g_rowSearchMs[r] = now;
                if (!QueryRadius(level, fh::kPanels[r].worldT, fh::kSearchRadiusM)) { continue; }
                const int hits = static_cast<int>(g_vec.count) < kMaxHits ? static_cast<int>(g_vec.count) : kMaxHits;
                int nSwitch = 0;
                for (int i = 0; i < hits; ++i) {
                    uintptr_t e = 0;
                    if (!ReadPtr(reinterpret_cast<uintptr_t>(g_vec.data) + 8 * static_cast<uintptr_t>(i), &e) || !e) { continue; }
                    void* obj = reinterpret_cast<void*>(e - kCtlObjOff);   // the entry is the object's IControlObject (+24, Task 3)
                    if (!IsVt(obj, g_vtSwitch)) { continue; }
                    ++nSwitch;
                    Identify(obj, "far search", anyHw);
                }
                static LONG s_q = 0;
                if (InterlockedIncrement(&s_q) <= 4) {
                    // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("fusehand: [FUSEHAND] SEARCH (first 4 logged) - row %s at %.1f m: the level query returned %d objects within %.1f m, "
                        "%d PhysicalSwitchDI | %ld", fh::kPanels[r].name, d, static_cast<int>(g_vec.count), fh::kSearchRadiusM, nSwitch, s_q);
                }
            }
        }
    }
    // ---- per panel: ON (no writes, any hand lets go) / OFF ----
    for (int i = 0; i < kMaxCache; ++i) {
        Panel& P = g_p[i];
        if (!P.obj) { continue; }
        const int st = State(P.obj);
        if (st == kStateOn) {
            if (!P.on) {
                P.on = true;
                bool released = false;
                for (int side = 0; side < 2; ++side) {
                    if (g_h[side].panel == i) { g_h[side].panel = -1; g_h[side].fuse = -1; g_h[side].haveRPrev = false; released = true; }
                }
                P.owner[0] = P.owner[1] = -1;
                fh::OnStateOn(P.f);
                // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("fusehand: [FUSEHAND] PANEL ON - %s %p: our writes stop, the game's pose stands%s", fh::kPanels[P.row].name, P.obj,
                    released ? " | hand released" : "");
            }
            continue;
        }
        P.on = false;
        if (st != kStateOffV && !P.stateSaid) {
            P.stateSaid = true;
            // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("fusehand: [FUSEHAND] *** STATE %d *** on %s %p (neither 3 on nor 4 off) - not written, not ready", st,
                fh::kPanels[P.row].name, P.obj);
        }
    }
    // ---- the hands ----
    float D[2][12];
    bool haveD[2] = {};
    for (int side = 0; side < 2; ++side) { haveD[side] = RigDrawnHolderRead(side, D[side]); }
    for (int side = 0; side < 2; ++side) {
        FuseHandState& H = g_h[side];
        float sq = 0.0f;
        const bool down = GetControllerSqueeze(side == 0 ? kRightHand : kLeftHand, sq) && sq >= kGrip;
        const bool edge = down && !H.prevDown;
        H.prevDown = down;
        bool busy = false;
        if (H.panel >= 0) {
            Panel& P = g_p[H.panel];
            fh::Fuse& F = P.f[H.fuse];
            float PW[12];
            const bool havePW = SafeParentWorld(P.obj, P.bone[H.fuse], PW);
            float panelT[3] = {};
            float X[12];
            if (SafeXform(P.obj, X)) { TransOf(X, panelT); }
            if (!down) {
                ReleaseHand(side, "the grip let go");
            } else if (F.phase == fh::Phase::Held) {
                if (haveHw[side] && fh::TooFar(hw[side], panelT, fh::kCarryMaxM)) {
                    ReleaseHand(side, "carried more than 3 m from the panel");
                } else if (haveD[side] && havePW) {
                    float W[12], PWi[12], Lc[12];
                    lh::Compose34(D[side], H.rel, W);
                    lh::InvRigid34(PW, PWi);
                    lh::Compose34(PWi, W, Lc);
                    const float centre[3] = { Lc[3], Lc[7], Lc[11] };
                    const float axis[3] = { Lc[2], Lc[6], Lc[10] };   // the fuse's own +Z (its long axis), in bone_root's frame
                    const int sock = fh::CaptureSocket(centre, axis, fh::kSockets, P.f, H.fuse);
                    if (sock >= 0) {
                        F.phase = fh::Phase::InSocket;
                        F.socket = sock;
                        F.twistDeg = 0.0f;
                        if (haveHw[side]) { for (int k = 0; k < 3; ++k) { H.snapPos[k] = hw[side][k]; } }
                        RotOf(D[side], H.rPrev);
                        H.haveRPrev = true;
                        // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                        LOG("fusehand: [FUSEHAND] INSERT %s hand: fuse %d of %s into socket %d (%.1f mm from its seat) - twist it in",
                            kSideName[side], H.fuse + 1, fh::kPanels[P.row].name, sock + 1,
                            Dist3(centre, fh::kSockets[sock].seat) * 1000.0f);
                    }
                }
            } else if (F.phase == fh::Phase::InSocket) {
                if (haveHw[side] && Dist3(hw[side], H.snapPos) > kPullOutM) {
                    F.phase = fh::Phase::Held;
                    F.socket = -1;
                    F.twistDeg = 0.0f;
                    H.haveRPrev = false;
                    // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("fusehand: [FUSEHAND] PULLED OUT %s hand: fuse %d of %s back in the hand (the hand moved more than %.2f m from the socket)",
                        kSideName[side], H.fuse + 1, fh::kPanels[P.row].name, kPullOutM);
                } else if (haveD[side] && havePW) {
                    float rNow[9];
                    RotOf(D[side], rNow);
                    if (H.haveRPrev) {
                        const fh::SocketRow& S = fh::kSockets[F.socket];
                        float a[3];
                        for (int r = 0; r < 3; ++r) { a[r] = PW[4 * r + 0] * S.axis[0] + PW[4 * r + 1] * S.axis[1] + PW[4 * r + 2] * S.axis[2]; }
                        const float n = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
                        if (n > 1e-6f) {
                            for (float& c : a) { c /= n; }
                            F.twistDeg = fh::AdvanceTwist(F.twistDeg, RollAbout(rNow, H.rPrev, a), S.twistSign);
                        }
                    }
                    for (int k = 0; k < 9; ++k) { H.rPrev[k] = rNow[k]; }
                    H.haveRPrev = true;
                    if (fh::IsSeated(F.twistDeg)) {
                        F.phase = fh::Phase::Seated;
                        if (RigTwoHandHaptic > 0.0f) { PulseController(side == 0 ? kRightHand : kLeftHand, RigTwoHandHaptic, 40); }
                        const int fz = H.fuse, ps = F.socket;
                        P.owner[fz] = -1;
                        H.panel = -1;
                        H.fuse = -1;
                        H.haveRPrev = false;
                        // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                        LOG("fusehand: [FUSEHAND] SEATED %s hand: fuse %d of %s screwed into socket %d - the hand lets go",
                            kSideName[side], fz + 1, fh::kPanels[P.row].name, ps + 1);
                    }
                }
            }
            busy = H.panel >= 0;
        }
        if (H.panel < 0 && haveHw[side]) {
            // the nearest takeable fuse (resting, or in a socket not seated; not in the other hand) on an OFF, ready panel
            int bi = -1, bk = -1;
            float bd = 0.0f;
            for (int i = 0; i < kMaxCache; ++i) {
                Panel& P = g_p[i];
                if (!P.obj || P.on || P.refused || State(P.obj) != kStateOffV) { continue; }
                for (int k = 0; k < 2; ++k) {
                    if (P.owner[k] >= 0 || P.f[k].phase == fh::Phase::Seated || P.f[k].phase == fh::Phase::Held) { continue; }
                    float PW[12];
                    if (!SafeParentWorld(P.obj, P.bone[k], PW)) { continue; }
                    const float* L = P.wrote[k] ? P.last[k] : fh::kPanels[P.row].restLocal[k];
                    float W[12];
                    lh::Compose34(PW, L, W);
                    const float c[3] = { W[3], W[7], W[11] };
                    const float d = Dist3(hw[side], c);
                    if (d <= kReachM && (bi < 0 || d < bd)) { bi = i; bk = k; bd = d; }
                }
            }
            busy = bi >= 0;
            if (edge && bi >= 0 && !padOwned[side] && !lidOwns[side] && haveD[side]) {
                Panel& P = g_p[bi];
                float PW[12];
                if (SafeParentWorld(P.obj, P.bone[bk], PW)) {
                    const float* L = P.wrote[bk] ? P.last[bk] : fh::kPanels[P.row].restLocal[bk];
                    float W[12], Di[12];
                    lh::Compose34(PW, L, W);
                    lh::InvRigid34(D[side], Di);
                    lh::Compose34(Di, W, H.rel);
                    H.panel = bi;
                    H.fuse = bk;
                    P.owner[bk] = side;
                    const bool inSock = P.f[bk].phase == fh::Phase::InSocket;
                    if (!inSock) { P.f[bk].phase = fh::Phase::Held; }
                    for (int k = 0; k < 3; ++k) { H.snapPos[k] = hw[side][k]; }
                    RotOf(D[side], H.rPrev);
                    H.haveRPrev = true;
                    busy = true;
                    // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("fusehand: [FUSEHAND] GRAB %s hand: fuse %d of %s (%.3f m from the grip) - %s", kSideName[side], bk + 1,
                        fh::kPanels[P.row].name, bd, inSock ? "in its socket, keep twisting" : "off the box, carried");
                }
            } else if (edge && bi >= 0) {
                static LONG s_owned = 0;
                if (InterlockedIncrement(&s_owned) <= 8) {
                    // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("fusehand: [FUSEHAND] GRAB REFUSED %s hand: fuse %d of %s in reach (%.3f m) - %s (%ld of 8 logged)", kSideName[side],
                        bk + 1, fh::kPanels[g_p[bi].row].name, bd,
                        padOwned[side] ? "an earlier poller owns this press (holster / two-hand / reload)"
                        : lidOwns[side] ? "the hand holds a lid / an item" : "no drawn hand pose this tick", s_owned);
                }
            }
        }
        InterlockedExchange(&g_hold[side], H.panel >= 0 ? 1 : 0);
        InterlockedExchange(&g_busy[side], busy ? 1 : 0);
    }
    // ---- the writes (OFF panels): every fuse every tick, the local read back first (spec 4.4, R3) ----
    for (int i = 0; i < kMaxCache; ++i) {
        Panel& P = g_p[i];
        if (!P.obj || P.on || P.refused || State(P.obj) != kStateOffV) { continue; }
        for (int k = 0; k < 2; ++k) {
            const fh::Fuse& F = P.f[k];
            float L[12];
            bool have = true;
            if (F.phase == fh::Phase::Held) {
                const int side = P.owner[k];
                float PW[12], W[12], PWi[12];
                have = side >= 0 && haveD[side] && SafeParentWorld(P.obj, P.bone[k], PW);
                if (have) {
                    lh::Compose34(D[side], g_h[side].rel, W);
                    lh::InvRigid34(PW, PWi);
                    lh::Compose34(PWi, W, L);
                } else if (P.wrote[k]) {
                    memcpy(L, P.last[k], sizeof(L));   // no hand pose this tick: where it was
                    have = true;
                }
            } else if (F.phase == fh::Phase::InSocket || F.phase == fh::Phase::Seated) {
                fh::SocketLocal(fh::kSockets[F.socket], F.phase == fh::Phase::Seated ? fh::kSeatTwistDeg : F.twistDeg, L);
            } else {
                memcpy(L, fh::kPanels[P.row].restLocal[k], sizeof(L));
            }
            if (!have) { continue; }
            float cur[12];
            const bool read = SafeLocal(P.obj, P.bone[k], cur);
            if (!read) {
                P.refused = true;
                // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("fusehand: [FUSEHAND] *** READ FAULTED *** - fuse %d of %s %p: not written again, not ready (the game's press "
                    "stays)", k + 1, fh::kPanels[P.row].name, P.obj);
                break;
            }
            if (!P.firstWriteSaid) {
                P.firstWriteSaid = true;
                // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("fusehand: [FUSEHAND] FIRST WRITE %s - fuse %d's local read before it: x (%.4f %.4f %.4f) t (%.4f %.4f %.4f) "
                    "[the idle pose's scale = |x|]", fh::kPanels[P.row].name, k + 1, cur[0], cur[4], cur[8], cur[3], cur[7], cur[11]);
            }
            if (P.wrote[k]) {
                float dmax = 0.0f;
                for (int c = 0; c < 12; ++c) { dmax = std::fmax(dmax, std::fabs(cur[c] - P.last[k][c])); }
                if (dmax > 1e-4f) {
                    ++P.nOverwrite;
                    if (!P.overwriteSaid) {
                        P.overwriteSaid = true;
                        // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                        LOG("fusehand: [FUSEHAND] OVERWRITE %s - fuse %d's local was changed by the game since our last write (max %.4f; "
                            "logged once per panel - the count is on PANEL ON / FORGOT / TURN ON)", fh::kPanels[P.row].name, k + 1, dmax);
                    }
                }
            }
            if (!SafeSetLocal(P.obj, P.bone[k], L)) {
                P.refused = true;
                // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("fusehand: [FUSEHAND] *** WRITE FAULTED *** - fuse %d of %s %p: not written again, not ready (the game's press "
                    "stays)", k + 1, fh::kPanels[P.row].name, P.obj);
                break;
            }
            memcpy(P.last[k], L, sizeof(L));
            P.wrote[k] = true;
        }
        if (P.refused) {
            for (int side = 0; side < 2; ++side) { if (g_h[side].panel == i) { ReleaseHand(side, "the panel was refused"); } }
        }
    }
    // ---- the TurnOn (spec 4.5): both seated, OFF, CanExecute(14) -> the game's execute, then the jump ----
    void* const player = g_player;
    for (int i = 0; i < kMaxCache; ++i) {
        Panel& P = g_p[i];
        if (!P.obj || P.on || P.refused || P.turnFault || !player) { continue; }
        if (P.f[0].phase != fh::Phase::Seated || P.f[1].phase != fh::Phase::Seated) { continue; }
        if (State(P.obj) != kStateOffV || now - P.turnMs < kTurnRetryMs) { continue; }
        UseInfo info;
        FillInfo(&info, player);
        bool ce = false;
        if (!SafeCanExecute(P.obj, &info, kActionTurnOn, &ce)) {
            P.turnFault = true;
            // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("fusehand: [FUSEHAND] *** TURN ON REFUSED *** %s - CanExecute faulted: not tried again", fh::kPanels[P.row].name);
            continue;
        }
        if (!fh::ShouldTurnOn(P.f, true, ce)) {
            if (!P.turnWaitSaid) {
                P.turnWaitSaid = true;
                // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("fusehand: [FUSEHAND] TURN ON WAITS %s - both fuses seated, CanExecute(14) = false (the quest may not enable it yet); "
                    "asked again every %llu ms", fh::kPanels[P.row].name, static_cast<unsigned long long>(kTurnRetryMs));
            }
            P.turnMs = now;
            continue;
        }
        P.turnMs = now;
        ++P.nTurn;
        FillInfo(&info, player);
        const bool called = SafeExecute(player, P.obj, &info);
        const int after = State(P.obj);
        char jr = 0;
        const bool jumped = called && after == kStateOn && SafeJump(P.obj, &jr);
        if (!called) { P.turnFault = true; }
        // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("fusehand: [FUSEHAND] TURN ON %s %p (call %d) - CanExecute 1, execute %s, state 4 -> %d, jump %s | overwrites counted %ld",
            fh::kPanels[P.row].name, P.obj, P.nTurn, called ? "called" : "*** FAULTED - not tried again ***", after,
            jumped ? (jr ? "1" : "0 (returned false)") : !g_jump ? "OFF (head bytes differ)" : after != kStateOn ? "not called (still off)"
            : "*** FAULTED ***", P.nOverwrite);
    }
    PublishReady();
}

bool FuseHandHolding(int side)
{
    if (!LidByHand || side < 0 || side > 1) { return false; }
    return g_hold[side] != 0;
}

bool FuseHandBusy(int side)
{
    if (!LidByHand || side < 0 || side > 1) { return false; }
    return g_busy[side] != 0;
}

}  // namespace dlvr
