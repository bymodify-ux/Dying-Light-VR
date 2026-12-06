// launcher_launch.h - the command that starts the game per store (spec 8, 12.5; Epic / GOG untested).
#include <cstdio>
#include <string>

#include "launcher_launch.h"

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

using namespace dlvr::launcher;
using dlvr::setup::Store;

int main()
{
    {
        const LaunchCmd c = LaunchFor(Store::Steam, L"D:\\Steam\\Dying Light", "", "", L"");
        CHECK(c.file == L"steam://rungameid/239140" && c.viaShell && c.args.empty());
    }
    {
        const LaunchCmd c = LaunchFor(Store::Epic, L"D:\\Epic\\DyingLight", "Fox", "", L"");
        CHECK(c.file == L"com.epicgames.launcher://apps/Fox?action=launch&silent=true" && c.viaShell);
    }
    {   // Epic with no AppName: nothing to run, and it says why
        const LaunchCmd c = LaunchFor(Store::Epic, L"D:\\Epic\\DyingLight", "", "", L"");
        CHECK(c.file.empty() && c.why.find("Epic") != std::string::npos);
    }
    {
        const LaunchCmd c = LaunchFor(Store::Gog, L"E:\\GOG\\Dying Light", "", "1207658997", L"C:\\GOG Galaxy\\GalaxyClient.exe");
        CHECK(c.file == L"C:\\GOG Galaxy\\GalaxyClient.exe" && !c.viaShell);
        CHECK(c.args == L"/command=runGame /gameId=1207658997 /path=\"E:\\GOG\\Dying Light\"");
    }
    {   // GOG without Galaxy: the exe itself (GOG builds carry no launcher DRM)
        const LaunchCmd c = LaunchFor(Store::Gog, L"E:\\GOG\\Dying Light", "", "1207658997", L"");
        CHECK(c.file == L"E:\\GOG\\Dying Light\\DyingLightGame.exe" && !c.viaShell);
    }
    {   // unknown store: the exe
        const LaunchCmd c = LaunchFor(Store::Unknown, L"F:\\Games\\DL", "", "", L"");
        CHECK(c.file == L"F:\\Games\\DL\\DyingLightGame.exe");
    }
    {   // Epic manifests: the main game's AppName; a DLC manifest (AppName != MainGameAppName) and other games refused
        std::string app;
        CHECK(EpicAppName(R"({"DisplayName": "Dying Light Enhanced Edition", "AppName": "Fox", "MainGameAppName": "Fox"})", &app));
        CHECK(app == "Fox");
        CHECK(!EpicAppName(R"({"DisplayName": "Dying Light - Hellraid", "AppName": "FoxDLC1", "MainGameAppName": "Fox"})", &app));
        CHECK(!EpicAppName(R"({"DisplayName": "Other Game", "AppName": "X"})", &app));
        CHECK(!EpicAppName("{not json", &app));
        CHECK(EpicAppName("\xEF\xBB\xBF{\"DisplayName\": \"Dying Light\", \"AppName\": \"Fox\"}", &app) && app == "Fox");
    }
    {   // the Epic PREVIEW launcher's installations.jsonl - a tester's file (2026-12-01), shape kept, long fields trimmed
        const std::string f =
            "{\"version\":1,\"writtenAt\":\"2026-11-30T17:23:30Z\",\"entries\":6}\n"
            "{\"installationId\":\"643B\",\"complete\":true,\"dir\":\"C:\\\\Games\\\\DyingLight\",\"namespace\":\"2c42\",\"itemId\":\"c747\","
            "\"artifactId\":\"f653\",\"version\":\"FOLL_1.55.1\",\"parentInstallationId\":\"F7A6\",\"sidecar\":{\"revision\":0},"
            "\"launchCommand\":\"\",\"launchExecutable\":\"\"}\n"
            "{\"installationId\":\"AD22\",\"dir\":\"C:\\\\Games\\\\Fortnite\",\"namespace\":\"fn\",\"itemId\":\"4fe7\",\"artifactId\":\"Fortnite\","
            "\"launchExecutable\":\"FortniteGame/Binaries/Win64/FortniteBootstrapper.exe\"}\n"
            "{\"installationId\":\"F7A6\",\"complete\":true,\"dir\":\"C:\\\\Games\\\\DyingLight\",\"platform\":\"Windows\",\"namespace\":\"2c42\","
            "\"itemId\":\"9421\",\"artifactId\":\"04a5\",\"version\":\"DL_1.55.1\",\"tags\":[\"\"],\"sidecar\":{\"revision\":0},"
            "\"launchCommand\":\"\",\"launchExecutable\":\"DyingLightGame.exe\"}\r\n"
            "{\"installationId\":\"AD22\",\"dir\":\"C:\\\\Games\\\\Fortnite\",\"namespace\":\"fn\",\"dependencyConfig\":{\"entries\":{\"x\":"
            "{\"namespace\":\"fn\"}}},\"launchExecutable\":\"FortniteGame/Binaries/Win64/FortniteBootstrapper.exe\"}\n";
        const auto v = EpicPreviewInstalls(f);
        CHECK(v.size() == 1);
        CHECK(v.size() == 1 && v[0].dir == "C:\\Games\\DyingLight" && v[0].launchId == "2c42:9421:04a5");
        const LaunchCmd c = LaunchFor(Store::Epic, L"C:\\Games\\DyingLight", v.empty() ? "" : v[0].launchId, "", L"");
        CHECK(c.file == L"com.epicgames.launcher://apps/2c42:9421:04a5?action=launch&silent=true" && c.viaShell);
        // MADE TO MISS: a DLC record (parentInstallationId set) and a look-alike exe name are refused
        CHECK(EpicPreviewInstalls("{\"installationId\":\"A\",\"dir\":\"D:\\\\DL\",\"namespace\":\"n\",\"itemId\":\"i\",\"artifactId\":\"a\","
                                  "\"parentInstallationId\":\"B\",\"launchExecutable\":\"DyingLightGame.exe\"}\n").empty());
        CHECK(EpicPreviewInstalls("{\"installationId\":\"A\",\"dir\":\"D:\\\\DL\",\"namespace\":\"n\",\"itemId\":\"i\",\"artifactId\":\"a\","
                                  "\"launchExecutable\":\"DyingLightGame.exe.bak\"}\n").empty());
        // a path prefix and any case are the same exe
        CHECK(EpicPreviewInstalls("{\"installationId\":\"A\",\"dir\":\"D:\\\\DL\",\"namespace\":\"n\",\"itemId\":\"i\",\"artifactId\":\"a\","
                                  "\"launchExecutable\":\"bin/DYINGLIGHTGAME.EXE\"}").size() == 1);
        // APPENDED: a later record for the same id replaces the earlier - here it moved the game, then it stopped matching
        const std::string moved =
            "{\"installationId\":\"A\",\"dir\":\"D:\\\\Old\",\"namespace\":\"n\",\"itemId\":\"i\",\"artifactId\":\"a\",\"launchExecutable\":\"DyingLightGame.exe\"}\n"
            "{\"installationId\":\"A\",\"dir\":\"E:\\\\New\",\"namespace\":\"n\",\"itemId\":\"i\",\"artifactId\":\"a\",\"launchExecutable\":\"DyingLightGame.exe\"}\n";
        const auto m = EpicPreviewInstalls(moved);
        CHECK(m.size() == 1 && m[0].dir == "E:\\New");
        CHECK(EpicPreviewInstalls(moved + "{\"installationId\":\"A\",\"dir\":\"E:\\\\New\",\"launchExecutable\":\"\"}\n").empty());
        // a missing id part, malformed lines, an empty file
        CHECK(EpicPreviewInstalls("{\"installationId\":\"A\",\"dir\":\"D:\\\\DL\",\"namespace\":\"n\",\"itemId\":\"\",\"artifactId\":\"a\","
                                  "\"launchExecutable\":\"DyingLightGame.exe\"}\n").empty());
        CHECK(EpicPreviewInstalls("{not json\n\n[1,2]\n").empty());
        CHECK(EpicPreviewInstalls("").empty());
        CHECK(EpicPreviewInstalls("\xEF\xBB\xBF{\"installationId\":\"A\",\"dir\":\"D:\\\\DL\",\"namespace\":\"n\",\"itemId\":\"i\",\"artifactId\":\"a\","
                                  "\"launchExecutable\":\"DyingLightGame.exe\"}").size() == 1);
    }
    {
        std::string id;
        CHECK(GogIdFromInfoName("goggame-1207658997.info", &id) && id == "1207658997");
        CHECK(!GogIdFromInfoName("goggame-.info", &id));
        CHECK(!GogIdFromInfoName("goggame-12a.info", &id));
        CHECK(!GogIdFromInfoName("readme.txt", &id));
    }
    std::printf("launcher_launch_test: %d failure(s)\n", g_fail);
    return g_fail;
}
