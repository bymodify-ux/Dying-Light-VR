// physspike.cpp - S4 groundwork (physspike.h): the [SPIKES] probe. READ ONLY - nothing is ever written to a spike.
// gamedll of 2026-11-29 (31,792,192 bytes). Test 38 crashed because the first version took the registration table's offsets (+B09C10:
// m_DamageType 0xF8 .. m_WeaponName 0x118) as offsets from the object - they are from obj+0x28 (the script base, Spikes' vtable at
// offset 40). Re-derived 2026-12-15 from the code that WRITES and READS them, not the table:
//   - the constructor +B09EF0 (vtable off 0 at obj+0): obj+0xB0 / +0xB8 = 1 (m_LEnableState / m_QEnableState = 0x88 / 0x90 + 0x28),
//     obj+0x120 = 1 (m_DamageType), +0x124 = 0 (m_PhxDamageMul), +0x128 = 99999.0 (m_DamageVal), +0x12C = 50.0 (m_VehicleDamageVal),
//     +0x130 = 1 (m_AttachAi - ON by default), +0x134 = 180.0 / +0x138 = 10.0 (m_DamageDirDev horz / vert), +0x140 / +0x148 =
//     "Spikes_Pikes" and its length (m_WeaponName) - every default sits at table offset + 0x28.
//   - the contact code +B0A360 (rsi = obj+0x18): `cmp byte [rsi+0x118]` (+B0A79A) = obj+0x130 m_AttachAi decides the attach branch;
//     `movss [rsi+0x114]` (+B0ADDA) = obj+0x12C m_VehicleDamageVal in the vehicle branch. obj+0x100/+0x108/+0x110 (where the first
//     version wrote) are its contact list's head / tail / count, and obj+0xE0/+0xE8/+0xF0 a second list.
// The layout is CONFIRMED per object before any value is logged: m_WeaponName's pointer + length must read as a printable string of that
// length. Every read is SEH-guarded, the object is class "Spikes" first (physbody's guarded RTTI).
#include "physspike.h"

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bodygrab.h"   // BodyGrabObjectsNear / AisNear / AiDead / ObjectId / ObjectAlive
#include "lidhand.h"    // LidObjWorld - the spike's position
#include "physbody.h"   // BodyClassName
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {

constexpr size_t kScriptBase = 0x28;   // the registration table's offsets are from here
constexpr size_t kDamageTypeOff = kScriptBase + 0xF8, kPhxMulOff = kScriptBase + 0xFC, kDamageValOff = kScriptBase + 0x100,
                 kVehicleValOff = kScriptBase + 0x104, kAttachAiOff = kScriptBase + 0x108, kDirHorzOff = kScriptBase + 0x10C,
                 kDirVertOff = kScriptBase + 0x110, kWeaponNameOff = kScriptBase + 0x118, kWeaponLenOff = kWeaponNameOff + 8;

struct Fields { int type; float phxMul, val, vehVal, dirH, dirV; unsigned char attach; char weapon[48]; bool weaponOk; };
bool SafeFields(const char* o, Fields* f)
{
    __try {
        f->type = *reinterpret_cast<const int*>(o + kDamageTypeOff);
        f->phxMul = *reinterpret_cast<const float*>(o + kPhxMulOff);
        f->val = *reinterpret_cast<const float*>(o + kDamageValOff);
        f->vehVal = *reinterpret_cast<const float*>(o + kVehicleValOff);
        f->attach = *reinterpret_cast<const unsigned char*>(o + kAttachAiOff);
        f->dirH = *reinterpret_cast<const float*>(o + kDirHorzOff);
        f->dirV = *reinterpret_cast<const float*>(o + kDirVertOff);
        // the layout check: m_WeaponName = a char* + its length (ttl::string_base) - a printable string of exactly that length
        const char* w = *reinterpret_cast<const char* const*>(o + kWeaponNameOff);
        const unsigned len = *reinterpret_cast<const unsigned*>(o + kWeaponLenOff);
        f->weaponOk = false;
        f->weapon[0] = 0;
        if (w && len > 0 && len < sizeof(f->weapon) && (reinterpret_cast<uintptr_t>(w) >> 47) == 0) {
            unsigned i = 0;
            for (; i < len && w[i] >= 32 && w[i] < 127; ++i) { f->weapon[i] = w[i]; }
            f->weapon[i] = 0;
            f->weaponOk = i == len && w[len] == 0;
        }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Sane(const Fields& f)
{
    return f.weaponOk && f.type >= 0 && f.type <= 0x51 && std::isfinite(f.val) && std::isfinite(f.phxMul) && std::isfinite(f.vehVal) && f.attach <= 1 &&
           std::fabs(f.val) < 1.0e7f;
}

// the spikes met (the probe line once each)
constexpr int kSpikes = 32;
struct Spike { void* obj; int id; float pos[3]; bool attach; bool sane; };
Spike g_sp[kSpikes];
int g_nSp = 0;
// AIs near a spike, to see them die there
constexpr int kWatch = 24;
struct Watch { void* ai; int id; int spike; bool wasAlive; };
Watch g_w[kWatch];
int g_nW = 0;
ULONGLONG g_at = 0;
unsigned g_lines = 0, g_kills = 0;
constexpr unsigned kMaxLines = 200;

float Dist(const float a[3], const float b[3])
{
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

}  // namespace

void SpikeTick(uintptr_t player, const float centre[3])
{
    (void)player;
    if (SpikeAttachAi) {
        static bool s_said = false;
        if (!s_said) {
            s_said = true;
            LOG("[SPIKES] spike_attach_ai does nothing any more: the game's spikes ship with m_AttachAi ON (constructor default; the probe "
                "logs each spike's own value) - nothing is written to a spike");
        }
    }
    if (!PhysSpikeProbe || !centre) { return; }
    const ULONGLONG now = GetTickCount64();
    if (now - g_at < 1000) { return; }
    g_at = now;
    // forget spikes the level dropped
    for (int i = 0; i < g_nSp;) {
        if (!BodyGrabObjectAlive(g_sp[i].obj, g_sp[i].id)) { g_sp[i] = g_sp[--g_nSp]; continue; }
        ++i;
    }
    uintptr_t objs[64];
    const int n = PhysObjectsNear(centre, 15.0f, objs, 64);
    for (int i = 0; i < n; ++i) {
        void* o = reinterpret_cast<void*>(objs[i]);
        bool known = false;
        for (int k = 0; k < g_nSp && !known; ++k) { known = g_sp[k].obj == o; }
        if (known || g_nSp >= kSpikes) { continue; }
        char cls[64];
        if (!BodyClassName(o, cls, sizeof(cls)) || std::strcmp(cls, "Spikes") != 0) { continue; }
        int id = -1;
        float W[12];
        if (!BodyGrabObjectId(o, &id) || !LidObjWorld(o, W)) { continue; }
        Fields f{};
        const bool read = SafeFields(static_cast<const char*>(o), &f);
        Spike& s = g_sp[g_nSp++];
        s = Spike{ o, id, { W[3], W[7], W[11] }, f.attach != 0, read && Sane(f) };
        if (g_lines < kMaxLines) {
            ++g_lines;
            if (s.sane) {
                LOG("[SPIKES] Spikes %p at (%.1f %.1f %.1f), %.1f m away: damage type %d, damage %.1f (vehicle %.1f), physics damage x%.2f, "
                    "attach AI on contact %s, direction spread %.1f / %.1f deg, weapon '%s' (layout confirmed by it)", o, W[3], W[7], W[11],
                    Dist(centre, s.pos), f.type, f.val, f.vehVal, f.phxMul, f.attach ? "ON" : "off", f.dirH, f.dirV, f.weapon);
            } else {
                LOG("[SPIKES] Spikes %p at (%.1f %.1f %.1f): its fields %s - not this build's layout; left alone", o, W[3], W[7], W[11],
                    read ? (f.weaponOk ? "do not read sane" : "fail the layout check (m_WeaponName is not a string there)") : "are unreadable");
            }
        }
    }
    // the reference: AIs near a spike, alive -> dead
    for (int i = 0; i < g_nSp; ++i) {
        void* ais[8];
        const int na = BodyGrabAisNear(g_sp[i].pos, 1.5f, ais, 8);
        for (int k = 0; k < na; ++k) {
            int id = -1;
            if (!ais[k] || !BodyGrabObjectId(ais[k], &id)) { continue; }
            const bool alive = BodyGrabAiDead(ais[k]) == 0;
            int w = -1;
            for (int j = 0; j < g_nW; ++j) { if (g_w[j].ai == ais[k] && g_w[j].id == id) { w = j; break; } }
            if (w < 0) {
                if (!alive) { continue; }   // already dead when first seen: not a kill we watched
                if (g_nW >= kWatch) { continue; }
                g_w[g_nW++] = Watch{ ais[k], id, i, true };
                continue;
            }
            if (g_w[w].wasAlive && !alive) {
                ++g_kills;
                float W[12];
                const bool p = LidObjWorld(ais[k], W);
                if (g_lines < kMaxLines) {
                    ++g_lines;
                    LOG("[SPIKES] AI %p DIED within 1.5 m of Spikes %p (%s) - spike kill #%u%s", ais[k], g_sp[i].obj,
                        !g_sp[i].sane ? "its fields unread" : g_sp[i].attach ? "attach AI ON" : "attach AI off", g_kills, p ? "" : " (position unreadable)");
                }
            }
            g_w[w].wasAlive = alive;
        }
    }
    // forget watched AIs that are gone
    for (int j = 0; j < g_nW;) {
        if (!BodyGrabObjectAlive(g_w[j].ai, g_w[j].id)) { g_w[j] = g_w[--g_nW]; continue; }
        ++j;
    }
}

}  // namespace dlvr
