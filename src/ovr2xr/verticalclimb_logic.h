#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace dlvr::verticalclimb {

struct Hand {
    bool tracked = false;
    bool down = false;
    bool nearPipe = false;
    bool empty = false;
    float height = 0;
};

struct Input {
    bool enabled = false;
    std::uintptr_t pipe = 0;
    std::uint64_t epoch = 0;
    std::uint64_t sequence = 0;
    std::int64_t timeNs = 0;
    Hand hand[2]{};
};

struct Output {
    unsigned held = 0;
    unsigned consumed = 0;
    unsigned acquired = 0;
    float up = 0;
};

// Grip ownership and displacement are independent. A new hand always starts
// at zero movement and releasing one hand leaves the other hand's anchor live.
class Machine {
public:
    Output Step(const Input& in)
    {
        if (!in.enabled || !in.pipe || !in.epoch || !in.sequence || in.timeNs <= 0) {
            *this = {};
            return {};
        }
        if (in.pipe != pipe_ || in.epoch != epoch_ || in.sequence < lastSequence_ || in.timeNs < lastTimeNs_) {
            *this = {};
            pipe_ = in.pipe;
            epoch_ = in.epoch;
        }
        const bool newPose = in.sequence != lastSequence_;
        const float dt = lastTimeNs_ ? static_cast<float>(in.timeNs - lastTimeNs_) * 1.0e-9f : 0;
        const bool continuous = newPose && dt > 0.0f && dt <= 0.10f;
        Output out{};
        for (int i = 0; i < 2; ++i) {
            auto& grip = grip_[i];
            const auto& hand = in.hand[i];
            const unsigned bit = 1u << i;
            if (!hand.tracked || !hand.empty || !std::isfinite(hand.height)) {
                grip = {};
                continue;
            }
            if (!hand.down) {
                if (grip.held) { out.consumed |= bit; }
                grip = {};
                grip.armed = true;
                continue;
            }
            if (grip.armed) {
                grip.armed = false;
                grip.held = hand.nearPipe;
                if (grip.held) { out.acquired |= bit; }
                grip.previous = grip.high = hand.height;
                grip.up = 0;
            } else if (grip.held && newPose) {
                const float down = grip.previous - hand.height;
                grip.high = (std::max)(grip.high, hand.height);
                // A rising hand never sends a downward command. Leave room for a
                // normal quick pull, and ignore tracking jumps over 5 m/s.
                const float speed = continuous ? down / dt : 0;
                if (speed > 5.0f || !continuous) { grip.high = hand.height; }
                grip.up = speed > 0.08f && speed <= 5.0f && grip.high - hand.height >= 0.018f
                    ? std::clamp(0.55f + (speed - 0.08f) * 0.65f, 0.55f, 1.0f) : 0;
                grip.previous = hand.height;
            }
            if (grip.held) {
                out.held |= bit;
                out.consumed |= bit;
                out.up = (std::max)(out.up, grip.up);
            }
        }
        if (newPose) {
            lastSequence_ = in.sequence;
            lastTimeNs_ = in.timeNs;
        }
        return out;
    }

private:
    struct Grip {
        bool armed = false;
        bool held = false;
        float previous = 0;
        float high = 0;
        float up = 0;
    } grip_[2];
    std::uintptr_t pipe_ = 0;
    std::uint64_t epoch_ = 0;
    std::uint64_t lastSequence_ = 0;
    std::int64_t lastTimeNs_ = 0;
};

} // namespace dlvr::verticalclimb
