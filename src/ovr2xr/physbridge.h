// physbridge.h - the seam between the VR mod (the layer) and the PHYSICS SYSTEM plugin (dlx_physics.dll), 2026-12-13 (Jay: "the
// original VR mod stays intact while our system plugs in"). Two DLX services (dlx_api.h ProvideService / GetService):
//
//   "vrcore"  v1, offered by the layer (physhost.cpp): the layer functions the physics code calls (vrcore_fns.inc), a pointer to every
//             physics setting (physsettings.inc - the layer owns them: its settings rows and file) and to the layer flags it reads.
//   "physics" v1, offered by the plugin (dlx/physics/plugin.cpp): the physics entry points the layer calls (physics_fns.inc).
//
// Both sides compile the SAME physics headers, so each table member has exactly the type of the function it carries. The layer's
// copies of the physics entry points (physhost.cpp) forward to the plugin, or return the "not loaded" value - with the plugin off the
// layer is the VR mod without the physics system. The plugin's copies of the layer functions forward to the layer.
#pragma once
#include <cstdint>
#include <openxr/openxr.h>

#include "armory.h"
#include "barpull.h"
#include "bladeline_logic.h"
#include "bodygrab.h"
#include "cart.h"
#include "cheats.h"
#include "boneblend.h"
#include "climbing.h"
#include "controllers.h"
#include "dlxhost.h"
#include "fistswap.h"
#include "handcoll.h"
#include "headpose.h"
#include "headwear.h"
#include "heavyprop.h"
#include "holster.h"
#include "impact.h"
#include "impale.h"
#include "lidhand.h"
#include "offhand.h"
#include "physattach.h"
#include "physspike.h"
#include "physlive.h"
#include "propguard.h"
#include "physrebar.h"
#include "physhold.h"
#include "playerbody.h"
#include "propstab.h"
#include "physdmg.h"
#include "physworld.h"
#include "propindex.h"
#include "bodycombat.h"
#include "propopen.h"
#include "propsound.h"
#include "propkick.h"
#include "pushgrab.h"
#include "xpwatch.h"
#include "xray.h"
#include "regrip.h"
#include "stabstick.h"
#include "twohand.h"
#include "weaponbody.h"
#include "camhook.h"
#include "weaponflight.h"
#include "throwable.h"

namespace dlvr {

template <class T> using dlx_t = T;   // spells a parameter type such as float (*)[3] in the generated lists

constexpr uint32_t kVrCoreVersion = 1;
struct VrCoreV1 {
    uint32_t size;
#define VRCORE_FN(ret, name, params, args) ret (*name) params;
#include "vrcore_fns.inc"
#undef VRCORE_FN
    const bool* FootTrackers;
#define PHYS_SET(type, name, def) const type* name;
#include "physsettings.inc"
#undef PHYS_SET
};

constexpr uint32_t kPhysicsVersion = 1;
struct PhysicsV1 {
    uint32_t size;
#define PHYS_FN(ret, name, params, args, off) ret (*name) params;
#include "physics_fns.inc"
#undef PHYS_FN
};

extern bool PhysicsSystem;   // physics_system: load dlx_physics.dll (the launcher's switch; applies at the next launch)

// The layer (physhost.cpp): its vrcore table, and the plugin's physics table once offered (dlxhost.cpp's ProvideService).
const VrCoreV1* PhysHostVrCore();
void PhysHostBind(const PhysicsV1* t);
bool PhysHostLoaded();

}  // namespace dlvr
