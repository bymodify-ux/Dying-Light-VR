// skill_unlock (trace docs/traces/20261202_1145_skill_unlock.md; Jay 2026-12-02: the locks "Freerunning Proficiency/Mastery, Wall Run &
// Ultimate Freerunner" + "We'll also unlock the grappling hook like leo has aswell" -> the fork's way, "1."). Ported from the leoamaro01
// fork's skillpatch_logic.h (PatchHookSkill, the grappling hook only), widened to five skills. In the game's data/skills/common_skills.xml
// (OUR Data0.pak) each is:
//     <skill id="runningprof1" cat="runner" ... skill_points="1" skill_points_type="Runner">
//         <level_req type="Runner" value="5"/>
//         <effect .../>
//     </skill>
// The patch removes each one's level_req element(s) and sets its skill_points to 0, nothing else - the skill is still TAKEN in the skill
// menu (taking StatusHook runs its SkillReward: the hook item + its tutorial), its skill_req prerequisites stay (Wall Run and Ultimate
// Freerunner still need Freerunning Mastery taken first). ALL OR NOTHING: a skill that does not match refuses the whole set, so a partial
// patch is never written. Pure text, no Windows: tests/skillpatch_logic_test.cpp.
#pragma once

#include <string>

namespace dlvr {
namespace skillpatch {

// Freerunning Proficiency, Freerunning Mastery, Wall Run, Ultimate Freerunner, the grappling hook (ENGINE_ARCHITECTURE traversal §14).
constexpr const char* kSkillIds[] = { "runningprof1", "runningprof2", "WallRun", "UltimateRunner", "StatusHook" };
constexpr int kSkillCount = static_cast<int>(sizeof(kSkillIds) / sizeof(kSkillIds[0]));

// One skill. True = *out is xml with skill `id`'s level_req elements removed and its skill_points set to 0 (*removed = how many level_req
// were removed, *oldPoints = the cost it had, as written). False = *why says what did not match (out untouched): no such skill, two of
// them, an unterminated element, no skill_points attribute.
inline bool PatchSkill(const std::string& xml, const char* id, std::string* out, std::string* why, int* removed, std::string* oldPoints)
{
    *removed = 0;
    oldPoints->clear();
    const std::string sid = id ? id : "";
    if (sid.empty()) { *why = "an empty skill id"; return false; }
    const std::string skillOpen = "<skill id=\"" + sid + "\"";   // the closing quote makes the id exact (WallRun != WallRunX)
    const size_t a = xml.find(skillOpen);
    if (a == std::string::npos) { *why = "no " + sid + " skill in the file"; return false; }
    if (xml.find(skillOpen, a + 1) != std::string::npos) { *why = sid + " is defined twice - not patched"; return false; }
    const size_t tagEnd = xml.find('>', a);
    if (tagEnd == std::string::npos) { *why = sid + "'s opening tag is not closed"; return false; }
    const bool selfClosed = tagEnd > a && xml[tagEnd - 1] == '/';
    const size_t close = selfClosed ? tagEnd + 1 : xml.find("</skill>", tagEnd);
    if (close == std::string::npos) { *why = sid + " has no </skill>"; return false; }
    std::string open = xml.substr(a, tagEnd - a + 1);
    const std::string spKey = "skill_points=\"";
    const size_t sp = open.find(spKey);
    if (sp == std::string::npos) { *why = sid + " has no skill_points attribute"; return false; }
    const size_t v0 = sp + spKey.size();
    const size_t v1 = open.find('"', v0);
    if (v1 == std::string::npos) { *why = sid + "'s skill_points is not terminated"; return false; }
    *oldPoints = open.substr(v0, v1 - v0);
    open.replace(v0, v1 - v0, "0");
    std::string body = selfClosed ? std::string() : xml.substr(tagEnd + 1, close - tagEnd - 1);
    for (;;) {
        const size_t lr = body.find("<level_req");
        if (lr == std::string::npos) { break; }
        const size_t lrEnd = body.find("/>", lr);
        if (lrEnd == std::string::npos) { *why = "a level_req in " + sid + " is not closed"; return false; }
        size_t from = lr;   // the element's own line: its leading whitespace goes too
        while (from > 0 && (body[from - 1] == ' ' || body[from - 1] == '\t')) { --from; }
        size_t to = lrEnd + 2;
        if (to < body.size() && body[to] == '\r') { ++to; }
        if (to < body.size() && body[to] == '\n') { ++to; }
        body.erase(from, to - from);
        ++*removed;
    }
    *out = xml.substr(0, a) + open + body + xml.substr(close);
    return true;
}

// The whole set, in order. True = *out has every skill patched; removed[i] / oldPoints[i] per skill. False = *why names the first skill
// that did not match and why; *out untouched - nothing is half-patched.
inline bool PatchSkills(const std::string& xml, const char* const* ids, int n, std::string* out, std::string* why, int* removed,
                        std::string* oldPoints)
{
    if (!ids || n <= 0) { *why = "no skills to patch"; return false; }
    std::string cur = xml;
    for (int i = 0; i < n; ++i) {
        std::string next;
        if (!PatchSkill(cur, ids[i], &next, why, &removed[i], &oldPoints[i])) { return false; }
        cur.swap(next);
    }
    *out = cur;
    return true;
}

// left_hand_weapons (two-hand plan 2026-12-11): the engine's dev-only akimbo abilities, set at level 1 of default_levels.xml.
constexpr const char* kAkimboProps[] = { "AkimboMelee", "AkimboGuns", "AkimboMeleeGuns" };
constexpr int kAkimboPropCount = static_cast<int>(sizeof(kAkimboProps) / sizeof(kAkimboProps[0]));

// True = *out is xml with <prop n="X" v="1"/> for each akimbo ability inserted right after the FIRST <level id="1"> tag. A prop the
// file already names is set to 1 in place instead (never two of one name). False = *why says what did not match (out untouched).
inline bool PatchAkimbo(const std::string& xml, std::string* out, std::string* why)
{
    const std::string open = "<level id=\"1\">";
    const size_t at = xml.find(open);
    if (at == std::string::npos) { *why = "no <level id=\"1\"> in the file"; return false; }
    std::string cur = xml;
    std::string add;
    for (int i = 0; i < kAkimboPropCount; ++i) {
        const std::string key = std::string("<prop n=\"") + kAkimboProps[i] + "\"";
        const size_t p = cur.find(key);
        if (p == std::string::npos) {
            add += std::string("\n\t<prop n=\"") + kAkimboProps[i] + "\" v=\"1\"/>";
            continue;
        }
        const size_t v = cur.find("v=\"", p);
        const size_t e = v == std::string::npos ? v : cur.find('"', v + 3);
        const size_t tagEnd = cur.find("/>", p);
        if (v == std::string::npos || e == std::string::npos || tagEnd == std::string::npos || v > tagEnd) {
            *why = std::string(kAkimboProps[i]) + "'s existing prop has no value";
            return false;
        }
        cur.replace(v + 3, e - (v + 3), "1");
    }
    cur.insert(cur.find(open) + open.size(), add);
    *out = cur;
    return true;
}

}  // namespace skillpatch
}  // namespace dlvr
