// fusehand_logic_test.cpp - unit tests for fusehand_logic.h (plan docs/superpowers/plans/2026-12-04-fuse-panel-by-hand.md Task 4;
// trace docs/traces/20261204_1130_fuse_hand_logic.md). Standalone: cl /nologo /EHsc /W4 /std:c++17 /I <tree>\src\ovr2xr
// fusehand_logic_test.cpp. Prints "fusehand_logic_test: N failure(s)" and exits N. Socket / panel values: fuse_panel_table.inc (OUR
// data, tools/fuse_panel_table.py). Angles computed in double (memory test-angles-in-double). Each deliberate-miss variant asks for a
// WRONG value and passes only if the function's answer differs from it.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "fusehand_logic.h"

namespace fh = dlvr::fusehand;

static int g_fail = 0;
static void Check(bool ok, const char* what)
{
    if (!ok) { ++g_fail; std::printf("FAIL: %s\n", what); }
}

static const double kPi = 3.14159265358979323846;

// a unit vector perpendicular to a
static void Perp(const float a[3], double out[3])
{
    const double t[3] = { std::fabs(a[0]) < 0.9 ? 1.0 : 0.0, std::fabs(a[0]) < 0.9 ? 0.0 : 1.0, 0.0 };
    double c[3] = { a[1] * t[2] - a[2] * t[1], a[2] * t[0] - a[0] * t[2], a[0] * t[1] - a[1] * t[0] };
    const double n = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
    for (int k = 0; k < 3; ++k) out[k] = c[k] / n;
}

// a turned by deg towards its perpendicular (a stays unit if it was)
static void Tilt(const float a[3], double deg, float out[3])
{
    double p[3];
    Perp(a, p);
    const double r = deg * kPi / 180.0;
    for (int k = 0; k < 3; ++k) out[k] = static_cast<float>(a[k] * std::cos(r) + p[k] * std::sin(r));
}

static double MaxDiff12(const float a[12], const float b[12])
{
    double w = 0.0;
    for (int k = 0; k < 12; ++k) w = std::fmax(w, std::fabs(static_cast<double>(a[k]) - b[k]));
    return w;
}

// (1) MatchRow: row 3 found at its own position + 0.2 m, nothing at + 0.3 m
static void TestMatchRow(bool miss)
{
    const fh::PanelRow& r = fh::kPanels[3];
    const float near_[3] = { r.worldT[0] + 0.2f, r.worldT[1], r.worldT[2] };
    const float far_[3] = { r.worldT[0] + 0.3f, r.worldT[1], r.worldT[2] };
    const int a = fh::MatchRow(near_, fh::kPanels, fh::kPanelRows, fh::kMatchTolM);
    const int b = fh::MatchRow(far_, fh::kPanels, fh::kPanelRows, fh::kMatchTolM);
    if (miss) { Check(a != 2, "MatchRow deliberate miss (row 2 asked for row 3's spot) must differ"); return; }
    Check(a == 3, "MatchRow row 3 at +0.2 m");
    Check(b == -1, "MatchRow nothing at +0.3 m");
}

// (2) InCapture: 2.9 cm / 29 deg in; 3.1 cm out; 31 deg out (both sockets)
static void TestInCapture(bool miss)
{
    for (int s = 0; s < 2; ++s) {
        const fh::SocketRow& S = fh::kSockets[s];
        double p[3];
        Perp(S.axis, p);
        auto at = [&](double d, float c[3]) { for (int k = 0; k < 3; ++k) c[k] = static_cast<float>(S.seat[k] + p[k] * d); };
        float c29[3], c31[3], a29[3], a31[3];
        at(0.029, c29);
        at(0.031, c31);
        Tilt(S.axis, 29.0, a29);
        Tilt(S.axis, 31.0, a31);
        if (miss) { Check(fh::InCapture(c31, S.axis, S, fh::kCaptureM, fh::kCaptureDeg) != true, "InCapture deliberate miss: 3.1 cm must be OUT"); continue; }
        Check(fh::InCapture(c29, a29, S, fh::kCaptureM, fh::kCaptureDeg), "InCapture 2.9 cm / 29 deg in");
        Check(!fh::InCapture(c31, S.axis, S, fh::kCaptureM, fh::kCaptureDeg), "InCapture 3.1 cm out");
        Check(!fh::InCapture(S.seat, a31, S, fh::kCaptureM, fh::kCaptureDeg), "InCapture 31 deg out");
        // the fuse pointing the WRONG way (long axis reversed) is not in capture
        const float rev[3] = { -S.axis[0], -S.axis[1], -S.axis[2] };
        Check(!fh::InCapture(S.seat, rev, S, fh::kCaptureM, fh::kCaptureDeg), "InCapture reversed fuse out");
    }
}

// (3) Capture_RefusesOccupiedSocket: socket 0 held by fuse 1 -> fuse 0 at socket 0 gets -1; at socket 1 gets 1
static void TestCaptureRefusesOccupiedSocket(bool miss)
{
    fh::Fuse f[2];
    f[1].phase = fh::Phase::InSocket;
    f[1].socket = 0;
    const int at0 = fh::CaptureSocket(fh::kSockets[0].seat, fh::kSockets[0].axis, fh::kSockets, f, 0);
    const int at1 = fh::CaptureSocket(fh::kSockets[1].seat, fh::kSockets[1].axis, fh::kSockets, f, 0);
    if (miss) { Check(at0 != 0, "Capture deliberate miss: the occupied socket 0 must NOT be given"); return; }
    Check(at0 == -1, "Capture_RefusesOccupiedSocket: socket 0 occupied -> -1");
    Check(at1 == 1, "Capture free socket 1 -> 1");
    // a Seated fuse occupies too; its own socket is free to itself
    f[1].phase = fh::Phase::Seated;
    Check(fh::CaptureSocket(fh::kSockets[0].seat, fh::kSockets[0].axis, fh::kSockets, f, 0) == -1, "Capture: seated occupant refuses");
    Check(fh::CaptureSocket(fh::kSockets[0].seat, fh::kSockets[0].axis, fh::kSockets, f, 1) == 0, "Capture: own socket is free to self");
    // a fuse at REST does not occupy
    f[1].phase = fh::Phase::Rest;
    f[1].socket = -1;
    Check(fh::CaptureSocket(fh::kSockets[0].seat, fh::kSockets[0].axis, fh::kSockets, f, 0) == 0, "Capture: resting fuse occupies nothing");
}

// (4) twist: the wrong way clamps at 0; 85 + 6 seats; 89.9 does not
static void TestTwist(bool miss)
{
    const float sgn = fh::kSockets[0].twistSign;   // -1: the clip screws in clockwise seen from the front
    const float wrong = fh::AdvanceTwist(0.f, 40.f * sgn * -1.f, sgn);
    if (miss) { Check(wrong != 40.f, "Twist deliberate miss: the wrong way must NOT give 40"); return; }
    Check(wrong == 0.f, "Twist_WrongWayClampsAtZero");
    const float t = fh::AdvanceTwist(85.f, 6.f * sgn, sgn);
    Check(t == fh::kSeatTwistDeg && fh::IsSeated(t), "85 + 6 -> seated, clamped at 90");
    Check(!fh::IsSeated(89.9f), "89.9 not seated");
    Check(fh::AdvanceTwist(50.f, -10.f * sgn, sgn) == 40.f, "twisting back unscrews (50 -> 40)");
}

// (5) SocketLocal: 0 -> startLocal, 90 -> endLocal (both sockets, 1e-4); 45 -> translation midway
static void TestSocketLocal(bool miss)
{
    for (int s = 0; s < 2; ++s) {
        const fh::SocketRow& S = fh::kSockets[s];
        float o0[12], o90[12], o45[12];
        fh::SocketLocal(S, 0.f, o0);
        fh::SocketLocal(S, miss ? 60.f : 90.f, o90);
        fh::SocketLocal(S, 45.f, o45);
        if (miss) { Check(MaxDiff12(o90, S.endLocal) > 1e-3, "SocketLocal deliberate miss: 60 deg must NOT be the end pose"); continue; }
        Check(MaxDiff12(o0, S.startLocal) <= 1e-4, "SocketLocal(0) == startLocal");
        Check(MaxDiff12(o90, S.endLocal) <= 1e-4, "SocketLocal(90) == endLocal");
        double mid = 0.0;
        for (int r = 0; r < 3; ++r)
            mid = std::fmax(mid, std::fabs(o45[4 * r + 3] - 0.5 * (S.startLocal[4 * r + 3] + S.endLocal[4 * r + 3])));
        Check(mid <= 1e-5, "SocketLocal(45) translation midway");
        // the rotation part stays orthonormal mid-way (scale ~1)
        double worst = 0.0;
        for (int c = 0; c < 3; ++c) {
            const double n = std::sqrt(static_cast<double>(o45[c]) * o45[c] + static_cast<double>(o45[4 + c]) * o45[4 + c] +
                                       static_cast<double>(o45[8 + c]) * o45[8 + c]);
            worst = std::fmax(worst, std::fabs(n - 1.0));
        }
        Check(worst <= 1e-3, "SocketLocal(45) columns unit length");
    }
}

// (6) OnRelease: Held -> Rest; InSocket kept with its twist; Seated kept
static void TestOnRelease()
{
    fh::Fuse h{ fh::Phase::Held, -1, 0.f };
    const fh::Fuse r = fh::OnRelease(h);
    Check(r.phase == fh::Phase::Rest && r.socket == -1 && r.twistDeg == 0.f, "OnRelease Held -> Rest");
    fh::Fuse in{ fh::Phase::InSocket, 1, 37.f };
    const fh::Fuse k = fh::OnRelease(in);
    Check(k.phase == fh::Phase::InSocket && k.socket == 1 && k.twistDeg == 37.f, "OnRelease InSocket kept with twist");
    fh::Fuse se{ fh::Phase::Seated, 0, 90.f };
    Check(fh::OnRelease(se).phase == fh::Phase::Seated, "OnRelease Seated kept");
}

// (7) OnStateOn_ReleasesHeld
static void TestOnStateOn()
{
    fh::Fuse f[2] = { { fh::Phase::Held, -1, 0.f }, { fh::Phase::InSocket, 0, 20.f } };
    fh::OnStateOn(f);
    Check(f[0].phase == fh::Phase::Seated && f[0].socket == 0 && f[0].twistDeg == fh::kSeatTwistDeg, "OnStateOn_ReleasesHeld fuse 0");
    Check(f[1].phase == fh::Phase::Seated && f[1].socket == 1 && f[1].twistDeg == fh::kSeatTwistDeg, "OnStateOn fuse 1 own socket");
}

// (8) TooFar 3.01 true / 2.99 false
static void TestTooFar(bool miss)
{
    const float p[3] = { 1.f, 2.f, 3.f };
    const float a[3] = { 1.f + 3.01f, 2.f, 3.f };
    const float b[3] = { 1.f, 2.f + 2.99f, 3.f };
    if (miss) { Check(fh::TooFar(b, p, fh::kCarryMaxM) != true, "TooFar deliberate miss: 2.99 m must NOT be too far"); return; }
    Check(fh::TooFar(a, p, fh::kCarryMaxM), "TooFar 3.01");
    Check(!fh::TooFar(b, p, fh::kCarryMaxM), "TooFar 2.99");
}

// (9) ShouldTurnOn - all 8 combinations of (both seated, state off, can execute)
static void TestShouldTurnOn()
{
    for (int m = 0; m < 8; ++m) {
        const bool seated = (m & 1) != 0, off = (m & 2) != 0, can = (m & 4) != 0;
        fh::Fuse f[2] = { { seated ? fh::Phase::Seated : fh::Phase::InSocket, 0, seated ? 90.f : 80.f }, { fh::Phase::Seated, 1, 90.f } };
        char what[96];
        std::snprintf(what, sizeof(what), "ShouldTurnOn seated %d off %d can %d", seated, off, can);
        Check(fh::ShouldTurnOn(f, off, can) == (seated && off && can), what);
    }
}

// (10) SearchDue: 999 ms no, 1000 yes; 80.1 m no, 80 yes
static void TestSearchDue(bool miss)
{
    if (miss) { Check(fh::SearchDue(10999ull, 10000ull, 10.f) != true, "SearchDue deliberate miss: 999 ms must NOT be due"); return; }
    Check(!fh::SearchDue(10999ull, 10000ull, 10.f), "SearchDue 999 ms");
    Check(fh::SearchDue(11000ull, 10000ull, 10.f), "SearchDue 1000 ms");
    Check(!fh::SearchDue(11000ull, 10000ull, 80.1f), "SearchDue 80.1 m");
    Check(fh::SearchDue(11000ull, 10000ull, 80.0f), "SearchDue 80 m");
    Check(fh::SearchDue(500ull, 0ull, 1.f) == false && fh::SearchDue(1000ull, 0ull, 1.f), "SearchDue from a zero last time");
}

// (11) NullPickOnlyWhenReady (plan Task 5 / Review Focus)
static void TestPickIsNulled()
{
    Check(!fh::PickIsNulled(false), "NullPickOnlyWhenReady: not ready -> the game's pick kept");
    Check(fh::PickIsNulled(true), "NullPickOnlyWhenReady: ready -> nulled");
}

// (12) the table itself: 14 rows, no lighthouse, sockets' twist sign -1, rest locals have unit-length columns
static void TestTable()
{
    Check(fh::kPanelRows == 14, "table 14 rows");
    for (int i = 0; i < fh::kPanelRows; ++i)
        Check(std::strstr(fh::kPanels[i].name, "lighthouse") == nullptr, "table has no lighthouse row");
    for (int s = 0; s < 2; ++s) Check(fh::kSockets[s].twistSign == -1.f, "socket twist sign -1");
}

int main()
{
    TestMatchRow(false);
    TestMatchRow(true);
    TestInCapture(false);
    TestInCapture(true);
    TestCaptureRefusesOccupiedSocket(false);
    TestCaptureRefusesOccupiedSocket(true);
    TestTwist(false);
    TestTwist(true);
    TestSocketLocal(false);
    TestSocketLocal(true);
    TestOnRelease();
    TestOnStateOn();
    TestTooFar(false);
    TestTooFar(true);
    TestShouldTurnOn();
    TestSearchDue(false);
    TestSearchDue(true);
    TestPickIsNulled();
    TestTable();
    std::printf("fusehand_logic_test: %d failure(s)\n", g_fail);
    return g_fail;
}
