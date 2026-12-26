// weaponphys_logic_test.cpp - the physical weapon inventory (weaponphys_logic.h + the generated weaponphys_table.inc): every body is
// sane, the parts are what Jay described (a wood-handled sickle with a steel edge, a rubber-handled machete), lookups, grabbing anywhere,
// effective mass, edge wear, blueprint attachments and slot upgrades.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../ovr2xr/weaponphys_logic.h"
#include "../ovr2xr/weaponphys_table.inc"
#include "weaponphys_met_meshes.inc"

static_assert(dlvr::weaponphys::kWeaponPhysApi == 1, "the frozen API changed: agree it with PHYSICS, then update this test");

using namespace dlvr::weaponphys;

static int g_checks = 0, g_fail = 0;
#define CHECK(x) do { ++g_checks; if (!(x)) { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

static Body Load(const char* mesh)
{
    Body b;
    const int i = FindBody(mesh, kWpBodies, kWpBodiesN);
    if (i < 0 || !FromRow(kWpBodies[i], kWpParts, kWpPartsN, b)) { std::printf("FAIL no body for %s\n", mesh); ++g_fail; }
    return b;
}
static int FindPart(const Body& b, int role)
{
    for (int i = 0; i < b.n; ++i) { if (b.p[i].role == role) { return i; } }
    return -1;
}
static const char* MatName(const Body& b, int part) { return part >= 0 ? kWpMaterials[b.p[part].mat].name : "?"; }

// The generated table is stamped with a hash of its sources; recompute it from the files (run_tests.bat runs this exe from the
// tests folder). A mismatch = weaponphys_data.py, the generator or bladeline_table.inc changed and nobody regenerated.
static bool HashFile(const char* path, unsigned long long& h)
{
    FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") != 0 || !f) { return false; }
    int c;
    while ((c = std::fgetc(f)) != EOF) {
        if (c == '\r') { continue; }
        h = (h ^ static_cast<unsigned long long>(c)) * 0x100000001b3ull;
    }
    std::fclose(f);
    return true;
}
static void CheckSourceHash()
{
    unsigned long long h = 0xcbf29ce484222325ull;
    const bool ok = HashFile("../../tools/physdata/materials.py", h) && HashFile("../../tools/weaponphys/weaponphys_data.py", h) &&
                    HashFile("../../tools/weaponphys/gen_weaponphys.py", h) && HashFile("../ovr2xr/bladeline_table.inc", h);
    if (!ok) { std::printf("NOTE source hash not checked: run from src/tests (the sources were not found)\n"); return; }
    if (h != kWpSourceHash) {
        std::printf("FAIL weaponphys_table.inc is OUT OF DATE (sources %016llx, table %016llx): run\n"
                    "     python tools/weaponphys/gen_weaponphys.py --game \"<Dying Light folder>\"\n", h, kWpSourceHash);
    }
    CHECK(h == kWpSourceHash);
}

// P1: the mesh-name join. Every spelling met in play (tests 28d, 29 ...: check_log.py --record) finds the body it must.
static void CheckNameJoin()
{
    unsigned found = 0;
    for (const MetMesh& m : kMetMeshes) {
        const int i = FindBody(m.raw, kWpBodies, kWpBodiesN);
        const bool ok = i >= 0 && std::strcmp(kWpBodies[i].mesh, m.body) == 0;
        if (!ok) { std::printf("FAIL FindBody(\"%s\") -> %s, want %s\n", m.raw, i >= 0 ? kWpBodies[i].mesh : "none", m.body); }
        CHECK(ok);
        found += ok ? 1u : 0u;
    }
    CHECK(sizeof(kMetMeshes) / sizeof(kMetMeshes[0]) > 100);
    // spellings the logs have not shown yet, but the engine uses
    const char* const kSame[][2] = {
        { "WN_MACHETE_A_HQ.MSH", "wn_machete_a" }, { "data/meshes/weapons/wn_machete_a.msh", "wn_machete_a" },
        { "meshes\\wn_sickle_e_dm_b_hq.msh", "wn_sickle_e" }, { "wn_reed_knife_a", "wn_reed_knife_a" },
        { "wn_axe_a_dm_a.msh", "wn_axe_a" },
    };
    for (const auto& c : kSame) {
        const int i = FindBody(c[0], kWpBodies, kWpBodiesN);
        CHECK(i >= 0 && std::strcmp(kWpBodies[i].mesh, c[1]) == 0);
    }
    CHECK(FindBody(nullptr, kWpBodies, kWpBodiesN) == -1);
    CHECK(FindBody("", kWpBodies, kWpBodiesN) == -1);
    CHECK(FindBody(".msh", kWpBodies, kWpBodiesN) == -1);
    CHECK(FindBody("player_6_fpp.msh", kWpBodies, kWpBodiesN) == -1);
    CHECK(FindBody("wn_no_such_weapon_dm_b_hq.msh", kWpBodies, kWpBodiesN) == -1);
    std::printf("name join: %u of %u met spellings found\n", found, static_cast<unsigned>(sizeof(kMetMeshes) / sizeof(kMetMeshes[0])));
}

// P1: world <-> shaft. A rotated, translated Holder; a point placed at (s, radial) comes back as (s, radial); PartSegment spans
// the part; non-finite input is refused.
static void CheckWorldJoin()
{
    const float c = std::cos(0.7f), sn = std::sin(0.7f);
    const float m34[12] = { c, -sn, 0, 1.5f, sn, c, 0, -2.0f, 0, 0, 1, 0.25f };   // rotation about z, translation (1.5 -2 0.25)
    const float dir[3] = { 0.0f, 0.982236f, 0.187649f };                             // a bladeline shaft (not unit-exact)
    float o[3], d[3];
    CHECK(ShaftAxis(m34, dir, o, d));
    CHECK(std::fabs(d[0] * d[0] + d[1] * d[1] + d[2] * d[2] - 1.0f) < 1e-5f);
    float p[3];
    CHECK(ShaftPoint(m34, dir, 0.4f, p));
    // offset 0.07 m perpendicular to the shaft: the world z axis crossed with d
    float perp[3] = { -d[1], d[0], 0.0f };
    const float pl = std::sqrt(perp[0] * perp[0] + perp[1] * perp[1]);
    for (float& v : perp) { v /= pl; }
    const float w[3] = { p[0] + 0.07f * perp[0], p[1] + 0.07f * perp[1], p[2] + 0.07f * perp[2] };
    float s = 0, r = 0;
    CHECK(ShaftCoords(m34, dir, w, &s, &r));
    CHECK(std::fabs(s - 0.4f) < 1e-4f && std::fabs(r - 0.07f) < 1e-4f);
    float hS = 0, hR = 0;
    CHECK(ShaftCoords(m34, dir, o, &hS, &hR) && std::fabs(hS) < 1e-5f && hR < 1e-4f);
    Body b = Load("wn_machete_a");
    const int blade = EdgePart(b);
    float a[3], e[3];
    CHECK(PartSegment(b, blade, m34, dir, a, e));
    float sa = 0, sb = 0, ra = 0, rb = 0;
    CHECK(ShaftCoords(m34, dir, a, &sa, &ra) && ShaftCoords(m34, dir, e, &sb, &rb));
    CHECK(std::fabs(sa - b.p[blade].s0) < 1e-4f && std::fabs(sb - b.p[blade].s1) < 1e-4f);
    // a contact on the machete's edge, 2 cm out, is the blade
    float hit[3];
    CHECK(ShaftPoint(m34, dir, 0.45f, hit));
    for (int i = 0; i < 3; ++i) { hit[i] += 0.02f * perp[i]; }
    CHECK(ShaftCoords(m34, dir, hit, &s, &r) && PartAt(b, s, r) == blade);
    CHECK(!PartSegment(b, -1, m34, dir, a, e) && !PartSegment(b, b.n, m34, dir, a, e));
    float bad[12];
    for (int i = 0; i < 12; ++i) { bad[i] = m34[i]; }
    bad[5] = std::nanf("");
    CHECK(!ShaftCoords(bad, dir, w, &s, &r) && !ShaftPoint(bad, dir, 0.1f, p));
    const float zero[3] = { 0, 0, 0 };
    CHECK(!ShaftPoint(m34, zero, 0.1f, p));
    CHECK(!ShaftCoords(m34, dir, w, nullptr, &r));
}

int main()
{
    CheckSourceHash();
    CheckNameJoin();
    CheckWorldJoin();
    // ---- the table itself ----
    CHECK(kWpBodiesN > 200);
    CHECK(kWpItemsN > 900);
    CHECK(std::strcmp(kWpMaterials[kMatSteelMild].name, "steel_mild") == 0);
    for (unsigned i = 0; i < kWpBodiesN; ++i) {
        const BodyRow& r = kWpBodies[i];
        Body b;
        const bool ok = FromRow(r, kWpParts, kWpPartsN, b);
        CHECK(ok);
        CHECK(r.mass > 0.005f && r.mass < 12.0f);
        CHECK(r.tip > r.butt);
        CHECK(std::fabs(b.mass - r.mass) < 0.01f * r.mass + 1e-4f);      // the parts add up to the body
        CHECK(r.comS > r.butt - 0.01f && r.comS < r.tip + 0.01f);         // the balance point is on the weapon
        CHECK(r.iCom > 0.0f);
        for (int k = 0; k < b.n; ++k) {
            const Part& q = b.p[k];
            CHECK(q.s1 > q.s0);
            CHECK(q.mass >= 0.0f);
            CHECK(q.mat >= 0 && static_cast<unsigned>(q.mat) < kWpMaterialsN);
            CHECK(q.edge == kEdgeNone || q.sharp > 0.0f);
        }
        if (r.cls == kClsMelee) { CHECK(GripPart(b) >= 0); CHECK(StrikePart(b) >= 0); }
    }
    for (unsigned i = 0; i < kWpItemsN; ++i) { CHECK(kWpItems[i].body >= 0 && static_cast<unsigned>(kWpItems[i].body) < kWpBodiesN); }

    // ---- Jay's examples: "a wood hilt that has a metal sickle edge", "a rubber handle wrapped around a metal machete" ----
    {
        Body s = Load("wn_sickle_a");
        const int g = FindPart(s, kGrip), bl = FindPart(s, kBlade);
        CHECK(std::strcmp(MatName(s, g), "wood_hard") == 0);
        CHECK(std::strcmp(MatName(s, bl), "steel_blade") == 0);
        CHECK(bl >= 0 && s.p[bl].edge == kEdgeInner);   // a sickle cuts with its inside curve
        Body m = Load("wn_machete_a");
        CHECK(std::strcmp(MatName(m, FindPart(m, kGrip)), "rubber") == 0);
        CHECK(std::strcmp(MatName(m, FindPart(m, kBlade)), "steel_blade") == 0);
        // an axe: blunt wood handle, a sharp bit, a blunt poll
        Body a = Load("wn_axe_a");
        const int head = FindPart(a, kHead), poll = FindPart(a, kPoll);
        CHECK(head >= 0 && a.p[head].edge != kEdgeNone);
        CHECK(poll >= 0 && a.p[poll].edge == kEdgeNone && (a.p[poll].flags & kF_face));
        CHECK(a.p[FindPart(a, kGrip)].edge == kEdgeNone);
    }

    // ---- lookups ----
    CHECK(FindBody("wn_axe_a_dm_b", kWpBodies, kWpBodiesN) == FindBody("wn_axe_a", kWpBodies, kWpBodiesN));   // damaged mesh
    CHECK(FindBody("not_a_weapon", kWpBodies, kWpBodiesN) < 0);
    CHECK(FindBody(nullptr, kWpBodies, kWpBodiesN) < 0);
    {
        // rarity is not physics: every machete A item shares one body
        const int a1 = FindItem("Melee_MacheteAGen", kWpItems, kWpItemsN);
        CHECK(a1 >= 0);
        CHECK(a1 >= 0 && kWpItems[a1].body == FindBody("wn_machete_a", kWpBodies, kWpBodiesN));
    }

    // ---- mass, balance, effective mass ----
    {
        Body h = Load("wn_hammer_big_a");
        CHECK(h.comS > 0.4f * h.tip);   // a sledge is head-heavy
        const float headHit = EffectiveMass(h, 0.0f, h.p[FindPart(h, kHead)].s0 + 0.03f, 0.0f);
        const float buttHit = EffectiveMass(h, 0.0f, h.butt + 0.02f, 0.0f);
        CHECK(headHit > 2.0f * buttHit);            // the head hits with far more of the mass than the butt end
        CHECK(headHit <= h.mass + 1e-4f);
        CHECK(std::fabs(EffectiveMass(h, 0.0f, h.comS, 0.0f) - h.mass) < 1e-3f);   // at the balance point: all of it
        CHECK(EffectiveMass(h, 0.0f, h.butt + 0.02f, 0.0f, 3.0f) > buttHit);     // an arm behind the grip adds to a blow near it
        Body m = Load("wn_machete_a");
        CHECK(EffectiveMass(m, 0.0f, m.tip, 0.0f) < 0.6f * m.mass);              // a machete tip is light
        // choking up (the hand near the head) lowers the inertia the arm has to swing
        CHECK(InertiaAbout(h, 0.5f) < InertiaAbout(h, -0.1f));
        Body k = Load("wn_short_knife_c");
        CHECK(k.mass < 0.4f && h.mass > 3.0f);
    }

    // ---- the part at a contact ----
    {
        Body a = Load("wn_axe_a");
        const int head = FindPart(a, kHead);
        CHECK(PartAt(a, a.tip - 0.03f, a.p[head].reach * 0.8f) == head);   // out at the bit
        CHECK(a.p[PartAt(a, 0.0f, 0.0f)].role == kGrip);                     // at the hand
        CHECK(PartAt(a, a.tip + 0.5f, 0.0f) >= 0);                            // beyond the weapon: the nearest part
    }

    // ---- edges wear: dull or sharp ----
    {
        Body m = Load("wn_machete_a");
        const int bl = FindPart(m, kBlade);
        const float kNew = Keenness(m, bl, kWpMaterials, kWpMaterialsN, 1.0f), kWorn = Keenness(m, bl, kWpMaterials, kWpMaterialsN, 0.2f);
        CHECK(kNew > kCutMin && kWorn < kNew);
        Contact c = ContactAt(m, bl, kWpMaterials, kWpMaterialsN, 1.0f, true, false);
        CHECK(c.mode == kModeCut && c.surface == 17);
        Contact d = ContactAt(m, bl, kWpMaterials, kWpMaterialsN, 0.0f, true, false);
        CHECK(d.mode == kModeBlunt);                     // a ruined edge strikes as a bar
        Contact p = ContactAt(m, bl, kWpMaterials, kWpMaterialsN, 1.0f, false, true);
        CHECK(p.mode == kModePierce);                    // the tip leads
        Contact f = ContactAt(m, bl, kWpMaterials, kWpMaterialsN, 1.0f, false, false);
        CHECK(f.mode == kModeBlunt);                     // the flat of the blade
        // a hardened blade keeps its edge better than a soft one at the same condition
        Body s = Load("wn_showel_a");
        const int sp = FindPart(s, kPlate);
        CHECK(sp >= 0 && Keenness(s, sp, kWpMaterials, kWpMaterialsN, 0.5f) < Keenness(m, bl, kWpMaterials, kWpMaterialsN, 0.5f));
        // a saw tears
        Body w = Load("wn_hand_saw_a");
        CHECK(ContactAt(w, FindPart(w, kBlade), kWpMaterials, kWpMaterialsN, 1.0f, true, false).mode == kModeTear);
    }

    // ---- grab anywhere ----
    {
        Body m = Load("wn_machete_a");
        Grab g = GrabAt(m, 0.0f, kWpMaterials, kWpMaterialsN, 1.0f);
        CHECK(g.allowed && g.natural && !g.cuts && g.friction > 0.8f);   // the rubber handle
        Grab b = GrabAt(m, 0.4f, kWpMaterials, kWpMaterialsN, 1.0f);
        CHECK(b.allowed && !b.natural && b.cuts && b.friction < 0.5f);   // the blade: slippery and it cuts
        Body a = Load("wn_axe_a");
        Grab h = GrabAt(a, 0.4f, kWpMaterials, kWpMaterialsN, 1.0f);
        CHECK(h.allowed && !h.cuts && a.p[h.part].role == kHaft);        // choke up on the haft
        Grab t = GrabAt(a, a.tip - 0.03f, kWpMaterials, kWpMaterialsN, 1.0f);
        CHECK(t.allowed && a.p[t.part].role == kPoll);                   // hold the head by its poll (the narrowest part there)
    }

    // ---- attachments extend the body ----
    {
        const int bpi = FindBlueprint("Craftplan_BleedMelee", kWpBlueprints, kWpBlueprintsN);   // scrap + nails + razor blade
        CHECK(bpi >= 0);
        if (bpi >= 0) {
            Body b = Load("wn_baseballbat_b");
            const float m0 = b.mass, c0 = b.comS;
            const int n0 = b.n;
            const int added = ApplyBlueprint(b, kWpBlueprints[bpi], kWpAttach, kWpAttachN);
            CHECK(added == kWpBlueprints[bpi].nComp);
            CHECK(b.n == n0 + added);
            CHECK(b.mass > m0 && b.comS > c0);                // heavier at the striking end
            CHECK(b.elemental == kElBleeding);
            // the nails stick out past the barrel and pierce
            int nails = -1;
            for (int i = 0; i < b.n; ++i) { if (b.p[i].attached && b.p[i].role == kSpike) { nails = i; } }
            CHECK(nails >= 0);
            if (nails >= 0) {
                const int barrel = FindPart(b, kBarrel);
                CHECK(b.p[nails].reach > b.p[barrel].reach);
                CHECK(PartAt(b, b.tip - 0.05f, b.p[nails].reach - 0.005f) == nails);
                CHECK(ContactAt(b, nails, kWpMaterials, kWpMaterialsN, 1.0f, false, true).mode == kModePierce);
            }
        }
        const int el = FindBlueprint("Craftplan_ElectricMelee", kWpBlueprints, kWpBlueprintsN);   // battery above the grip
        CHECK(el >= 0);
        if (el >= 0) {
            Body m = Load("wn_machete_a");
            const float c0 = m.comS;
            ApplyBlueprint(m, kWpBlueprints[el], kWpAttach, kWpAttachN);
            CHECK(m.elemental == kElShock);
            CHECK(m.comS < c0 + 0.02f);                          // most of the added mass sits near the hand
        }
    }

    // ---- slot upgrades (rarity = how many) ----
    {
        const int dam = FindUpgrade("Craft_Upgrade_Dam", kWpUpgrades, kWpUpgradesN);
        const int dur = FindUpgrade("Craft_Upgrade_DurL2", kWpUpgrades, kWpUpgradesN);
        const int bal = FindUpgrade("Craft_Upgrade_Bal", kWpUpgrades, kWpUpgradesN);
        CHECK(dam >= 0 && dur >= 0 && bal >= 0);
        if (dam >= 0 && dur >= 0 && bal >= 0) {
            Body m = Load("wn_machete_a");
            const int bl = FindPart(m, kBlade);
            const float s0 = m.p[bl].sharp, kHalf0 = Keenness(m, bl, kWpMaterials, kWpMaterialsN, 0.5f);
            ApplyUpgrade(m, kWpUpgrades[dam]);
            CHECK(m.p[bl].sharp > s0 && m.upgDam == 1);
            ApplyUpgrade(m, kWpUpgrades[dam]);                  // a second Dam L1 -> L2
            CHECK(m.upgDam == 2);
            ApplyUpgrade(m, kWpUpgrades[dur]);
            CHECK(m.upgDur == 2 && Keenness(m, bl, kWpMaterials, kWpMaterialsN, 0.5f) > kHalf0);   // holds its edge longer
            const float c0 = m.comS;
            const float i0 = InertiaAbout(m, 0.0f) / m.mass;
            ApplyUpgrade(m, kWpUpgrades[bal]);
            CHECK(m.upgBal == 1 && m.comS < c0);                // balanced toward the hand
            CHECK(InertiaAbout(m, 0.0f) / m.mass < i0);
            CHECK(GrabAt(m, 0.0f, kWpMaterials, kWpMaterialsN, 1.0f).friction >= 0.95f);
            Body h = Load("wn_hammer_big_a");
            const float hm = h.mass;
            ApplyUpgrade(h, kWpUpgrades[dam]);
            CHECK(h.mass > hm);                                 // a blunt head gets weighted instead of honed
        }
    }

    std::printf("weaponphys_logic_test: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
