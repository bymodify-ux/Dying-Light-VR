// ctlobj_logic_test.cpp - which entries of the level query are objects with their control object at +24.
#include <cstdio>
#include <cstring>

#include "../ovr2xr/ctlobj_logic.h"

static int g_bad = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_bad; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

// an object in memory as the game lays it out: [heap header 8][object: `at` bytes, then the control object's vtable pointer]
static uintptr_t ReadAt(const unsigned char* p) { uintptr_t v; std::memcpy(&v, p, 8); return v; }

int main()
{
    using namespace ctlobj;
    const Locator model = { 1, 24, 0, 0x100, 0x200, 0x300 }, light = { 1, 16, 0, 0x100, 0x200, 0x300 }, area = { 1, 0, 0, 0x100, 0x200, 0x300 };
    CHECK(Judge(true, true, model, 0x300) == Is::Object);
    CHECK(Judge(true, true, light, 0x300) == Is::OtherLayout);
    CHECK(Judge(true, true, area, 0x300) == Is::OtherLayout);
    CHECK(Judge(true, true, Locator{ 1, 32, 0, 0, 0, 0x300 }, 0x300) == Is::OtherLayout);
    CHECK(Judge(true, true, Locator{ 1, 80, 0, 0, 0, 0x300 }, 0x300) == Is::OtherLayout);
    CHECK(Judge(false, true, model, 0x300) == Is::NoObject);          // 0x13F / 0x140 of test 7, freed memory: the first word is no vtable
    CHECK(Judge(true, false, model, 0x300) == Is::Unknown);
    CHECK(Judge(true, true, Locator{ 0, 16, 0, 0, 0, 0x300 }, 0x300) == Is::Unknown);   // no x64 locator: it proves nothing
    CHECK(Judge(true, true, light, 0x304) == Is::Unknown);            // its own address does not agree
    CHECK(Keep(Is::Object) && Keep(Is::Unknown) && !Keep(Is::OtherLayout) && !Keep(Is::NoObject));

    // the session's fault, rebuilt: the heap's header before a light is what "entry - 24" read as a vtable
    unsigned char block[64] = {};
    const uintptr_t header = 0x90009000F67FC025ull;
    std::memcpy(block, &header, 8);
    const unsigned char* lightObj = block + 8;          // the heap gives the block after its header
    const unsigned char* entry = lightObj + 16;         // LightObject's control object
    CHECK(ReadAt(entry - 24) == header);
    CHECK(header + 0x128 == 0x90009000F67FC14Dull);     // rcx of the first caught fault (IsDead's slot, 37)
    CHECK(((header & ~0xFFull) | 1) == 0x90009000F67FC001ull);   // and its rax

    Memo m;
    Is is = Is::Unknown;
    CHECK(!m.Find(0x7FFF00001000ull, &is));
    m.Put(0x7FFF00001000ull, Is::OtherLayout);
    CHECK(m.Find(0x7FFF00001000ull, &is) && is == Is::OtherLayout);
    m.Put(0x7FFF00001000ull, Is::OtherLayout);
    CHECK(m.n == 1);
    for (uintptr_t v = 0; v < 560; ++v) { m.Put(0x7FFF10000000ull + v * 0x98, v % 2 ? Is::Object : Is::OtherLayout); }   // all the game's classes
    {   // O1: the kind is remembered with the verdict, and counted
        Memo o;
        Drops d;
        const uint32_t at[7] = { 24, 0, 16, 32, 80, 120, 16 };
        for (uintptr_t v = 0; v < 7; ++v) { o.Put(0x7FFF20000000ull + v * 8, Judge(true, true, Locator{ 1, at[v], 0, 0, 0, 0x300 }, 0x300), at[v]); }
        for (int twice = 0; twice < 2; ++twice) {
            for (uintptr_t v = 0; v < 7; ++v) {
                uint32_t off = 999;
                CHECK(o.Find(0x7FFF20000000ull + v * 8, &is, &off) && off == at[v] && Keep(is) == (v == 0));
                if (!Keep(is)) { d.Note(is, off); }
            }
        }
        d.Note(Is::NoObject, 0);
        CHECK(d.at0 == 2 && d.at16 == 4 && d.at32 == 2 && d.far_ == 4 && d.none == 1 && d.Sum() == 13);
        d.Note(Is::Unknown, 16); d.Note(Is::Object, 24);   // those stay in the list
        CHECK(d.Sum() == 13);
    }
    int right = 0;
    for (uintptr_t v = 0; v < 560; ++v) { right += m.Find(0x7FFF10000000ull + v * 0x98, &is) && is == (v % 2 ? Is::Object : Is::OtherLayout); }
    CHECK(right >= 550);   // a full chain only means it is judged again

    std::printf("ctlobj_logic_test: %d checks, %d failed\n", g_n, g_bad);
    return g_bad ? 1 : 0;
}
