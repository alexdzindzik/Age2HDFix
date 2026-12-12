#pragma once

#include <cstddef>
#include <cstdint>
#include <windows.h>

namespace Age2HDFix::Memory {

bool GetModuleTextSection(HMODULE mod, uint8_t*& base, size_t& size);
size_t GetModuleImageSize(HMODULE mod);

const uint8_t* FindPattern(const uint8_t* start, size_t size, const uint8_t* pattern, const char* mask);

bool HookModuleIAT(HMODULE mod, const char* dllName, const char* funcName, void* replacement, void** originalOut);

bool InstallInlineHook(void* target, size_t stolenLen, void* detour, void** trampolineOut);

bool PatchCallSite(void* site, size_t siteLen, const uint8_t* expectedBytes, void* targetFn, uintptr_t* origRelTargetOut = nullptr);

} // namespace Age2HDFix::Memory
