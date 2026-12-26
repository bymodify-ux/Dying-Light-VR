// physhost.cpp - the LAYER's side of the physics plugin seam (physbridge.h): the physics settings (owned here), the vrcore table the
// plugin calls the layer through, and the layer's copies of the physics entry points - each forwards to the plugin, or gives the
// "not loaded" value of physics_fns.inc (the VR mod without the physics system: nothing grabbed by physics, the game's own damage).
#include "physbridge.h"

#include <windows.h>
#include <cstring>

#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

#define PHYS_SET(type, name, def) type name = def;
#include "physsettings.inc"
#undef PHYS_SET

bool PhysicsSystem = true;

namespace {

const PhysicsV1* volatile g_phys = nullptr;

VrCoreV1 MakeVrCore()
{
    VrCoreV1 t{};
    t.size = sizeof(VrCoreV1);
#define VRCORE_FN(ret, name, params, args) t.name = &::dlvr::name;
#include "vrcore_fns.inc"
#undef VRCORE_FN
    t.FootTrackers = &FootTrackers;
#define PHYS_SET(type, name, def) t.name = &::dlvr::name;
#include "physsettings.inc"
#undef PHYS_SET
    return t;
}
const VrCoreV1 g_vrcore = MakeVrCore();

}  // namespace

namespace {
int PhysFault(EXCEPTION_POINTERS* ep, const char* entry)
{
    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION && code != EXCEPTION_INT_DIVIDE_BY_ZERO &&
        code != EXCEPTION_PRIV_INSTRUCTION && code != EXCEPTION_IN_PAGE_ERROR && code != EXCEPTION_DATATYPE_MISALIGNMENT) {
        return EXCEPTION_CONTINUE_SEARCH;   // not ours to swallow (C++ exceptions, breakpoints, stack overflow)
    }
    const auto a = reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress);
    HMODULE m = nullptr;
    char mod[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(a), &m) && m) {
        GetModuleFileNameA(m, mod, MAX_PATH);
    }
    const char* leaf = strrchr(mod, '\\');
    g_phys = nullptr;   // off for the session: every entry point gives its "not loaded" value from here
    LOG("[DLX] *** the PHYSICS SYSTEM FAULTED in %s (exception 0x%08lX at %s+0x%llX, %s 0x%llX) - it is switched OFF for this session; "
        "the VR mod carries on without it. dlvr_crash.log has the call stack. ***", entry, code, leaf ? leaf + 1 : mod,
        static_cast<unsigned long long>(a - reinterpret_cast<uintptr_t>(m)),
        ep->ExceptionRecord->NumberParameters >= 2 && ep->ExceptionRecord->ExceptionInformation[0] == 1 ? "writing" : "reading",
        ep->ExceptionRecord->NumberParameters >= 2 ? static_cast<unsigned long long>(ep->ExceptionRecord->ExceptionInformation[1]) : 0ull);
    return EXCEPTION_EXECUTE_HANDLER;
}
}  // namespace

const VrCoreV1* PhysHostVrCore() { return &g_vrcore; }
void PhysHostBind(const PhysicsV1* t) { g_phys = t; }
bool PhysHostLoaded() { return g_phys != nullptr; }

// A FAULT inside the plugin (test 28 crashed the game outright) switches the physics system off for the session instead: the fault is
// logged with where it happened (dlvr_crash.log has its call stack) and every entry point returns its "not loaded" value from then on.
// The DLX promise - a plugin that faults is disabled and named - kept for the entry points the layer calls directly.
#define PHYS_FN(ret, name, params, args, off)                                                     \
    ret name params                                                                               \
    {                                                                                             \
        const PhysicsV1* t = g_phys;                                                              \
        if (t) {                                                                                  \
            __try { return t->name args; } __except (PhysFault(GetExceptionInformation(), #name)) {} \
        }                                                                                         \
        return off;                                                                               \
    }
#include "physics_fns.inc"
#undef PHYS_FN

}  // namespace dlvr
