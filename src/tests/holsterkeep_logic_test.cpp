// holsterkeep_logic_test.cpp - checks for holsterkeep_logic.h (dlvr\holsters.txt).
#include "../ovr2xr/holsterkeep_logic.h"
using namespace holsterkeep;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main()
{
    static Data a, b;
    a.w[0].id = 444; a.w[0].type = 21; std::strcpy(a.w[0].mesh, "wn_rifle_a_hq.msh"); a.w[0].hangOk = true;
    for (int i = 0; i < kHangN; ++i) { a.w[0].hang[i] = 0.125f * static_cast<float>(i) - 1.0f; }
    a.w[7].id = 12; a.w[7].type = 18; a.w[7].home = true; std::strcpy(a.w[7].mesh, "wn_pistol_b_hq.msh");
    a.v[2].id = 463; a.v[2].type = 2; a.v[2].kind = 1; std::strcpy(a.v[2].mesh, "loot_ok_first_aid_a.msh");
    const std::string s = Format(a);
    CHECK(Parse(s.c_str(), &b) == 3 && Format(b) == s);
    CHECK(b.w[0].id == 444 && b.w[0].hangOk && !b.w[0].home && std::fabs(b.w[0].hang[23] - 1.875f) < 1e-4f);
    CHECK(b.w[7].home && !b.w[7].hangOk && b.w[1].id == -1 && b.v[2].kind == 1 && !std::strcmp(b.v[2].mesh, "loot_ok_first_aid_a.msh"));
    // CRLF, a cut-off row, a slot past the end, no ID, rubbish: skipped, the good ones stay
    CHECK(Parse("vest 1 5 2 1 a_mesh.msh\r\nvest 9 5 2 1 a_mesh.msh\r\nvest 2 -1 2 1 a_mesh.msh\nweapon 0 4 13 0 wn_x.msh 1 0.5\nhello\n\nvest 3 7 2 1 b_mesh.msh", &b) == 2);
    CHECK(b.v[1].id == 5 && b.v[3].id == 7 && b.v[2].id == -1 && b.w[0].id == -1);
    CHECK(Parse("", &b) == 0 && Parse(nullptr, &b) == 0);
    std::string nanRow = "weapon 0 4 13 0 wn_x.msh 1";
    for (int i = 0; i < kHangN; ++i) { nanRow += i == 5 ? " nan" : " 0"; }
    CHECK(Parse(nanRow.c_str(), &b) == 0);
    std::printf("holsterkeep_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
