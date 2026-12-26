// switchhand.cpp - the lever and the safe-zone switch by hand: the hand takes the handle and swings it about its hinge; past the flip
// point (lid_open_frac of the travel) the game's own TurnOn / TurnOff runs once.
// + THE TRAP BOX (electric_switch_box_a, PBreakerActivator; spec docs/superpowers/specs/2026-12-09-trap-box-by-hand-design.md, trace
// docs/traces/20261209_2100_trap_box.md): the hatch swings open by hand (no game call), then the switch turns by hand; past its flip
// point the game's own Use (3) arms the linked trap. Its own record / cache / functions (Trap, g_t) - the lever's never see one.
// Spec docs/superpowers/specs/2026-12-09-lever-and-safezone-switch-by-hand-design.md (APPROVED 2026-12-09); plan
// docs/superpowers/plans/2026-12-09-lever-and-safezone-switch-by-hand.md Tasks 5-6; trace docs/traces/20261209_1435_switch_hand.md.
// Static reads it rests on: ghidra-project/ENGINE_ARCHITECTURE.md "LEVER + SAFE-ZONE SWITCH: TURN-OFF FROM CODE ... 2026-12-09",
// "PhysicalSwitchDI LAYOUT - read 2026-12-04", "SWITCHES BY HAND - reads 2026-12-03" (OUR gamedll 97046bba). Every game effect is a
// call the game makes: the engine's element exports (the lids' writes), +B9B930 (the execute) and +EF4430 (the stage jump) - no game
// field is written. The PhysicalSwitchDI plumbing is fusehand.cpp's pattern (same calls, same checks).
// Threads: SwitchHandOnNearby = HUD (NearbyHook); SwitchHandTick = game (LidHandTick); they share two seqlocks (gathered switches
// HUD -> game, ready switches game -> HUD) and g_hold / g_busy (game -> any reader).
#include "switchhand.h"

#include "boneblend.h"         // RigGripWorldRead (game world grip point)
#include "camhook.h"           // BoneProbeCapturedModel (the PlayerDI - the level stamp)
#include "controllers.h"       // GetControllerSqueeze, PulseController
#include "lidhand.h"           // LidByHand, LidOpenFrac - this feature rides them (spec 4.8)
#include "lidhand_logic.h"     // LidLocal, LidAngleFromLocal, HandAngleDeg, MulPoint34, CheckSlot, StampChange
#include "rtti_vtable.h"       // RttiFindVtable
#include "switchhand_logic.h"
#include "twohand.h"           // RigTwoHandHaptic - the buzz strength (the lids' haptic, no new key)

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>

#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

#if __has_include("../common/buildrva.h")
#include "../common/buildrva.h"
#define DLVR_SW_GD_RVA(rva) ::dlvr::buildrva::Gd(rva)
#else
#define DLVR_SW_GD_RVA(rva) (rva)
#endif

namespace dlvr {

bool SwitchUseByHand = true;   // switch_use_by_hand (test 7 BLOCKER: the school keys): a grip inside a plain switch runs its use

namespace {

namespace sh = switchhand;
namespace lh = lidhand;

// ---- OUR gamedll 97046bba ----
constexpr uintptr_t kExecuteRva = 0xB9B930;     // sub_180B9B930(player, trigger, info) - the game's execute (fusehand.cpp kExecuteRva)
constexpr uintptr_t kJumpRva = 0xEF4430;        // sub_180EF4430(obj) - the CURRENT state's stage, jump + force (fusehand.cpp kJumpRva)
constexpr uintptr_t kSwitchVtWant = 0x16ADF98;  // PhysicalSwitchDI's primary vftable (fuse Task 3) - logged against the RTTI result
constexpr uintptr_t kDayTimeVtWant = 0x16AC1B8; // PhysicalSwitchDayTime's (plan Task 2: every slot we call = PhysicalSwitchDI's)
constexpr size_t    kCtlObjOff = 24;            // IControlObject (PhysicalSwitchDI LAYOUT)
constexpr size_t    kGsoOff = 40;               // IGSObject
constexpr size_t    kStateOff = 824;            // *(uint*)(obj+824) = vfunc +1560 +A57BF0: 3 = on, 4 = off
constexpr size_t    kRecLevelOff = 72, kLevelNextIdOff = 3452;   // the lids' level stamp (lidhand.cpp :167)
constexpr size_t    kPickHolderOff = 5272, kPickOff = 5280;      // the player's pick (fusehand.cpp :53)
constexpr size_t    kCanExecSlotOff = 1048;     // vfunc +1048 = +A57710 CanExecute (both classes)
constexpr size_t    kActionSlotOff = 1432;      // vfunc +1432 = slot 179: +A575B0 (PhysicalSwitchDI) / +AD3FA0 (DayTime: 22 out of hours)
constexpr float     kGrip = 0.5f;               // ovr2xr.cpp's vr_grip threshold (lidhand.cpp kGrip)
constexpr int       kMaxCache = 8;              // switches kept at once (only gathered ones, inside the game's 1.8 / 2.6 m gather)
constexpr int       kMaxPub = 8;                // gathered switches published per HUD call
constexpr int       kMaxReject = 32;            // switches identified as NOT a handled one (not re-identified)
constexpr const char* kSideName[2] = { "right", "left" };
// ---- THE TRAP BOX (trace docs/traces/20261209_2100_trap_box.md; ENGINE_ARCHITECTURE "TRAP BOX BY HAND - plan Task 1 reads") ----
constexpr uintptr_t kTrapVtWant = 0x16A8708;    // PBreakerActivator obj+0 (rtti_vt.py, trap plan Task 1) - logged against the RTTI result
constexpr uintptr_t kBreakerVtWant = 0x16B8588; // PursuitBreaker obj+0 (the linked trap)
constexpr size_t    kTrapLinkOff = 824;         // PBreakerActivator: *(obj+824) = the linked PursuitBreaker - a POINTER, never a state
constexpr size_t    kTrapArmedOff = 449;        // PursuitBreaker: byte +449 = armed (+AD1330 sets it 1; +AD1480 refuses while 1)
constexpr int       kMaxTrap = 4;               // trap boxes kept at once (only gathered ones)
constexpr int       kMaxReady = kMaxCache + kMaxTrap;   // the ready set: switches + trap boxes
static_assert(!switchhand::kTrapSwitchByTwist, "trap_box_table.inc asks for the ROLL measure - only the POSITION measure is built "
                                               "(plan Task 2 measured the switch grip 0.108 m from its axis)");

struct UseInfo {   // lidhand.cpp :187 - as the game builds it
    void*         actor;
    int           slot;
    float         f0;
    float         f1;
    unsigned char flags;
    unsigned char pad[3];
    float         v[4];
};
static_assert(sizeof(UseInfo) == 40, "UseInfo layout (lidhand.cpp :196)");
struct StrBase { char* p; unsigned size; unsigned cap; };

using SetLocalFn = void(__fastcall*)(void* model, int elem, const float* m);
using GetLocalFn = const float*(__fastcall*)(void* model, int elem);
using GetIdFn = int(__fastcall*)(void* model, const char* name);
using GetWorldElemFn = const float*(__fastcall*)(void* model, int elem);
using GetParentFn = int(__fastcall*)(void* model, int elem);
using GetMeshNameFn = StrBase*(__fastcall*)(void* model, StrBase* out);
using GetXformFn = const float*(__fastcall*)(void* co);
using ObjIdFn = int(__fastcall*)(const void* gso);
using ObjFlagFn = bool(__fastcall*)(const void* gso);
using ExecuteFn = void(__fastcall*)(void* player, void* trigger, UseInfo* info);
using JumpFn = char(__fastcall*)(void* obj);
using CanExecFn = bool(__fastcall*)(void* trigger, int action, UseInfo* info);
using ActionFn = int(__fastcall*)(void* trigger, UseInfo* info);

SetLocalFn     g_setLocal = nullptr;
GetLocalFn     g_getLocal = nullptr;
GetIdFn        g_getId = nullptr;
GetWorldElemFn g_getWorldElem = nullptr;
GetParentFn    g_getParent = nullptr;
GetMeshNameFn  g_getMeshName = nullptr;
GetXformFn     g_getXform = nullptr;
ObjIdFn        g_objId = nullptr;
ObjFlagFn      g_objDying = nullptr, g_objDead = nullptr;
ExecuteFn      g_execute = nullptr;
JumpFn         g_jump = nullptr;           // null = its head bytes differ: the flip plays the game's clip from its start (named)
uintptr_t      g_vtSwitch = 0, g_vtDayTime = 0;   // DayTime 0 = only DayTime refused (named on READY)
uintptr_t      g_vtTrap = 0, g_vtBreaker = 0;     // 0 = trap boxes keep the game's press (named on TRAP READY); the lever is unaffected
volatile LONG  g_ready = 0;                // 0 not tried, 1 ready, -1 refused (named once); written by the game thread only
void* volatile g_player = nullptr;         // the PlayerDI NearbyHook was called with (the execute's actor)

// ---- HUD -> game: the gathered switches (seqlock) ----
volatile LONG g_pubSeq = 0;
int   g_pubN = 0;
void* g_pub[kMaxPub] = {};
// ---- game -> HUD: the switches READY and publishable (seqlock) ----
volatile LONG g_readySeq = 0;
int   g_readyN = 0;
void* g_readyObj[kMaxReady] = {};   // switches + trap boxes (trace 20261209_2100)
// ---- game -> any reader ----
volatile LONG g_hold[2] = {};
volatile LONG g_busy[2] = {};
volatile LONG g_nNull = 0;
// ---- game -> the rig solve: the palm pin (trace 20261209_1530) - the held handle's grip point, stamped; under g_pinLock ----
// hold = the published point is a whole HAND pose (p = the hand bone origin, rot = its rotation - trace 20261209_1625), else the fist pin
struct PinPub { float p[3]; float off[3]; float rot[9]; ULONGLONG at; bool on; bool hold; };
SRWLOCK g_pinLock = SRWLOCK_INIT;
PinPub  g_pin[2] = {};
void SetPin(int side, const float* p, ULONGLONG at, const float* rot = nullptr)
{
    AcquireSRWLockExclusive(&g_pinLock);
    if (p) {
        for (int k = 0; k < 3; ++k) { g_pin[side].p[k] = p[k]; g_pin[side].off[k] = switchhand::kFistOffset[side][k]; }
        g_pin[side].hold = rot != nullptr;
        if (rot) { for (int k = 0; k < 9; ++k) { g_pin[side].rot[k] = rot[k]; } }
        g_pin[side].at = at;
        g_pin[side].on = true;
    } else {
        g_pin[side].on = false;
    }
    ReleaseSRWLockExclusive(&g_pinLock);
}

struct Sw {
    void*     obj = nullptr;
    int       gid = -1;
    bool      gidOk = false;
    int       row = -1;
    int       bone = -1;
    bool      dayTime = false;
    bool      refused = false;   // a call / read / write faulted on it: not ready, the game's press stays (spec 4.3)
    ULONGLONG seenMs = 0;        // the last tick the HUD's gather handed it over
    int       state = -1, action = -1;
    bool      canExec = false;
    bool      pub = false;       // Publishable this tick
    bool      evalSaid = false;
    sh::Grab  g;                 // the hand on it (g.side -1 = none)
    bool      wrote = false;     // our last write is in `last` (reset at every hand-over to the game)
    float     last[12] = {};
    LONG      nOverwrite = 0;
    bool      overwriteSaid = false;
    int       nFlip = 0;
};
Sw g_s[kMaxCache];
struct Reject { void* obj; int gid; bool gidOk; };
Reject g_rej[kMaxReject] = {};
int    g_rejNext = 0;

// One trap box (trace 20261209_2100): its OWN record - never in g_s / Sw, so the lever's path never sees one. hg = the hand on the
// hatch, sg = the hand on the switch (each sh::Grab; side -1 = none).
struct Trap {
    void*     obj = nullptr;
    int       gid = -1;
    bool      gidOk = false;
    int       boneH = -1, boneS = -1;
    int       boneB[switchhand::kTrapBreakerN] = { -1, -1, -1, -1 };
    bool      refused = false;   // a call / read / write faulted on it: not ready, the game's press stays
    ULONGLONG seenMs = 0;
    void*     trap = nullptr;    // the linked PursuitBreaker (read each tick)
    bool      trapOk = false;    // pointer read, its vtable PursuitBreaker's, +449 read
    int       armed = -1;        // its +449 (0 / 1), -1 = not read
    int       action = -1;
    bool      canExec = false;
    bool      pub = false, pubPrev = false;
    bool      evalSaid = false;
    sh::Grab  hg, sg;
    float     hRaw = 0.0f, sRaw = 0.0f;   // REVIEW C1: each part's running UNCLAMPED angle (UnwrapNear keeps it continuous)
    float     sAnchorW[3] = {};           // REVIEW I1: the switch grip in world at the grab - the hand's travel is applied here
    bool      swAtEnd = false;   // we drew the switch at its end (armed) - written back to 0 if the box is offered again
    bool      hWrote = false, sWrote = false;
    float     hLast[12] = {}, sLast[12] = {};
    LONG      nOverH = 0, nOverS = 0;
    bool      overHSaid = false, overSSaid = false;
    int       nFlip = 0;
};
Trap g_t[kMaxTrap];

struct SwHandState {   // not "Hand": controllers.h's enum dlvr::Hand
    int   sw = -1;
    float grabW[3] = {};
    bool  prevDown = false;
    int      trap = -1;                 // a trap box part in this hand (trace 20261209_2100) - never set together with sw
    sh::Part part = sh::Part::None;
};
SwHandState g_h[2];

// ---- SEH-guarded game access (no C++ objects in these frames) - fusehand.cpp's set ----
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
bool IsSwitchVt(void* obj) { return IsVt(obj, g_vtSwitch) || (g_vtDayTime && IsVt(obj, g_vtDayTime)); }
bool IsTrapVt(void* obj) { return g_vtTrap && IsVt(obj, g_vtTrap); }   // false while the trap vtables are not resolved
bool ReadU8(uintptr_t a, int* out)
{
    __try { *out = *reinterpret_cast<const unsigned char*>(a); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The box's linked trap (trace 20261209_2100): *(box+824), its vtable == PursuitBreaker's, its +449 byte. false = not read (no trap /
// not a PursuitBreaker / a fault) -> the box is not ours (the game's press stays).
bool ReadTrapLink(void* box, void** trap, int* armed)
{
    uintptr_t t = 0;
    *trap = nullptr;
    *armed = -1;
    if (!box || !g_vtBreaker || !ReadPtr(reinterpret_cast<uintptr_t>(box) + kTrapLinkOff, &t) || !t) { return false; }
    if (!IsVt(reinterpret_cast<void*>(t), g_vtBreaker)) { return false; }
    int a = -1;
    if (!ReadU8(t + kTrapArmedOff, &a)) { return false; }
    *trap = reinterpret_cast<void*>(t);
    *armed = a;
    return true;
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
// The handle bone's PARENT frame in world: its parent element's world, or the object's world xform at root level (fusehand.cpp :253).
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
void FillInfo(UseInfo* info, void* player)
{
    memset(info, 0, sizeof(*info));
    info->actor = player;
    info->slot = 0;          // +A575B0 derives 14 / 15 from the state only with slot 0
    info->f0 = 0.1f;
    info->f1 = 2.6f;
    info->v[0] = 1.5707964f; info->v[1] = 1.5707964f; info->v[2] = 1.0f; info->v[3] = 1.0f;
}
bool SafeAction(void* trig, UseInfo* info, int* out)
{
    __try {
        uintptr_t vt = 0, fn = 0;
        if (!ReadPtr(reinterpret_cast<uintptr_t>(trig), &vt) || !ReadPtr(vt + kActionSlotOff, &fn) || !fn) { return false; }
        *out = reinterpret_cast<ActionFn>(fn)(trig, info);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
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

float Dist3(const float a[3], const float b[3])
{
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return std::sqrt(x * x + y * y + z * z);
}
void MulRot34(const float m[12], const float v[3], float out[3])
{
    for (int r = 0; r < 3; ++r) { out[r] = m[r * 4 + 0] * v[0] + m[r * 4 + 1] * v[1] + m[r * 4 + 2] * v[2]; }
}

// Resolve once (game thread): the exports by name, the classes by RTTI, the two calls by their head bytes. Refuses by name.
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
    g_objId = reinterpret_cast<ObjIdFn>(GetProcAddress(en, "?GetID@IGSObject@@QEBAHXZ"));
    g_objDying = reinterpret_cast<ObjFlagFn>(GetProcAddress(en, "?IsDestroying@IGSObject@@QEBA_NXZ"));
    g_objDead = reinterpret_cast<ObjFlagFn>(GetProcAddress(en, "?IsDestroyed@IGSObject@@QEBA_NXZ"));
    const uintptr_t gdb = reinterpret_cast<uintptr_t>(gd);
    int st = -1, st2 = -1;
    g_vtSwitch = RttiFindVtable(gdb, ".?AVPhysicalSwitchDI@@", 0, &st);
    g_vtDayTime = RttiFindVtable(gdb, ".?AVPhysicalSwitchDayTime@@", 0, &st2);
    // the trap box (trace 20261209_2100): written BEFORE g_ready = 1 (the HUD reads them); either 0 = trap boxes keep the game's press,
    // the lever / safe-zone switch unaffected (TRAP READY line below)
    int st3 = -1, st4 = -1;
    const uintptr_t vtTrap = RttiFindVtable(gdb, ".?AVPBreakerActivator@@", 0, &st3);
    const uintptr_t vtBreaker = RttiFindVtable(gdb, ".?AVPursuitBreaker@@", 0, &st4);
    g_vtTrap = vtTrap && vtBreaker ? vtTrap : 0;
    g_vtBreaker = vtTrap && vtBreaker ? vtBreaker : 0;
    // the same 16-byte heads fusehand.cpp checks (+B9B930: lidhand.cpp ExecHeadOk, rel32 bytes 5-8 not compared; +EF4430 read 2026-12-04)
    static const unsigned char kExecHead[16] = { 0x48, 0x85, 0xD2, 0x0F, 0x84, 0x02, 0x02, 0x00, 0x00, 0x55, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x40 };
    static const unsigned char kJumpHead[16] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0x01, 0x48, 0x8B, 0xD9, 0xFF, 0x90, 0x68, 0x05 };
    void* ex = reinterpret_cast<void*>(gdb + DLVR_SW_GD_RVA(kExecuteRva));
    const bool execOk = HeadOk(ex, kExecHead, 16, 5, 8);
    g_execute = execOk ? reinterpret_cast<ExecuteFn>(ex) : nullptr;
    void* jp = reinterpret_cast<void*>(gdb + DLVR_SW_GD_RVA(kJumpRva));
    g_jump = HeadOk(jp, kJumpHead, 16, -1, -1) ? reinterpret_cast<JumpFn>(jp) : nullptr;
    const char* missing = !g_setLocal ? "SetElementLocalMatrix" : !g_getLocal ? "GetElementLocalMatrix" : !g_getId ? "GetElementID"
                        : !g_getWorldElem ? "GetElementWorldMatrix" : !g_getParent ? "GetElementParent"
                        : !g_getMeshName ? "GetMeshName" : !g_getXform ? "GetWorldXform"
                        : !g_objId ? "IGSObject::GetID" : !g_objDying ? "IGSObject::IsDestroying"
                        : !g_objDead ? "IGSObject::IsDestroyed" : !g_vtSwitch ? "PhysicalSwitchDI vtable (RTTI)"
                        : !execOk ? "the execute's code (+B9B930 head bytes)" : nullptr;
    if (missing) {
        InterlockedExchange(&g_ready, -1);
        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=FLAT  log-only=no
        LOG("switchhand: [SWITCHHAND] REFUSED - %s not found (RTTI stage %d) - every lever / safe-zone switch keeps the game's own "
            "prompt and press", missing, st);
        return false;
    }
    InterlockedExchange(&g_ready, 1);
    // [PROBE: SWITCHHAND] gate=lid_by_hand  site=FLAT  log-only=no
    LOG("switchhand: [SWITCHHAND] READY (logged unconditionally) - PhysicalSwitchDI vt +%llX (want +%llX), PhysicalSwitchDayTime vt "
        "%s+%llX (want +%llX), execute +%llX, jump +%llX %s | %d rows: %s / %s %.2f deg, %s / %s %.2f deg | reach %.2f m, flip at %.2f of "
        "the travel (lid_open_frac), forget after %u ms",
        static_cast<unsigned long long>(g_vtSwitch - gdb), static_cast<unsigned long long>(kSwitchVtWant),
        g_vtDayTime ? "" : "*** NOT FOUND by RTTI - the 3 day-time panels keep the game's press *** ",
        static_cast<unsigned long long>(g_vtDayTime ? g_vtDayTime - gdb : 0), static_cast<unsigned long long>(kDayTimeVtWant),
        static_cast<unsigned long long>(DLVR_SW_GD_RVA(kExecuteRva)), static_cast<unsigned long long>(DLVR_SW_GD_RVA(kJumpRva)),
        g_jump ? "ON (the flip's clip goes straight to its end)"
               : "*** OFF - its code does not match the Steam bytes: the flip plays the game's clip from its start ***",
        sh::kSwitchRows, sh::kSwitchHinges[0].mesh, sh::kSwitchHinges[0].bone, sh::kSwitchHinges[0].onDeg,
        sh::kSwitchHinges[1].mesh, sh::kSwitchHinges[1].bone, sh::kSwitchHinges[1].onDeg, sh::kReachM, LidOpenFrac, sh::kForgetMs);
    (void)st2;
    if (g_vtTrap) {
        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=FLAT  log-only=no
        LOG("switchhand: [SWITCHHAND] TRAP READY (logged unconditionally) - PBreakerActivator vt +%llX (want +%llX), PursuitBreaker vt +%llX "
            "(want +%llX) | %s: hatch %s %.2f deg, switch %s %.2f deg (turned by the hand's position about its axis), %d breakers %.2f deg | "
            "the switch reachable from hatch %.1f deg | reach %.2f m, the switch fires at %.2f of its travel (lid_open_frac), no jump",
            static_cast<unsigned long long>(g_vtTrap - gdb), static_cast<unsigned long long>(kTrapVtWant),
            static_cast<unsigned long long>(g_vtBreaker - gdb), static_cast<unsigned long long>(kBreakerVtWant), sh::kTrapHatch.mesh,
            sh::kTrapHatch.bone, sh::kTrapHatch.onDeg, sh::kTrapSwitch.bone, sh::kTrapSwitch.onDeg, sh::kTrapBreakerN,
            sh::kTrapBreakers[0].endDeg, sh::kTrapClearDeg, sh::kReachM, LidOpenFrac);
    } else {
        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=FLAT  log-only=no
        LOG("switchhand: [SWITCHHAND] TRAP REFUSED - %s not found by RTTI (stages %d / %d) - every trap box keeps the game's own prompt and "
            "press; the lever / safe-zone switch are unaffected", !vtTrap ? "PBreakerActivator's vtable" : "PursuitBreaker's vtable", st3,
            st4);
    }
    return true;
}

int CachedSlot(void* obj)
{
    for (int i = 0; i < kMaxCache; ++i) { if (g_s[i].obj == obj) { return i; } }
    return -1;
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

// Is obj a handled switch? -> a cache slot. Other switch meshes (wardrobes, buttons, the fuse panel ...) are rejected, the first 8 named.
void Identify(void* obj, ULONGLONG now)
{
    if (!obj || CachedSlot(obj) >= 0) { return; }
    int gid = -1;
    bool dying = false;
    const bool gidOk = ObjIdentity(obj, &gid, &dying);
    if (dying || Rejected(obj, gid, gidOk)) { return; }
    if (!IsSwitchVt(obj)) { return; }
    char mesh[96] = {};
    const bool haveName = SafeMeshName(obj, mesh, sizeof(mesh));
    const int row = haveName ? sh::MeshRow(mesh) : -1;
    if (row < 0) {
        AddReject(obj, gid, gidOk);
        static LONG s_other = 0;
        if (InterlockedIncrement(&s_other) <= 8) {
            // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("switchhand: [SWITCHHAND] NOT OURS - switch %p mesh '%s' is no table row (not a lever / safe-zone handle) - the game's "
                "own press (%ld of 8 logged)", obj, haveName ? mesh : "*** name not read ***", s_other);
        }
        return;
    }
    int bone = -1;
    const bool haveBone = SafeElemId(obj, sh::kSwitchHinges[row].bone, &bone) && bone >= 0;
    if (!haveBone) {
        AddReject(obj, gid, gidOk);
        static LONG s_bone = 0;
        if (InterlockedIncrement(&s_bone) <= 8) {
            // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("switchhand: [SWITCHHAND] NOT HANDLED - %s %p: bone %s not in its model - the game's own prompt and press stay (%ld of 8 "
                "logged)", sh::kSwitchHinges[row].mesh, obj, sh::kSwitchHinges[row].bone, s_bone);
        }
        return;
    }
    int slot = -1;
    for (int k = 0; k < kMaxCache && slot < 0; ++k) { if (!g_s[k].obj) { slot = k; } }
    if (slot < 0) {
        static LONG s_full = 0;
        if (InterlockedIncrement(&s_full) <= 4) {
            // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("switchhand: [SWITCHHAND] *** CACHE FULL *** - %s %p not kept: %d switches already (%ld of 4 logged) - the game's press "
                "stays for it", sh::kSwitchHinges[row].mesh, obj, kMaxCache, s_full);
        }
        return;
    }
    Sw& S = g_s[slot];
    S = Sw{};
    S.obj = obj;
    S.gid = gid;
    S.gidOk = gidOk;
    S.row = row;
    S.bone = bone;
    S.dayTime = g_vtDayTime && IsVt(obj, g_vtDayTime);
    S.seenMs = now;
    static LONG s_found = 0;
    const LONG nf = InterlockedIncrement(&s_found);
    if (nf <= 32) {
        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("switchhand: [SWITCHHAND] %sFOUND %s %p id %d (%s) - bone %s = element %d, state %d (%ld of 32 logged)", nf == 1 ? "FIRST " : "",
            sh::kSwitchHinges[row].mesh, obj, gid, S.dayTime ? "PhysicalSwitchDayTime" : "PhysicalSwitchDI", sh::kSwitchHinges[row].bone,
            bone, State(obj), nf);
    }
}

void ForgetSwitch(int i, const char* why, bool quiet)
{
    Sw& S = g_s[i];
    for (int side = 0; side < 2; ++side) {
        if (g_h[side].sw != i) { continue; }
        g_h[side].sw = -1;
        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("switchhand: [SWITCHHAND] FORGOT - the %s hand's switch %s: %s (nothing written to it)", kSideName[side],
            S.row >= 0 ? sh::kSwitchHinges[S.row].mesh : "?", why);
    }
    static LONG s_said = 0;
    if (!quiet && InterlockedIncrement(&s_said) <= 16) {
        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("switchhand: [SWITCHHAND] FORGOT %s %p - %s | overwrites counted %ld, flips %d (%ld of 16 logged)",
            S.row >= 0 ? sh::kSwitchHinges[S.row].mesh : "?", S.obj, why, S.nOverwrite, S.nFlip, s_said);
    }
    S = Sw{};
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
    void* r[kMaxReady];
    int n = 0;
    for (const Sw& S : g_s) {
        if (S.obj && !S.refused && sh::PickIsNulled(true, S.pub)) { r[n++] = S.obj; }
    }
    for (const Trap& T : g_t) {   // a published trap box: its pick nulled too (trace 20261209_2100)
        if (T.obj && !T.refused && sh::PickIsNulled(true, T.pub)) { r[n++] = T.obj; }
    }
    InterlockedIncrement(&g_readySeq);   // odd: writing
    for (int k = 0; k < n; ++k) { g_readyObj[k] = r[k]; }
    g_readyN = n;
    InterlockedIncrement(&g_readySeq);   // even: settled
}

// The handle bone's local at deg written (spec 4.5): the local read back first, a change since our last write counted (logged once per
// switch). false = a read / write faulted -> the switch is refused (named) and the caller lets go.
bool WriteHandle(Sw& S, float deg)
{
    const sh::SwitchHinge& h = sh::kSwitchHinges[S.row];
    float L[12], cur[12];
    lh::LidLocal(h.offLocal, h.axis, deg, L);
    if (!SafeLocal(S.obj, S.bone, cur)) {
        S.refused = true;
        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("switchhand: [SWITCHHAND] *** READ FAULTED *** - %s %p: not written again, not ready (the game's press stays)", h.mesh, S.obj);
        return false;
    }
    if (S.wrote) {
        float dmax = 0.0f;
        for (int c = 0; c < 12; ++c) { dmax = std::fmax(dmax, std::fabs(cur[c] - S.last[c])); }
        if (dmax > 1e-4f) {
            ++S.nOverwrite;
            if (!S.overwriteSaid) {
                S.overwriteSaid = true;
                // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("switchhand: [SWITCHHAND] OVERWRITE %s %p - the handle's local was changed by the game since our last write (max "
                    "%.4f; logged once per switch, counted on FLIP CALL / LET GO / FORGOT)", h.mesh, S.obj, dmax);
            }
        }
    }
    if (!SafeSetLocal(S.obj, S.bone, L)) {
        S.refused = true;
        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("switchhand: [SWITCHHAND] *** WRITE FAULTED *** - %s %p: not written again, not ready (the game's press stays)", h.mesh, S.obj);
        return false;
    }
    memcpy(S.last, L, sizeof(L));
    S.wrote = true;
    return true;
}

// The hinge in world from the handle bone's parent: pivot = PW . pivot, axis = rot(PW) . axis; the handle end = PW . local . grip.
bool HingeWorld(const Sw& S, float pivotW[3], float axisW[3])
{
    float PW[12];
    if (!SafeParentWorld(S.obj, S.bone, PW)) { return false; }
    const sh::SwitchHinge& h = sh::kSwitchHinges[S.row];
    lh::MulPoint34(PW, h.pivot, pivotW);
    MulRot34(PW, h.axis, axisW);
    return true;
}
bool GripWorld(const Sw& S, float out[3], float* liveDeg)
{
    float PW[12], cur[12], t[3];
    if (!SafeParentWorld(S.obj, S.bone, PW) || !SafeLocal(S.obj, S.bone, cur)) { return false; }
    const sh::SwitchHinge& h = sh::kSwitchHinges[S.row];
    lh::MulPoint34(cur, h.grip, t);
    lh::MulPoint34(PW, t, out);
    if (liveDeg) { *liveDeg = lh::LidAngleFromLocal(h.offLocal, cur, h.axis); }
    return true;
}

// The pin target in world for hand `side` (trace 20261209_1605): parentWorld . live local . PinTarget(row, side) - the fist's spot.
bool PinWorld(const Sw& S, int side, float out[3])
{
    float PW[12], cur[12], tb[3], t[3];
    if (!sh::PinTarget(S.row, side, tb) || !SafeParentWorld(S.obj, S.bone, PW) || !SafeLocal(S.obj, S.bone, cur)) { return false; }
    lh::MulPoint34(cur, tb, t);
    lh::MulPoint34(PW, t, out);
    return true;
}

// The lever HOLD in world for hand `side` (trace 20261209_1625): parentWorld . live local . kLeverHold[side] -> the hand bone origin +
// rotation. False for a row with no posed hold (the safe-zone bar).
bool HoldWorld(const Sw& S, int side, float pos[3], float rot[9])
{
    float h[12], PW[12], cur[12], A[12], H[12], Hr[12];
    // the grip for the way the lever is being moved: picked by the state the grab began in (trace 20261209_1700)
    if (!sh::HoldFor(S.row, side, S.g.startState, h) || !SafeParentWorld(S.obj, S.bone, PW) || !SafeLocal(S.obj, S.bone, cur)) {
        return false;
    }
    for (int r = 0; r < 3; ++r) {   // the 3x4 of the generated row: rotation h[3..11] (row-major), origin h[0..2]
        for (int c = 0; c < 3; ++c) { Hr[4 * r + c] = h[3 + 3 * r + c]; }
        Hr[4 * r + 3] = h[r];
    }
    lh::Compose34(PW, cur, A);
    lh::Compose34(A, Hr, H);
    for (int r = 0; r < 3; ++r) {
        pos[r] = H[4 * r + 3];
        for (int c = 0; c < 3; ++c) { rot[3 * r + c] = H[4 * r + c]; }
    }
    return true;
}

// The hand lets go (spec 4.5 / G5): not flipped -> the handle back at the end it came from, written ONCE, then the game's pose.
void ReleaseHand(int side, const char* what)
{
    SwHandState& H = g_h[side];
    if (H.sw >= 0) {
        Sw& S = g_s[H.sw];
        const bool back = sh::Follows(S.g);
        bool wroteBack = false;
        if (back && !S.refused) { wroteBack = WriteHandle(S, S.g.startDeg); }
        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("switchhand: [SWITCHHAND] LET GO %s hand: %s %p at %.1f deg - %s | %s | overwrites counted %ld", kSideName[side],
            sh::kSwitchHinges[S.row].mesh, S.obj, S.g.deg, what,
            !back ? "after its flip: the game's pose stands"
            : wroteBack ? "before the flip point: the handle written back at its start once, nothing fired"
            : "*** before the flip point, the write back FAULTED ***", S.nOverwrite);
        S.g = sh::Grab{};
        S.wrote = false;
    }
    H.sw = -1;
}

// The flip (spec 4.6): the game's own execute with the action it offers for the state the grab began in; the state read back; changed ->
// the stage jump (the game draws the end pose), our writes stop; unchanged -> the handle written back at its start once.
void Flip(int side, Sw& S, float deg)
{
    void* const player = g_player;
    const sh::SwitchHinge& h = sh::kSwitchHinges[S.row];
    const int s0 = S.g.startState;
    const int act = sh::ActionFor(s0);
    UseInfo info;
    FillInfo(&info, player);
    bool ce = false;
    const bool ceRead = player && SafeCanExecute(S.obj, &info, act, &ce);
    bool called = false;
    int after = State(S.obj);
    char jr = 0;
    bool jumped = false;
    if (ceRead && ce) {
        FillInfo(&info, player);
        called = SafeExecute(player, S.obj, &info);
        after = State(S.obj);
        jumped = called && after != s0 && (after == sh::kStateOn || after == sh::kStateOff) && SafeJump(S.obj, &jr);
        if (!called) { S.refused = true; }
    }
    ++S.nFlip;
    S.g = sh::OnFlipResult(S.g, after);
    const bool changed = after != s0 && (after == sh::kStateOn || after == sh::kStateOff);
    S.wrote = changed ? false : S.wrote;
    if (!changed && !S.refused) { WriteHandle(S, S.g.startDeg); }
    if (changed && RigTwoHandHaptic > 0.0f) { PulseController(side == 0 ? kRightHand : kLeftHand, RigTwoHandHaptic, 40); }
    // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
    LOG("switchhand: [SWITCHHAND] FLIP CALL %s %p (%s hand, flip %d) at %.1f deg (flip point %.1f): action %d (%s), CanExecute %s, execute "
        "%s, state %d -> %d, jump %s | overwrites counted %ld%s", h.mesh, S.obj, kSideName[side], S.nFlip, deg,
        S.g.startDeg + LidOpenFrac * ((S.g.startDeg == 0.0f ? h.onDeg : 0.0f) - S.g.startDeg), act,
        act == sh::kActionTurnOn ? "TurnOn" : act == sh::kActionTurnOff ? "TurnOff" : "?",
        !ceRead ? "*** NOT READ ***" : ce ? "1" : "0 (the game refuses now)",
        called ? "called" : (ceRead && ce) ? "*** FAULTED - not tried again ***" : "not called", s0, after,
        jumped ? (jr ? "1" : "0 (returned false)") : !g_jump ? "OFF (head bytes differ)" : !changed ? "not called (state unchanged)"
        : "*** FAULTED ***", S.nOverwrite,
        changed ? "" : " *** STATE UNCHANGED - the handle back at its start, nothing fired ***");
}

// ======== THE TRAP BOX (spec docs/superpowers/specs/2026-12-09-trap-box-by-hand-design.md; trace docs/traces/20261209_2100_trap_box.md)
// Its own record (Trap / g_t) and functions - nothing above takes a Trap, nothing here takes a Sw. The hatch has no game call; the
// switch's flip is the game's execute with Use (3), success read on the linked trap's +449; no jump (Task 1: it would shut the hatch).

int CachedTrap(void* obj)
{
    for (int i = 0; i < kMaxTrap; ++i) { if (g_t[i].obj == obj) { return i; } }
    return -1;
}

// Is obj a trap box we handle? -> a trap slot. The car alarm (sedan bonnet) / bbox PBreakerActivators are rejected, the first 8 named.
void IdentifyTrap(void* obj, ULONGLONG now)
{
    if (!obj || !IsTrapVt(obj) || CachedTrap(obj) >= 0) { return; }
    int gid = -1;
    bool dying = false;
    const bool gidOk = ObjIdentity(obj, &gid, &dying);
    if (dying || Rejected(obj, gid, gidOk)) { return; }
    char mesh[96] = {};
    const bool haveName = SafeMeshName(obj, mesh, sizeof(mesh));
    if (!haveName || !sh::IsTrapMesh(mesh)) {
        AddReject(obj, gid, gidOk);
        static LONG s_other = 0;
        if (InterlockedIncrement(&s_other) <= 8) {
            // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("switchhand: [SWITCHHAND] TRAP NOT OURS - PBreakerActivator %p mesh '%s' is not the trap box (a car alarm / bbox) - the game's "
                "own press (%ld of 8 logged)", obj, haveName ? mesh : "*** name not read ***", s_other);
        }
        return;
    }
    Trap T{};
    const char* missing = nullptr;
    if (!SafeElemId(obj, sh::kTrapHatch.bone, &T.boneH) || T.boneH < 0) { missing = sh::kTrapHatch.bone; }
    if (!missing && (!SafeElemId(obj, sh::kTrapSwitch.bone, &T.boneS) || T.boneS < 0)) { missing = sh::kTrapSwitch.bone; }
    for (int b = 0; !missing && b < sh::kTrapBreakerN; ++b) {
        if (!SafeElemId(obj, sh::kTrapBreakers[b].bone, &T.boneB[b]) || T.boneB[b] < 0) { missing = sh::kTrapBreakers[b].bone; }
    }
    if (missing) {
        AddReject(obj, gid, gidOk);
        static LONG s_bone = 0;
        if (InterlockedIncrement(&s_bone) <= 8) {
            // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("switchhand: [SWITCHHAND] TRAP NOT HANDLED - %s %p: bone %s not in its model - the game's own prompt and press stay (%ld of 8 "
                "logged)", sh::kTrapHatch.mesh, obj, missing, s_bone);
        }
        return;
    }
    int slot = -1;
    for (int k = 0; k < kMaxTrap && slot < 0; ++k) { if (!g_t[k].obj) { slot = k; } }
    if (slot < 0) {
        static LONG s_full = 0;
        if (InterlockedIncrement(&s_full) <= 4) {
            // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("switchhand: [SWITCHHAND] *** TRAP CACHE FULL *** - %p not kept: %d trap boxes already (%ld of 4 logged) - the game's press "
                "stays for it", obj, kMaxTrap, s_full);
        }
        return;
    }
    T.obj = obj;
    T.gid = gid;
    T.gidOk = gidOk;
    T.seenMs = now;
    T.trapOk = ReadTrapLink(obj, &T.trap, &T.armed);
    g_t[slot] = T;
    static LONG s_found = 0;
    const LONG nf = InterlockedIncrement(&s_found);
    if (nf <= 32) {
        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("switchhand: [SWITCHHAND] %sTRAP FOUND %s %p id %d - bones hatch %d, switch %d, breakers %d %d %d %d | linked trap %p %s, armed %d "
            "(%ld of 32 logged)", nf == 1 ? "FIRST " : "", sh::kTrapHatch.mesh, obj, gid, T.boneH, T.boneS, T.boneB[0], T.boneB[1],
            T.boneB[2], T.boneB[3], T.trap, T.trapOk ? "(a PursuitBreaker)" : "*** NOT READ - the box stays the game's ***", T.armed, nf);
    }
}

void ForgetTrap(int i, const char* why, bool quiet)
{
    Trap& T = g_t[i];
    for (int side = 0; side < 2; ++side) {
        if (g_h[side].trap != i) { continue; }
        g_h[side].trap = -1;
        g_h[side].part = sh::Part::None;
        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("switchhand: [SWITCHHAND] TRAP FORGOT - the %s hand's trap box %p: %s (nothing written to it)", kSideName[side], T.obj, why);
    }
    static LONG s_said = 0;
    if (!quiet && InterlockedIncrement(&s_said) <= 16) {
        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("switchhand: [SWITCHHAND] TRAP FORGOT %p - %s | overwrites counted hatch %ld switch %ld, flips %d (%ld of 16 logged)", T.obj, why,
            T.nOverH, T.nOverS, T.nFlip, s_said);
    }
    T = Trap{};
}

// A part's hinge in world (its parent's live world) and its grip in world (+ its live angle) - HingeWorld / GripWorld's maths for any
// (object, bone, row).
bool PartHingeWorld(void* obj, int bone, const sh::SwitchHinge& h, float pivotW[3], float axisW[3])
{
    float PW[12];
    if (!SafeParentWorld(obj, bone, PW)) { return false; }
    lh::MulPoint34(PW, h.pivot, pivotW);
    MulRot34(PW, h.axis, axisW);
    return true;
}
bool PartGripWorld(void* obj, int bone, const sh::SwitchHinge& h, float out[3], float* liveDeg)
{
    float PW[12], cur[12], t[3];
    if (!SafeParentWorld(obj, bone, PW) || !SafeLocal(obj, bone, cur)) { return false; }
    lh::MulPoint34(cur, h.grip, t);
    lh::MulPoint34(PW, t, out);
    if (liveDeg) { *liveDeg = lh::LidAngleFromLocal(h.offLocal, cur, h.axis); }
    return true;
}

// One bone written at deg about its row's axis; `last` != nullptr = a tracked part (hatch / switch): its local read back first and a
// change since our last write counted (logged once per part per box). false = a read / write faulted -> the box is refused (named).
bool WritePart(Trap& T, int bone, const float offLocal[12], const float axis[3], float deg, float* last, bool* wrote, LONG* nOver,
               bool* overSaid, const char* what)
{
    float L[12], cur[12];
    lh::LidLocal(offLocal, axis, deg, L);
    if (last) {
        if (!SafeLocal(T.obj, bone, cur)) {
            T.refused = true;
            // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("switchhand: [SWITCHHAND] *** TRAP READ FAULTED *** - %p %s: not written again, not ready (the game's press stays)", T.obj, what);
            return false;
        }
        if (*wrote) {
            float dmax = 0.0f;
            for (int c = 0; c < 12; ++c) { dmax = std::fmax(dmax, std::fabs(cur[c] - last[c])); }
            if (dmax > 1e-4f) {
                ++*nOver;
                if (!*overSaid) {
                    *overSaid = true;
                    // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("switchhand: [SWITCHHAND] TRAP OVERWRITE %p %s - its local was changed by the game since our last write (max %.4f; "
                        "logged once per part, counted on LET GO / FLIP CALL / FORGOT)", T.obj, what, dmax);
                }
            }
        }
    }
    if (!SafeSetLocal(T.obj, bone, L)) {
        T.refused = true;
        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("switchhand: [SWITCHHAND] *** TRAP WRITE FAULTED *** - %p %s: not written again, not ready (the game's press stays)", T.obj, what);
        return false;
    }
    if (last) {
        memcpy(last, L, sizeof(L));
        *wrote = true;
    }
    return true;
}
bool WriteHatch(Trap& T, float deg)
{
    return WritePart(T, T.boneH, sh::kTrapHatch.offLocal, sh::kTrapHatch.axis, deg, T.hLast, &T.hWrote, &T.nOverH, &T.overHSaid, "hatch");
}
// The switch + the 4 breakers with it (spec call: they turn with the switch).
bool WriteSwitch(Trap& T, float deg)
{
    if (!WritePart(T, T.boneS, sh::kTrapSwitch.offLocal, sh::kTrapSwitch.axis, deg, T.sLast, &T.sWrote, &T.nOverS, &T.overSSaid, "switch")) {
        return false;
    }
    for (int b = 0; b < sh::kTrapBreakerN; ++b) {
        const sh::TrapBreaker& B = sh::kTrapBreakers[b];
        if (!WritePart(T, T.boneB[b], B.offLocal, B.axis, sh::BreakerDeg(deg, sh::kTrapSwitch.onDeg, B.endDeg), nullptr, nullptr, nullptr,
                       nullptr, B.bone)) {
            return false;
        }
    }
    return true;
}

// The hand lets go of a trap part: the hatch stays where it is; the switch before its flip -> back at 0 (+ breakers) once.
void ReleaseTrapHand(int side, const char* what)
{
    SwHandState& H = g_h[side];
    if (H.trap >= 0) {
        Trap& T = g_t[H.trap];
        if (H.part == sh::Part::Hatch) {
            // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("switchhand: [SWITCHHAND] TRAP LET GO %s hand: the hatch of %p at %.1f deg - %s | left where it is | overwrites counted %ld",
                kSideName[side], T.obj, T.hg.deg, what, T.nOverH);
            T.hg = sh::Grab{};
        } else {
            const bool back = sh::Follows(T.sg);
            bool wroteBack = false;
            if (back && !T.refused) { wroteBack = WriteSwitch(T, 0.0f); }
            // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("switchhand: [SWITCHHAND] TRAP LET GO %s hand: the switch of %p at %.1f deg - %s | %s | overwrites counted %ld", kSideName[side],
                T.obj, T.sg.deg, what,
                !back ? "after its flip: the switch stays where the flip left it"
                : wroteBack ? "before the flip point: the switch + breakers written back at 0 once, nothing fired"
                : "*** before the flip point, the write back FAULTED ***", T.nOverS);
            T.sg = sh::Grab{};
        }
    }
    H.trap = -1;
    H.part = sh::Part::None;
}

// The switch's flip (spec 4.5): the game's own execute with Use (3); success = the linked trap's +449 went 0 -> 1 across the call.
void FlipTrap(int side, Trap& T, float deg)
{
    void* const player = g_player;
    UseInfo info;
    FillInfo(&info, player);
    void* tp = nullptr;
    int before = -1, after = -1;
    ReadTrapLink(T.obj, &tp, &before);
    bool ce = false;
    const bool ceRead = player && SafeCanExecute(T.obj, &info, sh::kActionUse, &ce);
    bool called = false;
    after = before;
    if (ceRead && ce) {
        FillInfo(&info, player);
        called = SafeExecute(player, T.obj, &info);
        void* tp2 = nullptr;
        ReadTrapLink(T.obj, &tp2, &after);
        if (!called) { T.refused = true; }
    }
    ++T.nFlip;
    const bool armed = sh::TrapArmedByUs(before, after);
    T.sg = sh::OnTrapFlipResult(T.sg, armed, sh::kTrapSwitch.onDeg);
    if (!T.refused) { WriteSwitch(T, T.sg.deg); }
    T.swAtEnd = armed;
    T.armed = after;
    if (armed && RigTwoHandHaptic > 0.0f) { PulseController(side == 0 ? kRightHand : kLeftHand, RigTwoHandHaptic, 40); }
    // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
    LOG("switchhand: [SWITCHHAND] TRAP FLIP CALL %s %p (%s hand, flip %d) at %.1f deg (flip point %.1f): action 3 (Use), CanExecute %s, "
        "execute %s, trap %p armed %d -> %d, no jump | overwrites counted hatch %ld switch %ld%s", sh::kTrapHatch.mesh, T.obj, kSideName[side],
        T.nFlip, deg, LidOpenFrac * sh::kTrapSwitch.onDeg, !ceRead ? "*** NOT READ ***" : ce ? "1" : "0 (the game refuses now)",
        called ? "called" : (ceRead && ce) ? "*** FAULTED - not tried again ***" : "not called", tp, before, after, T.nOverH, T.nOverS,
        armed ? " - the switch + breakers drawn at their end" : " *** TRAP NOT ARMED - the switch back at 0, nothing fired ***");
}

// One hand holding a trap part, per tick. Returns busy (still holding).
bool TrapHandTick(int side, SwHandState& H, bool down, bool haveHw, const float hw[3])
{
    Trap& T = g_t[H.trap];
    if (!down) {
        ReleaseTrapHand(side, "the grip let go");
        return false;
    }
    if (T.refused) {
        ReleaseTrapHand(side, "the trap box was refused");
        return false;
    }
    if (H.part == sh::Part::Hatch) {
        if (!sh::HatchFollows(T.hg, T.sg)) {
            // locked under a held switch (spec call): re-based each tick, so it resumes from where it is when the switch is let go
            if (haveHw) {
                for (int k = 0; k < 3; ++k) { H.grabW[k] = hw[k]; }
                T.hg.startDeg = T.hg.deg;
                T.hRaw = T.hg.deg;
            }
        } else if (haveHw) {
            float pivotW[3], axisW[3];
            if (PartHingeWorld(T.obj, T.boneH, sh::kTrapHatch, pivotW, axisW)) {
                // REVIEW C1: the running angle unwrapped against the last one, THEN clamped - past a stop it holds at the stop
                T.hRaw = sh::UnwrapNear(T.hg.startDeg + lh::HandAngleDeg(pivotW, axisW, H.grabW, hw), T.hRaw);
                const float deg = sh::ClampTravel(T.hRaw, sh::kTrapHatch.onDeg);
                if (!WriteHatch(T, deg)) {
                    ReleaseTrapHand(side, "a write faulted");
                    return false;
                }
                T.hg.deg = deg;
            }
        }
        return true;
    }
    if (sh::TrapArmedElsewhere(T.sg, T.armed)) {
        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("switchhand: [SWITCHHAND] TRAP ARMED ELSEWHERE - %p's trap %p went armed while the %s hand held its switch at %.1f deg (a partner / "
            "the game) - hand released, the switch drawn at its end", T.obj, T.trap, kSideName[side], T.sg.deg);
        T.sg = sh::Grab{};
        if (WriteSwitch(T, sh::kTrapSwitch.onDeg)) { T.swAtEnd = true; }
        H.trap = -1;
        H.part = sh::Part::None;
        return false;
    }
    if (sh::Follows(T.sg) && haveHw) {
        float pivotW[3], axisW[3];
        if (PartHingeWorld(T.obj, T.boneS, sh::kTrapSwitch, pivotW, axisW)) {
            const float prev = T.sg.deg;
            // REVIEW I1: the hand's travel applied at the switch grip as anchored at the grab (a grab on the hub stays steady);
            // REVIEW C1: unwrapped against the last running angle, then clamped
            float b[3];
            sh::AnchoredHand(T.sAnchorW, H.grabW, hw, b);
            T.sRaw = sh::UnwrapNear(T.sg.startDeg + lh::HandAngleDeg(pivotW, axisW, T.sAnchorW, b), T.sRaw);
            const float deg = sh::ClampTravel(T.sRaw, sh::kTrapSwitch.onDeg);
            if (!WriteSwitch(T, deg)) {
                ReleaseTrapHand(side, "a write faulted");
                return false;
            }
            T.sg.deg = deg;
            if (sh::CrossesFlip(T.sg, prev, deg, sh::kTrapSwitch.onDeg, LidOpenFrac)) { FlipTrap(side, T, deg); }
        }
    }
    return true;
}

// The nearest trap box part this free hand may take (spec 4.4 / 4.5): PickPart over each cached box. *refuse = a box whose switch grip
// is within reach but may not be taken (why: 1 the game does not offer the box, 2 the hatch below CLEAR) - logged on a squeeze.
struct TrapPick { int i = -1; sh::Part part = sh::Part::None; float d = 0.0f, hatchDeg = 0.0f; };
TrapPick TrapCandidate(const float hw[3], TrapPick* refuse, int* why)
{
    TrapPick best;
    *why = 0;
    for (int i = 0; i < kMaxTrap; ++i) {
        Trap& T = g_t[i];
        if (!T.obj || T.refused) { continue; }
        float gh[3], gs[3], hDeg = 0.0f;
        const bool hRead = PartGripWorld(T.obj, T.boneH, sh::kTrapHatch, gh, &hDeg);
        const float dH = hRead && T.hg.side < 0 ? Dist3(hw, gh) : 1e9f;
        const bool sRead = T.sg.side < 0 && PartGripWorld(T.obj, T.boneS, sh::kTrapSwitch, gs, nullptr);
        const float dS = sRead ? Dist3(hw, gs) : 1e9f;
        const bool clear = hRead && sh::SwitchReachable(hDeg, sh::kTrapClearDeg, sh::kTrapHatch.onDeg);
        const sh::Part p = sh::PickPart(dH, dS, T.pub && clear);
        if (p != sh::Part::Switch && dS <= sh::kReachM && *why == 0) {
            *why = !T.pub ? 1 : 2;
            refuse->i = i;
            refuse->d = dS;
            refuse->hatchDeg = hDeg;
        }
        if (p == sh::Part::None) { continue; }
        const float d = p == sh::Part::Switch ? dS : dH;
        if (best.i < 0 || d < best.d) {
            best.i = i;
            best.part = p;
            best.d = d;
            best.hatchDeg = hDeg;
        }
    }
    return best;
}

void TakeTrap(int side, SwHandState& H, const TrapPick& p, const float hw[3])
{
    Trap& T = g_t[p.i];
    for (int k = 0; k < 3; ++k) { H.grabW[k] = hw[k]; }
    H.trap = p.i;
    H.part = p.part;
    if (p.part == sh::Part::Hatch) {
        T.hg = sh::Grab{};
        T.hg.side = side;
        T.hg.startDeg = sh::ClampTravel(p.hatchDeg, sh::kTrapHatch.onDeg);
        T.hg.deg = T.hg.startDeg;
        T.hRaw = T.hg.startDeg;   // REVIEW C1
        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("switchhand: [SWITCHHAND] TRAP GRAB %s hand: the hatch of %p - the hand %.3f m from its edge (zone %.2f) | hatch at %.1f deg; the "
            "switch may be taken from %.1f deg | box %s", kSideName[side], T.obj, p.d, sh::kReachM, p.hatchDeg, sh::kTrapClearDeg,
            T.pub ? "offered (its prompt withheld)" : "not offered now (its trap armed / the game refuses) - the hatch only");
        return;
    }
    float g[3], sLive = 0.0f;
    const bool sRead = PartGripWorld(T.obj, T.boneS, sh::kTrapSwitch, g, &sLive);
    T.sg = sh::Grab{};
    T.sg.side = side;
    T.sg.startDeg = 0.0f;
    T.sg.deg = 0.0f;
    T.sRaw = 0.0f;   // REVIEW C1
    // REVIEW I1: the anchor = the switch grip where it is now (the hand's own spot if the grip was not read - the old measure)
    for (int k = 0; k < 3; ++k) { T.sAnchorW[k] = sRead ? g[k] : hw[k]; }
    // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
    LOG("switchhand: [SWITCHHAND] TRAP GRAB %s hand: the switch of %p - the hand %.3f m from its handle (zone %.2f) | hatch at %.1f deg (CLEAR "
        "%.1f), switch drawn at %s%.1f deg, starts at 0 | trap %p armed %d; Use fires at %.1f deg", kSideName[side], T.obj, p.d, sh::kReachM,
        p.hatchDeg, sh::kTrapClearDeg, sRead ? "" : "*** not read *** ", sLive, T.trap, T.armed, LidOpenFrac * sh::kTrapSwitch.onDeg);
}

}  // namespace

bool SwitchHandOnNearby(void* player, void* const* gameData, unsigned gameCount, void* const* gazeData, unsigned gazeCount)
{
    if (!LidByHand || !player) { return false; }
    g_player = player;
    if (g_ready != 1) { return false; }   // resolved on the game thread; the vftables are written before g_ready = 1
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
        if (!IsSwitchVt(obj) && !IsTrapVt(obj)) { continue; }   // + the trap box (trace 20261209_2100)
        bool dup = false;
        for (int k = 0; k < n && !dup; ++k) { dup = pub[k] == obj; }
        if (!dup) { pub[n++] = obj; }
    }
    InterlockedIncrement(&g_pubSeq);   // odd: writing
    for (int k = 0; k < n; ++k) { g_pub[k] = pub[k]; }
    g_pubN = n;
    InterlockedIncrement(&g_pubSeq);   // even: settled
    // the game's pick (fusehand.cpp :597): a switch READY and publishable -> the caller writes the game's own null pick
    uintptr_t hp = 0, pick = 0;
    const uintptr_t pl = reinterpret_cast<uintptr_t>(player);
    if (!ReadPtr(pl + kPickHolderOff, &hp) || !hp || !ReadPtr(pl + kPickOff, &pick) || !pick) { return false; }
    bool ready = false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        const LONG s0 = g_readySeq;
        if (s0 & 1) { continue; }
        MemoryBarrier();
        bool hit = false;
        const int rn = g_readyN < kMaxReady ? g_readyN : kMaxReady;
        for (int k = 0; k < rn; ++k) { hit = hit || reinterpret_cast<uintptr_t>(g_readyObj[k]) == pick; }
        MemoryBarrier();
        if (g_readySeq == s0) { ready = hit; break; }
    }
    // the ready set holds only publishable switches (PublishReady) - so ready here = ready AND publishable as of the last game tick
    const bool nullIt = sh::PickIsNulled(ready, ready);
    if (nullIt && InterlockedIncrement(&g_nNull) == 1) {
        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("switchhand: [SWITCHHAND] FIRST NULL PICK - the game picked switch %p (ready, its press offered): its prompt and X are "
            "withheld, the handle is taken by hand | thread %lu", reinterpret_cast<void*>(pick), GetCurrentThreadId());
    }
    return nullIt;
}

void SwitchHandTick(const bool padOwned[2], const bool owns[2])
{
    auto idle = []() {
        g_hold[0] = g_hold[1] = 0;
        g_busy[0] = g_busy[1] = 0;
        SetPin(0, nullptr, 0);
        SetPin(1, nullptr, 0);
    };
    if (!LidByHand) { idle(); return; }
    if (!Ready()) { idle(); return; }
    const ULONGLONG now = GetTickCount64();
    bool any = false;
    for (const Sw& S : g_s) { any = any || S.obj != nullptr; }
    for (const Trap& T : g_t) { any = any || T.obj != nullptr; }   // trace 20261209_2100
    void* pub[kMaxPub];
    const int np = ReadPub(pub);
    // COST (trace): nothing cached and nothing gathered -> this is the whole tick (+ the seqlock read)
    if (!any && np == 0) {
        idle();
        PublishReady();
        return;
    }
    // ---- the level stamp + the instance check (the lids' D-405 rule): before any use of a cached switch this tick ----
    {
        const void* pl = BoneProbeCapturedModel();
        static uintptr_t s_level = 0;
        static int s_next = 0;
        bool rekey = false;
        uintptr_t lv = 0;
        int nx = 0;
        if (pl && LevelStamp(pl, &lv, &nx)) {
            const lh::StampVerdict v = lh::StampChange(s_level, s_next, lv, nx);
            if (v == lh::StampVerdict::Flush) {
                for (int i = 0; i < kMaxCache; ++i) { if (g_s[i].obj) { ForgetSwitch(i, "another level", false); } }
                for (int i = 0; i < kMaxTrap; ++i) { if (g_t[i].obj) { ForgetTrap(i, "another level", false); } }
                for (Reject& r : g_rej) { r = Reject{}; }
            }
            rekey = v == lh::StampVerdict::Rekey;
            s_level = lv;
            s_next = nx;
        }
        for (int i = 0; i < kMaxCache; ++i) {
            Sw& S = g_s[i];
            if (!S.obj) { continue; }
            int idNow = -1;
            bool dying = false;
            const bool readOk = ObjIdentity(S.obj, &idNow, &dying);
            const lh::SlotVerdict v = lh::CheckSlot(S.gidOk, S.gid, readOk, idNow, dying, rekey);
            if (v == lh::SlotVerdict::Rekey) {
                S.gid = idNow;
                S.gidOk = true;
            } else if (v == lh::SlotVerdict::Drop) {
                ForgetSwitch(i, dying ? "the switch is being / has been destroyed" : "a different object lives at its address now", false);
            } else if (!IsSwitchVt(S.obj)) {
                ForgetSwitch(i, "its vtable is no longer a switch's", false);
            }
        }
        // the trap boxes - the same checks (trace 20261209_2100)
        for (int i = 0; i < kMaxTrap; ++i) {
            Trap& T = g_t[i];
            if (!T.obj) { continue; }
            int idNow = -1;
            bool dying = false;
            const bool readOk = ObjIdentity(T.obj, &idNow, &dying);
            const lh::SlotVerdict v = lh::CheckSlot(T.gidOk, T.gid, readOk, idNow, dying, rekey);
            if (v == lh::SlotVerdict::Rekey) {
                T.gid = idNow;
                T.gidOk = true;
            } else if (v == lh::SlotVerdict::Drop) {
                ForgetTrap(i, dying ? "the box is being / has been destroyed" : "a different object lives at its address now", false);
            } else if (!IsTrapVt(T.obj)) {
                ForgetTrap(i, "its vtable is no longer a trap box's", false);
            }
        }
    }
    // ---- the HUD's gathered switches: seen / new; then the ones out of the gather for kForgetMs and not held are forgotten ----
    for (int k = 0; k < np; ++k) {
        const int i = CachedSlot(pub[k]);
        if (i >= 0) {
            g_s[i].seenMs = now;
        } else if (IsTrapVt(pub[k])) {   // a trap box (trace 20261209_2100) - a switch's vtable never takes this branch
            const int t = CachedTrap(pub[k]);
            if (t >= 0) { g_t[t].seenMs = now; } else { IdentifyTrap(pub[k], now); }
        } else {
            Identify(pub[k], now);
        }
    }
    for (int i = 0; i < kMaxCache; ++i) {
        Sw& S = g_s[i];
        if (S.obj && S.g.side < 0 && now - S.seenMs > sh::kForgetMs) { ForgetSwitch(i, "out of the game's gather", true); }
    }
    for (int i = 0; i < kMaxTrap; ++i) {
        Trap& T = g_t[i];
        if (T.obj && T.hg.side < 0 && T.sg.side < 0 && now - T.seenMs > sh::kForgetMs) { ForgetTrap(i, "out of the game's gather", true); }
    }
    // ---- per switch: the state, the action the game offers, its CanExecute -> Publishable (spec 4.3) ----
    void* const player = g_player;
    for (int i = 0; i < kMaxCache; ++i) {
        Sw& S = g_s[i];
        S.pub = false;
        if (!S.obj || S.refused || !player) { continue; }
        S.state = State(S.obj);
        UseInfo info;
        FillInfo(&info, player);
        int act = -1;
        bool ce = false;
        const bool actOk = SafeAction(S.obj, &info, &act);
        const bool ceOk = actOk && act > 0 ? SafeCanExecute(S.obj, &info, act, &ce) : actOk;
        if (!actOk || !ceOk) {
            S.refused = true;
            // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("switchhand: [SWITCHHAND] *** %s FAULTED *** - %s %p: refused, the game's press stays", !actOk ? "ACTION" : "CANEXECUTE",
                sh::kSwitchHinges[S.row].mesh, S.obj);
            continue;
        }
        S.action = act;
        S.canExec = ce;
        S.pub = sh::Publishable(S.state, act, ce);
        if (!S.evalSaid) {
            S.evalSaid = true;
            static LONG s_eval = 0;
            if (InterlockedIncrement(&s_eval) <= 32) {
                // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("switchhand: [SWITCHHAND] FIRST EVAL %s %p - state %d, the game offers action %d, CanExecute %d -> %s (%ld of 32 logged)",
                    sh::kSwitchHinges[S.row].mesh, S.obj, S.state, act, ce ? 1 : 0,
                    S.pub ? "OURS - taken by hand, the prompt withheld"
                    : act == 22 ? "not ours now (a day-time panel out of its hours: the game's 'wrong daytime' press)"
                    : "not ours now (the game offers no on / off press - its prompt as it is)", s_eval);
            }
        }
    }
    // ---- per trap box (trace 20261209_2100): the linked trap (+449), the game's Use + CanExecute -> TrapPublishable. State() is never
    //      read here (+824 is the trap POINTER) ----
    for (int i = 0; i < kMaxTrap; ++i) {
        Trap& T = g_t[i];
        T.pub = false;
        if (!T.obj || T.refused || !player) { continue; }
        T.trapOk = ReadTrapLink(T.obj, &T.trap, &T.armed);
        UseInfo info;
        FillInfo(&info, player);
        int act = -1;
        bool ce = false;
        const bool actOk = SafeAction(T.obj, &info, &act);
        const bool ceOk = actOk && act > 0 ? SafeCanExecute(T.obj, &info, act, &ce) : actOk;
        if (!actOk || !ceOk) {
            T.refused = true;
            // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("switchhand: [SWITCHHAND] *** TRAP %s FAULTED *** - %p: refused, the game's press stays", !actOk ? "ACTION" : "CANEXECUTE",
                T.obj);
            continue;
        }
        T.action = act;
        T.canExec = ce;
        T.pub = sh::TrapPublishable(act, ce, T.trapOk);
        if (T.pub && !T.pubPrev && T.swAtEnd && T.sg.side < 0) {
            // offered again with our switch drawn at its end (the trap was disarmed - when, not established): back at 0 once
            const bool ok = WriteSwitch(T, 0.0f);
            T.swAtEnd = !ok;
            // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("switchhand: [SWITCHHAND] TRAP RE-ARMABLE %p - the game offers it again (trap %p armed %d): the switch + breakers %s", T.obj,
                T.trap, T.armed, ok ? "written back at 0 once" : "*** write FAULTED ***");
        }
        T.pubPrev = T.pub;
        if (!T.evalSaid) {
            T.evalSaid = true;
            static LONG s_teval = 0;
            if (InterlockedIncrement(&s_teval) <= 32) {
                // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("switchhand: [SWITCHHAND] TRAP FIRST EVAL %p - the game offers action %d, CanExecute %d, trap %p %s armed %d -> %s (%ld of 32 "
                    "logged)", T.obj, act, ce ? 1 : 0, T.trap, T.trapOk ? "read," : "*** NOT READ ***,", T.armed,
                    T.pub ? "OURS - the switch by hand, the prompt withheld"
                    : T.trapOk && T.armed == 1 ? "not ours now (its trap is armed - the game refuses the box; the hatch still opens by hand)"
                    : "not ours now (the game offers no Use - its prompt as it is; the hatch still opens by hand)", s_teval);
            }
        }
    }
    // ---- the hands ----
    float hw[2][3] = {};
    bool haveHw[2] = {};
    for (int side = 0; side < 2; ++side) {
        float rot[9];
        long long qpc = 0;
        haveHw[side] = RigGripWorldRead(side, hw[side], rot, &qpc);
    }
    for (int side = 0; side < 2; ++side) {
        SwHandState& H = g_h[side];
        float sq = 0.0f;
        const bool down = GetControllerSqueeze(side == 0 ? kRightHand : kLeftHand, sq) && sq >= kGrip;
        const bool edge = down && !H.prevDown;
        H.prevDown = down;
        bool busy = false;
        if (H.sw >= 0) {
            Sw& S = g_s[H.sw];
            const int stNow = State(S.obj);
            if (!down) {
                ReleaseHand(side, "the grip let go");
            } else if (S.refused) {
                ReleaseHand(side, "the switch was refused");
            } else if (sh::StateChangedElsewhere(S.g, stNow)) {
                // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("switchhand: [SWITCHHAND] CHANGED ELSEWHERE - %s %p went %d -> %d while the %s hand held it (a partner / a quest) - "
                    "hand released, nothing written", sh::kSwitchHinges[S.row].mesh, S.obj, S.g.startState, stNow, kSideName[side]);
                S.g = sh::Grab{};
                S.wrote = false;
                H.sw = -1;
            } else if (sh::Follows(S.g)) {
                float pivotW[3], axisW[3];
                if (haveHw[side] && HingeWorld(S, pivotW, axisW)) {
                    const sh::SwitchHinge& h = sh::kSwitchHinges[S.row];
                    const float prev = S.g.deg;
                    const float deg = sh::ClampTravel(S.g.startDeg + lh::HandAngleDeg(pivotW, axisW, H.grabW, hw[side]), h.onDeg);
                    if (!WriteHandle(S, deg)) {
                        ReleaseHand(side, "a write faulted");
                    } else {
                        S.g.deg = deg;
                        if (sh::CrossesFlip(S.g, prev, deg, h.onDeg, LidOpenFrac)) { Flip(side, S, deg); }
                    }
                }
            }
            busy = H.sw >= 0;
        }
        if (H.sw < 0 && H.trap >= 0) {   // a trap box part in this hand (trace 20261209_2100) - never together with H.sw
            busy = TrapHandTick(side, H, down, haveHw[side], hw[side]);
        }
        if (H.sw < 0 && H.trap < 0 && haveHw[side]) {
            // the nearest publishable, free switch whose handle end is within reach of this hand's grip point
            int bi = -1;
            float bd = 0.0f, bLive = 0.0f;
            for (int i = 0; i < kMaxCache; ++i) {
                Sw& S = g_s[i];
                if (!S.obj || S.refused || !S.pub || !sh::CanTake(S.g, side)) { continue; }
                float gw[3], live = 0.0f;
                if (!GripWorld(S, gw, &live)) { continue; }
                const float d = Dist3(hw[side], gw);
                if (d <= sh::kReachM && (bi < 0 || d < bd)) { bi = i; bd = d; bLive = live; }
            }
            // the trap box parts (trace 20261209_2100): a nearer trap part wins this hand - the switch candidate is dropped this tick, so
            // the switch lines below act exactly as before whenever no trap part is nearer
            TrapPick tref;
            int twhy = 0;
            const TrapPick tp = TrapCandidate(hw[side], &tref, &twhy);
            const bool trapFirst = tp.i >= 0 && (bi < 0 || tp.d < bd);
            if (trapFirst) { bi = -1; }
            if (trapFirst) {
                busy = true;
                if (edge && !padOwned[side] && !owns[side]) {
                    TakeTrap(side, H, tp, hw[side]);
                } else if (edge) {
                    static LONG s_towned = 0;
                    if (InterlockedIncrement(&s_towned) <= 8) {
                        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                        LOG("switchhand: [SWITCHHAND] TRAP GRAB REFUSED %s hand: the %s of %p in reach (%.3f m) - %s (%ld of 8 logged)",
                            kSideName[side], tp.part == sh::Part::Switch ? "switch" : "hatch", g_t[tp.i].obj, tp.d,
                            padOwned[side] ? "an earlier poller owns this press (holster / two-hand / reload)"
                            : "the hand holds a lid / an item / a fuse", s_towned);
                    }
                }
            } else if (edge && twhy != 0 && tp.i < 0 && bi < 0) {
                static LONG s_tref = 0;
                if (InterlockedIncrement(&s_tref) <= 16) {
                    // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("switchhand: [SWITCHHAND] TRAP SWITCH REFUSED %s hand: the switch of %p in reach (%.3f m) - %s (%ld of 16 logged)",
                        kSideName[side], g_t[tref.i].obj, tref.d,
                        twhy == 1 ? "the game does not offer the box now (its trap armed / refused)" : "the hatch is not open far enough",
                        s_tref);
                    if (twhy == 2) {
                        // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                        LOG("switchhand: [SWITCHHAND]   ... the hatch at %.1f deg < CLEAR %.1f deg", tref.hatchDeg, sh::kTrapClearDeg);
                    }
                }
            }
            busy = busy || bi >= 0;
            if (edge && bi >= 0 && !padOwned[side] && !owns[side]) {
                Sw& S = g_s[bi];
                const sh::SwitchHinge& h = sh::kSwitchHinges[S.row];
                S.g = sh::Grab{};
                S.g.side = side;
                S.g.startState = S.state;
                S.g.startDeg = sh::EndDeg(S.state, h.onDeg);
                S.g.deg = S.g.startDeg;
                S.wrote = false;
                for (int k = 0; k < 3; ++k) { H.grabW[k] = hw[side][k]; }
                H.sw = bi;
                busy = true;
                // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("switchhand: [SWITCHHAND] GRAB %s hand: %s %p (%s, state %d) - the hand %.3f m from the handle end (zone %.2f) | handle "
                    "drawn at %.1f deg, starts at %.1f deg; %s fires at %.1f deg", kSideName[side], h.mesh, S.obj,
                    S.dayTime ? "day-time panel" : "PhysicalSwitchDI", S.state, bd, sh::kReachM, bLive, S.g.startDeg,
                    S.state == sh::kStateOff ? "TurnOn" : "TurnOff",
                    S.g.startDeg + LidOpenFrac * ((S.g.startDeg == 0.0f ? h.onDeg : 0.0f) - S.g.startDeg));
            } else if (edge && bi >= 0) {
                static LONG s_owned = 0;
                if (InterlockedIncrement(&s_owned) <= 8) {
                    // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("switchhand: [SWITCHHAND] GRAB REFUSED %s hand: %s in reach (%.3f m) - %s (%ld of 8 logged)", kSideName[side],
                        sh::kSwitchHinges[g_s[bi].row].mesh, bd,
                        padOwned[side] ? "an earlier poller owns this press (holster / two-hand / reload)"
                        : "the hand holds a lid / an item / a fuse", s_owned);
                }
            }
        }
        InterlockedExchange(&g_hold[side], H.sw >= 0 || H.trap >= 0 ? 1 : 0);   // + a trap part (trace 20261209_2100)
        InterlockedExchange(&g_busy[side], busy ? 1 : 0);
        // the palm pin (trace 20261209_1530): the held handle's grip point AFTER this tick's write (or the game's jumped pose after the
        // flip) - held until the grip opens; anything else clears it
        float pin[3], hrot[9];
        if (H.sw >= 0 && !g_s[H.sw].refused && HoldWorld(g_s[H.sw], side, pin, hrot)) {
            SetPin(side, pin, now, hrot);   // the lever: the whole hand in Jay's pose (trace 20261209_1625)
            static volatile LONG s_holdSaid[2] = {};
            if (InterlockedCompareExchange(&s_holdSaid[side], 1, 0) == 0) {
                // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=yes
                LOG("switchhand: [SWITCHHAND] FIRST HOLD %s hand: the hand bone in Jay's pose at (%.3f %.3f %.3f), the controller grip %s "
                    "(%.3f m) - the rig draws the whole hand here, turning with the handle (logged once per hand)", kSideName[side], pin[0],
                    pin[1], pin[2], haveHw[side] ? "at" : "*** not read ***", haveHw[side] ? Dist3(pin, hw[side]) : -1.0f);
            }
        } else if (H.sw >= 0 && !g_s[H.sw].refused && PinWorld(g_s[H.sw], side, pin)) {
            SetPin(side, pin, now);
            static volatile LONG s_pinSaid[2] = {};
            if (InterlockedCompareExchange(&s_pinSaid[side], 1, 0) == 0) {
                // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=yes
                LOG("switchhand: [SWITCHHAND] FIRST PIN %s hand: the fist's spot on the handle at (%.3f %.3f %.3f), the controller grip %s "
                    "(%.3f m); fist offset in the hand frame (%.4f %.4f %.4f) - the rig pins the drawn fist here while held (logged once "
                    "per hand)", kSideName[side], pin[0], pin[1], pin[2], haveHw[side] ? "at" : "*** not read ***",
                    haveHw[side] ? Dist3(pin, hw[side]) : -1.0f, sh::kFistOffset[side][0], sh::kFistOffset[side][1], sh::kFistOffset[side][2]);
            }
        } else if (H.trap >= 0 && !g_t[H.trap].refused &&
                   PartGripWorld(g_t[H.trap].obj, H.part == sh::Part::Hatch ? g_t[H.trap].boneH : g_t[H.trap].boneS,
                                 H.part == sh::Part::Hatch ? sh::kTrapHatch : sh::kTrapSwitch, pin, nullptr)) {
            // THE LATCH (Jay 2026-12-09 at the trap box Task 2 gate: "We need to make sure the hand is latched to the switch this time"):
            // the held part's grip from its LIVE bone world after this tick's write - the drawn fist rides the hatch edge / the switch
            // handle (the SW2 palm pin path, boneblend swPin); the wrist's rotation stays the controller's until the posed grips
            SetPin(side, pin, now);
            static volatile LONG s_tpinSaid[2][2] = {};
            const int pk = H.part == sh::Part::Hatch ? 0 : 1;
            if (InterlockedCompareExchange(&s_tpinSaid[side][pk], 1, 0) == 0) {
                // [PROBE: SWITCHHAND] gate=lid_by_hand  site=HEADSET  log-only=yes
                LOG("switchhand: [SWITCHHAND] TRAP FIRST PIN %s hand on the %s: the grip at (%.3f %.3f %.3f), the controller grip %s (%.3f m) - "
                    "the rig pins the drawn fist here while held (logged once per hand per part)", kSideName[side], pk == 0 ? "hatch" : "switch",
                    pin[0], pin[1], pin[2], haveHw[side] ? "at" : "*** not read ***", haveHw[side] ? Dist3(pin, hw[side]) : -1.0f);
            }
        } else {
            SetPin(side, nullptr, 0);
        }
    }
    // USE BY HAND (test 7 BLOCKER, Jay: "the keys not being grabbable, vital to the mission ... ensure the fix applies to other
    // controller schemes"): the school keys are a PhysicalSwitchDI ('wardrobe_opened_a', "TriggerUse") with no handle to swing - the
    // game offers X only while the camera ray picks it (3 s from afar in test 7, never with the hand at the shelf). Any gathered switch
    // that is no table row: a grip closing INSIDE its world box (+kUseMarginM) runs the game's own execute with the game's own action,
    // once, if the game's CanExecute agrees. The grip is on every controller. The hand only buzzes lightly on entering such a box.
    if (SwitchUseByHand) {
        constexpr float kUseMarginM = 0.10f;
        static bool s_prev[2] = {}, s_inside[2] = {};
        static void* s_last = nullptr;
        static ULONGLONG s_lastMs = 0;
        for (int side = 0; side < 2; ++side) {
            float sq = 0.0f;
            const bool down = GetControllerSqueeze(side == 0 ? kRightHand : kLeftHand, sq) && sq >= kGrip;
            const bool edge = down && !s_prev[side];
            s_prev[side] = down;
            if (!haveHw[side] || g_h[side].sw >= 0 || g_h[side].trap >= 0) { s_inside[side] = false; continue; }
            void* best = nullptr;
            float bestD = 1e9f;
            for (int k = 0; k < np; ++k) {
                void* o = pub[k];
                if (!o || CachedSlot(o) >= 0 || !IsSwitchVt(o)) { continue; }
                float b[6];
                if (!LidObjWorldBox(o, b)) { continue; }
                const float* p = hw[side];
                float d2 = 0.0f;
                for (int a = 0; a < 3; ++a) {
                    const float lo = b[a] - kUseMarginM, hi = b[a + 3] + kUseMarginM;
                    const float e = p[a] < lo ? lo - p[a] : p[a] > hi ? p[a] - hi : 0.0f;
                    d2 += e * e;
                }
                if (d2 == 0.0f) {
                    const float c[3] = { (b[0] + b[3]) * 0.5f, (b[1] + b[4]) * 0.5f, (b[2] + b[5]) * 0.5f };
                    const float dc = Dist3(c, p);
                    if (dc < bestD) { bestD = dc; best = o; }
                }
            }
            if (best && !s_inside[side] && RigTwoHandHaptic > 0.0f) { PulseController(side == 0 ? kRightHand : kLeftHand, RigTwoHandHaptic * 0.5f, 20); }
            s_inside[side] = best != nullptr;
            if (!best || !edge) { continue; }
            if (padOwned[side] || owns[side]) { continue; }
            if (best == s_last && now - s_lastMs < 1000) { continue; }
            void* const player = g_player;
            UseInfo info;
            FillInfo(&info, player);
            int act = -1;
            const bool actOk = player && SafeAction(best, &info, &act);
            bool ce = false;
            FillInfo(&info, player);
            const bool ceOk = actOk && SafeCanExecute(best, &info, act, &ce);
            const int s0 = State(best);
            bool called = false;
            if (ceOk && ce) { FillInfo(&info, player); called = SafeExecute(player, best, &info); }
            s_last = best;
            s_lastMs = now;
            if (called && RigTwoHandHaptic > 0.0f) { PulseController(side == 0 ? kRightHand : kLeftHand, RigTwoHandHaptic, 40); }
            char mesh[96] = {};
            SafeMeshName(best, mesh, sizeof(mesh));
            static LONG s_useN = 0;
            if (InterlockedIncrement(&s_useN) <= 40) {
                // [PROBE: SWITCHHAND] gate=switch_use_by_hand  site=HEADSET  log-only=no
                LOG("switchhand: [SWITCHHAND] USE BY HAND %s hand: switch %p mesh '%s' (the grip inside its box, %.2f m from its centre): action %d%s, "
                    "CanExecute %s, execute %s, state %d -> %d", kSideName[side], best, mesh, bestD, act, actOk ? "" : " (*** NOT READ ***)",
                    !ceOk ? "*** NOT READ ***" : ce ? "1" : "0 (the game refuses now)", called ? "called" : (ceOk && ce) ? "*** FAULTED ***" : "not called",
                    s0, State(best));
            }
        }
    }
    // a held switch stays in the ready set while the game still offers its press: its pick stays nulled, so X cannot start the game's
    // own interaction on the handle the hand is holding
    PublishReady();
}

bool SwitchHandHolding(int side)
{
    if (!LidByHand || side < 0 || side > 1) { return false; }
    return g_hold[side] != 0;
}

bool SwitchHandBusy(int side)
{
    if (!LidByHand || side < 0 || side > 1) { return false; }
    return g_busy[side] != 0;
}

bool SwitchHandPin(int side, float worldGrip[3], float handOffset[3])
{
    if (!LidByHand || side < 0 || side > 1 || !worldGrip || !handOffset) { return false; }
    AcquireSRWLockShared(&g_pinLock);
    const PinPub p = g_pin[side];
    ReleaseSRWLockShared(&g_pinLock);
    if (!p.on || p.hold || !sh::PinFresh(GetTickCount64(), p.at)) { return false; }   // a HOLD is SwitchHandPose's
    for (int k = 0; k < 3; ++k) { worldGrip[k] = p.p[k]; handOffset[k] = p.off[k]; }
    return true;
}

bool SwitchHandPose(int side, float pos[3], float rot[9])
{
    if (!LidByHand || side < 0 || side > 1 || !pos || !rot) { return false; }
    AcquireSRWLockShared(&g_pinLock);
    const PinPub p = g_pin[side];
    ReleaseSRWLockShared(&g_pinLock);
    if (!p.on || !p.hold || !sh::PinFresh(GetTickCount64(), p.at)) { return false; }
    for (int k = 0; k < 3; ++k) { pos[k] = p.p[k]; }
    for (int k = 0; k < 9; ++k) { rot[k] = p.rot[k]; }
    return true;
}

}  // namespace dlvr
