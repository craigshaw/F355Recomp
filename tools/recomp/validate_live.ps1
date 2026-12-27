[CmdletBinding()]
param(
    [string]$Inventory = 'private\recomp\inventory-v1',
    [string]$Pilot = 'private\recomp\pilot-20261002T152943184Z',
    [string]$Connected = 'private\recomp\connected-20261002T144258252Z\generated',
    [string]$VmuSeed = 'private\flycast\20261002T132906954Z-coverage-first-race\data',
    [ValidateRange(60, 3600)][int]$Frames = 600,
    [string]$Generated,
    [switch]$CompareDispatch,
    [switch]$PassThru
)
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
function Invoke-Checked([string]$Program,[string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed ($LASTEXITCODE)" }
}
Push-Location $projectRoot
try {
    $output = Join-Path $projectRoot ('private\recomp\live-validation-' + [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssfffZ'))
    New-Item -ItemType Directory $output | Out-Null
    $guards = Join-Path $output 'guards'
    Invoke-Checked python @((Join-Path $PSScriptRoot '../../src/recompiler/check_live.py'),'guards',$guards)
    if (-not $Generated) {
        $Generated = Join-Path $output 'generated'
        Invoke-Checked python @((Join-Path $PSScriptRoot '../../src/recompiler/live.py'),$Inventory,$Generated,'--suite',$Pilot,'--suite',$guards,'--connected',$Connected)
        & tools/flycast/build.ps1 -AotSource (Join-Path $Generated 'live.cpp')
    }
    # Supplying -Generated reuses an already compiled generation. run.ps1 verifies
    # source/executable hashes; identity must also match this selected generation.
    $generation = Get-Content -LiteralPath (Join-Path $Generated 'live.json') -Raw | ConvertFrom-Json
    $buildRecord = Get-Content -LiteralPath 'build/flycast/research-build.json' -Raw | ConvertFrom-Json
    $generatedHash = (Get-FileHash -LiteralPath (Join-Path $Generated 'live.cpp') -Algorithm SHA256).Hash.ToLower()
    if ($generation.generated_sha256 -ne $generatedHash -or $buildRecord.aot_source_sha256 -ne $generatedHash) {
        throw 'Selected generation does not match its manifest and compiled source'
    }
    $loader = Join-Path $output 'loader.elf'
    Invoke-Checked python @('tests/flycast/make_smc_probe.py',$loader)
    $runs = @()
    foreach ($suite in @($Pilot,$guards)) {
        $reference = & tools/flycast/run.ps1 -Mode Baseline -OracleSuite (Join-Path $suite 'suite.bin') -DiscPath $loader -Frames 60 -Label live-reference -Wait -PassThru
        foreach ($mode in @('shadow','commit')) {
            $run = & tools/flycast/run.ps1 -Mode Baseline -Aot $mode -OracleSuite (Join-Path $suite 'suite.bin') -DiscPath $loader -Frames 60 -Label "live-$mode" -Wait -PassThru
            $arguments = @((Join-Path $PSScriptRoot '../../src/recompiler/check_live.py'),'compare',$suite,$reference.Output,$run.Output)
            if ($suite -eq $guards) { $arguments += '--guards' }
            Invoke-Checked python $arguments
            $aot = Get-Content -LiteralPath (Join-Path $run.Output 'aot-report.json') -Raw | ConvertFrom-Json
            if ($aot.identity -ne $generation.identity) { throw 'Wrong compiled generation' }
            $runs += @{ kind='oracle'; mode=$mode; suite=$suite; reference=$reference.Output; output=$run.Output }
        }
    }
    # A one-cycle starting budget forces native blocks to yield mid-span. The
    # bounded oracle resumes without devices and compares exact accumulated
    # cycle state as well as all architectural registers and RAM writes.
    $reference = & tools/flycast/run.ps1 -Mode Baseline -OracleSuite (Join-Path $guards 'suite.bin') -OracleCycles 1 -DiscPath $loader -Frames 60 -Label block-deadline-reference -Wait -PassThru
    foreach ($mode in @('shadow','commit')) {
        $run = & tools/flycast/run.ps1 -Mode Baseline -Aot $mode -OracleSuite (Join-Path $guards 'suite.bin') -OracleCycles 1 -DiscPath $loader -Frames 60 -Label "block-deadline-$mode" -Wait -PassThru
        Invoke-Checked python @((Join-Path $PSScriptRoot '../../src/recompiler/check_live.py'),'compare',$guards,$reference.Output,$run.Output,'--guards')
        $runs += @{ kind='deadline'; mode=$mode; output=$run.Output; reference=$reference.Output }
    }
    $plan = Join-Path $output 'region-plan.bin'
    Invoke-Checked python @((Join-Path $PSScriptRoot '../../src/recompiler/connected.py'),'plan',(Join-Path $PSScriptRoot '../../config/regions.json'),$plan)
    $region = & tools/flycast/run.ps1 -Mode Baseline -Aot commit -RegionPlan $plan -Frames 600 -Label live-commit-regions -Wait -PassThru
    Invoke-Checked python @((Join-Path $PSScriptRoot '../../src/recompiler/check_live.py'),'report',$region.Output)
    & tools/recomp/validate_regions.ps1 -Capture $region.Output
    $runs += @{ kind='regions'; mode='commit'; output=$region.Output }
    foreach ($mode in @('off','shadow','commit')) {
        $run = & tools/flycast/run.ps1 -Mode Baseline -Aot $mode -VmuSeed $VmuSeed -Frames $Frames -Label "live-boot-$mode" -Wait -PassThru
        $metrics = Get-Content -LiteralPath (Join-Path $run.Output 'metrics.json') -Raw | ConvertFrom-Json
        if ($run.ExitCode -ne 0 -or $metrics.frames -lt $Frames) { throw 'Boot did not reach its frame limit' }
        if ($mode -ne 'off') { Invoke-Checked python @((Join-Path $PSScriptRoot '../../src/recompiler/analyze_live.py'),$run.Output) }
        $runs += @{ kind='boot'; mode=$mode; output=$run.Output; metrics=$metrics }
    }
    @{ completed_utc=[DateTime]::UtcNow.ToString('o'); generated=[IO.Path]::GetFullPath($Generated); identity=$generation.identity; runs=$runs } |
        ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $output 'validation.json') -Encoding utf8
    Invoke-Checked python @((Join-Path $PSScriptRoot '../../src/recompiler/check_live.py'),'boots',$output)
    if ($CompareDispatch) {
        $run = & tools/flycast/run.ps1 -Mode Baseline -Aot commit -AotBlocks off -VmuSeed $VmuSeed -Frames $Frames -Label block-dispatch-control -Wait -PassThru
        Invoke-Checked python @((Join-Path $PSScriptRoot '../../src/recompiler/analyze_live.py'),$run.Output)
        Invoke-Checked python @((Join-Path $PSScriptRoot '../../src/recompiler/check_live.py'),'dispatch',$output,$run.Output)
    }
    Write-Output "Validated live bridge: $output"
    if ($PassThru) { [pscustomobject]@{ Workflow=$output } }
} finally { Pop-Location }
