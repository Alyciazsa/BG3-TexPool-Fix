# BG3-TexPool-Fix (`08_BG3TexPoolFix.dll`)

Universal AOB NativeMod for Baldur's Gate 3 (Vulkan `bg3.exe` and DirectX 11 `bg3_dx11.exe`).

## What It Fixes
Fixes Act 3 **low-res ("clay") <-> high-res virtual texture thrashing** caused by Larian's hardcoded Graphine Granite GPU TileCache budget (`384 MiB / 640 MiB / 1 GiB / 2 GiB` cap even on 16–24 GB GPUs, with 8 GB GPUs often dropping into the `640 MiB` tier when DXGI reports under `8.39 GB`).

`08_BG3TexPoolFix.dll` hooks `Graphine::Granite::Internal::ContextImplementation::CreateCache` and performs **dynamic-at-creation VRAM sizing** with **stepped-down auto-negotiation**:
- Queries Windows' **live available VRAM** right when Granite creates its GPU TileCache via `IDXGIAdapter3::QueryVideoMemoryInfo` (`Budget - CurrentUsage`).
- Targets `35%` of live free VRAM (aligned to `64 MiB`, preserving `>= 1.5 GiB` headroom for render targets/shaders, capped at `6.0 GiB` and never shrinking below the game's original budget).
- Automatically **steps down** in `512 MiB` / `256 MiB` increments if the graphics API or Granite rejects the initial target (for example, DX11's `4 GiB` single-resource limit), locking in the highest size accepted and falling back to the original descriptor if needed.

## Verified Live In-Game Proof (`bg3_dx11.exe`, RTX 5070 Ti 16 GB)

| Metric | Vanilla (No Fix) | With `08_BG3TexPoolFix.dll` | Delta |
| :--- | :---: | :---: | :---: |
| **Granite TileCache Budget** | `2,048 MiB` | **`3,712 MiB`** | **`+1,664 MiB`** |
| **Physical Grid (`X × Y × Slices`)** | `113 × 105 × 7` | **`113 × 111 × 12`** | **`+5` slices** |
| **Total Resident High-Res Tiles** | `83,055` tiles | **`150,516` tiles** | **`+67,461` tiles (`+81.2%`)** |
| **Granite Allocated Cache VRAM** | `2,053 MiB` | **`3,720 MiB`** | **`+1,667 MiB`** |
| **BG3 Dedicated VRAM** | `6,607.4 MiB` | **`8,370.4 MiB`** | **`+1,763.0 MiB`** |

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
