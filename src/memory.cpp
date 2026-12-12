#include "memory.h"

#include <cstring>

namespace Age2HDFix::Memory {

namespace {

const IMAGE_NT_HEADERS* GetNtHeaders(HMODULE mod) {
    if (!mod) {
        return nullptr;
    }
    const auto* base = reinterpret_cast<const uint8_t*>(mod);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return nullptr;
    }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return nullptr;
    }
    return nt;
}

} // namespace

bool GetModuleTextSection(HMODULE mod, uint8_t*& base, size_t& size) {
    base = nullptr;
    size = 0;
    const IMAGE_NT_HEADERS* nt = GetNtHeaders(mod);
    if (!nt) {
        return false;
    }

    auto* modBytes = reinterpret_cast<uint8_t*>(mod);
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (std::strncmp(reinterpret_cast<const char*>(sec[i].Name), ".text", 5) == 0) {
            base = modBytes + sec[i].VirtualAddress;
            size = sec[i].Misc.VirtualSize;
            return size > 0;
        }
    }
    return false;
}

size_t GetModuleImageSize(HMODULE mod) {
    const IMAGE_NT_HEADERS* nt = GetNtHeaders(mod);
    return nt ? static_cast<size_t>(nt->OptionalHeader.SizeOfImage) : 0;
}

const uint8_t* FindPattern(const uint8_t* start, size_t size, const uint8_t* pattern, const char* mask) {
    if (!start || !pattern || !mask) {
        return nullptr;
    }
    const size_t patLen = std::strlen(mask);
    if (patLen == 0 || size < patLen) {
        return nullptr;
    }

    const size_t limit = size - patLen;
    for (size_t i = 0; i <= limit; ++i) {
        bool matched = true;
        for (size_t j = 0; j < patLen; ++j) {
            if (mask[j] == 'x' && start[i + j] != pattern[j]) {
                matched = false;
                break;
            }
        }
        if (matched) {
            return start + i;
        }
    }
    return nullptr;
}

bool HookModuleIAT(HMODULE mod, const char* dllName, const char* funcName, void* replacement, void** originalOut) {
    if (!mod || !dllName || !funcName || !replacement) {
        return false;
    }
    const IMAGE_NT_HEADERS* nt = GetNtHeaders(mod);
    if (!nt) {
        return false;
    }

    const IMAGE_DATA_DIRECTORY& impDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (impDir.VirtualAddress == 0 || impDir.Size == 0) {
        return false;
    }

    auto* base = reinterpret_cast<uint8_t*>(mod);
    auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + impDir.VirtualAddress);

    for (; desc->Name != 0; ++desc) {
        const char* modName = reinterpret_cast<const char*>(base + desc->Name);
        if (_stricmp(modName, dllName) != 0) {
            continue;
        }

        const DWORD origThunkRva = desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk;
        auto* origThunk = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + origThunkRva);
        auto* iatThunk = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->FirstThunk);

        for (; origThunk->u1.AddressOfData != 0; ++origThunk, ++iatThunk) {
            if (IMAGE_SNAP_BY_ORDINAL(origThunk->u1.Ordinal)) {
                continue;
            }
            const auto* importByName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(
                base + origThunk->u1.AddressOfData);
            if (std::strcmp(reinterpret_cast<const char*>(importByName->Name), funcName) != 0) {
                continue;
            }

            DWORD oldProtect = 0;
            if (!VirtualProtect(&iatThunk->u1.Function, sizeof(iatThunk->u1.Function), PAGE_READWRITE, &oldProtect)) {
                return false;
            }
            if (originalOut && *originalOut == nullptr) {
                *originalOut = reinterpret_cast<void*>(iatThunk->u1.Function);
            }
            iatThunk->u1.Function = reinterpret_cast<ULONG_PTR>(replacement);
            VirtualProtect(&iatThunk->u1.Function, sizeof(iatThunk->u1.Function), oldProtect, &oldProtect);
            FlushInstructionCache(GetCurrentProcess(), &iatThunk->u1.Function, sizeof(iatThunk->u1.Function));
            return true;
        }
    }
    return false;
}

bool InstallInlineHook(void* target, size_t stolenLen, void* detour, void** trampolineOut) {
    if (!target || !detour || !trampolineOut || stolenLen < 5) {
        return false;
    }

    // Allocate executable trampoline: stolen bytes + 5-byte relative JMP back
    const size_t trampSize = stolenLen + 5;
    auto* tramp = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, trampSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) {
        return false;
    }

    std::memcpy(tramp, target, stolenLen);
    const uintptr_t returnAddr = reinterpret_cast<uintptr_t>(target) + stolenLen;
    const uintptr_t trampJmpSrc = reinterpret_cast<uintptr_t>(tramp) + stolenLen;
    tramp[stolenLen] = 0xE9;
    const int32_t trampRel = static_cast<int32_t>(returnAddr - (trampJmpSrc + 5));
    std::memcpy(tramp + stolenLen + 1, &trampRel, sizeof(trampRel));
    FlushInstructionCache(GetCurrentProcess(), tramp, trampSize);

    DWORD oldProtect = 0;
    if (!VirtualProtect(target, stolenLen, PAGE_EXECUTE_READWRITE, &oldProtect)) {
        VirtualFree(tramp, 0, MEM_RELEASE);
        return false;
    }

    auto* targetBytes = static_cast<uint8_t*>(target);
    targetBytes[0] = 0xE9;
    const int32_t detourRel = static_cast<int32_t>(
        reinterpret_cast<uintptr_t>(detour) - (reinterpret_cast<uintptr_t>(target) + 5));
    std::memcpy(targetBytes + 1, &detourRel, sizeof(detourRel));
    for (size_t i = 5; i < stolenLen; ++i) {
        targetBytes[i] = 0x90;
    }

    DWORD dummy = 0;
    VirtualProtect(target, stolenLen, oldProtect, &dummy);
    FlushInstructionCache(GetCurrentProcess(), target, stolenLen);

    *trampolineOut = tramp;
    return true;
}

bool PatchCallSite(void* site, size_t siteLen, const uint8_t* expectedBytes, void* targetFn, uintptr_t* origRelTargetOut) {
    if (!site || !targetFn || siteLen < 5) {
        return false;
    }

    auto* siteBytes = static_cast<uint8_t*>(site);
    if (expectedBytes && std::memcmp(siteBytes, expectedBytes, siteLen) != 0) {
        return false;
    }

    if (origRelTargetOut && siteBytes[0] == 0xE8) {
        int32_t origRel = 0;
        std::memcpy(&origRel, siteBytes + 1, sizeof(origRel));
        *origRelTargetOut = reinterpret_cast<uintptr_t>(site) + 5 + origRel;
    }

    DWORD oldProtect = 0;
    if (!VirtualProtect(site, siteLen, PAGE_EXECUTE_READWRITE, &oldProtect)) {
        return false;
    }

    siteBytes[0] = 0xE8;
    const int32_t rel = static_cast<int32_t>(
        reinterpret_cast<uintptr_t>(targetFn) - (reinterpret_cast<uintptr_t>(site) + 5));
    std::memcpy(siteBytes + 1, &rel, sizeof(rel));
    for (size_t i = 5; i < siteLen; ++i) {
        siteBytes[i] = 0x90;
    }

    DWORD dummy = 0;
    VirtualProtect(site, siteLen, oldProtect, &dummy);
    FlushInstructionCache(GetCurrentProcess(), site, siteLen);
    return true;
}

} // namespace Age2HDFix::Memory
