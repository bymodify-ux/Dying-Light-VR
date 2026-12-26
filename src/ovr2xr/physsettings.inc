// The physics system's settings (2026-12-13, the DLX split): the LAYER owns them (its settings rows and file point here) and the
// physics plugin mirrors them every update. ORDER IS THE ABI: append only. PHYS_SET(type, Name, compiled default)
PHYS_SET(bool, PropIndex, true)   // propindex.cpp
PHYS_SET(bool, PhysWorld, true)   // physworld.cpp
PHYS_SET(float, PhysDropDistM, 0.55f)   // physworld.cpp
PHYS_SET(float, PhysHapticScale, 2.0f)   // physworld.cpp
PHYS_SET(bool, PhysPushBodies, true)   // physworld.cpp
PHYS_SET(float, PhysPushScale, 1.0f)   // physworld.cpp
PHYS_SET(bool, PhysGrabProps, true)   // physworld.cpp
PHYS_SET(float, PhysGrabReachM, 0.3f)   // physworld.cpp
PHYS_SET(bool, PhysicalDamage, true)   // physdmg.cpp
PHYS_SET(float, PhysicalDamageScale, 1.0f)   // physdmg.cpp
PHYS_SET(float, PhysicalArmKg, 1.0f)   // physdmg.cpp
PHYS_SET(bool, PropSpikeStick, true)   // physdmg.cpp
PHYS_SET(bool, ImpactDamage, true)   // impact.cpp
PHYS_SET(float, ImpactDamageScale, 0.12f)   // impact.cpp
PHYS_SET(float, ImpactMinJ, 15.0f)   // impact.cpp
PHYS_SET(float, ImpactCap, 1000.0f)   // impact.cpp
PHYS_SET(float, ImpactStaggerMomentum, 40.0f)   // impact.cpp
PHYS_SET(float, ImpactKnockMomentum, 120.0f)   // impact.cpp
PHYS_SET(float, ImpactSlamDvMps, 3.0f)   // impact.cpp
PHYS_SET(bool, HeavyProps, true)   // heavyprop.cpp
PHYS_SET(bool, HeavyUnfix, true)   // heavyprop.cpp
PHYS_SET(float, HeavyLightMaxKg, 15.0f)   // heavyprop.cpp
PHYS_SET(float, HeavyHandForceN, 420.0f)   // heavyprop.cpp
PHYS_SET(float, HeavyGripReachM, 0.15f)   // heavyprop.cpp
PHYS_SET(bool, HeavyRoll, true)   // heavyprop.cpp
PHYS_SET(float, HeavyRollResistance, 0.035f)   // heavyprop.cpp
PHYS_SET(float, HeavyImpactMinMps, 1.2f)   // heavyprop.cpp
PHYS_SET(bool, HeavyRollThrough, true)   // heavyprop.cpp
PHYS_SET(bool, HeavyKick, true)   // heavyprop.cpp
PHYS_SET(float, HeavyWakeMomentum, 4.0f)   // heavyprop.cpp
PHYS_SET(bool, HeavyBlasts, true)   // heavyprop.cpp
PHYS_SET(bool, WeaponBodies, true)   // heavyprop.cpp
PHYS_SET(float, WeaponStrikeScale, 1.0f)   // heavyprop.cpp
PHYS_SET(float, WeaponPressN, 0.0f)   // heavyprop.cpp
PHYS_SET(bool, PropRealMass, true)   // propindex.cpp (test 29: the real weight written into the engine body)
PHYS_SET(bool, PhysJointSpike, false)   // physjoint.cpp (2026-12-14, J0: real ODE joints through IPhysics slots 23-30)
PHYS_SET(bool, PhysBodyMap, true)   // physbody.cpp (2026-12-14, B1: the [BODYMAP] probe - mesh / bone / ragdoll / hitbox offsets, log only; ON for test 36, plan 8.3)
PHYS_SET(bool, PhysAttach, true)   // physattach.cpp (2026-12-14, B2: the grab's point on the skin box, published for the hand pin)
PHYS_SET(bool, PhysTipModel, true)   // physattach.cpp (2026-12-14, S1: a held blade lodges by the tip model)
PHYS_SET(float, TipDamageScale, 1.0f)   // physattach.cpp (2026-12-14, S1: the little damage a tip that goes in deals)
PHYS_SET(bool, PlayerTipHurt, true)   // physattach.cpp (2026-12-14, S3: a hand driven into a sharp point too fast is hurt)
PHYS_SET(float, PlayerTipDamageScale, 1.0f)   // physattach.cpp (2026-12-14, S3: x the damage a tip deals the player)
PHYS_SET(bool, PhysBodyDrag, true)   // physattach.cpp (2026-12-14, B4: the hand drags the whole ragdoll; bodygrab's spring stands down)
PHYS_SET(float, BodyDragMaxN, 700.0f)   // physattach.cpp (2026-12-14, B4: the player's pull at most, N)
PHYS_SET(float, BodyDragHz, 3.0f)   // physattach.cpp (2026-12-14, B4: the drive's natural frequency)
PHYS_SET(bool, PhysSpikeProbe, true)   // physspike.cpp (2026-12-14, S4 groundwork: [SPIKES] the game's Spikes fields and the kills by them, log only)
PHYS_SET(bool, SpikeAttachAi, false)   // physspike.cpp (2026-12-14, S4 TEST: the game's own m_AttachAi ON for nearby spikes)
PHYS_SET(bool, PhysLiveProbe, true)   // physlive.cpp (2026-12-14, B5a: [LIVE] what drives a living AI's body near the hands, log only)
PHYS_SET(bool, PropAnchorSpiked, true)   // propguard.cpp (2026-12-15, F1: a prop with the game's Spikes inside it is part of the level - never moved)
PHYS_SET(bool, PropLiftGuard, true)   // propguard.cpp (2026-12-15, F1: a prop that rises by itself is held down, the third time put to rest; [LIFT])
PHYS_SET(bool, PropStab, true)   // propstab.cpp (2026-12-15, P1: a held point or edge driven into a prop stays in it)
PHYS_SET(bool, PropLever, true)   // propstab.cpp (2026-12-15, P2: the lodged weapon pulls and turns the prop)
PHYS_SET(float, PropLeverTorqueMax, 120.0f)   // propstab.cpp (2026-12-15, P2: the lever's torque at most, Nm, one hand)
PHYS_SET(bool, PropStabLeave, true)   // propstab.cpp / stabstick.cpp (2026-12-15, P3: a weapon let go while lodged stays in the prop)
PHYS_SET(bool, PhysRebarProbe, true)   // physrebar.cpp (2026-12-15, R0: [REBAR] each spiked prop near the player and its rebar, log only)
PHYS_SET(bool, PropSpikedLoose, false)   // physrebar.cpp (2026-12-15, R1: a spiked prop moves and takes its rebar along; OFF until proven in the headset)
PHYS_SET(bool, WeaponBodyContact, true)   // weaponbody.cpp (2026-12-15, W1: the weapon in a hand stops on a body)
PHYS_SET(bool, PropSafeHands, true)   // physhold.cpp (2026-12-15, G1: a held prop passes through the player; a closing hand does not strike; holds are on the surface)
PHYS_SET(bool, PropHoldJoint, true)   // physhold.cpp (2026-12-15, G2: every prop is held by our joint in the engine's solver; off = the two old holds)
PHYS_SET(float, PropHoldTorqueNm, 25.0f)   // physhold.cpp (2026-12-15, G2: what one wrist can turn, Nm)
PHYS_SET(bool, PlayerBodySolid, true)   // playerbody.cpp (2026-12-15, H1: a held prop rests against the player's own body; loose ones are turned back softly)
PHYS_SET(bool, PropLimbReal, true)   // playerbody.cpp (2026-12-16, section 8: a taken limb has its real weight and is held and hits only where it is drawn)
PHYS_SET(bool, PropPalmLay, true)   // physhold.cpp (2026-12-16, G3: the palm and fingers lie on what they hold, where they hold it; a prop set down slowly stays)
PHYS_SET(bool, PropOpenReal, true)   // propopen.cpp (2026-12-16, G4: a loose bucket, bin or box is open: things go in and stay in)
PHYS_SET(bool, PropBigPush, true)   // heavyprop.cpp (2026-12-16, G5: a blast, a run and two palms move a crate no hand can lift; [PUSH])
PHYS_SET(bool, PropKick, true)   // propkick.cpp (2026-12-16, K1: the kick, the dropkick and the slide hit props, items, live charges and bodies on the ground; [KICK])
PHYS_SET(bool, WeaponFlight, true)   // weaponflight.cpp (2026-12-16, F2: what is thrown or kicked hits with its energy and the x-ray, sticks or comes off; [FLIGHT])
PHYS_SET(bool, PropCalmHold, true)   // physhold.cpp (2026-12-16, K2: two hands on a prop hold their places; one turn about the line between them; no tremble; [PROP-HOLD])
PHYS_SET(bool, PlayerBackstop, true)   // playerbody.cpp (2026-12-16, K3: the player's body pushes a held prop off in the solver and what is loose out to the skin; [PBODY])
PHYS_SET(bool, KickMagnet, true)   // propkick.cpp (2026-12-16, N1: a kick takes what is near the feet, also what still falls; [KICK])
PHYS_SET(bool, PropShapeFit, true)   // propopen.cpp (2026-12-16, N2: hands, weapons, the palm, the body and the solver all use the shape that is drawn; a held gun goes into a bucket; [HEAVY] [OPEN])
PHYS_SET(bool, PropOverHead, true)   // headwear.cpp (2026-12-16, N3: a bucket goes over a head, a tyre onto the shoulders, a zombie's and the player's; [HEAD])
PHYS_SET(bool, RagdollShoveCap, true)   // physworld.cpp (2026-12-16, K5: no shove of ours moves a part of a ragdoll faster than 15 m/s; [PHYS] [PBODY])
PHYS_SET(bool, PropImpale, true)   // impale.cpp (2026-12-16, R2: a loose prop or a dead body driven onto a rebar point stays on it; [IMPALE])
PHYS_SET(bool, PropImpaleLiving, true)   // impale.cpp (2026-12-16, R3: the points of a barrel the player set moving run into the living; needs prop_spiked_loose; [IMPALE])
PHYS_SET(bool, RebarPull, true)   // barpull.cpp (2026-12-16, R4: two hands pull a rebar out of its barrel, it becomes the game's rebar weapon; [REBAR-PULL])
PHYS_SET(bool, PropCart, true)   // cart.cpp (2026-12-16, R5: a loose shopping cart rolls on its wheels and carries its load; [CART])
PHYS_SET(bool, GunBash, true)   // weaponbody.cpp (2026-12-16, M5: a held gun's body shoves and staggers as the bare hand does, no shot; [BASH])
PHYS_SET(bool, GunClub, true)   // weaponbody.cpp (2026-12-16, W4: a swung gun does blunt damage by its weight and where it is held; under 3 m/s it shoves as before; [CLUB])
PHYS_SET(bool, WeaponOwnBody, true)   // weaponbody.cpp (2026-12-16, W4: a held weapon rests on the player's own body, not on the way to a holster; [WBODY])
PHYS_SET(bool, PropBoxLimit, true)   // propopen.cpp (2026-12-17, test 53: 240 boxes on running props at most, far and resting ones go back to their plain shape; [OPEN])
PHYS_SET(bool, BatMagnet, true)   // fistswap.cpp LiveTick (2026-12-17: a swung bat, axe or shovel sends a tossed grenade at the enemies, as the kick does; [BAT])
PHYS_SET(bool, KickWakeFrozen, true)   // propkick.cpp (2026-12-18, local test 4 K1: a frozen throwable or weapon is woken before a kick sends it, and given its speed again if it has not moved; [KICK])
PHYS_SET(bool, HitCamProbe, true)   // playerbody.cpp (2026-12-18, local test 4 S1: log only - what a hit reaction does to the feet, the eye and the body yaw, one line a reaction; [HITCAM])
PHYS_SET(bool, BlindProbe, true)   // headwear.cpp (2026-12-18, B1: log only - who asks a bucketed zombie's "is the player hidden" question, every 2 s while a bucket is on; [BLIND])
PHYS_SET(bool, PropSwapCalm, true)   // propopen.cpp (2026-12-18, test 5 H1: no fitted boxes into a neighbour deeper than the plain shape stood; 1 s after a swap a prop nothing of the player's touched is held to 1 m/s sideways and up; [OPEN])
PHYS_SET(bool, KickWindow, true)   // propkick.cpp (2026-12-18, test 5 K2: a throwable or weapon let go of without a throw is THE kick target for 2 s within 2.5 m of the feet and below the knees; [KICK] WINDOW)
PHYS_SET(bool, PileGuard, true)   // propopen.cpp (2026-12-18, test 6 H2: frozen props standing 50 mm or more in each other are a pile; a member woken by nothing of the player's is put back where it was placed; a buried prop is put back; [PILE])
PHYS_SET(bool, PropStabLevelProbe, true)   // propstab.cpp (2026-12-18, W1 probe, LOG ONLY: a sharp tip moving in with no prop near - the level's mesh and surface id within 12 cm; READY / RAN lines; [PROPSTAB] LEVEL)
PHYS_SET(bool, PropStackLoose, true)   // propindex.cpp (2026-12-21, test 15 BK1: a static that stood on a block the hand took and has no support left becomes a prop too, 12 at most; off = judged and logged only; [PROPS] STACK)
