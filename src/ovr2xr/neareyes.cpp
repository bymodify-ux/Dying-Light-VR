// neareyes.cpp - see neareyes.h.
#include "neareyes.h"

#include <windows.h>
#include <cmath>

#include "camhook.h"       // CamHookGetRenderedViewMatrix
#include "handcarry.h"     // HandCarryObjWorld
#include "weaponbody.h"    // WeaponShapeGap (the physics plugin's; without it nothing is hidden)
#include "costw.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

bool NearEyesHide = true;

namespace {
// UL2: at most 8 a minute, 40 in all - two things that take turns for two updates fit in one minute
void JumpLine(NearEyes& s, void* copy, const char* mesh, const char* where, float gap, const float view[12], unsigned age, unsigned long long now)
{
    static int s_lines = 0, s_inMinute = 0;
    static unsigned long long s_minute = 0;
    float M[12];
    if (s_lines >= 40 || gap > 0.6f || !HandCarryObjWorld(copy, M)) { s.tr.on = false; return; }
    const float eye[3] = { view[3], view[7], view[11] }, pos[3] = { M[3], M[7], M[11] };
    const neareyes::Moved m = neareyes::Follow(s.tr, gap, eye, pos, now);
    if (m.why == neareyes::Jump::None) { return; }
    if (now - s_minute > 60000) { s_minute = now; s_inMinute = 0; }
    if (s_inMinute >= 8) { return; }
    ++s_inMinute; ++s_lines;
    LOG("[NEAR EYES] JUMP %s (%s): %.0f -> %.0f mm in %llu ms | it moved %.0f mm, the camera %.0f mm, the camera is %u ms old | %s (%d of 40)", mesh, where, m.gapWas * 1000.0f,
        gap * 1000.0f, m.ms, m.bodyM * 1000.0f, m.eyeM * 1000.0f, age,
        m.why == neareyes::Jump::CameraOld ? "CAMERA OLD: no new one since the last update, the body went on without it"
        : m.why == neareyes::Jump::CameraCaughtUp ? "CAMERA CAUGHT UP with the body" : "BODY MOVED: both moved, not alike", s_lines);
}
}  // namespace

bool NearEyesCut(NearEyes& s, void* copy, const char* mesh, const char* where)
{
    COSTW("NearEyes");
    if (!NearEyesHide || !copy) { s = NearEyes{}; return false; }
    float v[12];
    unsigned age = 0;
    const bool view = CamHookGetRenderedViewMatrix(v, &age) && age <= 200;
    float gap = 9.0f;
    if (view) {
        float a[3], b[3];
        for (int k = 0; k < 3; ++k) { const float x = v[4 * k] * 0.034f; a[k] = v[4 * k + 3] - x; b[k] = v[4 * k + 3] + x; }   // eye to eye
        gap = WeaponShapeGap(copy, mesh, a, b);
    }
    const bool was = s.off;
    const unsigned long long now = GetTickCount64();
    if (view) { JumpLine(s, copy, mesh, where, gap, v, age, now); }
    s.off = neareyes::Step(s.st, view, gap, now);
    if (s.off != was) {
        static long s_lines = 0;
        if (s_lines++ < 80) {
            if (s.off) {
                LOG("[NEAR EYES] %s (%s): %.0f mm from the eyes - the view would cut it open: not drawn (back once it is clear for %llu ms)", mesh, where,
                    gap * 1000.0f, static_cast<unsigned long long>(s.st.wait));
            } else if (!s.st.offAt) {   // not asked for a while (the lamp was in the hand): no wait was cut short
                LOG("[NEAR EYES] %s (%s): %.0f mm from the eyes - back on the body and clear: drawn", mesh, where, gap * 1000.0f);
            } else {
                LOG("[NEAR EYES] %s (%s): %.0f mm from the eyes - drawn again after %llu ms, %d blinks held back", mesh, where, gap * 1000.0f,
                    now - static_cast<unsigned long long>(s.st.offAt), s.st.held);
            }
        }
    }
    return s.off;
}

}  // namespace dlvr
