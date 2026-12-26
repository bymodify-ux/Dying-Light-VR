// ---------------------------------------------------------------------------
// DLX OVERLAY - layer 3 of DLX (docs/plans/2026-12-13-script-extender-design.md): loose-file replacement of the game's data, the job
// ArchiveXL does for Cyberpunk and loose files do for Skyrim. The rules are dlx_logic.h (tests/dlx_logic_test.cpp).
//
// WHAT. Every file under <game>\DW\dlx\overlay\ (any depth; its path there mirrors the pak path, e.g.
// DW\dlx\overlay\data\odephysics\odeworld.phx) replaces the game's file of that path. Nothing in any pak is written, and removing the
// folder (or dlx_overlay=0 in dlvr\ovr2xr.txt) gives the game's own data back on the next launch.
//
// HOW. skillpatch.cpp's proven route: the engine opens data by BARE file name through filesystem_x64_rwdi.dll's open exports, and a
// loose file in DW\ resolves by that name. So at attach each overlay file is copied (only when changed) to DW\dlxov_<leaf>, and
// pakgen's open hooks hand the engine that name whenever it asks for the overlaid one. A failed open falls back to the original name
// (logged once per file). Two overlay files with the same leaf cannot both be told apart by a bare-name request: the first (sorted)
// wins and the clash is logged.
//
// SPIKE X0-a: whether a given file is read through these opens (and when - some are read once at boot, some per level) is what the
// REDIRECTED lines measure. odeworld.phx is the first target (Step / QuickStepNumIterations / MinMomentumToWakeUp).
// ---------------------------------------------------------------------------
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include <algorithm>

#include "../dlx/dlx_logic.h"
#include "../common/log.h"

#define PLOG(...) ::dlvr::LogTo("dlvr_bootstrap.log", __VA_ARGS__)

namespace {

struct Overlay {
    std::string key;     // normalised path under overlay\ (lower case, '/')
    std::string dst;     // the bare name handed to the engine (dlxov_<leaf>)
    volatile LONG hits = 0;
    volatile LONG failSaid = 0;
};
std::vector<Overlay*> g_ov;
volatile LONG g_on = 0;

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

// dlx_overlay from dlvr\ovr2xr.txt: 1 / 0; absent = ON (an empty overlay folder does nothing).
bool OverlaySetting(const char* gameDir)
{
    char cfg[MAX_PATH] = {};
    _snprintf_s(cfg, sizeof(cfg), _TRUNCATE, "%s\\dlvr\\ovr2xr.txt", gameDir);
    FILE* f = nullptr;
    if (fopen_s(&f, cfg, "r") != 0 || !f) { return true; }
    char line[512];
    bool on = true;
    const char key[] = "dlx_overlay=";
    while (fgets(line, sizeof(line), f)) {
        if (_strnicmp(line, key, sizeof(key) - 1) == 0) {
            int v = 1;
            if (sscanf_s(line + sizeof(key) - 1, "%d", &v) == 1) { on = v != 0; }
        }
    }
    fclose(f);
    return on;
}

void Walk(const std::string& root, const std::string& rel, std::vector<std::string>* files, int depth)
{
    if (depth > 12) { return; }
    WIN32_FIND_DATAA fd;
    const std::string pattern = root + (rel.empty() ? "" : "\\" + rel) + "\\*";
    HANDLE h = FindFirstFileA(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) { return; }
    do {
        if (fd.cFileName[0] == '.') { continue; }
        const std::string sub = rel.empty() ? fd.cFileName : rel + "\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            Walk(root, sub, files, depth + 1);
        } else if (files->size() < 4096) {
            files->push_back(sub);
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

const char* LeafOf(const char* p)
{
    const char* leaf = p;
    for (const char* q = p; *q; ++q) {
        if (*q == '/' || *q == '\\') { leaf = q + 1; }
    }
    return leaf;
}

}  // namespace

// Called from DllMain before the open hooks go in (pakgen's InstallEarlyEyeSizeHook asks DlxOverlayWanted).
void PrepareDlxOverlay(const char* gameDir)
{
    char root[MAX_PATH] = {};
    _snprintf_s(root, sizeof(root), _TRUNCATE, "%s\\DW\\dlx\\overlay", gameDir);
    const DWORD attr = GetFileAttributesA(root);
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        PLOG("[DLX] overlay: no DW\\dlx\\overlay folder - the game's own data");
        return;
    }
    if (!OverlaySetting(gameDir)) {
        PLOG("[DLX] overlay: dlx_overlay=0 in ovr2xr.txt - the overlay folder is IGNORED this launch");
        return;
    }
    std::vector<std::string> files;
    Walk(root, "", &files, 0);
    std::sort(files.begin(), files.end());
    int written = 0, same = 0, failed = 0, clashes = 0;
    for (const std::string& rel : files) {
        char norm[MAX_PATH] = {};
        dlx::Normalise(rel.c_str(), norm, sizeof(norm));
        const char* leaf = LeafOf(norm);
        bool clash = false;
        for (const Overlay* o : g_ov) {
            if (_stricmp(LeafOf(o->key.c_str()), leaf) == 0) {
                PLOG("[DLX] overlay: *** '%s' has the same file name as '%s' - the engine asks by bare name, so only the first is "
                     "used ***", norm, o->key.c_str());
                clash = true;
                break;
            }
        }
        if (clash) { ++clashes; continue; }
        std::string body, have;
        const std::string src = std::string(root) + "\\" + rel;
        if (!ReadWhole(src.c_str(), &body)) {
            PLOG("[DLX] overlay: *** could not read %s - skipped ***", src.c_str());
            ++failed;
            continue;
        }
        auto* o = new Overlay;
        o->key = norm;
        o->dst = std::string("dlxov_") + leaf;
        char dst[MAX_PATH] = {};
        _snprintf_s(dst, sizeof(dst), _TRUNCATE, "%s\\DW\\%s", gameDir, o->dst.c_str());
        if (ReadWhole(dst, &have) && have == body) {
            ++same;
        } else {
            FILE* f = nullptr;
            size_t wrote = 0;
            if (fopen_s(&f, dst, "wb") == 0 && f) {
                wrote = fwrite(body.data(), 1, body.size(), f);
                fclose(f);
            }
            if (wrote != body.size()) {
                PLOG("[DLX] overlay: *** %s NOT WRITTEN (%zu of %zu bytes, error %lu) - '%s' stays the game's own ***", dst, wrote,
                     body.size(), GetLastError(), norm);
                delete o;
                ++failed;
                continue;
            }
            ++written;
        }
        PLOG("[DLX] overlay: '%s' (%zu bytes) -> DW\\%s", norm, body.size(), o->dst.c_str());
        g_ov.push_back(o);
    }
    if (!g_ov.empty()) { InterlockedExchange(&g_on, 1); }
    // [PROBE: DLX] gate=dlx_overlay (ovr2xr.txt; absent = ON, needs DW\dlx\overlay)  site=FLAT  log-only=no
    PLOG("[DLX] overlay: %zu file(s) active (%d written, %d unchanged, %d failed, %d name clash(es)); a REDIRECTED line says when "
         "the engine reads each", g_ov.size(), written, same, failed, clashes);
}

bool DlxOverlayWanted() { return g_on != 0; }

// From pakgen's open hooks: the bare name to open instead, or nullptr.
const char* DlxOverlayRedirect(const char* name, const char* via)
{
    if (!g_on || !name || !*name) { return nullptr; }
    char req[MAX_PATH] = {};
    dlx::Normalise(name, req, sizeof(req));
    if (strncmp(LeafOf(req), "dlxov_", 6) == 0) { return nullptr; }
    for (Overlay* o : g_ov) {
        // The engine asks by bare name: compare leaves first (cheap), then the path rule when the request carries a path.
        if (_stricmp(LeafOf(req), LeafOf(o->key.c_str())) != 0) { continue; }
        if (strchr(req, '/') && !dlx::OverlayMatch(req, o->key.c_str())) { continue; }
        const LONG k = InterlockedIncrement(&o->hits);
        if (k <= 3) {
            PLOG("[DLX] overlay REDIRECTED '%s' (via %s, thread %lu, open #%ld) -> '%s'%s", name, via, GetCurrentThreadId(), k,
                 o->dst.c_str(), k == 3 ? " (later opens not logged)" : "");
        }
        return o->dst.c_str();
    }
    return nullptr;
}

void DlxOverlayRedirectFailed(const char* name, const char* via)
{
    for (Overlay* o : g_ov) {
        if (_stricmp(LeafOf(name ? name : ""), LeafOf(o->key.c_str())) == 0) {
            if (InterlockedCompareExchange(&o->failSaid, 1, 0) == 0) {
                PLOG("[DLX] overlay: *** the redirected open of '%s' FAILED (via %s) - the game's own '%s' was opened ***",
                     o->dst.c_str(), via, name);
            }
            return;
        }
    }
}
