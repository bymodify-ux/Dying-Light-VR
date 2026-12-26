// throwpose_logic.h - which row of Jay's posed throwable holds (throwable_poses.inc) a held mesh takes. No engine.
#pragma once
#include <cstring>

namespace throwpose {

// As the item reports its mesh ("smoke_granade_static.msh"): any case, a folder, ".msh"; a name without "_hq" also takes its "_hq" row.
// -1 = no row, -2 = no name.
template <class Row> inline int RowFor(const char* mesh, const Row* rows, int n)
{
    if (!mesh || !mesh[0]) { return -2; }
    const char* b = mesh;
    for (const char* p = mesh; *p; ++p) { if (*p == '/' || *p == '\\') { b = p + 1; } }
    char low[100] = {};
    int l = 0;
    for (; l < 90 && b[l]; ++l) { const char c = b[l]; low[l] = (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c; }
    low[l] = 0;
    if (l > 4 && std::strcmp(low + l - 4, ".msh") == 0) { low[l - 4] = 0; l -= 4; }
    for (int r = 0; r < n; ++r) { if (std::strcmp(rows[r].mesh, low) == 0) { return r; } }
    if (l >= 3 && std::strcmp(low + l - 3, "_hq") == 0) { return -1; }
    std::memcpy(low + l, "_hq", 4);
    for (int r = 0; r < n; ++r) { if (std::strcmp(rows[r].mesh, low) == 0) { return r; } }
    return -1;
}

}  // namespace throwpose
