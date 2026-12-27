[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$Generated,
    [string]$Fixtures = 'private/recomp/unit-guards-v1',
    [string]$FpFixtures = 'private/recomp/live-fp-v4-fixtures',
    [switch]$Boots
)
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
Push-Location $root
try {
    $Generated = (Resolve-Path -LiteralPath $Generated).Path
    $Fixtures = (Resolve-Path -LiteralPath $Fixtures).Path
    $output = Join-Path $root ('private/recomp/unit-validation-' + [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssfffZ'))
    New-Item -ItemType Directory $output | Out-Null
    $build = Get-Content build/flycast/research-build.json -Raw | ConvertFrom-Json
    $generation = Get-Content (Join-Path $Generated 'live.json') -Raw | ConvertFrom-Json
    if (-not $generation.direct_edges -or $build.aot_source_sha256 -ne $generation.generated_sha256) {
        throw 'Compiled build does not match requested unit generation'
    }
    $loader = Join-Path $output 'loader.elf'
    & python tests/flycast/make_smc_probe.py $loader
    if ($LASTEXITCODE) { throw 'Loader generation failed' }
    $runs = @()
    foreach ($cycles in @(1000000,1)) {
        $reference = & tools/flycast/run.ps1 -Mode Baseline -OracleSuite (Join-Path $Fixtures 'suite.bin') -OracleCycles $cycles -DiscPath $loader -Frames 60 -Label unit-reference -Wait -PassThru
        foreach ($variant in @('shadow-units','commit-units','commit-blocks','commit-instructions')) {
            $mode = if ($variant -eq 'shadow-units') { 'shadow' } else { 'commit' }
            $units = if ($variant -eq 'commit-blocks') { 'off' } else { 'on' }
            $blocks = if ($variant -eq 'commit-instructions') { 'off' } else { 'on' }
            $hybrid = & tools/flycast/run.ps1 -Mode Baseline -Aot $mode -AotUnits $units -AotBlocks $blocks -OracleSuite (Join-Path $Fixtures 'suite.bin') -OracleCycles $cycles -DiscPath $loader -Frames 60 -Label $variant -Wait -PassThru
            & python src/recompiler/unit_guards.py compare $Fixtures $reference.Output $hybrid.Output
            if ($LASTEXITCODE) { throw "Native unit comparison failed: $variant" }
            $runs += @{ mode=$variant; cycles=$cycles; output=$hybrid.Output; reference=$reference.Output }
        }
    }
    & tools/recomp/dream_live/validate.ps1 -Generated $Generated -Fixtures $FpFixtures
    $live = $null
    if ($Boots) {
        & tools/recomp/validate_live.ps1 -Generated $Generated -PassThru | ForEach-Object {
            if ($_ -is [pscustomobject] -and $_.Workflow) { $live = $_.Workflow }
            else { Write-Output $_ }
        }
        if (-not $live) { throw 'Missing live regression evidence' }
        $workflow = Get-Content (Join-Path $live 'validation.json') -Raw | ConvertFrom-Json
        $enabled = ($workflow.runs | Where-Object { $_.kind -eq 'boot' -and $_.mode -eq 'commit' }).output
        $disabled = & tools/flycast/run.ps1 -Mode Baseline -Aot commit -AotUnits off -VmuSeed private/flycast/20261002T132906954Z-coverage-first-race/data -Frames 600 -Label unit-dispatch-control -Wait -PassThru
        & python src/recompiler/analyze_live.py $disabled.Output
        if ($LASTEXITCODE) { throw 'Unit control run failed' }
        & python src/recompiler/unit_guards.py benchmark $enabled $disabled.Output (Join-Path $output 'unit-dispatch-comparison.json')
        if ($LASTEXITCODE) { throw 'Unit dispatch comparison failed' }
    }
    @{ passed=$true; generated=$Generated; identity=$generation.identity; fixtures=$Fixtures
       executable_sha256=$build.executable_sha256; completed_utc=[DateTime]::UtcNow.ToString('o')
       live_workflow=$live; runs=$runs } | ConvertTo-Json -Depth 7 |
        Set-Content -LiteralPath (Join-Path $output 'validation.json') -Encoding utf8
    Write-Output "Validated native units: $output"
} finally { Pop-Location }
