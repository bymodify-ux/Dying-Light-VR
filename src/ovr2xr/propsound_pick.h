// propsound_pick.h - which sound a prop makes, how loud, and how far the enemies hear it (PROPS PS1, Jay 2026-12-25: "If I throw a metal barrel at a
// zombie, there should be some slight metal SFX. Same for chairs (a mix of wood and metal), metal buckets vs plastic buckets"). Pure: no Windows, no
// globals, no allocation. The data is GENERATED (propsound_table.inc). tests/propsound_pick_test.cpp.
//   PropSoundPick(mesh, hitBy, mps, kg, roll, &pick, &state)  -> the prop's own sound; false = too soft a touch to hear
//   PropFleshPick(mesh, mps, kg, roll, &pick, &state)         -> the thump of the body it hit, to play WITH the first; false = none
//   PropNoiseM(mesh, mps, kg)                                 -> the radius for PropNoiseAt; 0 = nobody hears it
// A mesh's class: its row, else the families' tokens, else a material word in its name, else the default (a dull thud).
#pragma once
#include <cmath>
#include <cstring>
#include "propcatalog_logic.h"   // HasToken, MatFromWords
#include "propphys_logic.h"      // NormMesh

namespace propsound {

struct Pick { const char* name; float vol, pitch, minM; };          // = PropSoundAt's arguments
struct PickState { unsigned char last[64] = {}; };                  // the last variant of each set, + 1: one per player is enough
enum HitBy { kWorld = 0, kFlesh = 1, kRoll = 2 };                   // kRoll = rolling or scraping

struct SetRow { int first, n; };
struct ClassRow { const char* name; int set[3]; float vol, refKg, noise; bool soft; };
struct WordRow { ::propcat::Mat mat; int cls; };
struct NameRow { const char* name; int cls; };
#include "propsound_table.inc"
template <class T, int N> constexpr int Count(const T (&)[N]) { return N; }
static_assert(Count(kPsSets) <= 64, "PickState::last");

constexpr float kMinHitMps = 0.8f, kMinRollMps = 0.4f;   // slower is a prop being set down
constexpr float kFullMps = 10.0f;                        // as loud as it gets
constexpr float kMinVol = 0.03f;
constexpr float kNoiseFromMps = 2.5f, kNoiseFullMps = 14.0f, kNoiseMaxM = 30.0f, kNoiseMinM = 3.0f, kNoiseFullKg = 16.0f;

inline float Unit(float v) { return !(v > 0.0f) ? 0.0f : v > 1.0f ? 1.0f : v; }   // NaN = 0

inline int ClassOf(const char* mesh)
{
    char n[96];
    if (!::dlvr::propphys::NormMesh(mesh, n, sizeof(n))) { return 0; }
    int lo = 0, hi = Count(kPsMeshes) - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2, c = std::strcmp(kPsMeshes[mid].name, n);
        if (c == 0) { return kPsMeshes[mid].cls; }
        if (c < 0) { lo = mid + 1; } else { hi = mid - 1; }
    }
    for (const NameRow& t : kPsTokens) { if (::propcat::HasToken(n, t.name)) { return t.cls; } }
    const ::propcat::Mat m = ::propcat::MatFromWords(n);
    for (const WordRow& w : kPsWords) { if (w.mat == m) { return w.cls; } }
    return 0;
}

// one of the set's samples; with a state never the one it gave last
inline const char* Variant(int set, unsigned roll, PickState* st)
{
    const SetRow& s = kPsSets[set];
    const int last = st ? st->last[set] : 0;   // + 1
    roll ^= roll >> 16; roll *= 0x45D9F3Bu; roll ^= roll >> 16;   // a plain counter as the roll must not miss a variant
    int k = static_cast<int>(roll % static_cast<unsigned>(last ? s.n - 1 : s.n));
    if (last && k >= last - 1) { ++k; }
    if (st) { st->last[set] = static_cast<unsigned char>(k + 1); }
    return kPsSamples[s.first + k];
}

// 0..1: louder with speed and with weight against what the class weighs as recorded, never quieter for more of either
inline float Loud(float mps, float kg, float refKg, float fromMps)
{
    const float v = 0.2f + 0.8f * std::sqrt(Unit((mps - fromMps) / (kFullMps - fromMps)));
    const float w = 0.75f + 0.125f * std::log2(1.0f + Unit(kg / refKg / 3.0f) * 3.0f);   // 0.75 for nothing, 0.875 at refKg, 1 from 3 x refKg
    return v * w;
}

inline void Fill(const char* name, float loud, float vol, float mps, float kg, float refKg, unsigned roll, Pick* out)
{
    const float r = kg > 0.0f ? kg / refKg : 1.0f;
    float p = 1.0f - 0.06f * std::log2(r < 0.25f ? 0.25f : r > 8.0f ? 8.0f : r) - 0.05f * Unit(mps / kNoiseFullMps);   // lower with weight and speed
    p *= 1.0f + 0.04f * (static_cast<float>((roll >> 8) & 0xFF) / 127.5f - 1.0f);                                      // no two hits alike
    out->name = name;
    out->vol = Unit(vol * loud);
    out->pitch = p;
    out->minM = 1.5f + 4.5f * out->vol;
}

inline bool PropSoundPick(const char* mesh, int hitBy, float mps, float kg, unsigned roll, Pick* out, PickState* st = nullptr)
{
    const int by = hitBy == kFlesh || hitBy == kRoll ? hitBy : static_cast<int>(kWorld);
    const float from = by == kRoll ? kMinRollMps : kMinHitMps;
    if (!out || !(mps >= from)) { return false; }
    const ClassRow& c = kPsClasses[ClassOf(mesh)];
    const float loud = Loud(mps, kg, c.refKg, from), vol = c.vol * (by == kFlesh ? 0.6f : by == kRoll ? 0.35f : 1.0f);
    if (vol * loud < kMinVol) { return false; }
    Fill(Variant(c.set[by], roll, st), loud, vol, mps, kg, c.refKg, roll, out);
    return true;
}

inline bool PropFleshPick(const char* mesh, float mps, float kg, unsigned roll, Pick* out, PickState* st = nullptr)
{
    if (!out || !(mps >= 2.0f) || !(kg * mps >= 3.0f) || kPsClasses[ClassOf(mesh)].soft) { return false; }
    const bool heavy = kg * mps >= 40.0f;   // 8 kg at 5 m/s
    Fill(Variant(heavy ? kPsFleshHeavy : kPsFleshLight, roll, st), Loud(mps, kg, 10.0f, 2.0f), 0.8f, mps, kg, 10.0f, roll, out);
    return true;
}

// 30 m x how well the material carries x speed (nothing at 2.5 m/s, all of it at 14 m/s = a fall of 10 m) x weight (all of it from 16 kg). Under 3 m = 0
inline float PropNoiseM(const char* mesh, float mps, float kg)
{
    if (!(mps > kNoiseFromMps) || !(kg > 0.0f)) { return 0.0f; }
    const float v = std::pow(Unit((mps - kNoiseFromMps) / (kNoiseFullMps - kNoiseFromMps)), 0.8f);
    const float m = kNoiseMaxM * kPsClasses[ClassOf(mesh)].noise * v * std::pow(Unit(kg / kNoiseFullKg), 0.25f);
    return m < kNoiseMinM ? 0.0f : m;
}

}  // namespace propsound
