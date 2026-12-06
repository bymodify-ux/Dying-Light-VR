// spawnprobe.cpp - BETA PROBE VARIANT ONLY (-DDLVR_SPAWN_PROBE=ON, configured only in src_beta/build_probe, installed with
// tools/deploy_variant.py probe). Trace docs/traces/20261205_2115_spawn_probe.md. Never shipped; the shipping build compiles none of it.
// Jay 2026-12-05: spawn at the last safe-zone bed slept in, for the game's DEFAULT spawn only. This file is READ-ONLY: it logs what the game
// writes into each save's player record, what each load reads back and where the player then stands, and which RestingPlace a sleep ends at.
// Static basis: ghidra-project/ENGINE_ARCHITECTURE.md "Subsystem: Player spawn on save load" (OUR gamedll 97046bba):
//   SessionCooperativeDI vtable (RTTI locator 0) slot 354 (0xB10) = +4A97F0 PrepareSavegameState(session, state, type, a4, a5) -> __int64
//   SessionCooperativeDI vtable slot 357 (0xB28) = +4ACBC0 SessionDI::ApplyLoadedPlayerPos(session, state, a3, a4, a5, int a6, a7)
//   RestingPlace vtable (RTTI locator 0) slot 197 (0x628) = +AF2E10, the end-of-rest message (&Hud_RestingFinished&)
//   state +24 / +32 = the 384-byte player records / count; record +8 key (session +4692, or state +48 when that is 4), +16 map string,
//   +48 spawn NAME string, +312 chapter (-1 = none), +356 position, +368 forward; state +4752 / +4760 = the 72-byte per-player list the
//   load reads FIRST (+0 id, +4 mode, +8 name, +24 position, +36 forward). Strings are ttl::string_base<char> {char* p; u32 size; u32 cap}.
// HOW: the decalpls.cpp precedent - RttiFindVtable, the slot's code head checked against the bytes read on gamedll 97046bba, then the slot
// pointer swapped (VirtualProtect + InterlockedExchangePointer, read back). Every hook calls the game's own function FIRST with the same
// arguments and returns its result; then it logs. No game memory is written except the three slot pointers.
// COST: per save / load / rest: one pass-through, one LOG line, a few SEH-guarded reads. Per scePad poll (SpawnProbePoll): one
// InterlockedCompareExchange, one GetTickCount64, and every 2 s three guarded loads (the live session's vtable). The worker thread:
// two RttiFindVtable walks once at start, then it ends.
#if defined(DLVR_SPAWN_PROBE)

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include <intrin.h>        // _ReturnAddress - which caller reached the end-of-rest function (v2)

#include "boneblend.h"     // InstallSingleGameDetour - v2's code detour on +AF2E10 (the byte-verified, threads-suspended path)
#include "cheats_game.h"   // cheatgame::LocalPlayer / GameBase (SEH-guarded player chain)
#include "rtti_vtable.h"   // RttiFindVtable
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {
namespace spawnprobe {
namespace {

constexpr char kSessionClass[] = ".?AVSessionCooperativeDI@@";
constexpr char kRestClass[] = ".?AVRestingPlace@@";
constexpr int kSaveSlot = 354;   // 0xB10 / 8
constexpr int kLoadSlot = 357;   // 0xB28 / 8
constexpr int kRestSlot = 197;   // 0x628 / 8 - v1's swap; RUN SPW1 showed a real sleep does not come through it (0 REST lines)
constexpr uintptr_t kRestRva = 0xAF2E10;     // v2: a code detour on the function itself catches every caller
constexpr uintptr_t kRestVtRva = 0x16BF1C0;  // RestingPlace primary vtable (the object check in the REST line)
// The code heads read on the set-aside gamedll 97046bba (scratchpad colcheck.py; ida/spw3_out.txt). No relative operands in any.
const unsigned char kSaveHead[20] = {0x48, 0x89, 0x5C, 0x24, 0x20, 0x44, 0x89, 0x44, 0x24, 0x18,
                                     0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08};
const unsigned char kLoadHead[18] = {0x48, 0x8B, 0xC4, 0x44, 0x88, 0x48, 0x20, 0x44, 0x88,
                                     0x40, 0x18, 0x48, 0x89, 0x50, 0x10, 0x55, 0x41, 0x55};
const unsigned char kRestHead[16] = {0x40, 0x55, 0x41, 0x54, 0x41, 0x57, 0x48, 0x8B,
                                     0xEC, 0x48, 0x81, 0xEC, 0x80, 0x00, 0x00, 0x00};
// The three session classes cheats.cpp / pushgrab.cpp name (OURS rvas): which one is live decides whether the session hooks can fire.
constexpr uintptr_t kVtSessionDI = 0x14B8BA0, kVtSessionCoopDI = 0x14B5980, kVtSessionCoop = 0x14B4AA8;
constexpr uintptr_t kGameDiRva = 0x1C16348;   // GameDI; +1344 = the session (pushgrab.cpp kSessionOff)

constexpr size_t kSessMode = 4692, kSessPlayer = 4688, kSessLoadMode = 21664, kSessLevel = 224;
constexpr size_t kStRecs = 24, kStRecN = 32, kStKey4 = 48, kStList = 4752, kStListN = 4760;
constexpr size_t kRecStride = 384, kRecKey = 8, kRecMap = 16, kRecName = 48, kRecChapter = 312, kRecPos = 356, kRecFwd = 368;
constexpr size_t kListStride = 72, kListName = 8, kListPos = 24, kListFwd = 36;
constexpr size_t kGsView = 40;          // RestingPlace's IGSObject view (RTTI locator 40; +AF2660's `a1 - 400` from its +440 view)
constexpr size_t kRestStartTod = 832;   // +AF2E10 reads the rest's start time of day here

typedef __int64(__fastcall* SaveFn)(void* s, void* st, unsigned type, void* a4, void* a5);
typedef void(__fastcall* LoadFn)(void* s, void* st, char a3, char a4, char a5, int a6, char a7);
typedef void(__fastcall* RestFn)(void* rp, void* a2, void* a3, void* a4);
struct StrBase { char* p; unsigned size; unsigned cap; };
typedef StrBase*(__fastcall* GetNameFn)(const void* gs, StrBase* out);
typedef void*(__fastcall* GetLevelFn)(const void* gs);
typedef const char*(__fastcall* LevelNameFn)(void* level);
typedef float*(__fastcall* WorldPosFn)(const void* control, float* out);

SaveFn g_trueSave = nullptr;
LoadFn g_trueLoad = nullptr;
RestFn g_trueRest = nullptr;
GetNameFn g_getName = nullptr;
GetLevelFn g_getLevel = nullptr;
LevelNameFn g_levelName = nullptr;
WorldPosFn g_worldPos = nullptr;
uintptr_t g_gd = 0;
volatile LONG g_started = 0;
volatile LONG g_saves = 0, g_loads = 0, g_rests = 0;
volatile LONG g_pendingLoad = 0;   // the load # whose +3 s position line is owed (0 = none)
ULONGLONG g_loadAt = 0;
ULONGLONG g_sessCheckAt = 0;
uintptr_t g_sessVtSeen = 1;        // 1 = not read yet (never a vtable)

// ---- SEH-guarded reads (no C++ objects in these frames) ----
bool RdI32(uintptr_t a, int& v) { __try { v = *reinterpret_cast<const int*>(a); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool RdU32(uintptr_t a, unsigned& v) { __try { v = *reinterpret_cast<const unsigned*>(a); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool RdPtr(uintptr_t a, uintptr_t& v) { __try { v = *reinterpret_cast<const uintptr_t*>(a); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool RdF3(uintptr_t a, float v[3])
{
    __try { v[0] = reinterpret_cast<const float*>(a)[0]; v[1] = reinterpret_cast<const float*>(a)[1]; v[2] = reinterpret_cast<const float*>(a)[2]; return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// A game string at `a` into out (printable ASCII; '?' for anything else). "<unreadable>" on a fault, "" for an empty string.
void RdStr(uintptr_t a, char* out, size_t n)
{
    out[0] = 0;
    __try {
        const char* p = *reinterpret_cast<char* const*>(a);
        const unsigned len = *reinterpret_cast<const unsigned*>(a + 8);
        if (!p) { return; }
        size_t k = 0;
        for (; k < len && k + 1 < n; ++k) {
            const char c = p[k];
            out[k] = (c >= 32 && c < 127) ? c : '?';
        }
        out[k] = 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        strcpy_s(out, n, "<unreadable>");
    }
}
bool SafeName(const void* gs, char* out, size_t n)
{
    out[0] = 0;
    if (!g_getName) { strcpy_s(out, n, "<no GetName export>"); return false; }
    __try {
        StrBase s{};
        g_getName(gs, &s);   // the engine's heap: not freed (lidhand.cpp SafeMeshName's rule)
        if (s.p) { strncpy_s(out, n, s.p, _TRUNCATE); }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { strcpy_s(out, n, "<GetName faulted>"); return false; }
}
bool SafeLevelName(const void* gs, char* out, size_t n)
{
    out[0] = 0;
    if (!g_getLevel || !g_levelName) { strcpy_s(out, n, "<no level exports>"); return false; }
    __try {
        void* lv = g_getLevel(gs);
        const char* nm = lv ? g_levelName(lv) : nullptr;
        strncpy_s(out, n, nm ? nm : "<no level>", _TRUNCATE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { strcpy_s(out, n, "<level faulted>"); return false; }
}
// The local player's world position (cheats.cpp PlayerPos: GetWorldPosition on player + 0x18). false = no player / unreadable.
bool PlayerPos(float out[3])
{
    const uintptr_t pl = ::dlvr::cheatgame::LocalPlayer();
    if (!pl || !g_worldPos) { return false; }
    __try {
        alignas(16) float v[4] = {};
        g_worldPos(reinterpret_cast<void*>(pl + 0x18), v);
        out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// A Quest's name the way PrepareSavegameState's own "last checkpoint (%s) in quest (%s)" log reads it: vfunc 0 -> const char**.
void QuestName(uintptr_t q, char* out, size_t n)
{
    out[0] = 0;
    if (!q) { strcpy_s(out, n, "<none>"); return; }
    __try {
        typedef const char**(__fastcall* NameFn)(void*);
        const NameFn fn = **reinterpret_cast<NameFn* const*>(q);
        const char** p = fn(reinterpret_cast<void*>(q));
        strncpy_s(out, n, (p && *p) ? *p : "<null name>", _TRUNCATE);
    } __except (EXCEPTION_EXECUTE_HANDLER) { strcpy_s(out, n, "<name faulted>"); }
}
// The checkpoint +E0BA60 returns, by the same reads (no call): q = [[[GameDI+2272]+72]+16], tree = [q+8]; tree+224 != 0 -> [tree+152];
// else the map at tree+160 (Quest* -> CheckpointActionPhase*, nodes: key at -16, value at -8, left at +0, right at +16) looked up by q.
// Then the quest that OWNS that checkpoint ([cp+80], what the game's log names) and whether it is q.
void DescribeCheckpoint(char* out, size_t n)
{
    uintptr_t gdi = 0, a = 0, v0 = 0, q = 0, tree = 0, cp = 0, cpq = 0;
    int flag = -99;
    if (!RdPtr(g_gd + kGameDiRva, gdi) || !gdi || !RdPtr(gdi + 2272, a) || !a || !RdPtr(a + 72, v0) || !v0 || !RdPtr(v0 + 16, q) || !q
        || !RdPtr(q + 8, tree) || !tree || !RdI32(tree + 224, flag)) {
        snprintf(out, n, "checkpoint: chain unreadable (GameDI %p, +2272 %p, +72 %p, quest %p, tree %p)", reinterpret_cast<void*>(gdi),
                 reinterpret_cast<void*>(a), reinterpret_cast<void*>(v0), reinterpret_cast<void*>(q), reinterpret_cast<void*>(tree));
        return;
    }
    if (flag != 0) {
        RdPtr(tree + 152, cp);
    } else {
        uintptr_t node = 0, best = 0;
        RdPtr(tree + 160, node);
        for (int i = 0; node && i < 64; ++i) {
            uintptr_t key = 0;
            if (!RdPtr(node - 16, key)) { node = 0; break; }
            if (key >= q) { best = node; if (!RdPtr(node, node)) { node = 0; } }
            else if (!RdPtr(node + 16, node)) { node = 0; }
        }
        uintptr_t bkey = 0;
        if (best && RdPtr(best - 16, bkey) && q >= bkey) { RdPtr(best - 8, cp); }
    }
    char qn[96], cn[96];
    QuestName(q, qn, sizeof(qn));
    if (cp) { RdPtr(cp + 80, cpq); }
    QuestName(cpq, cn, sizeof(cn));
    snprintf(out, n, "checkpoint (as +E0BA60): %p via %s, owned by quest '%s' (%p) | the chain's quest '%s' (%p)%s",
             reinterpret_cast<void*>(cp), flag != 0 ? "tree+152 (flag +224 set)" : "the quest map (tree+160)", cn,
             reinterpret_cast<void*>(cpq), qn, reinterpret_cast<void*>(q), cpq == q ? " = the same quest" : " - a DIFFERENT quest");
}

// The record the game itself picks (PrepareSavegameState / ApplyLoadedPlayerPos: key = session +4692, or state +48 when that is 4).
uintptr_t FindRecord(uintptr_t sess, uintptr_t st, int* keyOut, unsigned* nOut)
{
    int mode = -99, key = -99;
    uintptr_t recs = 0;
    unsigned n = 0;
    RdI32(sess + kSessMode, mode);
    key = mode;
    if (mode == 4) { RdI32(st + kStKey4, key); }
    *keyOut = key;
    if (!RdPtr(st + kStRecs, recs) || !RdU32(st + kStRecN, n) || !recs) { *nOut = n; return 0; }
    *nOut = n;
    for (unsigned i = 0; i < n && i < 64; ++i) {
        int k = -99;
        if (RdI32(recs + kRecStride * i + kRecKey, k) && k == key) { return recs + kRecStride * i; }
    }
    return 0;
}
// "path" = which of the save writer's three paths the record's fields say it took (ENGINE_ARCHITECTURE: checkpoint / reset / chapter).
void DescribeRecord(uintptr_t sess, uintptr_t st, char* out, size_t n)
{
    int key = 0;
    unsigned nrec = 0;
    const uintptr_t r = FindRecord(sess, st, &key, &nrec);
    if (!r) {
        snprintf(out, n, "NO RECORD for key %d (%u records)", key, nrec);   // snprintf truncates; sprintf_s would abort on overflow
        return;
    }
    char map[96], name[128];
    RdStr(r + kRecMap, map, sizeof(map));
    RdStr(r + kRecName, name, sizeof(name));
    int chap = -99;
    RdI32(r + kRecChapter, chap);
    float p[3] = {NAN, NAN, NAN}, f[3] = {NAN, NAN, NAN};
    RdF3(r + kRecPos, p);
    RdF3(r + kRecFwd, f);
    const bool posSet = (p[0] != 0.0f || p[1] != 0.0f || p[2] != 0.0f) && (f[0] != 0.0f || f[1] != 0.0f || f[2] != 0.0f);
    const char* path = chap > -1 ? "CHAPTER (chapter >= 0: the load swaps in that chapter's checkpoint spawn)"
                     : posSet   ? "CHECKPOINT (name + position written)"
                     : name[0]  ? "NAME ONLY (no position)"
                                : "RESET (name empty -> MapStart at load)";
    snprintf(out, n, "key %d of %u | map '%s' spawn name '%s' chapter %d position (%.2f %.2f %.2f) forward (%.3f %.3f %.3f) | path %s",
             key, nrec, map, name, chap, p[0], p[1], p[2], f[0], f[1], f[2], path);
}
void DescribeList(uintptr_t st, char* out, size_t n)
{
    uintptr_t list = 0;
    unsigned cnt = 0;
    if (!RdPtr(st + kStList, list) || !RdU32(st + kStListN, cnt)) { snprintf(out, n, "<unreadable>"); return; }
    int w = snprintf(out, n, "%u entr%s", cnt, cnt == 1 ? "y" : "ies");
    for (unsigned i = 0; i < cnt && i < 6 && w > 0 && static_cast<size_t>(w) < n; ++i) {
        const uintptr_t e = list + kListStride * i;
        int id = -99, mode = -99;
        char name[96];
        float p[3] = {NAN, NAN, NAN};
        RdI32(e, id);
        RdI32(e + 4, mode);
        RdStr(e + kListName, name, sizeof(name));
        RdF3(e + kListPos, p);
        const int k = snprintf(out + w, n - w, " | [id %d mode %d '%s' (%.2f %.2f %.2f)]", id, mode, name, p[0], p[1], p[2]);
        if (k < 0 || static_cast<size_t>(w) + static_cast<size_t>(k) >= n) { break; }   // truncated: the line ends here
        w += k;
    }
}

// ---- the three hooks: the game's function FIRST, same arguments, its result returned ----
__int64 __fastcall SaveHook(void* s, void* st, unsigned type, void* a4, void* a5)
{
    const __int64 r = g_trueSave(s, st, type, a4, a5);
    const LONG k = InterlockedIncrement(&g_saves);
    const uintptr_t sess = reinterpret_cast<uintptr_t>(s), state = reinterpret_cast<uintptr_t>(st);
    char rec[512], lst[700];
    DescribeRecord(sess, state, rec, sizeof(rec));
    DescribeList(state, lst, sizeof(lst));
    int mode = -99, player = -99;
    RdI32(sess + kSessMode, mode);
    RdI32(sess + kSessPlayer, player);
    float pp[3] = {NAN, NAN, NAN};
    const bool havePos = PlayerPos(pp);
    char ckp[400];
    DescribeCheckpoint(ckp, sizeof(ckp));
    // [PROBE: SPAWNPROBE] gate=DLVR_SPAWN_PROBE (build_probe only; every save)  site=FLAT  log-only=yes
    LOG("[SPAWNPROBE] SAVE #%ld type %u -> returned %lld | session mode %d player %d | player at %s(%.2f %.2f %.2f) | RECORD: %s | LIST: %s | %s",
        k, type, static_cast<long long>(r), mode, player, havePos ? "" : "<unreadable> ", pp[0], pp[1], pp[2], rec, lst, ckp);
    return r;
}

void __fastcall LoadHook(void* s, void* st, char a3, char a4, char a5, int a6, char a7)
{
    const LONG k = InterlockedIncrement(&g_loads);
    const uintptr_t sess = reinterpret_cast<uintptr_t>(s), state = reinterpret_cast<uintptr_t>(st);
    char rec[512], lst[700], level[96];
    DescribeRecord(sess, state, rec, sizeof(rec));
    DescribeList(state, lst, sizeof(lst));
    RdStr(sess + kSessLevel, level, sizeof(level));
    int loadMode = -99;
    RdI32(sess + kSessLoadMode, loadMode);
    char ckp[400];
    DescribeCheckpoint(ckp, sizeof(ckp));
    // [PROBE: SPAWNPROBE] gate=DLVR_SPAWN_PROBE (build_probe only; every load, BEFORE the game applies it)  site=FLAT  log-only=yes
    LOG("[SPAWNPROBE] LOAD #%ld (before) args a3 %d a4 %d a5 %d a6 %d a7 %d | load mode %d (4 = RollbackFromMissionFailed; SPW1 read 7) | "
        "current level '%s' | RECORD: %s | LIST: %s | %s",
        k, a3, a4, a5, a6, a7, loadMode, level, rec, lst, ckp);
    g_trueLoad(s, st, a3, a4, a5, a6, a7);
    float pp[3] = {NAN, NAN, NAN};
    const bool havePos = PlayerPos(pp);
    // [PROBE: SPAWNPROBE] gate=DLVR_SPAWN_PROBE  site=FLAT  log-only=yes
    LOG("[SPAWNPROBE] LOAD #%ld (applied) player at %s(%.2f %.2f %.2f); the +3 s position follows", k, havePos ? "" : "<not readable yet> ",
        pp[0], pp[1], pp[2]);
    g_loadAt = GetTickCount64();
    InterlockedExchange(&g_pendingLoad, k);
}

void __fastcall RestHook(void* rp, void* a2, void* a3, void* a4)
{
    void* const caller = _ReturnAddress();   // read before the call: which route reached the end of rest
    g_trueRest(rp, a2, a3, a4);
    const LONG k = InterlockedIncrement(&g_rests);
    if (k > 40 && (k % 20) != 0) { return; }   // capped (expected: once per rest)
    const uintptr_t obj = reinterpret_cast<uintptr_t>(rp);
    uintptr_t vp = 0;
    RdPtr(obj, vp);
    const uintptr_t callerRva = reinterpret_cast<uintptr_t>(caller) - g_gd;
    char name[128], level[96];
    SafeName(reinterpret_cast<const void*>(obj + kGsView), name, sizeof(name));
    SafeLevelName(reinterpret_cast<const void*>(obj + kGsView), level, sizeof(level));
    float tod = NAN;
    __try { tod = *reinterpret_cast<const float*>(obj + kRestStartTod); } __except (EXCEPTION_EXECUTE_HANDLER) { tod = NAN; }
    float pp[3] = {NAN, NAN, NAN};
    const bool havePos = PlayerPos(pp);
    // [PROBE: SPAWNPROBE] gate=DLVR_SPAWN_PROBE (build_probe only; every end of rest, capped 40 then 1 in 20)  site=FLAT  log-only=yes
    LOG("[SPAWNPROBE] REST #%ld end-of-rest (+AF2E10, code detour) called from +%zX | object %p vtable +%zX (%s) name '%s' level '%s' | rest "
        "start time-of-day %.4f | player at %s(%.2f %.2f %.2f)",
        k, callerRva, rp, vp ? vp - g_gd : 0, vp == g_gd + kRestVtRva ? "RestingPlace" : "*** NOT RestingPlace's primary vtable ***", name,
        level, tod, havePos ? "" : "<unreadable> ", pp[0], pp[1], pp[2]);
}

// One slot: the code it holds must start with `head` and lie in the gamedll; then swapped and read back. Returns the old target or 0.
uintptr_t SwapSlot(uintptr_t vt, int slot, const unsigned char* head, size_t headLen, void* hook, const char* what)
{
    const uintptr_t at = vt + 8 * static_cast<uintptr_t>(slot);
    uintptr_t have = 0;
    if (!RdPtr(at, have)) {
        // [PROBE: SPAWNPROBE] gate=DLVR_SPAWN_PROBE  site=FLAT  log-only=yes
        LOG("[SPAWNPROBE] REFUSED %s - vtable +%zX slot %d unreadable", what, vt - g_gd, slot);
        return 0;
    }
    bool headOk = false;
    __try { headOk = have > g_gd && memcmp(reinterpret_cast<const void*>(have), head, headLen) == 0; } __except (EXCEPTION_EXECUTE_HANDLER) { headOk = false; }
    if (!headOk) {
        // [PROBE: SPAWNPROBE] gate=DLVR_SPAWN_PROBE  site=FLAT  log-only=yes
        LOG("[SPAWNPROBE] REFUSED %s - vtable +%zX slot %d holds +%zX, whose code is not the function read on gamedll 97046bba (another build, "
            "or already swapped?); not hooked", what, vt - g_gd, slot, have - g_gd);
        return 0;
    }
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(at), sizeof(void*), PAGE_READWRITE, &old)) {
        // [PROBE: SPAWNPROBE] gate=DLVR_SPAWN_PROBE  site=FLAT  log-only=yes
        LOG("[SPAWNPROBE] REFUSED %s - VirtualProtect on the slot failed (error %lu)", what, GetLastError());
        return 0;
    }
    InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(at), hook);
    DWORD unused = 0;
    VirtualProtect(reinterpret_cast<void*>(at), sizeof(void*), old, &unused);
    uintptr_t back = 0;
    RdPtr(at, back);
    const bool live = back == reinterpret_cast<uintptr_t>(hook);
    // [PROBE: SPAWNPROBE] gate=DLVR_SPAWN_PROBE  site=FLAT  log-only=yes
    LOG("[SPAWNPROBE] %s %s - vtable +%zX slot %d (was +%zX, read back %s)", what, live ? "LIVE" : "NOT INSTALLED", vt - g_gd, slot, have - g_gd,
        live ? "ours" : "NOT ours");
    return live ? have : 0;
}

DWORD WINAPI Thread(LPVOID)
{
    // [PROBE: SPAWNPROBE] gate=DLVR_SPAWN_PROBE (this line prints every launch of the probe build)  site=FLAT  log-only=yes
    LOG("[SPAWNPROBE] worker up (logged unconditionally) - the probe build: save / load / end-of-rest slots are swapped once the gamedll is mapped");
    HMODULE engine = nullptr, game = nullptr;
    for (int i = 0; i < 1200 && !((engine = GetModuleHandleA("engine_x64_rwdi.dll")) && (game = GetModuleHandleA("gamedll_x64_rwdi.dll"))); ++i) {
        Sleep(100);
    }
    if (!engine || !game) {
        // [PROBE: SPAWNPROBE] gate=DLVR_SPAWN_PROBE  site=FLAT  log-only=yes
        LOG("[SPAWNPROBE] REFUSED - %s not mapped after 120 s; nothing is hooked", !engine ? "engine_x64_rwdi.dll" : "gamedll_x64_rwdi.dll");
        return 0;
    }
    g_gd = reinterpret_cast<uintptr_t>(game);
    g_getName = reinterpret_cast<GetNameFn>(GetProcAddress(engine, "?GetName@IGSObject@@QEBA?AV?$string_base@D@ttl@@XZ"));
    g_getLevel = reinterpret_cast<GetLevelFn>(GetProcAddress(engine, "?GetLevel@IGSObject@@QEBAPEAVILevel@@XZ"));
    g_levelName = reinterpret_cast<LevelNameFn>(GetProcAddress(engine, "?GetLevelName@ILevel@@QEAAPEBDXZ"));
    g_worldPos = reinterpret_cast<WorldPosFn>(GetProcAddress(engine, "?GetWorldPosition@IControlObject@@QEBA?AVvec3@@XZ"));
    // [PROBE: SPAWNPROBE] gate=DLVR_SPAWN_PROBE  site=FLAT  log-only=yes
    LOG("[SPAWNPROBE] engine exports: GetName %s, GetLevel %s, GetLevelName %s, GetWorldPosition %s (a missing one blanks its column only)",
        g_getName ? "ok" : "*** MISSING ***", g_getLevel ? "ok" : "*** MISSING ***", g_levelName ? "ok" : "*** MISSING ***",
        g_worldPos ? "ok" : "*** MISSING ***");
    int st1 = 0, st2 = 0;
    const uintptr_t vtS = RttiFindVtable(g_gd, kSessionClass, 0, &st1);
    const uintptr_t vtR = RttiFindVtable(g_gd, kRestClass, 0, &st2);
    if (!vtS) {
        // [PROBE: SPAWNPROBE] gate=DLVR_SPAWN_PROBE  site=FLAT  log-only=yes
        LOG("[SPAWNPROBE] REFUSED save + load - SessionCooperativeDI vtable not found by name (stage %d: 0 no name, 1 no locator, 2 no vtable, -1 faulted)", st1);
    } else {
        // the true pointers are set before the swap publishes the hook (a call can arrive the instant the slot changes)
        g_trueSave = reinterpret_cast<SaveFn>(*reinterpret_cast<const uintptr_t*>(vtS + 8 * kSaveSlot));
        g_trueLoad = reinterpret_cast<LoadFn>(*reinterpret_cast<const uintptr_t*>(vtS + 8 * kLoadSlot));
        SwapSlot(vtS, kSaveSlot, kSaveHead, sizeof(kSaveHead), reinterpret_cast<void*>(&SaveHook), "SAVE (+4A97F0 PrepareSavegameState)");
        SwapSlot(vtS, kLoadSlot, kLoadHead, sizeof(kLoadHead), reinterpret_cast<void*>(&LoadHook), "LOAD (+4ACBC0 ApplyLoadedPlayerPos)");
    }
    // v2 (RUN SPW1: a real sleep never came through RestingPlace slot 197): a CODE detour on +AF2E10 itself - every caller (the vtable slot
    // and the three script-table entries, ida/spw4_out.txt) now passes through RestHook. The slot is no longer swapped (it would log twice).
    // InstallSingleGameDetour byte-checks the 16 stolen bytes (whole instructions, none relative, none a branch target: ida/spw3_out.txt).
    uintptr_t restSlotHolds = 0;
    if (vtR) { RdPtr(vtR + 8 * kRestSlot, restSlotHolds); }
    int attempts = 0;
    // g_trueRest is written by InstallDetour's PREPARE (the trampoline), before the commit makes RestHook reachable - never null in it.
    const bool restLive = InstallSingleGameDetour(g_gd + kRestRva, kRestHead, sizeof(kRestHead), reinterpret_cast<void*>(&RestHook),
                                                  reinterpret_cast<void**>(&g_trueRest), "spawnprobe REST +AF2E10", &attempts);
    // [PROBE: SPAWNPROBE] gate=DLVR_SPAWN_PROBE  site=FLAT  log-only=yes
    LOG("[SPAWNPROBE] REST (+AF2E10 end-of-rest message, code detour) %s - %d commit attempt(s) | RestingPlace vtable %s, its slot %d holds +%zX "
        "(%s)", restLive ? "LIVE" : "*** NOT INSTALLED *** (prologue mismatch or the threads would not clear - see the boneblend line above)",
        attempts, vtR ? "found" : "NOT found", kRestSlot, restSlotHolds ? restSlotHolds - g_gd : 0,
        restSlotHolds == g_gd + kRestRva ? "the function - untouched" : "not the function");
    return 0;
}

}  // namespace
}  // namespace spawnprobe

// Called from ovr2xr.cpp's scePad poll (a game thread, flat and VR alike - the decalpls / roaddrape start site). Starts the worker once;
// then owes two game-thread lines: the player's position 3 s after each load, and the LIVE session's class whenever it changes.
void SpawnProbePoll()
{
    using namespace spawnprobe;
    if (InterlockedCompareExchange(&g_started, 1, 0) == 0) {
        CreateThread(nullptr, 0, Thread, nullptr, 0, nullptr);
        return;
    }
    const ULONGLONG now = GetTickCount64();
    const LONG owed = g_pendingLoad;
    if (owed != 0 && now - g_loadAt >= 3000 && InterlockedCompareExchange(&g_pendingLoad, 0, owed) == owed) {
        float pp[3] = {NAN, NAN, NAN};
        const bool havePos = PlayerPos(pp);
        // [PROBE: SPAWNPROBE] gate=DLVR_SPAWN_PROBE  site=FLAT  log-only=yes
        LOG("[SPAWNPROBE] AFTER LOAD #%ld +3 s: player at %s(%.2f %.2f %.2f)", owed, havePos ? "" : "<unreadable> ", pp[0], pp[1], pp[2]);
    }
    if (now - g_sessCheckAt < 2000 || !g_gd) { return; }
    g_sessCheckAt = now;
    uintptr_t gdi = 0, sess = 0, vt = 0;
    if (!RdPtr(g_gd + kGameDiRva, gdi) || !gdi || !RdPtr(gdi + 1344, sess) || !sess || !RdPtr(sess, vt)) { vt = 0; }
    if (vt == g_sessVtSeen) { return; }
    g_sessVtSeen = vt;
    const uintptr_t r = vt ? vt - g_gd : 0;
    const char* cls = !vt ? "none (no session yet)"
                    : r == kVtSessionCoopDI ? "SessionCooperativeDI (the hooked class: saves / loads WILL be logged)"
                    : r == kVtSessionDI     ? "SessionDI (*** NOT the hooked class: saves / loads in this session are NOT logged ***)"
                    : r == kVtSessionCoop   ? "SessionCooperative (*** NOT the hooked class: saves / loads are NOT logged ***)"
                                            : "unknown (*** NOT the hooked class ***)";
    // [PROBE: SPAWNPROBE] gate=DLVR_SPAWN_PROBE (on every change of the live session object's vtable)  site=FLAT  log-only=yes
    LOG("[SPAWNPROBE] live session %p vtable +%zX = %s", reinterpret_cast<void*>(sess), r, cls);
}

}  // namespace dlvr

#endif  // DLVR_SPAWN_PROBE
