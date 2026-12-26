// neareyes_logic.h: hidden at once when the view would cut it, back only when it stays clear. Replays the V1.2 session of 2026-12-19.
#include <cstdio>
#include <initializer_list>
#include "../ovr2xr/neareyes_logic.h"
static int g_n = 0, g_fail = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
using namespace neareyes;
struct Ev { uint64_t ms; int mm; };   // each switch the old code logged: from here on the gap reads this
static const Ev kLamp[] = { {0,63}, {6055,142}, {6153,92}, {6167,134}, {7264,97}, {7279,165}, {7347,91}, {7358,162}, {7567,95}, {7580,199}, {7682,73}, {7694,175}, {7820,74}, {7881,155}, {8746,94}, {8951,132}, {9015,94}, {9125,149}, {9181,89}, {10582,131}, {12086,100}, {17327,166}, {17482,100}, {17857,136}, {20126,85}, {20869,132}, {21803,97}, {21947,134}, {26536,99}, {31294,151}, {49803,100}, {50137,133}, {50956,96}, {51126,134}, {51170,95}, {51319,140}, {51432,91}, {51565,135}, {52847,99}, {52864,149}, {57213,100}, {57625,138} };
static const Ev kHammer[] = { {7227,99}, {7264,206}, {7279,97}, {7347,220}, {7358,82}, {7482,138}, {7501,72}, {7547,153}, {7580,91}, {7682,178}, {7694,94}, {7820,215}, {7881,89}, {7949,130}, {16437,85}, {16569,135}, {54174,97}, {54198,155}, {54243,69}, {54265,154} };
static const Ev kDynamite[] = { {19126,99}, {19838,135}, {20092,94}, {20126,150}, {21003,94}, {21084,130}, {21357,98}, {21448,134}, {21657,99}, {21769,131}, {23750,94}, {23782,137}, {24038,97}, {26028,130}, {50394,100}, {50771,135} };

template <int N> static void Replay(const char* name, const Ev (&e)[N], int maxSwitches)
{
    State s;
    bool oldOff = false;
    int oldSw = 0, newSw = 0, quick = 0;
    uint64_t lastSw = 0;
    int i = 0;
    for (uint64_t t = e[0].ms; t <= e[N - 1].ms + 5000; t += 11) {
        while (i + 1 < N && e[i + 1].ms <= t) { ++i; }
        const float gap = e[i].mm * 0.001f;
        const bool o = gap < (oldOff ? 0.13f : 0.1005f);   // (the log rounds 99.6 mm to 100)
        if (o != oldOff) { ++oldSw; oldOff = o; }
        const bool was = s.off;
        const bool off = Step(s, true, gap < 0.1005f ? gap - 0.001f : gap, t);
        CHECK(!(gap < 0.1005f && !off));                   // what the gate is for: never drawn while the view would cut it
        if (off != was) { ++newSw; if (lastSw && !off && t - lastSw < kClearMs) { ++quick; } lastSw = t; }
    }
    std::printf("%s: %d switches before, %d now\n", name, oldSw, newSw);
    CHECK(newSw <= maxSwitches);
    CHECK(newSw * 2 <= oldSw + 1);
    CHECK(quick == 0);
}

int main()
{
    Replay("lamp", kLamp, 20);
    Replay("hammer", kHammer, 8);
    Replay("dynamite", kDynamite, 8);
    State s;
    CHECK(!Step(s, true, 0.5f, 1000));
    CHECK(Step(s, true, 0.099f, 1011));                                       // at once
    for (uint64_t t = 1022; t < 1400; t += 11) { CHECK(Step(s, true, 0.2f, t)); }
    CHECK(!Step(s, true, 0.2f, 1430));                                        // clear for 0.4 s
    CHECK(Step(s, true, 0.09f, 1600) && s.wait == 2 * kClearMs);              // again at once, and then for longer
    CHECK(Step(s, true, 0.2f, 1700) && Step(s, true, 0.12f, 1900) && s.held == 1);
    CHECK(Step(s, true, 0.2f, 2000) && Step(s, true, 0.2f, 2290) && Step(s, true, 0.2f, 2500) && Step(s, true, 0.2f, 2790) && !Step(s, true, 0.2f, 2801));
    for (int i = 0; i < 9; ++i) { Step(s, true, 0.05f, 2900 + i * 5000); for (uint64_t t = 0; t < 1700; t += 100) { Step(s, true, 0.2f, 2950 + i * 5000 + t); } CHECK(!s.off && s.wait <= kClearMaxMs); }
    // in the hand for a while: judged afresh when it is back on the chest
    s = State{};
    CHECK(Step(s, true, 0.05f, 1000) && !Step(s, true, 0.15f, 6000));
    CHECK(Step(s, true, 0.05f, 12000));
    // the camera gone for a moment: it stays hidden; for long: drawn
    CHECK(Step(s, false, 0.0f, 12200) && Step(s, false, 0.0f, 12400) && Step(s, false, 0.0f, 12700) && Step(s, false, 0.0f, 13000) && !Step(s, false, 0.0f, 13100));
    CHECK(Step(s, true, NAN, 13200) == false);
    // UL2: does a camera one update behind the chest make the log's numbers? 6.3 m/s (dlvr_physics.log 12:35:49), 57 updates a second: 110 mm a step.
    // The lamp and the hammer are fixed to the chest; the eye moves with it. A newer camera is there at every sixth update only.
    for (int mode = 0; mode < 3; ++mode) {   // 0 always this update's camera, 1 always the last one's, 2 mixed
        Track lamp, hammer;
        int old_ = 0, caught = 0, other = 0, both = 0;
        float lampNear = 9.0f, lampFar = 0.0f, hamNear = 9.0f, hamFar = 0.0f;
        for (int u = 1; u < 60; ++u) {
            const float step = 0.110f, body = u * step;
            const bool fresh = mode == 0 || (mode == 2 && u % 6 == 0);
            const float eye[3] = { fresh ? body : body - step, 0.0f, 0.0f };
            const float pl[3] = { body + 0.026f, 0.0935f, 0.0f }, ph[3] = { body - 0.2035f, 0.032f, 0.0f };
            const auto dist = [&eye](const float p[3]) { return std::sqrt((p[0] - eye[0]) * (p[0] - eye[0]) + p[1] * p[1] + p[2] * p[2]); };
            const float gl = dist(pl), gh = dist(ph);
            const uint64_t now = 1000 + static_cast<uint64_t>(u) * 17;
            const Moved a = Follow(lamp, gl, eye, pl, now), b = Follow(hammer, gh, eye, ph, now);
            lampNear = std::fmin(lampNear, gl); lampFar = std::fmax(lampFar, gl); hamNear = std::fmin(hamNear, gh); hamFar = std::fmax(hamFar, gh);
            for (const Moved* m : { &a, &b }) { old_ += m->why == Jump::CameraOld; caught += m->why == Jump::CameraCaughtUp; other += m->why == Jump::BodyMoved; }
            both += a.why != Jump::None && b.why != Jump::None;
        }
        std::printf("camera %s: lamp %.0f..%.0f mm, hammer %.0f..%.0f mm, %d turns taken\n", mode == 0 ? "current" : mode == 1 ? "one behind" : "mixed", lampNear * 1000.0f,
                    lampFar * 1000.0f, hamNear * 1000.0f, hamFar * 1000.0f, both);
        if (mode < 2) { CHECK(old_ + caught + other == 0); continue; }
        CHECK(both == 18 && old_ == 18 && caught == 18 && other == 0);
        CHECK(std::fabs(lampNear - 0.097f) < 0.005f && std::fabs(lampFar - 0.165f) < 0.005f && std::fabs(hamNear - 0.097f) < 0.005f && std::fabs(hamFar - 0.206f) < 0.005f);
    }
    {   // not a jump: far away, a pause, a slow change; a real turn of the body has its own name
        Track t;
        const float e0[3] = {}, e1[3] = { 0.01f, 0.0f, 0.0f }, p0[3] = {}, p1[3] = { 0.1f, 0.0f, 0.0f };
        CHECK(Follow(t, 0.5f, e0, p0, 1000).why == Jump::None && Follow(t, 0.3f, e1, p1, 1010).why == Jump::None);
        CHECK(Follow(t, 0.1f, e0, p0, 2000).why == Jump::None && Follow(t, 0.14f, e1, p1, 2010).why == Jump::None);
        CHECK(Follow(t, 0.08f, e0, p0, 2020).why == Jump::BodyMoved);
    }
    std::printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
