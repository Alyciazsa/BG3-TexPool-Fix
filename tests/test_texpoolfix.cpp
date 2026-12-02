#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../src/CommonHelpers.h"
#include "../src/TexPoolFixHelpers.h"
#include "PeTestLoader.h"

namespace {

constexpr uint64_t kMiB = 1024ULL * 1024ULL;

bool TestComputeTargetCacheBytes() {
    struct Case {
        uint64_t orig;
        bg3fix::VramSnapshot vram;
        uint64_t ini;
        bool enabled;
        uint64_t expected;
        const char* label;
    };

    const Case cases[] = {
        { 64ULL * kMiB,   { 16384ULL * kMiB, 15500ULL * kMiB, 500ULL * kMiB, 15000ULL * kMiB }, 0, true,  64ULL * kMiB,   "small auxiliary cache <256M passthrough" },
        { 640ULL * kMiB,  { 16384ULL * kMiB, 15500ULL * kMiB, 500ULL * kMiB, 15000ULL * kMiB }, 0, false, 640ULL * kMiB,  "disabled passthrough" },
        { 1024ULL * kMiB, { 16384ULL * kMiB, 15500ULL * kMiB, 13964ULL * kMiB, 1536ULL * kMiB }, 0, true, 1024ULL * kMiB, "critically low free VRAM <=1536M stays orig" },
        { 1024ULL * kMiB, { 16384ULL * kMiB, 15500ULL * kMiB, 11404ULL * kMiB, 4096ULL * kMiB }, 0, true, 1408ULL * kMiB, "heavy background VRAM scales down to 1408M" },
        { 640ULL * kMiB,  { 8192ULL * kMiB,  7500ULL * kMiB,  500ULL * kMiB, 7000ULL * kMiB },  0, true,  2432ULL * kMiB, "8GB GPU clean desktop -> 2432M" },
        { 2048ULL * kMiB, { 16384ULL * kMiB, 15500ULL * kMiB, 500ULL * kMiB, 15000ULL * kMiB }, 0, true,  5248ULL * kMiB, "16GB GPU clean desktop -> 5248M" },
        { 2048ULL * kMiB, { 24576ULL * kMiB, 23500ULL * kMiB, 1500ULL * kMiB, 22000ULL * kMiB }, 0, true, 6144ULL * kMiB, "24GB GPU clamped at 6144M" },
        { 2048ULL * kMiB, { 16384ULL * kMiB, 15500ULL * kMiB, 500ULL * kMiB, 15000ULL * kMiB }, 4096, true, 4096ULL * kMiB, "INI override 4096M" },
        { 2048ULL * kMiB, { 24576ULL * kMiB, 23500ULL * kMiB, 1500ULL * kMiB, 22000ULL * kMiB }, 10240, true, 10240ULL * kMiB, "24GB GPU INI override 10240M (10GB)" },
        { 2048ULL * kMiB, { 24576ULL * kMiB, 23500ULL * kMiB, 1500ULL * kMiB, 22000ULL * kMiB }, 99999, true, 16384ULL * kMiB, "24GB GPU INI override clamped to 16384M" },
        { 2048ULL * kMiB, { 16384ULL * kMiB, 15500ULL * kMiB, 500ULL * kMiB, 15000ULL * kMiB }, 99999, true, 13440ULL * kMiB, "16GB GPU INI override safety-clamped to free-1.5G (13440M)" },
    };

    for (const auto& c : cases) {
        const uint64_t got = bg3fix::ComputeTargetCacheBytes(c.orig, c.vram, c.ini, c.enabled);
        if (got != c.expected) {
            std::printf("FAIL: %s got=%llu MiB expected=%llu MiB\n", c.label, got >> 20, c.expected >> 20);
            return false;
        }
    }
    std::printf("PASS: Dynamic-at-creation ComputeTargetCacheBytes & INI matrix\n");
    return true;
}

bool TestIniParser() {
    bg3fix::TexPoolConfig cfg{};

    const char bomIni[] = "\xEF\xBB\xBF" "CacheSizeMB=10240\r\nEnableMod=1\r\n";
    bg3fix::ParseTexPoolConfigBuffer(bomIni, sizeof(bomIni) - 1, cfg);
    if (!cfg.enabled || cfg.iniOverrideMiB != 10240ULL) {
        std::printf("FAIL: UTF-8 BOM INI parse\n");
        return false;
    }

    const char gbSuffixIni[] = "[Settings]\nCacheSizeMB = 10GB\n";
    bg3fix::ParseTexPoolConfigBuffer(gbSuffixIni, sizeof(gbSuffixIni) - 1, cfg);
    if (!cfg.enabled || cfg.iniOverrideMiB != 10240ULL) {
        std::printf("FAIL: CacheSizeMB=10GB parse\n");
        return false;
    }

    const char gbKeyIni[] = "CacheSizeGB=10\nEnableMod=0\n";
    bg3fix::ParseTexPoolConfigBuffer(gbKeyIni, sizeof(gbKeyIni) - 1, cfg);
    if (cfg.enabled || cfg.iniOverrideMiB != 10240ULL) {
        std::printf("FAIL: CacheSizeGB=10 parse\n");
        return false;
    }

    std::printf("PASS: INI parser (UTF-8 BOM, CacheSizeMB=10240, 10GB suffix, CacheSizeGB=10, EnableMod)\n");
    return true;
}

bool TestTrampolineAndTelemetry() {
    uint8_t fakeCache[0x200]{};
    const uint64_t bytesPerTile = 65536ULL;
    const uint32_t tx = 32, ty = 32, sl = 82; // 32*32*82*64KB = 5248 MiB
    std::memcpy(fakeCache + 0x30, &bytesPerTile, sizeof(bytesPerTile));
    std::memcpy(fakeCache + 0x138, &tx, sizeof(tx));
    std::memcpy(fakeCache + 0x13C, &ty, sizeof(ty));
    std::memcpy(fakeCache + 0x140, &sl, sizeof(sl));

    uint32_t gx = 0, gy = 0, gs = 0;
    uint64_t gbpt = 0;
    if (!bg3fix::ReadGpuCacheTelemetry(fakeCache, gx, gy, gs, gbpt) ||
        gx != tx || gy != ty || gs != sl || gbpt != bytesPerTile) {
        std::printf("FAIL: ReadGpuCacheTelemetry mismatch\n");
        return false;
    }

    uint8_t* page = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, 0x2000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!page) {
        std::printf("FAIL: VirtualAlloc failed\n");
        return false;
    }
    std::memset(page, 0xCC, 0x2000);

    const uint8_t synthFn[] = {
        0x48, 0x89, 0x5C, 0x24, 0x18,
        0x48, 0x8B, 0x02,
        0x49, 0x89, 0x00,
        0x33, 0xC0,
        0xC3
    };
    std::memcpy(page, synthFn, sizeof(synthFn));
    bg3fix::EmitCreateCacheTrampoline(page + 0x1000, reinterpret_cast<uint64_t>(page));

    DWORD oldProt = 0;
    VirtualProtect(page, 0x2000, PAGE_EXECUTE_READ, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), page, 0x2000);

    auto trampFn = reinterpret_cast<bg3fix::CreateCacheFn>(page + 0x1000);
    bg3fix::GraniteCacheDescriptor desc{};
    desc.cacheSizeInBytes = 5248ULL * kMiB;
    void* outVal = nullptr;
    const int32_t rc = trampFn(nullptr, &desc, &outVal);
    VirtualFree(page, 0, MEM_RELEASE);

    if (rc != 0 || reinterpret_cast<uint64_t>(outVal) != 5248ULL * kMiB) {
        std::printf("FAIL: Trampoline execution rc=%d outVal=%llu\n", rc, reinterpret_cast<uint64_t>(outVal));
        return false;
    }

    std::printf("PASS: RX trampoline execution & GpuCache telemetry\n");
    return true;
}

bool TestLiveDxgiVram() {
    bg3fix::VramSnapshot snap{};
    if (!bg3fix::QueryLiveVramSnapshot(snap) || snap.totalDedicatedBytes == 0 || snap.budgetBytes == 0) {
        std::printf("FAIL: QueryLiveVramSnapshot failed\n");
        return false;
    }
    const uint64_t target = bg3fix::ComputeTargetCacheBytes(2048ULL * kMiB, snap, 0, true);
    std::printf(
        "PASS: Live DXGI Total=%llu MiB Budget=%llu MiB Used=%llu MiB Free=%llu MiB -> Dynamic TargetPool=%llu MiB\n",
        snap.totalDedicatedBytes >> 20,
        snap.budgetBytes >> 20,
        snap.currentUsageBytes >> 20,
        snap.availableBytes >> 20,
        target >> 20);
    return true;
}

bool TestRealBinary(const std::string& exePath) {
    std::vector<uint8_t> img;
    uint64_t base = 0;
    std::vector<bg3fix::PeSection> execSecs;
    if (!bg3test::LoadPeFileAsVirtualImage(exePath, img, base, execSecs)) {
        std::printf("FAIL: Could not load PE %s\n", exePath.c_str());
        return false;
    }
    bg3fix::TexPoolResolved res{};
    const char* failReason = nullptr;
    if (!bg3fix::ResolveTexPoolTarget(execSecs.data(), execSecs.size(), res, failReason)) {
        std::printf("FAIL: Real PE scan %s failed: %s\n", exePath.c_str(), failReason ? failReason : "unknown");
        return false;
    }
    std::printf("PASS: %s CreateCacheRVA=0x%llX\n", exePath.c_str(), res.fnCreateCache - base);
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (!TestComputeTargetCacheBytes()) return 1;
    if (!TestIniParser()) return 1;
    if (!TestTrampolineAndTelemetry()) return 1;
    if (!TestLiveDxgiVram()) return 1;

    const char* binDirArg = nullptr;
    if (argc > 2 && std::strcmp(argv[1], "--bg3-bin") == 0) {
        binDirArg = argv[2];
    } else if (argc > 1 && argv[1] && argv[1][0] != '\0') {
        binDirArg = argv[1];
    }
    if (binDirArg) {
        const std::string binDir(binDirArg);
        if (!TestRealBinary(binDir + "\\bg3.exe")) return 1;
        if (!TestRealBinary(binDir + "\\bg3_dx11.exe")) return 1;
    }
    std::printf("ALL TESTS PASSED\n");
    return 0;
}
