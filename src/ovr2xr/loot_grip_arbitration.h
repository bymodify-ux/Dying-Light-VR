// Read-only observation of loot's asynchronous press decision for climbing.
#pragma once
#include "looting_logic.h"

namespace dlvr { namespace climbintent {

class LootQueryReservation {
public:
    void Observe(const looting::Input& in, const looting::Params& params,
                 const looting::Output& out, bool handMapped)
    {
        if (!in.gripDown) { pending_ = false; return; }
        if (out.state == looting::State::Waiting) { pending_ = true; return; }
        // A real owner is returned through the existing loot suppression mask.
        if (out.withholdGrip) { pending_ = false; return; }
        // Waiting may end simply because loot's timeout elapsed while the limb
        // query is still pending. Idle/Spent or a missing output is not proof
        // that the query declined this press. Only its fresh, mapped result is.
        if (out.noArm && out.state == looting::State::Idle && handMapped &&
            !in.limbPending && !in.blocked && !in.gripOwnedElsewhere &&
            (in.bodyDist < 0.0f || in.bodyDist > params.reachM)) {
            pending_ = false;
        }
    }

    bool Pending() const { return pending_; }

private:
    bool pending_ = false;
};

} } // namespace dlvr::climbintent
