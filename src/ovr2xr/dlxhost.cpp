// dlxhost.cpp - DLX layer 2: the plugin host (dlxhost.h). The ABI is src/dlx/dlx_api.h; the pure rules (hook registry, address lines,
// plugin gate) are src/dlx/dlx_logic.h with their tests.
//
// LOADING. At the first local-player update every DLL in <game>\DW\dlx\plugins\ is loaded in name order. DLX_Query must accept the
// host's API version and name itself (DLX_PLUGIN_ACCEPTED); DLX_Load then subscribes / registers. A refusal or a fault unloads it, logged
// with the reason. Plugins are never unloaded otherwise (their callbacks stay registered for the session).
//
// SAFETY. Every call into a plugin is under SEH: a plugin that faults is DISABLED (its callbacks dropped) and named in the log, the game
// goes on. Hooks a plugin installs itself are its own business, but it must ClaimHook the range first: two owners never patch the same
// bytes (the registry refuses and names both).
//
// THE ADDRESS LIBRARY. DW\dlx\addresses.tsv (dlx_logic.h ParseAddressLine): name, build (steam / epic / *), RVA in gamedll, optional
// signature. An entry whose signature does not match the running gamedll is dropped with a log line - a game update makes lookups fail
// loudly instead of patching the wrong bytes.
//
// X0-c (dlx_native_spike, default OFF): CRTTIVoidMethod + CRTTI::AddMethod on the player's IGSObject class, then
// IGSObject::CallMethodIn - does the engine call a method we registered, by its reflection? Log-only: the method writes one line.
#include "dlxhost.h"

#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>

#include "../dlx/dlx_api.h"
#include "../dlx/dlx_logic.h"
#include "../common/log.h"
#include "../common/buildrva.h"
#include "propindex.h"
#include "boneblend.h"   // RigGripWorldRead
#include "physbridge.h"  // the physics plugin seam: vrcore offered, physics bound

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

bool DlxPlugins = true;
bool DlxNativeSpike = false;

namespace {

struct Plugin {
    HMODULE mod = nullptr;
    char name[32] = {};
    uint32_t version = 0;
    bool dead = false;
};
struct Sub { int plugin; uint32_t msg; DLXMessageFn fn; void* ctx; };
struct HitMod { int plugin; DLXHitFn fn; void* ctx; };
struct Task { int plugin; void (*fn)(void*); void* ctx; };

std::vector<Plugin> g_plugins;
std::vector<Sub> g_subs;
std::vector<HitMod> g_hitMods;
std::vector<Task> g_tasks;
dlx::HookRegistry g_hooks;
std::vector<dlx::AddressEntry> g_addr;
bool g_loaded = false;
int g_loading = -1;            // the plugin whose Query / Load is running (callbacks it registers belong to it)
uintptr_t g_player = 0;
DLXInterface g_api{};

bool GameDir(char* out, size_t n)
{
    char exe[MAX_PATH] = {};
    if (!GetModuleFileNameA(nullptr, exe, MAX_PATH)) { return false; }
    char* slash = strrchr(exe, '\\');
    if (!slash) { return false; }
    *slash = 0;
    _snprintf_s(out, n, _TRUNCATE, "%s", exe);
    return true;
}

const char* NameOf(int plugin) { return plugin >= 0 && plugin < static_cast<int>(g_plugins.size()) ? g_plugins[plugin].name : "?"; }

// SEH wrappers: no C++ objects in these frames (C2712).
DWORD SafeTask(void (*fn)(void*), void* ctx)
{
    __try { fn(ctx); return 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return GetExceptionCode(); }
}
DWORD SafeMsg(DLXMessageFn fn, uint32_t msg, const void* data, uint32_t len, void* ctx)
{
    __try { fn(msg, data, len, ctx); return 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return GetExceptionCode(); }
}
DWORD SafeHit(DLXHitFn fn, const DLXHit* h, void* ctx, float* r)
{
    __try { *r = fn(h, ctx); return 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return GetExceptionCode(); }
}
DWORD SafeNative(DLXNativeFn fn, void* obj)
{
    __try { fn(obj); return 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return GetExceptionCode(); }
}
DWORD SafeCallIn(void* fn, const void* gso, const void* method, float delay)
{
    using CallIn = void (*)(const void*, const void*, float);
    __try { reinterpret_cast<CallIn>(fn)(gso, method, delay); return 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return GetExceptionCode(); }
}

void Kill(int plugin, const char* where, DWORD code)
{
    if (plugin < 0 || plugin >= static_cast<int>(g_plugins.size()) || g_plugins[plugin].dead) { return; }
    g_plugins[plugin].dead = true;
    LOG("[DLX] *** plugin '%s' FAULTED in %s (exception 0x%08lX) - DISABLED for this session, its callbacks are dropped ***",
        g_plugins[plugin].name, where, code);
}

// ---- the interface ----
void ApiLog(const char* plugin, const char* fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf_s(buf, sizeof(buf), _TRUNCATE, fmt ? fmt : "", ap);
    va_end(ap);
    LOG("[DLX:%s] %s", plugin ? plugin : "?", buf);
}

int ApiSubscribe(uint32_t msg, DLXMessageFn fn, void* ctx)
{
    if (!fn || g_loading < 0 || g_subs.size() >= 256) { return 0; }
    g_subs.push_back(Sub{ g_loading, msg, fn, ctx });
    return 1;
}

int ApiQueueTask(void (*fn)(void*), void* ctx)
{
    if (!fn || g_tasks.size() >= 1024) { return 0; }
    g_tasks.push_back(Task{ g_loading, fn, ctx });   // from a callback: g_loading is that plugin (set around every call)
    return 1;
}

void* ApiEngineExport(const char* decorated)
{
    if (!decorated) { return nullptr; }
    const char* mods[] = { "engine_x64_rwdi.dll", "gamedll_x64_rwdi.dll", "filesystem_x64_rwdi.dll" };
    for (const char* m : mods) {
        if (HMODULE h = GetModuleHandleA(m)) {
            if (FARPROC p = GetProcAddress(h, decorated)) { return reinterpret_cast<void*>(p); }
        }
    }
    return nullptr;
}

uintptr_t ApiAddressOf(const char* name)
{
    if (!name) { return 0; }
    const auto gd = reinterpret_cast<uintptr_t>(GetModuleHandleA("gamedll_x64_rwdi.dll"));
    if (!gd) { return 0; }
    for (const auto& e : g_addr) {
        if (strcmp(e.name, name) == 0) { return gd + e.rva; }
    }
    return 0;
}

int ApiClaimHook(const char* owner, uintptr_t target, uint32_t len)
{
    const dlx::HookRange* c = nullptr;
    const int r = g_hooks.Claim(owner, target, len, &c);
    if (r == 0 && c) {
        LOG("[DLX] hook REFUSED: '%s' asked for %p+%u, which '%s' already patches (%p+%u) - two owners never patch the same bytes",
            owner, reinterpret_cast<void*>(target), len, c->owner, reinterpret_cast<void*>(c->start), c->len);
    }
    return r == 1 ? 1 : 0;
}

void ApiReleaseHook(const char* owner, uintptr_t target) { g_hooks.Release(owner, target); }

int ApiHandPose(int hand, float pos[3], float rot[9])
{
    if (hand < 0 || hand > 1 || !pos || !rot) { return 0; }
    long long q = 0;
    return RigGripWorldRead(hand, pos, rot, &q) ? 1 : 0;
}

int ApiPropsNear(const float p[3], float r, uint32_t mask, DLXProp* out, int max)
{
    if (!p || !out || max <= 0) { return 0; }
    PropHit hits[64];
    const int n = PropIndexNear(p, r, mask, hits, std::min(max, 64));
    for (int i = 0; i < n; ++i) {
        DLXProp& d = out[i];
        d.obj = hits[i].obj;
        d.kind = hits[i].kind;
        d.dist = hits[i].dist;
        d.mass = hits[i].mass;
        d.massGuessed = hits[i].massGuessed ? 1 : 0;
        d.mesh = hits[i].mesh;
        for (int k = 0; k < 3; ++k) {
            d.closest[k] = hits[i].closest[k];
            d.wmn[k] = hits[i].wmn[k];
            d.wmx[k] = hits[i].wmx[k];
        }
    }
    return n;
}

int ApiOnHit(DLXHitFn fn, void* ctx)
{
    if (!fn || g_loading < 0 || g_hitMods.size() >= 64) { return 0; }
    g_hitMods.push_back(HitMod{ g_loading, fn, ctx });
    return 1;
}

// ---- X0-c: native methods through the engine's reflection ----
using GetRttiFn = const void* (*)(const void* gso);                                  // IGSObject::GetRTTI (virtual; the export's body)
using VoidMethodCtor = void* (*)(void* self, void* rtti, const char* name, void (*fn)(void*));
using AddMethodFn = void (*)(void* rtti, const void* method);
using FindMethodFn = const void* (*)(const void* rtti, const char* name);
using CallInFn = void (*)(const void* gso, const void* method, float delay);
constexpr size_t kGsoOff = 40;   // the player's IGSObject (bodygrab.cpp kGsoOff)

struct Native { char name[48]; DLXNativeFn fn; const void* method; };
std::vector<Native> g_natives;   // reserved once (g_nextNative points into it)
int g_nativeFired = 0;

// One trampoline per registered method is not possible without codegen; the engine passes the object only, so every native shares
// this entry and the most recently SCHEDULED name decides which plugin function runs (enough for the spike; X1 generates thunks).
volatile const Native* g_nextNative = nullptr;
void NativeEntry(void* obj)
{
    const Native* n = const_cast<const Native*>(g_nextNative);
    ++g_nativeFired;
    LOG("[DLX] X0-c: the ENGINE CALLED native '%s' on %p (call #%d) - reflection-registered methods work", n ? n->name : "?", obj,
        g_nativeFired);
    if (n && n->fn && SafeNative(n->fn, obj)) { LOG("[DLX] *** native '%s' faulted ***", n->name); }
}

const void* PlayerRtti(const void** gsoOut)
{
    HMODULE e = GetModuleHandleA("engine_x64_rwdi.dll");
    auto get = e ? reinterpret_cast<GetRttiFn>(GetProcAddress(e, "?GetRTTI@IGSObject@@UEBAPEBVCRTTI@@XZ")) : nullptr;
    if (!get || !g_player) { return nullptr; }
    const void* gso = reinterpret_cast<const void*>(g_player + kGsoOff);
    *gsoOut = gso;
    __try { return get(gso); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

int RegisterNativeSeh(void* rtti, const char* name, const void** methodOut)
{
    HMODULE e = GetModuleHandleA("engine_x64_rwdi.dll");
    auto ctor = reinterpret_cast<VoidMethodCtor>(
        GetProcAddress(e, "??0CRTTIVoidMethod@@QEAA@PEAVCRTTI@@PEBDP6AXPEAVCRTTIObject@@@Z@Z"));
    auto add = reinterpret_cast<AddMethodFn>(GetProcAddress(e, "?AddMethod@CRTTI@@QEAAXPEBVCRTTIMethod@@@Z"));
    auto find = reinterpret_cast<FindMethodFn>(GetProcAddress(e, "?FindMethod@CRTTI@@QEBAPEBVCRTTIMethod@@PEBD@Z"));
    if (!ctor || !add || !find) { return -1; }
    __try {
        if (find(rtti, name)) { return 0; }
        // the method object lives forever (the class keeps a pointer); its size is not exported - 512 zeroed bytes is generous
        void* mem = VirtualAlloc(nullptr, 512, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!mem) { return -1; }
        char* keep = static_cast<char*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!keep) { return -1; }
        strncpy_s(keep, 64, name, _TRUNCATE);   // the engine may keep the name pointer
        ctor(mem, rtti, keep, &NativeEntry);
        const void* m = find(rtti, keep);
        if (!m) {
            add(rtti, mem);
            m = find(rtti, keep);
        }
        *methodOut = m;
        return m ? 1 : -2;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -3; }
}

int ApiRegisterPlayerMethod(const char* name, DLXNativeFn fn)
{
    if (!name || !*name || strlen(name) >= 48 || !fn) { return 0; }
    if (!DlxNativeSpike) {
        LOG("[DLX] RegisterPlayerMethod('%s') refused: dlx_native_spike is off (experimental)", name);
        return 0;
    }
    const void* gso = nullptr;
    void* rtti = const_cast<void*>(PlayerRtti(&gso));
    if (!rtti) {
        LOG("[DLX] RegisterPlayerMethod('%s'): *** no player class (no player yet, or IGSObject::GetRTTI unavailable) ***", name);
        return 0;
    }
    const void* m = nullptr;
    const int r = RegisterNativeSeh(rtti, name, &m);
    LOG("[DLX] X0-c: RegisterPlayerMethod('%s') on CRTTI %p -> %s (method %p)", name, rtti,
        r == 1 ? "REGISTERED" : r == 0 ? "REFUSED - the class already has that name" : r == -1 ? "*** exports missing ***" :
        r == -2 ? "*** added but FindMethod does not see it ***" : "*** FAULTED ***", m);
    if (r != 1) { return 0; }
    if (g_natives.capacity() < 64) { g_natives.reserve(64); }
    if (g_natives.size() >= 64) { return 0; }
    Native n{};
    strncpy_s(n.name, name, _TRUNCATE);
    n.fn = fn;
    n.method = m;
    g_natives.push_back(n);
    return 1;
}

int ApiCallPlayerMethodIn(const char* name, float delay)
{
    if (!name || !g_player) { return 0; }
    HMODULE e = GetModuleHandleA("engine_x64_rwdi.dll");
    auto callIn = reinterpret_cast<CallInFn>(GetProcAddress(e, "?CallMethodIn@IGSObject@@QEBAXPEBVCRTTIVoidMethod@@M@Z"));
    if (!callIn) { return 0; }
    for (size_t i = 0; i < g_natives.size(); ++i) {
        const Native& n = g_natives[i];
        if (strcmp(n.name, name) != 0) { continue; }
        g_nextNative = &n;
        if (SafeCallIn(reinterpret_cast<void*>(callIn), reinterpret_cast<const void*>(g_player + kGsoOff), n.method, delay)) {
            LOG("[DLX] *** CallMethodIn('%s') FAULTED ***", name);
            return 0;
        }
        return 1;
    }
    return 0;
}

// ---- services ----
struct Service { char name[32]; uint32_t version; const void* table; int plugin; };
std::vector<Service> g_services;

int ApiProvideService(const char* name, uint32_t version, const void* table)
{
    if (!name || !*name || strlen(name) >= 32 || !table) { return 0; }
    for (const Service& s : g_services) {
        if (strcmp(s.name, name) == 0) {
            LOG("[DLX] service '%s' v%u REFUSED for '%s': '%s' already offers it", name, version, NameOf(g_loading), NameOf(s.plugin));
            return 0;
        }
    }
    Service s{};
    strncpy_s(s.name, name, _TRUNCATE);
    s.version = version;
    s.table = table;
    s.plugin = g_loading;
    g_services.push_back(s);
    LOG("[DLX] service '%s' v%u offered by %s", name, version, g_loading >= 0 ? NameOf(g_loading) : "the VR mod");
    if (strcmp(name, "physics") == 0 && version == kPhysicsVersion &&
        static_cast<const PhysicsV1*>(table)->size == sizeof(PhysicsV1)) {
        PhysHostBind(static_cast<const PhysicsV1*>(table));   // from here the layer's physics entry points reach the plugin
    }
    return 1;
}

const void* ApiGetService(const char* name, uint32_t version)
{
    if (!name) { return nullptr; }
    for (const Service& s : g_services) {
        if (strcmp(s.name, name) == 0) { return s.version == version ? s.table : nullptr; }
    }
    return nullptr;
}

// ---- loading ----
void LoadAddresses(const char* gameDir)
{
    char path[MAX_PATH];
    _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\DW\\dlx\\addresses.tsv", gameDir);
    FILE* f = nullptr;
    if (fopen_s(&f, path, "r") != 0 || !f) { return; }
    const auto gd = reinterpret_cast<const uint8_t*>(GetModuleHandleA("gamedll_x64_rwdi.dll"));
    const buildrva::Build b = buildrva::ModuleBuild(buildrva::kGamedll);
    const char* build = b == buildrva::kSteam ? "steam" : b == buildrva::kEgl ? "epic" : "unknown";
    char line[512];
    int ok = 0, bad = 0, other = 0;
    while (fgets(line, sizeof(line), f)) {
        dlx::AddressEntry e;
        if (!dlx::ParseAddressLine(line, e)) { continue; }
        if (!dlx::BuildMatches(e, build)) { ++other; continue; }
        bool sig = true;
        if (e.sigLen && gd) {
            __try { sig = dlx::SignatureMatches(e, gd + e.rva); } __except (EXCEPTION_EXECUTE_HANDLER) { sig = false; }
        }
        if (!sig) {
            LOG("[DLX] address '%s' (+%llX): *** signature does NOT match this gamedll - dropped ***", e.name,
                static_cast<unsigned long long>(e.rva));
            ++bad;
            continue;
        }
        g_addr.push_back(e);
        ++ok;
    }
    fclose(f);
    LOG("[DLX] address library %s: %d address(es) for build '%s', %d signature mismatch(es), %d for other builds", path, ok, build, bad,
        other);
}

using QueryFn = DLXQueryFn;
using LoadFn = DLXLoadFn;
int CallQuery(QueryFn q, DLXPluginInfo* info, DWORD* code)
{
    __try { return q(&g_api, info); } __except (EXCEPTION_EXECUTE_HANDLER) { *code = GetExceptionCode(); return -1; }
}
int CallLoad(LoadFn l, DWORD* code)
{
    __try { return l(&g_api); } __except (EXCEPTION_EXECUTE_HANDLER) { *code = GetExceptionCode(); return -1; }
}

void DropCallbacksOf(int plugin)
{
    g_subs.erase(std::remove_if(g_subs.begin(), g_subs.end(), [plugin](const Sub& s) { return s.plugin == plugin; }), g_subs.end());
    g_hitMods.erase(std::remove_if(g_hitMods.begin(), g_hitMods.end(), [plugin](const HitMod& s) { return s.plugin == plugin; }),
                    g_hitMods.end());
}

void LoadAll()
{
    g_api.apiVersion = DLX_API_VERSION;
    g_api.size = sizeof(DLXInterface);
    g_api.Log = &ApiLog;
    g_api.Subscribe = &ApiSubscribe;
    g_api.QueueTask = &ApiQueueTask;
    g_api.EngineExport = &ApiEngineExport;
    g_api.AddressOf = &ApiAddressOf;
    g_api.ClaimHook = &ApiClaimHook;
    g_api.ReleaseHook = &ApiReleaseHook;
    g_api.HandPose = &ApiHandPose;
    g_api.PropsNear = &ApiPropsNear;
    g_api.OnHit = &ApiOnHit;
    g_api.RegisterPlayerMethod = &ApiRegisterPlayerMethod;
    g_api.CallPlayerMethodIn = &ApiCallPlayerMethodIn;
    g_api.ProvideService = &ApiProvideService;
    g_api.GetService = &ApiGetService;
    ApiProvideService("vrcore", kVrCoreVersion, PhysHostVrCore());   // the VR mod's own service, before any plugin asks

    char gameDir[MAX_PATH];
    if (!GameDir(gameDir, sizeof(gameDir))) { return; }
    LoadAddresses(gameDir);
    char dir[MAX_PATH];
    _snprintf_s(dir, sizeof(dir), _TRUNCATE, "%s\\DW\\dlx\\plugins", gameDir);
    std::vector<std::string> dlls;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((std::string(dir) + "\\*.dll").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { dlls.push_back(fd.cFileName); }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    std::sort(dlls.begin(), dlls.end());
    if (dlls.empty()) {
        LOG("[DLX] host %u up: no plugins in %s", DLX_API_VERSION, dir);
        return;
    }
    for (const std::string& file : dlls) {
        if (_stricmp(file.c_str(), "dlx_physics.dll") == 0 && !PhysicsSystem) {
            LOG("[DLX] plugin %s: physics_system is OFF (launcher) - not loaded; the VR mod runs without the physics system", file.c_str());
            continue;
        }
        const std::string full = std::string(dir) + "\\" + file;
        HMODULE m = LoadLibraryExA(full.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!m) {
            LOG("[DLX] plugin %s: *** LoadLibrary failed (error %lu) ***", file.c_str(), GetLastError());
            continue;
        }
        auto q = reinterpret_cast<QueryFn>(reinterpret_cast<void*>(GetProcAddress(m, "DLX_Query")));
        auto l = reinterpret_cast<LoadFn>(reinterpret_cast<void*>(GetProcAddress(m, "DLX_Load")));
        if (!q || !l) {
            LOG("[DLX] plugin %s: *** not a DLX plugin (no DLX_Query / DLX_Load export) - unloaded ***", file.c_str());
            FreeLibrary(m);
            continue;
        }
        const int idx = static_cast<int>(g_plugins.size());
        g_plugins.push_back(Plugin{});
        g_plugins[idx].mod = m;
        DLXPluginInfo info{};
        DWORD code = 0;
        g_loading = idx;
        const int qr = CallQuery(q, &info, &code);
        const bool accepted = qr == 1 && dlx::PluginAccepted(DLX_API_VERSION, info.infoVersion, info.name);
        if (accepted) { strncpy_s(g_plugins[idx].name, info.name, _TRUNCATE); }
        int lr = 0;
        if (accepted) { lr = CallLoad(l, &code); }
        g_loading = -1;
        if (!accepted || lr != 1) {
            LOG("[DLX] plugin %s: *** %s - unloaded ***", file.c_str(),
                qr < 0 ? "DLX_Query FAULTED" : !accepted ? "DLX_Query refused or gave bad info (infoVersion 1, a name under 32 chars)"
                : lr < 0 ? "DLX_Load FAULTED" : "DLX_Load returned failure");
            DropCallbacksOf(idx);
            g_plugins[idx].dead = true;
            g_plugins[idx].mod = nullptr;
            FreeLibrary(m);
            continue;
        }
        g_plugins[idx].version = info.version;
        LOG("[DLX] plugin '%s' v%u LOADED from %s", info.name, info.version, file.c_str());
    }
}

void Send(uint32_t msg, const void* data, uint32_t len)
{
    for (const Sub& s : g_subs) {
        if (s.msg != msg || g_plugins[s.plugin].dead) { continue; }
        g_loading = s.plugin;
        if (const DWORD c = SafeMsg(s.fn, msg, data, len, s.ctx)) { Kill(s.plugin, "a message", c); }
    }
    g_loading = -1;
}

void NativeSpikeTick()
{
    static int stage = 0;
    static ULONGLONG at = 0;
    if (!DlxNativeSpike || stage >= 2 || !g_player) { return; }
    const ULONGLONG now = GetTickCount64();
    if (stage == 0) {
        if (!at) { at = now + 10000; }   // 10 s into play: the level is up
        if (now < at) { return; }
        stage = 1;
        if (!ApiRegisterPlayerMethod("DlxSpikeProbe", [](void* o) { LOG("[DLX] X0-c: DlxSpikeProbe ran (object %p)", o); })) {
            stage = 2;
            return;
        }
        const int r = ApiCallPlayerMethodIn("DlxSpikeProbe", 1.0f);
        LOG("[DLX] X0-c: CallMethodIn(DlxSpikeProbe, 1 s) %s - a 'the ENGINE CALLED' line within ~1 s says it works", r ? "SCHEDULED"
            : "*** FAILED ***");
        at = now + 5000;
        return;
    }
    if (now >= at) {
        stage = 2;
        if (!g_nativeFired) { LOG("[DLX] X0-c: *** 5 s later the engine never called DlxSpikeProbe *** - reflection methods need more RE"); }
    }
}

}  // namespace

void DlxTick(uintptr_t player)
{
    if (player != g_player) {
        g_player = player;
        if (g_loaded && player) { Send(DLX_MSG_PLAYER_CHANGED, &g_player, sizeof(g_player)); }
    }
    if (!g_loaded) {
        g_loaded = true;
        if (DlxPlugins) {
            LoadAll();
            Send(DLX_MSG_PLUGINS_LOADED, nullptr, 0);
            LOG("[DLX] physics system: %s", PhysHostLoaded() ? "PLUGGED IN (dlx_physics.dll)" : PhysicsSystem
                ? "*** NOT loaded - DW\\dlx\\plugins\\dlx_physics.dll is missing or refused (see above) ***" : "off (physics_system)");
        } else {
            LOG("[DLX] dlx_plugins is off - no plugins loaded (the physics system included)");
        }
        if (DlxNativeSpike) { LOG("[DLX] X0-c (dlx_native_spike) armed: the probe runs 10 s into play"); }
    }
    NativeSpikeTick();
    if (!g_tasks.empty()) {
        std::vector<Task> run;
        run.swap(g_tasks);
        for (const Task& t : run) {
            if (t.plugin >= 0 && g_plugins[t.plugin].dead) { continue; }
            g_loading = t.plugin;
            if (const DWORD c = SafeTask(t.fn, t.ctx)) { Kill(t.plugin, "a task", c); }
        }
        g_loading = -1;
    }
    if (!g_subs.empty()) {
        static LARGE_INTEGER last{}, freq{};
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        if (!freq.QuadPart) { QueryPerformanceFrequency(&freq); }
        const float dt = last.QuadPart ? static_cast<float>(static_cast<double>(now.QuadPart - last.QuadPart) / freq.QuadPart) : 0.0f;
        last = now;
        Send(DLX_MSG_FRAME, &dt, sizeof(dt));
    }
}

float DlxHit(int hand, const char* mesh, int feature, float speed, float energy, float physical, float multiplier)
{
    if (g_hitMods.empty()) { return multiplier; }
    DLXHit h{};
    h.hand = hand;
    h.weapon = mesh ? mesh : "";
    h.feature = feature;
    h.speed = speed;
    h.energy = energy;
    h.physical = physical;
    h.multiplier = multiplier;
    for (const HitMod& m : g_hitMods) {
        if (g_plugins[m.plugin].dead) { continue; }
        g_loading = m.plugin;
        float r = h.multiplier;
        if (const DWORD c = SafeHit(m.fn, &h, m.ctx, &r)) { Kill(m.plugin, "a hit modifier", c); r = h.multiplier; }
        if (r == r && r >= 0.0f && r <= 50.0f) { h.multiplier = r; }   // NaN / absurd values are ignored
    }
    g_loading = -1;
    return h.multiplier;
}

}  // namespace dlvr
