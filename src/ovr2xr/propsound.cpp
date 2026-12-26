// propsound.cpp - see propsound.h. Read from OUR engine e9fbfc2c and gamedll 97046bba (2026-12-25); by name, but for the mixer check:
//   IGSObject::PlaySound3D(name, const vec3& at, bool loop, float vol, float min, float pitch, unsigned bus) (+2543A0): [[this+32]+72] = the owner,
//     0 -> it returns 0; the mixer's NewSound, then start. The game's own callers give loop 0, vol 1, min -1 or 50, pitch 1, bus 0.
//   IControlObject::MakeNoise(float radius, int type, float strength, const vec3* at, IGSObject* by) (+13F930): asks every object in the box whether it
//     IsNoiseReceiver, and calls OnHearNoise on those within radius; then the level's. The game's own wrapper (+1182560) gives strength 0.
//   PlayerDI: +0x18 IControlObject, +0x28 IGSObject (its RTTI base list). It does NOT carry the wrapper's vtable slot, so the export is called.
// SAFETY (calibsound.cpp's rule): PlaySound3D holds the engine's sound lock inside, so it is NOT in __try; all it depends on is read before.
#include "propsound.h"
#include "propsound_logic.h"

#include <windows.h>
#include <cstdint>
#include <cstring>

#include "../common/buildrva.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

bool PropSounds = true;
bool PropNoise = true;

namespace {

constexpr size_t kCtlOff = 0x18, kGsoOff = 0x28;
constexpr uintptr_t kMixerRva = 0xA3EE58, kFmodVtRva = 0x82A6F0;   // as calibsound.cpp / gunsound.cpp

struct TtlString { const char* p; uint32_t size, cap; };
using FnPlay3D = int(__fastcall*)(void* gso, const TtlString* name, const float* at, bool loop, float vol, float minM, float pitch, unsigned bus);
using FnNoise = void(__fastcall*)(void* ctl, float radius, int type, float strength, const float* at, void* by);

propsound::Gate g_gate;
int g_faults = 0;
unsigned g_played = 0, g_dropped = 0, g_noises = 0, g_failed = 0;

struct Fns { uintptr_t eng = 0; FnPlay3D play = nullptr; FnNoise noise = nullptr; };
const Fns& Get()
{
    static Fns s;
    if (!s.eng) {
        if (HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll")) {
            s.eng = reinterpret_cast<uintptr_t>(en);
            s.play = reinterpret_cast<FnPlay3D>(GetProcAddress(en, "?PlaySound3D@IGSObject@@QEAAHAEBV?$string_base@D@ttl@@AEBVvec3@@_NMMMI@Z"));
            s.noise = reinterpret_cast<FnNoise>(GetProcAddress(en, "?MakeNoise@IControlObject@@QEAAXMHMPEBVvec3@@PEAVIGSObject@@@Z"));
            LOG("[PROPSOUND] the engine's PlaySound3D %s, MakeNoise %s", s.play ? "found" : "*** NOT found: props are silent ***",
                s.noise ? "found" : "*** NOT found: enemies do not hear props ***");
        }
    }
    return s;
}

// everything PlaySound3D reads of ours, before its lock
bool Ready(uintptr_t mixerAt, uintptr_t fmod, uintptr_t player)
{
    __try {
        const uintptr_t a = *reinterpret_cast<const uintptr_t*>(player + kGsoOff + 32);
        const uintptr_t b = a ? *reinterpret_cast<const uintptr_t*>(a + 72) : 0;
        const uintptr_t m = *reinterpret_cast<const uintptr_t*>(mixerAt);
        return b && m && *reinterpret_cast<const uintptr_t*>(m) == fmod;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool CallNoise(FnNoise fn, uintptr_t player, float r, int type, const float* at)
{
    __try {
        fn(reinterpret_cast<void*>(player + kCtlOff), r, type, 0.0f, at, reinterpret_cast<void*>(player + kGsoOff));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void Minute(uint64_t now)
{
    static uint64_t s_at = 0;
    if (!s_at) { s_at = now; return; }
    if (now - s_at < 60000) { return; }
    s_at = now;
    LOG("[PROPSOUND] 60 s: %u played, %u left out (too many at once), %u the game did not start, %u noises for the enemies", g_played, g_dropped, g_failed, g_noises);
    g_played = g_dropped = g_failed = g_noises = 0;
}

}  // namespace

bool PropSoundAt(void* player, const char* name, const float at[3], float vol, float pitch, float minM, const char** why)
{
    const char* dummy = nullptr;
    if (!why) { why = &dummy; }
    if (!PropSounds) { *why = "switched off"; return false; }
    if (!player || !name || !name[0] || !propsound::Finite3(at)) { *why = "no player / name / place"; return false; }
    const Fns& f = Get();
    if (!f.play) { *why = "not in this engine"; return false; }
    if (!Ready(f.eng + ::dlvr::buildrva::Eng(kMixerRva), f.eng + ::dlvr::buildrva::Eng(kFmodVtRva), reinterpret_cast<uintptr_t>(player))) {
        *why = "no sound system or no sound owner";
        return false;
    }
    const uint64_t now = GetTickCount64();
    Minute(now);
    if (!g_gate.Sound(now)) { ++g_dropped; *why = "too many at once"; return false; }
    const uint32_t len = static_cast<uint32_t>(std::strlen(name));
    const TtlString nm{ name, len, len };
    vol = propsound::Clamp(vol, 0.0f, 1.0f);
    pitch = propsound::Clamp(pitch, 0.5f, 2.0f);
    const int id = f.play(static_cast<char*>(player) + kGsoOff, &nm, at, false, vol, minM > 0.0f ? minM : -1.0f, pitch, 0u);
    if (id) { ++g_played; } else { ++g_failed; }
    static unsigned s_lines = 0, s_bad = 0;
    if (id ? s_lines++ < 80 : s_bad++ < 40) {
        LOG("[PROPSOUND] \"%s\" vol %.2f pitch %.2f at (%.1f %.1f %.1f) -> id %d%s", name, vol, pitch, at[0], at[1], at[2], id,
            id ? "" : " *** NOT created: the game's own limit for this sound, or not in the loaded banks ***");
    }
    *why = id ? "played" : "the game did not start it (its own limit, or not in the loaded banks)";
    return id != 0;
}

bool PropNoiseAt(void* player, const float at[3], float radiusM, int type, const char** why)
{
    const char* dummy = nullptr;
    if (!why) { why = &dummy; }
    if (!PropNoise) { *why = "switched off"; return false; }
    if (!player || !propsound::Finite3(at) || !(radiusM > 0.5f)) { *why = "no player / place / radius"; return false; }
    if (g_faults >= 3) { *why = "off after 3 faults"; return false; }
    const Fns& f = Get();
    if (!f.noise) { *why = "not in this engine"; return false; }
    const uint64_t now = GetTickCount64();
    Minute(now);
    if (!g_gate.Noise(now)) { *why = "too soon after the last"; return false; }
    radiusM = propsound::Clamp(radiusM, 0.5f, propsound::kMaxNoiseM);
    const bool ok = CallNoise(f.noise, reinterpret_cast<uintptr_t>(player), radiusM, type, at);
    if (ok) { ++g_noises; } else { ++g_faults; }
    static unsigned s_lines = 0;
    if (s_lines++ < 60 || !ok) {
        LOG("[PROPSOUND] NOISE type %d heard within %.0f m of (%.1f %.1f %.1f)%s", type, radiusM, at[0], at[1], at[2],
            ok ? "" : " *** the engine's call FAULTED ***");
    }
    *why = ok ? "made" : "the call faulted";
    return ok;
}

}  // namespace dlvr
