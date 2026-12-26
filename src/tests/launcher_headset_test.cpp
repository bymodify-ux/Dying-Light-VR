// launcher_headset_test.cpp - launcher_headset.h
#include "../launcher/launcher_headset.h"
#include <cstdio>
using namespace dlvr::launcher;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
int main()
{
    std::string a, b;
    CHECK(SteamVrHeadset("{\"LastKnown\": {\"HMDManufacturer\": \"Valve\", \"HMDModel\": \"Steam Frame\"}}", &a, &b) && a == "Valve" && b == "Steam Frame");
    CHECK(!SteamVrHeadset("{\"steamvr\": {}}", &a, &b) && !SteamVrHeadset("", &a, &b) && !SteamVrHeadset("{broken", &a, &b));
    CHECK(RuntimeName("d:\\steam\\steamapps\\common\\steamvr\\steamxr_win64.json") == "SteamVR");
    CHECK(RuntimeName("c:\\program files\\oculus\\support\\oculus-runtime\\oculus_openxr_64.json") == "Meta Link");
    CHECK(RuntimeName("c:\\program files\\virtual desktop streamer\\openxr\\virtualdesktop-openxr.json") == "Virtual Desktop" && RuntimeName("").empty());
    CHECK(SeenControllers("controllers=frame\nruntime=x\n") == padlayout::kFrame && SeenControllers("runtime=x\r\ncontrollers=index\r\n") == padlayout::kIndex);
    CHECK(SeenControllers("") == padlayout::kAuto && SeenControllers("controllers=odd") == padlayout::kAuto && SeenControllers("controllers=touch") == padlayout::kTouch);
    CHECK(AutomaticLayout(padlayout::kAuto, { padlayout::kIndex, true }) == padlayout::kIndex && AutomaticLayout(padlayout::kTouch, { padlayout::kIndex, true }) == padlayout::kTouch);
    std::printf("%s: %d failure(s)\n", g_fail ? "FAILED" : "PASSED", g_fail);
    return g_fail;
}
