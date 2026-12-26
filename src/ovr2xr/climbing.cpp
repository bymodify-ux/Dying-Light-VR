// Physical ledge prototype: ray queries/state on the game update; movement ONLY in the existing walk pre-step.
// Engine semantics independently checked in work/climbing-prototype/engine-motor-evidence.json (2026-11-15).
// No SetWorldPosition, collision-disable operation, raw physics-flag write, or teleport mantle.
#include "climbing.h"
#include "climbing_logic.h"
#include "ledge_search_logic.h"   // trace 20261129_1050: FindLedgeAboveHand (climbing item 1)
#include "climbup_logic.h"        // trace 20261129_1945: the climb-up carried by our motor (climbing item 2d)
#include "physcrouch.h"           // trace 20261129_1945: PhysCrouchForceUntil (a climb-up into crouch room)
#include "leapassist.h"         // test 51: LeapHandPoint, LeapTopMiddle, LeapOnTop
#include "pole_logic.h"           // trace 20261129_2140: pipes / poles / ladders on our motor (climbing item 3)
#include "zipline_logic.h"        // trace 20261201_2100: ziplines by hand (climbing item 4)
#include "climb_intent_logic.h"
#include "mantle_logic.h"
#include "aimhook.h"
#include "boneblend.h"
#include "camhook.h"
#include "controllers.h"
#include "coopnet.h"
#include "headpose.h"
#include "lidhand.h"
#include "heavyprop.h"   // test 29: HeavyPropHandOnProp - the wall grip yields to a movable prop
#include "bodygrab.h"   // BodyGrabHandActive - a hand holding a body is not free to climb (trace 20261127_1230)
#include "nativeledge.h"
#include "roomscale.h"
#include "rtticam.h"
#include "../common/buildrva.h"   // trace 20261221_1053: Steam AND Epic - the EGL rvas (every fixed rva below goes through Gd / Eng)
#include "../common/log.h"

#include <windows.h>
#include <bcrypt.h>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <intrin.h>   // _ReturnAddress - the ladder start refusal's call-site test (trace 20261129_2140)
#pragma comment(lib, "bcrypt.lib")

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {
// [DEP: climbing_enable] required-for=physical climbing (ClimbingEnable) - [CLIMB] / [CLIMBPOLE], climbing.cpp / nativeledge.cpp /
//      pole_logic.h (pipes / poles / ladders, trace 20261129_2140 - verticalclimb.cpp retired), zipline_logic.h + [CLIMBZIP] (ziplines
//      by hand; the game's own zipline mount OFF while on, trace 20261201_2100) and every ovr2xr.cpp / roomscale.cpp /
//      boneblend.cpp hook of the port (trace 20261127_1200). Off = every
//      hook returns at a bool test (the intent machine never claims a grip). VR Comfort tab. DEFAULT OFF (Tier C - Jay; contributed
//      by thefreemike31, 1.075 patch). Resolves only on a SHA-pinned engine + gamedll pair, Steam or Epic (trace 20261221_1053). tree=INERT at 0; the feature while 1. HEADSET.
bool ClimbingEnable = true;   // default ON 2026-12-16 (test 45: what Jay plays with is the build's default)
// [DEP: skill_unlock] required-for=Freerunning Proficiency / Mastery, Wall Run, Ultimate Freerunner and the grappling hook taken in the
//      skill menu at any rank for no point (trace 20261202_1145; the leoamaro01 fork's skillpatch widened). The LAYER never acts on it:
//      the bootstrap (skillpatch.cpp) reads this key from ovr2xr.txt as TEXT at the next launch - absent key / file = OFF, the same as
//      this default. Its log lines: SKILLPATCH in dlvr_bootstrap.log. Cheats tab. DEFAULT OFF (Jay 2026-12-06: "Ship off" - it sits on
//      the Cheats tab and cheats ship off; trace 20261206_2200). tree=INERT in the layer; the bootstrap's data redirect while 1. FLAT.
bool SkillUnlock = false;
// [DEP: climb_wall_grip] test vest-25 (Jay: review VR Climbing - "I want better configuration with the physical world for climbing";
//      sprint, dodge and jumping off enemies stay as they are). VR Climbing grabs ANY surface the palm's short ray touches; ours took
//      ledges, bars, poles and ladders only. With this on, a claimed grip that found none of those holds the WALL: a steep static
//      surface (the bar's own validation - front normal within 0.35 of level, the hand in front of it, within reach) a short ray ahead of
//      the hand finds, toward the head's facing and 60 deg either side. The hop band (no knee-high grips) still applies; the game's
//      BLOCK_CLIMBING flag is still refused. The motor, the launch and the mantle are the bar's. DEFAULT ON.
bool ClimbWallGrip = true;
namespace {
using namespace climbing;
constexpr ULONGLONG kFreshMs = 100, kCandidateMs = 75;
constexpr const char* kEngineSha = "24c8bc14d65efe282e4cdae678d0230d71167afa37f8611715e5084f9733b361";
constexpr const char* kGameSha = "76f20d27c45c0b807d2f099022ad0abc42ca90a8ade7f761641518af346d26a0";
// trace 20261221_1053 (Jay: "IT IS A REQUIREMENT THAT BOTH VERSIONS ARE THE SAME"): the Epic (EGL) pair, hashed from the tester's EGL files
// (ghidra-project/egl_engine/engine_x64_rwdi_EGL.dll, egl_dlls/gamedll_x64_rwdi_EGL.dll - the files every EGL row was translated against)
constexpr const char* kEngineShaEgl = "4b3fff9e83884a9bcfaaeffe28a5e06ea0fdc4a7f3e5008cafb54179d9f15d19";
constexpr const char* kGameShaEgl = "a37265e56a77924cf23211c1c3ab27cdcbc5db399ae4329bcdf3900962b60073";
using RayFn = unsigned char(__fastcall*)(void*,unsigned char,void*,const float*,float*,unsigned short,void*,unsigned,unsigned,int);
using SetVecFn = void(__fastcall*)(void*,const float*);
using SetGravityFn = void(__fastcall*)(void*,int);
RayFn g_ray = nullptr;
SetVecFn g_velocity = nullptr, g_force = nullptr;
SetGravityFn g_gravity = nullptr;
uintptr_t g_engine = 0;
uintptr_t g_walkVt = 0;   // trace 20261221_1053: g_engine + Eng(0x86DC38) (CODEPhysicsWalkFly full vtable), written in Resolve before g_ready
volatile LONG g_ready = 0, g_motorFault = 0, g_active = 0, g_cancel = 0, g_padBlocked = 1;
volatile LONG g_transferInput = 0;
volatile LONG g_mantleInput = 0;
volatile uintptr_t g_edgeVtable = 0, g_targetFull = 0;
SRWLOCK g_resolveLock = SRWLOCK_INIT;
struct ResolveOwner {
    ~ResolveOwner() { ReleaseSRWLockExclusive(&g_resolveLock); }
};

template<class T> bool Read(uintptr_t at, T& out)
{
    __try { out = *reinterpret_cast<const T*>(at); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SetVec(SetVecFn fn, uintptr_t body, Vec3 v)
{
    const float p[3] = {v.x,v.y,v.z};
    __try { fn(reinterpret_cast<void*>(body),p); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SetGravity(uintptr_t body, int on)
{
    __try { g_gravity(reinterpret_cast<void*>(body),on); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

struct HeadSample {
    XrPosef pose{};
    XrTime time = 0;
    XrSpace space = XR_NULL_HANDLE;
    ULONGLONG receipt = 0;
    uint64_t epoch = 0;
    bool allowed = false;
};
HeadSample Head(const ControllerTrackingFrame& frame)
{
    HeadSample h{};
    h.pose=frame.headPose; h.time=frame.displayTime; h.space=frame.appSpace;
    h.receipt=frame.receiptMs; h.epoch=frame.originEpoch;
    h.allowed=frame.headLocated && frame.allowed;
    return h;
}
HeadSample Head() { ControllerTrackingFrame frame{}; GetControllerTrackingFrame(frame); return Head(frame); }
bool Fresh(ULONGLONG now, ULONGLONG at, ULONGLONG limit = kFreshMs) { return at && now >= at && now-at <= limit; }

struct ReservationCache {
    bool ready[2]{}, available[2]{};
    ULONGLONG at[2]{}, availableAt=0;
    uint64_t epoch=0;
    uintptr_t player=0;
    bool nativeHang=false,jumpCompatible=false;
};
SRWLOCK g_resLock = SRWLOCK_INIT;
ReservationCache g_candidate{};
unsigned g_reserved = 0; // Under g_resLock. Only PadPoll clears a reservation on physical open.
bool g_padDown[2]{};
climbintent::Machine g_intent[2]; // Under g_resLock: pad observes; game acknowledges a successful acquisition.
// DyingLightVR port (trace 20261127_1200, review C-1): the claim of THIS grip cycle was made with a fresh ledge contact
// (ClimbPadPoll's early claim), as opposed to ClimbPadFinalize's no-contact catch-window claim of any free empty-hand press.
// Under g_resLock; cleared whenever the cycle is no longer owned. Read only by ClimbLegacyGripMask.
bool g_contactClaim[2]{};

struct Command {
    uintptr_t player = 0, full = 0, body = 0;
    unsigned mask = 0;
    Vec3 anchor[2]{};
    Vec3 draw[2]{};   // trace 20261130_1120: where each holding hand is DRAWN (anchor + g_drawOff; ClimbHandPin reads it)
    // trace 20261130_1300: a LADDER hold's hand in the GAME's ladder grip (ClimbLadderHand reads it): the hand bone origin and rotation
    // (3x3 row-major, basis in the COLUMNS), world; handMask = the holds carrying it.
    Vec3 handPos[2]{}; float handRot[2][9]{}; unsigned handMask = 0;
    MotionBudget budget{};
    ULONGLONG receipt = 0;
    LONG cancellation = 0;
    uint64_t mantleRequest=0,mantleAcknowledged=0,mantleEpoch=0;
    ULONGLONG mantlePulseAt=0,mantleCheckedAt=0,mantleDeliveredAt=0;
    // trace 20261127_1530: the held edge the game's ledge search is aimed at (nativeledge.cpp's +B70110 detour, via ClimbAimAnchor).
    Vec3 aim{}; bool aimValid=false; ULONGLONG aimAt=0;
    Vec3 aimEdge{}; // The held edge's horizontal direction (trace 20261127_1545); zero = unknown.
    // trace 20261129_2000 (item 2e): a climb-up lift - the physics step applies liftVel on every step (PhysicsStepVelocity), no budget.
    bool lift=false; Vec3 liftVel{};
};
SRWLOCK g_commandLock = SRWLOCK_INIT;
Command g_command{};
// Physics thread only. A saved pointer is NEVER written from pad/render/game-update callbacks.
GravityLease g_restore{};
// trace 20261221_1215 (RUN LF1, Jay: "Physical climbing just stopped working part way through that run"): a g_restore left on a walk object
// the game swapped out right after a motor step. Physics thread only. Restored by ClimbBeforeStep on that object's next pre-step - which
// PreStepDetour runs BEFORE the object's native step - so the motor may go on with the new object instead of faulting for the launch.
GravityLease g_stranded{};
State g_logic{}; // Game update only.
mantle::Gate g_mantleGate;
struct PullStart { float bodyY=0,trackingY=0; bool valid=false; } g_pullStart[2];
// trace 20261129_1945 (climbing item 2d): the climb-up carried by our motor - game update thread only (ClimbGameTick, g_tickLock).
// g_cuInput = the mantle input when it started (log only); g_cuNoRoomOrder = the hold already told "no room".
climbup::State g_cu;
mantle::Input g_cuInput{};
climbup::Native g_cuNative{};          // test 11: a tight place handed to the game's own climb
uint64_t g_cuNoRoomOrder = 0;
uint64_t g_cuTriedOrder[2] = {};     // the hold (per hand) whose pull already decided a climb-up
// trace 20261204_1710 (Jay: "Pull ups should only be possible with both hands"): each hand's pullDownM at the first tick BOTH hands held
// (NAN = not two-handed now); the pull-up counts its 0.45 m from there - hand over hand, the lower hand's own pull is often past 0.45 m
// already when the other hand lands. Game update thread only.
float g_cuBothBase[2] = { NAN, NAN };
uint64_t g_cuBothOrder[2] = {};
ULONGLONG g_cuCrouchTailUntil = 0;   // after a crouched climb-up: keep the crouch while the standing column over the feet is blocked
unsigned g_cuLines = 0;              // [CLIMBUP] lines this session (first 200)
LONG64 g_cuStarts = 0, g_cuDones = 0, g_cuStalls = 0, g_cuNoRoom = 0, g_cuReleased = 0, g_cuFallResets = 0;
struct PendingMantle {
    uintptr_t player=0,full=0,body=0;
    uint64_t epoch=0,request=0;
    LONG cancellation=0;
    ULONGLONG began=0,pulseAt=0;
    int hand=-1;
    Vec3 anchor{};
} g_mantle;
struct MantleOutcome {
    uintptr_t player=0,edge=0;
    uint64_t epoch=0,request=0;
    ULONGLONG acceptedAt=0;
    int phase=-1;
    Vec3 anchor{},startHead{};
    bool reachedClimb=false;
} g_mantleOutcome;
uint64_t g_nextMantle=0;
SRWLOCK g_tickLock = SRWLOCK_INIT;
struct TickOwner {
    ~TickOwner() { ReleaseSRWLockExclusive(&g_tickLock); }
};
LedgeCandidate g_heldGeometry[2]{};
// trace 20261130_1120: per hold, the drawn hand's offset from its anchor (a ladder hold: onto the ladder, pole_logic.h LadderDrawPoint;
// every other hold zero). Set at the acquire, cleared at the release, read by Publish. Game update thread only.
Vec3 g_drawOff[2]{};
// trace 20261130_1300: per hold (climbing hand 0 left / 1 right), the GAME's ladder grip in the world (pole_logic.h LadderHandFrame of
// ladder_hold.inc's row): its hand rotation and the hand bone origin's offset from the drawn point (the rung point under the palm). Set at a
// ladder grab, cleared at the acquire start and the release, read by Publish. Game update thread only.
struct LadderHandW { bool on = false; float rot[9] = {}; Vec3 off{}; };
// trace 20261201_2000: a ladder hold's top-exit inputs, set at the grab (game update thread only). step = LadderDrawPoint's rung down
// from the top; face = the drawn face point; into = away from the climber; the two LadderDI fields from OUR +D364F0's top-step rule.
struct LadderTopW { bool valid = false; int step = -1; Vec3 face{}, into{}; float boxTopY = 0; bool canLeaveUp = false; int blockedRung = -1;
    bool readOk = false; };
LadderTopW g_ladderTop[2]{};
constexpr uintptr_t kLadderCanLeaveUpOff = 881, kLadderBlockedRungOff = 892;   // ENGINE_ARCHITECTURE §4c (RTTI 841 / 852 + the +40 base)
LadderHandW g_ladderHand[2]{};
volatile LONG g_ladderPub = 0;   // the published handMask (Publish) - ClimbLadderHand's lock-free first test
#include "ladder_hold.inc"         // kLadderHold - GENERATED by tools/ladder_hand_poses.py (trace 20261130_1300)
#include "zipline_hold.inc"        // kZipHold - GENERATED by tools/zipline_hand_poses.py (trace 20261201_2140, Jay's pose on the cable)
ULONGLONG g_probeMs[2]{};
struct HandHistory {
    uintptr_t player=0;
    uint64_t epoch=0, sequence=0;
    LONG cancellation=0;
    ULONGLONG receipt=0;
    Vec3 world{}, head{}, tracking{};
} g_handHistory[2];
uintptr_t g_player = 0, g_full = 0, g_body = 0;
uint64_t g_generation = 0;
LONG g_seenCancel = 0;
LARGE_INTEGER g_lastTick{}, g_frequency{};
unsigned g_logEdges = 0;
struct PendingTransfer {
    uintptr_t player=0;
    uint64_t epoch=0,press=0;
    int hand=-1;
    ULONGLONG started=0;
    LONG cancellation=0;
    LedgeCandidate geometry{};
} g_transfer;
uint64_t g_seenTransferPress[2]{};
unsigned g_transferLogs=0;

// [PROBE: CLIMB] gate=climbing_enable  site=HEADSET  log-only=yes
void EndTransfer(const char* reason)
{
    if (g_transfer.hand>=0 && g_transferLogs++<100)
        LOG("[CLIMB] native transfer %s hand=%d press=%llu",reason,g_transfer.hand,g_transfer.press);
    g_transfer={};
    InterlockedExchange(&g_transferInput,0);
}
struct Diagnostics {
    volatile LONG64 probes=0,frontHits=0,topHits=0,ledges=0,recheckMiss=0,handOccupied=0;
    volatile LONG64 nativeContacts=0,sweptContacts=0;
    volatile LONG64 motorSteps=0,motorMoving=0,requestedUm=0,observedUm=0,observedUpUm=0,restores=0;
} g_diag;
struct MotorObservation { uintptr_t full=0,body=0; Vec3 position{}; bool pending=false; float requestedUp=0; Vec3 requestedXZ{}; } g_observation;
uintptr_t g_moveVtable=0;   // PlayerDI+2976's MoveController vtable, checked by RTTI once (trace 20261127_1925)
// trace 20261127_1630: the same window for the SIDEWAYS motion (a lip below the roof stops the swing); physics thread only.
float g_sideWinReq=0,g_sideWinGot=0;
volatile LONG g_sideBlocked=0;
// trace 20261127_1600b: physics-thread window of commanded vs realised rise (decays x 0.85 per step); g_upBlocked = the rise is being
// refused (a roof overhead).
float g_upWinReq=0,g_upWinGot=0;
volatile LONG g_upBlocked=0;

// (trace 20261127_1230, Jay: "Add detection for the missed attempts"; its CLIMBMISS line trimmed for 1.1, trace 20261206_2215.)
// Per hand, what the probes found during ONE claimed grip press (an intent token). Game thread only, under g_tickLock (ClimbGameTick); g_psHand names the hand being probed (-1 = none).
struct ProbeStats {
    unsigned probes=0,nativeValid=0,front=0,top=0,shapeRefused=0,barFront=0;
    float nativeDist=-1.0f;   // nearest point of the game's ledge record to the hand, m; -1 = no valid record seen
    // trace 20261129_1050 C4 / C5: which step refused the game's own edge (ProbeNativeEdge), and the above-the-hand search's results
    // (ProbeContact, FindLedgeAboveHand). Read only by FinishMissTrack.
    unsigned nativeFar=0,nativeSupportMiss=0,nativeSupportNotStatic=0,nativeShape=0;
    uint64_t lastNotStaticId=0; unsigned short lastNotStaticFlags=0;
    unsigned aboveOk=0,aboveNoFace=0,aboveNoSight=0,aboveNoTop=0,aboveNoRoom=0,aboveNoRefine=0,aboveShape=0;
    // trace 20261204_1620: ProbeContact's two acquisition rules - the hop band and the game's climbable category (ProbeContact)
    unsigned hopRefused=0,catRefused=0,catPassed=0,catNoInstance=0;
};
ProbeStats g_ps[2];
int g_psHand=-1;
ProbeStats* PS() { return g_psHand>=0 && g_psHand<2 ? &g_ps[g_psHand] : nullptr; }
struct MissTrack {
    uint64_t token=0;
    ULONGLONG at=0;
    bool acquired=false,falling=false,cancelled=false;
    int gate=-1;
    float handBelowHead=0;
};
MissTrack g_mt[2];
// Close hand i's record (a new claimed press starts a fresh one). Its CLIMBMISS line was trimmed for 1.1 (trace 20261206_2215); the
// record itself stays: ZipFind's claimed-press test reads g_mt[i].token, CatLine's gate reads PS().
void FinishMissTrack(int i,ULONGLONG now)
{
    (void)now;
    if (!g_mt[i].token) return;
    g_mt[i]={}; g_ps[i]={};
}

// Game-side reads (trace 20261127_1600; the CLIMBMANTLE probe that first used them was trimmed for 1.1, trace 20261206_2215):
// MpVec3 = a player vfunc that writes a vec3 (ProbeContact's GetSimPos, slot 78); MpVar = the player-variable getter (the launch's var 202).
using MpVec3Fn=void*(__fastcall*)(void*,float*);
using MpBoolFn=unsigned char(__fastcall*)(void*);
using MpVarFn=float(__fastcall*)(void*,int);
bool MpVec3(uintptr_t self,int slot,Vec3& out)
{
    float v[3]={NAN,NAN,NAN};
    __try {
        const uintptr_t vt=*reinterpret_cast<const uintptr_t*>(self);
        reinterpret_cast<MpVec3Fn>(*reinterpret_cast<const uintptr_t*>(vt+8*slot))(reinterpret_cast<void*>(self),v);
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    out={v[0],v[1],v[2]};
    return Finite(out);
}
// The player-variable float getter gamedll +C58E40 on the table at owner+208 - the same owner choice looting.cpp:633 makes in play
// (owner = player+3672; the +1C122C8 alternative for the local player when its vfunc +2504 answers 0). NaN = not resolved.
float MpVar(uintptr_t player,int index)
{
    const uintptr_t gd=reinterpret_cast<uintptr_t>(GetModuleHandleA("gamedll_x64_rwdi.dll"));
    if (!gd) return NAN;
    unsigned char local=0; uintptr_t owner=0,alt=0,table=0;
    Read(player+80,local); Read(player+8*459,owner);
    if (local) {
        int answer=-1;
        __try {
            const uintptr_t vt=*reinterpret_cast<const uintptr_t*>(player);
            answer=reinterpret_cast<MpBoolFn>(*reinterpret_cast<const uintptr_t*>(vt+2504))(reinterpret_cast<void*>(player))?1:0;
        } __except(EXCEPTION_EXECUTE_HANDLER) { answer=-1; }
        if (answer==0 && Read(gd+::dlvr::buildrva::Gd(0x1C122C8),alt) && alt) owner=alt;
    }
    if (!owner || !Read(owner+208,table) || !table) return NAN;
    float v=NAN;
    const uintptr_t getter=gd+::dlvr::buildrva::Gd(0xC58E40);
    __try { v=reinterpret_cast<MpVarFn>(getter)(reinterpret_cast<void*>(table),index); }
    __except(EXCEPTION_EXECUTE_HANDLER) { v=NAN; }
    return v;
}

// Once, on opt-in activation. Read the backing file, rather than hashing an image containing legitimate mod detours.
bool ExactModule(HMODULE module,const char* expected)
{
    wchar_t path[MAX_PATH]{};
    if (!GetModuleFileNameW(module,path,MAX_PATH)) return false;
    HANDLE file = CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    unsigned char object[1024]{}, digest[32]{}, data[65536]{};
    DWORD objectBytes = 0, written = 0, got = 0;
    bool ok = BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0) >= 0;
    if (ok) ok = BCryptGetProperty(algorithm,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&objectBytes),sizeof(objectBytes),&written,0)>=0 && objectBytes<=sizeof(object);
    if (ok) ok = BCryptCreateHash(algorithm,&hash,object,objectBytes,nullptr,0,0)>=0;
    while (ok) {
        if (!ReadFile(file,data,sizeof(data),&got,nullptr)) { ok=false; break; }
        if (!got) break;
        ok = BCryptHashData(hash,data,got,0)>=0;
    }
    if (ok) ok = BCryptFinishHash(hash,digest,sizeof(digest),0)>=0;
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm,0);
    CloseHandle(file);
    char hex[65]{};
    constexpr char digits[] = "0123456789abcdef";
    for (int i=0;i<32;++i) { hex[2*i]=digits[digest[i]>>4]; hex[2*i+1]=digits[digest[i]&15]; }
    return ok && std::strcmp(hex,expected)==0;
}
bool Resolve()
{
    if (g_ready) return g_ready>0 && !g_motorFault;
    if (!TryAcquireSRWLockExclusive(&g_resolveLock)) return false;
    const ResolveOwner resolveOwner{};
    if (g_ready) return g_ready>0 && !g_motorFault;
    const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!en || !gd) return false;
    g_engine=reinterpret_cast<uintptr_t>(en);
    g_ray=reinterpret_cast<RayFn>(GetProcAddress(en,"?Raytrace@IGSObject@@QEAAEEPEAUSCollision@@AEBVvec3@@AEAV3@GPEAVIControlObject@@IIH@Z"));
    g_velocity=reinterpret_cast<SetVecFn>(GetProcAddress(en,"?SetLinearVel@IPhBody@@QEAAXAEBVvec3@@@Z"));
    g_force=reinterpret_cast<SetVecFn>(GetProcAddress(en,"?SetForce@IPhBody@@QEAAXAEBVvec3@@@Z"));
    g_gravity=reinterpret_cast<SetGravityFn>(GetProcAddress(en,"?SetGravityMode@IPhBody@@QEAAXH@Z"));
    // trace 20261221_1053: the pair must be ONE known build (both Steam or both Epic), each file must hash to that build's pinned SHA, and
    // the four exports must sit at that build's rvas (Eng: Steam unchanged, the EGL rows on Epic). Anything else refuses, as before.
    namespace br = ::dlvr::buildrva;
    const br::Build eb = br::ModuleBuild(br::kEngine), gb = br::ModuleBuild(br::kGamedll);
    const bool known = (eb==br::kSteam || eb==br::kEgl) && gb==eb;
    const bool egl = known && eb==br::kEgl;
    const bool ok = known &&
        reinterpret_cast<uintptr_t>(g_ray)==g_engine+br::Eng(0x255BA0) && reinterpret_cast<uintptr_t>(g_velocity)==g_engine+br::Eng(0x306A90) &&
        reinterpret_cast<uintptr_t>(g_force)==g_engine+br::Eng(0x306C50) && reinterpret_cast<uintptr_t>(g_gravity)==g_engine+br::Eng(0x307170) &&
        ExactModule(en,egl?kEngineShaEgl:kEngineSha) && ExactModule(gd,egl?kGameShaEgl:kGameSha);
    g_walkVt=g_engine+br::Eng(0x86DC38);   // before g_ready: OwnedBody reads it once the motor is allowed
    InterlockedExchange(&g_ready,ok?1:-1);
    LOG("[CLIMB] %s: exact engine/gamedll SHA and export guards (engine %s, gamedll %s - Steam and Epic are the two accepted pairs); native "
        "collision stays enabled; prototype is SINGLE-PLAYER ONLY (peer detection is not exhaustive)",ok?"READY":"REFUSED",
        br::BuildName(eb),br::BuildName(gb));
    return ok;
}

// trace 20261127_1925: the game's MoveController::ForceLogicJump(float, vec3, float, EJumpType) = our gamedll +D4D330 (ENGINE_ARCH §15),
// called with its look jump's shape (+DD5C00: a4 -1, state 24). Only on the SHA-pinned build (Resolve). false = it faulted.
bool CallForceLogicJump(uintptr_t move, float height, const float* vec)
{
    using ForceJumpFn=void(__fastcall*)(void*,float,const float*,float,int);
    const HMODULE gd=GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!gd || !Resolve()) return false;
    const auto fn=reinterpret_cast<ForceJumpFn>(reinterpret_cast<uintptr_t>(gd)+::dlvr::buildrva::Gd(0xD4D330));
    __try { fn(reinterpret_cast<void*>(move),height,vec,-1.0f,24); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    return true;
}
// trace 20261127_2000: the flight of a climbing launch runs with ZERO air control, set and restored through the game's own
// PlayerDI::SetAirControlFactor +BE08F0(player, factor, duration, owner) / ResetAirControlFactor +BE09A0(player, owner) (ENGINE_ARCH
// §15). The owner is our own token, so the game's reset only undoes ours and ours never undoes a game change. false = it faulted.
char g_airOwner=0;
struct AirFlight { bool active=false; uintptr_t player=0,full=0,move=0; ULONGLONG at=0; float before=NAN; bool sawJump=false; } g_air;
// trace 20261127_2215 W6: a launch FLIGHT (every kind) - from a CALLED ForceLogicJump until a grab, the move state leaving 24 after it was
// seen, or 2 s. While it runs, a live grip token stays live (climbintent::Machine::UpdateFlight).
struct LaunchFlight { bool active=false; uintptr_t move=0; ULONGLONG at=0; bool sawJump=false; } g_flight;
bool CallAirControl(uintptr_t player, float factor, float duration)
{
    using SetFn=char(__fastcall*)(void*,float,float,void*);
    const HMODULE gd=GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!gd || !Resolve()) return false;
    const uintptr_t fn=reinterpret_cast<uintptr_t>(gd)+::dlvr::buildrva::Gd(0xBE08F0);
    __try { reinterpret_cast<SetFn>(fn)(reinterpret_cast<void*>(player),factor,duration,&g_airOwner); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    return true;
}
bool CallAirReset(uintptr_t player)
{
    using ResetFn=void(__fastcall*)(void*,void*);
    const HMODULE gd=GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!gd || !Resolve()) return false;
    const uintptr_t fn=reinterpret_cast<uintptr_t>(gd)+::dlvr::buildrva::Gd(0xBE09A0);
    __try { reinterpret_cast<ResetFn>(fn)(reinterpret_cast<void*>(player),&g_airOwner); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    return true;
}
// The flight's end: the game's ResetAirControlFactor with our owner token. reason = the caller's name (its CLIMBLAUNCH line was
// trimmed for 1.1, trace 20261206_2215).
void AirRestore(const char* reason)
{
    (void)reason;
    if (!g_air.active) return;
    g_air.active=false;
    CallAirReset(g_air.player);
}
struct Native { uintptr_t player=0,full=0,body=0; int group=-99; unsigned char flags=0; };
bool ForceWritable(uintptr_t body)
{
    // Exact SetForce(+306C50) preconditions from the verified engine. A zero current force alone
    // cannot establish support: a refused setter could otherwise pass a zero-value readback.
    uintptr_t owner=0,world=0,attached=0,type=0;
    int liveA=0,liveB=0,kind=0;
    unsigned char enabled=0;
    return Read(body+0x18,owner) && owner && Read(owner+0x50,world) && world &&
        Read(world+0x379,enabled) && enabled && Read(owner+0x200,liveA) && Read(owner+0x260,liveB) && (liveA || liveB) &&
        Read(owner+0x38,attached) && attached && Read(owner+0x48,type) && type && Read(type,kind) && kind==3;
}
bool NativeState(Native& n, bool verifyClass)
{
    if (!RoomscaleResolvePlayerWalk(n.player,n.full,n.body,n.group) || !RoomscaleOnFoot(n.group)) return false;
    unsigned char mbp=1,locked=1,off=1,edgeOn=1;
    uintptr_t eg=0,vt=0;
    if (!Read(n.full+0x7E8,mbp) || !Read(n.full+0x850,locked) || !Read(n.full+0x2B1,off) || mbp || locked || off ||
        !Read(n.body+0x38,n.flags) || (n.flags&4) || !Read(n.player+3168,eg) || !eg || !Read(eg,vt)) return false;
    if (verifyClass && vt!=g_edgeVtable) {
        char name[96]{};
        if (!RttiClassNameOf(eg,name,sizeof(name)) || std::strcmp(name,"EdgeGrabController")!=0) return false;
        g_edgeVtable=vt;
    }
    return vt==g_edgeVtable && Read(eg+16,edgeOn) && !edgeOn && !RigClimbStateBlocked() &&
        CoopNetPeers(nullptr,0)==0 && ForceWritable(n.body);
}

// trace 20261204_1640 (RUN CC1, the tower: the game's edge refused on "support-not-static" flags 0x1000; Jay: "Yes, trace it and build
// it"): `refuse` = the surface flags a hit must NOT carry. Default 0x1100 (BLOCK_CLIMBING | BLOCK_ATTACH - the grapple's rule, INV-273) =
// every caller as before; the hold acquisition / keep sites pass kClimbRefuseFlags = 0x100 BLOCK_CLIMBING only, the game's own ledge rule
// (gamedll +B6D6A0 :305; names +B76830; ENGINE_ARCHITECTURE traversal §17). The space checks (stand room, open side, room on top) keep 0x1100.
// [LOADBEARING: climb_refuse_flags] with 0x1100 at the acquisition sites, BLOCK_ATTACH surfaces the game climbs (the towers) can never be held.
constexpr unsigned short kClimbRefuseFlags = 0x100;
bool Cast(uintptr_t player, Vec3 from, Vec3 to, RayHit& hit, unsigned short refuse = 0x1100)
{
    hit={};
    if (!Finite(from) || !Finite(to) || Length(Sub(to,from))>0.251f) return false;
    const float start[3]={from.x,from.y,from.z};
    float end[3]={to.x,to.y,to.z};
    alignas(16) unsigned char collision[128]{};
    unsigned char result=0;
    __try { result=g_ray(reinterpret_cast<void*>(player+40),0x37,collision,start,end,0,reinterpret_cast<void*>(player+24),0x20,0x100,0); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    if (!result) return false;
    uint64_t id=0;
    unsigned short flags=0;
    std::memcpy(&id,collision+0x28,sizeof(id));
    std::memcpy(&flags,collision+0x3A,sizeof(flags));
    std::memcpy(&hit.normal,collision,sizeof(hit.normal));
    hit.point={end[0],end[1],end[2]};
    hit.rayFrom=from; hit.rayTo=to;
    hit.objectId=id;
    hit.flags=flags;   // trace 20261129_1050 C3: for the CLIMBMISS support-not-static count
    hit.hit=Finite(hit.point) && Finite(hit.normal);
    hit.staticSurface=id!=0 && (flags&refuse)==0;
    return hit.hit && hit.staticSurface;
}

// ===== trace 20261129_2140 (climbing item 3): pipes / poles / ladders grabbed anywhere on OUR motor =====
// OUR gamedll 76f20d27 (ENGINE_ARCHITECTURE §4 / §4a, read 2026-11-29 (256)): LadderDI's vtable +1693C08 (verticalclimb.cpp read the
// same), its slot 171 = +ABB310 (the self-check below), kind at +0x36C (0 ladder, 1 pipe, 2 / 3 ropes - not taken, as before), its
// IControlObject at +0x18 (GetExtentsInWorld). The game starts a ladder only through +D3C9E0 + the group setter +B9F220 with group 7,
// at exactly four calls (+ABB412 the ladder's own auto-mount, +BDCF0F the use key, +BDD277 / +BDD734 walking into it).
constexpr uintptr_t kLadderDiVt=0x1693C08, kLadderAutoSlot=0x1694160, kLadderAutoFn=0xABB310;
constexpr uintptr_t kSetGroupRva=0xB9F220;
constexpr unsigned char kSetGroupBytes[14]={0x40,0x53,0x41,0x55,0x41,0x56,0x48,0x83,0xEC,0x30,0x80,0x79,0x50,0x00};
constexpr uintptr_t kLadderSiteRva[4]={0xABB412,0xBDCF0F,0xBDD277,0xBDD734};
const char* const kLadderSiteName[4]={"the ladder's own auto-mount (+ABB310)","the use key (+BDCAE0)","walking into it (+BDD040 #1)",
    "walking into it (+BDD040 #2)"};
using SetGroupFn=void(__fastcall*)(uintptr_t,int,bool,void*);
using ExtentsFn=const float*(__fastcall*)(void*);
SetGroupFn g_trueGroup=nullptr;
ExtentsFn g_extents=nullptr;
uintptr_t g_game=0;
uintptr_t g_ladderVt=0;   // trace 20261221_1053: g_game + Gd(kLadderDiVt), written in PoleInstall BEFORE g_game (every reader tests g_game first)
uintptr_t g_ladderRet[4]{};
volatile LONG g_poleState=0;    // 0 not tried, 1 the grab is live, -1 refused (named once)
volatile LONG g_refuseLive=0;   // 1 = the group setter detour is committed (the game's ladder start can be refused)
volatile LONG64 g_ladderRefused[4]{};
volatile LONG64 g_ladderSaidMs=0;
volatile LONG g_promptSaid=0;
volatile LONG64 g_poleJumpAt=0; // ClimbPoleJumpPress (pad) -> ClimbGameTick
pole::Slide g_poleSlide;        // game update thread only
unsigned g_poleLines=0;         // [CLIMBPOLE] grab / slide / jump lines (first 200)

bool PoleGrabLive() { return ClimbingEnable && g_ready==1 && !g_motorFault && g_poleState==1; }
// The ray the game's own ledge grab casts (+D0E046: mask 0x37, 8, 0 - the leoamaro01 fork's Caster, run in its play), ANY hit; owner =
// SCollision +0x18 - 24 (0 = static world geometry). Up to 0.61 m: our Cast's 0.251 m cap has no engine reason on record.
bool CastOwner(uintptr_t player,Vec3 from,Vec3 to,Vec3& point,uintptr_t& owner)
{
    point={}; owner=0;
    if (!g_ray || !Finite(from) || !Finite(to) || Length(Sub(to,from))>0.61f) return false;
    const float start[3]={from.x,from.y,from.z};
    float end[3]={to.x,to.y,to.z};
    alignas(16) unsigned char collision[128]{};
    *reinterpret_cast<int*>(collision+32)=-1;   // as the fork's / swing.cpp's replica cast initialises it
    unsigned char result=0;
    __try { result=g_ray(reinterpret_cast<void*>(player+40),0x37,collision,start,end,0,reinterpret_cast<void*>(player+24),8u,0u,0); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    if (!result) return false;
    uintptr_t coll=0;
    std::memcpy(&coll,collision+0x18,sizeof(coll));
    point={end[0],end[1],end[2]};
    owner=coll>24?coll-24:0;
    return Finite(point);
}
// A climbable we take: a LadderDI (by vtable) of kind 0 (ladder) or 1 (pipe). COST: two SEH reads.
bool IsClimbable(uintptr_t owner,int& kind)
{
    kind=-1;
    uintptr_t vt=0;
    if (!owner || !g_game || !Read(owner,vt) || vt!=g_ladderVt || !Read(owner+0x36C,kind)) return false;
    return kind==0 || kind==1;
}
// Its world extents' y range (verticalclimb.cpp ReadGeometry's call). False = unreadable / implausible.
bool PoleExtents(uintptr_t owner,float& lo,float& hi)
{
    lo=hi=NAN;
    if (!g_extents || !owner) return false;
    __try {
        const float* b=g_extents(reinterpret_cast<void*>(owner+0x18));
        if (!b) return false;
        lo=b[1]; hi=b[4];
    } __except(EXCEPTION_EXECUTE_HANDLER) { lo=hi=NAN; return false; }
    if (!std::isfinite(lo) || !std::isfinite(hi) || hi<lo || hi-lo>120.0f) { lo=hi=NAN; return false; }
    return true;
}
// OUR Cast (the static-surface test every other probe uses) along the same line, in <= 0.24 m pieces: the first piece that hit anything,
// and what Cast made of it. For the [CLIMBPOLE] lines only - shows which ray settings see the climbable.
bool OurRayOnLine(uintptr_t player,Vec3 a,Vec3 b,RayHit& out,int& piece)
{
    out={}; piece=-1;
    const Vec3 d=Sub(b,a); const float len=Length(d);
    if (!Finite(d) || !std::isfinite(len) || len<0.001f) return false;
    const int steps=static_cast<int>(std::ceil(len/0.24f));
    for (int i=0;i<steps;++i) {
        RayHit hit{};
        Cast(player,Add(a,Mul(d,static_cast<float>(i)/steps)),Add(a,Mul(d,static_cast<float>(i+1)/steps)),hit);
        if (hit.hit) { out=hit; piece=i; return true; }
    }
    return false;
}
const char* PoleKindName(int k) { return k==0?"LADDER":k==1?"PIPE / POLE":"?"; }
// [PROBE: CLIMBPOLE] gate=climbing_enable  site=HEADSET  log-only=no
// The climbable's surface around the hand (pole_logic.h SurfaceFind) -> a pole candidate. Last in ProbeContact: a real ledge / the
// game's edge / a bar / a lip above the hand is taken first, so the top of a ladder climbs off onto it. COST: 10 CastOwner + up to 10 x
// two SEH reads, only when every other probe missed; the first sight of each climbable adds one extents call + up to 3 Cast.
bool ProbePole(uintptr_t player,HandInput& h)
{
    if (!PoleGrabLive() || !Finite(h.worldPos)) return false;
    uintptr_t owners[pole::kSurfDirs]{};
    int kinds[pole::kSurfDirs]{};
    Vec3 from[pole::kSurfDirs]{},to[pole::kSurfDirs]{};
    int ray=0;
    auto cast=[&](Vec3 a,Vec3 b,Vec3& hit,bool& target) {
        uintptr_t o=0; int k=-1;
        const bool r=CastOwner(player,a,b,hit,o);
        target=r && IsClimbable(o,k);
        if (ray<pole::kSurfDirs) { owners[ray]=target?o:0; kinds[ray]=k; from[ray]=a; to[ray]=b; }
        ++ray;
        return r;
    };
    Vec3 hit{}; float dist=-1; int rays=0;
    const int best=pole::SurfaceFind(h.worldPos,cast,hit,dist,rays);
    if (best<0 || best>=pole::kSurfDirs || !owners[best]) return false;
    LedgeCandidate c{};
    c.pole=true; c.poseSequence=h.poseSequence;
    c.front.hit=true; c.front.point=hit; c.front.rayFrom=from[best]; c.front.rayTo=to[best];
    c.poleOwner=owners[best]; c.poleKind=kinds[best];
    if (!PoleExtents(owners[best],c.poleYLo,c.poleYHi)) { c.poleYLo=c.poleYHi=NAN; }
    Vec3 anchor{};
    if (!ValidateLedge(c,h,Config{},anchor)) return false;
    h.ledge=c;
    return true;
}
// A pole hold stays valid while its owner is still a climbable LadderDI of the same kind (the anchor slides, so no ray replay).
bool PoleStillThere(const LedgeCandidate& c)
{
    int k=-1;
    return c.poleOwner && IsClimbable(static_cast<uintptr_t>(c.poleOwner),k) && k==c.poleKind;
}

// ===== trace 20261129_2230 (climbing item 3b; RUN CL32: the rays found no rung ladder - 0 kind-0 climbables SEEN, our static rays saw
// nothing at it, the game's walk-in fired 99+ times): a ladder is grabbed from the game's OWN ladder target, by its world box - no collider
// needed (the leoamaro01 fork's round 1, §8.16, which its tester climbed). =====
using VecFn=float*(__fastcall*)(const void*,float*);
VecFn g_ctlPos=nullptr, g_ctlFwd=nullptr;   // IControlObject::GetWorldPosition / GetForwardVector (both write 3 floats; log only)
uintptr_t g_ladder=0;                       // game update thread only: the last ladder target seen, and when
ULONGLONG g_ladderAt=0;
uint64_t g_ladderLogged[8]{};               // the claimed presses already given a LADDER line
unsigned g_ladderLoggedN=0, g_ladderLines=0;
// The game's use target (PlayerDI +0x1498 set -> +0x14A0; verticalclimb.cpp ReadLadderPick read the same) as a LadderDI. kind = its
// +0x36C, -1 = not a LadderDI / none.
uintptr_t GamePickLadder(uintptr_t player,int& kind)
{
    kind=-1;
    uintptr_t handle=0,target=0,vt=0;
    if (!player || !g_game || !Read(player+0x1498,handle) || !handle || !Read(player+0x14A0,target) || !target ||
        !Read(target,vt) || vt!=g_ladderVt || !Read(target+0x36C,kind)) { kind=-1; return 0; }
    return target;
}
bool PoleBox(uintptr_t owner,Vec3& lo,Vec3& hi)
{
    lo=hi={NAN,NAN,NAN};
    if (!g_extents || !owner) return false;
    __try {
        const float* b=g_extents(reinterpret_cast<void*>(owner+0x18));
        if (!b) return false;
        lo={b[0],b[1],b[2]}; hi={b[3],b[4],b[5]};
    } __except(EXCEPTION_EXECUTE_HANDLER) { lo=hi={NAN,NAN,NAN}; return false; }
    return Finite(lo) && Finite(hi) && hi.x>=lo.x && hi.y>=lo.y && hi.z>=lo.z && hi.y-lo.y<=120.0f;
}
// ===== trace 20261205_1815 (Jay: "1, the view turns with you" -> "Yes, build it"): turning around a pipe / pole with the left stick.
// The body (our motor's lift velocity round the pole's centre line), the view (boneblend camyaw::climbturn, snap's four yaw fields) and
// the held anchors turn together, by the body's MEASURED angle - a wall that stops the body stops the turn. Game tick thread only.
struct PoleOrbit {
    bool on=false;          // this tick commands a turn
    bool measuring=false;   // prevRadial is valid: the body's angle is measured each tick (while on, and kOrbitTrailMs after)
    bool refused=false;     // a refusal / stop was named for this stick push - nothing until the stick is back inside the dead zone
    uintptr_t owner=0;
    Vec3 c{};               // the pole's centre line (its world box centre, y unused)
    float r0=0;             // the body's distance from it when the turn started (held)
    int sense=0;            // pole::TurnSense at the start (-1 = the hands' mapping; anything else refuses)
    Vec3 prevRadial{};
    ULONGLONG startAt=0, stopAt=0;
    float cmdDeg=0, measDeg=0;      // view degrees (+ = right): commanded, measured from the body
    long appliedMdeg=0, droppedMdeg=0;
    unsigned ticks=0;
};
PoleOrbit g_orbit;
unsigned g_orbitLines=0;
// trace 20261205_1850: the measured turn reaches the view through pole::ViewSpread (35 ms behind, interpolated between physics steps), kept
// OUTSIDE PoleOrbit so a new stick push inside a turn's tail does not drop what is still owed. g_spreadResid = the millidegree rounding left.
pole::ViewSpread g_spread;
float g_spreadResid=0.0f;
void OrbitQueueView(float deg)
{
    const float v=deg+g_spreadResid;
    const long q=std::lround(v*1000.0f);
    g_spreadResid=v-static_cast<float>(q)*0.001f;
    ClimbTurnQueue(q);
}
// Every POLE hold's world-frame state turned by phi (pole::RotY convention) about the vertical line through c.
void OrbitRotateHolds(Vec3 c,float phi)
{
    for (int i=0;i<2;++i) {
        Hold& h=g_logic.hold[i];
        if (!h.active || !h.pole) continue;
        h.anchor=pole::RotAboutY(h.anchor,c,phi);
        h.lastWorld=pole::RotAboutY(h.lastWorld,c,phi);
        h.grabOffset=pole::RotY(h.grabOffset,phi);
        h.jumpOffset=pole::RotY(h.jumpOffset,phi);
        h.peakVel=pole::RotY(h.peakVel,phi);
    }
}
// [PROBE: CLIMBPOLE] gate=climbing_enable  site=HEADSET  log-only=yes
// The TURN end line: the totals of one turn (commanded / measured / applied / dropped), when its measuring ends.
void OrbitEndLine(const char* why)
{
    if (g_orbitLines>=200) return;
    ++g_orbitLines;
    LOG("[CLIMBPOLE] TURN end (%s) after %llu ms, %u commanded ticks | view degrees (+ = right): commanded %+.1f, the body measured %+.1f, "
        "the view applied %+.1f, DROPPED %+.1f, still queued %+.1f, still owed (spread) %+.1f | radius %.2f m",why,
        g_orbit.stopAt>g_orbit.startAt?g_orbit.stopAt-g_orbit.startAt:0ull,g_orbit.ticks,g_orbit.cmdDeg,g_orbit.measDeg,
        g_orbit.appliedMdeg*0.001f,g_orbit.droppedMdeg*0.001f,ClimbTurnPendingMdeg()*0.001f,pole::SpreadOwed(g_spread),g_orbit.r0);
}
bool CtlVec(VecFn fn,uintptr_t owner,Vec3& out)
{
    out={NAN,NAN,NAN};
    if (!fn || !owner) return false;
    alignas(16) float v[4]={NAN,NAN,NAN,0};
    __try { fn(reinterpret_cast<const void*>(owner+0x18),v); } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    out={v[0],v[1],v[2]};
    return Finite(out);
}
// [PROBE: CLIMBPOLE] gate=climbing_enable  site=HEADSET  log-only=yes
// The LADDER line: once per claimed press near a known ladder (first 40) - the box, the gap, the plane distance (position / forward, log
// only) and what the grab's 10 rays around the hand hit (none / world / this ladder / another LadderDI / another class). It names which of
// RUN CL32's four readings (no collider / another owner / another kind / out of reach) holds. COST: 10 CastOwner + one RTTI name.
void LadderCensus(uintptr_t player,const HandInput& h,uintptr_t ladder,int kind,const char* from,Vec3 lo,Vec3 hi,bool inReach)
{
    if (!h.canAcquire || !h.acquirePress || g_ladderLines>=40) return;
    for (unsigned i=0;i<8;++i) if (g_ladderLogged[i]==h.acquirePress) return;
    g_ladderLogged[g_ladderLoggedN++%8]=h.acquirePress;
    ++g_ladderLines;
    int none=0,world=0,self=0,otherLadder=0,other=0;
    char otherName[64]="-";
    for (int i=0;i<pole::kSurfDirs;++i) {
        const Vec3 d=pole::SurfDir(i);
        Vec3 p{}; uintptr_t o=0;
        if (!CastOwner(player,Sub(h.worldPos,Mul(d,pole::kSurfBackM)),Add(h.worldPos,Mul(d,pole::kReachM)),p,o)) { ++none; continue; }
        uintptr_t vt=0;
        if (!o) ++world;
        else if (o==ladder) ++self;
        else if (Read(o,vt) && vt==g_ladderVt) ++otherLadder;
        else { if (!other && !RttiClassNameOf(o,otherName,sizeof(otherName))) strcpy_s(otherName,"? (no RTTI)"); ++other; }
    }
    Vec3 pos{},fwd{};
    const bool havePos=CtlVec(g_ctlPos,ladder,pos), haveFwd=CtlVec(g_ctlFwd,ladder,fwd);
    float plane=NAN;
    if (havePos && haveFwd && Length(fwd)>0.5f) plane=Dot(Sub(h.worldPos,pos),Mul(fwd,1.0f/Length(fwd)));
    LOG("[CLIMBPOLE] LADDER %p (kind %d, %s) on a claimed press: world box (%.2f %.2f %.2f)..(%.2f %.2f %.2f) | the hand %.3f m outside it "
        "(reach margin %.2f) -> %s | position (%.2f %.2f %.2f) forward (%.2f %.2f %.2f) - the hand %.3f m from the plane through the position%s "
        "| the grab's 10 rays around the hand: none %d, world %d, THIS ladder %d, another LadderDI %d, other %d (first other: %s)",
        reinterpret_cast<void*>(ladder),kind,from,lo.x,lo.y,lo.z,hi.x,hi.y,hi.z,pole::BoxGap(h.worldPos,lo,hi),pole::kLadderBoxMarginM,
        inReach?"IN REACH: grabbed by its box":"OUT OF REACH",pos.x,pos.y,pos.z,fwd.x,fwd.y,fwd.z,plane,
        havePos&&haveFwd?"":" (position / forward UNREAD)",none,world,self,otherLadder,other,otherName);
}
// [PROBE: CLIMBPOLE] gate=climbing_enable  site=HEADSET  log-only=no
// After ProbePole missed: the hand inside a known ladder's world box + kLadderBoxMarginM = a kind-0 pole candidate at the HAND's own
// position (no snap; rayFrom == rayTo == the hand marks "by box"). The ladder: the game's use target (kind 0), else a held ladder hold's
// owner, else the last target seen within kLadderKeepMs. COST: the pick's SEH reads + one extents call when a ladder is known.
bool ProbeLadder(uintptr_t player,HandInput& h)
{
    if (!PoleGrabLive() || !Finite(h.worldPos)) return false;
    const ULONGLONG now=GetTickCount64();
    int kind=-1;
    uintptr_t ladder=GamePickLadder(player,kind);
    const char* from="the game's ladder target";
    if (ladder && kind==0) { g_ladder=ladder; g_ladderAt=now; }
    else {
        ladder=0;
        for (int i=0;i<2 && !ladder;++i) if (g_logic.hold[i].active && g_logic.hold[i].pole && g_heldGeometry[i].poleKind==0)
            { ladder=static_cast<uintptr_t>(g_heldGeometry[i].poleOwner); from="the ladder already held"; }
        if (!ladder && g_ladder && now-g_ladderAt<=pole::kLadderKeepMs) { ladder=g_ladder; from="the last ladder target (<= 3 s)"; }
        int k=-1;
        if (!ladder || !IsClimbable(ladder,k) || k!=0) return false;
        kind=k;
    }
    Vec3 lo{},hi{};
    if (!PoleBox(ladder,lo,hi)) return false;
    const bool inReach=pole::InBox(h.worldPos,lo,hi,pole::kLadderBoxMarginM);
    LadderCensus(player,h,ladder,kind,from,lo,hi,inReach);
    if (!inReach) return false;
    LedgeCandidate c{};
    c.pole=true; c.poseSequence=h.poseSequence;
    c.front.hit=true; c.front.point=h.worldPos; c.front.rayFrom=c.front.rayTo=h.worldPos;
    c.poleOwner=ladder; c.poleKind=0; c.poleYLo=lo.y; c.poleYHi=hi.y;
    // trace 20261130_1120: the ladder's face and step grid for the drawn hand (the census's own two reads, until now log only)
    c.ladderGeom=CtlVec(g_ctlPos,ladder,c.ladderTop) && CtlVec(g_ctlFwd,ladder,c.ladderFwd);
    c.ladderLo=lo; c.ladderHi=hi;
    Vec3 anchor{};
    if (!ValidateLedge(c,h,Config{},anchor)) return false;
    h.ledge=c;
    return true;
}

// [PROBE: CLIMBPOLE] gate=climbing_enable  site=HEADSET  log-only=no
// [LOADBEARING: CLIMBPOLE ladder refusal] with climbing_enable 1 and the grab live, this is the ONLY thing that keeps the game's own
//      ladder controller (its animation, its look, its rungs) off a pipe / ladder the hands climb. Group 7 from the four verified ladder
//      starts is dropped for the local player with no co-op peer; every other call passes through. COST: one int compare per group
//      switch (an event); the refusal path one return-address compare x4 and RigGamePlayerObject.
void __fastcall LadderGroupHook(uintptr_t player,int group,bool flag,void* zero)
{
    if (group==7 && PoleGrabLive() && InterlockedCompareExchange(&g_refuseLive,0,0)==1) {
        const uintptr_t ret=reinterpret_cast<uintptr_t>(_ReturnAddress());
        int site=-1;
        for (int k=0;k<4;++k) if (ret && ret==g_ladderRet[k]) site=k;
        int why=-1;
        if (site>=0 && player && CoopNetPeers(nullptr,0)==0 && player==RigGamePlayerObject(&why) && why==0) {
            InterlockedIncrement64(&g_ladderRefused[site]);
            const ULONGLONG now=GetTickCount64();
            const LONG64 last=InterlockedCompareExchange64(&g_ladderSaidMs,0,0);
            if (!last || now-static_cast<ULONGLONG>(last)>=5000) {
                InterlockedExchange64(&g_ladderSaidMs,static_cast<LONG64>(now));
                int tk=-1;
                const uintptr_t target=GamePickLadder(player,tk);   // trace 20261129_2230: name what the game was mounting
                LOG("[CLIMBPOLE] the game's own ladder start REFUSED - %s (grab it by hand) | its target %p %s | refused so far: auto-mount "
                    "%lld, use key %lld, walk-in %lld / %lld (one line per 5 s)",kLadderSiteName[site],reinterpret_cast<void*>(target),
                    !target?"(the use target is not a LadderDI)":tk==0?"LADDER":tk==1?"PIPE / POLE":"ROPE (not taken)",
                    g_ladderRefused[0],g_ladderRefused[1],g_ladderRefused[2],g_ladderRefused[3]);
            }
            return;
        }
    }
    g_trueGroup(player,group,flag,zero);
}
// [PROBE: CLIMBPOLE] gate=climbing_enable (install)  site=FLAT  log-only=no
// Once, from the game tick after Resolve: the LadderDI self-check, the extents export, the four ladder-start calls (each must be
// `lea edx,[r9+7]; call +B9F220`), then the group setter detour. The grab needs the first two; the refusal needs a site and the detour.
void PoleInstall()
{
    if (g_poleState!=0) return;
    const HMODULE gd=GetModuleHandleA("gamedll_x64_rwdi.dll"), en=GetModuleHandleA("engine_x64_rwdi.dll");
    if (!gd || !en) return;
    // trace 20261221_1053: the loaded build's addresses (Steam unchanged; EGL rows on Epic). Slot 171 is read in the loaded vtable
    // (kLadderAutoSlot - kLadderDiVt = 0x558 on both builds: EGL vt +1692758 + 0x558 holds +ABA7B0 = Gd(kLadderAutoFn)).
    namespace br = ::dlvr::buildrva;
    const uintptr_t gdb=reinterpret_cast<uintptr_t>(gd);
    g_ladderVt=gdb+br::Gd(kLadderDiVt);
    g_game=gdb;
    uintptr_t slot=0;
    const bool vtOk=Read(g_ladderVt+(kLadderAutoSlot-kLadderDiVt),slot) && slot==g_game+br::Gd(kLadderAutoFn);
    g_extents=reinterpret_cast<ExtentsFn>(GetProcAddress(en,"?GetExtentsInWorld@IControlObject@@QEBAAEBVextents@@XZ"));
    // trace 20261129_2230: log only (the LADDER line); missing = not logged, the box grab does not need them
    g_ctlPos=reinterpret_cast<VecFn>(GetProcAddress(en,"?GetWorldPosition@IControlObject@@QEBA?AVvec3@@XZ"));
    g_ctlFwd=reinterpret_cast<VecFn>(GetProcAddress(en,"?GetForwardVector@IControlObject@@QEBA?AVvec3@@XZ"));
    int sitesOk=0;
    for (int k=0;k<4;++k) {
        const uintptr_t site=g_game+br::Gd(kLadderSiteRva[k]);
        unsigned char op=0; int rel=0; uint32_t lea=0;
        // lea edx,[r9+7] = bytes 41 8D 51 07 (little-endian 0x07518D41)
        const bool ok=Read(site,op) && op==0xE8 && Read(site+1,rel) && site+5+static_cast<intptr_t>(rel)==g_game+br::Gd(kSetGroupRva) &&
            Read(site-4,lea) && lea==0x07518D41u;
        g_ladderRet[k]=ok?site+5:0;
        if (ok) ++sitesOk;
    }
    const bool grab=vtOk && g_extents;
    bool hooked=false; int attempts=0;
    if (grab && sitesOk>0)
        hooked=InstallSingleGameDetour(g_game+kSetGroupRva,kSetGroupBytes,sizeof(kSetGroupBytes),reinterpret_cast<void*>(&LadderGroupHook),
            reinterpret_cast<void**>(&g_trueGroup),"climbing ladder start",&attempts);
    InterlockedExchange(&g_refuseLive,hooked?1:0);
    InterlockedExchange(&g_poleState,grab?1:-1);
    LOG("[CLIMBPOLE] %s - pipes / poles / ladders by hand: LadderDI vtable self-check (slot 171 = gamedll+ABB310) %s, extents export %s | "
        "the game's ladder starts verified %d of 4 (%s%s%s%s) | group setter gamedll+B9F220 detour %s (%d attempt(s)) -> %s",
        grab?"READY":"REFUSED",vtOk?"OK":"*** FAILED ***",g_extents?"found":"*** MISSING ***",sitesOk,
        g_ladderRet[0]?"auto-mount ":"",g_ladderRet[1]?"use-key ":"",g_ladderRet[2]?"walk-in#1 ":"",g_ladderRet[3]?"walk-in#2":"",
        hooked?"COMMITTED":"*** NOT LIVE ***",attempts,
        !grab?"no pole grab this session; the game's own ladder as before (verticalclimb is retired: no hand mount)":
        hooked?"the game's own ladder never starts from those calls; the use prompt is hidden":
               "the grab works, but the game's own ladder can still start (use key / walk-in) - its animation then owns the body");
}

// ===== trace 20261201_2100 (climbing item 4): ziplines by hand. A claimed grip that finds nothing to hold, with the hand within
// zipline::kReachM of a zipline's grabbable cable, starts the GAME's own ride on that line; the ride stays the game's. The game's own
// mount (the jump near a line, A on its prompt) is OFF while this is live (Jay 2026-12-01: "We'll have it off if the manual climbing is
// enabled. Otherwise it stays as it is"). OUR gamedll (ENGINE_ARCHITECTURE §13, bytes read 2026-12-01 from the installed 97046bba):
// the line list's count at +1BA8D10 (found through +B19866's own `cmp dword ptr [count],0`), the list 8 bytes before it; each line's
// record at entity +0xA8 (A, B, D = 36 bytes), its model +0xD0, its name +0xD8. The game mounts by writing ZipLineController
// (player+0xCA8) +0x88 record, +0xB0 model, +0xB8 name (+87FC0, the string assign) and switching to group 27 (+B9F220). Both of its
// mounts need the hint (player+0x2CA8) +0x380, which only the try-start +BD3C60 sets - so skipping +BD3C60 (keeping its first write,
// +0x380 = 0) removes both mounts AND the prompt. Refusing only the group switch is NOT safe: +B980C0 then jumps the body by a stale
// attach point (the leoamaro01 fork's 50-100 m launch). Our mount runs INSIDE that detour = the game's own update, where it mounts.
constexpr uintptr_t kZipTryRva=0xBD3C60, kZipCountCmpRva=0xB19866, kZipNameAssignRva=0x87FC0;
// push rbp (REX) | push rsi | push rdi | lea rbp,[rsp-0B0h] | sub rsp,1B0h - 19 bytes, whole instructions, none rip-relative
constexpr unsigned char kZipTryBytes[19]={0x40,0x55,0x56,0x57,0x48,0x8D,0xAC,0x24,0x50,0xFF,0xFF,0xFF,0x48,0x81,0xEC,0xB0,0x01,0x00,0x00};
// mov [rsp+8],rbx | push rdi | sub rsp,20h | mov rdi,rdx | mov rbx,rcx | cmp rcx,rdx
constexpr unsigned char kZipNameAssignBytes[19]={0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B,0xFA,0x48,0x8B,0xD9,0x48,0x3B,0xCA};
constexpr uintptr_t kZipHintSlot=0x2CA8, kZipHintValid=0x380;
constexpr uintptr_t kZipCtlSlot=0xCA8, kZipCtlActive=0x10, kZipCtlRecord=0x88, kZipCtlModel=0xB0, kZipCtlName=0xB8;
constexpr uintptr_t kZipEntRecord=0xA8, kZipEntModel=0xD0, kZipEntName=0xD8;
constexpr int kGroupZipLine=27;
constexpr unsigned kZipMaxLines=4096;          // a sanity cap on the count read
constexpr ULONGLONG kZipReqMs=250;             // a request the game's update has not served by then is dropped (named)
constexpr float kZipNearM=2.0f;                // a refusal is named only with a cable this close to the hand
using ZipTryFn=void(__fastcall*)(uintptr_t);
using NameAssignFn=void(__fastcall*)(uintptr_t,uintptr_t);
using RenderableFn=bool(__fastcall*)(uintptr_t);
ZipTryFn g_trueZipTry=nullptr;
NameAssignFn g_zipName=nullptr;
RenderableFn g_zipRenderable=nullptr;
SetGroupFn g_zipSetGroup=nullptr;
uintptr_t g_zipList=0;                         // &(Entity**); the dword count at +8
volatile LONG g_zipState=0;                    // 0 not tried, 1 live (hand start + the game's mount skipped), -1 refused (named once)
struct ZipRequest { uintptr_t player=0,entity=0,model=0; int hand=-1; uint64_t token=0; ULONGLONG at=0; float dist=0; Vec3 closest{}; zipline::Line line{}; };
SRWLOCK g_zipLock=SRWLOCK_INIT;
ZipRequest g_zipReq;                           // under g_zipLock: tick -> the try-start detour; entity 0 = none
uintptr_t g_zipCtlSeen=0;                      // the game's update only (the detour): the controller last RTTI-checked
bool g_zipCtlOk=false;
volatile LONG g_zipLines=0;                    // [CLIMBZIP] event lines (first 120)
volatile LONG g_zipFirstSkip=0;
volatile LONG64 g_zipSkipped=0,g_zipRequests=0,g_zipStarts=0,g_zipFailed=0;
// trace 20261201_2140 (item 4b, Jay: "Letting go of the grips whilst riding, should drop the player" + "Hands locked to the zipline
// whilst being used, I'll pose the hands" -> "Go with 1"). ENGINE_ARCHITECTURE §13 (263c): the drop = ChangeState +DD6530(ctrl, 3, force)
// (the state the crouch drop / the line's end set); the ride's point on the cable = ctrl+84, written by Update every update.
constexpr uintptr_t kZipDropRva=0xDD6530;
// mov [rsp+10h],rbx | mov [rsp+18h],rsi | push rdi | sub rsp,50h | mov rax,[rcx]   (rcx ctrl, edx state, r8b force)
constexpr unsigned char kZipDropBytes[18]={0x48,0x89,0x5C,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57,0x48,0x83,0xEC,0x50,0x48,0x8B,0x01};
constexpr uintptr_t kZipCtlState=56, kZipCtlPoint=84;  // the state int; the closest cable point to the body (float3)
constexpr int kZipDropState=3;
constexpr float kZipJoinSqueeze=0.5f;                  // the other hand joins on a squeeze rising past the press threshold (:1701)
constexpr float kZipPointOnLineM=0.05f;                // ctrl+84 is used only when it lies on the ride's line
constexpr ULONGLONG kZipDropGiveUpMs=3000, kZipHandFreshMs=100;
using ZipStateFn=void(__fastcall*)(uintptr_t,int,unsigned char);
ZipStateFn g_zipDrop=nullptr;                          // byte-checked in ZipInstall; null = letting go does not drop (the READY line says)
struct ZipRide {
    bool on=false; uintptr_t player=0,ctl=0; zipline::Line line{}; Vec3 p84Before{}; bool pointFresh=false;
    unsigned mask=0;                                   // climbing hands (0 left, 1 right) holding the cable
    Vec3 grab[2]{}; float s[2]{}; bool sSet[2]{};      // each hand's grab point; its distance along the cable from ctrl+84
    bool dropWanted=false; ULONGLONG dropAt=0,startedAt=0; int dropTries=0;
};
ZipRide g_zipRide;                                     // under g_zipLock: ZipServe (START) / ZipRideTick / ZipDropServe
struct ZipHandPub { Vec3 pos[2]{}; float rot[2][9]{}; ULONGLONG at=0; };
ZipHandPub g_zipHand;                                  // under g_zipLock; index = RIG side (0 right, 1 left)
volatile LONG g_zipPub=0;                              // rig-side bits published - ClimbZipHand's lock-free first test
float g_zipPrevSq[2]{};                                // tick only: the last squeeze per climbing hand (the join's rising edge)

bool ZipLine() { return InterlockedIncrement(&g_zipLines)<=120; }
bool ZipHandLive() { return ClimbingEnable && g_ready==1 && !g_motorFault && g_zipState==1; }
bool ZipReadLine(uintptr_t ent,zipline::Line& l,uintptr_t& model)
{
    return Read(ent+kZipEntRecord,l.a) && Read(ent+kZipEntRecord+12,l.b) && Read(ent+kZipEntRecord+24,l.d) && Read(ent+kZipEntModel,model);
}
bool ZipRenderable(uintptr_t model)
{
    __try { return g_zipRenderable(model); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The game's own mount, as +BD3C60 does it (record, model, name, then the group switch). 0 done, 1 the writes faulted, 2 the switch faulted.
int ZipMount(uintptr_t player,uintptr_t ctl,uintptr_t ent,uintptr_t model)
{
    __try {
        std::memcpy(reinterpret_cast<void*>(ctl+kZipCtlRecord),reinterpret_cast<const void*>(ent+kZipEntRecord),36);
        *reinterpret_cast<uintptr_t*>(ctl+kZipCtlModel)=model;
        g_zipName(ctl+kZipCtlName,ent+kZipEntName);
    } __except(EXCEPTION_EXECUTE_HANDLER) { return 1; }
    __try { g_zipSetGroup(player,kGroupZipLine,true,nullptr); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return 2; }
    return 0;
}
void ZipClearHint(uintptr_t player)
{
    __try {
        const uintptr_t hint=*reinterpret_cast<const uintptr_t*>(player+kZipHintSlot);
        if (hint) *reinterpret_cast<volatile unsigned char*>(hint+kZipHintValid)=0;
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
}
// [PROBE: CLIMBZIP] gate=climbing_enable  site=HEADSET  log-only=no
// Inside the game's player update (the try-start's own call): serve a pending hand request. The request is cleared whatever happens.
void ZipServe(uintptr_t player)
{
    ZipRequest r{};
    AcquireSRWLockExclusive(&g_zipLock);
    if (g_zipReq.entity) { r=g_zipReq; g_zipReq={}; }
    ReleaseSRWLockExclusive(&g_zipLock);
    if (!r.entity) return;
    const ULONGLONG now=GetTickCount64();
    const char* why=nullptr;
    uintptr_t ctl=0,model=0;
    unsigned char active=1;
    zipline::Line l{};
    if (r.player!=player) why="the player object changed since the grip";
    else if (now-r.at>kZipReqMs) why="the request went stale (no game update served it within 250 ms)";
    else if (!Read(player+kZipCtlSlot,ctl) || !ctl) why="no controller at player+0xCA8";
    if (!why && ctl!=g_zipCtlSeen) {
        char cls[96]{};
        g_zipCtlOk=RttiClassNameOf(ctl,cls,sizeof(cls)) && std::strcmp(cls,"ZipLineController")==0;
        g_zipCtlSeen=ctl;
        LOG("[CLIMBZIP] player+0xCA8 = %p, class '%s' -> %s",reinterpret_cast<void*>(ctl),cls[0]?cls:"(unreadable)",
            g_zipCtlOk?"the zipline controller, used":"*** NOT ZipLineController - no hand starts on this player ***");
    }
    if (!why && !g_zipCtlOk) why="player+0xCA8 is not a ZipLineController";
    if (!why && (!Read(ctl+kZipCtlActive,active) || active)) why="the zipline controller is already active (riding)";
    if (!why && (!ZipReadLine(r.entity,l,model) || model!=r.model || std::memcmp(&l,&r.line,sizeof(l))!=0))
        why="the line's record changed / is unreadable since the grip";
    int mount=-1;
    Vec3 p84Before{};   // trace 20261201_2140: the ride point BEFORE the mount - ZipRideTick never uses a value still equal to it
    if (!why) {
        Read(ctl+kZipCtlPoint,p84Before);
        mount=ZipMount(player,ctl,r.entity,r.model);
        if (mount==1) why="writing the controller's record FAULTED (nothing switched)";
        else if (mount==2) why="the group switch +B9F220(27) FAULTED";
    }
    if (why) {
        InterlockedIncrement64(&g_zipFailed);
        if (ZipLine()) LOG("[CLIMBZIP] START REFUSED - hand %d, line %p: %s",r.hand,reinterpret_cast<void*>(r.entity),why);
        return;
    }
    InterlockedIncrement64(&g_zipStarts);
    unsigned char after=0;
    zipline::Line rec{};
    const bool readBack=Read(ctl+kZipCtlActive,after) && Read(ctl+kZipCtlRecord,rec.a) && Read(ctl+kZipCtlRecord+12,rec.b) &&
        Read(ctl+kZipCtlRecord+24,rec.d);
    if (ZipLine())
        LOG("[CLIMBZIP] START hand %d on line %p (A %.2f %.2f %.2f -> B %.2f %.2f %.2f) | the hand %.3f m from the cable at (%.2f %.2f %.2f) | "
            "served %llu ms after the grip | the controller %s after the switch | its line %s",r.hand,reinterpret_cast<void*>(r.entity),
            r.line.a.x,r.line.a.y,r.line.a.z,r.line.b.x,r.line.b.y,r.line.b.z,r.dist,r.closest.x,r.closest.y,r.closest.z,
            static_cast<unsigned long long>(now-r.at),!readBack?"UNREADABLE":after?"ACTIVE":"*** NOT active ***",
            !readBack?"UNREADABLE":std::memcmp(&rec,&r.line,sizeof(rec))==0?"SAME as the hand's":
            "CHANGED (Activate re-picked the line nearest the body)");
    {   // trace 20261201_2140: the ride - the line actually ridden (the read-back record), the mount hand holding at its grab point on it
        ZipRide rd{};
        rd.on=true; rd.player=player; rd.ctl=ctl; rd.line=readBack?rec:r.line; rd.p84Before=p84Before; rd.startedAt=now;
        rd.mask=1u<<r.hand;
        Vec3 c{};
        rd.grab[r.hand]=zipline::GrabDistance(r.closest,rd.line,c)>=0.0f?c:r.closest;
        AcquireSRWLockExclusive(&g_zipLock); g_zipRide=rd; ReleaseSRWLockExclusive(&g_zipLock);
    }
}
// [PROBE: CLIMBZIP] gate=climbing_enable  site=HEADSET  log-only=no
// trace 20261201_2140 (item 4b): inside the game's player update (ZipTryHook) - every hand let go of the cable (ZipRideTick) -> the
// game's own drop, +DD6530(ctrl, 3, force 1) (the state its crouch drop and its line end set; force as the line end). The game refuses
// any change in its first 0.7 s of state 0, so this retries every update; after kZipDropGiveUpMs one REFUSED line. The controller going
// inactive ends the ride in ZipRideTick, not here. COST: one shared lock + a bool per update; while a drop is wanted 2 SEH reads + one call.
void ZipDropServe(uintptr_t player)
{
    AcquireSRWLockShared(&g_zipLock);
    const bool want=g_zipRide.on && g_zipRide.dropWanted && g_zipRide.player==player;
    const uintptr_t ctl=g_zipRide.ctl;
    const ULONGLONG at=g_zipRide.dropAt;
    ReleaseSRWLockShared(&g_zipLock);
    if (!want) return;
    unsigned char active=0; int state=-1;
    if (!Read(ctl+kZipCtlActive,active) || !active || !Read(ctl+kZipCtlState,state)) return;
    const ULONGLONG now=GetTickCount64();
    bool done=state==kZipDropState, faulted=false;
    const int before=state;
    if (!done && g_zipDrop) {
        __try { g_zipDrop(ctl,kZipDropState,1); } __except(EXCEPTION_EXECUTE_HANDLER) { faulted=true; }
        done=Read(ctl+kZipCtlState,state) && state==kZipDropState;
    }
    int tries=-1;
    bool gaveUp=false;
    AcquireSRWLockExclusive(&g_zipLock);
    if (g_zipRide.on && g_zipRide.dropWanted && g_zipRide.ctl==ctl) {
        const int t=++g_zipRide.dropTries;
        if (done || !g_zipDrop || faulted || now-at>kZipDropGiveUpMs) { g_zipRide.dropWanted=false; tries=t; gaveUp=!done; }
    }
    ReleaseSRWLockExclusive(&g_zipLock);
    if (tries<0 || !ZipLine()) return;
    if (!gaveUp)
        LOG("[CLIMBZIP] DROP - the game's own drop started (state %d -> 3) after %d update(s), %llu ms after the let-go",before,tries,
            static_cast<unsigned long long>(now-at));
    else
        LOG("[CLIMBZIP] DROP REFUSED after %d update(s) / %llu ms - %s (state %d); riding on - crouch still drops",tries,
            static_cast<unsigned long long>(now-at),!g_zipDrop?"+DD6530 refused at install":faulted?"the call FAULTED":
            "the game kept refusing the state change",state);
}
// [LOADBEARING: CLIMBZIP game mount off] with climbing_enable 1 and the hand start live, this is the ONLY thing that keeps the game's
//      own zipline mounts (the jump near a line, A on the prompt) and the prompt off: it skips the game's try-start +BD3C60 for the local
//      player (keeping its first write, hint +0x380 = 0), and serves the hand start in its place. Every other player / state = the game's.
//      COST: per player update a bool (climbing off) or ZipHandLive + CoopNetPeers + RigGamePlayerObject (five SEH reads) + one byte
//      write - in place of the game's own nearest-line search over every line in the world.
void __fastcall ZipTryHook(uintptr_t player)
{
    if (ZipHandLive() && player && CoopNetPeers(nullptr,0)==0) {
        int why=-1;
        if (player==RigGamePlayerObject(&why) && why==0) {
            ZipClearHint(player);
            InterlockedIncrement64(&g_zipSkipped);
            if (InterlockedExchange(&g_zipFirstSkip,1)==0)
                LOG("[CLIMBZIP] first try-start skipped (logged once, unconditionally): the game's own zipline mount and prompt are off "
                    "while physical climbing is on - a grip on the cable starts the ride");
            ZipServe(player);
            ZipDropServe(player);   // trace 20261201_2140
            return;
        }
    }
    g_trueZipTry(player);
}
// [PROBE: CLIMBZIP] gate=climbing_enable (install)  site=FLAT  log-only=no
// Once, from the game tick after PoleInstall (it supplies g_game and the setter's trampoline). Everything or nothing: the hand start
// and the skip go live together, so a refusal leaves ziplines the game's way.
void ZipInstall()
{
    if (g_zipState!=0 || g_poleState==0) return;
    const HMODULE en=GetModuleHandleA("engine_x64_rwdi.dll");
    const uintptr_t cmpAt=g_game?g_game+::dlvr::buildrva::Gd(kZipCountCmpRva):0;   // trace 20261221_1053: the loaded build's (EGL +B18D06)
    uint16_t op=0; int disp=0; unsigned char imm=1;   // 83 3D = cmp dword ptr [rip+disp32], imm8 (little-endian 0x3D83)
    const bool listOk=cmpAt && Read(cmpAt,op) && op==0x3D83 && Read(cmpAt+2,disp) && Read(cmpAt+6,imm) && imm==0;
    g_zipList=listOk?cmpAt+7+static_cast<intptr_t>(disp)-8:0;
    bool nameOk=false;
    if (g_game) { __try { nameOk=std::memcmp(reinterpret_cast<const void*>(g_game+kZipNameAssignRva),kZipNameAssignBytes,sizeof(kZipNameAssignBytes))==0; }
                  __except(EXCEPTION_EXECUTE_HANDLER) { nameOk=false; } }
    g_zipName=nameOk?reinterpret_cast<NameAssignFn>(g_game+kZipNameAssignRva):nullptr;
    g_zipRenderable=en?reinterpret_cast<RenderableFn>(GetProcAddress(en,"?IsRenderable@IModelObject@@QEBA_NXZ")):nullptr;
    // the group setter: the ladder detour's trampoline when committed, else the original after its own byte check
    bool rawOk=false;
    if (InterlockedCompareExchange(&g_refuseLive,0,0)==1 && g_trueGroup) g_zipSetGroup=g_trueGroup;
    else if (g_game) {
        const uintptr_t setGroupAt=g_game+::dlvr::buildrva::Gd(kSetGroupRva);   // trace 20261221_1053: EGL +B9E6C0 (calltarget row)
        __try { rawOk=std::memcmp(reinterpret_cast<const void*>(setGroupAt),kSetGroupBytes,sizeof(kSetGroupBytes))==0; }
        __except(EXCEPTION_EXECUTE_HANDLER) { rawOk=false; }
        g_zipSetGroup=rawOk?reinterpret_cast<SetGroupFn>(setGroupAt):nullptr;
    }
    // trace 20261201_2140: the drop (ChangeState) - optional: a failed check leaves letting go WITHOUT a drop and says so below
    bool dropOk=false;
    const uintptr_t dropAt=g_game?g_game+::dlvr::buildrva::Gd(kZipDropRva):0;   // trace 20261221_1053: EGL +DD59D0
    if (g_game) { __try { dropOk=std::memcmp(reinterpret_cast<const void*>(dropAt),kZipDropBytes,sizeof(kZipDropBytes))==0; }
                  __except(EXCEPTION_EXECUTE_HANDLER) { dropOk=false; } }
    g_zipDrop=dropOk?reinterpret_cast<ZipStateFn>(dropAt):nullptr;
    const bool parts=listOk && g_zipName && g_zipRenderable && g_zipSetGroup;
    bool hooked=false; int attempts=0;
    if (parts)
        hooked=InstallSingleGameDetour(g_game+kZipTryRva,kZipTryBytes,sizeof(kZipTryBytes),reinterpret_cast<void*>(&ZipTryHook),
            reinterpret_cast<void**>(&g_trueZipTry),"climbing zipline try-start",&attempts);
    InterlockedExchange(&g_zipState,hooked?1:-1);
    LOG("[CLIMBZIP] %s - ziplines by hand: line list (via +B19866) %s %p | name assign +87FC0 %s | IsRenderable export %s | group setter %s | "
        "drop +DD6530 %s | try-start +BD3C60 detour %s (%d attempt(s)) -> %s",hooked?"READY":"REFUSED",listOk?"found":"*** NOT FOUND ***",
        reinterpret_cast<void*>(g_zipList),nameOk?"OK":"*** FAILED ***",g_zipRenderable?"found":"*** MISSING ***",
        g_zipSetGroup==g_trueGroup&&g_zipSetGroup?"the ladder detour's trampoline":rawOk?"+B9F220 (byte-checked)":"*** NONE ***",
        dropOk?"OK (letting go of the cable drops)":"*** FAILED - letting go does NOT drop (crouch still does) ***",
        !parts?"not tried":hooked?"COMMITTED":"*** NOT LIVE ***",attempts,
        hooked?"a grip on a cable rides it; the game's own zipline mount and prompt are off while physical climbing is on":
               "no hand starts this session; ziplines stay the game's (jump / A)");
}

// ===== trace 20261210_1104 (Jay: "Yes, build the detour"): the game's falling wind loop silenced while a climbing hand holds =====
// OUR gamedll +C8A560 (= Mac PlayerVis::UpdateFalling, ENGINE_ARCHITECTURE 11f; its one caller is the PlayerVis update +C5FD10, inside
// the player update our tail wraps - boneblend.cpp g_trueTail, before ClimbGameTick) starts player_jump_down_wind_loop.wav 2.0 s after
// the feet last counted as grounded (PlayerDI+4628 older than 0.5 s, then 1.5 s more). A physical hold keeps the walk "in the air" and
// starts no game controller that excuses it (archived CLIMB summary lines: edge grab active 0, group != 23 at every sampled hold), so
// ~2 s into a climb the loop played on until the feet landed (Jay: "I think it's 2s into climbing"). While climbing owns a hand on this
// vis's own player, the hook runs the game's OWN "not falling" branch (+C8A560 :41-51 - the same fields, order and StopSound(handle,
// 0.0)) in place of the function; otherwise the original runs. A let-go hands back to the game with its 1.5 s count starting over, so
// a real fall after letting go still gets the wind (Jay's scope: "only while a hand is holding").
constexpr uintptr_t kFallWindRva=0xC8A560;
// push rdi (REX) | sub rsp,160h | mov rdi,rcx | mov rcx,[rcx+50h] - 16 bytes, whole instructions, none rip-relative (set-aside 97046bba)
constexpr unsigned char kFallWindBytes[16]={0x40,0x57,0x48,0x81,0xEC,0x60,0x01,0x00,0x00,0x48,0x8B,0xF9,0x48,0x8B,0x49,0x50};
constexpr uintptr_t kVisPlayerOff=0x50, kVisFallStarted=11276, kVisWindHandle=11280, kVisOtherHandle=11284;
constexpr uintptr_t kPlayerMoveOff=2976, kMoveJumpTypeOff=448;   // MoveController +448 = the jump type (ENGINE_ARCHITECTURE §12 marker)
using FallWindFn=void(__fastcall*)(uintptr_t);
using StopSoundFn=bool(__fastcall*)(uintptr_t,int,float);   // ?StopSound@IGSObject@@QEAA_NHM@Z, the export +C8A560 calls itself
FallWindFn g_trueFallWind=nullptr;
StopSoundFn g_stopSound=nullptr;
volatile LONG g_windState=0;        // 0 not tried, 1 the detour is live, -1 refused (named once)
volatile LONG g_windSilencing=0;    // 1 while the current hold stretch is silenced (the mid-stretch line counts stretches by it)
volatile LONG64 g_windStretches=0;
volatile LONG g_windLines=0;        // mid-stretch lines (first 200)

template<class T> bool Poke(uintptr_t at, T v)
{
    __try { *reinterpret_cast<T*>(at)=v; return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uintptr_t HeldPlayer()
{
    AcquireSRWLockShared(&g_commandLock);
    const uintptr_t p=g_command.player;
    ReleaseSRWLockShared(&g_commandLock);
    return p;
}
// [PROBE: CLIMBWIND] gate=climbing_enable  site=HEADSET  log-only=no
// The game's not-falling branch on this vis (FallWindStop, climbing_logic.h). False = a field did not read / write - the caller then
// runs the original as before. One line if a loop is found playing mid-stretch (the per-stretch lines cut for 1.2, trace 20261213_2130).
bool FallWindQuiet(uintptr_t vis,uintptr_t player,unsigned owned)
{
    unsigned char started=0; int wind=0,other=0;
    if (!Read(vis+kVisFallStarted,started) || !Read(vis+kVisWindHandle,wind) || !Read(vis+kVisOtherHandle,other)) return false;
    int jumpType=4;   // unread -> 4: the second sound is left exactly as the game leaves it in a jump loop (never stopped blind)
    uintptr_t move=0; int jt=0;
    if (Read(player+kPlayerMoveOff,move) && move && Read(move+kMoveJumpTypeOff,jt)) jumpType=jt;
    FallWindFields f{}; f.started=started; f.wind=wind; f.other=other;
    const int stopped=FallWindStop(f,jumpType,[vis](int h) { g_stopSound(vis,h,0.0f); });
    if (!Poke(vis+kVisFallStarted,f.started) || !Poke(vis+kVisWindHandle,f.wind) || !Poke(vis+kVisOtherHandle,f.other)) return false;
    // (the per-stretch SILENCING / released line pair cut for 1.2, trace 20261213_2130; the mid-stretch anomaly line below stays)
    if (InterlockedExchange(&g_windSilencing,1)==0) {
        InterlockedIncrement64(&g_windStretches);
    } else if (stopped && InterlockedIncrement(&g_windLines)<=200) {
        LOG("[CLIMBWIND] stopped %d handle(s) mid-stretch #%lld (wind %d, second %d, jump type %d) - something else started a loop while "
            "held (FallingToDeath +C8A800 when PlayerDI+4646 is set?)",stopped,InterlockedCompareExchange64(&g_windStretches,0,0),wind,
            other,jumpType);
    }
    return true;
}
void FallWindStretchEnd()
{
    InterlockedExchange(&g_windSilencing,0);   // the stretch is over (its released line cut for 1.2, trace 20261213_2130)
}
// [LOADBEARING: climbing fall wind] with climbing_enable 1, this is the ONLY thing that keeps the game's falling wind loop
//      (player_jump_down_wind_loop.wav, +C8A560) off a physical hold - ENGINE_ARCHITECTURE 11f. COST per +C8A560 call (one per
//      player vis per update): with no climbing hand, ClimbInputOwnedMask (a bool + three interlocked loads) and the original; while a
//      hand holds, one shared lock, a compare, four SEH reads, three SEH writes, StopSound only on a live handle.
void __fastcall FallWindHook(uintptr_t vis)
{
    const unsigned owned=ClimbInputOwnedMask();
    uintptr_t player=0, held=0;
    if (owned && vis && Read(vis+kVisPlayerOff,player)) held=HeldPlayer();
    if (FallWindSilenced(owned,player,held) && FallWindQuiet(vis,player,owned)) return;
    // only no hold at all, or OUR player's own vis, ends a stretch - a co-op partner's vis tick never does
    if (!owned || (player && player==held)) FallWindStretchEnd();
    g_trueFallWind(vis);
}
// [PROBE: CLIMBWIND] gate=climbing_enable (install)  site=FLAT  log-only=no
// Once, from the game tick beside PoleInstall / ZipInstall: the StopSound export, then the byte-verified detour (InstallDetour names a
// prologue mismatch itself). Refused = the game's wind plays during holds as before.
void FallWindInstall()
{
    if (g_windState!=0) return;
    const HMODULE gd=GetModuleHandleA("gamedll_x64_rwdi.dll"), en=GetModuleHandleA("engine_x64_rwdi.dll");
    if (!gd || !en) return;   // not loaded yet: tried again next tick
    g_stopSound=reinterpret_cast<StopSoundFn>(GetProcAddress(en,"?StopSound@IGSObject@@QEAA_NHM@Z"));
    bool hooked=false; int attempts=0;
    if (g_stopSound)
        hooked=InstallSingleGameDetour(reinterpret_cast<uintptr_t>(gd)+kFallWindRva,kFallWindBytes,sizeof(kFallWindBytes),
            reinterpret_cast<void*>(&FallWindHook),reinterpret_cast<void**>(&g_trueFallWind),"climbing falling wind",&attempts);
    InterlockedExchange(&g_windState,hooked?1:-1);
    LOG("[CLIMBWIND] %s - the game's falling wind loop while a climbing hand holds: StopSound export %s | falling check +C8A560 detour %s "
        "(%d attempt(s)) -> %s",hooked?"READY":"REFUSED",g_stopSound?"found":"*** MISSING ***",
        !g_stopSound?"not tried":hooked?"COMMITTED":"*** NOT LIVE ***",attempts,
        hooked?"the wind is silenced while a hand holds; a let-go hands it back to the game":
               "the game's wind plays during holds as before (~2 s into a climb)");
}
// Game update thread (ClimbGameTick): a claimed press that found nothing to hold -> the nearest renderable line to the HAND; within
// zipline::kReachM -> post the request ZipServe mounts. True = posted (the caller drops the press). COST: only on such a press's tick:
// count x (three SEH vec reads + one model read + ~25 flops), IsRenderable for each closer candidate.
bool ZipFind(uintptr_t player,int hand,Vec3 handPos,uint64_t token)
{
    if (!ZipHandLive() || !g_zipList || !Finite(handPos) || hand<0 || hand>1) return false;
    const ULONGLONG now=GetTickCount64();
    AcquireSRWLockShared(&g_zipLock);
    const bool busy=g_zipReq.entity!=0 && now-g_zipReq.at<=kZipReqMs;
    ReleaseSRWLockShared(&g_zipLock);
    if (busy) return false;
    uintptr_t arr=0; unsigned count=0;
    if (!Read(g_zipList,arr) || !Read(g_zipList+8,count) || !arr || !count) return false;   // no lines here: every press would say so
    if (count>kZipMaxLines) count=kZipMaxLines;
    float best=INFINITY; uintptr_t bestE=0,bestM=0; zipline::Line bestL{}; Vec3 bestC{};
    for (unsigned k=0;k<count;++k) {
        uintptr_t e=0,model=0; zipline::Line l{};
        if (!Read(arr+8ull*k,e) || !e || !ZipReadLine(e,l,model) || !model) continue;
        Vec3 c{};
        const float d=zipline::GrabDistance(handPos,l,c);
        if (d<0.0f || d>=best || !ZipRenderable(model)) continue;
        best=d; bestE=e; bestM=model; bestL=l; bestC=c;
    }
    if (!bestE || best>zipline::kReachM) return false;
    ZipRequest r{};
    r.player=player; r.entity=bestE; r.model=bestM; r.hand=hand; r.token=token; r.at=now; r.dist=best; r.closest=bestC; r.line=bestL;
    AcquireSRWLockExclusive(&g_zipLock); g_zipReq=r; ReleaseSRWLockExclusive(&g_zipLock);
    InterlockedIncrement64(&g_zipRequests);
    return true;
}
// [PROBE: CLIMBZIP] gate=climbing_enable  site=HEADSET  log-only=no
// trace 20261201_2140 (item 4b). Every climbing tick, gate-free (the player is not on foot while riding, so nativeOK is false): the
// ride's hands. The controller no longer active -> the ride is over (line), nothing published. The ride's point P = ctrl+84 (the game's
// closest cable point to the body, every update) is used only on the ride's line AND once it has changed since the mount (a stale point
// from an earlier ride is never used). Each holding hand: s = its distance along the cable from P at its grab. A VALID squeeze at / below
// gripOff = that hand let go; nobody holding -> the drop request (ZipDropServe). A hand whose squeeze rises past 0.5 within kReachM of the
// ride's line joins at its own spot. Published for the rig (ClimbZipHand): each holding hand in Jay's grip (zipline_hold.inc) at
// G = P + s D. COST: no ride = two squeeze reads + one shared lock; riding = + 2 SEH reads, ~80 flops, one exclusive lock.
void ZipRideTick(uintptr_t local,const Frame& frame,ULONGLONG now)
{
    float sq[2]{}; bool sqOk[2]{}, rising[2]{};
    for (int i=0;i<2;++i) {
        sqOk[i]=GetControllerSqueezeRaw(static_cast<Hand>(i),sq[i]) && std::isfinite(sq[i]);
        rising[i]=sqOk[i] && sq[i]>=kZipJoinSqueeze && g_zipPrevSq[i]<kZipJoinSqueeze;
        if (sqOk[i]) g_zipPrevSq[i]=sq[i];
    }
    ZipRide rd{};
    AcquireSRWLockShared(&g_zipLock); rd=g_zipRide; ReleaseSRWLockShared(&g_zipLock);
    if (!rd.on) { InterlockedExchange(&g_zipPub,0); return; }
    const unsigned long long ms=now-rd.startedAt;
    unsigned char active=0;
    if (rd.player!=local || !Read(rd.ctl+kZipCtlActive,active) || !active) {
        InterlockedExchange(&g_zipPub,0);
        AcquireSRWLockExclusive(&g_zipLock);
        if (g_zipRide.on && g_zipRide.ctl==rd.ctl && g_zipRide.startedAt==rd.startedAt) g_zipRide={};
        ReleaseSRWLockExclusive(&g_zipLock);
        return;
    }
    const float dl=Length(rd.line.d);
    if (!(dl>0.9f && dl<1.1f)) { InterlockedExchange(&g_zipPub,0); return; }
    const Vec3 z=Mul(rd.line.d,1.0f/dl);
    Vec3 p{};
    bool pOk=Read(rd.ctl+kZipCtlPoint,p) && Finite(p) && zipline::OffLine(p,rd.line.a,z)<=kZipPointOnLineM;
    if (pOk && !rd.pointFresh) pOk=Length(Sub(p,rd.p84Before))>1.0e-4f;
    const unsigned held=zipline::StillHolding(rd.mask,sq,sqOk,Config{}.gripOff);
    const unsigned let=rd.mask&~held;
    unsigned mask=held;
    Vec3 grab[2]={rd.grab[0],rd.grab[1]};
    float s[2]={rd.s[0],rd.s[1]};
    bool sSet[2]={rd.sSet[0],rd.sSet[1]};
    for (int i=0;i<2;++i) {
        if (let&(1u<<i)) sSet[i]=false;
        if ((mask&(1u<<i)) || !rising[i] || !frame.hand[i].tracked || !Finite(frame.hand[i].worldPos)) continue;
        Vec3 c{};
        const float d=zipline::GrabDistance(frame.hand[i].worldPos,rd.line,c);
        if (d<0.0f || d>zipline::kReachM) continue;
        mask|=1u<<i; grab[i]=c; sSet[i]=false;
    }
    if (pOk) for (int i=0;i<2;++i) if ((mask&(1u<<i)) && !sSet[i]) { s[i]=zipline::AlongCable(grab[i],p,z); sSet[i]=std::isfinite(s[i]); }
    ZipHandPub hp{};
    LONG pub=0;
    float F[9];
    if (pOk && zipline::CableFrame(z,F)) {
        for (int i=0;i<2;++i) {
            if (!(mask&(1u<<i)) || !sSet[i]) continue;
            const int rs=i==0?1:0;   // climbing hand 0 = LEFT = rig side 1
            Vec3 o{};
            if (zipline::HandOnCable(F,Add(p,Mul(z,s[i])),kZipHold[rs],hp.rot[rs],o)) { hp.pos[rs]=o; pub|=1L<<rs; }
        }
    }
    hp.at=now;
    const bool dropNow=rd.mask!=0 && mask==0 && !rd.dropWanted;
    bool cancelled=false;   // a hand gripped the cable again while the drop still waited on the game (its 0.7 s): ride on
    AcquireSRWLockExclusive(&g_zipLock);
    const bool same=g_zipRide.on && g_zipRide.ctl==rd.ctl && g_zipRide.startedAt==rd.startedAt;
    if (same) {
        g_zipRide.mask=mask; g_zipRide.pointFresh=rd.pointFresh || pOk;
        for (int i=0;i<2;++i) { g_zipRide.grab[i]=grab[i]; g_zipRide.s[i]=s[i]; g_zipRide.sSet[i]=sSet[i]; }
        if (dropNow) { g_zipRide.dropWanted=true; g_zipRide.dropAt=now; g_zipRide.dropTries=0; }
        else if (mask && g_zipRide.dropWanted) { g_zipRide.dropWanted=false; cancelled=true; }
        g_zipHand=hp;
    }
    ReleaseSRWLockExclusive(&g_zipLock);
    InterlockedExchange(&g_zipPub,same?pub:0);
    if (!same) return;
    if (dropNow && ZipLine())
        LOG("[CLIMBZIP] DROP requested - no hand holds the cable %llu ms into the ride -> the game's own drop%s",ms,
            g_zipDrop?"":" *** NOT AVAILABLE (+DD6530 refused at install) - riding on, crouch still drops ***");
    if (cancelled && ZipLine())
        LOG("[CLIMBZIP] DROP CANCELLED - a hand gripped the cable again before the game took the drop (%llu ms into the ride)",ms);
}

bool ProbeLedge(uintptr_t player, Vec3 headWorld, HandInput& h)
{
    InterlockedIncrement64(&g_diag.probes);
    if (ProbeStats* ps=PS()) ++ps->probes;   // the claimed-press counters (their CLIMBMISS line trimmed for 1.1)
    Vec3 forward=Sub(h.worldPos,headWorld); forward.y=0;
    const float len=Length(forward);
    if (!std::isfinite(len) || len<0.08f) return false;
    forward=Mul(forward,1.0f/len);
    for (int attempt=0;attempt<6;++attempt) {
        // The head-to-hand ray alone misses oblique facade corners. Keep contact range unchanged,
        // but also sample the two nearby approach directions at each front-face height.
        const int fan=attempt/2;
        const float angle=fan==0?0.0f:fan==1?0.55f:-0.55f;
        const float cs=std::cos(angle),sn=std::sin(angle);
        const Vec3 direction={forward.x*cs+forward.z*sn,0,-forward.x*sn+forward.z*cs};
        Vec3 centre=h.worldPos; centre.y-=(attempt&1)?0.18f:0.08f;
        LedgeCandidate c{}; c.poseSequence=h.poseSequence;
        if (!Cast(player,Sub(centre,Mul(direction,0.05f)),Add(centre,Mul(direction,0.20f)),c.front,kClimbRefuseFlags)) continue;
        InterlockedIncrement64(&g_diag.frontHits);
        if (ProbeStats* ps=PS()) ++ps->front;
        // Narrow ledge lips and bevels need different top offsets; every accepted top remains within
        // the same 15cm hand / 25cm local-edge limits. Distinct static meshes may form one real edge.
        for (int depth=0;depth<3;++depth) {
            const float inset=depth==0?0.06f:depth==1?0.025f:0.12f;
            Vec3 topFrom=Sub(c.front.point,Mul(c.front.normal,inset));
            topFrom.y=h.worldPos.y+0.12f;
            if (!Cast(player,topFrom,Add(topFrom,{0,-0.25f,0}),c.top,kClimbRefuseFlags)) continue;
            InterlockedIncrement64(&g_diag.topHits);
            if (ProbeStats* ps=PS()) ++ps->top;
            Vec3 anchor{};
            if (ValidateLedge(c,h,Config{},anchor)) {
                h.ledge=c; InterlockedIncrement64(&g_diag.ledges); return true;
            }
            if (ProbeStats* ps=PS()) ++ps->shapeRefused;
        }
    }
    return false;
}
bool ProbeNativeEdge(uintptr_t player,const NativeClimbSurface& surface,HandInput& h)
{
    if (!surface.valid) return false;
    LedgeCandidate c{}; c.nativeEdge=true; c.poseSequence=h.poseSequence;
    std::memcpy(&c.edgeFirst,surface.first,sizeof(c.edgeFirst));
    std::memcpy(&c.edgeSecond,surface.second,sizeof(c.edgeSecond));
    const Vec3 edge=Sub(c.edgeSecond,c.edgeFirst);
    const float length2=Dot(edge,edge);
    if (!Finite(h.worldPos) || !Finite(edge) || length2<0.0001f || length2>2500) return false;
    float t=Dot(Sub(h.worldPos,c.edgeFirst),edge)/length2;
    t=t<0?0:t>1?1:t;
    const Vec3 nearest=Add(c.edgeFirst,Mul(edge,t));
    if (ProbeStats* ps=PS()) {
        ++ps->nativeValid;
        const float d=Length(Sub(nearest,h.worldPos));
        if (std::isfinite(d) && (ps->nativeDist<0 || d<ps->nativeDist)) ps->nativeDist=d;
    }
    if (Length(Sub(nearest,h.worldPos))>Config{}.handReachM) { if (ProbeStats* ps=PS()) ++ps->nativeFar; return false; }   // C5
    Vec3 direction{}; std::memcpy(&direction,surface.normal,sizeof(direction));
    {   // trace 20261127_2130 W1: the game's normal points INTO the support (support = edge + normal x 0.05 below); out of the wall = -normal,
        // flattened. (The CLIMBWALL probe checked the sign against the body's side; trimmed for 1.1.)
        const Vec3 o={-direction.x,0.0f,-direction.z};
        const float ol=Length(o);
        c.wallOut=(std::isfinite(ol) && ol>0.2f) ? Mul(o,1.0f/ol) : Vec3{};
    }
    // Native retained-edge validation (BDBBA0) tests 5cm onto the support with an
    // 11cm downward ray. Apply that check at the hand's point on the accepted edge.
    // Thin roofs do not need to supply an additional near-vertical front face.
    const Vec3 support=Add(nearest,Mul(direction,0.05f));
    if (!Cast(player,Add(support,{0,0.10f,0}),Add(support,{0,-0.01f,0}),c.front,kClimbRefuseFlags)) {
        // trace 20261129_1050 C5: a miss, or a hit Cast refused as not static (its id / flags counted for the claimed press)
        if (ProbeStats* ps=PS()) {
            if (!c.front.hit) { ++ps->nativeSupportMiss; }
            else { ++ps->nativeSupportNotStatic; ps->lastNotStaticId=c.front.objectId; ps->lastNotStaticFlags=c.front.flags; }
        }
        return false;
    }
    Vec3 anchor{};
    // C5: counted as the native path's own shape refusal; shapeRefused now counts only our own ray probe (ProbeLedge)
    if (!ValidateLedge(c,h,Config{},anchor)) { if (ProbeStats* ps=PS()) ++ps->nativeShape; return false; }
    h.ledge=c;
    InterlockedIncrement64(&g_diag.nativeContacts);
    return true;
}
bool NativeEdgeNearBar(const NativeClimbSurface& surface,Vec3 point)
{
    if (!surface.valid) { return false; }
    const Vec3 a{surface.first[0],0,surface.first[2]}, b{surface.second[0],0,surface.second[2]};
    const Vec3 horizontal{point.x,0,point.z};
    const Vec3 edge=Sub(b,a);
    const float length2=Dot(edge,edge);
    if (!std::isfinite(length2) || length2<0.0001f) { return false; }
    const float along=Dot(Sub(horizontal,a),edge)/length2;
    const Vec3 closest=Add(a,Mul(edge,std::clamp(along,0.0f,1.0f)));
    return Length(Sub(horizontal,closest))<0.45f &&
        std::fabs(point.y-0.5f*(surface.first[1]+surface.second[1]))<1.4f;
}

bool ProbeNarrowBar(uintptr_t player,Vec3 headWorld,const NativeClimbSurface& surface,HandInput& h)
{
    Vec3 direction=Sub(h.worldPos,headWorld); direction.y=0;
    const float length=Length(direction);
    if (!std::isfinite(length) || length<0.08f) { return false; }
    direction=Mul(direction,1.0f/length);
    for (const float lift : {0.0f,0.04f,-0.04f}) {
        const Vec3 centre=Add(h.worldPos,{0,lift,0});
        LedgeCandidate candidate{};
        if (!Cast(player,Sub(centre,Mul(direction,0.05f)),Add(centre,Mul(direction,0.18f)),candidate.front,kClimbRefuseFlags)) { continue; }
        if (ProbeStats* ps=PS()) ++ps->barFront;
        candidate.narrowBar=true;
        candidate.poseSequence=h.poseSequence;
        Vec3 anchor{};
        if (!ValidateLedge(candidate,h,Config{},anchor)) { continue; }
        const Vec3 normal=candidate.front.normal;
        const Vec3 across={-normal.z,0,normal.x};
        auto faceAt=[&](Vec3 offset,RayHit& hit) {
            const Vec3 point=Add(anchor,offset);
            return Cast(player,Add(point,Mul(normal,0.08f)),Sub(point,Mul(normal,0.07f)),hit,kClimbRefuseFlags);
        };
        for (const Vec3 side : {Vec3{0,1,0},across}) {
            RayHit firstGap{},secondGap{};
            faceAt(Mul(side,0.074f),firstGap);
            faceAt(Mul(side,-0.074f),secondGap);
            if (firstGap.hit || secondGap.hit) { continue; }
            // A lone narrow collision face needs the game's nearby edge. A parallel face
            // candidate on the same static mesh identifies a grille even when the current
            // head-height native ledge probe has moved on to a different floor.
            bool supported=NativeEdgeNearBar(surface,anchor);
            for (const float spacing : {0.16f,-0.16f,0.28f,-0.28f}) {
                if (supported) { break; }
                RayHit neighbor{};
                supported=faceAt(Mul(side,spacing),neighbor) && neighbor.objectId==candidate.front.objectId &&
                    Dot(neighbor.normal,normal)>0.65f;
            }
            if (supported) { h.ledge=candidate; return true; }
        }
    }
    return false;
}

// trace 20261129_1050 C6 (climbing item 1): a lip ABOVE the hand (ledge_search_logic.h). Only for a claimed press (h.canAcquire) -
// ProbeContact also runs on the 33 ms free-hand poll, which must not pay for it. COST: at most 12 face + 3 sight + 9 top + 2 room +
// 1 refine Cast segments, only when the native, ledge and bar probes all missed.
// [PROBE: CLIMBABOVE] gate=climbing_enable  site=HEADSET  log-only=no
bool ProbeAboveHand(uintptr_t player,Vec3 headWorld,HandInput& h)
{
    Vec3 forward=Sub(h.worldPos,headWorld); forward.y=0;
    const float len=Length(forward);
    if (!std::isfinite(len) || len<0.08f) return false;
    forward=Mul(forward,1.0f/len);
    auto cast=[player](Vec3 from,Vec3 to,RayHit& hit) { return Cast(player,from,to,hit,kClimbRefuseFlags); };
    LedgeCandidate c{};
    const AboveResult r=FindLedgeAboveHand(headWorld,h.worldPos,forward,h.poseSequence,cast,c);
    ProbeStats* ps=PS();
    if (r!=AboveResult::Ok) {
        if (ps) {
            if (r==AboveResult::NoFace) ++ps->aboveNoFace;
            else if (r==AboveResult::NoSight) ++ps->aboveNoSight;
            else if (r==AboveResult::NoTop) ++ps->aboveNoTop;
            else if (r==AboveResult::NoRoom) ++ps->aboveNoRoom;
            else ++ps->aboveNoRefine;
        }
        return false;
    }
    Vec3 anchor{};
    if (!ValidateLedge(c,h,Config{},anchor)) { if (ps) ++ps->aboveShape; return false; }
    if (ps) ++ps->aboveOk;
    h.ledge=c;
    return true;
}

// ===== THE GAME's CLIMBABLE CATEGORY + THE HOP BAND (trace docs/traces/20261204_1620_climb_category_hopband.md; Jay: "Build A/B" ->
// "Go with the hop band, 0.81"; ENGINE_ARCHITECTURE traversal §17). Two acquisition rules for the ledge-type probes (not poles / ladders):
// (B) an edge <= 0.81 m above the feet (the game's GetSimPos) is never a hold - the game hops onto it (MIN_LEDGE_JUMP_ON_HEIGHT, §10g) and
//     never hangs from it (SelectGrabType +D0AF40 -> FromTop, GetBestClimbingType +D16F50).
// (A) a surface our own ray found on a simple (static) object must pass the game's ledge tracer test on its TYPE record:
//     (+132 & 0xFFC24307) && (+136 & 0x20) (engine +502EE0; the tracer's call gamedll +BDAEFB) - CSimpleObjects slots 16 / 23 / 24
//     (ida/cfl6). Only when the hit id lies inside the instance array (+600, 56-byte records); else NO test (today's), counted.
// A refused candidate is CLEARED: the hold logic acquires from h.ledge on ValidateLedge alone (climbing_logic.h:616-618).
// [LOADBEARING: climb_hop_band] without (B) a waist-height table edge is a hold you can launch from (Jay, the slums).
// [LOADBEARING: climb_category] without (A) our probes grab objects the game's own climbing cannot see (SMALL / TINY groups and the rest
//      outside 0xFFC24307).
// COST: per call one GetSimPos virtual call; per found candidate one ValidateLedge, and for our-ray candidates up to 2 x (two exports +
// three vfunc calls) under SEH. Game update thread only.
constexpr float kHopBandM = 0.81f;
constexpr unsigned kLedgeTraceMask = 0xFFC24307u, kLedgeTraceGroup = 0x20u;
constexpr uintptr_t kSoInstancesOff = 600, kSoInstanceStride = 56, kSoInstanceSpan = kSoInstanceStride * 0x400000;
using CatLevelFn = void*(__fastcall*)(const void*);
using CatSimpleFn = void*(__fastcall*)(void*);
using CatIndexFn = int(__fastcall*)(void*, const uint64_t*);
using CatCountFn = unsigned(__fastcall*)(void*);
using CatWordFn = unsigned(__fastcall*)(void*, unsigned);
using CatNameFn = const char*(__fastcall*)(void*, unsigned);
CatLevelFn g_catLevel = nullptr;
CatSimpleFn g_catSimple = nullptr;
int g_catState = 0;          // 0 not tried, 1 resolved, -1 refused (named once)
unsigned g_catLines = 0;     // [CLIMBCAT] refusal lines (first 40)
bool CatResolve()
{
    if (g_catState) return g_catState > 0;
    const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    g_catLevel = en ? reinterpret_cast<CatLevelFn>(GetProcAddress(en, "?GetLevel@IGSObject@@QEBAPEAVILevel@@XZ")) : nullptr;
    g_catSimple = en ? reinterpret_cast<CatSimpleFn>(GetProcAddress(en, "?GetSimpleObjects@ILevel@@QEAAPEAVISimpleObjects@@XZ")) : nullptr;
    g_catState = (g_catLevel && g_catSimple) ? 1 : -1;
    // [PROBE: CLIMBCAT] gate=climbing_enable  site=HEADSET  log-only=yes
    LOG("[CLIMBCAT] %s - the game's climbable category test (IGSObject::GetLevel %p, ILevel::GetSimpleObjects %p) and the %.2f m hop band "
        "on the ledge-type probes", g_catState > 0 ? "READY" : "REFUSED (an export did not resolve: the category test is OFF, the hop band "
        "still acts)", reinterpret_cast<void*>(g_catLevel), reinterpret_cast<void*>(g_catSimple), kHopBandM);
    return g_catState > 0;
}
// 1 = passes the game's test, 0 = the game's test refuses it, -1 = not provably a simple-object instance (no test). coll / grp / name
// are filled when a type index was read.
int CatTest(uintptr_t player, uint64_t id, unsigned& coll, unsigned& grp, const char*& name)
{
    coll = grp = 0; name = "";
    if (!id || !CatResolve()) return -1;
    __try {
        void* level = g_catLevel(reinterpret_cast<const void*>(player + 40));
        void* so = level ? g_catSimple(level) : nullptr;
        if (!so) return -1;
        const uintptr_t base = *reinterpret_cast<const uintptr_t*>(reinterpret_cast<uintptr_t>(so) + kSoInstancesOff);
        if (!base || id < base || id - base >= kSoInstanceSpan || (id - base) % kSoInstanceStride != 0) return -1;
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(so);
        const unsigned count = reinterpret_cast<CatCountFn>(*reinterpret_cast<const uintptr_t*>(vt + 0x78))(so);
        const int type = reinterpret_cast<CatIndexFn>(*reinterpret_cast<const uintptr_t*>(vt + 0x80))(so, &id);
        if (type < 0 || static_cast<unsigned>(type) >= count) return -1;
        coll = reinterpret_cast<CatWordFn>(*reinterpret_cast<const uintptr_t*>(vt + 0xB8))(so, static_cast<unsigned>(type));
        grp = reinterpret_cast<CatWordFn>(*reinterpret_cast<const uintptr_t*>(vt + 0xC0))(so, static_cast<unsigned>(type));
        const char* n = reinterpret_cast<CatNameFn>(*reinterpret_cast<const uintptr_t*>(vt + 0x88))(so, static_cast<unsigned>(type));
        name = n ? n : "";
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
    return ((coll & kLedgeTraceMask) != 0 && (grp & kLedgeTraceGroup) != 0) ? 1 : 0;
}
// [PROBE: CLIMBCAT] gate=climbing_enable  site=HEADSET  log-only=yes
void CatLine(const char* rule, const char* probe, uint64_t id, unsigned coll, unsigned grp, const char* name, float aboveFeet)
{
    if (!PS() || ++g_catLines > 40) return;   // a CLAIMED press only (the 33 ms free-hand poll would spend the lines on passing hands)
    LOG("[CLIMBCAT] REFUSED #%u by the %s (%s probe) | edge %.2f m above the feet (hop band %.2f) | surface %llu: %s, type words +132 0x%08X "
        "(mask 0x%08X) +136 0x%08X (group 0x%X)", g_catLines, rule, probe, aboveFeet, kHopBandM, static_cast<unsigned long long>(id),
        name && *name ? name : "(no name read)", coll, kLedgeTraceMask, grp, kLedgeTraceGroup);
}
// The two rules on the candidate a probe just put in h.ledge. true = keep it; false = refused and CLEARED.
// test vest-25: the wall grip (ClimbWallGrip above) - one short ray from just behind the hand to 0.15 m past it, in three directions
// and at three heights; the first static steep surface is the hold (a narrow-bar candidate without the bar's clearance test).
// COST: at most 9 Cast segments, only on a claimed press that no other probe took.
unsigned g_wallLines = 0;
unsigned g_climbPropYields = 0;   // test 31: [CLIMB] PROP YIELDS lines
int g_wallHand = -1;   // test 29: the climbing hand being probed (0 = LEFT), set around ProbeContact in the hand loop
unsigned g_wallPropLines = 0;
bool ProbeWall(uintptr_t player,Vec3 headWorld,HandInput& h)
{
    if (!ClimbWallGrip) return false;
    // test 29 (PROPS, Jay test 28d: "squeezing a crate gave a climbing grip"): a hand on a movable prop leaves it to the prop grab.
    // The physics plugin's hand index is 0 = RIGHT, climbing's 0 = LEFT. false when the plugin is off.
    if (g_wallHand >= 0 && HeavyPropHandOnProp(1 - g_wallHand)) {
        if (g_wallPropLines < 40) {
            ++g_wallPropLines;
            LOG("[CLIMB] WALL grip YIELDS - the %s hand is on a movable prop (the prop grab takes the squeeze)", g_wallHand == 0 ? "LEFT" : "RIGHT");
        }
        return false;
    }
    Vec3 fwd=Sub(h.worldPos,headWorld); fwd.y=0;
    const float length=Length(fwd);
    if (!std::isfinite(length) || length<0.05f) return false;
    fwd=Mul(fwd,1.0f/length);
    const float c60=0.5f, s60=0.8660254f;
    const Vec3 dirs[3]={fwd,{fwd.x*c60-fwd.z*s60,0,fwd.x*s60+fwd.z*c60},{fwd.x*c60+fwd.z*s60,0,-fwd.x*s60+fwd.z*c60}};
    for (const Vec3& d : dirs) {
        for (const float lift : {0.0f,0.05f,-0.05f}) {
            const Vec3 centre=Add(h.worldPos,{0,lift,0});
            LedgeCandidate candidate{};
            if (!Cast(player,Sub(centre,Mul(d,0.05f)),Add(centre,Mul(d,0.15f)),candidate.front,kClimbRefuseFlags)) continue;
            candidate.narrowBar=true;
            candidate.poseSequence=h.poseSequence;
            Vec3 anchor{};
            if (!ValidateLedge(candidate,h,Config{},anchor)) continue;
            h.ledge=candidate;
            if (g_wallLines<60) {
                ++g_wallLines;
                LOG("[CLIMB] WALL grip: the hand holds a steep static surface %.2f m away (normal %.2f %.2f %.2f, object %llu)",
                    Length(Sub(anchor,h.worldPos)),candidate.front.normal.x,candidate.front.normal.y,candidate.front.normal.z,
                    static_cast<unsigned long long>(candidate.front.objectId));
            }
            return true;
        }
    }
    return false;
}
bool KeepCandidate(uintptr_t player, HandInput& h, const char* probe, bool ourRay, bool haveFeet, float feetY)
{
    Vec3 anchor{};
    if (!ValidateLedge(h.ledge, h, Config{}, anchor)) return true;   // not acquirable anyway - unchanged
    const float above = haveFeet ? anchor.y - feetY : NAN;
    if (haveFeet && std::isfinite(above) && above <= kHopBandM) {
        if (ProbeStats* ps = PS()) ++ps->hopRefused;
        CatLine("hop band", probe, h.ledge.front.objectId, 0, 0, "", above);
        h.ledge = LedgeCandidate{};
        return false;
    }
    if (ourRay) {
        for (const uint64_t id : { h.ledge.front.objectId, h.ledge.top.objectId }) {
            unsigned coll = 0, grp = 0; const char* name = "";
            const int r = CatTest(player, id, coll, grp, name);
            ProbeStats* ps = PS();
            if (r < 0) { if (ps && id) ++ps->catNoInstance; continue; }
            if (r == 1) { if (ps) ++ps->catPassed; continue; }
            if (ps) ++ps->catRefused;
            CatLine("game's category test", probe, id, coll, grp, name, above);
            h.ledge = LedgeCandidate{};
            return false;
        }
    }
    return true;
}
bool ProbeContact(uintptr_t player,Vec3 headWorld,const NativeClimbSurface& surface,HandInput& h)
{
    Vec3 feet{};
    const bool haveFeet = MpVec3(player, 78, feet);   // the game's GetSimPos (slot 78 = +624) - RUN CL3
    return (ProbeNativeEdge(player,surface,h) && KeepCandidate(player,h,"native edge",false,haveFeet,feet.y)) ||
        (ProbeLedge(player,headWorld,h) && KeepCandidate(player,h,"ledge",true,haveFeet,feet.y)) ||
        (h.canAcquire && ProbeNarrowBar(player,headWorld,surface,h) && KeepCandidate(player,h,"narrow bar",true,haveFeet,feet.y)) ||
        (h.canAcquire && ProbeAboveHand(player,headWorld,h) && KeepCandidate(player,h,"above hand",true,haveFeet,feet.y)) ||   // C6
        ProbePole(player,h) ||   // trace 20261129_2140: a pipe / pole / ladder surface - last, so a real ledge is taken first
        ProbeLadder(player,h) ||   // trace 20261129_2230: a rung ladder by the game's own target's box (no collider needed)
        (h.canAcquire && ProbeWall(player,headWorld,h) && KeepCandidate(player,h,"wall",false,haveFeet,feet.y));   // test vest-25
}
// test 51 (Jay: "a slight magnetic effect"): in the air, a hand that closes just short of a leap point (leapassist.h) searches from up to 0.30 m nearer
// to it. The contact found is an ordinary one and passes the swept catch's own rules (climbing_logic.h ValidateLedge).
bool ProbeLeapContact(uintptr_t player,Vec3 headWorld,const NativeClimbSurface& surface,HandInput& h,const HandHistory& old)
{
    if (!h.acquirePress || old.player!=player || !old.sequence || old.sequence>=h.poseSequence) return false;
    const float hand[3]={h.worldPos.x,h.worldPos.y,h.worldPos.z};
    for (int step=0;step<3;++step) {
        float p[3];
        if (!LeapHandPoint(player,hand,step,p)) return false;
        HandInput query=h;
        query.worldPos={p[0],p[1],p[2]};
        if (!ProbeContact(player,headWorld,surface,query)) continue;
        query.ledge.swept=true; query.ledge.queryHand=query.worldPos;
        query.ledge.sweepFromSequence=old.sequence; query.ledge.queryAtS=h.sampledAtS;
        Vec3 anchor{};
        if (!ValidateLedge(query.ledge,h,Config{},anchor)) continue;
        h.ledge=query.ledge;
        static unsigned lines=0;
        if (lines++<60) LOG("[LEAP] HAND - a leap point caught from %.2f m away (step %d)",Length(Sub(anchor,h.worldPos)),step);
        return true;
    }
    return false;
}
bool ProbeSweptContact(uintptr_t player,Vec3 headWorld,const NativeClimbSurface& surface,
    HandInput& h,const HandHistory& old,uint64_t epoch,LONG cancellation,ULONGLONG pressedAt,bool descending=false)
{
    const double currentMs=h.sampledAtS*1000.0;
    // Pad polling and tracking publish independently. During a body drop,
    // permit one nearby pose of skew, and still require a current grip token.
    const auto earliestPress=descending && pressedAt>16?pressedAt-16:pressedAt;
    if (!h.acquirePress || !pressedAt || old.player!=player || old.epoch!=epoch || old.cancellation!=cancellation ||
        !old.sequence || old.sequence>=h.poseSequence || !old.receipt || !std::isfinite(currentMs) ||
        currentMs<=static_cast<double>(old.receipt) || currentMs-old.receipt>50.0 ||
        currentMs<=static_cast<double>(earliestPress) || !Finite(old.world) || !Finite(old.head) ||
        !Finite(old.tracking) || Length(Sub(h.worldPos,old.world))>0.35f) return false;
    const double durationMs=currentMs-old.receipt;
    const float worldTravel=Length(Sub(h.worldPos,old.world));
    if (worldTravel<0.04f) return false; // No duplicate geometry work for a stationary held squeeze.
    const float trackingTravel=Length(Sub(h.trackingPos,old.tracking));
    if (!std::isfinite(trackingTravel) || trackingTravel>0.35f || trackingTravel>12.0f*durationMs*0.001f) return false;
    const double earliestMs=static_cast<double>(earliestPress)>old.receipt?static_cast<double>(earliestPress):static_cast<double>(old.receipt);
    const float firstT=static_cast<float>((earliestMs-old.receipt)/durationMs);
    // At most four extra positions, only during a claimed grip intent. Metadata
    // retains the historical contact; the initial motor reference is today's pose.
    const int samples=worldTravel<0.10f?1:worldTravel<0.20f?2:worldTravel<0.30f?3:4;
    for (int sample=1;sample<=samples;++sample) {
        const float t=1.0f-(1.0f-firstT)*static_cast<float>(sample)/static_cast<float>(samples);
        HandInput query=h;
        query.worldPos=Add(old.world,Mul(Sub(h.worldPos,old.world),t));
        const Vec3 queryHead=Add(old.head,Mul(Sub(headWorld,old.head),t));
        if (!ProbeContact(player,queryHead,surface,query)) continue;
        query.ledge.swept=true; query.ledge.queryHand=query.worldPos;
        query.ledge.sweepFromSequence=old.sequence;
        query.ledge.queryAtS=(old.receipt+durationMs*t)*0.001;
        Vec3 anchor{};
        if (!ValidateLedge(query.ledge,h,Config{},anchor)) continue;
        h.ledge=query.ledge; InterlockedIncrement64(&g_diag.sweptContacts); return true;
    }
    return false;
}
bool Revalidate(uintptr_t player, const LedgeCandidate& c)
{
    if (c.pole) return PoleStillThere(c);   // trace 20261129_2140
    RayHit front{},top{};
    // Replay the exact successful world-space queries. Replacing them with 8cm normal rays can hit
    // another triangle/material at a bevel or seam even though the original contact is unchanged.
    return c.front.objectId && Cast(player,c.front.rayFrom,c.front.rayTo,front,kClimbRefuseFlags) && SameContact(c.front,front) &&
        (c.nativeEdge || c.narrowBar || (c.top.objectId && Cast(player,c.top.rayFrom,c.top.rayTo,top,kClimbRefuseFlags) &&
         SameContact(c.top,top)));
}

bool MantleTargetMatches(const NativeClimbSurface& surface,Vec3 anchor)
{
    if (!surface.valid || !Finite(anchor)) return false;
    Vec3 a{},b{};
    std::memcpy(&a,surface.first,sizeof(a)); std::memcpy(&b,surface.second,sizeof(b));
    const Vec3 d=Sub(b,a); const float length2=Dot(d,d);
    if (!Finite(a) || !Finite(b) || !std::isfinite(length2) || length2<0.0001f) return false;
    // trace 20261127_1545: the aim centres the game's record on the body line, so a hand off to one side may sit past the segment's
    // end on the SAME edge - allow up to 0.5 m past either end (distance to the extended line still <= 0.15).
    const float extend=0.5f/std::sqrt(length2);
    float t=Dot(Sub(anchor,a),d)/length2; t=t<-extend?-extend:t>1+extend?1+extend:t;
    return Length(Sub(anchor,Add(a,Mul(d,t))))<=0.15f;
}
mantle::Input MeasureMantlePull(const HandInput& h,Vec3 headWorld,Vec3 anchor,float bodyY,
    const NativeClimbSurface& surface,int hand)
{
    const auto& start=g_pullStart[hand];
    mantle::Input input{};
    input.hand=hand;
    input.bodyRiseM=bodyY-start.bodyY;
    input.pullDownM=start.trackingY-h.trackingPos.y;
    input.handBelowHeadM=headWorld.y-h.worldPos.y;
    input.headAboveEdgeM=headWorld.y-anchor.y;
    input.targetMatches=MantleTargetMatches(surface,anchor);
    return input;
}
void EndMantle(const char* reason,bool recover,const Frame& frame)
{
    LOG("[CLIMB] mantle %s request=%llu recover=%d",reason,g_mantle.request,recover);
    AcquireSRWLockExclusive(&g_commandLock);
    g_command.mantleRequest=g_command.mantleAcknowledged=0;
    g_command.mantlePulseAt=g_command.mantleCheckedAt=g_command.mantleDeliveredAt=0;
    g_command.aimValid=false;
    InterlockedExchange(&g_mantleInput,0);
    ReleaseSRWLockExclusive(&g_commandLock);
    g_mantle={}; g_mantleGate.Cancel(); g_logic.velocity={};
    g_cu={};   // trace 20261129_1945: a climb-up never outlives the holds / request it ran on
    for (int i=0;i<2;++i) {
        auto& held=g_logic.hold[i];
        if (!recover) { held={}; g_logic.requireOpen[i]=true; g_pullStart[i]={}; }
        else if (held.active) {
            // A rejected native request cannot replay hand motion accumulated while waiting.
            held.lastTracking=frame.hand[i].trackingPos; held.poseSequence=frame.hand[i].poseSequence;
            held.poseTimeNs=frame.hand[i].poseTimeNs; held.sampledAtS=frame.hand[i].sampledAtS;
        }
    }
    if (!recover) { g_logic.activeHand=-1; g_cuNative={}; }
    else if (g_cuNative.on) climbup::NativeDeclined(g_cuNative,GetTickCount64());
}
void StartMantle(const Native& n,const Frame& frame,const Out& out,const mantle::Input& input,LONG cancellation,ULONGLONG now)
{
    const int hand=input.hand;
    g_mantle={n.player,n.full,n.body,frame.spaceEpoch,++g_nextMantle,cancellation,now,0,hand,out.anchor[hand]};
    AcquireSRWLockExclusive(&g_commandLock);
    // Stop producing physical movement first. Only the owning physics callback may
    // acknowledge this request after restoring its prior gravity lease.
    g_command={}; g_command.player=n.player; g_command.full=n.full; g_command.body=n.body;
    g_command.receipt=now; g_command.cancellation=cancellation;
    g_command.mantleEpoch=frame.spaceEpoch;
    g_command.aim=g_mantle.anchor; g_command.aimValid=cancellation==g_cancel && Finite(g_mantle.anchor); g_command.aimAt=now;
    g_command.aimEdge=(hand>=0 && hand<2)?out.edgeDir[hand]:Vec3{};
    if (cancellation==g_cancel) {
        g_command.mantleRequest=g_mantle.request; g_command.mantleCheckedAt=now;
        InterlockedExchange(&g_mantleInput,static_cast<LONG>(out.heldMask));
    }
    InterlockedExchange(&g_active,0);
    ReleaseSRWLockExclusive(&g_commandLock);
    LOG("[CLIMB] mantle requested hand=%d id=%llu rise=%.3f pull=%.3f hand-below-head=%.3f head-above-edge=%.3f",
        hand,g_mantle.request,input.bodyRiseM,input.pullDownM,input.handBelowHeadM,input.headAboveEdgeM);
}

// trace 20261129_1945 (from item 2c, trace 20261129_1115 D4): the game's own fall-height reset, OUR gamedll +BD9CE0
// (corpus_ours/gamedll/00BD9CE0: PlayerDI +4648 / +4652 = the feet y from vfunc +624; ENGINE_ARCH §11d) - called at every hold
// acquisition so a landing counts from the hold, as after the game's own grab. Byte-checked once; a mismatch or fault refuses it for the
// session, named once. Game thread.
// [PROBE: CLIMBUP] gate=climbing_enable  site=HEADSET  log-only=no
bool ResetFallHeight(uintptr_t player)
{
    static int state=0;   // 0 unchecked, 1 ok, -1 refused
    static const unsigned char kBytes[]={0x40,0x53,0x48,0x83,0xEC,0x30,0x48,0x8B,0x01,0x48,0x8D,0x54,0x24,0x20,0x48,0x8B,0xD9,
        0xFF,0x90,0x70,0x02,0x00,0x00};
    if (state<0 || !player) return false;
    const uintptr_t game=reinterpret_cast<uintptr_t>(GetModuleHandleA("gamedll_x64_rwdi.dll"));
    if (!game) return false;
    using Fn=void(__fastcall*)(uintptr_t);
    const uintptr_t at=game+::dlvr::buildrva::Gd(0xBD9CE0);   // trace 20261221_1053: the loaded build's (EGL +BD9180, the 23 bytes equal)
    const auto fn=reinterpret_cast<Fn>(at);
    if (state==0) {
        bool same=false;
        __try { same=std::memcmp(reinterpret_cast<const void*>(at),kBytes,sizeof(kBytes))==0; }
        __except(EXCEPTION_EXECUTE_HANDLER) { same=false; }
        if (!same) {
            state=-1;
            LOG("[CLIMBUP] fall-height reset REFUSED - gamedll+BD9CE0 does not hold the expected 23 bytes (not the build it was read "
                "from); landings after a hold count from the last time the feet left the ground, as before");
            return false;
        }
        state=1;
        LOG("[CLIMBUP] fall-height reset READY - gamedll+BD9CE0 byte-checked (23 bytes); called at every hold acquisition");
    }
    __try { fn(player); }
    __except(EXCEPTION_EXECUTE_HANDLER) {
        state=-1;
        LOG("[CLIMBUP] fall-height reset REFUSED - the call faulted; not called again this session");
        return false;
    }
    return true;
}
// The standing column over a point (the crouch tail after a crouched climb-up). True = room to stand.
bool StandRoomOver(uintptr_t player,Vec3 feet)
{
    auto cast=[player](Vec3 a,Vec3 b,RayHit& h){ return Cast(player,a,b,h); };
    RayHit hit{};
    Vec3 to=feet; to.y+=climbup::kStandRoomM;
    Vec3 from=feet; from.y+=climbup::kRoomFromM;
    return !CastChain(from,to,cast,hit);
}

// trace 20261127_1630: the swing's open side, by rays, once per hold (the first blocked pull). For each side s of the held edge:
// P = the edge-line point + s x 0.55 m, at the body centre + 0.6 m (0.33 m under the 0.93 m-radius body's top); a sideways chain body ->
// P must hit nothing static (P is not behind a wall) and an upward chain P -> 0.3 m above the edge must hit nothing (open sky over P).
// Exactly one side passing = the open side; none or both = no swing. Chains of Cast, which refuses rays over 0.251 m.
struct OpenSideState { uint64_t holdOrder=0; bool tried=false, valid=false; Vec3 dir{}; } g_open[2];
bool ChainHit(uintptr_t player,Vec3 a,Vec3 b)
{
    const Vec3 d=Sub(b,a); const float len=Length(d);
    if (!Finite(d) || !std::isfinite(len) || len<0.001f) return false;
    const int steps=static_cast<int>(std::ceil(len/0.24f));
    for (int i=0;i<steps;++i) {
        RayHit hit{};
        if (Cast(player,Add(a,Mul(d,static_cast<float>(i)/steps)),Add(a,Mul(d,static_cast<float>(i+1)/steps)),hit)) return true;
    }
    return false;
}
void OpenSide(uintptr_t player,int hand,const Hold& hold,Vec3 body)
{
    auto& o=g_open[hand];
    o.tried=true; o.valid=false; o.dir={}; o.holdOrder=hold.order;
    const Vec3 n{-hold.edgeDir.z,0,hold.edgeDir.x};
    const float y=body.y+0.6f;
    bool pass[2]{}, sideHit[2]{}, upHit[2]{};
    for (int k=0;k<2;++k) {
        const float s=k?-1.0f:1.0f;
        const Vec3 p{hold.anchor.x+n.x*0.55f*s,y,hold.anchor.z+n.z*0.55f*s};
        sideHit[k]=ChainHit(player,{body.x,y,body.z},p);
        upHit[k]=ChainHit(player,p,{p.x,hold.anchor.y+0.3f,p.z});
        pass[k]=!sideHit[k] && !upHit[k];
    }
    if (pass[0]!=pass[1]) { o.valid=true; o.dir=Mul(n,pass[0]?1.0f:-1.0f); }
}

void Publish(const Out& out, const Native& n, ULONGLONG receipt, LONG cancellation,uint64_t poseSequence)
{
    AcquireSRWLockExclusive(&g_commandLock);
    if (g_command.player!=n.player || g_command.body!=n.body || g_command.cancellation!=cancellation) g_command.budget={};
    g_command.player=n.player; g_command.full=n.full; g_command.body=n.body;
    const unsigned mask=cancellation==g_cancel?out.heldMask:0;
    g_command.mask=mask;
    g_command.anchor[0]=out.anchor[0]; g_command.anchor[1]=out.anchor[1];
    for (int i=0;i<2;++i) g_command.draw[i]=Add(out.anchor[i],g_drawOff[i]);   // trace 20261130_1120
    // trace 20261130_1300: the game ladder grip - the hand origin rides the drawn point (a slide carries it), the rotation is fixed
    unsigned handMask=0;
    for (int i=0;i<2;++i) {
        if (!(mask&(1u<<i)) || !g_ladderHand[i].on) continue;
        handMask|=1u<<i;
        g_command.handPos[i]=Add(g_command.draw[i],g_ladderHand[i].off);
        for (int k=0;k<9;++k) g_command.handRot[i][k]=g_ladderHand[i].rot[k];
    }
    g_command.handMask=handMask;
    InterlockedExchange(&g_ladderPub,static_cast<LONG>(handMask));
    PublishMotionBudget(g_command.budget,mask?out.activeHand:-1,poseSequence,out.desiredVelocity,out.motionDtS);
    // trace 20261129_2000 F2: a climb-up lift is held as a velocity for every physics step until the next publish.
    g_command.lift=mask && out.lifting && Finite(out.desiredVelocity);
    g_command.liftVel=g_command.lift?out.desiredVelocity:Vec3{};
    // trace 20261201_1900 L2: the budget now ADDS each pose - a lift pose's displacement must not pile up and spill into the pull after it
    // (owner / sequence kept, so a duplicate publish stays a no-op).
    if (g_command.lift) g_command.budget.remaining={};
    g_command.aimValid=mask && out.activeHand>=0 && out.activeHand<2 && Finite(out.anchor[out.activeHand>=0?out.activeHand:0]);
    if (g_command.aimValid) { g_command.aim=out.anchor[out.activeHand]; g_command.aimEdge=out.edgeDir[out.activeHand]; g_command.aimAt=receipt; }
    g_command.receipt=receipt; g_command.cancellation=cancellation;
    g_targetFull=n.full;
    InterlockedExchange(&g_active,static_cast<LONG>(mask));
    ReleaseSRWLockExclusive(&g_commandLock);
}
void DropBudget()
{
    AcquireSRWLockExclusive(&g_commandLock);
    g_command.budget={};
    g_command.lift=false; g_command.liftVel={};   // trace 20261129_2000 F2
    ReleaseSRWLockExclusive(&g_commandLock);
}
void MotorFailure(const char* reason)
{
    if (!InterlockedExchange(&g_motorFault,1)) LOG("[CLIMB] MOTOR REFUSED: %s; no more climbing motor writes this launch",reason);
    ClimbCancel("motor failure");
}
bool OwnedBody(uintptr_t full, uintptr_t body)
{
    uintptr_t vt=0,current=0;
    return full && body && g_walkVt && Read(full,vt) && vt==g_walkVt && Read(full+0x710,current) && current==body;   // g_walkVt: Resolve
}
bool GravityMatches(uintptr_t body,int enabled)
{
    unsigned char flags=0;
    return Read(body+0x38,flags) && ((flags&8)==0)==(enabled!=0);
}
} // namespace

void ClimbPublishHead(const XrPosef& pose,XrTime time,XrSpace space,bool allowed)
{
    // Compatibility only: interaction tracking is published atomically by controllers now. An app-space
    // handle can change for routine roomscale compensation without changing the physical tracking origin.
    (void)pose; (void)time; (void)space;
    if (!allowed) ClimbCancel("head publish not allowed");
}

bool ClimbReadHead(XrPosef& pose,XrTime& displayTime,XrSpace& appSpace,unsigned long long& receiptMs,bool& allowed)
{
    const HeadSample h=Head();
    pose=h.pose; displayTime=h.time; appSpace=h.space; receiptMs=h.receipt; allowed=h.allowed;
    return h.time>0 && h.space!=XR_NULL_HANDLE && h.receipt!=0;
}
bool ClimbNativeBuildSupported() { return Resolve(); }

// trace 20261202_1330 (grapple_rope_swing's momentum hand-off): the climbing launch's own route - PlayerDI+2976 checked as MoveController
// (by RTTI once, :2534-2540's rule), then the game's ForceLogicJump +D4D330 with the launch's height rule (:2532-2533) - for a caller
// outside climbing. Touches NOTHING of climbing's own launch state (g_flight / g_air / air control). Game thread. false + why.
bool ClimbLaunchVelocity(uintptr_t player, const float v[3], const char** why)
{
    *why="ok";
    if (!player || !v || !std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2])) { *why="no player / a non-finite velocity"; return false; }
    if (!Resolve()) { *why="not an exact verified Steam or Epic build (climbing's SHA guard)"; return false; }
    uintptr_t move=0, mvt=0;
    if (!Read(player+2976,move) || !move || !Read(move,mvt) || !mvt) { *why="PlayerDI+2976 unreadable"; return false; }
    if (mvt!=g_moveVtable) {
        char name[96]{};
        if (RttiClassNameOf(move,name,sizeof(name)) && std::strcmp(name,"MoveController")==0) g_moveVtable=mvt;
    }
    if (mvt!=g_moveVtable) { *why="PlayerDI+2976 is not MoveController"; return false; }
    float height=v[1]>0 ? (v[1]*v[1])/(2.0f*9.8f) : 0.0f;
    if (height>2.0f) height=2.0f;
    if (!CallForceLogicJump(move,height,v)) { *why="ForceLogicJump faulted"; return false; }
    return true;
}

unsigned ClimbPadPoll(bool blocked,unsigned weaponOwnedMask)
{
    InterlockedExchange(&g_padBlocked,blocked?1:0);
    if (blocked) ClimbCancel("pad blocked");
    const ULONGLONG now=GetTickCount64();
    ControllerTrackingFrame tracking{};
    GetControllerTrackingFrame(tracking);
    const HeadSample head=Head(tracking);
    const unsigned mantleMask=static_cast<unsigned>(InterlockedCompareExchange(&g_mantleInput,0,0));
    unsigned mantleDown=0;
    AcquireSRWLockExclusive(&g_resLock);
    for (int i=0;i<2;++i) {
        float squeeze=0;
        const bool valid=GetControllerSqueezeRaw(static_cast<Hand>(i),squeeze) && std::isfinite(squeeze);
        const bool old=g_padDown[i];
        const bool down=old?squeeze>0.3f:squeeze>=0.5f;
        if (valid) g_padDown[i]=down;
        const bool contextReady=head.allowed && Fresh(now,head.receipt) && g_candidate.epoch==head.epoch &&
            Fresh(now,g_candidate.availableAt,kCandidateMs);
        const ControllerGripSample& grip=tracking.grip[i];
        constexpr XrSpaceLocationFlags required=XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|
            XR_SPACE_LOCATION_POSITION_TRACKED_BIT|XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
        const bool tracked=grip.located && (grip.flags&required)==required && grip.displayTime==head.time &&
            grip.appSpace==head.space && Fresh(now,grip.receiptMs) &&
            Finite(Vec3{grip.pose.position.x,grip.pose.position.y,grip.pose.position.z});
        if (valid && down && tracked && contextReady) mantleDown|=1u<<i;
        const uint64_t context=head.epoch ^ static_cast<uint64_t>(g_candidate.player) ^
            (static_cast<uint64_t>(static_cast<unsigned>(g_cancel))<<32);
        g_intent[i].Observe(valid,down,blocked || !ClimbingEnable || g_motorFault || !contextReady || !tracked,now,context);
        // A deferred loot query keeps its chance to select a body even when a
        // ledge becomes reachable before the query has completed.
        const bool ownedBefore=g_intent[i].Owned();
        if (!g_intent[i].Waiting() && g_candidate.ready[i] && Fresh(now,g_candidate.at[i],kCandidateMs)) {
            // A claim made HERE has a fresh ledge contact for this hand (port: legacy L1 / R1 are withheld for it).
            if (g_intent[i].TryClaim(g_candidate.available[i],(weaponOwnedMask&(1u<<i))!=0,now) && !ownedBefore) g_contactClaim[i]=true;
        }
        else if (weaponOwnedMask&(1u<<i)) g_intent[i].TryClaim(false,true,now);
        if (g_intent[i].Owned()) g_reserved|=1u<<i; else { g_reserved&=~(1u<<i); g_contactClaim[i]=false; }
    }
    const unsigned reserved=g_reserved;
    ReleaseSRWLockExclusive(&g_resLock);
    // Each original hand must stay continuously held. A remaining hand may
    // finish the request, but reopening another hand cannot revive its anchor.
    if (mantleMask) {
        AcquireSRWLockExclusive(&g_commandLock);
        if (g_command.mantleRequest && g_command.cancellation==g_cancel) {
            const unsigned continuous=static_cast<unsigned>(g_mantleInput)&mantleDown;
            InterlockedExchange(&g_mantleInput,static_cast<LONG>(continuous));
        }
        ReleaseSRWLockExclusive(&g_commandLock);
        // Empty mask withdraws this pulse immediately. GameTick discards its
        // holds without cancelling any fresh press on the other hand.
    }
    return reserved;
}
unsigned ClimbPadFinalize(unsigned otherOwnedMask,unsigned deferredLootMask)
{
    const ULONGLONG now=GetTickCount64();
    AcquireSRWLockExclusive(&g_resLock);
    for (int i=0;i<2;++i) {
        const bool available=g_candidate.available[i] && Fresh(now,g_candidate.availableAt,kCandidateMs);
        const bool otherOwned=(otherOwnedMask&(1u<<i))!=0;
        if (!otherOwned && (deferredLootMask&(1u<<i))) g_intent[i].Defer(available,now);
        else g_intent[i].TryClaim(available,otherOwned,now);   // no-contact catch-window claim: g_contactClaim stays as it was
        if (g_intent[i].Owned()) g_reserved|=1u<<i; else { g_reserved&=~(1u<<i); g_contactClaim[i]=false; }
    }
    const unsigned reserved=g_reserved;
    ReleaseSRWLockExclusive(&g_resLock);
    return reserved;
}

bool ClimbPlayerFeet(uintptr_t player, float out[3])
{
    Vec3 f{};
    if (!player || !MpVec3(player,78,f)) return false;
    out[0]=f.x; out[1]=f.y; out[2]=f.z;
    return true;
}
static bool g_leapAir=false;
void ClimbAirHold(uintptr_t player, bool on)
{
    if (on==g_leapAir || !player) return;
    if (on) AirRestore("a landing is helped");   // a push-off's own lease first: one owner token, one value
    g_leapAir=on && CallAirControl(player,1.0f,2.5f);
    if (!on) CallAirReset(player);
}
bool ClimbAnyRay(uintptr_t player, const float from[3], const float to[3])
{
    Vec3 p{}; uintptr_t owner=0;
    return player && Resolve() && CastOwner(player,{from[0],from[1],from[2]},{to[0],to[1],to[2]},p,owner);
}
bool ClimbActive() { return ClimbingEnable && !g_motorFault && InterlockedCompareExchange(&g_active,0,0)!=0; }
unsigned ClimbInputOwnedMask()
{
    return ClimbingEnable && !g_motorFault?static_cast<unsigned>(InterlockedCompareExchange(&g_active,0,0)|InterlockedCompareExchange(&g_transferInput,0,0)|InterlockedCompareExchange(&g_mantleInput,0,0)):0;
}
bool ClimbInputOwned() { return ClimbInputOwnedMask()!=0; }
unsigned ClimbLegacyGripMask()
{
    // Port (trace 20261127_1200, review C-1): the hands whose legacy bumper (L1 left / R1 right) climbing withholds - an active hold,
    // a pending native handover or mantle (ClimbInputOwnedMask), or a grip cycle claimed WITH a fresh ledge contact. A no-contact
    // catch-window reservation does NOT withhold the bumper, so the game's L1 / R1 actions stay on an empty hand that is not climbing.
    if (!ClimbingEnable || g_motorFault) return 0;
    unsigned mask=ClimbInputOwnedMask();
    AcquireSRWLockShared(&g_resLock);
    for (int i=0;i<2;++i) if (g_contactClaim[i] && g_intent[i].Owned()) mask|=1u<<i;
    ReleaseSRWLockShared(&g_resLock);
    return mask&3u;
}
bool ClimbMantlePending() { return ClimbingEnable && !g_motorFault && InterlockedCompareExchange(&g_mantleInput,0,0)!=0; }
bool ClimbMantlePadRequest(bool blocked)
{
    if (blocked || !ClimbMantlePending()) return false;
    const ULONGLONG now=GetTickCount64();
    ControllerTrackingFrame tracking{}; GetControllerTrackingFrame(tracking);
    if (!tracking.allowed || !tracking.headLocated || !Fresh(now,tracking.receiptMs)) return false;
    unsigned down=0;
    for (int i=0;i<2;++i) {
        float squeeze=0;
        const auto& grip=tracking.grip[i];
        constexpr XrSpaceLocationFlags required=XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|
            XR_SPACE_LOCATION_POSITION_TRACKED_BIT|XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
        if (GetControllerSqueezeRaw(static_cast<Hand>(i),squeeze) && std::isfinite(squeeze) && squeeze>Config{}.gripOff &&
            squeeze<=1 && grip.located && (grip.flags&required)==required && Fresh(now,grip.receiptMs) &&
            grip.displayTime==tracking.displayTime && grip.appSpace==tracking.appSpace) down|=1u<<i;
    }
    AcquireSRWLockExclusive(&g_commandLock);
    const auto delivered=g_command.mantleDeliveredAt;
    const bool request=(down&static_cast<unsigned>(g_mantleInput)) && g_command.mantleRequest &&
        g_command.mantleAcknowledged==g_command.mantleRequest && g_command.cancellation==g_cancel &&
        tracking.originEpoch==g_command.mantleEpoch &&
        Fresh(now,g_command.mantleCheckedAt,75) &&
        (delivered ? Fresh(now,delivered,mantle::kNativeJumpHoldMs) : Fresh(now,g_command.mantlePulseAt,mantle::kPadWaitMs));
    const auto firstRequest=request && !delivered ? g_command.mantleRequest : 0;
    if (firstRequest) { g_command.mantleDeliveredAt=now; }
    ReleaseSRWLockExclusive(&g_commandLock);
    if (firstRequest) { LOG("[CLIMB] mantle native jump delivered id=%llu",firstRequest); }
    return request;
}
bool ClimbJumpPulseAvailable()
{
    if (!ClimbingEnable || g_ready!=1 || g_motorFault || g_padBlocked) return false;
    AcquireSRWLockShared(&g_resLock);
    const bool available=g_candidate.jumpCompatible && Fresh(GetTickCount64(),g_candidate.availableAt,kCandidateMs);
    ReleaseSRWLockShared(&g_resLock);
    return available;
}
// trace 20261128_1350 T4: the last cancel's caller, for the gate line (a static string; written before the counter moves).
void* volatile g_cancelWhy = nullptr;
// trace 20261128_1430 B3: the active hold's head . into-the-wall, float bits (NaN = none).
volatile LONG g_headIntoWallBits = 0x7FC00000;
float ClimbHeadIntoWallDot()
{
    const LONG b = InterlockedCompareExchange(&g_headIntoWallBits,0,0);
    float f; std::memcpy(&f,&b,sizeof(f));
    return f;
}
// trace 20261204_1740 (RUN PO1; Jay: "the weapon melee could go off whilst I was climbing" -> "Yes"): climbing owns the arms - a hold, a
// pending handover / mantle, a running pull-up, or the flight after a climbing launch until a grab, leaving the jump state, or 2 s.
// Read by swing.cpp's hit gate. g_cu / g_flight are plain game-update-thread fields read without a lock: a one-tick stale value only
// moves the gate's edge by a tick. COST: two interlocked loads, two plain loads, GetTickCount64 only during a flight.
// [LOADBEARING: climb_owns_arms] without it a climbing pull / push / launch stroke fires the melee hit (PO1: swings #3-#11).
bool ClimbOwnsArms()
{
    if (!ClimbingEnable || g_motorFault) return false;
    if (ClimbInputOwned() || g_cu.active) return true;
    return g_flight.active && GetTickCount64() - g_flight.at <= 2000;
}
void ClimbCancel(const char* why)
{
    InterlockedExchangePointer(&g_cancelWhy,const_cast<char*>(why ? why : "unnamed"));
    InterlockedIncrement(&g_cancel);
    InterlockedExchange(&g_active,0);
    InterlockedExchange(&g_transferInput,0);
    InterlockedExchange(&g_mantleInput,0);
    // A second game callback can run before another pad observation. Disarm the
    // token now, retaining physical-cycle ownership until its genuine release.
    AcquireSRWLockExclusive(&g_resLock);
    g_intent[0].Cancel(); g_intent[1].Cancel();
    g_candidate={};
    ReleaseSRWLockExclusive(&g_resLock);
    AcquireSRWLockExclusive(&g_commandLock);
    g_command.mask=0; g_command.budget={};
    g_command.lift=false; g_command.liftVel={};   // trace 20261129_2000 F2
    g_command.mantleRequest=g_command.mantleAcknowledged=0;
    g_command.mantlePulseAt=g_command.mantleCheckedAt=g_command.mantleDeliveredAt=0;
    g_command.aimValid=false;
    InterlockedExchange(&g_active,0); // Serialize with Publish so a cancelled packet cannot re-publish active.
    InterlockedExchange(&g_transferInput,0);
    InterlockedExchange(&g_mantleInput,0);
    ReleaseSRWLockExclusive(&g_commandLock);
}

void ClimbGameTick(void* vis)
{
    // Only one local visual-update job owns the machine. Other workers skip instead of racing its
    // tracking references or waiting while the owner calls native queries. No other callback takes this lock.
    if (!TryAcquireSRWLockExclusive(&g_tickLock)) return;
    const TickOwner tickOwner{};
    if (!ClimbingEnable && !g_logic.hold[0].active && !g_logic.hold[1].active && g_transfer.hand<0 && g_mantle.hand<0) {
        AirRestore("climbing switched off");   // trace 20261127_2000 W2
        return;
    }
    int why=-1;
    const uintptr_t local=RigGamePlayerObject(&why);
    uintptr_t visualPlayer=0;
    if (!vis || !Read(reinterpret_cast<uintptr_t>(vis)+0x50,visualPlayer) || !local || why!=0) {
        // trace 20261127_2000 W2: restore only on the SAME live player; a gone player's fields go with it (never written).
        if (g_air.active) {
            if (local && local==g_air.player) AirRestore("no local visual player");
            else g_air.active=false;
        }
        ClimbCancel("game tick: not ready / no player"); return;
    }
    if (visualPlayer!=local) return; // Never let a remote player's visual tick own local state.
    const ULONGLONG now=GetTickCount64();
    Frame frame{};
    frame.nowS=static_cast<double>(now)*0.001;
    LARGE_INTEGER counter{}; QueryPerformanceCounter(&counter);
    if (!g_frequency.QuadPart) QueryPerformanceFrequency(&g_frequency);
    frame.dtS=g_lastTick.QuadPart?static_cast<float>(static_cast<double>(counter.QuadPart-g_lastTick.QuadPart)/static_cast<double>(g_frequency.QuadPart)):0.011f;
    g_lastTick=counter;
    frame.enabled=ClimbingEnable;
    Native native{};
    const bool ready=ClimbingEnable && Resolve();
    if (ready) { RoomscaleProbeTick(); NativeClimbSurfaceTick(); PoleInstall(); ZipInstall(); FallWindInstall(); }   // PoleInstall: once (trace 20261129_2140); ZipInstall: once (trace 20261201_2100); FallWindInstall: once (trace 20261210_1104)
    const bool nativeOK=ready && RoomscaleLive() && NativeState(native,true) && native.player==local;
    const NativeLedgeSnapshot nativeLedge=ready?NativeLedgeQuery(local):NativeLedgeSnapshot{};
    const NativeClimbSurface nativeSurface=ready?NativeClimbSurfaceQuery(local):NativeClimbSurface{};
    if (native.player!=g_player || native.full!=g_full || native.body!=g_body) {
        g_player=native.player; g_full=native.full; g_body=native.body; ++g_generation;
        g_handHistory[0]={}; g_handHistory[1]={};
    }
    frame.playerGeneration=g_generation?g_generation:1;
    ControllerTrackingFrame tracking{};
    GetControllerTrackingFrame(tracking);
    const HeadSample head=Head(tracking);
    frame.spaceEpoch=head.epoch;
    const LONG cancellation=InterlockedCompareExchange(&g_cancel,0,0);
    const bool cancelled=cancellation!=g_seenCancel;
    const bool inputAllowed=ready && head.allowed && Fresh(now,head.receipt) && !g_padBlocked && !g_motorFault && !cancelled && CoopNetPeers(nullptr,0)==0;
    frame.allowed=nativeOK && inputAllowed;
    g_seenCancel=cancellation;
    float camera[12]{},yaw=0;
    unsigned age=0;
    const bool map=CamHookGetRenderedViewMatrix(camera,&age) && age<=75 && CamHookGetOpenXrToGameYaw(yaw) && std::isfinite(yaw);
    frame.allowed=frame.allowed && map;
    const bool interactionAllowed=inputAllowed && map && (nativeOK || nativeLedge.stableHang || g_transfer.hand>=0);
    // Bounded transition diagnostics make a refused first prototype test distinguishable from a missed ledge.
    static int lastGate=-1;
    static unsigned gateLines=0;
    const int gate=!frame.enabled?1:!ready?2:!nativeOK?3:!head.allowed?4:!Fresh(now,head.receipt)?5:
        g_padBlocked?6:g_motorFault?7:cancelled?8:!map?9:0;
    if (gate!=lastGate && gateLines++<80) {
        static const char* const names[]={"ready","disabled","build/export guard","native owner/group/physics/edge/look/peer/force guard",
            "head/menu/session gate","stale head","pad blocked","motor fault","cancelled","camera/yaw map"};
        // trace 20261128_1350 T4: a cancel names its caller.
        const void* cw=gate==8 ? InterlockedCompareExchangePointer(&g_cancelWhy,nullptr,nullptr) : nullptr;
        LOG("[CLIMB] gate: %s%s%s (group %d, walk %p, body %p)",names[gate],cw?" by ":"",cw?static_cast<const char*>(cw):"",
            native.group,reinterpret_cast<void*>(native.full),reinterpret_cast<void*>(native.body));
        lastGate=gate;
    }
    const float appWorldYaw=AimMirrorYaw?-yaw:yaw;
    frame.trackingToWorldYaw=appWorldYaw-tracking.appBaseYawRadians;
    const float cy=std::cos(appWorldYaw), sy=std::sin(appWorldYaw);
    const XrVector3f headReported=NeckPivotReportedPos(head.pose);
    const Vec3 headWorld={camera[3],camera[7],camera[11]};
    {   // trace 20261127_2045 W5: the head's horizontal facing in the world - its app-space -Z (OpenXR forward), mapped by appWorldYaw
        // exactly as the hands' world positions are (:1240). Not valid when looking within ~78 deg of straight up / down.
        const XrQuaternionf q=head.pose.orientation;
        const float fx=-(2.0f*(q.x*q.z+q.w*q.y)), fz=-(1.0f-2.0f*(q.x*q.x+q.y*q.y));
        const Vec3 fw={fx*cy+fz*sy,0.0f,-fx*sy+fz*cy};
        const float fl=Length(fw);
        frame.headForwardValid=std::isfinite(fl) && fl>0.2f;
        frame.headForward=frame.headForwardValid ? Mul(fw,1.0f/fl) : Vec3{};
    }
    if (g_mantleOutcome.request) {
        auto& report=g_mantleOutcome;
        if (report.player!=local || report.epoch!=head.epoch || !inputAllowed ||
            !Fresh(now,report.acceptedAt,3500)) report={};
        else if (map && nativeLedge.edge==report.edge && nativeLedge.active && nativeLedge.traversal!=report.phase) {
            report.phase=nativeLedge.traversal;
            report.reachedClimb=report.reachedClimb || report.phase==8;
            LOG("[CLIMB] mantle phase id=%llu state=%d head-above-edge=%.3f rise=%.3f",
                report.request,report.phase,headWorld.y-report.anchor.y,headWorld.y-report.startHead.y);
        } else if (map && nativeOK && !nativeLedge.active) {
            LOG("[CLIMB] mantle returned to walk id=%llu last-state=%d reached-climb=%d head-above-edge=%.3f rise=%.3f",
                report.request,report.phase,report.reachedClimb,headWorld.y-report.anchor.y,headWorld.y-report.startHead.y);
            report={};
        }
    }
    Vec3 bodyPosition{},bodyVelocity{};
    const bool bodyPositionValid=nativeOK && Read(native.body+0xBC,bodyPosition) && Finite(bodyPosition);
    const bool descending=frame.allowed && !g_logic.hold[0].active && !g_logic.hold[1].active &&
        Read(native.body+0xD8,bodyVelocity) && Finite(bodyVelocity) && bodyVelocity.y < -0.55f;
    unsigned reserved=0;
    uint64_t press[2]{},pressedAt[2]{};
    bool pendingIntent[2]{};
    AcquireSRWLockExclusive(&g_resLock);
    for (auto& intent:g_intent) { intent.UpdateDescent(descending,now); intent.UpdateFlight(g_flight.active && now-g_flight.at<=2000,now); }
    reserved=g_reserved; press[0]=g_intent[0].Token(now); press[1]=g_intent[1].Token(now);
    pressedAt[0]=g_intent[0].PressedAt(); pressedAt[1]=g_intent[1].PressedAt();
    pendingIntent[0]=g_intent[0].Waiting(); pendingIntent[1]=g_intent[1].Waiting();
    ReleaseSRWLockExclusive(&g_resLock);
    bool mismatch=false;
    ULONGLONG commandReceipt=now;
    ReservationCache candidate{}; candidate.epoch=head.epoch; candidate.nativeHang=nativeLedge.stableHang;
    candidate.jumpCompatible=interactionAllowed;
    candidate.player=local; candidate.availableAt=now;
    for (int i=0;i<2;++i) {
        const ControllerGripSample& grip=tracking.grip[i];
        auto& h=frame.hand[i];
        constexpr XrSpaceLocationFlags required=XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|
            XR_SPACE_LOCATION_POSITION_TRACKED_BIT|XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
        const bool coherent=grip.displayTime==head.time && grip.appSpace==head.space;
        if (!coherent && grip.located && Fresh(now,grip.receiptMs) && interactionAllowed) mismatch=true;
        h.tracked=coherent && grip.located && (grip.flags&required)==required;
        const Vec3 appHand={grip.pose.position.x,grip.pose.position.y,grip.pose.position.z};
        const auto& base=tracking.appSpaceInReference;
        h.trackingPos=TrackingReferencePosition(appHand,{base.position.x,base.position.y,base.position.z},
            {base.orientation.x,base.orientation.y,base.orientation.z},base.orientation.w);
        const Vec3 offset={appHand.x-headReported.x,appHand.y-headReported.y,appHand.z-headReported.z};
        h.worldPos={headWorld.x+offset.x*cy+offset.z*sy,headWorld.y+offset.y,headWorld.z-offset.x*sy+offset.z*cy};
        h.poseSequence=grip.sequence; h.poseTimeNs=grip.displayTime;
        h.sampledAtS=static_cast<double>(grip.receiptMs)*0.001;
        if (!GetControllerSqueezeRaw(static_cast<Hand>(i),h.squeeze)) h.tracked=false;
        {   // trace 20261128_1235 W2: the controller's POINTING direction (the RAW aim pose's -Z, the pose guns / grapple aim with,
            // aimhook.cpp OpenXR forward = -Z), flattened and mapped by appWorldYaw exactly as the head's facing above. The push-off aim.
            XrPosef aim{};
            frame.pointValid[i]=false; frame.pointForward[i]={};
            if (h.tracked && GetControllerPose(static_cast<Hand>(i),aim)) {
                const XrQuaternionf q=aim.orientation;
                const float px=-(2.0f*(q.x*q.z+q.w*q.y)), pz=-(1.0f-2.0f*(q.x*q.x+q.y*q.y));
                const Vec3 pw={px*cy+pz*sy,0.0f,-px*sy+pz*cy};
                const float pl=Length(pw);
                if (std::isfinite(pl) && pl>0.2f) { frame.pointValid[i]=true; frame.pointForward[i]=Mul(pw,1.0f/pl); }
            }
            // trace 20261128_1300 R1: the head -> hand direction, horizontal, from the same world positions the grabs use. The aim.
            Vec3 rw=Sub(h.worldPos,headWorld); rw.y=0;
            const float rl=Length(rw);
            frame.reachValid[i]=h.tracked && std::isfinite(rl) && rl>0.001f;
            frame.reachForward[i]=frame.reachValid[i] ? Mul(rw,1.0f/rl) : Vec3{};
            frame.reachLenM[i]=frame.reachValid[i] ? rl : 0.0f;
        }
        // Port (trace 20261127_1230, Jay: "That will need to be fixed as to replicate base behaviour"): a held WEAPON no longer blocks a
        // climb - the base game's edge grab climbs with it and hides it (INV-490); here itemhide's "physical climb" key hides both
        // hands' items while latched. The hand must still be readable and carry no lid / carriable and hold no body (bodygrab's hand
        // index 0 = LEFT = kLeftHand). The patch required the item slot to be EMPTY.
        uintptr_t item=1;
        const bool handFree=Read(reinterpret_cast<uintptr_t>(vis)+0x1020+(i==0?8:0),item) &&
            !LidHandCarrying(1-i) && !BodyGrabHandActive(i);
        // The claimed-press record: a claimed press that differs from the one recorded closes the old record and starts a fresh one.
        if (g_mt[i].token && press[i]!=g_mt[i].token) FinishMissTrack(i,now);
        if (press[i] && !g_mt[i].token) { g_mt[i]={}; g_mt[i].token=press[i]; g_mt[i].at=pressedAt[i]?pressedAt[i]:now; g_ps[i]={}; }
        if (g_mt[i].token) {
            g_mt[i].falling=g_mt[i].falling || descending; g_mt[i].gate=gate;
            g_mt[i].handBelowHead=Finite(h.worldPos)?headWorld.y-h.worldPos.y:0.0f;
        }
        if ((press[i] || pendingIntent[i]) && (!handFree || PoseProblem(h,frame,Config{})!=ReleaseReason::None ||
            !Finite(offset) || Length(offset)>=2.0f)) {
            AcquireSRWLockExclusive(&g_resLock); g_intent[i].Cancel(); ReleaseSRWLockExclusive(&g_resLock);
            if (g_mt[i].token) g_mt[i].cancelled=true;
            press[i]=0; // Occupied/lost tracking cannot defer this same grip until recovery.
        }
        h.handAvailable=handFree;
        h.canAcquire=handFree && press[i]!=0;
        h.acquirePress=press[i];
        const bool good=interactionAllowed && h.tracked && Fresh(now,grip.receiptMs) && Finite(offset) && Length(offset)<2.0f;
        candidate.available[i]=good && handFree;
        if (good && g_logic.hold[i].active) {
            if (!handFree) InterlockedIncrement64(&g_diag.handOccupied);
            else {
                h.anchorValid=Revalidate(local,g_heldGeometry[i]);
                if (!h.anchorValid) InterlockedIncrement64(&g_diag.recheckMiss);
            }
        }
        if (good && handFree && (h.canAcquire || (!g_logic.hold[i].active && now-g_probeMs[i]>=33))) {
            g_probeMs[i]=now;
            g_psHand=press[i] && g_mt[i].token==press[i] ? i : -1;   // PS() = a claimed press's probes only
            g_wallHand=i;
            // test 31 (Jay, test 30: "moving a wood crate and a wooden chair ... the grab still initiated the climb"): the test-29 yield
            // covered only the WALL grip; the chair's top edge was taken as a LEDGE (11 "falling catch" holds). A hand on a movable prop
            // now probes NOTHING to climb - every hold kind yields to the prop grab. PROPS decides "movable": a prop weighed down by
            // others stacked on it reports false, and climbs again (Jay: "stack heavier objects onto the items ... to climb them").
            const bool onProp=HeavyPropHandOnProp(1-i);
            if (onProp && h.canAcquire && g_climbPropYields<60) {
                ++g_climbPropYields;
                LOG("[CLIMB] PROP YIELDS - the %s hand is on a movable prop: no ledge / wall / swept hold here (the prop grab takes the press)",
                    i==0?"LEFT":"RIGHT");
            }
            const bool found=!onProp && (ProbeContact(local,headWorld,nativeSurface,h) ||
                ProbeSweptContact(local,headWorld,nativeSurface,h,g_handHistory[i],head.epoch,cancellation,pressedAt[i],descending) ||
                ProbeLeapContact(local,headWorld,nativeSurface,h,g_handHistory[i]));
            g_psHand=-1;
            g_wallHand=-1;
            candidate.ready[i]=found; candidate.at[i]=now;
            // trace 20261201_2100 (climbing item 4): a CLAIMED press that found nothing to hold, on foot with no hold / climb running ->
            // a zipline's cable at the hand starts the game's ride (ZipServe, in the game's own update). The press is dropped exactly
            // as the occupied-hand cancel above, so the hand never also becomes a hold.
            if (!found && h.canAcquire && press[i] && g_mt[i].token==press[i] && nativeOK && !g_logic.hold[0].active &&
                !g_logic.hold[1].active && g_mantle.hand<0 && g_transfer.hand<0 && !g_cu.active && ZipFind(local,i,h.worldPos,press[i])) {
                AcquireSRWLockExclusive(&g_resLock); g_intent[i].Cancel(); ReleaseSRWLockExclusive(&g_resLock);
                if (g_mt[i].token) g_mt[i].cancelled=true;
                press[i]=0; h.canAcquire=false; h.acquirePress=0;
            }
        }
        if (!good || !Finite(h.worldPos) || !Finite(h.trackingPos)) g_handHistory[i]={};
        else if (g_handHistory[i].sequence!=h.poseSequence)
            g_handHistory[i]={local,head.epoch,h.poseSequence,cancellation,grip.receiptMs,h.worldPos,headWorld,h.trackingPos};
        if (g_logic.hold[i].active && grip.receiptMs<commandReceipt) commandReceipt=grip.receiptMs;
    }
    ZipRideTick(local,frame,now);   // trace 20261201_2140 (item 4b): the ride's hands - let go drops, holding hands locked to the cable
    AcquireSRWLockExclusive(&g_resLock);
    if (g_candidate.epoch!=candidate.epoch || !interactionAllowed) g_candidate={};
    g_candidate.epoch=candidate.epoch;
    g_candidate.nativeHang=candidate.nativeHang;
    g_candidate.jumpCompatible=candidate.jumpCompatible;
    g_candidate.player=local;
    g_candidate.availableAt=candidate.availableAt;
    g_candidate.available[0]=candidate.available[0]; g_candidate.available[1]=candidate.available[1];
    for (int i=0;i<2;++i) if (candidate.at[i]) { g_candidate.ready[i]=candidate.ready[i]; g_candidate.at[i]=candidate.at[i]; }
    ReleaseSRWLockExclusive(&g_resLock);
    if (g_mantle.hand>=0) {
        const unsigned continuous=static_cast<unsigned>(InterlockedCompareExchange(&g_mantleInput,0,0));
        for (int i=0;i<2;++i) if (!(continuous&(1u<<i))) {
            g_logic.hold[i]={}; g_logic.requireOpen[i]=true; g_pullStart[i]={};
        }
        const bool same=g_mantle.player==local && g_mantle.full==native.full && g_mantle.body==native.body &&
            g_mantle.epoch==head.epoch && g_mantle.cancellation==cancellation;
        AcquireSRWLockShared(&g_commandLock);
        const ULONGLONG delivered=g_command.mantleRequest==g_mantle.request ? g_command.mantleDeliveredAt : 0;
        ReleaseSRWLockShared(&g_commandLock);
        const bool freshOtherHand=(!g_logic.hold[0].active && press[0] && pressedAt[0]>=g_mantle.began) ||
            (!g_logic.hold[1].active && press[1] && pressedAt[1]>=g_mantle.began);
        bool held=false,tracked=true,contact=true;
        for (int i=0;i<2;++i) if (g_logic.hold[i].active) {
            const auto& h=frame.hand[i];
            if (h.squeeze>Config{}.gripOff) {
                held=true; tracked=tracked && PoseProblem(h,frame,Config{})==ReleaseReason::None && h.handAvailable;
                contact=contact && h.anchorValid;
            }
        }
        // Native traversal may legitimately remove/recreate the walk body. Once accepted,
        // never restore a cached physical hold or call the native controller directly.
        if (delivered && nativeLedge.active && nativeLedge.traversal>=0 && nativeLedge.traversal<=13 && inputAllowed &&
            g_mantle.player==local && g_mantle.epoch==head.epoch && g_mantle.cancellation==cancellation) {
            LOG("[CLIMB] mantle native traversal accepted class=%d state=%d",nativeLedge.classification,nativeLedge.traversal);
            g_mantleOutcome={local,nativeLedge.edge,head.epoch,g_mantle.request,now,nativeLedge.traversal,
                g_mantle.anchor,headWorld,nativeLedge.traversal==8};
            EndMantle("native accepted",false,frame);
        } else if (!same || !frame.allowed || mismatch || !held || !tracked || !contact ||
            !mantle::TargetAvailableForHandoff(nativeSurface.valid,MantleTargetMatches(nativeSurface,g_mantle.anchor),delivered!=0)) {
            EndMantle("cancelled (input/context/contact)",same && frame.allowed && !mismatch && held && tracked && contact,frame);
        } else if (delivered && !Fresh(now,delivered,mantle::kNativeAcceptWaitMs)) {
            EndMantle("native request declined after jump delivery",true,frame);
        } else if (delivered && freshOtherHand && !Fresh(now,delivered,mantle::kOtherHandWaitMs)) {
            EndMantle("yielded to a new grip",true,frame);
        } else if (!delivered && (g_mantle.pulseAt ? !Fresh(now,g_mantle.pulseAt,mantle::kPadWaitMs) :
            !Fresh(now,g_mantle.began,mantle::kRestoreWaitMs))) {
            EndMantle(g_mantle.pulseAt ? "expired before jump delivery" : "expired before physics restore",true,frame);
        } else {
            bool beganPulse=false;
            AcquireSRWLockExclusive(&g_commandLock);
            if (g_command.mantleRequest==g_mantle.request && g_command.cancellation==g_cancel) {
                g_command.mantleCheckedAt=now;
                if (g_command.aimValid) g_command.aimAt=now; // Keep the search aimed while the game decides (trace 20261127_1530).
                if (!g_mantle.pulseAt && g_command.mantleAcknowledged==g_mantle.request) {
                    g_mantle.pulseAt=now; g_command.mantlePulseAt=now;
                    beganPulse=true;
                }
            }
            ReleaseSRWLockExclusive(&g_commandLock);
            if (beganPulse) LOG("[CLIMB] mantle physics restored; native jump ready id=%llu",g_mantle.request);
            return; // Preserve held contacts while the game's own traversal evaluator decides.
        }
    }
    // A deliberate grip may transfer only a settled native hang. The game's Stop recreates walk
    // physics; no cached body is touched while waiting, and the original grip is consumed only once.
    if (g_transfer.hand>=0) {
        const int hand=g_transfer.hand;
        auto& h=frame.hand[hand];
        if (!interactionAllowed || mismatch || g_transfer.player!=local || g_transfer.epoch!=head.epoch ||
            g_transfer.cancellation!=cancellation || !Fresh(now,g_transfer.started,500) ||
            !(reserved&(1u<<hand)) || h.squeeze<=Config{}.gripOff ||
            PoseProblem(h,frame,Config{})!=ReleaseReason::None || !h.handAvailable) {
            EndTransfer("cancelled (input/context/stale/timeout)");
        } else if (!Revalidate(local,g_transfer.geometry)) {
            EndTransfer("cancelled (contact lost)");
        } else if (nativeOK && !(native.flags&8)) {
            h.ledge=g_transfer.geometry; h.ledge.poseSequence=h.poseSequence;
            // This is a new contact observation after native Stop/body recovery.
            // Do not reuse a swept pose as if it were still a current hand position.
            h.ledge.swept=false;
            h.canAcquire=true; h.transferredPress=g_transfer.press;
        } else if (nativeLedge.active) {
            EndTransfer("cancelled (native traversal resumed)");
        }
    }
    if (g_transfer.hand<0 && nativeLedge.stableHang && interactionAllowed && !mismatch) {
        for (int i=0;i<2;++i) {
            auto& h=frame.hand[i];
            if (!press[i] || press[i]<=g_seenTransferPress[i] || !(reserved&(1u<<i))) continue;
            Vec3 anchor{};
            float newestSqueeze=0;
            const HeadSample newestHead=Head();
            if (!h.canAcquire || PoseProblem(h,frame,Config{})!=ReleaseReason::None ||
                !ValidateLedge(h.ledge,h,Config{},anchor) || !Revalidate(local,h.ledge) ||
                !GetControllerSqueezeRaw(static_cast<Hand>(i),newestSqueeze) || newestSqueeze<=Config{}.gripOff ||
                !newestHead.allowed || newestHead.epoch!=head.epoch || !Fresh(now,newestHead.receipt) ||
                g_padBlocked || cancellation!=g_cancel) continue;
            g_transfer={local,head.epoch,press[i],i,now,cancellation,h.ledge};
            g_seenTransferPress[i]=press[i]; // Only an actual Stop attempt consumes the intent.
            AcquireSRWLockExclusive(&g_resLock);
            g_intent[i].Consume(press[i]);
            ReleaseSRWLockExclusive(&g_resLock);
            AcquireSRWLockExclusive(&g_commandLock);
            if (cancellation==g_cancel) InterlockedExchange(&g_transferInput,static_cast<LONG>(1u<<i));
            ReleaseSRWLockExclusive(&g_commandLock);
            if (!ClimbInputOwned() || cancellation!=g_cancel) { EndTransfer("cancelled before Stop"); break; }
            const auto result=NativeLedgeStopStableHang(nativeLedge);
            if (result!=NativeLedgeStopResult::Stopped) {
                EndTransfer(result==NativeLedgeStopResult::Fault?"native Stop fault":"native Stop refused");
                if (result==NativeLedgeStopResult::Fault) MotorFailure("native stable-hang Stop fault");
            } else if (g_transferLogs++<100) {
                LOG("[CLIMB] native transfer Stop accepted hand=%d press=%llu; waiting for fresh walk physics",i,press[i]);
            }
            break;
        }
    }
    // [PROBE: CLIMB] gate=climbing_enable  site=HEADSET  log-only=yes - CAPPED for 1.1 (trace 20261206_2215 C11; docs/CLIMB_PROBE_LEDGER.md):
    // the window's counters still reset every 2 s, but the two lines print only while climbing is ENGAGED (a hold, a handover, a climb-up).
    static ULONGLONG summaryAt=0;
    const bool summaryEngaged=g_logic.hold[0].active || g_logic.hold[1].active || g_transfer.hand>=0 || g_cu.active;
    if (now-summaryAt>=2000 && !summaryEngaged) {
        summaryAt=now;
        InterlockedExchange64(&g_diag.nativeContacts,0); InterlockedExchange64(&g_diag.sweptContacts,0);
        InterlockedExchange64(&g_diag.probes,0); InterlockedExchange64(&g_diag.frontHits,0);
        InterlockedExchange64(&g_diag.topHits,0); InterlockedExchange64(&g_diag.ledges,0);
        InterlockedExchange64(&g_diag.recheckMiss,0); InterlockedExchange64(&g_diag.handOccupied,0);
        InterlockedExchange64(&g_diag.motorSteps,0); InterlockedExchange64(&g_diag.motorMoving,0);
        InterlockedExchange64(&g_diag.requestedUm,0); InterlockedExchange64(&g_diag.observedUm,0);
        InterlockedExchange64(&g_diag.observedUpUm,0); InterlockedExchange64(&g_diag.restores,0);
    } else if (now-summaryAt>=2000) {
        summaryAt=now;
        LOG("[CLIMB] coverage native-valid=%d age=%u native-contact=%lld swept-contact=%lld intent=%llu/%llu",
            nativeSurface.valid,nativeSurface.ageMs,InterlockedExchange64(&g_diag.nativeContacts,0),
            InterlockedExchange64(&g_diag.sweptContacts,0),press[0],press[1]);
        uintptr_t edge=0;
        unsigned char edgeActive=255,mbp=255,locked=255,off=255,bodyFlags=255;
        int classification=-999,traversal=-999;
        if (Read(local+3168,edge) && edge) { Read(edge+0x10,edgeActive); Read(edge+0x1F8,classification); Read(edge+0x1FC,traversal); }
        if (native.full) { Read(native.full+0x7E8,mbp); Read(native.full+0x850,locked); Read(native.full+0x2B1,off); }
        if (native.body) Read(native.body+0x38,bodyFlags);
        LOG("[CLIMB] summary gate=%d tracked=%d/%d empty=%d/%d reserved=%u held=%d/%d coherent=%d pending=%d | probes/front/top/ledge=%lld/%lld/%lld/%lld recheck-miss=%lld occupied-release=%lld | motor steps/moving=%lld/%lld requested=%.1fmm observed=%.1fmm up=%.1fmm gravity-restores=%lld | native edge=%p active=%u class=%d traversal=%d group=%d mbp/lock/off=%u/%u/%u bodyflags=%02x lookblocked=%d",
            gate,frame.hand[0].tracked,frame.hand[1].tracked,frame.hand[0].handAvailable,frame.hand[1].handAvailable,reserved,
            g_logic.hold[0].active,g_logic.hold[1].active,!mismatch,g_transfer.hand,
            InterlockedExchange64(&g_diag.probes,0),InterlockedExchange64(&g_diag.frontHits,0),
            InterlockedExchange64(&g_diag.topHits,0),InterlockedExchange64(&g_diag.ledges,0),
            InterlockedExchange64(&g_diag.recheckMiss,0),InterlockedExchange64(&g_diag.handOccupied,0),
            InterlockedExchange64(&g_diag.motorSteps,0),InterlockedExchange64(&g_diag.motorMoving,0),
            InterlockedExchange64(&g_diag.requestedUm,0)/1000.0,InterlockedExchange64(&g_diag.observedUm,0)/1000.0,
            InterlockedExchange64(&g_diag.observedUpUm,0)/1000.0,InterlockedExchange64(&g_diag.restores,0),
            reinterpret_cast<void*>(edge),static_cast<unsigned>(edgeActive),classification,traversal,native.group,
            static_cast<unsigned>(mbp),static_cast<unsigned>(locked),static_cast<unsigned>(off),static_cast<unsigned>(bodyFlags),RigClimbStateBlocked());
    }
    // A render publication can briefly split head and hand snapshots. Never mix them or replay a velocity.
    // Preserve the previous hold only within the existing 100ms receipt lease; the motor checks that independently.
    if (mismatch && frame.allowed) { DropBudget(); return; }
    frame.bodyBlockedUp=InterlockedCompareExchange(&g_upBlocked,0,0)!=0; // trace 20261127_1600b
    frame.bodyPos=bodyPosition; frame.bodyPosValid=bodyPositionValid;
    frame.bodyBlockedSide=InterlockedCompareExchange(&g_sideBlocked,0,0)!=0; // trace 20261127_1630
    if (g_cu.active) {   // trace 20261129_1945 E3: the climb-up - our motor's lift, no Stretch / swing; over the lip a let-go keeps the holds
        frame.climbUp=true;
        if (bodyPositionValid) {
            const Vec3 feet={bodyPosition.x,bodyPosition.y-climbup::kFeetBelowCentreM,bodyPosition.z};
            frame.liftVelocity=climbup::LiftVelocity(g_cu,feet);
        }
        frame.climbUpKeepHolds=g_cu.overLip;
    }
    // [PROBE: CLIMBPOLE] gate=climbing_enable  site=HEADSET  log-only=no
    // trace 20261129_2140 (climbing item 3): with a pole hold active - the jump button (ClimbPoleJumpPress, <= 150 ms old) jumps off toward
    // the head's look (pole_logic.h JumpOff); else a light grip on every hold slides down (SlideGrip / SlideStep) and the bottom lets go.
    // The press is taken once whatever the hold (a ledge hold keeps today's A: nothing).
    {
        unsigned held=0,poleHeld=0;
        for (int i=0;i<2;++i) if (g_logic.hold[i].active) { held|=1u<<i; if (g_logic.hold[i].pole) poleHeld|=1u<<i; }
        const LONG64 jumpAt=InterlockedExchange64(&g_poleJumpAt,0);
        const Vec3 feet={bodyPosition.x,bodyPosition.y-climbup::kFeetBelowCentreM,bodyPosition.z};
        const bool jumpFresh=jumpAt>0 && now>=static_cast<ULONGLONG>(jumpAt) && now-static_cast<ULONGLONG>(jumpAt)<=150;
        if (poleHeld && !g_cu.active && jumpFresh && frame.allowed) {
            Vec3 mid{}; int n=0;
            for (int i=0;i<2;++i) if (poleHeld&(1u<<i)) { mid=Add(mid,g_logic.hold[i].anchor); ++n; }
            mid=Mul(mid,1.0f/static_cast<float>(n));
            const Vec3 noFeet{NAN,NAN,NAN};
            Vec3 v{}; float yaw=-1.0f;
            const int kind=pole::JumpOff(frame.headForward,frame.headForwardValid,bodyPositionValid?feet:noFeet,mid,v,yaw);
            frame.poleJump=true; frame.poleJumpVel=v; frame.poleJumpKind=kind;
            g_poleSlide={};
            if (g_poleLines++<200)
                LOG("[CLIMBPOLE] JUMP off (the jump button, holds %u): %s | the look is %.0f deg from feet -> hands (straight up under %.0f; -1 = "
                    "not known: feet under the hands / no look) | velocity (%.2f %.2f %.2f) | hands at feet+%.2f m",held,
                    kind==pole::kKindPoleLook?"ALONG THE LOOK":"STRAIGHT UP",yaw,pole::kJumpSideDeg,v.x,v.y,v.z,
                    bodyPositionValid?mid.y-feet.y:NAN);
        } else if (poleHeld && !g_cu.active) {
            const float sq[2]={frame.hand[0].squeeze,frame.hand[1].squeeze};
            const bool grip=pole::SlideGrip(held,poleHeld,sq) && bodyPositionValid && frame.allowed;
            float lo=NAN;
            for (int i=0;i<2;++i) if ((poleHeld&(1u<<i)) && std::isfinite(g_heldGeometry[i].poleYLo))
                lo=std::isfinite(lo)?std::fmin(lo,g_heldGeometry[i].poleYLo):g_heldGeometry[i].poleYLo;
            float down=0.0f;
            const pole::SlideResult r=pole::SlideStep(g_poleSlide,grip,now,bodyPositionValid,feet.y,std::isfinite(lo),lo,down);
            if (r==pole::SlideResult::Move && down>0.0f) {
                frame.poleSlide=true; frame.poleSlideDownM=down; frame.liftVelocity={0.0f,-pole::kSlideMps,0.0f};
            } else if (r==pole::SlideResult::Start) {
                if (g_poleLines++<200)
                    LOG("[CLIMBPOLE] SLIDE start (grips %.2f / %.2f, under %.2f on every hold) - feet %.2f m above the climbable's bottom%s, %.1f m/s",
                        sq[0],sq[1],pole::kSlideGrip,std::isfinite(lo)?feet.y-lo:NAN,std::isfinite(lo)?"":" (bottom UNKNOWN: stops on the ground)",
                        pole::kSlideMps);
            } else if (r==pole::SlideResult::Stop) {
                if (g_poleLines++<200)
                    LOG("[CLIMBPOLE] SLIDE stop - grip tightened / the holds changed, slid %.2f m",g_poleSlide.slidM);
            } else if (r==pole::SlideResult::Bottom) {
                frame.poleDrop=true;
                if (g_poleLines++<200)
                    LOG("[CLIMBPOLE] SLIDE BOTTOM after %.2f m - feet %.2f m above the climbable's bottom%s - every hold lets go",g_poleSlide.slidM,
                        std::isfinite(lo)?feet.y-lo:NAN,std::isfinite(lo)&&feet.y-lo<=pole::kSlideBottomM?"":" (stalled: the ground / something solid)");
            }
        } else if (g_poleSlide.on) {
            g_poleSlide={};
        }
    }
    // [PROBE: CLIMBPOLE] gate=climbing_enable  site=HEADSET  log-only=no
    // trace 20261205_1815: turning around a pipe / pole with the left stick, the view turning with you. Order each tick: (1) turn the held
    // anchors by the view yaw the hook APPLIED since the last tick; (2) measure the body's angle round the pole since the last tick and
    // owe that to the view, which is paid every tick 35 ms behind (pole::ViewSpread, trace 20261205_1850); (3) start / continue / stop the command (a lift velocity round the pole, as the slide's). Refusals and stops
    // are named once per stick push.
    {
        unsigned held=0,poleHeld=0;
        for (int i=0;i<2;++i) if (g_logic.hold[i].active) { held|=1u<<i; if (g_logic.hold[i].pole) poleHeld|=1u<<i; }
        long applied=0,dropped=0;
        ClimbTurnTake(applied,dropped);
        if (poleHeld && g_orbit.sense!=0 && Finite(g_orbit.c) && applied!=0)
            OrbitRotateHolds(g_orbit.c,static_cast<float>(g_orbit.sense)*static_cast<float>(applied)*0.001f*0.01745329252f);
        g_orbit.appliedMdeg+=applied; g_orbit.droppedMdeg+=dropped;
        auto named=[&](const char* what,const char* why) {
            g_orbit.refused=true;
            if (g_orbitLines<200) { ++g_orbitLines; LOG("[CLIMBPOLE] TURN %s - %s",what,why); }
        };
        auto stop=[&](const char* why,bool refuse) {
            if (!g_orbit.on) return;
            g_orbit.on=false; g_orbit.stopAt=now;
            if (refuse) named("STOPPED",why);
        };
        // trace 20261205_1850: the view's clock (QPC seconds - the spread times 20 ms physics steps)
        const double qpcS=g_frequency.QuadPart?static_cast<double>(counter.QuadPart)/static_cast<double>(g_frequency.QuadPart):frame.nowS;
        if (!poleHeld) {   // no pole hold (let go, jumped, the slide's bottom, cancelled): the turn and its measuring end here
            if (g_orbit.on || g_orbit.measuring) { if (g_orbit.on) { g_orbit.on=false; g_orbit.stopAt=now; } OrbitEndLine("no pole hold any more"); }
            const bool keepRefused=g_orbit.refused;
            g_orbit={}; g_orbit.refused=keepRefused;
            const float rest=pole::SpreadFlush(g_spread);   // the view finishes the turn the body made, at once (no hold to keep in step)
            if (rest!=0.0f) OrbitQueueView(rest);
            g_spread={}; g_spreadResid=0.0f;
        }
        if (dropped!=0) stop("the view yaw was DROPPED by the camyaw hook (see its TURN view DROPPED line) - the body is not turned further",true);
        float sx=0.0f,syStick=0.0f;
        const bool stickOk=GetControllerStick(kLeftHand,sx,syStick);
        const float input=stickOk?pole::OrbitInput(sx):0.0f;
        if (input==0.0f) g_orbit.refused=false;   // the push ended: a new push may try again
        // (2) the measured turn
        if (g_orbit.measuring) {
            if (!bodyPositionValid) { g_orbit.measuring=false; stop("the walk body position became unreadable",true); OrbitEndLine("body unread"); }
            else {
                const Vec3 r{bodyPosition.x-g_orbit.c.x,0.0f,bodyPosition.z-g_orbit.c.z};
                const float deg=pole::AngleAboutY(g_orbit.prevRadial,r)*57.29578f;
                if (!std::isfinite(deg) || std::fabs(deg)>pole::kOrbitMaxStepDeg) {
                    g_orbit.measuring=false;
                    char why[96]; std::snprintf(why,sizeof(why),"a measured step of %.1f deg in one tick (a teleport?)",deg);
                    stop(why,true); OrbitEndLine("a jump in the body's angle - not queued");
                } else {
                    // trace 20261205_1850: owed to the view, paid below 35 ms behind (was: queued whole - the 50 / s staircase, RUN PO1)
                    pole::SpreadAdd(g_spread,deg*static_cast<float>(g_orbit.sense),qpcS);
                    g_orbit.measDeg+=deg*static_cast<float>(g_orbit.sense);
                    g_orbit.prevRadial=r;
                    if (!g_orbit.on && now-g_orbit.stopAt>pole::kOrbitTrailMs) { g_orbit.measuring=false; OrbitEndLine("the stick let go"); }
                }
            }
        }
        {   // trace 20261205_1850: this tick's share of the measured turn - every tick, also after the measuring ends, until nothing is owed
            const float pay=pole::SpreadTake(g_spread,qpcS);
            if (pay!=0.0f) OrbitQueueView(pay);
        }
        // (3) the command
        const bool want=input!=0.0f && !g_orbit.refused && poleHeld && !frame.poleJump && !frame.poleDrop && !g_cu.active && frame.allowed;
        if (!want) stop("",false);
        if (want && !g_orbit.on) {
            const char* why=nullptr;
            uintptr_t owner=0; int kind=-1; bool twoOwners=false;
            for (int i=0;i<2;++i) if (poleHeld&(1u<<i)) {
                const uintptr_t o=static_cast<uintptr_t>(g_heldGeometry[i].poleOwner);
                if (owner && o!=owner) twoOwners=true;
                owner=o; kind=g_heldGeometry[i].poleKind;
            }
            Vec3 lo{},hi{},c{};
            float r0=0.0f,anchorD[2]={NAN,NAN},range[2]={NAN,NAN};
            int sense=0;
            Vec3 rw{};
            {   // the head's horizontal RIGHT in the world, mapped exactly as frame.headForward (:2268)
                const XrQuaternionf q=head.pose.orientation;
                const float rx=1.0f-2.0f*(q.y*q.y+q.z*q.z), rz=2.0f*(q.x*q.z-q.w*q.y);
                rw={rx*cy+rz*sy,0.0f,-rx*sy+rz*cy};
            }
            if (held&~poleHeld) why="a LEDGE hold is active too (a turn needs every hold on the pole)";
            else if (twoOwners) why="the hands hold two different climbables";
            else if (kind!=1) why=kind==0?"a LADDER (the game does not turn on ladders either)":"not a pipe / pole (kind unread)";
            else if (!ClimbTurnLive()) why="the camyaw detour is not live - the view cannot turn (see the camyaw D2 / snap ARMED lines)";
            else if (!bodyPositionValid) why="the walk body position is unread";
            else if (!frame.headForwardValid || (sense=pole::TurnSense(frame.headForward,rw))!=-1)
                why=!frame.headForwardValid?"the head's facing is not valid (looking straight up / down)":
                    "*** the turn-sense check FAILED (head forward x right is not -1 in the hands' mapping) - not turning ***";
            else if (!PoleBox(owner,lo,hi)) why="the pole's world box is unreadable";
            else {
                c={0.5f*(lo.x+hi.x),0.0f,0.5f*(lo.z+hi.z)};
                for (int i=0;i<2;++i) if (poleHeld&(1u<<i)) {
                    const Vec3 a=g_logic.hold[i].anchor;
                    anchorD[i]=std::sqrt((a.x-c.x)*(a.x-c.x)+(a.z-c.z)*(a.z-c.z));
                    if (!(anchorD[i]<=pole::kOrbitMaxAnchorM)) why="a held point is more than 0.25 m from the box centre (the box is not centred on the pole)";
                }
                r0=std::sqrt((bodyPosition.x-c.x)*(bodyPosition.x-c.x)+(bodyPosition.z-c.z)*(bodyPosition.z-c.z));
                if (!why && !(r0>=pole::kOrbitMinRadiusM && r0<=pole::kOrbitMaxRadiusM))
                    why=r0<pole::kOrbitMinRadiusM?"the body is on the pole's centre line (< 0.15 m)":"the body is more than 1.2 m from the pole's centre";
                Read(owner+896,range[0]); Read(owner+900,range[1]);   // m_MinMaxRotAngle (ENGINE_ARCH §4d) - LOG ONLY, never used
            }
            if (why) {
                if (!g_orbit.refused && g_orbitLines<200) {
                    ++g_orbitLines;
                    LOG("[CLIMBPOLE] TURN REFUSED - %s | stick %+.2f | holds %u (pole %u) | kind %d | box (%.2f %.2f %.2f)..(%.2f %.2f %.2f) | "
                        "held points %.3f / %.3f m from its centre | body %.2f m from it",why,sx,held,poleHeld,kind,lo.x,lo.y,lo.z,hi.x,hi.y,hi.z,
                        anchorD[0],anchorD[1],r0);
                }
                g_orbit.refused=true;
            } else {
                if (g_orbit.owner && g_orbit.owner!=owner) {   // another climbable: the old turn's view is finished at once first
                    if (g_orbit.measuring) { g_orbit.measuring=false; OrbitEndLine("a turn started on another climbable"); }
                    const float rest=pole::SpreadFlush(g_spread);
                    if (rest!=0.0f) OrbitQueueView(rest);
                    g_spread={};
                }
                const float trailMeas=g_orbit.measuring?g_orbit.measDeg:0.0f;
                if (!g_orbit.measuring) { PoleOrbit fresh{}; g_orbit=fresh; }
                g_orbit.on=true; g_orbit.owner=owner; g_orbit.c=c; g_orbit.r0=r0; g_orbit.sense=sense; g_orbit.startAt=now;
                if (!g_orbit.measuring) {
                    g_orbit.measuring=true;
                    g_orbit.prevRadial={bodyPosition.x-c.x,0.0f,bodyPosition.z-c.z};
                }
                if (g_orbitLines<200) {
                    ++g_orbitLines;
                    LOG("[CLIMBPOLE] TURN start (stick %+.2f, %.0f deg/s at full stick) on the PIPE / POLE %p | box (%.2f %.2f %.2f)..(%.2f %.2f %.2f), "
                        "width %.2f x %.2f m, centre (%.2f %.2f) | body %.2f m from it | held points %.3f / %.3f m from it | the pole's own range "
                        "+896 / +900 = %.1f / %.1f (log only, not used) | turn sense %d (expected -1) | holds %u%s",sx,pole::kOrbitDegPerS,
                        reinterpret_cast<void*>(owner),lo.x,lo.y,lo.z,hi.x,hi.y,hi.z,hi.x-lo.x,hi.z-lo.z,c.x,c.z,r0,anchorD[0],anchorD[1],
                        range[0],range[1],sense,held,trailMeas!=0.0f?" (resumed inside the previous turn's trailing window)":"");
                }
            }
        }
        if (g_orbit.on) {
            // trace 20261205_1850 (RUN PO1 shortfall): a RATE, held by each 20 ms physics step - tangential |r| w + a slow capped pull to r0
            // (was (target - body) / tick dt: the radius error closed in one tick, 2.6x per step, unstable into the 4 m/s cap)
            const float phi=pole::OrbitStepAngle(input,g_orbit.sense,frame.dtS);
            Vec3 v{};
            if (!bodyPositionValid || !pole::OrbitVelocity(bodyPosition,g_orbit.c,g_orbit.r0,pole::OrbitRate(input,g_orbit.sense),v)) {
                stop(!bodyPositionValid?"the walk body position became unreadable":"the body reached the pole's centre line",true);
            } else {
                v.y=frame.poleSlide?frame.liftVelocity.y:0.0f;   // a light-grip slide at the same time keeps its own descent
                frame.poleOrbit=true; frame.liftVelocity=v;
                g_orbit.cmdDeg+=phi*57.29578f*static_cast<float>(g_orbit.sense);
                ++g_orbit.ticks;
            }
        }
    }
    {   // The open side, once per hold, at its first blocked pull (the hold that was active last tick).
        const int h=g_logic.activeHand;
        if (h>=0 && h<2) {
            const Hold& hold=g_logic.hold[h];
            if (!hold.active || g_open[h].holdOrder!=hold.order) g_open[h]={};
            if (hold.active && frame.bodyBlockedUp && bodyPositionValid && !hold.swingDirSet && !g_open[h].tried &&
                Length(hold.edgeDir)>0.5f)
                OpenSide(local,h,hold,bodyPosition);
            frame.openDirValid=g_open[h].valid; frame.openDir=g_open[h].dir;
        }
    }
    const Out out=Step(g_logic,frame);
    {   // trace 20261128_1430 B3: how far the head is turned from the held wall, for the body's turn during the hold (boneblend Before).
        float dot=NAN;
        if (out.heldMask && frame.headForwardValid) {
            const int ah=out.activeHand>=0 ? out.activeHand : ((out.heldMask&1u) ? 0 : 1);
            const Vec3 w=g_logic.hold[ah].wallOut;
            if (Length(w)>0.5f) dot=-(frame.headForward.x*w.x+frame.headForward.z*w.z);
        }
        LONG bits; std::memcpy(&bits,&dot,sizeof(bits));
        InterlockedExchange(&g_headIntoWallBits,bits);
    }
    if (out.activeHand>=0) commandReceipt=static_cast<ULONGLONG>(frame.hand[out.activeHand].sampledAtS*1000.0+0.5);
    // trace 20261127_1905: a launch armed by Step is applied here. trace 20261127_1925: through the game's own ForceLogicJump +D4D330
    // (ENGINE_ARCH §15) - the argument shape of its look jump +DD5C00 (vector m/s, height-like a2, a4 -1, state 24). SetLinearVel was
    // servoed away by the walk (RUN CL13).
    if (out.launchValid && nativeOK) {
        uintptr_t move=0, mvt=0; int stateBefore=-1, stateAfter=-1; float height=0; bool called=false, faulted=false;
        const char* why="";
        height=out.launchVel.y>0 ? (out.launchVel.y*out.launchVel.y)/(2.0f*9.8f) : 0.0f;
        if (height>2.0f) height=2.0f;
        if (!Read(native.player+2976,move) || !move || !Read(move,mvt) || !mvt) why="PlayerDI+2976 unreadable";
        else {
            if (mvt!=g_moveVtable) {
                char name[96]{};
                if (RttiClassNameOf(move,name,sizeof(name)) && std::strcmp(name,"MoveController")==0) g_moveVtable=mvt;
            }
            if (mvt!=g_moveVtable) why="PlayerDI+2976 is not MoveController";
            else {
                Read(move+448,stateBefore);
                const float vec[3]={out.launchVel.x,out.launchVel.y,out.launchVel.z};
                called=CallForceLogicJump(move,height,vec);
                faulted=!called;
                Read(move+448,stateAfter);
            }
        }
        // trace 20261127_2000 W1: zero air control for the flight (the game's own setter, our owner token).
        float acBefore=NAN, acAfter=NAN; bool acSet=false;
        const float var202=called ? MpVar(native.player,202) : NAN;
        // trace 20261127_2045 W6: the flight uses the game's own climb-jump air control (var 202, live) so the stick still nudges.
        const float acFlight=std::isfinite(var202) ? std::fmin(std::fmax(var202,0.0f),1.0f) : 0.0f;
        // trace 20261127_2230 W3: an UP-JUMP leaves the walk's own air control alone - the stick steers it like a normal jump (Jay: "they
        // also need the stick to function so a player can land on something"). Push-offs keep the var 202 flight and its restore.
        // trace 20261129_2140: a pole jump straight up (kind 8) is an up-jump too; along the look (9) flies as a push-off.
        const bool upJump=out.launchKind==1 || out.launchKind==pole::kKindPoleUp;
        if (called) g_flight={true,move,now,stateAfter==24};   // trace 20261127_2215 W6
        if (called && upJump) { Read(native.full+2732,acBefore); acAfter=acBefore; }
        if (called && !upJump) {
            Read(native.full+2732,acBefore);
            acSet=CallAirControl(native.player,acFlight,2.0f);
            Read(native.full+2732,acAfter);
            if (acSet) {
                if (!g_air.active) g_air.before=acBefore;
                g_air.active=true; g_air.player=native.player; g_air.full=native.full; g_air.move=move; g_air.at=now;
                g_air.sawJump=stateAfter==24;
            }
        }
    }
    // trace 20261127_2215 W6: the launch flight (the grab window) ends on the same three events.
    if (g_flight.active) {
        int st=-1;
        const bool haveSt=g_flight.move && Read(g_flight.move+448,st);
        if (haveSt && st==24) g_flight.sawJump=true;
        if (out.acquiredMask || (haveSt && g_flight.sawJump && st!=24) || now-g_flight.at>2000) g_flight={};
    }
    // trace 20261127_2000 W2: the flight ends on the first of a grab, leaving jump state 24, or 2 s.
    if (g_air.active) {
        int st=-1;
        const bool haveSt=g_air.move && Read(g_air.move+448,st);
        if (haveSt && st==24) g_air.sawJump=true;
        if (out.acquiredMask) AirRestore("a hand grabbed");
        else if (haveSt && g_air.sawJump && st!=24) AirRestore(st==0?"left jump state 24 -> 0":(st==3?"left jump state 24 -> 3":"left jump state 24"));
        else if (now-g_air.at>2000) AirRestore("2 s");
    }
    for (int i=0;i<2;++i) {
        if (out.acquiredMask&(1u<<i)) {
            if (g_mt[i].token) g_mt[i].acquired=true;   // the claimed press became a hold (ZipFind reads g_mt)
            g_heldGeometry[i]=frame.hand[i].ledge;
            g_drawOff[i]={};
            g_ladderHand[i]={};
            g_ladderTop[i]={};   // trace 20261201_2000
            // [PROBE: CLIMBPOLE] gate=climbing_enable  site=HEADSET  log-only=no
            // trace 20261130_1120: a LADDER hold's drawn hand onto the ladder (its face, a rung, inside its width); the motor's anchor is
            // unchanged. trace 20261130_1200: every rung (0.30 m). trace 20261130_1300 (Jay: "Latched to centre palm ... Turn from the
            // games clip relative to the ladder, fingers with the ladder grip"): the drawn point is the rung point under the PALM and the
            // hand takes the GAME's ladder grip there (ladder_hold.inc via LadderHandFrame; boneblend.cpp ClimbLadderHand / LadderFingersApply).
            // One LADDER HAND line per ladder grab (first 40), every refusal named.
            if (g_heldGeometry[i].pole && g_heldGeometry[i].poleKind==0) {
                static unsigned s_ladderHandLines=0;
                const LedgeCandidate& lc=g_heldGeometry[i];
                Vec3 n{lc.ladderFwd.x,0,lc.ladderFwd.z}; const float nl=Length(n); if (nl>0.5f) n=Mul(n,1.0f/nl);
                // away from the climber = the side of the face plane the body is NOT on (the hand's side when the body is unread)
                const Vec3 from=bodyPositionValid?bodyPosition:out.anchor[i];
                const float climberSide=(from.x-lc.ladderTop.x)*n.x+(from.z-lc.ladderTop.z)*n.z;
                const float awaySign=!(nl>0.5f)||!std::isfinite(climberSide)?0.0f:(climberSide<0.0f?1.0f:(climberSide>0.0f?-1.0f:0.0f));
                Vec3 drawn{}; int step=-1;
                const bool placed=lc.ladderGeom && pole::LadderDrawPoint(out.anchor[i],lc.ladderTop,lc.ladderFwd,lc.ladderLo,lc.ladderHi,
                    0.0f,0.0f,0.0f,drawn,step);
                if (placed) g_drawOff[i]=Sub(drawn,out.anchor[i]);
                const int rigSide=i==1?0:1;   // climbing hand 1 = right = rig side 0
                LadderHandW lh{};
                const bool grip=placed && pole::LadderHandFrame(lc.ladderFwd,awaySign,kLadderHold[rigSide],lh.rot,lh.off);
                if (grip) { lh.on=true; g_ladderHand[i]=lh; }
                // trace 20261201_2000: the top-exit inputs (the GAME's top-step rule fields read from the held LadderDI, SEH-guarded)
                if (grip) {
                    LadderTopW t{};
                    t.valid=true; t.step=step; t.face=drawn; t.into=Mul(n,awaySign>0.0f?1.0f:-1.0f); t.boxTopY=lc.ladderHi.y;
                    unsigned char leave=0; int blocked=-1;
                    const uintptr_t ladder=static_cast<uintptr_t>(lc.poleOwner);
                    t.readOk=ladder && Read(ladder+kLadderCanLeaveUpOff,leave) && Read(ladder+kLadderBlockedRungOff,blocked);
                    t.canLeaveUp=t.readOk && leave!=0; t.blockedRung=t.readOk?blocked:0;   // unread = refused (blocked 0)
                    g_ladderTop[i]=t;
                }
                if (s_ladderHandLines<40) {
                    ++s_ladderHandLines;
                    const Vec3 side{-n.z,0,n.x}, d=g_drawOff[i];
                    LOG("[CLIMBPOLE] LADDER HAND %d %s | rung %d down from the top rung y %.2f (rungs %.2f m) | GAME GRIP %s (climber side: away %+.0f "
                        "from the %s; hand origin from the palm point (%.3f %.3f %.3f)) | moved: depth %.3f m, sideways %.3f m, up %.3f m | the ladder's "
                        "position (%.2f %.2f %.2f) forward (%.2f %.2f %.2f), box (%.2f %.2f %.2f)..(%.2f %.2f %.2f)",
                        i,placed?"drawn ON the ladder":(!lc.ladderGeom?"*** position / forward UNREAD - drawn at the controller as before ***":
                        "*** LadderDrawPoint refused (flat forward / NaN / bad box) - drawn at the controller as before ***"),
                        step,lc.ladderTop.y,pole::kLadderRungM,
                        grip?"ON":(!placed?"*** off: not placed ***":"*** off: no climber side (on the plane / unreadable) - the palm pin, the wrist's turn ***"),
                        awaySign,bodyPositionValid?"body's side":"hand's side (body UNREAD)",lh.off.x,lh.off.y,lh.off.z,
                        d.x*n.x+d.z*n.z,d.x*side.x+d.z*side.z,d.y,
                        lc.ladderTop.x,lc.ladderTop.y,lc.ladderTop.z,lc.ladderFwd.x,lc.ladderFwd.y,lc.ladderFwd.z,
                        lc.ladderLo.x,lc.ladderLo.y,lc.ladderLo.z,lc.ladderHi.x,lc.ladderHi.y,lc.ladderHi.z);
                }
            }
            // [PROBE: CLIMBPOLE] gate=climbing_enable  site=HEADSET  log-only=yes
            // trace 20261129_2140: each pole grab (first 200 [CLIMBPOLE] lines) with OUR static-surface ray on the same line beside it.
            if (g_heldGeometry[i].pole && g_poleLines++<200) {
                const LedgeCandidate& pc=g_heldGeometry[i];
                RayHit our{}; int piece=-1;
                const bool byBox=Length(Sub(pc.front.rayTo,pc.front.rayFrom))<0.001f;   // trace 20261129_2230: ProbeLadder's grab
                const bool any=!byBox && OurRayOnLine(local,pc.front.rayFrom,pc.front.rayTo,our,piece);
                LOG("[CLIMBPOLE] GRAB hand %d on the %s %p - %.3f m from the hand, at feet+%.2f m | its world extents y %.2f..%.2f (feet %.2f m above "
                    "its bottom) | holds %u (the other a %s) | OUR static-surface ray on the same line: %s",i,PoleKindName(pc.poleKind),
                    reinterpret_cast<void*>(static_cast<uintptr_t>(pc.poleOwner)),Length(Sub(pc.front.point,frame.hand[i].worldPos)),
                    bodyPositionValid?pc.front.point.y-(bodyPosition.y-climbup::kFeetBelowCentreM):NAN,pc.poleYLo,pc.poleYHi,
                    bodyPositionValid&&std::isfinite(pc.poleYLo)?bodyPosition.y-climbup::kFeetBelowCentreM-pc.poleYLo:NAN,out.heldMask,
                    !(out.heldMask&(1u<<(1-i)))?"free hand":(g_logic.hold[1-i].pole?"pole hold":"LEDGE hold"),
                    byBox?"none - grabbed by the game's ladder target's box (no ray)":
                    !any?"NO HIT":(our.staticSurface?"hit, ACCEPTED as static":"hit, REFUSED as not static"));
            }
            if (ResetFallHeight(local)) ++g_cuFallResets;   // trace 20261129_1945 (2c D4): a landing counts from this hold
            g_pullStart[i]={};
            if (bodyPositionValid)
                g_pullStart[i]={bodyPosition.y,frame.hand[i].trackingPos.y,true};
            AcquireSRWLockExclusive(&g_resLock);
            g_intent[i].Consume(frame.hand[i].acquirePress);
            ReleaseSRWLockExclusive(&g_resLock);
            if (descending && frame.hand[i].acquirePress)
                LOG("[CLIMB] falling catch hand=%d press-age=%llums speed=%.2fm/s swept=%d",
                    i,now-pressedAt[i],bodyVelocity.y,frame.hand[i].ledge.swept);
            PulseController(static_cast<Hand>(i),0.35f,40);
        } else if (out.releasedMask&(1u<<i)) { g_heldGeometry[i]={}; g_pullStart[i]={}; g_drawOff[i]={}; g_ladderHand[i]={}; g_ladderTop[i]={}; }
    }
    mantle::Input mantleInput{};
    mantle::Input nativeInput{};   // test 11: the hand whose held edge is the game's own ledge now
    // trace 20261129_2140: a pole hold has no climb-up and no mantle gesture (its top is climbed off from a real ledge grabbed there).
    for (int i=0;i<2;++i) if ((out.heldMask&(1u<<i)) && g_pullStart[i].valid && bodyPositionValid && !g_logic.hold[i].pole) {
        const auto& h=frame.hand[i];
        // A larger pull on the other hand cannot hide a current finishing pose.
        auto candidateInput=MeasureMantlePull(h,headWorld,out.anchor[i],bodyPosition.y,nativeSurface,i);
        candidateInput.tracked=PoseProblem(h,frame,Config{})==ReleaseReason::None;
        candidateInput.contactValid=(out.acquiredMask&(1u<<i))!=0 || h.anchorValid;
        {   // trace 20261127_2130 W4: the head's horizontal facing against into-the-wall (-wallOut); NAN = not known (no gate).
            const Vec3 w=g_logic.hold[i].wallOut;
            candidateInput.headWallDot=(frame.headForwardValid && Length(w)>0.5f) ?
                -(frame.headForward.x*w.x+frame.headForward.z*w.z) : NAN;
        }
        // [PROBE: CLIMBUP] gate=climbing_enable  site=HEADSET  log-only=no
        // trace 20261129_1945 E3 (Jay: "base it of X distance moved from the initial grab" + "We want to skip the games animation"): the
        // hand pulled climbup::kStartPullM down from its grab point, on a held wall, the head facing it, starts the climb-up - room on top
        // first, once per hold (for every hand holding then). Our motor then carries the body in climbup::kLiftDurationS.
        {
            const Hold& hold=g_logic.hold[i];
            const bool haveWall=Length(hold.wallOut)>0.5f;
            // [LOADBEARING: climbup_two_hands] (trace 20261204_1710): the pull-up starts only with BOTH hands holding, on 0.45 m pulled
            // since both were on. Without it a one-handed push-off wind-up starts a pull-up, and its release sends the body straight up
            // (RUN BA1: 11 of 47 starts cut by a let-go within 160 ms, each an UP-JUMP). A let-go still ends a running pull-up (the launch).
            const bool bothHeld=(out.heldMask&3u)==3u;
            if (!bothHeld || g_cuBothOrder[i]!=hold.order || !std::isfinite(g_cuBothBase[i])) {
                g_cuBothBase[i]=bothHeld && std::isfinite(candidateInput.pullDownM) ? candidateInput.pullDownM : NAN;
                g_cuBothOrder[i]=hold.order;
            }
            const float twoHandPullM=std::isfinite(g_cuBothBase[i]) ? candidateInput.pullDownM-g_cuBothBase[i] : NAN;
            if (!g_cu.active && climbup::ShouldStart(twoHandPullM,candidateInput.headWallDot,haveWall,
                    g_cuTriedOrder[i]==hold.order)) {
                for (int k=0;k<2;++k) if (g_logic.hold[k].active) g_cuTriedOrder[k]=g_logic.hold[k].order;
                const Vec3 into={-hold.wallOut.x,0,-hold.wallOut.z};
                auto cast=[local](Vec3 a,Vec3 b,RayHit& hit){ return Cast(local,a,b,hit); };
                // test 51: a pole's narrow top - the room is looked for over its middle, the body goes there
                const float lip3[3]={out.anchor[i].x,out.anchor[i].y,out.anchor[i].z}; float mid3[3];
                const bool narrow=bodyPositionValid && LeapTopMiddle(lip3,mid3);
                const Vec3 roomLip=narrow ? Sub(Vec3{mid3[0],out.anchor[i].y,mid3[2]},Mul(into,climbup::kLandingInM)) : out.anchor[i];
                const climbup::Room room=climbup::RoomOnTop(roomLip,into,cast);
                const climbup::Fit fit=narrow ? climbup::Fit{} : climbup::BodyFit(out.anchor[i],into,cast);
                if (!narrow && (fit.tight || room!=climbup::Room::Stand)) {
                    const bool crouchRoom=room!=climbup::Room::None && fit.clearM>=climbup::kCrouchRoomM;
                    climbup::NativeStart(g_cuNative,hold.order,out.anchor[i],into,crouchRoom,now);
                    if (g_cuLines++<200)
                        LOG("[CLIMBUP] TIGHT - %.2f m clear for the body over the ledge (a roof / window) -> the game's own climb is asked | target %d | %s hand, %s",
                            fit.clearM,candidateInput.targetMatches?1:0,i==0?"LEFT":"RIGHT",Length(hold.edgeDir)>0.5f?"its edge known":"NO edge known (a wall / bar)");
                } else if (room==climbup::Room::None) {
                    g_cuNoRoomOrder=hold.order;
                    ++g_cuNoRoom;
                    if (g_cuLines++<200)
                        LOG("[CLIMBUP] NO ROOM on top (under %.2f m clear over the landing spot) - keep hanging; let go and grab again to retry",
                            climbup::kCrouchRoomM);
                } else {
                    ++g_cuStarts;
                    const Vec3 feet={bodyPosition.x,bodyPosition.y-climbup::kFeetBelowCentreM,bodyPosition.z};
                    climbup::Start(g_cu,out.anchor[i],into,room==climbup::Room::Crouch,now);
                    if (narrow) {
                        climbup::SetMid(g_cu,{mid3[0],mid3[1],mid3[2]},bodyPosition);
                        LOG("[LEAP] CLIMB-UP onto a leap point - the body %.2f m from its middle, the feet %.2f m under the top",g_cu.midFrom,out.anchor[i].y-feet.y);
                    }
                    climbup::SetBack(g_cu,feet);
                    g_cu.speedMps=climbup::LiftSpeed(g_cu,feet,bodyPosition);
                    g_cuInput=candidateInput;
                }
            }
        }
        if (candidateInput.targetMatches && candidateInput.tracked && candidateInput.contactValid) nativeInput=candidateInput;
        const bool finishes=candidateInput.targetMatches && mantle::InFinishPose(candidateInput);
        const bool previousFinishes=mantleInput.targetMatches && mantle::InFinishPose(mantleInput);
        if (mantleInput.hand>=0 && ((!finishes && previousFinishes) ||
            (finishes==previousFinishes && candidateInput.pullDownM<=mantleInput.pullDownM))) continue;
        mantleInput=candidateInput;
    }
    mantleInput.enabled=ClimbingEnable;
    mantleInput.allowed=frame.allowed && g_transfer.hand<0 && !mismatch;
    mantleInput.holding=out.heldMask!=0;
    mantleInput.context=frame.playerGeneration ^ (head.epoch<<32);
    mantleInput.nowMs=now;
    mantleInput.allGripsOpen=frame.hand[0].tracked && frame.hand[1].tracked &&
        frame.hand[0].squeeze<=Config{}.gripOff && frame.hand[1].squeeze<=Config{}.gripOff;
    if (!out.heldMask) mantleInput.tracked=frame.hand[0].tracked && frame.hand[1].tracked;
    // [PROBE: CLIMBUP] gate=climbing_enable  site=HEADSET  log-only=no
    // trace 20261129_1945 E3: the climb-up, each tick while it runs. Done = the holds end without a launch, the body stands on the top
    // (gravity comes back with no motor step); Stall = the jump-press fallback (Jay: "Keep the jump press climb-up as a fallback for the
    // time being") only when the old gesture passes now, else the hold continues 1:1; no hold left (a let-go before the lip, or another
    // release rule) = it ends. Runs after the mantle input (the fallback needs it), before the gate.
    // [PROBE: CLIMBUP] gate=climbing_enable  site=HEADSET  log-only=no
    // trace 20261201_2000 (Jay after RUN CL38: "I tried pushing myself up like I would with other climbs, which didn't work"): a LADDER hold
    // on its top two rungs starts OUR climb-up with the ledge path's trigger (climbup::ShouldStart: kStartPullM of pull, facing the ladder),
    // only where the GAME lets the player leave at the top (pole::LadderTopLip: m_CanLeaveUp, m_BlockedRung < 0). The lip = the box top
    // at the drawn face point, into = away from the climber; the room test and the lift are the ledge climb-up's, unchanged.
    for (int i=0;i<2 && !g_cu.active;++i) {
        const LadderTopW& lt=g_ladderTop[i];
        if (!(out.heldMask&(1u<<i)) || !g_logic.hold[i].active || !g_logic.hold[i].pole || !g_ladderHand[i].on || !lt.valid ||
            !g_pullStart[i].valid || !bodyPositionValid) continue;
        const Hold& hold=g_logic.hold[i];
        const float pull=g_pullStart[i].trackingY-frame.hand[i].trackingPos.y;
        const float facing=frame.headForwardValid ? frame.headForward.x*lt.into.x+frame.headForward.z*lt.into.z : NAN;
        if (!std::isfinite(pull) || !climbup::ShouldStart(pull,facing,true,g_cuTriedOrder[i]==hold.order)) continue;
        for (int k=0;k<2;++k) if (g_logic.hold[k].active) g_cuTriedOrder[k]=g_logic.hold[k].order;
        Vec3 lip{};
        const pole::LadderTopWhy why=pole::LadderTopLip(lt.step,lt.canLeaveUp,lt.blockedRung,lt.boxTopY,lt.face,lt.into,lip);
        if (why!=pole::LadderTopWhy::Ok) {
            if (g_cuLines++<200)
                LOG("[CLIMBUP] LADDER pull %.3f m on rung %d - NOT started: %s | keep climbing / hanging, A still jumps off",
                    pull,lt.step,pole::LadderTopWhyName(why));
            continue;
        }
        auto cast=[local](Vec3 a,Vec3 b,RayHit& hit){ return Cast(local,a,b,hit); };
        const climbup::Room room=climbup::RoomOnTop(lip,lt.into,cast);
        if (room==climbup::Room::None) {
            g_cuNoRoomOrder=hold.order;
            ++g_cuNoRoom;
            if (g_cuLines++<200)
                LOG("[CLIMBUP] LADDER NO ROOM on top (under %.2f m clear over the landing spot) - keep hanging; let go and grab again to retry",
                    climbup::kCrouchRoomM);
            continue;
        }
        ++g_cuStarts;
        const Vec3 feet={bodyPosition.x,bodyPosition.y-climbup::kFeetBelowCentreM,bodyPosition.z};
        climbup::Start(g_cu,lip,lt.into,room==climbup::Room::Crouch,now);
        g_cu.speedMps=climbup::LiftSpeed(g_cu,feet,bodyPosition);
        g_cuInput={};
    }
    if (g_cu.active) {
        const bool crouchRun=g_cu.crouch;
        if (crouchRun && !g_cu.back) PhysCrouchForceUntil(now+300);
        if (!out.heldMask) {
            ++g_cuReleased;
            g_cu={};
        } else if (g_cu.back) {   // test 11: back where the lift began -> the game is asked
            const Vec3 feet={bodyPosition.x,bodyPosition.y-climbup::kFeetBelowCentreM,bodyPosition.z};
            if (!bodyPositionValid || climbup::BackDone(g_cu,feet,now)) {
                uint64_t order=0;
                for (int k=0;k<2;++k) if (g_logic.hold[k].active) order=g_logic.hold[k].order;
                const Vec3 lip=g_cu.lip, into=g_cu.into;
                g_cu={};
                climbup::NativeStart(g_cuNative,order,lip,into,false,now);
            }
        } else if (bodyPositionValid) {
            const Vec3 feet={bodyPosition.x,bodyPosition.y-climbup::kFeetBelowCentreM,bodyPosition.z};
            const bool commanded=Length(out.desiredVelocity)>0.0f;
            const climbup::Verdict v=climbup::Tick(g_cu,feet,bodyPosition,commanded,now);
            if (v==climbup::Verdict::Done) {
                ++g_cuDones;
                if (g_cu.haveMid) { const float m3[3]={g_cu.mid.x,g_cu.mid.y,g_cu.mid.z}; LeapOnTop(m3); }
                if (crouchRun) g_cuCrouchTailUntil=now+1500;
                EndMantle("climb-up done",false,frame);
                // No motor command survives the climb-up (this tick skips Publish): the physics step makes no further write, so the
                // gravity lease it restored stays restored.
                AcquireSRWLockExclusive(&g_commandLock);
                g_command.mask=0; g_command.budget={};
                g_command.lift=false; g_command.liftVel={};   // trace 20261129_2000 F2
                InterlockedExchange(&g_active,0);
                ReleaseSRWLockExclusive(&g_commandLock);
                return;
            }
            if (v==climbup::Verdict::Stall) {
                ++g_cuStalls;
                const bool timedOut=now-g_cu.startMs>=climbup::kMaxLiftMs;
                // the jump-press fallback only from the old gesture's finish pose (the game's start gates expect it)
                const bool gesture=mantleInput.hand>=0 && mantleInput.targetMatches && mantle::InFinishPose(mantleInput);
                if (climbup::OnStall(gesture)==climbup::StallAction::Fallback) {
                    if (g_cuLines++<200)
                        LOG("[CLIMBUP] STALL - %s at feet %.2f m from the lip, body centre %.2f m past it (over the lip %d) - jump-press "
                            "fallback, hand %d",timedOut?"still lifting after 2000 ms":"no progress for 400 ms",feet.y-g_cu.lip.y,
                            climbup::PastLip(g_cu,bodyPosition),g_cu.overLip?1:0,mantleInput.hand);
                    g_cu={};
                    StartMantle(native,frame,out,mantleInput,cancellation,now);
                    return;
                }
                if (g_cu.canBack) {
                    if (g_cuLines++<200)
                        LOG("[CLIMBUP] STALL - %s at feet %.2f m from the lip, body centre %.2f m past it (over the lip %d) - BACK DOWN, then the game's own climb",
                            timedOut?"still lifting after 2000 ms":"no progress for 400 ms",feet.y-g_cu.lip.y,climbup::PastLip(g_cu,bodyPosition),g_cu.overLip?1:0);
                    climbup::StartBack(g_cu,now);
                } else {
                if (g_cuLines++<200)
                    LOG("[CLIMBUP] STALL - %s at feet %.2f m from the lip, body centre %.2f m past it (over the lip %d) - KEPT HOLDING (not "
                        "in the old climb-up pose: rise %.3f pull %.3f hand-below-head %.3f head-above-edge %.3f target %d) - the pull is 1:1 "
                        "again, the old climb-up gesture still works",
                        timedOut?"still lifting after 2000 ms":"no progress for 400 ms",feet.y-g_cu.lip.y,climbup::PastLip(g_cu,bodyPosition),
                        g_cu.overLip?1:0,mantleInput.bodyRiseM,mantleInput.pullDownM,mantleInput.handBelowHeadM,mantleInput.headAboveEdgeM,
                        mantleInput.targetMatches?1:0);
                g_cu={};
                }
            }
        }
    } else if (g_cuCrouchTailUntil && bodyPositionValid) {   // the crouch held after a crouched climb-up, until standing room
        const Vec3 feet={bodyPosition.x,bodyPosition.y-climbup::kFeetBelowCentreM,bodyPosition.z};
        if (now<g_cuCrouchTailUntil && !StandRoomOver(local,feet)) PhysCrouchForceUntil(now+300);
        else g_cuCrouchTailUntil=0;
    }
    // test 11: the tight place. The hold must be the one that asked (either hand: both are told at the trigger).
    if (g_cuNative.on && !g_cu.active) {
        const bool holds=(g_logic.hold[0].active && g_logic.hold[0].order==g_cuNative.order) ||
            (g_logic.hold[1].active && g_logic.hold[1].order==g_cuNative.order);
        if (!holds || !out.heldMask) {   // V1.2, 2026-12-19 12:37:37: the ask ended without a word - say who ended it
            if (g_cuLines++<200) LOG("[CLIMBUP] NATIVE climb ask ENDED after %llu ms, %d tries - the hold is gone (reason L/R=%d/%d)",
                static_cast<unsigned long long>(now-g_cuNative.sinceMs),g_cuNative.tries,static_cast<int>(out.releaseReason[0]),static_cast<int>(out.releaseReason[1]));
            g_cuNative={};
        }
        else if (mantleInput.allowed) {
            const climbup::Ask ask=climbup::NativeTick(g_cuNative,nativeInput.hand>=0,now);
            if (ask==climbup::Ask::Request) {
                if (g_cuLines++<200) LOG("[CLIMBUP] NATIVE climb asked, try %d of %d, hand %d",g_cuNative.tries,climbup::kNativeTries,nativeInput.hand);
                StartMantle(native,frame,out,nativeInput,cancellation,now);
                return;
            }
            if (ask==climbup::Ask::GiveUp) {
                const climbup::Native n=g_cuNative;
                g_cuNative={};
                const bool lift=n.crouchRoom && bodyPositionValid;
                if (g_cuLines++<200)
                    LOG("[CLIMBUP] NATIVE climb not given (%d tries) -> %s",n.tries,lift?"our crouched lift":"keep hanging; let go and grab again to retry");
                if (lift) {
                    ++g_cuStarts;
                    const Vec3 feet={bodyPosition.x,bodyPosition.y-climbup::kFeetBelowCentreM,bodyPosition.z};
                    climbup::Start(g_cu,n.lip,n.into,true,now);   // no SetBack: one way only
                    g_cu.speedMps=climbup::LiftSpeed(g_cu,feet,bodyPosition);
                }
            }
        }
    }
    // trace 20261129_1945 (2c E3): the gate is not stepped while a climb-up runs - firing would disarm it (Requested) and the old gesture
    // could not request after a kept-holding stall. Skipped ticks only reset its dwell (a gap, mantle_logic.h Step), never its arming.
    const bool gateFired=g_cu.active ? false : g_mantleGate.Step(mantleInput);
    // trace 20261129_1945 (2c E2): a hold already told "no room on top" keeps hanging (no request); no request while a climb-up runs.
    const bool noRoomHold=mantleInput.hand>=0 && g_logic.hold[mantleInput.hand].active &&
        g_cuNoRoomOrder==g_logic.hold[mantleInput.hand].order;
    // trace 20261129_2010 G2 (item 2f): on a hold with a wall direction our climb-up owns the climb - the gesture's request is withheld
    // (the stall fallback still sends it).
    const bool gestureWallHold=mantleInput.hand>=0 && g_logic.hold[mantleInput.hand].active &&
        Length(g_logic.hold[mantleInput.hand].wallOut)>0.5f;
    if (gateFired && mantleInput.hand>=0 && !g_cu.active && !noRoomHold && climbup::OldGestureMayRequest(gestureWallHold)) {
        StartMantle(native,frame,out,mantleInput,cancellation,now);
        return;
    }
    Publish(out,native,commandReceipt,cancellation,out.activeHand>=0?frame.hand[out.activeHand].poseSequence:0);
    if (g_transfer.hand>=0 && frame.hand[g_transfer.hand].transferredPress &&
        g_logic.consumedTransfer[g_transfer.hand]>=g_transfer.press) {
        EndTransfer((out.acquiredMask&(1u<<g_transfer.hand))?"physical hold acquired":"contact refused after body recreation");
    }
    if ((out.acquiredMask || out.releasedMask) && g_logEdges++<200) {
        if (((out.acquiredMask&1u) && g_heldGeometry[0].narrowBar) ||
            ((out.acquiredMask&2u) && g_heldGeometry[1].narrowBar)) {
            LOG("[CLIMB] narrow bar grip confirmed");
        }
        LOG("[CLIMB] grips acquired=%u released=%u held=%u owner=%d reason L/R=%d/%d; native motor command %.3f %.3f %.3f m/s",
            out.acquiredMask,out.releasedMask,out.heldMask,out.activeHand,static_cast<int>(out.releaseReason[0]),static_cast<int>(out.releaseReason[1]),
            out.desiredVelocity.x,out.desiredVelocity.y,out.desiredVelocity.z);
    }
}

void ClimbBeforeStep(void* fullPtr)
{
    const uintptr_t full=reinterpret_cast<uintptr_t>(fullPtr);
    if (g_observation.pending && g_observation.full==full) {
        Vec3 position{};
        if (OwnedBody(full,g_observation.body) && Read(g_observation.body+0xBC,position) && Finite(position)) {
            const Vec3 moved=Sub(position,g_observation.position);
            if (Length(moved)<1.0f) { // A native teleport is not climbing-motor evidence.
                InterlockedExchangeAdd64(&g_diag.observedUm,static_cast<LONG64>(Length(moved)*1000000.0f));
                InterlockedExchangeAdd64(&g_diag.observedUpUm,static_cast<LONG64>(moved.y*1000000.0f));
                // trace 20261127_1600b: is the commanded rise being refused? (requested > 4 mm in the window, realised < 35 % of it)
                const float req=std::fmax(0.0f,g_observation.requestedUp), got=std::fmax(0.0f,moved.y);
                g_upWinReq=g_upWinReq*0.85f+req; g_upWinGot=g_upWinGot*0.85f+got;
                InterlockedExchange(&g_upBlocked,(g_upWinReq>0.004f && g_upWinGot<0.35f*g_upWinReq)?1:0);
                // trace 20261127_1630: the sideways part - commanded horizontal length vs the realised motion along it.
                Vec3 rq=g_observation.requestedXZ; rq.y=0;
                const float sreq=Length(rq);
                const float sgot=sreq>0.00001f?std::fmax(0.0f,(moved.x*rq.x+moved.z*rq.z)/sreq):0.0f;
                g_sideWinReq=g_sideWinReq*0.85f+(std::isfinite(sreq)?sreq:0.0f); g_sideWinGot=g_sideWinGot*0.85f+(std::isfinite(sgot)?sgot:0.0f);
                InterlockedExchange(&g_sideBlocked,(g_sideWinReq>0.004f && g_sideWinGot<0.35f*g_sideWinReq)?1:0);
            }
        }
        g_observation={};
    } else if (!g_observation.pending) {
        g_upWinReq*=0.85f; g_upWinGot*=0.85f; // No motor step: the window drains, so a stale "blocked" cannot linger.
        if (g_upWinReq<=0.004f) InterlockedExchange(&g_upBlocked,0);
        g_sideWinReq*=0.85f; g_sideWinGot*=0.85f;
        if (g_sideWinReq<=0.004f) InterlockedExchange(&g_sideBlocked,0);
    }
    if (g_stranded.armed && g_stranded.full==full) {
        // trace 20261221_1215: the stranded lease's object steps again - restore it before its native step, under today's rules.
        const GravityLease s=g_stranded;
        g_stranded={};
        if (!OwnedBody(s.full,s.body)) {
            // [PROBE: CLIMB] gate=climbing_enable  site=HEADSET  log-only=yes
            LOG("[CLIMB] STRANDED DROPPED: walk %p no longer owns body %p - no write (a stale pointer is never written)",
                reinterpret_cast<void*>(s.full),reinterpret_cast<void*>(s.body));
        } else if (!SetGravity(s.body,s.previous) || !GravityMatches(s.body,s.previous)) {
            g_stranded=s; // Retry on this object's next pre-step, as the owning lease does.
            MotorFailure("native gravity restore readback failed (stranded lease)");
        } else {
            InterlockedIncrement64(&g_diag.restores);
            // [PROBE: CLIMB] gate=climbing_enable  site=HEADSET  log-only=yes
            LOG("[CLIMB] STRANDED RESTORED: walk %p body %p gravity back to %d before its native step",
                reinterpret_cast<void*>(s.full),reinterpret_cast<void*>(s.body),s.previous);
        }
    }
    if (g_restore.armed && g_restore.full==full) {
        const GravityLease restore=g_restore;
        g_restore={};
        const uintptr_t body=OwnedBody(restore.full,restore.body)?restore.body:0;
        if (GravityRestoreForStep(restore,full,body)!=RestoreAction::RestoreOwned) {
            // trace 20261222_2015: the same address with another body = the game destroyed the old walk object and its body and built a new one
            // there. A new body starts with gravity on, so nothing is owed: the lease is dropped, nothing is written, climbing goes on.
            // [PROBE: CLIMB] gate=climbing_enable  site=HEADSET  log-only=no
            LOG("[CLIMB] LEASE DROPPED: walk %p no longer owns body %p (the game rebuilt it) - no write, nothing to restore; climbing goes on",
                reinterpret_cast<void*>(restore.full),reinterpret_cast<void*>(restore.body));
        } else if (!SetGravity(restore.body,restore.previous) || !GravityMatches(restore.body,restore.previous)) {
            g_restore=restore; // Retry only on this same owning native pre-step, even after the motor is disabled.
            MotorFailure("native gravity restore readback failed");
        } else InterlockedIncrement64(&g_diag.restores);
    }
}

void ClimbAfterStep(void* fullPtr,float dt)
{
    const uintptr_t full=reinterpret_cast<uintptr_t>(fullPtr);
    if (ClimbMantlePending() && !g_restore.armed && !g_motorFault && std::isfinite(dt) && dt>0 && dt<=0.10f) {
        Native current{};
        if (NativeState(current,false) && current.full==full) {
            AcquireSRWLockExclusive(&g_commandLock);
            if (g_command.mantleRequest && g_command.full==full && g_command.body==current.body &&
                g_command.player==current.player && g_command.cancellation==g_cancel &&
                Fresh(GetTickCount64(),g_command.mantleCheckedAt,75))
                g_command.mantleAcknowledged=g_command.mantleRequest;
            ReleaseSRWLockExclusive(&g_commandLock);
        }
    }
    if (!ClimbActive() || full!=g_targetFull || g_ready!=1) return;
    const ULONGLONG now=GetTickCount64();
    const HeadSample head=Head();
    Native n{};
    if (!std::isfinite(dt) || dt<=0 || dt>0.10f || !head.allowed || !Fresh(now,head.receipt) || g_padBlocked || !NativeState(n,false) || n.full!=full) {
        ClimbCancel(!std::isfinite(dt) || dt<=0 || dt>0.10f ? "physics step: dt outside 0..0.10 s" :
                    !head.allowed ? "physics step: head not allowed" : !Fresh(now,head.receipt) ? "physics step: head stale" :
                    g_padBlocked ? "physics step: pad blocked" : "physics step: native state / walk body changed");
        return;
    }
    Command command{};
    Vec3 velocity{};
    AcquireSRWLockExclusive(&g_commandLock);
    command=g_command;
    const bool valid=command.mask && command.player==n.player && command.full==n.full && command.body==n.body &&
        command.cancellation==g_cancel && Fresh(now,command.receipt) && Finite(command.budget.remaining);
    if (valid) {
        // trace 20261127_1740: Step capped the parts. trace 20261129_2000 F2: a climb-up lift is a velocity held on every step.
        velocity=PhysicsStepVelocity(g_command.budget,command.lift,command.liftVel,dt);
    }
    ReleaseSRWLockExclusive(&g_commandLock);
    if (!valid && command.mantleRequest) return; // Handoff raced this callback before any physical write.
    if (!valid || !Finite(velocity)) { ClimbCancel("physics step: no valid command"); return; }
    // trace 20261222_2015: OwnedBody (two guarded reads) runs only when a swap finds an earlier stranded lease still pending.
    const bool strandedOwned=g_restore.armed && g_restore.full!=n.full && g_stranded.armed && OwnedBody(g_stranded.full,g_stranded.body);
    const StrandAction strand=StrandLease(g_restore,g_stranded,n.full,strandedOwned);
    if (strand==StrandAction::ReplaceGone) {
        // [PROBE: CLIMB] gate=climbing_enable  site=HEADSET  log-only=yes
        LOG("[CLIMB] STRANDED GONE: walk %p no longer owns body %p (the game destroyed it) - its pending restore is dropped, no write",
            reinterpret_cast<void*>(g_stranded.full),reinterpret_cast<void*>(g_stranded.body));
    }
    if (strand==StrandAction::Move || strand==StrandAction::ReplaceGone) {
        // trace 20261221_1215 (RUN LF1): the game swapped the player's walk object inside the one-step window after a motor step. The old
        // object's lease moves aside - ClimbBeforeStep restores it before that object steps again - and the motor goes on with this one.
        g_stranded=g_restore;
        g_restore={};
        // [PROBE: CLIMB] gate=climbing_enable  site=HEADSET  log-only=no
        LOG("[CLIMB] STRANDED: the walk object changed before its gravity restore (walk %p body %p gravity %d -> now walk %p) - kept for that "
            "object's next pre-step; climbing goes on",reinterpret_cast<void*>(g_stranded.full),reinterpret_cast<void*>(g_stranded.body),
            g_stranded.previous,reinterpret_cast<void*>(n.full));
    }
    if (g_restore.armed) { MotorFailure("previous owning body's gravity has not been restored"); return; }
    Vec3 previousVelocity{},previousForce{};
    unsigned char flags=0;
    if (!OwnedBody(n.full,n.body) || !Read(n.body+0x38,flags) || (flags&4) ||
        !Read(n.body+0xD8,previousVelocity) || !Read(n.body+0xF0,previousForce) || !Finite(previousVelocity) || !Finite(previousForce)) {
        ClimbCancel("physics step: body not ours / unreadable"); return;
    }
    const int gravityBefore=(flags&8)?0:1;
    if (command.cancellation!=g_cancel || !ClimbingEnable) return;
    // SetLinearVel's native path wakes a dynamic body when needed; SetForce can refuse unsupported bodies.
    // Readback is mandatory. Collision bits and the walk controller's mode/lock bytes are never changed.
    bool ok=SetVec(g_velocity,n.body,velocity) && SetVec(g_force,n.body,{}) && SetGravity(n.body,0);
    Vec3 actualVelocity{},actualForce{};
    ok=ok && Read(n.body+0xD8,actualVelocity) && Read(n.body+0xF0,actualForce) &&
        Finite(actualVelocity) && Finite(actualForce) && Length(Sub(actualVelocity,velocity))<0.001f && Length(actualForce)<0.001f && GravityMatches(n.body,0);
    if (!ok) {
        if (OwnedBody(n.full,n.body)) {
            SetVec(g_velocity,n.body,previousVelocity); SetVec(g_force,n.body,previousForce); SetGravity(n.body,gravityBefore);
            if (!GravityMatches(n.body,gravityBefore)) { g_restore={n.full,n.body,gravityBefore,true}; }
        }
        MotorFailure("native velocity/force/gravity mutation refused or readback failed");
        return;
    }
    if (command.cancellation!=g_cancel || !ClimbingEnable) {
        // A render/pad cancellation raced this native call. Roll back on this owning physics callback.
        SetVec(g_velocity,n.body,previousVelocity); SetVec(g_force,n.body,previousForce); SetGravity(n.body,gravityBefore);
        if (!GravityMatches(n.body,gravityBefore)) { g_restore={n.full,n.body,gravityBefore,true}; MotorFailure("cancelled step gravity restore failed"); }
        return;
    }
    g_restore.full=n.full; g_restore.body=n.body; g_restore.previous=gravityBefore; g_restore.armed=true;
    InterlockedIncrement64(&g_diag.motorSteps);
    if (Length(velocity)>0.001f) InterlockedIncrement64(&g_diag.motorMoving);
    InterlockedExchangeAdd64(&g_diag.requestedUm,static_cast<LONG64>(Length(velocity)*dt*1000000.0f));
    Vec3 position{};
    if (Read(n.body+0xBC,position) && Finite(position)) g_observation={n.full,n.body,position,true,velocity.y*dt,Vec3{velocity.x*dt,0,velocity.z*dt}};
}

bool ClimbAimAnchor(uintptr_t player,float out[3],float edge[3])
{
    if (!out || !edge || !player || !ClimbingEnable || g_motorFault) return false;
    AcquireSRWLockShared(&g_commandLock);
    const bool valid=g_command.aimValid && g_command.player==player && g_command.cancellation==g_cancel &&
        Fresh(GetTickCount64(),g_command.aimAt,150) && Finite(g_command.aim);
    if (valid) {
        out[0]=g_command.aim.x; out[1]=g_command.aim.y; out[2]=g_command.aim.z;
        const Vec3 e=Finite(g_command.aimEdge)?g_command.aimEdge:Vec3{};
        edge[0]=e.x; edge[1]=e.y; edge[2]=e.z;
    }
    ReleaseSRWLockShared(&g_commandLock);
    return valid;
}

bool ClimbHandPin(int rigSide,float worldGrip[3])
{
    if (!worldGrip || (rigSide!=0 && rigSide!=1) || !ClimbActive()) return false;
    const int hand=rigSide==0?1:0;
    AcquireSRWLockShared(&g_commandLock);
    const bool valid=(g_command.mask&(1u<<hand)) && Fresh(GetTickCount64(),g_command.receipt) && g_command.cancellation==g_cancel;
    if (valid) { const Vec3 p=g_command.draw[hand]; worldGrip[0]=p.x; worldGrip[1]=p.y; worldGrip[2]=p.z; }   // trace 20261130_1120
    ReleaseSRWLockShared(&g_commandLock);
    return valid;
}

// trace 20261130_1300: a LADDER hold's hand in the GAME's ladder grip - the hand bone origin (pos) and rotation (rot, 3x3 row-major, basis
// in the COLUMNS), world. The same validity as ClimbHandPin plus the hold's handMask bit. Any thread (the rig solve, the finger pass job
// threads): g_ladderPub is read first, so with no ladder hand published it costs one volatile load and takes no lock.
bool ClimbLadderHand(int rigSide,float pos[3],float rot[9])
{
    if (!pos || !rot || (rigSide!=0 && rigSide!=1)) return false;
    const int hand=rigSide==0?1:0;
    if (!(InterlockedCompareExchange(&g_ladderPub,0,0)&(1L<<hand)) || !ClimbActive()) return false;
    AcquireSRWLockShared(&g_commandLock);
    const bool valid=(g_command.mask&(1u<<hand)) && (g_command.handMask&(1u<<hand)) && Fresh(GetTickCount64(),g_command.receipt) &&
        g_command.cancellation==g_cancel;
    if (valid) {
        const Vec3 p=g_command.handPos[hand]; pos[0]=p.x; pos[1]=p.y; pos[2]=p.z;
        for (int k=0;k<9;++k) rot[k]=g_command.handRot[hand][k];
    }
    ReleaseSRWLockShared(&g_commandLock);
    return valid;
}

// trace 20261201_2140 (item 4b): a hand holding a zipline's cable in Jay's grip (zipline_hold.inc, ZipRideTick) - the hand bone origin +
// rotation (3x3 row-major, basis in the COLUMNS), world. Rig order: right=0, left=1. Any thread (the rig solve, the finger pass job
// threads): g_zipPub first, so with no zip hand it costs one volatile load and takes no lock; then g_zipLock shared + 100 ms freshness.
bool ClimbZipHand(int rigSide,float pos[3],float rot[9])
{
    if (!pos || !rot || (rigSide!=0 && rigSide!=1) || !ClimbingEnable) return false;
    if (!(InterlockedCompareExchange(&g_zipPub,0,0)&(1L<<rigSide))) return false;
    AcquireSRWLockShared(&g_zipLock);
    const bool valid=Fresh(GetTickCount64(),g_zipHand.at,kZipHandFreshMs);
    if (valid) {
        const Vec3 p=g_zipHand.pos[rigSide]; pos[0]=p.x; pos[1]=p.y; pos[2]=p.z;
        for (int k=0;k<9;++k) rot[k]=g_zipHand.rot[rigSide][k];
    }
    ReleaseSRWLockShared(&g_zipLock);
    return valid;
}

// [PROBE: CLIMBPOLE] gate=climbing_enable  site=HEADSET  log-only=no
// trace 20261129_2140: the HUD's use prompt for a ladder / pipe while the game's own ladder start is refused (looting.cpp SlotUpdateHook
// then updates the slot with no trigger). HUD thread. COST: one SEH vtable read per slot update while the refusal is live.
bool ClimbPoleHidesPrompt(void* trigger)
{
    if (!trigger || !ClimbingEnable || InterlockedCompareExchange(&g_refuseLive,0,0)!=1 || g_ready!=1 || g_motorFault) return false;
    uintptr_t vt=0;
    if (!Read(reinterpret_cast<uintptr_t>(trigger),vt) || !g_game || vt!=g_ladderVt || CoopNetPeers(nullptr,0)!=0) return false;
    if (!InterlockedExchange(&g_promptSaid,1))
        LOG("[CLIMBPOLE] LADDER PROMPT hidden - the HUD's use prompt for ladder / pipe %p (LadderDI) is updated with no trigger while the "
            "game's own ladder start is refused (logged once)",trigger);
    return true;
}
// trace 20261129_2140: the pad's jump press edge while climbing owns the input; ClimbGameTick takes it (pole holds only, <= 150 ms).
void ClimbPoleJumpPress()
{
    if (ClimbingEnable) InterlockedExchange64(&g_poleJumpAt,static_cast<LONG64>(GetTickCount64()));
}
} // namespace dlvr
