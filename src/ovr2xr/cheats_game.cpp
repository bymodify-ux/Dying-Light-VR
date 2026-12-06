// CHEATS - the shared game accessors (plan docs/superpowers/plans/2026-12-04-cheats-tab.md Task B0; trace
// docs/traces/20261205_1145_cheats_rows.md). Sources: corpus_ours/gamedll 00443530 (the local player chain), 00C58E40 :20 (the var
// table), climbing.cpp MpVar (the owner rule); ENGINE_ARCHITECTURE "### CHEATS" rounds 1-3 (the controller slots).
#include "cheats_game.h"

#include <windows.h>

#include "../common/buildrva.h"

namespace dlvr {
namespace cheatgame {

namespace {

constexpr uintptr_t kGameDiRva = 0x1C16348;     // qword GameDI (buildrva_table.h row exists)
constexpr uintptr_t kVarAltRva = 0x1C122C8;     // the alternative variable owner (looting kVarAltRva2; row exists)
constexpr size_t kVarOwnerOff = 3672;           // player + 3672 = the variable owner (8 * 459, climbing.cpp MpVar)
constexpr size_t kVarTableOff = 208;            // owner + 208 = the table
constexpr size_t kVarValueOff = 8;              // var + 8 = the value float
constexpr size_t kIsLocalOff = 80;              // byte player + 80 (MpVar: the vt[+2504] test applies only when set)
constexpr size_t kOwnerVfunc = 2504;            // player vt[+2504]: 0 = use the alternative owner

using BoolFn = bool(__fastcall*)(void*);

}  // namespace

uintptr_t GameBase()
{
    return reinterpret_cast<uintptr_t>(GetModuleHandleA("gamedll_x64_rwdi.dll"));
}

bool ReadPtr(uintptr_t addr, uintptr_t& out)
{
    if (!addr) { return false; }
    __try { out = *reinterpret_cast<const volatile uintptr_t*>(addr); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool ReadU8(uintptr_t addr, unsigned char& out)
{
    if (!addr) { return false; }
    __try { out = *reinterpret_cast<const volatile unsigned char*>(addr); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool ReadF32(uintptr_t addr, float& out)
{
    if (!addr) { return false; }
    __try { out = *reinterpret_cast<const volatile float*>(addr); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool WriteU8(uintptr_t addr, unsigned char v)
{
    if (!addr) { return false; }
    __try { *reinterpret_cast<volatile unsigned char*>(addr) = v; return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool WriteF32(uintptr_t addr, float v)
{
    if (!addr) { return false; }
    __try { *reinterpret_cast<volatile float*>(addr) = v; return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// COST: four guarded loads.
uintptr_t LocalPlayer()
{
    const uintptr_t base = GameBase();
    if (!base) { return 0; }
    uintptr_t g = 0, a = 0, lc = 0, live = 0, pl = 0;
    if (!ReadPtr(base + ::dlvr::buildrva::Gd(kGameDiRva), g) || !g) { return 0; }
    if (!ReadPtr(g + 1344, a) || !a) { return 0; }
    if (!ReadPtr(a + 184, lc) || !lc) { return 0; }
    if (!ReadPtr(lc + 80, live) || !live) { return 0; }
    if (!ReadPtr(lc + 88, pl)) { return 0; }
    return pl;
}

// COST: up to six guarded loads + one virtual call (the owner test).
float* VarSlot(uintptr_t player, int idx)
{
    const uintptr_t base = GameBase();
    if (!base || !player || idx < 0) { return nullptr; }
    unsigned char local = 0;
    uintptr_t owner = 0, alt = 0, table = 0, vars = 0, var = 0;
    ReadU8(player + kIsLocalOff, local);
    ReadPtr(player + kVarOwnerOff, owner);
    if (local) {
        int answer = -1;
        __try {
            const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(player);
            answer = reinterpret_cast<BoolFn>(*reinterpret_cast<const uintptr_t*>(vt + kOwnerVfunc))(reinterpret_cast<void*>(player)) ? 1 : 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) { answer = -1; }
        if (answer == 0 && ReadPtr(base + ::dlvr::buildrva::Gd(kVarAltRva), alt) && alt) { owner = alt; }
    }
    if (!owner || !ReadPtr(owner + kVarTableOff, table) || !table) { return nullptr; }
    if (!ReadPtr(table, vars) || !vars) { return nullptr; }
    if (!ReadPtr(vars + static_cast<uintptr_t>(idx) * 8, var) || !var) { return nullptr; }
    return reinterpret_cast<float*>(var + kVarValueOff);
}

uintptr_t DefensiveController(uintptr_t player)
{
    uintptr_t p = 0;
    return player && ReadPtr(player + 3160, p) ? p : 0;
}

uintptr_t RopeController(uintptr_t player)
{
    uintptr_t p = 0;
    return player && ReadPtr(player + 3200, p) ? p : 0;
}

uintptr_t LockpickController(uintptr_t player)
{
    uintptr_t p = 0;
    return player && ReadPtr(player + 3192, p) ? p : 0;
}

}  // namespace cheatgame
}  // namespace dlvr
