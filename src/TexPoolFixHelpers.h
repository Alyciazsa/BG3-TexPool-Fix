#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <dxgi1_4.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "CommonHelpers.h"

namespace bg3fix {

// Graphine::Granite::Internal::ContextImplementation::CreateCache
inline constexpr uint8_t kPatCreateCache[51] = {
    0x48, 0x89, 0x5C, 0x24, 0x18,
    0x55, 0x56, 0x57,
    0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57,
    0x48, 0x83, 0xEC, 0x40,
    0x4D, 0x8B, 0xE8,
    0x4C, 0x8B, 0xFA,
    0x48, 0x8B, 0xE9,
    0x48, 0x89, 0x8C, 0x24, 0x80, 0x00, 0x00, 0x00,
    0xC6, 0x81, 0x24, 0x17, 0x00, 0x00, 0x01,
    0x48, 0x81, 0xC1, 0xFC, 0x16, 0x00, 0x00
};
inline constexpr char kMaskCreateCache[] =
    "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx";
static_assert(sizeof(kMaskCreateCache) - 1 == sizeof(kPatCreateCache));

struct GraniteCacheDescriptor {
    uint64_t cacheSizeInBytes = 0;
    uint8_t pad08[0x20]{};
};
static_assert(sizeof(GraniteCacheDescriptor) == 0x28);

using CreateCacheFn = int32_t(__fastcall*)(void* ctx, const GraniteCacheDescriptor* desc, void** outCache);

struct TexPoolResolved {
    uint64_t fnCreateCache = 0;
};

struct TexPoolConfig {
    bool enabled = true;
    uint64_t iniOverrideMiB = 0;
};

struct VramSnapshot {
    uint64_t totalDedicatedBytes = 0;
    uint64_t budgetBytes = 0;
    uint64_t currentUsageBytes = 0;
    uint64_t availableBytes = 0;
};

inline bool ResolveTexPoolTarget(
    const PeSection* secs,
    size_t secCount,
    TexPoolResolved& out,
    const char*& outFailReason) noexcept {
    out = TexPoolResolved{};
    outFailReason = nullptr;
    if (!secs || secCount == 0) {
        outFailReason = "No executable sections";
        return false;
    }

    uint64_t matchAddr = 0;
    const ScanStatus st = FindPatternUniqueInExecSections(
        secs, secCount, kPatCreateCache, kMaskCreateCache, sizeof(kPatCreateCache), matchAddr);
    if (st != ScanStatus::Found) {
        outFailReason = (st == ScanStatus::Ambiguous)
            ? "Granite::CreateCache signature ambiguous"
            : "Granite::CreateCache signature not found";
        return false;
    }

    out.fnCreateCache = matchAddr;
    return true;
}

inline void EmitCreateCacheTrampoline(uint8_t* dst, uint64_t fnCreateCache) noexcept {
    // Original 5-byte prologue: 48 89 5C 24 18 (mov qword ptr [rsp+18h], rbx)
    std::memcpy(dst, reinterpret_cast<const void*>(fnCreateCache), 5);
    WriteAbsJump(dst + 5, fnCreateCache + 5ULL);
}

inline bool QueryLiveVramSnapshot(VramSnapshot& out) noexcept {
    out = VramSnapshot{};
    HMODULE hDxgi = LoadLibraryW(L"dxgi.dll");
    if (!hDxgi) {
        return false;
    }

    using CreateDXGIFactory1Fn = HRESULT(WINAPI*)(REFIID riid, void** ppFactory);
    const auto pCreateDXGIFactory1 = reinterpret_cast<CreateDXGIFactory1Fn>(
        GetProcAddress(hDxgi, "CreateDXGIFactory1"));
    if (!pCreateDXGIFactory1) {
        FreeLibrary(hDxgi);
        return false;
    }

    static constexpr GUID kIidIDXGIFactory1 = {
        0x770aae78, 0xf26f, 0x4dba, { 0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87 }
    };
    static constexpr GUID kIidIDXGIAdapter3 = {
        0x645967a4, 0x1392, 0x4310, { 0xa7, 0x98, 0x80, 0x53, 0xce, 0x3e, 0x93, 0xfd }
    };

    IDXGIFactory1* factory = nullptr;
    IDXGIAdapter1* bestAdapter = nullptr;
    uint64_t maxVram = 0;

    if (SUCCEEDED(pCreateDXGIFactory1(kIidIDXGIFactory1, reinterpret_cast<void**>(&factory))) && factory) {
        IDXGIAdapter1* adapter = nullptr;
        for (UINT idx = 0; factory->EnumAdapters1(idx, &adapter) != DXGI_ERROR_NOT_FOUND; ++idx) {
            if (adapter) {
                DXGI_ADAPTER_DESC1 desc{};
                if (SUCCEEDED(adapter->GetDesc1(&desc)) && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0) {
                    const uint64_t vram = static_cast<uint64_t>(desc.DedicatedVideoMemory);
                    if (vram > maxVram) {
                        maxVram = vram;
                        if (bestAdapter) {
                            bestAdapter->Release();
                        }
                        bestAdapter = adapter;
                        adapter = nullptr;
                    }
                }
                if (adapter) {
                    adapter->Release();
                    adapter = nullptr;
                }
            }
        }
    }

    if (bestAdapter) {
        out.totalDedicatedBytes = maxVram;
        bool gotLive = false;
        IDXGIAdapter3* adapter3 = nullptr;
        if (SUCCEEDED(bestAdapter->QueryInterface(kIidIDXGIAdapter3, reinterpret_cast<void**>(&adapter3))) && adapter3) {
            DXGI_QUERY_VIDEO_MEMORY_INFO memInfo{};
            if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memInfo))) {
                out.budgetBytes = static_cast<uint64_t>(memInfo.Budget);
                out.currentUsageBytes = static_cast<uint64_t>(memInfo.CurrentUsage);
                out.availableBytes = (out.budgetBytes > out.currentUsageBytes)
                    ? (out.budgetBytes - out.currentUsageBytes)
                    : 0ULL;
                gotLive = true;
            }
            adapter3->Release();
        }
        if (!gotLive) {
            out.budgetBytes = out.totalDedicatedBytes;
            out.currentUsageBytes = 0;
            out.availableBytes = (out.totalDedicatedBytes * 80ULL) / 100ULL;
        }
        bestAdapter->Release();
    }

    if (factory) {
        factory->Release();
    }
    FreeLibrary(hDxgi);
    return out.totalDedicatedBytes > 0;
}

inline uint64_t ComputeTargetCacheBytes(
    uint64_t origBytes,
    const VramSnapshot& vram,
    uint64_t iniOverrideMiB,
    bool enabled) noexcept {
    constexpr uint64_t kMiB = 1024ULL * 1024ULL;
    constexpr uint64_t kAlign64MiB = 64ULL * kMiB;
    constexpr uint64_t kMinHeadroom = 1536ULL * kMiB;
    constexpr uint64_t kHardCap = 6144ULL * kMiB;        // Auto-mode cap (6 GiB)
    constexpr uint64_t kMaxIniMiB = 16384ULL;            // Manual INI cap (16 GiB)

    if (!enabled || origBytes < 256ULL * kMiB) {
        return origBytes;
    }

    if (iniOverrideMiB >= 256ULL) {
        const uint64_t clampedMiB = (iniOverrideMiB > kMaxIniMiB) ? kMaxIniMiB : iniOverrideMiB;
        uint64_t overrideBytes = clampedMiB * kMiB;
        // Optional safety guard: prevent manual overrides from exceeding live free VRAM - 1.5 GiB
        if (vram.availableBytes > kMinHeadroom) {
            const uint64_t safeMax = (vram.availableBytes - kMinHeadroom) & ~(kAlign64MiB - 1ULL);
            if (safeMax < overrideBytes) {
                overrideBytes = safeMax;
            }
        }
        return (overrideBytes > origBytes) ? overrideBytes : origBytes;
    }

    if (vram.availableBytes <= kMinHeadroom) {
        return origBytes;
    }

    uint64_t targetBytes = (vram.availableBytes * 35ULL) / 100ULL;
    const uint64_t headroomCap = vram.availableBytes - kMinHeadroom;
    const uint64_t totalCap = (vram.totalDedicatedBytes > 0)
        ? ((vram.totalDedicatedBytes * 35ULL) / 100ULL)
        : kHardCap;

    if (headroomCap < targetBytes) targetBytes = headroomCap;
    if (totalCap < targetBytes) targetBytes = totalCap;
    if (kHardCap < targetBytes) targetBytes = kHardCap;

    targetBytes &= ~(kAlign64MiB - 1ULL);
    return (targetBytes > origBytes) ? targetBytes : origBytes;
}

inline bool ReadGpuCacheTelemetry(
    const void* gpuCache,
    uint32_t& outTilesX,
    uint32_t& outTilesY,
    uint32_t& outSlices,
    uint64_t& outBytesPerTile) noexcept {
    outTilesX = 0;
    outTilesY = 0;
    outSlices = 0;
    outBytesPerTile = 0;
    if (!gpuCache) {
        return false;
    }
    const auto* p = static_cast<const uint8_t*>(gpuCache);
    std::memcpy(&outBytesPerTile, p + 0x30, sizeof(outBytesPerTile));
    std::memcpy(&outTilesX, p + 0x138, sizeof(outTilesX));
    std::memcpy(&outTilesY, p + 0x13C, sizeof(outTilesY));
    std::memcpy(&outSlices, p + 0x140, sizeof(outSlices));
    return true;
}

inline bool AsciiEqualNoCase(const char* a, size_t aLen, const char* b) noexcept {
    if (!a || !b) {
        return false;
    }
    size_t i = 0;
    while (i < aLen && b[i] != '\0') {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb + ('a' - 'A'));
        if (ca != cb) {
            return false;
        }
        ++i;
    }
    return i == aLen && b[i] == '\0';
}

inline bool ParseUint64Ascii(const char* s, size_t len, uint64_t& outVal) noexcept {
    outVal = 0;
    if (!s || len == 0) {
        return false;
    }
    uint64_t val = 0;
    bool anyDigit = false;
    for (size_t i = 0; i < len; ++i) {
        const char c = s[i];
        if (c < '0' || c > '9') {
            break;
        }
        anyDigit = true;
        val = val * 10ULL + static_cast<uint64_t>(c - '0');
    }
    if (!anyDigit) {
        return false;
    }
    outVal = val;
    return true;
}

inline bool ParseCacheSizeMiB(const char* s, size_t len, uint64_t& outMiB) noexcept {
    outMiB = 0;
    if (!s || len == 0) {
        return false;
    }
    uint64_t val = 0;
    size_t i = 0;
    while (i < len && s[i] >= '0' && s[i] <= '9') {
        val = val * 10ULL + static_cast<uint64_t>(s[i] - '0');
        ++i;
    }
    if (i == 0) {
        return false;
    }
    while (i < len && (s[i] == ' ' || s[i] == '\t')) {
        ++i;
    }
    if (i < len && (s[i] == 'G' || s[i] == 'g')) {
        val *= 1024ULL;
    }
    outMiB = val;
    return true;
}

inline void ParseTexPoolConfigBuffer(const char* buf, size_t bytesRead, TexPoolConfig& out) noexcept {
    out = TexPoolConfig{};
    if (!buf || bytesRead == 0) {
        return;
    }

    size_t pos = 0;
    // Strip UTF-8 BOM (EF BB BF) if saved by Notepad or similar editors
    if (bytesRead >= 3 &&
        static_cast<uint8_t>(buf[0]) == 0xEF &&
        static_cast<uint8_t>(buf[1]) == 0xBB &&
        static_cast<uint8_t>(buf[2]) == 0xBF) {
        pos = 3;
    }

    while (pos < bytesRead) {
        size_t lineEnd = pos;
        while (lineEnd < bytesRead && buf[lineEnd] != '\r' && buf[lineEnd] != '\n') {
            ++lineEnd;
        }

        size_t s = pos;
        while (s < lineEnd && (buf[s] == ' ' || buf[s] == '\t')) ++s;
        size_t e = lineEnd;
        while (e > s && (buf[e - 1] == ' ' || buf[e - 1] == '\t')) --e;

        if (s < e && buf[s] != '#' && buf[s] != ';' && buf[s] != '[') {
            size_t eq = s;
            while (eq < e && buf[eq] != '=') ++eq;
            if (eq < e) {
                size_t ks = s;
                size_t ke = eq;
                while (ke > ks && (buf[ke - 1] == ' ' || buf[ke - 1] == '\t')) --ke;
                size_t vs = eq + 1;
                while (vs < e && (buf[vs] == ' ' || buf[vs] == '\t')) ++vs;
                size_t ve = e;
                while (ve > vs && (buf[ve - 1] == ' ' || buf[ve - 1] == '\t')) --ve;

                uint64_t num = 0;
                if (AsciiEqualNoCase(buf + ks, ke - ks, "EnableMod") &&
                    ParseUint64Ascii(buf + vs, ve - vs, num)) {
                    out.enabled = (num != 0);
                } else if (AsciiEqualNoCase(buf + ks, ke - ks, "CacheSizeMB") &&
                           ParseCacheSizeMiB(buf + vs, ve - vs, num)) {
                    out.iniOverrideMiB = num;
                } else if (AsciiEqualNoCase(buf + ks, ke - ks, "CacheSizeGB") &&
                           ParseUint64Ascii(buf + vs, ve - vs, num)) {
                    out.iniOverrideMiB = num * 1024ULL;
                }
            }
        }

        pos = lineEnd + 1;
    }
}

inline void LoadTexPoolConfig(HMODULE hModule, TexPoolConfig& out) noexcept {
    out = TexPoolConfig{};
    wchar_t iniPath[MAX_PATH]{};
    BuildLogPath(hModule, L"BG3TexPoolFix.ini", iniPath);
    if (iniPath[0] == L'\0') {
        return;
    }

    HANDLE hFile = CreateFileW(
        iniPath,
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return;
    }

    char buf[2048]{};
    DWORD bytesRead = 0;
    const BOOL ok = ReadFile(hFile, buf, sizeof(buf) - 1, &bytesRead, nullptr);
    CloseHandle(hFile);
    if (!ok || bytesRead == 0) {
        return;
    }
    buf[bytesRead] = '\0';
    ParseTexPoolConfigBuffer(buf, static_cast<size_t>(bytesRead), out);
}

} // namespace bg3fix
