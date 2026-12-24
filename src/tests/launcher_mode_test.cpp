// launcher_mode.h - the VR / flat switch and the executor with rollback (spec
// docs/superpowers/specs/2026-11-15-launcher-design.md section 8; plan Review Focus 3 and 4).
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "launcher_mode.h"

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

using namespace dlvr::launcher;

// An in-memory game folder. Paths compare case-insensitively, as on Windows.
struct FakeOps : IFileOps {
    std::map<std::string, std::string> files;   // lower path -> content
    std::map<std::string, std::string> release; // files.zip
    int actions = 0;
    int failAt = -1;          // the Nth file operation fails (0-based)
    int gameStartsAt = -1;    // GameRunning() turns true at the Nth check
    int checks = 0;
    std::string corruptOnMoveTo;   // a Move to this path lands with different bytes

    static std::string L(std::string s) { return detail::LowerPath(s); }
    bool Op(std::string* why) { if (actions++ == failAt) { *why = "Access is denied."; return false; } return true; }
    bool GameRunning() override { return gameStartsAt >= 0 && checks++ >= gameStartsAt; }
    bool CopyFromRelease(const std::string& rel, const std::string& to, std::string* why) override
    {
        if (!Op(why)) { return false; }
        const auto it = release.find(L(rel));
        if (it == release.end()) { *why = "not in the release"; return false; }
        files[L(to)] = it->second;
        return true;
    }
    bool Copy(const std::string& from, const std::string& to, std::string* why) override
    {
        if (!Op(why)) { return false; }
        if (!files.count(L(from))) { *why = "missing"; return false; }
        files[L(to)] = files[L(from)];
        return true;
    }
    bool Move(const std::string& from, const std::string& to, std::string* why) override
    {
        if (!Op(why)) { return false; }
        if (!files.count(L(from))) { *why = "missing"; return false; }
        files[L(to)] = L(to) == L(corruptOnMoveTo) ? std::string("garbage") : files[L(from)];
        files.erase(L(from));
        return true;
    }
    bool Write(const std::string& p, const std::string& text, std::string* why) override
    {
        if (!Op(why)) { return false; }
        files[L(p)] = text;
        return true;
    }
    bool Remove(const std::string& p, std::string* why) override
    {
        if (!Op(why)) { return false; }
        if (!p.empty() && p.back() == '/') {
            for (auto it = files.begin(); it != files.end();) {
                it = it->first.compare(0, p.size(), L(p)) == 0 ? files.erase(it) : std::next(it);
            }
        } else {
            files.erase(L(p));
        }
        return true;
    }
    std::string Md5(const std::string& p) override
    {
        const auto it = files.find(L(p));
        return it == files.end() ? std::string() : "md5:" + it->second;   // the content stands in for its hash
    }
    bool RunVcRedist(std::string*) override { return true; }
};

static Release Rel()
{
    Release r;
    std::string why;
    ParseRelease("# release=R1\n"
                 "11111111111111111111111111111111  LibOVRRT64_1.dll\n"
                 "11111111111111111111111111111111  xinput1_3.dll\n"
                 "11111111111111111111111111111111  DW/Data3.pak\n"
                 "11111111111111111111111111111111  DW_DLC24/DataDLC24_2.pak\n"
                 "11111111111111111111111111111111  dlvr/afw_keep_rift.txt\n"
                 "11111111111111111111111111111111  DW/dlvr_vars.scr\n"
                 "11111111111111111111111111111111  DW/dlvr_pp.mth\n"
                 "11111111111111111111111111111111  dlvr/flat_coop/DW_DLC24/DataDLC24_2.pak\n"
                 "11111111111111111111111111111111  dlvr/flat_coop/DW/dlvr_pp.mth\n"
                 "11111111111111111111111111111111  dlvr/flat_coop/DW/dlvr_binds.scr\n"
                 "11111111111111111111111111111111  dlvr/flat_coop/DW/dlvr_vars.scr\n",
                 "", &r, &why);
    return r;
}

static FakeOps VrInstall()
{
    FakeOps f;
    f.files = {{"libovrrt64_1.dll", "layer"}, {"xinput1_3.dll", "proxy"}, {"dw/data3.pak", "our data3"},
               {"dw_dlc24/datadlc24_2.pak", "hud pak"}, {"dlvr/afw_keep_rift.txt", "x"}, {"dw/dlvr_binds.scr", "binds"},
               {"dlvr/stock/dw/data3.pak", "stock data3"}, {"dlvr/ovr2xr.txt", "settings"}, {"dlvr/arm_fit.txt", "arms"},
               {"dyinglightgame.exe", "game"}, {"dw/data0.pak", "data0"}, {"dw/dlvr_vars.scr", "vr vars"}, {"dw/dlvr_pp.mth", "vr mth"},
               {"dw/dlvr_common_skills.xml", "skills"}, {"dlvr/flat_coop/dw_dlc24/datadlc24_2.pak", "stock-back pak"},
               {"dlvr/flat_coop/dw/dlvr_pp.mth", "flat mth"}, {"dlvr/flat_coop/dw/dlvr_binds.scr", "flat binds"},
               {"dlvr/flat_coop/dw/dlvr_vars.scr", "flat vars"}};
    return f;
}

static const char* kFlatRec = "release=R1\r\nmode=flat\r\nstore=STEAM\r\n";
static const char* kCoopRec = "release=R1\r\nmode=flatcoop\r\nstore=STEAM\r\n";
static const char* kVrRec = "release=R1\r\nmode=vr\r\nstore=STEAM\r\n";

// The files under a folder of the fake game, relative to it (what the launcher's ListFiles gives).
static std::vector<std::string> Under(const FakeOps& f, const std::string& dir)
{
    std::vector<std::string> v;
    for (const auto& kv : f.files) {
        if (kv.first.compare(0, dir.size(), dir) == 0) { v.push_back(kv.first.substr(dir.size())); }
    }
    return v;
}

static std::set<std::string> Present(const FakeOps& f)
{
    std::set<std::string> s;
    for (const auto& kv : f.files) { s.insert(kv.first); }
    return s;
}

static const char* kScr = "!OculusEnabled()               // enable support for Oculus\r\nVSync(0)\r\nOculusEnabled()\r\nMotionBlur(0)\r\n";

int main()
{
    const Release r = Rel();
    {   // RemoveOculusEnabled drops only the active line; the "!" reference line and everything else stay, CRLF kept
        CHECK(RemoveOculusEnabled(kScr) == "!OculusEnabled()               // enable support for Oculus\r\nVSync(0)\r\nMotionBlur(0)\r\n");
        CHECK(RemoveOculusEnabled("VSync(0)\n  OculusEnabled()  \nX(1)\n") == "VSync(0)\nX(1)\n");
        CHECK(RemoveOculusEnabled("VSync(0)\r\n") == "VSync(0)\r\n");
    }
    {   // to flat: every mod file out to dlvr/flat_off/, the stock Data3 back; dlvr/ settings untouched
        FakeOps f = VrInstall();
        const auto a = PlanToFlat(r, Present(f), {"DW/Data3.pak"}, kScr, "release=R1\r\nmode=flat\r\nstore=STEAM\r\n");
        const ExecResult x = ExecuteWithRollback(a, f);
        CHECK(x.ok);
        CHECK(f.files["dw/data3.pak"] == "stock data3");
        CHECK(!f.files.count("libovrrt64_1.dll") && !f.files.count("xinput1_3.dll") && !f.files.count("dw_dlc24/datadlc24_2.pak"));
        CHECK(f.files["dlvr/flat_off/libovrrt64_1.dll"] == "layer" && f.files["dlvr/flat_off/dw/data3.pak"] == "our data3");
        CHECK(f.files["dlvr/flat_off/dw/dlvr_binds.scr"] == "binds");
        CHECK(f.files["dlvr/ovr2xr.txt"] == "settings" && f.files["dlvr/arm_fit.txt"] == "arms");
        CHECK(f.files["dlvr/afw_keep_rift.txt"] == "x");   // dlvr/ files are not moved
        CHECK(f.files["<docs>/video.scr"].find("\nOculusEnabled()") == std::string::npos);
        CHECK(f.files["dlvr/launcher_installed.txt"].find("mode=flat") != std::string::npos);
        // and back to VR: the exact inverse
        std::set<std::string> flat;
        for (const auto& kv : f.files) {
            if (kv.first.compare(0, 14, "dlvr/flat_off/") == 0) { flat.insert(kv.first.substr(14)); }
        }
        const auto b = PlanToVr(flat, Present(f), true, "release=R1\r\nmode=vr\r\nstore=STEAM\r\n");
        CHECK(ExecuteWithRollback(b, f).ok);
        FakeOps want = VrInstall();
        for (const auto& kv : want.files) { CHECK(f.files[kv.first] == kv.second); }
        CHECK(f.files["dlvr/launcher_installed.txt"].find("mode=vr") != std::string::npos);
        for (const auto& kv : f.files) { CHECK(kv.first.compare(0, 14, "dlvr/flat_off/") != 0); }
    }
    {   // PathInMode: where a release file lies in each mode
        struct Row { const char *rel, *vr, *flat, *coop; };
        const Row rows[] = {
            {"dlvr/flat_coop/DW/dlvr_vars.scr", "dlvr/flat_coop/DW/dlvr_vars.scr", "dlvr/flat_coop/DW/dlvr_vars.scr", "DW/dlvr_vars.scr"},
            {"dlvr/afw_keep_rift.txt", "dlvr/afw_keep_rift.txt", "dlvr/afw_keep_rift.txt", "dlvr/afw_keep_rift.txt"},
            {"DW/Data3.pak", "DW/Data3.pak", "dlvr/flat_off/DW/Data3.pak", "DW/Data3.pak"},
            {"DW/dlvr_vars.scr", "DW/dlvr_vars.scr", "dlvr/flat_off/DW/dlvr_vars.scr", "dlvr/flat_off/DW/dlvr_vars.scr"},
            {"xinput1_3.dll", "xinput1_3.dll", "dlvr/flat_off/xinput1_3.dll", "dlvr/flat_off/xinput1_3.dll"}};
        for (const Row& w : rows) {
            CHECK(PathInMode(w.rel, Mode::Vr) == w.vr);
            CHECK(PathInMode(w.rel, Mode::Flat) == w.flat);
            CHECK(PathInMode(w.rel, Mode::FlatCoop) == w.coop);
        }
    }
    {   // Launch Flat (2026-12-24): VR -> flat -> flat co-op, and back; another mod's DataDLC24_2.pak is kept throughout
        for (const bool foreign : {false, true}) {
            FakeOps f = VrInstall();
            if (foreign) { f.files["dlvr/stock/dw_dlc24/datadlc24_2.pak"] = "another mod"; }
            const FakeOps start = f;
            CHECK(ExecuteWithRollback(PlanToFlat(r, Present(f), Under(f, "dlvr/stock/"), "", kFlatRec), f).ok);
            CHECK(!f.files.count("dw/dlvr_common_skills.xml") && f.files["dlvr/flat_off/dw/dlvr_common_skills.xml"] == "skills");
            const FakeOps flat = f;
            const auto in = PlanFlatToCoop(r, Present(f), kCoopRec);
            CHECK(in.size() == (foreign ? 8u : 7u));   // stock Data3 out, ours in, four files in (+ the other mod's pak out), the record
            // every single operation failing in turn: the folder is as before the switch
            for (int n = 0; n < static_cast<int>(in.size()); ++n) {
                FakeOps g = flat;
                g.actions = 0;
                g.failAt = n;
                CHECK(!ExecuteWithRollback(in, g).ok && g.files == flat.files);
            }
            CHECK(ExecuteWithRollback(in, f).ok);
            CHECK(f.files["dw/data3.pak"] == "our data3" && f.files["dlvr/stock/dw/data3.pak"] == "stock data3");
            CHECK(f.files["dw_dlc24/datadlc24_2.pak"] == "stock-back pak" && f.files["dw/dlvr_vars.scr"] == "flat vars");
            CHECK(f.files["dw/dlvr_pp.mth"] == "flat mth" && f.files["dw/dlvr_binds.scr"] == "flat binds");
            CHECK(!f.files.count("libovrrt64_1.dll") && !f.files.count("xinput1_3.dll"));
            CHECK(f.files["dlvr/flat_off/libovrrt64_1.dll"] == "layer" && f.files["dlvr/flat_off/dw/dlvr_vars.scr"] == "vr vars");
            CHECK(f.files["dlvr/launcher_installed.txt"] == kCoopRec);
            CHECK(!foreign || f.files["dlvr/stock/dw_dlc24/datadlc24_2.pak"] == "another mod");
            // every release file is where PathInMode says
            for (const auto& e : r.files) { CHECK(f.files.count(FakeOps::L(PathInMode(e.relPath, Mode::FlatCoop))) == 1); }
            const FakeOps coop = f;
            const auto out = PlanCoopToFlat(r, Present(f), Under(f, "dlvr/stock/"), kFlatRec);
            for (int n = 0; n < static_cast<int>(out.size()); ++n) {
                FakeOps g = coop;
                g.actions = 0;
                g.failAt = n;
                CHECK(!ExecuteWithRollback(out, g).ok && g.files == coop.files);
            }
            CHECK(ExecuteWithRollback(out, f).ok && f.files == flat.files);   // the exact inverse
            std::set<std::string> off;
            for (const auto& p : Under(f, "dlvr/flat_off/")) { off.insert(p); }
            CHECK(ExecuteWithRollback(PlanToVr(off, Present(f), false, kVrRec), f).ok);
            f.files.erase("dlvr/launcher_installed.txt");
            CHECK(f.files == start.files);
        }
    }
    {   // the player's own video settings in flat, the VR ones in VR (Jay 2026-12-24); each mode keeps what was changed in it
        const std::string scr = "<docs>/video.scr";
        const std::string own = "ExtraGameFov(0)\r\n", vr = "ExtraGameFov(20)\r\nOculusEnabled()\r\n";
        FakeOps f = VrInstall();
        f.files[scr] = vr;
        f.files["dlvr/launcher_video_flat.scr"] = own;
        const FakeOps start = f;
        const auto a = PlanToFlat(r, Present(f), Under(f, "dlvr/stock/"), f.files[scr], kFlatRec);
        for (int n = 0; n < static_cast<int>(a.size()); ++n) {   // any step failing: both files as before
            FakeOps g = start;
            g.failAt = n;
            CHECK(!ExecuteWithRollback(a, g).ok && g.files == start.files);
        }
        CHECK(ExecuteWithRollback(a, f).ok);
        CHECK(f.files[scr] == own && f.files["dlvr/launcher_video_vr.scr"] == vr && !f.files.count("dlvr/launcher_video_flat.scr"));
        f.files[scr] = "ExtraGameFov(5)\r\n";   // changed in the flat game
        std::set<std::string> off;
        for (const auto& p : Under(f, "dlvr/flat_off/")) { off.insert(p); }
        const FakeOps flat = f;
        const auto b = PlanToVr(off, Present(f), true, kVrRec);
        for (int n = 0; n < static_cast<int>(b.size()); ++n) {
            FakeOps g = flat;
            g.actions = 0;
            g.failAt = n;
            CHECK(!ExecuteWithRollback(b, g).ok && g.files == flat.files);
        }
        CHECK(ExecuteWithRollback(b, f).ok);
        CHECK(f.files[scr] == vr && f.files["dlvr/launcher_video_flat.scr"] == "ExtraGameFov(5)\r\n" && !f.files.count("dlvr/launcher_video_vr.scr"));
        // installed before this version: nothing of the player's to put back - the VR line out, and the two are apart from then on
        FakeOps o = start;
        o.files.erase("dlvr/launcher_video_flat.scr");
        CHECK(ExecuteWithRollback(PlanToFlat(r, Present(o), Under(o, "dlvr/stock/"), vr, kFlatRec), o).ok);
        CHECK(o.files[scr] == "ExtraGameFov(20)\r\n" && o.files["dlvr/launcher_video_vr.scr"] == vr);
        // video.scr missing (the game writes a new one): never a failed switch
        FakeOps m = start;
        m.files.erase(scr);
        CHECK(ExecuteWithRollback(PlanToFlat(r, Present(m), Under(m, "dlvr/stock/"), "", kFlatRec), m).ok && m.files[scr] == own);
        FakeOps w = flat;
        w.actions = 0;
        w.files.erase(scr);
        CHECK(ExecuteWithRollback(PlanToVr(off, Present(w), false, kVrRec), w).ok && w.files[scr] == vr);
    }
    {   // a release without the flat files, or one of the five not on disk -> nothing planned; leaving skips what is missing
        FakeOps f = VrInstall();
        CHECK(ExecuteWithRollback(PlanToFlat(r, Present(f), Under(f, "dlvr/stock/"), "", kFlatRec), f).ok);
        Release old = r;
        old.files.resize(5);
        CHECK(!HasFlatFiles(old) && HasFlatFiles(r));
        CHECK(PlanFlatToCoop(old, Present(f), kCoopRec).empty());
        for (const char* gone : {"dlvr/flat_off/dw/data3.pak", "dlvr/flat_coop/dw/dlvr_vars.scr"}) {
            FakeOps g = f;
            g.files.erase(gone);
            CHECK(PlanFlatToCoop(r, Present(g), kCoopRec).empty());
        }
        CHECK(ExecuteWithRollback(PlanFlatToCoop(r, Present(f), kCoopRec), f).ok);
        f.files.erase("dw/dlvr_vars.scr");
        CHECK(ExecuteWithRollback(PlanCoopToFlat(r, Present(f), Under(f, "dlvr/stock/"), kFlatRec), f).ok);
        CHECK(f.files["dw/data3.pak"] == "stock data3" && f.files["dlvr/flat_off/dw/data3.pak"] == "our data3");
    }
    {   // only the five files Launch Flat puts in play must be right: a damaged layer does not stop it
        CHECK(FlatFilesDamaged(r, {"LibOVRRT64_1.dll", "DW/dlvr_vars.scr"}).empty());
        CHECK(FlatFilesDamaged(r, {"LibOVRRT64_1.dll", "DW/Data3.pak"}) == std::vector<std::string>{"DW/Data3.pak"});
        CHECK(FlatFilesDamaged(r, {"dlvr/flat_coop/DW/dlvr_pp.mth"}).size() == 1);
    }
    {   // a failure at action 3 of the switch: stops, the completed moves are reversed, the file and the OS error named
        FakeOps f = VrInstall();
        const auto a = PlanToFlat(r, Present(f), {"DW/Data3.pak"}, "", "release=R1\r\nmode=flat\r\n");
        f.failAt = 2;
        const ExecResult x = ExecuteWithRollback(a, f);
        CHECK(!x.ok);
        CHECK(x.failedPath == a[2].relPath);
        CHECK(x.why.find("Access is denied.") != std::string::npos);
        CHECK(x.rolledBack.size() == 2);
        FakeOps want = VrInstall();
        for (const auto& kv : want.files) { CHECK(f.files[kv.first] == kv.second); }
    }
    {   // the game starts mid-switch (Review Focus 3): stop + roll back, naming DyingLightGame.exe
        FakeOps f = VrInstall();
        const auto a = PlanToFlat(r, Present(f), {"DW/Data3.pak"}, "", "release=R1\r\nmode=flat\r\n");
        f.gameStartsAt = 3;
        const ExecResult x = ExecuteWithRollback(a, f);
        CHECK(!x.ok && x.why.find("DyingLightGame.exe") != std::string::npos);
        FakeOps want = VrInstall();
        for (const auto& kv : want.files) { CHECK(f.files[kv.first] == kv.second); }
    }
    {   // a moved file whose bytes change in the move -> failure, named
        FakeOps f = VrInstall();
        f.corruptOnMoveTo = "dlvr/flat_off/xinput1_3.dll";
        const auto a = PlanToFlat(r, Present(f), {}, "", "release=R1\r\nmode=flat\r\n");
        const ExecResult x = ExecuteWithRollback(a, f);
        CHECK(!x.ok && x.failedPath == "xinput1_3.dll" && x.why.find("md5") != std::string::npos);
    }
    {   // an install copy checks its md5; the 5 s re-check names a vanished DLL (Review Focus 4); the record waits for it
        FakeOps f;
        f.release = {{"libovrrt64_1.dll", "layer"}};
        std::vector<LAction> a = {{LAct::Copy, "LibOVRRT64_1.dll", "LibOVRRT64_1.dll", "md5:layer", "", false},
                                  {LAct::WriteText, "dlvr/launcher_installed.txt", "", "", "release=R1\r\n", true}};
        CHECK(ExecuteWithRollback(a, f).ok);
        CHECK(!f.files.count("dlvr/launcher_installed.txt"));   // afterRecheck: not yet
        f.files.erase("libovrrt64_1.dll");                       // antivirus
        const auto gone = Recheck(a, f);
        CHECK(gone.size() == 1 && gone[0] == "LibOVRRT64_1.dll");
        f.files["libovrrt64_1.dll"] = "layer";
        CHECK(Recheck(a, f).empty());
        CHECK(ExecuteAfterRecheck(a, f).ok && f.files.count("dlvr/launcher_installed.txt"));
        // a copy that lands with the wrong bytes fails at once
        FakeOps g;
        g.release = {{"libovrrt64_1.dll", "other"}};
        CHECK(!ExecuteWithRollback(a, g).ok);
    }
    {   // a failed delete keeps the OS's own reason (S02 item 2)
        FakeOps f = VrInstall();
        f.failAt = 0;
        const ExecResult x = ExecuteWithRollback({{LAct::Delete, "xinput1_3.dll", "", "", "", false}}, f);
        CHECK(!x.ok && x.why.find("Access is denied.") != std::string::npos);
    }
    std::printf("launcher_mode_test: %d failure(s)\n", g_fail);
    return g_fail;
}
