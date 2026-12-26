// AX2 (Jay: the axe was stuck in zombies): every sharp weapon of the game, at its own mass and tip rows, driven into a body at every speed a hand
// makes, left there, pulled out by ONE hand with a firm tug - and it comes out. A blade holds less than an axe (Jay's rule).
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "../ovr2xr/tip_logic.h"
#include "../ovr2xr/tip_table.inc"
#include "../ovr2xr/weaponphys_logic.h"
#include "../ovr2xr/weaponphys_table.inc"
#include "../ovr2xr/physdmg_logic.h"
#include "../ovr2xr/weaponcut_logic.h"
#include "../ovr2xr/lodge_logic.h"
static int g_n = 0, g_fail = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { if (++g_fail <= 20) { std::printf("FAILED line %d: %s (%s)\n", __LINE__, #x, g_who); } } } while (0)
static const char* g_who = "";
using namespace lodge;

constexpr float kArmKg = 1.0f;       // physical_arm_kg
constexpr float kTugMps = 1.2f;      // a firm tug: the hand comes back this fast (a thrust is 7 - 11)
constexpr float kTugM = 0.25f;       // ... and this much further than the weapon is in
constexpr float kSlowS = 0.90f;      // from the blow to the weapon free, the grace included

struct Tug { bool out; float s, mostN, travelM; };
static Tug Pull(float depth, float pullN, float waitS)
{
    Tug t{ false, 0, 0, 0 };
    float slide = 0.0f;
    Lost lost;
    for (int ms = 0; ms < 5000; ms += 11) {
        const float since = ms * 0.001f - waitS;
        float hand = since > 0.0f ? since * kTugMps : 0.0f;
        hand = hand < depth + kTugM ? hand : depth + kTugM;
        const SlideIn in{ hand, depth, pullN, ms * 0.001f < waitS };
        const Slide o = SlideStep(slide, in);
        t.mostN = o.forceN > t.mostN ? o.forceN : t.mostN;
        slide = o.slide;
        t.travelM = hand;
        if (o.out) { t.out = true; t.s = ms * 0.001f; return t; }
        if (HandLost(lost, 1000 + ms, 1000 + ms, hand - slide)) { break; }
    }
    return t;
}

int main()
{
    float worstHead = 0.0f, worstBlade = 0.0f, worstS = 0.0f, worstM = 0.0f, oldBlade = 0.0f, oldThrown = 0.0f;
    const char* slowest = "";
    int meshes = 0, blows = 0, noMass = 0;
    const char* last = "";
    for (const tip::TipRow& r : kTipRows) {
        g_who = r.mesh;
        const int b = dlvr::weaponphys::FindBody(r.mesh, kWpBodies, kWpBodiesN);
        const float kg = b >= 0 ? kWpBodies[b].mass : 0.0f;
        if (!(kg > 0.0f)) { ++noMass; }
        CHECK(kg > 0.05f && kg < 12.0f);
        if (std::strcmp(last, r.mesh)) { ++meshes; last = r.mesh; }
        const bool hard = r.kind != 0;
        for (float mps : { 2.0f, 4.0f, 6.0f, 8.0f, 11.0f, 15.0f }) {
            const float v[3] = { r.axis[0] * mps, r.axis[1] * mps, r.axis[2] * mps };
            for (float edge : { 0.03f, 0.08f, 0.15f }) {
                const wcut::Enter_ e = wcut::Enter(r, v, r.axis, kg + kArmKg, edge);
                if (!e.on) { continue; }
                for (float hit : { 0.02f, 0.08f, 0.15f, 0.28f }) {       // how far in it was drawn at the first touch (test 10: up to 28 cm)
                    const float len = physdmg::Len(r.p);                      // from the hand to the tip: in to the hand at most
                    if (hit > len) { continue; }
                    const float more = HeadMore(hit, std::fmin(0.35f, 0.12f + e.depth), hard), depth = std::fmin(len, hit + more);
                    const float n = BodyPullN(e.depth, hard);
                    for (int bone = 0; bone < 2; ++bone) {
                        ++blows;
                        const float holds = HoldN(n, hard) * (bone ? 2.0f : 1.0f);
                        const Tug t = Pull(depth, holds, kGraceMs * 0.001f);
                        CHECK(t.out);
                        CHECK(t.mostN < kGripN);                          // the hand on it never has to pull harder than it can hold on
                        if (!bone) { CHECK(t.s < kSlowS); }
                        if (t.s > worstS) { worstS = t.s; slowest = r.mesh; }
                        worstM = std::fmax(worstM, t.travelM);
                        // thrown into the body, or found stuck in it: its record has no cap of its own
                        const Tug w = Pull(depth, HoldN(PullN(e.depth, hard), hard) * (bone ? 2.0f : 1.0f), 0.0f);
                        CHECK(w.out && w.mostN < kGripN);
                        oldThrown = std::fmax(oldThrown, PullN(e.depth, hard) * (bone ? 2.0f : 1.0f));
                    }
                    (hard ? worstHead : worstBlade) = std::fmax(hard ? worstHead : worstBlade, n);
                    if (!hard) { oldBlade = std::fmax(oldBlade, PullN(e.depth, false)); }
                    // a blade in as deep holds less than the head does, however deep
                    CHECK(BodyPullN(e.depth, false) < BodyPullN(e.depth, true));
                }
            }
        }
    }
    // F1b: the limited record, taken hold of again, gives to the bit the hold the bare one gave - mixed weapons (a blade side and a hook) included
    int mixed = 0;
    for (const tip::TipRow& r : kTipRows) {
        g_who = r.mesh;
        bool hard = false;
        for (const tip::TipRow& o : kTipRows) { hard = hard || (!std::strcmp(o.mesh, r.mesh) && o.kind != 0); }
        mixed += hard && r.kind == 0;
        bool same = true;
        for (float d = 0.0f; d < 0.6f; d += 0.01f) {
            const float n = ThrownN(d, r.kind != 0, hard);
            same = same && HoldN(n, hard) == HoldN(PullN(d, r.kind != 0), hard) && n == HoldN(n, hard) && n <= (hard ? kBodyHeadMaxN : kBodyBladeMaxN);
        }
        CHECK(same);
    }
    std::printf("%d blade rows on weapons that also have a head or a hook\n", mixed);
    g_who = "all";
    CHECK(noMass == 0 && meshes > 250 && blows > 10000);
    CHECK(worstBlade < worstHead);      // the hardest sword comes out more easily than the hardest axe
    CHECK(HoldN(420.0f, true) == kBodyHeadMaxN && HoldN(187.0f, false) == kBodyBladeMaxN && HoldN(50.0f, true) == 50.0f && HoldN(50.0f, false) == 50.0f);
    CHECK(std::fabs(HoldN(0.0f, false) - kBodyBladeMaxN) < 1e-3f);      // no record: the default force, capped the same
    std::printf("%d weapons, %d blows: the hardest axe holds with %.0f N, the hardest blade %.0f N (before: %.0f N); slowest %.2f s (%s), longest pull %.0f cm; "
                "a thrown one in bone held with %.0f N before\n", meshes, blows, worstHead, worstBlade, oldBlade, worstS, slowest, worstM * 100.0f, oldThrown);
    std::printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
