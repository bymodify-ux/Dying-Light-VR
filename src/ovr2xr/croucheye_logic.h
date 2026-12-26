// croucheye_logic.h - pure: how far the view is lifted back to the real head while the game is crouched ([CROUCHPOSE], the backstop).
// Test 16: 139 game crouches in 35 minutes, 11 of them the player's. The game crouches by itself in landings, climbs and vaults; there its
// animation moves the eye, and the backstop answered with lifts of 0.1 to 1.0 m that came and went in one update: the view jumped.
//  - Only the player's own crouch is lifted (the one the head sends).
//  - With the game's crouch pose skipped, a drop over kPoseOffMostM is an animation (a climb out of a crouch), not the crouch: no lift.
//  - The lift moves at kRateMps, so nothing comes or goes in one update. Without the skip (another build) the pose's whole drop is given
//    back at once, as before. Tested in tests/croucheye_logic_test.cpp.
#pragma once

namespace dlvr {
namespace croucheye {

constexpr float kPoseOffMostM = 0.25f;
constexpr float kMostM = 1.0f;
constexpr float kRateMps = 0.5f;

struct Lift {
    bool own = false;    // this crouch has been the player's
    float nowM = 0.0f;
    void Stand() { own = false; }
    // drop = how far the eye sits below where the real head puts it (> 0: too low); measured = it could be read this update
    float Step(bool crouched, bool playerHolds, bool poseSkipped, bool measured, float drop, float dt)
    {
        if (!crouched) { own = false; }
        else if (playerHolds) { own = true; }
        float want = 0.0f;
        if (crouched && own && measured && drop > 0.0f && !(poseSkipped && drop > kPoseOffMostM)) { want = drop > kMostM ? kMostM : drop; }
        if (!poseSkipped) { nowM = want; return nowM; }
        const float step = kRateMps * (dt > 0.0f ? (dt > 0.1f ? 0.1f : dt) : 0.0f);
        nowM = want > nowM + step ? nowM + step : (want < nowM - step ? nowM - step : want);
        return nowM;
    }
};

}  // namespace croucheye
}  // namespace dlvr
