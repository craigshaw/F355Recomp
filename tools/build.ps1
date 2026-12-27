[CmdletBinding()]
param(
    [ValidateSet('Checks','Analysis','Host','Game')][string]$Target = 'Checks',
    [string]$DiscPath,
    [ValidatePattern('^[A-Za-z0-9][A-Za-z0-9 _-]{0,55}$')][string]$Name,
    [string]$AotSource = '', [string]$StaticSource = '',
    [ValidateRange(1,64)][int]$Jobs = 8
)
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
if ($Target -eq 'Game') {
    $build = Join-Path $projectRoot 'build/DiscGame'
    $source = @('--from-files')
    if ($DiscPath) { $source = @('--disc', (Resolve-Path -LiteralPath $DiscPath).Path) }
    & python -B (Join-Path $PSScriptRoot 'flycast/build_game.py') @source --jobs $Jobs
    if ($LASTEXITCODE) { throw 'Game build failed.' }

    $record = Get-Content -LiteralPath (Join-Path $build 'F355.json') -Raw | ConvertFrom-Json
    if (!$Name) { $Name = "F355-$($record.sha256.Substring(0,12))" }
    $homePath = Join-Path $projectRoot "private/$Name"
    $game = Join-Path $homePath 'game'
    $exe = Join-Path $homePath 'F355.exe'
    & (Join-Path $PSScriptRoot 'flycast/package.ps1') -BuildDir $build -Name $Name -Reuse
    & python -B (Join-Path $projectRoot 'tests/flycast/run_machine.py') --all `
        --exe (Join-Path $build 'Release/machine_test.exe') --game $game
    if ($LASTEXITCODE) { throw 'Game machine checks failed.' }
    Write-Output "Play $exe"
    return
}
if ($Target -eq 'Host') {
    & (Join-Path $PSScriptRoot 'flycast/build.ps1') -AotSource $AotSource -StaticSource $StaticSource -Jobs $Jobs
    return
}
if ($Target -eq 'Analysis') {
    & (Join-Path $PSScriptRoot 'recomp/discovery/build.ps1')
    return
}
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vsRoot = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsRoot) { throw 'Visual Studio C++ Build Tools are required.' }
$cmake = Join-Path $vsRoot 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'
$ctest = Join-Path (Split-Path $cmake) 'ctest.exe'
$build = Join-Path $projectRoot 'build/checks'
New-Item -ItemType Directory -Force $build | Out-Null
& $cmake -S $projectRoot -B $build -G 'Visual Studio 18 2026' -A x64 -DF355_BUILD_ANALYSIS=OFF *> (Join-Path $build 'configure.log')
if ($LASTEXITCODE) { throw "Check configure failed: $build/configure.log" }
& $cmake --build $build --config Release --parallel $Jobs *> (Join-Path $build 'build.log')
if ($LASTEXITCODE) { throw "Check build failed: $build/build.log" }
& $ctest --test-dir $build -C Release --output-on-failure
if ($LASTEXITCODE) { throw 'Native checks failed.' }
