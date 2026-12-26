// plugin.cpp - dlx_physics.dll, the PHYSICS SYSTEM as a DLX plugin (physbridge.h has the seam; Jay 2026-12-13: "the original VR mod
// stays intact while our system plugs in"). Holds the prop index, the physical world, physical damage, impacts and heavy props
// (their .cpp files, unchanged). Their calls into the VR mod go through the layer's "vrcore" table; the layer reaches them through the
// "physics" table offered here. The settings are the layer's: mirrored at the start of every physics update.
#include "physbridge.h"
#include "../dlx/dlx_api.h"

namespace dlvr {

#define PHYS_SET(type, name, def) type name = def;
#include "physsettings.inc"
#undef PHYS_SET
bool FootTrackers = false;

namespace {
const VrCoreV1* g_vr = nullptr;
}

// the layer functions the physics code calls: each forwards through vrcore
#define VRCORE_FN(ret, name, params, args) \
    ret name params { return g_vr->name args; }
#include "vrcore_fns.inc"
#undef VRCORE_FN

namespace {

void SyncSettings()
{
    FootTrackers = *g_vr->FootTrackers;
#define PHYS_SET(type, name, def) name = *g_vr->name;
#include "physsettings.inc"
#undef PHYS_SET
}

// the update's first physics call (fistswap.cpp: PropIndexTick, then PhysWorldTick, HeavyPropTick, ImpactTick): settings first
void TickEntry(uintptr_t player)
{
    SyncSettings();
    PropIndexTick(player);
}

PhysicsV1 g_table{};

}  // namespace
}  // namespace dlvr

extern "C" __declspec(dllexport) int DLX_Query(const DLXInterface* dlx, DLXPluginInfo* info)
{
    if (!dlx || dlx->apiVersion < 2 || dlx->size < sizeof(DLXInterface)) { return 0; }   // services are v2
    info->infoVersion = 1;
    info->name = "physics";
    info->version = 1;
    return 1;
}

extern "C" __declspec(dllexport) int DLX_Load(const DLXInterface* dlx)
{
    using namespace dlvr;
    const auto* vr = static_cast<const VrCoreV1*>(dlx->GetService("vrcore", kVrCoreVersion));
    if (!vr || vr->size != sizeof(VrCoreV1)) {
        dlx->Log("physics", "*** the VR mod offers no matching vrcore v%u (%s) - the physics system stays off ***", kVrCoreVersion,
                 vr ? "a different table size: the plugin and the VR mod are from different builds" : "not offered");
        return 0;
    }
    g_vr = vr;
    SyncSettings();
    g_table.size = sizeof(PhysicsV1);
#define PHYS_FN(ret, name, params, args, off) g_table.name = &::dlvr::name;
#include "physics_fns.inc"
#undef PHYS_FN
    g_table.PropIndexTick = &TickEntry;
    if (!dlx->ProvideService("physics", kPhysicsVersion, &g_table)) {
        dlx->Log("physics", "*** could not offer the physics service - the physics system stays off ***");
        return 0;
    }
    dlx->Log("physics", "the physics system is plugged in: prop index, physical world, physical damage, impacts, heavy props");
    return 1;
}
