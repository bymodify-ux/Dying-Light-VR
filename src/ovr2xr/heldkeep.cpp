// heldkeep.cpp - see heldkeep.h.
#include "heldkeep.h"

#include <windows.h>
#include <cmath>
#include <cstring>

#include "boneblend.h"      // ItemMeshName, HeldItemInventoryItem, BowItemElemWorld, BowItemElemId
#include "camhook.h"
#include "fistswap.h"       // FistSwapSlotItem, HeldItemPut, FistSwapIsWeapon, FistSwapHandEmpty, FistSwapHoldArmed
#include "handcarry.h"
#include "handpass_logic.h" // Ortho, Keep
#include "heldkeep_logic.h"
#include "lidhand.h"        // LidInvList
#include "promptquad.h"     // PromptModel
#include "throwable.h"      // ThrowableBusy
#include "vest.h"           // VestHandBusy, VestLeftThrowActive
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

bool HeldKeepEnable = true;

namespace {

struct Copy {                       // the weapon drawn while its slot is lent to the other hand's item
    PromptModel vis;
    HandCarry   carry;
    char        made[128] = {};     // the mesh the copy was made with
    bool        shown = false, failed = false;
};
struct Look { uintptr_t item = 0, model = 0; char mesh[128] = {}; float rel[12] = {}; bool ok = false, armed = false; };

heldkeep::Keep g_keep;
Copy g_copy[2];
Look g_look[2];
bool g_lent = false;                // the right slot is the LEFT hand's for now
long g_lines = 0;

const char* Name(int h) { return h ? "LEFT" : "RIGHT"; }
bool Say() { return g_lines++ < 300; }

uintptr_t ModelIn(void* vis, int h)
{
    __try { return *reinterpret_cast<const uintptr_t*>(reinterpret_cast<uintptr_t>(vis) + 0x1020 + 8 * static_cast<uintptr_t>(h)); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

bool HolderWorld(uintptr_t body, int h, float O[12], int* elem)
{
    static uintptr_t s_body = 0;
    static int s_id[2] = { -1, -1 };
    if (body != s_body) {
        s_body = body;
        s_id[0] = BowItemElemId(body, "r_handholder");
        s_id[1] = BowItemElemId(body, "l_handholder");
    }
    float H[12];
    *elem = s_id[h];
    return s_id[h] >= 0 && BowItemElemWorld(body, s_id[h], H) && handpass::Ortho(H, O);
}

// How the weapon sits in the hand, read while it does.
void Learn(uintptr_t body, void* vis, int h, uintptr_t item)
{
    Look& l = g_look[h];
    if (l.item != item) { l = Look{}; l.item = item; }
    l.armed = FistSwapHoldArmed(h);
    const uintptr_t m = ModelIn(vis, h);
    float H[12], M[12], MO[12];
    int elem = -1;
    if (!m || !body || HeldItemInventoryItem(m) != item || !HolderWorld(body, h, H, &elem) || !BowItemElemWorld(m, 0, M) || !handpass::Ortho(M, MO)) { return; }
    if (l.model != m && !ItemMeshName(m, l.mesh, sizeof(l.mesh))) { return; }
    l.model = m;
    float rel[12];
    if (handpass::Keep(H, MO, rel) && rel[3] * rel[3] + rel[7] * rel[7] + rel[11] * rel[11] < 2.25f) { std::memcpy(l.rel, rel, sizeof(rel)); l.ok = true; }
}

void Show(uintptr_t player, uintptr_t body, int h, bool on)
{
    Copy& c = g_copy[h];
    const Look& l = g_look[h];
    if (!on) {
        c.failed = false;
        if (c.shown && PromptModelAlive(c.vis)) { PromptModelSetVisible(c.vis, false); }
        c.shown = false;
        return;
    }
    if (c.failed || !l.ok || !body) { return; }
    if (c.vis.object && !PromptModelAlive(c.vis)) { c.vis = {}; HandCarryForget(c.carry, "held weapon copy gone"); c.shown = false; }
    if (c.shown) { return; }
    if (c.vis.object && std::strcmp(c.made, l.mesh) != 0) {   // a live copy does not change its mesh: another one
        if (c.carry.active) { HandCarryReleaseWorld(c.carry, nullptr, "held weapon copy changes item"); }
        c.vis = {};
    }
    float H[12];
    int elem = -1;
    bool ok = HolderWorld(body, h, H, &elem);
    if (ok && !c.vis.object) {
        strncpy_s(c.made, l.mesh, _TRUNCATE);
        ok = PromptModelCreate(reinterpret_cast<void*>(player), l.mesh, c.vis) && PromptModelSetMesh(c.vis, l.mesh);
        if (!ok) { c.vis = {}; }
    }
    if (ok && c.carry.active) { ok = HandCarrySetWorldLocal(c.carry, l.rel); }
    else if (ok) { ok = HandCarryTakeWorld(c.carry, static_cast<char*>(c.vis.object) - 40, reinterpret_cast<void*>(body), elem, l.rel); }
    c.shown = ok && PromptModelSetVisible(c.vis, true);
    c.failed = !c.shown;
    if (Say()) { LOG("[KEEP] %s hand: '%s' %s while the other hand uses the game's slot", Name(h), l.mesh, c.shown ? "stays drawn" : "*** could not be drawn ***"); }
}

bool Owned(uintptr_t item)
{
    static uintptr_t e[512];
    static int id[512], n[512];
    const int c = LidInvList(e, id, n, 512);
    for (int k = 0; k < c; ++k) { if (e[k] == item) { return true; } }
    return false;
}

}  // namespace

void HeldKeepOwn(int hand, uintptr_t item) { if (hand == 0 || hand == 1) { g_keep.Own(hand, FistSwapIsWeapon(item) ? item : 0); } }
uintptr_t HeldKeepExpect(int hand) { return HeldKeepEnable && (hand == 0 || hand == 1) ? g_keep.Expect(hand) : 0; }
bool HeldKeepWaits(int hand, uintptr_t item) { return HeldKeepEnable && (hand == 0 || hand == 1) && g_keep.Waits(hand, item); }

bool HeldKeepHides(int hand, uintptr_t model)
{
    const uintptr_t want = hand == 0 && g_lent ? HeldKeepExpect(0) : 0;
    return want && model && HeldItemInventoryItem(model) != want;
}

bool HeldKeepShows(int hand, uintptr_t model)
{
    const uintptr_t want = g_keep.Open() ? HeldKeepExpect(hand) : 0;
    return want && model && HeldItemInventoryItem(model) == want;
}

void HeldKeepTick(uintptr_t player, void* vis, bool usable, unsigned long long userMs, bool stayEmpty)
{
    static uintptr_t s_player = 0;
    if (player != s_player) { s_player = player; g_keep = heldkeep::Keep{}; g_lent = false; for (Look& l : g_look) { l = Look{}; } }
    const uintptr_t body = reinterpret_cast<uintptr_t>(BoneProbeCapturedModel());
    if (!HeldKeepEnable) { for (int h = 0; h < 2; ++h) { Show(player, body, h, false); } return; }
    heldkeep::In in;
    in.ms = static_cast<double>(GetTickCount64());
    for (int h = 0; h < 2; ++h) {
        in.sel[h] = FistSwapSlotItem(player, h);
        in.empty[h] = FistSwapHandEmpty(player, h);
        in.weapon[h] = !in.empty[h] && FistSwapIsWeapon(in.sel[h]);
    }
    in.busy = ThrowableBusy() || VestHandBusy(0) || VestHandBusy(1);
    static ULONGLONG s_throwMs = 0;     // a press during a throw arms the charge (D-pad left, left hand) or calls the throw off: no choice of a weapon
    if (ThrowableBusy()) { s_throwMs = GetTickCount64(); }
    in.user = userMs > s_throwMs && GetTickCount64() - userMs < 300;
    in.usable = usable;
    in.stayEmpty = stayEmpty;
    const bool was = g_keep.Open();
    const heldkeep::Out o = g_keep.Step(in);
    if (!was && g_keep.Open() && (g_keep.Expect(0) || g_keep.Expect(1)) && Say()) {
        LOG("[KEEP] the game's hand slot is in use: right keeps %p, left keeps %p", reinterpret_cast<void*>(g_keep.Expect(0)), reinterpret_cast<void*>(g_keep.Expect(1)));
    }
    if (o.hand >= 0) {
        if (o.item && !Owned(o.item)) {
            g_keep.Gone(o.hand);
            if (Say()) { LOG("[KEEP] %s hand: item %p is no longer in the inventory - not put back", Name(o.hand), reinterpret_cast<void*>(o.item)); }
        } else {
            const uintptr_t right = g_keep.Expect(0);
            const bool ok = HeldItemPut(player, o.hand, o.item, g_look[o.hand].item == o.item && g_look[o.hand].armed);
            if (o.hand == 1 && right != o.item) { g_keep.Own(0, right); }   // emptying the right for it is not a let-go
            if (Say()) { LOG("[KEEP] %s hand: %s -> %s%s", Name(o.hand), o.why, o.item ? "its weapon is back in it" : "the hand is empty again", ok ? "" : " *** REFUSED by the game ***"); }
        }
    }
    const bool leftUses = VestLeftThrowActive() || VestHandBusy(1);
    g_lent = g_keep.Open() && g_keep.Expect(0) && (g_lent || leftUses);
    for (int h = 0; h < 2; ++h) {
        const uintptr_t want = g_keep.Expect(h), m = want ? ModelIn(vis, h) : 0;
        const bool there = m && HeldItemInventoryItem(m) == want;
        if (want && there && !g_keep.Open()) { Learn(body, vis, h, want); }
        // the right hand's only while the LEFT hand has the slot: a throwable of its own takes the weapon's place in it, as in the game
        Show(player, body, h, usable && g_keep.Open() && want && !there && g_look[h].item == want && (h == 1 || g_lent));
    }
}

}  // namespace dlvr
