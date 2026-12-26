// holsterkeep.cpp - dlvr\holsters.txt (holsterkeep.h).
#include "holsterkeep.h"

#include <windows.h>

#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

bool HolstersPersist = true;

namespace {

holsterkeep::Data g_loaded, g_now;
bool g_read = false;
bool g_weaponSeen = false, g_vestSeen = false;   // nothing is written before both sides reported (a half picture would erase the other)
std::string g_written;

bool KeepPath(char* out, size_t n)
{
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(&KeepPath), &self);
    const DWORD k = GetModuleFileNameA(self, out, static_cast<DWORD>(n));
    char* slash = k && k < n ? strrchr(out, '\\') : nullptr;
    if (!slash) { return false; }
    slash[1] = 0;
    if (strcat_s(out, n, "dlvr\\")) { return false; }
    CreateDirectoryA(out, nullptr);
    return strcat_s(out, n, "holsters.txt") == 0;
}

}  // namespace

const holsterkeep::Data& HolsterKeepLoaded()
{
    if (g_read) { return g_loaded; }
    g_read = true;
    char path[MAX_PATH] = {};
    FILE* f = nullptr;
    if (!HolstersPersist) { LOG("[HOLSTER-KEEP] holsters_persist is off - last session's holsters are not read"); return g_loaded; }
    if (!KeepPath(path, sizeof(path)) || fopen_s(&f, path, "rb") != 0 || !f) {
        LOG("[HOLSTER-KEEP] no dlvr\\holsters.txt yet - the holsters start empty");
        return g_loaded;
    }
    static char text[16384];
    const size_t n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[n] = 0;
    const int rows = holsterkeep::Parse(text, &g_loaded);
    LOG("[HOLSTER-KEEP] dlvr\\holsters.txt: %d filled slot(s) from the last session - put back once the inventory is there", rows);
    return g_loaded;
}

void HolsterKeepWeapon(int slot, const holsterkeep::Weapon& w)
{
    if (slot >= 0 && slot < holsterkeep::kWeapons) { g_now.w[slot] = w; g_weaponSeen = true; }
}
void HolsterKeepVest(int slot, const holsterkeep::Vest& v)
{
    if (slot >= 0 && slot < holsterkeep::kVest) { g_now.v[slot] = v; g_vestSeen = true; }
}

void HolsterKeepTick()
{
    static ULONGLONG s_next = 0;
    const ULONGLONG now = GetTickCount64();
    if (!HolstersPersist || !g_weaponSeen || now < s_next) { return; }
    s_next = now + 1000;
    if (!g_vestSeen) { for (int i = 0; i < holsterkeep::kVest; ++i) { g_now.v[i] = HolsterKeepLoaded().v[i]; } }   // the vest is off: its rows stay
    const std::string s = holsterkeep::Format(g_now);
    if (s == g_written) { return; }
    char path[MAX_PATH] = {}, tmp[MAX_PATH] = {};
    FILE* f = nullptr;
    bool ok = KeepPath(path, sizeof(path)) && strcpy_s(tmp, path) == 0 && strcat_s(tmp, ".tmp") == 0 && fopen_s(&f, tmp, "wb") == 0 && f;
    if (ok) {
        ok = fwrite(s.data(), 1, s.size(), f) == s.size();
        ok = fclose(f) == 0 && ok;
        ok = ok && MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING);
    }
    static bool s_said = false;
    if (!ok) {
        if (!s_said) { s_said = true; LOG("[HOLSTER-KEEP] *** dlvr\\holsters.txt could not be written (error %lu) - tried again ***", GetLastError()); }
        s_next = now + 10000;
        return;
    }
    g_written = s;
    int nw = 0, nv = 0;
    for (const auto& w : g_now.w) { nw += w.id >= 0; }
    for (const auto& v : g_now.v) { nv += v.id >= 0; }
    LOG("[HOLSTER-KEEP] written: %d weapon slot(s), %d vest slot(s)", nw, nv);
}

}  // namespace dlvr
