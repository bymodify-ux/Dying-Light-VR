// The whole-file md5 of the Data3.pak this build ships, and the verdict the bootstrap exports (DlvrData3State).
// Jay 2026-10-18: "Md5 + refuse AFW if wrong" - a stock Data3 (a tester's, docs/BETA-FINDINGS-2026-10-18.md section 2) has no keep-RIFT,
// so AFW's held eye is cleared to black (INV-375). pakgen's "FIXED v1" check covers only three entries; this covers the file.
// HAND-MAINTAINED: equal to tools/make_setup_pkg.py's GAME_FILES pin for DW\Data3.pak. make_setup_pkg.py REFUSES to package
// when this, its pin and the staged pak disagree, so a rebuilt Data3 cannot ship with a stale value here.
// No Windows, no logging, so src/src/tests/data3_md5_test.cpp compiles it on its own.
#pragma once

static const char* const kFixedData3Md5 = "c06ecfe43bd7a5631015c93afae4ce0e";   // Physics Fork V1.3 = 645c51cc + 1.2.7's line in varlist_main.scr, !include( "dlvr_vars.scr" ) (Launch Flat puts the game's own values back with it); was 645c51cc = local test 16 = ec2395c8 + brick_a (concrete block, reason 53) in dlvr_clutter.scr and its `use` line in dynamic_objects_settings.scr; ec2395c8 = test 48 = 5afafe84 + one row (shoping_cart_b, for prop_cart) in dlvr_clutter.scr (188 -> 189); 5afafe84 = test 43 = 25031c30 with 10 heavy / heap rows out of dlvr_clutter.scr (198 -> 188); test 41 = 28611d5d with 15 loot-container rows out of dlvr_clutter.scr (213 -> 198); was 28611d5d = test 32 = b546fa2a + PROPS' static clutter (5 entries appended under data/scripts/dynamicobjects/: dlvr_clutter.scr + the game's 4 dynamic_objects_settings*.scr with `import "dlvr_clutter.scr"` / `use dlvr_clutter();` - tools/propphys/make_clutter.py, generated at packaging, never committed); was b546fa2a = 2026-12-13 1.2 RELEASE pak = a1c9e41f + the tutorial_hints.scr change below, the PRSZM TEST quests OUT (Jay: "Leave it out"; trace 20261213_2030); was bb4bf4c2 = 2026-12-13 + data/scripts/tutorials/tutorial_hints.scr (OUR Data0's + `Disabled();` in Tutorial_PrologueNMTutorialJumpButton only - the "Hold the Jump Button" time-freeze popup; Jay: "I'd only like to disable that one specifically"; trace 20261213_1950); was d3b4b111 = 2026-12-09 TEST + PRSZM Interior_02 blackout (2 quest .xml; trace 20261209_1730 - revert or keep on Jay's word before any release); was a1c9e41f = 2026-12-07 + the AFW storm-flash marker in render_loop.ppfx (one _LUM_32x16 bind under If f_pp_lightning_on; PureDark's swap, trace 20261207_1105); was 6cef73ec = 1.1 = 2026-12-06 Better DL GORE with the STOCK meat chunks (Jay after RUN GORE1: "change the meat chunks back to how they were"; trace 20261206_1608); was 5eb35bd8 = Better DL GORE (TEST - Jay keeps it or not after the run): + the mod's 10 data/characters/*.bel + humanai.pre (Data0 + the 3 gore switches only, no skin pool) (trace 20261206_1552); was e17c42db = 2026-12-06 Better Dying Light port: + inventory.scr (stacks 999), assortment_sets.scr (10 ammo packs), default_levels.xml (backpack 12), inventory_gen / inventory_special ammo 999 (trace 20261206_1419); was b887906f = 2026-12-06 + data/scripts/weatherdata.scr + dw_weather_def.scr (weather at any hour, 10-minute game hour; trace 20261206_1151); was 935318518 = 2026-11-24 (208) + per-eye reflection history (render_loop.ppfx; trace 20261124_2050); was 60556476 = 2026-11-22 (74) + data/panel/boxed_light_15.fm (U+E075 = the grip glyph; trace 20261122_1740); the GG1 test remap b4c70b1b dropped; was 394248e7 (2026-10-31 (6) Melee_VRShove)

// DlvrData3State() values. 0 = not checked yet.
static const int kData3Ours       = 1;
static const int kData3NotOurs    = -1;
static const int kData3Unreadable = -2;

// got = the pak's md5 as hex (either case); readable = the file was read whole.
inline int Data3Verdict(bool readable, const char* got)
{
    if (!readable || !got) { return kData3Unreadable; }
    const char* want = kFixedData3Md5;
    for (; *want; ++want, ++got) {
        char c = *got;
        if (c >= 'A' && c <= 'F') { c = static_cast<char>(c - 'A' + 'a'); }
        if (c != *want) { return kData3NotOurs; }
    }
    return *got == '\0' ? kData3Ours : kData3NotOurs;
}
