[CmdletBinding()]
param(
    [string]$Capture,
    [string]$Plan,
    [switch]$RebuildFlycast
)
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
. (Join-Path $projectRoot 'tools/cmake-cache.ps1')
if (-not $Plan) { $Plan = Join-Path $PSScriptRoot '../../config/regions.json' }
$runName = 'connected-' + [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssfffZ')
$rootOutput = Join-Path $projectRoot "private\recomp\$runName"
$output = Join-Path $rootOutput 'generated'
$build = Join-Path $projectRoot "build\recomp\$runName"
function Invoke-Checked([string]$Program,[string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed ($LASTEXITCODE)" }
}
Push-Location $projectRoot
try {
    Invoke-Checked python @((Join-Path $PSScriptRoot '../test.py'),'recompiler','--pattern','test_connected.py')
    New-Item -ItemType Directory $rootOutput | Out-Null
    if (-not $Capture) {
        if ($RebuildFlycast) { & (Join-Path $projectRoot 'tools\flycast\build.ps1') }
        $reference = Get-Content -LiteralPath (Join-Path $projectRoot 'build\flycast\research-build.json') -Raw | ConvertFrom-Json
        foreach ($name in @('src/runtime/flycast/integration.cmake','src/runtime/flycast/debug/f355_region.cpp','src/runtime/flycast/debug/f355_region.h','src/runtime/flycast/debug/f355_trace.cpp')) {
            $recorded = @($reference.maintained_files | Where-Object { $_.file.Replace('\','/') -eq $name })
            $path = Join-Path $projectRoot $name
            if ($recorded.Count -ne 1 -or $recorded[0].sha256 -ne (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLower()) {
                throw 'Reference source changed; use -RebuildFlycast.'
            }
        }
        if ($reference.executable_sha256 -ne (Get-FileHash -LiteralPath $reference.executable -Algorithm SHA256).Hash.ToLower()) {
            throw 'Reference executable changed; use -RebuildFlycast.'
        }
        $request = Join-Path $rootOutput 'capture-plan.bin'
        Invoke-Checked python @((Join-Path $PSScriptRoot '../../src/recompiler/connected.py'),'plan',$Plan,$request)
        $run = & (Join-Path $projectRoot 'tools\flycast\run.ps1') -Mode Baseline -Frames 600 -Label live-regions -RegionPlan $request -Wait -PassThru
        if ($run.ExitCode -ne 0) { throw 'Live capture process failed' }
        $Capture = $run.Output
    }
    Invoke-Checked python @((Join-Path $PSScriptRoot '../../src/recompiler/connected.py'),'prepare',$Plan,$Capture,$output)
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vsRoot = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsRoot) { throw 'Visual Studio C++ Build Tools required.' }
    $cmake = Join-Path $vsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    Reset-RelocatedCMakeCache $build (Join-Path $projectRoot 'src/recompiler')
    & $cmake -S (Join-Path $PSScriptRoot '../../src/recompiler') -B $build -G 'Visual Studio 18 2026' -A x64 "-DCONNECTED_CPP=$($output.Replace('\','/'))/connected.cpp" *> (Join-Path $output 'configure.log')
    if ($LASTEXITCODE -ne 0) { throw "Configure failed: $output\configure.log" }
    & $cmake --build $build --config Release --parallel 8 *> (Join-Path $output 'build.log')
    if ($LASTEXITCODE -ne 0) { throw "Build failed: $output\build.log" }
    $exe = Join-Path $build 'Release\connected_test.exe'
    Invoke-Checked (Join-Path $build 'Release\runtime_test.exe') @()
    Invoke-Checked $exe @($output)
    Invoke-Checked python @((Join-Path $PSScriptRoot '../../src/recompiler/connected.py'),'compare',$output)
    Invoke-Checked python @((Join-Path $PSScriptRoot '../../src/recompiler/check_connected.py'),$output,$exe)
    $sourceHashes = Get-ChildItem -LiteralPath $PSScriptRoot -Recurse -File | Where-Object { $_.FullName -notmatch '__pycache__' } | ForEach-Object {
        @{ file=[IO.Path]::GetRelativePath($PSScriptRoot,$_.FullName); sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLower() }
    }
    @{
        completed_utc=[DateTime]::UtcNow.ToString('o'); capture=[IO.Path]::GetFullPath($Capture)
        executable=$exe; executable_sha256=(Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash.ToLower()
        maintained_files=@($sourceHashes)
    } | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $output 'connected-build.json') -Encoding utf8
    Write-Output "Validated connected regions: $output"
} finally { Pop-Location }
