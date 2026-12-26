// blindprobe_logic.h - PHYSICS B1 (2026-12-18): who asks the game's "is the player hidden from this AI" question (PlayerDI slot 289).
// Engine-free: the key one call is counted under, and the counting table. The hook (cheats.cpp CheatHiddenFromAi) fills it; headwear.cpp
// takes it every 2 s and logs it as [BLIND].
#pragma once

#include <cstdint>

namespace blindprobe {

// The key: the return address into the game (its RVA), the caller's caller (RVA), the question's flag, and which AI asked.
constexpr uint64_t kOtherAi = 1ull << 62;   // asked by an AI without a bucket
constexpr uint64_t kFlag = 1ull << 63;      // the question's third argument was not 0
inline uint64_t Key(uint32_t ret, uint32_t parent, bool flag, bool other)
{
    return static_cast<uint64_t>(ret) | (static_cast<uint64_t>(parent & 0x3FFFFFFFu) << 32) | (flag ? kFlag : 0) | (other ? kOtherAi : 0);
}
inline uint32_t Ret(uint64_t k) { return static_cast<uint32_t>(k); }
inline uint32_t Parent(uint64_t k) { return static_cast<uint32_t>(k >> 32) & 0x3FFFFFFFu; }
inline bool Flag(uint64_t k) { return (k & kFlag) != 0; }
inline bool Other(uint64_t k) { return (k & kOtherAi) != 0; }

// An address into the game as an RVA; 0 when it is not inside it.
inline uint32_t Rva(uintptr_t a, uintptr_t base, uintptr_t size) { return a >= base && a - base < size ? static_cast<uint32_t>(a - base) : 0u; }

constexpr int kSlots = 128;

// The slot a key counts in: its own, else the first free one (claim(i) takes a free slot for the key and says whether it did), else -1.
// read(i) gives a slot's key (0 = free). Linear, from the key's hash; the hook's table is written from several threads, so claim is a CAS.
template <class Read, class Claim>
int SlotOf(uint64_t key, Read read, Claim claim)
{
    if (!key) { return -1; }
    const int start = static_cast<int>((key ^ (key >> 29) ^ (key >> 47)) % kSlots);
    for (int k = 0; k < kSlots; ++k) {
        const int i = (start + k) % kSlots;
        const uint64_t have = read(i);
        if (have == key) { return i; }
        if (!have && claim(i)) { return i; }
        if (read(i) == key) { return i; }   // another thread claimed it for the same key
    }
    return -1;
}

}  // namespace blindprobe
