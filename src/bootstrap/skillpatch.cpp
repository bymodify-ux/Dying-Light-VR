// ---------------------------------------------------------------------------
// SKILLPATCH - skill_unlock (trace docs/traces/20261202_1145_skill_unlock.md; the decision is skillpatch_logic.h,
// tests/skillpatch_logic_test.cpp). Ported from the leoamaro01 fork's skillpatch.cpp (its grapple_unlock_skill), widened to five skills.
//
// WHAT. With skill_unlock on (dlvr\ovr2xr.txt, read here as text: the bootstrap runs before the layer parses it - the texture_aniso /
// inworld_prompts pattern), Freerunning Proficiency, Freerunning Mastery, Wall Run, Ultimate Freerunner and the grappling hook can be
// taken in the skill menu at any rank for no skill point. Only skill_unlock=1 turns it on; a missing key or a missing file = OFF (the
// layer's compiled default, climbing.cpp SkillUnlock = false - Jay 2026-12-06: "Ship off", trace 20261206_2200); 0 = off.
//
// HOW. The engine opens its data by BARE file name through filesystem_x64_rwdi.dll's open exports (pakgen.cpp's early_eye_size log:
// 'render_loop.ppfx', 'dlvr_pp.mth'), and a loose file in DW\ resolves by that name (DW\dlvr_pp.mth, INV-521 / INV-522). So at attach
// this reads the game's OWN common_skills.xml out of the newest DW\DataN.pak that holds it (never a copy shipped with the mod; today
// Data0.pak, the only one of 55 paks), patches it (PatchSkills - all five or none), writes DW\dlvr_common_skills.xml, and pakgen's open
// hooks hand the engine that name whenever it opens common_skills.xml. If that open fails, the hook opens the original name instead
// (logged once): the game's own skills. Nothing in any pak is written.
// ---------------------------------------------------------------------------
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

#include "skillpatch_logic.h"
#include "../launcher/launcher_unzip.h"   // ZipEntries / ZipExtract (puff inflate, CRC-checked)
#include "../common/log.h"

#define PLOG(...) ::dlvr::LogTo("dlvr_bootstrap.log", __VA_ARGS__)

namespace {

const char* const kSrcLeaf  = "common_skills.xml";
const char* const kDstName  = "dlvr_common_skills.xml";
const char* const kPakEntry = "data/skills/common_skills.xml";
volatile LONG g_redirectOn = 0;
volatile LONG g_hitSaid = 0, g_failSaid = 0;
volatile LONG g_hits = 0;

bool ReadWhole(const char* path, std::string* out)
{
    out->clear();
    FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") != 0 || !f) { return false; }
    char buf[65536];
    size_t n = 0;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) { out->append(buf, n); }
    const bool ok = ferror(f) == 0;
    fclose(f);
    return ok;
}

// skill_unlock from dlvr\ovr2xr.txt: 1 / 0, -1 = no line, -2 = no file.
int ReadSetting(const char* gameDir)
{
    char cfg[MAX_PATH] = {};
    _snprintf_s(cfg, sizeof(cfg), _TRUNCATE, "%s\\dlvr\\ovr2xr.txt", gameDir);
    FILE* f = nullptr;
    if (fopen_s(&f, cfg, "r") != 0 || !f) { return -2; }
    int value = -1;
    char line[512];
    const char key[] = "skill_unlock=";
    while (fgets(line, sizeof(line), f)) {
        if (_strnicmp(line, key, sizeof(key) - 1) == 0) {
            int v = -1;
            if (sscanf_s(line + sizeof(key) - 1, "%d", &v) == 1) { value = v > 0 ? 1 : 0; }
        }
    }
    fclose(f);
    return value;
}

const char* Leaf(const char* name)
{
    const char* leaf = name;
    for (const char* p = name; *p; ++p) {
        if (*p == '/' || *p == '\\') { leaf = p + 1; }
    }
    return leaf;
}

// The newest DW\DataN.pak holding `entry` (the one the game reads): its text into *xml, its path into *pakName.
bool ExtractFromPaks(const char* gameDir, const char* entry, std::string* xml, std::string* pakName, const char* tag)
{
    std::string pak, why;
    for (int n = 9; n >= 0; --n) {
        char path[MAX_PATH] = {};
        _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\DW\\Data%d.pak", gameDir, n);
        if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) { continue; }
        if (!ReadWhole(path, &pak)) { PLOG("[%s] *** could not read %s - skipped ***", tag, path); continue; }
        std::vector<::dlvr::launcher::ZipEntry> entries;
        if (!::dlvr::launcher::ZipEntries(pak, &entries, &why)) {
            PLOG("[%s] *** %s is not a readable zip (%s) - skipped ***", tag, path, why.c_str());
            continue;
        }
        for (const auto& e : entries) {
            if (_stricmp(e.name.c_str(), entry) != 0) { continue; }
            if (!::dlvr::launcher::ZipExtract(pak, e, xml, &why)) {
                PLOG("[%s] *** %s in %s could not be read (%s) ***", tag, entry, path, why.c_str());
                return false;
            }
            *pakName = path;
            return true;
        }
    }
    return false;
}

bool WriteIfChanged(const char* dst, const std::string& out, bool* same)
{
    std::string have;
    *same = ReadWhole(dst, &have) && have == out;
    if (*same) { return true; }
    FILE* f = nullptr;
    size_t wrote = 0;
    if (fopen_s(&f, dst, "wb") == 0 && f) { wrote = fwrite(out.data(), 1, out.size(), f); fclose(f); }
    std::string back;
    return wrote == out.size() && ReadWhole(dst, &back) && back == out;
}

// ---- AKIMBO (two-hand plan 2026-12-11) ----------------------------------------------------------------------------------------
// The engine's own left-hand weapon support: SetSelectedItem +BB2090's hand-1 branch refuses melee+melee / gun+gun / melee+gun
// unless the player abilities AkimboMelee / AkimboGuns / AkimboMeleeGuns are set (getters +BC0F90 / +BC0F40 / +BC0FE0, the
// ability table +0x1DE0 / +0x1DC0 / +0x1DE8). Abilities default from data/skills/default_levels.xml <prop n=".." v=".."/>
// (CanMeleeInAir sits there today). No script sets the three: they are dev-only. left_hand_weapons=1 (DEFAULT ON - absent key = on)
// adds them to level 1 of the game's OWN default_levels.xml, written to DW\dlvr_default_levels.xml, opened by the same hooks.
const char* const kAkSrcLeaf  = "default_levels.xml";
const char* const kAkDstName  = "dlvr_default_levels.xml";
const char* const kAkPakEntry = "data/skills/default_levels.xml";
volatile LONG g_akimboOn = 0;
volatile LONG g_akHitSaid = 0;

int ReadKey(const char* gameDir, const char* key)
{
    char cfg[MAX_PATH] = {};
    _snprintf_s(cfg, sizeof(cfg), _TRUNCATE, "%s\\dlvr\\ovr2xr.txt", gameDir);
    FILE* f = nullptr;
    if (fopen_s(&f, cfg, "r") != 0 || !f) { return -2; }
    int value = -1;
    char line[512];
    const size_t kl = strlen(key);
    while (fgets(line, sizeof(line), f)) {
        if (_strnicmp(line, key, kl) == 0 && line[kl] == '=') {
            int v = -1;
            if (sscanf_s(line + kl + 1, "%d", &v) == 1) { value = v > 0 ? 1 : 0; }
        }
    }
    fclose(f);
    return value;
}

void PrepareAkimboPatch(const char* gameDir)
{
    const int setting = ReadKey(gameDir, "left_hand_weapons");
    if (setting == 0) {
        PLOG("[AKIMBO] left_hand_weapons = 0 - the game's own default_levels.xml; the left hand keeps no weapon");
        return;
    }
    std::string xml, pakName;
    if (!ExtractFromPaks(gameDir, kAkPakEntry, &xml, &pakName, "AKIMBO")) {
        PLOG("[AKIMBO] *** no DW\\DataN.pak holds a readable %s - left-hand weapons stay locked ***", kAkPakEntry);
        return;
    }
    std::string out, why;
    if (!::dlvr::skillpatch::PatchAkimbo(xml, &out, &why)) {
        PLOG("[AKIMBO] *** %s from %s NOT patched: %s - left-hand weapons stay locked ***", kAkPakEntry, pakName.c_str(),
             why.c_str());
        return;
    }
    char dst[MAX_PATH] = {};
    _snprintf_s(dst, sizeof(dst), _TRUNCATE, "%s\\DW\\%s", gameDir, kAkDstName);
    bool same = false;
    if (!WriteIfChanged(dst, out, &same)) {
        PLOG("[AKIMBO] *** %s NOT WRITTEN (error %lu) - left-hand weapons stay locked ***", dst, GetLastError());
        return;
    }
    InterlockedExchange(&g_akimboOn, 1);
    PLOG("[AKIMBO] left_hand_weapons %s: %s (from %s, %zu bytes) + AkimboMelee AkimboGuns AkimboMeleeGuns = 1 at level 1 - %s %s "
         "(%zu bytes); the engine's opens of %s are pointed at it",
         setting == 1 ? "= 1" : "(no line - default ON)", kAkPakEntry, pakName.c_str(), xml.size(),
         same ? "already in" : "written to", dst, out.size(), kAkSrcLeaf);
}

}  // namespace

// Called from DllMain right before pakgen's open hooks are installed (InstallEarlyEyeSizeHook installs them when this armed the
// redirect, whatever early_eye_size wants).
void PrepareSkillPatch(const char* gameDir)
{
    PrepareAkimboPatch(gameDir);   // independent of skill_unlock: its own key, its own file
    const int setting = ReadSetting(gameDir);
    if (setting != 1) {
        // [PROBE: SKILLPATCH] gate=skill_unlock (ovr2xr.txt, read at launch; absent = OFF)  site=FLAT  log-only=yes
        PLOG("[SKILLPATCH] skill_unlock %s - the five skills are the game's own (rank requirements and one point each)",
             setting == 0 ? "= 0" : (setting == -1 ? "has no line in ovr2xr.txt (default OFF)" : "- no ovr2xr.txt (default OFF)"));
        return;
    }
    const ULONGLONG t0 = GetTickCount64();
    std::string pak, xml, why, pakName;
    bool found = false;
    for (int n = 9; n >= 0 && !found; --n) {   // the newest pak holding the file is the one the game reads
        char path[MAX_PATH] = {};
        _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\DW\\Data%d.pak", gameDir, n);
        if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) { continue; }
        if (!ReadWhole(path, &pak)) {
            PLOG("[SKILLPATCH] *** could not read %s - skipped ***", path);
            continue;
        }
        std::vector<::dlvr::launcher::ZipEntry> entries;
        if (!::dlvr::launcher::ZipEntries(pak, &entries, &why)) {
            PLOG("[SKILLPATCH] *** %s is not a readable zip (%s) - skipped ***", path, why.c_str());
            continue;
        }
        for (const auto& e : entries) {
            if (_stricmp(e.name.c_str(), kPakEntry) != 0) { continue; }
            if (!::dlvr::launcher::ZipExtract(pak, e, &xml, &why)) {
                PLOG("[SKILLPATCH] *** %s in %s could not be read (%s) ***", kPakEntry, path, why.c_str());
                break;
            }
            found = true;
            pakName = path;
            break;
        }
    }
    pak.clear();
    pak.shrink_to_fit();
    const char* why0 = "= 1";   // the only value past the gate above (trace 20261206_2200)
    if (!found) {
        PLOG("[SKILLPATCH] *** skill_unlock %s but no DW\\DataN.pak holds a readable %s - the skills stay the game's own ***", why0,
             kPakEntry);
        return;
    }
    using namespace ::dlvr::skillpatch;
    std::string out, old[kSkillCount];
    int removed[kSkillCount] = {};
    if (!PatchSkills(xml, kSkillIds, kSkillCount, &out, &why, removed, old)) {
        PLOG("[SKILLPATCH] *** skill_unlock %s but %s from %s was NOT patched: %s - NONE of the five patched, the skills stay the "
             "game's own ***", why0, kPakEntry, pakName.c_str(), why.c_str());
        return;
    }
    char dst[MAX_PATH] = {};
    _snprintf_s(dst, sizeof(dst), _TRUNCATE, "%s\\DW\\%s", gameDir, kDstName);
    std::string have;
    const bool same = ReadWhole(dst, &have) && have == out;
    if (!same) {
        FILE* f = nullptr;
        size_t wrote = 0;
        if (fopen_s(&f, dst, "wb") == 0 && f) {
            wrote = fwrite(out.data(), 1, out.size(), f);
            fclose(f);
        }
        std::string back;
        if (wrote != out.size() || !ReadWhole(dst, &back) || back != out) {
            PLOG("[SKILLPATCH] *** %s NOT WRITTEN (%zu of %zu bytes, error %lu) - the skills stay the game's own ***", dst, wrote,
                 out.size(), GetLastError());
            return;
        }
    }
    std::string each;
    for (int i = 0; i < kSkillCount; ++i) {
        char one[96] = {};
        _snprintf_s(one, sizeof(one), _TRUNCATE, "%s%s (%d req removed, cost %s -> 0)", i ? ", " : "", kSkillIds[i], removed[i],
                    old[i].c_str());
        each += one;
    }
    InterlockedExchange(&g_redirectOn, 1);
    // [PROBE: SKILLPATCH] gate=skill_unlock (ovr2xr.txt, read at launch; absent = OFF)  site=FLAT  log-only=no
    PLOG("[SKILLPATCH] skill_unlock %s: the game's %s (from %s, %zu bytes) patched - %s - is %s %s (%zu bytes) in %llu ms; the "
         "engine's opens of %s are pointed at it (a REDIRECTED line says when)",
         why0, kPakEntry, pakName.c_str(), xml.size(), each.c_str(), same ? "already in" : "written to", dst, out.size(),
         GetTickCount64() - t0, kSrcLeaf);
}

bool SkillPatchWanted() { return g_redirectOn != 0 || g_akimboOn != 0; }

// pakgen.cpp's open hooks: the name to open instead of `name` (nullptr = open `name` as asked). via names the hook (log).
const char* SkillPatchRedirect(const char* name, const char* via)
{
    if (!name) { return nullptr; }
    if (g_akimboOn && _stricmp(Leaf(name), kAkSrcLeaf) == 0) {
        if (InterlockedCompareExchange(&g_akHitSaid, 1, 0) == 0) {
            PLOG("[AKIMBO] REDIRECTED the engine's open of '%s' (via %s, thread %lu) to '%s' (later ones are not logged)", name, via,
                 GetCurrentThreadId(), kAkDstName);
        }
        return kAkDstName;
    }
    if (!g_redirectOn || _stricmp(Leaf(name), kSrcLeaf) != 0) { return nullptr; }
    const LONG k = InterlockedIncrement(&g_hits);
    if (InterlockedCompareExchange(&g_hitSaid, 1, 0) == 0) {
        // [PROBE: SKILLPATCH] gate=skill_unlock (ovr2xr.txt, read at launch; absent = OFF)  site=FLAT  log-only=yes
        PLOG("[SKILLPATCH] REDIRECTED the engine's open of '%s' (via %s, thread %lu) to '%s' (open #%ld; later ones are not logged)",
             name, via, GetCurrentThreadId(), kDstName, k);
    }
    return kDstName;
}

// The redirected open failed: said once; the hook then opens the original name.
void SkillPatchRedirectFailed(const char* name, const char* via)
{
    if (InterlockedCompareExchange(&g_failSaid, 1, 0) == 0) {
        // [PROBE: SKILLPATCH] gate=skill_unlock (ovr2xr.txt, read at launch; absent = OFF)  site=FLAT  log-only=yes
        PLOG("[SKILLPATCH] *** the redirected open of '%s' FAILED (via %s) - '%s' was opened instead: the skills stay the game's "
             "own *** (logged once)", kDstName, via, name ? name : "?");
    }
}
