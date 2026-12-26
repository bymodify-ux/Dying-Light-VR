// skillpatch_logic_test - trace docs/traces/20261202_1145_skill_unlock.md (K7). Standalone:
//   cl /nologo /EHsc /W4 /std:c++17 skillpatch_logic_test.cpp            the built-in cases
//   skillpatch_logic_test.exe <common_skills.xml>                         + the five against a copy of OUR Data0 file
// Prints "skillpatch_logic_test: N failure(s)" and exits N.
#include "../bootstrap/skillpatch_logic.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

namespace {
int g_fail = 0;
void Check(bool ok, const char* what)
{
    if (!ok) { ++g_fail; std::printf("FAIL: %s\n", what); }
}
bool Has(const std::string& s, const std::string& t) { return s.find(t) != std::string::npos; }

// The shapes of OUR Data0 common_skills.xml (CRLF, tabs, level_req before / after skill_req).
const std::string kXml =
    "<skills>\r\n"
    "\t<skill id=\"runningprof1\" cat=\"runner\" tier=\"4\" max_level=\"1\" desc_params=\"x\" skill_points=\"1\" skill_points_type=\"Runner\">\r\n"
    "\t\t<level_req  type=\"Runner\" value=\"5\"/>\t\t\r\n"
    "\t\t<effect id=\"JumpOverAvailable\" change=\"1\"/>\r\n"
    "\t</skill>\r\n"
    "\t<skill id=\"runningprof2\" cat=\"runner\" tier=\"13\" max_level=\"1\" desc_params=\"x\" skill_points=\"1\" skill_points_type=\"Runner\">\r\n"
    "\t\t<level_req  type=\"Runner\" value=\"12\"/>\r\n"
    "\t\t<effect id=\"MaxFitness\" change=\"0.75\"/>\r\n"
    "\t</skill>\r\n"
    "\t<skill id=\"WallRun\" cat=\"runner\" tier=\"18\" max_level=\"1\" desc_params=\"tictac;M:WallRun\" skill_points=\"1\" skill_points_type=\"Runner\">\r\n"
    "\t\t<level_req type=\"Runner\" value=\"13\"/>\r\n"
    "\t\t<skill_req id=\"runningprof2\"/>\r\n"
    "\t\t<effect id=\"WallJumpBackEnabled\" change=\"1\"/>\r\n"
    "\t</skill>\r\n"
    "\t<skill id=\"UltimateRunner\" cat=\"runner\" tier=\"21\" max_level=\"1\" desc_params=\"x\" skill_points=\"1\" skill_points_type=\"Runner\">\r\n"
    "        <skill_req id=\"runningprof2\"/>\r\n"
    "\t\t<level_req type=\"Runner\" value=\"24\"/>\r\n"
    "\t\t<effect id=\"InfiniteFitness\" change=\"1\"/>\r\n"
    "\t</skill>\r\n"
    "\t<skill id=\"StatusHook\" cat=\"status\" tier=\"5\" max_level=\"1\" desc_params=\"x\" skill_points=\"1\" skill_points_type=\"Status\">\r\n"
    "\t\t<level_req type=\"Status\" value=\"12\"/>\r\n"
    "\t\t<effect id=\"CanUseHook\" change=\"1\"/>\r\n"
    "\t</skill>\r\n"
    "\t<skill id=\"Slide\" cat=\"runner\" tier=\"2\" max_level=\"1\" desc_params=\"slide\" skill_points=\"1\" skill_points_type=\"Runner\">\r\n"
    "\t\t<level_req type=\"Runner\" value=\"3\"/>\r\n"
    "\t\t<effect id=\"SlideAvailable\" change=\"1\"/>\r\n"
    "\t</skill>\r\n"
    "</skills>\r\n";

void CheckPatched(const std::string& in, const std::string& out, const char* label)
{
    using namespace dlvr::skillpatch;
    char buf[256];
    for (int i = 0; i < kSkillCount; ++i) {
        const std::string open = std::string("<skill id=\"") + kSkillIds[i] + "\"";
        const size_t a = out.find(open);
        const size_t b = a == std::string::npos ? a : out.find("</skill>", a);
        std::snprintf(buf, sizeof(buf), "%s: %s present", label, kSkillIds[i]);
        Check(a != std::string::npos && b != std::string::npos, buf);
        if (a == std::string::npos || b == std::string::npos) { continue; }
        const std::string block = out.substr(a, b - a);
        std::snprintf(buf, sizeof(buf), "%s: %s has no level_req", label, kSkillIds[i]);
        Check(!Has(block, "level_req"), buf);
        std::snprintf(buf, sizeof(buf), "%s: %s costs 0", label, kSkillIds[i]);
        Check(Has(block, "skill_points=\"0\""), buf);
    }
    // the prerequisites stay
    const size_t w = out.find("<skill id=\"WallRun\"");
    Check(w != std::string::npos && out.find("<skill_req id=\"runningprof2\"/>", w) < out.find("</skill>", w),
          "WallRun keeps its skill_req");
    const size_t u = out.find("<skill id=\"UltimateRunner\"");
    Check(u != std::string::npos && out.find("<skill_req id=\"runningprof2\"/>", u) < out.find("</skill>", u),
          "UltimateRunner keeps its skill_req");
    // a skill NOT in the set is byte-identical (Slide keeps its rank requirement and cost)
    const std::string slideOpen = "<skill id=\"Slide\"";
    const size_t si = in.find(slideOpen), so = out.find(slideOpen);
    if (si != std::string::npos) {
        const std::string sIn = in.substr(si, in.find("</skill>", si) - si);
        const std::string sOut = so == std::string::npos ? std::string() : out.substr(so, out.find("</skill>", so) - so);
        std::snprintf(buf, sizeof(buf), "%s: Slide untouched", label);
        Check(sIn == sOut, buf);
    }
    // line endings: no stray CR or LF left by a removed line
    std::snprintf(buf, sizeof(buf), "%s: no blank line left behind", label);
    Check(!Has(out, "\r\n\r\n\t\t<effect id=\"JumpOverAvailable\""), buf);
}
}  // namespace

int main(int argc, char** argv)
{
    using namespace dlvr::skillpatch;
    Check(kSkillCount == 5, "five skills");

    // 1. the whole set on the built-in shapes
    {
        std::string out, why, old[kSkillCount];
        int removed[kSkillCount] = {};
        const bool ok = PatchSkills(kXml, kSkillIds, kSkillCount, &out, &why, removed, old);
        Check(ok, "the built-in set patches");
        if (ok) {
            CheckPatched(kXml, out, "built-in");
            for (int i = 0; i < kSkillCount; ++i) {
                Check(removed[i] == 1, "one level_req removed per skill");
                Check(old[i] == "1", "old cost 1");
            }
            Check(out.size() < kXml.size(), "the patched text is shorter");
        } else {
            std::printf("  why: %s\n", why.c_str());
        }
    }
    // 2. MADE TO MISS: one id absent -> the whole set refused, out untouched
    {
        const char* ids[] = { "runningprof1", "NoSuchSkill", "StatusHook" };
        std::string out = "UNTOUCHED", why, old[3];
        int removed[3] = {};
        Check(!PatchSkills(kXml, ids, 3, &out, &why, removed, old), "an absent id refuses the set");
        Check(out == "UNTOUCHED", "refused set leaves out untouched");
        Check(Has(why, "NoSuchSkill"), "why names the absent id");
    }
    // 3. MADE TO MISS: a prefix must not match (WallRun vs WallRunX)
    {
        std::string xml = kXml;
        const size_t a = xml.find("<skill id=\"WallRun\"");
        xml.replace(a, std::string("<skill id=\"WallRun\"").size(), "<skill id=\"WallRunX\"");
        std::string out, why, old;
        int removed = 0;
        Check(!PatchSkill(xml, "WallRun", &out, &why, &removed, &old), "WallRun does not match WallRunX");
    }
    // 4. MADE TO MISS: defined twice -> refused
    {
        const std::string twice = kXml + "<skill id=\"StatusHook\" skill_points=\"1\"></skill>\r\n";
        std::string out, why, old;
        int removed = 0;
        Check(!PatchSkill(twice, "StatusHook", &out, &why, &removed, &old), "a skill defined twice is refused");
        Check(Has(why, "twice"), "why says twice");
    }
    // 5. MADE TO MISS: no skill_points -> refused
    {
        const std::string xml = "<skill id=\"StatusHook\" cat=\"status\">\r\n\t\t<level_req type=\"Status\" value=\"12\"/>\r\n</skill>\r\n";
        std::string out, why, old;
        int removed = 0;
        Check(!PatchSkill(xml, "StatusHook", &out, &why, &removed, &old), "no skill_points is refused");
    }
    // 6. OUR Data0 file, when given
    if (argc > 1) {
        std::ifstream f(argv[1], std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        const std::string real = ss.str();
        Check(!real.empty(), "the real file was read");
        std::string out, why, old[kSkillCount];
        int removed[kSkillCount] = {};
        const bool ok = !real.empty() && PatchSkills(real, kSkillIds, kSkillCount, &out, &why, removed, old);
        Check(ok, "OUR Data0 common_skills.xml patches");
        if (ok) {
            CheckPatched(real, out, "Data0");
            int total = 0;
            for (int i = 0; i < kSkillCount; ++i) {
                std::printf("  Data0 %-15s level_req removed %d, cost %s -> 0\n", kSkillIds[i], removed[i], old[i].c_str());
                Check(removed[i] == 1 && old[i] == "1", "Data0: one requirement, cost 1");
                total += removed[i];
            }
            std::printf("  Data0 %zu -> %zu bytes (%d requirement lines removed)\n", real.size(), out.size(), total);
            std::ofstream o(std::string(argv[1]) + ".patched", std::ios::binary);
            o << out;
        } else {
            std::printf("  why: %s\n", why.c_str());
        }
    }
    // left_hand_weapons: the akimbo abilities at level 1
    {
        const std::string xml = "<level id=\"1\">\r\n\t<prop n=\"CanMeleeInAir\" v=\"1\"/>\r\n</level>\r\n<level id=\"2\">\r\n</level>";
        std::string out, why;
        Check(PatchAkimbo(xml, &out, &why), "akimbo patches");
        Check(Has(out, "<prop n=\"AkimboMelee\" v=\"1\"/>") && Has(out, "<prop n=\"AkimboGuns\" v=\"1\"/>") &&
              Has(out, "<prop n=\"AkimboMeleeGuns\" v=\"1\"/>"), "akimbo: three props");
        Check(out.find("AkimboMelee\"") < out.find("<level id=\"2\">"), "akimbo: inside level 1");
        Check(Has(out, "CanMeleeInAir"), "akimbo: the rest kept");
        const std::string had = "<level id=\"1\"><prop n=\"AkimboGuns\" v=\"0\"/></level>";
        Check(PatchAkimbo(had, &out, &why) && Has(out, "<prop n=\"AkimboGuns\" v=\"1\"/>") &&
              out.find("AkimboGuns") == out.rfind("AkimboGuns"), "akimbo: an existing prop is set, not doubled");
        Check(!PatchAkimbo("<level id=\"2\"></level>", &out, &why), "akimbo: no level 1 refuses");
    }
    std::printf("skillpatch_logic_test: %d failure(s)\n", g_fail);
    return g_fail;
}
