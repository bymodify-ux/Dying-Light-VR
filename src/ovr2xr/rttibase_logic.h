// rttibase_logic.h - N4: a pointer to one of an object's bases -> the object's start (what dynamic_cast<void*> does), out of the vtable's own type record. The
// engine hands out IPhysics*, which is 0x700 bytes INTO its CODEPhysics object; the fields we know count from the start. Reads memory: call it guarded.
#pragma once
#include <cstdint>

namespace rttibase {

// The record before a vtable: [0] = 1, [4] = how far this base is into the object, [12] = the class, [20] = its own address in the image.
// 0 = not such an object, or its start does not say the same class.
inline uintptr_t Start(uintptr_t obj, uintptr_t lo, uintptr_t hi)
{
    const auto record = [&](uintptr_t o) -> const uint32_t* {
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(o);
        if (vt < lo + 8 || vt >= hi || (vt & 7)) { return nullptr; }
        const uintptr_t col = reinterpret_cast<const uintptr_t*>(vt)[-1];
        if (col < lo || col + 24 > hi || (col & 3)) { return nullptr; }
        const uint32_t* c = reinterpret_cast<const uint32_t*>(col);
        return c[0] == 1 && lo + c[5] == col ? c : nullptr;
    };
    const uint32_t* c = record(obj);
    if (!c || c[1] > 0x10000 || (c[1] & 7)) { return 0; }
    const uintptr_t start = obj - c[1];
    const uint32_t* s = c[1] ? record(start) : c;
    return s && s[1] == 0 && s[3] == c[3] ? start : 0;
}

}  // namespace rttibase
