#include "runtime.h"
#include "config.h"
#include "d3d9_upscale.h"
#include "diagnostics.h"
#include "hud_fix.h"
#include "logger.h"
#include "memory.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <windows.h>

namespace {

using PFN_GetFileVersionInfoA = BOOL(WINAPI*)(LPCSTR, DWORD, DWORD, LPVOID);
using PFN_GetFileVersionInfoByHandle = DWORD(WINAPI*)(DWORD, HANDLE, LPVOID*, LPDWORD);
using PFN_GetFileVersionInfoExA = BOOL(WINAPI*)(DWORD, LPCSTR, DWORD, DWORD, LPVOID);
using PFN_GetFileVersionInfoExW = BOOL(WINAPI*)(DWORD, LPCWSTR, DWORD, DWORD, LPVOID);
using PFN_GetFileVersionInfoSizeA = DWORD(WINAPI*)(LPCSTR, LPDWORD);
using PFN_GetFileVersionInfoSizeExA = DWORD(WINAPI*)(DWORD, LPCSTR, LPDWORD);
using PFN_GetFileVersionInfoSizeExW = DWORD(WINAPI*)(DWORD, LPCWSTR, LPDWORD);
using PFN_GetFileVersionInfoSizeW = DWORD(WINAPI*)(LPCWSTR, LPDWORD);
using PFN_GetFileVersionInfoW = BOOL(WINAPI*)(LPCWSTR, DWORD, DWORD, LPVOID);
using PFN_VerFindFileA = DWORD(WINAPI*)(DWORD, LPCSTR, LPCSTR, LPCSTR, LPSTR, PUINT, LPSTR, PUINT);
using PFN_VerFindFileW = DWORD(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR, PUINT, LPWSTR, PUINT);
using PFN_VerInstallFileA = DWORD(WINAPI*)(DWORD, LPCSTR, LPCSTR, LPCSTR, LPCSTR, LPCSTR, LPSTR, PUINT);
using PFN_VerInstallFileW = DWORD(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR, PUINT);
using PFN_VerLanguageNameA = DWORD(WINAPI*)(DWORD, LPSTR, DWORD);
using PFN_VerLanguageNameW = DWORD(WINAPI*)(DWORD, LPWSTR, DWORD);
using PFN_VerQueryValueA = BOOL(WINAPI*)(LPCVOID, LPCSTR, LPVOID*, PUINT);
using PFN_VerQueryValueW = BOOL(WINAPI*)(LPCVOID, LPCWSTR, LPVOID*, PUINT);

using PFN_timeBeginPeriod = UINT(WINAPI*)(UINT uPeriod);
using PFN_Direct3DCreate9 = void*(WINAPI*)(UINT SDKVersion);

HMODULE g_selfModule = nullptr;
HMODULE g_realVersion = nullptr;
bool g_isTargetGame = false;

PFN_GetFileVersionInfoA Real_GetFileVersionInfoA = nullptr;
PFN_GetFileVersionInfoByHandle Real_GetFileVersionInfoByHandle = nullptr;
PFN_GetFileVersionInfoExA Real_GetFileVersionInfoExA = nullptr;
PFN_GetFileVersionInfoExW Real_GetFileVersionInfoExW = nullptr;
PFN_GetFileVersionInfoSizeA Real_GetFileVersionInfoSizeA = nullptr;
PFN_GetFileVersionInfoSizeExA Real_GetFileVersionInfoSizeExA = nullptr;
PFN_GetFileVersionInfoSizeExW Real_GetFileVersionInfoSizeExW = nullptr;
PFN_GetFileVersionInfoSizeW Real_GetFileVersionInfoSizeW = nullptr;
PFN_GetFileVersionInfoW Real_GetFileVersionInfoW = nullptr;
PFN_VerFindFileA Real_VerFindFileA = nullptr;
PFN_VerFindFileW Real_VerFindFileW = nullptr;
PFN_VerInstallFileA Real_VerInstallFileA = nullptr;
PFN_VerInstallFileW Real_VerInstallFileW = nullptr;
PFN_VerLanguageNameA Real_VerLanguageNameA = nullptr;
PFN_VerLanguageNameW Real_VerLanguageNameW = nullptr;
PFN_VerQueryValueA Real_VerQueryValueA = nullptr;
PFN_VerQueryValueW Real_VerQueryValueW = nullptr;

PFN_timeBeginPeriod Real_timeBeginPeriod = nullptr;
PFN_Direct3DCreate9 Real_Direct3DCreate9 = nullptr;

std::once_flag g_sysLoadOnce;
std::once_flag g_initOnce;

bool IsTargetExecutable() {
    wchar_t path[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return false;
    }
    const std::wstring exePath(path, len);
    const size_t slash = exePath.find_last_of(L"\\/");
    const wchar_t* exeName = (slash == std::wstring::npos) ? exePath.c_str() : exePath.c_str() + slash + 1;
    return _wcsicmp(exeName, L"AoK HD.exe") == 0;
}

template <typename T>
void ResolveProc(HMODULE mod, const char* name, T& out) {
    out = reinterpret_cast<T>(GetProcAddress(mod, name));
}

bool EnsureSystemVersionLoaded() {
    std::call_once(g_sysLoadOnce, []() {
        wchar_t sysDir[MAX_PATH] = {};
        UINT len = GetSystemDirectoryW(sysDir, MAX_PATH);
        if (len == 0 || len >= MAX_PATH) {
            return;
        }
        std::wstring path = std::wstring(sysDir, len) + L"\\version.dll";
        g_realVersion = LoadLibraryW(path.c_str());
        if (!g_realVersion) {
            return;
        }

        ResolveProc(g_realVersion, "GetFileVersionInfoA", Real_GetFileVersionInfoA);
        ResolveProc(g_realVersion, "GetFileVersionInfoByHandle", Real_GetFileVersionInfoByHandle);
        ResolveProc(g_realVersion, "GetFileVersionInfoExA", Real_GetFileVersionInfoExA);
        ResolveProc(g_realVersion, "GetFileVersionInfoExW", Real_GetFileVersionInfoExW);
        ResolveProc(g_realVersion, "GetFileVersionInfoSizeA", Real_GetFileVersionInfoSizeA);
        ResolveProc(g_realVersion, "GetFileVersionInfoSizeExA", Real_GetFileVersionInfoSizeExA);
        ResolveProc(g_realVersion, "GetFileVersionInfoSizeExW", Real_GetFileVersionInfoSizeExW);
        ResolveProc(g_realVersion, "GetFileVersionInfoSizeW", Real_GetFileVersionInfoSizeW);
        ResolveProc(g_realVersion, "GetFileVersionInfoW", Real_GetFileVersionInfoW);
        ResolveProc(g_realVersion, "VerFindFileA", Real_VerFindFileA);
        ResolveProc(g_realVersion, "VerFindFileW", Real_VerFindFileW);
        ResolveProc(g_realVersion, "VerInstallFileA", Real_VerInstallFileA);
        ResolveProc(g_realVersion, "VerInstallFileW", Real_VerInstallFileW);
        ResolveProc(g_realVersion, "VerLanguageNameA", Real_VerLanguageNameA);
        ResolveProc(g_realVersion, "VerLanguageNameW", Real_VerLanguageNameW);
        ResolveProc(g_realVersion, "VerQueryValueA", Real_VerQueryValueA);
        ResolveProc(g_realVersion, "VerQueryValueW", Real_VerQueryValueW);
    });
    return g_realVersion != nullptr;
}

UINT WINAPI Hooked_timeBeginPeriod(UINT uPeriod) {
    Age2HDFix::EnsureInitialized();
    return Real_timeBeginPeriod ? Real_timeBeginPeriod(uPeriod) : 0;
}

void* WINAPI Hooked_Direct3DCreate9(UINT SDKVersion) {
    Age2HDFix::EnsureInitialized();
    void* d3d = Real_Direct3DCreate9 ? Real_Direct3DCreate9(SDKVersion) : nullptr;
    Age2HDFix::Logger::Info("Direct3DCreate9(SDK=0x%08X) -> 0x%p", SDKVersion, d3d);
    return d3d;
}

} // namespace

namespace Age2HDFix {

HMODULE GetSelfModule() {
    return g_selfModule;
}

void EnsureInitialized() {
    if (!g_isTargetGame) {
        return;
    }

    std::call_once(g_initOnce, []() {
        Config::Init(g_selfModule);
        const ConfigData& cfg = Config::Get();
        Logger::Init(Config::GetLogPath(), cfg.enableLog, cfg.logLevel);

        Logger::Info("Base directory: %s", Logger::WideToUtf8(Config::GetBaseDir().c_str()).c_str());
        Logger::Info("Config %s: %s",
                     Config::WasIniGenerated() ? "generated" : "loaded",
                     Logger::WideToUtf8(Config::GetIniPath().c_str()).c_str());
        Logger::Info("Active settings: EnableHudScale=%d, Mode=%s, HUDScale=%.2f, Virtual=%dx%d, ScaleMenus=%d, UpscaleFilter=%s, SharpenStrength=%.2f, EnableHotkeys=%d, EnforceMouseClamp=%d",
                     cfg.enableHudScale ? 1 : 0,
                     Config::ModeToString(cfg.mode),
                     cfg.hudScale,
                     cfg.virtualWidth,
                     cfg.virtualHeight,
                     cfg.scaleMenus ? 1 : 0,
                     Config::FilterToString(cfg.upscaleFilter),
                     cfg.sharpenStrength,
                     cfg.enableHotkeys ? 1 : 0,
                     cfg.enforceMouseClamp ? 1 : 0);

        HMODULE exe = GetModuleHandleW(nullptr);
        Logger::Info("Host EXE Base=0x%p, SizeOfImage=0x%zX", exe, Memory::GetModuleImageSize(exe));

        Diagnostics::Install(exe);
        HudFix::Install(exe);
    });
}

} // namespace Age2HDFix

extern "C" {

BOOL WINAPI Proxy_GetFileVersionInfoA(LPCSTR lptstrFilename, DWORD dwHandle, DWORD dwLen, LPVOID lpData) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_GetFileVersionInfoA) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return FALSE;
    }
    return Real_GetFileVersionInfoA(lptstrFilename, dwHandle, dwLen, lpData);
}

DWORD WINAPI Proxy_GetFileVersionInfoByHandle(DWORD dwFlags, HANDLE hFile, LPVOID* lplpData, LPDWORD pdwLen) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_GetFileVersionInfoByHandle) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return 0;
    }
    return Real_GetFileVersionInfoByHandle(dwFlags, hFile, lplpData, pdwLen);
}

BOOL WINAPI Proxy_GetFileVersionInfoExA(DWORD dwFlags, LPCSTR lpwstrFilename, DWORD dwHandle, DWORD dwLen, LPVOID lpData) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_GetFileVersionInfoExA) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return FALSE;
    }
    return Real_GetFileVersionInfoExA(dwFlags, lpwstrFilename, dwHandle, dwLen, lpData);
}

BOOL WINAPI Proxy_GetFileVersionInfoExW(DWORD dwFlags, LPCWSTR lpwstrFilename, DWORD dwHandle, DWORD dwLen, LPVOID lpData) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_GetFileVersionInfoExW) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return FALSE;
    }
    return Real_GetFileVersionInfoExW(dwFlags, lpwstrFilename, dwHandle, dwLen, lpData);
}

DWORD WINAPI Proxy_GetFileVersionInfoSizeA(LPCSTR lptstrFilename, LPDWORD lpdwHandle) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_GetFileVersionInfoSizeA) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return 0;
    }
    return Real_GetFileVersionInfoSizeA(lptstrFilename, lpdwHandle);
}

DWORD WINAPI Proxy_GetFileVersionInfoSizeExA(DWORD dwFlags, LPCSTR lpwstrFilename, LPDWORD lpdwHandle) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_GetFileVersionInfoSizeExA) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return 0;
    }
    return Real_GetFileVersionInfoSizeExA(dwFlags, lpwstrFilename, lpdwHandle);
}

DWORD WINAPI Proxy_GetFileVersionInfoSizeExW(DWORD dwFlags, LPCWSTR lpwstrFilename, LPDWORD lpdwHandle) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_GetFileVersionInfoSizeExW) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return 0;
    }
    return Real_GetFileVersionInfoSizeExW(dwFlags, lpwstrFilename, lpdwHandle);
}

DWORD WINAPI Proxy_GetFileVersionInfoSizeW(LPCWSTR lptstrFilename, LPDWORD lpdwHandle) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_GetFileVersionInfoSizeW) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return 0;
    }
    return Real_GetFileVersionInfoSizeW(lptstrFilename, lpdwHandle);
}

BOOL WINAPI Proxy_GetFileVersionInfoW(LPCWSTR lptstrFilename, DWORD dwHandle, DWORD dwLen, LPVOID lpData) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_GetFileVersionInfoW) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return FALSE;
    }
    return Real_GetFileVersionInfoW(lptstrFilename, dwHandle, dwLen, lpData);
}

DWORD WINAPI Proxy_VerFindFileA(DWORD uFlags, LPCSTR szFileName, LPCSTR szWinDir, LPCSTR szAppDir, LPSTR szCurDir, PUINT puCurDirLen, LPSTR szDestDir, PUINT puDestDirLen) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_VerFindFileA) {
        return 0;
    }
    return Real_VerFindFileA(uFlags, szFileName, szWinDir, szAppDir, szCurDir, puCurDirLen, szDestDir, puDestDirLen);
}

DWORD WINAPI Proxy_VerFindFileW(DWORD uFlags, LPCWSTR szFileName, LPCWSTR szWinDir, LPCWSTR szAppDir, LPWSTR szCurDir, PUINT puCurDirLen, LPWSTR szDestDir, PUINT puDestDirLen) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_VerFindFileW) {
        return 0;
    }
    return Real_VerFindFileW(uFlags, szFileName, szWinDir, szAppDir, szCurDir, puCurDirLen, szDestDir, puDestDirLen);
}

DWORD WINAPI Proxy_VerInstallFileA(DWORD uFlags, LPCSTR szSrcFileName, LPCSTR szDestFileName, LPCSTR szSrcDir, LPCSTR szDestDir, LPCSTR szCurDir, LPSTR szTmpFile, PUINT puTmpFileLen) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_VerInstallFileA) {
        return 0;
    }
    return Real_VerInstallFileA(uFlags, szSrcFileName, szDestFileName, szSrcDir, szDestDir, szCurDir, szTmpFile, puTmpFileLen);
}

DWORD WINAPI Proxy_VerInstallFileW(DWORD uFlags, LPCWSTR szSrcFileName, LPCWSTR szDestFileName, LPCWSTR szSrcDir, LPCWSTR szDestDir, LPCWSTR szCurDir, LPWSTR szTmpFile, PUINT puTmpFileLen) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_VerInstallFileW) {
        return 0;
    }
    return Real_VerInstallFileW(uFlags, szSrcFileName, szDestFileName, szSrcDir, szDestDir, szCurDir, szTmpFile, puTmpFileLen);
}

DWORD WINAPI Proxy_VerLanguageNameA(DWORD wLang, LPSTR szLang, DWORD cchLang) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_VerLanguageNameA) {
        return 0;
    }
    return Real_VerLanguageNameA(wLang, szLang, cchLang);
}

DWORD WINAPI Proxy_VerLanguageNameW(DWORD wLang, LPWSTR szLang, DWORD cchLang) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_VerLanguageNameW) {
        return 0;
    }
    return Real_VerLanguageNameW(wLang, szLang, cchLang);
}

BOOL WINAPI Proxy_VerQueryValueA(LPCVOID pBlock, LPCSTR lpSubBlock, LPVOID* lplpBuffer, PUINT puLen) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_VerQueryValueA) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return FALSE;
    }
    return Real_VerQueryValueA(pBlock, lpSubBlock, lplpBuffer, puLen);
}

BOOL WINAPI Proxy_VerQueryValueW(LPCVOID pBlock, LPCWSTR lpSubBlock, LPVOID* lplpBuffer, PUINT puLen) {
    Age2HDFix::EnsureInitialized();
    if (!EnsureSystemVersionLoaded() || !Real_VerQueryValueW) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return FALSE;
    }
    return Real_VerQueryValueW(pBlock, lpSubBlock, lplpBuffer, puLen);
}

} // extern "C"

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        g_selfModule = hModule;
        DisableThreadLibraryCalls(hModule);

        g_isTargetGame = IsTargetExecutable();
        if (g_isTargetGame) {
            // Pure in-memory IAT bootstrap hooks (no LoadLibrary/file I/O under loader lock)
            HMODULE exe = GetModuleHandleW(nullptr);
            Age2HDFix::Memory::HookModuleIAT(exe, "WINMM.dll", "timeBeginPeriod",
                                             reinterpret_cast<void*>(Hooked_timeBeginPeriod),
                                             reinterpret_cast<void**>(&Real_timeBeginPeriod));
            Age2HDFix::Memory::HookModuleIAT(exe, "d3d9.dll", "Direct3DCreate9",
                                             reinterpret_cast<void*>(Hooked_Direct3DCreate9),
                                             reinterpret_cast<void**>(&Real_Direct3DCreate9));
        }
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        if (g_isTargetGame) {
            if (!lpReserved) {
                Age2HDFix::HudFix::Shutdown();
                Age2HDFix::D3D9Upscale::Shutdown();
            }
            Age2HDFix::Diagnostics::Shutdown();
            Age2HDFix::Logger::Shutdown();
        }
        if (!lpReserved && g_realVersion) {
            FreeLibrary(g_realVersion);
            g_realVersion = nullptr;
        }
    }
    return TRUE;
}
