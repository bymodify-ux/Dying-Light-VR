// padlayout_logic.h - WHICH BUTTONS DO WHAT ON WHICH CONTROLLER (Jay 2026-12-17: "designates headset controls for each type of headset /
// controller scheme ... The launcher should automatically detect the headset and set them accordingly"). Pure, shared by the mod and the launcher;
// tests/padlayout_logic_test.cpp. The controllers decide, not the headset: a Pimax or a Bigscreen is played with Index controllers as often as with
// its own, and the VR runtime tells the game which ones are in the hands. The headset's name is only the launcher's guess before the first game.
#pragma once
#include <cctype>
#include <string>

namespace padlayout {

enum Layout { kAuto = 0, kTouch, kIndex, kFrame, kCount };   // controller_layout's values; append only
// The same numbers as dlvr::ControllerProfile (controllers.h).
enum Profile { kProfileUnknown = 0, kProfileSimple, kProfileTouch, kProfileIndex, kProfileFrame };

inline const char* Word(int l) { return l == kIndex ? "index" : l == kFrame ? "frame" : l == kTouch ? "touch" : "auto"; }
inline Layout FromWord(const std::string& w) { return w == "index" ? kIndex : w == "frame" ? kFrame : w == "touch" ? kTouch : kAuto; }

inline Layout OfProfile(int p) { return p == kProfileFrame ? kFrame : p == kProfileIndex ? kIndex : p == kProfileTouch || p == kProfileSimple ? kTouch : kAuto; }

// The player's choice wins; else the left controller (the spare buttons are on it), else the right one, else what it was: a controller that fell
// asleep does not change the buttons. Nothing seen yet = the Quest buttons, which every controller has.
inline Layout Resolve(int setting, int leftProfile, int rightProfile, Layout last)
{
    if (setting > kAuto && setting < kCount) { return static_cast<Layout>(setting); }
    Layout l = OfProfile(leftProfile);
    if (l == kAuto) { l = OfProfile(rightProfile); }
    if (l == kAuto) { l = last; }
    return l == kAuto ? kTouch : l;
}

// The left bumper is the grappling hook / UV lamp. Without one the left trigger is.
inline bool GrappleOnBumper(Layout l, bool bumperThere) { return l == kFrame && bumperThere; }
// D-pad left reloads a gun in the left hand and lights a charge in it. Without a D-pad a short press of Y does.
inline bool LeftJobOnY(Layout l, bool dpadThere) { return l != kFrame || !dpadThere; }

// Where the left trigger is the grappling hook: a pull that began while the left hand held something (a gun's fore-end, a prop, an enemy, a vest
// item) never fires it, not even when the hand lets go during the pull. A pull that began free stays the rope's to the end.
// A weapon in the left hand owns the trigger (test 53): what began as its shot never ends as a grapple, whoever has the weapon by then. The other way round
// a pull that fired the rope stays the rope's; one that had hardly begun (under kPullReal: a finger resting on it) is the weapon's that arrives.
constexpr float kPullReal = 0.35f;       // also the gun's: leftfire.cpp takes no pull that was this deep before the gun came
struct Pull { bool down = false, blocked = false; };
// The gun's half: a pull that was there before the gun is not its shot. held = this hand has a gun now. True = the trigger counts for it.
struct GunPull { bool had = false, wait = false; };
inline bool StepGunPull(GunPull& g, bool held, float trigger)
{
    if (held && !g.had) { g.wait = trigger >= kPullReal; }
    if (!held || trigger < kPullReal) { g.wait = false; }
    g.had = held;
    return held && !g.wait;
}
inline float StepPull(Pull& p, float trigger, bool handBusy, bool weapon = false)
{
    const bool down = trigger > (p.down ? 0.05f : 0.10f);
    if (down && !p.down) { p.blocked = handBusy || weapon; }
    if (down && weapon && trigger < kPullReal) { p.blocked = true; }
    p.down = down;
    return down && p.blocked ? 0.0f : trigger;
}

// The launcher's guess from the names SteamVR keeps of the last headset. sure = that headset comes with these controllers.
struct Guess { Layout layout = kTouch; bool sure = false; };
inline Guess FromHeadset(const std::string& maker, const std::string& model)
{
    std::string t;
    for (char c : maker + " " + model) { t += static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
    const auto has = [&t](const char* w) { return t.find(w) != std::string::npos; };
    if (has("frame") || has("deckard")) { return { kFrame, true }; }   // SteamVR also calls the Steam Frame "Deckard MP"
    if (has("index")) { return { kIndex, true }; }
    if (has("quest") || has("oculus") || has("meta") || has("rift") || has("pico") || has("playstation") || has("sony")) { return { kTouch, true }; }
    if (has("bigscreen") || has("beyond") || has("vive") || has("htc")) { return { kIndex, false }; }   // base stations: mostly Index controllers
    return { kTouch, false };
}

}  // namespace padlayout
