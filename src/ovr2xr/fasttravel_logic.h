// Fast travel between unlocked safe zones - the PURE decisions (no windows.h, no game memory, no globals, no I/O).
// Plan docs/superpowers/plans/2026-12-06-fast-travel.md Task 4, spec docs/SPEC-FAST-TRAVEL-2026-12-06.md 6.2 / 6.3a / 6.5 / 6.6,
// trace docs/traces/20261206_1650_fast_travel_logic.md. Unit test: src_beta/src/tests/fasttravel_logic_test.cpp.
// fasttravel.cpp (plan Task 5) owns every game read / write; this header only decides.
#pragma once

#include <cmath>
#include <cstdint>

namespace dlvr {
namespace fasttravel {

constexpr uint64_t kHoldMs = 850;       // the reference mod's hold (spec 6.5)
constexpr uint64_t kFadeWaitMs = 850;   // the reference mod's wait between fade-out and close / move (spec 6.6)
constexpr float kMatchTolM = 1.0f;      // focused icon position -> landing-table marker (spec 6.3a)

struct Vec3 {
    float x, y, z;
};

// One row of the generated fasttravel_table.inc (tools/ft_landing_table.py): spawnName "" = no SpawnPoint in range -> spawn = marker.
struct LandingRow {
    const char* map;
    Vec3 marker;
    const char* spawnName;
    Vec3 spawn;
    float dist;
};

// All three finite, and not within 0.001 of (0,0,0) on every axis (+929440 refuses that target).
inline bool Finite(Vec3 v)
{
    if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) {
        return false;
    }
    return !(std::fabs(v.x) < 0.001f && std::fabs(v.y) < 0.001f && std::fabs(v.z) < 0.001f);
}

inline bool SameMapName(const char* a, const char* b)
{
    if (!a || !b) {
        return false;
    }
    for (; *a && *b; ++a, ++b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) {
            return false;
        }
    }
    return *a == 0 && *b == 0;
}

// Index of the nearest row of the same map (case-insensitive) whose marker is within tol metres of icon, else -1.
inline int MatchRow(const char* map, Vec3 icon, const LandingRow* rows, int n, float tol)
{
    int best = -1;
    float bestD2 = tol * tol;
    for (int i = 0; rows && i < n; ++i) {
        if (!SameMapName(map, rows[i].map)) {
            continue;
        }
        const float dx = icon.x - rows[i].marker.x, dy = icon.y - rows[i].marker.y, dz = icon.z - rows[i].marker.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 <= bestD2) {
            bestD2 = d2;
            best = i;
        }
    }
    return best;
}

inline int HexNibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// pattern = space-separated two-character tokens, hex bytes or "??" (any byte), as the reference mod writes them. The caller guarantees
// mem is readable for the pattern's length. A malformed token, or a pattern with no token, never matches.
inline bool MaskedMatch(const unsigned char* mem, const char* pattern)
{
    if (!mem || !pattern) {
        return false;
    }
    int n = 0;
    const char* p = pattern;
    while (*p) {
        if (*p == ' ') {
            ++p;
            continue;
        }
        if (!p[1] || (p[2] && p[2] != ' ')) {
            return false;
        }
        if (p[0] == '?' && p[1] == '?') {
            // wildcard
        } else {
            const int hi = HexNibble(p[0]), lo = HexNibble(p[1]);
            if (hi < 0 || lo < 0) {
                return false;
            }
            if (mem[n] != static_cast<unsigned char>(hi * 16 + lo)) {
                return false;
            }
        }
        ++n;
        p += 2;
    }
    return n > 0;
}

// The 850 ms hold on left X while a candidate (a focused type-37 icon) exists. A hold needs a release-then-press edge after the candidate
// appears (X already down when it appears does nothing); a release or a candidate change resets it; TakeFired() is true exactly once per
// completed hold, and the next fire needs a release and a fresh press.
class HoldTimer {
public:
    void Update(bool candidate, const void* candidateId, bool xDown, uint64_t nowMs)
    {
        if (!candidate || candidateId != id_) {
            Reset();
            if (candidate) {
                id_ = candidateId;
                armed_ = !xDown;
            }
            return;
        }
        if (!xDown) {
            armed_ = true;
            holding_ = false;
            fill_ = 0.0f;
            return;
        }
        if (!holding_) {
            if (!armed_) {
                return;
            }
            armed_ = false;
            holding_ = true;
            done_ = false;
            start_ = nowMs;
        }
        if (done_) {
            return;
        }
        const uint64_t held = nowMs >= start_ ? nowMs - start_ : 0;
        if (held >= kHoldMs) {
            fill_ = 1.0f;
            fired_ = true;
            done_ = true;
        } else {
            fill_ = static_cast<float>(held) / static_cast<float>(kHoldMs);
        }
    }
    float Fill() const { return fill_; }
    bool TakeFired()
    {
        const bool f = fired_;
        fired_ = false;
        return f;
    }
    void Reset()
    {
        id_ = nullptr;
        armed_ = false;
        holding_ = false;
        done_ = false;
        fired_ = false;
        fill_ = 0.0f;
        start_ = 0;
    }

private:
    const void* id_ = nullptr;
    bool armed_ = false;     // X has been seen released with this candidate focused
    bool holding_ = false;   // a fresh press is being held
    bool done_ = false;      // this hold already fired
    bool fired_ = false;     // a fire not yet taken
    float fill_ = 0.0f;
    uint64_t start_ = 0;
};

enum class Step { None, FadeOut, CloseMap, Move, FadeIn };

// The travel: FadeOut at Start, then (after kFadeWaitMs) CloseMap, Move, FadeIn - one per Tick. A map hide before Move cancels (FadeIn, no
// Move); the hide our own CloseMap causes is not a cancel (it arrives after CloseMap was returned).
class TravelSeq {
public:
    Step Start(uint64_t nowMs)
    {
        if (st_ != St::Idle) {
            return Step::None;
        }
        st_ = St::Wait;
        t0_ = nowMs;
        return Step::FadeOut;
    }
    Step Tick(uint64_t nowMs)
    {
        switch (st_) {
        case St::Wait:
            if (nowMs >= t0_ && nowMs - t0_ >= kFadeWaitMs) {
                st_ = St::Closed;
                return Step::CloseMap;
            }
            return Step::None;
        case St::Closed:
            st_ = St::Moved;
            return Step::Move;
        case St::Moved:
            st_ = St::Idle;
            return Step::FadeIn;
        default:
            return Step::None;
        }
    }
    Step OnHide()
    {
        if (st_ == St::Wait) {
            st_ = St::Idle;
            return Step::FadeIn;
        }
        return Step::None;
    }
    bool Busy() const { return st_ != St::Idle; }

private:
    enum class St { Idle, Wait, Closed, Moved };
    St st_ = St::Idle;
    uint64_t t0_ = 0;
};

}  // namespace fasttravel
}  // namespace dlvr
