// padlayout.cpp - see padlayout.h.
#include "padlayout.h"

#include <windows.h>

#include <atomic>
#include <cstdio>

#include "../common/log.h"
#include "../common/padlayout_logic.h"
#include "controllers.h"
#include "headpose.h"   // XrSystemNameNow

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

bool LayerFile(const char* leaf, char* out, size_t cch);   // ovr2xr.cpp: a file in the dlvr folder
bool UtilityBumperWanted();                               // ovr2xr.cpp: vr_utility_bumper

int ControllerLayout = 0;
int CaptureButton = 0;

static_assert(static_cast<int>(kControllerProfileTouch) == padlayout::kProfileTouch && static_cast<int>(kControllerProfileIndex) == padlayout::kProfileIndex &&
              static_cast<int>(kControllerProfileFrame) == padlayout::kProfileFrame, "padlayout_logic.h keeps the same numbers");

namespace {
std::atomic<int> g_seenNow{ padlayout::kAuto };
std::atomic<int> g_layout{ padlayout::kAuto };   // the grapple's code asks from the game thread

// What the launcher shows on its Controls page. Only what was really in the hands, never the player's own choice.
void Tell(padlayout::Layout seen)
{
    char path[MAX_PATH] = {};
    FILE* f = nullptr;
    if (!LayerFile("headset.txt", path, sizeof(path)) || fopen_s(&f, path, "wb") != 0 || !f) { LOG("[LAYOUT] headset.txt could not be written"); return; }
    std::fprintf(f, "controllers=%s\nruntime=%s\n", padlayout::Word(seen), XrSystemNameNow());
    std::fclose(f);
}
}  // namespace

const char* PadLayoutSeenName()
{
    const int l = g_seenNow.load();
    return l == padlayout::kFrame ? "Steam Frame" : l == padlayout::kIndex ? "Valve Index" : l == padlayout::kTouch ? "Quest / Pico / Pimax type" : nullptr;
}

void PadLayoutPoll()
{
    const int l = GetControllerProfile(kLeftHand), r = GetControllerProfile(kRightHand);
    const padlayout::Layout was = static_cast<padlayout::Layout>(g_layout.load());
    static padlayout::Layout s_seen = padlayout::kAuto;   // pad thread only
    const bool any = padlayout::OfProfile(l) != padlayout::kAuto || padlayout::OfProfile(r) != padlayout::kAuto;
    const padlayout::Layout seen = any ? padlayout::Resolve(padlayout::kAuto, l, r, s_seen) : s_seen;
    if (seen != s_seen) { s_seen = seen; g_seenNow.store(seen); Tell(seen); }
    const padlayout::Layout now = padlayout::Resolve(ControllerLayout, l, r, s_seen);
    if (now != was) {
        g_layout.store(now);
        LOG("[LAYOUT] buttons: %s (%s; controllers seen: %s, left profile %d, right %d; runtime \"%s\")", padlayout::Word(now),
            ControllerLayout ? "chosen by the player" : "automatic", padlayout::Word(s_seen), l, r, XrSystemNameNow());
    }
}

bool UtilityBumperOn()
{
    bool b = false;
    return UtilityBumperWanted() && padlayout::GrappleOnBumper(static_cast<padlayout::Layout>(g_layout.load()), GetControllerBumper(kLeftHand, b));
}

bool LeftJobOnY()
{
    bool b = false;
    return padlayout::LeftJobOnY(static_cast<padlayout::Layout>(g_layout.load()), GetControllerDpad(kDpadLeft, b));
}

}  // namespace dlvr
