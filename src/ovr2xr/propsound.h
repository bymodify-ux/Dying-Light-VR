// propsound.h - a sound and a noise in the world for ANYTHING of ours (Jay 2026-12-25: "throwing props or dropping them off a building should make some
// sort of noise. Especially if it is going to attract zombies, or human enemies"). Offered to the physics plugin over the vrcore bridge.
#pragma once

namespace dlvr {

extern bool PropSounds;   // prop_sounds: props sound when they hit something. Hidden
extern bool PropNoise;    // prop_noise: a hard hit of a prop is heard by the enemies near it. Hidden

// The game's own sample at a place in the world, through the engine's IGSObject::PlaySound3D (by name). name = a sample of the banks, no ".wav"
// ("barrel_metal_collision_ground_02"). vol 0..1; pitch 1 = as recorded; minM = the distance up to which it is at full volume, -1 = the sample's own.
// Rate-limited here (propsound::Gate), so callers need not count. False = not played, *why says why. Game thread only.
bool PropSoundAt(void* player, const char* name, const float at[3], float vol, float pitch, float minM, const char** why);

// The enemies within radiusM of `at` hear something there, through the engine's IControlObject::MakeNoise (by name). type = propsound::Noise.
// The game asks each enemy near it; what they do about it is their own AI. False = not made, *why says why. Game thread only.
bool PropNoiseAt(void* player, const float at[3], float radiusM, int type, const char** why);

}  // namespace dlvr
