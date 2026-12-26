// tip_logic_test.cpp - checks for tip_logic.h (plan 7.2: the one tip model).
#include "../ovr2xr/tip_logic.h"
#include "../ovr2xr/tip_table.inc"
#include <cstdio>

using namespace tip;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static In Make(float vx, float vy, float vz, float ax, float ay, float az, float kg, float skin)
{
    In i{};
    i.vel[0] = vx; i.vel[1] = vy; i.vel[2] = vz;
    i.axis[0] = ax; i.axis[1] = ay; i.axis[2] = az;
    i.massKg = kg;
    i.skinSignedM = skin;
    return i;
}

int main()
{
    const Tip knife = KnifeTip(), blade = BladeTip(), spike = SpikeTip();
    // a 1 kg knife thrust straight in at 3 m/s, at the skin: in, ~9 cm, within its 12 cm
    {
        const Out o = Decide(knife, Make(3, 0, 0, 1, 0, 0, 1.0f, 0.0f));
        CHECK(o.v == Verdict::Pierce);
        CHECK(o.alongMps > 2.99f && o.angleDeg < 0.1f);
        CHECK(o.depthM > 0.07f && o.depthM < 0.12f);
        CHECK(o.energyJ > 4.49f && o.energyJ < 4.51f);
    }
    // the same knife pressed in slowly (0.5 m/s): stops at the skin - S3's "a slow touch stops the hand"
    CHECK(Decide(knife, Make(0.5f, 0, 0, 1, 0, 0, 1.0f, 0.0f)).v == Verdict::Stop);
    // a heavy hit always reaches max depth, never past it
    CHECK(Decide(knife, Make(8, 0, 0, 1, 0, 0, 3.0f, 0.0f)).depthM <= knife.maxDepthM + 1e-6f);
    // from the side (60 degrees off the axis): a point glances off, a wide edge (55 limit) too, at 45 the edge bites
    CHECK(Decide(knife, Make(1.5f, 2.6f, 0, 1, 0, 0, 1.0f, 0.0f)).v == Verdict::Glance);
    CHECK(Decide(blade, Make(1.5f, 2.6f, 0, 1, 0, 0, 1.0f, 0.0f)).v == Verdict::Glance);
    CHECK(Decide(blade, Make(3, 3, 0, 1, 0, 0, 1.5f, 0.0f)).v == Verdict::Pierce);
    CHECK(Decide(knife, Make(3, 3, 0, 1, 0, 0, 1.5f, 0.0f)).v == Verdict::Glance);
    // not at the skin yet (5 cm off), or moving backwards out of it: away
    CHECK(Decide(knife, Make(3, 0, 0, 1, 0, 0, 1.0f, 0.05f)).v == Verdict::Away);
    CHECK(Decide(knife, Make(-3, 0, 0, 1, 0, 0, 1.0f, 0.0f)).v == Verdict::Away);
    // the hitbox-fat case: 1.5 cm off the skin still touches (kTouchM 2 cm)
    CHECK(Decide(knife, Make(3, 0, 0, 1, 0, 0, 1.0f, 0.015f)).v == Verdict::Pierce);
    // already 6 cm under the skin with little energy left: at least that deep
    {
        const Out o = Decide(knife, Make(1.3f, 0, 0, 1, 0, 0, 1.0f, -0.06f));
        CHECK(o.v == Verdict::Pierce && o.depthM >= 0.06f - 1e-6f);
    }
    // a 75 kg body falling onto a spike at 2 m/s (S4): through to the spike's length
    {
        const Out o = Decide(spike, Make(0, 0, -2, 0, 0, -1, 75.0f, 0.0f));
        CHECK(o.v == Verdict::Pierce && o.depthM > spike.maxDepthM - 1e-4f);
    }
    // S3: a 1.2 kg hand at 2 m/s onto a spike's tip hurts; at 0.6 m/s it only stops there
    CHECK(Decide(spike, Make(0, 0, -2.0f, 0, 0, -1, 1.2f, 0.0f)).v == Verdict::Pierce);
    CHECK(Decide(spike, Make(0, 0, -0.6f, 0, 0, -1, 1.2f, 0.0f)).v == Verdict::Stop);
    // a narrower tip needs less energy; the axis need not be unit length
    CHECK(SkinNeedJ(spike) < SkinNeedJ(knife) && SkinNeedJ(knife) < SkinNeedJ(blade));
    CHECK(Decide(knife, Make(3, 0, 0, 5, 0, 0, 1.0f, 0.0f)).v == Verdict::Pierce);
    // bad input: no axis / NaN
    CHECK(Decide(knife, Make(3, 0, 0, 0, 0, 0, 1.0f, 0.0f)).v == Verdict::Away);
    CHECK(Decide(knife, Make(NAN, 0, 0, 1, 0, 0, 1.0f, 0.0f)).v == Verdict::Away);
    // pull-out: deeper and wider is harder; a knife 8 cm in ~ 60 N
    CHECK(PullOutN(knife, 0.08f) > 50.0f && PullOutN(knife, 0.08f) < 70.0f);
    CHECK(PullOutN(knife, 0.10f) > PullOutN(knife, 0.05f));
    CHECK(PullOutN(blade, 0.05f) > PullOutN(knife, 0.05f));
    CHECK(PullOutN(knife, -1.0f) == 20.0f);
    CHECK(VerdictName(Verdict::Pierce)[0] == 'P');
    // stick damage: a little (3..20), only for a pierce, scaled
    {
        const Out in = Decide(knife, Make(3, 0, 0, 1, 0, 0, 1.0f, 0.0f));
        CHECK(StickDamage(in, 1.0f) > 3.0f && StickDamage(in, 1.0f) < 10.0f);
        CHECK(StickDamage(in, 2.0f) > StickDamage(in, 1.0f) * 1.99f);
        CHECK(StickDamage(Decide(knife, Make(9, 0, 0, 1, 0, 0, 3.0f, 0.0f)), 1.0f) == kStickDmgCap);
        CHECK(StickDamage(Decide(knife, Make(0.5f, 0, 0, 1, 0, 0, 1.0f, 0.0f)), 1.0f) == 0.0f);
        CHECK(StickDamage(in, 0.0f) == 0.0f);
    }
    // ---- S3: the hand onto a fixed point ----
    {
        const float spikeAt[3] = { 0, 1, 0 }, up[3] = { 0, 1, 0 };   // a spike pointing up
        const float palm[3] = { 0, 1.05f, 0 };                       // the palm's skin 1 cm above its point
        const float fast[3] = { 0, -3.0f, 0 }, slow[3] = { 0, -0.4f, 0 }, side[3] = { 3.0f, 0, 0 };
        const Out of = Decide(SpikeTip(), HandOntoTip(palm, fast, spikeAt, up));
        CHECK(of.v == Verdict::Pierce);
        CHECK(PlayerDamage(of, 1.0f) >= kPlayerDmgBase && PlayerDamage(of, 1.0f) <= kPlayerDmgCap);
        CHECK(Decide(SpikeTip(), HandOntoTip(palm, slow, spikeAt, up)).v == Verdict::Stop);   // a slow touch: stopped, no harm
        CHECK(Decide(SpikeTip(), HandOntoTip(palm, side, spikeAt, up)).v != Verdict::Pierce);  // swept past its side
        const float far[3] = { 0, 1.3f, 0 };
        CHECK(Decide(SpikeTip(), HandOntoTip(far, fast, spikeAt, up)).v == Verdict::Away);
        CHECK(PlayerDamage(Decide(SpikeTip(), HandOntoTip(palm, slow, spikeAt, up)), 1.0f) == 0.0f);
        const float vfast[3] = { 0, -9.0f, 0 };
        CHECK(PlayerDamage(Decide(SpikeTip(), HandOntoTip(palm, vfast, spikeAt, up)), 1.0f) == kPlayerDmgCap);
    }
    // ---- the generated rows (test 36: a pick's point stands ~90 deg off its haft) ----
    {
        unsigned f = 0;
        const int np = FindTips("wn_pick_d_dm_a", kTipRows, kTipRowsN, &f);
        CHECK(np == 1);
        if (np == 1) {
            const TipRow& r = kTipRows[f];
            CHECK(std::fabs(r.axis[1]) < 0.3f && r.axis[2] > 0.9f);   // out of the haft (+y), toward the point (+z)
            CHECK(r.edge == 0 && r.depth > 0.05f);
        }
        CHECK(FindTips("wn_pickaxe_a", kTipRows, kTipRowsN, &f) == 2);   // two pointed arms
        CHECK(FindTips("wn_axe_a", kTipRows, kTipRowsN, &f) == 1 && kTipRows[f].edge == 1);   // one bit; the poll is blunt
        const int nk = FindTips("wn_short_knife_a", kTipRows, kTipRowsN, &f);
        CHECK(nk == 1 && kTipRows[f].axis[1] > 0.9f);   // a knife thrusts along its shaft
        CHECK(FindTips("wn_pipe_a", kTipRows, kTipRowsN, &f) == 0);
        // test 38: the military shovel had no row - a sharpened spade is one EDGE tip along its shaft (+y)
        CHECK(FindTips("wn_military_showel_a", kTipRows, kTipRowsN, &f) == 1 && kTipRows[f].edge == 1 && kTipRows[f].axis[1] > 0.95f);
        CHECK(FindTips("", kTipRows, kTipRowsN, &f) == 0 && FindTips(nullptr, kTipRows, kTipRowsN, &f) == 0);
        for (unsigned i = 0; i < kTipRowsN; ++i) {
            const float l = std::sqrt(kTipRows[i].axis[0] * kTipRows[i].axis[0] + kTipRows[i].axis[1] * kTipRows[i].axis[1] +
                                      kTipRows[i].axis[2] * kTipRows[i].axis[2]);
            if (std::fabs(l - 1.0f) > 0.01f || !(kTipRows[i].width > 0.0f) || !(kTipRows[i].depth > 0.0f)) { CHECK(false); break; }
        }
        // the holder frame turned 90 deg about x: +z -> -y
        const float H[12] = { 1, 0, 0, 10, 0, 0, -1, 0, 0, 1, 0, 0 };
        const TipRow t{ "x", { 0, 0.4f, 0.15f }, { 0, 0, 1 }, 0.02f, 0.1f, 0 };
        float p[3], a[3];
        TipToWorld(H, t, p, a);
        CHECK(std::fabs(p[0] - 10.0f) < 1e-5f && std::fabs(p[1] + 0.15f) < 1e-5f && std::fabs(p[2] - 0.4f) < 1e-5f);
        CHECK(std::fabs(a[1] + 1.0f) < 1e-5f);
    }
    std::printf("tip_logic: %d/%d passed\n", g_n - g_fail, g_n);
    return g_fail ? 1 : 0;
}
