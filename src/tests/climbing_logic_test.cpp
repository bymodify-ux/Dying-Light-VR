// Portable tests for ledge acquisition and incremental climbing requests. No native motor is exercised.
#include "climbing_logic.h"

#include <cstdio>
#include <limits>

using namespace dlvr::climbing;
static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#x); } } while (0)
static bool Near(float a,float b,float e=0.00001f) { return std::fabs(a-b)<=e; }
static bool Zero(Vec3 v) { return Near(Length(v),0); }

struct Fixture {
    State state{};
    Frame frame{};
    Config cfg{};
    Fixture() {
        cfg.launchAimLook=false;   // the earlier launch rules (test vest-25's look aim has its own test)
        frame.enabled=frame.allowed=true;
        frame.playerGeneration=frame.spaceEpoch=1;
        frame.nowS=1; frame.dtS=0.01f;
        for (int i=0;i<2;++i) {
            auto& h=frame.hand[i];
            h.tracked=h.canAcquire=h.anchorValid=true;
            h.poseSequence=1; h.poseTimeNs=1000000000; h.sampledAtS=frame.nowS;
            h.trackingPos={i ? 0.1f : -0.1f,1.5f,-0.3f};
            h.worldPos={i ? 0.1f : -0.1f,2.0f,0.05f};
            h.ledge.front={true,true,42,{h.worldPos.x,1.94f,0},{0,0,1}};
            h.ledge.top={true,true,42,{h.worldPos.x,2,-0.08f},{0,1,0}};
            h.ledge.poseSequence=h.poseSequence;
        }
        Step(state,frame,cfg); // Both grips observed open.
    }
    void Advance() {
        frame.nowS+=frame.dtS;
        for (auto& h:frame.hand) {
            ++h.poseSequence;
            h.poseTimeNs+=10000000;
            h.sampledAtS=frame.nowS;
            h.ledge.poseSequence=h.poseSequence;
        }
    }
    Out Tick() { Advance(); return Step(state,frame,cfg); }
    Out Grab(int hand=0) { frame.hand[hand].squeeze=1; return Tick(); }
};

static void ledge_evidence()
{
    Fixture f;
    Vec3 a{};
    const HandInput good=f.frame.hand[0];
    auto valid=[&](HandInput h){ return ValidateLedge(h.ledge,h,f.cfg,a); };
    CHECK(valid(good)); CHECK(Near(a.y,2) && Near(a.z,0) && Near(a.x,good.worldPos.x));
    HandInput h=good; h.ledge.front.hit=false; CHECK(!valid(h));
    h=good; h.ledge.top.hit=false; CHECK(!valid(h));
    h=good; h.ledge.front.staticSurface=false; CHECK(!valid(h));
    h=good; h.ledge.top.staticSurface=false; CHECK(!valid(h));
    h=good; h.ledge.front.objectId=0; CHECK(!valid(h));
    h=good; h.ledge.top.objectId=43; CHECK(valid(h)); // Adjacent facade/coping meshes may form one ledge.
    h=good; h.ledge.top.objectId=0; CHECK(!valid(h));
    h=good; h.ledge.top.normal={0,-1,0}; CHECK(!valid(h)); // Ceiling.
    h=good; h.ledge.front.normal={0,1,0}; CHECK(!valid(h)); // Floor only / parallel planes.
    h=good; h.ledge.top.normal={0,0,1}; CHECK(!valid(h));
    h=good; h.ledge.front.normal={0,0,0}; CHECK(!valid(h));
    h=good; h.ledge.top.normal={0,10,0}; CHECK(!valid(h));
    h=good; h.worldPos.z=0.3f; CHECK(valid(h));   // trace 20261127_2215: inside handReachM 0.45
    h=good; h.worldPos.z=0.5f; CHECK(!valid(h));
    h=good; h.worldPos.z=-0.04f; CHECK(!valid(h)); // Behind front plane.
    h=good; h.ledge.top.point.x+=0.3f; CHECK(!valid(h)); // Distant infinite-plane intersection is insufficient.
    h=good; h.ledge.front.point.y-=0.4f; CHECK(!valid(h));
    h=good; --h.ledge.poseSequence; CHECK(!valid(h));
    h=good; h.ledge.top.normal.y=std::numeric_limits<float>::quiet_NaN(); CHECK(!valid(h));
    h=good; h.worldPos.x=std::numeric_limits<float>::infinity(); CHECK(!valid(h));

    const RayHit front=good.ledge.front;
    RayHit observed=front; CHECK(SameContact(front,observed));
    observed.objectId=43; CHECK(!SameContact(front,observed)); // Each face retains its OWN identity.
    observed=front; observed.point.y+=0.04f; CHECK(!SameContact(front,observed));
    observed=front; observed.normal={1,0,0}; CHECK(!SameContact(front,observed));
    observed=front; observed.staticSurface=false; CHECK(!SameContact(front,observed));
    observed=front; observed.hit=false; CHECK(!SameContact(front,observed));
}

static void unclaimed_press_cannot_acquire_later()
{
    Fixture f;
    f.frame.hand[0].ledge.front.hit=false;
    CHECK(!f.Grab().active);
    f.frame.hand[0].ledge.front.hit=true;
    CHECK(!f.Tick().active); // Moving a held grip onto geometry does not silently acquire.
    f.frame.hand[0].squeeze=0; f.Tick();
    CHECK(f.Grab().entered);
    f.frame.hand[1].ledge.top.hit=false;
    const Out noAir=f.Grab(1);
    CHECK(noAir.heldMask==1 && noAir.acquiredMask==0 && noAir.activeHand==0);

    Fixture weapon;
    weapon.frame.hand[0].canAcquire=false;
    CHECK(!weapon.Grab().active);
    weapon.frame.hand[0].canAcquire=true;
    CHECK(!weapon.Tick().active); // A weapon-owned squeeze cannot become a climb without opening.
    weapon.frame.hand[0].squeeze=0; weapon.Tick();
    CHECK(weapon.Grab().entered);

    Fixture initiallyHeld;
    initiallyHeld.state=State{};
    CHECK(!initiallyHeld.Grab().active);
    initiallyHeld.frame.hand[0].squeeze=0; initiallyHeld.Tick();
    CHECK(initiallyHeld.Grab().active);
}

static HandInput NativeSegmentHand()
{
    Fixture f;
    HandInput h=f.frame.hand[0];
    h.ledge.nativeEdge=true;
    h.ledge.edgeFirst={-1,2,0}; h.ledge.edgeSecond={1,2,0};
    h.ledge.front.point={h.worldPos.x,2,0};
    h.ledge.top={}; // Native eligibility supplies the segment; a fresh static contact is still mandatory.
    return h;
}

static void native_segment_needs_nearby_static_contact()
{
    Vec3 anchor{};
    const Config cfg{};
    const HandInput good=NativeSegmentHand();
    auto valid=[&](const HandInput& h) { return ValidateLedge(h.ledge,h,cfg,anchor); };
    CHECK(valid(good));
    CHECK(Near(anchor.x,good.worldPos.x) && Near(anchor.y,2) && Near(anchor.z,0));
    HandInput h=good; h.ledge.front.hit=false; CHECK(!valid(h));
    h=good; h.ledge.front.staticSurface=false; CHECK(!valid(h));
    h=good; h.ledge.front.objectId=0; CHECK(!valid(h));
    h=good; h.ledge.front.point.x+=0.061f; CHECK(!valid(h));
    h=good; h.worldPos.z=0.449f; CHECK(valid(h));  // handReachM 0.45 (trace 20261127_2215; was 0.25, trace 20261127_1500)
    h=good; h.worldPos.z=0.451f; CHECK(!valid(h));
    h=good; h.ledge.edgeSecond=h.ledge.edgeFirst; CHECK(!valid(h));
    h=good; h.ledge.edgeSecond=Add(h.ledge.edgeFirst,{0.009f,0,0}); CHECK(!valid(h));
    h=good; h.ledge.edgeFirst={-26,2,0}; h.ledge.edgeSecond={26,2,0}; CHECK(!valid(h));
    h=good; h.ledge.edgeFirst.x=std::numeric_limits<float>::quiet_NaN(); CHECK(!valid(h));
    h=good; h.ledge.edgeSecond.z=std::numeric_limits<float>::infinity(); CHECK(!valid(h));
    h=good; --h.ledge.poseSequence; CHECK(!valid(h));
    h=good; h.worldPos={1.06f,2,0.05f}; h.ledge.front.point={1,2,0};
    CHECK(valid(h)); CHECK(Near(anchor.x,1)); // Finite segment endpoint, never the infinite line.
    h.worldPos.x=1.5f; CHECK(!valid(h)); // 0.503 m from the endpoint, past handReachM 0.45
}

// trace 20261127_2130 W1 / W2: a native candidate's own wallOut becomes the hold's; without one, an up normal leaves it unknown;
// a two-ray candidate keeps its front normal.
static void native_wall_out_reaches_the_hold()
{
    Fixture f;
    f.frame.hand[0]=NativeSegmentHand();
    f.frame.hand[0].ledge.front.normal={0,1,0}; // the native support ray's normal (~up)
    f.frame.hand[0].ledge.wallOut={0,0,1};
    CHECK(f.Grab().entered);
    CHECK(Near(f.state.hold[0].wallOut.x,0) && Near(f.state.hold[0].wallOut.z,1));

    Fixture g;
    g.frame.hand[0]=NativeSegmentHand();
    g.frame.hand[0].ledge.front.normal={0,1,0};
    CHECK(g.Grab().entered);
    CHECK(Zero(g.state.hold[0].wallOut));

    Fixture t;
    CHECK(t.Grab().entered);
    CHECK(Near(t.state.hold[0].wallOut.z,1) && Near(t.state.hold[0].wallOut.x,0));
}

static void swept_contact_metadata_is_bounded()
{
    Fixture f;
    f.cfg.handReachM=0.25f; // trace 20261127_2215: the sweep's own bounds, tested at the old reach (0.30 m down is out of 0.25, not of 0.45)
    Vec3 anchor{};
    for (int native=0;native<2;++native) {
        HandInput good=native?NativeSegmentHand():f.frame.hand[0];
        good.poseSequence=10; good.ledge.poseSequence=10;
        good.ledge.swept=true; good.ledge.sweepFromSequence=9;
        good.ledge.queryHand=good.worldPos;
        good.ledge.queryAtS=good.sampledAtS-0.01;
        good.worldPos.y-=0.30f; // A falling body crossed contact; the current endpoint is out of reach.
        auto valid=[&](const HandInput& h) { return ValidateLedge(h.ledge,h,f.cfg,anchor); };
        CHECK(valid(good)); CHECK(Near(anchor.y,2));
        HandInput h=good; h.ledge.swept=false; CHECK(!valid(h));
        h=good; h.ledge.sweepFromSequence=0; CHECK(!valid(h));
        h=good; h.ledge.sweepFromSequence=h.poseSequence; CHECK(!valid(h));
        h=good; h.ledge.sweepFromSequence=h.poseSequence+1; CHECK(!valid(h));
        h=good; --h.ledge.poseSequence; CHECK(!valid(h));
        h=good; h.ledge.queryAtS=h.sampledAtS+0.001; CHECK(!valid(h));
        h=good; h.ledge.queryAtS=h.sampledAtS-0.051; CHECK(!valid(h));
        h=good; h.ledge.queryAtS=h.sampledAtS-0.049; CHECK(valid(h));
        h=good; h.ledge.queryAtS=std::numeric_limits<double>::quiet_NaN(); CHECK(!valid(h));
        h=good; h.ledge.queryHand.x=std::numeric_limits<float>::infinity(); CHECK(!valid(h));
        h=good; h.worldPos.y=good.ledge.queryHand.y-0.351f; CHECK(!valid(h));
        h=good; h.sampledAtS=std::numeric_limits<double>::quiet_NaN(); CHECK(!valid(h));
        h=good; h.worldPos.x=std::numeric_limits<float>::quiet_NaN(); CHECK(!valid(h));
    }
}

static void buffered_intent_acquires_later_without_a_snap()
{
    Fixture f;
    auto& h=f.frame.hand[0];
    h.acquirePress=7; h.squeeze=1; h.ledge.front.hit=false;
    CHECK(!f.Tick().active && f.state.consumedAcquire[0]==0);
    for (int i=0;i<5;++i) {
        h.trackingPos.y-=0.04f;
        CHECK(!f.Tick().active && f.state.consumedAcquire[0]==0);
    }
    h.ledge.front.hit=true;
    const Out acquired=f.Tick();
    CHECK(acquired.entered && acquired.acquiredMask==1 && Zero(acquired.desiredVelocity));
    CHECK(f.state.consumedAcquire[0]==7);
    CHECK(Zero(f.Tick().desiredVelocity));
    h.trackingPos.y-=0.01f;
    CHECK(f.Tick().desiredVelocity.y>0); // Only movement AFTER acquisition contributes.
    h.anchorValid=false;
    CHECK(f.Tick().releaseReason[0]==ReleaseReason::AnchorLost);
    h.anchorValid=true;
    CHECK(!f.Tick().active); // The consumed token cannot regrab while still held.
    h.squeeze=0; h.acquirePress=0;
    CHECK(!f.Tick().active);
    h.squeeze=1; h.acquirePress=8; h.trackingPos.x+=0.2f;
    const Out regrab=f.Tick();
    CHECK(regrab.entered && regrab.acquiredMask==1 && Zero(regrab.desiredVelocity));
    CHECK(f.state.consumedAcquire[0]==8);

    Fixture delayedReservation;
    auto& delayed=delayedReservation.frame.hand[0];
    delayed.squeeze=1; delayed.canAcquire=false;
    CHECK(!delayedReservation.Tick().active); // Game saw the raw edge before the pad owner finalized it.
    delayed.canAcquire=true; delayed.acquirePress=11;
    CHECK(delayedReservation.Tick().entered);
    CHECK(delayedReservation.state.consumedAcquire[0]==11);

    Fixture occupied;
    auto& denied=occupied.frame.hand[0];
    denied.squeeze=1; denied.acquirePress=12; denied.handAvailable=false;
    CHECK(!occupied.Tick().active && occupied.state.consumedAcquire[0]==0);
    denied.handAvailable=true; denied.acquirePress=0; denied.canAcquire=false;
    CHECK(!occupied.Tick().active); // Adapter cancellation cannot become an unowned held-grip grab.
}

static void physical_pull_and_world_anchor()
{
    Fixture f;
    f.cfg.gapClosePullM=0; // The pure pull mapping; the grab-gap closing is gap_closes_during_pull_only.
    Out o=f.Grab();
    CHECK(o.entered && o.heldMask==1 && o.acquiredMask==1 && Zero(o.desiredVelocity));
    const Vec3 anchor=o.anchor[0];
    f.frame.hand[0].trackingPos.y-=0.02f;
    o=f.Tick();
    CHECK(o.desiredVelocity.y>0 && Near(o.desiredVelocity.x,0) && Near(o.desiredVelocity.z,0));
    CHECK(Zero(Sub(o.anchor[0],anchor)));
    CHECK(!o.entered && !o.exited);
    // Native body/camera translation alone changes world hand position, not the tracking-space pull.
    f.frame.hand[0].worldPos.x+=0.1f;
    o=f.Tick();
    CHECK(o.active && Zero(o.desiredVelocity) && Zero(Sub(o.anchor[0],anchor)));
    // The yaw map matches HandWorld: x' = x cos + z sin; z' = -x sin + z cos.
    f.frame.trackingToWorldYaw=1.57079632679f;
    f.frame.hand[0].trackingPos.x+=0.02f;
    o=f.Tick();
    CHECK(o.desiredVelocity.z>0 && std::fabs(o.desiredVelocity.x)<0.00001f);
    CHECK(Zero(Sub(o.anchor[0],anchor)));
}

// trace 20261127_1500: the fixture grabs with the controller 0.05 m in front of the anchor (world z 0.05 vs 0).
static void gap_closes_during_pull_only()
{
    Fixture f;
    Out o=f.Grab();
    CHECK(o.entered && Zero(o.desiredVelocity));
    CHECK(Near(f.state.hold[0].gapStartM,0.05f,0.0001f) && Near(f.state.hold[0].gapClosedM,0));
    o=f.Tick();
    CHECK(o.active && Zero(o.desiredVelocity)); // Hanging still never moves the body to close the gap.
    f.frame.hand[0].trackingPos.y-=0.02f;
    o=f.Tick();
    CHECK(o.desiredVelocity.y>0 && o.desiredVelocity.z<0 && Near(o.desiredVelocity.x,0)); // Toward the anchor, during the pull.
    CHECK(Near(f.state.hold[0].gapClosedM,0.01f,0.0001f)); // 0.05 * 0.02 / 0.10
    // The body has closed the gap (the measured controller is on the anchor): a further pull is a pure pull again.
    f.frame.hand[0].worldPos.z=0;
    f.frame.hand[0].trackingPos.y-=0.02f;
    o=f.Tick();
    CHECK(o.desiredVelocity.y>0 && Near(o.desiredVelocity.z,0) && Near(o.desiredVelocity.x,0));

    // A blocked body (the measured gap never shrinks) spends at most the grab gap in total.
    Fixture blocked;
    blocked.Grab();
    for (int i=0;i<20;++i) {
        blocked.frame.hand[0].trackingPos.y-=0.02f;
        o=blocked.Tick();
        CHECK(o.active && blocked.state.hold[0].gapClosedM<=0.05f+0.0001f);
    }
    CHECK(Near(blocked.state.hold[0].gapClosedM,0.05f,0.0001f));
    blocked.frame.hand[0].trackingPos.y-=0.02f;
    o=blocked.Tick();
    CHECK(o.desiredVelocity.y>0 && Near(o.desiredVelocity.z,0)); // Budget spent: no more extra.

    // An anchor BELOW the controller never turns a sideways pull into a descent.
    Fixture high;
    high.frame.hand[0].worldPos.y=2.2f; // anchor (x, 2, 0): 0.206 m away, inside handReachM 0.25
    o=high.Grab();
    CHECK(o.entered && high.state.hold[0].gapStartM>0.2f);
    high.frame.hand[0].trackingPos.z+=0.02f;
    o=high.Tick();
    CHECK(o.active && o.desiredVelocity.y>=-0.00001f);

    // trace 20261127_2215 W2: a FAR grab (0.40 m) closes over max(0.10, 0.40) of pull - 0.02 of pull closes 0.02, not 0.08.
    Fixture farGap; farGap.frame.hand[0].worldPos.z=0.40f;
    farGap.Grab();
    CHECK(Near(farGap.state.hold[0].gapStartM,0.40f,0.001f));
    farGap.frame.hand[0].trackingPos.y-=0.02f;
    farGap.Tick();
    CHECK(Near(farGap.state.hold[0].gapClosedM,0.02f,0.0005f));

    // gapClosePullM 0 disables the closing.
    Fixture off;
    off.cfg.gapClosePullM=0;
    off.Grab();
    off.frame.hand[0].trackingPos.y-=0.02f;
    o=off.Tick();
    CHECK(o.desiredVelocity.y>0 && Near(o.desiredVelocity.z,0) && Near(off.state.hold[0].gapClosedM,0));
    Config bad{}; bad.gapClosePullM=-1; CHECK(!ValidConfig(bad));
    bad.gapClosePullM=std::numeric_limits<float>::quiet_NaN(); CHECK(!ValidConfig(bad));
}

// trace 20261127_1545: the held edge's horizontal direction travels with the hold.
static void edge_direction_travels_with_the_hold()
{
    Fixture f; // two-ray ledge: front normal (0,0,1), top normal (0,1,0) -> the edge runs along x
    Out o=f.Grab();
    CHECK(o.entered && Near(std::fabs(o.edgeDir[0].x),1) && Near(o.edgeDir[0].y,0) && Near(o.edgeDir[0].z,0));
    CHECK(Zero(o.edgeDir[1])); // the other hand holds nothing
    o=f.Tick();
    CHECK(o.active && Near(std::fabs(o.edgeDir[0].x),1));
    Fixture n;
    n.frame.hand[0]=NativeSegmentHand();
    n.frame.hand[0].ledge.edgeFirst={0,2,-1}; n.frame.hand[0].ledge.edgeSecond={0.2f,2.5f,1}; // sloped native segment
    n.frame.hand[0].worldPos={0.1f,2.2f,0.05f}; n.frame.hand[0].ledge.front.point={0.1f,2.25f,0};
    LedgeCandidate c=n.frame.hand[0].ledge;
    const Vec3 d=LedgeEdgeDirection(c);
    CHECK(Near(d.y,0) && Near(Length(d),1,0.0001f) && d.z>0.99f); // flattened, unit
    LedgeCandidate bar{}; bar.narrowBar=true; bar.front.normal={1,0,0};
    const Vec3 bd=LedgeEdgeDirection(bar);
    CHECK(Near(std::fabs(bd.z),1) && Near(bd.y,0));
    LedgeCandidate flat{}; flat.front.normal={0,1,0}; flat.top.normal={0,1,0}; // degenerate
    CHECK(Zero(LedgeEdgeDirection(flat)));
}

// trace 20261127_1600b: swing out from under a roof. The fixture's edge runs along x at z 0 (anchor (x, 2, 0)); the body stands at
// z 0.5, i.e. 0.5 m from the edge line - the swing must carry it toward and past z 0 (-z), only while the rise is refused.
static void swing_out_only_while_the_rise_is_refused()
{
    Fixture f; f.cfg.gapClosePullM=0;
    f.frame.bodyPosValid=true; f.frame.bodyPos={-0.1f,1.0f,0.5f};
    f.frame.openDirValid=true; f.frame.openDir={0,0,-1}; // trace 20261127_1630: the rays' open side
    f.Grab();
    f.frame.hand[0].trackingPos.y-=0.02f;
    Out o=f.Tick();
    CHECK(o.desiredVelocity.y>0 && Near(o.desiredVelocity.z,0) && o.swingStartedMask==0); // not blocked: a plain pull
    f.frame.bodyBlockedUp=true;
    f.frame.hand[0].trackingPos.y-=0.02f;
    o=f.Tick();
    CHECK(o.swingStartedMask==1 && o.desiredVelocity.z<0 && o.desiredVelocity.y>0); // blocked: also out toward the edge line
    CHECK(Near(f.state.hold[0].swingSpentM,0.02f*f.cfg.swingGain,0.0001f) && f.state.hold[0].swingDir.z<-0.99f); // 2.5x the lift
    // The body has passed the line (z -0.3): the locked direction does not flip back under the roof.
    f.frame.bodyPos.z=-0.3f;
    f.frame.hand[0].trackingPos.y-=0.02f;
    o=f.Tick();
    CHECK(o.desiredVelocity.z<0 && o.swingStartedMask==0 && f.state.hold[0].swingDir.z<-0.99f);
    // trace 20261127_1655: the rise is realised again but the body is not yet clear (0.3 < 0.55 past): the swing CONTINUES.
    f.frame.bodyBlockedUp=false;
    f.frame.hand[0].trackingPos.y-=0.02f;
    o=f.Tick();
    CHECK(o.swingEndedMask==0 && o.desiredVelocity.z<0 && o.desiredVelocity.y>0);
    CHECK(o.swingSpent[0]>0.02f*f.cfg.swingGain*3-0.0001f);
    // Clear (0.6 past): the swing ends and the pull is plain again.
    f.frame.bodyPos.z=-0.6f;
    f.frame.hand[0].trackingPos.y-=0.02f;
    o=f.Tick();
    CHECK(o.swingEndedMask==1 && Near(o.desiredVelocity.z,0) && o.desiredVelocity.y>0);
    // A swing that never started does not start without a refused rise.
    Fixture quiet; quiet.cfg.gapClosePullM=0; quiet.frame.bodyPosValid=true; quiet.frame.bodyPos={-0.1f,1.0f,0.5f};
    quiet.frame.openDirValid=true; quiet.frame.openDir={0,0,-1}; quiet.Grab();
    for (int i=0;i<3;++i) { quiet.frame.hand[0].trackingPos.y-=0.02f; o=quiet.Tick(); CHECK(o.swingStartedMask==0 && Near(o.desiredVelocity.z,0)); }
    Config badGain{}; badGain.swingGain=0; CHECK(!ValidConfig(badGain));

    // Cap: at most swingMaxM in total.
    Fixture capped; capped.cfg.gapClosePullM=0; capped.cfg.swingMaxM=0.03f;
    capped.frame.bodyPosValid=true; capped.frame.bodyPos={-0.1f,1.0f,0.5f}; capped.frame.bodyBlockedUp=true;
    capped.frame.openDirValid=true; capped.frame.openDir={0,0,-1};
    capped.Grab();
    for (int i=0;i<5;++i) { capped.frame.hand[0].trackingPos.y-=0.02f; o=capped.Tick(); }
    CHECK(Near(capped.state.hold[0].swingSpentM,0.03f,0.0001f));
    capped.frame.hand[0].trackingPos.y-=0.02f; o=capped.Tick();
    CHECK(Near(o.desiredVelocity.z,0)); // spent: plain pull

    // No edge direction, no body position, swingMaxM 0, or a pull that does not lift: no swing.
    Fixture noEdge; noEdge.cfg.gapClosePullM=0; noEdge.frame.bodyPosValid=true; noEdge.frame.bodyPos={-0.1f,1.0f,0.5f};
    noEdge.frame.bodyBlockedUp=true; noEdge.Grab(); noEdge.state.hold[0].edgeDir={};
    noEdge.frame.hand[0].trackingPos.y-=0.02f; o=noEdge.Tick();
    CHECK(o.swingStartedMask==0 && Near(o.desiredVelocity.z,0));
    Fixture noBody; noBody.cfg.gapClosePullM=0; noBody.frame.bodyBlockedUp=true; noBody.Grab();
    noBody.frame.hand[0].trackingPos.y-=0.02f; o=noBody.Tick();
    CHECK(o.swingStartedMask==0);
    Fixture off; off.cfg.gapClosePullM=0; off.cfg.swingMaxM=0; off.frame.bodyPosValid=true; off.frame.bodyPos={-0.1f,1.0f,0.5f};
    off.frame.bodyBlockedUp=true; off.Grab();
    off.frame.hand[0].trackingPos.y-=0.02f; o=off.Tick();
    CHECK(o.swingStartedMask==0 && Near(o.desiredVelocity.z,0));
    Fixture sideways; sideways.cfg.gapClosePullM=0; sideways.frame.bodyPosValid=true; sideways.frame.bodyPos={-0.1f,1.0f,0.5f};
    sideways.frame.bodyBlockedUp=true; sideways.Grab();
    sideways.frame.hand[0].trackingPos.x-=0.02f; o=sideways.Tick();
    CHECK(o.swingStartedMask==0); // no lift, no swing
    Config bad{}; bad.swingMaxM=-1; CHECK(!ValidConfig(bad));
    bad=Config{}; bad.swingDipMaxM=-1; CHECK(!ValidConfig(bad));
    bad=Config{}; bad.swingClearM=0; CHECK(!ValidConfig(bad));

    // trace 20261127_1630: no open side from the rays -> no swing, and it is named.
    Fixture noSide; noSide.cfg.gapClosePullM=0; noSide.frame.bodyPosValid=true; noSide.frame.bodyPos={-0.1f,1.0f,0.5f};
    noSide.frame.bodyBlockedUp=true; noSide.Grab();
    noSide.frame.hand[0].trackingPos.y-=0.02f; o=noSide.Tick();
    CHECK(o.swingStartedMask==0 && o.swingNoSideMask==1 && Near(o.desiredVelocity.z,0));
    // The open side may be AWAY from the edge line (the rays decide, not the body's side).
    Fixture away; away.cfg.gapClosePullM=0; away.frame.bodyPosValid=true; away.frame.bodyPos={-0.1f,1.0f,0.5f};
    away.frame.bodyBlockedUp=true; away.frame.openDirValid=true; away.frame.openDir={0,0,2}; away.Grab();
    away.frame.hand[0].trackingPos.y-=0.02f; o=away.Tick();
    CHECK(o.swingStartedMask==1 && o.desiredVelocity.z>0 && Near(away.state.hold[0].swingDir.z,1));
    // Sideways ALSO refused -> the swing step is matched by a downward step, capped at swingDipMaxM.
    Fixture dip; dip.cfg.gapClosePullM=0; dip.cfg.swingDipMaxM=0.03f; dip.frame.bodyPosValid=true; dip.frame.bodyPos={-0.1f,1.0f,0.5f};
    dip.frame.bodyBlockedUp=true; dip.frame.bodyBlockedSide=true; dip.frame.openDirValid=true; dip.frame.openDir={0,0,-1}; dip.Grab();
    dip.frame.hand[0].trackingPos.y-=0.02f; o=dip.Tick();
    CHECK(Near(dip.state.hold[0].dipSpentM,0.02f,0.0001f) && Near(o.dipSpent[0],0.02f,0.0001f));
    CHECK(o.desiredVelocity.z<0); // out, with the 0.02 lift cancelled by the 0.02 dip
    dip.frame.hand[0].trackingPos.y-=0.02f; o=dip.Tick();
    CHECK(Near(dip.state.hold[0].dipSpentM,0.03f,0.0001f)); // capped
    dip.frame.bodyBlockedSide=false;
    dip.frame.hand[0].trackingPos.y-=0.02f; o=dip.Tick();
    CHECK(Near(dip.state.hold[0].dipSpentM,0.03f,0.0001f)); // no dip once the sideways motion moves
    // The swing ends once the body centre is swingClearM past the edge line along the swing.
    Fixture clear; clear.cfg.gapClosePullM=0; clear.frame.bodyPosValid=true; clear.frame.bodyPos={-0.1f,1.0f,0.5f};
    clear.frame.bodyBlockedUp=true; clear.frame.openDirValid=true; clear.frame.openDir={0,0,-1}; clear.Grab();
    clear.frame.hand[0].trackingPos.y-=0.02f; o=clear.Tick();
    CHECK(o.swingStartedMask==1);
    clear.frame.bodyPos.z=-0.56f; // 0.56 m past the line (anchor z 0) along -z
    clear.frame.hand[0].trackingPos.y-=0.02f; o=clear.Tick();
    CHECK(o.swingEndedMask==1 && Near(o.desiredVelocity.z,0));
}

// trace 20261127_1705: the stretch release allows the swing's own body displacement; a TrackingJump release reports what it saw.
static void stretch_allows_the_swing_and_jump_reports()
{
    Fixture f; f.cfg.gapClosePullM=0;
    f.frame.bodyPosValid=true; f.frame.bodyPos={-0.1f,1.0f,0.5f};
    f.frame.openDirValid=true; f.frame.openDir={0,0,-1}; f.frame.bodyBlockedUp=true;
    f.Grab();
    for (int i=0;i<4;++i) { f.frame.hand[0].trackingPos.y-=0.02f; f.Tick(); }
    const float spent=f.state.hold[0].swingSpentM;
    CHECK(spent>0.19f);
    // The body was carried 'spent' metres: the controller is now 0.65 + spent/2 from the anchor - held (it was released before).
    f.frame.hand[0].worldPos={-0.1f,2.0f,0.65f+spent*0.5f};
    Out o=f.Tick();
    CHECK(o.active && o.releaseReason[0]==ReleaseReason::None);
    // Beyond the allowance: released as Stretch. (trace 20261127_2215: the fixture grabs 0.05 m off the anchor - that unclosed offset
    // is subtracted, so the test points sit 0.05 further out.)
    f.frame.hand[0].worldPos={-0.1f,2.0f,0.75f+spent};
    o=f.Tick();
    CHECK(o.releaseReason[0]==ReleaseReason::Stretch);
    // No swing: the plain 0.65 m limit is unchanged.
    Fixture plain; plain.Grab();
    plain.frame.hand[0].worldPos={-0.1f,2.0f,0.75f};
    o=plain.Tick();
    CHECK(o.releaseReason[0]==ReleaseReason::Stretch);
    CHECK(Near(o.stretch[0].limit,0.65f) && o.stretch[0].horizontal>0.65f && Near(o.stretch[0].offsetLeftM,0.05f,0.001f));
    // trace 20261127_2215 W3: a FAR grab (0.40 m off the anchor) then the arm 0.30 m further out: 0.70 m from the anchor, but only 0.30 of
    // arm stretch - held (the old test released at 0.65).
    Fixture far; far.frame.hand[0].worldPos={-0.1f,2.0f,0.40f};
    far.Grab();
    CHECK(far.state.hold[0].active && Near(far.state.hold[0].grabOffset.z,0.40f,0.001f));
    far.frame.hand[0].worldPos={-0.1f,2.0f,0.70f};
    o=far.Tick();
    CHECK(o.active && o.releaseReason[0]==ReleaseReason::None);
    far.frame.hand[0].worldPos={-0.1f,2.0f,1.10f}; // 0.70 of stretch beyond the offset
    o=far.Tick();
    CHECK(o.releaseReason[0]==ReleaseReason::Stretch);

    Fixture j; j.Grab();
    j.frame.hand[0].trackingPos.y-=0.40f; // one 0.4 m step in 10 ms: over the step AND the speed term
    o=j.Tick();
    // trace 20261127_1750: an over-step sample now STARTS a jump chain (CL11's releases were chains), the values still reported.
    CHECK(o.active && o.jumpSkippedMask==1 && Near(o.jump[0].travel,0.40f,0.0001f) && o.jump[0].overStep &&
          o.jump[0].overSpeed && !o.jump[0].sequenceBack && !o.jump[0].timeNotAdvancing && Near(o.jump[0].sampleDt,0.01f,0.00001f));
    // It settles (the next sample barely moves): re-based, the 0.40 m is NOT applied as a pull.
    j.frame.hand[0].trackingPos.y-=0.001f;
    o=j.Tick();
    CHECK(o.active && o.jumpRebasedMask==1 && Zero(o.desiredVelocity) && o.jumpChain[0]==1 && Near(o.jumpRebaseM[0],0.401f,0.0001f));
    j.frame.hand[0].trackingPos.y-=0.01f;
    o=j.Tick();
    CHECK(o.active && o.desiredVelocity.y>0 && o.desiredVelocity.y<2.0f); // a normal 1 m/s pull from the re-based point
    Fixture t; t.Grab();
    t.frame.hand[0].trackingPos.y-=0.01f; t.Advance(); t.frame.hand[0].poseTimeNs-=10000000; // a new sequence, the same display time
    o=Step(t.state,t.frame,t.cfg);
    CHECK(o.releaseReason[0]==ReleaseReason::TrackingJump && o.jump[0].timeNotAdvancing && !o.jump[0].overStep);
}

// trace 20261127_1740: lift and swing capped separately; a speed-only sample skipped, not released.
static void split_cap_and_speed_spike_skip()
{
    // A fast lift (0.05 m in 10 ms = 5 m/s) under a 2.5x swing: the lift keeps the full maxBodySpeedMps, the swing adds its own capped part.
    Fixture f; f.cfg.gapClosePullM=0; f.cfg.velocitySmoothS=0; // no smoothing: read the commanded velocity directly
    f.frame.bodyPosValid=true; f.frame.bodyPos={-0.1f,1.0f,0.5f};
    f.frame.openDirValid=true; f.frame.openDir={0,0,-1}; f.frame.bodyBlockedUp=true;
    f.Grab();
    f.frame.hand[0].trackingPos.y-=0.05f;
    Out o=f.Tick();
    CHECK(o.swingStartedMask==1);
    CHECK(Near(o.desiredVelocity.y,f.cfg.maxBodySpeedMps,0.001f));     // the lift: 4 m/s, not cut by the swing
    CHECK(Near(o.desiredVelocity.z,-f.cfg.maxSwingSpeedMps,0.001f));   // the swing: its own 4 m/s cap
    // The budget carries the combined motion (> 4 m/s) up to maxTotalBodySpeedMps.
    MotionBudget b{}; PublishMotionBudget(b,0,f.frame.hand[0].poseSequence,o.desiredVelocity,0.01f);
    CHECK(Near(Length(b.remaining),Length(o.desiredVelocity)*0.01f,0.0001f));
    // No swing: unchanged single cap.
    Fixture plain; plain.cfg.velocitySmoothS=0; plain.cfg.gapClosePullM=0; plain.Grab();
    plain.frame.hand[0].trackingPos.y-=0.05f; o=plain.Tick();
    CHECK(Near(o.desiredVelocity.y,plain.cfg.maxBodySpeedMps,0.001f) && Near(o.desiredVelocity.z,0));

    // A 0.15 m sample in 10 ms (15 m/s, under the 0.35 m step): skipped, no motion, the grab kept.
    Fixture s; s.Grab();
    s.frame.hand[0].trackingPos.y-=0.15f;
    o=s.Tick();
    CHECK(o.active && o.releaseReason[0]==ReleaseReason::None && o.jumpSkippedMask==1 && Zero(o.desiredVelocity));
    CHECK(s.state.hold[0].speedSkips==1 && o.jump[0].overSpeed && !o.jump[0].overStep);
    // trace 20261127_1750: the next sample moves 0.01 m from the SKIPPED one in 10 ms (1 m/s) - the jump settled: re-based, no motion
    // (CL11's 17:45:41 lurch applied the 0.335 m jump here); the pull after it moves the body again.
    s.frame.hand[0].trackingPos.y-=0.01f;
    o=s.Tick();
    CHECK(o.active && o.jumpRebasedMask==1 && Zero(o.desiredVelocity) && s.state.hold[0].speedSkips==0);
    s.frame.hand[0].trackingPos.y-=0.01f;
    o=s.Tick();
    CHECK(o.active && o.jumpSkippedMask==0 && o.jumpRebasedMask==0 && o.desiredVelocity.y>0);
    // Six speed-only samples in a row release (a real loss); the 0.35 m step still releases at once (stretch_allows... checks it).
    Fixture r; r.Grab();
    bool released=false;
    for (int i=0;i<8 && !released;++i) {
        r.frame.hand[0].trackingPos.y-=0.20f; // keeps climbing past 12 m/s over every growing interval
        o=r.Tick();
        released = o.releaseReason[0]==ReleaseReason::TrackingJump;
    }
    CHECK(released && r.state.hold[0].active==false);
    Config bad{}; bad.maxTotalBodySpeedMps=1; CHECK(!ValidConfig(bad)); // below maxBodySpeedMps
}

// test vest-25 (Jay: "It needs to launch where I am looking"): with launchAimLook a push-off facing INTO the wall goes into it (onto
// what is above - the old rule mirrored it straight out, "launch me backwards"), and an up-jump carries forward along the facing.
static void launch_goes_where_the_head_looks()
{
    Fixture pw; pw.cfg.launchAimLook=true; pw.Grab();
    pw.frame.headForward={0,0,-1}; pw.frame.headForwardValid=true;
    for (int i=0;i<3;++i) { pw.frame.hand[0].trackingPos.z-=0.03f; pw.frame.hand[0].trackingPos.y+=0.01f; pw.Tick(); }
    pw.frame.hand[0].squeeze=0; Out o=pw.Tick();
    CHECK(o.launchValid && o.launchKind==2 && Near(o.launchVel.z,-4.5f,0.02f) && Near(o.launchVel.x,0) && o.launchVel.y>0);
    Fixture up; up.cfg.launchAimLook=true; up.Grab();
    up.frame.headForward={0,0,-1}; up.frame.headForwardValid=true;
    for (int i=0;i<3;++i) { up.frame.hand[0].trackingPos.y-=0.03f; up.Tick(); }   // 3 m/s pull down
    up.frame.hand[0].squeeze=0; o=up.Tick();
    CHECK(o.launchValid && o.launchKind==1 && Near(o.launchVel.y,3.0f,0.01f) && Near(o.launchVel.z,-up.cfg.launchUpForwardMps,0.01f));
}

// test vest-25 (VR Climbing's launch history): a 3 m/s pull down with one slower 2 m/s sideways flick at the end - the flick is outside
// the 60 deg cone around the fastest sample and is dropped, so the launch stays straight up (the speed-weighted average of the pull).
static void launch_history_drops_an_off_direction_sample()
{
    Fixture f; f.Grab();
    for (int i=0;i<3;++i) { f.frame.hand[0].trackingPos.y-=0.03f; f.Tick(); }              // 3 m/s pull down
    f.frame.hand[0].trackingPos.x+=0.02f; f.Tick();                                         // a 2 m/s sideways flick
    f.frame.hand[0].squeeze=0;
    Out o=f.Tick();
    CHECK(o.exited && o.launchValid && Near(o.launchVel.x,0,0.01f) && Near(o.launchVel.z,0,0.01f) && o.launchVel.y>2.9f);
}

// trace 20261127_1905: the physical launch - the last hold let go after a fast pull / push throws the body opposite the hand.
static void launch_on_release_after_a_fast_pull()
{
    Fixture f; f.Grab();
    for (int i=0;i<3;++i) { f.frame.hand[0].trackingPos.y-=0.03f; f.Tick(); } // 3 m/s pull down
    f.frame.hand[0].squeeze=0;
    Out o=f.Tick();
    CHECK(o.exited && o.launchValid && o.launchHand==0);
    CHECK(Near(o.launchVel.y,3.0f*f.cfg.launchGain,0.01f) && Near(o.launchVel.x,0) && Near(o.launchVel.z,0)); // up, 1:1
    CHECK(o.launchPeak.y<-2.9f);

    CHECK(o.launchKind==1 && Near(o.launchAwayRemovedMps,0));
    // trace 20261127_2045 / 2230: a push toward -z (the wall, front normal +z) is a PUSH-OFF. No valid head, wall known: straight out
    // from the wall (+z), the game's jump-off shape - horizontal 1.45 x 3 = 4.35 raised to the 4.5 floor, vertical sqrt(2 g 1.4) (Jay 12-04).
    Fixture p; p.Grab();
    for (int i=0;i<3;++i) { p.frame.hand[0].trackingPos.z-=0.03f; p.frame.hand[0].trackingPos.y+=0.01f; p.Tick(); }
    p.frame.hand[0].squeeze=0; o=p.Tick();
    const float pushUp=std::sqrt(2.0f*9.8f*p.cfg.launchPushHeightM);
    CHECK(Near(p.cfg.launchPushMinMps,4.5f) && Near(p.cfg.launchPushMaxMps,7.0f) && Near(p.cfg.launchPushHeightM,1.4f)); // Jay 12-04
    CHECK(o.launchValid && o.launchKind==3);
    CHECK(Near(o.launchVel.z,4.5f,0.02f) && Near(o.launchVel.y,pushUp,0.02f) && Near(o.launchVel.x,0));
    CHECK(Near(p.cfg.launchPushGain,1.45f)); // Jay 12-04
    // The same push with the head facing along the wall (+x, not into it): along the head.
    Fixture ph; ph.Grab();
    ph.frame.headForward={1,0,0}; ph.frame.headForwardValid=true;
    for (int i=0;i<3;++i) { ph.frame.hand[0].trackingPos.z-=0.03f; ph.frame.hand[0].trackingPos.y+=0.01f; ph.Tick(); }
    ph.frame.hand[0].squeeze=0; o=ph.Tick();
    CHECK(o.launchValid && o.launchKind==2 && Near(o.launchVel.x,4.5f,0.02f) && Near(o.launchVel.z,0) && Near(o.launchVel.y,pushUp,0.02f));
    // Facing head-on INTO the held wall (-z): mirrored off the wall = straight out (+z), never into it (trace 20261128_1235: kind 6).
    Fixture pw; pw.Grab();
    pw.frame.headForward={0,0,-1}; pw.frame.headForwardValid=true;
    for (int i=0;i<3;++i) { pw.frame.hand[0].trackingPos.z-=0.03f; pw.frame.hand[0].trackingPos.y+=0.01f; pw.Tick(); }
    pw.frame.hand[0].squeeze=0; o=pw.Tick();
    CHECK(o.launchValid && o.launchKind==6 && Near(o.launchVel.z,4.5f,0.02f) && Near(o.launchVel.x,0) && o.launchAimHand==-1);
    // trace 20261128_1235 W3: the head into the wall at an angle (-0.6, -0.8): mirrored = (-0.6, +0.8) - out, the sideways part kept.
    Fixture pm; pm.Grab();
    pm.frame.headForward={-0.6f,0,-0.8f}; pm.frame.headForwardValid=true;
    for (int i=0;i<3;++i) { pm.frame.hand[0].trackingPos.z-=0.03f; pm.frame.hand[0].trackingPos.y+=0.01f; pm.Tick(); }
    pm.frame.hand[0].squeeze=0; o=pm.Tick();
    CHECK(o.launchValid && o.launchKind==6 && Near(o.launchVel.x,-0.6f*4.5f,0.02f) && Near(o.launchVel.z,0.8f*4.5f,0.02f) &&
          Near(o.launchVel.y,pushUp,0.02f));
    // trace 20261128_1300 R3: the FREE hand (1, not holding) reaches along the wall (-x, 0.5 m sideways) while the head faces +x: the
    // free hand's reach aims (kind 5). Its POINTING (+z) and the launch hand's own reach are never the aim.
    CHECK(Near(Config{}.launchAimReachMinM,0.20f));
    Fixture fp; fp.Grab();
    fp.frame.headForward={1,0,0}; fp.frame.headForwardValid=true;
    fp.frame.reachForward[1]={-1,0,0}; fp.frame.reachLenM[1]=0.5f; fp.frame.reachValid[1]=true;
    fp.frame.pointForward[1]={0,0,1}; fp.frame.pointValid[1]=true;
    fp.frame.reachForward[0]={0,0,1}; fp.frame.reachLenM[0]=0.5f; fp.frame.reachValid[0]=true;
    for (int i=0;i<3;++i) { fp.frame.hand[0].trackingPos.z-=0.03f; fp.frame.hand[0].trackingPos.y+=0.01f; fp.Tick(); }
    fp.frame.hand[0].squeeze=0; o=fp.Tick();
    CHECK(o.launchValid && o.launchKind==5 && o.launchAimHand==1 && Near(o.launchVel.x,-4.5f,0.02f) && Near(o.launchVel.z,0));
    // The free hand reaches INTO the wall at an angle (0.6, -0.8): mirrored = (0.6, +0.8) (kind 7).
    Fixture fm; fm.Grab();
    fm.frame.headForward={-1,0,0}; fm.frame.headForwardValid=true;
    fm.frame.reachForward[1]={0.6f,0,-0.8f}; fm.frame.reachLenM[1]=0.4f; fm.frame.reachValid[1]=true;
    for (int i=0;i<3;++i) { fm.frame.hand[0].trackingPos.z-=0.03f; fm.frame.hand[0].trackingPos.y+=0.01f; fm.Tick(); }
    fm.frame.hand[0].squeeze=0; o=fm.Tick();
    CHECK(o.launchValid && o.launchKind==7 && o.launchAimHand==1 && Near(o.launchVel.x,0.6f*4.5f,0.02f) &&
          Near(o.launchVel.z,0.8f*4.5f,0.02f));
    // The free hand's reach NOT valid (untracked) - even with a valid pointing: the head aims (kind 2).
    Fixture fn; fn.Grab();
    fn.frame.headForward={1,0,0}; fn.frame.headForwardValid=true;
    fn.frame.reachForward[1]={-1,0,0}; fn.frame.reachLenM[1]=0.5f; fn.frame.reachValid[1]=false;
    fn.frame.pointForward[1]={-1,0,0}; fn.frame.pointValid[1]=true;
    for (int i=0;i<3;++i) { fn.frame.hand[0].trackingPos.z-=0.03f; fn.frame.hand[0].trackingPos.y+=0.01f; fn.Tick(); }
    fn.frame.hand[0].squeeze=0; o=fn.Tick();
    CHECK(o.launchValid && o.launchKind==2 && o.launchAimHand==-1 && Near(o.launchVel.x,4.5f,0.02f));
    // The free hand held CLOSE (0.15 m sideways, under 0.20): too short to trust - the head aims (kind 2).
    Fixture fs; fs.Grab();
    fs.frame.headForward={1,0,0}; fs.frame.headForwardValid=true;
    fs.frame.reachForward[1]={-1,0,0}; fs.frame.reachLenM[1]=0.15f; fs.frame.reachValid[1]=true;
    for (int i=0;i<3;++i) { fs.frame.hand[0].trackingPos.z-=0.03f; fs.frame.hand[0].trackingPos.y+=0.01f; fs.Tick(); }
    fs.frame.hand[0].squeeze=0; o=fs.Tick();
    CHECK(o.launchValid && o.launchKind==2 && o.launchAimHand==-1 && Near(o.launchVel.x,4.5f,0.02f));
    Config badReach{}; badReach.launchAimReachMinM=-0.1f; CHECK(!ValidConfig(badReach));
    // BOTH hands held and let go in the same Step: neither is free - the head aims (kind 2), not hand 1's reach.
    Fixture fb; fb.Grab(0); fb.Grab(1);
    CHECK(fb.state.hold[0].active && fb.state.hold[1].active);
    fb.frame.headForward={1,0,0}; fb.frame.headForwardValid=true;
    fb.frame.reachForward[0]={-1,0,0}; fb.frame.reachLenM[0]=0.5f; fb.frame.reachValid[0]=true;
    fb.frame.reachForward[1]={-1,0,0}; fb.frame.reachLenM[1]=0.5f; fb.frame.reachValid[1]=true;
    for (int i=0;i<3;++i) {
        for (int h=0;h<2;++h) { fb.frame.hand[h].trackingPos.z-=0.03f; fb.frame.hand[h].trackingPos.y+=0.01f; }
        fb.Tick();
    }
    fb.frame.hand[0].squeeze=0; fb.frame.hand[1].squeeze=0; o=fb.Tick();
    CHECK(o.launchValid && o.launchKind==2 && o.launchAimHand==-1 && Near(o.launchVel.x,4.5f,0.02f));
    // A hard push (0.1 m per 10 ms = 10 m/s, x 1.25 = 12.5): the horizontal is capped at 7.0; no 6.3 total cap on push-offs.
    Fixture pf; pf.Grab();
    pf.frame.headForward={1,0,0}; pf.frame.headForwardValid=true;
    for (int i=0;i<2;++i) { pf.frame.hand[0].trackingPos.x-=0.10f; pf.Tick(); }
    pf.frame.hand[0].squeeze=0; o=pf.Tick();
    CHECK(o.launchValid && o.launchKind==2 && Near(o.launchVel.x,7.0f,0.02f) && Near(o.launchVel.y,pushUp,0.02f));
    // No wall direction (a native edge with no wallOut, its front ray ~up) and no head: along the hand (kind 4).
    Fixture pn; pn.frame.hand[0]=NativeSegmentHand(); pn.frame.hand[0].ledge.front.normal={0,1,0};
    pn.Grab();
    for (int i=0;i<3;++i) { pn.frame.hand[0].trackingPos.x+=0.03f; pn.Tick(); }
    pn.frame.hand[0].squeeze=0; o=pn.Tick();
    CHECK(o.launchValid && o.launchKind==4 && Near(o.launchVel.x,-4.5f,0.02f) && Near(o.launchVel.z,0));
    // trace 20261128_1350 T1: a 3 m/s push, then the arm stretched past the limit with the grip still HELD: a Stretch release that
    // launches like a grip open (CL22 13:07:07 / 13:07:11).
    Fixture sl; sl.Grab();
    sl.frame.headForward={1,0,0}; sl.frame.headForwardValid=true;
    for (int i=0;i<3;++i) { sl.frame.hand[0].trackingPos.z-=0.04f; sl.frame.hand[0].trackingPos.y+=0.01f; sl.Tick(); }   // 4 m/s
    sl.frame.hand[0].worldPos.z+=0.70f; o=sl.Tick();
    CHECK(o.releaseReason[0]==ReleaseReason::Stretch && o.launchValid && o.launchFromStretch && o.launchKind==2 &&
          Near(o.launchVel.x,5.8f,0.02f) && o.noLaunch.hand==-1);   // 1.45 x 4 = 5.8 along the head (Jay 12-04; was 1.25 x 4 = 5.0)
    // A SLOW arm (2 m/s, under the 3 m/s trigger) stretched: a plain drop, as before - no launch, nothing to report.
    Fixture ss; ss.Grab();
    ss.frame.headForward={1,0,0}; ss.frame.headForwardValid=true;
    for (int i=0;i<3;++i) { ss.frame.hand[0].trackingPos.z-=0.02f; ss.Tick(); }
    ss.frame.hand[0].worldPos.z+=0.70f; o=ss.Tick();
    CHECK(o.releaseReason[0]==ReleaseReason::Stretch && !o.launchValid && !o.launchFromStretch && o.noLaunch.hand==-1);
    // A fast PULL (an up-jump stroke) then a Stretch: push-offs only - refused, reported as why 4.
    Fixture su; su.Grab();
    for (int i=0;i<3;++i) { su.frame.hand[0].trackingPos.y-=0.04f; su.Tick(); }   // 4 m/s - clear of the 3 m/s line
    su.frame.hand[0].worldPos.z+=0.70f; o=su.Tick();
    CHECK(o.releaseReason[0]==ReleaseReason::Stretch && !o.launchValid && o.noLaunch.hand==0 && o.noLaunch.why==4 && o.noLaunch.fromStretch);
    // trace 20261128_1350 T2: a tracking JUMP (0.2 m in 10 ms = 20 m/s) that also throws the world hand 0.7 m out: the Stretch test is
    // held while the chain runs, the re-base absorbs the shift, and the hold stays.
    Fixture sj; sj.Grab();
    sj.frame.hand[0].trackingPos.z-=0.20f; sj.frame.hand[0].worldPos.z+=0.70f; o=sj.Tick();
    CHECK(o.releaseReason[0]==ReleaseReason::None && o.jumpSkippedMask==1 && o.stretchHeld[0]>0.65f && sj.state.hold[0].active);
    o=sj.Tick();   // the jump settled (no further motion): re-based
    CHECK(o.releaseReason[0]==ReleaseReason::None && o.jumpRebasedMask==1 && sj.state.hold[0].active &&
          Near(sj.state.hold[0].jumpOffset.z,0.70f,0.001f));
    o=sj.Tick();
    CHECK(o.releaseReason[0]==ReleaseReason::None && sj.state.hold[0].active && Near(o.stretchHeld[0],0));
    // ... and a REAL stretch after the jump still releases (measured from the absorbed position).
    sj.frame.hand[0].worldPos.z+=0.70f; o=sj.Tick();
    CHECK(o.releaseReason[0]==ReleaseReason::Stretch && Near(o.stretchJumpM[0],0.70f,0.001f));
    // trace 20261127_2215 W4: a soft push (2 m/s, under launchPushTriggerMps 3) drops - no jump-off. A 2 m/s UP-JUMP still launches.
    CHECK(Near(p.cfg.launchPushTriggerMps,3.0f));
    Fixture ps; ps.Grab();
    ps.frame.headForward={1,0,0}; ps.frame.headForwardValid=true;
    for (int i=0;i<3;++i) { ps.frame.hand[0].trackingPos.x-=0.02f; ps.Tick(); }
    ps.frame.hand[0].squeeze=0; o=ps.Tick();
    CHECK(o.exited && !o.launchValid);
    CHECK(o.noLaunch.hand==0 && o.noLaunch.why==3 && Near(o.noLaunch.peak,2.0f,0.05f) && !o.noLaunch.fromStretch); // T3: why 3
    // T3 why 2: a 3 m/s push, then the grip held still 0.3 s (past launchWindowS 0.15) before it opens - the peak is too old.
    Fixture po; po.Grab();
    po.frame.headForward={1,0,0}; po.frame.headForwardValid=true;
    for (int i=0;i<3;++i) { po.frame.hand[0].trackingPos.x-=0.03f; po.Tick(); }
    for (int i=0;i<30;++i) po.Tick();
    po.frame.hand[0].squeeze=0; o=po.Tick();
    CHECK(!o.launchValid && o.noLaunch.hand==0 && o.noLaunch.why==2 && o.noLaunch.ageS>0.15f);
    Fixture us2; us2.Grab();
    for (int i=0;i<3;++i) { us2.frame.hand[0].trackingPos.y-=0.02f; us2.Tick(); }
    us2.frame.hand[0].squeeze=0; o=us2.Tick();
    CHECK(o.launchValid && o.launchKind==1 && Near(o.launchVel.y,2.0f,0.01f));
    // Up-jump with the hand also moving into the wall (-z): the away-from-the-wall part (+z) is removed.
    Fixture ua; ua.Grab();
    for (int i=0;i<3;++i) { ua.frame.hand[0].trackingPos.y-=0.03f; ua.frame.hand[0].trackingPos.z-=0.01f; ua.Tick(); }
    ua.frame.hand[0].squeeze=0; o=ua.Tick();
    CHECK(o.launchValid && o.launchKind==1 && Near(o.launchVel.z,0) && Near(o.launchVel.y,3.0f,0.01f) && Near(o.launchAwayRemovedMps,1.0f,0.01f));
    // trace 20261127_2230: up-jump with the hand moving away from the wall (+z): the into-the-wall part (-z) is dropped too - straight up.
    Fixture ut; ut.Grab();
    for (int i=0;i<3;++i) { ut.frame.hand[0].trackingPos.y-=0.03f; ut.frame.hand[0].trackingPos.z+=0.01f; ut.Tick(); }
    ut.frame.hand[0].squeeze=0; o=ut.Tick();
    CHECK(o.launchValid && o.launchKind==1 && Near(o.launchVel.z,0) && Near(o.launchVel.y,3.0f,0.01f) && Near(o.launchAwayRemovedMps,1.0f,0.01f));
    // trace 20261127_2100: an up-jump's sideways arc (along the wall, x) is dropped - straight up.
    Fixture us; us.Grab();
    for (int i=0;i<3;++i) { us.frame.hand[0].trackingPos.y-=0.03f; us.frame.hand[0].trackingPos.x-=0.01f; us.Tick(); }
    us.frame.hand[0].squeeze=0; o=us.Tick();
    CHECK(o.launchValid && o.launchKind==1 && Near(o.launchVel.x,0) && Near(o.launchVel.z,0) && Near(o.launchVel.y,3.0f,0.01f) &&
          Near(o.launchAwayRemovedMps,1.0f,0.01f));
    CHECK(Near(o.launchWallOut.z,1.0f) && Near(o.launchAnchor.y,2.0f)); // the probe's wall plane: the fixture's ledge
    // The reach: a 3 m/s pull, then the arm thrown UP at 8 m/s while the grip is still held - the launch is the pull, not the reach.
    Fixture rr; rr.Grab();
    for (int i=0;i<3;++i) { rr.frame.hand[0].trackingPos.y-=0.03f; rr.Tick(); }
    rr.frame.hand[0].trackingPos.y+=0.08f; rr.Tick();
    rr.frame.hand[0].squeeze=0; o=rr.Tick();
    CHECK(o.launchValid && o.launchKind==1 && Near(o.launchVel.y,3.0f,0.01f) && o.launchPeak.y<-2.9f);
    // A reach alone (no pull, no push) launches nothing.
    Fixture ro; ro.Grab();
    for (int i=0;i<3;++i) { ro.frame.hand[0].trackingPos.y+=0.08f; ro.Tick(); }
    ro.frame.hand[0].squeeze=0; o=ro.Tick();
    CHECK(o.exited && !o.launchValid);
    Config badPush{}; badPush.launchPushHeightM=3; CHECK(!ValidConfig(badPush));
    badPush=Config{}; badPush.launchPushMaxMps=4; CHECK(!ValidConfig(badPush)); // below the floor
    badPush=Config{}; badPush.launchPushMinMps=0; CHECK(!ValidConfig(badPush));
    badPush=Config{}; badPush.launchUpMinFrac=0; CHECK(!ValidConfig(badPush));

    // Slow: no launch.
    Fixture slow; slow.Grab();
    for (int i=0;i<3;++i) { slow.frame.hand[0].trackingPos.y-=0.01f; slow.Tick(); } // 1 m/s
    slow.frame.hand[0].squeeze=0; o=slow.Tick();
    CHECK(o.exited && !o.launchValid);

    // A pull that ended more than launchWindowS before the release: no launch.
    Fixture late; late.Grab();
    for (int i=0;i<3;++i) { late.frame.hand[0].trackingPos.y-=0.03f; late.Tick(); }
    for (int i=0;i<20;++i) late.Tick(); // 0.2 s still
    late.frame.hand[0].squeeze=0; o=late.Tick();
    CHECK(o.exited && !o.launchValid);

    // The other hand still holds: no launch (both hands must be free to catch).
    Fixture two; two.Grab(); two.Grab(1);
    for (int i=0;i<3;++i) { two.frame.hand[0].trackingPos.y-=0.03f; two.Tick(); }
    two.frame.hand[0].squeeze=0; o=two.Tick();
    CHECK(o.active && !o.launchValid);

    // Capped at launchMaxSpeedMps: a 0.1 m step per 10 ms is 10 m/s.
    Fixture fast; fast.Grab();
    for (int i=0;i<2;++i) { fast.frame.hand[0].trackingPos.y-=0.10f; fast.Tick(); }
    fast.frame.hand[0].squeeze=0; o=fast.Tick();
    CHECK(o.launchValid && Near(Length(o.launchVel),fast.cfg.launchMaxSpeedMps,0.01f));

    // A forced release (tracking lost) never launches.
    Fixture lost; lost.Grab();
    for (int i=0;i<3;++i) { lost.frame.hand[0].trackingPos.y-=0.03f; lost.Tick(); }
    lost.frame.hand[0].tracked=false; o=lost.Tick();
    CHECK(o.exited && !o.launchValid);
    Config bad{}; bad.launchWindowS=0; CHECK(!ValidConfig(bad));
}

static void handoff_has_no_position_jump()
{
    Fixture f;
    f.Grab();
    f.frame.hand[0].trackingPos.y-=0.01f;
    CHECK(f.Tick().desiredVelocity.y>0);

    Fixture transfer;
    transfer.Grab();
    transfer.frame.hand[0].trackingPos.y-=0.02f;
    const Out secondAnchor=transfer.Grab(1);
    CHECK(secondAnchor.heldMask==3 && secondAnchor.activeHand==0 && secondAnchor.desiredVelocity.y>0);
    transfer.frame.hand[0].squeeze=0;
    transfer.frame.hand[1].trackingPos.y-=0.02f;
    const Out nextStroke=transfer.Tick();
    CHECK(nextStroke.heldMask==2 && nextStroke.activeHand==1 && nextStroke.desiredVelocity.y>0);
    Out o=f.Grab(1);
    CHECK(o.heldMask==3 && o.activeHand==1 && Zero(o.desiredVelocity) && !o.entered && !o.exited);
    f.frame.hand[0].trackingPos.y-=0.1f; // Inactive hand still updates its tracking reference.
    f.frame.hand[1].trackingPos.y-=0.01f;
    CHECK(f.Tick().desiredVelocity.y>0);
    f.frame.hand[1].squeeze=0;
    o=f.Tick();
    CHECK(o.heldMask==1 && o.activeHand==0 && o.releasedMask==2 && Zero(o.desiredVelocity));
    CHECK(!o.exited);
    f.frame.hand[0].trackingPos.y-=0.01f;
    CHECK(f.Tick().desiredVelocity.y>0);
}

static void bounded_requests_have_no_collision_or_speed_backlog()
{
    Fixture f;
    f.cfg.maxBodySpeedMps=0.5f;
    f.Grab();
    f.frame.hand[0].trackingPos.y-=0.04f;
    Out o=f.Tick();
    CHECK(o.desiredVelocity.y>0 && o.desiredVelocity.y<0.5f); // Smoothed start.
    for (int i=0;i<12;++i) {
        f.frame.hand[0].trackingPos.y-=0.02f;
        // Simulate a blocked body: world hand follows physical hand, so stretch grows but no body move is fed back.
        f.frame.hand[0].worldPos.y-=0.02f;
        o=f.Tick();
        CHECK(o.active && Length(o.desiredVelocity)<=0.50001f);
    }
    o=f.Tick(); CHECK(o.active && Zero(o.desiredVelocity));
    for (int i=0;i<8;++i) CHECK(Zero(f.Tick().desiredVelocity)); // Removing a wall cannot discharge stored pull.
    f.frame.hand[0].trackingPos.y+=0.005f;
    o=f.Tick();
    CHECK(o.active && Zero(o.desiredVelocity)); // Recover the hand without lowering the body.
    CHECK(Zero(f.Tick().desiredVelocity));
}

static void duplicate_and_stale_samples()
{
    Fixture f; f.Grab();
    f.frame.hand[0].trackingPos.y-=0.02f;
    CHECK(f.Tick().desiredVelocity.y>0);
    f.frame.nowS+=f.frame.dtS; // Physics tick without another pose snapshot.
    Out o=Step(f.state,f.frame,f.cfg);
    CHECK(o.active && Zero(o.desiredVelocity));
    f.frame.nowS+=0.2;
    o=Step(f.state,f.frame,f.cfg);
    CHECK(o.exited && Zero(o.desiredVelocity) && o.releaseReason[0]==ReleaseReason::StalePose);
    CHECK(!f.Tick().active); // Tracking recovery while squeezed does not reacquire.
    f.frame.hand[0].squeeze=0; f.Tick();
    CHECK(f.Grab().entered);
}

static void quantized_receipt_time_is_not_motion_time()
{
    Fixture f; f.Grab();
    const double receipt=f.frame.hand[0].sampledAtS;
    f.Advance();
    f.frame.hand[0].sampledAtS=receipt; // Distinct XR frames can share GetTickCount64's 10-16ms tick.
    f.frame.hand[0].trackingPos.y-=0.01f;
    const Out o=Step(f.state,f.frame,f.cfg);
    CHECK(o.active && o.desiredVelocity.y>0 && !o.exited);
}

static void release_to_native_is_a_single_edge()
{
    Fixture f; f.Grab();
    f.frame.hand[0].squeeze=0;
    Out o=f.Tick();
    CHECK(o.exited && !o.active && o.releasedMask==1 && Zero(o.desiredVelocity));
    CHECK(o.releaseReason[0]==ReleaseReason::GripOpened);
    o=f.Tick(); CHECK(!o.exited && !o.active && o.releasedMask==0);
}

static void forced_resets_require_open()
{
    for (int mode=0;mode<10;++mode) {
        Fixture f; f.Grab();
        ReleaseReason want=ReleaseReason::None;
        switch(mode) {
        case 0: f.frame.enabled=false; want=ReleaseReason::Disabled; break;
        case 1: f.frame.allowed=false; want=ReleaseReason::Blocked; break; // Includes native edgegrab.
        case 2: ++f.frame.spaceEpoch; want=ReleaseReason::ContextChanged; break;
        case 3: ++f.frame.playerGeneration; want=ReleaseReason::ContextChanged; break;
        case 4: f.frame.dtS=0; want=ReleaseReason::InvalidFrame; break;
        case 5: f.frame.hand[0].tracked=false; want=ReleaseReason::TrackingLost; break;
        case 6: f.frame.hand[0].anchorValid=false; want=ReleaseReason::AnchorLost; break;
        case 7: f.frame.hand[0].worldPos.x+=0.8f; want=ReleaseReason::Stretch; break;
        // trace 20261127_1750: a 0.5 m position jump now starts a jump chain (re-based when it settles); a pose time that does not
        // advance still releases at once.
        case 8: f.frame.hand[0].poseTimeNs-=20000000; want=ReleaseReason::TrackingJump; break;
        case 9: f.frame.hand[0].trackingPos.y=std::numeric_limits<float>::quiet_NaN(); want=ReleaseReason::InvalidPose; break;
        }
        Out o=f.Tick();
        CHECK(o.exited && !o.active && Zero(o.desiredVelocity));
        CHECK(o.releaseReason[0]==want);
        f.frame.enabled=f.frame.allowed=true; f.frame.dtS=0.01f;
        f.frame.hand[0].tracked=f.frame.hand[0].anchorValid=true;
        f.frame.hand[0].trackingPos={-0.1f,1.5f,-0.3f};
        f.frame.hand[0].worldPos={-0.1f,2,0.05f};
        CHECK(!f.Tick().active);
        f.frame.hand[0].squeeze=0; f.Tick();
        CHECK(f.Grab().entered);
    }
}

static void losing_one_hand_keeps_the_other()
{
    Fixture f; f.Grab(0); f.Grab(1);
    f.frame.hand[1].tracked=false;
    Out o=f.Tick();
    CHECK(o.active && o.heldMask==1 && o.activeHand==0 && o.releasedMask==2);
    CHECK(o.releaseReason[1]==ReleaseReason::TrackingLost && !o.exited && Zero(o.desiredVelocity));
}

static void physics_budget_is_spent_once()
{
    MotionBudget b=MakeMotionBudget({0,2,0},0.02f);
    CHECK(Near(b.remaining.y,0.04f));
    Vec3 travelled{};
    for (int i=0;i<4;++i) travelled=Add(travelled,Mul(ConsumeMotionBudget(b,0.005f),0.005f));
    CHECK(Near(travelled.y,0.04f) && Zero(b.remaining));
    CHECK(Zero(ConsumeMotionBudget(b,0.005f))); // A fifth substep cannot repeat the command.
    b=MakeMotionBudget({0,100,0},0.01f);
    const float cap=Config{}.maxBodySpeedMps; // 4 m/s since trace 20261127_1545 (was the literal 2)
    CHECK(Near(b.remaining.y,cap*0.01f)); // Excess requested speed is discarded.
    CHECK(Near(ConsumeMotionBudget(b,0.01f).y,cap));
    CHECK(Zero(ConsumeMotionBudget(b,0.01f)));
    b=MakeMotionBudget({0,2,0},0.01f);
    (void)ConsumeMotionBudget(b,0.01f); // Native collision accepted zero of this attempted motion.
    CHECK(Zero(ConsumeMotionBudget(b,0.01f))); // No collision feedback can revive the spent request.
    b=MakeMotionBudget({0,2,0},0.09f);
    CHECK(Zero(b.remaining)); // 50-100ms game stall preserves hold, discards the catch-up pull.
    b=MakeMotionBudget({0,2,0},0.02f);
    CHECK(Zero(ConsumeMotionBudget(b,0.09f)) && Zero(b.remaining)); // Same rule for a long physics step.
    CHECK(Zero(ConsumeMotionBudget(b,0.01f)));
    Fixture f; f.Grab();
    f.frame.hand[0].trackingPos.y-=0.01f;
    Out o=f.Tick(); PublishMotionBudget(b,o.activeHand,f.frame.hand[0].poseSequence,o.desiredVelocity,f.frame.dtS);
    CHECK(Length(b.remaining)>0);
    const Vec3 pending=b.remaining;
    o=Step(f.state,f.frame,f.cfg); // Duplicate pose, even if another native step requests a command.
    PublishMotionBudget(b,o.activeHand,f.frame.hand[0].poseSequence,o.desiredVelocity,f.frame.dtS);
    CHECK(Zero(Sub(b.remaining,pending))); // Duplicate visual job must not erase the pending pull.
    CHECK(Length(ConsumeMotionBudget(b,0.01f))>0);
    CHECK(Zero(b.remaining));
    PublishMotionBudget(b,o.activeHand,f.frame.hand[0].poseSequence,o.desiredVelocity,f.frame.dtS);
    CHECK(Zero(b.remaining)); // Nor can the duplicate refill an already consumed pull.
    PublishMotionBudget(b,0,99,{0,1,0},0.01f);
    CHECK(!Zero(b.remaining));
    PublishMotionBudget(b,0,100,{},0.01f);
    CHECK(Zero(b.remaining)); // A NEW stopped pose cancels any remaining old displacement immediately.
    PublishMotionBudget(b,0,101,{0,1,0},0.01f);
    PublishMotionBudget(b,1,101,{},0.01f);
    CHECK(Zero(b.remaining)); // Same sequence on the other hand is a rebase, not the old owner's request.
    PublishMotionBudget(b,1,102,{0,1,0},0.01f);
    PublishMotionBudget(b,-1,0,{},0.01f);
    CHECK(Zero(b.remaining)); // Release always clears the budget.
    f.frame.dtS=0.09f;
    f.frame.hand[0].trackingPos.y-=0.03f;
    o=f.Tick();
    CHECK(o.active && !o.exited); // A fresh 90ms frame can preserve the hold without making a catch-up move.
    CHECK(Zero(MakeMotionBudget(o.desiredVelocity,f.frame.dtS).remaining));
    f.frame.dtS=0.01f;
    CHECK(Zero(f.Tick().desiredVelocity));
}

static void tracking_reference_ignores_routine_app_space_changes()
{
    const Vec3 physical={0.2f,1.6f,-0.5f};
    const Vec3 p0=TrackingReferencePosition(physical,{},{},1);
    CHECK(Zero(Sub(p0,physical)));
    const Vec3 translation={0.1f,0,-0.2f};
    const Vec3 p1=TrackingReferencePosition(Sub(physical,translation),translation,{},1);
    CHECK(Zero(Sub(p1,p0))); // Recreated translated app space is not physical hand motion.
    const float s=std::sqrt(0.5f);
    const Vec3 localAfterYaw={-physical.z,physical.y,physical.x};
    const Vec3 p2=TrackingReferencePosition(localAfterYaw,{},{0,s,0},s);
    CHECK(Zero(Sub(p2,p0))); // Same physical hand, app origin rotated 90 degrees.
    Fixture f; f.Grab();
    const Vec3 old=f.frame.hand[0].trackingPos;
    f.frame.hand[0].trackingPos=TrackingReferencePosition(Sub(old,translation),translation,{},1);
    CHECK(Zero(f.Tick().desiredVelocity));
    f.frame.hand[0].trackingPos.y-=0.02f;
    CHECK(f.Tick().desiredVelocity.y>0); // Real hand motion still requests body movement.
}

static void visual_job_frequency_does_not_change_physical_pull()
{
    Fixture once,repeated;
    once.Grab(); repeated.Grab();
    for (int frame=0;frame<8;++frame) {
        once.frame.hand[0].trackingPos.y-=0.01f;
        repeated.frame.hand[0].trackingPos.y-=0.01f;
        const Out a=once.Tick();
        // Extra visual jobs consume no new XR sample. The next job's QPC interval is only 1ms,
        // while the physical sample interval remains 10ms in both simulations.
        repeated.frame.dtS=0.001f;
        const Out b=repeated.Tick();
        CHECK(Near(a.desiredVelocity.y,b.desiredVelocity.y));
        CHECK(Near(a.motionDtS,b.motionDtS));
        const MotionBudget ba=MakeMotionBudget(a.desiredVelocity,a.motionDtS);
        const MotionBudget bb=MakeMotionBudget(b.desiredVelocity,b.motionDtS);
        CHECK(Zero(Sub(ba.remaining,bb.remaining)));
        for (int job=0;job<4;++job) CHECK(Zero(Step(repeated.state,repeated.frame,repeated.cfg).desiredVelocity));
    }
    CHECK(Zero(repeated.Tick().desiredVelocity)); // A fresh stopped pose still stops immediately.
}

static void occupied_hand_is_not_reported_as_missing_geometry()
{
    Fixture f; f.Grab();
    f.frame.hand[0].handAvailable=false;
    f.frame.hand[0].anchorValid=false;
    const Out occupied=f.Tick();
    CHECK(occupied.exited && occupied.releaseReason[0]==ReleaseReason::HandOccupied);
    Fixture g; g.Grab();
    g.frame.hand[0].anchorValid=false;
    CHECK(g.Tick().releaseReason[0]==ReleaseReason::AnchorLost);
}

static void native_transfer_is_explicit_rebased_and_once_only()
{
    Fixture f;
    f.frame.allowed=false; f.frame.hand[0].squeeze=1; f.Tick();
    f.frame.allowed=true; ++f.frame.playerGeneration;
    f.frame.hand[0].transferredPress=10;
    CHECK(!f.Tick().active); // New walk-body generation first resets the old native context.
    CHECK(f.state.consumedTransfer[0]==0);
    const Out adopted=f.Tick();
    CHECK(adopted.entered && adopted.acquiredMask==1 && Zero(adopted.desiredVelocity));
    CHECK(f.state.consumedTransfer[0]==10);
    f.frame.hand[0].trackingPos.y-=0.01f;
    CHECK(f.Tick().desiredVelocity.y>0);
    f.frame.hand[0].anchorValid=false;
    CHECK(f.Tick().exited);
    f.frame.hand[0].anchorValid=true;
    CHECK(!f.Tick().active); // A reused transfer token cannot bypass the require-open latch.

    Fixture invalid;
    invalid.frame.allowed=false; invalid.frame.hand[0].squeeze=1; invalid.Tick();
    invalid.frame.allowed=true; invalid.frame.hand[0].transferredPress=20;
    invalid.frame.hand[0].ledge.top.hit=false;
    CHECK(!invalid.Tick().active && invalid.state.consumedTransfer[0]==20);
    invalid.frame.hand[0].ledge.top.hit=true;
    CHECK(!invalid.Tick().active); // A refused transfer cannot become a later air/reach grab.
    Fixture opened;
    opened.frame.hand[0].transferredPress=30;
    CHECK(!opened.Tick().active); // Even a transfer token cannot grab an open physical hand.
}

static void blocked_hand_stretch_falls_back_without_a_jump()
{
    Fixture f; f.Grab(0); f.Grab(1);
    const Vec3 leftAnchor=f.state.hold[0].anchor,rightAnchor=f.state.hold[1].anchor;
    // A blocked capsule cannot follow the pulling right hand. Its world-space stretch reaches the
    // configured limit while the stationary left hand remains attached to the same physical edge.
    f.frame.hand[1].worldPos=Add(rightAnchor,{0,-f.cfg.maxVerticalStretchM+0.01f,0});
    f.frame.hand[1].trackingPos.y-=0.01f;
    const Out atLimit=f.Tick();
    CHECK(atLimit.heldMask==3 && atLimit.activeHand==1);
    f.frame.hand[1].worldPos.y-=0.02f;
    f.frame.hand[1].trackingPos.y-=0.02f;
    const Out beyond=f.Tick();
    CHECK(beyond.releasedMask==2 && beyond.releaseReason[1]==ReleaseReason::Stretch);
    CHECK(beyond.heldMask==1 && beyond.activeHand==0 && Zero(beyond.desiredVelocity));
    CHECK(Zero(Sub(beyond.anchor[0],leftAnchor)));
    CHECK(Zero(f.Tick().desiredVelocity)); // Removing the obstruction cannot release accumulated motion.
    f.frame.hand[0].worldPos=Add(leftAnchor,{f.cfg.maxStretchM+0.01f,0,0});
    const Out none=f.Tick();
    CHECK(none.exited && none.releaseReason[0]==ReleaseReason::Stretch && Zero(none.desiredVelocity));
}

static void gravity_cleanup_is_not_gated_by_active_input()
{
    const GravityLease staleOrCancelled{100,200,1,true};
    CHECK(GravityRestoreForStep(staleOrCancelled,100,200)==RestoreAction::RestoreOwned);
    CHECK(GravityRestoreForStep(staleOrCancelled,101,201)==RestoreAction::None); // Another actor is never touched.
    CHECK(GravityRestoreForStep(staleOrCancelled,100,201)==RestoreAction::OwnerChanged); // Reused/retired body is not written.
    CHECK(GravityRestoreForStep(staleOrCancelled,100,0)==RestoreAction::OwnerChanged);
    GravityLease cleared=staleOrCancelled; cleared.armed=false;
    CHECK(GravityRestoreForStep(cleared,100,200)==RestoreAction::None);
}
// trace 20261222_2015: the motor steps another walk object while a lease is still armed. The last argument = does the ALREADY stranded
// lease's walk object still own its body (false once the game destroyed it).
static void a_destroyed_stranded_lease_never_blocks_the_next_swap()
{
    const GravityLease none{}, first{100,200,1,true}, second{300,400,1,true};
    CHECK(StrandLease(none,none,300,false)==StrandAction::None);          // Nothing owed.
    CHECK(StrandLease(second,first,300,false)==StrandAction::None);       // Our own object's lease: not stranded, the caller's fault rule.
    CHECK(StrandLease(first,none,300,false)==StrandAction::Move);         // The first swap in the window.
    CHECK(StrandLease(second,first,500,false)==StrandAction::ReplaceGone);// A second swap, the first object is gone.
    CHECK(StrandLease(second,first,500,true)==StrandAction::Fault);       // The first object still owes a live restore: never lost.
}

// trace 20261129_1945 (climbing item 2d): the climb-up's Frame inputs - climbUp + liftVelocity carry a still hand's body, the pull is
// ignored, the Stretch release is suspended; a grip open releases before the lip and is held through once climbUpKeepHolds is set.
static void climbup_lift_moves_a_still_hand()
{
    Fixture f;
    f.Grab();
    f.frame.climbUp = true;
    f.frame.liftVelocity = { 0, 2.5f, 0 };
    Out o{};
    for (int i = 0; i < 15; ++i) o = f.Tick();
    CHECK(o.heldMask == 1 && Near(o.desiredVelocity.y, 2.5f, 0.0001f) && Near(o.desiredVelocity.x, 0) && Near(o.desiredVelocity.z, 0));
    f.frame.liftVelocity = { 0, 9.0f, 0 };   // over maxBodySpeedMps: capped
    o = f.Tick();
    CHECK(Near(o.desiredVelocity.y, f.cfg.maxBodySpeedMps, 0.0001f));
}
static void climbup_ignores_the_pull()
{
    Fixture a, b;
    a.cfg.gapClosePullM = b.cfg.gapClosePullM = 0;
    a.Grab(); b.Grab();
    b.frame.climbUp = true; b.frame.liftVelocity = { 0, 2.0f, 0 };
    a.frame.hand[0].trackingPos.y -= 0.02f; b.frame.hand[0].trackingPos.y -= 0.02f;
    a.frame.hand[0].trackingPos.z += 0.02f; b.frame.hand[0].trackingPos.z += 0.02f;
    const Out oa = a.Tick(), ob = b.Tick();
    CHECK(oa.desiredVelocity.y > 0 && !Near(oa.desiredVelocity.z, 0));   // control: the pull moves the body (up and along z)
    CHECK(Near(ob.desiredVelocity.x, 0) && Near(ob.desiredVelocity.y, 2.0f, 0.0001f) && Near(ob.desiredVelocity.z, 0));
    b.frame.liftVelocity = {};   // no lift velocity: nothing moves, the pull still ignored
    b.frame.hand[0].trackingPos.y -= 0.02f;
    CHECK(Zero(b.Tick().desiredVelocity));
}
static void climbup_suspends_stretch()
{
    Fixture a, b;
    a.Grab(); b.Grab();
    b.frame.climbUp = true; b.frame.liftVelocity = { 0, 2.0f, 0 };
    a.frame.hand[0].worldPos.y += 1.0f; b.frame.hand[0].worldPos.y += 1.0f;
    const Out oa = a.Tick(), ob = b.Tick();
    CHECK(oa.heldMask == 0 && oa.releaseReason[0] == ReleaseReason::Stretch);   // control
    CHECK(ob.heldMask == 1);
}
static void climbup_grip_open_before_and_after_the_lip()
{
    Fixture a, b;
    a.Grab(); b.Grab();
    a.frame.climbUp = b.frame.climbUp = true;
    a.frame.liftVelocity = b.frame.liftVelocity = { 0, 2.0f, 0 };
    CHECK(a.Tick().heldMask == 1 && b.Tick().heldMask == 1);
    b.frame.climbUpKeepHolds = true;   // the feet are over the lip
    a.frame.hand[0].squeeze = b.frame.hand[0].squeeze = 0;
    const Out oa = a.Tick(), ob = b.Tick();
    CHECK(oa.heldMask == 0 && oa.releaseReason[0] == ReleaseReason::GripOpened);   // before the lip: released as today
    CHECK(ob.heldMask == 1 && Near(ob.desiredVelocity.y, 2.0f, 0.0001f));         // over the lip: held, still lifting
    b.frame.climbUpKeepHolds = false;   // the climb-up over: the open grip releases at once
    const Out oc = b.Tick();
    CHECK(oc.heldMask == 0 && oc.releaseReason[0] == ReleaseReason::GripOpened);
}

// trace 20261129_2000 (item 2e; RUN CL29: publishes ~121 / s, physics ~50 / s, the lift delivered 41 %): a lift is a VELOCITY held on every
// physics step; the budget path still spends its distance once.
static void physics_step_holds_the_lift_velocity()
{
    // Control: the CL29 regime through the budget - one publish of v x 8.2 ms, then physics steps of 20 ms: only 8.2 / 20 of v arrives.
    MotionBudget b = MakeMotionBudget({ 0, 4.0f, 0 }, 0.0082f, Config{}.maxTotalBodySpeedMps);
    float moved = 0;
    for (int i = 0; i < 3; ++i) moved += ConsumeMotionBudget(b, 0.020f, Config{}.maxTotalBodySpeedMps).y * 0.020f;
    CHECK(Near(moved, 4.0f * 0.0082f, 0.0001f));   // 32.8 mm over 60 ms = 0.55 m/s
    // The lift: every step applies v, with no refill in between.
    MotionBudget lb = MakeMotionBudget({ 0, 4.0f, 0 }, 0.0082f, Config{}.maxTotalBodySpeedMps);
    moved = 0;
    for (int i = 0; i < 3; ++i) moved += PhysicsStepVelocity(lb, true, { 0, 4.0f, 0 }, 0.020f).y * 0.020f;
    CHECK(Near(moved, 4.0f * 0.060f, 0.0001f));
    CHECK(Zero(lb.remaining));                                                          // the budget is not also spent
    CHECK(Near(PhysicsStepVelocity(lb, true, { 0, 9.0f, 0 }, 0.02f).y, Config{}.maxBodySpeedMps, 0.0001f));   // capped
    CHECK(Zero(PhysicsStepVelocity(lb, true, { 0, 2.0f, 0 }, 0.06f)));                   // dt out of range: nothing
    CHECK(Zero(PhysicsStepVelocity(lb, true, { 0, std::numeric_limits<float>::quiet_NaN(), 0 }, 0.02f)));
    // Not a lift: exactly ConsumeMotionBudget.
    MotionBudget c1 = MakeMotionBudget({ 0, 1.0f, 0 }, 0.01f, Config{}.maxTotalBodySpeedMps), c2 = c1;
    const Vec3 a = PhysicsStepVelocity(c1, false, { 0, 4.0f, 0 }, 0.005f), e = ConsumeMotionBudget(c2, 0.005f, Config{}.maxTotalBodySpeedMps);
    CHECK(Near(a.y, e.y) && Near(c1.remaining.y, c2.remaining.y));
}
// trace 20261201_1900: a NEW pose of the same owner ADDS its displacement onto the unspent budget (poses ~130 / s, physics ~50 / s).
static Vec3 ReplacePerPublish(MotionBudget& b,int owner,uint64_t seq,Vec3 v,float dt)   // the pre-change rule, for the made-to-miss control
{
    if (b.owner==owner && b.poseSequence==seq) return b.remaining;
    b=MakeMotionBudget(v,dt,Config{}.maxTotalBodySpeedMps); b.owner=owner; b.poseSequence=seq; return b.remaining;
}
static float SimulatePull(bool replaced)
{
    // 1 m/s pull straight down = body up 1 m/s, poses every 1/130 s, physics every 1/50 s, 1 s.
    MotionBudget b{};
    const float poseDt=1.0f/130.0f, physDt=0.02f;
    float t=0, nextPhys=physDt, moved=0; uint64_t seq=1;
    for (int k=0;k<130;++k) {
        t+=poseDt;
        if (replaced) ReplacePerPublish(b,0,seq,{0,1.0f,0},poseDt); else PublishMotionBudget(b,0,seq,{0,1.0f,0},poseDt);
        ++seq;
        while (nextPhys<=t+1e-6f) { moved+=ConsumeMotionBudget(b,physDt,Config{}.maxTotalBodySpeedMps).y*physDt; nextPhys+=physDt; }
    }
    return moved;
}
static void pull_budget_accumulates_across_publishes()
{
    // (a) two new poses, nothing consumed between: the sum.
    MotionBudget b{};
    PublishMotionBudget(b,0,1,{0,1.0f,0},0.008f);
    PublishMotionBudget(b,0,2,{0,1.0f,0},0.008f);
    CHECK(Near(b.remaining.y,0.016f,0.000001f));
    PublishMotionBudget(b,0,2,{0,1.0f,0},0.008f);   // a duplicate still adds nothing
    CHECK(Near(b.remaining.y,0.016f,0.000001f));
    // (b) the cap: maxTotalBodySpeedMps x kPendingMaxS.
    for (uint64_t s=3;s<40;++s) PublishMotionBudget(b,0,s,{0,6.0f,0},0.04f);
    CHECK(Near(Length(b.remaining),Config{}.maxTotalBodySpeedMps*kPendingMaxS,0.0001f));
    // (c) the CL37 regime: delivered within 2 % of the 1 m pull (minus the last un-stepped poses).
    const float accumulated=SimulatePull(false), replaced=SimulatePull(true);
    CHECK(accumulated>0.98f*1.0f-0.02f && accumulated<=1.0f+0.0001f);
    CHECK(replaced<0.5f);   // MADE TO MISS: the pre-change rule loses over half - the test tells the two apart
    std::printf("  pull simulation (1 m at 130 poses / s, physics 50 / s): accumulated %.3f m, replaced %.3f m\n",accumulated,replaced);
    // (d) unchanged rules: a stopped pose clears, an owner change rebases, release clears.
    PublishMotionBudget(b,0,50,{},0.008f);
    CHECK(Zero(b.remaining));
    PublishMotionBudget(b,0,51,{0,1.0f,0},0.008f);
    PublishMotionBudget(b,1,52,{0,1.0f,0},0.008f);
    CHECK(Near(b.remaining.y,0.008f,0.000001f));
    PublishMotionBudget(b,0,53,{0,1.0f,0},0.09f);   // a stall MakeMotionBudget refuses: clears, no catch-up
    CHECK(Zero(b.remaining));
    PublishMotionBudget(b,-1,0,{},0.01f);
    CHECK(Zero(b.remaining));
}
static void out_lifting_only_in_the_lift()
{
    Fixture a, b;
    a.Grab(); b.Grab();
    b.frame.climbUp = true; b.frame.liftVelocity = { 0, 2.0f, 0 };
    a.frame.hand[0].trackingPos.y -= 0.01f;
    CHECK(!a.Tick().lifting);
    CHECK(b.Tick().lifting);
}

// trace 20261129_2140 (climbing item 3): a pipe / pole / ladder surface candidate, its hold (no wall), the light-grip slide, the jump
// button and the slide's bottom.
static LedgeCandidate PoleAt(const HandInput& h, Vec3 point)
{
    LedgeCandidate c{};
    c.pole = true; c.poseSequence = h.poseSequence;
    c.front.hit = true; c.front.point = point;
    c.poleOwner = 0x1234; c.poleKind = 1; c.poleYLo = 0; c.poleYHi = 5;
    return c;
}
static void GrabPole(Fixture& f, int hand = 0)
{
    const Vec3 w = f.frame.hand[hand].worldPos;
    f.frame.hand[hand].ledge = PoleAt(f.frame.hand[hand], { w.x, w.y, w.z - 0.1f });
    f.Grab(hand);
}
static void pole_candidate_validates()
{
    Fixture f;
    Vec3 a{};
    HandInput h = f.frame.hand[0];
    h.ledge = PoleAt(h, { h.worldPos.x + 0.2f, h.worldPos.y, h.worldPos.z });
    CHECK(ValidateLedge(h.ledge, h, f.cfg, a) && Near(a.x, h.worldPos.x + 0.2f));
    HandInput g = h; g.ledge.front.point.x = h.worldPos.x + 0.31f; CHECK(!ValidateLedge(g.ledge, g, f.cfg, a));   // past poleReachM 0.30
    g = h; g.ledge.poleOwner = 0; CHECK(!ValidateLedge(g.ledge, g, f.cfg, a));
    g = h; g.ledge.front.hit = false; CHECK(!ValidateLedge(g.ledge, g, f.cfg, a));
    g = h; --g.ledge.poseSequence; CHECK(!ValidateLedge(g.ledge, g, f.cfg, a));
    g = h; g.ledge.front.point.y = std::numeric_limits<float>::quiet_NaN(); CHECK(!ValidateLedge(g.ledge, g, f.cfg, a));
    g = h; g.ledge.front.staticSurface = false; g.ledge.front.objectId = 0; CHECK(ValidateLedge(g.ledge, g, f.cfg, a));   // no static test
    g = h; g.ledge.pole = false; CHECK(!ValidateLedge(g.ledge, g, f.cfg, a));   // as a plain candidate it has no top / static faces
}
static void pole_hold_has_no_wall_or_edge()
{
    Fixture f;
    GrabPole(f);
    CHECK(f.state.hold[0].active && f.state.hold[0].pole && Zero(f.state.hold[0].wallOut) && Zero(f.state.hold[0].edgeDir));
    Fixture g;   // control: a ledge hold keeps its wall
    g.Grab();
    CHECK(g.state.hold[0].active && !g.state.hold[0].pole && Length(g.state.hold[0].wallOut) > 0.5f);
}
static void pole_slide_moves_the_anchor_and_the_body()
{
    Fixture f;
    GrabPole(f);
    const float y0 = f.state.hold[0].anchor.y;
    f.frame.poleSlide = true; f.frame.poleSlideDownM = 0.025f; f.frame.liftVelocity = { 0, -2.5f, 0 };
    const Out o = f.Tick();
    CHECK(o.heldMask == 1 && Near(f.state.hold[0].anchor.y, y0 - 0.025f) && Near(o.anchor[0].y, y0 - 0.025f));
    CHECK(o.lifting && Near(o.desiredVelocity.y, -2.5f, 0.0001f) && Near(o.desiredVelocity.x, 0) && Near(o.desiredVelocity.z, 0));
    f.frame.hand[0].worldPos.y += 1.0f;   // far off the anchor: no Stretch release while sliding
    CHECK(f.Tick().heldMask == 1);
    f.frame.poleSlide = false;            // control: the same separation without the slide releases
    const Out oc = f.Tick();
    CHECK(oc.heldMask == 0 && oc.releaseReason[0] == ReleaseReason::Stretch);
    Fixture g;   // a ledge hold's anchor never slides
    g.Grab();
    const float gy = g.state.hold[0].anchor.y;
    g.frame.poleSlide = true; g.frame.poleSlideDownM = 0.025f;
    g.Tick();
    CHECK(Near(g.state.hold[0].anchor.y, gy));
}
static void pole_jump_and_bottom_release_every_hold()
{
    Fixture f;
    GrabPole(f);
    f.frame.poleJump = true; f.frame.poleJumpVel = { 0, 4.85f, 0 }; f.frame.poleJumpKind = 8;
    Out o = f.Tick();
    CHECK(o.heldMask == 0 && o.exited && o.releaseReason[0] == ReleaseReason::PoleJump);
    CHECK(o.launchValid && o.launchKind == 8 && o.launchHand == 0 && Near(o.launchVel.y, 4.85f));
    f.frame.poleJump = false;
    CHECK(f.Tick().heldMask == 0);   // the grip still closed: no re-grab until it opens
    Fixture two;                     // both hands on: both let go
    GrabPole(two, 0); GrabPole(two, 1);
    two.frame.poleJump = true; two.frame.poleJumpVel = { 3.0f, 4.85f, 0 }; two.frame.poleJumpKind = 9;
    o = two.Tick();
    CHECK(o.heldMask == 0 && o.releasedMask == 3 && o.launchKind == 9 && Near(o.launchVel.x, 3.0f));
    Fixture g;                       // a ledge hold ignores the jump
    g.Grab();
    g.frame.poleJump = true; g.frame.poleJumpVel = { 0, 4.85f, 0 }; g.frame.poleJumpKind = 8;
    o = g.Tick();
    CHECK(o.heldMask == 1 && !o.launchValid);
    Fixture d;                       // the bottom: released, no launch
    GrabPole(d);
    d.frame.poleDrop = true;
    o = d.Tick();
    CHECK(o.heldMask == 0 && o.releaseReason[0] == ReleaseReason::PoleBottom && !o.launchValid);
}

// trace 20261210_1104: the game's falling wind loop (+C8A560) is silenced only while a climbing hand holds, on THAT player's vis.
static void fall_wind_silenced_only_on_a_held_player()
{
    const uintptr_t me = 0x1000, other = 0x2000;
    CHECK(FallWindSilenced(1, me, me));          // left hand holds
    CHECK(FallWindSilenced(2, me, me));          // right hand holds
    CHECK(FallWindSilenced(3, me, me));          // both
    CHECK(!FallWindSilenced(0, me, me));         // no hand: the game's own falling check runs
    CHECK(!FallWindSilenced(4, me, me));         // a bit outside the two controller bits is not a hold
    CHECK(!FallWindSilenced(1, other, me));      // another player's vis (a co-op partner) is never silenced
    CHECK(!FallWindSilenced(1, 0, 0));           // unread player / nothing published
    CHECK(!FallWindSilenced(1, me, 0));
}

// The game's own "not falling" branch (+C8A560 :41-51), field for field and in its order.
static void fall_wind_stop_is_the_games_branch()
{
    int stopped[4] = {}; int n = 0;
    auto stop = [&](int h) { if (n < 4) stopped[n] = h; ++n; };
    FallWindFields f; f.started = 1; f.wind = 7; f.other = 9;
    CHECK(FallWindStop(f, 24, stop) == 2);       // LogicJump (our launch type): both stopped
    CHECK(n == 2 && stopped[0] == 7 && stopped[1] == 9);   // the wind first, then the other - the game's order
    CHECK(f.started == 0 && f.wind == 0 && f.other == 0);
    n = 0; f = FallWindFields{}; f.started = 1; f.wind = 7; f.other = 9;
    CHECK(FallWindStop(f, 4, stop) == 1);        // jump type 4 (Jump_Loop): the game keeps the other sound
    CHECK(n == 1 && stopped[0] == 7);
    CHECK(f.started == 0 && f.wind == 0 && f.other == 9);
    n = 0; f = FallWindFields{}; f.started = 0; f.wind = 0; f.other = 0;
    CHECK(FallWindStop(f, 0, stop) == 0 && n == 0);   // nothing playing: nothing stopped
    n = 0; f = FallWindFields{}; f.started = 1; f.wind = -1; f.other = -5;
    CHECK(FallWindStop(f, 0, stop) == 0 && n == 0);   // the game stops only a handle > 0
    CHECK(f.started == 0 && f.wind == 0 && f.other == -5);   // ...but zeroes the wind handle and keeps an unstopped other
    // deliberate miss: the WRONG expectation (type 4 stopping both) must evaluate false, or these checks prove nothing
    n = 0; f = FallWindFields{}; f.started = 1; f.wind = 7; f.other = 9;
    const bool wrongHolds = FallWindStop(f, 4, stop) == 2;
    CHECK(!wrongHolds);
    CHECK(!FallWindSilenced(1, 0x2000, 0x1000) && FallWindSilenced(1, 0x1000, 0x1000));   // the player test can tell two players apart
}

int main()
{
    fall_wind_silenced_only_on_a_held_player();
    fall_wind_stop_is_the_games_branch();
    pole_candidate_validates();
    pole_hold_has_no_wall_or_edge();
    pole_slide_moves_the_anchor_and_the_body();
    pole_jump_and_bottom_release_every_hold();
    physics_step_holds_the_lift_velocity();
    pull_budget_accumulates_across_publishes();
    out_lifting_only_in_the_lift();
    climbup_lift_moves_a_still_hand();
    climbup_ignores_the_pull();
    climbup_suspends_stretch();
    climbup_grip_open_before_and_after_the_lip();
    ledge_evidence();
    unclaimed_press_cannot_acquire_later();
    native_segment_needs_nearby_static_contact();
    native_wall_out_reaches_the_hold();
    swept_contact_metadata_is_bounded();
    buffered_intent_acquires_later_without_a_snap();
    physical_pull_and_world_anchor();
    gap_closes_during_pull_only();
    edge_direction_travels_with_the_hold();
    swing_out_only_while_the_rise_is_refused();
    stretch_allows_the_swing_and_jump_reports();
    split_cap_and_speed_spike_skip();
    launch_goes_where_the_head_looks();
    launch_history_drops_an_off_direction_sample();
    launch_on_release_after_a_fast_pull();
    handoff_has_no_position_jump();
    bounded_requests_have_no_collision_or_speed_backlog();
    duplicate_and_stale_samples();
    quantized_receipt_time_is_not_motion_time();
    release_to_native_is_a_single_edge();
    forced_resets_require_open();
    losing_one_hand_keeps_the_other();
    physics_budget_is_spent_once();
    tracking_reference_ignores_routine_app_space_changes();
    visual_job_frequency_does_not_change_physical_pull();
    occupied_hand_is_not_reported_as_missing_geometry();
    native_transfer_is_explicit_rebased_and_once_only();
    blocked_hand_stretch_falls_back_without_a_jump();
    gravity_cleanup_is_not_gated_by_active_input();
    a_destroyed_stranded_lease_never_blocks_the_next_swap();
    std::printf("%s: %d checks, %d failures\n",failures?"FAILED":"PASSED",checks,failures);
    return failures ? 1 : 0;
}
