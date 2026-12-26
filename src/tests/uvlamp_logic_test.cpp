// uvlamp_logic.h: a trigger pull beside the collarbone lamp takes it, and nothing beside it loses its own.
#include <cstdio>
#include <initializer_list>
#include "../ovr2xr/uvlamp_logic.h"
static int g_n = 0, g_fail = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
using namespace uvlamp;
// One take: the pad polled every 4 ms, the game's update every 11, the hook selected again 400 ms after the let-go. bumpAt: the bumper is pressed
// then (-1 never) and held 300 ms past the hook's return.
struct Ran { int lampLitMs, litAfter, hookMs; bool muted; };
static Ran Take1(int pullMs, int phase, int bumpAt, bool right)
{
    Pad s;
    Ran r{ 0, 0, 0, false };
    bool want = false, held = false, lamp = false, lit = false;
    unsigned long long letGo = 0;
    for (int t = 0; t < 2500; ++t) {
        const bool trig = t >= 100 && t < 100 + pullMs, bump = bumpAt >= 0 && t >= bumpAt && t < bumpAt + 900;
        if (t % 4 == 0) {
            want = trig;
            PadIn in;
            in.wantL = want && !right; in.wantR = want && right; in.lit = lit; in.now = 1000ull + t; in.letGoAt = letGo;
            in.l2 = bump ? 255 : 0; in.r2 = trig && right ? 255 : 0;
            const PadOut o = PadStep(s, in);
            CHECK(!(right && trig && o.r2));                          // no punch
            CHECK(!(o.l2 && lamp && !held));                          // never a lamp lit that no hand holds
            if (o.l2) { if (lamp) { r.lampLitMs += 4; if (t > 100 + pullMs + 4) { r.litAfter += 4; } } else { r.hookMs += 4; CHECK(bump); } }
        }
        if ((t + phase) % 11 == 0) {
            if (want && !held) { held = lamp = lit = true; letGo = 0; }
            else if (held && !want) { held = lit = false; letGo = 1000ull + t; }
            if (!held && lamp && letGo && 1000ull + t - letGo >= 400) { lamp = false; }
            if (!lamp) { letGo = 0; }
        }
    }
    r.muted = s.muteL2 || s.muteR2 || lamp;
    return r;
}
static Pull L(float m) { Pull p; p.left = true; p.lampM = m; return p; }

int main()
{
    // UL4: the lens between the thumb's side (+Y right, -Y left) and the fingers (+X), never through the back of the hand (+Z); a turn, no mirror
    for (bool left : { false, true }) {
        for (float deg : { 0.0f, 30.0f, 55.0f, 90.0f }) {
            float m[12];
            InFist(m, left, deg);
            const float lens[3] = { m[2], m[6], m[10] }, fingers[3] = { 1, 0, 0 }, thumb[3] = { 0, left ? -1.0f : 1.0f, 0 };
            CHECK(std::fabs(AngleDeg(lens, fingers) - (90.0f - deg)) < 0.05f && std::fabs(AngleDeg(lens, thumb) - deg) < 0.05f);
            const float det = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) + m[2] * (m[4] * m[9] - m[5] * m[8]);
            CHECK(std::fabs(det - 1.0f) < 1e-4f && m[3] == 0.0f && m[7] == 0.0f && m[11] == 0.0f);
        }
    }
    {   // Jay's second picture of test 15: the left hand points ahead, UL3's lamp shone straight to the left. Holder axes and look from its .txt
        const float X[3] = { 0.633f, 0.387f, -0.671f }, Y[3] = { 0.492f, -0.870f, -0.038f }, look[3] = { 0.640f, -0.005f, -0.768f };
        float m[12], w[3];
        InFist(m, true, kTiltDeg);
        for (int k = 0; k < 3; ++k) { w[k] = X[k] * m[2] + Y[k] * m[6]; }
        CHECK(AngleDeg(w, look) < 65.0f && AngleDeg(w, X) < 36.0f);   // 92 and 90 before
    }
    {   // UL3: the beam is the lens: aside as well as up, the burning cone with it
        float W[12] = { 0, 0, 1, 5, 0, 1, 0, 2, -1, 0, 0, 7 };   // the lens along world +X
        Beam b{};
        CHECK(FromLamp(W, false, &b) && std::fabs(b.dir[0] - 1.0f) < 1e-5f && std::fabs(b.pos[0] - 5.0f - kLensM) < 1e-5f && std::fabs(b.pos[2] - 7.0f) < 1e-5f);
        CHECK(std::fabs(b.back[0] - b.from[0] + 1.0f) < 1e-5f && b.way[0] == b.dir[0] && b.from[0] == b.pos[0]);
        CHECK(FromLamp(W, true, &b) && b.dir[0] < -0.99f);
        W[2] = 0.0f;
        CHECK(!FromLamp(W, false, &b));                            // no matrix yet
        W[2] = 1.0f; W[3] = NAN;
        CHECK(!FromLamp(W, false, &b));
        const float hand[3] = { 0, 0, 0 }, mine[3] = { 0.3f, 0.5f, 0 }, theirs[3] = { 3, 0, 0 }, bad[3] = { NAN, 0, 0 };
        CHECK(Near(hand, mine) && !Near(hand, theirs) && !Near(hand, bad));
    }
    // today's takes, and the pull at 12:35:51.998: at most 2 cm of hand movement from a take at 0.101 m = at most 0.121 m away
    for (float m : { 0.101f, 0.090f, 0.033f, 0.109f, 0.121f, 0.139f }) { CHECK(Decide(L(m)) == Take::Yes); }
    CHECK(Decide(L(0.141f)) == Take::TooFar && Decide(L(-1.0f)) == Take::TooFar);
    // the right hand's trigger is the punch: no ring
    Pull r = L(0.121f);
    r.left = false;
    CHECK(Decide(r) == Take::TooFar);
    r.lampM = 0.109f;
    CHECK(Decide(r) == Take::Yes);
    // in the ring the neighbours go first
    Pull p = L(0.125f);
    p.temple = true;
    CHECK(Decide(p) == Take::Temple);
    p = L(0.125f); p.gripDown = true;                                 // a shoulder weapon, a vest item
    CHECK(Decide(p) == Take::Gripping);
    p = L(0.125f); p.inSlot = true; p.slotM = 0.06f;
    CHECK(Decide(p) == Take::VestSlot);
    p.slotM = 0.13f;                                                  // the lamp is the nearer one
    CHECK(Decide(p) == Take::Yes);
    p.inSlot = false; p.slotM = 0.12f;
    CHECK(Decide(p) == Take::Yes);
    // inside the reach: exactly as it was
    for (int bits = 0; bits < 64; ++bits) {
        Pull q = L(0.10f);
        q.temple = (bits & 1) != 0; q.gripDown = (bits & 2) != 0;
        q.blocked = (bits & 4) != 0; q.empty = (bits & 8) != 0; q.busy = (bits & 16) != 0; q.lampFree = (bits & 32) != 0;
        q.inSlot = true; q.slotM = 0.01f;
        const bool was = !q.blocked && q.empty && !q.busy && q.lampFree;
        CHECK((Decide(q) == Take::Yes) == was);
        q.lampM = 0.12f;                                              // in the ring: never more than that
        if (Decide(q) == Take::Yes) { CHECK(was); }
    }
    // a take of any length, the shortest too (today: 156 and 141 ms): dark after the let-go, the hook back, nothing left held off
    for (int ms = 1; ms <= 200; ++ms) {
        for (int ph = 0; ph < 11; ph += 5) {
            for (int right = 0; right < 2; ++right) {
                const Ran a = Take1(ms, ph, -1, right != 0);
                CHECK(a.litAfter == 0 && !a.muted && a.hookMs == 0);
                if (ms >= 30) { CHECK(a.lampLitMs > 0 && a.lampLitMs <= ms + 8); }
                for (int gap : { 12, 100, 350 }) {                    // the bumper pressed before the hook is back: it is the grapple as soon as it is
                    const Ran b = Take1(ms, ph, 100 + ms + gap, right != 0);
                    CHECK(b.litAfter == 0 && !b.muted && b.hookMs > 300);
                }
            }
        }
    }
    {   // no hook to go back to: L2 is the player's again after a second; a menu clears it all
        Pad s2;
        PadIn in;
        in.letGoAt = 5000; in.l2 = 255; in.now = 5500;
        CHECK(PadStep(s2, in).l2 == 0 && PadStep(s2, in).waits);
        in.now = 6001;
        CHECK(PadStep(s2, in).l2 == 255);
        s2.muteL2 = s2.muteR2 = true; in.menu = true; in.r2 = 255; in.now = 5500;
        CHECK(PadStep(s2, in).l2 == 255 && !s2.muteL2 && !s2.muteR2);
    }
    std::printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
