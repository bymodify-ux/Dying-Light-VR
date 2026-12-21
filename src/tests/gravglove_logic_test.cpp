// Standalone unit test for src_beta/src/ovr2xr/gravglove_logic.h - NOT part of the DLL build.
// docs/superpowers/plans/2026-12-21-gravity-gloves.md Task 6 (spec 2026-12-21-gravity-gloves-design.md §5). Exit code = number of failures.
#include "gravglove_logic.h"

#include <cmath>
#include <cstdio>
#include <limits>

using namespace dlvr::gglove;

static int g_fail = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);          \
            ++g_fail;                                                            \
        }                                                                        \
    } while (0)

// The values gravglove.cpp uses (Tier D): angle 30 deg, steady below 0.6 m/s, pull 1.0 m/s within 150 ms, flight 250 ms, enemy 1.2 m; a lit
// item held to 45 deg, another takes over 5 deg nearer, the reach line half the aim.
static Params P() { return { 30.0f, 0.6f, 1.0f, 150.0, 250.0, 1.2f, 45.0f, 5.0f, 0.5f }; }

static const double kPi = 3.14159265358979323846;
constexpr double kDt = 1000.0 / 90.0;   // a 90 Hz frame, ms

// a unit direction `deg` off -Z, tilted toward +X (angles in double - memory test-angles-in-double)
static Cand C(const void* id, double deg, float dist, bool hl = true)
{
    const double r = deg * kPi / 180.0;
    Cand c{};
    c.id = id;
    c.dir[0] = static_cast<float>(std::sin(r));
    c.dir[1] = 0.0f;
    c.dir[2] = static_cast<float>(-std::cos(r));
    c.dist = dist;
    c.hasHl = hl;
    return c;
}

static const float kPalm[3] = { 0.0f, 0.0f, -1.0f };
static int g_a = 0, g_b = 0;            // two items, by address
static const void* const A = &g_a;
static const void* const B = &g_b;
static const float kNoEnemy = std::numeric_limits<float>::infinity();

// an open, steady, free hand pointing at `pick`
static In Open(double t, const void* pick)
{
    In i{};
    i.tMs = t;
    i.grip = 0.0f;
    i.handSpeed = 0.3f;
    i.speedTowardHead = 0.0f;
    i.handFree = true;
    i.climbOwns = false;
    i.inReachTake = false;
    i.targetAlive = true;
    i.pickId = pick;
    i.enemyM = kNoEnemy;
    i.otherHandOwnsPick = false;
    return i;
}

static void PickBestSmallestAngle()
{
    const Cand c[3] = { C(A, 12.0, 1.0f), C(B, 5.0, 1.5f), C(&g_fail, 20.0, 0.8f) };
    CHECK(PickBest(kPalm, c, 3, 15.0f) == 1);
    const Cand far[2] = { C(A, 16.0, 1.0f), C(B, 20.0, 1.0f) };
    CHECK(PickBest(kPalm, far, 2, 15.0f) == -1);
    CHECK(PickBest(kPalm, c, 0, 15.0f) == -1);
}

static void PickBestTieNearer()
{
    const Cand c[2] = { C(A, 5.0, 2.0f), C(B, 5.0, 1.0f) };
    CHECK(PickBest(kPalm, c, 2, 15.0f) == 1);
}

// GG1's refinement (trace 20261221_1440): the lit item holds to 45 deg; another takes over only when 5 deg nearer the aim
static void PickHeldKeepsTheLitItem()
{
    const Cand one[1] = { C(A, 40.0, 1.0f) };
    CHECK(PickHeld(kPalm, one, 1, nullptr, 30.0f, 45.0f, 5.0f) == -1);   // not lit: 40 deg is outside the 30 deg cone
    CHECK(PickHeld(kPalm, one, 1, A, 30.0f, 45.0f, 5.0f) == 0);          // lit: held to 45
    const Cand gone[1] = { C(A, 46.0, 1.0f) };
    CHECK(PickHeld(kPalm, gone, 1, A, 30.0f, 45.0f, 5.0f) == -1);
}

static void PickHeldSwitchesOnlyWhenClearlyNearer()
{
    const Cand close[2] = { C(A, 12.0, 1.0f), C(B, 9.0, 1.0f) };
    CHECK(PickHeld(kPalm, close, 2, A, 30.0f, 45.0f, 5.0f) == 0);        // 3 deg nearer: keep
    CHECK(PickHeld(kPalm, close, 2, nullptr, 30.0f, 45.0f, 5.0f) == 1);  // nothing lit: the nearest
    const Cand clear[2] = { C(A, 12.0, 1.0f), C(B, 4.0, 1.0f) };
    CHECK(PickHeld(kPalm, clear, 2, A, 30.0f, 45.0f, 5.0f) == 1);        // 8 deg nearer: switch
    const Cand lost[2] = { C(B, 28.0, 1.0f), C(&g_fail, 50.0, 1.0f) };
    CHECK(PickHeld(kPalm, lost, 2, A, 30.0f, 45.0f, 5.0f) == 0);         // the lit one is not listed any more
}

static float Off(const float a[3], const float b[3]) { return AngleDeg(a, b); }

static void AimBlendsPalmAndReach()
{
    const float eye[3] = { 0.0f, 1.6f, 0.0f };
    const float hand[3] = { 0.0f, 1.2f, -0.5f };
    const float down[3] = { 0.0f, -1.0f, 0.0f };
    const float item[3] = { 0.0f, 0.0f, -1.6f };          // on the floor ahead, where the hand reaches
    float way[3] = { item[0] - hand[0], item[1] - hand[1], item[2] - hand[2] };
    const float l = std::sqrt(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
    for (float& c : way) { c /= l; }
    float aim[3];
    AimDir(down, hand, eye, 0.5f, aim);
    CHECK(Off(down, way) > 30.0f);                        // the bare palm misses it even with the wider cone
    CHECK(Off(aim, way) < 30.0f);                         // the blended aim does not
    CHECK(std::fabs(aim[0] * aim[0] + aim[1] * aim[1] + aim[2] * aim[2] - 1.0f) < 1e-5f);
}

static void AimIsTheSameForBothHands()
{
    // mirrored hands, mirrored palms -> mirrored aims
    const float eye[3] = { 0.0f, 1.6f, 0.0f };
    const float hl[3] = { -0.2f, 1.2f, -0.4f }, hr[3] = { 0.2f, 1.2f, -0.4f };
    const float pl[3] = { 0.6f, -0.48f, -0.64f }, pr[3] = { -0.6f, -0.48f, -0.64f };
    float al[3], ar[3];
    AimDir(pl, hl, eye, 0.5f, al);
    AimDir(pr, hr, eye, 0.5f, ar);
    CHECK(std::fabs(al[0] + ar[0]) < 1e-6f && std::fabs(al[1] - ar[1]) < 1e-6f && std::fabs(al[2] - ar[2]) < 1e-6f);
}

static void AimFallsBackToThePalm()
{
    const float eye[3] = { 0.0f, 1.6f, 0.0f };
    const float hand[3] = { 0.0f, 1.6f, -0.5f };
    float aim[3];
    AimDir(kPalm, hand, nullptr, 0.5f, aim);              // no eye read
    CHECK(Off(aim, kPalm) < 0.1f);
    const float back[3] = { 0.0f, 0.0f, 1.0f };           // the palm faces the player: never aims past the hand
    AimDir(back, hand, eye, 0.5f, aim);
    CHECK(Off(aim, back) < 0.1f);
    const float side[3] = { 1.0f, 0.0f, 0.0f };           // square to the reach: the palm alone
    AimDir(side, hand, eye, 0.5f, aim);
    CHECK(Off(aim, side) < 0.1f);
    AimDir(kPalm, eye, eye, 0.5f, aim);                   // the hand at the eye: no line
    CHECK(Off(aim, kPalm) < 0.1f);
}

static void LitItemSurvivesAFastHand()
{
    const Params p = P();
    Machine m;
    m.Step(p, Open(0.0, A));
    In i = Open(kDt, A);
    i.handSpeed = 1.4f;
    Out o = m.Step(p, i);
    CHECK(o.s == State::Target && o.target == A && !o.changedTarget);
    i = Open(2 * kDt, B);                                 // a fast hand never lights a new one
    i.handSpeed = 1.4f;
    o = m.Step(p, i);
    CHECK(o.s == State::Idle && o.target == nullptr);
    Machine n;                                            // and a hand no longer free still drops it
    n.Step(p, Open(0.0, A));
    i = Open(kDt, A);
    i.handSpeed = 1.4f;
    i.handFree = false;
    CHECK(n.Step(p, i).s == State::Idle);
}

// GG2 (trace 20261221_1437; Jay: "let the squeezing hand take it from the other"): a squeeze takes the item the other hand only shows
static void SqueezeTakesFromTheOtherHand()
{
    const Params p = P();
    {
        Machine m;                                        // idle: the other hand showed A, so this hand never lit it
        In i = Open(0.0, A);
        i.grip = 0.7f;
        i.takeFromOther = true;
        const Out o = m.Step(p, i);
        CHECK(o.s == State::Locked && o.lockedNow && o.target == A);
    }
    {
        Machine m;                                        // without the flag a closed idle hand locks nothing
        In i = Open(0.0, A);
        i.grip = 0.7f;
        CHECK(m.Step(p, i).s == State::Idle);
    }
    {
        Machine m;                                        // the usual gates still apply
        In i = Open(0.0, A);
        i.grip = 0.7f;
        i.takeFromOther = true;
        i.enemyM = 0.8f;
        CHECK(m.Step(p, i).s != State::Locked);
        Machine n;
        i.enemyM = kNoEnemy;
        i.handFree = false;
        CHECK(n.Step(p, i).s != State::Locked);
    }
    {
        Machine m;                                        // a hand showing B squeezes toward A, which the other hand showed
        m.Step(p, Open(0.0, B));
        In i = Open(kDt, A);
        i.grip = 0.7f;
        i.takeFromOther = true;
        const Out o = m.Step(p, i);
        CHECK(o.s == State::Locked && o.lockedNow && o.target == A && o.changedTarget);
    }
}

// GG3 (trace 20261221_1455; Jay: "aim with the controller like the menu laser"): the pointer's forward carried into game world by the
// yaw the rig's own grip rotation holds
static void QAxis(double ax, double ay, double az, double deg, float q[4])
{
    const double l = std::sqrt(ax * ax + ay * ay + az * az), h = deg * kPi / 360.0, s = std::sin(h) / l;
    q[0] = static_cast<float>(ax * s); q[1] = static_cast<float>(ay * s); q[2] = static_cast<float>(az * s);
    q[3] = static_cast<float>(std::cos(h));
}

static void QMat(const float q[4], double m[9])
{
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    const double r[9] = { 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w),
                          2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
                          2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y) };
    for (int i = 0; i < 9; ++i) { m[i] = r[i]; }
}

static void PointerFollowsTheRigsYaw()
{
    for (double yawDeg = -170.0; yawDeg <= 170.0; yawDeg += 34.0) {
        const double c = std::cos(yawDeg * kPi / 180.0), s = std::sin(yawDeg * kPi / 180.0);
        const double ry[9] = { c, 0, s, 0, 1, 0, -s, 0, c };
        float grip[4], aim[4];
        QAxis(0.3, 1.0, -0.2, 40.0, grip);
        QAxis(1.0, 0.2, 0.1, -35.0, aim);                 // the pointer pitched down from the grip, as a real controller
        double g[9], a[9];
        QMat(grip, g);
        QMat(aim, a);
        float cw[9];
        for (int r = 0; r < 3; ++r) {
            for (int k = 0; k < 3; ++k) {
                cw[3 * r + k] = static_cast<float>(ry[3 * r] * g[k] + ry[3 * r + 1] * g[3 + k] + ry[3 * r + 2] * g[6 + k]);
            }
        }
        const double f[3] = { -a[2], -a[5], -a[8] };      // -Z of the pointer, tracking space
        float want[3];
        for (int r = 0; r < 3; ++r) { want[r] = static_cast<float>(ry[3 * r] * f[0] + ry[3 * r + 1] * f[1] + ry[3 * r + 2] * f[2]); }
        float out[3] = {};
        CHECK(PointerWorld(cw, grip, aim, out));
        CHECK(Off(out, want) < 0.05f);
    }
    float out[3];
    const float zero[9] = {};
    float grip[4] = { 0, 0, 0, 1 };
    CHECK(!PointerWorld(zero, grip, grip, out));          // no rig rotation: refused, the glue falls back to the palm
}

static void DropReturnsToIdle()
{
    const Params p = P();
    Machine m;
    m.Step(p, Open(0.0, A));
    m.Drop();
    CHECK(m.state() == State::Idle && m.target() == nullptr);
}

static void TargetNeedsOpenSteadyFreeHand()
{
    const Params p = P();
    {
        Machine m;
        const Out o = m.Step(p, Open(0.0, A));
        CHECK(o.s == State::Target);
        CHECK(o.target == A);
        CHECK(o.changedTarget);
    }
    {
        Machine m;
        In i = Open(0.0, A);
        i.handSpeed = 0.8f;
        CHECK(m.Step(p, i).s == State::Idle);
    }
    {
        Machine m;
        In i = Open(0.0, A);
        i.handFree = false;
        CHECK(m.Step(p, i).s == State::Idle);
    }
    {
        Machine m;
        In i = Open(0.0, A);
        i.climbOwns = true;
        CHECK(m.Step(p, i).s == State::Idle);
    }
    {
        Machine m;
        In i = Open(0.0, A);
        i.inReachTake = true;
        CHECK(m.Step(p, i).s == State::Idle);
    }
    {
        Machine m;
        In i = Open(0.0, A);
        i.grip = 0.6f;   // a closed hand never targets
        CHECK(m.Step(p, i).s == State::Idle);
    }
    {
        Machine m;
        CHECK(m.Step(p, Open(0.0, nullptr)).s == State::Idle);
    }
}

static void TargetFollowsPickAndDropsIt()
{
    const Params p = P();
    Machine m;
    m.Step(p, Open(0.0, A));
    Out o = m.Step(p, Open(kDt, B));
    CHECK(o.s == State::Target && o.target == B && o.changedTarget);
    o = m.Step(p, Open(2 * kDt, B));
    CHECK(o.s == State::Target && !o.changedTarget);
    o = m.Step(p, Open(3 * kDt, nullptr));
    CHECK(o.s == State::Idle && o.target == nullptr && o.changedTarget);
}

static Machine LockedOn(const Params& p, const void* id, double* t)
{
    Machine m;
    m.Step(p, Open(0.0, id));
    In i = Open(kDt, id);
    i.grip = 0.6f;
    m.Step(p, i);
    *t = kDt;
    return m;
}

static void SqueezeLocks()
{
    const Params p = P();
    Machine m;
    m.Step(p, Open(0.0, A));
    In i = Open(kDt, A);
    i.grip = 0.6f;
    Out o = m.Step(p, i);
    CHECK(o.s == State::Locked && o.lockedNow && o.target == A);
    // the lock holds the item even when the palm now points at another one, and lockedNow is said once
    i = Open(2 * kDt, B);
    i.grip = 0.6f;
    o = m.Step(p, i);
    CHECK(o.s == State::Locked && !o.lockedNow && o.target == A);
}

static void GripHysteresisHolds()
{
    const Params p = P();
    Machine m;
    m.Step(p, Open(0.0, A));
    In i = Open(kDt, A);
    i.grip = 0.45f;   // between release 0.4 and press 0.5: no lock, no drop
    Out o = m.Step(p, i);
    CHECK(o.s == State::Target && o.target == A);
    double t = 0.0;
    Machine l = LockedOn(p, A, &t);
    i = Open(t + kDt, A);
    i.grip = 0.45f;
    CHECK(l.Step(p, i).s == State::Locked);
}

static void NoLockWhenOtherOwnerInReach()
{
    const Params p = P();
    Machine m;
    m.Step(p, Open(0.0, A));
    In i = Open(kDt, A);
    i.grip = 0.6f;
    i.inReachTake = true;   // the in-reach take owns this squeeze
    const Out o = m.Step(p, i);
    CHECK(o.s == State::Idle && !o.lockedNow);
}

static void PullFlies()
{
    const Params p = P();
    double t = 0.0;
    Machine m = LockedOn(p, A, &t);
    In i = Open(t + kDt, A);
    i.grip = 0.9f;
    i.speedTowardHead = 1.2f;
    Out o = m.Step(p, i);
    CHECK(o.s == State::Flight && o.startFlight && o.flightT == 0.0f);
    const double t0 = t + kDt;
    i.speedTowardHead = 0.0f;
    i.tMs = t0 + 125.0;
    o = m.Step(p, i);
    CHECK(o.s == State::Flight && !o.startFlight && std::fabs(o.flightT - 0.5f) < 1e-4f);
    i.tMs = t0 + 250.0;
    o = m.Step(p, i);
    CHECK(o.s == State::Done && o.flightT == 1.0f && o.target == A);
    i.tMs = t0 + 260.0;
    o = m.Step(p, i);
    CHECK(o.s == State::Idle);   // the grip is still closed: no new target until the hand opens
}

static void PullWindowRemembersAPeak()
{
    const Params p = P();
    double t = 0.0;
    Machine m = LockedOn(p, A, &t);
    In i = Open(t + kDt, A);
    i.grip = 0.9f;
    i.speedTowardHead = 0.9f;   // below the threshold on every frame
    CHECK(m.Step(p, i).s == State::Locked);
    i.tMs += kDt;
    i.speedTowardHead = 0.95f;
    CHECK(m.Step(p, i).s == State::Locked);
    i.tMs += kDt;
    i.speedTowardHead = 1.05f;
    CHECK(m.Step(p, i).s == State::Flight);
}

static void SlowPullDoesNot()
{
    const Params p = P();
    double t = 0.0;
    Machine m = LockedOn(p, A, &t);
    In i = Open(t, A);
    i.grip = 0.9f;
    for (int k = 1; k <= 30; ++k) {
        i.tMs = t + k * kDt;
        i.speedTowardHead = 0.8f;
        CHECK(m.Step(p, i).s == State::Locked);
    }
}

static void OpenCancels()
{
    const Params p = P();
    double t = 0.0;
    Machine m = LockedOn(p, A, &t);
    In i = Open(t + kDt, A);
    i.grip = 0.3f;
    const Out o = m.Step(p, i);
    CHECK(o.s == State::Cancel && o.cancel && o.target == A);
}

static void LostTargetCancels()
{
    const Params p = P();
    {
        double t = 0.0;
        Machine m = LockedOn(p, A, &t);
        In i = Open(t + kDt, A);
        i.grip = 0.9f;
        i.targetAlive = false;
        CHECK(m.Step(p, i).s == State::Cancel);
    }
    {
        double t = 0.0;
        Machine m = LockedOn(p, A, &t);
        In i = Open(t + kDt, A);
        i.grip = 0.9f;
        i.speedTowardHead = 1.5f;
        CHECK(m.Step(p, i).s == State::Flight);
        i.tMs += kDt;
        i.targetAlive = false;
        CHECK(m.Step(p, i).s == State::Cancel);
    }
    {
        // a lit target that is gone just drops back to idle (nothing was locked)
        Machine m;
        m.Step(p, Open(0.0, A));
        In i = Open(kDt, A);
        i.targetAlive = false;
        const Out o = m.Step(p, i);
        CHECK(o.s == State::Idle && o.target == nullptr && o.changedTarget);
    }
}

static void EnemyBlocksLockAndFlight()
{
    const Params p = P();
    {
        Machine m;
        m.Step(p, Open(0.0, A));
        In i = Open(kDt, A);
        i.grip = 0.6f;
        i.enemyM = 1.0f;
        const Out o = m.Step(p, i);
        CHECK(o.s == State::Idle && !o.lockedNow);
    }
    {
        double t = 0.0;
        Machine m = LockedOn(p, A, &t);
        In i = Open(t + kDt, A);
        i.grip = 0.9f;
        i.speedTowardHead = 1.5f;
        i.enemyM = 1.0f;
        CHECK(m.Step(p, i).s == State::Locked);
        // the enemy steps back: the same pull (still in the window) now flies
        i.tMs += kDt;
        i.speedTowardHead = 0.0f;
        i.enemyM = 2.0f;
        CHECK(m.Step(p, i).s == State::Flight);
    }
}

static void OneItemOneHand()
{
    const Params p = P();
    Machine m;
    In i = Open(0.0, A);
    i.otherHandOwnsPick = true;
    CHECK(m.Step(p, i).s == State::Idle);
}

static void LockedLosesHandOrClimb()
{
    const Params p = P();
    {
        double t = 0.0;
        Machine m = LockedOn(p, A, &t);
        In i = Open(t + kDt, A);
        i.grip = 0.9f;
        i.climbOwns = true;
        CHECK(m.Step(p, i).s == State::Cancel);
    }
    {
        double t = 0.0;
        Machine m = LockedOn(p, A, &t);
        In i = Open(t + kDt, A);
        i.grip = 0.9f;
        i.handFree = false;
        CHECK(m.Step(p, i).s == State::Cancel);
    }
}

// ---- the flight's blend (spec §7 item 3: W(t) = Blend(W0, D.rel.placeLocal, ease(t))) - 3x4 rows, translation in [3] [7] [11] ----
static void RotY(double deg, const float t[3], float m[12])
{
    const double r = deg * kPi / 180.0;
    const float c = static_cast<float>(std::cos(r)), s = static_cast<float>(std::sin(r));
    const float v[12] = { c, 0, s, t[0], 0, 1, 0, t[1], -s, 0, c, t[2] };
    for (int i = 0; i < 12; ++i) { m[i] = v[i]; }
}
static bool Near12(const float a[12], const float b[12], float tol)
{
    for (int i = 0; i < 12; ++i) { if (std::fabs(a[i] - b[i]) > tol) { return false; } }
    return true;
}

static void BlendEndpoints()
{
    float M0[12], M1[12], o[12];
    const float ta[3] = { 0.3f, -1.0f, 2.0f }, tb[3] = { 2.0f, 0.5f, -1.0f };
    RotY(10.0, ta, M0);
    RotY(100.0, tb, M1);
    BlendRigid34(M0, M1, 0.0f, o);
    CHECK(Near12(o, M0, 1e-5f));
    BlendRigid34(M0, M1, 1.0f, o);
    CHECK(Near12(o, M1, 1e-5f));
}

static void BlendHalfway()
{
    float M0[12], M1[12], o[12], want[12];
    const float z[3] = { 0, 0, 0 }, tb[3] = { 2.0f, 0.0f, 0.0f }, mid[3] = { 1.0f, 0.0f, 0.0f };
    RotY(0.0, z, M0);
    RotY(90.0, tb, M1);
    RotY(45.0, mid, want);
    BlendRigid34(M0, M1, 0.5f, o);
    CHECK(Near12(o, want, 1e-5f));
}

static void BlendShortestPath()
{
    float M0[12], M1[12], o[12], want[12];
    const float z[3] = { 0, 0, 0 };
    RotY(0.0, z, M0);
    RotY(270.0, z, M1);   // = -90: the halfway pose is -45, never +135
    RotY(-45.0, z, want);
    BlendRigid34(M0, M1, 0.5f, o);
    CHECK(Near12(o, want, 1e-5f));
}

static void BlendStaysRigid()
{
    float M0[12], M1[12], o[12];
    const float ta[3] = { 0, 0, 0 }, tb[3] = { 1, 1, 1 };
    RotY(-170.0, ta, M0);
    RotY(170.0, tb, M1);
    for (int k = 0; k <= 10; ++k) {
        BlendRigid34(M0, M1, k / 10.0f, o);
        for (int r = 0; r < 3; ++r) {
            const float n = o[4 * r] * o[4 * r] + o[4 * r + 1] * o[4 * r + 1] + o[4 * r + 2] * o[4 * r + 2];
            CHECK(std::fabs(n - 1.0f) < 1e-4f);
        }
        const float d01 = o[0] * o[4] + o[1] * o[5] + o[2] * o[6];
        CHECK(std::fabs(d01) < 1e-4f);
    }
}

static void EaseIsSmoothAndClamped()
{
    CHECK(EaseSmooth(0.0f) == 0.0f);
    CHECK(EaseSmooth(1.0f) == 1.0f);
    CHECK(std::fabs(EaseSmooth(0.5f) - 0.5f) < 1e-6f);
    CHECK(EaseSmooth(-0.3f) == 0.0f);
    CHECK(EaseSmooth(1.7f) == 1.0f);
    CHECK(EaseSmooth(0.25f) < 0.25f);   // slow out of the start
    CHECK(EaseSmooth(0.75f) > 0.75f);   // slow into the hand
}

int main()
{
    BlendEndpoints();
    BlendHalfway();
    BlendShortestPath();
    BlendStaysRigid();
    EaseIsSmoothAndClamped();
    PickBestSmallestAngle();
    PickBestTieNearer();
    PickHeldKeepsTheLitItem();
    PickHeldSwitchesOnlyWhenClearlyNearer();
    AimBlendsPalmAndReach();
    AimIsTheSameForBothHands();
    AimFallsBackToThePalm();
    LitItemSurvivesAFastHand();
    SqueezeTakesFromTheOtherHand();
    DropReturnsToIdle();
    PointerFollowsTheRigsYaw();
    TargetNeedsOpenSteadyFreeHand();
    TargetFollowsPickAndDropsIt();
    SqueezeLocks();
    GripHysteresisHolds();
    NoLockWhenOtherOwnerInReach();
    PullFlies();
    PullWindowRemembersAPeak();
    SlowPullDoesNot();
    OpenCancels();
    LostTargetCancels();
    EnemyBlocksLockAndFlight();
    OneItemOneHand();
    LockedLosesHandOrClimb();
    std::printf("gravglove_logic_test: %d failure(s)\n", g_fail);
    return g_fail;
}
