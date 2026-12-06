// The left Touch menu button's tap / hold machine (vr_menu_button, ovr2xr.cpp dlvr_FilterScePad). Pure - no game memory, no
// clocks: the caller passes the button, the time and (only when asked) the co-op teleport offer. Unit test:
// tests/menutap_logic_test.cpp.
//
// Today's rules (2026-10-03, Jay; D-175 - Virtual Desktop owns a double press and a ~1 s hold of this button):
//   a release before kHoldMs  -> SELECT: TOUCH_PAD for kPulseMs
//   held to kHoldMs           -> START: OPTIONS for as long as the button stays held
// Co-op waiting-place teleport (2026-11-17, Jay: "Yes, build it that way"; INV-745): when the 500 ms hold lands while the game
// OFFERS the teleport (its hold-progress float on the player reads [0, 1]) and no in-game menu is up, the hold LATCHES a held
// TOUCH_PAD instead of START - the game needs >= 1.0 s of held input (more than VD's ~1 s shortcut), so the player lets go and the
// latch holds it. The latch ends on: the offer ending, the progress dropping (the game's own reset when it fires), an in-game menu
// opening, a new press of the button (cancel), or kLatchCapMs. Then nothing is sent until the button is up.
// Challenge prompt (2026-12-05, Jay: "I'd like it to be handled the same way" -> "Yes"; trace 20261205_1542; ENGINE_ARCHITECTURE "THE
// CHALLENGE PROMPTS"): the same latch, KIND Challenge, when the teleport is not on offer and the HUD's "hold to start a challenge"
// prompt (HudChallengeAvailable) is up. Its fill needs 0.3 s of held input, and at 1.0 the game starts the challenge and HOLDS the fill
// at 1.0 (no reset) - so a challenge latch ends on the fill reaching 1.0 (Filled), not on a drop; the drop rule is the teleport's only
// (the challenge fill also drains while airborne, which is not a firing).
#pragma once

namespace dlvr {
namespace menutap {

constexpr unsigned long long kHoldMs     = 500;    // a press held this long is a hold (Jay 2026-10-03: "Make the hold .5 seconds")
constexpr unsigned long long kPulseMs    = 100;    // SELECT's pulse - the length INV-299 measured working
constexpr unsigned long long kLatchCapMs = 3000;   // the fill needs 1.0 s (+ 0 or 0.5 s HoldTime, INV-745); a BLOCKED offer pins 0.0
constexpr float              kDropEnd    = 0.25f;  // a progress fall larger than this between two reads = the game reset it (fired)

constexpr float              kFilled     = 1.0f;   // the challenge fill at which the game starts the challenge (+537B50, held there)

// TeleportLatch is the latch state for BOTH kinds (the name kept from the teleport); Machine::kind says which offer it serves.
enum class State { Idle, Down, SelectPulse, StartHeld, TeleportLatch, WaitRelease };

enum class Kind { Teleport, Challenge };

enum class EndWhy { None, OfferGone, ProgressReset, GameMenu, Cancelled, Cap, Filled };

struct Machine {
    State              st = State::Idle;
    unsigned long long t = 0;          // time the current state was entered
    float              lastProg = -1.0f;
    bool               releasedInLatch = false;
    Kind               kind = Kind::Teleport;   // which offer the latch serves (set when it is taken)
};

struct Out {
    bool   touchpad = false;   // OR TOUCH_PAD 0x100000 into the pad word
    bool   start = false;      // OR OPTIONS 0x8
    bool   needOffer = false;  // the caller must read the offer for the NEXT step (Down past kHoldMs, or the latch)
    EndWhy ended = EndWhy::None;
};

// True when the machine will consult `offer` / `progress` on this step - lets the caller read game memory only then.
inline bool NeedsOffer(const Machine& m, bool down, unsigned long long now)
{
    if (m.st == State::TeleportLatch) { return true; }
    return m.st == State::Down && down && now - m.t >= kHoldMs;
}

// One poll. offer / progress are only read when NeedsOffer() said so (pass false / -1 otherwise). gameMenu = an in-game menu is up.
// kind = which offer `offer` / `progress` describe: in Down it is the kind a latch taken now will serve; during a latch the caller
// must pass the offer of m.kind (the argument is then ignored).
inline Out Step(Machine& m, bool down, unsigned long long now, bool offer, float progress, bool gameMenu, Kind kind = Kind::Teleport)
{
    Out o;
    const unsigned long long age = now - m.t;
    switch (m.st) {
    case State::Idle:
        if (down) { m.st = State::Down; m.t = now; }
        break;
    case State::Down:
        if (!down) {
            m.st = State::SelectPulse; m.t = now;
        } else if (age >= kHoldMs) {
            if (offer && !gameMenu) {
                m.st = State::TeleportLatch; m.t = now; m.lastProg = progress; m.releasedInLatch = false; m.kind = kind;
            } else {
                m.st = State::StartHeld; m.t = now;
            }
        }
        break;
    case State::SelectPulse:
        if (age >= kPulseMs) { m.st = State::Idle; m.t = now; }
        break;
    case State::StartHeld:
        if (!down && age >= kPulseMs) { m.st = State::Idle; m.t = now; }
        break;
    case State::TeleportLatch: {
        if (!down) { m.releasedInLatch = true; }
        EndWhy why = EndWhy::None;
        if (!offer) { why = EndWhy::OfferGone; }
        else if (m.kind == Kind::Teleport && progress < m.lastProg - kDropEnd) { why = EndWhy::ProgressReset; }
        else if (m.kind == Kind::Challenge && progress >= kFilled) { why = EndWhy::Filled; }
        else if (gameMenu) { why = EndWhy::GameMenu; }
        else if (down && m.releasedInLatch) { why = EndWhy::Cancelled; }
        else if (age >= kLatchCapMs) { why = EndWhy::Cap; }
        if (why != EndWhy::None) {
            o.ended = why;
            m.st = State::WaitRelease; m.t = now;
        } else {
            m.lastProg = progress;
        }
        break;
    }
    case State::WaitRelease:
        if (!down) { m.st = State::Idle; m.t = now; }
        break;
    }
    o.touchpad = m.st == State::SelectPulse || m.st == State::TeleportLatch;
    o.start = m.st == State::StartHeld;
    o.needOffer = NeedsOffer(m, down, now);
    return o;
}

inline const char* StateName(State s)
{
    switch (s) {
    case State::Idle: return "idle";
    case State::Down: return "down";
    case State::SelectPulse: return "SELECT pulse";
    case State::StartHeld: return "START held";
    case State::TeleportLatch: return "LATCH (touchpad held)";
    case State::WaitRelease: return "wait for release";
    }
    return "?";
}

inline const char* EndName(EndWhy w)
{
    switch (w) {
    case EndWhy::None: return "-";
    case EndWhy::OfferGone: return "the offer ended (progress -1 / unreadable - fired, or the partner left)";
    case EndWhy::ProgressReset: return "the progress dropped (the game reset it - fired)";
    case EndWhy::GameMenu: return "an in-game menu opened";
    case EndWhy::Cancelled: return "a new press of the menu button (cancel)";
    case EndWhy::Cap: return "the 3 s cap (the offer may be blocked - progress pinned)";
    case EndWhy::Filled: return "the challenge fill reached 1.0 (the game started the challenge)";
    }
    return "?";
}

inline const char* KindName(Kind k)
{
    return k == Kind::Challenge ? "CHALLENGE" : "TELEPORT";
}

// INVENTORY BLOCK (2026-12-05, RUN CHL1 / CHL2 - Jay: "It was the inventory and I closed it" -> "Yes, build the inventory block";
// trace 20261205_1710; replaces the option-1 grace block, D-428): the touchpad also carries the game's inventory action, which opens on
// the RELEASE and which no HUD blocker covers (it is a Module-target action). So when a CHALLENGE latch is TAKEN the caller blocks that
// action itself (before the latch's press reaches the game) and lifts it kGraceMs after the latch ends - 0 ms if the end is an in-game
// menu opening (its own touchpad input must not stay blocked). Never for the teleport (verified as is).
constexpr unsigned long long kGraceMs = 500;

// True on the one poll a CHALLENGE latch is taken.
inline bool InvBlockAtLatchStart(State before, State after, Kind k)
{
    return before != State::TeleportLatch && after == State::TeleportLatch && k == Kind::Challenge;
}

// How long after a latch's end the block is lifted.
inline unsigned long long InvUnblockDelayMs(EndWhy w)
{
    return w == EndWhy::GameMenu ? 0 : kGraceMs;
}

// The offer from the raw float at PlayerDI+10340 (INV-745): -1.0 = none; [0, 1] = on offer; anything else = unreadable -> none.
inline bool OfferFromProgress(float v)
{
    return v == v && v >= 0.0f && v <= 1.0f;
}

}  // namespace menutap
}  // namespace dlvr
