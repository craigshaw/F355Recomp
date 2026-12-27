[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$VmuSeed,
    [ValidateRange(120, 10000)][int]$Frames = 2400
)
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$results = @()
foreach ($mode in @('Play', 'Coverage')) {
    Write-Output "Running $mode for $Frames emulated frames, hidden and unattended."
    $run = & (Join-Path $PSScriptRoot 'run.ps1') -Mode $mode -Frames $Frames -Label benchmark -VmuSeed $VmuSeed -Wait -PassThru
    if ($run.ExitCode -ne 0) { throw "$mode exited with $($run.ExitCode); inspect $($run.Output)" }
    $metrics = Get-Content -LiteralPath (Join-Path $run.Output 'metrics.json') -Raw | ConvertFrom-Json
    if ($metrics.frames -lt $Frames) { throw "$mode stopped before the requested frame limit; inspect its Flycast log." }
    if ($mode -eq 'Coverage') {
        & python (Join-Path $PSScriptRoot 'analyze_coverage.py') $run.Output
        if ($LASTEXITCODE -ne 0) { throw 'Coverage analysis failed' }
        $summary = Get-Content -LiteralPath (Join-Path $run.Output 'coverage-summary.json') -Raw | ConvertFrom-Json
        if (-not $summary.complete -or $summary.caps_reached -or $summary.recording_error) { throw 'Coverage recording was incomplete or capped' }
    }
    $results += @{ mode = $mode; output = $run.Output; metrics = $metrics }
}
$play = $results[0].metrics
$coverage = $results[1].metrics
$report = @{
    frames_requested = $Frames; runs = $results
    coverage_fps_change_percent = [Math]::Round(100 * ($coverage.emulated_fps / $play.emulated_fps - 1), 3)
    disc_request_fingerprints_match = $play.disc_request_fingerprint -eq $coverage.disc_request_fingerprint
    note = 'Frame-paced unattended intro/demo; not a maximum-throughput benchmark or a controlled-input equivalence proof.'
}
$destination = Join-Path $projectRoot ('private\traces\benchmark-' + [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssfffZ') + '.json')
$report | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $destination -Encoding utf8
$report | ConvertTo-Json -Depth 6
Write-Output "Benchmark report: $destination"
