// Steam 1.55 exact binary: native state 1 is named HangFromEdge by D0B5E0.
// Stop D09630 -> transition D0CD20(-1) -> D11D90 restores missing walk physics
// and collision configuration. +40==0 excludes its departure impulse path.
// Evidence and disassembly: work/climbing-prototype/run-01-feedback/edge-*.
#include "nativeledge.h"
#include "climbing.h"
#include "boneblend.h"
#include "coopnet.h"
#include "roomscale.h"
#include "../common/buildrva.h"   // trace 20261221_1053: the EGL rvas on the Epic build
#include "../common/log.h"
#include <windows.h>
#include <cmath>
#include <cstring>

namespace dlvr {
namespace {
constexpr uintptr_t kVtable=0x172CBE0, kStop=0xD09630, kClock=0xCE56E0;
// trace 20261221_1053: the loaded build's rvas (Steam unchanged; EGL +172B7F0 / +D08AD0 / +CE4B80 on Epic), resolved once. Only called
// behind ClimbNativeBuildSupported() (both modules mapped and the build known), so the static never freezes a not-loaded answer.
// The four detours below take Steam addresses on purpose: InstallSingleGameDetour translates them itself (buildrva::Abs).
struct LedgeRvas { uintptr_t vtable, stop, clock; };
const LedgeRvas& Rv()
{
    static const LedgeRvas r{ buildrva::Gd(kVtable), buildrva::Gd(kStop), buildrva::Gd(kClock) };
    return r;
}
constexpr unsigned char kStopBytes[]={0x40,0x55,0x53,0x56,0x57,0x41,0x54,0x48,0x8D,0x6C,0x24,0xC9,0x48,0x81,0xEC,0xC0,0,0,0};
using BindFn=void*(__fastcall*)(void*);
using GetterFn=void*(__fastcall*)(void*);
using ClockFn=float(__fastcall*)(void*);
using StopFn=void(__fastcall*)(void*);
volatile LONG g_fault=0; // Read-only inventory observation may run under its own update-owner lock.
struct SurfaceRecord { float first[3],second[3],normal[3]; int index; unsigned short flags,pad; float metadata; };
static_assert(sizeof(SurfaceRecord)==0x30,"Native edge record layout");
struct SurfaceCapture { uintptr_t player=0,address=0; SurfaceRecord record{}; ULONGLONG at=0; };
SurfaceCapture g_surface{};
SRWLOCK g_surfaceLock=SRWLOCK_INIT;
using SurfaceAssignFn=void(__fastcall*)(uintptr_t,const float*,const float*,const float*,unsigned short);
SurfaceAssignFn g_surfaceOriginal=nullptr;
using SurfaceRetainFn=unsigned char(__fastcall*)(uintptr_t);
SurfaceRetainFn g_surfaceRetainOriginal=nullptr;
int g_surfaceHook=0,g_surfaceRetainHook=0;
template<class T> bool Read(uintptr_t at,T& value) {
    __try { value=*reinterpret_cast<const T*>(at); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void CaptureSurface(uintptr_t player) {
    int why=-1;
    if (!ClimbingEnable || RigGamePlayerObject(&why)!=player || why!=0) return;
    SurfaceCapture capture{}; capture.player=player;
    if (Read(player+0x1600,capture.address) && capture.address && Read(capture.address,capture.record))
        capture.at=GetTickCount64();
    AcquireSRWLockExclusive(&g_surfaceLock);
    g_surface=capture;
    ReleaseSRWLockExclusive(&g_surfaceLock);
}
void __fastcall SurfaceAssigned(uintptr_t player,const float* first,const float* second,const float* normal,unsigned short flags) {
    g_surfaceOriginal(player,first,second,normal,flags); // Original exactly once, including nonlocal/disabled calls.
    CaptureSurface(player);
}
unsigned char __fastcall SurfaceRetained(uintptr_t player) {
    const unsigned char retained=g_surfaceRetainOriginal(player);
    // BDBBA0 true means BOTH native endpoint support rays succeeded. Its success
    // path does not call B9D460, so an assignment-only watermark would expire.
    if (retained) CaptureSurface(player);
    return retained;
}
bool FreeWalk(uintptr_t player,uintptr_t expectedInterface,uintptr_t& full,uintptr_t& body) {
    uintptr_t resolvedPlayer=0; int group=-99;
    unsigned char mode=1,locked=1,off=1,flags=0xFF;
    return RoomscaleResolvePlayerWalk(resolvedPlayer,full,body,group) && resolvedPlayer==player &&
        full && body && (!expectedInterface || full+0x700==expectedInterface) && RoomscaleOnFoot(group) &&
        Read(full+0x7E8,mode) && !mode && Read(full+0x850,locked) && !locked &&
        Read(full+0x2B1,off) && !off && Read(body+0x38,flags) && !(flags&0x0C);
}
bool NativeObservations(uintptr_t player,uintptr_t edge,uintptr_t game,float& clock,uintptr_t& walkInterface) {
    const uintptr_t clockAt=game+Rv().clock;
    __try {
        const auto en=GetModuleHandleA("engine_x64_rwdi.dll");
        const auto bindFn=reinterpret_cast<BindFn>(GetProcAddress(en,"?PhysicsBind@IControlObject@@QEAAPEAVIPhysicsBind@@XZ"));
        if (!bindFn) return false;
        void* bind=bindFn(reinterpret_cast<void*>(player+0x18));
        if (!bind) return false; // Failure to resolve is not evidence of absent walk physics.
        const uintptr_t vt=*reinterpret_cast<const uintptr_t*>(bind);
        const auto getter=reinterpret_cast<GetterFn>(*reinterpret_cast<const uintptr_t*>(vt+0xB0));
        if (!getter) return false;
        walkInterface=reinterpret_cast<uintptr_t>(getter(bind));
        clock=reinterpret_cast<ClockFn>(clockAt)(reinterpret_cast<void*>(edge));
        return std::isfinite(clock);
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// trace 20261127_1530 (Jay: "Yes, build both"): aim the game's ledge search at the edge the hand holds. The HookAnalyzer frame
// +B70110 (one code caller, UpdateHookInfo +BDA8C0) fills helper +212 Forward / +224 / +236 SimPos / +248 LookFromPoint from the
// player's look (ENGINE_ARCHITECTURE §13); the box, trace columns and scoring read them in the same call. After the original runs,
// and only while ClimbAimAnchor publishes a held / mantle anchor for the LOCAL player, Forward / +224 / LookFromPoint are turned to
// face that anchor. The game's own search, roof and hang checks are unchanged.
using AnalyzerFrameFn=void(__fastcall*)(uintptr_t);
AnalyzerFrameFn g_frameOriginal=nullptr;
int g_frameHook=0;
volatile LONG64 g_aimSteered=0,g_aimNoHold=0,g_aimOther=0,g_aimDegenerate=0,g_aimFault=0,g_aimBodyLine=0;
volatile LONG g_aimFirstLogged=0;
struct AimFields { float forward[3],raw[3],sim[3],lookFrom[3]; };
bool ReadAim(uintptr_t helper,uintptr_t& owner,AimFields& f) {
    __try {
        owner=*reinterpret_cast<const uintptr_t*>(helper);
        std::memcpy(f.forward,reinterpret_cast<const void*>(helper+212),12);
        std::memcpy(f.raw,reinterpret_cast<const void*>(helper+224),12);
        std::memcpy(f.sim,reinterpret_cast<const void*>(helper+236),12);
        std::memcpy(f.lookFrom,reinterpret_cast<const void*>(helper+248),12);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WriteAim(uintptr_t helper,const AimFields& f) {
    __try {
        std::memcpy(reinterpret_cast<void*>(helper+212),f.forward,12);
        std::memcpy(reinterpret_cast<void*>(helper+224),f.raw,12);
        std::memcpy(reinterpret_cast<void*>(helper+248),f.lookFrom,12);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool FiniteAim(const AimFields& f) {
    for (int k=0;k<3;++k) if (!std::isfinite(f.forward[k]) || !std::isfinite(f.raw[k]) || !std::isfinite(f.sim[k]) ||
        !std::isfinite(f.lookFrom[k])) return false;
    return true;
}
void SteerAnalyzer(uintptr_t helper) {
    if (!ClimbingEnable) return;
    uintptr_t owner=0; AimFields f{};
    if (!helper || !ReadAim(helper,owner,f)) { InterlockedIncrement64(&g_aimFault); return; }
    int why=-1;
    if (!owner || RigGamePlayerObject(&why)!=owner || why!=0 || CoopNetPeers(nullptr,0)!=0) { InterlockedIncrement64(&g_aimOther); return; }
    float anchor[3]{}, edge[3]{};
    if (!ClimbAimAnchor(owner,anchor,edge)) { InterlockedIncrement64(&g_aimNoHold); return; }
    // trace 20261127_1545: aim where the BODY's forward ray meets the held edge, not at the hand, so the game's record middle stays on
    // the body line (TryAutoExecuteHook refuses |middle local x| > 0.2, +BD4450:666). Body forward = (cos yaw, sin yaw) in x / z from
    // PlayerDI +4588 (degrees) - the convention +BD4450:263 uses. Fallbacks: the perpendicular foot when the edge is near-parallel to
    // the facing; the anchor itself when the edge direction is unknown or the point is not ahead.
    float target[3]={anchor[0],anchor[1],anchor[2]};
    float yawDeg=0;
    bool haveYaw=false;
    __try { yawDeg=*reinterpret_cast<const float*>(owner+4588); haveYaw=std::isfinite(yawDeg); } __except(EXCEPTION_EXECUTE_HANDLER) { haveYaw=false; }
    const float elen=std::sqrt(edge[0]*edge[0]+edge[2]*edge[2]);
    if (haveYaw && std::isfinite(elen) && elen>0.5f) {
        const float ex=edge[0]/elen, ez=edge[2]/elen;
        const float fx=std::cos(yawDeg*0.017453292f), fz=std::sin(yawDeg*0.017453292f);
        const float ax=anchor[0]-f.sim[0], az=anchor[2]-f.sim[2];
        const float crossEF=ex*fz-ez*fx, crossAF=ax*fz-az*fx;
        float s=std::fabs(crossEF)>=0.3f ? -crossAF/crossEF : -(ax*ex+az*ez);
        if (!std::isfinite(s)) s=0;
        s=s<-0.6f?-0.6f:s>0.6f?0.6f:s;
        const float tx=anchor[0]+ex*s, tz=anchor[2]+ez*s;
        if ((tx-f.sim[0])*fx+(tz-f.sim[2])*fz>=0.1f) { target[0]=tx; target[2]=tz; InterlockedIncrement64(&g_aimBodyLine); }
    }
    const float dx=target[0]-f.sim[0], dz=target[2]-f.sim[2], len=std::sqrt(dx*dx+dz*dz);
    if (!FiniteAim(f) || !std::isfinite(len) || len<0.05f) { InterlockedIncrement64(&g_aimDegenerate); return; }
    const float nx=dx/len, nz=dz/len;
    AimFields out=f;
    out.forward[0]=nx; out.forward[1]=0; out.forward[2]=nz;
    float h=std::sqrt(f.raw[0]*f.raw[0]+f.raw[2]*f.raw[2]);
    if (!std::isfinite(h) || h<0.001f) h=1.0f;
    out.raw[0]=nx*h; out.raw[2]=nz*h;
    out.lookFrom[0]=f.lookFrom[0]+0.2f*(f.forward[0]-nx);
    out.lookFrom[2]=f.lookFrom[2]+0.2f*(f.forward[2]-nz);
    if (!WriteAim(helper,out)) { InterlockedIncrement64(&g_aimFault); return; }
    InterlockedIncrement64(&g_aimSteered);
    // [PROBE: CLIMBAIM] gate=climbing_enable  site=HEADSET  log-only=no (the steer is behaviour; this line and the counters are the probe)
    if (!InterlockedExchange(&g_aimFirstLogged,1)) {
        ::dlvr::LogTo("dlvr_ovr2xr.log","[CLIMBAIM] first steer: anchor (%.3f %.3f %.3f) aim point (%.3f %.3f) edge dir (%.3f %.3f) yaw %.2f simpos (%.3f %.3f %.3f) "
            "| forward (%.3f %.3f) -> (%.3f %.3f) | look (%.3f %.3f) -> (%.3f %.3f) | the game's ledge search now faces the held edge",
            anchor[0],anchor[1],anchor[2],target[0],target[2],edge[0],edge[2],yawDeg,f.sim[0],f.sim[1],f.sim[2],
            f.forward[0],f.forward[2],nx,nz,f.raw[0],f.raw[2],out.raw[0],out.raw[2]);
    }
}
// trace 20261127_1630 (Jay: "Yes"): the start check's look term. OUR TryAutoExecuteHook +BD4450 refuses a climb when the look pitch
// (+4464, INV-263) is more than 35 deg below the pitch to the hook (v106, ENGINE_ARCHITECTURE §14) - RUN CL7's two plain-ledge declines
// (look 4-6 deg, hook 45-53 deg). While OUR mantle request is pending, and only for the original call, +4464 is raised to
// min(25, hook pitch - 30) (the 25 keeps :687's moving-state-3 test) and the saved value is put back as soon as it returns.
using StartCheckFn=void(__fastcall*)(uintptr_t,uintptr_t,double);
StartCheckFn g_startOriginal=nullptr;
int g_startHook=0;
volatile LONG64 g_lookRaised=0,g_lookNotNeeded=0,g_lookFault=0;
bool StartCheckPitches(uintptr_t player,float& lookPitch,float& hookPitch) {
    __try {
        const uintptr_t rec=*reinterpret_cast<const uintptr_t*>(player+5632);
        if (!rec) return false;
        const float* r=reinterpret_cast<const float*>(rec);
        float pos[3]={NAN,NAN,NAN};
        const uintptr_t vt=*reinterpret_cast<const uintptr_t*>(player);
        reinterpret_cast<void*(__fastcall*)(void*,float*)>(*reinterpret_cast<const uintptr_t*>(vt+0x730))(reinterpret_cast<void*>(player),pos);
        const float mx=(r[0]+r[3])*0.5f-pos[0], my=(r[1]+r[4])*0.5f-pos[1], mz=(r[2]+r[5])*0.5f-pos[2];
        const float h=std::sqrt(mx*mx+mz*mz);
        hookPitch=h>0?std::atan(my/h)*57.295776f:(my>0?90.0f:-90.0f);
        lookPitch=*reinterpret_cast<const float*>(player+4464);
        return std::isfinite(hookPitch) && std::isfinite(lookPitch);
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WritePitch(uintptr_t player,float v) {
    __try { *reinterpret_cast<float*>(player+4464)=v; return true; } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void __fastcall StartCheck(uintptr_t player,uintptr_t a2,double a3) {
    int why=-1;
    if (!ClimbingEnable || !ClimbMantlePending() || !player || RigGamePlayerObject(&why)!=player || why!=0 || CoopNetPeers(nullptr,0)!=0) {
        g_startOriginal(player,a2,a3); return;
    }
    float look=NAN,hook=NAN;
    if (!StartCheckPitches(player,look,hook)) { InterlockedIncrement64(&g_lookFault); g_startOriginal(player,a2,a3); return; }
    const float want=std::fmin(25.0f,hook-30.0f);
    if (!(look-hook<-30.0f) || !(want>look)) { InterlockedIncrement64(&g_lookNotNeeded); g_startOriginal(player,a2,a3); return; }
    if (!WritePitch(player,want)) { InterlockedIncrement64(&g_lookFault); g_startOriginal(player,a2,a3); return; }
    g_startOriginal(player,a2,a3); // Original exactly once.
    WritePitch(player,look);
    InterlockedIncrement64(&g_lookRaised);
}
void __fastcall AnalyzerFrame(uintptr_t helper) {
    g_frameOriginal(helper); // Original exactly once, every caller.
    SteerAnalyzer(helper);
}
bool StopCodeMatches(uintptr_t address) {
    __try { return std::memcmp(reinterpret_cast<const void*>(address),kStopBytes,sizeof(kStopBytes))==0; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool CallStop(uintptr_t address,uintptr_t edge) {
    __try { reinterpret_cast<StopFn>(address)(reinterpret_cast<void*>(edge)); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}

// [PROBE: CLIMB] gate=climbing_enable  site=HEADSET  log-only=yes
// [LOADBEARING: climbing_enable native edge observers] (climbing_enable) the two passive gamedll detours +B9D460 / +BDBBA0 (call the
//      original exactly once, then copy the game's 0x30-byte ledge record - ENGINE_ARCHITECTURE "THE PLAYER's TRAVERSAL CONTROLLERS" §3);
//      without them ProbeNativeEdge never sees the game's own ledges. Installed only on the SHA-pinned build, stay for the session.
// [LOADBEARING: climbing_enable ledge-search aim] (climbing_enable) the third gamedll detour +B70110 (trace 20261127_1530): calls the
//      original exactly once, then aims the HookAnalyzer frame at the held edge while a physical hold / mantle is published for the
//      local player (ENGINE_ARCHITECTURE §13). Without it the game's ledge record follows the head, and a mantle whose held edge
//      differs from it is refused by our target match (RUN CL4, the bus). Same SHA-pinned gate, stays for the session.
// [LOADBEARING: climbing_enable start-check look raise] (climbing_enable) the fourth gamedll detour +BD4450 (trace 20261127_1630):
//      calls the original exactly once; while OUR mantle request is pending it raises the look pitch +4464 for that call only and
//      restores it. Without it a mantle from a low hang while looking level is refused by the game's look term (RUN CL7 ids 3 / 5).
void NativeClimbSurfaceTick() {
    if ((g_surfaceHook && g_surfaceRetainHook && g_frameHook && g_startHook) || !ClimbingEnable || !ClimbNativeBuildSupported()) return;
    const uintptr_t game=reinterpret_cast<uintptr_t>(GetModuleHandleA("gamedll_x64_rwdi.dll"));
    if (!game) return;
    // Whole instruction boundaries at B9D460..B9D475; no relative operands in stolen bytes.
    static const unsigned char bytes[]={0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,
        0x48,0x89,0x7c,0x24,0x18,0x41,0x56,0x48,0x83,0xec,0x20};
    if (!g_surfaceHook) {
        int attempts=0;
        const bool ok=InstallSingleGameDetour(game+0xB9D460,bytes,sizeof(bytes),reinterpret_cast<void*>(&SurfaceAssigned),
            reinterpret_cast<void**>(&g_surfaceOriginal),"physical climb native edge observer",&attempts);
        g_surfaceHook=ok?1:-1;
        LogTo("dlvr_ovr2xr.log","[CLIMB] native edge observer %s; original candidate assignment preserved",ok?"LIVE":"REFUSED");
    }
    // Whole instructions BDBBA0..BDBBB0, no relative operands. The native return
    // is AL (unsigned char), and its caller branches on that exact value.
    static const unsigned char retainBytes[]={0x40,0x53,0x48,0x81,0xEC,0xD0,0,0,0,
        0x48,0x8B,0x81,0,0x16,0,0};
    if (!g_surfaceRetainHook) {
        int attempts=0;
        const bool ok=InstallSingleGameDetour(game+0xBDBBA0,retainBytes,sizeof(retainBytes),reinterpret_cast<void*>(&SurfaceRetained),
            reinterpret_cast<void**>(&g_surfaceRetainOriginal),"physical climb retained edge observer",&attempts);
        g_surfaceRetainHook=ok?1:-1;
        LogTo("dlvr_ovr2xr.log","[CLIMB] native retained edge observer %s; original ray validation preserved",ok?"LIVE":"REFUSED");
    }
    // Whole instructions B70110..B7011E (lkd3_gamedll_out.txt): mov rax,rsp | mov [rax+18h],rbx | push rbp | push rdi | push r12 |
    // push r14 | push r15 - no RIP-relative operand; mov rax,rsp is exact because the trampoline is entered by a normal call.
    static const unsigned char frameBytes[]={0x48,0x8B,0xC4,0x48,0x89,0x58,0x18,0x55,0x57,0x41,0x54,0x41,0x56,0x41,0x57};
    if (!g_frameHook) {
        int attempts=0;
        const bool ok=InstallSingleGameDetour(game+0xB70110,frameBytes,sizeof(frameBytes),reinterpret_cast<void*>(&AnalyzerFrame),
            reinterpret_cast<void**>(&g_frameOriginal),"physical climb ledge-search aim",&attempts);
        g_frameHook=ok?1:-1;
        LogTo("dlvr_ovr2xr.log","[CLIMBAIM] ledge-search aim detour %s (+B70110, attempts %d); the original runs first on every call",
            ok?"LIVE":"REFUSED",attempts);
    }
    // Whole instructions BD4450..BD4461 (lkd5_gamedll_out.txt): push rbp | push rbx | lea rbp,[rsp-98h] | sub rsp,198h - no RIP-relative
    // operand (the first relative one, jz at +BD446D, is past the stolen range).
    static const unsigned char startBytes[]={0x40,0x55,0x53,0x48,0x8D,0xAC,0x24,0x68,0xFF,0xFF,0xFF,0x48,0x81,0xEC,0x98,0x01,0x00,0x00};
    if (!g_startHook) {
        int attempts=0;
        const bool ok=InstallSingleGameDetour(game+0xBD4450,startBytes,sizeof(startBytes),reinterpret_cast<void*>(&StartCheck),
            reinterpret_cast<void**>(&g_startOriginal),"physical climb start-check look raise",&attempts);
        g_startHook=ok?1:-1;
        // [PROBE: CLIMBLOOK] gate=climbing_enable (install)  site=FLAT  log-only=yes (the install line, kept for 1.1 - a REFUSED must be visible)
        LogTo("dlvr_ovr2xr.log","[CLIMBLOOK] start-check look raise detour %s (+BD4450, attempts %d); the original runs once on every call",
            ok?"LIVE":"REFUSED",attempts);
    }
}

void NativeLookCounters(long long out[3]) {
    if (!out) return;
    out[0]=InterlockedCompareExchange64(&g_lookRaised,0,0);
    out[1]=InterlockedCompareExchange64(&g_lookNotNeeded,0,0);
    out[2]=InterlockedCompareExchange64(&g_lookFault,0,0);
}

void NativeAimCounters(long long out[6]) {
    if (!out) return;
    out[5]=InterlockedCompareExchange64(&g_aimBodyLine,0,0); // trace 20261127_1545: steers aimed at the body-line point
    out[0]=InterlockedCompareExchange64(&g_aimSteered,0,0);
    out[1]=InterlockedCompareExchange64(&g_aimNoHold,0,0);
    out[2]=InterlockedCompareExchange64(&g_aimOther,0,0);
    out[3]=InterlockedCompareExchange64(&g_aimDegenerate,0,0);
    out[4]=InterlockedCompareExchange64(&g_aimFault,0,0);
}

NativeClimbSurface NativeClimbSurfaceQuery(uintptr_t player) {
    NativeClimbSurface out{};
    int why=-1;
    if (!player || !ClimbingEnable || !ClimbNativeBuildSupported() ||
        RigGamePlayerObject(&why)!=player || why!=0 || CoopNetPeers(nullptr,0)!=0) return out;
    // BDA8C0 -> B707B0 final accepted result -> B9D460 stores this 0x30-byte
    // non-polymorphic record. BDBBA0 revalidates retained endpoints and clears
    // failed geometry through B9D460 with zero vectors/FFFF flags.
    // The +2C constant is NOT established as a timer. Freshness comes from the
    // observed native assignment or successful native retention validation,
    // never the presence of its retained record.
    SurfaceCapture capture{};
    AcquireSRWLockShared(&g_surfaceLock); capture=g_surface; ReleaseSRWLockShared(&g_surfaceLock);
    const ULONGLONG now=GetTickCount64();
    if (capture.player!=player || !capture.at || now<capture.at || now-capture.at>100) return out;
    uintptr_t address=0,again=0;
    SurfaceRecord a{},b{};
    if (!Read(player+0x1600,address) || !address || !Read(address,a) ||
        !Read(address,b) || !Read(player+0x1600,again) || again!=address ||
        address!=capture.address || std::memcmp(&a,&b,sizeof(SurfaceRecord))!=0 ||
        std::memcmp(&a,&capture.record,36)!=0 || a.flags!=capture.record.flags || a.flags==0xFFFF) return out;
    // B707B0 also returns a one-point movement fallback (B6CA00). Native
    // BDAF60..BDAFA4 distinguishes missing endpoints; it is not a ledge segment.
    if ((a.first[0]==0 && a.first[1]==0 && a.first[2]==0) ||
        (a.second[0]==0 && a.second[1]==0 && a.second[2]==0)) return out;
    float length2=0,normal2=0;
    for (int i=0;i<3;++i) {
        if (!std::isfinite(a.first[i]) || !std::isfinite(a.second[i]) || !std::isfinite(a.normal[i])) return out;
        const float d=a.second[i]-a.first[i]; length2+=d*d; normal2+=a.normal[i]*a.normal[i];
    }
    if (!std::isfinite(length2) || length2<0.0001f || length2>2500 ||
        !std::isfinite(normal2) || normal2<0.5f || normal2>1.5f) return out;
    std::memcpy(out.first,a.first,sizeof(out.first)); std::memcpy(out.second,a.second,sizeof(out.second));
    std::memcpy(out.normal,a.normal,sizeof(out.normal));
    out.flags=a.flags; out.ageMs=static_cast<unsigned>(now-capture.at); out.valid=true;
    return out;
}

NativeLedgeSnapshot NativeLedgeQuery(uintptr_t player) {
    NativeLedgeSnapshot s{}; s.player=player;
    if (!player || InterlockedCompareExchange(&g_fault,0,0) || !ClimbingEnable || !ClimbNativeBuildSupported() || CoopNetPeers(nullptr,0)!=0) return s;
    int why=-1;
    if (RigGamePlayerObject(&why)!=player || why!=0) return s;
    const uintptr_t game=reinterpret_cast<uintptr_t>(GetModuleHandleA("gamedll_x64_rwdi.dll"));
    uintptr_t vt=0,owner=0,stop=0,clockFn=0;
    unsigned char local=0,active=0,departure=1;
    if (!game || !Read(player+0x50,local) || !local || !Read(player+3168,s.edge) || !s.edge ||
        !Read(s.edge,vt) || vt!=game+Rv().vtable || !Read(s.edge+8,owner) || owner!=player ||
        !Read(vt+0x98,stop) || stop!=game+Rv().stop || !Read(vt+0x30,clockFn) || clockFn!=game+Rv().clock ||
        !Read(s.edge+0x10,active) || !Read(s.edge+0x1F8,s.classification) || !Read(s.edge+0x1FC,s.traversal)) return s;
    s.active=active!=0;
    if (!s.active || s.traversal!=1 || s.classification<0 || s.classification>8 || !RigNativeHangStateAllowed(player,s.edge) ||
        !Read(s.edge+0x40,departure) || departure || !Read(s.edge+0x260,s.beganAt) ||
        !Read(s.edge+0x274,s.settleDuration) || !std::isfinite(s.beganAt) || !std::isfinite(s.settleDuration) ||
        (s.settleDuration<0 && s.settleDuration!=-1.0f)) return s;
    float now=0; uintptr_t walkInterface=0;
    // D0CD20 initializes state-1 duration to -1 when no begin/return animation is needed;
    // D0B5E0 chooses HangFromEdge when elapsed >= duration, including that native sentinel.
    s.stableHang=NativeObservations(player,s.edge,game,now,walkInterface) &&
        (!walkInterface || FreeWalk(player,walkInterface,s.walk,s.body)) &&
        now>=s.beganAt && std::isfinite(now-s.beganAt) && now-s.beganAt>=s.settleDuration && StopCodeMatches(stop);
    return s;
}

NativeLedgeStopResult NativeLedgeStopStableHang(const NativeLedgeSnapshot& expected) {
    if (!expected.stableHang) return NativeLedgeStopResult::Refused;
    const auto current=NativeLedgeQuery(expected.player);
    if (!current.stableHang || current.edge!=expected.edge || current.classification!=expected.classification ||
        current.traversal!=expected.traversal || current.beganAt!=expected.beganAt || current.settleDuration!=expected.settleDuration ||
        current.walk!=expected.walk || current.body!=expected.body)
        return NativeLedgeStopResult::Refused;
    const uintptr_t game=reinterpret_cast<uintptr_t>(GetModuleHandleA("gamedll_x64_rwdi.dll"));
    if (!CallStop(game+Rv().stop,current.edge)) {
        InterlockedExchange(&g_fault,1);
        ::dlvr::LogTo("dlvr_ovr2xr.log","[CLIMB] native handover fault: Stop raised an exception; further native handovers disabled this launch");
        return NativeLedgeStopResult::Fault;
    }
    unsigned char active=1; uintptr_t edge=0,owner=0;
    uintptr_t full=0,body=0,walkInterface=0; float now=0;
    const bool stopped=Read(current.player+3168,edge) && edge==current.edge && Read(edge+8,owner) && owner==current.player &&
        Read(edge+0x10,active) && !active && NativeObservations(current.player,edge,game,now,walkInterface) &&
        (!walkInterface || FreeWalk(current.player,walkInterface,full,body));
    // A resolved bind with a truly absent walk may still be recreating it.
    // Caller keeps the pending-transfer deadline and requires a fresh free,
    // gravity-enabled body before physical ownership. Read failure is not absence.
    ::dlvr::LogTo("dlvr_ovr2xr.log","[CLIMB] native HangFromEdge Stop %s; fresh walk-body validation required",stopped?"confirmed":"not confirmed");
    return stopped?NativeLedgeStopResult::Stopped:NativeLedgeStopResult::Refused;
}
}
