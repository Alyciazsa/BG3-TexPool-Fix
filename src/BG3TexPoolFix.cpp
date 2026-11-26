#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

#include "CommonHelpers.h"
#include "TexPoolFixHelpers.h"

namespace {

constexpr size_t kRelaySize = 0x1000;
constexpr size_t kMaxExecSections = 16;

uint8_t* gRelay = nullptr;
bg3fix::CreateCacheFn gOrigCreateCache = nullptr;
bg3fix::TexPoolConfig gConfig{};
std::atomic<uint64_t> gCachesExpanded{0};
std::atomic<uint64_t> gFallbacks{0};
bool gHookActive = false;
wchar_t gLogPath[MAX_PATH]{};

int32_t __fastcall DetourCreateCache(
    void* ctx,
    const bg3fix::GraniteCacheDescriptor* desc,
    void** outCache) {
    if (!desc) {
        return gOrigCreateCache(ctx, desc, outCache);
    }

    bg3fix::VramSnapshot liveVram{};
    bg3fix::QueryLiveVramSnapshot(liveVram);

    const uint64_t origBytes = desc->cacheSizeInBytes;
    const uint64_t targetBytes = bg3fix::ComputeTargetCacheBytes(
        origBytes, liveVram, gConfig.iniOverrideMiB, gConfig.enabled);

    constexpr uint64_t kMiB = 1024ULL * 1024ULL;
    uint64_t tryBytes = targetBytes;
    int32_t rc = -1;
    bool fellBack = false;

    while (tryBytes > origBytes) {
        bg3fix::GraniteCacheDescriptor modDesc = *desc;
        modDesc.cacheSizeInBytes = tryBytes;
        rc = gOrigCreateCache(ctx, &modDesc, outCache);
        if (rc == 0) {
            break;
        }

        HANDLE hStepLog = bg3fix::OpenLogFile(gLogPath, false);
        if (hStepLog != INVALID_HANDLE_VALUE) {
            bg3fix::LogBuffer sbuf;
            sbuf.PutTimestamp();
            sbuf.PutStr("[STEP_DOWN] FailedBudgetMiB=");
            sbuf.PutDec(tryBytes >> 20);
            sbuf.PutStr(" rc=");
            sbuf.PutDec(static_cast<uint64_t>(static_cast<uint32_t>(rc)));
            sbuf.PutStr("\r\n");
            sbuf.FlushToFile(hStepLog);
            CloseHandle(hStepLog);
        }

        const uint64_t step = (tryBytes <= origBytes + 1024ULL * kMiB) ? (256ULL * kMiB) : (512ULL * kMiB);
        tryBytes = (tryBytes > origBytes + step) ? (tryBytes - step) : origBytes;
    }

    if (rc != 0) {
        if (targetBytes > origBytes) {
            fellBack = true;
            gFallbacks.fetch_add(1, std::memory_order_relaxed);
        }
        tryBytes = origBytes;
        rc = gOrigCreateCache(ctx, desc, outCache);
    }

    if (tryBytes > origBytes || fellBack) {
        if (!fellBack && rc == 0) {
            gCachesExpanded.fetch_add(1, std::memory_order_relaxed);
        }
        HANDLE hLog = bg3fix::OpenLogFile(gLogPath, false);
        if (hLog != INVALID_HANDLE_VALUE) {
            bg3fix::LogBuffer buf;
            buf.PutTimestamp();
            buf.PutStr(fellBack ? "[FALLBACK] " : "[CREATE_CACHE] ");
            buf.PutStr("rc=");
            buf.PutDec(static_cast<uint64_t>(static_cast<uint32_t>(rc)));
            buf.PutStr(" BudgetMiB=");
            buf.PutDec(liveVram.budgetBytes >> 20);
            buf.PutStr(" UsedMiB=");
            buf.PutDec(liveVram.currentUsageBytes >> 20);
            buf.PutStr(" LiveFreeMiB=");
            buf.PutDec(liveVram.availableBytes >> 20);
            buf.PutStr(" OrigBudgetMiB=");
            buf.PutDec(origBytes >> 20);
            buf.PutStr(" NewBudgetMiB=");
            buf.PutDec(tryBytes >> 20);

            if (rc == 0 && outCache && *outCache) {
                uint32_t tx = 0, ty = 0, sl = 0;
                uint64_t bpt = 0;
                if (bg3fix::ReadGpuCacheTelemetry(*outCache, tx, ty, sl, bpt)) {
                    const uint64_t totalTiles =
                        static_cast<uint64_t>(tx) * static_cast<uint64_t>(ty) * static_cast<uint64_t>(sl);
                    const uint64_t allocMiB = (totalTiles * bpt) >> 20;
                    buf.PutStr(" Grid=");
                    buf.PutDec(tx);
                    buf.PutChar('x');
                    buf.PutDec(ty);
                    buf.PutChar('x');
                    buf.PutDec(sl);
                    buf.PutStr(" TotalTiles=");
                    buf.PutDec(totalTiles);
                    buf.PutStr(" AllocatedCacheMiB=");
                    buf.PutDec(allocMiB);
                }
            }
            buf.PutStr("\r\n");
            buf.FlushToFile(hLog);
            CloseHandle(hLog);
        }
    }

    return rc;
}

void InstallOnAttach(HMODULE hModule) noexcept {
    bg3fix::BuildLogPath(hModule, L"BG3TexPoolFix.log", gLogPath);
    HANDLE hLog = bg3fix::OpenLogFile(gLogPath, true);

    bg3fix::LoadTexPoolConfig(hModule, gConfig);

    const HMODULE hExe = GetModuleHandleW(nullptr);
    const uint64_t base = reinterpret_cast<uint64_t>(hExe);
    wchar_t exePathBuf[MAX_PATH]{};
    const wchar_t* exeName = bg3fix::GetModuleBaseName(hExe, exePathBuf);

    bg3fix::PeImageIdentity id{};
    if (!bg3fix::ReadPeImageIdentity(base, id)) {
        bg3fix::LogLine(hLog, "ERROR: Invalid PE header on main executable.");
        if (hLog != INVALID_HANDLE_VALUE) CloseHandle(hLog);
        return;
    }

    bg3fix::PeSection execSecs[kMaxExecSections]{};
    const size_t secCount = bg3fix::FindExecutableSections(base, execSecs, kMaxExecSections);

    bg3fix::TexPoolResolved resolved{};
    const char* failReason = nullptr;
    if (!bg3fix::ResolveTexPoolTarget(execSecs, secCount, resolved, failReason)) {
        bg3fix::LogBuffer buf;
        buf.PutTimestamp();
        buf.PutStr("ERROR: ResolveTexPoolTarget failed: ");
        buf.PutStr(failReason ? failReason : "unknown");
        buf.PutStr("\r\n");
        buf.FlushToFile(hLog);
        if (hLog != INVALID_HANDLE_VALUE) CloseHandle(hLog);
        return;
    }

    gRelay = bg3fix::AllocateNearRelay(
        base, id.sizeOfImage, resolved.fnCreateCache, resolved.fnCreateCache + 5ULL, kRelaySize);
    if (!gRelay) {
        bg3fix::LogLine(hLog, "ERROR: Failed to allocate near relay within +-2 GiB.");
        if (hLog != INVALID_HANDLE_VALUE) CloseHandle(hLog);
        return;
    }
    std::memset(gRelay, 0, kRelaySize);

    bg3fix::WriteAbsJump(gRelay + 0x00, reinterpret_cast<uint64_t>(&DetourCreateCache));
    bg3fix::EmitCreateCacheTrampoline(gRelay + 0x20, resolved.fnCreateCache);
    gOrigCreateCache = reinterpret_cast<bg3fix::CreateCacheFn>(gRelay + 0x20);

    DWORD oldProt = 0;
    if (!VirtualProtect(gRelay, kRelaySize, PAGE_EXECUTE_READ, &oldProt)) {
        VirtualFree(gRelay, 0, MEM_RELEASE);
        gRelay = nullptr;
        gOrigCreateCache = nullptr;
        bg3fix::LogLine(hLog, "ERROR: VirtualProtect PAGE_EXECUTE_READ failed.");
        if (hLog != INVALID_HANDLE_VALUE) CloseHandle(hLog);
        return;
    }
    FlushInstructionCache(GetCurrentProcess(), gRelay, kRelaySize);

    gHookActive = bg3fix::WriteNearJumpPatch(resolved.fnCreateCache, 5, reinterpret_cast<uint64_t>(gRelay));

    bg3fix::LogBuffer buf;
    buf.PutTimestamp();
    buf.PutStr(gHookActive ? "ATTACH " : "ERROR: WriteNearJumpPatch failed on ");
    buf.PutWideAsAscii(exeName);
    buf.PutStr(" Mode=UniversalAOB_DynamicVRAM CreateCacheRVA=");
    buf.PutHex(resolved.fnCreateCache - base);
    buf.PutStr(" EnableMod=");
    buf.PutDec(gConfig.enabled ? 1 : 0);
    buf.PutStr(" IniOverrideMiB=");
    buf.PutDec(gConfig.iniOverrideMiB);
    buf.PutStr("\r\n");
    buf.FlushToFile(hLog);
    if (hLog != INVALID_HANDLE_VALUE) CloseHandle(hLog);
}

void LogOnDetach() noexcept {
    if (!gHookActive) {
        return;
    }
    HANDLE hLog = bg3fix::OpenLogFile(gLogPath, false);
    if (hLog != INVALID_HANDLE_VALUE) {
        bg3fix::LogBuffer buf;
        buf.PutTimestamp();
        buf.PutStr("DETACH CachesExpanded=");
        buf.PutDec(gCachesExpanded.load(std::memory_order_relaxed));
        buf.PutStr(" Fallbacks=");
        buf.PutDec(gFallbacks.load(std::memory_order_relaxed));
        buf.PutStr("\r\n");
        buf.FlushToFile(hLog);
        CloseHandle(hLog);
    }
}

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ulReasonForCall, LPVOID /*lpvReserved*/) {
    if (ulReasonForCall == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        InstallOnAttach(hModule);
    } else if (ulReasonForCall == DLL_PROCESS_DETACH) {
        LogOnDetach();
    }
    return TRUE;
}
