#include "hud_fix.h"
#include "config.h"
#include "d3d9_upscale.h"
#include "logger.h"
#include "memory.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <windows.h>

namespace Age2HDFix::HudFix {

namespace {

using PFN_SetVirtualRes = void(__thiscall*)(void* renderer, const POINT* size);
using PFN_RenderFrame = int(__thiscall*)(void* renderer, int drawWorld, int arg2);
using PFN_ActivatePanel = void(__thiscall*)(void* panelMgr, void* panel);

PFN_SetVirtualRes Orig_SetVirtualRes = nullptr;
PFN_RenderFrame Orig_RenderFrame = nullptr;
PFN_ActivatePanel Orig_ActivatePanel = nullptr;

void* g_lastPanelMgr = nullptr;
void* g_lastPanel = nullptr;

HWND g_subclassedHwnd = nullptr;
WNDPROC g_origWndProc = nullptr;

// 0 = INI default, 1 = 1280x720, 2 = 1600x900, 3 = 1920x1080, 4 = Native
int g_presetOverride = 0;

bool g_clampInitialized = false;
bool g_mouseClampEnabled = false;
bool g_weClampedCursor = false;

std::atomic<bool> g_pendingPresetCycle{false};
std::atomic<bool> g_pendingFilterCycle{false};
std::atomic<bool> g_pendingClampToggle{false};

std::mutex g_logMutex;
int g_lastReqW = -1;
int g_lastReqH = -1;
int g_lastTargetW = -1;
int g_lastTargetH = -1;
int g_lastClientW = -1;
int g_lastClientH = -1;
bool g_lastScaled = false;

const char* PresetName(int preset) {
    switch (preset) {
    case 0:  return "INI/Auto";
    case 1:  return "1280x720 (2x)";
    case 2:  return "1600x900";
    case 3:  return "1920x1080";
    case 4:  return "Native";
    default: return "INI/Auto";
    }
}

POINT ComputeVirtualResolution(int clientW, int clientH, const ConfigData& cfg) {
    int targetW = clientW;
    int targetH = clientH;

    if (g_presetOverride == 1) {
        targetW = 1280;
        targetH = 720;
    } else if (g_presetOverride == 2) {
        targetW = 1600;
        targetH = 900;
    } else if (g_presetOverride == 3) {
        targetW = 1920;
        targetH = 1080;
    } else if (g_presetOverride == 4) {
        targetW = clientW;
        targetH = clientH;
    } else if (cfg.mode == HudScaleMode::Custom) {
        if (cfg.virtualWidth >= 640 && cfg.virtualHeight >= 480) {
            targetW = cfg.virtualWidth;
            targetH = cfg.virtualHeight;
        }
    } else {
        double scale = 1.0;
        if (cfg.mode == HudScaleMode::Scale) {
            scale = std::clamp(static_cast<double>(cfg.hudScale), 1.0, 4.0);
        } else {
            // Auto preset: 1920x1080 (exact 2x) on 4K+, 1600x900 on 1440p, native on <=1080p
            if (clientH >= 2000) {
                scale = static_cast<double>(clientH) / 1080.0;
            } else if (clientH > 1080) {
                scale = static_cast<double>(clientH) / 900.0;
            }
        }

        if (scale > 1.001) {
            targetW = static_cast<int>(std::lround(static_cast<double>(clientW) / scale));
            targetH = static_cast<int>(std::lround(static_cast<double>(clientH) / scale));
        }
    }

    // Keep even dimensions and clamp within safe engine bounds
    targetW = std::clamp(targetW & ~1, 960, clientW);
    targetH = std::clamp(targetH & ~1, 600, clientH);
    return POINT{targetW, targetH};
}

void LogResolutionChange(
    int reqW, int reqH,
    int targetW, int targetH,
    int clientW, int clientH,
    bool scaled,
    const uint8_t* rendererBytes
) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (reqW == g_lastReqW && reqH == g_lastReqH &&
        targetW == g_lastTargetW && targetH == g_lastTargetH &&
        clientW == g_lastClientW && clientH == g_lastClientH &&
        scaled == g_lastScaled) {
        return;
    }

    g_lastReqW = reqW;
    g_lastReqH = reqH;
    g_lastTargetW = targetW;
    g_lastTargetH = targetH;
    g_lastClientW = clientW;
    g_lastClientH = clientH;
    g_lastScaled = scaled;

    const int activeW = *reinterpret_cast<const int*>(rendererBytes + 0x50);
    const int activeH = *reinterpret_cast<const int*>(rendererBytes + 0x54);
    const int vpLeft = *reinterpret_cast<const int*>(rendererBytes + 0x64);
    const int vpRight = *reinterpret_cast<const int*>(rendererBytes + 0x68);
    const int vpTop = *reinterpret_cast<const int*>(rendererBytes + 0x6C);
    const int vpBottom = *reinterpret_cast<const int*>(rendererBytes + 0x70);

    if (scaled) {
        Logger::Info("HUD Scale Applied: requested=%dx%d, client=%dx%d -> virtual=%dx%d (active=%dx%d, viewport=[%d,%d,%d,%d])",
                     reqW, reqH, clientW, clientH, targetW, targetH,
                     activeW, activeH, vpLeft, vpTop, vpRight, vpBottom);
    } else {
        Logger::Info("SetVirtualRes passthrough: requested=%dx%d, client=%dx%d -> active=%dx%d (viewport=[%d,%d,%d,%d])",
                     reqW, reqH, clientW, clientH,
                     activeW, activeH, vpLeft, vpTop, vpRight, vpBottom);
    }
}

void UpdateCursorClamp(HWND hwnd) {
    if (!g_clampInitialized) {
        g_mouseClampEnabled = Config::Get().enforceMouseClamp;
        g_clampInitialized = true;
    }

    const bool isFocused = hwnd && (GetForegroundWindow() == hwnd) && !IsIconic(hwnd);
    if (!g_mouseClampEnabled || !isFocused) {
        if (g_weClampedCursor) {
            ClipCursor(nullptr);
            g_weClampedCursor = false;
        }
        return;
    }

    RECT rc{};
    if (!GetClientRect(hwnd, &rc) || rc.right <= rc.left || rc.bottom <= rc.top) {
        return;
    }
    POINT tl{rc.left, rc.top};
    POINT br{rc.right, rc.bottom};
    if (!ClientToScreen(hwnd, &tl) || !ClientToScreen(hwnd, &br)) {
        return;
    }
    RECT screenRc{tl.x, tl.y, br.x, br.y};

    RECT currentClip{};
    if (!GetClipCursor(&currentClip) ||
        currentClip.left != screenRc.left ||
        currentClip.top != screenRc.top ||
        currentClip.right != screenRc.right ||
        currentClip.bottom != screenRc.bottom) {
        ClipCursor(&screenRc);
    }
    g_weClampedCursor = true;
}

LRESULT CALLBACK Hooked_WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (Config::Get().enableHotkeys &&
        (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYUP)) {
        const bool ctrlDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (ctrlDown && (wParam == VK_F7 || wParam == VK_F8 || wParam == VK_F9)) {
            if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
                const bool wasDown = (lParam & 0x40000000) != 0;
                if (!wasDown) {
                    if (wParam == VK_F8) {
                        g_pendingPresetCycle.store(true);
                    } else if (wParam == VK_F9) {
                        g_pendingFilterCycle.store(true);
                    } else if (wParam == VK_F7) {
                        g_pendingClampToggle.store(true);
                    }
                }
            }
            return 0;
        }
    }

    if (g_origWndProc) {
        return CallWindowProcW(g_origWndProc, hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void EnsureWindowSubclassed(HWND hwnd) {
    if (!hwnd || hwnd == g_subclassedHwnd) {
        return;
    }
    if (g_subclassedHwnd && g_origWndProc) {
        SetWindowLongW(g_subclassedHwnd, GWL_WNDPROC, reinterpret_cast<LONG>(g_origWndProc));
        g_subclassedHwnd = nullptr;
        g_origWndProc = nullptr;
    }

    LONG prev = SetWindowLongW(hwnd, GWL_WNDPROC, reinterpret_cast<LONG>(Hooked_WndProc));
    if (prev != 0) {
        g_subclassedHwnd = hwnd;
        g_origWndProc = reinterpret_cast<WNDPROC>(prev);
        Logger::Info("HudFix: window subclassed for conflict-free hotkeys (Ctrl+F8 res, Ctrl+F9 filter, Ctrl+F7 clamp).");
    }
}

void __fastcall Hooked_SetVirtualRes(void* renderer, void* /*edx*/, const POINT* requestedSize) {
    if (!Orig_SetVirtualRes) {
        return;
    }
    if (!renderer || !requestedSize) {
        Orig_SetVirtualRes(renderer, requestedSize);
        return;
    }

    auto* rendererBytes = static_cast<const uint8_t*>(renderer);
    HWND hwnd = *reinterpret_cast<HWND const*>(rendererBytes + 0x0C);
    RECT rc{};
    int clientW = 0;
    int clientH = 0;
    if (hwnd && GetClientRect(hwnd, &rc)) {
        clientW = rc.right - rc.left;
        clientH = rc.bottom - rc.top;
    }

    const ConfigData& cfg = Config::Get();
    const bool isFullWindowRequest =
        clientW > 0 && clientH > 0 &&
        std::abs(requestedSize->x - clientW) <= 2 &&
        std::abs(requestedSize->y - clientH) <= 2;

    if (cfg.enableHudScale && (isFullWindowRequest || cfg.scaleMenus) && clientW >= 960 && clientH >= 600) {
        POINT scaled = ComputeVirtualResolution(clientW, clientH, cfg);
        Orig_SetVirtualRes(renderer, &scaled);
        LogResolutionChange(requestedSize->x, requestedSize->y,
                            scaled.x, scaled.y,
                            clientW, clientH,
                            (scaled.x != requestedSize->x || scaled.y != requestedSize->y),
                            rendererBytes);
        return;
    }

    Orig_SetVirtualRes(renderer, requestedSize);
    LogResolutionChange(requestedSize->x, requestedSize->y,
                        requestedSize->x, requestedSize->y,
                        clientW, clientH,
                        false,
                        rendererBytes);
}

void __fastcall Hooked_ActivatePanel(void* panelMgr, void* /*edx*/, void* panel) {
    g_lastPanelMgr = panelMgr;
    g_lastPanel = panel;
    if (Orig_ActivatePanel) {
        Orig_ActivatePanel(panelMgr, panel);
    }
}

void ProcessPendingHotkeys(void* renderer, HWND hwnd) {
    if (g_pendingPresetCycle.exchange(false)) {
        g_presetOverride = (g_presetOverride + 1) % 5;
        Logger::Info("Hotkey Ctrl+F8: resolution preset -> %s", PresetName(g_presetOverride));

        if (renderer && hwnd && g_lastPanelMgr && g_lastPanel && Orig_ActivatePanel) {
            auto* panelBytes = static_cast<const uint8_t*>(g_lastPanel);
            const int fixedW = *reinterpret_cast<const int*>(panelBytes + 0x234);
            const int fixedH = *reinterpret_cast<const int*>(panelBytes + 0x238);
            if (fixedW == 0 && fixedH == 0) {
                RECT rc{};
                if (GetClientRect(hwnd, &rc) && rc.right > rc.left && rc.bottom > rc.top) {
                    POINT clientSize{rc.right - rc.left, rc.bottom - rc.top};
                    // Force SetVirtualRes first so switching back from Native (2560x1440) is never skipped
                    Hooked_SetVirtualRes(renderer, nullptr, &clientSize);
                    Orig_ActivatePanel(g_lastPanelMgr, g_lastPanel);
                }
            }
        }
    }

    if (g_pendingFilterCycle.exchange(false)) {
        UpscaleFilter next = D3D9Upscale::CycleFilter();
        Logger::Info("Hotkey Ctrl+F9: upscale filter -> %s", Config::FilterToString(next));
    }

    if (g_pendingClampToggle.exchange(false)) {
        if (!g_clampInitialized) {
            g_mouseClampEnabled = Config::Get().enforceMouseClamp;
            g_clampInitialized = true;
        }
        g_mouseClampEnabled = !g_mouseClampEnabled;
        Logger::Info("Hotkey Ctrl+F7: mouse clamp -> %s", g_mouseClampEnabled ? "ON" : "OFF");
        if (!g_mouseClampEnabled) {
            ClipCursor(nullptr);
            g_weClampedCursor = false;
        }
    }
}

int __fastcall Hooked_RenderFrame(void* renderer, void* /*edx*/, int drawWorld, int arg2) {
    if (renderer) {
        HWND hwnd = *reinterpret_cast<HWND const*>(static_cast<const uint8_t*>(renderer) + 0x0C);
        EnsureWindowSubclassed(hwnd);
        ProcessPendingHotkeys(renderer, hwnd);
        UpdateCursorClamp(hwnd);
        D3D9Upscale::OnBeforeRenderFrame(renderer);
    }

    int result = Orig_RenderFrame ? Orig_RenderFrame(renderer, drawWorld, arg2) : 0;
    D3D9Upscale::OnAfterRenderFrame();
    return result;
}

} // namespace

bool Install(HMODULE hostExe) {
    uint8_t* textBase = nullptr;
    size_t textSize = 0;
    if (!Memory::GetModuleTextSection(hostExe, textBase, textSize)) {
        Logger::Error("HudFix: failed to locate .text section in host executable.");
        return false;
    }

    // 1. Renderer::SetVirtualRes (0x456130 in AoK HD v5.8.INT)
    static constexpr uint8_t kSetVirtualResSig[] = {
        0x55, 0x8B, 0xEC, 0x56, 0x8B, 0xF1, 0x8B, 0x4D,
        0x08, 0x8B, 0x11, 0x39, 0x56, 0x50, 0x75, 0x08,
        0x8B, 0x46, 0x54, 0x3B, 0x41, 0x04, 0x74, 0x63,
        0x57, 0x89, 0x56, 0x50
    };
    static constexpr char kSetVirtualResMask[] = "xxxxxxxxxxxxxxxxxxxxxxxxxxxx";

    const uint8_t* setVirtualResAddr = Memory::FindPattern(textBase, textSize, kSetVirtualResSig, kSetVirtualResMask);
    if (!setVirtualResAddr) {
        Logger::Error("HudFix: SetVirtualRes AoB signature not found.");
        return false;
    }

    if (!Memory::InstallInlineHook(const_cast<uint8_t*>(setVirtualResAddr), 6,
                                   reinterpret_cast<void*>(Hooked_SetVirtualRes),
                                   reinterpret_cast<void**>(&Orig_SetVirtualRes))) {
        Logger::Error("HudFix: failed to install SetVirtualRes inline hook at 0x%p.", setVirtualResAddr);
        return false;
    }
    Logger::Info("HudFix: SetVirtualRes hooked at 0x%p (Trampoline=0x%p).",
                 setVirtualResAddr, reinterpret_cast<void*>(Orig_SetVirtualRes));

    // 2. Renderer::RenderFrame (0x4548B0 in AoK HD v5.8.INT)
    static constexpr uint8_t kRenderFrameSig[] = {
        0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x24, 0xA1, 0x00,
        0x00, 0x00, 0x00, 0x33, 0xC5, 0x89, 0x45, 0xFC,
        0x53, 0x8B, 0xD9, 0xB8, 0x01, 0x00, 0x00, 0x00,
        0x2B, 0x43, 0x40, 0x89, 0x43, 0x40, 0x8B, 0x43,
        0x48
    };
    static constexpr char kRenderFrameMask[] = "xxxxxxx????xxxxxxxxxxxxxxxxxxxxxx";

    const uint8_t* renderFrameAddr = Memory::FindPattern(textBase, textSize, kRenderFrameSig, kRenderFrameMask);
    if (renderFrameAddr) {
        if (Memory::InstallInlineHook(const_cast<uint8_t*>(renderFrameAddr), 6,
                                      reinterpret_cast<void*>(Hooked_RenderFrame),
                                      reinterpret_cast<void**>(&Orig_RenderFrame))) {
            Logger::Info("HudFix: RenderFrame hooked at 0x%p (Trampoline=0x%p).",
                         renderFrameAddr, reinterpret_cast<void*>(Orig_RenderFrame));
            D3D9Upscale::Install(hostExe, renderFrameAddr);
        } else {
            Logger::Warn("HudFix: failed to hook RenderFrame at 0x%p.", renderFrameAddr);
        }
    } else {
        Logger::Warn("HudFix: RenderFrame AoB signature not found; sharp upscaler/hotkeys disabled.");
    }

    // 3. PanelSystem::ActivatePanel (0x48AAD0 in AoK HD v5.8.INT)
    static constexpr uint8_t kActivatePanelSig[] = {
        0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x24, 0xA1, 0x00,
        0x00, 0x00, 0x00, 0x33, 0xC5, 0x89, 0x45, 0xFC,
        0xA1, 0x00, 0x00, 0x00, 0x00, 0x53, 0x8B, 0x5D,
        0x08, 0x56, 0x8B, 0x70, 0x5C, 0x57, 0x8D, 0x83,
        0x34, 0x02, 0x00, 0x00
    };
    static constexpr char kActivatePanelMask[] = "xxxxxxx????xxxxxx????xxxxxxxxxxxxxxx";

    const uint8_t* activatePanelAddr = Memory::FindPattern(textBase, textSize, kActivatePanelSig, kActivatePanelMask);
    if (activatePanelAddr) {
        if (Memory::InstallInlineHook(const_cast<uint8_t*>(activatePanelAddr), 6,
                                      reinterpret_cast<void*>(Hooked_ActivatePanel),
                                      reinterpret_cast<void**>(&Orig_ActivatePanel))) {
            Logger::Info("HudFix: ActivatePanel hooked at 0x%p (Trampoline=0x%p).",
                         activatePanelAddr, reinterpret_cast<void*>(Orig_ActivatePanel));
        } else {
            Logger::Warn("HudFix: failed to hook ActivatePanel at 0x%p.", activatePanelAddr);
        }
    } else {
        Logger::Warn("HudFix: ActivatePanel AoB signature not found; live Ctrl+F8 refresh disabled.");
    }

    return true;
}

void Shutdown() {
    if (g_subclassedHwnd && g_origWndProc && IsWindow(g_subclassedHwnd)) {
        SetWindowLongW(g_subclassedHwnd, GWL_WNDPROC, reinterpret_cast<LONG>(g_origWndProc));
    }
    g_subclassedHwnd = nullptr;
    g_origWndProc = nullptr;
    if (g_weClampedCursor) {
        ClipCursor(nullptr);
        g_weClampedCursor = false;
    }
}

} // namespace Age2HDFix::HudFix
