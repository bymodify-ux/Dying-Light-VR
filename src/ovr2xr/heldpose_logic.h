// heldpose_logic.h - M1 (plan 2026-12-15-one-sword-one-rifle-one-hold.md section 13): the held item as it is DRAWN. Between the engine's player update and
// our placement (ItemCtlPlace) the item stands where the ENGINE puts it: in the left hand about 90 deg off. Pure; tests/heldpose_logic_test.cpp.
// mtx34 row-major; a basis may carry the item's scale.
#pragma once
#include <cmath>

namespace heldpose {

// An element of the item as it stands now (its Holder `now`, the element `elem`), carried to where its Holder was drawn. False = not a basis.
inline bool Rebase(const float drawn[12], const float now[12], const float elem[12], float out[12])
{
    const float a = now[0], b = now[1], c = now[2], d = now[4], e = now[5], f = now[6], g = now[8], h = now[9], i = now[10];
    const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (!(std::fabs(det) > 1e-9f) || !std::isfinite(det)) { return false; }
    const float k = 1.0f / det;
    const float inv[9] = { (e * i - f * h) * k, (c * h - b * i) * k, (b * f - c * e) * k, (f * g - d * i) * k, (a * i - c * g) * k, (c * d - a * f) * k,
                           (d * h - e * g) * k, (b * g - a * h) * k, (a * e - b * d) * k };
    float l[12];
    for (int r = 0; r < 3; ++r) {
        for (int q = 0; q < 4; ++q) {
            const float v0 = elem[q] - (q == 3 ? now[3] : 0.0f), v1 = elem[4 + q] - (q == 3 ? now[7] : 0.0f), v2 = elem[8 + q] - (q == 3 ? now[11] : 0.0f);
            l[4 * r + q] = inv[3 * r] * v0 + inv[3 * r + 1] * v1 + inv[3 * r + 2] * v2;
        }
    }
    float o[12];
    for (int r = 0; r < 3; ++r) {
        for (int q = 0; q < 4; ++q) {
            o[4 * r + q] = drawn[4 * r] * l[q] + drawn[4 * r + 1] * l[4 + q] + drawn[4 * r + 2] * l[8 + q] + (q == 3 ? drawn[4 * r + 3] : 0.0f);
            if (!std::isfinite(o[4 * r + q])) { return false; }
        }
    }
    for (int q = 0; q < 12; ++q) { out[q] = o[q]; }
    return true;
}

// How far two Holders are apart: degrees and millimetres.
inline void Apart(const float A[12], const float B[12], float* deg, float* mm)
{
    float tr = 0.0f;
    for (int c = 0; c < 3; ++c) {
        float d = 0.0f, la = 0.0f, lb = 0.0f;
        for (int r = 0; r < 3; ++r) { const float x = A[4 * r + c], y = B[4 * r + c]; d += x * y; la += x * x; lb += y * y; }
        if (la > 1e-9f && lb > 1e-9f) { tr += d / std::sqrt(la * lb); }
    }
    float cs = 0.5f * (tr - 1.0f);
    cs = cs > 1.0f ? 1.0f : cs < -1.0f ? -1.0f : cs;
    *deg = std::acos(cs) * 57.2957795f;
    const float x = A[3] - B[3], y = A[7] - B[7], z = A[11] - B[11];
    *mm = 1000.0f * std::sqrt(x * x + y * y + z * z);
}

}  // namespace heldpose
