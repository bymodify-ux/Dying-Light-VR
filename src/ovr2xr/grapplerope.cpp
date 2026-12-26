// grapple_rope_swing - the grappling hook as a rope you swing on, + the throw wait. See grapplerope.h.
//
// Ported from the leoamaro01 fork (PR #45 head 6e52cdb, climbhand.cpp P7 :3132-3608 + its walk helpers :1146-1275), re-pointed at OUR
// code (trace docs/traces/20261202_1330_grapple_rope_swing.md, design docs/superpowers/specs/2026-12-02-grapple-rope-swing-design.md):
//   - where it runs: OUR walklook detour on the walk-speed setter +ED2040 (boneblend.cpp), the player's call only;
//   - the local player: the GameDI chain roomscale.cpp uses (*(*(*(GameDI+1344)+184)+88), GameDI = gamedll qword +1C16348);
//   - the walk object: roomscale's resolve (PhysicsBind -> bind vfunc +0xB0 -> walk interface; full = iface - 0x700, vtable engine
//     +86DC38) + the fork's three byte-gated walk vfuncs (in the air +0x468, vertical speed +0x260 / clear +0x268);
//   - the momentum hand-off: OUR climbing launch (ClimbLaunchVelocity -> ForceLogicJump +D4D330), not the fork's air carry
//     (SetLinearVel is servoed away by the walk - RUN CL13, climbing.cpp:2516);
//   - the gates: the switch, the local player, no co-op peer (Jay: single-player only - climbing's gate), no climb holding the player;
//   - the triggers: unchanged (Jay: "we're not changing LT/RT") - LT throws (the game's) and HOLDS the rope; RT pulls while a rope holds.
// Every game address is checked on use: the install refuses unless climbing's exact-build guard passes (SHA of OUR Steam engine
// e9fbfc2c / gamedll 97046bba, or of the Epic pair - trace 20261221_1053, which also gave every rva here an EGL row, read through
// buildrva::Gd / Eng once at Install); the code patch, the leave-group call and the walk vfuncs are each byte-checked first
// (2026-12-02: all MATCH the fork's bytes - ENGINE_ARCHITECTURE, the grapple section; 2026-12-21: equal at the EGL addresses too).
#include "grapplerope.h"

#include "grapplerope_logic.h"
#include "climbing.h"     // ClimbNativeBuildSupported, ClimbActive, ClimbLaunchVelocity
#include "coopnet.h"      // CoopNetPeers - the single-player gate
#include "controllers.h"
#include "padlayout.h"   // UtilityBumperOn (the left bumper is the grapple / UV lamp)  // GetControllerTrigger, GetControllerGripPose (the yank)
#include "headpose.h"     // GetHeadPose (the yank: the right hand closing on the head)
#include "throwable.h"    // ThrowableHookSelected - the throw wait's eligibility
#include "cheats.h"       // CheatGrappleRangeActive - a long catch after LT release auto-pulls (trace 20261205_1300)
#include "weaponcatch.h"  // TriggersSwapped - F5b stage 1: hold / pull follow the swapped triggers (trace 20261211_1930)

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>

#include "../common/buildrva.h"   // the EGL rvas on the Epic build (trace 20261221_1053)
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

// [DEP: grapple_rope_swing] required-for=the grappling hook as a rope you swing on + the throw wait (GrappleRopeSwing; Jay 2026-12-02:
//      the fork's items 3 + 4 -> "Hold to swing", "we'll have the RT for the pull", "We'll make it a switch for now"; trace
//      20261202_1330). tree=LOADBEARING while 1 (the walk vector is replaced while a rope holds; the game's pull end is patched over while
//      held; the rope's look getter answers null for our swing; RT is withheld on a rope; LT is held back by the throw wait). Off = every
//      entry point returns at its first test; a rope held when it is switched off lets go (the patch restored). HEADSET.
//      DEFAULT ON 2026-12-02 - Tier A: verified RUN GR3 (Jay "Done. That's worked well"), Jay "Ship ON" (trace 20261202_1450).
bool GrappleRopeSwing = true;

namespace {

namespace gr = grapplerope;

// --- gamedll (Steam, OUR 97046bba) ---
constexpr uintptr_t kGameDiRva     = 0x1C16348;   // qword GameDI (roomscale.cpp kGameDiRva, the same chain)
constexpr uintptr_t kRopeCtlSlot   = 3200;        // PlayerDI+3200 = RopeLocomotionController (INV-267 / INV-273)
constexpr uintptr_t kRopeCtlVtRva  = 0x17310D8;   // its primary vtable (INV-267)
// kRopeStateOff / kRopeHookOff / kRopeTimeOff / kRopeLimitOff / kRopeStatePull: grapplerope.h (shared with cheats.cpp).
constexpr uintptr_t kRopeTargetDir = 0x94;        // +148 the stored target's second vec3 (INV-267; +5AA8D0: both non-zero = stored)
constexpr uintptr_t kRopeRefused   = 193;         // +193 the target refused (INV-273)
constexpr uintptr_t kRopeCharOff   = 0xA0;        // +160 / +168 the hooked character (gr4 +D78C80 :617-661)
constexpr float     kRopeNoTimeout = 1.0e6f;
constexpr int       kGroupRope     = 24;          // the rope's controller group (the fork's +D759E4 read)
constexpr uintptr_t kEndJccRva     = 0xD79AD1;    // +D78C80's end-block guard (the fork's; bytes MATCH ours)
const unsigned char kEndJcc[6]  = { 0x0F, 0x84, 0xC3, 0x03, 0x00, 0x00 };   // je  +D79E9A
const unsigned char kEndSkip[6] = { 0xE9, 0xC4, 0x03, 0x00, 0x00, 0x90 };   // jmp +D79E9A | nop
constexpr uintptr_t kLookSlot      = 28;          // the rope's GetILookController (INV-272 (3))
constexpr uintptr_t kLookFnRva     = 0xD7E160;
constexpr uintptr_t kLeaveGroupRva = 0xB9F4F0;    // leave a controller group (the fork's zipline / rope exit)
const unsigned char kLeaveGroupBytes[13] = { 0x40, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x80, 0x79, 0x50, 0x00, 0x48, 0x8B, 0xF1 };
// --- engine (Steam, OUR e9fbfc2c) ---
constexpr uintptr_t kWalkFullVtRva = 0x86DC38;    // CODEPhysicsWalkFly full-object vtable (roomscale.cpp / climbing.cpp)
constexpr uintptr_t kBindWalkVfn = 0xB0, kWalkIfaceToFull = 0x700;
constexpr uintptr_t kWalkAirVfn = 0x468, kWalkVertSetVfn = 0x260, kWalkVertClrVfn = 0x268;
const unsigned char kWalkAirBytes[12] = { 0x0F, 0xB6, 0x81, 0xC0, 0x02, 0x00, 0x00, 0xD0, 0xE8, 0x24, 0x01, 0xC3 };   // +3D37E0
const unsigned char kWalkVertSetBytes[9] = { 0xF3, 0x0F, 0x11, 0x89, 0xAC, 0x00, 0x00, 0x00, 0xC3 };                // +3D3760
const unsigned char kWalkVertClrBytes[11] = { 0xC7, 0x81, 0xAC, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC3 };    // +3D3770
constexpr const char* kPhysicsBindExport = "?PhysicsBind@IControlObject@@QEAAPEAVIPhysicsBind@@XZ";
constexpr const char* kWorldPosExport = "?GetWorldPosition@IControlObject@@QEBA?AVvec3@@XZ";
// trace 20261202_1420 F1: the floor ray - the export and arguments climbing.cpp casts with (:55 / :510 / CastOwner :669)
constexpr const char* kRaytraceExport =
    "?Raytrace@IGSObject@@QEAAEEPEAUSCollision@@AEBVvec3@@AEAV3@GPEAVIControlObject@@IIH@Z";
using RayFn = unsigned char(__fastcall*)(void*, unsigned char, void*, const float*, float*, unsigned short, void*, unsigned, unsigned, int);

using PhysicsBindFn = void*(__fastcall*)(void* control);
using GetterFn      = void*(__fastcall*)(void* self);
using WorldPosFn    = float*(__fastcall*)(void* control, float* out);
using LeaveGroupFn  = void(__fastcall*)(uintptr_t player, int group);
using RopeLookFn    = uintptr_t(__fastcall*)(uintptr_t self);

// install (game thread writes; the pad thread reads g_gd / g_inst)
volatile LONG       g_inst = 0;        // 0 not tried, 1 live, -1 refused (named once)
int                 g_instTries = 0;   // climbing's guard can be busy (a try-lock): retried for a while before refusing
volatile uintptr_t  g_gd = 0;
uintptr_t           g_en = 0;
// trace 20261221_1053: the loaded build's addresses, resolved once in Install BEFORE g_gd is published (every reader tests g_gd first)
uintptr_t           g_rGameDi = 0;     // g_gd + Gd(kGameDiRva)
uintptr_t           g_rRopeVt = 0;     // g_gd + Gd(kRopeCtlVtRva)
uintptr_t           g_rWalkVtRva = 0;  // Eng(kWalkFullVtRva) - compared against fvt - g_en
PhysicsBindFn       g_bind = nullptr;
WorldPosFn          g_worldPos = nullptr;
LeaveGroupFn        g_leave = nullptr;
RopeLookFn          g_trueLook = nullptr;
uintptr_t           g_endAt = 0;       // the je's address; 0 = not available (bytes differ / alignment / a failed write)
bool                g_endKept = false; // the skip is written now
volatile LONG       g_saidVfn = 0;
RayFn               g_ray = nullptr;   // null = the floor ray is skipped (the walk's own flag only) - said in the INSTALLED line

// the rope (game thread only, except the interlocked publications)
gr::Rope            g_rope;
int                 g_prevState = -1;
float               g_prevFeet[3] = {};
bool                g_havePrev = false;
LARGE_INTEGER       g_qpc = {}, g_qpf = {};
float               g_measV[3] = {};
bool                g_haveMeas = false;
float               g_sent[3] = {};
float               g_lift = 0.0f;     // the walk's vertical speed the rope asks for (>= 0; 0 = cleared)
bool                g_vertSet = false;
bool                g_free = false;    // let go: flying free on the rope's last velocity until MoveController has the walk
ULONGLONG           g_freeT0 = 0;
bool                g_timeSaid = false;
long                g_seq = 0;         // ropes caught this session
ULONGLONG           g_traceMs = 0;
int                 g_traceLines = 0;
volatile LONG       g_ropeOnPub = 0;   // a rope holds (game thread writes; the pad thread and the look hook read)
volatile LONG       g_saidFirst = 0;
// trace 20261202_1420 F3: the hand-back to the game's pull (RT + a right-hand yank)
volatile LONG       g_handedBack = 0;  // the game's own pull runs the rope now (game thread sets; cleared when the rope leaves state 3)
volatile LONG       g_handBackRt = 0;  // RT still withheld after a hand-back until it is released (pad thread clears)
bool                g_firstCall = false;   // set at a catch; the first rope walk call after it consumes it (trace 20261205_1300)
float               g_savedLim = -1.0f;// the game's pull limit before our first hold-off on this rope (-1 unread)
float               g_prevHandHead = -1.0f;   // the right hand's distance to the head on the last rope walk call (-1 none)
LARGE_INTEGER       g_prevYankQpc = {};
volatile LONG       g_saidLook = 0;    // F5: the look-refused line once a session
volatile LONG64     g_wHandBacks = 0, g_wFloor = 0;
constexpr float     kLiftK = 0.6f, kLiftMax = 30.0f;
constexpr long      kTraced = 1000;    // trace 20261202_1420: every rope is traced (GR1's streetlight orbit was rope > 6, untraced) ...
constexpr ULONGLONG kTraceEveryMs = 100;
constexpr int       kTraceMax = 80;    // ... at most this many lines each ...
constexpr long      kTraceSession = 3000;   // ... and at most this many in a session (INV-9)
long                g_traceTotal = 0;
// 5 s window (INV-9: stamped on every counted event)
volatile LONG64     g_wCalls = 0, g_wPulling = 0, g_wWalls = 0, g_wStarts = 0, g_wEnds = 0, g_wVertFail = 0, g_wTimeHeld = 0,
                    g_wLookRefused = 0, g_wRtHeld = 0, g_wWaits = 0;
volatile LONG64     g_winMs = 0;

bool RdQ(uintptr_t a, uintptr_t* out)
{
    __try { *out = *reinterpret_cast<const uintptr_t*>(a); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool RdI(uintptr_t a, int* out)
{
    __try { *out = *reinterpret_cast<const int*>(a); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool RdF(uintptr_t a, float* out)
{
    __try { *out = *reinterpret_cast<const float*>(a); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool RdF3(uintptr_t a, float out[3])
{
    __try { std::memcpy(out, reinterpret_cast<const void*>(a), 12); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool RdB(uintptr_t a, unsigned char* out)
{
    __try { *out = *reinterpret_cast<const unsigned char*>(a); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WrF(uintptr_t a, float v)
{
    __try { *reinterpret_cast<float*>(a) = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool BytesMatch(uintptr_t at, const unsigned char* bytes, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        unsigned char b = 0;
        if (!RdB(at + i, &b) || b != bytes[i]) { return false; }
    }
    return true;
}

uintptr_t LocalPlayer()
{
    const uintptr_t gd = g_gd;
    uintptr_t gdi = 0, a = 0, b = 0, p = 0;
    if (gd && RdQ(g_rGameDi, &gdi) && gdi && RdQ(gdi + 1344, &a) && a && RdQ(a + 184, &b) && b && RdQ(b + 88, &p)) { return p; }
    return 0;
}

uintptr_t RopeCtl(uintptr_t player)
{
    uintptr_t ctl = 0, vt = 0;
    if (!player || !RdQ(player + kRopeCtlSlot, &ctl) || !ctl || !RdQ(ctl, &vt) || vt != g_rRopeVt) { return 0; }
    return ctl;
}

bool Feet(uintptr_t player, float out[3])
{
    if (!g_worldPos) { return false; }
    __try {
        alignas(16) float v[4] = {};
        g_worldPos(reinterpret_cast<void*>(player + 0x18), v);
        out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// trace 20261202_1420 F1 (Jay: "Down-ray"): a floor within kFloorM below the feet. One ray from the feet + 0.30 m down to - 0.25 m,
// the arguments climbing's CastOwner uses (any geometry, the player's own control object excluded). The walk's in-the-air flag reads 1
// under the rope controller even standing (GR1 rope #4), so this decides "grounded" while a rope holds. Game thread.
bool FloorNear(uintptr_t player, const float feet[3])
{
    if (!g_ray) { return false; }
    const float start[3] = { feet[0], feet[1] + 0.30f, feet[2] };
    float end[3] = { feet[0], feet[1] - 0.25f, feet[2] };
    alignas(16) unsigned char collision[128] = {};
    *reinterpret_cast<int*>(collision + 32) = -1;   // as climbing's CastOwner / the fork's caster initialise it
    unsigned char hit = 0;
    __try {
        hit = g_ray(reinterpret_cast<void*>(player + 40), 0x37, collision, start, end, 0, reinterpret_cast<void*>(player + 24), 8u, 0u, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    // a hit above the feet (a ledge passed at knee height mid-swing) is not a floor under them
    return hit && std::isfinite(end[1]) && end[1] <= feet[1] + 0.05f && feet[1] - end[1] <= gr::kFloorM;
}

// The player's walk interface (roomscale.cpp ResolveWalk's chain), 0 + why when it is not CODEPhysicsWalkFly's.
uintptr_t WalkIface(uintptr_t player, const char** why)
{
    *why = "ok";
    if (!g_bind) { *why = "no PhysicsBind export"; return 0; }
    __try {
        void* bind = g_bind(reinterpret_cast<void*>(player + 0x18));
        if (!bind) { *why = "PhysicsBind returned null"; return 0; }
        uintptr_t bvt = 0, getter = 0;
        if (!RdQ(reinterpret_cast<uintptr_t>(bind), &bvt) || !RdQ(bvt + kBindWalkVfn, &getter) || !getter) {
            *why = "the bind's walk getter is unreadable";
            return 0;
        }
        void* iface = reinterpret_cast<GetterFn>(getter)(bind);
        if (!iface) { *why = "no walk body yet"; return 0; }
        uintptr_t fvt = 0;
        if (!RdQ(reinterpret_cast<uintptr_t>(iface) - kWalkIfaceToFull, &fvt) || fvt - g_en != g_rWalkVtRva) {
            *why = "the walk object is not CODEPhysicsWalkFly - REFUSED";
            return 0;
        }
        return reinterpret_cast<uintptr_t>(iface);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *why = "a call faulted";
        return 0;
    }
}

// The walk interface's vfunc at `slot` if its code is byte-for-byte what was read (the fork's gate); 0 otherwise (logged once).
uintptr_t WalkVfn(uintptr_t iface, uintptr_t slot, const unsigned char* bytes, size_t n, const char* name)
{
    uintptr_t vt = 0, fn = 0;
    if (!RdQ(iface, &vt) || !RdQ(vt + slot, &fn) || !fn) { return 0; }
    if (!BytesMatch(fn, bytes, n)) {
        if (InterlockedCompareExchange(&g_saidVfn, 1, 0) == 0) {
            // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=no
            LOG("[GRAPPLEROPE] walk interface vfunc +0x%llX (%s) at engine+0x%llX does NOT match the bytes read on e9fbfc2c - REFUSED "
                "(logged once): the rope's %s is skipped", static_cast<unsigned long long>(slot), name,
                static_cast<unsigned long long>(fn - g_en), name);
        }
        return 0;
    }
    return fn;
}
int WalkAirborne(uintptr_t iface)   // 1 / 0, -1 unreadable
{
    const uintptr_t fn = iface ? WalkVfn(iface, kWalkAirVfn, kWalkAirBytes, sizeof(kWalkAirBytes), "in the air") : 0;
    if (!fn) { return -1; }
    __try { return reinterpret_cast<bool(__fastcall*)(uintptr_t)>(fn)(iface) ? 1 : 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
bool WalkVertical(uintptr_t iface, bool set, float vy)
{
    const uintptr_t fn = !iface ? 0
        : (set ? WalkVfn(iface, kWalkVertSetVfn, kWalkVertSetBytes, sizeof(kWalkVertSetBytes), "vertical speed")
               : WalkVfn(iface, kWalkVertClrVfn, kWalkVertClrBytes, sizeof(kWalkVertClrBytes), "clear vertical"));
    if (!fn) { return false; }
    __try {
        if (set) { reinterpret_cast<void(__fastcall*)(uintptr_t, float)>(fn)(iface, vy); }
        else     { reinterpret_cast<void(__fastcall*)(uintptr_t)>(fn)(iface); }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return true;
}

// The rope's look getter (vtable +17310D8 slot 28, swapped once). Game thread, every look selection.
// [LOADBEARING: grapple_rope_swing look] while our swing holds the LOCAL player's rope it answers null, so LookController keeps the
//      look (Jay 2026-12-02 view: "Go ahead"); every other rope / state = the game's answer.
uintptr_t __fastcall RopeLookHook(uintptr_t self)
{
    const uintptr_t r = g_trueLook(self);
    if (!r || (g_ropeOnPub == 0 && g_handedBack == 0)) { return r; }   // F3: also while the game's pull runs a handed-back rope
    const uintptr_t lp = LocalPlayer();
    if (gr::RopeTakesLook(true, lp != 0 && RopeCtl(lp) == self)) { return r; }
    InterlockedIncrement64(&g_wLookRefused);
    if (InterlockedCompareExchange(&g_saidLook, 1, 0) == 0) {   // F5: once a session (GR1 printed it 45 x)
        // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=no
        LOG("[GRAPPLEROPE] the rope's own look (it turns the game's look toward the hook) REFUSED while our swing holds - the look "
            "stays LookController's (logged once a session; the 5 s line counts the refused selections)");
    }
    return 0;
}

// Write the pull's end-block branch as the skip (true) or the game's je (false): one compare-exchange of the aligned qword holding it.
bool EndWrite(bool skip)
{
    const uintptr_t at = g_endAt;
    if (!at) { return false; }
    const uintptr_t q = at & ~static_cast<uintptr_t>(7);
    const size_t off = static_cast<size_t>(at - q);
    const unsigned char* const from = skip ? kEndJcc : kEndSkip;
    const unsigned char* const to = skip ? kEndSkip : kEndJcc;
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(q), 8, PAGE_EXECUTE_READWRITE, &old)) { return false; }
    bool ok = false;
    __try {
        const LONG64 cur = *reinterpret_cast<volatile LONG64*>(q);
        unsigned char b[8];
        std::memcpy(b, &cur, 8);
        if (std::memcmp(b + off, to, 6) == 0) {
            ok = true;
        } else if (std::memcmp(b + off, from, 6) == 0) {
            std::memcpy(b + off, to, 6);
            LONG64 nv = 0;
            std::memcpy(&nv, b, 8);
            ok = InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(q), nv, cur) == cur;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    DWORD tmp = 0;
    VirtualProtect(reinterpret_cast<void*>(q), 8, old, &tmp);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(q), 8);
    return ok;
}

// [LOADBEARING: grapple_rope_swing end patch] keep the game's pull from ending itself while our held rope holds (want), or give it
// its end back. A failed write switches the skip off for the session after one restore attempt.
void KeepOn(bool want)
{
    if (want == g_endKept || !g_endAt) { return; }
    if (EndWrite(want)) {
        g_endKept = want;
        return;
    }
    if (want) { EndWrite(false); }
    g_endAt = 0;
    g_endKept = false;
    // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=no
    LOG("[GRAPPLEROPE] *** the pull's end-block branch gamedll+%llX could not be %s - off for this session: the game's rope may end "
        "itself under a held rope (ours then lets go) ***", static_cast<unsigned long long>(kEndJccRva), want ? "skipped" : "restored");
}

bool Install()
{
    if (g_inst != 0) { return g_inst == 1; }
    if (!g_gd) {
        const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
        const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
        if (!gd || !en) { return false; }
        g_en = reinterpret_cast<uintptr_t>(en);
        g_bind = reinterpret_cast<PhysicsBindFn>(GetProcAddress(en, kPhysicsBindExport));
        g_worldPos = reinterpret_cast<WorldPosFn>(GetProcAddress(en, kWorldPosExport));
        // trace 20261221_1053: the loaded build's addresses (Steam unchanged; EGL rows on Epic), written before g_gd is published
        const uintptr_t gdb = reinterpret_cast<uintptr_t>(gd);
        g_rGameDi = gdb + buildrva::Gd(kGameDiRva);
        g_rRopeVt = gdb + buildrva::Gd(kRopeCtlVtRva);
        g_rWalkVtRva = buildrva::Eng(kWalkFullVtRva);
        g_gd = gdb;
    }
    if (!ClimbNativeBuildSupported()) {
        if (++g_instTries < 600) { return false; }   // climbing's guard is a try-lock: ~10 s of walk calls before it is a refusal
        InterlockedExchange(&g_inst, -1);
        // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing (install)  site=FLAT  log-only=no
        LOG("[GRAPPLEROPE] REFUSED - not an exact verified Steam or Epic engine / gamedll (climbing's SHA guard, see its [CLIMB] READY / "
            "REFUSED line): the grappling hook stays the game's this launch");
        return false;
    }
    const char* why = nullptr;
    if (!g_bind || !g_worldPos) { why = "the engine does not export PhysicsBind / GetWorldPosition"; }
    const uintptr_t leaveAt = g_gd + buildrva::Gd(kLeaveGroupRva);
    const bool leaveOk = BytesMatch(leaveAt, kLeaveGroupBytes, sizeof(kLeaveGroupBytes));
    if (!why && !leaveOk) { why = "the leave-group call's bytes do NOT match"; }
    const uintptr_t endAt = g_gd + buildrva::Gd(kEndJccRva);
    const bool endBytes = BytesMatch(endAt, kEndJcc, sizeof(kEndJcc));
    const bool endFits = (endAt & 7) <= 2;
    const char* lookWhy = nullptr;
    if (!why) {
        g_leave = reinterpret_cast<LeaveGroupFn>(leaveAt);
        g_endAt = endBytes && endFits ? endAt : 0;
        g_ray = reinterpret_cast<RayFn>(GetProcAddress(reinterpret_cast<HMODULE>(g_en), kRaytraceExport));   // F1 (optional)
        void** slot = reinterpret_cast<void**>(g_rRopeVt + 8 * kLookSlot);
        uintptr_t cur = 0;
        DWORD old = 0;
        if (!RdQ(reinterpret_cast<uintptr_t>(slot), &cur) || cur != g_gd + buildrva::Gd(kLookFnRva)) {
            lookWhy = "*** slot 28 does not hold the expected getter +D7E160 - the rope's look stays the game's ***";
        } else if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) {
            lookWhy = "*** VirtualProtect on the vtable slot failed - the rope's look stays the game's ***";
        } else {
            g_trueLook = reinterpret_cast<RopeLookFn>(cur);   // valid before the swap goes live
            InterlockedExchangePointer(slot, reinterpret_cast<void*>(&RopeLookHook));
            VirtualProtect(slot, sizeof(void*), old, &old);
        }
    }
    InterlockedExchange(&g_inst, why ? -1 : 1);
    // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing (install)  site=FLAT  log-only=no
    LOG("[GRAPPLEROPE] %s%s | rope controller PlayerDI+%llu vtable gamedll+%llX | let go = leave group %d via gamedll+%llX (%s) | the "
        "pull's own end at gamedll+%llX: %s | the rope's look (vtable slot %llu): %s | RT pulls at %.2f m/s, LT held >= %.2f holds the "
        "rope, the throw waits up to %u ms | single-player only (CoopNetPeers == 0) | floor ray %s (within %.2f m) | RT + a right-hand "
        "yank >= %.1f m/s toward the head hands the rope back to the game's pull",
        why ? "*** NOT INSTALLED - " : "INSTALLED - the grappling hook is a rope you swing on (grapple_rope_swing)", why ? why : "",
        static_cast<unsigned long long>(kRopeCtlSlot), static_cast<unsigned long long>(kRopeCtlVtRva), kGroupRope,
        static_cast<unsigned long long>(kLeaveGroupRva), leaveOk ? "bytes OK" : "*** bytes do NOT match ***",
        static_cast<unsigned long long>(kEndJccRva),
        g_endAt ? "bytes OK - skipped while a held rope holds" : (!endBytes ? "*** bytes do NOT match - the game's rope may end itself ***"
                                                                            : "*** not in one aligned qword - left alone ***"),
        static_cast<unsigned long long>(kLookSlot), why ? "not swapped" : (lookWhy ? lookWhy : "swapped - our swing keeps the look"),
        gr::kPullMps, gr::kHoldOff, gr::kFireHoldMs,
        g_ray ? "resolved" : "*** NOT RESOLVED - the walk's own flag only (a rope caught standing may sink) ***", gr::kFloorM, gr::kYankMps);
    return !why;
}

const char* EndName(int e)
{
    static const char* const k[] = { "-", "the jump button", "landed after air time", "reached the hook", "the safety time out",
                                     "LT released", "*** the game's rope left its pull first ***" };
    static_assert(sizeof(k) / sizeof(k[0]) == gr::kReCount, "one name per RopeEnd");
    return e >= 0 && e < gr::kReCount ? k[e] : "?";
}

// Hand the momentum on (MoveController has the walk again, or the free flight timed out): the rope's vertical cleared, then our
// climbing launch (ForceLogicJump) carries the velocity. On the ground: nothing is launched.
void HandOff(uintptr_t player, bool grounded, ULONGLONG now, const char* what)
{
    const float v[3] = { g_rope.v[0], g_rope.v[1], g_rope.v[2] };
    g_free = false;
    const char* w = "";
    const uintptr_t wi = WalkIface(player, &w);
    if (g_vertSet || g_lift > 0.0f) { WalkVertical(wi, false, 0.0f); }
    g_vertSet = false;
    g_lift = 0.0f;
    const char* lw = "on the ground - nothing launched";
    bool handed = false;
    if (!grounded) { handed = ClimbLaunchVelocity(player, v, &lw); }
    // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=no
    LOG("[GRAPPLEROPE] ROPE #%ld MOMENTUM %s - %s, %llu ms after letting go | velocity (%.2f, %.2f, %.2f) m/s (%.2f m/s sideways) | %s",
        g_seq, handed ? "HANDED ON (ForceLogicJump)" : "NOT HANDED ON", what, static_cast<unsigned long long>(now - g_freeT0),
        v[0], v[1], v[2], std::sqrt(v[0] * v[0] + v[2] * v[2]), lw);
}

// Let go: the game's pull gets its end back, then the rope controller leaves its group (its own exit); the body flies free on the
// rope's velocity until MoveController has the walk (free = false: a climb took the player - no flight).
void LetGo(uintptr_t player, const char* why, ULONGLONG now, bool free)
{
    KeepOn(false);
    const float v[3] = { g_rope.v[0], g_rope.v[1], g_rope.v[2] };
    const ULONGLONG ms = now - g_rope.t0;
    const float len0 = g_rope.len0, len = g_rope.len;
    g_rope.on = false;
    InterlockedExchange(&g_ropeOnPub, 0);
    InterlockedIncrement64(&g_wEnds);
    const uintptr_t ctl = RopeCtl(player);
    int before = -1, after = -1;
    if (ctl) { RdI(ctl + kRopeStateOff, &before); }
    const char* exit = "the game's rope had already ended";
    if (ctl && before != 0) {
        if (!g_leave) {
            exit = "*** the game's rope is left running (no leave-group call) ***";
        } else {
            __try {
                g_leave(player, kGroupRope);
                exit = "the game's rope left its group 24";
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                exit = "*** the leave-group call FAULTED ***";
            }
            RdI(ctl + kRopeStateOff, &after);
        }
    }
    g_free = free;
    g_freeT0 = now;
    if (!free) {
        const char* w = "";
        const uintptr_t wi = WalkIface(player, &w);
        if (g_vertSet || g_lift > 0.0f) { WalkVertical(wi, false, 0.0f); }
        g_vertSet = false;
        g_lift = 0.0f;
    }
    // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=no
    LOG("[GRAPPLEROPE] ROPE #%ld LET GO - %s after %llu ms | %s (its state %d -> %d) | velocity (%.2f, %.2f, %.2f) m/s%s | the rope was "
        "%.2f m at the catch, %.2f m at the end", g_seq, why, static_cast<unsigned long long>(ms), exit, before, after, v[0], v[1], v[2],
        free ? ": flying free on it until MoveController has the walk (MOMENTUM says when)" : " - no free flight", len0, len);
}

// trace 20261202_1420 F3 (Jay: "we also need a way to use the regular state (Perhaps holding RT and yanking your hand)" -> "Right (RT
// hand)"): give the rope back to the game's own pull - its end branch restored, its time limit = its full time from now, our walk
// override and vertical cleared - and do NOT leave the group: the game's Connected update then pulls / vaults as it always did.
// [LOADBEARING: grapple_rope_swing hand-back] the only exit that keeps the game's rope attached.
void HandBack(uintptr_t player, uintptr_t ctl, int state, ULONGLONG now, float closing, const char* why)
{
    KeepOn(false);
    float inState = -1.0f, before = -1.0f, after = -1.0f;
    bool wrote = false;
    if (ctl && state == kRopeStatePull) {
        RdF(ctl + kRopeTimeOff, &inState);
        RdF(ctl + kRopeLimitOff, &before);
        wrote = WrF(ctl + kRopeLimitOff, gr::HandBackLimit(inState, g_savedLim));
        RdF(ctl + kRopeLimitOff, &after);
    }
    const char* w = "";
    const uintptr_t wi = WalkIface(player, &w);
    if (g_vertSet || g_lift > 0.0f) { WalkVertical(wi, false, 0.0f); }
    g_vertSet = false;
    g_lift = 0.0f;
    const ULONGLONG ms = now - g_rope.t0;
    g_rope.on = false;
    g_free = false;
    InterlockedExchange(&g_handBackRt, 1);    // RT is held for the yank - it must not reach the game as an attack
    InterlockedExchange(&g_handedBack, 1);
    InterlockedExchange(&g_ropeOnPub, 0);
    InterlockedIncrement64(&g_wHandBacks);
    InterlockedIncrement64(&g_wEnds);
    // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=no
    LOG("[GRAPPLEROPE] ROPE #%ld HANDED BACK to the game's pull - %s (the right hand closing on the head at %.2f m/s), after %llu ms | "
        "the game's rope state %d | its pull limit %.2f -> %.2f s (%s; %.2f s into the pull, the game's own limit %.2f) | its end branch "
        "%s | our walk override and vertical cleared; RT withheld until released", g_seq, why, closing, static_cast<unsigned long long>(ms),
        state, before, after, wrote ? "written" : "*** NOT written ***", inState, g_savedLim, g_endKept ? "*** STILL SKIPPED ***" : "restored");
}

void Window(ULONGLONG now)
{
    const LONG64 start = g_winMs;
    if (start == 0) { InterlockedCompareExchange64(&g_winMs, static_cast<LONG64>(now), 0); return; }
    if (now - static_cast<ULONGLONG>(start) < 5000 ||
        InterlockedCompareExchange64(&g_winMs, static_cast<LONG64>(now), start) != start) {
        return;
    }
    const LONG64 c = InterlockedExchange64(&g_wCalls, 0), p = InterlockedExchange64(&g_wPulling, 0),
                 w = InterlockedExchange64(&g_wWalls, 0), s = InterlockedExchange64(&g_wStarts, 0),
                 e = InterlockedExchange64(&g_wEnds, 0), vf = InterlockedExchange64(&g_wVertFail, 0),
                 th = InterlockedExchange64(&g_wTimeHeld, 0), lr = InterlockedExchange64(&g_wLookRefused, 0),
                 rt = InterlockedExchange64(&g_wRtHeld, 0), wt = InterlockedExchange64(&g_wWaits, 0),
                 hb = InterlockedExchange64(&g_wHandBacks, 0), fl = InterlockedExchange64(&g_wFloor, 0);
    if (c + s + e + rt + wt + hb == 0) { return; }   // a quiet window writes nothing
    // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=no
    LOG("[GRAPPLEROPE] 5 s | caught %lld, let go %lld (handed back %lld) | walk calls on the rope %lld (RT pulling %lld, on a floor by the "
        "ray %lld), walls %lld, vertical refused %lld, pull timer held %lld | the rope's look refused %lld | RT withheld (pad polls) %lld "
        "| throw waits %lld", s, e, hb, c, p, fl, w, vf, th, lr, rt, wt);
}

}  // namespace

bool GrappleRopeWalk(uintptr_t player, const float in[3], float out[3], bool moveCtl)
{
    if (!GrappleRopeSwing && !g_rope.on && !g_free) { return false; }   // OFF: one test
    if (!Install()) { return false; }
    const uintptr_t lp = LocalPlayer();
    if (player != lp) { return false; }   // other players (co-op) / an unread local player: untouched
    const ULONGLONG now = GetTickCount64();
    Window(now);
    const uintptr_t ctl = RopeCtl(player);
    int state = -1;
    if (ctl) { RdI(ctl + kRopeStateOff, &state); }
    if (InterlockedCompareExchange(&g_saidFirst, 1, 0) == 0) {
        // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=yes
        LOG("[GRAPPLEROPE] FIRST player walk call with the switch on (logged unconditionally) - the walk call's player %p == the GameDI "
            "chain's local player %p | rope controller %p (state %d) | MoveController holds the walk: %d",
            reinterpret_cast<void*>(player), reinterpret_cast<void*>(lp), reinterpret_cast<void*>(ctl), state, moveCtl ? 1 : 0);
    }
    float feet[3];
    const bool haveFeet = Feet(player, feet);
    // the feet's velocity between walk calls (a call with no physics step between it and the last reads as no movement: skipped)
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    if (!g_qpf.QuadPart) { QueryPerformanceFrequency(&g_qpf); }
    const float dt = g_qpc.QuadPart ? static_cast<float>(static_cast<double>(q.QuadPart - g_qpc.QuadPart) / g_qpf.QuadPart) : 0.0f;
    g_qpc = q;
    bool freshMeas = false;
    if (haveFeet) {
        if (g_havePrev && dt >= 0.004f && dt <= 0.25f) {
            const float d[3] = { feet[0] - g_prevFeet[0], feet[1] - g_prevFeet[1], feet[2] - g_prevFeet[2] };
            if (std::fabs(d[0]) > 1e-5f || std::fabs(d[1]) > 1e-5f || std::fabs(d[2]) > 1e-5f) {
                for (int i = 0; i < 3; ++i) { g_measV[i] = d[i] / dt; }
                g_haveMeas = true;
                freshMeas = true;
            }
        } else if (dt > 0.25f) {
            g_haveMeas = false;
        }
        for (int i = 0; i < 3; ++i) { g_prevFeet[i] = feet[i]; }
        g_havePrev = true;
    }
    const int prev = g_prevState;
    g_prevState = state;
    if (g_handedBack && state != kRopeStatePull) { InterlockedExchange(&g_handedBack, 0); }   // F3: the game's pull has ended it
    const int peers = CoopNetPeers(nullptr, 0);
    const bool climb = ClimbActive();
    const bool allowed = gr::RopeAllowed(GrappleRopeSwing, true, peers, climb);
    if (!allowed && g_rope.on) {
        LetGo(player, !GrappleRopeSwing ? "grapple_rope_swing switched off" : peers ? "a co-op partner connected (single-player only)"
                                                                                    : "a climb took the player", now, !climb);
    }
    // the hook caught (the game's state enters the pull): a new rope; an enemy on the hook = the game's own pull
    uintptr_t onChar[2] = {};
    const bool entered = state == kRopeStatePull && prev != kRopeStatePull;
    const bool charHook = entered && RdQ(ctl + kRopeCharOff, &onChar[0]) && RdQ(ctl + kRopeCharOff + 8, &onChar[1]) && onChar[0] &&
                          onChar[1];
    if (entered && allowed && charHook) {
        if (g_rope.on) { LetGo(player, "a new throw caught an enemy", now, true); }
        g_free = false;
        // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=no
        LOG("[GRAPPLEROPE] the hook caught an ENEMY (the rope's character +0x%llX = %p) - NOT a rope: the game's own pull",
            static_cast<unsigned long long>(kRopeCharOff), reinterpret_cast<void*>(onChar[1]));
    }
    if (entered && haveFeet && gr::RopeIsOurs(allowed, charHook)) {
        float hook[3] = {};
        if (RdF3(ctl + kRopeHookOff, hook) && (hook[0] != 0.0f || hook[1] != 0.0f || hook[2] != 0.0f)) {
            if (g_rope.on) { LetGo(player, "a new throw caught", now, true); }
            g_free = false;
            const float zero[3] = {};
            gr::StartRope(g_rope, hook, feet, g_haveMeas ? g_measV : zero, now);
            ++g_seq;
            g_lift = 0.0f;
            g_traceLines = 0;
            g_traceMs = 0;
            g_timeSaid = false;
            g_firstCall = true;   // trace 20261205_1300: the next rope walk call is this catch's first
            g_savedLim = -1.0f;
            g_prevHandHead = -1.0f;
            InterlockedExchange(&g_handedBack, 0);
            InterlockedExchange(&g_ropeOnPub, 1);
            InterlockedIncrement64(&g_wStarts);
            // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=no
            LOG("[GRAPPLEROPE] ROPE #%ld CAUGHT - the hook at (%.2f, %.2f, %.2f), the rope %.2f m | the feet (%.2f, %.2f, %.2f), velocity "
                "%s(%.2f, %.2f, %.2f) m/s kept | the game's rope %d -> %d, %s | LT holds it (release = let go), RT pulls up to %.2f m/s",
                g_seq, hook[0], hook[1], hook[2], g_rope.len, feet[0], feet[1], feet[2], g_haveMeas ? "" : "NOT MEASURED - ",
                g_rope.v[0], g_rope.v[1], g_rope.v[2], prev, state,
                moveCtl ? "MoveController holds the walk" : "another controller holds the walk", gr::kPullMps);
        } else {
            // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=no
            LOG("[GRAPPLEROPE] the game's rope entered its pull with NO hook point at +0x%llX (unreadable or zero) - left to the game",
                static_cast<unsigned long long>(kRopeHookOff));
        }
    }
    // the vertical: steer the walk's vertical speed by what the feet did (the walk's own fall is not ours to set)
    const auto vertical = [&](uintptr_t wi, float wantVy, bool grounded) {
        if (!grounded && freshMeas) {
            g_lift += kLiftK * (wantVy - g_measV[1]);
            if (g_lift < 0.0f) { g_lift = 0.0f; }
            if (g_lift > kLiftMax) { g_lift = kLiftMax; }
        } else if (grounded) {
            g_lift = wantVy > 0.0f ? wantVy : 0.0f;   // a pull lifting the body off the ground
        }
        bool ok = true;
        if (g_lift > 0.0f) {
            ok = WalkVertical(wi, true, g_lift);
            g_vertSet = ok;
        } else if (g_vertSet) {
            ok = WalkVertical(wi, false, 0.0f);
            g_vertSet = false;
        }
        if (!ok) { InterlockedIncrement64(&g_wVertFail); }
        return ok;
    };
    if (!g_rope.on && g_free) {   // let go: free flight until MoveController has the walk, then the hand-off
        if (!haveFeet) { return false; }
        const char* fw = "";
        const uintptr_t fwi = WalkIface(player, &fw);
        const bool fground = WalkAirborne(fwi) == 0 || FloorNear(player, feet);   // F1
        if (moveCtl || fground || now - g_freeT0 > gr::kFreeMaxMs) {
            HandOff(player, fground, now, moveCtl ? "MoveController has the walk again" : fground ? "the walk is on the ground"
                                                  : "*** the free flight timed out with another controller still holding the walk ***");
            return false;
        }
        gr::FreeStep(g_rope, dt, fground);
        for (int i = 0; i < 3; ++i) { out[i] = g_rope.v[i]; }
        vertical(fwi, g_rope.v[1], fground);
        return true;
    }
    if (!g_rope.on || !haveFeet) { return false; }
    const char* why = "";
    const uintptr_t wi = WalkIface(player, &why);
    const int air = WalkAirborne(wi);
    // F1 (Jay: "Down-ray"): the walk's flag reads "in the air" under the rope controller even standing (GR1 rope #4) - the floor ray
    // decides too. [LOADBEARING: grapple_rope_swing floor] a rope caught standing must not sink into the floor.
    const bool floor = FloorNear(player, feet);
    if (floor) { InterlockedIncrement64(&g_wFloor); }
    const bool grounded = air == 0 || floor;
    // F5b stage 1 Task 5 (trace 20261211_1930): while the triggers are swapped (a gun wielded LEFT) the rope is held on the RIGHT trigger
    // (the L2 trigger) and pulled on the LEFT one (the yank stays the RIGHT hand's - trace 20261211_2000). One load.
    const bool swapped = TriggersSwapped();
    const Hand holdHand = swapped ? kRightHand : kLeftHand;
    const Hand pullHand = swapped ? kLeftHand : kRightHand;
    float lt = 0.0f, rt = 0.0f;
    GetControllerTrigger(holdHand, lt);
    GetControllerTrigger(pullHand, rt);
    // test 32 (Jay, test 31: "the grapple ... no longer pulls the player when firing the grapple after swapping to the bumper"): with
    // vr_utility_bumper the grapple is fired AND held on the LEFT BUMPER, and the left trigger never sends L2 (test 30) - the rope
    // counted only the trigger as "held", so every catch was let go at once (test 31: caught 3, let go 3, pulling 0). The bumper held
    // now holds the rope too. Swapped triggers (a gun wielded left) keep their own layout.
    bool bumpHeld = false;
    if (!swapped && UtilityBumperOn()) { GetControllerBumper(kLeftHand, bumpHeld); }
    const bool held = lt >= gr::kHoldOff || bumpHeld;
    const float pull = gr::PullMps(true, rt, gr::kPullMps);
    // F3: the RIGHT hand's closing speed on the head (tracking space; + = toward it). Measured on every rope walk call.
    // RUN F5B1 fix (trace 20261211_2000): the yank is the RIGHT hand (the hook hand) in both layouts - swapped, Jay yanked the right hand
    // (it entered the right hip zone 3 times over the two ropes; the left hand never passed 0.12 m/s toward the head). Its trigger is
    // still the pull trigger (`rt` above: the LEFT trigger while swapped).
    float closing = 0.0f;
    {
        XrPosef hand, head;
        LARGE_INTEGER yq;
        QueryPerformanceCounter(&yq);
        if (GetControllerGripPose(kRightHand, hand) && GetHeadPose(head)) {
            const float dx = hand.position.x - head.position.x, dy = hand.position.y - head.position.y,
                        dz = hand.position.z - head.position.z;
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            const float ydt = g_prevYankQpc.QuadPart
                ? static_cast<float>(static_cast<double>(yq.QuadPart - g_prevYankQpc.QuadPart) / g_qpf.QuadPart) : 0.0f;
            if (g_prevHandHead >= 0.0f && ydt >= 0.004f && ydt <= 0.1f) { closing = (g_prevHandHead - d) / ydt; }
            g_prevHandHead = d;
            g_prevYankQpc = yq;
        } else {
            g_prevHandHead = -1.0f;
        }
    }
    // Jay 2026-12-05 "A." (trace 20261205_1300): with infinite grapple range a long hook can catch after LT was released - on the
    // catch's first call that rope goes into the game's own pull instead of being let go.
    const bool firstCall = g_firstCall;
    g_firstCall = false;
    if (ctl && state == kRopeStatePull && gr::AutoPullOnCatch(::dlvr::CheatGrappleRangeActive(), firstCall, held)) {
        HandBack(player, ctl, state, now, closing, "caught after LT was released (infinite grapple range): the game's own pull");
        return false;
    }
    if (ctl && gr::YankBack(rt, closing)) {
        HandBack(player, ctl, state, now, closing, "RT held + the right hand closing on the head");
        return false;   // this call is the game's (its own pull vector)
    }
    float hp[3];
    gr::HandPoint(feet, hp);
    const float toHook[3] = { hp[0] - g_rope.anchor[0], hp[1] - g_rope.anchor[1], hp[2] - g_rope.anchor[2] };
    const bool gameHolds = !ctl || state == kRopeStatePull;   // an unreadable controller is not taken as an end
    const int end = gr::RopeEndCheck(g_rope, false, grounded, gr::Len3(toHook), now, true, held, gameHolds);
    if (end != gr::kReNone) {
        float v[3];
        gr::LetGoVelocity(end, g_rope.v, g_measV, g_haveMeas, v);
        for (int i = 0; i < 3; ++i) { g_rope.v[i] = v[i]; }
        LetGo(player, EndName(end), now, true);
        return false;
    }
    // hold mode: the game's rope keeps pulling (drawn) as long as ours holds - its end block skipped, its time limit pushed out
    KeepOn(gr::KeepGameRopeOn(true, g_rope.on, state));
    if (ctl && state == kRopeStatePull) {
        float lim = 0.0f, inState = 0.0f;
        RdF(ctl + kRopeLimitOff, &lim);
        RdF(ctl + kRopeTimeOff, &inState);
        if (g_savedLim < 0.0f && lim > 0.0f && lim < 1000.0f) { g_savedLim = lim; }   // F3: the game's own limit, for the hand-back
        const bool wrote = WrF(ctl + kRopeLimitOff, kRopeNoTimeout);
        if (wrote) { InterlockedIncrement64(&g_wTimeHeld); }
        if (!g_timeSaid) {
            g_timeSaid = true;
            // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=no
            LOG("[GRAPPLEROPE] ROPE #%ld: the game's pull time limit %s (it was %.2f s, %.2f s into the pull), its own end %s - the rope "
                "stays until LT is released or the hands are within %.1f m of the hook", g_seq,
                wrote ? "HELD OFF" : "*** could NOT be written ***", lim, inState,
                g_endKept ? "SKIPPED" : "*** NOT skipped (see the INSTALLED line) ***", gr::kArriveM);
        }
    }
    if (freshMeas) {   // a wall: the body moved far less sideways than the last call sent
        const float sentH[2] = { g_sent[0], g_sent[2] }, measH[2] = { g_measV[0], g_measV[2] };
        if (gr::WallCheck(g_rope, sentH, measH)) { InterlockedIncrement64(&g_wWalls); }
        // F4: ... and vertically (GR1 rope #3 wound to 40 m/s blocked; rope #9 handed 39.9 m/s on)
        if (gr::VertCheck(g_rope, g_sent[1], g_measV[1])) { InterlockedIncrement64(&g_wWalls); }
    }
    const gr::StepOut so = gr::RopeStep(g_rope, feet, dt, grounded, pull);
    for (int i = 0; i < 3; ++i) { out[i] = so.v[i]; g_sent[i] = so.v[i]; }
    const bool vok = vertical(wi, so.v[1], grounded);
    InterlockedIncrement64(&g_wCalls);
    if (so.pulled) { InterlockedIncrement64(&g_wPulling); }
    if (g_seq <= kTraced && g_traceLines < kTraceMax && g_traceTotal < kTraceSession && now - g_traceMs >= kTraceEveryMs) {
        g_traceMs = now;
        ++g_traceLines;
        ++g_traceTotal;
        // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=yes
        LOG("[GRAPPLEROPE] ROPE #%ld TRACE t+%llu | the game's rope state %d, %s, the walk %s | the game's vector (%.2f, %.2f, %.2f), ours "
            "(%.2f, %.2f, %.2f), the feet measured %s(%.2f, %.2f, %.2f) m/s | vertical lift %.2f m/s%s | hands to hook %.2f m, rope %.2f "
            "m%s, closing %.2f m/s | LT %.2f RT %.2f%s | floor ray %d, hand closing on the head %.2f m/s", g_seq,
            static_cast<unsigned long long>(now - g_rope.t0), state,
            moveCtl ? "MoveController" : "another controller", air == 1 ? "in the air" : (air == 0 ? "ON THE GROUND" : "air flag unread"),
            in[0], in[1], in[2], so.v[0], so.v[1], so.v[2], g_haveMeas ? "" : "(stale) ", g_measV[0], g_measV[1], g_measV[2], g_lift,
            vok ? "" : " (*** REFUSED ***)", so.dist, g_rope.len, so.taut ? " taut" : " slack", so.closing, lt, rt,
            so.pulled ? " PULLING" : "", floor ? 1 : 0, closing);
    }
    return true;
}

// The rope controller's stored target as the game's reticle tests it: a point and a direction at +136..+159 both non-zero, and its
// refused byte +193 clear = what a throw commits. 1 usable, 0 none (or refused), -1 unreadable. Pad thread: guarded reads.
static int RopeTargetNow()
{
    if (g_inst != 1) { return -1; }
    const uintptr_t ctl = RopeCtl(LocalPlayer());
    if (!ctl) { return -1; }
    float pt[3], dir[3];
    unsigned char refused = 0;
    if (!RdF3(ctl + kRopeHookOff, pt) || !RdF3(ctl + kRopeTargetDir, dir) || !RdB(ctl + kRopeRefused, &refused)) { return -1; }
    const bool stored = (pt[0] != 0.0f || pt[1] != 0.0f || pt[2] != 0.0f) && (dir[0] != 0.0f || dir[1] != 0.0f || dir[2] != 0.0f);
    return stored && !refused ? 1 : 0;
}

void GrappleRopePadByte(unsigned char* p)
{
    static gr::FireBuf s_fb;   // pad thread only
    const bool ropeOn = g_ropeOnPub != 0;
    if (!GrappleRopeSwing && !ropeOn && s_fb.st == 0 && g_handBackRt == 0) { return; }   // OFF: one test
    // F3: after a hand-back RT is still held from the yank - withheld until it is released (no attack from the gesture itself)
    bool rtAfterHandBack = false;
    if (g_handBackRt != 0) {
        if (p[0x09] < gr::kFirePressByte) { InterlockedExchange(&g_handBackRt, 0); }
        else { rtAfterHandBack = true; }
    }
    // [LOADBEARING: grapple_rope_swing RT] Jay: "we'll have the RT for the pull" - RT does not attack while a rope holds
    if (gr::WithholdRT(ropeOn) || rtAfterHandBack) {
        if (p[0x09] != 0) { InterlockedIncrement64(&g_wRtHeld); }
        p[0x09] = 0;
    }
    // the throw wait
    const bool pressed = p[0x08] >= gr::kFirePressByte;
    if (!pressed && s_fb.st == 0) { return; }   // idle and LT up: no reads
    const bool hookSel = ThrowableHookSelected();
    const int tgt = hookSel ? RopeTargetNow() : -1;
    const bool eligible = GrappleRopeSwing && hookSel && !ropeOn && tgt >= 0;
    const ULONGLONG now = GetTickCount64();
    const gr::FireOut o = gr::FireBufferStep(s_fb, eligible, pressed, tgt == 1, now, gr::kFireHoldMs);
    if (o.withhold) { p[0x08] = 0; }
    if (o.event == gr::kFeNone) { return; }
    if (o.event == gr::kFeWaiting) { InterlockedIncrement64(&g_wWaits); }
    static volatile LONG s_lines = 0;   // its own budget (pad thread, one line per event)
    if (InterlockedIncrement(&s_lines) > 200) { return; }
    switch (o.event) {
    case gr::kFeWaiting:
        // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=no
        LOG("[GRAPPLEROPE] THROW WAITING - LT pressed with NOTHING to hook (no usable stored target): kept from the game while held, "
            "for up to %u ms", gr::kFireHoldMs);
        break;
    case gr::kFeFired:
        // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=no
        LOG("[GRAPPLEROPE] THROW HANDED ON - a target appeared %llu ms into the wait: the game now gets the press",
            static_cast<unsigned long long>(o.waitedMs));
        break;
    case gr::kFeTimedOut:
        // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=no
        LOG("[GRAPPLEROPE] THROW WAIT TIMED OUT - no target in %llu ms: the press goes to the game anyway (its own miss)",
            static_cast<unsigned long long>(o.waitedMs));
        break;
    case gr::kFeReleased:
        // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=no
        LOG("[GRAPPLEROPE] THROW WAIT ENDED - LT released after %llu ms with no target: nothing thrown",
            static_cast<unsigned long long>(o.waitedMs));
        break;
    case gr::kFeDropped:
        // [PROBE: GRAPPLEROPE] gate=grapple_rope_swing  site=HEADSET  log-only=no
        LOG("[GRAPPLEROPE] THROW WAIT DROPPED after %llu ms - %s: the press goes to the game as it is",
            static_cast<unsigned long long>(o.waitedMs), !GrappleRopeSwing ? "grapple_rope_swing switched off" :
            !hookSel ? "the hook is no longer the selected item" : ropeOn ? "a rope holds" : "the rope controller became unreadable");
        break;
    default:
        break;
    }
}

}  // namespace dlvr
