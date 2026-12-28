[CmdletBinding(DefaultParameterSetName = 'Sample')]
param(
    [Parameter(ParameterSetName = 'Sample')][ValidateRange(0,120)][int]$Seconds = 0,
    [Parameter(ParameterSetName = 'Sample')][ValidateRange(0,65535)][int]$Vendor = 0,
    [Parameter(ParameterSetName = 'Package', Mandatory)][switch]$Package
)
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
. (Join-Path $root 'tools/cmake-cache.ps1')
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio C++ Build Tools are required.' }
$cmake = Join-Path $vs 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'
$build = Join-Path $root 'build/input'
New-Item -ItemType Directory -Force $build | Out-Null
Reset-RelocatedCMakeCache $build $PSScriptRoot
& $cmake -S $PSScriptRoot -B $build -G 'Visual Studio 18 2026' -A x64 *> (Join-Path $build 'configure.log')
if ($LASTEXITCODE) { throw "Probe configuration failed. See $build/configure.log" }
& $cmake --build $build --config Release *> (Join-Path $build 'build.log')
if ($LASTEXITCODE) { throw "Probe build failed. See $build/build.log" }
if ($Package) {
    $zip = Join-Path $build 'F355-Wheel-Test.zip'
    $files = @((Join-Path $build 'Release/F355-Wheel-Test.exe'), (Join-Path $PSScriptRoot 'Readme.txt'))
    Compress-Archive -LiteralPath $files -DestinationPath $zip -Force
    Get-Item -LiteralPath $zip
    return
}
& (Join-Path $build 'Release/rig_probe.exe') $Seconds $Vendor
if ($LASTEXITCODE) { throw 'Input probe failed. See diagnostics above.' }
