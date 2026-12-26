// uvwrap_logic.h - UL1 (WEAPONS round 18): the UV lamp held like a real torch. Jay: "today it is a small torch that sticks through the fist.
// Wanted: a real handheld flashlight, with the fingers wrapped around its body".
// The mesh stays flashlight_cin.msh (0.03 x 0.03 x 0.14 m): the only hand torch in the game's data (tools/worldlist: the other flashlight
// meshes are body-worn lamps 0.10-0.14 x 0.12-0.13 x 0.19-0.20 m, or beam effects; the UV lamp item itself has no model, craft_box_a).
// The grip: the game's own one-handed baton grip (lid_item_poses.inc row "wn_batton_a", game-Stick) - the fingers close round a 0.04 m round
// handle, so round the 0.03 m torch they stay on its surface instead of closing through it. Its fingers go the weapons' way (lidhand's pose row
// -> boneblend LidFingersApply, the fuse's path), and the torch hangs in that row's item frame: the baton's origin is its grip (its blade line
// runs 0.489 m from the origin along (0, 0.982, 0.188), bladeline_table.inc, on a 0.57 m baton), so the torch's long axis (+Z, the lens; -Z
// with uv_lamp_flip) goes onto that line, through the fist, the lens where the baton's head would be.
#pragma once
#include <cmath>

namespace uvwrap {

constexpr const char* kGripRow = "wn_batton_a";
// The baton's handle line in its own mesh frame (bladeline_table.inc), normalised.
constexpr float kAxisY = 0.982235f, kAxisZ = 0.187655f;

// The mesh's origin is its middle: held there, a fist 0.09 m wide leaves 2.5 cm of the 0.14 m torch at either end. Held near its tail instead, as a torch is:
// the middle this far toward the lens, so 5 cm of the head stand out of the fist and the tail ends with it.
constexpr float kForwardM = 0.025f;

// The torch's frame in the baton's frame: X kept, Z (the lens) on the handle line, Y = Z x X. 3x4 row-major, moved kForwardM toward
// the lens. flip: the lens at the mesh's -Z (uv_lamp_flip) - turned 180 about Y, as vest.cpp's flipZ does.
inline void TorchInBaton(bool flip, float out[12])
{
    const float l = std::sqrt(kAxisY * kAxisY + kAxisZ * kAxisZ);
    const float ay = kAxisY / l, az = kAxisZ / l;
    // columns: X = (1,0,0), Y = (0, az, -ay), Z = (0, ay, az)
    const float s = flip ? -1.0f : 1.0f;
    const float m[12] = { 1.0f * s, 0.0f, 0.0f, 0.0f,
                          0.0f, az, ay * s, ay * kForwardM,
                          0.0f, -ay, az * s, az * kForwardM };
    for (int k = 0; k < 12; ++k) { out[k] = m[k]; }
}

// a x b, both 3x4 row-major rigid (rotation | translation)
inline void Mul(const float a[12], const float b[12], float out[12])
{
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 4; ++c) {
            out[r * 4 + c] = a[r * 4 + 0] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c] + (c == 3 ? a[r * 4 + 3] : 0.0f);
        }
    }
}

// The torch's frame on the hand holder: the grip row's item frame (the baton in the holder frame) x the torch in the baton.
inline void LampOnHolder(const float rowRel[12], bool flip, float out[12])
{
    float t[12];
    TorchInBaton(flip, t);
    Mul(rowRel, t, out);
}

}  // namespace uvwrap
