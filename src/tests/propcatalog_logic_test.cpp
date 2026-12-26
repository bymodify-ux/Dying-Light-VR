// propcatalog_logic_test.cpp - the prop catalogue's pure rules (propcatalog_logic.h).
#include <cstdio>
#include <cmath>
#include <cstring>
#include "../ovr2xr/propcatalog_logic.h"

using namespace propcat;

static int g_checks = 0, g_fail = 0;
#define CHECK(x) do { ++g_checks; if (!(x)) { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)
static bool Near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) <= e; }
static const char* KeyOf(const char* mesh) { const Spec* s = Match(mesh); return s ? s->key : ""; }

int main()
{
    // whole tokens only
    CHECK(HasToken("barrel_a.msh", "barrel"));
    CHECK(HasToken("burning_barrel", "barrel"));
    CHECK(!HasToken("doublebarrel_a", "barrel"));
    CHECK(!HasToken("canister_a", "can"));
    CHECK(HasToken("coffee_can_b", "can"));
    CHECK(HasToken("Traffic_Cone_A.msh", "traffic_cone"));
    CHECK(!HasToken("pottery_a", "pot"));
    CHECK(HasToken("barrel01", "barrel"));
    CHECK(!HasToken("", "barrel"));

    // the most specific row wins
    CHECK(!std::strcmp(KeyOf("barrel_toxic_a.msh"), "barrel_toxic"));
    CHECK(!std::strcmp(KeyOf("barrel_plastic_a.msh"), "barrel_plastic"));
    CHECK(!std::strcmp(KeyOf("barrel_a.msh"), "barrel"));
    CHECK(!std::strcmp(KeyOf("bottom_furniture_chair_office_a.msh"), "chair_office"));
    CHECK(!std::strcmp(KeyOf("chair_folding_a.msh"), "chair_folding"));
    CHECK(!std::strcmp(KeyOf("lab_lamp.msh"), "lab_lamp"));
    CHECK(!std::strcmp(KeyOf("ot_planks_deco_a.msh"), "planks"));
    CHECK(!std::strcmp(KeyOf("barricade_concrete_block_a.msh"), "barricade_concrete_block"));
    CHECK(!std::strcmp(KeyOf("bottle_crate_a.msh"), "bottle_crate"));
    CHECK(!std::strcmp(KeyOf("crate_destr_a.msh"), "crate_destr"));
    CHECK(!std::strcmp(KeyOf("misc_objects_tv_led.msh"), "tv_led"));
    CHECK(!std::strcmp(KeyOf("road_sign_noleftturn.msh"), "road_sign"));
    CHECK(Match("zzz_unknown_thing") == nullptr);

    // every row is sane
    for (size_t k = 0; k < kSpecCount; ++k) {
        CHECK(kSpecs[k].kg > 0.0f && kSpecs[k].kg <= 2000.0f);
        CHECK(kSpecs[k].comUp >= -1.0f && kSpecs[k].comUp <= 1.0f);
        CHECK(kSpecs[k].refVol >= 0.0f);
        // no row is hidden behind an earlier row matching its own key
        const Spec* m = Match(kSpecs[k].key);
        CHECK(m == &kSpecs[k]);
        if (m != &kSpecs[k]) { std::printf("  row '%s' is shadowed by '%s'\n", kSpecs[k].key, m ? m->key : "?"); }
    }

    // real masses (the reference figures)
    const float z[3] = { 0, 0, 0 };
    {
        const float b[3] = { 0.20f, 0.20f, 0.40f };   // ~ an 8x8x16 block's box (0.016 m3 -> scaled by its volume)
        const float c[3] = { 0.194f, 0.194f, 0.397f };   // the actual 7 5/8 x 7 5/8 x 15 5/8 in
        const Real r = RealOf("cinder_block_a.msh", z, c);
        CHECK(r.known && Near(r.kg, 16.0f * (0.194f * 0.194f * 0.397f) / 0.0149f, 0.01f));
        CHECK(r.kg > 14.0f && r.kg < 19.0f);
        const Real r2 = RealOf("cinder_block_a.msh", z, b);
        CHECK(r2.kg > r.kg);
    }
    {
        const float d[3] = { 0.58f, 0.88f, 0.58f };   // a 55 gal drum
        const Real r = RealOf("barrel_a.msh", z, d);
        CHECK(r.known && r.kg > 17.0f && r.kg < 25.0f && r.mat == Mat::Metal);
        const Real t = RealOf("barrel_toxic_a.msh", z, d);
        CHECK(t.kg > 180.0f && t.comUp < 0.0f);
    }
    {
        const float p[3] = { 0.31f, 0.46f, 0.31f };   // a 20 lb propane tank
        const Real r = RealOf("propane_tank_a.msh", z, p);
        CHECK(r.known && r.kg > 14.0f && r.kg < 20.0f && r.comUp < 0.0f);
    }
    // size scaling is clamped: a toy-sized mesh of a crate is still a crate
    {
        const float tiny[3] = { 0.05f, 0.05f, 0.05f };
        const Real r = RealOf("crate_a.msh", z, tiny);
        CHECK(Near(r.kg, 15.0f * 0.4f));
        const float huge[3] = { 5.0f, 5.0f, 5.0f };
        CHECK(Near(RealOf("crate_a.msh", z, huge).kg, 15.0f * 2.5f));
    }
    // fallback by material word; nothing at all -> unknown (the engine's mass stays)
    {
        const float b[3] = { 1.0f, 0.5f, 0.5f };
        const Real w = RealOf("thing_wooden_a.msh", z, b);
        CHECK(w.known && w.mat == Mat::Wood && Near(w.kg, 60.0f * 0.25f));
        CHECK(!RealOf("thing_a.msh", z, b).known);
        CHECK(!RealOf(nullptr, z, b).known);
    }

    // a person's throw: light things fast, heavy things a short lob
    CHECK(Near(ThrowSpeedCap(0.0f), kHandMaxMps));
    CHECK(ThrowSpeedCap(0.43f) > 20.0f);
    CHECK(ThrowSpeedCap(7.26f) > 6.5f && ThrowSpeedCap(7.26f) < 8.5f);
    CHECK(ThrowSpeedCap(17.0f) < 4.5f);
    CHECK(ThrowSpeedCap(17.0f, true) > ThrowSpeedCap(17.0f));
    for (float m = 0.1f; m < 200.0f; m *= 1.5f) { CHECK(ThrowSpeedCap(m * 1.5f) < ThrowSpeedCap(m)); }
    // a lob of the propane tank lands within ~2 m (flat ground, 45 deg, from 1.2 m)
    {
        const float v = ThrowSpeedCap(17.0f), vx = v * 0.7071f, vy = v * 0.7071f;
        const float t = (vy + std::sqrt(vy * vy + 2.0f * 9.81f * 1.2f)) / 9.81f;
        CHECK(vx * t < 2.5f);
    }

    CHECK(HoldOf(17.0f) == Hold::OneHand && HoldOf(42.6f) == Hold::TwoHands && HoldOf(230.0f) == Hold::PushOnly);
    CHECK(Near(DropEnergyJ(16.0f, 2.0f), 313.92f, 0.01f));
    CHECK(DropEnergyJ(16.0f, -1.0f) == 0.0f);

    std::printf("propcatalog_logic_test: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
