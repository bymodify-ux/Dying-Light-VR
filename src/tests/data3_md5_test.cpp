// Standalone unit test for src/src/bootstrap/fixed_data3_md5.h - NOT part of the DLL build.
// Jay 2026-10-18: "Md5 + refuse AFW if wrong" (a tester's stock Data3, docs/BETA-FINDINGS-2026-10-18.md §2). Exit code = failures.
#include "fixed_data3_md5.h"

#include <cstdio>

static int g_fail = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);          \
            ++g_fail;                                                            \
        }                                                                        \
    } while (0)

static void match_is_ours()
{
    CHECK(Data3Verdict(true, kFixedData3Md5) == kData3Ours);
}
static void case_is_ignored()
{
    CHECK(Data3Verdict(true, "C06ECFE43BD7A5631015C93AFAE4CE0E") == kData3Ours);
}
static void other_md5_is_not_ours()
{
    CHECK(Data3Verdict(true, "00000000000000000000000000000000") == kData3NotOurs);
    CHECK(Data3Verdict(true, "c06ecfe43bd7a5631015c93afae4ce0") == kData3NotOurs);   // one hex digit short
    CHECK(Data3Verdict(true, "645c51cc6e04cc5103f15a6b1e933028") == kData3NotOurs);  // the previous pin (local tests 16 and 17)
    CHECK(Data3Verdict(true, "082ae5090b13de122fafa2e5905dfad7") == kData3NotOurs);  // the original mod's own 1.2.7 pak
    CHECK(Data3Verdict(true, "5afafe8404322a53c255127b1ed5230a") == kData3NotOurs);  // the previous pin (tests 43 - 47, without the shopping cart)
    CHECK(Data3Verdict(true, "25031c30f12d90b0fa9a100b5eecb497") == kData3NotOurs);  // the previous pin (tests 41 and 42)
    CHECK(Data3Verdict(true, "28611d5d308889cd69258a69e650421b") == kData3NotOurs);  // the previous pin (tests 32-40, with the 15 loot containers)
    CHECK(Data3Verdict(true, "b546fa2a6010271551adc98929f5085c") == kData3NotOurs);  // the previous pin (1.2 release, before the test-32 clutter)
    CHECK(Data3Verdict(true, "bb4bf4c2d49ecd761bdf11a0077cd112") == kData3NotOurs);  // the previous pin (tutorial popup + PRSZM test, 12-13; trace 20261213_2030)
    CHECK(Data3Verdict(true, "d3b4b111b181e21c9bbed972f3305cfc") == kData3NotOurs);  // the previous pin (PRSZM test, 12-09; trace 20261213_1950)
    CHECK(Data3Verdict(true, "a1c9e41f541bce1cc833f6fc983c2a6d") == kData3NotOurs);  // the previous pin (AFW storm-flash, 12-07; trace 20261209_1730)
    CHECK(Data3Verdict(true, "6cef73ecb9ef974375bf6304f334e6ac") == kData3NotOurs);  // the previous pin (1.1, 12-06; trace 20261207_1105)
    CHECK(Data3Verdict(true, "5eb35bd8c784e14a711474bc2c53fa4a") == kData3NotOurs);  // the previous pin (GORE1 test pak, 12-06; trace 20261206_1608)
    CHECK(Data3Verdict(true, "e17c42db5f683516bc2ca336ce4cb611") == kData3NotOurs);  // the previous pin (Better DL port, 12-06; trace 20261206_1552)
    CHECK(Data3Verdict(true, "b887906f7304e7a8cf95a18ea9dcbf66") == kData3NotOurs);  // the previous pin (weather at any hour, 12-06; trace 20261206_1419)
    CHECK(Data3Verdict(true, "935318518b7a3d0624ca4ffb84df18be") == kData3NotOurs);  // before that (per-eye reflection history, 11-24; 1.07)
    CHECK(Data3Verdict(true, "60556476ae500fc3db9cd18a7f69b3b9") == kData3NotOurs);  // the previous pin (grip glyph, 11-22)
    CHECK(Data3Verdict(true, "394248e75c65b83ad2f26151a9b3566a") == kData3NotOurs);  // before that (Melee_VRShove, 10-31; 1.0 - 1.065)
    CHECK(Data3Verdict(true, "9b5a4c7fffa7f8352b93b1f0819a9cf4") == kData3NotOurs);  // the previous pin (Controls tab, 10-28)
    CHECK(Data3Verdict(true, "489618771b780df6c5bfe374d2455972") == kData3NotOurs);  // the previous pin (physical crouch, 10-27)
    CHECK(Data3Verdict(true, "f9ae3efc36888623a4371f60a3b1fb8f") == kData3NotOurs);  // the previous pin (Survivor Sense X hold 1.25 s, 10-25)
    CHECK(Data3Verdict(true, "1f7543a5b24ab0d5df27531e8fbf74be") == kData3NotOurs);  // before that (Survivor Sense X hold 2 s, 10-25)
    CHECK(Data3Verdict(true, "08073c05cb2c9db8dafa87849af452b6") == kData3NotOurs);  // before that (Survivor Sense X press, 10-25)
    CHECK(Data3Verdict(true, "301bff791ef0f9a738767287b414c576") == kData3NotOurs);  // before that (B1 option A, 10-25)
    CHECK(Data3Verdict(true, "782c81ac5fd994ae4fe8b3843c0cca85") == kData3NotOurs);  // before that (grapple skill unbound, 10-23)
    CHECK(Data3Verdict(true, "11d97f76edf4ca041a7c2ed155cdecb6") == kData3NotOurs);  // the one before (kick on Y, 10-23)
    CHECK(Data3Verdict(true, "5cd45bbd392e73a459969961911be74a") == kData3NotOurs);  // before that (cutscene bars, 10-22)
}
static void unreadable_is_its_own_state()
{
    CHECK(Data3Verdict(false, kFixedData3Md5) == kData3Unreadable);
    CHECK(Data3Verdict(true, nullptr) == kData3Unreadable);
}
static void pin_is_32_hex()
{
    int n = 0;
    for (const char* p = kFixedData3Md5; *p; ++p, ++n) {
        const char c = *p;
        CHECK((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
    }
    CHECK(n == 32);
}

int main()
{
    match_is_ours();
    case_is_ignored();
    other_md5_is_not_ours();
    unreadable_is_its_own_state();
    pin_is_32_hex();
    std::printf("%s (%d failure(s))\n", g_fail ? "FAILED" : "ALL PASS", g_fail);
    return g_fail;
}
