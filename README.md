# BG3-TexPool-Fix (`08_BG3TexPoolFix.dll`)

Universal AOB NativeMod for Baldur's Gate 3 (Vulkan `bg3.exe` and DirectX 11 `bg3_dx11.exe`).

## What It Fixes
Fixes Act 3 **low-res ("clay") <-> high-res virtual texture thrashing** caused by Larian's hardcoded Graphine Granite GPU TileCache budget (`384 MiB / 640 MiB / 1 GiB / 2 GiB` cap even on 16–24 GB GPUs, with 8 GB GPUs often dropping into the `640 MiB` tier when DXGI reports under `8.39 GB`).

`08_BG3TexPoolFix.dll` hooks `Graphine::Granite::Internal::ContextImplementation::CreateCache` and performs **dynamic-at-creation VRAM sizing** with **stepped-down auto-negotiation**:
- Queries Windows' **live available VRAM** right when Granite creates its GPU TileCache via `IDXGIAdapter3::QueryVideoMemoryInfo` (`Budget - CurrentUsage`).
- Targets `35%` of live free VRAM (aligned to `64 MiB`, preserving `>= 1.5 GiB` headroom for render targets/shaders, capped at `6.0 GiB` and never shrinking below the game's original budget).
- Automatically **steps down** in `512 MiB` / `256 MiB` increments if the graphics API or Granite rejects the initial target (for example, DX11's `4 GiB` single-resource limit), locking in the highest size accepted and falling back to the original descriptor if needed.

## Verified Live In-Game Proof (RTX 5070 Ti 16 GB, Same Save)

| Metric | Vanilla (DX11) | DX11 + `08_BG3TexPoolFix` | Vulkan + `08_BG3TexPoolFix` |
| :--- | :---: | :---: | :---: |
| **Granite TileCache Budget** | `2,048 MiB` | **`3,712 MiB`** (`+1,664 MiB`) | **`5,056 MiB`** (`+3,008 MiB`) |
| **Physical Grid (`X × Y × Slices`)** | `113 × 105 × 7` | **`113 × 111 × 12`** | **`227 × 226 × 4`** |
| **Total Resident High-Res Tiles** | `83,055` tiles | **`150,516` tiles (`+81.2%`)** | **`205,208` tiles (`+147.1%`)** |
| **Granite Allocated Cache VRAM** | `2,053 MiB` | **`3,720 MiB`** | **`5,072 MiB`** |
| **BG3 Dedicated VRAM** | `6,607.4 MiB` | **`8,370.4 MiB`** (`+1,763 MiB`) | **`11,572.9 MiB`** (`+4,965.5 MiB`) |

### Live `BG3TexPoolFix.log` Captures
**DX11 (`bg3_dx11.exe`, auto step-down past DX11 4 GiB resource limit):**
```text
ATTACH bg3_dx11.exe Mode=UniversalAOB_DynamicVRAM CreateCacheRVA=0x43261E0 EnableMod=1 IniOverrideMiB=0
[STEP_DOWN] FailedBudgetMiB=5248 rc=5
[STEP_DOWN] FailedBudgetMiB=4736 rc=5
[STEP_DOWN] FailedBudgetMiB=4224 rc=5
[CREATE_CACHE] rc=0 BudgetMiB=15227 UsedMiB=88 LiveFreeMiB=15138 OrigBudgetMiB=2048 NewBudgetMiB=3712 Grid=113x111x12 TotalTiles=150516 AllocatedCacheMiB=3720
```

**Vulkan (`bg3.exe`, first-try allocation with zero step-downs):**
```text
ATTACH bg3.exe Mode=UniversalAOB_DynamicVRAM CreateCacheRVA=0x4340510 EnableMod=1 IniOverrideMiB=0
[CREATE_CACHE] rc=0 BudgetMiB=15227 UsedMiB=627 LiveFreeMiB=14599 OrigBudgetMiB=2048 NewBudgetMiB=5056 Grid=227x226x4 TotalTiles=205208 AllocatedCacheMiB=5072
```

## Optional Configuration (`BG3TexPoolFix.ini`)
Place `BG3TexPoolFix.ini` next to `08_BG3TexPoolFix.dll` in `bin\NativeMods\`:
```ini
[Settings]
EnableMod=1
CacheSizeMB=0
```
- `CacheSizeMB=0` (default): automatic dynamic sizing (`35%` of live free VRAM, capped at `6144 MiB` / `6 GiB`).
- Manual override: set `CacheSizeMB=10240` (or `CacheSizeMB=10GB` / `CacheSizeGB=10`), up to `16384 MiB` (`16 GiB`), automatically safety-clamped to `liveFreeVRAM - 1.5 GiB` so BG3 still has headroom for render targets and shaders.

## Features
- **Universal AOB scanning** (no hardcoded patch RVAs).
- **Live allocation telemetry** logged to `BG3TexPoolFix.log` (`BudgetMiB`, `UsedMiB`, `LiveFreeMiB`, `OrigBudgetMiB`, `NewBudgetMiB`, `Grid`, `TotalTiles`, `AllocatedCacheMiB`).
- **Zero external runtime dependencies**: imports strictly `KERNEL32.DLL` (loads `dxgi.dll` dynamically only when querying VRAM).
