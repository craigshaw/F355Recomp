[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$Generated,
    [Parameter(Mandatory=$true)][string]$Fixtures,
    [switch]$Boots
)
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
Push-Location $root
try {
    $Generated = (Resolve-Path -LiteralPath $Generated).Path
    $Fixtures = (Resolve-Path -LiteralPath $Fixtures).Path
    $output = Join-Path $root ('private/recomp/fp-validation-' + [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssfffZ'))
    New-Item -ItemType Directory $output | Out-Null
    $fp = Get-Content -LiteralPath (Join-Path $Generated 'fp.json') -Raw | ConvertFrom-Json
    $build = Get-Content -LiteralPath 'build/flycast/research-build.json' -Raw | ConvertFrom-Json
    if ($build.fp_source_sha256 -ne $fp.generated_sha256 -or
        $build.aot_source_sha256 -ne (Get-FileHash -LiteralPath (Join-Path $Generated 'live.cpp') -Algorithm SHA256).Hash.ToLower()) {
        throw 'Requested FP generation does not match the compiled build'
    }
    $loader = Join-Path $output 'loader.elf'
    & python tests/flycast/make_smc_probe.py $loader
    if ($LASTEXITCODE) { throw 'Loader failed' }
    $runs = @()
    foreach ($cycles in @(1000000,1)) {
        $reference = & tools/flycast/run.ps1 -Mode Baseline -OracleSuite (Join-Path $Fixtures 'suite.bin') -OracleCycles $cycles -DiscPath $loader -Frames 60 -Label fp-reference -Wait -PassThru
        foreach ($mode in @('shadow','commit')) {
            $hybrid = & tools/flycast/run.ps1 -Mode Baseline -Aot $mode -OracleSuite (Join-Path $Fixtures 'suite.bin') -OracleCycles $cycles -DiscPath $loader -Frames 60 -Label "fp-$mode" -Wait -PassThru
            & python (Join-Path $PSScriptRoot '../../../src/recompiler/dream_live/fixtures.py') compare $Fixtures $reference.Output $hybrid.Output
            if ($LASTEXITCODE) { throw 'FP comparison failed' }
            if ($cycles -eq 1000000 -and $mode -eq 'shadow') {
                & python (Join-Path $PSScriptRoot '../../../src/recompiler/dream_live/fixtures.py') check $Fixtures $reference.Output $hybrid.Output
                if ($LASTEXITCODE) { throw 'FP negative checks failed' }
            }
            $runs += @{ kind='oracle'; mode=$mode; cycles=$cycles; reference=$reference.Output; output=$hybrid.Output }
        }
        if ($cycles -eq 1000000) {
            $hybrid = & tools/flycast/run.ps1 -Mode Baseline -Aot commit -AotBlocks off -OracleSuite (Join-Path $Fixtures 'suite.bin') -DiscPath $loader -Frames 60 -Label fp-instruction-dispatch -Wait -PassThru
            & python (Join-Path $PSScriptRoot '../../../src/recompiler/dream_live/fixtures.py') compare $Fixtures $reference.Output $hybrid.Output
            if ($LASTEXITCODE) { throw 'FP single-dispatch comparison failed' }
            $runs += @{ kind='instruction-dispatch'; mode='commit'; reference=$reference.Output; output=$hybrid.Output }
        }
    }
    # Existing complete original functions include loops, memory, FP and calls.
    & tools/recomp/dream_probe/validate.ps1 -Functions -Live -Generated private/recomp/dream-functions-v1
    if ($LASTEXITCODE) { throw 'Complete-function comparison failed' }
    if ($Boots) { & tools/recomp/validate_live.ps1 -Generated $Generated -CompareDispatch }
    @{ passed=$true; generated=$Generated; fixtures=$Fixtures; executable_sha256=$build.executable_sha256
       fp_source_sha256=$fp.generated_sha256; completed_utc=[DateTime]::UtcNow.ToString('o'); runs=$runs } |
        ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $output 'validation.json') -Encoding utf8
    Write-Output "Validated external FP integration: $output"
} finally { Pop-Location }
