// bedspawn.cpp - BETA. Load at the last safe-zone bed slept in, when that sleep is newer than the tracked quest's checkpoint.
// Trace docs/traces/20261205_2215_bed_spawn.md; the rule is bedspawn_logic.h (tests/bedspawn_logic_test.cpp). No setting key (ships on).
// Jay 2026-12-05: "I'd like it to go off of 'last safezone rest at' instead" -> "Sleeping in the safe zone's bed" -> "Bed replaces QZ
// checkpoint ..." -> "A" (the newest wins) -> "yes".
// MEASURED basis (RUN SPW1 / SPW2, ENGINE_ARCHITECTURE "Player spawn on save load"): every save writes the TRACKED quest's last checkpoint
// (name + position + forward) into the local player's record and the +4752 list; every load puts the player exactly at that position.
// HOW: after the game's own save writer (SessionCooperativeDI slot 354), when the last sleep is newer than that checkpoint, the record's and
// the list's POSITION + FORWARD are set to where the player stood at the end of the sleep. The spawn NAME is left as the game wrote it.
// "Newer" is ordered by a counter: a sleep (ChangeDayPhase +AF2A40, code detour - v2) and each checkpoint the game ENTERS in play (+E92C60,
// CheckpointActionPhase OnEnter, code detour) take the next number; entries inside a load window (the load wrapper, slot 356, until 5 s after
// it returns) are the quest-state restore and are not counted. A save this mod wrote is recognised on the next load (slot 357) by its map +
// position against dlvr\bed_spawn.txt, so the bed survives quitting the game.
// FAILS CLOSED: unless all five hooks are live, no save is ever changed (the hooks stay pass-through).
// COST: per save / load / sleep / checkpoint entry: one pass-through, one lock, a few SEH-guarded reads (and on a BED verdict 12 floats and a
// small file write). Per scePad poll: one InterlockedCompareExchange. Nothing per frame.
// ALSO (trace 20261206_1457, the sleep weather draw): the sleep detour makes the clock's midnight weather draw when a sleep steps the day
// (SleepWeather) - independent of the bed spawn's g_armed; it needs only the sleep detour and +4DBCC0's head bytes. Per sleep: four reads, one call.
// AND (trace 20261206_1520, the wake snap): after that draw, WakeSnap applies the new day's task at once and sets the fade start to the target.
// Compiled OUT of the probe variant (-DDLVR_SPAWN_PROBE=ON): spawnprobe.cpp hooks the same slots and code there.
#if !defined(DLVR_SPAWN_PROBE)

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "bedspawn_logic.h"
#include "boneblend.h"     // InstallSingleGameDetour (byte-verified, threads-suspended commit)
#include "rtti_vtable.h"   // RttiFindVtable
#include "../common/buildrva.h"   // the EGL rvas on the Epic build (trace 20261221_1053: the raw reads / calls below go through Gd)
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {
namespace bedspawn {
namespace {

constexpr char kSessionClass[] = ".?AVSessionCooperativeDI@@";
constexpr int kSaveSlot = 354;   // 0xB10 +4A97F0 PrepareSavegameState
constexpr int kLoadSlot = 356;   // 0xB20 +4AC810 the load wrapper (-> SessionDI::LoadSavedGameState +4BF430)
constexpr int kApplySlot = 357;  // 0xB28 +4ACBC0 SessionDI::ApplyLoadedPlayerPos
// v2 (trace 20261205_2225): the sleep = ChangeDayPhase +AF2A40 (the time skip). RUN BS1: the HUD message +AF2E10 (v1's hook) is only
// script-scheduled and did not run for a sleep; ChangeDayPhase stores the player's position at rp+864 and direction (negated) at rp+876.
constexpr uintptr_t kRestRva = 0xAF2A40;
constexpr size_t kBedPosOff = 864, kBedNegDirOff = 876;
constexpr uintptr_t kEnterRva = 0xE92C60;   // CheckpointActionPhase OnEnter: map([q+8]+160)[q] = this
constexpr uintptr_t kGameDiRva = 0x1C16348;
// Code heads read on the set-aside gamedll 97046bba (scratchpad colcheck.py, ida/spw3_out.txt, ida/spw5_out.txt). Whole instructions, none
// relative. The two detoured ones are the stolen bytes.
const unsigned char kSaveHead[20] = {0x48, 0x89, 0x5C, 0x24, 0x20, 0x44, 0x89, 0x44, 0x24, 0x18,
                                     0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08};
const unsigned char kLoadHead[20] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10,
                                     0x48, 0x89, 0x74, 0x24, 0x18, 0x57, 0x41, 0x54, 0x41, 0x55};
const unsigned char kApplyHead[18] = {0x48, 0x8B, 0xC4, 0x44, 0x88, 0x48, 0x20, 0x44, 0x88,
                                      0x40, 0x18, 0x48, 0x89, 0x50, 0x10, 0x55, 0x41, 0x55};
const unsigned char kRestHead[20] = {0x40, 0x56, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x8D, 0x71, 0x28,   // +AF2A40 (ida/spw6_out.txt)
                                     0x48, 0x89, 0x6C, 0x24, 0x68, 0x4C, 0x89, 0x74, 0x24, 0x48};
const unsigned char kEnterHead[19] = {0x40, 0x55, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x89, 0x74, 0x24,
                                      0x60, 0x48, 0x8B, 0xE9, 0x4C, 0x89, 0x6C, 0x24, 0x30};

// SLEEP WEATHER DRAW (trace 20261206_1457; Jay RUN BD1: "it was a storm upon every 24 hour cycle" -> "Fix both"). ChangeDayPhase sets the
// clock through +4266F0 (07:00 / 21:00), which draws the day's weather scenario only for a time > 1.0, so a sleep across midnight only steps
// the day counter and the scenario drawn at the level load holds (ENGINE_ARCHITECTURE weather section, "A SLEEP NEVER DRAWS A SCENARIO").
// When the counter moved across the game's ChangeDayPhase, RestHook makes the clock's own midnight call (+422C40 :97-106): +4DBCC0(ctl, 0).
constexpr uintptr_t kTimeCtlRva = 0x1C11BD0;   // qword: the day/time controller (+AF2C75 mov rcx,[rip] -> +1C11BD0, passed to +4266F0)
constexpr size_t kTcWeatherCtl = 96, kTcDay = 160, kTcStopped = 224;
constexpr size_t kWcRecs = 32, kWcRecN = 40, kWcQuest = 120, kWcRecStride = 56, kWcRecWeight = 44;   // +4DBCC0: records [14 floats], [11] = weight
constexpr uintptr_t kDrawRva = 0x4DBCC0;       // SelectActiveScenario(controller, forced)
const unsigned char kDrawHead[13] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x83, 0x79, 0x28, 0x00, 0x48, 0x8B, 0xD9};   // 97046bba, capstone
typedef void(__fastcall* DrawFn)(void* ctl, char forced);
// WAKE SNAP (trace 20261206_1520; Jay RUN BD2: "it still took a few days for the storm to pass" -> "Go with snap on wake"): the fade
// restarts in +4DB670 at the wake (start ctl+8 = current ctl+0, target ctl+12), so a morning opened on yesterday's weather. After the
// draw: +4DB4A0(ctl, ctl+80, 0) + +4DB670(ctl) (the calls +4DB290 makes per update), then start = target and current = target.
constexpr uintptr_t kScenUpdRva = 0x4DB4A0, kPickSlotRva = 0x4DB670;
const unsigned char kScenUpdHead[16] = {0x48, 0x89, 0x5C, 0x24, 0x10, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x05, 0x1F, 0x67, 0x73};
// The same 16 bytes on the Epic (EGL) gamedll at +4DB410 (trace 20261221_1053): the last three are mov rax,[rip+disp32]'s disp, which
// differs per build (Steam 1F 67 73, EGL FF 56 73); the function is fingerprint-identical. The head is picked by the loaded build.
const unsigned char kScenUpdHeadEgl[16] = {0x48, 0x89, 0x5C, 0x24, 0x10, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x05, 0xFF, 0x56, 0x73};
const unsigned char kPickSlotHead[16] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x33, 0xDB, 0x41, 0xB9, 0xFF, 0xFF, 0xFF, 0xFF, 0x4C, 0x8B};
constexpr size_t kWcValue = 0, kWcForced = 4, kWcFadeStart = 8, kWcTarget = 12, kWcTasks = 80, kWcWinner = 136;
typedef void(__fastcall* ScenUpdFn)(void* ctl, void* tasks, char force);
typedef void(__fastcall* PickSlotFn)(void* ctl);

// session / state / record offsets - ENGINE_ARCHITECTURE "Player spawn on save load" (measured in SPW1 / SPW2)
constexpr size_t kSessMode = 4692, kSessSoloOff = 0xD0;
constexpr size_t kStRecs = 24, kStRecN = 32, kStKey4 = 48, kStList = 4752, kStListN = 4760;
constexpr size_t kRecStride = 384, kRecKey = 8, kRecMap = 16, kRecName = 48, kRecChapter = 312, kRecPos = 356, kRecFwd = 368;
constexpr size_t kListStride = 72, kListMode = 4, kListName = 8, kListPos = 24, kListFwd = 36;
constexpr size_t kGsView = 40;   // RestingPlace's IGSObject view

typedef __int64(__fastcall* SaveFn)(void* s, void* st, unsigned type, void* a4, void* a5);
typedef __int64(__fastcall* LoadWrapFn)(void* s, void* name, char a3, char a4, unsigned char a5, char a6, int a7, char a8, char a9);
typedef void(__fastcall* ApplyFn)(void* s, void* st, char a3, char a4, char a5, int a6, char a7);
typedef void*(__fastcall* RestFn)(void* rp);   // ChangeDayPhase(RestingPlace*) -> ILevel*
typedef void(__fastcall* EnterFn)(void* cp);
struct StrBase { char* p; unsigned size; unsigned cap; };
typedef StrBase*(__fastcall* GetNameFn)(const void* gs, StrBase* out);
typedef void*(__fastcall* GetLevelFn)(const void* gs);
typedef const char*(__fastcall* LevelNameFn)(void* level);

SaveFn g_trueSave = nullptr;
LoadWrapFn g_trueLoad = nullptr;
ApplyFn g_trueApply = nullptr;
RestFn g_trueRest = nullptr;
EnterFn g_trueEnter = nullptr;
DrawFn g_draw = nullptr;              // +4DBCC0, set only when its head bytes match (before the sleep detour goes in)
ScenUpdFn g_scenUpd = nullptr;        // +4DB4A0 \ the wake snap - both set only when both heads match (before the sleep detour)
PickSlotFn g_pickSlot = nullptr;      // +4DB670 /
GetNameFn g_getName = nullptr;
GetLevelFn g_getLevel = nullptr;
LevelNameFn g_levelName = nullptr;
uintptr_t g_gd = 0;
char g_file[MAX_PATH] = {};
volatile LONG g_started = 0;
volatile LONG g_armed = 0;            // 1 = all five hooks live: saves may be changed
volatile LONG g_loadDepth = 0;
volatile LONG64 g_loadEndTick = 0;
volatile LONG g_enterLines = 0;
SRWLOCK g_lock = SRWLOCK_INIT;
Ledger g_ledger;

// ---- SEH-guarded memory access (no C++ objects in these frames) ----
bool RdI32(uintptr_t a, int& v) { __try { v = *reinterpret_cast<const int*>(a); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool RdU32(uintptr_t a, unsigned& v) { __try { v = *reinterpret_cast<const unsigned*>(a); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool RdF32(uintptr_t a, float& v) { __try { v = *reinterpret_cast<const float*>(a); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool WrF32(uintptr_t a, float v) { __try { *reinterpret_cast<float*>(a) = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool RdPtr(uintptr_t a, uintptr_t& v) { __try { v = *reinterpret_cast<const uintptr_t*>(a); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool RdV3(uintptr_t a, Vec3& v)
{
    __try { const float* f = reinterpret_cast<const float*>(a); v = Vec3{f[0], f[1], f[2]}; return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WrV3(uintptr_t a, Vec3 v)
{
    __try { float* f = reinterpret_cast<float*>(a); f[0] = v.x; f[1] = v.y; f[2] = v.z; return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void RdStr(uintptr_t a, char* out, size_t n)
{
    out[0] = 0;
    __try {
        const char* p = *reinterpret_cast<char* const*>(a);
        const unsigned len = *reinterpret_cast<const unsigned*>(a + 8);
        if (!p) { return; }
        size_t k = 0;
        for (; k < len && k + 1 < n; ++k) { const char c = p[k]; out[k] = (c >= 32 && c < 127) ? c : '?'; }
        out[k] = 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { strcpy_s(out, n, "<unreadable>"); }
}
void SafeName(const void* gs, char* out, size_t n)
{
    out[0] = 0;
    if (!g_getName) { strcpy_s(out, n, "?"); return; }
    __try {
        StrBase s{};
        g_getName(gs, &s);   // the engine's heap: not freed (lidhand.cpp SafeMeshName's rule)
        strncpy_s(out, n, s.p ? s.p : "", _TRUNCATE);
    } __except (EXCEPTION_EXECUTE_HANDLER) { strcpy_s(out, n, "<faulted>"); }
}
void SafeLevelName(const void* gs, char* out, size_t n)
{
    out[0] = 0;
    if (!g_getLevel || !g_levelName) { return; }
    __try {
        void* lv = g_getLevel(gs);
        const char* nm = lv ? g_levelName(lv) : nullptr;
        strncpy_s(out, n, nm ? nm : "", _TRUNCATE);
    } __except (EXCEPTION_EXECUTE_HANDLER) { out[0] = 0; }
}
void QuestName(uintptr_t q, char* out, size_t n)   // the call PrepareSavegameState's own log makes (vfunc 0 -> const char**)
{
    out[0] = 0;
    if (!q) { strcpy_s(out, n, "<none>"); return; }
    __try {
        typedef const char**(__fastcall* NameFn)(void*);
        const NameFn fn = **reinterpret_cast<NameFn* const*>(q);
        const char** p = fn(reinterpret_cast<void*>(q));
        strncpy_s(out, n, (p && *p) ? *p : "<null>", _TRUNCATE);
    } __except (EXCEPTION_EXECUTE_HANDLER) { strcpy_s(out, n, "<faulted>"); }
}

// The checkpoint +E0BA60 returns (the tracked quest's), by the same reads; 0 when the chain is unreadable.
uintptr_t TrackedCheckpoint()
{
    uintptr_t gdi = 0, a = 0, v0 = 0, q = 0, tree = 0, cp = 0;
    int flag = 0;
    if (!RdPtr(g_gd + buildrva::Gd(kGameDiRva), gdi) || !gdi || !RdPtr(gdi + 2272, a) || !a || !RdPtr(a + 72, v0) || !v0 || !RdPtr(v0 + 16, q) || !q
        || !RdPtr(q + 8, tree) || !tree || !RdI32(tree + 224, flag)) {
        return 0;
    }
    if (flag != 0) { RdPtr(tree + 152, cp); return cp; }
    uintptr_t node = 0, best = 0, key = 0;
    RdPtr(tree + 160, node);
    for (int i = 0; node && i < 64; ++i) {
        if (!RdPtr(node - 16, key)) { return 0; }
        if (key >= q) { best = node; if (!RdPtr(node, node)) { node = 0; } }
        else if (!RdPtr(node + 16, node)) { node = 0; }
    }
    if (best && RdPtr(best - 16, key) && q >= key) { RdPtr(best - 8, cp); }
    return cp;
}

uintptr_t FindRecord(uintptr_t sess, uintptr_t st, int* keyOut)
{
    int mode = -99, key = -99;
    uintptr_t recs = 0;
    unsigned n = 0;
    RdI32(sess + kSessMode, mode);
    key = mode;
    if (mode == 4) { RdI32(st + kStKey4, key); }
    *keyOut = key;
    if (!RdPtr(st + kStRecs, recs) || !RdU32(st + kStRecN, n) || !recs) { return 0; }
    for (unsigned i = 0; i < n && i < 64; ++i) {
        int k = -99;
        if (RdI32(recs + kRecStride * i + kRecKey, k) && k == key) { return recs + kRecStride * i; }
    }
    return 0;
}

bool LoadingNow()
{
    if (g_loadDepth > 0) { return true; }
    const LONG64 end = g_loadEndTick;
    return end != 0 && GetTickCount64() - static_cast<ULONGLONG>(end) < kLoadQuietMs;
}

void WriteBedFile(const char* map, Vec3 p)
{
    FILE* f = nullptr;
    if (fopen_s(&f, g_file, "w") != 0 || !f) {
        // [PROBE: BEDSPAWN] gate=none (feature, no key)  site=FLAT  log-only=no
        LOG("[BEDSPAWN] *** could not write %s - this save carries the bed, but the next game launch will not recognise it", g_file);
        return;
    }
    fprintf(f, "%s %.4f %.4f %.4f\n", map, p.x, p.y, p.z);
    fclose(f);
}
bool ReadBedFile(char* map, size_t n, Vec3& p)
{
    map[0] = 0;
    FILE* f = nullptr;
    if (fopen_s(&f, g_file, "r") != 0 || !f) { return false; }
    char m[64] = {};
    const int got = fscanf_s(f, "%63s %f %f %f", m, static_cast<unsigned>(sizeof(m)), &p.x, &p.y, &p.z);
    fclose(f);
    if (got != 4) { return false; }
    strncpy_s(map, n, m, _TRUNCATE);
    return true;
}

// ---- the hooks: the game's function FIRST (same arguments), then ours ----
__int64 __fastcall SaveHook(void* s, void* st, unsigned type, void* a4, void* a5)
{
    const __int64 r = g_trueSave(s, st, type, a4, a5);
    if (!g_armed) { return r; }
    const uintptr_t sess = reinterpret_cast<uintptr_t>(s), state = reinterpret_cast<uintptr_t>(st);
    int key = -99, soloFlag = -1, chapter = -99;
    const uintptr_t rec = FindRecord(sess, state, &key);
    if (!rec) {
        // [PROBE: BEDSPAWN] gate=none  site=FLAT  log-only=no
        LOG("[BEDSPAWN] SAVE type %u: no player record for key %d - left as the game wrote it", type, key);
        return r;
    }
    char map[64], name[128];
    RdStr(rec + kRecMap, map, sizeof(map));
    RdStr(rec + kRecName, name, sizeof(name));
    RdI32(rec + kRecChapter, chapter);
    RdI32(sess + kSessSoloOff, soloFlag);
    Vec3 oldPos{NAN, NAN, NAN};
    RdV3(rec + kRecPos, oldPos);
    const uintptr_t cp = TrackedCheckpoint();
    char qn[96];
    uintptr_t cpq = 0;
    if (cp) { RdPtr(cp + 80, cpq); }
    QuestName(cpq, qn, sizeof(qn));
    AcquireSRWLockExclusive(&g_lock);
    const Verdict v = g_ledger.Decide(soloFlag == 0, map, chapter, cp);
    const Bed bed = g_ledger.CurrentBed();
    const uint64_t cpSeq = g_ledger.SeqOf(cp);
    ReleaseSRWLockExclusive(&g_lock);
    if (v != Verdict::BedNewer) {
        // [PROBE: BEDSPAWN] gate=none (every save)  site=FLAT  log-only=no
        LOG("[BEDSPAWN] SAVE type %u: %s | map '%s' spawn '%s' (%.2f %.2f %.2f) | checkpoint %p of quest '%s' #%llu vs sleep #%llu | left as the game wrote it",
            type, VerdictName(v), map, name, oldPos.x, oldPos.y, oldPos.z, reinterpret_cast<void*>(cp), qn,
            static_cast<unsigned long long>(cpSeq), static_cast<unsigned long long>(bed.seq));
        return r;
    }
    bool ok = WrV3(rec + kRecPos, bed.pos) && WrV3(rec + kRecFwd, bed.fwd);
    int listSet = 0;
    uintptr_t list = 0;
    unsigned cnt = 0;
    if (RdPtr(state + kStList, list) && RdU32(state + kStListN, cnt) && list) {
        for (unsigned i = 0; i < cnt && i < 32; ++i) {
            const uintptr_t e = list + kListStride * i;
            int mode = -99;
            if (RdI32(e + kListMode, mode) && mode == key) {
                ok = WrV3(e + kListPos, bed.pos) && WrV3(e + kListFwd, bed.fwd) && ok;
                ++listSet;
            }
        }
    }
    if (ok) { WriteBedFile(map, bed.pos); }
    // [PROBE: BEDSPAWN] gate=none (every save)  site=FLAT  log-only=no
    LOG("[BEDSPAWN] SAVE type %u: %s | map '%s' spawn '%s' moved (%.2f %.2f %.2f) -> the bed (%.2f %.2f %.2f) fwd (%.3f %.3f) | list entries set %d | "
        "checkpoint %p of quest '%s' #%llu vs sleep #%llu | %s",
        type, VerdictName(v), map, name, oldPos.x, oldPos.y, oldPos.z, bed.pos.x, bed.pos.y, bed.pos.z, bed.fwd.x, bed.fwd.z, listSet,
        reinterpret_cast<void*>(cp), qn, static_cast<unsigned long long>(cpSeq), static_cast<unsigned long long>(bed.seq),
        ok ? "written" : "*** A WRITE FAULTED - this save may be partly changed ***");
    return r;
}

__int64 __fastcall LoadWrapHook(void* s, void* name, char a3, char a4, unsigned char a5, char a6, int a7, char a8, char a9)
{
    InterlockedIncrement(&g_loadDepth);
    AcquireSRWLockExclusive(&g_lock);
    g_ledger.OnLoadBegin();
    ReleaseSRWLockExclusive(&g_lock);
    const __int64 r = g_trueLoad(s, name, a3, a4, a5, a6, a7, a8, a9);
    InterlockedExchange64(&g_loadEndTick, static_cast<LONG64>(GetTickCount64()));
    InterlockedDecrement(&g_loadDepth);
    return r;
}

void __fastcall ApplyHook(void* s, void* st, char a3, char a4, char a5, int a6, char a7)
{
    if (g_armed) {
        int key = -99;
        const uintptr_t rec = FindRecord(reinterpret_cast<uintptr_t>(s), reinterpret_cast<uintptr_t>(st), &key);
        char fileMap[64];
        Vec3 filePos{NAN, NAN, NAN};
        if (rec && ReadBedFile(fileMap, sizeof(fileMap), filePos)) {
            char map[64];
            Vec3 pos{NAN, NAN, NAN}, fwd{0, 0, 1};
            RdStr(rec + kRecMap, map, sizeof(map));
            RdV3(rec + kRecPos, pos);
            RdV3(rec + kRecFwd, fwd);
            AcquireSRWLockExclusive(&g_lock);
            const bool ours = g_ledger.RestoreFromWritten(map, pos, fwd, fileMap, filePos);
            ReleaseSRWLockExclusive(&g_lock);
            // [PROBE: BEDSPAWN] gate=none (every load with a bed file)  site=FLAT  log-only=no
            LOG("[BEDSPAWN] LOAD: the save's spawn is map '%s' (%.2f %.2f %.2f); the last one this mod wrote is map '%s' (%.2f %.2f %.2f) -> %s",
                map, pos.x, pos.y, pos.z, fileMap, filePos.x, filePos.y, filePos.z,
                ours ? "OURS: the bed is back (newer than anything since the load)" : "not ours: no bed until the next sleep");
        }
    }
    g_trueApply(s, st, a3, a4, a5, a6, a7);
}

bool HeadMatches(uintptr_t a, const unsigned char* head, size_t n)
{
    __try { return memcmp(reinterpret_cast<const void*>(a), head, n) == 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

struct WxWeights { int n = -1; float w[32] = {}; };
WxWeights ReadWxWeights(uintptr_t wc)   // the scenario records' weights (+4DBCC0: picked -> 0, every other +1/N)
{
    WxWeights s;
    uintptr_t recs = 0;
    int n = 0;
    if (!RdPtr(wc + kWcRecs, recs) || !RdI32(wc + kWcRecN, n) || !recs || n <= 0 || n > 32) { return s; }
    for (int i = 0; i < n; ++i) {
        if (!RdF32(recs + kWcRecStride * static_cast<uintptr_t>(i) + kWcRecWeight, s.w[i])) { return s; }
    }
    s.n = n;
    return s;
}

// The wake snap, after a draw that happened: apply the new day's task now and make it the value without the fade from yesterday's.
void WakeSnap(uintptr_t wc, char* out, size_t n)
{
    if (!g_scenUpd || !g_pickSlot) { snprintf(out, n, "no snap: +4DB4A0 / +4DB670 bytes did not match at start"); return; }
    float before = -1.0f;
    RdF32(wc + kWcValue, before);
    g_scenUpd(reinterpret_cast<void*>(wc), reinterpret_cast<void*>(wc + kWcTasks), 0);   // +4DB290's own per-update pair
    g_pickSlot(reinterpret_cast<void*>(wc));
    int winner = -1;
    float forced = 0.0f, target = -1.0f;
    if (!RdI32(wc + kWcWinner, winner) || !RdF32(wc + kWcForced, forced) || !RdF32(wc + kWcTarget, target)) {
        snprintf(out, n, "no snap: the controller's winner / forced / target were not readable");
        return;
    }
    if (winner < 0 || winner > 2) { snprintf(out, n, "no snap: the winner is slot %d (a quest / mission slot, not ours)", winner); return; }
    if (forced >= 0.0f) { snprintf(out, n, "no snap: the weather is forced (%.3f)", forced); return; }
    if (!(target >= 0.0f && target <= 1.0f)) { snprintf(out, n, "no snap: target %.3f out of 0..1", target); return; }
    // [LOADBEARING: wake snap] (no key - ships on) ctl+8 (fade start) and ctl+0 (value) = ctl+12 (target) after the sleep's draw: without
    //      it every wake opens on yesterday's weather and fades over the task's fade (RUN BD2: "a few days for the storm to pass").
    const bool ok = WrF32(wc + kWcFadeStart, target) && WrF32(wc + kWcValue, target);
    snprintf(out, n, "%s: winner slot %d, value %.3f -> %.3f", ok ? "snapped" : "SNAP WRITE FAILED", winner, before, target);
}

// After the game's ChangeDayPhase: when it stepped the day counter, make the clock's midnight call. dayOk / tc / dayBefore are read before it.
void SleepWeather(bool dayOk, uintptr_t tc, int dayBefore)
{
    int dayAfter = 0, stopped = 0, quest = 0;
    uintptr_t wc = 0;
    if (!dayOk || !RdI32(tc + kTcDay, dayAfter) || !RdPtr(tc + kTcWeatherCtl, wc) || !wc) {
        // [PROBE: SLEEPWX] gate=none (every sleep)  site=FLAT  log-only=no
        LOG("[SLEEPWX] sleep: NO weather draw - %s", !g_draw ? "+4DBCC0's bytes did not match at start (another gamedll build?)"
                                                           : "the time controller (+1C11BD0, +160 / +96) was not readable");
        return;
    }
    if (dayAfter == dayBefore) {
        // [PROBE: SLEEPWX] gate=none (every sleep)  site=FLAT  log-only=no
        LOG("[SLEEPWX] sleep did not cross midnight (day %d) - the day's weather scenario stays (the game's own rule)", dayAfter);
        return;
    }
    RdI32(tc + kTcStopped, stopped);
    RdI32(wc + kWcQuest, quest);
    const WxWeights pre = ReadWxWeights(wc);
    // [LOADBEARING: sleep weather draw] (no key - ships on) gamedll +4DBCC0(weather controller, 0) after a sleep that stepped the day - the call
    //      the clock makes at 00:00 (+422C40). Without it the scenario drawn at the level load holds across every sleep (RUN BD1: a storm on
    //      every wake). The game's own gates inside it stay (quest scenario active, clock stopped, no scenarios).
    g_draw(reinterpret_cast<void*>(wc), 0);
    const WxWeights post = ReadWxWeights(wc);
    int changed = 0, zeros = 0, picked = -1;
    if (pre.n > 0 && pre.n == post.n) {
        for (int i = 0; i < post.n; ++i) {
            if (pre.w[i] != post.w[i]) { ++changed; }
            if (post.w[i] == 0.0f) { ++zeros; picked = i; }
        }
    }
    char what[128];
    if (post.n <= 0 || pre.n != post.n) {
        snprintf(what, sizeof(what), "the weights were not readable (before %d / after %d records)", pre.n, post.n);
    } else if (changed == 0) {
        snprintf(what, sizeof(what), "NOT drawn by the game (its gate: quest scenario flag 7, clock stopped, or no scenarios)");
    } else if (zeros == 1) {
        snprintf(what, sizeof(what), "scenario #%d of %d (script order, weatherdata.scr)", picked + 1, post.n);
    } else {
        snprintf(what, sizeof(what), "drawn, scenario not identified (%d zero weights)", zeros);
    }
    char snap[128];
    if (changed > 0 && post.n > 0 && pre.n == post.n) {
        WakeSnap(wc, snap, sizeof(snap));
    } else {
        snprintf(snap, sizeof(snap), "no snap: no draw happened");
    }
    // [PROBE: SLEEPWX] gate=none (every sleep that crossed midnight)  site=FLAT  log-only=no
    LOG("[SLEEPWX] sleep crossed midnight (day %d -> %d, thread %lu): +4DBCC0(ctl, 0) called (the clock's midnight call) -> %s | weights changed %d, "
        "quest flag %d, clock stopped %d | %s",
        dayBefore, dayAfter, GetCurrentThreadId(), what, changed, quest, stopped, snap);
}

void* __fastcall RestHook(void* rp)
{
    uintptr_t tc = 0;
    int dayBefore = 0;
    const bool dayOk = g_draw && RdPtr(g_gd + buildrva::Gd(kTimeCtlRva), tc) && tc && RdI32(tc + kTcDay, dayBefore);
    void* const r = g_trueRest(rp);   // the game's ChangeDayPhase, whole
    SleepWeather(dayOk, tc, dayBefore);
    if (!g_armed) { return r; }
    const uintptr_t obj = reinterpret_cast<uintptr_t>(rp);
    char bedName[128], level[64];
    SafeName(reinterpret_cast<const void*>(obj + kGsView), bedName, sizeof(bedName));
    SafeLevelName(reinterpret_cast<const void*>(obj + kGsView), level, sizeof(level));
    // The values ChangeDayPhase just stored from the player (vfunc 624 / 184 - the frame a saved position is applied in); the direction is
    // stored negated. No player read here: +AF2A40 swaps the player object (+48A5B0).
    Vec3 pos{NAN, NAN, NAN}, neg{0, 0, -1};
    const bool got = RdV3(obj + kBedPosOff, pos) && RdV3(obj + kBedNegDirOff, neg);
    const Vec3 fwd{-neg.x, 0.0f, -neg.z};
    const bool posOk = got && std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z) && (pos.x != 0.0f || pos.z != 0.0f);
    if (!posOk || !level[0]) {
        // [PROBE: BEDSPAWN] gate=none (every sleep)  site=FLAT  log-only=no
        LOG("[BEDSPAWN] SLEPT at '%s' (ChangeDayPhase) but %s - no bed recorded", bedName,
            level[0] ? "the bed's stored player position was not usable" : "the level name was not readable");
        return r;
    }
    AcquireSRWLockExclusive(&g_lock);
    g_ledger.OnRest(level, pos, fwd);
    const Bed bed = g_ledger.CurrentBed();
    ReleaseSRWLockExclusive(&g_lock);
    // [PROBE: BEDSPAWN] gate=none (every sleep)  site=FLAT  log-only=no
    LOG("[BEDSPAWN] SLEPT at '%s' (ChangeDayPhase, level '%s') - the bed is now the newest: #%llu, player at (%.2f %.2f %.2f) fwd (%.3f %.3f)",
        bedName, level, static_cast<unsigned long long>(bed.seq), bed.pos.x, bed.pos.y, bed.pos.z, bed.fwd.x, bed.fwd.z);
    return r;
}

void __fastcall EnterHook(void* cp)
{
    g_trueEnter(cp);
    if (!g_armed) { return; }
    const bool loading = LoadingNow();
    AcquireSRWLockExclusive(&g_lock);
    const bool counted = g_ledger.OnCheckpointEntered(reinterpret_cast<uintptr_t>(cp), loading);
    const uint64_t seq = g_ledger.SeqOf(reinterpret_cast<uintptr_t>(cp));
    const uint64_t bedSeq = g_ledger.CurrentBed().seq;
    ReleaseSRWLockExclusive(&g_lock);
    if (InterlockedIncrement(&g_enterLines) > 200) { return; }   // checkpoints are quest milestones; capped anyway
    uintptr_t q = 0;
    RdPtr(reinterpret_cast<uintptr_t>(cp) + 80, q);
    char qn[96], what[160];
    QuestName(q, qn, sizeof(qn));
    if (!counted) {
        snprintf(what, sizeof(what), "NOT counted (inside a load window: the quest-state restore)");
    } else if (bedSeq) {
        snprintf(what, sizeof(what), "numbered #%llu - newer than the sleep (#%llu): if this quest is tracked, its spawn wins until the next sleep",
                 static_cast<unsigned long long>(seq), static_cast<unsigned long long>(bedSeq));
    } else {
        snprintf(what, sizeof(what), "numbered #%llu (no sleep since the load)", static_cast<unsigned long long>(seq));
    }
    // [PROBE: BEDSPAWN] gate=none (every checkpoint entry, capped 200)  site=FLAT  log-only=no
    LOG("[BEDSPAWN] CHECKPOINT %p of quest '%s' entered - %s", cp, qn, what);
}

uintptr_t SwapSlot(uintptr_t vt, int slot, const unsigned char* head, size_t headLen, void* hook, void** trueOut, const char* what)
{
    const uintptr_t at = vt + 8 * static_cast<uintptr_t>(slot);
    uintptr_t have = 0;
    bool headOk = false;
    if (RdPtr(at, have)) {
        __try { headOk = have > g_gd && memcmp(reinterpret_cast<const void*>(have), head, headLen) == 0; } __except (EXCEPTION_EXECUTE_HANDLER) { headOk = false; }
    }
    if (!headOk) {
        // [PROBE: BEDSPAWN] gate=none  site=FLAT  log-only=no
        LOG("[BEDSPAWN] REFUSED %s - vtable +%zX slot %d holds +%zX, not the function read on gamedll 97046bba (another build?)", what,
            vt - g_gd, slot, have ? have - g_gd : 0);
        return 0;
    }
    *trueOut = reinterpret_cast<void*>(have);   // set before the swap makes the hook reachable
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(at), sizeof(void*), PAGE_READWRITE, &old)) {
        // [PROBE: BEDSPAWN] gate=none  site=FLAT  log-only=no
        LOG("[BEDSPAWN] REFUSED %s - VirtualProtect on the slot failed (error %lu)", what, GetLastError());
        return 0;
    }
    // [LOADBEARING: bed spawn session slots] (no key - ships on) SessionCooperativeDI vtable (RTTI locator 0, OURS rva 14B5980) slots 354 / 356
    //      / 357 -> SaveHook / LoadWrapHook / ApplyHook. Without them no save gets the bed's position and a quit puts the player back at the
    //      tracked quest's checkpoint (RUN SPW1: the Hangar quarantine zone).
    InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(at), hook);
    DWORD unused = 0;
    VirtualProtect(reinterpret_cast<void*>(at), sizeof(void*), old, &unused);
    uintptr_t back = 0;
    RdPtr(at, back);
    return back == reinterpret_cast<uintptr_t>(hook) ? have : 0;
}

DWORD WINAPI Thread(LPVOID)
{
    HMODULE engine = nullptr, game = nullptr;
    for (int i = 0; i < 1200 && !((engine = GetModuleHandleA("engine_x64_rwdi.dll")) && (game = GetModuleHandleA("gamedll_x64_rwdi.dll"))); ++i) {
        Sleep(100);
    }
    if (!engine || !game) {
        // [PROBE: BEDSPAWN] gate=none (once per launch)  site=FLAT  log-only=no
        LOG("[BEDSPAWN] OFF - %s not mapped after 120 s; the game's own spawn stays", !engine ? "engine_x64_rwdi.dll" : "gamedll_x64_rwdi.dll");
        return 0;
    }
    g_gd = reinterpret_cast<uintptr_t>(game);
    char dir[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, dir, MAX_PATH);
    if (char* sl = strrchr(dir, '\\')) { sl[1] = '\0'; }
    sprintf_s(g_file, "%sdlvr\\bed_spawn.txt", dir);
    g_getName = reinterpret_cast<GetNameFn>(GetProcAddress(engine, "?GetName@IGSObject@@QEBA?AV?$string_base@D@ttl@@XZ"));
    g_getLevel = reinterpret_cast<GetLevelFn>(GetProcAddress(engine, "?GetLevel@IGSObject@@QEBAPEAVILevel@@XZ"));
    g_levelName = reinterpret_cast<LevelNameFn>(GetProcAddress(engine, "?GetLevelName@ILevel@@QEAAPEBDXZ"));
    int stage = 0;
    const uintptr_t vt = RttiFindVtable(g_gd, kSessionClass, 0, &stage);
    const bool exportsOk = g_getLevel && g_levelName;   // the bed's level name; GetName only names the bed in the log
    bool save = false, load = false, apply = false;
    if (vt && exportsOk) {
        save = SwapSlot(vt, kSaveSlot, kSaveHead, sizeof(kSaveHead), reinterpret_cast<void*>(&SaveHook), reinterpret_cast<void**>(&g_trueSave), "save") != 0;
        load = SwapSlot(vt, kLoadSlot, kLoadHead, sizeof(kLoadHead), reinterpret_cast<void*>(&LoadWrapHook), reinterpret_cast<void**>(&g_trueLoad), "load") != 0;
        apply = SwapSlot(vt, kApplySlot, kApplyHead, sizeof(kApplyHead), reinterpret_cast<void*>(&ApplyHook), reinterpret_cast<void**>(&g_trueApply), "apply") != 0;
    }
    // the sleep weather draw's target, checked before the sleep detour (which reads g_draw) goes in
    // trace 20261221_1053: the loaded build's rvas (Steam unchanged; the EGL table on Epic), and +4DB4A0's head for that build
    const uintptr_t drawAt = g_gd + buildrva::Gd(kDrawRva);
    const uintptr_t scenUpdAt = g_gd + buildrva::Gd(kScenUpdRva), pickSlotAt = g_gd + buildrva::Gd(kPickSlotRva);
    const unsigned char* const scenUpdHead =
        buildrva::ModuleBuild(buildrva::kGamedll) == buildrva::kEgl ? kScenUpdHeadEgl : kScenUpdHead;
    static_assert(sizeof(kScenUpdHeadEgl) == sizeof(kScenUpdHead), "one length for both builds' +4DB4A0 heads");
    const bool drawOk = HeadMatches(drawAt, kDrawHead, sizeof(kDrawHead));
    if (drawOk) { g_draw = reinterpret_cast<DrawFn>(drawAt); }
    const bool snapOk = HeadMatches(scenUpdAt, scenUpdHead, sizeof(kScenUpdHead)) &&
                        HeadMatches(pickSlotAt, kPickSlotHead, sizeof(kPickSlotHead));
    if (snapOk) {
        g_scenUpd = reinterpret_cast<ScenUpdFn>(scenUpdAt);
        g_pickSlot = reinterpret_cast<PickSlotFn>(pickSlotAt);
    }
    int restTries = 0, enterTries = 0;
    bool rest = false, enter = false;
    if (save && load && apply) {
        // [LOADBEARING: bed spawn detours] (no key - ships on) gamedll +AF2A40 (ChangeDayPhase = the sleep, 20 bytes) and +E92C60 (CheckpointActionPhase
        //      OnEnter, 19 bytes) -> RestHook / EnterHook. Without the first no sleep is recorded; without the second a checkpoint reached after
        //      a sleep could not win - so the feature stays OFF (g_armed 0) unless both are in.
        rest = InstallSingleGameDetour(g_gd + kRestRva, kRestHead, sizeof(kRestHead), reinterpret_cast<void*>(&RestHook),
                                       reinterpret_cast<void**>(&g_trueRest), "bedspawn sleep +AF2A40", &restTries);
        enter = InstallSingleGameDetour(g_gd + kEnterRva, kEnterHead, sizeof(kEnterHead), reinterpret_cast<void*>(&EnterHook),
                                        reinterpret_cast<void**>(&g_trueEnter), "bedspawn checkpoint +E92C60", &enterTries);
    }
    const bool all = save && load && apply && rest && enter;
    InterlockedExchange(&g_armed, all ? 1 : 0);
    // [PROBE: BEDSPAWN] gate=none (once per launch, logged unconditionally)  site=FLAT  log-only=no
    LOG("[BEDSPAWN] %s - session vtable %s (stage %d), engine exports %s | save %d load %d apply %d (slots) | sleep %d (%d tries) checkpoint %d "
        "(%d tries) (detours) | file %s",
        all ? "LIVE (logged unconditionally): a save newer-slept-than its checkpoint gets the bed's position"
            : "*** OFF *** (logged unconditionally): not every hook is in - no save is changed",
        vt ? "found" : "NOT found", stage, exportsOk ? "ok" : "MISSING", static_cast<int>(save), static_cast<int>(load), static_cast<int>(apply),
        static_cast<int>(rest), restTries, static_cast<int>(enter), enterTries, g_file);
    // [PROBE: SLEEPWX] gate=none (once per launch, logged unconditionally)  site=FLAT  log-only=no
    LOG("[SLEEPWX] %s - +4DBCC0 head %s, sleep detour %s, wake snap (+4DB4A0 / +4DB670 heads) %s",
        (drawOk && rest) ? "LIVE (logged unconditionally): a sleep across midnight draws the day's weather scenario"
                         : "*** OFF *** (logged unconditionally): sleeps keep the load's weather scenario",
        drawOk ? "matches" : "DIFFERS (another gamedll build?)", rest ? "in" : "NOT in (the bed spawn hooks above)",
        snapOk ? "match - LIVE" : "DIFFER - *** OFF *** (a wake fades in as stock)");
    return 0;
}

}  // namespace
}  // namespace bedspawn

// Called from ovr2xr.cpp's scePad poll (a game thread, flat and VR - the decalpls / roaddrape start site): starts the worker once.
void StartBedSpawnOnce()
{
    if (InterlockedCompareExchange(&bedspawn::g_started, 1, 0) == 0) {
        CreateThread(nullptr, 0, bedspawn::Thread, nullptr, 0, nullptr);
    }
}

}  // namespace dlvr

#endif  // !DLVR_SPAWN_PROBE
