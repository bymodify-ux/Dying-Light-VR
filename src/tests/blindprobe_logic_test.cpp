// blindprobe_logic_test.cpp - the [BLIND] probe's key and counting table (blindprobe_logic.h).
#include "../ovr2xr/blindprobe_logic.h"

#include <cstdint>
#include <cstdio>

using namespace blindprobe;

static int g_n = 0, g_fail = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static uint64_t g_t[kSlots];
static int Slot(uint64_t k)
{
    return SlotOf(k, [](int i) { return g_t[i]; }, [k](int i) { if (g_t[i]) { return false; } g_t[i] = k; return true; });
}

int main()
{
    // the key keeps all four parts apart
    const uint64_t k = Key(0xBB3C05u, 0x8E3994u, true, false), o = Key(0xBB3C05u, 0u, false, true);
    CHECK(Ret(k) == 0xBB3C05u && Parent(k) == 0x8E3994u && Flag(k) && !Other(k));
    CHECK(Ret(o) == 0xBB3C05u && Parent(o) == 0 && !Flag(o) && Other(o));
    CHECK(k != o && k != 0 && o != 0);
    CHECK(Parent(Key(1, 0xFFFFFFFFu, false, false)) == 0x3FFFFFFFu && !Other(Key(1, 0xFFFFFFFFu, false, false)));
    // an address inside the game, and outside
    CHECK(Rva(0x180000000ull + 0xBB3C05, 0x180000000ull, 0x2000000) == 0xBB3C05u);
    CHECK(Rva(0x170000000ull, 0x180000000ull, 0x2000000) == 0 && Rva(0x182000000ull, 0x180000000ull, 0x2000000) == 0);
    // the same key finds its slot again; a new one gets another; the table full = -1; 0 never counts
    const int a = Slot(k);
    CHECK(a >= 0 && Slot(k) == a && Slot(o) >= 0 && Slot(o) != a);
    CHECK(Slot(0) == -1);
    for (uint32_t i = 1; i < 300; ++i) { Slot(Key(i, i, false, false)); }
    int used = 0;
    for (uint64_t v : g_t) { used += v != 0; }
    CHECK(used == kSlots && Slot(Key(999u, 999u, false, false)) == -1 && Slot(k) == a);
    std::printf("blindprobe: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
