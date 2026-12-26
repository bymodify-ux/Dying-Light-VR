// clip.cpp - see clip.h. The render thread only asks the GPU for work (cut out, scale and turn to NV12 with the video processor, which leaves the game's own
// pipeline state alone) and never waits for it; the clip's own thread copies the finished pictures out, takes the game's sound, encodes and writes the file.
//   a slot of the ring: kFree -> kAsked (render: the GPU copies into it) -> kMapped (render: it is readable) -> kRead (clip thread: copied out) -> kFree (render)
#include "clip.h"
#include "clip_logic.h"

#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "controllers.h"   // PulseController
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

bool VideoButton = false;

namespace {

template <class T> void Drop(T*& p) { if (p) { p->Release(); p = nullptr; } }
double Clock()
{
    static const double f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return 1.0 / static_cast<double>(q.QuadPart); }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * f;
}

enum Phase { kIdle, kOpening, kRolling, kClosing };     // kClosing: the clip's thread is done with the ring, the render thread clears it away
std::atomic<int> g_phase{ kIdle };
std::atomic<double> g_t0{ 0.0 };                        // Clock() at the first picture; 0 = none yet
std::atomic<const char*> g_why{ nullptr };              // the render thread could not do it
std::atomic<int> g_lost{ 0 };                           // pictures left out: the ring was full
clip::Gate g_gate;                                      // pad thread
std::atomic<bool> g_endOk{ false };                     // the HUD (ClipHud): the last clip was saved
std::atomic<unsigned long long> g_endMs{ 0 };           // ... and when its thread ended
std::atomic<int> g_say{ 0 };                            // 1 = it runs, 2 = it is over

constexpr int kRing = 16;                              // 3 MB each: a quarter of a second, the encoder starts slowly
enum SlotState { kFree, kAsked, kMapped, kRead };
struct Slot { std::atomic<int> st{ kFree }; ID3D11Texture2D* tex = nullptr; const BYTE* px = nullptr; UINT pitch = 0; double t = 0.0; } g_ring[kRing];

// ---- the render thread's own ----
struct Gpu {
    void* chain = nullptr;
    ID3D11VideoDevice* vd = nullptr;
    ID3D11VideoContext* vc = nullptr;
    ID3D11VideoProcessorEnumerator* en = nullptr;
    ID3D11VideoProcessor* vp = nullptr;
    ID3D11Texture2D *cut = nullptr, *nv12 = nullptr;
    ID3D11VideoProcessorInputView* in = nullptr;
    ID3D11VideoProcessorOutputView* out = nullptr;
    clip::Part part{};
    clip::Pace pace;
    unsigned ask = 0, map = 0, back = 0;
} g_gpu;

void ClearGpu(ID3D11DeviceContext* ctx)
{
    for (Slot& s : g_ring) {
        const int st = s.st.load();
        if (ctx && s.tex && (st == kMapped || st == kRead)) { ctx->Unmap(s.tex, 0); }
        Drop(s.tex);
        s.px = nullptr;
        s.st = kFree;
    }
    Drop(g_gpu.in); Drop(g_gpu.out); Drop(g_gpu.vp); Drop(g_gpu.en); Drop(g_gpu.cut); Drop(g_gpu.nv12); Drop(g_gpu.vc); Drop(g_gpu.vd);
    g_gpu = Gpu{};
}

const char* MakeGpu(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* image)
{
    D3D11_TEXTURE2D_DESC d = {};
    image->GetDesc(&d);
    if (d.SampleDesc.Count != 1 || d.ArraySize != 1) { return "the image is of a kind it does not know"; }
    DXGI_FORMAT f;
    switch (d.Format) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: f = DXGI_FORMAT_R8G8B8A8_UNORM; break;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: f = DXGI_FORMAT_B8G8R8A8_UNORM; break;
    default: return "the image's colours are of a kind it does not know";
    }
    g_gpu.part = clip::PartOf(static_cast<int>(d.Width), static_cast<int>(d.Height));
    if (FAILED(dev->QueryInterface(IID_PPV_ARGS(&g_gpu.vd))) || FAILED(ctx->QueryInterface(IID_PPV_ARGS(&g_gpu.vc)))) { return "the graphics driver has no video part"; }
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC c = {};
    c.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
    c.InputFrameRate = c.OutputFrameRate = { clip::kFps, 1 };
    c.InputWidth = g_gpu.part.w; c.InputHeight = g_gpu.part.h;
    c.OutputWidth = clip::kW; c.OutputHeight = clip::kH;
    c.Usage = D3D11_VIDEO_USAGE_OPTIMAL_SPEED;
    if (FAILED(g_gpu.vd->CreateVideoProcessorEnumerator(&c, &g_gpu.en)) || FAILED(g_gpu.vd->CreateVideoProcessor(g_gpu.en, 0, &g_gpu.vp))) { return "no video processor"; }
    D3D11_TEXTURE2D_DESC t = {};
    t.Width = g_gpu.part.w; t.Height = g_gpu.part.h; t.MipLevels = t.ArraySize = 1; t.SampleDesc.Count = 1;
    t.Format = f;
    t.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(dev->CreateTexture2D(&t, nullptr, &g_gpu.cut))) { return "no texture for the picture"; }
    t.Width = clip::kW; t.Height = clip::kH; t.Format = DXGI_FORMAT_NV12; t.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(dev->CreateTexture2D(&t, nullptr, &g_gpu.nv12))) { return "no NV12 texture"; }
    t.Usage = D3D11_USAGE_STAGING; t.BindFlags = 0; t.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    for (Slot& s : g_ring) { if (FAILED(dev->CreateTexture2D(&t, nullptr, &s.tex))) { return "no texture to read back"; } }
    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC iv = {};
    iv.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ov = {};
    ov.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
    if (FAILED(g_gpu.vd->CreateVideoProcessorInputView(g_gpu.cut, g_gpu.en, &iv, &g_gpu.in)) ||
        FAILED(g_gpu.vd->CreateVideoProcessorOutputView(g_gpu.nv12, g_gpu.en, &ov, &g_gpu.out))) { return "the video processor does not take the picture"; }
    D3D11_VIDEO_PROCESSOR_COLOR_SPACE rgb = {}, yuv = {};
    rgb.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
    yuv.YCbCr_Matrix = 1;                               // BT.709
    yuv.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
    g_gpu.vc->VideoProcessorSetStreamColorSpace(g_gpu.vp, 0, &rgb);
    g_gpu.vc->VideoProcessorSetOutputColorSpace(g_gpu.vp, &yuv);
    g_gpu.vc->VideoProcessorSetStreamAutoProcessingMode(g_gpu.vp, 0, FALSE);
    g_gpu.vc->VideoProcessorSetStreamFrameFormat(g_gpu.vp, 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
    return nullptr;
}

// ---- the game's sound: this process' own, nothing else that plays on the PC ----
struct Ready : IActivateAudioInterfaceCompletionHandler, IAgileObject {
    LONG refs = 1;
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    virtual ~Ready() { CloseHandle(ev); }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override { const LONG n = InterlockedDecrement(&refs); if (!n) { delete this; } return n; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override
    {
        if (id == __uuidof(IUnknown) || id == __uuidof(IActivateAudioInterfaceCompletionHandler)) { *out = static_cast<IActivateAudioInterfaceCompletionHandler*>(this); }
        else if (id == __uuidof(IAgileObject)) { *out = static_cast<IAgileObject*>(this); }
        else { *out = nullptr; return E_NOINTERFACE; }
        AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation*) override { SetEvent(ev); return S_OK; }
};

struct Sound { IAudioClient* ac = nullptr; IAudioCaptureClient* cap = nullptr; };
const char* OpenSound(Sound& s)
{
    using Fn = HRESULT(STDAPICALLTYPE*)(LPCWSTR, REFIID, PROPVARIANT*, IActivateAudioInterfaceCompletionHandler*, IActivateAudioInterfaceAsyncOperation**);
    const HMODULE dll = LoadLibraryW(L"Mmdevapi.dll");
    const Fn activate = dll ? reinterpret_cast<Fn>(GetProcAddress(dll, "ActivateAudioInterfaceAsync")) : nullptr;
    if (!activate) { return "this Windows cannot record one program's sound"; }
    AUDIOCLIENT_ACTIVATION_PARAMS p = {};
    p.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    p.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
    p.ProcessLoopbackParams.TargetProcessId = GetCurrentProcessId();
    PROPVARIANT pv = {};
    pv.vt = VT_BLOB;
    pv.blob.cbSize = sizeof(p);
    pv.blob.pBlobData = reinterpret_cast<BYTE*>(&p);
    Ready* r = new Ready;
    IActivateAudioInterfaceAsyncOperation* op = nullptr;
    HRESULT hr = activate(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &pv, r, &op);
    if (SUCCEEDED(hr) && WaitForSingleObject(r->ev, 2000) == WAIT_OBJECT_0) {
        HRESULT got = E_FAIL;
        IUnknown* u = nullptr;
        hr = op->GetActivateResult(&got, &u);
        if (SUCCEEDED(hr)) { hr = got; }
        if (SUCCEEDED(hr) && u) { hr = u->QueryInterface(IID_PPV_ARGS(&s.ac)); }
        Drop(u);
    } else if (SUCCEEDED(hr)) { hr = E_FAIL; }
    Drop(op);
    Drop(r);
    if (FAILED(hr) || !s.ac) { return "this Windows cannot record one program's sound"; }
    WAVEFORMATEX f = {};
    f.wFormatTag = WAVE_FORMAT_PCM;
    f.nChannels = 2;
    f.nSamplesPerSec = clip::kHz;
    f.wBitsPerSample = 16;
    f.nBlockAlign = 4;
    f.nAvgBytesPerSec = clip::kHz * 4;
    if (FAILED(s.ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 5000000, 0, &f, nullptr)) || FAILED(s.ac->GetService(IID_PPV_ARGS(&s.cap))) ||
        FAILED(s.ac->Start())) { Drop(s.cap); Drop(s.ac); return "the sound did not start"; }
    return nullptr;
}

// ---- the file ----
struct File { IMFSinkWriter* w = nullptr; DWORD v = 0, a = 0; bool sound = false; };
void VideoType(IMFMediaType* t, const GUID& sub)
{
    t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    t->SetGUID(MF_MT_SUBTYPE, sub);
    t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
    t->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
    t->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
    t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
    MFSetAttributeSize(t, MF_MT_FRAME_SIZE, clip::kW, clip::kH);
    MFSetAttributeRatio(t, MF_MT_FRAME_RATE, clip::kFps, 1);
    MFSetAttributeRatio(t, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
}
void SoundType(IMFMediaType* t, const GUID& sub, UINT32 bytes)
{
    t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    t->SetGUID(MF_MT_SUBTYPE, sub);
    t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, clip::kHz);
    t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, bytes);
}
HRESULT OpenFile(File& f, const wchar_t* path, bool sound, bool hardware)
{
    IMFAttributes* at = nullptr;
    IMFMediaType* t = nullptr;
    MFCreateAttributes(&at, 2);
    at->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);   // else a write waits for the other half (sound / picture) to catch up
    at->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, hardware ? TRUE : FALSE);
    HRESULT hr = MFCreateSinkWriterFromURL(path, nullptr, at, &f.w);
    Drop(at);
    if (SUCCEEDED(hr)) { hr = MFCreateMediaType(&t); }
    if (SUCCEEDED(hr)) {
        VideoType(t, MFVideoFormat_H264);
        t->SetUINT32(MF_MT_AVG_BITRATE, 24000000);
        t->SetUINT32(MF_MT_MPEG2_PROFILE, 100);         // High
        hr = f.w->AddStream(t, &f.v);
    }
    Drop(t);
    if (SUCCEEDED(hr) && SUCCEEDED(hr = MFCreateMediaType(&t))) {
        VideoType(t, MFVideoFormat_NV12);
        t->SetUINT32(MF_MT_DEFAULT_STRIDE, clip::kW);
        hr = f.w->SetInputMediaType(f.v, t, nullptr);
    }
    Drop(t);
    f.sound = sound;
    if (sound && SUCCEEDED(hr) && SUCCEEDED(hr = MFCreateMediaType(&t))) { SoundType(t, MFAudioFormat_AAC, 24000); hr = f.w->AddStream(t, &f.a); }
    Drop(t);
    if (sound && SUCCEEDED(hr) && SUCCEEDED(hr = MFCreateMediaType(&t))) { SoundType(t, MFAudioFormat_PCM, clip::kHz * 4); t->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4); hr = f.w->SetInputMediaType(f.a, t, nullptr); }
    Drop(t);
    if (SUCCEEDED(hr)) { hr = f.w->BeginWriting(); }
    if (FAILED(hr)) { Drop(f.w); }
    return hr;
}
template <class Fill> HRESULT Write(const File& f, DWORD stream, DWORD bytes, LONGLONG at, LONGLONG dur, Fill fill)
{
    IMFMediaBuffer* b = nullptr;
    IMFSample* s = nullptr;
    BYTE* p = nullptr;
    HRESULT hr = MFCreateMemoryBuffer(bytes, &b);
    if (SUCCEEDED(hr) && SUCCEEDED(hr = b->Lock(&p, nullptr, nullptr))) {
        fill(p);
        b->Unlock();
        b->SetCurrentLength(bytes);
        hr = MFCreateSample(&s);
        if (SUCCEEDED(hr)) { s->AddBuffer(b); s->SetSampleTime(at); s->SetSampleDuration(dur); hr = f.w->WriteSample(stream, s); }
    }
    Drop(s);
    Drop(b);
    return hr;
}
void Samples(const File& f, int64_t& pos, const int16_t* from, int64_t n)   // from = null: silence
{
    while (n > 0) {
        const int64_t k = n < clip::kHz / 10 ? n : clip::kHz / 10;
        Write(f, f.a, static_cast<DWORD>(k * 4), pos * 10000000 / clip::kHz, k * 10000000 / clip::kHz, [&](BYTE* p) {
            if (from) { std::memcpy(p, from, static_cast<size_t>(k) * 4); } else { std::memset(p, 0, static_cast<size_t>(k) * 4); }
        });
        pos += k;
        n -= k;
        if (from) { from += 2 * k; }
    }
}

void Roll(const std::wstring& path, const char* name)
{
    Sound snd;
    const char* mute = OpenSound(snd);
    File f;
    bool hw = true;
    HRESULT hr = OpenFile(f, path.c_str(), !mute, true);
    if (FAILED(hr)) { hw = false; hr = OpenFile(f, path.c_str(), !mute, false); }
    if (FAILED(hr)) {
        LOG("[CLIP] %s: *** Windows' video encoder did not start (0x%08X): no clip ***", name, static_cast<unsigned>(hr));
        if (snd.ac) { snd.ac->Stop(); }
        Drop(snd.cap); Drop(snd.ac);
        return;
    }
    g_t0 = 0.0;
    g_why = nullptr;
    g_lost = 0;
    g_phase = kRolling;
    const double from = Clock();
    const int64_t end = static_cast<int64_t>(clip::kClipS * clip::kHz);
    unsigned next = 0;
    int pics = 0;
    int64_t pos = 0, quiet = 0;
    int heard = 0;
    const char* why = nullptr;
    std::vector<int16_t> cut;
    for (;;) {
        const double t0 = g_t0, now = Clock();
        why = g_why;
        if (why) { break; }
        if (t0 == 0.0 && now - from > 5.0) { why = "no finished image came for 5 s"; break; }
        const double el = t0 > 0.0 ? now - t0 : 0.0;
        for (;;) {                                      // the pictures that are there, in order
            Slot& s = g_ring[next % kRing];
            if (s.st != kMapped) { break; }
            hr = Write(f, f.v, clip::kW * clip::kH * 3 / 2, static_cast<LONGLONG>(s.t * 1e7), 10000000 / clip::kFps, [&](BYTE* p) {
                for (int y = 0; y < clip::kH * 3 / 2; ++y) { std::memcpy(p + static_cast<size_t>(y) * clip::kW, s.px + static_cast<size_t>(y) * s.pitch, clip::kW); }   // Y, then UV right under it
            });
            s.st = kRead;
            ++next;
            if (FAILED(hr)) { break; }
            ++pics;
        }
        if (FAILED(hr)) { why = "the encoder stopped"; break; }
        if (snd.cap) {
            UINT32 n = 0;
            while (SUCCEEDED(snd.cap->GetNextPacketSize(&n)) && n) {
                BYTE* p = nullptr;
                DWORD fl = 0;
                UINT64 q = 0;
                if (FAILED(snd.cap->GetBuffer(&p, &n, &fl, nullptr, &q))) { break; }
                if (t0 > 0.0) {
                    const double began = q && !(fl & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) ? static_cast<double>(q) * 1e-7 : now - static_cast<double>(n) / clip::kHz;
                    const clip::Put w = clip::Place(pos, static_cast<int64_t>((began - t0) * clip::kHz), n, end);
                    const int16_t* d = reinterpret_cast<const int16_t*>(p);
                    Samples(f, pos, nullptr, w.silence);
                    quiet += w.silence;
                    for (int64_t i = 0; d && !(fl & AUDCLNT_BUFFERFLAGS_SILENT) && i < 2 * w.n; i += 16) { const int v = d[2 * w.skip + i]; heard = v > heard ? v : -v > heard ? -v : heard; }
                    Samples(f, pos, fl & AUDCLNT_BUFFERFLAGS_SILENT ? nullptr : d + 2 * w.skip, w.n);
                }
                snd.cap->ReleaseBuffer(n);
            }
            // nothing plays: the file waits for neither of its two halves, so the silence is written too
            const int64_t due = static_cast<int64_t>((el - 0.4) * clip::kHz);
            if (t0 > 0.0 && due - pos > clip::kHz / 10 && pos < end) { const int64_t k = (due < end ? due : end) - pos; Samples(f, pos, nullptr, k); quiet += k; }
        }
        if (el > clip::kClipS + 0.15 && (g_ring[next % kRing].st == kFree || el > clip::kClipS + 1.5)) { break; }
        Sleep(3);
    }
    if (snd.ac) { snd.ac->Stop(); }
    if (!why && f.sound && pos < end) { quiet += end - pos; Samples(f, pos, nullptr, end - pos); }
    if (!why && !pics) { why = "not one picture came"; }
    if (!why && FAILED(hr = f.w->Finalize())) { why = "the file could not be finished"; }
    Drop(f.w);
    Drop(snd.cap);
    Drop(snd.ac);
    if (why) {
        DeleteFileW(path.c_str());
        LOG("[CLIP] %s: *** no clip: %s (0x%08X) ***", name, why, static_cast<unsigned>(hr));
        return;
    }
    char sound[160];
    if (mute) { std::snprintf(sound, sizeof(sound), "WITHOUT sound: %s", mute); }
    else { std::snprintf(sound, sizeof(sound), "the game's sound, loudest %d of 32767, %.1f s of it filled with silence", heard, static_cast<double>(quiet) / clip::kHz); }
    g_endOk = true;
    LOG("[CLIP] %s: saved, %d pictures (%d left out: the encoder was behind), %s, %s encoder", name, pics, g_lost.load(), sound, hw ? "graphics card or Windows'" : "Windows' own");
}

struct Job { std::wstring dir; char name[64]; };
DWORD WINAPI Thread(LPVOID p)
{
    Job* j = static_cast<Job*>(p);
    const HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    CreateDirectoryW(j->dir.c_str(), nullptr);
    const HRESULT mf = MFStartup(MF_VERSION);
    if (SUCCEEDED(mf)) {
        std::wstring path = j->dir + L"\\";
        for (const char* c = j->name; *c; ++c) { path += static_cast<wchar_t>(*c); }
        Roll(path + L".mp4", j->name);
        MFShutdown();
    } else { LOG("[CLIP] %s: *** Windows has no Media Foundation (the N edition without its media pack?): no clip ***", j->name); }
    if (SUCCEEDED(ci)) { CoUninitialize(); }
    delete j;
    const bool rolled = g_phase == kRolling;
    g_endMs = GetTickCount64();
    g_phase = rolled ? kClosing : kIdle;
    g_say = 2;
    return 0;
}

}  // namespace

int ClipHud(float* secLeft)
{
    const int ph = g_phase;
    if (ph == kOpening) { return 1; }
    if (ph == kRolling) {
        const double t0 = g_t0;
        if (t0 == 0.0) { return 1; }
        const double left = clip::kClipS - (Clock() - t0);
        if (left <= 0.0) { return 3; }
        if (secLeft) { *secLeft = static_cast<float>(left); }
        return 2;
    }
    const unsigned long long e = g_endMs;
    if (e && GetTickCount64() - e < 2500) { return g_endOk ? 4 : 5; }
    return 0;
}

void ClipPress()
{
    if (g_phase != kIdle || !clip::Press(g_gate, GetTickCount64())) { return; }
    static int s_n = 0;
    Job* j = new Job;
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::snprintf(j->name, sizeof(j->name), "clip_%04d%02d%02d_%02d%02d%02d_%d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, ++s_n);
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (wchar_t* s = wcsrchr(exe, L'\\')) { *s = 0; }
    j->dir = std::wstring(exe) + L"\\DyingLightVR_Videos";
    LOG("[CLIP] %s: B pressed", j->name);
    g_say = 0;
    g_endOk = false;
    g_endMs = 0;
    g_phase = kOpening;
    const HANDLE th = CreateThread(nullptr, 0, Thread, j, 0, nullptr);
    if (th) { CloseHandle(th); return; }
    LOG("[CLIP] *** no thread for it ***");
    delete j;
    g_phase = kIdle;
    clip::Over(g_gate, GetTickCount64());
}

void ClipPoll()
{
    const int say = g_say.exchange(0);
    if (say == 1) { PulseController(kRightHand, 0.6f, 80); }
    if (say != 2) { return; }
    clip::Over(g_gate, GetTickCount64());
    PulseController(kRightHand, 0.9f, 250);             // a long one: it is over
}

void ClipImage(void* chain, ID3D11Texture2D* image)
{
    const int ph = g_phase;
    if (ph == kIdle || ph == kOpening || !image) { return; }
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    image->GetDevice(&dev);
    if (!dev) { return; }
    dev->GetImmediateContext(&ctx);
    if (ph == kClosing) {
        ClearGpu(ctx);
        g_phase = kIdle;
    } else if (!g_why.load()) {
        for (; g_ring[g_gpu.back % kRing].st == kRead; ++g_gpu.back) { Slot& s = g_ring[g_gpu.back % kRing]; ctx->Unmap(s.tex, 0); s.px = nullptr; s.st = kFree; }
        for (; g_ring[g_gpu.map % kRing].st == kAsked; ++g_gpu.map) {
            Slot& s = g_ring[g_gpu.map % kRing];
            D3D11_MAPPED_SUBRESOURCE m = {};
            const HRESULT hr = ctx->Map(s.tex, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
            if (hr == DXGI_ERROR_WAS_STILL_DRAWING) { break; }
            if (FAILED(hr)) { g_why = "the picture could not be read back"; break; }
            s.px = static_cast<const BYTE*>(m.pData);
            s.pitch = m.RowPitch;
            s.st = kMapped;
        }
        const double now = Clock();
        if (!g_gpu.chain) {
            g_gpu.chain = chain;
            const char* bad = MakeGpu(dev, ctx, image);
            if (bad) { g_why = bad; }
            else { LOG("[CLIP] rolling: %d x %d at (%d %d) of the left eye -> %d x %d", g_gpu.part.w, g_gpu.part.h, g_gpu.part.x, g_gpu.part.y, clip::kW, clip::kH); }
        }
        const double t0 = g_t0, t = t0 > 0.0 ? now - t0 : 0.0;
        if (!g_why.load() && chain == g_gpu.chain && t < clip::kClipS && clip::Take(g_gpu.pace, t)) {
            Slot& s = g_ring[g_gpu.ask % kRing];
            if (s.st != kFree) { ++g_lost; } else {
                const D3D11_BOX box = { static_cast<UINT>(g_gpu.part.x), static_cast<UINT>(g_gpu.part.y), 0, static_cast<UINT>(g_gpu.part.x + g_gpu.part.w), static_cast<UINT>(g_gpu.part.y + g_gpu.part.h), 1 };
                ctx->CopySubresourceRegion(g_gpu.cut, 0, 0, 0, 0, image, 0, &box);
                D3D11_VIDEO_PROCESSOR_STREAM st = {};
                st.Enable = TRUE;
                st.pInputSurface = g_gpu.in;
                if (FAILED(g_gpu.vc->VideoProcessorBlt(g_gpu.vp, g_gpu.out, 0, 1, &st))) { g_why = "the video processor failed"; }
                else {
                    ctx->CopyResource(s.tex, g_gpu.nv12);
                    if (t0 == 0.0) { g_t0 = now; g_say = 1; }
                    s.t = t;
                    s.st = kAsked;
                    ++g_gpu.ask;
                }
            }
        }
    }
    ctx->Release();
    dev->Release();
}

}  // namespace dlvr
