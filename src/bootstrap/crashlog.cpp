// ---------------------------------------------------------------------------
// CRASHLOG - where a crash happened (test 28: the first hard crash in a long while left no trace - the game's own crash_*.log ends
// mid-play, every dlvr log just stops). Log-only, except one thing: a pure virtual call made by OUR code is raised as an exception
// for our own guard to catch (OnPurecall, test 16 crash).
//
//  1. A vectored handler (called LAST among vectored handlers, before any frame's __try) notes every hardware fault - access violation,
//     illegal instruction, divide by zero, stack overflow, heap corruption - as ONE line in dlvr_crash.log: the code, the faulting
//     address as module+offset, the address read / written, the main registers and an unwound call stack (16 frames, module+offset).
//     Many of these are HANDLED (the mod's guarded probes read memory that may be gone, and say so in their own logs); the line is
//     written before anyone decides. Deduplicated by address (3 lines per address, 400 per launch) - the LAST line of a crashed run is
//     the crash.
//  2. An unhandled-exception filter: the process is about to die. A "FATAL" line with the full stack, and a minidump
//     dlvr_crash_<time>.dmp in the game folder (threads + stacks, a few MB) for symbol-level analysis. Then the previous filter runs.
//     The game installs its own filter during start-up, so ours is (re)installed 60 s in, chaining to the game's.
// One WriteFile per line (log.h): a line written is on disk even if the process dies right after.
// ---------------------------------------------------------------------------
#include <windows.h>
#include <dbghelp.h>
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <stdlib.h>

#include "../common/log.h"

#define CLOG(...) ::dlvr::LogTo("dlvr_crash.log", __VA_ARGS__)

namespace {

PVOID g_veh = nullptr;
LPTOP_LEVEL_EXCEPTION_FILTER g_prevFilter = nullptr;
volatile LONG g_lines = 0;
volatile LONG g_fatal = 0;
constexpr int kSeen = 512;
volatile LONG64 g_seenAddr[kSeen] = {};
volatile LONG g_seenCount[kSeen] = {};

bool Fault(DWORD code)
{
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_STACK_OVERFLOW:
    case EXCEPTION_IN_PAGE_ERROR:
    case EXCEPTION_DATATYPE_MISALIGNMENT:
    case 0xC0000374:   // STATUS_HEAP_CORRUPTION
    case 0xC0000409:   // STATUS_STACK_BUFFER_OVERRUN (only when raised, not __fastfail)
        return true;
    default:
        return false;
    }
}

const char* CodeName(DWORD code)
{
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: return "ACCESS VIOLATION";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "ILLEGAL INSTRUCTION";
    case EXCEPTION_PRIV_INSTRUCTION: return "PRIVILEGED INSTRUCTION";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "DIVIDE BY ZERO";
    case EXCEPTION_STACK_OVERFLOW: return "STACK OVERFLOW";
    case EXCEPTION_IN_PAGE_ERROR: return "IN-PAGE ERROR";
    case EXCEPTION_DATATYPE_MISALIGNMENT: return "MISALIGNMENT";
    case 0xC0000374: return "HEAP CORRUPTION";
    case 0xC0000409: return "STACK BUFFER OVERRUN";
    default: return "exception";
    }
}

// "module+0xOFFSET" for an address (no allocation)
void Where(DWORD64 a, char* out, size_t n)
{
    HMODULE m = nullptr;
    if (a && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                reinterpret_cast<LPCSTR>(a), &m) && m) {
        char path[MAX_PATH] = {};
        GetModuleFileNameA(m, path, MAX_PATH);
        const char* leaf = strrchr(path, '\\');
        _snprintf_s(out, n, _TRUNCATE, "%s+0x%llX", leaf ? leaf + 1 : path, a - reinterpret_cast<DWORD64>(m));
    } else {
        _snprintf_s(out, n, _TRUNCATE, "0x%llX", a);
    }
}

// the call stack from a context: x64 unwind data (no dbghelp, no symbols)
void Stack(const CONTEXT* ctx, char* out, size_t n, int maxFrames)
{
    CONTEXT c = *ctx;
    size_t len = 0;
    out[0] = 0;
    for (int i = 0; i < maxFrames && c.Rip; ++i) {
        char w[96];
        Where(c.Rip, w, sizeof(w));
        const int k = _snprintf_s(out + len, n - len, _TRUNCATE, "%s%s", i ? " < " : "", w);
        if (k < 0) { break; }
        len += static_cast<size_t>(k);
        DWORD64 base = 0;
        PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, nullptr);
        if (!f) {   // a leaf function: the return address is at [rsp]
            if (!c.Rsp || IsBadReadPtr(reinterpret_cast<void*>(c.Rsp), 8)) { break; }
            c.Rip = *reinterpret_cast<DWORD64*>(c.Rsp);
            c.Rsp += 8;
            continue;
        }
        PVOID handlerData = nullptr;
        DWORD64 frame = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &handlerData, &frame, nullptr);
    }
}

bool Note(DWORD64 addr)
{
    const int slot = static_cast<int>((addr >> 2) % kSeen);
    for (int i = 0; i < kSeen; ++i) {
        const int s = (slot + i) % kSeen;
        const LONG64 had = InterlockedCompareExchange64(&g_seenAddr[s], static_cast<LONG64>(addr), 0);
        if (had == 0 || had == static_cast<LONG64>(addr)) { return InterlockedIncrement(&g_seenCount[s]) <= 3; }
    }
    return false;
}

void Line(const char* tag, EXCEPTION_POINTERS* ep, int frames)
{
    const EXCEPTION_RECORD* r = ep->ExceptionRecord;
    const CONTEXT* c = ep->ContextRecord;
    char where[96], target[64] = "";
    Where(reinterpret_cast<DWORD64>(r->ExceptionAddress), where, sizeof(where));
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2) {
        _snprintf_s(target, sizeof(target), _TRUNCATE, " %s 0x%llX", r->ExceptionInformation[0] == 0 ? "reading" :
                    r->ExceptionInformation[0] == 1 ? "writing" : "executing", static_cast<unsigned long long>(r->ExceptionInformation[1]));
    }
    if (r->ExceptionCode == EXCEPTION_STACK_OVERFLOW) {   // little stack left: no unwind, no registers
        CLOG("%s %s at %s, thread %lu", tag, CodeName(r->ExceptionCode), where, GetCurrentThreadId());
        return;
    }
    char stack[2048];
    Stack(c, stack, sizeof(stack), frames);
    CLOG("%s %s (0x%08lX) at %s%s | thread %lu | rax %llX rcx %llX rdx %llX r8 %llX r9 %llX rsp %llX | stack: %s", tag,
         CodeName(r->ExceptionCode), r->ExceptionCode, where, target, GetCurrentThreadId(), c->Rax, c->Rcx, c->Rdx, c->R8, c->R9, c->Rsp,
         stack);
}

LONG CALLBACK Veh(EXCEPTION_POINTERS* ep)
{
    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (!Fault(code)) { return EXCEPTION_CONTINUE_SEARCH; }
    if (g_lines >= 400) { return EXCEPTION_CONTINUE_SEARCH; }
    if (!Note(reinterpret_cast<DWORD64>(ep->ExceptionRecord->ExceptionAddress))) { return EXCEPTION_CONTINUE_SEARCH; }
    InterlockedIncrement(&g_lines);
    Line("fault", ep, 16);
    return EXCEPTION_CONTINUE_SEARCH;
}

void WriteDump(EXCEPTION_POINTERS* ep)
{
    HMODULE dbg = LoadLibraryA("dbghelp.dll");
    using Fn = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION, PMINIDUMP_USER_STREAM_INFORMATION,
                             PMINIDUMP_CALLBACK_INFORMATION);
    Fn dump = dbg ? reinterpret_cast<Fn>(GetProcAddress(dbg, "MiniDumpWriteDump")) : nullptr;
    char exe[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    char* slash = strrchr(exe, '\\');
    if (slash) { slash[1] = 0; }
    SYSTEMTIME t;
    GetLocalTime(&t);
    char path[MAX_PATH];
    _snprintf_s(path, sizeof(path), _TRUNCATE, "%sdlvr_crash_%04u%02u%02u_%02u%02u%02u.dmp", exe, t.wYear, t.wMonth, t.wDay, t.wHour,
                t.wMinute, t.wSecond);
    if (!dump) {
        CLOG("FATAL: no minidump (dbghelp.dll unavailable)");
        return;
    }
    HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        CLOG("FATAL: minidump NOT written - %s could not be created (error %lu)", path, GetLastError());
        return;
    }
    MINIDUMP_EXCEPTION_INFORMATION mei{ GetCurrentThreadId(), ep, FALSE };
    const BOOL ok = dump(GetCurrentProcess(), GetCurrentProcessId(), f,
                         static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory), ep ? &mei : nullptr,
                         nullptr, nullptr);
    CloseHandle(f);
    CLOG("FATAL: minidump %s %s", path, ok ? "written" : "FAILED");
}

LONG WINAPI Filter(EXCEPTION_POINTERS* ep)
{
    if (InterlockedExchange(&g_fatal, 1) == 0) {
        Line("FATAL - the game is going down:", ep, 32);
        WriteDump(ep);
    }
    return g_prevFilter ? g_prevFilter(ep) : EXCEPTION_CONTINUE_SEARCH;
}

DWORD WINAPI LateFilter(void*)
{
    Sleep(60000);   // after the game's own start-up has installed its filter
    LPTOP_LEVEL_EXCEPTION_FILTER prev = SetUnhandledExceptionFilter(&Filter);
    if (prev != &Filter) { g_prevFilter = prev; }
    CLOG("crash filter (re)installed 60 s in - the game's own filter %s chained after it", prev && prev != &Filter ? "is" : "was not set /");
    return 0;
}

// ---- 3. HOW THE PROCESS ENDED (test 28b: three runs died with no fault, no FATAL, no Windows error report) ----
// Every in-process end - ExitProcess, TerminateProcess(self), the CRT's exit / _exit, the engine's own fatal path - reaches
// ntdll!NtTerminateProcess. Its stub is hooked (a jump to ours, the original stub copied whole - a syscall stub is position-
// independent) and each call logs the status, the handle and the caller's stack. NO "PROCESS END" line in a dead run = the game
// was killed from OUTSIDE (another process) or by __fastfail. The CRT's abort / invalid-parameter / pure-call paths are noted too.
using NtTermFn = LONG(NTAPI*)(HANDLE, LONG);
NtTermFn g_realTerm = nullptr;
volatile LONG g_termLines = 0;

void StackHere(char* out, size_t n)
{
    void* fr[24] = {};
    const USHORT k = RtlCaptureStackBackTrace(1, 24, fr, nullptr);
    size_t len = 0;
    out[0] = 0;
    for (USHORT i = 0; i < k; ++i) {
        char w[96];
        Where(reinterpret_cast<DWORD64>(fr[i]), w, sizeof(w));
        const int r = _snprintf_s(out + len, n - len, _TRUNCATE, "%s%s", i ? " < " : "", w);
        if (r < 0) { break; }
        len += static_cast<size_t>(r);
    }
}

volatile LONG g_sawAll = 0;
LONG NTAPI HookTerm(HANDLE h, LONG status)
{
    // ExitProcess ends the other threads first (h = null), then itself: after that first call a dead thread may own the log's lock,
    // so the self-call is logged only when it came on its own (TerminateProcess(self) - no other threads ended first).
    const bool other = h != nullptr && h != GetCurrentProcess();
    const bool quiet = h == GetCurrentProcess() && g_sawAll;
    if (h == nullptr) { InterlockedExchange(&g_sawAll, 1); }
    if (!other && !quiet && InterlockedIncrement(&g_termLines) <= 8) {
        char stack[2048];
        StackHere(stack, sizeof(stack));
        CLOG("PROCESS END: NtTerminateProcess(%s, status 0x%08lX) from thread %lu | stack: %s",
             h == nullptr ? "all other threads" : h == GetCurrentProcess() ? "THIS process" : "another handle", static_cast<unsigned long>(status),
             GetCurrentThreadId(), stack);
    }
    // (no minidump here: the exit path holds the loader lock and the dump writer needs it - it hung the test)
    return g_realTerm(h, status);
}

void HookNtTerminate()
{
    HMODULE nt = GetModuleHandleA("ntdll.dll");
    auto* fn = nt ? reinterpret_cast<unsigned char*>(GetProcAddress(nt, "NtTerminateProcess")) : nullptr;
    // the x64 syscall stub: mov r10,rcx | mov eax,imm32 | test byte [7FFE0308],1 | jne +3 | syscall | ret | int 2e | ret (24 bytes)
    static const unsigned char kHead[] = { 0x4C, 0x8B, 0xD1, 0xB8 };
    if (!fn || memcmp(fn, kHead, sizeof(kHead)) != 0 || fn[18] != 0x0F || fn[19] != 0x05) {
        CLOG("exit watch NOT installed: ntdll!NtTerminateProcess is not the expected syscall stub");
        return;
    }
    auto* tramp = static_cast<unsigned char*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) { return; }
    memcpy(tramp, fn, 24);   // the whole stub: its only jump is short and inside it
    FlushInstructionCache(GetCurrentProcess(), tramp, 24);
    g_realTerm = reinterpret_cast<NtTermFn>(tramp);
    unsigned char patch[12] = { 0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0 };   // mov rax, imm64 ; jmp rax
    const auto target = reinterpret_cast<unsigned long long>(&HookTerm);
    memcpy(patch + 2, &target, 8);
    DWORD old = 0;
    if (!VirtualProtect(fn, sizeof(patch), PAGE_EXECUTE_READWRITE, &old)) { return; }
    memcpy(fn, patch, sizeof(patch));
    VirtualProtect(fn, sizeof(patch), old, &old);
    FlushInstructionCache(GetCurrentProcess(), fn, sizeof(patch));
    CLOG("exit watch armed: every in-process end of the game is logged as a PROCESS END line with its caller");
}

void __cdecl OnAbort(int)
{
    char stack[2048];
    StackHere(stack, sizeof(stack));
    CLOG("ABORT (SIGABRT) - the C runtime is ending the game | thread %lu | stack: %s", GetCurrentThreadId(), stack);
}
void __cdecl OnInvalidParam(const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t)
{
    char stack[2048];
    StackHere(stack, sizeof(stack));
    CLOG("INVALID PARAMETER passed to a C runtime function (the runtime ends the game after this) | thread %lu | stack: %s",
         GetCurrentThreadId(), stack);
}
// The first caller of _purecall outside the C runtime: true when it is OUR code (LibOVRRT64_1.dll, a dlx_* plugin).
bool PurecallFromOurs(char* who, size_t n)
{
    void* fr[8] = {};
    const USHORT k = RtlCaptureStackBackTrace(2, 8, fr, nullptr);   // skip PurecallFromOurs and OnPurecall
    who[0] = 0;
    for (USHORT i = 0; i < k; ++i) {
        HMODULE m = nullptr;
        if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                static_cast<LPCSTR>(fr[i]), &m) || !m) {
            return false;
        }
        char path[MAX_PATH] = {};
        GetModuleFileNameA(m, path, MAX_PATH);
        const char* base = strrchr(path, '\\');
        base = base ? base + 1 : path;
        if (_strnicmp(base, "vcruntime", 9) == 0 || _strnicmp(base, "ucrtbase", 8) == 0) { continue; }
        _snprintf_s(who, n, _TRUNCATE, "%s", base);
        return _stricmp(base, "LibOVRRT64_1.dll") == 0 || _strnicmp(base, "dlx_", 4) == 0;
    }
    return false;
}

// test 16 crash (2026-12-23, 16:48:28): bodygrab's RagdollOf called a zombie's PhysicsBind while the game was destroying it - the
// vtable slot was _purecall, and the runtime ABORTS: no __try can catch that (test 28c died the same way). Now, when the call came from
// OUR code, a non-continuable SEH exception is raised instead: the nearest __try / __except of ours catches it like an access
// violation (every engine call of ours sits in one) and that read fails by name. The game's own pure calls abort as before.
constexpr DWORD kPurecallCode = 0xE0505643;   // 'PVC'
volatile LONG g_pvcRaised = 0;
void __cdecl OnPurecall()
{
    char stack[2048];
    StackHere(stack, sizeof(stack));
    char who[MAX_PATH];
    const bool ours = PurecallFromOurs(who, sizeof(who));
    const LONG nth = ours ? InterlockedIncrement(&g_pvcRaised) : 0;
    CLOG("PURE VIRTUAL CALL (a call through a destroyed object) | thread %lu | from %s -> %s (#%ld) | stack: %s", GetCurrentThreadId(),
         who[0] ? who : "?", ours ? "OUR code: raised as an exception for its guard to catch" : "not ours: the runtime ends the game",
         static_cast<long>(nth), stack);
    if (ours) { RaiseException(kPurecallCode, EXCEPTION_NONCONTINUABLE, 0, nullptr); }
}

}  // namespace

// DllMain, first thing after the banner.
void InstallCrashLog()
{
    HookNtTerminate();
    signal(SIGABRT, &OnAbort);                       // ucrtbase is shared by every /MD module: process-wide
    _set_invalid_parameter_handler(&OnInvalidParam);
    _set_purecall_handler(&OnPurecall);
    g_veh = AddVectoredExceptionHandler(0, &Veh);
    g_prevFilter = SetUnhandledExceptionFilter(&Filter);
    CLOG("crash log armed: faults are noted here (handled ones too - the LAST line of a crashed run is the crash); a FATAL line and a "
         "dlvr_crash_<time>.dmp when the game goes down");
    if (HANDLE t = CreateThread(nullptr, 0, &LateFilter, nullptr, 0, nullptr)) { CloseHandle(t); }
}
