// Portable ownership of one physical grip cycle. No native calls or locomotion state.
#pragma once

#include <cstdint>
#include <limits>

namespace dlvr { namespace climbintent {

constexpr std::uint64_t kAcquireWindowMs = 350;
constexpr std::uint64_t kDescentAcquireWindowMs = 850;

// Single writer (the pad-poll owner); synchronize access outside this class when
// the game thread reads Token/Owned or acknowledges Consume. Keep this instance
// across context changes so issued tokens never repeat.
//
// Observe exactly ONCE per raw input observation, before contextual consumers.
// TryClaim may be called early for known contact and again after contextual
// arbitration in that SAME observation. Pass otherOwned for both established
// owners and pending legacy reservations. Defer is the one exception: a loot
// query may still be deciding whether this press has an owner. While Waiting,
// skip early TryClaim and finalize only AFTER that query. Its explicit no-owner
// result may claim the same press within the original 350ms window. Other
// reservations and established owners permanently refuse it.
//
// A successful claim owns the entire cycle. Contact acquisition is timed from
// the original press. The game can extend it during a confirmed, continuous
// descent that began within the ordinary window. Consume ends it for the cycle.
// Owned includes the real release observation; it clears on the next Observe.
// It must never be used as the flag that freezes movement, turning or jump.
//
// blocked includes disabled mode and menus. Invalid tracking, blocking, context
// changes and backwards time disarm acquisition but retain existing ownership.
// A valid physical open observation is required before another claim. On the
// first observation an already-held grip is never interpreted as a new press.
class Machine {
public:
    void Observe(bool valid, bool down, bool blocked, std::uint64_t nowMs, std::uint64_t context)
    {
        const bool first = !observed_;
        const bool reset = observed_ && (context != context_ || nowMs < observedAt_);
        const bool wasDown = down_;
        releaseOwned_ = false;
        claimable_ = false;
        observed_ = true;
        observedAt_ = nowMs;
        context_ = context;

        if (first || reset || blocked || !valid) { Disarm(); }
        if (deferred_ && !WithinWindow(nowMs)) { Disarm(); }
        if (!valid) { return; }

        down_ = down;
        if (!down) {
            releaseOwned_ = owns_;
            owns_ = false;
            token_ = 0;
            descent_ = false;
            flight_ = false;
            deferred_ = false;
            requireOpen_ = false;
            return;
        }

        if (!first && !reset && !blocked && !requireOpen_ && !wasDown) {
            pressedAt_ = nowMs;
            claimable_ = true;
        }
    }

    bool TryClaim(bool handAvailable, bool otherOwned, std::uint64_t nowMs)
    {
        // Once claimed, this owner wins until the actual release. Callers must
        // mask that cycle from later consumers, rather than proposing it again.
        if (Owned()) { return true; }
        if (!claimable_ && !deferred_) { return false; }
        if (otherOwned) {
            Disarm();
            return false;
        }
        if (!handAvailable) {
            if (deferred_) { Disarm(); }
            return false;
        }
        if (!WithinWindow(nowMs) || nextToken_ == (std::numeric_limits<std::uint64_t>::max)()) {
            Disarm();
            return false;
        }
        token_ = ++nextToken_;
        descent_ = false;
        flight_ = false;
        owns_ = true;
        claimable_ = false;
        deferred_ = false;
        return true;
    }

    // Called only for a still-pending loot query, after excluding every other
    // owner. This preserves intent, not ownership: loot keeps seeing raw grip.
    bool Defer(bool handAvailable, std::uint64_t nowMs)
    {
        if (Owned() || (!claimable_ && !deferred_)) { return false; }
        if (!handAvailable || !WithinWindow(nowMs)) { Disarm(); return false; }
        claimable_ = false;
        deferred_ = true;
        return true;
    }

    bool Waiting() const { return deferred_; }

    // May run between pad observations. Keep a claimed cycle masked, but never
    // let another game callback acquire with its cancelled token.
    void Cancel() { Disarm(); }

    void Consume(std::uint64_t id)
    {
        if (id != 0 && id == token_) { token_ = 0; }
    }

    bool Owned() const { return owns_ || releaseOwned_; }

    // Meaningful while Token(nowMs) is nonzero; clip swept contact to this press.
    std::uint64_t PressedAt() const { return pressedAt_; }

    void UpdateDescent(bool descending, std::uint64_t nowMs)
    {
        descent_ = descending && token_ && (descent_ || WithinWindow(nowMs));
    }

    // trace 20261127_2215 W5: while a climbing LAUNCH flight runs (the caller decides: from the jump until a grab, landing or 2 s), a
    // token that is live keeps living until the grip opens - squeeze early in the flight and the hand latches on contact (RUN CL19: 24
    // of 36 misses ran out the 350 ms window). A token already expired is not revived.
    void UpdateFlight(bool inFlight, std::uint64_t nowMs)
    {
        flight_ = inFlight && token_ && (flight_ || Token(nowMs) != 0);
    }

    std::uint64_t Token(std::uint64_t nowMs) const
    {
        if (flight_) { return owns_ && down_ && !requireOpen_ ? token_ : 0; }
        const auto window = descent_ ? kDescentAcquireWindowMs : kAcquireWindowMs;
        return owns_ && down_ && !requireOpen_ && nowMs >= pressedAt_ &&
            nowMs - pressedAt_ < window ? token_ : 0;
    }

private:
    bool WithinWindow(std::uint64_t nowMs) const
    {
        return nowMs >= pressedAt_ && nowMs - pressedAt_ < kAcquireWindowMs;
    }

    void Disarm()
    {
        token_ = 0;
        claimable_ = false;
        deferred_ = false;
        requireOpen_ = true;
        descent_ = false;
        flight_ = false;
    }

    bool observed_ = false;
    bool down_ = false;
    bool requireOpen_ = true;
    bool claimable_ = false;
    bool deferred_ = false;
    bool owns_ = false;
    bool releaseOwned_ = false;
    bool descent_ = false;
    bool flight_ = false;   // trace 20261127_2215 W5
    std::uint64_t observedAt_ = 0;
    std::uint64_t pressedAt_ = 0;
    std::uint64_t context_ = 0;
    std::uint64_t nextToken_ = 0;
    std::uint64_t token_ = 0;
};

} } // namespace dlvr::climbintent
