// animhold_logic_test.cpp - tests for ovr2xr/animhold_logic.h (ANIMHOLD's proof identity).
#include "animhold_logic.h"

#include <cstdio>
#include <cstring>

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

using namespace dlvr::animhold;

// The first tick (nothing observed yet: all zero) always starts an observation.
static void first_tick_observes()
{
    CHECK(IdentityChanged(0x1000, 0x2000, 0x3000, 0, 0, 0) == (kIdMap | kIdTrs | kIdMats));
}

// The same three pointers: the observation (and its proof or refusal) stands.
static void same_pointers_keep_the_proof()
{
    CHECK(IdentityChanged(0x1000, 0x2000, 0x3000, 0x1000, 0x2000, 0x3000) == kIdSame);
    CHECK(std::strcmp(IdentityWhat(kIdSame), "nothing changed") == 0);
}

// Run 2026-11-29 15:21:15: an outfit change left the map at its address and moved the matrix array. That must re-observe - before
// the fix the player's own calls counted as another character's and the proof was refused for the rest of the session.
static void outfit_change_same_map_new_matrices()
{
    const unsigned c = IdentityChanged(0x23F813CF7F0ull, 0x23EE4D6E380ull, 0x23F9564BBBBull, 0x23F813CF7F0ull, 0x23EE4D6E380ull,
                                       0x23F9564AF50ull);
    CHECK(c == kIdMats);
    CHECK(std::strstr(IdentityWhat(c), "outfit change") != nullptr);
    CHECK(std::strstr(IdentityWhat(c | kIdTrs), "pose state") != nullptr);
}

// A moved map (level load, respawn) still re-observes, and says so first.
static void moved_map()
{
    const unsigned c = IdentityChanged(0x5000, 0x2000, 0x3000, 0x1000, 0x2000, 0x3000);
    CHECK(c == kIdMap);
    CHECK(std::strstr(IdentityWhat(c | kIdMats), "map moved") != nullptr);
}

// Only the pose state changed.
static void new_pose_state_only()
{
    const unsigned c = IdentityChanged(0x1000, 0x2100, 0x3000, 0x1000, 0x2000, 0x3000);
    CHECK(c == kIdTrs);
    CHECK(std::strstr(IdentityWhat(c), "pose state") != nullptr);
}

int main()
{
    first_tick_observes();
    same_pointers_keep_the_proof();
    outfit_change_same_map_new_matrices();
    moved_map();
    new_pose_state_only();
    std::printf("animhold_logic_test: %s (%d failure(s))\n", g_fail ? "FAILED" : "ok", g_fail);
    return g_fail;
}
