// rttibase_logic_test.cpp - N4: the start of a real object with two bases, laid out as the engine's CODEPhysicsRagdoll is.
#include "../ovr2xr/rttibase_logic.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
struct Base { virtual ~Base() {} char room[0x700 - 8]; };
struct IPhys { virtual ~IPhys() {} virtual int Type() = 0; };
struct Ragdoll : Base, IPhys { int Type() override { return 2; } char more[0x280]; };
int main()
{
    const uintptr_t lo = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(lo + reinterpret_cast<const IMAGE_DOS_HEADER*>(lo)->e_lfanew);
    const uintptr_t hi = lo + nt->OptionalHeader.SizeOfImage;
    Ragdoll* r = new Ragdoll;
    const uintptr_t start = reinterpret_cast<uintptr_t>(r), p = reinterpret_cast<uintptr_t>(static_cast<IPhys*>(r));
    CHECK(p - start == 0x700 && sizeof(Ragdoll) >= 0x980);
    CHECK(rttibase::Start(p, lo, hi) == start && rttibase::Start(start, lo, hi) == start);
    CHECK(start + 0x8D8 < start + sizeof(Ragdoll) && p + 0x8D8 > start + sizeof(Ragdoll));   // the old read was outside of it
    uintptr_t junk[4] = { 0, 0x1234, lo + 0x1000, 0 };
    for (uintptr_t& j : junk) { CHECK(rttibase::Start(reinterpret_cast<uintptr_t>(&j), lo, hi) == 0); }
    CHECK(rttibase::Start(p, lo, lo + 0x10) == 0);
    // freed and given away: the second base still has its table, the start does not
    std::memset(static_cast<void*>(r), 0, 8);
    CHECK(rttibase::Start(p, lo, hi) == 0);
    std::printf("rttibase: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
