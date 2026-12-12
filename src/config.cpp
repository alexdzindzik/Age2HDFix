#include "config.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <windows.h>

namespace Age2HDFix::Config {

namespace {

ConfigData g_config{};
std::wstring g_baseDir;
std::wstring g_iniPath;
std::wstring g_logPath;
bool g_iniGenerated = false;

std::wstring GetDirectoryFromModule(HMODULE mod) {
    wchar_t buf[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(mod, buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return L".";
    }
    std::wstring path(buf, len);
    size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return L".";
    }
    return path.substr(0, slash);
}

bool FileExists(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

void WriteDefaultIni(const std::wstring& path) {
    FILE* f = _wfopen(path.c_str(), L"wt");
    if (!f) {
        return;
    }

    fputs(
        "; Age2HDFix configuration\n"
        "; Place version.dll and Age2HDFix.ini in the Age2HD directory (next to AoK HD.exe).\n"
        "\n"
        "[General]\n"
        "; Write diagnostic log to Age2HDFix.log (0 = off, 1 = on)\n"
        "EnableLog=1\n"
        "; 0 = Error, 1 = Warn, 2 = Info, 3 = Debug\n"
        "LogLevel=2\n"
        "\n"
        "[HUD]\n"
        "; Enable native virtual-resolution HUD scaling for in-game screens (0 = off, 1 = on)\n"
        "EnableHudScale=1\n"
        "; Auto   = 1600x900 on 1440p, 1920x1080 (exact 2x) on 4K+, native on <=1080p\n"
        "; Scale  = Divide desktop client resolution by HUDScale (e.g., 1.60, 2.00)\n"
        "; Custom = Force VirtualWidth x VirtualHeight\n"
        "Mode=Auto\n"
        "HUDScale=1.60\n"
        "VirtualWidth=1600\n"
        "VirtualHeight=900\n"
        "; Also scale fixed-size menus (0 = keep menus native, 1 = scale all screens)\n"
        "ScaleMenus=0\n"
        "\n"
        "[Upscaling]\n"
        "; SharpCAS      = Sharp-Bilinear + Contrast-Adaptive Sharpening (best crispness at any scale)\n"
        "; SharpBilinear = Pixel-box sharp interpolation without extra sharpening\n"
        "; Point         = Nearest-neighbor (ideal for exact 2x integer scales such as 720p->1440p or 1080p->4K)\n"
        "; Linear        = Vanilla bilinear upscaling (no shader override)\n"
        "UpscaleFilter=SharpCAS\n"
        "; Sharpening strength for SharpCAS (0.00 to 1.00)\n"
        "SharpenStrength=0.65\n"
        "\n"
        "[QoL]\n"
        "; Live hotkeys in-game: Ctrl+F8 (cycle resolution), Ctrl+F9 (cycle sharpness filter), Ctrl+F7 (toggle mouse clamp)\n"
        "EnableHotkeys=1\n"
        "; Force mouse cursor confinement to the game client area when focused (0 = game default, 1 = enforce)\n"
        "EnforceMouseClamp=0\n",
        f
    );
    fclose(f);
}

float ParseFloatSetting(const wchar_t* iniPath, const wchar_t* section, const wchar_t* key, float fallback) {
    wchar_t buf[64] = {};
    GetPrivateProfileStringW(section, key, L"", buf, static_cast<DWORD>(std::size(buf)), iniPath);
    if (buf[0] == L'\0') {
        return fallback;
    }
    for (wchar_t& ch : buf) {
        if (ch == L',') {
            ch = L'.';
        }
    }
    wchar_t* endPtr = nullptr;
    float val = wcstof(buf, &endPtr);
    if (endPtr == buf) {
        return fallback;
    }
    return val;
}

HudScaleMode ParseMode(const wchar_t* iniPath) {
    wchar_t buf[64] = {};
    GetPrivateProfileStringW(L"HUD", L"Mode", L"Auto", buf, static_cast<DWORD>(std::size(buf)), iniPath);
    if (_wcsicmp(buf, L"Scale") == 0) {
        return HudScaleMode::Scale;
    }
    if (_wcsicmp(buf, L"Custom") == 0) {
        return HudScaleMode::Custom;
    }
    return HudScaleMode::Auto;
}

UpscaleFilter ParseFilter(const wchar_t* iniPath) {
    wchar_t buf[64] = {};
    GetPrivateProfileStringW(L"Upscaling", L"UpscaleFilter", L"SharpCAS", buf, static_cast<DWORD>(std::size(buf)), iniPath);
    if (_wcsicmp(buf, L"SharpBilinear") == 0) {
        return UpscaleFilter::SharpBilinear;
    }
    if (_wcsicmp(buf, L"Point") == 0) {
        return UpscaleFilter::Point;
    }
    if (_wcsicmp(buf, L"Linear") == 0) {
        return UpscaleFilter::Linear;
    }
    return UpscaleFilter::SharpCAS;
}

} // namespace

void Init(HMODULE selfModule) {
    g_baseDir = GetDirectoryFromModule(selfModule);
    g_iniPath = g_baseDir + L"\\Age2HDFix.ini";
    g_logPath = g_baseDir + L"\\Age2HDFix.log";

    if (!FileExists(g_iniPath)) {
        WriteDefaultIni(g_iniPath);
        g_iniGenerated = FileExists(g_iniPath);
    }

    const wchar_t* ini = g_iniPath.c_str();
    g_config.enableLog = GetPrivateProfileIntW(L"General", L"EnableLog", 1, ini) != 0;
    g_config.logLevel = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"General", L"LogLevel", 2, ini)), 0, 3);

    g_config.enableHudScale = GetPrivateProfileIntW(L"HUD", L"EnableHudScale", 1, ini) != 0;
    g_config.mode = ParseMode(ini);
    g_config.hudScale = std::clamp(ParseFloatSetting(ini, L"HUD", L"HUDScale", 1.60f), 1.0f, 4.0f);
    g_config.virtualWidth = static_cast<int>(GetPrivateProfileIntW(L"HUD", L"VirtualWidth", 1600, ini));
    g_config.virtualHeight = static_cast<int>(GetPrivateProfileIntW(L"HUD", L"VirtualHeight", 900, ini));
    g_config.scaleMenus = GetPrivateProfileIntW(L"HUD", L"ScaleMenus", 0, ini) != 0;

    g_config.upscaleFilter = ParseFilter(ini);
    g_config.sharpenStrength = std::clamp(ParseFloatSetting(ini, L"Upscaling", L"SharpenStrength", 0.65f), 0.0f, 1.0f);

    g_config.enableHotkeys = GetPrivateProfileIntW(L"QoL", L"EnableHotkeys", 1, ini) != 0;
    g_config.enforceMouseClamp = GetPrivateProfileIntW(L"QoL", L"EnforceMouseClamp", 0, ini) != 0;
}

const ConfigData& Get() {
    return g_config;
}

const std::wstring& GetBaseDir() {
    return g_baseDir;
}

const std::wstring& GetIniPath() {
    return g_iniPath;
}

const std::wstring& GetLogPath() {
    return g_logPath;
}

bool WasIniGenerated() {
    return g_iniGenerated;
}

const char* ModeToString(HudScaleMode mode) {
    switch (mode) {
    case HudScaleMode::Auto:   return "Auto";
    case HudScaleMode::Scale:  return "Scale";
    case HudScaleMode::Custom: return "Custom";
    default:                   return "Auto";
    }
}

const char* FilterToString(UpscaleFilter filter) {
    switch (filter) {
    case UpscaleFilter::SharpCAS:      return "SharpCAS";
    case UpscaleFilter::SharpBilinear: return "SharpBilinear";
    case UpscaleFilter::Point:         return "Point";
    case UpscaleFilter::Linear:        return "Linear";
    default:                           return "SharpCAS";
    }
}

} // namespace Age2HDFix::Config
