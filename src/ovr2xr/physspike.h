// physspike.h - S4 groundwork (plan 7.3 / 9.3 item 4): the game's OWN world spikes as the reference. Plugin side, game thread.
// The game's spikes are `Spikes` objects (gamedll objects/spikes.cpp; meshes trap_spikes_a / b.msh). Their script fields (registration
// table at gamedll +B09C10, offsets from obj+0x28 - see physspike.cpp for the derivation from the constructor and the contact code):
// m_DamageType obj+0x120, m_PhxDamageMul +0x124, m_DamageVal +0x128, m_VehicleDamageVal +0x12C, m_AttachAi +0x130 ("Should attach Ai
// on contact", default ON), m_DamageDirDev +0x134 / +0x138, m_WeaponName +0x140. This file (the only one with those offsets):
//   - [SPIKES] probe (physics_spike_probe, DEFAULT ON, log only): each Spikes object near the player once - its fields as the level set
//     them - and every AI that dies within 1.5 m of one (the game's spike kill, the reference S4 replaces).
//   - spike_attach_ai: RETIRED (test 38 crash: the first version wrote at a wrong offset). It writes nothing now and says so once; the
//     game's spikes already default to attach ON. The S4 impale proper waits on B5's live-ragdoll answer.
#pragma once
#include <cstdint>

namespace dlvr {

extern bool PhysSpikeProbe;   // physics_spike_probe - the [SPIKES] probe (log only). DEFAULT ON
extern bool SpikeAttachAi;    // spike_attach_ai     - RETIRED: does nothing (logs once). DEFAULT OFF

void SpikeTick(uintptr_t player, const float centre[3]);

}  // namespace dlvr
