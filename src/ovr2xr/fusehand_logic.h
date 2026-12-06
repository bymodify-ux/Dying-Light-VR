#pragma once
// fusehand_logic.h - the fuse panel by hand's decisions, pure (no game types, no globals). Plan
// docs/superpowers/plans/2026-12-04-fuse-panel-by-hand.md Task 4; spec docs/superpowers/specs/2026-12-04-fuse-panel-by-hand-design.md
// (APPROVED 2026-12-04); trace docs/traces/20261204_1130_fuse_hand_logic.md. Tests: src/tests/fusehand_logic_test.cpp.
// Frames: a socket's seat / axis are in the panel's MODEL frame (Y up, front +Z); startLocal / endLocal / restLocal are a fuse bone's
// LOCAL matrix in bone_root's frame (3x4 row-major, translation in column 3) - bone_root's frame = the model frame (seat vs startLocal
// translation agree to 0.3 mm, fuse_panel_table.inc). The two fuse bones are the same shape in their own frames (0.000 mm,
// .superpowers/sdd/2026-12-04-fuse-panel-by-hand/fuse_same.py), so either fuse is drawn in either socket by the socket's locals.
#include <cmath>

namespace dlvr::fusehand {

#include "fuse_panel_table.inc"   // PanelRow, SocketRow, kPanelRows, kPanels, kSockets - tools/fuse_panel_table.py (OUR data)

// Spec constants (spec 4.1 / 4.1b / 4.4, Jay 2026-12-04 for the 3 m carry limit) - Tier D if they ever become settings.
constexpr float kMatchTolM = 0.25f;      // a found panel matches a table row within this (spec 4.1)
constexpr float kSearchRadiusM = 2.0f;   // the far search's radius at a row's position (spec 4.1b)
constexpr float kSearchRangeM = 80.f;    // only rows within this of the player are searched (spec 4.1b)
constexpr float kCaptureM = 0.03f;       // a fuse centre within this of an empty socket's seat ...
constexpr float kCaptureDeg = 30.f;      // ... and its long axis within this of the socket's outward axis -> it snaps in (spec 4.4)
constexpr float kSeatTwistDeg = 90.f;    // twisted this far in the screwing direction -> SEATED (spec 4.4)
constexpr float kCarryMaxM = 3.0f;       // the hand carried further than this from the panel -> the fuse goes back to its spot
constexpr unsigned kSearchEveryMs = 1000;   // at most one far search per this

enum class Phase { Rest, Held, InSocket, Seated };
struct Fuse { Phase phase = Phase::Rest; int socket = -1; float twistDeg = 0.f; };

namespace detail {
inline double Dist3(const float a[3], const float b[3])
{
    const double x = static_cast<double>(a[0]) - b[0], y = static_cast<double>(a[1]) - b[1], z = static_cast<double>(a[2]) - b[2];
    return std::sqrt(x * x + y * y + z * z);
}
inline double Len3(const float a[3])
{
    return std::sqrt(static_cast<double>(a[0]) * a[0] + static_cast<double>(a[1]) * a[1] + static_cast<double>(a[2]) * a[2]);
}
constexpr double kPi = 3.14159265358979323846;
}   // namespace detail

// The table row whose worldT is nearest worldT, if within tolM; else -1.
inline int MatchRow(const float worldT[3], const PanelRow* rows, int n, float tolM)
{
    int best = -1;
    double bd = 0.0;
    for (int i = 0; i < n; ++i) {
        const double d = detail::Dist3(worldT, rows[i].worldT);
        if (d <= tolM && (best < 0 || d < bd)) { best = i; bd = d; }
    }
    return best;
}

// The fuse (centre, long axis pointing the way it goes IN - its own +Z, out of the socket when seated) is in capture of socket s:
// centre within capM of the seat AND the axis within maxDeg of the socket's outward axis (signed: a reversed fuse is out).
inline bool InCapture(const float centre[3], const float axis[3], const SocketRow& s, float capM, float maxDeg)
{
    if (detail::Dist3(centre, s.seat) > capM) return false;
    const double la = detail::Len3(axis), ls = detail::Len3(s.axis);
    if (la <= 0.0 || ls <= 0.0) return false;
    const double c = (static_cast<double>(axis[0]) * s.axis[0] + static_cast<double>(axis[1]) * s.axis[1] +
                      static_cast<double>(axis[2]) * s.axis[2]) / (la * ls);
    return c >= std::cos(static_cast<double>(maxDeg) * detail::kPi / 180.0);
}

// The socket fuse `self` may snap into: one in capture that no OTHER fuse occupies (InSocket or Seated there); the nearer seat if
// both are; -1 if none.
inline int CaptureSocket(const float centre[3], const float axis[3], const SocketRow* s, const Fuse f[2], int self)
{
    int best = -1;
    double bd = 0.0;
    for (int k = 0; k < 2; ++k) {
        bool taken = false;
        for (int j = 0; j < 2; ++j)
            if (j != self && f[j].socket == k && (f[j].phase == Phase::InSocket || f[j].phase == Phase::Seated)) taken = true;
        if (taken || !InCapture(centre, axis, s[k], kCaptureM, kCaptureDeg)) continue;
        const double d = detail::Dist3(centre, s[k].seat);
        if (best < 0 || d < bd) { best = k; bd = d; }
    }
    return best;
}

// handRollDeltaDeg = the hand's roll since the last call about the socket's OUTWARD axis (right-hand rule); progress is that roll
// times twistSign (the clip screws in with sign -1 = clockwise seen from the front). Clamped to 0 .. kSeatTwistDeg: the wrong way
// below 0 does nothing, twisting back before seated unscrews (spec 4.4).
inline float AdvanceTwist(float twistDeg, float handRollDeltaDeg, float twistSign)
{
    float t = twistDeg + handRollDeltaDeg * twistSign;
    if (t < 0.f) t = 0.f;
    if (t > kSeatTwistDeg) t = kSeatTwistDeg;
    return t;
}

inline bool IsSeated(float twistDeg) { return twistDeg >= kSeatTwistDeg; }

// The fuse bone's local at twistDeg in socket s: the clip's start-of-twist local (0) to its end local (kSeatTwistDeg) - the rotation
// turned about the two frames' relative axis by the twist fraction, the translation (the push-in) linear. Both ends exact.
inline void SocketLocal(const SocketRow& s, float twistDeg, float out[12])
{
    double f = static_cast<double>(twistDeg) / kSeatTwistDeg;
    if (f <= 0.0) { for (int k = 0; k < 12; ++k) out[k] = s.startLocal[k]; return; }
    if (f >= 1.0) { for (int k = 0; k < 12; ++k) out[k] = s.endLocal[k]; return; }
    double Rs[3][3], Re[3][3], Rel[3][3];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) { Rs[r][c] = s.startLocal[4 * r + c]; Re[r][c] = s.endLocal[4 * r + c]; }
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) Rel[r][c] = Re[r][0] * Rs[c][0] + Re[r][1] * Rs[c][1] + Re[r][2] * Rs[c][2];   // Re . Rs^T
    const double tr = Rel[0][0] + Rel[1][1] + Rel[2][2];
    double cth = (tr - 1.0) * 0.5;
    if (cth > 1.0) cth = 1.0;
    if (cth < -1.0) cth = -1.0;
    const double th = std::acos(cth);
    double ax[3] = { Rel[2][1] - Rel[1][2], Rel[0][2] - Rel[2][0], Rel[1][0] - Rel[0][1] };
    const double n = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
    double R[3][3];
    if (n < 1e-9) {
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) R[r][c] = Rs[r][c];
    } else {
        for (double& a : ax) a /= n;
        const double a = th * f, ca = std::cos(a), sa = std::sin(a), t = 1.0 - ca;
        const double x = ax[0], y = ax[1], z = ax[2];
        const double M[3][3] = { { t * x * x + ca, t * x * y - sa * z, t * x * z + sa * y },
                                 { t * x * y + sa * z, t * y * y + ca, t * y * z - sa * x },
                                 { t * x * z - sa * y, t * y * z + sa * x, t * z * z + ca } };
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) R[r][c] = M[r][0] * Rs[0][c] + M[r][1] * Rs[1][c] + M[r][2] * Rs[2][c];
    }
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) out[4 * r + c] = static_cast<float>(R[r][c]);
        out[4 * r + 3] = static_cast<float>(s.startLocal[4 * r + 3] + f * (s.endLocal[4 * r + 3] - s.startLocal[4 * r + 3]));
    }
}

// Let go (spec 4.4): a held fuse goes back to its rest spot; one in a socket stays at its twist; a seated one stays.
inline Fuse OnRelease(const Fuse& f)
{
    if (f.phase == Phase::Held) return Fuse{};
    return f;
}

// The panel turned ON by the game (save, partner, our TurnOn): every fuse is seated in its own socket - the game's end pose seats
// bone 01 in socket 01 (spec 4.4 / 4.5) - and any hand lets go.
inline void OnStateOn(Fuse f[2])
{
    for (int k = 0; k < 2; ++k) { f[k].phase = Phase::Seated; f[k].socket = k; f[k].twistDeg = kSeatTwistDeg; }
}

inline bool TooFar(const float handW[3], const float panelW[3], float maxM) { return detail::Dist3(handW, panelW) > maxM; }

// One TurnOn call: both fuses seated, the panel OFF, and the game's own CanExecute(14) true (spec 4.5; the quest enables a light panel
// late - a condition re-evaluated each tick, not a retry, ledger Task 1 ruling).
inline bool ShouldTurnOn(const Fuse f[2], bool stateOff, bool canExecute)
{
    return f[0].phase == Phase::Seated && f[1].phase == Phase::Seated && stateOff && canExecute;
}

// A far search for one unfound row: at most every kSearchEveryMs, only within kSearchRangeM of the player (spec 4.1b).
inline bool SearchDue(unsigned long long nowMs, unsigned long long lastMs, float distM)
{
    return nowMs - lastMs >= kSearchEveryMs && distM <= kSearchRangeM;
}

// The game's pick is replaced by its own null pick ONLY when our part is ready on that panel (spec 4.3 anti-goal: never strand one).
inline bool PickIsNulled(bool ready) { return ready; }

}   // namespace dlvr::fusehand
