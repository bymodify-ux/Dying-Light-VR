// parry.cpp - the physical block and parry (see parry.h for the design and Jay's words).
//
// THREADS: ParryTick runs on the game thread right after the hand collision's tick (boneblend.cpp HookTail), so the enemies' arm
// shapes are this update's. The damage detour may run on any thread: it reads the contact table under a shared SRW lock, scales or
// cancels the hit, and hands the stagger and the haptics back to the tick (Interlocked requests) - no game call from the detour.
#include "parry.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "boneblend.h"     // InstallSingleGameDetour, RigDrawnHolderRead
#include "controllers.h"   // PulseController
#include "fistswap.h"      // FistSwapHeldItem
#include "handcoll.h"      // HandCollisionHumanArms, HandCollisionPlayer
#include "pushgrab.h"      // PushGrabStagger
#include "rtticam.h"       // RttiClassNameAndOffsetOf
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

bool  ParryEnable = true;
float ParryBlockDamage = 0.25f;
float ParryBlockWindow = 0.40f;
float ParryPerfectWindow = 0.20f;
float ParryStaminaCost = 0.12f;
float ParryReachM = 0.05f;

namespace {

// The player's damage entry: gamedll +BA56D0 (void, rcx = PlayerDI + 0x18, rdx = the damage record). Its first instructions -
// mov [rsp+10],rdx / push rbp / push r14 / push r15 / lea rbp,[rsp-1A0] - 18 bytes, none RIP-relative. Bad Blood's pattern for its
// TakeDamage hook resolves here uniquely (third-party-mod review); the record fields are the ones its hook reads and the function
// itself uses: +0x08 the attacker, +0x18 the damage amount (the function scales it in place at +BA599C), +0x3C the damage type.
constexpr uintptr_t kTakeDamageRva = 0xBA56D0;
constexpr unsigned char kTakeDamageHead[18] = { 0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x41, 0x56, 0x41, 0x57,
                                                0x48, 0x8D, 0xAC, 0x24, 0x60, 0xFE, 0xFF, 0xFF };
constexpr uintptr_t kThisToPlayer = 0x18;
constexpr size_t kAttackerOff = 0x08, kAmountOff = 0x18, kTypeOff = 0x3C;
// Stamina (grappleaim.cpp's +D75DF0 read): [PlayerDI+4936] -> +16 the value, +32 a byte = exhausted.
constexpr size_t kStaminaOff = 4936, kStaminaValOff = 16, kStaminaExhaustOff = 32;
// The weapon as a capsule along the drawn holder's Y: from kBackM behind the grip to the blade length ahead. The sign of the blade
// along Y is not known yet - every block logs where along the capsule the contact was (+ = ahead of the grip), to settle it.
constexpr float kBackM = 0.30f, kOneHandLenM = 0.60f, kTwoHandLenM = 0.85f, kWeaponR = 0.04f, kBareR = 0.06f;
constexpr float kEnemyWeaponLenM = 0.55f, kEnemyWeaponR = 0.05f;   // the guess of the enemy's weapon beyond its hand
constexpr float kParrySpeedMps = 1.0f;                              // the tip must be moving for a timed parry
constexpr int kMaxEnemies = 8;
constexpr long kMaxLines = 400;

using TakeDamageFn = void(__fastcall*)(void* self, void* record);
TakeDamageFn g_true = nullptr;
volatile LONG g_installed = 0;   // 0 not tried, 1 live, -1 refused

struct Enemy {
    void* ai;
    uintptr_t complete;          // the complete object (RTTI offset applied) - what the damage record's attacker is matched by
    int id;
    bool touching;
    double onsetS;               // the current / last contact started
    float onsetSpeed;            // the weapon tip's speed then, m/s
    double lastS;                // the contact last seen
    int hand;                    // 0 right, 1 left
    bool weapon;                 // a melee weapon (false = the bare hand)
    float along;                 // where along our capsule, m (+ = ahead of the grip)
    float point[3];              // our closest point at the contact (the stagger's origin)
    float gap;                   // the last tick's smallest gap, m
    double seenS;
};
Enemy g_e[kMaxEnemies] = {};
int g_ne = 0;
SRWLOCK g_lock = SRWLOCK_INIT;
volatile uintptr_t g_player = 0;
float g_staminaFull = 0.0f;      // the largest stamina value seen this session (the game's full bar)

// detour -> tick requests
volatile LONG g_stagSeq = 0;
LONG g_stagSeen = 0;
void* volatile g_stagAi = nullptr;
float g_stagOrigin[3] = {};
volatile LONG g_pulse[2] = { 0, 0 };   // 1 block, 2 parry

volatile LONG g_lines = 0;
bool Line() { return InterlockedIncrement(&g_lines) <= kMaxLines; }

double NowS()
{
    static LARGE_INTEGER f = {};
    if (!f.QuadPart) { QueryPerformanceFrequency(&f); }
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) / static_cast<double>(f.QuadPart);
}

float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// Closest points between segments p1-q1 and p2-q2 (Ericson, Real-Time Collision Detection 5.1.9). Returns the squared distance;
// s / t = the parameters on each segment, c1 = the point on the first.
float SegSeg(const float p1[3], const float q1[3], const float p2[3], const float q2[3], float* sOut, float c1[3])
{
    float d1[3], d2[3], r[3];
    for (int i = 0; i < 3; ++i) { d1[i] = q1[i] - p1[i]; d2[i] = q2[i] - p2[i]; r[i] = p1[i] - p2[i]; }
    const float a = Dot(d1, d1), e = Dot(d2, d2), f = Dot(d2, r);
    float s = 0.0f, t = 0.0f;
    constexpr float kEps = 1e-8f;
    if (a <= kEps && e <= kEps) {
        s = t = 0.0f;
    } else if (a <= kEps) {
        t = f / e; t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    } else {
        const float c = Dot(d1, r);
        if (e <= kEps) {
            s = -c / a; s = s < 0.0f ? 0.0f : s > 1.0f ? 1.0f : s;
        } else {
            const float b = Dot(d1, d2), den = a * e - b * b;
            s = den > kEps ? (b * f - c * e) / den : 0.0f;
            s = s < 0.0f ? 0.0f : s > 1.0f ? 1.0f : s;
            t = (b * s + f) / e;
            if (t < 0.0f) { t = 0.0f; s = -c / a; s = s < 0.0f ? 0.0f : s > 1.0f ? 1.0f : s; }
            else if (t > 1.0f) { t = 1.0f; s = (b - c) / a; s = s < 0.0f ? 0.0f : s > 1.0f ? 1.0f : s; }
        }
    }
    float d2s = 0.0f;
    for (int i = 0; i < 3; ++i) {
        const float x = p1[i] + d1[i] * s, y = p2[i] + d2[i] * t;
        c1[i] = x;
        d2s += (x - y) * (x - y);
    }
    *sOut = s;
    return d2s;
}

bool ReadStamina(uintptr_t player, uintptr_t* st, float* val, bool* exhausted)
{
    __try {
        *st = *reinterpret_cast<const uintptr_t*>(player + kStaminaOff);
        if (!*st) { return false; }
        *val = *reinterpret_cast<const float*>(*st + kStaminaValOff);
        *exhausted = *reinterpret_cast<const unsigned char*>(*st + kStaminaExhaustOff) != 0;
        return std::isfinite(*val) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void WriteStamina(uintptr_t st, float v)
{
    __try { *reinterpret_cast<volatile float*>(st + kStaminaValOff) = v; } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

uintptr_t CompleteOf(void* obj, char* cls, size_t n)
{
    uint32_t off = 0;
    cls[0] = 0;
    if (!obj || !RttiClassNameAndOffsetOf(reinterpret_cast<uintptr_t>(obj), cls, n, off)) { return 0; }
    return reinterpret_cast<uintptr_t>(obj) - off;
}

// 0 = pass the hit on unchanged, 1 = blocked (amount scaled in the record), 2 = parried (the hit is dropped)
int Decide(void* self, void* record)
{
    const uintptr_t player = reinterpret_cast<uintptr_t>(self) - kThisToPlayer;
    if (!g_player || player != g_player) { return 0; }
    uintptr_t attacker = 0;
    int type = -1;
    float amount = 0.0f;
    __try {
        const uintptr_t r = reinterpret_cast<uintptr_t>(record);
        attacker = *reinterpret_cast<const uintptr_t*>(r + kAttackerOff);
        type = *reinterpret_cast<const int*>(r + kTypeOff);
        amount = *reinterpret_cast<const float*>(r + kAmountOff);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    if (!attacker) { return 0; }
    char cls[128];
    const uintptr_t complete = CompleteOf(reinterpret_cast<void*>(attacker), cls, sizeof(cls));
    if (!complete) { return 0; }
    if (!std::strstr(cls, "HumanAI")) {
        // learning: which classes hit the player (zombies, explosions ...) - each class name once
        static char s_seen[24][64] = {};
        static int s_n = 0;
        bool said = false;
        for (int i = 0; i < s_n; ++i) { if (std::strncmp(s_seen[i], cls, 63) == 0) { said = true; break; } }
        if (!said && s_n < 24) {
            strncpy_s(s_seen[s_n++], cls, _TRUNCATE);
            if (Line()) { LOG("[PARRY] hit from a %s (type %d, %.1f damage) - not a human: never blocked (first hit of this class)", cls, type, static_cast<double>(amount)); }
        }
        return 0;
    }
    if (type == 2 || type == 16) {
        if (Line()) { LOG("[PARRY] HumanAI hit of type %d (%.1f damage) - not melee (Bad Blood's own test): never blocked", type, static_cast<double>(amount)); }
        return 0;
    }
    Enemy e = {};
    bool found = false;
    AcquireSRWLockShared(&g_lock);
    for (int i = 0; i < g_ne; ++i) { if (g_e[i].complete == complete) { e = g_e[i]; found = true; break; } }
    ReleaseSRWLockShared(&g_lock);
    const double now = NowS();
    const double sinceContact = found && e.lastS > 0.0 ? now - e.lastS : 1e9;
    const double sinceOnset = found && e.onsetS > 0.0 ? now - e.onsetS : 1e9;
    bool block = sinceContact <= ParryBlockWindow;
    bool parry = block && sinceOnset <= ParryPerfectWindow && e.onsetSpeed >= kParrySpeedMps;
    uintptr_t st = 0;
    float sta = -1.0f, staAfter = -1.0f;
    bool exhausted = false;
    const bool staOk = ReadStamina(player, &st, &sta, &exhausted);
    const char* broke = nullptr;
    if (block) {
        if (staOk) {
            if (sta > g_staminaFull) { g_staminaFull = sta; }
            const float cost = ParryStaminaCost * g_staminaFull * (parry ? 0.5f : 1.0f);
            if (exhausted || sta < cost * 0.5f) {
                broke = exhausted ? "GUARD BROKEN - out of stamina (exhausted)" : "GUARD BROKEN - not enough stamina";
                block = parry = false;
            } else {
                staAfter = sta - cost < 0.0f ? 0.0f : sta - cost;
                WriteStamina(st, staAfter);
            }
        }
    }
    if (parry) {
        InterlockedExchangePointer(&g_stagAi, e.ai);
        g_stagOrigin[0] = e.point[0]; g_stagOrigin[1] = e.point[1]; g_stagOrigin[2] = e.point[2];
        InterlockedIncrement(&g_stagSeq);
    } else if (block) {
        __try { *reinterpret_cast<volatile float*>(reinterpret_cast<uintptr_t>(record) + kAmountOff) = amount * ParryBlockDamage; }
        __except (EXCEPTION_EXECUTE_HANDLER) { block = false; }
    }
    if (block) { InterlockedExchange(&g_pulse[e.hand], parry ? 2 : 1); }
    if (Line()) {
        if (parry || block) {
            LOG("[PARRY] %s - HumanAI %p id %d, type %d: %.1f damage -> %.1f | %s %s met its arm / weapon %.0f ms before the hit (contact "
                "started %.0f ms before, tip %.2f m/s), %.2f m along our capsule (+ = ahead of the grip) | stamina %.1f -> %.1f (full %.1f)%s",
                parry ? "PARRY (timed: cancelled, enemy staggered)" : "BLOCK", e.ai, e.id, type, static_cast<double>(amount),
                static_cast<double>(parry ? 0.0f : amount * ParryBlockDamage), e.hand ? "LEFT" : "RIGHT", e.weapon ? "weapon" : "bare hand",
                sinceContact * 1000.0, sinceOnset * 1000.0, static_cast<double>(e.onsetSpeed), static_cast<double>(e.along),
                static_cast<double>(sta), static_cast<double>(staAfter), static_cast<double>(g_staminaFull),
                e.weapon ? " | weapon durability: not charged yet (the field is not known - [PARRY-DURA] probe)" : "");
        } else {
            LOG("[PARRY] HIT TAKEN - HumanAI %p, type %d, %.1f damage | %s | stamina %.1f%s", reinterpret_cast<void*>(complete), type,
                static_cast<double>(amount),
                broke ? broke : !found ? "this enemy was not tracked by hand collision (no arm shapes - too far / not a candidate)"
                : e.lastS <= 0.0 ? "no contact with its arms / weapon yet" : "no contact in the block window",
                static_cast<double>(sta), "");
            if (found && !broke && Line()) {
                LOG("[PARRY]   ... nearest our weapon / hand came to its arms / weapon: %.3f m at the last tick (contact = within %.2f m), "
                    "last contact %.0f ms before the hit", static_cast<double>(e.gap), static_cast<double>(ParryReachM),
                    e.lastS > 0.0 ? sinceContact * 1000.0 : -1.0);
            }
        }
    }
    return parry ? 2 : block ? 1 : 0;
}

void __fastcall TakeDamageHook(void* self, void* record)
{
    if (ParryEnable && self && record && Decide(self, record) == 2) { return; }   // parried: the hit never lands
    g_true(self, record);
}

// --- the tick ---
struct HandGeo {
    bool ok;
    bool weapon;
    float a[3], b[3], r;
    float tip[3];
    float len;
};

bool BuildHand(uintptr_t player, int h, HandGeo* g)
{
    *g = HandGeo{};
    float m[12];
    if (!RigDrawnHolderRead(h, m)) { return false; }
    int type = -1;
    const uintptr_t held = FistSwapHeldItem(player, h, &type);
    const float o[3] = { m[3], m[7], m[11] };
    float y[3] = { m[1], m[5], m[9] };
    const float n = std::sqrt(Dot(y, y));
    if (n < 1e-4f) { return false; }
    for (float& v : y) { v /= n; }
    if (!held || type == 10) {
        for (int i = 0; i < 3; ++i) { g->a[i] = g->b[i] = g->tip[i] = o[i]; }
        g->r = kBareR;
        g->weapon = false;
        g->len = 0.0f;
    } else if (type >= 11 && type <= 17) {
        g->len = type >= 14 ? kTwoHandLenM : kOneHandLenM;
        for (int i = 0; i < 3; ++i) {
            g->a[i] = o[i] - kBackM * y[i];
            g->b[i] = o[i] + g->len * y[i];
            g->tip[i] = g->b[i];
        }
        g->r = kWeaponR;
        g->weapon = true;
    } else {
        return false;   // a gun, a throwable, a tool: not a blocker
    }
    g->ok = true;
    return true;
}

// [PARRY-DURA]: the durability field is not known. A melee weapon's item bytes are compared once a second; a float that held still
// for two reads and then dropped is named (durability drops when the weapon hits something). Log-only.
void DurabilityProbe(uintptr_t player)
{
    static uintptr_t s_item = 0;
    static float s_prev[192] = {};
    static unsigned char s_stable[192] = {};
    static double s_at = 0.0;
    static long s_lines = 0;
    const double now = NowS();
    if (now - s_at < 1.0 || s_lines >= 60) { return; }
    s_at = now;
    int type = -1;
    const uintptr_t item = FistSwapHeldItem(player, 0, &type);
    if (!item || type < 11 || type > 17) { s_item = 0; return; }
    float cur[192];
    __try { std::memcpy(cur, reinterpret_cast<const void*>(item), sizeof(cur)); } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    if (item != s_item) {
        s_item = item;
        std::memcpy(s_prev, cur, sizeof(cur));
        std::memset(s_stable, 0, sizeof(s_stable));
        return;
    }
    for (int i = 0; i < 192; ++i) {
        const float a = s_prev[i], b = cur[i];
        if (a == b || (!std::isfinite(a) && !std::isfinite(b))) { if (s_stable[i] < 10) { ++s_stable[i]; } continue; }
        if (std::isfinite(a) && std::isfinite(b) && b < a && a - b <= 100.0f && a > 0.0f && a <= 100000.0f && s_stable[i] >= 2 &&
            s_lines < 60) {
            ++s_lines;
            LOG("[PARRY-DURA] right weapon item %p (type %d): float at +0x%X dropped %.3f -> %.3f after holding still (a durability "
                "candidate if it drops on hits)", reinterpret_cast<void*>(item), type, i * 4, static_cast<double>(a), static_cast<double>(b));
        }
        s_stable[i] = 0;
    }
    std::memcpy(s_prev, cur, sizeof(cur));
}

}  // namespace

void ParryInstall()
{
    static bool s_done = false;
    if (s_done) { return; }
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!gd) { return; }
    s_done = true;
    int tries = 0;
    const bool ok = InstallSingleGameDetour(reinterpret_cast<uintptr_t>(gd) + kTakeDamageRva, kTakeDamageHead, sizeof(kTakeDamageHead),
                                            reinterpret_cast<void*>(&TakeDamageHook), reinterpret_cast<void**>(&g_true),
                                            "parry damage +BA56D0", &tries);
    InterlockedExchange(&g_installed, ok ? 1 : -1);
    LOG("[PARRY] damage entry +BA56D0 %s (%d commit attempt(s)) - parry_enable %d, block takes %.0f%% of the damage, block window %.0f ms, "
        "parry window %.0f ms, stamina %.0f%% of full per block (half per parry), reach margin %.2f m",
        ok ? "HOOKED" : "*** NOT HOOKED (bytes differ - another gamedll build, or another mod hooked it first) - no blocks or parries ***",
        tries, ParryEnable ? 1 : 0, static_cast<double>(ParryBlockDamage * 100.0f), static_cast<double>(ParryBlockWindow * 1000.0f),
        static_cast<double>(ParryPerfectWindow * 1000.0f), static_cast<double>(ParryStaminaCost * 100.0f), static_cast<double>(ParryReachM));
}

void ParryTick()
{
    if (!ParryEnable || g_installed != 1) { return; }
    const uintptr_t player = reinterpret_cast<uintptr_t>(HandCollisionPlayer());
    if (g_player != player) { g_player = player; }
    if (!player) { return; }
    const double now = NowS();

    // the detour's requests: the stagger and the haptics
    const LONG seq = InterlockedCompareExchange(&g_stagSeq, 0, 0);
    if (seq != g_stagSeen) {
        g_stagSeen = seq;
        void* ai = InterlockedExchangePointer(&g_stagAi, nullptr);
        if (ai) {
            const char* why = nullptr;
            const bool ok = PushGrabStagger(ai, reinterpret_cast<void*>(player), g_stagOrigin, &why);
            if (Line()) { LOG("[PARRY] stagger HumanAI %p: %s", ai, ok ? "the game's body bump sent" : why); }
        }
    }
    for (int h = 0; h < 2; ++h) {
        const LONG p = InterlockedExchange(&g_pulse[h], 0);
        if (p) { PulseController(h ? kLeftHand : kRightHand, p == 2 ? 1.0f : 0.8f, p == 2 ? 120 : 60); }
    }

    // the full stamina bar: the largest value seen (the block's cost is a share of it)
    {
        uintptr_t st = 0;
        float v = 0.0f;
        bool ex = false;
        if (ReadStamina(player, &st, &v, &ex) && v > g_staminaFull && v < 100000.0f) { g_staminaFull = v; }
    }

    // our hands
    static float s_prevTip[2][3] = {};
    static double s_prevS[2] = {};
    HandGeo g[2];
    float speed[2] = {};
    for (int h = 0; h < 2; ++h) {
        if (!BuildHand(player, h, &g[h])) { s_prevS[h] = 0.0; continue; }
        const double dt = now - s_prevS[h];
        if (s_prevS[h] > 0.0 && dt > 1e-4 && dt < 0.1) {
            float d[3] = { g[h].tip[0] - s_prevTip[h][0], g[h].tip[1] - s_prevTip[h][1], g[h].tip[2] - s_prevTip[h][2] };
            speed[h] = static_cast<float>(std::sqrt(Dot(d, d)) / dt);
        }
        for (int i = 0; i < 3; ++i) { s_prevTip[h][i] = g[h].tip[i]; }
        s_prevS[h] = now;
    }

    // the human enemies' arms (hand collision's shapes, this update)
    EnemyArms arms[kMaxEnemies];
    const int na = HandCollisionHumanArms(arms, kMaxEnemies);
    AcquireSRWLockExclusive(&g_lock);
    for (int k = 0; k < na; ++k) {
        const EnemyArms& A = arms[k];
        int slot = -1;
        for (int i = 0; i < g_ne; ++i) { if (g_e[i].ai == A.ai) { slot = i; break; } }
        if (slot < 0) {
            if (g_ne >= kMaxEnemies) {   // the oldest goes
                int old = 0;
                for (int i = 1; i < g_ne; ++i) { if (g_e[i].seenS < g_e[old].seenS) { old = i; } }
                slot = old;
            } else {
                slot = g_ne++;
            }
            char cls[128];
            g_e[slot] = Enemy{};
            g_e[slot].ai = A.ai;
            g_e[slot].complete = CompleteOf(A.ai, cls, sizeof(cls));
            g_e[slot].id = A.id;
        }
        Enemy& E = g_e[slot];
        E.seenS = now;
        float best = 1e9f, bestAlong = 0.0f, bestPt[3] = {};
        int bestH = -1;
        for (int h = 0; h < 2; ++h) {
            if (!g[h].ok) { continue; }
            auto test = [&](const float* a, const float* b, float r) {
                float s = 0.0f, c[3];
                const float gap = std::sqrt(SegSeg(g[h].a, g[h].b, a, b, &s, c)) - g[h].r - r;
                if (gap < best) {
                    best = gap;
                    bestH = h;
                    bestAlong = g[h].weapon ? -kBackM + s * (g[h].len + kBackM) : 0.0f;
                    bestPt[0] = c[0]; bestPt[1] = c[1]; bestPt[2] = c[2];
                }
            };
            for (int s = 0; s < A.n; ++s) { test(A.a[s], A.b[s], A.r[s]); }
            for (int side = 0; side < 2; ++side) {
                const float* fd = A.foreDir[side];
                if (fd[0] == 0.0f && fd[1] == 0.0f && fd[2] == 0.0f) { continue; }
                const float tip[3] = { A.hand[side][0] + kEnemyWeaponLenM * fd[0], A.hand[side][1] + kEnemyWeaponLenM * fd[1],
                                       A.hand[side][2] + kEnemyWeaponLenM * fd[2] };
                test(A.hand[side], tip, kEnemyWeaponR);
            }
        }
        E.gap = best;
        const bool contact = bestH >= 0 && best <= ParryReachM;
        if (contact) {
            if (!E.touching) {
                E.onsetS = now;
                E.onsetSpeed = speed[bestH];
                PulseController(bestH ? kLeftHand : kRightHand, 0.3f, 15);   // the clash is felt
            }
            E.touching = true;
            E.lastS = now;
            E.hand = bestH;
            E.weapon = g[bestH].weapon;
            E.along = bestAlong;
            E.point[0] = bestPt[0]; E.point[1] = bestPt[1]; E.point[2] = bestPt[2];
        } else {
            E.touching = false;
        }
    }
    // forget enemies not seen for 2 s
    for (int i = 0; i < g_ne;) {
        if (now - g_e[i].seenS > 2.0) { g_e[i] = g_e[--g_ne]; } else { ++i; }
    }
    ReleaseSRWLockExclusive(&g_lock);

    DurabilityProbe(player);
}

}  // namespace dlvr
