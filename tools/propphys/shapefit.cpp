// shapefit.cpp - PROPS i4 (2026-12-16): finds the solid boxes for one drawn mesh. A tool, no part of the mod; fit_shapes.py builds and runs it, and
// gen_shapes.py checks every result against the mesh again, with code of its own.
//
//   shapefit <in.bin> <most boxes> [start.txt|-] [opening|-] [coarsest tolerance m]   in.bin: u32 vertices, u32 triangles, f32 x3 each, u32 x3 each
//   "-" or a seven-number list x,z,half x,half z,from y,to y,round as the fourth argument: an opening that must stay clear
//   start.txt ("-" = none): boxes to begin with (middle, three axes, half sizes; 15 numbers a line) in place of grown ones: only moved to fit, and pruned
//
// HOW: what the outside air reaches is found in a grid; the rest is solid. A box may hold only what is solid or within a tolerance of the drawn surface.
// Thousands of boxes are grown from points of the surface, turned as the faces and edges there are; the fewest that cover the whole surface to the same
// tolerance are taken; then each face is moved to where it fits best. Tolerances from fine to coarse, the best trade of boxes and fit wins.
#define _CRT_SECURE_NO_WARNINGS
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

struct V { float x, y, z; };
static V operator+(V a, V b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
static V operator-(V a, V b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
static V operator*(V a, float k) { return { a.x * k, a.y * k, a.z * k }; }
static float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V cross(V a, V b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
static float len(V a) { return std::sqrt(dot(a, a)); }
static V norm(V a) { const float l = len(a); return l > 1e-12f ? a * (1 / l) : V{ 0, 0, 0 }; }

struct Box { V c, a[3]; float h[3]; };
static float outside(const Box& b, V p)
{
    const V d = p - b.c; float s = 0;
    for (int k = 0; k < 3; ++k) { const float e = std::fabs(dot(d, b.a[k])) - b.h[k]; if (e > 0) { s += e * e; } }
    return std::sqrt(s);
}

static float kMost = 0.0185f;            // the coarsest tolerance; more for a prop that 2 cm cannot do (shape_spec.py says why)
constexpr float kThin = 0.007f;        // half of the thinnest box: a falling thing goes 20 mm a physics step
static std::vector<V> vtx; static std::vector<uint32_t> tri;
static float cell; static int nx, ny, nz; static V org;
static std::vector<float> dist;        // to the nearest drawn point, cut off at kFar
static std::vector<uint8_t> air;       // 1 = the outside air reaches it
constexpr float kFar = 0.045f;
struct Pt { V p, n; V e; };
static std::vector<Pt> surf;           // dense
static std::vector<V> thin;            // thinned: what must be covered

static float keep[7]; static bool kept = false;
static float ground = -1e9f;            // the mesh's lowest point: a box below it lifts the thing off the floor, or tilts it
static float field(V p)                // how far p is from being allowed: 0 in the closed inside, else the distance to the surface
{
    if (p.y < ground - 0.002f) { return kMost - 0.001f + (ground - p.y); }
    if (kept && p.y > keep[4] && p.y < keep[5]) {
        const float u = std::fabs(p.x - keep[0]) / keep[2], v = std::fabs(p.z - keep[1]) / keep[3], q = keep[6] > 0 ? std::sqrt(u * u + v * v) : std::pow(u * u * u * u + v * v * v * v, 0.25f);   // a square one's corners may be round, or have posts
        if (q < 1) { return kMost - 0.001f + (1 - q) * std::min(keep[2], keep[3]); }
    }
    const float fx = (p.x - org.x) / cell - 0.5f, fy = (p.y - org.y) / cell - 0.5f, fz = (p.z - org.z) / cell - 0.5f;
    const int x = static_cast<int>(std::floor(fx)), y = static_cast<int>(std::floor(fy)), z = static_cast<int>(std::floor(fz));
    if (x < 0 || y < 0 || z < 0 || x >= nx - 1 || y >= ny - 1 || z >= nz - 1) { return kFar; }
    const float u = fx - x, v = fy - y, w = fz - z; float s = 0;
    for (int i = 0; i < 8; ++i) {
        const size_t k = (static_cast<size_t>(z + (i >> 2)) * ny + y + ((i >> 1) & 1)) * nx + x + (i & 1);
        s += (i & 1 ? u : 1 - u) * (i & 2 ? v : 1 - v) * (i & 4 ? w : 1 - w) * (air[k] ? dist[k] : 0.0f);
    }
    return s;
}

static void prepare()
{
    V lo = { 1e9f, 1e9f, 1e9f }, hi = lo * -1;
    for (uint32_t i : tri) { const V p = vtx[i]; lo = { std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z) }; hi = { std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z) }; }
    const V s = hi - lo + V{ 0.1f, 0.1f, 0.1f };
    cell = std::min(0.015f, std::max(0.004f, std::cbrt(s.x * s.y * s.z / 6e6f)));
    nx = static_cast<int>(s.x / cell) + 2; ny = static_cast<int>(s.y / cell) + 2; nz = static_cast<int>(s.z / cell) + 2;
    org = (lo + hi) * 0.5f - V{ nx * cell / 2, ny * cell / 2, nz * cell / 2 };
    const float step = 0.005f;
    for (size_t t = 0; t < tri.size(); t += 3) {
        V a = vtx[tri[t]], b = vtx[tri[t + 1]], c = vtx[tri[t + 2]];
        float l[3] = { len(b - a), len(c - b), len(a - c) };
        const int k = static_cast<int>(std::max_element(l, l + 3) - l);
        if (k == 1) { const V q = a; a = b; b = c; c = q; } else if (k == 2) { const V q = c; c = b; b = a; a = q; }
        const V n = norm(cross(b - a, c - a)), e = norm(b - a);
        if (len(n) < 0.5f) { continue; }
        const int rows = std::max(1, static_cast<int>(std::ceil(len(cross(b - a, c - a)) / len(b - a) / step)));
        for (int i = 0; i <= rows; ++i) {
            const V p = a + (c - a) * (static_cast<float>(i) / rows), q = b + (c - b) * (static_cast<float>(i) / rows);
            const int m = std::max(1, static_cast<int>(std::ceil(len(q - p) / step)));
            for (int j = 0; j <= m; ++j) { surf.push_back({ p + (q - p) * (static_cast<float>(j) / m), n, e }); }
        }
    }
    const size_t N = static_cast<size_t>(nx) * ny * nz;
    dist.assign(N, kFar); air.assign(N, 0);
    std::vector<uint8_t> wall(N, 0);
    const int r = static_cast<int>(std::ceil(kFar / cell));
    std::vector<uint8_t> done(N, 0);
    for (const Pt& s0 : surf) {
        const V q = (s0.p - org) * (1 / cell);
        const int x = static_cast<int>(q.x), y = static_cast<int>(q.y), z = static_cast<int>(q.z);
        const size_t at = (static_cast<size_t>(z) * ny + y) * nx + x;
        wall[at] = 1;
        if (done[at] >= 6) { continue; }       // six points of one cell say enough
        ++done[at];
        for (int k = std::max(0, z - r); k <= std::min(nz - 1, z + r); ++k) {
            for (int j = std::max(0, y - r); j <= std::min(ny - 1, y + r); ++j) {
                const float dy = (j + 0.5f - q.y) * cell, dz = (k + 0.5f - q.z) * cell, yz = dy * dy + dz * dz;
                if (yz > kFar * kFar) { continue; }
                float* row = &dist[(static_cast<size_t>(k) * ny + j) * nx];
                for (int i = std::max(0, x - r); i <= std::min(nx - 1, x + r); ++i) { const float dx = (i + 0.5f - q.x) * cell, d2 = dx * dx + yz; if (d2 < row[i] * row[i]) { row[i] = std::sqrt(d2); } }
            }
        }
    }
    std::vector<size_t> q = { 0 }; air[0] = 1;
    const size_t st[3] = { 1, static_cast<size_t>(nx), static_cast<size_t>(nx) * ny };
    while (!q.empty()) {
        const size_t i = q.back(); q.pop_back();
        const size_t x = i % nx, y = i / nx % ny, z = i / st[2];
        const bool ok[6] = { x > 0, x < static_cast<size_t>(nx) - 1, y > 0, y < static_cast<size_t>(ny) - 1, z > 0, z < static_cast<size_t>(nz) - 1 };
        for (int k = 0; k < 6; ++k) { if (!ok[k]) { continue; } const size_t j = k & 1 ? i + st[k / 2] : i - st[k / 2]; if (!air[j] && !wall[j]) { air[j] = 1; q.push_back(j); } }
    }
    for (size_t i = 0; i < N; ++i) { if (wall[i]) { air[i] = 1; } }       // a wall's own cell: its distance counts
    float t = 0.007f;
    for (;;) {
        std::vector<uint64_t> key; std::vector<size_t> idx(surf.size());
        for (const Pt& p : surf) { key.push_back((static_cast<uint64_t>((p.p.x - org.x) / t) << 42) | (static_cast<uint64_t>((p.p.y - org.y) / t) << 21) | static_cast<uint64_t>((p.p.z - org.z) / t)); }
        for (size_t i = 0; i < idx.size(); ++i) { idx[i] = i; }
        std::sort(idx.begin(), idx.end(), [&](size_t a, size_t b) { return key[a] != key[b] ? key[a] < key[b] : a < b; });
        thin.clear();
        for (size_t i = 0; i < idx.size(); ++i) { if (!i || key[idx[i]] != key[idx[i - 1]]) { thin.push_back(surf[idx[i]].p); } }
        if (thin.size() < 16000) { break; }
        t *= 1.3f;
    }
}

// is the slab of b between its face (axis k, side s) and that face moved out by g allowed?
static bool free_slab(const Box& b, int k, int s, float g, float tol)
{
    const int i = (k + 1) % 3, j = (k + 2) % 3; const float q = std::max(0.008f, cell * 0.9f);
    const int ni = std::max(1, static_cast<int>(std::ceil(2 * b.h[i] / q))), nj = std::max(1, static_cast<int>(std::ceil(2 * b.h[j] / q))), nk = std::max(1, static_cast<int>(std::ceil(g / q)));
    for (int z = nk; z > 0; --z) {
        const V o = b.c + b.a[k] * (s * (b.h[k] + g * z / nk));
        for (int x = 0; x <= ni; ++x) { for (int y = 0; y <= nj; ++y) { if (field(o + b.a[i] * (b.h[i] * (2.0f * x / ni - 1)) + b.a[j] * (b.h[j] * (2.0f * y / nj - 1))) > tol) { return false; } } }
    }
    return true;
}

static bool grow(Box& b, float tol, std::mt19937& rng)
{
    const float t = std::max(tol, kThin + 0.001f);
    for (int k = 0; k < 3; ++k) { b.h[k] = kThin; }
    if (!free_slab(b, 0, 1, 0.0001f, t) || !free_slab(b, 0, -1, 0.0001f, t)) { return false; }
    int order[6] = { 0, 1, 2, 3, 4, 5 };
    for (float g : { 0.32f, 0.16f, 0.08f, 0.04f, 0.02f, 0.01f, 0.005f, 0.0025f }) {
        for (bool any = true; any;) {
            any = false;
            for (int i = 5; i > 0; --i) { std::swap(order[i], order[rng() % (i + 1)]); }
            for (int f : order) {
                const int k = f / 2, s = f & 1 ? 1 : -1;
                if (free_slab(b, k, s, g, t)) { b.c = b.c + b.a[k] * (s * g / 2); b.h[k] += g / 2; any = true; }
            }
        }
    }
    return true;
}

using Bits = std::vector<uint64_t>;
static size_t gain(const Bits& a, const Bits& have) { size_t n = 0; for (size_t i = 0; i < a.size(); ++i) { n += __popcnt64(a[i] & ~have[i]); } return n; }
static Bits covers(const Box& b, float tol) { Bits o((thin.size() + 63) / 64, 0); for (size_t i = 0; i < thin.size(); ++i) { if (outside(b, thin[i]) <= tol) { o[i / 64] |= 1ull << (i % 64); } } return o; }

static std::vector<Box> cover(float tol, int most, std::mt19937& rng, size_t* left)
{
    std::vector<Box> C; std::vector<Bits> B;
    const size_t words = (thin.size() + 63) / 64;
    Bits had(words, 0);
    const auto seed = [&](const Pt& s, int way) {
        Box b; V n = s.n, e = s.e;
        if (way == 0) { b.a[0] = { 1, 0, 0 }; b.a[1] = { 0, 1, 0 }; b.a[2] = { 0, 0, 1 }; }
        else {
            if (way >= 2) {                     // along a far neighbour on the same face: long edges of a fine mesh are short
                const Pt& o = surf[rng() % surf.size()];
                V d = o.p - s.p; d = d - n * dot(d, n);
                if (way == 3) { d = cross(n, { 0, 1, 0 }); }
                if (way == 4) { d = o.e - n * dot(o.e, n); }
                if (len(d) > 1e-3f) { e = norm(d); }
            }
            b.a[0] = n; b.a[1] = e; b.a[2] = cross(n, e);
        }
        b.c = s.p - n * (rng() % 3 * 0.003f);
        if (rng() % 4 == 0) {                   // from the middle of the solid behind this place, if there is any
            float d = 0; while (d < 2.0f && field(s.p - n * (d + 0.02f)) <= 0) { d += 0.02f; }
            if (d > 0) { b.c = s.p - n * (d * 0.5f); }
        }
        if (!grow(b, tol, rng)) { return; }
        Bits c = covers(b, tol);
        size_t k = 0; for (uint64_t w : c) { k += __popcnt64(w); }
        if (!k) { return; }
        bool fresh = false;
        for (size_t i = 0; i < words; ++i) { fresh |= (c[i] & ~had[i]) != 0; had[i] |= c[i]; }
        // one box that another makes needless is dropped at once
        if (!fresh) {
            for (size_t i = 0; i < B.size(); ++i) { if (gain(c, B[i]) == 0) { return; } }
        }
        C.push_back(b); B.push_back(std::move(c));
    };
    for (int i = 0; i < 5000; ++i) { seed(surf[rng() % surf.size()], i % 5); }
    std::vector<int> best;
    Bits all(words, 0);
    for (int round = 0; round < 3; ++round) {
        for (int t = 0; t < 60; ++t) {
            Bits have(words, 0); std::vector<int> pick;
            for (;;) {
                size_t g[3] = {}; int w[3] = { -1, -1, -1 };
                for (int i = 0; i < static_cast<int>(C.size()); ++i) {
                    const size_t x = gain(B[i], have);
                    if (x > g[2]) { g[2] = x; w[2] = i; if (g[2] > g[1]) { std::swap(g[1], g[2]); std::swap(w[1], w[2]); } if (g[1] > g[0]) { std::swap(g[0], g[1]); std::swap(w[0], w[1]); } }
                }
                if (w[0] < 0) { break; }
                int k = t ? static_cast<int>(rng() % 3) : 0;
                while (w[k] < 0 || g[k] * 10 < g[0] * 7) { --k; }
                pick.push_back(w[k]);
                for (size_t i = 0; i < words; ++i) { have[i] |= B[w[k]][i]; }
                if (!best.empty() && pick.size() >= best.size()) { break; }
                if (pick.size() > 160) { break; }
            }
            for (size_t i = 0; i < pick.size();) {          // is one of them covered by the others?
                Bits h(words, 0); for (size_t j = 0; j < pick.size(); ++j) { if (j != i) { for (size_t k = 0; k < words; ++k) { h[k] |= B[pick[j]][k]; } } }
                if (gain(B[pick[i]], h) == 0) { pick.erase(pick.begin() + i); } else { ++i; }
            }
            Bits h(words, 0); for (int i : pick) { for (size_t k = 0; k < words; ++k) { h[k] |= B[i][k]; } }
            if (gain(had, h) == 0 && (best.empty() || pick.size() < best.size())) { best = pick; all = h; }
            if (t > 8 && static_cast<int>(best.size()) > 10 * most) { break; }
        }
        if (round == 2 || static_cast<int>(best.size()) > 10 * most) { break; }
        // more seeds where the coverage is thin, and near the chosen boxes
        std::vector<size_t> lack;
        for (size_t i = 0; i < thin.size(); ++i) { int n = 0; for (int b : best) { n += B[b][i / 64] >> (i % 64) & 1; } if (n <= 1) { lack.push_back(i); } }
        for (int i = 0; i < 2500 && !lack.empty(); ++i) {
            const V p = thin[lack[rng() % lack.size()]]; const Pt* s = nullptr; float d = 1e9f;
            for (int k = 0; k < 400; ++k) { const Pt& c = surf[rng() % surf.size()]; const float x = len(c.p - p); if (x < d) { d = x; s = &c; } }
            if (s) { seed(*s, i % 5); }
        }
    }
    *left = 0;
    for (size_t i = 0; i < thin.size(); ++i) { if (!(all[i / 64] >> (i % 64) & 1)) { ++*left; } }
    std::vector<Box> out; for (int i : best) { out.push_back(C[i]); }
    return out;
}

// how badly the boxes fit: what is drawn and lies out of them, and their own surface off the drawn; beyond tol it costs far more
static float cost1(float d, float tol) { const float x = d / 0.01f, e = (d - tol) * 1000; return x * x + (e > 0 ? 300 * e + 200 * e * e * e : 0.0f); }   // one far corner costs more than many that miss by a little
// what is drawn and not in a box: a seam between two boxes is twice as wide as this, so it is closed first
static float cost2(float d, float tol) { const float e = (d - 0.003f) * 1000; return cost1(d, tol) + (e > 0 ? 0.4f * e * e : 0.0f); }
static float shell(const std::vector<Box>& B, size_t b, float tol)
{
    const Box& o = B[b]; float sum = 0; const float q = std::max(0.014f, std::cbrt(8 * o.h[0] * o.h[1] * o.h[2]) / 14);
    for (int k = 0; k < 3; ++k) {
        const int i = (k + 1) % 3, j = (k + 2) % 3;
        const int ni = std::max(1, static_cast<int>(std::ceil(2 * o.h[i] / q))), nj = std::max(1, static_cast<int>(std::ceil(2 * o.h[j] / q)));
        const float w = 4 * o.h[i] * o.h[j] / ((ni + 1.0f) * (nj + 1.0f)) / 1e-4f;
        for (int s = -1; s <= 1; s += 2) { for (int x = 0; x <= ni; ++x) { for (int y = 0; y <= nj; ++y) {
            const V p = o.c + o.a[k] * (s * o.h[k]) + o.a[i] * (o.h[i] * (2.0f * x / ni - 1)) + o.a[j] * (o.h[j] * (2.0f * y / nj - 1));
            bool in = false;
            for (size_t c = 0; c < B.size() && !in; ++c) { if (c != b) { const V d = p - B[c].c; in = std::fabs(dot(d, B[c].a[0])) < B[c].h[0] - 1e-4f && std::fabs(dot(d, B[c].a[1])) < B[c].h[1] - 1e-4f && std::fabs(dot(d, B[c].a[2])) < B[c].h[2] - 1e-4f; } }
            if (!in) { sum += w * cost1(field(p), tol); }
        } } }
    }
    return sum;
}
static std::vector<Box> settle(std::vector<Box> B, float tol, float area)
{
    const float per = area / thin.size() / 1e-4f;
    std::vector<std::vector<float>> D;
    for (const Box& b : B) { std::vector<float> d; for (V p : thin) { d.push_back(outside(b, p)); } D.push_back(d); }
    for (float g : { 0.008f, 0.004f, 0.002f, 0.001f }) {
        for (int round = 0; round < 12; ++round) {
            bool moved = false;
            for (size_t i = 0; i < B.size(); ++i) {
                std::vector<float> rest(thin.size(), 1.0f);
                for (size_t j = 0; j < B.size(); ++j) { if (j != i) { for (size_t p = 0; p < thin.size(); ++p) { rest[p] = std::min(rest[p], D[j][p]); } } }
                // only what is near this box, and not well inside another, can change
                std::vector<uint32_t> near; const float reach = std::sqrt(B[i].h[0] * B[i].h[0] + B[i].h[1] * B[i].h[1] + B[i].h[2] * B[i].h[2]) + 0.10f;
                for (size_t p = 0; p < thin.size(); ++p) { if (rest[p] > 0 && len(thin[p] - B[i].c) < reach + std::max(0.0f, rest[p] - 0.10f)) { near.push_back(static_cast<uint32_t>(p)); } }
                const auto whole = [&](const Box& b, std::vector<float>* d) {
                    float s = 0; (void)d;
                    for (uint32_t p : near) { s += per * cost2(std::min(outside(b, thin[p]), rest[p]), tol); }
                    const Box was = B[i]; B[i] = b; s += shell(B, i, tol); B[i] = was; return s;
                };
                std::vector<float> d, e; float now = whole(B[i], &d);
                for (int m = 0; m < 18; ++m) {
                    Box b = B[i];
                    if (m < 12) {
                        const int k = m / 4; const float x = m & 1 ? g : -g; const int s = m & 2 ? 1 : -1;
                        if (b.h[k] + x / 2 < kThin) { continue; }
                        b.h[k] += x / 2; b.c = b.c + b.a[k] * (s * x / 2);
                    } else {
                        const int k = (m - 12) / 2; const float r = std::max(b.h[(k + 1) % 3], b.h[(k + 2) % 3]), t = (m & 1 ? g : -g) / r;
                        const V u = b.a[(k + 1) % 3], v = b.a[(k + 2) % 3];
                        b.a[(k + 1) % 3] = norm(u * std::cos(t) + v * std::sin(t)); b.a[(k + 2) % 3] = norm(v * std::cos(t) - u * std::sin(t));
                    }
                    const float c = whole(b, &e);
                    if (c < now * 0.9995f) { now = c; B[i] = b; d.swap(e); moved = true; }
                }
                for (size_t p = 0; p < thin.size(); ++p) { D[i][p] = outside(B[i], thin[p]); }
            }
            if (!moved) { break; }
        }
    }
    return B;
}
static void worst(const std::vector<Box>& B, float* a, float* b)
{
    *a = *b = 0;
    V pa = {}, pb = {}; size_t ib = 0;
    for (const Pt& p : surf) { float m = 9; for (const Box& x : B) { m = std::min(m, outside(x, p.p)); } if (m > *a) { *a = m; pa = p.p; } }
    for (size_t i = 0; i < B.size(); ++i) {
        const Box& o = B[i];
        for (int k = 0; k < 3; ++k) {
            const int u = (k + 1) % 3, v = (k + 2) % 3, nu = std::max(1, static_cast<int>(std::ceil(2 * o.h[u] / 0.008f))), nv = std::max(1, static_cast<int>(std::ceil(2 * o.h[v] / 0.008f)));
            for (int s = -1; s <= 1; s += 2) { for (int x = 0; x <= nu; ++x) { for (int y = 0; y <= nv; ++y) {
                const V p = o.c + o.a[k] * (s * o.h[k]) + o.a[u] * (o.h[u] * (2.0f * x / nu - 1)) + o.a[v] * (o.h[v] * (2.0f * y / nv - 1));
                bool in = false; for (size_t c = 0; c < B.size() && !in; ++c) { in = c != i && outside(B[c], p) <= 0; }
                if (!in && field(p) > *b) { *b = field(p); pb = p; ib = i; }
            } } }
        }
    }
    std::fprintf(stderr, "    %zu boxes: out %.1f at %.3f %.3f %.3f; off %.1f at %.3f %.3f %.3f, box %zu\n", B.size(), *a * 1000, pa.x, pa.y, pa.z, *b * 1000, pb.x, pb.y, pb.z, ib);
}

// settled, and the places between the asked points that lie too far out asked too, until none does
static std::vector<Box> tighten(std::vector<Box> B, float tol, float area, float* a, float* b, int rounds = 5)
{
    for (int round = 0; round < rounds; ++round) {
        B = settle(B, tol, area); worst(B, a, b);
        if (std::max(*a, *b) > 0.045f) { break; }         // hopeless
        if (*a < kMost + 0.0005f && *b < kMost + 0.0003f) { break; }
        if (*b >= kMost + 0.0003f) { tol -= 0.0007f; }
        size_t n = 0;
        for (size_t i = 0; i < surf.size(); ++i) {
            float m = 9; for (const Box& x : B) { m = std::min(m, outside(x, surf[i].p)); }
            if (m > kMost - 0.0005f && n++ % 3 == 0) { thin.push_back(surf[i].p); }
        }
    }
    return B;
}

int main(int argc, char** argv)
{
    FILE* f = argc > 2 ? std::fopen(argv[1], "rb") : nullptr; uint32_t n[2];
    if (!f || std::fread(n, 4, 2, f) != 2) { return 2; }
    vtx.resize(n[0]); tri.resize(3 * static_cast<size_t>(n[1]));
    if (std::fread(vtx.data(), 12, n[0], f) != n[0] || std::fread(tri.data(), 12, n[1], f) != n[1]) { return 2; }
    std::fclose(f);
    const int most = std::atoi(argv[2]);
    ground = 1e9f;
    for (V p : vtx) { ground = std::min(ground, p.y); }
    prepare();
    kept = argc > 4 && std::sscanf(argv[4], "%f,%f,%f,%f,%f,%f,%f", &keep[0], &keep[1], &keep[2], &keep[3], &keep[4], &keep[5], &keep[6]) == 7;
    if (argc > 5) { kMost = static_cast<float>(std::atof(argv[5])); }
    float area = 0; for (size_t t = 0; t < tri.size(); t += 3) { area += 0.5f * len(cross(vtx[tri[t + 1]] - vtx[tri[t]], vtx[tri[t + 2]] - vtx[tri[t]])); }
    std::vector<Box> best; float score = 1e9f, bt = 0;
    if (FILE* g = argc > 3 ? std::fopen(argv[3], "r") : nullptr) {
        Box x; bt = kMost - 0.001f;
        while (std::fscanf(g, "%f %f %f %f %f %f %f %f %f %f %f %f %f %f %f", &x.c.x, &x.c.y, &x.c.z, &x.a[0].x, &x.a[0].y, &x.a[0].z, &x.a[1].x, &x.a[1].y, &x.a[1].z, &x.a[2].x, &x.a[2].y, &x.a[2].z, &x.h[0], &x.h[1], &x.h[2]) == 15) {
            for (float& h : x.h) { h = std::max(h, kThin); }
            best.push_back(x);
        }
        std::fclose(g);
    }
    for (float tol : { 0.006f, 0.008f, 0.010f, 0.012f, 0.014f, 0.016f, 0.0185f, kMost }) {
        if (!best.empty() && bt > 0 && score > 1e8f) { break; }
        if ((score < 1e8f && tol * 150 - 0.9f > score)) { continue; }
        std::mt19937 rng(12345); size_t left;
        const std::vector<Box> B = cover(tol, most, rng, &left);
        const float s = B.size() + 0.15f * (tol * 1000 - 6) + (static_cast<int>(B.size()) > most ? 100 + 5.0f * B.size() : 0) + (left ? 1000 : 0);
        std::fprintf(stderr, "  %.1f mm: %zu boxes, %zu of %zu points left\n", tol * 1000, B.size(), left, thin.size());
        if (!B.empty() && s < score) { score = s; best = B; bt = tol; }
    }
    float a = 0, b = 0;
    if (best.empty()) { std::printf("0 0 0 0\n"); return 0; }
    best = tighten(best, std::min(kMost - 0.001f, std::max(bt, 0.010f)), area, &a, &b);
    // still more boxes than asked for: the one that is missed least goes, the others are moved to close the gap, as long as it fits
    while (static_cast<int>(best.size()) > most && std::max(a, b) < kMost + 0.0045f) {
        std::vector<std::pair<float, size_t>> need(best.size());
        for (size_t i = 0; i < best.size(); ++i) { need[i] = { 0.0f, i }; }
        for (V p : thin) {
            float d0 = 9, d1 = 9; size_t w = 0;
            for (size_t i = 0; i < best.size(); ++i) { const float d = outside(best[i], p); if (d < d0) { d1 = d0; d0 = d; w = i; } else if (d < d1) { d1 = d; } }
            if (d1 > 0.012f) { need[w].first += (d1 - 0.012f) * (d1 - 0.012f); }
        }
        std::sort(need.begin(), need.end());
        bool went = false;
        for (size_t t = 0; t < std::min<size_t>(4, need.size()) && !went; ++t) {
            std::vector<Box> B = best; B.erase(B.begin() + need[t].second);
            float x, y; B = tighten(B, kMost - 0.001f, area, &x, &y, 3);
            if (std::max(x, y) < std::max(kMost + 0.0006f, std::max(a, b) - 0.0001f)) { best = B; a = x; b = y; went = true; }
        }
        std::fprintf(stderr, "  %zu boxes: %.1f / %.1f mm\n", best.size(), 1000 * a, 1000 * b);
        if (!went) { break; }
    }
    std::printf("%zu %.4f %.4f %.4f\n", best.size(), bt, a, b);
    for (const Box& x : best) { std::printf("%.5f %.5f %.5f  %.6f %.6f %.6f  %.6f %.6f %.6f  %.6f %.6f %.6f  %.5f %.5f %.5f\n", x.c.x, x.c.y, x.c.z, x.a[0].x, x.a[0].y, x.a[0].z, x.a[1].x, x.a[1].y, x.a[1].z, x.a[2].x, x.a[2].y, x.a[2].z, x.h[0], x.h[1], x.h[2]); }
    return 0;
}
