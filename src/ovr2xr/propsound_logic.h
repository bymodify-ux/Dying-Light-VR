// propsound_logic.h - how often props may sound, and what the enemies hear (Jay 2026-12-25). Pure; tests/propsound_logic_test.cpp.
#pragma once
#include <cmath>
#include <cstdint>

namespace propsound {

// The game's noise types, read from OUR gamedll 97046bba: the name switch +969A0 (jump table +96B84). 7 has no name there.
enum Noise { kNoise = 0, kMeleeAttack = 5, kCarImpact = 6, kSmallImpact = 8, kMeleeHit = 11, kLarge = 16, kSmall = 17 };

constexpr uint64_t kWindowMs = 100;
constexpr int kPerWindow = 4;            // a pile that comes down is a clatter, not forty samples in one update
constexpr uint64_t kNoiseGapMs = 400;    // each noise asks every enemy in its radius
constexpr float kMaxNoiseM = 50.0f;      // DESTROYABLE_LARGE's own radius (nightaggression/aggression.scr)

struct Gate {
    uint64_t from = 0, noise = 0;
    int n = 0;
    bool Sound(uint64_t now)
    {
        if (!from || now - from >= kWindowMs) { from = now; n = 0; }
        if (n >= kPerWindow) { return false; }
        ++n;
        return true;
    }
    bool Noise(uint64_t now)
    {
        if (noise && now - noise < kNoiseGapMs) { return false; }
        noise = now;
        return true;
    }
};

inline bool Finite3(const float* v) { return v && std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }
inline float Clamp(float v, float lo, float hi) { return !(v > lo) ? lo : v > hi ? hi : v; }

}  // namespace propsound
