[CmdletBinding()]
param(
    [string]$Inventory,
    [string[]]$Captures = @(
        'private\traces\20261002T121307604Z-coverage-benchmark',
        'private\traces\20261002T132906954Z-coverage-first-race'
    ),
    [switch]$RebuildFlycast
)
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
. (Join-Path $projectRoot 'tools/cmake-cache.ps1')
$runName = 'pilot-' + [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssfffZ')
$output = Join-Path $projectRoot "private\recomp\$runName"
$build = Join-Path $projectRoot "build\recomp\$runName"

function Invoke-Checked([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed ($LASTEXITCODE)" }
}

Push-Location $projectRoot
try {
    if ($RebuildFlycast) { & (Join-Path $projectRoot 'tools\flycast\build.ps1') }
    $exe = Join-Path $projectRoot 'build\flycast\Release\flycast.exe'
    $buildManifest = Join-Path $projectRoot 'build\flycast\research-build.json'
    if (-not (Test-Path -LiteralPath $exe) -or -not (Test-Path -LiteralPath $buildManifest)) {
        throw 'Build the reference with tools\flycast\build.ps1 or pass -RebuildFlycast.'
    }
    $reference = Get-Content -LiteralPath $buildManifest -Raw | ConvertFrom-Json
    $oracleSource = Join-Path $projectRoot 'src\runtime\flycast\debug\f355_oracle.cpp'
    $recorded = @($reference.maintained_files | Where-Object { $_.file.Replace('\','/') -eq 'src/runtime/flycast/debug/f355_oracle.cpp' })
    if ($recorded.Count -ne 1 -or $recorded[0].sha256 -ne (Get-FileHash -LiteralPath $oracleSource -Algorithm SHA256).Hash.ToLower() -or
        $reference.executable_sha256 -ne (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash.ToLower()) {
        throw 'Reference build is stale; use -RebuildFlycast.'
    }
    Invoke-Checked python @((Join-Path $PSScriptRoot '../test.py'),'recompiler','--pattern','test_tools.py')
    if (-not $Inventory) {
        $Inventory = Join-Path $projectRoot "private\recomp\$runName-inventory"
        Invoke-Checked python (@((Join-Path $PSScriptRoot '../../src/recompiler/inventory.py')) + $Captures + @('--output',$Inventory))
    }
    Invoke-Checked python @((Join-Path $PSScriptRoot '../../src/recompiler/prepare.py'),$Inventory,$output)
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vsRoot = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsRoot) { throw 'Visual Studio C++ Build Tools required.' }
    $cmake = Join-Path $vsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    Reset-RelocatedCMakeCache $build (Join-Path $projectRoot 'src/recompiler')
    & $cmake -S (Join-Path $PSScriptRoot '../../src/recompiler') -B $build -G 'Visual Studio 18 2026' -A x64 "-DGENERATED_CPP=$($output.Replace('\','/'))/generated.cpp" *> (Join-Path $output 'configure.log')
    if ($LASTEXITCODE -ne 0) { throw "Configure failed: $output\configure.log" }
    & $cmake --build $build --config Release --parallel 8 *> (Join-Path $output 'build.log')
    if ($LASTEXITCODE -ne 0) { throw "Build failed: $output\build.log" }
    Invoke-Checked (Join-Path $build 'Release\runtime_test.exe') @()
    Invoke-Checked (Join-Path $build 'Release\aot_test.exe') @((Join-Path $output 'suite.bin'),(Join-Path $output 'aot-results.bin'))
    # An original ELF initializes the emulator; the test hook runs before its first instruction.
    $probe = Join-Path $output 'oracle-loader.elf'
    Invoke-Checked python @((Join-Path $projectRoot 'tests\flycast\make_smc_probe.py'),$probe)
    $oracleRun = & (Join-Path $projectRoot 'tools\flycast\run.ps1') -Mode Baseline -DiscPath $probe -OracleSuite (Join-Path $output 'suite.bin') -Frames 60 -Label aot-oracle -Wait -PassThru
    if ($oracleRun.ExitCode -ne 0) { throw 'Interpreter oracle process failed.' }
    # Footer, matching suite hash, logs and comparison are required; exit 0 alone is insufficient.
    Invoke-Checked python @((Join-Path $PSScriptRoot '../../src/recompiler/compare.py'),$output,$oracleRun.Output,(Join-Path $output 'aot-results.bin'))
    Invoke-Checked python @((Join-Path $PSScriptRoot '../../src/recompiler/check_comparator.py'),$output,$oracleRun.Output)
    $sourceHashes = Get-ChildItem -LiteralPath $PSScriptRoot -Recurse -File | Where-Object { $_.FullName -notmatch '__pycache__' } | ForEach-Object {
        @{ file=[IO.Path]::GetRelativePath($PSScriptRoot,$_.FullName); sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLower() }
    }
    @{
        completed_utc=[DateTime]::UtcNow.ToString('o'); inventory=[IO.Path]::GetFullPath($Inventory)
        aot_executable=(Join-Path $build 'Release\aot_test.exe')
        aot_executable_sha256=(Get-FileHash -LiteralPath (Join-Path $build 'Release\aot_test.exe') -Algorithm SHA256).Hash.ToLower()
        oracle_run=$oracleRun.Output; maintained_files=@($sourceHashes)
    } | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $output 'build-evidence.json') -Encoding utf8
    Write-Output "Validated pilot: $output"
} finally { Pop-Location }
