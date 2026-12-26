// dlx_sample.cpp - the smallest DLX plugin: logs its load, counts frames, and makes edge hits 10% harder. Build: the dlx_sample
// target (not part of the default build); drop dlx_sample.dll into <game>\DW\dlx\plugins\.
#include "../dlx_api.h"

static const DLXInterface* g_dlx = nullptr;
static unsigned g_frames = 0;

static void OnMessage(uint32_t msg, const void* data, uint32_t, void*)
{
    if (msg == DLX_MSG_PLUGINS_LOADED) { g_dlx->Log("sample", "every plugin is loaded"); }
    if (msg == DLX_MSG_FRAME && ++g_frames % 5400 == 0) {
        float p[3], r[9];
        if (g_dlx->HandPose(0, p, r)) {
            DLXProp near[4];
            const int n = g_dlx->PropsNear(p, 2.0f, DLX_PROP_RUNNING | DLX_PROP_FROZEN, near, 4);
            g_dlx->Log("sample", "frame %u: right hand at %.2f %.2f %.2f, %d prop(s) within 2 m%s%s", g_frames, p[0], p[1], p[2], n,
                       n ? ", nearest " : "", n ? near[0].mesh : "");
        }
    }
    (void)data;
}

static float OnHit(const DLXHit* hit, void*)
{
    return hit->feature == 2 ? hit->multiplier * 1.1f : hit->multiplier;
}

extern "C" __declspec(dllexport) int DLX_Query(const DLXInterface* dlx, DLXPluginInfo* info)
{
    if (!dlx || dlx->apiVersion < 1) { return 0; }
    info->infoVersion = 1;
    info->name = "sample";
    info->version = 1;
    return 1;
}

extern "C" __declspec(dllexport) int DLX_Load(const DLXInterface* dlx)
{
    g_dlx = dlx;
    dlx->Subscribe(DLX_MSG_PLUGINS_LOADED, &OnMessage, nullptr);
    dlx->Subscribe(DLX_MSG_FRAME, &OnMessage, nullptr);
    dlx->OnHit(&OnHit, nullptr);
    dlx->Log("sample", "loaded against host API %u", dlx->apiVersion);
    return 1;
}
