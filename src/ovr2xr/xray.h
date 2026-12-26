// xray.h - the game's bone-breaking x-ray and its short slow motion, for ANY hit of ours (plan 2026-12-15-one-sword-one-rifle-one-hold.md section 11).
#pragma once

namespace dlvr {

extern int FistXray;      // fist_xray_rate: how often a bare punch shows it (xray::Often, 0 = off). In the menu
extern bool ThrowXray;    // throw_xray: what is thrown or kicked into an enemy, and live charges. Hidden
extern bool PropXray;     // prop_xray: a prop thrown, swung or dropped shows it by chance (xray::Percent). Hidden

// Show it on this enemy: at = where it was hit (world), blow = the way the blow went (any length), mps = how fast, by = xray::By. It shows only: the damage
// is the caller's, and comes first. Call it once per hit, with a living enemy or one this hit has just killed. False = not shown, *why says why. Game thread.
bool XrayStrike(void* ai, void* player, const float at[3], const float blow[3], float mps, int by, const char** why);

}  // namespace dlvr
