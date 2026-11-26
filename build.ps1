param(
    [string]$Bg3BinDir = ''
)

$ErrorActionPreference = 'Stop'

$Root = $PSScriptRoot
$BuildDir = Join-Path $Root 'build'
$ReleaseDir = Join-Path $Root 'release'
$StageDir = Join-Path $ReleaseDir 'stage'
$ShareZip = Join-Path $ReleaseDir 'BG3TexPoolFix_v1.0.0_Universal.zip'
New-Item -ItemType Directory -Path $BuildDir, $ReleaseDir -Force | Out-Null

$ClItem = Get-ChildItem 'C:\Program Files*\Microsoft Visual Studio\*\*\VC\Tools\MSVC\*\bin\Hostx64\x64\cl.exe' -ErrorAction SilentlyContinue |
    Sort-Object FullName | Select-Object -Last 1
if (-not $ClItem) {
    throw 'cl.exe not found under C:\Program Files*\Microsoft Visual Studio\*\*\VC\Tools\MSVC'
}
$ClExe = $ClItem.FullName
$MsvcBinX64 = $ClItem.Directory.FullName
$MsvcRoot = $ClItem.Directory.Parent.Parent.Parent.FullName
$DumpbinExe = Join-Path $MsvcBinX64 'dumpbin.exe'

$SdkBase = 'C:\Program Files (x86)\Windows Kits\10'
$SdkVerItem = Get-ChildItem (Join-Path $SdkBase 'Include\10.0.*') -Directory -ErrorAction SilentlyContinue |
    Where-Object {
        (Test-Path -LiteralPath (Join-Path $_.FullName 'um\windows.h')) -and
        (Test-Path -LiteralPath (Join-Path $SdkBase ("Lib\{0}\um\x64\kernel32.lib" -f $_.Name)))
    } | Sort-Object Name | Select-Object -Last 1
if (-not $SdkVerItem) {
    throw "Windows 10/11 SDK with um\windows.h and kernel32.lib not found under $SdkBase"
}
$SdkIncRoot = $SdkVerItem.FullName
$SdkLibRoot = Join-Path $SdkBase ("Lib\{0}" -f $SdkVerItem.Name)

if (-not (Test-Path -LiteralPath $ClExe)) {
    throw "cl.exe not found at $ClExe"
}
if (-not (Test-Path -LiteralPath $DumpbinExe)) {
    throw "dumpbin.exe not found at $DumpbinExe"
}

$env:INCLUDE = @(
    (Join-Path $MsvcRoot 'include'),
    (Join-Path $SdkIncRoot 'ucrt'),
    (Join-Path $SdkIncRoot 'um'),
    (Join-Path $SdkIncRoot 'shared')
) -join ';'

$env:LIB = @(
    (Join-Path $MsvcRoot 'lib\x64'),
    (Join-Path $SdkLibRoot 'ucrt\x64'),
    (Join-Path $SdkLibRoot 'um\x64')
) -join ';'

$env:PATH = (Join-Path $MsvcRoot 'bin\Hostx64\x64') + ';' + $env:PATH

$DllOut  = Join-Path $BuildDir '08_BG3TexPoolFix.dll'
$DllObj  = Join-Path $BuildDir 'BG3TexPoolFix.obj'
$TestOut = Join-Path $BuildDir 'test_texpoolfix.exe'
$TestObj = Join-Path $BuildDir 'test_texpoolfix.obj'

Write-Host '[1/5] Compiling 08_BG3TexPoolFix.dll (Universal AOB Granite GPU TileCache Pool Fix)...'
& $ClExe /nologo /std:c++20 /O2 /MT /W4 /WX /GS- /EHsc /LD `
    (Join-Path $Root 'src\BG3TexPoolFix.cpp') `
    "/Fo$DllObj" `
    "/Fe$DllOut" `
    /link /NOLOGO kernel32.lib
if ($LASTEXITCODE -ne 0) {
    throw "Failed to compile 08_BG3TexPoolFix.dll (exit $LASTEXITCODE)"
}

Write-Host '[2/5] Compiling test_texpoolfix.exe (/STACK:0x100000)...'
& $ClExe /nologo /std:c++20 /O2 /MT /W4 /WX /EHsc `
    (Join-Path $Root 'tests\test_texpoolfix.cpp') `
    "/Fo$TestObj" `
    "/Fe$TestOut" `
    /link /NOLOGO /STACK:0x100000 kernel32.lib
if ($LASTEXITCODE -ne 0) {
    throw "Failed to compile test_texpoolfix.exe (exit $LASTEXITCODE)"
}

Write-Host '[3/5] Verifying x64 PE header and strictly KERNEL32.DLL-only imports...'
$hdrOut = (& $DumpbinExe /NOLOGO /HEADERS $DllOut) -join "`n"
if ($LASTEXITCODE -ne 0 -or $hdrOut -notmatch '8664 machine \(x64\)' -or $hdrOut -notmatch 'File Type:\s+DLL') {
    throw "Unexpected PE header/architecture in $DllOut"
}
$depOut = & $DumpbinExe /NOLOGO /DEPENDENTS $DllOut
if ($LASTEXITCODE -ne 0) {
    throw "dumpbin /DEPENDENTS failed for $DllOut"
}
if (($depOut -join "`n") -match 'delay load dependencies') {
    throw "Unexpected delay-load dependencies in $DllOut"
}
$deps = @($depOut | Where-Object { $_ -match '^\s+\S+\.dll\s*$' } | ForEach-Object { $_.Trim().ToUpperInvariant() })
Write-Host ("  08_BG3TexPoolFix.dll: x64 DLL, deps=[{0}]" -f ($deps -join ', '))
if ($deps.Count -ne 1 -or $deps[0] -ne 'KERNEL32.DLL') {
    throw "Unexpected dependencies in ${DllOut}: $($deps -join ', ')"
}

# Locate BG3 bin dir automatically for real PE scan if installed
if (-not $Bg3BinDir -and $env:BG3_BIN_DIR) {
    $Bg3BinDir = $env:BG3_BIN_DIR
}
if (-not $Bg3BinDir) {
    $candidates = @(
        'C:\Program Files (x86)\Steam\steamapps\common\Baldurs Gate 3\bin',
        'C:\Program Files (x86)\GOG Galaxy\Games\Baldurs Gate 3\bin',
        'C:\GOG Games\Baldurs Gate 3\bin',
        'D:\SteamLibrary\steamapps\common\Baldurs Gate 3\bin',
        'E:\SteamLibrary\steamapps\common\Baldurs Gate 3\bin'
    )
    $steamReg = (Get-ItemProperty 'HKCU:\Software\Valve\Steam' -ErrorAction SilentlyContinue).SteamPath
    if ($steamReg) {
        $steamNorm = $steamReg.Replace('/', '\')
        $candidates = @((Join-Path $steamNorm 'steamapps\common\Baldurs Gate 3\bin')) + $candidates
        $vdf = Join-Path $steamNorm 'steamapps\libraryfolders.vdf'
        if (Test-Path -LiteralPath $vdf) {
            foreach ($line in Get-Content -LiteralPath $vdf) {
                if ($line -match '"path"\s+"([^"]+)"') {
                    $lib = $Matches[1].Replace('\\', '\')
                    $candidates += (Join-Path $lib 'steamapps\common\Baldurs Gate 3\bin')
                }
            }
        }
    }
    foreach ($c in $candidates) {
        if (Test-Path -LiteralPath (Join-Path $c 'bg3.exe')) {
            $Bg3BinDir = $c
            break
        }
    }
}

Write-Host '[4/5] Running unit tests, trampoline/DXGI VRAM proof, and live BG3 binary scans...'
if ($Bg3BinDir) {
    & $TestOut --bg3-bin $Bg3BinDir
} else {
    & $TestOut
}
if ($LASTEXITCODE -ne 0) {
    throw "test_texpoolfix.exe failed (exit $LASTEXITCODE)"
}

Write-Host '[5/5] Packaging universal Nexus/GitHub release ZIP and verifying checksum...'
if (Test-Path -LiteralPath $StageDir) {
    Remove-Item -LiteralPath $StageDir -Recurse -Force
}
$nativeModsStage = Join-Path $StageDir 'bin\NativeMods'
New-Item -ItemType Directory -Path $nativeModsStage -Force | Out-Null

$dllHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $DllOut).Hash
Copy-Item -LiteralPath $DllOut -Destination (Join-Path $nativeModsStage '08_BG3TexPoolFix.dll') -Force
Copy-Item -LiteralPath (Join-Path $Root 'README.md') -Destination (Join-Path $StageDir 'README.txt') -Force
Copy-Item -LiteralPath (Join-Path $Root 'LICENSE') -Destination (Join-Path $StageDir 'LICENSE') -Force
"$dllHash  bin/NativeMods/08_BG3TexPoolFix.dll" | Set-Content -LiteralPath (Join-Path $StageDir 'SHA256.txt') -Encoding Ascii
"$dllHash  08_BG3TexPoolFix.dll" | Set-Content -LiteralPath (Join-Path $ReleaseDir 'SHA256.txt') -Encoding Ascii

if (Test-Path -LiteralPath $ShareZip) {
    Remove-Item -LiteralPath $ShareZip -Force
}
Compress-Archive -Path (Join-Path $StageDir '*') -DestinationPath $ShareZip -CompressionLevel Optimal
Remove-Item -LiteralPath $StageDir -Recurse -Force

Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = [System.IO.Compression.ZipFile]::OpenRead($ShareZip)
try {
    $entryNames = @($zip.Entries | Where-Object { -not $_.FullName.EndsWith('/') -and -not $_.FullName.EndsWith('\') } | ForEach-Object { $_.FullName.Replace('\', '/') } | Sort-Object)
    $expectedNames = @('bin/NativeMods/08_BG3TexPoolFix.dll', 'LICENSE', 'README.txt', 'SHA256.txt')
    if (($entryNames -join ',') -ne ($expectedNames -join ',')) {
        throw "Unexpected ZIP entries: $($entryNames -join ', ')"
    }
    $dllEntry = $zip.GetEntry('bin/NativeMods/08_BG3TexPoolFix.dll')
    if (-not $dllEntry) { $dllEntry = $zip.GetEntry('bin\NativeMods\08_BG3TexPoolFix.dll') }
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try {
        $stream = $dllEntry.Open()
        try {
            $zipDllHash = ([System.BitConverter]::ToString($sha.ComputeHash($stream))).Replace('-', '')
        } finally {
            $stream.Dispose()
        }
    } finally {
        $sha.Dispose()
    }
    if ($zipDllHash -ne $dllHash) {
        throw "ZIP DLL hash mismatch: $zipDllHash != $dllHash"
    }
} finally {
    $zip.Dispose()
}

Write-Host ''
Write-Host 'Build, PE verification, self-tests, and ZIP packaging succeeded:'
Write-Host "  DLL: $DllOut (SHA256: $dllHash)"
Write-Host "  Zip: $ShareZip"
