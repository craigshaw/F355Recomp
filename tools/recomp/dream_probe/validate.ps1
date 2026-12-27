[CmdletBinding()]
param([string]$Generated,[switch]$Functions,[switch]$Live)
$ErrorActionPreference = 'Stop'
if ($Live -and -not $Functions) { throw '-Live requires -Functions' }
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
. (Join-Path $projectRoot 'tools/cmake-cache.ps1')
Push-Location $projectRoot
try {
    $source = Join-Path $projectRoot 'third_party/dream-recomp'
    $pin = '51a148c7bf9191fa8593e707c4996cf887076b33'
    $head = & git -c "safe.directory=$($source.Replace('\','/'))" -C $source rev-parse HEAD
    if ($LASTEXITCODE -or $head -ne $pin) { throw 'Expected the reviewed dream-recomp revision' }
    & git -c "safe.directory=$($source.Replace('\','/'))" -C $source diff --quiet HEAD --
    if ($LASTEXITCODE) { throw 'Reference checkout has modified tracked source' }
    $variant = if ($Functions) { 'dream-functions' } else { 'dream-probe' }
    $prepareScript = Join-Path (Join-Path $projectRoot 'src/recompiler/dream_probe') $(if ($Functions) { 'functions.py' } else { 'prepare_probe.py' })
    $build = Join-Path $projectRoot "build/recomp/$variant"
    $whole = if ($Functions) { 'ON' } else { 'OFF' }
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
    $vsRoot = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    $cmake = Join-Path $vsRoot 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'
    if (-not $Generated) {
        Reset-RelocatedCMakeCache $build (Join-Path $projectRoot 'src/recompiler/dream_probe')
        & $cmake -S (Join-Path $PSScriptRoot '../../../src/recompiler/dream_probe') -B $build -G 'Visual Studio 18 2026' -A x64 "-DDREAM_ROOT=$($source.Replace('\','/'))" '-DPROBE_GENERATED=' *> private/recomp/dream-probe-configure.log
        if ($LASTEXITCODE) { throw 'Translator configure failed' }
        & $cmake --build $build --config Release --target dream-translate --parallel 4 *> private/recomp/dream-probe-build.log
        if ($LASTEXITCODE) { throw 'Translator build failed' }
        $Generated = Join-Path $projectRoot ('private/recomp/' + $variant + '-' + [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssfffZ'))
        & python $prepareScript prepare private/recomp/inventory-v1 private/files/1ST_READ.BIN (Join-Path $build 'translator/Release/dream-translate.exe') $Generated
        if ($LASTEXITCODE) { throw 'Probe generation failed' }
    }
    $Generated = (Resolve-Path -LiteralPath $Generated).Path
    $manifest = Get-Content -LiteralPath (Join-Path $Generated 'suite.json') -Raw | ConvertFrom-Json
    if ($Functions -ne ($manifest.kind -eq 'whole-functions')) { throw 'Generated suite does not match the selected experiment mode' }
    foreach ($item in $manifest.generated.PSObject.Properties) {
        if ((Get-FileHash -LiteralPath (Join-Path $Generated $item.Name) -Algorithm SHA256).Hash.ToLower() -ne $item.Value) {
            throw "Generated source changed: $($item.Name)"
        }
    }
    Reset-RelocatedCMakeCache $build (Join-Path $projectRoot 'src/recompiler/dream_probe')
    & $cmake -S (Join-Path $PSScriptRoot '../../../src/recompiler/dream_probe') -B $build -G 'Visual Studio 18 2026' -A x64 "-DDREAM_ROOT=$($source.Replace('\','/'))" "-DPROBE_GENERATED=$($Generated.Replace('\','/'))" "-DPROBE_WHOLE_FUNCTIONS=$whole" *> (Join-Path $Generated 'configure.log')
    if ($LASTEXITCODE) { throw 'Probe configure failed' }
    & $cmake --build $build --config Release --target dream_probe --parallel 4 *> (Join-Path $Generated 'build.log')
    if ($LASTEXITCODE) { throw 'Probe build failed' }
    $exe = Join-Path $build 'Release/dream_probe.exe'
    $previousTrace = $env:DREAM_TRACE_RETURNS
    try {
        if ($Functions) { $env:DREAM_TRACE_RETURNS = Join-Path $Generated 'native-returns.txt' }
        & $exe (Join-Path $Generated 'suite.bin') (Join-Path $Generated 'dream-results.bin')
        if ($LASTEXITCODE) { throw 'Generated execution failed' }
    } finally { $env:DREAM_TRACE_RETURNS = $previousTrace }
    $loader = Join-Path $Generated 'loader.elf'
    & python tests/flycast/make_smc_probe.py $loader
    if ($LASTEXITCODE) { throw 'Loader generation failed' }
    $reference = & tools/flycast/run.ps1 -Mode Baseline -OracleSuite (Join-Path $Generated 'suite.bin') -DiscPath $loader -Frames 60 -Label dream-probe-oracle -Wait -PassThru
    & python $prepareScript compare $Generated $reference.Output
    if ($LASTEXITCODE) { throw 'dream-recomp / Flycast comparison failed; see validation.json' }
    if ($Functions) {
        & python $prepareScript check $Generated $reference.Output
        if ($LASTEXITCODE) { throw 'Complete-function negative checks failed' }
    }
    $liveRuns = @()
    if ($Live) {
        foreach ($mode in @('shadow','commit')) {
            $hybrid = & tools/flycast/run.ps1 -Mode Baseline -Aot $mode -OracleSuite (Join-Path $Generated 'suite.bin') -DiscPath $loader -Frames 60 -Label "function-$mode" -Wait -PassThru
            & python src/recompiler/check_live.py compare $Generated $reference.Output $hybrid.Output
            if ($LASTEXITCODE) { throw 'Live whole-function comparison failed' }
            $liveRuns += @{ mode=$mode; output=$hybrid.Output }
        }
    }
    @{ upstream=$pin; completed_utc=[DateTime]::UtcNow.ToString('o'); executable=$exe
       executable_sha256=(Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash.ToLower()
       oracle=$reference.Output; generated=$Generated; live_runs=$liveRuns } |
        ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $Generated 'build-evidence.json') -Encoding utf8
    Write-Output "Validated dream-recomp experiment: $Generated"
} finally { Pop-Location }
