param(
    [string]$Ue4ssDll = '',
    [string]$Install = '',
    [switch]$SkipTests
)

$ErrorActionPreference = 'Stop'

$modRoot = $PSScriptRoot
$repoRoot = Split-Path (Split-Path $modRoot -Parent) -Parent
$modName = 'GGSTTrainingAssist'
$buildRoot = Join-Path $modRoot 'build'
$stage = Join-Path $buildRoot $modName
$objects = Join-Path $buildRoot 'obj'
$testsOutput = Join-Path $modRoot 'tests\out'
$version = (Get-Content (Join-Path $modRoot 'mod.json') -Raw | ConvertFrom-Json).version
if (-not $version) { $version = '1.0.0' }
$archive = Join-Path $buildRoot "$modName-$version.zip"

if (-not (Test-Path (Join-Path $repoRoot 'SDK.hpp'))) {
    throw "SDK.hpp not found: $repoRoot"
}
if (-not (Test-Path (Join-Path $repoRoot 'gamebridge\pch.h'))) {
    throw "gamebridge\pch.h not found: $repoRoot"
}

if (-not $Ue4ssDll) {
    $Ue4ssDll = Join-Path $repoRoot 'Unverum\Unverum\Dependencies\ue4ss\ue4ss.dll'
}
if (-not (Test-Path -LiteralPath $Ue4ssDll)) {
    throw "Unverum ue4ss.dll not found; pass it with -Ue4ssDll: $Ue4ssDll"
}
$Ue4ssDll = (Resolve-Path -LiteralPath $Ue4ssDll).Path

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath -format value
if (-not $vs) { throw 'Visual Studio with C++ tools was not found' }

$msvc = Get-ChildItem (Join-Path $vs 'VC\Tools\MSVC') -Directory |
    Sort-Object { [version]($_.Name -replace '^v', '') } -Descending |
    Select-Object -First 1
$toolDir = Join-Path $msvc.FullName 'bin\Hostx64\x64'
$cl = Join-Path $toolDir 'cl.exe'
$libTool = Join-Path $toolDir 'lib.exe'
$dumpbin = Join-Path $toolDir 'dumpbin.exe'

$kitRoot = 'C:\Program Files (x86)\Windows Kits\10'
$kit = Get-ChildItem (Join-Path $kitRoot 'Include') -Directory |
    Where-Object { $_.Name -match '^10\.' } |
    Sort-Object Name -Descending |
    Select-Object -First 1
if (-not $kit) { throw 'Windows SDK was not found' }
$kitVersion = $kit.Name

$env:INCLUDE = (@(
    (Join-Path $msvc.FullName 'include'),
    (Join-Path $kitRoot "Include\$kitVersion\ucrt"),
    (Join-Path $kitRoot "Include\$kitVersion\um"),
    (Join-Path $kitRoot "Include\$kitVersion\shared"),
    (Join-Path $kitRoot "Include\$kitVersion\winrt"),
    (Join-Path $kitRoot "Include\$kitVersion\cppwinrt")
) -join ';')
$env:LIB = (@(
    (Join-Path $msvc.FullName 'lib\x64'),
    (Join-Path $kitRoot "Lib\$kitVersion\ucrt\x64"),
    (Join-Path $kitRoot "Lib\$kitVersion\um\x64")
) -join ';')

function Reset-Directory([string]$path, [string]$allowedParent) {
    $resolvedParent = [IO.Path]::GetFullPath($allowedParent).TrimEnd('\')
    $resolvedPath = [IO.Path]::GetFullPath($path).TrimEnd('\')
    if (-not $resolvedPath.StartsWith(
            $resolvedParent + '\',
            [StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to clean a directory outside the workspace: $resolvedPath"
    }
    if (Test-Path -LiteralPath $resolvedPath) {
        Remove-Item -LiteralPath $resolvedPath -Recurse -Force
    }
    New-Item -ItemType Directory -Path $resolvedPath -Force | Out-Null
}

Reset-Directory $buildRoot $modRoot
New-Item -ItemType Directory -Path $objects -Force | Out-Null

Write-Host '[1/4] Checking UE4SS import symbols ...' -ForegroundColor Cyan
$exports = & $dumpbin /exports $Ue4ssDll | Out-String
$requiredExports = @(
    '??0CppUserModBase@RC@@QEAA@XZ',
    '??1CppUserModBase@RC@@UEAA@XZ',
    '?on_update@CppUserModBase@RC@@UEAAXXZ',
    '?on_unreal_init@CppUserModBase@RC@@UEAAXXZ',
    '?on_program_start@CppUserModBase@RC@@UEAAXXZ',
    '?on_lua_start@CppUserModBase@RC@@UEAAXV?$basic_string_view@_WU?$char_traits@_W@std@@@std@@AEAVLua@LuaMadeSimple@2@11AEAV?$vector@PEAVLua@LuaMadeSimple@RC@@V?$allocator@PEAVLua@LuaMadeSimple@RC@@@std@@@4@@Z',
    '?on_lua_start@CppUserModBase@RC@@UEAAXAEAVLua@LuaMadeSimple@2@00AEAV?$vector@PEAVLua@LuaMadeSimple@RC@@V?$allocator@PEAVLua@LuaMadeSimple@RC@@@std@@@std@@@Z',
    '?on_lua_stop@CppUserModBase@RC@@UEAAXV?$basic_string_view@_WU?$char_traits@_W@std@@@std@@AEAVLua@LuaMadeSimple@2@11AEAV?$vector@PEAVLua@LuaMadeSimple@RC@@V?$allocator@PEAVLua@LuaMadeSimple@RC@@@std@@@4@@Z',
    '?on_lua_stop@CppUserModBase@RC@@UEAAXAEAVLua@LuaMadeSimple@2@00AEAV?$vector@PEAVLua@LuaMadeSimple@RC@@V?$allocator@PEAVLua@LuaMadeSimple@RC@@@std@@@std@@@Z',
    '?on_dll_load@CppUserModBase@RC@@UEAAXV?$basic_string_view@_WU?$char_traits@_W@std@@@std@@@Z',
    '?render_tab@CppUserModBase@RC@@UEAAXXZ'
)
$compactExports = $exports -replace '\s+', ''
foreach ($symbol in $requiredExports) {
    if (-not $compactExports.Contains($symbol)) {
        throw "Target ue4ss.dll is missing CppUserModBase ABI export: $symbol"
    }
}

$defFile = Join-Path $objects 'ue4ss.def'
$defLines = @('LIBRARY ue4ss.dll', 'EXPORTS')
foreach ($symbol in $requiredExports) {
    $defLines += "    $symbol"
}
$defLines | Set-Content -LiteralPath $defFile -Encoding ascii
$importLib = Join-Path $objects 'ue4ss.lib'
& $libTool /nologo /machine:x64 "/def:$defFile" "/out:$importLib"
if ($LASTEXITCODE -ne 0) { throw 'Failed to create the UE4SS import library' }

if (-not $SkipTests) {
    Write-Host '[2/4] Building and running config parser tests ...' -ForegroundColor Cyan
    Reset-Directory $testsOutput $modRoot
    & $cl /nologo /std:c++20 /EHsc /utf-8 /W4 /O2 `
        (Join-Path $modRoot 'tests\test_mod_config.cpp') `
        (Join-Path $modRoot 'src\ModConfig.cpp') `
        "/Fo:$testsOutput\" `
        "/Fe:$testsOutput\test_mod_config.exe"
    if ($LASTEXITCODE -ne 0) { throw 'Config parser test compilation failed' }
    & (Join-Path $testsOutput 'test_mod_config.exe')
    if ($LASTEXITCODE -ne 0) { throw 'Config parser tests failed' }

    & $cl /nologo /std:c++20 /EHsc /utf-8 /W4 /O2 `
        "/I$repoRoot" `
        (Join-Path $modRoot 'tests\test_playerinfo_mode.cpp') `
        "/Fo:$testsOutput\" `
        "/Fe:$testsOutput\test_playerinfo_mode.exe"
    if ($LASTEXITCODE -ne 0) { throw 'PlayerInfo mode test compilation failed' }
    & (Join-Path $testsOutput 'test_playerinfo_mode.exe')
    if ($LASTEXITCODE -ne 0) { throw 'PlayerInfo mode tests failed' }
}

Write-Host '[3/4] Building GGSTTrainingAssist.dll ...' -ForegroundColor Cyan
$dll = Join-Path $objects 'main.dll'
$sources = @(
    'gamebridge\BattleReaderGGST.cpp',
    'gamebridge\TrainingOverlay.cpp',
    'gamebridge\asw\AswReader.cpp',
    'gamebridge\asw\SigScan.cpp',
    'gamebridge\asw\FrameHook.cpp',
    'gamebridge\asw\TrainingIntegration.cpp',
    'SDK\Basic.cpp',
    'SDK\CoreUObject_functions.cpp',
    'SDK\Engine_functions.cpp',
    'SDK\RED_functions.cpp',
    'mods\GGSTTrainingAssist\src\ModConfig.cpp',
    'mods\GGSTTrainingAssist\src\ModRuntime.cpp',
    'mods\GGSTTrainingAssist\src\ModMain.cpp'
) | ForEach-Object { Join-Path $repoRoot $_ }

Push-Location $objects
try {
    & $cl /nologo /std:c++20 /EHsc /utf-8 /W3 /O2 /LD /MD `
        /DUNICODE /D_UNICODE /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS `
        /wd4005 /wd4201 /wd4245 /wd4251 /wd4309 /wd4324 /wd4369 /wd4702 `
        "/I$repoRoot" `
        "/I$(Join-Path $repoRoot 'gamebridge')" `
        "/I$modRoot" `
        "/I$(Join-Path $modRoot 'src')" `
        "/Fo:$objects\" `
        @sources `
        "/Fe:$dll" `
        /link $importLib psapi.lib
    if ($LASTEXITCODE -ne 0) { throw "DLL compilation failed (exit $LASTEXITCODE)" }
}
finally {
    Pop-Location
}

Write-Host '[4/4] Assembling the Unverum mod and zip ...' -ForegroundColor Cyan
$runtimeDir = Join-Path $stage 'ue4ss\GGSTTrainingAssist'
New-Item -ItemType Directory -Path (Join-Path $runtimeDir 'dlls') -Force | Out-Null
Copy-Item $dll (Join-Path $runtimeDir 'dlls\main.dll')
Copy-Item (Join-Path $modRoot 'config.example.json') $runtimeDir
Copy-Item (Join-Path $modRoot 'config.example.json') $stage
Copy-Item (Join-Path $modRoot 'mod.json') $stage
Copy-Item (Join-Path $modRoot 'README.md') $stage

if (Test-Path -LiteralPath $archive) {
    Remove-Item -LiteralPath $archive -Force
}
Compress-Archive -Path $stage -DestinationPath $archive -CompressionLevel Optimal

if ($Install) {
    if (-not (Test-Path -LiteralPath $Install -PathType Container)) {
        throw "Unverum mods folder does not exist: $Install"
    }
    $installRoot = (Resolve-Path -LiteralPath $Install).Path
    $destination = Join-Path $installRoot $modName
    if (Test-Path -LiteralPath $destination) {
        $resolvedDestination = (Resolve-Path -LiteralPath $destination).Path
        $resolvedParent = Split-Path $resolvedDestination -Parent
        if (-not $resolvedParent.Equals(
                $installRoot,
                [StringComparison]::OrdinalIgnoreCase)) {
            throw "Refusing to overwrite an unexpected install path: $resolvedDestination"
        }
        Remove-Item -LiteralPath $resolvedDestination -Recurse -Force
    }
    Copy-Item -LiteralPath $stage -Destination $destination -Recurse
    Write-Host "Installed to: $destination" -ForegroundColor Green
}

Write-Host "Mod folder: $stage"
Write-Host "Archive: $archive"
Write-Host "User config: $env:LOCALAPPDATA\GGSTTrainingAssist\config.json" -ForegroundColor Green
