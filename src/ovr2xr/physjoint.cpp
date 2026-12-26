// physjoint.cpp - real engine joints (physjoint.h). J0 of docs/plans/2026-12-14-physics-joints-holds-skeletons.md.
// THE ONLY FILE THAT KNOWS ENGINE ADDRESSES for joints (J5). Everything below is from engine_x64_rwdi.dll of 2026-11-29 (11,396,160
// bytes), checked statically by PHYSICS on 2026-12-14 (physjoint_logic.h's header lists what). Nothing here is PROVEN in game yet:
// the J0 log is the proof.
//  - Create / destroy: the IPhysics vtable slots 23-30 (unnamed; the exported IPhysics vtable is all _purecall). Before the first call
//    on a vtable every slot we use is decoded (`add rcx,-0x700; jmp body`) and its body compared with the RVA below: a game patch that
//    moves them turns joints OFF with a log line instead of calling the wrong function.
//  - Group 0 (no joint group), as the game's own fixed-to-world joint at gamedll +A88B09: DestroyJoint really frees it.
//  - Membership: before ANY call on a joint we made, it must still be in its owner's list (CODEPhysicsBase +0x210 / +0x218 - the
//    create body is checked to still read exactly those). The owner object must be alive (BodyGrabObjectAlive, the 28d rule) and its
//    physics the same one, else the joint is forgotten untouched (the engine freed it with its owner).
#include "physjoint.h"
#include "costp.h"   // PERF-P

#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bodygrab.h"   // BodyGrabBodyPtr / BodyGrabBodyNear / BodyGrabObjectId / BodyGrabObjectAlive (the vrcore bridge in the plugin)
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {

using namespace physjoint;

// ---- engine addresses (RVAs into engine_x64_rwdi.dll) - J5: only here ----
struct SlotRva { int slot; uint32_t rva; const char* what; };
const SlotRva kSlots[] = {
    { 23, 0x39B3B0, "DestroyJoint" }, { 24, 0x39B450, "CreateBall" },      { 25, 0x39B4F0, "CreateHinge" },
    { 26, 0x39B6D0, "CreateSlider" }, { 27, 0x39B9D0, "CreateUniversal" }, { 28, 0x39B630, "CreateHinge2" },
    { 29, 0x39BB50, "CreateFixed" },  { 30, 0x39BBF0, "CreateAMotor(8)" },
};
constexpr uint32_t kRvaDefaultBreakHandler = 0x114B0;   // IControlObject::OnPhysicsBreakJoint's base body (an empty `ret`)
// The break callback's receiver (callback +32E810): joint userdata (+0x18) = the owner's CODEPhysicsBase; +0x38 -> +0xA0 = the
// control object told; its vfunc +0x68. Read for the BROKE line only (who else hears it) - never called by us.
constexpr size_t kJointUserdataOff = 0x18, kBaseToX = 0x38, kXToReceiver = 0xA0, kReceiverBreakSlot = 0x68;

// G2's joint: the engine's AMotor (slot 30) with its two solver functions replaced IN OUR JOINT ONLY. Read 2026-12-15:
//  - ODE's per-type table: { size, init, getInfo1, getInfo2, type }; the AMotor's is at +A0C2A0 and only CreateAMotor refers to it. A joint keeps a
//    pointer to its table at +0x28 and its first body at +0x40.
//  - the solver (+3856B0, ODE's dWorldStep: exact, one job per island, on worker threads) asks getInfo1 for the number of rows, then getInfo2 for the
//    rows: J v = c - cfm * force, lo <= force <= hi; fps is a constant 50.
//  - the body: mass +0x48, inertia +0x58, its inverse +0x88 (3 rows of 4), position +0xBC, quaternion +0xC8, velocity +0xD8, spin +0xE4.
// Every one of these is compared with what the engine's own getters say before the first use; one difference = no drives, the old holds stay.
constexpr uint32_t kRvaAMotorTable = 0xA0C2A0;
constexpr size_t kJointTableOff = 0x28, kJointBodyOff = 0x40, kJointBody2Off = 0x58;   // IPhJoint::GetBody (+3074E0): +0x40 + 24 * i
constexpr size_t kBMass = 0x48, kBI = 0x58, kBInvI = 0x88, kBPos = 0xBC, kBQuat = 0xC8, kBVel = 0xD8, kBSpin = 0xE4;
const char* const kExpGetPos = "?GetPosition@IPhBody@@QEBAAEBVvec3@@XZ";        // +3069C0
const char* const kExpGetQuat = "?GetQuaternion@IPhBody@@QEBAAEBVquat@@XZ";     // +1C250
const char* const kExpGetVel = "?GetLinearVel@IPhBody@@QEBAAEBVvec3@@XZ";       // +130660
const char* const kExpGetMass = "?GetMass@IPhBody@@QEBAMXZ";                    // +306920

const char* const kExpAttach = "?Attach@IPhJoint@@QEAAXPEAUIPhBody@@0@Z";                                   // +307470
const char* const kExpGetType = "?GetType@IPhJoint@@QEBA?AW4TYPE@EJointType@@XZ";                            // +3074D0
const char* const kExpSetBreakable = "?SetBreakable@IPhJoint@@QEAAX_N@Z";                                     // +307520
const char* const kExpSetBreakMode = "?SetBreakMode@IPhJoint@@QEAAXW4TYPE@EBreakableJointMode@@@Z";          // +307630
const char* const kExpSetBreakForce = "?SetBreakForce@IPhJoint@@QEAAXHM@Z";                                   // +307670
const char* const kExpSetBreakTorque = "?SetBreakTorque@IPhJoint@@QEAAXHM@Z";                                 // +3076B0
const char* const kExpIsBroken = "?IsBroken@IPhJoint@@QEBA_NXZ";                                              // +307650
const char* const kExpFeedback = "?CreateForceFeedback@IPhJoint@@QEAAXXZ";                                    // +307790
const char* const kExpGetForces = "?GetFeedbackForces@IPhJoint@@QEBAXPEAVvec3@@0@Z";                          // +3076D0
const char* const kExpBallAnchor = "?SetAnchor@IPhJointBall@@QEAAXAEBVvec3@@@Z";                              // +3079A0
const char* const kExpFixedStore = "?StoreRelativeOrientation@IPhJointFixed@@QEAAXM@Z";                       // +307A10
const char* const kExpGetPhysics = "?GetPhysics@IPhBody@@QEBAPEAVIPhysics@@XZ";                               // +3067C0
const char* const kExpAngVel = "?GetAngularVel@IPhBody@@QEBAAEBVvec3@@XZ";                                    // +306C40
constexpr float kFixedStoreArg = 1e-4f;   // what the game passes (gamedll +A88B2B)

using CreateFn = void*(__fastcall*)(void* phys, void* group);
using DestroyFn = void(__fastcall*)(void* phys, void* joint);
using AttachFn = void(__fastcall*)(void* j, void* b1, void* b2);
using GetTypeFn = int(__fastcall*)(void* j);
using SetBoolFn = void(__fastcall*)(void* j, bool v);
using SetIntFn = void(__fastcall*)(void* j, int v);
using SetIntFloatFn = void(__fastcall*)(void* j, int i, float v);
using IsBrokenFn = bool(__fastcall*)(void* j);
using VoidFn = void(__fastcall*)(void* j);
using GetForcesFn = void(__fastcall*)(void* j, float* f1, float* f2);
using SetVecFn = void(__fastcall*)(void* j, const float* v);
using SetFloatFn = void(__fastcall*)(void* j, float v);
using GetPhysicsFn = void*(__fastcall*)(void* body);
using GetVecFn = const float*(__fastcall*)(void* body);

struct Api {
    AttachFn attach = nullptr;
    GetTypeFn getType = nullptr;
    SetBoolFn setBreakable = nullptr;
    SetIntFn setBreakMode = nullptr;
    SetIntFloatFn setBreakForce = nullptr, setBreakTorque = nullptr;
    IsBrokenFn isBroken = nullptr;
    VoidFn feedback = nullptr;
    GetForcesFn getForces = nullptr;
    SetVecFn ballAnchor = nullptr;
    SetFloatFn fixedStore = nullptr;
    GetPhysicsFn getPhysics = nullptr;
    GetVecFn angVel = nullptr;
};
Api g_api;
uintptr_t g_engine = 0;
int g_state = 0;            // 0 not tried, 1 ready, -1 off for the session
int32_t g_adjust = 0;       // the thunks' this-adjustment (-0x700): IPhysics* + adjust = the CODEPhysicsBase
uintptr_t g_okVt[8] = {};   // vtables whose slots passed the check
int g_nOkVt = 0;
Registry g_reg;
SpikeState g_spike;
uintptr_t g_player = 0;
unsigned g_lines = 0;
constexpr unsigned kMaxLines = 400;
bool g_spikeWasOn = false;

bool Line() { return g_lines < kMaxLines ? (++g_lines, true) : false; }

void Off(const char* why)
{
    if (g_state != -1) { LOG("[JOINT] *** joints OFF for this session: %s ***", why); }
    g_state = -1;
}

// ---- SEH-guarded engine reads and calls (no C++ objects in these frames) ----
bool ReadBytes(uintptr_t a, unsigned char* out, size_t n)
{
    __try { std::memcpy(out, reinterpret_cast<const void*>(a), n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool ReadPtr(uintptr_t a, uintptr_t* out)
{
    __try { *out = *reinterpret_cast<const uintptr_t*>(a); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeGetPhysics(void* body, void** phys)
{
    __try { *phys = g_api.getPhysics(body); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeAngVel(void* body, float w[3])
{
    __try {
        const float* p = g_api.angVel(body);
        if (!p) { return false; }
        w[0] = p[0]; w[1] = p[1]; w[2] = p[2];
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeCreate(void* phys, int slot, void** j)
{
    __try {
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(phys);
        const CreateFn fn = reinterpret_cast<CreateFn>(*reinterpret_cast<const uintptr_t*>(vt + 8 * static_cast<size_t>(slot)));
        *j = fn(phys, nullptr);   // group 0
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeDestroy(void* phys, void* j)
{
    __try {
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(phys);
        const DestroyFn fn = reinterpret_cast<DestroyFn>(*reinterpret_cast<const uintptr_t*>(vt + 8 * static_cast<size_t>(kSlotDestroy)));
        fn(phys, j);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The joint's set-up after create: attach (wakes both bodies when they have different owners), the type's own set-up, feedback,
// breakable. Ball: anchor at the world point. Fixed: the relative pose now, as the game does.
bool SafeSetup(void* j, Type t, void* b1, void* b2, const float* anchor4, int breakMode, float bf, float bt, int* typeBack)
{
    __try {
        *typeBack = g_api.getType(j);
        g_api.attach(j, b1, b2);
        if (t == Type::Ball) { g_api.ballAnchor(j, anchor4); }
        if (t == Type::Fixed) { g_api.fixedStore(j, kFixedStoreArg); }
        g_api.feedback(j);
        if (breakMode) {
            g_api.setBreakable(j, true);
            g_api.setBreakMode(j, breakMode);
            if (bf > 0.0f) { g_api.setBreakForce(j, 0, bf); g_api.setBreakForce(j, 1, bf); }
            if (bt > 0.0f) { g_api.setBreakTorque(j, 0, bt); g_api.setBreakTorque(j, 1, bt); }
        }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeForces(void* j, float f1[3], float f2[3])
{
    __try {
        alignas(16) float a[4] = {}, b[4] = {};
        g_api.getForces(j, a, b);
        for (int k = 0; k < 3; ++k) { f1[k] = a[k]; f2[k] = b[k]; }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeIsBroken(void* j, bool* broken)
{
    __try { *broken = g_api.isBroken(j); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// ---- G2: our rows in the engine's solver ----
struct OdeTable { uint64_t size; void* init; void* info1; void* info2; uint64_t type; };
static_assert(sizeof(OdeTable) == 40, "ODE's joint table");
struct OdeRows {   // dxJoint::Info2
    float fps, erp;
    float* J1l; float* J1a; float* J2l; float* J2a;
    int rowskip, pad;
    float* c; float* cfm; float* lo; float* hi;
    int* findex;
};
struct DriveSlot {
    std::atomic<uintptr_t> joint{ 0 };
    std::atomic<unsigned> steps{ 0 };
    SRWLOCK lock = SRWLOCK_INIT;
    Purpose what = Purpose::Hold;   // which of the three it is
    hold::Drive d;
    impale::Spit spit;              // R2
    cart::Wheels wheels;            // R5
};
DriveSlot g_drive[20];  // two hands and the player's body (K3) on each of two props, 8 things on spikes, 2 carts, and the ones that are just going
OdeTable g_ourTable = {};
int g_driveState = 0;   // 0 not looked yet, 1 the layout is right, -1 it is not

DriveSlot* DriveOf(uintptr_t j)
{
    if (!j) { return nullptr; }
    for (DriveSlot& s : g_drive) { if (s.joint.load(std::memory_order_acquire) == j) { return &s; } }
    return nullptr;
}
// WORKER THREADS, inside the physics step: no log, no engine call, no allocation.
void __fastcall DriveInfo1(void*, int* info) { info[0] = 6; info[1] = 0; }
bool ReadBodyAt(uintptr_t p, hold::Body* b)
{
    __try {
        if (!p) { return false; }
        auto f = [p](size_t off) { return reinterpret_cast<const float*>(p + off); };
        b->mass = *f(kBMass);
        b->pos = { f(kBPos)[0], f(kBPos)[1], f(kBPos)[2] };
        b->q = { f(kBQuat)[0], f(kBQuat)[1], f(kBQuat)[2], f(kBQuat)[3] };
        for (int r = 0; r < 3; ++r) { for (int k = 0; k < 3; ++k) { b->invI[3 * r + k] = f(kBInvI)[4 * r + k]; } }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool ReadBody(uintptr_t j, hold::Body* b, size_t off = kJointBodyOff)
{
    uintptr_t p = 0;
    return ReadPtr(j + off, &p) && p && ReadBodyAt(p, b);
}
void __fastcall DriveInfo2(void* joint, OdeRows* o)
{
    hold::Row r[6];
    hold::V3 other[6];   // R2: the second body's share; its linear part is the first's turned round
    bool two = false;
    hold::NoRows(r);
    if (DriveSlot* s = DriveOf(reinterpret_cast<uintptr_t>(joint))) {
        AcquireSRWLockShared(&s->lock);
        const Purpose what = s->what;
        const hold::Drive d = s->d;
        const impale::Spit spit = s->spit;
        const cart::Wheels wheels = s->wheels;
        ReleaseSRWLockShared(&s->lock);
        const uintptr_t j = reinterpret_cast<uintptr_t>(joint);
        const float h = o->fps > 1.0f ? 1.0f / o->fps : 0.02f;
        hold::Body b, b2;
        if (what == Purpose::Hold) { if (d.on && ReadBody(j, &b)) { hold::Rows(d, b, h, r); } }
        else if (what == Purpose::Wheels) { if (wheels.on && ReadBody(j, &b)) { cart::Rows(wheels, b, h, r); } }
        else if (spit.on && ReadBody(j, &b)) {
            two = ReadBody(j, &b2, kJointBody2Off);
            if (two == spit.carried) { impale::Rows(spit, b, two ? &b2 : nullptr, h, r, other); }   // its carrier's body has gone: nothing holds it
        }
        s->steps.fetch_add(1, std::memory_order_relaxed);
    }
    for (int k = 0; k < 6; ++k) {
        float* l = o->J1l + k * o->rowskip;
        float* a = o->J1a + k * o->rowskip;
        l[0] = r[k].l.x; l[1] = r[k].l.y; l[2] = r[k].l.z;
        a[0] = r[k].a.x; a[1] = r[k].a.y; a[2] = r[k].a.z;
        if (two && o->J2l && o->J2a) {
            float* l2 = o->J2l + k * o->rowskip;
            float* a2 = o->J2a + k * o->rowskip;
            l2[0] = -r[k].l.x; l2[1] = -r[k].l.y; l2[2] = -r[k].l.z;
            a2[0] = -other[k].x; a2[1] = -other[k].y; a2[2] = -other[k].z;
        }
        o->c[k] = r[k].c;
        o->cfm[k] = r[k].cfm;
        o->lo[k] = r[k].lo;
        o->hi[k] = r[k].hi;
    }
}
// The engine's layout against its own getters, on a real body and a fresh AMotor. nullptr = all as expected.
const char* DriveLayoutWrong(uintptr_t joint, void* body)
{
    const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    const auto pos = reinterpret_cast<GetVecFn>(GetProcAddress(en, kExpGetPos)), quat = reinterpret_cast<GetVecFn>(GetProcAddress(en, kExpGetQuat)),
               vel = reinterpret_cast<GetVecFn>(GetProcAddress(en, kExpGetVel));
    const auto mass = reinterpret_cast<float(__fastcall*)(void*)>(GetProcAddress(en, kExpGetMass));
    if (!pos || !quat || !vel || !mass) { return "a body getter is not exported"; }
    const uintptr_t b = reinterpret_cast<uintptr_t>(body);
    __try {
        const auto at = [b](size_t off) { return reinterpret_cast<const float*>(b + off); };
        if (pos(body) != at(kBPos) || quat(body) != at(kBQuat) || vel(body) != at(kBVel) || g_api.angVel(body) != at(kBSpin)) { return "the body's pose is elsewhere"; }
        if (mass(body) != *at(kBMass)) { return "the body's mass is elsewhere"; }
        for (int r = 0; r < 3; ++r) {   // inertia x its inverse = 1, as 3 rows of 4
            for (int k = 0; k < 3; ++k) {
                float s = 0.0f;
                for (int i = 0; i < 3; ++i) { s += at(kBI)[4 * r + i] * at(kBInvI)[4 * i + k]; }
                if (!(std::fabs(s - (r == k ? 1.0f : 0.0f)) < 0.05f)) { return "the body's inertia is elsewhere"; }
            }
        }
        if (*reinterpret_cast<const uintptr_t*>(joint + kJointTableOff) != g_engine + kRvaAMotorTable) { return "the joint's table is not the AMotor's"; }
        if (*reinterpret_cast<const uintptr_t*>(joint + kJointBodyOff) != b) { return "the joint's first body is not ours"; }
        std::memcpy(&g_ourTable, reinterpret_cast<const void*>(g_engine + kRvaAMotorTable), sizeof(g_ourTable));
        if (static_cast<uint32_t>(g_ourTable.size) != 0x170 || static_cast<uint32_t>(g_ourTable.type) != 8) { return "the AMotor's table is not { 0x170, .., 8 }"; }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return "a fault while reading it"; }
    g_ourTable.info1 = reinterpret_cast<void*>(&DriveInfo1);
    g_ourTable.info2 = reinterpret_cast<void*>(&DriveInfo2);
    return nullptr;
}
bool SetTable(uintptr_t joint)
{
    __try { *reinterpret_cast<uintptr_t*>(joint + kJointTableOff) = reinterpret_cast<uintptr_t>(&g_ourTable); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Is j still in the owner's joint list? (-1 = the list could not be read)
int InOwnerList(uintptr_t phys, uintptr_t j)
{
    const uintptr_t base = phys + static_cast<intptr_t>(g_adjust);
    uintptr_t arr = 0;
    unsigned char cnt4[4];
    if (!ReadPtr(base + kOwnerListOff, &arr) || !ReadBytes(base + kOwnerCountOff, cnt4, 4)) { return -1; }
    uint32_t n = 0;
    std::memcpy(&n, cnt4, 4);
    if (n > 4096 || (n && !arr)) { return -1; }
    for (uint32_t i = 0; i < n; ++i) {
        uintptr_t p = 0;
        if (!ReadPtr(arr + 8ull * i, &p)) { return -1; }
        if (p == j) { return 1; }
    }
    return 0;
}

bool Resolve()
{
    if (g_state) { return g_state > 0; }
    const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    if (!en) { Off("engine_x64_rwdi.dll is not loaded"); return false; }
    g_engine = reinterpret_cast<uintptr_t>(en);
    auto get = [&](const char* n) { return reinterpret_cast<void*>(GetProcAddress(en, n)); };
    g_api.attach = reinterpret_cast<AttachFn>(get(kExpAttach));
    g_api.getType = reinterpret_cast<GetTypeFn>(get(kExpGetType));
    g_api.setBreakable = reinterpret_cast<SetBoolFn>(get(kExpSetBreakable));
    g_api.setBreakMode = reinterpret_cast<SetIntFn>(get(kExpSetBreakMode));
    g_api.setBreakForce = reinterpret_cast<SetIntFloatFn>(get(kExpSetBreakForce));
    g_api.setBreakTorque = reinterpret_cast<SetIntFloatFn>(get(kExpSetBreakTorque));
    g_api.isBroken = reinterpret_cast<IsBrokenFn>(get(kExpIsBroken));
    g_api.feedback = reinterpret_cast<VoidFn>(get(kExpFeedback));
    g_api.getForces = reinterpret_cast<GetForcesFn>(get(kExpGetForces));
    g_api.ballAnchor = reinterpret_cast<SetVecFn>(get(kExpBallAnchor));
    g_api.fixedStore = reinterpret_cast<SetFloatFn>(get(kExpFixedStore));
    g_api.getPhysics = reinterpret_cast<GetPhysicsFn>(get(kExpGetPhysics));
    g_api.angVel = reinterpret_cast<GetVecFn>(get(kExpAngVel));
    const char* missing = !g_api.attach ? kExpAttach : !g_api.getType ? kExpGetType : !g_api.setBreakable ? kExpSetBreakable
                        : !g_api.setBreakMode ? kExpSetBreakMode : !g_api.setBreakForce ? kExpSetBreakForce
                        : !g_api.setBreakTorque ? kExpSetBreakTorque : !g_api.isBroken ? kExpIsBroken : !g_api.feedback ? kExpFeedback
                        : !g_api.getForces ? kExpGetForces : !g_api.ballAnchor ? kExpBallAnchor : !g_api.fixedStore ? kExpFixedStore
                        : !g_api.getPhysics ? kExpGetPhysics : !g_api.angVel ? kExpAngVel : nullptr;
    if (missing) {
        char b[256];
        std::snprintf(b, sizeof(b), "export %s missing", missing);
        Off(b);
        return false;
    }
    // the create body must still keep the owner list where InOwnerList reads it
    unsigned char body[0x90];
    if (!ReadBytes(g_engine + kSlots[1].rva, body, sizeof(body)) || !BodyUsesOwnerList(body, sizeof(body))) {
        Off("CreateBall (+39B450) no longer reads the owner list at +0x210 / +0x218 - a different engine build");
        return false;
    }
    g_state = 1;
    LOG("[JOINT] READY - 13 joint exports resolved, the owner list checked in CreateBall (+39B450); the IPhysics slots 23-30 are checked "
        "on the first physics object. Joints are made %s.", PhysJointSpike ? "by the J0 spike (physics_joint_spike ON)" : "only by clients");
    return true;
}

// Every slot we may call on this vtable: a thunk to the expected body with the same this-adjustment.
bool VtableOk(uintptr_t vt)
{
    for (int i = 0; i < g_nOkVt; ++i) { if (g_okVt[i] == vt) { return true; } }
    int32_t adj0 = 0;
    for (const SlotRva& s : kSlots) {
        uintptr_t entry = 0;
        unsigned char b[12];
        int32_t adj = 0;
        uint64_t tgt = 0;
        if (!ReadPtr(vt + 8ull * s.slot, &entry) || !ReadBytes(entry, b, 12) || !DecodeThunk(b, entry, &adj, &tgt)) {
            char m[200];
            std::snprintf(m, sizeof(m), "slot %d (%s) on vtable +%llX is not an `add rcx; jmp` thunk (entry +%llX)", s.slot, s.what,
                          static_cast<unsigned long long>(vt - g_engine), static_cast<unsigned long long>(entry - g_engine));
            Off(m);
            return false;
        }
        if (tgt - g_engine != s.rva || (s.slot != 23 && adj != adj0)) {
            char m[200];
            std::snprintf(m, sizeof(m), "slot %d is not %s (found +%llX, adjust %d) - a different engine build", s.slot, s.what,
                          static_cast<unsigned long long>(tgt - g_engine), adj);
            Off(m);
            return false;
        }
        if (s.slot == 23) { adj0 = adj; }
    }
    if (adj0 != -0x700) { LOG("[JOINT] note: the thunks' adjustment is %d (expected -1792) - used as read", adj0); }
    g_adjust = adj0;
    if (g_nOkVt < 8) { g_okVt[g_nOkVt++] = vt; }
    LOG("[JOINT] vtable +%llX: slots 23-30 verified (Destroy, Ball, Hinge, Slider, Universal, Hinge2, Fixed, AMotor; adjust %d)",
        static_cast<unsigned long long>(vt - g_engine), adj0);
    return true;
}

float Len3(const float v[3]) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

// The physics of body `body` of obj, and that body. False = none.
bool PhysOf(void* obj, int body, void** bodyPtr, void** phys)
{
    *bodyPtr = BodyGrabBodyPtr(obj, body);
    *phys = nullptr;
    return *bodyPtr && SafeGetPhysics(*bodyPtr, phys) && *phys;
}

void DestroyEntry(Entry& e, const char* why)
{
    const int in = InOwnerList(e.physics, e.joint);
    const bool ok = in == 1 && SafeDestroy(reinterpret_cast<void*>(e.physics), reinterpret_cast<void*>(e.joint));
    if (in == 1 && !ok) { Off("a fault in DestroyJoint"); }
    if (Line()) {
        LOG("[JOINT] DESTROYED %s #%d (%s) after %.1f s - %s | peak force %.0f N%s", TypeName(e.type), e.id, PurposeName(e.purpose),
            (GetTickCount64() - e.madeMs) / 1000.0f, why, e.peakForce, in == 1 ? (ok ? "" : " *** FAULT ***") : " (not in its list: left alone)");
    }
    if (DriveSlot* s = DriveOf(e.joint)) { s->joint.store(0, std::memory_order_release); }
    Free(e);
}

void ForgetEntry(Entry& e, const char* why)
{
    if (Line()) { LOG("[JOINT] FORGOT %s #%d (%s) untouched - %s", TypeName(e.type), e.id, PurposeName(e.purpose), why); }
    if (DriveSlot* s = DriveOf(e.joint)) { s->joint.store(0, std::memory_order_release); }
    Free(e);
}

// Who the engine told about the break (the callback's receiver) - read only.
void LogBreakReceiver(const Entry& e)
{
    uintptr_t base = 0, x = 0, recv = 0, vt = 0, fn = 0;
    const bool ok = ReadPtr(e.joint + kJointUserdataOff, &base) && base && ReadPtr(base + kBaseToX, &x) && x &&
                    ReadPtr(x + kXToReceiver, &recv) && recv && ReadPtr(recv, &vt) && ReadPtr(vt + kReceiverBreakSlot, &fn);
    if (!Line()) { return; }
    if (!ok) { LOG("[JOINT]   OnPhysicsBreakJoint's receiver: unreadable"); return; }
    LOG("[JOINT]   OnPhysicsBreakJoint went to control object %p (vtable +%llX): its handler +%llX%s", reinterpret_cast<void*>(recv),
        static_cast<unsigned long long>(vt - g_engine), static_cast<unsigned long long>(fn - g_engine),
        fn - g_engine == kRvaDefaultBreakHandler ? " = the empty default (no one else acts on it)" : " - NOT the default: someone handles it");
}

}  // namespace

bool JointsReady() { return Resolve(); }

int JointCreate(Type t, void* objA, int bodyA, void* objB, int bodyB, const float anchor[3], Purpose p, const JointBreak* brk)
{
    if (!Resolve()) { return 0; }
    const int slot = CreateSlot(t);
    if (t != Type::Ball && t != Type::Fixed && !(t == Type::AMotor && (p == Purpose::Hold || p == Purpose::Impale || p == Purpose::Wheels))) {
        if (Line()) { LOG("[JOINT] refused: %s joints are not wired yet (J0 makes Ball and Fixed)", TypeName(t)); }
        return 0;
    }
    void* bA = nullptr;
    void* phys = nullptr;
    if (!objA || !PhysOf(objA, bodyA, &bA, &phys)) {
        if (Line()) { LOG("[JOINT] refused: object %p body %d has no physics body", objA, bodyA); }
        return 0;
    }
    void* bB = nullptr;
    if (objB) {
        void* physB = nullptr;
        if (!PhysOf(objB, bodyB, &bB, &physB)) {
            if (Line()) { LOG("[JOINT] refused: the other object %p body %d has no physics body", objB, bodyB); }
            return 0;
        }
        if (bB == bA) { if (Line()) { LOG("[JOINT] refused: both ends are the same body"); } return 0; }
    }
    uintptr_t vt = 0;
    if (!ReadPtr(reinterpret_cast<uintptr_t>(phys), &vt) || !VtableOk(vt)) { return 0; }
    int idA = -1, idB = -1;
    if (!BodyGrabObjectId(objA, &idA) || (objB && !BodyGrabObjectId(objB, &idB))) {
        if (Line()) { LOG("[JOINT] refused: an object has no id (it cannot be checked alive later)"); }
        return 0;
    }
    if (Count(g_reg) >= kMaxJoints) {   // full: the oldest spike joint makes room; a full table of client joints refuses
        Entry* o = Oldest(g_reg, true);
        if (!o) { if (Line()) { LOG("[JOINT] refused: %d joints alive (the table is full)", kMaxJoints); } return 0; }
        DestroyEntry(*o, "the table is full (the oldest spike joint makes room)");
    }
    void* j = nullptr;
    if (!SafeCreate(phys, slot, &j)) { Off("a fault in a create slot"); return 0; }
    if (!j) { if (Line()) { LOG("[JOINT] refused: slot %d returned no joint", slot); } return 0; }
    alignas(16) float a4[4] = { anchor ? anchor[0] : 0.0f, anchor ? anchor[1] : 0.0f, anchor ? anchor[2] : 0.0f, 0.0f };
    const bool breakable = brk && (brk->forceN > 0.0f || brk->torqueNm > 0.0f);
    const int mode = breakable ? BreakMode(objB != nullptr, brk->forceN > 0.0f, brk->torqueNm > 0.0f) : 0;
    int typeBack = -1;
    if (!SafeSetup(j, t, bA, bB, a4, mode, breakable ? brk->forceN : 0.0f, breakable ? brk->torqueNm : 0.0f, &typeBack)) {
        SafeDestroy(phys, j);
        Off("a fault while setting a joint up");
        return 0;
    }
    if (typeBack != static_cast<int>(t)) {
        SafeDestroy(phys, j);
        char m[160];
        std::snprintf(m, sizeof(m), "slot %d made a joint of type %d, not %s (%d)", slot, typeBack, TypeName(t), static_cast<int>(t));
        Off(m);
        return 0;
    }
    Entry* e = Alloc(g_reg);
    e->type = t;
    e->purpose = p;
    e->joint = reinterpret_cast<uintptr_t>(j);
    e->physics = reinterpret_cast<uintptr_t>(phys);
    e->ownerObj = objA;
    e->ownerId = idA;
    e->ownerBody = bodyA;
    e->otherObj = objB;
    e->otherId = idB;
    e->otherBody = bodyB;
    e->madeMs = e->feedMs = GetTickCount64();
    e->breakable = breakable;
    const int in = InOwnerList(e->physics, e->joint);
    if (Line()) {
        LOG("[JOINT] CREATED %s #%d (%s) between %p body %d and %s%p body %d at (%.2f %.2f %.2f) - owner physics %p, type read back %d, "
            "in its list: %s%s", TypeName(t), e->id, PurposeName(p), objA, bodyA, objB ? "" : "THE WORLD ", objB, bodyB, a4[0], a4[1], a4[2],
            phys, typeBack, in == 1 ? "yes" : in == 0 ? "NO" : "unreadable", in == 1 ? "" : " *** the teardown will forget it ***");
        if (breakable) {
            LOG("[JOINT]   breakable: mode 0x%02X, force %.0f N, torque %.0f N m", mode, brk->forceN, brk->torqueNm);
        }
    }
    return e->id;
}

void JointEnd(int id)
{
    if (Entry* e = Find(g_reg, id)) { e->purposeOver = true; }
}

namespace {
int CreateRows(void* obj, int body, void* other, int otherBody, Purpose what)
{
    if (g_driveState < 0) { return 0; }
    DriveSlot* s = nullptr;
    for (DriveSlot& x : g_drive) { if (!x.joint.load(std::memory_order_acquire)) { s = &x; break; } }
    void* bp = BodyGrabBodyPtr(obj, body);
    if (!s || !bp) { return 0; }
    const int id = JointCreate(Type::AMotor, obj, body, other, otherBody, nullptr, what, nullptr);   // an AMotor without axes: it does nothing yet
    Entry* e = id ? Find(g_reg, id) : nullptr;
    if (!e) { return 0; }
    if (!g_driveState) {
        const char* wrong = DriveLayoutWrong(e->joint, bp);
        g_driveState = wrong ? -1 : 1;
        LOG("[PROP-HOLD] %s%s", wrong ? "*** the joint hold is OFF, the old holds stay: " : "READY - the engine's joint table and body layout are as read; our six rows run in its solver",
            wrong ? wrong : "");
    }
    if (g_driveState < 0) { e->purposeOver = true; return 0; }
    if (other) {   // the second body must be where the rows read it
        uintptr_t p1 = 0, p2 = 0;
        if (!ReadPtr(e->joint + kJointBodyOff, &p1) || !ReadPtr(e->joint + kJointBody2Off, &p2) || p1 != reinterpret_cast<uintptr_t>(bp) ||
            p2 != reinterpret_cast<uintptr_t>(BodyGrabBodyPtr(other, otherBody))) {
            if (Line()) { LOG("[JOINT] *** #%d: its two bodies are not where they were read - not used ***", id); }
            e->purposeOver = true;
            return 0;
        }
    }
    AcquireSRWLockExclusive(&s->lock);
    s->what = what;
    s->spit = impale::Spit{};
    s->wheels = cart::Wheels{};
    s->d = hold::Drive{};
    ReleaseSRWLockExclusive(&s->lock);
    s->steps.store(0, std::memory_order_relaxed);
    s->joint.store(e->joint, std::memory_order_release);
    if (!SetTable(e->joint)) { s->joint.store(0, std::memory_order_release); e->purposeOver = true; return 0; }
    return id;
}
template <class T> bool SetRows(int id, T DriveSlot::*where, const T& v)
{
    Entry* e = Find(g_reg, id);
    DriveSlot* s = e ? DriveOf(e->joint) : nullptr;
    if (!s) { return false; }
    AcquireSRWLockExclusive(&s->lock);
    s->*where = v;
    ReleaseSRWLockExclusive(&s->lock);
    return true;
}
}  // namespace
int JointCreateDrive(void* obj, int body) { return CreateRows(obj, body, nullptr, -1, Purpose::Hold); }
int JointCreateSpit(void* obj, int body, void* other, int otherBody) { return CreateRows(obj, body, other, otherBody, Purpose::Impale); }
int JointCreateWheels(void* obj, int body) { return CreateRows(obj, body, nullptr, -1, Purpose::Wheels); }
bool JointDriveSet(int id, const hold::Drive& d) { return SetRows(id, &DriveSlot::d, d); }
bool JointSpitSet(int id, const impale::Spit& s) { return SetRows(id, &DriveSlot::spit, s); }
bool JointWheelsSet(int id, const cart::Wheels& w) { return SetRows(id, &DriveSlot::wheels, w); }
bool JointBodyRead(void* obj, int body, hold::Body* out)
{
    const uintptr_t b = reinterpret_cast<uintptr_t>(BodyGrabBodyPtr(obj, body));
    if (g_driveState <= 0 || !b || !ReadBodyAt(b, out)) { return false; }
    const float l = out->q.x * out->q.x + out->q.y * out->q.y + out->q.z * out->q.z + out->q.w * out->q.w;
    return hold::Finite(out->pos) && l > 0.9f && l < 1.1f && out->mass > 0.0f;
}
unsigned JointDriveSteps(int id)
{
    Entry* e = Find(g_reg, id);
    DriveSlot* s = e ? DriveOf(e->joint) : nullptr;
    return s ? s->steps.load(std::memory_order_relaxed) : 0u;
}
bool JointDrivesOk() { return g_driveState >= 0 && Resolve(); }
bool JointBodyPose(void* obj, int body, float pos[3], float q[4])
{
    const uintptr_t b = reinterpret_cast<uintptr_t>(BodyGrabBodyPtr(obj, body));
    if (g_driveState <= 0 || !b || !ReadBytes(b + kBPos, reinterpret_cast<unsigned char*>(pos), 12) || !ReadBytes(b + kBQuat, reinterpret_cast<unsigned char*>(q), 16)) { return false; }
    for (int k = 0; k < 3; ++k) { if (!std::isfinite(pos[k])) { return false; } }
    const float l = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
    return l > 0.9f && l < 1.1f;
}

bool JointAlive(int id) { return Find(g_reg, id) != nullptr; }

bool JointForce(int id, float f[3], float* mag)
{
    Entry* e = Find(g_reg, id);
    if (!e || g_state <= 0 || InOwnerList(e->physics, e->joint) != 1) { return false; }
    float f2[3];
    if (!SafeForces(reinterpret_cast<void*>(e->joint), f, f2)) { Off("a fault reading a joint's force"); return false; }
    *mag = Len3(f);
    return true;
}

bool JointBodyAngVel(void* obj, int body, float w[3])
{
    if (!Resolve()) { return false; }
    void* b = BodyGrabBodyPtr(obj, body);
    return b && SafeAngVel(b, w);
}

void JointTick(uintptr_t player, void* const held[2])
{
    COSTP("joints");
    if (!player) { return; }   // a loading screen: nothing is called; the alive checks decide when the player is back
    if (PlayerChanged(g_player, player)) {   // a level change / reload: ODE freed every joint with the world - never call into them
        for (Entry& e : g_reg.e) { if (e.id) { ForgetEntry(e, "the player changed (a level change): the world took it"); } }
        g_spike = SpikeState{};
    }
    g_player = player;
    if (g_spikeWasOn && !PhysJointSpike) {   // the switch went off: the spike's joints go
        for (Entry& e : g_reg.e) {
            if (e.id && (e.purpose == Purpose::SpikePair || e.purpose == Purpose::SpikeHang || e.purpose == Purpose::SpikeBreak)) {
                e.purposeOver = true;
            }
        }
    }
    g_spikeWasOn = PhysJointSpike;
    if (!Count(g_reg)) { return; }
    const ULONGLONG now = GetTickCount64();
    for (Entry& e : g_reg.e) {
        if (!e.id) { continue; }
        if (g_state <= 0) { ForgetEntry(e, "joints are off (a fault): nothing is called any more"); continue; }
        Facts f;
        f.ownerAlive = BodyGrabObjectAlive(e.ownerObj, e.ownerId);
        if (f.ownerAlive) {
            void* b = nullptr;
            void* ph = nullptr;
            f.physicsSame = PhysOf(e.ownerObj, e.ownerBody, &b, &ph) && reinterpret_cast<uintptr_t>(ph) == e.physics;
            if (f.physicsSame) { f.inOwnerList = InOwnerList(e.physics, e.joint) == 1; }
        }
        f.hasOther = e.otherObj != nullptr;
        f.otherAlive = f.hasOther && BodyGrabObjectAlive(e.otherObj, e.otherId);
        if (f.ownerAlive && f.physicsSame && f.inOwnerList) {
            bool br = false;
            if (e.breakable && !SafeIsBroken(reinterpret_cast<void*>(e.joint), &br)) { Off("a fault in IsBroken"); }
            f.broken = br;
            // spike B: a hand took the hanging prop back
            if (e.purpose == Purpose::SpikeHang) {
                const bool nowHeld = held && (held[0] == e.ownerObj || held[1] == e.ownerObj);
                if (NewGrab(e.wasHeld, nowHeld)) {
                    e.purposeOver = true;
                    if (Line()) { LOG("[JOINT] #%d: a hand took the hanging prop %p back", e.id, e.ownerObj); }
                }
                e.wasHeld = nowHeld;
            }
            // the force it carries: the peak, and a line each second
            float f1[3], f2[3];
            if (!f.broken && SafeForces(reinterpret_cast<void*>(e.joint), f1, f2)) {
                const float m1 = Len3(f1), m2 = Len3(f2);
                if (m1 > e.peakForce) { e.peakForce = m1; }
                if (now - e.feedMs >= 1000 && e.purpose != Purpose::Hold && e.purpose != Purpose::Impale && e.purpose != Purpose::Wheels) {   // these log their own
                    e.feedMs = now;
                    if (Line()) {
                        LOG("[JOINT] #%d %s: force on body 1 %.0f N (peak %.0f), body 2 %.0f N", e.id, TypeName(e.type), m1, e.peakForce, m2);
                    }
                }
            }
        }
        f.purposeOver = e.purposeOver;
        f.ageMs = now - e.madeMs;
        f.lifetimeMs = LifetimeMs(e.purpose);
        Why why = Why::None;
        const Verdict v = Decide(f, &why);
        if (v == Verdict::Keep) { continue; }
        if (why == Why::Broken) {
            if (Line()) { LOG("[JOINT] BROKE %s #%d (%s) at a peak of %.0f N", TypeName(e.type), e.id, PurposeName(e.purpose), e.peakForce); }
            LogBreakReceiver(e);
        }
        if (v == Verdict::Destroy) { DestroyEntry(e, WhyName(why)); }
        else { ForgetEntry(e, WhyName(why)); }
    }
}

void JointSpikeTick(void* const held[2], const int heldBody[2], const float handSpeed[2], const float palm[2][3])
{
    if (!PhysJointSpike || !Resolve()) { return; }
    SpikeIn in;
    in.held[0] = held[0];
    in.held[1] = held[1];
    in.handSpeed[0] = handSpeed[0];
    in.handSpeed[1] = handSpeed[1];
    in.nowMs = GetTickCount64();
    const SpikeOut o = SpikeStep(g_spike, in);
    if (o.g == Gesture::None) { return; }
    if (o.g != Gesture::PairA) {   // B / C never stack on a prop a spike joint already holds (one hand let go after A or C)
        if (Entry* e = FindSpikeOn(g_reg, o.a)) {
            if (Line()) { LOG("[JOINT] spike %s: prop %p already has joint #%d - nothing more made", o.g == Gesture::HangB ? "B" : "C", o.a, e->id); }
            return;
        }
    }
    // room for one more spike joint
    if (CountSpike(g_reg) >= kMaxSpikeJoints && o.g != Gesture::PairA) {
        if (Entry* old = Oldest(g_reg, true)) { DestroyEntry(*old, "the spike keeps at most 4 joints (the oldest goes)"); }
    }
    if (o.g == Gesture::PairA) {
        if (Entry* e = FindPair(g_reg, o.a, o.b)) {   // the toggle: the same pair again
            if (Line()) { LOG("[JOINT] spike A: the same two props held again - their joint #%d goes", e->id); }
            e->purposeOver = true;
            return;
        }
        if (CountSpike(g_reg) >= kMaxSpikeJoints) {
            if (Entry* old = Oldest(g_reg, true)) { DestroyEntry(*old, "the spike keeps at most 4 joints (the oldest goes)"); }
        }
        float ca[3], cb[3], ma = 0.0f, mb = 0.0f;
        int ia = -1, ib = -1;
        if (BodyGrabBodyNear(const_cast<void*>(o.a), palm[0], &ia, ca, &ma) != 1 ||
            BodyGrabBodyNear(const_cast<void*>(o.b), palm[1], &ib, cb, &mb) != 1) {
            if (Line()) { LOG("[JOINT] spike A: a prop's physics is gone - nothing made"); }
            return;
        }
        const float mid[3] = { 0.5f * (ca[0] + cb[0]), 0.5f * (ca[1] + cb[1]), 0.5f * (ca[2] + cb[2]) };
        if (Line()) { LOG("[JOINT] spike A: both hands on two props (%.1f kg, %.1f kg), %.2f m apart - joining them", ma, mb,
                          std::sqrt((ca[0] - cb[0]) * (ca[0] - cb[0]) + (ca[1] - cb[1]) * (ca[1] - cb[1]) + (ca[2] - cb[2]) * (ca[2] - cb[2]))); }
        JointCreate(Type::Ball, const_cast<void*>(o.a), heldBody[0] >= 0 ? heldBody[0] : ia, const_cast<void*>(o.b),
                    heldBody[1] >= 0 ? heldBody[1] : ib, mid, Purpose::SpikePair, nullptr);
        return;
    }
    if (o.g == Gesture::HangB) {
        const int h = o.hand;
        if (Line()) { LOG("[JOINT] spike B: the %s hand held prop %p still for 2 s - hanging it from the palm", h ? "LEFT" : "RIGHT", o.a); }
        const int id = JointCreate(Type::Ball, const_cast<void*>(o.a), heldBody[h], nullptr, -1, palm[h], Purpose::SpikeHang, nullptr);
        if (Entry* e = Find(g_reg, id)) { e->wasHeld = true; }
        return;
    }
    // C: both hands on one prop, still
    float c[3], m = 0.0f;
    int bi = -1;
    if (BodyGrabBodyNear(const_cast<void*>(o.a), palm[0], &bi, c, &m) != 1) { return; }
    JointBreak brk;
    brk.forceN = SpikeBreakForceN(m);
    if (Line()) { LOG("[JOINT] spike C: both hands held prop %p (%.1f kg) still for 2 s - fixing it to the world, breaks at %.0f N", o.a, m,
                      brk.forceN); }
    JointCreate(Type::Fixed, const_cast<void*>(o.a), heldBody[0] >= 0 ? heldBody[0] : bi, nullptr, -1, c, Purpose::SpikeBreak, &brk);
}

}  // namespace dlvr
