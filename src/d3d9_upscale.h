#pragma once

#include "config.h"
#include <cstdint>
#include <windows.h>

namespace Age2HDFix::D3D9Upscale {

bool Install(HMODULE hostExe, const uint8_t* renderFrameAddr);

void OnBeforeRenderFrame(void* renderer);
void OnAfterRenderFrame();

UpscaleFilter CycleFilter();
UpscaleFilter GetActiveFilter();

void Shutdown();

} // namespace Age2HDFix::D3D9Upscale
