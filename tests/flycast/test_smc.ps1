[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$probe = Join-Path $projectRoot 'build\flycast-tests\smc-probe.elf'
& python (Join-Path $PSScriptRoot 'make_smc_probe.py') $probe
if ($LASTEXITCODE -ne 0) { throw 'Could not build the SH-4 probe' }
$runs = @{}
foreach ($mode in @('Trace', 'Coverage')) {
    Write-Output "Testing code replacement in $mode mode, hidden and unattended."
    $runs[$mode] = & (Join-Path $PSScriptRoot '../../tools/flycast/run.ps1') -Mode $mode -DiscPath $probe -Frames 120 -Label smc-probe -Wait -PassThru
    if ($runs[$mode].ExitCode -ne 0) { throw "$mode probe failed" }
}
& python (Join-Path $PSScriptRoot 'check_smc_probe.py') $runs.Trace.Output $runs.Coverage.Output
if ($LASTEXITCODE -ne 0) { throw 'Self-modifying-code comparison failed' }
Write-Output "Interpreter: $($runs.Trace.Output)"
Write-Output "Coverage: $($runs.Coverage.Output)"
