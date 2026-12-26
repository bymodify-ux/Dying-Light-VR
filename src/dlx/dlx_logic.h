// dlx_logic.h - DLX's pure rules (unit-tested: src/tests/dlx_logic_test.cpp): the hook registry, the address library's file format,
// the data overlay's path matching. No Windows, no globals.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace dlx {

// ---- the hook registry: every patched code range has ONE owner; an overlap is refused and named ----
struct HookRange { uintptr_t start = 0; uint32_t len = 0; char owner[32] = {}; };
constexpr int kMaxHooks = 256;
struct HookRegistry {
    HookRange r[kMaxHooks];
    int n = 0;
    // 1 claimed (or re-claimed by the same owner for the same range), 0 overlap (conflict = the holder), -1 full / bad.
    int Claim(const char* owner, uintptr_t start, uint32_t len, const HookRange** conflict = nullptr)
    {
        if (!owner || !start || !len) { return -1; }
        for (int i = 0; i < n; ++i) {
            const HookRange& h = r[i];
            const bool overlap = start < h.start + h.len && h.start < start + len;
            if (!overlap) { continue; }
            if (h.start == start && h.len == len && std::strcmp(h.owner, owner) == 0) { return 1; }
            if (conflict) { *conflict = &h; }
            return 0;
        }
        if (n >= kMaxHooks) { return -1; }
        HookRange& h = r[n++];
        h.start = start;
        h.len = len;
        std::snprintf(h.owner, sizeof(h.owner), "%s", owner);
        return 1;
    }
    bool Release(const char* owner, uintptr_t start)
    {
        for (int i = 0; i < n; ++i) {
            if (r[i].start == start && owner && std::strcmp(r[i].owner, owner) == 0) {
                r[i] = r[--n];
                return true;
            }
        }
        return false;
    }
};

// ---- the address library: one line per address, tab or space separated:
//   <name> <build> <rva hex> [<signature: hex bytes, ?? = any>]
// build = "steam" / "epic" / "*". # starts a comment. ParseAddressLine -> false for comments / blanks / malformed.
struct AddressEntry { char name[64] = {}; char build[8] = {}; uint64_t rva = 0; uint8_t sig[32] = {}; uint8_t mask[32] = {}; int sigLen = 0; };
inline int HexNibble(char c)
{
    if (c >= '0' && c <= '9') { return c - '0'; }
    if (c >= 'a' && c <= 'f') { return c - 'a' + 10; }
    if (c >= 'A' && c <= 'F') { return c - 'A' + 10; }
    return -1;
}
inline bool ParseAddressLine(const char* line, AddressEntry& e)
{
    e = AddressEntry{};
    if (!line) { return false; }
    while (*line == ' ' || *line == '\t') { ++line; }
    if (!*line || *line == '#' || *line == '\r' || *line == '\n') { return false; }
    char rva[32] = {};
    int used = 0;
    if (std::sscanf(line, "%63s %7s %31s%n", e.name, e.build, rva, &used) != 3) { return false; }
    char* end = nullptr;
    const char* rv = (rva[0] == '0' && (rva[1] == 'x' || rva[1] == 'X')) ? rva + 2 : rva;
    e.rva = std::strtoull(rv, &end, 16);
    if (!end || *end || e.rva == 0) { return false; }
    const char* p = line + used;
    while (*p && *p != '#' && *p != '\r' && *p != '\n') {
        while (*p == ' ' || *p == '\t') { ++p; }
        if (!*p || *p == '#' || *p == '\r' || *p == '\n') { break; }
        if (e.sigLen >= 32) { return false; }
        if (p[0] == '?' && p[1] == '?') {
            e.mask[e.sigLen] = 0;
            e.sig[e.sigLen++] = 0;
        } else {
            const int a = HexNibble(p[0]), b = HexNibble(p[1]);
            if (a < 0 || b < 0) { return false; }
            e.mask[e.sigLen] = 0xFF;
            e.sig[e.sigLen++] = static_cast<uint8_t>(a * 16 + b);
        }
        p += 2;
        if (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n' && *p != '#') { return false; }
    }
    return true;
}
inline bool SignatureMatches(const AddressEntry& e, const uint8_t* code)
{
    if (!code) { return false; }
    for (int i = 0; i < e.sigLen; ++i) { if ((code[i] & e.mask[i]) != e.sig[i]) { return false; } }
    return true;
}
inline bool BuildMatches(const AddressEntry& e, const char* build)
{
    return std::strcmp(e.build, "*") == 0 || (build && std::strcmp(e.build, build) == 0);
}

// ---- the data overlay: a file under DW\dlx\overlay\<path> replaces the engine's <path> ----
// Normalised: lower case, '\' -> '/', no leading "./" or '/'. A request matches an overlay key when equal, or when the request ends with
// "/" + key (the engine sometimes asks with a mount prefix), or the key ends with "/" + the request (it sometimes asks without "data/").
inline void Normalise(const char* in, char* out, size_t n)
{
    size_t k = 0;
    if (!in) { if (n) { out[0] = 0; } return; }
    while (in[0] == '.' && (in[1] == '/' || in[1] == '\\')) { in += 2; }
    while (*in == '/' || *in == '\\') { ++in; }
    for (; *in && k + 1 < n; ++in) {
        char c = *in;
        if (c == '\\') { c = '/'; }
        if (c >= 'A' && c <= 'Z') { c = static_cast<char>(c - 'A' + 'a'); }
        out[k++] = c;
    }
    out[k] = 0;
}
inline bool EndsWithPath(const char* s, const char* tail)
{
    const size_t ls = std::strlen(s), lt = std::strlen(tail);
    if (lt > ls) { return false; }
    if (lt == ls) { return std::strcmp(s, tail) == 0; }
    return s[ls - lt - 1] == '/' && std::strcmp(s + ls - lt, tail) == 0;
}
inline bool OverlayMatch(const char* requestNorm, const char* keyNorm)
{
    if (!requestNorm || !keyNorm || !*requestNorm || !*keyNorm) { return false; }
    if (std::strchr(keyNorm, '/') == nullptr && std::strchr(requestNorm, '/') != nullptr) { return false; }   // a bare leaf never matches a path
    return EndsWithPath(requestNorm, keyNorm) || EndsWithPath(keyNorm, requestNorm);
}

// ---- plugins: the version gate ----
inline bool PluginAccepted(uint32_t hostApi, uint32_t infoVersion, const char* name)
{
    return hostApi >= 1 && infoVersion == 1 && name && name[0] && std::strlen(name) < 32;
}

}  // namespace dlx
