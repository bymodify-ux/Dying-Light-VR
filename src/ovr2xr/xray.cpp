// xray.cpp - see xray.h. Read from OUR gamedll 97046bba (2026-12-16):
//   +AEEAD0(ai, meshElem, const vec3* at, const vec3* out, player) makes the x-ray object (skeleton.msh, skin "xray tension") on that bone, puts it a
//     little under the skin along -out, and plays its sound through the player. out = the skin's normal, so against the blow. Two callers: the melee hit
//     (+DCD0A9) and a body that falls hard (+2B775E). The melee one first asks for a dice roll (skill values 856 / 858), one x-ray per attack, an enemy
//     that stands, ...: none of that is in the function itself.
//   The slow motion is the melee controller's: +140 = 1 (which: 1.0 s of real time, table +139F348), +30C = the clock's time now, +31C = 1. Its own
//     update (+DC38A0) ends it. The game gives it only when [level + E08] == 1 (alone, not co-op) - and so do we.
#include "xray.h"
#include "xray_logic.h"

#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "bodygrab.h"
#include "cheats_game.h"
#include "../common/buildrva.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

int FistXray = xray::kOften;
bool ThrowXray = true;
bool PropXray = true;

namespace {

namespace cg = ::dlvr::cheatgame;

constexpr uintptr_t kMakeRva = 0xAEEAD0, kClockRva = 0x1C11A70;
constexpr unsigned char kMakeHead[24] = { 0x48, 0x85, 0xC9, 0x0F, 0x84, 0x3E, 0x04, 0x00, 0x00, 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x18, 0x48, 0x89, 0x70, 0x20, 0x55, 0x41, 0x56, 0x41 };
constexpr size_t kMeleeCtlOff = 3088;   // PlayerDI -> the melee controller (pushgrab.cpp)
constexpr size_t kSlowKind = 0x140, kSlowAt = 0x30C, kSlowOn = 0x31C, kLevelSolo = 0xE08, kClockNow = 0x158;

using MakeFn = void(__fastcall*)(void* ai, int elem, const float* at, const float* out, void* player);
using LevelFn = void*(__fastcall*)(const void* gsObject);
using NowFn = float(__fastcall*)(void* clock);

bool SameBytes(uintptr_t at)
{
    __try { return std::memcmp(reinterpret_cast<const void*>(at), kMakeHead, sizeof(kMakeHead)) == 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
MakeFn Make()
{
    static int s_state = 0;   // 0 not asked, 1 found, -1 refused
    static MakeFn s_fn = nullptr;
    const uintptr_t gd = cg::GameBase();
    if (s_state || !gd) { return s_fn; }
    const uintptr_t at = gd + ::dlvr::buildrva::Gd(kMakeRva);
    const bool same = SameBytes(at);
    s_state = same ? 1 : -1;
    if (same) { s_fn = reinterpret_cast<MakeFn>(at); }
    LOG("[XRAY] the game's x-ray %s", same ? "found: hits of ours can show it" : "NOT found (another build of the game): off");
    return s_fn;
}

bool CallMake(MakeFn fn, void* ai, int elem, const float at[3], const float out[3], void* player)
{
    __try { fn(ai, elem, at, out, player); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

LevelFn LevelGetter()
{
    static const LevelFn s_fn = [] {
        HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
        return reinterpret_cast<LevelFn>(en ? GetProcAddress(en, "?GetLevel@IGSObject@@QEBAPEAVILevel@@XZ") : nullptr);
    }();
    return s_fn;
}

// 1 = started, 0 = not (co-op), -1 = something could not be read
int SlowDown(uintptr_t player)
{
    const LevelFn getLevel = LevelGetter();
    uintptr_t ctl = 0, clock = 0;
    if (!getLevel || !cg::ReadPtr(player + kMeleeCtlOff, ctl) || !ctl || !cg::ReadPtr(cg::GameBase() + ::dlvr::buildrva::Gd(kClockRva), clock) || !clock) { return -1; }
    __try {
        const auto level = reinterpret_cast<uintptr_t>(getLevel(reinterpret_cast<const void*>(player + 0x28)));
        if (!level) { return -1; }
        if (*reinterpret_cast<const int*>(level + kLevelSolo) != 1) { return 0; }
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(clock);
        const float now = (*reinterpret_cast<const NowFn*>(vt + kClockNow))(reinterpret_cast<void*>(clock));
        *reinterpret_cast<float*>(ctl + kSlowAt) = now;
        *reinterpret_cast<int*>(ctl + kSlowKind) = 1;
        *reinterpret_cast<unsigned char*>(ctl + kSlowOn) = 1;
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// 0..99, xorshift: no CRT state shared with the game
int Roll()
{
    static uint32_t s = static_cast<uint32_t>(GetTickCount64()) | 1u;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return static_cast<int>(s % 100u);
}

}  // namespace

bool XrayStrike(void* ai, void* player, const float at[3], const float blow[3], float mps, int by, const char** why)
{
    static xray::State s_state;
    static int s_faults = 0;
    static const char* const kBy[xray::kByN] = { "a punch", "a throw", "a kicked thing", "a live charge", "a thrown prop", "a swung prop", "a falling prop" };
    const char* dummy = nullptr;
    if (!why) { why = &dummy; }
    if (!ai || !player || !at || !blow) { *why = "no enemy / player / place"; return false; }
    if (by < 0 || by >= xray::kByN) { *why = "unknown kind"; return false; }
    if (by == xray::kFist ? !FistXray : xray::ChanceOf(by) ? !PropXray : !ThrowXray) { *why = "switched off"; return false; }
    if (s_faults >= 3) { *why = "off after 3 faults"; return false; }
    const float l = std::sqrt(blow[0] * blow[0] + blow[1] * blow[1] + blow[2] * blow[2]);
    if (!(l > 1e-3f) || !std::isfinite(l) || !std::isfinite(at[0] + at[1] + at[2])) { *why = "no direction"; return false; }
    const MakeFn make = Make();
    if (!make) { *why = "not in this build of the game"; return false; }
    int elem = -1;
    float boneD = 0.0f;
    char bone[48] = "?";
    if (!BodyGrabIsAi(ai) || BodyGrabStabPick(ai, at, &elem, &boneD, nullptr, bone, sizeof(bone)) != 1 || elem < 0) { *why = "no bone there"; return false; }
    if (boneD > 0.6f) { *why = "the place is not on this enemy"; return false; }
    const xray::Out d = xray::Decide(s_state, by, mps, GetTickCount64(), FistXray, Roll());
    if (!d.show) { *why = d.why; return false; }
    const float out[3] = { -blow[0] / l, -blow[1] / l, -blow[2] / l };
    const bool ok = CallMake(make, ai, elem, at, out, player);
    if (!ok) { ++s_faults; }
    const int slow = ok && d.slow ? SlowDown(reinterpret_cast<uintptr_t>(player)) : 0;
    static unsigned s_lines = 0;
    if (s_lines++ < 200 || !ok) {
        LOG("[XRAY] %s at %.1f m/s -> enemy %p, %s (%.2f m from the bone)%s%s", kBy[by], mps, ai, bone, boneD, ok ? "" : " *** the game's call FAULTED ***",
            slow == 1 ? " | slow motion" : slow < 0 ? " | *** slow motion not readable ***" : "");
    }
    *why = ok ? "shown" : "the call faulted";
    return ok;
}

}  // namespace dlvr
