// uvwrap_logic.h: the torch's lens goes onto the baton's handle line, the frame stays a rotation, the grip row's frame is applied first.
#include <cmath>
#include <cstdio>
#include "../ovr2xr/uvwrap_logic.h"
static int g_n = 0, g_fail = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
static bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }
using namespace uvwrap;
int main()
{
    float t[12];
    TorchInBaton(false, t);
    const float l = std::sqrt(kAxisY * kAxisY + kAxisZ * kAxisZ);
    // the lens (+Z column) on the handle line
    CHECK(Near(t[2], 0.0f) && Near(t[6], kAxisY / l) && Near(t[10], kAxisZ / l));
    // a rotation: unit, orthogonal columns, determinant +1; its middle kForwardM toward the lens
    for (int c = 0; c < 3; ++c) { CHECK(Near(t[c] * t[c] + t[4 + c] * t[4 + c] + t[8 + c] * t[8 + c], 1.0f)); }
    CHECK(Near(t[0] * t[1] + t[4] * t[5] + t[8] * t[9], 0.0f) && Near(t[1] * t[2] + t[5] * t[6] + t[9] * t[10], 0.0f));
    const float det = t[0] * (t[5] * t[10] - t[6] * t[9]) - t[1] * (t[4] * t[10] - t[6] * t[8]) + t[2] * (t[4] * t[9] - t[5] * t[8]);
    CHECK(Near(det, 1.0f));
    CHECK(Near(t[3], 0.0f) && Near(t[7], kAxisY / l * kForwardM) && Near(t[11], kAxisZ / l * kForwardM));
    // flipped: the lens the other way, still a rotation
    float f[12];
    TorchInBaton(true, f);
    CHECK(Near(f[6], -t[6]) && Near(f[10], -t[10]) && Near(f[0], -1.0f));
    const float detF = f[0] * (f[5] * f[10] - f[6] * f[9]) - f[1] * (f[4] * f[10] - f[6] * f[8]) + f[2] * (f[4] * f[9] - f[5] * f[8]);
    CHECK(Near(detF, 1.0f));
    // on the holder: an identity row = the torch-in-baton frame; a row's translation carries over, its rotation turns the lens
    const float I[12] = { 1, 0, 0, 0.1f, 0, 1, 0, -0.02f, 0, 0, 1, 0.03f };
    float o[12];
    LampOnHolder(I, false, o);
    CHECK(Near(o[6], t[6]) && Near(o[3], 0.1f) && Near(o[7], -0.02f + t[7]) && Near(o[11], 0.03f + t[11]));
    const float Rz90[12] = { 0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0 };   // baton Y -> holder -X
    LampOnHolder(Rz90, false, o);
    CHECK(Near(o[2], -kAxisY / l) && Near(o[6], 0.0f) && Near(o[10], kAxisZ / l));
    // held near the tail: the middle kForwardM toward the lens, whichever end of the mesh the lens is
    CHECK(Near(std::sqrt(t[3] * t[3] + t[7] * t[7] + t[11] * t[11]), kForwardM));
    CHECK(Near(t[3] * t[2] + t[7] * t[6] + t[11] * t[10], kForwardM));
    float tf[12];
    TorchInBaton(true, tf);
    CHECK(Near(-(tf[3] * tf[2] + tf[7] * tf[6] + tf[11] * tf[10]), kForwardM));
    // the game's own rows (lid_item_poses.inc "wn_batton_a"): in both hands the lens comes out of the thumb's side (+Y right, -Y left), 25 degrees to the fingers
    const float rowR[12] = { 0, 0.252951f, 0.967479f, -0.009621f, 0, 0.967479f, -0.252951f, 0.018886f, -1, 0, 0, -0.004676f };
    const float rowL[12] = { 0, 0.252953f, 0.967480f, -0.005876f, 0, -0.967480f, 0.252954f, -0.018867f, 1, 0, 0, -0.005907f };
    float r[12], q[12];
    LampOnHolder(rowR, false, r);
    LampOnHolder(rowL, false, q);
    CHECK(r[6] > 0.89f && q[6] < -0.89f && std::fabs(r[2] - q[2]) < 1e-3f && r[2] > 0.41f && r[2] < 0.45f && std::fabs(r[10]) < 1e-3f);
    std::printf("uvwrap_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
