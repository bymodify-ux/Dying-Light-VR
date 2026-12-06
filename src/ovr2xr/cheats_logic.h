// CHEATS - the pure decisions of the Cheats tab (plan docs/superpowers/plans/2026-12-04-cheats-tab.md; spec
// docs/superpowers/specs/2026-12-04-cheats-tab-design.md). No game access here: cheats.cpp / cheats_game.cpp do that.
// Unit test: src_beta/src/tests/cheats_logic_test.cpp.
#pragma once

#include <cstring>

namespace dlvr {
namespace cheats {

// Jay 2026-12-04: "Kick won't be a slider. 4 boxes, 1x, 10x, 100x, 1000". Index 0 = the game's own force (nothing written).
constexpr int kKickBoxCount = 4;

inline int KickIndexClamp(int idx)
{
    return idx < 0 ? 0 : (idx >= kKickBoxCount ? kKickBoxCount - 1 : idx);
}

inline float KickMultiplier(int idx)
{
    constexpr float kMul[kKickBoxCount] = { 1.0f, 10.0f, 100.0f, 1000.0f };
    return kMul[KickIndexClamp(idx)];
}

inline const char* KickLabel(int idx)
{
    static const char* const kLabel[kKickBoxCount] = { "1x", "10x", "100x", "1000x" };
    return kLabel[KickIndexClamp(idx)];
}

// The session test: 1 single player, 0 co-op, -1 unreadable. Jay: "Single-player only, grey it out in co-op"; unreadable counts
// as co-op (spec, "My calls").
inline bool CheatsAllowed(int solo) { return solo == 1; }

// One cheat's apply / restore state. on = the cheat is applied after this step; restored = this step took it off (the caller
// writes back what it changed). A cheat acts only while wanted (its switch) AND allowed (single player).
struct Applied {
    bool on;
    bool restored;
};

inline Applied Step(Applied prev, bool wanted, bool allowed)
{
    const bool on = wanted && allowed;
    return { on, prev.on && !on };
}

// B0: a var-backed value is re-written while ON only when the game changed it (the var copier +C44980 may, cadence NOT read).
// Bit compare, so a NaN live value counts as changed.
inline bool Reassert(float live, float want)
{
    return std::memcmp(&live, &want, sizeof(float)) != 0;
}

// B1 god mode: top up only below a real maximum (NaN either side = no call).
inline bool NeedsTopUp(float health, float maxHealth)
{
    return maxHealth > 0.0f && health < maxHealth;
}

// B4 lockpicks: the ITriggerLock vtables (Steam RVAs; the caller maps the live vtable through buildrva first) -> the byte offset of
// m_UnlimitedLockpicks inside the lock (ENGINE_ARCHITECTURE "### CHEATS - round 3"). -1 = not a known lock: refuse.
constexpr int kLockVtableCount = 5;
struct LockVtable {
    unsigned long long rva;
    int flagOffset;
};
constexpr LockVtable kLockVtables[kLockVtableCount] = {
    { 0x165F558, 288 },   // Container
    { 0x164B488, 288 },   // BodyContainer
    { 0x165A8C8, 120 },   // ComplexContainer
    { 0x165CF18, 120 },   // ComplexContainerArea
    { 0x166DEB0, 432 },   // DoorDI
};
inline int LockFlagOffset(unsigned long long vtRva)
{
    for (const LockVtable& v : kLockVtables) {
        if (v.rva == vtRva) {
            return v.flagOffset;
        }
    }
    return -1;
}

// B5 invisible: the replacement answer for PlayerDI vt slot 289 ("is this target hidden from this AI").
inline bool HiddenAnswer(bool active, bool isLocal, bool original)
{
    return (active && isLocal) || original;
}

// RUN CH3 fix (trace 20261205_1400): a player variable held at its original x a multiplier - B10 the kick damage vars 446
// KickBaseDamageMul / 450 AirKickBaseDamageMul x the box (read only by the kick damage +D01C60); B8 the rope speed var 87
// RopeLocomotionVelocity x kGrappleSpeedMul (read only by +D777D0). Its one caller (cheats.cpp VarRowTick) calls it only with
// mul > 0 (trace 20261205_1510 removed the unreachable inner test).
inline float ScaledVar(float original, float mul)
{
    return original * mul;
}

// RUN CH4 fix (trace 20261205_1430), the reference mod's +A6070: the kick force +D01B70 returns x the box; a multiplier that is
// not a positive number keeps the game's force. Every kick kind is scaled, the dropkick included (RUN CH6, trace 20261205_1540 -
// Jay: "Dropkick & shoulder charge don't work, They're using stock values"; the mod leaves the dropkick alone, Jay wants it in).
inline float KickForceScaled(float force, float mul)
{
    return mul > 0.0f ? force * mul : force;
}
// The shoulder charge (the mod's "ramming", +A75E0): the hit is passed force -1 = the item's default (+C4D920 :270); x the box.
// No multiplier: the passed value unchanged (-1 stays -1, the game resolves it as before).
inline float RamForce(float passed, float dflt, float mul)
{
    if (!(mul > 0.0f)) { return passed; }
    return (passed < 0.0f ? dflt : passed) * mul;
}

// The mod's +A78C0: a player variable is { +8 value, +12 base, +16 add, +20 mul } and the game recomputes value = (mul + 1) x base
// + add, so a held value is written at its BASE and the value recomputed the same way.
inline float VarRecompute(float base, float add, float mul)
{
    return (mul + 1.0f) * base + add;
}
// RUN CH5 (trace 20261205_1510): the base whose recompute lands exactly on `target`. mul + 1 == 0 (or a non-finite result): no base
// reaches it - returns the target (the caller then holds the value as before).
inline float VarBaseFor(float target, float add, float mul)
{
    const float k = mul + 1.0f;
    if (k == 0.0f) { return target; }
    const float b = (target - add) / k;
    return (b == b && b - b == 0.0f) ? b : target;
}

// The mod's +A2ED0 (the grapple's long launch): in the throw (rope state 2) the game's deadline (+100) is saved while the time
// (+96) is <= kLaunchArmS and it lies in kLaunchNativeMin..Max; the hook event then sets it to FLT_MAX (wait for the hook). On a
// long throw, once the time passes the saved deadline + kLaunchSlackS, the deadline is expired (= the time) once -> the catch.
constexpr float kLaunchArmS = 0.25f;
constexpr float kLaunchNativeMin = 0.05f;
constexpr float kLaunchNativeMax = 2.0f;
constexpr float kLaunchSlackS = 0.1f;
constexpr float kLaunchWaitForever = 3.4028235e38f;   // FLT_MAX, the hook event's value (+D74E1A c7 43 64 ff ff 7f 7f)
struct LaunchTrack { bool armed; bool fired; float native; bool waited; float lastTime; float firstDeadline; bool sampled; bool wasLong; };
// Returns the deadline to write, or -1 for none.
inline float LaunchStep(LaunchTrack& t, float time, float deadline, bool longThrow)
{
    if (!t.sampled) { t.sampled = true; t.firstDeadline = deadline; }
    t.lastTime = time;
    t.waited = t.waited || deadline == kLaunchWaitForever;
    t.wasLong = t.wasLong || longThrow;
    if (!t.armed && time <= kLaunchArmS && deadline >= kLaunchNativeMin && deadline <= kLaunchNativeMax) {
        t.armed = true; t.native = deadline;
        return -1.0f;
    }
    if (!t.armed || t.fired || !longThrow || deadline != kLaunchWaitForever || time < t.native + kLaunchSlackS) { return -1.0f; }
    t.fired = true;
    return time;
}

// RUN CH1 fix: Shoot +DA0160 decrements the clip at +DA181D `ff ca` (dec edx); `66 90` (one 2-byte nop) writes the count back
// unchanged. 0 = the original, 1 = ours, -1 = neither (a different build or another patch: refuse).
inline int MagSiteState(unsigned char b0, unsigned char b1)
{
    if (b0 == 0xFF && b1 == 0xCA) { return 0; }
    if (b0 == 0x66 && b1 == 0x90) { return 1; }
    return -1;
}

// RUN CH1 fix: the game ends a grapple pull when its time reaches its limit (3 s). With the long range, the pull is kept alive
// kGrappleGraceS ahead while the player still closes on the hook (kGrappleProgressM within kGrappleStallS); a stalled pull (a
// wall) is left to the game's own limit, as without the cheat.
constexpr float kGrappleGraceS = 1.0f;
constexpr float kGrappleProgressM = 0.25f;
constexpr float kGrappleStallS = 1.0f;
struct PullTrack { float best; float sinceBest; };   // best < 0 = no sample yet
inline PullTrack TrackPull(PullTrack t, float dist, float dt)
{
    if (t.best < 0.0f || dist < t.best - kGrappleProgressM) { return { dist, 0.0f }; }
    return { t.best, t.sinceBest + dt };
}
inline bool PullProgressing(PullTrack t) { return t.sinceBest < kGrappleStallS; }
inline float HeldPullLimit(float inPull, float limit, bool progressing)
{
    if (!progressing) { return limit; }
    const float want = inPull + kGrappleGraceS;
    return want > limit ? want : limit;
}

// Jay 2026-12-05: "1,000,000" (B6) and "200k" (B7). B8's range and B11's scale are proposed values (Tier D, tuned if need be).
constexpr float kInfiniteDurabilityMul = 1000000.0f;
constexpr int kCashPerPress = 200000;
constexpr float kGrappleRange = 1000.0f;
constexpr float kGrappleSpeedMul = 3.0f;   // RUN CH3 (trace 20261205_1400): proposed, Tier D - the player's own var 87 is logged
constexpr float kLowGravityScale = 1.0f / 6.0f;

}  // namespace cheats
}  // namespace dlvr
