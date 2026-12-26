# B0 - The body physics study: research (PHYSICS, 2026-12-14)

Plan: docs/plans/2026-12-14-physics-joints-holds-skeletons.md section 6. No game code in this phase.
Binaries read (read-only, nothing copied into the repo): gamedll_x64_rwdi.dll (31,792,192 bytes) and engine_x64_rwdi.dll
(11,396,160 bytes), both 2026-11-29. Every gamedll address below is an RVA (+X = image base + X), found statically with
capstone + RTTI. "STATIC" = read from the code, not yet seen running. "UNVERIFIED" = a guess at meaning.

## 0. The answer in ten lines (for MAIN)

1. A stuck arrow / bolt is a **DroppedItem**: the same world item you pick up off the floor. When it hits, the game parents it to the
   zombie's **mesh element** (a bone of the render skeleton) with the engine export `IModelObject::AttachChildToMeshElement`.
2. Per arrow it stores four things: **owner AI, element index, hit point in that element's local frame, shot direction in that
   element's local frame** (`PointWorldToLocal` / `VectorWorldToLocal`). There is no depth number. Depth comes from where the
   arrow mesh's `Pierce` marker sits on the arrow model.
3. The arrow follows the animation **and** the ragdoll because a ragdoll drives the same mesh elements. Nothing physical holds it:
   no joint and no geom.
4. The X pickup is the normal item pickup. Each arrow is its own DroppedItem, so each one is a separate pickup target ("zones"). On
   pickup the item flies to the player's `R_Hand` element.
5. Every engine call this uses is an **exported, named** engine function (§2.4). We can record a hand / blade / finger contact
   exactly the way an arrow does, with no gamedll addresses at all.
6. **Recommendation for B2:** our own bone-local record (element + local point + local direction + depth) built with the same
   exports, not the game's DroppedItem path. Calling `AttachChildToMeshElement` with a real object (a left-in blade) is kept for J2.
7. **B3:** walk the AI's children (`IControlObject::GetChildren`), keep the DroppedItems, read each one's
   `GetParentMeshElement` and world position, and pull the one nearest the grip. Only the "take it into inventory" call still needs
   finding (one more RE step, listed in §5).
8. The web agrees on one shape for the hand (HIGGS, Boneworks-style rigs, B&S, S&S): **a constraint with motors and a force cap
   between a hand body and the grabbed body, at a stored local grab point.** Not a teleport, and not a per-body spring. ODE's
   own manual warns about our exact problem: a light hand on a heavy ragdoll (§3.5).
9. **B4 plan:** a Ball joint (J0's factory) at the B2 point, between a hand body and the grabbed ragdoll body. Add an AMotor for
   rotation, with motor FMax as the strength limit. The breakable-joint patch (J0) is the "let go if pulled too hard" rule.
10. **B1** can measure all four layers through exports: element world matrix and extents (bones / skin), ragdoll bodies
    (bodygrab bridge), hitboxes (bodygrab walk). It needs no new engine RE.

## 1. The game's stuck arrows - reverse engineered (STATIC)

### 1.1 What the flying arrow is
- `ArrowBulletVis`, `BoltBulletVis`, `Arrow*BulletVis` and `Bolt*BulletVis` (bases `ComplexBulletVis` -> `IBulletVis`) are only the
  visual of the projectile in flight. Their 8 vtable slots just forward to sub-visuals. The constructor +71F810 builds a
  `MeshBulletVis` (weapon_arrow_a..d.msh) and a `FxBulletVis` (the trail .fx). They play no part in sticking.

### 1.2 The hit -> stick path
- **DroppedItem hit handler +6E9550** (called from +6E4A98; that is the item's own contact processing, so the projectile that
  sticks is a DroppedItem):
  - It reads the hit from a damage info (`SDamageInfoDi` vtable) and the hit mesh element.
  - It snaps the element to a canonical one: `GetBoneIDFromMeshElem` -> `GetMeshElemFromBoneID`. This is why arrows land on
    "zones" (UNVERIFIED: the exact bone-ID table).
  - It asks the target two questions: is it alive / valid (target vfunc +0x6C8 / +0x6D8), and will it accept this item (target
    vfunc +0x920 with the item's description from item vfunc +0x618).
  - It calls **the AI's vtable slot 290** (HumanAI +5FCC80, the same slot in Scout / Spike / RewardingScout) with (item, element,
    &point, &dir, ...).
  - Then it stores in the DroppedItem:

    | Offset | Field |
    |---|---|
    | +0x5D0 | owner handle |
    | +0x6E0 | element index |
    | +0x6E8 | `PointWorldToLocal(element, hitPoint)` |
    | +0x6F4 | `VectorWorldToLocal(element, shotDir)` |

- **The stick itself, +ECF2E0** (slot 290 -> +5FCC80 -> here). Arguments: rcx = AI, rdx = item, r8d = element, r9 = point,
  stack = direction and a second point.
  1. It returns false if element = -1. The item must be exactly class `DroppedItem` (CRTTI at +1C627D0, registered with the name
     "DroppedItem" by +1D370), and the AI must accept it.
  2. It takes the element's local extents centre and converts it to world space with `GetElementWorldMatrix`.
  3. It calls `GetBoneIDFromMeshElem(element)`. For bone IDs 1-4 with a non-zero point it uses **the real hit point**. For every
     other bone it uses **the element's extents centre** (UNVERIFIED which bones 1-4 are; likely head / neck / torso).
  4. On the arrow model it finds the element `Pierce`, or `DTrailStart1` if that is missing.
  5. It builds a frame from the shot direction and the arrow's left vector (+1131450). It multiplies that by the inverse of the
     Pierce element's local matrix, so **the arrow's Pierce marker lands on the point, pointing along the shot**.
     `SetWorldXform`.
  6. It calls `PhysicsBind()->vfunc +0x100` on the arrow (UNVERIFIED: turns its physics off or renames it), then
     AI `+0x1A0(item, true)`, then **`AttachChildToMeshElement(AI, item, element, true)`**.
- **Re-attach +6E4250** (DroppedItem vtable slot 136, the replicated state). If the replicated element changes and the owner is
  known, it rebuilds the world point and direction from the stored local ones (`PointLocalToWorld` / `VectorLocalToWorld`). Then
  it calls slot 290 again; failing that, it falls back to AI `+0x1A0` + `AttachChildToMeshElement`. So **the local record alone is
  enough to rebuild the stick**: that is the B2 record.

### 1.3 Pickup (the X button)
- DroppedItem's frame update (+6E58D0) flies the item to the player's `R_Hand` element (`GetElementID("R_Hand")` ->
  `GetElementWorldPos`, then `FromUpForwardPos` each frame) before it goes into the inventory.
- Each stuck arrow is a separate DroppedItem child of the AI, so the pickup prompt picks whichever one you look at. UNVERIFIED:
  whether the focus test is a ray against the item's extents or distance to its position. Nothing per-zone is stored except the
  element.

### 1.4 Other attach classes (not the arrow path)
- `IAttachableItemOwner` (HumanAI subobject +0xF68; also PlayerDI / Monkey) and `AttachableItem` (+ AttachableItem.scr, AI
  fields `m_AttachableItem1..4Name/Probability`, replicated `m_LastReplAttachableDmgInfo.pos/dir/slot/num`): items worn by AIs
  that hits can knock off (helmets, plates). This is a sibling system, not the arrows.
- `IAttachableObject` is implemented by PhysicsObject, ChunkObject, JointPhysicsObject and HeavyThrowableObject: physics props
  that can hang off something.
- `AttachedPhysicGeom` (CRTTINative, registered at +9180): a geom on a parent body. Not used by the arrow path; for B4 / J2 later.

## 2. What this means for us

### 2.1 Why arrows "line up" and our hand does not
The arrow never meets the ragdoll or the hitboxes. It is a child of a **render-skeleton element**, placed by a **marker on its own
mesh**. Our hand pin works on **ragdoll bodies** (bodygrab: body COM + spring), which is a different layer (§6.2 layer 3, not
layers 1-2). B1 measures how far apart the layers are. The arrow shows that the element frame is the right one to store a contact
in.

### 2.2 What an arrow stores vs what we need

| Arrow (game) | Hand grab (B2/B4) | Stuck blade (J2) | Finger (5.5) |
|---|---|---|---|
| owner AI | owner AI | owner AI | owner AI |
| mesh element | element nearest the grip | element hit | element touched |
| local point (Pierce marker) | local point on the skin | local tip point | local contact point |
| local direction (shot) | local grip normal / palm dir | local blade axis | local surface normal |
| depth = Pierce marker offset | 0 (stop at skin) | from the blade's stab depth | 0 |

### 2.3 Can we call the game's attach with our own item?
- **Slot 290 / +ECF2E0: no, not for hands.** It requires a real `DroppedItem` and the AI's "can attach this item" check, and it
  moves the object.
- **`AttachChildToMeshElement` (export): yes, for real objects.** A blade left in a zombie (J2) can be parented exactly like an
  arrow. Detach with `DetachFromParent` / `DetachChild`.
- **Hands and fingers are not objects to attach.** They read the record each frame: `PointLocalToWorld(element, localPt)` gives
  the exact skin point, wherever the animation or ragdoll put the bone.

### 2.4 The engine exports involved (all named; nothing to sig-scan)
- `IModelObject`:
  - `AttachChildToMeshElement` (+143DE0)
  - `PointWorldToLocal` (+144380) / `PointLocalToWorld` (+1442A0)
  - `VectorWorldToLocal` / `VectorLocalToWorld`
  - `GetElementWorldMatrix` (+142E90)
  - `GetElementExtentsLocal` (+1424F0) / `GetElementExtentsInWorld` (+1423A0)
  - `GetBoneIDFromMeshElem` (+143D20) / `GetMeshElemFromBoneID` (+143DC0)
  - `GetElementID` / `GetElementNameCStr` / `GetElementParent`
- `IControlObject`:
  - `GetChildren` (+13E970)
  - `GetParentMeshElement` (+13E940)
  - `DetachChild` / `DetachFromParent`
  - `SetWorldXform`
  - `GetExtentsInWorld`

J5 rule: these go in one adapter file (physbody.cpp), and its logic header stays engine-free.

## 3. The web study (all read 2026-12-14; ideas only, no code taken)

### 3.1 HIGGS (Skyrim VR) - GPL-3.0, so ideas only
- **Licence:** GPL-3.0 ([LICENSE](https://raw.githubusercontent.com/adamhynek/higgs/master/LICENSE),
  [repo](https://github.com/adamhynek/higgs)). Nothing from it may be copied into our code.
- **Grab:**
  - The grab is a custom constraint with six position motors: three angular and three linear. Each has a tau, a max force, a
    recovery velocity and a damping from config. The max force is scaled by frame rate.
    ([constraint.cpp](https://raw.githubusercontent.com/adamhynek/higgs/master/src/constraint.cpp))
  - The release notes say the physical grab was re-implemented "with physics constraints and motors", and that this grab is used
    for NPCs and ragdolls ([search result](https://github.com/ArthurHub/higgs)).
  - Mass and inertia ratios of held objects are clamped (`grabbedObjectMaxInertiaRatio`), and the grab forces fade in
    ([hand.cpp](https://raw.githubusercontent.com/adamhynek/higgs/master/src/hand.cpp)). UNVERIFIED: read through a summary.
- **Collision filtering:**
  - The hands are keyframed bodies on their own collision layer, in the player's collision group.
  - A contact listener cancels contacts between a held body and the player.
    ([hand.cpp](https://raw.githubusercontent.com/adamhynek/higgs/master/src/hand.cpp),
    [physics.cpp](https://raw.githubusercontent.com/adamhynek/higgs/master/src/physics.cpp))
- **Grab point:**
  - It is the closest point on the body to the palm (a sphere-cast closest-point query), stored relative to the centre of mass
    ([hand.cpp](https://raw.githubusercontent.com/adamhynek/higgs/master/src/hand.cpp)).
  - On skinned bodies it picks the nearest bone by triangle weights. UNVERIFIED: from the summary part.
- Our copy in `Mods/` remains reference-only.

### 3.2 PLANCK (Skyrim VR)
- **Active ragdolls:** NPC ragdolls are physically present all the time, driven toward the animation pose
  ([Nexus 66025](https://www.nexusmods.com/skyrimspecialedition/mods/66025)). A user's config shows active ragdolls only within
  10-30 m (`activeRagdollStartDistance`), from a [Reddit release thread](https://reddit.rtrace.io/r/skyrimvr/comments/u0cvou/release_planck_physical_animation_and_character).
  UNVERIFIED: forum post.
- **Hits:** they are physical. The weapon has to touch the ragdoll, and the NPC flinches through impulses, not an animation (same
  thread; [80.lv](https://80.lv/articles/skyrim-vr-ragdoll-physics-mod-released)).
- **For us:** the J4 answer (partial-arm ragdolls on living AIs) is the Dying Light way to the same thing. Full active ragdolls are
  a later step.

### 3.3 Blade & Sorcery (pierce / stuck weapons) - unofficial community SDK docs, 2022, marked outdated
- **Damagers:** each has a type (Pierce / Slash / Blunt), a direction (Forward / All), a Penetration Length, a Penetration Depth
  ("for a dagger, ends at the handle"), and "Penetration Exit on Max Depth" (the weapon detaches at full depth)
  ([Damager](https://kaidevvy.github.io/BasSDK/Components/ThunderRoad/Damager.html)).
- **Limits:** several pierce damagers close together are "not supported" ([Items and Weapons](https://kaidevvy.github.io/BasSDK/Modding/SDK/Unity%20SDK/The-SDK-Items-and-Weapons.html)).
- **Not covered by these docs:** how the stuck blade is held in the body, and pull-out.
- **For us:** a blade needs **a tip point, an axis, and a max depth** in its data (tools/weaponphys rows), the same as the arrow's
  Pierce marker.

### 3.4 Saints & Sinners (stab / pull-out)
- The Epic tech blog
  ([link](https://www.unrealengine.com/tech-blog/skydance-interactive-shows-how-it-injected-vr-physicality-and-melee-combat-in-the-walking-dead-saints-sinners))
  returned 403 to the fetcher. The points below come from search snippets only, so they are UNVERIFIED until read in full.
- **Stab:**
  - A large trigger at the tip; the stab starts on enough speed along the surface normal.
  - The hand's motion along the stab axis drives the blade deeper, up to a max depth.
  - Full damage only arrives at full depth.
  - Pull-out has its own response curve, and the weapon must be yanked with enough force.
- **Design:** a half-second delay on pulling out felt unfair and was dropped
  ([Game Developer](https://gamedeveloper.com/design/designing-around-panic-in-i-the-walking-dead-saints-sinners-i-)).
- **For us:** J2 / B3 should use a force threshold, not a timer.

### 3.5 ODE (our engine's physics; the 0.5 user guide matches the era)
Source: [ODE 0.5 user guide](https://ode.org/ode-0.5-userguide.html).
- **ERP / CFM** (3.7-3.8):
  - ERP 0.1-0.8 is recommended; the default is 0.2. CFM defaults to 1e-5 in single precision.
  - To turn a spring (kp, kd) with step h into ERP / CFM: `ERP = h*kp / (h*kp + kd)` and `CFM = 1 / (h*kp + kd)`.
  - This is how to make **a soft Ball joint that acts like a tuned spring, but is solved implicitly and stays stable**. It is the
    fix for our trailing explicit spring.
- **Joint feedback** (7.2): f1 / t1 / f2 / t2 are filled during each step. This matches J0's +0x68 read.
- **Motors** (7.5): `dParamFMax` caps only the motor, never the joint itself (the joint always holds) [summary + ode-users
  [thread](https://groups.google.com/g/ode-users/c/H7_G7ISvHIY)]. So **a hand strength limit needs one of two things:**
  - a motor-driven joint (AMotor / LMotor with FMax), or
  - the J0 breakable patch (let go above N newtons).
- **AMotor** (7.3.8): user mode or Euler mode. The middle Euler angle must stay within +-pi/2.
- **Fixed joint:** "almost never a good idea except when debugging" (7.3.6). A Ball joint plus an AMotor is the better hold
  (UNVERIFIED: read through a summary).
- **Stability** (11, 12):
  - "Joints that connect large and small masses together will have a harder time keeping their error low."
  - Keep masses and lengths around 1.
  - Avoid a joint and a contact between the same two bodies.
  - QuickStep iterations default to 20.
  - All of this is our **0.5 kg hand on a 90 kg ragdoll** problem.
  - Fixes: give the hand body a realistic arm mass (several kg) while the hand holds, soften the joint with CFM, and turn off
    hand-vs-held-body contacts (HIGGS does the same).
- **Collision bits** (10.5.1): category and collide bits, tested as `(cat1 & col2) || (cat2 & col1)`. They are only used by space
  collision. UNVERIFIED: from the summary part.
- **Auto-disable** (6.5): a disabled body joined to an enabled one wakes on the next step. J0 saw Attach wake the bodies.

### 3.6 Boneworks / Bonelab, Half-Life: Alyx, Cyberpunk VR, active ragdolls
- **Boneworks:** a fully simulated body, with IK driven from the head and hands. The developers credit its robustness to the
  "equal and opposite reaction" rule
  ([Game Developer](https://gamedeveloper.com/design/how-classical-game-mechanics-and-physics-converge-in-vr-hit-i-boneworks-i-),
  [UploadVR](https://uploadvr.com/boneworks-body-vr-game-mechanic)).
  - No public source gives its joint force limits.
  - Hurricane VR, a third-party Unity rig, documents PD-driven hands on joints
    ([docs](https://cloudwalker2020.github.io/HurricaneVR-Docs/manual/rig/pdstrength.html)).
- **Half-Life: Alyx:** no public talk on the hand physics was found. It has per-finger tracking and gesture recognition
  ([Engadget](https://www.engadget.com/2020-03-31-half-life-alyx-valve-interview-vr.html)) and "selection" highlighting
  ([Road to VR](https://www.roadtovr.com/these-details-make-half-life-alyx-unlike-any-other-vr-game-inside-xr-design/)).
  Gap: nothing found on finger-contact posing.
- **Cyberpunk VR:**
  - The open-source CyberpunkVR Port has tracked hands and a full-body avatar
    ([GitHub](https://github.com/dariulone/cyberpunk-vr-port)).
  - It also has "physical hands" ([mixed-news](https://mixed-news.com/en/cyberpunk-2077-vr-mod-physics-hands-motorcycle-steering/)).
  - No source confirms per-finger collision. Jay's description stays the spec for 5.5.
- **Active ragdolls:**
  - A PD drive per joint: torque = kp * angle error - kd * angular velocity. Gravity must be compensated, or the limbs sag
    ([SAPIEN](https://sapien.ucsd.edu/docs/2.0/tutorial/robotics/pid.html)).
  - Per-bone strength blends from animation (1) to physics (0), as PuppetMaster does
    ([Unity forum](https://discussions.unity.com/t/how-do-i-make-an-active-ragdoll-system-that-isnt-super-floppy-but-instead-similar-to-the-euphoria-physics-engine/1721589)).
    UNVERIFIED: forum post.
  - Wobbledoll blends back to kinematic once things settle ([80.lv](https://80.lv/articles/wobbledoll-developing-an-advanced-full-body-ragdoll-system/)).
  - In ODE this maps to AMotor + FMax per joint (J4 Q2: the engine's ragdoll behaviours already set stiffness curves on ragdolls).

## 4. Recommendation (per phase)

- **B1 `[BODYMAP]`** (log only, switch `physics_bodymap`, default off). Once per AI type, dead and alive, for each J3 bone:
  1. the element's world matrix and extents (`GetElementExtentsInWorld`, standing in for the skin around that bone; layers 1-2);
  2. the ragdoll body position and size (bodygrab bridge; layer 3);
  3. each hitbox centre and radius (BodyGrabRagdollHitboxes; layer 4).

  Log everything in the AI's frame, and name any pair more than 3 cm apart. Engine-free maths goes in `bodymap_logic.h`, with
  unit tests.
- **B2 attach at the hit.** A `BodyContact` record: {AI, element, local point, local normal / direction, depth, purpose}.
  - It is made at grab or stab time with `PointWorldToLocal` / `VectorWorldToLocal`.
  - It is read back each frame with `PointLocalToWorld`.
  - The grab point is the skin point: the element extents surface along the palm ray, the same as HIGGS's closest point. It is
    not the body COM.
  - The hand pin (body_grab_hand_on_mesh) reads it. Log line: `[BODYATTACH]`.
  - It needs one small bridge from MAIN: the grabbed hitbox -> mesh element (or we compute the nearest element from the grab
    point).
- **B3 pull arrows by hand.**
  - Find the arrows: `GetChildren(AI)` -> DroppedItems -> world positions.
  - The nearest one within ~8 cm of the closed grip is the candidate.
  - Pull it out when the grip moves away along the arrow's own axis faster than a threshold. No timer (S&S).
  - Run the game's own pickup on that DroppedItem (the RE in §5) so counts stay right. Log line: `[ARROWPULL]`.
- **B4 hand-to-body joint.**
  - A Ball joint (J0 factory, slot 24) between a hand body and the ragdoll body that owns the B2 element, anchored at the B2
    world point.
  - Softness from ERP / CFM computed with the formula in §3.5, from a chosen kp / kd.
  - An AMotor (slot 30) for twist, with FMax as the hand strength.
  - The breakable patch (J0) as the let-go force.
  - No hand-vs-held-body contacts.
  - This replaces the trailing spring; the whole ragdoll then follows through its own joints, so there is no per-body cap.
  - Needs: a hand body (5.3; for B4 a small keyframed or kinematic body we create). Its mass is a setting (start at 3 kg, an arm),
    for the ODE mass-ratio rule.
- **J2 stuck blades.**
  - Stab: weaponphys rows give tip point, axis and max depth (B&S style).
  - While embedded: a Slider joint (slot 26) along the blade axis with friction (motor FMax) and a stop at max depth; pull-out
    when the joint force goes over a threshold.
  - A blade left behind is parented like an arrow (`AttachChildToMeshElement`).

## 5. Open RE for the next phases (not blocking B1)
1. The DroppedItem "pick up into inventory" call: the X interaction's action on a DroppedItem. Start from DroppedItem's vtable
   (slot 136 = replication, +6E58D0 = fly-to-hand update) and from `HudItemPickup`. Needed for B3.
2. Bone IDs 1-4 in +ECF2E0 (which bones get the real hit point vs the element centre). Check with `GetMeshElemFromBoneID` in
   B1's log.
3. What target vfunc +0x920 accepts (whether an AI can refuse a stuck item, e.g. a cap on arrows per AI).
4. `AttachedPhysicGeom`: whether a geom can be hung on a ragdoll body (for a held blade's collision inside the body, J2).

## 6. Tip research (plan 7.5, added with B2 + S1) - all read 2026-12-14; ideas only, no code taken

**Blade & Sorcery's pierce damager** (community SDK docs, unofficial): a pierce damager uses only a *penetration depth* along its
forward axis (length 0), and the depth is the furthest the blade may go in (a dagger's depth ends at its handle). Axes combine a slash and
a pierce damager, the axe's depth measured from the edge.
<https://kaidevvy.github.io/BasSDK/Components/ThunderRoad/Damager.html>, <https://warpfrog.notion.site/Damager-2a6186354b864dc0aafb3653be9d0c8e>
-> our `tip::Tip` keeps exactly that: an axis, a max depth per tip, and the edge flag (a wider angle allowance).

**Saints & Sinners** (Skydance's own Unreal tech blog, 2020): an enlarged volume at the blade tip starts a stab only when the tip meets a
stabbable surface with enough speed INTO it; then the hand's movement along the stab direction drives the depth, and going in and out
follow authored curves. <https://www.unrealengine.com/tech-blog/skydance-interactive-shows-how-it-injected-vr-physicality-and-melee-combat-in-the-walking-dead-saints-sinners>
-> our pierce test: speed ALONG the tip axis, at the skin (kTouchM 2 cm: our "enlarged tip"); B3 drives depth / pull-out from the hand.
A claim that Saints & Sinners 2 uses fracturable bone meshes (foro3d.com, 2026-05, translated) is UNVERIFIED and not used.

**Boneworks**: no primary source on how its stab tips work was found (forum threads only - UNVERIFIED). Two middleware docs describe the
same shape of rule: RealitySDK's sharp area - a stab force threshold plus a minimum penetration distance, optionally locking the depth on
the first contact frame (<https://beyond-sandbox.gitbook.io/realitysdk/documentation/interactable/melee-weapon/sharp-area-component>);
Auto Hand's stabbing - a damper that sets the force needed to push through (<https://earnest-robot.gitbook.io/auto-hand-docs/auto-hand/extras/stabbing>).
An Unreal forum user notes a stab that feels like "a hard shell with an empty interior" (easy once past the skin) - UNVERIFIED, but it is
why our model charges the skin's energy AND a resistance per metre of depth (tip::kSkinJ + kFleshN), not the skin alone.
A Unity forum thread argues for joints over parenting so several stuck things can share one target (UNVERIFIED,
<https://forum.unity.com/threads/using-joints-to-simulate-piercing-stabbing-or-corking.932328/>) - our B4 / S4 joint route.

**ODE: a joint to the static world** (for S4's body on a spike): `dJointAttach(joint, body, 0)` - a zero body is the static environment.
Wrapper sources agree: PyODE maps None to 0 (<https://sources.debian.org/src/pyode/1.2.0-3/src/joints.pyx/>), Panda3D attaches with
nullptr and its manual's ball-joint example hangs a body from the environment (<https://docs.panda3d.org/1.7/cpp/Attaching_Bodies_using_Joints>).
The ODE manual lists the FAQ "How do I connect a body to the static environment with a joint?" (<https://ode.org/wiki/index.php/Manual>,
11.6.1; the answer text was not read). A PyODE list reply warns a FIXED joint to the world adds needless constraints
(<https://sourceforge.net/p/pyode/mailman/message/1283356>) -> S4 uses a BALL joint at the tip point (the body can turn on the spike).

**Keeping a stuck body from jittering** (Unity's joint / ragdoll stability page, the same solver family of problems):
<https://docs.unity3d.com/Manual/RagdollStability.html> - more solver iterations; avoid very small angular limits; keep the mass ratio
of joined bodies under ~10:1; projection when the solver cannot hold parts together; a body started inside static geometry gets pulled
apart (limit the depenetration speed). For us (ODE, plan 3.5): the spike joint carries the WHOLE ragdoll on one body, so hang it from the
pierced body with a softened joint (ERP / CFM from a spring-damper, 3.5's formulas) rather than a rigid one, never start it with the
body inside the spike's collision, and keep the 10:1 rule in mind when one light hand body carries an 80 kg torso.
