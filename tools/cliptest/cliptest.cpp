// cliptest.cpp - records real clips with clip.cpp, without the game and the headset: a moving picture in an eye image of the size and kind the game hands
// over (4960 x 2480, typeless RGBA), 66 times a second, and a 440 Hz tone. The clips land in DyingLightVR_Videos next to this program. Look with ffprobe; the [CLIP] lines are in dlvr_ovr2xr.log.
// Build, from a VS x64 prompt in tools/cliptest (out = a folder outside the repo):
//   cl /std:c++17 /EHsc /O2 /MD /Fo"%out%\\" /Fe"%out%\cliptest.exe" cliptest.cpp ..\..\src\ovr2xr\clip.cpp <openxr include> d3d11.lib mfplat.lib mfreadwrite.lib mfuuid.lib ole32.lib winmm.lib
#include "../../src/ovr2xr/clip.h"
#include "../../src/ovr2xr/controllers.h"
#include "../../src/common/log.h"
#include <windows.h>
#include <d3d11.h>
#include <mmsystem.h>
#include <cmath>
#include <cstdio>
#include <vector>
namespace dlvr {
bool PulseController(Hand, float s, int ms) { LogTo("dlvr_ovr2xr.log", "BUZZ %.1f, %d ms", s, ms); return true; }
}
int main()
{
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx))) { std::puts("no device"); return 1; }
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = 4960; d.Height = 2480; d.MipLevels = d.ArraySize = 1; d.SampleDesc.Count = 1; d.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ID3D11Texture2D* tex = nullptr;
    dev->CreateTexture2D(&d, nullptr, &tex);
    ID3D11RenderTargetView* rtv = nullptr;
    D3D11_RENDER_TARGET_VIEW_DESC rd = {};
    rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    dev->CreateRenderTargetView(tex, &rd, &rtv);
    std::vector<unsigned> block(200 * 200);
    // the tone
    std::vector<short> tone(48000 * 2);
    for (int i = 0; i < 48000; ++i) { tone[2 * i] = tone[2 * i + 1] = static_cast<short>(1500.0 * std::sin(6.2831853 * 440.0 * i / 48000.0)); }
    WAVEFORMATEX wf = { WAVE_FORMAT_PCM, 2, 48000, 192000, 4, 16, 0 };
    HWAVEOUT wo = nullptr;
    WAVEHDR h = {};
    h.lpData = reinterpret_cast<LPSTR>(tone.data()); h.dwBufferLength = static_cast<DWORD>(tone.size() * 2); h.dwFlags = WHDR_BEGINLOOP | WHDR_ENDLOOP; h.dwLoops = 1000;
    if (waveOutOpen(&wo, WAVE_MAPPER, &wf, 0, 0, 0) == MMSYSERR_NOERROR) { waveOutPrepareHeader(wo, &h, sizeof(h)); waveOutWrite(wo, &h, sizeof(h)); }
    LARGE_INTEGER q, a, b;
    QueryPerformanceFrequency(&q);
    double worst = 0.0, sum = 0.0;
    int n = 0;
    const ULONGLONG t0 = GetTickCount64();
    for (int i = 0; GetTickCount64() - t0 < 27000; ++i) {
        dlvr::ClipPoll();
        dlvr::ClipPress();                              // B hammered all the time
        const float grey[4] = { 0.2158605f, 0.2158605f, 0.2158605f, 1.0f };   // = 128 in the picture
        ctx->ClearRenderTargetView(rtv, grey);
        for (unsigned& c : block) { c = 0xFF0000FFu; }   // a pure red block that runs from left to right
        const UINT x = 250 + static_cast<UINT>(i * 16 % 1900);
        const D3D11_BOX box = { x, 1000, 0, x + 200, 1200, 1 };
        ctx->UpdateSubresource(tex, 0, &box, block.data(), 800, 0);
        QueryPerformanceCounter(&a);
        dlvr::ClipImage(tex, tex);
        QueryPerformanceCounter(&b);
        const double ms = 1000.0 * static_cast<double>(b.QuadPart - a.QuadPart) / static_cast<double>(q.QuadPart);
        if (i > 5) { worst = ms > worst ? ms : worst; sum += ms; ++n; }
        ctx->Flush();
        const double next = static_cast<double>(i + 1) * 1000.0 / 66.0;
        while (static_cast<double>(GetTickCount64() - t0) < next) { Sleep(1); }
    }
    std::printf("the render thread's part: %.3f ms on average, %.1f ms at worst (making the textures)\n", sum / n, worst);
    return 0;
}
