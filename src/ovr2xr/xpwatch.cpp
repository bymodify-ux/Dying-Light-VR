// XP WATCH (item XP1, 2026-12-19) - the log, and since XP2 (2026-12-20) one award.
//
// The user's ask: a chair thrown off a roof killed a volatile; do kills by props that left our hands pay XP, in every tree?
// Read from the game's code (gamedll, Steam rvas):
//   +BB0BE0 (player, dead enemy, flag)  the kill payout, run for a player when an enemy dies. The killer is the enemy's LAST
//       ATTACKER ([enemy+998] set -> c = [enemy+9A0]; [c+5B8] set -> attacker = [c+5C0]), turned into a player by +BC0580.
//       The killer is us -> XP types 1 / 4 / 7 / 10 / 13; a co-op partner -> one higher; anybody else or nobody -> two higher
//       ("nearby"), and ONLY within 10 m: farther away nothing is paid at all (+BB0DEE, comiss 10.0).
//   +BB6B90 (player, type, amount or -1, show, object) -> XP paid: every award. +A4200 maps the type to a tree: 1 Agility,
//       2 Power, 3 Survivor, 6 Driver. Trees 1 and 2 also pay Legend (tree 7) when +45DC10 says so.
// So a kill pays Power (and Legend), except types 13-15 (one enemy kind, 15) which pay Agility; Agility also gets type 62, the environment kill. Kills pay no Survivor in the game itself.
//
// XP2, Jay's rule: a prop dropped from high up, a heavy one from a one-storey roof and a concrete block from anywhere count as an environment
// kill; an ordinary throw does not (impact_logic.h EnvKill). The award is the game's own call with its own number, exactly as +BB106F makes it:
// +BB6B90(player, 62, var 0x18D, 1, 0), from inside the game's kill payout, only when the game did not pay it itself, kills pay XP
// (var 0x387, the payout's own gate) and the session is single player.
#include "xpwatch.h"

#include <windows.h>

#include <cstdint>

#include "boneblend.h"      // InstallSingleGameDetour
#include "cheats_game.h"
#include "pushgrab.h"       // PushGrabSessionSolo
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {
namespace {

namespace cg = ::dlvr::cheatgame;

constexpr uintptr_t kAwardRva = 0xBB6B90;
constexpr uintptr_t kKillRva  = 0xBB0BE0;
const unsigned char kAwardBytes[15] = { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x44, 0x88, 0x4C, 0x24, 0x20, 0x55, 0x56, 0x57, 0x41, 0x54 };
const unsigned char kKillBytes[16]  = { 0x44, 0x88, 0x44, 0x24, 0x18, 0x57, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x78, 0x80, 0x79, 0x50, 0x00 };

using AwardFn = int(__fastcall*)(void* player, int type, int amount, char show, void* object);
using KillFn  = __int64(__fastcall*)(void* player, void* enemy, char flag);
AwardFn g_awardTrue = nullptr;
KillFn  g_killTrue  = nullptr;
bool    g_tried = false;

struct OurHit { void* enemy; ULONGLONG ms; };
OurHit g_ours[16] = {};
int    g_oursNext = 0;

struct EnvHit { void* enemy; ULONGLONG ms; const char* how; };
EnvHit g_env[8] = {};
int    g_envNext = 0;
constexpr int kEnvType = 62, kVarEnvXp = 0x18D, kVarKillsPay = 0x387;
constexpr ULONGLONG kEnvMs = 1500;

bool g_inKill = false;      // awards inside the kill payout belong to that kill
bool g_gameEnv = false;     // the game paid its environment kill itself
int  g_killPower = 0, g_killAgility = 0, g_killOther = 0, g_killType = 0, g_killAsked = -999;   // -999 = the game asked for nothing
long g_kills = 0;
unsigned char g_said[160] = {};

const char* TreeName(int type)
{
    switch (type) {   // the types this probe cares about (+A4200's table); the rest print as their number
    case 76: return "Power (damage)";
    case 62: return "Agility (environment kill)";
    default: return type >= 1 && type <= 12 ? "Power (kill)" : type >= 13 && type <= 15 ? "Agility (kill)" : "other";
    }
}

int __fastcall AwardHook(void* player, int type, int amount, char show, void* object)
{
    const int paid = g_awardTrue(player, type, amount, show, object);
    if (g_inKill) {
        // test 13: four of nine kills paid 0 with the player as the last attacker - what did the game ask for?
        if (type >= 1 && type <= 15) { g_killAsked = amount; }
        if (type >= 1 && type <= 15) { g_killType = type; (type <= 12 ? g_killPower : g_killAgility) += paid; }
        else if (type == kEnvType) { g_gameEnv = true; g_killAgility += paid; }
        else { g_killOther += paid; }
    } else if (type >= 0 && type < 160 && g_said[type] < 4) {
        ++g_said[type];
        // [PROBE: XPWATCH] gate=none (4 lines per XP type)  site=HEADSET  log-only=yes
        LOG("xpwatch: [XP] award type %d, %s: asked %d, paid %d (4 lines per type)", type, TreeName(type), amount, paid);
    }
    return paid;
}

// The enemy's last attacker as the payout reads it; false = unreadable.
bool LastAttacker(void* enemy, uintptr_t* out)
{
    *out = 0;
    const uintptr_t e = reinterpret_cast<uintptr_t>(enemy);
    uintptr_t set = 0, c = 0;
    if (!e || !cg::ReadPtr(e + 0x998, set)) { return false; }
    if (!set) { return true; }
    if (!cg::ReadPtr(e + 0x9A0, c)) { return false; }
    if (!c) { return true; }
    if (!cg::ReadPtr(c + 0x5B8, set)) { return false; }
    return !set || cg::ReadPtr(c + 0x5C0, *out);
}

// XP2. Returns what was paid; -1 = this death is no environment kill of ours; -2 = it is, but the game's own gates say no.
int PayEnv(void* player, void* enemy, ULONGLONG now, const char** how)
{
    bool ours = false;
    for (EnvHit& h : g_env) {
        if (h.enemy && h.enemy == enemy) { if (now - h.ms <= kEnvMs) { ours = true; *how = h.how; } h.enemy = nullptr; }
    }
    if (!ours || g_gameEnv) { return -1; }
    const uintptr_t p = reinterpret_cast<uintptr_t>(player);
    unsigned char pays = 0;
    float xp = 0.0f;
    float* const gate = cg::VarSlot(p, kVarKillsPay);
    float* const amount = cg::VarSlot(p, kVarEnvXp);
    if (p != cg::LocalPlayer() || PushGrabSessionSolo() != 1 || !gate || !amount || !cg::ReadU8(reinterpret_cast<uintptr_t>(gate), pays) || !(pays & 1) ||
        !cg::ReadF32(reinterpret_cast<uintptr_t>(amount), xp) || !(xp >= 1.0f && xp <= 1000.0f)) { return -2; }
    return g_awardTrue(player, kEnvType, static_cast<int>(xp), 1, nullptr);
}

__int64 __fastcall KillHook(void* player, void* enemy, char flag)
{
    uintptr_t attacker = 0;
    const bool read = LastAttacker(enemy, &attacker);
    const ULONGLONG now = GetTickCount64();
    ULONGLONG best = ~0ull;
    for (const OurHit& h : g_ours) { if (h.enemy && h.enemy == enemy && now - h.ms < best) { best = now - h.ms; } }
    g_killPower = g_killAgility = g_killOther = g_killType = 0;
    g_killAsked = -999;
    g_gameEnv = false;
    g_inKill = true;
    const __int64 r = g_killTrue(player, enemy, flag);
    g_inKill = false;
    const char* how = "";
    const int env = PayEnv(player, enemy, now, &how);
    if (env > 0) { g_killAgility += env; }
    if (++g_kills <= 300) {
        const bool us = attacker && attacker == reinterpret_cast<uintptr_t>(player);
        char ours[64] = "no prop / body hit of ours on it";
        if (best != ~0ull) { _snprintf_s(ours, sizeof(ours), _TRUNCATE, "our prop / body hit %.2f s before", static_cast<double>(best) / 1000.0); }
        // [PROBE: XPWATCH] gate=none (one line per kill, at most 300)  site=HEADSET  log-only=yes
        LOG("xpwatch: [XP] KILL #%ld enemy %p | last attacker %s (%p) | %s | type %d asked %d -> Power %d, Agility %d, other %d | %s", g_kills, enemy,
            !read ? "UNREADABLE" : us ? "THE PLAYER" : attacker ? "something else" : "nobody", reinterpret_cast<void*>(attacker), ours,
            g_killType, g_killAsked, g_killPower, g_killAgility, g_killOther,
            g_killPower + g_killAgility + g_killOther > 0 ? "PAID" : "NOTHING PAID");
        // [PROBE: XPWATCH] gate=none (with the kill line)  site=HEADSET  log-only=no
        if (env != -1) { LOG("xpwatch: [XP] ENVIRONMENT KILL by %s -> %s %d", how, env > 0 ? "paid Agility" : "NOT paid", env); }
    }
    return r;
}

}  // namespace

void XpWatchNoteOurHit(void* enemy)
{
    g_ours[g_oursNext] = { enemy, GetTickCount64() };
    g_oursNext = (g_oursNext + 1) % 16;
}

void XpNoteEnvHit(void* enemy, const char* how)
{
    g_env[g_envNext] = { enemy, GetTickCount64(), how };
    g_envNext = (g_envNext + 1) % 8;
}

void XpWatchTick()
{
    if (g_tried || !cg::LocalPlayer()) { return; }
    g_tried = true;
    const uintptr_t gb = cg::GameBase();
    int a1 = 0, a2 = 0;
    const bool award = gb && InstallSingleGameDetour(gb + kAwardRva, kAwardBytes, sizeof(kAwardBytes), reinterpret_cast<void*>(&AwardHook),
                                                     reinterpret_cast<void**>(&g_awardTrue), "XP award (watch)", &a1);
    const bool kill = award && InstallSingleGameDetour(gb + kKillRva, kKillBytes, sizeof(kKillBytes), reinterpret_cast<void*>(&KillHook),
                                                       reinterpret_cast<void**>(&g_killTrue), "kill payout (watch)", &a2);
    // [PROBE: XPWATCH] gate=none (once)  site=HEADSET  log-only=yes
    LOG("xpwatch: [XP] watch %s (award +BB6B90 %s, kill +BB0BE0 %s)",
        award && kill ? "LIVE" : "OFF", award ? "ok" : "refused", kill ? "ok" : "refused");
}

}  // namespace dlvr
