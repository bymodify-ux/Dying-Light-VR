// bedspawn_logic.h - the bed spawn's PURE decision (no game access; tests/bedspawn_logic_test.cpp). BETA. Trace docs/traces/20261205_2215_bed_spawn.md.
// Jay 2026-12-05: load at the last safe-zone bed slept in; "A" = the newest wins - a sleep newer than the TRACKED quest's checkpoint puts the
// save's spawn at the bed, a checkpoint reached after the sleep keeps the game's. RUN SPW2 (backups/20261205_run_spw2): the save's spawn is
// the tracked quest's last checkpoint, so the comparison is against THAT checkpoint (by pointer, numbered when the game enters it).
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

namespace dlvr {
namespace bedspawn {

struct Vec3 {
    float x, y, z;
};

constexpr int kMaxSeen = 64;          // checkpoint pointers kept with their number; the oldest is dropped (then reads "before the sleep")
constexpr float kSamePosM = 0.01f;    // a loaded record is OURS when its position is within 1 cm of the one we last wrote
constexpr unsigned kLoadQuietMs = 5000;   // OnEnter calls until 5 s after a load returns are the quest-state restore, not "reached"

enum class Verdict { NoBed, Coop, OtherMap, Chapter, CheckpointNewer, BedNewer };

inline const char* VerdictName(Verdict v)
{
    switch (v) {
        case Verdict::NoBed:           return "GAME (no sleep since the load)";
        case Verdict::Coop:            return "GAME (not single player)";
        case Verdict::OtherMap:        return "GAME (the save's map is not the bed's)";
        case Verdict::Chapter:         return "GAME (a chapter save)";
        case Verdict::CheckpointNewer: return "GAME (a checkpoint reached after the sleep)";
        case Verdict::BedNewer:        return "BED (the sleep is newer)";
    }
    return "?";
}

inline bool SamePos(Vec3 a, Vec3 b, float tol)
{
    return std::fabs(a.x - b.x) <= tol && std::fabs(a.y - b.y) <= tol && std::fabs(a.z - b.z) <= tol;   // NaN compares false
}

// Horizontal unit heading (the game's checkpoints write y = 0, SPW1 (-0.999 0.000 -0.034)); no usable heading -> +Z.
inline Vec3 FlatForwardOf(Vec3 f)
{
    const float len = std::sqrt(f.x * f.x + f.z * f.z);
    if (!(len > 1e-4f) || !std::isfinite(len)) { return Vec3{0.0f, 0.0f, 1.0f}; }
    return Vec3{f.x / len, 0.0f, f.z / len};
}

inline bool SameMap(const char* a, const char* b)
{
    if (!a || !b || !a[0] || !b[0]) { return false; }
    for (; *a && *b; ++a, ++b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') { ca = static_cast<char>(ca - 'A' + 'a'); }
        if (cb >= 'A' && cb <= 'Z') { cb = static_cast<char>(cb - 'A' + 'a'); }
        if (ca != cb) { return false; }
    }
    return *a == *b;
}

struct Bed {
    bool valid = false;
    uint64_t seq = 0;
    char map[64] = {};
    Vec3 pos{0, 0, 0};
    Vec3 fwd{0, 0, 1};
};

class Ledger {
public:
    // The end of a sleep: the bed becomes the newest event.
    void OnRest(const char* map, Vec3 pos, Vec3 fwd)
    {
        bed_.valid = true;
        bed_.seq = ++counter_;
        CopyMap(map);
        bed_.pos = pos;
        bed_.fwd = FlatForwardOf(fwd);
    }
    // A checkpoint entered in play takes the next number; inside a load window it is not counted. Returns whether it was numbered.
    bool OnCheckpointEntered(uintptr_t cp, bool loading)
    {
        if (!cp || loading) { return false; }
        const uint64_t s = ++counter_;
        for (int i = 0; i < n_; ++i) {
            if (seen_[i].cp == cp) { seen_[i].seq = s; return true; }
        }
        if (n_ < kMaxSeen) {
            seen_[n_++] = Seen{cp, s};
        } else {
            int oldest = 0;
            for (int i = 1; i < n_; ++i) { if (seen_[i].seq < seen_[oldest].seq) { oldest = i; } }
            seen_[oldest] = Seen{cp, s};
        }
        return true;
    }
    // A load starts a new game state: the bed and every number go (the counter keeps running).
    void OnLoadBegin()
    {
        bed_ = Bed{};
        n_ = 0;
    }
    // The loaded record is one this mod wrote (map + position match dlvr\bed_spawn.txt): the bed is back, newer than anything seen since.
    bool RestoreFromWritten(const char* recMap, Vec3 recPos, Vec3 recFwd, const char* fileMap, Vec3 filePos)
    {
        if (!SameMap(recMap, fileMap) || !SamePos(recPos, filePos, kSamePosM)) { return false; }
        OnRest(recMap, recPos, recFwd);
        return true;
    }
    uint64_t SeqOf(uintptr_t cp) const
    {
        for (int i = 0; i < n_; ++i) { if (seen_[i].cp == cp) { return seen_[i].seq; } }
        return 0;   // never seen since the load = reached before it = older than any sleep since
    }
    Verdict Decide(bool solo, const char* recMap, int chapter, uintptr_t cp) const
    {
        if (!solo) { return Verdict::Coop; }
        if (!bed_.valid) { return Verdict::NoBed; }
        if (!SameMap(recMap, bed_.map)) { return Verdict::OtherMap; }
        if (chapter > -1) { return Verdict::Chapter; }
        if (SeqOf(cp) > bed_.seq) { return Verdict::CheckpointNewer; }
        return Verdict::BedNewer;
    }
    const Bed& CurrentBed() const { return bed_; }

private:
    struct Seen {
        uintptr_t cp;
        uint64_t seq;
    };
    void CopyMap(const char* map)
    {
        size_t k = 0;
        if (map) { for (; map[k] && k + 1 < sizeof(bed_.map); ++k) { bed_.map[k] = map[k]; } }
        bed_.map[k] = 0;
    }
    uint64_t counter_ = 0;
    Bed bed_{};
    Seen seen_[kMaxSeen] = {};
    int n_ = 0;
};

}  // namespace bedspawn
}  // namespace dlvr
