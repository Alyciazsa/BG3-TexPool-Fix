#pragma once

#include <windows.h>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "../src/CommonHelpers.h"

namespace bg3test {

inline bool LoadPeFileAsVirtualImage(
    const std::string& exePath,
    std::vector<uint8_t>& outImage,
    uint64_t& outBase,
    std::vector<bg3fix::PeSection>& outExecSecs) {
    outImage.clear();
    outBase = 0;
    outExecSecs.clear();

    HANDLE hFile = CreateFileA(
        exePath.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return false;
    }

    LARGE_INTEGER liSize{};
    if (!GetFileSizeEx(hFile, &liSize) || liSize.QuadPart < 0x1000) {
        CloseHandle(hFile);
        return false;
    }

    std::vector<uint8_t> raw(static_cast<size_t>(liSize.QuadPart));
    size_t totalRead = 0;
    while (totalRead < raw.size()) {
        const DWORD chunk = static_cast<DWORD>(
            (raw.size() - totalRead > 0x1000000ULL) ? 0x1000000ULL : (raw.size() - totalRead));
        DWORD got = 0;
        if (!ReadFile(hFile, raw.data() + totalRead, chunk, &got, nullptr) || got == 0) {
            CloseHandle(hFile);
            return false;
        }
        totalRead += got;
    }
    CloseHandle(hFile);

    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(raw.data());
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 ||
        static_cast<size_t>(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS64) > raw.size()) {
        return false;
    }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(raw.data() + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        return false;
    }

    const uint32_t sizeOfImage = nt->OptionalHeader.SizeOfImage;
    if (sizeOfImage < 0x1000) {
        return false;
    }
    outImage.assign(sizeOfImage, 0);

    const size_t hdrCopy = (nt->OptionalHeader.SizeOfHeaders <= raw.size() &&
                            nt->OptionalHeader.SizeOfHeaders <= outImage.size())
        ? nt->OptionalHeader.SizeOfHeaders
        : 0x1000;
    std::memcpy(outImage.data(), raw.data(), hdrCopy);

    const auto* secHdrs = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        const auto& sh = secHdrs[i];
        if (sh.SizeOfRawData == 0 || sh.PointerToRawData >= raw.size() || sh.VirtualAddress >= outImage.size()) {
            continue;
        }
        size_t copyLen = sh.SizeOfRawData;
        if (sh.PointerToRawData + copyLen > raw.size()) {
            copyLen = raw.size() - sh.PointerToRawData;
        }
        if (sh.VirtualAddress + copyLen > outImage.size()) {
            copyLen = outImage.size() - sh.VirtualAddress;
        }
        std::memcpy(outImage.data() + sh.VirtualAddress, raw.data() + sh.PointerToRawData, copyLen);
    }

    outBase = reinterpret_cast<uint64_t>(outImage.data());
    bg3fix::PeSection tmp[16]{};
    const size_t n = bg3fix::FindExecutableSections(outBase, tmp, 16);
    outExecSecs.assign(tmp, tmp + n);
    return n > 0;
}

} // namespace bg3test