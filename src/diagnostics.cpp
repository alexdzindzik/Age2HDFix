#include "diagnostics.h"
#include "logger.h"
#include "memory.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <windows.h>

namespace Age2HDFix::Diagnostics {

namespace {

struct UNICODE_STRING_LDR {
    USHORT Length;
    USHORT MaximumLength;
    PWSTR Buffer;
};

struct LDR_DLL_LOADED_NOTIFICATION_DATA {
    ULONG Flags;
    const UNICODE_STRING_LDR* FullDllName;
    const UNICODE_STRING_LDR* BaseDllName;
    PVOID DllBase;
    ULONG SizeOfImage;
};

struct LDR_DLL_UNLOADED_NOTIFICATION_DATA {
    ULONG Flags;
    const UNICODE_STRING_LDR* FullDllName;
    const UNICODE_STRING_LDR* BaseDllName;
    PVOID DllBase;
    ULONG SizeOfImage;
};

union LDR_DLL_NOTIFICATION_DATA {
    LDR_DLL_LOADED_NOTIFICATION_DATA Loaded;
    LDR_DLL_UNLOADED_NOTIFICATION_DATA Unloaded;
};

constexpr ULONG LDR_DLL_NOTIFICATION_REASON_LOADED = 1;

using PLDR_DLL_NOTIFICATION_FUNCTION = void(CALLBACK*)(
    ULONG NotificationReason,
    const LDR_DLL_NOTIFICATION_DATA* NotificationData,
    PVOID Context
);

using PFN_LdrRegisterDllNotification = LONG(NTAPI*)(
    ULONG Flags,
    PLDR_DLL_NOTIFICATION_FUNCTION NotificationFunction,
    PVOID Context,
    PVOID* Cookie
);

using PFN_LdrUnregisterDllNotification = LONG(NTAPI*)(PVOID Cookie);

using PFN_PostQuitMessage = void(WINAPI*)(int nExitCode);
using PFN_MessageBoxA = int(WINAPI*)(HWND hWnd, LPCSTR lpText, LPCSTR lpCaption, UINT uType);
using PFN_MessageBoxW = int(WINAPI*)(HWND hWnd, LPCWSTR lpText, LPCWSTR lpCaption, UINT uType);

PVOID g_vehHandle = nullptr;
PVOID g_dllCookie = nullptr;
PFN_LdrUnregisterDllNotification g_ldrUnregister = nullptr;
std::atomic<bool> g_crashLogged{false};

PFN_PostQuitMessage Real_PostQuitMessage = nullptr;
PFN_MessageBoxA Real_MessageBoxA = nullptr;
PFN_MessageBoxW Real_MessageBoxW = nullptr;

bool IsInterestingModule(const wchar_t* name) {
    if (!name) {
        return false;
    }
    return _wcsicmp(name, L"d3d9.dll") == 0 ||
           _wcsicmp(name, L"d3dx9_43.dll") == 0 ||
           _wcsicmp(name, L"steam_api.dll") == 0 ||
           _wcsicmp(name, L"GameOverlayRenderer.dll") == 0 ||
           _wcsicmp(name, L"dsound.dll") == 0;
}

bool IsFatalException(DWORD code) {
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
    case EXCEPTION_DATATYPE_MISALIGNMENT:
    case EXCEPTION_FLT_DIVIDE_BY_ZERO:
    case EXCEPTION_FLT_INVALID_OPERATION:
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_IN_PAGE_ERROR:
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_STACK_OVERFLOW:
        return true;
    default:
        return false;
    }
}

LONG CALLBACK VectoredCrashHandler(EXCEPTION_POINTERS* info) {
    if (!info || !info->ExceptionRecord || !info->ContextRecord) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    const DWORD code = info->ExceptionRecord->ExceptionCode;
    if (!IsFatalException(code)) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    if (g_crashLogged.exchange(true)) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    void* addr = info->ExceptionRecord->ExceptionAddress;
    HMODULE mod = nullptr;
    char modName[MAX_PATH] = "<unknown>";
    uintptr_t offset = 0;

    if (GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            static_cast<LPCSTR>(addr),
            &mod) && mod) {
        GetModuleFileNameA(mod, modName, MAX_PATH);
        offset = reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(mod);
    }

    const CONTEXT* ctx = info->ContextRecord;
    Logger::Error("FATAL EXCEPTION 0x%08lX at 0x%p (%s + 0x%IX)",
                  code, addr, modName, static_cast<size_t>(offset));
    Logger::Error("Registers: EIP=0x%08lX EAX=0x%08lX EBX=0x%08lX ECX=0x%08lX EDX=0x%08lX ESI=0x%08lX EDI=0x%08lX EBP=0x%08lX ESP=0x%08lX",
                  ctx->Eip, ctx->Eax, ctx->Ebx, ctx->Ecx, ctx->Edx,
                  ctx->Esi, ctx->Edi, ctx->Ebp, ctx->Esp);

    return EXCEPTION_CONTINUE_SEARCH;
}

void CALLBACK OnDllNotification(
    ULONG reason,
    const LDR_DLL_NOTIFICATION_DATA* data,
    PVOID /*context*/
) {
    if (reason != LDR_DLL_NOTIFICATION_REASON_LOADED || !data || !data->Loaded.BaseDllName) {
        return;
    }

    const UNICODE_STRING_LDR* baseName = data->Loaded.BaseDllName;
    if (!baseName->Buffer || baseName->Length == 0) {
        return;
    }

    std::wstring dllName(baseName->Buffer, baseName->Length / sizeof(wchar_t));
    std::string utf8 = Logger::WideToUtf8(dllName.c_str());

    if (IsInterestingModule(dllName.c_str())) {
        Logger::Info("Module loaded: %s (Base=0x%p, Size=0x%lX)",
                     utf8.c_str(), data->Loaded.DllBase, data->Loaded.SizeOfImage);
    } else {
        Logger::Debug("Module loaded: %s (Base=0x%p, Size=0x%lX)",
                      utf8.c_str(), data->Loaded.DllBase, data->Loaded.SizeOfImage);
    }
}

void WINAPI Hooked_PostQuitMessage(int nExitCode) {
    Logger::Info("PostQuitMessage(%d) called.", nExitCode);
    if (Real_PostQuitMessage) {
        Real_PostQuitMessage(nExitCode);
    }
}

int WINAPI Hooked_MessageBoxA(HWND hWnd, LPCSTR lpText, LPCSTR lpCaption, UINT uType) {
    Logger::Warn("MessageBoxA: [%s] %s (type=0x%X)",
                 lpCaption ? lpCaption : "",
                 lpText ? lpText : "",
                 uType);
    if (Real_MessageBoxA) {
        return Real_MessageBoxA(hWnd, lpText, lpCaption, uType);
    }
    return 0;
}

int WINAPI Hooked_MessageBoxW(HWND hWnd, LPCWSTR lpText, LPCWSTR lpCaption, UINT uType) {
    const std::string cap = Logger::WideToUtf8(lpCaption);
    const std::string txt = Logger::WideToUtf8(lpText);
    Logger::Warn("MessageBoxW: [%s] %s (type=0x%X)", cap.c_str(), txt.c_str(), uType);
    if (Real_MessageBoxW) {
        return Real_MessageBoxW(hWnd, lpText, lpCaption, uType);
    }
    return 0;
}

} // namespace

void Install(HMODULE hostExe) {
    g_vehHandle = AddVectoredExceptionHandler(1, VectoredCrashHandler);
    Logger::Debug("VEH crash handler %s.", g_vehHandle ? "registered" : "failed");

    if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
        auto regFn = reinterpret_cast<PFN_LdrRegisterDllNotification>(
            GetProcAddress(ntdll, "LdrRegisterDllNotification"));
        g_ldrUnregister = reinterpret_cast<PFN_LdrUnregisterDllNotification>(
            GetProcAddress(ntdll, "LdrUnregisterDllNotification"));
        if (regFn && regFn(0, OnDllNotification, nullptr, &g_dllCookie) == 0) {
            Logger::Debug("LdrRegisterDllNotification active.");
        }
    }

    if (hostExe) {
        Memory::HookModuleIAT(hostExe, "USER32.dll", "PostQuitMessage",
                              reinterpret_cast<void*>(Hooked_PostQuitMessage),
                              reinterpret_cast<void**>(&Real_PostQuitMessage));
        Memory::HookModuleIAT(hostExe, "USER32.dll", "MessageBoxA",
                              reinterpret_cast<void*>(Hooked_MessageBoxA),
                              reinterpret_cast<void**>(&Real_MessageBoxA));
        Memory::HookModuleIAT(hostExe, "USER32.dll", "MessageBoxW",
                              reinterpret_cast<void*>(Hooked_MessageBoxW),
                              reinterpret_cast<void**>(&Real_MessageBoxW));
    }
}

void Shutdown() {
    if (g_dllCookie && g_ldrUnregister) {
        g_ldrUnregister(g_dllCookie);
        g_dllCookie = nullptr;
    }
    if (g_vehHandle) {
        RemoveVectoredExceptionHandler(g_vehHandle);
        g_vehHandle = nullptr;
    }
}

} // namespace Age2HDFix::Diagnostics
