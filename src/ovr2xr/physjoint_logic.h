// physjoint_logic.h - the engine-free half of the joint layer (J0, plan docs/plans/2026-12-14-physics-joints-holds-skeletons.md).
// physjoint.cpp is the ONLY file that knows engine addresses; everything here is plain data and decisions, unit-tested in
// tests/physjoint_logic_test.cpp. Nothing here assumes ODE beyond the joint TYPE numbers and the breakable flags, which are read back
// from the engine and checked (J5: a Dying Light 2 port replaces physjoint.cpp, not this file).
//
// What PHYSICS verified in engine_x64_rwdi.dll (2026-11-29 build, 11,396,160 bytes) on 2026-12-14 - STATIC, not yet PROVEN in game:
//  - IPhysics vtable slots 23-30 are `add rcx,-0x700; jmp body` thunks (bytes 48 81 C1 00 F9 FF FF E9 rel32) to Destroy / Ball / Hinge /
//    Slider / Universal / Hinge2 / Fixed / type 8. Same thunks in every CODEPhysicsBase vtable (10 vtables reference slot 23).
//  - Create(group): rdx goes straight to ODE's createJoint; the new joint is appended to the owner's list (base +0x210 ptrs, +0x218 count).
//  - THE GAME ITSELF does what we do: gamedll +A88B09 calls slot 29 (Fixed) with group 0, IPhJoint::Attach(j, body, null) (fixed to the
//    world), then IPhJointFixed::StoreRelativeOrientation(1e-4).
//  - Breakable joints (the ODE "breakable joints" patch): flags int at breakInfo +0: 1 = BROKEN (set by the solver), 4 / 8 = check body
//    1's force / torque, 0x10 / 0x20 = body 2's; limits +4 / +8 / +0xC / +0x10. The solver checks body 1 only if it exists, body 2 only
//    if it exists (a joint to the world: use 4 / 8). After each step the engine walks the world's joints: a BROKEN one is detached
//    (dJointAttach(j,0,0)), the callback runs (-> the owner's control object vfunc +0x68 = OnPhysicsBreakJoint), the BROKEN bit is
//    cleared. The joint is NEVER freed by the engine: IsBroken = breakable and both bodies null; we destroy it ourselves.
//  - IPhJoint::GetBreakTorque is folded into GetBreakForce (same body +307690): it returns the FORCE. Do not trust it.
//  - IPhJoint::Attach wakes the bodies only when both exist and have different owners (a joint to the world wakes nothing).
#pragma once
#include <cstdint>
#include <cstring>

namespace physjoint {

// ---- joint types (ODE's typenum; IPhJoint::GetType reads it back from the joint's Vtable) ----
enum class Type : int { Ball = 1, Hinge = 2, Slider = 3, Contact = 4, Universal = 5, Hinge2 = 6, Fixed = 7, AMotor = 8 };

constexpr int kSlotDestroy = 23;
// The IPhysics vtable slot that creates this type; -1 = no create slot (Contact is made only by the collision code).
inline int CreateSlot(Type t)
{
    switch (t) {
    case Type::Ball: return 24;
    case Type::Hinge: return 25;
    case Type::Slider: return 26;
    case Type::Universal: return 27;
    case Type::Hinge2: return 28;
    case Type::Fixed: return 29;
    case Type::AMotor: return 30;
    default: return -1;
    }
}
inline const char* TypeName(Type t)
{
    switch (t) {
    case Type::Ball: return "Ball";
    case Type::Hinge: return "Hinge";
    case Type::Slider: return "Slider";
    case Type::Contact: return "Contact";
    case Type::Universal: return "Universal";
    case Type::Hinge2: return "Hinge2";
    case Type::Fixed: return "Fixed";
    case Type::AMotor: return "AMotor";
    }
    return "?";
}

// ---- the slot check: a vtable entry must be `add rcx, imm32; jmp rel32` (48 81 C1 imm32 E9 rel32) ----
// bytes = the 12 bytes at the thunk's address `at`. Out: the this-adjustment (imm32, -0x700 today) and the jump's absolute target.
inline bool DecodeThunk(const unsigned char b[12], uint64_t at, int32_t* adjust, uint64_t* target)
{
    if (b[0] != 0x48 || b[1] != 0x81 || b[2] != 0xC1 || b[7] != 0xE9) { return false; }
    int32_t imm = 0, rel = 0;
    std::memcpy(&imm, b + 3, 4);
    std::memcpy(&rel, b + 8, 4);
    *adjust = imm;
    *target = at + 12 + static_cast<int64_t>(rel);
    return true;
}
// The create body must still use the owner list we read for membership: `mov ecx,[rbx+0x218]` (8B 8B 18 02 00 00) and
// `mov rcx,[rbx+0x210]` (48 8B 8B 10 02 00 00) somewhere in its first n bytes.
inline bool BodyUsesOwnerList(const unsigned char* body, size_t n)
{
    static const unsigned char cnt[6] = { 0x8B, 0x8B, 0x18, 0x02, 0x00, 0x00 };
    static const unsigned char arr[7] = { 0x48, 0x8B, 0x8B, 0x10, 0x02, 0x00, 0x00 };
    bool a = false, c = false;
    for (size_t i = 0; i + 7 <= n; ++i) {
        if (!c && std::memcmp(body + i, cnt, 6) == 0) { c = true; }
        if (!a && std::memcmp(body + i, arr, 7) == 0) { a = true; }
    }
    return a && c;
}
constexpr size_t kOwnerListOff = 0x210, kOwnerCountOff = 0x218;

// ---- breakable joints ----
constexpr int kBroken = 0x01, kB1Force = 0x04, kB1Torque = 0x08, kB2Force = 0x10, kB2Torque = 0x20;
// The mode for a joint: body 1 always exists; checks on body 2 only when it is a body (not the world).
inline int BreakMode(bool hasBody2, bool force, bool torque)
{
    int m = 0;
    if (force) { m |= kB1Force | (hasBody2 ? kB2Force : 0); }
    if (torque) { m |= kB1Torque | (hasBody2 ? kB2Torque : 0); }
    return m;
}

// ---- what a joint is for (the registry key for teardown rules; the hold core and the blades add theirs) ----
enum class Purpose : int { SpikePair = 0, SpikeHang = 1, SpikeBreak = 2, Hold = 3, Blade = 4, Anchor = 5, Impale = 6, Wheels = 7 };
inline const char* PurposeName(Purpose p)
{
    switch (p) {
    case Purpose::SpikePair: return "spike A (two props)";
    case Purpose::SpikeHang: return "spike B (hang in the air)";
    case Purpose::SpikeBreak: return "spike C (breakable, to the world)";
    case Purpose::Hold: return "hold";
    case Purpose::Blade: return "blade";
    case Purpose::Anchor: return "anchored prop (to the world)";
    case Purpose::Impale: return "on a spike";
    case Purpose::Wheels: return "a cart's wheels";
    }
    return "?";
}
// How long a spike joint may live (ms); 0 = as long as its purpose says (hold / blade end it themselves).
inline uint64_t LifetimeMs(Purpose p)
{
    switch (p) {
    case Purpose::SpikePair: return 120000;
    case Purpose::SpikeHang: return 120000;
    case Purpose::SpikeBreak: return 60000;
    default: return 0;
    }
}

// ---- the teardown verdict, every tick, for every joint we made ----
// KEEP; DESTROY = call slot 23 on the owner (the owner's physics is the same one we made it on and the joint is still in its list);
// FORGET = never touch it again (the owner object died or its physics was replaced: the engine freed the joint with it - a call now
// would be on freed memory). The 28d rule: nothing cached is called without the alive check first.
enum class Verdict : int { Keep = 0, Destroy = 1, Forget = 2 };
struct Facts {
    bool ownerAlive = false;      // BodyGrabObjectAlive(owner object, its id)
    bool physicsSame = false;     // the owner object's physics now == the one the joint was made on
    bool inOwnerList = false;     // the joint pointer is still in that physics' joint list
    bool hasOther = false;        // the joint's other end is an object (not the world)
    bool otherAlive = false;
    bool broken = false;          // IsBroken
    bool purposeOver = false;     // the client ended it (a hold let go, a spike toggled off)
    uint64_t ageMs = 0;
    uint64_t lifetimeMs = 0;      // 0 = none
};
enum class Why : int { None = 0, OwnerGone, PhysicsReplaced, NotInList, OtherGone, Broken, PurposeOver, Expired };
inline const char* WhyName(Why w)
{
    switch (w) {
    case Why::None: return "-";
    case Why::OwnerGone: return "its owner object is gone (the engine freed the joint with it)";
    case Why::PhysicsReplaced: return "its owner's physics was replaced (the old one took the joint with it)";
    case Why::NotInList: return "it is no longer in its owner's joint list";
    case Why::OtherGone: return "the other object is gone";
    case Why::Broken: return "it BROKE";
    case Why::PurposeOver: return "its purpose ended";
    case Why::Expired: return "its time ran out";
    }
    return "?";
}
inline Verdict Decide(const Facts& f, Why* why)
{
    *why = Why::None;
    if (!f.ownerAlive) { *why = Why::OwnerGone; return Verdict::Forget; }
    if (!f.physicsSame) { *why = Why::PhysicsReplaced; return Verdict::Forget; }
    if (!f.inOwnerList) { *why = Why::NotInList; return Verdict::Forget; }
    if (f.hasOther && !f.otherAlive) { *why = Why::OtherGone; return Verdict::Destroy; }
    if (f.broken) { *why = Why::Broken; return Verdict::Destroy; }
    if (f.purposeOver) { *why = Why::PurposeOver; return Verdict::Destroy; }
    if (f.lifetimeMs && f.ageMs >= f.lifetimeMs) { *why = Why::Expired; return Verdict::Destroy; }
    return Verdict::Keep;
}

// ---- the J0 spike's gestures (physics_joint_spike, DEFAULT OFF) ----
//  A: both hands hold two DIFFERENT props for 1 s          -> a Ball joint between them at the midpoint of their centres (toggle: the
//     same pair held again for 1 s destroys it). Let go of one: it dangles from the other.
//  B: ONE hand holds a prop (the other holds nothing), the hand held still (< 0.10 m/s) for 2 s -> a Ball joint prop <-> the world at
//     the palm. Let go: it hangs from that point. Grab it again: the joint is destroyed (it is yours again).
//  C: BOTH hands on the SAME prop, both still (< 0.15 m/s) for 2 s -> a breakable Fixed joint prop <-> the world (200 N or 4x its
//     weight). Let go: it stays in the air. Pull hard: it breaks.
// One fire per gesture: the latch opens only when what the hands hold changes.
enum class Gesture : int { None = 0, PairA = 1, HangB = 2, BreakC = 3 };
struct SpikeIn {
    const void* held[2] = { nullptr, nullptr };   // per hand (0 = RIGHT, 1 = LEFT): the prop physworld's hold has, null = none
    float handSpeed[2] = { 0.0f, 0.0f };          // m/s
    uint64_t nowMs = 0;
};
struct SpikeState {
    const void* lastHeld[2] = { nullptr, nullptr };
    uint64_t since = 0;        // the current composition / stillness started
    bool fired = false;        // this composition already fired
    bool timing = false;
};
struct SpikeOut {
    Gesture g = Gesture::None;
    int hand = -1;             // B: the holding hand
    const void* a = nullptr;   // A: hand 0's prop, B / C: the prop
    const void* b = nullptr;   // A: hand 1's prop
};
constexpr uint64_t kPairMs = 1000, kStillMs = 2000;
constexpr float kStillOneMps = 0.10f, kStillTwoMps = 0.15f;

inline Gesture Classify(const SpikeIn& in, int* hand)
{
    *hand = -1;
    const void* r = in.held[0];
    const void* l = in.held[1];
    if (r && l && r != l) { return Gesture::PairA; }
    if (r && l && r == l) { return Gesture::BreakC; }
    if (r && !l) { *hand = 0; return Gesture::HangB; }
    if (l && !r) { *hand = 1; return Gesture::HangB; }
    return Gesture::None;
}

inline SpikeOut SpikeStep(SpikeState& s, const SpikeIn& in)
{
    SpikeOut out;
    int hand = -1;
    const Gesture g = Classify(in, &hand);
    const bool changed = in.held[0] != s.lastHeld[0] || in.held[1] != s.lastHeld[1];
    if (changed) {
        s.lastHeld[0] = in.held[0];
        s.lastHeld[1] = in.held[1];
        s.fired = false;
        s.timing = false;
    }
    if (g == Gesture::None || s.fired) { s.timing = false; return out; }
    bool still = true;
    uint64_t need = kPairMs;
    if (g == Gesture::HangB) { still = in.handSpeed[hand] < kStillOneMps; need = kStillMs; }
    if (g == Gesture::BreakC) { still = in.handSpeed[0] < kStillTwoMps && in.handSpeed[1] < kStillTwoMps; need = kStillMs; }
    if (!still) { s.timing = false; return out; }
    if (!s.timing) { s.timing = true; s.since = in.nowMs; return out; }
    if (in.nowMs - s.since < need) { return out; }
    s.fired = true;
    s.timing = false;
    out.g = g;
    out.hand = hand;
    if (g == Gesture::PairA) { out.a = in.held[0]; out.b = in.held[1]; }
    else if (g == Gesture::HangB) { out.a = in.held[hand]; }
    else { out.a = in.held[0]; }
    return out;
}

// A spike joint made while the prop was held ends when a hand takes the prop back after letting go (B): the hold edge.
inline bool NewGrab(bool wasHeld, bool nowHeld) { return !wasHeld && nowHeld; }

// Spike C's break force: 200 N, or 4x the prop's weight if that is more (a 30 kg box must not break off under its own weight).
inline float SpikeBreakForceN(float massKg)
{
    const float w4 = 4.0f * 9.81f * (massKg > 0.0f ? massKg : 0.0f);
    return w4 > 200.0f ? w4 : 200.0f;
}

// ---- the registry: every joint we made, a fixed table (no allocation on the game thread) ----
constexpr int kMaxJoints = 32;   // holds 4, the player's body 2, R2's spikes 8, R5's carts 2; anchors and the J0 spike have the rest
struct Entry {
    int id = 0;                   // 0 = free slot; ids count up from 1, never reused in a session
    Type type = Type::Ball;
    Purpose purpose = Purpose::SpikePair;
    uintptr_t joint = 0;          // IPhJoint* (= dxJoint*)
    uintptr_t physics = 0;        // the owner's IPhysics* it was made on
    void* ownerObj = nullptr;     // the control object whose physics owns the joint
    int ownerId = -1;
    int ownerBody = -1;
    void* otherObj = nullptr;     // null = the static world
    int otherId = -1;
    int otherBody = -1;
    uint64_t madeMs = 0, feedMs = 0;
    bool breakable = false;
    bool purposeOver = false;
    bool wasHeld = true;          // B / C: the prop was in a hand at the last tick
    float peakForce = 0.0f;       // N, body 1's feedback
};
struct Registry {
    Entry e[kMaxJoints];
    int nextId = 1;
};
inline int Count(const Registry& r)
{
    int n = 0;
    for (const Entry& x : r.e) { n += x.id != 0; }
    return n;
}
inline Entry* Find(Registry& r, int id)
{
    if (id <= 0) { return nullptr; }
    for (Entry& x : r.e) { if (x.id == id) { return &x; } }
    return nullptr;
}
// A free slot for a new joint, or null when full (the caller destroys Oldest first).
inline Entry* Alloc(Registry& r)
{
    for (Entry& x : r.e) {
        if (x.id == 0) { x = Entry{}; x.id = r.nextId++; return &x; }
    }
    return nullptr;
}
inline Entry* Oldest(Registry& r, bool spikeOnly)
{
    Entry* o = nullptr;
    for (Entry& x : r.e) {
        if (!x.id) { continue; }
        if (spikeOnly && x.purpose != Purpose::SpikePair && x.purpose != Purpose::SpikeHang && x.purpose != Purpose::SpikeBreak) { continue; }
        if (!o || x.madeMs < o->madeMs) { o = &x; }
    }
    return o;
}
inline void Free(Entry& x) { x = Entry{}; }
// The pair A joint between these two objects (either order), or null.
inline Entry* FindPair(Registry& r, const void* a, const void* b)
{
    for (Entry& x : r.e) {
        if (x.id && x.purpose == Purpose::SpikePair &&
            ((x.ownerObj == a && x.otherObj == b) || (x.ownerObj == b && x.otherObj == a))) { return &x; }
    }
    return nullptr;
}
// A spike joint that already holds this object (either end), or null. B and C never stack on a prop that has one: letting go one hand
// after C (or after A) is a new one-hand composition and must not hang the same prop a second time.
inline Entry* FindSpikeOn(Registry& r, const void* obj)
{
    for (Entry& x : r.e) {
        if (x.id && (x.purpose == Purpose::SpikePair || x.purpose == Purpose::SpikeHang || x.purpose == Purpose::SpikeBreak) &&
            (x.ownerObj == obj || x.otherObj == obj)) { return &x; }
    }
    return nullptr;
}
// The player pointer at this update vs the one the joints were made under: true = a level change (ODE freed every joint with the
// world - forget them all, untouched). A null player (a loading screen) is not a change: nothing is called while it is null.
inline bool PlayerChanged(uintptr_t was, uintptr_t now) { return was && now && was != now; }
constexpr int kMaxSpikeJoints = 4;
inline int CountSpike(const Registry& r)
{
    int n = 0;
    for (const Entry& x : r.e) {
        n += x.id && (x.purpose == Purpose::SpikePair || x.purpose == Purpose::SpikeHang || x.purpose == Purpose::SpikeBreak);
    }
    return n;
}

}  // namespace physjoint
