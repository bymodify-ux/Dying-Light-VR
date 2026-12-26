// physbody_logic_test.cpp - P1: the physics adapter over the WEAPONS and PROPS inventories, against the real generated tables.
#include <cmath>
#include <cstdio>
#include <cstring>
#include "../ovr2xr/physbody_logic.h"
#include "../ovr2xr/weaponphys_table.inc"
#include "../ovr2xr/propphys_table.inc"

using namespace physbody;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool Near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) <= e; }
#define N(a) static_cast<unsigned>(sizeof(a) / sizeof((a)[0]))

int main()
{
    const WeaponTables wt = { kWpBodies, N(kWpBodies), kWpParts, N(kWpParts), kWpMaterials, N(kWpMaterials) };
    const pp::Table pt = { kPpMaterials, static_cast<int>(N(kPpMaterials)), kPpParts, static_cast<int>(N(kPpParts)), kPpFamilies,
                           static_cast<int>(N(kPpFamilies)), kPpTokens, static_cast<int>(N(kPpTokens)), kPpPresets,
                           static_cast<int>(N(kPpPresets)), kPpMeshes, static_cast<int>(N(kPpMeshes)) };
    const float up[3] = { 0.0f, 1.0f, 0.0f };   // the shaft along the Holder's y (as bladeline's rows give it)

    // ---- the join: 28d / 29's box-guessed weapons get the catalogue's real mass ----
    {
        wp::Body b;
        CHECK(WeaponBody(wt, "wn_reed_knife_a", b));                 // 28d: box guess 6.55 kg
        CHECK(Near(b.mass, 0.45f, 0.01f) && b.n == 3);
        CHECK(WeaponBody(wt, "wn_short_axe_a", b) && Near(b.mass, 0.7f, 0.01f));
        CHECK(WeaponBody(wt, "wn_machete_a", b) && Near(b.mass, 0.55f, 0.01f));
        CHECK(WeaponBody(wt, "wn_machete_a_dm_b", b));                 // a damaged variant -> its base body
        CHECK(!WeaponBody(wt, "wn_no_such_weapon", b) && !WeaponBody(wt, nullptr, b));
        physdmg::Profile pr;
        WeaponBody(wt, "wn_reed_knife_a", b);
        MassToProfile(b, pr);
        CHECK(pr.massSrc == physdmg::kMassCatalogue && Near(pr.mass, b.mass) && pr.iOrigin >= b.iCom);
        CHECK(std::strcmp(physdmg::MassSrcName(pr.massSrc), "catalogue") == 0);
    }

    // ---- the blade boxes: a THICK hit box on the reed knife's blade is a plate (28d: "0 edges") ----
    {
        wp::Body b;
        WeaponBody(wt, "wn_reed_knife_a", b);
        const physdmg::Box boxes[2] = {
            { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.1f, 0.0f }, { 0.015f, 0.0f, 0.0f }, 0.015f },    // the grip
            { { 0.02f, 0.25f, 0.0f }, { 0.0f, 0.14f, 0.0f }, { 0.03f, 0.0f, 0.0f }, 0.02f },   // the blade, 40 mm thick as a hit volume
        };
        bool blade[2] = {};
        CHECK(BladeBoxes(b, up, boxes, 2, blade) == 1 && !blade[0] && blade[1]);
        physdmg::Profile before, after;
        physdmg::BuildProfile(up, 0.51f, boxes, 2, true, before);
        physdmg::BuildProfile(up, 0.51f, boxes, 2, true, after, blade);
        int eb = 0, ea = 0;
        for (int i = 0; i < before.n; ++i) { eb += before.f[i].type == physdmg::kEdge; }
        for (int i = 0; i < after.n; ++i) { ea += after.f[i].type == physdmg::kEdge; }
        CHECK(eb == 0 && ea == 2);
    }

    // ---- the contact: part, material, mode, effective mass ----
    {
        wp::Body b;
        WeaponBody(wt, "wn_short_axe_a", b);
        const float bit[3] = { 0.12f, 0.40f, 0.0f };   // out on the bit
        const WeaponHit cut = WeaponContact(b, wt, up, bit, 0.0f, physdmg::kEdge, 0.95f, 1.0f, 1.0f);
        CHECK(cut.part >= 0 && std::strstr(cut.partName, "bit") && cut.mode == wp::kModeCut && cut.type == physdmg::kEdge);
        CHECK(cut.keen >= wp::kCutMin && std::strcmp(cut.mat, "steel_tool") == 0 && cut.surface == 17);
        CHECK(Near(cut.s, 0.40f) && Near(cut.radial, 0.12f));
        CHECK(cut.mEff > 1.0f && cut.mEff < 1.0f + b.mass);            // the arm + part of the axe
        // the flat of the bit (not square-on): blunt
        const WeaponHit flat = WeaponContact(b, wt, up, bit, 0.0f, physdmg::kEdge, 0.3f, 1.0f, 1.0f);
        CHECK(flat.mode == wp::kModeBlunt && flat.type == physdmg::kBlunt);
        // a worn-out edge no longer cuts (Jay: "dull or sharp")
        const WeaponHit dull = WeaponContact(b, wt, up, bit, 0.0f, physdmg::kEdge, 0.95f, 1.0f, 0.01f);
        CHECK(dull.mode == wp::kModeBlunt && dull.keen < wp::kCutMin);
        // the haft: a blunt bar, little of the head's mass behind it near the grip
        const float haft[3] = { 0.0f, 0.2f, 0.0f };
        const WeaponHit h = WeaponContact(b, wt, up, haft, 0.0f, physdmg::kBlunt, 1.0f, 0.0f, 1.0f);
        CHECK(std::strcmp(h.partName, "haft") == 0 && h.mode == wp::kModeBlunt);
        // the reed knife's hooked end pierces with its point
        WeaponBody(wt, "wn_reed_knife_a", b);
        const float hook[3] = { 0.0f, 0.45f, 0.0f };
        const WeaponHit pk = WeaponContact(b, wt, up, hook, 0.0f, physdmg::kPoint, 0.9f, 1.0f, 1.0f);
        CHECK(pk.mode == wp::kModePierce && pk.type == physdmg::kPoint);
        CHECK(ModeToFeat(wp::kModeTear) == physdmg::kEdge && ModeToFeat(wp::kModeBlunt) == physdmg::kBlunt);
    }

    // ---- rescoring: the catalogue's mode and mass replace the box guess's ----
    {
        physdmg::Strike s;
        s.speed = 8.0f; s.into = 8.0f; s.align = 1.0f; s.mEff = 3.0f; s.type = physdmg::kBlunt;
        physdmg::StrikeCfg c;
        physdmg::Score(s, c);
        const float boxDamage = s.damage;
        physdmg::Rescore(s, physdmg::kEdge, 1.15f, c);
        CHECK(Near(s.energy, 36.8f, 0.01f) && Near(s.damage, physdmg::RefPhysical(c), 0.1f));   // the P0 reference hit exactly
        CHECK(boxDamage > s.damage);
        physdmg::Rescore(s, physdmg::kBlunt, NAN, c);   // a bad mass keeps the old one
        CHECK(Near(s.mEff, 1.15f));
        s.speed = 1.0f; physdmg::Rescore(s, physdmg::kEdge, 1.15f, c);
        CHECK(s.damage == 0.0f);                         // under minSpeed
    }

    // ---- props: the family, the real mass, the part at a point ----
    {
        const float mn[3] = { -0.2f, 0.0f, -0.1f }, mx[3] = { 0.2f, 0.2f, 0.1f };   // 40 x 20 x 20 cm
        const float centre[3] = { 0.0f, 0.1f, 0.0f };
        const PropPart cb = PropPartAt(pt, "cinder_block_a.msh", mn, mx, centre);
        CHECK(cb.family >= 0 && std::strcmp(cb.family_, "block_cmu") == 0 && cb.kg > 10.0f && cb.kg < 25.0f);
        CHECK(cb.part >= 0);
        const PropPart none = PropPartAt(pt, "zz_nothing_like_it", mn, mx, centre);
        CHECK(none.family < 0 && none.part < 0);
    }

    std::printf("physbody_logic: %d/%d checks passed\n", g_n - g_fail, g_n);
    return g_fail ? 1 : 0;
}
