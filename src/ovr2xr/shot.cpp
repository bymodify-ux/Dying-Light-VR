// shot.cpp - see shot.h. A press -> the game thread writes the text (ShotTick) -> the next finished eye image is copied on the GPU (ShotImage) -> a later
// frame reads the copy without waiting for it -> a thread of its own writes the files. Nothing runs while no picture is asked for.
#include "shot.h"
#include "shot_logic.h"
#include "clip.h"          // ClipPress: the same press, a video instead

#include <windows.h>
#include <d3d11.h>
#include <wincodec.h>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "bodygrab.h"      // BodyGrabAisNear, BodyGrabAiDead, BodyGrabObjectId
#include "boneblend.h"     // the hands' and the held item's poses
#include "camhook.h"       // CamHookGetRenderedViewMatrix
#include "controllers.h"   // PulseController
#include "fistswap.h"      // FistSwapHeldItem
#include "handcoll.h"      // HandCollisionWorldPos
#include "propindex.h"
#include "propstab.h"      // PropStabLodged
#include "stabstick.h"     // StabStickLodged
#include "weaponbody.h"    // WeaponBodyGhost
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

bool ShotButton = false;

namespace {

constexpr int kIdle = 0, kAsked = 1, kTold = 2, kCopied = 3, kWriting = 4;
volatile LONG g_state = kIdle;
volatile LONG64 g_since = 0;
volatile LONG64 g_hudMs = 0;   // the HUD pop-up (ShotHud): when the last picture was taken
volatile LONG g_hudOk = 1;     // ... and whether it was saved
std::mutex g_m;              // the name and the text
std::string g_name, g_text;
int g_count = 0;

ID3D11Texture2D* g_copy[2] = {};   // render thread only
void* g_chain[2] = {};
int g_have = 0, g_want = 1;

struct Job { std::wstring dir; std::string name, text; struct Im { UINT w = 0, h = 0; std::vector<BYTE> px; } im[2]; int n = 0; };

void Say(std::string& t, const char* f, ...)
{
    char b[512];
    va_list a;
    va_start(a, f);
    vsnprintf(b, sizeof(b), f, a);
    va_end(a);
    t += b;
}
void Matrix(std::string& t, const char* what, const float m[12])
{
    Say(t, "  %s: at (%.3f %.3f %.3f) | x (%.3f %.3f %.3f) y (%.3f %.3f %.3f) z (%.3f %.3f %.3f)\r\n", what, m[3], m[7], m[11], m[0], m[4], m[8], m[1], m[5], m[9], m[2], m[6], m[10]);
}
// the angle between two drawn bases, whatever their scale
float Angle(const float a[12], const float b[12])
{
    float tr = 0.0f;
    for (int c = 0; c < 3; ++c) {
        float ab = 0.0f, aa = 0.0f, bb = 0.0f;
        for (int r = 0; r < 3; ++r) { ab += a[4 * r + c] * b[4 * r + c]; aa += a[4 * r + c] * a[4 * r + c]; bb += b[4 * r + c] * b[4 * r + c]; }
        if (aa > 1e-9f && bb > 1e-9f) { tr += ab / std::sqrt(aa * bb); }
    }
    return std::acos(std::fmax(-1.0f, std::fmin(1.0f, 0.5f * (tr - 1.0f)))) * 57.29578f;
}

void TellHand(std::string& t, uintptr_t player, int h)
{
    int type = -1;
    const uintptr_t inv = FistSwapHeldItem(player, h, &type);
    float palm[12], hold[12], drawn[12], raw[12], gp[3], gc[9];
    uintptr_t model = 0;
    int id = -1;
    const char* why = "?";
    long long q = 0;
    Say(t, "%s HAND: ", h ? "LEFT" : "RIGHT");
    if (!inv) { Say(t, "empty\r\n"); } else {
        char mesh[96] = "?";
        const bool ok = HeldItemElementWorld(h, "Holder", hold, &model, &id, &why) || HeldItemElementWorld(h, "holder_0", hold, &model, &id, &why);
        if (!model || !ItemMeshName(model, mesh, sizeof(mesh))) { std::strcpy(mesh, "?"); }
        Say(t, "%s (type %d)%s%s\r\n", mesh, type, StabStickLodged(h) ? ", STUCK IN A BODY" : PropStabLodged(h) ? ", STUCK IN A PROP" : "", WeaponBodyGhost(h) ? ", passes through things until it is clear" : "");
        if (ok) { Matrix(t, "weapon, as the physics reads it", hold); } else { Say(t, "  weapon pose not readable: %s\r\n", why); }
        if (ok && ItemPlacedHolderRead(reinterpret_cast<const void*>(model), drawn, &q)) {
            Matrix(t, "weapon, as we drew it last     ", drawn);
            if (!BowItemElemWorld(model, id, raw)) { std::memcpy(raw, hold, sizeof(raw)); }   // WEAPONS M1: hold is the drawn one, this is the engine's
            const float d[3] = { raw[3] - drawn[3], raw[7] - drawn[7], raw[11] - drawn[11] };
            Say(t, "  the engine has it %.1f deg, %.0f mm from where we drew it\r\n", Angle(raw, drawn), 1000.0f * std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
        } else if (ok) { Say(t, "  no record of where we drew it last\r\n"); }
    }
    if (RigDrawnHolderRead(h, palm)) { Matrix(t, "drawn palm", palm); }
    if (RigGripWorldRead(h, gp, gc, nullptr)) { Say(t, "  controller at (%.3f %.3f %.3f)\r\n", gp[0], gp[1], gp[2]); }
}

bool WriteJpeg(IWICImagingFactory* f, const Job::Im& im, const std::wstring& path)
{
    IWICStream* st = nullptr; IWICBitmapEncoder* enc = nullptr; IWICBitmapFrameEncode* fr = nullptr; IPropertyBag2* bag = nullptr;
    bool ok = SUCCEEDED(f->CreateStream(&st)) && SUCCEEDED(st->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
              SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &enc)) && SUCCEEDED(enc->Initialize(st, WICBitmapEncoderNoCache)) &&
              SUCCEEDED(enc->CreateNewFrame(&fr, &bag));
    if (ok && bag) {
        PROPBAG2 p = {};
        p.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_R4;
        v.fltVal = 0.92f;
        bag->Write(1, &p, &v);
    }
    WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR;
    ok = ok && SUCCEEDED(fr->Initialize(bag)) && SUCCEEDED(fr->SetSize(im.w, im.h)) && SUCCEEDED(fr->SetPixelFormat(&pf)) && pf == GUID_WICPixelFormat24bppBGR &&
         SUCCEEDED(fr->WritePixels(im.h, im.w * 3, im.w * 3 * im.h, const_cast<BYTE*>(im.px.data()))) && SUCCEEDED(fr->Commit()) && SUCCEEDED(enc->Commit());
    if (bag) { bag->Release(); }
    if (fr) { fr->Release(); }
    if (enc) { enc->Release(); }
    if (st) { st->Release(); }
    return ok;
}

DWORD WINAPI Writer(LPVOID p)
{
    Job* j = static_cast<Job*>(p);
    const HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    CreateDirectoryW(j->dir.c_str(), nullptr);
    const std::wstring base = j->dir + L"\\" + std::wstring(j->name.begin(), j->name.end());
    IWICImagingFactory* f = nullptr;
    int done = 0;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) {
        for (int i = 0; i < j->n; ++i) { done += WriteJpeg(f, j->im[i], base + (j->n == 1 ? L".jpg" : i ? L"_eye2.jpg" : L"_eye1.jpg")); }
        f->Release();
    }
    FILE* t = nullptr;
    const bool text = _wfopen_s(&t, (base + L".txt").c_str(), L"wb") == 0 && t && fwrite(j->text.data(), 1, j->text.size(), t) == j->text.size();
    if (t) { fclose(t); }
    if (done != j->n) { InterlockedExchange(&g_hudOk, 0); }
    LOG("[SHOT] %s: %s, %s", j->name.c_str(), done == j->n ? "picture saved" : "*** THE PICTURE COULD NOT BE WRITTEN ***", text ? "text saved" : "*** the text could not be written ***");
    if (SUCCEEDED(ci)) { CoUninitialize(); }
    delete j;
    InterlockedExchange(&g_state, kIdle);
    return 0;
}

void DropCopies()
{
    for (auto*& c : g_copy) { if (c) { c->Release(); c = nullptr; } }
    g_have = 0;
}
void Fail(const char* why)
{
    InterlockedExchange(&g_hudOk, 0);
    LOG("[SHOT] *** no picture: %s ***", why);
    DropCopies();
    InterlockedExchange(&g_state, kIdle);
}

// The copy's pixels, 8 bit BGR. 1 = read, 0 = the GPU is not done yet, -1 = it cannot be read
int Read(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, Job::Im& im)
{
    D3D11_TEXTURE2D_DESC d = {};
    tex->GetDesc(&d);
    const DXGI_FORMAT f = d.Format;
    const bool rgba = f == DXGI_FORMAT_R8G8B8A8_TYPELESS || f == DXGI_FORMAT_R8G8B8A8_UNORM || f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    const bool bgra = f == DXGI_FORMAT_B8G8R8A8_TYPELESS || f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    if (!rgba && !bgra) { return -1; }
    D3D11_MAPPED_SUBRESOURCE m = {};
    const HRESULT hr = ctx->Map(tex, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
    if (hr == DXGI_ERROR_WAS_STILL_DRAWING) { return 0; }
    if (FAILED(hr)) { return -1; }
    im.w = d.Width;
    im.h = d.Height;
    im.px.resize(static_cast<size_t>(d.Width) * d.Height * 3);
    for (UINT y = 0; y < d.Height; ++y) {
        const BYTE* s = static_cast<const BYTE*>(m.pData) + static_cast<size_t>(y) * m.RowPitch;
        BYTE* o = im.px.data() + static_cast<size_t>(y) * d.Width * 3;
        for (UINT x = 0; x < d.Width; ++x, s += 4, o += 3) { o[0] = s[rgba ? 2 : 0]; o[1] = s[1]; o[2] = s[rgba ? 0 : 2]; }
    }
    ctx->Unmap(tex, 0);
    return 1;
}

}  // namespace

static void TakeIt()
{
    if (VideoButton) { ClipPress(); } else {
        const LONG st = InterlockedCompareExchange(&g_state, 0, 0);
        const bool lost = st != kWriting && GetTickCount64() - static_cast<ULONGLONG>(InterlockedCompareExchange64(&g_since, 0, 0)) > 8000;   // no eye image has come by at all
        if (lost && st != kIdle) { LOG("[SHOT] *** the last one was never taken: no eye image came by ***"); }
        if (st != kIdle && !lost) { LOG("[SHOT] not taken: the last one is still being written"); return; }
        SYSTEMTIME t;
        GetLocalTime(&t);
        char n[64];
        {
            std::lock_guard<std::mutex> l(g_m);
            std::snprintf(n, sizeof(n), "shot_%04d%02d%02d_%02d%02d%02d_%d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, ++g_count);
            g_name = n;
            g_text.clear();
        }
        InterlockedExchange64(&g_since, static_cast<LONG64>(GetTickCount64()));
        InterlockedExchange(&g_state, kAsked);
        PulseController(kRightHand, 0.5f, 60);
        InterlockedExchange64(&g_hudMs, static_cast<LONG64>(GetTickCount64()));
        InterlockedExchange(&g_hudOk, 1);
        LOG("[SHOT] %s: taken now", n);
    }
}

int ShotHud()
{
    const ULONGLONG at = static_cast<ULONGLONG>(InterlockedCompareExchange64(&g_hudMs, 0, 0));
    if (!at || GetTickCount64() - at > 2000) { return 0; }
    return InterlockedCompareExchange(&g_hudOk, 0, 0) ? 1 : 2;
}

bool ShotButtonPoll(bool allowed, bool down, bool hasJob)
{
    static shot::Button s_b;   // pad poll only
    const shot::Out o = shot::Step(s_b, allowed, down, hasJob, GetTickCount64());
    ClipPoll();
    if (o.picture) { TakeIt(); }
    return o.job;
}

bool CaptureOther(bool allowed, bool down, int own)
{
    static shot::Filter s_f;   // pad poll only
    const shot::Pass o = shot::StepOther(s_f, allowed, down, static_cast<shot::Own>(own), GetTickCount64());
    if (o.picture) { TakeIt(); }
    return o.send;
}

void ShotTick(uintptr_t player)
{
    if (!player || InterlockedCompareExchange(&g_state, 0, 0) != kAsked) { return; }
    std::string t;
    float at[3] = {}, cam[12];
    unsigned age = 0;
    {
        std::lock_guard<std::mutex> l(g_m);
        Say(t, "%s\r\nWorld metres, y up. x / y / z = the axes of the thing's own frame in the world.\r\n", g_name.c_str());
    }
    HandCollisionWorldPos(reinterpret_cast<void*>(player), at);
    Say(t, "player's feet at (%.3f %.3f %.3f)\r\n", at[0], at[1], at[2]);
    if (CamHookGetRenderedViewMatrix(cam, &age)) { Say(t, "camera (%u ms old)\r\n", age); Matrix(t, "view", cam); }
    for (int h = 0; h < 2; ++h) { TellHand(t, player, h); }
    const float mid[3] = { at[0], at[1] + 1.0f, at[2] };
    void* ais[16];
    const int na = BodyGrabAisNear(mid, 3.0f, ais, 16);
    Say(t, "ENEMIES AND BODIES within 3 m: %d\r\n", na);
    for (int i = 0; i < na; ++i) {
        float p[3];
        int id = -1;
        if (!BodyGrabObjectId(ais[i], &id) || !HandCollisionWorldPos(ais[i], p)) { continue; }
        Say(t, "  %d%s at (%.2f %.2f %.2f)\r\n", id, BodyGrabAiDead(ais[i]) != 0 ? " (dead)" : "", p[0], p[1], p[2]);
    }
    PropHit hits[16];
    const int np = PropIndexNear(mid, 2.0f, ~0u, hits, 16);
    Say(t, "PROPS within 2 m: %d\r\n", np);
    for (int i = 0; i < np; ++i) {
        const PropHit& p = hits[i];
        Say(t, "  %s, %.1f kg, %.2f m away, box (%.2f %.2f %.2f) to (%.2f %.2f %.2f)%s\r\n", p.mesh, p.mass, p.dist, p.wmn[0], p.wmn[1], p.wmn[2], p.wmx[0], p.wmx[1], p.wmx[2],
            p.anchored ? ", part of the level" : "");
    }
    { std::lock_guard<std::mutex> l(g_m); g_text = t; }
    InterlockedCompareExchange(&g_state, kTold, kAsked);
}

void ShotImage(void* chain, ID3D11Texture2D* image, bool twoChains)
{
    const LONG st = InterlockedCompareExchange(&g_state, 0, 0);
    if (st == kIdle || st == kWriting) { return; }
    const ULONGLONG waited = GetTickCount64() - static_cast<ULONGLONG>(InterlockedCompareExchange64(&g_since, 0, 0));
    if (waited > 5000) { Fail("no finished image came for 5 s"); return; }
    if (st == kAsked && waited < 500) { return; }   // the game thread has not written its text yet; a paused game never does
    if (!image) { return; }
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    image->GetDevice(&dev);
    if (!dev) { return; }
    dev->GetImmediateContext(&ctx);
    if (st != kCopied) {
        if (g_have == 0) { g_want = twoChains ? 2 : 1; }
        if (g_have == 1 && g_chain[0] == chain) { ctx->Release(); dev->Release(); return; }   // the other eye is still to come
        D3D11_TEXTURE2D_DESC d = {};
        image->GetDesc(&d);
        const bool flat = d.SampleDesc.Count == 1 && d.ArraySize == 1;
        d.MipLevels = 1;
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        d.MiscFlags = 0;
        if (!flat || FAILED(dev->CreateTexture2D(&d, nullptr, &g_copy[g_have]))) { Fail("the copy could not be made"); }
        else {
            ctx->CopySubresourceRegion(g_copy[g_have], 0, 0, 0, 0, image, 0, nullptr);
            g_chain[g_have++] = chain;
            if (g_have == g_want) { InterlockedExchange(&g_state, kCopied); }
        }
    } else {
        Job* j = new Job;
        int r = 1;
        for (int i = 0; i < g_have && r == 1; ++i) { r = Read(ctx, g_copy[i], j->im[i]); }
        if (r == 1) {
            j->n = g_have;
            wchar_t exe[MAX_PATH] = {};
            GetModuleFileNameW(nullptr, exe, MAX_PATH);
            if (wchar_t* s = wcsrchr(exe, L'\\')) { *s = 0; }
            j->dir = std::wstring(exe) + L"\\DyingLightVR_Screenshots";
            { std::lock_guard<std::mutex> l(g_m); j->name = g_name; j->text = g_text.empty() ? "the game was paused: no text\r\n" : g_text; }
            DropCopies();
            InterlockedExchange(&g_state, kWriting);
            HANDLE th = CreateThread(nullptr, 0, Writer, j, 0, nullptr);
            if (th) { CloseHandle(th); } else { delete j; Fail("no thread to write it"); }
        } else {
            delete j;
            if (r < 0) { Fail("the copy could not be read (an unknown picture format)"); }
        }
    }
    ctx->Release();
    dev->Release();
}

}  // namespace dlvr
