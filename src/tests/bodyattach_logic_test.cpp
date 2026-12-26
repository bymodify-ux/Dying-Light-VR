// bodyattach_logic_test.cpp - checks for bodyattach_logic.h (B2: the skin pick and the attach record).
#include "../ovr2xr/bodyattach_logic.h"
#include <cstdio>

using namespace bodyattach;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool Near(float a, float b, float e = 1.0e-4f) { return std::fabs(a - b) <= e; }

static Mtx34 Frame(float deg, float s, float tx, float ty, float tz)
{
    const float r = deg * 3.14159265f / 180.0f, c = std::cos(r) * s, n = std::sin(r) * s;
    return Mtx34{ { c, -n, 0.0f, tx, n, c, 0.0f, ty, 0.0f, 0.0f, s, tz } };
}
static SkinBone Bone(const Mtx34& m, float x0, float y0, float z0, float x1, float y1, float z1)
{
    SkinBone b{};
    b.ok = true;
    b.m = m;
    b.mn[0] = x0; b.mn[1] = y0; b.mn[2] = z0;
    b.mx[0] = x1; b.mx[1] = y1; b.mx[2] = z1;
    return b;
}

int main()
{
    // an upper arm along +x from (0,0,1.4), 30 cm long, 10 cm thick
    const SkinBone arm = Bone(Frame(0, 1, 0, 0, 1.4f), 0.0f, -0.05f, -0.05f, 0.30f, 0.05f, 0.05f);
    // ---- a palm 4 cm above the arm's top: the skin point is straight below it, outward normal +y ----
    {
        const float p[3] = { 0.15f, 0.09f, 1.4f };
        SkinHit h{};
        CHECK(PickOne(arm, p, &h));
        CHECK(Near(h.signedM, 0.04f));
        CHECK(Near(h.world[0], 0.15f) && Near(h.world[1], 0.05f) && Near(h.world[2], 1.4f));
        CHECK(Near(h.worldN[1], 1.0f));
        CHECK(Near(h.local[1], 0.05f));
    }
    // ---- a blade tip 3 cm into the arm from the top: inside, -0.02 (nearest face is 2 cm away: y = 0.05 - 0.03) ----
    {
        const float p[3] = { 0.15f, 0.02f, 1.4f };
        SkinHit h{};
        CHECK(PickOne(arm, p, &h));
        CHECK(Near(h.signedM, -0.03f));
        CHECK(Near(h.world[1], 0.05f));     // the entry point on the skin
        CHECK(Near(h.worldN[1], 1.0f));
    }
    // ---- a rotated and centimetre-scaled frame: the numbers are still metres ----
    {
        const SkinBone b = Bone(Frame(90, 0.01f, 1, 1, 1), 0.0f, -5.0f, -5.0f, 30.0f, 5.0f, 5.0f);   // cm units, +x local -> +y world
        float local[3] = { 15.0f, 9.0f, 0.0f }, p[3];   // 4 cm outside, local +y side (world -x)
        bodymap::ToWorld(b.m, local, p);
        SkinHit h{};
        CHECK(PickOne(b, p, &h));
        CHECK(Near(h.signedM, 0.04f, 1e-4f));
        CHECK(Near(h.worldN[0], -1.0f, 1e-4f));
        CHECK(Near(h.local[1], 5.0f, 1e-3f));
    }
    // ---- over two bones the nearer skin wins; inside two the deeper one ----
    {
        const SkinBone fore = Bone(Frame(0, 1, 0.30f, 0, 1.4f), 0.0f, -0.04f, -0.04f, 0.25f, 0.04f, 0.04f);
        const SkinBone two[2] = { arm, fore };
        SkinHit h{};
        const float nearFore[3] = { 0.45f, 0.06f, 1.4f };
        CHECK(SkinPick(two, 2, nearFore, &h) && h.bone == 1 && Near(h.signedM, 0.02f));
        const float elbow[3] = { 0.31f, 0.0f, 1.4f };   // 1 cm into the forearm box, outside the arm's (x 0.31 > 0.30)
        CHECK(SkinPick(two, 2, elbow, &h) && h.bone == 1 && h.signedM < 0.0f);
        SkinBone bad = arm;
        bad.ok = false;
        const SkinBone none[1] = { bad };
        CHECK(!SkinPick(none, 1, elbow, &h) && h.bone == -1);
        SkinBone empty = arm;
        empty.mx[0] = empty.mn[0];   // a flat box: refused
        CHECK(!PickOne(empty, elbow, &h));
    }
    // ---- the record follows the bone: the bone moves and turns, the world point goes with it ----
    {
        const float p[3] = { 0.15f, 0.09f, 1.4f };
        SkinHit h{};
        CHECK(PickOne(arm, p, &h));
        const Record r = Make(Purpose::Grab, &arm, 7, h, 0.0f, 1000);
        CHECK(r.live && r.bone == 0 && r.id == 7 && r.depthM == 0.0f && r.startMs == 1000);
        const Mtx34 moved = Frame(90, 1, 2.0f, 0.0f, 0.5f);   // the ragdoll fell: turned 90 degrees, moved
        float w[3], n[3];
        WorldOf(r, moved, w, n);
        CHECK(Near(w[0], 2.0f - 0.05f) && Near(w[1], 0.15f) && Near(w[2], 0.5f));   // local (0.15, 0.05, 0) turned
        CHECK(Near(n[0], -1.0f));
        // a stab record 3 cm deep: the world point sits 3 cm under the skin along -normal
        const Record s = Make(Purpose::Stab, &arm, 7, h, 0.03f, 0);
        WorldOf(s, arm.m, w, n);
        CHECK(Near(w[1], 0.02f));
        CHECK(Make(Purpose::Grab, &arm, 7, h, -1.0f, 0).depthM == 0.0f);
        CHECK(PurposeName(Purpose::Stab)[0] == 's');
    }
    // ---- grab lifecycle ----
    {
        Record r{};
        int a = 0, b = 0;
        CHECK(StepGrab(r, nullptr, -1) == GrabStep::Nothing);
        CHECK(StepGrab(r, &a, 1) == GrabStep::Start);
        r.live = true; r.ai = &a; r.id = 1;
        CHECK(StepGrab(r, &a, 1) == GrabStep::Keep);
        CHECK(StepGrab(r, &a, 2) == GrabStep::Restart);   // same address, a new object (id): never trust the pointer alone
        CHECK(StepGrab(r, &b, 1) == GrabStep::Restart);
        CHECK(StepGrab(r, nullptr, -1) == GrabStep::End);
    }
    std::printf("bodyattach_logic: %d/%d passed\n", g_n - g_fail, g_n);
    return g_fail ? 1 : 0;
}
