#pragma once

#include <string>
#include <windows.h>

namespace Age2HDFix {

enum class HudScaleMode {
    Auto = 0,
    Scale = 1,
    Custom = 2,
};

enum class UpscaleFilter {
    SharpCAS = 0,
    SharpBilinear = 1,
    Point = 2,
    Linear = 3,
};

struct ConfigData {
    bool enableLog = true;
    int logLevel = 2;

    bool enableHudScale = true;
    HudScaleMode mode = HudScaleMode::Auto;
    float hudScale = 1.60f;
    int virtualWidth = 1600;
    int virtualHeight = 900;
    bool scaleMenus = false;

    UpscaleFilter upscaleFilter = UpscaleFilter::SharpCAS;
    float sharpenStrength = 0.65f;

    bool enableHotkeys = true;
    bool enforceMouseClamp = false;
};

namespace Config {

void Init(HMODULE selfModule);
const ConfigData& Get();
const std::wstring& GetBaseDir();
const std::wstring& GetIniPath();
const std::wstring& GetLogPath();
bool WasIniGenerated();
const char* ModeToString(HudScaleMode mode);
const char* FilterToString(UpscaleFilter filter);

} // namespace Config

} // namespace Age2HDFix
