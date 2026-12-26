// ctlobj_logic.h - which entries of the engine's level query are game objects of the layout everybody here reads (pure, unit-tested:
// src/tests/ctlobj_logic_test.cpp).
//
// The query gives IControlObject pointers, and "entry - 24" is the object ONLY for a class that keeps its control object at +24. Read from the
// RTTI of gamedll (Steam build of 2026-11-29), 2026-12-19: 273 classes do (every model, item, prop, enemy, trigger, car); 258 keep it at +0
// (areas, sound / fx emitters, spawners), 8 at +16 (LightObject, LightDI, LodObject, SelectionObject ...), 1 at +32 (TerrainObject), 30 at
// +80 and further (markers, encounter points). 24 bytes before a light's control object is 8 bytes before its heap block: the heap's own
// header. Session of 2026-12-19, 12:35:40.988: BodyGrabIsAi took three such headers (90009000F67FC025 ...) for a vtable - three caught faults.
//
// A vtable says itself where it sits: the word before it is the CompleteObjectLocator, whose second field is the offset of this vtable's
// pointer in the whole object.
#pragma once
#include <cstdint>

namespace ctlobj {

constexpr uint32_t kOffset = 24;

// the x64 CompleteObjectLocator, as it lies in the image
struct Locator { uint32_t signature, offset, cdOffset, typeRva, classRva, selfRva; };

enum class Is { Object, OtherLayout, NoObject, Unknown };

// vtInImage / locInImage: the entry's first word, and the word before the vtable, point into the game's or the engine's image.
// locRva: where the locator lies in that image (its own selfRva must say the same, or it is no locator).
inline Is Judge(bool vtInImage, bool locInImage, const Locator& l, uint32_t locRva)
{
    if (!vtInImage) { return Is::NoObject; }
    if (!locInImage || l.signature != 1 || l.selfRva != locRva) { return Is::Unknown; }
    return l.offset == kOffset ? Is::Object : Is::OtherLayout;
}
// Only what is PROVEN to be something else is left out: an entry the RTTI does not speak about stays in, as before.
inline bool Keep(Is is) { return is == Is::Object || is == Is::Unknown; }

// O1: what was left out of the lists since the last line, by kind.
struct Drops {
    unsigned lists = 0, entries = 0, at0 = 0, at16 = 0, at32 = 0, far_ = 0, none = 0;
    unsigned full = 0, missed = 0;   // O2: searches whose caller had no room for all, and how many bodies that was
    unsigned Sum() const { return at0 + at16 + at32 + far_ + none; }
    void Note(Is is, uint32_t offset)
    {
        if (is == Is::NoObject) { ++none; return; }
        if (is != Is::OtherLayout) { return; }
        ++(offset == 0 ? at0 : offset == 16 ? at16 : offset == 32 ? at32 : far_);
    }
};

// A vtable is judged once (they never move while the game runs).
constexpr int kMemo = 1024;
struct Memo {
    uintptr_t vt[kMemo] = {};
    Is is[kMemo] = {};
    uint32_t at[kMemo] = {};   // where this class keeps its control object
    int n = 0;
    static int Slot(uintptr_t v) { return static_cast<int>(((v >> 3) * 2654435761u) >> 7) & (kMemo - 1); }
    bool Find(uintptr_t v, Is* out, uint32_t* offset = nullptr) const
    {
        for (int i = 0, s = Slot(v); i < 16; ++i, s = (s + 1) & (kMemo - 1)) {
            if (vt[s] == v) { *out = is[s]; if (offset) { *offset = at[s]; } return true; }
            if (!vt[s]) { return false; }
        }
        return false;
    }
    void Put(uintptr_t v, Is x, uint32_t offset = 0)
    {
        for (int i = 0, s = Slot(v); i < 16; ++i, s = (s + 1) & (kMemo - 1)) {
            if (!vt[s] || vt[s] == v) { n += !vt[s]; vt[s] = v; is[s] = x; at[s] = offset; return; }
        }
    }
};

}  // namespace ctlobj
