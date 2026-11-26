# BG3-TexPool-Fix (`08_BG3TexPoolFix.dll`)

Universal AOB NativeMod for Baldur's Gate 3 (Vulkan `bg3.exe` and DirectX 11 `bg3_dx11.exe`).

## What It Fixes
Fixes Act 3 **low-res ("clay") <-> high-res virtual texture thrashing** caused by Larian's hardcoded Graphine Granite GPU TileCache budget (`384 MiB / 640 MiB / 1 GiB / 2 GiB` cap even on 16–24 GB GPUs, with 8 GB GPUs often dropping into the `640 MiB` tier).

`08_BG3TexPoolFix.dll` hooks `Graphine::Granite::Internal::ContextImplementation::CreateCache` and performs **dynamic-at-creation VRAM sizing** via `IDXGIAdapter3::QueryVideoMemoryInfo` (`Budget - CurrentUsage`):
- Queries Windows' **live available VRAM** right when Granite creates its GPU TileCache.
- Allocates `35%` of live free VRAM (aligned to `64 MiB`, preserving `>= 1.5 GiB` headroom for render targets/shaders, capped at `6.0 GiB` and never shrinking below the game's original budget).
- Automatically scales up on clean systems and scales down when background apps consume VRAM.
- If a GPU rejects the expanded allocation, it automatically falls back to the original descriptor without crashing.

## Optional Configuration (`BG3TexPoolFix.ini`)
Place `BG3TexPoolFix.ini` next to `08_BG3TexPoolFix.dll` in `bin\NativeMods\`:
```ini
[Settings]
EnableMod=1
CacheSizeMB=0
```
(`CacheSizeMB=0` uses live `QueryVideoMemoryInfo` dynamic sizing; set `>= 256` to override, clamped up to `8192`).

## Features
- **Universal AOB scanning** (no hardcoded patch RVAs).
- **Live allocation telemetry** logged to `BG3TexPoolFix.log` (`BudgetMiB`, `UsedMiB`, `LiveFreeMiB`, `OrigBudgetMiB`, `NewBudgetMiB`, `Grid`, `TotalTiles`, `AllocatedCacheMiB`).
- **Zero external runtime dependencies**: imports strictly `KERNEL32.DLL` (loads `dxgi.dll` dynamically only when querying VRAM).
