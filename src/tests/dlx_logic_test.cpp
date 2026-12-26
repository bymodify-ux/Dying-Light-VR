// dlx_logic_test.cpp - DLX's pure rules (src/dlx/dlx_logic.h).
#include <cstdio>
#include "../dlx/dlx_logic.h"

using namespace dlx;

static int g_checks = 0, g_fail = 0;
#define CHECK(x) do { ++g_checks; if (!(x)) { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

int main()
{
    // hook registry: one owner per range; touching ranges are fine; overlaps are refused and named
    {
        static HookRegistry reg;
        const HookRange* c = nullptr;
        CHECK(reg.Claim("physdmg", 0x1000, 14) == 1);
        CHECK(reg.Claim("physdmg", 0x1000, 14) == 1);           // the same claim again
        CHECK(reg.Claim("other", 0x100E, 5) == 1);              // starts right after
        CHECK(reg.Claim("third", 0x100A, 2, &c) == 0 && c && std::strcmp(c->owner, "physdmg") == 0);
        CHECK(reg.Claim("third", 0x0FFF, 2, &c) == 0);          // ends inside
        CHECK(reg.Claim("x", 0, 5) == -1 && reg.Claim(nullptr, 0x5000, 5) == -1 && reg.Claim("x", 0x5000, 0) == -1);
        CHECK(!reg.Release("other", 0x1000));                   // not its range
        CHECK(reg.Release("physdmg", 0x1000));
        CHECK(reg.Claim("third", 0x100A, 2) == 1);              // free now
        CHECK(reg.n == 2);
    }
    // address library lines
    {
        AddressEntry e;
        CHECK(ParseAddressLine("DetachFromParent steam 13D920 48 8B 49 08 ?? 8B", e));
        CHECK(std::strcmp(e.name, "DetachFromParent") == 0 && std::strcmp(e.build, "steam") == 0 && e.rva == 0x13D920 && e.sigLen == 6);
        CHECK(e.mask[4] == 0 && e.mask[0] == 0xFF && e.sig[1] == 0x8B);
        const unsigned char code[6] = { 0x48, 0x8B, 0x49, 0x08, 0x77, 0x8B };
        const unsigned char bad[6] = { 0x48, 0x8B, 0x49, 0x09, 0x77, 0x8B };
        CHECK(SignatureMatches(e, code) && !SignatureMatches(e, bad));
        CHECK(BuildMatches(e, "steam") && !BuildMatches(e, "epic"));
        CHECK(ParseAddressLine("GiveDamage * 0xBA96C0   # no signature", e) && e.rva == 0xBA96C0 && e.sigLen == 0 && BuildMatches(e, "epic"));
        CHECK(!ParseAddressLine("# a comment", e) && !ParseAddressLine("   ", e) && !ParseAddressLine("x steam zz", e));
        CHECK(!ParseAddressLine("x steam 10 4G", e) && !ParseAddressLine("x steam 0", e) && !ParseAddressLine("x steam 10 123", e));
    }
    // overlay paths
    {
        char a[128], b[128];
        Normalise(".\\Data\\Scripts\\Inventory\\Inventory_Gen.scr", a, sizeof(a));
        CHECK(std::strcmp(a, "data/scripts/inventory/inventory_gen.scr") == 0);
        Normalise("/odephysics/odeworld.phx", b, sizeof(b));
        CHECK(std::strcmp(b, "odephysics/odeworld.phx") == 0);
        CHECK(OverlayMatch("data/scripts/inventory/inventory_gen.scr", "data/scripts/inventory/inventory_gen.scr"));
        CHECK(OverlayMatch("data/odephysics/odeworld.phx", "odephysics/odeworld.phx"));   // the request has a prefix
        CHECK(OverlayMatch("odephysics/odeworld.phx", "data/odephysics/odeworld.phx"));   // the request lacks "data/"
        CHECK(!OverlayMatch("data/odephysics/xodeworld.phx", "odeworld.phx"));
        CHECK(!OverlayMatch("data/a/odeworld.phx", "odeworld.phx"));                      // a bare leaf never matches a path
        CHECK(!OverlayMatch("data/b/odeworld.phx", "data/a/odeworld.phx"));
    }
    // plugin gate
    CHECK(PluginAccepted(1, 1, "hello") && !PluginAccepted(1, 2, "hello") && !PluginAccepted(1, 1, "") && !PluginAccepted(0, 1, "x"));
    std::printf("%s %d checks, %d failures\n", g_fail ? "FAILED" : "PASSED", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
