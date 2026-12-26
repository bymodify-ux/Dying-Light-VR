// propphys_logic_test.cpp - the physical prop inventory (propphys_logic.h over the generated propphys_table.inc).
#include <cstdio>
#include <cmath>
#include <cstring>
#include "../ovr2xr/propphys_logic.h"
#include "../ovr2xr/propphys_table.inc"

using namespace dlvr::propphys;

static int g_checks = 0, g_fail = 0;
#define CHECK(x) do { ++g_checks; if (!(x)) { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)
static bool Near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) <= e; }
#define N(a) static_cast<int>(sizeof(a) / sizeof((a)[0]))

static const Table T = { kPpMaterials, N(kPpMaterials), kPpParts, N(kPpParts), kPpFamilies, N(kPpFamilies), kPpTokens, N(kPpTokens),
                         kPpPresets, N(kPpPresets), kPpMeshes, N(kPpMeshes), kPpNeverClasses, N(kPpNeverClasses), kPpNeverWords,
                         N(kPpNeverWords), kPpKeepEngineClasses, N(kPpKeepEngineClasses), kPpBlasts, N(kPpBlasts), kPpThrownClasses,
                         N(kPpThrownClasses), kPpDynObjs, N(kPpDynObjs), kPpLootClasses, N(kPpLootClasses), kPpClassPins, N(kPpClassPins) };

static const char* FamOf(const char* mesh)
{
    const Lookup l = Find(T, mesh);
    return l.family >= 0 ? T.fam[l.family].key : "";
}
static int MatIdx(const char* n)
{
    for (int i = 0; i < T.nMat; ++i) { if (!std::strcmp(T.mat[i].name, n)) { return i; } }
    return -1;
}

int main()
{
    // ---- the table is well formed ----
    for (int i = 1; i < T.nMesh; ++i) { CHECK(std::strcmp(T.mesh[i - 1].mesh, T.mesh[i].mesh) < 0); }   // sorted, no duplicates
    for (int i = 0; i < T.nMesh; ++i) {
        CHECK(T.mesh[i].family >= -1 && T.mesh[i].family < T.nFam);
        CHECK(T.mesh[i].preset >= -1 && T.mesh[i].preset < T.nPreset);
    }
    for (int f = 0; f < T.nFam; ++f) {
        const FamilyRow& r = T.fam[f];
        CHECK(r.kg > 0.0f && r.kg <= 2000.0f);
        CHECK(r.partN >= 1 && r.part0 >= 0 && r.part0 + r.partN <= T.nPart);
        CHECK(r.cls >= 0 && r.cls <= 5 && r.confidence >= 0 && r.confidence <= 2);
        CHECK(r.contentsKg >= 0.0f && r.contentsKg < r.kg + 1e-3f);
        CHECK(r.contentsMat >= -1 && r.contentsMat < T.nMat);
        float share = 0.0f;
        for (int k = 0; k < 3; ++k) { CHECK(r.com[k] >= 0.0f && r.com[k] <= 1.0f); }
        for (int p = r.part0; p < r.part0 + r.partN; ++p) {
            share += T.part[p].share;
            CHECK(T.part[p].mat >= 0 && T.part[p].mat < T.nMat);
            for (int k = 0; k < 3; ++k) { CHECK(T.part[p].mn[k] <= T.part[p].mx[k]); }
        }
        CHECK(Near(share, 1.0f, 2e-3f));
    }
    for (int i = 0; i < T.nTok; ++i) { CHECK(T.tok[i].family >= 0 && T.tok[i].family < T.nFam); }
    // the shared materials keep the weapons list's numbers
    CHECK(MatIdx("steel_mild") == 1 && Near(T.mat[1].density, 7850.0f) && Near(T.mat[1].hardness, 0.55f));
    CHECK(MatIdx("glass") >= 0 && T.mat[MatIdx("glass")].brittle == 1);
    CHECK(MatIdx("cardboard") >= 0 && MatIdx("gas_pressurised") >= 0 && MatIdx("liquid_water") >= 0);

    // ---- names ----
    char n[64];
    CHECK(NormMesh("Data/Meshes/Crate_B.MSH", n, sizeof(n)) && !std::strcmp(n, "crate_b"));
    CHECK(NormMesh("barrel_a.msh.msh", n, sizeof(n)) && !std::strcmp(n, "barrel_a"));
    CHECK(!NormMesh("", n, sizeof(n)) && !NormMesh(".msh", n, sizeof(n)));
    CHECK(!NormMesh("a_very_long_mesh_name", n, 8));

    // ---- lookup: exact rows and tokens, the most specific first ----
    CHECK(!std::strcmp(FamOf("crate_b.msh"), "crate_wood"));
    CHECK(!std::strcmp(FamOf("crate_destr_a.msh"), "crate_wood_destructible"));
    CHECK(!std::strcmp(FamOf("carton_box_e.msh"), "box_cardboard"));
    CHECK(!std::strcmp(FamOf("barrel_a.msh"), "drum_steel_empty"));
    CHECK(!std::strcmp(FamOf("barrel_toxic_a.msh"), "drum_hdpe_empty"));
    CHECK(!std::strcmp(FamOf("barrel_plastic_a.msh"), "drum_hdpe_empty"));
    {   // F2: the white barrel is plastic (surface 0x0D, test 40) and weighs a real HDPE drum whatever its drawn size; barrel_bb is a wooden barrel (c4)
        CHECK(!std::strcmp(FamOf("barrel_b.msh"), "drum_hdpe_empty") && !std::strcmp(FamOf("barrel_bb.msh"), "drum_wood_empty"));
        const float mn[3] = { -0.435f, 0.0f, -0.43f }, mx[3] = { 0.435f, 1.25f, 0.43f };
        const Lookup l = Find(T, "barrel_b.msh");
        CHECK(std::fabs(KgFor(T.fam[l.family], mn, mx) - 10.5f) < 0.01f);
    }
    CHECK(!std::strcmp(FamOf("road_sign_noleftturn.msh"), "road_sign_post"));
    CHECK(!std::strcmp(FamOf("traffic_cone_a.msh"), "traffic_cone"));
    CHECK(!std::strcmp(FamOf("chair_folding_a.msh"), "chair_folding"));
    CHECK(!std::strcmp(FamOf("tv_lcd_a.msh"), "tv_flat"));
    CHECK(!std::strcmp(FamOf("garbage_can_a.msh"), "bin_street"));
    CHECK(!std::strcmp(FamOf("pot_flower_a.msh"), "plant_pot"));
    // a name the generator never saw: tokens
    {
        const Lookup l = Find(T, "zz_new_propane_tank_c.msh");
        CHECK(l.mesh < 0 && l.byTokens && !std::strcmp(T.fam[l.family].key, "propane_20lb_full"));
    }
    CHECK(Find(T, "zz_nothing_known_here.msh").family < 0);
    CHECK(Find(T, nullptr).family < 0);

    // ---- real numbers ----
    const int propane = Find(T, "propane_tank_a.msh").family;
    CHECK(propane >= 0);
    if (propane >= 0) {
        const FamilyRow& f = T.fam[propane];
        const float mn[3] = { -0.155f, 0.0f, -0.155f }, mx[3] = { 0.155f, 0.46f, 0.155f };
        const float kg = KgFor(f, mn, mx);
        CHECK(kg > 14.0f && kg < 20.0f);                       // 20 lb cylinder, full: ~17 kg
        CHECK(f.contentsKg > 7.0f && f.contentsKg < 9.5f);     // 8 kg of propane
        float c[3];
        ComOffset(f, mn, mx, c);
        CHECK(c[1] < -0.03f && Near(c[0], 0.0f) && Near(c[2], 0.0f));   // the liquid sits low
        CHECK(HoldFor(f, kg) == ::propcat::Hold::OneHand);
        CHECK(::propcat::ThrowSpeedCap(kg) < 4.5f);              // a lob, never across the map
        // the collar is a handle: a hand near the top finds it
        const float p[3] = { 0.0f, 0.50f, 0.0f };
        float at[3];
        const int h = HandleNear(T, f, mn, mx, p, 0.10f, at);
        CHECK(h >= 0 && (T.part[h].flags & kPF_handle) && at[1] <= 0.46f + 1e-4f);
        // the hand at the bottom is 0.4 m from the collar: none in reach
        const float q[3] = { 0.0f, 0.0f, 0.0f };
        CHECK(HandleNear(T, f, mn, mx, q, 0.10f, at) < 0);
    }
    const int drum = Find(T, "barrel_a.msh").family;
    CHECK(drum >= 0);
    if (drum >= 0) {
        const FamilyRow& f = T.fam[drum];
        const float mn[3] = { -0.29f, 0.0f, -0.29f }, mx[3] = { 0.29f, 0.88f, 0.29f };
        const float kg = KgFor(f, mn, mx);
        CHECK(kg > 17.0f && kg < 25.0f && f.rollAxis == 2 && (f.flags & kPF_rolls));
        // a point on the wall is the shell, a point at the bottom is the base
        const float wall[3] = { 0.29f, 0.44f, 0.0f }, bottom[3] = { 0.0f, 0.01f, 0.0f };
        const int pw = PartAt(T, f, mn, mx, wall), pb = PartAt(T, f, mn, mx, bottom);
        CHECK(pw >= 0 && !std::strcmp(T.part[pw].name, "drum wall (rolling hoops)"));
        CHECK(pb >= 0 && T.part[pb].role == 2);   // base
    }
    const int toxic = Find(T, "barrel_toxic_a.msh").family;
    {   // Jay 2026-12-15: every barrel is an empty one (20 kg however big it is drawn) but the red explosive one, which is full
        const float mn[3] = { -0.445f, 0.0f, -0.445f }, mx[3] = { 0.445f, 1.29f, 0.445f };
        CHECK(toxic >= 0 && Near(KgFor(T.fam[toxic], mn, mx), 10.5f) && drum >= 0 && Near(KgFor(T.fam[drum], mn, mx), 20.0f));
        Lookup red = Find(T, "barrel_a.msh"), plain = red, gas = Find(T, "gas_cylinder_b_ho.msh");
        ApplyClassPin(T, "Barrel_A.msh", "ExplodingObject", red);
        ApplyClassPin(T, "barrel_a.msh", "PhysicsObject", plain);
        ApplyClassPin(T, "gas_cylinder_b_ho.msh", "ExplodingObject", gas);
        CHECK(red.classPinned && !std::strcmp(T.fam[red.family].key, "drum_explosive") && WritesRealMass(T, red, "ExplodingObject"));
        CHECK(Near(KgFor(T.fam[red.family], mn, mx), 120.0f) && HoldFor(T.fam[red.family], 120.0f) == ::propcat::Hold::PushOnly);
        CHECK(!plain.classPinned && plain.family == drum && !gas.classPinned && !WritesRealMass(T, gas, "ExplodingObject"));
    }
    const int cmu = Find(T, "cinder_block_a.msh").family;
    CHECK(cmu >= 0 && T.fam[cmu].confidence == 0);
    if (cmu >= 0) {
        const float mn[3] = { 0, 0, 0 }, mx[3] = { 0.194f, 0.194f, 0.397f };
        CHECK(Near(KgFor(T.fam[cmu], mn, mx), 16.0f, 0.5f));
    }
    // toppling: a sign on its post tips at a few degrees, a cinder block lying flat hardly at all
    const int sign = Find(T, "road_sign_noleftturn.msh").family;
    if (sign >= 0 && cmu >= 0) {
        const float smn[3] = { -0.38f, 0.0f, -0.05f }, smx[3] = { 0.38f, 3.0f, 0.05f };
        const float bmn[3] = { 0, 0, 0 }, bmx[3] = { 0.397f, 0.194f, 0.194f };
        CHECK(TipAngleRad(T.fam[sign], smn, smx, 2) < 0.05f);
        CHECK(TipAngleRad(T.fam[cmu], bmn, bmx, 0) > 0.7f);
    }
    // the CRT is front-heavy
    const int crt = Find(T, "tv_old.msh").family;
    CHECK(crt >= 0 && T.fam[crt].com[2] > 0.55f);
    // fixed things never move; a wall-mounted electrical box is fixed
    const int ebox = Find(T, "circuit_box_a.msh").family;
    CHECK(ebox >= 0 && !Movable(T.fam[ebox]));
    if (ebox >= 0) { CHECK(!WritesRealMass(T.fam[ebox])); }
    // keep_engine_mass (plan P0.3): a flagged family keeps the game's mass; the barrel family is not flagged today
    {
        FamilyRow f = T.fam[drum >= 0 ? drum : 0];
        CHECK(WritesRealMass(f));
        f.flags |= kPF_keep_engine_mass;
        CHECK(!WritesRealMass(f) && Movable(f));
    }
    // hazard parts cut a bare hand: planks with nails
    const int planks = Find(T, "ot_planks_deco_a.msh").family;
    CHECK(planks >= 0);
    if (planks >= 0) {
        bool cut = false;
        for (int p = T.fam[planks].part0; p < T.fam[planks].part0 + T.fam[planks].partN; ++p) { cut = cut || PartCutsHand(T.part[p]); }
        CHECK(cut);
    }

    // ---- test 29's fixes ----
    {   // 1. a smashed crate's pieces are pieces: the family is the crate's, the engine keeps its mass
        const Lookup l = Find(T, "crate_destr_a#05.msh");
        CHECK(l.piece && l.family >= 0 && !WritesRealMass(T, l, "ChunkObject"));
        const Lookup w = Find(T, "crate_destr_a.msh");
        CHECK(!w.piece && WritesRealMass(T, w, "DestroyablePhysicsObject"));
    }
    {   // 2. the gas cylinder is the game's carriable explosive: engine mass kept by class and by its family's flag
        const Lookup l = Find(T, "gas_cylinder_b_ho.msh");
        CHECK(l.family >= 0 && !std::strcmp(T.fam[l.family].key, "gas_cylinder_game"));
        CHECK(!WritesRealMass(T, l, "ExplodingObject") && !WritesRealMass(T, l, "PhysicsObject"));
        CHECK(KeepsEngineMass(T, "ExplodingObject") && !KeepsEngineMass(T, "PhysicsObject"));
        const Lookup b = Find(T, "barrel_a.msh");   // an ordinary barrel is still written
        CHECK(WritesRealMass(T, b, "PhysicsObject") && !WritesRealMass(T, b, "ExplodingObject"));
    }
    {   // 4. the unlisted three; doors are never props
        CHECK(!std::strcmp(FamOf("carafe_a.msh"), "carafe"));
        CHECK(!std::strcmp(FamOf("globe_a.msh"), "globe"));
        CHECK(!std::strcmp(FamOf("hoker_a.msh"), "hookah"));
        CHECK(NeverProp(T, "DoorDI", "anim_slums_door_d_2.msh"));
        CHECK(NeverProp(T, "DestroyablePhysicsObject", "ot_door_dest_a.msh"));
        CHECK(!NeverProp(T, "PhysicsObject", "crate_a.msh") && !NeverProp(T, "PhysicsObject", "outdoor_bench_a.msh"));
        CHECK(Find(T, "hoker_a.msh").family >= 0 && T.fam[Find(T, "hoker_a.msh").family].kg < 5.0f);
    }

    {   // the red barrel's blast (the game's ExplosiveBarrel: 8 m, x1.5) wakes a crate 2 m away and nothing past 8 m
        const int red = Find(T, "tntbarrel_a.msh").family;
        const BlastRow* b = red >= 0 ? BlastOf(T, red) : nullptr;
        CHECK(b && Near(b->rangeM, 8.0f) && Near(b->ratio, 1.5f));
        if (b) {
            CHECK(Near(BlastWakeImpulse(*b, 2.0f), 101.25f, 0.1f));
            CHECK(BlastWakeImpulse(*b, 2.0f) > BlastWakeImpulse(*b, 5.0f) && BlastWakeImpulse(*b, 5.0f) > 4.0f);   // over heavy_wake_momentum
            CHECK(BlastWakeImpulse(*b, 8.0f) == 0.0f && BlastWakeImpulse(*b, 20.0f) == 0.0f);
        }
        CHECK(BlastOf(T, Find(T, "crate_a.msh").family) == nullptr);
        {   // c4: the small keg is an empty wooden one, light, and no bomb
            const int keg = Find(T, "barrel_small_ho.msh").family;
            CHECK(keg >= 0 && keg != red && !std::strcmp(T.fam[keg].key, "keg_wood_empty") && T.fam[keg].kg < 8.0f && BlastOf(T, keg) == nullptr);
        }
        CHECK(Near(kPpBlastDefault.rangeM, 5.0f) && kPpBlastDefault.family == -1);
    }

    // ==== P1: the frozen API ====
    CHECK(kPropPhysApi == 1);
    CHECK(N(kPpRoleNames) == kRoleCount);
    for (int r = 0; r < N(kPpRoleNames) && r < kRoleCount; ++r) { CHECK(!std::strcmp(kPpRoleNames[r], RoleName(r))); }
    {
        static const char* const flagNames[] = { "handle", "pierceable", "hazard", "breakable", "flammable", "explosive", "leaks",
                                                 "conductive", "rolls", "stackable", "sharp", "keep_engine_mass" };
        CHECK(N(kPpFlagNames) == N(flagNames));
        for (int i = 0; i < N(kPpFlagNames) && i < N(flagNames); ++i) { CHECK(!std::strcmp(kPpFlagNames[i], flagNames[i])); }
        CHECK(kPF_keep_engine_mass == (1u << 11) && kPF_handle == 1u);
    }
    {   // inertia: a one-part family is a solid box - m (b^2 + c^2) / 12 about each axis
        const int cmuF = Find(T, "cinder_block_a.msh").family;
        CHECK(cmuF >= 0 && T.fam[cmuF].partN == 1);
        if (cmuF >= 0) {
            const float mn[3] = { 0, 0, 0 }, mx[3] = { 0.4f, 0.2f, 0.2f };
            float I[3];
            InertiaLocal(T, &T.fam[cmuF], 16.0f, mn, mx, I);
            CHECK(Near(I[0], 16.0f * (0.04f + 0.04f) / 12.0f, 1e-4f));
            CHECK(Near(I[1], 16.0f * (0.16f + 0.04f) / 12.0f, 1e-4f));
            CHECK(Near(I[2], I[1], 1e-4f));
            // effective mass: through the centre = the whole block; at an end, sideways = less (1/m + r^2/I)
            float com[3];
            ComLocal(T.fam[cmuF], mn, mx, com);
            const float down[3] = { 0, -1, 0 }, side[3] = { 0, 0, 1 };
            CHECK(Near(EffectiveMass(16.0f, I, com, com, down), 16.0f, 1e-3f));
            const float end[3] = { 0.4f, 0.1f, 0.1f };
            const float me = EffectiveMass(16.0f, I, com, end, side);
            CHECK(Near(me, 1.0f / (1.0f / 16.0f + 0.04f / I[1]), 1e-3f) && me < 6.0f);
            const float none[3] = { 0, 0, 0 };
            CHECK(Near(EffectiveMass(16.0f, I, com, end, none), 16.0f));
            CHECK(EffectiveMass(0.0f, I, com, end, side) == 0.0f);
        }
        // no family: a solid box
        const float mn[3] = { 0, 0, 0 }, mx[3] = { 1, 1, 1 };
        float I[3];
        InertiaLocal(T, nullptr, 12.0f, mn, mx, I);
        CHECK(Near(I[0], 2.0f) && Near(I[1], 2.0f) && Near(I[2], 2.0f));
        // parts: a full chemical drum's liquid sits low - its moments are smaller than the same mass spread as one box would be
        const int tox = Find(T, "tntbarrel_a.msh").family;   // the full red one
        if (tox >= 0) {
            const float dmn[3] = { -0.29f, 0, -0.29f }, dmx[3] = { 0.29f, 0.88f, 0.29f };
            float Ip[3], Ib[3];
            InertiaLocal(T, &T.fam[tox], 230.0f, dmn, dmx, Ip);
            InertiaLocal(T, nullptr, 230.0f, dmn, dmx, Ib);
            CHECK(Ip[0] > 0.5f * Ib[0] && Ip[0] < 1.5f * Ib[0]);
        }
    }
    {   // ContactAt: the drum's wall is its steel shell (Metal), a full drum's struck surface is never its liquid
        const int tox = Find(T, "tntbarrel_a.msh").family;   // the full red one
        CHECK(tox >= 0);
        if (tox >= 0) {
            const float mn[3] = { -0.29f, 0, -0.29f }, mx[3] = { 0.29f, 0.88f, 0.29f };
            const float wall[3] = { 0.29f, 0.44f, 0.0f }, inside[3] = { 0.0f, 0.3f, 0.0f };
            const Contact c = ContactAt(T, T.fam[tox], 230.0f, mn, mx, wall);
            CHECK(c.part >= 0 && c.role == kRShell && !std::strcmp(T.mat[c.mat].name, "steel_sheet") && c.surface == 17);
            CHECK(c.dist < 1e-4f && (c.flags & kPF_pierceable) && Near(c.partMass, 230.0f * c.share, 1e-3f));
            const Contact in = ContactAt(T, T.fam[tox], 230.0f, mn, mx, inside);
            CHECK(in.part >= 0 && in.role != kRContents);
        }
        // a CRT's front is its glass (brittle), the planks' nails cut
        const int crtF = Find(T, "tv_old.msh").family;
        if (crtF >= 0) {
            const float mn[3] = { 0, 0, 0 }, mx[3] = { 0.7f, 0.55f, 0.5f };
            const float front[3] = { 0.35f, 0.27f, 0.5f };
            const Contact c = ContactAt(T, T.fam[crtF], 37.0f, mn, mx, front);
            CHECK(c.role == kRScreen && c.brittle && (c.flags & kPF_breakable));
        }
    }
    {   // Summarize: the full propane tank - one hand, a 3.8 m/s lob; a family-less prop is a box held by its mass
        const int pr = Find(T, "propane_tank_a.msh").family;
        const float mn[3] = { -0.155f, 0, -0.155f }, mx[3] = { 0.155f, 0.46f, 0.155f };
        const Summary s = Summarize(T, pr, 17.0f, mn, mx);
        CHECK(s.api == 1 && s.family == pr && s.hold == 0 && Near(s.throwOne, 25.0f * 3.0f / 20.0f, 1e-3f) && s.com[1] < 0.23f);
        CHECK(s.confidence == 0 && (s.flags & kPF_explosive) && s.inertia[0] > 0.0f);
        const Summary u = Summarize(T, -1, 80.0f, mn, mx);
        CHECK(u.family == -1 && u.hold == 2 && Near(u.com[1], 0.23f) && u.cls == kLoose);
        CHECK(Summarize(T, 99999, 1.0f, mn, mx).family == -1);
    }

    {   // P3 (test 31: fuel_can 0.3 -> 39.4 kg): a jerry can is one standard size - 19 kg full, whatever the mesh box
        const Lookup l = Find(T, "fuel_can.msh");
        CHECK(l.family >= 0 && !std::strcmp(T.fam[l.family].key, "jerry_can_steel_full"));
        const float mn[3] = { 0, 0, 0 }, mx[3] = { 0.20f, 0.64f, 0.48f };
        CHECK(Near(KgFor(T.fam[l.family], mn, mx), 19.0f, 0.01f));
        const float at[3] = { 0.1f, 0.62f, 0.24f };   // a palm at the top: the handle
        float hp[3];
        const int hh = HandleNear(T, T.fam[l.family], mn, mx, at, 0.12f, hp);
        CHECK(hh >= 0 && T.part[hh].role == kRHandle);   // "triple handle"
    }

    // ==== P2 ====
    {   // the game's thrown weapons in flight are never props (test 30: wn_petard_a / wn_dynamite_a / smoke_granade_static, class Grenade)
        CHECK(ThrownWeapon(T, "Grenade") && ThrownWeapon(T, "MolotovCocktail") && ThrownWeapon(T, "ProximityGrenade"));
        CHECK(!ThrownWeapon(T, "PhysicsObject") && !ThrownWeapon(T, "GrenadeX") && !ThrownWeapon(T, "Minecart") && !ThrownWeapon(T, nullptr));
        CHECK(!NeverProp(T, "Grenade", "wn_petard_a.msh"));   // a separate list: the log says why
        CHECK(LootContainer(T, "BodyContainer") && !LootContainer(T, "Container") && !LootContainer(T, "PhysicsObject"));   // P3: drugs.msh
    }
    {   // the game's static -> physics swap list: sorted by mesh, reasons in range
        CHECK(T.nDyn > 200);
        for (int i = 1; i < T.nDyn; ++i) { CHECK(std::strcmp(T.dyn[i - 1].mesh, T.dyn[i].mesh) <= 0); }
        for (int i = 0; i < T.nDyn; ++i) { CHECK((T.dyn[i].reason & ~1023u) == 0 && T.dyn[i].cls[0] && T.dyn[i].scope >= 0 && T.dyn[i].scope <= 2); }
        // test 30's warehouse: a crate swaps on the player's touch, any skin
        int other = 0;
        const int crate = DynObjFind(T, "crate_a.msh", "Default", &other);
        CHECK(crate >= 0 && (T.dyn[crate].reason & kDynPlayer) && !std::strcmp(T.dyn[crate].cls, "DestroyablePhysicsObject") && other == -1);
        // the game lists a bucket only for skin "Dynamic"; placed with "Default" it is OUR clutter row now (scope 2, P3)
        const int bk = DynObjFind(T, "bucket_a", "default", &other);
        CHECK(bk >= 0 && T.dyn[bk].scope == 2 && !std::strcmp(T.dyn[bk].cls, "PhysicsObject"));
        const int bkd = DynObjFind(T, "BUCKET_A.MSH", "Dynamic");
        CHECK(bkd >= 0 && T.dyn[bkd].scope == 0 && !std::strcmp(T.dyn[bkd].cls, "ChunkObject"));
        // a tyre, a slums chair, a hotel table, a bin: the game never lists them - ours do (shot | player | vehicle | melee | blast | AI, never spawn)
        static const char* const kOurs[] = { "tire_a.msh", "hotel_table.msh", "garbage_can_a.msh" };
        for (const char* m : kOurs) {
            const int r = DynObjFind(T, m, "default", &other);
            CHECK(r >= 0 && T.dyn[r].scope == 2 && (T.dyn[r].reason & kDynPlayer) && (T.dyn[r].reason & kDynAi) && !(T.dyn[r].reason & kDynSpawn));
        }
        CHECK(DynObjFind(T, "slums_chair_a.msh", "normal") >= 0);
        // ours never shadow the game's own rows, and never a stack or a pile - except brick_a (MAIN, round 17): our line is not loaded in
        // The Following, whose own any-skin row (scope 1) stays as the second, level-scoped row
        int levelScoped = 0;
        for (int i = 0; i < T.nDyn; ++i) {
            if (T.dyn[i].scope != 2) { continue; }
            CHECK(!std::strstr(T.dyn[i].mesh, "stack") && !std::strstr(T.dyn[i].mesh, "pile") && !std::strchr(T.dyn[i].mesh, '#'));
            for (int j = 0; j < T.nDyn; ++j) {
                if (j == i || T.dyn[j].scope == 2 || std::strcmp(T.dyn[j].mesh, T.dyn[i].mesh)) { continue; }
                if (!std::strcmp(T.dyn[i].mesh, "brick_a") && T.dyn[j].scope == 1 && !T.dyn[j].skin[0]) { ++levelScoped; continue; }
                CHECK(std::strcmp(T.dyn[j].skin, T.dyn[i].skin) != 0 && T.dyn[j].skin[0]);
            }
        }
        CHECK(levelScoped == 1);
        {   // brick_a: ours (53, no touch) for skin Default, The Following's own (touches included) for any other skin
            const int ours = DynObjFind(T, "brick_a.msh", "Default", &other);
            CHECK(ours >= 0 && T.dyn[ours].scope == 2 && T.dyn[ours].reason == 53u && !(T.dyn[ours].reason & (kDynPlayer | kDynAi)));
            const int fol = DynObjFind(T, "brick_a.msh", "Dynamic", &other);
            // in a map that loads its own list, that row beats ours for every skin; nothing else changes there
            CHECK(DynObjFind(T, "brick_a.msh", "Default", &other, true) == fol && DynObjFind(T, "brick_a.msh", "Dynamic", &other, true) == fol);
            CHECK(DynObjFind(T, "tire_a.msh", "default", &other, true) == DynObjFind(T, "tire_a.msh", "default") && DynObjFind(T, "bucket_a", "Dynamic", nullptr, true) == bkd);
            CHECK(fol >= 0 && fol != ours && T.dyn[fol].scope == 1 && !T.dyn[fol].skin[0] && (T.dyn[fol].reason & kDynPlayer) && (T.dyn[fol].reason & kDynAi));
        }
        CHECK(DynObjFind(T, "t5_road_turn_12x6_b.msh", "default", &other) == -1 && other == -1);   // a road is nobody's
        CHECK(DynObjFind(T, nullptr, "default") == -1 && DynObjFind(T, "", "") == -1 && DynObjFind(T, "zzz_nothing", nullptr) == -1);
    }
    {   // stacks: what rests on a crate (y up), stacks of stacks, side by side is not on top
        const WBox base = { { 0, 0, 0 }, { 0.6f, 0.5f, 0.6f }, 20.0f };
        WBox o[5] = {
            { { 0.05f, 0.51f, 0.05f }, { 0.55f, 1.0f, 0.55f }, 20.0f },    // a crate on it
            { { 0.1f, 1.02f, 0.1f }, { 0.5f, 1.4f, 0.5f }, 15.0f },        // a box on that crate
            { { 0.7f, 0.0f, 0.0f }, { 1.3f, 0.5f, 0.6f }, 50.0f },         // beside it, not on it
            { { 0.2f, 1.42f, 0.2f }, { 0.3f, 1.6f, 0.3f }, 0.0f },          // no mass: not counted
            { { 0.58f, 0.5f, 0.58f }, { 1.2f, 0.9f, 1.2f }, 30.0f },        // a corner overlap below 30 % of the smaller footprint
        };
        int cnt = 0;
        CHECK(Near(StackedKg(base, o, 5, &cnt), 35.0f) && cnt == 2);
        CHECK(StackedKg(base, o + 2, 3, &cnt) == 0.0f && cnt == 0);
        CHECK(StackedKg(base, nullptr, 0, &cnt) == 0.0f && cnt == 0);
        const WBox far = { { 0.05f, 0.7f, 0.05f }, { 0.55f, 1.0f, 0.55f }, 20.0f };   // 20 cm above: not resting
        CHECK(StackedKg(base, &far, 1) == 0.0f);
    }
    {   // the climbing rule
        CHECK(!WeighedDown(20.0f, 0.0f) && !WeighedDown(20.0f, 39.0f) && WeighedDown(20.0f, 41.0f));   // > 2 x its own
        CHECK(WeighedDown(70.0f, 15.0f) && !WeighedDown(70.0f, 9.0f));                                // both > 80 kg, >= 10 kg on top
        CHECK(!WeighedDown(5.0f, 8.0f) && WeighedDown(3.5f, 8.0f));                                   // a chair under a bag of cement... a can is not
        CHECK(!WeighedDown(0.0f, 50.0f) && !WeighedDown(20.0f, -1.0f) && !WeighedDown(NAN, 50.0f));
    }
    {   // an actor walking into a frozen prop
        const WBox prop = { { 1.0f, 0.0f, -0.3f }, { 1.6f, 0.9f, 0.3f }, 15.0f };
        const WBox zed = { { 0.3f, 0.0f, -0.25f }, { 1.02f, 1.8f, 0.25f }, 70.0f };   // overlapping its near face
        const float toward[3] = { 1.2f, 0.0f, 0.0f }, away[3] = { -1.2f, 0.0f, 0.0f }, slow[3] = { 0.2f, 0.0f, 0.1f }, across[3] = { 0.0f, 0.0f, 1.5f };
        const Shove s = ActorShove(zed, toward, 70.0f, prop, 15.0f);
        CHECK(s.push && Near(s.dir[0], 1.0f) && Near(s.speed, 1.2f) && Near(s.impulse, 70.0f * 15.0f / 85.0f * 1.2f, 1e-3f));
        CHECK(s.at[0] >= prop.mn[0] && s.at[0] <= prop.mx[0] && Near(s.at[1], 0.297f, 1e-3f));
        CHECK(s.impulse / 15.0f < 1.2f);                                          // the prop never outruns the walker
        CHECK(!ActorShove(zed, away, 70.0f, prop, 15.0f).push);                  // walking away
        CHECK(!ActorShove(zed, slow, 70.0f, prop, 15.0f).push);                  // standing, swaying
        CHECK(!ActorShove(zed, across, 70.0f, prop, 15.0f).push);                // brushing past
        const WBox apart = { { -0.5f, 0.0f, -0.25f }, { 0.9f, 1.8f, 0.25f }, 70.0f };   // 10 cm short of it
        CHECK(!ActorShove(apart, toward, 70.0f, prop, 15.0f).push);
        // a heavy one barely moves a 200 kg drum; a 150 kg brute moves it more
        const Shove h1 = ActorShove(zed, toward, 70.0f, prop, 200.0f), h2 = ActorShove(zed, toward, 150.0f, prop, 200.0f);
        CHECK(h1.push && h2.push && h1.impulse / 200.0f < 0.35f && h2.impulse > h1.impulse);
        const float tele[3] = { 11.18f, 0.0f, 0.0f }, run[3] = { 5.5f, 0.0f, 0.0f };   // P3: test 31's 11.18 m/s "walk" was a teleport
        CHECK(!ActorShove(zed, tele, 70.0f, prop, 8.2f).push && ActorShove(zed, run, 70.0f, prop, 8.2f).push);
        const float bad[3] = { NAN, 0.0f, 0.0f };
        CHECK(!ActorShove(zed, bad, 70.0f, prop, 15.0f).push && !ActorShove(zed, toward, 0.0f, prop, 15.0f).push);
    }

    std::printf("propphys_logic_test: %d checks, %d failed (%d families, %d meshes, %d tokens)\n", g_checks, g_fail, T.nFam, T.nMesh, T.nTok);
    return g_fail ? 1 : 0;
}
