// propstab_logic.h - P1 (PHYSICS, 2026-12-15): does a held point or edge go into a PROP, how deep, and what holds it there? Pure, engine-free.
// The tip rows are tip_logic.h's; the target is a part of a prop with a material (propphys_table.inc) instead of flesh. What each material
// asks for (J) and how hard it holds are tuning figures (named here), not measured ones. Tests: tests/propstab_logic_test.cpp.
#pragma once
#include <cmath>
#include <cstring>
#include <initializer_list>

namespace propstab {

enum class Mat : int { Solid = 0, Soft = 1, Plastic = 2, Wood = 3, Sheet = 4 };   // Solid: nothing goes in
inline const char* MatClassName(Mat m)
{
    static const char* const n[] = { "solid", "soft", "plastic", "wood", "thin sheet" };
    return n[static_cast<int>(m)];
}
// The inventory's material name -> how it takes a blade. flagged: the part carries kPF_pierceable (a thin part of an otherwise solid metal).
inline Mat MatOf(const char* name, bool flagged)
{
    struct R { const char* n; Mat m; };
    static const R k[] = {
        { "cardboard", Mat::Soft }, { "paper", Mat::Soft }, { "foam", Mat::Soft }, { "fabric_upholstery", Mat::Soft }, { "cloth", Mat::Soft },
        { "straw", Mat::Soft }, { "leather", Mat::Soft }, { "cord_wrap", Mat::Soft }, { "tape_wrap", Mat::Soft },
        { "polymer_hdpe", Mat::Plastic }, { "polymer", Mat::Plastic }, { "polymer_light", Mat::Plastic }, { "rubber", Mat::Plastic },
        { "wood_hard", Mat::Wood }, { "wood_soft", Mat::Wood }, { "wood_plywood", Mat::Wood },
        { "steel_sheet", Mat::Sheet }, { "aluminium", Mat::Sheet },
    };
    if (!name || !*name) { return Mat::Solid; }
    for (const R& r : k) { if (!std::strcmp(r.n, name)) { return r.m; } }
    return flagged && !std::strcmp(name, "steel_mild") ? Mat::Sheet : Mat::Solid;
}

// How the weapon meets it: a point; a blade's end driven along the weapon; an edge standing off it (an axe).
enum class Form : int { Point = 0, Thrust = 1, Chop = 2 };
inline const char* FormName(Form f) { return f == Form::Point ? "a point" : f == Form::Thrust ? "a blade's tip" : "an edge"; }
// cosHaft: the tip's axis against the hand -> tip line
inline Form FormOf(bool edge, float cosHaft) { return !edge ? Form::Point : cosHaft > 0.7071f ? Form::Thrust : Form::Chop; }

struct Row { float needJ; float chopK; float resistN; float holdN, holdNPerM; float snapNm; };
inline Row RowOf(Mat m)
{
    switch (m) {
    case Mat::Soft:    return { 1.5f, 2.0f, 40.0f, 8.0f, 150.0f, 15.0f };       // any point or edge, a weak hold
    case Mat::Plastic: return { 5.0f, 4.0f, 100.0f, 40.0f, 1200.0f, 80.0f };    // an edge only with a hard chop
    case Mat::Wood:    return { 7.0f, 3.0f, 500.0f, 80.0f, 3000.0f, 150.0f };
    case Mat::Sheet:   return { 9.0f, 4.0f, 60.0f, 110.0f, 2200.0f, 200.0f };   // once through the skin little stops it; the torn lips hold
    default:           return {};
    }
}
constexpr float kRefWidthM = 0.03f;
constexpr float kPointK = 0.7f;            // a real point needs less than a blade's broad tip
constexpr float kTouchM = 0.02f;           // the tip this near the surface is at it
constexpr float kOffAxisDeg = 35.0f, kChopOffAxisDeg = 55.0f;
constexpr float kMinFacing = 0.35f;        // the axis against the surface's inward normal (70 deg off = it skids)
constexpr float kMinDepthM = 0.015f;
constexpr float kMaxPullN = 380.0f;        // one hand pulls 420 at most (heavy_hand_force_n): it can always be pulled out

enum class V : int { Away = 0, Glance = 1, Stop = 2, Solid = 3, In = 4 };
struct In {
    Mat mat = Mat::Solid;
    Form form = Form::Point;
    float vel[3] = {};      // the tip against the prop (m/s)
    float axis[3] = {};     // unit, the way the tip points
    float normal[3] = {};   // the surface's outward unit normal
    float kg = 1.0f;        // the weapon and the arm behind it
    float outM = 1.0f;      // the tip to the surface: + outside, - inside
    float widthM = kRefWidthM, maxDepthM = 0.1f;
    float throughM = 10.0f; // from the entry to the prop's far side along the axis
};
struct Out { V v = V::Away; float alongMps = 0, angleDeg = 0, energyJ = 0, needJ = 0, depthM = 0, pullN = 0, snapNm = 0; };

inline float Clamp(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
inline float PullN(Mat m, float depthM, float widthM)
{
    const Row r = RowOf(m);
    return std::fmin(kMaxPullN, r.holdN + r.holdNPerM * depthM * Clamp(widthM / kRefWidthM, 0.5f, 2.0f));
}
inline float SnapNm(Mat m, float depthM) { return RowOf(m).snapNm * Clamp(depthM / 0.06f, 0.5f, 1.25f); }

inline Out Decide(const In& in)
{
    Out o;
    const float sp = std::sqrt(in.vel[0] * in.vel[0] + in.vel[1] * in.vel[1] + in.vel[2] * in.vel[2]);
    if (!std::isfinite(sp) || !std::isfinite(in.outM)) { return o; }
    o.alongMps = in.vel[0] * in.axis[0] + in.vel[1] * in.axis[1] + in.vel[2] * in.axis[2];
    if (in.outM > kTouchM || o.alongMps <= 0.05f) { return o; }
    o.angleDeg = std::acos(Clamp(o.alongMps / sp, -1.0f, 1.0f)) * 57.29578f;
    o.energyJ = 0.5f * std::fmax(in.kg, 0.05f) * o.alongMps * o.alongMps;
    const Row r = RowOf(in.mat);
    o.needJ = r.needJ * (in.form == Form::Point ? kPointK : in.form == Form::Chop ? r.chopK : 1.0f);
    const float facing = -(in.axis[0] * in.normal[0] + in.axis[1] * in.normal[1] + in.axis[2] * in.normal[2]);
    if (o.angleDeg > (in.form == Form::Chop ? kChopOffAxisDeg : kOffAxisDeg) || facing < kMinFacing) { o.v = V::Glance; return o; }
    if (in.mat == Mat::Solid) { o.v = V::Solid; return o; }
    if (o.energyJ < o.needJ) { o.v = V::Stop; return o; }
    const float w = Clamp(in.widthM / kRefWidthM, 0.5f, 2.0f);
    const float d = (o.energyJ - o.needJ) / (r.resistN * w * (in.form == Form::Chop ? 2.0f : 1.0f));
    o.depthM = std::fmin(std::fmax(d, kMinDepthM), std::fmin(in.maxDepthM, std::fmax(in.throughM, 0.005f)));
    o.pullN = PullN(in.mat, o.depthM, in.widthM);
    o.snapNm = SnapNm(in.mat, o.depthM);
    o.v = V::In;
    return o;
}

// ---- W1b: A SHARP WEAPON INTO THE LEVEL'S WOOD (the rule; nothing carries it out yet) ----
// What the level is made of is the ray's surface id (SCollision + 56, SUSPECTED; the engine's surface_id.def order). Readings until 2026-12-19:
//   the level: 12 furniture_int_d; 18 int_low_wall_school_a (two, test 7).
//   props' own surface lists, the same numbers (30 meshes, session of 2026-12-19): 12 = every wooden one (chair, boxes, planks, crate) and most
//   cardboard; 13 plastic and rubber; 15 glass; 17 steel; 18 on a STOOL, a CRATE and a CARTON - so 18 is no proof of stone.
// Only 12 is ever taken for wood, and no row is proven until a session's [PROPSTAB] MATERIAL lines agree: until then the rule says what it WOULD do.
struct LevelRow { int surf; Mat mat; bool proven; };
inline const LevelRow* LevelRowOf(int surf)
{
    static const LevelRow k[] = { { 12, Mat::Wood, false } };
    for (const LevelRow& r : k) { if (r.surf == surf) { return &r; } }
    return nullptr;
}
inline bool Has(const char* s, const char* word)   // case-blind
{
    if (!s) { return false; }
    const size_t n = std::strlen(word);
    for (; *s; ++s) {
        size_t i = 0;
        while (i < n && s[i] && (s[i] >= 'A' && s[i] <= 'Z' ? s[i] + 32 : s[i]) == word[i]) { ++i; }
        if (i == n) { return true; }
    }
    return false;
}
// What a mesh's NAME says it is made of: 1 wood, 0 something else, -1 nothing. Only to check the ids against, never to decide.
inline int NameSaysWood(const char* mesh)
{
    for (const char* w : { "concrete", "brick", "stone", "rock", "metal", "steel", "pipe", "glass", "asphalt", "carton", "cardboard", "plastic", "tile" }) { if (Has(mesh, w)) { return 0; } }
    for (const char* w : { "wood", "plank", "timber", "pallet", "crate", "plywood" }) { if (Has(mesh, w)) { return 1; } }
    return -1;
}
// A level mesh that moves by itself (a door, a gate): a weapon left in it would hang in the air when it opens.
inline bool LevelMoves(const char* mesh)
{
    for (const char* w : { "door", "gate", "shutter", "elevator", "drawer", "window" }) { if (Has(mesh, w)) { return true; } }
    return false;
}
struct LevelOut { Out o; bool would = false, does = false; const char* why = ""; };
// in = as for a prop, its mat is filled here. on = the (future) switch. would: it goes in by the rule; does: ... and the material is proven and the switch on.
inline LevelOut DecideLevel(In in, int surf, const char* mesh, bool on)
{
    LevelOut r;
    const LevelRow* row = LevelRowOf(surf);
    in.mat = row ? row->mat : Mat::Solid;
    if (row && (Has(mesh, "carton") || Has(mesh, "cardboard"))) { in.mat = Mat::Soft; }   // the game gives cardboard the wood's id
    r.o = Decide(in);
    if (!row) { r.why = "not wood"; return r; }
    if (r.o.v != V::In) { r.why = r.o.v == V::Stop ? "too weak" : r.o.v == V::Glance ? "it slides off" : "not at it"; return r; }
    if (!mesh || !*mesh) { r.why = "wood, but of no known mesh: it could be something that moves"; return r; }
    if (LevelMoves(mesh)) { r.why = "wood that moves (a door): left out"; return r; }
    r.would = true;
    r.does = on && row->proven;
    r.why = r.does ? "in" : row->proven ? "the switch is off" : "its material id is not proven yet";
    return r;
}
// The probe's memory: each mesh with each id is told once.
struct Readings {
    static constexpr int kMax = 300;
    unsigned key[kMax] = {};
    int n = 0;
    static unsigned Key(const char* mesh, int surf)
    {
        unsigned h = 2166136261u;
        for (const char* p = mesh ? mesh : ""; *p; ++p) { h = (h ^ static_cast<unsigned char>(*p)) * 16777619u; }
        return (h ^ static_cast<unsigned>(surf + 1)) * 16777619u;
    }
    bool New(const char* mesh, int surf)   // false: told before, or the list is full
    {
        const unsigned k = Key(mesh, surf);
        for (int i = 0; i < n; ++i) { if (key[i] == k) { return false; } }
        if (n >= kMax) { return false; }
        key[n++] = k;
        return true;
    }
};

// How far a point p inside (or on) the box goes along d before it leaves it (both in the box's frame; d unit).
inline float Through(const float mn[3], const float mx[3], const float p[3], const float d[3])
{
    float t = 1e9f;
    for (int k = 0; k < 3; ++k) {
        if (std::fabs(d[k]) < 1e-5f) { continue; }
        t = std::fmin(t, ((d[k] > 0.0f ? mx[k] : mn[k]) - p[k]) / d[k]);
    }
    return t > 1e8f || t < 0.0f ? 0.0f : t;
}

// ---- 3x4 row-major transforms (rotation + translation, the prop's scale kept) ----
inline void Pt(const float M[12], const float p[3], float o[3])
{
    for (int r = 0; r < 3; ++r) { o[r] = M[r * 4] * p[0] + M[r * 4 + 1] * p[1] + M[r * 4 + 2] * p[2] + M[r * 4 + 3]; }
}
inline bool Dir(const float M[12], const float d[3], float o[3])   // unit out
{
    for (int r = 0; r < 3; ++r) { o[r] = M[r * 4] * d[0] + M[r * 4 + 1] * d[1] + M[r * 4 + 2] * d[2]; }
    const float l = std::sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
    if (!(l > 1e-6f)) { return false; }
    for (int r = 0; r < 3; ++r) { o[r] /= l; }
    return true;
}
// M x R (R: 3x3 row-major), the columns made unit
inline void Rot(const float M[12], const float R[9], float o[9])
{
    for (int c = 0; c < 3; ++c) {
        float v[3];
        for (int r = 0; r < 3; ++r) { v[r] = M[r * 4] * R[c] + M[r * 4 + 1] * R[3 + c] + M[r * 4 + 2] * R[6 + c]; }
        const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        for (int r = 0; r < 3; ++r) { o[r * 3 + c] = l > 1e-6f ? v[r] / l : (r == c ? 1.0f : 0.0f); }
    }
}

}  // namespace propstab
