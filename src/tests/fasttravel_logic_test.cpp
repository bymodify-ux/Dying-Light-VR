// Standalone unit test for src_beta/src/ovr2xr/fasttravel_logic.h - NOT part of the DLL build.
// Fast travel's pure decisions (plan docs/superpowers/plans/2026-12-06-fast-travel.md Task 4, spec docs/SPEC-FAST-TRAVEL-2026-12-06.md;
// trace docs/traces/20261206_1650_fast_travel_logic.md): the landing-table match, the icon position test, the byte-pattern check,
// the 850 ms hold on left X, and the fade / close / move / fade order with its cancel. Exit code = failures.
#include "fasttravel_logic.h"

#include <cmath>
#include <cstdio>

using namespace dlvr::fasttravel;

static int g_fail = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);          \
            ++g_fail;                                                            \
        }                                                                        \
    } while (0)

// Bar_Site's active marker (OUR slums.exp, tools/ft_landing_table.py) on two maps at the same coordinates.
static const LandingRow kRows[] = {
    { "old_town", { 541.9f, 129.9f, 57.4f }, "other_map_sp", { 1.0f, 2.0f, 3.0f }, 3.0f },
    { "slums", { 541.9f, 129.9f, 57.4f }, "Bar_Site_Safezone::SafeZone_sp_bar_site", { 539.3f, 129.9f, 69.6f }, 12.47f },
};

static void MatchRowPicksSameMapWithinTol()
{
    CHECK(MatchRow("SLUMS", { 542.3f, 129.9f, 57.4f }, kRows, 2, kMatchTolM) == 1);
    CHECK(MatchRow("slums", { 543.5f, 129.9f, 57.4f }, kRows, 2, kMatchTolM) == -1);   // 1.6 m
    CHECK(MatchRow("old_town", { 541.9f, 129.9f, 57.4f }, kRows, 2, kMatchTolM) == 0);
    CHECK(MatchRow("wasteland", { 541.9f, 129.9f, 57.4f }, kRows, 2, kMatchTolM) == -1);
    CHECK(MatchRow(nullptr, { 541.9f, 129.9f, 57.4f }, kRows, 2, kMatchTolM) == -1);
}

static void NonFiniteIconIsNoCandidate()
{
    CHECK(!Finite({ NAN, 0.0f, 0.0f }));
    CHECK(!Finite({ 0.0005f, 0.0f, 0.0002f }));   // +929440 refuses (0,0,0)
    CHECK(Finite({ 541.9f, 129.9f, 57.4f }));
    CHECK(!Finite({ INFINITY, 1.0f, 1.0f }));
}

static void MaskedMatchHonoursWildcards()
{
    const unsigned char mem[] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x8B, 0x05, 0xFB, 0xCE, 0x2E, 0x01 };
    CHECK(MaskedMatch(mem, "40 53 48 83 EC 50 48 8B 05 ?? ?? ?? ??"));
    CHECK(!MaskedMatch(mem, "40 53 48 83 EC 40"));
    CHECK(!MaskedMatch(mem, "40 5Z"));   // a malformed token never matches
    CHECK(!MaskedMatch(mem, ""));        // an empty pattern proves nothing
}

static void HoldFiresOnceAfter850()
{
    HoldTimer h;
    int a = 0;
    h.Update(true, &a, false, 0);   // the candidate appears with X released
    h.Update(true, &a, true, 0);    // press
    CHECK(!h.TakeFired());
    h.Update(true, &a, true, 849);
    CHECK(!h.TakeFired());
    CHECK(h.Fill() > 0.99f && h.Fill() < 1.0f);
    h.Update(true, &a, true, 850);
    CHECK(h.TakeFired());
    CHECK(!h.TakeFired());
    h.Update(true, &a, true, 2000);   // still held: no second fire
    CHECK(!h.TakeFired());
}

static void HoldResetsOnCandidateChange()
{
    HoldTimer h;
    int a = 0, b = 0;
    h.Update(true, &a, false, 0);
    h.Update(true, &a, true, 0);
    h.Update(true, &a, true, 600);
    h.Update(true, &b, true, 600);
    CHECK(h.Fill() == 0.0f);
    h.Update(true, &b, true, 850);
    CHECK(!h.TakeFired());
    h.Update(false, nullptr, true, 900);   // no candidate
    CHECK(h.Fill() == 0.0f);
    CHECK(!h.TakeFired());
}

static void HoldNeedsFreshPress()
{
    HoldTimer h;
    int a = 0;
    h.Update(true, &a, true, 0);   // X already down when the candidate appears
    for (uint64_t t = 0; t <= 2000; t += 50) {
        h.Update(true, &a, true, t);
    }
    CHECK(!h.TakeFired());
    CHECK(h.Fill() == 0.0f);
    h.Update(true, &a, false, 2001);   // release
    h.Update(true, &a, true, 2002);    // fresh press
    h.Update(true, &a, true, 2851);
    CHECK(!h.TakeFired());
    h.Update(true, &a, true, 2852);
    CHECK(h.TakeFired());
    h.Update(true, &a, false, 2900);   // release after a fire: the next press arms again
    h.Update(true, &a, true, 2901);
    h.Update(true, &a, true, 3751);
    CHECK(h.TakeFired());
}

static void TravelSeqOrder()
{
    TravelSeq s;
    CHECK(!s.Busy());
    CHECK(s.Start(0) == Step::FadeOut);
    CHECK(s.Busy());
    CHECK(s.Tick(849) == Step::None);
    CHECK(s.Tick(850) == Step::CloseMap);
    CHECK(s.Tick(851) == Step::Move);
    CHECK(s.Tick(852) == Step::FadeIn);
    CHECK(s.Tick(853) == Step::None);
    CHECK(!s.Busy());
}

static void CancelOnHideRunsFadeIn()
{
    TravelSeq s;
    CHECK(s.Start(0) == Step::FadeOut);
    CHECK(s.OnHide() == Step::FadeIn);   // the player closed the map during the wait (time 400)
    for (uint64_t t = 400; t <= 2000; t += 100) {
        CHECK(s.Tick(t) != Step::Move);
    }
    CHECK(!s.Busy());
}

static void OwnCloseIsNotACancel()
{
    TravelSeq s;
    CHECK(s.Start(0) == Step::FadeOut);
    CHECK(s.Tick(850) == Step::CloseMap);
    CHECK(s.OnHide() == Step::None);     // the hide our own close caused
    CHECK(s.Tick(851) == Step::Move);
    CHECK(s.OnHide() == Step::None);     // a late hide after the move changes nothing
    CHECK(s.Tick(852) == Step::FadeIn);
}

static void StartWhileBusyIsRefused()
{
    TravelSeq s;
    CHECK(s.Start(0) == Step::FadeOut);
    CHECK(s.Start(10) == Step::None);    // a second fire mid-travel starts nothing
    CHECK(s.Tick(850) == Step::CloseMap);   // the wait still counts from the first Start
    CHECK(s.OnHide() == Step::None);
    CHECK(s.OnHide() == Step::None);
    TravelSeq idle;
    CHECK(idle.OnHide() == Step::None);  // a hide with no travel is nothing
    CHECK(idle.Tick(5000) == Step::None);
}

int main()
{
    MatchRowPicksSameMapWithinTol();
    NonFiniteIconIsNoCandidate();
    MaskedMatchHonoursWildcards();
    HoldFiresOnceAfter850();
    HoldResetsOnCandidateChange();
    HoldNeedsFreshPress();
    TravelSeqOrder();
    CancelOnHideRunsFadeIn();
    OwnCloseIsNotACancel();
    StartWhileBusyIsRefused();
    std::printf("fasttravel_logic_test: %d failure(s)\n", g_fail);
    return g_fail;
}
