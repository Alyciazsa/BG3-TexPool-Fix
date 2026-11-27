# Security Policy

> **Looking for the mod or downloads?**
> - **Main Project Page & Live Proof:** [BG3-TexPool-Fix README](https://github.com/Alyciazsa/BG3-TexPool-Fix#readme)
> - **Latest Release (`v1.0.0`):** [Download `BG3TexPoolFix_v1.0.0_Universal.zip`](https://github.com/Alyciazsa/BG3-TexPool-Fix/releases/tag/v1.0.0)

## 🔒 Transparency & Zero-Network Guarantee

**BG3 TexPool Fix (`08_BG3TexPoolFix.dll`)** is an auditable, single-purpose C++20 native plugin that runs strictly in-process inside `bg3.exe` / `bg3_dx11.exe`:

- **Strictly `KERNEL32.DLL`-Only Imports:** Compiled with `/MT /GS-` without CRT dynamic dependencies, network libraries (`WinHTTP`, `WinSock`), `USER32`, or `ADVAPI32`. Verify directly with Visual Studio's `dumpbin /DEPENDENTS 08_BG3TexPoolFix.dll`.
- **Dynamic DXGI VRAM Query Only:** Dynamically loads `dxgi.dll` only inside `DetourCreateCache` (never under `DllMain` Loader Lock) to call `IDXGIAdapter3::QueryVideoMemoryInfo` (`Budget - CurrentUsage`) and immediately releases COM interfaces and unloads `dxgi.dll`.
- **Zero Telemetry or Network Calls:** Performs zero outbound/inbound network connections and reads/writes only its own local `BG3TexPoolFix.log` / `BG3TexPoolFix-prev.log` (and optional `BG3TexPoolFix.ini`) alongside the DLL in `bin\NativeMods\`.
- **Fail-Closed Binary Verification & Auto-Fallback:** Before patching any instruction, `ResolveTexPoolTarget()` scans executable PE sections (`IMAGE_SCN_MEM_EXECUTE`) only for the 51-byte zero-wildcard `ContextImplementation::CreateCache` signature and aborts if missing or ambiguous. At runtime, any rejected expansion automatically steps down or falls back to the original descriptor.
